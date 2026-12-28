#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""devcheck.py OFFS DEVBIN: every executed movable unit of lay/units.txt at its planned offset (mod 8 KiB) in the device link?"""
import os, subprocess, sys, collections
W = os.environ['RT'] + '/lay/'
X = os.environ['RTX']
nm = lambda b: [(int(p[0], 16), p[2]) for p in (l.split() for l in subprocess.run([X + 'nm', '-n', b], capture_output=True, text=True).stdout.split('\n')) if len(p) == 3 and p[1] in 'tTwW']
q = collections.defaultdict(list); d = collections.defaultdict(list)
for a, n in nm(W + 'bin0'): q[a].append(n)
for a, n in nm(sys.argv[2]): d[n].append(a)
off = {int(l.split()[0]): int(l.split()[1], 16) for l in open(W + sys.argv[1] if '/' not in sys.argv[1] else sys.argv[1])}
ex = {int(l.split()[0]) for l in open(W + 'exec.txt')}; bad = []; ok = un = 0
for u in (l.split() for l in open(W + 'units.txt')):
    i = int(u[0])
    if i not in ex or u[4] != '1' or u[5].startswith('*libc'): continue
    n = q.get(int(u[1], 16), [])
    if not n: un += 1; continue
    # names shared by cpuops.o and sa1cpu.o: accept any of the symbol's addresses
    if any((a - off[i]) % 8192 == 0 for x in n for a in d.get(x, [])): ok += 1
    else: bad.append((n[0], ['%x' % (a % 8192) for a in d.get(n[0], [])], '%x' % off[i]))
print('devcheck: %d executed units at the planned offset, %d not, %d without a symbol' % (ok, len(bad), un), bad[:6])
