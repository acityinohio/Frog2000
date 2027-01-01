#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""placed.py ARCHIVE PREFIX PROGRAM...: do the functions and the data of the core lie in these finished programs (with
their symbols) where the order beside ARCHIVE (NAME.order, which order.py and data.py wrote for the linker) wants
them, modulo 8 KiB, one way of each cache?  PREFIX: that of the tools, ${X} of cores/common.sh.

A program that was linked with another order gives the same pictures and is slower: nothing else shows it.  Of the
pieces that order.py puts at one place together only the first is looked at, if it has a name; the blocks of the
processors in assembly (block.py) have their places inside, and only have to begin at a multiple of 8 KiB.  What the
order does not name lies anywhere: so it has to name every piece of the code, and nothing that is not there, or it is
the order of another archive.
"""
import re
import subprocess
import sys

WAY = 8192
archive, prefix, programs = sys.argv[1], sys.argv[2], sys.argv[3:]


def run(tool, *args):
    return subprocess.run([prefix + tool, *args], capture_output=True, text=True, check=True).stdout


within = {}                             # (object, section) -> where each name stands in it
text = re.split(r"^(\w+)\.o: +file format .*$", run("objdump", "-t", archive), flags=re.M)
for obj, symbols in zip(text[1::2], text[2::2]):
    for at, section, name in re.findall(r"^(\w+) .{7} (\.\S+)\t\w+ (?:.* )?(\w[\w.]*)$", symbols, re.M):
        within.setdefault((obj, section), {})[name] = int(at, 16)
with open(archive.removesuffix(".a") + ".order") as f:
    order = f.read()
text = re.split(r"^(\w+)\.o: +file format .*$", run("objdump", "-hw", archive), flags=re.M)
there = {(obj, s) for obj, list_ in zip(text[1::2], text[2::2])
         for s in re.findall(r"^ *\d+ (\.\S+) ", list_, re.M)}
named = set(re.findall(r"^  \*(\w+)\.o\((\S+)\)", order, re.M))
blocks = {k for k, names in within.items() if k[1].removeprefix(".text.") + "_begin" in names}
if other := {k for k in there - named - blocks if k[1].startswith(".text.")} | (named - there):
    sys.exit(f"FAIL {archive}: its order is that of another archive: {len(other)} pieces are only in one of them, as "
             f"{'.o '.join(min(other))}")
want = {}                               # name -> its place
at = 0
for l in order.split("\n"):
    if m := re.match(r"  \. = (\w+) \+ (\d+);|  \. = \. \+ (\d+);", l):
        at = int(m[2] or m[3])
    elif (m := re.match(r"  \*(\w+)\.o\((\S+)\)", l)) and at is not None:
        want |= {name: at + off for name, off in within.get((m[1], m[2]), {}).items()}
        at = None
round_ = re.findall(r"^  (frog_order\w*) = \.;", order, re.M)
for k in blocks:
    want |= within[k]
    round_.append(k[1].removeprefix(".text.") + "_begin")
bad = False
for program in programs:
    there = {}                          # two files can have a function of the same name
    for a, name in re.findall(r"^([0-9a-f]+) \w (\S+)$", run("nm", program), re.M):
        there.setdefault(name, set()).add(int(a, 16))
    mine = [n for n in want if n in there]
    # the linker puts 8 bytes in front of a function that is called by a program that is not position independent
    wrong = [n for n in mine if all((a - want[n]) % WAY not in (0, 8 * n.startswith("retro_")) for a in there[n])]
    if any(a % WAY for n in round_ for a in there.get(n, {1})):
        print(f"FAIL {program}: not all of {' '.join(round_)} at a multiple of 8 KiB")
    elif len(mine) * 10 < len(want) * 9:
        print(f"FAIL {program}: only {len(mine)} of {len(want)} names of the order are there")
    elif wrong:
        print(f"FAIL {program}: {len(wrong)} of {len(mine)} names lie elsewhere: {' '.join(wrong[:10])}")
    else:
        print(f"ok   {program}: {len(mine)} names of the core where the order wants them")
        continue
    bad = True
sys.exit(bad)
