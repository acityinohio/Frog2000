#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# mkspritesync.py OUT.bin [--frames=240] [--seed=1]
#   Mega Drive cartridge for patch 0005 (own 68000 code, no third-party data).
#   80 sprites, up to 20 and more on a line, some of them masks (x = 0).  In
#   every frame something is written to the VDP on nearly every second line,
#   so that PicoDrive draws line by line and parses the sprites for each of
#   them.  Between writes that leave the sprites alone, one of these changes
#   them in every way that the hardware has:
#     - a write to the sprite table: y, size and link, tile, x;
#     - the same with address bit 16 set: PicoDrive changes the VRAM and not
#       its cache of y, size and link;
#     - DMA from ROM, VRAM fill and VRAM copy over the table, with and
#       without address bit 16;
#     - another sprite table (register 5), H40 and H32, 128K mode;
#     - shadow and highlight, and the display off and on again.
#   Every frame must be the same with and without the patch (gate V).
import os
import random
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkvidedge import Script, addr_cmd, cartridge, colour  # noqa: E402

SAT = (0xF800, 0xF000)


def main():
    out = sys.argv[1]
    opts = dict(a[2:].split('=', 1) for a in sys.argv[2:] if a.startswith('--'))
    F, rnd = int(opts.get('frames', 240)), random.Random(int(opts.get('seed', 1)))
    s = Script()

    def addr(a, bit16=False, dma=False, copy=False):
        hi, lo = addr_cmd('vram', a, dma)
        if copy:
            hi, lo = hi & 0x3fff, lo | 0x40
        s.ctrl(hi, lo | (4 if bit16 else 0))

    def sprite(i, link):
        x = 0 if rnd.random() < .01 else 0x80 + rnd.randrange(-20, 320)
        return [0x80 + rnd.randrange(-16, 216), (rnd.randrange(16) << 8) | link,
                rnd.randrange(4) << 14 | rnd.randrange(4) << 13 & 0x6000 | rnd.randrange(64), x]

    def table():
        order = list(range(1, 80))
        rnd.shuffle(order)
        order = [0] + order[:rnd.randrange(50, 80)]
        t = [[0, 0, 0, 0] for _ in range(80)]
        for a, b in zip(order, order[1:] + [0]):
            t[a] = sprite(a, b)
        return [w for e in t for w in e]

    for r, v in [(0, 0x04), (1, 0x14), (2, 0x30), (3, 0x2C), (4, 0x07), (5, SAT[0] >> 9),
                 (6, 0x00), (7, 0x00), (10, 0xFF), (11, 0x00), (12, 0x81),
                 (13, 0x3B), (15, 0x02), (16, 0x01), (17, 0x00), (18, 0x00)]:
        s.reg(r, v)
    s.set_addr('cram', 0)
    for c in range(64):
        s.data(colour(c * 7 + 1, c * 5 + 2, c * 3 + 3))
    s.set_addr('vsram', 0)
    s.data(0, 0)
    s.set_addr('vram', 0)
    for t in range(64):                        # a border, so that every sprite is seen
        for y in range(8):
            p = [15 - t % 15 if 0 < x < 7 and 0 < y < 7 else 1 + t % 15 for x in range(8)]
            s.data(*[p[k] << 12 | p[k + 1] << 8 | p[k + 2] << 4 | p[k + 3] for k in (0, 4)])
    for plane, k in ((0xC000, 3), (0xE000, 5)):
        s.set_addr('vram', plane)
        for i in range(64 * 32):
            s.data(0x8000 * (i % 11 == k) | 0x2000 * (i // 9 % 4) | 0x40)   # tile 0x40: empty
    s.set_addr('vram', 0xEC00)
    s.data(0, 0)
    for base in SAT:
        s.set_addr('vram', base)
        s.data(*table())
    s.reg(1, 0x54)
    loop = s.mark()
    T = 9                                      # tables in ROM, for DMA
    ramp = [w for _ in range(T) for w in table()]

    def dma(a, words, frm, bit16=False):
        s.reg(19, words & 0xff)
        s.reg(20, words >> 8)
        s.ctrl(0x9500 | frm & 0xff, 0x9600 | frm >> 8, 0x9700)
        addr(a, bit16, True)

    for f in range(F):
        r5, r12 = 0, 0x81 if f % 8 < 6 else 0x00
        s.reg(5, SAT[r5] >> 9)
        s.reg(12, r12)
        if f % 3 == 0:                         # in vblank, as games do it
            s.reg(7, f % 64)
            for base in SAT:
                dma(base, 320, 320 * rnd.randrange(T))
        line, wild = 4, rnd.random() * .35
        while line < 208:
            s.wait(line)
            line += 2
            base = SAT[r5] + 8 * rnd.randrange(80)
            if rnd.random() > wild:            # leaves the sprites alone
                k = rnd.randrange(4)
                if k == 0:
                    s.set_addr('cram', 2 * rnd.randrange(64))
                    s.data(colour(line, f, line + f))
                elif k == 1:
                    s.set_addr('vsram', 0)
                    s.data(line & 0xff, f)
                else:                          # an empty part of the VRAM, some words
                    s.set_addr('vram', 0x9000)
                    s.data(*[line + f + i for i in range(k)])
                continue
            k = rnd.randrange(13)
            if k < 4:                          # one word of a sprite, a new link seldom
                if k == 1 and rnd.random() < .7:
                    k = 0
                addr(base + 2 * k)
                s.data(sprite(0, rnd.randrange(80))[k])
            elif k == 4:                       # tile or x, bit 16
                j = rnd.choice((0, 2, 2, 3, 3))
                addr(base + 2 * j, True)
                s.data(sprite(0, rnd.randrange(80))[j])
            elif k in (5, 6):                  # DMA from ROM: some sprites
                n6 = rnd.randrange(70)
                dma(SAT[r5] + 8 * n6, 20, 320 * rnd.randrange(T) + 4 * n6, k == 6)
                line += 2
            elif k == 7:                       # fill: x or tile of a sprite
                s.reg(15, 1)
                j = rnd.random() < .3          # or from before the table into it
                s.reg(19, rnd.choice((6, 14)) if j else 2)
                s.reg(20, 0)
                s.reg(23, 0x80)
                addr(SAT[r5] - 4 if j else base + 4 + rnd.randrange(3), rnd.random() < .5, True)
                s.data(rnd.randrange(256) << 8)
                line += 2
                s.wait(line)
                s.reg(15, 2)
                line += 2
            elif k == 8:                       # copy: one sprite over another
                src = SAT[r5] + 8 * rnd.randrange(80)
                s.reg(15, 1)
                s.reg(19, 8)
                s.reg(20, 0)
                s.reg(21, src & 0xff)
                s.reg(22, src >> 8)
                s.reg(23, 0xC0)
                addr(base, rnd.random() < .5, True, True)
                line += 2
                s.wait(line)
                s.reg(15, 2)
                line += 2
            elif k == 9:
                r5 ^= 1
                s.reg(5, SAT[r5] >> 9)
            elif k == 10:
                r12 ^= rnd.choice((0x81, 0x08))
                s.reg(12, r12)
            elif k == 11:                      # 128K mode, one write
                s.reg(1, 0xD4)
                addr(rnd.choice((base & 0xffff, 2 * base & 0xffff)), rnd.random() < .5)
                s.data(rnd.randrange(65536))
                s.reg(1, 0x54)
                line += 2
            else:                              # display off for some lines
                s.reg(1, 0x14)
                line += 2 * rnd.randrange(3)
                s.wait(line)
                s.reg(1, 0x54)
                line += 2
        if f % 3 == 1:                         # display off and on in the last line,
            s.wait(222)                        # after a write there
            s.set_addr('cram', 0)
            s.data(*[colour(f, i, 3) for i in range(4 + rnd.randrange(9))])
            s.reg(1, 0x14)
            s.reg(1, 0x54)
            s.data(0)
        s.wait(0xE0)
    s.jump(loop)
    cartridge(out, b'FROG2000 SPRITE SYNC TEST', s.s, struct.pack('>%dH' % len(ramp), *ramp))


if __name__ == '__main__':
    main()
