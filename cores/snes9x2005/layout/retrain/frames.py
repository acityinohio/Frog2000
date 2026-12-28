#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""frames.py KEY-TAG [KEY-REFTAG]: per-frame MODEL times of run.sh FRAMES=1 results.  Frames over 16.64 ms and the worst one, the
translator's build frames (a cacheflush in them; +0.3 ms allowed for the kernel's flush and the refill) listed apart."""
import os, sys
R = os.environ.get('RT', '.') + '/prof/res/'
def load(k):
    f, m = {}, set()
    for l in open(R + k + '.fr'):
        p = l.split()
        if p[0] == 'M': m.add(int(p[1]))
        else: n, a, b, c, d = map(int, p[1:]); f[n] = (1.71 * a + 137.2 * b + 181 * c + 63.7 * d) / 918e3
    return f, m
f, m = load(sys.argv[1]); g = load(sys.argv[2])[0] if len(sys.argv) > 2 else None
rest = {k: v for k, v in f.items() if k not in m}
def line(n, r): w = max(r, key=r.get); return '%s: %d frames, mean %.3f, %d over 16.64, worst %.2f (frame %d)' % (n, len(r), sum(r.values()) / len(r), sum(v > 16.64 for v in r.values()), r[w], w)
print(line(sys.argv[1] + (' without build frames' if m else ''), rest))
if g:
    print(line(sys.argv[2], g)); same = {k: v for k, v in g.items() if k not in m}
    if m: print('  the same frames of the reference: %d over 16.64' % sum(v > 16.64 for v in same.values()))
for k in sorted(m): print('  build frame %d: %.2f + 0.3 = %.2f ms (before %.2f, after %.2f%s)' % (k, f[k], f[k] + .3, f.get(k - 1, 0), f.get(k + 1, 0), ', reference %.2f' % g[k] if g else ''))
