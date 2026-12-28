#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""sramtop.py OUT.sfc: a 32 KiB LoROM with 128 KiB of battery RAM that writes and reads back 8 KiB of it once a frame; the
sum becomes the backdrop colour.  For test/guard.sh: the core reports all 128 KiB to the frontend, and test/snesshot.c fills
them at the end (SNES_SAVERAM), so a block too small for them shows.  (A game cannot reach the upper half: upstream's SRAMMask
is 16 bits wide.)"""
import sys

c = bytes((
    0x78, 0x18, 0xfb,              # sei; clc; xce
    0xc2, 0x10, 0xe2, 0x20,        # rep #$10; sep #$20
    0xa9, 0x0f, 0x8d, 0x00, 0x21,  # lda #$0f; sta $2100
    0x64, 0x10, 0x64, 0x11,        # stz $10; stz $11
    # frame:
    0xa2, 0x00, 0x60,              # ldx #$6000
    # byte:
    0x8a, 0x45, 0x10,              # txa; eor $10
    0x9f, 0x00, 0x00, 0x73,        # sta $730000,x
    0xbf, 0x00, 0x00, 0x73,        # lda $730000,x
    0x65, 0x11, 0x85, 0x11,        # adc $11; sta $11
    0xe8, 0xe0, 0x00, 0x80,        # inx; cpx #$8000
    0xd0, 0xeb,                    # bne byte
    0x9c, 0x21, 0x21,              # stz $2121
    0xa5, 0x11, 0x8d, 0x22, 0x21,  # lda $11; sta $2122
    0x8d, 0x22, 0x21,              # sta $2122
    0xe6, 0x10,                    # inc $10
    0xad, 0x12, 0x42, 0x30, 0xfb,  # wait for the end of vblank
    0xad, 0x12, 0x42, 0x10, 0xfb,  # and for the next one
    0x80, 0xcf,                    # bra frame
))
assert c[-1] == (16 - len(c)) & 0xff and c[39] == (19 - 40) & 0xff   # the two loops
rom = bytearray(0x8000)
rom[:len(c)] = c
rom[0x7fc0:0x7fd5] = b'FROG2000 SRAMTOP'.ljust(21)
rom[0x7fd5:0x7fdc] = bytes((0x20, 0x02, 0x05, 0x07, 0x01, 0x33, 0x00))
for v in range(0x7fe0, 0x8000, 2):
    rom[v:v + 2] = b'\x00\x80'
rom[0x7fdc:0x7fe0] = b'\xff\xff\x00\x00'
s = sum(rom) & 0xffff
rom[0x7fdc:0x7fe0] = bytes(((s ^ 0xffff) & 255, (s ^ 0xffff) >> 8, s & 255, s >> 8))
open(sys.argv[1], 'wb').write(rom)
