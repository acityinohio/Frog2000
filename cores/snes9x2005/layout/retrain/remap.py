#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""remap.py TWIN DEVBIN OUTPREFIX: full pc and data-line remap tables (devsim.py's pairing) for the wprof3 cache plugin:
the qemu twin's execution is simulated at the device link's placement (addresses mod 8 KiB)."""
import os, sys
sys.path.insert(0, os.environ['FROG2000'] + '/bench/layout'); sys.dont_write_bytecode = True
import devsim as d
tw, dv, o = sys.argv[1:4]
T = d.syms(tw, d.CODE); m = d.pair(T, d.syms(dv, d.CODE)); ok = bad = 0; seen = set()
with open(o + '.pc', 'w') as f:
    for a, s, n in T:
        x = m.get((a, n))
        if x is None: bad += s; continue
        ok += s
        for i in range(0, s, 4):
            if a + i not in seen: seen.add(a + i); f.write('%x %x\n' % (a + i, x + i + d.BASE))
print('text bytes mapped %d unmapped %d' % (ok, bad))
d.data(tw, dv, o + '.data')
