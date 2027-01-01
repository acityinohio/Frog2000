#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""sm83_mips.py > sm83_mips.S: writes cpu_run() of fast.h, the processor of the Game Boy, in MIPS assembly.

Written from cpu.h and cpu_run.c of this folder (which name facts/cpu.md) and from fast.h.  test/sm83_mips.c compares
both, instruction by instruction and program by program.  No source of an emulator was read for it.

How it works:

- What counts on this console is a small path through the instruction cache: a line (4 instructions) that is not there
  costs as much as 100 instructions.  So the code of an operation byte is one line of a table, at sm83_table + 16 *
  byte (behind CB: 256 places further), and ends with a jump into some 75 lines that all of them share (shared()):
  reads, writes, sums, and the jump to the next instruction.  What is longer than 4 instructions goes on there, too
  (cut()).  Those lines and the table are 6 KiB, and a picture takes some 200 lines of them.  What is rare lies behind
  (rare()).
- A handler begins with PC behind its operation byte, and L > 0 was looked at.  It ends at next: there PC is at the
  next operation byte, and L is counted: "blez L,out".  next4, next8, nexti (a byte more), imm16 count some of it
  first.
- PC is an address of the console, PB what was added to the one of the Game Boy.  A jump, call or return looks up the
  page (jump).  JR stays in its page most of the time: then the upper 20 bits of its address are PP.
- A B C are 8 bits each, DE HL 16 bits.  That was cheapest in a count over 42 games: BC is mostly two counters, DE and
  HL are addresses.
- Flags.  ZF is 0 if and only if Z is set.  CF is C, 0 or 1.  N and H are asked for by DAA and PUSH AF only, so there
  is just what they can be computed from: NH is the number v that was subtracted (N = 1), or ~v of the one that was
  added (N = 0), and ZF has the low bits of the result: that gives H.  Numbers from 256 on mean H = 1.  One
  instruction at most for each sum: flags.
- SP is an address of the console, too, as long as it points to memory that can be read and written.  The next 128
  bytes around it are known to be the same piece: PUSH and POP look only whether they go over the end of these (bits 2
  to 6 of the address are 0 then: some others with them, which costs nothing but time).  SP = TAB says that it points
  to something else: it can be read from, and both find that it is at such an end; the number is in SPG.  Otherwise
  SPB is what was added, and SPW says where in fast.wr that comes from: so it is seen when a page changes (moved).
- Memory: fast.rd and fast.wr by the upper 4 bits of the address.  Where they are 0, FF80-FFFE is looked at, and the
  rest goes to fast_read() and fast_write() (rd_c, wr_c).  Behind these everything that they may have changed is
  looked up anew (back).
- Pieces.  CUT is what was taken away from L: L + CUT is the right number, always.  So "out" comes earlier, and has a
  reason to be there (over):
    * PC is in a page whose end is another than it seems (fast.edge, FF80-FFFE).  An instruction goes on by one byte
      in 4 clocks at most, so L is cut to what is left to the end.  PP is 0 then: each JR goes through jfar, which
      counts anew.
    * Loops that wait for something in memory (an interrupt will change it).  At the end of a piece, if the program is
      near one of the places where it was at the last two of them (sample), the registers are written down (note) and
      it goes on for some steps, one at a time, as long as they write nothing that is not there already (harmless).
      If it comes back to the same place with the same registers (round), it will do so until L is over: so many
      rounds are taken from L at once.  If nothing comes of it, the next pieces are longer.  A run that begins near
      the last such loop looks at once (start).
    * Loops that only count, DEC and JR NZ: these are found in the same way (delay).
- Loops that wait for a byte of fast_read() for which that has said how long it stays the same (fast.same): the last
  answer is kept (MA, MS, MV), and serves as long as it holds (known).  If the same instruction asks again, we look
  once whether it is in a simple loop: LD A,(n) or BIT n,(HL), then up to three instructions that change A and the
  flags only, then JR cc back to it (scan; the last two are kept in fast.own).  Then the rounds up to fast.same are
  taken from L at once.  Other loops are for "round", which knows about fast.same, too.
- DEC A, B or C and JR NZ back to it, in FF80-FFFE or over a page's end: all rounds at once (jrfar; the wait for the
  DMA).

COUNT=1 in the environment is for the test: then the code counts how often it came to each of its labels, and there are
128 bytes for each operation byte.  -v: says where a load is waited for.
"""
import os
import re
import sys

COUNT = os.environ.get('COUNT') == '1'
SHIFT = 7 if COUNT else 4                       # 1 << SHIFT bytes for an operation byte
PLACE = 4                                       # instructions, at most

# ---------------------------------------------------------------- numbers

OFF = {}
# fast_t
OFF.update(LEFT=0, SAME=8, STOPPED=12, MOVED=13, RD=16, WR=80, CODE=144, EDGE=208, SEEN=272, SEEN2=276, WAIT=280,
           LOOP=284, V_PC=288, V_T=292, V_PC2=296, V_T2=300)
# gb, from &gb.high[0x100] on; fast.h checks them
CPU = 0xa0
GB = 0xc100
OFF.update(HIGH=-256, F=CPU, RA=CPU + 1, RC=CPU + 2, RB=CPU + 3, RDE=CPU + 4, RHL=CPU + 6, RSP=CPU + 8, RPC=CPU + 10,
           IME=CPU + 12, EI=CPU + 13, HALTED=CPU + 14)
HALT_NEW, HALT_LOCKED = 1, 6
# the stack: 16 bytes for whom we call, these words, the registers of the caller
#   CUT, SPB, SPG, SPW: see above.  STEPS: so many more in this look for a loop.  MA, MS, MV: address, fast.same and
#   byte of the last fast_read(); ML, M_PC: L and PC of whoever asked for it last.  P_*: what note writes down, P_SAME
#   the highest fast.same since then.  S_*: what has to outlast a call
STACK = '''CUT STEPS P_PC P_SAME MA MS MV ML M_PC S_RA S_PP S_ZF S_CF S_NH S_GB S_TAB SPB SPG SPW S_RA2 S_V S_TO S_LEN
    P_A P_B P_C P_DE P_HL P_SP P_ZF P_CF P_NH P_L'''.split()
OFF.update({n: 16 + 4 * i for i, n in enumerate(STACK)})
SAVED = ['$16', '$17', '$18', '$19', '$20', '$21', '$22', '$23', '$30', '$31']
SAVES = 16 + 4 * len(STACK)
FRAME = (SAVES + 4 * len(SAVED) + 7) & ~7

NEAR = 64                                       # bytes: see sample
WAIT_FIRST, WAIT_MOST = 1024, 8192              # clocks: pieces between two looks for a loop that waits
STEPS = 64                                      # instructions of such a loop
QUIET = 28                                      # clocks: a loop that waits for less is not looked for
H_ON = 0x1000                                   # in NH: H = 1

REGS = [
    ('PC', 16, 'the next byte, as an address in our memory'),
    ('PB', 17, 'what was added to the address of the Game Boy'),
    ('A', 18, '8 bits, also B and C'),
    ('B', 19, ''), ('C', 20, ''),
    ('DE', 21, '16 bits, also HL'), ('HL', 22, ''),
    ('SP', 23, 'as an address in our memory, or TAB'),
    ('FP', 30, 'fast'),
    ('L', 8, 'clocks that are left: these and the following are C\'s to change'),
    ('ZF', 9, '0: Z'),
    ('CF', 10, 'C'),
    ('NH', 11, 'N and H: see sm83_mips.py'),
    ('TAB', 12, 'sm83_table'),
    ('GB', 13, '&gb.high[0x100]'),
    ('PP', 14, 'PC >> 12; 0: see "pieces"'),
    ('TCB', 24, 'sm83_cb'),
    ('op', 3, 'the next operation byte; this and the following are free in each handler'),
    ('t', 1, ''), ('v0', 2, ''), ('a0', 4, ''), ('a1', 5, ''), ('v1', 6, ''), ('v2', 7, ''), ('x', 15, ''),
    ('y', 25, 'and whom we call'),
    ('sp', 29, ''), ('ra', 31, ''), ('zero', 0, '')]

# ---------------------------------------------------------------- text

out = []
slot = False                    # is the next instruction in a delay slot?
loaded = None                   # the register that the instruction before has loaded
places = []                     # COUNT=1: the labels.  The counting takes k0 and k1, which are free in qemu only
name = ''
waits = []                      # where a load is used at once: one clock lost

def raw(s):
    out.append(s)
def split(text):
    for line in text.split('\n'):
        line, _, note = line.partition('#')
        for one in line.split(';'):
            yield one.strip(), note.strip()
            note = ''
def code(text):
    """Instructions, one a line or with ; between them.  "name:" is a label, # a comment, @name a number of OFF"""
    global slot, name, loaded
    for line, note in split(text):
        note = '\t/* %s */' % note if note else ''
        if not line:
            if note:
                out.append(note.strip())
        elif line.endswith(':'):
            assert not slot, 'a label in a delay slot: ' + line
            out.append(line + note)
            loaded = None
            name = name if line[0].isdigit() else line[:-1]
            if COUNT and name not in ('cpu_run', 'sm83_looks'):
                at = 'sm83_counts+%d' % (4 * len(places))
                places.append(name + ' ' + line if line[0].isdigit() else name)
                out.extend(['\tlui $26,%%hi(%s)' % at, '\tlw $27,%%lo(%s)($26)' % at,
                            '\taddiu $27,$27,1', '\tsw $27,%%lo(%s)($26)' % at])
        else:
            jumps = re.match(r'(b\w*|j\w*)\s', line)
            assert not (slot and jumps), 'a jump in a delay slot: ' + line
            what, _, args = line.partition(' ')
            args = re.findall(r'\$?\w+', re.sub(r'@\w+', '', args))
            uses = args if jumps or what in ('sw', 'sb', 'sh', 'divu') else args[1:]
            if loaded in uses and loaded != 'zero':
                waits.append((name, line))
            loaded = args[0] if what in ('lw', 'lbu', 'lb', 'lhu') else None
            slot = bool(jumps)
            line = re.sub(r'@(\w+)([+-]\w+)?', lambda m: str(OFF[m.group(1)] + int(m.group(2) or '0', 0)), line)
            out.append('\t' + line + note)
