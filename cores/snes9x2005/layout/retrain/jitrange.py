#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""jitrange.py TRACE...: the Super FX translator's code buffer lies above the binary, 8 KiB aligned by the translator itself, at another
address for another ROM size: move it to 0x60000000 in every trace (in place) and print that range "LO HI" (hex), or nothing."""
import array, sys
BASE, SIZE = 0x60000000, 0x40000; any_ = 0
for f in sys.argv[1:]:
    a = array.array('I'); a.frombytes(open(f, 'rb').read()); m = [p for p in set(a[0::2]) if p >= 0x10000000]
    if not m: continue
    lo = min(m) & ~8191; any_ = 1
    if max(m) - lo >= SIZE: sys.exit('jitrange: %s: code from %#x to %#x' % (f, min(m), max(m)))
    if lo != BASE:
        for i in range(0, len(a), 2):
            if a[i] >= 0x10000000: a[i] += BASE - lo
        open(f, 'wb').write(a.tobytes())
if any_: print('%x %x' % (BASE, BASE + SIZE))
