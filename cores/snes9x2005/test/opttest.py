#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""opttest.py OUT.sfc [--variant N]

Writes a 32 KiB LoROM that exercises the offset-per-tile renderer
(DrawBackgroundOffset, BG modes 2 and 4) and patch 0011 (a run of lines
whose BG and offset-table scroll registers are equal is drawn column by
column, one call per tile row).  BG1 and BG2 use framed, asymmetric tiles
with every palette, priority and H/V flip; the BG3 map is the offset
table (pseudo-random entries, the BG1/BG2 enable bits set on about 3 of
4, bit 15 used by mode 4).  Four HDMA channels write BG1 H, BG2 V, BG3 V
and BG3 H scroll ($210D, $2110, $2112, $2111) in runs of 1 .. 127 lines,
so runs of equal lines start and end at every tile-row phase; two table
sets alternate by frame, and the NMI moves BG1 V, BG2 H and the base of
the BG3 H scroll every frame.  V-IRQs end the render range mid-frame:
line 37 $2105 tile-size toggle, line 101 $2100 brightness, line 150
window 1 position, line 190 a CPU write of BG1 V scroll.
Variants:
  0 mode 2, 8x8 tiles, 32x32 maps, no windows;
  1 mode 2, BG1 16x16, BG1 map 64x32, BG3 map 64x32, window 1 on BG1
    (one clip span, moving), BG2 on the sub-screen with colour math;
  2 mode 4 (BG1 8bpp, BG2 2bpp, offset bit 15 = vertical), BG2 16x16,
    BG2 colour math (add, half);
  3 mode 2, both 16x16, BG3 map 64x64, BG1 masked by window 1 OR window 2
    (up to three clip spans), BG2 by window 1 inverted.