def count(text):
    return sum(1 for line, _ in split(text) if line and not line.endswith(':'))

# ---------------------------------------------------------------- pieces of handlers

R8 = ['B', 'C', 'D', 'E', 'H', 'L', None, 'A']  # L is the lower half of HL here
PAIR = dict(D='DE', E='DE', H='HL', L='HL')
def copy(r, to):
    """one instruction: r, 8 bits, to this register"""
    if r in 'ABC':
        return 'move %s,%s' % (to, r)
    return ('srl %s,%s,8' if r in 'DH' else 'andi %s,%s,255') % (to, PAIR[r])
def join(*parts):
    return '; '.join(p for p in parts if p)
def end(work, to):
    """work, and then there: its last instruction is in the slot of the jump"""
    first, _, last = ('; ' + work).rpartition('; ')
    return join(first[2:], 'b ' + to, last or 'nop')

AND, OR = 'li NH,%d' % ~H_ON, 'li NH,-1'        # N = 0; H = 1, H = 0
ALU = ['add', 'adc', 'sub', 'sbc', 'and', 'xor', 'or', 'cp']
SHIFTS = ['rlc', 'rrc', 'rl', 'rr', 'sla', 'sra', 'swap', 'srl']

def ld(r, s):
    """LD r,s: the work"""
    if r == s:
        return ''
    if r in 'ABC':
        return copy(s, r)
    p = PAIR[r]
    clear = 'andi %s,%s,%s' % (p, p, '255' if r in 'DH' else '0xff00')
    if r in 'DH':
        if s in 'ABC':
            return '%s; sll t,%s,8; or %s,%s,t' % (clear, s, p, p)
        if s in 'DH':
            return '%s; andi t,%s,0xff00; or %s,%s,t' % (clear, PAIR[s], p, p)
        if PAIR[s] == p:
            return '%s; sll t,%s,8; or %s,%s,t' % (clear, p, p, p)
        return 'andi t,%s,255; %s; sll t,t,8; or %s,%s,t' % (PAIR[s], clear, p, p)
    if s in 'ABC':
        return '%s; or %s,%s,%s' % (clear, p, p, s)
    return '%s; %s; or %s,%s,t' % (copy(s, 't'), clear, p, p)
def put(r):
    """v0, 8 bits, to r: the work"""
    if r in 'ABC':
        return 'move %s,v0' % r
    p = PAIR[r]
    if r in 'DH':
        return 'andi %s,%s,255; sll v0,v0,8; or %s,%s,v0' % (p, p, p, p)
    return 'andi %s,%s,0xff00; or %s,%s,v0' % (p, p, p, p)
def step(r, by):
    """INC and DEC of 8 bits"""
    to = 'inc4' if by > 0 else 'dec4'
    if r in 'ABC':
        return end('addiu t,%s,1; andi %s,t,255; xori ZF,t,256' % (r, r), to) if by > 0 else \
               end('addiu ZF,%s,-1; andi %s,ZF,255; %s' % (r, r, 'li NH,1'), 'next4')
    p = PAIR[r]
    if r in 'DH':
        return end('addiu %s,%s,%d; andi %s,%s,0xffff; srl ZF,%s,8' % (p, p, by * 256, p, p, p), to)
    return end('addiu t,%s,%d; andi %s,%s,0xff00; andi ZF,t,255; or %s,%s,ZF' % (p, by, p, p, p, p), to)

# ---------------------------------------------------------------- the 256

