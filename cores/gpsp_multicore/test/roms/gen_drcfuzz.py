# SPDX-License-Identifier: MIT
"""gen_drcfuzz.py arm|thumb [SEED [L]] > drcfuzz-<isa>.S: a DRC fuzz GBA ROM.

The jsmolka gba-tests stop early under gpSP multicore's DRC (arm, bios and
unsafe at test 001, thumb at 227), so they barely exercise the ARM->MIPS
translator; a broken condition code survived them.  This generator writes
a ROM that runs NB fixed pseudo-random straight-line blocks of ARM or Thumb
code every frame, from cartridge ROM and from a copy in EWRAM (so both the
ROM and the RAM translation caches are exercised), and shows every block's
outcome on screen, so the frame hash (frogbench's video_hash) covers it.

Each block: loads r0-r10 from its seed table, mixes in the frame number F
(every frame runs on new values), sets NZCV from a register, runs L random
instructions, then stores r0-r10 (Thumb: r0-r6, r8-r10) and CPSR.  The
instruction mix covers what the translator special-cases:
  ARM    every data-processing opcode, S and all 15 conditions, immediate /
         shift-by-immediate (LSL/LSR/ASR/ROR #1..32, RRX) / shift-by-register
         operands; MUL/MLA/UMULL/UMLAL/SMULL/SMLAL (+S); LDR/STR(B/H/SH/SB)
         with immediate and masked register offsets, misaligned LDR; LDM/STM
         IA/IB/DA/DB with and without writeback; SWP/SWPB; MRS/MSR;
         conditional forward branches.
  Thumb  formats 1-5 (shifts, add/sub, imm8 ops, all 16 ALU ops, hi-register
         ADD/CMP/MOV), loads/stores with immediate and register offsets
         (LDRSB/LDRSH), LDMIA/STMIA!, PUSH/POP, conditional and
         unconditional forward branches, ADD rd, SP.
Memory operands use a scratch area in EWRAM (base r11 in ARM, r7 in Thumb);
no instruction writes PC or SP, and no store leaves the scratch area.

Screen (mode 5, 160x128, two pages): iteration F (0 .. ITER-1) writes its
results into the page not shown and flips pages at the next VBlank; after
ITER iterations the last page stays on screen (the DRC gets there by about
frame 760 of a run, splash included).  Each block run stores 12 result
words and then the same words >> 1 (the PPU ignores bit 15 of each pixel,
so every bit of every result is visible): ROM run of block i at byte 96 i
of the page, EWRAM run at 96 (NB + i); then the scratch area as
(w, w >> 1) pairs; then a running checksum of every page so far.  No
expected values: the gate compares the per-frame hashes with the baseline
core (bit-exactness, which includes cycle timing).  gpSP's interpreter
(gpsp_drc=disabled) is no reference here: on this ROM it leaves VRAM
0x0600A000-0x0600FFFF blank (page 1 shows only from line 76), so its
screens differ from the DRC's whatever the block results are.

Deterministic: a fixed xorshift32 stream (no Python random), so the same
SEED gives the same source on any Python 3.
"""
import sys

NB = 192          # blocks per ROM
L = 24            # random instructions per block (pairs count as one)
EW_CODE = 0x02000000
SCR = 0x02030000  # scratch data (base register points at SCR + 0x100)
CURRES = 0x0203F000  # where the running block stores its results
ACCV = 0x0203F010    # running checksum of every page (2 words)
ITER = 200        # iterations; then the last page stays on screen
NSCR = 128        # scratch words (SCR .. SCR + 0x200)
STRIDE = 96       # bytes of results per block run (12 words, then 12 >> 1)

CONDS = ['eq', 'ne', 'cs', 'cc', 'mi', 'pl', 'vs', 'vc',
         'hi', 'ls', 'ge', 'lt', 'gt', 'le']


class Rng:
    def __init__(self, seed):
        self.s = seed & 0xFFFFFFFF or 1

    def u32(self):
        x = self.s
        x ^= (x << 13) & 0xFFFFFFFF
        x ^= x >> 17
        x ^= (x << 5) & 0xFFFFFFFF
        self.s = x
        return x

    def below(self, n):
        return self.u32() % n

    def pick(self, seq):
        return seq[self.below(len(seq))]

    def chance(self, pct):
        return self.below(100) < pct


