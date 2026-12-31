#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""cpu_mips.py HEADER > cpu_mips.S: writes the fast 68000 in MIPS assembly, and in HEADER the block of variables that it
shares with cpu_mips.h.

Written from m68k.h, which names its sources; what it does is compared with m68k.h, instruction by instruction and in
whole programs (test/cpu_mips.sh).  No source of an emulator was read for it.

The design, for a processor whose instruction cache holds 16 KiB and where a line that is missing costs as much as 100
instructions.  Games use some hundred different operation words in each picture, so what counts first is how many lines
of code all of them need together:

- A table has two places in the code for each of the 65536 operation words.  The first one reads the operand (r...: one
  for each size and mode) and goes on at the second one, the body, which does the work and goes to next, which fetches
  the next word and jumps.  So everything that several instructions have in common is there once.  The pieces of code are
  in an order that needs few lines of the cache at a time (HOT).
- The registers of the 68000 stay in memory, md.cpu; their numbers are taken out of the operation word when they are
  needed.
- The program counter is the address of the next word in our own memory.  It stays in one piece of memory, from BASE on,
  SIZE bytes long; whoever leaves it asks C where the program goes on (cpu_where()).
- One register, CY, counts the clocks (of md.clock) down to the next start of a line, where the 68000 loses some, or to
  the moment when C wants to have the machine back.  next looks at it once for each instruction, when it is over, as
  genesis_frame() does.  The first piece takes off the clocks of its access and 4 more, those of the last fetch, which
  every instruction has; the body takes off the rest before it writes.  So C can tell the clock of each access: it is
  DUE, the clock at which CY is 0, less CY.
- Flags: NZ is the result, so N is its sign and Z is "it is 0".  LT has the sign that the result would have in enough
  bits: N xor V, which is what "less than" means.  Bit 0 of CF is C; bit 1 is set when N is set although NZ is 0 (only
  BTST and its like can do that).  XF is X.
- An operand is always extended with its sign to 32 bits.
- The fast ways are there for the work memory, and for the program where it can only be read.  One look at the address
  finds out whether it is even and in the work memory.  Everything else goes to ..._x, far away, and to C if it is not
  memory.
- An instruction that cannot be done here changes nothing, or takes back what it has done (cpu_undo() in cpu_mips.h),
  and C does all of it: odd addresses, exceptions, the rare instructions.  That is "step".
- The queue: the two words behind an instruction are in the processor already when it writes.  Only a program in the
  work memory can notice.  While one runs there, M2 has a value that no address fits, so all accesses take the way
  ..._x, where writes look whether they hit the next words.
- At the start of a line "event" looks whether the program is still where it was a line ago: then it may be a loop that
  waits, and cpu_wait() in cpu_mips.h looks at it.

How the text is written: names instead of registers (R), "@NAME" is the place of a variable, "+" stands before what goes
into the slot behind a jump; where there is none, the program looks for one.  It also moves an instruction between a
load and its first use, if it can.
"""
import re
import sys

R = dict(zero='$0', at='$1', S='$2', D='$3', EA='$4', RAM='$5', BASE='$6', SIZE='$7', t0='$8', t1='$9', t2='$10',
         M3='$11', RX='$12', RY='$13',
         HA='$14', OP='$15', PC='$16', CY='$17', REG='$18', TAB='$19', NZ='$20', LT='$21', CF='$22', XF='$23', M1='$24',
         M2='$25', MB='$28',
         sp='$29', CODE='$30', RA='$31')
USE = """
 PC   address of the next word of the program        S    the operand that was read, with its sign
 CY   clocks until something is due; <= 0: now       D    the other operand
 REG  md.cpu: D0-D7 at 0, A0-A7 at 32                EA   the address as the 68000 has it
 TAB  the variables, and behind them the table       HA   the same in our memory, if it may be written there; else 0
 OP   the operation word * 4                         RX   md.cpu.d[bits 9-11 of the word]
 RA   the second place of the table: the body        RY   md.cpu.d[bits 0-2]
 NZ LT CF XF  the flags, see cpu_mips.py             t0 t1 t2 at  for anything
 CODE cpu_mips_code: what the table counts from      RAM  md.ram
 M1   00E00001, and MB, 00E00000: what is looked at of an address, for words and for bytes.  M2 what it must be then:
      MB, or 2 (never)
 M3   FFFE: a long word there ends at the other end of the work memory
 BASE SIZE  the piece of memory where the program is
