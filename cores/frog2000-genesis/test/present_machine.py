#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""present_machine.py: the bus, the Z80 beside the 68000, interrupts, exceptions and pads, in this core and in the present one.

  PRESENT=... WORK=... python3 present_machine.py [WORD]      see present.py; half a minute.  WORD: only groups with it in their name

Programs of our own for the 68000, with programs for the Z80 inside, measure the machine from within: how fast each processor is
beside the other, what is read at many addresses, when an interrupt comes, what an exception leaves on the stack.  They write what they
find to the work memory, and that is compared.  One line for each group; it ends with "N compared, M different" and returns 1 if M is
not 0.

The present core is a black box and no judge.  KNOWN has the differences that were looked at: the fact that supports this core, or that
nothing settles it.  Each is only good for the values that stand beside it, so that a new difference stands out.  Numbers of facts are
those of ../facts/machine.md; "UM" is Motorola's manual of the 68000.  There the present core has one pad with three buttons, so
the second pad and the steps of the other three buttons are not compared: ../test/machine.c checks them by the facts.

Needs z80asm and what present.py needs.
"""
import subprocess
import sys
import tempfile

import present

KNOWN = {
    "steal": "each way of the Z80 over the bus of the 68000 costs the 68000 11 clocks (3.16), the present core takes 8",
    "PSG way": "7F00-7FFF is on the bus of the 68000, too, and costs the Z80 3.3 clocks (3.16, 3.19)",
    "DMA": "the Z80 waits at the window and at the PSG while a DMA has the bus (3.8, 3.17, 3.19), in the present core it runs on",
    "waits": "the present core lets the 68000 wait about a clock at the Z80's side (O17: nobody measured it)",
    "line held": "the interrupt line of the Z80 is on for a line, 228 clocks (4.12, 4.22): six times 38",
    "open bus": "nobody answers, or only with some bits: the word that the 68000 fetched last (2.11, 2.12, 4.17), as far as is known",
    "power on": "registers of the ports at power on: no source (O15)",
    "again": "A10020 is A10000 again (2.9)",
    "in reset": "the memory of the Z80 while it is in reset: 4.6 and 4.16 disagree, and no game can tell",
    "empty": "an address without a chip in the cartridge: no source",
    "serial": "bits 2-0 of the serial register are its state, not what was written (6.9)",
    "read only": "nothing to read there: no source, FF here",
    "itself": "the Z80 at its own side through its window: a console stands (3.21)",
    "odd": "a word at an odd address is an address error, with seven words on the stack (UM 6.3.9); the present core has it only for "
           "jumps, and writes other words",
    "trace": "an exception behind each instruction, with TRAP first the trap, then the trace (UM 6.3.8); the present core leaves some out",
    "free timer": "the first time of timer B is shorter by chance: its divider of 16 runs on (fm.md)",
    "poll": "one look more or less at a flag: the present core lets the 68000 wait at the FM chip (O17)",
}


class Group:
    compared = different = 0
    word = ""

    def __init__(self, name):
        self.name, self.n, self.bad, self.why = name, 0, 0, {}

    def one(self, what, ours, theirs, near=0, known=None, ratio=None, as_known=None):
        """near: so much they may differ, a part of the value or (int) a number.  known: a key of KNOWN, if ours / theirs is ratio,
        or the two values are as_known"""
        self.n += 1
        if ours == theirs or near and abs(ours - theirs) <= (near if isinstance(near, int) else max(3, near * theirs)):
            return
        if known and (ratio and abs(ours / max(1, theirs) - ratio) <= max(near, .01) or as_known and as_known == (ours, theirs)):
            self.why[known] = self.why.get(known, 0) + 1
            return
        self.bad += 1
        print("  %s, %s: this core %s, the present one %s%s" % (self.name, what, ours, theirs, known and " (not as in KNOWN: %s)" % known or ""))

    def end(self):
        why = ", ".join("%s %d" % (k, self.why[k]) for k in sorted(self.why))
        print("%-34s %3d compared, %d different%s" % (self.name, self.n, self.bad, why and " (known: %s)" % why), flush=True)
        Group.compared += self.n
        Group.different += self.bad


# ---------------------------------------------------------------- programs

def z80(text):
    with tempfile.TemporaryDirectory() as d:
        with open(d + "/p.asm", "w") as f:
            f.write(text)
        subprocess.run(["z80asm", "-o", d + "/p", d + "/p.asm"], check=True)
        with open(d + "/p", "rb") as f:
            return f.read()


def data(b):
    return "\t.byte " + ",".join(map(str, b)) + "\n"


# to be called: LOAD puts the Z80 program at a0 (d0 bytes) into its memory, as 4.9 says; BLANK waits for the next vertical blank
TOOLS = """
load:	move.w	#0x100, 0xa11100
	move.w	#0x100, 0xa11200
1:	btst	#0, 0xa11100
	bne.s	1b
	lea	0xa00000, %a1
	subq.w	#1, %d0
2:	move.b	(%a0)+, (%a1)+
	dbra	%d0, 2b
	move.w	#0, 0xa11200
	moveq	#40, %d0
3:	dbra	%d0, 3b
	move.w	#0, 0xa11100
	move.w	#0x100, 0xa11200
	rts