# ---------------------------------------------------------------- ARM

def arm_cond(r):
    return '' if r.chance(55) else r.pick(CONDS)


def arm_imm(r):
    v, rot = r.below(256), 2 * r.below(16)
    return ((v >> rot) | (v << (32 - rot))) & 0xFFFFFFFF if rot else v


def arm_op2(r, src):
    k = r.below(10)
    if k < 3:
        return '#0x%x' % arm_imm(r)
    rm = r.pick(src)
    if k < 7:
        sh = r.pick(['lsl', 'lsr', 'asr', 'ror', 'rrx'])
        if sh == 'rrx':
            return 'r%d, rrx' % rm
        n = r.below(32) if sh == 'lsl' else (1 + r.below(31) if sh == 'ror' else 1 + r.below(32))
        return 'r%d' % rm if sh == 'lsl' and n == 0 else 'r%d, %s #%d' % (rm, sh, n)
    if k < 9:
        return 'r%d, %s r%d' % (rm, r.pick(['lsl', 'lsr', 'asr', 'ror']), r.pick(src))
    return 'r%d' % rm


def arm_insn(r, out, label):
    """Appends one (or a pair of) ARM instruction(s) to out."""
    dst = list(range(11))          # r0-r10
    src = list(range(12))          # + r11 (scratch base, constant)
    k = r.below(100)
    c = arm_cond(r)
    if k < 40:
        op = r.pick(['and', 'eor', 'sub', 'rsb', 'add', 'adc', 'sbc', 'rsc', 'orr', 'bic'])
        s = 's' if r.chance(50) else ''
        out.append('%s%s%s r%d, r%d, %s' % (op, s, c, r.pick(dst), r.pick(src), arm_op2(r, src)))
    elif k < 48:
        op = r.pick(['mov', 'mvn'])
        s = 's' if r.chance(50) else ''
        out.append('%s%s%s r%d, %s' % (op, s, c, r.pick(dst), arm_op2(r, src)))
    elif k < 56:
        op = r.pick(['tst', 'teq', 'cmp', 'cmn'])
        out.append('%s%s r%d, %s' % (op, c, r.pick(src), arm_op2(r, src)))
    elif k < 63:
        s = 's' if r.chance(40) else ''
        m = r.below(6)
        if m < 2:
            rd = r.pick(dst)
            rn = r.pick([x for x in src if x != rd])
            if m == 0:
                out.append('mul%s%s r%d, r%d, r%d' % (s, c, rd, rn, r.pick(src)))
            else:
                out.append('mla%s%s r%d, r%d, r%d, r%d' % (s, c, rd, rn, r.pick(src), r.pick(src)))
        else:
            lo = r.pick(dst)
            hi = r.pick([x for x in dst if x != lo])
            rn = r.pick([x for x in src if x not in (lo, hi)])
            op = ['umull', 'umlal', 'smull', 'smlal'][m - 2]
            out.append('%s%s%s r%d, r%d, r%d, r%d' % (op, s, c, lo, hi, rn, r.pick(src)))
    elif k < 78:
        m = r.below(9)
        rd = r.pick(dst)
        if m == 0:      # misaligned or aligned word load
            out.append('ldr%s r%d, [r11, #%d]' % (c, rd, r.below(0x1F0) - 0xF8))
        elif m == 1:
            out.append('str%s r%d, [r11, #%d]' % (c, r.pick(src), 4 * r.below(0x7C) - 0xF8))
        elif m == 2:
            out.append('ldrb%s r%d, [r11, #%d]' % (c, rd, r.below(0x1F0) - 0xF8))
        elif m == 3:
            out.append('strb%s r%d, [r11, #%d]' % (c, r.pick(src), r.below(0x1F0) - 0xF8))
        elif m == 4:
            out.append('ldr%s r%d, [r11, #%d]' % (r.pick(['h', 'sh']) + c, rd,
                                                    2 * r.below(0x7C) - 0x7C))
        elif m == 5:
            out.append('ldrsb%s r%d, [r11, #%d]' % (c, rd, r.below(0xF8) - 0x7C))
        elif m == 6:
            out.append('strh%s r%d, [r11, #%d]' % (c, r.pick(src), 2 * r.below(0x7C) - 0x7C))
        else:           # register offset, masked into the scratch area
            t = r.pick(dst)
            out.append('and r%d, r%d, #0xfc' % (t, r.pick(src)))
            if m == 7:
                out.append('ldr%s r%d, [r11, r%d]' % (c, rd, t))
            else:
                out.append('str%s r%d, [r11, -r%d]' % (c, r.pick(src), t))
    elif k < 85:
        mode = r.pick(['ia', 'ib', 'da', 'db'])
        op = r.pick(['ldm', 'stm'])
        if r.chance(50):
            regs = sorted(set(r.pick(dst) for _ in range(1 + r.below(5))))
            out.append('%s%s%s r11, {%s}' % (op, mode, c, ', '.join('r%d' % x for x in regs)))
        else:           # writeback on a register pointing into the scratch area
            b = r.pick(dst)
            regs = sorted(set(r.pick([x for x in dst if x != b]) for _ in range(1 + r.below(5))))
            out.append('add r%d, r11, #%d' % (b, 4 * r.below(16)))
            out.append('%s%s%s r%d!, {%s}' % (op, mode, c, b, ', '.join('r%d' % x for x in regs)))
    elif k < 87:
        rd = r.pick(dst)
        out.append('swp%s%s r%d, r%d, [r11]' % (r.pick(['', 'b']), c, rd, r.pick(dst)))
    elif k < 92:
        m = r.below(3)
        if m == 0:
            out.append('mrs%s r%d, cpsr' % (c, r.pick(dst)))
        elif m == 1:
            out.append('msr%s cpsr_f, r%d' % (c, r.pick(src)))
        else:
            out.append('msr%s cpsr_f, #0x%x' % (c, r.below(16) << 28))
    else:
        return 'branch'
    return None


