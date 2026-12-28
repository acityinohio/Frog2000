#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gen_spc700.py SPC700_C APUMEM_H OUT_S

Generates source/spc_asm.S of patch 0025: spc_asm_run(), the replay of the
queued SPC700 targets (spc_catchup.c, spc_sync_segs()) in MIPS32 assembler:
the walk over the segments, their marks (scanline end with the timers, idle
run) and the SPC700 instructions.  Every handler is generated from an
addressing mode and an operation; the text of the C handlers it was written
against is checked by a hash (SRC_HASH below), so a change of spc700.c or
apumem.h stops the generator until the change was carried over here and
test/spcgen.sh is clean.  Opcodes without a handler (FALLBACK) call the C
handler.  ORDER lists the opcodes by how often the measured games run them:
the handlers are placed in that order, so the hot ones share cache lines.

Register use (all SPC700 state is in registers between memory accesses):
  s0 IAPU  s1 IAPU.PC  s2 IAPU.RAM  s3 REM = APU.Cycles - target - 1 (runs
  while < 0)  s4 the target  s5 spc_asm_tab  s6 IAPU.DirectPage  s7 A
  fp S9xAPUCycles  t9 X  t8 Y  t7 _Zero  t6 _Carry  a3 the segment
  a2 end of the previous segment  at 0xffbf
