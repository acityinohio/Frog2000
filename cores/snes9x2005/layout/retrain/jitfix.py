#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""jitfix.py UNITS FIXEDOFF DEVBIN: the .text.zz_gsujit* units do not move; their device offset is the end of frog_sa1post in the pinned DEVBIN"""
import os, subprocess, sys
X = os.environ['RTX']
U = [l.split() for l in open(sys.argv[1])]; J = [u for u in U if len(u) > 5 and '.text.zz_gsujit' in u[5]]
if J:
    S = sorted({int(p[0], 16): 0 for p in (l.split() for l in subprocess.run([X + 'nm', '--defined-only', sys.argv[3]], capture_output=True, text=True).stdout.split('\n')) if len(p) == 3 and p[1] in 'tTwW'})
    p = [int(l.split()[0], 16) for l in subprocess.run([X + 'nm', sys.argv[3]], capture_output=True, text=True).stdout.split('\n') if l.endswith(' frog_sa1post')][0]
    end = min(a for a in S if a > p); b = min(int(u[1], 16) for u in J)
    with open(sys.argv[2], 'a') as f:
        for u in J: u[4] = '0'; f.write('%s %x\n' % (u[0], (end + int(u[1], 16) - b) & 8191))
    open(sys.argv[1], 'w').write('\n'.join(' '.join(u) for u in U) + '\n')
print('jitfix: %d translator units fixed%s' % (len(J), ' from %#x' % (end & 8191) if J else ''))
