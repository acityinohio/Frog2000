#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gsujitdump.py DUMP...: well-formedness of every cacheflushed JIT range dumped by the strict icoh plugin (gsujiticoh.patch, $ICOH_DUMP).
Checks per build range: opcode set (only what the card's interpreter already executes on the console),
no branch/jump in a delay slot, the range does not end in a branch (delay slot outside the flush),
every pc-relative branch target on a word that was flushed and is still in use, the range ends with an
unconditional transfer + delay slot.  A range at the start of the code area is a fresh start: it begins with the Lhigh stub
(addiu t9,t7,X ; jr t9) and ends the use of all older code.  Any other build is appended (patch 0031): it starts exactly where the
one before it ended and stays inside the code area (known from the self-test).  A range of one word is an exit turned into a link:
the old word was ORI s1,r0,PC, the new one is a branch to the budget check (sltiu t9,s5,N) of a block in use, and the word behind it,
now its delay slot, is ADDIU s5 or ADDIU t9."""
import sys, struct
from collections import Counter
OKOP = {(0,0),(0,2),(0,3),(0,8),(0,9),(0,10),(0,11),(0,33),(0,35),(0,36),(0,37),(0,38),(0,39),(0,43),
        (4,-1),(5,-1),(9,-1),(11,-1),(12,-1),(13,-1),(14,-1),(28,2),(31,0),(31,4),(32,-1),(35,-1),(36,-1),(37,-1),(40,-1),(41,-1),(43,-1)}
def key(w):
    op = w >> 26
    return (op, w & 63 if op in (0, 28, 31) else -1)
def isbr(w):
    op, fn, rt = w >> 26, w & 63, (w >> 16) & 31
    return op in (2,3,4,5,6,7,20,21,22,23) or (op == 1 and rt in (0,1,2,3,16,17,18,19)) or (op == 0 and fn in (8,9))
def relbr(w):
    op, rt = w >> 26, (w >> 16) & 31
    return op in (4,5,6,7,20,21,22,23) or (op == 1 and rt in (0,1,2,3,16,17,18,19))
tot = Counter(); bad = 0
for path in sys.argv[1:]:
    d = open(path, 'rb').read(); p = 0; st = Counter(); sizes = []; base = end = top = 0; use = {}      # use: address -> word
    while p < len(d):
        a, n = struct.unpack_from('<II', d, p); p += 8
        w = struct.unpack_from('<%dI' % (n // 4), d, p); p += n
        if a & 0xfff == 0 and not base < a < end:                 # frogbench's own start-up flush of whole mappings
            st['other_ranges'] += 1; continue                     # (inside the code area it is a build that begins on a page)
        if w[0] == 0x03e00008:          # self-test: the whole code area, jr ra ; li v0,I at the start and li v0,I + 2 at the end
            i = w[1] & 0xffff
            ok = n >= 4096 and i in (1, 2) and w[1] == 0x24020000 + i and w[-2] == 0x03e00008 and w[-1] == 0x24020002 + i
            st['selftest'] += 1; bad += not ok; base, end = a, a + n
            if not ok: print(path, 'self-test pattern %08x %08x .. %08x %08x, %d bytes' % (w[0], w[1], w[-2], w[-1], n))
            continue
        if n == 4 and a != base:        # an exit becomes a link
            st['links'] += 1; old, ds, t = use.get(a, 0), use.get(a + 4, 0), a + 4 + 4 * (((w[0] & 0xffff) ^ 0x8000) - 0x8000)
            if not (old >> 16 == 0x3411 and w[0] >> 16 == 0x1000 and ds >> 16 in (0x26b5, 0x25f9) and use.get(t, 0) >> 16 == 0x2eb9 and use.get(t - 4, 0) >> 26 == 5):
                bad += 1; print(path, 'link at %#x: %08x -> %08x, slot %08x, target %08x' % (a, old, w[0], ds, use.get(t, 0)))
            use[a] = w[0]
            continue
        st['builds'] += 1; sizes.append(n); e = []
        if a == base:                   # a fresh start
            use = {}; st['fresh'] += 1
            if a & 0x1fff != 0x800: e.append('range does not start at 8 KiB + 2048: %#x' % a)
            if not ((w[0] >> 16) == 0x25f9 and w[1] == 0x03200008): e.append('word 0/1 not the Lhigh stub')
        elif not (base in use and a == top and a + n <= end):
            e.append('range %#x+%d is not appended at %#x in the code area %#x-%#x' % (a, n, top, base, end))
        top = a + n
        use.update((a + 4 * i, x) for i, x in enumerate(w))
        for i, x in enumerate(w):
            if x and key(x) not in OKOP: e.append('opcode %s at word %d (%08x)' % (key(x), i, x))
            if (x >> 26) == 0 and (x & 63) in (0, 2, 3) and (x >> 21) & 31: e.append('rotr/reserved shift form at word %d (%08x)' % (i, x))
            if (x >> 26) == 0 and (x & 63) in (8, 9) and (x >> 6) & 31: e.append('jr/jalr with hint bits at word %d (%08x)' % (i, x))
            if (x >> 26) == 0 and (x & 63) in (10, 11, 33, 35, 36, 37, 38, 39, 43) and (x >> 6) & 31: e.append('R-type with non-zero sa at word %d (%08x)' % (i, x))
            if isbr(x):
                st['branches'] += 1
                if i + 1 >= len(w): e.append('range ends in a branch at word %d' % i)
                elif isbr(w[i + 1]): e.append('branch in delay slot at word %d' % (i + 1))
            if relbr(x):
                t = i + 1 + ((x & 0xffff) ^ 0x8000) - 0x8000
                if a + 4 * t not in use: e.append('branch at word %d leaves the code in use (target %d of %d)' % (i, t, len(w)))
                elif i and isbr(use.get(a + 4 * t - 4, 0)) and t - 1 != i: st['target_in_dslot'] += 1
        l2 = w[-2]
        if not (l2 == 0x03200008 or (l2 >> 16) == 0x1000): e.append('range does not end with jr t9 / b + delay slot (%08x)' % l2)
        st['words'] += len(w)
        for m in e[:8]: print(path, 'build %d:' % st['builds'], m)
        bad += len(e)
    print(path, dict(st), 'sizes', sizes)
print('BAD' if bad else 'OK', bad)
sys.exit(1 if bad else 0)
