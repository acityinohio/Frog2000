#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""start.py PLAYER.debug [UNITS PLAN]: $RT/lay/units.txt -> units-a.txt (everything may move but gen_asm_run, the pads and the
translator) and start.off: every unit at its offset in that link (units that are not the core's from fixed.off).
A function whose name is there twice (static ones of cpuops.o and sa1cpu.o) has its offset from UNITS PLAN, an older plan
(../round9/units.txt, plan.off); without them from the training link, which is wrong when that has other pads."""
import collections, os, re, subprocess, sys
W = os.environ['RT'] + '/lay/'; X = os.environ['X']
def nm(f):
    r = []
    for l in subprocess.run([X + 'nm', f], capture_output=True, text=True).stdout.splitlines():
        p = l.split()
        if len(p) == 3 and p[1] in 'tTwW': r.append((int(p[0], 16), p[2]))
    return r
at = {}
for a, n in nm(W + 'bin0'): at.setdefault(a, n)
dev = nm(sys.argv[1]); many = collections.Counter(n for _, n in dev); where = {n: a for a, n in dev}
U = [l.split() for l in open(W + 'units.txt')]
g = [int(u[1], 16) for u in U if u[5] == '*(.text.gen_asm_run)'][0]; base = where['gen_asm_run']
off = {}; old = {}
if len(sys.argv) > 2:
    o = {l.split()[0]: int(l.split()[1], 16) for l in open(sys.argv[3])}
    old = {l.split()[5]: o[l.split()[0]] for l in open(sys.argv[2]) if l.split()[0] in o}
with open(W + 'units-a.txt', 'w') as f:
    for u in U:
        i, a = int(u[0]), int(u[1], 16); n = at.get(a)
        off[i] = (a - g + base) & 8191 if u[4] == '1' else a & 8191
        if u[4] == '1' and n and many[n] == 1: off[i] = where[n] & 8191
        elif u[4] == '1' and u[5] in old: off[i] = old[u[5]]
        if u[5] == '*(.text.gen_asm_run)' or re.search(r'\.text\.zz_(frpad|sobjpad|sa1post|gsujit)', u[5]): u[4] = '0'
        f.write(' '.join(u) + '\n')
for l in open(W + 'fixed.off'):
    i, o = l.split(); off[int(i)] = int(o, 16)
open(W + 'start.off', 'w').write(''.join('%d %x\n' % (i, off[i]) for i in sorted(off)))
