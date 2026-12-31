#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""cpu_mips.py HEADER [PLACES] > cpu_mips.S: writes the fast 65816 in MIPS assembly, and the block of registers it shares with cpu_mips.h.

Written from the instruction tables of the W65C816S data sheet; what it does is compared with cpu.h, instruction by
instruction (test/cpu_mips.c) and game by game (test/gate.sh).  No source of an emulator was read for it.

The design, made for a cache of 16 KiB in 2 ways where a miss costs as much as 80 instructions:
- An instruction's code starts at TABLE + opcode * 32, so finding it needs no load.
  A table is 8 KiB, one way of the cache: two instructions of one table never push each other out.
- There is one table for each state of the M and X flags, and for a direct page that is not in the first 8 KiB of
  WRAM, so no instruction ever asks for them.  REP and SEP change a bit of the pointer.
- All registers of the 65816 are in registers.  N and Z are one register: the last result, at the top.
- One register counts the clocks down to the next thing that the processor could notice, NEAR clocks early; every
  instruction ends with that check.  From there on each instruction is only done here if the longest time it can take
  (TIME) ends before that thing.  So such things always happen in the C version.
- What does not fit into 32 bytes goes on in a piece behind the table.  Instructions that go on in the same way, once they
  have their address, share that piece, and so do the tables of all widths.  PLACES (layout/places.txt) says where in the
  cache each piece lies, in lines "cpu_mips:NAME PLACE"; without it they come one after the other.
- What is rare goes to C (cstep): decimal and emulation mode, BRK, RTI, block moves, a stack or a direct page that
  leaves the first 8 KiB of WRAM.  Such an instruction has changed nothing yet when it finds out.
