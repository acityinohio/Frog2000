#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""hdmafx.py OUT.sfc --seed N [--irq]

Writes a 512 KiB LoROM of 40 random screens in turn, one a frame, for the journal that the line compositor walks by itself
(patches 0034 to 0036).  journal.py writes random registers from raster interrupts, so most of its ranges are refused; the
screens here are ones the compositor takes (modes 0, 1, 2, 7 with layers, sub screen, colour math, windows, mosaic and
sprites on), and up to six HDMA channels change them the way games do: a colour or several on a line, the same colour
twice, window edges, screen and math switches, brightness, fixed colour, mosaic, mode, map and tile bases, scroll.  The
tables hold values that come back, runs of 1 to 40 lines, repeated and single transfers, and end anywhere.
--irq: a raster interrupt in the picture also writes VRAM, OAM or colours, reads $213E, or switches HDMA off.
Compare hashes of two builds, or run an FR_DIFF build.
Only for the core in this directory, at least with --irq: a Super NES refuses writes to picture memory while the picture is
on (test/strict/strict.txt)."""
import random
import struct
import sys

NV = 40
NAMES = {}


class Rom:
    def __init__(self):
        self.b = bytearray(0x80000)
        self.d = 0x10000                      # HDMA tables from bank 2 on

    def put(self, data):
        if (self.d & 0x7fff) + len(data) > 0x7fff:
            self.d = (self.d | 0x7fff) + 1
        a = self.d
        self.b[a:a + len(data)] = data
        self.d += len(data)
        return a >> 15, 0x8000 | (a & 0x7fff)


def w(reg, v):
    return bytes((0xa9, v & 255, 0x8d, reg & 255, reg >> 8))


def pick(r, reg, st):
    """a value of a register that leaves the screen worth drawing"""
    if reg == 0x2100: return r.choice([15, 15, 15, r.randrange(1, 16), r.randrange(16), 0x80 | r.randrange(16)])
    if reg == 0x2105: return st['mode'] | r.choice([0, 0, 0x10, 0x20, 0x40, 0xf0]) if r.random() < .8 else r.choice([0, 1, 9, 2, 7, 3])
    if reg == 0x2106: return r.choice([0, 0x0f, r.randrange(16) << 4 | r.randrange(16), 0x10 | r.randrange(16)])
    if 0x2107 <= reg <= 0x210a: return r.randrange(0, 8) << 4 | r.randrange(4)
    if reg in (0x210b, 0x210c): return r.choice([0x11, 0x22, 0x33, 0x12, 0x21, 0x02, 0x20, 0x45])
    if reg == 0x211a: return r.choice([0, 1, 2, 3, 0x80, 0xc0, 0xc1, 0x82])
    if reg in (0x2123, 0x2124, 0x2125): return r.choice([0, 0x22, 0x33, 0x02, 0x20, 0xaa, 0xbb, r.randrange(256)])
    if 0x2126 <= reg <= 0x2129: return r.randrange(256)
    if reg in (0x212a, 0x212b): return r.randrange(256)
    if reg == 0x212c: return r.choice([0x1f, 0x13, 0x17, 0x11, 0x01, 0x02, 0x10, 0x14, r.randrange(32)])
    if reg == 0x212d: return r.choice([0, 0x1f, 0x02, 0x04, 0x10, 0x06, 0x01, r.randrange(32)])
    if reg in (0x212e, 0x212f): return r.choice([0, 0x1f, 0x10, 0x01, r.randrange(32)])
    if reg == 0x2130: return r.choice([0, 2, 2, 0x10, 0x20, 0x40, 0x80, 0x82, 0x12, 0x22, r.randrange(256) & 0xf2])
    if reg == 0x2131: return r.choice([0x20, 0x3f, 0x21, 0x01, 0x02, 0x10, 0x30, 0]) | r.choice([0, 0x40, 0x80, 0xc0])
    if reg == 0x2132: return r.choice([0x20, 0x40, 0x80, 0xe0, 0x60]) | r.randrange(32)
    return r.randrange(256)


# (name, first register, HDMA mode, registers of one unit)
UNITS = [('col', 0x2121, 3, (0x2121, 0x2121, 0x2122, 0x2122)), ('col', 0x2121, 3, (0x2121, 0x2121, 0x2122, 0x2122)),
         ('win4', 0x2126, 4, (0x2126, 0x2127, 0x2128, 0x2129)), ('win2', 0x2126, 1, (0x2126, 0x2127)), ('win2b', 0x2128, 1, (0x2128, 0x2129)),
         ('fix', 0x2132, 0, (0x2132,)), ('fix2', 0x2132, 2, (0x2132, 0x2132)), ('bright', 0x2100, 0, (0x2100,)),
         ('math', 0x2130, 1, (0x2130, 0x2131)), ('math4', 0x2130, 4, None), ('scr', 0x212c, 1, (0x212c, 0x212d)), ('scr4', 0x212c, 4, (0x212c, 0x212d, 0x212e, 0x212f)),
         ('wsel', 0x2123, 1, (0x2123, 0x2124)), ('wsel5', 0x2125, 0, (0x2125,)), ('wlog', 0x212a, 1, (0x212a, 0x212b)),
         ('mode', 0x2105, 1, (0x2105, 0x2106)), ('mos', 0x2106, 0, (0x2106,)), ('map', 0x2107, 4, (0x2107, 0x2108, 0x2109, 0x210a)), ('nba', 0x210b, 1, (0x210b, 0x210c)),
         ('hv1', 0x210d, 3, 's'), ('hv2', 0x210f, 3, 's'), ('hv3', 0x2111, 3, 's'), ('m7', 0x211b, 3, 's'), ('m7s', 0x211a, 0, (0x211a,))]
UNITS = [u for u in UNITS if u[3] is not None]


def table(r, u, st):
    name, reg0, mode, regs = u
    n = {0: 1, 1: 2, 2: 2, 3: 4, 4: 4}[mode]
    few = [r.choice([0, 0, 1, 0x7f, 0x80, 0xc5, 0xff, r.randrange(256)]) for _ in range(r.choice([1, 1, 2, 5]))]
    same = r.randrange(256)

    def unit():
        if name == 'col':
            i = r.choice(few); c = 0 if r.random() < .15 else r.randrange(0x8000)
            if r.random() < .1: c = same * 0x101 & 0x7fff
            return bytes((i, i, c & 255, c >> 8))
        if regs == 's':
            return bytes((r.randrange(256), r.randrange(4), r.randrange(256), r.randrange(4)))
        return bytes(pick(r, q, st) for q in regs)
    pool = [unit() for _ in range(r.choice([2, 3, 6, 30]))]
    t = bytearray(); y = 0
    end = r.choice([224, 224, 224, r.randrange(20, 224)])
    if r.random() < .4:                       # nothing for a while first
        k = r.randrange(1, 100); t += bytes((k,)) + pool[0]; y = k
    kind = r.random()
    while y < end:
        if kind < .45:                        # every line
            k = r.randrange(2, 100); t.append(0x80 | k)
            for _ in range(k): t += r.choice(pool)
        elif kind < .8:                       # a block of lines
            k = r.choice([1, 1, 2, 3, 5, 8, 16, 40]); t.append(k); t += r.choice(pool)
        else:
            k = r.choice([1, 2, 3, 4, 7]); t.append(r.choice([0, 0x80]) | k)
            for _ in range(k if t[-1] & 0x80 else 1): t += r.choice(pool)
        y += k
    t.append(0)
    assert len(t) < 0x4000
    return bytes(t), n


def screen(rom, r, irq):
    """the code of a screen (runs in the vertical blank) and of its interrupt"""
    st = {'mode': r.choice([0, 1, 1, 1, 9, 9, 2, 2, 7])}
    c = w(0x2100, 0x80) + w(0x420c, 0)
    for q in list(range(0x2105, 0x210d)) + [0x211a] + list(range(0x2123, 0x2132)):
        v = pick(r, q, st)
        if q == 0x2105: v = st['mode'] | r.choice([0, 0, 0x10, 0x30, 0x40])
        if q == 0x2106 and r.random() < .7: v = 0
        if q in (0x2123, 0x2124, 0x2125, 0x212e, 0x212f) and r.random() < .4: v = 0
        c += w(q, v)
    if r.random() < .15: c += w(0x2133, r.choice([4, 0x40]))
    else: c += w(0x2133, 0)
    for q in range(0x210d, 0x2115):
        c += w(q, r.randrange(256)) + w(q, r.randrange(4))
    for q, v in ((0x211b, r.randrange(0x40, 0x400)), (0x211c, r.randrange(-0x100, 0x100)), (0x211d, r.randrange(-0x100, 0x100)), (0x211e, r.randrange(0x40, 0x400)), (0x211f, 0x80), (0x2120, 0x70)):
        c += w(q, v & 255) + w(q, v >> 8 & 255)
    for f in (0x20, 0x40, 0x80): c += w(0x2132, f | r.choice([0, r.randrange(32)]))
    if r.random() < .3: c += w(0x2121, 0) + w(0x2122, 0) + w(0x2122, 0)
    ch = r.choice([1, 2, 3, 4, 6])
    en = 0
    us = r.sample(UNITS, ch)
    for i, u in enumerate(us):
        t, n = table(r, u, st)
        bank, adr = rom.put(t)
        i += 1
        for k, v in enumerate((u[2], u[1] & 255, adr & 255, adr >> 8, bank)):
            c += w(0x4300 + i * 16 + k, v)
        en |= 1 << i
    c += w(0x420c, en)
    c += w(0x2100, r.choice([15, 15, 15, 9, 1, 0x8f]))
    v = r.randrange(8, 210)
    c += w(0x4209, v) + w(0x420a, 0) + w(0x4207, r.randrange(20, 200)) + w(0x4208, 0)
    c += w(0x4200, (0x81 | r.choice([0x20, 0x30])) if irq else 0x81)
    q = b''
    for _ in range(r.randrange(1, 4)):
        x = r.randrange(8)
        if x == 0: q += w(0x2116, r.randrange(256)) + w(0x2117, r.randrange(0x60)) + w(0x2118, r.randrange(256)) + w(0x2119, r.randrange(256))
        elif x == 1: q += w(0x2102, r.randrange(256)) + w(0x2103, r.choice([0, 1, 0x80])) + w(0x2104, r.randrange(200)) + w(0x2104, r.randrange(200))
        elif x == 2: q += w(0x2121, r.choice([0, 1, r.randrange(256)])) + w(0x2122, r.randrange(256)) + w(0x2122, r.randrange(128))
        elif x == 3: q += b'\xad\x3e\x21\x8d\x32\x21'
        elif x == 4: q += w(0x420c, r.choice([0, en & r.randrange(256)]))
        elif x == 5: q += w(0x2101, r.randrange(256))
        elif x == 6: q += w(0x2133, r.choice([0, 4, 0x40, 8]))
        else:
            z = r.choice([0x2100, 0x2105, 0x212c, 0x2130, 0x2131, 0x2106, 0x210b]); q += w(z, pick(r, z, st)) * r.choice([1, 2])
    return c, q


def build(seed, irq):
    r = random.Random(seed * 65537 + (3 if irq else 1)); rom = Rom()
    code = [screen(rom, r, irq) for _ in range(NV)]
    # bank 0 low part: vectors, reset, dispatch; screens in banks 14, 15 as subroutines (JSL)
    at = 0x70000; tab = []
    for c, q in code:
        for z in (c, q):
            z = z + b'\x6b'
            if (at & 0x7fff) + len(z) > 0x8000: at = (at | 0x7fff) + 1
            rom.b[at:at + len(z)] = z; tab.append((at >> 15, 0x8000 | (at & 0x7fff))); at += len(z)
    assert at <= 0x80000 and rom.d < 0x70000
    # data: 32 KiB of VRAM (bank 1), twice; colours and sprites
    v = bytearray()
    for t in range(0x400):
        k = r.random()
        v += bytes(32) if k < .25 else bytes(r.choice([0, 0, 255, r.randrange(256)]) for _ in range(32)) if k < .6 else bytes([r.randrange(256)] * 32) if k < .7 else bytes(r.randrange(256) for _ in range(32))
    rom.b[0x8000:0x10000] = v[:0x8000]
    maps = bytearray()
    for _ in range(0x2000 // 2): maps += struct.pack('<H', r.randrange(0x300) | r.choice([0, 0, 0x2000]) | r.randrange(8) << 10 | r.choice([0, 0, 0x4000, 0x8000, 0xc000]))
    rom.b[0x6000:0x7000] = maps[:0x1000]
    rom.b[0x7000:0x7200] = b''.join(struct.pack('<H', r.randrange(0x8000)) for _ in range(256))
    o = bytearray()
    for i in range(128): o += bytes((r.randrange(256), r.randrange(224), r.randrange(256), r.randrange(256)))
    rom.b[0x7200:0x7420] = o + bytes(r.choice([0, 0x55, 0xaa, r.randrange(256)]) for _ in range(32))

    def dma(mode, b, src, bank, n): return b''.join(w(0x4300 + k, x) for k, x in enumerate((mode, b, src & 255, src >> 8, bank, n & 255, n >> 8))) + w(0x420b, 1)
    s = b'\x78\x18\xfb\xe2\x30\xa9\x80\x8d\x00\x21' + w(0x4200, 0) + w(0x420c, 0) + w(0x2115, 0x80)
    s += w(0x2116, 0) + w(0x2117, 0x40 - 0x40) + dma(1, 0x18, 0x8000, 1, 0x8000)      # tiles from word 0
    for m in range(8): s += w(0x2116, 0) + w(0x2117, 0x04 * (r.randrange(0, 16))) + dma(1, 0x18, 0xe000, 0, 0x1000 if m < 4 else 0x800)
    s += w(0x2116, 0) + w(0x2117, 0x40) + dma(1, 0x18, 0x8000, 1, 0x8000)
    s += w(0x2121, 0) + dma(2 - 2, 0x22, 0xf000, 0, 0x200) + w(0x2101, r.choice([0, 1, 2, 0x20, 0x63, 0xa2])) + w(0x2102, 0) + w(0x2103, 0) + dma(0, 0x04, 0xf200, 0, 0x220)
    s += b'\xa9\x00\x85\x10' + w(0x4200, 0x81)
    loop = 0x8000 + len(s) + 1
    s += b'\x58' + b'\xcb' + bytes((0x4c, loop & 255, loop >> 8))
    rom.b[0:len(s)] = s; assert len(s) < 0x800
    # NMI: A = $10; JSL through a table of JML in bank 0
    jt = 0x9000
    for i, (b, a) in enumerate(tab): rom.b[0x1000 + i * 4:0x1004 + i * 4] = bytes((0x5c, a & 255, a >> 8, b))
    def disp(off):                            # push the return, jump to (index * 8 + off)
        # REP #$20; LDA $10; AND #$ff; ASL x3; ADC #jt+off; STA $12; SEP #$20; LDA #0; STA $14; JSL sub
        return bytes((0xc2, 0x20, 0xa5, 0x10, 0x29, 0xff, 0x00, 0x0a, 0x0a, 0x0a, 0x18, 0x69, (jt + off) & 255, (jt + off) >> 8, 0x85, 0x12, 0xe2, 0x20, 0xa9, 0x00, 0x85, 0x14, 0x22, 0x00, 0x88, 0x00))
    rom.b[0x800:0x803] = bytes((0xdc, 0x12, 0x00))  # JML [$0012]
    inc = bytes((0xa5, 0x10, 0x1a, 0xc9, NV, 0x90, 0x02, 0xa9, 0x00, 0x85, 0x10))
    nmi = b'\x08\xe2\x30\x48\xad\x10\x42' + inc + disp(0) + b'\x68\x28\x40'
    irqh = b'\x08\xe2\x30\x48\xad\x11\x42' + disp(4) + b'\x68\x28\x40'
    rom.b[0x900:0x900 + len(nmi)] = nmi; rom.b[0xa00:0xa00 + len(irqh)] = irqh
    h = bytearray(0x40)
    h[0:21] = b'FROG2000 HDMA SCREENS  '; h[0x15] = 0x20; h[0x16] = 0; h[0x17] = 9; h[0x19] = 1; h[0x1c:0x20] = b'\xff\xff\x00\x00'
    for o_, a in ((0x2a, 0x8900), (0x2e, 0x8a00), (0x3a, 0x8900), (0x3c, 0x8000), (0x3e, 0x8a00)): h[o_:o_ + 2] = struct.pack('<H', a)
    rom.b[0x7fc0:0x8000] = h
    x = sum(rom.b) & 0xffff; rom.b[0x7fdc:0x7fe0] = struct.pack('<HH', x ^ 0xffff, x)
    return bytes(rom.b)


if __name__ == '__main__':
    a = sys.argv[1:]; irq = '--irq' in a
    open(a[0], 'wb').write(build(int(a[a.index('--seed') + 1]), irq))
