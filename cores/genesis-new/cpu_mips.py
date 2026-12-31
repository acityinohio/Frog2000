#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""cpu_mips.py HEADER > cpu_mips.S: writes the fast 68000 in MIPS assembly, and the block of variables that it shares with cpu_mips.h.

Written from m68k.h, which names its sources; what it does is compared with m68k.h, instruction by instruction and in whole programs
(test/cpu_mips.sh).  No source of an emulator was read for it.

The design, for a processor whose instruction cache holds 16 KiB and where a line that is missing costs as much as 100 instructions.  Games use
some hundred different operation words in each picture, so what counts first is how many lines of code all of them need together:

- A table has the address of a piece of code for each of the 65536 operation words.  Most pieces are two instructions long: they go to the
  code that reads the operand (r...: one for each size and mode), and tell it which body comes then.  The body does the work and goes to
  next, which fetches the next word and jumps.  So everything that several instructions have in common is there once.
- The registers of the 68000 stay in memory, md.cpu; their numbers are taken out of the operation word when they are needed.
- The program counter is the address of the next word in our own memory.  It stays in one piece of memory, from BASE on, SIZE bytes long;
  whoever leaves it asks C where the program goes on (cpu_where()).
- One register, CY, counts the clocks (of md.clock) down to the next start of a line, where the 68000 loses some, or to the moment when C wants to
  have the machine back.  next looks at it once for each instruction, when it is over, as genesis_frame() does.  A piece of code takes its clocks
  off before it touches memory, so C can tell the clock of each access.
- Flags: NZ is the result, so N is its sign and Z is "it is 0".  LT has the sign that the result would have in enough bits: N xor V, which
  is what "less than" means.  Bit 0 of CF is C; bit 1 is set when N is set although NZ is 0 (only BTST and its like can do that).  XF is X.
- An operand is always extended with its sign to 32 bits.
- The fast ways are there for the work memory, and for the program where it can only be read.  One look at the address finds out whether it is
  even and in the work memory.  Everything else goes to ..._x, far away, and to C if it is not memory.
- An instruction that cannot be done here changes nothing, or takes back what it has done (undo() in cpu_mips.h), and C does all of it: odd
  addresses, exceptions, the rare instructions.  That is "step".
- The queue: the two words behind an instruction are in the processor already when it writes.  Only a program in the work memory can notice.
  While one runs there, M2 has a value that no address fits, so all accesses take the way ..._x, where writes look whether they hit the next words.

How the text is written: names instead of registers (R), "@NAME" is the place of a variable, "+" stands before what goes into the slot behind a
jump; where there is none, the program looks for one.  It also moves an instruction between a load and its first use, if it can.
"""
import re
import sys

R = dict(zero='$0', at='$1', S='$2', D='$3', EA='$4', RAM='$5', BASE='$6', SIZE='$7', t0='$8', t1='$9', t2='$10', M3='$11', RX='$12', RY='$13',
         HA='$14', OP='$15', PC='$16', CY='$17', REG='$18', TAB='$19', NZ='$20', LT='$21', CF='$22', XF='$23', M1='$24', M2='$25', MB='$28',
         sp='$29', CODE='$30', RA='$31')
USE = """
 PC   address of the next word of the program        S    the operand that was read, with its sign
 CY   clocks until something is due; <= 0: now       D    the other operand
 REG  md.cpu: D0-D7 at 0, A0-A7 at 32                EA   the address as the 68000 has it
 TAB  the variables, and behind them the table       HA   the same in our memory, if it may be written there; else 0
 OP   the operation word * 4                         RX   md.cpu.d[bits 9-11 of the word]
 RA   where r... goes on                             RY   md.cpu.d[bits 0-2]
 NZ LT CF XF  the flags, see cpu_mips.py             t0 t1 t2 at  for anything
 CODE code_base                                      RAM  md.ram
 M1   00E00001: and MB = 00E00000: what is looked at of an address, for words and for bytes; M2 what it must be then: MB, or 2 (never)
 M3   FFFE: a long word there ends at the other end of the work memory
 BASE SIZE  the piece of memory where the program is
