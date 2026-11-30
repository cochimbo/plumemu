#!/usr/bin/env python3
"""plumemu's own Atari 5200 BIOS: writes atari/src/core/bios5200.cpp.

The 5200 needs its 2K BIOS (F800-FFFF) to start a cartridge and to run its interrupts, and
games call into it at fixed addresses. This one is written from scratch: the same entry
points, RAM vectors (0200-020B), zero-page shadows and conventions as Atari's (as Dan Boris's
disassembly documents them), so that games run without the player's copy:

  FC00 IRQ: JMP (0200)          FC03 the IRQ dispatcher (POKEY's IRQST)
  FCA2 NMI: DLI -> (0206), VBI -> (0202)
  FCB2 XITVBL: PLA TAY PLA TAX PLA RTI   (FCB4: PLA TAX PLA RTI)
  FCB8 immediate VBI: clock, shadows, pots, then JMP (0204)
  FD02 keypad: KBCODE translated by the table at FD13, then JMP (020A) with X and Y pushed
  FD23 reset: (BFFE) at once if BFFD is FF, else the hardware cleared, the vectors set, the
       cartridge's title shown for two seconds, and (BFFE)
  F800 the character set (CHBASE F8)

Its own character set too (uppercase, digits, signs and lowercase, in Atari's internal order).
Run it again after changing it: python3 atari/tools/make_bios5200.py
"""
import os

# ---- A tiny 6502 assembler: two passes over a list of lines.
OPS = {
    'adc': {'imm': 0x69}, 'and': {'imm': 0x29}, 'bcc': {'rel': 0x90}, 'bcs': {'rel': 0xB0}, 'beq': {'rel': 0xF0},
    'bit': {'abs': 0x2C, 'zp': 0x24}, 'bmi': {'rel': 0x30}, 'bne': {'rel': 0xD0}, 'bpl': {'rel': 0x10},
    'bvc': {'rel': 0x50}, 'bvs': {'rel': 0x70}, 'clc': {'imp': 0x18}, 'cld': {'imp': 0xD8}, 'cli': {'imp': 0x58},
    'cmp': {'imm': 0xC9, 'zp': 0xC5, 'abs': 0xCD}, 'cpx': {'imm': 0xE0, 'zp': 0xE4}, 'cpy': {'imm': 0xC0},
    'dex': {'imp': 0xCA}, 'dey': {'imp': 0x88}, 'eor': {'zp': 0x45, 'imm': 0x49}, 'inc': {'zp': 0xE6},
    'inx': {'imp': 0xE8}, 'iny': {'imp': 0xC8}, 'jmp': {'abs': 0x4C, 'ind': 0x6C}, 'jsr': {'abs': 0x20},
    'lda': {'imm': 0xA9, 'zp': 0xA5, 'abs': 0xAD, 'absx': 0xBD, 'zpx': 0xB5, 'absy': 0xB9, 'indy': 0xB1},
    'ldx': {'imm': 0xA2, 'zp': 0xA6}, 'ldy': {'imm': 0xA0, 'zp': 0xA4}, 'lsr': {'imp': 0x4A}, 'nop': {'imp': 0xEA},
    'pha': {'imp': 0x48}, 'pla': {'imp': 0x68}, 'rti': {'imp': 0x40}, 'rts': {'imp': 0x60}, 'sei': {'imp': 0x78},
    'sta': {'zp': 0x85, 'abs': 0x8D, 'absx': 0x9D, 'zpx': 0x95, 'absy': 0x99, 'indy': 0x91},
    'stx': {'zp': 0x86, 'abs': 0x8E}, 'sty': {'zp': 0x84}, 'tax': {'imp': 0xAA}, 'tay': {'imp': 0xA8},
    'tsx': {'imp': 0xBA}, 'txa': {'imp': 0x8A}, 'txs': {'imp': 0x9A}, 'tya': {'imp': 0x98},
}
SIZE = {'imp': 1, 'imm': 2, 'zp': 2, 'zpx': 2, 'rel': 2, 'indy': 2, 'abs': 3, 'absx': 3, 'absy': 3, 'ind': 3}

