#!/usr/bin/env python3
"""Tests for the MasstelOS PC tools (no phone needed).

    python -m unittest discover -s tests/python -v
"""
import os
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import fb2png  # noqa: E402
import jar2blob  # noqa: E402
import mkgame  # noqa: E402
import mkimage  # noqa: E402
import mkdhtb  # noqa: E402


class ImageFormatTests(unittest.TestCase):
    def test_roundtrip(self):
        games = [("SNAKE", b"\xca\xfe\xba\xbeAAAA"), ("BLOCKS", b"BBBB")]
        image = mkimage.build_image(games)
        parsed = mkimage.parse_image(image)
        self.assertEqual(parsed["count"], 2)
        self.assertEqual(parsed["games"][0]["name"], "SNAKE")
        self.assertEqual(parsed["games"][0]["blob"], b"\xca\xfe\xba\xbeAAAA")
        self.assertEqual(parsed["games"][1]["name"], "BLOCKS")
        self.assertEqual(parsed["games"][1]["blob"], b"BBBB")

    def test_blobs_are_four_byte_aligned(self):
        image = mkimage.build_image([("A", b"x"), ("B", b"y")])
        parsed = mkimage.parse_image(image)
        for game in parsed["games"]:
            self.assertEqual(game["offset"] % 4, 0)

    def test_truncated_image_is_rejected(self):
        image = mkimage.build_image([("A", b"1234")])
        with self.assertRaises(ValueError):
            mkimage.parse_image(image[:-1])

    def test_bad_magic(self):
        image = b"NOTANIMG" + b"\x00" * 16
        with self.assertRaises(ValueError):
            mkimage.parse_image(image)

    def test_name_is_truncated_to_31_bytes(self):
        image = mkimage.build_image([("X" * 40, b"ab")])
        parsed = mkimage.parse_image(image)
        self.assertEqual(len(parsed["games"][0]["name"]), 31)

    def test_cli_writes_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = os.path.join(tmp, "games.img")
            class_path = os.path.join(tmp, "Game.class")
            with open(class_path, "wb") as handle:
                handle.write(b"\xca\xfe\xba\xbe" + b"\x00" * 12)
            rc = subprocess.call([sys.executable, os.path.join(ROOT, "tools", "mkimage.py"),
                                  "--out", out, "--game", "TEST:" + class_path])
            self.assertEqual(rc, 0)
            with open(out, "rb") as handle:
                parsed = mkimage.parse_image(handle.read())
            self.assertEqual(parsed["games"][0]["name"], "TEST")


class ManifestTests(unittest.TestCase):
    def test_parse_midlet(self):
        text = ("MIDlet-Name: Snake\r\n"
                "MIDlet-Vendor: Someone\r\n"
                "MIDlet-1: Snake, /icon.png, com.example.Snake\r\n"
                "\r\n"
                "MIDlet-2: Ignored, , com.example.Other\r\n")
        fields = jar2blob.parse_manifest(text)
        self.assertEqual(fields["MIDlet-Name"], "Snake")
        self.assertEqual(fields["MIDlet-1"], "Snake, /icon.png, com.example.Snake")
        self.assertNotIn("MIDlet-2", fields)

    def test_continuation_lines(self):
        text = "MIDlet-1: Long Name, , com.example.\r\n Game\r\n"
        fields = jar2blob.parse_manifest(text)
        self.assertEqual(fields["MIDlet-1"], "Long Name, , com.example.Game")

    def test_cli_extracts_class(self):
        with tempfile.TemporaryDirectory() as tmp:
            jar_path = os.path.join(tmp, "game.jar")
            out = os.path.join(tmp, "game.class")
            class_bytes = b"\xca\xfe\xba\xbe" + b"\x00" * 20
            with zipfile.ZipFile(jar_path, "w") as jar:
                jar.writestr("META-INF/MANIFEST.MF",
                             "MIDlet-1: Demo, , com/example/Demo\r\n")
                jar.writestr("com/example/Demo.class", class_bytes)
                jar.writestr("com/example/Helper.class", class_bytes)
            rc = subprocess.call([sys.executable, os.path.join(ROOT, "tools", "jar2blob.py"),
                                  jar_path, "--class-out", out])
            self.assertEqual(rc, 0)
            with open(out, "rb") as handle:
                self.assertEqual(handle.read(), class_bytes)


