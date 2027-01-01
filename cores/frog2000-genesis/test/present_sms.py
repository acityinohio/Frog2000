#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""present_sms.py: Master System and Game Gear, this core beside the present one, with Z80 programs of our own.

What present.py says of the two cores holds here: the present one is a black box and no judge.  Pictures are compared with a third
opinion, model() below, which was written from ../facts/sms.md alone.  This core has to be the same as the model.  The present one has to be the
same as this core, or as the model with some of the differences in KNOWN, which are the ones that were looked at: there the facts are on the side of
this core, or nobody knows.  Anything else is counted as different and printed.

Needs what present.py needs, and z80asm.  Takes about half a minute.  Returns 1 if anything is different.

Written from: ../facts/sms.md; the numbers of the facts stand beside the checks.  No source of an emulator was read for it.
"""
import os
import subprocess
import sys
import tempfile

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import present  # noqa: E402

KNOWN = {	# what the present core does, and the fact that is against it
    "zoom": "sprites of double size with an odd y begin one line too early (8.3)",
    "column": "sprites that touch in the hidden left column are not noted (nobody says)",
    "wide-table": "both bits for the height: the table of 32 rows, but 192 lines (5.7: as if none was set)",
    "low-sprites": "240 lines: sprites with y from E0 on are missing at the bottom (8.5), but noted if they touch below it",
    "gear-columns": "Game Gear: register 0 bit 7 does nothing (7.9: its last two columns stand still)",
    "gear-limit": "Game Gear: sprites left of the screen do not count for the limit of eight (8.11)",
    "gear-flags": "Game Gear: what touches left of the screen is not noted (8.12)",
    "mirror": "whether sprites touch is looked up with their dots from right to left (8.12: dots that lie on each other)",
    "flags-early": "flags of the sprites are there while the line is drawn (6.20: when it is over)",
    "flags-off": "too many sprites are noted with the display off (8.18: seen on the Genesis only)",
    "scroll-up": "register 9 counts from the next line on (7.5: from the next picture on)",
    "old-colours": "old modes: other fixed colours, and the same ones on the Game Gear (9.11: nobody says which, 9.12)",
    "text": "text begins at dot 8 (9.5: at dot 6)",
    "cable": "Game Gear: ports 1 to 7 read 0 (12.8)",
    "latch": "Game Gear: the first byte of a colour and the byte ahead are one: whatever the data port moves replaces it (4.10: it waits)",
    "japan": "the pins of port 3F answer in a Japanese game, too (10.14)",
}
seen, compared, different = {}, 0, 0
E = 12			# pictures for each scene


def known(*names):
    for n in names:
        seen[n] = seen.get(n, 0) + 1


class Group:
    def __init__(self, name):
        self.name, self.n, self.bad = name, 0, 0

    def same(self, what, a, b, detail=True):
        self.n += 1
        if a != b:
            self.bad += 1
            if self.bad < 8:
                print("  different: %s%s" % (what, ": %s, %s" % (a, b) if detail else ""))

    def end(self):
        global compared, different
        print("%-44s %5d compared, %d different" % (self.name, self.n, self.bad), flush=True)
        compared += self.n
        different += self.bad


# ---------------------------------------------------------------- programs

HEAD = """
	org	0
	di
	im	1
	ld	sp, 0xdff0
	jp	start
	ds	0x20 - $
	ret
	ds	0x38 - $
	jp	IRQ
	ds	0x66 - $
	push	af		; PAUSE: counted at C014
	ld	a, (0xc014)
	inc	a
	ld	(0xc014), a
	pop	af
	retn
irq:	push	af		; the frame: status at C010, counted at C012
	in	a, (0xbf)
	ld	(0xc010), a
	push	hl
	ld	hl, (0xc012)
	inc	hl
	ld	(0xc012), hl
	pop	hl
	pop	af
	ei
	reti
reg:	out	(0xbf), a	; a: the value, b: 80 and the register
	ld	a, b
	out	(0xbf), a
	ret
until:	ld	hl, (0xc012)	; until picture de
	or	a
	sbc	hl, de
	jr	c, until
	ret
regs:	ld	bc, 0x0b80	; the eleven registers from hl on
regs1:	ld	a, (hl)
	out	(0xbf), a
	ld	a, c
	out	(0xbf), a
	inc	hl
	inc	c
	djnz	regs1
	ret
colours:xor	a		; 64 bytes from hl on
	out	(0xbf), a
	ld	a, 0xc0
	out	(0xbf), a
	ld	bc, 0x40be
	otir
	ret
memory:	xor	a		; 16 KB from 8000 on
	out	(0xbf), a
	ld	a, 0x40
	out	(0xbf), a
	ld	hl, 0x8000
	ld	bc, 0x00be
	ld	d, 64
memory1:otir
	dec	d
	jr	nz, memory1
	ret
"""
TAIL = """
done:	ld	a, 0x99
	ld	(0xc002), a