def make_main():
    m = {0x00: 'b next4; nop'}
    for op in range(0x40, 0x80):                        # LD r,s
        r, s = R8[op >> 3 & 7], R8[op & 7]
        if op == 0x76:
            continue
        if r is None:
            m[op] = end('move a0,HL', 'wrA') if s == 'A' else end(copy(s, 'a1'), 'wrHL')
        elif s is None:
            m[op] = end('move a0,HL', 'rdA') if r == 'A' else 'bal rdHL; addiu L,L,-4; ' + end(put(r), 'next4')
        else:
            m[op] = end(ld(r, s), 'next4')
    for op in range(0x80, 0xc0):                        # sums
        k, s = ALU[op >> 3 & 7], R8[op & 7]
        m[op] = 'bal rdHL; addiu L,L,-4; b m_%s; move NH,v0' % k if s is None else end(copy(s, 'NH'), 'm_' + k)
    m[0xa7] = m[0xb7] = 'move ZF,A; move CF,zero; b next4; ' + OR
    m[0xa7] = m[0xa7].replace(OR, AND)
    m[0xaf] = 'move A,zero; move CF,zero; b m_zero; move ZF,zero'
    for y in range(8):
        m[0xc6 + 8 * y] = 'lbu NH,0(PC); addiu PC,PC,1; b m_%s; addiu L,L,-4' % ALU[y]
    for y in range(8):                                  # INC DEC LD r,n
        r = R8[y]
        if r is None:
            continue
        m[8 * y + 4] = step(r, 1)
        m[8 * y + 5] = step(r, -1)
        m[8 * y + 6] = 'b nexti; lbu %s,0(PC)' % r if r in 'ABC' else end('lbu v0,0(PC); ' + put(r), 'nexti')
    m[0x34] = 'li NH,-2; b inc_hl; li v1,1'
    m[0x35] = 'li NH,1; b inc_hl; li v1,-1'
    m[0x36] = 'lbu a1,0(PC); addiu PC,PC,1; b wrHL; addiu L,L,-4'
    # 16 bits
    m[0x01] = 'lbu C,0(PC); b imm16; lbu B,1(PC)'
    m[0x03] = 'addiu C,C,1; srl t,C,8; addu B,B,t; andi C,C,255; b next8; andi B,B,255'
    m[0x0b] = 'addiu C,C,-1; sra t,C,8; addu B,B,t; andi C,C,255; b next8; andi B,B,255'
    m[0x09] = 'sll a1,B,8; b add16; or a1,a1,C'
    m[0x02] = 'sll a0,B,8; b wrA; or a0,a0,C'
    m[0x0a] = 'sll a0,B,8; b rdA; or a0,a0,C'
    m[0xc5] = 'sll v1,B,8; b push; or v1,v1,C'
    m[0xc1] = 'bal pop; addiu v1,SP,2; andi C,v0,255; b next; srl B,v0,8'
    for r, op in (('DE', 0x10), ('HL', 0x20)):
        m[op + 1] = 'lwr %s,0(PC); lwl %s,3(PC); b imm16; andi %s,%s,0xffff' % (r, r, r, r)
        m[op + 3] = 'addiu %s,%s,1; b next8; andi %s,%s,0xffff' % (r, r, r, r)
        m[op + 11] = 'addiu %s,%s,-1; b next8; andi %s,%s,0xffff' % (r, r, r, r)
        m[op + 9] = 'b add16; move a1,' + r
        m[op + 0xc5] = 'b push; move v1,' + r
        m[op + 0xc1] = 'bal pop; addiu v1,SP,2; b next; move %s,v0' % r
    m[0x12] = 'b wrA; move a0,DE'
    m[0x1a] = 'b rdA; move a0,DE'
    for op, by in ((0x22, 1), (0x32, -1)):
        m[op] = 'move a0,HL; addiu HL,HL,%d; b wrA; andi HL,HL,0xffff' % by
        m[op + 8] = 'move a0,HL; addiu HL,HL,%d; b rdA; andi HL,HL,0xffff' % by
    # SP
    m[0x31] = 'lwr v0,0(PC); lwl v0,3(PC); b to_sp; addiu PC,PC,2'
    m[0x33] = 'b inc_sp; li v1,1'
    m[0x3b] = 'b inc_sp; li v1,-1'
    m[0x39] = 'bal guest_sp; nop; b add16; move a1,a0'
    m[0x08] = 'lwr v0,0(PC); lwl v0,3(PC); b sp_to; addiu PC,PC,2'
    m[0xf9] = 'bal new_sp; move a0,HL; b next8; nop'
    m[0xe8] = 'lb v1,0(PC); bal sp_plus; addiu PC,PC,1; bal new_sp; addiu L,L,-12; b next4; nop'
    m[0xf8] = 'lb v1,0(PC); bal sp_plus; addiu PC,PC,1; addiu L,L,-8; b next4; move HL,a0'
    # A and flags
    m[0xf5] = 'bal flags; nop; sll v1,A,8; b push; or v1,v1,v0'
    m[0xf1] = 'bal pop; addiu v1,SP,2; b pop_af; srl A,v0,8'
    m[0x07] = 'srl CF,A,7; sll A,A,1; b rot_a; or A,A,CF'
    m[0x0f] = 'sll t,A,8; or t,t,A; andi CF,A,1; b rot_a; srl A,t,1'
    m[0x17] = 'sll A,A,1; or A,A,CF; b rot_a; srl CF,A,8'
    m[0x1f] = 'sll t,CF,8; or t,t,A; andi CF,A,1; b rot_a; srl A,t,1'
    m[0x27] = 'b daa; nop'
    m[0x2f] = 'xori A,A,255; b next4; li NH,%d' % H_ON
    m[0x37] = 'li CF,1; b next4; ' + OR
    m[0x3f] = 'xori CF,CF,1; b next4; ' + OR
    # jumps
    m[0x18] = 'b jr; lb v0,0(PC)'
    when = ['bnez ZF,%s', 'beqz ZF,%s', 'beqz CF,%s', 'bnez CF,%s']
    for y in range(4):
        m[0x20 + 8 * y] = '%s; lb v0,0(PC); b next8; addiu PC,PC,1' % (when[y] % 'jr')
        m[0xc2 + 8 * y] = '%s; nop; b imm16; nop' % (when[y] % 'op_c3')
        m[0xc4 + 8 * y] = '%s; nop; b imm16; nop' % (when[y] % 'op_cd')
        m[0xc0 + 8 * y] = '%s; addiu L,L,-4; b next4; nop' % (when[y] % 'op_c9')
    for y in range(8):
        m[0xc7 + 8 * y] = 'li v0,%d; b rst; andi t,SP,0x7c' % (8 * y)
    m[0xc3] = 'lwr v0,0(PC); lwl v0,3(PC); b jump; addiu L,L,-16'
    m[0xcd] = 'lwr v0,0(PC); lwl v0,3(PC); b call; andi t,SP,0x7c'
    m[0xc9] = 'addiu v1,SP,2; lwr v0,0(SP); b ret; andi t,v1,0x7c'
    m[0xe9] = 'move v0,HL; b jump; addiu L,L,-4'
    m[0xd9] = 'bal pop; addiu v1,SP,2; b reti; li t,1'
    # memory at an address that the program has
    m[0xea] = 'lwr a0,0(PC); lwl a0,3(PC); addiu PC,PC,2; addiu L,L,-8; b wrA; andi a0,a0,0xffff'
    m[0xfa] = 'lwr a0,0(PC); lwl a0,3(PC); addiu PC,PC,2; addiu L,L,-8; b rdA; andi a0,a0,0xffff'
    m[0xe0] = 'lb v0,0(PC); addiu PC,PC,1; b high_wr; addiu t,v0,1'
    m[0xf0] = 'lb v0,0(PC); addiu PC,PC,1; b high_rd; addiu t,v0,1'
    m[0xe2] = 'sll v0,C,24; sra v0,v0,24; addiu L,L,4; b high_wr; addiu t,v0,1'
    m[0xf2] = 'sll v0,C,24; sra v0,v0,24; addiu L,L,4; b high_rd; addiu t,v0,1'
    # the rest
    m[0xf3] = 'b next4; sb zero,@IME(GB)'
    m[0xfb] = 'b ei; li t,1'
    m[0x76] = 'li t,%d; sb t,@HALTED(GB); b leave_x; addiu L,L,-4' % HALT_NEW
    m[0x10] = 'li t,1; sb t,@STOPPED(FP); b leave_x; addiu L,L,-4'
    m[0xcb] = 'lbu t,0(PC); addiu PC,PC,1; sll t,t,%d; addu t,t,TCB; jr t; addiu L,L,-4' % SHIFT
    for op in range(256):
        m.setdefault(op, 'b locked; nop')
    return m

# ---------------------------------------------------------------- behind CB.  4 clocks are counted

def make_cb():
    m = {}
    for op in range(256):
        y, r = op >> 3 & 7, R8[op & 7]
        bit = 1 << y
        if op < 0x40:
            k = SHIFTS[y]
            if r is None:
                m[op] = 'bal rmw_in; nop; bal s_%s; nop; b rmw_out; nop' % k
            elif r in 'ABC':
                m[op] = 'bal s_%s; move v0,%s; b next4; move %s,v0' % (k, r, r)
            else:
                m[op] = 'bal s_%s; %s; b put_%s; nop' % (k, copy(r, 'v0'), r)
        elif op < 0x80:
            if r is None:
                m[op] = 'bal rdHL; addiu L,L,-4; b bit_hl; andi ZF,v0,%d' % bit
            else:
                m[op] = 'andi ZF,%s,%d; b next4; %s' % (PAIR.get(r, r), bit << 8 if r in 'DH' else bit, AND)
        else:
            on = op >= 0xc0
            if r is None:
                m[op] = 'bal rmw_in; nop; b rmw_out; %s v0,v0,%d' % ('ori' if on else 'andi', bit if on else 255 - bit)
            else:
                v, p = bit << 8 if r in 'DH' else bit, PAIR.get(r, r)
                work = ('ori', v) if on else ('andi', (255 if r == p else 65535) - v)
                m[op] = 'b next4; %s %s,%s,%d' % (work[0], p, p, work[1])
    return m
def shift(k):
    """v0, 8 bits; the carry; also changes t"""
    return {
        'rlc': 'srl CF,v0,7; sll v0,v0,1; or v0,v0,CF; andi v0,v0,255',
        'rrc': 'andi CF,v0,1; sll t,v0,8; or v0,v0,t; srl v0,v0,1; andi v0,v0,255',
        'rl': 'sll v0,v0,1; or v0,v0,CF; srl CF,v0,8; andi v0,v0,255',
        'rr': 'sll t,CF,8; or v0,v0,t; andi CF,v0,1; srl v0,v0,1',
        'sla': 'sll v0,v0,1; srl CF,v0,8; andi v0,v0,255',
        'sra': 'andi CF,v0,1; andi t,v0,0x80; srl v0,v0,1; or v0,v0,t',
        'swap': 'sll t,v0,4; srl v0,v0,4; or v0,v0,t; andi v0,v0,255; move CF,zero',
        'srl': 'andi CF,v0,1; srl v0,v0,1',
    }[k]

# ---------------------------------------------------------------- what many use, near the table