rom = bytearray([0xFF]) * 0x800
BASE = 0xF800


def assemble(origin, lines, labels, pass_):
    """One pass: 0 finds the labels' addresses, 1 writes the bytes. Returns the end address."""
    if True:
        pc = origin
        for line in lines:
            if isinstance(line, str) and line.endswith(':'):
                labels[line[:-1]] = pc
                continue
            if line[0] == '.byte':
                data = line[1]
                if pass_:
                    for i, b in enumerate(data):
                        rom[pc - BASE + i] = b
                pc += len(data)
                continue
            op, mode = line[0], line[1]
            arg = line[2] if len(line) > 2 else None
            if pass_:
                value = labels[arg] if isinstance(arg, str) else arg
                code = OPS[op][mode]
                out = [code]
                if mode == 'rel':
                    off = value - (pc + 2)
                    assert -128 <= off <= 127, (op, arg, off)
                    out.append(off & 0xFF)
                elif SIZE[mode] == 2:
                    out.append(value & 0xFF)
                elif SIZE[mode] == 3:
                    out += [value & 0xFF, value >> 8]
                for i, b in enumerate(out):
                    rom[pc - BASE + i] = b
            pc += SIZE[mode]
    return pc


IRQST = IRQEN = 0xE80E
labels = {'XITVBL': 0xFCB2, 'POPXA': 0xFCB4, 'NMI': 0xFCA2, 'IRQ': 0xFC00, 'VBI': 0xFCB8, 'KEYPAD': 0xFD02,
          'KEYTAB': 0xFD13, 'RESET': 0xFD23, 'DLI': 0xFEA1, 'VECTORS': 0xFE95}

# ---- The code at its fixed addresses (each block checked against the next fixed one).
blocks = []
def block(origin, limit, lines):
    blocks.append((origin, limit, lines))

def irq_source(mask, vector, skip):
    # One IRQ source: its bit low in IRQST -> it is cleared (IRQEN without it, then the
    # shadow at 00 back) and its vector taken.
    return [('lda', 'imm', mask), ('bit', 'abs', IRQST), ('bne', 'rel', skip), ('lda', 'imm', mask ^ 0xFF),
            ('sta', 'abs', IRQEN), ('lda', 'zp', 0x00), ('sta', 'abs', IRQEN), ('jmp', 'ind', vector)]

