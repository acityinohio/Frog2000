#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""rare.py FILE [ROUNDS]: makes what test/rare.c needs, for test/rare.sh: packed pictures and dates.
rare.py --programs DIR: small programs for the Super NES that use the chips all the time, one for each chip.

The pictures are made up and packed by sdd1_pack.py and spc7110_pack.py.  Those two were written from the descriptions
alone by somebody who had not seen the C code, so a mistake in reading a description would have to be made twice.
The dates come from Python's calendar.
The programs show what they do and note it in memory, so that test/gate.sh can compare the core on the console's
processor with the simple one, and states and skipped pictures.  Written from the tables of the W65C816S data sheet.
"""
import datetime, os, random, struct, sys
import sdd1_pack, spc7110_pack

rnd = random.Random(1995)

# ---------------------------------------------------------------- the programs

class Program:
    """8 bits in A, 16 in X and Y; the direct page and the stack are in the first 8 KiB"""
    def __init__(self, title, hirom, kind, ram, size):
        self.rom, self.code, self.at_free = bytearray(rnd.randbytes(size)), bytearray(), 0x10000
        self.hirom, self.first = hirom, 0x8000 if hirom else 0
        h = self.first + 0x7fc0
        self.rom[h - 16:h + 64] = bytes(16) + title.ljust(21).encode() + bytes([0x20 | hirom, kind, 12, ram, 0, 0, 0]) + bytes(36)
        for vector in 0x2a, 0x2c, 0x3a, 0x3e: self.rom[h + vector:h + vector + 2] = b"\xf0\xff"
        self.rom[h + 0x3c:h + 0x3e] = b"\x00\x80"
        self.rom[h + 0x30] = 0x40                   # RTI
        self(0x78, 0x18, 0xfb, 0xc2, 0x10, 0xe2, 0x20, 0xa2, 0xff, 0x1f, 0x9a)  # SEI CLC XCE REP SEP LDX TXS
        self.set(0x2100, 0x80, 0x2105, 1, 0x2107, 0x70, 0x210b, 0, 0x212c, 0x11, 0x2101, 0, 0x2115, 0x80, 0x2121, 0, 0x2116, 0, 0x2117, 0x70)
        for r in range(0x210d, 0x2115): self.set(r, 0, r, 0)
        for r in range(0x2123, 0x212c): self.set(r, 0)
        for r in range(0x212e, 0x2134): self.set(r, 0)
        self.set(0x10, 0, 0x11, 0)                  # counts the pictures
        self.dma(0, 0, 0x22, self.put(self.palette()), 512)
        self.dma(0, 1, 0x18, self.put(struct.pack("<1024H", *(i & 255 | (i & 7) << 10 for i in range(1024)))), 2048)
    def __call__(self, *b): self.code += bytes(b)
    def palette(self): return b"\0\0" + struct.pack("<255H", *(rnd.randrange(32768) for _ in range(255)))
    def set(self, *pairs):                          # LDA #, STA
        for a, v in zip(pairs[::2], pairs[1::2]): self(0xa9, v, 0x8d, a & 255, a >> 8)
    def copy(self, a, to, x=False):                 # LDA long[,X], STA
        self(0xbf if x else 0xaf, a & 255, a >> 8 & 255, a >> 16, 0x8d, to & 255, to >> 8)
    def note(self, a, place): self(0xaf, a & 255, a >> 8 & 255, a >> 16, 0x9d, place & 255, place >> 8)     # STA place,X
    def put(self, data):                            # into the ROM; gives the address for the console
        at = self.at_free
        self.rom[at:at + len(data)] = data
        self.at_free += len(data) + 15 & ~15
        assert self.at_free >> 15 == at >> 15 or self.hirom or self.at_free & 32767 < 16
        return 0xc00000 | at if self.hirom else (at >> 15 << 16) | 0x8000 | at & 0x7fff
    def dma(self, channel, param, port, a, n, x=()):    # x: which bytes of the address come from tables, by the picture
        r = 0x4300 | channel << 4
        self.set(r, param, r + 1, port, r + 2, a & 255, r + 3, a >> 8 & 255, r + 4, a >> 16, r + 5, n & 255, r + 6, n >> 8)
        for i, table in enumerate(x): self.copy(table, r + 2 + i, True)
        self.set(0x420b, 1 << channel)
    def pictures(self):                             # from here on once for each picture; X is its number, 0 to 255
        self.loop = len(self.code)
        self(0xad, 0x12, 0x42, 0x30, 0xfb, 0xad, 0x12, 0x42, 0x10, 0xfb)            # wait until 4212.7 goes off and on
        self.set(0x2100, 0x80)
        self(0xe6, 0x10, 0xa6, 0x10)                # INC 10, LDX 10
    def done(self, name):
        self.set(0x2100, 15)
        self(0x4c, self.loop + 0x8000 & 255, self.loop + 0x8000 >> 8)               # JMP
        assert len(self.code) < 0x7f00
        self.rom[self.first:self.first + len(self.code)] = self.code
        self.rom[self.first + 0x7fdc:self.first + 0x7fe0] = b"\xff\xff\0\0"
        n = sum(self.rom) & 0xffff
        self.rom[self.first + 0x7fdc:self.first + 0x7fe0] = struct.pack("<2H", n ^ 0xffff, n)
        open(os.path.join(sys.argv[2], name + ".sfc"), "wb").write(self.rom)

def split(numbers, p):                              # a table for each byte of 256 numbers
    return [p.put(bytes(v >> s & 255 for v in numbers)) for s in (0, 8, 16)]

def sdd1():
    p = Program("RARE S-DD1", 0, 0x45, 3, 0x200000)
    tables, start = [], []
    first = p.at_free = 0x40000
    for i in range(24):                             # they lie in bank C4 and behind it
        depth = (4, 4, 4, 2, 8)[i % 5]
        data = sdd1_pack.tile_bytes(4096, depth, rnd)
        start.append(0xc00000 | p.at_free)
        packed = sdd1_pack.pack(data, {2: 0, 8: 1, 4: 2}[depth] if i % 6 else 3, i // 4 % 4)
        p.rom[p.at_free:p.at_free + len(packed)] = packed
        p.at_free += len(packed)
    p.at_free = 0x18000
    tables = split([start[rnd.randrange(24)] for _ in range(256)], p)
    windows = p.put(bytes(rnd.randrange(2) for _ in range(256)))
    p.set(0x4800, 0x24)
    p.pictures()
    for i in range(3):
        p.copy(windows, 0x4805 + i, True)
        p.note(0xd12345 + i * 0x100000, 0x1000 + 0x100 * i)
    p.set(0x2116, 0, 0x2117, 0, 0x4801, 0x24)
    p.dma(2, 1, 0x18, 0, 3000, tables)
    p.dma(5, 1, 0x18, 0, 1031, tables)
    p.note(0x004801, 0x1400)
    p.note(0x002144, 0x1500)
    p.done("sdd1")

def spc7110():
    p = Program("RARE SPC7110", 1, 0xf9, 3, 0x300000)
    p.at_free, entries = 0x100400, b""
    for i in range(64):
        mode = i % 3
        data = sdd1_pack.tile_bytes(2048, (2, 2, 4)[mode], rnd)
        entries += bytes([mode]) + (p.at_free - 0x100000).to_bytes(3, "big")
        packed = spc7110_pack.pack(data, mode)
        p.rom[p.at_free:p.at_free + len(packed)] = packed
        p.at_free += len(packed)
    p.rom[0x100000:0x100100] = entries
    p.at_free = 0x20000
    entry = p.put(bytes(rnd.randrange(64) for _ in range(256)))
    noise = p.put(rnd.randbytes(1024))
    windows = p.put(bytes(rnd.randrange(2) for _ in range(256)))
    p.set(0x4830, 0x80, 0x4801, 0, 0x4802, 0, 0x4803, 0, 0x480b, 0)
    p.set(0x4840, 1, 0x4841, 3, 0x4841, 13, 0x4841, 2, 0x4841, 0, 0x4841, 4, 0x4840, 0)
    p.pictures()
    p.copy(entry, 0x4804, True)
    p.set(0x4805, 32, 0x4806, 0)
    p(0xad, 0x0c, 0x48, 0x10, 0xfb)                 # wait for 480C.7
    p.set(0x2116, 0, 0x2117, 0)
    p.dma(3, 9, 0x18, 0x004800, 2016)
    p.note(0x500000, 0x1000)                        # and one more
    for i in range(6): p.copy(noise + 256 * (i & 1) + i, 0x4811 + i, True)
    for i in range(3): p.copy(windows, 0x4831 + i, True); p.note(0xd23456 + i * 0x100000, 0x1100 + 0x100 * i)
    p.note(0x229876, 0x1f00 - 0x100)
    p.set(0x4818, 0x1b)
    p.copy(noise + 512, 0x4814, True)
    p.copy(noise + 600, 0x4815, True)
    for i in range(4): p.note(0x004810, 0x1400 + 0x100 * i)
    p.copy(windows, 0x482e, True)
    for r in 0x20, 0x21, 0x24, 0x25: p.copy(noise + 7 * r, 0x4800 + r, True)
    p.note(0x00482a, 0x1800)
    for r in 0x20, 0x21, 0x22, 0x23, 0x26, 0x27: p.copy(noise + 9 * r, 0x4800 + r, True)
    p.note(0x004829, 0x1900)
    p.note(0x00482c, 0x1a00)
    p.set(0x4840, 1, 0x4841, 3, 0x4841, 0)          # the seconds become the first bytes of the battery memory, and a colour
    p(0xad, 0x41, 0x48, 0x8d, 0x00, 0x60, 0xad, 0x41, 0x48, 0x8d, 0x01, 0x60)
    p.set(0x4840, 0, 0x2121, 0)
    p.copy(0x006000, 0x2122)
    p.set(0x2122, 0)
    p.done("spc7110")

def obc1():
    p = Program("RARE OBC1", 0, 0x25, 3, 0x100000)
    p.dma(0, 1, 0x18, p.put(sdd1_pack.tile_bytes(8192, 4, rnd)), 8192)
    noise = p.put(rnd.randbytes(2048))
    p.pictures()
    p(0x8a, 0x8d, 0xf5, 0x7f)                       # TXA, STA 7FF5: another table for every other picture
    for i in range(24):
        p.copy(noise + 40 * i, 0x7ff6, True)
        for r in range(5): p.copy(noise + 40 * i + 256 * (r + 1), 0x7ff0 + r, True)
    p.note(0x007ff4, 0x1000)
    p.set(0x2102, 0, 0x2103, 0)
    p(0x8a, 0x29, 1, 0x49, 1, 0x0a, 0x0a, 0x09, 0x78, 0x85, 0x12, 0x64, 0x11)       # 12 = 7C for even pictures, 78 for others
    p.set(0x4310, 0, 0x4311, 4, 0x4312, 0, 0x4314, 0, 0x4315, 0x20, 0x4316, 2)
    p(0xa5, 0x12, 0x8d, 0x13, 0x43)
    p.set(0x420b, 2)
    p.done("obc1")

def srtc():
    p = Program("RARE S-RTC", 1, 0x55, 5, 0x100000)
    p.dma(0, 1, 0x18, p.put(sdd1_pack.tile_bytes(8192, 4, rnd)), 8192)
    for v in 14, 4, 13, 14, 0, 8, 5, 9, 5, 3, 2, 8, 2, 2, 6, 9, 9, 13: p.set(0x2801, v)
    p.pictures()
    for i in range(14): p.note(0x002800, 0x1000 + 0x100 * i)
    p.set(0x2121, 0)
    for r in 0x2800, 0x2800, 0x2800: p.copy(r, 0x2122)
    p.set(0x2122, 0, 0x2801, 13)                    # it was in the middle of the next time
    p.done("srtc")

if sys.argv[1] == "--programs":
    sdd1(); spc7110(); obc1(); srtc()
    sys.exit()

# ---------------------------------------------------------------- what test/rare.c reads

rounds = int(sys.argv[2]) if len(sys.argv) > 2 else 3
out = open(sys.argv[1], "wb")

def record(kind, number, a, b):
    out.write(struct.pack("<4I", ord(kind), number, len(a), len(b)) + a + b)

def pictures(n):
    """n bytes of different kinds"""
    yield rnd.randbytes(n)
    yield bytes(n)
    yield sdd1_pack.slow_bytes(n, rnd)
    for depth in 2, 4, 8:
        yield sdd1_pack.tile_bytes(n, depth, rnd)
    yield sdd1_pack.rare_bytes(n, 5, rnd)

for i in range(rounds):
    for n in 1, 2, 31, 33, rnd.randrange(3, 700), 64 * rnd.randrange(1, 40):
        for data in pictures(n):
            header = rnd.randrange(16)
            record("S", header, data, sdd1_pack.pack(data, header >> 2, header & 3))
            mode = rnd.randrange(3)
            record("P", mode, data, spc7110_pack.pack(data, mode))
for header in range(16):                # noise as a stream: that needs all codes, states and lengths
    n = 6000
    data = sdd1_pack.unpack(bytes([header << 4 | rnd.randrange(16)]) + sdd1_pack.rare_bytes(8 * n + 9, 1 + header % 3, rnd), n)
    record("S", header, data, sdd1_pack.pack(data, header >> 2, header & 3))
for mode in range(3):
    for n in 32 * 150, 32 * 40 + 7:
        data = spc7110_pack.unpack(rnd.randbytes(2 * n), mode, n)
        record("P", mode, data, spc7110_pack.pack(data, mode))
        data = sdd1_pack.tile_bytes(n, 2 << mode & 7 or 4, rnd)
        record("P", mode, data, spc7110_pack.pack(data, mode))
record("S", 0, b"", b"")                # marks the end of the pictures

def digits(t): return t.strftime("%Y%m%d%H%M%S").rjust(14, "0").encode()
def date(t, seconds):
    after = t + datetime.timedelta(seconds=seconds)
    record("D", seconds, digits(t) + str(t.isoweekday() % 7).encode(), digits(after) + str(after.isoweekday() % 7).encode())
D = datetime.datetime
for t, n in ((D(1996, 2, 28, 23, 59, 59), 1), (D(1996, 2, 29, 23, 59, 59), 1), (D(1997, 2, 28, 23, 59, 30), 45),
             (D(1999, 12, 31, 23, 59, 59), 1), (D(2000, 2, 28, 23, 59, 59), 2), (D(1900, 2, 28, 23, 59, 59), 1),
             (D(2100, 2, 28, 23, 59, 59), 1), (D(2400, 2, 28, 23, 59, 59), 1), (D(1995, 9, 9, 9, 9, 9), 60 * 60 * 24 * 40)):
    date(t, n)
for month in range(1, 13):
    first = D(1995, month, 1)
    date(first + datetime.timedelta(days=31) - datetime.timedelta(days=(first + datetime.timedelta(days=31)).day, seconds=1), 1)
for i in range(60 * rounds):
    date(D(rnd.randrange(1000, 2599), rnd.randrange(1, 13), rnd.randrange(1, 29), rnd.randrange(24), rnd.randrange(60), rnd.randrange(60)),
         rnd.choice([rnd.randrange(1, 100), rnd.randrange(1, 90000), rnd.randrange(80000, 90000)]))
