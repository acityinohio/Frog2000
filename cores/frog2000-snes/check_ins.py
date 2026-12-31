#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""python3 check_ins.py FILE...: the places in MIPS objects or programs that the console's processor can do wrong.

Behind "ins" and "ext" with the target T and the field M (bits 11 to 15: for ins the last bit, for ext the length - 1) the very
next instruction can get their result in place of register (M & 30) | (T & 1), if that one was written a moment before
(docs/hardware.md, "Processor").  So this core has no "ins" at all, and no "ext" with an instruction behind it that reads that
register.  Behind a jump the next instruction is the one at the target, or the one that follows; where a file does not say
which one it is, any "ext" counts that could be concerned.
"""
import struct
import sys


def reads(w):
    op, rs, rt, fn = w >> 26, w >> 21 & 31, w >> 16 & 31, w & 63
    if op == 0:
        return {rt} if fn < 4 else set() if fn in (16, 18) else {rs, rt}
    if op in (1, 6, 7, 22, 23) or 8 <= op < 15 or 0x20 <= op < 0x28 and op not in (0x22, 0x26):
        return {rs}
    if op in (2, 3, 15):
        return set()
    if op == 0x1f and fn == 0:
        return {rs}
    return {rs, rt}


def taken(w):
    """the register whose place the result of this ins or ext can take, or 0"""
    x = (w >> 11 & 30) | (w >> 16 & 1)
    return 0 if x == (w >> 16 & 31) else x


def places(data):
    e = struct.unpack_from('<16sHHIIIIIHHHHHH', data, 0)
    parts = [struct.unpack_from('<10I', data, e[6] + 40 * i) for i in range(e[12])]
    fixed = e[1] == 2                                   # a program: all addresses are known
    code = {}
    moved = set()                                       # words whose jump the linker still fills in
    for n, s in enumerate(parts):
        if s[1] == 1 and s[2] & 4:
            for i, w in enumerate(struct.unpack_from('<%dI' % (s[5] // 4), data, s[4])):
                code[(0 if fixed else n), s[3] + 4 * i] = w
        if s[1] in (4, 9) and not fixed:
            size = 12 if s[1] == 4 else 8
            moved |= {(s[7], struct.unpack_from('<I', data, s[4] + i)[0]) for i in range(0, s[5], size)}
    for (n, a), w in sorted(code.items()):
        if w >> 26 != 0x1f or w & 63 not in (0, 4):
            continue
        if w & 63 == 4:
            yield a, w, 'ins'
            continue
        x = taken(w)
        if not x:
            continue
        p = code.get((n, a - 4), 0)
        op = p >> 26
        near = a + 4 * ((p & 0xffff) - ((p & 0x8000) << 1))
        if op in (2, 3):
            to = [(a & 0xf0000000) | (p & 0x3ffffff) << 2] if (n, a - 4) not in moved else [None]
        elif op in (1, 4, 5, 6, 7, 20, 21, 22, 23):
            to = [near, a + 4] if (n, a - 4) not in moved else [None]
        elif op == 0 and p & 63 in (8, 9):
            to = [None]
        else:
            to = [a + 4]
        if any(t is None or (n, t) not in code or x in reads(code[n, t]) for t in to):
            yield a, w, 'ext, and the next one reads $%d' % x


def main(files):
    n = 0
    for f in files:
        with open(f, 'rb') as g:
            for a, w, what in places(g.read()):
                n += 1
                print('%s: %x: %08x: %s' % (f, a, w, what))
    return n != 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