def gen_arm_block(r, i, out, seeds):
    out += ['', '\t.balign 4', 'blk%d:' % i, '\tpush {r4-r11, lr}',
            '\tldr r0, =seed%d' % i, '\tldmia r0, {r0-r10}',
            '\teor r0, r0, r12', '\tadd r1, r1, r12, lsl #3',
            '\teor r2, r2, r12, ror #7', '\tsub r3, r3, r12, lsr #2',
            '\teor r9, r9, r12, lsl #28',
            '\tmsr cpsr_f, r9', '\tldr r11, =%#x' % (SCR + 0x100)]
    seeds.append(['%#010x' % r.u32() for _ in range(11)])
    body, n, lbl = [], 0, 0
    pending = []        # (label, instructions left before it)
    while n < L:
        ins = []
        kind = arm_insn(r, ins, lbl)
        if kind == 'branch':
            skip = 1 + r.below(3)
            body.append('\tb%s .Lb%d_%d' % (r.pick(CONDS + ['']), i, lbl))
            pending.append(['.Lb%d_%d' % (i, lbl), skip])
            lbl += 1
        else:
            body += ['\t' + x for x in ins]
            for p in pending:
                p[1] -= 1
            for p in [p for p in pending if p[1] <= 0]:
                body.append(p[0] + ':')
            pending = [p for p in pending if p[1] > 0]
        n += 1
    body += [p[0] + ':' for p in pending]
    out += body
    out += ['\tmrs r12, cpsr', '\tldr lr, =%#x' % CURRES, '\tldr lr, [lr]',
            '\tstmia lr!, {r0-r10, r12}'] + \
        ['\tmov r%d, r%d, lsr #1' % (x, x) for x in list(range(11)) + [12]] + \
        ['\tstmia lr, {r0-r10, r12}', '\tpop {r4-r11, lr}', '\tbx lr', '\t.ltorg']


# ---------------------------------------------------------------- Thumb

