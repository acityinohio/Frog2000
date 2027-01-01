#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""present.py: runs small programs of our own, or games, in this core and in the present one, and gives back what both did.

A module for the other scripts here.  The present core is only run, never read: it is a black box that gives pictures, sound and memory.
It is no judge either.  Where the two differ, the fact sheets say who is right.

  rom = program('''  start of the program in 68000 assembly ... ''')
  new, old = here(rom, 60), there(rom, 60)
  new.ram[0:16], old.ram[0:16]      the memory FF0000-FFFFFF after the last frame, as the 68000 sees it (kind "sms", "gg": C000-DFFF)
  new.pictures[59]                  rows of dots, each three parts of 0 to 1 (numpy: height, width, 3); new.codes[59] the numbers of md.h
  new.sound, new.rate               two columns, samples a second

Needs python3-numpy, binutils-m68k-linux-gnu (the assembler) and gcc; for there(): qemu of tools/pr-qemu.sh and tools/pr-run.c
with the present core, which present.sh builds.
RUN=FILE names another program instead of this core, for example one with a mistake in it: it is taken as it is.
"""
import os
import re
import struct
import subprocess
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOP = os.path.dirname(os.path.dirname(HERE))
WORK = os.environ.get("WORK", os.path.join(TOP, "build", "genesis-new"))
QEMU = os.environ.get("QEMU", os.path.join(TOP, "build/in/qemu-pr/inst/bin/qemu-mipsel"))
PRESENT = os.environ.get("PRESENT", os.path.join(WORK, "present"))
RUN = os.environ.get("RUN", os.path.join(WORK, "run"))
PARTS = "run.c machine.c pads.c cart.c vdp.c picture.c vdp4.c picture4.c sms.c fm.c psg.c sound.c".split()
UP, DOWN, LEFT, RIGHT, B, C, A, START, Z, Y, X, MODE = (1 << i for i in range(12))      # PAD_... of md.h
LIBRETRO = {UP: 4, DOWN: 5, LEFT: 6, RIGHT: 7, B: 0, C: 8, A: 1, START: 3, Z: 11, Y: 9, X: 10, MODE: 2}
MCLK_NTSC, LINE = 53693175, 3420

HEAD = """
	.text
	.long 0xfffffe00, start
	.rept 26
	.long other
	.endr
	.long level4, other, level6, other
	.rept 32
	.long other
	.endr
	.ascii "SEGA MEGA DRIVE (C)TEST 2026.DEC"
	.org 0x180
	.ascii "GM 00000000-00"
	.org 0x190
	.ascii "J               "
	.long 0, 0xfffff, 0xff0000, 0xffffff
	.org 0x1f0
	.ascii "JUE             "
other:	rte
start:	move.w	#0x2700, %sr
	move.b	0xa10001, %d0
	andi.b	#15, %d0
	beq.s	1f
	move.l	#0x53454741, 0xa14000
1:	lea	0xc00004, %a5		| control port in a5, data port in a4, for the whole program
	lea	0xc00000, %a4
	move.w	#0x8004, (%a5)
	move.w	#0x8104, (%a5)
	move.w	#0x8f02, (%a5)
"""
TAIL = """
stop:	bra.s	stop
	.balign	2
