#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""order.py PLACES READELF OBJECT...: a section-ordering file for ld (on stdout) that puts the pieces of the core's functions
where PLACES wants them, modulo 8 KiB, one way of the instruction cache.

PLACES has lines "OBJECT:SECTION PLACE", PLACE in units of 16 bytes.  What is not there is seldom needed, or it is new or
has another name now: it fills the gaps.  That can cost time, but nothing is wrong.  The pieces of one object stay
together, because a branch reaches 128 KiB; what would lie further away fills a gap too.

The small variables of the core get a place too, SMALL behind a multiple of 8 KiB and all together: the data cache has the
same size, and the core puts its tables, its map and the state of the console at round addresses.  Where the linker puts
these variables by chance they get in each other's way, and each change of the program moves them.

A piece must end with a jump that is always taken: nobody knows what comes after it.  One that does not is an error.
"""
import re
import subprocess
import sys

FAR = 120 * 64                          # 120 KiB in units of 16 bytes
SMALL, MOST = 6144, 300                 # place in one way of the data cache; bytes of the largest variable that counts as small
JUMPS = {"b", "j", "jr", "bal", "jal", "jalr"}     # the last ones: calls that do not come back


def runs_on(o):
    """the pieces of an object that do not end with a jump and one more instruction"""
    text = subprocess.run([sys.argv[2].removesuffix("readelf") + "objdump", "-d", o], capture_output=True, text=True, check=True).stdout
    for part in text.split("Disassembly of section ")[1:]:
        code = re.findall(r"^ +\w+:\t\w+ *\t(\S+)(?:\t(\S+))?", part, re.M)
        while code and (code[-1][0] == "nop" or code[-1][1].startswith("zero,")):       # it fills a line, or see cut.py
            code.pop()
        if code and not JUMPS & {c[0] for c in code[-2:]}:
            yield part.split(":")[0]


want = {}
for l in open(sys.argv[1]):
    if l.strip() and l[0] != "#":
        name, at = l.split()
        want[name] = int(at) % 512
print(".text : {\n  . = ALIGN(8192);\n  frog_order = .;")
end = placed = total = crowded = 0      # in units of 16 bytes; crowded: at whose place too many others lie already
own = {o: [] for o in ("machine", "cart", "ppu_ports", "round", "painter", "sound")}      # the chips come behind these
for o in sys.argv[3:]:
    obj = o.split("/")[-1].removesuffix(".o")
    out = subprocess.run([sys.argv[2], "-SW", o], capture_output=True, text=True, check=True).stdout
    size = {m[1]: (int(m[2], 16) + 15) // 16 for m in re.finditer(r"\] (\.text\S*)\s+PROGBITS\s+\w+ \w+ (\w+)", out) if int(m[2], 16)}
    own[obj] = [(obj not in own, int(z, 16) > MOST, f"  *{obj}.o({n})") for n, z in re.findall(r"\] (\.s?bss\.\S+)\s+NOBITS\s+\w+ \w+ (\w+)", out) if 0 < int(z, 16) < 20000]
    if ".text.cpu_mips" in size:        # it is one block, and cpu_mips.py puts its pieces in order
        continue
    if bad := list(runs_on(o)):
        sys.exit(f"order.py: runs on into what comes next: {obj} {' '.join(bad)}")
    used, at = set(), {}

    def put(names, places):
        for n in sorted(names, key=lambda n: (-size[n], n)):
            p = next((p for p in places(n) if used.isdisjoint(range(p, p + size[n]))), None)
            if p is not None:
                used.update(range(p, p + size[n]))
                at[n] = p

    hot = {n for n in size if f"{obj}:{n}" in want}
    if not end:             # the linker puts some bytes of its own around the first one: 16 without PIE, 40 in the player
        n = min(size.keys() - hot, key=lambda n: (size[n], n))
        at[n] = 0
        used.update(range(size[n] + 8))
    put(hot, lambda n: range(end + (want[f"{obj}:{n}"] - end) % 512, end + FAR - size[n], 512))
    crowded += len(hot - at.keys())
    put(size.keys() - at.keys(), lambda n: range(end, 1 << 30))
    for n in sorted(at, key=at.get):
        print(f"  . = frog_order + {at[n] * 16};\n  *{obj}.o({n})")      # also if the linker left out the one before
        end = at[n] + size[n]
    placed, total = placed + sum(f"{obj}:{n}" in want and (at[n] - want[f"{obj}:{n}"]) % 512 == 0 for n in at), total + sum(size.values())
own = [v for vs in own.values() for v in vs]
print("}")
for kind in ("sbss", "bss"):            # the ones that near.py put beside the table of addresses, and the others
    print(f".{kind} : {{\n  . = ALIGN(8192);\n  . = . + {SMALL};", *(v[2] for v in sorted(own, key=lambda v: v[:2]) if f"(.{kind}." in v[2]), "}", sep="\n")
print(f"order of the functions: {placed} pieces have a place, {crowded} found no room at theirs, "
      f"{len(want) - placed - crowded} are not there or belong to the 65816; "
      f"{total * 16} bytes, {(end - total) * 16} between them", file=sys.stderr)
