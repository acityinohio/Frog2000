#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mksplit.py UNITS OFFS OUTUNITS OUTOFFS: what-if for lopt2: gen_asm_run split into its GA_* routines (hot part), each a movable unit,
everything else (shared paths before the first routine, tables, cold code, pad) fixed.  Offsets start where OFFS has the whole unit."""
import os, subprocess, sys
W = os.environ['RT'] + '/lay/'
X = os.environ['RTX']
U = [l.split() for l in open(sys.argv[1])]; off = {int(l.split()[0]): int(l.split()[1], 16) for l in open(sys.argv[2])}
gi = [i for i, u in enumerate(U) if u[5] == '*(.text.gen_asm_run)'][0]; a0 = int(U[gi][1], 16); s0 = int(U[gi][2], 16)
sym = sorted({int(l.split()[0], 16): l.split()[2] for l in subprocess.run([X + 'nm', W + 'bin0'], capture_output=True, text=True).stdout.split('\n')
              if len(l.split()) == 3 and (l.split()[2].startswith('GA_') or l.split()[2] == 'gen_asm_tabs')}.items())
new = [(a0, sym[0][0], 'gen_asm_shared', 0)]
for (a, n), (b, _) in zip(sym, sym[1:]): new.append((a, b, n, 1))
x = new[-1]; new[-1] = (x[0], x[1] - 4, x[2], x[3])     # its last word is the padding of the tables' .align 4 (GA_Op81M0 in bin0)
new.append((sym[-1][0], a0 + s0, 'gen_asm_tabs_cold', 0))
out = [(int(u[1], 16), int(u[2], 16), u[3], u[4], u[5], off[i]) for i, u in enumerate(U) if i != gi]
out += [(a, b - a, '4', str(m), n, (off[gi] + a - a0) & 8191) for a, b, n, m in new]
out.sort()
with open(sys.argv[3], 'w') as f, open(sys.argv[4], 'w') as g:
    for i, (a, s, al, m, n, o) in enumerate(out): f.write('%d %x %x %s %s %s\n' % (i, a, s, al, m, n)); g.write('%d %x\n' % (i, o))
print(len(new), 'pieces; hot part', sum(b - a for a, b, n, m in new if m), 'bytes; shared', new[0][1] - new[0][0])