Scratch: v0 v1 a0 a1 t0-t5; v1 and t5 survive the memory accessors.  A
handler starts with a0 = the first operand byte and REM already advanced by
the opcode's cycles.
"""
import hashlib, re, sys

SRC_HASH = 'ee343e01612838b7546792927c5daa94'
ORDER = ('F0 E4 F5 D0 2E F4 6F 3F FA 3D F6 C4 C5 CF E8 DA FC EB FD 2F F2 5D B0 D6 E3 AD FE E6 0B C8 5F 8D DD F3 1C 7C 68 4B D5 90 08 7A '
         '24 28 AE 2B 2D 60 CC CB D8 CD 5C DE 10 69 EC 8F 9B 80 1D 9A 3E 1A 6D D7 AB E5 EE A8 7D 9F 6B 25 AA 8A F8 84 75 4D 98 CE D4 FB '
         '96 13 B6 33 6E BA E7 95 64 F7 ED 44 30 0C DB 5E 4C BB 48 E9 97 E2 03 9C C9 7E 43 89 DC 09 65 BC 8B 1F 3A 82 04 88 02 AC 85 '
         '78 38 22 23 83 52 A4 62 18 A5 A2 4E B3 8C 32 93 72 B5 05 B2 63 92 73 3C D2 C2 0E').split()
FALLBACK = (0x0F, 0x7F, 0x9E, 0xBE, 0xDF, 0xEF, 0xFF)   # BRK RETI DIV DAS DAA SLEEP STOP

O = dict(PC_=0, P_=4, A_=6, Y_=7, X_=8, S_=9, RPC_=10, RAM_=12, DP_=16, EXEC_=20, BIT_=21, ADDR_=24, WA1_=28, WA2_=32, WC_=36, C_=40,
         Z_=41, V_=42, TWO_=56,
         CYC_=0, SHOW_=4, OUT_=7, XRAM_=139, TIM_=204, TGTT_=210, TEN_=216,
         SHUT_=1, HMAX_=4,
         END_=0, KIND_=2, LAST_=8, ARG_=12, SEG_=16,
         FRAME_=104, FGP_=16, FRA_=20, FS_=24, FIDLE_=60, FRA2_=64, FX_=68, FY_=72, FZ_=76, FC_=80, FG_=84, FST_=88, FV1_=92, FT5_=96, FA_=100)
REGS = dict(IAPU='$s0', PC='$s1', RAM='$s2', REM='$s3', TGT='$s4', TAB='$s5', DP='$s6', A='$s7', CYT='$fp', X='$t9', Y='$t8', Z='$t7', C='$t6',
            G='$a3', ST='$a2', K='$at')
SR = '|'.join(['v0', 'v1', 'a0', 'a1', 't0', 't1', 't2', 't3', 't4', 't5', 't9', 'ra', 'gp', 'sp', 'zero'])

def asm(text):
    """Names -> registers and offsets; one instruction per ';' or line."""
    out = []
    text = re.sub(r'(?m)#.*$', '', text)
    for l in re.split(r'[;\n]', text):
        l = l.strip()
        m = re.match(r'((?:\d|\.L\w+|spc_\w+):)\s*(.*)', l)
        if m:
            out.append(m[1])
            l = m[2]
        if not l:
            continue
        if l.startswith('.'):
            out.append('\t' + l)
            continue
        op, _, args = l.partition(' ')
        lab = re.findall(r'(?:\.L\w+|%\w+\(\w+\))', args)
        args = re.sub(r'\.L\w+|%\w+\(\w+\)', '@', args)
        args = re.sub(r'\b(%s)\b' % '|'.join(O), lambda m: str(O[m[1]]), args)
        args = re.sub(r'\b(%s)\b' % '|'.join(REGS), lambda m: REGS[m[1]], args)
        args = re.sub(r'(?<![$\w])(%s)\b' % SR, r'$\1', args)
        for x in lab:
            args = args.replace('@', x, 1)
        out.append('\t%s\t%s' % (op, args.replace(' ', '')) if args else '\t' + op)
    return out

# ---- memory accessors: the fast case in line, the rest by a conditional
# call (bltzal/bgezal); the subroutine returns past the access in line ----
GETZ = 'addiu t0,a0,-0xf0; bgezal t0,.Lgetz; addu t1,DP,a0; lbu v0,0(t1);'            # a0: 8 bits -> v0
SETZ = 'addiu t0,a1,-0xf0; bgezal t0,.Lsetz; addu t1,DP,a1; sb a0,0(t1);'             # a0 -> a1: 8 bits
GETA = 'addiu t0,a0,-0x100; bltzal t0,.Lget; addu t1,RAM,a0; lbu v0,0(t1);'           # a0: 16 bits -> v0
SETA = 'addiu t0,a1,-0x100; subu t1,K,a1; or t0,t0,t1; bltzal t0,.Lset; addu t1,RAM,a1; sb a0,0(t1);'

def nxt(n):
    return 'b .Lnext; addiu PC,PC,%d;' % n

# ---- addressing modes: code that leaves the 8 bit (z) or 16 bit (a)
# address in a0 (from a0 = OP1), length ----
ABS = 'lbu t0,2(PC); sll t0,t0,8; or a0,a0,t0;'
MODES = {
    'dp':   ('z', '', 2),
    'dpx':  ('z', 'addu a0,a0,X; andi a0,a0,0xff;', 2),
    'dpy':  ('z', 'addu a0,a0,Y; andi a0,a0,0xff;', 2),
    'ix':   ('z', 'move a0,X;', 1),
    'abs':  ('a', ABS + 'sw a0,ADDR_(IAPU);', 3),
    'absx': ('a', ABS + 'addu a0,a0,X; sw a0,ADDR_(IAPU); andi a0,a0,0xffff;', 3),
    'absy': ('a', ABS + 'addu a0,a0,Y; sw a0,ADDR_(IAPU); andi a0,a0,0xffff;', 3),
    'indx': ('a', 'addu t0,a0,X; andi t1,t0,0xff; addu t1,DP,t1; lbu a0,0(t1); addiu t0,t0,1; andi t0,t0,0xff; addu t0,DP,t0; lbu t0,0(t0);'
                  'sll t0,t0,8; or a0,a0,t0; sw a0,ADDR_(IAPU);', 2),
    'indy': ('a', 'addu t0,DP,a0; lbu a0,0(t0); lbu t1,1(t0); sll t1,t1,8; or a0,a0,t1; addu a0,a0,Y; sw a0,ADDR_(IAPU); andi a0,a0,0xffff;', 2),
}
def load(mode):          # -> v0
    k, c, n = MODES[mode]
    return c + (GETZ if k == 'z' else GETA), n

def store(mode, reg):    # reg -> memory
    k, c, n = MODES[mode]
    if k == 'z':
        return (c + 'move a1,a0; move a0,%s;' % reg) + SETZ, n
    return c + 'move a1,a0; move a0,%s;' % reg + SETA, n

# ---- operations: r = r op v0 ----
def logic(m):
    return lambda r: '%s %s,%s,v0; move Z,%s;' % (m, r, r, r)
def op_mov(r):
    return 'move %s,v0; move Z,v0;' % r
def op_cmp(r):
    return 'subu Z,%s,v0; slt C,Z,zero; xori C,C,1; andi Z,Z,0xff;' % r
HC = 'xor t0,t0,t1; srl t0,t0,1; andi t0,t0,8; lbu t2,P_(IAPU);'
def op_adc(r):
    return ('xor t0,%s,v0; addu t1,%s,v0; addu t1,t1,C; srl C,t1,8; xor t2,v0,t1; nor t3,t0,zero; and t2,t2,t3; srl t2,t2,7; andi t2,t2,1;'
            'sb t2,V_(IAPU);' + HC + 'andi t2,t2,0xf7; or t2,t2,t0; sb t2,P_(IAPU); andi %s,t1,0xff; move Z,%s;') % (r, r, r, r)
def op_sbc(r):
    return ('xor t0,%s,v0; subu t1,%s,v0; addu t1,t1,C; addiu t1,t1,-1; slt C,t1,zero; xori C,C,1; xor t2,%s,t1; and t2,t2,t0; srl t2,t2,7;'
            'andi t2,t2,1; sb t2,V_(IAPU);' + HC + 'ori t2,t2,8; xor t2,t2,t0; sb t2,P_(IAPU); andi %s,t1,0xff; move Z,%s;') % (r, r, r, r, r)
def sh_asl(r):
    return 'srl C,%s,7; sll %s,%s,1; andi %s,%s,0xff; move Z,%s;' % ((r,) * 6)
def sh_lsr(r):
    return 'andi C,%s,1; srl %s,%s,1; move Z,%s;' % ((r,) * 4)
def sh_rol(r):
    return 'sll %s,%s,1; or %s,%s,C; srl C,%s,8; andi %s,%s,0xff; move Z,%s;' % ((r,) * 8)
def sh_ror(r):
    return 'sll t0,C,8; or t0,t0,%s; andi C,t0,1; srl %s,t0,1; move Z,%s;' % ((r,) * 3)
WC = 'lw t0,WC_(IAPU); addiu t0,t0,1; sw t0,WC_(IAPU);'
def sh_dec(r):
    return 'addiu %s,%s,-1; andi %s,%s,0xff; move Z,%s;' % ((r,) * 5)
def sh_inc(r):
    return 'addiu %s,%s,1; andi %s,%s,0xff; move Z,%s;' % ((r,) * 5)

OPS = {}
def op(code, text):
    assert code not in OPS and code not in FALLBACK, hex(code)
    OPS[code] = text

# A with memory
for base, f in ((0x00, logic('or')), (0x20, logic('and')), (0x40, logic('xor')), (0x60, op_cmp), (0x80, op_adc), (0xA0, op_sbc), (0xE0, op_mov)):
    for off, mode in ((4, 'dp'), (5, 'abs'), (6, 'ix'), (7, 'indx'), (8, 'imm'), (0x14, 'dpx'), (0x15, 'absx'), (0x16, 'absy'), (0x17, 'indy')):
        c, n = ('', 2) if mode == 'imm' else load(mode)
        t = f('A')
        op(base + off, c + (t.replace('v0', 'a0') if mode == 'imm' else t) + nxt(n))
    if base == 0xE0:
        continue
    wr = '' if base == 0x60 else 'move a0,v1; lbu a1,%s; ' + SETZ
    g = f('v1')
    # dp <- dp op dp: the source (OP1) first
    op(base + 0x09, GETZ + 'move t5,v0; lbu a0,2(PC);' + GETZ + 'move v1,v0; move v0,t5;' + g + (wr % '2(PC)' if wr else '') + nxt(3))
    op(base + 0x18, 'move t5,a0; lbu a0,2(PC);' + GETZ + 'move v1,v0; move v0,t5;' + g + (wr % '2(PC)' if wr else '') + nxt(3))
    op(base + 0x19, 'move a0,X;' + GETZ + 'move v1,v0; move a0,Y;' + GETZ + g + ('move a0,v1; move a1,X;' + SETZ if wr else '') + nxt(1))
# X, Y with memory
for c, r, mode, f in ((0xCD, 'X', 'imm', op_mov), (0xE9, 'X', 'abs', op_mov), (0xF8, 'X', 'dp', op_mov), (0xF9, 'X', 'dpy', op_mov),
                      (0x8D, 'Y', 'imm', op_mov), (0xEC, 'Y', 'abs', op_mov), (0xEB, 'Y', 'dp', op_mov), (0xFB, 'Y', 'dpx', op_mov),
                      (0xC8, 'X', 'imm', op_cmp), (0x3E, 'X', 'dp', op_cmp), (0x1E, 'X', 'abs', op_cmp),
                      (0xAD, 'Y', 'imm', op_cmp), (0x7E, 'Y', 'dp', op_cmp), (0x5E, 'Y', 'abs', op_cmp)):
    t, n = ('', 2) if mode == 'imm' else load(mode)
    op(c, t + (f(r).replace('v0', 'a0') if mode == 'imm' else f(r)) + nxt(n))
# stores
for c, r, mode in ((0xC4, 'A', 'dp'), (0xC5, 'A', 'abs'), (0xC6, 'A', 'ix'), (0xC7, 'A', 'indx'), (0xD4, 'A', 'dpx'), (0xD5, 'A', 'absx'),
                   (0xD6, 'A', 'absy'), (0xD7, 'A', 'indy'), (0xD8, 'X', 'dp'), (0xC9, 'X', 'abs'), (0xD9, 'X', 'dpy'),
                   (0xCB, 'Y', 'dp'), (0xCC, 'Y', 'abs'), (0xDB, 'Y', 'dpx')):
    t, n = store(mode, r)
    op(c, t + nxt(n))
op(0x8F, 'lbu a1,2(PC);' + SETZ + nxt(3))
op(0xFA, GETZ + 'move a0,v0; lbu a1,2(PC);' + SETZ + nxt(3))
op(0xAF, 'move a1,X; move a0,A; addiu X,X,1; andi X,X,0xff;' + SETZ + nxt(1))
op(0xBF, 'move a0,X; addiu X,X,1; andi X,X,0xff;' + GETZ + op_mov('A') + nxt(1))
# read-modify-write
for base, f, wc in ((0x00, sh_asl, 0), (0x20, sh_rol, 0), (0x40, sh_lsr, 0), (0x60, sh_ror, 0), (0x80, sh_dec, 1), (0xA0, sh_inc, 1)):
    w = WC if wc else ''
    op(base + 0x0B, GETZ + f('v0') + 'move a0,v0; lbu a1,1(PC);' + SETZ + w + nxt(2))
    op(base + 0x1B, MODES['dpx'][1] + GETZ + f('v0') + 'move a0,v0; lbu a1,1(PC); addu a1,a1,X; andi a1,a1,0xff;' + SETZ + w + nxt(2))
    op(base + 0x0C, MODES['abs'][1] + GETA + f('v0') + 'move a0,v0; lw a1,ADDR_(IAPU);' + SETA + w + nxt(3))
    op(base + 0x1C, f('A') + w + nxt(1))
for c, r, f in ((0x1D, 'X', sh_dec), (0x3D, 'X', sh_inc), (0xDC, 'Y', sh_dec), (0xFC, 'Y', sh_inc)):
    op(c, f(r) + WC + nxt(1))
# register moves
for c, d, s in ((0x5D, 'X', 'A'), (0x7D, 'A', 'X'), (0xDD, 'A', 'Y'), (0xFD, 'Y', 'A')):
    op(c, 'move %s,%s; move Z,%s;' % (d, s, s) + nxt(1))
op(0x9D, 'lbu X,S_(IAPU); move Z,X;' + nxt(1))
op(0xBD, 'sb X,S_(IAPU);' + nxt(1))
op(0x9F, 'srl t0,A,4; sll A,A,4; andi A,A,0xff; or A,A,t0; move Z,A;' + nxt(1))
op(0xCF, 'multu A,Y; mflo t0; srl Y,t0,8; andi A,t0,0xff; move Z,Y;' + nxt(1))
op(0x00, nxt(1))
# flags
op(0x60, 'move C,zero;' + nxt(1))
op(0x80, 'li C,1;' + nxt(1))
op(0xED, 'xori C,C,1;' + nxt(1))
op(0xE0, 'lbu t0,P_(IAPU); sb zero,V_(IAPU); andi t0,t0,0xf7; sb t0,P_(IAPU);' + nxt(1))
op(0xA0, 'lbu t0,P_(IAPU); ori t0,t0,4; sb t0,P_(IAPU);' + nxt(1))
op(0xC0, 'lbu t0,P_(IAPU); andi t0,t0,0xfb; sb t0,P_(IAPU);' + nxt(1))
op(0x20, 'lbu t0,P_(IAPU); move DP,RAM; sw DP,DP_(IAPU); andi t0,t0,0xdf; sb t0,P_(IAPU);' + nxt(1))
op(0x40, 'lbu t0,P_(IAPU); addiu DP,RAM,0x100; sw DP,DP_(IAPU); ori t0,t0,0x20; sb t0,P_(IAPU);' + nxt(1))
# 16 bit
LDW = GETZ + 'move v1,v0; lbu a0,1(PC); addiu a0,a0,1; andi a0,a0,0xff;' + GETZ + 'sll v0,v0,8; or v0,v0,v1;'
ZN16 = 'sltu t1,zero,%s; srl Z,%s,8; or Z,Z,t1;'
op(0xBA, GETZ + 'move A,v0; lbu a0,1(PC); addiu a0,a0,1; andi a0,a0,0xff;' + GETZ + 'move Y,v0; or t0,A,Y; sltu t0,zero,t0; or Z,t0,Y;' + nxt(2))
op(0xDA, 'move a1,a0; move a0,A;' + SETZ + 'lbu a1,1(PC); move a0,Y; addiu a1,a1,1; andi a1,a1,0xff;' + SETZ + nxt(2))
for c, d in ((0x1A, -1), (0x3A, 1)):
    op(c, LDW + 'addiu t5,v0,%d; andi t5,t5,0xffff; andi a0,t5,0xff; lbu a1,1(PC);' % d + SETZ
       + 'srl a0,t5,8; lbu a1,1(PC); addiu a1,a1,1; andi a1,a1,0xff;' + SETZ + ZN16 % ('t5', 't5') + nxt(2))
YA = 'sll v1,Y,8; or v1,v1,A;'
op(0x5A, LDW + YA + 'subu t0,v1,v0; slt C,t0,zero; xori C,C,1; andi t0,t0,0xffff;' + ZN16 % ('t0', 't0') + nxt(2))
HC16 = 'xor t0,t0,t4; srl t0,t0,9; andi t0,t0,8; lbu t2,P_(IAPU);'
PUTYA = 'sb t2,P_(IAPU); andi t4,t4,0xffff; andi A,t4,0xff; srl Y,t4,8;' + ZN16 % ('t4', 't4')
op(0x7A, LDW + YA + 'xor t0,v1,v0; addu t4,v1,v0; srl C,t4,16; xor t2,v0,t4; nor t3,t0,zero; and t2,t2,t3; srl t2,t2,15; andi t2,t2,1; sb t2,V_(IAPU);'
   + HC16 + 'andi t2,t2,0xf7; or t2,t2,t0;' + PUTYA + nxt(2))
op(0x9A, LDW + YA + 'xor t0,v1,v0; subu t4,v1,v0; slt C,t4,zero; xori C,C,1; xor t2,v1,t4; and t2,t2,t0; srl t2,t2,15; andi t2,t2,1; sb t2,V_(IAPU);'
   + HC16 + 'ori t2,t2,8; xor t2,t2,t0;' + PUTYA + nxt(2))
# bits
for b in range(8):
    op((b << 5) | 0x02, GETZ + 'ori a0,v0,%d; lbu a1,1(PC);' % (1 << b) + SETZ + nxt(2))
    op((b << 5) | 0x12, GETZ + 'andi a0,v0,%d; lbu a1,1(PC);' % (0xff & ~(1 << b)) + SETZ + nxt(2))
    for c, br in (((b << 5) | 0x03, 'bnez'), ((b << 5) | 0x13, 'beqz')):
        op(c, 'lb v1,2(PC);' + GETZ + 'andi v0,v0,%d; %s v0,.Ltaken3; nop;' % (1 << b, br) + nxt(3))
MB = 'lbu t0,2(PC); sll t0,t0,8; or a0,a0,t0; srl t5,a0,13; sb t5,BIT_(IAPU); andi a0,a0,0x1fff; sw a0,ADDR_(IAPU);'
BITV = GETA + 'srlv v0,v0,t5; andi v0,v0,1;'
op(0x0A, MB + 'bnez C,1f; nop;' + BITV + 'move C,v0; 1:' + nxt(3))
op(0x2A, MB + 'bnez C,1f; nop;' + BITV + 'xori C,v0,1; 1:' + nxt(3))
op(0x4A, MB + 'beqz C,1f; nop;' + BITV + 'bnez v0,1f; nop; move C,zero; 1:' + nxt(3))
op(0x6A, MB + 'beqz C,1f; nop;' + BITV + 'beqz v0,1f; nop; move C,zero; 1:' + nxt(3))
op(0x8A, MB + BITV + 'beqz v0,1f; nop; sltiu C,C,1; 1:' + nxt(3))
op(0xAA, MB + BITV + 'move C,v0;' + nxt(3))
MASK = 'li t0,1; sllv t0,t0,t5;'
op(0xCA, MB + GETA + MASK + 'or a0,v0,t0; bnez C,1f; nop; xor a0,a0,t0; 1: lw a1,ADDR_(IAPU);' + SETA + nxt(3))
op(0xEA, MB + GETA + MASK + 'xor a0,v0,t0; lw a1,ADDR_(IAPU);' + SETA + nxt(3))
for c, x in ((0x0E, 'or a0,v0,A;'), (0x4E, 'nor t0,A,zero; and a0,v0,t0;')):
    op(c, MODES['abs'][1] + GETA + x + 'subu Z,A,v0; andi Z,Z,0xff; lw a1,ADDR_(IAPU);' + SETA + nxt(3))
# stack
for c, r in ((0x2D, 'A'), (0x4D, 'X'), (0x6D, 'Y')):
    op(c, 'lbu t0,S_(IAPU); addu t1,RAM,t0; addiu t0,t0,-1; sb %s,0x100(t1); sb t0,S_(IAPU);' % r + nxt(1))
for c, r in ((0xAE, 'A'), (0xCE, 'X'), (0xEE, 'Y')):
    op(c, 'lbu t0,S_(IAPU); addiu t0,t0,1; andi t0,t0,0xff; addu t1,RAM,t0; sb t0,S_(IAPU); lbu %s,0x100(t1);' % r + nxt(1))
op(0x0D, 'lbu v0,P_(IAPU); lbu t2,V_(IAPU); andi v0,v0,0x3c; sltu t0,zero,C; or v0,v0,t0; sltiu t0,Z,1; sll t0,t0,1; or v0,v0,t0; sltu t0,zero,t2; sll t0,t0,6;'
   'or v0,v0,t0; andi t0,Z,0x80; or v0,v0,t0; sb v0,P_(IAPU); lbu t0,S_(IAPU); addu t1,RAM,t0; addiu t0,t0,-1; sb v0,0x100(t1); sb t0,S_(IAPU);' + nxt(1))
op(0x8E, 'lbu t0,S_(IAPU); addiu t0,t0,1; andi t0,t0,0xff; addu t1,RAM,t0; sb t0,S_(IAPU); lbu v0,0x100(t1); sb v0,P_(IAPU); andi C,v0,1; andi t0,v0,0x40;'
   'sb t0,V_(IAPU); andi t0,v0,2; sltiu t0,t0,1; andi Z,v0,0x80; or Z,Z,t0; andi t0,v0,0x20; sll t0,t0,3; addu DP,RAM,t0; sw DP,DP_(IAPU);' + nxt(1))
PUSHPC = 'subu t3,PC,RAM; addiu t3,t3,%d; lbu t0,S_(IAPU); addu t1,RAM,t0; addiu t0,t0,-2; sb t3,0xff(t1); srl t3,t3,8; sb t3,0x100(t1); sb t0,S_(IAPU);'
JUMP = 'b .Lnext; addu PC,RAM,%s;'
op(0x3F, MODES['abs'][1] + PUSHPC % 3 + JUMP % 'a0')
op(0x5F, MODES['abs'][1] + JUMP % 'a0')
op(0x4F, 'move v1,a0;' + PUSHPC % 2 + 'ori v1,v1,0xff00;' + JUMP % 'v1')
op(0x6F, 'lbu t0,S_(IAPU); addiu t0,t0,2; andi t0,t0,0xff; sb t0,S_(IAPU); addu t1,RAM,t0; lbu v0,0xff(t1); bnez t0,1f; lbu v1,0x100(t1); lbu v0,0x1ff(RAM);'
   'lbu v1,0x100(RAM); 1: sll v1,v1,8; or v0,v0,v1; sh v0,RPC_(IAPU);' + JUMP % 'v0')
for n in range(16):
    # the vector is above $FFC0: S9xAPUGetByte() reads the RAM there
    op((n << 4) | 1, PUSHPC % 1 + 'ori t0,zero,%d; b .Ltcall; addu t0,RAM,t0;' % (0xffc0 + ((15 - n) << 1)))
op(0x1F, MODES['abs'][1] + 'addu t5,a0,X; andi a0,t5,0xffff;' + GETA + 'move v1,v0; addiu a0,t5,1; andi a0,a0,0xffff;' + GETA + 'sll v0,v0,8; or v0,v0,v1;' + JUMP % 'v0')
# branches: v1 = displacement
op(0x2F, 'lb v1,1(PC); subu t0,PC,RAM; addiu t0,t0,2; addu t0,t0,v1; andi t0,t0,0xffff;' + JUMP % 't0')
def bcc(code, br, tgt='.Ltaken2s', pre=''):
    op(code, pre + '%s,%s; nop;' % (br, tgt) + nxt(2))
bcc(0xF0, 'beqz Z'); bcc(0xD0, 'bnez Z'); bcc(0xB0, 'bnez C'); bcc(0x90, 'beqz C')
bcc(0x30, 'bnez t0', pre='andi t0,Z,0x80;'); bcc(0x10, 'beqz t0', pre='andi t0,Z,0x80;')
bcc(0x70, 'bnez t0', '.Ltaken2', 'lbu t0,V_(IAPU);'); bcc(0x50, 'beqz t0', '.Ltaken2', 'lbu t0,V_(IAPU);')
op(0xFE, 'addiu Y,Y,-1; andi Y,Y,0xff; bnez Y,.Ltaken2; nop;' + nxt(2))
op(0x2E, 'lb v1,2(PC);' + GETZ + 'bne v0,A,.Ltaken3s; li v0,5;' + nxt(3))
op(0xDE, 'lb v1,2(PC);' + MODES['dpx'][1] + GETZ + 'bne v0,A,.Ltaken3s; li v0,6;' + nxt(3))
op(0x6E, 'lb t5,2(PC); move v1,a0;' + GETZ + 'addiu a0,v0,-1; andi a0,a0,0xff; move a1,v1; move v1,a0;' + SETZ + 'move t0,v1; bnez t0,.Ltaken3; move v1,t5;' + nxt(3))

assert len(OPS) + len(FALLBACK) == 256, [hex(c) for c in range(256) if c not in OPS and c not in FALLBACK]

SAVE = '''sw PC,PC_(IAPU); sb A,A_(IAPU); sb X,X_(IAPU); sb Y,Y_(IAPU); sb Z,Z_(IAPU); sb C,C_(IAPU);'''
LOAD = '''lw PC,PC_(IAPU); lbu A,A_(IAPU); lbu X,X_(IAPU); lbu Y,Y_(IAPU); lbu Z,Z_(IAPU); lbu C,C_(IAPU);'''

HEAD = '''
spc_asm_run:
.frame $sp,%(FRAME)d,$31
.cpload $25
addiu sp,sp,-FRAME_
sw gp,FGP_(sp); sw ra,FRA_(sp)
%(SS)s
lw IAPU,%%got(IAPU)(gp)
lw TAB,%%got(spc_asm_tab)(gp)
lw CYT,%%got(S9xAPUCycles)(gp)
lw t0,%%got(APU)(gp)
addiu G,a0,-SEG_
move ST,zero
sw zero,FIDLE_(sp)
lw v1,CYC_(t0)
lw RAM,RAM_(IAPU)
lw DP,DP_(IAPU)
%(LOAD)s
b .Lnextseg
ori K,zero,0xffbf

# ---- the instruction loop ----
.Lnext:
bgez REM,.Lsegend
.Ldisp:
lbu t0,0(PC)
addu t2,CYT,t0
sll t1,t0,1
addu t1,TAB,t1
lbu t2,0(t2)
lh t1,0(t1)
addu REM,REM,t2
addu t1,TAB,t1
jr t1
lbu a0,1(PC)

# ---- the segments: v1 = APU.Cycles, G = the segment ----
.Lsegend:
lw t0,FIDLE_(sp)
addu v1,REM,TGT
addiu v1,v1,1
bnez t0,.Lnextseg
sw zero,FIDLE_(sp)
.Lmark:
lhu t0,KIND_(G)
bnez t0,.Lkind
nop
.Lnextseg:
addiu G,G,SEG_
lhu t0,END_(G)
lbu t1,EXEC_(IAPU)
lw TGT,LAST_(G)
beq t0,ST,.Lmark
move ST,t0
beqz t1,.Lmark
subu REM,v1,TGT
b .Lnext
addiu REM,REM,-1
.Lkind:
addiu t0,t0,-2
beqz t0,.Lidle
lbu t1,EXEC_(IAPU)
bgtz t0,.Lexit
# HBLANK: spc_hblank_rebase(), spc_hblank_timers()
lw t0,%%got(Settings)(gp)
lw t0,HMAX_(t0)
subu v1,v1,t0
bnez t1,1f
lw a0,%%got(APU)(gp)
move v1,zero
1:
lbu t0,TEN_+2(a0)
beqz t0,3f
lw a1,ARG_(G)
lhu t0,TIM_+4(a0)
lhu t2,TGTT_+4(a0)
addiu t0,t0,4
andi t0,t0,0xffff
sltu t3,t0,t2
bnez t3,2f
li t4,1
lw t5,WC_(IAPU)
lbu v0,0xff(RAM)
1:
subu t0,t0,t2
andi t0,t0,0xffff
addiu v0,v0,1
sltu t3,t0,t2
beqz t3,1b
addiu t5,t5,1
andi v0,v0,0xf
sb v0,0xff(RAM)
sw t5,WC_(IAPU)
sb t4,EXEC_(IAPU)
2:
sh t0,TIM_+4(a0)
3:
beqz a1,.Lnextseg
%(T0)s
%(T1)s
b .Lnextseg
nop
# IDLE: cpuops.c's idle loop to arg = CPU.NextEvent; a do-while
.Lidle:
beqz t1,.Lnextseg
lw t0,ARG_(G)
li t2,1
sw t2,FIDLE_(sp)
addiu TGT,t0,-1
b .Ldisp
subu REM,v1,t0

.Lexit:
lw t0,%%got(APU)(gp)
sw v1,CYC_(t0)
%(SAVE)s
lw ra,FRA_(sp)
%(LS)s
jr ra
addiu sp,sp,FRAME_

# ---- taken branches: v1 = displacement ----
.Ltaken2:
lb v1,1(PC)
addiu PC,PC,-1
.Ltaken3:
subu t0,PC,RAM
addiu t0,t0,3
addu t0,t0,v1
andi t0,t0,0xffff
lw t1,TWO_(IAPU)
addu PC,RAM,t0
b .Lnext
addu REM,REM,t1
# the same, then APUShutdown(); v0 = the opcode's cycles
.Ltaken2s:
lb v1,1(PC)
li v0,2
addiu PC,PC,-1
.Ltaken3s:
subu t0,PC,RAM
addiu t0,t0,3
addu t0,t0,v1
lw t1,TWO_(IAPU)
andi t0,t0,0xffff
lw t2,WA1_(IAPU)
addu PC,RAM,t0
lw t3,WA2_(IAPU)
beq PC,t2,.Lshut
addu REM,REM,t1
bne PC,t3,.Lnext
nop
.Lshut:
lw t0,%%got(Settings)(gp)
lbu t0,SHUT_(t0)
beqz t0,.Lnext
lw t2,WC_(IAPU)
beqz t2,.Lshut0
sltiu t3,t2,2
bnez t3,1f
li t0,1
b .Lnext
sw t0,WC_(IAPU)
1:
b .Lnext
sw zero,WC_(IAPU)
.Lshut0:
lw t0,FIDLE_(sp)
bnez t0,.Lshutidle
lbu t0,EXEC_(IAPU)
beqz t0,.Lnext
sb zero,EXEC_(IAPU)
# the instruction that started at a1 stopped the SPC700
srl t1,t1,1
multu t1,v0
mflo t0
addu t1,t1,t1
addu t0,t0,t1
addu a1,REM,TGT
addiu a1,a1,1
b .Lstopped
subu a1,a1,t0
.Lshutidle:
b .Lnext
move REM,zero

# ---- a1 = the cycle at which the instruction that stopped the SPC700
# started: the target that ran it becomes the segment's last ----
.Lstopped:
%(CSAVE)s
lw t9,%%call16(spc_asm_stop)(gp)
jalr t9
move a0,G
lw gp,FGP_(sp)
%(CREST)s
ori K,zero,0xffbf
addu REM,REM,TGT
move TGT,v0
b .Lnext
subu REM,REM,TGT

# ---- opcodes in C ----
.Lfallback:
%(SAVE)s
sw G,FG_(sp); sw ST,FST_(sp)
lbu t1,0(PC)
addu t0,CYT,t1
lbu t0,0(t0)
addu v1,REM,TGT
addiu v1,v1,1
lbu t2,EXEC_(IAPU)
subu t0,v1,t0
sw t0,FA_(sp)
sw t2,FX_(sp)
lw t3,%%got(S9xApuOpcodes)(gp)
sll t1,t1,2
addu t3,t3,t1
lw t9,0(t3)
lw t0,%%got(APU)(gp)
jalr t9
sw v1,CYC_(t0)
lw gp,FGP_(sp)
lw G,FG_(sp)
lw ST,FST_(sp)
lw t0,%%got(APU)(gp)
lw v1,CYC_(t0)
ori K,zero,0xffbf
lw t0,FX_(sp)
%(LOAD)s
lw DP,DP_(IAPU)
subu REM,v1,TGT
addiu REM,REM,-1
lbu t2,EXEC_(IAPU)
xori t2,t2,1
and t0,t0,t2
beqz t0,.Lnext
lw t1,FIDLE_(sp)
bnez t1,.Lnext
lw a1,FA_(sp)
b .Lstopped
nop

# ---- the accessors' other cases.  "jr ra" returns to the access in line
# (t1 = its address), .Lret4 returns past it ----
.Lgetz:
beq DP,RAM,.Lgetr
nop
jr ra
nop
.Lget:
sltiu t0,a0,0xf0
beqz t0,.Lgetr
nop
jr ra
nop
.Lgetr:
addiu t2,a0,-0xf4
sltiu t3,t2,4
bnez t3,.Lgetport
lbu v0,0(t1)
sltiu t3,t2,9
bnez t3,.Lret4
addiu t3,t2,1
bltz t2,.Lgetlow
nop
sb zero,0(t1)
.Lgetport:
lw t0,WA1_(IAPU)
sw PC,WA1_(IAPU)
sw t0,WA2_(IAPU)
.Lret4:
addiu ra,ra,4
jr ra
nop
.Lgetlow:
bnez t3,.Lret4
nop
b .Lccall
lw t4,%%call16(S9xGetAPUDSP)(gp)

.Lsetz:
beq DP,RAM,.Lsetr
nop
jr ra
nop
.Lset:
sltiu t0,a1,0x100
beqz t0,.Lsetrom
sltiu t0,a1,0xf0
beqz t0,.Lsetr
nop
jr ra
nop
.Lsetr:
addiu t2,a1,-0xf4
bltz t2,.Lsetlow
sltiu t3,t2,4
bnez t3,.Lsetport
sltiu t3,t2,9
beqz t3,.Lret4
addiu t2,t2,-6
bltz t2,.Lsetplain
lw t0,%%got(APU)(gp)
sll t2,t2,1
addu t0,t0,t2
bnez a0,1f
move t3,a0
li t3,0x100
1:
sh t3,TGTT_(t0)
.Lsetplain:
jr ra
nop
.Lsetport:
lw t0,%%got(APU)(gp)
addu t0,t0,t2
b .Lret4
sb a0,OUT_(t0)
.Lsetlow:
addiu t3,t2,1
beqz t3,.Lccall
lw t4,%%call16(S9xSetAPUDSP)(gp)
addiu t3,t2,3
bnez t3,.Lsetplain
lw t4,%%call16(S9xSetAPUControl)(gp)
b .Lccall
nop
.Lsetrom:
lw t0,%%got(APU)(gp)
addu t2,t0,a1
subu t2,t2,K
lbu t3,SHOW_(t0)
sb a0,XRAM_-1(t2)
bnez t3,.Lret4
nop
jr ra
nop

# a C function (t4) with a0, back past the access; t9 is X
.Lccall:
sw ra,FRA2_(sp)
%(CSAVE)s
sw v1,FV1_(sp)
move t9,t4
jalr t9
sw t5,FT5_(sp)
lw gp,FGP_(sp)
%(CREST)s
lw v1,FV1_(sp)
lw t5,FT5_(sp)
lw ra,FRA2_(sp)
b .Lret4
ori K,zero,0xffbf

.Ltcall:
lbu v0,0(t0)
lbu v1,1(t0)
sll v1,v1,8
or v0,v0,v1
b .Lnext
addu PC,RAM,v0
'''

def timer(i):
    return """lbu t0,TEN_+%d(a0)
