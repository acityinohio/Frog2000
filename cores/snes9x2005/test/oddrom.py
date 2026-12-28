#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""oddrom.py DIR: game files with a strange header or size, for test/oddrom.sh.  All made up here, no game in them.

Each program shows one colour, another one in every frame: a counter plus the sum of a few bytes that lie in different
banks.  NAME.sfc reads the bytes, so the sum is right only if the core found the right map.  NAME.want.sfc is a small
file with an ordinary header and the same program with the numbers written into it: picture and sound must be equal.
A NAME without a .want is a file that the core has to refuse.  Prints the names."""
import sys

FF = b'\xff' * 4


def program(reads, values):
    """65816 code; reads: long addresses, or None for the plain file that has the values in the code"""
    c = bytes((0x78, 0x18, 0xfb, 0xe2, 0x30,             # sei; clc; xce; sep #$30
               0xa9, 0x0f, 0x8d, 0x00, 0x21, 0x64, 0x10))  # lda #$0f; sta $2100; stz $10
    frame = len(c)
    c += bytes((0xad, 0x12, 0x42, 0x10, 0xfb,            # wait for vblank
                0x9c, 0x21, 0x21, 0xa5, 0x10, 0x18))     # stz $2121; lda $10; clc
    for i, v in enumerate(values):                       # adc bank:addr, or adc #value
        c += bytes((0x6f, *reads[i].to_bytes(3, 'little'))) if reads else bytes((0x69, v, 0xea, 0xea))
        c += b'\x18'
    c += bytes((0x8d, 0x22, 0x21, 0x29, 0x7f, 0x8d, 0x22, 0x21,   # sta $2122; and #$7f; sta $2122
                0xe6, 0x10, 0xad, 0x12, 0x42, 0x30, 0xfb))        # inc $10; wait for the end of vblank
    return c + bytes((0x80, (frame - len(c) - 2) & 255))          # bra frame


def header(rom, at, title, kind, chips=0, licence=0x33, region=1):
    """at: file offset of the title.  A title of 22 letters covers the map type, as in the free game Rockfall."""
    rom[at:at + 21] = title[:21].ljust(21).encode()
    rom[at + 21] = ord(title[21]) if len(title) > 21 else kind
    rom[at + 22:at + 28] = bytes((chips, 9, 0, region, licence, 0))
    rom[at + 28:at + 32] = b'\xff\xff\0\0' if licence else b'\0\0\0\0'
    for v in range(at + 32, at + 64, 2):
        rom[v:v + 2] = b'\x00\x80'


def swap(part):
    """the order of an "interleaved" copy: first the upper halves of all 64 KB banks, then the lower ones"""
    half = [part[i:i + 0x8000] for i in range(0, len(part), 0x8000)]
    return b''.join(half[1::2] + half[0::2])


seed = 0


def make(name, size, title, kind, places, code, head, chips=0, copier=0, order=None, licence=0x33, region=1):
    """places: (long address, file offset) of the bytes to add; code, head: file offsets"""
    global seed
    seed += 1
    values = [(seed * 37 + i * 11) % 32 for i in range(len(places))]
    rom = bytearray(size)
    for (_, at), v in zip(places, values):
        rom[at - 4:at + 5] = FF + bytes((v,)) + FF
    p = program([a for a, _ in places], values)
    rom[code:code + len(p)] = p
    header(rom, head, title, kind, chips, licence, region)
    if order:
        rom = order(rom)
    open('%s/%s.sfc' % (out, name), 'wb').write(bytes(copier) + rom)
    plain = bytearray(0x8000)
    p = program(None, values)
    plain[:len(p)] = p
    header(plain, 0x7fc0, 'PLAIN', 0x20, region=region)
    open('%s/%s.want.sfc' % (out, name), 'wb').write(plain)
    print(name)


out = sys.argv[1]
KB, MB = 1024, 1024 * 1024
lo = lambda *banks: [(b << 16 | 0x9000, b * 0x8000 + 0x1000) for b in banks]
hi = lambda *banks: [((0xc0 + b) << 16 | 0x9000, b * 0x10000 + 0x9000) for b in banks]

# a small file that says ExHiROM ($25, $35): the size and the header of Rockfall, then all other ways to get there
make('title', 384 * KB, 'ODD TITLE 22 LETTERS 5', None, lo(0, 1, 5, 11), 0, 0x7fc0, copier=512, licence=0, region=2)
make('lorom25', 1 * MB, 'ODD LOROM', 0x25, lo(0, 9, 31), 0, 0x7fc0)
make('lorom4m', 4 * MB, 'ODD LOROM', 0x35, lo(0, 9, 63), 0, 0x7fc0)
make('hirom35', 512 * KB, 'ODD HIROM', 0x35, hi(0, 3, 7), 0x8000, 0xffc0)
make('hirom4m', 4 * MB, 'ODD HIROM', 0x35, hi(0, 3, 63), 0x8000, 0xffc0)
# real ExHiROM, 64 KB more than 4 MB: must stay what it is, in both orders in which such files are found
big = 4 * MB
make('exhirom', big + 64 * KB, 'EXHIROM', 0x35, [(0xc09000, 0x9000), (0xff9000, 0x3f9000), (0x401000, big + 0x1000)],
     big + 0x8000, big + 0xffc0)
make('exhirom-swapped', big + 64 * KB, 'EXHIROM', 0x35,
     [(0xc09000, 0x19000), (0xff9000, 0x409000), (0x401000, 0x1000)], 0x8000, 0xffc0,
     order=lambda r: swap(r[:64 * KB]) + swap(r[64 * KB:]))
# more than 4 MB, LoROM, with a DSP: some banks are the chip's
make('jumbo-dsp', 5 * MB, 'JUMBO', 0x30, [(0x809000, 0x1000), (0x859000, 0x29000), (0x019000, big + 0x9000)],
     big, big + 0x7fc0, chips=5)
# too small to hold anything
for name, n in ('tiny', 4 * KB), ('tiny-copier', 4 * KB + 512), ('copier-only', 512), ('one-byte', 1):
    open('%s/%s.sfc' % (out, name), 'wb').write((b'\x80\xfe' * n)[:n])
    print(name)
