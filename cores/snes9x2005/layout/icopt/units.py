#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""units.py LINK.map ARCHIVE > units.txt

The .text input sections of a qemu frogbench link (tools/layout/
mapunits.py on its map) as layout units for lopt.c / realize.py:
"idx addrhex sizehex align movable pattern".  Movable: sections of the
core archive (pattern *(.text.X) for a unique X, else
*CORE*.a:member(section)); everything else (frogbench, libfrog, libc,
libstdc++, linker stubs) stays where the link puts it.  The alignment is the
section's (objdump -h of ARCHIVE).  CORE: environment, default snes9x2005
(the archive's base name, e.g. gpsp_multicore, gambatte, picodrive)."""
import collections, re, subprocess, sys
X = __import__('os').environ.get('X', '')
CORE = __import__('os').environ.get('CORE', 'snes9x2005')
al = {}
alm = {}   # (member, section) -> alignment (round 4: a member's own .text alignment)
mem = None
for l in subprocess.run([X + 'objdump', '-h', sys.argv[2]], capture_output=True, text=True).stdout.split('\n'):
    p = l.split()
    if len(p) >= 2 and p[0].endswith(':') and 'format' in p:
        mem = p[0][:-1]
    if len(p) >= 7 and p[1].startswith('.text') and p[-1].startswith('2**'):
        al.setdefault(p[1], []).append(int(p[-1][3:]))
        alm[(mem, p[1])] = 2 ** int(p[-1][3:])
units = []
for l in subprocess.run(['python3', '-I', sys.argv[3] if len(sys.argv) > 3 else
                         __import__('os').path.join(__import__('os').path.dirname(__file__), '../../../../tools/layout/mapunits.py'),
                         sys.argv[1]], capture_output=True, text=True).stdout.split('\n'):
    if not l.strip(): continue
    a, s, sec, f = l.split(None, 3)
    units.append((int(a, 16), int(s, 16), sec, f.strip()))
cnt = collections.Counter(sec for a, s, sec, f in units if CORE in f)
for i, (a, s, sec, f) in enumerate(units):
    m = re.match(r'.*/([^/()]+\.a)\((.+)\)$', f)
    mov, pat, aln = 0, '-', 4
    if m and m.group(1).startswith(CORE):
        mov = 1
        pat = '*(%s)' % sec if sec.startswith('.text.') and cnt[sec] == 1 else '*%s*.a:%s(%s)' % (CORE, m.group(2), sec)
        aln = 2 ** max(al.get(sec, [2])) if sec != '.text' else max(16, alm.get((m.group(2), sec), 16))
    print('%d %x %x %d %d %s' % (i, a, s, aln, mov, pat))
