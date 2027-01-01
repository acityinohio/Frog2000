#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""cpu.py FOLDER FILE: the lists of github.com/SingleStepTests/sm83 (its folder v1) as the records of test/cpu.c"""
import glob, json, os, struct, sys
from concurrent.futures import ProcessPoolExecutor


def side(s, name):
    op = [int(x, 16) for x in name.split()[0:2]]
    m = s['ram']
    assert len(m) <= 16
    b = struct.pack('<HH14B', s['pc'], s['sp'], *(s[x] for x in 'afbcdehl'), s['ime'], s.get('ei', 0), len(m), op[0],
                    op[1] if op[0] == 0xcb else 0, 0)
    return b + b''.join(struct.pack('<HBB', a, v, 0) for a, v in m) + bytes(4 * (16 - len(m)))


def one(path):
    out = []
    for t in json.load(open(path)):
        bus = b''
        for a, v, pins in t['cycles']:
            kind = 1 if pins[0] == 'r' else 2 if pins[1] == 'w' else 0
            bus += struct.pack('<HBB', a, v or 0, kind)
        n = len(t['cycles'])
        assert n <= 8
        out.append(side(t['initial'], t['name']) + side(t['final'], t['name']) + struct.pack('<I', n) + bus +
                   bytes(4 * (8 - n)))
    return b''.join(out)


if __name__ == '__main__':
    with ProcessPoolExecutor() as p, open(sys.argv[2], 'wb') as f:
        for b in p.map(one, sorted(glob.glob(os.path.join(sys.argv[1], '*.json')))):
            f.write(b)
