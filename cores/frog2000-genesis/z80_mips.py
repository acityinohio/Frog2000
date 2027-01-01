#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""z80_mips.py HEADER > z80_mips.S: writes the fast Z80 of the Genesis in MIPS assembly, and the numbers that it shares
with z80_mips.h.

Written from z80.h of this folder (which names its sources) and the bus functions in machine.c.  test/z80_mips.c
compares both, instruction by instruction and program by program.  No source of an emulator was read for it.

z80_mips(clock) runs the Z80 up to a clock.  How it works:

- The cache is filled anew each time the Z80 has its turn, and a line of it costs as much as 100 instructions.  So the
  code is small before it is quick: the handler of an operation byte is at table + byte * 32 (CB, DD, ED: * 16),
  does what is its own, and branches into pieces that many share.  The end is there twice, next_n and next_f, and
  fetches the next instruction.
- Clocks and R in one register.  CLK is (clocks until the end of this piece, below 0) * 1024 + fetches, so one
  addition counts both, and its sign says that the piece is over.  A piece is 4088 clocks at most, or the fetches
  would run over.
- BASE is the master clock that belongs to CLK = 0.  A piece ends at the clock END, and BASE is END or up to 14 behind
  it: the first clock from END on at which an instruction can end.
- plan: what comes next?  A piece goes up to the first of these: the clock that the caller wants, the start of the
  line in which the interrupt is asked for, the next look for a waiting loop, 4088 clocks.  So nothing of this is
  asked for in between.
- PC is an address of the console.  Behind the end of the Z80's memory it would read something else.  So a jump must
  stay below LIMIT; from there a piece is too short to reach the end, because an instruction takes 10 clocks for 3
  bytes at least.  Above LIMIT pieces are shorter (plan_high); behind the first 8 KiB the simple version does the
  instructions.
- Q (did the instruction before write F?  only SCF and CCF ask, and a saved state has it) is not kept: next_f ends
  those that write F, next_n the others, and jalr leaves in ra which of them an instruction came from.  T is the
  address of the handler, and says at the end whether the last one was EI, LD A,I or LD A,R.
- WZ is in a register; bit 16 may be wrong in it.
- Addresses below 2000 are memory, looked at in the handler.  All others go to rdfar and wrfar: the FM chip, the bank
  register, the plain program and the PSG are done there, the rest by functions of z80_mips.h (z80_far_...), which may
  change everything: the piece ends with them.
- WIN is where the plain program begins that the window shows, or 0 if this has to be looked at first: after a write
  to the bank register, and after everything that could have moved it.
- The status of the FM chip is asked for once (sound_fm_ask, md.h).  Then these are known: until when the flags of the
  timers stay (FMU), the flags (FMV), and until when the chip is busy (FMB); the last one also from each write of
  data.  All are master clocks.  FMU is never behind TARGET, the clock that the caller wants: a read behind it always
  goes to the chip, because such a read moves the sound on, and what the 68000 writes next, a bit earlier, would
  notice.  FMA says whether the address that was written last is one of the timers (24 to 27): what is written there
  can change the flags.
- Waiting loops: from time to time (NEXT) the registers are written down, and the Z80 goes on instruction by
  instruction (CLK is so large then that next_... leaves each time, and LW is 0, so that each write goes to wrfar,
  which logs what was there before).  If PC, all registers and all memory are the same again, and in between was
  nothing but memory and a status that stays the same, then this round will be done again and again until something
  happens: so many rounds are added up at once.  Anything else ends the look, and the next one comes later (WAIT).
  The shortest one, BIT n,(HL) and JP Z back to it for the status of the FM chip, needs no such look (poll): when a
  driver waits for a timer in it, it comes back to it all the time.
- What is rare goes back to z80.h: the assembly returns 1 in front of such an instruction, and z80_run() does it with
  z80_step().

COUNT=1 in the environment is for the test: then the code counts how often the Z80 came to each of its labels.

The Master System and the Game Gear have another memory, ports and other clocks: z80_small.py takes this file and puts
its own in place of genesis(), of the numbers, and of what MACROS says about an address.
"""
import os
import re
import sys

# ---------------------------------------------------------------- numbers

MCLK = 15                       # master clocks for one clock
LINE = 3420                     # of a line of the picture: so long the interrupt is asked for
LIMIT = 0x1b00                  # jumps to here and above are looked at
PIECE = 4088 * MCLK             # 1021 fetches at most in front of the last instruction, which can have two
BUSY = 32 * 6 * 7               # the FM chip is busy so long after a write
LOGS = 48                       # bytes and words that a round may write
PROBE, LEVELS = 16, 3           # a look takes 16 instructions, then 32, 64, each from where the one before ended
LEAST = 20000                   # no look if there is less than this to win
WAIT_LEAST = 1500               # until the next look
WAIT_MOST = 0x30000             # and here it does not double any more
FAR = 0x40000000                # is added to CLK while a loop is looked for

# offsets from md.zram; z80_mips.h checks them
Z = 8280                        # md.z80
MD = dict(CLOCK=8324, DETOURS=8336, INT=8342, BANK=8344, OPEN=8346, INT_END=8348)
MD.update({n: Z + o for n, o in dict(
    c=0, e=2, l=4, f=6, a=7, ix=8, iy=10, bc2=12, de2=14, hl2=16, f2=18, a2=19, sp=20, pc=22, wz=24, i=26, r=27,
    iff1=28, iff2=29, im=30, halted=31, ei=32, ldair=33, q=34, nmi=36).items()})
ZRAM = 0x20000                  # md.zram in md
CART = dict(ROM=0, PLAIN=12)
# the block z80_fast of z80_mips.h: words
FAST = ['DMA', 'FROM', 'TO', 'NEXT', 'WAIT', 'STEPS', 'LEVEL', 'LOGGED',
        'P_PC', 'P_A', 'P_F', 'P_Q', 'P_BC', 'P_DE', 'P_HL', 'P_SP', 'P_WZ', 'P_CLK',
        'P_IX', 'P_BC2', 'P_HL2', 'P_I', 'P_IFF', 'LOG']
FO = {n: 4 * i for i, n in enumerate(FAST)}
# the stack: 16 bytes for whom we call, these words, the registers of the caller.  TARGET to FMV are fm_ask_t (md.h)
STACK = ['RC', 'BASE', 'END', 'TARGET', 'FMU', 'FMB', 'FMV', 'FMA', 'WIN', 'PFM', 'FASTP',
         'S_GP', 'S_TAB', 'S_WZ', 'S_T', 'S_LW', 'S_XP', 'S_A3', 'S_RA', 'S_RA2', 'S_V', 'S_W']
SO = {n: 16 + 4 * i for i, n in enumerate(STACK)}
SAVED = ['$16', '$17', '$18', '$19', '$20', '$21', '$22', '$23', '$30', '$31']
SAVES = 16 + 4 * len(STACK)
FRAME = (SAVES + 4 * len(SAVED) + 7) & ~7

CB, DD, ED, SZP, HVC, INCS, DECS = 8192, 12288, 16384, 18432, 18688, 18752, 19008       # behind z80_table
OP_EI, OP_57, OP_5F = 0xfb * 32, ED + 0x17 * 16, ED + 0x1f * 16

OFF = {}
def K(clocks, fetches=0):
    return clocks * 1024 + fetches
MORE = dict(SZP=SZP, HVC=HVC, HVCN=HVC + 32, INCS=INCS, DECS=DECS, DD=DD, ED=ED, OP_EI=OP_EI, OP_57=OP_57, OP_5F=OP_5F,
            LIMIT=LIMIT, PIECE=PIECE, LINE=LINE, BUSY_TIME=BUSY, LOGS=LOGS, LEAST=LEAST, WAIT_LEAST=WAIT_LEAST,
            MOST16=WAIT_MOST >> 16, MOST_BITS=WAIT_MOST.bit_length(), PROBE=PROBE, LEVELS=LEVELS,
            FAR16=FAR >> 16, FARB16=(FAR >> 10) * MCLK >> 16, ZRAM16=ZRAM >> 16, DJ12=K(12, 1), DJ13=K(13, 1),
            POLL=K(22, 3), POLL_TIME=22 * MCLK)
for group in (MD, CART, FO, SO, MORE):
    assert not OFF.keys() & group.keys()
    OFF.update(group)
OFF['PB'] = 'ZR'                # a register: what was added to the address in PC

REGS = [
    ('PC', 16, 'the next byte, as an address in our memory'),
    ('A', 17, '8 bits'),
    ('F', 18, '8 bits, always right'),
    ('BC', 19, '16 bits, as the next three'),
    ('DE', 20, ''), ('HL', 21, ''),
    ('SP', 22, 'as a number'),
    ('CLK', 23, 'clocks and fetches: see z80_mips.py'),
    ('ZR', 30, 'md.zram'),
    ('TAB', 24, 'z80_table'),
    ('T', 15, 'the handler that was called last'),
    ('WZ', 14, '16 bits; bit 16 can be wrong'),
    ('LW', 13, '1fff: words below it can be written; 0 while a loop is looked for'),
    ('QV', 12, 'only between two pieces: Q'),
    ('XP', 11, 'behind DD and FD: md.z80.ix or iy'),
    ('at', 1, 'this and the following are free in each handler'),
    ('v0', 2, ''), ('v1', 3, ''), ('a0', 4, ''), ('a1', 5, ''), ('a2', 6, ''), ('a3', 7, ''),
    ('t0', 8, ''), ('t1', 9, ''), ('t2', 10, ''),
    ('t9', 25, 'whom we call'),
    ('gp', 28, ''), ('sp', 29, ''),
    ('ra', 31, 'the return address; in a handler: bit 5 says that the one before did not write F'),
    ('zero', 0, '')]

out = []
slot = False                    # is the next instruction in a delay slot?
places = []                     # COUNT=1: the labels.  The counting takes k0 and k1, which are free in qemu only
counting = False
counts = 'z80_counts'
name = ''
def raw(s):
    out.append(s)
def clk(c, f=0):
    return 'addiu CLK,CLK,%d' % K(c, f)
def now(r, x):
    return 'lw %s,@BASE(sp); sra at,CLK,10; sll %s,at,4; subu %s,%s,at; addu %s,%s,%s' % (r, x, x, x, r, r, x)
def nn(r):
    return 'lwr %s,0(PC); lwl %s,3(PC)' % (r, r)
MACROS = {
    'clk': lambda c, f: clk(int(c), int(f)),            # clocks and fetches go by
    'now': now,                                         # the master clock -> first register; changes the second and at
    'nn': nn,                                           # the number of 16 bits at PC; the upper half has to be cut off
    # The address r is in the memory: then a2 is where it lies for us, else on to far.  For a byte to read, a word to
    # read, a byte to write or a word that SP or nn points to, which the last byte does not count for
    'rnear': lambda r, far: 'sltiu at,%s,0x2000; beqz at,%s; addu a2,%s,ZR' % (r, far, r),
    'rnear2': lambda r, far: 'sltiu at,%s,0x1fff; beqz at,%s; addu a2,%s,ZR' % (r, far, r),
    'wnear': lambda r, far, x='at': 'sltu %s,%s,LW; beqz %s,%s; addu a2,%s,ZR' % (x, r, x, far, r),
    'exsp1': lambda: 'sltu at,SP,LW',                   # as wnear SP,cs1, in two parts
    'exsp2': lambda: 'beqz at,cs1; addu a2,SP,ZR',
    'goto': lambda r, far: 'sltiu at,%s,@LIMIT; beqz at,%s; addu PC,%s,ZR' % (r, far, r),        # PC <- address r
    'wrap': lambda r: '',                               # r can be just over the ends of the 64 KiB: goto finds that
    'nowindow': lambda: 'sw zero,@WIN(sp)',             # it has to be looked at again
    # what follows is nothing that a waiting loop does
    'look': lambda: 'bnez LW,1f; sw ra,@S_RA2(sp); bal cancel; nop; lw ra,@S_RA2(sp); 1:',
}
def split(text):
    """a line -> (instruction or label, comment)"""
    for line in text.split('\n'):
        line, _, note = line.partition('#')
        for one in line.split(';'):
            name, _, args = one.strip().partition(' ')
            if name in MACROS:
                yield from split(MACROS[name](*args.replace(' ', '').split(',')) if args else MACROS[name]())
            else:
                yield one.strip(), note.strip()
            note = ''
def offsets(line):
    return re.sub(r'@(\w+)', lambda m: str(OFF[m.group(1)]), line)
def code(text):
    """Instructions, one a line or with ; between them.  "name:" is a label, # a comment, @name a number of OFF"""
    global slot, name
    for line, note in split(text):
        note = '\t/* %s */' % note if note else ''
        if not line:
            if note:
                out.append(note)
        elif line.endswith(':'):
            assert not slot, 'a label in a delay slot: ' + line
            out.append(line + note)
            name = name if line[0].isdigit() else line[:-1]
            if counting and name != 'z80_mips':     # .cpload has to be the first there
                at = '%s+%d' % (counts, 4 * len(places))
                places.append(name + ' ' + line if line[0].isdigit() else name)
                out.extend(['\tlui $26,%%hi(%s)' % at, '\tlw $27,%%lo(%s)($26)' % at,
                            '\taddiu $27,$27,1', '\tsw $27,%%lo(%s)($26)' % at])
        else:
            jumps = re.match(r'(b\w*|j\w*)\s', line)
            assert not (slot and jumps), 'a jump in a delay slot: ' + line
            slot = bool(jumps)
            out.append('\t' + offsets(line) + note)
