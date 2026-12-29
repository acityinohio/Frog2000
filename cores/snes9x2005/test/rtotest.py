#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""rtotest.py OUT.sfc

Writes a 32 KiB LoROM program that exercises the OBJ range-over/time-over
flags ($213E STAT77) against the strip renderer of patch 0001, which
re-implements how PPU.RangeTimeOver is accumulated over a partial screen
update.  No ROM of the gate set reads $213E.

Each frame the NMI handler DMAs one of 16 OAM layouts (31..35 small sprites
on one band for range over, 14..25 large sprites on another for time over,
large sprites wrapping from Y=$F8, sprites at X=-8 and X=-256) and toggles the
OBJ size select between 8/16 and 8/32.  Eight V-timer IRQs per frame (lines
20, 44, 47, 100, 116, 130, 180, 223: inside and at the ends of 8-line strip
bands) read $213E mid-frame, which forces a partial FLUSH_REDRAW, and write
the value into backdrop colour 0, so the video hash depends on every read.
The fourth IRQ (line 100) also moves sprite 0 out of the range-over band
(mid-frame OAM change: S9xSetupOBJ re-runs in the middle of the frame, and
with exactly 33 sprites in the band the flag of the already drawn lines is
no longer in OBJLines[], so only the accumulated PPU.RangeTimeOver keeps it).  The NMI reads $213E once
more for the whole frame.

