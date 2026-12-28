# SPDX-License-Identifier: MIT
"""asm65816.py -- the MIPS32r1 back end of gen_65816.py (-DCPU_GEN_ASM).

gen_65816.py turns every opcode function of Snes9x 2005's cpuops.c into a C
handler body (helpers and macros inlined, CPU.PC / CPU.Cycles / OpAddress as
locals, the bus accesses as RD8 / RD16 / WR8 / WR16, ...).  The C twin
(cpu_gen.c) compiles those bodies with gcc.  This module compiles the SAME
bodies, from the same five SOpcodes tables, into one MIPS32r1 function
(gen_asm_run) and its C glue, written to source/cpu_gen_asm.c (a top-level
__asm__ block, so the core's Makefile needs no rule for .S files).

The compiler accepts the C subset the bodies use (declarations, assignments,
compound assignments, ++/--, if/else, switch, ?:, casts, the usual operators
with C's integer promotions) and checks everything else away (any unknown
construct aborts generation).  Bit-exactness comes from compiling the same
statements in the same order with C's semantics; the bus accesses, the cycle
additions and the deadline logic are the C twin's macros re-expressed in asm.

Register map (callee-saved, live in all handler code):
    s0  pc (host pointer; a compile-time "pending" offset pcd is added lazily)
    s1  cyc - gen_asm.dl  (negative: keep dispatching; the deadline test is
        one bgez)
    s2  pcb (CPU.PCBase)        s3  current dispatch table (gen_asm_jt[k])
    s4  ms  (CPU.MemSpeed)      s5  &Memory + MEM_BIAS
    s6  &ICPU                   s7  &CPU            s8 &OpenBus
    gp  the GOT pointer (reloaded from 16(sp) after every call)
    at, t9  scratch of the fixed sequences; t0-t8, v0, v1, a0-a3: the
        expression / local-variable pool (saved around calls in the cold
        stubs; a torture build trashes them, gp and at in every call).
The 65816 registers, flags and the rest of CPU / ICPU stay in memory, where
the rest of Snes9x reads them; ICPU fields loaded in a handler are cached in
pool registers (write-through) until a store that overlaps them.

Layout: the shared code (entry, deadline / APU / full between-instruction
paths, trace trampolines) first, then the handlers, each followed by its own
cold area (slow bus paths through getset.c, unlikely blocks such as decimal
mode, the branch to the shared "next" path).  Every handler ends with its own
copy of the fetch / dispatch.  Dispatch: absolute handler addresses in
gen_asm_jt (bss), filled at the first call from label offsets (no text or
data relocations).
"""
import re

# round 4 pass 2 (SHARED_MEM): $a0 / $v0 / $v1 are the shared memory
# routines' argument, value and temporary, $a3 is the SPC700 catch-up ring
# pointer (was $ra, which is now the routines' link register); the
# expression pool keeps the other eleven.  FULLPOOL: what the trace
# trampoline preserves (every register a handler may hold a value in).
FULLPOOL = ['$t0', '$t1', '$t2', '$t3', '$t4', '$t5', '$t6', '$t7', '$t8', '$v0', '$v1', '$a0', '$a1', '$a2', '$a3']
SHARED_MEM = True
POOL = ['$t0', '$t1', '$t2', '$t3', '$t4', '$t5', '$t6', '$t7', '$t8', '$a1', '$a2'] if SHARED_MEM else list(FULLPOOL)
POOLSET = set(POOL)
INLINE_POOL = [r for r in FULLPOOL if r != '$a3'] if SHARED_MEM else list(FULLPOOL)
RING = '$a3' if SHARED_MEM else '$ra'
MEMR = '.Lga_m@'      # per-chunk shared memory routines: MEMR + rd8w, rd8g, ...

# round 5 (speculative, TWO_LEVEL): opcode -> shared addressing routine ->
# shared operation routine.  An opcode function whose body is "{ block that
# computes OpAddress } rest" and whose rest is shared with another opcode is
# compiled as two routines: the addressing block once per distinct block
# (GA_A<n>, entered from the dispatch with $a2 = the opcode's table entry,
# leaves OpAddress in $t0, pc advanced past the operands, and jumps through
# the entry's second word), the rest once per distinct rest (GA_B<n>, entered
# with OpAddress in $t0 and the pending pc offset 0).  Same statements in the
# same order as the one-level handler.  The table entry of an opcode names
# both routines (or the one-level handler and 0).  TWO_PACKED (the measured
# form): 4 bytes per opcode, two signed 16-bit offsets from the row; the six
# rows (gen_asm_tabs) lie in .text.gen_asm_run between the hot and the cold
# code, so there is no fill at run time and the table's D-cache footprint is
# the one-level core's.  The tail costs one instruction more (addu), the
# addressing routine's exit three (lh, addu, jr).  The dispatches' "next"
# stubs are shared (.Lga_nx0..4).  Checks: test/cpugen.sh (ASM=1, torture),
# test/dispcheck2.py, TWO_MUTATIONS.  Off: the round-4 one-level core.
TWO_LEVEL = False
TAIL_HALF = 0         # (mutation two_tail: 2)
TWO_PACKED = True     # TWO_LEVEL: 4-byte table entries (two signed 16-bit offsets from the row, rows in .text.gen_asm_run)
NX_MAX = 4            # the largest pending pc offset at a dispatch
ENT = '$a2'           # the table entry pointer, live in addressing routines only
TWO_MIN_SHARE = 2     # an operation routine must serve at least this many opcodes


def canon(x):
    """repr of an AST with the expander's numbered temporaries renamed in order of appearance."""
    m = {}

    def f(mo):
        k = mo.group(0)
        if k not in m:
            m[k] = "'%s_#%d'" % (mo.group(1), len(m))
        return m[k]
    return re.sub(r"'([A-Za-z]\w*?)_(\d+)'", f, repr(x))


def split2(stmts):
    """-> (addressing block, [rest]) when the body starts with a block that assigns OpAddress."""
    if len(stmts) == 1 and stmts[0][0] == 'block':
        stmts = stmts[0][1]
    if len(stmts) >= 2 and stmts[0][0] == 'block' and "'OpAddress'" in repr(stmts[0]):
        return stmts[0], list(stmts[1:])
    return None

# ---------------------------------------------------------------- layout facts
# (mipsel o32, checked by _Static_assert in the C glue: a different layout
# fails the build instead of miscompiling)
MEM_BIAS = 20516                      # s5 = &Memory + MEM_BIAS
# round 4 (patch 0017): FrogMapPad1 (4 KiB) between Map and WriteMap (D-cache sets)
MEM = {'Map': 36, 'WriteMap': 20516, 'MemorySpeed': 36900, 'BlockIsRAM': 40996}
MAP_LAST = 18
FIELDS = {}   # C name -> (base reg, offset, type, assert-expression)


def _fields(prefix, base, struct, items):
    for name, off, ty, cexpr in items:
        FIELDS[prefix + name] = (base, off, ty, (struct, cexpr))


_fields('ICPU.', '$s6', 'SICPU', [
    ('S9xOpcodes', 4, 'ptr', 'S9xOpcodes'),
    ('Registers.PB', 8, 'u8', 'Registers.PB'), ('Registers.DB', 9, 'u8', 'Registers.DB'),
    ('Registers.P.W', 10, 'u16', 'Registers.P.W'), ('Registers.PL', 10, 'u8', 'Registers.PL'),
    ('Registers.PH', 11, 'u8', 'Registers.PH'),
    ('Registers.A.W', 12, 'u16', 'Registers.A.W'), ('Registers.AL', 12, 'u8', 'Registers.AL'),
    ('Registers.AH', 13, 'u8', 'Registers.AH'),
    ('Registers.D.W', 14, 'u16', 'Registers.D.W'), ('Registers.DL', 14, 'u8', 'Registers.DL'),
    ('Registers.DH', 15, 'u8', 'Registers.DH'),
    ('Registers.S.W', 16, 'u16', 'Registers.S.W'), ('Registers.SL', 16, 'u8', 'Registers.SL'),
    ('Registers.SH', 17, 'u8', 'Registers.SH'),
    ('Registers.X.W', 18, 'u16', 'Registers.X.W'), ('Registers.XL', 18, 'u8', 'Registers.XL'),
    ('Registers.XH', 19, 'u8', 'Registers.XH'),
    ('Registers.Y.W', 20, 'u16', 'Registers.Y.W'), ('Registers.YL', 20, 'u8', 'Registers.YL'),
    ('Registers.YH', 21, 'u8', 'Registers.YH'),
    ('Registers.PC', 22, 'u16', 'Registers.PC'),
    ('_Carry', 24, 'u8', '_Carry'), ('_Zero', 25, 'u8', '_Zero'),
    ('_Negative', 26, 'u8', '_Negative'), ('_Overflow', 27, 'u8', '_Overflow'),
    ('ShiftedPB', 32, 'u32', 'ShiftedPB'), ('ShiftedDB', 36, 'u32', 'ShiftedDB'),
])
_fields('CPU.', '$s7', 'SCPUState', [
    ('Flags', 0, 'u32', 'Flags'), ('BranchSkip', 4, 'bool', 'BranchSkip'),
    ('WaitingForInterrupt', 7, 'bool', 'WaitingForInterrupt'),
    ('PC', 12, 'ptr', 'PC'), ('PCBase', 16, 'ptr', 'PCBase'),
    ('PCAtOpcodeStart', 20, 'ptr', 'PCAtOpcodeStart'), ('WaitAddress', 24, 'ptr', 'WaitAddress'),
    ('WaitCounter', 28, 'u32', 'WaitCounter'), ('Cycles', 32, 's32', 'Cycles'),
    ('NextEvent', 36, 's32', 'NextEvent'), ('MemSpeed', 44, 's32', 'MemSpeed'),
    ('MemSpeedx2', 48, 's32', 'MemSpeedx2'), ('IRQCycleCount', 76, 'u32', 'IRQCycleCount'),
])
FIELDS['OpenBus'] = ('$fp', 0, 'u8', None)
ICPU_RP = 0      # offsetof(SICPU, UNUSED1): -DSPC_CATCHUP's ring pointer
GOTFIELDS = {'IAPU.APUExecuting': ('IAPU', 20, 'bool', ('SIAPU', 'APUExecuting'))}
SA1F = {'Executing': 24, 'WaitCounter': 52, 'WaitByteAddress1': 56, 'WaitByteAddress2': 60}
OFF_ICPU_OPCODES = 4
OFF_CPU = {k: v[1] for k, v in FIELDS.items() if k.startswith('CPU.')}
CONSTS = {'NULL': 0, 'true': 1, 'false': 0, 'IRQ_PENDING_FLAG': 2048, 'NMI_FLAG': 128}
CONST_CHECK = ['IRQ_PENDING_FLAG', 'NMI_FLAG']
TYPES = {'uint8_t': 'u8', 'int8_t': 's8', 'uint16_t': 'u16', 'int16_t': 's16', 'uint32_t': 'u32',
         'int32_t': 's32', 'bool': 'bool', 'long': 's32', 'int': 's32', 'unsigned': 'u32'}
WIDTH = {'u8': 8, 's8': 8, 'u16': 16, 's16': 16, 'u32': 32, 's32': 32, 'bool': 1, 'ptr': 32, 'p16': 32}
LOAD = {'u8': 'lbu', 's8': 'lb', 'u16': 'lhu', 's16': 'lh', 'u32': 'lw', 's32': 'lw', 'bool': 'lbu', 'ptr': 'lw'}
STORE = {'u8': 'sb', 's8': 'sb', 'u16': 'sh', 's16': 'sh', 'u32': 'sw', 's32': 'sw', 'bool': 'sb', 'ptr': 'sw'}
SIZE = {'u8': 1, 's8': 1, 'u16': 2, 's16': 2, 'u32': 4, 's32': 4, 'bool': 1, 'ptr': 4}

# Frame of gen_asm_run (bytes from sp).
FR = dict(gp=16, mode=20, shut=24, wbchk=28, next=32, fetch=36, trbus=40, tra=44, trv=48,
          save=52, trsave=116, regs=184, rasave=224, size=232)
# gen_asm (C struct, cpu_gen_asm.c): offsets
GA = dict(dl=0, evdl=4, tbl=8, shut=12, wbchk=16, sa1=20)
ASM_MIN_HI = 0xc000   # lui: -2^30, the asm's "minus infinity" deadline

# Asm-level mutations (the mutation gate of the asm back end): name -> description
ASM_MUTATIONS = {
    'rd_nowait': 'RD8 fast path: the WaitAddress store for RAM blocks dropped',
    'stub_nosave': 'slow bus stubs: the live pool registers are not saved around the call',
    'stub_pcd': 'slow bus stubs: the pending pc offset is ignored when spilling CPU.PC',
    'wr16_split': 'WR16 fast path: the 4 KiB block-crossing test dropped',
    'pcd_entry': 'handlers: the operand bytes are read as if $s0 pointed past the opcode',
    'irq_nocnt': 'masked-IRQ fast path: the IRQCycleCount == 1 test dropped',
    'irq_noflag': 'masked-IRQ fast path: the P.I (CheckFlag(IRQ)) test dropped',
    'irq_noevent': 'masked-IRQ fast path: the Cycles < CPU.NextEvent test dropped',
    'irq_norb': 'masked-IRQ fast path: the spc_rb == deadline test dropped (equivalent: unreachable)',
    'irq_nosa1': 'masked-IRQ fast path: the SA1.Executing test dropped',
    'sa1_noflags': 'SA-1 step fast path: the CPU.Flags == 0 test dropped',
    'sa1_noexec': 'SA-1 step fast path: the SA1.Executing test after the step dropped',
    'sa1_twice': 'SA-1 step fast path: the C path runs the SA-1 step again (first = 0)',
    # round 10, -DWAIT_SKIP only (test/waitskip.sh)
    'ws_iflag': 'WAIT_SKIP: CLI / PLP / RTI / REP do not look at a pending IRQ',
}
# round 5, TWO_LEVEL only (test/asmmut.sh with TWO=1; two_tail is for test/dispcheck2.py:
# the trace build, which the step harness runs, has no shipped tail)
TWO_MUTATIONS = {
    'two_exit': 'addressing routines with operand bytes: the exit advances the pc one byte short',
    'two_bnext': 'tables: one opcode function gets the operation routine of another',
    'two_pcd0': 'operation routines: compiled as if one operand byte were still pending',
    'two_aswap': 'tables: one opcode function gets the same addressing with one pc advance more',
    'two_mswap': 'tables: in the M1X1 row one opcode has the operation routine of its M0X1 entry',
    'two_tail': 'shipped tail: jumps through the second half-word of the table entry',
}


class GenError(Exception):
    pass


def die(msg):
    raise GenError(msg)


# ---------------------------------------------------------------- parser
TOKRX = re.compile(r'\s*(?:(0[xX][0-9a-fA-F]+[uUlL]*|\d+[uUlL]*)|([A-Za-z_]\w*)|'
                   r'(<<=|>>=|\+\+|--|<<|>>|<=|>=|==|!=|&&|\|\||\+=|-=|\*=|&=|\|=|\^=|->|'
                   r'[-+*/%&|^~!<>=?:;,.(){}\[\]]))')


def tokenize(s):
    out, i = [], 0
    s = s.rstrip()
    while i < len(s):
        m = TOKRX.match(s, i)
        if not m or m.end() == i:
            die('cannot tokenize at: ' + s[i:i + 40])
        out.append(m.group(1) or m.group(2) or m.group(3))
        i = m.end()
    return out


BINPREC = {'||': 1, '&&': 2, '|': 3, '^': 4, '&': 5, '==': 6, '!=': 6, '<': 7, '>': 7, '<=': 7,
           '>=': 7, '<<': 8, '>>': 8, '+': 9, '-': 9, '*': 10, '/': 10, '%': 10}
ASSIGNOPS = {'=', '+=', '-=', '*=', '&=', '|=', '^=', '<<=', '>>='}


class Parser:
    def __init__(self, text):
        self.t = tokenize(text)
        self.i = 0

    def peek(self, k=0):
        return self.t[self.i + k] if self.i + k < len(self.t) else None

    def next(self):
        t = self.peek()
        if t is None:
            die('unexpected end')
        self.i += 1
        return t

    def expect(self, s):
        t = self.next()
        if t != s:
            die('expected %s, got %s at %s' % (s, t, ' '.join(self.t[self.i - 5:self.i + 5])))

    def stmts(self):
        out = []
        while self.peek() is not None:
            out.append(self.stmt())
        return out

    def stmt(self):
        t = self.peek()
        if t == '{':
            self.next()
            body = []
            while self.peek() != '}':
                body.append(self.stmt())
            self.next()
            return ('block', body)
        if t == ';':
            self.next()
            return ('empty',)
        if t == 'if':
            self.next()
            self.expect('(')
            c = self.expr()
            self.expect(')')
            th = self.stmt()
            el = None
            if self.peek() == 'else':
                self.next()
                el = self.stmt()
            return ('if', c, th, el)
        if t == 'switch':
            self.next()
            self.expect('(')
            e = self.expr()
            self.expect(')')
            self.expect('{')
            cases = []
            while self.peek() != '}':
                if self.peek() == 'case':
                    self.next()
                    v = self.expr()
                    self.expect(':')
                    if v[0] != 'num':
                        die('non-constant case')
                    cases.append([v[1], []])
                else:
                    if not cases:
                        die('statement before the first case')
                    cases[-1][1].append(self.stmt())
            self.next()
            return ('switch', e, cases)
        if t in TYPES and self.peek(1) not in (')', '*'):
            ty = TYPES[self.next()]
            names = []
            while True:
                n = self.next()
                init = None
                if self.peek() == '=':
                    self.next()
                    init = self.assign()
                names.append((n, init))
                if self.peek() == ',':
                    self.next()
                    continue
                self.expect(';')
                break
            return ('decl', ty, names)
        e = self.expr()
        self.expect(';')
        return ('expr', e)

    def expr(self):
        return self.assign()

    def assign(self):
        lhs = self.cond()
        if self.peek() in ASSIGNOPS:
            op = self.next()
            return ('asg', op, lhs, self.assign())
        return lhs

    def cond(self):
        c = self.binary(1)
        if self.peek() == '?':
            self.next()
            a = self.assign()
            self.expect(':')
            b = self.cond()
            return ('cond', c, a, b)
        return c

    def binary(self, minp):
        lhs = self.unary()
        while True:
            op = self.peek()
            p = BINPREC.get(op)
            if p is None or p < minp:
                return lhs
            self.next()
            lhs = ('bin', op, lhs, self.binary(p + 1))

    def unary(self):
        t = self.peek()
        if t in ('-', '~', '!', '*', '+'):
            self.next()
            return ('un', t, self.unary())
        if t in ('++', '--'):
            self.next()
            return ('pre', t, self.unary())
        if t == '(' and self.peek(1) in TYPES:
            if self.peek(2) == ')':
                self.next()
                ty = TYPES[self.next()]
                self.next()
                return ('cast', ty, self.unary())
            if self.peek(2) == '*' and self.peek(3) == ')':
                self.next()
                ty = TYPES[self.next()]
                self.next()
                self.next()
                if ty != 'u16':
                    die('pointer cast to %s' % ty)
                return ('cast', 'p16', self.unary())
        return self.postfix()

    def postfix(self):
        e = self.primary()
        while True:
            t = self.peek()
            if t in ('++', '--'):
                self.next()
                e = ('post', t, e)
            elif t == '[':
                self.next()
                i = self.expr()
                self.expect(']')
                e = ('index', e, i)
            else:
                return e

    def primary(self):
        t = self.next()
        if t == '(':
            e = self.expr()
            self.expect(')')
            return e
        if t[0].isdigit():
            return ('num', int(t.rstrip('uUlL'), 0))
        if re.match(r'[A-Za-z_]', t):
            if self.peek() == '(':
                self.next()
                args = []
                if self.peek() != ')':
                    while True:
                        args.append(self.assign())
                        if self.peek() == ',':
                            self.next()
                            continue
                        break
                self.expect(')')
                return ('call', t, args)
            name = t
            while self.peek() == '.':
                self.next()
                name += '.' + self.next()
            return ('var', name)
        die('unexpected token ' + t)


# ---------------------------------------------------------------- values
def norm_const(c, ty):
    if ty == 'bool':
        return 1 if c else 0
    w = WIDTH.get(ty, 32)
    c &= (1 << w) - 1
    if ty in ('s8', 's16', 's32') and c >> (w - 1):
        c -= 1 << w
    return c


def promote(ty):
    if ty in ('u8', 's8', 'u16', 's16', 'bool'):
        return 's32'
    return ty


def arith(a, b):
    a, b = promote(a), promote(b)
    if 'u32' in (a, b):
        return 'u32'
    return 's32'