stop:	jr	stop
"""


def assemble(text):
    with tempfile.TemporaryDirectory() as d:
        with open(d + "/p.s", "w") as f:
            f.write(text)
        subprocess.run(["z80asm", "-o", d + "/p", d + "/p.s"], check=True)
        with open(d + "/p", "rb") as f:
            return f.read()


def program_z80(text, kind="sms", size=0x8000, data=(), region=None, board="SEGA", irq="irq"):
    """a cartridge: head, this text, a loop for ever; data: pairs of an address in the file and bytes.  The head of the file is as the start
    program wants it (14.1).  At 4000 there is bank 1, at 8000 bank 2 of 16 KB"""
    b = bytearray(assemble(HEAD.replace("IRQ", irq) + text + TAIL))
    assert len(b) <= 0x4000 or size == 0x8000 and len(b) < 0x7000, len(b)
    if size > 0xc000 and board == "SEGA":	# so that chance in the data does not look like another board (cartridges.md 9)
        b += b"\x32\xff\xff" * 64
    b += bytes(size - len(b))
    for at, d in data:
        b[at:at + len(d)] = d
    code = {0x8000: 12, 0x20000: 15, 0x40000: 0, 0x80000: 1}[size]
    b[0x7ff0:0x8000] = b"TMR SEGA" + bytes(7) + bytes([(region or (7 if kind == "gg" else 4)) << 4 | code])
    s = sum(b[:0x7ff0]) + sum(b[0x8000:]) & 0xffff
    b[0x7ffa:0x7ffc] = bytes([s & 255, s >> 8])
    return bytes(b)


def both(rom, frames, kind, buttons=()):
    r = present.here(rom, frames, buttons, kind), present.there(rom, frames, buttons, kind)
    for x in r:
        if x.ram[2] != 0x99:
            raise RuntimeError("a program did not get to its end")
    return r


def steps(p, kind):
    """the present core gives 5 and 6 bits a colour: back to the steps of the machine"""
    return np.rint(p * (15 if kind == "gg" else 3)).astype(int)


def equal(p, q):
    """the present core cuts the left column off when it is hidden"""
    if q.shape[1] == 248 and p.shape[1] == 256:
        p = p[:, 8:]
    return p.shape == q.shape and bool((p == q).all())


# ---------------------------------------------------------------- the third opinion: mode 4 as parts 5, 7 and 8 of the facts have it

def model(r, c, v, kind, odd=()):
    """registers, colours as 64 bytes, picture memory: the picture in steps, and the flags of the sprites of each line"""
    gear = kind == "gg"
    bits = np.unpackbits(v.reshape(512, 8, 4, 1), axis=3).astype(int)
    tile = sum(bits[:, :, k] << k for k in range(4))						# 7.2
    v = v.astype(int)
    lines = {0x10: 224, 0x08: 240}.get(r[1] & 0x18, 192) if r[0] & 6 == 6 else 192			# 5.7
    high = lines > 192 or "wide-table" in odd and r[0] & 6 == 6 and r[1] & 0x18 == 0x18
    if gear:
        colour = np.array([[c[2 * i] & 15, c[2 * i] >> 4, c[2 * i + 1] & 15] for i in range(32)])	# 4.10
    else:
        colour = np.array([[c[i] >> k & 3 for k in (0, 2, 4)] for i in range(32, 64)])		# 4.9; the second 32 went over the first
    out, flags, border = np.zeros((lines, 256), int), [0] * lines, 16 + (r[7] & 15)
    names = (r[2] & 12) << 10 | 0x700 if high else (r[2] & 14) << 10					# 5.1, 5.6
    table, size, zoom = (r[5] & 0x7e) << 7, 16 if r[1] & 2 else 8, 1 + (r[1] & 1)
    for y in range(lines):
        if not r[1] & 0x40:
            out[y] = border
            continue
        scroll = 0 if r[0] & 0x40 and y < 16 else r[8]						# 7.8
        back, front = np.full(264, border), np.zeros(264, bool)
        for column in range(32):
            still = r[0] & 0x80 and column >= 24 and not (gear and "gear-columns" in odd)		# 7.9
            row = (y if still else y + r[9]) % (256 if high else 224)				# 7.4, 7.15
            at = names + row // 8 * 64 + (column - (scroll >> 3)) % 32 * 2
            n = v[at] | v[at + 1] << 8
            t = tile[n & 511, row & 7 ^ (7 if n & 0x400 else 0)]
            t = t[::-1] if n & 0x200 else t
            x = (scroll & 7) + column * 8								# 7.12
            back[x:x + 8], front[x:x + 8] = t + (16 if n & 0x800 else 0), (t > 0) & (n >> 12 & 1 > 0)
        sprite, taken, found, first = np.zeros(256, int), set(), 0, 8 if "column" in odd and r[0] & 0x20 else 0
        for i in range(64):
            top = v[table + i]
            if top == 0xd0 and not high:								# 8.4, 8.15
                break
            if "low-sprites" in odd and top >= 0xe0 and y >= 224:
                continue
            d = (y - (top & 0xfe if zoom == 2 and "zoom" in odd else top) - 1) & 255		# 8.3, 8.5
            x = v[table + 128 + 2 * i] - (r[0] & 8)						# 8.6
            if d >= size * zoom or gear and "gear-limit" in odd and x < 40:
                continue
            if found == 8:										# 8.11
                flags[y] |= 0x40
                break
            found += 1
            n = v[table + 129 + 2 * i] & (0xfe if size == 16 else 0xff)				# 8.7
            dots = np.repeat(tile[(256 if r[6] & 4 else 0) + n + d // zoom // 8, d // zoom & 7], zoom)
            for k, dot in enumerate(dots):
                if dot and 0 <= x + k < 256 and not sprite[x + k]:					# 8.10
                    sprite[x + k] = dot
            here = {x + k for k, dot in enumerate(dots[::-1] if "mirror" in odd else dots) if dot and first <= x + k < 256}
            flags[y] |= 0x20 if here & taken else 0							# 8.12
            taken |= here
        out[y] = np.where((sprite > 0) & ~front[:256], 16 + sprite, back[:256])			# 8.13
        if r[0] & 0x20:										# 7.10
            out[y, :8] = border
    if gear:											# 12.1
        out = out[(lines - 144) // 2:(lines + 144) // 2, 48:208]
    return colour[out], flags


SCENES = """
start:	ld	a, 0xa0
	ld	b, 0x81
	call	reg
	ei
