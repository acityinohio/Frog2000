#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""fixedcolour.py OUT.sfc [--variant N]

Writes a 32 KiB LoROM that exercises patch 0010 (a $2132 fixed-colour
write does not end the render range while no BG/OBJ layer does colour
math: per-line fixed colour).  Mode 1, BG1 + 34 sprites on lines 41-48
(range over), HDMA channel 7 writes $2132 on every line (repeat mode, 224
values cycling through the blue, green and red component bits, with runs
of equal values; two tables on alternate frames), and 13 V-IRQs per
frame (lines 20 .. 232) do one of the things that must render the
deferred lines first or must survive a longer merged range (the actions
of flushdefer.py, which this reuses):
  BG1 H scroll, nothing, $2102/$2103 priority rotation, $213E read ->
  CGRAM 1, VRAM word writes, OAM writes, general DMA to VRAM,
  $2138 OAM reads -> CGRAM, $2133 bit 3 (variant 2: pseudo-hires on
  alternate frames: every layer then does colour math),
  $2100 brightness, window positions ($2126-$2129, deferred by 0009 when
  unused), $2131 (variant 2: BG1 colour math on frames 2-3 mod 4).
No IRQ action between lines 31 and 51, so the $2132 deferrals on the
sprite lines alone carry the range-time-over flag that line 60 reads.
Variants (colour math on the backdrop, $2131 bit 5):
  0 add the fixed colour ($2130 = 0, $2131 = 0x20), no windows;
  1 subtract, halved ($2131 = 0xe0), sub-screen BG1 ($2130 bit 1, TS =
    BG1), colour window W1 clipping the main screen to black inside it, and
    on odd frames also no colour math inside it ($2130 = 0x82 / 0xa2, W1
    moving: the Clip[0].Count[5] and Clip[1].Count[5] paths);
  2 add, halved ($2131 = 0x60, 0x61 from line 100 of frames 2-3 mod 4
    to line 100 two frames later: BG1 colour math makes the $2132 write
    flush), empty sub-screen ($2130 bit 1: BG1 math adds the fixed
    colour), pseudo-hires toggled at line 110 (OBJ then adds it too);
  3 add with the backdrop colour 0 on odd frames (the sf_backdrop_copy
    branch) and subtract ($2131 = 0xa0) on even ones; colour window
    "outside" ($2130 = 0x20) on frames 2-3 mod 4;
  4 as 0 with BG1 colour math too ($2131 = 0x21: patch 0029 defers these
    writes as well), and with priority rotation a burst of 4 x LDA $2138 on
    line 45, inside the sprite lines: the first sprite moves without an OAM
    write, so the lines above must be drawn before the read (the $2138 bit
    of the mask in S9xGetPPU).
The video hash depends on every line's fixed colour (the backdrop is
visible on most of each line).  Use with frogbench hashes (base vs final,
test/gengate.sh).  No ROM goes into the repository.
Only for the core in this directory: it writes picture memory while the
picture is on, which a Super NES refuses (test/strict/strict.txt).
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

FRAME, IDX, HIRES = 0x10, 0x12, 0x14
SCHED = [(20, 'scroll'), (30, 'none'), (52, 'prio'), (60, 'rto'), (75, 'vram8'), (90, 'oam'),
         (100, 'c2131'), (110, 'hires'), (130, 'dma'), (150, 'oamread'),
         (170, 'bright'), (215, 'vram25'), (232, 'rto')]