class V:
    __slots__ = ('r', 'c', 'ty', 'bits')

    def __init__(self, r, ty, bits=None, c=None):
        self.r, self.ty, self.bits, self.c = r, ty, bits, c
        if r is None:
            self.c = norm_const(c, ty) if ty not in ('ptr', 'p16') else c & 0xffffffff
            self.bits = self.c.bit_length() if self.c >= 0 else None

    @property
    def const(self):
        return self.r is None


def fits_s16(c):
    return -32768 <= c <= 32767


def fits_u16(c):
    return 0 <= c <= 65535


def nb(v):
    """Known value bits (value in [0, 2^bits)), or None."""
    return v.bits


BRANCHES = {'b', 'bal', 'beq', 'bne', 'beqz', 'bnez', 'bgez', 'bltz', 'blez', 'bgtz', 'jr', 'jalr'}
STORES = {'sb', 'sh', 'sw'}


def regs_in(s):
    return re.findall(r'\$\w+', s)


# ---------------------------------------------------------------- handler compiler
class Shared:
    """State shared by all handlers (labels, mutations)."""

    def __init__(self, amut):
        self.n = 0
        self.amut = set(amut)

    def label(self, hint='L'):
        self.n += 1
        return '.L%s%d' % (hint, self.n)


class Handler:
    def __init__(self, name, sh, inline=False, xpool=False):
        # inline: the r13 inline memory paths (the fallback for handlers
        # that need more than the shared-path pool).  xpool: the shared
        # paths with $v1, $a0 and $v0 appended to the pool (allocated last), for
        # handlers whose pressure peaks away from their bus accesses (16-bit
        # ADC / SBC: decimal mode); a bus access while any of them holds a value
        # aborts that compilation (mem_check)
        self.inline = inline or not SHARED_MEM
        self.xpool = xpool and not self.inline
        self.pool = INLINE_POOL if self.inline else POOL + (['$v1', '$a0', '$v0'] if self.xpool else [])
        self.poolset = set(self.pool)
        self.name = name
        self.sh = sh
        self.hot = []
        self.colds = []
        self.out = self.hot
        self.rc = {r: 0 for r in self.pool}
        self.cache = {}            # field -> reg
        self.scopes = [{}]         # name -> V (local binding)
        self.local_regs = []       # stack: registers owned by locals (for rc recompute)
        self.pcd = 0
        self.reach = True
        self.nocache = 0
        self.disp = '.L%s_disp' % name
        self.nx = '.L%s_nx' % name

    # ---- emission
    def I(self, op, *args):
        if self.reach or True:
            self.out.append(('i', op, list(args)))

    def L(self, lab):
        self.out.append(('l', lab))

    def D(self, text):
        self.out.append(('d', text))

    def B(self, op, *args):
        """A branch with an empty delay slot (filled later if possible)."""
        self.out.append(('i', op, list(args)))
        self.out.append(('i', 'nop', []))

    def newcold(self):
        c = []
        self.colds.append(c)
        return c

    # ---- registers
    def alloc(self):
        for r in self.pool:
            if self.rc[r] == 0:
                self.rc[r] = 1
                return r
        # evict a cache-only register
        for f, r in list(self.cache.items()):
            if self.rc[r] == 1:
                del self.cache[f]
                return r
        die('%s: out of registers' % self.name)

    def addref(self, v):
        if v.r in self.poolset:
            self.rc[v.r] += 1
        return v

    def rel(self, v):
        if v is not None and v.r in self.poolset:
            self.rc[v.r] -= 1
            if self.rc[v.r] < 0:
                die('%s: refcount below zero (%s)' % (self.name, v.r))

    def owned(self, v):
        return v.r in self.poolset and self.rc[v.r] == 1

    def li(self, r, c):
        c &= 0xffffffff
        if c >= 0x80000000:
            c -= 1 << 32
        if c == 0:
            self.I('move', r, '$zero')
        elif fits_s16(c):
            self.I('addiu', r, '$zero', str(c))
        elif fits_u16(c):
            self.I('ori', r, '$zero', str(c))
        else:
            u = c & 0xffffffff
            self.I('lui', r, str(u >> 16))
            if u & 0xffff:
                self.I('ori', r, r, str(u & 0xffff))

    def mat(self, v):
        """v in a register (a constant is loaded into a new one)."""
        if not v.const:
            return v
        if v.c == 0:
            return V('$zero', v.ty, 0)
        r = self.alloc()
        self.li(r, v.c)
        return V(r, v.ty, v.bits)

    def dst(self, *vs):
        for v in vs:
            if v is not None and self.owned(v):
                return v
        return None

    def result(self, owner, vs):
        """Pick the destination register: an owned operand, else a new one."""
        if owner is not None:
            d = owner.r
        else:
            d = self.alloc()
        for v in vs:
            if v is not owner:
                self.rel(v)
        return d

    # ---- pc pending offset
    def flush_pc(self):
        if self.pcd:
            self.I('addiu', '$s0', '$s0', str(self.pcd))
            # cached instruction bytes: ('PC', k) is the byte at $s0 + k
            for f in [f for f in self.cache if not isinstance(f, str)]:
                r = self.cache.pop(f)
                nk = ('PC', f[1] - self.pcd)
                if nk in self.cache:
                    self.rc[r] -= 1
                else:
                    self.cache[nk] = r
            self.pcd = 0

    def cache_drop_pc(self):
        """pc was replaced: forget the cached instruction bytes."""
        for f, r in list(self.cache.items()):
            if not isinstance(f, str):
                del self.cache[f]
                self.rc[r] -= 1

    def pc_byte(self, k):
        """The instruction byte at pc + k (pc = $s0 + pcd), cached."""
        key = ('PC', self.pcd + k)
        if key in self.cache:
            r = self.cache[key]
            self.rc[r] += 1
            return V(r, 'u8', 8)
        r = self.alloc()
        self.I('lbu', r, '%d($s0)' % (self.pcd + k))
        if not self.nocache:
            self.cache[key] = r
            self.rc[r] += 1
        return V(r, 'u8', 8)

    # ---- cache
    def cache_drop_overlap(self, base, off, size):
        for f, r in list(self.cache.items()):
            if not isinstance(f, str):
                continue
            fb, fo, fty, _ = FIELDS[f]
            if fb == base and fo < off + size and off < fo + SIZE[fty]:
                del self.cache[f]
                self.rc[r] -= 1

    def cache_drop_volatile(self):
        """Before any call: only ICPU fields survive (nothing outside the CPU
        core writes ICPU while an instruction runs; CPU.* and OpenBus are
        written by getset.c, ppu.c, dma.c, ...)."""
        for f, r in list(self.cache.items()):
            if not isinstance(f, str) or not f.startswith('ICPU.'):
                del self.cache[f]
                self.rc[r] -= 1

    def cache_clear(self):
        for f, r in list(self.cache.items()):
            del self.cache[f]
            self.rc[r] -= 1

    # ---- state for control flow
    def locals_(self):
        return [v for sc in self.scopes for v in sc.values() if not v.const]

    def snapshot(self):
        return (dict(self.cache), self.pcd, self.reach, {id(v): v.bits for v in self.locals_()})

    def restore_state(self, snap):
        cache, pcd, reach, bits = snap
        self.cache = dict(cache)
        self.pcd = pcd
        self.reach = reach
        for v in self.locals_():
            if id(v) in bits:
                v.bits = bits[id(v)]
        self.recount()

    def recount(self):
        rc = {r: 0 for r in self.pool}
        for sc in self.scopes:
            for v in sc.values():
                if v.r in self.poolset:
                    rc[v.r] += 1
        for r in self.cache.values():
            rc[r] += 1
        self.rc = rc

    def merge(self, states):
        """states: list of (cache, pcd, reach) at the end of each path."""
        live = [s for s in states if s[2]]
        if not live:
            self.cache, self.pcd, self.reach = {}, 0, False
            self.recount()
            return
        for v in self.locals_():
            bs = [s[3].get(id(v), v.bits) for s in live]
            v.bits = None if any(b is None for b in bs) else max(bs)
        for s in live:
            if s[1] != 0:
                die('%s: pcd not flushed at a merge' % self.name)
        cache = dict(live[0][0])
        for s in live[1:]:
            for f in list(cache):
                if s[0].get(f) != cache[f]:
                    del cache[f]
        self.cache, self.pcd, self.reach = cache, 0, True
        self.recount()

    def check_counts(self, where):
        exp = {r: 0 for r in self.pool}
        for sc in self.scopes:
            for v in sc.values():
                if v.r in self.poolset:
                    exp[v.r] += 1
        for r in self.cache.values():
            exp[r] += 1
        if exp != self.rc:
            bad = {r: (self.rc[r], exp[r]) for r in self.pool if self.rc[r] != exp[r]}
            die('%s: register leak at %s: %s' % (self.name, where, bad))

    def live_regs(self):
        return [r for r in self.pool if self.rc[r] > 0]

    # ---- calls (cold stubs)
    def save_live(self, regs):
        if 'stub_nosave' in self.sh.amut:
            return
        for r in regs:
            self.I('sw', r, '%d($sp)' % (FR['save'] + 4 * FULLPOOL.index(r)))

    def restore_live(self, regs, skip=()):
        if 'stub_nosave' in self.sh.amut:
            return
        for r in regs:
            if r not in skip:
                self.I('lw', r, '%d($sp)' % (FR['save'] + 4 * FULLPOOL.index(r)))

    def arg_from(self, areg, v, saved):
        if v.const:
            self.li(areg, v.c)
        elif v.r in saved and 'stub_nosave' not in self.sh.amut:
            self.I('lw', areg, '%d($sp)' % (FR['save'] + 4 * FULLPOOL.index(v.r)))
        elif v.r != areg:
            self.I('move', areg, v.r)

    def call(self, fn):
        self.ring_out()
        self.D('#ifdef GEN_ASM_TORTURE')
        self.I('lw', '$at', '%%call16(%s)($gp)' % fn)
        self.I('lw', '$t9', '%call16(gen_asm_torture)($gp)')
        self.D('#else')
        self.I('lw', '$t9', '%%call16(%s)($gp)' % fn)
        self.D('#endif')
        self.B('jalr', '$t9')
        self.I('lw', '$gp', '%d($sp)' % FR['gp'])
        self.ring_in()

    # -DSPC_CATCHUP (0007): $ra is the SPC700 catch-up ring pointer; C reads
    # and resets it as ICPU.UNUSED1 (spc_catchup.h SPC_RP)
    def ring_out(self):
        self.D('#ifdef SPC_CATCHUP')
        self.I('sw', RING, '%d($s6)' % ICPU_RP)
        self.D('#endif')

    def ring_in(self):
        self.D('#ifdef SPC_CATCHUP')
        self.I('lw', RING, '%d($s6)' % ICPU_RP)
        self.D('#endif')

    def cyc_abs(self, r):
        """r = cyc (absolute); uses $t9."""
        self.I('lw', '$t9', '%got(gen_asm)($gp)')
        self.I('lw', '$t9', '%d($t9)' % GA['dl'])
        self.I('addu', r, '$s1', '$t9')

    def spill(self):
        """CPU.PC = pc; CPU.Cycles = cyc (pcd honoured, not flushed)."""
        pcd = 0 if 'stub_pcd' in self.sh.amut else self.pcd
        if pcd:
            self.I('addiu', '$at', '$s0', str(pcd))
            self.I('sw', '$at', '%d($s7)' % OFF_CPU['CPU.PC'])
        else:
            self.I('sw', '$s0', '%d($s7)' % OFF_CPU['CPU.PC'])
        self.cyc_abs('$at')
        self.I('sw', '$at', '%d($s7)' % OFF_CPU['CPU.Cycles'])

    def reload(self):
        """pc = CPU.PC (minus the pending offset); cyc = CPU.Cycles."""
        self.I('lw', '$s0', '%d($s7)' % OFF_CPU['CPU.PC'])
        if self.pcd:
            self.I('addiu', '$s0', '$s0', str(-self.pcd))
        self.reload_cyc()

    def reload_cyc(self):
        self.I('lw', '$at', '%d($s7)' % OFF_CPU['CPU.Cycles'])
        self.I('lw', '$t9', '%got(gen_asm)($gp)')
        self.I('lw', '$t9', '%d($t9)' % GA['dl'])
        self.I('subu', '$s1', '$at', '$t9')

    def force(self):
        self.I('lw', '$t9', '%got(gen_asm)($gp)')
        self.I('lw', '$at', '%d($t9)' % GA['dl'])
        self.I('addu', '$s1', '$s1', '$at')
        self.I('lui', '$at', str(ASM_MIN_HI))
        self.I('sw', '$at', '%d($t9)' % GA['dl'])
        self.I('sw', '$at', '%d($t9)' % GA['evdl'])
        self.I('subu', '$s1', '$s1', '$at')

    # ---- trace hook (shared trampoline, preserves every pool register)
    def trace_bus(self, typ, a, v):
        self.D('#ifdef CPU_TRACE')
        if a.const:
            self.li('$at', a.c)
            self.I('sw', '$at', '%d($sp)' % FR['tra'])
        else:
            self.I('sw', a.r, '%d($sp)' % FR['tra'])
        if v.const:
            self.li('$at', v.c)
            self.I('sw', '$at', '%d($sp)' % FR['trv'])
        else:
            self.I('sw', v.r, '%d($sp)' % FR['trv'])
        self.I('addiu', '$at', '$zero', str(typ))
        self.ring_out()
        self.I('lw', '$t9', '%d($sp)' % FR['trbus'])
        self.I('jalr', '$t9')
        self.I('nop')
        self.ring_in()
        self.D('#endif')

    # ---- memory
    def blockidx(self, k, a):
        if a.bits is not None and a.bits <= 24:
            self.I('srl', k, a.r, '12')
        else:
            self.I('ext', k, a.r, '12', '12')

    def mem_rd(self, av, size):
        if self.inline:
            return self.mem_rd_inline(av, size)
        self.cache_drop_volatile()
        self.mem_check(av)
        a = self.mem_arg('$a0', av)
        low16 = a.bits is not None and a.bits <= 16
        self.mem_call('rd%d%s' % (8 * size, 'w' if low16 else 'g'), 'rd%ds' % (8 * size))
        p = self.alloc()
        self.I('move', p, '$v0')
        self.rel(a)
        return V(p, 'u8' if size == 1 else 'u16', 8 * size)

    def mem_check(self, *args):
        if self.xpool:
            for r in ('$v1', '$a0', '$v0'):
                n = self.rc[r] - sum(1 for v in args if v is not None and v.r == r)
                if n > 0 or any(v is not None and v.r == r for v in args):
                    die('%s: out of registers (xpool: %s live at a bus access)' % (self.name, r))

    def mem_arg(self, areg, av):
        """av into the fixed register areg (a copy: av keeps its own)."""
        if av.const:
            self.li(areg, av.c)
        elif av.r != areg:
            self.I('move', areg, av.r)
        return av

    def mem_call(self, rname, sname):
        """bal to the chunk's shared fast path rname; it returns to $ra (the
        branch to the chunk's shared slow path sname, $v1 = the pending pc
        offset) when the access is not a direct one, to $ra + 8 (here)
        after doing it; the slow path returns here too."""
        # the last instruction (the argument move) goes in the delay slot
        last = self.out.pop() if self.out and self.out[-1][0] == 'i' and self.out[-1][1] in ('move', 'addiu', 'ori') \
            and self.out[-1][2][0] in ('$a0', '$v0') else None
        self.I('bal', MEMR + rname)
        self.out.append(last if last is not None else ('i', 'nop', []))
        self.I('b', MEMR + sname)
        pcd = 0 if 'stub_pcd' in self.sh.amut else self.pcd
        if sname == 'pcs':
            self.I('nop')
        else:
            self.I('addiu', '$v1', '$zero', str(pcd))

    def mem_wr(self, vv, av, size):
        if self.inline:
            return self.mem_wr_inline(vv, av, size)
        self.cache_drop_volatile()
        self.mem_check(vv, av)
        v = self.mem_arg('$v0', vv)
        a = self.mem_arg('$a0', av)
        low16 = a.bits is not None and a.bits <= 16
        self.mem_call('wr%d%s' % (8 * size, 'w' if low16 else 'g'), 'wr%ds' % (8 * size))
        self.rel(v)
        self.rel(a)

    def setpcbase(self, av):
        if self.inline:
            return self.setpcbase_inline(av)
        self.cache_drop_volatile()
        self.pcd = 0          # pc is replaced
        self.mem_check(av)
        a = self.mem_arg('$a0', av)
        low16 = a.bits is not None and a.bits <= 16
        self.mem_call('pc%s' % ('w' if low16 else 'g'), 'pcs')
        self.rel(a)

    def mem_rd_inline(self, av, size):
        self.cache_drop_volatile()
        a = self.mat(av)
        live = self.live_regs()
        k, p, t = self.alloc(), self.alloc(), self.alloc()
        slow, ret = self.sh.label('rs'), self.sh.label('rr')
        self.blockidx(k, a)
        self.I('sll', p, k, '2')
        self.I('addu', p, p, '$s5')
        self.I('lw', p, '%d(%s)' % (MEM['Map'] - MEM_BIAS, p))
        if size == 2:
            self.I('andi', t, a.r, '0xfff')
            self.I('xori', t, t, '0xfff')
            self.I('beqz', t, slow)
        self.I('sltiu', t, p, str(MAP_LAST))
        self.I('bnez', t, slow)
        self.I('addu', k, k, '$s5')
        self.I('lbu', t, '%d(%s)' % (MEM['MemorySpeed'] - MEM_BIAS, k))
        self.I('lbu', k, '%d(%s)' % (MEM['BlockIsRAM'] - MEM_BIAS, k))
        if size == 2:
            self.I('sll', t, t, '1')
        skip = self.sh.label('rw')
        self.I('addu', '$s1', '$s1', t)
        low16 = a.bits is not None and a.bits <= 16
        self.I('beqz', k, skip)
        if low16:
            self.I('addu', p, p, a.r)
        else:
            self.I('andi', t, a.r, '0xffff')
        if 'rd_nowait' not in self.sh.amut or size == 2:
            self.I('lw', k, '%d($s7)' % OFF_CPU['CPU.PCAtOpcodeStart'])
            self.I('sw', k, '%d($s7)' % OFF_CPU['CPU.WaitAddress'])
        if low16:
            # (the add above ran in the delay slot either way)
            self.L(skip)
        else:
            self.L(skip)
            self.I('addu', p, p, t)
        if size == 1:
            self.I('lbu', p, '0(%s)' % p)
        else:
            self.I('lbu', k, '1(%s)' % p)
            self.I('lbu', p, '0(%s)' % p)
            self.I('sll', k, k, '8')
            self.I('or', p, p, k)
        v = V(p, 'u8' if size == 1 else 'u16', 8 * size)
        self.trace_bus(0x10 if size == 1 else 0x11, a, v)
        self.L(ret)
        # slow path
        save = self.out
        self.out = self.newcold()
        self.L(slow)
        self.save_live(live)
        self.spill()
        self.arg_from('$a0', a, live)
        self.call('gen_asm_rd8' if size == 1 else 'gen_asm_rd16')
        self.I('move', p, '$v0')
        self.restore_live(live)
        self.reload()
        self.B('b', ret)
        self.out = save
        self.rc[k] -= 1
        self.rc[t] -= 1
        self.rel(a)
        return v

    def mem_wr_inline(self, vv, av, size):
        self.cache_drop_volatile()
        v = self.mat(vv)
        a = self.mat(av)
        live = self.live_regs()
        k, p, t = self.alloc(), self.alloc(), self.alloc()
        slow, ret = self.sh.label('ws'), self.sh.label('wr')
        wb, wbret = self.sh.label('wb'), self.sh.label('wbr')
        self.blockidx(k, a)
        self.I('sll', p, k, '2')
        self.I('addu', p, p, '$s5')
        self.I('lw', p, '%d(%s)' % (MEM['WriteMap'] - MEM_BIAS, p))
        if size == 2 and 'wr16_split' not in self.sh.amut:
            self.I('andi', t, a.r, '0xfff')
            self.I('xori', t, t, '0xfff')
            self.I('beqz', t, slow)
        self.I('sltiu', t, p, str(MAP_LAST))
        self.I('bnez', t, slow)
        self.I('addu', k, k, '$s5')
        self.trace_bus(0x12 if size == 1 else 0x13, a, v)
        self.I('sw', '$zero', '%d($s7)' % OFF_CPU['CPU.WaitAddress'])
        self.I('lbu', t, '%d(%s)' % (MEM['MemorySpeed'] - MEM_BIAS, k))
        if a.bits is not None and a.bits <= 16:
            self.I('addu', p, p, a.r)
        else:
            self.I('andi', k, a.r, '0xffff')
            self.I('addu', p, p, k)
        if size == 2:
            self.I('sll', t, t, '1')
        self.I('addu', '$s1', '$s1', t)
        self.I('lw', t, '%d($sp)' % FR['wbchk'])
        self.B('bnez', t, wb)
        self.L(wbret)
        if v.r == '$zero':
            self.I('sb', '$zero', '0(%s)' % p)
            if size == 2:
                self.I('sb', '$zero', '1(%s)' % p)
        else:
            self.I('sb', v.r, '0(%s)' % p)
            if size == 2:
                self.I('srl', t, v.r, '8')
                self.I('sb', t, '1(%s)' % p)
        self.L(ret)
        save = self.out
        # SA-1 wait byte (getset.c's S9xSetByte / S9xSetWord fast branch)
        self.out = self.newcold()
        hit = self.sh.label('wh')
        self.L(wb)
        self.I('lw', '$t9', '%got(SA1)($gp)')
        self.I('lw', '$at', '%d($t9)' % SA1F['WaitByteAddress1'])
        self.B('beq', '$at', p, hit)
        self.I('lw', '$at', '%d($t9)' % SA1F['WaitByteAddress2'])
        self.B('bne', '$at', p, wbret)
        self.L(hit)
        self.I('lw', '$at', '%d($t9)' % SA1_OPCODES_OFF)
        self.I('sltu', '$at', '$zero', '$at')
        self.I('sb', '$at', '%d($t9)' % SA1F['Executing'])
        self.I('sw', '$zero', '%d($t9)' % SA1F['WaitCounter'])
        self.force()
        self.B('b', wbret)
        # slow path
        self.out = self.newcold()
        self.L(slow)
        self.save_live(live)
        self.spill()
        self.arg_from('$a0', v, live)
        self.arg_from('$a1', a, live)
        self.call('gen_asm_wr8' if size == 1 else 'gen_asm_wr16')
        self.restore_live(live)
        self.reload()
        self.B('b', ret)
        self.out = save
        for r in (k, p, t):
            self.rc[r] -= 1
        self.rel(v)
        self.rel(a)

    def setpcbase_inline(self, av):
        self.cache_drop_volatile()
        a = self.mat(av)
        self.pcd = 0          # pc is replaced
        live = self.live_regs()
        k, p, t = self.alloc(), self.alloc(), self.alloc()
        slow, ret = self.sh.label('ps'), self.sh.label('pr')
        self.blockidx(k, a)
        self.I('sll', p, k, '2')
        self.I('addu', p, p, '$s5')
        self.I('lw', p, '%d(%s)' % (MEM['Map'] - MEM_BIAS, p))
        self.I('sltiu', t, p, str(MAP_LAST))
        self.I('bnez', t, slow)
        self.I('addu', k, k, '$s5')
        self.I('lbu', '$s4', '%d(%s)' % (MEM['MemorySpeed'] - MEM_BIAS, k))
        if a.bits is not None and a.bits <= 16:
            t2 = a.r
        else:
            self.I('andi', t, a.r, '0xffff')
            t2 = t
        self.I('sll', k, '$s4', '1')
        self.I('sw', '$s4', '%d($s7)' % OFF_CPU['CPU.MemSpeed'])
        self.I('sw', k, '%d($s7)' % OFF_CPU['CPU.MemSpeedx2'])
        self.I('sw', p, '%d($s7)' % OFF_CPU['CPU.PCBase'])
        self.I('move', '$s2', p)
        self.I('addu', '$s0', p, t2)
        self.L(ret)
        save = self.out
        self.out = self.newcold()
        self.L(slow)
        self.save_live(live)
        self.arg_from('$a0', a, live)
        self.call('S9xSetPCBase')
        self.restore_live(live)
        self.I('lw', '$s0', '%d($s7)' % OFF_CPU['CPU.PC'])
        self.I('lw', '$s2', '%d($s7)' % OFF_CPU['CPU.PCBase'])
        self.I('lw', '$s4', '%d($s7)' % OFF_CPU['CPU.MemSpeed'])
        self.B('b', ret)
        self.out = save
        for r in (k, p, t):
            self.rc[r] -= 1
        self.rel(a)

    def fixcycles(self):
        pw = self.load_field('ICPU.Registers.P.W')
        self.cache_drop_overlap('$s6', OFF_ICPU_OPCODES, 4)
        t, u = self.alloc(), self.alloc()
        end = self.sh.label('fx')
        ks = ('E1', 'M1X1', 'M1X0', 'M0X1', 'M0X0')
        labs = {k: self.sh.label('fx') for k in ks}
        m0 = self.sh.label('fx')
        self.I('andi', t, pw.r, '0x100')
        self.B('bnez', t, labs['E1'])
        self.I('andi', u, pw.r, '0x10')
        self.I('andi', t, pw.r, '0x20')
        self.B('beqz', t, m0)
        self.B('bnez', u, labs['M1X1'])
        self.B('b', labs['M1X0'])
        self.L(m0)
        self.B('bnez', u, labs['M0X1'])
        self.B('b', labs['M0X0'])
        for i, k in enumerate(ks):
            self.L(labs[k])
            self.I('lw', t, '%%got(S9xOpcodes%s)($gp)' % k)
            self.I('sw', t, '%d($s6)' % OFF_ICPU_OPCODES)
            self.I('lw', '$s3', '%%got(%s)($gp)' % ('gen_asm_tabs' if TWO_LEVEL and TWO_PACKED else 'gen_asm_jt'))
            if i:
                self.I('addiu', '$s3', '$s3', str((2048 if TWO_LEVEL and not TWO_PACKED else 1024) * i))
            if k != ks[-1]:
                self.B('b', end)
        self.L(end)
        self.rc[t] -= 1
        self.rc[u] -= 1
        self.rel(pw)

    # ---- fields
    def load_field(self, name):
        if name in self.cache:
            r = self.cache[name]
            self.rc[r] += 1
            ty = FIELDS[name][2]
            return V(r, ty, WIDTH[ty] if ty in ('u8', 'u16', 'bool') else None)
        if name in FIELDS:
            base, off, ty, _ = FIELDS[name]
            r = self.alloc()
            self.I(LOAD[ty], r, '%d(%s)' % (off, base))
            v = V(r, ty, WIDTH[ty] if ty in ('u8', 'u16', 'bool') else None)
            if not self.nocache:
                self.cache[name] = r
                self.rc[r] += 1
            return v
        if name in GOTFIELDS:
            sym, off, ty, _ = GOTFIELDS[name]
            r = self.alloc()
            self.I('lw', r, '%%got(%s)($gp)' % sym)
            self.I(LOAD[ty], r, '%d(%s)' % (off, r))
            return V(r, ty, 1 if ty == 'bool' else None)
        die('%s: unknown field %s' % (self.name, name))

    def store_field(self, name, v):
        """Store v (already converted to the field type's value) into the field."""
        base, off, ty, _ = FIELDS[name]
        self.cache_drop_overlap(base, off, SIZE[ty])
        if v.const:
            if v.c == 0:
                self.I(STORE[ty], '$zero', '%d(%s)' % (off, base))
                return
            v2 = self.mat(v)
            self.I(STORE[ty], v2.r, '%d(%s)' % (off, base))
            self.rel(v2)
            return
        self.I(STORE[ty], v.r, '%d(%s)' % (off, base))
        normalized = ty in ('u32', 's32', 'ptr') or (v.bits is not None and v.bits <= WIDTH[ty])
        if normalized and v.r in self.poolset and not self.nocache and name.startswith('ICPU.'):
            self.cache[name] = v.r
            self.rc[v.r] += 1

    # ---- conversions
    def convert(self, v, ty):
        if v.const:
            return V(None, ty, c=v.c)
        b = v.bits
        if ty in ('u32', 's32', 'ptr', 'p16'):
            return V(v.r, ty, b)
        if ty == 'bool':
            if b is not None and b <= 1:
                return V(v.r, ty, b)
            d = self.result(self.dst(v), [v])
            self.I('sltu', d, '$zero', v.r)
            return V(d, ty, 1)
        w = WIDTH[ty]
        if ty in ('u8', 'u16'):
            if b is not None and b <= w:
                return V(v.r, ty, b)
            d = self.result(self.dst(v), [v])
            self.I('andi', d, v.r, hex((1 << w) - 1))
            return V(d, ty, w)
        # s8 / s16
        if b is not None and b <= w - 1:
            return V(v.r, ty, b)
        if v.ty == ty:
            return v
        d = self.result(self.dst(v), [v])
        self.I('sll', d, v.r, str(32 - w))
        self.I('sra', d, d, str(32 - w))
        return V(d, ty, None)

    # ---- expressions
    def is_pc(self, e):
        return e == ('var', 'pc')

    def ptr_off(self, e):
        """e is pc + constant (or pc): -> the constant, else None."""
        if self.is_pc(e):
            return 0
        if e[0] == 'bin' and e[1] == '+' and self.is_pc(e[2]) and e[3][0] == 'num':
            return e[3][1]
        return None

    def gen(self, e):
        k = e[0]
        if k == 'num':
            c = e[1]
            return V(None, 's32' if c < 0x80000000 else 'u32', c=c)
        if k == 'var':
            return self.gen_var(e[1])
        if k == 'call':
            return self.gen_call(e[1], e[2])
        if k == 'cast':
            ty = e[1]
            if ty == 'p16':
                v = self.gen(e[2])
                return V(v.r, 'p16', None, c=v.c)
            return self.convert(self.gen(e[2]), ty)
        if k == 'un':
            return self.gen_un(e[1], e[2])
        if k == 'index':
            o = self.ptr_off(e[1])
            if o is None or e[2][0] != 'num':
                die('%s: index of a non-pc pointer' % self.name)
            return self.pc_byte(o + e[2][1])
        if k == 'bin':
            return self.gen_bin(e[1], e[2], e[3])
        if k == 'asg':
            return self.gen_asg(e[1], e[2], e[3])
        if k in ('pre', 'post'):
            return self.gen_incdec(k, e[1], e[2])
        if k == 'cond':
            return self.gen_cond(e)
        die('%s: expression %s' % (self.name, k))

    def lookup(self, name):
        for sc in reversed(self.scopes):
            if name in sc:
                return sc[name]
        return None

    def gen_var(self, name):
        loc = self.lookup(name)
        if loc is not None:
            return self.addref(V(loc.r, loc.ty, loc.bits, c=loc.c) if loc.const else V(loc.r, loc.ty, loc.bits))
        if name == 'pc':
            self.flush_pc()
            return V('$s0', 'ptr')
        if name == 'pcb':
            return V('$s2', 'ptr')
        if name == 'ms':
            return V('$s4', 's32')
        if name == 'ms2':
            r = self.alloc()
            self.I('sll', r, '$s4', '1')
            return V(r, 's32')
        if name == 'oc1':
            return V(None, 'u32', c=6)
        if name == 'oc2':
            return V(None, 'u32', c=12)
        if name == 'shut':
            r = self.alloc()
            self.I('lw', r, '%d($sp)' % FR['shut'])
            return V(r, 'bool', 1)
        if name in CONSTS:
            return V(None, 'ptr' if name == 'NULL' else 's32', c=CONSTS[name])
        if name in self.sh.consts:
            return V(None, 's32', c=self.sh.consts[name])
        if name in FIELDS or name in GOTFIELDS:
            return self.load_field(name)
        die('%s: unknown identifier %s' % (self.name, name))

    def gen_un(self, op, x):
        if op == '*':
            # *pc, *pc++, *(pc + k), *(uint16_t*) pc / (pc + 1)
            if x[0] == 'post' and x[1] == '++' and self.is_pc(x[2]):
                v = self.pc_byte(0)
                self.pcd += 1
                return v
            if x[0] == 'cast' and x[1] == 'p16':
                o = self.ptr_off(x[2])
                if o is None:
                    die('%s: u16 load from a non-pc pointer' % self.name)
                r = self.alloc()
                self.I('lhu', r, '%d($s0)' % (self.pcd + o))
                return V(r, 'u16', 16)
            o = self.ptr_off(x)
            if o is not None:
                return self.pc_byte(o)
            die('%s: dereference of %s' % (self.name, x))
        v = self.gen(x)
        if op == '+':
            return self.convert(v, promote(v.ty))
        ty = promote(v.ty)
        if v.const:
            if op == '-':
                return V(None, ty, c=-v.c)
            if op == '~':
                return V(None, ty, c=~v.c)
            if op == '!':
                return V(None, 's32', c=0 if v.c else 1)
        d = self.result(self.dst(v), [v])
        if op == '-':
            self.I('subu', d, '$zero', v.r)
            return V(d, ty)
        if op == '~':
            self.I('nor', d, v.r, '$zero')
            return V(d, ty)
        if op == '!':
            self.I('sltiu', d, v.r, '1')
            return V(d, 's32', 1)
        die('unary ' + op)

    def fold(self, op, a, b, ty):
        x, y = a.c, b.c
        if op == '+':
            r = x + y
        elif op == '-':
            r = x - y
        elif op == '*':
            r = x * y
        elif op == '&':
            r = x & y
        elif op == '|':
            r = x | y
        elif op == '^':
            r = x ^ y
        elif op == '<<':
            r = x << y
        elif op == '>>':
            r = (x & 0xffffffff) >> y if ty == 'u32' else x >> y
        elif op in ('==', '!=', '<', '>', '<=', '>='):
            if ty == 'u32':
                x, y = x & 0xffffffff, y & 0xffffffff
            r = int({'==': x == y, '!=': x != y, '<': x < y, '>': x > y, '<=': x <= y, '>=': x >= y}[op])
            return V(None, 's32', c=r)
        else:
            die('fold ' + op)
        return V(None, ty, c=r)

    def gen_bin(self, op, ea, eb):
        if op in ('&&', '||'):
            return self.bool_value(('bin', op, ea, eb))
        a = self.gen(ea)
        b = self.gen(eb)
        return self.binop(op, a, b)

    def binop(self, op, a, b):
        # result type
        if op in ('<<', '>>'):
            ty = promote(a.ty)
        elif a.ty in ('ptr', 'p16') or b.ty in ('ptr', 'p16'):
            if op == '-' and a.ty == 'ptr' and b.ty == 'ptr':
                ty = 's32'
            elif op in ('+', '-'):
                ty = 'ptr'
            elif op in ('==', '!=', '<', '>', '<=', '>='):
                ty = 'u32'
            else:
                ty = 'u32'
        else:
            ty = arith(a.ty, b.ty)
        if a.const and b.const:
            return self.fold(op, a, b, ty)
        cmp = op in ('==', '!=', '<', '>', '<=', '>=')
        unsigned = ty in ('u32', 'ptr')
        if cmp and unsigned and a.bits is not None and b.bits is not None and a.bits <= 31 and b.bits <= 31:
            unsigned = False
        ab, bb = a.bits, b.bits
        if op == '+':
            if a.const:
                a, b = b, a
            bits = max(ab, bb) + 1 if ab is not None and bb is not None else None
            if b.const and fits_s16(b.c):
                d = self.result(self.dst(a), [a])
                self.I('addiu', d, a.r, str(b.c))
                return V(d, ty, bits if b.c >= 0 else None)
            b = self.mat(b)
            d = self.result(self.dst(a, b), [a, b])
            self.I('addu', d, a.r, b.r)
            return V(d, ty, bits)
        if op == '-':
            if b.const and fits_s16(-b.c):
                d = self.result(self.dst(a), [a])
                self.I('addiu', d, a.r, str(-b.c))
                return V(d, ty, None)
            a = self.mat(a)
            b = self.mat(b)
            d = self.result(self.dst(a, b), [a, b])
            self.I('subu', d, a.r, b.r)
            return V(d, ty, None)
        if op in ('&', '|', '^'):
            if a.const:
                a, b = b, a
            if op == '&':
                cand = [x for x in (ab, bb) if x is not None]
                if b.const and b.c < 0:
                    bits = ab
                else:
                    bits = min(cand) if cand else None
            else:
                bits = max(ab, bb) if ab is not None and bb is not None else None
            if b.const and fits_u16(b.c):
                d = self.result(self.dst(a), [a])
                self.I({'&': 'andi', '|': 'ori', '^': 'xori'}[op], d, a.r, hex(b.c))
                return V(d, ty, bits)
            b = self.mat(b)
            d = self.result(self.dst(a, b), [a, b])
            self.I({'&': 'and', '|': 'or', '^': 'xor'}[op], d, a.r, b.r)
            return V(d, ty, bits)
        if op in ('<<', '>>'):
            a = self.mat(a)
            if b.const:
                s = b.c & 31
                d = self.result(self.dst(a), [a])
                if op == '<<':
                    self.I('sll', d, a.r, str(s))
                    bits = ab + s if ab is not None and ab + s <= 31 else None
                    return V(d, ty, bits)
                if ty == 'u32' or ab is not None:
                    self.I('srl', d, a.r, str(s))
                    bits = max(ab - s, 0) if ab is not None else 32 - s if s else None
                    return V(d, ty, bits)
                self.I('sra', d, a.r, str(s))
                return V(d, ty, None)
            b = self.mat(b)
            d = self.result(self.dst(a, b), [a, b])
            if op == '<<':
                self.I('sllv', d, a.r, b.r)
            elif ty == 'u32' or ab is not None:
                self.I('srlv', d, a.r, b.r)
            else:
                self.I('srav', d, a.r, b.r)
            return V(d, ty, None)
        if op == '*':
            a = self.mat(a)
            b = self.mat(b)
            d = self.result(self.dst(a, b), [a, b])
            self.I('mul', d, a.r, b.r)
            return V(d, ty, None)
        if cmp:
            return self.compare_value(op, a, b, unsigned)
        die('%s: operator %s' % (self.name, op))

    def compare_value(self, op, a, b, unsigned):
        slt = 'sltu' if unsigned else 'slt'
        slti = 'sltiu' if unsigned else 'slti'
        if op in ('>', '<='):
            a, b = b, a
            op = '<' if op == '>' else '>='
        if op in ('==', '!='):
            if a.const:
                a, b = b, a
            if b.const and b.c == 0:
                x = a
            else:
                if b.const and fits_s16(-b.c):
                    d = self.result(self.dst(a), [a])
                    self.I('addiu', d, a.r, str(-b.c))
                else:
                    a = self.mat(a)
                    b = self.mat(b)
                    d = self.result(self.dst(a, b), [a, b])
                    self.I('xor', d, a.r, b.r)
                x = V(d, 's32')
            d = self.result(self.dst(x), [x])
            if op == '==':
                self.I('sltiu', d, x.r, '1')
            else:
                self.I('sltu', d, '$zero', x.r)
            return V(d, 's32', 1)
        # '<' or '>=' : a < b
        a = self.mat(a)
        if b.const and fits_s16(b.c):
            d = self.result(self.dst(a), [a])
            self.I(slti, d, a.r, str(b.c))
        else:
            b = self.mat(b)
            d = self.result(self.dst(a, b), [a, b])
            self.I(slt, d, a.r, b.r)
        if op == '>=':
            self.I('xori', d, d, '1')
        return V(d, 's32', 1)

    def bool_value(self, e):
        d = self.alloc()
        lf, le = self.sh.label('bv'), self.sh.label('bv')
        self.flush_pc()
        self.nocache += 1
        self.cond_branch(e, lf, False)
        self.I('addiu', d, '$zero', '1')
        self.B('b', le)
        self.L(lf)
        self.I('move', d, '$zero')
        self.L(le)
        self.nocache -= 1
        return V(d, 's32', 1)

    def gen_cond(self, e):
        _, c, ea, eb = e
        self.flush_pc()
        self.nocache += 1
        d = self.alloc()
        lf, le = self.sh.label('ce'), self.sh.label('ce')
        self.cond_branch(c, lf, False)
        a = self.gen(ea)
        ty = a.ty
        self.mov(d, a)
        self.rel(a)
        if self.pcd:
            die('%s: pc moved in ?:' % self.name)
        self.B('b', le)
        self.L(lf)
        b = self.gen(eb)
        self.mov(d, b)
        self.rel(b)
        if self.pcd:
            die('%s: pc moved in ?:' % self.name)
        self.L(le)
        self.nocache -= 1
        bits = max(a.bits, b.bits) if a.bits is not None and b.bits is not None else None
        return V(d, arith(ty, b.ty), bits)

    def move_into(self, d, v):
        """d = v (a register); when v is a temporary just computed by the last
        instruction, that instruction writes d instead."""
        if v.r == d:
            return
        last = self.out[-1] if self.out else None
        if len(self.out) >= 2 and self.out[-2][0] == 'i' and self.out[-2][1] in BRANCHES:
            last = None             # a delay slot also runs on the taken path
        if (v.r in self.poolset and self.rc[v.r] == 1 and v.r not in self.cache.values()
                and last is not None and last[0] == 'i' and last[1] not in STORES
                and last[1] not in BRANCHES and last[1] not in ('nop', 'mult', 'multu', 'div', 'divu')
                and last[2] and last[2][0] == v.r):
            self.out[-1] = ('i', last[1], [d] + last[2][1:])
            return
        self.I('move', d, v.r)

    def mov(self, d, v):
        if v.const:
            self.li(d, v.c)
        elif v.r != d:
            self.I('move', d, v.r)

    # ---- assignment
    def lval_type(self, lv):
        if lv[0] != 'var':
            die('%s: lvalue %s' % (self.name, lv))
        n = lv[1]
        loc = self.lookup(n)
        if loc is not None:
            return loc.ty
        if n in FIELDS:
            return FIELDS[n][2]
        if n == 'pc':
            return 'ptr'
        if n == 'cyc':
            return 's32'
        die('%s: cannot assign %s' % (self.name, n))

    def gen_asg(self, op, lv, rv):
        if lv[0] != 'var':
            die('%s: lvalue %s' % (self.name, lv))
        n = lv[1]
        if n == 'pc':
            if op in ('+=', '-=') and rv[0] == 'num':
                self.pcd += rv[1] if op == '+=' else -rv[1]
                return None
            if op != '=':
                die('%s: pc %s' % (self.name, op))
            v = self.gen(rv)
            self.pcd = 0
            if v.const:
                die('constant pc')
            self.cache_drop_pc()
            self.move_into('$s0', v)
            self.rel(v)
            return None
        if n == 'cyc':
            v = self.gen(rv)
            if op == '+=':
                if v.const and fits_s16(v.c):
                    self.I('addiu', '$s1', '$s1', str(v.c))
                else:
                    v = self.mat(v)
                    self.I('addu', '$s1', '$s1', v.r)
                self.rel(v)
                return None
            if op == '=':
                v = self.mat(v)
                self.I('lw', '$t9', '%got(gen_asm)($gp)')
                self.I('lw', '$t9', '%d($t9)' % GA['dl'])
                self.I('subu', '$s1', v.r, '$t9')
                self.rel(v)
                return None
            die('cyc ' + op)
        ty = self.lval_type(lv)
        if op == '=':
            v = self.gen(rv)
        else:
            cur = self.gen(lv)
            r = self.gen(rv)
            v = self.binop(op[:-1], cur, r)
        return self.assign_to(n, ty, v)

    def assign_to(self, n, ty, v):
        """Assign v to local / field n; returns the assigned value (a ref)."""
        loc = self.lookup(n)
        cv = self.convert(v, ty)
        if loc is not None:
            if loc.const or loc.r not in self.poolset or getattr(loc, 'alias', False):
                die('%s: assignment to a bound local %s' % (self.name, n))
            # kill cache entries that use the local's register
            for f, r in list(self.cache.items()):
                if r == loc.r:
                    del self.cache[f]
                    self.rc[r] -= 1
            if cv.const:
                self.mov(loc.r, cv)
            else:
                self.move_into(loc.r, cv)
            loc.bits = cv.bits if not cv.const else (cv.c.bit_length() if cv.c >= 0 else None)
            self.rel(cv)
            return self.addref(V(loc.r, ty, loc.bits))
        if n in FIELDS:
            self.store_field(n, cv)
            return cv
        die('%s: assignment to %s' % (self.name, n))

    def gen_incdec(self, kind, op, lv):
        if lv[0] != 'var':
            die('%s: ++/-- on %s' % (self.name, lv))
        n = lv[1]
        if n == 'pc':
            if kind == 'post':
                self.flush_pc()
                r = self.alloc()
                self.I('move', r, '$s0')
                self.pcd += 1 if op == '++' else -1
                return V(r, 'ptr')
            self.pcd += 1 if op == '++' else -1
            self.flush_pc()
            return V('$s0', 'ptr')
        ty = self.lval_type(lv)
        old = self.gen(lv)
        one = V(None, 's32', c=1)
        self.addref(old)
        new = self.binop('+' if op == '++' else '-', old, one)
        res = self.assign_to(n, ty, new)
        if kind == 'pre':
            self.rel(old)
            return res
        self.rel(res)
        return old

    # ---- calls in expressions / statements
    def gen_call(self, name, args):
        if name in ('GEN_UNLIKELY', 'GEN_LIKELY'):
            return self.gen(args[0])
        if name == 'RD8':
            return self.mem_rd(self.gen(args[0]), 1)
        if name == 'RD16':
            return self.mem_rd(self.gen(args[0]), 2)
        if name in ('WR8', 'WR16'):
            v = self.convert(self.gen(args[0]), 'u8' if name == 'WR8' else 'u16')
            a = self.gen(args[1])
            self.mem_wr(v, a, 1 if name == 'WR8' else 2)
            return None
        if name == 'SETPCBASE':
            self.setpcbase(self.gen(args[0]))
            return None
        if name == 'FIXCYCLES':
            self.fixcycles()
            return None
        if name == 'SPILL':
            self.cache_drop_volatile()
            self.flush_pc()
            self.spill()
            return None
        if name == 'RELOAD':
            self.reload()
            return None
        if name == 'FORCE':
            self.force()
            return None
        if name == 'gen_apu_idle':
            self.cache_drop_volatile()
            live = self.live_regs()
            self.save_live(live)
            self.call('gen_asm_apu_idle')
            self.restore_live(live)
            return None
        if name == 'DISPATCH':
            # the dispatch at .L<name>_disp expects pc = $s0 + K (K: the
            # pending offset at the end of the body, known later)
            self.I('addiu', '$s0', '$s0', ('ADJ', self.pcd))
            self.B('b', self.disp)
            self.pcd = 0
            self.reach = False
            return None
        die('%s: call %s' % (self.name, name))

    # ---- conditions
    def cond_branch(self, e, lab, sense):
        """Branch to lab if bool(e) == sense; fall through otherwise."""
        while e[0] == 'call' and e[1] in ('GEN_UNLIKELY', 'GEN_LIKELY'):
            e = e[2][0]
        if e[0] == 'un' and e[1] == '!':
            return self.cond_branch(e[2], lab, not sense)
        if e[0] == 'bin' and e[1] in ('&&', '||'):
            conj = e[1] == '&&'
            if conj == sense:
                skip = self.sh.label('cs')
                self.cond_branch(e[2], skip, not sense)
                self.nocache += 1
                self.cond_branch(e[3], lab, sense)
                self.nocache -= 1
                self.L(skip)
            else:
                self.cond_branch(e[2], lab, sense)
                self.nocache += 1
                self.cond_branch(e[3], lab, sense)
                self.nocache -= 1
            return
        if e[0] == 'bin' and e[1] in ('==', '!=', '<', '>', '<=', '>='):
            a = self.gen(e[2])
            b = self.gen(e[3])
            op = e[1]
            if a.const and b.const:
                r = self.fold(op, a, b, 's32').c
                if bool(r) == sense:
                    self.B('b', lab)
                return
            if op in ('==', '!='):
                if a.const:
                    a, b = b, a
                if not (b.const and b.c == 0):
                    b = self.mat(b)
                a = self.mat(a)
                br = 'beq' if (op == '==') == sense else 'bne'
                if b.const or b.r == '$zero':
                    self.B(br + 'z', a.r, lab)
                else:
                    self.B(br, a.r, b.r, lab)
                self.rel(a)
                self.rel(b)
                return
            # relational: compare with zero directly when signed
            ty = arith(a.ty, b.ty) if a.ty not in ('ptr',) and b.ty not in ('ptr',) else 'u32'
            unsigned = ty == 'u32'
            if unsigned and a.bits is not None and b.bits is not None and a.bits <= 31 and b.bits <= 31:
                unsigned = False
            if not unsigned and b.const and b.c == 0 and not a.const:
                inst = {'<': 'bltz', '>=': 'bgez', '>': 'bgtz', '<=': 'blez'}[op]
                if not sense:
                    inst = {'bltz': 'bgez', 'bgez': 'bltz', 'bgtz': 'blez', 'blez': 'bgtz'}[inst]
                self.B(inst, a.r, lab)
                self.rel(a)
                return
            v = self.compare_value(op, a, b, unsigned)
            self.B('bnez' if sense else 'beqz', v.r, lab)
            self.rel(v)
            return
        v = self.gen(e)
        if v.const:
            if bool(v.c) == sense:
                self.B('b', lab)
            return
        self.B('bnez' if sense else 'beqz', v.r, lab)
        self.rel(v)

    # ---- statements
    def assigned_names(self, stmts):
        out = set()

        def walk(x):
            if isinstance(x, tuple):
                if x and x[0] == 'asg' and x[2][0] == 'var':
                    out.add(x[2][1])
                if x and x[0] in ('pre', 'post') and x[2][0] == 'var':
                    out.add(x[2][1])
                for y in x:
                    walk(y)
            elif isinstance(x, list):
                for y in x:
                    walk(y)
        walk(stmts)
        return out

    def block(self, stmts):
        self.scopes.append({})
        for i, s in enumerate(stmts):
            self.stmt(s, stmts[i + 1:])
        sc = self.scopes.pop()
        for v in sc.values():
            self.rel(v)

    def stmt(self, s, rest=()):
        k = s[0]
        if not self.reach:
            # unreachable code after DISPATCH (e.g. a case's trailing ';')
            if k in ('empty',):
                return
            if k == 'block' and not s[1]:
                return
        if k == 'empty':
            return
        if k == 'block':
            self.block(s[1])
            return
        if k == 'decl':
            ty = s[1]
            later = self.assigned_names(list(rest))
            for (n, init) in s[2]:
                if init is None:
                    r = self.alloc()
                    lv = V(r, ty, WIDTH[ty] if ty in ('u8', 'u16', 'bool') else None)
                    self.scopes[-1][n] = lv
                    continue
                v = self.convert(self.gen(init), ty)
                if n not in later:
                    # never assigned again: bind the name to the value
                    if v.const:
                        self.scopes[-1][n] = V(None, ty, c=v.c)
                    else:
                        self.scopes[-1][n] = v
                    continue
                if v.r in self.poolset and self.owned(v) and v.r not in self.cache.values():
                    self.scopes[-1][n] = V(v.r, ty, v.bits)
                    continue
                r = self.alloc()
                self.mov(r, v)
                self.rel(v)
                self.scopes[-1][n] = V(r, ty, v.bits)
            return
        if k == 'expr':
            v = self.gen(s[1])
            self.rel(v)
            return
        if k == 'if':
            self.stmt_if(s)
            return
        if k == 'switch':
            self.stmt_switch(s)
            return
        die('%s: statement %s' % (self.name, k))

    def unlikely(self, c):
        if c[0] == 'call' and c[1] == 'GEN_UNLIKELY':
            return True
        if c[0] == 'bin' and c[1] == '&&' and c[2][0] == 'call' and c[2][1] == 'GEN_UNLIKELY':
            return True
        return False

    def stmt_if(self, s):
        _, c, th, el = s
        k = c[1] in CONSTS if c[0] == 'var' and self.lookup(c[1]) is None else c[0] == 'num'
        if k:
            val = CONSTS[c[1]] if c[0] == 'var' else c[1]
            if val:
                self.stmt(th)
            elif el is not None:
                self.stmt(el)
            return
        self.flush_pc()
        if self.unlikely(c):
            # then-part in the cold area
            lcold, lmerge = self.sh.label('uc'), self.sh.label('um')
            self.cond_branch(c, lcold, True)
            snap = self.snapshot()
            if el is not None:
                self.stmt(el)
                self.flush_pc()
            st_else = self.snapshot()
            save = self.out
            self.out = self.newcold()
            self.restore_state(snap)
            self.L(lcold)
            self.stmt(th)
            if self.reach:
                self.flush_pc()
                self.B('b', lmerge)
            st_then = self.snapshot()
            self.out = save
            self.L(lmerge)
            self.merge([st_else, st_then])
            self.check_counts('if')
            return
        lelse, lend = self.sh.label('ie'), self.sh.label('ix')
        self.cond_branch(c, lelse, False)
        snap = self.snapshot()
        self.stmt(th)
        if self.reach:
            self.flush_pc()
        st_then = self.snapshot()
        if el is not None:
            if self.reach:
                self.B('b', lend)
            self.restore_state(snap)
            self.L(lelse)
            self.stmt(el)
            if self.reach:
                self.flush_pc()
            st_else = self.snapshot()
            self.L(lend)
        else:
            self.L(lelse)
            st_else = snap
        self.merge([st_then, st_else])
        self.check_counts('if')

    def stmt_switch(self, s):
        _, e, cases = s
        self.flush_pc()
        v = self.mat(self.gen(e))
        labs = [self.sh.label('sw') for _ in cases]
        lend = self.sh.label('sx')
        t = self.alloc()
        for (val, _), lab in zip(cases, labs):
            if val == 0:
                self.B('beqz', v.r, lab)
            else:
                self.li(t, val)
                self.B('beq', v.r, t, lab)
        self.rc[t] -= 1
        self.rel(v)
        snap = self.snapshot()
        self.B('b', lend)
        states = [snap]
        self.reach = False
        for (val, body), lab in zip(cases, labs):
            # entered from the compare chain (snap) or by falling through
            if self.reach:
                self.flush_pc()
                self.merge([self.snapshot(), snap])
            else:
                self.restore_state(snap)
            self.L(lab)
            for i, st in enumerate(body):
                self.stmt(st, body[i + 1:])
        if self.reach:
            self.flush_pc()
        states.append(self.snapshot())
        self.L(lend)
        self.merge(states)
        self.check_counts('switch')

    # ---- the whole handler
    def compile_addr(self, blk):
        """TWO_LEVEL addressing routine.  Entry as compile(), plus ENT = the
        opcode's table entry.  Exit: OpAddress in $t0, pc = $s0 (no pending
        offset), jump to the operation routine (the entry's second word)."""
        self.scopes[0]['OpAddress'] = V(self.alloc(), 's32', None)
        if self.scopes[0]['OpAddress'].r != '$t0':
            die('%s: OpAddress is not $t0' % self.name)
        self.scopes[0]['__ent'] = V(ENT, 'ptr', None)
        self.rc[ENT] += 1
        self.pcd = 0 if 'pcd_entry' in self.sh.amut else 1
        self.block([blk])
        if not self.reach or self.colds and any(it[0] == 'i' and it[2] and isinstance(it[2][-1], tuple) for c in [self.hot] + self.colds for it in c):
            die('%s: addressing block with a dispatch' % self.name)
        if self.lookup('OpAddress').r != '$t0':
            die('%s: OpAddress moved' % self.name)
        k = self.pcd
        if 'two_exit' in self.sh.amut and k > 1:
            k -= 1
        if TWO_PACKED:
            self.I('lh', '$t9', '2(%s)' % ENT)
            self.I('addu', '$t9', '$t9', '$s3')
        else:
            self.I('lw', '$t9', '4(%s)' % ENT)
        self.I('jr', '$t9')
        if k:
            self.I('addiu', '$s0', '$s0', str(k))
        else:
            self.I('nop')

    def compile(self, stmts, pcd0=1):
        """Entry: $s0 = the opcode's address, pc = $s0 + 1 (pcd = 1).  Exit
        (the dispatch): pc = $s0 + K, K the pending offset of the end.
        pcd0 = 0: a TWO_LEVEL operation routine (pc = $s0, OpAddress = $t0)."""
        self.scopes[0]['OpAddress'] = V(self.alloc(), 's32', None)
        if not pcd0 and self.scopes[0]['OpAddress'].r != '$t0':
            die('%s: OpAddress is not $t0' % self.name)
        self.pcd = 0 if 'pcd_entry' in self.sh.amut and pcd0 else pcd0
        self.block(stmts)
        k = self.pcd if self.reach else 0
        for seq in [self.hot] + self.colds:
            for n, it in enumerate(seq):
                if it[0] == 'i' and it[2] and isinstance(it[2][-1], tuple):
                    adj = it[2][-1][1] - k
                    seq[n] = ('i', 'addiu', ['$s0', '$s0', str(adj)]) if adj else None
            seq[:] = [it for it in seq if it is not None]
        self.L(self.disp)
        if TWO_LEVEL:
            # one copy of the "next" stubs (shared_code: .Lga_nx<K> adds K to
            # $s0 and goes to .Lga_next, a short branch away in the compact core)
            if not 0 <= k <= NX_MAX:
                die('%s: pending offset %d at the dispatch' % (self.name, k))
            self.nx = '.Lga_nx%d' % k
            self.emit_dispatch(k)
            return
        self.emit_dispatch(k)
        # the shared "next" path, out of range of a short branch
        self.out = self.newcold()
        self.L(self.nx)
        self.I('lw', '$t9', '%d($sp)' % FR['next'])
        if k:
            self.I('jr', '$t9')
            self.I('addiu', '$s0', '$s0', str(k))
        else:
            self.B('jr', '$t9')

    def emit_tail(self, k):
        if k:
            self.I('b', TAIL_LABEL)
            self.I('addiu', '$s0', '$s0', str(k))
        else:
            self.I('b', TAIL_LABEL + 'b')
            self.I('sw', '$s0', '%d($s7)' % OFF_CPU['CPU.PCAtOpcodeStart'])

    def emit_dispatch(self, k):
        """pc = $s0 + k.  Next instruction: $s0 = CPU.PCAtOpcodeStart = pc."""
        self.D('#ifdef CPU_TRACE')
        self.B('bgez', '$s1', self.nx)
        if k:
            self.I('addiu', '$s0', '$s0', str(k))
        if WS_ICLEAR.match(self.name) and 'ws_iflag' not in self.sh.amut:
            self.D('#ifdef WAIT_SKIP')
            self.B('b', WS_STUB)
            self.D('#endif')
        self.I('lw', '$t9', '%d($sp)' % FR['fetch'])
        self.B('jr', '$t9')
        self.D('#else')
        self.I('bgez', '$s1', self.nx)
        self.I('lbu', '$t0', '%d($s0)' % k)
        if SHARED_TAIL:
            # the rest is the chunk's shared tail (tail_text): r4, fewer
            # I-cache lines for the same work, one more instruction (the b)
            if WS_ICLEAR.match(self.name) and 'ws_iflag' not in self.sh.amut:
                self.D('#ifdef WAIT_SKIP')
                self.I('b', WS_STUB)
                self.I('addiu', '$s0', '$s0', str(k))
                self.D('#else')
                self.emit_tail(k)
                self.D('#endif')
                self.D('#endif')
                return
            if k:
                self.I('b', TAIL_LABEL)
                self.I('addiu', '$s0', '$s0', str(k))
            else:
                self.I('b', TAIL_LABEL + 'b')
                self.I('sw', '$s0', '%d($s7)' % OFF_CPU['CPU.PCAtOpcodeStart'])
            self.D('#endif')
            return
        if k:
            self.I('addiu', '$s0', '$s0', str(k))
        self.I('sw', '$s0', '%d($s7)' % OFF_CPU['CPU.PCAtOpcodeStart'])
        self.D('#ifdef SPC_CATCHUP')
        self.I('sw', '$s1', '0(%s)' % RING)
        self.I('addiu', RING, RING, '4')
        self.D('#endif')
        if TWO_LEVEL:
            die('TWO_LEVEL needs SHARED_TAIL')
        self.I('sll', '$t0', '$t0', '2')
        self.I('addu', '$t0', '$t0', '$s3')
        self.I('lw', '$t0', '0($t0)')
        self.I('jr', '$t0')
        self.I('addu', '$s1', '$s1', '$s4')
        self.D('#endif')

    def lines(self):
        out = fill_delay(self.hot)
        for c in self.colds:
            out += fill_delay(c)
        return out


