#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/rows.py [--frames N] NEW OLD [PROGRAM...]: our own test programs in the new core and in the present one.

Two right cores are not equally fast, above all with a special chip.  So a picture is never compared with the one that has
the same number, but what a program shows one after another (docs/snes-lessons.md, "How to compare them"):

  pictures  the row of different pictures: each that is like the one before is left out.  From one of the first FIRST on the
            rows must be the same, up to the end of the shorter one
  colours   for the programs that show a running sum as a colour.  The new core notes each colour that is written (rows.c).
            The present one is not opened, so there it is the colours of the lines on the screen: each must be in the list of
            the new core, in the same order, and not further on than MANY.  A slower core does not get so far in the same
            time, so the colours behind the end of its list are not compared.  The screen of the new core must fit its list, too
  moving    the colours only have to go on changing (sa1idle)

The kind goes by the name of the program.  Neither core may stand still at the end while the other one goes on.  A new core
that shows less than a tenth of what the present one shows is wrong, too: that is too little to say anything.  gsu-alu may
show less, because its jobs are long and take no time in the present core.

Without a PROGRAM: EVERY, what every core must show by the table in docs/snes-lessons.md, "Our own test programs".  If some
of the files are missing, that is said, and is a mistake.  A program with a chip of NOT_YET may be refused by the new core.

