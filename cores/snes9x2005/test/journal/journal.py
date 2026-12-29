#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""journal.py OUT.sfc [--seed N] [--full] [--quiet-hdma] [--late] [--over]

Writes a 256 KiB LoROM of random raster programs for the register journal of patch 0034.  32 variants (frame & 31), each
with a set-up in vertical blank and 6-28 V-IRQs on random lines.  Each IRQ runs a random mix of
  - writes to every journaled register ($2100, $2105-$210C, $211A, $2123-$2131, $2122 colours, $2132), also the same
    register twice or three times on a line, and back to its old value;
  - forced blank on and off, brightness, mode changes (with --full to and from the hi-res modes 5 and 6, interlace);
  - what must draw the waiting lines: $2101, OAM ($2102-$2104, first sprite rotation), VRAM ($2116-$2119), $2133
    (picture height, EXTBG, pseudo hi-res), $213E, $2138;
  - what must not disturb them: the other reads ($2134-$213F), latches ($2137), scrolls and the Mode 7 matrix;
  - general DMA in the picture to VRAM, OAM, CGRAM, window positions, $2105-6, $2117-8, RAM (short, and long ones that run
    past the end of the frame into the next picture), and from OAM and VRAM;
  - HDMA switched off, or to other channels ($420C).
HDMA on up to 7 channels writes random journaled registers; tables end at random lines, some change on every line (more
entries than the journal holds).  The bytes read go into the backdrop colour and the first sprite's place, so a wrong
flag shows.
--late: the first writes to $2100 after the reset come in the middle of the picture, before the first vertical blank ($2100
and the blank state do not agree yet; only the digest of an FR_DIFF build can see it).
--over: nearly every picture ends in a long DMA that runs on into the next one; made for runs with frames that are not drawn.
Compare hashes of two builds (or run an FR_DIFF build).  No ROM goes into the repository.
Only for the core in this directory: it writes picture memory while the picture is on, which a Super NES refuses
(test/strict/strict.txt).
"""
import random
import struct
import sys

BANK, NV = 0x8000, 32
NMIP, IRQP, PTR, IDX, CNT, ACC, LAST = 0x10, 0x14, 0x18, 0x1c, 0x1e, 0x20, 0x22
JREG = [0x00] + list(range(0x05, 0x0d)) + [0x1a] + list(range(0x23, 0x32)) + [0x32]


class Asm:
    def __init__(self, org):
        self.org, self.b = org, bytearray()

    def e(self, *xs):
        self.b += bytes(x & 0xff for x in xs)

    def pc(self):
        return self.org + len(self.b)

    def w(self, adr, v):                    # LDA #v STA adr
        self.e(0xa9, v, 0x8d, adr, adr >> 8)

    def r(self, adr):                       # LDA adr, EOR acc, STA acc
        self.e(0xad, adr, adr >> 8, 0x45, ACC, 0x85, ACC)


def reg(r, n, full):
    if n == 0x00:
        x = r.random()
        return 0x0f if x < .5 else r.randrange(16) if x < .8 else 0x80 | r.randrange(16)
    if n == 0x05:
        m = [0, 0, 1, 1, 1, 1, 2, 3, 4, 7, 7] + ([5, 6] if full else [])
        return r.choice(m) | (r.randrange(16) << 4 if r.random() < .3 else 0) | (8 if r.random() < .5 else 0)
    if n == 0x06:
        return 0 if r.random() < .6 else r.randrange(256)
    if n in (0x2c, 0x2d):
        return r.randrange(32) | r.randrange(32)
    if n in (0x2e, 0x2f, 0x31) and r.random() < .4:
        return 0
    if n == 0x33:
        v = r.choice([0, 0, 0, 0x04, 0x40, 0x44, 0x08])
        return v | (r.choice([1, 2, 3, 8]) if full and r.random() < .4 else 0)
    return r.randrange(256)


def show(a, r):                             # what was read: backdrop, sprite 0's X
    a.e(0x9c, 0x21, 0x21, 0xa5, ACC, 0x8d, 0x22, 0x21, 0x29, 0x3f, 0x8d, 0x22, 0x21)
    if r.random() < .3:
        a.e(0x9c, 0x02, 0x21, 0x9c, 0x03, 0x21, 0xa5, ACC, 0x8d, 0x04, 0x21, 0xa9, r.randrange(200), 0x8d, 0x04, 0x21)


def dma(a, mode, b, src, bank, n, ch=0x80):          # channel 7
    for k, v in enumerate((mode, b, src & 255, src >> 8, bank, n & 255, n >> 8)):
        a.w(0x4370 + k, v)
    a.w(0x420b, ch)


def soft_op(s, r):                          # window positions, then a read or a DMA with lines waiting
    for _ in range(r.randrange(3)):
        s.w(0x2126 + r.randrange(4), r.randrange(256))
    if r.random() < .5:
        s.r(0x2100 + r.choice([0x34, 0x35, 0x36, 0x39, 0x3a, 0x3b]))
    else:
        s.w(0x2181, 0)
        dma(s, 0, 0x80, 0x8000, 1, 8)


def op(a, r, full, hdma):
    x = r.random()
    j = [n for n in JREG if n]
    if x < .36:
        for _ in range(r.randrange(1, 5)):
            n = r.choice(j)
            for _ in range(r.choice([1, 1, 1, 2, 3])):
                a.w(0x2100 + n, reg(r, n, full))
    elif x < .46:                           # colours, also one byte only, the same one again
        a.w(0x2121, r.choice([0, 0, r.randrange(256)]))
        for _ in range(r.randrange(1, 8)):
            a.w(0x2122, r.randrange(256))
        if r.random() < .3:
            a.w(0x2121, 0)
            a.w(0x2122, r.randrange(256))
            a.w(0x2122, r.randrange(128))
    elif x < .55:
        for _ in range(r.randrange(1, 3)):
            a.w(0x2100, reg(r, 0, full))
    elif x < .60:                           # scroll, matrix: per line
        n = r.choice([0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x1b, 0x1e, 0x1f, 0x20])
        a.w(0x2100 + n, r.randrange(256))
        a.w(0x2100 + n, r.randrange(4))
    elif x < .70:
        for _ in range(r.randrange(1, 4)):
            a.r(0x2100 + r.choice([0x34, 0x35, 0x36, 0x37, 0x37, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3f]))
        show(a, r)
    elif x < .74:
        a.r(0x213e)
        show(a, r)
    elif x < .76:
        a.w(0x2101, r.randrange(256))
    elif x < .82:                           # OAM, first sprite, $2138
        a.w(0x2102, r.randrange(256))
        a.w(0x2103, r.choice([0, 0, 1, 0x80, 0x80]))
        for _ in range(r.choice([0, 2, 4, 6])):
            a.w(0x2104, r.randrange(256))
        for _ in range(r.choice([0, 0, 1, 4])):
            a.r(0x2138)
    elif x < .88:
        a.w(0x2115, r.choice([0x80, 0x80, 0, 1, 0x84]))
        a.w(0x2116, r.randrange(256))
        a.w(0x2117, r.randrange(128))
        for _ in range(r.randrange(1, 5)):
            a.w(0x2118 + r.randrange(2), r.randrange(256))
    elif x < .905:
        a.w(0x2133, reg(r, 0x33, full))
    elif x < .925 and hdma:
        a.w(0x420c, r.choice([0, 0, r.randrange(128)]))
    else:
        src = 0x8000 + r.randrange(0x4000)
        k = r.randrange(11)
        if k == 0:
            a.w(0x2116, r.randrange(256))
            a.w(0x2117, r.randrange(128))
            dma(a, 1, 0x18, src, 1, 2 * r.randrange(1, 200))
        elif k == 1:
            a.w(0x2116, r.randrange(256))
            a.w(0x2117, r.randrange(128))
            dma(a, 0, 0x19, src, 1, r.randrange(1, 100))
        elif k == 2:
            a.w(0x2102, r.randrange(256))
            dma(a, 0, 0x04, src, 3, r.randrange(1, 100))
        elif k == 3:
            a.w(0x2121, r.randrange(256))
            dma(a, r.choice([0, 2]), 0x22, src, 3, r.randrange(1, 80))
        elif k == 4:
            dma(a, 4, 0x26, src, 3, r.randrange(1, 13))
        elif k == 5:
            dma(a, 1, 0x17, src, 1, r.randrange(1, 9))
        elif k == 6:
            dma(a, 1, 0x05, src, 3, 2)
        elif k == 7:                        # OAM -> RAM (the address moves on; $2138)
            a.w(0x2102, r.randrange(256))
            a.w(0x2103, r.choice([0, 0x80]))
            dma(a, 0x80, 0x38, 0x1000, 0x7e, r.randrange(1, 40))
            a.r(0x1000)
        elif k == 8:                        # VRAM -> RAM
            dma(a, 0x81, 0x39, 0x1000, 0x7e, r.randrange(1, 40))
            a.r(0x1001)
        elif k == 9:
            dma(a, 0, 0x04 if r.random() < .3 else 0x32, src, 3, r.randrange(1, 30))
        else:                               # ROM -> RAM: up to 180 lines
            a.w(0x2181, 0)
            a.w(0x2182, 0x40)
            a.w(0x2183, 0)
            dma(a, 0, 0x80, 0x8000, 1, r.choice([500, 3000, 12000, 30000]))


def table(r, regs, dense):                  # an HDMA table that writes regs
    t, line, end = bytearray(), 0, r.choice([240, 240, 240, r.randrange(20, 224)])
    vals = lambda: bytes(reg(r, n, False) if n != 0x00 or r.random() > .3 else 0x0f for n in regs)
    few = [vals() for _ in range(r.randrange(2, 5))] if r.random() < .5 else None
    pick = lambda: r.choice(few) if few else vals()
    while line < end:
        if r.random() < (.9 if dense else .15):
            n = r.randrange(40, 120) if dense else r.randrange(2, 12)
            t.append(0x80 | n)
            for _ in range(n):
                t += pick()
        else:
            n = r.choice([1, 1, 2, 3, 4, 8, 16, 24, 40, 80])
            t.append(n)
            t += pick()
        line += n
    t.append(0)
    return t


def build(seed, full, hdma, late=False, over=False):
    r = random.Random(seed)
    rom = bytearray(8 * BANK)
    for o in range(BANK, 3 * BANK, 32):     # banks 1, 2: tiles and maps, half of them blank
        if r.random() < .6:
            rom[o:o + 32] = bytes(r.randrange(256) if r.random() < .7 else 0 for _ in range(32))
    for o in range(3 * BANK, 4 * BANK):     # bank 3: colours, OAM
        rom[o] = r.randrange(256)
    code = [[4, 0], [5, 0], [6, 0]]         # programs; tables from the top of bank 7 and what is left

    def put(blob, banks):
        for c in banks:
            if c[1] + len(blob) <= BANK:
                at = c[1]
                rom[c[0] * BANK + at:c[0] * BANK + at + len(blob)] = blob
                c[1] += len(blob)
                return c[0], BANK + at
        return None
    tabs = [[7, 0], [6, 0]]
    tabs[1] = code[2]
    a = Asm(BANK)                           # bank 0
    a.e(0x78, 0x18, 0xfb, 0xc2, 0x38, 0xa2, 0xff, 0x1f, 0x9a, 0xa9, 0, 0, 0x5b, 0xe2, 0x20, 0x48, 0xab)
    if late:
        for n, v in ((0x26, 9), (0x23, 0x33), (0x00, 0x80), (0x31, 0x21), (0x00, 0x00), (0x2c, 0x1f), (0x00, 0x8f), (0x05, 1), (0x00, 0x0f)):
            a.e(0xa2, 0x90, 1, 0xca, 0xd0, 0xfd)    # 12 lines
            a.w(0x2100 + n, v)
    a.w(0x2100, 0x80)
    a.e(0x9c, 0x00, 0x42, 0x9c, 0x0c, 0x42, 0x64, CNT, 0x64, ACC, 0x64, IDX, 0x64, IDX + 1)
    a.w(0x2115, 0x80)
    a.e(0x9c, 0x16, 0x21, 0x9c, 0x17, 0x21)
    dma(a, 1, 0x18, 0x8000, 1, 0x8000)
    dma(a, 1, 0x18, 0x8000, 2, 0x8000)
    a.e(0x9c, 0x21, 0x21)
    dma(a, 0, 0x22, 0x8000, 3, 512)
    a.e(0x9c, 0x02, 0x21, 0x9c, 0x03, 0x21)
    dma(a, 0, 0x04, 0x8200, 3, 544)
    a.w(0x4200, 0x80)
    a.e(0x58, 0xcb, 0x80, 0xfd)             # CLI, WAI, BRA
    nmi = a.pc()                            # variant -> program pointers
    a.e(0xc2, 0x30, 0x48, 0xda, 0x5a, 0xe2, 0x20, 0xad, 0x10, 0x42)
    a.e(0xe6, CNT, 0xc2, 0x20, 0xa5, CNT, 0x29, NV - 1, 0, 0xeb, 0x4a, 0x85, IDX, 0xaa)    # idx = v * 128
    a.e(0xbd, 0, 0xc0, 0x85, PTR, 0xbd, 2, 0xc0, 0x85, PTR + 2, 0xe2, 0x20)               # $C000,X
    a.e(0xdc, PTR, 0)                       # JML [PTR]
    back_nmi = a.pc()                       # line of the next IRQ, its program
    nxt = Asm(0)
    nxt.e(0xc2, 0x30, 0xa5, IDX, 0x18, 0x69, 4, 0, 0x85, IDX, 0xaa, 0xbd, 0, 0xc0, 0x85, PTR, 0xbd, 2, 0xc0, 0x85, PTR + 2)
    nxt.e(0xbd, 0, 0xc0)                    # (0: no more)
    a.b += nxt.b
    a.e(0xd0, 7, 0xe2, 0x20, 0xa9, 0x80, 0x80, 13)                       # BNE +7: A8, $4200 = $80, BRA to STA
    a.e(0xea)
    a.e(0xa5, PTR + 3, 0x29, 0xff, 0, 0x8d, 0x09, 0x42, 0xe2, 0x20, 0xa9, 0xa0)
    a.e(0x8d, 0x00, 0x42, 0xc2, 0x30, 0x7a, 0xfa, 0x68, 0x40)
    irq = a.pc()
    a.e(0xc2, 0x30, 0x48, 0xda, 0x5a, 0xe2, 0x20, 0xad, 0x11, 0x42, 0xdc, PTR, 0)
    rti = a.pc()
    a.e(0x40)
    assert len(a.b) < 0x3000
    rom[:len(a.b)] = a.b
    for v in range(NV):
        lines = sorted(r.sample(range(1, 232), r.randrange(6, 29)))
        if over:
            lines = [n for n in lines if n < 200] + [r.randrange(200, 223)]
        quiet = over and r.random() < .5    # no set-up: a window position, then a read or a DMA with lines waiting
        if quiet:
            lines = lines[-1:]
        s = Asm(0)                          # set-up in vertical blank
        if quiet:
            soft_op(s, r)
            s.e(0x5c, back_nmi, back_nmi >> 8, 0)
            t = put(s.b, code)
            s = Asm(0)
        s.e(0x9c, 0x0c, 0x42)
        for n in [0x00, 0x01] + JREG[1:] + [0x32, 0x32, 0x33]:
            s.w(0x2100 + n, 0x0f if n == 0 and r.random() < .8 else reg(r, n, full))
        for n in (0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20):
            s.w(0x2100 + n, r.randrange(256))
            s.w(0x2100 + n, 1 if n in (0x1b, 0x1e) else 0 if n in (0x1c, 0x1d) else r.randrange(4))
        en = 0
        if hdma:
            dense = r.random() < .15
            soft = over and r.random() < .5     # HDMA on window positions and $2132 only
            for ch in range(7):
                if r.random() < (1 if dense else .35):
                    m = r.choice([4, 4, 1, 0]) if dense else r.choice([0, 0, 1, 4, 3, 2])
                    n = r.choice(JREG)
                    if over and ch == 6:                             # for the long DMA
                        continue
                    if soft:
                        n, m = r.choice([0x26, 0x27, 0x28, 0x29, 0x32, 0x32]), 0
                    if m == 4 and r.random() < .5:
                        n = 0x26
                    if not soft and r.random() < .1:
                        n, m = 0x21, r.choice([3, 3, 0])                     # colour
                    if n == 0x32 and m in (1, 4):
                        n = 0x2e
                    if m == 4:
                        n = min(n, 0x2e) if n != 0x0b else 0x09
                    seq = {0: [0], 1: [0, 1], 2: [0, 0], 3: [0, 0, 1, 1], 4: [0, 1, 2, 3]}[m]
                    regs = [n + k for k in seq]
                    if any(q not in JREG + [0x21, 0x22] and not 0x0d <= q <= 0x10 for q in regs):
                        continue
                    t = put(table(r, regs, dense), tabs)
                    if t is None:
                        continue
                    for k, x in enumerate((m, n, t[1] & 255, t[1] >> 8, t[0])):
                        s.w(0x4300 + 16 * ch + k, x)
                    en |= 1 << ch
        s.w(0x420c, en)
        s.e(0x5c, back_nmi, back_nmi >> 8, 0)
        if not quiet:
            t = put(s.b, code)
        rec = [(t, 0)]
        for ln in lines:
            s = Asm(0)
            for _ in range(0 if quiet else r.randrange(1, 5)):
                op(s, r, full, hdma)
            if over and ln == lines[-1] and not (quiet and r.random() < .5):    # (else: what waits, waits until the blank)
                for k in (0x2181, 0x2182, 0x2183):
                    s.w(k, 0x40 if k == 0x2182 else 0)
                k, n = r.randrange(3), r.randrange(12000, 28000)
                if k == 0:                  # alone
                    dma(s, 0, 0x80, 0x8000, 1, n)
                elif k == 1:                # it reads the PPU
                    dma(s, 0x80, r.choice([0x34, 0x35, 0x36, 0x38, 0x39, 0x3a, 0x3b]), 0x4000, 0x7e, n)
                else:                       # and a second channel after it, when the frame is over
                    for q, x in enumerate((0, 0x80, 0, 0x80, 1, n & 255, n >> 8)):
                        s.w(0x4360 + q, x)
                    dma(s, 0, 0x80, 0x8000, 1, 8, 0xc0)
                if r.random() < .6:         # the first instructions of the next frame (which may not be drawn)
                    soft_op(s, r)
            s.e(0x5c, back_nmi, back_nmi >> 8, 0)
            t = put(s.b, code)
            if t is None:
                break
            rec.append((t, ln))
        for i, ((b, at), ln) in enumerate(rec[:31]):
            struct.pack_into('<HBB', rom, 0x4000 + v * 128 + 4 * i, at, b, ln)
    h = 0x7fc0
    rom[h:h + 21] = b'FROG2000 JOURNAL MIX   '
    rom[h + 0x15:h + 0x1c] = bytes([0x20, 0, 8, 0, 1, 0x33, 0])
    for adr in range(0xffe0, 0x10000, 2):
        struct.pack_into('<H', rom, adr - BANK, rti)
    for adr, val in ((0xffea, nmi), (0xffee, irq), (0xfffc, BANK)):
        struct.pack_into('<H', rom, adr - BANK, val)
    c = sum(rom) & 0xffff
    struct.pack_into('<HH', rom, h + 0x1c, c ^ 0xffff, c)
    return rom


if __name__ == '__main__':
    seed = int(sys.argv[sys.argv.index('--seed') + 1]) if '--seed' in sys.argv else 1
    open(sys.argv[1], 'wb').write(build(seed, '--full' in sys.argv, '--quiet-hdma' not in sys.argv, '--late' in sys.argv, '--over' in sys.argv))