# ---------------------------------------------------------------- delay slots
def dest_src(op, args):
    if op in STORES:
        return None, [r for a in args for r in regs_in(a)]
    if op in ('beq', 'bne'):
        return None, regs_in(args[0]) + regs_in(args[1])
    if op in ('beqz', 'bnez', 'bgez', 'bltz', 'blez', 'bgtz', 'jr'):
        return None, regs_in(args[0])
    if op == 'jalr':
        return '$ra', regs_in(args[0])
    if op == 'bal':
        return '$ra', []
    if op in ('b', 'nop'):
        return None, []
    return args[0], [r for a in args[1:] for r in regs_in(a)]


LOADS = {'lb', 'lbu', 'lh', 'lhu', 'lw'}


def fill_delay(items, window=8):
    """Fill empty delay slots with an earlier instruction of the same basic
    block that the branch and the instructions in between do not depend on
    (jalr: only the instruction right before it)."""
    out = list(items)
    i = 0
    while i < len(out):
        it = out[i]
        if not (it[0] == 'i' and it[1] in BRANCHES and i + 1 < len(out) and out[i + 1] == ('i', 'nop', [])):
            i += 1
            continue
        _, bsrc = dest_src(it[1], it[2])
        pick = None
        between = []
        j = i - 1
        while j >= 0 and i - j <= window:
            x = out[j]
            if x[0] != 'i' or x[1] in BRANCHES or x[1] == 'nop':
                break
            if j >= 1 and out[j - 1][0] == 'i' and out[j - 1][1] in BRANCHES:
                break               # x is itself a delay slot
            d, srcs = dest_src(x[1], x[2])
            ok = d != '$gp' and (d is None or d not in bsrc)
            if it[1] == 'jalr':
                ok = ok and j == i - 1 and d not in ('$t9', '$ra')
            if ok:
                xmem = x[1] in LOADS or x[1] in STORES
                for y in between:
                    yd, ysrc = dest_src(y[1], y[2])
                    if d is not None and (d in ysrc or d == yd):
                        ok = False
                    if yd is not None and yd in srcs:
                        ok = False
                    if xmem and (y[1] in STORES or (x[1] in STORES and y[1] in LOADS)):
                        ok = False
                    if not ok:
                        break
            if ok:
                pick = j
                break
            if it[1] == 'jalr':
                break
            between.insert(0, x)
            j -= 1
        if pick is not None:
            x = out[pick]
            out[i + 1] = x
            del out[pick]
            continue            # re-examine from the same branch (now at i - 1)
        i += 1
    return out


