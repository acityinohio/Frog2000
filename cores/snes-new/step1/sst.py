#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""sst.py V1-DIRECTORY OUT-DIRECTORY: the JSON tests of SingleStepTests/65816 as plain 32-bit words for sst.c"""
import json, os, struct, sys
from concurrent.futures import ProcessPoolExecutor
R = ('pc', 's', 'p', 'a', 'x', 'y', 'dbr', 'd', 'pbr', 'e')
def one(a):
    src, dst = a
    t = json.load(open(src))
    o = [len(t)]
    for k in t:
        o += [k['initial'][r] for r in R] + [k['final'][r] for r in R]
        for w in ('initial', 'final'):
            m = k[w]['ram']
            o.append(len(m))
            for x in m: o += x
        c = k['cycles']
        o.append(len(c))
        for ad, v, f in c:
            if f[0] == '-' and f[1] == '-' and f[2] == '-': o += [0xffffffff, 0]
            else: o += [ad | (0 if f[3] == 'r' else 1 << 24), 0 if v is None else v]
    open(dst, 'wb').write(struct.pack('<%dI' % len(o), *o))
if __name__ == '__main__':
    os.makedirs(sys.argv[2], exist_ok=True)
    j = [(os.path.join(sys.argv[1], f), os.path.join(sys.argv[2], f[:-5] + '.bin')) for f in sorted(os.listdir(sys.argv[1])) if f.endswith('.json')]
    with ProcessPoolExecutor() as p: list(p.map(one, j, chunksize=4))