def gen_thumb_block(r, i, out, seeds):
    lo = list(range(7))         # r0-r6 (r7 = scratch base)
    src = list(range(8))
    hi = [8, 9, 10]
    out += ['', '\t.thumb', '\t.balign 4', '\t.thumb_func', 'blk%d:' % i,
            '\tpush {r4-r7, lr}', '\tmov r6, r12',
            '\tldr r7, =seed%d' % i, '\tldmia r7!, {r0-r5}',
            '\teors r0, r6', '\tlsls r6, r6, #3', '\tadds r1, r1, r6',
            '\tmov r8, r2', '\tmov r9, r3', '\tmov r10, r4',
            '\tldr r7, =%#x' % (SCR + 0x100), '\tcmp r%d, r%d' % (r.below(7), r.below(7))]
    seeds.append(['%#010x' % r.u32() for _ in range(6)])
    body, n, lbl, pending = [], 0, 0, []
    while n < L:
        ins = []
        k = r.below(100)
        rd = r.pick(lo)
        if k < 10:
            sh = r.pick(['lsls', 'lsrs', 'asrs'])
            amt = r.below(32) if sh == 'lsls' else 1 + r.below(32)
            ins.append('%s r%d, r%d, #%d' % (sh, rd, r.pick(src), amt))
        elif k < 18:
            op = r.pick(['adds', 'subs'])
            if r.chance(50):
                ins.append('%s r%d, r%d, r%d' % (op, rd, r.pick(src), r.pick(src)))
            else:
                ins.append('%s r%d, r%d, #%d' % (op, rd, r.pick(src), r.below(8)))
        elif k < 26:
            op = r.pick(['movs', 'cmp', 'adds', 'subs'])
            ins.append('%s r%d, #%d' % (op, rd, r.below(256)))
        elif k < 50:
            op = r.pick(['ands', 'eors', 'lsls', 'lsrs', 'asrs', 'adcs', 'sbcs', 'rors',
                         'tst', 'rsbs', 'cmp', 'cmn', 'orrs', 'muls', 'bics', 'mvns'])
            rs = r.pick(src)
            if op == 'rsbs':
                ins.append('rsbs r%d, r%d, #0' % (rd, rs))
            elif op == 'muls':
                ins.append('muls r%d, r%d, r%d' % (rd, rs, rd))
            elif op in ('tst', 'cmp', 'cmn'):
                ins.append('%s r%d, r%d' % (op, r.pick(src), rs))
            elif op == 'mvns':
                ins.append('mvns r%d, r%d' % (rd, rs))
            else:
                ins.append('%s r%d, r%d' % (op, rd, rs))
        elif k < 58:
            m = r.below(5)
            h = r.pick(hi)
            if m == 0:
                ins.append('add r%d, r%d' % (rd, h))
            elif m == 1:
                ins.append('cmp r%d, r%d' % (r.pick(src), h))
            elif m == 2:
                ins.append('mov r%d, r%d' % (rd, h))
            elif m == 3:
                ins.append('mov r%d, r%d' % (h, r.pick(src)))
            else:
                ins.append('add r%d, r%d' % (h, r.pick(src)))
        elif k < 76:
            m = r.below(9)
            if m == 0:
                ins.append('ldr r%d, [r7, #%d]' % (rd, 4 * r.below(32)))
            elif m == 1:
                ins.append('str r%d, [r7, #%d]' % (r.pick(src), 4 * r.below(32)))
            elif m == 2:
                ins.append('ldrb r%d, [r7, #%d]' % (rd, r.below(32)))
            elif m == 3:
                ins.append('strb r%d, [r7, #%d]' % (r.pick(src), r.below(32)))
            elif m == 4:
                ins.append('ldrh r%d, [r7, #%d]' % (rd, 2 * r.below(32)))
            elif m == 5:
                ins.append('strh r%d, [r7, #%d]' % (r.pick(src), 2 * r.below(32)))
            else:
                t = r.pick(lo)
                op = r.pick(['ldrsb', 'ldrsh', 'ldr', 'strb'])
                v = r.below(256)
                v &= ~1 if op == 'ldrsh' else ~3 if op == 'ldr' else ~0
                ins.append('movs r%d, #%d' % (t, v))
                ins.append('%s r%d, [r7, r%d]' % (op, rd if op != 'strb' else r.pick(src), t))
        elif k < 82:
            regs = sorted(set(r.pick(lo) for _ in range(1 + r.below(4))))
            rl = ', '.join('r%d' % x for x in regs)
            ins.append('%s r7!, {%s}' % (r.pick(['ldmia', 'stmia']), rl))
            ins.append('subs r7, #%d' % (4 * len(regs)))
        elif k < 86:
            cnt = 1 + r.below(3)
            a = sorted(set(r.pick(src) for _ in range(cnt)))
            b = sorted(set(r.pick(lo) for _ in range(len(a) * 2)))[:len(a)]
            while len(b) < len(a):
                b = sorted(set(b + [r.pick(lo)]))
            ins.append('push {%s}' % ', '.join('r%d' % x for x in a))
            ins.append('eors r%d, r%d' % (r.pick(lo), r.pick(src)))
            ins.append('pop {%s}' % ', '.join('r%d' % x for x in b))
        elif k < 88:
            ins.append('add r%d, sp, #%d' % (rd, 4 * r.below(8)))
        else:
            skip = 1 + r.below(3)
            body.append('\tb%s .Lt%d_%d' % (r.pick(CONDS + ['']), i, lbl))
            pending.append(['.Lt%d_%d' % (i, lbl), skip])
            lbl += 1
            n += 1
            continue
        body += ['\t' + x for x in ins]
        for p in pending:
            p[1] -= 1
        body += [p[0] + ':' for p in pending if p[1] <= 0]
        pending = [p for p in pending if p[1] > 0]
        n += 1
    body += [p[0] + ':' for p in pending]
    out += body
    out += ['\tldr r7, =epi%d' % i, '\tbx r7', '\t.ltorg',
            '\t.arm', '\t.balign 4', 'epi%d:' % i,
            '\tmrs r12, cpsr', '\tldr lr, =%#x' % CURRES, '\tldr lr, [lr]',
            '\tstmia lr!, {r0-r6, r8-r10, r12}'] + \
        ['\tmov r%d, r%d, lsr #1' % (x, x) for x in list(range(7)) + [8, 9, 10, 12]] + \
        ['\tstmia lr, {r0-r6, r8-r10, r12}', '\tpop {r4-r7, lr}', '\tbx lr', '\t.ltorg']