def fmt(items):
    s = []
    for it in items:
        if it[0] == 'i':
            s.append('\t%s\t%s' % (it[1], ', '.join(it[2])) if it[2] else '\t' + it[1])
        elif it[0] == 'l':
            s.append(it[1] + ':')
        else:
            s.append(it[1])
    return s


# ---------------------------------------------------------------- body rewrites
ALIGN = [
    ('if (((int32_t) pc & 1) == 0) OpAddress = (*(uint16_t*) pc) + (pc[2] << 16); '
     'else OpAddress = *pc + ((*(uint16_t*) (pc + 1)) << 8);',
     'OpAddress = pc[0] + (pc[1] << 8) + (pc[2] << 16);'),
    ('if (((int32_t) pc & 1) == 0) OpAddress = ((*(uint16_t*) pc) + (pc[2] << 16) + ICPU.Registers.X.W) & 0xFFFFFF; '
     'else OpAddress = (*pc + ((*(uint16_t*) (pc + 1)) << 8) + ICPU.Registers.X.W) & 0xFFFFFF;',
     'OpAddress = (pc[0] + (pc[1] << 8) + (pc[2] << 16) + ICPU.Registers.X.W) & 0xFFFFFF;'),
]


def rewrite(body):
    # The aligned 24-bit operand fetch of cpuaddr.h: both arms read pc[0..2]
    # (little-endian) and compute the same value; one form.
    for old, new in ALIGN:
        body = body.replace(old, new)
    if 'uint16_t*' in body:
        die('unhandled (uint16_t*) operand fetch: ' + body[body.index('uint16_t*') - 60:][:160])
    return body


