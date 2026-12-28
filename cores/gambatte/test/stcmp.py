#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# stcmp.py NAME BASE.st NEW.st BASE2.st: Gambatte savestate field diff.
# BASE2 is a second run of the base build: the fields that differ between
# BASE and BASE2 are wall-clock RTC fields.  Fields that differ only
# between builds must be ones that upstream, and so BASE, saves from an
# uninitialised SaveState (stack contents differ per binary; patch 0008 has
# the list, stgate.sh the check that NEW leaves none).  Anything else FAILs.
import sys
a, n, b2 = [open(f, 'rb').read() for f in sys.argv[2:5]]
if not (len(a) == len(n) == len(b2)):
    print(sys.argv[1], 'FAIL sizes', len(a), len(n), len(b2)); sys.exit(1)
fields = []; i = 5
while i < len(a):
    j = a.index(b'\0', i); lab = a[i:j].decode('latin1')
    sz = int.from_bytes(a[j + 1:j + 4], 'big'); fields.append((lab, j + 4, sz)); i = j + 4 + sz
def field(off):
    for lab, s, z in fields:
        if s <= off < s + z: return lab
    return '?@%d' % off
dn = {field(k) for k in range(len(a)) if a[k] != n[k]}
db = {field(k) for k in range(len(a)) if a[k] != b2[k]}
extra = sorted(dn - db)
bad = [f for f in extra if f not in ('dmgpal', 'rombank', 'rambank', 'rambmod', 'huc3ram', 'schnomk', 'schnlct')]
print(sys.argv[1], 'size', len(a), 'fields', len(fields), 'rtc-noise', sorted(db),
      'extra', extra, 'FAIL' if bad else 'ok')
sys.exit(1 if bad else 0)