"""
# the variables, a word each.  Those that are used most lie in the first lines
VARS = ('lines net last due  stop seen known cy  pcb base size m2  plain rom ram pend  wrote todo hole pc  op ea ra d  '
        'regs f_in f_out f_where  f_undo line_at total in_ram  stale touched alone poll  dull round late near  '
        'spare bank bus_end reg0  reg1 reg10 reg12 next  age bank0 bank1').split()
OFF = {v.upper(): 4 * i for i, v in enumerate(VARS)}
OFF['MAP'] = 4 * len(VARS)
OFF['BAD'] = OFF['MAP'] + 4 * 32
TABLE = OFF['BAD'] + 4 * 32
SR, NEXT, PCO = 72, 74, 68              # places in m68k_t: cpu_mips.h checks them
CLK = 7

# ---------------------------------------------------------------- text

def names(s):                           # the registers in the text of an instruction
    return re.findall(r'\b[A-Za-z][A-Za-z0-9]*\b', s)
def text(s):
    if s.startswith('li '):
        s = s.replace('li ', 'addiu ').replace(',', ',zero,', 1)
    op, _, a = s.partition(' ')
    a = re.sub(r'@(\w+)', lambda m: str(OFF[m.group(1)]), a)
    a = re.sub(r'\b[A-Za-z]\w*\b', lambda m: R.get(m.group(0), m.group(0)), a)
    return '\t%s\t%s' % (op, a) if a else '\t' + op
JUMPS = {'b', 'beq', 'bne', 'beqz', 'bnez', 'blez', 'bgtz', 'bltz', 'bgez', 'jr', 'jalr', 'bal'}
LOADS = {'lw', 'lh', 'lhu', 'lb', 'lbu'}
STORES = {'sw', 'sh', 'sb'}
def parts(s):                           # -> written, read, kind
    op, _, a = s.partition(' ')
    f = [x for x in names(a) if x in R]
    if op in STORES:
        return set(), set(f), 's'
    if op in JUMPS:
        return ({'RA'} if op in ('bal', 'jalr') else set()), set(f), 'j'
    if op in ('mult', 'multu', 'div', 'divu'):
        return {'hi'}, set(f), 'a'
    if op in ('mfhi', 'mflo'):
        return set(f[:1]), {'hi'}, 'a'
    w, r = set(f[:1]), set(f[1:])
    if op in ('movn', 'movz'):
        r |= w
    return w, r, 'l' if op in LOADS else 'a'
def base(s):
    m = re.search(r'\((\w+)\)', s)
    return {'PC': 'p', 'TAB': 'v'}.get(m.group(1), 'm')
def apart(a, b):                        # may the two change places?
    wa, ra, ka = parts(a)
    wb, rb, kb = parts(b)
    if (wa & (wb | rb) | wb & ra) - {'zero'} or 'j' in (ka, kb):
        return False
    return not ('s' in (ka, kb) and ka in 'ls' and kb in 'ls' and base(a) == base(b))
def order(block):                       # no use right behind a load
    left, out = list(block), []
    while left:
        ready = [i for i in range(len(left)) if all(apart(left[j], left[i]) for j in range(i))]
        late = parts(out[-1])[0] if out and parts(out[-1])[2] == 'l' else set()
        i = next((i for i in ready if not parts(left[i])[1] & late), ready[0])
        out.append(left.pop(i))
    return out
def code(ls):                           # fills the slots
    out, block = [], []
    def flush():
        out.extend(order(block))
        block.clear()
    i = 0
    while i < len(ls):
        s = ls[i]
        i += 1
        if s.endswith(':'):
            flush()
            out.append(s)
            continue
        op = s.split()[0]
        if op not in JUMPS:
            block.append(s)
            continue
        start = len(out)
        flush()
        if i < len(ls) and ls[i][0] == '+':
            out += [s, ls[i][1:]]
            i += 1
            continue
        w, r, _ = parts(s)
        slot = 'nop'
        for k in range(len(out) - 1, max(start, len(out) - 5) - 1, -1):
            if not parts(out[k])[0] & r and not parts(out[k])[0] & w and all(apart(out[k], x) for x in out[k + 1:]):
                slot = out.pop(k)
                break
        out += [s, slot]
    flush()
    return out

PIECES = {}                             # name -> lines
WHERE = {}                              # each label -> the piece that it is in
def piece(name, *ls):
    ls = [x for y in ls for x in ([y] if isinstance(y, str) else y)]
    for n in [name] + [x[:-1] for x in ls if x.endswith(':') and x[0] not in '.0123456789']:
        assert n not in WHERE, n
        WHERE[n] = name
    PIECES[name] = ls
count = [0]
def label():
    count[0] += 1
    return '.L%d' % count[0]
def clk(n):
    return 'addiu CY,CY,%d' % (-CLK * n)
def then(body):                         # where r... goes on
    return 'addiu RA,CODE,%s-cpu_mips_code' % body

RXA = ['srl RX,OP,9', 'andi RX,RX,0x1c', 'addu RX,RX,REG']
RYA = ['andi RY,OP,0x1c', 'addu RY,RY,REG']
HAA = ['andi HA,OP,0x1c', 'addu HA,HA,REG']
BYTES = {'b': 1, 'w': 2, 'l': 4}
LD = {'b': 'lb', 'w': 'lh', 'l': 'lw'}
ST = {'b': 'sb', 'w': 'sh', 'l': 'sw'}
TOP = {'b': 24, 'w': 16}
LOGIC = ['move LT,NZ', 'move CF,zero']

# ---------------------------------------------------------------- the way from one instruction to the next

piece('mvw_dr', RXA, 'sh S,0(RX)',
      'mvdone:', 'move NZ,S', 'move LT,S', 'move CF,zero',
      'next:', 'lhu OP,0(PC)', 'blez CY,event', '+sll OP,OP,2',
      'next2:', 'addu t1,OP,TAB', 'lhu t0,%d(t1)' % TABLE, 'lhu RA,%d(t1)' % (TABLE + 2), 'addiu PC,PC,2',
      'addu t0,t0,CODE', 'jr t0', '+addu RA,RA,CODE')

# ---------------------------------------------------------------- operands: r + size + mode

TIME = dict(ai=0, pi=0, pd=2, di=4, ix=6, aw=4, al=8, pc=4, px=6)      # the clocks of a mode, without the access
def index():                            # EA += the index register and 8 bits
    return ['lhu t0,0(PC)', 'srl t1,t0,10', 'andi t1,t1,0x3c', 'addu t1,t1,REG', 'lh t2,0(t1)', 'lw t1,0(t1)',
            'andi at,t0,0x800',
            'movn t2,t1,at', 'sll t0,t0,24', 'sra t0,t0,24', 'addiu PC,PC,2', 'addu EA,EA,t2', 'addu EA,EA,t0']
def address(m, n=0, r='RY'):            # -> EA; n: what (An)+ and -(An) add
    get = (RYA if r == 'RY' else RXA) + ['lw EA,32(%s)' % r]
    return {
        'ai': get,
        'pi': get + ['addiu t0,EA,%d' % n, 'sw t0,32(%s)' % r],
        'pd': get + ['addiu EA,EA,%d' % -n, 'sw EA,32(%s)' % r],
        'di': ['lh t0,0(PC)'] + get + ['addiu PC,PC,2', 'addu EA,EA,t0'],
        'ix': get + index(),
        'aw': ['lh EA,0(PC)', 'addiu PC,PC,2'],
        'al': ['lhu EA,0(PC)', 'lhu t0,2(PC)', 'addiu PC,PC,4', 'sll EA,EA,16', 'or EA,EA,t0'],
        'pc': ['lw t0,@PCB(TAB)', 'lh EA,0(PC)', 'subu t0,PC,t0', 'addiu PC,PC,2', 'addu EA,EA,t0'],
        'px': ['lw t0,@PCB(TAB)', 'subu EA,PC,t0'] + index(),
    }[m]
def fast(sz, x, r='t0'):                # EA -> r, its place in the work memory; or to x
    if sz == 'b':
        return ['and at,EA,MB', 'bne at,M2,' + x, '+andi t0,EA,0xffff', 'xori t0,t0,1', 'addu %s,t0,RAM' % r]
    if sz == 'w':
        return ['and at,EA,M1', 'bne at,M2,' + x, '+andi t0,EA,0xffff', 'addu %s,t0,RAM' % r]
    return ['and at,EA,M1', 'bne at,M2,' + x, '+andi t0,EA,0xffff', 'beq t0,M3,' + x, '+addu %s,t0,RAM' % r]
def get(sz, r, to='S', t='t0'):         # from memory
    if sz == 'l':
        return ['lhu %s,0(%s)' % (to, r), 'lhu %s,2(%s)' % (t, r), 'sll %s,%s,16' % (to, to),
                'or %s,%s,%s' % (to, to, t)]
    return ['%s %s,0(%s)' % (LD[sz], to, r)]
def put(sz, r, v, t='t1'):
    if sz == 'l':
        return ['srl %s,%s,16' % (t, v), 'sh %s,0(%s)' % (t, r), 'sh %s,2(%s)' % (v, r)]
    return ['%s %s,0(%s)' % (ST[sz], v, r)]
MODES = ['ai', 'pi', 'pd', 'di', 'ix', 'aw', 'al', 'pc', 'px']
ACCESS = {'b': 4, 'w': 4, 'l': 8}
def imm(sz, more=0):                    # -> D, with its clocks
    if sz == 'l':
        return ['lhu D,0(PC)', 'lhu t0,2(PC)', 'addiu PC,PC,4', clk(8 + more), 'sll D,D,16', 'or D,D,t0']
    return ['%s D,0(PC)' % LD[sz], 'addiu PC,PC,2'] + ([clk(4 + more)] if 4 + more else [])
def reader(sz, m, name, n):
    piece(name, address(m, n), clk(TIME[m] + ACCESS[sz] + 4), fast(sz, 'r%s_x' % sz, 'HA'), get(sz, 'HA'), 'jr RA')
    piece('#' + name, imm(sz), 'b ' + name)             # with # before it, to D
for sz in 'wbl':
    for m in MODES:
        reader(sz, m, 'r%s_%s' % (sz, m), BYTES[sz])
    # a register: its address is HA. dn: as if it were memory, so the body takes off 4 clocks for a write that does
    # not come
    piece('r%s_dr' % sz, HAA, clk(4), 'jr RA', '+%s S,0(HA)' % LD[sz])
    piece('#r%s_dr' % sz, imm(sz, 4), HAA, 'jr RA', '+%s S,0(HA)' % LD[sz])
    if sz != 'l':
        piece('r%s_dn' % sz, HAA, 'jr RA', '+%s S,0(HA)' % LD[sz])
        piece('#r%s_dn' % sz, imm(sz), HAA, 'jr RA', '+%s S,0(HA)' % LD[sz])
        piece('r%s_im' % sz, '%s S,0(PC)' % LD[sz], 'addiu PC,PC,2', 'jr RA', '+' + clk(8))
    if sz != 'b':
        piece('r%s_ar' % sz, HAA, clk(4), 'jr RA', '+%s S,32(HA)' % LD[sz])
piece('#r_bit', imm('w', 4), HAA, 'jr RA', '+lw S,0(HA)')               # the number of a bit, and all of a register
for m in ('pi', 'pd'):                  # the stack pointer stays even
    reader('b', m, 'rb_%s7' % m, 2)
piece('rl_im', 'lhu S,0(PC)', 'lhu t0,2(PC)', 'addiu PC,PC,4', clk(12), 'sll S,S,16', 'jr RA', '+or S,S,t0')
# only the address, for LEA and the like, and behind the mask of MOVEM
for m in ('ai', 'di', 'ix', 'aw', 'al', 'pc', 'px'):
    piece('a_' + m, address(m), clk(TIME[m] + 4), 'jr RA')
    piece('#a_' + m, 'lhu D,0(PC)', 'addiu PC,PC,2', 'b a_' + m)

# what is not in the work memory, or is odd
for sz in 'wbl':
    x = 'r%s_' % sz
    odd = [] if sz == 'b' else ['andi at,EA,1', 'bnez at,%sc' % x]
    flip = ['xori t1,t1,1'] if sz == 'b' else []
    piece(x + 'x', 'lw t2,@PLAIN(TAB)', 'sll t1,EA,8', 'sltu at,t1,t2', 'beqz at,%sy' % x, 'lw t2,@ROM(TAB)', odd,
          'srl t1,t1,8', flip, 'addu t1,t1,t2',
          'move HA,zero', get(sz, 't1'), 'jr RA')
    # at the end of 512 KiB
    end = {'b': [], 'w': [], 'l': ['srl at,EA,1', 'nor at,at,zero', 'sll at,at,14', 'beqz at,%sc' % x]}[sz]
    piece(x + 'y', 'and at,EA,MB', 'bne at,MB,%sm' % x, odd, 'andi t1,EA,0xffff',
          [] if sz != 'l' else ['beq t1,M3,%sc' % x], flip,
          'addu t1,t1,RAM', 'move HA,zero', get(sz, 't1'), 'jr RA',
          x + 'm:', 'srl t2,t1,27', 'sll t2,t2,2', 'addu t2,t2,TAB', 'lw t2,@MAP(t2)', 'beqz t2,%sc' % x, 'srl t1,t1,8',
          odd, end,
          'lw t0,@HOLE(TAB)', 'subu t0,t1,t0', 'addiu t0,t0,2', 'sltiu at,t0,4', 'bnez at,%sc' % x, flip,
          'addu t1,t1,t2', 'move HA,zero', get(sz, 't1'),
          'jr RA', x + 'c:', 'b readc', '+li RAM,%d' % BYTES[sz])
CONST = ['lui MB,0xe0', 'ori M1,MB,1', 'ori M3,zero,0xfffe', 'lw M2,@M2(TAB)', 'lw RAM,@RAM(TAB)', 'lw BASE,@BASE(TAB)',
         'lw SIZE,@SIZE(TAB)']
# through C, which gives S
piece('readc', 'lw M2,@F_IN(TAB)',
      'ccall:', 'sw CY,@CY(TAB)', 'sw PC,@PC(TAB)', 'sw OP,@OP(TAB)', 'sw RA,@RA(TAB)', 'sw D,@D(TAB)',
      'sw EA,@EA(TAB)', 'jalr M2', '+move SIZE,TAB',
      'lw t0,@TODO(TAB)', 'lw CY,@CY(TAB)', 'lw PC,@PC(TAB)', 'bnez t0,leave', 'lw OP,@OP(TAB)', 'lw RA,@RA(TAB)',
      'lw D,@D(TAB)', 'lw EA,@EA(TAB)',
      'move HA,zero', CONST, 'jr RA')
# S to EA
for sz in 'wbl':
    x = 'w%s_' % sz
    odd = [] if sz == 'b' else ['andi at,EA,1', 'bnez at,%sc' % x]
    piece('m%s_x' % sz, then('mvdone'),
          x + 'x:', 'and at,EA,MB', 'bne at,MB,%sc' % x, odd, 'andi t0,EA,0xffff',
          [] if sz != 'l' else ['beq t0,M3,%sc' % x],
          ['xori t0,t0,1'] if sz == 'b' else [], 'addu t0,t0,RAM', 'subu at,t0,PC',
          ['addiu at,at,2'] if sz == 'l' else [],
          'sltiu at,at,%d' % (6 if sz == 'l' else 4), 'bnez at,%sc' % x, 'lw t1,@WROTE(TAB)', 'addiu t1,t1,1',
          'sw t1,@WROTE(TAB)', put(sz, 't0', 'S'),
          'jr RA', x + 'c:', 'lw M2,@F_OUT(TAB)', 'move BASE,S', 'b ccall', '+li RAM,%d' % BYTES[sz])
    if sz == 'l':
        piece('vl_x', 'move S,NZ', 'b wl_x', '+' + then('next'))        # NZ, and for a byte or a word S or LT
    else:
        piece('u%s_x' % sz, 'move S,LT', 'v%s_x:' % sz, 'b w%s_x' % sz, '+' + then('next'))
def back(sz, v=None):                   # the result goes back to where the operand came from, and that is all
    v = v or result(sz)
    return ['beqz HA,%s%s_x' % ('v' if v in ('NZ', 'S') else 'u', sz)] + put(sz, 'HA', v) + ['b next']

# ---------------------------------------------------------------- MOVE

piece('mvb_dr', RXA, 'b mvdone', '+sb S,0(RX)')
piece('mvl_dr', RXA, 'b mvdone', '+sw S,0(RX)')
piece('mv_ar', RXA, 'b next', '+sw S,32(RX)')
def mv(sz, m, name, n):
    piece(name, address(m, n, 'RX'), clk(TIME[m] - (2 if m == 'pd' else 0) + ACCESS[sz]), fast(sz, 'm%s_x' % sz),
          put(sz, 't0', 'S'), 'b mvdone')
for m in MODES[:-2]:
    for sz in 'wbl':
        mv(sz, m, 'mv%s_%s' % (sz, m), BYTES[sz])
for m in ('pi', 'pd'):
    mv('b', m, 'mvb_%s7' % m, 2)

# ---------------------------------------------------------------- arithmetic with S and D

# LT is exact, NZ has the bits that stay

def add(sz, d, s, x=True):
    if sz == 'l':
        return ['addu NZ,%s,%s' % (d, s), 'sltu CF,NZ,' + s, 'xor t0,NZ,' + d, 'xor t1,NZ,' + s, 'and t0,t0,t1',
                'xor LT,t0,NZ'] + ['move XF,CF'] * x
    return ['addu LT,%s,%s' % (d, s), 'sll NZ,LT,%d' % TOP[sz], 'sll t0,%s,%d' % (s, TOP[sz]),
            'sltu CF,NZ,t0'] + ['move XF,CF'] * x
def sub(sz, d, s, x=True):
    if sz == 'l':
        return ['subu NZ,%s,%s' % (d, s), 'sltu CF,%s,%s' % (d, s), 'slt t0,%s,%s' % (d, s),
                'sll LT,t0,31'] + ['move XF,CF'] * x
    return ['subu LT,%s,%s' % (d, s), 'sltu CF,%s,%s' % (d, s), 'sll NZ,LT,%d' % TOP[sz]] + ['move XF,CF'] * x
def logic(op):
    return lambda sz, d, s, x=True: ['%s NZ,%s,%s' % (op, d, s)] + LOGIC
ALU = {'add': add, 'sub': sub, 'and': logic('and'), 'or': logic('or'), 'eor': logic('xor')}
def result(sz):
    return 'NZ' if sz == 'l' else 'LT'
QUICK = ['srl D,OP,11', 'addiu D,D,-1', 'andi D,D,7', 'addiu D,D,1']
for sz in 'wbl':
    write = clk(ACCESS[sz])
    # a long word: 4 clocks more, or 2 if the operand came from memory
    more = [clk(2), '%sl_d:', clk(2)] if sz == 'l' else []
    for op in ('add', 'sub', 'and', 'or'):          # <ea>,Dn
        name = '%s%s_d' % (op, sz)
        piece(name + ('4' if more else ''), [x.replace('%s', op) for x in more], RXA, '%s D,0(RX)' % LD[sz],
              ALU[op](sz, 'D', 'S'),
              '%s %s,0(RX)' % (ST[sz], result(sz)), 'b next')
    piece('cmp%s_d' % sz, RXA, '%s D,0(RX)' % LD[sz], more[2:], sub(sz, 'D', 'S', False), 'b next')
    for op in ('add', 'sub', 'and', 'or', 'eor'):   # Dn,<ea>, and with D already there: #,<ea>
        piece('%s%s_n' % (op, sz), RXA, '%s D,0(RX)' % LD[sz], '%s%s_m:' % (op, sz), write, ALU[op](sz, 'S', 'D'),
              back(sz))
    piece('cmp%s_m2' % sz, clk(2), 'cmp%s_m:' % sz, sub(sz, 'S', 'D', False), 'b next')
    piece('quick%s_a' % sz, QUICK[:3], 'b add%s_m' % sz, '+' + QUICK[3])
    piece('quick%s_s' % sz, QUICK[:3], 'b sub%s_m' % sz, '+' + QUICK[3])
    piece('clr%s_m' % sz, write, 'move NZ,zero', 'move LT,zero', 'move CF,zero', 'move S,zero', back(sz, 'S'))
    piece('neg%s_m' % sz, write, sub(sz, 'zero', 'S'), back(sz))
    piece('not%s_m' % sz, write, 'nor NZ,S,zero', LOGIC, back(sz))
for op in ('add', 'sub', 'and', 'or', 'eor'):       # a long word in a register
    piece(op + 'l_r', clk(4), ALU[op]('l', 'S', 'D'), 'b next', '+sw NZ,0(HA)')
piece('eorl_rn', RXA, 'b eorl_r', '+lw D,0(RX)')
piece('quickl_ra', QUICK[:3], 'b addl_r', '+' + QUICK[3])
piece('quickl_rs', QUICK[:3], 'b subl_r', '+' + QUICK[3])
for op, f in (('add', 'addu'), ('sub', 'subu')):
    piece(op + 'a4', clk(2), op + 'a2:', RXA, 'lw D,32(RX)', clk(2), '%s D,D,S' % f, 'b next', '+sw D,32(RX)')
piece('cmpa', RXA, 'lw D,32(RX)', clk(2), sub('l', 'D', 'S', False), 'b next')
for k in 'as':                                      # ADDQ and SUBQ with An: all 32 bits, no flags
    piece('quick_a' + k, QUICK, HAA, 'lw S,32(HA)', clk(8), '%s S,S,D' % ('addu' if k == 'a' else 'subu'), 'b next',
          '+sw S,32(HA)')

# ---------------------------------------------------------------- bits

# Z = t0 is 0, the other flags stay; then to "to" with "last" in the slot
def z_only(to, last):
    l = label()
    return ['bnez t0,' + l, '+ori NZ,NZ,1', 'srl at,NZ,31', 'sll at,at,1', 'or CF,CF,at', 'move NZ,zero',
            l + ':'] + last + ['b next']
DN = RXA + ['lw D,0(RX)']
piece('btst_n', DN, 'btst_m:', 'andi D,D,7', 'btst:', 'srlv t0,S,D', 'andi t0,t0,1',
      'bnez t0,next', '+ori NZ,NZ,1', 'srl at,NZ,31', 'sll at,at,1', 'or CF,CF,at', 'b next', '+move NZ,zero')
piece('btst_rn', DN, 'btst_r:', 'b btst', '+' + clk(2))
for k, op in (('bchg', ['xor S,S,t1']), ('bclr', ['or S,S,t1', 'xor S,S,t1']), ('bset', ['or S,S,t1'])):
    bit = ['li t1,1', 'sllv t1,t1,D', 'and t0,S,t1'] + op
    piece(k + '_n', DN, k + '_m:', 'andi D,D,7', bit, clk(4), z_only('next', back('b', 'S')[:-1]))
    piece(k + '_rn', DN, k + '_r:', bit, clk(4 if k == 'bclr' else 2), 'andi t2,D,16', 'srl t2,t2,3', 'sll at,t2,3',
          'subu t2,at,t2', 'subu CY,CY,t2',
          'sw S,0(HA)', z_only('next', []))

# ---------------------------------------------------------------- jumps

COND = 'T F HI LS CC CS NE EQ VC VS PL MI GE LT GT LE'.split()
def unless(c, to):                      # goes to "to" if the condition does not hold; the first jump has a slot to fill
    n = ['sll at,CF,30', 'or at,at,NZ']
    return {'HI': ['andi at,CF,1', 'bnez at,' + to, 'beqz NZ,' + to], 'CC': ['andi at,CF,1', 'bnez at,' + to],
            'CS': ['andi at,CF,1', 'beqz at,' + to], 'NE': ['beqz NZ,' + to], 'EQ': ['bnez NZ,' + to],
            'VC': n + ['xor at,at,LT', 'bltz at,' + to], 'VS': n + ['xor at,at,LT', 'bgez at,' + to],
            'PL': n + ['bltz at,' + to],
            'MI': n + ['bgez at,' + to], 'GE': ['bltz LT,' + to], 'LT': ['bgez LT,' + to],
            'GT': ['bltz LT,' + to, 'beqz NZ,' + to]}[c]
def branch(c, to, yes):                 # yes: what is done if it holds, its first one in any case; no: goes to "to"
    if c == 'T':
        return yes
    if c in ('LS', 'LE'):
        l = label()
        a = ['andi at,CF,1', 'bnez at,' + l] if c == 'LS' else ['bltz LT,' + l]
        return a + ['+' + yes[0], 'bnez NZ,' + to, '+nop', l + ':'] + yes[1:]
    u = unless(c, to)
    k = next(i for i, x in enumerate(u) if x.split()[0] in JUMPS)
    return u[:k + 1] + ['+' + yes[0]] + u[k + 1:] + (['+nop'] if len(u) > k + 1 else []) + yes[1:]
# t0: the distance from PC; a word can be odd
piece('takenw', 'andi at,t0,1', 'bnez at,step', '+nop',
      'taken:', 'addu PC,PC,t0', 'subu at,PC,BASE', 'sltu at,at,SIZE', 'bnez at,next', '+' + clk(10), 'subu PC,PC,t0',
      'b step', '+' + clk(-10))
piece('nt_w', 'addiu PC,PC,2', 'b next', '+' + clk(12))
piece('nt_b', 'b next', '+' + clk(8))
for c in COND[2:] + ['T']:
    piece('b' + c, branch(c, 'nt_b', ['sll t0,OP,22', 'b taken', '+sra t0,t0,24']))
    piece('w' + c, branch(c, 'nt_w', ['lh t0,0(PC)', 'b takenw', '+nop']))
l = label()
piece('dbf', HAA, 'lhu t1,0(HA)', 'lh t0,0(PC)', 'addiu t2,t1,-1', 'andi at,t0,1', 'bnez at,step', 'beqz t1,' + l,
      '+li at,-2', 'beq t0,at,dbf_self', 'addu EA,PC,t0', 'subu at,EA,BASE', 'sltu at,at,SIZE', 'beqz at,step', '+nop',
      'sh t2,0(HA)', clk(10), 'b next', '+move PC,EA',
      l + ':', 'sh t2,0(HA)', 'addiu PC,PC,2', 'b next', '+' + clk(14))
# it goes to itself: as many rounds as the counter has and as begin before something is due
piece('dbf_self', 'addiu at,CY,69', 'li t2,70', 'divu zero,at,t2', 'mflo at', 'sltu t0,t1,at', 'movn at,t1,t0',
      'subu t1,t1,at', 'sh t1,0(HA)',
      'mul t2,at,t2', 'subu CY,CY,t2', 'b next', '+addiu PC,PC,-2')
piece('dbT', 'addiu PC,PC,2', 'b next', '+' + clk(12))
for c in COND[2:]:
    piece('db' + c, branch(c, 'dbf', ['nop', 'b dbT']))
for c in COND:                          # Scc, a register and memory
    l = label()
    if c == 'F':
        piece('s%s_r' % c, HAA, clk(4), 'b next', '+sb zero,0(HA)')
        piece('s%s_m' % c, clk(4), 'move S,zero', back('b', 'S'))
        continue
    piece('s%s_r' % c, 'li S,-1', HAA, clk(4), branch(c, l, ['nop', clk(2), 'b next', '+sb S,0(HA)']), l + ':',
          'b next', '+sb zero,0(HA)')
    l = label()
    piece('s%s_m' % c, clk(4), 'li S,-1', branch(c, l, ['nop']), 's%s_2:' % c, back('b', 'S'), l + ':', 'b s%s_2' % c,
          '+move S,zero')

# EA: where to.  Everything is looked at before something changes; "undo" is for what the address took
piece('jmp4', clk(2), 'jmp2:', clk(2), 'jmp0:', 'lw t0,@PCB(TAB)', 'andi at,EA,1', 'bnez at,undo', 'addu t0,EA,t0',
      'subu at,t0,BASE', 'sltu at,at,SIZE',
      'beqz at,jmp_far', '+nop', 'b next', '+move PC,t0')
piece('jmp_far', 'lw M2,@F_WHERE(TAB)', 'b ccall', '+' + then('jmp_there'))
piece('jmp_there', 'beqz S,undo', '+nop', 'lw t0,@PCB(TAB)', 'b next', '+addu PC,EA,t0')
def sp_down(x):                         # t1: A7 - 4, t2: its place
    return ['lw t1,60(REG)', 'addiu t1,t1,-4', 'and at,t1,M1', 'bne at,M2,' + x, '+andi t2,t1,0xffff', 'beq t2,M3,' + x,
            '+addu t2,t2,RAM']
push = ['sw t1,60(REG)', 'srl t1,D,16', 'sh t1,0(t2)', 'sh D,2(t2)']
# D: what goes on the stack, t0: the new PC, all clocks are off
piece('jsr12', clk(2), 'jsr10:', clk(2), 'jsr8:', clk(8), 'lw t0,@PCB(TAB)', 'andi at,EA,1', 'bnez at,undo',
      'subu D,PC,t0', 'addu t0,EA,t0',
      'call:', sp_down('call_x'), 'subu at,t0,BASE', 'sltu at,at,SIZE', 'beqz at,call_far', '+nop', 'call_2:', push,
      'b next', '+move PC,t0')
# the program is in the work memory
piece('call_x', 'and at,t1,M1', 'bne at,MB,undo', '+andi t2,t1,0xffff', 'beq t2,M3,undo', '+addu t2,t2,RAM',
      'subu at,t2,t0', 'addiu at,at,4', 'sltiu at,at,8', 'bnez at,undo', 'lw at,@WROTE(TAB)', 'addiu at,at,1',
      'sw at,@WROTE(TAB)',
      'subu at,t0,BASE', 'sltu at,at,SIZE', 'bnez at,call_2', '+nop',
      'call_far:', 'lw EA,@PCB(TAB)', 'subu EA,t0,EA', 'lw M2,@F_WHERE(TAB)', 'b ccall', '+' + then('call_there'))
piece('call_there', 'beqz S,undo', '+nop', 'lw t0,@PCB(TAB)', 'lw t1,60(REG)', 'addu t0,EA,t0', 'addiu t1,t1,-4',
      'andi t2,t1,0xffff', 'b call_2', '+addu t2,t2,RAM')
piece('bsr_w', 'lh t0,0(PC)', 'lw t1,@PCB(TAB)', 'addu t0,PC,t0', 'andi at,t0,1', 'bnez at,step', 'subu D,PC,t1',
      'addiu D,D,2', 'b call', '+' + clk(18))
piece('bsr_b', 'sll t0,OP,22', 'sra t0,t0,24', 'lw t1,@PCB(TAB)', 'addu t0,PC,t0', 'subu D,PC,t1', 'b call',
      '+' + clk(18))
piece('rts', 'lw EA,60(REG)', 'and at,EA,M1', 'bne at,M2,rts_x', '+andi t0,EA,0xffff', 'rts_y:', 'beq t0,M3,step',
      '+addu t0,t0,RAM', 'lhu t1,0(t0)',
      'lhu t2,2(t0)', 'sll t1,t1,16', 'or t1,t1,t2', 'lw t2,@PCB(TAB)', 'andi at,t1,1', 'bnez at,step', 'addu t2,t1,t2',
      'subu at,t2,BASE',
      'sltu at,at,SIZE', 'beqz at,rts_far', '+addiu EA,EA,4', 'sw EA,60(REG)', clk(16), 'b next', '+move PC,t2')
piece('rts_x', 'and at,EA,M1', 'beq at,MB,rts_y', '+andi t0,EA,0xffff', 'b step', '+nop')
piece('rts_far', 'move EA,t1', 'lw M2,@F_WHERE(TAB)', 'b ccall', '+' + then('rts_there'))
piece('rts_there', 'bnez S,rts', '+nop', 'b step', '+nop')
piece('lea2', clk(2), 'lea:', RXA, 'b next', '+sw EA,32(RX)')
piece('lea_di', 'lh t0,0(PC)', RYA, 'lw EA,32(RY)', 'addiu PC,PC,2', clk(8), RXA, 'addu EA,EA,t0', 'b next',
      '+sw EA,32(RX)')
piece('pea2', clk(2), 'pea:', 'move D,EA', clk(8), sp_down('undo'), push, 'b next')
piece('link', HAA, 'lw D,32(HA)', 'lh S,0(PC)', sp_down('step'), 'sw t1,32(HA)', 'addu S,S,t1', 'srl t1,D,16',
      'sh t1,0(t2)', 'sh D,2(t2)', 'sw S,60(REG)', 'addiu PC,PC,2',
      'b next', '+' + clk(16))
piece('unlk', HAA, 'lw EA,32(HA)', 'and at,EA,M1', 'bne at,MB,step', '+andi t0,EA,0xffff', 'beq t0,M3,step',
      '+addu t0,t0,RAM', get('l', 't0', t='t1'), 'addiu EA,EA,4',
      'sw EA,60(REG)', 'sw S,32(HA)', 'b next', '+' + clk(12))

# ---------------------------------------------------------------- the status register

# -> t0, with the upper half as it is
PACK = ['srl t0,NZ,31', 'srl t1,CF,1', 'or t0,t0,t1', 'srl t1,LT,31', 'xor t1,t1,t0', 'sll t0,t0,3', 'sll t1,t1,1',
        'or t0,t0,t1', 'sltiu t1,NZ,1',
        'sll t1,t1,2', 'or t0,t0,t1', 'andi t1,CF,1', 'or t0,t0,t1', 'sll t1,XF,4', 'or t0,t0,t1',
        'lbu t1,%d(REG)' % (SR + 1), 'sll t1,t1,8', 'or t0,t0,t1']
def unpack():                           # t0 -> the flags
    l = label()
    return ['andi CF,t0,1', 'srl XF,t0,4', 'andi XF,XF,1', 'sll NZ,t0,28', 'ori NZ,NZ,1', 'sll t1,t0,30',
            'xor LT,NZ,t1', 'andi t1,t0,4', 'beqz t1,' + l,
            'srl t1,NZ,31', 'sll t1,t1,1', 'or CF,CF,t1', 'move NZ,zero', l + ':']
# t0: what it was, t2: what it shall be.  Only if it stays the supervisor and nothing is traced.  Does an interrupt wait
# for this?
piece('sr_new', 'andi t2,t2,0xa71f', 'andi t1,t2,0xa000', 'xori t1,t1,0x2000', 'andi at,t0,0x2000', 'xori at,at,0x2000',
      'or t1,t1,at', 'bnez t1,undo',
      '+move t0,t2', 'sh t0,%d(REG)' % SR, clk(8),
      'sr_set:', unpack(), 'lw t2,@PEND(TAB)', 'andi t1,t0,0x700', 'sltu at,t1,t2', 'beqz at,next', '+nop', 'b leave',
      '+nop')
piece('mv_sr', PACK, 'b sr_new', '+move t2,S')
piece('mv_ccr', 'move t2,S', 'ccr_new:', clk(8), [x.replace('t0', 't2') for x in unpack()], 'b next')
for op, f in (('ori', 'or'), ('andi', 'and'), ('eori', 'xor')):
    piece(op + '_sr', PACK, imm('w', 8), 'b sr_new', '+%s t2,t0,D' % f)
    piece(op + '_ccr', PACK, imm('w', 8), 'b ccr_new', '+%s t2,t0,D' % f)
piece('from_sr2', clk(2), 'from_sr:', PACK, 'move S,t0', clk(4), back('w', 'S'))
piece('rte', 'lbu t2,%d(REG)' % (SR + 1), 'lw EA,60(REG)', 'andi t2,t2,0x20', 'beqz t2,step', 'and at,EA,M1',
      'bne at,MB,step', 'andi t0,EA,0xffff',
      'addiu at,t0,8', 'srl at,at,16', 'bnez at,step', 'addu t0,t0,RAM', 'lhu t1,2(t0)', 'lhu t2,4(t0)', 'lhu t0,0(t0)',
      'sll t1,t1,16', 'or t1,t1,t2',
      'andi t2,t0,0xa000', 'xori t2,t2,0x2000', 'andi at,t1,1', 'or at,at,t2', 'bnez at,step', 'lw t2,@PCB(TAB)',
      'andi t0,t0,0x71f', 'ori t0,t0,0x2000',
      'addu t2,t1,t2', 'subu at,t2,BASE', 'sltu at,at,SIZE', 'beqz at,rte_far', '+addiu EA,EA,6', 'move PC,t2',
      'sw EA,60(REG)', clk(20), 'b sr_set',
      '+sh t0,%d(REG)' % SR)
piece('rte_far', 'move EA,t1', 'lw M2,@F_WHERE(TAB)', 'b ccall', '+' + then('rte_there'))
piece('rte_there', 'bnez S,rte', '+nop', 'b step', '+nop')

# ---------------------------------------------------------------- a register by itself

piece('moveq', 'sll S,OP,22', 'sra S,S,24', RXA, clk(4), 'b mvdone', '+sw S,0(RX)')
piece('extw', HAA, 'lb S,0(HA)', clk(4), 'b mvdone', '+sh S,0(HA)')
piece('extl', HAA, 'lh S,0(HA)', clk(4), 'b mvdone', '+sw S,0(HA)')
piece('swap', HAA, 'lw S,0(HA)', clk(4), 'srl t0,S,16', 'sll S,S,16', 'or S,S,t0', 'b mvdone', '+sw S,0(HA)')
piece('clrl_r', HAA, 'move S,zero', clk(6), 'b mvdone', '+sw zero,0(HA)')
piece('negl_r', clk(2), sub('l', 'zero', 'S'), 'b next', '+sw NZ,0(HA)')
piece('notl_r', clk(2), 'nor NZ,S,zero', LOGIC, 'b next', '+sw NZ,0(HA)')
for a, b in ((0, 0), (32, 32), (0, 32)):
    piece('exg%d%d' % (a, b), RXA, RYA, 'lw t0,%d(RX)' % a, 'lw t1,%d(RY)' % b, clk(6), 'sw t0,%d(RY)' % b, 'b next',
          '+sw t1,%d(RX)' % a)
STICKY = ['sltu t2,zero,t2', 'movz NZ,t2,NZ']       # Z stays 0 if it was: t2 is NZ from before
piece('addxl_r', RXA, RYA, 'lw D,0(RX)', 'lw S,0(RY)', clk(8), 'move t2,NZ', 'addu t0,D,S', 'sltu CF,t0,S',
      'addu NZ,t0,XF', 'sltu at,NZ,XF', 'or CF,CF,at',
      'sw NZ,0(RX)', 'xor t0,NZ,D', 'xor t1,NZ,S', 'and t0,t0,t1', 'xor LT,t0,NZ', 'move XF,CF', STICKY, 'b next')
piece('subxl_r', RXA, RYA, 'lw D,0(RX)', 'lw S,0(RY)', clk(8), 'move t2,NZ', 'subu t0,D,S', 'sltu CF,D,S',
      'sltu at,t0,XF', 'subu NZ,t0,XF', 'or CF,CF,at',
      'sw NZ,0(RX)', 'xor t0,NZ,D', 'xor t1,S,D', 'and t0,t0,t1', 'xor LT,t0,NZ', 'move XF,CF', STICKY, 'b next')
for sz in 'wb':
    m = '0xffff' if sz == 'w' else '0xff'
    for op, f in (('addx', 'addu'), ('subx', 'subu')):
        piece('%s%s_r' % (op, sz), RXA, RYA, '%s D,0(RX)' % LD[sz], '%s S,0(RY)' % LD[sz], clk(4), 'move t2,NZ',
              '%s LT,D,S' % f, '%s LT,LT,XF' % f,
              'andi D,D,' + m, 'andi S,S,' + m, '%s D,D,S' % f, '%s D,D,XF' % f, 'srl CF,D,%d' % (32 - TOP[sz]),
              'andi CF,CF,1',
              'sll NZ,LT,%d' % TOP[sz], '%s LT,0(RX)' % ST[sz], 'move XF,CF', STICKY, 'b next')

# ---------------------------------------------------------------- shifts: D is the count, 1 to 31

def shift(k, sz):
    top, bits = TOP.get(sz, 0), 8 * BYTES[sz]
    get_ = HAA + ['%s S,0(HA)' % (LD[sz] if k in ('asl', 'asr') or sz == 'l' else LD[sz] + 'u')]
    time = ['sll t0,D,4', 'sll t1,D,1', 'subu t0,t0,t1', 'subu CY,CY,t0', clk(8 if sz == 'l' else 6)]
    if k in ('lsr', 'asr'):
        s = 'srlv' if k == 'lsr' else 'srav'
        o = ['addiu t0,D,-1', '%s t0,S,t0' % s, 'andi CF,t0,1', 'move XF,CF',
             ('srl' if k == 'lsr' else 'sra') + ' LT,t0,1', '%s LT,0(HA)' % ST[sz]]
        # a zero comes in at the top, or the sign: LT is the number itself
        return get_ + time + o + ['b next', '+move NZ,LT']
    if k == 'lsl' and sz != 'l':
        return get_ + time + ['sllv t0,S,D', 'srl CF,t0,%d' % bits, 'andi CF,CF,1', 'move XF,CF',
                              '%s t0,0(HA)' % ST[sz], 'sll NZ,t0,%d' % top, 'b next', '+move LT,NZ']
    if k == 'lsl':
        return get_ + time + ['subu t1,zero,D', 'srlv CF,S,t1', 'andi CF,CF,1', 'move XF,CF', 'sllv NZ,S,D',
                              'sw NZ,0(HA)', 'b next', '+move LT,NZ']
    if k == 'asl' and sz != 'l':
        return get_ + time + ['sllv t0,S,D', 'srl CF,t0,%d' % bits, 'andi CF,CF,1', 'move XF,CF',
                              '%s t0,0(HA)' % ST[sz], 'sll NZ,t0,%d' % top, 'sra t1,NZ,%d' % top,
                              'xor t1,t1,t0', 'sltu t1,zero,t1', 'sll t1,t1,31', 'b next', '+xor LT,NZ,t1']
    if k == 'asl':
        return get_ + time + ['subu t1,zero,D', 'srlv CF,S,t1', 'andi CF,CF,1', 'move XF,CF', 'sllv NZ,S,D',
                              'sw NZ,0(HA)', 'srav t1,NZ,D', 'xor t1,t1,S',
                              'sltu t1,zero,t1', 'sll t1,t1,31', 'b next', '+xor LT,NZ,t1']
    # rotations, X stays.  Bytes and words: twice the number, one behind the other
    if sz == 'l':
        o = ['subu t1,zero,D', 'sllv t0,S,D' if k == 'rol' else 'srlv t0,S,D',
             'srlv t1,S,t1' if k == 'rol' else 'sllv t1,S,t1', 'or NZ,t0,t1', 'sw NZ,0(HA)']
        return get_ + time + o + ['andi CF,NZ,1' if k == 'rol' else 'srl CF,NZ,31', 'b next', '+move LT,NZ']
    o = ['sll t0,S,%d' % bits, 'or S,S,t0'] + (['sll t0,S,16', 'or S,S,t0'] if sz == 'b' else []) + \
        (['subu t1,zero,D',
          'andi t1,t1,%d' % (bits - 1)] if k == 'rol' else ['andi t1,D,%d' % (bits - 1)]) + ['srlv t0,S,t1',
                                                                                             '%s t0,0(HA)' % ST[sz],
                                                                                             'sll NZ,t0,%d' % top]
    return get_ + time + o + ['andi CF,t0,1' if k == 'rol' else 'srl CF,NZ,31', 'b next', '+move LT,NZ']
for k in ('lsr', 'lsl', 'asr', 'asl', 'rol', 'ror'):
    for sz in 'wlb':
        piece('i%s%s' % (k, sz), QUICK, 's%s%s:' % (k, sz), shift(k, sz))
        # by a register: 0 changes only the flags, and many go to C. ASL looks at what falls out: it must fit into 32
        # bits
        most = {'b': 24, 'w': 16, 'l': 32}[sz] if k == 'asl' else 32
        piece('r%s%s' % (k, sz), RXA, 'lw D,0(RX)', 'andi D,D,63', 'beqz D,rs0' + sz, 'sltiu at,D,%d' % most,
              'bnez at,s%s%s' % (k, sz), '+nop', 'b step', '+nop')
for sz in 'wbl':
    piece('rs0' + sz, HAA, '%s S,0(HA)' % LD[sz], 'b mvdone', '+' + clk(8 if sz == 'l' else 6))
for k in 'lr':                          # ROXL and ROXR by 1: the usual ones
    for sz in 'wbl':
        bits = 8 * BYTES[sz]
        g = HAA + ['%s S,0(HA)' % (LD[sz] if sz == 'l' else LD[sz] + 'u'), clk(10 if sz == 'l' else 8)]
        if k == 'l':
            o = ['srl CF,S,%d' % (bits - 1), 'sll S,S,1', 'or S,S,XF']
        else:
            o = ['andi CF,S,1', 'srl S,S,1', 'sll t0,XF,%d' % (bits - 1), 'or S,S,t0']
        piece('rox%s1%s' % (k, sz), g, o, '%s S,0(HA)' % ST[sz],
              'sll NZ,S,%d' % (32 - bits) if sz != 'l' else 'move NZ,S', 'move LT,NZ', 'move XF,CF', 'b next')

# a word in memory by 1
def once(name, *o):
    piece('m' + name, clk(4), o, back('w', 'S'))
once('asr', 'andi CF,S,1', 'move XF,CF', 'sra S,S,1', 'move NZ,S', 'move LT,S')
once('lsr', 'andi CF,S,1', 'move XF,CF', 'andi S,S,0xffff', 'srl S,S,1', 'move NZ,S', 'move LT,S')
once('asl', 'srl CF,S,31', 'move XF,CF', 'sll NZ,S,17', 'sll S,S,1', 'move LT,S')
once('lsl', 'srl CF,S,31', 'move XF,CF', 'sll NZ,S,17', 'sll S,S,1', 'move LT,NZ')
once('ror', 'andi CF,S,1', 'sll NZ,CF,31', 'andi S,S,0xffff', 'srl S,S,1', 'or NZ,NZ,S', 'srl t0,NZ,16', 'or S,S,t0',
     'move LT,NZ')
once('rol', 'srl CF,S,31', 'sll S,S,1', 'or S,S,CF', 'sll NZ,S,16', 'move LT,NZ')
once('roxr', 'andi CF,S,1', 'andi S,S,0xffff', 'srl S,S,1', 'sll t0,XF,15', 'or S,S,t0', 'sll NZ,S,16', 'move LT,NZ',
     'move XF,CF')
once('roxl', 'srl CF,S,31', 'sll S,S,1', 'or S,S,XF', 'sll NZ,S,16', 'move LT,NZ', 'move XF,CF')

# ---------------------------------------------------------------- multiplication and division

# 34 clocks and 2 for each of the 16 bits of t0 that is set; then the lower half of the product
piece('mulu', RXA, 'lhu D,0(RX)', 'andi t0,S,0xffff', 'b mul', '+mult D,t0')
piece('muls', RXA, 'lh D,0(RX)', 'sll t0,S,1', 'mult D,S', 'xor t0,t0,S', 'andi t0,t0,0xffff',
      'mul:', then('mul_2'), 'b bits', '+' + clk(34))
piece('mul_2', 'mflo S', 'b mvdone', '+sw S,0(RX)')
piece('bits', 'srl t1,t0,1', 'andi t1,t1,0x5555', 'subu t0,t0,t1', 'andi t1,t0,0x3333', 'srl t0,t0,2',
      'andi t0,t0,0x3333', 'addu t0,t0,t1', 'srl t1,t0,4',
      'addu t0,t0,t1', 'andi t0,t0,0x0f0f', 'srl t1,t0,8', 'addu t0,t0,t1', 'andi t0,t0,31', 'sll t1,t0,4',
      'sll t0,t0,1', 'subu t1,t1,t0', 'jr RA', '+subu CY,CY,t1')
l, l1, l2, l3 = label(), label(), label(), label()
piece('divu', 'andi S,S,0xffff', 'beqz S,div_0', '+nop', RXA, 'lw D,0(RX)', 'move CF,zero', 'srl t0,D,16',
      'sltu at,t0,S', 'beqz at,' + l, '+nop',
      'divu zero,D,S', 'sll S,S,16', 'li t1,15', clk(72),
      l1 + ':', 'srl t2,D,31', 'bnez t2,' + l2, '+sll D,D,1', clk(2), 'sltu at,D,S', 'beqz at,' + l2, '+nop', 'b ' + l3,
      '+' + clk(2),
      l2 + ':', 'subu D,D,S', l3 + ':', 'addiu t1,t1,-1', 'bnez t1,' + l1, '+nop',
      'mflo t0', 'mfhi t1', 'sll S,t0,16', 'sll t1,t1,16', 'andi t0,t0,0xffff', 'or t0,t0,t1', 'b mvdone',
      '+sw t0,0(RX)',
      l + ':', 'li NZ,-1', 'move LT,zero', 'b next', '+' + clk(6))
l, l1, l2 = label(), label(), label()
piece('divs', 'beqz S,div_0', '+nop', RXA, 'lw D,0(RX)', 'move CF,zero', 'sra RY,D,31', 'sra HA,S,31', 'xor D,D,RY',
      'subu D,D,RY', 'xor S,S,HA', 'subu S,S,HA',
      'srl t0,D,16', 'sltu at,t0,S', 'beqz at,' + l, '+nop', 'divu zero,D,S', clk(116), 'andi t1,HA,14',
      'subu CY,CY,t1', 'beqz RY,' + l1, '+nop',
      # a negative divisor: 2 more, or with a negative dividend 2 less, so it gives back 4
      clk(6), 'andi t1,HA,28', 'addu CY,CY,t1',
      l1 + ':', 'mflo EA', 'nor t0,EA,zero', 'andi t0,t0,0xfffe', then('divs_2'), 'b bits', '+mfhi t2',
      'divs_2:', 'xor t0,RY,HA', 'ori t1,zero,0x7fff', 'subu t1,t1,t0', 'sltu at,t1,EA', 'bnez at,' + l2, '+nop',
      'xor S,EA,t0', 'subu S,S,t0', 'xor t2,t2,RY', 'subu t2,t2,RY', 'andi t0,S,0xffff', 'sll S,S,16', 'sll t2,t2,16',
      'or t0,t0,t2', 'b mvdone', '+sw t0,0(RX)',
      l + ':', clk(12), 'andi t1,RY,14', 'subu CY,CY,t1', l2 + ':', 'li NZ,-1', 'b next', '+move LT,zero')
piece('div_0', 'sw OP,@OP(TAB)', 'li t0,3', 'b leave', '+sw t0,@TODO(TAB)')

# ---------------------------------------------------------------- MOVEM: D is the mask, EA the first address; and CMPM

for sz in 'lw':
    n, l0, l1 = BYTES[sz], label(), label()
    one = ['lw S,0(RX)'] + (['srl t1,S,16', 'addiu HA,HA,-4', 'sh t1,0(HA)',
                             'sh S,2(HA)'] if sz == 'l' else ['addiu HA,HA,-2', 'sh S,0(HA)'])
    piece('movem%s_pd' % sz, 'lhu D,0(PC)', RYA, 'lw EA,32(RY)', 'addiu t1,EA,-2', 'and at,t1,M1', 'bne at,M2,step',
          '+andi t0,t1,0xffff', 'sltiu at,t0,64', 'bnez at,step',
          '+addu HA,t0,RAM', 'addiu HA,HA,2', 'addu EA,EA,RAM', 'subu EA,EA,HA', 'addiu RX,REG,60', clk(8),
          'beqz D,' + l1, '+addiu PC,PC,2',
          l0 + ':', 'andi at,D,1', 'beqz at,1f', '+srl D,D,1', one, clk(2 * n), '1:', 'bnez D,' + l0, '+addiu RX,RX,-4',
          l1 + ':', 'addu EA,EA,HA', 'subu EA,EA,RAM', 'b next', '+sw EA,32(RY)')
    l0 = label()
    one = ['lw S,0(RX)'] + (['srl t1,S,16', 'sh t1,0(HA)', 'sh S,2(HA)',
                             'addiu HA,HA,4'] if sz == 'l' else ['sh S,0(HA)', 'addiu HA,HA,2'])
    piece('movem%s_st' % sz, 'and at,EA,M1', 'bne at,M2,undo', '+andi t0,EA,0xffff', 'addiu at,t0,64', 'srl at,at,16',
          then('movem%s_st2' % sz), 'bnez at,movem_top',
          '+addu HA,t0,RAM', 'movem%s_st2:' % sz, 'addiu RX,REG,0',
          clk(4), 'beqz D,next', '+nop', l0 + ':', 'andi at,D,1', 'beqz at,1f', '+srl D,D,1', one, clk(2 * n), '1:',
          'bnez D,' + l0, '+addiu RX,RX,4', 'b next', '+nop')
    l0, l1, l2, l3 = label(), label(), label(), label()
    one = ['lhu S,0(HA)', 'lhu t1,2(HA)', 'addiu HA,HA,4', 'sll S,S,16', 'or S,S,t1',
           'sw S,0(RX)'] if sz == 'l' else ['lh S,0(HA)', 'addiu HA,HA,2', 'sw S,0(RX)']
    piece('movem%s_ld' % sz, 'and at,EA,M1', 'bne at,MB,' + l3, '+andi t0,EA,0xffff', 'addiu at,t0,64', 'srl at,at,16',
          then('movem%s_ld2' % sz),
          'bnez at,movem_top', '+addu HA,t0,RAM', 'movem%s_ld2:' % sz, l2 + ':', 'andi t2,OP,0xe0', 'xori t2,t2,0x60',
          'addiu RX,REG,0', 'subu EA,EA,HA', clk(8), 'beqz D,' + l1, '+nop',
          l0 + ':', 'andi at,D,1', 'beqz at,1f', '+srl D,D,1', one, clk(2 * n), '1:', 'bnez D,' + l0, '+addiu RX,RX,4',
          l1 + ':', 'bnez t2,next', '+addu EA,EA,HA', 'andi RY,OP,0x1c', 'addu RY,RY,REG', 'b next', '+sw EA,32(RY)',
          l3 + ':', 'andi at,EA,1', 'bnez at,undo', 'sll t1,EA,8', 'addiu at,t1,66*128', 'addiu at,at,66*128',
          'lw t0,@PLAIN(TAB)', 'sltu at,at,t0', 'beqz at,undo', '+srl t1,t1,8',
          'lw t0,@ROM(TAB)', 'b ' + l2, '+addu HA,t1,t0')
# near the upper end of the work memory: does the last word still lie there?  t0: the lower half of the address
piece('movem_top', 'srl t1,D,1', 'andi t1,t1,0x5555', 'subu t1,D,t1', 'andi t2,t1,0x3333', 'srl t1,t1,2',
      'andi t1,t1,0x3333', 'addu t1,t1,t2', 'srl t2,t1,4', 'addu t1,t1,t2',
      'andi t1,t1,0x0f0f', 'srl t2,t1,8', 'addu t1,t1,t2', 'andi t1,t1,31', 'srl t2,OP,8', 'andi t2,t2,1',
      'addiu t2,t2,1', 'sllv t1,t1,t2', 'addu t1,t1,t0', 'addiu t1,t1,-1',
      'srl at,t1,16', 'bnez at,undo', '+nop', 'jr RA', '+nop')
for sz in 'wbl':                        # CMPM: two times (An)+; both must be even before the first one goes on
    n, c = BYTES[sz], ACCESS[sz]
    piece('cmpm' + sz, 'bne M2,MB,step', '+nop', RYA, RXA, 'lw EA,32(RY)',
          [] if sz == 'b' else ['lw t1,32(RX)', 'or at,EA,t1', 'andi at,at,1', 'bnez at,step'],
          'addiu t0,EA,%d' % n, 'sw t0,32(RY)', clk(c + 4), then('cmpm%s_2' % sz), fast(sz, 'r%s_x' % sz, 'HA'),
          get(sz, 'HA'),
          'cmpm%s_2:' % sz, 'move D,S', RXA, 'lw EA,32(RX)', 'addiu t0,EA,%d' % n, 'sw t0,32(RX)', clk(c),
          then('cmp%s_m' % sz),
          fast(sz, 'r%s_x' % sz, 'HA'), get(sz, 'HA'), 'b cmp%s_m' % sz)

# ---------------------------------------------------------------- what comes between, and the way out

# the start of a line.  If the end is behind this line already, C has to see the line itself.  Where was the program a
# line ago?
piece('event', 'lw t0,@LINES(TAB)', 'lw t2,@DUE(TAB)', 'blez t0,leave', '+addiu t0,t0,-1', 'lw t1,@NET(TAB)',
      'beqz t0,event_last', '+addiu t2,t2,3420',
      'event_2:', 'sw t0,@LINES(TAB)', 'sw t2,@DUE(TAB)', 'subu t2,PC,BASE', 'sltu t2,t2,SIZE', 'beqz t2,leave',
      '+addu CY,CY,t1',
      'lw t1,@SEEN(TAB)', 'lw t2,@KNOWN(TAB)', 'subu t1,PC,t1', 'addiu t1,t1,16', 'sltiu t1,t1,33', 'bnez t1,again',
      '+sw PC,@SEEN(TAB)', 'subu t2,PC,t2', 'addiu t2,t2,16', 'sltiu t2,t2,33', 'beqz t2,next2', '+nop',
      'again:', 'srl t1,PC,2', 'andi t1,t1,0x7c', 'addu t1,t1,TAB', 'lw t1,@BAD(t1)', 'srl t2,PC,4', 'beq t1,t2,next2',
      '+li t0,2', 'b leave', '+sw t0,@TODO(TAB)')
piece('event_last', 'lw t1,@LAST(TAB)', 'lw t2,@STOP(TAB)', 'addu at,CY,t1', 'bgtz at,event_2', '+nop', 'b leave',
      '+nop')
piece('undo', 'lw M2,@F_UNDO(TAB)', 'b ccall', '+nop')      # it sets TODO
SAVED = ('PC', 'CY', 'REG', 'TAB', 'NZ', 'LT', 'CF', 'XF', 'CODE')
piece('step', 'addiu PC,PC,-2', 'li t0,1', 'sw t0,@TODO(TAB)',
      'leave:', PACK, 'sh t0,%d(REG)' % SR, 'lw t1,@PCB(TAB)', 'lhu t0,0(PC)', 'lhu t2,2(PC)', 'subu t1,PC,t1',
      'sw t1,%d(REG)' % PCO, 'sh t0,%d(REG)' % NEXT,
      'sh t2,%d(REG)' % (NEXT + 2), 'sw CY,@CY(TAB)', 'lw RA,60(sp)',
      ['lw %s,%d(sp)' % (r, 20 + 4 * i) for i, r in enumerate(SAVED)], 'jr RA', '+addiu sp,sp,64')
piece('cpu_mips_run', 'addiu sp,sp,-64', 'sw RA,60(sp)', ['sw %s,%d(sp)' % (r, 20 + 4 * i) for i,
                                                          r in enumerate(SAVED)],
      'move TAB,EA', 'bal 1f', '+lw REG,@REGS(TAB)', '1:', 'addiu CODE,RA,cpu_mips_code-1b',
      'lhu t0,%d(REG)' % SR, 'lw PC,%d(REG)' % PCO, 'lw t2,@PCB(TAB)', 'lw CY,@CY(TAB)', 'addu PC,PC,t2', unpack(),
      CONST, 'lhu OP,0(PC)', 'b next2', '+sll OP,OP,2')

# ---------------------------------------------------------------- which two pieces for which word

M12 = ['dr', 'ar', 'ai', 'pi', 'pd', 'di', 'ix', 'aw', 'al', 'pc', 'px', 'im']
def mode(o):
    m = o >> 3 & 7
    m = m if m < 7 else 7 + (o & 7)
    return M12[m] if m < 12 else None
ANY = set(M12)
VALUE = ANY - {'ar'}
ALTERABLE = ANY - {'pc', 'px', 'im'}
DATA_ALT = ALTERABLE - {'ar'}
MEM_ALT = DATA_ALT - {'dr'}
CONTROL = {'ai', 'di', 'ix', 'aw', 'al', 'pc', 'px'}
STEP = 'step', None
INDEXED = ('ix', 'px')

def handler(o):
    g, sz, m, x, y = o >> 12, 'bwl?'[o >> 6 & 3], mode(o), o >> 9 & 7, o & 7
    reg = m == 'dr'
    def read(sz, how=''):               # how: # with an immediate value before it, n: a register as if it were memory
        h = how.replace('n', '')
        if reg and 'n' in how and sz != 'l':
            return h + 'r%s_dn' % sz
        return h + 'r%s_%s%s' % (sz, m, '7' if y == 7 and m in ('pi', 'pd') and sz == 'b' else '')
    if g == 0:
        if o & 0x100 or x == 4:                                 # bits
            k = ('btst', 'bchg', 'bclr', 'bset')[o >> 6 & 3]
            if o & 0x38 == 8 or m not in (VALUE if k == 'btst' else DATA_ALT) or m == 'im':
                return STEP
            by_d = o & 0x100
            get = '#r_bit' if reg and not by_d else read('l' if reg else 'b', '' if by_d else '#')
            return get, k + '_' + ('r' if reg else '' if by_d else 'm') + ('n' if by_d else '')
        if o & 0xbf == 0x3c and x in (0, 1, 5):
            return '%s_%s' % ({0: 'ori', 1: 'andi', 5: 'eori'}[x], 'sr' if o & 0x40 else 'ccr'), None
        if x == 7 or sz == '?' or m not in DATA_ALT:
            return STEP
        op = ('or', 'and', 'sub', 'add', '', 'eor', 'cmp')[x]
        if op == 'cmp':
            return read(sz, '#'), 'cmp%s_m%s' % (sz, '2' if reg and sz == 'l' else '')
        return read(sz, '#n'), op + ('l_r' if reg and sz == 'l' else sz + '_m')
    if g < 4:                                                   # MOVE
        sz = {1: 'b', 3: 'w', 2: 'l'}[g]
        d = mode((o >> 6 & 7) << 3 | x)
        if m not in (VALUE if sz == 'b' else ANY) or d not in (DATA_ALT if sz == 'b' else ALTERABLE):
            return STEP
        stack = sz == 'b' and x == 7 and d in ('pi', 'pd')
        return read(sz), 'mv_ar' if d == 'ar' else 'mv%s_%s%s' % (sz, d, '7' if stack else '')
    if g == 4:
        if o & 0x1c0 == 0x1c0:                                  # LEA
            if m not in CONTROL:
                return STEP
            return ('lea_di', None) if m == 'di' else ('a_' + m, 'lea2' if m in INDEXED else 'lea')
        if o & 0x100:
            return STEP
        if x < 4 and sz != '?':
            if x == 0 or m not in DATA_ALT:
                return STEP
            k = ('', 'clr', 'neg', 'not')[x]
            if reg and sz == 'l':
                return ('clrl_r', None) if x == 1 else (read(sz), k + 'l_r')
            return read(sz, 'n'), '%s%s_m' % (k, sz)
        if x == 0:
            return STEP if m not in DATA_ALT else (read('w', 'n'), 'from_sr2' if reg else 'from_sr')
        if x == 1:                                              # MOVE from CCR: only from the 68010 on
            return STEP
        if x < 4:
            return STEP if m not in VALUE else (read('w'), 'mv_ccr' if x == 2 else 'mv_sr')
        if x == 4:
            if sz == 'w' and o & 0x38 == 0:
                return 'swap', None
            if sz == 'w' and m in CONTROL:
                return 'a_' + m, 'pea2' if m in INDEXED else 'pea'
            if sz in 'l?' and o & 0x38 == 0:
                return 'extw' if sz == 'l' else 'extl', None
            if sz in 'l?':
                s = 'w' if sz == 'l' else 'l'
                if m == 'pd':
                    return 'movem%s_pd' % s, None
                if m in CONTROL & ALTERABLE:
                    return '#a_' + m, 'movem%s_st' % s
            return STEP
        if x == 5:
            return (read(sz), 'mvdone') if sz != '?' and m in DATA_ALT else STEP
        if x == 6:
            if sz not in 'l?' or m not in CONTROL | {'pi'}:
                return STEP
            return '#a_' + ('ai' if m == 'pi' else m), 'movem%s_ld' % ('w' if sz == 'l' else 'l')
        if sz in 'l?':                                          # JSR JMP
            if m not in CONTROL:
                return STEP
            c = {'ai': 4, 'di': 2, 'ix': 4, 'aw': 2, 'al': 0, 'pc': 2, 'px': 4}[m]
            return 'a_' + m, 'jsr%d' % (c + 8) if sz == 'l' else 'jmp%d' % c
        if o & 0xfff8 in (0x4e50, 0x4e58) and y != 7:
            return 'unlk' if o & 8 else 'link', None
        return {0x4e71: ('nop_', None), 0x4e73: ('rte', None), 0x4e75: ('rts', None)}.get(o, STEP)
    if g == 5:
        c = COND[o >> 8 & 15]
        if sz == '?':
            if o & 0x38 == 8:
                return 'dbf' if c == 'F' else 'db' + c, None
            if m not in DATA_ALT:
                return STEP
            return ('s%s_r' % c, None) if reg else (read('b'), 's%s_m' % c)
        k = 's' if o & 0x100 else 'a'
        if m not in (DATA_ALT if sz == 'b' else ALTERABLE):
            return STEP
        if m == 'ar':
            return 'quick_a' + k, None
        return read(sz, 'n'), 'quickl_r' + k if reg and sz == 'l' else 'quick%s_%s' % (sz, k)
    if g == 6:
        c, w = o >> 8 & 15, not o & 255
        if o & 1:
            return STEP
        return 'bsr_' + 'bw'[w] if c == 1 else 'bw'[w] + COND[c], None
    if g == 7:
        return STEP if o & 0x100 else ('moveq', None)
    if g in (10, 15):
        return STEP
    if g == 14:
        if sz == '?':
            return (read('w'),
                    'm' + ('as', 'ls', 'rox', 'ro')[x] + 'rl'[o >> 8 & 1]) if x < 4 and m in MEM_ALT else STEP
        k = ('as', 'ls', 'rox', 'ro')[o >> 3 & 3] + 'rl'[o >> 8 & 1]
        if k[:3] == 'rox':
            return ('%s1%s' % (k, sz), None) if not o & 0x20 and x == 1 else STEP
        return ('r' if o & 0x20 else 'i') + k + sz, None
    if sz == '?' and g in (8, 12):
        return (read('w'), {8: 'div', 12: 'mul'}[g] + 'us'[o >> 8 & 1]) if m in VALUE else STEP
    op = {8: 'or', 9: 'sub', 11: 'cmp', 12: 'and', 13: 'add'}[g]
    simple = m in ('dr', 'ar', 'im')                            # a long operand that was not in memory
    if sz == '?':
        sz = 'wl'[o >> 8 & 1]
        if op == 'cmp':
            return (read(sz), 'cmpa') if m in ANY else STEP
        return (read(sz), op + 'a' + ('4' if sz == 'w' or simple else '2')) if m in ANY else STEP
    if o & 0x100:
        if g == 11:
            if o & 0x38 == 8:
                return ('cmpm' + sz, None) if sz != 'b' or 7 not in (x, y) else STEP
            return (read(sz, 'n'), 'eorl_rn' if reg and sz == 'l' else 'eor%s_n' % sz) if m in DATA_ALT else STEP
        if o & 0x38 < 16:
            if g in (9, 13):
                return STEP if o & 8 else ('%sx%s_r' % (op, sz), None)
            k = {0x140: (0, 0), 0x148: (32, 32), 0x188: (0, 32)}.get(o & 0x1f8) if g == 12 else None
            return ('exg%d%d' % k, None) if k else STEP
        return (read(sz), '%s%s_n' % (op, sz)) if m in MEM_ALT else STEP
    if m not in (VALUE if sz == 'b' or g in (8, 12) else ANY):
        return STEP
    return read(sz), '%s%s_d%s' % (op, sz, '4' if sz == 'l' and op != 'cmp' and simple else '')
piece('nop_', 'b next', '+' + clk(4))

# ---------------------------------------------------------------- the file

HOT = '''
mvw_dr rw_ai rw_dr takenw dbf bEQ rw_di nt_b rl_dr readc addw_d mvb_dr wT bNE rw_al rb_di #rw_dr #rw_dn rb_x rw_pi rw_dn nt_w mv_ar mvw_pi rw_x adda4 rts
step cpu_mips_run rb_aw mvl_dr rw_im rb_dr event jsr12 cmpw_d rb_ai addw_n wEQ moveq vl_x quickw_a mvb_pi btst_n nop_ lea_di mvw_ai #rb_di lea2 cmpw_m2
moveml_pd rl_di andw_n quick_aa a_al subw_d rl_ar mvl_pi addl_d4 #rb_aw rb_pi rw_ar quickw_s rl_pi subw_n bT rb_ix rb_al #rw_ai extw mvw_di bsr_w bCC
#rw_pd #rl_dr wNE swap #rb_ai rl_im a_ai rw_px rl_x mvw_al ilsrw mvl_ai #rb_dr rw_aw btst_rn bMI moveml_ld #rb_pd cmpl_d extl clrw_m ilsll #r_bit #rb_ix
wLT #a_al cmpb_m2 orb_d rts_x mvb_di ilslw bPL #a_ai #rw_pi rb_y rw_y rw_ix mvl_pd cmpa quickb_a mvw_pd rl_ai #rw_di jmp4 quickl_rs iaslw uw_x rte_there
rb_im rb_dn a_pc subl_d4 mw_x wPL a_aw clrb_m #rb_al orw_d rl_aw quick_as #rb_dn a_ix andw_d wLE bGE addb_n wCC negw_m mvl_di clrl_r rl_al bLT cmpb_d bsr_b
bits #rw_al ml_x #a_ix #rb_pd7 wMI mvb_ai bCS quickb_s mul_2 mvw_ix wCS mvb_al #rl_pd iasrw mvl_aw #rl_di movemw_pd mvb_pd7 rl_ix eorw_n a_px bHI bLE iasrl
rl_px #rw_ix addxl_r rlsrw mvl_al rw_pd notb_m cmpl_m2 ilsrl subb_n andb_n andb_d ilsrb mvw_aw #a_aw orw_n #a_pc mulu addl_n andl_r muls addb_d bGT bclr_n
call_x iasll #rl_ai divu mb_x suba4 pea2 wGT rl_y addl_r undo clrl_m subl_r orl_d4 event_last dbNE rlslw movemw_ld a_di mvl_ix sr_new ub_x div_0 mvb_ix
#rb_pi mvb_aw eorb_n rts_there wHI roxr1l moveml_st #a_px bset_n wGE dbCS irolw eorl_rn andl_d4 ilslb bLS eorl_r rlsll subb_d rasrw rlsrb #rw_aw notw_m
orb_n irorw mv_sr #rl_aw bchg_n raslw rte #a_di rasrl quickl_ra mvb_pd quickl_s rasrb subxb_r bclr_rn orl_r iroll dbEQ from_sr2 rts_far divs call_there
rlsrl exg032 unlk quickl_a negl_r negb_m exg00 rlslb link andi_sr rb_px sT_m addxb_r cmpml wLS iaslb subl_n ori_sr rl_pd bset_rn #rl_ix roxr1b rasll eorl_n
movemw_st sT_r sMI_r mv_ccr mvb_pi7 exg3232 addxw_r subxl_r sEQ_m sLS_r irorb #rl_al rb_pd rte_far irolb rrolw rl_pc #rl_pi raslb ori_ccr bVS jmp_there
rs0w jmp_far sNE_m notl_r #rb_pc dbMI rrolb dbT sF_m sLT_m andi_ccr sF_r andl_n roxl1b rroll wVS eori_sr sEQ_r dbLE rb_pi7 irorl roxl1w dbCC bchg_rn sPL_m
wVC sNE_r dbPL rrorb roxr1w sHI_m subxw_r sCS_m dbHI
'''.split()
def main():
    pairs = [handler(o) for o in range(65536)]
    used, new = set(), ['cpu_mips_run'] + [n for p in pairs for n in p if n]
    while new:                          # whatever is reached
        n = WHERE[new.pop()]
        if n not in used:
            used.add(n)
            new += [w for x in PIECES[n] if not x.endswith(':') for w in re.findall(r'[\w#]+',
                                                                                    x.partition(' ')[2]) if w in WHERE]
    names_ = [n for n in HOT if n in used] + [n for n in PIECES if n in used and n not in HOT]
    text_ = {n: code(PIECES[n]) for n in names_}
    out = ['/* made by cpu_mips.py */', '/*' + USE + '*/', '\t.set noreorder', '\t.set noat', '\t.set nomacro',
           '\t.text', '\t.p2align 4', '\t.globl cpu_mips_run',
           '\t.type cpu_mips_run,@function', '\t.ent cpu_mips_run', 'cpu_mips_code:']
    safe = lambda s: re.sub(r'#(?=[a-z])', 'i_', s)
    for n in names_:
        out += [safe(n) + ':'] + [safe(s) if s.endswith(':') else text(safe(s)) for s in text_[n]]
    out += ['\t.end cpu_mips_run', '\t.data', '\t.p2align 4', '\t.globl cpu_mips', 'cpu_mips:', '\t.space %d' % TABLE]
    place = lambda n: safe(n) + '-cpu_mips_code' if n else '0'
    for i in range(0, 65536, 4):
        out.append('\t.half\t' + ', '.join(place(a) + ', ' + place(b) for a, b in pairs[i:i + 4]))
    out.append('\t.section .note.GNU-stack,"",@progbits')
    print('\n'.join(out))
    with open(sys.argv[1], 'w') as f:
        f.write('/* made by cpu_mips.py */\nstruct cpu_mips {\n\tuint32_t %s;\n' % ', '.join(VARS))
        f.write('\tuint32_t map[32], bad[32];\n\tuint16_t table[65536][2];\n};\n')
        f.write('enum { CPU_MIPS_SR = %d, CPU_MIPS_NEXT = %d, CPU_MIPS_PC = %d };\n' % (SR, NEXT, PCO))
    print('%d pieces, %d bytes' % (len(names_), 4 * sum(not s.endswith(':') for n in names_ for s in text_[n])),
          file=sys.stderr)
main()