next:	ld	hl, (0xc020)	; the number of the scene: 12 pictures for each
	add	hl, hl
	add	hl, hl
	ld	d, h
	ld	e, l
	add	hl, hl
	add	hl, de
	ex	de, hl
	call	until
	di
	ld	a, 0xa0
	ld	b, 0x81
	call	reg
	ld	a, (0xc020)
	add	a, 2
	ld	(0xffff), a
	ld	hl, (0xc020)	; 128 bytes for each at 4000: registers, at 10 the colours
	ld	h, l
	ld	l, 0
	srl	h
	rr	l
	ld	de, 0x4010
	add	hl, de
	push	hl
	call	colours
	ei
	call	memory
	pop	hl
	ld	de, -16
	add	hl, de
	di
	call	regs
	ei
	ld	hl, (0xc012)
	ld	de, 3
	add	hl, de
	ex	de, hl
	call	until
	ld	hl, (0xc020)
	ld	de, 0xc100
	add	hl, de
	ld	a, (0xc010)	; the status after a whole picture
	ld	(hl), a
	ld	hl, 0xc020
	inc	(hl)
	ld	a, (hl)
	cp	NUMBER
	jr	nz, next
"""


def show(scenes, kind, region=None):
    """whole pictures: for both cores a list of pictures and one of the status after each"""
    r = ([], []), ([], [])
    for at in range(0, len(scenes), 6):
        part = scenes[at:at + 6]
        data = [(0x4000 + 128 * i, bytes(r) + bytes(5) + bytes(c)) for i, (r, c, v) in enumerate(part)]
        data += [(0x8000 + 0x4000 * i, bytes(v)) for i, (r, c, v) in enumerate(part)]
        rom = program_z80(SCENES.replace("NUMBER", str(len(part))), kind, 0x20000, data, region)
        for x, (pictures, status) in zip(both(rom, E * len(part) + 2, kind), r):
            pictures += [steps(x.pictures[E * i + E - 2], kind) for i in range(len(part))]
            status += x.ram[0x100:0x100 + len(part)]
    return r


def scene(rng, height=0):
    """chance, but with sprites where they meet"""
    n = lambda k: int(rng.integers(0, k))  # noqa: E731
    v = rng.integers(0, 256, 0x4000, dtype=np.uint8)
    for _ in range(n(3)):
        v &= rng.integers(0, 256, 0x4000, dtype=np.uint8)
    r = [6 | n(8) << 5 | n(2) << 3, 0xe0 | n(4) | height, 0xf0 | n(16), 0xff, 0xff, 0x80 | n(128), 0xf8 | n(8), 0xf0 | n(16), n(256), n(256), 0xff]
    s, far = (r[5] & 0x7e) << 7, int(rng.choice([1, 40, 208, 256]))
    v[s:s + 64] = rng.integers(0, far, 64) + n(200) & 255
    v[s:s + 64][v[s:s + 64] == 0xd0] = 0xd1
    if height == 8:
        v[s:s + 4] = rng.integers(0xe0, 0xf0, 4)
    if n(3) == 0:
        v[s + 8 + n(56)] = 0xd0
    return r, rng.integers(0, 256, 64, dtype=np.uint8), v


ODD = {"sms": ("zoom", "mirror", "column", "wide-table", "low-sprites"), "gg": ("zoom", "wide-table", "low-sprites", "gear-columns", "gear-limit")}


def total(flags):
    return 0x9f | (0x20 if any(f & 0x20 for f in flags) else 0) | (0x40 if any(f & 0x40 for f in flags) else 0)


def name_them(s, kind, picture, flags):
    """count the names without which the model would not be as the present core is"""
    for n in ODD[kind]:
        p, f = model(*s, kind, [o for o in ODD[kind] if o != n])
        if not equal(p, picture) or kind == "sms" and f != flags:
            known(n)


def pictures(name, kind, scenes, region=None):
    g = Group(name)
    (ours, status), (theirs, status2) = show(scenes, kind, region)
    for i, s in enumerate(scenes):
        what = "%d, registers %s" % (i, bytes(s[0]).hex())
        (m, flags), (m2, flags2) = model(*s, kind), model(*s, kind, ODD[kind])
        g.same(what + ", this core and the facts", equal(ours[i], m), True)
        g.same(what + ", status of this core and the facts", status[i], total(flags))
        g.same(what + ", the present core", equal(m2, theirs[i]), True)
        high = s[0][1] & 0x18
        if kind == "sms" and high in (0, 0x10):
            g.same(what + ", status of the present core", status2[i], total(flags2))
        elif status[i] != status2[i]:
            known("gear-flags" if kind == "gg" else "wide-table" if high == 0x18 else "low-sprites")
        if not equal(m, m2) or kind == "sms" and flags != flags2:
            name_them(s, kind, m2, flags2)
    g.end()


# ---------------------------------------------------------------- the old modes: the numbers of the colours

def old_modes(rng):
    g = Group("the modes of the TMS9918A")
    n = lambda k: int(rng.integers(0, k))  # noqa: E731
    colours = rng.integers(0, 256, 64, dtype=np.uint8)
    v = np.zeros(0x4000, np.uint8)
    v[0x3f00] = 0xd0
    test = show([([0, 0xe0, 14, 0, 0, 0x7e, 7, 1 + i, 0, 0, 0xff], colours, v) for i in range(15)], "sms")[1][0]
    number = {tuple(p[90, 90]): i + 1 for i, p in enumerate(test)}	# the present core has 15 different ones in steps of the Master System
    known("old-colours")
    scenes = []
    for m0, m1 in ((0, 0), (2, 0), (0, 8), (0, 16)):
        for k in range(3):
            v = rng.integers(0, 256, 0x4000, dtype=np.uint8) & rng.integers(0, 256, 0x4000, dtype=np.uint8)
            r = [m0, 0xe0 | m1 | k, n(16), 0x7f | n(2) << 7 if m0 else n(256), 3 | n(2) << 2 if m0 else n(8), n(128), n(8), n(16) << 4 | 1 + n(15), 0, 0, 0xff]
            s = r[5] << 7
            v[s:s + 128:4] = 2 * rng.integers(0, 128, 32)			# even: see "zoom"
            v[s:s + 128:4][v[s:s + 128:4] == 0xd0] = 0xd2
            if k == 1:
                v[s + 3:s + 128:4] &= 0x7f		# the present core draws no large sprite that is more than half behind the left edge
            scenes.append((r, colours, v))
    # this core as colours of the machine, by the formula in part 9 of the facts
    fixed = {}
    for i, t in enumerate(((0, 0, 0), (33, 200, 66), (94, 219, 120), (84, 86, 237), (125, 118, 252), (212, 81, 77), (66, 236, 245), (252, 85, 84),
                           (255, 121, 120), (212, 192, 84), (230, 205, 128), (33, 175, 59), (201, 92, 186), (204, 204, 204), (255, 255, 255))):
        fixed[i + 1] = tuple(int(np.rint(np.rint(x / 17) / 5)) for x in t)
    (ours, _), (theirs, _) = show(scenes, "sms")
    for i, (p, q) in enumerate(zip(ours, theirs)):
        q = np.array([fixed[number[tuple(x)]] for x in q.reshape(-1, 3)]).reshape(q.shape)
        if scenes[i][0][1] & 16:
            q = np.concatenate((q[:, 2:], q[:, :2]), 1)
            known("text")
        g.same("registers %s" % bytes(scenes[i][0]).hex(), equal(p, q), True)
    g.end()


# ---------------------------------------------------------------- lines: a register is written while the picture is on its way

RASTER = """
start:	ld	a, 0xa0
	ld	b, 0x81
	call	reg
	ld	a, 2
	ld	(0xffff), a
	call	memory
