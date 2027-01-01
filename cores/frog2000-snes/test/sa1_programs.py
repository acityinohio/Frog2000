#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""sa1_programs.py SEED FILE: writes a small random cartridge with an SA-1, for test/sa1.sh.

Two programs, one for each 65816, do random things for ever.  They wait for each other in many ways, send messages and
interrupts, share the internal memory and the BW-RAM, and use what the chip can do: arithmetic, the reader of bits, the
timer, DMA, both conversions, protections, moving banks.  After each piece both note what their registers were and what
time it was, so one unit too many or too few is seen.  Every wait ends: the chip only waits for the console's NMI or its
own timer, the console for the chip.

Written from the instruction tables of the W65C816S data sheet and from the register lists of Fullsnes ("SNES Cart SA-1")
and SnesLab ("SA-1").  No source of an emulator was read for it.
"""
import random, sys

rnd = random.Random(int(sys.argv[1]))
last = random.Random("last " + sys.argv[1])
more = random.Random("more " + sys.argv[1]) # apart from it: what came later leaves the rest of a program as it was
joy = random.Random("joy " + sys.argv[1])
torn = random.Random("torn " + sys.argv[1])
tears = torn.random() < .2              # the chip hardly does anything but change four bytes, which HDMA or DMA takes as colours
pick, some = rnd.choice, rnd.randint

class Code:
    """bytes of a program at an address in its bank, and labels"""
    def __init__(self, base): self.b, self.base, self.labels, self.fix, self.m, self.x, self.n = bytearray(), base, {}, [], 1, 1, 0
    def __call__(self, *bs): self.b += bytes(b & 255 for b in bs)
    def new(self):
        self.n += 1
        return self.n
    def label(self, l): self.labels[l] = self.base + len(self.b)
    def rel(self, op, l): self(op, 0); self.fix.append((len(self.b) - 1, l, 1))
    def abs(self, op, l): self(op, 0, 0); self.fix.append((len(self.b) - 2, l, 2))
    def a16(self, op, a): self(op, a, a >> 8)
    def a24(self, op, a): self(op, a, a >> 8, a >> 16)
    def ia(self, op, v): self(op, v) if self.m else self(op, v, v >> 8)
    def ix(self, op, v): self(op, v) if self.x else self(op, v, v >> 8)
    def width(self, m, x):              # 1: 8 bits
        if not (m and x): self(0xc2, (1 - m) << 5 | (1 - x) << 4)
        if m or x: self(0xe2, m << 5 | x << 4)
        self.m, self.x = m, x
    def put(self, a, v): self.width(1, self.x); self(0xa9, v); self.a24(0x8f, a)      # a byte anywhere
    def done(self):
        for at, l, size in self.fix:
            d = self.labels[l] - (self.base + at + 1 if size == 1 else 0)
            assert size == 2 or -128 <= d < 128, l
            self.b[at] = d & 255
            if size == 2: self.b[at + 1] = d >> 8
        assert len(self.b) < 0x7800
        return self.b

# bytes of the internal memory that both know
TILE = pick((0x618, 0x628, 0x648))      # where the second tile of conversion 1 goes; the console's NMI changes it, too
FRAMES, INTERRUPTS, PROGRESS, ASKED, ANSWER, TURNED, POINTER, NMIS, HASH = 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x18, 0x1a
WAY = {'dp': 4, 'dpx': 0x14, 'abs': 0xc, 'absx': 0x1c, 'long': 0xe, 'longx': 0x1e, 'iy': 0x10, 'i': 0x11, 'l': 6, 'ly': 0x16, 'absy': 0x18}
BRANCHES = (0x10, 0x30, 0x50, 0x70, 0x90, 0xb0, 0xd0, 0xf0)

def quick(c):                           # an instruction without memory
    k = some(0, 8)
    if k == 0: c(0xeb)
    elif k == 1: c.width(some(0, 1), some(0, 1))
    elif k == 2: c(pick((0x18, 0x38, 0xb8, 0x1a, 0x3a, 0x0a, 0x4a, 0x2a, 0x6a)))
    elif k == 3: c.ia(pick((0x09, 0x29, 0x49, 0x69, 0x89, 0xc9, 0xe9, 0xa9)), some(0, 65535))
    elif k == 4: c.ix(pick((0xe0, 0xc0, 0xa0, 0xa2)), some(0, 65535))
    elif k == 5: c(pick((0xaa, 0xa8, 0x8a, 0x98, 0xe8, 0xc8, 0xca, 0x88, 0x9b, 0xbb)))
    elif k == 6:
        a, b = pick(((0x48, 0x68), (0xda, 0xfa), (0x5a, 0x7a), (0x08, 0x28), (0x8b, 0xab), (0x0b, 0x2b))); c(a, 0xea, b)
    elif k == 7: l = 'q%d' % c.new(); c.rel(pick(BRANCHES + (0x80,)), l); c(0xea); c.label(l)
    else: c(0xea)

# ---------------------------------------------------------------- the chip's program, in bank 01 (or C0)
page = pick((0, 0, 0, 0, 0x10, 0x203, 0x3000))
stack = pick((0x7f7, 0x7f7, 0x7f7, 0x7ef, 0x37ff))        # not 7ff: 3,S would be in 0800, where the fast core has memory
timer = pick((0, 0, 0, 1, 2, 3))
high = rnd.random() < .5                # its program runs in bank C0
c = Code(0x8000)
subs = []
ram = pick((3, 5, 7, 7, 7, 0))         # BW-RAM: 8, 32, 128 KiB, or none
if tears: ram = ram or 7
twin = rnd.random() < .3                # its program is in both megabytes, with other numbers, and the console moves them
other = []                              # where those numbers are

def dp(a):                              # a byte of the internal memory in the direct page, or None
    d = a - (page & 0x7ff)
    return d if 0 <= d < 200 else None
def own(c, op, a):                      # op: with 16 bits of address
    if dp(a) is not None and rnd.random() < .7: c(op - 8, dp(a))
    elif op & 0x1f == 0x0d and rnd.random() < .3: c.a24(op + 2, a | pick((0, 0x3000, 0x800000)))
    else: c.a16(op, a | pick((0, 0x3000)))
SCRATCH = (0x60, 0x80, 0x20c, 0x300, 0x3310, 0x34fe, 0x6000, 0x6123, 0x7fff)
def own_memory(c):
    k, op = some(0, 9), pick((0x01, 0x21, 0x41, 0x61, 0x81, 0x81, 0xa1, 0xc1, 0xe1))
    a = pick(SCRATCH) + some(0, 60) * (rnd.random() < .7)
    if a > 0x7ffe: a = 0x7fff if rnd.random() < .5 else 0x7ff0
    if k == 0: c.a16(op + 0xc, a)
    elif k == 1: c.ix(0xa2, some(0, 120)); c.a16(op + 0x1c, a)
    elif k == 2: c.ix(0xa0, some(0, 120)); c.a16(op + 0x18, a)
    elif k == 3:
        long = pick((0x400000, 0x401fff, 0x410000, 0x600010, 0x6207ff, 0x400123)) + some(0, 200)
        if op != 0x81 and rnd.random() < .4: long = pick((0xc10000, 0x028000, 0xe01234, 0x808000, 0x9f9000, 0xf2fffe, 0xa08000, 0xb3a000, 0x2300, 0x2306))
        c.ix(0xa2, some(0, 120)) if k & 1 else None; c.a24(op + pick((0xe, 0x1e)), long)
    elif k == 4: c.a16(pick((0x0e, 0x2e, 0x4e, 0x6e, 0xce, 0xee, 0x0c, 0x1c, 0x9c)), a)
    elif k == 5:                        # through a pointer
        d = dp(0x40)
        if d is not None: c.ix(0xa0, some(0, 120)); c(op + pick((0x10, 0x11, 0x06, 0x16)), d + pick((0, 3, 6)))
    elif k == 6:
        d = dp(0x60)
        if d is not None: c.ix(0xa2, some(0, 20)); c(pick((0x06, 0x26, 0x46, 0x66, 0xc6, 0xe6, 0x04, 0x14, 0x64, 0x74, 0x16, 0x76, 0xd6, 0xf6, 0xb4, 0x34, 0x94, 0x84, 0x86, 0xa6, 0xa4, 0x24, 0xe4, 0xc4)), d)
    elif k == 7: c.a16(pick((0xae, 0xac, 0x8e, 0x8c, 0xec, 0xcc, 0x2c)), a)
    elif k == 8:                        # on the stack
        c(pick((0xf4, 0x62)), some(0, 255), some(0, 255)); c(op + 2, some(1, 1 + c.m)); c(*[0x68] * (1 + c.m))
    else: c.ix(0xa2, some(0, 120)); c.a24(op + 0x1e, pick((0xc00000, 0x018000, 0x400100, 0x0300, 0xe10000 if op != 0x81 else 0x6100)))
def own_note(c):
    c(0x08); m, x = c.m, c.x
    c.width(0, 0); c(0xda, 0x48)
    c.a24(0xaf, POINTER); c(0xaa); c(0x68, 0x48); c.a24(0x9f, 0x402000)
    c.a24(0xaf, 0x2302); c.a24(0x9f, 0x402002); c(0x4d, HASH, 0x30, 0x0a, 0x69, 1, 0); c.a24(0x8f, HASH)
    c.a24(0xaf, 0x2304); c.a24(0x9f, 0x402004); c.a24(0x4f, HASH); c.a24(0x8f, HASH)
    c(0x98); c.a24(0x9f, 0x402006); c.a24(0x4f, HASH); c.a24(0x8f, HASH)
    c(0x8a, 0x18, 0x69, 8, 0, 0x29, 0xff, 0x3f); c.a24(0x8f, POINTER)
    c(0x68, 0xfa); c.width(1, 0); c(0x48); c.a24(0xaf, PROGRESS); c(0x1a); c.a24(0x8f, PROGRESS); c(0x68)
    c(0x28); c.m, c.x = m, x
def own_wait(c):
    l, k = 'w%d' % c.new(), some(0, 7)
    a = INTERRUPTS if timer and rnd.random() < .5 else pick((FRAMES, FRAMES, TILE))
    if a == TILE: k = pick((0, 1, 2, 6))
    if a == INTERRUPTS: c.put(0x2213, 0); c.put(0x2210, timer); c.put(0x220a, 0xf0)
    elif rnd.random() < .15: c(0x78)                    # without interrupts
    if k <= 1: c.width(some(0, 1), c.x); own(c, 0xad, a); c.label(l); own(c, 0xcd, a); c.rel(0xf0, l)
    elif k == 2: op, other = pick(((0xae, 0xec), (0xac, 0xcc))); own(c, op, a); c.label(l); own(c, other, a); c.rel(0xf0, l)
    elif k == 3: c.width(1, c.x); c.label(l); own(c, 0x2c, TURNED); c.rel(pick((0x10, 0x30, 0x50, 0x70)), l)
    elif k == 4: c.width(1, c.x); c.label(l); own(c, 0xad, TURNED); c.rel(pick((0x10, 0x30)), l)
    elif k == 5: c.width(some(0, 1), c.x); c.label(l); own(c, 0xad, TURNED); c.rel(0xf0, l)
    elif k == 6: c.width(1, c.x); own(c, 0xad, a); c.label(l); c(*[0xea] * some(1, 6)); own(c, 0xcd, a); c.rel(0xf0, l)
    else: c(0xcb) if timer or rnd.random() < .5 else None
    if a == TILE and some(0, 1): c.put(0x2209, 0x80 | some(0, 15) | way)
    c(0x58)
def own_loop(c):
    l = 'l%d' % c.new(); c.width(c.m, 1); m = c.m
    c(0xa0, some(5, 150)); c.label(l); c(0x5a)
    for _ in range(some(1, 6)): quick(c) if rnd.random() < .6 else own_memory(c)
    c.width(m, 1); c(0x7a, 0x88); c(0xf0, 3); c.abs(0x4c, l)
def own_math(c):
    how = pick((0, 0, 1, 1, 2, 2))
    c.put(0x2250, how); c.width(0, c.x)
    for _ in range(some(1, 3)):
        for r in (0x2251, 0x2253): c(0xa9, some(0, 255), pick((0, 0x7f, 0x80, 0xff, some(0, 255)))); c.a24(0x8f, r)
        if rnd.random() < .5: c(*[0xea] * some(0, 3))
        for r in (0x2306, 0x2308, 0x230a): c.a24(0xaf, r); c.a16(0x8d, pick((0x310, 0x3312)))
def own_bits(c):
    at = pick((0xc10000, 0x018000, 0xe20003)) + some(0, 255)
    for i in range(3): c.put(0x2259 + i, at >> 8 * i)
    how = pick((0, 0x80)); c.put(0x2258, how | some(0, 15))
    for _ in range(some(1, 5)):
        c.a24(0xaf, 0x230c); c.a16(0x8d, 0x320); c.a24(0xaf, 0x230d); c.a16(0x8d, 0x3321)
        if not how: c.put(0x2258, some(0, 15))
def own_dma(c):
    how = pick((0, 0, 4, 1, 6, 2)); n = pick((1, 7, 64, 200))
    src, dst = pick((0xc12000, 0x038000, 0xe00000)) if not how & 3 else pick((0x0, 0x1800)) + some(0, 255) if how & 1 else 0x300, 0x600 if not how & 4 else some(0, 0x1f00)
    c.put(0x2230, 0x80 | how); c.put(0x2238, n); c.put(0x2239, 0)
    for i in range(3): c.put(0x2232 + i, src >> 8 * i)
    c.put(0x2235, dst); c.put(0x2236, dst >> 8); c.put(0x2237, dst >> 16)
def own_tiles(c):                       # conversion 2, or the way for the console's conversion 1
    if rnd.random() < .4: c.put(0x2230, 0xb0); return
    bits = pick((0, 1, 2)); c.put(0x2230, 0xa0); c.put(0x2231, bits); c.put(0x2235, 0x40 * some(0, 1)); c.put(0x2236, 6)
    for _ in range(some(1, 9)):
        for i in range(8): c.put(0x2240 + i, some(0, 255))
def own_switch(c):
    k = some(0, 8)
    if k == 0: c.put(0x2225, pick((0, 0, 1, 3, 0x80, 0x81)))
    elif k == 1: c.put(0x223f, pick((0, 0x80)))
    elif k == 2: c.put(0x2227, pick((0x80, 0, 0)))
    elif k == 3:                        # 0300-03FF, or 0600-06FF
        if some(0, 3) == 0: c.put(0x222a, 0x7f); c(0x48); c.put(0x222a, 0xff); c(0x68); return     # the stack
        c.put(0x222a, pick((0xf7, 0xf7, 0xbf, 0xfe)))
        for _ in range(some(1, 5)): pick((own_memory, own_memory, own_move, own_loop))(c)
        c.put(0x222a, 0xff)
    elif k == 4: c.put(0x2212, some(0, 255)); c.put(0x2213, some(0, 1))
    elif k == 5: c.put(0x2214, some(0, 255)); c.put(0x2215, 0)
    elif k == 6: c.put(0x2210, timer | pick((0, 0x80)))
    elif k == 7: c.put(0x2211, 0)
    else: c.put(0x220a, pick((0xf0, 0xf0, 0xd0, 0xb0)) if timer != 0 else 0x90 | pick((0x20, 0)))
def own_message(c):
    c.put(0x2209, pick((0x80, 0x80, 0)) | some(0, 15) | way)
    if rnd.random() < .6: own_wait(c)
def own_code(c):                        # it runs in the internal memory
    l = pick((0x500, 0x520)); bs = [pick((0xe8, 0xca, 0xc8, 0xea, 0x1a, 0xeb)) for _ in range(some(1, 6))] + [0x6b]
    for i, b in enumerate(bs): c.put(l + i, b)
    c.a24(0x22, l | pick((0, 0x3000)))
def own_move(c):                        # also over the end of 8 KiB, down as well as up; then the bank is another one
    c.width(0, 0); c(0x8b, 0xa9, pick((some(0, 60), some(0, 250))), 0)
    src, x = pick(((0, 0x300), (0, 0x7f80), (0x80, 0x8000), (0x40, 0x1f80), (0xc1, 0x3f80)))
    dst, y = pick(((0, 0x300), (0, 0x3300), (0, 0x7f80), (0x40, 0x1f80), (0x40, 0x7f80), (0x41, 0x5f80)))
    x += some(0, 255); y += some(0, 255)
    c(0xa2, x, x >> 8); c(0xa0, y, y >> 8)
    if dst or some(0, 1): c(pick((0x54, 0x44) if x >= 0x1000 and y >= 0x1000 else (0x54,)), dst, src)
    else: c(0x54, dst, src)
    c.width(1, some(0, 1)); c(0x8b, 0x68, 0xab)
def own_rom(c):                         # what 2220-2223 move
    for _ in range(some(1, 3)): c.a24(pick((0xaf, 0x4f, 0x6f, 0xcf)), pick((0x808000, 0x9f9000, 0xa08000, 0xb3a000, 0x1f9000, 0x3fa000, 0xc18000, 0xd18000, 0xe18000, 0xf18000)) + some(0, 200))
def own_window(c):                      # another part of the BW-RAM at 6000, or its pixels, there and in bank 60
    c.put(0x2225, some(0, 15) | pick((0, 0, 0x80))); c.put(0x223f, pick((0, 0x80)))
    for _ in range(some(1, 3)): c.width(some(0, 1), c.x); c.a16(pick((0xad, 0x4d, 0x6d, 0x8d, 0xee)), 0x6000 + some(0, 0x1ffe))
    c.a24(pick((0xaf, 0x8f, 0x4f, 0x6f)), 0x600000 + some(0, 0x7fff))
    if some(0, 1): c.width(0, c.x); c.a24(pick((0xaf, 0x8f)), pick((0x602306, 0x612306, 0x602251, 0x602253)))        # pixels, not results
def own_mask(c):                        # an interrupt that waited while it was forbidden
    m, x, by_plp = c.m, c.x, rnd.random() < .5
    c(0x08, 0x78) if by_plp else c(0x78)
    for _ in range(some(0, 30)): quick(c)
    if rnd.random() < .3: own_loop(c)
    if by_plp: c(0x28); c.m, c.x = m, x
    else: c(*pick(((0x58,), (0xc2, 4))))
    c(*pick(((0xea,), (0xcb,), (0xcb,), (0x78, 0xea, 0x58), (0xe2, 4, 0xea, 0x58))))
def own_answer(c):                      # it waits while the console copies tiles, and then says so
    c.put(0x2230, 0xb0); l, a = 'n%d' % c.new(), more.choice((FRAMES, TILE)); c.width(1, c.x); own(c, 0xad, a); c.label(l); own(c, 0xcd, a); c.rel(0xf0, l); c.put(0x2209, 0x80 | way)
def own_shut(c): c.put(0x2227, pick((0, 0, 0x80)))      # what the console protects is shut for the chip
def own_decimal(c):
    c(0xf8)
    if some(0, 1): m, x = c.m, c.x; c(0x08, 0xd8); quick(c); quick(c); c(0x28); c.m, c.x = m, x       # it comes back from the stack
    for _ in range(some(1, 4)): pick((lambda c: c.ia(pick((0x69, 0xe9)), some(0, 65535)), quick, own_memory))(c)
    c(0xd8)
def own_nowhere(c):                     # addresses where nothing answers: 2400-2FFF, 3800-5FFF
    d = dp(0x40)
    if d is None: return
    c.width(some(0, 1), 0); x = pick((0x2480, 0x3900, 0x4ff0)) + some(0, 255); c(0xa2, x, x >> 8); c(pick((0xb5, 0x55, 0x75, 0xb4, 0x34, 0xd5)), some(0, 127))
    y = some(0x600, 0x2000); c(0xa0, y, y >> 8); c(pick((0xb1, 0x51, 0x71, 0xd1, 0xb7, 0x57)), d + 3); c.a16(pick((0xad, 0x4d, 0xae, 0xbd, 0xb9)), 0x3800 + some(0, 100))
def own_mirror(c):                      # BW-RAM once more behind 256 KiB
    for _ in range(some(1, 3)): c.width(some(0, 1), c.x); c.a24(pick((0xaf, 0x8f, 0x4f, 0x8f)), pick((0x440000, 0x4c0800, 0x480100, 0x450000, 0x5c0200)) + some(0, 200))
def own_bank(c):                        # another data bank, and a loop there that looks like one that waits
    if ram == 0: return
    c.put(0x2227, 0x80); c.put(0x400058, some(1, 255)); c.width(1, 1); c(0x8b, 0xa9, pick((0x40, 0x40, 0x44)), 0x48, 0xab)
    l = 'b%d' % c.new(); c(0xa9, 0); c.label(l); c.a16(0xad, 0x58); c.rel(0xf0, l)
    for _ in range(some(0, 3)): c.width(some(0, 1), some(0, 1)); c.a16(pick((0xad, 0x4d, 0x8d, 0xee, 0xae, 0xec)), 0x100 + some(0, 100))
    c.width(1, 1); c(0xab)
def own_move8(c):                       # MVN and MVP with an index of 8 bits
    c.width(0, 1); c(0x8b, 0xa9, some(0, 90), 0, 0xa2, some(0, 255), 0xa0, some(0, 255), pick((0x54, 0x44)), pick((0x40, 0x41)), pick((0, 0x40, 0xc1))); c.width(1, 1); c(0xab)
def own_protected(c):                   # protected memory in the banks from 80 on
    c.put(0x2227, 0x80); c.put(0x2225, 0); c.width(1, 1); c.a24(0x8f, 0x806000 + some(0, 100)); c.put(0x2227, 0); c.put(0x222a, pick((0xff, 0xf7)))
    for _ in range(some(2, 4)): c.width(some(0, 1), 1); c.a24(pick((0x8f, 0x8f, 0x4f)), pick((0x806000, 0x806000, 0xbf6100, 0x800310, 0x9f0320, 0x000330, 0x400010)) + some(0, 100))
    if some(0, 1): c.width(0, 0); c(0x8b, 0xa9, some(0, 60), 0, 0xa2, some(0, 255), 0xc0, 0xa0, some(0, 200), 3, 0x54, pick((0, 0x80)), 1); c.width(1, 1); c(0xab)
    c.width(1, 1); c.a24(0x8f, 0x440010 + some(0, 100)); c.put(0x222a, 0xff); c.put(0x2227, pick((0, 0x80)))
def own_page(c):                        # a direct page at the end of the internal memory.  Behind it is nothing, or memory: sa1_mips.h; above 077F is the stack
    c.width(0, 0); d = pick((0x700, 0x701, 0x740, 0x780, 0x7c0, 0x7fe)); c(0x0b, 0xa9, d, d >> 8, 0x5b)
    for _ in range(some(1, 4)):
        c.width(some(0, 1), some(0, 1)); c(pick((0xa5, 0x45, 0x65, 0xc5, 0xa6, 0xa4)), max(0, 0x7fe - d - some(0, 60)))
        if d < 0x780: c(pick((0x85, 0xe6, 0x64)), some(max(d, 0x710), 0x77e) - d)
    c.width(0, 0); c(0x2b)
def own_empty(c):                       # nothing there, in every way
    d = dp(0x49)
    if d is None: return
    a = pick((0x2480, 0x3900, 0x4ff0, 0x2230)) + some(0, 100) | pick((0, 0x3f0000, 0x850000)); c.put(0x3049, a); c.put(0x304a, a >> 8); c.put(0x304b, a >> 16)
    for _ in range(some(1, 4)):
        c.width(some(0, 1), 1); op = pick((0, 0x40, 0x60, 0xc0, 0xa0)); y = some(0, 60)
        k = some(0, 5)
        if k == 0: c.a24(op + 0x0f, a)
        elif k == 1: c(0xa2, y); c.a24(op + 0x1f, a)
        elif k == 2: c(op + 0x07, d)
        elif k == 3: c(0xa0, y, op + 0x17, d)
        elif k == 4: c(op + 0x12, d)
        else: c(0xa2, 3, op + 0x01, d - 3)
def own_emulation(c):                   # as a 6502
    c.width(0, 0); c(0x3b); c.a24(0x8f, 0x3056); c.put(0x220a, 0); c.width(1, 1); c(0x38, 0xfb)
    for _ in range(some(1, 9)):
        k = some(0, 5)
        if k == 0: c(0x48, 0xea, 0x68)
        elif k == 1: c(0xe8, 0xca)
        elif k == 2: c(0xb5, some(0, 100))
        elif k == 3: c.a16(0xad, 0x3000 + some(0, 100))
        elif k == 4: c(0x08, 0x28)
        else: c(0xc2, 0x30, 0x1a)
    c(0x18, 0xfb); c.m = c.x = 1; c.width(0, 0); c.a24(0xaf, 0x3056); c(0x1b); c.width(1, 1); c.put(0x220a, 0xf0 if timer else 0xb0)
def own_elsewhere(c):                   # code in the internal memory or the BW-RAM: it waits, or moves
    if ram == 0: where = 0x500
    else: where = pick((0x500, 0x40a900, 0x40a900, 0x6900))
    k = Code(0); k.m = k.x = 1; c.put(0x2227, 0x80)
    if where == 0x6900: c.put(0x2225, 5 if ram != 3 else 0)
    if where == 0x40a900 and some(0, 1): k(0x8b, 0xc2, 0x30, 0xa9, some(0, 60), 0, 0xa2, some(0, 255), 0xc0, 0xa0, some(0, 200), 3, 0x54, 0, 1, 0xab, 0xe2, 0x30)
    else: k.a24(0xaf, 0x3000 + FRAMES) if some(0, 1) else k.a16(0xad, FRAMES); k.label('l'); k.a16(0xcd, FRAMES); k.rel(0xf0, 'l')
    k(0x6b)
    for i, b in enumerate(k.done()): c.put((0x40a900 if where == 0x6900 else where) + i, b)
    c.width(1, 1); c.a24(0x22, where)
    c.put(0x2225, 0)
def own_over(c):                        # a block move over its own instruction: from there on it takes the bytes from another bank
    if ram != 7: return
    c.put(0x2227, 0x80); at = 0x40a900; k = [0x8b, 0xc2, 0x30, 0xa9, 0, 0, 0xa2, 0, 0xa8, 0xa0, 0, 0, 0x54, 0x40, 0x40, 0xab, 0xe2, 0x30, 0x6b]
    m = k.index(0x54); back = some(1, 9); new = k[m - back:]; new[back + 2] = 0x41; n = len(new) + some(1, 12)
    k[4], k[10], k[11] = n - 1, at + m - back & 255, at + m - back >> 8 & 255
    for i, b in enumerate(k): c.put(at + i, b)
    for i in range(n): c.put(0x40a800 + i, new[i] if i < len(new) else some(0, 255)); c.put(0x41a800 + i, new[i] if i < len(new) else some(0, 255))
    c.width(1, 1); c.a24(0x22, at)
def own_twin(c):                        # the same program in two megabytes, but for some numbers
    c.width(1, 1); c(0x9c, 0x5c, 0)
    for _ in range(some(5, 40)): other.append(len(c.b) + 1); c(0xa9, some(0, 127), 0x18, 0x6d, 0x5c, 0, 0x8d, 0x5c, 0)
def own_sub(c):
    s = 's%d' % c.new(); c.abs(0x20, s); subs.append(s); c.m = c.x = 1

way = pick((0, 0x40, 0x10, 0x50))       # which vectors of the console the chip gives
c.label('start')
c(0x18, 0xfb); c.width(0, 0); c(0xa9, stack, stack >> 8, 0x1b); c(0xa9, page, page >> 8, 0x5b); c.width(1, 1)
for r, v in ((0x222a, 0xff), (0x2227, 0x80), (0x2225, 0), (0x220a, 0xf0 if timer else 0xb0), (0x2210, timer), (0x2212, some(0, 255)), (0x2213, 0), (0x2214, some(0, 255)), (0x2215, 0),
             (0x220c, 0), (0x220d, 0xfe), (0x220e, 0x80), (0x220f, 0xfe), (0x2209, way), (0x3000 + POINTER, 0), (0x3001 + POINTER, 0)): c.put(r, v)
for i, p in enumerate((0x400010, 0x003300, 0x006020)):
    for k in range(3): c.put(0x3040 + 3 * i + k, p >> 8 * k)
c(0x58); c.label('again')
often = [own_wait] * 7 + [own_loop] * 5 + [own_memory] * 8 + [own_math, own_rom, own_switch] * 3 + [own_message] * 4
kinds = [own_wait, own_loop, own_memory, own_math, own_rom, own_switch, own_message, own_bits, own_dma, own_tiles, own_code, own_move, own_sub,
         own_decimal, own_nowhere, own_shut, own_window, own_mask, own_answer, own_mirror, own_bank, own_move8, own_protected, own_page, own_empty,
         own_emulation, own_elsewhere, own_over]
pieces = often + kinds + [k for k in rnd.sample(kinds, 3) for _ in range(20)] + [own_twin] * 25 * twin       # three kinds come often in this one
converts = more.random() < .25          # the chip waits for tiles, and the console copies them, most of the time
pieces += [own_answer] * 30 * converts
if tears:
    c.width(1, 1); c.a24(0xaf, 0x6010)
    for _ in range(40):
        for i in range(4): c(0x1a); c.a24(0x8f, 0x6010 + i)
        c(0x69, torn.randint(0, 255))
        if torn.random() < .2: own_note(c)
for _ in range(0 if tears else some(25, 60)):
    if rnd.random() < .5: c.width(some(0, 1), some(0, 1))
    pick(pieces)(c); own_note(c)
c.width(1, 1); c.put(0x2209, 0x80 | way); c.put(0x222a, 0xff); c.put(0x2227, 0x80)
c.put(0x2225, 1); c.width(0, 0); c(0x8b, 0xa9, 0x1f, 0, 0xa2, 0, 0x40, 0xa0, 0xf0, 0x7f, 0x54, 0, 0xc1, 0xab); c.width(1, 1); c.put(0x2225, 0)      # over the end of the window
c.abs(0x4c, 'again')
for s in subs:
    c.label(s); c.width(1, 1); quick(c); c.width(1, 1); own(c, 0xad, 0x30); c(0x60)
chip_code = c.done()

# ---------------------------------------------------------------- the console's program, in bank 00
c = Code(0x8000)
NOTES, WHERE, SEEN, SHOWN = 0x4000, 0x40, 0x42, 0x44
fast = rnd.random() < .5                # it runs in bank 80, which 2222 moves
stripes = rnd.random() < .3             # HDMA writes a byte of WRAM in each line, from 0050 on
colours = more.random() < .5            # HDMA takes a colour in each line, some lines from WRAM, some from what the chip changes
alone = colours and more.random() < .6  # and mostly no interrupt of the chip can end a wait
talks = more.random() < .6              # the sound processor has a program, else its ports stay as they are
bank = more.choice((0, 0, 0x7e))         # only WRAM, or all that is in bank 00
crowd, at_end, calls, copies = (), False, False, False
if tears:
    colours, bank = torn.random() < .8, 0
    crowd = torn.choice(((), (0, 2, 3, 5), (0, 2, 3, 5, 6, 7))) if colours else ()      # these channels have HDMA, too, so that a line of it takes long
    at_end = torn.random() < .5         # and an interrupt comes in one line, here:
    place = 285 if crowd or torn.random() < .3 else torn.randint(40, 335)
    copies = not colours or torn.random() < .3          # and the console copies them all the time
    calls = torn.random() < .4          # or it allows and forbids the chip's interrupts, which so has a next moment and then none
def note(c):
    c(0x08); m, x = c.m, c.x
    c.width(0, 0); c(0xda, 0x48); c.a24(0xaf, WHERE); c(0xaa, 0x68); c.a24(0x9f, 0x7e0000 + NOTES)
    c(0x68, 0x48); c.a24(0x9f, 0x7e0002 + NOTES); c.width(1, 0); c.a24(0xaf, 0x2137); c.a24(0xaf, 0x213f)
    for i, p in enumerate((0x213c, 0x213c, 0x213d, 0x213d)): c.a24(0xaf, p); c.a24(0x9f, 0x7e0004 + i + NOTES)
    c.width(0, 0); c(0x8a, 0x18, 0x69, 8, 0, 0x29, 0xff, 0x3f); c.a24(0x8f, WHERE); c(0xfa, 0x28); c.m, c.x = m, x
def ask_bus(c):                         # the chip, or a byte of HDMA: three bits of 4210 are the last byte, and all of 6000 if nothing is there
    l = 'u%d' % c.new(); a = 0x3000 + more.choice((PROGRESS, FRAMES)); c.width(1, c.x)
    if ram == 0 and more.random() < .5: c.label(l); c.a16(0xad, 0x6000); c(0xc9, 0x60); c.rel(0xf0, l); return
    c.a16(0xad, a); c(0x85, SHOWN); c.label(l); c.a16(0xad, a); c(0xc5, SHOWN); c.rel(0xd0, l + 'x')
    c.a16(0xad, 0x4210); c(0x29, 0x70, 0xc9, 0x40); c.rel(0xf0, l); c.label(l + 'x')
def ask(c):
    l, k = 'a%d' % c.new(), pick((0, 1, 2, 3, 4, 5, 6, 6, 7) + (8, 8, 8, 8) * stripes); a = 0x3000 + pick((PROGRESS, PROGRESS, HASH, FRAMES))
    c.width(1, c.x)
    if colours and more.random() < .2: return ask_bus(c)
    if alone and more.random() < .8: c.put(0x2201, 0)
    if k <= 1: c.a16(0xad, a); c.label(l); c.a16(0xcd, a); c.rel(0xf0, l)
    elif k == 2: c.width(0, c.x); c.a16(0xad, a); c.label(l); c.a16(0xcd, a); c.rel(0xf0, l)
    elif k <= 4:                        # two places
        c.a16(0xad, a); c(0x85, SHOWN); c.a16(0xad, 0x3000 + ANSWER); c(0x85, SHOWN + 1)
        c.label(l); c.a16(0xad, 0x3000 + ANSWER); c(0xc5, SHOWN + 1); c.rel(0xd0, l + 'x'); c.a16(0xad, a); c(0xc5, SHOWN); c.rel(0xf0, l); c.label(l + 'x')
    elif k == 5: c.a16(0xad, a); c.label(l); c(*[0xea] * some(1, 5)); c.a16(0xcd, a); c.rel(0xf0, l)
    elif k == 8:                        # the chip, or a line
        d = 0x50 + some(0, 0x5f); c(0x64, d); c.a16(0xad, a); c(0x85, SHOWN)
        c.label(l); c.a16(0xad, a); c(0xc5, SHOWN); c.rel(0xd0, l + 'x'); c(0xa5, d); c.rel(0xf0, l); c.label(l + 'x')
    elif k == 6: c(0xa5, SEEN); c.label(l); c(0xc5, SEEN); c.rel(0xf0, l)          # its interrupt, or NMI
    else:                               # until the flag is there: no interrupt may take it away
        c(0x78); c.label(l); c.a16(pick((0xad, 0x2c)), 0x2300); c.rel(0x10, l); c.put(0x2202, 0x80); c(0x58)
def ask_both(c):                        # the chip and the sound processor in turn
    l, a, b = 's%d' % c.new(), 0x3000 + more.choice((PROGRESS, HASH, FRAMES)), more.choice((0x2140, 0x2140, 0x2144)); two = [(a, SHOWN), (b, SHOWN + 1)]
    c.width(1, c.x)
    if more.random() < .5: two.reverse()
    if more.random() < .5: c.put(0x2201, 0)
    for at, to in two: c.a16(0xad, at); c(0x85, to)
    c.label(l); c.a16(0xad, two[0][0]); c(0xc5, two[0][1]); c.rel(0xd0, l + 'x'); c.a16(0xad, two[1][0]); c(0xc5, two[1][1]); c.rel(0xf0, l); c.label(l + 'x')
def ask_blank(c):                       # until the blank of a line or of the picture begins or ends
    l, k = 'z%d' % c.new(), more.randint(0, 3); c.width(1, c.x); c.label(l) if k else None
    if k == 0: c(0xa9, more.choice((0x80, 0xc0, 0x40))); c.label(l); c.a16(0x2c, 0x4212); c.rel(more.choice((0xd0, 0xf0)), l)
    elif k == 1: c.a16(0xad, 0x4212); c.rel(more.choice((0x10, 0x30)), l)
    elif k == 2: c.a16(0x2c, 0x4212); c.rel(more.choice((0x10, 0x30, 0x50, 0x70)), l)
    else: c.a16(0xad, 0x4212); c(0x29, 0x80); c.rel(more.choice((0xd0, 0xf0)), l)
def move(c):                            # MVN and MVP to the chip, and from it
    c.width(0, 0); c(0x8b, 0xa9, more.randint(0, 50), 0); to, y = more.choice(((0, 0x3060), (0x80, 0x3420), (0, 0x6100), (0x40, 0x0140), (0, 0x3000 + ANSWER)))
    src, x = more.choice(((0x7e, 0x4000), (0, 0x9000), (0xc1, 0x1234), (0, 0x3300), (0x40, 0x2000)))
    n = 0 if y == 0x3000 + ANSWER else more.randint(0, 50); c.b[-2] = n
    x += more.randint(60, 200); y += 0 if n == 0 else more.randint(50, 100)
    c(0xa2, x, x >> 8, 0xa0, y, y >> 8, more.choice((0x54, 0x44)), to, src, 0xab)
def fetch(c):                           # and to the work RAM: a long one, while the chip waits or writes there
    src, first, end = last.choice(((0x40, 0, 0x1fff), (0x40, 0x1f00, 0x21ff), (0, 0x6000, 0x7fff), (0x80, 0x7f00, 0x80ff), (0, 0x3000, 0x37ff), (0x4f, 0xff00, 0xffff)))
    n = last.randint(0, min(end - first, last.choice((20, 400)))); x = last.randint(first, end - n); y = last.randint(0x5000, 0x7e00 - n); up = last.random() < .7
    x, y = (x, y) if up else (x + n, y + n); c.width(0, 0); c(0x8b, 0xa9, n, n >> 8, 0xa2, x, x >> 8, 0xa0, y, y >> 8, 0x54 if up else 0x44, 0x7e, src, 0xab)
def hand(c):                            # a question that its interrupt answers
    n = some(1, 255); l = 'h%d' % c.new(); c.put(0x3000 + ASKED, n); c.put(0x2200, 0x80 | some(0, 15)); c(0xa9, n)
    if rnd.random() < .5: c.label(l); c.a16(0xcd, 0x3000 + ANSWER); c.rel(0xd0, l)
def poke(c):
    k = pick((0, 1, 2, 2, 2, 3, 4, 5, 6, 7, 8, 8, 8, 9))
    if k == 0: c.put(0x2200, 0x40); [quick(c) for _ in range(some(0, 50))]; c.put(0x2200, 0)
    elif k == 1: c.put(0x2200, 0x10)
    elif k == 2: c.put(some(0x2220, 0x2221) if twin and some(0, 1) else 0x2223 if fast else 0x2222 + some(0, 1), pick((0, 1, 2, 3, 0x80, 0x81, 0x83)))
    elif k == 3: c.put(0x2201, pick((0xa0, 0xa0, 0x80, 0)))
    elif k == 4: c.put(0x2202, pick((0x80, 0xa0, 0x20)))
    elif k == 5: c.put(0x2224, some(0, 3)); c.width(c.m, c.x); c.a16(pick((0xad, 0x8d, 0xee)), 0x6000 + some(0, 0x700))
    elif k == 6: c.put(0x3000 + pick((0x50, 0x310, 0x4f0, 0x60)), some(0, 255))
    elif k == 7: c.width(some(0, 1), c.x); c.a24(pick((0xaf, 0x8f, 0xcf)), pick((0x400000, 0x400fff, 0x412000, 0x3300, 0x803310, 0x2300, 0x230e, 0x3800, 0x500000)) + some(0, 1))
    elif k == 8: c.put(pick((0x2228, 0x2228, 0x2228, 0x2226)), pick((0, 5, 6, 7, 0x80)))
    elif rnd.random() < .2: c.put(0x2200, 0x20); quick(c); c.put(0x2200, 0)
def shift(c): c.put(some(0x2220, 0x2221), pick((0, 1, 0x80, 0x81)))      # the other megabyte under the chip's program
def tick(c):                            # what the chip waits for, more often than with each picture
    c.width(1, c.x)
    if some(0, 1): c.a24(0xaf, 0x3000 + FRAMES); c(0x1a); c.a24(0x8f, 0x3000 + FRAMES)
    else: c.a24(0xaf, 0x3000 + TURNED); c(0x49, 0xc1); c.a24(0x8f, 0x3000 + TURNED)
def copy(c):
    how, port = pick(((0, 0x80), (0, 0x22), (1, 0x18))); a, n = pick((0x400000, 0x402000, 0x006000, 0x003300, 0xc10000, 0xe20000)) + some(0, 100), pick((1, 16, 128, 700))
    if a == 0x3300: n = min(n, 0x300)
    c.put(0x2181, 0); c.put(0x2182, 0); c.put(0x2183, 1)
    for i, v in enumerate((how, port, a, a >> 8, a >> 16, n, n >> 8)): c.put(0x4310 + i, v)
    c.put(0x420b, 2)
def while_read(c):                      # a copy while the controllers are read, and then until that is over
    l = 'j%d' % c.new(); how, port = joy.choice(((0, 0x80), (0, 0x22), (1, 0x18), (1, 0x18)))
    a, n = joy.choice((0x400000, 0x402000, 0x006000, 0x003300, 0x003000, 0x003300, 0xc10000)) + joy.randint(0, 100), joy.choice((16, 128, 300, 500, 700))
    for i, v in ((0x2181, 0), (0x2182, 0), (0x2183, 1), (0x4200, 0x81)): c.put(i, v)
    for i, v in enumerate((how, port, a, a >> 8, a >> 16, n, n >> 8)): c.put(0x4310 + i, v)
    for back, start in ((0x90, 1), (0xb0, 0)):
        c.label(l + str(start)); c.a16(0xad, 0x4212); c(0x4a); c.rel(back, l + str(start))
        if start: c.put(0x420b, 2)
    c.put(0x4200, reads)
def tiles(c):                           # conversion 1, if the chip has allowed it
    bits = pick((0, 1, 2, 2, 3)); c.put(0x2231, ({0x648: 0, 0x628: 1, 0x618: 2}[TILE] if converts else bits) | pick((0, 1, 2)) << 2)
    for r, v in ((0x2232, 0), (0x2233, 0), (0x2234, 0), (0x2235, 0), (0x2236, 6)): c.put(r, v)
    n = pick((24, 40, 72, 256, 768))
    for i, v in enumerate((0, 0x80, 0, 0, 0x40, n, n >> 8)): c.put(0x4310 + i, v)
    c.put(0x2181, 0); c.put(0x2182, 0); c.put(0x2183, 1); c.put(0x420b, 2)
    if some(0, 1):
        if some(0, 1): tick(c)
        l = 'v%d' % c.new(); c.width(1, c.x); c(0xa5, SEEN); c.label(l); c(0xc5, SEEN); c.rel(0xf0, l)
    c.put(0x2231, 0x80)
def many(c):
    l = 'm%d' % c.new(); c.width(c.m, 1); m = c.m; c(0xa0, some(5, 120)); c.label(l); c(0x5a)
    for _ in range(some(1, 9)): quick(c)
    c.width(m, 1); c(0x7a, 0x88); c.rel(0xd0, l)

c(0x78, 0x18, 0xfb); c.width(0, 0); c(0xa2, 0xff, 0x1f, 0x9a); c(0xa9, 0, 0, 0x5b)
for a in range(0x40, 0x48, 2): c.a16(0x8d, a)
c.width(1, 1)
if talks:                               # its program counts in port 0, once in 1 to 25 lines
    c.label('ready'); c.a16(0xad, 0x2140); c(0xc9, 0xaa); c.rel(0xd0, 'ready')
    for a, v in ((0x2141, 1), (0x2142, 0), (0x2143, 2), (0x2140, 0xcc)): c.put(a, v)
    c.label('heard'); c.a16(0xcd, 0x2140); c.rel(0xd0, 'heard')
    for i, v in enumerate((0xcd, 0, 0x8d, more.randint(8, 250), 0xfe, 0xfe, 0x3d, 0xd8, 0xf4, 0x2f, 0xf7)):
        c.put(0x2141, v); c.put(0x2140, i); c.label('got%d' % i); c.a16(0xcd, 0x2140); c.rel(0xd0, 'got%d' % i)
    for a, v in ((0x2141, 0), (0x2142, 0), (0x2143, 2), (0x2140, 13)): c.put(a, v)
c.put(0x2229, 0xff); c.width(0, 0); c(0xa2, 0xfe, 7); c.label('clear'); c(0x9e, 0, 0x30, 0xca, 0xca); c.rel(0x10, 'clear')
c.width(1, 1)
for r, v in ((0x2100, 15), (0x2115, 0x80), (0x212c, 1), (0x2226, 0x80), (0x2228, pick((0, 0, 5))), (0x2203, 0), (0x2204, 0xfd), (0x2205, 0x80), (0x2206, 0xfd), (0x2207, 0xc0), (0x2208, 0xfd),
             (0x2201, 0xa0), (0x2202, 0xa0), (0x2200, 0), (0x4200, reads := 0x81 if rnd.random() < .5 else 0x80), (0x420d, some(0, 1))): c.put(r, v)
if stripes:
    for i, v in enumerate((0, 0x80, 0, 0xfa, 0)): c.put(0x4330 + i, v)
if colours:
    for i, v in ((0, 0x40), (1, 0x22), (2, 0), (3, 0xfc), (4, 0), (7, bank)): c.put(0x4340 + i, v)
for ch in crowd:
    for i, v in ((0, 0x44), (1, 0x26), (2, 0xe8), (3, 0xfb), (4, 0), (7, 0x7e)): c.put(0x4300 + ch * 16 + i, v)
if at_end:
    for i, v in ((0x4207, place & 255), (0x4208, place >> 8), (0x4209, 215), (0x420a, 0), (0x4200, reads := reads | 0x30)): c.put(i, v)
if stripes or colours: c.put(0x420c, 8 * stripes | 16 * colours | sum(1 << ch for ch in crowd))
c(0x58)
if fast: c(0x5c, len(c.b) + 4, 0x80 + (len(c.b) + 4 >> 8), 0x80)
c.label('again')
pieces = [ask] * 9 + [hand] * 3 + [poke] * 7 + [many] * 4 + [tick] * 9 + [copy] * 2 + [tiles] * 3 + [shift] * 8 * twin
pieces += [ask_both] * 5 + [ask_blank] * 3 + [move] * 3
pieces += [k for k in rnd.sample([ask, hand, poke, many, tick, copy, tiles], 2) for _ in range(12)] + [tiles] * 25 * converts
for _ in range(40 * (copies + calls)):
    if calls: c.put(0x2201, 0xa0); c(*[0xea] * torn.randint(0, 3)); c.put(0x2201, 0); c(*[0xea] * torn.randint(0, 3))
    if copies:
        c.put(0x2201, 0)
        for i, v in enumerate((0, 0x22, torn.randint(0, 16), 0x60, 0, 40, 0)): c.put(0x4310 + i, v)
        c.put(0x2121, 0); c.put(0x420b, 2)
for _ in range(0 if copies or calls else some(25, 70)):
    if rnd.random() < .5: c.width(some(0, 1), some(0, 1))
    pick(pieces)(c); note(c)
    if joy.random() < .08: while_read(c); note(c)
    if last.random() < .15: fetch(c)
c.put(0x2201, 0xa0); c.width(1, 1); c.abs(0x4c, 'again')
code = c.done()

# ---------------------------------------------------------------- the ends of bank 00: the chip's beginning and all handlers
def at(where, build):
    k = Code(where); build(k); b = k.done(); rom[where - 0x8000:where - 0x8000 + len(b)] = b
def own_irq(k):
    k(0xc2, 0x30, 0x48, 0x8a); k.a24(0x4f, HASH); k.a24(0x8f, HASH)      # X tells where in the program it came
    k(0xe2, 0x20); k.a24(0xaf, ASKED); k.a24(0x8f, ANSWER); k.a24(0xaf, INTERRUPTS); k(0x1a); k.a24(0x8f, INTERRUPTS)
    k.a24(0xaf, 0x2301); k.a24(0x8f, 0x1c); k(0xa9, 0xe0); k.a24(0x8f, 0x220b); k(0xc2, 0x20, 0x68, 0x40)
def own_nmi(k): k(0xc2, 0x30, 0x48, 0xe2, 0x20); k.a24(0xaf, NMIS); k(0x1a); k.a24(0x8f, NMIS); k(0xa9, 0x10); k.a24(0x8f, 0x220b); k(0xc2, 0x20, 0x68, 0x40)
def seen(k): k.a24(0xaf, SEEN); k(0x1a); k.a24(0x8f, SEEN)
def nmi(k):
    k(0xc2, 0x30, 0x48, 0xe2, 0x20); k.a24(0xaf, 0x4210); k.a24(0xaf, 0x3000 + FRAMES); k(0x1a); k.a24(0x8f, 0x3000 + FRAMES); k.a24(0x8f, 0x3000 + TILE)
    k.a24(0xaf, 0x3000 + TURNED); k(0x49, 0xc1); k.a24(0x8f, 0x3000 + TURNED); seen(k)
    k(0xa9, 0x80); k.a24(0x8f, 0x2200)                         # so that nobody sleeps for ever
    if stripes:
        for i, v in enumerate((0x50, 0, 0)): k(0xa9, v); k.a24(0x8f, 0x2181 + i)
    k(0xc2, 0x20, 0x68, 0x40)
def irq(k):                             # it notes the line in which it came
    k(0xc2, 0x30, 0x48, 0xe2, 0x20); k.a24(0xaf, 0x4211) if at_end else None; k.a24(0xaf, 0x2300); k.a24(0x8f, SHOWN + 2); k(0xa9, 0xa0); k.a24(0x8f, 0x2202)
    for a in (0x213f, 0x2137, 0x213d): k.a24(0xaf, a)
    k.a24(0x6f, SHOWN + 3); k.a24(0x8f, SHOWN + 3); seen(k); k(0xc2, 0x20, 0x68, 0x40)

rom = bytearray(rnd.randbytes(0x40000)) * 8                     # 2 MiB, each megabyte is another one
rom[0x100000:0x200000] = bytes(b ^ 0x55 for b in rom[0x100000:0x200000])
rom[:len(code)] = code
rom[0x8000:0x8000 + len(chip_code)] = chip_code
at(0xfd00, lambda k: k(0x5c, 0, 0x80, 0xc0 if high else 1))
at(0xfd80, own_nmi); at(0xfdc0, own_irq); at(0xfe00, nmi); at(0xfe80, irq)
rom[0x7a00:0x7be1] = bytes(sum(([1, some(1, 255)] for _ in range(240)), [])) + b'\0'
table, lines = b'', 0
while lines < 240:
    n = more.randint(4, 40)
    where = more.choice((0x40, 0x40, 0x40, 0x3000 + PROGRESS, 0x3000 + HASH, 0x6010)) if lines else 0x40
    if tears: n, where = 4, 0x6010
    table += bytes((0x80 | n, where & 255, where >> 8)); lines += n
rom[0x7c00:0x7c01 + len(table)] = table + b'\0'
if crowd: rom[0x7be8:0x7bf3] = bytes((0xff, 0, 0x20, 0xff, 0, 0x22, 0, 0, 0, 0, 0))
rom[0x7fb0:0x8000] = bytes(0x50)
rom[0x7fc0:0x7fd5] = b'RANDOM SA-1 PROGRAM  '
rom[0x7fd5:0x7fe0] = bytes([0x23, 0x35, 11, ram, 1, 0, 0, 255, 255, 0, 0])
for v, a in ((0x7fea, 0xfe00), (0x7fee, 0xfe80), (0x7ffa, 0xfe00), (0x7ffe, 0xfe80), (0x7ffc, 0x8000)): rom[v], rom[v + 1] = a & 255, a >> 8
total = sum(rom) & 0xffff
rom[0x7fdc:0x7fe0] = bytes([~total & 255, ~total >> 8 & 255, total & 255, total >> 8])
if twin:
    rom[0x100000:0x110000] = rom[:0x10000]
    for i in other: rom[0x108000 + i] ^= 0x80
open(sys.argv[2], 'wb').write(rom)
