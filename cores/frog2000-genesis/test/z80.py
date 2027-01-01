#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""z80.py V1-DIRECTORY OUT-DIRECTORY [NAME...]: the JSON lists of SingleStepTests/z80 (only its folder v1 is read) as
plain 16-bit words, low byte first, for z80.c.  With names ("ed b0") only these files.

One file: number of cases; for each case the registers of REG before and after, the memory before and after
(number of cells, then address and value of each), the number of clocks, the number of accesses, and for each access:
the clock in which the list shows it, its kind, address and value.

The list has one entry for each clock: address, data, pins (read, write, memory, port).  The value of a read stands
one entry after the pins.  A fetch of an operation byte (M1) has the same pins as a read; it is told by the clock
after it, which has the refresh address, I and R, on the bus.  Where I and R happen to be the address of the read
itself, the kind is EITHER.
Written from: the lists of github.com/SingleStepTests/z80.  No source of an emulator was read for it."""
import json, os, sys
from array import array
from concurrent.futures import ProcessPoolExecutor
REG = ('pc', 'sp', 'a', 'f', 'b', 'c', 'd', 'e', 'h', 'l', 'af_', 'bc_', 'de_', 'hl_', 'ix', 'iy', 'wz', 'i', 'r',
       'iff1', 'iff2', 'im', 'ei', 'p', 'q')
M1, READ, WRITE, IN, OUT, EITHER = range(6)


def accesses(case):
    c, out, r = case['cycles'], [], case['initial']['r']
    for t, (address, value, pins) in enumerate(c):
        if pins == 'r-m-':
            if value is not None: raise ValueError('a value in the clock of the read')
            refresh, after = case['initial']['i'] << 8 | r, c[t + 1][0]
            if after not in (address, refresh): raise ValueError('neither a read nor a fetch')
            kind = READ if after != refresh else EITHER if address == refresh else M1
            if kind != READ: r = r & 0x80 | r + 1 & 0x7f
            out += [t, kind, address, c[t + 1][1]]
        elif pins == '-wm-': out += [t, WRITE, address, value]
        elif pins == 'r--i': out += [t, IN, address, c[t + 1][1]]
        elif pins == '-w-i': out += [t, OUT, address, value]
        elif pins != '----': raise ValueError('pins ' + pins)
    ports = [[out[k + 2], out[k + 3], 'r' if out[k + 1] == IN else 'w']
             for k in range(0, len(out), 4) if out[k + 1] in (IN, OUT)]
    if ports != case.get('ports', []): raise ValueError('ports and clocks do not agree')
    return out


def one(job):
    src, dst = job
    with open(src) as f: cases = json.load(f)
    o = array('H', [len(cases)])
    for case in cases:
        for when in ('initial', 'final'): o.extend([case[when][r] for r in REG])
        for when in ('initial', 'final'):
            ram = case[when]['ram']
            o.append(len(ram))
            for cell in ram: o.extend(cell)
        a = accesses(case)
        o.append(len(case['cycles']))
        o.append(len(a) // 4)
        o.extend(a)
    if sys.byteorder == 'big': o.byteswap()
    with open(dst, 'wb') as f: o.tofile(f)
    return len(cases)


if __name__ == '__main__':
    if len(sys.argv) < 3: sys.exit(__doc__)
    src, dst = sys.argv[1:3]
    os.makedirs(dst, exist_ok=True)
    names = sys.argv[3:] or sorted(f[:-5] for f in os.listdir(src) if f.endswith('.json'))
    jobs = [(os.path.join(src, n + '.json'), os.path.join(dst, n.replace(' ', '_') + '.bin')) for n in names]
    with ProcessPoolExecutor(2) as pool: n = list(pool.map(one, jobs, chunksize=4))
    print('%d files, %d cases' % (len(n), sum(n)))
