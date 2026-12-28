#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/dispcheck.py TREE/source/cpu_gen_asm.c

Static check of the generated asm 65816 core (integration verifier).  The
lockstep gate runs the -DCPU_TRACE build, whose per-handler dispatch tail
is a different instruction sequence from the shipped build's (trace: jump
to the shared fetch path; shipped: inline fetch + SPC_CATCHUP ring record
+ dispatch).  The shipped tails are therefore only covered by the hash
gates.  This checks, for every handler, that
  - the shipped (#else) tail is exactly the canonical template with the
    handler's deferred PC offset N (0..4): bgez s1,_nx / lbu t0,N(s0) /
    [addiu s0,s0,N] / sw s0,20(s7) / #ifdef SPC_CATCHUP ring record #endif /
    sll / addu / lw / jr / addu s1,s1,s4;
  - the trace tail adds the same N in its delay slot;
  - the handler's _nx stub adds the same N.
r4 (asm65816.SHARED_TAIL): the shipped tail is shared per chunk: each
handler ends bgez s1,_nx / lbu t0,N(s0) / b .Lga_tailC / addiu s0,s0,N
(N = 0: b .Lga_tailCb / sw s0,20(s7)), and each .Lga_tailC is exactly
sw s0,20(s7) / .Lga_tailCb: / #ifdef SPC_CATCHUP ring record #endif / sll /
addu / lw / jr / addu s1,s1,s4 (the same instructions as the inline tail).
Exit 0 if all 477 handlers agree (and, with shared tails, every tail is
canonical and every handler branches to a tail that exists).
r4 pass 2 (asm65816.SHARED_MEM): the SPC_CATCHUP ring pointer moved from
$ra to $a3 ($ra is the link register of the shared memory routines);
RING below names it.
"""
import re
import sys

RING = '$a3'
src = open(sys.argv[1]).read().split('\n')
nx = {}
for i, l in enumerate(src):
    m = re.match(r'^"\.L(\w+)_nx:\\n"$', l)
    if m:
        a, b, c = src[i + 1:i + 4]
        assert a == '"\tlw\t$t9, 32($sp)\\n"' and b == '"\tjr\t$t9\\n"', (m.group(1), a, b)
        if c == '"\tnop\\n"':
            nx[m.group(1)] = 0
        else:
            mm = re.match(r'^"\taddiu\t\$s0, \$s0, (\d)\\n"$', c)
            assert mm, (m.group(1), c)
            nx[m.group(1)] = int(mm.group(1))


def tmpl(name, n):
    t = ['"\tbgez\t$s1, .L%s_nx\\n"' % name, '"\tlbu\t$t0, %d($s0)\\n"' % n]
    if n:
        t.append('"\taddiu\t$s0, $s0, %d\\n"' % n)
    t += ['"\tsw\t$s0, 20($s7)\\n"', '#ifdef SPC_CATCHUP', '"\tsw\t$s1, 0(%s)\\n"' % RING,
          '"\taddiu\t%s, %s, 4\\n"' % (RING, RING), '#endif', '"\tsll\t$t0, $t0, 2\\n"', '"\taddu\t$t0, $t0, $s3\\n"',
          '"\tlw\t$t0, 0($t0)\\n"', '"\tjr\t$t0\\n"', '"\taddu\t$s1, $s1, $s4\\n"', '#endif']
    return t


TAILS = {}
for i, l in enumerate(src):
    m = re.match(r'^"\.Lga_tail(\d+):\\n"$', l)
    if m:
        c = m.group(1)
        TAILS[c] = src[i + 1:i + 12] == [
            '"\tsw\t$s0, 20($s7)\\n"', '".Lga_tail%sb:\\n"' % c, '#ifdef SPC_CATCHUP', '"\tsw\t$s1, 0(%s)\\n"' % RING,
            '"\taddiu\t%s, %s, 4\\n"' % (RING, RING), '#endif', '"\tsll\t$t0, $t0, 2\\n"', '"\taddu\t$t0, $t0, $s3\\n"',
            '"\tlw\t$t0, 0($t0)\\n"', '"\tjr\t$t0\\n"', '"\taddu\t$s1, $s1, $s4\\n"']


def tmpl_shared(name, n, lines):
    """The shared-tail template; None unless the branch targets a tail."""
    if len(lines) < 5:
        return None
    m = re.match(r'^"\tb\t\.Lga_tail(\d+)(b?)\\n"$', lines[2])
    if not m or not TAILS.get(m.group(1)) or (m.group(2) == 'b') != (n == 0):
        return None
    t = ['"\tbgez\t$s1, .L%s_nx\\n"' % name, '"\tlbu\t$t0, %d($s0)\\n"' % n, lines[2]]
    t.append('"\taddiu\t$s0, $s0, %d\\n"' % n if n else '"\tsw\t$s0, 20($s7)\\n"')
    return t + ['#endif']


bad = 0
n = 0
for i, l in enumerate(src):
    m = re.match(r'^"\.L(\w+)_disp:\\n"$', l)
    if not m:
        continue
    n += 1
    name = m.group(1)
    tr = src[i + 1:i + 7]
    ok = (tr[0] == '#ifdef CPU_TRACE' and tr[1] == '"\tbgez\t$s1, .L%s_nx\\n"' % name and tr[2] == '"\tnop\\n"'
          and tr[3] == '"\tlw\t$t9, 36($sp)\\n"' and tr[4] == '"\tjr\t$t9\\n"')
    off = 0 if tr[5] == '"\tnop\\n"' else int(re.match(r'^"\taddiu\t\$s0, \$s0, (\d)\\n"$', tr[5]).group(1))
    if TAILS:
        rest = src[i + 7:i + 7 + 6]
        want = tmpl_shared(name, off, rest[1:])
    else:
        rest = src[i + 7:i + 7 + 1 + len(tmpl(name, off))]
        want = tmpl(name, off)
    if not ok or rest[0] != '#else' or rest[1:] != want or nx.get(name) != off:
        print('MISMATCH', name, off, nx.get(name))
        bad += 1
badt = [c for c in TAILS if not TAILS[c]]
print('dispcheck: %d handlers, %d _nx stubs, %d shared tails, %d mismatches' % (n, len(nx), len(TAILS), bad + len(badt)))
sys.exit(1 if bad or badt or n != 477 or len(nx) != 477 else 0)