# The second half of each routine goes to the free space from FD40 and FEA2.
main = [
    'IRQMAIN:',
    *irq_source(0x20, 0x0210, 'I1'), 'I1:',      # serial input
    *irq_source(0x80, 0x020C, 'I2'), 'I2:',      # break: the bottom buttons
    *irq_source(0x40, 0x0208, 'I3'), 'I3:',      # the keypad
    *irq_source(0x10, 0x0212, 'I4'), 'I4:',      # serial output ready
    *irq_source(0x08, 0x0214, 'I5'), 'I5:',      # serial output done
    *irq_source(0x01, 0x0216, 'I6'), 'I6:',      # timer 1
    *irq_source(0x02, 0x0218, 'I7'), 'I7:',      # timer 2
    *irq_source(0x04, 0x021A, 'I8'), 'I8:',      # timer 4
    # None of them: a BRK, or nothing.
    ('txa', 'imp'), ('pha', 'imp'), ('tsx', 'imp'), ('lda', 'absx', 0x0103), ('and', 'imm', 0x10),
    ('beq', 'rel', 'POPXA_NEAR'), ('jmp', 'ind', 0x020E),
    'POPXA_NEAR:', ('jmp', 'abs', 'POPXA'),

    'VBIMAIN:',
    ('inc', 'zp', 0x02), ('bne', 'rel', 'V1'), ('inc', 'zp', 0x04), ('inc', 'zp', 0x01),
    'V1:', ('lda', 'zp', 0x03), ('beq', 'rel', 'V2'), ('jmp', 'abs', 'XITVBL'),
    'V2:', ('lda', 'zp', 0x06), ('sta', 'abs', 0xD403), ('lda', 'zp', 0x05), ('sta', 'abs', 0xD402),
    ('lda', 'zp', 0x07), ('sta', 'abs', 0xD400),
    ('ldy', 'zp', 0x04), ('bpl', 'rel', 'V3'), ('ldy', 'imm', 0x80), ('sty', 'zp', 0x04),
    'V3:', ('ldx', 'imm', 0x08),
    'V4:', ('lda', 'zpx', 0x08), ('cpy', 'imm', 0x80), ('bcc', 'rel', 'V5'), ('eor', 'zp', 0x01), ('and', 'imm', 0xF6),
    'V5:', ('sta', 'absx', 0xC012), ('dex', 'imp'), ('bpl', 'rel', 'V4'),
    ('ldx', 'imm', 0x07),
    'V6:', ('lda', 'absx', 0xE800), ('sta', 'zpx', 0x11), ('dex', 'imp'), ('bpl', 'rel', 'V6'),
    ('sta', 'abs', 0xE80B), ('jmp', 'ind', 0x0204),
]
init = [
    'INIT:',
    ('ldx', 'imm', 0x00), ('lda', 'imm', 0x00),
    'C1:', ('sta', 'absx', 0xE800), ('sta', 'absx', 0xC000), ('sta', 'absx', 0xD400), ('sta', 'zpx', 0x00),
    ('inx', 'imp'), ('bne', 'rel', 'C1'),
    ('lda', 'imm', 0xF8), ('sta', 'abs', 0xD409),
    ('ldx', 'imm', 0x0B),
    'C2:', ('lda', 'absx', 'VECTORS'), ('sta', 'absx', 0x0200), ('dex', 'imp'), ('bpl', 'rel', 'C2'),
    # The rest of the vectors, which Atari's leaves as they were: to XITVBL's last part (an
    # RTI after A and X), so that an unexpected IRQ does no harm.
    ('ldx', 'imm', 0x0F),
    'C3:', ('lda', 'absx', 'MOREVECTORS'), ('sta', 'absx', 0x020C), ('dex', 'imp'), ('bpl', 'rel', 'C3'),
    # The title screen's display list, at 2000: blank lines, the cartridge's title (its 20
    # bytes at BFE8, already in screen codes with their colours) in mode 7, more blank, and
    # the jump back that waits for the vertical blank.
    ('ldx', 'imm', 'DLEND_LEN'),
    'C4:', ('lda', 'absx', 'DLIST'), ('sta', 'absx', 0x2000), ('dex', 'imp'), ('bpl', 'rel', 'C4'),
    ('lda', 'imm', 0x00), ('sta', 'zp', 0x05), ('lda', 'imm', 0x20), ('sta', 'zp', 0x06),
    ('lda', 'imm', 0x22), ('sta', 'zp', 0x07),
    ('ldx', 'imm', 0x04),
    'C5:', ('lda', 'absx', 'COLOURS'), ('sta', 'zpx', 0x0C), ('dex', 'imp'), ('bpl', 'rel', 'C5'),
    ('lda', 'imm', 0xC0), ('sta', 'abs', 0xD40E),
    ('lda', 'imm', 0x02), ('sta', 'abs', 0xE80F),
    # Two seconds (120 frames) of the title.
    ('lda', 'imm', 0x00), ('sta', 'zp', 0x02),
    'C6:', ('lda', 'zp', 0x02), ('cmp', 'imm', 120), ('bne', 'rel', 'C6'),
    ('jmp', 'ind', 0xBFFE),

    'MOREVECTORS:', ('.byte', [0xB4, 0xFC] * 8),
    'COLOURS:', ('.byte', [0x28, 0x0E, 0x96, 0x46, 0x00]),
    'DLIST:', ('.byte', [0x70] * 8 + [0x70, 0x70, 0x47, 0xE8, 0xBF] + [0x70] * 4 + [0x41, 0x00, 0x20]),
]
labels['DLEND_LEN'] = 8 + 5 + 4 + 3 - 1

