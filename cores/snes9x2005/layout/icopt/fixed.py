#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""fixed.py UNITS UNITS0 QBIN OFFIN [DEVBIN] > UNITS2

Start offsets for lopt (OFFIN, "idx offhex") of the units that do not move,
as the device sees them, and (env JIT=1) extra fixed units for a JIT code
buffer that lives outside the binary (gpSP's translation caches).

- Non-movable .text units (frogbench, libfrog, libc, libstdc++): lopt
  otherwise uses their address in the qemu -no-pie link mod 8 KiB, which is
  not where the device link (pinned, layout/pinlayout.py) puts them.  With
  DEVBIN (the device frogbench of the same sources and pins), each unit
  whose first byte is a function symbol in QBIN gets that symbol's address in
  DEVBIN mod 8192 (the device image base is 8 KiB aligned: NOMMU
  alloc_pages_exact of a power-of-two block).  Units without such a symbol,
  or whose symbol is not unique in DEVBIN, keep the qemu offset.
- JIT=1 JITLO=HEX JITHI=HEX: the traced pcs in [JITLO, JITHI) are code that
  the core generates at run time into an mmap'd buffer.  NOMMU mmap returns
  a power-of-two block (alloc_pages_exact), so on the device the buffer
  starts at 0 mod 8192; JITLO is the qemu buffer start.  The range becomes
  fixed units of 256 KiB (lopt's per-unit index is 16 bits of words), at
  offset (JITLO + k*256 KiB - JITLO) mod 8192 = 0 on the device.
UNITS2 is UNITS plus those JIT units (address order kept: the buffer lies
above the binary)."""
import os
import subprocess
import sys

X = os.environ.get('X', '')
units = [l.split() for l in open(sys.argv[1]) if l.strip()]
u0 = [l.split(None, 3) for l in open(sys.argv[2]) if l.strip()]
qbin, offin = sys.argv[3], sys.argv[4]
dev = sys.argv[5] if len(sys.argv) > 5 and sys.argv[5] != '-' else None


def nm(b):
    out = subprocess.run([X + 'nm', '-n', '--defined-only', b], capture_output=True, text=True).stdout
    return [(int(p[0], 16), p[2]) for p in (l.split() for l in out.splitlines()) if len(p) == 3 and p[1] in 'tTwW']


fixed = {}
if dev:
    q = {}
    for a, n in nm(qbin):
        q.setdefault(a, n)
    cnt = {}
    dv = {}
    for a, n in nm(dev):
        cnt[n] = cnt.get(n, 0) + 1
        dv[n] = a
    hit = miss = 0
    for p in units:
        i, a, mov, pat = int(p[0]), int(p[1], 16), int(p[4]), p[5]
        if mov and not pat.startswith('*libc'):
            continue
        n = q.get(a)
        if n and cnt.get(n) == 1:
            fixed[i] = dv[n] & 8191
            hit += 1
        else:
            miss += 1
    sys.stderr.write('fixed.py: %d fixed units at device offsets, %d keep the qemu offset\n' % (hit, miss))
out = [' '.join(p) for p in units]
if os.environ.get('JIT') == '1':
    lo, hi = int(os.environ['JITLO'], 16), int(os.environ['JITHI'], 16)
    last = int(units[-1][1], 16) + int(units[-1][2], 16)
    if lo < last:
        raise SystemExit('fixed.py: JIT buffer %x below the last unit end %x' % (lo, last))
    n = len(units)
    a = lo
    while a < hi:
        out.append('%d %x %x 4 0 -' % (n, a, 0x40000))
        fixed[n] = (a - lo) & 8191
        n += 1
        a += 0x40000
    sys.stderr.write('fixed.py: JIT %x-%x as %d fixed units\n' % (lo, hi, n - len(units)))
with open(offin, 'w') as f:
    for i in sorted(fixed):
        f.write('%d %x\n' % (i, fixed[i]))
print('\n'.join(out))