picture:in	a, (0x7e)
	cp	0xf0
	jr	nz, picture
	ld	hl, 0x4000	; everything as it was
	call	regs
	ld	hl, 0x4010
	call	colours
	ld	a, (0xc020)	; 8 bytes at 4100 for each picture: command, data and whether there is any, time
	ld	l, a
	ld	h, 0
	add	hl, hl
	add	hl, hl
	add	hl, hl
	ld	de, 0x4100
	add	hl, de
	push	hl
	pop	ix
line:	in	a, (0x7e)
	cp	41
	jr	nz, line
	ld	b, (ix+4)
wait:	djnz	wait
	ld	a, (ix+0)
	out	(0xbf), a
	ld	a, (ix+1)
	out	(0xbf), a
	bit	0, (ix+3)
	jr	z, no
	ld	a, (ix+2)
	out	(0xbe), a
no:	ld	hl, 0xc020
	inc	(hl)
	ld	a, (hl)
	cp	NUMBER
	jr	nz, picture
	jp	done
"""


def raster(rng):
    g = Group("registers and colours written in a line")
    v, c = rng.integers(0, 256, 0x4000, dtype=np.uint8), rng.integers(0, 256, 64, dtype=np.uint8)
    v[0x3f00:0x3f40] = np.arange(64) * 3
    r = [6, 0xe0, 0xff, 0xff, 0xff, 0xff, 0xfb, 0xf3, 0x0b, 0x12, 0xff]
    cases, data = [], []
    for reg, value in ((0, 0x0e), (0, 0x86), (1, 0xa0), (1, 0xe2), (2, 0xf1), (5, 0xbf), (6, 0xff), (8, 0x55), (9, 0x66)):
        after = list(r)
        after[reg] = value
        for time, line in ((3, 42), (20, 43), (38, 44)):	# the second byte comes 140, 370 or 600 clocks after line 41 began; a line has 228
            cases.append((reg, line, (after, c, v)))
            data.append((value, 0x80 | reg, 0, 0, time))
    after = c.copy()
    after[32 + 7] ^= 0x15
    cases.append((-1, 43, (r, after, v)))
    data.append((7, 0xc0, int(after[32 + 7]), 1, 20))
    base = model(r, c, v, "sms")[0]
    at = [(0x4000, bytes(r)), (0x4010, bytes(c)), (0x8000, bytes(v))] + [(0x4100 + 8 * i, bytes(d)) for i, d in enumerate(data)]
    a, b = both(program_z80(RASTER.replace("NUMBER", str(len(data))), "sms", 0x20000, at), len(data) + 14, "sms")
    # the picture in which the program came to its end is the one of the last case; how many there were after it is found by the first case
    for name, x in (("this core", a), ("the present core", b)):
        want = []
        for reg, line, s in cases:
            p = np.where(np.arange(192)[:, None, None] < line, base, model(*s, "sms")[0])
            if reg == 9 and x is a:						# 7.5
                p = base
            want.append(p)
        got = [steps(p, "sms") for p in x.pictures]
        first = next((i for i in range(len(got) - len(want) + 1) if equal(got[i], want[0])), None)
        g.same(name + ": the first case is found", first is not None, True)
        for i, (reg, line, s) in enumerate(cases):
            g.same("%s: register %d from line %d on" % (name, reg, line), first is not None and equal(got[first + i], want[i]), True)
            if reg == 9 and x is b:
                known("scroll-up")
    g.end()


# ---------------------------------------------------------------- lines: counters, interrupts, flags

COUNTERS = """
start:	ld	a, 6
	ld	b, 0x80
	call	reg
	ld	a, R1
	ld	b, 0x81
	call	reg
	ld	c, 4
