#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Programs made by chance, run in two versions of the core: they have to stay the same, run for run.

   fuzz.py SIMPLE FAST [-from SEED] [-n PROGRAMS] [-frames N] [-only KINDS] [-keep FOLDER] [-c | -d] [-with "OPTIONS"]

SIMPLE and FAST are run.c with the parts of each version.  Each program is a row of small pieces that do what games do
and what they should not: timers, interrupts at any moment, HALT, EI and DI, DMA of each kind, the other speed, the
picture chip's registers in the middle of a line, video memory when it is closed, sound.  What a piece reads goes into the
work memory, so a wrong answer is seen even if nobody acts on it.
-only: letters of the pieces to take, see PIECES.
-keep: where the programs that differ are left.  -with: more options for run.c, such as "-R 3 -x 5a5a5a5a".
-first: no more after the first that differs.
Answer 1 if one differs.

A program that gets lost (a stack in a strange place, half a routine in video memory) comes to an FF sooner or later:
RST 38 begins it again.
"""
import os, random, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

LOGO = bytes.fromhex('CEED6666CC0D000B03730083000C000D0008111F8889000EDCCC6EE6DDDDD999BBBB67636E0EECCCDDDC999FBBB9333E')


class Rom:
    def __init__(self, seed, cgb, only):
        self.r = r = random.Random(seed)
        self.cgb = cgb
        self.m = bytearray(0x10000)
        self.only = only
        m = self.m
        dead = (0x10, 0x76, 0xd3, 0xdb, 0xdd, 0xe3, 0xe4, 0xeb, 0xec, 0xed, 0xf4, 0xfc, 0xfd)
        for i in range(0x3400, 0x10000):                # a lost program should not end there
            v = r.randrange(256)
            m[i] = 0xff if v in dead and r.random() < .9 else v
        for v in range(0, 0x38, 8):                     # RST: back at once
            m[v] = 0xc9
        m[0x68:0x6f] = bytes((0x1a, 0x22, 0x13, 0x05, 0x20, 0xfa, 0xc9))    # B bytes from DE to HL
        m[0x100:0x104] = bytes((0x00, 0xc3, 0x50, 0x01))
        m[0x104:0x134] = LOGO
        m[0x143] = 0xc0 if cgb else 0
        # MBC1, RAM, battery; some have another chip, or none
        m[0x147], m[0x148], m[0x149] = r.choice(((3, 1, 2),) * 8 + ((0, 1, 0), (6, 1, 0), (0x10, 1, 3), (0x1b, 1, 3),
                                                                    (3, 1, 3),
                                                                     (0x20, 1, 3), (0x22, 1, 0), (0xff, 1, 3)))
        # from one bank into the next, and out of the last
        for n in range(4):
            e, k = (n + 1) << 14, r.choice((1, 2, 3, 4))
            m[e - 16:e - k] = bytes(16 - k)
            if r.random() < .6:
                m[e - k:e] = bytes(r.choice((0x01, 0x04, 0x3e, 0xea, 0xfa, 0x21, 0xcb, 0x18, 0x20)) for _ in range(k))
            m[n << 14:(n << 14) + 4 if n else 0] = bytes((r.choice((0x04, 0x0c, 0x00, 0xc1)), 0xc9, 0xc9,
                                                          0xc9)) if n else b''
        self.at = 0x3000                                # the handlers
        for n in range(5):
            m[0x40 + 8 * n:0x43 + 8 * n] = bytes((0xc3, self.at & 255, self.at >> 8))
            self.handler(n)
        self.at = 0x150
        self.start()
        loop = self.at
        m[0x38:0x40] = bytes((0x31, 0xf0, 0xdf, 0x26, 0xc0, 0xc3, loop & 255, loop >> 8))
        self.store = 0x3200                             # routines that are copied
        kinds = [k for k in PIECES if not only or k in only]
        weights = [PIECES[k][1] for k in kinds]
        # a program likes some things more than others, so that they meet
        weights = [w * r.choice((0, 1, 1, 4)) for w in weights]
        if not sum(weights):
            weights = [1] * len(kinds)
        while self.at < 0x2ec0:
            was = self.at
            PIECES[r.choices(kinds, weights)[0]][0](self)
            if self.at == was:                          # a piece that is for the CGB alone
                self.b(0x04)
        self.b(0xc3, loop & 255, loop >> 8)

    def b(self, *v):
        self.m[self.at:self.at + len(v)] = bytes(x & 255 for x in v)
        self.at += len(v)

    def io(self, reg, v):                               # LD A,v; LDH (reg),A
        self.b(0x3e, v, 0xe0, reg)

    def keep(self):                                     # A to (HL+), HL stays in C000-CFFF
        self.b(0x22, 0xcb, 0xa4)                        # LD (HL+),A; RES 4,H

    def start(self):
        r = self.r
        self.b(0xf3, 0x31, 0xf0, 0xdf, 0x21, 0x00, 0xc0)
        if self.r.random() < .7:                        # LCD off for a while, video memory filled
            self.io(0x40, 0)
            self.b(0x11, 0x00, 0x40, 0x21, 0x00, 0x80, 0x1a, 0x22, 0x13, 0x7c, 0xfe, 0xa0, 0x20, 0xf8)
            self.b(0x21, 0x00, 0xc0)
        for i, v in enumerate((0xe0, 0x46, 0x3e, 0x28, 0x3d, 0x20, 0xfd, 0xc9)):    # the routine in FF80 that waits
            self.io(0x80 + i, v)
        self.io(0x40, r.choice((0x91, 0x93, 0xe3, 0x81, 0xb7, r.randrange(256) | 0x80)))
        self.io(0x0f, 0)
        self.io(0xff, r.randrange(32))
        if r.random() < .8:
            self.b(0xfb)

    def handler(self, n):
        r = self.r
        self.b(0xf5)
        for _ in range(r.randrange(4)):
            k = r.randrange(7)
            if k == 0: self.b(0xf0, r.choice((0x44, 0x41, 0x04, 0x05, 0x0f)), 0xea, r.randrange(256), 0xce)
            elif k == 1: self.io(r.choice((0x42, 0x43, 0x47, 0x4a, 0x4b, 0x45)), r.randrange(256))
            elif k == 2: self.b(*[0] * r.randrange(12))
            elif k == 3: self.b(0x3e, 0xc1, 0xcd, 0x80, 0xff)
            elif k == 4: self.io(0x0f, r.choice((0, 0, r.randrange(32))))
            elif k == 5: self.b(0xfa, r.randrange(256), r.choice((0x80, 0x98, 0xfe)), 0xea, r.randrange(256), 0xce)
            elif k == 6: self.b(0xfb, *[0] * r.randrange(3))
        self.b(0xf1, r.choice((0xd9, 0xd9, 0xd9, 0xc9)))

    # ---- the pieces
    def waits(self):
        r = self.r
        k = r.randrange(3)
        if k == 0: self.b(*[0] * r.randrange(1, 20))
        elif k == 1: self.b(0x06, r.choice((r.randrange(1, 40), r.randrange(1, 256))), 0x05, 0x20, 0xfd)
        else: self.b(0x01, r.randrange(256), r.randrange(1, 6), 0x0b, 0x78, 0xb1, 0x20, 0xfb)

    def timer(self):
        r = self.r
        for _ in range(r.randrange(1, 4)):
            reg = r.choice((4, 5, 6, 7, 7))
            self.io(reg, r.choice((r.randrange(4) | 4, r.randrange(8))) if reg == 7 else
                    r.choice((r.randrange(256), 0xff, 0xfe, 0xf0)))
            self.b(*[0] * r.randrange(3))

    def reads(self):
        for _ in range(self.r.randrange(1, 4)):
            self.b(0xf0, self.r.choice((4, 5, 7, 0x0f, 0x0f, 0x44, 0x41, 1, 2, 0, 0x46, 0x55, 0x4d, 0x26, 0x30, 0x69,
                                        0x76)))
            self.keep()

    def flags(self):
        self.io(self.r.choice((0x0f, 0xff, 0xff)), self.r.choice((self.r.randrange(32), 1, 2, 4, 0x0f, 0xff)))

    def ei(self):
        r = self.r
        k = r.randrange(6)
        self.b(*((0xfb,), (0xf3,), (0xfb, 0xf3), (0xfb, 0x00), (0xf3, 0x00, 0xfb), (0xfb, 0xfb))[k])

    def halt(self):                                     # IE has something that will come, or the timer
        r = self.r
        if r.random() < .8:
            self.io(0xff, r.choice((4, 5, 6, 7, 0x0f)))
            self.io(0x07, 4 | r.randrange(1, 4))
        else:
            self.io(0xff, 1)
            self.io(0x40, 0x91)
        k = r.randrange(5)
        if k == 0: self.b(0xfb, 0x76, 0x00)
        elif k == 1: self.b(0xf3, 0x76, 0x00)
        elif k == 2: self.b(0x76, 0x3c, 0x00)
        elif k == 3: self.b(0xfb, 0x00, 0x76)
        else: self.b(0x76)

    def serial(self):
        r = self.r
        self.io(1, r.randrange(256))
        self.io(2, r.choice((0x81, 0x83, 0x80, 0x01, 0x81)))

    def dma(self):
        r = self.r
        k = r.randrange(10)
        page = r.choice((0xc0, 0xc1, 0xd0, 0xdf, 0x40, 0x10, 0x80, 0x98, 0xa0, 0xe0, 0xfe, r.randrange(256)))
        if k < 7:
            self.b(0x3e, page, 0xcd, 0x80, 0xff)        # as games do it
        elif self.cgb or k == 7:                        # without waiting: what the processor then reads is odd
            self.b(0xf3)
            self.b(0x3e, 0xc0 if self.cgb else 0x80, 0xe0, 0x46)
            self.b(*[0] * r.randrange(8))
            for _ in range(r.randrange(5)):
                self.b(0xfa, r.randrange(256), r.choice((0x80, 0xc0, 0xd0, 0xfe, 0xff, 0x40, 0xa0)))
                self.b(0xe0, r.randrange(0x90, 0xf0))

    def hdma(self):
        r = self.r
        if not self.cgb:
            return
        self.io(0x51, r.choice((0x40, 0x55, 0xc0, 0xd2, r.randrange(256))))
        self.io(0x52, r.randrange(256))
        self.io(0x53, r.randrange(256))
        self.io(0x54, r.randrange(256))
        self.io(0x55, r.choice((r.randrange(4), 0x80 | r.randrange(128), 0x80 | r.randrange(8), 0xff)))
        if r.random() < .3:
            self.waits()
            self.io(0x55, r.choice((0, r.randrange(128), r.randrange(256))))

    def speed(self):
        r = self.r
        if not self.cgb:
            return
        self.b(0xf3)
        self.io(0xff, r.choice((0, 0, 0, 4)))
        self.io(0x0f, 0)
        self.io(0x00, 0x30)
        self.io(0x4d, 1)
        self.b(0x10, 0x00)
        self.io(0xff, r.randrange(32))
        self.b(0xfb)

    def lcd(self):
        r = self.r
        for _ in range(r.randrange(1, 4)):
            reg = r.choice((0x40, 0x41, 0x41, 0x42, 0x43, 0x43, 0x45, 0x45, 0x47, 0x48, 0x4a, 0x4b))
            v = r.randrange(256)
            if reg == 0x40:
                v = v | 0x80 if r.random() < .9 else v & 0x7f
            elif reg == 0x45:
                v = r.randrange(154)
            elif reg in (0x4a, 0x4b):
                v = r.choice((r.randrange(168), 7, 0, 6, 166, v))
            self.io(reg, v)
            self.b(*[0] * r.randrange(4))

    def video(self):                                    # video memory, OAM, palettes at any time
        r = self.r
        for _ in range(r.randrange(1, 5)):
            k = r.randrange(6)
            high = r.choice((0x80, 0x81, 0x88, 0x90, 0x98, 0x99, 0x9c, 0xfe, 0xfe))
            if k < 3: self.b(0x3e, r.randrange(256), 0xea, r.randrange(256), high)
            elif k == 3: self.b(0xfa, r.randrange(256), high); self.keep()
            elif self.cgb:
                self.io(r.choice((0x68, 0x6a)), r.randrange(256) | 0x80)
                self.io(r.choice((0x69, 0x6b)), r.randrange(256))
                self.io(r.choice((0x69, 0x6b, 0x4f)), r.randrange(256))

    def copies(self):                                   # 16 bytes, as games do it, perhaps with a look at STAT
        r = self.r
        to = r.choice((0x80, 0x88, 0x90, 0x98, 0x9c, 0xa0, 0xd0, 0xe1, 0xf1))
        self.b(0x11, r.randrange(256), r.randrange(0x40, 0x7f), 0xe5, 0x21, r.randrange(0xe0), to, 0x06, 16)
        if r.random() < .5:
            self.b(0xf0, 0x41, 0xe6, 0x02, 0x20, 0xfa)
        self.b(0x1a, 0x22, 0x13, 0x05, 0x20, 0xfa, 0xe1)

    def line(self):                                     # waits for a line of the picture, if the LCD is on
        r = self.r
        self.io(0x40, r.choice((0x91, 0xb3, 0xe7)))
        self.b(0xf0, 0x44, 0xfe, r.randrange(154), 0x20, 0xfa)
        if r.random() < .5:
            self.b(0xf0, 0x41, 0xe6, 0x03, 0x20, 0xfa)

    def sound(self):
        r = self.r
        for _ in range(r.randrange(1, 5)):
            self.io(r.choice((0x26, 0x24, 0x25, 0x11, 0x12, 0x13, 0x14, 0x14, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c,
                              0x1d, 0x1e, 0x20, 0x21, 0x22, 0x23, 0x10, 0x30, 0x3f)), r.randrange(256) | 0x80)

    def bank(self):
        r = self.r
        k = r.randrange(4)
        if k == 0: self.b(0x3e, r.randrange(4), 0xea, 0x00, 0x20)
        elif k == 1: self.b(0x3e, r.choice((0x0a, 0x0a, 0)), 0xea, 0x00, 0x00)
        elif k == 2: self.b(0x3e, r.randrange(256), 0xea, r.randrange(256), r.randrange(0xa0, 0xc0))
        elif self.cgb: self.io(0x70, r.randrange(8))

    def counts(self):                                   # the plain things
        r = self.r
        for _ in range(r.randrange(1, 8)):
            self.b(r.choice((0x04, 0x0c, 0x14, 0x1c, 0x80, 0x91, 0xa2, 0xab, 0xb0, 0xb9, 0x07, 0x1f, 0x2f, 0x27, 0x37,
                             0x78)))
        k = r.randrange(5)
        if k == 0: self.b(0xc5, 0xd1)
        elif k == 1: self.b(0xf8, r.randrange(256) & 0x7f, 0x21, r.randrange(256), 0xc3)
        elif k == 2: self.b(0x08, r.randrange(256), 0xce)
        elif k == 3: self.b(0xef)
        else: self.b(0x34, 0xcb, r.choice((0x06, 0x46, 0x86, 0xc6)))

    def button(self):
        self.io(0, self.r.choice((0x00, 0x10, 0x20, 0x30)))
        self.b(0xf0, 0)
        self.keep()


    # ---- what machine_fast.c could get wrong: something happens in the very M-cycle, or next to it
    def soon(self):                                     # the timer runs over in a moment, perhaps inside an instruction
        r = self.r
        speed = r.choice((5, 5, 5, 6, 4))
        self.io(0x07, 0)
        self.io(0x06, r.choice((0xff, 0xfe, 0xf0, r.randrange(256))))
        if r.random() < .5:
            self.io(0x04, 0)
        self.io(0x05, r.choice((0xff, 0xff, 0xfe, 0xfd)))
        self.io(0xff, r.choice((4, 4, 0x1f, 0x0c, 6)))
        self.b(*r.choice(((0xfb,), (0xfb,), (0xf3,), ())))
        self.io(0x07, speed)
        self.b(*[0] * r.randrange(6))
        if r.random() < .3:                             # in the M-cycle in which it runs over, or behind it
            self.io(0x07, r.choice((5, 6, 7, 4, 0, 1)))

    def access(self):                                   # one instruction, or two, on a register or a place that is none
        r = self.r
        reg = r.choice((0x04, 0x05, 0x06, 0x07, 0x0f, 0x0f, 0xff, 0xff, 0x40, 0x41, 0x45, 0x46, 0x55, 0x4d, 0x00,
                        0x01, 0x02,
                        0x0e, 0x03, 0x54, 0x3f, 0x40, 0xfe, 0x10, 0x4f, 0x70, 0x0e, 0x44, 0x7f))
        k = r.randrange(9)
        value = r.choice((r.randrange(256), 4, 5, 0xff, 0, 0x91, 0x81))
        if k == 0:                                      # LD (nn),SP: two writes
            self.b(0x31, value, r.choice((value, r.randrange(256), 0xc1)), 0x08)
            self.b(*r.choice(((reg, 0xff), (reg, 0xff), (reg, 0xff), (0xff, 0x1f), (0xff, 0x7f), (0xff, 0x9f), (0xff,
                                                                                                                0xfd),
                              (0xff, 0xbf), (0xff, 0xdf), (0xff, 0xcf), (0xff, 0xff), (0xff, 0xfe))))
            self.b(0x31, 0xf0, 0xdf)
        elif k < 4:                                     # read, change, write
            self.b(0xe5, 0x21, reg, 0xff, r.choice((0x34, 0x35, 0x36, 0xcb, 0xcb, 0xcb)))
            if self.m[self.at - 1] == 0x36: self.b(value)
            if self.m[self.at - 1] == 0xcb: self.b(r.choice((0x06, 0x16, 0x36, 0x86, 0x96, 0xbe, 0xc6, 0xd6, 0xfe)))
            self.b(0xe1)
        elif k == 4:                                    # EI, and then at once
            self.b(0x3e, value, 0xfb, 0xe0, reg)
        elif k == 5:
            self.b(0x3e, value, 0xe0, reg, 0xf0, reg)
            self.keep()
        elif k == 6:                                    # PUSH, twice
            self.b(0x31, r.choice((reg + 1, reg + 2)) & 255, 0xff, *r.choice(((0xc5,), (0xc5, 0xd5), (0xf5,), (0xc1,),
                                                                              (0xc1, 0xd1))))
            self.b(0x31, 0xf0, 0xdf)
        elif k == 7:
            self.b(0x3e, value, 0xe0, reg, 0xe0, r.choice((reg, 0x0f, 0xff, 0x40, 0x07)))
        else:
            self.b(0xf0, reg)
            self.keep()
        self.b(*[0] * r.randrange(3))

    def place(self):                                    # a place to run from, to store in: near an end, mostly
        r = self.r
        return r.choice((0xc800, 0xcff0, 0xcffc, 0xcffe, 0xcfff, 0xd000, 0xd800, 0xdffc, 0xdffe, 0xe000, 0xeffe,
                         0xf100, 0xfdfc, 0xfe00, 0xfe10, 0xfe98, 0xff90, 0xffa0, 0xffc0, 0xfff0, 0xfff8, 0xa000,
                         0xa100, 0xaffe, 0xbffc, 0xbffe, 0x8000, 0x8800, 0x8ffe, 0x9800, 0x9ffc, 0x9ffe))

    def routine(self):                                  # a few pieces from another place
        r = self.r
        if self.store > 0x3fe0 - 110:
            self.store = 0x3200                         # the last ones are overwritten: also something
        k = r.randrange(10)
        if k == 0:                                      # out of a bank into the next
            self.b(0x3e, r.randrange(4), 0xea, 0x00, 0x20)
            self.b(0xcd, r.randrange(0xf0, 0x100), r.choice((0x3f, 0x3f, 0x7f)))
            return
        main, self.at = self.at, self.store
        while True:
            kinds = [k for k in 'trfesdxlva pjiyz' if k != ' ' and (not self.only or k in self.only)] or ['p']
            PIECES[r.choice(kinds)][0](self)
            if r.random() < .5 or self.at > self.store + 60:
                break
        self.b(*r.choice(((0xc9,), (0xc9,), (0xc9,), (0xd9,), (0xfb, 0xc9), (0xfb, 0x04, 0xc9))))
        src, n = self.store, self.at - self.store
        self.store, self.at = self.at, main
        to = self.place()
        if to >= 0xff80:
            to = min(to, 0xffff - n) if r.random() < .8 else to
            to = max(to, 0xff88)
        elif r.random() < .2:                           # it ends with its page
            to = (to | 0xfff) + 1 - n
        if to & 0xe000 == 0x8000 or to >= 0xfe00 and to < 0xff00:
            if r.random() < .7:
                self.io(0x40, 0x11)
        if to & 0xe000 == 0xa000:
            self.b(0x3e, 0x0a, 0xea, 0x00, 0x00)
        self.b(0xe5, 0x11, src & 255, src >> 8, 0x21, to & 255, to >> 8, 0x06, n, 0xcd, 0x68, 0x00, 0xe1)
        if r.random() < .2:
            self.io(0x40, 0x91)
        self.b(0xcd, to & 255, to >> 8)

    def stack(self):                                    # a stack in a strange place, and what uses it
        r = self.r
        to = r.choice((self.place(), self.place(), 0xff42, 0xff44, 0xff4a, 0xff41, 0xff10, 0xff56, 0x0000, 0x0001,
                       0x8001, 0xa001,
                       0xff81, 0xff80, 0xffff, 0xc001, 0xfea1, 0xd001, 0xff08, 0xff46, 0xff47))
        if to & 0xe000 == 0x8000 and r.random() < .6:
            self.io(0x40, 0x11)
        if r.random() < .6:
            self.soon()
        self.b(0x31, to & 255, to >> 8)
        for _ in range(r.randrange(1, 5)):
            self.b(*r.choice(((0xc5,), (0xd1,), (0xe5, 0xe1), (0xc7,), (0xcd, 0x6e, 0x00), (0xef,), (0xfb,), (0x00,),
                              (0x00, 0x00), (0x76,))))
        self.b(0x31, 0xf0, 0xdf)

    def after_ei(self):                                 # EI, and what follows is not anything
        r = self.r
        if r.random() < .5:
            self.soon()
        else:
            self.io(0x0f, r.choice((0, 1, 4, 0x1f, r.randrange(32))))
        k = r.randrange(9)
        if k == 0: self.b(0xfb, 0x76)
        elif k == 1: self.b(0xfb, 0x76, 0x76, 0x04)
        elif k == 2: self.b(*(0xfb,) * r.randrange(1, 4), 0xf3, 0xfb, 0xfb, 0x04)
        elif k == 3: self.b(0xfb, 0xcd, 0x6e, 0x00, 0x04)
        elif k == 4:                                    # CALL +0; its RETI comes behind it
            self.b(0xcd, (self.at + 5) & 255, (self.at + 5) >> 8, 0x18, 0x02, 0xfb, 0xd9)
        elif k == 5: self.b(0xfb, 0xe0, r.choice((0x40, 0x46, 0x55, 0x0f, 0xff, 0x07, 0x41, 0x45, 0x02)))
        elif k == 6: self.b(0xfb, 0x3e, 0x91, 0xe0, 0x40)
        elif k == 7: self.b(0xfb, 0xc5, 0xd1)
        else: self.b(0xfb, 0x04, 0x76, 0x0c)

    def still(self):                                    # STOP that a button ends, or a switch of the speed in any state
        r = self.r
        k = r.randrange(6)
        if k:
            if k > 2: self.io(0xff, 0)
            self.io(0x00, r.choice((0x30, 0x30, 0x00)))
            self.io(0x4d, 1)
            if k == 4: self.soon()
            if k == 5: self.b(0xfb)
            self.b(0x10, r.choice((0, 0, 0x3c)))
        elif r.random() < .3:
            self.io(0x00, r.choice((0x00, 0x10, 0x20)))
            self.b(0x10, r.choice((0, 0x3c)))

    def block(self):                                    # blocks to the video memory: long, at a picture's end, asleep
        r = self.r
        if not self.cgb:
            return
        if r.random() < .5:
            self.io(0x40, 0x91)
            self.b(0xf0, 0x44, 0xfe, r.choice((142, 143, 144, 66, 67, 76, 153, 0, r.randrange(154))), 0x20, 0xfa)
        for reg in (0x51, 0x52, 0x53, 0x54):
            if r.random() < .6:
                self.io(reg, r.randrange(256) if reg != 0x51 else r.choice((0x40, 0xc0, 0xd1, 0xcf, 0xdf, 0xff, 0x80,
                                                                            0xa0)))
        v = r.choice((0x7f, 0x7f, 0x40, 0xff, 0xff, 0x80, 0x81, 0x9f))
        k = r.randrange(5)
        if k == 0: self.b(0x31, 0x91, v, 0x08, 0x54, 0xff, 0x31, 0xf0, 0xdf)       # the second of two writes
        elif k == 1: self.b(0x31, r.choice((v, 0x80, 0x81)), 0x00, 0x08, 0x55, 0xff, 0x31, 0xf0, 0xdf)  # the first
        elif k == 2: self.b(0x3e, v, 0xfb, 0xe0, 0x55)
        else: self.io(0x55, v)
        k = r.randrange(8)
        if k == 0: self.halt()
        elif k == 1: self.speed()
        elif k == 2: self.dma()
        elif k == 3: self.waits()
        elif k == 4: self.still()

    def meets(self):                                    # a DMA on a bus that the processor does not need: it goes on
        r = self.r
        self.b(0x3e, r.choice((0xc0, 0xd0, 0x80)) if self.cgb else 0x80, 0xe0, 0x46)
        for _ in range(r.randrange(1, 5)):
            PIECES[r.choice([k for k in 'rfestlvbpjiyzg' if not self.only or k in self.only] or ['p'])][0](self)

    def off(self):                                      # the LCD off and on, around anything
        r = self.r
        for _ in range(r.randrange(1, 4)):
            self.io(0x40, r.choice((0x11, 0x00, 0x91)))
            self.b(*[0] * r.randrange(3))
            if r.random() < .4:
                self.waits()
            if r.random() < .7:
                self.io(0x40, r.choice((0x91, 0xb3)))
            if r.random() < .3:
                self.waits()


PIECES = {'w': (Rom.waits, 8), 't': (Rom.timer, 4), 'r': (Rom.reads, 6), 'f': (Rom.flags, 3), 'e': (Rom.ei, 3),
          'h': (Rom.halt, 2), 's': (Rom.serial, 1), 'd': (Rom.dma, 2), 'x': (Rom.hdma, 2), 'q': (Rom.speed, 1),
          'l': (Rom.lcd, 4), 'v': (Rom.video, 4), 'c': (Rom.copies, 2), 'n': (Rom.line, 2), 'a': (Rom.sound, 2),
          'b': (Rom.bank, 1), 'p': (Rom.counts, 3), 'j': (Rom.button, 1),
          'i': (Rom.soon, 2), 'y': (Rom.access, 4), 'm': (Rom.routine, 2), 'k': (Rom.stack, 1), 'z': (Rom.after_ei, 2),
          'o': (Rom.still, 1), 'u': (Rom.block, 1), 'g': (Rom.off, 1),
          'D': (Rom.meets, 2)}


def main():
    v = sys.argv[1:]
    def opt(name, default):
        if name in v:
            i = v.index(name)
            x = v[i + 1]
            del v[i:i + 2]
            return x
        return default
    at_once = '-first' in v
    v = [x for x in v if x != '-first']
    first, n, frames = int(opt('-from', 0)), int(opt('-n', 100)), opt('-frames', '20')
    only, keep, more = opt('-only', ''), opt('-keep', ''), opt('-with', '').split()
    kind = [k for k in ('-c', '-d') if k in v]
    a, b = [x for x in v if x not in ('-c', '-d')]
    bad = 0

    def one(seed):
        cgb = kind == ['-c'] or (not kind and seed & 1)
        with tempfile.TemporaryDirectory() as t:
            rom = t + '/%d.gb' % seed
            open(rom, 'wb').write(Rom(seed, cgb, only).m)
            keys = ((i, random.Random(seed + i).choice((0, 0, 1, 8, 0x10, 0x100))) for i in range(0, int(frames), 2))
            open(t + '/keys', 'w').write(''.join('%d %x\n' % k for k in keys))
            out = []
            for i, x in enumerate((a, b)):
                try:
                    p = subprocess.run([x, '-n', frames, '-k', t + '/keys', '-H', t + '/%d' % i, *more, rom],
                                       timeout=60, capture_output=True)
                    out.append(open(t + '/%d' % i).read().splitlines())
                    if p.returncode:
                        out[-1].append(str(p.stderr[-300:]))
                except subprocess.TimeoutExpired:
                    out.append(['too long'])
            if out[0] == out[1]:
                return None
            at = next((i for i, (x, y) in enumerate(zip(*out)) if x != y), min(map(len, out)))
            if keep:
                os.makedirs(keep, exist_ok=True)
                open(keep + '/%d.gb' % seed, 'wb').write(open(rom, 'rb').read())
                open(keep + '/%d.keys' % seed, 'w').write(open(t + '/keys').read())
            return 'seed %d (%s): run %d differs\n  %s\n  %s' % (seed, 'CGB' if cgb else 'DMG', at,
                                                               *(o[at] if at < len(o) else '-' for o in out))

    with ThreadPoolExecutor(int(os.environ.get('JOBS', '2'))) as ex:
        for text in ex.map(one, range(first, first + n)):
            if text:
                bad += 1
                if bad <= 10:
                    print(text, flush=True)
                if at_once:
                    ex.shutdown(cancel_futures=True)
                    break
    print('fuzz: %d of %d programs differ' % (bad, n))
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
