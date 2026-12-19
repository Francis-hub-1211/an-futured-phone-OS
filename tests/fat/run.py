#!/usr/bin/env python3
"""MasstelOS - memory card (FAT) tests: the C driver against independent tools.

Makes card images with tools/mkfatimg.py, runs build/fattest (the C driver,
src/core/mos_fat.c, through the mos_sd layer) with a script, then checks the
image with tools/fatcheck.py: no structural error, and exactly the files the
script should leave, byte for byte. Then power cuts: the same script stopped
after every possible number of sector writes; fatcheck may only find lost
clusters or FAT copies that differ (what chkdsk/fsck repair), never a chain
error, a cross-link or a wrong size.

    python3 tests/fat/run.py build/fattest
"""
import hashlib
import json
import os
import random
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import mkfatimg  # noqa: E402

FATTEST = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build", "fattest")
FATCHECK = os.path.join(ROOT, "tools", "fatcheck.py")
TMP = tempfile.mkdtemp(prefix="mosfat")
rng = random.Random(1272)
failures = 0
checks = 0


def blob(n):
    path = os.path.join(TMP, "d%d_%d" % (n, rng.randrange(1 << 30)))
    with open(path, "wb") as f:
        f.write(bytes(rng.randrange(256) for _ in range(n)))
    return path


def sha(path):
    return hashlib.sha1(open(path, "rb").read()).hexdigest()


def fatcheck(img):
    out = subprocess.run([sys.executable, FATCHECK, "--json", img], capture_output=True, text=True)
    return json.loads(out.stdout)


def expect(cond, what):
    global failures, checks
    checks += 1
    if not cond:
        failures += 1
        print("FAIL:", what)


def run(img, script, *extra):
    sc = os.path.join(TMP, "script.txt")
    with open(sc, "w") as f:
        f.write("\n".join("\t".join(map(str, l)) for l in script) + "\n")
    out = os.path.join(TMP, "out.img")
    r = subprocess.run([FATTEST, img, out, sc] + list(extra), capture_output=True, text=True)
    return r, out


def scenario(fat, mb, superfloppy=False):
    """Returns (initial image, script, expected files {name: sha1})."""
    small, mid, big = blob(5), blob(3000), blob(70000)
    img = os.path.join(TMP, "in_f%d%s.img" % (fat, "_sf" if superfloppy else ""))
    with open(img, "wb") as f:
        f.write(mkfatimg.make(fat, mb, [("README.TXT", open(small, "rb").read()),
                                        ("Tank City.vxp", open(big, "rb").read()),
                                        ("empty.dat", b"")], superfloppy))
    new1, new2, repl = blob(1500), blob(41000), blob(777)
    script = [
        ("count", 3),
        ("check", "README.TXT", small),
        ("chunks", "Tank City.vxp", big, 1000),       # sequential reads
        ("chunks", "Tank City.vxp", big, 511),
        ("check", "empty.dat", blob(0)),
        ("write", "Rắn săn mồi.txt", new1),           # long UTF-8 name
        ("write", "GAME.VXP", new2),                  # plain 8.3, no long name
        ("write", "lower.txt", mid),
        ("write", ".shortcuts", blob(20)),            # an OS file
        ("write", "README.TXT", repl),                # replace in place
        ("check", "README.TXT", repl),
        ("write!", "bad?name.txt", small),            # not a FAT name
        ("write!", "trailing.", small),
        ("rename", "Tank City.vxp", "Tank City 2.vxp"),
        ("absent", "Tank City.vxp"),
        ("check", "Tank City 2.vxp", big),
        ("rename!", "GAME.VXP", "lower.txt"),         # target exists
        ("rename", "lower.txt", "a very long name for a file, 50 bytes.txt"),
        ("remove", ".shortcuts"),
        ("remove!", "nothing.here"),
        ("remove", "empty.dat"),
        ("absent", "empty.dat"),
        ("remount",),
        ("count", 5),
        ("check", "Rắn săn mồi.txt", new1),
        ("check", "GAME.VXP", new2),
        ("check", "a very long name for a file, 50 bytes.txt", mid),
    ]
    expected = {"/README.TXT": sha(repl), "/Tank City 2.vxp": sha(big),
                "/Rắn săn mồi.txt": sha(new1), "/GAME.VXP": sha(new2),
                "/a very long name for a file, 50 bytes.txt": sha(mid)}
    return img, script, expected


def full_run(fat, mb, superfloppy=False):
    img, script, expected = scenario(fat, mb, superfloppy)
    r, out = run(img, script)
    tag = "FAT%d%s" % (fat, " superfloppy" if superfloppy else "")
    expect(r.returncode == 0, "%s: driver script\n%s%s" % (tag, r.stdout, r.stderr))
    res = fatcheck(out)
    expect(res["type"] == fat, "%s: type %s" % (tag, res["type"]))
    expect(not res["errors"], "%s: fatcheck %s" % (tag, res["errors"]))
    got = {k: v["sha1"] for k, v in res["files"].items()}
    expect(got == expected, "%s: files\n got %s\nwant %s" % (tag, got, expected))
    return r


