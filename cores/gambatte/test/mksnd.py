#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# mksnd.py OUT.gb [cgb]: a DMG/CGB sound stress ROM for the gambatte mono gate.
# Plays a table of "scenes" (register writes, then N frames), looping.
# Loud scenes hard-pan all four channels to one side at NR50=0x77.
import sys
out = sys.argv[1]; cgb = len(sys.argv) > 2 and sys.argv[2] == 'cgb'
rom = bytearray(32768)
rom[0x100:0x104] = bytes([0x00, 0xC3, 0x50, 0x01])
rom[0x134:0x13C] = b'SNDCLIP\0'
rom[0x143] = 0x80 if cgb else 0x00
code = bytearray()
def emit(*b): code.extend(b)
base = 0x150
SCENES = 0x400
emit(0xF3)                       # di
emit(0x31, 0xFE, 0xFF)           # ld sp,$FFFE
emit(0x3E, 0x80, 0xE0, 0x26)     # NR52 = $80
reset = base + len(code)
emit(0x21, SCENES & 0xFF, SCENES >> 8)  # ld hl,SCENES
scene = base + len(code)
emit(0x2A, 0xB7)                 # ld a,(hl+); or a
emit(0x28, 0)                    # jr z,reset (patched)
jz_reset = len(code) - 1
emit(0x47)                       # ld b,a
regs = base + len(code)
emit(0x2A, 0xB7)                 # ld a,(hl+); or a
emit(0x28, 0)                    # jr z,wait (patched)
jz_wait = len(code) - 1
emit(0x4F, 0x2A, 0xE2)           # ld c,a; ld a,(hl+); ld ($FF00+c),a
emit(0x18, (regs - (base + len(code) + 2)) & 0xFF)  # jr regs
wait = base + len(code)
code[jz_wait] = (wait - (base + jz_wait + 1)) & 0xFF
w1 = base + len(code)
emit(0xF0, 0x44, 0xFE, 144)      # ldh a,(LY); cp 144
emit(0x20, (w1 - (base + len(code) + 2)) & 0xFF)
w2 = base + len(code)
emit(0xF0, 0x44, 0xFE, 144)
emit(0x28, (w2 - (base + len(code) + 2)) & 0xFF)
emit(0x05)                       # dec b
emit(0x20, (w1 - (base + len(code) + 2)) & 0xFF)
emit(0x18, (scene - (base + len(code) + 2)) & 0xFF)
code[jz_reset] = (reset - (base + jz_reset + 1)) & 0xFF
rom[base:base + len(code)] = code

def loud(nr51, f12, f3, nr50=0x77, noise=0x70, duty=0x80, vol=0xF0):
    w = [(0x1A, 0x00)]                                  # ch3 DAC off for wave RAM
    w += [(0x30 + i, 0xFF if i < 8 else 0x00) for i in range(16)]
    w += [(0x24, nr50), (0x25, nr51)]
    w += [(0x10, 0x00), (0x11, duty), (0x12, vol), (0x13, f12 & 0xFF), (0x14, 0x80 | f12 >> 8)]
    w += [(0x16, duty), (0x17, vol), (0x18, f12 & 0xFF), (0x19, 0x80 | f12 >> 8)]
    w += [(0x1A, 0x80), (0x1B, 0x00), (0x1C, 0x20), (0x1D, f3 & 0xFF), (0x1E, 0x80 | f3 >> 8)]
    w += [(0x20, 0x00), (0x21, vol), (0x22, noise), (0x23, 0x80)]
    return w

def silent_dac(nr51, nr50=0x77):
    # all DACs on at envelope volume 0: every channel sits at -15*outBase
    w = [(0x1A, 0x00)] + [(0x30 + i, 0xFF if i < 8 else 0x00) for i in range(16)]
    w += [(0x24, nr50), (0x25, nr51)]
    w += [(0x10, 0x00), (0x11, 0xC0), (0x12, 0x08), (0x13, 0x00), (0x14, 0x80)]
    w += [(0x16, 0xC0), (0x17, 0x08), (0x18, 0x00), (0x19, 0x80)]
    w += [(0x1A, 0x80), (0x1B, 0x00), (0x1C, 0x00), (0x1D, 0x00), (0x1E, 0x80)]
    w += [(0x20, 0x00), (0x21, 0x08), (0x22, 0x00), (0x23, 0x80)]
    return w
def jump():
    # all four to volume 15 at once (75% duty, 64 Hz; wave starts on the 0xF half)
    return [(0x12, 0xF0), (0x17, 0xF0), (0x21, 0xF0), (0x1C, 0x20),
            (0x14, 0x80), (0x19, 0x80), (0x23, 0x80), (0x1E, 0x80)]
pop = []
for side in (0x0F, 0xF0, 0x0F, 0x3F):
    pop += [(60, silent_dac(side)), (20, jump())]
scenes = pop + [
    (100, loud(0x0F, 0x600, 0x700)),          # all four right only, 256 Hz
    (100, loud(0xF0, 0x000, 0x400)),          # all four left only, 64 Hz / 32 Hz
    (100, loud(0x3C, 0x600, 0x700)),          # ch1,2 left; ch3,4 right
    (100, loud(0x1F, 0x700, 0x780)),          # ch1 both, rest right
    (100, loud(0xFF, 0x600, 0x700)),          # symmetric
    (100, loud(0xFF, 0x000, 0x400, nr50=0x70)),  # left vol 8, right vol 1
    (100, loud(0x07, 0x000, 0x400, noise=0x00)), # ch1-3 right, ch4 nowhere
    (100, loud(0xE0, 0x000, 0x400, duty=0x00)),  # 12.5% duty, ch2-4 left
    (100, loud(0x0F, 0x000, 0x000)),          # very low, right
    (100, loud(0xF0, 0x7C0, 0x7E0)),          # high pitch, left
]
data = bytearray()
for n, w in scenes:
    data.append(n)
    for r, v in w:
        assert r != 0
        data += bytes([r, v])
    data.append(0)
data.append(0)
assert SCENES + len(data) < 0x8000
rom[SCENES:SCENES + len(data)] = data
x = 0
for i in range(0x134, 0x14D):
    x = (x - rom[i] - 1) & 0xFF
rom[0x14D] = x
g = sum(rom) - rom[0x14E] - rom[0x14F]
rom[0x14E] = (g >> 8) & 0xFF; rom[0x14F] = g & 0xFF
open(out, 'wb').write(rom)