beqz t0,5f
lhu t0,TIM_+%d(a0)
lhu t2,TGTT_+%d(a0)
addiu t0,t0,1
andi t0,t0,0xffff
sltu t3,t0,t2
bnez t3,4f
lbu v0,%d(RAM)
lw t5,WC_(IAPU)
li t4,1
addiu v0,v0,1
andi v0,v0,0xf
sb v0,%d(RAM)
addiu t5,t5,1
sw t5,WC_(IAPU)
sb t4,EXEC_(IAPU)
move t0,zero
4: sh t0,TIM_+%d(a0)
5:""" % (i, 2 * i, 2 * i, 0xfd + i, 0xfd + i, 2 * i)

CREGS = (('X', 'FX_'), ('Y', 'FY_'), ('Z', 'FZ_'), ('C', 'FC_'), ('G', 'FG_'), ('ST', 'FST_'))
head = HEAD % dict(
    FRAME=O['FRAME_'], SAVE=SAVE, LOAD=LOAD, T0=timer(0), T1=timer(1),
    SS='; '.join('sw $%s,FS_+%d(sp)' % ('fp' if i == 8 else 's%d' % i, 4 * i) for i in range(9)),
    LS='; '.join('lw $%s,FS_+%d(sp)' % ('fp' if i == 8 else 's%d' % i, 4 * i) for i in range(9)),
    CSAVE='; '.join('sw %s,%s(sp)' % x for x in CREGS), CREST='; '.join('lw %s,%s(sp)' % x for x in CREGS))

def norm(t):
    t = re.sub(r'/\*.*?\*/', ' ', t, flags=re.S)
    return ' '.join(t.split())

def main():
    h = hashlib.sha256((norm(open(sys.argv[1]).read()) + norm(open(sys.argv[2]).read())).encode()).hexdigest()[:32]
    if h != SRC_HASH:
        sys.exit('gen_spc700.py: %s / %s changed (hash %s, written against %s): carry the change over to the generator, '
                 'run test/spcgen.sh, then set SRC_HASH' % (sys.argv[1], sys.argv[2], h, SRC_HASH))
    order = [int(c, 16) for c in ORDER]
    assert len(set(order)) == len(order)
    order = [c for c in order if c in OPS] + [c for c in sorted(OPS) if c not in order]
    o = ['/* GENERATED by cores/snes9x2005/gen/gen_spc700.py (Frog2000 0025): the',
         ' * SPC700 replay of spc_catchup.c in MIPS32 assembler.  Same licence as',
         ' * Snes9x 2005 (see ../copyright).  Do not edit. */',
         '#if defined(FROGOS_SPC_ASM) && defined(SPC_CATCHUP) && !defined(CPU_TRACE)',
         '\t.set\tnoreorder', '\t.set\tnoat', '\t.abicalls',
         '\t.section .text.spc_asm_run,"ax",@progbits', '\t.align\t5', '\t.globl\tspc_asm_run',
         '\t.type\tspc_asm_run, @function', '\t.ent\tspc_asm_run']
    body = asm(head)
    o += body
    # the table is data and the handlers after it are code: the symbol types tell objdump (test/audit-r2.sh)
    o += ['\t.align\t2', '\t.globl\tspc_asm_tab', '\t.type\tspc_asm_tab, @object', 'spc_asm_tab:']
    o += ['\t.half\t%s - spc_asm_tab' % ('.Lh_%02X' % c if c in OPS else '.Lfallback') for c in range(256)]
    o += ['\t.size\tspc_asm_tab, .-spc_asm_tab', '\t.type\tspc_asm_ops, @function', 'spc_asm_ops:']
    for c in order:
        o.append('.Lh_%02X:' % c)
        o += asm(OPS[c])
    o += ['\t.end\tspc_asm_run', '\t.size\tspc_asm_run, .-spc_asm_run', '#endif',
          '#if defined(__linux__) && defined(__ELF__)', '\t.section .note.GNU-stack,"",@progbits', '#endif']
    open(sys.argv[3], 'w').write('\n'.join(o) + '\n')

if __name__ == '__main__':
    main()