NEW and OLD are the commands that run tools/pr-run.c with one core each; test/rows.sh builds them.  The present core is run,
never read.  Exit 1: something is not the same.
"""
import argparse
import os
import shlex
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from fnmatch import fnmatch

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import games

TOP = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
FOLDERS = [os.path.join(TOP, "build/ext/snes-free/gen"), os.path.join(TOP, "build/out/snes/genroms")]
EVERY = """c-battle1 c-battle2 c-cave1 c-cave2 c-field1 c-field2 c-run1 c-run2 opttest-v0 opttest-v1 opttest-v2 opttest-v3 spckeyon sramexec
    c-race1 c-race2 dsp1state c-poly1 c-poly2 c-spin1 c-spin2 gsustate gsuslice gsuprefix gsu-alu
    c-sa1-1 c-sa1b-1 sa1lock-v0 sa1lock-v1 sa1lock-v2 sa1lock-v3 sa1idle""".split()
SAME_FILES = ["opt0", "opt1", "opt2"]	# as opttest-v0 to v2
NOT_YET = "c-sa1* sa1*".split()	# whoever adds the chip takes them out
COLOURS = "gsustate gsustale gsuslice gsuprefix gsu-alu gsu-span dsp1state dsp1raster spckeyon sramexec".split()
MOVING = ["sa1idle"]
FIRST = 5	# the rows must be the same from one of so many pictures on: before it the screen is switched on
# so far on in the list the next colour may stand that is seen; a right core needed 1, 3, 9, 6 and 12, 13, 12, 35.  It depends
# on how many colours the present core writes while it shows a line.  64 for those that nobody could measure yet
MANY = {"sramexec": 2, "spckeyon": 4, "dsp1state": 12, "dsp1raster": 12, "gsustate": 16, "gsuslice": 16, "gsuprefix": 16, "gsu-alu": 45}
# not less than a tenth; a right core shows 1/28 here: 15,500 instructions of the chip for a job, and that is a third of a picture
PART = {"gsu-alu": 40}
PAUSE = 20	# after so many pictures without a change a program stands still; the longest pause is 16, in spckeyon


def row(pictures):
    """(number, picture) of each picture that is not like the one before"""
    out = []
    for i, p in enumerate(pictures):
        if p is not None and (not out or p != out[-1][1]):
            out.append((i, p))
    return out


def same(a, b):
    """the longest row that begins at one of the first pictures of both: (length, begin in a, begin in b)"""
    best = (0, 0, 0)
    for i in range(min(FIRST, len(a))):
        for j in range(min(FIRST, len(b))):
            k = 0
            while i + k < len(a) and j + k < len(b) and a[i + k][1] == b[j + k][1]:
                k += 1
            best = max(best, (k, -i, -j))
    return best[0], -best[1], -best[2]


def dots(p, q):
    if p[0] != q[0]:
        return "another size"
    x, y = (np.frombuffer(v[1], "<u2").reshape(-1, v[0] >> 16) for v in (p, q))
    lines = np.flatnonzero((x != y).any(1))
    return "%d dots, lines %d to %d" % ((x != y).sum(), lines[0], lines[-1])


def still(pictures):
    return row(pictures)[-1][0] < len(pictures) - PAUSE


def ends(new, old, found, there, part=10):
    """what is wrong with the end and with how much there was to compare"""
    if still(new) and not still(old):
        return "nothing changes after picture %d; the present core goes on" % row(new)[-1][0]
    if still(old) and not still(new):
        return "in the present core nothing changes after picture %d; the new one goes on" % row(old)[-1][0]
    if part * found < there:
        return "that is too little to say that they are the same"
    return None


def by_pictures(new, old):
    a, b = row(new), row(old)
    k, i, j = same(a, b)
    said = "%d and %d different pictures, the same from %d and %d on: %d" % (len(a), len(b), i + 1, j + 1, k)
    if i + k < len(a) and j + k < len(b):
        x, y = a[i + k], b[j + k]
        return said, "then picture %d is not like %d of the present core: %s" % (x[0], y[0], dots(x[1], y[1]))
    return said, ends(new, old, k, len(b))


def seen(pictures):
    """the colours of the lines, one after another"""
    out = []
    for p in pictures:
        if p is None:
            continue
        for c in np.frombuffer(p[1], "<u2").reshape(-1, p[0] >> 16)[:, 128].tolist():
            c = (c >> 11, c >> 6 & 31, c & 31)
            if not out or c != out[-1]:
                out.append(c)
    return out


def written(log):
    c, out = [0, 0, 0], [(0, 0, 0)]
    for v in log:
        for i in range(3):
            if v & 0x20 << i:
                c[i] = v & 31
        if tuple(c) != out[-1]:
            out.append(tuple(c))
    return out


def look(some, list_, many):
    """(how many of some are in the list one after another, the furthest step, whether the next one is really missing)"""
    at = far = 0
    for k, c in enumerate(some):
        there = next((i for i in range(at, min(at + many + 1, len(list_))) if list_[i] == c), None)
        if there is None:
            return k, far, at + many < len(list_)
        far, at = max(far, there - at), there
    return len(some), far, False


def by_colours(new, old, log, many, part):
    list_, some, own = written(log), seen(old), seen(new)
    k, far, missing = look(some, list_, many)
    said = "%d colours written, %d seen in the present core, %d of them found, at most %d further on" % (len(list_), len(some), k, far)
    if missing:
        return said, "colour %d of the present core is not among the next %d" % (k, many)
    wrong = ends(new, old, k, len(some), part)
    k = look(own, list_, many)[0]
    if not wrong and k < len(own):
        wrong = "colour %d on the screen of the new core is not what the program wrote" % k
    return said, wrong


def refused(cmd, rom, name):
    """no picture came out of the new core: None if it may refuse this program, else what is wrong"""
    code = subprocess.run([*cmd, rom, "--frames=0"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode
    if code != 3:	# tools/pr-run.c: the core does not load it
        return "the new core does not run to the end"
    return None if any(fnmatch(name, e) for e in NOT_YET) else "the new core does not take it"


def program(args, rom):
    """(name, what was compared, what is wrong)"""
    name = os.path.splitext(os.path.basename(rom))[0]
    n = "--frames=%d" % args.frames
    with ThreadPoolExecutor(2) as two, tempfile.NamedTemporaryFile() as f:
        other = two.submit(games.run, shlex.split(args.old), rom, n)
        cmd = ["env", "ROWS_LOG=" + f.name, *shlex.split(args.new)]
        records, old, log = games.run(cmd, rom, n), other.result(), f.read()
        if records is None:
            return name, "", refused(cmd, rom, name)
    if old is None:
        raise SystemExit(name + ": the present core does not run it")
    new, old = games.pictures(records), games.pictures(old)
    if name in MOVING:
        return name, "%d different pictures" % len(row(new)), ends(new, old, 1, 1)
    if name in COLOURS:
        return name, *by_colours(new, old, log, MANY.get(name, 64), PART.get(name, 10))
    return name, *by_pictures(new, old)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--frames", type=int, default=300)
    p.add_argument("new")
    p.add_argument("old")
    p.add_argument("programs", nargs="*")
    args = p.parse_args()
    if args.frames < 100:
        p.error("at least 100 pictures: spckeyon changes only every 16")
    missing, bad, not_yet = [], 0, []
    if not args.programs:
        for name in EVERY:
            there = [f for f in (os.path.join(d, name + ".sfc") for d in FOLDERS) if os.path.exists(f)]
            args.programs += there[:1]
            missing += [] if there else [name]
        if not args.programs:
            print('our own programs: skipped, they are not there (docs/snes-lessons.md, "Our own test programs")')
            return 0
    with ThreadPoolExecutor(max(1, os.cpu_count() // 2)) as pool:
        for name, said, wrong in pool.map(lambda g: program(args, g), args.programs):
            if not said and not wrong:
                not_yet.append(name)
                continue
            print("%-12s %s%s" % (name, said, "" if name in EVERY + SAME_FILES else " (only for the present core)"))
            if wrong:
                print("  WRONG " + wrong)
                bad += 1
    if not_yet:
        print("not in the new core yet: " + " ".join(not_yet))
    if missing:
        print("  WRONG not there, so not compared: " + " ".join(missing))
    print("our own programs: %d of %d wrong" % (bad, len(args.programs) - len(not_yet)))
    return bool(bad or missing)


if __name__ == "__main__":
    sys.exit(main())