def count(text):
    return sum(1 for line, _ in split(text) if line and not line.endswith(':'))

# ---------------------------------------------------------------- registers of the Z80

R8 = ['b', 'c', 'd', 'e', 'h', 'l', None, 'a']
PAIR = dict(b='BC', c='BC', d='DE', e='DE', h='HL', l='HL', a='A')
P16 = ['BC', 'DE', 'HL', 'SP']
def get(r, to):                 # one instruction
    return 'move %s,A' % to if r == 'a' else ('srl %s,%s,8' if r in 'bdh' else 'andi %s,%s,255') % (to, PAIR[r])
def put(r, x, y='at'):          # x: 8 bits; y is free
    p = PAIR[r]
    if r == 'a':
        return 'move A,' + x
    if r in 'bdh':
        return 'andi %s,%s,255; sll %s,%s,8; or %s,%s,%s' % (p, p, y, x, p, p, y)
    return 'andi %s,%s,0xff00; or %s,%s,%s' % (p, p, p, p, x)
def swap_last(body, jump):      # the last instruction goes into the delay slot of the jump
    first, _, last = body.rpartition('; ')
    return (first + '; ' if first else '') + jump + '; ' + last
def end(body, c, f, to='next_n'):       # the clocks go into the slot
    return body + ('; ' if body else '') + 'b %s; %s' % (to, clk(c, f))

ALU = ['add', 'adc', 'sub', 'sbc', 'and', 'xor', 'or', 'cp']
FLAG = [0x40, 1, 4, 0x80]
def flag(y, to):                # the bit that says whether condition y holds; one instruction or two
    bit = FLAG[y >> 1]
    return 'andi %s,F,%d' % (to, bit) + ('' if y & 1 else '; xori %s,%s,%d' % (to, to, bit))
def logic(k):                   # A is there
    return 'addu at,TAB,A; lbu F,@SZP(at)' + ('; ori F,F,0x10' if k == 'and' else '')

# ---------------------------------------------------------------- the 256 without a prefix: up to 8 instructions

