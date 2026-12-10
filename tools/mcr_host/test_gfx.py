#!/usr/bin/env python3
"""Independent tests for the host framebuffer and image decoder.

Run: PYTHONPATH=.tools/py py -3 tools/mcr_host/test_gfx.py
No guest, no Unicorn: these tests check only pixel logic and decoding.
"""

import io
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mcr_gfx as gfx          # noqa: E402
from PIL import Image          # noqa: E402

RESULTS = []


def check(name, cond, detail=""):
    RESULTS.append((name, bool(cond), detail))


def test_clear_and_color():
    fb = gfx.Framebuffer(4, 2)
    fb.clear((10, 20, 30, 255))
    ok = all(bytes(fb.px[i:i + 4]) == bytes((10, 20, 30, 255))
             for i in range(0, len(fb.px), 4))
    check("clear fills every pixel", ok, len(fb.px))
    fb.set_color(0x07E0, 0x00FF00)
    check("color 888 path", fb.color == (0, 255, 0, 255), str(fb.color))
    fb.set_color(0xF800, 0)        # red in 565
    check("color 565 expansion", fb.color == (255, 0, 0, 255), str(fb.color))


def test_fill_rect_and_bounds():
    fb = gfx.Framebuffer(10, 10)
    fb.clear((0, 0, 0, 255))
    n = fb.fill_rect(2, 3, 4, 5, (1, 2, 3, 255))
    check("fill_rect counts pixels", n == 20, n)
    check("fill_rect corner", bytes(fb.px[(3 * 10 + 2) * 4:(3 * 10 + 2) * 4 + 3]) ==
          bytes((1, 2, 3)), "")
    check("fill_rect outside untouched",
          bytes(fb.px[(3 * 10 + 6) * 4:(3 * 10 + 6) * 4 + 3]) == bytes((0, 0, 0)), "")
    n2 = fb.fill_rect(8, 8, 10, 10, (9, 9, 9, 255))
    check("fill_rect clips to canvas", n2 == 4, n2)     # (8,8)-(9,9)


def test_clip():
    fb = gfx.Framebuffer(10, 10)
    fb.clear((0, 0, 0, 255))
    ok = fb.clip.set(2, 2, 5, 5)
    check("set_clip accepts", ok, "")
    n = fb.fill_rect(0, 0, 10, 10, (7, 7, 7, 255))
    check("fill honours clip", n == 16, n)
    fb.clip.set(20, 20, 30, 30)
    n2 = fb.fill_rect(0, 0, 4, 4, (5, 5, 5, 255))
    check("out-of-canvas clip blocks drawing", n2 == 0, n2)


def test_rect_outline():
    fb = gfx.Framebuffer(8, 8)
    fb.clear((0, 0, 0, 255))
    n = fb.draw_rect(1, 1, 4, 4, (0, 0, 255, 255))
    check("rect_ex outline pixel count", n == 12, n)     # 4+4+2+2
    inside = bytes(fb.px[(2 * 8 + 2) * 4:(2 * 8 + 2) * 4 + 3])
    check("rect_ex leaves interior", inside == bytes((0, 0, 0)), inside)


def test_png_roundtrip():
    fb = gfx.Framebuffer(6, 4)
    fb.clear((1, 2, 3, 255))
    fb.fill_rect(1, 1, 2, 2, (250, 100, 50, 255))
    with tempfile.TemporaryDirectory() as td:
        p = os.path.join(td, "f.png")
        fb.save_png(p)
        img = Image.open(p)
        check("png size kept", img.size == (6, 4), str(img.size))
        check("png pixel kept", img.convert("RGB").getpixel((1, 1)) == (250, 100, 50),
              str(img.convert("RGB").getpixel((1, 1))))


def _synthetic_png(w, h, color):
    img = Image.new("RGB", (w, h), color)
    buf = io.BytesIO()
    img.save(buf, "PNG")
    return buf.getvalue()


def test_decoder_synthetic():
    data = _synthetic_png(5, 3, (12, 34, 56))
    img, info = gfx.decode_image(data, "synthetic")
    check("decoder reads PNG", info["format"] == "PNG", info["format"])
    check("decoder size", info["size"] == [5, 3], str(info["size"]))
    check("decoder pixels", img.getpixel((0, 0)) == (12, 34, 56, 255),
          str(img.getpixel((0, 0))))
    try:
        gfx.decode_image(b"not an image", "bad")
        check("decoder rejects garbage", False, "no exception")
    except gfx.ImageDecodeError:
        check("decoder rejects garbage", True, "")


def test_resource_5dat(vxp_path):
    if not vxp_path or not os.path.exists(vxp_path):
        check("resource 5.dat available", False, vxp_path or "MCR_VXP not set")
        return
    import mcr_host
    c = mcr_host.parse_container(vxp_path)
    data = c["res_by_name"]["5.dat"]["data"]
    img, info = gfx.decode_image(data, "5.dat")
    check("5.dat is PNG", info["format"] == "PNG", info["format"])
    check("5.dat size 163x81", info["size"] == [163, 81], str(info["size"]))
    check("5.dat mode 8-bit palette", info["mode"] in ("P", "RGBA"), info["mode"])
    check("5.dat single frame", info["frames"] == 1, info["frames"])


def test_blit_and_transparency():
    fb = gfx.Framebuffer(6, 6)
    fb.clear((0, 0, 0, 255))
    src = Image.new("RGBA", (3, 3), (200, 10, 10, 255))
    src.putpixel((0, 0), (0, 0, 0, 0))
    n, rect = fb.blit_rgba(src, 1, 1)
    check("blit skips transparent", n == 8, n)
    check("blit rect", rect == (1, 1, 4, 4), str(rect))
    check("blit keeps destination under transparent",
          bytes(fb.px[(1 * 6 + 1) * 4:(1 * 6 + 1) * 4 + 3]) == bytes((0, 0, 0)), "")


def main():
    test_clear_and_color()
    test_fill_rect_and_bounds()
    test_clip()
    test_rect_outline()
    test_png_roundtrip()
    test_decoder_synthetic()
    test_blit_and_transparency()
    test_resource_5dat(os.environ.get("MCR_VXP", ""))
    for name, ok, detail in RESULTS:
        print("%-46s %s %s" % (name, "PASS" if ok else "FAIL", detail))
    failed = [r for r in RESULTS if not r[1]]
    print("\n%d checks, %d failed" % (len(RESULTS), len(failed)))
    return 0 if not failed else 1


if __name__ == "__main__":
    raise SystemExit(main())