GO = 'lbu op,0(PC); blez L,out; sll op,op,%d; addu op,op,TAB; jr op; addiu PC,PC,1' % SHIFT
def shared():
    """a list of texts, each begins with a label.  None: here begins a line of the cache"""
    return [None, """
        imm16:                                  # 12 clocks, and 2 bytes more
        addiu PC,PC,2
        b next
        addiu L,L,-12
        nexti:                                  # 8 clocks, and a byte more
        addiu PC,PC,1
        next8:
        addiu L,L,-4
        next4:
        addiu L,L,-4
        next:                                   # the next instruction.  L is counted, PC points to it
        """ + GO, """
        jr:                                     # JR, v0: how far
        addiu PC,PC,1
        addu PC,PC,v0
        srl t,PC,12
        bne t,PP,jrfar
        addiu L,L,-12
        """ + GO, """
        rdA:                                    # A <- (a0), 8 clocks
        srl t,a0,10
        andi t,t,0x3c
        addu t,t,FP
        lw t,@RD(t)
        addiu L,L,-8
        beqz t,rdA_far
        addu t,t,a0
        lbu A,0(t)
        """ + GO, """
        wrA:                                    # A -> (a0), 8 clocks
        srl t,a0,10
        andi t,t,0x3c
        addu t,t,FP
        lw t,@WR(t)
        addiu L,L,-8
        beqz t,wrA_far
        addu t,t,a0
        sb A,0(t)
        """ + GO, """
        call:                                   # CALL v0; t: does SP leave its 128 bytes?
        beqz t,call_far
        subu v1,PC,PB
        addiu v1,v1,2
        call2:
        srl t,v1,8
        sb t,-1(SP)
        sb v1,-2(SP)
        addiu SP,SP,-2
        addiu L,L,-24
        jump:                                   # to v0: its upper half can be anything.  L is counted
        srl t,v0,10
        andi t,t,0x3c
        addu t,t,FP
        lw PB,@CODE(t)
        andi v0,v0,0xffff
        beqz PB,jfar
        addu PC,PB,v0
        lbu op,0(PC)
        blez L,out
        srl PP,PC,12
        sll op,op,%d
        addu op,op,TAB
        jr op
        addiu PC,PC,1""" % SHIFT, """
        ret:
        beqz t,ret_far
        lwl v0,3(SP)
        addiu L,L,-16
        b jump
        move SP,v1""", """
        rdHL:                                   # v0 <- (HL)
        srl t,HL,10
        andi t,t,0x3c
        addu t,t,FP
        lw t,@RD(t)
        beqz t,rdHL_far
        addu t,t,HL
        jr ra
        lbu v0,0(t)""", """
        wrHL:                                   # a1 -> (HL), 8 clocks
        srl t,HL,10
        andi t,t,0x3c
        addu t,t,FP
        lw t,@WR(t)
        beqz t,wrHL_far
        addu t,t,HL
        b next8
        sb a1,0(t)""", """
        high_rd:                                # LDH A,(n): n is 80 to FE
        bgez t,high_rd_far
        addu v1,v0,GB
        lbu A,0(v1)
        b next
        addiu L,L,-12""", """
        high_wr:
        bgez t,high_wr_far
        addu v1,v0,GB
        sb A,0(v1)
        b next
        addiu L,L,-12""", """
        inc4:
        b next4
        li NH,-2
        dec4:
        b next4
        li NH,1""", """
        m_cp:                                   # A and NH, 4 clocks
        sltu CF,A,NH
        b next4
        subu ZF,A,NH""", """
        m_and:
        and A,A,NH
        move CF,zero
        move ZF,A
        b next4
        %s""" % AND, """
        m_or:
        or A,A,NH
        move CF,zero
        move ZF,A
        m_zero:
        b next4
        %s
        m_xor:
        xor A,A,NH
        move CF,zero
        b m_zero
        move ZF,A""" % OR, """
        m_add:
        addu t,A,NH
        nor NH,NH,zero
        srl CF,t,8
        andi A,t,255
        b next4
        move ZF,A""", """
        m_sub:
        sltu CF,A,NH
        subu ZF,A,NH
        b next4
        andi A,ZF,255""", """
        push:                                   # v1
        andi t,SP,0x7c
        beqz t,push_far
        srl t,v1,8
        sb t,-1(SP)
        sb v1,-2(SP)
        addiu SP,SP,-2
        b next
        addiu L,L,-16""", """
        pop:                                    # -> v0; v1: SP + 2.  12 clocks
        andi t,v1,0x7c
        beqz t,popped
        lwr v0,0(SP)
        lwl v0,3(SP)
        addiu L,L,-12
        move SP,v1
        jr ra
        andi v0,v0,0xffff""", """
        add16:                                  # HL + a1
        addu t,HL,a1
        xor a0,HL,a1
        xor a0,a0,t
        andi a0,a0,0x1000
        nor NH,a0,zero
        srl CF,t,16
        b next8
        andi HL,t,0xffff""", """
        inc_hl:                                 # INC (HL), DEC (HL): v1
        srl t,HL,10
        andi t,t,0x3c
        addu t,t,FP
        lw t,@WR(t)
        beqz t,inc_hl_far
        addu t,t,HL
        lbu v0,0(t)
        addiu L,L,-12
        addu v0,v0,v1
        sb v0,0(t)
        b next
        andi ZF,v0,255"""] + ['s_%s:; %s; %s; jr ra; move ZF,v0' % (k, shift(k), OR) for k in SHIFTS] + \
        ['put_%s:; %s' % (r, end(put(r), 'next4')) for r in 'DEHL'] + ["""
        bit_hl:
        b next4
        %s""" % AND, """
        rmw_in:                                 # (HL) -> v0; x: where it lies, or 0
        srl t,HL,10
        andi t,t,0x3c
        addu t,t,FP
        lw x,@WR(t)
        beqz x,rmw_in_far
        addu x,x,HL
        jr ra
        lbu v0,0(x)
        rmw_out:
        beqz x,rmw_out_far
        nop
        sb v0,0(x)
        b next
        addiu L,L,-12""", """
        rot_a:
        andi A,A,255
        li ZF,1
        b next4
        %s""" % OR, """
        rst:                                    # to v0
        beqz t,rst_far
        subu v1,PC,PB
        b call2
        addiu L,L,8""", """
        m_adc:
        addu t,NH,CF
        xor a0,A,NH
        addu A,A,t
        xor a0,a0,A
        srl CF,A,8
        andi A,A,255
        andi a0,a0,16
        sll a0,a0,8
        nor NH,a0,zero
        b next4
        move ZF,A
        m_sbc:
        addu t,NH,CF
        xor a0,A,NH
        subu A,A,t
        xor a0,a0,A
        srl CF,A,31
        andi A,A,255
        andi a0,a0,16
        sll NH,a0,8
        b next4
        move ZF,A"""]

# ---------------------------------------------------------------- the rest, far away

TCB_TAB = 'addiu TCB,TAB,%d' % (256 << SHIFT) if not COUNT else 'addiu TCB,TAB,16384; addiu TCB,TCB,16384'
LOOKS = '; '.join(['addiu t,t,(sm83_looks-sm83_table)/4'] * 4 if COUNT else ['addiu t,t,sm83_looks-sm83_table'])