def make_main():
    m = {0x00: end('', 4, 1)}
    for y in range(8):                                  # LD r,s
        for z in range(8):
            r, s = R8[y], R8[z]
            if y == 6 and z == 6:
                o = 'b cs1; nop'                        # HALT
            elif y == 6:
                o = 'move a0,HL; %s; b wr8; %s' % (get(s, 'a1'), clk(7, 1))
            elif z == 6 and r == 'a':
                o = end('rnear HL,lda_hl; lbu A,0(a2)', 7, 1)
            elif z == 6:
                o = 'move a0,HL; %s; ldm_%s:; bal rd8; nop; ' % (clk(7, 1), r) + swap_last(put(r, 'v0'), 'b next_n')
            elif r == s:
                o = end('', 4, 1)
            elif r == 'a':
                o = end(get(s, 'A'), 4, 1)
            elif s == 'a':
                o = end(put(r, 'A'), 4, 1)
            else:
                o = end(get(s, 'v0') + '; ' + put(r, 'v0'), 4, 1)
            m[0x40 + 8 * y + z] = o
    for y in range(8):                                  # sums
        k = ALU[y]
        for z in range(8):
            s, op = R8[z], 0x80 + 8 * y + z
            if s is None:
                m[op] = 'move a0,HL; %s; alum_%s:; bal rd8; nop; b alu_%s; move v1,v0' % (clk(7, 1), k, k)
            elif k not in ('and', 'or', 'xor'):
                m[op] = '%s; b alu_%s; %s' % (get(s, 'v1'), k, clk(4, 1))
            elif s != 'a':
                m[op] = end('%s; %s A,A,v1; %s' % (get(s, 'v1'), k, logic(k)), 4, 1, 'next_f')
            else:
                m[op] = end('move A,zero; li F,0x44' if k == 'xor' else logic(k), 4, 1, 'next_f')
        if k in ('and', 'or', 'xor'):
            m[0xc6 + 8 * y] = end('lbu v1,0(PC); addiu PC,PC,1; %s A,A,v1; %s' % (k, logic(k)), 7, 1, 'next_f')
        else:
            m[0xc6 + 8 * y] = 'lbu v1,0(PC); addiu PC,PC,1; b alu_%s; %s' % (k, clk(7, 1))
    for y in range(8):                                  # INC DEC LD r,n
        r = R8[y]
        if r is None:
            m[0x34] = 'move a0,HL; b incm; ' + clk(7)
            m[0x35] = 'move a0,HL; b decm; ' + clk(7)
            m[0x36] = 'lbu a1,0(PC); addiu PC,PC,1; move a0,HL; b wr8; ' + clk(10, 1)
            continue
        for q, (step, name) in enumerate(((1, 'inc'), (-1, 'dec'))):
            p = PAIR[r]
            if r == 'a':
                o = 'addiu A,A,%d; andi A,A,255; b %s; move v0,A' % (step, name)
            elif r in 'bdh':
                o = 'addiu %s,%s,%d; andi %s,%s,0xffff; b %s; srl v0,%s,8' % (p, p, step * 256, p, p, name, p)
            else:
                o = 'addiu v0,%s,%d; andi v0,v0,255; andi %s,%s,0xff00; b %s; or %s,%s,v0' % (p, step, p, p, name, p, p)
            m[8 * y + 4 + q] = o
        o = 'lbu A,0(PC); addiu PC,PC,1' if r == 'a' else 'lbu v0,0(PC); addiu PC,PC,1; ' + put(r, 'v0')
        m[8 * y + 6] = end(o, 7, 1)
    for p in range(4):                                  # 16 bits
        r = P16[p]
        m[16 * p + 1] = end(nn(r) + '; addiu PC,PC,2; andi %s,%s,0xffff' % (r, r), 10, 1)
        m[16 * p + 3] = end('addiu %s,%s,1; andi %s,%s,0xffff' % (r, r, r, r), 6, 1)
        m[16 * p + 11] = end('addiu %s,%s,-1; andi %s,%s,0xffff' % (r, r, r, r), 6, 1)
        m[16 * p + 9] = 'move v1,%s; bal add16; move v0,HL; %s; b next_f; andi HL,a0,0xffff' % (r, clk(11, 1))
        if r != 'SP':
            m[0xc5 + 16 * p] = 'move v1,%s; b push; %s' % (r, clk(11, 1))
            m[0xc1 + 16 * p] = 'bal pop; %s; b next_n; move %s,v0' % (clk(10, 1), r)
    m[0xf5] = 'sll v1,A,8; or v1,v1,F; b push; ' + clk(11, 1)
    m[0xf1] = 'bal pop; %s; andi F,v0,255; b next_n; srl A,v0,8' % clk(10, 1)
    m[0x08] = end('lbu at,@f2(ZR); lbu v0,@a2(ZR); sb F,@f2(ZR); sb A,@a2(ZR); move F,at; move A,v0', 4, 1)
    m[0xd9] = ('lhu at,@bc2(ZR); lhu v0,@de2(ZR); lhu v1,@hl2(ZR); sh BC,@bc2(ZR); sh DE,@de2(ZR); sh HL,@hl2(ZR); '
               'b exx; move BC,at')
    m[0xeb] = end('move at,DE; move DE,HL; move HL,at', 4, 1)
    m[0xe3] = 'b exsp; exsp1'
    m[0xf9] = end('move SP,HL', 6, 1)
    m[0x02] = 'move a0,BC; b sta; ' + clk(7, 1)
    m[0x12] = 'move a0,DE; b sta; ' + clk(7, 1)
    m[0x0a] = 'move a0,BC; b ldaw; ' + clk(7, 1)
    m[0x1a] = 'move a0,DE; b ldaw; ' + clk(7, 1)
    m[0x32] = nn('a0') + '; addiu PC,PC,2; %s; b sta; andi a0,a0,0xffff' % clk(13, 1)
    m[0x3a] = nn('a0') + '; addiu PC,PC,2; %s; b ldaw; andi a0,a0,0xffff' % clk(13, 1)
    m[0x22] = 'move a1,HL; b stw; ' + clk(16, 1)
    m[0x2a] = 'bal ldw; %s; b next_n; move HL,v0' % clk(16, 1)
    m[0x07] = 'srl at,A,7; sll A,A,1; or A,A,at; andi A,A,255; b rota; andi F,F,0xc4'
    m[0x0f] = 'andi at,A,1; srl A,A,1; sll v0,at,7; or A,A,v0; b rota; andi F,F,0xc4'
    m[0x17] = 'srl at,A,7; andi v0,F,1; sll A,A,1; or A,A,v0; andi A,A,255; b rota; andi F,F,0xc4'
    m[0x1f] = 'andi at,A,1; andi v0,F,1; sll v0,v0,7; srl A,A,1; or A,A,v0; b rota; andi F,F,0xc4'
    m[0x27] = 'b cs1; nop'                              # DAA
    m[0x2f] = end('xori A,A,255; andi F,F,0xc5; andi at,A,0x28; or F,F,at; ori F,F,0x12', 4, 1, 'next_f')
    m[0x37] = 'b scf; move v1,F'
    m[0x3f] = 'b ccf; move v1,F'
    # jumps
    m[0x10] = ('addiu BC,BC,-256; andi BC,BC,0xffff; sltiu at,BC,256; bnez at,skip; %s; '
               'lb v0,0(PC); b djnz; li at,-2') % clk(1)
    m[0x18] = 'b jr_taken; lb v0,0(PC)'
    for y in range(4):
        m[0x20 + 8 * y] = swap_last(flag(y, 'at'), 'b jrcc')
    for y in range(8):
        m[0xc2 + 8 * y] = nn('WZ') + '; %s; b jpcc; addiu PC,PC,2' % flag(y, 'v0')
        m[0xc4 + 8 * y] = nn('WZ') + '; %s; b callcc; addiu PC,PC,2' % flag(y, 'v0')
        m[0xc0 + 8 * y] = flag(y, 'v0') + '; b retcc; ' + clk(5, 1)
        m[0xc7 + 8 * y] = 'li WZ,%d; subu v1,PC,@PB; b call; %s' % (8 * y, clk(11, 1))
    m[0xc3] = nn('WZ') + '; %s; b jump; andi WZ,WZ,0xffff' % clk(10, 1)
    m[0xcd] = nn('WZ') + '; addiu PC,PC,2; %s; b callnn; andi WZ,WZ,0xffff' % clk(17, 1)
    m[0xc9] = 'bal pop; %s; b jump; move WZ,v0' % clk(10, 1)
    m[0xe9] = 'move v0,HL; b jpv; ' + clk(4, 1)
    # the rest
    m[0xf3] = end('sh zero,@iff1(ZR)', 4, 1)
    m[0xfb] = 'li at,0x101; sh at,@iff1(ZR); lbu at,@INT(ZR); bnez at,out_n; %s; b next_n; nop' % clk(4, 1)
    m[0xdb] = end('lbu at,0(PC); sll WZ,A,8; addiu PC,PC,1; or WZ,WZ,at; addiu WZ,WZ,1; li A,255', 11, 1)
    m[0xd3] = end('lbu at,0(PC); sll WZ,A,8; addiu PC,PC,1; addiu at,at,1; andi at,at,255; or WZ,WZ,at', 11, 1)
    m[0xcb] = 'lbu at,0(PC); %s; sll at,at,4; addu T,at,TAB; addiu T,T,%d; jr T; addiu PC,PC,1' % (clk(8, 2), CB)
    m[0xed] = 'lbu at,0(PC); %s; addiu at,at,-0x40; b edgo; sltiu v0,at,0x80' % clk(8, 2)
    m[0xdd] = 'lbu at,0(PC); addiu XP,ZR,@ix; b ddgo; sll at,at,4'
    m[0xfd] = 'lbu at,0(PC); addiu XP,ZR,@iy; b ddgo; sll at,at,4'
    return m

# ---------------------------------------------------------------- CB: up to 4 instructions; 8 clocks are counted

SHIFTS = ['rlc', 'rrc', 'rl', 'rr', 'sla', 'sra', 'sll', 'srl']
def make_cb():
    m = {}
    for op in range(256):
        y, r = op >> 3 & 7, R8[op & 7]
        bit = 1 << y
        p = PAIR.get(r)
        if op < 0x40:
            s = 'sh_' + SHIFTS[y]
            if r is None:
                o = 'b shm; addiu t0,TAB,%s-z80_table' % s
            elif r == 'a':
                o = 'bal %s; move v1,A; b next_f; move A,v0' % s
            else:
                rest = '255' if r in 'bdh' else '0xff00'
                o = 'bal %s; %s; b put_%s; andi %s,%s,%s' % (s, get(r, 'v1'), r, p, p, rest)
        elif op < 0x80:
            if r is None:
                o = 'b bitm; li a3,%d' % bit
            elif r in 'bdh':
                o = '%s; b bit; andi v0,v1,%d' % (get(r, 'v1'), bit)
            else:
                o = 'andi v0,%s,%d; b bit; move v1,%s' % (p, bit, p)
        else:
            on = op >= 0xc0
            if r is None:
                o = 'b %s; li a3,%d' % ('setm' if on else 'resm', bit if on else 255 - bit)
            else:
                v = bit << 8 if r in 'bdh' else bit
                rest = (255 if r == 'a' else 65535) - v
                o = 'b next_n; %s %s,%s,%d' % ('ori' if on else 'andi', p, p, v if on else rest)
        m[op] = o
    return m

# ---------------------------------------------------------------- DD and FD: up to 4 instructions; 4 clocks are counted

def make_dd():
    m = {op: 'b cs_dd; nop' for op in range(256)}
    ea = 'bal ixea; ' + clk(15, 1)
    for y in range(8):
        r = R8[y]
        if r:
            m[0x46 + 8 * y] = ea + ('; b lda; nop' if r == 'a' else '; b ldm_%s; nop' % r)
            m[0x70 + y] = ea + '; b wr8; ' + get(r, 'a1')
        m[0x86 + 8 * y] = ea + '; b alum_%s; nop' % ALU[y]
    m[0x34] = 'bal ixea; %s; b incm; nop' % clk(15)
    m[0x35] = 'bal ixea; %s; b decm; nop' % clk(15)
    m[0x36] = ea + '; b ldixn; lbu a1,0(PC)'
    for p in range(4):
        m[9 + 16 * p] = 'b addix; ' + ('move v1,' + P16[p] if p != 2 else 'lhu v1,0(XP)')
    m[0x21] = nn('v0') + '; b ldix; ' + clk(10, 1)
    m[0x22] = 'lhu a1,0(XP); b stw; ' + clk(16, 1)
    m[0x2a] = 'bal ldw; %s; b next_n; sh v0,0(XP)' % clk(16, 1)
    m[0x23] = 'lhu v0,0(XP); %s; b stix; addiu v0,v0,1' % clk(6, 1)
    m[0x2b] = 'lhu v0,0(XP); %s; b stix; addiu v0,v0,-1' % clk(6, 1)
    m[0xe5] = 'lhu v1,0(XP); b push; ' + clk(11, 1)
    m[0xe1] = 'bal pop; %s; b next_n; sh v0,0(XP)' % clk(10, 1)
    m[0xe9] = 'lhu v0,0(XP); b jpv; ' + clk(4, 1)
    m[0xf9] = 'lhu SP,0(XP); b next_n; ' + clk(6, 1)
    m[0xcb] = 'b ddcb; lbu v1,1(PC)'
    return m

# ---------------------------------------------------------------- ED 40 to BF: up to 4 instructions; 8 clocks counted

def make_ed():
    m = {op: 'b cs_ed; nop' for op in range(0x40, 0xc0)}
    for p in range(4):
        r = P16[p]
        m[0x42 + 16 * p] = 'b sbc16; move v1,' + r
        m[0x4a + 16 * p] = 'b adc16; move v1,' + r
        m[0x43 + 16 * p] = 'move a1,%s; b stw; %s' % (r, clk(12))
        m[0x4b + 16 * p] = 'bal ldw; %s; b next_n; move %s,v0' % (clk(12), r)
    for op in range(0x44, 0x80, 8):
        m[op] = 'move v1,A; b alu_sub; move A,zero'                     # NEG
        m[op + 1] = 'lbu at,@iff2(ZR); b retn; sb at,@iff1(ZR)'
        m[op + 2] = 'li at,%d; b next_n; sb at,@im(ZR)' % [0, 0, 1, 2][op >> 3 & 3]
    m[0x47] = 'sb A,@i(ZR); b next_n; ' + clk(1)
    m[0x4f] = 'b ldra; ' + clk(1)
    m[0x57] = 'b ldai; lbu A,@i(ZR)'
    m[0x5f] = 'b ldar; ' + clk(1)
    m[0x67] = 'b rrd; move a0,HL'
    m[0x6f] = 'b rld; move a0,HL'
    for op in (0xa0, 0xa8, 0xb0, 0xb8):
        m[op] = 'b ldx; move a0,HL'
    return m

