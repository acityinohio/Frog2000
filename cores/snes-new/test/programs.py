#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""programs.py SEED FILE: writes a small random program for the Super NES, for test/programs.sh.

It does what the shortcuts of cpu_mips.h look for, in random order, for ever: loops that ask a port or a place in memory
until the sound processor or an interrupt changes it, WAI with and without interrupts, multiplications and divisions
with too few and enough instructions behind them, block moves, DMA, HDMA in the middle of simple instructions, and
writes to the registers that change when things happen.  After each piece it notes in WRAM what the registers were and
where the beam was, so one clock too many or too few is seen.

Written from the instruction tables of the W65C816S data sheet and of the SPC700 (SNESdev Wiki), and the register list
of the same wiki.  No source of an emulator was read for it.
"""
import random, sys

rnd = random.Random(int(sys.argv[1]))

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

NOTES, SEEN_NMI, SEEN_IRQ, WHERE, SHOWN, TURNED = 0x4000, 0x10, 0x12, 0x14, 0x18, 0x1e
has_nmi = rnd.random() < .7
has_irq = rnd.random() < .6
if not has_nmi and rnd.random() < .5: has_irq = True
mode = (0x80 if has_nmi else 0) | (rnd.choice([0x10, 0x20, 0x30]) if has_irq else 0) | rnd.randint(0, 1)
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
def ask_once():                         # one instruction and a branch, until a port changes
    port = rnd.choice([0x2140, 0x2140, 0x2140, 0x2144, 0x217c])
    l = c.new()
    k = rnd.randint(0, 5)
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
def ask_picture():
    l = c.new(); c.width(1, c.x)
    k = rnd.randint(0, 3)
    if k == 0 and not has_nmi:
        c.label(l); read(c, 0xad, 0x4210); c.rel(0x10, l)
    elif k == 1 and not has_nmi:
        c.label(l); c.a16(0x2c, 0x4210); c.rel(0x10, l)
    elif k == 2: c.label(l); c.a16(0x2c, 0x4212); c.rel(rnd.choice([0x50, 0x70]), l)
    else: c.label(l); read(c, 0xad, 0x4212); c.rel(rnd.choice([0x10, 0x30]), l)
def ask_memory():                       # until an interrupt has written there
    if not has_nmi and not has_irq: return ask_picture()
    a, l = SEEN_NMI if has_nmi else SEEN_IRQ, c.new()
    k = rnd.randint(0, 5)
    if rnd.random() < .4: c(0xcb)       # then the first question comes right after an interrupt
    if k == 0: c.width(c.m, c.x); read(c, 0xad, a); c.label(l); read(c, 0xcd, a); c.rel(0xf0, l)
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
def wai():
    if not has_nmi and not has_irq: return ask_once()
    a = rnd.choice([SEEN_NMI, 0x2140, 0x2140]) if has_nmi else 0x2140
    if has_irq and rnd.random() < .6:       # one that is not allowed waits, and ends it at once
        l = c.new(); c.width(1, c.x)
        c(0x78); read(c, 0xad, a); c.label(l); c(0xcb)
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
    c(0xa9, how); c.a16(0x8d, 0x4370); c(0xa9, port); c.a16(0x8d, 0x4371)
    c(0xa2, rnd.randint(0, 255), 0x80); c.a16(0x8e, 0x4372); c(0xa9, 0); c.a16(0x8d, 0x4374)
    n = rnd.choice([1, 30, 700, 6000]); c(0xa2, n, n >> 8); c.a16(0x8e, 0x4375); c(0xa9, 0x80)
    if rnd.random() < .4:               # another channel before it, and this one reads where nothing is: it gets the last byte
        c(0xa2, 0, 0x50); c.a16(0x8e, 0x4372); c(0xa9, 0x80); c.a16(0x8d, 0x4371); c.a16(0x9c, 0x4370)
        c(0xa9, rnd.choice([0, 1, 8, 16, 17])); c.a16(0x8d, 0x4360); c(0xa9, rnd.choice([0x22, 0x18])); c.a16(0x8d, 0x4361)
        c(0xa2, rnd.randint(0, 255), 0x81); c.a16(0x8e, 0x4362); c.a16(0x9c, 0x4364); c(0xa2, rnd.randint(1, 200), 0); c.a16(0x8e, 0x4365); c(0xa9, 0xc0)
    c.a16(0x8d, 0x420b)
def switch():                           # when something happens changes
    c.width(1, c.x)
    k = rnd.randint(0, 6)
    if k == 0: x = dot(); c(0xa9, x); c.a16(0x8d, 0x4207); c(0xa9, x >> 8); c.a16(0x8d, 0x4208)
    elif k == 1: c(0xa9, rnd.randint(0, 220)); c.a16(0x8d, 0x4209)
    elif k == 2: c(0xa9, hdma if rnd.random() < .7 else rnd.randint(0, 127)); c.a16(0x8d, 0x420c)
    elif k == 3: c(0xa9, rnd.choice([0, 0, 4])); c.a16(0x8d, 0x2133)
    elif k == 4: c(0xa9, rnd.randint(0, 1)); c.a16(0x8d, 0x420d)
    elif k == 5: c.a16(0x9c, 0x420c); [simple() for _ in range(rnd.randint(0, 20))]; c.width(1, c.x); c(0xa9, hdma); c.a16(0x8d, 0x420c)
    else: c(0xa9, mode); c.a16(0x8d, 0x4200)

def aim():                              # HDMA goes on near its place in the line
    c.width(1, 1); l = c.new()
    c.a16(0x9c, 0x420c); c(0xa9, rnd.randint(1, 127) if rnd.random() < .5 else hdma)
    c.label('v%d' % l); c.a16(0x2c, 0x4212); c.rel(0x50, 'v%d' % l); c.label('w%d' % l); c.a16(0x2c, 0x4212); c.rel(0x70, 'w%d' % l)
    c(0xa2, rnd.randint(25, 28) if rnd.random() < .5 else rnd.randint(29, 34)); c.label(l); c(0xca); c.rel(0xd0, l)
    c(*[0xea] * rnd.randint(0, 3)); c.a16(0x8d, 0x420c)
def dot():                              # HDMA comes at 278; but not in every line there: the loops of aim() would not see the end of a line
    return rnd.randint(0, 255) if rnd.random() < .6 or mode & 0x30 == 0x10 else rnd.randint(262, 300)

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
eight = rnd.random() < .15              # so much HDMA that it goes on over the end of the line
if eight: hdma = 0xff
tables = []
for i in range(7 + eight):
    port = rnd.choice([0x0d, 0x0f, 0x11, 0x21, 0x22, 0x26, 0x32, 0x05, 0x40, 0x31])
    k = 0 if port == 0x40 else rnd.randint(3 * eight, 4); indirect = rnd.random() < .3
    unit = [1, 2, 2, 4, 4][k]
    t = bytearray(); left = 230
    if rnd.random() < .2: left = rnd.randint(1, 60)
    while left > 0:
        n = rnd.randint(1, 100); every = rnd.random() < .5
        t.append(n | (128 if every else 0)); left -= n
        t += bytes([rnd.randint(0, 255), 0x80 | rnd.randint(0, 0x7e)]) if indirect else bytes(rnd.randint(0, 255) for _ in range(unit * (n if every else 1)))
    t.append(0); tables.append(t)
    c(0xa9, k | (0x40 if indirect else 0)); c.a16(0x8d, 0x4300 + i * 16)
    c(0xa9, port); c.a16(0x8d, 0x4301 + i * 16)
    c.abs(0xa2, 't%d' % i); c.a16(0x8e, 0x4302 + i * 16); c(0xa9, 0x80); c.a16(0x8d, 0x4304 + i * 16); c.a16(0x8d, 0x4307 + i * 16)
for a, v in ((0x2100, 15), (0x2115, rnd.choice([0x80, 0x80, 0])), (0x2105, rnd.randint(0, 7)), (0x212c, 0x1f), (0x210b, 0x11), (0x4207, first & 255), (0x4208, first >> 8), (0x4209, rnd.randint(0, 220)),
             (0x420a, 0), (0x420d, rnd.randint(0, 1)), (0x420c, hdma), (0x4200, mode)):
    c(0xa9, v); c.a16(0x8d, a)
c.width(0, 0); c(0xa9, page, page >> 8, 0x5b); c.width(1, 1); c(0x58)
if fast: c(0x5c, len(c.b) + 4, (0x8000 + len(c.b) + 4) >> 8, 0x80)
c.label('again')
if fast: c(0x4b, 0xab)
pieces = [ask_once] * 5 + [ask_round] * 4 + [ask_picture] * 2 + [ask_memory] * 5 + [wai] * 4 + [math] * 6 + [many] * 5 + [move, many if eight else dma] + [switch] * 5 + [aim] * 2
for _ in range(rnd.randint(30, 90)):
    if rnd.random() < .5: c.width(rnd.randint(0, 1), rnd.randint(0, 1))
    if rnd.random() < .2: c(0xea, 0xea)
    rnd.choice(pieces)(); note(c)
c.width(1, 1); c.abs(0x4c, 'again')
for s, port in later:
    c.label(s); c.a16(0xad, port); c(0x60)
c.label('nmi')
def handler(seen, flag, turn):          # turn: which bits of TURNED
    c(0xc2, 0x30, 0x48); c.a24(0xaf, seen); c(0x1a); c.a24(0x8f, seen); c(0xe2, 0x20); c.a24(0xaf, TURNED); c(0x49, turn); c.a24(0x8f, TURNED); c.a24(0xaf, flag); c(0xc2, 0x20, 0x68, 0x40)
handler(SEEN_NMI, 0x4210, 0x40 if has_irq else 0xc1)
c.label('irq'); handler(SEEN_IRQ, 0x4211, 0xc1)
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
vector(0x7fea, 'nmi'); vector(0x7fee, 'irq'); vector(0x7ffa, 'nmi'); vector(0x7ffe, 'irq')
rom[0x7ffc:0x7ffe] = b'\x00\x80'
total = sum(rom) & 0xffff
rom[0x7fdc:0x7fe0] = bytes([~total & 255, ~total >> 8 & 255, total & 255, total >> 8])
open(sys.argv[2], 'wb').write(rom)
