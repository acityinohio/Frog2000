#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/speed.py [--old CMD] NEW: how long instructions take, against the tables of the W65C816S data sheet.

For each instruction a cartridge is made that does it some millions of times and then shows blue.  The picture in which
that happens must be the one that the tables give: slow memory takes 8 clocks (2.68 MHz), an internal cycle 6, and
40 clocks of each line (of 1364) belong to the refresh of the memory ("Timing", wiki.superfamicom.org).

NEW and CMD as in games.py.  The present core is only shown.  It leaves out the refresh and a cycle here and there, so
many games start earlier in it than in the new one.
"""
import argparse
import os
import shlex
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

import games

# name, bytes, cycles in slow memory, internal cycles.  A is 8 bits wide, X and Y 16; Y is 0; 7E0300 stands in 10-12
WORK = [
    ("NOP", "ea", 1, 1),
    ("LDA #", "a901", 2, 0),
    ("LDA dp", "a520", 3, 0),
    ("LDA dp, 16 bits, and REP, SEP", "c220a520e220", 8, 2),
    ("LDA (dp)", "b210", 5, 0),
    ("LDA (dp),Y", "b110", 5, 1),
    ("STA (dp),Y", "9110", 5, 1),
    ("LDA [dp]", "a710", 6, 0),
    ("LDA [dp],Y", "b710", 6, 0),
    ("STA [dp],Y", "9710", 6, 0),
    ("LDA abs", "ad0002", 4, 0),
    ("LDA abs,Y", "b90002", 4, 1),
    ("STA abs,Y", "990002", 4, 1),
    ("LDA long", "af00037e", 5, 0),
    ("LDA stack", "a301", 3, 1),
    ("INC dp", "e620", 4, 1),
    ("INC abs, 16 bits, and REP, SEP", "c220ee2002e220", 11, 3),
    ("LSR abs", "4e0002", 5, 1),
    ("INY", "c8", 1, 1),
    ("XBA", "eb", 1, 2),
    ("BRA", "8000", 2, 1),
    ("PHA PLA", "4868", 4, 3),
    ("PHX PLX", "dafa", 6, 3),
    ("JSR RTS", "20f0ff", 8, 4),
    ("JSL RTL", "22f2ff00", 11, 3),
]
LOOPS = 65536


def cartridge(work):
    code = bytes.fromhex("7818fbc210e220" "a9808d0021" "9c21219c2221a97c8d2221")  # native, dark, colour 0 is blue
    code += bytes.fromhex("6410a9038511a97e8512" "a00000a20000")
    start = len(code)
    code += work + b"\xca\xf0\x03\x4c" + (0x8000 + start).to_bytes(2, "little")  # DEX, BEQ, JMP
    code += bytes.fromhex("a90f8d002180fe")
    d = bytearray(b"\xea" * 0x10000)
    d[: len(code)] = code
    d[0x7FF0], d[0x7FF2] = 0x60, 0x6B  # RTS, RTL
    d[0x7FC0:0x7FD5] = b" " * 21
    d[0x7FD5:0x7FDA] = b"\x20\0\6\0\1"
    d[0x7FDC:0x7FE0] = b"\xff\xff\0\0"
    d[0x7FFC:0x7FFE] = b"\0\x80"
    return bytes(d)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--old")
    p.add_argument("new")
    args = p.parse_args()
    cores = [shlex.split(c) for c in (args.new, args.old) if c]

    def one(w):
        name, code, slow, fast = w
        code = bytes.fromhex(code)
        times = 40 // len(code)
        clocks = LOOPS * (times * (slow * 8 + fast * 6) + 54)
        want = clocks / (1364 - 40) * 1364 / (262 * 1364 - 2)
        got = []
        with tempfile.NamedTemporaryFile(suffix=".sfc") as f:
            f.write(cartridge(code * times))
            f.flush()
            for c in cores:
                shown = games.pictures(games.run(c, f.name, "--frames=%d" % (want + 8)) or [])
                got.append(next((i for i, x in enumerate(shown) if any(x[1])), -1))
        return name, want, got

    bad = 0
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        for name, want, got in pool.map(one, WORK):
            wrong = not -1 <= got[0] - want < 0.6
            bad += wrong
            if wrong or args.old:
                print("%s%-32s picture %4d, by the tables %6.1f%s" % (
                    "  WRONG " if wrong else "", name, got[0], want, ", present core %4d" % got[1] if args.old else ""))
    print("speed: %d instructions, %d wrong" % (len(WORK), bad))
    return bad != 0


if __name__ == "__main__":
    sys.exit(main())
