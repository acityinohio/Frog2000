#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""ppumix.py OUT.sfc [--seed N] [--full]

Writes a 256 KiB LoROM program that drives the Snes9x 2005 renderer
through as many of its paths as possible, for the bit-exactness gate of
patch 0005 (PPU micro-optimisations).  The PeterLemon PPU tests use colour
math, windows and Mode 7 only in a few fixed set-ups; commercial games use
them all the time.

Every frame the NMI handler takes the next of 128 seeded random variants
(frame & 127) and
  - writes ~60 PPU registers: BGMODE (modes 0-7, 16x16 tiles, BG3
    priority), MOSAIC, BG screen/name bases, all BG scrolls, the Mode 7
    matrix (near identity or random), M7SEL, window selects, positions and
    logic, TM/TS/TMW/TSW, CGWSEL/CGADSUB, COLDATA, SETINI (overscan and
    EXTBG; with --full also interlace, OBJ interlace and pseudo hi-res, and
    BG modes 5/6 are allowed), INIDISP brightness;
  - starts HDMA on a random subset of 7 channels that rewrite CGADSUB,
    CGWSEL, COLDATA, TM/TS, the window positions, TMW/TSW and BG1's
    scroll on random scanline runs, so the screen is rendered in many
    partial updates with different colour-math, window and layer set-ups;
  - DMAs 0.5-2 KiB of new data to a random VRAM address (tiles are
    re-converted; half the data is zero, so blank tiles are common), a
    random slice of CGRAM and a new OAM image.
