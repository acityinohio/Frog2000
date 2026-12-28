#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/dispcheck2.py TREE/source/cpu_gen_asm.c [OBJECT_OR_ARCHIVE]

Static check of the two-level generated asm 65816 core (round 5,
asm65816.TWO_LEVEL with TWO_PACKED; test/dispcheck.py is the one-level
form's).  The step harness and the lockstep gate run the -DCPU_TRACE build,
whose handlers leave through the shared fetch path; the shipped build's
tail, its per-unit branch to the tail and the table bytes of the shipped
object are covered by the hash gates only.  This checks, on the source:
  1. one shared tail, exactly: sw s0,20(s7) / .Lga_tail0b: / #ifdef
     SPC_CATCHUP ring record #endif / sll t0,t0,2 / addu a2,t0,s3 /
     lh t0,0(a2) / addu t0,t0,s3 / jr t0 / addu s1,s1,s4; the step path's
     dispatch (.Lga_dispatch) reads the same half-word the same way;
  2. the shared "next" stubs .Lga_nx4...1 are b .Lga_next / addiu s0,s0,K
     and .Lga_nx0 is .Lga_next;
  3. every unit with a dispatch (operation routines and one-level
     handlers) ends, for its pending pc offset N: trace: bgez s1,.Lga_nxN /
     nop / lw t9,36(sp) / jr t9 / addiu s0,s0,N (nop for 0); shipped:
     bgez s1,.Lga_nxN / lbu t0,N(s0) / b .Lga_tail0 / addiu s0,s0,N
     (N = 0: b .Lga_tail0b / sw s0,20(s7)).  Units that can clear P.I
     (Op28 Op40 Op58 OpC2) and only they have, under #ifdef WAIT_SKIP
     (patch 0033), b .Lga_wst / addiu s0,s0,N there; .Lga_wst (in front of
     the shared tail) and .Lga_wst2 look for a pending IRQ;
  4. every addressing routine GA_A<n> ends lh t9,2(a2) / addu t9,t9,s3 /
     jr t9 / delay slot (the pending pc advance addiu s0,s0,K, a nop, or the
     routine's last instruction, which must not name $t9), has no dispatch
     of its own and no instruction in its hot part that writes $a2 (the
     table entry pointer) or $s3; the pc advance itself is the step
     harness's business (mutant two_exit);
  5. the tables: 5 rows of 256 entries "A - row, B - row" or "handler - row,
     0", then 256 x "gen_asm_hext - row, 0"; no preprocessor line inside
     (the trace build and the shipped build see the same table); every
     routine named exists; an entry with a second half-word names an
     addressing routine first and an operation routine second, an entry
     without one names a one-level handler; every unit is in some row.
With OBJECT_OR_ARCHIVE (the shipped build's cpu_gen_asm.o or the core
archive; ${X}nm, ${X}objcopy and ${X}ar from the environment, X = the
toolchain prefix), on the assembled bytes:
  6. every half-word of the six rows equals symbol - row (no truncation:
     all routines within -32768..32767 of every row), 0 where the source
     has 0.
Exit 0 if everything agrees."""
import os
import re
import subprocess
import sys
import tempfile

RING = '$a3'
src = open(sys.argv[1]).read().split('\n')
bad = []


def q(s):
    return '"%s\\n"' % s


def err(*a):
    bad.append(' '.join(str(x) for x in a))


def find(label):
    hits = [i for i, l in enumerate(src) if l == q(label + ':')]
    if len(hits) != 1:
        err('label', label, 'found', len(hits), 'times')
        return None
    return hits[0]


# 1. the shared tail and the step path's dispatch
TAIL = [q('\tsw\t$s0, 20($s7)'), q('.Lga_tail0b:'), '#ifdef SPC_CATCHUP', q('\tsw\t$s1, 0(%s)' % RING),
        q('\taddiu\t%s, %s, 4' % (RING, RING)), '#endif', q('\tsll\t$t0, $t0, 2'), q('\taddu\t$a2, $t0, $s3'),
        q('\tlh\t$t0, 0($a2)'), q('\taddu\t$t0, $t0, $s3'), q('\tjr\t$t0'), q('\taddu\t$s1, $s1, $s4')]
if any(re.match(r'^"\.Lga_tail[1-9]\d*b?:', l) for l in src):
    err('more than one shared tail')
i = find('.Lga_tail0')
if i is not None and src[i + 1:i + 1 + len(TAIL)] != TAIL:
    err('shared tail differs from the template')
WST = ['#if defined(WAIT_SKIP) && !defined(CPU_TRACE)', q('.Lga_wst:'), q('\tlw\t$t9, 0($s7)'), q('\tbnez\t$t9, .Lga_wst2'),
       q('\tlbu\t$t9, 10($s6)'), '#endif']
if i is not None and src[i - 6:i] != WST:
    err('.Lga_wst differs from the template')
i = find('.Lga_wst2')
if i is not None and src[i + 1:i + 9] != [q('\tandi\t$t9, $t9, 4'), q('\tbnez\t$t9, .Lga_tail0'), '#endif', q('\tlw\t$t1, %got(gen_asm)($gp)'),
        q('\tlw\t$t1, 0($t1)'), q('\tsw\t$s0, 12($s7)'), q('\taddu\t$t1, $s1, $t1'), q('\tb\t.Lga_fullc')]:
    err('.Lga_wst2 differs from the template')
i = find('.Lga_dispatch')
if i is not None and src[i + 1:i + 9] != [q('\tlbu\t$t0, 0($s0)'), q('\tsw\t$s0, 20($s7)')] + TAIL[6:]:
    err('.Lga_dispatch differs from the template')

# 2. the shared next stubs
i = find('.Lga_nx4')
want = []
for k in (4, 3, 2, 1):
    want += ([] if k == 4 else [q('.Lga_nx%d:' % k)]) + [q('\tb\t.Lga_next'), q('\taddiu\t$s0, $s0, %d' % k)]
want += [q('.Lga_nx0:'), '#ifdef WAIT_SKIP', q('.Lga_next:')]
if i is not None and src[i + 1:i + 1 + len(want)] != want:
    err('.Lga_nx stubs differ from the template')
if any(re.match(r'^"\.L\w+_nx:', l) for l in src):
    err('a per-unit _nx stub')

# 3. units with a dispatch
disp = {}
for i, l in enumerate(src):
    m = re.match(r'^"\.L(\w+)_disp:\\n"$', l)
    if not m:
        continue
    name = m.group(1)
    wst = re.match(r'Op(28|40|58|C2)', name) is not None
    b = src[i + 1:i + (24 if wst else 13)]
    mm = re.match(r'^"\tbgez\t\$s1, \.Lga_nx(\d)\\n"$', b[1])
    if not mm:
        err(name, 'dispatch: no bgez to a next stub')
        continue
    n = int(mm.group(1))
    want = ['#ifdef CPU_TRACE', q('\tbgez\t$s1, .Lga_nx%d' % n), q('\tnop'), q('\tlw\t$t9, 36($sp)'), q('\tjr\t$t9'),
            q('\taddiu\t$s0, $s0, %d' % n) if n else q('\tnop'), '#else', q('\tbgez\t$s1, .Lga_nx%d' % n),
            q('\tlbu\t$t0, %d($s0)' % n), q('\tb\t.Lga_tail0' + ('' if n else 'b')),
            q('\taddiu\t$s0, $s0, %d' % n) if n else q('\tsw\t$s0, 20($s7)'), '#endif']
    if wst:
        want = (want[:3] + ([want[5]] if n else []) + ['#ifdef WAIT_SKIP', q('\tb\t.Lga_wst'), q('\tnop'), '#endif'] + want[3:5] + [q('\tnop')] +
                want[6:9] + ['#ifdef WAIT_SKIP', q('\tb\t.Lga_wst'), q('\taddiu\t$s0, $s0, %d' % n), '#else'] + want[9:11] + ['#endif', '#endif'])
        b = b[:len(want)]
    if b != want:
        err(name, 'dispatch differs from the template for pending offset', n)
    if name in disp:
        err(name, 'two dispatches')
    disp[name] = n

# units (GA_ labels in text order) and their hot text
units = [(i, re.match(r'^"GA_(\w+):\\n"$', l).group(1)) for i, l in enumerate(src) if re.match(r'^"GA_(\w+):\\n"$', l)]
names = [n for i, n in units]
if len(set(names)) != len(names):
    err('duplicate GA_ label')
A = [n for n in names if re.match(r'^A\d+$', n)]
B = [n for n in names if re.match(r'^B\d+$', n)]
one = [n for n in names if n not in A and n not in B]

# 4. addressing routines
EXIT = [q('\tlh\t$t9, 2($a2)'), q('\taddu\t$t9, $t9, $s3'), q('\tjr\t$t9')]
akk = {}
for i, n in units:
    if n not in A:
        continue
    if n in disp:
        err('A routine', n, 'has a dispatch')
    j = i + 1
    while j < len(src) and src[j] != q('\t.align\t2') and not src[j].startswith('"GA_'):
        j += 1
    body = [l for l in src[i + 1:j] if l.startswith('"\t')]
    if body[-4:-1] != EXIT:
        err('A routine', n, 'exit differs from the template')
        continue
    mm = re.match(r'^"\taddiu\t\$s0, \$s0, (\d)\\n"$', body[-1])
    # (the delay slot: the pending pc advance, a nop, or the routine's last
    # instruction moved there by the generator's delay-slot filler)
    if not mm and ('$t9' in body[-1] or re.match(r'^"\t(j|b)\w*\t', body[-1])):
        err('A routine', n, 'exit delay slot', body[-1])
    akk[n] = int(mm.group(1)) if mm else 0
    for l in body[:-4] + body[-1:]:
        mm = re.match(r'^"\t(\w+)\t(\$\w+)', l)
        if mm and mm.group(2) in ('$a2', '$s3') and mm.group(1) not in ('sw', 'sh', 'sb', 'beq', 'bne', 'bnez', 'beqz', 'bgez',
                                                                         'bltz', 'blez', 'bgtz', 'jr', 'jalr'):
            err('A routine', n, 'writes', mm.group(2), ':', l)
for n in B + one:
    if n not in disp:
        err('unit', n, 'has no dispatch')

# 5. the tables (source)
rows = []
i = find('gen_asm_tabs')
if i is not None:
    if src[i - 4:i] != [q('\t.type\tgen_asm_tabs, @object'), q('\t.size\tgen_asm_tabs, 6144'), q('\t.align\t4'),
                        q('\t.globl\tgen_asm_tabs')]:
        err('gen_asm_tabs: type / size / alignment / .globl lines')
    j = i + 1
    ent = []
    while re.match(r'^"\t\.half\t', src[j]):
        items = [x.strip() for x in src[j][len('"\t.half\t'):-len('\\n"')].split(',')]
        ent += items
        j += 1
    if len(ent) != 5 * 512:
        err('tables:', len(ent), 'half-words in the five rows')
    for t in range(5):
        row = []
        for k in range(256):
            a, b = ent[t * 512 + 2 * k:t * 512 + 2 * k + 2]
            ma = re.match(r'^GA_(\w+) - \(gen_asm_tabs \+ %d\)$' % (1024 * t), a)
            mb = re.match(r'^GA_(\w+) - \(gen_asm_tabs \+ %d\)$' % (1024 * t), b)
            if not ma or (not mb and b != '0'):
                err('table row', t, 'opcode %02X' % k, a, b)
                row.append((None, None))
                continue
            na, nb = ma.group(1), mb.group(1) if mb else None
            if nb is None:
                if na not in one:
                    err('table row', t, 'opcode %02X' % k, na, 'is not a one-level handler')
            elif na not in A or nb not in B:
                err('table row', t, 'opcode %02X' % k, na, nb, 'is not an addressing + operation pair')
            row.append((na, nb))
        rows.append(row)
    if src[j:j + 3] != [q('\t.rept\t256'), q('\t.half\tgen_asm_hext - (gen_asm_tabs + 5120), 0'), q('\t.endr')]:
        err('table row 5 (H_EXT) differs from the template')
    if src[j + 3:j + 5] != [q('\t.type\tgen_asm_cold, @function'), q('gen_asm_cold:')]:
        err('no gen_asm_cold label after the tables (the audits would take the cold code for data)')
    usedn = {x for r in rows for p in r for x in p if x}
    for n in names:
        if n not in usedn:
            err('unit', n, 'is in no table')

# 6. the assembled tables
if len(sys.argv) > 2 and not bad:
    X = os.environ.get('X', '')
    obj = sys.argv[2]
    with tempfile.TemporaryDirectory() as td:
        if obj.endswith('.a'):
            subprocess.check_call([X + 'ar', 'x', os.path.abspath(obj), 'cpu_gen_asm.o'], cwd=td)
            obj = os.path.join(td, 'cpu_gen_asm.o')
        binf = os.path.join(td, 'text.bin')
        subprocess.check_call([X + 'objcopy', '-O', 'binary', '-j', '.text.gen_asm_run', obj, binf])
        text = open(binf, 'rb').read()
        sym = {}
        for l in subprocess.run([X + 'nm', obj], capture_output=True, text=True, check=True).stdout.split('\n'):
            p = l.split()
            if len(p) == 3 and p[1] in 'tT':
                sym[p[2]] = int(p[0], 16)
        base = sym['gen_asm_run']
        tabs = sym['gen_asm_tabs'] - base
        if sym.get('gen_asm_cold') != sym['gen_asm_tabs'] + 6144:
            err('gen_asm_cold is not at the end of the tables')

        def half(o):
            v = text[o] | text[o + 1] << 8
            return v - 65536 if v & 0x8000 else v

        nb = 0
        for t in range(6):
            r0 = tabs + 1024 * t
            for k in range(256):
                na, nbn = rows[t][k] if t < 5 else ('gen_asm_hext', None)
                wa = sym['GA_' + na if t < 5 else na] - base - r0
                wb = sym['GA_' + nbn] - base - r0 if nbn else 0
                if half(r0 + 4 * k) != wa or half(r0 + 4 * k + 2) != wb or not -32768 <= wa <= 32767 or not -32768 <= wb <= 32767:
                    nb += 1
                    if nb < 5:
                        err('object table row', t, 'opcode %02X' % k, 'has', half(r0 + 4 * k), half(r0 + 4 * k + 2), 'want', wa, wb)
        if nb:
            err(nb, 'object table entries differ')
        print('dispcheck2: object tables: %d entries checked, routines %d..%d bytes from their rows' % (
            6 * 256, min(sym['GA_' + n] - base - tabs - 5120 for n in names), max(sym['GA_' + n] - base - tabs for n in names)))

for b in bad[:20]:
    print('MISMATCH', b)
print('dispcheck2: %d addressing routines (pc advance %s), %d operation routines, %d one-level handlers, %d dispatches, %d mismatches' % (
    len(A), ' '.join('%d:%d' % (k, sum(1 for v in akk.values() if v == k)) for k in sorted(set(akk.values()))), len(B), len(one), len(disp), len(bad)))
sys.exit(1 if bad or not A or not B else 0)