blank:	btst	#3, 1(%a5)
	bne.s	blank
1:	btst	#3, 1(%a5)
	beq.s	1b
	rts
take:	move.w	#0x100, 0xa11100	| the two bytes at 1000 of the Z80
1:	btst	#0, 0xa11100
	bne.s	1b
	move.b	0xa01001, (%a6)+
	move.b	0xa01000, (%a6)+
	move.w	#0, 0xa11100
	rts
"""


def run(text, frames, sounds=(), buttons=(), vectors=None, year=2026):
    """both cores; text starts with the display on and a6 = FF1000.  sounds: Z80 programs, at the labels z0, z1, ..., as long as n0, n1"""
    t = "\tlea\t0xff1000, %a6\n\tmove.w\t#0x8144, (%a5)\n\tbra\tgo\n" + TOOLS + "go:\n" + text + "\tbra\tstop\n"
    for i, z in enumerate(sounds):
        b = z80(z)
        t += "z%d:\n%s\t.balign 2\n\t.set n%d, %d\n" % (i, data(b), i, len(b))
    rom = bytearray(present.program(t + "\t.balign 2\n\t.ascii \"VECTORS:\"\n" + "".join("\t.long %s\n" % v for v in (vectors or {}).values())))
    at = rom.find(b"VECTORS:") + 8
    for i, number in enumerate(vectors or {}):
        rom[4 * number:4 * number + 4] = rom[at + 4 * i:at + 4 * i + 4]
    rom[0x8000:0x8002], rom[0x10000:0x10002] = b"\x1a\x2b", b"\x3c\x4d"          # to be looked at through the window
    rom[0x118:0x11c] = b"%d" % year         # from 1993 on this core gives a program a pad with six buttons (cartridges.md 3.8)
    rom = bytes(rom)
    return present.here(rom, frames, buttons), present.there(rom, frames, buttons)


def words(r, n, at=0x1000):
    return [int.from_bytes(r.ram[at + 2 * i:at + 2 * i + 2], "big") for i in range(n)]


# ---------------------------------------------------------------- speed

LOOP = "	di\n	ld sp, 0x2000\n	ld hl, 0\n%s\nloop:	%s\n	inc hl\n	ld (0x1000), hl\n	jr loop\n"
RAM_WINDOW = "	ld b, 9\n	ld a, 1\nb:	ld (0x6000), a\n	djnz b"
DMA = """
	move.w	#0x8154, (%%a5)
	move.l	#0x9300%04x, (%%a5)
	move.l	#0x95009600, (%%a5)
	move.w	#0x97%02x, (%%a5)
	move.l	#0x40000080, 0xff0000
	move.w	0xff0000, (%%a5)
	move.w	0xff0002, (%%a5)
%s	move.w	#0x8144, (%%a5)
"""


def of_the_z80():
    group = Group("speed of the Z80")
    small, large = DMA % (0x940c, 0x7f, ""), DMA % (0x9420, 0x7f, "")
    fill = DMA % (0x9420, 0x80, "	move.w	#0, (%a4)\n9:	btst	#1, 1(%a5)\n	bne.s	9b\n")
    psg = ("PSG way", .934)
    cases = [
        ("nothing", "", "", "", None), ("its memory", "", "ld a, (0x100)", "", None), ("the window", "", "ld a, (0x8000)", "", None),
        ("the window four times", "", "ld a, (0x8000)\n	ld a, (0x8000)\n	ld a, (0x8000)\n	ld a, (0x8000)", "", None),
        ("FM status", "", "ld a, (0x4000)", "", None), ("FM address", "", "ld (0x4000), a", "", None),
        ("bank register", "", "ld (0x6000), a", "", None), ("the work memory", RAM_WINDOW, "ld (0x8100), a", "", None),
        ("PSG", "ld a, 0x9f", "ld (0x7f11), a", "", psg),
        ("its memory, DMA in the blank", "", "ld a, (0x100)", small, None), ("the window, DMA in the blank", "", "ld a, (0x8000)", small, ("DMA", .86)),
        ("its memory, DMA in the picture", "", "ld a, (0x100)", large, None), ("the window, DMA in the picture", "", "ld a, (0x8000)", large, ("DMA", .39)),
        ("PSG, DMA in the picture", "ld a, 0x9f", "ld (0x7f11), a", large, ("DMA", .365)), ("FM, DMA in the picture", "", "ld a, (0x4000)", large, None),
        ("its memory, fill", "", "ld a, (0x100)", fill, None), ("the window, fill", "", "ld a, (0x8000)", fill, None),
    ]
    t = "".join("""
	lea	z%d, %%a0
	move.w	#n%d, %%d0
	bsr	load
	bsr	blank
	bsr	take
	moveq	#4, %%d6
2:	bsr	blank
%s	dbra	%%d6, 2b
	bsr	take
