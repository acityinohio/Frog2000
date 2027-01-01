#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/games.py [--old CMD] [--frames N] NEW GAME...: games in our core, and beside the one before it.

NEW is tools/pr-run.c with our core (test/gate.sh builds it, with -DGATE: brightness and the rounding of mode 7
like snes9x2005, two known differences that would hide all others).  CMD runs the same program with snes9x2005, the core
before; it is run, never read.  Without --old only what our core must do by itself is tested:

  state     a state saved in the middle, loaded in a new process: every picture, sound and memory after it is the same
  skip      pictures that nobody sees change no sound, no memory, and no picture that is seen

and with it, from power on, without buttons:

  pictures  each one is, dot by dot, one that snes9x2005 shows at most 14 pictures earlier or later
  memory    picture memory and battery memory at the end are the same (n is a multiple of 60)
  sound     as loud as snes9x2005 within 1 dB

DIFFERENT lists the games where something else is right, or cannot be the same, with the reason.  A game that is
not listed must pass everything; a listed one must not get worse.
"""
import argparse
import os
import shlex
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

import numpy as np

NEAR = 14
# game: (pictures that may differ, bytes of picture memory that may differ, dB that the sound may differ, reason),
# and one reason more if the battery memory differs
HALF = "a picture that is switched on halfway: dark above, drawn below; snes9x2005 draws all of it"
LATE = "a picture that is switched on halfway, at a later line than in snes9x2005"
TIME = "something moves at another moment: "
CX4 = "the header names no battery memory, and the cartridge has none; snes9x2005 reports 4 KiB"
DIFFERENT = {
    "SNES_11.sfc": (1, 0, 1.0, LATE),
    "SNES_12.sfc": (1, 0, 1.0, LATE),
    "SNES_13.sfc": (1, 0, 1.0, HALF),
    "moonbase.smc": (1, 0, 1.0, HALF),
    "astrohawk.smc": (190, 19260, 1.0, "it copies while the picture is on, which a console refuses; snes9x2005 takes it"),
    "horizontal-shooter.sfc": (289, 550, 1.0, "the file has no full number of banks; snes9x2005 reads zeros where it still has data"),
    "jetpilotrising.sfc": (30, 0, 1.0, "windows joined with XNOR: the last dot is X2 as described, one further in snes9x2005"),
    "smalltext.sfc": (282, 0, 1.0, "interlace: snes9x2005 shows everything a row lower"),
    "speed_test_v51.sfc": (300, 93, 1.0, "it shows how fast the SA-1 is: 10.07 MHz here and on photos of a real cartridge, 10.38 in snes9x2005",
                           "the chip counts there"),
    "bucket.smc": (12, 0, 1.0, TIME + "some pictures come earlier"),
    "furryrpg.sfc": (0, 1, 1.0, TIME + "a number that counts pictures is one less"),
    "kannagi.smc": (297, 0, 1.0, TIME + "it shows how long its work takes"),
    "saf.smc": (106, 0, 1.0, TIME + "it jumps with the music"),
    "nwarpdaisakusen.smc": (0, 0, 11.0, "snes9x2005 stops each piece of music after about 1/8 second"),
    # after more than 1,900 pictures also its race: chips/dsp1.md
    "Super Mario Kart.smc": (120, 0, 1.3, TIME + "the chip DSP-1 takes its time, so all begins 19 pictures later"),
    "tchouv2.smc": (0, 0, 2.0, "an echo that is fed back in full, where the order of its filter counts: 1.8 dB, and 1.2 with the curve between samples"),
    "Mega Man X2.smc": (0, 0, 1.0, "", CX4),
    "Mega Man X3.smc": (0, 0, 1.0, "", CX4),
}
# the names that two of the files have in build/roms (bench/homebrew-roms/SHA256SUMS)
DIFFERENT["moonbase_m7test.smc"], DIFFERENT["kannagi_mode7.smc"] = DIFFERENT["moonbase.smc"], DIFFERENT["kannagi.smc"]


def run(cmd, rom, *more):
    p = subprocess.run([*cmd, rom, *more], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    if p.returncode:
        return None
    d, i, out = p.stdout, 0, []
    while i + 16 <= len(d):
        _, kind, a, n = struct.unpack_from("<4I", d, i)
        out.append((chr(kind), a, d[i + 16 : i + 16 + n]))
        i += 16 + n
    return out


def frames(records):
    out = []
    for r in records:
        if r[0] == "F":
            out.append([])
        elif out and r[0] in "VAD":
            out[-1].append(r)
    return out


def of(kind, records):
    return [r for r in records if r[0] == kind]


def itself(new, rom, n):
    """what the core promises whatever the one before does"""
    wrong, middle = [], n * 2 // 5
    saved = run(new, rom, "--frames=%d" % n, "--save=%d" % middle)	# that saving changes nothing: interface.c
    if saved is None:
        return None, ["the core does not load it"]
    whole = [r for r in saved if r[0] != "S"]
    with tempfile.NamedTemporaryFile() as f:
        f.write(of("S", saved)[0][2])
        f.flush()
        rest = run(new, rom, "--frames=%d" % (n - middle), "--load=" + f.name)
    a, b = frames(whole)[middle:], frames(rest)
    # with interlace the first picture has no older half
    first = 1 if any(r[1] & 0xFFFF > 240 for r in a[0]) else 0
    if a[first:] != b[first:]:
        wrong.append("state: picture or sound %d is another" % next(i for i in range(first, len(a)) if a[i] != b[i]))
    if of("M", whole)[-4:] != of("M", rest)[-4:]:
        wrong.append("state: the memory at the end is another")
    skip = run(new, rom, "--frames=%d" % n, "--skip=b6db6db6")	# two of three
    if of("A", skip) != of("A", whole) or of("M", skip) != of("M", whole):
        wrong.append("skip: the sound or a memory is another")
    seen = [(a, b) for a, b in zip(frames(whole), frames(skip)) if of("V", b)]
    if not n // 4 < len(seen) < n // 2:
        wrong.append("skip: %d pictures of %d" % (len(seen), n))
    if any(of("V", a) != of("V", b) for a, b in seen if of("V", a)[0][1] & 0xFFFF <= 240):
        wrong.append("skip: a picture is another")
    return whole, wrong


def pictures(records):
    out = []
    for f in frames(records):
        v = of("V", f)
        out.append((v[0][1], (np.frombuffer(v[0][2], "<u2") & 0xFFDF).tobytes()) if v else out[-1] if out else None)
    return out


def beside(old, whole, rom, n):
    other = run(old, rom, "--frames=%d" % (n + NEAR))	# a few more, to look for the last ones, too
    if other is None:
        return None
    a, b = pictures(whole), pictures(other)
    starts = [i for i, r in enumerate(other) if r[0] == "F"]
    other = other[: starts[n]]
    differ = sum(p not in b[max(0, i - NEAR) : i + NEAR + 1] for i, p in enumerate(a))
    memory = [{r[1]: r[2] for r in of("M", x)} for x in (whole, other)]
    vram = sum(x != y for x, y in zip(memory[0][3], memory[1][3]))
    loud = []
    for x in (whole, other):
        s = np.frombuffer(b"".join(r[2] for r in of("A", x)), "<i2").astype(float)
        loud.append(20 * np.log10(max(1.0, np.sqrt((s ** 2).mean()))))
    return differ, vram, loud[0] - loud[1], memory[0][0] == memory[1][0]


def game(args, rom):
    name = os.path.basename(rom)
    whole, wrong = itself(shlex.split(args.new), rom, args.frames)
    line = "%-34s" % name[:34]
    if whole is not None and args.old:
        got = beside(shlex.split(args.old), whole, rom, args.frames)
        if got is None:
            wrong.append("snes9x2005 does not load it")
        else:
            differ, vram, db, sram = got
            may = DIFFERENT.get(name, (0, 0, 1.0, ""))
            line += "%4d pictures and %5d bytes differ, %+.1f dB" % (differ, vram, db)
            if differ > may[0]:
                wrong.append("%d pictures differ, %d may" % (differ, may[0]))
            if vram > may[1]:
                wrong.append("%d bytes of picture memory differ, %d may" % (vram, may[1]))
            if abs(db) > may[2]:
                wrong.append("the sound is %+.1f dB louder, %.1f may be" % (db, may[2]))
            if not sram and len(may) < 5:
                wrong.append("the battery memory differs")
            for reason in filter(None, may[3:]):
                line += "\n    " + reason
    return line, wrong


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--old")
    p.add_argument("--frames", type=int, default=300)
    p.add_argument("new")
    p.add_argument("games", nargs="+")
    args = p.parse_args()
    bad = 0
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        for line, wrong in pool.map(lambda g: game(args, g), args.games):
            if args.old or wrong:
                print(line)
            for w in wrong:
                print("  WRONG " + w)
            bad += bool(wrong)
    print("games: %d of %d wrong%s" % (bad, len(args.games), "" if args.old else " (states and skipped pictures)"))
    return bad != 0


if __name__ == "__main__":
    sys.exit(main())
