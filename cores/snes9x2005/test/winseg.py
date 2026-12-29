#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""winseg.py OUT.sfc [--variant N]

Writes a 32 KiB LoROM that exercises patch 0012 (window-edge flushes of
USED windows queued as segments and replayed at the next real flush).
Mode 1, BG1 + 34 sprites on lines 41-48 (range over), BG1 and OBJ masked by
their windows on the main screen ($212E), the colour window clips colours
to black inside it and allows colour math only inside ($2130 = $90),
backdrop colour math with the fixed colour.  BG1 uses W1 (v1: W1 AND
W2), OBJ W1, the colour window W2.  Every frame, V-IRQs at the lines of the variant's
schedule each move W1 (left and right) and, on odd entries, W2; each
move is a used-window flush that 0012 queues.  Then the entry's action:
  none     (queue grows: v0 queues 36 moves in a row, more than SF_SEGS)
  fixed    $2132 red/blue (0010 defers it while $2131 bits 0-4 are clear)
  scroll   BG1 H scroll (captured per line, no flush)
  oam      OAM write $2102-$2104 (renders the queue: an empty rest when
           right after a move)
  vram8    VRAM word write (tilemap row 8)
  dma      general DMA to VRAM (tilemap row 15)
  rto      $213E read -> backdrop colour (range-time-over ORed at queueing)
  oamread  $2138 reads -> backdrop colour
  prioread 4 x $2138 with OAM priority rotation (FirstSprite moves, no flush)
  prio     $2102/$2103 priority rotation
  high     OAM high table (sprite sizes in the range-over band)
  obj/obj0 $2101 OBJ name base 1 on odd frames / back to 0 (OBJChanged)
  bright/bright0  $2100 brightness 14 on odd frames / 15
  math/math0      $2131 BG1 colour math on odd frames (then $2132 flushes)
  mode/mode1      $2105 = 5 (hi-res) on odd frames / mode 1
  ilace/ilace0    $2133 interlace on frames 2-3 mod 4 / off
Variants: 0 long queues (36 moves, overflow at 32) with fixed-colour
deferrals, then OAM/VRAM/DMA/$213E; 1 every action interleaved with moves;
2 as 1 with hi-res and interlace frames (segments not allowed there) and
the switches between them in mid-frame.  The video hash depends on every
case.  Use with frogbench hashes (base vs final, test/gengate.sh).  No ROM
goes into the repository.
Only for the core in this directory: it writes picture memory while the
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


FRAME, IDX = 0x10, 0x12


def schedule(v):
    if v == 0:
        acts = []
        for i in range(36):
            acts.append('fixed' if i % 4 == 3 else ('scroll' if i % 9 == 4 else 'none'))
        acts += ['oam', 'none', 'rto', 'none', 'vram8', 'dma', 'none', 'oamread']
        first, step = 4, 5
    else:
        acts = ['none', 'oam', 'fixed', 'vram8', 'none', 'obj', 'none', 'none', 'bright', 'none',
                'oamread', 'prioread', 'prio', 'none', 'fixed', 'math', 'none', 'dma', 'high',
                'none', 'obj0', 'none', 'rto', 'fixed', 'none', 'math0', 'none', 'bright0',
                'none', 'none', 'fixed', 'none', 'scroll', 'none', 'none', 'none', 'oam']
        if v == 2:
            acts[3] = 'mode'
            acts[6] = 'ilace'
            acts[19] = 'mode1'
            acts[24] = 'ilace0'
        first, step = 6, 5
    return [(first + step * i, n) for i, n in enumerate(acts)]