""" % (i, i, extra) for i, (_, _, _, extra, _) in enumerate(cases))
    runs = [words(r, 2 * len(cases)) for r in run(t, 9 * len(cases) + 20, [LOOP % (first, body) for _, first, body, _, _ in cases])]
    for i, (name, _, _, extra, known) in enumerate(cases):
        # how long a DMA or a fill takes is the business of present_vdp.py: more room for them
        group.one(name, *((v[2 * i + 1] - v[2 * i]) & 0xffff for v in runs), near=.08 if extra is fill else .025 if extra else .01,
                  known=known and known[0], ratio=known and known[1])
    group.end()


def of_the_68000():
    group = Group("speed of the 68000")
    idle, through = "	di\nl:	jr l\n", "	di\nl:	ld a, (0x8000)\n	jr l\n"
    copy = "	di\nl:	ld hl, 0x8000\n	ld de, 0x1000\n	ld bc, 0x800\n	ldir\n	jr l\n"
    own = "	di\nl:	ld a, (0x100)\n	jr l\n"
    bus = "	move.w	#0x100, 0xa11100\n	%s\n	move.w	#0, 0xa11100\n"
    cases = [
        ("the Z80 stands in a loop", idle, "", None), ("the Z80 in its memory", own, "", None),
        ("the Z80 at the window", through, "", ("steal", .942)), ("the Z80 copies from the window", copy, "", ("steal", .931)),
        ("pads", idle, "	move.b	0xa10003, %d0\n", None), ("work memory", idle, "	move.b	0xff0100, %d0\n", None),
        ("FM chip", idle, bus % "move.b #0, 0xa04000", ("waits", 1.011)), ("memory of the Z80", idle, bus % "move.b 0xa00000, %d0", ("waits", 1.011)),
    ]
    t = "".join("""
	lea	z%d, %%a0
	move.w	#n%d, %%d0
	bsr	load
	bsr	blank
	moveq	#0, %%d6
	moveq	#1, %%d5
2:	addq.l	#1, %%d6
%s	btst	#3, 1(%%a5)
	bne.s	2b
3:	addq.l	#1, %%d6
%s	btst	#3, 1(%%a5)
	beq.s	3b
	dbra	%%d5, 2b
	move.w	%%d6, (%%a6)+
