#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mtab.py TAG [REFTAG]: table of tools/meas.sh results (MODEL ms per frame)"""
import os, sys
W = os.environ['RT'] + '/prof/res/'; t = sys.argv[1]; ref = sys.argv[2] if len(sys.argv) > 2 else 'base'
N = [('play-L27', 'play-L27'), ('play-L21', 'play-L21'), ('play-L24', 'play-L24'), ('play-L30', 'play-L30'), ('poweron-L20', 'poweron-L20'), ('poweron-L26', 'poweron-L26'), ('poweron-L23', 'poweron-L23'),
     ('poweron-L29', 'poweron-L29'), ('poweron-L17', 'poweron-L17'), ('poweron-L14', 'poweron-L14'), ('homebrew-L37', 'gothicvania'), ('homebrew-L40', 'kannagi'), ('homebrew-L43', 'moonbase')]
print('%-15s %7s %7s %7s %6s | %6s %6s %6s | I-miss %s -> %s' % ('workload', ref, t, 'delta', '%', 'insns', 'I', 'D', ref, t))
for k, n in N:
    try: a, b = [[float(x) / (480 if k.startswith('home') else 600) for x in open(W + '%s-%s.tot' % (k, x)).read().split()[1:6]] for x in (ref, t)]
    except Exception: continue
    c = lambda x: ((1.71 * x[0]) / 918e3, 137.2 * x[1] / 918e3, (181 * x[3] + 63.7 * x[4]) / 918e3)
    A, B = c(a), c(b); d = [q - p for p, q in zip(A, B)]
    print('%-15s %7.3f %7.3f %+7.3f %+5.1f%% | %+6.3f %+6.3f %+6.3f | %6.0f -> %6.0f' % (n, sum(A), sum(B), sum(d), 100 * sum(d) / sum(A), *d, a[1], b[1]))
