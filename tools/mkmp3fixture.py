#!/usr/bin/env python3
"""Regenerates tests/mp3_fixture.h: small MP3 files made from synthetic tones,
for the tests of mos_mp3 and mos_clip. Needs ffmpeg with libmp3lame.
    python3 tools/mkmp3fixture.py
The hashes in tests/test_main.c belong to exactly these bytes: another encoder
version gives other bytes, so check the decoder against a reference decoder
(minimp3) before new hashes are put in.
"""
import os
import subprocess

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def enc(expr, seconds, rate, kbps, tags):
    cmd = ["ffmpeg", "-loglevel", "error", "-f", "lavfi",
           "-i", "aevalsrc=%s:s=%d:d=%s" % (expr, rate, seconds),
           "-map_metadata", "-1", "-fflags", "+bitexact", "-flags:a", "+bitexact"]
    if tags:
        cmd += ["-metadata", "title=test", "-id3v2_version", "3"]
    else:
        cmd += ["-write_xing", "0", "-id3v2_version", "0"]
    cmd += ["-c:a", "libmp3lame", "-b:a", "%dk" % kbps, "-f", "mp3", "-"]
    return subprocess.run(cmd, check=True, capture_output=True).stdout


FILES = {
    # the kind MRE games carry: MPEG-2.5, 8 kHz, mono
    "mp3_game": enc("0.5*sin(2*PI*1000*t)", 1.2, 8000, 8, False),
    # MPEG-1, joint stereo, short blocks at the bursts on the right
    "mp3_music": enc("0.4*sin(2*PI*1000*t)|0.6*sin(2*PI*2500*t)*lt(mod(t\\,0.1)\\,0.012)",
                     0.4, 44100, 64, False),
    # MPEG-2 with an ID3v2 tag and a Xing/Info frame
    "mp3_tagged": enc("0.3*sin(2*PI*600*t)", 0.9, 22050, 16, True),
}

out = ["/* MP3 files made from synthetic tones by tools/mkmp3fixture.py (LAME). */",
       "#ifndef MP3_FIXTURE_H", "#define MP3_FIXTURE_H", ""]
for name, data in FILES.items():
    out.append("static const unsigned char %s[%d] = {" % (name, len(data)))
    for i in range(0, len(data), 16):
        out.append("    " + ", ".join("0x%02x" % b for b in data[i:i + 16]) + ",")
    out.append("};")
    open("/tmp/%s.mp3" % name, "wb").write(data)
out += ["", "#endif /* MP3_FIXTURE_H */", ""]
open(os.path.join(HERE, "tests", "mp3_fixture.h"), "w").write("\n".join(out))
print({k: len(v) for k, v in FILES.items()})