""" % (i, i, body, body) for i, (_, _, body, _) in enumerate(cases))
    for (name, _, _, known), one, two in zip(cases, *(words(r, len(cases)) for r in run(t, 5 * len(cases) + 20, [c[1] for c in cases]))):
        group.one(name, one, two, near=.005, known=known and known[0], ratio=known and known[1])
    group.end()


# ---------------------------------------------------------------- what is read

def by_the_68000():
    """each case leaves a word in d0.  as_known: what this core gives; None: any other than the present core"""
    group = Group("what the 68000 reads")
    cases = [("word %x" % a, "move.w 0x%x, %%d0" % a, k) for a, k in [
        (0xa10000, None), (0xa10002, "power on"), (0xa10004, "power on"), (0xa10006, "power on"), (0xa10008, None), (0xa1000a, None),
        (0xa1000c, None), (0xa1000e, "power on"), (0xa10010, None), (0xa10012, None), (0xa10014, "power on"), (0xa10016, None),
        (0xa10018, None), (0xa1001a, "power on"), (0xa1001c, None), (0xa1001e, None), (0xa10020, "again"), (0xa11000, "open bus"),
        (0xa11300, "open bus"), (0xa12000, "open bus"), (0xa13000, "open bus"), (0xa14000, "open bus"), (0xb00000, "open bus"),
        (0xc00018, "open bus"), (0x400000, "open bus"), (0x9ffffe, "open bus"), (0x200000, "empty"), (0x8000, None)]]
    cases += [
        ("memory of the Z80 without its bus", "move.w 0xa00000, %d0", "open bus"),
        ("bus not granted", "move.w 0xa11100, %d0\n andi.w #0x100, %d0", None),
        ("reset", "move.w 0xa11200, %d0\n andi.w #0x100, %d0", None),
        ("bus asked for in reset", "move.w #0x100, 0xa11100\n move.w 0xa11100, %d0\n andi.w #0x100, %d0", "in reset"),
        ("memory in reset", "move.b #0x5a, 0xa00010\n move.b 0xa00010, %d0", "in reset"),
        ("reset let go", "move.w #0x100, 0xa11200\n move.w 0xa11200, %d0\n andi.w #0x100, %d0", None),
        ("a byte", "move.b #0x5b, 0xa00010\n move.b 0xa00010, %d0", None),
        ("a word written", "move.b #0x77, 0xa00013\n move.w #0xbeef, 0xa00012\n move.b 0xa00012, %d0", None),
        ("its lower byte", "move.b 0xa00013, %d0", None),
        ("a word read", "move.b #0x11, 0xa00014\n move.b #0x22, 0xa00015\n move.w 0xa00014, %d0", None),
        ("a long word read", "move.b #0x33, 0xa00016\n move.l 0xa00014, %d0", None),
        ("the memory at 2000", "move.b 0xa02010, %d0", None), ("written at 3010", "move.b #0x79, 0xa03010\n move.b 0xa01010, %d0", None),
        ("the memory at A08000", "move.b 0xa08010, %d0", None), ("written there", "move.b #0x7a, 0xa0b010\n move.b 0xa01010, %d0", None),
        ("TAS", "move.b #0x12, 0xa00020\n tas 0xa00020\n move.b 0xa00020, %d0", None),
        *(("FM status at %x" % a, "move.%s 0x%x, %%d0" % (s, a), None) for s, a in (("b", 0xa04000), ("b", 0xa04001), ("b", 0xa04002),
                                                                                     ("b", 0xa04003), ("b", 0xa05ffd), ("w", 0xa04000), ("b", 0xa0c002))),
        ("bank register", "move.b 0xa06000, %d0", "read only"), ("A07F04", "move.b 0xa07f04, %d0", "read only"),
        ("a byte to A11101", "move.b #0, 0xa11101\n move.w 0xa11100, %d0\n andi.w #0x100, %d0", None),
        ("a byte to A11100", "move.b #0, 0xa11100\n move.w 0xa11100, %d0\n andi.w #0x100, %d0", None),
        ("written without the bus", "move.b #0x99, 0xa00010\n move.b #0xff, 0xa11100\n move.b 0xa00010, %d0", None),
        ("bus by 0001", "move.w #0, 0xa11100\n move.w #1, 0xa11100\n move.w 0xa11100, %d0\n andi.w #0x100, %d0", None),
        ("bus by FFFF", "move.w #0xffff, 0xa11100\n move.w 0xa11100, %d0\n andi.w #0x100, %d0", None),
        ("status of the picture chip at C00006", "move.w 0xc00006, %d0\n andi.w #0x11, %d0", None),
        ("and at C80024", "move.w 0xc80024, %d0\n andi.w #0x11, %d0", None),
        ("work memory at E00000", "move.w #0x1357, 0xff8000\n move.w 0xe08000, %d0", None),
        ("written at F10000", "move.w #0x2468, 0xf18000\n move.w 0xff8000, %d0", None),
        ("TAS there", "move.b #0x12, 0xff8002\n tas 0xff8002\n move.b 0xff8002, %d0", None),
        # the ports
        *(("port %d, control %02x, data %02x" % (p + 1, c, d), "move.b #%d, 0xa100%02x\n move.b #%d, 0xa100%02x\n nop\n nop\n move.b 0xa100%02x, %%d0"
           % (c, 9 + 2 * p, d, 3 + 2 * p, 3 + 2 * p), None) for p in range(3) for c, d in (
               (0, 0), (0, 0x80), (0, 0xff), (0x40, 0), (0x40, 0x40), (0x40, 0xff), (0x7f, 0x2a), (0xff, 0x55), (0xff, 0), (0, 0))),
        ("control by a word", "move.w #0x1240, 0xa1000a\n move.w 0xa1000a, %d0", None),
        ("send", "move.b #0x12, 0xa1000f\n move.b 0xa1000f, %d0", None), ("serial", "move.b #0xff, 0xa10013\n move.b 0xa10013, %d0", "serial"),
        ("TAS of a register", "moveq #0x12, %d0\n tas %d0", None), ("the end", "move.w #0x5aa5, %d0", None),
    ]
    t = "".join("	moveq	#0, %%d0\n	%s\n	move.w	%%d0, (%%a6)+\n" % code.replace("\n", "\n	") for _, code, _ in cases)
    after = {"power on": (0x7f7f, 0xffff), "again": (0xa0a0,), "read only": (0xff,), "in reset": (0x5a, 0), "empty": (0xffff,), "serial": (0xf8,),
             "open bus": (0x3cc0,)}          # move.w d0,(a6)+, the next instruction
    for (name, _, known), one, two in zip(cases, *(words(r, len(cases)) for r in run(t, 10))):
        group.one(name, "%04x" % one, "%04x" % two, known=known, as_known=known and one in after[known] and ("%04x" % one, "%04x" % two))
    group.end()


def by_the_z80():
    group = Group("what the Z80 reads")

    def bank(n, at=0x6000, bits=9, more=0):
        return "	ld hl, 0x%x\n" % at + "".join("	ld (hl), 0x%x\n" % (n >> i & 1 | more) for i in range(bits))
    cases = [
        ("its memory", "ld a, 0x5a\n	ld (0x10f0), a\n	ld a, (0x10f0)", None), ("at 2000", "ld a, (0x30f0)", None),
        ("bank register", "ld a, (0x6000)", None), ("7000", "ld a, (0x7000)", None), ("PSG", "ld a, (0x7f11)", "read only"),
        ("V counter", "ld a, (0x7f08)\n	ld b, a\n	ld a, (0x7f08)\n	sub b\n	cp 3\n	sbc a, a", None),
        ("window, bank 0", bank(0) + "	ld a, (0x8100)", None), ("odd", "ld a, (0x8101)", None), ("FFFF", "ld a, (0xffff)", None),
        ("bank 1", bank(1) + "	ld a, (0x8000)", None), ("odd", "ld a, (0x8001)", None), ("bank 2", bank(2) + "	ld a, (0x8000)", None),
        ("bank set at 60FF", bank(1, 0x60ff) + "	ld a, (0x8000)", None),
        ("not at 6100", bank(0) + bank(1, 0x6100) + "	ld a, (0x8100)", None),
        ("only bit 0 counts", bank(1, more=0xfe) + "	ld a, (0x8000)", None), ("one bit more", bank(4, bits=1) + "	ld a, (0x8100)", None),
        ("work memory read", bank(0x1fe) + "	ld a, (0x8100)", None),
        ("written", "ld a, 0x77\n	ld (0x9f00), a\n	ld a, 0x78\n	ld (0x9f01), a", None),
        ("written at E00000", bank(0x1c0) + "	ld a, 0x79\n	ld (0x9f02), a", None),
        ("V counter through the window", bank(0x180) + "	ld a, (0x8008)\n	ld b, a\n	ld a, (0x8008)\n	sub b\n	cp 3\n	sbc a, a", None),
        ("cartridge written", bank(0) + "	ld a, 0x33\n	ld (0x8100), a\n	ld a, (0x8100)", None),
        ("a port", "in a, (0x10)", None), ("by C", "ld bc, 0x1234\n	in a, (c)", None),
        ("A00000 through the window", bank(0x140) + "	ld a, (0x9000)", "itself"),
    ]
    z = "	di\n	im 1\n	ld sp, 0x2000\n" + "".join("	%s\n	ld (0x%x), a\n" % (c, 0x1800 + i) for i, (_, c, _) in enumerate(cases)) + "l:	jr l\n"
    t = """
	lea	z0, %a0
	move.w	#n0, %d0
	bsr	load
	bsr	blank
	bsr	blank
	move.w	#0x100, 0xa11100
	lea	0xa01800, %a0
	moveq	#0x3f, %d0