# ---------------------------------------------------------------- the file
def c_string_lines(lines):
    out = []
    for ln in lines:
        if ln.startswith('#'):
            out.append(ln)
        else:
            out.append(('"%s\\n"' % ln.replace('\\', '\\\\').replace('"', '\\"'))
                       .replace('@GEN_ASM_PAD@', '" GEN_ASM_STR(GEN_ASM_PAD) "')
                       .replace('@GEN_ASM_OFFPAD@', '" GEN_ASM_STR(GEN_ASM_OFFPAD) "'))
    return out


# r4: the masked-IRQ fast path of .Lga_full (IRQ_FAST).  With an IRQ pending
# while P.I is set (Star Fox: the GSU's IRQ), CPU.Flags stays IRQ_PENDING_FLAG
# and every instruction takes the full path, where gen_asm_full (first = 0)
# then does nothing but record the lockstep target: the SA-1 is not
# executing, the HBlank event is not due, no finishedFrame, NMI / SCAN_KEYS
# are clear, IRQCycleCount 1 -> 0 -> 1 (CheckFlag(IRQ)), and gen_sync()
# leaves dl = evdl = spc_rb = GEN_ASM_MIN.  When all of that holds (tested
# in that form below) the asm records the target itself (.Lga_fetch, the
# same entry SPC_TOP_BIASED writes: Cycles - spc_rb = $s1) and goes on; any
# other state takes the C path as before.  SPC_CATCHUP only (without it the
# full path runs APU_EXECUTE()).
IRQ_FAST = True


def irq_fast(I, L, D, C, amut, wait=False):
    """The masked-IRQ test; branches to .Lga_fullc (the C path) unless it holds.
    In: $t1 = CPU.Cycles, $t2 = gen_asm.evdl (from .Lga_next)."""
    D('#ifdef SPC_CATCHUP')
    I('lw', '$t3', '%d($s7)' % C['CPU.Flags'])
    I('addiu', '$t3', '$t3', str(-CONSTS['IRQ_PENDING_FLAG']))
    I('bnez', '$t3', '.Lga_fullc')
    I('lui', '$t5', str(ASM_MIN_HI))
    I('bne', '$t2', '$t5', '.Lga_fullc')          # evdl
    I('lw', '$t3', '%d($s7)' % C['CPU.IRQCycleCount'])
    if 'irq_nocnt' not in amut:
        I('addiu', '$t3', '$t3', '-1')
        I('bnez', '$t3', '.Lga_fullc')
    I('lbu', '$t3', '%d($s6)' % FIELDS['ICPU.Registers.PL'][1])
    if 'irq_noflag' not in amut:
        I('andi', '$t3', '$t3', str(IRQ_P))
        I('beqz', '$t3', '.Lga_fullc')
    I('lw', '$t3', '%d($s7)' % C['CPU.NextEvent'])
    I('slt', '$t3', '$t1', '$t3')
    if 'irq_noevent' not in amut:
        I('beqz', '$t3', '.Lga_fullc')
    I('lw', '$t4', '%got(gen_asm)($gp)')
    I('lw', '$t3', '%d($t4)' % GA['dl'])
    I('bne', '$t3', '$t5', '.Lga_fullc')
    I('lw', '$t4', '%got(spc_rb)($gp)')
    I('lw', '$t3', '0($t4)')
    if 'irq_norb' not in amut:
        I('bne', '$t3', '$t5', '.Lga_fullc')
    I('lw', '$t4', '%got(SA1)($gp)')
    I('lbu', '$t3', '%d($t4)' % SA1F['Executing'])
    if 'irq_nosa1' in amut:
        I('move', '$t3', '$zero')
    I('bnez', '$t3', '.Lga_fullc')
    D('#ifdef LAGFIX')
    I('lw', '$t4', '%got(finishedFrame)($gp)')
    D('#else')
    I('nop')
    D('#endif')
    D('#ifdef LAGFIX')
    I('lbu', '$t3', '0($t4)')
    I('bnez', '$t3', '.Lga_fullc')
    D('#endif')
    if wait:       # WAIT_SKIP: $t0 = gen_asm; now and then gen_ws(1)
        I('lw', '$t3', '%d($t0)' % GA['shut'])
        I('addiu', '$t3', '$t3', str(-WS_STEP))
        I('bltz', '$t3', '.Lga_wscall')
        I('addiu', '$a0', '$zero', '1')
        I('b', '.Lga_fetch')
        I('sw', '$t3', '%d($t0)' % GA['shut'])
        # the way of an event stays in the I-cache lines it had
        D('#if !defined(CPU_TRACE) && !defined(GEN_ASM_TORTURE)')
        D('	.org	gen_asm_run + %d' % WS_FULL)
        D('#endif')
    else:
        I('nop')
        I('b', '.Lga_fetch')
        I('nop')
    L('.Lga_fullc')
    D('#endif')


IRQ_P = 4       # CheckFlag(IRQ): P bit 2 (asserted in the glue)

# r4: the SA-1 step of .Lga_full (SA1_FAST).  In an SA-1 game the full path
# runs after every instruction while SA1.Executing (gen_sync's deadline is
# GEN_ASM_MIN), and gen_asm_full (first = 0) then runs S9xSA1MainLoop() and,
# most of the time, nothing else but the lockstep record.  The asm makes the
# S9xSA1MainLoop() call itself; then, when the rest of the full path would
# only record the target (HBlank not due, no finishedFrame, CPU.Flags == 0,
# SA1.Executing still set, dl = evdl = spc_rb = GEN_ASM_MIN: gen_sync()
# changes nothing), it records it (.Lga_fetch) after the reloads of
# .Lga_reload; otherwise it calls gen_asm_full(2), the full path without the
# SA-1 step.  SPC_CATCHUP only.
SA1_FAST = True


def sa1_fast(I, L, D, C, call, amut):
    D('#ifdef SPC_CATCHUP')
    I('lw', '$t4', '%got(gen_asm)($gp)')
    I('lw', '$t3', '%d($t4)' % GA['sa1'])
    I('beqz', '$t3', '.Lga_fullz')
    I('lw', '$t4', '%got(SA1)($gp)')
    I('lbu', '$t3', '%d($t4)' % SA1F['Executing'])
    I('beqz', '$t3', '.Lga_fullz')
    I('nop')
    call('S9xSA1MainLoop')
    I('lw', '$t3', '%d($s7)' % C['CPU.Flags'])
    if 'sa1_noflags' in amut:
        I('move', '$t3', '$zero')
    I('bnez', '$t3', '.Lga_full2')
    I('lw', '$t1', '%d($s7)' % C['CPU.Cycles'])
    I('lw', '$t3', '%d($s7)' % C['CPU.NextEvent'])
    I('slt', '$t3', '$t1', '$t3')
    I('beqz', '$t3', '.Lga_full2')
    I('lui', '$t5', str(ASM_MIN_HI))
    I('lw', '$t4', '%got(gen_asm)($gp)')
    I('lw', '$t3', '%d($t4)' % GA['dl'])
    I('bne', '$t3', '$t5', '.Lga_full2')
    I('lw', '$t3', '%d($t4)' % GA['evdl'])
    I('bne', '$t3', '$t5', '.Lga_full2')
    I('lw', '$t4', '%got(spc_rb)($gp)')
    I('lw', '$t3', '0($t4)')
    I('bne', '$t3', '$t5', '.Lga_full2')
    I('lw', '$t4', '%got(SA1)($gp)')
    I('lbu', '$t3', '%d($t4)' % SA1F['Executing'])
    if 'sa1_noexec' in amut:
        I('addiu', '$t3', '$zero', '1')
    I('beqz', '$t3', '.Lga_full2')
    D('#ifdef LAGFIX')
    I('lw', '$t4', '%got(finishedFrame)($gp)')
    I('lbu', '$t3', '0($t4)')
    I('bnez', '$t3', '.Lga_full2')
    D('#endif')
    I('lw', '$s0', '%d($s7)' % C['CPU.PC'])
    I('lw', '$s2', '%d($s7)' % C['CPU.PCBase'])
    I('lw', '$s4', '%d($s7)' % C['CPU.MemSpeed'])
    I('b', '.Lga_fetch')
    I('subu', '$s1', '$t1', '$t5')
    L('.Lga_full2')
    I('b', '.Lga_fullcall')
    I('addiu', '$a0', '$zero', '0' if 'sa1_twice' in amut else '2')
    L('.Lga_fullz')
    D('#endif')


SETTINGS_SHUTDOWN = 1   # offsetof(SSettings, Shutdown) (asserted in the glue)
WS_BASE = 992           # gen_asm_base - gen_asm_run without WAIT_SKIP
WS_STEP = 48
WS_FULL = 496           # .Lga_full's SA-1 test - gen_asm_run without WAIT_SKIP


def wait_path(I, L, D, C, call, amut):
    """-DWAIT_SKIP (round 10, source/frogos_wait.c): what follows an instruction that reached the deadline.  It replaces
    .Lga_next to .Lga_exit in the same room and calls gen_ws() when gen_asm.cnt goes below 0:
    - every return of gen_asm_full() takes 1: gen_ws(0) looks for a waiting loop, or goes on with one;
    - every instruction that irq_fast() lets through (an IRQ is pending, P.I masks it, nothing else to do) takes
      WS_STEP: gen_ws(1) puts the deadline back to CPU.NextEvent, so the instructions up to there run at full speed.
      CLI, PLP, RTI, REP then have to look for the IRQ themselves (WS_ICLEAR, .Lga_wst).
    gen_ws() returns 1 with the next instruction ready to run (its target recorded) and 0 when the work between two
    instructions is due."""
    IFL = '%d($s6)' % FIELDS['ICPU.Registers.PL'][1]
    L('.Lga_next')     # (step mode: dl = evdl = GEN_ASM_MIN)
    I('lw', '$t0', '%got(gen_asm)($gp)')
    I('lw', '$t1', '%d($t0)' % GA['dl'])
    I('lw', '$t4', '%d($sp)' % FR['mode'])
    I('lw', '$t2', '%d($t0)' % GA['evdl'])
    I('addu', '$t1', '$s1', '$t1')
    I('bnez', '$t4', '.Lga_stepexit')
    I('sw', '$t1', '%d($s7)' % C['CPU.Cycles'])
    I('sw', '$s0', '%d($s7)' % C['CPU.PC'])
    irq_fast(I, L, D, C, amut, True)
    sa1_fast(I, L, D, C, call, amut)
    I('move', '$a0', '$zero')
    L('.Lga_fullcall')
    call('gen_asm_full')
    I('bnez', '$v0', '.Lga_exit')
    I('lw', '$t0', '%got(gen_asm)($gp)')
    I('lw', '$t1', '%d($t0)' % GA['shut'])      # cnt
    I('addiu', '$t1', '$t1', '-1')
    I('bgez', '$t1', '.Lga_reload')
    I('sw', '$t1', '%d($t0)' % GA['shut'])
    I('b', '.Lga_wscall')
    I('move', '$a0', '$zero')


def wait_path2(I, L, D, C, call):
    """The rest of it, in the room of what only a CPU_TRACE build needs."""
    IFL = '%d($s6)' % FIELDS['ICPU.Registers.PL'][1]
    L('.Lga_wscall')
    I('sw', '$s3', '%d($t0)' % GA['tbl'])       # (the handlers keep the table in $s3 only)
    call('gen_ws')
    I('lw', '$t0', '%got(gen_asm)($gp)')
    I('bnez', '$v0', '.Lga_reload')
    I('lw', '$s3', '%d($t0)' % GA['tbl'])
    I('b', '.Lga_fullc')
    I('nop')
    # CLI, PLP, RTI, REP (WS_ICLEAR): $s0 = the next instruction, $t0 = its opcode
    D('#ifdef CPU_TRACE')
    L(WS_STUB)
    I('lw', '$t9', '%d($s7)' % C['CPU.Flags'])
    I('beqz', '$t9', '.Lga_fetch')
    I('lbu', '$t9', IFL)
    I('andi', '$t9', '$t9', str(IRQ_P))
    I('bnez', '$t9', '.Lga_fetch')
    D('#else')
    L('.Lga_wst2')
    I('andi', '$t9', '$t9', str(IRQ_P))
    I('bnez', '$t9', TAIL_LABEL.replace('@', '0'))
    D('#endif')
    I('lw', '$t1', '%got(gen_asm)($gp)')
    I('lw', '$t1', '%d($t1)' % GA['dl'])
    I('sw', '$s0', '%d($s7)' % C['CPU.PC'])
    I('addu', '$t1', '$s1', '$t1')
    I('b', '.Lga_fullc')
    I('sw', '$t1', '%d($s7)' % C['CPU.Cycles'])