c1:	in	a, (0xbf)
	rlca
	jr	nc, c1
	dec	c
	jr	nz, c1
	ld	hl, 0xc100	; what the line counter reads when F comes, 32 times
	ld	c, 32
c2:	in	a, (0xbf)
	rlca
	jr	nc, c2
	in	a, (0x7e)
	ld	(hl), a
	inc	hl
	ld	b, c		; not always in the same clock
c3:	djnz	c3
	dec	c
	jr	nz, c2
	ld	hl, 0xc200	; all values of the line counter, one after the other
	ld	bc, 700
	in	a, (0x7e)
	ld	d, a
c4:	in	a, (0x7e)
	cp	d
	jr	z, c4
	ld	(hl), a
	ld	d, a
	inc	hl
	dec	bc
	ld	a, b
	or	c
	jr	nz, c4
"""
# each interrupt writes the line counter and the status
INTERRUPTS = """
note:	push	af
	push	hl
	ld	hl, (0xc030)
	in	a, (0x7e)
	ld	(hl), a
	inc	l
	in	a, (0xbf)
	ld	(hl), a
	inc	l
	jr	z, full
	ld	(0xc030), hl
full:	pop	hl
	pop	af
	ei
	reti
values:	db	0, 1, 2, 7, 8, 50, 95, 96, 97, 0xbe, 0xbf, 0xc0, 0xc1, 0xdf, 0xe0, 0xff
start:	xor	a		; no sprites
	out	(0xbf), a
	ld	a, 0x7f
	out	(0xbf), a
	ld	b, 64
	ld	a, 0xe8
s1:	out	(0xbe), a
	djnz	s1
	ld	a, 0x16
	ld	b, 0x80
	call	reg
	ld	hl, 0xc100
	ld	(0xc030), hl
	ld	ix, values
s2:	ld	a, (ix+0)
	inc	ix
	ld	b, 0x8a
	call	reg
	ld	a, R1
	ld	b, 0x81
	call	reg
	ld	c, 3
s3:	in	a, (0xbf)
	rlca
	jr	nc, s3
	dec	c
	jr	nz, s3
	ei
s4:	in	a, (0x7e)
	cp	0x60
	jr	nz, s4
s5:	in	a, (0x7e)
	cp	0xf8
	jr	nz, s5
	di
	ld	hl, (0xc030)
	ld	l, 0
	inc	h
	ld	(0xc030), hl
	ld	a, h
	cp	0xd1
	jr	nz, s2
"""
FLAGS = """
start:	ld	a, 2
	ld	(0xffff), a
	call	memory
	ld	hl, 0x4000
	call	regs
	ld	b, 3
f1:	in	a, (0x7e)
	cp	0xfe
	jr	nz, f1
f2:	in	a, (0x7e)
	cp	0xff
	jr	nz, f2
	djnz	f1
	in	a, (0xbf)
	ld	hl, 0xc200
	ld	d, 0xff
	ld	bc, 0xc0bf
f3:	in	a, (0x7e)
	cp	d
	jr	z, f3
	ld	d, a
	in	a, (c)
	ld	(hl), a
	inc	hl
	djnz	f3