- A page that is not plain memory, and 16 bits that lie in two pages, go to C, too, but only for the access (io_...).
"""
import collections
import os
import sys

R = dict(PC='$16', A='$17', B='$18', X='$19', Y='$20', NZ='$21', CF='$22', VF='$23', CY='$30',
         SP='$3', ST='$28', T='$25', MR='$24', DB='$15', DP='$14', C2='$13', C3='$12', CD='$11', CW='$10', CI='$9',
         at='$1', v0='$2', a0='$4', a1='$5', a2='$6', a3='$7', t0='$8', ra='$31', sp='$29', zero='$0')
RAW = ['PC', 'A', 'B', 'X', 'Y', 'NZ', 'CF', 'VF', 'CY', 'SP', 'T', 'MR', 'DB', 'DP', 'C2', 'C3', 'CD', 'CW', 'CI']
OFF = {r: 4 * i for i, r in enumerate(RAW)}
n = len(RAW) * 4
for f in ('PCB', 'JB', 'PB', 'D', 'PEN', 'SPD', 'IFL', 'F_RD8', 'F_RD16', 'F_WR8', 'F_WR16', 'F_WD16', 'F_LATE', 'F_FREE', 'F_OUT', 'STOP', 'NEAR', 'TIME',
          'COUNTS', 'TAKES', 'BASE', 'WAS', 'LATER', 'SEEN', 'SLOTS', 'THEN', 'HARD'):
    OFF[f] = n
    n += 4
STRIDE = 15                 # log2 of the distance between two tables
SLOW_D = 0x1eff             # from here on a pointer in the direct page can lie outside of the first 8 KiB

def I(s):
    out = []
    for w in s.replace(',', ' , ').replace('(', ' ( ').replace(')', ' ) ').split():
        out.append(R.get(w, str(OFF[w[1:]]) if w[0] == '@' else w))
    return ' '.join(out).replace(' , ', ', ').replace(' ( ', '(').replace(' )', ')')

class Mode:
    def __init__(self, k):
        self.k = k
        self.x8, self.m8, self.slow = k & 1, k >> 1 & 1, k >> 2 & 1
        self.g = k >> 2      # the group that shares its rare code

def nz(m8, r):
    return ['sll NZ,%s,%d' % (r, 24 if m8 else 16)]
def zonly(at, keep_n):      # Z from register at, N from NZ (keep_n) or already there
    o = ['sltu at,zero,%s' % at, 'addiu at,at,1']
    if keep_n:
        o += ['srl NZ,NZ,31', 'sll NZ,NZ,31']
    return o + ['or NZ,NZ,at']

LOOK = ['ext at,a0,13,11', 'sll at,at,2', 'addu at,at,MR']  # at -> the word of the map for a0; behind FFFFFF is 0 again
HOST = ['andi at,v0,15', 'xor a1,v0,a0', 'andi a1,a1,0x1fff', 'xor v0,v0,a1']      # that word v0 -> clocks at, address v0
SPLIT = ['addiu at,a0,1', 'sll at,at,19', 'movz v0,zero,at']    # 16 bits in two pages: as if it were no memory
JOIN = ()                    # from here on many instructions go the same way: a piece that they share begins here
def rd(m, b8, r, fetch):     # a0: address; -> r; fetch: the clocks of the instruction itself
    o = [JOIN] + LOOK + ['lw v0,0(at)'] + ([] if b8 else SPLIT) + \
        [('bgezal v0,io_rd%d_%d' % (8 if b8 else 16, m.g), 'subu CY,CY,' + fetch)] + HOST + ['lbu %s,0(v0)' % r]
    if b8:
        return o + ['subu CY,CY,at']
    return o + ['lbu a1,1(v0)', 'sll at,at,1', 'subu CY,CY,at', 'sll a1,a1,8', 'or %s,%s,a1' % (r, r)]
def wr(m, b8, r, fetch, down=False):     # down: the high byte first, after a change in memory
    o = ([JOIN] if fetch else []) + LOOK + (['subu CY,CY,' + fetch] if fetch else []) + ['lw v0,8192(at)'] + ([] if b8 else SPLIT)
    o += [('bgezal v0,io_%s_%d' % ('wr8' if b8 else 'wd16' if down else 'wr16', m.g), 'move a2,' + r)] + HOST + ['sb %s,0(v0)' % r]
    if b8:
        return o + ['subu CY,CY,at']
    return o + ['srl a1,%s,8' % r, 'sll at,at,1', 'sb a1,1(v0)', 'subu CY,CY,at']
def rdj(m, between=[]):      # 16 bits of a table of jumps -> a0; what is no plain memory is rare
    return LOOK + ['lw v0,0(at)'] + SPLIT + [rare(m, 'bgez v0')] + between + HOST + \
        ['lbu a0,0(v0)', 'lbu a1,1(v0)', 'sll at,at,1', 'subu CY,CY,at', 'sll a1,a1,8', 'or a0,a0,a1']
def hrd(b8, r, p='a1', o=0):   # from host memory
    return ['lbu %s,%d(%s)' % (r, o, p)] + ([] if b8 else ['lbu v0,%d(%s)' % (o + 1, p), 'sll v0,v0,8', 'or %s,%s,v0' % (r, r)])
def hwr(b8, r, p='a1'):
    return ['sb %s,0(%s)' % (r, p)] + ([] if b8 else ['srl v0,%s,8' % r, 'sb v0,1(%s)' % p])

# Two or three bytes anywhere: all four of them at once, and those that were not meant go again.  Above 24 bits of an address
# that is only looked up they may stay: io_... takes them away
def ptr24(r, p, o):
    return ['lwr %s,%d(%s)' % (r, o, p), 'lwl %s,%d(%s)' % (r, o + 3, p)]
def ptr16(r, p, o):
    return ptr24(r, p, o) + ['andi %s,%s,0xffff' % (r, r)]
CLEAN = ['sll a0,a0,8', 'srl a0,a0,8']

def rare(m, cond, slot='nop'):  # slot: must do no harm when the instruction begins again in C
    return (cond + ',cstep_%d' % m.g, slot)
def room(m, slot='nop'):        # before something is pushed
    return ['andi at,SP,0x1fe0', rare(m, 'beqz at', slot)]
def pull(m, n, slot='nop'):     # before n bytes are pulled
    return ['addiu at,SP,%d' % n, 'andi at,at,0x2000', rare(m, 'bnez at', slot)]
def low(m, r):                  # a pointer to 16 bits must point into the first 8 KiB of WRAM
    return ['addiu at,%s,1' % r, 'ext at,at,13,4', rare(m, 'bnez at')]

def cross(m, idx, base='a0'):  # +6 clocks for an index: always, or only over a page
    if not m.x8:
        return ['addiu CY,CY,-6']
    return ['andi at,%s,255' % base, 'addu at,at,' + idx, 'srl at,at,8', 'sll v0,at,2', 'sll at,at,1', 'addu at,at,v0', 'subu CY,CY,at']

def ea(m, mode, write):
    """-> (list, kind, length, fetch): kind 'h' = host address in a1 (in WRAM, 8 clocks a byte), 'b' = bus address in a0"""
    ix = 'Y' if mode in ('dpy', 'aby') else 'X'
    if m.slow and mode in ('dp', 'dpi', 'dpix', 'dpiy', 'dpl', 'dply'):
        if mode == 'dp':
            return ['lbu a0,1(PC)', 'lw at,@D(ST)', 'addu a0,a0,at', 'andi a0,a0,0xffff', 'lw at,@PEN(ST)', 'subu CY,CY,at'], 'b', 2, 'C2'
        return None
    if mode == 'dp':
        return ['lbu a1,1(PC)', 'addu a1,a1,DP'], 'h', 2, None
    if mode in ('dpx', 'dpy'):
        return ['lbu a0,1(PC)', 'lw at,@D(ST)', 'addu a0,a0,' + ix, 'addu a0,a0,at', 'andi a0,a0,0xffff', 'addiu CY,CY,2'], 'b', 2, 'CD'
    if mode in ('dpi', 'dpiy'):
        o = ['lbu a1,1(PC)', 'addu a1,a1,DP'] + ptr16('a0', 'a1', 0)
        if mode == 'dpiy' and m.x8 and not write:
            o += cross(m, 'Y') + ['addiu CY,CY,-8', 'addu a0,a0,DB']
        else:
            o += ['addiu CY,CY,%d' % (-14 if mode == 'dpiy' else -8), 'addu a0,a0,DB']
        return o + (['addu a0,a0,Y'] if mode == 'dpiy' else []), 'b', 2, 'CD'
    if mode == 'dpix':
        return ['lbu a1,1(PC)', 'addu a1,a1,DP', 'addu a1,a1,X'] + low(m, 'a1') + ptr16('a0', 'a1', 0) + \
            ['addiu CY,CY,-14', 'addu a0,a0,DB'], 'b', 2, 'CD'
    if mode in ('dpl', 'dply'):
        o = ['lbu a1,1(PC)', 'addu a1,a1,DP'] + ptr24('a0', 'a1', 0) + ['addiu CY,CY,-16']
        return o + (['addu a0,a0,Y'] if mode == 'dply' else []), 'b', 2, 'CD'
    if mode == 'abs':
        return ptr16('a0', 'PC', 1) + ['or a0,a0,DB'], 'b', 3, 'C3'
    if mode in ('abx', 'aby'):
        return ptr16('a0', 'PC', 1) + (['addiu CY,CY,-6'] if write else cross(m, ix)) + ['addu a0,a0,DB', 'addu a0,a0,' + ix], 'b', 3, 'C3'
    if mode in ('lng', 'lnx'):
        return ptr24('a0', 'PC', 1) + ['subu CY,CY,C2'] + (['addu a0,a0,X'] if mode == 'lnx' else []), 'b', 4, 'C2'
    if mode == 'sr':
        return ['lbu a1,1(PC)', 'addu a1,a1,SP'] + low(m, 'a1') + ['addiu CY,CY,-6'], 's', 2, None
    if mode == 'sry':
        return ['lbu a1,1(PC)', 'addu a1,a1,SP'] + low(m, 'a1') + ptr16('a0', 'a1', 0) + ['addiu CY,CY,-28', 'addu a0,a0,DB', 'addu a0,a0,Y'], 'b', 2, 'C2'
    raise KeyError(mode)

def load(m, mode, b8, r):
    e = ea(m, mode, 0)
    if e is None:
        return None
    o, kind, ln, fetch = e
    if kind == 'b':
        return o + rd(m, b8, r, fetch), ln
    if kind == 's':
        return o + hrd(b8, r) + ['subu CY,CY,C2', 'addiu CY,CY,%d' % (-8 if b8 else -16)], ln
    return o + hrd(b8, r) + ['subu CY,CY,' + ('CD' if b8 else 'CW')], ln
def store(m, mode, b8, r):
    e = ea(m, mode, 1)
    if e is None:
        return None
    o, kind, ln, fetch = e
    if kind == 'b':
        return o + wr(m, b8, r, fetch), ln
    if kind == 's':
        return o + hwr(b8, r) + ['subu CY,CY,C2', 'addiu CY,CY,%d' % (-8 if b8 else -16)], ln
    return o + hwr(b8, r) + ['subu CY,CY,' + ('CD' if b8 else 'CW')], ln

def cmp_(b8, r, v):
    return ['subu v0,%s,%s' % (r, v), 'sltu CF,%s,%s' % (r, v)] + nz(b8, 'v0') + ['xori CF,CF,1']
def alu(m, op, v):           # A op= register v
    b = m.m8
    sh = 24 if b else 16
    if op in ('ora', 'and', 'eor'):
        return ['%s A,A,%s' % ({'ora': 'or', 'and': 'and', 'eor': 'xor'}[op], v)] + nz(b, 'A')
    if op == 'lda':
        return nz(b, 'A')
    if op == 'cmp':
        return cmp_(b, 'A', v)
    o = ['xori %s,%s,%s' % (v, v, '0xff' if b else '0xffff')] if op == 'sbc' else []
    return o + ['addu v0,A,' + v, 'addu v0,v0,CF', 'xor at,A,v0', 'xor VF,%s,v0' % v, 'and VF,VF,at', 'sll VF,VF,%d' % sh,
                'srl CF,v0,%d' % (8 if b else 16), 'andi A,v0,' + ('0xff' if b else '0xffff')] + nz(b, 'v0')

def shift(op, b, r):         # asl rol lsr ror inc dec on register r
    top, mask = (7, '0xff') if b else (15, '0xffff')
    if op == 'asl':
        o = ['srl CF,%s,%d' % (r, top), 'sll %s,%s,1' % (r, r), 'andi %s,%s,%s' % (r, r, mask)]
    elif op == 'rol':
        o = ['sll %s,%s,1' % (r, r), 'or %s,%s,CF' % (r, r), 'srl CF,%s,%d' % (r, top + 1), 'andi %s,%s,%s' % (r, r, mask)]
    elif op == 'lsr':
        o = ['andi CF,%s,1' % r, 'srl %s,%s,1' % (r, r)]
    elif op == 'ror':
        o = ['sll at,CF,%d' % (top + 1), 'or %s,%s,at' % (r, r), 'andi CF,%s,1' % r, 'srl %s,%s,1' % (r, r)]
    else:
        o = ['addiu %s,%s,%d' % (r, r, 1 if op == 'inc' else -1), 'andi %s,%s,%s' % (r, r, mask)]
    return o + nz(b, r)

def rmw(m, op, mode):
    b = m.m8
    e = ea(m, mode, 1)
    if e is None:
        return None
    o, kind, ln, fetch = e
    if op in ('tsb', 'trb'):
        mid = ['and a3,A,a2'] + (['or a2,a2,A'] if op == 'tsb' else ['xor a2,a2,a3']) + zonly('a3', True)
    else:
        mid = shift(op, b, 'a2')
    if kind == 'b':
        return o + rd(m, b, 'a2', fetch) + mid + ['addiu CY,CY,-6'] + wr(m, b, 'a2', None, down=True), ln
    return o + hrd(b, 'a2') + mid + hwr(b, 'a2') + ['subu CY,CY,' + ('CD' if b else 'CW'), 'addiu CY,CY,%d' % (-14 if b else -22)], ln

def imm(b8, r):
    return (['lbu %s,1(PC)' % r, 'subu CY,CY,C2'], 2) if b8 else (ptr16(r, 'PC', 1) + ['subu CY,CY,C3'], 3)

def branch(m, unless):       # unless: the units that leave to 'nt' when not taken
    return unless + ['addu PC,PC,v0', 'subu CY,CY,C2', 'addiu CY,CY,-6'], 2

ALU = ['ora', 'and', 'eor', 'adc', 'sta', 'lda', 'cmp', 'sbc']
COL = {0x01: 'dpix', 0x03: 'sr', 0x05: 'dp', 0x07: 'dpl', 0x0d: 'abs', 0x0f: 'lng', 0x11: 'dpiy', 0x12: 'dpi', 0x13: 'sry',
       0x15: 'dpx', 0x17: 'dply', 0x19: 'aby', 0x1d: 'abx', 0x1f: 'lnx'}
PUSH2 = ['sb v0,0(SP)', 'sb a0,-1(SP)', 'addiu SP,SP,-2']

def gen(m, op):
    """-> (units, length) or None for the reference; length None: the units end the instruction themselves"""
    lo = op & 31
    nt = 'nt_%d' % m.g
    JF = [JOIN, 'lw a1,@JB(ST)', 'sll v0,a0,16', 'and v0,v0,a1', ('bgez v0,far_%d' % m.g, 'addu PC,a1,a0')]
    if lo in COL or lo == 9:
        k = ALU[op >> 5]
        if op == 0x89:
            u, ln = imm(m.m8, 'a2')
            return u + ['and a2,a2,A'] + zonly('a2', True), ln
        r = 'A' if k == 'lda' else 'a2'
        if lo == 9:
            u, ln = imm(m.m8, r)
            return u + alu(m, k, r), ln
        if k == 'sta':
            return store(m, COL[lo], m.m8, 'A')
        l = load(m, COL[lo], m.m8, r)
        return l and (l[0] + alu(m, k, r), l[1])
    if op & 7 == 6 and op >> 5 not in (4, 5):
        return rmw(m, {0: 'asl', 1: 'rol', 2: 'lsr', 3: 'ror', 6: 'dec', 7: 'inc'}[op >> 5], {0x06: 'dp', 0x0e: 'abs', 0x16: 'dpx', 0x1e: 'abx'}[lo])
    if op in (0x04, 0x0c, 0x14, 0x1c):
        return rmw(m, 'trb' if op & 16 else 'tsb', 'abs' if op & 8 else 'dp')
    acc = {0x0a: 'asl', 0x2a: 'rol', 0x4a: 'lsr', 0x6a: 'ror', 0x3a: 'dec', 0x1a: 'inc'}
    if op in acc:
        return shift(acc[op], m.m8, 'A') + ['subu CY,CY,CI'], 1
    ind = {0xca: ('dec', 'X'), 0x88: ('dec', 'Y'), 0xe8: ('inc', 'X'), 0xc8: ('inc', 'Y')}
    if op in ind:
        return shift(ind[op][0], m.x8, ind[op][1]) + ['subu CY,CY,CI'], 1
    ld = {0xa2: ('X', None), 0xa0: ('Y', None), 0xa6: ('X', 'dp'), 0xa4: ('Y', 'dp'), 0xae: ('X', 'abs'), 0xac: ('Y', 'abs'),
          0xb6: ('X', 'dpy'), 0xb4: ('Y', 'dpx'), 0xbe: ('X', 'aby'), 0xbc: ('Y', 'abx')}
    cp = {0xe0: ('X', None), 0xc0: ('Y', None), 0xe4: ('X', 'dp'), 0xc4: ('Y', 'dp'), 0xec: ('X', 'abs'), 0xcc: ('Y', 'abs')}
    if op in ld or op in cp:
        r, mode = ld.get(op) or cp.get(op)
        to = r if op in ld else 'a2'
        l = imm(m.x8, to) if mode is None else load(m, mode, m.x8, to)
        return l and (l[0] + (nz(m.x8, r) if op in ld else cmp_(m.x8, r, 'a2')), l[1])
    st = {0x86: ('X', 'dp'), 0x84: ('Y', 'dp'), 0x8e: ('X', 'abs'), 0x8c: ('Y', 'abs'), 0x96: ('X', 'dpy'), 0x94: ('Y', 'dpx')}
    if op in st:
        return store(m, st[op][1], m.x8, st[op][0])
    sz = {0x64: 'dp', 0x74: 'dpx', 0x9c: 'abs', 0x9e: 'abx'}
    if op in sz:
        return store(m, sz[op], m.m8, 'zero')
    bt = {0x24: 'dp', 0x2c: 'abs', 0x34: 'dpx', 0x3c: 'abx'}
    if op in bt:
        l = load(m, bt[op], m.m8, 'a2')
        return l and (l[0] + ['and at,A,a2'] + nz(m.m8, 'a2') + ['sll VF,a2,%d' % (25 if m.m8 else 17)] + zonly('at', False), l[1])
    # transfers
    if op in (0xaa, 0xa8):          # TAX TAY
        r = 'X' if op == 0xaa else 'Y'
        return (['or %s,A,B' % r] if m.m8 and not m.x8 else ['andi %s,A,255' % r] if m.x8 and not m.m8 else ['move %s,A' % r]) + nz(m.x8, r) + ['subu CY,CY,CI'], 1
    if op in (0x8a, 0x98):          # TXA TYA
        r = 'X' if op == 0x8a else 'Y'
        return (['andi A,%s,255' % r] if m.m8 and not m.x8 else ['move A,' + r]) + nz(m.m8, 'A') + ['subu CY,CY,CI'], 1
    if op in (0x9b, 0xbb):
        a, b = ('Y', 'X') if op == 0x9b else ('X', 'Y')
        return ['move %s,%s' % (a, b)] + nz(m.x8, a) + ['subu CY,CY,CI'], 1
    if op == 0xba:
        return ['andi X,SP,' + ('0xff' if m.x8 else '0xffff')] + nz(m.x8, 'X') + ['subu CY,CY,CI'], 1
    if op in (0x3b, 0x7b):          # TSC TDC
        o = ['andi A,SP,0xffff'] if op == 0x3b else ['lw A,@D(ST)']
        return o + nz(0, 'A') + ['subu CY,CY,CI'] + (['andi B,A,0xff00', 'andi A,A,0xff'] if m.m8 else []), 1
    if op in (0x1b, 0x9a):          # TCS TXS, while the stack stays in the first 8 KiB of WRAM
        return (['move a0,X'] if op == 0x9a else ['or a0,A,B'] if m.m8 else ['move a0,A']) + ['addiu at,a0,-32', 'sltiu at,at,0x1fe0', rare(m, 'beqz at'), 'subu CY,CY,CI', 'srl SP,SP,17', 'sll SP,SP,17', 'or SP,SP,a0'], 1
    if op == 0x5b:                  # TCD
        return (['or a0,A,B'] if m.m8 else ['move a0,A']) + ['subu CY,CY,CI', ('b setd_%d' % m.g, 'addiu PC,PC,1')], None
    if op == 0x2b:                  # PLD
        return pull(m, 2) + ptr16('a0', 'SP', 1) + ['addiu SP,SP,2', 'subu CY,CY,CI', 'addiu CY,CY,-22', ('b setd_%d' % m.g, 'addiu PC,PC,1')], None
    if op == 0xeb:
        if m.m8:
            return ['sll at,A,8', 'srl A,B,8', 'move B,at'] + nz(1, 'A') + ['subu CY,CY,CI', 'addiu CY,CY,-6'], 1
        return ['srl at,A,8', 'sll A,A,8', 'or A,A,at', 'andi A,A,0xffff'] + nz(1, 'A') + ['subu CY,CY,CI', 'addiu CY,CY,-6'], 1
    # branches: v0 is the distance
    if op in (0x10, 0x30, 0x50, 0x70, 0x90, 0xb0):
        c = {0x10: 'bltz NZ', 0x30: 'bgez NZ', 0x50: 'bltz VF', 0x70: 'bgez VF', 0x90: 'bnez CF', 0xb0: 'beqz CF'}[op]
        return branch(m, [(c + ',' + nt, 'lb v0,1(PC)')])
    if op == 0xd0:
        return branch(m, [('beqz NZ,' + nt, 'andi at,NZ,1'), ('bnez at,' + nt, 'lb v0,1(PC)')])
    if op == 0xf0:
        return branch(m, [('beqz NZ,1f', 'andi at,NZ,1'), ('beqz at,' + nt, 'nop'), '1:lb v0,1(PC)'])
    if op == 0x80:
        return branch(m, ['lb v0,1(PC)'])
    if op == 0x82:
        return ptr16('v0', 'PC', 1) + ['lw a1,@PCB(ST)', 'subu a0,PC,a1', 'addiu a0,a0,3', 'addu a0,a0,v0', 'andi a0,a0,0xffff',
                                      'subu CY,CY,C3', 'addiu CY,CY,-6'] + JF, 0
    # jumps
    if op == 0x4c:
        return ptr16('a0', 'PC', 1) + ['subu CY,CY,C3'] + JF, 0
    if op == 0x20:
        return room(m, 'lwr a0,1(PC)') + ptr16('a0', 'PC', 1)[1:] + ['lw at,@PCB(ST)', 'addiu v0,PC,2', 'subu at,v0,at', 'sb at,-1(SP)', 'srl v0,at,8', 'sb v0,0(SP)',
                                      'addiu SP,SP,-2', 'subu CY,CY,C3', 'addiu CY,CY,-22'] + JF, 0
    if op == 0x60:
        return pull(m, 2, 'lwr a0,1(SP)') + ptr24('a0', 'SP', 1)[1:] + ['addiu SP,SP,2', 'addiu a0,a0,1', 'andi a0,a0,0xffff', 'subu CY,CY,CI', 'addiu CY,CY,-28'] + JF, 0
    if op == 0x5c:
        return ptr24('a0', 'PC', 1) + CLEAN + ['subu CY,CY,C2', ('b setpc_%d' % m.g, 'subu CY,CY,C2')], None
    if op == 0x22:
        return room(m, 'lwr a0,1(PC)') + ptr24('a0', 'PC', 1)[1:] + CLEAN + ['lw v0,@PB(ST)', 'sb v0,0(SP)',
                                      'lw at,@PCB(ST)', 'addiu v0,PC,3', 'subu at,v0,at', 'sb at,-2(SP)',
                                      'srl v0,at,8', 'sb v0,-1(SP)', 'addiu SP,SP,-3', 'subu CY,CY,C2', 'subu CY,CY,C2',
                                      ('b setpc_%d' % m.g, 'addiu CY,CY,-30')], None
    if op == 0x6b:
        return pull(m, 3) + ptr24('a0', 'SP', 1) + ['addiu a0,a0,1', 'andi a0,a0,0xffff', 'lbu at,3(SP)', 'sll at,at,16', 'or a0,a0,at', 'addiu SP,SP,3', 'subu CY,CY,CI',
                                      ('b setpc_%d' % m.g, 'addiu CY,CY,-30')], None
    if op in (0x7c, 0xfc):
        push = ['lw at,@PCB(ST)', 'addiu a1,PC,2', 'subu at,a1,at', 'sb at,-1(SP)', 'srl a1,at,8', 'sb a1,0(SP)', 'addiu SP,SP,-2',
                'addiu CY,CY,-16'] if op == 0xfc else []
        return (room(m) if push else []) + ptr16('a0', 'PC', 1) + ['addu a0,a0,X', 'andi a0,a0,0xffff', 'lw at,@PB(ST)', 'sll at,at,16', 'or a0,a0,at'] + \
            rdj(m, push) + ['subu CY,CY,C3', 'addiu CY,CY,-6'] + JF, 0
    if op == 0xdc:                  # JMP [abs]: 24 bits, not at the end of a page
        return ptr16('a0', 'PC', 1) + LOOK + ['lw v0,0(at)', 'addiu at,a0,2', 'andi at,at,0x1ffe', 'movz v0,zero,at', rare(m, 'bgez v0')] + HOST + \
            ['subu CY,CY,at', 'sll at,at,1', 'subu CY,CY,at', 'lbu a0,0(v0)', 'lbu at,1(v0)', 'sll at,at,8', 'or a0,a0,at', 'lbu at,2(v0)', 'sll at,at,16', 'or a0,a0,at',
             ('b setpc_%d' % m.g, 'subu CY,CY,C3')], None
    if op == 0x6c:
        return ptr16('a0', 'PC', 1) + rdj(m) + ['subu CY,CY,C3'] + JF, 0
    # stack
    if op in (0x48, 0xda, 0x5a):
        r, b = {0x48: ('A', m.m8), 0xda: ('X', m.x8), 0x5a: ('Y', m.x8)}[op]
        if b:
            return room(m) + ['sb %s,0(SP)' % r, 'addiu SP,SP,-1', 'subu CY,CY,CI', 'addiu CY,CY,-8'], 1
        return room(m, 'srl v0,%s,8' % r) + ['sb v0,0(SP)', 'sb %s,-1(SP)' % r, 'addiu SP,SP,-2', 'subu CY,CY,CI', 'addiu CY,CY,-16'], 1
    if op in (0x68, 0xfa, 0x7a):
        r, b = {0x68: ('A', m.m8), 0xfa: ('X', m.x8), 0x7a: ('Y', m.x8)}[op]
        return pull(m, 2 - b) + (['lbu %s,1(SP)' % r] if b else ptr16(r, 'SP', 1)) + ['addiu SP,SP,%d' % (2 - b), 'subu CY,CY,CI',
                                                                     'addiu CY,CY,%d' % (-14 if b else -22)] + nz(b, r), 1
    if op == 0x8b:
        return room(m, 'srl v0,DB,16') + ['sb v0,0(SP)', 'addiu SP,SP,-1', 'subu CY,CY,CI', 'addiu CY,CY,-8'], 1
    if op == 0x4b:
        return room(m, 'lw v0,@PB(ST)') + ['sb v0,0(SP)', 'addiu SP,SP,-1', 'subu CY,CY,CI', 'addiu CY,CY,-8'], 1
    if op == 0xab:
        return pull(m, 1) + ['lbu at,1(SP)', 'addiu SP,SP,1', 'sll DB,at,16'] + nz(1, 'at') + ['subu CY,CY,CI', 'addiu CY,CY,-14', 'sw DB,@DB(ST)'], 1
    if op == 0x0b:
        return room(m, 'lw a0,@D(ST)') + ['srl v0,a0,8'] + PUSH2 + ['subu CY,CY,CI', 'addiu CY,CY,-16'], 1
    if op == 0xf4:
        return room(m, 'lbu a0,1(PC)') + ['lbu v0,2(PC)'] + PUSH2 + ['subu CY,CY,C3', 'addiu CY,CY,-16'], 3
    if op == 0xd4 and not m.slow:
        return room(m, 'lbu a1,1(PC)') + ['addu a1,a1,DP', 'lbu a0,0(a1)', 'lbu v0,1(a1)'] + PUSH2 + ['subu CY,CY,CW', 'addiu CY,CY,-16'], 2
    if op == 0x62:
        return room(m) + ptr16('a0', 'PC', 1) + ['lw at,@PCB(ST)', 'addu a0,a0,PC', 'addiu a0,a0,3', 'subu a0,a0,at', 'srl v0,a0,8'] + PUSH2 + \
            ['subu CY,CY,C3', 'addiu CY,CY,-22'], 3
    if op == 0x08:
        return room(m) + ['subu CY,CY,CI', ('b php_%d' % m.g, 'addiu CY,CY,-8')], None
    if op == 0x28:
        return pull(m, 1) + ['lbu a2,1(SP)', 'addiu SP,SP,1', 'subu CY,CY,CI', 'addiu CY,CY,-14', ('b setp_%d' % m.g, 'addiu PC,PC,1')], None
    # flags
    if op == 0x18:
        return ['move CF,zero', 'subu CY,CY,CI'], 1
    if op == 0x38:
        return ['li CF,1', 'subu CY,CY,CI'], 1
    if op == 0xb8:
        return ['move VF,zero', 'subu CY,CY,CI'], 1
    if op == 0xd8:                   # decimal mode is in C, so it is off
        return ['subu CY,CY,CI'], 1
    if op == 0x78:
        return ['li at,4', 'sw at,@IFL(ST)', 'subu CY,CY,CI'], 1
    if op == 0xea:
        return ['subu CY,CY,CI'], 1
    if op == 0x42:
        return ['subu CY,CY,CI'], 2
    if op in (0xc2, 0xe2):           # REP SEP: only M and X here, the rest in a shared routine
        o = ['lbu a2,1(PC)', 'andi at,a2,0xcf', ('bnez at,%s_%d' % ('rep' if op == 0xc2 else 'sep', m.g), 'subu CY,CY,C2'), 'addiu CY,CY,-6',
             'sll at,a2,%d' % (STRIDE - 4)]
        if op == 0xc2:
            return o + ['or T,T,at', 'xor T,T,at'] + (['andi at,a2,32', ('beqz at,1f', 'nop'), 'or A,A,B', '1:addiu PC,PC,2'] if m.m8 else ['addiu PC,PC,2']), 0
        o += ['or T,T,at']
        if not m.m8:
            o += ['andi at,a2,32', ('beqz at,1f', 'nop'), 'andi B,A,0xff00', 'andi A,A,0xff', '1:addiu PC,PC,2']
        else:
            o += ['addiu PC,PC,2']
        if not m.x8:
            o += ['andi at,a2,16', ('beqz at,2f', 'nop'), 'andi X,X,0xff', 'andi Y,Y,0xff', '2:nop']
        return o, 0
    return None

class Out:
    def __init__(self):
        self.o = []
        self.pieces = []            # behind the table: (name, lines)
    def piece(self, name):          # what follows can lie anywhere
        self.pieces.append((name, []))
        self.front, self.o = getattr(self, 'front', None) or self.o, self.pieces[-1][1]
    def put_pieces(self, table, want):
        """behind the table there is room for three times 8 KiB: first those that have a place, then the others in the gaps"""
        self.o, self.front = self.front or self.o, None
        size = {n: (sum(4 for s in ls if s[0] == '\t' and s[1] != '.') + 15) // 16 for n, ls in self.pieces}
        for hot in ((1, 0), (0,)):              # the second time only if the gaps are too small
            free, at = [True] * 1536, {}
            for h in hot:
                for n, _ in self.pieces:
                    if n in at or (h and n not in want):
                        continue
                    for p in range(want[n] % 512, 1536, 512) if h else range(1536):
                        if p + size[n] <= 1536 and all(free[p:p + size[n]]):
                            at[n] = p
                            free[p:p + size[n]] = [False] * size[n]
                            break
            if len(at) == len(self.pieces):
                break
        for n, ls in sorted(self.pieces, key=lambda x: at[x[0]]):
            self.raw('\t.org %s + %d' % (table, 8192 + 16 * at[n]))
            self.raw('\t.type %s,@function\n%s:' % (n, n))
            self.o += ls
            self.raw('\t.size %s, .-%s' % (n, n))
        self.pieces = []
    def line(self, s):
        lab = ''
        if s[:2] in ('1:', '2:'):
            lab, s = s[:2] + ' ', s[2:]
        self.o.append('\t' + lab + I(s))
    def raw(self, s):
        self.o.append(s)

def size(u):
    return len(u) if isinstance(u, tuple) else 1
def flat(us):
    r = []
    for u in us:
        r += list(u) if isinstance(u, tuple) else [u]
    return r
def nxt(m, ln):
    return ['lbu at,%d(PC)' % ln, 'bltz CY,ev%d_%d' % (ln, m.g), 'sll at,at,5', 'addu at,at,T', 'jr at', 'addiu PC,PC,%d' % ln if ln else 'nop']

HOT = [0xa5, 0xad, 0xbd, 0xb9, 0xa9, 0x85, 0x8d, 0x9d, 0x99, 0xd0, 0xf0, 0x10, 0x30, 0x90, 0xb0, 0x80, 0xc9, 0x29, 0x18, 0x69, 0x65, 0x38, 0xe9, 0xe5,
       0xaa, 0xa8, 0x8a, 0x98, 0xe8, 0xc8, 0xca, 0x88, 0xa2, 0xa0, 0xa6, 0xa4, 0xae, 0xac, 0x86, 0x84, 0xb7, 0xb1, 0x97, 0x91, 0xbf, 0x9f, 0xaf, 0x8f,
       0x20, 0x60, 0x22, 0x6b, 0xc2, 0xe2, 0x48, 0x68, 0xda, 0xfa, 0x5a, 0x7a, 0x0a, 0x4a, 0x64, 0x9c, 0x9e, 0xe6, 0xc6, 0xee, 0xce, 0x7c, 0x4c, 0xc5, 0xcd,
       0x05, 0x25, 0x09, 0x0b, 0x2b, 0x8b, 0xab, 0x5b, 0xb5, 0x95, 0xa3, 0x83, 0xe0, 0xc0, 0x7d, 0x79, 0xf4, 0x08, 0x28]

def joined(m, g):           # what comes behind JOIN, as text: many instructions have the same
    us, ln = g if g else ([], None)
    return JOIN in us and '\n'.join(flat(us[us.index(JOIN):]) + ([] if ln is None else nxt(m, ln)))
def emit_mode(out, m, stats, dup, often):
    """dup: the pieces that there are already, also of the modes before it with the same rare code; often: the texts that more than one instruction joins"""
    rest = {}
    out.raw('\t.p2align %d' % STRIDE)
    out.raw('table_%d:' % m.k)
    for op in range(256):
        g = gen(m, op)
        out.raw('\t.p2align 5')
        out.raw('i%02x_%d:' % (op, m.k))
        if g is None:
            out.line('b cstep_%d' % m.g)
            out.line('nop')
            continue
        us, ln = g
        end = [] if ln is None else nxt(m, ln)
        body = flat(us)
        stats[(m.k, op)] = len(body) + len(end)
        if len(body) + len(end) <= 8:
            for s in body + end:
                out.line(s)
            continue
        def shared(ls):             # a piece of its own, which can be there already; gives its name
            text = '\n'.join(ls)
            if text not in dup:
                dup[text] = 'r%02x_%d%s' % (op, m.k, 'j' if op in rest else '')
                rest.setdefault(op, []).append((dup[text], ls))
            return dup[text]
        join = us.index(JOIN) if JOIN in us else 0
        if join and sum(size(u) for u in us[:join]) <= 7 and isinstance(us[join - 1], str):
            for s in flat(us[:join - 1]):
                out.line(s)
            out.raw('\tb ' + shared(flat(us[join:]) + end))
            out.line(us[join - 1])
            continue
        # labels 1: 2: reach only inside one piece, so a unit list with labels is cut before the first branch to them
        best = None
        for k in range(len(us)):
            used = sum(size(u) for u in us[:k])
            if used > 6 or isinstance(us[k], tuple) or us[k][:2] in ('1:', '2:'):
                continue
            head = flat(us[:k])
            if any(('1f' in s and not any(t.startswith('1:') for t in head)) or ('2f' in s and not any(t.startswith('2:') for t in head)) for s in head):
                continue
            best = k
        if best is None:
            head, slot, tail = [], 'nop', us
        else:
            head, slot, tail = flat(us[:best]), us[best], us[best + 1:]
        for s in head:
            out.line(s)
        join = tail.index(JOIN) if JOIN in tail else 0
        if join > 1 and joined(m, g) in often and isinstance(tail[join - 1], str):
            tail = flat(tail[:join - 1]) + ['b ' + shared(flat(tail[join:]) + end), tail[join - 1]]
        else:
            tail = flat(tail) + end
        out.raw('\tb ' + shared(tail))
        out.line(slot)
    for op in [o for o in HOT if o in rest] + [o for o in rest if o not in HOT]:
        for lab, ls in rest[op]:
            out.piece(lab)
            for s in ls:
                out.line(s)

# What C may change: $8-$15, $24, $25, and $3; the others are the callee's to keep.  Most of them hardly ever change, and what
# changes them writes them down at once.  So a call only has to save two, and those that C wants to look at
LOST = ['SP', 'T', 'MR', 'DB', 'DP', 'C2', 'C3', 'CD', 'CW', 'CI', 'CY']
SEEN = ['SP', 'PC', 'A', 'X', 'Y', 'CY']
MOVING = [r for r in RAW if r not in ('MR', 'DB', 'DP', 'C2', 'C3', 'CD', 'CW', 'CI')]
def emit_shared(out, g):
    L = out.line
    def lab(s):
        if out.o[-2].split()[0] in ('b', 'jr'):     # nothing runs on into this one
            out.piece('%s_%d' % (s, g))
        else:
            out.raw('%s_%d:' % (s, g))
    fake = Mode(g << 2)
    lab('nt')                           # a branch that is not taken
    L('subu CY,CY,C2')
    for s in nxt(fake, 2):
        L(s)
    for k in range(5):
        lab('ev%d' % k)
        L('b near_%d' % g)
        L('addiu PC,PC,%d' % k)
    lab('near')                         # something happens soon: is there time for this instruction?
    L('lw a0,@NEAR(ST)')
    L('bltz a0,soft_%d' % g)
    L('lbu at,0(PC)')
    L('lw v0,@TIME(ST)')
    L('addu v0,v0,at')
    L('lbu v0,0(v0)')
    L('addu a0,a0,CY')
    L('subu a0,a0,v0')
    L('bltz a0,cstep_%d' % g)
    L('sll at,at,5')
    L('addu at,at,T')
    L('jr at')
    L('nop')
    lab('soft')                         # HDMA comes in this line.  Does it only count, and is the program not where it was then?
    L('lw a1,@COUNTS(ST)')
    L('beqz a1,late_%d' % g)
    L('lw a3,@TAKES(ST)')               # a byte for each line, with LOOK: C has to look at something before
    L('lb a3,0(a3)')
    L('lw a2,@WAS(ST)')
    L('bltz a3,late_%d' % g)
    L('subu a2,PC,a2')
    L('addiu a2,a2,9')
    L('sltiu a2,a2,18')
    L('beqz a2,1f')
    L('sw PC,@WAS(ST)')
    L('lw a2,@LATER(ST)')               # it is there again: perhaps it waits, C looks, but not in each line
    L('beqz a2,late_%d' % g)
    L('addiu a2,a2,-1')
    L('sw a2,@LATER(ST)')
    L('1:lw a3,@SEEN(ST)')              # bytes in the first 8 KiB: they come later, but as they are now
    L('beqz a3,2f')
    L('lw a2,@SLOTS(ST)')
    L('addiu at,a3,16')
    L('sw at,@SEEN(ST)')
    L('1:lw at,0(a3)')
    L('beqz at,3f')
    L('addiu a2,a2,-1')
    L('lwr v0,0(at)')
    L('lwl v0,3(at)')
    L('sw v0,0(a3)')
    L('3:bnez a2,1b')
    L('addiu a3,a3,4')
    L('2:lw a0,@BASE(ST)')
    L('lw a3,@TAKES(ST)')               # a byte for each line: 8 clocks, from the next multiple of 8 on to one of the next cycle
    L('lw v0,@SPD(ST)')
    L('lbu a2,0(a3)')
    L('addiu a3,a3,1')
    L('sw a3,@TAKES(ST)')
    L('sll a2,a2,3')
    L('addiu a1,a1,-1')
    L('subu a3,a0,CY')
    L('andi a3,a3,7')
    L('subu a2,a2,a3')
    L('divu zero,a2,v0')
    L('sw a1,@COUNTS(ST)')
    L('addiu a0,a0,1324')               # a line without the pause for the memory
    L('sw a0,@BASE(ST)')
    L('addiu CY,CY,1324')
    L('subu CY,CY,a2')
    L('subu CY,CY,v0')
    L('lbu at,0(PC)')
    L('lw a2,@THEN(ST)')
    L('mfhi a3')
    L('bnez a1,1f')
    L('addu CY,CY,a3')
    L('beqz a2,1f')                     # that was the last one, and from here on it must ask for each instruction
    L('addu CY,CY,a2')
    L('lw v0,@HARD(ST)')
    L('addu a0,a0,a2')
    L('sw a0,@BASE(ST)')
    L('sw v0,@NEAR(ST)')
    L('sw zero,@THEN(ST)')
    L('1:')
    for s in nxt(fake, 0)[1:]:
        L(s)
    lab('late')
    for r in ('NZ', 'CF', 'VF'):        # an interrupt puts them on the stack
        L('sw %s,@%s(ST)' % (r, r))
    L('bgezal zero,call_%d' % g)
    L('lw at,@F_LATE(ST)')
    L('lw PC,@PC(ST)')                  # an interrupt may have come
    for s in nxt(fake, 0):
        L(s)
    lab('cstep')                        # C does at least one instruction, and more until this loop may go on
    for r in MOVING:
        L('sw %s,@%s(ST)' % (r, r))
    L('lw $25,@F_OUT(ST)')
    L('jalr $25')
    L('move $16,ST')
    L('move ST,$16')
    L('lw a0,@STOP(ST)')
    L('bnez a0,leave_%d' % g)
    L('nop')
    if g == 0:
        out.raw('enter:')
    for r in RAW:
        L('lw %s,@%s(ST)' % (r, r))
    for s in nxt(fake, 0):
        L(s)
    for name in ('rd8', 'rd16', 'wr8', 'wr16', 'wd16'):
        lab('io_' + name)
        for s in CLEAN:
            L(s)
        L('lw at,@F_%s(ST)' % name.upper())
        L('b call_%d' % g)
        L('move a1,a2')
    lab('call')                         # the function at
    L('sw T,@T(ST)')
    L('move $25,at')
    for r in SEEN:
        L('sw %s,@%s(ST)' % (r, r))
    L('sw a0,16(sp)')
    L('sw a2,20(sp)')
    L('sw ra,24(sp)')
    L('jalr $25')
    L('sw ST,28(sp)')
    L('lw ST,28(sp)')
    L('lw a0,16(sp)')
    L('lw a2,20(sp)')
    L('lw ra,24(sp)')
    for r in LOST[1:]:
        L('lw %s,@%s(ST)' % (r, r))
    L('jr ra')
    L('lw SP,@SP(ST)')
    lab('far')                          # a jump inside the bank that is not ROM to ROM: a0 = 16 bits
    L('lw at,@PB(ST)')
    L('sll at,at,16')
    L('or a0,a0,at')
    lab('setpc')                        # a0 = 24 bits
    for s in LOOK:
        L(s)
    L('lw v0,0(at)')
    L('srl a1,a0,16')
    L('sw a1,@PB(ST)')
    L('andi a2,v0,16')                  # is it memory in which a program can run on?
    L('beqz a2,badpc_%d' % g)
    L('andi a2,v0,15')
    L('xor PC,v0,a0')
    L('andi PC,PC,0x1fff')
    L('xor PC,PC,v0')
    L('andi a1,a0,0xffff')
    L('subu a1,PC,a1')
    L('sw a1,@PCB(ST)')
    L('sll v0,a0,16')
    L('sra v0,v0,31')
    L('and a1,a1,v0')
    L('lw at,@SPD(ST)')
    L('beq at,a2,1f')
    L('sw a1,@JB(ST)')
    L('sw a2,@SPD(ST)')
    L('lw at,@PEN(ST)')
    L('sll C2,a2,1')
    L('addu C3,C2,a2')
    L('addiu CI,a2,6')
    L('addu CD,C2,at')
    L('addiu CD,CD,8')
    L('addiu CW,CD,8')
    for r in ('C2', 'C3', 'CI', 'CD', 'CW'):
        L('sw %s,@%s(ST)' % (r, r))
    L('1:lbu at,0(PC)')
    for s in nxt(fake, 0)[1:]:
        L(s)
    lab('badpc')                        # C looks up a0 itself
    L('andi PC,a0,0xffff')
    L('b cstep_%d' % g)
    L('sw zero,@PCB(ST)')
    lab('setd')                         # a0 = the new direct page; N and Z from it
    L('lw at,@D(ST)')
    L('subu DP,DP,at')
    L('sw a0,@D(ST)')
    L('addu DP,DP,a0')
    L('sll NZ,a0,16')
    L('sltiu at,a0,%d' % SLOW_D)
    L('xori at,at,1')
    L('lui v0,%d' % (1 << STRIDE + 2 - 16))
    L('or T,T,v0')
    L('xor T,T,v0')
    L('sll at,at,%d' % (STRIDE + 2))
    L('or T,T,at')
    L('andi at,a0,255')
    L('sltu at,zero,at')
    L('sll v0,at,2')
    L('sll at,at,1')
    L('addu at,at,v0')
    L('sw at,@PEN(ST)')
    L('addu CD,C2,at')
    L('addiu CD,CD,8')
    L('addiu CW,CD,8')
    for r in ('DP', 'CD', 'CW'):
        L('sw %s,@%s(ST)' % (r, r))
    for s in nxt(fake, 0):
        L(s)
    def pack():                         # -> a2
        for s in ('ext a2,T,%d,2' % STRIDE, 'sll a2,a2,4', 'lw at,@IFL(ST)',
                  'or a2,a2,at', 'or a2,a2,CF', 'srl at,NZ,31', 'sll at,at,7', 'or a2,a2,at', 'srl at,VF,31', 'sll at,at,6', 'or a2,a2,at',
                  'sltiu v0,NZ,1', 'andi at,NZ,1', 'or v0,v0,at', 'sll v0,v0,1', 'or a2,a2,v0'):
            L(s)
    lab('php')
    pack()
    L('sb a2,0(SP)')
    L('addiu SP,SP,-1')
    for s in nxt(fake, 1):
        L(s)
    lab('rep')
    L('move a3,a2')
    pack()
    L('or a2,a2,a3')
    L('xor a2,a2,a3')
    L('addiu CY,CY,-6')
    L('b setp_%d' % g)
    L('addiu PC,PC,2')
    lab('sep')
    L('move a3,a2')
    pack()
    L('or a2,a2,a3')
    L('addiu CY,CY,-6')
    L('addiu PC,PC,2')
    lab('setp')                         # a2 = the new P
    L('ext at,T,%d,1' % (STRIDE + 1))
    L('beqz at,1f')
    L('nop')
    L('or A,A,B')
    L('1:li v0,3')
    L('sll v0,v0,%d' % STRIDE)
    L('or T,T,v0')
    L('xor T,T,v0')
    L('ext at,a2,4,2')
    L('sll at,at,%d' % STRIDE)
    L('or T,T,at')
    L('andi at,a2,32')
    L('beqz at,1f')
    L('andi at,a2,16')
    L('andi B,A,0xff00')
    L('andi A,A,0xff')
    L('1:beqz at,1f')
    L('andi CF,a2,1')
    L('andi X,X,0xff')
    L('andi Y,Y,0xff')
    L('1:sll VF,a2,25')
    L('sll NZ,a2,24')
    L('srl NZ,NZ,31')
    L('sll NZ,NZ,31')
    L('ext at,a2,1,1')
    L('li v0,2')
    L('subu at,v0,at')
    L('or NZ,NZ,at')
    L('lw v0,@IFL(ST)')
    L('andi at,a2,12')
    L('sw at,@IFL(ST)')
    L('xori at,at,4')
    L('ori v0,v0,8')
    L('and v0,v0,at')
    L('bnez v0,free_%d' % g)            # interrupts are allowed again, one may wait; or decimal mode
    L('lbu at,0(PC)')
    for s in nxt(fake, 0)[1:]:
        L(s)
    lab('free')
    L('andi v0,v0,8')
    L('bnez v0,cstep_%d' % g)
    L('lw at,@F_FREE(ST)')
    L('beqz at,cstep_%d' % g)           # its owner has nothing better
    L('nop')
    L('bgezal zero,call_%d' % g)
    L('nop')
    for s in nxt(fake, 0):
        L(s)
    lab('leave')
    for i in range(9):
        L('lw $%d,%d(sp)' % (16 + i if i < 8 else 30, 32 + 4 * i))
    L('lw $31,68(sp)')
    L('lw $28,72(sp)')
    L('jr $31')
    L('addiu sp,sp,80')

def main():
    out, stats, dups = Out(), {}, ({}, {})
    joins = collections.Counter(t for g in (0, 1) for op in range(256) for t in {joined(Mode(k), gen(Mode(k), op)) for k in range(4 * g, 4 * g + 4)} if t)
    want = {}
    if len(sys.argv) > 2:
        with open(sys.argv[2]) as f:
            want = {l.split()[0][9:]: int(l.split()[1]) for l in f if l.startswith('cpu_mips:')}
    out.raw('/* made by cpu_mips.py */\n\t.set noreorder\n\t.set noat\n\t.set nomacro\n\t.set mips32r2\n\t.section .text.cpu_mips,"ax",@progbits')
    out.raw('\t.p2align %d\n\t.globl cpu_mips_tables\ncpu_mips_tables:' % STRIDE)
    for k in range(8):
        emit_mode(out, Mode(k), stats, dups[k >> 2], {t for t, n in joins.items() if n > 1})
        if k % 4 == 1:
            emit_shared(out, k >> 2)
        if k == 1:
            out.front.append('\t.globl cpu_mips_run')
            out.piece('cpu_mips_run')
            out.line('addiu sp,sp,-80')
            for i in range(9):
                out.line('sw $%d,%d(sp)' % (16 + i if i < 8 else 30, 32 + 4 * i))
            out.line('sw $31,68(sp)')
            out.line('sw $28,72(sp)')
            out.line('b enter')
            out.line('move ST,$4')
        out.put_pieces('table_%d' % k, want)
    out.raw('\t.globl cpu_mips_end\ncpu_mips_end:')
    print('\n'.join(out.o))
    with open(sys.argv[1], 'w') as f:
        f.write('/* made by cpu_mips.py: the block that both sides use */\n#pragma once\nstruct cpu_mips {\n')
        for k, v in OFF.items():
            f.write('\tuint32_t %s;\n' % k.lower())
        f.write('};\nenum { CPU_STRIDE = %d, CPU_SLOW_D = %d };\n' % (STRIDE, SLOW_D))
    assert not os.environ.get('SIZES') or not print('\n'.join('%d %02x %d' % (*k, v) for k, v in sorted(stats.items())), file=sys.stderr)
main()