# ---------------------------------------------------------------- the pieces that many use

JUMP_PAD = 11                   # "nop" in front of it, see here:
def shared():
    # next_n begins 8 bytes behind a round address (64) and next_f 32 bytes later, so bit 5 of ra says which it was
    raw('\t.p2align 6')
    begin = len(out)
    code('; '.join(['nop'] * JUMP_PAD))
    code('''
        # ---- the end of an instruction
        jr_taken:                               # PC is at the distance, and v0 has it
        subu WZ,PC,@PB
        addu WZ,WZ,v0
        addiu WZ,WZ,1
        wrap WZ
        clk 12,1
        jump:                                   # to WZ, 16 bits
        goto WZ,jfar''')
    fetch = '''
        next_%s:                                # %s
        lbu at,0(PC)
        bgez CLK,out_%s
        sll at,at,5
        addu T,at,TAB
        jalr ra,T
        addiu PC,PC,1'''
    assert sum(4 for line in out[begin:] if line.startswith('\t') and '/*' != line[1:3]) % 64 == 8
    code(fetch % ('n', 'F was not written', 'n'))
    code('''
        b next_f                                # nobody comes here
        nop''')
    code(fetch % ('f', 'F was written', 'f'))
    global counting
    counting = os.environ.get('COUNT') == '1'
    code('''
        # ---- jumps
        jrcc:                                   # at: does it jump?
        bnez at,jr_taken
        lb v0,0(PC)
        skip:
        addiu PC,PC,1
        b next_n
        clk 7,1
        jpcc:                                   # v0: does it jump to WZ?
        andi WZ,WZ,0xffff
        bnez v0,jump
        clk 10,1
        b next_n
        nop
        callcc:
        andi WZ,WZ,0xffff
        beqz v0,next_n
        clk 10,1
        clk 7,0
        callnn:
        subu v1,PC,@PB
        call:                                   # to WZ; v1: where it comes back to
        addiu SP,SP,-2
        wnear SP,call_far
        srl at,v1,8
        sb v1,0(a2)
        b jump
        sb at,1(a2)
        retcc:
        beqz v0,next_n
        nop
        bal pop
        clk 6,0
        b jump
        move WZ,v0
        # ---- the stack
        pop:                                    # -> v0; also changes v1, a2
        rnear2 SP,pop_far
        lbu v0,0(a2)
        lbu v1,1(a2)
        addiu SP,SP,2
        sll v1,v1,8
        jr ra
        or v0,v0,v1
        push:                                   # v1
        addiu SP,SP,-2
        wnear SP,push_far
        srl at,v1,8
        sb v1,0(a2)
        b next_n
        sb at,1(a2)
        # ---- bytes.  The clock is that of the end of the access
        sta:                                    # LD (a0),A with WZ
        addiu WZ,a0,1
        andi WZ,WZ,255
        sll at,A,8
        or WZ,WZ,at
        move a1,A
        wr8:                                    # a1 to a0
        wnear a0,wr8_far
        b next_n
        sb a1,0(a2)
        ldaw:                                   # LD A,(a0) with WZ
        addiu WZ,a0,1
        lda:
        rnear a0,lda_far
        b next_n
        lbu A,0(a2)
        rd8:                                    # the byte at a0 -> v0; keeps a3 and XP, not the other free ones
        rnear a0,rdfar
        jr ra
        lbu v0,0(a2)
        exx:
        move DE,v0
        clk 4,1
        b next_n
        move HL,v1
        # ---- behind DD, FD and ED
        ddgo:
        addu T,at,TAB
        addiu T,T,@DD
        clk 4,1
        jr T
        addiu PC,PC,1
        ixea:                                   # IX + d -> a0, WZ
        lb v0,0(PC)
        lhu WZ,0(XP)
        addiu PC,PC,1
        addu WZ,WZ,v0
        andi WZ,WZ,0xffff
        jr ra
        move a0,WZ
        edgo:
        beqz v0,cs_ed
        sll at,at,4
        addu T,at,TAB
        addiu T,T,@ED
        jr T
        addiu PC,PC,1
        # ---- sums.  v0: the result with its carry; a0: the two numbers, xor.  Then H is bit 4 of a0 ^ v0, C is bit 8,
        # and V is bit 7 against bit 8: a table of 32 bytes, and once more with N
        alu_adc:
        andi at,F,1
        xor a0,A,v1
        addu v0,A,v1
        b add
        addu v0,v0,at
        alu_add:
        xor a0,A,v1
        addu v0,A,v1
        add:
        move a1,TAB
        flags:
        xor a0,a0,v0
        srl a0,a0,4
        andi a0,a0,31
        addu a0,a0,a1
        lbu a0,@HVC(a0)
        andi A,v0,255
        addu at,A,TAB
        lbu F,@SZP(at)
        andi F,F,0xe8                           # without P
        b next_f
        or F,F,a0
        alu_sbc:
        andi at,F,1
        xor a0,A,v1
        subu v0,A,v1
        b sub
        subu v0,v0,at
        alu_sub:
        xor a0,A,v1
        subu v0,A,v1
        sub:
        b flags
        addiu a1,TAB,32
        alu_cp:                                 # X and Y are those of v1
        xor a0,A,v1
        subu v0,A,v1
        xor a0,a0,v0
        srl a0,a0,4
        andi a0,a0,31
        addu a0,a0,TAB
        lbu a0,@HVCN(a0)
        andi v0,v0,255
        addu at,v0,TAB
        lbu F,@SZP(at)
        andi v1,v1,0x28
        andi F,F,0xc0
        or F,F,v1
        b next_f
        or F,F,a0
        # INC and DEC: v0 is the new value; the carry stays
        incm:                                   # INC (a0), without the last 4 clocks and the fetch
        wnear a0,incm_far
        lbu v0,0(a2)
        addiu v0,v0,1
        sb v0,0(a2)
        andi v0,v0,255
        inc:
        andi F,F,1
        addu at,TAB,v0
        lbu at,@INCS(at)
        clk 4,1
        b next_f
        or F,F,at
        decm:
        wnear a0,decm_far
        lbu v0,0(a2)
        addiu v0,v0,-1
        sb v0,0(a2)
        andi v0,v0,255
        dec:
        andi F,F,1
        addu at,TAB,v0
        lbu at,@DECS(at)
        clk 4,1
        b next_f
        or F,F,at
        # ---- bits without a sum
        alu_and:
        and A,A,v1
        addu at,TAB,A
        lbu F,@SZP(at)
        b next_f
        ori F,F,0x10
        alu_xor:
        b alu_log
        xor A,A,v1
        alu_or:
        or A,A,v1
        alu_log:
        addu at,TAB,A
        b next_f
        lbu F,@SZP(at)
        rota:                                   # RLCA RRCA RLA RRA; at: the carry
        andi v0,A,0x28
        or F,F,at
        or F,F,v0
        b next_f
        clk 4,1
        bitm:                                   # BIT (HL); a3: the bit
        rnear HL,bitm_far
        lbu v0,0(a2)
        clk 4,0
        bitz:
        and v0,v0,a3
        srl v1,WZ,8
        bit:                                    # v0: the bit; v1 has X and Y
        andi F,F,1
        andi v1,v1,0x28
        or F,F,v1
        ori F,F,0x10
        beqz v0,1f
        andi v0,v0,0x80
        b next_f
        or F,F,v0
        1:
        b next_f
        ori F,F,0x44
        # ---- words
        ldw:                                    # at the address at PC -> v0
        nn a0
        addiu PC,PC,2
        andi a0,a0,0xffff
        addiu WZ,a0,1
        rnear2 a0,ldw_far
        lbu v0,0(a2)
        lbu v1,1(a2)
        sll v1,v1,8
        jr ra
        or v0,v0,v1
        stw:                                    # a1 to the address at PC
        nn a0
        addiu PC,PC,2
        andi a0,a0,0xffff
        addiu WZ,a0,1
        wnear a0,stw_far
        srl at,a1,8
        sb a1,0(a2)
        b next_n
        sb at,1(a2)
        add16:                                  # v0 + v1 -> a0, F, WZ
        addu a0,v0,v1
        addiu WZ,v0,1
        xor v0,v0,v1
        xor v0,v0,a0
        srl v0,v0,8
        andi v0,v0,0x10
        srl v1,a0,8
        andi at,v1,0x28
        andi F,F,0xc4
        or F,F,v0
        or F,F,at
        srl v1,v1,8
        jr ra
        or F,F,v1
        djnz:                                   # it jumps; v0: the distance, at: -2
        bne v0,at,jr_taken
        lui at,@FAR16
        movn at,zero,LW                         # a loop is looked for: CLK is that much larger
        subu at,at,CLK
        # to itself: B - 1 rounds more, or as many as fit in front of the end of the piece
        addiu v1,at,-@DJ12
        blez v1,jr_taken
        li at,@DJ13
        divu zero,v1,at
        srl v1,BC,8
        addiu v1,v1,-1
        mflo a0
        sltu a1,a0,v1
        movn v1,a0,a1
        mul a0,v1,at
        sll v1,v1,8
        subu BC,BC,v1
        b jr_taken
        addu CLK,CLK,a0''')