block(0xFC00, 0xFC03, [('jmp', 'ind', 0x0200)])
block(0xFC03, 0xFCA2, [('pha', 'imp'), ('jmp', 'abs', 'IRQMAIN')])
block(0xFCA2, 0xFCB8, [
    ('bit', 'abs', 0xD40F), ('sta', 'abs', 0xD40F), ('bmi', 'rel', 'N1'), ('bvc', 'rel', 'N2'), ('jmp', 'ind', 0x0202),
    'N1:', ('jmp', 'ind', 0x0206),
    'XITVBL_:', ('pla', 'imp'), ('tay', 'imp'), 'POPXA_:', ('pla', 'imp'), ('tax', 'imp'), ('pla', 'imp'), 'N2:', ('rti', 'imp')])
block(0xFCB8, 0xFD02, [('pha', 'imp'), ('txa', 'imp'), ('pha', 'imp'), ('tya', 'imp'), ('pha', 'imp'), ('jmp', 'abs', 'VBIMAIN')])
block(0xFD02, 0xFD13, [('txa', 'imp'), ('pha', 'imp'), ('tya', 'imp'), ('pha', 'imp'), ('lda', 'abs', 0xE809), ('lsr', 'imp'),
                       ('and', 'imm', 0x0F), ('tax', 'imp'), ('lda', 'absx', 'KEYTAB'), ('jmp', 'ind', 0x020A)])
block(0xFD13, 0xFD23, [('.byte', [0xFF, 0x0B, 0x00, 0x0A, 0x0E, 0x09, 0x08, 0x07, 0x0D, 0x06, 0x05, 0x04, 0x0C, 0x03, 0x02, 0x01])])
block(0xFD23, 0xFD40, [('sei', 'imp'), ('cld', 'imp'), ('ldx', 'imm', 0xFF), ('txs', 'imp'), ('lda', 'abs', 0xBFFD),
                       ('cmp', 'imm', 0xFF), ('bne', 'rel', 'R1'), ('jmp', 'ind', 0xBFFE), 'R1:', ('jmp', 'abs', 'INIT')])
block(0xFD40, 0xFE95, main)
block(0xFE95, 0xFEA1, [('.byte', [0x03, 0xFC, 0xB8, 0xFC, 0xB2, 0xFC, 0xA1, 0xFE, 0x02, 0xFD, 0xB2, 0xFC])])
block(0xFEA1, 0xFEA2, [('rti', 'imp')])  # the default DLI: nothing
block(0xFEA2, 0xFFFA, init)
block(0xFFFA, 0x10000, [('.byte', [0xA2, 0xFC, 0x23, 0xFD, 0x00, 0xFC])])

fixed = []
for pass_ in (0, 1):
    for origin, limit, lines in blocks:
        end = assemble(origin, lines, labels, pass_)
        assert end <= limit, (hex(origin), hex(end), hex(limit))
        if pass_:
            fixed.append((origin, end))
assert labels['XITVBL_'] == 0xFCB2 and labels['POPXA_'] == 0xFCB4 and labels['N2'] == 0xFCB7