1:	move.b	(%a0)+, (%a6)+
	dbra	%d0, 1b
"""
    new, old = (r.ram[0x1000:0x1000 + len(cases)] + r.ram[0x1f00:0x1f03] for r in run(t, 10, [z]))
    for (name, _, known), one, two in zip(cases + [("work memory", "", None)] * 3, new, old):
        group.one(name, "%02x" % one, "%02x" % two, known=known, as_known=known and one == 0xff and ("ff", "%02x" % two))
    group.end()


# ---------------------------------------------------------------- pads

def pads():
    group = Group("pads with three buttons")
    cases = [(port, first, steps, gap) for port in (0, 2, 4) for first, steps, gap in (
        (0x40, 12, 20000), (0, 12, 20000), (0x40, 2, 500), (0x40, 7, 1000), (0, 2, 700), (0, 3, 20000))]
    t = "	bsr	blank\n	bsr	blank\n	bsr	blank\n" + "".join("""
	lea	0xa10003+%d, %%a0
	move.b	#0x40, 6(%%a0)
	moveq	#2, %%d5
1:	move.b	#%d, %%d1
	moveq	#%d-1, %%d4
2:	move.b	%%d1, (%%a0)
	nop
	nop
	move.b	(%%a0), (%%a6)+
	eori.b	#0x40, %%d1
	dbra	%%d4, 2b
	move.l	#%d, %%d0
3:	subq.l	#1, %%d0
	bne.s	3b
	dbra	%%d5, 1b
""" % c for c in cases)
    # the pads as inputs only, and with the interrupt of TH switched on in the control register
    t += "	move.b	#0, 0xa10009\n	move.b	0xa10003, (%a6)+\n	move.b	#0x80, 0xa1000b\n	move.b	0xa10005, (%a6)+\n"
    new, old = (r.ram[0x1000:] for r in run(t, 60, buttons=[(0, present.A | present.RIGHT | present.C)], year=1990))
    at = 0
    for port, first, steps, gap in cases:
        n = 3 * steps
        group.one("port %d, TH first %02x, %d steps, then %d clocks" % (port // 2 + 1, first, steps, 18 * gap), new[at:at + n].hex(" "), old[at:at + n].hex(" "))
        at += n
    group.one("TH as an input", new[at:at + 2].hex(" "), old[at:at + 2].hex(" "))
    group.end()


# ---------------------------------------------------------------- interrupts and exceptions

def of_the_z80_line():
    """how often a picture interrupts the Z80, and when"""
    group = Group("interrupt of the Z80")
    z = "	di\n	im 1\n	ld sp, 0x2000\n	ld hl, 0x1000\n	ld (hl), 0\n	ei\nmain:	%s\n	jr main\n	defs 0x38-$\n	inc (hl)\n%s	ei\n	ret\n"
    long = "	ld b, 30\nw:	djnz w\n"
    cases = [("a long routine", "nop", long, "", 1), ("IE0 on", "nop", long, "	move.w	#0x8164, (%a5)\n", 1),
             ("30 columns of cells", "nop", long, "	move.w	#0x814c, (%a5)\n", 1), ("a short routine", "nop", "", "	move.w	#0x8144, (%a5)\n", None),
             ("a short routine after HALT", "halt", "", "", None)]
    t = "".join("%s	lea	z%d, %%a0\n	move.w	#n%d, %%d0\n	bsr	load\n	bsr	blank\n	bsr	blank\n" % (extra, i, i) + """
	moveq	#5, %d6
2:	bsr	blank
	move.w	#3000, %d0
3:	dbra	%d0, 3b
	bsr	take
	dbra	%d6, 2b
""" for i, (_, _, _, extra, _) in enumerate(cases))
    # when: ask for the bus a little later each time, and look whether the interrupt was there
    t += """
	lea	z0, %a0
	move.w	#n0, %d0
	bsr	load
	moveq	#0, %d6
2:	cmpi.b	#200, 0xc00008
	bne.s	2b
	bsr	take
3:	cmpi.b	#223, 0xc00008
	bne.s	3b