# ---------------------------------------------------------------- ROM

HEADER = r'''@ Generated by test/roms/gen_drcfuzz.py %(isa)s %(seed)d: do not edit.
@ SPDX-License-Identifier: MIT
	.syntax unified
	.section .text.start, "ax"
	.arm
	.global	_start
_start:
	b	main
	.fill	156, 1, 0
	.ascii	"DRCFUZZ %(tag)s"
	.ascii	"FDF%(code)s"
	.ascii	"FR"
	.byte	0x96, 0, 0
	.fill	7, 1, 0
	.byte	0
	.byte	0
	.hword	0

main:
	ldr	r0, =0x04000204		@ WAITCNT: fast ROM, prefetch
	ldr	r1, =0x4317
	strh	r1, [r0]
	ldr	r0, =0x04000000		@ mode 5, BG2, page 0 shown
	ldr	r1, =0x0405
	strh	r1, [r0]
	ldr	r0, =%(accv)#x
	mov	r1, #0
	str	r1, [r0]
	str	r1, [r0, #4]
	@ scratch area from its ROM image
	ldr	r0, =%(scr)#x
	ldr	r1, =scratch_init
	mov	r2, #%(nscr)d
1:	ldr	r3, [r1], #4
	str	r3, [r0], #4
	subs	r2, r2, #1
	bne	1b
	@ the blocks, copied to EWRAM
	ldr	r0, =%(ew)#x
	ldr	r1, =blocks_start
	ldr	r2, =blocks_end
2:	ldr	r3, [r1], #4
	str	r3, [r0], #4
	cmp	r1, r2
	blo	2b
	mov	r4, #0			@ F: iteration (= frame) number
frame:
	ldr	r0, =0x04000000		@ r7 = the page not shown
	ldrh	r1, [r0]
	and	r1, r1, #0x10		@ 0x10: page 1 shown
	eor	r1, r1, #0x10
	mov	r1, r1, lsr #4
	ldr	r7, =0x06000000
	mov	r2, #0xA000
	mla	r7, r1, r2, r7
	mov	r5, #0			@ block run: 0 .. 2 NB - 1 (ROM, then EWRAM copy)
5:	ldr	r0, =%(curres)#x
	mov	r1, #%(stride)d
	mla	r1, r5, r1, r7
	str	r1, [r0]
	ldr	r0, =entries
	cmp	r5, #%(nb)d
	subhs	r1, r5, #%(nb)d
	movlo	r1, r5
	ldr	r6, [r0, r1, lsl #2]
	blo	6f
	ldr	r0, =blocks_start	@ EWRAM copy: same offset from %(ew)#x
	sub	r6, r6, r0
	add	r6, r6, #%(ew)#x
6:	mov	r12, r4
	mov	lr, pc
	bx	r6
	add	r5, r5, #1
	cmp	r5, #2 * %(nb)d
	blo	5b
	@ the scratch area after the results, each word w as (w, w >> 1)
	ldr	r0, =%(scr)#x
	ldr	r1, =2 * %(nb)d * %(stride)d
	add	r1, r1, r7
	mov	r2, #%(nscr)d
8:	ldr	r3, [r0], #4
	str	r3, [r1], #4
	mov	r3, r3, lsr #1
	str	r3, [r1], #4
	subs	r2, r2, #1
	bne	8b
	@ fold the whole page into the running checksum, show it after the scratch
	ldr	r0, =%(accv)#x
	ldmia	r0, {r2, r3}
	mov	r5, r7
	ldr	r6, =2 * %(nb)d * %(stride)d / 4 + 2 * %(nscr)d
9:	ldr	r12, [r5], #4
	add	r2, r12, r2, ror #27
	eor	r3, r12, r3, ror #13
	subs	r6, r6, #1
	bne	9b
	stmia	r0, {r2, r3}
	str	r2, [r1], #4
	mov	r2, r2, lsr #1
	str	r2, [r1], #4
	str	r3, [r1], #4
	mov	r3, r3, lsr #1
	str	r3, [r1], #4
	@ show the page at the next VBlank
	ldr	r0, =0x04000006
3:	ldrh	r1, [r0]
	cmp	r1, #160
	beq	3b
4:	ldrh	r1, [r0]
	cmp	r1, #160
	bne	4b
	ldr	r0, =0x04000000
	ldrh	r1, [r0]
	eor	r1, r1, #0x10
	strh	r1, [r0]
	add	r4, r4, #1
	cmp	r4, #%(iter)d
	blo	frame
halt:	b	halt			@ the last page stays on screen
	.ltorg

	.balign	4
entries:
%(entries)s

scratch_init:
%(scratch)s

seeds:
%(seeds)s

	.balign	4
blocks_start:
'''


