#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""present_vdp.py [PROGRAMS [SEED]]: compares vdp.c with the present core: counters, status, interrupts, ports, memories, DMA and their times.

Cartridges of our own write down what the 68000 sees.  PROGRAMS (400) is how many short programs of random accesses run for each kind; of each one
the sum of all that is in the three memories afterwards is compared.  What it takes for this is in present.py.  Returns 1 if there is a difference
that nobody has explained.  About half a minute.

The present core is no judge: facts/vdp.md is.  KNOWN has the differences that are explained, each with the fact that we go by.

Written from: facts/vdp.md; what the present core does was seen from outside.  No source of an emulator was read for it.
"""
import random
import sys
from concurrent.futures import ThreadPoolExecutor

import numpy as np

import present

KNOWN = {
    "V30 jumps": "PAL with 30 rows: V jumps from $0A to $D2 (6.14); there it is $02 to $CA as with 28 rows",
    "interlace": "with interlace the port shows V8 or V7 in bit 0 (6.15); there not",
    "no E4": "H of H40 has $E4 for one dot (6.11); there it is never seen",
    "lost clocks": "8 clocks of the 68000 are lost in each line (machine.md 1.9), here all at its start: it does not see H there",
    "no bits": "bits 15-10 of the status are those of the bus (5.7); there they are always 001101, and bit 5 (C) is always set",
    "F early": "the frame interrupt comes at H = $001 (6.12); there some steps later",
    "on and off": "an interrupt that is switched on and off before the 68000 looks: open (18.10); there it is taken",
    "old word": "a fill of CRAM or VSRAM (14.19) and their unused bits (3.14) take the word 4 back in the queue, which can be one of a DMA (13.8); "
                "there not",
    "64 words": "VSRAM has 64 words as in the last consoles; 3.12 says what the others do, a belief",
    "ahead": "a read command fetches its word at once (13.9), and what is written then does not change it; there it does",
    "half": "a read of the data port ends the waiting for a second half (2.11); there not",
    "fill off": "a new command without bit 5 ends a fill that waits for its word (14.15); there it starts all the same",
    "two reads": "a word of VRAM is read in two accesses (3.15, and the waiting times of 3.10); there in one",
    "DMA start": "a DMA needs some clocks before its first word (14.16, measured); there fewer",
    "late colour": "a colour that is written just before the left edge shows in this line (18.8); there from the next one on",
}
VRAM, CRAM, VSRAM, FROM_VRAM, FROM_CRAM, FROM_VSRAM, START = 1, 3, 5, 0, 8, 4, 0x20
DATA, STATUS = "move.w (a4), d0\n add.w d0, d7\n rol.l #3, d7\n", "move.w (a5), d0\n"

SUBS = """
idle:	move.w	(a5), d0		| until no DMA runs
	btst	#1, d0
	bne.s	idle
	rts
clear:	move.w	#0x8f02, (a5)		| CRAM, VSRAM and what d6 (a command) and d5 (longs less 1) say
	moveq	#0, d0
	move.l	#0xc0000000, (a5)
	moveq	#31, d1
1:	move.l	d0, (a4)
	dbra	d1, 1b
	move.l	#0x40000010, (a5)
	moveq	#19, d1
1:	move.l	d0, (a4)
	dbra	d1, 1b
	move.l	d6, (a5)
1:	move.l	d0, (a4)
	dbra	d5, 1b
	rts
sum:	move.w	#0x8f02, (a5)		| all of it is added up in d7
	move.l	d6, (a5)
	moveq	#-1, d4
	bsr.s	1f
	move.l	#0x00000020, (a5)
	move.l	#0x0eee0eee, d4
	moveq	#31, d5
	bsr.s	1f
	move.l	#0x00000010, (a5)
	move.l	#0x07ff07ff, d4
	moveq	#19, d5
1:	move.l	(a4), d0
	and.l	d4, d0
	add.l	d0, d7
	rol.l	#3, d7
	dbra	d5, 1b
	rts
vblank:	move.w	(a5), d0		| until some lines after the start of the next blanking
	btst	#3, d0
	bne.s	vblank