4:	cmpi.b	#224, 0xc00008
	bne.s	4b
	move.w	%d6, %d0
5:	dbra	%d0, 5b
	move.w	0xc00008, (%a6)+
	bsr	take
	addq.w	#1, %d6
	cmpi.w	#16, %d6
	bne	2b
"""
    runs = [words(r, 6 * len(cases) + 48) for r in run(t, 90, [z % (m, i) for _, m, i, _, _ in cases])]
    for i, (name, _, _, _, want) in enumerate(cases):
        # INC (HL), EI, RET and the interrupt itself are 38 clocks
        seen = [" ".join(str(v[6 * i + k + 1] - v[6 * i + k] & 255) for k in range(5)) for v in runs]
        group.one(name, *seen, known=None if want else "line held", as_known=("6 6 6 6 6", "5 5 5 5 5"))
    place = []                              # a turn of the loop above is 7 dots or a bit less than 4 of the counter
    for v in runs:
        v = v[6 * len(cases):]
        place.append(min([v[3 * i + 1] & 255 for i in range(16) if v[3 * i] != v[3 * i + 2] and v[3 * i + 1] & 255 < 0xe0] + [999]))
    group.one("H counter when it was there", *place, near=7)
    group.end()


def of_the_68000_line():
    group = Group("interrupts of the 68000")
    routine = "%s:\n	move.w	0xc00008, (%%a6)+\n	move.w	4(%%sp), (%%a6)+\n	addq.w	#1, %%d6\n	rte\n"
    cases = [
        ("frame, in STOP", "	move.w	#0x8164, (%a5)\n	moveq	#5, %d4\n1:	stop	#0x2000\n	dbra	%d4, 1b\n", 6),
        ("frame, in a loop", "	move.w	#0x8164, (%a5)\n	move	#0x2000, %sr\n1:	cmpi.w	#6, %d6\n	bcs.s	1b\n", 6),
        ("every 32 lines, in STOP", "	bsr	blank\n	move.w	#0x8a1f, (%a5)\n	move.w	#0x8014, (%a5)\n	moveq	#13, %d4\n1:	stop	#0x2000\n	dbra	%d4, 1b\n", 14),
        ("every line and the frame", "	bsr	blank\n	move.w	#0x8a00, (%a5)\n	move.w	#0x8014, (%a5)\n	move.w	#0x8164, (%a5)\n	move.w	#239, %d4\n"
         "1:	stop	#0x2000\n	dbra	%d4, 1b\n", 240),
        ("one that waits, by the mask", "	move.w	#0x8164, (%a5)\n	bsr	blank\n	move	#0x2000, %sr\n	nop\n	nop\n", 1),
        ("both wait", "	bsr	blank\n	bsr	blank\n	move.w	#0x8a00, (%a5)\n	move.w	#0x8014, (%a5)\n	move.w	#0x8164, (%a5)\n	bsr	blank\n"
         "	move	#0x2000, %sr\n	nop\n	nop\n", 2),
    ]
    t = "	move.w	#0x8c81, (%a5)\n	bra	first\n" + routine % "level4" + routine % "level6" + "first:\n"
    for i, (_, code, _) in enumerate(cases):
        t += "	moveq	#0, %d6\n" + code + "	move	#0x2700, %sr\n	move.w	#0x8004, (%a5)\n	move.w	#0x8144, (%a5)\n"
        t += "	bsr	blank\n	move	#0x2000, %sr\n	move.w	#0x8164, (%a5)\n	nop\n	nop\n	move	#0x2700, %sr\n	move.w	#0x8144, (%a5)\n"      # none may wait
        t += "	lea	0xff1000+%d, %%a6\n" % (1024 * (i + 1))
    new, old = run(t, 60, vectors={28: "level4", 30: "level6"})
    for i, (name, _, n) in enumerate(cases):
        one, two = (words(r, 2 * n, 0x1000 + 1024 * i) for r in (new, old))
        if name == "every line and the frame":          # the first ones are of the blank before
            one, two = ([x for x in w[0::2]] for w in (one, two))
            lines = [sorted({x >> 8 for x in w}) for w in (one, two)]
            group.one("%s: which" % name, *map(str, lines))
        else:
            group.one("%s: lines" % name, *(" ".join("%02x" % (x >> 8) for x in w[0::2]) for w in (one, two)))
            group.one("%s: from where" % name, *(" ".join("%x" % x for x in sorted(set(w[1::2]))) for w in (one, two)))
            if n == 1 or name == "both wait":       # they come when the program lets them in
                continue
        # the place in the line, without the first one, which has waited: 5 of the H counter are 10 dots, or 12 clocks
        group.one("%s: place" % name, *(sorted(x & 255 for x in w[1 if len(w) > n else 2::2 if len(w) > n else 1])[n // 2 - 1] for w in (one, two)), near=5)
    group.end()


def exceptions():
    """which vector, the words on the stack and where they lie"""
    group = Group("exceptions")
    odd = ["move.w (%a1), %d0", "move.l (%a1), %d0", "move.w %d0, (%a1)", "move.l %d0, (%a1)", "move.w 0xff3001, %d0", "clr.w (%a1)",
           "movem.w %d0-%d1, (%a1)", "add.w %d0, (%a1)", "move.w -(%a1), %d0", "move.w (%a1)+, %d0", "jmp 1(%pc)", "jsr (%a1)",
           "pea 0x12345\n	rts", "bsr.w .+5", "move #0, %sr\n	move.w (%a1), %d0"]
    cases = [".word 0x4afc", ".word 0x4e7a, 0", ".word 0xa123", ".word 0xf123", "trap #0", "trap #15", "move #2, %ccr\n	trapv", "trapv",
             "moveq #-1, %d0\n	chk #5, %d0", "moveq #9, %d0\n	chk #5, %d0", "moveq #3, %d0\n	chk #5, %d0", "moveq #7, %d0\n	divu %d1, %d0",
             "moveq #7, %d0\n	divs %d1, %d0", "moveq #7, %d0\n	divu #0, %d0", "move #0, %sr\n	move #0x2700, %sr", "move #0, %sr\n	stop #0x2700",
             "move #0, %sr\n	rte", "move #0, %sr\n	reset", "move #0, %sr\n	move %usp, %a0", "move #0xa700, %sr\n	nop\n	nop",
             "move.b (%a1), %d0", "move #0xa700, %sr\n	trap #3\n	nop"] + odd
    t = "	bra	begin\n" + "".join("v%d:	move.w	#%d, 0xff0000\n	bra.w	common\n" % (i, i) for i in range(2, 48)) + """
