#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gotmap.py TWIN DEVBIN OUT: GOT word of the qemu twin -> device address (+BASE) of the GOT word with the same target (symbol + offset);
words without a counterpart (page entries of other addresses) keep their distance from the GOT's start."""
import os, bisect, struct, subprocess, sys
X = os.environ['RTX']; BASE = 0x10000000
def load(b):
    S = []
    for l in subprocess.run([X + 'nm', b], capture_output=True, text=True).stdout.split('\n'):
        p = l.split()
        if len(p) == 3 and p[1] not in 'aA': S.append((int(p[0], 16), p[2]))
    S.sort()
    for l in subprocess.run([X + 'readelf', '-SW', b], capture_output=True, text=True).stdout.split('\n'):
        p = l.replace('[ ', '[').split()
        if len(p) > 6 and p[1] == '.got': a, o, n = (int(x, 16) for x in p[3:6])
    d = open(b, 'rb').read()[o:o + n]
    return S, a, struct.unpack('<%dI' % (n // 4), d)
S, ga, gv = load(sys.argv[1]); D, da, dv = load(sys.argv[2]); by = {}
for v, n in D: by.setdefault(n, []).append(v)
inv = {v: i for i, v in reversed(list(enumerate(dv)))}; A = {}
for v, n in S: A.setdefault(v, []).append(n)
ok = 0; out = open(sys.argv[3], 'w')
for i, v in enumerate(gv):
    j = None
    for n in A.get(v, ()):
        for w in by.get(n, ()):
            if w in inv and i > 1: j = inv[w]
    ok += j is not None
    out.write('%x %x\n' % (ga + 4 * i, da + 4 * (j if j is not None else i) + BASE))
print('gotmap: %d of %d GOT words matched by target' % (ok, len(gv)))