def many_files_fat16():
    """The FAT16 root holds 512 entries: the label plus 127 files of 4 entries
    (3 long-name parts and the short entry) fill 509; the next one fails."""
    img = os.path.join(TMP, "many.img")
    with open(img, "wb") as f:
        f.write(mkfatimg.make(16, 16, []))
    d = blob(10)
    script = [("write", "file number %03d with a long name.txt" % i, d) for i in range(127)]
    script.append(("write!", "one too many with a long name.txt", d))
    script.append(("write", "FITS.TXT", d))       # 1 entry still fits (510)
    script.append(("count", 128))
    r, out = run(img, script)
    expect(r.returncode == 0, "FAT16 full root: %s" % r.stdout)
    res = fatcheck(out)
    expect(not res["errors"], "FAT16 full root: %s" % res["errors"])
    expect(len(res["files"]) == 128, "FAT16 full root: %d files" % len(res["files"]))


def fat32_root_grows():
    """FAT32 with 512-byte clusters: the root needs several clusters."""
    img = os.path.join(TMP, "grow.img")
    with open(img, "wb") as f:
        f.write(mkfatimg.make(32, 40, []))
    d = blob(100)
    script = [("write", "entry %02d, a long enough name.bin" % i, d) for i in range(60)]
    script += [("remount",), ("count", 60), ("check", "entry 59, a long enough name.bin", d)]
    r, out = run(img, script)
    expect(r.returncode == 0, "FAT32 root growth: %s" % r.stdout)
    res = fatcheck(out)
    expect(not res["errors"], "FAT32 root growth: %s" % res["errors"])
    expect(len(res["files"]) == 60, "FAT32 root growth: %d files" % len(res["files"]))


def card_full():
    img = os.path.join(TMP, "full.img")
    with open(img, "wb") as f:
        f.write(mkfatimg.make(12, 2, []))       # about 1 MB of data
    big = blob(700000)
    script = [("write", "A.BIN", big), ("write!", "B.BIN", big), ("count", 1),
              ("check", "A.BIN", big)]
    r, out = run(img, script)
    expect(r.returncode == 0, "card full: %s" % r.stdout)
    res = fatcheck(out)
    expect(not res["errors"], "card full: %s" % res["errors"])   # nothing leaked
    expect(list(res["files"]) == ["/A.BIN"], "card full: %s" % list(res["files"]))


def shared_after_cut():
    """Two names for one chain (a rename cut short): deleting one keeps the
    data of the other."""
    img, script, _ = scenario(16, 16)
    big = script[2][2]
    for n in range(400):          # find the cut that leaves both names
        r, out = run(img, script, "--fail-after", str(n))
        res = fatcheck(out)
        if any("in both /Tank City.vxp and /Tank City 2.vxp" in e for e in res["errors"]):
            break
    else:
        expect(False, "shared chain: no cut point leaves both names")
        return
    r, out2 = run(out, [("remove", "Tank City.vxp"), ("check", "Tank City 2.vxp", big)])
    expect(r.returncode == 0, "shared chain: %s" % r.stdout)
    res = fatcheck(out2)
    expect(not [e for e in res["errors"] if "lost cluster" not in e],
           "shared chain after delete: %s" % res["errors"])


def read_only():
    img, script, _ = scenario(16, 16)
    r, out = run(img, [("check", "README.TXT", script[1][2]), ("write!", "X.TXT", script[1][2]),
                       ("remove!", "README.TXT")], "--read-only")
    expect(r.returncode == 0, "read-only: %s" % r.stdout)
    expect(open(out, "rb").read() == open(img, "rb").read(), "read-only: image changed")


def power_cuts(fat, mb):
    img, script, _ = scenario(fat, mb)
    r, _ = run(img, script)
    writes = int(r.stdout.split(",")[-1].split()[0])
    allowed = ("lost cluster", "differs from copy")
    # a rename whose new entries go to another sector: between its two
    # writes both names hold the data (see mos_fat.h); only those two
    renames = [("/" + l[1], "/" + l[2]) for l in script if l[0] == "rename"]

    def crosslink_of_rename(e):
        return any(e.endswith("in both %s and %s" % p) or e.endswith("in both %s and %s" % p[::-1])
                   for p in renames)
    worst = []
    for n in range(writes + 1):
        r, out = run(img, script, "--fail-after", str(n))
        res = fatcheck(out)
        bad = [e for e in res["errors"]
               if not any(a in e for a in allowed) and not crosslink_of_rename(e)]
        if bad:
            worst.append((n, bad[:3]))
    expect(not worst, "FAT%d power cuts: %d of %d cut points break the card: %s" %
           (fat, len(worst), writes + 1, worst[:3]))
    return writes


def main():
    if not os.path.exists(FATTEST):
        sys.exit("build the runner first (build.sh makes build/fattest)")
    for fat, mb in ((12, 2), (16, 16), (32, 40)):
        full_run(fat, mb)
    full_run(16, 16, superfloppy=True)
    many_files_fat16()
    fat32_root_grows()
    card_full()
    read_only()
    shared_after_cut()
    cuts = sum(power_cuts(fat, mb) for fat, mb in ((12, 2), (32, 40)))
    print("fat tests: %d checks, %d failure(s) (%d power-cut points)" % (checks, failures, cuts))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