def rare():
    code('# ---- what fewer programs use')
    for r in 'bdh':
        code('put_%s:; sll v0,v0,8; b next_f; or %s,%s,v0' % (r, PAIR[r], PAIR[r]))
    for r in 'cel':
        code('put_%s:; b next_f; or %s,%s,v0' % (r, PAIR[r], PAIR[r]))
    code('''
        # ---- shifts: v1 -> v0 and F
        sh_rlc:
        srl at,v1,7
        sll v0,v1,1
        or v0,v0,at
        b shf
        andi v0,v0,255
        sh_rrc:
        andi at,v1,1
        sll v0,at,7
        srl v1,v1,1
        b shf
        or v0,v0,v1
        sh_rl:
        andi v0,F,1
        srl at,v1,7
        sll v1,v1,1
        or v0,v0,v1
        b shf
        andi v0,v0,255
        sh_rr:
        andi v0,F,1
        sll v0,v0,7
        andi at,v1,1
        srl v1,v1,1
        b shf
        or v0,v0,v1
        sh_sla:
        srl at,v1,7
        sll v0,v1,1
        b shf
        andi v0,v0,255
        sh_sra:
        andi at,v1,1
        sll v0,v1,24
        sra v0,v0,25
        b shf
        andi v0,v0,255
        sh_sll:
        srl at,v1,7
        sll v0,v1,1
        ori v0,v0,1
        b shf
        andi v0,v0,255
        sh_srl:
        andi at,v1,1
        srl v0,v1,1
        shf:
        addu F,TAB,v0
        lbu F,@SZP(F)
        jr ra
        or F,F,at
        # ---- CB with (HL); in the far memory, or while a loop is looked for, z80.h does it
        shm:                                    # t0: which shift
        wnear HL,cs_rmw
        lbu v1,0(a2)
        jalr t0
        clk 7,0
        b next_f
        sb v0,0(a2)
        resm:                                   # a3: what stays
        wnear HL,cs_rmw
        lbu v0,0(a2)
        clk 7,0
        and v0,v0,a3
        b next_n
        sb v0,0(a2)
        setm:                                   # a3: the bit
        wnear HL,cs_rmw
        lbu v0,0(a2)
        clk 7,0
        or v0,v0,a3
        b next_n
        sb v0,0(a2)
        # ---- DD CB d op.  v1: op; only BIT, RES and SET without a register
        ddcb:
        andi at,v1,0xc7
        addiu at,at,-0x46
        bltz at,cs_dd
        andi v0,at,0x3f
        bnez v0,cs_dd
        lhu WZ,0(XP)
        lb v0,0(PC)
        li a3,1
        addu WZ,WZ,v0
        srl v0,v1,3
        andi v0,v0,7
        sllv a3,a3,v0
        andi WZ,WZ,0xffff
        move a0,WZ
        addiu PC,PC,2
        bnez at,1f
        clk 15,1
        bal rd8
        nop
        b bitz
        clk 1,0
        1:
        wnear a0,cs_ddcb,v0
        lbu v0,0(a2)
        clk 4,0
        andi v1,v1,0x40
        bnez v1,2f
        or v0,v0,a3
        xor v0,v0,a3
        2:
        b next_n
        sb v0,0(a2)
        ldixn:                                  # LD (IX+d),n
        b wr8
        addiu PC,PC,1
        addix:
        bal add16
        lhu v0,0(XP)
        clk 11,1
        b next_f
        sh a0,0(XP)
        ldix:
        addiu PC,PC,2
        stix:
        b next_n
        sh v0,0(XP)''')

def far_jumps():
    code('''
        # ---- jumps that are looked at
        jpv:                                    # to v0, and WZ stays
        goto v0,jfar2
        b next_n
        nop
        retn:
        bal pop
        clk 6,0
        lbu at,@INT(ZR)                         # it can have switched interrupts on
        beqz at,jump
        move WZ,v0
        jfar:                                   # plan looks at PC
        andi WZ,WZ,0xffff
        addu PC,WZ,ZR
        jfar2:
        bnez LW,out_n
        nop
        bal cancel
        nop
        b out_n
        nop''')

def rare2():
    code('''
        exsp:                                   # EX (SP),HL
        exsp2
        lbu WZ,0(a2)
        lbu at,1(a2)
        sb HL,0(a2)
        srl v0,HL,8
        sb v0,1(a2)
        sll at,at,8
        or WZ,WZ,at
        clk 19,1
        b next_n
        move HL,WZ
        # ---- SCF and CCF: X and Y are those of A, and of F too, if the instruction before did not write F.  v1: F
        scf:
        b 1f
        li a0,1
        ccf:
        andi at,F,1
        sll v0,at,4
        xori a0,at,1
        or a0,a0,v0
        1:
        andi at,ra,0x20
        movz v1,A,at
        or v1,v1,A
        andi v1,v1,0x28
        andi F,F,0xc4
        or F,F,v1
        or F,F,a0
        b next_f
        clk 4,1
        # ---- ADC HL and SBC HL: v1
        adc16:
        andi at,F,1
        addu a0,HL,v1
        addu a0,a0,at
        b 1f
        move a1,zero
        sbc16:
        andi at,F,1
        subu a0,HL,v1
        subu a0,a0,at
        li a1,2
        1:
        addiu WZ,HL,1
        xor v0,HL,v1
        xor v0,v0,a0
        srl v0,v0,12
        andi v0,v0,31
        addu v0,v0,TAB
        lbu v0,@HVC(v0)
        andi HL,a0,0xffff
        srl v1,HL,8
        andi F,v1,0xa8
        sltiu at,HL,1
        sll at,at,6
        or F,F,at
        or F,F,a1
        or F,F,v0
        b next_f
        clk 7,0
        # ---- LD A,I and LD A,R, LD R,A
        ldai:
        b 1f
        clk 1,0
        ldar:
        bnez LW,2f
        nop
        bal cancel
        nop
        2:
        lw v0,@RC(sp)
        andi at,CLK,1023
        addu v0,v0,at
        lbu A,@r(ZR)
        andi v0,v0,127
        andi A,A,128
        or A,A,v0
        1:
        andi F,F,1
        andi at,A,0xa8
        or F,F,at
        sltiu at,A,1
        sll at,at,6
        or F,F,at
        lbu at,@iff2(ZR)
        sltu at,zero,at
        sll at,at,2
        b next_f
        or F,F,at
        ldra:
        bnez LW,1f
        nop
        bal cancel
        nop
        1:
        andi at,CLK,1023
        subu at,A,at
        sw at,@RC(sp)
        b next_n
        sb A,@r(ZR)
        # ---- RRD and RLD; a0: HL
        rrd:
        bal rd8
        clk 3,0
        andi at,A,15
        sll at,at,4
        srl a1,v0,4
        or a1,a1,at
        b 1f
        andi v0,v0,15
        rld:
        bal rd8
        clk 3,0
        andi at,A,15
        sll a1,v0,4
        or a1,a1,at
        andi a1,a1,255
        srl v0,v0,4
        1:
        andi A,A,0xf0
        or A,A,v0
        addiu WZ,HL,1
        move a0,HL
        bal wrany
        clk 7,0
        andi F,F,1
        addu at,TAB,A
        lbu at,@SZP(at)
        b next_f
        or F,F,at''')

def block():
    code('''
        # ---- LDI LDD LDIR LDDR, one round; a0: HL.  Bits 7 and 8 of T are bits 3 (down) and 4 (again) of the operation
        # byte
        ldx_rd:
        bal rdfar
        clk 3,0
        clk -3,0
        b 1f
        move a1,v0
        ldx_wr:
        sw T,@S_W(sp)
        sw a1,@S_V(sp)
        bal wrfar
        move a0,DE
        lw T,@S_W(sp)
        b 2f
        lw a1,@S_V(sp)
        ldx:
        sltiu at,a0,0x2000
        beqz at,ldx_rd
        addu a2,a0,ZR
        lbu a1,0(a2)
        1:
        sltu at,DE,LW
        clk 6,0
        beqz at,ldx_wr
        addu a2,DE,ZR
        sb a1,0(a2)
        2:
        clk 2,0
        andi at,T,0x80
        srl v1,at,6
        subu v1,zero,v1
        addiu v1,v1,1
        addu HL,HL,v1
        andi HL,HL,0xffff
        addu DE,DE,v1
        andi DE,DE,0xffff
        addiu BC,BC,-1
        andi BC,BC,0xffff
        andi F,F,0xc1
        addu v0,a1,A
        andi at,v0,8
        or F,F,at
        sll v0,v0,4
        andi v0,v0,0x20
        beqz BC,next_f
        or F,F,v0
        andi at,T,0x100
        beqz at,next_f
        ori F,F,4
        addiu PC,PC,-2
        subu v1,PC,ZR
        addiu WZ,v1,1
        srl v1,v1,8
        andi v1,v1,0x28
        andi F,F,0xd7
        or F,F,v1
        b next_f
        clk 5,0''')

def far_bits():
    code('''
        bitm_far:
        move a0,HL
        bal rdfar
        clk 3,0
        and at,v0,a3
        bnez at,bitf
        lbu v1,0(PC)
        xori v1,v1,0xca
        beqz v1,poll
        nop
        bitf:
        b bitz
        clk 1,0
        # The bit is 0.  Is JP Z back to here behind it, and is it the FM chip?  The bit stays 0 until FMU, so all
        # rounds that read before it are added at once, as far as they fit into the piece (while a loop is looked for
        # none does: CLK is too large)
        poll:
        lbu v1,2(PC)
        lbu t0,1(PC)
        sll v1,v1,8
        or t0,t0,v1                             # where it jumps to
        subu v1,PC,ZR
        addiu v1,v1,-2
        bne v1,t0,bitf
        srl at,HL,13
        addiu at,at,-2
        bnez at,bitf
        lw v1,@FMU(sp)
        now t2,t1
        subu v1,v1,t2
        addiu v1,v1,-1                          # so long until the last read that is the same
        subu t1,zero,t1                         # and so long until the end of the piece
        slt at,v1,t1
        movn t1,v1,at
        blez t1,bitf
        li at,@POLL_TIME
        divu zero,t1,at
        li v1,@POLL
        mflo at
        movn WZ,t0,at                           # as behind the jump
        mul v1,v1,at
        b bitf
        addu CLK,CLK,v1''')

def far_memory():
    code('''
        # ---- INC (a0) and DEC (a0) in the far memory, or while a loop is looked for
        incm_far:
        b 1f
        li at,1
        decm_far:
        li at,-1
        1:
        sw at,@S_W(sp)
        bal rdany
        move a3,a0
        lw at,@S_W(sp)
        move a0,a3
        sw v0,@S_V(sp)
        addu a1,v0,at
        andi a1,a1,255
        bal wrany
        clk 4,0
        clk -4,0
        lw v0,@S_V(sp)
        lw at,@S_W(sp)
        addu v0,v0,at
        bltz at,dec
        andi v0,v0,255
        b inc
        nop
        rdany:                                  # a byte as a function: also when it is near
        rnear a0,rdfar
        jr ra
        lbu v0,0(a2)
        wrany:
        wnear a0,wrfar
        jr ra
        sb a1,0(a2)''')