common:	move.l	%a0, 0xff0010
	movea.l	0xff0008, %a0		| where to write
	move.w	0xff0000, (%a0)+
	move.l	(%sp), (%a0)+
	move.l	4(%sp), (%a0)+
	move.l	8(%sp), (%a0)+
	move.w	12(%sp), (%a0)+
	move.l	%sp, (%a0)+
	movea.l	0xff0004, %a0		| where to go on
	jmp	(%a0)
begin:
"""
    for i, c in enumerate(cases):
        t += """
	move	#0x2700, %%sr
	movea.l	#0xfffd00, %%sp
	move.l	#after%d, 0xff0004
	move.l	#0xff1000+%d, 0xff0008
	lea	0xff3001, %%a1
	moveq	#0, %%d0
	moveq	#0, %%d1
	move	#0, %%ccr
	%s
after%d:
""" % (i, 32 * i, c, i)
    new, old = run(t, 10, vectors={i: "v%d" % i for i in range(2, 48)})
    for i, c in enumerate(cases):
        one, two = (r.ram[0x1000 + 32 * i:0x1014 + 32 * i].hex(" ", 2) for r in (new, old))
        # an address error: vector 3, and 14 bytes on the stack
        good = one.startswith("0003") and one.endswith("%04x" % ({"pea 0x12345\n	rts": 0xfcf2, "bsr.w .+5": 0xfcee}.get(c, 0xfcf2)))
        good = good if c in odd else one.startswith("0009 2700") and "a700" in one or one.startswith("0009 a700")
        group.one(c.replace("\n	", "; "), one, two, known="odd" if c in odd else "trace" if "#0xa700" in c else None, as_known=good and (one, two))
    group.end()


# ---------------------------------------------------------------- the FM chip

def flags(group, names, new, old):
    """how often a program looked until a flag came"""
    step = old[names.index("timer B FF, second time")]
    for name, one, two in zip(names, new, old):
        # the first time of timer B: up to one of its steps apart
        first = name.startswith("timer B") and "first" in name and abs(one - two) <= step
        known = "poll" if abs(one - two) <= 2 else "free timer" if first else None
        group.one(name, one, two, near=0 if "time" not in name else .025 if two > 100 else .08 if two > 40 else 0, known=known, as_known=(one, two))
    group.end()


def fm():
    """how a program that waits for its flags sees the FM chip"""
    group = Group("flags of the FM chip")
    write = "	moveq	#0x%x, %%d1\n	move.b	#0x%x, %%d2\n	bsr	fmw\n"
    t = "	bra	begin\n" + """
fmw:	tst.b	(%a2)
	bmi.s	fmw
	move.b	%d1, (%a2)
	nop
	move.b	%d2, 1(%a2)
	rts
busy:	moveq	#0, %d4			| how often it is seen busy; a3: where to look
1:	addq.w	#1, %d4
	tst.b	(%a3)
	bmi.s	1b
	move.w	%d4, (%a6)+
	rts
flag:	moveq	#0, %d4			| how long until flag d3 comes
1:	addq.w	#1, %d4
	cmpi.w	#8000, %d4
	beq.s	2f
	move.b	(%a2), %d0
	and.b	%d3, %d0
	beq.s	1b
2:	move.w	%d4, (%a6)+
	rts
look:	moveq	#3, %d0
	and.b	(%a2), %d0
	move.w	%d0, (%a6)+
	rts
wait:	move.w	#2000, %d0
1:	dbra	%d0, 1b
	rts
begin:	move.w	#0x100, 0xa11100
	move.w	#0x100, 0xa11200
	lea	0xa04000, %a2
	lea	0xa04000, %a3
