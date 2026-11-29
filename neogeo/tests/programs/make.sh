#!/bin/sh
# Rebuilds programs.h from the sources here (needs binutils-m68k-linux-gnu and z80asm). The
# tests use programs.h, so neither is needed to build them.
set -e
cd "$(dirname "$0")"
m68k-linux-gnu-as -m68000 -o bios.o bios.s && m68k-linux-gnu-ld -e 0 -Ttext=0xC00000 -o bios.elf bios.o
m68k-linux-gnu-as -m68000 -o game.o game.s && m68k-linux-gnu-ld -e 0 -Ttext=0 -o game.elf game.o
m68k-linux-gnu-objcopy -O binary bios.elf bios.bin
m68k-linux-gnu-objcopy -O binary game.elf game.bin
z80asm -o sound.bin sound.asm
python3 - <<'PY'
out = ["// Made by make.sh from bios.s, game.s and sound.asm: do not edit.", "#pragma once", "#include <cstdint>", ""]
for name in ("bios", "game", "sound"):
    data = open(name + ".bin", "rb").read()
    out.append("constexpr uint8_t k%sProgram[] = {" % name.capitalize())
    for i in range(0, len(data), 16):
        out.append("    " + ", ".join("0x%02X" % b for b in data[i:i + 16]) + ",")
    out.append("};")
open("programs.h", "w").write("\n".join(out) + "\n")
PY
rm -f *.o *.elf *.bin
