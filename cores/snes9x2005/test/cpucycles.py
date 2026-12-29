# SPDX-License-Identifier: MIT
"""cpucycles.py KEY N SYMS FN PLUG0 PLUGN: one row of test/cpucycles.sh.

SYMS: "addr name" lines (nm -n); FN: cpucost.sh's per-symbol "name insns/F
bucket" lines; PLUG0 / PLUGN: libcache logs (limit large enough to list
every missing instruction) of the --frames=0 and --frames=N runs."""
import bisect
import os
import re
import sys

key, n, syms_p, fn_p, p0, pn = sys.argv[1], float(sys.argv[2]), *sys.argv[3:7]

addrs, names = [], []
for line in open(syms_p):
    a, s = line.split()
    addrs.append(int(a, 16))
    names.append(s)


def sym(pc):
    i = bisect.bisect_right(addrs, pc) - 1
    return names[i] if i >= 0 else '?'


def is_cpu(s):
    """cpucost.sh's cpu + hblank buckets."""
    if s.startswith('S9xDoHBlank'):
        return True
    if re.match(r'^(Op|S9xMainLoop|gen_|GA_)', s) or re.search(r'Indirect|Direct|Absolute|Immediate|Stack|Relative', s):
        return True
    return s in ('CPUShutdown', 'S9xGetByte', 'S9xGetWord', 'S9xSetByte', 'S9xSetWord', 'S9xGetMemPointer',
                 'S9xSetPCBase', 'S9xOpcode_IRQ', 'S9xOpcode_NMI', 'ADC16', 'SBC16', 'ADC8', 'SBC8')


def read(p):
    tot = None
    dm, im = {}, {}
    mode = None
    for line in open(p):
        if line.startswith('core #'):
            mode = 'tot'
            continue
        if mode == 'tot' and line.strip():
            f = line.split()
            tot = (int(f[1]), int(f[2]), int(f[4]), int(f[5]))   # dacc dmiss iacc imiss
            mode = None
            continue
        if line.startswith('address, data misses'):
            mode = 'd'
            continue
        if line.startswith('address, fetch misses'):
            mode = 'i'
            continue
        if mode in ('d', 'i') and line.startswith('0x'):
            a, c = line.split(',')[:2]
            pc = int(a.split()[0], 16)
            t = dm if mode == 'd' else im
            t[pc] = t.get(pc, 0) + int(c)
    return tot, dm, im


t0, d0, i0 = read(p0)
t1, d1, i1 = read(pn)


def cpu_misses(a, b):
    s = 0
    for pc in set(a) | set(b):
        if is_cpu(sym(pc)):
            s += b.get(pc, 0) - a.get(pc, 0)
    return s / n


cd = cpu_misses(d0, d1)
ci = cpu_misses(i0, i1)
insn = 0.0
for line in open(fn_p):
    f = line.split()
    if f[2] in ('cpu', 'hblank'):
        insn += float(f[1])
CI, CD, CM = (float(os.environ['COST_' + k]) for k in 'IDM')    # tools/costmodel.sh
tot_i = (t1[2] - t0[2]) / n
tot_dm = (t1[1] - t0[1]) / n
tot_im = (t1[3] - t0[3]) / n
print('%s %.0f %.0f %.0f %.0f %.0f' % (key, insn, cd, ci, CI * insn + CD * cd + CM * ci,
                                       CI * tot_i + CD * tot_dm + CM * tot_im))