"""


def counters(rng):
    g = Group("line counter, interrupts, flags")
    for kind in ("sms", "gg"):
        for r1, f in ((0xe0, 0xc1), (0xf0, 0xe1), (0xe8, 0xf1)):
            a, b = (x.ram for x in both(program_z80(COUNTERS.replace("R1", hex(r1)), kind), 60, kind))
            g.same("line counter where F comes (6.12)", set(a[0x100:0x120]), {f})
            g.same("the present core", set(b[0x100:0x120]), {f})
            for i in range(700):
                g.same("line counter (6.21)", a[0x200 + i], b[0x200 + i])
            a, b = (x.ram for x in both(program_z80(INTERRUPTS.replace("R1", hex(r1 & 0xbf)), kind, irq="note"), 100, kind))
            for i in range(16):
                a1, b1 = a[0x100 + 256 * i:0x200 + 256 * i], b[0x100 + 256 * i:0x200 + 256 * i]
                if a1 != b1 and [x & 0xbf for x in a1[1::2]] == [x & 0xbf for x in b1[1::2]]:
                    known("flags-off")
                    b1 = a1
                g.same("interrupts of a picture, value %d of register 10 (6.14)" % i, a1.hex(), b1.hex())
    for i in range(6):			# the status of each line: this core one line later (6.20)
        r, c, v = s = scene(rng)
        kind = "gg" if i == 5 else "sms"
        a, b = (x.ram[0x200:0x2c0] for x in both(program_z80(FLAGS, kind, 0x20000, [(0x4000, bytes(r)), (0x8000, bytes(v))]), 14, kind))
        want, (p, odd) = model(*s, kind)[1], model(*s, kind, ODD["sms"])
        for n in range(1, 191):
            g.same("this core, flags read when line %d began (6.20, 8.11, 8.12)" % (n + 1), a[n + 1] & 0x60, want[n])
            if kind == "sms":
                g.same("the present core, flags read when line %d began" % n, b[n] & 0x60, odd[n])
        known("flags-early")
        if kind == "sms" and want != odd:
            name_them(s, kind, p, odd)
        if i == 0:			# the same with the display off (8.18)
            a, b = (x.ram[0x200:0x2c0] for x in both(program_z80(FLAGS, kind, 0x20000, [(0x4000, bytes([r[0], 0xa0] + r[2:])), (0x8000, bytes(v))]), 14, kind))
            g.same("this core, flags with the display off (8.18)", [x & 0x60 for x in a[1:191]], [0] * 190)
            known("flags-off") if any(x & 0x60 for x in b[1:191]) else None
    g.end()


# ---------------------------------------------------------------- ports

PORTS = """
start:	ld	a, 0xff
	out	(0x3f), a
	ld	hl, 0xc100	; a read of each port, in the lines below the picture
	ld	b, 2
p1:	in	a, (0x7e)
	cp	0xd0
	jr	nz, p1
p2:	in	a, (0x7e)
	cp	0xe0
	jr	nz, p2
	djnz	p1
	in	a, (0xbf)
	ld	c, b
p3:	in	a, (c)
	ld	(hl), a
	inc	hl
	inc	c
	jr	nz, p3
p4:	ld	a, b		; port 3F: each value, then DC and DD
	out	(0x3f), a
	ld	l, a
	in	a, (0xdc)
	ld	(hl), a
	inc	h
	in	a, (0xdd)
	ld	(hl), a
	dec	h
	djnz	p4
	ld	a, 0xff
	out	(0x3f), a
	ld	c, 0		; which ports lead to the picture chip: address 10xx by BF, then twice by the port
p5:	ld	a, c
	out	(0xbf), a
	ld	a, 0x50
	out	(0xbf), a
	ld	a, 0x5a
	out	(c), a
	ld	a, 0xa5
	out	(c), a
	in	a, (0xbf)
	inc	c
	jr	nz, p5
	xor	a
	out	(0xbf), a
	ld	a, 0x10
	out	(0xbf), a
	ld	hl, 0xc400
	ld	bc, 0x00be
	inir
	ld	a, 1		; the FM unit: nobody is there
	out	(0xf2), a
	in	a, (0xf2)
	ld	(hl), a
"""
PADS = """
start:	ld	hl, 0xc100
	ld	a, 0x99
	ld	(0xc002), a
	in	a, (0xbf)
a1:	in	a, (0xbf)
	rlca
	jr	nc, a1
	in	a, (0xdc)
	ld	(hl), a
	inc	l
	in	a, (0xdd)
	ld	(hl), a
	inc	l
	in	a, (0)
	ld	(hl), a
	inc	l
	ld	a, (0xc014)
	ld	(hl), a
	inc	l
	jr	nz, a1
	inc	h
	jr	a1
"""


def ports():
    g = Group("ports, pads, country")
    for kind, region in (("sms", 4), ("sms", 3), ("gg", 7), ("gg", 5)):
        a, b = (x.ram for x in both(program_z80(PORTS, kind, region=region), 14, kind))
        for port in range(256):
            x, y = a[0x100 + port], b[0x100 + port]
            if port >> 6 == 1:			# line counter, some lines after E0; the dot counter was never caught
                x, y = (0, 0) if port & 1 or 0xe0 <= x <= 0xff and 0xe0 <= y <= 0xff else (x, y)
            if port >> 6 == 2 and port & 1:		# status
                x, y = x & 0x1f, y & 0x1f
            if kind == "gg" and 1 <= port < 8:
                known("cable")
                g.same("Game Gear, port %d (12.8)" % port, x, b"\x7f\xff\x00\xff\x00\xff\xff"[port - 1])
                continue
            g.same("%s, read of port %02X (3.3)" % (kind, port), x, y)
        for v in range(256):
            x, y = (m[0x200 + v] << 8 | m[0x300 + v] for m in (a, b))
            if x != y and region in (3, 5):	# there each pin that is an output reads 0
                level = v & 0xf0
                same = (y & ~0x20c8) | (0 if ~v & 1 else y & 0x2000) | (0 if ~v & 2 else y & 0x40) | (0 if ~v & 4 else y & 8) | (0 if ~v & 8 else y & 0x80)
                known("japan") if level else None
                y = same
            g.same("%s, region %d, port 3F with %02X (10.4, 10.14)" % (kind, region, v), hex(x), hex(y))
        g.same("%s: ports of the picture chip (3.3)" % kind, a[0x400:0x501].hex(), b[0x400:0x501].hex())
    buttons = [(4 + 3 * i, 1 << i) for i in range(12)] + [(40, 0), (46, present.START), (52, present.UP | present.B), (55, 0)]
    for kind in ("sms", "gg"):
        rows = []
        for x in both(program_z80(PADS, kind), 64, kind, buttons):
            n = [x.ram[i:i + 4] for i in range(0x100, 0x1e0, 4)]
            rows.append([n[i].hex() for i in range(len(n)) if i == 0 or n[i] != n[i - 1]])	# this core sees a button one picture earlier
        g.same(kind + ": buttons, START, PAUSE (10.1, 10.3)", rows[0], rows[1])
    g.end()


ACCESS = """
start:	ld	a, 2
	ld	(0xffff), a
	call	memory
	ld	hl, 0x4000
	ld	de, 0xc100
	ld	b, 12
	push	bc
	ld	b, 0