1:	move.w	(a5), d0
	btst	#3, d0
	beq.s	1b
	move.w	#200, d1
	dbra	d1, .
	rts
hand4:	move.w	#4, d4
	bra.s	1f
hand6:	move.w	#6, d4
1:	move.w	(a1), (a0)+		| counter, level, how far the program was
	move.w	d4, (a0)+
	move.w	d3, (a0)+
	rte
"""


def reg(r, v):
    return " move.w #0x%04x, (a5)\n" % (0x8000 | r << 8 | v & 255)


def number(code, a):
    """the long for the control port (2.2)"""
    return (code & 3) << 30 | (a & 0x3fff) << 16 | (code >> 2) << 4 | a >> 14 & 3


def command(code, a):
    return " move.l #0x%08x, (a5)\n" % number(code, a)


def data(*words):
    return "".join(" move.w #0x%04x, (a4)\n" % w for w in words)


def dma(kind, n, source):
    """registers 19 to 23; kind: 0 from memory, 0x80 fill, 0xc0 copy.  source: address of bytes"""
    a = source if kind else source >> 1
    return reg(19, n) + reg(20, n >> 8) + reg(21, a) + reg(22, a >> 8) + reg(23, kind or a >> 16 & 0x7f)


def cartridge(text, country="JUE", line="hand4", frame="hand6", size=0x80000):
    """a0: work memory, a1: counter.  line, frame: the labels of the routines of both interrupts.  Behind the program are random bytes"""
    b = present.program(" lea 0xff0000, a0\n lea 0xc00008, a1\n" + text + " jmp stop\n" + SUBS +
                        " .balign 4\n .ascii \"VECT\"\n .long %s, %s\n" % (line, frame), 0)
    b = bytearray(b + np.random.RandomState(5).bytes(size - len(b)))
    b[0x1f0:0x200] = country.encode().ljust(16)
    at = b.find(b"VECT")
    b[0x70:0x74], b[0x78:0x7c] = b[at + 4:at + 8], b[at + 8:at + 12]
    return bytes(b)


def runs(rom, frames):
    """what both cores did, at the same time"""
    with ThreadPoolExecutor(2) as two:
        return list(two.map(lambda core: core(rom, frames), (present.here, present.there)))


def both(text, frames, *more):
    """the work memory of both as words"""
    return [np.frombuffer(r.ram, ">u2").astype(int) for r in runs(cartridge(text, *more), frames)]


class Group:
    compared = different = 0

    def __init__(self, name):
        self.name, self.n, self.wrong, self.why = name, 0, 0, {}

    def one(self, what, ours, theirs, near=0, known=None):
        """near: numbers may differ by that much.  known: a key of KNOWN, if this can be the reason"""
        self.n += 1
        if ours == theirs or near and abs(ours - theirs) <= near:
            return
        if known:
            self.why[known] = self.why.get(known, 0) + 1
        else:
            self.wrong += 1
            if self.wrong <= 5:
                print("  %s, %s: %s, there %s" % (self.name, what, ours, theirs))

    def end(self):
        print("%-44s %5d compared, %d different%s" % (self.name, self.n, self.wrong, "".join("; %d %s" % (v, k) for k, v in self.why.items())), flush=True)
        Group.compared += self.n
        Group.different += self.wrong


# ---------------------------------------------------------------- counters and status over whole pictures

MODES = [(c, rows, wide) for c, rows in (("JUE", 28), ("E", 28), ("E", 30)) for wide in (0, 1)]


def counters():
    """the ports of counter and status in turn, for three pictures"""
    ports, flags = Group("H and V counter"), Group("VB, HB, F, ODD, DISP on and off")
    for country, rows, wide in MODES:
        for interlace in 0, 2, 6:
            what = "%s, %d rows, H%d, interlace %d" % (country, rows, 32 + 8 * wide, interlace // 2)
            shown = 0x40 if interlace < 6 else 0
            a = both(reg(1, 4 | shown | (8 if rows == 30 else 0)) + reg(12, wide * 0x81 | interlace) + """
	moveq	#2, d1
2:	cmpi.b	#0x80, (a1)
	bne.s	2b