class SnakeGameTests(unittest.TestCase):
    def test_emits_a_run_entry_class(self):
        blob = mkgame.build_snake()
        self.assertEqual(blob[:4], b"\xca\xfe\xba\xbe")
        self.assertIn(b"Snake", blob)
        self.assertIn(b"mos/native", blob)
        # 20 body segments + 8 state fields; the interpreter caps classes at 64.
        self.assertLessEqual(mkgame.SEGMENTS + 8, 64)

    def test_food_position_is_a_parameter(self):
        default = mkgame.build_snake()
        elsewhere = mkgame.build_snake(3, 4)
        # Sizes can differ by an instruction width (bipush vs sipush), so only
        # the content has to change.
        self.assertNotEqual(default, elsewhere)
        self.assertEqual(default[:4], elsewhere[:4])

    def test_cli_writes_class(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = os.path.join(tmp, "snake.class")
            rc = subprocess.call([sys.executable, os.path.join(ROOT, "tools", "mkgame.py"),
                                  "--out", out])
            self.assertEqual(rc, 0)
            with open(out, "rb") as handle:
                self.assertEqual(handle.read(4), b"\xca\xfe\xba\xbe")


class DhtbTests(unittest.TestCase):
    def test_header_layout(self):
        image = mkdhtb.build(b"\x11" * 32)
        self.assertEqual(len(image), 0x200 + 32)
        self.assertEqual(struct.unpack_from("<I", image, 0)[0], 0x42544844)
        self.assertEqual(struct.unpack_from("<I", image, 4)[0], 1)
        self.assertEqual(struct.unpack_from("<I", image, 0x30)[0], 32)
        self.assertEqual(image[0x200:], b"\x11" * 32)

    def test_cli_writes_image(self):
        with tempfile.TemporaryDirectory() as tmp:
            raw = os.path.join(tmp, "payload.bin")
            out = os.path.join(tmp, "payload.dhtb")
            with open(raw, "wb") as handle:
                handle.write(b"\xaa" * 8)
            rc = subprocess.call([sys.executable, os.path.join(ROOT, "tools", "mkdhtb.py"),
                                  raw, out])
            self.assertEqual(rc, 0)
            with open(out, "rb") as handle:
                data = handle.read()
            self.assertEqual(struct.unpack_from("<I", data, 0x30)[0], 8)
            self.assertEqual(data[0x200:], b"\xaa" * 8)


class FlashToolTests(unittest.TestCase):
    def run_tool(self, *args):
        return subprocess.run([sys.executable, os.path.join(ROOT, "tools", "flash.py"), *args],
                              capture_output=True, text=True)

    def test_dry_run_prints_commands_and_touches_nothing(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = os.path.join(tmp, "payload.dhtb")
            image = os.path.join(tmp, "games.img")
            with open(binary, "wb") as handle:
                handle.write(mkdhtb.build(b"\x00" * 64))
            with open(image, "wb") as handle:
                handle.write(mkimage.build_image([("A", b"1234")]))
            result = self.run_tool("payload", "--bin", binary, "--image", image,
                                   "--execute", "--backup-dir", tmp)
            self.assertEqual(result.returncode, 0)
            self.assertIn("write_memory", result.stdout)
            self.assertIn("0x80100000", result.stdout)
            self.assertIn("0x80100200", result.stdout)
            self.assertIn("0x80800000", result.stdout)

    def test_rejects_flat_binary(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = os.path.join(tmp, "payload.bin")
            image = os.path.join(tmp, "games.img")
            with open(binary, "wb") as handle:
                handle.write(b"\x00" * 64)
            with open(image, "wb") as handle:
                handle.write(mkimage.build_image([("A", b"1234")]))
            result = self.run_tool("payload", "--bin", binary, "--image", image,
                                   "--backup-dir", tmp)
            self.assertEqual(result.returncode, 1)
            self.assertIn("not a DHTB image", result.stderr)

    def test_refuses_without_backup(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = os.path.join(tmp, "payload.dhtb")
            image = os.path.join(tmp, "games.img")
            with open(binary, "wb") as handle:
                handle.write(mkdhtb.build(b"\x00" * 64))
            with open(image, "wb") as handle:
                handle.write(mkimage.build_image([("A", b"1234")]))
            result = self.run_tool("payload", "--bin", binary, "--image", image,
                                   "--backup-dir", tmp, "--run")
            self.assertEqual(result.returncode, 1)
            self.assertIn("refusing to upload", result.stderr)

    def test_rejects_non_image(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = os.path.join(tmp, "payload.dhtb")
            image = os.path.join(tmp, "bad.img")
            for path, payload in ((binary, mkdhtb.build(b"\x00" * 16)),
                                  (image, b"NOTANIMG" + b"\x00" * 16)):
                with open(path, "wb") as handle:
                    handle.write(payload)
            result = self.run_tool("payload", "--bin", binary, "--image", image,
                                   "--backup-dir", tmp)
            self.assertEqual(result.returncode, 1)
            self.assertIn("not a MOSIMG01 image", result.stderr)

    def test_backup_skips_existing_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name, _ in [("boot0", 0), ("boot1", 0), ("kernel", 0), ("user", 0)]:
                with open(os.path.join(tmp, name + ".bin"), "wb") as handle:
                    handle.write(b"dump")
            result = self.run_tool("backup", "--out", tmp)
            self.assertEqual(result.returncode, 0)
            self.assertIn("keeping existing", result.stdout)


class PngTests(unittest.TestCase):
    def test_ppm_to_png(self):
        with tempfile.TemporaryDirectory() as tmp:
            ppm = os.path.join(tmp, "f.ppm")
            png = os.path.join(tmp, "f.png")
            width, height = 4, 3
            pixels = bytes([255, 0, 0] * (width * height))
            with open(ppm, "wb") as handle:
                handle.write(b"P6\n%d %d\n255\n" % (width, height) + pixels)
            rc = subprocess.call([sys.executable, os.path.join(ROOT, "tools", "fb2png.py"), ppm, png])
            self.assertEqual(rc, 0)
            with open(png, "rb") as handle:
                data = handle.read()
            self.assertTrue(data.startswith(b"\x89PNG"))
            self.assertEqual(struct.unpack(">II", data[16:24]), (width, height))


if __name__ == "__main__":
    unittest.main()
