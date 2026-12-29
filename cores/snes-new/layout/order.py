#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""order.py PLACES READELF OBJECT...: a section-ordering file for ld (on stdout) that puts the functions of the core where
PLACES wants them, modulo 8 KiB, one way of the instruction cache.

PLACES has lines "OBJECT:SECTION PLACE", PLACE in units of 16 bytes.  A function that is not there, because it is new or
has another name now, comes behind all others, where it was without this file: that costs time, but nothing is wrong.
"""
import re
import subprocess
import sys

want = {}
for l in open(sys.argv[1]):
    if l.strip() and l[0] != "#":
        name, at = l.split()
        want[name] = int(at) % 512
size = {}
for o in sys.argv[3:]:
    out = subprocess.run([sys.argv[2], "-SW", o], capture_output=True, text=True, check=True).stdout
    for m in re.finditer(r"\] (\.text\S*)\s+PROGBITS\s+\w+ \w+ (\w+)", out):
        name = o.split("/")[-1].removesuffix(".o") + ":" + m[1]
        if name in want and int(m[2], 16):
            size[name] = (int(m[2], 16) + 15) // 16
print(".text : {\n  . = ALIGN(8192);")
at = gaps = 0
todo = set(size)
while todo:
    name = min(todo, key=lambda n: ((want[n] - at) % 512, -size[n], n))      # the next place; of two the larger one
    gap = (want[name] - at) % 512
    o, section = name.split(":")
    print(f"  . = . + {gap * 16};\n" * (gap > 0) + f"  *{o}.o({section})")
    at, gaps = at + gap + size[name], gaps + gap
    todo.remove(name)
print("}")
print(f"order of the functions: {len(size)} have a place, {len(want) - len(size)} are not there; "
      f"{sum(size.values()) * 16} bytes, {gaps * 16} between them", file=sys.stderr)