Use it with test/lockstep.sh (the bus trace records every $213E value) and
with frogbench hashes (base vs S1).  The ROM is generated into a scratch
directory (no ROM goes into the repository).
Only for the core in this directory: it writes sprites and colours while the
picture is on, which a Super NES refuses (test/strict/strict.txt).
"""
import struct
import sys

ORG = 0x8000


class Asm:
    def __init__(self):
        self.b = bytearray()
        self.labels = {}
        self.fix = []

    def pc(self):
        return ORG + len(self.b)

    def e(self, *xs):
        for x in xs:
            self.b.append(x & 0xff)

    def label(self, n):
        self.labels[n] = self.pc()

    def abs16(self, op, n):
        self.e(op)
        self.fix.append(('a', len(self.b), n))
        self.e(0, 0)

    def imm16l(self, op, n):           # 16-bit immediate holding a label
        self.abs16(op, n)

    def rel(self, op, n):
        self.e(op)
        self.fix.append(('r', len(self.b), n))
        self.e(0)

    def data(self, n, bs):
        self.label(n)
        self.b += bytes(bs)

    def resolve(self):
        for kind, at, n in self.fix:
            t = self.labels[n]
            if kind == 'a':
                struct.pack_into('<H', self.b, at, t)
            else:
                d = t - (ORG + at + 1)
                assert -128 <= d <= 127, n
                self.b[at] = d & 0xff


LINES = [20, 44, 47, 100, 116, 130, 180, 223]


def layouts():
    out = []
    for k in range(16):
        lo = []
        hi = [0] * 128                          # bit0 X8, bit1 size
        def spr(x, y, tile, attr, big):
            i = len(lo)
            lo.append((x & 0xff, y & 0xff, tile, attr))
            hi[i] = ((x >> 8) & 1) | (2 if big else 0)
        na = 31 + k % 5                          # 31..35: range over when > 32
        ya = 30 + (k * 7) % 40
        for i in range(na):
            spr((i * 7) & 0xff, ya, 0, 0x30, False)
        nb = 14 + (k * 3) % 12                   # 14..25 large: time over when tiles > 34
        yb = 110 + (k * 5) % 60
        for i in range(nb):
            spr((i * 13 + 3) & 0xff, yb, 0, 0x32, True)
        for i in range(6):                       # large, wrapping from Y=$F8 to lines 0..
            spr(32 * i + 5, 0xf8, 0, 0x34, True)
        for i in range(2):
            spr(0x1f8, 200 + 8 * i, 0, 0x30, False)   # X=-8: partly visible
            spr(0x100, 200 + 8 * i, 0, 0x30, False)   # X=-256: not on screen
        while len(lo) < 128:
            spr(0, 0xe0, 0, 0, False)
        oam = bytearray()
        for s in lo:
            oam += bytes(s)
        for i in range(32):
            v = 0
            for j in range(4):
                v |= hi[i * 4 + j] << (2 * j)
            oam.append(v)
        assert len(oam) == 544
        out.append(oam)
    return out


def build():
    a = Asm()
    a.label('reset')
    a.e(0x78, 0x18, 0xfb)                       # SEI CLC XCE
    a.e(0xc2, 0x38)                             # REP #$38
    a.e(0xa2, 0xff, 0x1f, 0x9a)                 # LDX #$1FFF TXS
    a.e(0xa9, 0x00, 0x00, 0x5b)                 # LDA #0 TCD
    a.e(0xe2, 0x20)                             # SEP #$20
    a.e(0x48, 0xab)                             # PHA PLB (DB=0)
    a.e(0xa9, 0x80, 0x8d, 0x00, 0x21)           # force blank
    a.e(0x9c, 0x00, 0x42)                       # STZ $4200
    a.e(0xa2, 0x00, 0x00)
    a.label('clr')
    a.e(0x74, 0x00, 0xe8, 0xe0, 0x40, 0x00)     # STZ $00,X INX CPX #$40
    a.rel(0xd0, 'clr')
    # OBJ tiles: VRAM $0000, 18 tiles (DMA mode 1 to $2118)
    a.e(0xa9, 0x80, 0x8d, 0x15, 0x21, 0x9c, 0x16, 0x21, 0x9c, 0x17, 0x21)
    a.e(0xa9, 0x01, 0x8d, 0x00, 0x43, 0xa9, 0x18, 0x8d, 0x01, 0x43)
    a.imm16l(0xa2, 'tiles')
    a.e(0x8e, 0x02, 0x43, 0x9c, 0x04, 0x43)
    a.e(0xa2, 0x40, 0x02, 0x8e, 0x05, 0x43)
    a.e(0xa9, 0x01, 0x8d, 0x0b, 0x42)
    # OBJ palette 0..7 (CGRAM 128.., DMA mode 0 to $2122)
    a.e(0xa9, 0x80, 0x8d, 0x21, 0x21)
    a.e(0x9c, 0x00, 0x43, 0xa9, 0x22, 0x8d, 0x01, 0x43)
    a.imm16l(0xa2, 'pal')
    a.e(0x8e, 0x02, 0x43, 0x9c, 0x04, 0x43)
    a.e(0xa2, 0x00, 0x01, 0x8e, 0x05, 0x43)     # 256 bytes
    a.e(0xa9, 0x01, 0x8d, 0x0b, 0x42)
    a.abs16(0x20, 'load_oam')
    a.e(0xa9, 0x10, 0x8d, 0x2c, 0x21)           # TM = OBJ
    a.e(0xa9, 0x0f, 0x8d, 0x00, 0x21)           # display on
    a.abs16(0x20, 'set_irq')
    a.e(0xa9, 0xa0, 0x8d, 0x00, 0x42)           # NMI + V-IRQ
    a.e(0x58)                                   # CLI
    a.label('idle')
    a.e(0xcb)
    a.rel(0x80, 'idle')

    a.label('load_oam')                         # A8 X16
    a.e(0x9c, 0x02, 0x21, 0x9c, 0x03, 0x21)
    a.e(0x9c, 0x00, 0x43, 0xa9, 0x04, 0x8d, 0x01, 0x43)
    a.e(0xc2, 0x20, 0xa5, 0x10, 0x29, 0x0f, 0x00, 0x0a, 0xaa)   # REP #$20 LDA $10 AND #$F ASL TAX
    a.abs16(0xbd, 'oamtab')                     # LDA oamtab,X
    a.e(0x8d, 0x02, 0x43, 0xa9, 0x20, 0x02, 0x8d, 0x05, 0x43)
    a.e(0xe2, 0x20, 0x9c, 0x04, 0x43, 0xa9, 0x01, 0x8d, 0x0b, 0x42)
    a.e(0xa5, 0x10, 0x4a, 0x4a, 0x4a, 0x4a, 0x29, 0x01)        # size select from frame bit 4
    a.e(0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x8d, 0x01, 0x21)
    a.e(0x60)

    a.label('set_irq')                          # A8 X16
    a.e(0xc2, 0x20, 0xa5, 0x12, 0x29, 0x07, 0x00, 0x0a, 0xaa)
    a.abs16(0xbd, 'lines')
    a.e(0x8d, 0x09, 0x42, 0xe2, 0x20, 0x60)

    a.label('irq')
    a.e(0x48, 0xda)                             # PHA PHX
    a.e(0xad, 0x11, 0x42)                       # LDA $4211
    a.e(0xad, 0x3e, 0x21, 0x85, 0x30)           # LDA $213E STA $30
    a.e(0x9c, 0x21, 0x21, 0x8d, 0x22, 0x21)     # colour 0 low = STAT77
    a.e(0xa5, 0x12, 0x0a, 0x0a, 0x8d, 0x22, 0x21)
    a.e(0xa5, 0x12, 0xc9, 0x03)
    a.rel(0xd0, 'skip')
    a.e(0x9c, 0x02, 0x21, 0x9c, 0x03, 0x21)
    a.e(0xa9, 0x10, 0x8d, 0x04, 0x21)           # sprite 0 X
    a.e(0xa5, 0x30, 0x09, 0x90, 0x8d, 0x04, 0x21)   # Y = STAT77 | $90 (lines 145+)
    a.e(0x9c, 0x04, 0x21, 0xa9, 0x30, 0x8d, 0x04, 0x21)
    a.label('skip')
    a.e(0xa5, 0x12, 0x1a, 0x29, 0x07, 0x85, 0x12)
    a.abs16(0x20, 'set_irq')
    a.e(0xfa, 0x68, 0x40)

    a.label('nmi')
    a.e(0x48, 0xda)
    a.e(0xad, 0x10, 0x42)                       # LDA $4210
    a.e(0xad, 0x3e, 0x21)                       # LDA $213E
    a.e(0x9c, 0x21, 0x21, 0x8d, 0x22, 0x21, 0xa9, 0x7c, 0x8d, 0x22, 0x21)
    a.e(0xe6, 0x10)                             # INC $10
    a.abs16(0x20, 'load_oam')
    a.e(0xfa, 0x68, 0x40)

    a.label('rti')
    a.e(0x40)

    lay = layouts()
    for i, l in enumerate(lay):
        a.data('oam%d' % i, l)
    a.label('oamtab')
    tab = len(a.b)
    a.b += bytes(32)
    a.data('lines', b''.join(struct.pack('<H', v) for v in LINES))
    a.data('tiles', bytes(((i * 37 + 11) ^ (i >> 5)) & 0xff for i in range(576)))
    pal = bytearray()
    for i in range(128):
        pal += struct.pack('<H', (i * 0x1234 + 0x0421) & 0x7fff)
    a.data('pal', pal)
    a.resolve()
    for i in range(16):
        struct.pack_into('<H', a.b, tab + 2 * i, a.labels['oam%d' % i])
    return a


def image(a):
    rom = bytearray(b'\xff' * 0x8000)
    assert len(a.b) <= 0x7fb0, len(a.b)
    rom[:len(a.b)] = a.b
    h = 0x7fc0
    rom[h:h + 21] = b'FROG2000 RTO TEST      '
    rom[h + 0x15] = 0x20
    rom[h + 0x16] = 0x00
    rom[h + 0x17] = 0x05                         # 32 KiB
    rom[h + 0x18] = 0x00
    rom[h + 0x19] = 0x01
    rom[h + 0x1a] = 0x33
    rom[h + 0x1b] = 0x00
    rt = a.labels['rti']
    vec = {0xffe4: rt, 0xffe6: rt, 0xffea: a.labels['nmi'], 0xffee: a.labels['irq'],
           0xfff4: rt, 0xfffa: rt, 0xfffc: a.labels['reset'], 0xfffe: rt}
    for adr, v in vec.items():
        struct.pack_into('<H', rom, adr - 0x8000, v)
    rom[h + 0x1c:h + 0x20] = b'\x00\x00\x00\x00'
    s = (sum(rom) + 0x1fe) & 0xffff
    struct.pack_into('<HH', rom, h + 0x1c, s ^ 0xffff, s)
    return bytes(rom)


def main(argv):
    if len(argv) != 1:
        print(__doc__, file=sys.stderr)
        return 2
    a = build()
    open(argv[0], 'wb').write(image(a))
    print('%s: %d bytes of code and data' % (argv[0], len(a.b)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
