#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""flushdefer.py OUT.sfc [--variant N]

Writes a 32 KiB LoROM that exercises patch 0009 (window-position flushes
deferred while the window is unused).  Mode 1, BG1 + 34 sprites on lines
41-48 (range over), colour math per variant.  Every frame, 13 V-IRQs
(lines 20 .. 232) each write new window positions ($2126/$2127, odd ones
also $2128/$2129), which 0009 defers when no layer uses the window, and
then do one of the things that must render the deferred lines first or
must survive a longer merged range:
  BG1 H scroll ($210D: captured per line, no flush),
  nothing (line 47: the deferral's range-over flags, OBJLines[46]),
  $2102/$2103 with priority rotation (the first sprite changes: the
  overlapping sprites on lines 41-48 swap priority, range over drops others),
  $213E read -> backdrop colour (the range-over flags ORed at deferral),
  VRAM word write $2116-$2119 (tilemap row 8, then row 25),
  OAM write $2102-$2104 (sprite 100 on lines 79-86),
  $212E/$2130 (variant 2: the window becomes used on odd frames),
  $2133 bit 3 (variants 1, 2: pseudo-hires on alternate frames),
  general DMA to VRAM (tilemap row 15),
  $2138 OAM read -> backdrop colour,
  OAM high table write (sizes of sprites 0-3 in the range-over band),
  a $213E read in vblank (line 232).
Variants: 0 windows disabled ($2123-$2125 = 0); 1 windows enabled for BG1,
OBJ and colour but masked ($212E/$212F = 0, $2130 colour window "never"),
colour math (sub-screen add); 2 as 1, plus the window used by BG1 on odd
frames and the colour window "outside" on frames 2-3 mod 4.  Added at the
integration of round 5 (ROMs that catch mutants
the first three do not): 3 as 0, with a priority-rotation $2138 read burst
(4 x LDA $2138 on line 47) before the $2102/$2103 write, so the deferred
range sees FirstSprite move without an OAM write (the S9xGetPPU flush hook);
4 BG1 uses only W2 on the main screen and OBJ only W1, on the sub screen
alone (TS/TSW), with colour math: W1 counts as used only through the
sub-screen mask term; 5 only W1 is enabled, for OBJ through TMW: a
swapped W1/W2 enable table would call W1 unused.  The video hash
depends on every case (backdrop colour from the reads, visible tiles and
sprites in the deferred lines).  Use with frogbench hashes (base vs final,
test/gengate.sh).  No ROM goes into the repository.
Only for the core in this directory: it writes and reads picture memory while
the picture is on, which a Super NES refuses (test/strict/strict.txt).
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

    def rel(self, op, n):
        self.e(op)
        self.fix.append(('r', len(self.b), n))
        self.e(0)

    def ptr(self, n):                   # 2-byte pointer to a label
        self.fix.append(('a', len(self.b), n))
        self.e(0, 0)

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

    # A8 X16 helpers
    def sta(self, adr):
        self.e(0x8d, adr, adr >> 8)

    def lda_i(self, v):
        self.e(0xa9, v)

    def stz(self, adr):
        self.e(0x9c, adr, adr >> 8)

    def w(self, adr, v):               # LDA #v STA adr
        self.lda_i(v)
        self.sta(adr)


FRAME, IDX, HIRES = 0x10, 0x12, 0x14
SCHED = [(20, 'scroll'), (47, 'none'), (52, 'prio'), (60, 'rto'), (75, 'vram8'), (90, 'oam'),
         (100, 'win'), (110, 'hires'), (130, 'dma'), (150, 'oamread'),
         (170, 'high'), (215, 'vram25'), (232, 'rto')]


def build(v):
    global SCHED
    if v == 3:
        SCHED = [(20, 'scroll'), (47, 'prioread'), (52, 'prio'), (60, 'rto'), (232, 'rto')]
    if v in (4, 5):
        SCHED = [(20, 'scroll'), (47, 'none'), (60, 'rto'), (75, 'vram8'), (100, 'none'), (150, 'none'), (232, 'rto')]
    a = Asm()
    a.label('reset')
    a.e(0x78, 0x18, 0xfb)                       # SEI CLC XCE
    a.e(0xc2, 0x38)                             # REP #$38
    a.e(0xa2, 0xff, 0x1f, 0x9a)                 # LDX #$1FFF TXS
    a.e(0xa9, 0x00, 0x00, 0x5b)                 # LDA #0 TCD
    a.e(0xe2, 0x20)                             # SEP #$20 (A8 X16)
    a.e(0x48, 0xab)                             # PHA PLB (DB=0)
    a.w(0x2100, 0x80)                           # force blank
    a.stz(0x4200)
    a.e(0xa2, 0x00, 0x00)
    a.label('clr')
    a.e(0x74, 0x00, 0xe8, 0xe0, 0x40, 0x00)     # STZ $00,X INX CPX #$40
    a.rel(0xd0, 'clr')

    def dma(dst_reg, mode, vaddr, src, n):     # channel 0, A8 X16
        if vaddr is not None:
            a.w(0x2115, 0x80)
            a.e(0xa2, vaddr & 0xff, vaddr >> 8, 0x8e, 0x16, 0x21)    # LDX # STX $2116
        a.w(0x4300, mode)
        a.w(0x4301, dst_reg)
        a.abs16(0xa2, src)
        a.e(0x8e, 0x02, 0x43)
        a.stz(0x4304)
        a.e(0xa2, n & 0xff, n >> 8, 0x8e, 0x05, 0x43)
        a.w(0x420b, 0x01)

    dma(0x18, 0x01, 0x0000, 'tiles', 2048)      # 64 4bpp tiles at VRAM $0000
    dma(0x18, 0x01, 0x0400, 'tmap', 2048)       # BG1 map at VRAM $0400
    a.stz(0x2121)
    dma(0x22, 0x00, None, 'pal', 512)
    a.stz(0x2102)
    a.stz(0x2103)
    dma(0x04, 0x00, None, 'oam', 544)
    a.w(0x2105, 0x01)                           # mode 1
    a.w(0x2107, 0x04)                           # BG1 map $0400, 32x32
    a.stz(0x210b)                               # BG1 chr $0000
    a.stz(0x2101)                               # OBJ 8/16, base $0000
    a.w(0x212c, 0x11)                           # TM = BG1 + OBJ
    if v == 5:
        a.stz(0x2123)                           # BG: no windows
        a.w(0x2125, 0x02)                       # OBJ: W1 only
        a.stz(0x212d)
        a.w(0x212e, 0x10)                       # TMW = OBJ: W1 used on main, W2 unused
        a.stz(0x212f)
        a.stz(0x2130)
        a.stz(0x2131)
    elif v == 4:
        a.w(0x2123, 0x08)                       # BG1: W2 only
        a.w(0x2125, 0x02)                       # OBJ: W1 only
        a.w(0x212c, 0x01)                       # TM = BG1 only
        a.w(0x212d, 0x10)                       # TS = OBJ
        a.w(0x212e, 0x01)                       # TMW = BG1 (W2 used on main)
        a.w(0x212f, 0x10)                       # TSW = OBJ (W1 used on sub only)
        a.w(0x2130, 0x02)
        a.w(0x2131, 0x21)
    elif v in (0, 3):
        for r in (0x2123, 0x2124, 0x2125, 0x212d, 0x212e, 0x212f, 0x2130, 0x2131):
            a.stz(r)
    else:
        a.w(0x2123, 0x0a)                       # W1, W2 enabled for BG1
        a.w(0x2125, 0xa2)                       # OBJ W1, colour W1 + W2
        a.w(0x212d, 0x10)                       # TS = OBJ
        a.stz(0x212e)
        a.stz(0x212f)
        a.w(0x2130, 0x02)                       # colour window never; add sub-screen
        a.w(0x2131, 0x21)                       # add on BG1 + backdrop
    a.w(0x2126, 0x40)
    a.w(0x2127, 0xc0)
    a.w(0x2128, 0x20)
    a.w(0x2129, 0x60)
    a.w(0x2100, 0x0f)                           # display on
    a.abs16(0x20, 'set_irq')
    a.w(0x4200, 0xa0)                           # NMI + V-IRQ
    a.e(0x58)                                   # CLI
    a.label('idle')
    a.e(0xcb)                                   # WAI
    a.rel(0x80, 'idle')

    a.label('set_irq')                          # A8 X16
    a.e(0xc2, 0x20, 0xa5, IDX, 0x29, 0xff, 0x00, 0x0a, 0xaa)    # REP #$20 LDA idx AND ASL TAX
    a.abs16(0xbd, 'lines')                      # LDA lines,X
    a.e(0x8d, 0x09, 0x42, 0xe2, 0x20, 0x60)     # STA $4209 SEP #$20 RTS

    a.label('irq')
    a.e(0x48, 0xda, 0x5a)                       # PHA PHX PHY
    a.e(0xad, 0x11, 0x42)                       # LDA $4211
    # new window positions: W1 left/right always, W2 on odd entries
    a.e(0xa5, FRAME, 0x0a, 0x0a, 0x18, 0x65, IDX, 0x69, 0x11)   # (frame*4 + idx + $11)
    a.sta(0x2126)
    a.e(0x49, 0xff)
    a.sta(0x2127)
    a.e(0xa5, IDX, 0x29, 0x01)
    a.rel(0xf0, 'even')
    a.e(0xa5, FRAME, 0x18, 0x65, IDX, 0x0a)     # (frame + idx) * 2
    a.sta(0x2128)
    a.e(0x69, 0x30)
    a.sta(0x2129)
    a.label('even')
    a.e(0xc2, 0x20, 0xa5, IDX, 0x29, 0xff, 0x00, 0x0a, 0xaa, 0xe2, 0x20)
    a.abs16(0xfc, 'acts')                       # JSR (acts,X)
    a.e(0xe6, IDX)                              # INC idx
    a.abs16(0x20, 'set_irq')
    a.e(0x7a, 0xfa, 0x68, 0x40)                 # PLY PLX PLA RTI

    a.label('nmi')
    a.e(0x48, 0xda, 0x5a)
    a.e(0xad, 0x10, 0x42)                       # LDA $4210
    a.e(0xe6, FRAME)
    a.e(0x64, IDX)                              # STZ idx
    a.abs16(0x20, 'set_irq')
    a.e(0x7a, 0xfa, 0x68, 0x40)

    # actions (A8 X16, RTS)
    a.label('a_scroll')
    a.e(0xa5, FRAME)
    a.sta(0x210d)
    a.stz(0x210d)
    a.e(0x60)
    a.label('a_none')
    a.e(0x60)
    a.label('a_rto')                            # backdrop = STAT77 | frame
    a.e(0xad, 0x3e, 0x21)                       # LDA $213E
    a.stz(0x2121)
    a.sta(0x2122)
    a.e(0xa5, FRAME, 0x29, 0x1f)
    a.sta(0x2122)
    a.e(0x60)

    def vram(lbl, row, pal):
        a.label(lbl)
        a.w(0x2115, 0x80)
        a.e(0xc2, 0x20)
        a.e(0xa5, FRAME, 0x29, 0x1f, 0x00, 0x09, (0x400 + 32 * row) & 0xff, (0x400 + 32 * row) >> 8)
        a.e(0x8d, 0x16, 0x21)
        a.e(0xa5, FRAME, 0x29, 0x3f, 0x00, 0x09, 0x00, pal << 2)
        a.e(0x8d, 0x18, 0x21)                   # 16-bit STA: $2118 then $2119
        a.e(0xe2, 0x20, 0x60)
    vram('a_vram8', 8, 1)
    vram('a_vram25', 25, 2)

    a.label('a_oam')                            # sprite 100: X frame, Y 78
    a.w(0x2102, 0xc8)
    a.stz(0x2103)
    a.e(0xa5, FRAME)
    a.sta(0x2104)
    a.w(0x2104, 78)
    a.e(0xa5, FRAME, 0x29, 0x3f)
    a.sta(0x2104)
    a.w(0x2104, 0x34)
    a.e(0x60)

    a.label('a_win')
    if v == 2:
        a.e(0xa5, FRAME, 0x29, 0x01)            # window used by BG1 on odd frames
        a.sta(0x212e)
        a.e(0xa5, FRAME, 0x29, 0x02, 0x0a, 0x0a, 0x0a, 0x09, 0x02)   # $10 on frames 2-3 mod 4
        a.sta(0x2130)
    a.e(0x60)

    a.label('a_hires')
    if v != 0:
        a.e(0xa5, HIRES, 0x49, 0x08, 0x85, HIRES)
        a.sta(0x2133)
    a.e(0x60)

    a.label('a_dma')                            # 64 bytes of map, row 15
    a.w(0x2115, 0x80)
    a.e(0xa2, 0xe0, 0x05, 0x8e, 0x16, 0x21)     # $0400 + 15*32
    a.w(0x4310, 0x01)
    a.w(0x4311, 0x18)
    a.e(0xc2, 0x20, 0xa5, FRAME, 0x29, 0x07, 0x00)
    a.e(0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x18)   # *64 CLC
    a.abs16(0x69, 'tmap')                       # ADC #tmap
    a.e(0x8d, 0x12, 0x43, 0xe2, 0x20)
    a.stz(0x4314)
    a.e(0xa2, 0x40, 0x00, 0x8e, 0x15, 0x43)
    a.w(0x420b, 0x02)
    a.e(0x60)

    a.label('a_oamread')                        # backdrop = OAM byte (frame & 7)
    a.stz(0x2102)
    a.stz(0x2103)
    a.e(0xa5, FRAME, 0x29, 0x07, 0xaa)          # TAX (X high byte stays 0)
    a.label('rdl')
    a.e(0xad, 0x38, 0x21)                       # LDA $2138
    a.e(0xca)                                   # DEX
    a.rel(0x10, 'rdl')                          # BPL
    a.stz(0x2121)
    a.sta(0x2122)
    a.w(0x2122, 0x15)
    a.e(0x60)

    a.label('a_prioread')                       # 4 x $2138: OAMAddr += 2 -> FirstSprite+1 with rotation
    for _ in range(4):
        a.e(0xad, 0x38, 0x21)
    a.e(0x60)

    a.label('a_prio')                           # OAM priority rotation: first sprite 2*frame & 127
    a.e(0xa5, FRAME, 0x0a)
    a.sta(0x2102)
    a.w(0x2103, 0x80)
    a.e(0x60)

    a.label('a_high')                           # sizes of sprites 0-3
    a.stz(0x2102)
    a.w(0x2103, 0x01)
    a.e(0xa5, FRAME, 0x29, 0xaa)
    a.sta(0x2104)
    a.e(0x60)

    a.label('acts')
    for _, n in SCHED:
        a.ptr('a_' + n)
    a.data('lines', b''.join(struct.pack('<H', l) for l, _ in SCHED) + struct.pack('<H', 0x1ff))
    tiles = bytearray()
    for t in range(64):                         # framed boxes, colour 1-15, clear inside
        c = t % 15 + 1
        rows = [0xff] + [0x81 | (0x10 >> (t & 3))] * 6 + [0xff]
        lo, hi = bytearray(16), bytearray(16)
        for r, m in enumerate(rows):
            lo[2 * r] = m if c & 1 else 0
            lo[2 * r + 1] = m if c & 2 else 0
            hi[2 * r] = m if c & 4 else 0
            hi[2 * r + 1] = m if c & 8 else 0
        tiles += lo + hi
    a.data('tiles', tiles)
    tm = bytearray()
    for y in range(32):
        for x in range(32):
            tm += struct.pack('<H', ((x * 5 + y * 3) & 63) | ((y & 7) << 10))
    for _ in range(8):                          # 8 extra rows for a_dma (64 bytes each)
        tm += bytes(64)
    a.data('tmap', tm[:2048 + 64 * 8])
    pal = bytearray()
    for i in range(256):
        pal += struct.pack('<H', (i * 0x2345 + 0x0c63) & 0x7fff)
    a.data('pal', pal)
    oam = bytearray()
    for i in range(128):
        if i < 34:
            oam += bytes((i * 7 & 0xff, 40, i & 63, 0x30 | ((i & 7) << 1)))
        else:
            oam += bytes((0, 0xe0, 0, 0))
    oam += bytes(32)
    a.data('oam', oam)
    a.resolve()
    return a


def image(a, v):
    rom = bytearray(b'\xff' * 0x8000)
    assert len(a.b) <= 0x7fb0, len(a.b)
    rom[:len(a.b)] = a.b
    h = 0x7fc0
    rom[h:h + 21] = ('FROG2000 FLUSHDEFER V%d ' % v).encode()[:21].ljust(21)
    rom[h + 0x15] = 0x20
    rom[h + 0x16] = 0x00
    rom[h + 0x17] = 0x05                         # 32 KiB
    rom[h + 0x18] = 0x00
    rom[h + 0x19] = 0x01
    rom[h + 0x1a] = 0x33
    rom[h + 0x1b] = 0x00
    vec = {0xffea: a.labels['nmi'], 0xffee: a.labels['irq'], 0xfffc: a.labels['reset']}
    for adr, val in vec.items():
        struct.pack_into('<H', rom, adr - 0x8000, val)
    rom[h + 0x1c:h + 0x20] = b'\x00\x00\x00\x00'
    s = (sum(rom) + 0x1fe) & 0xffff
    struct.pack_into('<HH', rom, h + 0x1c, s ^ 0xffff, s)
    return bytes(rom)


def main(argv):
    v = 0
    if len(argv) == 3 and argv[1] == '--variant':
        v = int(argv[2])
        argv = argv[:1]
    if len(argv) != 1 or v not in (0, 1, 2, 3, 4, 5):
        print(__doc__, file=sys.stderr)
        return 2
    a = build(v)
    open(argv[0], 'wb').write(image(a, v))
    print('%s: %d bytes of code and data' % (argv[0], len(a.b)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