"""


class Run:
    """what a core did: pictures, codes (this core only), sound, rate, ram, save"""


def need_run():
    """builds this core for this computer, if that is not done yet or something is newer"""
    if "RUN" in os.environ and os.path.exists(RUN):
        return
    src = [os.path.join(HERE, f) for f in os.listdir(HERE) if f.endswith((".c", ".h"))]
    if os.path.exists(RUN) and all(os.path.getmtime(f) < os.path.getmtime(RUN) for f in src):
        return
    os.makedirs(os.path.dirname(RUN), exist_ok=True)
    tmp = RUN + ".%d" % os.getpid()
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-o", tmp] + [os.path.join(HERE, p) for p in PARTS] + ["-lm"], check=True)
    os.rename(tmp, RUN)


def assemble(text):
    """68000 assembly (GNU as) to bytes, from address 0"""
    with tempfile.TemporaryDirectory() as d:
        with open(d + "/p.s", "w") as f:
            f.write(text)
        subprocess.run(["m68k-linux-gnu-as", "-m68000", "--register-prefix-optional", "-o", d + "/p.o", d + "/p.s"], check=True)
        subprocess.run(["m68k-linux-gnu-ld", "-Ttext=0", "--oformat", "binary", "-o", d + "/p", d + "/p.o"], check=True, stderr=subprocess.DEVNULL)
        with open(d + "/p", "rb") as f:
            return f.read()


def program(text, size=0x20000):
    """a cartridge: head, start with the picture chip in mode 5 and the display off, then this text, then a loop for ever.  The labels level4
    and level6 are the routines of the line and the frame interrupt, if the text has them"""
    none = [label for label in ("level4", "level6") if not re.search("^%s:" % label, text, re.M)]
    b = assemble(HEAD + "".join("\t.set\t%s, other\n" % label for label in none) + text + TAIL)
    return b + bytes(max(0, size - len(b)))


def swapped(b):
    """words of this computer to the order of the 68000"""
    return np.frombuffer(b, "<u2").byteswap().tobytes()


def file_of(rom, kind):
    if isinstance(rom, str):
        return rom, False
    f = tempfile.NamedTemporaryFile(suffix="." + kind, delete=False)
    f.write(rom)
    f.close()
    return f.name, True


def here(rom, frames, buttons=(), kind="gen", more=()):
    """this core; buttons: pairs (frame, mask of UP DOWN ...), the second pad 16 bits higher"""
    need_run()
    name, mine = file_of(rom, kind)
    r = Run()
    with tempfile.TemporaryDirectory() as d:
        cmd = [RUN, name, "-n", str(frames), "-v", d + "/v", "-w", d + "/w", "-o", "%d:%s/s" % (frames - 1, d)] + list(more)
        for f, m in buttons:
            cmd += ["-b", "%d:%x" % (f, m)]
        p = subprocess.run(cmd, stderr=subprocess.PIPE)
        if mine:
            os.unlink(name)
        if p.returncode:
            raise RuntimeError("this core: " + p.stderr.decode(errors="replace"))
        with open(d + "/v", "rb") as f:
            v = f.read()
        with open(d + "/w", "rb") as f:
            w = f.read()
        with open(d + "/s", "rb") as f:
            r.state = f.read()              # the block md
    r.ram = swapped(r.state[:0x10000]) if kind == "gen" else r.state[0x20000:0x22000]
    r.codes, at = [], 0
    while at < len(v):
        x, y = struct.unpack_from("<HH", v, at)
        r.codes.append(np.frombuffer(v, "<u2", x * y, at + 4).reshape(y, x))
        at += 4 + 2 * x * y
    most = 14 if kind == "gen" else 15
    r.pictures = [np.stack([c & 15, c >> 4 & 15, c >> 8 & 15], 2) / np.float32(most) for c in r.codes]
    r.rate = struct.unpack_from("<I", w, 24)[0]
    r.sound = np.frombuffer(w[44:], "<i2").reshape(-1, 2)
    return r


def there(rom, frames, buttons=(), kind="gen"):
    """the present core"""
    name, mine = file_of(rom, kind)
    r = Run()
    with tempfile.NamedTemporaryFile("w", suffix=".script", delete=False) as f:
        f.write("0 0\n")
        for at, m in buttons:
            f.write("%d %x\n" % (at, sum(1 << LIBRETRO[k] for k in LIBRETRO if m & k)))
    o = subprocess.run(["setarch", "-R", QEMU, "-cpu", "24Kc", PRESENT, name, "--frames=%d" % frames, "--script=" + f.name],
                       stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout
    os.unlink(f.name)
    if mine:
        os.unlink(name)
    r.pictures, r.save, r.ram, sound, at, last = [], b"", b"", [], 0, None
    while at + 16 <= len(o):
        _, kind_of, a, n = struct.unpack_from("<4I", o, at)
        at += 16
        k = chr(kind_of & 255)
        if k == "V":
            w, h = a >> 16, a & 0xffff
            p = np.frombuffer(o, "<u2", n // 2, at).reshape(h, -1)[:, :w]
            last = np.stack([p >> 11, p >> 5 & 63, p & 31], 2) / np.array([31, 63, 31], "f4")
        if k in "VD":
            r.pictures.append(last)
        if k == "A":
            sound.append(np.frombuffer(o, "<i2", n // 2, at))
        if k == "M" and a == 0:
            r.save = o[at:at + n]
        if k == "M" and a == 2:
            r.ram = swapped(o[at:at + n]) if kind == "gen" else o[at:at + n]
        at += n
    if not r.pictures:
        raise RuntimeError("the present core gave nothing")
    r.sound = np.concatenate(sound).reshape(-1, 2) if sound else np.zeros((0, 2), "i2")
    return r
