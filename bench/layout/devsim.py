#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""devsim.py: device-layout simulation for the qemu-user cache model.

The headless jobs run a qemu twin of each frogbench binary (static non-PIE,
linked at 0x00400000-ish), but the SF2000 runs the device link (static PIE,
image base 8 KiB aligned, so addresses mod 8192 are those of the link).  The
two links place code and data differently, so the twin's cache misses are
not the device's.  This tool writes the remap tables that wprof3.c (the
cache-simulator plugin next to it) applies to every fetch and data access,
so that the simulated L1 (16 KiB 2-way, 16-byte lines; set = address mod
8 KiB) sees the device link's placement on the twin's exact execution.

  devsim.py pcs  TWIN DEVBIN PERPC.gz OUT [JITBASE]
      pc -> device pc table for wprof3 remap=.  PERPC.gz is a wprof3 per-pc
      profile of the twin ("P pc n ..." lines, KEEPP=1): only executed pcs
      are listed.  A pc maps by its function (symbol name; static
      duplicates are paired in address order, by size where that is
      unambiguous) to the same offset in DEVBIN's copy; DEVBIN may be a
      frogbench device binary or a player .debug link.  With JITBASE (hex:
      the twin's PROT_EXEC mmap, e.g. gpSP's translation cache), pcs at or
      above it map to 0x20000000 + offset: on the device the NOMMU
      allocator returns that buffer 0 mod 8 KiB.
  devsim.py data TWIN DEVBIN OUT
      16-byte data line -> device line table for wprof3 dremap=: every
      line of every static data object (.data, .bss, .rodata, .sdata ...)
      of TWIN moves by the object's displacement in DEVBIN.  The heap,
      the stack and mmap'd buffers keep their twin addresses (their device
      placement is decided at run time).

Both modes print the mapped share of executed instructions (pcs) or of
static data bytes (data) on stderr; a share under 98 % means the two links
do not come from the same objects.

Gate use (round 4, perf pass 1): every layout change (I-cache order, pins,
data pads) is measured as twin -> device remap, not as raw twin counts; the
twin is run from a directory path of the same length as the card's (the
stack position follows argv, and the D-miss count follows the stack).

Environment: TC, the toolchain prefix (default: the frog toolchain's
mipsel-unknown-linux-uclibc-).
"""
import bisect
import collections
import gzip
import os
import subprocess
import sys

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
TC = os.environ.get('TC', FROG2000 + '/build/in/toolchain/'
                    'mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-')
BASE = 0x10000000          # device link addresses are moved up so they cannot collide with twin ones
JIT_DEV = 0x20000000
CODE = set('TtWw')
DATA = set('DdBbRrVvGgSs')


def syms(b, kinds):
    out = subprocess.run([TC + 'nm', '-n', '-S', '--defined-only', b],
                         capture_output=True, text=True, check=True).stdout
    S = []
    for l in out.splitlines():
        p = l.split()
        if len(p) == 4 and p[2] in kinds:
            S.append((int(p[0], 16), int(p[1], 16), p[3]))
    return S


def pair(tw, dv):
    """twin (addr, size, name) -> device addr, pairing duplicates by size then by order."""
    di = collections.defaultdict(list)
    ti = collections.defaultdict(list)
    for a, s, n in dv:
        di[n].append((a, s))
    for a, s, n in tw:
        ti[n].append((a, s))
    m = {}
    for n, tl in ti.items():
        dl = di.get(n, [])
        for k, (a, s) in enumerate(tl):
            cand = [d for d in dl if d[1] == s]
            tc = [d for d in tl if d[1] == s]
            if cand and len(cand) == len(tc):
                m[(a, n)] = cand[tc.index((a, s))][0]
            elif len(dl) == len(tl):
                m[(a, n)] = dl[k][0]
    return m


def pcs(twin, dev, perpc, out, jit=None):
    tw = syms(twin, CODE)
    m = pair(tw, syms(dev, CODE))
    A = [x[0] for x in tw]
    ok = bad = 0
    okw = badw = 0.0
    miss = collections.Counter()
    with gzip.open(perpc, 'rt') as f, open(out, 'w') as o:
        for l in f:
            x = l.split()
            if not x or x[0] != 'P':
                continue
            pc, n = int(x[1], 16), float(x[2])
            i = bisect.bisect_right(A, pc) - 1
            new = None
            if i >= 0 and pc < A[i] + max(tw[i][1], 4):
                a, s, name = tw[i]
                d = m.get((a, name))
                if d is None:
                    miss[name] += n
                else:
                    new = d + (pc - a) + BASE
            elif jit is not None and pc >= jit:
                new = JIT_DEV + (pc - jit)
            else:
                miss['<gap>' if i >= 0 else '<low>'] += n
            if new is None:
                bad += 1
                badw += n
            else:
                ok += 1
                okw += n
                o.write('%x %x\n' % (pc, new))
    print('pcs: mapped %d (%.2f%% of executed insns), unmapped %d' %
          (ok, 100 * okw / max(okw + badw, 1), bad), file=sys.stderr)
    if miss:
        print('top unmapped:', miss.most_common(6), file=sys.stderr)


def data(twin, dev, out):
    tw = syms(twin, DATA)
    m = pair(tw, syms(dev, DATA))
    ok = bad = 0
    seen = set()
    with open(out, 'w') as o:
        for a, s, name in tw:
            d = m.get((a, name))
            if d is None or s == 0:
                bad += s
                continue
            ok += s
            delta = d + BASE - a
            for ln in range(a >> 4, (a + s + 15) >> 4):
                if ln in seen:
                    continue
                seen.add(ln)
                o.write('%x %x\n' % (ln, ((ln << 4) + delta) >> 4))
    print('data: mapped %d bytes (%.2f%% of static data), unmapped %d bytes' %
          (ok, 100 * ok / max(ok + bad, 1), bad), file=sys.stderr)


def main(a):
    if len(a) >= 5 and a[0] == 'pcs':
        pcs(a[1], a[2], a[3], a[4], int(a[5], 16) if len(a) > 5 and a[5] else None)
    elif len(a) == 4 and a[0] == 'data':
        data(a[1], a[2], a[3])
    else:
        sys.exit('usage: devsim.py pcs TWIN DEVBIN PERPC.gz OUT [JITBASE] | devsim.py data TWIN DEVBIN OUT')


if __name__ == '__main__':
    main(sys.argv[1:])