def genesis():
    """the bus of the Z80 in the Genesis, behind the first 8 KiB"""
    code('''
        # ---- reads: a0 -> v0
        lda_hl:
        move a0,HL
        clk 7,1
        lda_far:
        bal rdfar
        nop
        b next_n
        move A,v0
        rdfar:
        srl at,a0,13
        addiu at,at,-2
        bnez at,rd_other
        lw v0,@WIN(sp)
        now v1,v0                               # do we know the status?
        lw at,@FMU(sp)
        sw CLK,@PFM(sp)
        subu at,v1,at
        bgez at,rd_fm
        lw at,@FMB(sp)                          # and is the chip still busy?
        lw v0,@FMV(sp)
        subu v1,v1,at
        srl v1,v1,24
        andi v1,v1,128
        jr ra
        or v0,v0,v1
        rd_other:                               # at: -1 the memory again; 1 nothing, but from 7F00 on as the window
        bltz at,rd_again
        addiu at,at,-2
        bgez at,rd_window
        sltiu at,a0,0x7f00
        beqz at,rd_far
        nop
        jr ra
        li v0,255
        rd_window:                              # WIN: where the plain program in the window begins, or 0
        beqz v0,rd_slow
        andi v1,a0,0x7fff
        xori v1,v1,1
        addu v0,v0,v1
        lbu v0,0(v0)
        detour:                                 # the time of the other bus, 50 master clocks; keeps v0 and a0
        lhu at,@DETOURS(ZR)
        lw v1,@BASE(sp)
        addiu at,at,1
        sh at,@DETOURS(ZR)
        lw at,@END(sp)
        addiu v1,v1,5
        subu at,v1,at
        sltiu at,at,15
        bnez at,1f
        clk 3,0
        addiu v1,v1,-15
        clk 1,0
        1:
        jr ra
        sw v1,@BASE(sp)
        rd_slow:
        look
        lw t1,@FASTP(sp)
        lw t2,@DMA(t1)
        bnez t2,rd_dma
        lhu v0,@BANK(ZR)
        rd_plain:                               # plain program?  t2: 0 if DMA did not have the bus
        andi v1,a0,0x7fff
        sll v0,v0,15
        or t0,v0,v1
        lw at,%got(cart)(gp)
        lw v1,@PLAIN(at)
        sltu a2,t0,v1
        beqz a2,rd_far
        lw at,@ROM(at)
        ori a2,v0,0x7fff
        addu v0,v0,at
        sltu a2,a2,v1                           # all that the window shows?
        movz v0,zero,a2
        movn v0,zero,t2
        sw v0,@WIN(sp)
        xori t0,t0,1
        addu t0,t0,at
        lbu v0,0(t0)
        ori at,zero,0xffff
        b detour
        sh at,@OPEN(ZR)
        rd_again:
        andi v0,a0,0x1fff
        addu v0,v0,ZR
        jr ra
        lbu v0,0(v0)
        # DMA had the bus since the Z80 was here last: did it already, or not yet?
        rd_dma:
        now v1,t0
        addiu v1,v1,-45
        lw at,@FROM(t1)
        subu at,v1,at
        bltz at,rd_plain
        lw at,@TO(t1)
        subu at,v1,at
        bgez at,rd_plain
        nop
        rd_far:
        lw t9,%call16(z80_far_read)(gp)
        b farcall
        li t0,45
        rd_fm:                                  # ask the chip; v1: the clock
        lw t9,%call16(sound_fm_ask)(gp)
        sltiu at,LW,1
        sll at,at,2
        andi a0,a0,3
        or a0,a0,at
        move a1,v1
        sw ra,@S_RA2(sp)
        bal cc
        addiu a2,sp,@TARGET
        lw ra,@S_RA2(sp)
        bnez LW,1f
        lw t1,@FASTP(sp)
        lw at,@LEVEL(t1)
        sw zero,@STEPS(t1)                      # a round begins behind it, not before it, and none ends with it
        sw zero,@P_PC(t1)
        addiu at,at,-1
        sw at,@LEVEL(t1)
        1:
        jr ra
        nop

        # ---- writes: a1 to a0
        wr8_far:
        addiu ra,TAB,next_n-z80_table
        wrfar:                                  # keeps no free register, and not T
        srl at,a0,13
        addiu at,at,-2
        bnez at,wr_other
        andi t0,a0,1
        look
        now a2,v1
        beqz t0,wr_address
        lw t9,%call16(sound_fm)(gp)
        lw at,@FMA(sp)                          # it is busy now; the flags stay if it is no register of a timer
        andi a0,a0,3
        addiu v1,a2,@BUSY_TIME
        bnez at,chip
        sw v1,@FMB(sp)
        sw a2,@FMU(sp)
        chip:                                   # a write to a chip: t9; S_RA2: where it comes back to
        jalr t9
        sw WZ,@S_WZ(sp)
        lw gp,@S_GP(sp)
        lw TAB,@S_TAB(sp)
        lw ra,@S_RA2(sp)
        lw WZ,@S_WZ(sp)
        move T,TAB
        jr ra
        li LW,0x1fff
        wr_address:                             # FMA: 0 for the registers of the timers, 24 to 27, or if nobody knows
        andi at,a1,0xfc
        xori at,at,0x24
        andi a0,a0,3
        b chip
        sw at,@FMA(sp)
        wr_other:
        bltz at,wr_memory
        sltiu at,a0,0x6100
        bnez at,wr_bank
        sltiu at,a0,0x7f00
        beqz at,wr_window
        nop
        jr ra
        nop
        wr_bank:                                # nine writes, the lowest bit first
        look
        lhu v0,@BANK(ZR)
        andi v1,a1,1
        sll v1,v1,8
        srl v0,v0,1
        or v0,v0,v1
        sw zero,@WIN(sp)
        jr ra
        sh v0,@BANK(ZR)
        wr_window:
        look
        ori v0,a0,6                             # 7F11, 13, 15, 17: the PSG
        addiu v0,v0,-0x7f17
        bnez v0,wr_far
        lw at,@FASTP(sp)
        lw at,@DMA(at)
        bnez at,wr_far
        sw ra,@S_RA2(sp)
        bal detour
        move a0,a1
        now a1,v1
        b chip
        lw t9,%call16(sound_psg)(gp)
        wr_far:
        lw t9,%call16(z80_far_write)(gp)
        b farcall
        li t0,45
        wr_memory:                              # the memory again, its last byte, or while a loop is looked for
        andi a0,a0,0x1fff
        bnez LW,1f
        addu a2,a0,ZR
        lbu v1,0(a2)
        lw t1,@FASTP(sp)
        sll v1,v1,16
        or v1,v1,a0
        sw ra,@S_RA2(sp)
        bal log
        lw v0,@LOGGED(t1)
        lw ra,@S_RA2(sp)
        1:
        jr ra
        sb a1,0(a2)
        log:                                    # v1: what was there and where; v0: how many there are
        sltiu at,v0,@LOGS
        beqz at,cancel
        sll at,v0,2
        addu at,at,t1
        sw v1,@LOG(at)
        addiu v0,v0,1
        jr ra
        sw v0,@LOGGED(t1)

        # ---- words.  Not in the first 8 KiB, or while a loop is looked for
        pop_far:
        move a0,SP
        addiu SP,SP,2
        andi SP,SP,0xffff
        ldw_far:
        lw t9,%call16(z80_far_read16)(gp)
        b farcall
        li t0,90
        call_far:
        bal pushfar
        nop
        b jump
        nop
        push_far:
        bal pushfar
        nop
        b next_n
        nop
        stw_far:
        lw t9,%call16(z80_far_write16)(gp)
        bal wrword
        nop
        b next_n
        nop
        pushfar:                                # v1; SP is two less already
        andi SP,SP,0xffff
        move a0,SP
        lw t9,%call16(z80_far_push)(gp)
        move a1,v1
        wrword:                                 # a1 to a0; t9 does it in the far memory
        bnez LW,farcall
        li t0,90
        sltiu at,a0,0x1fff
        beqz at,farcall
        addu a2,a0,ZR
        lbu v1,0(a2)
        lbu at,1(a2)
        lw t1,@FASTP(sp)
        sll at,at,8
        or v1,v1,at
        sll v1,v1,16
        or v1,v1,a0
        ori v1,v1,0x8000                        # it is a word
        sw ra,@S_RA2(sp)
        bal log
        lw v0,@LOGGED(t1)
        lw ra,@S_RA2(sp)
        srl at,a1,8
        sb a1,0(a2)
        jr ra
        sb at,1(a2)

        # ---- C.  farcall: a function of z80_mips.h (t9; a0, a1) that does an access with its time; t0: that time
        # without the other bus.  It can change the bank, the interrupt and what DMA does, so the piece ends here
        farcall:
        look
        now v0,v1
        subu v0,v0,t0
        sw ra,@S_RA2(sp)
        bal cc
        sw v0,@CLOCK(ZR)
        lw at,@CLOCK(ZR)
        lw ra,@S_RA2(sp)
        andi CLK,CLK,1023
        sw at,@BASE(sp)
        sw at,@END(sp)
        sw at,@FMU(sp)
        sw zero,@FMA(sp)                        # it can have been a word for the FM chip
        jr ra
        sw zero,@WIN(sp)
        cc:                                     # calls t9, and keeps what C may change
        sw ra,@S_RA(sp)
        sw WZ,@S_WZ(sp)
        sw T,@S_T(sp)
        sw LW,@S_LW(sp)
        sw XP,@S_XP(sp)
        jalr t9
        sw a3,@S_A3(sp)
        lw gp,@S_GP(sp)
        lw ra,@S_RA(sp)
        lw TAB,@S_TAB(sp)
        lw WZ,@S_WZ(sp)
        lw T,@S_T(sp)
        lw LW,@S_LW(sp)
        lw XP,@S_XP(sp)
        jr ra
        lw a3,@S_A3(sp)''')