def shared_code(amut=()):
    """Entry, the next / APU / full paths, H_EXT, trace trampolines, exit."""
    S = []

    def I(op, *args):
        S.append('\t%s\t%s' % (op, ', '.join(args)) if args else '\t' + op)

    def L(x):
        S.append(x + ':')

    def call(fn, ring=True):
        if ring:
            S.append('#ifdef SPC_CATCHUP')
            I('sw', RING, '%d($s6)' % ICPU_RP)
            S.append('#endif')
        S.append('#ifdef GEN_ASM_TORTURE')
        I('lw', '$at', '%%call16(%s)($gp)' % fn)
        I('lw', '$t9', '%call16(gen_asm_torture)($gp)')
        S.append('#else')
        I('lw', '$t9', '%%call16(%s)($gp)' % fn)
        S.append('#endif')
        I('jalr', '$t9')
        I('nop')
        I('lw', '$gp', '%d($sp)' % FR['gp'])
        if ring:
            S.append('#ifdef SPC_CATCHUP')
            I('lw', RING, '%d($s6)' % ICPU_RP)
            S.append('#endif')

    C = OFF_CPU
    S += ['\t.section\t.text.gen_asm_run,"ax",@progbits', '\t.align\t5', '\t.globl\tgen_asm_run',
          '\t.ent\tgen_asm_run', '\t.type\tgen_asm_run, @function', 'gen_asm_run:',
          '\t.frame\t$sp, %d, $ra' % FR['size'], '\t.mask\t0xc0ff0000, -4', '\t.cpload\t$25']
    I('addiu', '$sp', '$sp', str(-FR['size']))
    for i, r in enumerate(['$s0', '$s1', '$s2', '$s3', '$s4', '$s5', '$s6', '$s7', '$fp', '$ra']):
        I('sw', r, '%d($sp)' % (FR['regs'] + 4 * i))
    I('sw', '$gp', '%d($sp)' % FR['gp'])
    I('sw', '$a0', '%d($sp)' % FR['mode'])
    I('lw', '$s5', '%got(Memory)($gp)')
    I('addiu', '$s5', '$s5', str(MEM_BIAS))
    I('lw', '$s6', '%got(ICPU)($gp)')
    I('lw', '$s7', '%got(CPU)($gp)')
    S.append('#ifdef SPC_CATCHUP')
    I('lw', RING, '%d($s6)' % ICPU_RP)
    S.append('#endif')
    I('lw', '$fp', '%got(OpenBus)($gp)')
    for slot, lab in (('next', '.Lga_next'), ('fetch', '.Lga_fetch'), ('trbus', '.Lga_trbus')):
        I('lw', '$t0', '%%got(%s)($gp)' % lab)
        I('addiu', '$t0', '$t0', '%%lo(%s)' % lab)
        I('sw', '$t0', '%d($sp)' % FR[slot])
    I('lw', '$t0', '%got(gen_asm)($gp)')
    S.append('#ifdef WAIT_SKIP')      # gen_asm.shut's word is gen_asm.cnt
    I('lw', '$t1', '%got(Settings)($gp)')
    I('lbu', '$t1', '%d($t1)' % SETTINGS_SHUTDOWN)
    I('sw', '$t1', '%d($sp)' % FR['shut'])
    I('lw', '$t1', '%d($t0)' % GA['wbchk'])
    I('sw', '$t1', '%d($sp)' % FR['wbchk'])
    I('bnez', '$a0', '.Lga_step')
    I('lw', '$s3', '%d($t0)' % GA['tbl'])
    S.append('#else')
    I('lw', '$t1', '%d($t0)' % GA['shut'])
    I('sw', '$t1', '%d($sp)' % FR['shut'])
    I('lw', '$t1', '%d($t0)' % GA['wbchk'])
    I('sw', '$t1', '%d($sp)' % FR['wbchk'])
    I('lw', '$s3', '%d($t0)' % GA['tbl'])
    I('bnez', '$a0', '.Lga_step')
    I('nop')
    S.append('#endif')
    # loop mode: cpuexec.c's first "top:" pass
    I('addiu', '$a0', '$zero', '1')
    call('gen_asm_full')
    I('bnez', '$v0', '.Lga_exit')
    I('nop')
    L('.Lga_reload')
    I('lw', '$s0', '%d($s7)' % C['CPU.PC'])
    I('lw', '$s2', '%d($s7)' % C['CPU.PCBase'])
    I('lw', '$s4', '%d($s7)' % C['CPU.MemSpeed'])
    I('lw', '$t0', '%got(gen_asm)($gp)')
    I('lw', '$t1', '%d($s7)' % C['CPU.Cycles'])
    I('lw', '$t2', '%d($t0)' % GA['dl'])
    I('subu', '$s1', '$t1', '$t2')
    S.append('#ifdef SPC_CATCHUP')
    I('b', '.Lga_fetchnr')
    I('nop')
    L('.Lga_fetch')     # record the lockstep target of the next instruction
    I('sw', '$s1', '0(%s)' % RING)
    I('addiu', RING, RING, '4')
    S.append('#else')
    L('.Lga_fetch')
    S.append('#endif')
    L('.Lga_fetchnr')
    S.append('#ifdef CPU_TRACE')
    I('sw', '$s0', '%d($s7)' % C['CPU.PC'])
    I('lw', '$t0', '%got(gen_asm)($gp)')
    I('lw', '$t0', '%d($t0)' % GA['dl'])
    I('addu', '$t0', '$s1', '$t0')
    I('sw', '$t0', '%d($s7)' % C['CPU.Cycles'])
    call('gen_asm_trinsn')
    S.append('#endif')
    L('.Lga_dispatch')     # handlers are entered with $s0 = the opcode's address
    I('lbu', '$t0', '0($s0)')
    I('sw', '$s0', '%d($s7)' % C['CPU.PCAtOpcodeStart'])
    if TWO_LEVEL and TWO_PACKED:
        I('sll', '$t0', '$t0', '2')
        I('addu', ENT, '$t0', '$s3')
        I('lh', '$t0', '0(%s)' % ENT)
        I('addu', '$t0', '$t0', '$s3')
    elif TWO_LEVEL:
        I('sll', '$t0', '$t0', '3')
        I('addu', ENT, '$t0', '$s3')
        I('lw', '$t0', '0(%s)' % ENT)
    else:
        I('sll', '$t0', '$t0', '2')
        I('addu', '$t0', '$t0', '$s3')
        I('lw', '$t0', '0($t0)')
    I('jr', '$t0')
    I('addu', '$s1', '$s1', '$s4')
    # cyc >= deadline after an instruction
    if TWO_LEVEL:
        for k in range(NX_MAX, 0, -1):
            L('.Lga_nx%d' % k)
            I('b', '.Lga_next')
            I('addiu', '$s0', '$s0', str(k))
        L('.Lga_nx0')
    S.append('#ifdef WAIT_SKIP')
    wait_path(I, L, S.append, C, call, amut)
    S.append('#else')
    L('.Lga_next')     # (step mode: dl = evdl = GEN_ASM_MIN, the full path)
    I('lw', '$t0', '%got(gen_asm)($gp)')
    I('lw', '$t1', '%d($t0)' % GA['dl'])
    I('lw', '$t2', '%d($t0)' % GA['evdl'])
    I('addu', '$t1', '$s1', '$t1')
    I('slt', '$t3', '$t1', '$t2')
    I('beqz', '$t3', '.Lga_full')
    I('sw', '$t1', '%d($s7)' % C['CPU.Cycles'])
    # only the SPC700 is due: APU_EXECUTE() (SPC_CATCHUP: the ring is nearly full)
    call('gen_asm_apu')
    I('lw', '$t1', '%d($s7)' % C['CPU.Cycles'])
    I('b', '.Lga_fetch')
    I('subu', '$s1', '$t1', '$v0')
    L('.Lga_full')
    I('lw', '$t0', '%d($sp)' % FR['mode'])
    I('bnez', '$t0', '.Lga_stepexit')
    I('nop')
    I('sw', '$s0', '%d($s7)' % C['CPU.PC'])
    if IRQ_FAST:
        irq_fast(I, L, S.append, C, amut)
    if SA1_FAST:
        sa1_fast(I, L, S.append, C, call, amut)
    I('move', '$a0', '$zero')
    L('.Lga_fullcall')
    call('gen_asm_full')
    I('beqz', '$v0', '.Lga_reload')
    I('nop')
    S.append('#endif')
    L('.Lga_exit')
    for i, r in enumerate(['$s0', '$s1', '$s2', '$s3', '$s4', '$s5', '$s6', '$s7', '$fp', '$ra']):
        I('lw', r, '%d($sp)' % (FR['regs'] + 4 * i))
    I('jr', '$ra')
    I('addiu', '$sp', '$sp', str(FR['size']))
    # step mode (test harness): one instruction, then back
    S.append('#ifdef WAIT_SKIP')
    L('.Lga_stepexit')      # (CPU.Cycles is stored)
    I('b', '.Lga_exit')
    I('sw', '$s0', '%d($s7)' % C['CPU.PC'])
    wait_path2(I, L, S.append, C, call)
    # step mode (test/cpugen.c)
    L('.Lga_step')
    I('lw', '$s0', '%d($s7)' % C['CPU.PC'])
    I('lw', '$s2', '%d($s7)' % C['CPU.PCBase'])
    I('lw', '$s4', '%d($s7)' % C['CPU.MemSpeed'])
    I('lw', '$t1', '%d($s7)' % C['CPU.Cycles'])
    I('lw', '$t2', '%d($t0)' % GA['dl'])
    I('b', '.Lga_dispatch')
    I('subu', '$s1', '$t1', '$t2')
    S.append('#else')
    L('.Lga_step')
    I('lw', '$s0', '%d($s7)' % C['CPU.PC'])
    I('lw', '$s2', '%d($s7)' % C['CPU.PCBase'])
    I('lw', '$s4', '%d($s7)' % C['CPU.MemSpeed'])
    I('lw', '$t1', '%d($s7)' % C['CPU.Cycles'])
    I('lw', '$t2', '%d($t0)' % GA['dl'])
    I('b', '.Lga_dispatch')
    I('subu', '$s1', '$t1', '$t2')
    L('.Lga_stepexit')
    I('sw', '$s0', '%d($s7)' % C['CPU.PC'])
    I('lw', '$t0', '%got(gen_asm)($gp)')
    I('lw', '$t0', '%d($t0)' % GA['dl'])
    I('addu', '$t0', '$s1', '$t0')
    I('b', '.Lga_exit')
    I('sw', '$t0', '%d($s7)' % C['CPU.Cycles'])
    S.append('#endif')
    # trace trampoline: type in $at, address / value in the frame; keeps
    # every pool register
    L('.Lga_trbus')
    S.append('#if !defined(WAIT_SKIP) || defined(CPU_TRACE)')
    for i, r in enumerate(FULLPOOL + ['$ra']):
        I('sw', r, '%d($sp)' % (FR['trsave'] + 4 * i))
    S.append('#endif')
    I('sw', '$s0', '%d($s7)' % C['CPU.PC'])
    I('lw', '$t0', '%got(gen_asm)($gp)')
    I('lw', '$t0', '%d($t0)' % GA['dl'])
    I('addu', '$t0', '$s1', '$t0')
    I('sw', '$t0', '%d($s7)' % C['CPU.Cycles'])
    I('move', '$a0', '$at')
    I('lw', '$a1', '%d($sp)' % FR['tra'])
    I('lw', '$a2', '%d($sp)' % FR['trv'])
    call('gen_asm_trbus', ring=False)   # (the caller keeps the ring pointer)
    S.append('#if !defined(WAIT_SKIP) || defined(CPU_TRACE)')
    for i, r in enumerate(FULLPOOL + ['$ra']):
        I('lw', r, '%d($sp)' % (FR['trsave'] + 4 * i))
    S.append('#endif')
    I('jr', '$ra')
    I('nop')
    # the handler area
    # WAIT_SKIP: the shared code keeps its room, less the 12 bytes in front of the shared tail (tail_text): nothing behind it moves
    S += ['#if defined(WAIT_SKIP) && !defined(CPU_TRACE) && !defined(GEN_ASM_TORTURE)', '\t.org\tgen_asm_run + %d' % (WS_BASE - 12),
          '#else', '\t.align\t5', '#endif', '\t.globl\tgen_asm_base', 'gen_asm_base:']
    # H_EXT: ICPU.S9xOpcodes is none of the five tables
    S += ['\t.globl\tgen_asm_hext', 'gen_asm_hext:']
    I('addiu', '$s0', '$s0', '1')
    I('sw', '$s0', '%d($s7)' % C['CPU.PC'])
    I('lw', '$t0', '%got(gen_asm)($gp)')
    I('lw', '$t0', '%d($t0)' % GA['dl'])
    I('addu', '$t0', '$s1', '$t0')
    I('sw', '$t0', '%d($s7)' % C['CPU.Cycles'])
    call('gen_asm_ext')
    I('lw', '$t0', '%got(gen_asm)($gp)')
    I('lw', '$s3', '%d($t0)' % GA['tbl'])
    I('lw', '$s0', '%d($s7)' % C['CPU.PC'])
    I('lw', '$s2', '%d($s7)' % C['CPU.PCBase'])
    I('lw', '$s4', '%d($s7)' % C['CPU.MemSpeed'])
    I('lui', '$t1', str(ASM_MIN_HI))
    I('sw', '$t1', '%d($t0)' % GA['dl'])
    I('sw', '$t1', '%d($t0)' % GA['evdl'])
    I('lw', '$t2', '%d($s7)' % C['CPU.Cycles'])
    I('lw', '$t9', '%d($sp)' % FR['next'])
    I('jr', '$t9')
    I('subu', '$s1', '$t2', '$t1')
    return S


CHUNK = 24000           # instructions: 96 KiB, within a short branch of each other

# r4: the shipped (non-CPU_TRACE) dispatch tail of every handler is
#   bgez s1,_nx / lbu t0,K(s0) / b TAIL / addiu s0,s0,K     (K > 0)
#   bgez s1,_nx / lbu t0,0(s0) / b TAILb / sw s0,PCAtOpcodeStart(s7)  (K = 0)
# and TAIL (one copy at the start of each chunk, within a short branch of
# all its handlers) does the rest of the old inline tail, same instructions
# in the same order.  SHARED_TAIL = False restores the inline tail.
SHARED_TAIL = True
TAIL_LABEL = '.Lga_tail@'
TAIL_INSNS = 7           # n_insns() of tail_text (SPC_CATCHUP ones not counted)


# round 10 (-DWAIT_SKIP, source/frogos_wait.c): the opcode functions that can clear P.I
WS_ICLEAR = re.compile(r'Op(58|28|40|C2)')
WS_STUB = '.Lga_wst'


def tail_text(n):
    """The shared dispatch tail of chunk n (asm lines, as fmt())."""
    lab = TAIL_LABEL.replace('@', str(n))
    return ['\t.align\t2'] + ([
            # CLI, PLP, RTI, REP: an IRQ that is pending needs the full path once P.I is clear (shared_code's .Lga_wst2)
            '#if defined(WAIT_SKIP) && !defined(CPU_TRACE)', WS_STUB + ':',
            '\tlw\t$t9, %d($s7)' % OFF_CPU['CPU.Flags'], '\tbnez\t$t9, .Lga_wst2',
            '\tlbu\t$t9, %d($s6)' % FIELDS['ICPU.Registers.PL'][1], '#endif'] if n == 0 else []) + [lab + ':',
            '\tsw\t$s0, %d($s7)' % OFF_CPU['CPU.PCAtOpcodeStart'],
            lab + 'b:',
            '#ifdef SPC_CATCHUP',
            '\tsw\t$s1, 0(%s)' % RING, '\taddiu\t%s, %s, 4' % (RING, RING),
            '#endif',
            ] + (['\tsll\t$t0, $t0, 2', '\taddu\t%s, $t0, $s3' % ENT, '\tlh\t$t0, %d(%s)' % (TAIL_HALF, ENT), '\taddu\t$t0, $t0, $s3']
                 if TWO_LEVEL and TWO_PACKED else
                 ['\tsll\t$t0, $t0, 3', '\taddu\t%s, $t0, $s3' % ENT, '\tlw\t$t0, 0(%s)' % ENT] if TWO_LEVEL else
                 ['\tsll\t$t0, $t0, 2', '\taddu\t$t0, $t0, $s3', '\tlw\t$t0, 0($t0)']) + [
            '\tjr\t$t0', '\taddu\t$s1, $s1, $s4']


def mem_routines(amut):
    """The shared memory fast paths of one chunk (labels MEMR + name; MEMR's
    '@' becomes the chunk number).  Called by bal from the handlers:
    in $a0 the address (kept), $v0 the value of a write; out $v0 the value
    of a read.  They clobber $at, $t9, $v0, $v1 and nothing else (the
    expression pool is untouched; the SA-1 wait-byte path and the cycle
    counter use the pinned registers as the inline code did).  Return: to
    $ra (the call site's branch to its cold slow path) when the access is
    not a direct one, to $ra + 8 after doing it.  Same instructions in the
    same order as the r13 inline paths (Handler.mem_rd_inline,
    mem_wr_inline, setpcbase_inline) with k/p/t = $at/$v0 (or $v1)/$t9."""
    S = []

    def I(op, *args):
        S.append('\t%s\t%s' % (op, ', '.join(args)) if args else '\t' + op)

    def L(x):
        S.append(MEMR + x + ':')

    def blk(w):
        if w:
            I('srl', '$at', '$a0', '12')
        else:
            I('ext', '$at', '$a0', '12', '12')
        I('sll', '$t9', '$at', '2')
        I('addu', '$t9', '$t9', '$s5')

    def trace(typ, v, rek=None):
        S.append('#ifdef CPU_TRACE')
        I('sw', '$ra', '%d($sp)' % FR['rasave'])
        I('sw', '$a0', '%d($sp)' % FR['tra'])
        I('sw', v, '%d($sp)' % FR['trv'])
        I('addiu', '$at', '$zero', str(typ))
        I('sw', RING, '%d($s6)' % ICPU_RP)
        I('lw', '$t9', '%d($sp)' % FR['trbus'])
        I('jalr', '$t9')
        I('nop')
        I('lw', RING, '%d($s6)' % ICPU_RP)
        I('lw', '$ra', '%d($sp)' % FR['rasave'])
        if rek is not None:          # the trampoline clobbered $at (k)
            if rek:
                I('srl', '$at', '$a0', '12')
            else:
                I('ext', '$at', '$a0', '12', '12')
            I('addu', '$at', '$at', '$s5')
        S.append('#endif')

    def ret(last=None):
        I('addiu', '$ra', '$ra', '8')
        I('jr', '$ra')
        if last:
            I(*last)
        else:
            I('nop')

    S.append('\t.align\t2')
    L('slow')
    I('jr', '$ra')
    I('nop')
    for size in (1, 2):
        for w in (True, False):
            L('rd%d%s' % (8 * size, 'w' if w else 'g'))
            blk(w)
            I('lw', '$v0', '%d($t9)' % (MEM['Map'] - MEM_BIAS))
            if size == 2:
                I('andi', '$t9', '$a0', '0xfff')
                I('xori', '$t9', '$t9', '0xfff')
                I('beqz', '$t9', MEMR + 'slow')
            I('sltiu', '$t9', '$v0', str(MAP_LAST))
            I('bnez', '$t9', MEMR + 'slow')
            I('addu', '$at', '$at', '$s5')
            I('lbu', '$t9', '%d($at)' % (MEM['MemorySpeed'] - MEM_BIAS))
            I('lbu', '$at', '%d($at)' % (MEM['BlockIsRAM'] - MEM_BIAS))
            if size == 2:
                I('sll', '$t9', '$t9', '1')
            I('addu', '$s1', '$s1', '$t9')
            skip = 'rd%d%sk' % (8 * size, 'w' if w else 'g')
            I('beqz', '$at', MEMR + skip)
            if w:
                I('addu', '$v0', '$v0', '$a0')
            else:
                I('andi', '$t9', '$a0', '0xffff')
            if 'rd_nowait' not in amut or size == 2:
                I('lw', '$at', '%d($s7)' % OFF_CPU['CPU.PCAtOpcodeStart'])
                I('sw', '$at', '%d($s7)' % OFF_CPU['CPU.WaitAddress'])
            L(skip)
            if not w:
                I('addu', '$v0', '$v0', '$t9')
            if size == 1:
                last = ('lbu', '$v0', '0($v0)')
            else:
                I('lbu', '$t9', '1($v0)')
                I('lbu', '$v0', '0($v0)')
                I('sll', '$t9', '$t9', '8')
                last = ('or', '$v0', '$v0', '$t9')
            S.append('#ifdef CPU_TRACE')
            I(*last)
            trace(0x10 if size == 1 else 0x11, '$v0')
            ret()
            S.append('#else')
            ret(last)
            S.append('#endif')
    for size in (1, 2):
        for w in (True, False):
            n = 'wr%d%s' % (8 * size, 'w' if w else 'g')
            L(n)
            blk(w)
            I('lw', '$v1', '%d($t9)' % (MEM['WriteMap'] - MEM_BIAS))
            if size == 2 and 'wr16_split' not in amut:
                I('andi', '$t9', '$a0', '0xfff')
                I('xori', '$t9', '$t9', '0xfff')
                I('beqz', '$t9', MEMR + 'slow')
            I('sltiu', '$t9', '$v1', str(MAP_LAST))
            I('bnez', '$t9', MEMR + 'slow')
            I('addu', '$at', '$at', '$s5')
            trace(0x12 if size == 1 else 0x13, '$v0', w)
            I('sw', '$zero', '%d($s7)' % OFF_CPU['CPU.WaitAddress'])
            I('lbu', '$t9', '%d($at)' % (MEM['MemorySpeed'] - MEM_BIAS))
            if w:
                I('addu', '$v1', '$v1', '$a0')
            else:
                I('andi', '$at', '$a0', '0xffff')
                I('addu', '$v1', '$v1', '$at')
            if size == 2:
                I('sll', '$t9', '$t9', '1')
            I('addu', '$s1', '$s1', '$t9')
            I('lw', '$t9', '%d($sp)' % FR['wbchk'])
            I('bnez', '$t9', MEMR + n + 'b')
            I('nop')
            L(n + 'r')
            I('sb', '$v0', '0($v1)')
            if size == 2:
                I('srl', '$t9', '$v0', '8')
                ret(('sb', '$t9', '1($v1)'))
            else:
                ret()
            # SA-1 wait byte (getset.c's S9xSetByte / S9xSetWord fast branch)
            L(n + 'b')
            I('lw', '$t9', '%got(SA1)($gp)')
            I('lw', '$at', '%d($t9)' % SA1F['WaitByteAddress1'])
            I('beq', '$at', '$v1', MEMR + n + 'h')
            I('nop')
            I('lw', '$at', '%d($t9)' % SA1F['WaitByteAddress2'])
            I('bne', '$at', '$v1', MEMR + n + 'r')
            I('nop')
            L(n + 'h')
            I('lw', '$at', '%d($t9)' % SA1_OPCODES_OFF)
            I('sltu', '$at', '$zero', '$at')
            I('sb', '$at', '%d($t9)' % SA1F['Executing'])
            I('sw', '$zero', '%d($t9)' % SA1F['WaitCounter'])
            # force()
            I('lw', '$t9', '%got(gen_asm)($gp)')
            I('lw', '$at', '%d($t9)' % GA['dl'])
            I('addu', '$s1', '$s1', '$at')
            I('lui', '$at', str(ASM_MIN_HI))
            I('sw', '$at', '%d($t9)' % GA['dl'])
            I('sw', '$at', '%d($t9)' % GA['evdl'])
            I('b', MEMR + n + 'r')
            I('subu', '$s1', '$s1', '$at')
    for w in (True, False):
        L('pc%s' % ('w' if w else 'g'))
        blk(w)
        I('lw', '$v0', '%d($t9)' % (MEM['Map'] - MEM_BIAS))
        I('sltiu', '$t9', '$v0', str(MAP_LAST))
        I('bnez', '$t9', MEMR + 'slow')
        I('addu', '$at', '$at', '$s5')
        I('lbu', '$s4', '%d($at)' % (MEM['MemorySpeed'] - MEM_BIAS))
        if w:
            t2 = '$a0'
        else:
            I('andi', '$t9', '$a0', '0xffff')
            t2 = '$t9'
        I('sll', '$at', '$s4', '1')
        I('sw', '$s4', '%d($s7)' % OFF_CPU['CPU.MemSpeed'])
        I('sw', '$at', '%d($s7)' % OFF_CPU['CPU.MemSpeedx2'])
        I('sw', '$v0', '%d($s7)' % OFF_CPU['CPU.PCBase'])
        I('move', '$s2', '$v0')
        ret(('addu', '$s0', '$v0', t2))
    # the slow paths (the r13 per-site cold stubs, shared): getset.c through
    # the C glue.  In: $a0 the address, $v0 the value of a write, $v1 the
    # call site's pending pc offset, $ra = the call site + 8.  Every pool
    # register is saved (the stub does not know which are live).
    sv = [r for r in POOL] + ['$v1']
    for n, fn in (('rd8s', 'gen_asm_rd8'), ('rd16s', 'gen_asm_rd16'), ('wr8s', 'gen_asm_wr8'),
                  ('wr16s', 'gen_asm_wr16'), ('pcs', 'S9xSetPCBase')):
        L(n)
        I('sw', '$ra', '%d($sp)' % FR['rasave'])
        if 'stub_nosave' not in amut:
            for r in sv:
                I('sw', r, '%d($sp)' % (FR['save'] + 4 * FULLPOOL.index(r)))
        elif n != 'pcs':
            I('sw', '$v1', '%d($sp)' % (FR['save'] + 4 * FULLPOOL.index('$v1')))
        if n != 'pcs':
            # spill(): CPU.PC = pc + pcd, CPU.Cycles = cyc
            I('addu', '$at', '$s0', '$v1')
            I('sw', '$at', '%d($s7)' % OFF_CPU['CPU.PC'])
            I('lw', '$t9', '%got(gen_asm)($gp)')
            I('lw', '$t9', '%d($t9)' % GA['dl'])
            I('addu', '$at', '$s1', '$t9')
            I('sw', '$at', '%d($s7)' % OFF_CPU['CPU.Cycles'])
        if n.startswith('wr'):
            I('move', '$a1', '$a0')
            I('move', '$a0', '$v0')
        I('sw', RING, '%d($s6)' % ICPU_RP)
        S.append('#ifdef GEN_ASM_TORTURE')
        I('lw', '$at', '%%call16(%s)($gp)' % fn)
        I('lw', '$t9', '%call16(gen_asm_torture)($gp)')
        S.append('#else')
        I('lw', '$t9', '%%call16(%s)($gp)' % fn)
        S.append('#endif')
        I('jalr', '$t9')
        I('nop')
        I('lw', '$gp', '%d($sp)' % FR['gp'])
        I('lw', RING, '%d($s6)' % ICPU_RP)
        if 'stub_nosave' not in amut:
            for r in sv:
                I('lw', r, '%d($sp)' % (FR['save'] + 4 * FULLPOOL.index(r)))
        elif n != 'pcs':
            I('lw', '$v1', '%d($sp)' % (FR['save'] + 4 * FULLPOOL.index('$v1')))
        if n == 'pcs':
            I('lw', '$s0', '%d($s7)' % OFF_CPU['CPU.PC'])
            I('lw', '$s2', '%d($s7)' % OFF_CPU['CPU.PCBase'])
            I('lw', '$s4', '%d($s7)' % OFF_CPU['CPU.MemSpeed'])
        else:
            # reload(): pc = CPU.PC - pcd, cyc = CPU.Cycles
            I('lw', '$s0', '%d($s7)' % OFF_CPU['CPU.PC'])
            I('subu', '$s0', '$s0', '$v1')
            I('lw', '$at', '%d($s7)' % OFF_CPU['CPU.Cycles'])
            I('lw', '$t9', '%got(gen_asm)($gp)')
            I('lw', '$t9', '%d($t9)' % GA['dl'])
            I('subu', '$s1', '$at', '$t9')
        I('lw', '$ra', '%d($sp)' % FR['rasave'])
        ret()
    return S


