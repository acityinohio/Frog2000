#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""data.py PLACES READELF OBJECT...: the other half of what order.py writes: where the tables, buffers and variables of
the core lie, modulo 8 KiB, one way of the data cache, which is as large as that for code.

PLACES has lines "OBJECT:SECTION PLACE", PLACE in units of 16 bytes, for each large block.  The small variables,
which near.py put beside the table of addresses, lie together and have one place, "small:.sbss".  What is not in
PLACES comes behind, where the linker likes it.  Where the stack lies depends on the length of the game's name, so
it has no part in this.
"""
import re
import subprocess
import sys

WAY = 512
want = dict(l.split() for l in open(sys.argv[1]) if l.strip() and l[0] != "#")
blocks, small = {".data": [], ".bss": []}, []
for o in sys.argv[3:]:
    obj = o.split("/")[-1].removesuffix(".o")
    out = subprocess.run([sys.argv[2], "-SW", o], capture_output=True, text=True, check=True).stdout
    for m in re.finditer(r"\] ((\.s?bss|\.data)\S*)\s+(?:NOBITS|PROGBITS)\s+\w+ \w+ (\w+) .* (\d+)$", out, re.M):
        name, kind, size, align = m[1], m[2], int(m[3], 16), int(m[4])
        if kind == ".sbss":
            small += [f"  *{obj}.o({name})"] if size else []
        # the compiler puts a number behind the names of what is static in a function
        elif (key := re.sub(r"\.\d+$", "", f"{obj}:{name}")) in want:
            place = int(want[key]) % WAY
            place -= place % max(1, align // 16)
            blocks[kind].append((-size, place, f"  *{obj}.o({name})"))
if small:
    place = int(want.get("small:.sbss", 0)) % WAY * 16
    print(f".sbss : {{\n  . = ALIGN(8192);\n  . = . + {place};", *small, "}", sep="\n")
for kind, parts in blocks.items():
    free, at = [True] * (1 << 17), []
    for size, place, text in sorted(parts):
        n = (15 - size) // 16
        p = next(p for p in range(place, len(free), WAY) if all(free[p:p + n]))
        free[p:p + n] = [False] * n
        at.append((p, text))
    if at:
        print(f"{kind} : {{\n  . = ALIGN(8192);\n  frog_order_{kind[1:]} = .;")
        for p, text in sorted(at):
            print(f"  . = frog_order_{kind[1:]} + {p * 16};\n{text}")
        print("}")