# ---- The character set: 8x8, in Atari's internal order (00-3F: space to underscore;
# 40-5F: graphics, left blank but for a few; 60-7F: lowercase).
GLYPHS = {
    ' ': "........", '!': "...##...|...##...|...##...|...##...|........|...##...",
    '"': ".##.##..|.##.##..|.#..#...", '#': "..#..#..|.######.|..#..#..|..#..#..|.######.|..#..#..",
    '$': "...#....|..####..|.#.#....|..###...|...#.#..|.####...|...#....",
    '%': ".##...#.|.##..#..|....#...|...#....|..#..##.|.#...##.",
    '&': "..##....|.#..#...|..##....|.#..#.#.|.#...#..|..###.#.",
    "'": "...##...|...##...|..##....", '(': "....##..|...##...|..##....|..##....|...##...|....##..",
    ')': "..##....|...##...|....##..|....##..|...##...|..##....",
    '*': "........|.#.#.#..|..###...|.#####..|..###...|.#.#.#..", '+': "........|...##...|...##...|.######.|...##...|...##...",
    ',': "........|........|........|........|...##...|...##...|..##....", '-': "........|........|........|.######.",
    '.': "........|........|........|........|...##...|...##...", '/': ".....##.|....##..|...##...|..##....|.##.....|##......",
    '0': "..####..|.##..##.|.##.###.|.###.##.|.##..##.|..####..", '1': "...##...|..###...|...##...|...##...|...##...|.######.",
    '2': "..####..|.##..##.|....##..|...##...|..##....|.######.", '3': ".######.|....##..|...##...|....##..|.##..##.|..####..",
    '4': "....##..|...###..|..####..|.##.##..|.######.|....##..", '5': ".######.|.##.....|.#####..|.....##.|.##..##.|..####..",
    '6': "..####..|.##.....|.#####..|.##..##.|.##..##.|..####..", '7': ".######.|.....##.|....##..|...##...|..##....|..##....",
    '8': "..####..|.##..##.|..####..|.##..##.|.##..##.|..####..", '9': "..####..|.##..##.|..#####.|.....##.|....##..|..###...",
    ':': "........|...##...|...##...|........|...##...|...##...", ';': "........|...##...|...##...|........|...##...|..##....",
    '<': "....##..|...##...|..##....|...##...|....##..", '=': "........|........|.######.|........|.######.",
    '>': "..##....|...##...|....##..|...##...|..##....", '?': "..####..|.##..##.|....##..|...##...|........|...##...",
    '@': "..####..|.##..##.|.##.###.|.##.###.|.##.....|..####..",
    'A': "...##...|..####..|.##..##.|.##..##.|.######.|.##..##.", 'B': ".#####..|.##..##.|.#####..|.##..##.|.##..##.|.#####..",
    'C': "..####..|.##..##.|.##.....|.##.....|.##..##.|..####..", 'D': ".####...|.##.##..|.##..##.|.##..##.|.##.##..|.####...",
    'E': ".######.|.##.....|.#####..|.##.....|.##.....|.######.", 'F': ".######.|.##.....|.#####..|.##.....|.##.....|.##.....",
    'G': "..#####.|.##.....|.##.....|.##.###.|.##..##.|..#####.", 'H': ".##..##.|.##..##.|.######.|.##..##.|.##..##.|.##..##.",
    'I': ".######.|...##...|...##...|...##...|...##...|.######.", 'J': ".....##.|.....##.|.....##.|.....##.|.##..##.|..####..",
    'K': ".##..##.|.##.##..|.####...|.####...|.##.##..|.##..##.", 'L': ".##.....|.##.....|.##.....|.##.....|.##.....|.######.",
    'M': ".##...##|.###.###|.#######|.##.#.##|.##...##|.##...##", 'N': ".##..##.|.###.##.|.######.|.######.|.##.###.|.##..##.",
    'O': "..####..|.##..##.|.##..##.|.##..##.|.##..##.|..####..", 'P': ".#####..|.##..##.|.##..##.|.#####..|.##.....|.##.....",
    'Q': "..####..|.##..##.|.##..##.|.##..##.|.##.##..|..##.##.", 'R': ".#####..|.##..##.|.##..##.|.#####..|.##.##..|.##..##.",
    'S': "..####..|.##.....|..####..|.....##.|.....##.|..####..", 'T': ".######.|...##...|...##...|...##...|...##...|...##...",
    'U': ".##..##.|.##..##.|.##..##.|.##..##.|.##..##.|.######.", 'V': ".##..##.|.##..##.|.##..##.|.##..##.|..####..|...##...",
    'W': ".##...##|.##...##|.##.#.##|.#######|.###.###|.##...##", 'X': ".##..##.|.##..##.|..####..|..####..|.##..##.|.##..##.",
    'Y': ".##..##.|.##..##.|..####..|...##...|...##...|...##...", 'Z': ".######.|....##..|...##...|..##....|.##.....|.######.",
    '[': "..####..|..##....|..##....|..##....|..##....|..####..", '\\': ".##.....|..##....|...##...|....##..|.....##.",
    ']': "..####..|....##..|....##..|....##..|....##..|..####..", '^': "...#....|..###...|.##.##..|##...##.",
    '_': "........|........|........|........|........|........|########",
}
LOWER = {
    'a': "........|..####..|.....##.|..#####.|.##..##.|..#####.", 'b': ".##.....|.#####..|.##..##.|.##..##.|.##..##.|.#####..",
    'c': "........|..####..|.##.....|.##.....|.##.....|..####..", 'd': ".....##.|..#####.|.##..##.|.##..##.|.##..##.|..#####.",
    'e': "........|..####..|.##..##.|.######.|.##.....|..####..", 'f': "...###..|..##....|.#####..|..##....|..##....|..##....",
    'g': "........|..#####.|.##..##.|.##..##.|..#####.|.....##.|.#####..", 'h': ".##.....|.#####..|.##..##.|.##..##.|.##..##.|.##..##.",
    'i': "...##...|........|..###...|...##...|...##...|..####..", 'j': ".....##.|........|.....##.|.....##.|.....##.|.##..##.|..####..",
    'k': ".##.....|.##..##.|.##.##..|.####...|.##.##..|.##..##.", 'l': "..###...|...##...|...##...|...##...|...##...|..####..",
    'm': "........|.##..##.|.#######|.#######|.##.#.##|.##...##", 'n': "........|.#####..|.##..##.|.##..##.|.##..##.|.##..##.",
    'o': "........|..####..|.##..##.|.##..##.|.##..##.|..####..", 'p': "........|.#####..|.##..##.|.##..##.|.#####..|.##.....|.##.....",
    'q': "........|..#####.|.##..##.|.##..##.|..#####.|.....##.|.....##.", 'r': "........|.#####..|.##..##.|.##.....|.##.....|.##.....",
    's': "........|..#####.|.##.....|..####..|.....##.|.#####..", 't': "..##....|.######.|..##....|..##....|..##....|...###..",
    'u': "........|.##..##.|.##..##.|.##..##.|.##..##.|..#####.", 'v': "........|.##..##.|.##..##.|.##..##.|..####..|...##...",
    'w': "........|.##...##|.##.#.##|.#######|..#####.|..##.##.", 'x': "........|.##..##.|..####..|...##...|..####..|.##..##.",
    'y': "........|.##..##.|.##..##.|.##..##.|..#####.|....##..|.####...", 'z': "........|.######.|....##..|...##...|..##....|.######.",
}


