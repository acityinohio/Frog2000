#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""vramdma.py OUT.sfc [--variant N]

Writes a 32 KiB LoROM that exercises patch 0013 (word DMA to VRAM) and the
general-DMA-to-VRAM paths around it.  Mode 1, BG1 (4bpp tiles at VRAM
$0000, map at $7C00) shows the uploaded data, so the tiles are drawn (and
their tile caches filled) between uploads.  At reset one count-0 DMA
(65,536 bytes) copies WRAM over all of VRAM.  Every frame the NMI runs
a table of DMAs (channel 0) and a V-IRQ at line 100 another one (mid-frame:
the rows below change after the rows above were drawn); each entry sets
VMAIN, the DMA mode, B address, source, count and VRAM address (source
and address moved by the frame counter for some), and after each DMA a
16-bit $2139/$213A read is folded into a checksum that becomes the
backdrop colour (the final VRAM address and prefetch of every DMA show).
Entries: increment 1 with VMAIN bit 7 (0013's path) at even and odd
addresses and sources, odd counts and a 1-byte count, increments 32 and
128 ($81, $82, $83), bit 7 clear ($00: address steps after the low byte),
address translation ($84, $88), VRAM address wrap at $7FFF and at $FFFF,
sources that wrap their bank ($00:FFC0 and $7E:FFC0 + $80).  Variant 1 also uses DMA
mode 5, a decrementing and a fixed source; variant 2 B address $19 (mode
1 to $2119/$211A) and mode 0 to $2118 and $2119; variant 3 is variant 0 in
mode 3 (BG1 with 8bpp tiles, whose tile cache patch 0020 clears as well).  Use with frogbench hashes
(base vs final, test/gengate.sh).  No ROM goes into the repository.
Only for the core in this directory: the DMAs run while the picture is on,
where a Super NES refuses every write to picture memory (test/strict/strict.txt).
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


FRAME, SUM = 0x10, 0x14
BLOB = 4096


def tables(v):
    # (vmain, dmap, bbad, src, count, vaddr, flags: 1 = src += (F & 63) * 8, 2 = vaddr += F & 31
    #  [, source bank (default 0)])
    a = [(0x80, 0x01, 0x18, 'blob', 0x0200, 0x0000, 3),
         (0x80, 0x01, 0x18, 'blob+1', 0x0041, 0x0400, 1),
         (0x81, 0x01, 0x18, 'map', 56, 0x7c00, 2),
         (0x82, 0x01, 0x18, 'blob', 64, 0x1000, 3),
         (0x83, 0x01, 0x18, 'blob+3', 64, 0x1800, 1),
         (0x00, 0x01, 0x18, 'blob+5', 64, 0x0800, 1),
         (0x84, 0x01, 0x18, 'blob+7', 64, 0x0c00, 1),
         (0x88, 0x01, 0x18, 'blob+9', 64, 0x0e00, 1),
         (0x80, 0x01, 0x18, 'blob+11', 64, 0x7ff0, 2),
         (0x80, 0x01, 0x18, 'blob+13', 64, 0xfff8, 0),
         (0x80, 0x01, 0x18, 0xffc0, 0x80, 0x1400, 0),
         (0x80, 0x01, 0x18, 0xffc0, 0x80, 0x1480, 0, 0x7e),
         (0x80, 0x01, 0x18, 'blob+15', 1, 0x0600, 1)]
    b = [(0x80, 0x01, 0x18, 'blob+17', 0x0100, 0x0100, 3),
         (0x81, 0x01, 0x18, 'map+64', 20, 0x7c10, 2)]
    if v == 1:
        a[1] = (0x80, 0x05, 0x18, 'blob+1', 0x0043, 0x0400, 1)
        a[3] = (0x82, 0x05, 0x18, 'blob', 64, 0x1000, 3)
        a[5] = (0x80, 0x11, 0x18, 'blob+0x300', 64, 0x0800, 1)     # decrementing source
        a[7] = (0x80, 0x09, 0x18, 'blob+9', 64, 0x0e00, 1)         # fixed source
        b[0] = (0x80, 0x05, 0x18, 'blob+17', 0x0101, 0x0100, 3)
    if v == 2:
        a[1] = (0x80, 0x01, 0x19, 'blob+1', 0x0041, 0x0400, 1)     # $2119/$211A
        a[3] = (0x80, 0x00, 0x18, 'blob', 64, 0x1000, 3)           # mode 0: $2118 only
        a[4] = (0x00, 0x00, 0x19, 'blob+3', 64, 0x1800, 1)         # mode 0: $2119 only
        a[6] = (0x80, 0x00, 0x19, 'blob+7', 64, 0x0c00, 1)
    return a, b


def build(v):
    ta, tb = tables(v)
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

    def dma(dst_reg, mode, vaddr, src, n, bank=0):
        if vaddr is not None:
            a.w(0x2115, 0x80)
            a.e(0xa2, vaddr & 0xff, vaddr >> 8, 0x8e, 0x16, 0x21)
        a.w(0x4300, mode)
        a.w(0x4301, dst_reg)
        if isinstance(src, int):
            a.e(0xa2, src & 0xff, src >> 8)
        else:
            a.abs16(0xa2, src)
        a.e(0x8e, 0x02, 0x43)
        a.w(0x4304, bank)
        a.e(0xa2, n & 0xff, n >> 8, 0x8e, 0x05, 0x43)
        a.w(0x420b, 0x01)

    dma(0x18, 0x01, 0x0000, 0x0000, 0, bank=0x7e)  # count 0: 64 KiB of WRAM over VRAM
    dma(0x18, 0x01, 0x7c00, 'map', 2048)        # BG1 map
    a.stz(0x2121)
    dma(0x22, 0x00, None, 'pal', 512)
    a.w(0x2105, 0x03 if v == 3 else 0x01)       # mode 1; variant 3: mode 3, 8bpp tiles
    a.w(0x2107, 0x7c)                           # BG1 map $7C00, 32x32
    a.stz(0x210b)                               # BG1 chr $0000
    a.w(0x212c, 0x01)                           # TM = BG1
    a.w(0x2100, 0x0f)
    a.e(0xa9, 100, 0x8d, 0x09, 0x42)            # V-IRQ line 100
    a.stz(0x420a)
    a.w(0x4200, 0xa0)                           # NMI + V-IRQ
    a.e(0x58)                                   # CLI
    a.label('idle')
    a.e(0xcb)                                   # WAI
    a.rel(0x80, 'idle')

    # run_table: X = table, A8 X16.  Entry: vmain dmap bbad src.w count.w vaddr.w flags bank
    a.label('run')
    a.e(0xbd, 0x00, 0x00)                       # LDA 0,X  (DB=0, X = absolute table address)
    a.e(0xc9, 0xff)                             # CMP #$FF
    a.rel(0xd0, 'go')
    a.e(0x60)
    a.label('go')
    a.e(0x8d, 0x15, 0x21)                       # STA $2115
    a.e(0xbd, 0x01, 0x00, 0x8d, 0x00, 0x43)     # LDA 1,X STA $4300
    a.e(0xbd, 0x02, 0x00, 0x8d, 0x01, 0x43)     # LDA 2,X STA $4301
    a.e(0xc2, 0x20)                             # REP #$20
    a.e(0xbd, 0x09, 0x00, 0x29, 0x01, 0x00)     # LDA 9,X AND #1
    a.rel(0xf0, 'nos')
    a.e(0xa5, FRAME, 0x29, 0x3f, 0x00, 0x0a, 0x0a, 0x0a)
    a.label('nos')
    a.e(0x18, 0x7d, 0x03, 0x00)                 # CLC ADC 3,X
    a.e(0x8d, 0x02, 0x43)                       # STA $4302
    a.e(0xbd, 0x09, 0x00, 0x29, 0x02, 0x00)     # LDA 9,X AND #2
    a.rel(0xf0, 'nov')
    a.e(0xa5, FRAME, 0x29, 0x1f, 0x00)
    a.label('nov')
    a.e(0x18, 0x7d, 0x07, 0x00)                 # CLC ADC 7,X
    a.e(0x8d, 0x16, 0x21)                       # STA $2116 (16-bit)
    a.e(0xbd, 0x05, 0x00, 0x8d, 0x05, 0x43)     # LDA 5,X STA $4305
    a.e(0xe2, 0x20)                             # SEP #$20
    a.e(0xbd, 0x0a, 0x00, 0x8d, 0x04, 0x43)     # LDA 10,X STA $4304
    a.w(0x420b, 0x01)
    a.e(0xc2, 0x20)
    a.e(0xa5, SUM, 0x0a, 0x6d, 0x39, 0x21, 0x85, SUM)   # LDA sum ASL ADC $2139 STA sum
    a.e(0x8a, 0x18, 0x69, 0x0b, 0x00, 0xaa)     # TXA CLC ADC #11 TAX
    a.e(0xe2, 0x20)
    a.abs16(0x4c, 'run')                        # JMP run

    a.label('nmi')
    a.e(0x48, 0xda, 0x5a)
    a.e(0xad, 0x10, 0x42)                       # LDA $4210
    a.e(0xe6, FRAME)
    a.abs16(0xa2, 'tbla')
    a.abs16(0x20, 'run')
    a.stz(0x2121)                               # backdrop = checksum
    a.e(0xa5, SUM, 0x8d, 0x22, 0x21, 0xa5, SUM + 1, 0x8d, 0x22, 0x21)
    a.e(0x7a, 0xfa, 0x68, 0x40)

    a.label('irq')
    a.e(0x48, 0xda, 0x5a)
    a.e(0xad, 0x11, 0x42)                       # LDA $4211
    a.abs16(0xa2, 'tblb')
    a.abs16(0x20, 'run')
    a.e(0x7a, 0xfa, 0x68, 0x40)

    def table(name, ents):
        a.label(name)
        for ent in ents:
            vm, dm, bb, src, n, va, fl = ent[:7]
            bank = ent[7] if len(ent) > 7 else 0
            a.e(vm, dm, bb)
            if isinstance(src, int):
                a.e(src & 0xff, src >> 8)
            else:
                base, _, off = src.partition('+')
                a.fix.append(('o', len(a.b), base, int(off, 0) if off else 0))
                a.e(0, 0)
            a.e(n & 0xff, n >> 8, va & 0xff, va >> 8, fl, bank)
        a.e(0xff)
    table('tbla', ta)
    table('tblb', tb)

    blob = bytearray()
    x = 0x1234567
    for i in range(BLOB):
        x = (x * 1103515245 + 12345) & 0x7fffffff
        blob.append((x >> 16) & 0xff)
    a.data('blob', blob)
    m = bytearray()
    for y in range(32):
        for x in range(32):
            m += struct.pack('<H', ((y * 32 + x) * 7 & 0x1ff) | ((x & 7) << 10) | ((y & 3) << 14))
    a.data('map', m + bytes(256))
    pal = bytearray()
    for i in range(256):
        pal += struct.pack('<H', (i * 0x1b39 + 0x0421) & 0x7fff)
    a.data('pal', pal)
    fix = []
    for f in a.fix:
        if f[0] == 'o':
            struct.pack_into('<H', a.b, f[1], a.labels[f[2]] + f[3])
        else:
            fix.append(f)
    a.fix = fix
    a.resolve()
    return a


def image(a, v):
    rom = bytearray(b'\xff' * 0x8000)
    assert len(a.b) <= 0x7fb0, len(a.b)
    rom[:len(a.b)] = a.b
    h = 0x7fc0
    rom[h:h + 21] = ('FROG2000 VRAMDMA V%d ' % v).encode()[:21].ljust(21)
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
    if len(argv) != 1 or v not in (0, 1, 2, 3):
        print(__doc__, file=sys.stderr)
        return 2
    a = build(v)
    open(argv[0], 'wb').write(image(a, v))
    print('%s: %d bytes of code and data' % (argv[0], len(a.b)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
