#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""cpu.py V1-DIRECTORY OUT-DIRECTORY [CODE...]: the JSON lists of SingleStepTests/65x02 (its folder nes6502/v1) as small
files for cpu.c, one XX.bin for each XX.json.  With codes ("a9 02") only these.

One file: bytes.  For each case: pc (low, high), s, a, x, y, p before, the same seven after, the number of clocks, which
of them are writes (two bytes, low first), and for each clock the address (low, high) and the byte.

The memory before and after is not in the file, because the clocks say it all: what is read gives the memory before, what
is written the memory after.  That it is so for every case is checked here, and a case for which it is not so is an error.

Written from: the README of the lists and the lists themselves, github.com/SingleStepTests/65x02.
No source of an emulator was read for it."""
import json, os, sys
from concurrent.futures import ProcessPoolExecutor
REG = ('s', 'a', 'x', 'y', 'p')


def one(job):
    src, dst = job
    with open(src) as f: cases = json.load(f)
    o = bytearray()
    for case in cases:
        before, after, clocks = case['initial'], case['final'], case['cycles']
        memory = dict(before['ram'])
        writes = 0
        for n, (a, v, kind) in enumerate(clocks):
            if kind == 'write':
                writes |= 1 << n
                memory[a] = v
            elif kind != 'read' or memory.get(a) != v: raise ValueError('%s: clock %d' % (case['name'], n + 1))
        if memory != dict(after['ram']): raise ValueError(case['name'] + ': the memory after it')
        for r in (before, after): o += bytes((r['pc'] & 255, r['pc'] >> 8, *(r[k] for k in REG)))
        o += bytes((len(clocks), writes & 255, writes >> 8))
        for a, v, kind in clocks: o += bytes((a & 255, a >> 8, v))
    with open(dst, 'wb') as f: f.write(o)
    return len(cases)


if __name__ == '__main__':
    if len(sys.argv) < 3: sys.exit(__doc__)
    src, dst = sys.argv[1:3]
    os.makedirs(dst, exist_ok=True)
    names = sys.argv[3:] or sorted(f[:-5] for f in os.listdir(src) if f.endswith('.json'))
    jobs = [(os.path.join(src, n + '.json'), os.path.join(dst, n + '.bin')) for n in names]
    with ProcessPoolExecutor(2) as pool: n = list(pool.map(one, jobs, chunksize=4))
    print('%d files, %d cases' % (len(n), sum(n)))