def glyph(art):
    rows = art.split('|') if art else []
    rows = rows + ['........'] * (8 - len(rows))
    return [int(r.replace('#', '1').replace('.', '0'), 2) for r in rows[:8]]


font = []
for code in range(128):
    if code < 0x40:
        font += glyph(GLYPHS.get(chr(code + 0x20), ''))
    elif code < 0x60:
        font += glyph({0x55: "########|########|########|########|########|########|########|########",  # a full block
                       0x54: "........|........|...##...|..####..|..####..|...##...",  # a ball
                       }.get(code, ''))
    else:
        c = chr(code)
        font += glyph(LOWER.get(c, GLYPHS.get(c, '')))
rom[0:0x400] = bytes(font)

used = sorted(fixed)
here = os.path.dirname(os.path.abspath(__file__))
out = os.path.join(here, '..', 'src', 'core', 'bios5200.cpp')
with open(out, 'w', newline='\n') as f:
    f.write('// plumemu\'s own Atari 5200 BIOS (F800-FFFF), written by atari/tools/make_bios5200.py: do\n'
            '// not change it here. Its entry points and conventions are Atari\'s; its code and its\n'
            '// character set are plumemu\'s.\n')
    f.write('#include "atari5200.h"\n\nnamespace plumatari {\n\nconst uint8_t kBios5200[0x800] = {\n')
    for i in range(0, 0x800, 16):
        f.write('    ' + ', '.join('0x%02X' % b for b in rom[i:i + 16]) + ',\n')
    f.write('};\n\n}  // namespace plumatari\n')
print('wrote', os.path.normpath(out), 'code', ', '.join('%04X-%04X' % (a, b - 1) for a, b in used))