""" + write % (0x27, 0x30)
    names = ["busy after data", "busy after an address", "busy, upper half", "busy, looked at 4001"]
    t += "	move.b	#0x30, (%a2)\n	nop\n	move.b	#0x11, 1(%a2)\n	bsr	busy\n	move.b	#0x30, (%a2)\n	bsr	busy\n	move.b	#0x30, 2(%a2)\n	nop\n"
    t += "	move.b	#0x11, 3(%a2)\n	addq.l	#2, %a3\n	bsr	busy\n	move.b	#0x11, 3(%a2)\n	subq.l	#1, %a3\n	bsr	busy\n"
    for name, regs, bit in [("A 3FF", ((0x24, 0xff), (0x25, 3), (0x27, 5)), 1), ("A 3F0", ((0x24, 0xfc), (0x25, 0), (0x27, 5)), 1),
                            ("A 200", ((0x24, 0x80), (0x25, 0), (0x27, 5)), 1), ("A 000", ((0x24, 0), (0x25, 0), (0x27, 5)), 1),
                            ("B FF", ((0x26, 0xff), (0x27, 10)), 2), ("B 80", ((0x26, 0x80), (0x27, 10)), 2),
                            ("A without its flag", ((0x24, 0xff), (0x25, 3), (0x27, 1)), 1)]:
        names += ["timer %s, %s time" % (name, n) for n in ("first", "second", "third")] + ["timer %s, flag reset" % name]
        t += "".join(write % r for r in regs) + "	moveq	#%d, %%d3\n	moveq	#2, %%d5\n2:	bsr	flag\n" % bit
        t += write % (0x27, regs[-1][1] & 15 | 16 * bit) + "	dbra	%d5, 2b\n	bsr	look\n" + write % (0x27, 0x30)
    names += ["both flags", "switched off", "A reset", "B reset", "after the reset of the chip", "and later"]
    t += write % (0x24, 0xff) + write % (0x26, 0xff) + write % (0x27, 15) + "	bsr	wait\n	bsr	look\n" + write % (0x27, 0) + "	bsr	look\n"
    t += write % (0x27, 0x10) + "	bsr	look\n" + write % (0x27, 0x20) + "	bsr	look\n" + write % (0x27, 15) + "	bsr	wait\n"
    t += "	move.w	#0, 0xa11200\n	bsr	wait\n	move.w	#0x100, 0xa11200\n	bsr	look\n	bsr	wait\n	bsr	look\n"
    flags(group, names, *(words(r, len(names)) for r in run(t, 70)))


def fm_by_the_z80():
    """the same as a player of sound in the Z80 does it"""
    group = Group("flags of the FM chip, by the Z80")
    write = "	ld de, 0x%02x%02x\n	call write\n"
    z = """
	di
	ld sp, 0x2000
	ld ix, 0x1800
	jr begin
write:	ld a, (0x4000)
	rlca
	jr c, write
	ld a, d
	ld (0x4000), a
	ld a, e
	ld (0x4001), a
	ret
busy:	ld bc, 0
bus1:	inc bc
	ld a, (0x4000)
	rlca
	jr c, bus1
keep:	ld (ix+0), b
	ld (ix+1), c
	inc ix
	inc ix
	ret
flag:	ld bc, 0
fla1:	inc bc
	ld a, (0x4000)
	and h
	jr z, fla1
	jr keep
begin:
""" + write % (0x27, 0x30) + write % (0x2b, 0) + "	call busy\n"
    names = ["busy after data"]
    for name, regs, bit in (("A 3FF", ((0x24, 0xff), (0x25, 3), (0x27, 5)), 1), ("A 340", ((0x24, 0xd0), (0x25, 0), (0x27, 5)), 1),
                            ("B FF", ((0x26, 0xff), (0x27, 10)), 2), ("B C8", ((0x26, 0xc8), (0x27, 10)), 2)):
        z += "".join(write % r for r in regs) + "	ld h, %d\n" % bit
        for n in "first", "second", "third":
            names.append("timer %s, %s time" % (name, n))
            z += "	call flag\n" + write % (0x27, regs[-1][1] & 15 | 16 * bit)
        z += write % (0x27, 0x30)
    z += "	ld bc, 0x5aa5\n	call keep\nl:	jr l\n"
    t = """
	lea	z0, %a0
	move.w	#n0, %d0
	bsr	load
	moveq	#30, %d6
2:	bsr	blank
	dbra	%d6, 2b
	move.w	#0x100, 0xa11100
	lea	0xa01800, %a0
	moveq	#0x3f, %d0
1:	move.b	(%a0)+, (%a6)+
	dbra	%d0, 1b
"""
    names.append("the end")
    flags(group, names, *(words(r, len(names)) for r in run(t, 40, [z])))


def main():
    Group.word = sys.argv[1] if len(sys.argv) > 1 else ""
    for name, group in (("speed z80", of_the_z80), ("speed 68000", of_the_68000), ("reads 68000", by_the_68000), ("reads z80", by_the_z80), ("pads", pads),
                        ("interrupt z80", of_the_z80_line), ("interrupt 68000", of_the_68000_line), ("exceptions", exceptions), ("fm 68000", fm),
                        ("fm z80", fm_by_the_z80)):
        if Group.word in name:
            group()
    print("%d compared, %d different" % (Group.compared, Group.different))
    return Group.different != 0


if __name__ == "__main__":
    sys.exit(main())
