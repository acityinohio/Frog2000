#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Games for test/life.sh: programs made up by chance, each from its number.

   life_games.py FOLDER NUMBER...      writes FOLDER/NUMBER.gb

Two kinds.  An even number is a calm one, which does what games do: it goes through a list of orders (tiles, maps,
sprites, colours, the window, scrolling, waiting in many ways, banks, the memory of the cartridge, its clock, sound,
the other speed, STOP), again and again; what it does hangs on the buttons and on a number in its memory ("chance")
that changes with everything that it reads.  An odd number is a wild one, a program of test/fuzz.py.
The boards go round, and so do the two machines; sizes, memory and heads are by chance.  Some files have the head of a
copier or a GBX block.  NUMBER with a t behind it: the same program, on another board.
No source of an emulator was read for it.
"""
import os, random, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fuzz

# the type byte, a name in a GBX block or '', sizes of the program in KiB, codes of 0149.  Those with a clock twice
BOARDS = (
    (0x1b, '', (64, 256, 1024, 2048), (2, 3, 4, 5)), (0x10, '', (64, 128, 1024), (2, 3, 5)),
    (0x03, '', (64, 128, 512), (2, 3)), (0x0f, '', (64, 128), (0,)), (0x00, '', (32,), (0,)),
    (0xfe, '', (64, 256), (2, 3)), (0x06, '', (64, 256), (0,)), (0x13, '', (64, 512), (2, 3)),
    (0xff, '', (64, 256), (3,)), (0x22, '', (64, 128), (0,)), (0xfc, '', (64, 1024), (4,)),
    (0x1e, '', (64, 128), (1, 3)), (0x0d, '', (64, 256), (3, 4)), (0x10, '', (64, 4096), (3, 5)),
    (0x20, '', (1024,), (3,)), (0x00, '', (64, 128), (0,)), (0x01, '', (64,), (0,)), (0x1a, '', (128,), (2,)),
    (0x09, '', (32,), (2,)), (0x00, 'M161', (256,), (0,)), (0xfe, '', (128,), (3,)), (0x10, 'MBC3', (128,), (3,)))


class Cartridge:
    """what a program writes to its board: lists of (address, value)"""
    def __init__(self, r, number):
        self.r = r
        self.kind, self.name, sizes, codes = BOARDS[number % len(BOARDS)]
        self.size, self.code = r.choice(sizes) * 1024, r.choice(codes)
        self.whole = self.kind == 0 and self.size > 0x8000 or self.kind == 0x0d    # 32 KiB change at once

    def some(self):
        r, k = self.r, self.kind
        v = r.randrange(256)
        on = (0x0000, r.choice((0x0a, 0x0a, 0x0a, 0)))
        if k == 0 and self.size > 0x8000:
            return [(r.randrange(0x40), v)]
        if k in (1, 3): return [on, (0x2000, v), (0x4000, v & 3), (0x6000, v >> 7)]
        if k == 6: return [on, (0x2100, v)]
        if k in (0x0f, 0x10, 0x13):
            return [on, (0x2000, v), (0x4000, r.choice((v & 7, 8, 9, 10, 11, 12)))] + [(0x6000, 0), (0x6000, 1)][v & 1:]
        if k in (0x1a, 0x1b, 0x1e): return [on, (0x2000, v), (0x3000, v & 1), (0x4000, v >> 4)]
        if k == 0xff: return [(0x0000, r.choice((0x0a, 0x0a, 0x0e))), (0x2000, v), (0x4000, v & 3)]
        if k == 0xfe:
            return [(0x0000, 11), (0xa000, r.choice((0x10, 0x30 | v & 15, 0x40 | v & 15, 0x50, 0x51, 0x60, 0x61, 0x62))),
                    (0x0000, 13), (0xa000, 0xfe), (0x0000, r.choice((12, 10, 10, 0))), (0x2000, v), (0x4000, v & 3)]
        if k == 0x22:                                   # a command for the EEPROM, or bits by chance
            out = [(0x0000, 10), (0x4000, 0x40), (0x2000, v)]
            bits = r.choice(('10011000000', '101' + format(v, '08b') + format(r.randrange(65536), '016b'),
                             '110' + format(v, '08b') + '0' * 17, format(v, '08b')))
            for b in bits:
                out += [(0xa080, 0x80 | int(b) << 1), (0xa080, 0xc0 | int(b) << 1)]
            return out + [(0xa080, 0)] + ([(0xa000, 0x55), (0xa010, 0xaa)] if v & 1 else [])
        if k == 0xfc:
            return [(0x4000, 16), (0xa001 + v % 3, v)] + [(0xa000, v & 7)] * (v & 1) + [on, (0x4000, v & 15), (0x2000, v)]
        if k == 0x0d: return [(0x2000, v), (0x4000, v & 0x7f), (0x6000, v & 0x7d), (0x0000, v & 0x70 | 10)]
        if k == 0x20:
            return [on, (0x0400, v), (0x0800, v >> 4), (0x2000, v), (0x3000, v ^ 3)] + [(0x2800, v & 8)] * (v & 1)
        return [(0x2000, v)]

    def finish(self, m, other):
        """m: 64 KiB or less.  The program as a file"""
        r, n = self.r, self.size
        out = bytearray(r.randbytes(n))
        out[:min(n, len(m))] = m[:n]
        if self.whole:                                  # the program lies in each bank that can come
            for a in range(0, n, 0x8000):
                out[a:a + 0x4000] = m[:0x4000]
        out[0x147], out[0x148], out[0x149] = self.kind, (n >> 15).bit_length() - 1, self.code
        if self.whole:
            out[n - 0x8000:n - 0x8000 + 0x150] = out[:0x150]
        name = 'MBC5' if other and self.name != 'MBC5' else self.name
        if name or r.random() < .1:
            name = name or {3: 'MBC1', 0x13: 'MBC3', 0x1b: 'MBC5'}.get(self.kind, '')
        if name:
            big = lambda v: v.to_bytes(4, 'big')
            clock = name == 'MBC3' and self.kind in (0x0f, 0x10)
            out += name.encode().ljust(4, b'\0') + bytes((self.code != 0, 0, clock, 0)) + big(n)
            out += big((0, 0x2000, 0x2000, 0x8000, 0x20000, 0x10000)[self.code]) + bytes(32)
            out += big(64) + big(1) + big(0) + b'GBX!'
        elif r.random() < .1:
            out = bytearray(512) + out
        return out


# ---------------------------------------------------------------- the calm ones

class Calm:
    """Each order is a CALL with what it needs behind it: the routine takes that from the stack (POP HL) and goes on
    behind it (JP HL; or RET, when it has pushed HL again)."""
    def __init__(self, r, cgb, cart):
        self.r, self.cgb, self.cart = r, cgb, cart
        self.m = m = bytearray(r.randbytes(0x8000))
        for a in range(0x4000, 0x4000 + 64 * 16, 16):   # some plain tiles among those of chance
            if r.random() < .5:
                m[a:a + 16] = bytes((r.choice((0, 255)), r.choice((0, 255)))) * 8
        m[0:0x150] = bytes(0x150)
        self.at = 0x150 + r.randrange(0x40)
        self.routines()
        start = self.at
        self.start()
        loop = self.at
        end = loop + r.choice((300, 800, 2000))
        while self.at < end:
            self.some()
        self.wait()
        self.b(0xc3, loop & 255, loop >> 8)
        for v in range(0, 0x38, 8):
            m[v] = 0xc9
        m[0x38:0x3b] = m[0x101:0x104] = bytes((0xc3, start & 255, start >> 8))
        m[0x104:0x134] = fuzz.LOGO
        m[0x134:0x144] = b'A CALM LIFE'.ljust(15, b'\0') + bytes((r.choice((0x80, 0xc0)) if cgb else 0,))

    def b(self, *v):
        self.m[self.at:self.at + len(v)] = bytes(x & 255 for x in v)
        self.at += len(v)

    def routine(self, name, *v):
        self.at += self.r.randrange(12)                 # not at the same place in each program
        setattr(self, 'r_' + name, self.at)
        self.b(*v)

    def call(self, name, *v):
        a = getattr(self, 'r_' + name)
        self.b(0xcd, a & 255, a >> 8, *v)

    def routines(self):
        r, m = self.r, self.m
        # C000: pictures, C001: chance, C002: times the timer ran over, C100-C19F: the sprites, C800: a program
        m[0x40:0x49] = bytes((0xf5, 0xe5, 0x21, 0x00, 0xc0, 0x34, 0xe1, 0xf1, 0xd9))     # the picture is over: counts
        self.at, here = 0x150, self.at                  # STAT: something changes in the middle of the picture
        stat = self.at
        reg = r.choice((0x43, 0x42, 0x47, 0x4b, 0x40, 0x69))
        self.b(0xf5, 0xfa, 0x01, 0xc0)
        if reg == 0x40: self.b(0xf0, 0x40, 0xee, r.choice((0x10, 0x02, 0x08, 0x20)))
        else: self.b(0xc6, r.randrange(256))
        self.b(0xe0, reg, 0xf0, 0x45, 0xc6, r.choice((1, 8, 40)), 0xe0, 0x45, 0xf1, 0xd9)
        timer = self.at                                 # the timer: counts, and a tone
        self.b(0xf5, 0xe5, 0x21, 0x02, 0xc0, 0x34, 0x7e, 0xe0, 0x13, 0x3e, 0x87, 0xe0, 0x14, 0xe1, 0xf1, 0xd9)
        self.at = max(self.at, here)
        for a, to in ((0x48, stat), (0x50, timer)):
            m[a:a + 3] = bytes((0xc3, to & 255, to >> 8))
        m[0x58] = m[0x60] = 0xd9
        # LCD on and interrupts: what all that wait need
        on = (0xf0, 0x40, 0xf6, 0x80, 0xe0, 0x40, 0xf0, 0xff, 0xf6, 0x01, 0xe0, 0xff, 0xfb)
        self.routine('halt', *on, 0xfa, 0x00, 0xc0, 0x47, 0x76, 0x00, 0xfa, 0x00, 0xc0, 0xb8, 0x28, 0xf8, 0xc9)
        self.routine('count', *on, 0xfa, 0x00, 0xc0, 0x47, 0xfa, 0x00, 0xc0, 0xb8, 0x28, 0xfa, 0xc9)
        self.routine('look', *on, 0xf0, 0x44, 0xfe, 0x90, 0x20, 0xfa, 0xc9)
        self.routine('line', *on, 0xe1, 0x2a, 0x47, 0xf0, 0x44, 0xb8, 0x20, 0xfb, 0xe9)
        self.routine('reg', 0xe1, 0x2a, 0x4f, 0x2a, 0xe2, 0xe9)                 # register, value
        self.routine('reg_by', 0xe1, 0x2a, 0x4f, 0xfa, 0x01, 0xc0, 0xa6, 0x23, 0xb6, 0x23, 0xe2, 0xe9)   # and, or
        self.routine('poke', 0xe1, 0x2a, 0x5f, 0x2a, 0x57, 0x2a, 0x12, 0xe9)    # address, value
        self.routine('poke_by', 0xe1, 0x2a, 0x5f, 0x2a, 0x57, 0xfa, 0x01, 0xc0, 0x12, 0xe9)
        # to, from, how many: when the picture chip lets us, or without asking
        head = (0xe1, 0x2a, 0x5f, 0x2a, 0x57, 0x2a, 0x4f, 0x2a, 0x47, 0x2a, 0xe5, 0x60, 0x69, 0x47)
        self.routine('copy', *head, 0xf0, 0x41, 0xe6, 0x02, 0x20, 0xfa, 0x2a, 0x12, 0x13, 0x05, 0x20, 0xf4, 0xc9)
        self.routine('copy_at_once', *head, 0x2a, 0x12, 0x13, 0x05, 0x20, 0xfa, 0xc9)
        self.routine('fill', 0xe1, 0x2a, 0x5f, 0x2a, 0x57, 0x2a, 0x4f, 0xfa, 0x01, 0xc0, 0x47, 0xf0, 0x41, 0xe6, 0x02,
                     0x20, 0xfa, 0x78, 0x12, 0x13, 0x04, 0x0d, 0x20, 0xf3, 0xe9)  # to, how many
        self.routine('sprites', 0xe1, 0x2a, 0x4f, 0x2a, 0x47, 0xe5, 0x21, 0x00, 0xc1, 0x7e, 0x81, 0x22, 0x23, 0x23, 0x23,
                     0x05, 0x20, 0xf7, 0xc9)            # all Y go on by this, so many
        self.routine('sprites_x', 0xe1, 0x2a, 0x4f, 0x2a, 0x47, 0xe5, 0x21, 0x01, 0xc1, 0x7e, 0x81, 0x22, 0x23, 0x23,
                     0x23, 0x05, 0x20, 0xf7, 0xc9)
        self.routine('dma', 0x3e, 0xc1, 0xc3, 0x80, 0xff)
        mix = (0x21, 0x01, 0xc0, 0x86, 0x77)            # A goes into chance
        self.routine('pad', 0x3e, 0x20, 0xe0, 0x00, 0xf0, 0x00, 0xf0, 0x00, 0x47, 0x3e, 0x10, 0xe0, 0x00, 0xf0, 0x00,
                     0xf0, 0x00, 0xcb, 0x37, 0xa8, *mix, 0xc9)
        self.routine('sum', 0xe1, 0x2a, 0x5f, 0x2a, 0x57, 0x2a, 0x47, 0xe5, 0x62, 0x6b, 0xaf, 0x86, 0x23, 0x05, 0x20, 0xfb,
                     *mix, 0xc9)                        # address, how many
        self.routine('see', 0xe1, 0x2a, 0xe5, 0x4f, 0xf2, *mix, 0xc9)           # a register
        self.routine('mix', 0xfa, 0x01, 0xc0, 0x87, 0x87, 0xc6, 0x35, *mix, 0xc9)
        self.routine('stop', 0xf3, 0x3e, 0x00, 0xe0, 0xff, 0xe0, 0x00, 0x10, 0x00, 0xfb, 0xc9)
        self.routine('speed', 0xf3, 0xf0, 0xff, 0xf5, 0xaf, 0xe0, 0xff, 0x3e, 0x30, 0xe0, 0x00, 0x3e, 0x01, 0xe0, 0x4d,
                     0x10, 0x00, 0xf1, 0xe0, 0xff, 0xfb, 0xc9)

    def start(self):
        r = self.r
        self.b(0xf3, 0x31, 0xf0, 0xdf)
        self.call('look')
        self.b(0xf3)
        self.call('reg', 0x40, 0)
        for a in range(0x8000, 0x8400, 0x100):
            self.call('copy_at_once', 0, a >> 8, 0, 0x40 + (a >> 8 & 15), 0)
        for a in (0x98, 0x99, 0x9a, 0x9b, 0x9c, 0x9d, 0x9e, 0x9f):
            self.call('copy_at_once', 0, a, 0, 0x44 + r.randrange(16), 0)
        self.call('copy_at_once', 0, 0xc1, 0x00, 0x60, 160)
        for i, v in enumerate((0xe0, 0x46, 0x3e, 0x28, 0x3d, 0x20, 0xfd, 0xc9)):    # the routine in FF80 that waits
            self.call('reg', 0x80 + i, v)
        self.call('dma')
        for i, v in enumerate((0x06, r.randrange(1, 200), 0x05, 0x20, 0xfd, 0xc9)):
            self.call('poke', i, 0xc8, v)
        if self.cgb:
            self.colours(0x80, 64)
            self.colours(0x80, 64, 2)
        for reg, v in ((0x47, 0xe4), (0x48, 0x1b), (0x49, 0xd0), (0x26, 0x80), (0x24, 0x77), (0x25, 0xff)):
            self.call('reg', reg, v)
        self.call('reg', 0x40, r.choice((0x91, 0x93, 0x93, 0xf3, 0x87)))

    def colours(self, at, n, objects=0):
        self.call('reg', 0x68 + objects, at)
        for _ in range(n):
            self.call('reg', 0x69 + objects, self.r.randrange(256))

    def wait(self):
        self.call(self.r.choice(('halt', 'halt', 'halt', 'count', 'look')))

    def somewhere(self): return self.r.randrange(0x150, 0x7f00)

    def some(self):
        r, call = self.r, self.call
        what, x = r.randrange(44), r.randrange(256)
        src = self.somewhere()
        if what < 10: self.wait()
        elif what < 13:                                 # tiles, maps
            a = r.choice((0x8000, 0x8000, 0x8800, 0x9000, 0x9800, 0x9800, 0x9c00)) + r.randrange(0x3c0)
            call(r.choice(('copy', 'copy', 'copy_at_once')), a & 255, a >> 8, src & 255, src >> 8, r.randrange(1, 64))
        elif what == 13:
            a = 0x9800 + r.randrange(0x780)
            call('fill', a & 255, a >> 8, r.choice((20, 32, 100)))
        elif what < 17: call(r.choice(('sprites', 'sprites_x')), r.choice((1, 1, 2, 255, 8)), r.randrange(1, 41))
        elif what < 19:
            if r.random() < .7:
                self.wait()
            call('dma')
        elif what == 19: call('copy_at_once', 4 * r.randrange(36), 0xc1, src & 255, src >> 8, r.choice((4, 8, 16)))
        elif what < 23:
            if r.random() < .5:
                call('reg_by', r.choice((0x42, 0x43, 0x43)), r.choice((255, 3, 7)), 0)
            else:
                call('reg', *r.choice(((0x4a, x % 150), (0x4b, 7 + x % 160), (0x43, x), (0x42, x), (0x45, x % 154))))
        elif what == 23: call('reg', 0x40, r.choice((0x91, 0x93, 0xb3, 0xf7, 0xe3, 0x87, 0x97, 0x81)))
        elif what == 24:                                # LCD off, and on again
            call('look')
            call('reg', 0x40, x & 0x7f)
            call('copy_at_once', x, 0x80 + r.randrange(0x1f), src & 255, src >> 8, x)
            if r.random() < .8:
                call('reg', 0x40, 0x80 | r.choice((0x11, 0x13, 0x33)))
        elif what == 25:
            call('reg', 0x41, r.choice((0x40, 0x40, 0x08, 0x20, 0)))
            call('reg', 0xff, r.choice((1, 3, 3, 7, 5)))
        elif what == 26:
            call('reg', 0x06, r.choice((0, 0x80, 0xf0)))
            call('reg', 0x07, 4 | r.randrange(4))
        elif what == 27: call('poke', 1, 0xc8, r.randrange(1, 200))             # another program in the work memory
        elif what == 28: self.b(0xcd, 0x00, 0xc8)
        elif what < 31: call('pad')
        elif what == 31: call('mix')
        elif what == 32: call('see', r.choice((0x04, 0x05, 0x0f, 0x26, 0x41, 0x44)))
        elif what == 33: call('line', x % 154)
        elif what < 36:
            for _ in range(r.randrange(1, 6)):
                call('reg', r.choice((0x11, 0x12, 0x13, 0x14, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x20, 0x21,
                                      0x22, 0x23, 0x30, 0x35)), r.randrange(256) | 0x80)
        elif what == 36: call('sum', src & 255, src >> 8, x)
        elif what == 37 and self.cgb:
            self.colours(0x80 | x & 63, r.choice((2, 8)), x >> 6 & 2)
        elif what == 37: call('reg', r.choice((0x47, 0x48, 0x49)), x)
        elif what == 38 and self.cgb:                   # blocks for the video memory, or the other bank of it
            if x & 1:
                call('reg', 0x4f, x >> 1)
            else:
                for reg, v in ((0x51, r.choice((0x40, 0x50, 0xc1, 0xd0))), (0x52, 0), (0x53, r.randrange(32)), (0x54, x)):
                    call('reg', reg, v)
                call('reg', 0x55, r.choice((0x80 | x & 31, x & 15)))
        elif what == 39 and self.cgb: call('reg', 0x70, x)
        elif what == 40 and x < 60: call('speed' if self.cgb and x & 1 else 'stop')
        else:                                           # the cartridge, and its memory
            for a, v in self.cart.some():
                call('poke', a & 255, a >> 8, v)
            a = r.choice((0xa000, 0xa000, 0xa000, 0xb000)) + r.randrange(0x400)
            for _ in range(r.randrange(3)):
                call(*(('poke', a & 255, a >> 8, x) if x & 1 else ('poke_by', a & 255, a >> 8)))
            call('sum', a & 255, a >> 8, 8)
            call('sum', x, 0x40 + r.randrange(0x3f), 30)


# ---------------------------------------------------------------- the wild ones

def wild(r, seed, cgb, cart):
    def bank(self):                                     # for fuzz.py's pieces b and a: the board of this one
        for a, v in cart.some()[:6]:
            self.b(0x3e, v, 0xea, a & 255, a >> 8)
        if r.random() < .5:
            self.b(0x3e, r.randrange(256), 0xea, r.randrange(256), r.randrange(0xa0, 0xc0))
        else:
            self.b(0xfa, r.randrange(256), r.choice((0xa0, 0xa0, 0xbf, 0x40, 0x7f)))
            self.keep()
    old = fuzz.PIECES['b']
    fuzz.PIECES['b'] = (bank, 3)
    m = fuzz.Rom(seed, cgb, '').m
    fuzz.PIECES['b'] = old
    return m


def make(name):
    number, other = int(name.rstrip('t')), name.endswith('t')
    r = random.Random(number * 7919 + 5)
    cart = Cartridge(r, number // 2)
    cgb = (number // 2 // len(BOARDS) + number // 2) & 1
    m = wild(r, number, cgb, cart) if number & 1 else Calm(r, cgb, cart).m
    return cart.finish(m, other)


if __name__ == '__main__':
    for name in sys.argv[2:]:
        open('%s/%s.gb' % (sys.argv[1], name), 'wb').write(make(name))
