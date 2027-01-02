#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""cpu_mips.py HEADER [PLACES] > cpu_mips.S: writes the fast 6502 in MIPS assembly, and the block of registers it shares with cpu_mips.h.

Written from the tables of the processor in facts/cpu.md; what it does is compared with cpu.h, instruction by instruction
(test/cpu_mips.c) and game by game.  No source of an emulator was read for it.

The design, made for a cache of 16 KiB in 2 ways where a miss costs as much as 100 instructions:
- An instruction's code starts at TABLE + code * 64, so finding it needs no load.  Instructions whose codes differ by 128 share
  their place in the cache, and there are two ways: the table never pushes itself out.
- Each instruction ends by finding the next one.  On the way there it has read the byte behind that code into M: for most
  instructions this is the operand, and for those of one byte it is the code of the one after.
- All registers of the 6502 are in registers.  N and Z are one: the last result, at the top.  N and Z at once (only BIT, PLP
  and RTI can do that) is left to C until another result comes.
- CY counts down to the next thing that the processor could notice.  Every instruction ends with that check, so an
  interrupt comes after the right one.
- All that it works with lies behind one register, BASE: the work RAM, a map of the address space in pages of 256 bytes to
  read and one to write, and the block that C sees.
- A page that is not plain memory goes to C, but only for the access (io_...).
- What does not fit into 64 bytes goes on in a piece somewhere else: in the places of the instructions that no program uses,
  or behind the table.  Those that go on in the same way share it.
- Where those pieces lie is free: PLACES (layout/places.txt) has lines "cpu_mips:PIECE PLACE", PLACE in units of 16 bytes modulo
  8 KiB, one way of the cache.  "PIECE+PIECE" are two that are needed together and lie one behind the other.
- What is rare goes to C as a whole (cstep): BRK, RTI, CLI, SEI, the unofficial instructions, and what would leave page 0 or the
  stack at their ends.  Such an instruction has changed nothing yet when it finds out.
