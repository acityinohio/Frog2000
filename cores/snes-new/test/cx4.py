#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""cx4.py FILE: a small program of our own for the Super NES with a Cx4, for test/cx4.sh.

In every picture the Cx4 clears its memory and draws 200 dots on turning curves there: the tables, products, far and near
calls, bytes from the cartridge.  Meanwhile the main processor waits for it in the two ways the games wait, with HDMA in
every line, and notes when the wait was over.  Then the drawing goes to the picture chip.
Written from the tables of the W65C816S data sheet and of Fullsnes.
"""
import random, struct, sys

rnd = random.Random(1995)

# ---------------------------------------------------------------- the programs of the Cx4

def assemble(*code):
    """numbers; "name:" is a place, and (number, "name") a jump there"""
    at, n = {}, 0
    for c in code:
        if isinstance(c, str): at[c[:-1]] = n
        else: n += 1
    assert n <= 256
    return b"".join(struct.pack("<H", c[0] | at[c[1]] if isinstance(c, tuple) else c) for c in code if not isinstance(c, str))

# The drawing: 88 x 64 dots, 11 x 8 tiles of 32 bytes at 000-AFF.  R0 is the number of the picture, R10 where the colours are
DRAW = assemble(
    0x640b, 0xdc08, 0xe062, 0xe01c, 0x6050, 0xe00c, 0xe061,             # R2, base = B00; ram, R1 = 0
    "clear:", 0x6061, 0xe800, 0x8401, 0xe061, 0x5062, 0x2601, (0x0800, "clear"),
    0x64c8, 0xe061, 0x6701,                                             # 200 dots; the sine is in page 1
    "dot:", 0x6450, 0xe063, 0x6061, 0x9c05, 0x6002, 0x8060, 0x8060, 0x2a00, 0x842c, 0xe00c, 0xec07,     # x: 44 + 40 * sine
    0x6438, 0xe063, 0x6061, 0x9c03, 0x6002, 0x8060, 0x2a00, 0x8420, 0xe069,                             # y: 32 + 28 * sine
    0x6c07, 0x600c, 0xb4ff, 0xe068, 0x606a, 0x8061, 0xe013, 0x612e, 0x4000, 0x1c00, 0x6003, 0xe06c,     # and the colour
    0x6069, 0xc403, 0x9c0b, 0x6002, 0xe064, 0x6068, 0xc403, 0x8064, 0xdc05, 0xe064, 0x6069, 0xb407, 0x8164, 0xe064,     # the byte
    0x6068, 0xb407, 0xe065, 0x6480, 0xc065, 0xe066,                     # and the bit in it
    0x606c, 0xb401, 0x2601, (0x2800, "plane"), 0x6064, 0x8401, 0xe064,
    0x606c, 0xb402, 0x2601, (0x2800, "plane"), 0x6064, 0x840f, 0xe064,
    0x606c, 0xb404, 0x2601, (0x2800, "plane"), 0x6064, 0x8401, 0xe064,
    0x606c, 0xb408, 0x2601, (0x2800, "plane"),
    0x6061, 0x9401, 0xe061, 0x2601, (0x0800, "dot"), 0xfc00,
    "plane:", 0x6064, 0x6800, 0x600c, 0xb866, 0xe00c, 0x6064, 0xe800, 0x3c00)
# A = R3 / 2 * sine of A, 512 for a full turn
SINE = assemble(
    0xe065, 0xb47f, 0xe066, 0x6065, 0xb480, (0x0c00, "first"), 0x6403, 0xdc08, 0x8480, (0x0800, "read"),
    "first:", 0x6402, 0xdc08,
    "read:", 0x8066, 0x7000, 0x6008, 0xc401, 0x9863, 0x6001, 0xe067, 0x6065, 0xdc0f, (0x1400, "minus"), 0x6067, 0x3c00,
    "minus:", 0x6050, 0x9067, 0x3c00)

# ---------------------------------------------------------------- the program of the Super NES

rom, code, free = bytearray(rnd.randbytes(0x80000)), bytearray(), 0x18000
def p(*b): code.extend(b)
def store(*pairs):                                  # LDA #, STA
    for a, v in zip(pairs[::2], pairs[1::2]): p(0xa9, v, 0x8d, a & 255, a >> 8)
def put(data):                                      # into the cartridge; gives the address
    global free
    at, free = free, free + len(data) + 15 & ~15
    rom[at:at + len(data)] = data
    return (at >> 15 << 16) | 0x8000 | at & 0x7fff
def dma(channel, how, port, a, n):
    r = 0x4300 | channel << 4
    store(r, how, r + 1, port, r + 2, a & 255, r + 3, a >> 8 & 255, r + 4, a >> 16, r + 5, n & 255, r + 6, n >> 8, 0x420b, 1 << channel)
def note(place):                                    # when: LDA 2137, 213C, 213C, 213D, and STA place,X
    p(0xad, 0x37, 0x21, 0xad, 0x3c, 0x21, 0x9d, place & 255, place >> 8, 0xad, 0x3c, 0x21, 0xad, 0x3d, 0x21, 0x9d, place & 255, (place >> 8) + 1, 0xad, 0x3d, 0x21)
def wait_long(): p(0xaf, 0x5e, 0x7f, 0x00, 0x29, 0x40, 0xd0, 0xf8)      # LDA 007F5E, AND #40, BNE
def wait_short(): p(0x2c, 0x5e, 0x7f, 0x70, 0xfb)                       # BIT 7F5E, BVS

rom[0x10000:0x10000 + len(DRAW)] = DRAW
rom[0x10200:0x10200 + len(SINE)] = SINE
colours = put(bytes(rnd.randrange(1, 256) for _ in range(256)))
p(0x78, 0x18, 0xfb, 0xc2, 0x10, 0xe2, 0x20, 0xa2, 0xff, 0x1f, 0x9a)     # SEI CLC XCE REP SEP LDX TXS: A 8 bits, X 16
store(0x2100, 0x80, 0x2105, 1, 0x2107, 0x70, 0x210b, 0, 0x212c, 1, 0x2115, 0x80, 0x2121, 0, 0x2116, 0, 0x2117, 0x70, 0x10, 0, 0x11, 0)
for r in range(0x210d, 0x2115): store(r, 0, r, 0)
for r in list(range(0x2123, 0x212c)) + [0x212d, 0x212e, 0x212f, 0x2130, 0x2133]: store(r, 0)
store(0x2131, 0x21)                                 # the colours of HDMA are added to the picture
dma(0, 0, 0x22, put(b"\0\0" + struct.pack("<255H", *(rnd.randrange(32768) for _ in range(255)))), 512)
dma(0, 1, 0x18, put(struct.pack("<1024H", *((i >> 5) % 8 * 11 + i % 11 for i in range(1024)))), 2048)
store(0x4370, 0, 0x4371, 0x32, 0x4374, 1)           # HDMA: a colour for each line
table = put(b"".join(bytes([0x80 | 112]) + bytes(0xe0 & 0x20 << i | y // 8 for y in range(112)) for i in range(2)) + b"\0")
store(0x4372, table & 255, 0x4373, table >> 8 & 255, 0x4374, table >> 16, 0x420c, 0x80)
store(0x7f49, 0, 0x7f4a, 0x80, 0x7f4b, 2, 0x7f50, 0x44, 0x7f51, 1, 0x7f52, 0)
for i in range(3): store(0x7f9e + i, colours >> 8 * i & 255)
again = len(code)
p(0xad, 0x12, 0x42, 0x30, 0xfb, 0xad, 0x12, 0x42, 0x10, 0xfb)           # until 4212.7 goes off and on
store(0x2116, 0, 0x2117, 0)
dma(0, 1, 0x18, 0x006000, 11 * 8 * 32)
store(0x2100, 15)
p(0xe6, 0x10, 0xa6, 0x10, 0x8e, 0x80, 0x7f)         # INC 10, LDX 10, STX 7F80: the number of the picture
store(0x7f4d, 0, 0x7f4e, 0, 0x7f4f, 0)
wait_long()
note(0x1000)
store(0x7f40, 0, 0x7f41, 0x80, 0x7f42, 3, 0x7f43, 0xff, 0x7f44, 0, 0x7f45, 0, 0x7f46, 0x6b, 0x7f47, 0)      # and a copy
wait_short()
note(0x1200)
p(0xaf, 0x00, 0x6b, 0x00, 0x9d, 0x00, 0x14, 0xaf, 0x95, 0x7f, 0x00, 0x9d, 0x00, 0x15)       # a byte of it, and one of R7
p(0x4c, again + 0x8000 & 255, again + 0x8000 >> 8)
assert len(code) < 0x7f00

rom[:len(code)] = code
rom[0x7fb0:0x8000] = bytes(15) + b"\x10" + b"CX4 TEST".ljust(21) + bytes([0x20, 0xf3, 9, 0, 0, 0, 0, 0xff, 0xff, 0, 0]) + bytes(32)
rom[0x7ffc:0x7ffe] = b"\x00\x80"
n = sum(rom) & 0xffff
rom[0x7fdc:0x7fe0] = struct.pack("<2H", n ^ 0xffff, n)
open(sys.argv[1], "wb").write(rom)
