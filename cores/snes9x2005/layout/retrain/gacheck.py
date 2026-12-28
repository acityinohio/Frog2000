#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gacheck.py UNITS-SP OFFS DEVBIN PLACELIST-MINX EXEC: planned vs linked offsets of the GA_ routines and the tables (mod 8 KiB)"""
import os, subprocess, sys
X = os.environ['RTX']
U = [l.split() for l in open(sys.argv[1])]; o = {l.split()[0]: int(l.split()[1], 16) for l in open(sys.argv[2])}
ex = {l.split()[0]: int(l.split()[1]) for l in open(sys.argv[5])}; mn = int(sys.argv[4])
S = {p[2]: int(p[0], 16) for p in (l.split() for l in subprocess.run([X + 'nm', sys.argv[3]], capture_output=True, text=True).stdout.split('\n')) if len(p) == 3}
d = None; ok = bad = 0
for u in U:
    n = {'gen_asm_shared': 'gen_asm_run', 'gen_asm_tabs_cold': 'gen_asm_tabs'}.get(u[5], u[5])
    if not (n.startswith('GA_') or n in ('gen_asm_run', 'gen_asm_tabs')) or (n.startswith('GA_') and ex.get(u[0], 0) < mn): continue
    if d is None: d = (S['gen_asm_run'] - o[[v[0] for v in U if v[5] == 'gen_asm_shared'][0]]) % 8192
    if (S[n] - d - o[u[0]]) % 8192: bad += 1; print('misplaced', n, hex(S[n] % 8192), hex(o[u[0]]))
    else: ok += 1
print('gacheck: %d at the planned offset, %d not (shift %#x)' % (ok, bad, d))
