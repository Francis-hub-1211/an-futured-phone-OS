#!/usr/bin/env python3
"""Host framebuffer and MRE graphics backend for the MCR diagnostic harness.

Scope, stated plainly:

  * The framebuffer is a host-side 240x320 RGBA canvas. It is NOT the phone's
    display controller and it is NOT the firmware's GDI. It exists so that the
    pixel effects of the vm_graphic_* calls that the guest actually makes can be
    seen and counted.
  * Every API here is implemented only as far as the MRE SDK header
    (vmgraph.h) documents it. Where the header does not pin down behaviour
    (for example the exact edge rule of rect_ex), the choice made here is
    marked UNVERIFIED in the trace and in the Phase 4 report.
  * Image decoding uses Pillow on the host. The bytes come from the VXP
    resource area and are not modified.

Layout of the RGBA canvas: 4 bytes per pixel, row-major, top row first, no
padding. Channel order R,G,B,A.
"""

import io
import os
import struct

from PIL import Image

SCREEN_W = 240
SCREEN_H = 320

# vm_graphic_result (vmgraph.h: VM_GDI_SUCCEED is the last enumerator)
VM_GDI_FAILED = 0
VM_GDI_SUCCEED = 1


class ClipRegion:
    """Inclusive rectangle, as vm_graphic_set_clip documents x1,y1,x2,y2."""

    def __init__(self, w, h):
        self.w = w
        self.h = h
        self.x1, self.y1, self.x2, self.y2 = 0, 0, w - 1, h - 1
        self.history = []

    def set(self, x1, y1, x2, y2):
        # Normalise the corners, then intersect with the canvas.
        if x1 > x2:
            x1, x2 = x2, x1
        if y1 > y2:
            y1, y2 = y2, y1
        nx1 = max(0, x1)
        ny1 = max(0, y1)
        nx2 = min(self.w - 1, x2)
        ny2 = min(self.h - 1, y2)
        empty = nx2 < nx1 or ny2 < ny1
        self.history.append({"requested": [x1, y1, x2, y2], "empty": empty})
        if empty:
            # Keep the request; drawing then writes nothing.
            self.x1, self.y1, self.x2, self.y2 = 0, -1, -1, 0
        else:
            self.x1, self.y1, self.x2, self.y2 = nx1, ny1, nx2, ny2
        return not empty

    def intersect(self, x, y, w, h):
        """Return the clipped integer rect (x0,y0,x1,y1) exclusive, or None."""
        if w <= 0 or h <= 0:
            return None
        x0 = max(x, self.x1)
        y0 = max(y, self.y1)
        x1 = min(x + w - 1, self.x2)
        y1 = min(y + h - 1, self.y2)
        if x1 < x0 or y1 < y0:
            return None
        return x0, y0, x1 + 1, y1 + 1


def rgb565_to_rgb888(v):
    r = (v >> 11) & 0x1F
    g = (v >> 5) & 0x3F
    b = v & 0x1F
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))


def color_from_struct(word565, word888):
    """vm_graphic_color: {VMUINT vm_color_565; VMUINT vm_color_888;}.

    The 888 word is used when it is not zero, because it carries the exact
    channel values. Otherwise the 565 word is expanded. Both raw words are
    kept in the trace.
    """
    if word888:
        r = (word888 >> 16) & 0xFF
        g = (word888 >> 8) & 0xFF
        b = word888 & 0xFF
        a = (word888 >> 24) & 0xFF
        if a == 0:
            a = 0xFF
        return (r, g, b, a), "888"
    r, g, b = rgb565_to_rgb888(word565 & 0xFFFF)
    return (r, g, b, 0xFF), "565"


