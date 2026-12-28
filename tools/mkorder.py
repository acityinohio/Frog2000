#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mkorder.py SYMS BUDGET RESULTS... > order.ld

Hot-code layout from on-device profiles.  Reads the "prof-raw" sample
buckets of every profiled job in the RESULTS files, attributes them to
functions using SYMS (the .syms file of the binary that was profiled),
weights each function by its share of samples summed over jobs, and emits
an ld --section-ordering-file that places the densest functions (weight per
byte) first in .text until BUDGET bytes are used.  Packing the hot set
contiguously stops it from evicting itself in the 2-way I-cache."""
import bisect, re, sys
syms_path, budget = sys.argv[1], int(sys.argv[2])
addr, size, name = [], [], []
for line in open(syms_path):
    a, s, _t, n = line.split()[:4]
    addr.append(int(a, 16)); size.append(int(s, 16)); name.append(n)
weight, fsize = {}, {}
for path in sys.argv[3:]:
    job, total, counts = None, 0, {}
    def flush():
        for n, c in counts.items():
            weight[n] = weight.get(n, 0) + c / total
    for line in open(path, errors='replace'):
        if line.startswith('## job'):
            if total: flush()
            total, counts = 0, {}
        elif line.startswith('profile hz='):
            total = int(re.search(r'samples=(\d+)', line).group(1))
        elif line.startswith('prof-raw '):
            pc, c = int(line.split()[1], 16), int(line.split()[2])
            i = bisect.bisect_right(addr, pc) - 1
            if i >= 0 and pc < addr[i] + size[i]:
                counts[name[i]] = counts.get(name[i], 0) + c
                fsize[name[i]] = size[i]
    if total: flush()
skip = {'_init', 'main', 'prof_report', 'video_cb', 'input_state_cb', 'check_variables'}
order = sorted((n for n in weight if n not in skip and fsize[n] > 0),
               key=lambda n: weight[n] / fsize[n], reverse=True)
used = 0
print('.text : {')
for n in order:
    if used + fsize[n] > budget: continue
    used += fsize[n]
    if n in ('memset', 'memcpy', 'memmove'):
        print(f'  *libc.a:{n}.os(.text .text.*)  /* {weight[n]:.4f} {fsize[n]} */')
    else:
        print(f'  *(.text.{n})  /* {weight[n]:.4f} {fsize[n]} */')
print('}')
print(f'/* {used} bytes */', file=sys.stderr)
