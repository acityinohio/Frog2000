#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""programs.py SEED FILE [chip]: writes a small random program for the Super NES, for test/programs.sh.

It does what the shortcuts of cpu_mips.h look for, in random order, for ever: loops that ask a port or a place in memory
until the sound processor or an interrupt changes it, WAI with and without interrupts, multiplications and divisions
with too few and enough instructions behind them, block moves, DMA, HDMA in the middle of simple instructions, and
writes to the registers that change when things happen.  After each piece it notes in WRAM what the registers were and
where the beam was, so one clock too many or too few is seen.  With "chip" the cartridge has the chip of test/chip.c, and
the program uses it in all ways: its registers, its tasks and interrupts, memory and program that go away and come back.
From SEED 9001 on there are also loops with a subroutine in memory of another speed, 16-bit writes and read-modify-writes to
registers, several DMA at once, HDMA to all kinds of ports, interlace, and cartridges for 50 Hz.

Written from the instruction tables of the W65C816S data sheet and of the SPC700 (SNESdev Wiki), and the register list
of the same wiki.  No source of an emulator was read for it.
"""
import random, sys

rnd = random.Random(int(sys.argv[1]))
more = random.Random("more " + sys.argv[1]) # so that the rest of a program stays as it was
far = random.Random("rv " + sys.argv[1])    # for what the programs from 9001 on have
later_far = []
chip = "chip" in sys.argv[3:]

class Code:
    def __init__(self, base):
        self.b, self.base, self.labels, self.fix = bytearray(), base, {}, []
        self.m = self.x = 1              # 8 bits?
        self.n = 0
    def __call__(self, *bs):
        for b in bs:
            self.b.append(b & 255)
    def at(self): return self.base + len(self.b)
    def new(self):
        self.n += 1
        return self.n
    def label(self, l): self.labels[l] = self.at()
    def rel(self, op, l):                # a short branch
        self(op, 0); self.fix.append((len(self.b) - 1, l, 1))
    def abs(self, op, l):
        self(op, 0, 0); self.fix.append((len(self.b) - 2, l, 2))
    def a16(self, op, a): self(op, a, a >> 8)
    def a24(self, op, a): self(op, a, a >> 8, a >> 16)
    def ia(self, op, v):                 # a number for A
        self(op, v) if self.m else self(op, v, v >> 8)
    def ix(self, op, v): self(op, v) if self.x else self(op, v, v >> 8)
    def width(self, m, x):               # 1: 8 bits
        set_, clear = (m << 5 | x << 4), ((1 - m) << 5 | (1 - x) << 4)
        if clear: self(0xc2, clear)
        if set_: self(0xe2, set_)
        self.m, self.x = m, x
    def done(self):
        for at, l, size in self.fix:
            to = self.labels[l]
            if size == 1:
                d = to - (self.base + at + 1)
                assert -128 <= d < 128
                self.b[at] = d & 255
            else:
                self.b[at], self.b[at + 1] = to & 255, to >> 8
        return bytes(self.b)

# ---- the sound processor: port 0 counts, port 2 gives back what port 1 got, port 3 counts slowly
def sound():
    c = Code(0x200)
    timer, wait = rnd.random() < .5, rnd.randint(1, 60)
    c(0xcd, 0, 0x8f, wait, 0x20)
    if timer:
        c(0x8f, rnd.randint(1, 30), 0xfa, 0x8f, 0x01, 0xf1)
    c.label('loop')
    c(0xe4, 0xf5, 0xc4, 0xf6)
    if timer:
        c(0xe4, 0xfd); c.rel(0xf0, 'loop')
    else:
        c(0x6e, 0x20); c.rel(0, 'loop'); c.b.pop(-2); c.fix[-1] = (len(c.b) - 1, 'loop', 1)
        c(0x8f, wait, 0x20)
    c(0x3d, 0xd8, 0xf4); c.rel(0xd0, 'loop')
    c(0xfc, 0xcb, 0xf7); c.rel(0x2f, 'loop')
    return c.done()

NOTES, SEEN_NMI, SEEN_IRQ, WHERE, LATER, SHOWN, TURNED = 0x4000, 0x10, 0x12, 0x14, 0x16, 0x18, 0x1e
wide = int(sys.argv[1]) > 9000
blanks = int(sys.argv[1]) > 7000 and not wide       # these ask 4212 in long loops, and their interrupts note what A was
ends = int(sys.argv[1]) > 5000 and not blanks and not wide       # these programs wait for the picture's end, which HDMA moves from line 240 to 225, just before it
has_nmi = ends or rnd.random() < .7
has_irq = rnd.random() < .6
if not has_nmi and rnd.random() < .5: has_irq = True
mode = (0x80 if has_nmi else 0) | (rnd.choice([0x10, 0x20, 0x30]) if has_irq else 0) | rnd.randint(0, 1)
if blanks and has_irq: mode = mode & ~0x10 | 0x20   # once in a picture, not in each line
fast = rnd.random() < .5
page = rnd.choice([0, 0, 0x100, 0x203, 0x1e40])     # where the direct page is
c = Code(0x8000)
later = []                              # subroutines

def direct(a): return a - page if 0 <= a - page < 255 else None
def read(c, kind, a):                   # kind: LDA CMP ... as the opcode with 16 bits of address
    ways = ['abs']
    if direct(a) is not None and a < 0x2000: ways += ['dp'] * 2
    if kind & 3 == 1 and kind != 0x2c: ways.append('long')
    w = rnd.choice(ways)
    if w == 'abs': c.a16(kind, a)
    elif w == 'dp': c(kind - 8, direct(a))
    else: c.a24(kind + 2, a)

def note(c):                            # what the registers are, and the time
    c(0x08); m, x = c.m, c.x
    c.width(0, 0)
    c(0xda, 0x48); c.a24(0xaf, WHERE); c(0xaa, 0x68); c.a24(0x9f, 0x7e0000 + NOTES)
    c(0x68, 0x48); c.a24(0x9f, 0x7e0002 + NOTES)                # X, as pushed
    c.width(1, 0)
    c.a24(0xaf, 0x2137); c.a24(0xaf, 0x213f)
    for i, port in enumerate((0x213c, 0x213c, 0x213d, 0x213d)):
        c.a24(0xaf, port); c.a24(0x9f, 0x7e0004 + i + NOTES)
    c.width(0, 0)
    c(0x8a, 0x18, 0x69, 8, 0, 0x29, 0xff, 0x3f); c.a24(0x8f, WHERE)
    c(0xfa); c(0x28); c.m, c.x = m, x

BRANCH = dict(bpl=0x10, bmi=0x30, bvc=0x50, bvs=0x70, bcc=0x90, bcs=0xb0, bne=0xd0, beq=0xf0)
def ask_number(l, a, bit):              # LDA, a number, a branch; bit: one that will change
    c.width(rnd.choice([1, 1, 1, 0]), c.x)
    c.label(l); read(c, 0xad, a); k = rnd.randint(0, 3)
    if k < 2: c.ia(0x29, bit); c.rel(rnd.choice([0xf0, 0xd0]), l)
    elif k == 2: c.ia(0x89, bit); c.rel(rnd.choice([0xf0, 0xd0]), l)
    else: c.ia(0xc9, bit); c.rel(rnd.choice([0x90, 0xb0]), l) if bit == 0x80 and c.m else c(0xea)
def ask_once():                         # one instruction and a branch, until a port changes
    port = rnd.choice([0x2140, 0x2140, 0x2140, 0x2144, 0x217c])
    l = c.new()
    k = rnd.randint(0, 7)
    if k > 5: return ask_number(l, port, 0x80 >> rnd.choice([0, 0, 1, 2, 3, 6, 7]))
    if k == 0:
        c.width(1, c.x); c.label(l); read(c, 0xad, port); c.rel(rnd.choice([BRANCH[b] for b in ('bpl', 'bmi', 'beq')]), l)
    elif k == 1:
        c.width(1, c.x); c.label(l); c.a16(0x2c, port); c.rel(rnd.choice([BRANCH[b] for b in ('bpl', 'bmi', 'bvc', 'bvs')]), l)
    elif k == 2:                        # until it is another one than now
        read(c, 0xad, port); c.label(l); read(c, 0xcd, port); c.rel(0xf0, l)
    elif k == 3:
        c.width(c.m, 1); op, other = rnd.choice([(0xae, 0xec), (0xac, 0xcc)])
        c.a16(op, port); c.label(l); c.a16(other, port); c.rel(0xf0, l)
    elif k == 5:                        # some times: from one question to the next more happens than the loop itself
        c.width(1, 1); c(0xa2, rnd.randint(3, 20)); c.label(l); read(c, 0xad, port); c.rel(rnd.choice([0x10, 0x30]), l)
        c(*[0xea] * rnd.randint(0, 9), 0xca); c.rel(0xd0, l)
    else:                               # until the sound processor has given it back
        c.width(1, c.x); c(0x1a); c.a16(0x8d, 0x2141); c.label(l); c.a16(0xcd, 0x2142); c.rel(0xd0, l)
def ask_round():                        # the same with more in the loop
    port, l = rnd.choice([0x2140, 0x2143]), c.new()
    c.width(1, c.x)
    read(c, 0xad, port); c.a24(0x8f, SHOWN); c.label(l)
    k = rnd.randint(0, 8)
    if k == 0: read(c, 0xad, port); read(c, 0xcd, SHOWN)
    elif k == 1:
        s = 's%d' % l; c.abs(0x20, s); read(c, 0xcd, SHOWN)
        later.append((s, port))
    elif k == 2: read(c, 0xad, port); c(0x48, 0x68); read(c, 0xcd, SHOWN)
    elif k == 3: read(c, 0xad, port); c.a16(0x8d, 0x1a); read(c, 0xcd, SHOWN)
    elif k == 4: read(c, 0xad, port); c(0xea, 0xe8 if rnd.random() < .5 else 0xea); read(c, 0xcd, SHOWN)
    elif k == 5: read(c, 0xad, port); c.a16(0xcd, port); c.rel(0xd0, l); read(c, 0xcd, SHOWN)
    elif k == 6: c.a16(0xee, 0x1c); read(c, 0xad, port); read(c, 0xcd, SHOWN)       # it counts its rounds
    elif k == 8:                        # and where the beam is
        c.a16(0x2c, 0x4212); c.rel(0x50, l); c.label('h%d' % l); c.a16(0x2c, 0x4212); c.rel(rnd.choice([0x50, 0x50, 0x30]), 'o%d' % l); read(c, 0xad, port); read(c, 0xcd, SHOWN); c.rel(0xf0, 'h%d' % l); c.label('o%d' % l); return
    else:                               # every other round is another one, only the carry says so
        c.rel(0x90, 'a%d' % l); c(0x18, 0xea, 0xea, 0xea); c.rel(0x80, 'b%d' % l); c.label('a%d' % l); c(0x38); c.label('b%d' % l)
        c.a16(0x2c, 0x2140); c.rel(0x10, l); return
    if port == 0x2143 and k != 5 and rnd.random() < .9:     # that one is slow: only ask some times
        c(0xea)
        return
    c.rel(0xf0, l)
def talk():                             # many questions and answers in a row, as while a game loads its sounds
    c.width(1, 1); l = c.new(); c(0xa0, rnd.randint(20, 120)); c.label(l)
    for _ in range(rnd.randint(1, 4)):
        port = 0x2140 + rnd.randint(0, 3)
        k = rnd.randint(0, 5)
        if k < 3: read(c, rnd.choice([0xad, 0xcd, 0x2c, 0x4d]), port)
        elif k < 5: c.a16(0x8d, 0x2141)
        else: c(0xeb)
        if rnd.random() < .3: simple(); c.width(1, 1)
    c(0x88); c.rel(0xd0, l)
def ask_picture():
    l = c.new(); c.width(1, c.x)
    k = rnd.randint(0, 7)
    if not has_nmi and rnd.random() < .6: return rnd.choice([ask_flag, ask_flag, ask_both, ask_bus, ask_bus])(l)
    if has_irq and rnd.random() < .3:   # the flag of the timer, with 16 bits, while no interrupt may come; and what was there before is forgotten
        c.width(0, c.x); c(0x78); c.a16(0xad, 0x4210); c.label(l); read(c, 0xad, 0x4210); c.rel(0x10, l); c(0x58); return
    if k > 4:                           # until the controllers are read, or until that begins
        c.width(rnd.randint(0, 1), c.x); c.label(l); c.a16(0xad, 0x4212); c.ia(rnd.choice([0x29, 0x29, 0x89]), 1); c.rel(0xf0 if mode & 1 and rnd.random() < (.5 if has_nmi else .9) else 0xd0, l)
    elif k == 0 and not has_nmi:
        c.label(l); read(c, 0xad, 0x4210); c.rel(0x10, l)
    elif k == 1 and not has_nmi:
        c.label(l); c.a16(0x2c, 0x4210); c.rel(0x10, l)
    elif k == 4 and not has_nmi: ask_bus(l)
    elif k == 2: c.label(l); c.a16(0x2c, 0x4212); c.rel(rnd.choice([0x50, 0x70]), l)
    else: c.label(l); read(c, 0xad, 0x4212); c.rel(rnd.choice([0x10, 0x30]), l)
def ask_blank():                        # until the picture begins or ends, in long rounds; the last answer stays in A and in the flags
    if rnd.random() < .7: put(0x420c, rnd.choice([1, 3, 7, 15]))        # those that no other piece changes
    if chip and rnd.random() < .8: put(0x6003, rnd.randint(0, 3)); put(0x6001, rnd.randint(100, 255))
    if rnd.random() < .25: return ask_more()
    k, l, back = rnd.choice([0, 1, 2, 3, 4, 5, 6, 6, 6, 6]), c.new(), rnd.choice([0x10, 0x30]); c.width(1, c.x if k else 1)
    mask = rnd.choice([0x80, 0x90, 0xa0, 0xbc, 0x84]); part = rnd.choice([0x12, 0x0a, 0x06, 0x22])
    if k == 1 and rnd.random() < .6: c(0xa9, rnd.choice([0, 0x40, 0x81, 0xc1]))
    if k == 4: c(0xa9, part)
    odd = not k and rnd.random() < .7
    c.label(l)
    n = rnd.choice([0, 3, 12, 13]) if k > 1 else rnd.randint(0, 5); first = rnd.randint(0, n)
    def slow(n):                        # JML to the next instruction
        for _ in range(n): c(0x5c, len(c.b) + 4, 0x80 + (len(c.b) + 4 >> 8), 0x80 * fast)
    slow(first)
    c.a16(0xad if odd else 0xae if not k else 0x2c if k in (1, 4) else 0xad if k < 6 else rnd.choice([0xad, 0xad, 0x2c]), 0x4212)
    if k == 3: c(0x29, mask); back = 0xf0
    if k == 5: c(0x89, mask); c.rel(0xd0, 'k%d' % l); c(0xaa); back = 0x80      # X is the answer before the last one
    slow(n - first)
    if odd: c(0x29, 0xc0, 0x0a); c.rel(0xb0, 'k%d' % l); c(0x0a, 0x98, 0x69, 0, 0x29, rnd.choice([1, 1, 255]), 0xa8); back = 0x80      # Y counts the rounds in the blank of a line
    elif k == 0: c(0x8a, 0x0a, 0x0a, 0x98, 0x69, 0, 0x29, rnd.choice([1, 255]), 0xa8, 0x8a)
    if k == 1: c(0x50, 1, 0xea)         # that are longer
    if k == 2: c(0x89, mask); back = 0xf0       # or until the bus says something else there
    if k == 4: back = 0xd0
    c.rel(back, l); c.label('k%d' % l)
    if k == 0: c(0x98)
    if not has_nmi and rnd.random() < .4:       # and then one that asks 4210, just before HDMA comes
        for back in 0x50, 0x70: l = c.new(); c.label(l); c.a16(0x2c, 0x4212); c.rel(back, l)
        slow(rnd.randint(24, 34) * (3 + fast) // 3); ask_bus(c.new())
def ask_more():                         # the same loops with something else in them
    k, l = rnd.choice([0, 1, 2, 3, 3, 4, 4, 4]), c.new(); c.width(0, 1); c.a16(0x9c, 0x30); c.a16(0x9c, 0x32); c.width(1, 1)
    def slow(n): c(0xc2, 0x20, *[0x1c, 0x30, 0] * n, 0xe2, 0x20)
    if k < 2:                           # until its answer changes in the middle
        c.label(l); c.a16(0xad, 0x4212); c(0x29, 0x40, 0xeb, *[0x1c, 0x30, 0] * rnd.randint(0, 7)); c.a16(0xad, 0x4212); c(0x29, 0x40, 0xc2, 0x20, 0xc9, *rnd.choice([(0x40, 0), (0, 0x40)]), 0xe2, 0x20); c.rel(0xd0, l); return
    port = rnd.choice([0x2140, 0x2143])
    if k < 4:                           # or something else, which is asked in the same round
        if rnd.random() < .8: put(0x420c, 0xff)
        if chip and k == 2: port = 0x6001; put(0x6003, 0); put(0x6001, rnd.randint(1, 255))
        elif chip: port = 0x6000; put(0x6003, rnd.choice([0, 128])); put(0x6001, rnd.randint(1, 255))
        c.a16(0xad, port); c.a24(0x8f, SHOWN); c.label(l)
        t = rnd.random(); top = t < .7; line = t < .3   # one bit of it alone: then nothing remembers what the bus filled in
        def over(no, yes, to): c.a24(0xaf, 0x4212) if line else c.a16(0xad if top else 0x2c, 0x4212); c(*[0x29, 0x40 if line else 0x80] * top); c.rel(yes if top else no, to)
        if rnd.random() < .7: over(0x30, 0xd0, 'k%d' % l); slow(rnd.randint(0, 5)); c.a16(0xad, port); c.a16(0xcd, SHOWN); c.rel(0xf0, l)
        else: c.a16(0xad, port); c.a16(0xcd, SHOWN); c.rel(0xd0, 'k%d' % l); slow(rnd.randint(0, 5)); over(0x10, 0xf0, l)
        c.label('k%d' % l); return
    if chip: put(0x6003, 1); put(0x6001, rnd.randint(20, 255))          # nearly half a line, and an interrupt just before the question
    c.label(l); n = rnd.randint(7, 8 + fast)
    if rnd.random() < .7: c.a16(0xae, 0x4212); slow(n); c(0x8a); c.rel(0x10, l)     # A is still the answer before, for so long
    else: slow(n); c.a16(0xad, 0x4212); c.rel(rnd.choice([0x10, 0x30]), l)
def edge():                             # 2133 goes off in the last clocks of line 224 or the first ones of 225: there the blank begins 2 clocks later
    l = c.new(); c.width(1, c.x); put(0x2133, 4)
    c.label('e%d' % l); c.a16(0xad, 0x213f); c.a16(0xad, 0x2137); c.a16(0xad, 0x213d); c(0xc9, 224); c.rel(0xd0, 'e%d' % l)
    c.label(l); c.a16(0x2c, 0x4212); c.rel(0x50, l); t = rnd.randint(130, 220)
    while t > 0: op, n = rnd.choice([((0xea,), 14), ((0xeb,), 20), ((0xa9, 0), 16)]); c(*op); t -= n
    c.a16(0x9c, 0x2133); c(*[0x1a] * 40)
def ask_bus(l):                         # or until the bits that the bus fills are others: after a byte of HDMA, also in a cycle without one
    if rnd.random() < .7: c.width(1, 1); c(0xa2, 0x20); c.label(l); c.a16(0x3c, 0x41f0)
    else: c.label(l); c.a16(0x2c, 0x4210)
    c.rel(0x30, 'o%d' % l); c.rel(0x70, l); c.label('o%d' % l)
def ask_both(l):                        # a byte of HDMA ends it, or the sound processor; and that gets something to do right after it
    read(c, 0xad, 0x2143); c.a24(0x8f, SHOWN); c.label(l); read(c, 0xad, 0x2143); read(c, 0xcd, SHOWN); c.rel(0xd0, 'o%d' % l)
    c.a16(0x2c, 0x4210); c.rel(0x70, l); c.label('o%d' % l); read(c, 0xad, 0x2142); c(0x1a); c.a16(0x8d, 0x2141); c.label('w%d' % l); c.a16(0xcd, 0x2142); c.rel(0xd0, 'w%d' % l)
def ask_flag(l):                        # the picture is over already, and the last questions were for the sound processor, further on
    c.abs(0x4c, 'f%d' % l); c.label(l); c.a16(0xad, 0x4210); c(0xea); c.rel(0x10, l); c.abs(0x4c, 'o%d' % l)
    c.label('f%d' % l); c.a16(0x2c, 0x4212); c.rel(0x30, 'f%d' % l); c.label('g%d' % l); c.a16(0x2c, 0x4212); c.rel(0x10, 'g%d' % l)
    c.width(1, 1); c(0xa0, rnd.randint(1, 8)); c.label('p%d' % l); c.a16(0xad, 0x2140); c(0x88); c.rel(0xd0, 'p%d' % l)
    c(0xa9, 0x42); c.abs(0x4c, l); c.label('o%d' % l)           # what it reads as long as there is nothing
def ask_memory():                       # until an interrupt has written there
    if not has_nmi and not has_irq: return ask_picture()
    a, l = SEEN_NMI if has_nmi else SEEN_IRQ, c.new()
    k = rnd.randint(0, 6)
    if rnd.random() < .4: c(0xcb)       # then the first question comes right after an interrupt
    if rnd.random() < .15:              # long rounds, up to a whole line
        c.width(0, 0); c.a16(0x9c, 0x30); c.a16(0x9c, 0x32); c(0xa9, 0, 0, 0xa2, 0, 0)
        if rnd.random() < .5:           # it asks the sound processor at both ends: so all rounds of some lines are over at once
            port = 0x2143; c.label(l); c.a16(0xad, port)     # the sign is in 2140, which changes often
            for _ in range(13): c.a16(0x1e, 0x30)
            c.a16(0xad, port); c.rel(rnd.choice([0x10, 0x30]), l)
        else:
            c.a24(0x8f, a); c.label(l)
            for _ in range(rnd.choice([5, 14, 14, 14])): c.a16(rnd.choice([0x0c, 0x1e]), 0x30)
            c.a16(0xad, a); c.rel(0xf0, l)
    elif k == 6: ask_number(l, rnd.choice([a, a, TURNED]), rnd.choice([1, 1, 2]))
    elif k == 0: c.width(c.m, c.x); read(c, 0xad, a); c.label(l); read(c, 0xcd, a); c.rel(0xf0, l)
    elif k == 1:
        op, other = rnd.choice([(0xae, 0xec), (0xac, 0xcc)])
        read(c, op, a); c.label(l); read(c, other, a); c.rel(0xf0, l)
    elif k == 5 and has_nmi and has_irq:    # the overflow flag is not yet what BIT will make it
        c.width(1, c.x); c(0x78); read(c, 0x2c, TURNED); c(rnd.choice([0xc2, 0xe2]), 0x40, 0xcb)
        c.label(l); read(c, 0x2c, TURNED); c.rel(rnd.choice([0x50, 0x70]), l); c(0x58)
    elif k == 3:
        c.width(1, c.x); c.label(l); read(c, 0x2c, TURNED); c.rel(rnd.choice([0x10, 0x30, 0x50, 0x70]), l)
    elif k == 4:
        c.width(1, c.x); c.label(l); read(c, 0xad, TURNED); c.rel(rnd.choice([0x10, 0x30]), l)
    elif k == 2:
        c.width(0, c.x); c(0xa9, 0, 0); c.a24(0x8f, a); c.label(l); read(c, 0xad, a); c.rel(0xf0, l)
    else:
        c.width(1, c.x); c(0xa9, rnd.choice([1, 0x40, 0x80, 0xff])); c.a24(0x8f, SHOWN); read(c, 0xad, a); c.a24(0x8f, SHOWN)
        c.label(l); read(c, 0xad, a); read(c, 0xcd, SHOWN); c.rel(0xf0, l)
def shut():                             # no interrupts for some lines; then they may come, one waits, and so does a loop
    if not has_irq: return ask_memory()
    l = c.new(); c.width(1, 1); c(0xa9, 35); c.a24(0x8f, LATER); c.label('u%d' % l)     # eleven times, each a little earlier in the line
    c.a24(0xaf, 0x2137); c.a24(0xaf, 0x213f); c.a24(0xaf, 0x213d); c(0x1a); c.a16(0x8d, 0x4209); c.a16(0x9c, 0x420a)
    read(c, 0xad, SEEN_IRQ); c.a24(0x8f, SHOWN); back = rnd.choice([0x28, 0x28, 0x58, 0xc2])
    if back == 0x28: c(0x08)
    c(0x78, 0xa0, 4); c.label('s%d' % l); begin_line('s%d' % l); c(0x88); c.rel(0xd0, 's%d' % l)
    c.a16(0xae, LATER); c.label('n%d' % l); c(0xca); c.rel(0xd0, 'n%d' % l)
    c(back, 4) if back == 0xc2 else c(back)
    if rnd.random() < .3: c(0xea)
    c.label(l); read(c, 0xad, SEEN_IRQ); read(c, 0xcd, SHOWN); c.rel(0xf0, l)
    c.a16(0xce, LATER); c.a16(0xad, LATER); c(0xc9, 24); c.rel(0xf0, 'z%d' % l); c.abs(0x4c, 'u%d' % l); c.label('z%d' % l)
def moment():                           # they may come only for a moment in each round
    if not has_irq: return ask_memory()
    l = c.new(); c.width(1, c.x); read(c, 0xad, SEEN_IRQ); c.a24(0x8f, SHOWN); c(0x78); c.label(l)
    k, port = rnd.randint(1, 5), rnd.choice([0x2140, 0x2142, 0x2142] + [0x6007] * 9 * chip)
    if k != 2: read(c, 0xad, port)
    c(0x58, *[0xea] * rnd.randint(0, 2), 0x78)
    if k != 1: read(c, 0xad, port)
    read(c, 0xad, SEEN_IRQ); read(c, 0xcd, SHOWN); c.rel(0xf0, l); c(0x58)
def wai():
    if not has_nmi and not has_irq: return ask_once()
    a = rnd.choice([SEEN_NMI, 0x2140, 0x2140]) if has_nmi else 0x2140
    if has_irq and rnd.random() < .6:       # one that is not allowed waits, and ends it at once
        l = c.new(); c.width(1, c.x)
        c(0x78); read(c, 0xad, a); c.label(l); rare = rnd.random() < .5
        c(0xe2, 8, 0xcb, 0xc2, 8, *[0xad, 0x1a, 0] * rnd.randint(0, 9)) if rare else c(0xcb)    # the assembly does no decimal numbers
        if rnd.random() < .3: c(0xea)
        read(c, 0xcd, a); c.rel(0xf0, l); c(0x58)
    else:
        if rnd.random() < .2: c(0x78)
        c(0xcb, 0x58)
def math():
    c.width(rnd.choice([1, 1, 0]), c.x)
    if rnd.random() < .5:
        if c.m: c(0xa9, rnd.randint(0, 255)); c.a16(0x8d, 0x4202); c(0xa9, rnd.randint(0, 255)); c.a16(rnd.choice([0x8d, 0x8d, 0x8d, 0x9c]), 0x4203)
        else: c(0xa9, rnd.randint(0, 255), rnd.randint(0, 255)); c.a16(0x8d, 0x4202)
        need, ports = 8, (0x4216, 0x4217, 0x4214)
    else:
        w = c.m; c.width(0, c.x); c(0xa9, rnd.randint(0, 255), rnd.randint(0, 255)); c.a16(0x8d, 0x4204)
        c.width(1, c.x); c(0xa9, rnd.choice([0, 1, 3, 10, rnd.randint(0, 255)]))
        c.a24(0x8f, 0x4206) if rnd.random() < .3 else c.a16(0x8d, 0x4206)
        need, ports = 16, (0x4214, 0x4215, 0x4216, 0x4217)
    n = need - 4 + rnd.randint(-4, 3)
    if n > 4 and rnd.random() < .3:     # a port of the sound processor in between
        c.a16(rnd.choice([0xad, 0x8d, 0x2c]), 0x2141 if c.m else 0x2142); n -= 5 - c.m
    while n > 0: n -= simple(True)
    p = rnd.choice(ports)
    c.a24(0xaf, p) if rnd.random() < .2 else c.a16(rnd.choice([0xad, 0xad, 0xad, 0x6d, 0xcd]), p)
def simple(short=False):                # one simple instruction; gives how many cycles, about
    k = 5 if short and rnd.random() < .2 else rnd.randint(0, 12)
    if k < 4: c(0xea); return 2
    if k == 4: c(0xeb); return 3
    if k == 5: c.width(rnd.randint(0, 1), c.x); return 3
    if k == 6: c(rnd.choice([0x18, 0x38, 0xb8, 0x1a, 0x3a, 0x0a, 0x4a])); return 2
    if k == 7: c.ia(rnd.choice([0x09, 0x29, 0x49, 0x69, 0x89, 0xc9, 0xe9]), rnd.randint(0, 65535)); return 3 - c.m
    if k == 8: c.ix(rnd.choice([0xe0, 0xc0, 0xa0, 0xa2]), rnd.randint(0, 65535)); return 3 - c.x
    if short and more.random() < .25:   # one that writes, too
        k = more.randint(0, 5)
        if k == 5: c(0x48, 0x68); return 9 - 2 * c.m
        c(more.choice([0x85, 0x64, 0x84, 0x86]), more.randint(0xd0, 0xdc)) if k else c(more.choice([0x9b, 0xbb])); return 3 if k else 2
    if k == 9: c(rnd.choice([0x05, 0x25, 0x45, 0x65, 0xa5, 0xc5, 0xe5, 0x24, 0xa6, 0xc4]), rnd.randint(0, 200)); return 3
    if k == 10: c.a16(rnd.choice([0x0d, 0x2d, 0x4d, 0x6d, 0xad, 0xcd, 0xed, 0x2c, 0xae, 0xcc]), rnd.randint(0, 0x1ffe)); return 4
    if k == 11: c(rnd.choice([0xaa, 0xa8, 0x8a, 0x98, 0xe8, 0xc8, 0xca, 0x88])); return 2
    if short: return 0
    c.rel(rnd.choice(list(BRANCH.values()) + [0x80]), 'x%d' % len(c.b)); c(0xea); c.label('x%d' % (len(c.b) - 3)); return 2
def many():                             # some lines long
    l = c.new(); c.width(c.m, 1); m = c.m
    c(0xa0, rnd.randint(20, 200)); c.label(l)
    c(0x5a)
    for _ in range(rnd.randint(1, 12)): simple()
    c.width(m, 1); c(0x7a); c(0x88); c.rel(0xd0, l)
def move():
    c.width(0, 0); c(0x8b); c(0xa9, rnd.randint(0, 255), rnd.randint(0, 5))
    c(0xa2, rnd.randint(0, 255), 0x80 | rnd.randint(1, 100)); c(0xa0, rnd.randint(0, 255), 0x90 | rnd.randint(0, 15))
    c(rnd.choice([0x54, 0x44]), 0x7e, rnd.choice([0x00, 0x80]))
    c(0xab)
def dma():
    c.width(1, 0)
    c.a16(0x9c, 0x2181); c.a16(0x9c, 0x2182); c(0xa9, 1); c.a16(0x8d, 0x2183)
    how, port = rnd.choice([(0, 0x22), (1, 0x22), (8, 0x22), (0, 0x80), (1, 0x80), (8, 0x80), (0, 0x18), (1, 0x18), (1, 0x18), (1, 0x18), (8, 0x18)])
    steps = (how, port) == (1, 0x18) and more.random() < .4     # words with another step, in a dark picture
    if steps:
        c(0xa9, more.choice([0, 1, 0x81, 0x82, 0x84])); c.a16(0x8d, 0x2115); c(0xa9, 0x80); c.a16(0x8d, 0x2100)
    c(0xa9, how); c.a16(0x8d, 0x4370); c(0xa9, port); c.a16(0x8d, 0x4371)
    c(0xa2, rnd.randint(0, 255), 0x80); c.a16(0x8e, 0x4372); c(0xa9, 0); c.a16(0x8d, 0x4374)
    n = rnd.choice([1, 30, 700, 6000]); c(0xa2, n, n >> 8); c.a16(0x8e, 0x4375); c(0xa9, 0x80)
    if rnd.random() < .4:               # another channel before it, and this one reads where nothing is: it gets the last byte
        c(0xa2, 0, 0x50); c.a16(0x8e, 0x4372); c(0xa9, 0x80); c.a16(0x8d, 0x4371); c.a16(0x9c, 0x4370)
        c(0xa9, rnd.choice([0, 1, 8, 16, 17])); c.a16(0x8d, 0x4360); c(0xa9, rnd.choice([0x22, 0x18])); c.a16(0x8d, 0x4361)
        c(0xa2, rnd.randint(0, 255), 0x81); c.a16(0x8e, 0x4362); c.a16(0x9c, 0x4364); c(0xa2, rnd.randint(1, 200), 0); c.a16(0x8e, 0x4365); c(0xa9, 0xc0)
    c.a16(0x8d, 0x420b)
    if steps: c(0xa9, 0x80); c.a16(0x8d, 0x2115); c(0xa9, 15); c.a16(0x8d, 0x2100)
def last_line():                        # an interrupt at a clock that the last line does not have: it comes in line 0
    c.width(1, c.x); rnd.randint(340, 511); l = c.new()
    c(0xa9, 339 & 255); c.a16(0x8d, 0x4207); c(0xa9, 1); c.a16(0x8d, 0x4208); c.a16(0x8d, 0x420a); c(0xa9, 5); c.a16(0x8d, 0x4209)
    read(c, 0xad, SEEN_IRQ); c.a24(0x8f, SHOWN); c.label(l); read(c, 0xad, SEEN_IRQ); read(c, 0xcd, SHOWN); c.rel(0xf0, l)
def switch():                           # when something happens changes
    c.width(1, c.x)
    if mode & 0x30 == 0x30 and rnd.random() < .3: return last_line()
    k = rnd.randint(0, 6)
    if k == 0: x = dot(); c(0xa9, x); c.a16(0x8d, 0x4207); c(0xa9, x >> 8); c.a16(0x8d, 0x4208)
    elif k == 1: v = rnd.randint(0, 220) if rnd.random() < .7 else rnd.randint(257, 261); c(0xa9, v); c.a16(0x8d, 0x4209); c(0xa9, v >> 8); c.a16(0x8d, 0x420a)
    elif k == 2: c(0xa9, hdma if rnd.random() < .7 else rnd.randint(0, 127)); c.a16(0x8d, 0x420c)
    elif k == 3: c(0xa9, rnd.choice([0, 0, 4]) | (far.randint(0, 1) if wide else 0)); c.a16(0x8d, 0x2133)
    elif k == 4: c(0xa9, rnd.randint(0, 1)); c.a16(0x8d, 0x420d)
    elif k == 5: c.a16(0x9c, 0x420c); [simple() for _ in range(rnd.randint(0, 20))]; c.width(1, c.x); c(0xa9, hdma); c.a16(0x8d, 0x420c)
    else: c(0xa9, mode); c.a16(0x8d, 0x4200)

def begin_line(l):
    c.label('v' + l); c.a16(0x2c, 0x4212); c.rel(0x50, 'v' + l); c.label('w' + l); c.a16(0x2c, 0x4212); c.rel(0x70, 'w' + l)
def aim():                              # HDMA goes on near its place in the line
    c.width(1, 1); l = c.new()
    c.a16(0x9c, 0x420c); c(0xa9, rnd.randint(1, 127) if rnd.random() < .5 else hdma); begin_line(str(l))
    c(0xa2, rnd.randint(25, 28) if rnd.random() < .5 else rnd.randint(29, 34)); c.label(l); c(0xca); c.rel(0xd0, l)
    c(*[0xea] * rnd.randint(0, 3)); c.a16(0x8d, 0x420c)
def across():                           # HDMA falls into stores and pointers, too, with registers of both widths
    c.width(1, 1); c(0xa9, 0x60); c(0x85, 0x70); c(0x64, 0x71); c(0xa9, 0x7e); c(0x85, 0x72); c(0xa9, hdma); c.a16(0x8d, 0x420c)
    for _ in range(rnd.randint(60, 200)):
        k, at = rnd.randint(0, 9), rnd.randint(0x60, 0x6e)
        if k < 2: c(rnd.choice([0xa7, 0xb7]), 0x70)
        elif k < 4: c(rnd.choice([0x84, 0x85, 0x86, 0x64, 0x64]), at)
        elif k < 6: c.a16(rnd.choice([0x8c, 0x8d, 0x8e, 0x9c, 0x9c]), at)
        elif k == 6: c.width(rnd.randint(0, 1), rnd.randint(0, 1))
        else: simple()
def dot():                              # HDMA comes at 278; but not in every line there: the loops of aim() would not see the end of a line
    if mode & 0x30 != 0x10 and rnd.random() < .5: return rnd.randint(262, 300) if rnd.random() < .7 else rnd.randint(340, 511)
    return rnd.randint(0, 255)

# ---- the chip of test/chip.c
def put(a, v): c.width(1, c.x); c(0xa9, v); c.a16(0x8d, a)
views = rnd.random() < .4 if chip else 0     # 6004 makes the ready maps void: not in these programs
RAM_SUBS = {0x2140: 0x1500, 0x2143: 0x1504, 0x4212: 0x1508, SEEN_NMI: 0x150c, SEEN_IRQ: 0x1510}
def ask_far():                          # a loop with a subroutine in memory of another speed
    l = c.new(); c.width(1, c.x)
    a = far.choice([0x2140, 0x2143, 0x4212, 0x4212] + [SEEN_NMI] * 3 * has_nmi + [SEEN_IRQ] * 2 * has_irq)
    def call():
        if far.random() < .4: c.a24(0x22, RAM_SUBS[a]); return
        s = 'far%d' % c.new(); c.abs(0x22, s); c(far.choice([0, 0x80])); later_far.append((s, a, far.randint(0, 3)))
    if a == 0x4212: c.label(l); call(); c.rel(far.choice([0x10, 0x30]), l); return
    c.a16(0xad, a); c.a24(0x8f, SHOWN); c.label(l); c(*[0xea] * far.randint(0, 6)); call(); c(*[0xea] * far.randint(0, 6)); c.a16(0xcd, SHOWN)
    if a == 0x2143 and far.random() < .8: c(0xea); return       # that one is slow: only ask some times
    c.rel(0xf0, l)
def put16(a, v): c.width(0, c.x); c(0xa9, v, v >> 8); c.a16(0x8d, a)
def odd():                              # registers in ways that few games use them
    k = far.randint(0, 13)
    if k == 0: put16(0x420b, hdma << 8)
    elif k == 1: put16(0x4200, mode | far.choice([0xff, 0x7f, 0x80, 0]) << 8)
    elif k == 2: put16(0x4207, far.randint(0, 511))
    elif k == 3: put16(0x4209, far.randint(0, 270))
    elif k == 4: put16(0x420c, hdma | far.randint(0, 1) << 8)
    elif k == 5: put(0x4201, far.choice([0x7f, 0xff, 0xff])); c.a24(0xaf, 0x213c); c.a24(0x8f, 0x1c); c.a24(0xaf, 0x213d); c.a24(0x8f, 0x1d)
    elif k == 6: c.width(0, c.x); c.a16(0xad, far.choice([0x4210, 0x4211, 0x4212, 0x4213, 0x4218, 0x213c, 0x213e, 0x2138, 0x2139, 0x4214, 0x4216, 0x2134, 0x2136, 0x213a]))
    elif k == 7: put(0x2100, far.choice([0x80, 0x0f, 0x0f, 0x07]))
    elif k == 8: put16(0x2102, far.randint(0, 65535)); put16(0x2104, far.randint(0, 65535))
    elif k == 9: put16(0x2116, far.randint(0, 65535)); put16(0x2118, far.randint(0, 65535))
    elif k == 10: put(0x4200, far.choice([0, mode, mode ^ 0x80 if has_nmi and not has_irq else mode])); put(0x4200, mode)
    elif k == 11:
        c.width(1, c.x)
        for _ in range(far.randint(1, 30)): c.a16(0x8d, far.choice([0x210d, 0x210e, 0x2121, 0x2122, 0x211b, 0x211c, 0x2126, 0x2132, 0x2100 + far.randint(0x23, 0x2f)]))
    elif k == 12: c.width(1, c.x); c.a16(far.choice([0x0e, 0xee, 0x0c]), far.choice([0x4202, 0x420c, 0x4207, 0x2126, 0x4302, 0x4214]))
    else: put16(0x4206, far.randint(0, 65535)); c(*[0xea] * far.randint(0, 9)); c.a16(0xad, 0x4216)
def dmas():                             # one to three at once, in all ways, also back into memory
    c.width(1, 0); on = 0
    c.a16(0x9c, 0x2181); c.a16(0x9c, 0x2182); c(0xa9, 1); c.a16(0x8d, 0x2183)
    for i in far.sample(range(8), far.choice([1, 1, 2, 3])):
        r = 0x4300 + i * 16; on |= 1 << i; back = far.random() < .25
        if back: how, port = far.choice([(0x80, 0x39), (0x81, 0x39), (0x88, 0x3b), (0x80, 0x38), (0x80, 0x42), (0x81, 0x40)]); a, bank = 0x2000 + far.randint(0, 0xf00), 0x7e
        else:
            how, port = far.choice([(0, 0x18), (1, 0x18), (1, 0x18), (2, 0x22), (0, 0x22), (0, 4), (8, 0x22), (9, 0x18), (0x11, 0x18), (3, 0x0d), (4, 0x23), (2, 0x21), (0, 0x80), (2, 0x80)])
            a, bank = far.choice([(0x8000 + far.randint(0, 0x7000), 0), (0x8000 + far.randint(0, 0x7000), 0x80), (0x1ff0 + far.randint(0, 99), 0x7e if port != 0x80 else 0x81), (0xff00 + far.randint(0, 255), 1)])
        c(0xa2, how, port); c.a16(0x8e, r); c(0xa2, a, a >> 8); c.a16(0x8e, r + 2); c(0xa9, bank); c.a16(0x8d, r + 4)
        k = far.choice([1, 2, 7, 100, 700, 3000]); k = min(k, 0x700) if back else k; c(0xa2, k, k >> 8); c.a16(0x8e, r + 5)
    if far.random() < .3: c.width(0, 0); c(0xa9, on, hdma)
    else: c(0xa9, on)
    c.a16(0x8d, 0x420b)

def chip_does():
    v = rnd.randint(0, 127) | (128 if rnd.random() < .3 else 0)
    if views:
        v = v & ~32 | 64
        if rnd.random() < .4: put(0x420d, rnd.randint(0, 1))
    put(0x6003, v & ~8 if rnd.random() < .5 else v)
    if views and rnd.random() < .5: chip_code()                 # at the speed of now, also if the map was ready before
def chip_task():
    k, at = rnd.randint(0, 5), rnd.randint(0, 0x1ffd)
    if k == 1:                          # until the result is there: in the memory, where nobody asks the chip
        put(0x6005, at); put(0x6006, at >> 8)
        put(0x6003, rnd.randint(0, 31) | 64 if views else rnd.randint(0, 127)); c.a24(0xaf, 0x700001 + at); c.a24(0x8f, SHOWN); put(0x6001, rnd.randint(0, 200))
        l = c.new(); c.label(l); c.a24(0xaf, 0x700001 + at); read(c, 0xcd, SHOWN); c.rel(0xf0, l); return
    if k == 2: c(0x78); put(0x6003, rnd.randint(0, 31) | 65 if views else rnd.randint(0, 63) | 1)
    put(0x6001, rnd.randint(0, 255))
    if k in (0, 4):                     # until it is over, and perhaps the loop does something else, too
        c.width(rnd.choice([1, 1, 0]), c.x); l, a = c.new(), 0x6000 if c.m else rnd.choice([0x6007, 0x6007, 0x5fff])
        q = rnd.randint(0, 10)
        if q > 8: c.label(l); read(c, 0xad, a); c.ia(0x29, 0x80 if c.m else 0x8000 if a == 0x6007 else 0x4000); c.rel(0xd0, l); return
        c.label(l)
        if q > 6 and c.m:                   # or until the sound processor has said something
            read(c, 0xad, 0x2140); c.a24(0x8f, SHOWN); c.label('q%d' % l); read(c, 0xad, 0x2140); read(c, 0xcd, SHOWN); c.rel(0xd0, 'e%d' % l); read(c, 0x2c, 0x6000); c.rel(0x30, 'q%d' % l); c.label('e%d' % l); return
        if q == 6: read(c, rnd.choice([0x2c, 0xad]), a); c.rel(0x10, 'e%d' % l); c(0xea); c.rel(0x80, l); c.label('e%d' % l); return
        if q == 5: read(c, 0xad, 0x2142)
        read(c, rnd.choice([0x2c, 0xad]), a)
        if q == 4: c(0x08, 0x28)
        if q == 3 and not c.m: c(0x29, 0, 0x80)
        c.rel(0x30, l)
    elif k == 2: c(0xcb); c.a24(0xaf, 0x6002) if rnd.random() < .3 else 0; c(0x58)
    elif k == 3:
        for _ in range(rnd.randint(0, 40)): simple()
        c.a24(0xaf, 0x6000)
def chip_look():
    c.width(rnd.randint(0, 1), c.x); read(c, 0xad, rnd.choice([0x6000, 0x6001, 0x6001, 0x6002, 0x6005]))
def chip_code():                        # the program there changes below its own feet
    if not views or rnd.random() < .1: put(0x6004, rnd.randint(2, 7))
    c.width(1, c.x); c.a24(0x22, rnd.choice([0x088100, 0x888100]))
def chip_own_code():
    put(0x6810, 0xe8); put(0x6811, rnd.choice([0xea, 0x1a, 0xc8])); put(0x6812, 0x60); c.a16(0x20, 0x6810)
def chip_memory():
    c.width(rnd.randint(0, 1), rnd.randint(0, 1)); k = rnd.randint(0, 5)
    if k == 0: c.a24(rnd.choice([0xaf, 0x8f, 0xcf, 0x6f]), rnd.choice([0x046000, 0x056000, 0x846000, 0x856000, 0x700000, 0x400000]) + rnd.randint(0, 0x1fff))
    elif k == 1: c.a16(rnd.choice([0xee, 0xce, 0x0c, 0x0e, 0x8d, 0x9c, 0xad]), rnd.choice([0x67ff, 0x6800, 0x6abc, 0x6fff, 0x7bfe]))
    elif k == 2: c.ix(0xa2, rnd.randint(0, 255)); c.a16(rnd.choice([0xbd, 0x9d, 0xfe]), rnd.choice([0x6800, 0x6e01, 0x7400]))
    elif k == 3: c.a16(rnd.choice([0xee, 0xce, 0x4e]), rnd.choice([0x6001, 0x6001 if views else 0x6004, 0x6005]))
    elif k == 4: c.a16(rnd.choice([0x8d, 0x9c]), rnd.choice([0x6001, 0x6005] if views else [0x6003, 0x6004, 0x6001]))
    else: c.ix(0xa2, rnd.randint(0, 100)); c(0xbf, rnd.randint(0, 255), 0x7f, rnd.choice([4, 5, 0x84, 8, 7, 0x40, 0x41]))
def chip_move():                        # MVN and MVP to the chip, and from it
    c.width(0, 0); c(0x8b); to, y, n = rnd.choice([(0, 0x6880, 40), (0x80, 0x6fe0, 40), (5, 0x6100, 90), (0x84, 0x7fd0, 60), (0x40, 0x0180, 90), (0, 0x6001, 0), (0x80, 0x6001, 0), (0, 0x5ffc, 5), (0, 0x2122, 1)])
    src, x = rnd.choice([(0, 0x9000), (0x80, 0xa000), (0x7e, 0x4000), (0x7e, 0x5f80), (0x7f, 0x1000), (0, 0x6900), (8, 0x8100)])
    n = rnd.randint(0, n); x += rnd.randint(50, 200); c(0xa9, n, 0, 0xa2, x, x >> 8, 0xa0, y, y >> 8, rnd.choice([0x54, 0x54, 0x44]), to, src, 0xab)
def chip_copy():
    c.width(1, 0); i = rnd.choice([4, 5]) << 4
    how, port = rnd.choice([(0, 0x22), (8, 0x22), (0x10, 0x80), (0, 0x80), (1, 0x18), (1, 0x18), (0x80, 0x80), (0x81, 0x39), (0x88, 0x3b)])
    bank, a = rnd.choice([(0, 0x6800), (0, 0x6001), (0, 0x7000), (4, 0x6100), (5, 0x6100), (0x40, 0x1ff0), (8, 0x8100), (0x41, 0x7f00), (0, 0x9000)])
    if how & 0x80 and a >= 0x8000: bank, a = 0, 0x6800
    if port in (0x80,): c.a16(0x9c, 0x2181); c.a16(0x9c, 0x2182); c(0xa9, 1); c.a16(0x8d, 0x2183)
    put(0x4300 + i, how); put(0x4301 + i, port); c(0xa2, a, a >> 8); c.a16(0x8e, 0x4302 + i); put(0x4304 + i, bank)
    n = rnd.choice([1, 2, 5, 200, 900, 5000]); n = min(n, 0x700) if how & 0x80 else n
    c(0xa2, n, n >> 8); c.a16(0x8e, 0x4305 + i); put(0x420b, 1 << (i >> 4))

# ---- the beginning
c(0x78, 0x18, 0xfb); c.width(0, 0); c(0xa2, 0xff, 0x1f, 0x9a); c(0xa9, 0, 0, 0x5b)
c(0xa9, 0, 0); [c.a16(0x8d, a) for a in range(0, 0x20, 2)]; c.a24(0x8f, WHERE)
c.width(1, 0)
spc = sound()
c.label('ready'); c.a16(0xad, 0x2140); c(0xc9, 0xaa); c.rel(0xd0, 'ready')
c(0xa9, 1); c.a16(0x8d, 0x2141); c.a16(0x9c, 0x2142); c(0xa9, 2); c.a16(0x8d, 0x2143); c(0xa9, 0xcc); c.a16(0x8d, 0x2140)
c.label('heard'); c.a16(0xcd, 0x2140); c.rel(0xd0, 'heard')
c(0xa2, 0, 0); c.label('send')
c.abs(0xbd, 'spc'); c.a16(0x8d, 0x2141); c(0x8a); c.a16(0x8d, 0x2140)
c.label('got'); c.a16(0xcd, 0x2140); c.rel(0xd0, 'got')
c(0xe8, 0xe0, len(spc), 0); c.rel(0xd0, 'send')
c.a16(0x9c, 0x2141); c.a16(0x9c, 0x2142); c(0xa9, 2); c.a16(0x8d, 0x2143); c(0x8a, 0x1a); c(0xd0, 1, 0x1a); c.a16(0x8d, 0x2140)

first = dot()
hdma = rnd.choice([0, 1, 3, 0x0f, 0x7f, rnd.randint(0, 127)])
eight = rnd.random() < (.4 if blanks else .15)              # so much HDMA that it goes on over the end of the line
if ends: eight = True
if eight: hdma = 0xff
tables = []
for i in range(7 + eight):
    port = rnd.choice([0x0d, 0x0f, 0x11, 0x21, 0x22, 0x26, 0x32, 0x05, 0x40, 0x31, 0x33][:8 if blanks else 11])
    k = 0 if port == 0x40 else rnd.randint(3 * eight, 4); indirect = rnd.random() < .3
    unit = [1, 2, 2, 4, 4][k]
    t = bytearray(); left = 230
    if rnd.random() < .2: left = rnd.randint(1, 60)
    while left > 0:
        n = rnd.randint(1, 100); every = rnd.random() < .5
        t.append(n | (128 if every else 0)); left -= n
        t += bytes([rnd.randint(0, 255), 0x80 | rnd.randint(0, 0x7e)]) if indirect else bytes(rnd.randint(0, 255) for _ in range(unit * (n if every else 1)))
    t.append(0)
    if ends and i:                      # each line asks for new addresses, so that HDMA is not over before line 225
        k, indirect, t = 4, 1, b''.join(bytes([1, rnd.randint(0, 255), 0x80 | rnd.randint(0, 0x7e)]) for _ in range(226)) + b'\0'
    elif ends: port, k, indirect, t = 0x33, 0, 0, [100, 4, 100, 4, 24, 4, 1, 0, 0]
    tables.append(t)
    c(0xa9, k | (0x40 if indirect else 0)); c.a16(0x8d, 0x4300 + i * 16)
    c(0xa9, port); c.a16(0x8d, 0x4301 + i * 16)
    c.abs(0xa2, 't%d' % i); c.a16(0x8e, 0x4302 + i * 16); c(0xa9, 0x80); c.a16(0x8d, 0x4304 + i * 16); c.a16(0x8d, 0x4307 + i * 16)
if chip and not eight and not blanks:   # a table in the chip
    put(0x4360, rnd.choice([0, 0x10, 1])); put(0x4361, rnd.choice([0x21, 0x26, 0x32])); c(0xa2, 0, 0x70); c.a16(0x8e, 0x4362); put(0x4364, rnd.choice([0, 0x80]))
if chip: put(0x6003, rnd.randint(0, 7)); put(0x6001, 200)
if wide:                                # the subroutines of ask_far() in WRAM
    c.width(1, 0)
    for a, at in RAM_SUBS.items():
        for i, b in enumerate((0xad, a & 255, a >> 8, 0x6b)): c(0xa9, b); c.a24(0x8f, at + i)
for a, v in ((0x2100, 15), (0x2115, rnd.choice([0x80, 0x80, 0])), (0x2105, rnd.randint(0, 7)), (0x212c, 0x1f), (0x210b, 0x11), (0x4207, first & 255), (0x4208, first >> 8), (0x4209, rnd.randint(0, 220)),
             (0x420a, 0), (0x420d, rnd.randint(0, 1)), (0x420c, hdma), (0x4200, mode)):
    c(0xa9, v); c.a16(0x8d, a)
c.width(0, 0); c(0xa9, page, page >> 8, 0x5b); c.width(1, 1); c(0x58)
if fast: c(0x5c, len(c.b) + 4, (0x8000 + len(c.b) + 4) >> 8, 0x80)
c.label('again')
if fast: c(0x4b, 0xab)
pieces = [talk] * 5 + [ask_once] * 5 + [ask_round] * 4 + [ask_picture] * 4 + [ask_memory] * 5 + [shut] * 2 + [moment] * 2 + [wai] * 4 + [math] * 6 + [many] * 5 + [move, many if eight else dma] + [switch] * 5 + [aim] * 2 + [across] * 4
if ends: pieces += [ask_memory] * 60
if blanks: pieces += [ask_blank] * 90 + [edge] * 6
if chip: pieces += [chip_does] * 7 + [chip_task] * 15 + [chip_look] * 5 + [chip_code] * 4 + [chip_own_code] * 2 + [chip_memory] * 9 + [chip_move] * 5 + [chip_copy] * 4
if wide: pieces += [ask_far] * 14 + [odd] * 10 + [dmas] * 5 * (not eight)
for _ in range(rnd.randint(30, 90)):
    if rnd.random() < .5: c.width(rnd.randint(0, 1), rnd.randint(0, 1))
    if rnd.random() < .2: c(0xea, 0xea)
    rnd.choice(pieces)(); note(c)
c.width(1, 1); c.abs(0x4c, 'again')
for s, port in later:
    c.label(s); c.a16(0xad, port); c(0x60)
for s, a, n in later_far:
    c.label(s); c(*[0xea] * n); c.a16(0xad, a); c(*[0xb8] * n); c(0x6b)
c.label('nmi')
def handler(seen, flag, turn):          # turn: which bits of TURNED
    c(0xc2, 0x30, 0x48)
    if blanks: c(0x18); c.a24(0x6f, 0x7e0024); c.a24(0x8f, 0x7e0024); c(0xa3, 3); c.a24(0x4f, 0x7e0026); c.a24(0x8f, 0x7e0026)       # A and P
    c.a24(0xaf, seen); c(0x1a); c.a24(0x8f, seen); c(0xe2, 0x20); c.a24(0xaf, TURNED); c(0x49, turn); c.a24(0x8f, TURNED)
    if chip and flag == 0x4211: c.a24(0xaf, 0x6002)
    c.a24(0xaf, flag); c(0xc2, 0x20, 0x68, 0x40)
handler(SEEN_NMI, 0x4210, 0x40 if has_irq else 0xc1)
c.label('irq'); handler(SEEN_IRQ, 0x4211, 0xc1)
if chip: c.label('own'); handler(SEEN_IRQ, 0x4211, 0x41)
c.label('spc'); c(*spc)
for i, t in enumerate(tables):
    c.label('t%d' % i); c(*t)
code = c.done()
assert len(code) < 0x7f00
rom = bytearray(rnd.randbytes(0x10000)); rom[:len(code)] = code
rom[0x7fb0:0x8000] = bytes(0x50)
rom[0x7fc0:0x7fd5] = b'RANDOM PROGRAM       '
rom[0x7fd5:0x7fe0] = bytes([0x30, 0, 6, 0, 1, 0, 0, 255, 255, 0, 0])
def vector(at, l): rom[at], rom[at + 1] = c.labels[l] & 255, c.labels[l] >> 8
if chip:                                # the header names a chip; the part of the program that it moves
    rom += rnd.randbytes(0x30000)
    rom[0x7fd6:0x7fd8] = bytes([0x35, 8])
    for i in range(1, 8):               # at the same place of each: name another one, go on there, come back
        rom[i * 0x8000 + 0x100:i * 0x8000 + 0x10b] = bytes([0xa9, rnd.randint(1, 7), 0x8f, 0x04, 0x60, 0x00, rnd.choice([0xe8, 0xca, 0x1a, 0xc8]), rnd.choice([0xea, 0x1a, 0xeb]), 0x0a, 0x6b, 0x6b])
    vector(0x7fe0, 'own')
vector(0x7fea, 'nmi'); vector(0x7fee, 'irq'); vector(0x7ffa, 'nmi'); vector(0x7ffe, 'irq')
rom[0x7ffc:0x7ffe] = b'\x00\x80'
if wide and far.random() < .3: rom[0x7fd9] = 2          # a cartridge for 50 Hz
total = sum(rom) & 0xffff
rom[0x7fdc:0x7fe0] = bytes([~total & 255, ~total >> 8 & 255, total & 255, total >> 8])
open(sys.argv[2], 'wb').write(rom)