def rare():
    code("""
        # ---- the end: nothing left of L, or a piece is over
        leave_x:
        lw t,@CUT(sp)
        b leave
        addu L,L,t
        out:
        lw t,@CUT(sp)
        nop
        bnez t,over
        addu L,L,t
        leave:                                  # back to C
        subu v0,PC,PB
        leave_v0:
        sw L,@LEFT(FP)
        lw t,@SPB(sp)
        sh v0,@RPC(GB)
        bne SP,TAB,1f
        subu a0,SP,t
        lw a0,@SPG(sp)
        1:
        sb A,@RA(GB)
        sb B,@RB(GB)
        sb C,@RC(GB)
        sh DE,@RDE(GB)
        sh HL,@RHL(GB)
        bal flags
        sh a0,@RSP(GB)
        sb v0,@F(GB)
        %(restore)s
        jr ra
        addiu sp,sp,@FRAME

        # ---- F -> v0; also changes t, a1, v1
        flags:
        sra t,NH,31                             # N = 0: -1
        xor v1,NH,t                             # what was added or subtracted
        addu a1,ZF,NH
        subu a1,a1,t                            # the number before, its low bits
        xor a1,a1,ZF
        xor a1,a1,v1                            # bit 4: what went there from bit 3
        sll a1,a1,1
        srl v1,v1,7                             # or H_ON
        or a1,a1,v1
        andi v0,a1,0x20
        sltiu a1,ZF,1
        sll a1,a1,7
        or v0,v0,a1
        sll a1,CF,4
        or v0,v0,a1
        andi t,t,0x40
        xori t,t,0x40
        jr ra
        or v0,v0,t

        over:                                   # a piece is over
        blez L,leave
        sw zero,@CUT(sp)
        beqz PP,again                           # the page is to be looked up
        lw v0,@STEPS(sp)
        beqz v0,sample
        lw t,@P_PC(sp)
        # one more step was done.  Is it there again?
        beq t,PC,round
        addiu v0,v0,-1
        beqz v0,nothing
        sw v0,@STEPS(sp)
        b harmless
        nop
        round:
        lw t,@P_A(sp)
        lw v0,@P_B(sp)
        bne t,A,note
        lw t,@P_C(sp)
        bne v0,B,note
        lw v0,@P_DE(sp)
        bne t,C,note
        lw t,@P_HL(sp)
        bne v0,DE,note
        lw v0,@P_SP(sp)
        bne t,HL,note
        lw t,@P_ZF(sp)
        bne v0,SP,note
        lw v0,@P_CF(sp)
        bne t,ZF,note
        lw t,@P_NH(sp)
        bne v0,CF,note
        lw v0,@P_L(sp)
        bne t,NH,note
        # Yes, and nothing is another than before: so many rounds go by as begin before L is over, or as long as the
        # bytes of fast_read() stay the same
        lw t,@P_SAME(sp)
        subu v0,v0,L
        slti a0,t,1
        movn t,a0,a0                            # 1, if it is less
        subu t,L,t
        bltz t,nothing
        nop
        divu zero,t,v0
        mflo t
        mul t,t,v0
        b found
        subu L,L,t

        sample:                                 # near one of the last two places where we looked?
        lw t,@SEEN(FP)
        lw v0,@SEEN2(FP)
        subu a0,PC,PB
        sw a0,@SEEN(FP)
        sw t,@SEEN2(FP)
        subu t,a0,t
        addiu t,t,@NEAR
        sltiu t,t,2*@NEAR
        bnez t,watch
        subu v0,a0,v0
        addiu v0,v0,@NEAR
        sltiu v0,v0,2*@NEAR
        beqz v0,piece
        nop
        watch:
        li v0,@STEPS_N
        sw v0,@STEPS(sp)
        note:                                   # the registers are written down
        sw PC,@P_PC(sp)
        sw A,@P_A(sp)
        sw B,@P_B(sp)
        sw C,@P_C(sp)
        sw DE,@P_DE(sp)
        sw HL,@P_HL(sp)
        sw SP,@P_SP(sp)
        sw ZF,@P_ZF(sp)
        sw CF,@P_CF(sp)
        sw NH,@P_NH(sp)
        sw L,@P_L(sp)
        li t,1
        sw t,@P_SAME(sp)
        harmless:                               # does the next one change nothing but registers?
        lbu v0,0(PC)
        nop
        addu t,TAB,v0
        lb t,@KIND(t)
        nop
        bgez t,maybe
        sll t,t,3
        alone:                                  # one instruction, then here again
        addiu t,L,-1
        sw t,@CUT(sp)
        b next
        li L,1

        maybe:                                  # only if the byte lies there already.  t: 8 * class, v0: the operation
        %(looks)s
        addu t,t,TAB
        jr t
        lbu a0,1(PC)
        sm83_looks:
        b nothing                               # 0: no
        nop
        b nothing
        nop
        b look_sp                               # 2: POP and RET
        nop
        b look_push                             # 3: PUSH BC
        sll v1,B,8
        b look_word                             # 4, 5
        move v1,DE
        b look_word
        move v1,HL
        b look_af                               # 6
        nop
        b look_call                             # 7, 8: CALL, RST
        li v1,3
        b look_call
        li v1,1
        b look_a                                # 9: LD (HL),A, also with HL+ and HL-
        move a0,HL
        b look_a                                # 10: LD (DE),A
        move a0,DE
        b look_nn                               # 11: LD (nn),A
        lbu v1,2(PC)
        b look_a                                # 12: LDH (n),A
        ori a0,a0,0xff00
        b delay                                 # 13: JR NZ
        lbu v1,-1(PC)
        b look_bc                               # 14: LD (BC),A
        sll a0,B,8
        b look_a                                # 15: LDH (C),A
        ori a0,C,0xff00
        b nothing
        nop
        b nothing
        nop
        b nothing
        nop
        b nothing
        nop
        b look_cb                               # 20
        andi v1,a0,7
        look_cb:                                # not the shifts of (HL); RES, SET only if the bit is so already
        addiu v1,v1,-6
        bnez v1,alone
        srl v1,a0,6
        beqz v1,nothing
        addiu v1,v1,-1
        beqz v1,alone
        addiu v1,v1,-1                          # RES: 0, SET: 1
        srl t,HL,10
        andi t,t,0x3c
        addu t,t,FP
        lw t,@WR(t)
        srl a0,a0,3
        beqz t,nothing
        addu t,t,HL
        lbu t,0(t)
        andi a0,a0,7
        srlv t,t,a0
        andi t,t,1
        beq t,v1,alone
        nop
        b nothing
        nop
        look_sp:                                # what fast_read() gives is not for this
        bne SP,TAB,alone
        nop
        b nothing
        nop
        look_bc:
        b look_a
        or a0,a0,C
        look_nn:
        sll v1,v1,8
        or a0,a0,v1
        look_a:                                 # A to a0?
        srl t,a0,10
        andi t,t,0x3c
        addu t,t,FP
        lw t,@WR(t)
        xori a1,a0,0xff80
        bnez t,1f
        addu t,t,a0
        sltiu a1,a1,0x7f
        beqz a1,nothing
        andi t,a0,255
        addu t,t,GB
        addiu t,t,-256
        1:
        lbu t,0(t)
        nop
        beq t,A,alone
        nop
        b nothing
        nop
        look_af:
        bal flags
        nop
        sll v1,A,8
        b look_word
        or v1,v1,v0
        look_call:
        subu t,PC,PB
        b look_word
        addu v1,v1,t
        look_push:
        or v1,v1,C
        look_word:                              # v1 to where SP points?
        beq SP,TAB,nothing
        andi t,SP,0x7c
        beqz t,nothing
        lbu t,-1(SP)
        lbu a1,-2(SP)
        sll t,t,8
        or t,t,a1
        xor t,t,v1
        andi t,t,0xffff
        beqz t,alone
        nop
        b nothing
        nop
        # Loops that only count, at their JR NZ: DEC r, JR NZ or DEC rr, LD A,r, OR r, JR NZ, both with up to 6 NOPs
        # before.  So many rounds go by as begin before L is over, or up to 0
        delay:                                  # a0: how far back, v1: the byte before
        subu t,PC,PB
        andi t,t,0xfff
        sltiu t,t,16                            # all of it has to be in this page
        bnez t,alone
        li x,253
        beqz ZF,alone
        subu x,x,a0                             # so many NOPs, if it has one byte
        addu y,PC,a0
        addiu y,y,-254                          # the first of them
        addiu t,v1,-0x3d
        beqz t,1f
        move a0,A
        addiu t,v1,-0x05
        beqz t,1f
        move a0,B
        addiu t,v1,-0x0d
        beqz t,1f
        move a0,C
        lbu t,-3(PC)                            # 0B 78 B1 or 0B 79 B0.  DE, HL: 10, 20 more; 2, 4 more; 2, 4 more
        lbu a1,-2(PC)
        srl v0,t,4
        andi t,t,15
        addiu t,t,-11
        bnez t,alone
        sltiu t,v0,3
        beqz t,alone
        sll t,v0,1
        subu a1,a1,t
        subu v1,v1,t
        addiu a1,a1,-0x78                       # 0: LD A,B; 1: LD A,C
        sltiu t,a1,2
        beqz t,alone
        addu v1,v1,a1
        addiu v1,v1,-0xb1
        bnez v1,alone
        sll a0,B,8
        or a0,a0,C
        addiu v0,v0,-1
        movz a0,DE,v0
        addiu v0,v0,-1
        movz a0,HL,v0
        addiu x,x,-2
        1:                                      # a0: the number.  v1 is 0, if it has 16 bits
        sltiu t,x,7
        beqz t,alone
        move a1,x
        2:
        beqz a1,3f
        lbu t,0(y)
        addiu a1,a1,-1
        beqz t,2b
        addiu y,y,1
        b alone
        nop
        3:
        beqz a0,alone
        addiu x,x,4                             # clocks / 4: 4 and the NOPs
        addiu t,x,3
        movz x,t,v1
        sll x,x,2
        addiu t,L,-1
        divu zero,t,x
        mflo t
        sltu a1,a0,t
        movn t,a0,a1
        beqz t,alone
        mul x,x,t
        subu a0,a0,t
        beqz v1,4f
        subu L,L,x
        addiu t,v1,-0x3d
        movz A,a0,t
        addiu t,v1,-0x05
        movz B,a0,t
        addiu t,v1,-0x0d
        movz C,a0,t
        move ZF,a0
        b 5f
        li NH,1
        4:
        lbu t,-3(PC)
        srl v0,a0,8
        srl t,t,4
        andi v1,a0,255
        movz B,v0,t
        movz C,v1,t
        addiu t,t,-1
        movz DE,a0,t
        addiu t,t,-1
        movz HL,a0,t
        or A,v0,v1
        move ZF,A
        move CF,zero
        li NH,-1
        5:
        b found
        nop
        found:
        subu a0,PC,PB
        sw a0,@LOOP(FP)
        b piece
        sw zero,@WAIT(FP)
        nothing:                                # longer pieces: the clocks above WAIT_FIRST are in fast.own
        lw v0,@WAIT(FP)
        li t,0x8800                             # nowhere: no program is near
        sw t,@SEEN(FP)
        sw t,@LOOP(FP)
        sw t,@SEEN2(FP)
        sll v0,v0,1
        addiu v0,v0,@WAIT_FIRST
        sltiu t,v0,@WAIT_MOST
        beqz t,piece
        nop
        sw v0,@WAIT(FP)
        piece:
        lw v0,@WAIT(FP)
        sw zero,@STEPS(sp)
        addiu v0,v0,@WAIT_FIRST
        subu t,L,v0
        blez t,next
        nop
        sw t,@CUT(sp)
        b next
        move L,v0

        # ---- a page that is not in fast.code: v0, 16 bits; L is counted
        again:
        subu v0,PC,PB
        b jump
        nop
        jfar:
        lw t,@CUT(sp)
        sw zero,@CUT(sp)
        sw zero,@STEPS(sp)                      # from here on there is no look at each step
        li a0,0xff80
        sltu a0,v0,a0
        beqz a0,1f
        addu L,L,t
        srl t,v0,10
        andi t,t,0x3c
        addu t,t,FP
        lw PB,@EDGE(t)
        ori a1,v0,0xfff
        beqz PB,leave_v0
        addiu a1,a1,-1
        b 2f
        nop
        1:
        lui t,1
        subu PB,GB,t
        li a1,0xfffd
        2:                                      # a1: where no instruction may begin
        sltu t,v0,a1
        beqz t,leave_v0
        subu a1,a1,v0
        sll a1,a1,2                             # a byte takes 4 clocks at least
        slt t,a1,L
        beqz t,3f
        move PP,zero
        subu t,L,a1
        sw t,@CUT(sp)
        move L,a1
        3:
        b next
        addu PC,PB,v0

        jrfar:                                  # JR to PC, out of its page.  L is counted
        addiu v0,v0,3
        bnez v0,4f
        subu v0,PC,PB
        # JR NZ back to DEC A, B or C?
        andi t,v0,0x7f                          # it may be another page than that of JR, or before FF80
        addiu t,t,-0x7f
        beqz t,4f
        lbu t,1(PC)
        lbu a1,0(PC)
        addiu t,t,-0x20
        bnez t,4f
        addiu a1,a1,-0x3d
        beqz a1,1f
        addiu a1,a1,0x3d-0x05
        beqz a1,2f
        addiu a1,a1,0x05-0x0d
        bnez a1,4f
        nop
        bal 3f
        move a0,C
        b 4f
        move C,a0
        1:
        bal 3f
        move a0,A
        b 4f
        move A,a0
        2:
        bal 3f
        move a0,B
        move B,a0
        4:
        b jump
        nop
        3:                                      # a0 rounds, but one, or as many as begin before L is over
        lw t,@CUT(sp)
        addiu a1,a0,-1
        andi a1,a1,255                          # from 0 on it goes round 256 times
        addu t,t,L
        addiu t,t,12-1
        srl t,t,4
        sltu op,t,a1
        movn a1,t,op
        beqz a1,4f
        subu a0,a0,a1
        andi a0,a0,255
        move ZF,a0
        li NH,1
        sll a1,a1,4
        4:
        jr ra
        subu L,L,a1

        pop_af:                                 # v0: F
        bal unflags
        nop
        b next
        nop
        unflags:                                # v0 -> the flags; also changes t
        srl CF,v0,4
        andi CF,CF,1
        andi ZF,v0,0x80
        xori ZF,ZF,0x80
        andi NH,v0,0x20
        sll NH,NH,7
        andi t,v0,0x40
        sltiu t,t,1
        subu t,zero,t
        jr ra
        xor NH,NH,t
        daa:
        bal flags
        nop
        andi v1,v0,0x40
        bnez v1,1f
        andi v1,v0,0x20
        andi t,A,15                             # behind a sum
        sltiu t,t,10
        xori t,t,1
        or v1,v1,t
        sltiu t,A,0x9a
        xori t,t,1
        or CF,CF,t
        li t,6
        movz t,zero,v1
        addiu v1,t,0x60
        movn t,v1,CF
        addu A,A,t
        b 2f
        li NH,-1
        1:
        li t,6
        movz t,zero,v1
        addiu v1,t,0x60
        movn t,v1,CF
        subu A,A,t
        move NH,zero
        2:
        andi A,A,255
        b next4
        move ZF,A

        # ---- SP
        guest_sp:                               # SP as the program knows it -> a0; also changes t
        lw t,@SPB(sp)
        bne SP,TAB,1f
        subu a0,SP,t
        lw a0,@SPG(sp)
        1:
        jr ra
        nop
        new_sp:                                 # SP is a0, 16 bits; also changes t, a1
        li t,0xff80
        sltu t,a0,t
        beqz t,1f
        srl t,a0,10
        andi t,t,0x3c
        addu t,t,FP
        lw a1,@WR(t)
        nop
        beqz a1,2f
        andi v2,a1,0x7f                         # the work memory of the cartridge may lie so
        bnez v2,2f
        sw t,@SPW(sp)
        sw a1,@SPB(sp)
        jr ra
        addu SP,a0,a1
        1:
        lui t,1
        subu a1,GB,t
        sw a1,@SPB(sp)
        addiu t,sp,@SPB-@WR                     # this one never becomes another
        sw t,@SPW(sp)
        jr ra
        addu SP,a0,a1
        2:
        sw a0,@SPG(sp)
        addiu t,sp,@SPB-@WR
        sw t,@SPW(sp)
        jr ra
        move SP,TAB
        to_sp:
        andi a0,v0,0xffff
        bal new_sp
        addiu L,L,-8
        b next4
        nop
        inc_sp:
        bal guest_sp
        addiu L,L,-4
        addu a0,a0,v1
        bal new_sp
        andi a0,a0,0xffff
        b next4
        nop
        sp_plus:                                # SP + v1 -> a0, flags
        sw ra,@S_RA2(sp)
        bal guest_sp
        li ZF,1
        lw ra,@S_RA2(sp)
        xor t,a0,v1
        addu a0,a0,v1
        xor t,t,a0
        srl CF,t,8
        andi CF,CF,1
        andi t,t,16
        sll t,t,8
        nor NH,t,zero
        jr ra
        andi a0,a0,0xffff
        sp_to:                                  # LD (v0),SP
        andi v0,v0,0xffff
        sw v0,@S_TO(sp)
        bal guest_sp
        addiu L,L,-12
        andi a1,a0,255
        sw a0,@S_V(sp)
        bal wr8
        move a0,v0
        lw a1,@S_V(sp)
        lw a0,@S_TO(sp)
        srl a1,a1,8
        addiu a0,a0,1
        andi a0,a0,0xffff
        bal wr8
        addiu L,L,-4
        b next4
        nop

        # ---- words on the stack, in two accesses
        push_far:                               # v1
        bal pushany
        addiu L,L,-8
        b next4
        nop
        rst_far:                                # to v0, from v1
        b 1f
        addiu L,L,-8
        call_far:
        addiu v1,v1,2
        addiu L,L,-16
        1:
        bal pushany
        sw v0,@S_TO(sp)
        lw v0,@S_TO(sp)
        b jump
        addiu L,L,-4
        ret_far:
        bal popped
        nop
        b jump
        addiu L,L,-4
        pushany:                                # v1; L as the first access sees it, and then as the second did
        sw ra,@S_RA2(sp)
        andi v1,v1,0xffff
        bal guest_sp
        sw v1,@S_V(sp)
        srl a1,v1,8
        addiu a0,a0,-1
        andi a0,a0,0xffff
        bal wr8
        sw a0,@S_LEN(sp)
        lw a0,@S_LEN(sp)
        lw a1,@S_V(sp)
        addiu a0,a0,-1
        andi a0,a0,0xffff
        sw a0,@S_LEN(sp)
        andi a1,a1,255
        bal wr8
        addiu L,L,-4
        lw a0,@S_LEN(sp)
        bal new_sp
        nop
        lw ra,@S_RA2(sp)
        jr ra
        nop
        popped:                                 # -> v0, 12 clocks
        sw ra,@S_RA2(sp)
        bal guest_sp
        addiu L,L,-4
        bal rd8
        sw a0,@S_V(sp)
        sw v0,@S_TO(sp)
        lw a0,@S_V(sp)
        addiu L,L,-4
        addiu a0,a0,1
        bal rd8
        andi a0,a0,0xffff
        lw a0,@S_V(sp)
        lw v1,@S_TO(sp)
        sll v0,v0,8
        addiu a0,a0,2
        andi a0,a0,0xffff
        bal new_sp
        or v0,v0,v1
        lw ra,@S_RA2(sp)
        addiu L,L,-4
        jr ra
        nop

        # ---- bytes.  a0: the address, 16 bits; a1: the byte to write, v0: what was read.  L as the access sees it
        rd8:
        srl t,a0,10
        andi t,t,0x3c
        addu t,t,FP
        lw t,@RD(t)
        li v1,0
        beqz t,rdslow
        addu t,t,a0
        jr ra
        lbu v0,0(t)
        wr8:
        srl t,a0,10
        andi t,t,0x3c
        addu t,t,FP
        lw t,@WR(t)
        nop
        beqz t,wrslow
        addu t,t,a0
        jr ra
        sb a1,0(t)
        wrslow:                                 # the page is not plain.  Is it in FF80-FFFE?
        xori t,a0,0xff80
        sltiu t,t,0x7f
        beqz t,wr_c
        andi t,a0,255
        addu t,t,GB
        jr ra
        sb a1,@HIGH(t)
        rdslow:                                 # v1: see scan
        xori t,a0,0xff80
        sltiu t,t,0x7f
        beqz t,rd_c
        andi t,a0,255
        addu t,t,GB
        jr ra
        lbu v0,@HIGH(t)
        rdA_far:                                # L is counted
        move v1,op
        bal rdslow
        addiu L,L,4
        b next4
        move A,v0
        rdHL_far:                               # L as the access sees it; returns to where ra says
        move v1,op
        b rdslow
        move a0,HL
        wrA_far:                                # L is counted
        move a1,A
        bal wrslow
        addiu L,L,4
        b next4
        nop
        wrHL_far:
        move a0,HL
        bal wrslow
        addiu L,L,-4
        b next4
        nop
        high_rd_far:                            # v0: n
        move v1,op
        andi a0,v0,255
        ori a0,a0,0xff00
        bal rd_c
        addiu L,L,-8
        b next4
        move A,v0
        high_wr_far:
        andi a0,v0,255
        ori a0,a0,0xff00
        move a1,A
        bal wr_c
        addiu L,L,-8
        b next4
        nop
        inc_hl_far:
        sw v1,@S_TO(sp)
        move a0,HL
        bal rd8
        addiu L,L,-4
        lw v1,@S_TO(sp)
        move a0,HL
        addu v0,v0,v1
        andi a1,v0,255
        move ZF,a1
        bal wr8
        addiu L,L,-4
        b next4
        nop
        rmw_in_far:
        sw ra,@S_RA2(sp)
        move a0,HL
        bal rd8
        addiu L,L,-4
        lw ra,@S_RA2(sp)
        move x,zero
        jr ra
        nop
        rmw_out_far:
        move a1,v0
        move a0,HL
        bal wr8
        addiu L,L,-4
        b next4
        nop

        # ---- what C does
        rd_c:                                   # (a0) -> v0, and L as the access sees it
        lw a1,@MA(sp)
        lw t,@CUT(sp)
        beq a1,a0,known
        addu t,t,L
        ask:
        sw ra,@S_RA(sp)
        sw PP,@S_PP(sp)
        sw ZF,@S_ZF(sp)
        sw CF,@S_CF(sp)
        sw NH,@S_NH(sp)
        sw a0,@MA(sp)
        sw t,@ML(sp)
        sw PC,@M_PC(sp)
        li a1,-1
        srl a1,a1,1
        sw a1,@SAME(FP)
        lw y,%%call16(fast_read)($28)
        nop
        jalr y
        sw t,@LEFT(FP)
        andi v0,v0,255
        lw a1,@SAME(FP)
        lw t,@P_SAME(sp)
        sw v0,@MV(sp)
        slt v1,t,a1                             # the highest of all: for "round"
        movn t,a1,v1
        sw t,@P_SAME(sp)
        b back
        sw a1,@MS(sp)
        reti:                                   # to v0
        sb t,@IME(GB)
        bal c_ime
        sw v0,@S_V(sp)
        lw v0,@S_V(sp)
        1:
        lw t,@CUT(sp)                           # (near an edge)
        addiu L,L,-4
        b start
        addu L,L,t
        ei:                                     # the next one is done without a look at the interrupts, if L says so
        sb t,@EI(GB)
        lw t,@CUT(sp)
        nop
        addu t,t,L
        slti t,t,5
        bnez t,leave_x
        addiu L,L,-4
        bal c_ime
        addiu L,L,4
        b 1b
        subu v0,PC,PB
        c_ime:                                  # L can be much less behind it: the piece is over
        lw t,@CUT(sp)
        sw zero,@CUT(sp)
        addu L,L,t
        lw y,%%call16(fast_ime)($28)
        b c_goes
        move t,zero
        wr_c:                                   # a1 -> (a0)
        lw y,%%call16(fast_write)($28)
        lw t,@CUT(sp)
        c_goes:
        sw ra,@S_RA(sp)
        sw PP,@S_PP(sp)
        sw ZF,@S_ZF(sp)
        sw CF,@S_CF(sp)
        sw NH,@S_NH(sp)
        sw FP,@MA(sp)                           # no address
        addu t,t,L
        jalr y
        sw t,@LEFT(FP)
        back:                                   # everything that they may have changed; keeps v0
        lw t,@CUT(sp)
        lw L,@LEFT(FP)
        lw GB,@S_GB(sp)
        lw TAB,@S_TAB(sp)
        lw PP,@S_PP(sp)
        lw ZF,@S_ZF(sp)
        lw CF,@S_CF(sp)
        lw NH,@S_NH(sp)
        lbu a0,@MOVED(FP)
        lw ra,@S_RA(sp)
        %(tcb)s
        movz a0,FP,PP                           # near an edge: how far may it run now?
        bnez a0,moved
        subu L,L,t
        jr ra
        nop
        moved:                                  # a page is another now.  That with the program?
        subu a0,PC,PB
        srl t,a0,10
        andi t,t,0x3c
        addu t,t,FP
        lw t,@CODE(t)
        sb zero,@MOVED(FP)
        bne t,PB,2f
        srl PP,PC,12
        1:
        lw t,@SPW(sp)                           # that with the stack?
        lw a1,@SPB(sp)
        lw t,@WR(t)
        nop
        bne t,a1,3f
        nop
        jr ra
        nop
        2:
        beqz t,4f
        nop
        move PB,t
        addu PC,PB,a0
        b 1b
        srl PP,PC,12
        3:
        subu a0,SP,a1
        sw a0,@SPG(sp)
        addiu t,sp,@SPB-@WR
        sw t,@SPW(sp)
        jr ra
        move SP,TAB
        4:                                      # in none, or one with an edge.  This instruction goes on to its end
        lw t,@CUT(sp)
        move PP,zero
        addu t,t,L
        sw zero,@CUT(sp)                        # CUT is never below 0: then L could be above it
        blez t,1b
        move L,t
        sw t,@CUT(sp)
        b 1b
        move L,zero

        known:                                  # the same address as last time, and nothing in between.  The same byte?
        lw a1,@MS(sp)
        lw v0,@MV(sp)
        slt op,t,a1
        bnez op,ask
        lw op,@P_SAME(sp)
        nop
        slt x,op,a1
        movn op,a1,x
        sw op,@P_SAME(sp)
        # Yes.  If it was this instruction, too, then this is most likely a loop that waits for another
        lw op,@M_PC(sp)
        lw x,@ML(sp)
        bne op,PC,twice
        sw t,@ML(sp)
        lw op,@V_PC(FP)
        subu a1,t,a1
        bne op,PC,other
        lw v2,@V_T(FP)
        1:
        subu x,x,t
        beqz v2,slow                            # not one of the simple ones
        nop
        bne x,v2,2f                             # not just one round after the last time
        slt op,a1,t
        addiu t,t,-1
        movz a1,t,op                            # it stays the same until L is over
        blez a1,2f
        nop
        divu zero,a1,v2
        mflo a1                                 # so many rounds more begin while it is the same
        mul a1,a1,v2
        jr ra
        subu L,L,a1
        twice:
        sw PC,@M_PC(sp)
        2:
        jr ra
        nop
        other:                                  # the last but one?
        lw y,@V_PC2(FP)
        sw op,@V_PC2(FP)
        lw op,@V_T2(FP)
        sw v2,@V_T2(FP)
        sw PC,@V_PC(FP)
        bne y,PC,scan
        move v2,op
        b 1b
        sw op,@V_T(FP)
        slow:                                   # a look at each step from the next instruction on
        slti a1,a1,@QUIET
        bnez a1,1f
        lw a1,@STEPS(sp)
        beqz PP,1f
        nop
        bnez a1,1f
        nop
        sw t,@CUT(sp)
        move L,zero
        1:
        jr ra
        nop
        # Is this a simple loop: the instruction that has read, up to three that change A and F only, JR cc back to it?
        # Then V_T is how long a round takes, else 0
        scan:
        beqz PP,1b
        sw zero,@V_T(FP)
        beqz v1,1b                              # part of an instruction that writes, too
        subu y,v1,TAB                           # its place in the table: what it is
        srl y,y,%(shift)d
        addu y,y,TAB
        lbu v2,@KIND(y)
        srl v1,v2,3                             # the length of this one
        andi v1,v1,3
        beqz v1,1b
        andi v2,v2,%(reads_a)d
        srl v2,v2,5                             # which may follow: AFTER or AFTER_A
        addiu v2,v2,1
        addiu x,v1,4                            # clocks: 4 for each byte and for the access, 12 for JR
        sll x,x,2
        move a0,PC
        li op,3
        2:
        lbu t,0(a0)
        nop
        andi a1,t,0xe7
        xori a1,a1,0x20
        beqz a1,4f                              # JR cc
        addu a1,TAB,t
        beqz op,1b
        lbu a1,@KIND(a1)
        addiu op,op,-1
        andi y,a1,%(two)d
        bnez y,3f
        and a1,a1,v2
        addiu a0,a0,-1
        addiu x,x,-4
        3:
        addiu a0,a0,2
        bnez a1,2b
        addiu x,x,8
        # CB: only BIT n,r
        lbu t,-2(a0)
        lbu a1,-1(a0)
        addiu t,t,-0xcb
        bnez t,1b
        srl t,a1,6
        addiu t,t,-1
        bnez t,1b
        andi a1,a1,7
        addiu a1,a1,-6
        bnez a1,2b
        nop
        jr ra
        nop
        4:                                      # back to the instruction that has read?
        lb t,1(a0)
        addiu a0,a0,2
        addu a0,a0,t
        addu a0,a0,v1
        bne a0,PC,1b
        subu t,PC,PB                            # The bytes are looked at only once: so only in the ROM
        sll t,t,16
        bltz t,1b
        nop
        jr ra
        sw x,@V_T(FP)
        locked:
        li t,%(locked)d
        sb t,@HALTED(GB)
        b leave_x
        addiu L,L,-4
    """ % dict(still=STILL, reads_a=READS_A, two=TWO, shift=SHIFT, locked=HALT_LOCKED, tcb=TCB_TAB, looks=LOOKS,
               restore='; '.join('lw %s,%d(sp)' % (r, SAVES + 4 * i) for i, r in enumerate(SAVED))))

