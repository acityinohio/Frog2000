#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""present_picture.py [SCENES [SEED]]: compares what picture.c draws with the present core, dot for dot.

Cartridges of our own show scenes made by chance: all registers of the picture, 64 KB of VRAM, 64 colours, 40 words of scroll.  Each stays for
some pictures, and the last one of them is compared.  SCENES (12) is their number for each group.  In the groups "lines ..." the line interrupt
changes something behind each line.  What it takes for this is in present.py.  Returns 1 if there is a difference that nobody has explained.

The present core is no judge: facts/vdp.md is.  These differences are known, each with the fact (a number of facts/vdp.md) that we go by.  Their dots
are counted apart, and only where the reason can reach:
  column -1          the dots left of the first pair of cells, if the vertical scroll goes by 2 cells: 8.14, measured on one kind of console
  left column        register 0 bit 5 blanks 8 dots (11.9); the present core does nothing
  shade over sprite  a sprite dot that shades hides the sprites behind it, and the planes are seen (10.10, 11.6); the present core shades the
                     next sprite
  X = 0 first        whether X = 0 hides at the start of a line: if all cells of the line before were used, and the last had another X (10.19);
                     the present core asks whether there were too many
  display switched   the present core switches the display one line earlier than the line interrupt can, sprites are seen in the first line after it
                     (10.21 says no), and the left cell stays blank below for a while
  forbidden size     planes with size bits 1 0 (8.16, open): 32 cells here; there bits 1-0 show the first row of cells again and again
  black or white     where a sprite highlights backdrop colour 32 or 48 in the shadow, it shows black or white, whatever the colour is (11.6)
  cut cell, shadow   where the first cell of plane A is cut, by the edge or by a window beside it, it may forget the priority bit behind transparent
                     dots (11.6), or show it in the window
Not compared, because the present core goes its own way there and the facts are clear.  In interlace mode 2 (12.2 to 12.6): the odd field (it always
shows the even one), window, scroll by 2 cells, sprites upside down (10.12), a sprite of priority 0 before one of priority 1 (10.10) and before empty
planes in the shadow (11.6), and one that the limit of the line cuts (10.17).  Changes of S/TE between lines with shading sprites, and a display that
is off for a moment within a line.  The flags of the sprites in the status: it has C always set and SOVR never.

Written from: facts/vdp.md; what the present core does was seen from outside.  No source of an emulator was read for it.
"""
import struct
import sys

import numpy as np

import present

SHOW, LOAD = 3, 4				# pictures that a scene is seen; that pass before
AT_ONCE = 16					# scenes in a cartridge

PROGRAM = """
	.set	count, 0xffff00		| frame interrupts since the start
	lea	scenes(%pc), %a3
	lea	0xffff40, %a6
	lea	nothing(%pc), %a2
	clr.w	count.l
	move.w	#0x8134, (%a5)
	move.w	#0x2300, %sr
	move.w	(%a3)+, %d6
	moveq	#2, %d4
next:	bsr	until
	bsr	words			| the display off, registers, memories by DMA
	addq.w	#LOAD-1, %d4
	bsr	until
	bsr	words			| the last registers, the display on
	move.l	(%a3)+, %a2		| what the line interrupt does
	move.l	(%a3)+, %d3		| and its list
	move.l	%d3, %a6
	moveq	#SHOW, %d5
1:	addq.w	#1, %d4
	bsr	until
	move.l	%d3, %a6
	subq.w	#1, %d5
	bne.s	1b
	move.w	#0x8004, (%a5)
	lea	0xffff40, %a6
	lea	nothing(%pc), %a2
	dbra	%d6, next
end:	bra.s	end

1:	stop	#0x2300
until:	cmp.w	count.l, %d4		| until so many frame interrupts have come, and the V counter is 242
	bne.s	1b
1:	cmp.b	#242, 0xc00008
	bcs.s	1b
	rts
words:	move.w	(%a3)+, %d0
1:	move.w	(%a3)+, (%a5)
	dbra	%d0, 1b
	rts

frame:	addq.w	#1, count.l
	rte
line:	jmp	(%a2)
nothing: rte
registers:
	.rept	24			| wait until both cores have drawn the line that began
	nop
	.endr
	move.l	(%a6)+, (%a5)		| two registers
	rte
memory:	.rept	24
	nop
	.endr
	move.l	(%a6)+, (%a5)		| an address and two words
	move.l	(%a6)+, (%a4)
	rte
	.org	0x5e0
	.long	frame, line, nothing, registers, memory
	.org	0x600