def n_insns(items):
    """Instructions, not counting the -DSPC_CATCHUP ones (so that the layout,
    and the code, without it stay those of the generator without 0007; with
    it a chunk grows by under 10%, still within a short branch)."""
    n, skip = 0, False
    for x in items:
        if x[0] == 'd':
            if x[1] == '#ifdef SPC_CATCHUP':
                skip = True
            elif skip and x[1] == '#endif':
                skip = False
        elif x[0] == 'i' and not skip:
            n += 1
    return n


def build(bodies, tabs, used, macros, funcs, tables, consts, amut=(), order=None, place=None):
    """-> list of asm lines (without the C wrapper) and statistics.
    place (two-level only): [(routine name or 'gen_asm_tabs', gap bytes before it)], the text order of the hot
    routines and the dispatch tables with zero bytes between them (layout only; gen/place65816.txt)."""
    from gen_65816 import Expander  # noqa: E402  (same expansion as the C twin)
    sh = Shared(amut)
    global TAIL_HALF
    TAIL_HALF = 2 if 'two_tail' in sh.amut else 0
    sh.consts = consts
    ex = Expander(macros, funcs)
    lines = shared_code(amut)
    names = list(order) if order else list(used)
    stats = {'handlers': 0, 'hot': 0, 'cold': 0}
    # Layout: the handlers in `names` order (hottest first with --order), in
    # chunks of at most CHUNK instructions: the hot paths of a chunk back to
    # back, then their cold areas (short branches reach +-128 KiB).
    chunk_hot, chunk_cold, chunk_n = [], [], 0
    n_chunk = 0
    # TWO_LEVEL: the routines, compiled first (a routine that does not
    # compile with the shared-path pool leaves its opcodes one-level)
    two = {}        # opcode function -> (addressing routine name, operation routine name)
    routines = {}   # routine name -> Handler
    if TWO_LEVEL:
        import collections
        cand = {}
        for f in names:
            sp = split2(Parser(ex.expand(rewrite(bodies[f]))).stmts())
            if sp:
                cand[f] = (canon(sp[0]), canon(sp[1]))
        nb = collections.Counter(kb for ka, kb in cand.values())
        an, bn, bad = {}, {}, set()
        for f in names:
            if f not in cand or nb[cand[f][1]] < TWO_MIN_SHARE:
                continue
            ka, kb = cand[f]
            if ka in bad or kb in bad:
                continue
            try:
                if ka not in an:
                    sp = split2(Parser(ex.expand(rewrite(bodies[f]))).stmts())
                    h = Handler('A%d' % len(an), sh)
                    h.compile_addr(sp[0])
                    an[ka] = h.name
                    routines[h.name] = h
                if kb not in bn:
                    sp = split2(Parser(ex.expand(rewrite(bodies[f]))).stmts())
                    h = Handler('B%d' % len(bn), sh)
                    try:
                        h.compile(sp[1], pcd0=1 if 'two_pcd0' in sh.amut else 0)
                    except GenError as e:
                        if 'out of registers' not in str(e):
                            raise
                        sp = split2(Parser(ex.expand(rewrite(bodies[f]))).stmts())
                        h = Handler('B%d' % len(bn), sh, xpool=True)
                        h.compile(sp[1], pcd0=0)
                        stats.setdefault('xpool_names', []).append(h.name)
                    bn[kb] = h.name
                    routines[h.name] = h
            except GenError as e:
                if 'out of registers' not in str(e):
                    raise GenError('%s (two-level): %s' % (f, e))
                bad.add(kb if ka in an else ka)
                stats.setdefault('two_failed', []).append(f)
                continue
            two[f] = (an[ka], bn[kb])
        if 'two_bnext' in sh.amut:
            f = sorted(two)[len(two) // 2]
            two[f] = (two[f][0], sorted(set(v[1] for v in two.values()) - {two[f][1]})[0])
        if 'two_aswap' in sh.amut:      # LDA abs with LDA long's addressing routine
            two['OpADM1'] = (two['OpAFM1'][0], two['OpADM1'][1])
        stats['two'] = len(two)
        stats['two_a'] = len({v[0] for v in two.values()})
        stats['two_b'] = len({v[1] for v in two.values()})
        stats['two_users'] = {}
        for f, (ra, rb) in two.items():
            stats['two_users'].setdefault(ra, []).append(f)
            stats['two_users'].setdefault(rb, []).append(f)
    placed = {}     # place: routine name -> its lines, held back until all are known
    done = set()
    units = []
    for f in names:
        if f in two:
            units += [r for r in two[f] if r not in done]
            done.update(two[f])
        else:
            units.append(f)
    for f in units:
        if f in routines:
            h = routines[f]
            hot = fill_delay(h.hot)
        else:
          b = rewrite(bodies[f])
          b = ex.expand(b)
          try:
            stmts = Parser(b).stmts()
            h = Handler(f, sh)
            try:
                h.compile(stmts)
            except GenError as e:
                if 'out of registers' not in str(e) or h.inline:
                    raise
                try:
                    h = Handler(f, sh, xpool=True)
                    h.compile(Parser(b).stmts())
                    stats.setdefault('xpool_names', []).append(f)
                except GenError as e2:
                    if 'out of registers' not in str(e2):
                        raise
                    h = Handler(f, sh, inline=True)
                    h.compile(Parser(b).stmts())
                    stats['inline'] = stats.get('inline', 0) + 1
                    stats.setdefault('inline_names', []).append(f)
          except GenError as e:
            raise GenError('%s: %s' % (f, e))
          hot = fill_delay(h.hot)
        n_hot = n_insns(hot)
        cold_lines = []
        n_cold = 0
        for c in h.colds:
            cc = fill_delay(c)
            n_cold += n_insns(cc)
            cold_lines += fmt(cc)
        if n_hot + n_cold > CHUNK:
            raise GenError('%s: %d instructions' % (f, n_hot + n_cold))
        if chunk_n + n_hot + n_cold > CHUNK:
            lines += chunk_hot + chunk_cold
            chunk_hot, chunk_cold, chunk_n = [], [], 0
            n_chunk += 1
        if SHARED_TAIL and not chunk_hot:
            chunk_hot = tail_text(n_chunk)
            chunk_n = TAIL_INSNS
            if SHARED_MEM:
                mr = mem_routines(sh.amut)
                chunk_hot += [x.replace(MEMR, MEMR.replace('@', str(n_chunk))) for x in mr]
                chunk_n += sum(1 for x in mr if x.startswith('\t') and not x.startswith('\t.'))
        tl = TAIL_LABEL.replace('@', str(n_chunk))
        ml = MEMR.replace('@', str(n_chunk))
        n_head = len(chunk_hot)
        chunk_hot += ['\t.align\t2', 'GA_%s:' % f] + [x.replace(TAIL_LABEL, tl).replace(MEMR, ml) for x in fmt(hot)]
        chunk_cold += [x.replace(TAIL_LABEL, tl).replace(MEMR, ml) for x in cold_lines]
        chunk_n += n_hot + n_cold
        if place:
            placed[f] = chunk_hot[n_head:]
            del chunk_hot[n_head:]
        stats['handlers'] += 1
        if f in routines:
            stats.setdefault('two_sizes', {})[f] = n_hot
        stats['hot'] += n_hot
        stats['cold'] += n_cold
    packed = TWO_LEVEL and TWO_PACKED
    if packed:
        # the dispatch tables, in the text between the hot and the cold code:
        # per opcode two signed 16-bit offsets from the row (one-level: the
        # handler and 0); row 5 is H_EXT.  No relocations, no fill at run time.
        if n_chunk:
            die('TWO_PACKED: one chunk only')
        # Typed as an object with its size, and gen_asm_cold restarts the code, so
        # that a disassembler (tools/audit.sh, test/audit-r2.sh) takes these bytes
        # and only these for data.
        n_head = len(chunk_hot)
        chunk_hot += ['\t.type\tgen_asm_tabs, @object', '\t.size\tgen_asm_tabs, %d' % (1024 * len(tables) + 1024),
                      '\t.align\t4', '\t.globl\tgen_asm_tabs', 'gen_asm_tabs:']
        over = {}
        if 'two_mswap' in sh.amut:      # LDA dp in the M1X1 row with the 16-bit operation
            over['M1X1', 0xA5] = (two['OpA5M1'][0], two['OpA5M0'][1])
        for ti, t in enumerate(tables):
            row = '(gen_asm_tabs + %d)' % (1024 * ti)
            for i in range(0, 256, 4):
                chunk_hot.append('\t.half\t' + ', '.join(
                    ('GA_%s - %s, GA_%s - %s' % (over.get((t, k), two[f])[0], row, over.get((t, k), two[f])[1], row)) if f in two else
                    ('GA_%s - %s, 0' % (f, row)) for k, f in enumerate(tabs[t][i:i + 4], i)))
        chunk_hot += ['\t.rept\t256', '\t.half\tgen_asm_hext - (gen_asm_tabs + %d), 0' % (1024 * len(tables)), '\t.endr',
                      '\t.type\tgen_asm_cold, @function', 'gen_asm_cold:']
        if place:
            placed['gen_asm_tabs'] = chunk_hot[n_head:]
            del chunk_hot[n_head:]
            if sorted(placed) != sorted(n for n, g in place):
                die('the placement list does not name exactly the routines of this core: %s' %
                    ' '.join(sorted(set(placed) ^ {n for n, g in place})))
            # the gaps: only in the shipped form (the trace and torture builds have longer routines, and a table
            # entry reaches 32 KiB); placement never changes what runs
            chunk_hot += ['#if defined(CPU_TRACE) || defined(GEN_ASM_TORTURE)', '\t.set\tgen_asm_gap, 0', '#else',
                          '\t.set\tgen_asm_gap, 1', '#endif']
            for n, g in place:
                if g % 4 or not 0 <= g < 8192:
                    die('placement list: %s: gap %d' % (n, g))
                p = placed[n]
                if g:
                    chunk_hot += ['\t.align\t2', '\t.space\t%d * gen_asm_gap' % g]
                    if p[0] == '\t.align\t2':
                        p = p[1:]
                chunk_hot += p
            stats['gaps'] = sum(g for n, g in place)
    elif place:
        die('a placement list needs the two-level core')
    lines += chunk_hot + chunk_cold
    lines += ['#ifdef GEN_ASM_PAD', '\t.space\t@GEN_ASM_PAD@', '#endif']
    lines += ['\t.end\tgen_asm_run', '\t.size\tgen_asm_run, .-gen_asm_run']
    # offset tables (WAIT_SKIP: the recorder's opcode classes in the same room, the offsets are not needed)
    if packed:
        lines += ['\t.section\t.rodata.gen_asm_off,"a",@progbits', '#ifdef WAIT_SKIP', '\t.align\t2', '\t.globl\tws_class', '\t.type\tws_class, @object', 'ws_class:']
        wc = ws_classes()
        lines += ['\t.byte\t' + ', '.join('%d' % x for x in wc[i:i + 16]) for i in range(0, 256, 16)]
        lines += ['\t.space\t%d' % (4 * 256 * len(tables) - 256), '\t.size\tws_class, %d' % (4 * 256 * len(tables)), '#else']
    lines += [] if packed else ['\t.section\t.rodata.gen_asm_off,"a",@progbits']
    lines += ['\t.align\t2', '\t.globl\tgen_asm_off',
              '\t.type\tgen_asm_off, @object', 'gen_asm_off:']
    for t in tables:
        for i in range(0, 256, 4):
            if packed:     # (prototype: the round-4 table and gen_asm_jt stay, unused, so that no data moves)
                lines.append('\t.word\t' + ', '.join('GA_%s - gen_asm_base' % (two[f][0] if f in two else f) for f in tabs[t][i:i + 4]))
            elif TWO_LEVEL:
                lines.append('\t.word\t' + ', '.join(
                    ('GA_%s - gen_asm_base, GA_%s - gen_asm_base' % two[f]) if f in two else
                    ('GA_%s - gen_asm_base, 0' % f) for f in tabs[t][i:i + 4]))
            else:
                lines.append('\t.word\t' + ', '.join('GA_%s - gen_asm_base' % f for f in tabs[t][i:i + 4]))
    if TWO_LEVEL and not packed:
        # -DGEN_ASM_OFFPAD=N: N zero bytes after the table (layout: later .rodata keeps its D-cache sets)
        lines += ['#ifdef GEN_ASM_OFFPAD', '\t.space\t@GEN_ASM_OFFPAD@', '#endif']
    lines.append('\t.size\tgen_asm_off, .-gen_asm_off' if TWO_LEVEL and not packed else '\t.size\tgen_asm_off, %d' % (4 * 256 * len(tables)))
    if packed:
        lines.append('#endif')
    return lines, stats


# WAIT_SKIP: what the recorder (source/frogos_wait.c) knows of an opcode: the way to its address (low 5 bits, WS_AM in
# that file, same order) and 32 = reads, 64 = writes, 128 = a branch with cpuops.c's CPUShutdown().  X: not recorded.
WS_AM = 'X N RP D DX DY A AX AY L LX PS PL JS RS JL RL IX IY IL'.split()
WS_OPS = """N 0 0A 18 1A 1B 2A 38 3A 3B 4A 5B 6A 7B 88 8A 98 9A 9B A8 AA B8 BA BB C8 CA D8 E8 EB EA 82 4C 5C 09 29 49 69 89 A9 A2 A0 C9 E9 E0 C0
N 4 10 30 50 70 80 90 B0 D0 F0
RP 0 C2 E2
D 1 05 25 45 65 A5 C5 E5 24 A4 A6 C4 E4
D 2 85 84 86 64
D 3 06 26 46 66 C6 E6 04 14
DX 1 15 35 55 75 B5 D5 F5 34 B4
DX 2 95 94 74
DX 3 16 36 56 76 D6 F6
DY 1 B6
DY 2 96
A 1 0D 2D 4D 6D AD CD ED 2C AC AE CC EC
A 2 8D 8C 8E 9C
A 3 0E 2E 4E 6E CE EE 0C 1C
AX 1 1D 3D 5D 7D BD DD FD 3C BC
AX 2 9D 9E
AX 3 1E 3E 5E 7E DE FE
AY 1 19 39 59 79 B9 D9 F9 BE
AY 2 99
L 1 AF CF 0F 2F 4F 6F EF
L 2 8F
LX 1 BF DF 1F 3F 5F 7F FF
LX 2 9F
PS 2 48 DA 5A 08 8B 4B 0B
PL 1 68 FA 7A 2B AB 28
JS 2 20
RS 1 60
JL 2 22
RL 1 6B
IX 1 01 21 41 61 A1 C1 E1
IX 2 81
IY 1 11 31 51 71 B1 D1 F1 12 32 52 72 B2 D2 F2
IY 2 91 92
IL 1 07 27 47 67 A7 C7 E7 17 37 57 77 B7 D7 F7
IL 2 87 97"""


def ws_classes():
    t = [0] * 256
    for ln in WS_OPS.split('\n'):
        am, k, *ops = ln.split()
        for o in ops:
            if t[int(o, 16)]:
                die('WS_OPS: opcode %s twice' % o)
            t[int(o, 16)] = WS_AM.index(am) | int(k) << 5
    return t


# ---------------------------------------------------------------- the C side
TORTURE = r'''
#ifdef GEN_ASM_TORTURE
	.pushsection	.text.gen_asm_torture,"ax",@progbits
	.align	2
	.globl	gen_asm_torture
	.ent	gen_asm_torture
	.set	push
	.set	noreorder
	.set	noat
gen_asm_torture:
	addiu	$sp, $sp, -32
	sw	$ra, 28($sp)
	sw	$at, 24($sp)
@T1@
	lui	$gp, 0x5a5a
	lw	$t9, 24($sp)
	jalr	$t9
	nop
@T2@
	lui	$gp, 0x5a5b
	lui	$at, 0xa5a5
	lui	$t9, 0xa5a6
	lw	$ra, 28($sp)
	jr	$ra
	addiu	$sp, $sp, 32
	.set	pop
	.end	gen_asm_torture
	.popsection
#endif
'''


def torture_text():
    t1 = []
    t2 = []
    for i, r in enumerate(['$t0', '$t1', '$t2', '$t3', '$t4', '$t5', '$t6', '$t7', '$t8', '$v0', '$v1']):
        t1 += ['\tlui\t%s, 0x%x' % (r, 0xdead + i), '\tori\t%s, %s, 0x%x' % (r, r, 0x10 + i)]
    for i, r in enumerate(['$t0', '$t1', '$t2', '$t3', '$t4', '$t5', '$t6', '$t7', '$t8', '$a0', '$a1', '$a2', '$a3']):
        t2 += ['\tlui\t%s, 0x%x' % (r, 0xbeef + i), '\tori\t%s, %s, 0x%x' % (r, r, 0x20 + i)]
    return TORTURE.replace('@T1@', '\n'.join(t1)).replace('@T2@', '\n'.join(t2))


GLUE_HEAD = r'''#include "../copyright"

/* cpu_gen_asm.c: GENERATED by cores/snes9x2005/gen/gen_65816.py
 * (asm65816.py back end) from cpuops.c, cpuaddr.h, cpumacro.h, cpuexec.h and
 * 65c816.h (sha1 %(sha)s).  Do not edit; regenerate.
 *
 * -DCPU_GEN_ASM: S9xMainLoop() is gen_asm_run(), a MIPS32r1 interpreter
 * compiled from the same handler bodies and SOpcodes tables as the C twin
 * (cpu_gen.c, -DCPU_GEN; with CPU_GEN_ASM it compiles to nothing): same bus
 * accesses in the same order, same CPU.Cycles increments, same flags, same
 * NMI/IRQ, HBlank, WAI/STP/shutdown and APU lockstep behaviour; the
 * between-instruction work and the slow bus paths are the C functions below.
 * With the overclock option on, cpuexec.c's S9xMainLoop (S9xMainLoop_Orig)
 * runs instead.  -DCPU_GEN_ASM_STEP adds cpu_gen_step() (test harness).
 * -DGEN_ASM_TORTURE (test harness): every C call made by the asm goes through
 * gen_asm_torture, which trashes all caller-saved registers, $gp and $at.
 * %(stats)s
 * -DSPC_CATCHUP (with 0007): the SPC700 lockstep becomes spc_catchup.c's
 * catch-up (see SPC_CATCHUP below).
 * Without CPU_GEN_ASM this file is empty.
 */
#if defined(CPU_GEN_ASM)
/* -DGEN_ASM_PAD=N (round 4): N zero bytes at the end of gen_asm_run (never
 * executed), so that a smaller core keeps every later unit of the layout
 * order at its old address modulo 8 KiB (FROG2000_DEFS sets it). */
#define GEN_ASM_STR2(x) #x
#define GEN_ASM_STR(x) GEN_ASM_STR2(x)
#include "snes9x.h"
#include "memmap.h"
#include "cpuops.h"
#include "ppu.h"
#include "cpuexec.h"
#include "gfx.h"
#include "apu.h"
#include "dma.h"
#include "fxemu.h"
#include "sa1.h"
#ifdef SPC_CATCHUP
#include "spc_catchup.h"   /* 0007 */
#endif
#include <stddef.h>
#include <stdint.h>

#if defined(SA1_OPCODES) || defined(USE_BLARGG_APU) || defined(MSB_FIRST) || !defined(__mips__) || \
    !defined(__mips_soft_float) || _MIPS_SIM != _ABIO32
#error "cpu_gen_asm.c is for the main 65816, the Snes9x APU, mipsel o32 (SF2000)"
#endif

/* ONE_CYCLE / TWO_CYCLES (snes9x.h) mix int and unsigned, as everywhere. */
#pragma GCC diagnostic ignored "-Wsign-compare"

/* The layout gen_asm_run was generated for (asm65816.py). */
%(asserts)s

/* "minus infinity" for the asm's biased cycle counter (s1 = cyc - dl, kept
 * free of overflow; cycle counts stay far above it). */
#define GEN_ASM_MIN (-0x40000000L)

#ifdef SPC_CATCHUP
/* -DSPC_CATCHUP (0007): instead of running the SPC700 at the deadline, the
 * asm records every lockstep target (the cycle at the start of each
 * instruction, as cyc - gen_asm.dl) at *$ra++, the ring of spc_catchup.c;
 * $ra lives in ICPU.UNUSED1 (SPC_RP) across C calls.  The ring needs no
 * bound on the deadline (spc_catchup.h: at most one scanline of entries
 * between two syncs), and every change of gen_asm.dl made here is passed to
 * spc_set_bias(), which replays the entries of the old deadline first
 * (FORCE / H_EXT set it in the asm, but no entry is recorded before the
 * full path, which records its own target with the bias C knows). */
_Static_assert(offsetof(SICPU, UNUSED1) == %(icpu_rp)d && sizeof(ICPU.UNUSED1) == 4, "ICPU.UNUSED1");
_Static_assert(SPC_RING - SPC_RING_SLACK > 1364, "SPC_RING: one scanline (SNES_CYCLES_PER_SCANLINE) of entries");
#endif

typedef struct
{
   long     dl;      /* deadline: the asm dispatches while cyc < dl */
   long     evdl;    /* CPU.NextEvent, or GEN_ASM_MIN when the full path is due */
   void**   tbl;     /* gen_asm_jt[k] for ICPU.S9xOpcodes */
#ifdef WAIT_SKIP
   int32_t  cnt;     /* returns of gen_asm_full() until the next gen_ws(0) (frogos_wait.c) */
#else
   int32_t  shut;    /* Settings.Shutdown (memmap.c sets it at ROM load) */
#endif
   int32_t  wbchk;   /* an SA-1 WaitByte address is set (likewise) */
   int32_t  sa1;     /* gen_sa1 (r4: the asm's SA-1 step, .Lga_full) */
} gen_asm_t;
_Static_assert(offsetof(gen_asm_t, dl) == %(ga_dl)d && offsetof(gen_asm_t, evdl) == %(ga_evdl)d &&
               offsetof(gen_asm_t, tbl) == %(ga_tbl)d &&
#ifdef WAIT_SKIP
               offsetof(gen_asm_t, cnt) == %(ga_shut)d && offsetof(SSettings, Shutdown) == 1 &&
#else
               offsetof(gen_asm_t, shut) == %(ga_shut)d &&
#endif
               offsetof(gen_asm_t, wbchk) == %(ga_wbchk)d && offsetof(gen_asm_t, sa1) == %(ga_sa1)d, "gen_asm_t");

gen_asm_t gen_asm;
void* gen_asm_jt[6][256];
#ifdef WAIT_SKIP
#ifndef SPC_CATCHUP
#error "WAIT_SKIP needs SPC_CATCHUP"
#endif
#include "frogos_wait.h"
static bool gen_sa1, gen_sfx;
bool gen_asm_room;   /* (gen_asm_ready's byte) */
#else
static bool gen_asm_ready, gen_sa1, gen_sfx;
#endif
#ifdef CPU_GEN_ASM_STEP
static bool gen_asm_stepping;
#endif

extern const int32_t gen_asm_off[5][256];   /* handler - gen_asm_base */
extern char gen_asm_base[], gen_asm_hext[];
void gen_asm_run(int mode);                 /* 0: S9xMainLoop, 1: one instruction */
void S9xMainLoop_Orig(void);                /* cpuexec.c's S9xMainLoop (0004) */

/* Called from gen_asm_run only. */
uint8_t gen_asm_rd8(uint32_t a);
uint16_t gen_asm_rd16(uint32_t a);
void gen_asm_wr8(uint8_t v, uint32_t a);
void gen_asm_wr16(uint16_t v, uint32_t a);
long gen_asm_apu(void);
void gen_asm_apu_idle(void);
void gen_asm_ext(void);
int gen_asm_full(int first);
void gen_asm_trbus(uint32_t t, uint32_t a, uint32_t v);
void gen_asm_trinsn(void);

/* cpu_gen.c's gen_sync(): the bounds of the between-instruction work. */
#ifdef SPC_CATCHUP
static inline __attribute__((always_inline)) void gen_sync(void)
#else
static void gen_sync(void)
#endif
{
   long d = CPU.NextEvent;
   if (CPU.Flags || (gen_sa1 && SA1.Executing)
#ifdef LAGFIX
       || finishedFrame
#endif
      )
      d = GEN_ASM_MIN;
   gen_asm.evdl = d;
#ifndef SPC_CATCHUP   /* (SPC_CATCHUP: the ring needs no bound, see spc_catchup.h) */
   if (IAPU.APUExecuting && APU.Cycles < d)
      d = APU.Cycles;
#endif
   gen_asm.dl = d;
#ifdef CPU_GEN_ASM_STEP
   if (gen_asm_stepping)   /* .Lga_next then takes the full path, which returns */
      gen_asm.dl = gen_asm.evdl = GEN_ASM_MIN;
#endif
#ifdef SPC_CATCHUP
   spc_set_bias((int32_t) gen_asm.dl);
#endif
}

/* getset.c's accessors for everything that is not a plain Map / WriteMap
 * pointer, then gen_sync() (cpu_gen.c's gen_*_slow). */
uint8_t gen_asm_rd8(uint32_t a)
{
   uint8_t v = S9xGetByte(a);
   gen_sync();
   return v;
}
uint16_t gen_asm_rd16(uint32_t a)
{
   uint16_t v = S9xGetWord(a);
   gen_sync();
   return v;
}
void gen_asm_wr8(uint8_t v, uint32_t a)
{
   S9xSetByte(v, a);
   gen_sync();
}
void gen_asm_wr16(uint16_t v, uint32_t a)
{
   S9xSetWord(v, a);
   gen_sync();
}

/* cpu_gen.c's gen_apu_execute(): APU_EXECUTE(), then the new deadline. */
long gen_asm_apu(void)
{
   long d = gen_asm.evdl;
#ifdef SPC_CATCHUP
   /* (not reached: with SPC_CATCHUP gen_asm.dl is gen_asm.evdl) */
   spc_sync();
   spc_set_bias((int32_t) d);
#else
   APU_EXECUTE();
   if (IAPU.APUExecuting && APU.Cycles < d)
      d = APU.Cycles;
#endif
   gen_asm.dl = d;
   return d;
}

/* cpuops.c's shutdown idle loop (cpu_gen.c's gen_apu_idle). */
void gen_asm_apu_idle(void)
{
#ifdef SPC_CATCHUP
   /* the handler tested IAPU.APUExecuting before the replay */
   spc_sync();
   if (!IAPU.APUExecuting)
      return;
#endif
   ICPU.CPUExecuting = false;
   do
   {
      APU_EXECUTE1();
   } while (APU.Cycles < CPU.NextEvent);
   ICPU.CPUExecuting = true;
}

static void gen_asm_sync_tbl(void)
{
   SOpcodes* o = ICPU.S9xOpcodes;
   gen_asm.tbl = gen_asm_jt[o == S9xOpcodesM1X1 ? 1 : o == S9xOpcodesE1 ? 0 : o == S9xOpcodesM1X0 ? 2 :
                            o == S9xOpcodesM0X0 ? 4 : o == S9xOpcodesM0X1 ? 3 : 5];
}

/* H_EXT: ICPU.S9xOpcodes is none of the five tables. */
void gen_asm_ext(void)
{
   (*ICPU.S9xOpcodes[CPU.PC[-1]].S9xOpcode)();
   gen_asm_sync_tbl();
}

void gen_asm_trbus(uint32_t t, uint32_t a, uint32_t v)
{
#ifdef CPU_TRACE
   if (frogos_trace_on)
      frogos_trace_bus(t, a, v);
#else
   (void) t;
   (void) a;
   (void) v;
#endif
}

void gen_asm_trinsn(void)
{
#ifdef CPU_TRACE
   if (frogos_trace_on)
      frogos_trace_cpu_insn();
#endif
}

/* cpu_gen.c's S9xMainLoop between two instructions (cpuexec.c's
 * S9xMainLoop_{SA1,NoSA1}_{SFX,NoSFX}, -DLAGFIX structure): first = 1: the
 * entry ("top:"); 0: after an instruction that reached the deadline with
 * the full path due; 2: the same after the asm ran the SA-1 step itself
 * (r4, .Lga_full).  CPU.PC / CPU.Cycles are current.  Returns 1 to leave
 * S9xMainLoop, else 0 with gen_asm.dl / evdl set (gen_sync). */
int gen_asm_full(int first)
{
   if (first != 1)
   {
      if (first == 0 && gen_sa1 && SA1.Executing)
         S9xSA1MainLoop();
      if (CPU.Cycles >= CPU.NextEvent)
      {
         if (gen_sfx)
            S9xDoHBlankProcessing_SFX();
         else
            S9xDoHBlankProcessing_NoSFX();
      }
#ifdef LAGFIX
      if (finishedFrame)
         goto loop_break;
#endif
   }
top:
#ifdef SPC_CATCHUP
   SPC_TOP_BIASED();
#else
   APU_EXECUTE();
#endif
   if (CPU.Flags)
   {
      if (CPU.Flags & NMI_FLAG)
      {
         if (--CPU.NMICycleCount == 0)
         {
            CPU.Flags &= ~NMI_FLAG;
            if (CPU.WaitingForInterrupt)
            {
               CPU.WaitingForInterrupt = false;
               CPU.PC++;
            }
            S9xOpcode_NMI();
         }
      }

      if (CPU.Flags & IRQ_PENDING_FLAG)
      {
         if (CPU.IRQCycleCount == 0)
         {
            if (CPU.WaitingForInterrupt)
            {
               CPU.WaitingForInterrupt = false;
               CPU.PC++;
            }
            if (CPU.IRQActive && !Settings.DisableIRQ)
            {
               if (!CheckFlag(IRQ))
                  S9xOpcode_IRQ();
            }
            else
               CPU.Flags &= ~IRQ_PENDING_FLAG;
         }
         else if (--CPU.IRQCycleCount == 0 && CheckFlag(IRQ))
            CPU.IRQCycleCount = 1;
      }
      if (CPU.Flags & SCAN_KEYS_FLAG)
         goto loop_break;
   }
   gen_sync();
   return 0;

loop_break:
#ifdef SPC_CATCHUP
   spc_sync();
#endif
   ICPU.Registers.PC = CPU.PC - CPU.PCBase;
   IAPU.Registers.PC = IAPU.PC - IAPU.RAM;
#ifdef LAGFIX
   if (!finishedFrame)
   {
      S9xPackStatus();
      S9xAPUPackStatus();
      CPU.Flags &= ~SCAN_KEYS_FLAG;
      goto top;
   }
   finishedFrame = false;
   return 1;
#else
   S9xPackStatus();
   S9xAPUPackStatus();
   CPU.Flags &= ~SCAN_KEYS_FLAG;
   return 1;
#endif
}

static void gen_asm_prepare(void)
{
#ifndef WAIT_SKIP   /* (WAIT_SKIP: gen_asm_jt's room is frogos_wait.c's table) */
   if (!gen_asm_ready)
   {
      int t, i;
      for (t = 0; t < 5; t++)
         for (i = 0; i < 256; i++)
            gen_asm_jt[t][i] = gen_asm_base + gen_asm_off[t][i];
      for (i = 0; i < 256; i++)
         gen_asm_jt[5][i] = gen_asm_hext;
      gen_asm_ready = true;
   }
   /* memmap.c sets these at ROM load only. */
   gen_asm.shut = Settings.Shutdown;
#endif
   gen_asm.wbchk = SA1.WaitByteAddress1 != NULL || SA1.WaitByteAddress2 != NULL;
   gen_asm_sync_tbl();
}

void S9xMainLoop(void)
{
   /* The handlers are specialised for the unclocked ONE_CYCLE / TWO_CYCLES
    * (libretro.c's check_variables() changes them only between frames). */
   if (ONE_CYCLE != 6u || TWO_CYCLES != 12u)
   {
      S9xMainLoop_Orig();
      return;
   }
   gen_asm_prepare();
#ifdef WAIT_SKIP
   WS_ENTER();
#endif
   gen_sa1 = Settings.SA1;
   gen_asm.sa1 = gen_sa1;
   gen_sfx = Settings.SuperFX;
#ifdef SPC_CATCHUP
   SPC_ENTER();
   gen_asm_run(0);
   SPC_LEAVE();
#else
   gen_asm_run(0);
#endif
}

#ifdef CPU_GEN_ASM_STEP
/* One instruction (what one turn of the original loop does after its Flags
 * test), for test/cpugen.c.  Overclocked: the original handler. */
void cpu_gen_step(void)
{
   if (ONE_CYCLE != 6u || TWO_CYCLES != 12u)
   {
      CPU.PCAtOpcodeStart = CPU.PC;
      CPU.Cycles += CPU.MemSpeed;
      (*ICPU.S9xOpcodes[*CPU.PC++].S9xOpcode)();
      return;
   }
   gen_asm_prepare();
   gen_sa1 = false;
   gen_asm.sa1 = 0;
   gen_asm.dl = gen_asm.evdl = GEN_ASM_MIN;
   gen_asm_stepping = true;
   gen_asm_run(1);
   gen_asm_stepping = false;
}
#endif

/* ---- gen_asm_run: MIPS32r1 (ext only; no seb/seh/wsbh/rotr/rdhwr) */
__asm__(
'''

GLUE_TAIL = r''');
#else
typedef int cpu_gen_asm_unused_t;   /* ISO C: a translation unit is not empty */
#endif
'''


def asserts():
    out = []
    for name, (base, off, ty, ce) in sorted(FIELDS.items()):
        if ce is None:
            out.append('_Static_assert(sizeof(OpenBus) == 1, "OpenBus");')
            continue
        struct, member = ce
        glob = name.split('.')[0]
        out.append('_Static_assert(offsetof(%s, %s) == %d && sizeof(%s) == %d, "%s");'
                   % (struct, member, off, name, SIZE[ty], name))
    for name, (sym, off, ty, (struct, member)) in GOTFIELDS.items():
        out.append('_Static_assert(offsetof(%s, %s) == %d && sizeof(%s) == %d, "%s");'
                   % (struct, member, off, name, SIZE[ty], name))
    for k, v in SA1F.items():
        if v is not None:
            out.append('_Static_assert(offsetof(SSA1, %s) == %d, "SA1.%s");' % (k, v, k))
    out.append('_Static_assert(sizeof(SA1.Executing) == 1 && sizeof(SA1.WaitCounter) == 4, "SA1");')
    out.append('_Static_assert(offsetof(SSA1, S9xOpcodes) == %d, "SA1.S9xOpcodes");' % SA1_OPCODES_OFF)
    for k, v in MEM.items():
        out.append('_Static_assert(offsetof(CMemory, %s) == %d, "Memory.%s");' % (k, v, k))
    out.append('_Static_assert(sizeof(Memory.Map[0]) == 4 && sizeof(Memory.MemorySpeed[0]) == 1 && '
               'sizeof(Memory.BlockIsRAM[0]) == 1, "Memory");')
    out.append('_Static_assert(MAP_LAST == %d && MEMMAP_SHIFT == 12 && MEMMAP_MASK == 0xfff, "memmap.h");' % MAP_LAST)
    for k in CONST_CHECK:
        out.append('_Static_assert(%s == %d, "%s");' % (k, CONSTS[k], k))
    out.append('_Static_assert(IRQ == %d, "IRQ");' % IRQ_P)
    out.append('#ifdef LAGFIX\n_Static_assert(sizeof(finishedFrame) == 1, "finishedFrame");\n#endif')
    out.append('_Static_assert(sizeof(long) == 4 && sizeof(void*) == 4 && sizeof(bool) == 1, "o32");')
    return '\n'.join(out)


SA1_OPCODES_OFF = 0   # offsetof(SSA1, S9xOpcodes)


def c_file(lines, stats, shas):
    st = 'Generated: %d handlers, %d hot / %d cold instructions.' % (
        stats['handlers'], stats['hot'], stats['cold'])
    head = GLUE_HEAD % dict(sha=shas, stats=st, asserts=asserts(), ga_dl=GA['dl'], ga_evdl=GA['evdl'],
                            ga_tbl=GA['tbl'], ga_shut=GA['shut'], ga_wbchk=GA['wbchk'], ga_sa1=GA['sa1'], icpu_rp=ICPU_RP)
    body = ['\t.pushsection\t.text.gen_asm_run,"ax",@progbits', '\t.set\tpush', '\t.set\tnoreorder',
            '\t.set\tnoat', '\t.set\tmips32r2']
    for ln in lines:
        if ln.startswith('\t.section\t.text.gen_asm_run'):
            continue
        if ln.startswith('\t.section\t.rodata.gen_asm_off'):
            body += ['\t.set\tpop', '\t.popsection', '\t.pushsection\t.rodata.gen_asm_off,"a",@progbits']
            continue
        body.append(ln)
        if ln == '\t.cpload\t$25':
            body.append('\t.set\tnomacro')
    body.append('\t.popsection')
    body += torture_text().strip('\n').split('\n')
    text = head + '\n'.join(c_string_lines(body)) + '\n' + GLUE_TAIL
    if TWO_LEVEL and TWO_PACKED:
        for old, new in (('extern char gen_asm_base[], gen_asm_hext[];',
                          'extern char gen_asm_base[], gen_asm_hext[];\n'
                          'extern const uint32_t gen_asm_tabs[6][256];   /* in the text: two int16 offsets from the row per opcode */'),
                         ('   gen_asm.tbl = gen_asm_jt[', '   gen_asm.tbl = (void**) gen_asm_tabs[')):
            if text.count(old) != 1:
                die('c_file: TWO_PACKED glue pattern: ' + old)
            text = text.replace(old, new)
    elif TWO_LEVEL:
        # two words per opcode: routine, operation routine (or 0)
        for old, new in (('void* gen_asm_jt[6][256];',
                          '#ifndef GEN_ASM_JTROWS\n#define GEN_ASM_JTROWS 0   /* layout: unused rows (2 KiB each) so later .bss keeps its D-cache sets */\n#endif\n'
                          'void* gen_asm_jt[6 + GEN_ASM_JTROWS][512];'),
                         ('extern const int32_t gen_asm_off[5][256];', 'extern const int32_t gen_asm_off[5][512];'),
                         ('         for (i = 0; i < 256; i++)\n            gen_asm_jt[t][i] = gen_asm_base + gen_asm_off[t][i];',
                          '         for (i = 0; i < 512; i++)\n            gen_asm_jt[t][i] = gen_asm_base + gen_asm_off[t][i];'),
                         ('      for (i = 0; i < 256; i++)\n         gen_asm_jt[5][i] = gen_asm_hext;',
                          '      for (i = 0; i < 512; i++)\n         gen_asm_jt[5][i] = gen_asm_hext;')):
            if text.count(old) != 1:
                die('c_file: TWO_LEVEL glue pattern: ' + old)
            text = text.replace(old, new)
    if TWO_LEVEL:
        text = text.replace('Generated: %d handlers' % stats['handlers'],
                            'Generated (two-level: %d opcode functions through %d addressing + %d operation routines): %d units' % (
                                stats['two'], stats['two_a'], stats['two_b'], stats['handlers']), 1)
    return text
