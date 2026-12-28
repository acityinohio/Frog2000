#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""A made-up Super NES game with a battery (LoROM, 32 KiB ROM, 32 KiB SRAM)
for the save scenarios: it writes its whole battery RAM once at the start and
then every `every` frames (each time other bytes), and changes the colour of
the screen every frame.  Nothing of any real game is in it.

    python3 sramrom.py OUT.smc [EVERY]
"""
import struct
import sys


def rom(every=512):
    if every & (every - 1) or not 64 <= every <= 32768:
        raise ValueError("every: a power of two, 64..32768")
    c = bytearray()

    def e(*b):
        c.extend(b)
        return len(c)
    e(0x78, 0x18, 0xFB, 0xC2, 0x30)             # sei clc xce; rep #$30
    e(0xA2, 0xFF, 0x1F, 0x9A)                   # ldx #$1fff; txs
    e(0xA9, 0x00, 0x00, 0x85, 0x10)             # lda #0; sta $10 (frame)
    e(0xE2, 0x20)                               # sep #$20
    e(0xA9, 0x00, 0x8D, 0x00, 0x42)             # stz nmitimen
    e(0x8D, 0x2C, 0x21, 0x8D, 0x2D, 0x21)       # no layers
    e(0xA9, 0x0F, 0x8D, 0x00, 0x21)             # brightness 15
    loop = len(c)
    e(0xAD, 0x12, 0x42, 0x30, 0xFB)             # while in vblank
    e(0xAD, 0x12, 0x42, 0x10, 0xFB)             # until vblank
    e(0xA9, 0x00, 0x8D, 0x21, 0x21)             # cgadd 0
    e(0xA5, 0x10, 0x8D, 0x22, 0x21, 0xA9, 0x1C, 0x8D, 0x22, 0x21)
    e(0xC2, 0x30, 0xE6, 0x10, 0xA5, 0x10)       # rep; inc $10; lda $10
    e(0x29, (every - 1) & 0xFF, (every - 1) >> 8)
    e(0xC9, 0x01, 0x00)                         # frame % every == 1 ?
    skip = e(0xD0, 0x00)
    e(0xA5, 0x10, 0xA2, 0x00, 0x00)             # lda $10; ldx #0
    fill = len(c)
    e(0x9F, 0x00, 0x00, 0x70)                   # sta $700000,x
    e(0x18, 0x69, 0x2B, 0x9D & 0xFF)            # clc; adc #$9d2b
    e(0xE8, 0xE8, 0xE0, 0x00, 0x80)             # inx inx; cpx #$8000
    n = e(0xD0, 0x00)
    c[n - 1] = (fill - n) & 0xFF
    c[skip - 1] = len(c) - skip
    e(0xE2, 0x20)
    n = e(0x82, 0x00, 0x00)                     # brl loop
    struct.pack_into("<h", c, n - 2, loop - n)
    r = bytearray(b"\xff" * 0x8000)
    r[:len(c)] = c
    h = bytearray(64)
    h[0:21] = b"FROG2000 SAVE TEST     "
    h[21:32] = bytes([0x20, 0x02, 0x05, 0x05, 0x01, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00])
    struct.pack_into("<H", h, 0x3C, 0x8000)     # emulation reset vector
    r[0x7FC0:0x8000] = h
    s = sum(r) & 0xFFFF
    struct.pack_into("<HH", r, 0x7FDC, s ^ 0xFFFF, s)
    return bytes(r)


if __name__ == "__main__":
    with open(sys.argv[1], "wb") as f:
        f.write(rom(int(sys.argv[2]) if len(sys.argv) > 2 else 512))
