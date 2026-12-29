#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""padorder.py UNITS OFFS EXEC FIRST > order

An ld section-ordering file (GNU ld 2.43 or later) that puts every executed
section at its offset (address modulo 8192) in every link.  UNITS: units.py's
lines; OFFS: "idx offhex" (lopt.c, lopt2.c); EXEC: the units that run, one
index at the start of each line (uexec.c); FIRST: the pattern of the unit that
comes first, empty for the largest one.

realize.py reaches the offsets only by filling the gaps exactly with sections
that do not run, so a changed size anywhere before a section moves it, and so
does whatever the link puts before the core.  Here a statement before each
executed section moves the location counter to the offset.  Sections that do
not run fill the gaps where they fit; what is left of a gap is empty."""
import bisect
import sys

units = {}
for line in open(sys.argv[1]):
    p = line.split()
    movable = p[4] == '1' and not p[5].startswith('*libc')
    units[int(p[0])] = (int(p[2], 16), int(p[3]), movable, p[5])
off = {int(p[0]): int(p[1], 16) for p in (line.split() for line in open(sys.argv[2]))}
runs = {int(line.split()[0]) for line in open(sys.argv[3]) if line.strip()}
hot = {u for u in runs if u in units and units[u][2]}
idle = sorted((units[u][0], u) for u in units
              if units[u][2] and u not in runs and units[u][1] <= 4 and units[u][0] > 0)
late = [u for u in units if units[u][2] and u not in runs and not (units[u][1] <= 4 and units[u][0] > 0)]
for u in hot:
    if off[u] % units[u][1]:
        sys.exit('padorder.py: %s: offset %x is not a multiple of %d' % (units[u][3], off[u], units[u][1]))

first = [u for u in hot if units[u][3] == sys.argv[4]] if sys.argv[4] else [max(hot, key=lambda u: units[u][0])]
if len(first) != 1:
    sys.exit('padorder.py: %s: not one section that runs' % sys.argv[4])
at = off[first[0]]
lines, filled, empty, length = [], 0, 0, 0
while hot:
    # the smallest gap, and of equal ones the largest section
    u = first.pop() if first else min(hot, key=lambda u: ((off[u] - at) % 8192, -units[u][0], u))
    hot.discard(u)
    gap = left = (off[u] - at) % 8192
    while True:  # the largest section that still fits
        i = bisect.bisect_right(idle, (left, 1 << 30)) - 1
        if i < 0:
            break
        size, x = idle.pop(i)
        lines.append('  ' + units[x][3])
        left -= size
    filled += gap - left
    empty += left
    # only "." and ALIGN(), so that the sum stays relative to the section
    lines.append('  . = . + ((ALIGN(8192) - . + 0x%04x) & 8191);' % off[u])
    lines.append('  ' + units[u][3])
    at = off[u] + units[u][0]
    length += gap + units[u][0]
print('.text : {')
print('\n'.join(lines))
for u in sorted([u for _, u in idle] + late):
    print('  ' + units[u][3])
print('}')
sys.stderr.write('padorder.py: gaps: %d bytes filled, %d empty; %d bytes in all\n' % (filled, empty, length))