def piece_over():
    code('''
        # ---- a piece is over
        out_n:
        b out
        move QV,zero
        out_f:
        move QV,F
        out:
        beqz LW,probe
        nop
        harvest:                                # the fetches go to RC, the clock to a0
        andi a1,CLK,1023
        lw v0,@RC(sp)
        subu CLK,CLK,a1
        addu v0,v0,a1
        sw v0,@RC(sp)
        now a0,v0''')

def plan():
    code('''
        # ---- what comes next?  a0: the clock; QV; T
        plan:
        lw v0,@TARGET(sp)
        lbu v1,@INT(ZR)
        subu a1,v0,a0                           # a1: how far
        blez a1,leave
        move v0,zero
        bnez v1,plan_int
        subu v1,PC,ZR
        plan2:
        sltiu at,v1,@LIMIT
        beqz at,plan_high
        lw t1,@FASTP(sp)
        lw v0,@NEXT(t1)
        subu v0,v0,a0
        srl at,v0,@MOST_BITS                    # it is over, or from another time (more than WAIT_MOST away)
        bnez at,probe_begin
        slt at,v0,a1
        movn a1,v0,at''')

def piece_begins():
    code('''
        plan3:
        ori v0,zero,@PIECE
        slt at,v0,a1
        movn a1,v0,at
        plan4:                                  # the piece: a1 master clocks, rounded up to whole clocks
        addu v0,a0,a1
        sw v0,@END(sp)
        addiu v0,a1,14
        ori v1,zero,0x8889                      # a 15th
        mul v0,v0,v1
        srl v0,v0,19
        sll v1,v0,4
        subu v1,v1,v0
        addu v1,a0,v1
        sw v1,@BASE(sp)
        sll v0,v0,10
        beqz LW,probe_arm
        subu CLK,zero,v0
        go:                                     # as next_..., but from QV
        lbu at,0(PC)
        sltiu ra,QV,1
        sll at,at,5
        addu T,at,TAB
        sll ra,ra,5
        jr T
        addiu PC,PC,1''')

def plan2():
    code('''
        plan_high:                              # v1: PC.  Up to 1FF8 no more than one byte in 3 clocks
        li at,0x1ff8
        subu at,at,v1
        blez at,leave
        li v0,1
        li v0,45
        mul v0,v0,at
        slt at,v0,a1
        b plan3
        movn a1,v0,at
        plan_int:                               # the interrupt was asked for in this picture.  v1: PC
        lw v0,@INT_END(ZR)
        subu v0,v0,a0
        blez v0,1f
        addiu at,v0,-@LINE
        bgtz at,2f
        slt t0,at,a1
        lbu t0,@iff1(ZR)                        # it is now
        beqz t0,3f                              # EI and RETN end the piece
        addiu t0,TAB,@OP_EI
        bne T,t0,interrupt
        nop
        li a1,1                                 # behind EI: one instruction first
        3:
        sltiu at,v1,@LIMIT
        bnez at,plan3
        nop
        b plan_high
        nop
        1:                                      # it is over
        b plan2
        sb zero,@INT(ZR)
        2:                                      # it comes
        b plan2
        movn a1,at,t0
        interrupt:                              # mode 1, or 0 with FF on the bus: RST 38; the rest is for z80.h
        lbu at,@im(ZR)
        sltiu at,at,2
        beqz at,leave
        li v0,1
        addiu at,TAB,@OP_57
        beq T,at,leave
        addiu at,TAB,@OP_5F
        beq T,at,leave
        addiu a2,SP,-2
        sltiu at,a2,0x1fff
        beqz at,leave
        lw v1,@RC(sp)
        move SP,a2
        addu a2,a2,ZR
        addiu v1,v1,1
        sw v1,@RC(sp)
        subu v1,PC,ZR
        sb v1,0(a2)
        srl v1,v1,8
        sb v1,1(a2)
        sh zero,@iff1(ZR)
        li WZ,0x38
        addiu PC,ZR,0x38
        addiu a0,a0,195
        move QV,zero
        b plan
        move T,TAB''')

def back():
    code('''
        # ---- an instruction for z80.h: back in front of it
        cs_ddcb:
        addiu PC,PC,-2
        clk -15,-1
        cs_dd:
        clk -4,-1
        b cs
        addiu PC,PC,-2
        cs_rmw:
        li v0,1
        cs_ed:                                  # v0: 0 if the second byte was not taken yet
        subu PC,PC,v0
        clk -8,-2
        cs1:
        addiu PC,PC,-1
        cs:
        move QV,zero                            # it matters for SCF and CCF only, and they are not among them
        bnez LW,1f
        addiu T,TAB,@OP_EI                      # it is the turn of this instruction, not of an interrupt: as behind EI
        bal cancel
        nop
        1:
        andi a1,CLK,1023
        lw v0,@RC(sp)
        addu v0,v0,a1
        sw v0,@RC(sp)
        now a0,v0
        li v0,1

        # ---- back to the caller with v0; a0: the clock; RC, QV, T
        leave:
        sw a0,@CLOCK(ZR)
        lw v1,@RC(sp)
        lbu at,@r(ZR)
        andi v1,v1,127
        andi at,at,128
        or at,at,v1
        sb at,@r(ZR)
        subu at,T,TAB                           # EI, LD A,I, LD A,R?  The last two are 0x80 apart
        li v1,@OP_EI
        beq at,v1,left_ei
        sh zero,@ei(ZR)
        addiu at,at,-@OP_57
        andi at,at,0xff7f
        beqz at,left_ir
        sb QV,@q(ZR)
        leave2:
        sb A,@a(ZR)
        sb F,@f(ZR)
        sh BC,@c(ZR)
        sh DE,@e(ZR)
        sh HL,@l(ZR)
        sh SP,@sp(ZR)
        subu PC,PC,@PB
        sh PC,@pc(ZR)
        sh WZ,@wz(ZR)
        refuse:''')
    for i, r in enumerate(SAVED):
        code('lw %s,%d(sp)' % (r, SAVES + 4 * i))
    code('''
        jr ra
        addiu sp,sp,%d''' % FRAME)

def corners():
    code('''
        # ---- the ends of a run with something special
        left_ei:
        li at,1
        sb at,@ei(ZR)
        b leave2
        sb QV,@q(ZR)
        left_ir:
        li at,1
        b leave2
        sb at,@ldair(ZR)
        special:                                # at: ei + 256 * ldair, or something else
        lbu at,@halted(ZR)
        lhu v1,@nmi(ZR)
        xor v0,QV,F
        movz v0,zero,QV
        or at,at,v0
        or at,at,v1
        lbu v0,@ei(ZR)
        lbu v1,@ldair(ZR)
        and t0,v0,v1                            # both: no program leaves that either
        or at,at,t0
        addiu T,TAB,@OP_EI
        addiu t0,TAB,@OP_57
        movz T,t0,v0
        beqz at,begins
        nop
        b refuse
        li v0,1''')

def registers():
    code('''
        lbu v0,@r(ZR)
        sw v0,@RC(sp)
        lbu A,@a(ZR)
        lbu F,@f(ZR)
        lhu BC,@c(ZR)
        lhu DE,@e(ZR)
        lhu HL,@l(ZR)
        lhu SP,@sp(ZR)
        lhu PC,@pc(ZR)
        lhu WZ,@wz(ZR)
        addu PC,PC,@PB
        lbu QV,@q(ZR)
        move T,TAB
        lbu at,@halted(ZR)                      # anything special?  Halted, NMI, a prefix, a Q that no program leaves
        lhu v0,@nmi(ZR)
        xor v1,QV,F
        movz v1,zero,QV
        or at,at,v0
        or at,at,v1
        lhu v0,@ei(ZR)                          # with ldair: behind EI, LD A,I or LD A,R
        or at,at,v0
        bnez at,special
        li LW,0x1fff''')

def entry():
    raw('\t.globl z80_mips\n\t.ent z80_mips\n\t.type z80_mips,@function')
    code('''
        # ---- int z80_mips(uint32_t clock)
        z80_mips:''')
    raw('\t.cpload $25')
    code('addiu sp,sp,-%d' % FRAME)
    for i, r in enumerate(SAVED):
        code('sw %s,%d(sp)' % (r, SAVES + 4 * i))
    code('''
        lw ZR,%got(md)(gp)
        lui at,@ZRAM16
        addu ZR,ZR,at
        addiu TAB,t9,z80_table-z80_mips
        sw TAB,@S_TAB(sp)
        sw gp,@S_GP(sp)
        sw a0,@TARGET(sp)
        lw at,%got(z80_fast)(gp)
        sw at,@FASTP(sp)''')
    registers()
    code('''
        begins:
        move CLK,zero
        lw a0,@CLOCK(ZR)
        sw zero,@FMA(sp)
        sw zero,@WIN(sp)
        b plan
        sw a0,@FMU(sp)''')
    raw('\t.end z80_mips')