def main():
    global L
    isa = sys.argv[1]
    seed = int(sys.argv[2], 0) if len(sys.argv) > 2 else (0x5EED0A11 if isa == 'arm' else 0x5EED7B1E)
    if len(sys.argv) > 3:       # block length (debugging aid)
        L = int(sys.argv[3])
    if isa not in ('arm', 'thumb'):
        sys.exit('usage: gen_drcfuzz.py arm|thumb [SEED [L]]')
    r = Rng(seed)
    blocks, seeds = [], []
    for i in range(NB):
        (gen_arm_block if isa == 'arm' else gen_thumb_block)(r, i, blocks, seeds)
    thumb = isa == 'thumb'
    # Thumb blocks are .thumb_func symbols: the linker sets bit 0 itself
    entries = '\n'.join('\t.word\tblk%d' % i for i in range(NB))
    scratch = '\n'.join('\t.word\t%#010x' % r.u32() for _ in range(NSCR))
    seedtxt = '\n'.join('seed%d:\t.word\t%s' % (i, ', '.join(s)) for i, s in enumerate(seeds))
    print(HEADER % dict(isa=isa, seed=seed, tag='ARM ' if not thumb else 'THMB',
                        code='A' if not thumb else 'T', scr=SCR, nscr=NSCR, ew=EW_CODE,
                        curres=CURRES, stride=STRIDE, nb=NB, entries=entries,
                        accv=ACCV, iter=ITER,
                        scratch=scratch, seeds=seedtxt))
    print('\n'.join(blocks))
    print('\n\t.arm\n\t.balign\t4\nblocks_end:')


if __name__ == '__main__':
    main()