3:	cmpi.b	#0x20, (a1)
	bne.s	3b
	dbra	d1, 2b
	move.w	#0x3eff, d0
1:	move.w	(a1), (a0)+
	move.w	(a5), (a0)+
	moveq	#15, d1			| turns of different length, so that every H is seen
	and.w	d0, d1
	ror.l	d1, d2
	dbra	d0, 1b
""", 16, country)
            jumps, h, steps, at = [], [], [], []
            for words in a:
                pairs = words[:0x7c00].reshape(-1, 2)
                v = pairs[:, 0] >> 8
                step = np.flatnonzero(np.diff(v))
                jumps.append(sorted({"%02x>%02x" % (v[i], v[i + 1]) for i in step if v[i + 1] - v[i] not in (1, 2)}))
                h.append(set(pairs[:, 0] & 255))
                steps.append(int(max(pairs[step, 0] & 255)))
                place = {}
                for name, bit in ("HB", 2), ("VB", 3), ("F", 7), ("ODD", 4):
                    b = pairs[:, 1] >> bit & 1
                    for i in np.flatnonzero(np.diff(b)):
                        place.setdefault((name, int(b[i + 1])), []).append(pairs[i + 1, 0])
                at.append(place)
            ports.one("jumps of V, " + what, *jumps, known="interlace" if interlace else "V30 jumps" if rows == 30 else None)
            for value in sorted(h[0] ^ h[1]):
                step = 0xa5 if wide else 0x85
                ports.one("only one has H = $%02x, " % value + what, value in h[0], value in h[1],
                          known="no E4" if value == 0xe4 and wide else "lost clocks" if step <= value <= step + 6 else None)
            ports.one("H at the step of V, " + what, *steps, near=1)
            for key in sorted(set(at[0]) | set(at[1])):
                one, two = (p.get(key, [0]) for p in at)
                if key[0] == "HB":
                    flags.one("H of %s = %d, " % key + what, *(int(min(x & 255 for x in p)) for p in (one, two)), near=2)
                else:       # within one turn of the loop
                    flags.one("how often %s = %d, " % key + what, len(one), len(two), near=1)
                    lines = [min(x >> 8 for x in p) for p in (one, two)]
                    flags.one("V at %s = %d, " % key + what, *map(int, lines), near=1, known="interlace" if interlace else None)
            flags.one("upper bits, " + what, *("%04x" % np.bitwise_or.reduce(w[1:0x7c00:2] & 0xfc20) for w in a), known="no bits")
    ports.end()
    flags.end()


# ---------------------------------------------------------------- interrupts

def interrupts():
    group = Group("lines and places of the interrupts")
    for wide in 0, 1:
        for n in 0, 1, 7, 10, 127, 223, 224, 255:
            what = "H%d, register 10 = %d" % (32 + 8 * wide, n)
            a = both(reg(1, 0x64) + reg(12, wide * 0x81) + reg(10, n) + " jsr vblank\n jsr vblank\n moveq #0, d3\n" + reg(0, 0x14) + """
	move.b	(a1), d0		| what has waited is taken here
	move.w	#0x2000, sr
	nop
	lea	0xff0000, a0
1:	nop
	bra.s	1b
""", 12)
            seen = [[(int(x[1]), int(x[0])) for x in w[:3 * 450].reshape(-1, 3) if x[1] in (4, 6)] for w in a]
            for i, (one, two) in enumerate(zip(*seen)):
                group.one("level and V of No. %d, " % i + what, (one[0], one[1] >> 8), (two[0], two[1] >> 8))
            for level in 4, 6:
                place = [[x[1] & 255 for x in s if x[0] == level] for s in seen]
                if all(place):
                    group.one("H, level %d, " % level + what, *(int(min(p)) for p in place), near=4, known="F early" if level == 6 else None)
    rnd = random.Random(1)
    values = [rnd.randrange(rnd.choice([3, 20, 100])) for _ in range(400)]
    a = both(reg(1, 0x64) + reg(12, 0x81) + reg(10, 5) + " jsr vblank\n jsr vblank\n lea values, a2\n" + reg(0, 0x14) + """
	move.w	#0x2000, sr