# what "harmless" knows about an operation byte
STILL = 128                                     # writes nothing but registers
# and "scan": may follow a byte that a loop waits for: always; if it is in A; has two bytes.  READS: what can read such
# a byte, times its length, READS_A: to A
AFTER, AFTER_A, TWO, READS, READS_A = 1, 2, 4, 8, 32
def kinds():
    k = [0] * 256
    still = [0x00, 0x01, 0x11, 0x21, 0x03, 0x13, 0x23, 0x0b, 0x1b, 0x2b, 0x09, 0x19, 0x29, 0x0a, 0x1a, 0x2a, 0x3a, 0x07,
             0x0f, 0x17, 0x1f, 0x2f, 0x37, 0x3f, 0x18, 0x20, 0x28, 0x30, 0x38, 0xc2, 0xca, 0xd2, 0xda, 0xc3, 0xe9, 0xf0,
             0xf2, 0xfa]
    still += [op for op in range(0x40, 0xc0) if not 0x70 <= op < 0x78]
    still += [8 * y + z for y in range(8) for z in (4, 5, 6) if y != 6] + [0xc6 + 8 * y for y in range(8)]
    for op in still:
        k[op] |= STILL
    for op in [*range(0xa0, 0xa8), *range(0xb0, 0xc0), 0xe6, 0xf6, 0xfe]:       # AND OR CP
        k[op] |= AFTER | AFTER_A
    for op in [*range(0x80, 0x88), *range(0x90, 0x98), *range(0xa8, 0xb0), 0xc6, 0xd6, 0xee, 0x3c, 0x3d, 0x2f]:
        k[op] |= AFTER_A
    for op in range(0x80, 0xc0):
        if op & 7 == 6:
            k[op] &= STILL
    for y in range(8):
        k[0xc6 + 8 * y] |= TWO
    for op, n in ((0x7e, 1), (0x0a, 1), (0x1a, 1), (0xf2, 1), (0xf0, 2), (0xfa, 3)):
        k[op] |= n * READS | READS_A
    for op in (0x46, 0x4e, 0x56, 0x5e, 0x66, 0x6e, 0xa6, 0xb6, 0xbe):
        k[op] |= READS
    k[0xcb] = 2 * READS | TWO                   # BIT n,(HL)
    # the others: which of sm83_looks
    assert k[0xcb] == 20
    for ops, n in (((0xc1, 0xd1, 0xe1, 0xf1, 0xc9, 0xc0, 0xc8, 0xd0, 0xd8), 2), ((0xc5,), 3), ((0xd5,), 4),
                   ((0xe5,), 5), ((0xf5,), 6), ((0xcd, 0xc4, 0xcc, 0xd4, 0xdc), 7), (range(0xc7, 0x100, 8), 8),
                   ((0x77, 0x22, 0x32), 9), ((0x12,), 10), ((0xea,), 11), ((0xe0,), 12), ((0x20,), 13), ((0x02,), 14),
                   ((0xe2,), 15)):
        for op in ops:
            k[op] = n
    return k

