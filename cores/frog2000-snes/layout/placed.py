#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""placed.py ARCHIVE NM PROGRAM: do the functions of the core lie in the finished program (with its symbols) where the
order beside ARCHIVE (NAME.order, which order.py wrote for the linker) wants them, modulo 8 KiB, one way of the instruction
cache?

A program that was linked without the order, or with another one, gives the same pictures and is slower: nothing else
shows it.  The pieces that cut.py cut off a function have no name of their own; they come out of the same file.
"""
import re
import subprocess
import sys

WAY = 8192
archive, nm, program = sys.argv[1:]


def names(*args):
    return subprocess.run([nm, *args], capture_output=True, text=True, check=True).stdout


order = open(archive.removesuffix(".a") + ".order").read()
# some assembly begins with a table: then the function lies behind the beginning of its section
within = {(o, n): int(a, 16) for o, a, n in re.findall(r":(\w+)\.o:([0-9a-f]+) \w (\w+)$", names("-A", archive), re.M)}
want = {n: int(at) + within.get((o, n), 0)
        for at, o, n in re.findall(r"^  \. = frog_order \+ (\d+);\n  \*(\w+)\.o\(\.text\.(\w+)\)$", order, re.M)}
at = {}
for l in names(program).splitlines():
    if m := re.fullmatch(r"([0-9a-f]+) \w (\w+)", l):
        at.setdefault(m[2], set()).add(int(m[1], 16))       # two files can have a function of the same name
base = min(at.get("frog_order", {1}))
there = [n for n in want if n in at]
bad = [n for n in there if not any((a - base - want[n]) % WAY == 0 for a in at[n])]
if base % WAY:
    sys.exit("FAIL the code of the core does not begin at a multiple of 8 KiB: was the program linked with the order?")
if any(a % WAY for a in at.get("cpu_mips_tables", {1})):
    sys.exit("FAIL the 65816 does not begin at a multiple of 8 KiB")
if len(there) < 200:
    sys.exit(f"FAIL only {len(there)} functions of the order are in the program")
if bad:
    sys.exit(f"FAIL {len(bad)} of {len(there)} functions lie elsewhere: {' '.join(bad[:10])}")
print(f"ok   {len(there)} functions of the core where the order wants them")