"""
# the variables, a word each.  Those that are used most lie in the first lines
VARS = ('lines net last seen  pcb base size m2  plain rom ram pend  known wrote todo hole  cy pc op ea  ra d regs '
        'f_in f_out f_where f_undo').split()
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
            if not parts(out[k])[0] & r and not parts(out[k])[0] & w and all(apart(out[k], x) for x in out[k + 1:]) and \
               not (op in ('jr', 'jalr') and 'RA' in parts(out[k])[0]):
                slot = out.pop(k)
                break
        out += [s, slot]
    flush()
    return out

PIECES = {}                             # name -> lines
ORDER = []
def piece(name, *ls):
    assert name not in PIECES, name
    PIECES[name] = [x for y in ls for x in ([y] if isinstance(y, str) else y)]
    ORDER.append(name)
    return name
count = [0]
def label():
    count[0] += 1
    return '.L%d' % count[0]
def clk(n):
    return 'addiu CY,CY,%d' % (-CLK * n)
def then(body):                         # where r... goes on
    return 'addiu RA,CODE,%s-code_base' % body

RXA = ['srl RX,OP,9', 'andi RX,RX,0x1c', 'addu RX,RX,REG']
RYA = ['andi RY,OP,0x1c', 'addu RY,RY,REG']
BYTES = {'b': 1, 'w': 2, 'l': 4}
LD = {'b': 'lb', 'w': 'lh', 'l': 'lw'}
ST = {'b': 'sb', 'w': 'sh', 'l': 'sw'}
TOP = {'b': 24, 'w': 16}
LOGIC = ['move LT,NZ', 'move CF,zero']

# ---------------------------------------------------------------- the way from one instruction to the next

piece('tst', clk(4))                    # these three run on into each other
piece('mvdone', 'move NZ,S', 'move LT,S', 'move CF,zero')
piece('next', 'blez CY,event', '+lhu OP,0(PC)', 'next2:', 'sll OP,OP,2', 'addu t0,OP,TAB', 'lw t0,%d(t0)' % TABLE, 'jr t0', '+addiu PC,PC,2')

# ---------------------------------------------------------------- operands: r + size + mode

def wide(m):                            # the clocks and words of a mode, without the access
    return {'ai': (0, 0), 'pi': (0, 0), 'pd': (2, 0), 'di': (4, 1), 'ix': (6, 1), 'aw': (4, 1), 'al': (8, 2), 'pc': (4, 1), 'px': (6, 1),
            'im': (4, 1), 'il': (8, 2), 'dr': (0, 0), 'ar': (0, 0)}[m]
def index():                            # EA += the index register and 8 bits
    return ['lhu t0,0(PC)', 'srl t1,t0,10', 'andi t1,t1,0x3c', 'addu t1,t1,REG', 'lh t2,0(t1)', 'lw t1,0(t1)', 'andi at,t0,0x800',
            'movn t2,t1,at', 'sll t0,t0,24', 'sra t0,t0,24', 'addiu PC,PC,2', 'addu EA,EA,t2', 'addu EA,EA,t0']
def address(m, n=0, r='RY'):            # -> EA; n: what (An)+ and -(An) add
    a = RYA if r == 'RY' else RXA
    get = a + ['lw EA,32(%s)' % r]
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
        return ['lhu %s,0(%s)' % (to, r), 'lhu %s,2(%s)' % (t, r), 'sll %s,%s,16' % (to, to), 'or %s,%s,%s' % (to, to, t)]
    return ['%s %s,0(%s)' % (LD[sz], to, r)]
def put(sz, r, v, t='t1'):
    if sz == 'l':
        return ['srl %s,%s,16' % (t, v), 'sh %s,0(%s)' % (t, r), 'sh %s,2(%s)' % (v, r)]
    return ['%s %s,0(%s)' % (ST[sz], v, r)]
MODES = ['ai', 'pi', 'pd', 'di', 'ix', 'aw', 'al', 'pc', 'px']
def reader(sz, m, seven=False):
    n = 2 if seven else BYTES[sz]
    name = 'r%s_%s%s' % (sz, m, '7' if seven else '')
    if name not in PIECES:
        piece(name, address(m, n), clk(wide(m)[0] + (8 if sz == 'l' else 4)), fast(sz, 'r%s_x' % sz, 'HA'), get(sz, 'HA'), 'jr RA')
    return name
for m in ('pi', 'di', 'ai', 'ix', 'al', 'aw', 'pd', 'pc', 'px'):
    for sz in 'wbl':
        reader(sz, m)
piece('rl_im', 'lhu S,0(PC)', 'lhu t0,2(PC)', 'addiu PC,PC,4', clk(8), 'sll S,S,16', 'jr RA', '+or S,S,t0')
def operand(sz, m, body, seven=False, more=0):  # a whole piece: the operand, then the body; more: clocks beside those of the body
    c = [clk(more)] if more else []
    if m in ('dr', 'ar'):
        return RYA + c + ['b ' + body, '+%s S,%d(RY)' % (LD[sz], 32 if m == 'ar' else 0)]
    if m == 'im' and sz != 'l':
        return ['%s S,0(PC)' % LD[sz], 'addiu PC,PC,2', 'b ' + body, '+' + clk(4 + more)]
    if m == 'im':
        return c + ['b rl_im', '+' + then(body)]
    return c + ['b ' + reader(sz, m, seven), '+' + then(body)]
for m in ('ai', 'di', 'ix', 'aw', 'al', 'pc', 'px'):    # only the address, for LEA and the like
    piece('a_' + m, address(m), clk(wide(m)[0]) if wide(m)[0] else [], 'jr RA')

# what is not in the work memory, or is odd
for sz in 'wbl':
    x = 'r%s_' % sz
    odd = [] if sz == 'b' else ['andi at,EA,1', 'bnez at,%sc' % x]
    flip = ['xori t1,t1,1'] if sz == 'b' else []
    piece(x + 'x', 'lw t2,@PLAIN(TAB)', 'sll t1,EA,8', 'sltu at,t1,t2', 'beqz at,%sy' % x, 'lw t2,@ROM(TAB)', odd, 'srl t1,t1,8', flip, 'addu t1,t1,t2',
          'move HA,zero', get(sz, 't1'), 'jr RA')
for sz in 'wbl':
    x = 'r%s_' % sz
    odd = [] if sz == 'b' else ['andi at,EA,1', 'bnez at,%sc' % x]
    flip = ['xori t1,t1,1'] if sz == 'b' else []
    end = {'b': [], 'w': [], 'l': ['srl at,EA,1', 'nor at,at,zero', 'sll at,at,14', 'beqz at,%sc' % x]}[sz]   # at the end of 512 KiB
    piece(x + 'y', 'and at,EA,MB', 'bne at,MB,%sm' % x, odd, 'andi t1,EA,0xffff', [] if sz != 'l' else ['beq t1,M3,%sc' % x], flip,
          'addu t1,t1,RAM', 'move HA,zero', get(sz, 't1'), 'jr RA',
          x + 'm:', 'srl t2,t1,27', 'sll t2,t2,2', 'addu t2,t2,TAB', 'lw t2,@MAP(t2)', 'beqz t2,%sc' % x, 'srl t1,t1,8', odd, end,
          'lw t0,@HOLE(TAB)', 'subu t0,t1,t0', 'addiu t0,t0,2', 'sltiu at,t0,4', 'bnez at,%sc' % x, flip, 'addu t1,t1,t2', 'move HA,zero', get(sz, 't1'),
          'jr RA', x + 'c:', 'b readc', '+li RAM,%d' % BYTES[sz])
piece('readc', 'lw M2,@F_IN(TAB)')      # these two run on; then the way through C, which gives S
piece('ccall', 'sw CY,@CY(TAB)', 'sw PC,@PC(TAB)', 'sw OP,@OP(TAB)', 'sw RA,@RA(TAB)', 'sw D,@D(TAB)', 'jalr M2', '+sw EA,@EA(TAB)',
      'lw t0,@TODO(TAB)', 'lw CY,@CY(TAB)', 'lw PC,@PC(TAB)', 'bnez t0,leave', 'lw OP,@OP(TAB)', 'lw RA,@RA(TAB)', 'lw D,@D(TAB)', 'lw EA,@EA(TAB)',
      'move HA,zero')
CONST = ['lui MB,0xe0', 'ori M1,MB,1', 'ori M3,zero,0xfffe', 'lw M2,@M2(TAB)', 'lw RAM,@RAM(TAB)', 'lw BASE,@BASE(TAB)', 'lw SIZE,@SIZE(TAB)']
PIECES['ccall'] += CONST + ['jr RA']
# S to EA
for sz in 'wbl':
    x = 'w%s_' % sz
    odd = [] if sz == 'b' else ['andi at,EA,1', 'bnez at,%sc' % x]
    piece(x + 'x', 'and at,EA,MB', 'bne at,MB,%sc' % x, odd, 'andi t0,EA,0xffff', [] if sz != 'l' else ['beq t0,M3,%sc' % x],
          ['xori t0,t0,1'] if sz == 'b' else [], 'addu t0,t0,RAM', 'subu at,t0,PC', ['addiu at,at,2'] if sz == 'l' else [],
          'sltiu at,at,%d' % (6 if sz == 'l' else 4), 'bnez at,%sc' % x, 'lw t1,@WROTE(TAB)', 'addiu t1,t1,1', 'sw t1,@WROTE(TAB)', put(sz, 't0', 'S'),
          'jr RA', x + 'c:', 'lw M2,@F_OUT(TAB)', 'move BASE,S', 'b ccall', '+li RAM,%d' % BYTES[sz])
    piece('m%s_x' % sz, 'b w%s_x' % sz, '+' + then('mvdone'))
    piece('v%s_x' % sz, *(['move S,NZ'] if sz == 'l' else []), 'b w%s_x' % sz, '+' + then('next'))   # S, for l: NZ
    if sz != 'l':
        piece('u%s_x' % sz, 'move S,LT', 'b w%s_x' % sz, '+' + then('next'))    # LT
def back(sz, v=None):                   # the result goes back to where the operand came from, and that is all
    v = v or ('NZ' if sz == 'l' else 'LT')
    return ['beqz HA,%s%s_x' % ('v' if v in ('NZ', 'S') else 'u', sz)] + put(sz, 'HA', v) + ['b next']

# ---------------------------------------------------------------- MOVE

for sz in 'wbl':
    n, c = BYTES[sz], 8 if sz == 'l' else 4
    piece('mv%s_dr' % sz, RXA, clk(4), 'b mvdone', '+%s S,0(RX)' % ST[sz])
    for m in ('pi', 'ai', 'di', 'pd', 'al', 'aw', 'ix'):
        def mv(name, n):
            piece(name, address(m, n, 'RX'), clk(wide(m)[0] - (2 if m == 'pd' else 0) + c + 4), fast(sz, 'm%s_x' % sz), put(sz, 't0', 'S'), 'b mvdone')
        mv('mv%s_%s' % (sz, m), n)
        if sz == 'b' and m in ('pi', 'pd'):
            mv('mvb_%s7' % m, 2)
piece('mv_ar', RXA, clk(4), 'b next', '+sw S,32(RX)')

# ---------------------------------------------------------------- arithmetic: S and D; LT is exact, NZ the bits that stay

def add(sz, d, s, x=True):
    if sz == 'l':
        return ['addu NZ,%s,%s' % (d, s), 'sltu CF,NZ,' + s, 'xor t0,NZ,' + d, 'xor t1,NZ,' + s, 'and t0,t0,t1', 'xor LT,t0,NZ'] + ['move XF,CF'] * x
    return ['addu LT,%s,%s' % (d, s), 'sll NZ,LT,%d' % TOP[sz], 'sll t0,%s,%d' % (s, TOP[sz]), 'sltu CF,NZ,t0'] + ['move XF,CF'] * x
def sub(sz, d, s, x=True):
    if sz == 'l':
        return ['subu NZ,%s,%s' % (d, s), 'sltu CF,%s,%s' % (d, s), 'slt t0,%s,%s' % (d, s), 'sll LT,t0,31'] + ['move XF,CF'] * x
    return ['subu LT,%s,%s' % (d, s), 'sltu CF,%s,%s' % (d, s), 'sll NZ,LT,%d' % TOP[sz]] + ['move XF,CF'] * x
def logic(op):
    return lambda sz, d, s, x=True: ['%s NZ,%s,%s' % (op, d, s)] + LOGIC
ALU = {'add': add, 'sub': sub, 'and': logic('and'), 'or': logic('or'), 'eor': logic('xor')}
def result(sz):
    return 'NZ' if sz == 'l' else 'LT'
for sz in 'wbl':
    c = 6 if sz == 'l' else 4
    for op in ('add', 'sub', 'and', 'or'):          # <ea>,Dn.  l: 2 clocks more if the operand was not in memory
        piece('%s%s_d' % (op, sz), RXA, '%s D,0(RX)' % LD[sz], clk(c), ALU[op](sz, 'D', 'S'), '%s %s,0(RX)' % (ST[sz], result(sz)), 'b next')
    piece('cmp%s_d' % sz, RXA, '%s D,0(RX)' % LD[sz], clk(c), sub(sz, 'D', 'S', False), 'b next')
    for op in ('add', 'sub', 'and', 'or', 'eor'):   # Dn,<ea>, and with D already there: #,<ea>
        piece('%s%s_n' % (op, sz), RXA, '%s D,0(RX)' % LD[sz], *(['b %s%s_m' % (op, sz)] if sz == 'l' else []))
        piece('%s%s_m' % (op, sz), clk(12 if sz == 'l' else 8), ALU[op](sz, 'S', 'D'), back(sz))
    piece('cmp%s_m' % sz, clk(4), sub(sz, 'S', 'D', False), 'b next')
    piece('quick%s_a' % sz, 'srl D,OP,11', 'addiu D,D,-1', 'andi D,D,7', 'b add%s_m' % sz, '+addiu D,D,1')
    piece('quick%s_s' % sz, 'srl D,OP,11', 'addiu D,D,-1', 'andi D,D,7', 'b sub%s_m' % sz, '+addiu D,D,1')
    piece('clr%s_m' % sz, clk(12 if sz == 'l' else 8), 'move NZ,zero', 'move LT,zero', 'move CF,zero', 'move S,zero', back(sz, 'S'))
    piece('neg%s_m' % sz, clk(12 if sz == 'l' else 8), sub(sz, 'zero', 'S'), back(sz))
    piece('not%s_m' % sz, clk(12 if sz == 'l' else 8), 'nor NZ,S,zero', LOGIC, back(sz))
def on_dn(op, more=4):                              # a long word in Dn = itself op D
    return ['andi HA,OP,0x1c', 'addu HA,HA,REG', 'lw S,0(HA)', clk(4 + more)] + op + ['b next', '+sw NZ,0(HA)']
for op in ('add', 'sub', 'and', 'or', 'eor'):
    piece(op + 'l_r', on_dn(ALU[op]('l', 'S', 'D')))    # D is there
piece('eorl_rn', RXA, 'b eorl_r', '+lw D,0(RX)')
piece('quickl_ra', 'srl D,OP,11', 'addiu D,D,-1', 'andi D,D,7', 'b addl_r', '+addiu D,D,1')
piece('quickl_rs', 'srl D,OP,11', 'addiu D,D,-1', 'andi D,D,7', 'b subl_r', '+addiu D,D,1')
piece('addaw', clk(2))                  # runs on
piece('adda', RXA, 'lw D,32(RX)', clk(6), 'addu D,D,S', 'b next', '+sw D,32(RX)')
piece('subaw', clk(2))
piece('suba', RXA, 'lw D,32(RX)', clk(6), 'subu D,D,S', 'b next', '+sw D,32(RX)')
piece('cmpa', RXA, 'lw D,32(RX)', clk(6), sub('l', 'D', 'S', False), 'b next')
def imm(sz):                                        # -> D, with its clocks
    if sz == 'l':
        return ['lhu D,0(PC)', 'lhu t0,2(PC)', 'addiu PC,PC,4', clk(8), 'sll D,D,16', 'or D,D,t0']
    return ['%s D,0(PC)' % LD[sz], 'addiu PC,PC,2', clk(4)]
def dn_as_m(sz, body, more=-4):                     # a register as if it were memory: 4 clocks less
    return ['andi HA,OP,0x1c', 'addu HA,HA,REG'] + ([clk(more)] if more else []) + ['b ' + body, '+%s S,0(HA)' % LD[sz]]

# ---------------------------------------------------------------- bits

piece('bitz', 'bnez t0,next', '+ori NZ,NZ,1', 'srl at,NZ,31', 'sll at,at,1', 'or CF,CF,at', 'b next', '+move NZ,zero')     # Z = t0 is 0
piece('btst_m', 'andi D,D,7', 'srlv t0,S,D', clk(4), 'b bitz', '+andi t0,t0,1')
piece('btst_r', RYA, 'lw S,0(RY)', 'srlv t0,S,D', clk(6), 'b bitz', '+andi t0,t0,1')
for k, op in (('bchg', ['xor S,S,t1']), ('bclr', ['or S,S,t1', 'xor S,S,t1']), ('bset', ['or S,S,t1'])):
    l = label()
    zero = ['ori NZ,NZ,1', 'bnez t0,' + l, 'srl at,NZ,31', 'sll at,at,1', 'or CF,CF,at', 'move NZ,zero', l + ':']
    bit = ['li t1,1', 'sllv t1,t1,D', 'and t0,S,t1'] + op
    # Z before S is stored: "ori" must not hide a 0 in NZ from what comes behind it, so it stands in the slot
    zero = ['bnez t0,' + l, '+ori NZ,NZ,1', 'srl at,NZ,31', 'sll at,at,1', 'or CF,CF,at', 'move NZ,zero', l + ':']
    piece(k + '_m', 'andi D,D,7', bit, clk(8), zero, back('b', 'S'))
    l2 = label()
    zero = [z.replace(l, l2) for z in zero]
    piece(k + '_r', RYA, 'lw S,0(RY)', bit, clk(8 if k == 'bclr' else 6), 'andi t2,D,16', 'srl t2,t2,3', 'sll at,t2,3', 'subu t2,at,t2', 'subu CY,CY,t2',
          'sw S,0(RY)', zero, 'b next')

# ---------------------------------------------------------------- jumps

COND = 'T F HI LS CC CS NE EQ VC VS PL MI GE LT GT LE'.split()
def unless(c, to):                      # goes to "to" if the condition does not hold; the first jump has a slot to fill
    n = ['sll at,CF,30', 'or at,at,NZ']
    return {'HI': ['andi at,CF,1', 'bnez at,' + to, 'beqz NZ,' + to], 'CC': ['andi at,CF,1', 'bnez at,' + to],
            'CS': ['andi at,CF,1', 'beqz at,' + to], 'NE': ['beqz NZ,' + to], 'EQ': ['bnez NZ,' + to],
            'VC': n + ['xor at,at,LT', 'bltz at,' + to], 'VS': n + ['xor at,at,LT', 'bgez at,' + to], 'PL': n + ['bltz at,' + to],
            'MI': n + ['bgez at,' + to], 'GE': ['bltz LT,' + to], 'LT': ['bgez LT,' + to], 'GT': ['bltz LT,' + to, 'beqz NZ,' + to]}[c]
def branch(c, to, yes):                 # yes: what is done if it holds, no: goes to "to"
    if c == 'T':
        return yes
    if c in ('LS', 'LE'):
        l = label()
        a = ['andi at,CF,1', 'bnez at,' + l] if c == 'LS' else ['bltz LT,' + l]
        return a + ['+' + yes[0], 'bnez NZ,' + to, '+nop', l + ':'] + yes[1:]
    u = unless(c, to)
    k = next(i for i, x in enumerate(u) if x.split()[0] in JUMPS)
    return u[:k + 1] + ['+' + yes[0]] + u[k + 1:] + (['+nop'] if len(u) > k + 1 else []) + yes[1:]
piece('takenw', 'andi at,t0,1', 'bnez at,step')     # t0: the distance from PC; a word can be odd
piece('taken', 'addu PC,PC,t0', 'subu at,PC,BASE', 'sltu at,at,SIZE', 'bnez at,next', '+' + clk(10), 'subu PC,PC,t0', 'b step', '+' + clk(-10))
piece('nt_w', 'addiu PC,PC,2', 'b next', '+' + clk(12))
piece('nt_b', 'b next', '+' + clk(8))
def bcc(c, w):
    if w:
        return branch(c, 'nt_w', ['lh t0,0(PC)', 'b takenw', '+nop'])
    return branch(c, 'nt_b', ['sll t0,OP,22', 'b taken', '+sra t0,t0,24'])
l = label()
piece('dbf', 'andi RY,OP,0x1c', 'addu RY,RY,REG', 'lhu t1,0(RY)', 'lh t0,0(PC)', 'addiu t2,t1,-1', 'andi at,t0,1', 'bnez at,step', 'beqz t1,' + l,
      'addu EA,PC,t0', 'subu at,EA,BASE', 'sltu at,at,SIZE', 'beqz at,step', '+nop', 'sh t2,0(RY)', clk(10), 'b next', '+move PC,EA',
      l + ':', 'sh t2,0(RY)', 'addiu PC,PC,2', 'b next', '+' + clk(14))
def dbcc(c):
    if c == 'F':
        return ['b dbf', '+nop']
    if c == 'T':
        return ['addiu PC,PC,2', 'b next', '+' + clk(12)]
    return branch(c, 'dbf', ['nop', 'addiu PC,PC,2', 'b next', '+' + clk(12)])
def scc(c, mem):
    l = label()
    a = ['li S,-1'] + ([clk(8)] if mem else ['andi HA,OP,0x1c', 'addu HA,HA,REG', clk(4)])
    if c == 'F':
        return a[1:] + ['move S,zero'] + back('b', 'S')
    if mem:
        return a + branch(c, l, ['nop'] + back('b', 'S')) + [l + ':', 'move S,zero'] + back('b', 'S')
    return a + branch(c, l, [clk(0), clk(2), 'b next', '+sb S,0(HA)']) + [l + ':', 'b next', '+sb zero,0(HA)']

# EA: where to.  Everything is looked at before something changes; "undo" is for what the address took
piece('jmp', 'lw t0,@PCB(TAB)', 'andi at,EA,1', 'bnez at,undo', 'addu t0,EA,t0', 'subu at,t0,BASE', 'sltu at,at,SIZE', 'beqz at,jmp_far', '+nop',
      'b next', '+move PC,t0')
piece('jmp_far', 'lw M2,@F_WHERE(TAB)', 'b ccall', '+' + then('jmp_there'))
piece('jmp_there', 'beqz S,undo', '+nop', 'lw t0,@PCB(TAB)', 'b next', '+addu PC,EA,t0')
def sp_down(x):                         # t1: A7 - 4, t2: its place
    return ['lw t1,60(REG)', 'addiu t1,t1,-4', 'and at,t1,M1', 'bne at,M2,' + x, '+andi t2,t1,0xffff', 'beq t2,M3,' + x, '+addu t2,t2,RAM']
push = ['sw t1,60(REG)', 'srl t1,D,16', 'sh t1,0(t2)', 'sh D,2(t2)']
# D: what goes on the stack, t0: the new PC, CY is ready
piece('jsr', 'lw t0,@PCB(TAB)', 'andi at,EA,1', 'bnez at,undo', 'subu D,PC,t0', 'addu t0,EA,t0')
piece('call', sp_down('call_x'), 'subu at,t0,BASE', 'sltu at,at,SIZE', 'beqz at,call_far', '+nop', 'call_2:', push, 'b next', '+move PC,t0')
piece('call_x', 'and at,t1,M1', 'bne at,MB,undo', '+andi t2,t1,0xffff', 'beq t2,M3,undo', '+addu t2,t2,RAM',     # the program is in the work memory
      'subu at,t2,t0', 'addiu at,at,4', 'sltiu at,at,8', 'bnez at,undo', 'lw at,@WROTE(TAB)', 'addiu at,at,1', 'sw at,@WROTE(TAB)',
      'subu at,t0,BASE', 'sltu at,at,SIZE', 'bnez at,call_2', '+nop')
piece('call_far', 'lw EA,@PCB(TAB)', 'subu EA,t0,EA', 'lw M2,@F_WHERE(TAB)', 'b ccall', '+' + then('call_there'))
piece('call_there', 'beqz S,undo', '+nop', 'lw t0,@PCB(TAB)', 'lw t1,60(REG)', 'addu t0,EA,t0', 'addiu t1,t1,-4', 'andi t2,t1,0xffff', 'b call_y', '+addu t2,t2,RAM')
piece('call_y', 'subu at,t2,t0', 'addiu at,at,4', 'sltiu at,at,8', 'bnez at,undo', 'b call_2', '+nop')
def bsr(w):
    return (['lh t0,0(PC)'] if w else ['sll t0,OP,22', 'sra t0,t0,24']) + ['lw t1,@PCB(TAB)', 'addu t0,PC,t0'] + \
        (['andi at,t0,1', 'bnez at,step'] if w else []) + ['subu D,PC,t1'] + (['addiu D,D,2'] if w else []) + ['b call', '+' + clk(18)]
def pop(at, x):                         # EA = A7, t1 = the long word there; at: bytes over it
    return ['lw EA,60(REG)', 'and at,EA,M1', 'bne at,M2,%s_x' % x, '+andi t0,EA,0xffff', x + '_y:', 'sltu at,t0,M3' if not at else 'sltiu at,t0,0x7ffc'] + \
        (['beqz at,step'] if not at else []) + ['addu t0,t0,RAM', 'lhu t1,%d(t0)' % at, 'lhu t2,%d(t0)' % (at + 2), 'sll t1,t1,16', 'or t1,t1,t2']
piece('rts', 'lw EA,60(REG)', 'and at,EA,M1', 'bne at,M2,rts_x', '+andi t0,EA,0xffff', 'rts_y:', 'beq t0,M3,step', '+addu t0,t0,RAM', 'lhu t1,0(t0)',
      'lhu t2,2(t0)', 'sll t1,t1,16', 'or t1,t1,t2', 'lw t2,@PCB(TAB)', 'andi at,t1,1', 'bnez at,step', 'addu t2,t1,t2', 'subu at,t2,BASE',
      'sltu at,at,SIZE', 'beqz at,rts_far', '+addiu EA,EA,4', 'sw EA,60(REG)', clk(16), 'b next', '+move PC,t2')
piece('rts_x', 'and at,EA,M1', 'beq at,MB,rts_y', '+andi t0,EA,0xffff', 'b step', '+nop')
piece('rts_far', 'move EA,t1', 'lw M2,@F_WHERE(TAB)', 'b ccall', '+' + then('rts_there'))
piece('rts_there', 'bnez S,rts', '+nop', 'b step', '+nop')
piece('lea', clk(4), RXA, 'b next', '+sw EA,32(RX)')
piece('lea_di', 'lh t0,0(PC)', RYA, 'lw EA,32(RY)', 'addiu PC,PC,2', clk(8), RXA, 'addu EA,EA,t0', 'b next', '+sw EA,32(RX)')
piece('pea', 'move D,EA', sp_down('undo'), clk(12), push, 'b next')

# ---------------------------------------------------------------- the status register

PACK = ['srl t0,NZ,31', 'srl t1,CF,1', 'or t0,t0,t1', 'srl t1,LT,31', 'xor t1,t1,t0', 'sll t0,t0,3', 'sll t1,t1,1', 'or t0,t0,t1', 'sltiu t1,NZ,1',
        'sll t1,t1,2', 'or t0,t0,t1', 'andi t1,CF,1', 'or t0,t0,t1', 'sll t1,XF,4', 'or t0,t0,t1', 'lbu t1,%d(REG)' % (SR + 1), 'sll t1,t1,8', 'or t0,t0,t1']
def unpack():                           # t0 -> the flags
    l = label()
    return ['andi CF,t0,1', 'srl XF,t0,4', 'andi XF,XF,1', 'sll NZ,t0,28', 'ori NZ,NZ,1', 'sll t1,t0,30', 'xor LT,NZ,t1', 'andi t1,t0,4', 'beqz t1,' + l,
            'srl t1,NZ,31', 'sll t1,t1,1', 'or CF,CF,t1', 'move NZ,zero', l + ':']
UNPACK = unpack()
# D: 0 for SR = t2, 1 for the lower half.  t0: what it was
piece('sr_new', 'andi t2,t2,0xa71f', 'andi t1,t2,0xa000', 'xori t1,t1,0x2000', 'andi at,t0,0x2000', 'xori at,at,0x2000', 'or t1,t1,at', 'bnez t1,undo',
      '+move t0,t2', 'sh t0,%d(REG)' % SR, clk(12))
piece('sr_set', unpack(), 'lw t2,@PEND(TAB)', 'andi t1,t0,0x700', 'sltu at,t1,t2', 'beqz at,next', '+nop', 'b leave', '+nop')
piece('ccr_new', clk(12), 'andi t0,t2,0x1f', 'b sr_set', '+nop')
piece('mv_sr', PACK, 'b sr_new', '+move t2,S')
piece('mv_ccr', 'b ccr_new', '+move t2,S')
for op, f in (('ori', 'or'), ('andi', 'and'), ('eori', 'xor')):
    piece(op + '_sr', PACK, imm('w'), clk(4), 'b sr_new', '+%s t2,t0,D' % f)
    piece(op + '_ccr', PACK, imm('w'), clk(4), 'b ccr_new', '+%s t2,t0,D' % f)
piece('from_sr', PACK, 'move S,t0', clk(8), back('w', 'S'))
piece('rte', 'lbu t2,%d(REG)' % (SR + 1), 'lw EA,60(REG)', 'andi t2,t2,0x20', 'beqz t2,step', 'and at,EA,M1', 'bne at,MB,step', 'andi t0,EA,0xffff',
      'addiu at,t0,8', 'srl at,at,16', 'bnez at,step', 'addu t0,t0,RAM', 'lhu t1,2(t0)', 'lhu t2,4(t0)', 'lhu t0,0(t0)', 'sll t1,t1,16', 'or t1,t1,t2',
      'andi t2,t0,0xa000', 'xori t2,t2,0x2000', 'andi at,t1,1', 'or at,at,t2', 'bnez at,step', 'lw t2,@PCB(TAB)', 'andi t0,t0,0x71f', 'ori t0,t0,0x2000',
      'addu t2,t1,t2', 'subu at,t2,BASE', 'sltu at,at,SIZE', 'beqz at,rte_far', '+addiu EA,EA,6', 'move PC,t2', 'sw EA,60(REG)', clk(20), 'b sr_set',
      '+sh t0,%d(REG)' % SR)
piece('rte_far', 'move EA,t1', 'lw M2,@F_WHERE(TAB)', 'b ccall', '+' + then('rte_there'))
piece('rte_there', 'bnez S,rte', '+nop', 'b step', '+nop')

# ---------------------------------------------------------------- a register by itself

piece('moveq', 'sll S,OP,22', 'sra S,S,24', RXA, clk(4), 'b mvdone', '+sw S,0(RX)')
piece('extw', RYA, 'lb S,0(RY)', clk(4), 'b mvdone', '+sh S,0(RY)')
piece('extl', RYA, 'lh S,0(RY)', clk(4), 'b mvdone', '+sw S,0(RY)')
piece('swap', RYA, 'lw S,0(RY)', clk(4), 'srl t0,S,16', 'sll S,S,16', 'or S,S,t0', 'b mvdone', '+sw S,0(RY)')
piece('clrl_r', RYA, 'move S,zero', clk(6), 'b mvdone', '+sw zero,0(RY)')
piece('negl_r', on_dn(sub('l', 'zero', 'S'), 2))
piece('notl_r', on_dn(['nor NZ,S,zero'] + LOGIC, 2))
piece('nop_', 'b next', '+' + clk(4))
for s in 'as':
    piece('quick_a' + s, 'srl D,OP,11', 'addiu D,D,-1', 'andi D,D,7', 'addiu D,D,1', RYA, 'lw S,32(RY)', clk(8), '%s S,S,D' % ('addu' if s == 'a' else 'subu'),
          'b next', '+sw S,32(RY)')
def exg(a, b):
    return RXA + RYA + ['lw t0,%d(RX)' % a, 'lw t1,%d(RY)' % b, clk(6), 'sw t0,%d(RY)' % b, 'b next', '+sw t1,%d(RX)' % a]
def sticky():                           # Z stays 0 if it was: t2 is NZ from before
    return ['sltu t2,zero,t2', 'movz NZ,t2,NZ']
piece('addxl_r', RXA, RYA, 'lw D,0(RX)', 'lw S,0(RY)', clk(8), 'move t2,NZ', 'addu t0,D,S', 'sltu CF,t0,S', 'addu NZ,t0,XF', 'sltu at,NZ,XF', 'or CF,CF,at',
      'sw NZ,0(RX)', 'xor t0,NZ,D', 'xor t1,NZ,S', 'and t0,t0,t1', 'xor LT,t0,NZ', 'move XF,CF', sticky(), 'b next')
piece('subxl_r', RXA, RYA, 'lw D,0(RX)', 'lw S,0(RY)', clk(8), 'move t2,NZ', 'subu t0,D,S', 'sltu CF,D,S', 'sltu at,t0,XF', 'subu NZ,t0,XF', 'or CF,CF,at',
      'sw NZ,0(RX)', 'xor t0,NZ,D', 'xor t1,S,D', 'and t0,t0,t1', 'xor LT,t0,NZ', 'move XF,CF', sticky(), 'b next')
for sz in 'wb':
    m = '0xffff' if sz == 'w' else '0xff'
    for op, f in (('addx', 'addu'), ('subx', 'subu')):
        piece('%s%s_r' % (op, sz), RXA, RYA, '%s D,0(RX)' % LD[sz], '%s S,0(RY)' % LD[sz], clk(4), 'move t2,NZ', '%s LT,D,S' % f, '%s LT,LT,XF' % f,
              'andi D,D,' + m, 'andi S,S,' + m, '%s D,D,S' % f, '%s D,D,XF' % f, 'srl CF,D,%d' % (32 - TOP[sz]), 'andi CF,CF,1',
              'sll NZ,LT,%d' % TOP[sz], '%s LT,0(RX)' % ST[sz], 'move XF,CF', sticky(), 'b next')

# ---------------------------------------------------------------- shifts: D is the count, 1 to 31

def shift(k, sz):
    top, bits = TOP.get(sz, 0), 8 * BYTES[sz]
    get_ = ['andi HA,OP,0x1c', 'addu HA,HA,REG', '%s S,0(HA)' % (LD[sz] if k in ('asl', 'asr') or sz == 'l' else LD[sz] + 'u')]
    time = ['sll t0,D,4', 'sll t1,D,1', 'subu t0,t0,t1', 'subu CY,CY,t0', clk(8 if sz == 'l' else 6)]
    if k in ('lsr', 'asr'):
        s = 'srlv' if k == 'lsr' else 'srav'
        o = ['addiu t0,D,-1', '%s t0,S,t0' % s, 'andi CF,t0,1', 'move XF,CF', ('srl' if k == 'lsr' else 'sra') + ' LT,t0,1', '%s LT,0(HA)' % ST[sz]]
        return get_ + time + o + ['b next', '+move NZ,LT']      # a zero comes in at the top, or the sign: LT is the number itself
    if k == 'lsl' and sz != 'l':
        return get_ + time + ['sllv t0,S,D', 'srl CF,t0,%d' % bits, 'andi CF,CF,1', 'move XF,CF', '%s t0,0(HA)' % ST[sz], 'sll NZ,t0,%d' % top, 'b next', '+move LT,NZ']
    if k == 'lsl':
        return get_ + time + ['subu t1,zero,D', 'srlv CF,S,t1', 'andi CF,CF,1', 'move XF,CF', 'sllv NZ,S,D', 'sw NZ,0(HA)', 'b next', '+move LT,NZ']
    if k == 'asl' and sz != 'l':
        return get_ + time + ['sllv t0,S,D', 'srl CF,t0,%d' % bits, 'andi CF,CF,1', 'move XF,CF', '%s t0,0(HA)' % ST[sz], 'sll NZ,t0,%d' % top, 'sra t1,NZ,%d' % top,
                              'xor t1,t1,t0', 'sltu t1,zero,t1', 'sll t1,t1,31', 'b next', '+xor LT,NZ,t1']
    if k == 'asl':
        return get_ + time + ['subu t1,zero,D', 'srlv CF,S,t1', 'andi CF,CF,1', 'move XF,CF', 'sllv NZ,S,D', 'sw NZ,0(HA)', 'srav t1,NZ,D', 'xor t1,t1,S',
                              'sltu t1,zero,t1', 'sll t1,t1,31', 'b next', '+xor LT,NZ,t1']
    # rotations, X stays.  Bytes and words: twice the number, one behind the other
    if sz == 'l':
        o = ['subu t1,zero,D', 'sllv t0,S,D' if k == 'rol' else 'srlv t0,S,D', 'srlv t1,S,t1' if k == 'rol' else 'sllv t1,S,t1', 'or NZ,t0,t1', 'sw NZ,0(HA)']
        return get_ + time + o + ['andi CF,NZ,1' if k == 'rol' else 'srl CF,NZ,31', 'b next', '+move LT,NZ']
    o = ['sll t0,S,%d' % bits, 'or S,S,t0'] + (['sll t0,S,16', 'or S,S,t0'] if sz == 'b' else []) + \
        (['subu t1,zero,D', 'andi t1,t1,%d' % (bits - 1)] if k == 'rol' else ['andi t1,D,%d' % (bits - 1)]) + ['srlv t0,S,t1', '%s t0,0(HA)' % ST[sz], 'sll NZ,t0,%d' % top]
    return get_ + time + o + ['andi CF,t0,1' if k == 'rol' else 'srl CF,NZ,31', 'b next', '+move LT,NZ']
for k in ('lsr', 'lsl', 'asr', 'asl', 'rol', 'ror'):
    for sz in 'wlb':
        piece('i%s%s' % (k, sz), 'srl D,OP,11', 'addiu D,D,-1', 'andi D,D,7', 'addiu D,D,1', 's%s%s:' % (k, sz), shift(k, sz))
        # by a register: 0 changes only the flags, and many go to C.  ASL looks at what falls out: it must fit into 32 bits
        most = {'asl': {'b': 24, 'w': 16, 'l': 32}[sz]}.get(k, 32)
        piece('r%s%s' % (k, sz), RXA, 'lw D,0(RX)', 'andi D,D,63', 'beqz D,rs0' + sz, 'sltiu at,D,%d' % most, 'bnez at,s%s%s' % (k, sz), '+nop', 'b step', '+nop')
for sz in 'wbl':
    piece('rs0' + sz, RYA, '%s S,0(RY)' % LD[sz], 'b mvdone', '+' + clk(8 if sz == 'l' else 6))
for k in 'lr':                          # ROXL and ROXR by 1: the usual ones
    for sz in 'wbl':
        bits = 8 * BYTES[sz]
        g = ['andi HA,OP,0x1c', 'addu HA,HA,REG', '%s S,0(HA)' % (LD[sz] if sz == 'l' else LD[sz] + 'u'), clk(10 if sz == 'l' else 8)]
        if k == 'l':
            o = ['srl CF,S,%d' % (bits - 1), 'sll S,S,1', 'or S,S,XF']
        else:
            o = ['andi CF,S,1', 'srl S,S,1', 'sll t0,XF,%d' % (bits - 1), 'or S,S,t0']
        piece('rox%s1%s' % (k, sz), g, o, '%s S,0(HA)' % ST[sz], 'sll NZ,S,%d' % (32 - bits) if sz != 'l' else 'move NZ,S', 'move LT,NZ', 'move XF,CF', 'b next')

# ---------------------------------------------------------------- multiplication and division

BITS = ['srl t1,t0,1', 'andi t1,t1,0x5555', 'subu t0,t0,t1', 'andi t1,t0,0x3333', 'srl t0,t0,2', 'andi t0,t0,0x3333', 'addu t0,t0,t1', 'srl t1,t0,4',
        'addu t0,t0,t1', 'andi t0,t0,0x0f0f', 'srl t1,t0,8', 'addu t0,t0,t1', 'andi t0,t0,31']     # how many of the 16 bits of t0 are set
TWICE = ['sll t1,t0,4', 'sll t0,t0,1', 'subu t1,t1,t0', 'subu CY,CY,t1']                            # 2 clocks for each
piece('mulu', RXA, 'lhu D,0(RX)', 'andi t0,S,0xffff', 'mult D,t0', BITS, TWICE, clk(38), 'mflo S', 'b mvdone', '+sw S,0(RX)')
piece('muls', RXA, 'lh D,0(RX)', 'sll t0,S,1', 'mult D,S', 'xor t0,t0,S', 'andi t0,t0,0xffff', BITS, TWICE, clk(38), 'mflo S', 'b mvdone', '+sw S,0(RX)')
piece('div_over', 'b next', '+nop')
l, l1, l2, l3 = label(), label(), label(), label()
piece('divu', 'andi S,S,0xffff', 'beqz S,div_0', '+nop', RXA, 'lw D,0(RX)', 'move CF,zero', 'srl t0,D,16', 'sltu at,t0,S', 'beqz at,' + l, '+nop',
      'divu zero,D,S', 'sll S,S,16', 'li t1,15', clk(76),
      l1 + ':', 'srl t2,D,31', 'bnez t2,' + l2, '+sll D,D,1', clk(2), 'sltu at,D,S', 'beqz at,' + l2, '+nop', 'b ' + l3, '+' + clk(2),
      l2 + ':', 'subu D,D,S', l3 + ':', 'addiu t1,t1,-1', 'bnez t1,' + l1, '+nop',
      'mflo t0', 'mfhi t1', 'sll S,t0,16', 'sll t1,t1,16', 'andi t0,t0,0xffff', 'or t0,t0,t1', 'b mvdone', '+sw t0,0(RX)',
      l + ':', 'li NZ,-1', 'move LT,zero', 'b next', '+' + clk(10))
l, l1, l2, l3 = label(), label(), label(), label()
piece('divs', 'beqz S,div_0', '+nop', RXA, 'lw D,0(RX)', 'move CF,zero', 'sra RY,D,31', 'sra HA,S,31', 'xor D,D,RY', 'subu D,D,RY', 'xor S,S,HA', 'subu S,S,HA',
      'srl t0,D,16', 'sltu at,t0,S', 'beqz at,' + l, '+nop', 'divu zero,D,S', clk(120), 'andi t1,HA,14', 'subu CY,CY,t1', 'beqz RY,' + l1, '+nop',
      clk(6), 'andi t1,HA,28', 'addu CY,CY,t1',         # a negative divisor: 2 more, or with a negative dividend 2 less, so it gives back 4
      l1 + ':', 'mflo EA', 'nor t0,EA,zero', 'andi t0,t0,0xfffe', BITS, TWICE, 'mfhi t2',
      'xor t0,RY,HA', 'ori t1,zero,0x7fff', 'subu t1,t1,t0', 'sltu at,t1,EA', 'bnez at,' + l2, '+nop',
      'xor S,EA,t0', 'subu S,S,t0', 'xor t2,t2,RY', 'subu t2,t2,RY', 'andi t0,S,0xffff', 'sll S,S,16', 'sll t2,t2,16', 'or t0,t0,t2', 'b mvdone', '+sw t0,0(RX)',
      l + ':', clk(16), 'andi t1,RY,14', 'subu CY,CY,t1', l2 + ':', 'li NZ,-1', 'b next', '+move LT,zero')
piece('div_0', 'sw OP,@OP(TAB)', 'li t0,%d' % 3, 'b leave', '+sw t0,@TODO(TAB)')

# ---------------------------------------------------------------- MOVEM: D is the mask, EA the first address

def movem():
    P, V, W = 'RX', 'S', 't1'
    for sz in 'lw':
        n, l0, l1 = BYTES[sz], label(), label()
        one = ['lw %s,0(RX)' % V] + (['srl t1,S,16', 'addiu HA,HA,-4', 'sh t1,0(HA)', 'sh S,2(HA)'] if sz == 'l' else ['addiu HA,HA,-2', 'sh S,0(HA)'])
        piece('movem%s_pd' % sz, 'lhu D,0(PC)', RYA, 'lw EA,32(RY)', 'addiu t1,EA,-2', 'and at,t1,M1', 'bne at,M2,step', '+andi t0,t1,0xffff', 'sltiu at,t0,64', 'bnez at,step',
              '+addu HA,t0,RAM', 'addiu HA,HA,2', 'addu EA,EA,RAM', 'subu EA,EA,HA', 'addiu RX,REG,60', clk(8), 'beqz D,' + l1, '+addiu PC,PC,2',
              l0 + ':', 'andi at,D,1', 'beqz at,1f', '+srl D,D,1', one, clk(2 * n), '1:', 'bnez D,' + l0, '+addiu RX,RX,-4',
              l1 + ':', 'addu EA,EA,HA', 'subu EA,EA,RAM', 'b next', '+sw EA,32(RY)')
        l0 = label()
        one = ['lw S,0(RX)'] + (['srl t1,S,16', 'sh t1,0(HA)', 'sh S,2(HA)', 'addiu HA,HA,4'] if sz == 'l' else ['sh S,0(HA)', 'addiu HA,HA,2'])
        piece('movem%s_st' % sz, 'and at,EA,M1', 'bne at,M2,undo', '+andi t0,EA,0xffff', 'addiu at,t0,64', 'srl at,at,16', 'bnez at,undo', '+addu HA,t0,RAM', 'addiu RX,REG,0',
              clk(8), 'beqz D,next', '+nop', l0 + ':', 'andi at,D,1', 'beqz at,1f', '+srl D,D,1', one, clk(2 * n), '1:', 'bnez D,' + l0, '+addiu RX,RX,4', 'b next', '+nop')
        l0, l1, l2, l3 = label(), label(), label(), label()
        one = ['lhu S,0(HA)', 'lhu t1,2(HA)', 'addiu HA,HA,4', 'sll S,S,16', 'or S,S,t1', 'sw S,0(RX)'] if sz == 'l' else ['lh S,0(HA)', 'addiu HA,HA,2', 'sw S,0(RX)']
        piece('movem%s_ld' % sz, 'andi t2,OP,0xe0', 'xori t2,t2,0x60', 'and at,EA,M1', 'bne at,MB,' + l3, '+andi t0,EA,0xffff', 'addiu at,t0,64', 'srl at,at,16',
              'bnez at,undo', '+addu HA,t0,RAM', l2 + ':', 'addiu RX,REG,0', 'subu EA,EA,HA', clk(12), 'beqz D,' + l1, '+nop',
              l0 + ':', 'andi at,D,1', 'beqz at,1f', '+srl D,D,1', one, clk(2 * n), '1:', 'bnez D,' + l0, '+addiu RX,RX,4',
              l1 + ':', 'bnez t2,next', '+addu EA,EA,HA', 'andi RY,OP,0x1c', 'addu RY,RY,REG', 'b next', '+sw EA,32(RY)',
              l3 + ':', 'andi at,EA,1', 'bnez at,undo', 'sll t1,EA,8', 'addiu at,t1,66*128', 'addiu at,at,66*128', 'lw t0,@PLAIN(TAB)', 'sltu at,at,t0', 'beqz at,undo', '+srl t1,t1,8',
              'lw t0,@ROM(TAB)', 'b ' + l2, '+addu HA,t1,t0')
movem()

# ---------------------------------------------------------------- what comes between, and the way out

piece('event', 'lw t0,@LINES(TAB)', 'lw t1,@NET(TAB)', 'blez t0,leave', '+addiu t0,t0,-1', 'subu t2,PC,BASE', 'sltu t2,t2,SIZE', 'beqz t0,event_last', '+sw t0,@LINES(TAB)',
      'event_2:', 'beqz t2,leave', '+addu CY,CY,t1', 'lw t1,@SEEN(TAB)', 'lw t2,@KNOWN(TAB)', 'subu t1,PC,t1', 'addiu t1,t1,16', 'sltiu t1,t1,33', 'bnez t1,again',
      '+sw PC,@SEEN(TAB)', 'subu t2,PC,t2', 'addiu t2,t2,16', 'sltiu t2,t2,33', 'beqz t2,next2', '+nop')
piece('again', 'srl t1,PC,2', 'andi t1,t1,0x7c', 'addu t1,t1,TAB', 'lw t1,@BAD(t1)', 'srl t2,PC,4', 'beq t1,t2,next2', '+li t0,2', 'b leave', '+sw t0,@TODO(TAB)')
# if the end is behind this line already, C has to see the line itself
piece('event_last', 'lw t1,@LAST(TAB)', 'addu at,CY,t1', 'bgtz at,event_2', '+li t0,1', 'b leave', '+sw t0,@LINES(TAB)')
piece('undo', 'lw M2,@F_UNDO(TAB)', 'b ccall', '+nop')      # it sets TODO
piece('step', 'addiu PC,PC,-2', 'li t0,1', 'sw t0,@TODO(TAB)')     # runs on
piece('leave', PACK, 'sh t0,%d(REG)' % SR, 'lw t1,@PCB(TAB)', 'lhu t0,0(PC)', 'lhu t2,2(PC)', 'subu t1,PC,t1', 'sw t1,%d(REG)' % PCO, 'sh t0,%d(REG)' % NEXT,
      'sh t2,%d(REG)' % (NEXT + 2), 'sw CY,@CY(TAB)', 'lw RA,60(sp)', ['lw %s,%d(sp)' % (r, 20 + 4 * i) for i, r in
      enumerate(('PC', 'CY', 'REG', 'TAB', 'NZ', 'LT', 'CF', 'XF', 'CODE'))], 'jr RA', '+addiu sp,sp,64')
piece('cpu_mips_run', 'addiu sp,sp,-64', 'sw RA,60(sp)', ['sw %s,%d(sp)' % (r, 20 + 4 * i) for i, r in
      enumerate(('PC', 'CY', 'REG', 'TAB', 'NZ', 'LT', 'CF', 'XF', 'CODE'))], 'move TAB,EA', 'bal 1f', '+lw REG,@REGS(TAB)', '1:', 'addiu CODE,RA,code_base-1b',
      'lhu t0,%d(REG)' % SR, 'lw PC,%d(REG)' % PCO, 'lw t2,@PCB(TAB)', 'lw CY,@CY(TAB)', 'addu PC,PC,t2', UNPACK, CONST, 'b next2', '+lhu OP,0(PC)')

# ---------------------------------------------------------------- which piece for which word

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
STEP = ['b step', '+nop']

def handler(o):
    g, sz, m, x, y = o >> 12, 'bwl?'[o >> 6 & 3], mode(o), o >> 9 & 7, o & 7
    seven = y == 7 and m in ('pi', 'pd') and sz == 'b'
    reg = m == 'dr'
    if g == 0:
        if o & 0x100 or x == 4:                                 # bits
            if o & 0x38 == 8 or m not in (VALUE if o >> 6 & 3 == 0 else DATA_ALT) or (x == 4 and not o & 0x100 and m == 'im'):
                return STEP
            seven = y == 7 and m in ('pi', 'pd')
            k = ('btst', 'bchg', 'bclr', 'bset')[o >> 6 & 3]
            if o & 0x100:
                n = RXA + ['lw D,0(RX)']
                if m == 'im':
                    return STEP
            else:
                n = ['lhu D,0(PC)', 'addiu PC,PC,2', clk(4)]
            return n + (['b %s_r' % k] if reg else ['b ' + reader('b', m, seven), '+' + then(k + '_m')])
        if o & 0xbf == 0x3c and x in (0, 1, 5):
            return ['b %s_%s' % ({0: 'ori', 1: 'andi', 5: 'eori'}[x], 'sr' if o & 0x40 else 'ccr'), '+nop']
        if x == 7 or sz == '?' or m not in DATA_ALT:
            return STEP
        op = ('or', 'and', 'sub', 'add', '', 'eor', 'cmp')[x]
        if reg and sz == 'l':
            if op == 'cmp':
                return imm('l') + RYA + ['lw S,0(RY)', 'b cmpl_m', '+' + clk(2)]
            return imm('l') + ['b %sl_r' % op]
        if reg:
            i = imm(sz)[:2]
            return i + dn_as_m(sz, '%s%s_m' % (op, sz), 4 if op == 'cmp' else 0)
        return imm(sz) + ['b ' + reader(sz, m, seven), '+' + then('%s%s_m' % (op, sz))]
    if g < 4:                                                   # MOVE
        sz = {1: 'b', 3: 'w', 2: 'l'}[g]
        seven = y == 7 and m in ('pi', 'pd') and sz == 'b'
        d = mode((o >> 6 & 7) << 3 | x)
        if m not in (VALUE if sz == 'b' else ANY) or d not in (DATA_ALT if sz == 'b' else ALTERABLE):
            return STEP
        if d == 'ar':
            return operand(sz, m, 'mv_ar')
        return operand(sz, m, 'mv%s_%s%s' % (sz, d, '7' if sz == 'b' and x == 7 and d in ('pi', 'pd') else ''), seven)
    if g == 4:
        if o & 0x1c0 == 0x1c0:                                  # LEA
            if m not in CONTROL:
                return STEP
            if m == 'di':
                return ['b lea_di', '+nop']
            return ([clk(2)] if m in ('ix', 'px') else []) + ['b a_' + m, '+' + then('lea')]
        if o & 0x100:
            return STEP
        if x < 4 and sz != '?':
            if x == 0 or m not in DATA_ALT:
                return STEP
            k = ('', 'clr', 'neg', 'not')[x]
            if reg:
                return ['b %sl_r' % k, '+nop'] if sz == 'l' else dn_as_m(sz, '%s%s_m' % (k, sz), -4)
            return operand(sz, m, '%s%s_m' % (k, sz), seven)
        if x == 0:
            return STEP if m not in DATA_ALT else dn_as_m('w', 'from_sr', -2) if reg else operand('w', m, 'from_sr')
        if x == 1:                                              # MOVE from CCR: only from the 68010 on
            return STEP
        if x == 2:
            return STEP if m not in VALUE else operand('w', m, 'mv_ccr')
        if x == 3:
            return STEP if m not in VALUE else operand('w', m, 'mv_sr')
        if x == 4:
            if sz == 'w' and o & 0x38 == 0:
                return ['b swap', '+nop']
            if sz == 'w' and m in CONTROL:
                return ([clk(2)] if m in ('ix', 'px') else []) + ['b a_' + m, '+' + then('pea')]
            if sz in 'l?' and o & 0x38 == 0:
                return ['b ' + ('extw' if sz == 'l' else 'extl'), '+nop']
            if sz in 'l?':
                s = 'w' if sz == 'l' else 'l'
                if m == 'pd':
                    return ['b movem%s_pd' % s, '+nop']
                if m in CONTROL & ALTERABLE:
                    return ['lhu D,0(PC)', 'addiu PC,PC,2', 'b a_' + m, '+' + then('movem%s_st' % s)]
            return STEP
        if x == 5:
            if sz == '?':
                return STEP
            return operand(sz, m, 'tst', seven) if m in DATA_ALT else STEP
        if x == 6:
            s = 'w' if sz == 'l' else 'l'
            if sz not in 'l?' or m not in CONTROL | {'pi'}:
                return STEP
            return ['lhu D,0(PC)', 'addiu PC,PC,2', 'b a_' + ('ai' if m == 'pi' else m), '+' + then('movem%s_ld' % s)]
        if sz in 'l?':                                          # JSR JMP
            if m not in CONTROL:
                return STEP
            c = {'ai': 8, 'di': 6, 'ix': 8, 'aw': 6, 'al': 4, 'pc': 6, 'px': 8}[m]
            return [clk(c + (8 if sz == 'l' else 0)), 'b a_' + m, '+' + then('jsr' if sz == 'l' else 'jmp')]
        if o & 0xfff8 == 0x4e50 and y != 7:                     # LINK
            return ['b link', '+nop']
        if o & 0xfff8 == 0x4e58 and y != 7:
            return ['b unlk', '+nop']
        return {0x4e71: ['b next', '+' + clk(4)], 0x4e73: ['b rte', '+nop'], 0x4e75: ['b rts', '+nop']}.get(o, STEP)
    if g == 5:
        c = COND[o >> 8 & 15]
        if sz == '?':
            if o & 0x38 == 8:
                return dbcc(c)
            if m not in DATA_ALT:
                return STEP
            seven = y == 7 and m in ('pi', 'pd')
            if reg:
                return ['b s%s_r' % c, '+nop']
            return ['b ' + reader('b', m, seven), '+' + then('s%s_m' % c)]
        k = 's' if o & 0x100 else 'a'
        if m not in (DATA_ALT if sz == 'b' else ALTERABLE):
            return STEP
        if m == 'ar':
            return ['b quick_a' + k, '+nop']
        if reg:
            return ['b quickl_r' + k, '+nop'] if sz == 'l' else dn_as_m(sz, 'quick%s_%s' % (sz, k))
        return operand(sz, m, 'quick%s_%s' % (sz, k), seven)
    if g == 6:
        c, w = o >> 8 & 15, not o & 255
        if o & 1:
            return STEP
        return ['b bsr_' + 'bw'[w], '+nop'] if c == 1 else bcc(COND[c], w)
    if g == 7:
        return STEP if o & 0x100 else ['b moveq', '+nop']
    if g in (10, 15):
        return STEP
    if g == 14:
        if sz == '?':
            return STEP
        k = ('as', 'ls', 'rox', 'ro')[o >> 3 & 3] + 'rl'[o >> 8 & 1]
        if k[:3] == 'rox':
            return ['b %s1%s' % (k, sz), '+nop'] if not o & 0x20 and x == 1 else STEP
        return ['b %s%s%s' % ('r' if o & 0x20 else 'i', k, sz), '+nop']
    if sz == '?' and g in (8, 12):
        if m not in VALUE:
            return STEP
        return operand('w', m, {8: 'div', 12: 'mul'}[g] + 'us'[o >> 8 & 1])
    op = {8: 'or', 9: 'sub', 11: 'cmp', 12: 'and', 13: 'add'}[g]
    if sz == '?':
        sz = 'wl'[o >> 8 & 1]
        if op == 'cmp':
            return operand(sz, m, 'cmpa') if m in ANY else STEP
        return operand(sz, m, op + ('aw' if sz == 'w' else 'a'), False, 2 if sz == 'l' and m in ('dr', 'ar', 'im') else 0) if m in ANY else STEP
    if o & 0x100:
        if g == 11:
            if o & 0x38 == 8:
                return ['b cmpm' + sz, '+nop'] if sz != 'b' or 7 not in (x, y) else STEP
            if reg:
                return ['b eorl_rn', '+nop'] if sz == 'l' else dn_as_m(sz, 'eor%s_n' % sz)
            return operand(sz, m, 'eor%s_n' % sz, seven) if m in MEM_ALT else STEP
        if o & 0x38 < 16:
            if g in (9, 13):
                return STEP if o & 8 else ['b %sx%s_r' % (op, sz), '+nop']
            if g == 12 and sz != 'b':
                k = {0x140: (0, 0), 0x148: (32, 32), 0x188: (0, 32)}.get(o & 0x1f8)
                return ['b exg%d%d' % k, '+nop'] if k else STEP
            return STEP
        return operand(sz, m, '%s%s_n' % (op, sz), seven) if m in MEM_ALT else STEP
    if m not in (VALUE if sz == 'b' or g in (8, 12) else ANY):
        return STEP
    return operand(sz, m, '%s%s_d' % (op, sz), seven, 2 if sz == 'l' and op != 'cmp' and m in ('dr', 'ar', 'im') else 0)

for c in COND:
    piece('s%s_r' % c, scc(c, False))
    piece('s%s_m' % c, scc(c, True))
piece('bsr_w', bsr(True))
piece('bsr_b', bsr(False))
for a, b in ((0, 0), (32, 32), (0, 32)):
    piece('exg%d%d' % (a, b), exg(a, b))
piece('link', RYA, 'lw D,32(RY)', 'lh S,0(PC)', sp_down('step'), 'sw t1,32(RY)', 'addu S,S,t1', 'srl t1,D,16', 'sh t1,0(t2)', 'sh D,2(t2)', 'sw S,60(REG)', 'addiu PC,PC,2',
      'b next', '+' + clk(16))
piece('unlk', RYA, 'lw EA,32(RY)', 'and at,EA,M1', 'bne at,MB,step', '+andi t0,EA,0xffff', 'beq t0,M3,step', '+addu t0,t0,RAM', get('l', 't0', t='t1'), 'addiu EA,EA,4',
      'sw EA,60(REG)', 'sw S,32(RY)', 'b next', '+' + clk(12))
for sz in 'wbl':                        # CMPM: two times (An)+; both must be even before the first one goes on
    n, c = BYTES[sz], 8 if sz == 'l' else 4
    piece('cmpm' + sz, 'bne M2,MB,step', '+nop', RYA, RXA, 'lw EA,32(RY)', [] if sz == 'b' else ['lw t1,32(RX)', 'or at,EA,t1', 'andi at,at,1', 'bnez at,step'], 'addiu t0,EA,%d' % n, 'sw t0,32(RY)', clk(c), then('cmpm%s_2' % sz),
          fast(sz, 'r%s_x' % sz, 'HA'), get(sz, 'HA'), 'cmpm%s_2:' % sz, 'move D,S', RXA, 'lw EA,32(RX)', 'addiu t0,EA,%d' % n, 'sw t0,32(RX)', clk(c), then('cmp%s_m' % sz),
          fast(sz, 'r%s_x' % sz, 'HA'), get(sz, 'HA'), 'b cmp%s_m' % sz)

# ---------------------------------------------------------------- the file

def main():
    table, stubs, seen = [], {}, {}
    for o in range(65536):
        key = '\n'.join(handler(o))
        if key not in seen:
            h = key.split('\n')
            if len(h) == 2 and h[0].startswith('b ') and h[1] == '+nop':        # the piece itself
                seen[key] = h[0][2:]
            else:
                seen[key] = 'h%04x' % o
                stubs[seen[key]] = h
        table.append(seen[key])
    out = ['/* made by cpu_mips.py */', '/*' + USE + '*/', '\t.set noreorder', '\t.set noat', '\t.set nomacro', '\t.text', '\t.p2align 4', '\t.globl cpu_mips_run', '\t.globl cpu_mips_code',
           '\t.type cpu_mips_run,@function', '\t.ent cpu_mips_run']
    names_ = list(ORDER)
    half = len(names_) // 2
    text_ = {n: code(PIECES[n]) for n in names_}
    text_.update({n: code(s) for n, s in stubs.items()})
    li = lambda s: s.replace('li ', 'addiu ').replace(',', ',zero,', 1) if s.startswith('li ') else s
    for i, n in enumerate(names_ + list(stubs)):
        if i == half:
            out += ['cpu_mips_code:', 'code_base:']
        out.append(n + ':')
        out += [s if s.endswith(':') else text(li(s)) for s in text_[n]]
    out += ['\t.end cpu_mips_run', '\t.data', '\t.p2align 4', '\t.globl cpu_mips', 'cpu_mips:', '\t.space %d' % TABLE]
    for i in range(0, 65536, 8):
        out.append('\t.word\t' + ', '.join(n + '-code_base' for n in table[i:i + 8]))
    out.append('\t.section .note.GNU-stack,"",@progbits')
    print('\n'.join(out))
    with open(sys.argv[1], 'w') as f:
        f.write('/* made by cpu_mips.py */\nstruct cpu_mips {\n\tuint32_t %s;\n\tuint32_t map[32], bad[32];\n\tuint32_t table[65536];\n};\n' % ', '.join(VARS))
    size = lambda n: 4 * sum(not s.endswith(':') for s in text_[n])
    print('%d bodies %d bytes, %d pieces for words %d bytes' % (len(names_), sum(map(size, names_)), len(stubs), sum(map(size, stubs))), file=sys.stderr)
main()