class Framebuffer:
    def __init__(self, w=SCREEN_W, h=SCREEN_H):
        self.w = w
        self.h = h
        self.px = bytearray(w * h * 4)     # RGBA, opaque by default (0,0,0,0)
        self.clip = ClipRegion(w, h)
        self.color = (0, 0, 0, 0xFF)
        self.color_source = "default"
        self.px_writes = 0

    # -- primitives ---------------------------------------------------------
    def clear(self, color=(0, 0, 0, 0xFF)):
        n = self.w * self.h
        self.px[:] = bytes(color) * n
        self.px_writes += n
        return n

    def set_color(self, word565, word888):
        self.color, self.color_source = color_from_struct(word565, word888)
        return self.color

    def _put(self, x, y, color):
        off = (y * self.w + x) * 4
        self.px[off:off + 4] = bytes(color)
        self.px_writes += 1

    def fill_rect(self, x, y, w, h, color=None):
        color = color or self.color
        r = self.clip.intersect(x, y, w, h)
        if r is None:
            return 0
        x0, y0, x1, y1 = r
        row = bytes(color) * (x1 - x0)
        for yy in range(y0, y1):
            off = (yy * self.w + x0) * 4
            self.px[off:off + len(row)] = row
        n = (x1 - x0) * (y1 - y0)
        self.px_writes += n
        return n

    def draw_rect(self, x, y, w, h, color=None):
        """1-pixel outline inside the given rect. Edge rule is UNVERIFIED."""
        color = color or self.color
        if w <= 0 or h <= 0:
            return 0
        n = 0
        n += self.fill_rect(x, y, w, 1, color)                      # top
        n += self.fill_rect(x, y + h - 1, w, 1, color)              # bottom
        if h > 2:
            n += self.fill_rect(x, y + 1, 1, h - 2, color)          # left
            if w > 1:
                n += self.fill_rect(x + w - 1, y + 1, 1, h - 2, color)  # right
        return n

    def blit_rgba(self, img, x, y):
        """Blit a Pillow RGBA image at (x,y) through the clip region."""
        iw, ih = img.size
        r = self.clip.intersect(x, y, iw, ih)
        if r is None:
            return 0, None
        x0, y0, x1, y1 = r
        src = img.load()
        n = 0
        for yy in range(y0, y1):
            sy = yy - y
            rowoff = (yy * self.w) * 4
            for xx in range(x0, x1):
                sx = xx - x
                r_, g_, b_, a_ = src[sx, sy]
                if a_ == 0:
                    continue
                off = rowoff + xx * 4
                if a_ == 255:
                    self.px[off:off + 4] = bytes((r_, g_, b_, 255))
                else:
                    # Source-over against the opaque host canvas.
                    inv = 255 - a_
                    dr, dg, db = self.px[off], self.px[off + 1], self.px[off + 2]
                    self.px[off] = (r_ * a_ + dr * inv) // 255
                    self.px[off + 1] = (g_ * a_ + dg * inv) // 255
                    self.px[off + 2] = (b_ * a_ + db * inv) // 255
                    self.px[off + 3] = 255
                n += 1
        self.px_writes += n
        return n, (x0, y0, x1, y1)

    # -- output -------------------------------------------------------------
    def to_image(self):
        return Image.frombytes("RGBA", (self.w, self.h), bytes(self.px))

    def save_png(self, path):
        os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
        self.to_image().save(path, "PNG", optimize=False)
        return path

    def region_digest(self, rect=None):
        import hashlib
        if rect is None:
            data = bytes(self.px)
        else:
            x0, y0, x1, y1 = rect
            rows = []
            for yy in range(y0, y1):
                off = (yy * self.w + x0) * 4
                rows.append(bytes(self.px[off:off + (x1 - x0) * 4]))
            data = b"".join(rows)
        return hashlib.sha256(data).hexdigest()[:16]


class ImageDecodeError(Exception):
    pass


def decode_image(data, label=""):
    """Decode image bytes with Pillow and return (image, info).

    The VXP resources are ordinary image files (PNG, GIF, ...); this was
    verified for resource 5.dat (PNG, 163x81, palette). No pixel format is
    guessed: the decoder reports the format it found.
    """
    try:
        img = Image.open(io.BytesIO(data))
        img.load()
    except Exception as exc:
        raise ImageDecodeError("%s: %s" % (label, exc))
    info = {
        "format": img.format,
        "mode": img.mode,
        "size": list(img.size),
        "frames": getattr(img, "n_frames", 1),
        "info_keys": sorted(k for k in img.info.keys() if isinstance(k, str)),
    }
    return img.convert("RGBA"), info


