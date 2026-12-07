#!/usr/bin/env python3
"""MasstelOS - pull a MIDlet out of a JAR and turn it into a class blob.

J2ME games ship as JARs: a zip with META-INF/MANIFEST.MF naming the MIDlet class
(MIDlet-1: Name, Icon, com/example/Game). This tool reads the manifest, reports
what the game needs, and writes the main class out for the payload.

    python tools/jar2blob.py game.jar --class-out build/game.class

Note: the payload's interpreter cannot run most real MIDlets yet (no MIDP class
library, no objects/arrays). This tool exists so the packaging pipeline and the
manifest parsing are real, and so you can inspect what a specific game requires
before the class library work starts.
"""
import argparse
import os
import struct
import sys
import zipfile


def parse_manifest(text):
    """Parses MANIFEST.MF into a dict of the main section."""
    fields = {}
    last_key = None
    for raw_line in text.splitlines():
        if not raw_line.strip():
            if fields:
                break  # first section only
            continue
        if raw_line.startswith(" ") and last_key:
            fields[last_key] += raw_line[1:]
            continue
        if ":" in raw_line:
            key, value = raw_line.split(":", 1)
            last_key = key.strip()
            fields[last_key] = value.strip()
    return fields


def main():
    parser = argparse.ArgumentParser(description="Extract the main MIDlet class from a JAR")
    parser.add_argument("jar")
    parser.add_argument("--class-out")
    args = parser.parse_args()

    with zipfile.ZipFile(args.jar) as jar:
        names = jar.namelist()
        try:
            manifest_text = jar.read("META-INF/MANIFEST.MF").decode("utf-8", "replace")
        except KeyError:
            print("error: no META-INF/MANIFEST.MF", file=sys.stderr)
            return 1
        fields = parse_manifest(manifest_text)

        midlet = fields.get("MIDlet-1")
        if not midlet:
            print("error: manifest has no MIDlet-1", file=sys.stderr)
            return 1
        parts = [p.strip() for p in midlet.split(",")]
        if len(parts) < 3:
            print("error: MIDlet-1 must be 'Name, Icon, Class'", file=sys.stderr)
            return 1
        name, icon, cls = parts[0], parts[1], parts[2]
        class_path = cls.replace(".", "/") + ".class"
        if class_path not in names:
            print("error: %s not found in the JAR" % class_path, file=sys.stderr)
            return 1
        blob = jar.read(class_path)

        print("MIDlet: %s" % name)
        print("Class:  %s" % cls)
        print("Icon:   %s" % (icon or "-"))
        print("Size:   %d bytes" % len(blob))
        print("JAR:    %d entries, %d bytes" % (len(names), os.path.getsize(args.jar)))

        classes = [n for n in names if n.endswith(".class")]
        images = [n for n in names if n.lower().endswith((".png", ".gif", ".jpg"))]
        print("Classes: %d, images: %d" % (len(classes), len(images)))

        if args.class_out:
            os.makedirs(os.path.dirname(os.path.abspath(args.class_out)), exist_ok=True)
            with open(args.class_out, "wb") as handle:
                handle.write(blob)
            print("wrote %s" % args.class_out)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
