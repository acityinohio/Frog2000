#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gaplace.py UNITS OFFS OUT EXEC MINX [SEED [TRIES]]: gen/place65816.txt from a lopt2 plan that places the routines of the
two-level 65816 core (gen_asm_run) one by one.

UNITS / OFFS: lopt2's unit list and plan (offsets modulo 8 KiB) in which gen_asm_run is split into gen_asm_shared (the
code before the first routine, fixed), one unit per GA_ routine, and gen_asm_tabs_cold (dispatch tables and cold code).
Writes one line per routine, "NAME GAP": the text order and the zero bytes before each, so that every routine starts at
its planned offset.  gen_asm_tabs keeps its offset too (it is read through the D-cache).  A table entry is a signed
16-bit distance from its row, so every routine and gen_asm_hext (in gen_asm_shared) must lie within 32 KiB of all six
rows: the tables go into the middle.  Routines with fewer than MINX executed instructions in EXEC (uexec's output on
the training traces) have no planned place: they fill the gaps.  Greedy (next routine = nearest offset) with random tries; least gap bytes win."""
import random
import sys

MOD = 8192
U = [l.split() for l in open(sys.argv[1])]
off = {int(l.split()[0]): int(l.split()[1], 16) for l in open(sys.argv[2])}
ex = {int(l.split()[0]): int(l.split()[1]) for l in open(sys.argv[4])}
minx = int(sys.argv[5])
seed = int(sys.argv[6]) if len(sys.argv) > 6 else 1
tries = int(sys.argv[7]) if len(sys.argv) > 7 else 2000
R = {u[5][3:]: (off[int(u[0])] % MOD, int(u[2], 16)) for u in U if u[5].startswith('GA_')}
cnt = {u[5][3:]: ex.get(int(u[0]), 0) for u in U if u[5].startswith('GA_')}
sh = [u for u in U if u[5] == 'gen_asm_shared'][0]
tb = [u for u in U if u[5] == 'gen_asm_tabs_cold'][0]
start = off[int(sh[0])] % MOD
first = start + int(sh[2], 16)          # address of the first routine; gen_asm_run starts at `start`
TOFF, TSIZE, REACH = off[int(tb[0])] % MOD, 6144, 32768
if TOFF % 16 or any(o % 4 or s % 4 for o, s in R.values()):
    sys.exit('gaplace: misaligned plan')
rng = random.Random(seed)
fixed = {n: v for n, v in R.items() if cnt.get(n, 0) >= minx}
fill0 = sorted(((v[1], n) for n, v in R.items() if n not in fixed), reverse=True)


def attempt(eps, before):
    """-> (gap bytes, [(name, gap)], tables, end) or None.  before = where to start looking for the tables' slot."""
    cur, seq, tabs, rem, gaps, fill = first, [], None, dict(fixed), 0, list(fill0)

    def gap(g):         # fill g bytes with unplanned routines, largest first
        for x in list(fill):
            if x[0] <= g:
                seq.append((x[1], 0))
                fill.remove(x)
                g -= x[0]
        return g
    while rem or tabs is None or fill:
        if tabs is None:
            tg = (TOFF - cur) % MOD
            fits = [k for k in rem if (rem[k][0] - cur) % MOD + rem[k][1] <= tg]
            if cur + tg >= before and not fits or not rem or cur + tg + 5120 + MOD - start > REACH and not fits:
                g = gap(tg)
                gaps += g
                tabs = cur + tg
                seq.append(('gen_asm_tabs', g))
                cur = tabs + TSIZE
                if tabs + 5120 - start > REACH:
                    return None
                continue
            pool = fits if cur + tg >= before else rem
        else:
            pool = rem
        if pool:
            n = min(pool, key=lambda k: (rem[k][0] - cur) % MOD + (rng.randrange(eps) if eps else 0))
            tg = (rem[n][0] - cur) % MOD
            g = gap(tg)
            seq.append((n, g))
            cur += tg + rem.pop(n)[1]
        else:           # only unplanned routines are left
            x = fill.pop(0)
            g = 0
            seq.append((x[1], 0))
            cur += x[0]
        gaps += g
        if tabs is not None and cur - tabs > REACH - 1 or best and gaps >= best[0]:
            return None
    return gaps, seq, tabs, cur


best = None
for t in range(tries):
    r = attempt(rng.choice((0, 16, 48, 128, 256)) if t else 0, start + rng.randrange(8192, REACH - 5120))
    if r and (best is None or r[0] < best[0]):
        best = r
if not best:
    sys.exit('gaplace: no order within the reach of the tables')
gaps, seq, tabs, end = best
if sorted(n for n, g in seq) != sorted(list(R) + ['gen_asm_tabs']):
    sys.exit('gaplace: internal error, routines lost')
with open(sys.argv[3], 'w') as f:
    f.write('# Text order of the 65816 core\'s hot routines and dispatch tables, and the zero bytes before each (layout only).\n'
            '# Written by layout/icopt/gaplace.py from a lopt2 plan; read by gen/gen_65816.py --place (gen/mkpatch.sh).\n')
    for n, g in seq:
        f.write('%s %d\n' % (n, g))
print('gaplace: %d planned + %d other routines, %d gap bytes, tables at +%d, hot part ends at +%d' % (
    len(fixed), len(fill0), gaps, tabs - start, end - start))
