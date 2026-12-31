#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""m68k.py LIST-DIRECTORY OUT-DIRECTORY [NAME...]: the 68000 tests of SingleStepTests as plain 32-bit words for m68k.c

LIST-DIRECTORY is the folder v1 of SingleStepTests/m68000 (NAME.json.bin), the folder 68000/v1 of
SingleStepTests/680x0 (NAME.json.gz) or its folder map (68000.official.json, the operation words that exist); with NAMEs
only these files.  Two processes at most.

Written from: decode.py and README.md of SingleStepTests/m68000, 68000/v1/README.md of SingleStepTests/680x0.

One file: the list (0 m68000, 1 680x0), the number of tests, then for each test
  21 words before and 21 after: d0-d7 a0-a6 usp ssp sr pc prefetch0 prefetch1 (pc as its list has it)
  the number of bytes in memory and address << 8 | byte for each, before and after
  the clocks, the number of bus cycles and three words for each:
    kind | clocks << 8 | function code << 16 | bytes << 24, address, data (a byte in the low 8 bits)
  kind: 0 no bus cycle, 1 write, 2 read, 3 TAS, 4 and 5 read and write that end as an address error
The map: 2, 65536, then one bit for each operation word, 1 if it is an instruction"""
import array, gzip, json, os, struct, sys
from concurrent.futures import ProcessPoolExecutor

REGS = ['d%d' % i for i in range(8)] + ['a%d' % i for i in range(7)] + ['usp', 'ssp', 'sr', 'pc']
KIND = {'w': 1, 'r': 2, 't': 3}


def m68000(raw):
    """SingleStepTests/m68000: blocks of a length, a mark and the values"""
    p = 8
    n = struct.unpack_from('<I', raw, 4)[0]
    out = [0, n]
    for _ in range(n):
        p += 8                                                      # the test's own head
        p += 12 + struct.unpack_from('<I', raw, p + 8)[0]           # its name
        regs, rams = [], []
        for _ in range(2):
            regs += struct.unpack_from('<21I', raw, p + 8)
            words = struct.unpack_from('<I', raw, p + 92)[0]
            p += 96
            ram = [2 * words]
            for a, v in struct.iter_unpack('<IH', raw[p:p + 6 * words]):
                ram += (a << 8 | v >> 8, (a | 1) << 8 | v & 255)
            rams += ram
            p += 6 * words
        clocks, cycles = struct.unpack_from('<II', raw, p + 8)
        p += 16
        out += regs + rams + [clocks, cycles]
        for _ in range(cycles):
            kind, length = struct.unpack_from('<BI', raw, p)
            p += 5
            if kind == 0:
                out += (length << 8, 0, 0)
                continue
            fc, addr, data, uds, lds = struct.unpack_from('<5I', raw, p)
            p += 20
            size = uds + lds
            if size == 1:                                           # the half of the bus that was in use
                addr |= lds
                data = data & 255 if lds else data >> 8 & 255
            out += (kind | length << 8 | fc << 16 | size << 24, addr, data)
    assert p == len(raw)
    return out


def m680x0(raw):
    """SingleStepTests/680x0: JSON"""
    tests = json.loads(gzip.decompress(raw))
    out = [1, len(tests)]
    for t in tests:
        for w in ('initial', 'final'):
            out += [t[w][r] for r in REGS] + t[w]['prefetch']
        for w in ('initial', 'final'):
            out.append(len(t[w]['ram']))
            out += [a << 8 | v for a, v in t[w]['ram']]
        out += (t['length'], len(t['transactions']))
        for c in t['transactions']:
            if c[0] == 'n':
                out += (c[1] << 8, 0, 0)
            else:
                out += (KIND[c[0]] | c[1] << 8 | c[2] << 16 | (2 if c[4] == '.w' else 1) << 24, c[3], c[5])
    return out


def opcodes(raw):
    """SingleStepTests/680x0/map: the name of each operation word, or None"""
    out = [2, 1 << 16] + [0] * (1 << 11)
    for word, name in json.loads(raw).items():
        if name != 'None':
            out[2 + (int(word, 16) >> 5)] |= 1 << (int(word, 16) & 31)
    return out


def one(job):
    src, dst = job
    with open(src, 'rb') as f:
        raw = f.read()
    read = m68000 if src.endswith('.bin') else m680x0 if src.endswith('.gz') else opcodes
    words = array.array('I', read(raw))
    if sys.byteorder != 'little':
        words.byteswap()
    with open(dst, 'wb') as f:
        words.tofile(f)


def main():
    src, dst, names = sys.argv[1], sys.argv[2], sys.argv[3:]
    os.makedirs(dst, exist_ok=True)
    jobs = []
    for f in sorted(os.listdir(src)):
        name = f.split('.json')[0]
        if f.endswith(('.json.bin', '.json.gz', '.official.json')) and (not names or name in names):
            jobs.append((os.path.join(src, f), os.path.join(dst, name + '.bin')))
    if not jobs:
        sys.exit('no lists in ' + src)
    with ProcessPoolExecutor(2) as pool:
        list(pool.map(one, jobs))


if __name__ == '__main__':
    main()
