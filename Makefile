# Optional Makefile wrapper. build.sh is the canonical entry point (it also
# handles the Python/Zig lookup), but `make` users get the same steps here.
PYTHON ?= python
export PYTHONPATH := .tools/py

ZIG := $(PYTHON) -m ziglang cc
CFLAGS := -std=c11 -Wall -Wextra -O2 -Isrc/include
COMMON := src/core/mos_string.c src/core/mos_printf.c src/core/mos_log.c \
          src/ui/fb.c src/ui/font5x7.c src/ui/image.c src/ui/launcher.c \
          src/jvm/classfile.c src/jvm/vm.c src/jvm/natives.c src/jvm/game.c
ARMFLAGS := -target arm-freestanding-eabi -mcpu=cortex_a7 -marm -mfloat-abi=soft \
            -ffreestanding -fno-builtin -fno-pic -fno-stack-protector \
            -nostdlib -DMOS_FREESTANDING -O2 -Isrc/include

.PHONY: all host test arm image ui clean

all: host test arm image ui

host: build/moshost

test: build/mostest
	./build/mostest

arm: build/masstelos.bin

image: build/games.img

ui: build/frame.png

build:
	mkdir -p build tests/data

tests/data/sample.class: build
	$(PYTHON) tools/mkclass.py --out-dir tests/data

tests/data/noentry.class: tests/data/sample.class

build/moshost: tests/data/sample.class $(COMMON) src/platform/host/host_main.c
	$(ZIG) $(CFLAGS) -o $@ $(COMMON) src/platform/host/host_main.c

build/mostest: tests/data/sample.class $(COMMON) tests/test_main.c
	$(ZIG) $(CFLAGS) -o $@ $(COMMON) tests/test_main.c

build/masstelos.elf: $(COMMON) src/platform/arm/arm_main.c src/boot/start_arm.S
	$(ZIG) $(ARMFLAGS) -Wl,-T,src/boot/link.ld -Wl,--gc-sections \
		-o $@ src/boot/start_arm.S $(COMMON) src/platform/arm/arm_main.c

build/masstelos.bin: build/masstelos.elf
	$(PYTHON) tools/elf2bin.py $< $@

build/games.img: tests/data/noentry.class
	$(PYTHON) tools/mkimage.py --out $@ \
		--game "SAMPLE:tests/data/sample.class" \
		--game "NOENTRY:tests/data/noentry.class"

build/frame.ppm: build/moshost build/games.img
	./build/moshost --image build/games.img --ppm $@ >/dev/null

build/frame.png: build/frame.ppm
	$(PYTHON) tools/fb2png.py $< $@

clean:
	rm -rf build tests/data
