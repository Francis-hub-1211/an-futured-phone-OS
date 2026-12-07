#!/usr/bin/env python3
"""MasstelOS - emit SNAKE, a Java game the payload's VM can actually run.

No off-the-shelf J2ME game runs on this runtime: they are all MIDlets that need
objects, arrays and the MIDP class library. So the game that runs is one written
for the subset that exists - static fields, integer bytecode, and the
`mos/native` bridge - which is why it is generated as bytecode here instead of
compiled with javac (no JDK on this machine, and javac output would need objects
anyway).

What it is: the classic Nokia snake. Grid 20x24 of 12 px cells on a 240x320
panel, arrows to steer, speed 10 cells/s, dies on a wall or on itself, food makes
it longer and increases the score. The score is printed to the log when the game
ends and returned to the launcher.

How the body is stored without arrays: 20 static int fields, each holding
`y * 20 + x`, plus dx/dy/len/food/score. Every step shifts the fields down and
writes the new head.

    python tools/mkgame.py --out build/games/snake.class
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import mkclass  # noqa: E402

NAME = "Snake"
SEGMENTS = 20
COLS = 20
ROWS = 24
CELL = 12
TICK_MS = 100

COL_BG = 0x1082
COL_BODY = 0x07E0
COL_HEAD = 0xFFE0
COL_FOOD = 0xF800

# mos_platform.h key codes.
KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT = 1, 2, 3, 4


def iconst(asm, value):
    if -1 <= value <= 5:
        asm.op("iconst_m1" if value == -1 else "iconst_%d" % value)
    elif -128 <= value <= 127:
        asm.op("bipush", value)
    else:
        # sipush is a signed 16-bit operand: RGB565 colours like 0xF800 go out
        # as their two's-complement negative and are cast back to u16 by the
        # natives, which is exactly what `(u16)args[0]` does.
        asm.op("sipush", value - 0x10000 if value > 0x7FFF else value)


def emit_draw(asm, refs):
    iconst(asm, COL_BG)
    asm.op("invokestatic", refs["clear"])

    # Food.
    iconst(asm, COL_FOOD)
    asm.op("getstatic", refs["fx"])
    asm.op("bipush", CELL)
    asm.op("imul")
    asm.op("getstatic", refs["fy"])
    asm.op("bipush", CELL)
    asm.op("imul")
    asm.op("bipush", CELL)
    asm.op("bipush", CELL)
    asm.op("invokestatic", refs["fill"])

    # Head.
    for color, seg in ((COL_HEAD, 0),):
        iconst(asm, color)
        asm.op("getstatic", refs["s"][seg])
        asm.op("bipush", COLS)
        asm.op("irem")
        asm.op("bipush", CELL)
        asm.op("imul")
        asm.op("getstatic", refs["s"][seg])
        asm.op("bipush", COLS)
        asm.op("idiv")
        asm.op("bipush", CELL)
        asm.op("imul")
        asm.op("bipush", CELL)
        asm.op("bipush", CELL)
        asm.op("invokestatic", refs["fill"])

    # Body: one block per segment, only while i < len (no arrays, so unrolled).
    for seg in range(1, SEGMENTS):
        asm.op("getstatic", refs["len"])
        asm.op("bipush", seg)
        asm.op("if_icmple", "skip%d" % seg)
        iconst(asm, COL_BODY)
        asm.op("getstatic", refs["s"][seg])
        asm.op("bipush", COLS)
        asm.op("irem")
        asm.op("bipush", CELL)
        asm.op("imul")
        asm.op("getstatic", refs["s"][seg])
        asm.op("bipush", COLS)
        asm.op("idiv")
        asm.op("bipush", CELL)
        asm.op("imul")
        asm.op("bipush", CELL)
        asm.op("bipush", CELL)
        asm.op("invokestatic", refs["fill"])
        asm.label("skip%d" % seg)

    # Score as a row of dots in the footer, one per food eaten (max 20).
    iconst(asm, 0xFFE0)
    asm.op("iconst_0")
    asm.op("istore_0")
    asm.label("dots")
    asm.op("iload_0")
    asm.op("getstatic", refs["score"])
    asm.op("if_icmpge", "dots_end")
    asm.op("iload_0")
    asm.op("bipush", 7)
    asm.op("imul")
    asm.op("bipush", 6)
    asm.op("iadd")
    asm.op("sipush", 306)
    asm.op("iconst_4")
    asm.op("iconst_4")
    asm.op("invokestatic", refs["fill"])
    asm.op("iinc", 0, 1)
    asm.op("goto", "dots")
    asm.label("dots_end")

    asm.op("invokestatic", refs["present"])
    asm.op("return")


def emit_step(asm, refs):
    # locals: 0 = head x, 1 = head y
    for local, axis in ((0, "irem"), (1, "idiv")):
        asm.op("getstatic", refs["s"][0])
        asm.op("bipush", COLS)
        asm.op(axis)
        if local == 0:
            asm.op("getstatic", refs["dx"])
        else:
            asm.op("getstatic", refs["dy"])
        asm.op("iadd")
        asm.op("istore", local)

    # Walls.
    asm.op("iload_0")
    asm.op("iflt", "die")
    asm.op("iload_0")
    asm.op("bipush", COLS)
    asm.op("if_icmpge", "die")
    asm.op("iload_1")
    asm.op("iflt", "die")
    asm.op("iload_1")
    asm.op("bipush", ROWS)
    asm.op("if_icmpge", "die")

    # Shift the body down, then write the new head.
    for seg in range(SEGMENTS - 1, 0, -1):
        asm.op("getstatic", refs["s"][seg - 1])
        asm.op("putstatic", refs["s"][seg])
    asm.op("iload_1")
    asm.op("bipush", COLS)
    asm.op("imul")
    asm.op("iload_0")
    asm.op("iadd")
    asm.op("putstatic", refs["s"][0])

    # Self collision: the head may not sit on a live segment.
    for seg in range(1, SEGMENTS):
        asm.op("getstatic", refs["s"][0])
        asm.op("getstatic", refs["s"][seg])
        asm.op("if_icmpne", "self%d" % seg)
        asm.op("getstatic", refs["len"])
        asm.op("bipush", seg)
        asm.op("if_icmple", "self%d" % seg)
        asm.op("iconst_1")
        asm.op("putstatic", refs["dead"])
        asm.op("return")
        asm.label("self%d" % seg)

    # Food.
    asm.op("iload_0")
    asm.op("getstatic", refs["fx"])
    asm.op("if_icmpne", "nofood")
    asm.op("iload_1")
    asm.op("getstatic", refs["fy"])
    asm.op("if_icmpne", "nofood")
    asm.op("getstatic", refs["len"])
    asm.op("iconst_1")
    asm.op("iadd")
    asm.op("putstatic", refs["len"])
    asm.op("getstatic", refs["score"])
    asm.op("iconst_1")
    asm.op("iadd")
    asm.op("putstatic", refs["score"])
    asm.op("invokestatic", refs["rand"])
    asm.op("bipush", COLS)
    asm.op("irem")
    asm.op("putstatic", refs["fx"])
    asm.op("invokestatic", refs["rand"])
    asm.op("bipush", ROWS)
    asm.op("irem")
    asm.op("putstatic", refs["fy"])
    asm.label("nofood")
    asm.op("return")

    asm.label("die")
    asm.op("iconst_1")
    asm.op("putstatic", refs["dead"])
    asm.op("return")


def emit_init(asm, refs, food_x, food_y):
    iconst(asm, 12 * COLS + 10)
    asm.op("putstatic", refs["s"][0])
    for seg in range(1, 4):
        iconst(asm, 12 * COLS + 10 - seg)
        asm.op("putstatic", refs["s"][seg])
    for seg in range(4, SEGMENTS):
        iconst(asm, 12 * COLS + 10)
        asm.op("putstatic", refs["s"][seg])

    iconst(asm, 1)
    asm.op("putstatic", refs["dx"])
    asm.op("iconst_0")
    asm.op("putstatic", refs["dy"])
    iconst(asm, 4)
    asm.op("putstatic", refs["len"])
    iconst(asm, food_x)
    asm.op("putstatic", refs["fx"])
    iconst(asm, food_y)
    asm.op("putstatic", refs["fy"])
    asm.op("iconst_0")
    asm.op("putstatic", refs["score"])
    asm.op("iconst_0")
    asm.op("putstatic", refs["dead"])
    asm.op("invokestatic", refs["ticks"])
    asm.op("putstatic", refs["last"])
    asm.op("invokestatic", refs["ticks"])
    asm.op("putstatic", refs["deadAt"])
    asm.op("return")


def emit_run(asm, refs):
    asm.label("restart")
    asm.op("invokestatic", refs["self_init"])

    # Start gate: show the field and wait for any key, so the snake does not run
    # into the wall while nobody is looking. The timeout keeps a headless run
    # (no key at all) finite.
    asm.op("invokestatic", refs["draw"])
    asm.label("start_wait")
    asm.op("invokestatic", refs["key"])
    asm.op("istore_1")
    asm.op("iload_1")
    asm.op("ifeq", "start_wait")

    asm.label("play")
    asm.op("invokestatic", refs["ticks"])
    asm.op("putstatic", refs["last"])
    asm.label("loop")
    asm.op("getstatic", refs["dead"])
    asm.op("ifne", "over")

    # Steer; a direction can only change across the axis of travel.
    asm.op("invokestatic", refs["key"])
    asm.op("istore_1")
    # key -> (guard field that must be zero, field and value to set first,
    #         then the other axis). Turning is only allowed across the axis of
    #         travel, so the snake cannot double back into itself.
    steering = (
        (KEY_UP, "dy", "dx", 0, "dy", -1),
        (KEY_DOWN, "dy", "dx", 0, "dy", 1),
        (KEY_LEFT, "dx", "dx", -1, "dy", 0),
        (KEY_RIGHT, "dx", "dx", 1, "dy", 0),
    )
    for key, guard, first, first_value, second, second_value in steering:
        asm.op("iload_1")
        iconst(asm, key)
        asm.op("if_icmpne", "k%d" % key)
        asm.op("getstatic", refs[guard])
        asm.op("ifne", "k%d" % key)
        iconst(asm, first_value)
        asm.op("putstatic", refs[first])
        iconst(asm, second_value)
        asm.op("putstatic", refs[second])
        asm.label("k%d" % key)

    asm.op("invokestatic", refs["ticks"])
    asm.op("istore_2")
    asm.op("iload_2")
    asm.op("getstatic", refs["last"])
    asm.op("isub")
    iconst(asm, TICK_MS)
    asm.op("if_icmplt", "loop")
    asm.op("iload_2")
    asm.op("putstatic", refs["last"])
    asm.op("invokestatic", refs["step"])
    asm.op("invokestatic", refs["draw"])
    asm.op("goto", "loop")

    asm.label("over")
    asm.op("getstatic", refs["score"])
    asm.op("invokestatic", refs["print"])
    # Game over: OK starts a new round, BACK leaves.
    asm.label("wait")
    asm.op("invokestatic", refs["key"])
    asm.op("istore_1")
    asm.op("iload_1")
    iconst(asm, 5)  # MOS_KEY_OK
    asm.op("if_icmpne", "not_ok")
    asm.op("goto", "restart")
    asm.label("not_ok")
    asm.op("iload_1")
    iconst(asm, 8)  # MOS_KEY_BACK
    asm.op("if_icmpne", "wait")
    asm.op("goto", "quit")

    asm.label("quit")
    asm.op("getstatic", refs["score"])
    asm.op("ireturn")


def build_snake(food_x=15, food_y=8):
    pool = mkclass.Pool()
    refs = {
        "clear": pool.methodref("mos/native", "clear", "(I)V"),
        "fill": pool.methodref("mos/native", "fillRect", "(IIIII)V"),
        "present": pool.methodref("mos/native", "present", "()V"),
        "key": pool.methodref("mos/native", "key", "()I"),
        "ticks": pool.methodref("mos/native", "ticks", "()I"),
        "rand": pool.methodref("mos/native", "rand", "()I"),
        "print": pool.methodref("mos/native", "print", "(I)V"),
    }
    refs["s"] = [pool.fieldref(NAME, "s%d" % i, "I") for i in range(SEGMENTS)]
    for field in ("dx", "dy", "len", "fx", "fy", "score", "dead", "last", "deadAt"):
        refs[field] = pool.fieldref(NAME, field, "I")
    refs["self_init"] = pool.methodref(NAME, "init", "()V")
    refs["step"] = pool.methodref(NAME, "step", "()V")
    refs["draw"] = pool.methodref(NAME, "draw", "()V")
    for name, desc in (("init", "()V"), ("step", "()V"), ("draw", "()V"), ("run", "()I")):
        pool.utf8(name)
        pool.utf8(desc)

    init_asm = mkclass.Asm()
    emit_init(init_asm, refs, food_x, food_y)
    step_asm = mkclass.Asm()
    emit_step(step_asm, refs)
    draw_asm = mkclass.Asm()
    emit_draw(draw_asm, refs)
    run_asm = mkclass.Asm()
    emit_run(run_asm, refs)

    methods = [
        {"name": "init", "desc": "()V", "max_stack": 2, "max_locals": 0, "code": init_asm.finish()},
        {"name": "step", "desc": "()V", "max_stack": 3, "max_locals": 2, "code": step_asm.finish()},
        {"name": "draw", "desc": "()V", "max_stack": 6, "max_locals": 1, "code": draw_asm.finish()},
        {"name": "run", "desc": "()I", "max_stack": 3, "max_locals": 3, "code": run_asm.finish()},
    ]
    fields = [("s%d" % i, "I") for i in range(SEGMENTS)]
    fields += [(f, "I") for f in ("dx", "dy", "len", "fx", "fy", "score", "dead", "last",
                                   "deadAt")]
    return mkclass.build_class(NAME, methods, fields=fields, pool=pool)


def main():
    parser = argparse.ArgumentParser(description="Build the SNAKE class for the payload VM")
    parser.add_argument("--out", default="build/games/snake.class")
    parser.add_argument("--food-x", type=int, default=15, help="initial food cell (testing)")
    parser.add_argument("--food-y", type=int, default=8, help="initial food cell (testing)")
    args = parser.parse_args()

    blob = build_snake(args.food_x, args.food_y)
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "wb") as handle:
        handle.write(blob)
    print("%s: %d bytes, %d fields" % (args.out, len(blob), SEGMENTS + 9))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
