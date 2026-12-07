#!/usr/bin/env python3
"""MasstelOS - report what a J2ME JAR expects from the runtime.

Reads every .class in a JAR, parses its constant pool, and lists the external
classes and methods it references (i.e. the API the runtime has to provide).
The payload's own bridge is just `mos/native`, so everything else here is a gap.

    python tools/midlet_scan.py game.jar
    python tools/midlet_scan.py game.jar --json out.json

This answers "how far is this game from running?" without running it: the
classes listed under `javax/microedition/...` are the MIDP surface that has to
exist before the interpreter can make progress.
"""
import argparse
import collections
import json
import struct
import sys
import zipfile

# Constant pool tag -> payload size in bytes (text and 8-byte entries differ).
CP_SIZES = {
    3: 4, 4: 4, 5: 8, 6: 8,
    7: 2, 8: 2, 9: 4, 10: 4, 11: 4, 12: 4, 15: 3, 16: 2,
    17: 4, 18: 4, 19: 2, 20: 2,
}
CP_TEXT = 1


class Model:
    """Just enough of a class file: its name and what it references."""

    def __init__(self, data):
        if data[:4] != b"\xca\xfe\xba\xbe":
            raise ValueError("not a class file")
        self.major, self.minor = struct.unpack(">HH", data[4:8])
        count = struct.unpack(">H", data[8:10])[0]
        pos = 10
        utf8 = {}
        classes = {}
        name_and_type = {}
        self.class_refs = []
        self.method_refs = []
        self.field_refs = []

        index = 1
        while index < count:
            tag = data[pos]
            pos += 1
            if tag == CP_TEXT:
                length = struct.unpack(">H", data[pos:pos + 2])[0]
                pos += 2
                utf8[index] = data[pos:pos + length].decode("utf-8", "replace")
                pos += length
            elif tag in CP_SIZES:
                size = CP_SIZES[tag]
                raw = data[pos:pos + size]
                pos += size
                if tag == 7:
                    classes[index] = struct.unpack(">H", raw)[0]
                elif tag == 12:
                    name_and_type[index] = struct.unpack(">HH", raw)
                elif tag in (9, 10, 11):
                    cls, nat = struct.unpack(">HH", raw)
                    entry = (cls, nat)
                    if tag == 9:
                        self.field_refs.append(entry)
                    else:
                        self.method_refs.append(entry)
            else:
                raise ValueError("unknown constant pool tag %d" % tag)
            index += 2 if tag in (5, 6) else 1

        # access_flags, this_class, super_class
        _, this_index, super_index = struct.unpack(">HHH", data[pos:pos + 6])

        def class_name(idx):
            return utf8.get(classes.get(idx, 0), "?")

        self.name = class_name(this_index)
        self.super_name = class_name(super_index)

        def resolve(entry):
            cls, nat = entry
            n, d = name_and_type[nat]
            return class_name(cls), utf8.get(n, "?"), utf8.get(d, "?")

        self.methods = [resolve(e) for e in self.method_refs]
        self.fields = [resolve(e) for e in self.field_refs]


def scan(jar_path):
    with zipfile.ZipFile(jar_path) as jar:
        names = jar.namelist()
        own = set()
        models = []
        for name in names:
            if not name.endswith(".class"):
                continue
            try:
                model = Model(jar.read(name))
            except (ValueError, struct.error) as exc:
                print("warning: %s: %s" % (name, exc), file=sys.stderr)
                continue
            own.add(model.name)
            models.append(model)

        external_classes = collections.Counter()
        external_methods = collections.Counter()
        for model in models:
            for cls, method, desc in model.methods:
                if cls in own:
                    continue
                external_classes[cls] += 1
                external_methods["%s.%s%s" % (cls, method, desc)] += 1
            if model.super_name and model.super_name not in own:
                external_classes[model.super_name] += 1

    return {
        "jar": jar_path,
        "jar_entries": len(names),
        "own_classes": sorted(own),
        "external_classes": external_classes.most_common(),
        "external_methods": external_methods.most_common(),
    }


def package_of(cls):
    return cls.rsplit("/", 1)[0] if "/" in cls else "(default)"


def report(result, limit):
    own = result["own_classes"]
    print("JAR:      %s" % result["jar"])
    print("Entrees:  %d, classes: %d" % (result["jar_entries"], len(own)))
    api = [c for c, count in result["external_classes"] if count > 0]
    packages = collections.Counter(package_of(c) for c in api)
    print("API classes referenced: %d, API methods: %d"
          % (len(api), len(result["external_methods"])))
    print("")
    print("By package:")
    for pkg, count in packages.most_common():
        print("  %-42s %d" % (pkg, count))
    print("")
    print("Top API methods (what the runtime must implement):")
    for name, count in result["external_methods"][:limit]:
        print("  %-64s x%d" % (name, count))
    print("")
    midp = [c for c in api if c.startswith("javax/microedition/")]
    print("MIDP classes needed: %d" % len(midp))
    if len(result["external_methods"]) > limit:
        print("(only the first %d methods shown)" % limit)


def main():
    parser = argparse.ArgumentParser(description="Report the API a J2ME JAR needs")
    parser.add_argument("jar")
    parser.add_argument("--json")
    parser.add_argument("--limit", type=int, default=40)
    args = parser.parse_args()

    try:
        result = scan(args.jar)
    except (OSError, zipfile.BadZipFile) as exc:
        print("error: %s: %s" % (args.jar, exc), file=sys.stderr)
        return 1

    if result["own_classes"] == []:
        print("error: no class files in %s" % args.jar, file=sys.stderr)
        return 1

    report(result, args.limit)
    if args.json:
        with open(args.json, "w", encoding="utf-8") as handle:
            json.dump(result, handle, indent=2)
        print("wrote %s" % args.json)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