"""
import collections
import os
import re
import sys

R = dict(PC='$16', A='$17', X='$18', Y='$19', S='$20', NZ='$21', CF='$22', CY='$23', BASE='$30', VF='$24', TAB='$25',
         op='$2', M='$3', p='$8', t='$9', z='$10', c='$11', r='$12', w='$13',
         at='$1', a0='$4', a1='$5', a2='$6', a3='$7', ra='$31', sp='$29', zero='$0')
RAM = 0                         # BASE is the address of the work RAM, which begins nes; what stands below lies in front of it
BEFORE = 0x900
RD, WR = -BEFORE, -BEFORE + 0x404       # 256 words each, and one more for FFFF + index
ST = -BEFORE + 0x808
OFF = {}
n = ST
for f in ('PC', 'A', 'X', 'Y', 'S', 'NZ', 'CF', 'CY', 'VF', 'TAB', 'PCB', 'DI', 'RA', 'F_IN', 'F_OUT', 'F_C', 'F_WAIT', 'STOP',
          'NONE', 'WAIT0', 'WAIT1', 'WAIT2', 'WAIT3', 'WAIT4', 'WAIT5', 'WAIT6', 'WAIT7', 'WAITJ', 'ODD'):
    OFF[f] = n
    n += 4
SLOT = 6

def I(s):
    out = []
    for w in s.replace(',', ' , ').replace('(', ' ( ').replace(')', ' ) ').split():
        if w[0] == '@':
            e = w[1:].split('+')
            w = str({'RAM': RAM, 'RD': RD, 'WR': WR, **OFF}[e[0]] + (int(e[1], 0) if len(e) > 1 else 0))
        out.append(R.get(w, w))
    return ' '.join(out).replace(' , ', ', ').replace(' ( ', '(').replace(' )', ')')

JOIN = ()                       # from here on many instructions go the same way: a piece that they share may begin here

def go(last='', code='op'):     # to the next instruction, whose code is already there; PC and CY are right; last: what is still to be done
    o = ['sll op,%s,%d' % (code, SLOT), 'addu op,op,TAB', 'blez CY,out', last, 'jr op', 'lbu M,1(PC)']
    return o if last else [o[0], o[2], o[1]] + o[4:]
def end(n, clocks, last=''):
    """the whole way, for an instruction of n bytes: its code comes from memory, or is already in M"""
    if n == 1:
        return ['addiu PC,PC,1', 'addiu CY,CY,-%d' % clocks] + go(last, 'M')
    return ['lbu op,%d(PC)' % n, 'addiu PC,PC,%d' % n, 'addiu CY,CY,-%d' % clocks] + go(last)

def nz(r):
    return 'sll NZ,%s,24' % r

# ---------------------------------------------------------------- addresses: M is the operand byte

def ea(mode, write):
    """-> (kind, list, n, clocks).  kind 'z': the place in memory is z.  'b': the page (of the map) is p, the byte in it M, and t is there
    for io_...: the list ends with an open call, whose delay slot takes the clocks"""
    page = ['sll t,t,2', 'addu t,t,BASE', 'lw p,@%s(t)' % ('WR' if write else 'RD')]
    x = 'crossw' if write else 'crossr'
    if mode == 'zp':
        return 'z', ['addu z,M,BASE'], 2, 3
    if mode in ('zpx', 'zpy'):
        return 'z', ['addu z,M,' + mode[2].upper(), 'andi z,z,255', 'addu z,z,BASE'], 2, 4
    if mode == 'abs':
        return 'b', ['lbu t,2(PC)'] + page, 3, 4
    if mode in ('abx', 'aby'):
        i = mode[2].upper()
        return 'b', ['lbu t,2(PC)', 'addu M,M,' + i] + page[:2] + ['sll c,M,23', ('bltzal c,' + x, page[2])], 3, 5 if write else 4
    if mode == 'izy':
        return 'b', ['addiu at,M,-255', ('beqz at,cstep', 'addu z,M,BASE'), 'lbu t,1(z)', 'lbu M,0(z)', 'addu M,M,Y'] + page[:2] + \
            ['sll c,M,23', ('bltzal c,' + x, page[2])], 2, 6 if write else 5
    if mode == 'izx':
        return 'b', ['addu z,M,X', 'andi z,z,255', 'addiu at,z,-255', ('beqz at,cstep', 'addu z,z,BASE'), 'lbu t,1(z)', 'lbu M,0(z)'] + page, 2, 6

def load(mode, ops, last):      # ops: what to do with the byte, which is in register ops[0]; the last thing goes into the delay slot
    r, todo = ops[0], list(ops[1:])
    if mode == 'imm':
        return ([] if r == 'M' else ['move %s,M' % r]) + ['lbu op,2(PC)', 'addiu PC,PC,2', 'addiu CY,CY,-2', JOIN] + todo + go(last)
    k, a, n, clk = ea(mode, False)
    if k == 'z':
        return a + ['lbu %s,0(z)' % r, 'lbu op,%d(PC)' % n, 'addiu PC,PC,%d' % n, 'addiu CY,CY,-%d' % clk, JOIN] + todo + go(last)
    return a + [('bgezal p,io_rd', 'addiu CY,CY,-%d' % clk), 'lbu op,%d(PC)' % n, 'addiu PC,PC,%d' % n, 'addu p,p,M', JOIN, 'lbu %s,0(p)' % r] + \
        ([JOIN] if len(todo) > 3 else []) + todo + go(last)

def store(mode, r):
    k, a, n, clk = ea(mode, True)
    if k == 'z':
        return a + ['sb %s,0(z)' % r] + end(n, clk)
    # with an index the address is read before: registers notice that, so cpu.h does it.  ODD says how far they go
    io = 'io_w' if mode == 'abs' or mode == 'izx' else 'io_%d' % clk
    return a + [('bgezal p,' + io + r, 'addiu CY,CY,-%d' % clk), 'addu p,p,M', 'sb %s,0(p)' % r, JOIN, 'lbu op,%d(PC)' % n, 'addiu PC,PC,%d' % n] + go()

# ---------------------------------------------------------------- what is done with the byte: (list, last)

ALU = {
    'lda': (['A'], nz('A')), 'ldx': (['X'], nz('X')), 'ldy': (['Y'], nz('Y')),
    'and': (['M', 'and A,A,M'], nz('A')), 'ora': (['M', 'or A,A,M'], nz('A')), 'eor': (['M', 'xor A,A,M'], nz('A')),
    'adc': (['M', 'addu r,A,M', 'addu r,r,CF', 'xor VF,A,r', 'xor c,M,r', 'and VF,VF,c', 'srl CF,r,8', 'andi A,r,255'], nz('r')),
    'sbc': (['M', 'xori M,M,255', 'addu r,A,M', 'addu r,r,CF', 'xor VF,A,r', 'xor c,M,r', 'and VF,VF,c', 'srl CF,r,8', 'andi A,r,255'], nz('r')),
    'cmp': (['M', 'subu r,A,M', 'sltu CF,A,M', 'xori CF,CF,1'], nz('r')),
    'cpx': (['M', 'subu r,X,M', 'sltu CF,X,M', 'xori CF,CF,1'], nz('r')),
    'cpy': (['M', 'subu r,Y,M', 'sltu CF,Y,M', 'xori CF,CF,1'], nz('r')),
    # N is bit 7 of the byte, Z the answer: as one number that works unless both are set
    'bit': (['M', 'and c,A,M', 'sll VF,M,1', ('beqz c,bitz', nz('M'))], ''),
}
CHANGE = {
    'inc': (['addiu r,r,1'], nz('r')), 'dec': (['addiu r,r,-1'], nz('r')),
    'asl': (['srl CF,r,7', 'sll r,r,1'], nz('r')), 'lsr': (['andi CF,r,1', 'srl r,r,1'], nz('r')),
    'rol': (['sll r,r,1', 'or r,r,CF', 'srl CF,r,8'], nz('r')), 'ror': (['sll CF,CF,8', 'or r,r,CF', 'andi CF,r,1', 'srl r,r,1'], nz('r')),
}
def change(mode, op):
    todo, last = CHANGE[op]
    if mode == 'acc':
        return [re.sub(r'\br\b', 'A', s) for s in todo] + (['andi A,A,255'] if op in ('asl', 'rol') else []) + end(1, 2, nz('A'))
    if mode in ('zp', 'zpx'):
        k, a, n, clk = ea(mode, False)
        return a + ['lbu r,0(z)', 'addiu CY,CY,-%d' % (clk + 2), JOIN] + todo + ['sb r,0(z)', 'lbu op,2(PC)', 'addiu PC,PC,2'] + go(last)
    k, a, n, clk = ea(mode, True)
    # only where the same memory is read and written
    a = [s for s in a if not isinstance(s, tuple)] + [('bltz c,cstep', a[-1][1])] if mode == 'abx' else a
    return a + [('bgez p,cstep', 'lw c,@RD(t)'), ('bne c,p,cstep', 'addu z,p,M'), 'lbu r,0(z)', 'addiu CY,CY,-%d' % (7 if mode == 'abx' else 6)] + todo + \
        ['sb r,0(z)', 'lbu op,3(PC)', 'addiu PC,PC,3'] + go(last)

# a branch.  It looks for interrupts one clock earlier if it is taken and stays in its page: outb knows.  A loop that only waits
# is left to C: its head is in WAITn
def branch(test, n, waits):
    return [(test % 'notb', 'lb r,1(PC)'), 'addiu PC,PC,2', 'addu r,PC,r', 'xor c,r,PC', 'srl c,c,8', ('bnez c,far', 'lbu op,0(r)')] + \
        (['lw c,@WAIT%d(BASE)' % n, 'addiu CY,CY,-3', ('beq c,r,wait', 'move PC,r')] if waits else ['move PC,r', 'addiu CY,CY,-3']) + \
        [JOIN, 'sll op,op,%d' % SLOT, ('blez CY,outb', 'addu op,op,TAB'), 'jr op', 'lbu M,1(PC)']
AGAIN = ['lbu M,1(PC)']         # the code of the next one, once more: it may lie in the stack, where a byte was just put
BRANCH = {0x10: 'bltz NZ,%s', 0x30: 'bgez NZ,%s', 0x50: 'V1', 0x70: 'V0', 0x90: 'bnez CF,%s', 0xb0: 'beqz CF,%s', 0xd0: 'beqz NZ,%s', 0xf0: 'bnez NZ,%s'}

def jump(before, clocks, first='sll t,t,8'):    # to hi t, lo M.  'before' is done when it is certain that there is memory; then t is hi * 256
    return ['sll c,t,2', 'addu c,c,BASE', 'lw p,@RD(c)', ('bgez p,cstep', first)] + before + \
        ['subu at,p,t', 'sw at,@PCB(BASE)', 'addu PC,p,M', 'lbu op,0(PC)', 'addiu CY,CY,-%d' % clocks] + go()

def gen(op):
    m = MODES.get(op)
    if m:
        what, mode = m
        if what in ALU:
            return load(mode, *ALU[what])
        if what in CHANGE:
            return change(mode, what)
        return store(mode, what[2].upper())
    if op in BRANCH:
        t = BRANCH[op]
        if t[0] == 'V':
            b = branch(('bnez at,%s' if t == 'V1' else 'beqz at,%s'), op >> 5, False)
            return ['andi at,VF,128'] + b
        return branch(t, op >> 5, op in (0x10, 0x30, 0xd0, 0xf0))
    if op in MOVE:
        a, b = MOVE[op]
        return ['move %s,%s' % (a, b)] + end(1, 2, nz(a) if a != 'S' else '')
    if op in STEP:
        r, d = STEP[op]
        return ['addiu %s,%s,%d' % (r, r, d), 'andi %s,%s,255' % (r, r)] + end(1, 2, nz(r))
    if op in (0x18, 0x38, 0xb8):
        return end(1, 2, {0x18: 'move CF,zero', 0x38: 'li CF,1', 0xb8: 'move VF,zero'}[op])
    if op == 0xea:
        return end(1, 2)
    if op == 0xd8:
        return ['lw at,@DI(BASE)', 'andi at,at,4', 'sw at,@DI(BASE)'] + end(1, 2)
    if op == 0x48:
        return ['addu z,BASE,S', 'sb A,@RAM+0x100(z)', 'addiu S,S,-1', 'andi S,S,255'] + AGAIN + end(1, 3)
    if op == 0x68:
        return ['addiu S,S,1', 'andi S,S,255', 'addu z,BASE,S', 'lbu A,@RAM+0x100(z)'] + end(1, 4, nz('A'))
    if op == 0x08:
        return ['addu z,BASE,S', 'lw r,@DI(BASE)', 'srl c,NZ,31', 'sll c,c,7', 'or r,r,c', 'andi c,VF,128', 'srl c,c,1', 'or r,r,c', 'or r,r,CF',
                'sltiu c,NZ,1', 'sll c,c,1', 'or r,r,c', 'ori r,r,0x30', 'sb r,@RAM+0x100(z)', 'addiu S,S,-1', 'andi S,S,255'] + AGAIN + end(1, 3)
    if op == 0x28:              # only if it does not change I, and not N and Z at once
        return ['addiu r,S,1', 'andi r,r,255', 'addu z,BASE,r', 'lbu c,@RAM+0x100(z)', 'lw t,@DI(BASE)', 'andi w,c,0x82', 'addiu w,w,-0x82',
                ('beqz w,cstep', 'andi t,t,4'), 'andi w,c,4', ('bne w,t,cstep', 'andi w,c,12'), 'sw w,@DI(BASE)', 'move S,r', 'andi CF,c,1', 'sll VF,c,1',
                'andi w,c,0x82', 'xori w,w,2'] + end(1, 4, nz('w'))
    if op == 0x4c:
        return ['lbu t,2(PC)', 'sll c,t,2', 'addu c,c,BASE', 'lw p,@RD(c)', ('bgez p,cstep', 'sll t,t,8'), 'subu at,p,t', 'sw at,@PCB(BASE)', 'addu r,p,M',
                ('beq r,PC,waitj', 'addiu CY,CY,-3'), JOIN, 'lw c,@WAITJ(BASE)', 'move PC,r', ('beq c,r,waitj', 'lbu op,0(r)')] + go()
    if op == 0x20:
        # its last byte is read behind the two that it writes, and they may have hit it: jsr2
        return ['lbu t,2(PC)', 'sltiu c,S,2', ('bnez c,cstep', 'lw w,@PCB(BASE)')] + \
            jump(['subu r,r,w', 'addu z,BASE,S', 'srl c,r,8', 'sb c,@RAM+0x100(z)', 'sb r,@RAM+0xff(z)', 'lbu c,2(PC)', 'addiu S,S,-2',
                  ('bne c,t,jsr2', 'sll t,t,8')], 6, 'addiu r,PC,2')
    if op == 0x60:              # back to the first byte of a page: it need not lie behind the last one of the page before
        return ['sltiu c,S,254', ('beqz c,cstep', 'addu z,BASE,S'), 'lbu M,@RAM+0x101(z)', 'lbu t,@RAM+0x102(z)', 'addiu M,M,1', 'srl c,M,8',
                ('bnez c,cstep', 'sll c,t,2')] + jump(['addiu S,S,2'], 6)[1:]
    if op == 0x6c:              # the pointer must not lie at the end of a page
        return ['addiu at,M,-255', ('beqz at,cstep', 'lbu t,2(PC)'), 'sll t,t,2', 'addu t,t,BASE', 'lw p,@RD(t)', ('bgez p,cstep', 'addu p,p,M'),
                'lbu M,0(p)', 'lbu t,1(p)', JOIN] + jump([], 5)
    return None

MODES = {}
for base, what in ((0x00, 'ora'), (0x20, 'and'), (0x40, 'eor'), (0x60, 'adc'), (0xa0, 'lda'), (0xc0, 'cmp'), (0xe0, 'sbc'), (0x80, 'sta')):
    for k, mode in ((1, 'izx'), (5, 'zp'), (9, 'imm'), (0xd, 'abs'), (0x11, 'izy'), (0x15, 'zpx'), (0x19, 'aby'), (0x1d, 'abx')):
        if (what, mode) != ('sta', 'imm'):
            MODES[base + k] = what, mode
for base, what in ((0x00, 'asl'), (0x20, 'rol'), (0x40, 'lsr'), (0x60, 'ror'), (0xc0, 'dec'), (0xe0, 'inc')):
    for k, mode in ((6, 'zp'), (0xe, 'abs'), (0x16, 'zpx'), (0x1e, 'abx')) + (((0xa, 'acc'),) if base < 0x80 else ()):
        MODES[base + k] = what, mode
MODES.update({0xa2: ('ldx', 'imm'), 0xa6: ('ldx', 'zp'), 0xae: ('ldx', 'abs'), 0xb6: ('ldx', 'zpy'), 0xbe: ('ldx', 'aby'),
              0xa0: ('ldy', 'imm'), 0xa4: ('ldy', 'zp'), 0xac: ('ldy', 'abs'), 0xb4: ('ldy', 'zpx'), 0xbc: ('ldy', 'abx'),
              0x86: ('stx', 'zp'), 0x8e: ('stx', 'abs'), 0x96: ('stx', 'zpy'), 0x84: ('sty', 'zp'), 0x8c: ('sty', 'abs'), 0x94: ('sty', 'zpx'),
              0xe0: ('cpx', 'imm'), 0xe4: ('cpx', 'zp'), 0xec: ('cpx', 'abs'), 0xc0: ('cpy', 'imm'), 0xc4: ('cpy', 'zp'), 0xcc: ('cpy', 'abs'),
              0x24: ('bit', 'zp'), 0x2c: ('bit', 'abs')})
MOVE = {0xaa: ('X', 'A'), 0xa8: ('Y', 'A'), 0x8a: ('A', 'X'), 0x98: ('A', 'Y'), 0xba: ('X', 'S'), 0x9a: ('S', 'X')}
STEP = {0xe8: ('X', 1), 0xc8: ('Y', 1), 0xca: ('X', -1), 0x88: ('Y', -1)}

# ---------------------------------------------------------------- writing it down

def size(u):
    return len(u) if isinstance(u, tuple) else 1
def flat(us):
    r = []
    for u in us:
        r += list(u) if isinstance(u, tuple) else [u]
    return r

class Out:
    def __init__(self):
        self.slots = {}         # code -> lines
        self.pieces = []        # (name, lines)
        self.names = {}         # text -> name
    def piece(self, name, us):
        ls = flat(us)
        text = '\n'.join(ls)
        if text in self.names:
            return self.names[text]
        self.names[text] = name
        self.pieces.append((name, ls))
        return name

ROOM = 1 << SLOT - 2
def cut(out, op, us, often):
    """into the slot what fits, the rest into a piece: at a JOIN if other instructions go on in the same way, else as late as possible"""
    if sum(size(u) for u in us) <= ROOM:
        return flat(us)
    best = None
    for k in range(1, len(us)):
        used = sum(size(u) for u in us[:k])
        if used + 1 > ROOM or isinstance(us[k - 1], tuple) or us[k - 1] == ():
            continue
        # the instruction before the cut goes into the delay slot of the jump there
        shared = us[k] == () and often['\n'.join(flat(us[k:]))] > 1
        if best is None or shared or not best[1]:
            best = k, shared
    k = best[0]
    name = out.piece('r%02x' % op, us[k:])
    return flat(us[:k - 1]) + ['b ' + name] + flat([us[k - 1]])

CALLED = ['VF', 'CY']           # what C may lose, or wants to see; TAB comes back from the block

def shared_pieces(out):
    P = lambda name, *us: out.pieces.append((name, flat(us)))
    # the index leads into the next page.  The page before has to be memory, too, as it is read at first
    # and a read behind it, too: C could not know what was on the bus before
    P('crossr', ('bgez p,cstep', 'lw p,@RD+4(t)'), ('bgez p,cstep', 'addiu t,t,4'), 'addiu M,M,-256', 'jr ra', 'addiu CY,CY,-1')
    P('crossw', ('bgez p,cstep', 'lw p,@WR+4(t)'), 'addiu t,t,4', 'jr ra', 'addiu M,M,-256')
    # a branch that is not taken; one into another page; BIT with the answer zero
    P('notb', *end(2, 2))
    P('far', 'lw p,@PCB(BASE)', 'addiu CY,CY,-4', 'subu r,r,p', 'andi r,r,0xffff', 'srl t,r,8', 'sll t,t,2', 'addu t,t,BASE', 'lw p,@RD(t)',
      ('bgez p,cfar', 'andi c,r,255'), 'addu PC,p,c', 'subu r,PC,r', 'sw r,@PCB(BASE)', 'lbu op,0(PC)', *go())
    P('jsr2', 'srl t,t,8', 'sb M,1(PC)', 'addiu S,S,2', 'b cstep', 'sb t,2(PC)')
    P('cfar', 'addiu CY,CY,4', 'b cstep', 'addiu PC,PC,-2')
    P('bitz', ('bltz NZ,bitnz', 'nop'), *go('move NZ,zero'))
    # the bytes that are no memory.  C gets the address, and PC: it is still that of this instruction
    P('io_rd', 'subu a0,t,BASE', 'sw ra,@RA(BASE)', 'sll a0,a0,6', 'sw VF,@VF(BASE)', 'sw A,@A(BASE)', 'lw $25,@F_IN(BASE)', 'addu a0,a0,M', 'sw CY,@CY(BASE)', 'jalr $25',
      'move a1,PC', 'lw ra,@RA(BASE)', 'lw VF,@VF(BASE)', 'lw TAB,@TAB(BASE)', 'lw CY,@CY(BASE)', 'sb op,@NONE(BASE)', 'addiu p,BASE,@NONE', 'jr ra', 'move M,zero')
    for r in 'XYA':
        P('io_w' + r, 'b io_wr', 'move a1,' + r)
    P('io_6A', 'lw at,@ODD(BASE)', 'subu a0,t,BASE', 'sltu at,a0,at', ('beqz at,io_wA', 'nop'), 'b cstep', 'addiu CY,CY,6')
    # 4000-4013: nobody notices a read there.  Who comes from the page before, 3Fxx, has gone to C already: crossw
    P('io_5A', 'lw at,@ODD(BASE)', 'subu a0,t,BASE', 'sltu at,a0,at', ('beqz at,io_wA', 'sltiu at,M,0x14'), 'xori at,at,1', 'addiu a0,a0,-0x100',
      'or a0,a0,at', ('beqz a0,io_wA', 'nop'), 'b cstep', 'addiu CY,CY,5')
    P('io_wr', 'subu a0,t,BASE', 'sw ra,@RA(BASE)', 'sll a0,a0,6', 'sw VF,@VF(BASE)', 'lw $25,@F_OUT(BASE)', 'addu a0,a0,M', 'sw CY,@CY(BASE)', 'jalr $25',
      'move a2,PC', 'lw ra,@RA(BASE)', 'lw VF,@VF(BASE)', 'lw TAB,@TAB(BASE)', 'lw CY,@CY(BASE)', 'addu PC,PC,op', 'addiu p,BASE,@NONE', 'jr ra', 'move M,zero')
    # a loop that waits: C takes off the clocks of all rounds that change nothing
    P('wait', 'move PC,r', 'b waits', 'li a1,1')
    P('waitj', 'move PC,r', 'li a1,0')
    P('waits', 'move a0,PC', 'lw $25,@F_WAIT(BASE)', *['sw %s,@%s(BASE)' % (r, r) for r in ('A', 'X', 'Y', 'NZ', 'CF', 'VF', 'CY')],
      'jalr $25', 'sw a1,@RA(BASE)',
      'lw a1,@RA(BASE)', 'lw VF,@VF(BASE)', 'lw TAB,@TAB(BASE)', 'subu CY,CY,op', 'lbu op,0(PC)', 'sll op,op,%d' % SLOT, 'addu op,op,TAB',
      ('bgtz CY,1f', 'nop'), ('beqz a1,out', 'nop'), ('b outb', 'nop'), '1:jr op', 'lbu M,1(PC)')
    # to C, with all registers: 0 the time has come, 1 this instruction is one for C, 2 the same as 0 behind a branch, 3 N and Z are both set
    P('out', 'b all', 'li a0,0')
    P('cstep', 'b all', 'li a0,1')
    P('outb', 'b all', 'li a0,2')
    P('bitnz', 'li a0,3')
    regs = ['PC', 'A', 'X', 'Y', 'S', 'NZ', 'CF', 'CY', 'VF']
    P('all', *['sw %s,@%s(BASE)' % (r, r) for r in regs], 'lw $25,@F_C(BASE)', 'jalr $25', 'nop',
      'lw at,@STOP(BASE)', ('bnez at,leave', 'nop'))
    P('enter', *['lw %s,@%s(BASE)' % (r, r) for r in regs + ['TAB']], 'lbu op,0(PC)', 'sll op,op,%d' % SLOT, 'addu op,op,TAB', 'jr op', 'lbu M,1(PC)')
    P('cpu_mips_run', 'addiu sp,sp,-64', *['sw $%d,%d(sp)' % (16 + i if i < 8 else 30, 20 + 4 * i) for i in range(9)], 'sw ra,56(sp)', 'b enter', 'move BASE,a0')
    P('leave', *['lw $%d,%d(sp)' % (16 + i if i < 8 else 30, 20 + 4 * i) for i in range(9)], 'lw ra,56(sp)', 'jr ra', 'addiu sp,sp,64')

# a piece that runs on into the next one: both lie together
RUNS_ON = {'waitj': 'waits', 'bitnz': 'all', 'all': 'enter'}

def main():
    out, stats = Out(), {}
    gens = {op: gen(op) for op in range(256)}
    often = collections.Counter()
    for g in gens.values():
        for k, u in enumerate(g or []):
            if u == ():
                often['\n'.join(flat(g[k:]))] += 1
    for op, g in gens.items():
        if g:
            stats[op] = sum(size(u) for u in g)
            out.slots[op] = cut(out, op, g, often)
        else:
            out.slots[op] = ['b cstep', 'nop']
    shared_pieces(out)
    want = {}
    if len(sys.argv) > 2:
        with open(sys.argv[2]) as f:
            want = {tuple(l.split()[0][9:].split('+')): int(l.split()[1]) for l in f if l.startswith('cpu_mips:')}
    # chains of pieces that lie together
    chains, after = [], dict(RUNS_ON)
    body = dict(out.pieces)
    follows = set(after.values())
    for name, _ in out.pieces:
        if name in follows:
            continue
        ch = [name]
        while ch[-1] in after:
            ch.append(after[ch[-1]])
        chains.append(ch)
    first = {ch[0]: ch for ch in chains}
    place = {}                  # first of the first chain -> where to
    for names, p in want.items():
        if group := [first.pop(n) for n in names if n in first]:
            place[group[0][0]] = p
            chains = [ch for ch in chains if ch not in group] + [sum(group, [])]
    length = lambda ch: sum(len(body[n]) for n in ch)
    # the table as lines of 16 bytes: what is free, and then two ways of the cache behind it
    lines = (1 << 8 + SLOT) // 16 + 1024
    free = [True] * lines
    for op, ls in out.slots.items():
        for k in range((len(ls) + 3) // 4):
            free[op * (1 << SLOT) // 16 + k] = False
    at = {}
    def put(ch, p):
        k = (length(ch) + 3) // 4
        if p + k <= lines and all(free[p:p + k]):
            at[ch[0]] = p
            free[p:p + k] = [False] * k
            return True
        return False
    lost = 0
    for ch in sorted(chains, key=lambda c: (c[0] not in place, -length(c))):
        if ch[0] in place and not any(put(ch, place[ch[0]] % 512 + k * 512) for k in range(lines // 512)):
            lost += 1
        if ch[0] not in at and not any(put(ch, p) for p in range(lines)):
            raise SystemExit('no room for ' + ch[0])
    if want:
        print('cpu_mips: %d of %d pieces have a place, %d found no room at theirs' % (len(place), len(chains), lost), file=sys.stderr)
    starts = {n for n in body if n not in follows}
    ends = {}
    for n in starts:
        k = n
        while k in after:
            k = after[k]
        ends[k] = n
    o = ['/* made by cpu_mips.py */\n\t.set noreorder\n\t.set noat\n\t.set nomacro\n\t.set mips32r2\n\t.section .text.cpu_mips,"ax",@progbits',
         '\t.p2align %d\n\t.globl cpu_mips_tables\ncpu_mips_tables:' % (8 + SLOT)]
    todo = [(op << SLOT, 'i%02x' % op, [(None, ls)]) for op, ls in out.slots.items()] + \
        [(at[ch[0]] * 16, ch[0], [(n, body[n]) for n in ch]) for ch in chains]
    for where, name, parts in sorted(todo):
        o.append('\t.org cpu_mips_tables + %d' % where)
        for n, ls in parts:
            if n in ('cpu_mips_run',):
                o.append('\t.globl ' + n)
            o.append('%s:' % (n or name))
            if n in starts:     # layout/pack.py knows a piece by this name
                o.append('\t.type cpu_mips.%s, @function\ncpu_mips.%s:' % (n, n))
            for s in ls:
                lab = ''
                if s[:2] == '1:':
                    lab, s = '1: ', s[2:]
                o.append('\t' + lab + I(s))
            if n in ends:
                o.append('\t.size cpu_mips.%s, . - cpu_mips.%s' % (ends[n], ends[n]))
    o.append('\t.p2align 4\n\t.globl cpu_mips_end\ncpu_mips_end:')
    print('\n'.join(o))
    with open(sys.argv[1], 'w') as f:
        f.write('/* made by cpu_mips.py: what both sides use */\n#pragma once\n#include <stdint.h>\nstruct cpu_mips {\n')
        for k in OFF:
            f.write('\tuint32_t %s;\n' % k.lower())
        f.write('};\nenum { CPU_BEFORE = %d, CPU_SLOT = %d };	/* so many bytes in front of nes: the maps, and this block */\n' % (BEFORE, 1 << SLOT))
    if os.environ.get('SIZES'):
        print('\n'.join('%02x %s %d %d' % (k, MODES.get(k), v, len(out.slots[k])) for k, v in sorted(stats.items())), file=sys.stderr)
        print('\n'.join('%s %d' % (n, len(ls)) for n, ls in out.pieces), file=sys.stderr)
main()