1:	nop
	bra.s	1b
new:	move.w	(a2)+, (a5)		| another number in register 10 each time
	bra	hand4
values:
""" + "".join(" .word 0x%x\n" % (0x8a00 | v) for v in values), 40, "JUE", "new")
    for i, (one, two) in enumerate(zip(*(w[:900].reshape(-1, 3) for w in a))):
        group.one("level and V of No. %d, new numbers" % i, (int(one[1]), int(one[0] >> 8)), (int(two[1]), int(two[0] >> 8)))
    group.end()


def switches():
    """both interrupts wait; then the program switches on.  Compared are the levels and their order"""
    group = Group("interrupts that wait")
    off, high, low = " move.w #0x2700, sr\n", " move.w #0x2500, sr\n", " move.w #0x2000, sr\n"
    line, frame, no_line, no_frame = reg(0, 0x14), reg(1, 0x64), reg(0, 4), reg(1, 0x44)
    go_on = " addq.w #1, d3\n" * 10
    for what, text in {
        "frame on": frame, "line on": line, "line, frame": line + frame, "frame, line": frame + line,
        "line, later frame": line + go_on + frame, "frame, later line": frame + go_on + line,
        "both with a long": " move.l #0x80148164, (a5)\n", "both at level 7, then 0": off + frame + line + go_on + low,
        "both at level 7, then 5, 0": off + frame + line + go_on + high + go_on + low,
        "on and off at level 7": off + frame + no_frame + go_on + low + go_on + frame,
        "status read before": STATUS * 3 + frame, "line on, off, frame on": off + line + no_line + low + frame,
        "on and off at once": frame + no_frame + go_on + frame,
    }.items():
        a = both(reg(1, 0x44) + reg(12, 0x81) + reg(10, 0) + low + " jsr vblank\n jsr vblank\n moveq #0, d3\n" + text + go_on + off, 20)
        group.one(what, *(" ".join(str(x) for x in w[1:30:3] if x in (4, 6)) for w in a), known="on and off" if what == "on and off at once" else None)
    group.end()


# ---------------------------------------------------------------- random programs of accesses

def part_write(rnd, base):
    code = rnd.choice([VRAM] * 3 + [CRAM, VSRAM])
    at = base + rnd.randrange(0x300) if code == VRAM else rnd.randrange(0x80 if code == CRAM else 0x40)
    words = data(*(rnd.getrandbits(16) for _ in range(rnd.randrange(1, 8 if code == VSRAM else 12))))
    n = number(code, at)
    return (command(code, at) if rnd.random() < .7 else " move.w #0x%04x, (a5)\n move.w #0x%04x, (a5)\n" % (n >> 16, n & 0xffff)) + words


def part_long(rnd, base):
    return command(VRAM, base + rnd.randrange(0x300)) + "".join(" move.l #0x%08x, (a4)\n" % rnd.getrandbits(32) for _ in range(rnd.randrange(1, 6)))


def part_step(rnd, base):
    return reg(15, rnd.choice([1, 2, 2, 3, 4, 8, 32, 64, 0, rnd.randrange(40)]))


def part_read(rnd, base):
    return command(FROM_VRAM, base + rnd.randrange(0x300)) + DATA * rnd.randrange(1, 6)


def part_unused(rnd, base):
    """reads of CRAM and VSRAM with the bits that they do not have: those are from the word 4 back in the queue (3.14)"""
    return reg(15, 2) + command(rnd.choice([FROM_CRAM, FROM_VSRAM]), rnd.randrange(0x40)) + DATA * rnd.randrange(1, 6)


def part_colours(rnd, base):
    """the same without those bits"""
    code, bits = rnd.choice([(FROM_CRAM, 0x0eee), (FROM_VSRAM, 0x07ff)])
    return reg(15, 2) + command(code, rnd.randrange(0x40)) + DATA.replace("d0\n", "d0\n and.w #%d, d0\n" % bits, 1) * rnd.randrange(1, 6)


def part_dma(rnd, base):
    code = rnd.choice([VRAM] * 3 + [CRAM, VSRAM])
    source = rnd.choice([rnd.randrange(0x7f000) & ~1, 0x1fff0 + 0x20000 * rnd.randrange(4), 0xff8000 + (rnd.randrange(0x7000) & ~1)])
    n, at = (rnd.randrange(1, 60), base + rnd.randrange(0x300)) if code == VRAM else (rnd.randrange(1, 20), rnd.randrange(0x20) & ~1)
    return dma(0, n, source) + command(code | START, at)


def part_fill(rnd, base):
    return dma(0x80, rnd.randrange(1, 80), 0) + command(VRAM | START, base + rnd.randrange(0x300)) + data(rnd.getrandbits(16)) + " jsr idle\n"


def part_fill_colours(rnd, base):
    return dma(0x80, rnd.randrange(1, 20), 0) + command(rnd.choice([CRAM, VSRAM]) | START, rnd.randrange(0x10)) + data(rnd.getrandbits(16)) + " jsr idle\n"


def part_copy(rnd, base):
    return dma(0xc0, rnd.randrange(1, 80), base + rnd.randrange(0x300)) + command(0x30, base + rnd.randrange(0x300)) + " jsr idle\n"


def part_control(rnd, base):
    """first halves alone, the status between two halves, registers above 23, a register before data, data after a read command"""
    w = [rnd.getrandbits(16) for _ in range(4)]
    at = command(VRAM, base + rnd.randrange(0x300))
    return rnd.choice([
        at + data(w[0]) + " move.w #0x%04x, (a5)\n" % (0x4000 | (base + rnd.randrange(0x300)) & 0x3fff) + data(*w[1:3]),
        " move.w #0x%04x, (a5)\n" % rnd.randrange(0x4000, 0x8000) + STATUS + at + data(*w[:2]),
        reg(rnd.randrange(24, 32), w[0]) + at + data(w[1]),
        at + data(*w[:2]) + reg(7, w[2] & 63) + data(w[3]),
        command(FROM_VRAM, base + rnd.randrange(0x300)) + data(*w[:2])])


KINDS = {
    "writes": [part_write, part_long], "writes with any step": [part_write, part_long, part_step],
    "reads of VRAM": [part_write, part_read, part_step], "reads of CRAM and VSRAM": [part_write, part_unused],
    "DMA": [part_write, part_dma, part_step], "fill": [part_write, part_fill, part_step],
    "copy": [part_write, part_copy, part_step], "fill of CRAM, VSRAM": [part_write, part_fill_colours, part_step],
    "halves, registers": [part_write, part_control],
    "all kinds": [part_write, part_long, part_step, part_read, part_colours, part_dma, part_fill, part_copy, part_control],
    "DMA, then what needs the queue": [part_write, part_step, part_dma, part_fill_colours, part_unused],
}


def sums(texts, wide, shown, frames):
    """runs (text, base) behind each other, each with 1 KB of VRAM from its base on; a number for each"""
    t = reg(1, 0x14 | shown) + reg(12, wide * 0x81) + " move.l #0x40000000, d6\n move.w #0x3fff, d5\n jsr clear\n lea 0xff0000, a6\n lea 0xff8000, a0\n"
    t += " move.w #0x3bff, d1\n moveq #1, d0\n1: mulu #0x6255, d0\n addi.w #0x3619, d0\n move.w d0, (a0)+\n dbra d1, 1b\n"   # something for a DMA there
    for text, base in texts:
        t += " move.l #0x%08x, d6\n move.w #255, d5\n jsr clear\n moveq #0, d7\n" % number(VRAM, base) + text
        t += " move.l #0x%08x, d6\n move.w #255, d5\n jsr sum\n move.l d7, (a6)+\n" % number(FROM_VRAM, base)
    a = both(t + " move.l #0x600dc0de, (a6)\n", frames)
    if any(tuple(w[2 * len(texts):][:2]) != (0x600d, 0xc0de) for w in a):
        raise RuntimeError("the programs did not come to their end")
    return [w[:2 * len(texts)].reshape(-1, 2) @ [0x10000, 1] for w in a]


def programs(count, seed):
    for k, (name, parts) in enumerate(KINDS.items()):
        group = Group("random: " + name)
        rnd = random.Random("%d %d" % (seed, k))
        many = count * (3 if name == "all kinds" else 1)
        texts = []
        for _ in range(many):
            base = rnd.randrange(64) * 0x400
            texts.append(("".join(rnd.choice(parts)(rnd, base) for _ in range(rnd.randrange(3, 9))), base))
        for i in range(0, many, 400):
            for j, (one, two) in enumerate(zip(*sums(texts[i:i + 400], i // 400 & 1 or k & 1, 0x40 * (k >> 1 & 1), 240))):
                group.one("program %d" % (i + j), "%08x" % one, "%08x" % two, known="old word" if name.startswith("DMA, then") else None)
        group.end()


def cases():
    """what the random programs do not have"""
    w = [0x1234, 0x5678, 0x9abc, 0xdef1, 0x2345, 0x6789, 0xabcd, 0xef12]
    fill, idle, at = dma(0x80, 20, 0) + command(VRAM | START, 0x400), " jsr idle\n", command(VRAM, 0x400)
    ten = dma(0, 10, 0x10000)
    long_fill = reg(15, 1) + dma(0x80, 200, 0) + command(VRAM | START, 0x400)
    group = Group("single cases")
    bytes_of = "".join(" move.b #0x%02x, %%s\n" % (0x11 * i) for i in range(1, 7))
    texts = {
        "bytes to C00000": at + bytes_of.replace("%s", "(a4)"), "bytes to C00001": at + bytes_of.replace("%s", "1(a4)"),
        "bytes, odd address": reg(15, 1) + command(VRAM, 0x401) + bytes_of.replace("%s", "(a4)"),
        "bytes to CRAM": command(CRAM, 0) + bytes_of.replace("%s", "1(a4)"),
        "reads of bytes": at + data(*w) + command(FROM_VRAM, 0x400) + (DATA.replace(".w (a4)", ".b (a4)") + DATA.replace(".w (a4)", ".b 1(a4)")) * 2,
        "a byte starts a fill": reg(15, 1) + fill + " move.b #0x5a, (a4)\n" + idle,
        "C00002 and C00006": at.replace("(a5)", "2(a5)") + data(*w[:3]).replace("(a4)", "2(a4)"),
        "a byte to the control port": at + data(w[0]) + " move.b #0x8f, (a5)\n" + data(w[1]),
        "register 15 in mode 4": reg(1, 0x10) + reg(15, 4) + reg(1, 0x14) + at + data(*w),
        "DMA with M1 = 0": reg(1, 4) + ten + command(VRAM | START, 0x400) + data(*w[:3]) + reg(1, 0x14) + command(VRAM, 0x420) + data(w[4]),
        "DMA twice, the length anew": ten + command(VRAM | START, 0x400) + reg(19, 5) + command(VRAM | START, 0x480),
        "DMA over the end of the work memory": dma(0, 40, 0xffffd0) + command(VRAM | START, 0x400),
        "DMA over 128 KB": dma(0, 40, 0x5fff0) + command(VRAM | START, 0x400),
        "DMA over the end of CRAM": dma(0, 40, 0x30000) + command(CRAM | START, 0x60),
        "DMA of length 0": reg(15, 1) + dma(0, 0, 0x20000) + command(VRAM | START, 0x400),
        "DMA with a read code": ten + command(FROM_VRAM | START, 0x400) + command(VRAM, 0x420) + data(*w[:3]),
        "a read command, then a DMA": command(FROM_VRAM, 0x400) + ten + command(VRAM | START, 0x400) + DATA,
        "fill of length 0": reg(15, 1) + dma(0x80, 0, 0) + command(VRAM | START, 0x400) + data(w[0]) + idle,
        "copy of length 0": reg(15, 1) + at + data(*w) + dma(0xc0, 0, 0x400) + command(0x30, 0x500) + idle,
        "copy without its bit 4": reg(15, 1) + at + data(*w) + dma(0xc0, 30, 0x400) + command(VRAM | START, 0x500) + idle,
        "a counter read between two halves": " move.w #0x4400, (a5)\n move.w (a1), d0\n move.w #0, (a5)\n" + data(*w[:3]),
        "a fill waits, then a DMA": fill + dma(0, 5, 0x10000) + command(VRAM | START, 0x440) + data(*w[:3]) + idle,
        "a write command while a fill runs": long_fill + data(w[0]) + command(VRAM, 0x410) + data(*w) + idle,
        "data while a fill runs": long_fill + data(*w[:3]) + idle,
        "codes that do not exist": "".join(command(c, 0x400 + 16 * c) + data(*w[:2]) for c in (2, 6, 7, 9, 10, 11, 12, 13, 14, 15)),
        "CRAM from 1080 on": command(CRAM, 0x1080) + data(*w[:3]), "VSRAM from 48 on": command(VSRAM, 0x48) + data(*w),
        "VSRAM read at 50": command(VSRAM, 0x4c) + data(*w) + command(FROM_VSRAM, 0x50) + DATA,
        "VRAM changed behind the word read ahead": at + data(*w) + command(FROM_VRAM, 0x400) + DATA + ten + command(VRAM | START, 0x400) + DATA,
        "data read between two halves": command(FROM_VRAM, 0x480) + " move.w #0x0400, (a5)\n move.w (a4), d0\n" + command(VRAM, 0x410) + data(*w[:3]),
        "a fill waits, then a write": fill + command(VRAM, 0x440) + data(*w[:3]) + idle,
    }
    known = {"VSRAM read at 50": "64 words", "VRAM changed behind the word read ahead": "ahead", "data read between two halves": "half",
             "a fill waits, then a write": "fill off"}
    for wide, shown in (1, 0), (0, 0x40):
        for name, one, two in zip(texts, *sums([(t, 0x400) for t in texts.values()], wide, shown, 160)):
            group.one(name, "%08x" % one, "%08x" % two, known=known.get(name))
    group.end()


# ---------------------------------------------------------------- how long something takes

def clocks(wide):
    """the clock in the line at which each step of H on the port begins (6.11 to 6.13)"""
    start, at = {}, 0
    for half in range(2 * (420 if wide else 342)):
        dot = half // 2
        h = (0x14a + dot if dot < 35 else 0x1c9 + dot - 35) if wide else (0x10a + dot if dot < 30 else 0x1d2 + dot - 30)
        start.setdefault((h & 0x1ff) >> 1, at)
        at += (5 if 78 <= half < 146 and (half - 78) % 17 < 15 else 4) if wide else 5
    return start


def times():
    """the counter before and after, at 12 places of a line; means, in clocks of the 68000.  They may differ by as much as 12 places are too few, and
    by what no document tells: how long the way to a place is (18.11).  The present core is a little slower with it"""
    group = Group("times")
    delays = range(0, 36, 3)
    poll = "3: move.w (a5), d0\n btst #1, d0\n bne.s 3b\n"
    ops = []
    for name, code, back in ("VRAM", VRAM, FROM_VRAM), ("CRAM", CRAM, FROM_CRAM), ("VSRAM", VSRAM, FROM_VSRAM):
        ops += [("%d words to %s" % (n, name), command(code, 0), " move.w d2, (a4)\n" * n, 16, None) for n in (1, 4, 5, 8, 40)]
        ops += [("%d longs to %s" % (n, name), command(code, 0), " move.l d2, (a4)\n" * n, 16, None) for n in (1, 2, 10)]
        why = "two reads" if back == FROM_VRAM else None
        ops += [("%d reads of %s" % (n, name), "", command(back, 0) + " move.w (a4), d0\n" * n, 16, why) for n in (1, 4)]
        ops += [("DMA of %d words to %s" % (n, name), dma(0, n, 0xff8000), command(code | START, 0), 9, "DMA start") for n in (1, 4, 5, 40, 100)]
    ops += [("1000 words to VRAM", command(VRAM, 0), " move.w #999, d0\n3: move.w d2, (a4)\n dbra d0, 3b\n", 40, None)]
    ops += [("fill of %d" % n, dma(0x80, n, 0), command(VRAM | START, 0x100) + " move.w d2, (a4)\n" + poll, 15, None) for n in (1, 100, 400)]
    ops += [("copy of %d" % n, dma(0xc0, n, 0x1000), command(0x30, 0x100) + poll, 15, None) for n in (1, 100, 400)]
    for what, wide, shown, line in ("H40, picture", 1, 0x40, 0x20), ("H32, picture", 0, 0x40, 0x20), ("H40, blanking", 1, 0x40, 0xe2):
        t = reg(1, 0x14 | shown) + reg(12, wide * 0x81)
        for _, before, op, _, _ in ops:
            for d in delays:
                t += before + "1: cmpi.b #%d, (a1)\n bne.s 1b\n2: cmpi.b #%d, (a1)\n bne.s 2b\n" % (line - 2, line) + " nop\n" * d
                t += " move.w (a1), d6\n" + op + " move.w (a1), d7\n move.w d6, (a0)+\n move.w d7, (a0)+\n jsr idle\n"
        table, means = clocks(wide), []
        for w in both(t + " move.w #0x600d, (a0)\n", len(ops) * len(delays) + 40):
            n = 2 * len(ops) * len(delays)
            if w[n] != 0x600d:
                raise RuntimeError("the times did not come to their end")
            at = np.array([(x >> 8) * 3420 + table[x & 255] for x in w[:n]])
            means.append((((at[1::2] - at[::2]) % (262 * 3420)) / 7).reshape(len(ops), -1).mean(1))
        for (name, _, _, near, known), one, two in zip(ops, *means):
            group.one("%s, %s" % (name, what), round(one, 1), round(two, 1), near=near, known=known)
    group.end()


def shown():
    """which line is the first to show what the routine of a line interrupt writes, after some waiting"""
    group = Group("first line that shows a write")
    writes = {
        "horizontal scroll": (command(VRAM, 0xf000) + data(4), command(VRAM, 0xf000) + data(0)),
        "colour": (command(CRAM, 2) + data(0xeee), command(CRAM, 2) + data(0xe)),
        "base of plane A": (reg(2, 0x28), reg(2, 0x30)), "DISP": (reg(1, 0x24), reg(1, 0x64)),
        "table of the horizontal scroll": (reg(13, 0x38), reg(13, 0x3c)),
    }
    start = reg(2, 0x30) + reg(4, 7) + reg(5, 0x70) + reg(13, 0x3c) + reg(16, 1) + """
	move.l	#0x40000000, d6
	move.w	#0x3fff, d5
	jsr	clear
	move.l	#0x40200000, (a5)	| cell 1: upright stripes of colours 1 and 2
	moveq	#7, d1
