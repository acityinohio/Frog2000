# SPDX-License-Identifier: MIT
"""behind.py UNITS EXEC BYTES < realize.py's order > order: moves sections that do not run and stand behind the last one that does,
BYTES of them together, to the end of the list, one line "BEHIND" in front of them (order.sh puts the translator there).  So the text
behind the core keeps its place although the order holds more code than round 9's."""
import sys
U = {l.split()[5]: (l.split()[0], int(l.split()[2], 16), l.split()[3], l.split()[4]) for l in open(sys.argv[1])}
ex = {l.split()[0] for l in open(sys.argv[2])}; want = int(sys.argv[3]); L = sys.stdin.read().split('\n')
h = max(i for i, l in enumerate(L) if l.strip() in U and U[l.strip()][0] in ex)
c = [l.strip() for l in L[h + 1:] if l.strip() in U and U[l.strip()][1] and U[l.strip()][2] == '4']
r = {0: None}
for p in c:
    for v in list(r):
        w = v + U[p][1]
        if w <= want and w not in r: r[w] = (v, p)
    if want in r: break
m = []
while want: want, p = r[want]; m.append(p)      # KeyError: BYTES cannot be made up
print('\n'.join([l for l in L if l.strip() not in m and l != '}' and l] + ['BEHIND'] + ['  ' + p for p in m]))
