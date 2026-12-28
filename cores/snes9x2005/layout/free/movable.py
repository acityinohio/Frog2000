#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""movable.py LAY PLAN EXEC changed|all|scratch: LAY/units-a.txt -> units-t.txt, the same with the units marked that the search may move, and
LAY/exec.txt: EXEC and the new or changed sections (they get an exact place; what is in no scene fills the gaps).  With "changed" the
others start (and stay) at their offsets in PLAN/plan.off: in the link behind a changed function everything has moved.  With "scratch"
all start one behind the other by name, as if nothing had been trained."""
import sys
lay, ref, ex, how = sys.argv[1:5]
read = lambda f: [l.split() for l in open(f)]
size = {}; off = dict(read(ref + '/plan.off')); at = {u[5]: off[u[0]] for u in read(ref + '/units.txt') if u[5] != '-' and u[0] in off}
start = dict(read(lay + '/start.off'))
for u in read(ref + '/units.txt'): size.setdefault(u[5], set()).add(int(u[2], 16))
pos = 0
ran = [l.strip() for l in open(ex)]; was = set(ran); n = b = 0
with open(lay + '/units-t.txt', 'w') as o:
    A = read(lay + '/units-a.txt')
    if how == 'scratch':
        for u in sorted((u for u in A if u[4] == '1'), key=lambda u: u[5]):
            al = max(int(u[3]), 16); pos = (pos + al - 1) // al * al + int(u[1], 16) % al; start[u[0]] = '%x' % (pos % 8192); pos += int(u[2], 16)
    for u in A:
        new = u[4] == '1' and u[5] != '-' and int(u[2], 16) not in size.get(u[5], ())
        if new and u[5] not in was: ran.append(u[5]); was.add(u[5])
        if new: n += 1; b += int(u[2], 16); print('changed: %s, %d bytes' % (u[5], int(u[2], 16)))
        if how == 'changed' and not new:
            if u[4] == '1' and u[5] in at: start[u[0]] = at[u[5]]
            u[4] = '0'
        o.write(' '.join(u) + '\n')
open(lay + '/start.off', 'w').write(''.join('%s %s\n' % x for x in start.items()))
open(lay + '/exec.txt', 'w').write('\n'.join(ran) + '\n')
print('movable.py: %d changed functions, %d bytes; %s may move' % (n, b, 'only these' if how == 'changed' else 'every function'))
if how == 'changed' and not n: sys.exit('movable.py: nothing changed its size, so there is nothing to train (MOVE=all to train all the same)')