1:	move.l	#0x11112222, (a4)
	dbra	d1, 1b
	move.l	#0x40000003, (a5)	| plane A at C000 is full of it
	move.w	#0x7ff, d1
1:	move.w	#1, (a4)
	dbra	d1, 1b
""" + command(VRAM, 0xe000) + data(8, 8) + command(CRAM, 0) + data(0, 0xe, 0xe0) + reg(10, 100) + reg(0, 0x14) + reg(1, 0x64) + """
	move.w	#0x2000, sr
1:	stop	#0x2000
	bra.s	1b
"""
    for wide in 0, 1:
        for name, (change, back) in writes.items():
            for wait in 0, 9:
                t = "line:\n" + " nop\n" * wait + change + reg(10, 255) + " rte\nframe:\n" + back + reg(10, 100) + " rte\n"
                pictures = [r.pictures[-1] for r in runs(cartridge(reg(12, wide * 0x81) + start + t, "JUE", "line", "frame"), 14)]
                first = [next((y for y in range(60, 200) if (p[y] != p[50]).any()), 0) for p in pictures]
                group.one("%s, H%d, after %d nop" % (name, 32 + 8 * wide, wait), *first, known="late colour" if name == "colour" and wait == 9 else None)
    group.end()


def main():
    count, seed = (int(v) for v in (sys.argv[1:] + ["400", "1"][len(sys.argv) - 1:]))
    counters()
    interrupts()
    switches()
    programs(count, seed)
    cases()
    times()
    shown()
    print("%d compared, %d different" % (Group.compared, Group.different))
    return Group.different != 0


if __name__ == "__main__":
    sys.exit(main())