scenes:
"""
NOTHING, REGISTERS, MEMORY = 2, 3, 4		# places in the list before "scenes"


# ---------------------------------------------------------------- scenes

class Scene:
    """registers and memories; tables lie anywhere, what is in them comes by chance, and one sprite lies outside the picture"""

    def __init__(self, rng):
        self.reg = [4, 0x44, 0x30, 0x2c, 7, 0x5e, 0, 0, 0, 0, 0, 0, 0x81, 0x2b, 0, 2, 1, 0, 0]
        self.reg[2], self.reg[3], self.reg[4] = int(rng.integers(8)) << 3, int(rng.integers(16)) << 2, int(rng.integers(8))
        self.reg[5], self.reg[13] = int(rng.integers(64)) << 1, int(rng.integers(64))
        self.reg[7] = int(rng.integers(64))
        self.reg[11] = int(rng.choice([0, 2, 3]))
        self.reg[12] = int(rng.choice([0x81, 0x81, 0x00]))
        self.reg[16] = int(rng.choice([0x00, 0x01, 0x03, 0x10, 0x11, 0x30]))
        self.reg5 = None			# register 5 after the memories were written
        self.what, self.list = NOTHING, b""	# of the line interrupt
        holes = float(rng.choice([.05, .3, .6, .9]))
        d = rng.integers(1, 16, (0x8000, 4)) * (rng.random((0x8000, 4)) >= holes)
        self.vram = dots(d)
        self.cram = (rng.integers(0, 0x10000, 64) & 0x0eee).astype("u2")
        self.vsram = rng.integers(0, 0x10000, 40).astype("u2")
        self.sprite(0, 1, 1, 1, 1, 0, 0)

    def wide(self):
        return self.reg[12] & 1

    def most(self):
        return 80 if self.wide() else 64

    def sprite_at(self, i):			# as words
        return ((self.reg[5] & (0x7e if self.wide() else 0x7f)) << 8) + 4 * i

    def sprite(self, i, x, y, w, h, entry, link):
        at = self.sprite_at(i)
        self.vram[at:at + 4] = y & 0xffff, (w - 1) << 10 | (h - 1) << 8 | link, entry, x & 0xffff

    def link(self, order, last=0):
        for i, to in zip(order, order[1:] + [last]):
            at = self.sprite_at(i) + 1
            self.vram[at] = self.vram[at] & 0xff80 | to


def dots(d):
    """four dots to a word"""
    return (d[:, 0] << 12 | d[:, 1] << 8 | d[:, 2] << 4 | d[:, 3]).astype("u2")


def some(s, rng, n=None, near=None, across=(90, 458)):
    """n sprites (as many as there can be) in the order of a list by chance, all over the picture or about one line"""
    order = [0] + [int(i) for i in 1 + rng.permutation(s.most() - 1)][:(n or s.most()) - 1]
    for i in order:
        y = int(rng.integers(96, 368)) if near is None else int(near + rng.integers(-32, 33))
        s.sprite(i, int(rng.integers(*across)), y, int(rng.integers(1, 5)), int(rng.integers(1, 5)), int(rng.integers(0x10000)), 0)
    s.link(order)
    return order


def planes(s, rng):
    pass


def scroll_of_8_lines(s, rng):
    s.reg[11] = 1


def scroll_by_2_cells(s, rng):
    s.reg[11] |= 4


def forbidden_sizes(s, rng):
    s.reg[16] = int(rng.choice([0x02, 0x12, 0x22, 0x32, 0x20, 0x21, 0x23]))


def large_planes(s, rng):
    s.reg[16] = int(rng.choice([0x13, 0x31, 0x33]))


def window(s, rng):
    """any places, also wider and higher than the picture"""
    s.reg[17], s.reg[18] = (int(rng.integers(32)) | 0x80 * int(rng.integers(2)) for _ in range(2))
    if rng.random() < .3:
        s.reg[17] &= 0x80
    if rng.random() < .3:
        s.reg[18] &= 0x80


def sprites(s, rng):
    some(s, rng, int(rng.integers(2, 60)))


def too_many_sprites(s, rng):
    some(s, rng, None, int(rng.integers(150, 340)))


def edges(s, rng):
    """sprites at the four edges of the picture, and at those of the 9 bits of their places"""
    right = 448 if s.wide() else 384
    for i in some(s, rng, 60):
        at = s.sprite_at(i)
        if rng.random() < .7:
            s.vram[at + 3] = int(rng.choice([1, 96, 97, 127, 120, 121, 128, right - 1, right - 8, right - 9, right, 480, 511, 0x3ff, 0x281]))
        if rng.random() < .7:
            s.vram[at] = int(rng.choice([96, 97, 120, 121, 127, 128, 351, 344, 352, 480, 481, 500, 511, 0x2c8, 0, 1]))


def lists(s, rng):
    """lists that go in a circle, or lead out of the table"""
    order, most = some(s, rng, int(rng.integers(5, 40))), s.most()
    s.link(order, int(rng.choice([order[0], order[len(order) // 2], order[-1], most, 127, int(rng.integers(most, 128))])))


def x_0(s, rng):
    much = float(rng.choice([.05, .2, .5]))
    for i in some(s, rng, int(rng.integers(5, s.most()))):
        if rng.random() < much:
            s.vram[s.sprite_at(i) + 3] = 0x200 * int(rng.integers(2))


def full_lines(s, rng):
    """rows of sprites that use up the cells of a line, or one less, or one more; the next row begins with X = 0"""
    order, y = [], 128
    while len(order) < 50 and y < 340:
        cells, h = (40 if s.wide() else 32) + int(rng.integers(-1, 2)), int(rng.integers(1, 5))
        while cells > 0:
            x = 0 if rng.random() < .1 else int(rng.integers(100, 440))
            s.sprite(len(order), x, y, min(cells, 4), h, int(rng.integers(0x10000)), 0)
            order.append(len(order))
            cells -= 4
        y += 8 * h
        s.sprite(len(order), 0, y, int(rng.integers(1, 5)), 1, 0, 0)
        s.sprite(len(order) + 1, int(rng.integers(100, 440)), y, 4, 1, int(rng.integers(0x10000)), 0)
        order += [len(order), len(order) + 1]
        y += 8
    s.link(order)


def shades(s, rng):
    """shadow and highlight: many sprites have palette 3 and codes 14 and 15; none lies over another"""
    s.reg[12] |= 8
    order = some(s, rng, 48)
    s.vram[0x5000:0x5800] = dots(rng.choice([0, 13, 14, 14, 15, 15], (0x800, 4)))
    s.reg[2], s.reg[4], s.reg[13], s.reg[5] = 0x30, 7, 0x20, 0x44
    for i in order:
        s.sprite(i, 100 + i % 8 * 32 + int(rng.integers(8)), 110 + i // 8 * 36, int(rng.integers(1, 4)), int(rng.integers(1, 5)),
                 0x500 + int(rng.integers(0x70)) | int(rng.integers(8)) << 13 | 0x6000 * int(rng.integers(3) > 0), 0)
    s.link(order)


def shades_over_others(s, rng):
    shades(s, rng)
    for i in range(48):
        s.vram[s.sprite_at(i)] = int(rng.integers(120, 340))
        s.vram[s.sprite_at(i) + 3] = int(rng.integers(100, 440))


def left_column(s, rng):
    s.reg[0] |= 0x20
    s.reg[12] |= 8 * int(rng.integers(2))
    some(s, rng, 30)


def other_bits(s, rng):
    """bits that are to be 0, also the lowest ones of the tables of window and sprites, which count only in H32"""
    for r, bits in ((2, 0xff), (3, 0xff), (4, 0xff), (5, 0x81 if s.wide() else 0x80), (7, 0xff), (13, 0xc0), (16, 0xcc), (17, 0xff), (18, 0xff)):
        s.reg[r] = s.reg[r] & ~bits | int(rng.integers(256)) & bits
    some(s, rng, 40)


def table_moved(s, rng):
    """register 5 changes behind the sprites: the chip keeps Y, size and link (10.14)"""
    some(s, rng, 40)
    s.reg5 = int(rng.integers(64)) << 1


def interlace_1(s, rng):
    everything(s, rng)
    s.reg[12] |= 2


def interlace_1_0(s, rng):
    everything(s, rng)
    s.reg[12] |= 4


def interlace_2(s, rng):
    front = int(rng.integers(2)) << 15
    for i in some(s, rng, int(rng.integers(10, 40))):
        at = s.sprite_at(i)
        s.vram[at] = int(rng.integers(192, 704)) | int(rng.integers(64)) << 10
        s.vram[at + 2] = s.vram[at + 2] & 0x4fff | front
    s.reg[12] |= 6 | (8 * int(rng.integers(2)) if front else 0)


def everything(s, rng):
    s.reg[12] |= 8 * int(rng.integers(2))
    if rng.random() < .8:
        some(s, rng, int(rng.integers(2, s.most())))
    if rng.random() < .8:
        window(s, rng)
    s.reg[11] |= 4 * int(rng.integers(2))


def lines_registers(choices, chance=.3):
    """behind some lines two of these registers get one of their values; the last entry is also for the lines without a picture"""
    def group(s, rng):
        for i in some(s, rng, 30):
            s.vram[s.sprite_at(i) + 2] &= 0xdfff if 12 in choices else 0xffff
        s.reg[0] |= 0x10
        s.what, pair = REGISTERS, None
        for _ in range(224):
            if pair is None or rng.random() < chance:
                pair = struct.pack(">HH", *[0x8000 | r << 8 | int(rng.choice(choices[r])) for r in map(int, rng.choice(sorted(choices), 2, False))])
            s.list += pair
        s.list += 4 * pair
    return group


def lines_memory(code, at, step=0, mask=0xffffffff):
    """behind each line two words go to a memory"""
    def group(s, rng):
        if s.reg[5] >> 1 == s.reg[13]:		# the scroll must not lie in the table of the sprites
            s.reg[13] ^= 1
        some(s, rng, 30)
        s.reg[0] |= 0x10
        s.reg[11] = 0
        s.what = MEMORY
        for _ in range(228):
            a = (s.reg[13] << 10 if at is None else at) + 2 * int(rng.integers(step + 1))
            s.list += struct.pack(">HHI", (code & 3) << 14 | a & 0x3fff, (code >> 2) << 4 | a >> 14, int(rng.integers(1 << 32)) & mask)
    return group


GROUPS = {f.__name__.replace("_", " "): f for f in (planes, scroll_of_8_lines, scroll_by_2_cells, large_planes, forbidden_sizes, window, sprites,
          too_many_sprites, edges, lists, x_0, full_lines, shades, shades_over_others, left_column, other_bits, table_moved, interlace_1,
          interlace_1_0, interlace_2, everything)}
GROUPS["30 rows, 50 pictures"] = everything
GROUPS["lines: planes"] = lines_registers({2: range(0, 64, 8), 4: range(8), 13: range(64), 16: [0, 1, 3, 0x10, 0x11, 0x30], 11: [0, 2, 3]})
GROUPS["lines: window"] = lines_registers({3: range(0, 64, 4), 17: range(256), 18: range(256)})
GROUPS["lines: backdrop and shadow"] = lines_registers({7: range(64), 12: [0x81, 0x89]})
GROUPS["lines: display"] = lines_registers({1: [0x64, 0x64, 0x24], 7: range(64)}, .1)
GROUPS["lines: colours"] = lines_memory(3, 0, 62, 0x0eee0eee)
GROUPS["lines: vertical scroll"] = lines_memory(5, 0)
GROUPS["lines: horizontal scroll"] = lines_memory(1, None)


# ---------------------------------------------------------------- the known differences

def sprites_of(s, y):
    """X and width in cells of the sprites of a line (10.13, 10.15, 10.20), not for interlace mode 2"""
    found, i = [], 0
    for _ in range(s.most()):
        at = s.sprite_at(i)
        if y + 128 - (int(s.vram[at]) & 0x1ff) in range(8 * (int(s.vram[at + 1]) >> 8 & 3) + 8):
            found.append((int(s.vram[at + 3]) & 0x1ff, (int(s.vram[at + 1]) >> 10 & 3) + 1))
        i = int(s.vram[at + 1]) & 0x7f
        if i == 0 or i >= s.most():
            break
    return found[:20 if s.wide() else 16]


WHITE = 0x6773					# more than step 14: learn() leaves 99 for what our codes do not have


def brighter(a, b):
    """whether b is the colour of a, one of shadow, normal, highlight further up"""
    return (b == 2 * a) | (a & 0x111 == 0) & (b == a // 2 + 0x777)


def known(s, ours, theirs):
    """for each reason the dots that it can reach"""
    lines, width = theirs.shape
    reasons = {}

    def reason(name):
        return reasons.setdefault(name, np.zeros((lines, width), bool))

    if s.reg[16] & 3 == 2 or s.reg[16] & 0x30 == 0x20:
        reason("forbidden size")[:] = True
    if s.reg[0] & 0x20:
        reason("left column")[:, :8] = True
    for y in range(lines):
        if s.reg[11] & 4:
            pair = (s.reg[13] << 9) + 2 * (y & (0, 7, 0xf8, 0xff)[s.reg[11] & 3])
            reason("column -1")[y, :max(int(v) & 15 for v in s.vram[pair:pair + 2])] = True
    if s.reg[12] & 8 or s.what == REGISTERS:
        n = np.zeros((lines, 1024), int)
        for y in range(lines):
            for x, w in sprites_of(s, y):
                n[y, x:x + 8 * w] += 1
        reason("shade over sprite")[n[:, 128:128 + width] > 1] = True
    if s.reg[12] & 6 != 6 and s.reg5 is None:
        room = 40 if s.wide() else 32
        before = []
        for y in range(lines):
            now = sprites_of(s, y)
            if now and before and now[0][0] == 0 and sum(w for _, w in before) >= room:
                reason("X = 0 first")[y] = True
            before = now
    if s.reg[7] & 0x3f in (32, 48):
        reason("black or white")[theirs == (0 if s.reg[7] & 0x3f == 32 else WHITE)] = True
    if s.reg[12] & 8 or s.what == REGISTERS:
        light = brighter(ours, theirs) | brighter(theirs, ours)
        for x in (0, 16 * (s.reg[17] & 31)):
            reason("cut cell, shadow")[:, max(x - 8, 0):x + 8] |= light[:, max(x - 8, 0):x + 8]
    if s.what == REGISTERS:
        on = [1]
        for y in range(228):
            on += [w >> 6 & 1 for w in struct.unpack_from(">HH", s.list, 4 * y) if w >> 8 == 0x81] or on[-1:]
        on[0] = on[228]				# as the picture before left it
        if 0 in on:
            reason("display switched")[:, :8] = True
            for y in range(lines):
                if on[y] != on[y - 1 if y else 228] or on[y + 1] != on[y]:
                    reason("display switched")[y] = True
    return reasons


# ---------------------------------------------------------------- both cores

def dma(where, length, code, to=0):
    """the words for the control port that copy length words from an address of the program"""
    s = where >> 1
    return [0x8f02, 0x9300 | (length & 255), 0x9400 | length >> 8, 0x9500 | (s & 255), 0x9600 | (s >> 8 & 255), 0x9700 | s >> 16,
            (code & 3) << 14 | (to & 0x3fff), (code >> 2) << 4 | 0x80 | to >> 14]


def rom_of(scenes, rows_30):
    """a cartridge that shows them one after the other: program, then colours, scroll and lists, then 64 KB for each scene"""
    m2 = 8 if rows_30 else 0
    code = bytearray(present.program(PROGRAM.replace("LOAD", str(LOAD)).replace("SHOW", str(SHOW)), 0)[:0x600])
    code[0x70:0x74], code[0x78:0x7c] = code[0x5e4:0x5e8], code[0x5e0:0x5e4]		# line and frame interrupt
    if rows_30:
        code[0x1f0:0x200] = b"E".ljust(16)
    small = bytearray()

    def add(b):
        small.extend(b)
        return 0x10000 + len(small) - len(b)

    def words(w):
        code.extend(struct.pack(">%dH" % (len(w) + 1), len(w) - 1, *w))

    code += struct.pack(">H", len(scenes) - 1)
    for i, s in enumerate(scenes):
        w = [0x8004, 0x8134 | m2] + [0x8000 | r << 8 | s.reg[r] for r in (2, 3, 4, 5, 7, 10, 11, 12, 13, 16, 17, 18)]
        w += dma(0x20000 + 0x10000 * i, 0x4000, 1) + dma(0x28000 + 0x10000 * i, 0x4000, 1, 0x8000)
        w += dma(add(s.cram.astype(">u2").tobytes()), 64, 3) + dma(add(s.vsram.astype(">u2").tobytes()), 40, 5)
        words(w)
        words([0x8500 | (s.reg[5] if s.reg5 is None else s.reg5), 0x8000 | s.reg[0], 0x8134 | m2 | s.reg[1]])
        code += code[0x5e0 + 4 * s.what:][:4] + struct.pack(">I", add(s.list) if s.list else 0xffff40)
    assert len(code) <= 0x10000 and len(small) <= 0x10000
    return bytes(code).ljust(0x10000, b"\0") + bytes(small).ljust(0x10000, b"\0") + b"".join(s.vram.astype(">u2").tobytes() for s in scenes)


def ramp_scene():
    """all 15 steps of all three parts: 8 colours in shadow, normal, and under a sprite that highlights"""
    s = Scene(np.random.default_rng(1))
    for r, v in ((2, 0x30), (4, 7), (5, 0x5e), (7, 0), (11, 0), (12, 0x89), (13, 0x2b), (16, 1)):
        s.reg[r] = v
    s.cram[:] = [0x222 * (i & 7) for i in range(64)]
    s.vram[:] = s.vsram[:] = 0
    for n in range(8):
        s.vram[16 * n:16 * n + 16] = 0x1111 * n
    for row in range(28):
        s.vram[0x6000 + 64 * row:0x6028 + 64 * row] = [(c & 7) | (0x8000 if row >= 8 else 0) for c in range(40)]
    s.vram[0x400:0x500] = 0xeeee
    for i in range(10):
        s.sprite(i, 128 + 32 * i, 256, 4, 4, 0xe040, (i + 1) % 10)
    return s


def learn(codes, picture):
    """which of our 15 steps each value of the present core stands for.  It has two for step 7: the brightest shadow is a bit brighter there than the
    darkest highlight; on the console both are the same level (11.7)"""
    ramp = np.full((3, 64), 99)
    for i in range(3):
        for step in range(15):
            values = np.unique(whole(picture)[:, :, i][codes >> 4 * i & 15 == step])
            assert len(values) == (2 if step == 7 else 1) and (ramp[i, values] == 99).all(), (i, step, values)
            ramp[i, values] = step
    return ramp


def whole(picture):
    return np.rint(picture * [31, 63, 31]).astype(int)


def run(scenes, rows_30=False):
    """for each scene the last picture of both cores as numbers of md.h; in interlace mode 2 that of the even field"""
    each = LOAD + SHOW - 1
    frames = 2 + each * (len(scenes) + 1)
    rom = rom_of([ramp_scene()] + scenes, rows_30)
    new, old = present.here(rom, frames), present.there(rom, frames)
    last = 1 + each
    ramp, out = learn(new.codes[last], old.pictures[last]), []
    for i, s in enumerate(scenes):
        f = last + each * (i + 1)
        w = whole(old.pictures[f])
        theirs = ramp[0][w[:, :, 0]] | ramp[1][w[:, :, 1]] << 4 | ramp[2][w[:, :, 2]] << 8
        ours = new.codes[f]
        if s.reg[12] & 6 == 6 and (new.codes[f - 1] != theirs).sum() < (ours != theirs).sum():
            ours = new.codes[f - 1]
        out.append((ours, theirs))
    return out


def main():
    count, seed = (int(v) for v in (sys.argv[1:] + ["12", "1"][len(sys.argv) - 1:]))
    compared = different = 0
    for g, (name, make) in enumerate(GROUPS.items()):
        scenes = [Scene(np.random.default_rng([seed, g, i])) for i in range(count)]
        for i, s in enumerate(scenes):
            make(s, np.random.default_rng([seed, g, i, 1]))
        pairs = []
        for i in range(0, count, AT_ONCE):
            pairs += run(scenes[i:i + AT_ONCE], name.startswith("30 rows"))
        wrong, n, why = 0, 0, {}
        for i, (s, (ours, theirs)) in enumerate(zip(scenes, pairs)):
            n += ours.size
            if ours.shape != theirs.shape:
                print("  %s %d: %s, there %s" % (name, i, ours.shape, theirs.shape))
                wrong += ours.size
                continue
            d = ours != theirs
            if d.any():
                for reason, reach in known(s, ours, theirs).items():
                    if (d & reach).any():
                        why[reason] = why.get(reason, 0) + int((d & reach).sum())
                    d &= ~reach
            if d.any():
                y, x = np.argwhere(d)[0]
                print("  %s %d: %d dots, the first in line %d at %d: %03x, there %03x; registers %s" % (name, i, d.sum(), y, x, ours[y, x],
                      theirs[y, x], " ".join("%02x" % r for r in s.reg)))
            wrong += int(d.sum())
        print("%-26s %3d scenes, %8d dots, %d different%s" % (name, count, n, wrong, "".join("; known: %s, %d" % k for k in why.items())), flush=True)
        compared, different = compared + n, different + wrong
    print("%d compared, %d different" % (compared, different))
    return different != 0


if __name__ == "__main__":
    sys.exit(main())