b1:	ld	a, (hl)		; 0 the end, 1 command, 2 data, 3 read of data, 4 of the status
	inc	hl
	dec	a
	jr	z, b2
	dec	a
	jr	z, b3
	dec	a
	jr	z, b4
	dec	a
	jr	nz, b5
	in	a, (0xbf)
	jr	b1
b2:	ld	a, (hl)
	inc	hl
	out	(0xbf), a
	jr	b1
b3:	ld	a, (hl)
	inc	hl
	out	(0xbe), a
	jr	b1
b4:	in	a, (0xbe)
	ld	(de), a
	inc	de
	jr	b1
b5:	in	a, (0xbf)
	ld	hl, 0x7000
	call	regs
"""


def chip(ops, v, gear, shared):
    """what facts 4.1 to 4.13 make of the bytes: what was read, colours, picture memory.  shared: "latch" in KNOWN"""
    v, c, out = v.copy(), np.zeros(64, np.uint8), bytearray()
    addr = code = ahead = first = 0
    half, ops = False, iter(ops)
    for o in ops:
        if o == 1:
            x = next(ops)
            if not half:
                addr, half = addr & 0x3f00 | x, True			# 4.12
                continue
            addr, code, half = addr & 0xff | (x & 0x3f) << 8, x >> 6, False
            if code == 0:
                ahead, addr = int(v[addr]), addr + 1 & 0x3fff
        elif o == 2:
            x, half = next(ops), False
            if code < 3:
                v[addr] = x
            elif not gear:
                c[addr & 31] = c[(addr & 31) + 32] = x			# 4.9
            elif addr & 1:
                c[addr & 62], c[addr & 63] = ahead if shared else first, x	# 4.10
            else:
                first = x
            ahead, addr = x, addr + 1 & 0x3fff			# 4.13
        elif o == 3:
            out.append(ahead)
            ahead, addr, half = int(v[addr]), addr + 1 & 0x3fff, False
        else:
            half = False						# 6.18
    return out, c, v


def access(rng):
    g = Group("commands and data in any order")
    regs = bytes([6, 0xe0, 0xff, 0xff, 0xff, 0xff, 0xfb, 0xf3, 0, 0, 0xff])
    for i in range(6):
        kind, ops = ("sms", "gg")[i & 1], bytearray(b"\1\0\1\xc0" + b"\2\x15" * 64)
        for k in rng.integers(0, 20, 5000):
            ops += bytes([3]) if k < 5 else bytes([4]) if k == 5 else bytes([1 + (k < 13), rng.integers(0, 256)])
        v = rng.integers(0, 256, 0x4000, dtype=np.uint8)
        a, b = both(program_z80(ACCESS, kind, 0x20000, [(0x4000, bytes(ops)), (0x7000, regs), (0x8000, bytes(v))]), 24, kind)
        for name, x, shared in (("this core", a, False), ("the present core", b, kind == "gg")):
            out, c, v2 = chip(ops, v, kind == "gg", shared)
            g.same("%s: bytes that were read (4.4, 4.13)" % name, x.ram[0x100:0x100 + len(out)].hex(), out.hex(), False)
            g.same("%s: the picture after it, from memory and colours (4.9, 4.10)" % name, equal(steps(x.pictures[-1], kind), model(regs, c, v2, kind)[0]), True)
        known("latch") if kind == "gg" else None
    g.end()


# ---------------------------------------------------------------- boards and speed

LOOK = """
look:	ld	hl, 0x1f00	; the numbers of the pages, from the work memory
	call	one
	ld	hl, 0x2100
	call	one
	ld	hl, 0x4100
	call	one
	ld	hl, 0x7f00
	call	one
	ld	hl, 0x8100
	call	one
	ld	hl, 0xbf00
	call	one
	ld	hl, 0x0100
one:	ld	a, (hl)
	ld	(de), a
	inc	de
	ret
start:	ld	hl, 0
	ld	de, 0xd000
	ld	bc, 0x0a00
	ldir
	ld	de, 0xc100
	jp	go
