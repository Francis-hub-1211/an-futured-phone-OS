#!/usr/bin/env python3
"""MasstelOS - assemble the test class files.

Writes real Java class files (major version 52, no StackMapTable needed for
straight-line + branch code) so the C parser and interpreter can be tested
against something javac would accept.

    python tools/mkclass.py --out-dir tests/data

Produces:
    sample.class   class Sample    sum()I  fib(I)I  useNative()I  counter()I
                                   draw()V  run()I
    noentry.class  class NoEntry   value()I   (used to test the entry check)
"""
import argparse
import os
import struct

UTF8 = 1
INTEGER = 3
CLASS = 7
FIELDREF = 9
METHODREF = 10
NAME_AND_TYPE = 12

BRANCH_OPS = {
    "ifeq": 0x99, "ifne": 0x9A, "iflt": 0x9B, "ifge": 0x9C, "ifgt": 0x9D, "ifle": 0x9E,
    "if_icmpeq": 0x9F, "if_icmpne": 0xA0, "if_icmplt": 0xA1,
    "if_icmpge": 0xA2, "if_icmpgt": 0xA3, "if_icmple": 0xA4,
    "goto": 0xA7,
}

OPS = dict(BRANCH_OPS)
OPS.update({
    "nop": 0x00, "aconst_null": 0x01, "iconst_m1": 0x02, "iconst_0": 0x03,
    "iconst_1": 0x04, "iconst_2": 0x05, "iconst_3": 0x06, "iconst_4": 0x07,
    "iconst_5": 0x08,
    "bipush": 0x10, "sipush": 0x11, "ldc": 0x12,
    "iload": 0x15, "iload_0": 0x1A, "iload_1": 0x1B, "iload_2": 0x1C, "iload_3": 0x1D,
    "istore": 0x36, "istore_0": 0x3B, "istore_1": 0x3C, "istore_2": 0x3D, "istore_3": 0x3E,
    "pop": 0x57, "dup": 0x59,
    "iadd": 0x60, "isub": 0x64, "imul": 0x68, "idiv": 0x6C, "irem": 0x70, "ineg": 0x74,
    "ishl": 0x78, "ishr": 0x7A, "iushr": 0x7C, "iand": 0x7E, "ior": 0x80, "ixor": 0x82,
    "iinc": 0x84,
    "ireturn": 0xAC, "return": 0xB1,
    "getstatic": 0xB2, "putstatic": 0xB3, "invokestatic": 0xB8,
})


class Asm:
    """Just enough assembler for the test classes."""

    def __init__(self):
        self.buf = bytearray()
        self.labels = {}
        self.fixups = []

    def label(self, name):
        self.labels[name] = len(self.buf)

    def op(self, name, *operands):
        code = OPS[name]
        self.buf.append(code)
        if name in BRANCH_OPS:
            self.fixups.append((len(self.buf), operands[0]))
            self.buf += b"\x00\x00"
        elif name == "bipush":
            self.buf += struct.pack(">b", operands[0])
        elif name == "sipush":
            self.buf += struct.pack(">h", operands[0])
        elif name == "iinc":
            self.buf += struct.pack(">Bb", operands[0], operands[1])
        elif name in ("iload", "istore", "ldc"):
            self.buf += struct.pack(">B", operands[0])
        elif name in ("getstatic", "putstatic", "invokestatic"):
            self.buf += struct.pack(">H", operands[0])
        else:
            if operands:
                raise ValueError("opcode %s takes no operands" % name)

    def finish(self):
        for pos, label in self.fixups:
            if label not in self.labels:
                raise ValueError("undefined label %r" % (label,))
            offset = self.labels[label] - (pos - 1)
            if not -32768 <= offset <= 32767:
                raise ValueError("branch out of range")
            struct.pack_into(">h", self.buf, pos, offset)
        return bytes(self.buf)


class Pool:
    def __init__(self):
        self.entries = [None]
        self.cache = {}

    def _add(self, key, payload):
        if key in self.cache:
            return self.cache[key]
        self.entries.append(payload)
        index = len(self.entries) - 1
        self.cache[key] = index
        return index

    def utf8(self, text):
        raw = text.encode("utf-8")
        return self._add(("utf8", text), bytes([UTF8]) + struct.pack(">H", len(raw)) + raw)

    def integer(self, value):
        return self._add(("int", value), bytes([INTEGER]) + struct.pack(">i", value))

    def cls(self, name):
        return self._add(("class", name), bytes([CLASS]) + struct.pack(">H", self.utf8(name)))

    def nat(self, name, desc):
        return self._add(("nat", name, desc),
                         bytes([NAME_AND_TYPE]) + struct.pack(">HH", self.utf8(name), self.utf8(desc)))

    def methodref(self, owner, name, desc):
        return self._add(("mref", owner, name, desc),
                         bytes([METHODREF]) + struct.pack(">HH", self.cls(owner), self.nat(name, desc)))

    def fieldref(self, owner, name, desc):
        return self._add(("fref", owner, name, desc),
                         bytes([FIELDREF]) + struct.pack(">HH", self.cls(owner), self.nat(name, desc)))

    def serialise(self):
        return struct.pack(">H", len(self.entries)) + b"".join(self.entries[1:])