def begin():
    """cpu_run() begins.  .cpload is not needed: $28 is the same everywhere in a program, and stays as it is"""
    for i, r in enumerate(SAVED):
        code('%ssw %s,%d(sp)' % ('addiu sp,sp,-@FRAME; ' if not i else '', r, SAVES + 4 * i))
    code("""
        lw FP,%%got(fast)($28)
        lw GB,%%got(gb)($28)
        lw TAB,%%got(sm83_table)($28)
        li t,%d
        addu GB,GB,t
        %s
        sw GB,@S_GB(sp)
        sw TAB,@S_TAB(sp)
        sw zero,@STEPS(sp)
        sw FP,@MA(sp)
        sb zero,@MOVED(FP)
        lbu v0,@F(GB)
        lhu a0,@RSP(GB)
        srl CF,v0,4                             # as unflags
        andi CF,CF,1
        andi ZF,v0,0x80
        xori ZF,ZF,0x80
        andi NH,v0,0x20
        sll NH,NH,7
        andi t,v0,0x40
        sltiu t,t,1
        subu t,zero,t
        xor NH,NH,t
        srl t,a0,10                             # as new_sp
        andi t,t,0x3c
        addu t,t,FP
        lw a1,@WR(t)
        sw t,@SPW(sp)
        beqz a1,2f
        andi t,a1,0x7f
        bnez t,2f
        sw a1,@SPB(sp)
        addu SP,a0,a1
        1:
        lhu v0,@RPC(GB)
        lw L,@LEFT(FP)
        lbu A,@RA(GB)
        lbu B,@RB(GB)
        lbu C,@RC(GB)
        lhu DE,@RDE(GB)
        blez L,leave_v0
        lhu HL,@RHL(GB)
        start:                                  # goes on at v0; L is the right number.  How long is the first piece?
        slti t,L,@WAIT_FIRST+1
        bnez t,jump
        sw zero,@CUT(sp)
        lw t,@LOOP(FP)                          # near the last loop that has waited?  Then a look at once
        lw a0,@WAIT(FP)
        subu t,v0,t
        addiu t,t,@NEAR
        sltiu t,t,2*@NEAR
        bnez t,3f
        addiu a0,a0,@WAIT_FIRST
        subu t,L,a0
        blez t,jump
        nop
        sw t,@CUT(sp)
        b jump
        move L,a0
        2:
        bal new_sp
        nop
        b 1b
        nop
        3:
        sw L,@CUT(sp)                           # a piece of nothing, and sample will find this place near
        sw v0,@SEEN(FP)
        b jump
        move L,zero
    """ % (GB, TCB_TAB))