Use with frogbench hashes (base vs final, test/gengate.sh).  No ROM goes
into the repository.
"""
import importlib.util
import os
import struct
import sys

_spec = importlib.util.spec_from_file_location(
    'flushdefer', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'flushdefer.py'))
fd = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(fd)
Asm = fd.Asm

FRAME, IDX = 0x10, 0x12
MODE = {0: 0x02, 1: 0x12, 2: 0x24, 3: 0x32}     # $2105 per variant
IRQ_LINES = [37, 101, 150, 190]


class Rng:
    def __init__(self, s):
        self.s = s & 0xffffffff

    def __call__(self):
        self.s = (self.s * 1103515245 + 12345) & 0xffffffff
        return self.s >> 8


def hdma_table(runs, vals):
    out = bytearray()
    for n, v in zip(runs, vals):
        assert 1 <= n <= 127
        out += bytes((n, v & 0xff, (v >> 8) & 1))
    assert sum(runs) >= 225, sum(runs)
    return out + b'\x00'


def build(v):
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

    dma(0x18, 0x01, 0x0000, 'tiles', 4096)      # 128 4bpp tiles at VRAM $0000
    dma(0x18, 0x01, 0x1000, 'tmap', 2048)       # BG1 map(s) at $1000 (64 wide: $1400 too)
    dma(0x18, 0x01, 0x1400, 'tmap2', 2048)
    dma(0x18, 0x01, 0x1800, 'tmap2', 2048)      # BG2 map at $1800
    dma(0x18, 0x01, 0x2000, 'omap', 4096)       # BG3 (offset table) at $2000
    dma(0x18, 0x01, 0x2800, 'omap', 4096)       # and $2800 (64x64: 4 screens)
    a.stz(0x2121)
    dma(0x22, 0x00, None, 'pal', 512)
    a.w(0x2105, MODE[v])
    a.w(0x2107, 0x11 if v == 1 else 0x10)       # BG1 map $1000, 64x32 for v1
    a.w(0x2108, 0x18)                           # BG2 map $1800, 32x32
    a.w(0x2109, {0: 0x20, 1: 0x21, 2: 0x20, 3: 0x23}[v])
    a.stz(0x210b)                               # BG1/BG2 tiles at $0000
    a.w(0x212c, 0x03 if v != 1 else 0x01)       # TM: BG1 + BG2 (v1: BG1)
    if v == 1:
        a.w(0x212d, 0x02)                       # TS: BG2
        a.w(0x2130, 0x02)
        a.w(0x2131, 0x41)                       # BG1 add, half
        a.w(0x2123, 0x02)                       # BG1 W1
        a.w(0x212e, 0x01)
    elif v == 2:
        a.stz(0x212d)
        a.stz(0x2130)
        a.w(0x2131, 0x42)                       # BG2 add (fixed colour), half
        a.w(0x2132, 0x3f)
        a.w(0x2132, 0x8a)
    elif v == 3:
        a.w(0x2123, 0x3a)                       # BG1 W1 + W2, BG2 W1 inverted
        a.stz(0x212a)
        a.w(0x212e, 0x03)
        a.w(0x2128, 0x90)
        a.w(0x2129, 0xd0)
    a.w(0x2126, 0x30)
    a.w(0x2127, 0x80)
    # HDMA channels 4-7, mode 2 (one register, written twice), bank 0
    for ch, reg in ((4, 0x11), (5, 0x10), (6, 0x12), (7, 0x0d)):
        base = 0x4300 + ch * 16
        a.w(base, 0x02)
        a.w(base + 1, reg)
        a.abs16(0xa2, 'h%d_0' % ch)
        a.e(0x8e, (base + 2) & 0xff, (base + 2) >> 8)
        a.stz(base + 4)
    a.w(0x420c, 0xf0)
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
    a.e(0xa5, FRAME, 0x29, 0x01)                # table set by frame parity
    a.rel(0xd0, 'h_odd')
    for ch in (4, 5, 6, 7):
        a.abs16(0xa2, 'h%d_0' % ch)
        a.e(0x8e, 0x02 + ch * 16, 0x43)
    a.rel(0x80, 'h_done')
    a.label('h_odd')
    for ch in (4, 5, 6, 7):
        a.abs16(0xa2, 'h%d_1' % ch)
        a.e(0x8e, 0x02 + ch * 16, 0x43)
    a.label('h_done')
    a.e(0xa5, FRAME, 0x0a, 0x65, FRAME)         # frame * 3 -> BG1 V
    a.sta(0x210e)
    a.stz(0x210e)
    a.e(0xa5, FRAME, 0x0a, 0x0a, 0x65, FRAME)   # frame * 5 -> BG2 H
    a.sta(0x210f)
    a.e(0xa5, FRAME, 0x4a, 0x4a, 0x4a, 0x4a, 0x4a, 0x4a, 0x4a)   # frame >> 7
    a.sta(0x210f)
    a.w(0x2105, MODE[v])                        # undo the line-37 toggle
    a.w(0x2100, 0x0f)
    a.abs16(0x20, 'set_irq')
    a.e(0x7a, 0xfa, 0x68, 0x40)

    a.label('a_mode')                           # tile size toggle by frame parity
    a.e(0xa5, FRAME, 0x29, 0x01)
    a.rel(0xd0, 'm_odd')
    a.w(0x2105, MODE[v] ^ 0x10)
    a.e(0x60)
    a.label('m_odd')
    a.w(0x2105, MODE[v] ^ 0x20)
    a.e(0x60)
    a.label('a_bright')
    a.e(0xa5, FRAME, 0x29, 0x01, 0x49, 0x0e)    # 14 / 15
    a.sta(0x2100)
    a.e(0x60)
    a.label('a_win')
    a.e(0xa5, FRAME, 0x0a, 0x0a, 0x29, 0x7f)    # (frame * 4) & 0x7f
    a.sta(0x2126)
    a.e(0x18, 0x69, 0x60)                       # + 0x60
    a.sta(0x2127)
    a.e(0x60)
    a.label('a_vscroll')
    a.e(0xa5, FRAME, 0x49, 0x55)
    a.sta(0x210e)
    a.stz(0x210e)
    a.e(0x60)
    a.label('a_high')
    a.e(0x60)
    a.label('acts')
    for n in ('mode', 'bright', 'win', 'vscroll', 'high'):
        a.ptr('a_' + n)
    a.data('lines', b''.join(struct.pack('<H', l) for l in IRQ_LINES) + struct.pack('<H', 0x1ff))

    # HDMA tables: runs of 1 .. 127 lines, so equal runs start and end at
    # every tile-row phase; set 1 is set 0 with the runs rotated.
    runs = {4: [100, 24, 1, 2, 98],
            5: [5, 5, 5, 50, 2, 90, 1, 67],
            6: [17, 40, 3, 60, 1, 25, 7, 72],
            7: [9, 1, 1, 3, 13, 2, 7, 20, 1, 5, 30, 4, 11, 17, 6, 40, 8, 48]}
    r = Rng(0x5eed + v)
    for ch, rl in runs.items():
        for k in (0, 1):
            rr = rl[k * 3 % len(rl):] + rl[:k * 3 % len(rl)]
            if ch == 6:                         # BG3 V: offset-table row
                vals = [(r() & 0x1f) * 8 + (r() & 7) for _ in rr]
            else:
                vals = [r() & 0x1ff for _ in rr]
            a.data('h%d_%d' % (ch, k), hdma_table(rr, vals))

    tiles = bytearray()
    for t in range(128):                        # asymmetric frames; tile 0 clear
        lo, hi = bytearray(16), bytearray(16)
        for row in range(8):
            for col in range(8):
                if t == 0:
                    c = 0
                elif row == 0 or col == 0:
                    c = t % 15 + 1
                elif row == col or (row == 7 and col < 4):
                    c = (t * 7 + row) % 15 + 1
                elif (row * 3 + col + t) % 5 == 0:
                    c = 0
                else:
                    c = (t + row * 2 + col) % 16
                bit = 0x80 >> col
                if c & 1:
                    lo[2 * row] |= bit
                if c & 2:
                    lo[2 * row + 1] |= bit
                if c & 4:
                    hi[2 * row] |= bit
                if c & 8:
                    hi[2 * row + 1] |= bit
        tiles += lo + hi
    a.data('tiles', tiles)
    tmask = 63 if v == 2 else 127
    for name, seed in (('tmap', 11), ('tmap2', 29)):
        r = Rng(seed + v)
        tm = bytearray()
        for _ in range(1024):
            x = r()
            t = x & tmask if x & 0x7000 else 0
            tm += struct.pack('<H', t | (x & 0xfc00))   # palette, priority, flips
        a.data(name, tm)
    r = Rng(0x0ff5 + v)
    om = bytearray()
    for _ in range(2048):
        x = r()
        e = x & 0x03ff
        if x & 0x3000:
            e |= 0x2000
        if x & 0xc000:
            e |= 0x4000
        e |= (x >> 2) & 0x8000
        om += struct.pack('<H', e)
    a.data('omap', om)
    pal = bytearray()
    for i in range(256):
        pal += struct.pack('<H', (i * 0x1b35 + 0x0c63) & 0x7fff)
    a.data('pal', pal)
    a.resolve()
    return a


def image(a, v):
    rom = bytearray(b'\xff' * 0x8000)
    assert len(a.b) <= 0x7fb0, len(a.b)
    rom[:len(a.b)] = a.b
    h = 0x7fc0
    rom[h:h + 21] = ('FROG2000 OPTTEST V%d ' % v).encode()[:21].ljust(21)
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
    if len(argv) != 1 or v not in (0, 1, 2, 3):
        print(__doc__, file=sys.stderr)
        return 2
    a = build(v)
    open(argv[0], 'wb').write(image(a, v))
    print('%s: %d bytes of code and data' % (argv[0], len(a.b)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
