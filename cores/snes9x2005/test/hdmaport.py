#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""hdmaport.py OUT.sfc [--variant N]

32 KiB LoROM: HDMA streams bytes through $2140-$2143 to an SPC700 that waits
for them in a two-instruction loop, as games do that play long samples
(patch 0039).  The SPC700 sees the first line of a packet in port 0 and then
reads 36 lines of four bytes by counting its own cycles, 65 for a line, with
no handshake.  A line has 65.04 SPC700 cycles, the reads of a line take 30, so
a real machine gets every byte in every variant but 3 and 4.  Then it hands the bytes back
with a handshake, and the 65816 compares them.
  0  one channel, all four ports (mode 4), from a table in the ROM
  1  two channels, two ports each (mode 1)
  2  channel 5, indirect table, later in the picture
  3  as 0, but 60 cycles a line: the reads drift through the lines on purpose
  4  no HDMA: the 65816 ends the wait and counts on in port 1; the SPC700
     reads the count after a fixed time
  5  as 0, with 12 cycles between the wait and the first read
Screen: one colour.  Blue: less than four packets so far; green: every byte of
every packet was right; red and more: a byte was wrong, and the rest of the
colour is a checksum of all bytes so far (always in 3 and 4).
"""
import sys

LINES = 36
N = LINES * 4


def data():
    out, s = [], 0x1234
    for i in range(N):
        s = (s * 25173 + 13849) & 0xffff
        x = s >> 8
        if i % 4 == 0:          # port 0 is never the value that the SPC700 waits on, and differs from line to line
            x = (x & 0x7e) | (i >> 2 & 1)
        out.append(x)
    return bytes(out)


class Asm:
    def __init__(self, org):
        self.org, self.b, self.labels, self.fix = org, bytearray(), {}, []

    def __call__(self, *x):
        for v in x:
            if isinstance(v, str):      # a label: its address
                self.fix.append((len(self.b), v, 2))
                self.b += b'\0\0'
            else:
                self.b.append(v)

    def rel(self, op, n):
        self.b.append(op)
        self.fix.append((len(self.b), n, 1))
        self.b.append(0)

    def lab(self, n):
        self.labels[n] = self.org + len(self.b)

    def done(self):
        for pos, n, size in self.fix:
            a = self.labels[n]
            if size == 2:
                self.b[pos:pos + 2] = a.to_bytes(2, 'little')
            else:
                d = a - (self.org + pos + 1)
                assert -128 <= d < 128, n
                self.b[pos] = d & 0xff
        return bytes(self.b)


def spc(v):
    e = Asm(0x0200)
    e(0x20, 0xcd, 0xef, 0xbd)           # CLRP; MOV X,#$EF; MOV SP,X
    e.lab('main')
    e(0x8f, 0x55, 0xf4)                 # MOV $F4,#$55: ready
    e.lab('w1')
    e(0x78, 0xf7, 0xf4)                 # CMP $F4,#$F7
    e.rel(0xd0, 'w1')                   # BNE
    e(0xcd, 0x00)                       # MOV X,#0
    e.lab('w2')
    e(0x78, 0xf7, 0xf4)                 # CMP $F4,#$F7
    e.rel(0xf0, 'w2')                   # BEQ
    if v == 4:
        e(0x8d, 30)                     # MOV Y,#30
        e.lab('d')
        e.rel(0xfe, 'd')                # DBNZ Y,d
        e(0xe4, 0xf5)                   # MOV A,$F5
        e.lab('f')
        e(0xd5, 0x00, 0x03, 0x3d, 0xc8, N)      # MOV $0300+X,A; INC X; CMP X,#N
        e.rel(0xd0, 'f')
    else:
        if v == 5:
            e(*[0x00] * 6)              # 12 cycles
        e.lab('rl')
        for p in range(4):              # 36 cycles
            e(0xe4, 0xf4 + p, 0xd5, p, 0x03)    # MOV A,$F4+p; MOV $0300+p+X,A
        e(0x3d, 0x3d, 0x3d, 0x3d)       # 8
        if v == 3:
            e(*[0x00] * 5)              # 10
        else:
            e(*[0x00] * 6, 0xe4, 0x10)  # 12 + 3
        e(0xc8, N)                      # 2
        e.rel(0xd0, 'rl')               # 4
    e(0xcd, 0x00)
    e.lab('w3')
    e(0x78, 0xff, 0xf4)                 # CMP $F4,#$FF
    e.rel(0xd0, 'w3')
    e.lab('s')
    e(0xf5, 0x00, 0x03, 0xc4, 0xf5, 0xd8, 0xf4)  # MOV A,$0300+X; MOV $F5,A; MOV $F4,X
    e.lab('a')
    e(0x3e, 0xf4)                       # CMP X,$F4
    e.rel(0xd0, 'a')
    e(0x3d, 0xc8, N)
    e.rel(0xd0, 's')
    e(0x5f, 'main')                     # JMP main
    return e.done()


def build(v):
    prog = spc(v)
    assert len(prog) < 256
    e = Asm(0x8000)
    # A 8 bits, X and Y 16 bits from here on
    e(0x78, 0x18, 0xfb, 0xc2, 0x10, 0xe2, 0x20, 0xa2, 0xff, 0x1f, 0x9a)    # SEI; CLC; XCE; REP; SEP; LDX #$1FFF; TXS
    e(0x9c, 0x00, 0x42, 0x9c, 0x0c, 0x42)                                  # STZ $4200; STZ $420C
    e(0xa9, 0x80, 0x8d, 0x00, 0x21, 0x9c, 0x2c, 0x21, 0x9c, 0x2d, 0x21)    # blank, no layers
    e(0x9c, 0x31, 0x21, 0x9c, 0x33, 0x21)
    e(0x64, 0x10, 0x64, 0x12, 0x64, 0x14, 0x64, 0x15)                      # rounds, bad, checksum
    e(0xa9, 0x00, 0x85, 0x20, 0xa9, 0x7c, 0x85, 0x21)                      # $20: colour, blue
    # the SPC700's program, by its start-up program
    e(0xa2, 0xaa, 0xbb)
    e.lab('i0')
    e(0xec, 0x40, 0x21)                 # CPX $2140
    e.rel(0xd0, 'i0')
    e(0xa2, 0x00, 0x02, 0x8e, 0x42, 0x21, 0xa9, 0x01, 0x8d, 0x41, 0x21, 0xa9, 0xcc, 0x8d, 0x40, 0x21)
    e.lab('i1')
    e(0xcd, 0x40, 0x21)
    e.rel(0xd0, 'i1')
    e(0xa2, 0x00, 0x00)
    e.lab('i2')
    e(0xbd, 'prog', 0x8d, 0x41, 0x21, 0x8a, 0x8d, 0x40, 0x21)   # LDA prog,X; STA $2141; TXA; STA $2140
    e.lab('i3')
    e(0xcd, 0x40, 0x21)
    e.rel(0xd0, 'i3')
    e(0xe8, 0xe0, len(prog), 0x00)      # INX; CPX #len
    e.rel(0xd0, 'i2')
    e(0xa2, 0x00, 0x02, 0x8e, 0x42, 0x21, 0x9c, 0x41, 0x21, 0xa9, (len(prog) + 1) & 0xff or 2, 0x8d, 0x40, 0x21)
    e(0xa9, 0x0f, 0x8d, 0x00, 0x21)     # screen on
    e.lab('round')
    e(0xa9, 0x55)
    e.lab('r0')
    e(0xcd, 0x40, 0x21)                 # the SPC700 is ready
    e.rel(0xd0, 'r0')
    e(0x20, 'vbl')
    e(0x9c, 0x21, 0x21, 0xa5, 0x20, 0x8d, 0x22, 0x21, 0xa5, 0x21, 0x8d, 0x22, 0x21)     # colour 0
    if v == 4:
        e(0xa9, 0xf7, 0x8d, 0x40, 0x21)
        # (round * 37 + 1000) turns: the wait ends at another place of a line each time
        e(0xc2, 0x20, 0xa5, 0x10, 0x29, 0xff, 0x00, 0x85, 0x22, 0x0a, 0x0a, 0x0a, 0x65, 0x22, 0x0a, 0x0a, 0x65, 0x22)
        e(0x18, 0x69, 0xe8, 0x03, 0xaa, 0xe2, 0x20)
        e.lab('d')
        e(0xca)
        e.rel(0xd0, 'd')
        e(0xa9, 0x01, 0x8d, 0x40, 0x21)
        e.lab('c')
        e(0x1a, 0x8d, 0x41, 0x21)       # INC A; STA $2141
        e(0xc9, 0xc0)
        e.rel(0xd0, 'c')
    else:
        for r, x in {0: ((0x4300, 0x04), (0x4301, 0x40)), 1: ((0x4310, 0x01), (0x4311, 0x40), (0x4320, 0x01), (0x4321, 0x42)),
                     2: ((0x4350, 0x44), (0x4351, 0x40), (0x4357, 0x00))}[v if v in (1, 2) else 0]:
            e(0xa9, x, 0x8d, r & 0xff, r >> 8)
        for ch, t in {1: ((1, 't0'), (2, 't1')), 2: ((5, 't0'),)}.get(v, ((0, 't0'),)):
            e(0xa2, t, 0x8e, 0x02 | ch << 4, 0x43, 0x9c, 0x04 | ch << 4, 0x43)
        e(0xa9, {1: 0x06, 2: 0x20}.get(v, 0x01), 0x8d, 0x0c, 0x42)
        e(0x20, 'vbl', 0x9c, 0x0c, 0x42)
    e(0xa9, 0xff, 0x8d, 0x40, 0x21)
    e(0xa2, 0x00, 0x00)
    e.lab('g')
    e(0x8a)                             # TXA
    e.lab('g0')
    e(0xcd, 0x40, 0x21)
    e.rel(0xd0, 'g0')
    e(0xad, 0x41, 0x21, 0x85, 0x22, 0x64, 0x23)
    e(0xdd, 'data')                     # CMP data,X
    e.rel(0xf0, 'g1')
    e(0xa9, 0x01, 0x85, 0x12)
    e.lab('g1')
    e(0xc2, 0x20, 0xa5, 0x14, 0x0a, 0x0a, 0x18, 0x65, 0x14, 0x18, 0x65, 0x22, 0x85, 0x14, 0xe2, 0x20)  # checksum * 5 + byte
    e(0x8a, 0x8d, 0x40, 0x21, 0xe8, 0xe0, N, 0x00)
    e.rel(0xd0, 'g')
    e(0xe6, 0x10)
    e(0xa5, 0x12)
    e.rel(0xd0, 'red')
    e(0xa5, 0x10, 0xc9, 0x04)
    e.rel(0x90, 'next')
    e(0xa9, 0xe0, 0x85, 0x20, 0xa9, 0x03, 0x85, 0x21)
    e.rel(0x80, 'next')
    e.lab('red')
    e(0xa5, 0x14, 0x09, 0x1f, 0x85, 0x20, 0xa5, 0x15, 0x29, 0x7f, 0x85, 0x21)
    e.lab('next')
    e(0x4c, 'round')
    e.lab('vbl')                        # the start of the next vertical blank
    e(0x2c, 0x12, 0x42)
    e.rel(0x30, 'vbl')
    e.lab('vb1')
    e(0x2c, 0x12, 0x42)
    e.rel(0x10, 'vb1')
    e(0x60)
    e.lab('rti')
    e(0x40)
    e.lab('prog')
    e(*prog)
    e.lab('data')
    d = data()
    e(*d)
    e.lab('start')
    e(0xf7, 0x00, 0x00, 0x00)
    e.lab('t0')
    if v == 1:
        e(5, 0xf7, 0x00, 0x80 | LINES)
        for i in range(0, N, 4):
            e(d[i], d[i + 1])
        e(0)
        e.lab('t1')
        e(5, 0x00, 0x00, 0x80 | LINES)
        for i in range(0, N, 4):
            e(d[i + 2], d[i + 3])
    elif v == 2:
        e(100, 'start', 0x80 | LINES, 'data')
    else:
        e(5, 0xf7, 0x00, 0x00, 0x00, 0x80 | LINES, *d)
    e(0)
    b = e.done()
    rom = bytearray(b'\xea' * 0x8000)
    assert len(b) < 0x7fc0
    rom[0:len(b)] = b
    rom[0x7fc0:0x7fd5] = b'HDMA TO SOUND PORTS  '
    rom[0x7fd5:0x7fe0] = bytes((0x20, 0x00, 0x08, 0x00, 0x01, 0x33, 0x00, 0xff, 0xff, 0x00, 0x00))
    for off in range(0x7fe4, 0x7ffe, 2):
        rom[off:off + 2] = e.labels['rti'].to_bytes(2, 'little')
    rom[0x7ffc:0x7ffe] = (0x8000).to_bytes(2, 'little')
    c = sum(rom) & 0xffff
    rom[0x7fdc:0x7fe0] = (c ^ 0xffff).to_bytes(2, 'little') + c.to_bytes(2, 'little')
    return rom


def main(argv):
    v = 0
    if '--variant' in argv:
        i = argv.index('--variant')
        v = int(argv[i + 1])
        del argv[i:i + 2]
    if len(argv) != 1 or not 0 <= v <= 5:
        sys.stderr.write(__doc__)
        return 2
    open(argv[0], 'wb').write(build(v))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