def build(v):
    sched = schedule(v)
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
            a.e(0xa2, vaddr & 0xff, vaddr >> 8, 0x8e, 0x16, 0x21)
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
    a.stz(0x210b)
    a.stz(0x2101)
    a.w(0x212c, 0x11)                           # TM = BG1 + OBJ
    a.w(0x212d, 0x10)                           # TS = OBJ
    a.w(0x2123, 0x0a if v == 1 else 0x02)       # BG1: W1 (v1: W1 AND W2)
    a.w(0x212a, 0x01 if v == 1 else 0x00)       # BG1 window logic AND (v1) / OR
    a.w(0x2125, 0x82)                           # OBJ W1; colour window W2
    a.w(0x212e, 0x11)                           # TMW = BG1 + OBJ (windows used)
    a.stz(0x212f)
    a.w(0x2130, 0x90)                           # clip to black inside W2, math only inside
    a.w(0x2131, 0x20)                           # add fixed colour to the backdrop
    a.w(0x2132, 0x3f)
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

    def odd_value(reg, on, off):                # reg = on if frame odd else off
        lbl = 'z%x_%d' % (reg, len(a.b))
        a.e(0xa5, FRAME, 0x29, 0x01)
        a.rel(0xf0, lbl)
        a.w(reg, on)
        a.e(0x60)
        a.labels[lbl] = a.pc()
        a.w(reg, off)
        a.e(0x60)

    a.label('a_none')
    a.e(0x60)
    a.label('a_scroll')
    a.e(0xa5, FRAME)
    a.sta(0x210d)
    a.stz(0x210d)
    a.e(0x60)
    a.label('a_fixed')                          # red = frame + idx, blue = idx
    a.e(0xa5, FRAME, 0x18, 0x65, IDX, 0x29, 0x1f, 0x09, 0x20)
    a.sta(0x2132)
    a.e(0xa5, IDX, 0x29, 0x1f, 0x09, 0x80)
    a.sta(0x2132)
    a.e(0x60)
    a.label('a_rto')                            # backdrop = STAT77 | frame
    a.e(0xad, 0x3e, 0x21)
    a.stz(0x2121)
    a.sta(0x2122)
    a.e(0xa5, FRAME, 0x29, 0x1f)
    a.sta(0x2122)
    a.e(0x60)
    a.label('a_vram8')
    a.w(0x2115, 0x80)
    a.e(0xc2, 0x20)
    a.e(0xa5, FRAME, 0x29, 0x1f, 0x00, 0x09, (0x400 + 256) & 0xff, (0x400 + 256) >> 8)
    a.e(0x8d, 0x16, 0x21)
    a.e(0xa5, FRAME, 0x29, 0x3f, 0x00, 0x09, 0x00, 0x04)
    a.e(0x8d, 0x18, 0x21)
    a.e(0xe2, 0x20, 0x60)
    a.label('a_oam')                            # sprite 100: X frame + idx, Y 78
    a.w(0x2102, 0xc8)
    a.stz(0x2103)
    a.e(0xa5, FRAME, 0x18, 0x65, IDX)
    a.sta(0x2104)
    a.w(0x2104, 78)
    a.e(0xa5, FRAME, 0x29, 0x3f)
    a.sta(0x2104)
    a.w(0x2104, 0x34)
    a.e(0x60)
    a.label('a_dma')                            # 64 bytes of map, row 15
    a.w(0x2115, 0x80)
    a.e(0xa2, 0xe0, 0x05, 0x8e, 0x16, 0x21)
    a.w(0x4310, 0x01)
    a.w(0x4311, 0x18)
    a.e(0xc2, 0x20, 0xa5, FRAME, 0x29, 0x07, 0x00)
    a.e(0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x18)
    a.abs16(0x69, 'tmap')
    a.e(0x8d, 0x12, 0x43, 0xe2, 0x20)
    a.stz(0x4314)
    a.e(0xa2, 0x40, 0x00, 0x8e, 0x15, 0x43)
    a.w(0x420b, 0x02)
    a.e(0x60)
    a.label('a_oamread')                        # backdrop = OAM byte (frame & 7)
    a.stz(0x2102)
    a.stz(0x2103)
    a.e(0xa5, FRAME, 0x29, 0x07, 0xaa)
    a.label('rdl')
    a.e(0xad, 0x38, 0x21)
    a.e(0xca)
    a.rel(0x10, 'rdl')
    a.stz(0x2121)
    a.sta(0x2122)
    a.w(0x2122, 0x15)
    a.e(0x60)
    a.label('a_prioread')
    for _ in range(4):
        a.e(0xad, 0x38, 0x21)
    a.e(0x60)
    a.label('a_prio')
    a.e(0xa5, FRAME, 0x0a)
    a.sta(0x2102)
    a.w(0x2103, 0x80)
    a.e(0x60)
    a.label('a_high')
    a.stz(0x2102)
    a.w(0x2103, 0x01)
    a.e(0xa5, FRAME, 0x29, 0xaa)
    a.sta(0x2104)
    a.e(0x60)
    a.label('a_obj')
    odd_value(0x2101, 0x01, 0x00)
    a.label('a_obj0')
    a.stz(0x2101)
    a.e(0x60)
    a.label('a_bright')
    odd_value(0x2100, 0x0e, 0x0f)
    a.label('a_bright0')
    a.w(0x2100, 0x0f)
    a.e(0x60)
    a.label('a_math')
    odd_value(0x2131, 0x21, 0x20)
    a.label('a_math0')
    a.w(0x2131, 0x20)
    a.e(0x60)
    a.label('a_mode')
    odd_value(0x2105, 0x05, 0x01)
    a.label('a_mode1')
    a.w(0x2105, 0x01)
    a.e(0x60)
    a.label('a_ilace')
    a.e(0xa5, FRAME, 0x4a, 0x29, 0x01)          # (frame >> 1) & 1
    a.sta(0x2133)
    a.e(0x60)
    a.label('a_ilace0')
    a.stz(0x2133)
    a.e(0x60)

    a.label('acts')
    for _, n in sched:
        a.ptr('a_' + n)
    a.data('lines', b''.join(struct.pack('<H', l) for l, _ in sched) + struct.pack('<H', 0x1ff))
    tiles = bytearray()
    for t in range(64):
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
    for _ in range(8):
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
    rom[h:h + 21] = ('FROG2000 WINSEG V%d ' % v).encode()[:21].ljust(21)
    rom[h + 0x15] = 0x20
    rom[h + 0x16] = 0x00
    rom[h + 0x17] = 0x05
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
    if len(argv) != 1 or v not in (0, 1, 2):
        print(__doc__, file=sys.stderr)
        return 2
    a = build(v)
    open(argv[0], 'wb').write(image(a, v))
    print('%s: %d bytes of code and data' % (argv[0], len(a.b)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