def build_class(name, methods, fields=(), super_name="java/lang/Object", pool=None):
    if pool is None:
        pool = Pool()
    pool.utf8("Code")
    # Register the class references before the pool is serialised: any constant
    # added afterwards would get an index past cp_count.
    pool.cls(name)
    pool.cls(super_name)
    for field_name, field_desc in fields:
        pool.utf8(field_name)
        pool.utf8(field_desc)
    for method in methods:
        pool.utf8(method["name"])
        pool.utf8(method["desc"])

    out = bytearray(b"\xca\xfe\xba\xbe")
    out += struct.pack(">HH", 0, 52)  # minor 0, major 52 (Java 8)
    out += pool.serialise()
    out += struct.pack(">HHH", 0x0021, pool.cls(name), pool.cls(super_name))  # ACC_PUBLIC|SUPER

    out += struct.pack(">H", 0)  # interfaces
    out += struct.pack(">H", len(fields))
    for field_name, field_desc in fields:
        out += struct.pack(">HHHH", 0x0008, pool.utf8(field_name), pool.utf8(field_desc), 0)

    out += struct.pack(">H", len(methods))
    for method in methods:
        code = method.get("code")
        attr_count = 1 if code is not None else 0
        out += struct.pack(">HHHH", method.get("access", 0x0008),
                           pool.utf8(method["name"]), pool.utf8(method["desc"]), attr_count)
        if code is not None:
            body = struct.pack(">HHI", method["max_stack"], method["max_locals"], len(code))
            body += code + struct.pack(">HH", 0, 0)  # no exception table, no attributes
            out += struct.pack(">HI", pool.utf8("Code"), 2 + 2 + 4 + len(code) + 2 + 2)
            out += body
    out += struct.pack(">H", 0)  # class attributes
    return bytes(out)


def build_sample():
    pool = Pool()
    fill_rect = pool.methodref("mos/native", "fillRect", "(IIIII)V")
    present = pool.methodref("mos/native", "present", "()V")
    ticks = pool.methodref("mos/native", "ticks", "()I")
    fib_ref = pool.methodref("Sample", "fib", "(I)I")
    hits = pool.fieldref("Sample", "hits", "I")
    pool.utf8("run")
    pool.utf8("()I")
    pool.utf8("draw")
    pool.utf8("()V")

    # static int sum() { int s = 0; for (int i = 1; i <= 10; i++) s += i; return s; }
    a = Asm()
    a.op("iconst_0")
    a.op("istore_1")
    a.op("iconst_1")
    a.op("istore_2")
    a.label("loop")
    a.op("iload_2")
    a.op("bipush", 10)
    a.op("if_icmpgt", "end")
    a.op("iload_1")
    a.op("iload_2")
    a.op("iadd")
    a.op("istore_1")
    a.op("iinc", 2, 1)
    a.op("goto", "loop")
    a.label("end")
    a.op("iload_1")
    a.op("ireturn")

    # static int fib(int n) { if (n < 2) return n; return fib(n-1) + fib(n-2); }
    b = Asm()
    b.op("iload_0")
    b.op("iconst_2")
    b.op("if_icmpge", "rec")
    b.op("iload_0")
    b.op("ireturn")
    b.label("rec")
    b.op("iload_0")
    b.op("iconst_1")
    b.op("isub")
    b.op("invokestatic", fib_ref)
    b.op("iload_0")
    b.op("iconst_2")
    b.op("isub")
    b.op("invokestatic", fib_ref)
    b.op("iadd")
    b.op("ireturn")

    # static int useNative() { return mos.native.ticks() + 1; }
    c = Asm()
    c.op("invokestatic", ticks)
    c.op("iconst_1")
    c.op("iadd")
    c.op("ireturn")

    # static int counter() { hits = hits + 1; return hits; }
    d = Asm()
    d.op("getstatic", hits)
    d.op("iconst_1")
    d.op("iadd")
    d.op("dup")
    d.op("putstatic", hits)
    d.op("ireturn")

    # static void draw() { fillRect(0x07E0, 0, 0, 240, 320); present(); }
    e = Asm()
    e.op("sipush", 0x07E0)
    e.op("iconst_0")
    e.op("iconst_0")
    e.op("sipush", 240)
    e.op("sipush", 320)
    e.op("invokestatic", fill_rect)
    e.op("invokestatic", present)
    e.op("return")

    # static int run() { draw(); return 7; }
    f = Asm()
    f.op("invokestatic", pool.methodref("Sample", "draw", "()V"))
    f.op("bipush", 7)
    f.op("ireturn")

    methods = [
        {"name": "sum", "desc": "()I", "max_stack": 2, "max_locals": 3, "code": a.finish()},
        {"name": "fib", "desc": "(I)I", "max_stack": 4, "max_locals": 1, "code": b.finish()},
        {"name": "useNative", "desc": "()I", "max_stack": 2, "max_locals": 0, "code": c.finish()},
        {"name": "counter", "desc": "()I", "max_stack": 2, "max_locals": 0, "code": d.finish()},
        {"name": "draw", "desc": "()V", "max_stack": 6, "max_locals": 0, "code": e.finish()},
        {"name": "run", "desc": "()I", "max_stack": 2, "max_locals": 0, "code": f.finish()},
    ]
    return build_class("Sample", methods, fields=[("hits", "I")], pool=pool)


def build_noentry():
    pool = Pool()
    g = Asm()
    g.op("bipush", 42)
    g.op("ireturn")
    methods = [{"name": "value", "desc": "()I", "max_stack": 1, "max_locals": 0, "code": g.finish()}]
    return build_class("NoEntry", methods)


def main():
    parser = argparse.ArgumentParser(description="Build MasstelOS test class files")
    parser.add_argument("--out-dir", default="tests/data")
    args = parser.parse_args()
    os.makedirs(args.out_dir, exist_ok=True)
    for name, blob in (("sample.class", build_sample()), ("noentry.class", build_noentry())):
        path = os.path.join(args.out_dir, name)
        with open(path, "wb") as handle:
            handle.write(blob)
        print("%s (%d bytes)" % (path, len(blob)))


if __name__ == "__main__":
    main()
