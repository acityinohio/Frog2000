#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mkstart.py [PLANFILE] > OFFS: start offsets for lopt2 on lay/units.txt: every core unit at its device offset (relative to
gen_asm_run, which the pins hold at 0x860), fixed units from lay/fixed.off, then PLANFILE's moved units ("name off moved size")."""
import os, re, sys
W = os.environ['RT'] + '/lay/'
U = [l.split() for l in open(W + 'units.txt')]
g = [int(u[1], 16) for u in U if u[5] == '*(.text.gen_asm_run)'][0]
off = {int(u[0]): (int(u[1], 16) - g + 0x860) & 8191 if u[4] == '1' else int(u[1], 16) & 8191 for u in U}
for l in open(W + 'fixed.off'):
    i, o = l.split(); off[int(i)] = int(o, 16)
n = miss = 0
if len(sys.argv) > 1:
    by = {}
    for u in U:
        m = re.match(r'\*(?:snes9x2005\*\.a:([\w.-]+))?\(\.text\.(.+)\)$', u[5])
        if m: by[(m.group(1) + ':' if m.group(1) else '') + m.group(2)] = u
    for l in open(sys.argv[1]):
        p = l.split()
        if len(p) != 4 or p[2] != '1' or p[0].startswith('#'): continue
        u = by.get(p[0])
        if not u or p[0] == 'gen_asm_run': miss += 1; sys.stderr.write('no unit %s\n' % p[0]); continue
        off[int(u[0])] = int(p[1], 16); n += 1
sys.stderr.write('%d plan units placed, %d not found\n' % (n, miss))
for i in sorted(off): print('%d %x' % (i, off[i]))