class GraphicsBackend:
    """Implements the vm_graphic_* calls that the guest actually makes."""

    def __init__(self, w=SCREEN_W, h=SCREEN_H, trace_limit=200, snap_dir=None,
                 snap_limit=40):
        self.fb = Framebuffer(w, h)
        self.trace = []
        self.trace_limit = trace_limit
        self.snap_dir = snap_dir
        self.snap_limit = snap_limit
        self.snaps = []
        self.active_handle = 0
        self.layers = {0: {"w": w, "h": h, "kind": "base"}}
        self.next_layer = 1
        self.image_cache = {}
        self.errors = []

    # -- helpers ------------------------------------------------------------
    def _record(self, **rec):
        if len(self.trace) < self.trace_limit:
            self.trace.append(rec)
        return rec

    def _snap(self, tag, force=False):
        if not self.snap_dir:
            return None
        if not force and len(self.snaps) >= self.snap_limit:
            return None
        name = "frame_%03d.png" % len(self.snaps)
        path = os.path.join(self.snap_dir, name)
        self.fb.save_png(path)
        rec = {"file": name, "tag": tag, "digest": self.fb.region_digest()}
        self.snaps.append(rec)
        return rec

    def initial_snapshot(self):
        return self._snap("initial", force=True)

    def final_snapshot(self):
        return self._snap("final", force=True)

    # -- API implementations ------------------------------------------------
    def setcolor(self, word565, word888):
        color = self.fb.set_color(word565, word888)
        return VM_GDI_SUCCEED, {"color_rgba": list(color),
                               "source": self.fb.color_source,
                               "word565": word565, "word888": word888}

    def set_clip(self, x1, y1, x2, y2):
        ok = self.fb.clip.set(x1, y1, x2, y2)
        return (VM_GDI_SUCCEED if ok else VM_GDI_FAILED), {
            "clip": [self.fb.clip.x1, self.fb.clip.y1,
                     self.fb.clip.x2, self.fb.clip.y2],
            "empty": not ok}

    def active_layer(self, handle):
        prev = self.active_handle
        if handle not in self.layers:
            self.active_handle = handle
            return VM_GDI_FAILED, {"prev": prev, "unknown_handle": True}
        self.active_handle = handle
        return VM_GDI_SUCCEED, {"prev": prev}

    def create_layer(self, x, y, w, h, trans_color):
        hd = self.next_layer
        self.next_layer += 1
        self.layers[hd] = {"x": x, "y": y, "w": w, "h": h,
                           "trans_color": trans_color, "kind": "layer"}
        return hd, {"handle": hd, "rect": [x, y, w, h],
                    "note": "handle only; drawing still targets the host canvas"}

    def delete_layer(self, handle):
        self.layers.pop(handle, None)
        return VM_GDI_SUCCEED, {}

    def fill_rect(self, handle, x, y, w, h):
        before = self.fb.px_writes
        n = self.fb.fill_rect(x, y, w, h)
        return VM_GDI_SUCCEED, {"handle": handle, "rect": [x, y, w, h],
                               "pixels_changed": n,
                               "clip": [self.fb.clip.x1, self.fb.clip.y1,
                                        self.fb.clip.x2, self.fb.clip.y2],
                               "skip_reason": None if n else "clipped/empty"}

    def rect_ex(self, handle, x, y, w, h):
        n = self.fb.draw_rect(x, y, w, h)
        return VM_GDI_SUCCEED, {"handle": handle, "rect": [x, y, w, h],
                               "pixels_changed": n,
                               "edge_rule": "UNVERIFIED: outline inside rect"}

    def draw_image_from_memory(self, handle, x, y, data, length):
        key = (hash(data), length)
        if key not in self.image_cache:
            try:
                img, info = decode_image(data[:length], "draw_image")
                self.image_cache[key] = (img, info)
            except ImageDecodeError as exc:
                self.errors.append(str(exc))
                return VM_GDI_FAILED, {"error": "decode", "detail": str(exc),
                                       "bytes": length}
        img, info = self.image_cache[key]
        digest_before = self.fb.region_digest()
        n, rect = self.fb.blit_rgba(img, x, y)
        return VM_GDI_SUCCEED, {
            "handle": handle, "x": x, "y": y, "img_len": length,
            "image": info, "pixels_changed": n,
            "dirty": rect, "digest_before": digest_before,
            "digest_after": self.fb.region_digest(),
            "skip_reason": None if n else "clipped/empty or fully transparent"}

    def get_screen_size(self):
        return (self.fb.w, self.fb.h), {}
