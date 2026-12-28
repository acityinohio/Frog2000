#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""restart.py OLDUNITS OLDOFFS NEWUNITS NEWSTART OUTOFFS: carry a plan over to the unit list of a changed core, by unit name (n-th of a name to n-th);
new or fixed units keep NEWSTART (mkstart.py + mksplit.py).  Then lopt2 continues from OUTOFFS."""
import collections, sys
rd = lambda f: [l.split() for l in open(f)]
A, B = rd(sys.argv[1]), rd(sys.argv[3]); o, st = ({l[0]: l[1] for l in rd(f)} for f in (sys.argv[2], sys.argv[4]))
def key(U):
    c = collections.Counter(); r = {}
    for u in U: r[u[0]] = (u[5], c[u[5]]); c[u[5]] += 1
    return r
ka = {k: o[i] for i, k in key(A).items() if k[0] != '-' and i in o}; kb = key(B); n = 0
with open(sys.argv[5], 'w') as f:
    for u in B:
        k = kb[u[0]]; hit = u[4] == '1' and k in ka; n += hit
        f.write('%s %s\n' % (u[0], ka[k] if hit else st[u[0]]))
print('restart: %d of %d movable units carried over' % (n, sum(u[4] == '1' for u in B)))
