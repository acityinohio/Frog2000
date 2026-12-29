#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""dorder.py: the .bss sections of a core at chosen offsets (address modulo 8192, one way of the D-cache)

  dorder.py units ARCHIVE RUN RUN.map PLAYER OUT TRACE...
      writes for dopt.c OUT.lines and OUT.units: each .bss section of the core
      that the traces of RUN (dtrace.c) touch is a unit; it starts where PLAYER
      has it now.  The other data of the program is a unit that does not move.
      OUT.names: what they are, and their part of the accesses.
  dorder.py order ARCHIVE RUN.map OUT
      reads OUT.names and OUT.off (dopt.c) and prints the ".bss" part of an ld
      section-ordering file.  Like padorder.py it puts a statement before each
      section that moves, so the offsets hold in every link.  Sections that no
      trace touched fill the gaps.

Only .bss: it has nearly all of the accesses that can be moved, costs no bytes
in the file, and comes last, so that nothing else moves with it.  Sections
with less than SMALL of the accesses stay in ld's order.
ARCHIVE: the core.  X: the prefix of the binutils."""
import array
import bisect
import collections
import os
import re
import subprocess
import sys

X = os.environ.get('X', '')
WAY, LINE = 8192, 16
SMALL = 0.0002
DATA = ('.rodata', '.data.rel.ro', '.data', '.sdata', '.sbss', '.bss')


def sections(path):
    """(address, size, output section, input section, archive:member) of the data in a link map"""
    out, got = None, []
    text = re.sub(r'^( \S+)\n +(0x)', r'\1 \2', open(path).read(), flags=re.M)
    for l in text.split('\n'):
        if m := re.match(r'(\.\S+)', l):
            out = m[1]
        elif (m := re.match(r' (\.\S+|COMMON)\s+0x(\w+)\s+0x(\w+)\s+(\S.*)$', l)) and out in DATA and int(m[3], 16):
            f = m[4].split('/')[-1]
            got.append((int(m[2], 16), int(m[3], 16), out, m[1], re.sub(r'\((.*)\)$', r':\1', f)))
    return sorted(got)


def symbols(path):
    out = subprocess.run([X + 'nm', '-S', '--defined-only', path], capture_output=True, text=True, check=True).stdout
    return [(int(p[0], 16), p[1], p[3]) for p in (l.split() for l in out.split('\n')) if len(p) == 4]


def alignments(archive):
    out = subprocess.run([X + 'objdump', '-h', archive], capture_output=True, text=True, check=True).stdout
    got, member = {}, None
    for l in out.split('\n'):
        p = l.split()
        if 'format' in p:
            member = p[0][:-1]
        elif len(p) == 7 and p[6].startswith('2**'):
            got[p[1], os.path.basename(archive) + ':' + member] = 1 << int(p[6][3:])
    return got


def units(archive, run, mapfile, player, out, traces):
    core, align = os.path.basename(archive), alignments(archive)
    secs = sections(mapfile)
    starts = [s[0] for s in secs]
    there = collections.defaultdict(list)
    for a, size, name in symbols(player):
        there[name, size].append(a)
    dist = {}                                   # input section -> its distance in the player
    here = collections.Counter((name, size) for a, size, name in symbols(run))
    for a, size, name in symbols(run):
        i = bisect.bisect_right(starts, a) - 1
        if i >= 0 and a < secs[i][0] + secs[i][1] and here[name, size] == 1 and len(there[name, size]) == 1:
            dist[i] = there[name, size][0] - a
    count = collections.Counter()
    for t in traces:
        ev = array.array('I')
        with open(t, 'rb') as f:
            ev.frombytes(f.read())
        count.update(ev)
    del count[0xffffffff]
    lines = collections.Counter()
    for e, n in count.items():
        lines[e >> 1] += n
    total = sum(lines.values())
    touched = collections.defaultdict(list)     # a line on a border goes to the section with more of it
    for l in lines:
        i = bisect.bisect_right(starts, l * LINE + LINE - 1) - 1
        best = (0, None)
        while i >= 0 and starts[i] > l * LINE - (1 << 23) and best[0] < LINE:
            best = max(best, (min(l * LINE + LINE, secs[i][0] + secs[i][1]) - max(l * LINE, secs[i][0]), i),
                       key=lambda b: b[0])
            if starts[i] <= l * LINE:
                break
            i -= 1
        if best[1] is not None:
            touched[best[1]].append(l)
    order = sorted(touched, key=lambda i: (-sum(lines[l] for l in touched[i]), i))
    with open(out + '.lines', 'w') as fl, open(out + '.units', 'w') as fu, open(out + '.names', 'w') as fn:
        for u, i in enumerate(order):
            a, size, where, sec, f = secs[i]
            part = sum(lines[l] for l in touched[i]) / total
            move = where == '.bss' and sec.startswith('.bss.') and f.startswith(core) and part >= SMALL
            for l in touched[i]:
                print('%x %d %d' % (l, u, l - a // LINE), file=fl)
            print(u, (a + dist.get(i, 0)) // LINE % (WAY // LINE),
                  max(1, align[sec, f] // LINE) if move else 0, file=fu)
            print(u, int(move), '%x %x %.4f' % (a, size, part), sec, f, file=fn)


def order(archive, mapfile, out):
    core = os.path.basename(archive)
    secs = [s for s in sections(mapfile) if s[2] == '.bss']
    many = collections.Counter(s[3] for s in secs)
    off = dict(map(int, l.split()) for l in open(out + '.off'))
    hot, seen = [], set()
    for l in open(out + '.names'):
        u, move, a, size, part, sec, f = l.split()
        seen.add((sec, f))
        if move == '1':                         # the place within a line stays
            hot.append(((off[int(u)] * LINE + int(a, 16) % LINE) % WAY, int(size, 16), sec, f))
    cold = sorted(((s[1], s[3], s[4]) for s in secs if s[3].startswith('.bss.') and s[4].startswith(core) and
                   (s[3], s[4]) not in seen and s[1] < WAY), reverse=True)

    def pattern(sec, f):
        return '  *(%s)' % sec if many[sec] == 1 else '  *%s(%s)' % (f, sec)

    print('.bss : {')
    at, empty = None, 0
    while hot:
        nxt = max(hot, key=lambda h: h[1]) if at is None else min(hot, key=lambda h: ((h[0] - at) % WAY, h))
        hot.remove(nxt)
        gap = 0 if at is None else (nxt[0] - at) % WAY
        for c in cold[:]:
            if (c[0] + 31) // 16 * 16 <= gap:   # with what its alignment can take
                print(pattern(*c[1:]))
                gap -= (c[0] + 31) // 16 * 16
                cold.remove(c)
        empty += gap
        print('  . = . + ((ALIGN(8192) - . + 0x%x) & 8191);' % nxt[0])
        print(pattern(*nxt[2:]))
        at = (nxt[0] + nxt[1]) % WAY
    print('}')
    print('dorder.py: %d bytes of the gaps stay empty' % empty, file=sys.stderr)


if sys.argv[1:2] == ['units'] and len(sys.argv) > 7:
    units(*sys.argv[2:7], sys.argv[7:])
elif sys.argv[1:2] == ['order'] and len(sys.argv) == 5:
    order(*sys.argv[2:5])
else:
    sys.exit(__doc__)