def probe(arm, known):
    """arm: what else has to be done when a look begins.  known: behind it, a0 is the clock, and a1 has to be for how
    long nothing else happens; t0: 0 if the loop has asked a chip for its status"""
    snap = [('PC', 'P_PC'), ('A', 'P_A'), ('F', 'P_F'), ('QV', 'P_Q'), ('BC', 'P_BC'), ('DE', 'P_DE'), ('HL', 'P_HL'),
            ('SP', 'P_SP'), ('CLK', 'P_CLK')]
    # each with its neighbours; md.z80.wz stands still, i is meant
    words = [('ix', 'P_IX'), ('bc2', 'P_BC2'), ('hl2', 'P_HL2'), ('wz', 'P_I'), ('iff1', 'P_IFF')]
    code('''
        # ---- waiting loops
        probe_begin:                            # from plan: a look is due
        slti at,a1,@LEAST
        bnez at,plan3
        nop
        b plan3
        move LW,zero
        probe_arm:                              # behind plan: CLK gets so large that each instruction comes to "probe"
        ''' + arm + '''
        lui at,@FAR16
        addu CLK,CLK,at
        lw v0,@BASE(sp)
        nowindow
        lui at,@FARB16
        subu v0,v0,at
        sw v0,@BASE(sp)
        lw t1,@FASTP(sp)
        li at,@PROBE
        sw at,@STEPS(t1)
        sw zero,@LEVEL(t1)
        snap:                                   # write all down
        andi WZ,WZ,0xffff
        sw WZ,@P_WZ(t1)''')
    for r, o in snap:
        code('sw %s,@%s(t1)' % (r, o))
    for r, o in words:
        code('lw at,@%s(ZR); sw at,@%s(t1)' % (r, o))
    code('''
        sw zero,@LOGGED(t1)
        b go
        sw zero,@PFM(sp)
        probe:                                  # between two instructions
        lw t1,@FASTP(sp)
        lui at,@FAR16
        subu v0,CLK,at
        bgez v0,probe_stop                      # the piece is over
        lw v0,@P_PC(t1)
        lw v1,@STEPS(t1)
        beq v0,PC,same
        addiu v1,v1,-1
        differs:
        bgez v1,go
        sw v1,@STEPS(t1)
        lw v0,@LEVEL(t1)                        # so far nothing: now from here, and longer
        li v1,@PROBE
        addiu v0,v0,1
        sllv v1,v1,v0
        slti at,v0,@LEVELS
        beqz at,probe_stop
        sw v1,@STEPS(t1)
        b snap
        sw v0,@LEVEL(t1)
        probe_stop:
        bal cancel
        nop
        b harvest
        nop
        same:                                   # is it, really?  v1 is kept
        lw v0,@P_A(t1)''')
    regs = [r for r in snap[1:-1]]
    for (r, _), (_, o) in zip(regs, regs[1:] + [('WZ', 'P_WZ')]):
        code('bne v0,%s,differs; lw v0,@%s(t1)' % (r, o))
    code('andi at,WZ,0xffff; bne v0,at,differs; lw v0,@%s(t1)' % words[0][1])
    for i, (r, o) in enumerate(words):
        then = 'lw v0,@%s(t1)' % words[i + 1][1] if i + 1 < len(words) else 'lw t2,@LOGGED(t1)'
        code('lw at,@%s(ZR); nop; bne v0,at,differs; %s' % (r, then))
    code('''
        # the memory: for each write either the old value is there again, or there was one before it at the same place.
        # Then the first write to each place had the value of the start, and it is there again
        sll t2,t2,2
        addu t2,t2,t1
        move a2,t1
        1:
        beq a2,t2,found
        lhu a0,@LOG(a2)
        andi at,a0,0x1fff
        addu at,at,ZR
        lbu v0,0(at)
        lbu a1,1(at)
        sll a1,a1,8
        andi t0,a0,0x8000                       # a word?
        movz a1,zero,t0
        or v0,v0,a1
        lhu a1,@LOG+2(a2)
        beq v0,a1,3f
        move a3,t1
        2:
        beq a3,a2,differs
        lhu v0,@LOG(a3)
        bne v0,a0,2b
        addiu a3,a3,4
        3:
        b 1b
        addiu a2,a2,4
        found:                                  # a3: a round, in the units of CLK
        lw at,@P_CLK(t1)
        lw t0,@PFM(sp)
        subu a3,CLK,at
        sltu t0,t0,at                           # 0: it asked for the status
        bal cancel
        nop
        now a0,v0
        ''' + known + '''
        blez a1,harvest
        srl v0,a3,10
        sll v1,v0,4
        subu v1,v1,v0                           # its time
        divu zero,a1,v1
        andi a3,a3,1023                         # and its fetches
        li at,@WAIT_LEAST
        sw at,@WAIT(t1)
        lw v0,@RC(sp)
        andi a1,CLK,1023
        mflo a2                                 # rounds
        addu v0,v0,a1
        mul a3,a3,a2
        mul v1,v1,a2
        addu v0,v0,a3
        sw v0,@RC(sp)
        addu a0,a0,v1                           # it can be more than fits in CLK
        addu at,a0,at
        b plan
        sw at,@NEXT(t1)
        cancel:                                 # no more looking for now; changes at, v0, v1, t1
        lw t1,@FASTP(sp)
        lw v1,@BASE(sp)
        lui at,@FAR16
        subu CLK,CLK,at
        lui at,@FARB16
        addu v1,v1,at
        sw v1,@BASE(sp)
        sra at,CLK,10
        sll v0,at,4
        subu v0,v0,at
        addu v1,v1,v0
        lw at,@WAIT(t1)
        li LW,0x1fff
        addu v1,v1,at
        sw v1,@NEXT(t1)
        sll at,at,1
        lui v0,@MOST16
        sltu v1,v0,at
        movn at,v0,v1
        jr ra
        sw at,@WAIT(t1)''')

PROBE_ARM = '''
        lw v0,@FMB(sp)                          # if the FM chip is busy: until when is all the same?
        lw v1,@FMU(sp)
        subu v0,a0,v0
        slt v0,v0,zero
        movn v1,a0,v0
        sw v1,@FMU(sp)'''
PROBE_KNOWN = '''
        lw v0,@TARGET(sp)
        lbu at,@INT(ZR)
        beqz at,1f
        subu a1,v0,a0
        lw v0,@INT_END(ZR)
        subu v0,v0,a0
        addiu v0,v0,-@LINE
        slt at,v0,a1
        movn a1,v0,at
        1:
        bnez t0,2f
        lw v0,@FMU(sp)
        subu v0,v0,a0
        addiu v0,v0,-1                          # a read at that clock itself has the new status
        slt at,v0,a1
        movn a1,v0,at
        2:'''

# ---------------------------------------------------------------- all together

def table(name, ops, size, at, first=0):
    raw('/* %s */' % name)
    assert sum(4 for line in out if line.startswith('\t') and line[1:2] not in '/.') == at
    for op in range(first, first + len(ops)):
        n = count(ops[op])
        assert n <= size, '%s %02x has %d' % (name, op, n)
        code('# %02x' % op)
        code(ops[op])
        assert not slot, '%s %02x' % (name, op)
        code('; '.join(['nop'] * (size - n)))

def numbers(name):
    # Numbers among the instructions: only what is near TAB is read in one instruction.  The names say so to whoever
    # looks for instructions that the console does not have (tools/audit.sh): numbers from here, instructions from there
    raw('\t.globl %s_sums\n\t.type %s_sums,@object\n%s_sums:' % (name, name, name))
    raw('\t/* S, Z, X, Y, P of a byte; H, V, C of a sum: see "sums"; the same with N; INC; DEC */')
    szp = [(v & 0xa8) | (0 if v else 0x40) | (0 if bin(v).count('1') & 1 else 4) for v in range(256)]
    hvc = [(i & 1) << 4 | ((i >> 3 ^ i >> 4) & 1) << 2 | i >> 4 for i in range(32)]
    incs = [(szp[v] & 0xe8) | (0 if v & 15 else 0x10) | (4 if v == 0x80 else 0) for v in range(256)]
    decs = [(szp[v] & 0xe8) | (0x10 if v & 15 == 15 else 0) | (4 if v == 0x7f else 0) | 2 for v in range(256)]
    both = szp + hvc + [v | 2 for v in hvc] + incs + decs
    for i in range(0, len(both), 16):
        raw('\t.byte ' + ','.join(map(str, both[i:i + 16])))
    raw('\t.size %s_sums,.-%s_sums' % (name, name))
    raw('\t.globl %s_behind\n\t.type %s_behind,@function\n%s_behind:' % (name, name, name))

def write(name, by):
    """the first lines of the file, and all handlers; then it goes on with what they share"""
    raw('/* SPDX-License-Identifier: MIT')
    raw(' * made by %s.py, which says how it works.  No source of an emulator was read for it. */' % by)
    for n, r, what in REGS:
        raw('#define %s $%d%s' % (n, r, '\t/* %s */' % what if what else ''))
    raw('\t.set noreorder\n\t.set noat\n\t.set nomips16\n\t.section .text.%s,"ax",@progbits' % name)
    raw('\t.p2align 9\t/* "ldx" looks at bits 7 and 8 of the address of a handler */\nz80_table:')
    table('without a prefix', make_main(), 8, 0)
    table('CB', make_cb(), 4, CB)
    table('DD, FD', make_dd(), 4, DD)
    table('ED', make_ed(), 4, ED, 0x40)
    numbers(name)
    shared()
def finish(name):
    if counting:
        raw('\t.comm %s_counts,%d,4\n\t.section .rodata' % (name, 4 * len(places)))
        raw('\t.globl %s_count_names\n%s_count_names:' % (name, name))
        raw('\n'.join('\t.asciz "%s"' % n for n in places) + '\n\t.byte 0')
    print('\n'.join(out))

def main(header):
    with open(header, 'w') as f:
        f.write('/* made by z80_mips.py: numbers of z80_mips.S that z80_mips.h checks and uses */\n')
        f.write('enum { FAST_LOGS = %d, FAST_WAIT_LEAST = %d };\n' % (LOGS, WAIT_LEAST))
        f.write('#define FAST_FIELDS(X) %s\n' % ' '.join('X(%s)' % n.lower() for n in FAST[:-1]))
        names = {'CLOCK': 'z80_clock', 'DETOURS': 'detours', 'INT': 'z80_int', 'BANK': 'z80_bank', 'OPEN': 'open_bus',
                 'INT_END': 'z80_int_end', 'f2': 'z80.af2', 'a2': None}
        for n, o in MD.items():
            n = names[n] if n in names else 'z80.' + n
            if n:
                f.write('_Static_assert(offsetof(md_t, %s) - offsetof(md_t, zram) == %d, "z80_mips.py");\n' % (n, o))
        f.write('_Static_assert(offsetof(md_t, zram) == %d, "z80_mips.py");\n' % ZRAM)
        for n, o in CART.items():
            f.write('_Static_assert(offsetof(cart_t, %s) == %d, "z80_mips.py");\n' % (n.lower(), o))
    write('z80_mips', 'z80_mips')
    genesis()
    piece_over(), plan(), piece_begins(), plan2(), back()
    probe(PROBE_ARM, PROBE_KNOWN)
    entry()
    rare(), far_jumps(), rare2(), block(), far_bits(), far_memory()
    corners()
    finish('z80')

if __name__ == '__main__':
    main(sys.argv[1])