The CPU otherwise waits in WAI.  Nothing is read back: the point is the
rendered output, compared between builds by video hash
(cores/snes9x2005/test/s3/mixhash.sh).  The ROM is generated into
a scratch directory (no ROM goes into the repository).
Only for the core in this directory: its DMAs are longer than the vertical
blank and reach into the picture, where a Super NES refuses every write to
picture memory (test/strict/strict.txt).
"""
import random
import struct
import sys

BANK = 0x8000
NV = 128            # variants
VREC = 128          # bytes per variant record
VAR = 0x9000        # variant table in bank 0

# per-frame register writes: (register, count of writes); the record holds
# one byte per write, in this order
REGS = [
    (0x2100, 1), (0x2101, 1), (0x2105, 1), (0x2106, 1),
    (0x2107, 1), (0x2108, 1), (0x2109, 1), (0x210a, 1), (0x210b, 1), (0x210c, 1),
    (0x210d, 2), (0x210e, 2), (0x210f, 2), (0x2110, 2),
    (0x2111, 2), (0x2112, 2), (0x2113, 2), (0x2114, 2),
    (0x211a, 1), (0x211b, 2), (0x211c, 2), (0x211d, 2), (0x211e, 2), (0x211f, 2), (0x2120, 2),
    (0x2123, 1), (0x2124, 1), (0x2125, 1), (0x2126, 1), (0x2127, 1), (0x2128, 1), (0x2129, 1),
    (0x212a, 1), (0x212b, 1), (0x212c, 1), (0x212d, 1), (0x212e, 1), (0x212f, 1),
    (0x2130, 1), (0x2131, 1), (0x2132, 3), (0x2133, 1),
]
NREG = sum(n for _, n in REGS)
OFF_HDMA = 64       # 7 x (addr16, bank)
OFF_HDMAEN = 85
OFF_VRAM = 88       # dest16, src16 (bank 1 or 2 in +94), size16
OFF_VBANK = 94
OFF_CG = 96         # dest8, src16 (bank 3), size8
OFF_OAM = 100       # src16 (bank 3)
assert NREG <= OFF_HDMA

# HDMA channels: (B register, transfer mode, bytes per entry)
HDMA = [(0x31, 0, 1), (0x30, 0, 1), (0x32, 0, 1), (0x2c, 1, 2),
        (0x26, 4, 4), (0x2e, 1, 2), (0x0d, 3, 4)]


class Asm:
    def __init__(self):
        self.b = bytearray()
        self.labels = {}
        self.fix = []

    def pc(self):
        return BANK + len(self.b)

    def e(self, *xs):
        for x in xs:
            self.b.append(x & 0xff)

    def label(self, n):
        self.labels[n] = self.pc()

    def rel(self, op, n):
        self.e(op)
        self.fix.append((len(self.b), n))
        self.e(0)

    def lda_x(self, adr):              # LDA abs,X (A8)
        self.e(0xbd, adr, adr >> 8)

    def sta(self, adr):                # STA abs
        self.e(0x8d, adr, adr >> 8)

    def lda_i(self, v):                # LDA #imm (A8)
        self.e(0xa9, v)

    def resolve(self):
        for at, n in self.fix:
            d = self.labels[n] - (BANK + at + 1)
            assert -128 <= d <= 127, n
            self.b[at] = d & 0xff


def dma(a, ch, mode, breg, src_lo, src_bank, size):
    """GP DMA on channel ch; src_lo/src_bank/size are ('x', off) to load
    from the variant record or ('i', value) immediates (A8, X16)."""
    base = 0x4300 + 16 * ch

    def put(v, reg):
        if v[0] == 'x':
            a.lda_x(VAR + v[1])
        else:
            a.lda_i(v[1])
        a.sta(reg)
    a.lda_i(mode); a.sta(base)
    a.lda_i(breg); a.sta(base + 1)
    put(src_lo[0], base + 2); put(src_lo[1], base + 3)
    put(src_bank, base + 4)
    put(size[0], base + 5); put(size[1], base + 6)
    a.lda_i(1 << ch); a.sta(0x420b)


def build():
    a = Asm()
    a.label('reset')
    a.e(0x78, 0x18, 0xfb)                       # SEI CLC XCE
    a.e(0xc2, 0x38)                             # REP #$38 (A16 XY16, binary)
    a.e(0xa2, 0xff, 0x1f, 0x9a)                 # LDX #$1FFF TXS
    a.e(0xa9, 0x00, 0x00, 0x5b)                 # LDA #0 TCD
    a.e(0x85, 0x00)                             # STA $00 (frame counter)
    a.e(0xe2, 0x20)                             # SEP #$20 (A8)
    a.e(0x48, 0xab)                             # PHA PLB (DB = 0)
    a.lda_i(0x80); a.sta(0x2100)                # forced blank
    a.e(0x9c, 0x00, 0x42)                       # STZ $4200
    a.e(0x9c, 0x0c, 0x42)                       # STZ $420C
    # VRAM: 2 x 32 KiB from banks 1 and 2
    a.lda_i(0x80); a.sta(0x2115)
    a.e(0x9c, 0x16, 0x21, 0x9c, 0x17, 0x21)
    dma(a, 7, 1, 0x18, (('i', 0x00), ('i', 0x80)), ('i', 1), (('i', 0x00), ('i', 0x80)))
    dma(a, 7, 1, 0x18, (('i', 0x00), ('i', 0x80)), ('i', 2), (('i', 0x00), ('i', 0x80)))
    # CGRAM 512 bytes and OAM 544 bytes from bank 3
    a.e(0x9c, 0x21, 0x21)
    dma(a, 7, 0, 0x22, (('i', 0x00), ('i', 0x80)), ('i', 3), (('i', 0x00), ('i', 0x02)))
    a.e(0x9c, 0x02, 0x21, 0x9c, 0x03, 0x21)
    dma(a, 7, 0, 0x04, (('i', 0x00), ('i', 0x82)), ('i', 3), (('i', 0x20), ('i', 0x02)))
    # HDMA channel modes and destinations (fixed)
    for ch, (breg, mode, _) in enumerate(HDMA):
        a.lda_i(mode); a.sta(0x4300 + 16 * ch)
        a.lda_i(breg); a.sta(0x4301 + 16 * ch)
    a.lda_i(0x0f); a.sta(0x2100)
    a.lda_i(0x80); a.sta(0x4200)                # NMI on
    a.label('idle')
    a.e(0xcb)                                   # WAI
    a.rel(0x80, 'idle')

    a.label('nmi')
    a.e(0xc2, 0x30)                             # REP #$30
    a.e(0x48, 0xda, 0x5a)                       # PHA PHX PHY
    a.e(0xe2, 0x20)                             # SEP #$20
    a.e(0xad, 0x10, 0x42)                       # LDA $4210
    a.e(0xc2, 0x20)                             # REP #$20
    a.e(0xa5, 0x00, 0x1a, 0x85, 0x00)           # LDA $00 INC STA $00
    a.e(0x29, NV - 1, 0x00)                     # AND #NV-1
    a.e(0xeb, 0x4a, 0xaa)                       # XBA LSR TAX (X = v * 128)
    a.e(0xe2, 0x20)                             # SEP #$20
    a.e(0x9c, 0x0c, 0x42)                       # STZ $420C (HDMA off while set up)
    i = 0
    for reg, n in REGS:
        for _ in range(n):
            a.lda_x(VAR + i); a.sta(reg)
            i += 1
    for ch in range(len(HDMA)):
        for k in range(3):
            a.lda_x(VAR + OFF_HDMA + 3 * ch + k); a.sta(0x4302 + 16 * ch + k)
    # new VRAM slice (word address dest), CGRAM slice, OAM image
    a.lda_i(0x80); a.sta(0x2115)
    a.lda_x(VAR + OFF_VRAM); a.sta(0x2116)
    a.lda_x(VAR + OFF_VRAM + 1); a.sta(0x2117)
    dma(a, 7, 1, 0x18, (('x', OFF_VRAM + 2), ('x', OFF_VRAM + 3)), ('x', OFF_VBANK),
        (('x', OFF_VRAM + 4), ('x', OFF_VRAM + 5)))
    a.lda_x(VAR + OFF_CG); a.sta(0x2121)
    dma(a, 7, 0, 0x22, (('x', OFF_CG + 1), ('x', OFF_CG + 2)), ('i', 3),
        (('x', OFF_CG + 3), ('i', 0)))
    a.e(0x9c, 0x02, 0x21, 0x9c, 0x03, 0x21)
    dma(a, 7, 0, 0x04, (('x', OFF_OAM), ('x', OFF_OAM + 1)), ('i', 3), (('i', 0x20), ('i', 0x02)))
    a.lda_x(VAR + OFF_HDMAEN); a.sta(0x420c)
    a.e(0xc2, 0x30)                             # REP #$30
    a.e(0x7a, 0xfa, 0x68)                       # PLY PLX PLA
    a.e(0x40)                                   # RTI
    a.label('rti')
    a.e(0x40)
    a.resolve()
    assert BANK + len(a.b) <= VAR, hex(len(a.b))
    return a


def reg_value(r, reg, k, full):
    if reg == 0x2100:
        return 0x0f if r.random() < 0.8 else r.randrange(0x10)
    if reg == 0x2105:
        modes = [0] * 15 + [1] * 35 + [2] * 10 + [3] * 10 + [4] * 8 + [7] * 12
        if full:
            modes += [5] * 6 + [6] * 4
        return r.choice(modes) | (r.randrange(16) << 4) | (8 if r.random() < 0.5 else 0)
    if reg == 0x2106:
        return 0 if r.random() < 0.6 else r.randrange(256)
    if 0x210d <= reg <= 0x2114:
        return r.randrange(256) if k == 0 else r.randrange(8)
    if 0x211b <= reg <= 0x211e:                 # M7A..M7D, little-endian writes
        if r.random() < 0.6:
            ident = 0x100 if reg in (0x211b, 0x211e) else 0
            v = (ident + r.randrange(-0x60, 0x60)) & 0xffff
        else:
            v = r.randrange(0x10000)
        return v & 0xff if k == 0 else v >> 8
    if reg in (0x211f, 0x2120):
        return r.randrange(256) if k == 0 else r.randrange(0x20)
    if reg == 0x212c:
        return r.randrange(32) | r.randrange(32)
    if reg == 0x2133:
        v = r.choice([0, 0, 0, 0, 0x04, 0x40, 0x44])
        if full and r.random() < 0.3:
            v |= r.choice([0x01, 0x02, 0x08, 0x09, 0x03])
        return v
    return r.randrange(256)


def hdma_table(r, nbytes):
    t = bytearray()
    lines = 0
    while lines < 240:
        if r.random() < 0.2:
            n = r.randrange(1, 9)
            t.append(0x80 | n)
            for _ in range(n * nbytes):
                t.append(r.randrange(256))
        else:
            n = r.choice([1, 2, 3, 4, 6, 8, 12, 16, 24, 40, 64, 100])
            t.append(n)
            for _ in range(nbytes):
                t.append(r.randrange(256))
        lines += n
    t.append(0)
    return t


def image(a, seed, full):
    r = random.Random(seed)
    rom = bytearray(8 * BANK)
    rom[:len(a.b)] = a.b
    # banks 1-2: VRAM data, half of the 32-byte blocks zero (blank tiles)
    for o in range(BANK, 3 * BANK, 32):
        if r.random() < 0.5:
            blk = bytes(r.randrange(256) if r.random() < 0.7 else 0 for _ in range(32))
            rom[o:o + 32] = blk
    # bank 3: CGRAM (512) at $8000, OAM images and CGRAM slices after it
    for o in range(3 * BANK, 4 * BANK):
        rom[o] = r.randrange(256)
    # banks 4-7: HDMA tables
    hpos = [4 * BANK]

    def place(t):
        if (hpos[0] % BANK) + len(t) > BANK:
            hpos[0] = (hpos[0] // BANK + 1) * BANK
        assert hpos[0] + len(t) <= 8 * BANK, 'HDMA tables overflow'
        o = hpos[0]
        rom[o:o + len(t)] = t
        hpos[0] += len(t)
        return BANK + (o % BANK), o // BANK
    for v in range(NV):
        rec = bytearray(VREC)
        i = 0
        for reg, n in REGS:
            for k in range(n):
                rec[i] = reg_value(r, reg, k, full)
                i += 1
        for ch, (_, _, nb) in enumerate(HDMA):
            adr, bank = place(hdma_table(r, nb))
            struct.pack_into('<HB', rec, OFF_HDMA + 3 * ch, adr, bank)
        rec[OFF_HDMAEN] = r.randrange(128)
        struct.pack_into('<HHHB', rec, OFF_VRAM, r.randrange(0x8000),
                         0x8000 + r.randrange(0x7000), r.randrange(256, 1025) * 2, r.choice([1, 2]))
        struct.pack_into('<BHB', rec, OFF_CG, r.randrange(256), 0x8000 + r.randrange(0x7f00),
                         r.randrange(2, 65))
        struct.pack_into('<H', rec, OFF_OAM, 0x8000 + r.randrange(0x7d00))
        o = VAR - BANK + v * VREC
        rom[o:o + VREC] = rec
    h = 0x7fc0
    rom[h:h + 21] = b'FROG2000 PPU MIX       '
    rom[h + 0x15] = 0x20
    rom[h + 0x16] = 0x00
    rom[h + 0x17] = 0x08                         # 256 KiB
    rom[h + 0x18] = 0x00
    rom[h + 0x19] = 0x01
    rom[h + 0x1a] = 0x33
    rom[h + 0x1b] = 0x00
    rt = a.labels['rti']
    vec = {0xffe4: rt, 0xffe6: rt, 0xffea: a.labels['nmi'], 0xffee: rt,
           0xfff4: rt, 0xfffa: rt, 0xfffc: a.labels['reset'], 0xfffe: rt}
    for adr, val in vec.items():
        struct.pack_into('<H', rom, adr - 0x8000, val)
    rom[h + 0x1c:h + 0x20] = b'\x00\x00\x00\x00'
    s = (sum(rom) + 0x1fe) & 0xffff
    struct.pack_into('<HH', rom, h + 0x1c, s ^ 0xffff, s)
    return bytes(rom)


def main(argv):
    seed, full, out = 1, False, None
    it = iter(argv)
    for x in it:
        if x == '--seed':
            seed = int(next(it), 0)
        elif x == '--full':
            full = True
        elif out is None:
            out = x
        else:
            print(__doc__, file=sys.stderr)
            return 2
    if out is None:
        print(__doc__, file=sys.stderr)
        return 2
    a = build()
    open(out, 'wb').write(image(a, seed, full))
    print('%s: seed %d%s, %d bytes of code' % (out, seed, ' full' if full else '', len(a.b)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