def build(v):
    global SCHED
    if v == 4:
        SCHED = [(20, 'scroll'), (45, 'prioread'), (52, 'prio'), (60, 'rto'), (75, 'vram8'), (232, 'rto')]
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
    a.stz(0x210b)
    a.stz(0x2101)
    a.w(0x212c, 0x11)                           # TM = BG1 + OBJ
    a.stz(0x2123)
    a.stz(0x2124)
    a.stz(0x212e)
    a.stz(0x212f)
    if v in (0, 4):
        a.stz(0x2125)
        a.stz(0x212d)
        a.stz(0x2130)
        a.w(0x2131, 0x21 if v else 0x20)
    elif v == 1:
        a.w(0x2125, 0x20)                       # colour window: W1
        a.w(0x212d, 0x01)                       # TS = BG1
        a.w(0x2130, 0x82)
        a.w(0x2131, 0xe0)
        a.stz(0x2121)                           # backdrop white: (white - fixed) / 2 shows
        a.w(0x2122, 0xff)
        a.w(0x2122, 0x7f)
    elif v == 2:
        a.stz(0x2125)
        a.stz(0x212d)                           # sub-screen empty: BG1 math uses the fixed colour
        a.w(0x2130, 0x02)
        a.w(0x2131, 0x60)
    else:
        a.w(0x2125, 0x20)
        a.stz(0x212d)
        a.stz(0x2130)
        a.w(0x2131, 0xa0)
    a.w(0x2126, 0x40)
    a.w(0x2127, 0xc0)
    a.w(0x2128, 0x20)
    a.w(0x2129, 0x60)
    # HDMA channel 7: mode 0 to $2132, table in bank 0 (A1T set every NMI)
    a.stz(0x4370)
    a.w(0x4371, 0x32)
    a.abs16(0xa2, 'hdma0')
    a.e(0x8e, 0x72, 0x43)
    a.stz(0x4374)
    a.w(0x420c, 0x80)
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
    # window positions (0009 defers them while unused; v1/v3 use W1 for colour)
    a.e(0xa5, FRAME, 0x0a, 0x0a, 0x18, 0x65, IDX, 0x69, 0x11)   # (frame*4 + idx + $11)
    a.sta(0x2126)
    a.e(0x49, 0xff)
    a.sta(0x2127)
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
    # HDMA table: hdma0 on even frames, hdma1 on odd ones
    a.e(0xa5, FRAME, 0x29, 0x01)
    a.rel(0xd0, 'h_odd')
    a.abs16(0xa2, 'hdma0')
    a.rel(0x80, 'h_set')
    a.label('h_odd')
    a.abs16(0xa2, 'hdma1')
    a.label('h_set')
    a.e(0x8e, 0x72, 0x43)                       # STX $4372
    if v == 1:                                  # colour window inside / sub fill on alternate frames
        a.e(0xa5, FRAME, 0x29, 0x01, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x09, 0x82)   # $82 | (odd << 5)
        a.sta(0x2130)
    if v == 3:
        a.e(0xa5, FRAME, 0x29, 0x02, 0x0a, 0x0a, 0x0a, 0x0a)       # $20 on frames 2-3 mod 4
        a.sta(0x2130)
        a.e(0xa5, FRAME, 0x29, 0x01)            # backdrop 0 on odd frames, else frame-coloured
        a.rel(0xf0, 'bd_even')
        a.stz(0x2121)
        a.stz(0x2122)
        a.stz(0x2122)
        a.w(0x2131, 0x20)                       # add
        a.rel(0x80, 'bd_done')
        a.label('bd_even')
        a.stz(0x2121)
        a.e(0xa5, FRAME)
        a.sta(0x2122)
        a.w(0x2122, 0x11)
        a.w(0x2131, 0xa0)                       # subtract
        a.label('bd_done')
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
    a.label('a_rto')                            # CGRAM 1 = STAT77 | frame (BG colour, not backdrop)
    a.e(0xad, 0x3e, 0x21)                       # LDA $213E
    a.w(0x2121, 0x01)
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

    a.label('a_c2131')                          # v2: BG1 colour math on frames 2-3 mod 4 from line 100
    if v == 2:
        a.e(0xa5, FRAME, 0x4a, 0x29, 0x01, 0x09, 0x60)
        a.sta(0x2131)
    a.e(0x60)

    a.label('a_hires')                          # v2: pseudo-hires every other frame
    if v == 2:
        a.e(0xa5, HIRES, 0x49, 0x08, 0x85, HIRES)
        a.sta(0x2133)
    a.e(0x60)

    a.label('a_bright')                         # brightness 15 - (frame & 7)
    a.e(0xa5, FRAME, 0x29, 0x07, 0x49, 0x0f)
    a.sta(0x2100)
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

    a.label('a_oamread')                        # CGRAM 2 = OAM byte (frame & 7)
    a.stz(0x2102)
    a.stz(0x2103)
    a.e(0xa5, FRAME, 0x29, 0x07, 0xaa)          # TAX (X high byte stays 0)
    a.label('rdl')
    a.e(0xad, 0x38, 0x21)                       # LDA $2138
    a.e(0xca)                                   # DEX
    a.rel(0x10, 'rdl')                          # BPL
    a.w(0x2121, 0x02)
    a.sta(0x2122)
    a.w(0x2122, 0x15)
    a.e(0x60)

    a.label('a_prioread')                       # 4 x $2138: OAMAddr += 2 -> FirstSprite+1 with rotation
    for _ in range(4 if v == 4 else 0):
        a.e(0xad, 0x38, 0x21)
    if v == 4:
        a.e(0x60)

    a.label('a_prio')                           # OAM priority rotation: first sprite 2*frame & 127
    a.e(0xa5, FRAME, 0x0a)
    a.sta(0x2102)
    a.w(0x2103, 0x80)
    a.e(0x60)

    a.label('a_high')
    a.e(0x60)

    a.label('acts')
    for _, n in SCHED:
        a.ptr('a_' + n)
    a.data('lines', b''.join(struct.pack('<H', l) for l, _ in SCHED) + struct.pack('<H', 0x1ff))
    # HDMA: 2 entries of 112 lines (repeat mode); every value sets one
    # component (pairs of equal writes: the second changes nothing), so the
    # backdrop colour changes on every other line; hdma1 is shifted by 5.
    for k, sh in (('hdma0', 0), ('hdma1', 5)):
        vals = []
        for i in range(224):
            comp = (0x20, 0x40, 0x80)[((i + sh) // 2) % 3]
            vals.append(comp | (((i + sh) * 7 // 3) & 0x1f))
        a.data(k, bytes([0x80 | 112]) + bytes(vals[:112]) + bytes([0x80 | 112]) + bytes(vals[112:]) + bytes(2))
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
        tiles += (lo + hi) if t else bytes(32)  # tile 0 transparent: backdrop shows
    a.data('tiles', tiles)
    tm = bytearray()
    for y in range(32):
        for x in range(32):                     # sparse: tile 0 (clear) on 3 of 4 cells
            t = ((x * 5 + y * 3) & 63) if (x + y) % 4 == 0 else 0
            tm += struct.pack('<H', t | ((y & 7) << 10))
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
    rom[h:h + 21] = ('FROG2000 FIXEDCOL V%d ' % v).encode()[:21].ljust(21)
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
    if len(argv) != 1 or v not in (0, 1, 2, 3, 4):
        print(__doc__, file=sys.stderr)
        return 2
    a = build(v)
    open(argv[0], 'wb').write(image(a, v))
    print('%s: %d bytes of code and data' % (argv[0], len(a.b)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