go:	"""


def boards():
    g = Group("boards")
    # the present core takes the cartridge for another one if its first write there is a 0 or goes to FFFF
    sega = [(0xfffe, 1), (0xfffc, 0), (0xffff, 3), (0xffff, 31), (0xfffe, 5), (0xfffd, 4), (0xfffd, 0), (0xffff, 33), (0xdfff, 6), (0xdffe, 6), (0xfffe, 1),
            (0x8100, 0x44), (0xfffc, 8), (0x8100, 0x11), (0xbf00, 0x22), (0xfffc, 12), (0x8100, 0x33), (0xbf00, 0x55), (0xfffc, 8), (0xffff, 5), (0xfffc, 0)]
    masters = [(0x8000, 3), (0x8000, 7), (0x4000, 5), (0, 2), (0, 0), (0x8000, 12), (0xffff, 2), (0xfffe, 2)]
    head = (0x7fe0, bytes([5, 1, 1, 0x93, 1, 0, 0x34, 0x12, 0xcc, 0xed]))			# cartridges.md 9.2
    for name, writes, board, size, skip in (("Sega 128", sega, "SEGA", 0x20000, (13, 14, 16, 17)), ("Sega 512", sega, "SEGA", 0x80000, (13, 14, 16, 17)),
                                            ("Codemasters", masters, "", 0x40000, (0,)), ("Korean", [(0xa000, n) for n in (3, 7, 2, 9)], "", 0x20000, ()),
                                            ("MSX", [(n & 3, 5 + n) for n in range(8)], "", 0x20000, ())):
        text = LOOK.replace("jp	go", "jp	go + 0xd000") + "\tcall\tlook\n" + "".join("\tld\ta, %d\n\tld\t(%d), a\n\tcall\tlook\n" % (v, a) for a, v in writes)
        text = text.replace("call	one", "call	one + 0xd000").replace("call	look", "call	look + 0xd000") + "\tjp\tdone + 0xd000\n"
        data = [(p * 0x2000 + o, bytes([p])) for p in range(size // 0x2000) for o in (0x100, 0x1f00) if p or o == 0x1f00]
        a, b = (x.ram for x in both(program_z80(text, "sms", size, data + ([head] if name == "Codemasters" else []), board=board), 12, "sms"))
        for i in range(len(writes) + 1):
            if i not in skip:		# there one looks at memory that nobody has written, or at the start value (cartridges.md 8.7)
                g.same("%s after %s" % (name, "%04X = %02X" % writes[i - 1] if i else "power on"), a[0x100 + 7 * i:0x107 + 7 * i].hex(), b[0x100 + 7 * i:0x107 + 7 * i].hex())
    g.end()


LOOPS = ("nop", "ld a, (hl)", "push bc\n pop bc", "rst 0x20", "inc (hl)", "add hl, de", "ld a, (ix+3)", "inc (ix+3)", "bit 3, (hl)", "set 3, (hl)", "ex (sp), hl\n ex (sp), hl",
         "in a, (0x7e)", "out (0xbf), a\n in a, (0xbf)", "ld bc, 10\n ld de, 0xc300\n ldir\n ld hl, 0xc200", "ld bc, 0x08be\n otir\n ld hl, 0xc200", "rld", "ex af, af'\n exx\n exx", "di\n ei")


def speed():
    g = Group("turns of loops in a picture, within 0.3 %")
    text = "start:	ld	a, 6\n	ld	b, 0x80\n	call	reg\n	ld	a, 0xa0\n	ld	b, 0x81\n	call	reg\n	ei\n"
    for i, l in enumerate(LOOPS):
        text += """
	halt
	ld	hl, (0xc012)
	inc	hl
	inc	hl
	ld	(0xc040), hl
	ld	iy, 0
	ld	ix, 0xc200
	ld	hl, 0xc200
	ld	de, 0
	halt
l%d:	inc	iy
	%s
	ld	a, (0xc012)
	ld	b, a
	ld	a, (0xc040)
	cp	b
	jr	nz, l%d
	ld	(0xc100 + %d), iy
""" % (i, l, i, 2 * i)
    a, b = (x.ram for x in both(program_z80(text), 3 * len(LOOPS) + 8, "sms"))
    for i, l in enumerate(LOOPS):
        x, y = (m[0x100 + 2 * i] | m[0x101 + 2 * i] << 8 for m in (a, b))
        g.same("%s: %d and %d" % (l.replace("\n", ";"), x, y), abs(x - y) <= 0.003 * x + 1, True, False)
    g.end()


def main():
    rng = np.random.default_rng(int(sys.argv[1]) if len(sys.argv) > 1 else 1)
    pictures("whole pictures, Master System", "sms", [scene(rng) for _ in range(18)])
    pictures("whole pictures, 224 and 240 lines", "sms", [scene(rng, h) for h in (0x10, 8, 0x18) * 4])
    pictures("whole pictures, Game Gear", "gg", [scene(rng) for _ in range(12)])
    pictures("whole pictures, Game Gear, 224 lines", "gg", [scene(rng, 0x10) for _ in range(4)])
    old_modes(rng)
    raster(rng)
    counters(rng)
    ports()
    access(rng)
    boards()
    speed()
    print("known differences:")
    for n in KNOWN:
        print("  %4d x %s: %s" % (seen.get(n, 0), n, KNOWN[n]))
    print("%d compared, %d different" % (compared, different))
    return different != 0


if __name__ == "__main__":
    sys.exit(main())
