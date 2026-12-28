#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""genprof.py -- per-handler instruction profile of the generated 65816 core.

    genprof.py --bin FROGBENCH --src cpu_gen.c --frames N PLUG0 PLUGN [--top K]

PLUG0 / PLUGN are liballblocks logs (qemu -plugin liballblocks.so,inline=on
-d plugin -D FILE) of two runs of FROGBENCH with the same --warmup and
--frames=0 / --frames=N.  Every translated block is straight-line code, so
each of its instruction addresses is charged the block's execution count;
PLUGN - PLUG0 over N is the per-frame cost.  Addresses inside the functions
of cpu_gen.c are mapped to source lines (addr2line; FROGBENCH must carry
-g line info for cpu_gen.c, e.g. a build with DEFS="... -g", which does not
change the generated code), and lines to the region of cpu_gen.c they
belong to: the opcode handler label (H_xxx), the main-loop labels (top,
fetch, next, loop_break) or the enclosing function (gen_sync, ...).
Prints: REGION INSNS/F SHARE, sorted, and the total (with the instructions
spent in the assembler's long-branch sequences inside S9xMainLoop).
"""
import argparse, bisect, collections, os, re, subprocess, sys

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))))
ap = argparse.ArgumentParser()
ap.add_argument('--bin', required=True)
ap.add_argument('--src', required=True)
ap.add_argument('--frames', type=int, required=True)
ap.add_argument('--top', type=int, default=60)
ap.add_argument('--addr2line', default=FROG2000 + '/build/in/toolchain/'
                'mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-addr2line')
ap.add_argument('--nm', default=FROG2000 + '/build/in/toolchain/'
                'mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-nm')
ap.add_argument('--objdump', default=FROG2000 + '/build/in/toolchain/'
                'mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-objdump')
ap.add_argument('plug0')
ap.add_argument('plugn')
a = ap.parse_args()


def blocks(path):
    out = collections.Counter()
    for line in open(path):
        if not line.startswith('0x'):
            continue
        f = [x.strip() for x in line.split(',')]
        pc, ic, ec = int(f[0], 16), int(f[2]), int(f[3])
        for i in range(ic):
            out[pc + 4 * i] += ec
    return out


b0, bn = blocks(a.plug0), blocks(a.plugn)
cnt = collections.Counter()
for k in set(b0) | set(bn):
    v = bn.get(k, 0) - b0.get(k, 0)
    if v:
        cnt[k] = v

# functions of the binary
syms = []
for line in subprocess.run([a.nm, '-n', '--defined-only', a.bin], capture_output=True,
                           text=True, check=True).stdout.split('\n'):
    p = line.split()
    if len(p) == 3 and p[1] in 'tTwW':
        syms.append((int(p[0], 16), p[2]))
saddr = [s[0] for s in syms]


def func(pc):
    i = bisect.bisect_right(saddr, pc) - 1
    return syms[i][1] if i >= 0 else '?'


GEN_FUNCS = re.compile(r'^(S9xMainLoop|gen_\w+|cpu_gen_step)$')
src = open(a.src).read().split('\n')
srcname = os.path.basename(a.src)
# line -> region label inside cpu_gen.c
label_at = []
cur = 'preamble'
fn = None
for i, line in enumerate(src, 1):
    m = re.match(r'^(H_\w+|top|fetch|next|loop_break):', line)
    if m:
        cur = m.group(1)
    m = re.match(r'^(?:static\s+)?(?:GEN_NOINLINE\s+)?\w[\w\s\*]*\b(\w+)\s*\([^;]*$', line)
    if m and not line.startswith(' '):
        fn = m.group(1)
        cur = fn
    label_at.append(cur)

gen = [pc for pc in cnt if GEN_FUNCS.match(func(pc))]
lines = {}
if gen:
    r = subprocess.run([a.addr2line, '-e', a.bin] + ['%x' % pc for pc in gen],
                       capture_output=True, text=True, check=True).stdout.split('\n')
    for pc, l in zip(gen, r):
        lines[pc] = l
reg = collections.Counter()
other = collections.Counter()
for pc, v in cnt.items():
    f = func(pc)
    if pc in lines:
        m = re.match(r'(.*):(\d+)', lines[pc])
        if m and os.path.basename(m.group(1)) == srcname:
            reg['%s' % label_at[int(m.group(2)) - 1]] += v
        else:
            reg['%s(%s)' % (f, os.path.basename(m.group(1)) if m else '?')] += v
    else:
        other[f] += v
# The assembler's PIC long-branch sequences in S9xMainLoop (a branch whose
# target is beyond +-128 KiB): lw at,16(sp); lw at,G(at); addiu at,at,L;
# jr at; <delay slot>.  Their executed instructions are reported apart.
lb = 0
lbsite = collections.Counter()
ml = [x for x in syms if x[1] == 'S9xMainLoop']
if ml:
    i = saddr.index(ml[0][0])
    end = saddr[i + 1] if i + 1 < len(saddr) else ml[0][0] + (1 << 20)
    dis = subprocess.run([a.objdump, '-d', '--start-address=0x%x' % ml[0][0],
                          '--stop-address=0x%x' % end, a.bin],
                         capture_output=True, text=True, check=True).stdout.split('\n')
    ins = []
    for line in dis:
        m = re.match(r'\s+([0-9a-f]+):\s+[0-9a-f]{8}\s+(\S+)\s*(.*)', line)
        if m:
            ins.append((int(m.group(1), 16), m.group(2), m.group(3)))
    for k in range(len(ins) - 4):
        if (ins[k][1:] == ('lw', 'at,16(sp)') and ins[k + 1][1] == 'lw' and
                ins[k + 1][2].endswith('(at)') and ins[k + 2][1] == 'addiu' and
                ins[k + 3][1:] == ('jr', 'at')):
            n = sum(cnt.get(ins[k + d][0], 0) for d in range(5))
            if n:
                lb += n
                lbsite[ins[k][0]] += n
tot_gen = sum(reg.values())
tot = tot_gen + sum(other.values())
N = a.frames
print('# total %.0f insns/frame; generated core %.0f (%.1f%%); long-branch sequences %.0f' %
      (tot / N, tot_gen / N, 100.0 * tot_gen / tot, lb / N))
for k, v in reg.most_common(a.top):
    print('%-28s %12.1f %6.2f%%' % (k, v / N, 100.0 * v / tot))
if lbsite:
    print('# hottest long-branch sites (source line of the sequence)')
    top = lbsite.most_common(8)
    r = subprocess.run([a.addr2line, '-e', a.bin] + ['%x' % pc for pc, _ in top],
                       capture_output=True, text=True, check=True).stdout.split('\n')
    for (pc, v), l in zip(top, r):
        m = re.match(r'(.*):(\d+)', l)
        where = label_at[int(m.group(2)) - 1] + ':' + m.group(2) if m and m.group(2) != '0' else l
        print('  %-26s %12.1f' % (where, v / N))
print('# other functions')
for k, v in other.most_common(a.top // 2):
    print('%-28s %12.1f %6.2f%%' % (k, v / N, 100.0 * v / tot))
