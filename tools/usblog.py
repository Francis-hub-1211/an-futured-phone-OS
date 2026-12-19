#!/usr/bin/env python3
"""MasstelOS - print the phone's log, sent over USB by the payload.

After `tools/flash.py payload ... --execute --run` the phone stays connected
through the boot ROM's USB link (Spreadtrum 1782:4d00). The payload sends its
log ring on bulk endpoint 0x85 (src/core/mos_usblog.c, src/platform/arm/
t117_hw.c, after fpdoom's ums9117/usbio.c). Two ways to read it:

  * pyusb (default): reads endpoint 0x85 directly.
        pip install pyusb        (Linux: may need root or a udev rule;
                                  Windows: the WinUSB/libusb driver, e.g. Zadig)
        python tools/usblog.py

  * a serial port, when the PC already shows the phone as one
    (COM3 on Windows, /dev/ttyUSB0 on Linux):
        pip install pyserial
        python tools/usblog.py --port /dev/ttyUSB0

Opening the serial port also makes the payload set up its endpoints again (the
"port opened" request), as fpdoom does. Ctrl+C stops; --out also saves to a
file. Nothing is ever sent to the phone except the port-open request.
"""
import argparse
import sys
import time

VID, PID = 0x1782, 0x4D00
EP_IN = 0x85


def read_pyusb(timeout_s):
    try:
        import usb.core
        import usb.util
    except ImportError:
        sys.exit("pyusb missing: pip install pyusb (or use --port with pyserial)")
    dev = usb.core.find(idVendor=VID, idProduct=PID)
    if dev is None:
        sys.exit("phone not found (%04x:%04x): is it connected in download mode "
                 "and was the payload started?" % (VID, PID))
    try:
        if dev.is_kernel_driver_active(0):
            dev.detach_kernel_driver(0)
    except (NotImplementedError, usb.core.USBError):
        pass                            # Windows, or nothing attached
    usb.util.claim_interface(dev, 0)
    deadline = time.time() + timeout_s if timeout_s else None
    while deadline is None or time.time() < deadline:
        try:
            data = bytes(dev.read(EP_IN, 512, timeout=500))
        except usb.core.USBTimeoutError:
            continue
        except usb.core.USBError as e:
            if getattr(e, "errno", None) in (110, None) and "timeout" in str(e).lower():
                continue
            raise
        yield data


def read_serial(port, timeout_s):
    try:
        import serial
    except ImportError:
        sys.exit("pyserial missing: pip install pyserial")
    with serial.Serial(port, 115200, timeout=0.5) as s:
        s.dtr = True                    # the "port opened" request
        deadline = time.time() + timeout_s if timeout_s else None
        while deadline is None or time.time() < deadline:
            data = s.read(512)
            if data:
                yield data


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", help="serial port (COM3, /dev/ttyUSB0) instead of pyusb")
    ap.add_argument("--out", help="also append the log to this file")
    ap.add_argument("--seconds", type=float, default=0, help="stop after this long (0: never)")
    args = ap.parse_args()
    out = open(args.out, "ab") if args.out else None
    source = read_serial(args.port, args.seconds) if args.port else read_pyusb(args.seconds)
    try:
        for data in source:
            sys.stdout.write(data.decode("utf-8", "replace"))
            sys.stdout.flush()
            if out:
                out.write(data)
                out.flush()
    except KeyboardInterrupt:
        pass
    finally:
        if out:
            out.close()


if __name__ == "__main__":
    main()