# ---------------------------------------------------------------- all of it

def cut(name, text, area):
    """text in PLACE instructions; what is too much goes to the area, behind a jump"""
    one = [line for line, _ in split(text) if line]
    if len(one) <= PLACE:
        return text
    jumps = [bool(re.match(r'[bj]', line)) for line in one] + [False]
    if jumps[0]:                                # with its slot
        area.append('x_%s:; %s' % (name, '; '.join(one[2:])))
        return '; '.join(one[:2] + ['b x_' + name, 'nop'])
    n = next(n for n in (3, 2, 1) if not jumps[n - 1] and not (n > 1 and jumps[n - 2]))
    area.append('x_%s:; %s' % (name, '; '.join(one[n:])))
    return '; '.join(one[:n - 1] + ['b x_' + name, one[n - 1]])

def main():
    OFF.update(KIND=-256, STEPS_N=STEPS, WAIT_FIRST=WAIT_FIRST, WAIT_MOST=WAIT_MOST, NEAR=NEAR, QUIET=QUIET,
               FRAME=FRAME)
    raw("""/* SPDX-License-Identifier: MIT
 *
 * sm83_mips.S: made by sm83_mips.py, which says how it works.  Do not change it here.
 */
""")
    for n, r, what in REGS:
        raw('#define %s $%d%s' % (n, r, '\t/* %s */' % what if what else ''))
    raw("""
	.set	noreorder
	.set	noat
	.set	nomacro
	.section .text.sm83_mips,"ax",@progbits
	.p2align 8
	.globl	sm83_hot
	.hidden	sm83_hot
sm83_hot:""")
    area = []
    table = [('op_%02x' % op, cut('op_%02x' % op, text, area)) for op, text in sorted(make_main().items())]
    table += [('cb_%02x' % op, cut('cb_%02x' % op, text, area)) for op, text in sorted(make_cb().items())]
    for text in shared():
        if text:
            code(text)
        else:
            raw('\t.p2align 4')
    for text in area:
        code(text)
    raw('\t.p2align 8\nsm83_kinds:')
    k = kinds()
    for i in range(0, 256, 16):
        raw('\t.byte ' + ','.join(map(str, k[i:i + 16])))
    raw('\t.globl sm83_table\n\t.hidden sm83_table\nsm83_table:')
    for i, (label, text) in enumerate(table):
        assert count(text) <= PLACE, label
        raw('\t.org sm83_table+%d' % (i << SHIFT))
        code('%s:; %s' % (label, text))
    raw('\t.org sm83_table+%d\n\t.p2align 4' % (512 << SHIFT))
    raw('\t.globl cpu_run\n\t.type cpu_run,@function\n\t.ent cpu_run')
    code('cpu_run:')
    begin()
    rare()
    raw('sm83_end:')
    raw('\t.end cpu_run\n\t.size cpu_run,.-cpu_run')
    if COUNT:
        raw('\t.data\n\t.globl sm83_counts\n\t.p2align 2\nsm83_counts:\t.space %d' % (4 * len(places)))
        raw('\t.globl sm83_names\nsm83_names:')
        for p in places:
            raw('\t.asciz "%s"' % p)
        raw('\t.byte 0')
    print('\n'.join(out))
    for w in waits if '-v' in sys.argv else []:
        print('sm83_mips.py: a load is waited for: %s: %s' % w, file=sys.stderr)

if __name__ == '__main__':
    main()
