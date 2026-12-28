#!/usr/bin/env python3
"""gen_gsu.py -- generate a Super FX (GSU) interpreter for Snes9x 2005 from ONE table.

    gen_gsu.py [--src FXINST_C] [--out DIR] [--mut NAME[,NAME...]] [--prof FILE ...]

Emits
  DIR/gsu_core.S  uint32_t gsu_run(uint32_t n): MIPS32r1 (+ext/ins/movn/movz/mul)
                  threaded interpreter, guest state pinned in registers for the
                  whole session.  Assembles to nothing unless GSU_ASM is defined.
  DIR/gsu_cg.c    uint32_t gsu_run_cg(uint32_t n): computed-goto C twin generated
                  from the same family table (same states, tables, handler
                  variants and handler order); state in locals.  Compiles to
                  nothing unless GSU_CG is defined (the FxRegs_s layout asserts
                  for gsu_core.S only when GSU_ASM or the asm GSU_CHECK is).

Both have exactly the contract of Snes9x 2005's fx_run() (fxinst.c): GSU.vCounter
is set to n and post-decremented per executed instruction (0xffffffff when the
budget runs out, 0 after STOP), READR14 at entry, all state left in GSU, and the
return value is n - GSU.vInstCount.  Semantics are transcribed from fxinst.c,
quirks included; the opcode -> handler map is parsed from fxinst.c's own
fx_apfOpcodeTable, so table quirks (06 = fx_bge, 07 = fx_blt, ...) carry over.

Design (shared by both cores)
  * R0..R14 stay in GSU.avReg (memory, 2 D-cache lines); R15 is pinned.
  * The prefix state (ALT1/ALT2, B, Sreg, Dreg) is folded into the dispatch
    table: one 256-entry table per state.
      k = 0        D: default state (ALT0, B=0, Sreg=Dreg=R0).  Handlers use R0
                   directly and do no CLRFLAGS work at all.
      k = 1..16    P(alt, B, ds) = 1 + alt + 4*B + 8*ds: prefixed; Sreg/Dreg are
                   host pointers in registers; ds = (Dreg is R14 or R15).  In
                   ds=0 tables a DREG write is a plain store (TESTR14 and the R15
                   redirect cannot fire); ds=1 tables use "PS" handler variants
                   that end in the shared R14-refill / R15-reload fixup.
                   CLRFLAGS = one register move (back to table D).
      k = 17       M: Sreg is R15 (FROM R15 / WITH R15, very rare): every entry
                   calls Snes9x's C handler; alt/B/Sreg/Dreg then live in GSU.
                   FROM R15 / WITH R15 themselves are native (they write the
                   prefix state to GSU and switch to table M).
  * Table entries are 32-bit offsets from a code base label: no relocations
    (device build is a static PIE linked with -z text).
  * Lazy flags are kept with exactly Snes9x's representation (vSign, vZero,
    vCarry, vOverflow), pinned in registers, so write-back is a plain store.
  * Entries not generated natively (only table M) go through one fallback
    that writes the pinned state back to GSU, calls
    fx_apfOpcodeTable[(SFR & 0x300) | op] and reloads.
  * PLOT (0x4c ALT0/ALT2) and RPIX (ALT1/ALT3) are native for the 2-, 4- and
    8-bit routines.  Snes9x patches those table entries per screen mode, so at
    session entry each core compares the live entries with fx_apfPlotTable[]
    and keeps one selector per entry (4-bit body inline in the hot handler,
    2/8-bit bodies cold, anything else -> the fallback).  Screen geometry comes
    from Snes9x's GSU.apvScreen[]/GSU.x[], as in the C routines.  PLOT writes
    the bit-plane byte pairs as halfwords with a colour->mask table (PMASK);
    an odd screen base (impossible in Snes9x 2005, checked at session entry)
    sends PLOT to Snes9x's routine.  The transparent-pixel exit of the 4-bit
    PLOT sits right after its handler.  CMODE is native and calls Snes9x's
    fx_computeScreenPointers() (as fx_cmode does).
  * Handlers are emitted in device-profile frequency order (Star Fox + Yoshi
    sample counts per Snes9x handler; or measured state-resolved counts with
    --counts), the shared Ldfix/Lnext in front of them, cold paths after all
    handlers.  Hot asm bodies are load-delay scheduled (see schedule()).
  * C twin: fallback table entries are per-opcode stubs, so the opcode is not
    live across the dispatch; --cg-attr/--cg-cold control GCC's block layout.

Mutations (--mut, for the harness's mutation check), applied to both cores:
  adc_nocarry   ADC (reg and #imm) ignores carry-in
  bge_inv       BGE condition inverted
  r14_norefill  fixed-register writes to R14 (IWT/IBT/LMS/LM/INC/DEC/MOVE) skip READR14
  loop_r13      LOOP falls through when it should branch to R13 (uses R13+1)
  stw_swap      STW stores the two bytes swapped
  merge_vs      MERGE sign flag from the low byte only
  plot_p3       PLOT (4/8 bit): bit-plane 3 (a[0x11]) takes colour bit 2
  plot_dither   PLOT dither picks the high nibble on even (x^y) instead of odd
  plot_opaque   PLOT ignores POR bit 0 (colour-0 pixels are never plotted)
  rpix_dreg     RPIX writes the prefixed Dreg instead of R0 (the CLRFLAGS-first quirk)
  cmode_obj     CMODE ignores the OBJ-mode bit (screen height not forced to 256)
  mult_u        MULT (register and #imm) multiplies unsigned
  sm_early      SM: the pipe byte is fetched after the RAM store (self-modifying code)
  sms_early     SMS: the pipe byte is fetched after the RAM store (self-modifying code)
  lmult_c       LMULT carry from the product instead of R4 re-read after the Dreg write
  cmode_nospill CMODE does not save/restore t6/t7/t8 around fx_computeScreenPointers
                (asm only: the C twin keeps its state in locals; needs the torture build)
  plot_noalign  PLOT skips the session-entry screen-alignment check (halfword plane
                accesses on an odd screen base)
  span_*, fill_* (--jit) the span and fill helpers, see SPAN AND FILL below

Invariant relied on (Snes9x 2005): GSU.vCarry is always 0 or 1.  Every writer in
fxinst.c/fxemu.c produces 0/1 (s >= 0x10000, s >= 0, SREG & 1, (SREG >> 15) & 1,
(R4 >> 15) & 1, (c >> 15) & 1, (v & 0xe0e0) != 0, (SFR & FLG_CY) >> 2) and the GSU
struct is never restored from raw bytes (savestates hold only SRAM/FillRAM).  The
asm ADC/SBC/ROL/ROR and the carry outputs use vCarry as a 0/1 value; BCC/BCS test
vCarry & 1 exactly as TEST_CY does.  The harness checks the invariant after every
reference step.
"""
import argparse, os, re, sys

# --------------------------------------------------------------------------
# FxRegs_s layout (mipsel o32).  Checked at compile time by gsu_cg.c.
FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))))
OFF = dict(avReg=0, vColorReg=64, vPlotOptionReg=68, vStatusReg=72, vPrgBankReg=76,
           vRomBankReg=80, vRamBankReg=84, vCacheBaseReg=88, vLastRamAdr=92,
           pvDreg=96, pvSreg=100, vRomBuffer=104, vPipe=105, vSign=108, vZero=112,
           vCarry=116, vOverflow=120, pvRegisters=124, pfPlot=428, pfRpix=432,
           pvRamBank=436, pvRomBank=440, pvPrgBank=444, apvRamBank=448,
           apvRomBank=464, bCacheActive=1488, vCounter=1492, vInstCount=1496,
           vMode=144, pvScreenBase=152, apvScreen=156, x=284, vScreenHeight=412, vScreenRealHeight=416)

# gsu_run stack frame (bytes from $sp).  0..15 is the o32 argument save area
# of the C functions the core calls.
FR = dict(gp=16, n=20, tbl=24, cbase=28, T0=32, vO=36,
          psel0=40, psel2=44, rsel1=48, rsel3=52,     # PLOT/RPIX routine selectors
          save=56, size=96)                            # s0..s7, fp, ra at 56..92

NSTATE = 18
K_M = 17
def kP(alt, b, ds): return 1 + alt + 4 * b + 8 * ds
def decodeP(k): m = k - 1; return m & 3, (m >> 2) & 1, (m >> 3) & 1
TBLB = 1024                      # bytes per table (256 x 4-byte entries)

# --------------------------------------------------------------------------
ap = argparse.ArgumentParser()
ap.add_argument('--src', default=FROG2000 + '/build/in/deps/snes9x2005/source/fxinst.c')
ap.add_argument('--out', default='.')
ap.add_argument('--mut', default='')
ap.add_argument('--counts', nargs='*', default=[], help='stderr of GSU_COUNT builds ("gsu_count_k K op:n ..." '
                'lines): state-resolved handler weights instead of the device-profile model')
ap.add_argument('--cg-attr', default='optimize("reorder-blocks-algorithm=simple")',
                help='function attribute(s) for gsu_run_cg ("" for none).  Default: GCC\'s simple block reordering, '
                     'measured best of default/no-reorder-blocks/simple/cold+no-reorder-blocks on 3 of 4 workloads (stage 3)')
ap.add_argument('--compact', action='store_true',
                help='asm core only: register-generic handlers (operand register/immediate decoded from the '
                     'opcode, $t0 = op * 4) for the register families, and a shared dispatch tail '
                     '(see COMPACT below); the C twin is unchanged')
ap.add_argument('--inline-next', type=int, default=8,
                help='with --compact: the N hottest asm handlers keep the inline NEXT')
ap.add_argument('--jit', action='store_true',
                help='with --compact: also emit the block translator parts (-DGSU_JIT, source/gsu_jit.c): probes at the '
                     'taken transfers, the profile hook, the templates and gsu_jit_gen.h.  Without -DGSU_JIT the '
                     'assembled gsu_core.S is the one of --compact alone')
ap.add_argument('--cg-cold', action='store_true', help='mark the C twin\'s cold-path labels __attribute__((cold))')
ap.add_argument('--prof', nargs='*', default=[
    os.path.join(os.path.dirname(os.path.abspath(__file__)), 'prof_starfox.txt'),
    os.path.join(os.path.dirname(os.path.abspath(__file__)), 'prof_yoshi.txt')])
args = ap.parse_args()
MUT = set(m for m in args.mut.split(',') if m)
assert not args.jit or args.compact
KNOWN_MUT = {'adc_nocarry', 'bge_inv', 'r14_norefill', 'loop_r13', 'stw_swap', 'merge_vs',
             'plot_p3', 'plot_dither', 'plot_opaque', 'rpix_dreg', 'cmode_obj', 'mult_u',
             'sm_early', 'sms_early', 'lmult_c', 'cmode_nospill', 'plot_noalign',
             'gn_mask', 'gn_r14w', 'gn_r15',   # gn_*: --compact generic handlers
             'span_dith', 'span_trans', 'span_r1', 'span_r12', 'span_flags', 'span_budget', 'span_xwrap', 'span_row',
             'span_mode', 'span_r13', 'span_last', 'span_ram', 'span_shape',
             'fill_wrap', 'fill_last', 'fill_odd', 'fill_partial', 'fill_k', 'fill_ram', 'fill_shape', 'fill_r13'}
assert MUT <= KNOWN_MUT, MUT - KNOWN_MUT

# --------------------------------------------------------------------------
# fx_apfOpcodeTable from fxinst.c
src = open(args.src).read()
m = re.search(r'void \(\*fx_apfOpcodeTable\[\]\)\(void\) =\s*\{(.*?)\};', src, re.S)
TABLE = re.findall(r'&(fx_\w+)', re.sub(r'/\*.*?\*/', '', m.group(1), flags=re.S))
assert len(TABLE) == 1024, len(TABLE)

class _GN:
    """operand of a register-generic handler (--compact): decoded from the opcode at run time"""
    def __repr__(self): return 'GN'
    def __str__(self): return 'GN'
    def __rmul__(self, o): raise TypeError('generic operand used as a constant')
    __mul__ = __rmul__
GN = _GN()

def famof(fn):
    mm = re.match(r'fx_(\w+?)_(r|i)(\d+)$', fn)
    if mm:
        fam = mm.group(1) + ('_i' if mm.group(2) == 'i' and mm.group(1) != 'link' else '')
        if mm.group(1) == 'link': fam = 'link'
        return fam, int(mm.group(3))
    return fn[3:], None

# --------------------------------------------------------------------------
# profile weights: "count fx_name" lines, normalised per file and summed
W = {}
for pf in args.prof:
    if not os.path.exists(pf): continue
    rows = [l.split() for l in open(pf) if l.strip()]
    rows = [(int(c), n) for c, n in rows if n.startswith('fx_') and n not in
            ('fx_run', 'fx_computeScreenPointers', 'fx_readRegisterSpaceForUse', 'fx_dirtySCBR')]
    tot = sum(c for c, n in rows) or 1
    for c, n in rows: W[n] = W.get(n, 0.0) + c / tot

# the inline dispatch sequence that ends every asm handler: budget test, table
# entry (t0 = op * 4 is also the fallback's opcode), pipe refetch in the delay
# slot.  Ordered so that no instruction uses the result of the one before it
# (load -> use and the jr target are one instruction apart).
NEXT = ["beqz\t$s5, Lexit_budget", "addiu\t$s5, $s5, -1", "sll\t$t0, $s2, 2", "addu\t$t1, $t0, $s4",
        "lw\t$t1, 0($t1)", "andi\t$t2, $s1, 0xffff", "addu\t$t1, $t1, $t7", "addu\t$t2, $t2, $s3",
        "jr\t$t1", "lbu\t$s2, 0($t2)"]

NEXTC = ["b\tLnextc", "sll\t$t0, $s2, 2"]

# --------------------------------------------------------------------------
# Load-delay scheduling of the hot handler bodies.  A unit (one instruction, or
# an ext/ins wrapped in .set push/mips32r2/pop) that uses the result of the
# load right before it -- or, at handler entry, the pipe byte $s2 loaded in the
# dispatch delay slot -- gets an independent ALU unit from later in the same
# basic block moved in between.  Labels, branches and their delay slots are
# barriers; loads and stores are never moved.  Instruction counts do not change.
_R3 = {'addu', 'subu', 'and', 'or', 'xor', 'nor', 'sltu', 'slt', 'srlv', 'sllv', 'srav', 'mul'}
_RI = {'addiu', 'andi', 'ori', 'xori', 'sltiu', 'slti', 'sll', 'srl', 'sra', 'ext'}
_LD = {'lw', 'lbu', 'lb', 'lhu', 'lh'}
_ST = {'sw', 'sh', 'sb'}
_BR = {'b', 'bnez', 'beqz', 'beq', 'bne', 'bal', 'jr', 'jalr', 'j', 'jal', 'bltz', 'bgez', 'blez', 'bgtz'}
def _regs(ops):
    return set(re.findall(r'\$\w+', ' '.join(ops))) - {'$zero'}
class _U:
    def __init__(self, lines):
        self.lines = lines
        ins = [l for l in lines if not l.startswith('.') and not l.endswith(':')]
        self.kind = 'alu'; self.defs = set(); self.uses = set(); self.br = False
        if not ins: self.kind = 'other'; self.br = True; return       # label or bare directive: barrier
        for l in ins:
            mn, _, rest = l.partition('\t'); ops = [o.strip() for o in rest.split(',')] if rest else []
            if mn in _BR: self.br = True; self.kind = 'other'; self.uses |= _regs(ops); continue
            if mn == 'nop': self.kind = 'nop'; continue
            if mn in _LD: self.kind = 'load'; self.defs |= _regs(ops[:1]); self.uses |= _regs(ops[1:]); continue
            if mn in _ST: self.kind = 'store'; self.uses |= _regs(ops); continue
            if mn in ('movn', 'movz', 'ins'): self.defs |= _regs(ops[:1]); self.uses |= _regs(ops); continue
            if mn in _R3 or mn in _RI or mn == 'move': self.defs |= _regs(ops[:1]); self.uses |= _regs(ops[1:]); continue
            if mn == 'lui': self.defs |= _regs(ops[:1]); continue
            raise SystemExit(f'scheduler: unknown instruction {l!r}')
def _units(lines):
    u, i = [], 0
    while i < len(lines):
        if lines[i] == '.set push':
            j = lines.index('.set pop', i); u.append(_U(lines[i:j + 1])); i = j + 1
        else: u.append(_U([lines[i]])); i += 1
    return u
def _sched_block(b, entry_reg):
    i = -1 if entry_reg else 0
    while i < len(b) - 1:
        ld = {entry_reg} if i < 0 else (b[i].defs if b[i].kind == 'load' else None)
        if ld and ld & b[i + 1].uses:
            for k in range(i + 2, len(b)):
                c = b[k]
                if c.kind != 'alu': continue
                between = b[i + 1:k]
                bdefs = set(ld).union(*[x.defs for x in between])
                buses = set().union(*[x.uses for x in between])
                if c.uses & bdefs or c.defs & (buses | bdefs): continue
                b.insert(i + 1, b.pop(k)); break
        i += 1
    return b
def load_use_pairs(lines, entry_reg='$s2'):
    """number of units that use the result of the load right before them"""
    u = _units(lines); n = 0; prev = {entry_reg} if entry_reg else set()
    for x in u:
        if x.br: prev = set(); continue     # conservative: barriers reset
        if prev & x.uses: n += 1
        prev = x.defs if x.kind == 'load' else set()
    return n
def schedule(lines, entry_reg='$s2'):
    u = _units(lines)
    out, blk, first, ds = [], [], True, False
    def flush():
        nonlocal blk, first
        out.extend(_sched_block(blk, entry_reg if first else None)); blk = []; first = False
    for x in u:
        if ds: out.append(x); ds = False; continue           # delay slot: stays put
        if x.br:
            flush(); out.append(x)
            ds = any(l.partition('\t')[0] in _BR for l in x.lines)
            continue
        blk.append(x)
    flush()
    return [l for x in out for l in x.lines]

# --------------------------------------------------------------------------
# Family table: class + one emitter producing the asm and the C body.
#   class: nosd  no Sreg/Dreg use; CLRFLAGS          (D body, P = 1-insn entry + body)
#          s     reads Sreg; CLRFLAGS                 (D, P)
#          d     writes Dreg (TESTR14); CLRFLAGS      (D, P, PS)
#          sd    reads Sreg, writes Dreg              (D, P, PS)
#          br    branch: no CLRFLAGS, state kept      (one handler for all tables)
#          to/from/with/alt prefixes, stop, plot (lean C call), fb (fallback)
FAM = {}
def fam(names, cls):
    def deco(f):
        for nm in names.split(): FAM[nm] = (cls, f)
        return f
    return deco

class G:
    """One handler variant under construction: asm lines, cold asm, C lines."""
    def __init__(self, label, var):
        self.label = label; self.var = var
        self.a = []; self.cold = []; self.post = []; self.c = []; self.ccold = []; self.ended = False; self.cdfix = False; self.nl = 0
    def A(self, *ls): self.a += ls
    def C(self, *ls): self.c += ls
    def lab(self, t): self.nl += 1; return f"L{self.label}_{t}{self.nl}"
    # ---- asm helpers
    def S(self, t='$t3'):
        self.A(f"lw\t{t}, 0($s0)" if self.var == 'D' else f"lw\t{t}, 0($a0)"); return t
    def R(self, n, t='$t4'):
        if n is GN:                          # generic: register index = op & 15 ($t0 = op * 4)
            m = '0x38' if 'gn_mask' in MUT else '0x3c'   # mutation: drops bit 0 of the index
            self.A(f"andi\t$t9, $t0, {m}", "addu\t$t9, $t9, $s0", f"lw\t{t}, 0($t9)"); return t
        if n == 15: return '$s1'
        self.A(f"lw\t{t}, {4 * n}($s0)"); return t
    def imm(self, t='$t9'):                  # generic immediate op & 15 into t
        self.A(f"andi\t{t}, $t0, 0x3c", f"srl\t{t}, {t}, 2"); return t
    def inc(self): self.A("addiu\t$s1, $s1, 1")
    def clr(self):
        if self.var != 'D': self.A("move\t$s4, $t6")
    def fetch(self, dst='$s2'):
        self.A("andi\t$t9, $s1, 0xffff", "addu\t$t9, $t9, $s3", f"lbu\t{dst}, 0($t9)")
    def readr14(self, val=None):
        if 'r14_norefill' in MUT: return
        if val is None: self.A("lw\t$t5, 56($s0)"); val = '$t5'
        self.A(f"lw\t$t9, {OFF['pvRomBank']}($s0)", f"andi\t$t5, {val}, 0xffff",
               "addu\t$t9, $t9, $t5", "lbu\t$t9, 0($t9)", f"sb\t$t9, {OFF['vRomBuffer']}($s0)")
    def wreg(self, n, v, r14=True):          # fixed-register write
        if n is GN:                          # generic (n < 14): no R14 refill, no R15 redirect
            self.A("andi\t$t9, $t0, 0x3c", "addu\t$t9, $t9, $s0", f"sw\t{v}, 0($t9)"); return
        if n == 15: self.A(f"move\t$s1, {v}")
        else: self.A(f"sw\t{v}, {4 * n}($s0)")
        if n == 14 and r14: self.readr14(v)
    def dtail(self, v, post=()):             # DREG = v; TESTR14; CLRFLAGS (after R15++)
        if self.var == 'D': self.A(f"sw\t{v}, 0($s0)", *post)
        elif self.var == 'P': self.A(f"sw\t{v}, 0($a1)", *post, "move\t$s4, $t6")
        else: self.A(f"sw\t{v}, 0($a1)", *post, "b\tLdfix", "move\t$s4, $t6"); self.ended = True
    # ---- C helpers
    @property
    def cS(self): return 'R[0]' if self.var == 'D' else '(*sreg)'
    def cR(self, n): return 'r15' if n == 15 else f'R[{n}]'
    @property
    def cCLR(self): return '' if self.var == 'D' else 'altb = T0;'
    def cDW(self, v, post=''):
        if self.var == 'D': return f'R[0] = {v}; {post}'
        if self.var == 'P': return f'*dreg = {v}; {post} altb = T0;'
        self.ended = True; self.cdfix = True       # 'goto dfix' is appended after the handler body
        return f'*dreg = {v}; {post} altb = T0;'
    def cWREG(self, n, v, r14=True):
        s = f'r15 = {v};' if n == 15 else f'R[{n}] = {v};'
        if n == 14 and r14 and 'r14_norefill' not in MUT: s += ' READR14;'
        return s

# ---------------------------------------------------------------- basic ops
@fam('nop', 'nosd')
def f_nop(g, n, fm):
    g.inc(); g.C('r15++;')

@fam('cache', 'nosd')
def f_cache(g, n, fm):
    g.A("andi\t$t3, $s1, 0xfff0", f"sw\t$t3, {OFF['vCacheBaseReg']}($s0)",
        "addiu\t$t4, $zero, 1", f"sb\t$t4, {OFF['bCacheActive']}($s0)")
    g.inc()
    g.C('{ uint32_t c = r15 & 0xfff0; if (GSU.vCacheBaseReg != c || !GSU.bCacheActive) '
        '{ GSU.bCacheActive = false; GSU.vCacheBaseReg = c; GSU.bCacheActive = true; } } r15++;')

@fam('lsr', 'sd')
def f_lsr(g, n, fm):
    s = g.S()
    g.A(f"andi\t$s8, {s}, 1", ".set push", ".set mips32r2", f"ext\t$s6, {s}, 1, 15", ".set pop",
        "move\t$s7, $s6")
    g.inc(); g.dtail('$s6')
    g.C(f'{{ uint32_t v; vC = {g.cS} & 1; v = USEX16({g.cS}) >> 1; r15++; {g.cDW("v")} vS = v; vZ = v; }}')

@fam('rol', 'sd')
def f_rol(g, n, fm):
    s = g.S()
    g.A("move\t$s6, $s8", ".set push", ".set mips32r2", f"ins\t$s6, {s}, 1, 15",
        f"ext\t$s8, {s}, 15, 1", ".set pop", "move\t$s7, $s6")
    g.inc(); g.dtail('$s6')
    g.C(f'{{ uint32_t v = USEX16(({g.cS} << 1) + vC); vC = ({g.cS} >> 15) & 1; r15++; {g.cDW("v")} vS = v; vZ = v; }}')

@fam('not', 'sd')
def f_not(g, n, fm):
    s = g.S(); g.A(f"nor\t$s6, {s}, $zero", "move\t$s7, $s6"); g.inc(); g.dtail('$s6')
    g.C(f'{{ uint32_t v = ~{g.cS}; r15++; {g.cDW("v")} vS = v; vZ = v; }}')

@fam('swap', 'sd')
def f_swap(g, n, fm):
    s = g.S()
    g.A(".set push", ".set mips32r2", f"ext\t$s6, {s}, 8, 8", f"ins\t$s6, {s}, 8, 8", ".set pop",
        "move\t$s7, $s6")
    g.inc(); g.dtail('$s6')
    g.C(f'{{ uint8_t c = (uint8_t){g.cS}; uint8_t d = (uint8_t)({g.cS} >> 8); uint32_t v = (((uint32_t)c) << 8) | ((uint32_t)d); '
        f'r15++; {g.cDW("v")} vS = v; vZ = v; }}')

@fam('sex', 'sd')
def f_sex(g, n, fm):
    s = g.S(); g.A(f"sll\t$s6, {s}, 24", "sra\t$s6, $s6, 24", "move\t$s7, $s6"); g.inc(); g.dtail('$s6')
    g.C(f'{{ uint32_t v = (uint32_t)SEX8({g.cS}); r15++; {g.cDW("v")} vS = v; vZ = v; }}')

@fam('asr', 'sd')
def f_asr(g, n, fm):
    s = g.S(); g.A(f"andi\t$s8, {s}, 1", f"sll\t$t5, {s}, 16", "sra\t$s6, $t5, 17", "move\t$s7, $s6")
    g.inc(); g.dtail('$s6')
    g.C(f'{{ uint32_t v; vC = {g.cS} & 1; v = (uint32_t)(SEX16({g.cS}) >> 1); r15++; {g.cDW("v")} vS = v; vZ = v; }}')

@fam('div2', 'sd')
def f_div2(g, n, fm):
    s = g.S()
    g.A(f"sll\t$t5, {s}, 16", "sra\t$t5, $t5, 16", "andi\t$s8, $t5, 1", "sra\t$s6, $t5, 1",
        "addiu\t$t9, $t5, 1", "movz\t$s6, $zero, $t9", "move\t$s7, $s6")
    g.inc(); g.dtail('$s6')
    g.C(f'{{ uint32_t v; int32_t s = SEX16({g.cS}); vC = s & 1; if (s == -1) v = 0; else v = (uint32_t)(s >> 1); '
        f'r15++; {g.cDW("v")} vS = v; vZ = v; }}')

@fam('ror', 'sd')
def f_ror(g, n, fm):
    s = g.S()
    g.A(".set push", ".set mips32r2", f"ext\t$s6, {s}, 1, 15", "ins\t$s6, $s8, 15, 1", ".set pop",
        f"andi\t$s8, {s}, 1", "move\t$s7, $s6")
    g.inc(); g.dtail('$s6')
    g.C(f'{{ uint32_t v = (USEX16({g.cS}) >> 1) | (vC << 15); vC = {g.cS} & 1; r15++; {g.cDW("v")} vS = v; vZ = v; }}')

@fam('lob', 'sd')
def f_lob(g, n, fm):
    s = g.S(); g.A(f"andi\t$t5, {s}, 0xff", "sll\t$s6, $t5, 8", "move\t$s7, $s6"); g.inc(); g.dtail('$t5')
    g.C(f'{{ uint32_t v = USEX8({g.cS}); r15++; {g.cDW("v")} vS = v << 8; vZ = v << 8; }}')

@fam('hib', 'sd')
def f_hib(g, n, fm):
    s = g.S()
    g.A(".set push", ".set mips32r2", f"ext\t$t5, {s}, 8, 8", ".set pop", "sll\t$s6, $t5, 8", "move\t$s7, $s6")
    g.inc(); g.dtail('$t5')
    g.C(f'{{ uint32_t v = USEX8({g.cS} >> 8); r15++; {g.cDW("v")} vS = v << 8; vZ = v << 8; }}')

@fam('merge', 'd')
def f_merge(g, n, fm):
    g.A("lw\t$t3, 28($s0)", "lw\t$t4, 32($s0)", "andi\t$t3, $t3, 0xff00",
        ".set push", ".set mips32r2", "ext\t$t4, $t4, 8, 8", ".set pop", "or\t$t5, $t3, $t4",
        "andi\t$t9, $t5, 0xc0c0", "sll\t$t8, $t9, 16",
        "andi\t$t9, $t5, 0xf0f0", "sltiu\t$s7, $t9, 1")
    if 'merge_vs' in MUT: g.A("andi\t$s6, $t5, 0x80", "sll\t$s6, $s6, 8")
    else: g.A("sll\t$t9, $t5, 8", "or\t$t9, $t9, $t5", "andi\t$s6, $t9, 0x8000")
    g.A("andi\t$t9, $t5, 0xe0e0", "sltu\t$s8, $zero, $t9")
    g.inc(); g.dtail('$t5')
    vs = '((v & 0x80) << 8)' if 'merge_vs' in MUT else '((v | (v << 8)) & 0x8000)'
    g.C(f'{{ uint32_t v = (R[7] & 0xff00) | ((R[8] & 0xff00) >> 8); r15++; {g.cDW("v")} '
        f'vO = (v & 0xc0c0) << 16; vZ = !(v & 0xf0f0); vS = {vs}; vC = (v & 0xe0e0) != 0; }}')

# ---------------------------------------------------------------- ALU
@fam('add adc add_i adc_i sub sbc sub_i cmp', 'sd')
def f_addsub(g, n, fm):
    imm = fm.endswith('_i'); sub = fm in ('sub', 'sbc', 'sub_i', 'cmp')
    carry = fm in ('adc', 'adc_i', 'sbc') and not (fm in ('adc', 'adc_i') and 'adc_nocarry' in MUT)
    s = g.S(); x = None if imm else g.R(n)
    g.A(f"andi\t$t5, {s}, 0xffff")
    if imm and n is GN: t = g.imm(); g.A(f"{'subu' if sub else 'addu'}\t$s6, $t5, {t}")
    elif imm: g.A(f"addiu\t$s6, $t5, {-n if sub else n}")
    else: g.A(f"andi\t$t9, {x}, 0xffff", f"{'subu' if sub else 'addu'}\t$s6, $t5, $t9")
    if carry:
        if sub: g.A("xori\t$t9, $s8, 1", "subu\t$s6, $s6, $t9")
        else: g.A("addu\t$s6, $s6, $s8")
    if sub: g.A("nor\t$t9, $s6, $zero", "srl\t$s8, $t9, 31")
    else: g.A("srl\t$s8, $s6, 16")
    if sub and imm: g.A(f"xor\t$t5, {s}, $s6", f"and\t$t5, $t5, {s}")
    elif sub: g.A(f"xor\t$t5, {s}, {x}", f"xor\t$t9, {s}, $s6", "and\t$t5, $t5, $t9")
    elif imm: g.A(f"xor\t$t5, {s}, $s6", "and\t$t5, $t5, $s6")
    else: g.A(f"xor\t$t5, {s}, $s6", f"xor\t$t9, {x}, $s6", "and\t$t5, $t5, $t9")
    g.A("andi\t$t8, $t5, 0x8000", "move\t$s7, $s6")
    g.inc()
    if fm == 'cmp': g.clr()
    else: g.dtail('$s6')
    # C, transcribed from FX_ADD/FX_ADC/FX_ADD_I/FX_ADC_I/FX_SUB/FX_SBC/FX_SUB_I/FX_CMP
    S = g.cS; X = str(n) if imm else g.cR(n)
    if fm == 'add': e = f'SUSEX16({S}) + SUSEX16({X})'
    elif fm == 'adc': e = f'SUSEX16({S}) + SUSEX16({X})' + ('' if 'adc_nocarry' in MUT else ' + SEX16(vC)')
    elif fm == 'add_i': e = f'SUSEX16({S}) + {X}'
    elif fm == 'adc_i': e = f'SUSEX16({S}) + {X}' + ('' if 'adc_nocarry' in MUT else ' + SUSEX16(vC)')
    elif fm in ('sub', 'cmp'): e = f'SUSEX16({S}) - SUSEX16({X})'
    elif fm == 'sbc': e = f'SUSEX16({S}) - SUSEX16({X}) - (SUSEX16(vC ^ 1))'
    else: e = f'SUSEX16({S}) - {X}'
    if sub: fl = f'vC = s >= 0; vO = ({S} ^ {X}) & ({S} ^ s) & 0x8000;'
    else: fl = f'vC = s >= 0x10000; vO = ~({S} ^ {X}) & ({X} ^ s) & 0x8000;'
    tail = 'r15++; ' + ('altb = T0;' if fm == 'cmp' and g.var != 'D' else '' if fm == 'cmp' else g.cDW('s'))
    g.C(f'{{ int32_t s = {e}; {fl} vS = s; vZ = s; {tail} }}')

@fam('and bic and_i bic_i or xor or_i xor_i', 'sd')
def f_logic(g, n, fm):
    imm = fm.endswith('_i'); base = fm.replace('_i', '')
    s = g.S(); x = None if imm else g.R(n)
    if imm and n is GN:
        t = g.imm()
        if base == 'bic': g.A(f"nor\t{t}, {t}, $zero")
        g.A(f"{ {'and': 'and', 'or': 'or', 'xor': 'xor', 'bic': 'and'}[base] }\t$s6, {s}, {t}", "move\t$s7, $s6")
        g.inc(); g.dtail('$s6'); return
    if base == 'and': g.A(f"andi\t$s6, {s}, {n}" if imm else f"and\t$s6, {s}, {x}")
    elif base == 'or': g.A(f"ori\t$s6, {s}, {n}" if imm else f"or\t$s6, {s}, {x}")
    elif base == 'xor': g.A(f"xori\t$s6, {s}, {n}" if imm else f"xor\t$s6, {s}, {x}")
    else:
        if imm: g.A(f"addiu\t$t9, $zero, {~n}", f"and\t$s6, {s}, $t9")
        else: g.A(f"nor\t$t9, {x}, $zero", f"and\t$s6, {s}, $t9")
    g.A("move\t$s7, $s6"); g.inc(); g.dtail('$s6')
    X = str(n) if imm else g.cR(n)
    e = {'and': f'{g.cS} & {X}', 'or': f'{g.cS} | {X}', 'xor': f'{g.cS} ^ {X}', 'bic': f'{g.cS} & ~{X}'}[base]
    g.C(f'{{ uint32_t v = {e}; r15++; {g.cDW("v")} vS = v; vZ = v; }}')

@fam('mult umult mult_i umult_i', 'sd')
def f_mult(g, n, fm):
    imm = fm.endswith('_i'); sgn = not fm.startswith('u')
    mu = sgn and 'mult_u' in MUT          # mutation: signed MULT done unsigned
    if mu: sgn = False
    s = g.S(); x = None if imm else g.R(n)
    if sgn: g.A(f"sll\t$t5, {s}, 24", "sra\t$t5, $t5, 24")
    else: g.A(f"andi\t$t5, {s}, 0xff")
    if imm and n is GN: g.imm()
    elif imm: g.A(f"addiu\t$t9, $zero, {n}")
    elif sgn: g.A(f"sll\t$t9, {x}, 24", "sra\t$t9, $t9, 24")
    else: g.A(f"andi\t$t9, {x}, 0xff")
    g.A("mul\t$s6, $t5, $t9", "move\t$s7, $s6"); g.inc(); g.dtail('$s6')
    if mu and fm == 'mult': e = f'USEX8({g.cS}) * USEX8({g.cR(n)})'
    elif mu: e = f'USEX8({g.cS}) * ((uint32_t){n})'
    elif fm == 'mult': e = f'(uint32_t)(SEX8({g.cS}) * SEX8({g.cR(n)}))'
    elif fm == 'umult': e = f'USEX8({g.cS}) * USEX8({g.cR(n)})'
    elif fm == 'mult_i': e = f'(uint32_t)(SEX8({g.cS}) * ((int32_t){n}))'
    else: e = f'USEX8({g.cS}) * ((uint32_t){n})'
    g.C(f'{{ uint32_t v = {e}; r15++; {g.cDW("v")} vS = v; vZ = v; }}')

@fam('fmult lmult', 'sd')
def f_fmult(g, n, fm):
    s = g.S()
    g.A(f"sll\t$t5, {s}, 16", "sra\t$t5, $t5, 16", "lw\t$t4, 24($s0)", "sll\t$t9, $t4, 16",
        "sra\t$t9, $t9, 16", "mul\t$t5, $t5, $t9")
    if fm == 'lmult': g.A("sw\t$t5, 16($s0)")
    g.A("srl\t$s6, $t5, 16", "move\t$s7, $s6")
    g.inc()
    if fm == 'fmult':
        g.A(".set push", ".set mips32r2", "ext\t$s8, $t5, 15, 1", ".set pop")
        g.dtail('$s6')
        g.C(f'{{ uint32_t v; uint32_t c = (uint32_t)(SEX16({g.cS}) * SEX16(R[6])); v = c >> 16; r15++; {g.cDW("v")} '
            f'vS = v; vZ = v; vC = (c >> 15) & 1; }}')
    else:   # vCarry from R4 *after* the DREG write (Dreg may be R4)
        if 'lmult_c' in MUT:   # mutation: carry from the product
            post = (".set push", ".set mips32r2", "ext\t$s8, $t5, 15, 1", ".set pop"); cc = 'vC = (c >> 15) & 1;'
        else:
            post = ("lw\t$t9, 16($s0)", ".set push", ".set mips32r2", "ext\t$s8, $t9, 15, 1", ".set pop")
            cc = 'vC = (R[4] >> 15) & 1;'
        g.dtail('$s6', post)
        g.C(f'{{ uint32_t v; uint32_t c = (uint32_t)(SEX16({g.cS}) * SEX16(R[6])); R[4] = c; v = c >> 16; r15++; '
            f'{g.cDW("v", cc)} vS = v; vZ = v; }}')

# ---------------------------------------------------------------- memory
def even_odd(g, addr_reg, even, odd, ret_lab):
    """host pointer t5 = RAM + (addr & 0xffff); 16-bit access with an odd-address cold path"""
    o = g.lab('odd')
    g.A(f"andi\t$t9, {addr_reg}, 1", f"bnez\t$t9, {o}", "addu\t$t5, $t5, $v0", *even, ret_lab + ':')
    g.cold += [o + ':', *odd, f"b\t{ret_lab}", "nop"]

@fam('stw stb', 's')
def f_st(g, n, fm):
    a = g.R(n); s = g.S()
    g.A(f"sw\t{a}, {OFF['vLastRamAdr']}($s0)", f"andi\t$t5, {a}, 0xffff")
    if fm == 'stb':
        g.A("addu\t$t5, $t5, $v0", f"sb\t{s}, 0($t5)")
        g.C(f'GSU.vLastRamAdr = R[{n}]; ram[USEX16(R[{n}])] = (uint8_t){g.cS};')
    else:
        r = g.lab('r')
        if 'stw_swap' in MUT:
            even_odd(g, a, [f"srl\t$t9, {s}, 8", "sb\t$t9, 0($t5)", f"sb\t{s}, 1($t5)"],
                     [f"srl\t$t9, {s}, 8", "sb\t$t9, 0($t5)", f"sb\t{s}, -1($t5)"], r)
            g.C(f'GSU.vLastRamAdr = R[{n}]; ram[USEX16(R[{n}])] = (uint8_t)({g.cS} >> 8); ram[USEX16(R[{n}] ^ 1)] = (uint8_t){g.cS};')
        else:
            even_odd(g, a, [f"sh\t{s}, 0($t5)"], [f"sb\t{s}, 0($t5)", f"srl\t$t9, {s}, 8", "sb\t$t9, -1($t5)"], r)
            g.C(f'{{ uint32_t a = USEX16(R[{n}]), v = {g.cS}; GSU.vLastRamAdr = R[{n}]; '
                f'if (!(a & 1)) *(uint16_t *)(ram + a) = (uint16_t)v; '
                f'else {{ ram[a] = (uint8_t)v; ram[a ^ 1] = (uint8_t)(v >> 8); }} }}')
    g.inc(); g.clr(); g.C('r15++;', g.cCLR)

@fam('sbk', 's')
def f_sbk(g, n, fm):
    s = g.S()
    g.A(f"lw\t$t4, {OFF['vLastRamAdr']}($s0)", "andi\t$t5, $t4, 0xffff")
    r = g.lab('r')
    even_odd(g, '$t4', [f"sh\t{s}, 0($t5)"], [f"sb\t{s}, 0($t5)", f"srl\t$t9, {s}, 8", "sb\t$t9, -1($t5)"], r)
    g.inc(); g.clr()
    g.C(f'{{ uint32_t a = USEX16(GSU.vLastRamAdr), v = {g.cS}; '
        f'if (!(a & 1)) *(uint16_t *)(ram + a) = (uint16_t)v; '
        f'else {{ ram[a] = (uint8_t)v; ram[a ^ 1] = (uint8_t)(v >> 8); }} }} r15++; {g.cCLR}')

@fam('ldw ldb', 'd')
def f_ld(g, n, fm):
    a = g.R(n)
    g.A(f"sw\t{a}, {OFF['vLastRamAdr']}($s0)", f"andi\t$t5, {a}, 0xffff")
    if fm == 'ldb':
        g.A("addu\t$t5, $t5, $v0", "lbu\t$t3, 0($t5)")
        cv = f'(uint32_t)ram[USEX16(R[{n}])]'
        g.C(f'{{ uint32_t v; GSU.vLastRamAdr = R[{n}]; v = {cv}; r15++; {g.cDW("v")} }}')
    else:
        r = g.lab('r')
        even_odd(g, a, ["lhu\t$t3, 0($t5)"],
                 ["lbu\t$t3, 0($t5)", "lbu\t$t9, -1($t5)", "sll\t$t9, $t9, 8", "or\t$t3, $t3, $t9"], r)
        g.C(f'{{ uint32_t v, a = USEX16(R[{n}]); GSU.vLastRamAdr = R[{n}]; '
            f'if (!(a & 1)) v = *(uint16_t *)(ram + a); else v = (uint32_t)ram[a] | ((uint32_t)ram[a ^ 1] << 8); '
            f'r15++; {g.cDW("v")} }}')
    g.inc(); g.dtail('$t3')

@fam('getb getbh getbl getbs', 'sd')
def f_getb(g, n, fm):
    rb = OFF['vRomBuffer']
    if fm == 'getb': g.A(f"lbu\t$t5, {rb}($s0)"); e = '(uint32_t)GSU.vRomBuffer'
    elif fm == 'getbs': g.A(f"lb\t$t5, {rb}($s0)"); e = 'SEX8(GSU.vRomBuffer)'
    elif fm == 'getbh':
        s = g.S(); g.A(f"lbu\t$t4, {rb}($s0)", f"andi\t$t5, {s}, 0xff", ".set push", ".set mips32r2",
                       "ins\t$t5, $t4, 8, 8", ".set pop")
        e = f'USEX8({g.cS}) | (USEX8(GSU.vRomBuffer) << 8)'
    else:
        s = g.S(); g.A(f"lbu\t$t4, {rb}($s0)", f"andi\t$t5, {s}, 0xff00", "or\t$t5, $t5, $t4")
        e = f'({g.cS} & 0xff00) | USEX8(GSU.vRomBuffer)'
    g.inc(); g.dtail('$t5')
    g.C(f'{{ uint32_t v = {e}; r15++; {g.cDW("v")} }}')

def color_asm(g, c):           # c: register holding the 8-bit colour; COLOR/GETC
    g.A(f"lw\t$t5, {OFF['vPlotOptionReg']}($s0)", f"andi\t$t9, {c}, 0xf0", f"srl\t$a2, {c}, 4",
        "or\t$t9, $t9, $a2", "andi\t$a2, $t5, 4", f"movn\t{c}, $t9, $a2",
        f"lw\t$t9, {OFF['vColorReg']}($s0)", "andi\t$t9, $t9, 0xf0", f"andi\t$a3, {c}, 0x0f",
        "or\t$t9, $t9, $a3", "andi\t$a2, $t5, 8", f"movn\t{c}, $t9, $a2", f"sw\t{c}, {OFF['vColorReg']}($s0)")
COLOR_C = ('if (GSU.vPlotOptionReg & 0x04) c = (c & 0xf0) | (c >> 4); '
           'if (GSU.vPlotOptionReg & 0x08) { GSU.vColorReg &= 0xf0; GSU.vColorReg |= c & 0x0f; } '
           'else GSU.vColorReg = USEX8(c);')

@fam('color', 's')
def f_color(g, n, fm):
    s = g.S(); g.A(f"andi\t$t4, {s}, 0xff"); color_asm(g, '$t4'); g.inc(); g.clr()
    g.C(f'{{ uint8_t c = (uint8_t){g.cS}; {COLOR_C} }} r15++; {g.cCLR}')

@fam('getc', 'nosd')
def f_getc(g, n, fm):
    g.A(f"lbu\t$t4, {OFF['vRomBuffer']}($s0)"); color_asm(g, '$t4'); g.inc()
    g.C(f'{{ uint8_t c = GSU.vRomBuffer; {COLOR_C} }} r15++;')

@fam('cmode', 's')
def f_cmode(g, n, fm):
    # POR = SREG; screen height 256 in OBJ mode else the real height; then
    # Snes9x's own fx_computeScreenPointers() (always called, as fx_cmode does)
    s = g.S()
    g.A(f"sw\t{s}, {OFF['vPlotOptionReg']}($s0)", f"andi\t$t4, {s}, 0x10",
        f"lw\t$t5, {OFF['vScreenRealHeight']}($s0)", "addiu\t$t9, $zero, 256")
    if 'cmode_obj' not in MUT: g.A("movn\t$t5, $t9, $t4")
    # t6/t7/t8 are caller-saved in o32: spilled/reloaded around the call
    nospill = 'cmode_nospill' in MUT
    g.A(f"sw\t$t5, {OFF['vScreenHeight']}($s0)", *(() if nospill else (f"sw\t$t8, {FR['vO']}($sp)",)),
        f"lw\t$gp, {FR['gp']}($sp)", "lw\t$t9, %call16(fx_computeScreenPointers)($gp)", "jalr\t$t9", "nop",
        *(() if nospill else (f"lw\t$t8, {FR['vO']}($sp)", f"lw\t$t7, {FR['cbase']}($sp)", f"lw\t$t6, {FR['T0']}($sp)")),
        f"lw\t$v0, {OFF['pvRamBank']}($s0)")
    g.inc(); g.clr()
    obj = '0' if 'cmode_obj' in MUT else '(GSU.vPlotOptionReg & 0x10)'
    g.C(f'GSU.vPlotOptionReg = {g.cS}; if ({obj}) GSU.vScreenHeight = 256; '
        f'else GSU.vScreenHeight = GSU.vScreenRealHeight; fx_computeScreenPointers(); {g.cCLR} r15++;')

# ---------------------------------------------------------------- fixed-register ops
@fam('inc dec', 'nosd')
def f_incdec(g, n, fm):
    d = 1 if fm == 'inc' else -1
    if n is GN:
        g.A("andi\t$t9, $t0, 0x3c", "addu\t$t9, $t9, $s0", "lw\t$t3, 0($t9)", f"addiu\t$s6, $t3, {d}",
            "sw\t$s6, 0($t9)", "move\t$s7, $s6"); g.inc(); return
    g.A(f"lw\t$t3, {4 * n}($s0)", f"addiu\t$s6, $t3, {d}", f"sw\t$s6, {4 * n}($s0)", "move\t$s7, $s6")
    g.inc()
    if n == 14: g.readr14('$s6')
    r14 = ' READR14;' if n == 14 and 'r14_norefill' not in MUT else ''
    g.C(f'R[{n}] {"+" if d > 0 else "-"}= 1; vS = R[{n}]; vZ = R[{n}]; r15++;{r14}')

@fam('ibt', 'nosd')
def f_ibt(g, n, fm):
    g.A("sll\t$t3, $s2, 24", "sra\t$t3, $t3, 24"); g.inc(); g.fetch(); g.inc(); g.wreg(n, '$t3')
    g.C(f'{{ uint8_t v = pipe; r15++; FETCH; r15++; {g.cWREG(n, "SEX8(v)")} }}')

@fam('iwt', 'nosd')
def f_iwt(g, n, fm):
    g.A("move\t$t3, $s2"); g.inc(); g.fetch('$t4'); g.inc(); g.fetch(); g.inc()
    g.A("sll\t$t4, $t4, 8", "or\t$t3, $t3, $t4"); g.wreg(n, '$t3')
    g.C(f'{{ uint32_t v = pipe; r15++; FETCH; r15++; v |= USEX8(pipe) << 8; FETCH; r15++; {g.cWREG(n, "v")} }}')

@fam('lms', 'nosd')
def f_lms(g, n, fm):
    g.A("sll\t$t3, $s2, 1", f"sw\t$t3, {OFF['vLastRamAdr']}($s0)"); g.inc(); g.fetch(); g.inc()
    g.A("addu\t$t5, $t3, $v0", "lhu\t$t4, 0($t5)"); g.wreg(n, '$t4')
    g.C(f'{{ uint32_t a = ((uint32_t)pipe) << 1, v; GSU.vLastRamAdr = a; r15++; FETCH; r15++; '
        f'v = *(uint16_t *)(ram + a); {g.cWREG(n, "v")} }}')

@fam('sms', 'nosd')
def f_sms(g, n, fm):
    v = g.R(n)
    if n == 15: g.A("move\t$t4, $s1"); v = '$t4'
    # the pipe byte is fetched BEFORE the store: a store into it does not change it
    g.A("sll\t$t3, $s2, 1", f"sw\t$t3, {OFF['vLastRamAdr']}($s0)"); g.inc()
    if 'sms_early' in MUT:
        g.A("addu\t$t5, $t3, $v0", f"sh\t{v}, 0($t5)"); g.fetch(); g.inc()
        g.C(f'{{ uint32_t v = {g.cR(n)}, a = ((uint32_t)pipe) << 1; GSU.vLastRamAdr = a; r15++; '
            f'*(uint16_t *)(ram + a) = (uint16_t)v; FETCH; r15++; }}')
        return
    g.fetch()
    g.A("addu\t$t5, $t3, $v0", f"sh\t{v}, 0($t5)"); g.inc()
    g.C(f'{{ uint32_t v = {g.cR(n)}, a = ((uint32_t)pipe) << 1; GSU.vLastRamAdr = a; r15++; FETCH; '
        f'*(uint16_t *)(ram + a) = (uint16_t)v; r15++; }}')

@fam('lm', 'nosd')
def f_lm(g, n, fm):
    g.A("move\t$t3, $s2"); g.inc(); g.fetch('$t4'); g.inc()
    g.A("sll\t$t4, $t4, 8", "or\t$t3, $t3, $t4"); g.fetch(); g.inc()
    g.A(f"sw\t$t3, {OFF['vLastRamAdr']}($s0)", "move\t$t5, $t3")
    r = g.lab('r')
    even_odd(g, '$t3', ["lhu\t$t4, 0($t5)"],
             ["lbu\t$t4, 0($t5)", "lbu\t$t9, -1($t5)", "sll\t$t9, $t9, 8", "or\t$t4, $t4, $t9"], r)
    g.wreg(n, '$t4')
    g.C(f'{{ uint32_t a = pipe, v; r15++; FETCH; r15++; a |= USEX8(pipe) << 8; FETCH; r15++; GSU.vLastRamAdr = a; '
        f'if (!(a & 1)) v = *(uint16_t *)(ram + a); else v = (uint32_t)ram[a] | ((uint32_t)ram[a ^ 1] << 8); '
        f'{g.cWREG(n, "v")} }}')

@fam('sm', 'nosd')
def f_sm(g, n, fm):
    v = g.R(n)
    if n == 15: g.A("move\t$t4, $s1"); v = '$t4'
    if v != '$t4': g.A(f"move\t$t4, {v}")
    g.A("move\t$t3, $s2"); g.inc(); g.fetch('$t5'); g.inc()
    # the last pipe fetch comes BEFORE the store (self-modifying code: a store into
    # the prefetched byte does not change it)
    early = 'sm_early' in MUT
    g.A("sll\t$t5, $t5, 8", "or\t$t3, $t3, $t5")
    if not early: g.fetch()
    g.A(f"sw\t$t3, {OFF['vLastRamAdr']}($s0)", "move\t$t5, $t3")
    r = g.lab('r')
    even_odd(g, '$t3', ["sh\t$t4, 0($t5)"], ["sb\t$t4, 0($t5)", "srl\t$t9, $t4, 8", "sb\t$t9, -1($t5)"], r)
    if early: g.fetch()
    g.inc()
    st = ('if (!(a & 1)) *(uint16_t *)(ram + a) = (uint16_t)v; '
          'else { ram[a] = (uint8_t)v; ram[a ^ 1] = (uint8_t)(v >> 8); } ')
    g.C(f'{{ uint32_t v = {g.cR(n)}, a = pipe; r15++; FETCH; r15++; a |= USEX8(pipe) << 8; '
        + (f'GSU.vLastRamAdr = a; {st}FETCH; r15++; }}' if early else f'FETCH; GSU.vLastRamAdr = a; {st}r15++; }}'))

@fam('loop', 'nosd')
def f_loop(g, n, fm):
    g.A("lw\t$t3, 48($s0)", "lw\t$t4, 52($s0)", "addiu\t$s6, $t3, -1", "sw\t$s6, 48($s0)", "move\t$s7, $s6",
        "andi\t$t5, $s6, 0xffff", "addiu\t$s1, $s1, 1")
    if 'loop_r13' in MUT: g.A("addiu\t$t4, $t4, 1")
    g.A("movn\t$s1, $t4, $t5")
    r13 = 'R[13] + 1' if 'loop_r13' in MUT else 'R[13]'
    g.C(f'vS = vZ = --R[12]; if ((uint16_t)R[12] != 0) r15 = {r13}; else r15++;')

@fam('link', 'nosd')
def f_link(g, n, fm):
    g.A(f"addiu\t$t3, $s1, {n}", "sw\t$t3, 44($s0)"); g.inc()
    g.C(f'R[11] = r15 + {n}; r15++;')

@fam('jmp', 'nosd')
def f_jmp(g, n, fm):
    g.A(f"lw\t$s1, {4 * n}($s0)")
    g.C(f'r15 = R[{n}];')

@fam('ljmp', 's')
def f_ljmp(g, n, fm):
    g.A(f"lw\t$t4, {4 * n}($s0)"); s = g.S()
    g.A("andi\t$t4, $t4, 0x7f", f"sw\t$t4, {OFF['vPrgBankReg']}($s0)", "sll\t$t5, $t4, 2", "addu\t$t5, $t5, $s0",
        f"lw\t$s3, {OFF['apvRomBank']}($t5)", f"sw\t$s3, {OFF['pvPrgBank']}($s0)", f"move\t$s1, {s}",
        f"andi\t$t9, {s}, 0xfff0", f"sw\t$t9, {OFF['vCacheBaseReg']}($s0)", "addiu\t$t9, $zero, 1",
        f"sb\t$t9, {OFF['bCacheActive']}($s0)")
    g.clr()
    g.C(f'GSU.vPrgBankReg = R[{n}] & 0x7f; prg = GSU.pvPrgBank = GSU.apvRomBank[GSU.vPrgBankReg]; r15 = {g.cS}; '
        f'GSU.bCacheActive = false; {{ uint32_t c = r15 & 0xfff0; if (GSU.vCacheBaseReg != c || !GSU.bCacheActive) '
        f'{{ GSU.bCacheActive = false; GSU.vCacheBaseReg = c; GSU.bCacheActive = true; }} }} {g.cCLR}')

@fam('ramb', 's')
def f_ramb(g, n, fm):
    s = g.S()
    g.A(f"andi\t$t4, {s}, 3", f"sw\t$t4, {OFF['vRamBankReg']}($s0)", "sll\t$t5, $t4, 2", "addu\t$t5, $t5, $s0",
        f"lw\t$v0, {OFF['apvRamBank']}($t5)", f"sw\t$v0, {OFF['pvRamBank']}($s0)")
    g.inc(); g.clr()
    g.C(f'GSU.vRamBankReg = {g.cS} & (FX_RAM_BANKS - 1); ram = GSU.pvRamBank = GSU.apvRamBank[GSU.vRamBankReg & 0x3]; r15++; {g.cCLR}')

@fam('romb', 's')
def f_romb(g, n, fm):
    s = g.S()
    g.A(f"andi\t$t4, {s}, 0x7f", f"sw\t$t4, {OFF['vRomBankReg']}($s0)", "sll\t$t5, $t4, 2", "addu\t$t5, $t5, $s0",
        f"lw\t$t5, {OFF['apvRomBank']}($t5)", f"sw\t$t5, {OFF['pvRomBank']}($s0)")
    g.inc(); g.clr()
    g.C(f'GSU.vRomBankReg = USEX8({g.cS}) & 0x7f; GSU.pvRomBank = GSU.apvRomBank[GSU.vRomBankReg]; r15++; {g.cCLR}')

# ---------------------------------------------------------------- branches
BR = {'bra': None, 'bge': ('sov', 'movn'), 'blt': ('sov', 'movz'), 'bne': ('z', 'movn'), 'beq': ('z', 'movz'),
      'bpl': ('s', 'movz'), 'bmi': ('s', 'movn'), 'bcc': ('c', 'movz'), 'bcs': ('c', 'movn'),
      'bvc': ('ov', 'movn'), 'bvs': ('ov', 'movz')}
BRC = {'bra': None, 'bge': '(TEST_S != 0) == (TEST_OV != 0)', 'blt': '(TEST_S != 0) != (TEST_OV != 0)',
       'bne': '!TEST_Z', 'beq': 'TEST_Z', 'bpl': '!TEST_S', 'bmi': 'TEST_S', 'bcc': '!TEST_CY', 'bcs': 'TEST_CY',
       'bvc': '!TEST_OV', 'bvs': 'TEST_OV'}
def f_branch(g, fm):
    g.A("sll\t$t3, $s2, 24", "sra\t$t3, $t3, 24")
    if fm == 'bra':
        g.inc(); g.fetch(); g.A("addu\t$s1, $s1, $t3")
        g.C('{ uint8_t v = pipe; r15++; FETCH; r15 += SEX8(v); }'); return
    kind, mv = BR[fm]
    if fm == 'bge' and 'bge_inv' in MUT: mv = 'movz'
    cond = {'z': ["andi\t$t5, $s7, 0xffff"], 's': ["andi\t$t5, $s6, 0x8000"], 'c': ["andi\t$t5, $s8, 1"],
            'ov': ["sra\t$t5, $t8, 15", "addiu\t$t5, $t5, 1", "sltiu\t$t5, $t5, 2"],
            'sov': [".set push", ".set mips32r2", "ext\t$t4, $s6, 15, 1", ".set pop", "sra\t$t5, $t8, 15",
                    "addiu\t$t5, $t5, 1", "sltiu\t$t5, $t5, 2", "xor\t$t5, $t5, $t4"]}[kind]
    cr = '$t5'      # BCC/BCS: TEST_CY = vCarry & 1 (exact even if vCarry were not 0/1)
    g.A(*cond); g.inc(); g.fetch()
    g.A("addiu\t$a2, $zero, 1", f"{mv}\t$a2, $t3, {cr}", "addu\t$s1, $s1, $a2")
    c = BRC[fm]
    if fm == 'bge' and 'bge_inv' in MUT: c = '!(' + c + ')'
    g.C(f'{{ uint8_t v = pipe; r15++; FETCH; if ({c}) r15 += SEX8(v); else r15++; }}')

for b in BR: FAM[b] = ('br', None)
for nm in ('to', 'from', 'with', 'alt1', 'alt2', 'alt3'): FAM[nm] = (nm if not nm.startswith('alt') else 'alt', None)
FAM['stop'] = ('stop', None)
FAM['plot_2bit'] = ('plot', None)      # 0x4c ALT0/ALT2: table entry patched per screen mode
FAM['rpix_2bit'] = ('rpix', None)      # 0x4c ALT1/ALT3
FAM['obj_func'] = ('fb', None)

# ---------------------------------------------------------------- PLOT / RPIX
# 0x4c ALT0/ALT2 = PLOT and ALT1/ALT3 = RPIX are the entries Snes9x patches at
# run time (fx_readRegisterSpaceForUse) to fx_apfPlotTable[vMode] /
# fx_apfPlotTable[vMode + 5].  At session entry each core compares the live
# fx_apfOpcodeTable[0x04c/0x24c/0x14c/0x34c] with fx_apfPlotTable[] and keeps a
# selector per entry: 0 = 4-bit routine, 1 = 2-bit, 2 = 8-bit, 3 = anything
# else (generic fallback = call whatever the table holds).  The native bodies
# are transcriptions of fx_plot_{2,4,8}bit / fx_rpix_{2,4,8}bit; the screen
# geometry (SCMR height, OBJ mode, SCBR) comes from Snes9x's own GSU.apvScreen[]
# and GSU.x[] tables, exactly as the C routines use them.
PLANES = [0x00, 0x01, 0x10, 0x11, 0x20, 0x21, 0x30, 0x31]
# PLOT writes the bit planes as halfword read-modify-writes: planes (0, 1),
# (0x10, 0x11), (0x20, 0x21), (0x30, 0x31) are byte pairs at an even offset from
# a, and a is even whenever GSU.pvScreenBase is (every GSU.apvScreen[]/GSU.x[]
# increment of fx_computeScreenPointers is even, (y & 7) << 1 is even;
# Snes9x's GSU RAM is calloc'ed).  The session prologue checks the parity of
# pvScreenBase and apvScreen[0] and sends PLOT to Snes9x's C routine if either
# is odd.  vv = 0x80808080 >> (x & 7) holds v = 128 >> (x & 7) in every byte;
# PMASK[c & 0xf] has 0xff in byte i iff colour bit i is set, so for the pair
# (0, 1): h = (h & ~vv) | (vv & PMASK[c] & 0xffff), and (0x10, 0x11) takes the
# upper half.  The table sits right after the dispatch tables (t6 + PMASK_OFF).
PMASK_OFF = NSTATE * TBLB
def pmask(c):
    m = 0
    for i in range(4):
        b = (2 if 'plot_p3' in MUT else 3) if i == 3 else i      # plot_p3: plane 3 takes colour bit 2
        if c & (1 << b): m |= 0xff << (8 * i)
    return m
PMASK = [pmask(c) for c in range(16)]

def plot_addr_asm(with_notv):
    # in: t3 = R1, t4 = R2 (only the low bytes are used).  out: t9 = a, v1 = v, a3 = ~v
    a = ["srl\t$t9, $t9, 1", "addu\t$t9, $t9, $s0", f"lw\t$t9, {OFF['apvScreen']}($t9)",
         "andi\t$v1, $t3, 0xf8", "srl\t$v1, $v1, 1", "addu\t$v1, $v1, $s0", f"lw\t$v1, {OFF['x']}($v1)",
         "andi\t$a3, $t4, 7", "sll\t$a3, $a3, 1", "addu\t$t9, $t9, $v1", "addu\t$t9, $t9, $a3",
         "andi\t$a3, $t3, 7", "addiu\t$v1, $zero, 128", "srlv\t$v1, $v1, $a3"]
    if with_notv: a.append("nor\t$a3, $v1, $zero")
    return a          # caller supplies the first instruction: andi $t9, $t4, 0xf8

def plot_body(d, L, inline):
    """asm (body, transparent-pixel path) and C body of fx_plot_{d}bit; entered with t3 = R1,
    t4 = R2.  The transparent path ends in NEXT (inline: emitted right after the handler) or
    in a branch to the shared Lnext (cold bodies)."""
    a = [f"{L}:", "addiu\t$t5, $t3, 1", "sw\t$t5, 4($s0)", "addiu\t$s1, $s1, 1", "move\t$s4, $t6",
         f"lw\t$t5, {OFF['vPlotOptionReg']}($s0)", f"lw\t$a2, {OFF['vColorReg']}($s0)"]
    # v1 = the colour bits the transparency test looks at; zero -> test of POR bit 0
    tr = [f"{L}_tr:", "andi\t$t1, $t5, 1" if 'plot_opaque' not in MUT else "move\t$t1, $zero",
          f"bnez\t$t1, {L}_go", "nop"] + (NEXT if inline else ["b\tLnext", "nop"])
    cold = []
    if d < 8:
        a += ["andi\t$t9, $t5, 2", f"bnez\t$t9, {L}_dith", "andi\t$v1, $a2, 0xf", f"{L}_dd:"]
        cold += [f"{L}_dith:", "xor\t$a3, $t3, $t4", "andi\t$a3, $a3, 1", "srl\t$v1, $a2, 4",
                 ("movz" if 'plot_dither' in MUT else "movn") + "\t$a2, $v1, $a3", f"b\t{L}_dd", "andi\t$v1, $a2, 0xf"]
    else:
        a += ["andi\t$v1, $a2, 0xf", "andi\t$a3, $t5, 0x10", "andi\t$t1, $a2, 0xff", "movn\t$v1, $t1, $a3"]
    a += [f"beqz\t$v1, {L}_tr", "andi\t$t9, $t4, 0xf8", f"{L}_go:"]
    # t0 = PMASK[c & 0xf] (v1 is c & 0xf for 2/4-bit)
    if d == 8: a += ["andi\t$t0, $a2, 0xf", "sll\t$t0, $t0, 2"]
    else: a += ["sll\t$t0, $v1, 2"]
    a += ["addu\t$t0, $t0, $t6", f"lw\t$t0, {PMASK_OFF}($t0)"]
    a += plot_addr_asm(False)[:11]           # t9 = a
    a += ["andi\t$a3, $t3, 7", "lui\t$v1, 0x8080", "ori\t$v1, $v1, 0x8080", "srlv\t$v1, $v1, $a3",
          "and\t$t0, $t0, $v1", "nor\t$a3, $v1, $zero",
          "lhu\t$t5, 0($t9)", "and\t$t5, $t5, $a3", "or\t$t5, $t5, $t0", "sh\t$t5, 0($t9)"]
    if d >= 4:
        a += ["lhu\t$t5, 0x10($t9)", "and\t$t5, $t5, $a3", "srl\t$t1, $t0, 16", "or\t$t5, $t5, $t1", "sh\t$t5, 0x10($t9)"]
    if d == 8:
        a += ["srl\t$t1, $a2, 4", "andi\t$t1, $t1, 0xf", "sll\t$t1, $t1, 2", "addu\t$t1, $t1, $t6",
              f"lw\t$t1, {PMASK_OFF}($t1)", "and\t$t1, $t1, $v1",
              "lhu\t$t5, 0x20($t9)", "and\t$t5, $t5, $a3", "or\t$t5, $t5, $t1", "sh\t$t5, 0x20($t9)",
              "lhu\t$t5, 0x30($t9)", "and\t$t5, $t5, $a3", "srl\t$t1, $t1, 16", "or\t$t5, $t5, $t1", "sh\t$t5, 0x30($t9)"]
    op1 = '0' if 'plot_opaque' in MUT else '(GSU.vPlotOptionReg & 0x01)'
    if d < 8:
        hi, lo = ('(uint8_t)GSU.vColorReg', '(uint8_t)(GSU.vColorReg >> 4)') if 'plot_dither' in MUT else \
                 ('(uint8_t)(GSU.vColorReg >> 4)', '(uint8_t)GSU.vColorReg')
        cc = (f'if (GSU.vPlotOptionReg & 0x02) c = ((x ^ y) & 1) ? {hi} : {lo}; else c = (uint8_t)GSU.vColorReg; '
              f'if (!{op1} && !(c & 0xf)) NEXT;')
    else:
        cc = (f'c = (uint8_t)GSU.vColorReg; if (!(GSU.vPlotOptionReg & 0x10)) {{ if (!{op1} && !(c & 0xf)) NEXT; }} '
              f'else if (!{op1} && !c) NEXT;')
    hw = lambda o, v: f'*(uint16_t *)(a + 0x{o:02x}) = (uint16_t)((*(uint16_t *)(a + 0x{o:02x}) & ~vv) | {v});'
    cb = hw(0, 's')
    if d >= 4: cb += ' ' + hw(0x10, '(s >> 16)')
    if d == 8: cb += ' s = vv & PMASK[(c >> 4) & 0xf]; ' + hw(0x20, 's') + ' ' + hw(0x30, '(s >> 16)')
    c = (f'{{ uint32_t x = USEX8(R[1]), y = USEX8(R[2]), vv, s; uint8_t *a; uint8_t c; r15++; altb = T0; R[1]++; {cc} '
         f'a = GSU.apvScreen[y >> 3] + GSU.x[x >> 3] + ((y & 7) << 1); vv = 0x80808080u >> (x & 7); '
         f's = vv & PMASK[c & 0xf]; {cb} }}')
    return a, tr, cold, c

def rpix_body(d, L):
    """asm and C body of fx_rpix_{d}bit (CLRFLAGS comes first, so DREG is always R0)"""
    a = [f"{L}:", "addiu\t$s1, $s1, 1", "move\t$s4, $t6", "andi\t$t9, $t4, 0xf8"] + plot_addr_asm(False)
    cb = []
    for i, o in enumerate(PLANES[:d]):
        a += [f"lbu\t$t5, {o}($t9)", "and\t$t5, $t5, $v1"]
        if i == 0: a.append("sltu\t$a2, $zero, $t5")
        else: a += ["sltu\t$t5, $zero, $t5", f"sll\t$t5, $t5, {i}", "or\t$a2, $a2, $t5"]
        cb.append(f'd |= ((uint32_t)((a[0x{o:02x}] & v) != 0)) << {i};')
    dst, cdst = ('0($a1)', '*dreg') if 'rpix_dreg' in MUT else ('0($s0)', 'R[0]')
    a.append(f"sw\t$a2, {dst}")
    if d == 8: a.append("move\t$s7, $a2")
    c = (f'{{ uint32_t x = USEX8(R[1]), y = USEX8(R[2]), d = 0; uint8_t *a; uint8_t v; r15++; altb = T0; '
         f'a = GSU.apvScreen[y >> 3] + GSU.x[x >> 3] + ((y & 7) << 1); v = 128 >> (x & 7); {" ".join(cb)} '
         f'{cdst} = d;' + (' vZ = d;' if d == 8 else '') + ' }')
    return a, c

def ds_of(n): return 1 if n >= 14 else 0

# --------------------------------------------------------------------------
# Handler construction
handlers = {}        # key -> G
hweight = {}         # key -> weight
order_hint = {}      # key -> first-seen index

def _flat(x):
    if isinstance(x, tuple):
        for y in x: yield from _flat(y)
    else: yield str(x)
def key_label(key): return 'H_' + '_'.join(_flat(key)).replace('-', 'm')

def build(key):
    kind = key[0]
    if kind == 'fb': return None
    lab = key_label(key)
    if kind == 'gsd':        # ('gsd', fm, var): register-generic sd/s/d family handler
        fm, var = key[1], key[2]; g = G(lab, var); FAM[fm][1](g, GN, fm); return g
    if kind == 'gnosd':      # ('gnosd', fm): register-generic nosd family body
        fm = key[1]; g = G(lab, 'D'); FAM[fm][1](g, GN, fm); return g
    if kind == 'gto':        # ('gto', src): TO Rn, n < 14
        src = key[1]; g = G(lab, None)
        g.A("andi\t$t9, $t0, 0x3c", "addu\t$a1, $s0, $t9")
        if src == 'D': g.A("move\t$a0, $s0", f"addiu\t$s4, $t6, {kP(0, 0, 0) * TBLB}")
        elif src[1] != 0: g.A(f"addiu\t$s4, $t6, {kP(src[0], 0, 0) * TBLB}")
        g.inc(); return g
    if kind == 'gfrom':      # ('gfrom', src): FROM Rn, n < 15
        src = key[1]; g = G(lab, None)
        g.A("andi\t$t9, $t0, 0x3c", "addu\t$a0, $s0, $t9")
        if src == 'D': g.A("move\t$a1, $s0", f"addiu\t$s4, $t6, {kP(0, 0, 0) * TBLB}")
        g.inc(); return g
    if kind == 'gwith':      # ('gwith', src): WITH Rn, n < 14
        src = key[1]; g = G(lab, None)
        alt, b, ds = (0, 0, 0) if src == 'D' else src
        g.A("andi\t$t9, $t0, 0x3c", "addu\t$a0, $s0, $t9", "move\t$a1, $a0")
        if not (src != 'D' and (b, ds) == (1, 0)): g.A(f"addiu\t$s4, $t6, {kP(alt, 1, 0) * TBLB}")
        g.inc(); return g
    if kind == 'gmove':      # ('gmove',): MOVE Rn (TO with B), n < 14
        g = G(lab, 'P'); s_ = g.S(); g.wreg(GN, s_); g.inc(); g.clr(); return g
    if kind == 'gmoves':     # ('gmoves', ds): MOVES (FROM with B), n < 15
        ds = key[1]; g = G(lab, 'PS' if ds else 'P')
        v = g.R(GN)
        g.A(f"move\t$s6, {v}", "andi\t$t9, $s6, 0x80", "sll\t$t8, $t9, 16", "move\t$s7, $s6")
        g.inc(); g.dtail('$s6'); return g
    if kind == 'nosd':       # ('nosd', fn): body; P entry is emitted in front of it
        fn = key[1]; fm, n = famof(fn); g = G(lab, 'D'); FAM[fm][1](g, n, fm); return g
    if kind == 'sd':         # ('sd', fn, var)
        fn, var = key[1], key[2]; fm, n = famof(fn); g = G(lab, var); FAM[fm][1](g, n, fm); return g
    if kind == 'br':
        g = G(lab, None); f_branch(g, key[1]); return g
    if kind == 'stop':       # D body (P entry in front)
        g = G(lab, 'D')
        g.A(f"lw\t$t3, {OFF['vStatusReg']}($s0)", f"lw\t$t5, {OFF['pvRegisters']}($s0)", "addiu\t$t4, $zero, -33",
            "and\t$t3, $t3, $t4", "lbu\t$t5, 0x37($t5)", "ori\t$t4, $t3, 0x8000", "andi\t$t5, $t5, 0x80",
            "movz\t$t3, $t4, $t5", f"sw\t$t3, {OFF['vStatusReg']}($s0)", f"sw\t$zero, {OFF['vInstCount']}($s0)",
            f"sw\t$zero, {OFF['vPlotOptionReg']}($s0)", "addiu\t$s2, $zero, 1", "addiu\t$s1, $s1, 1",
            "move\t$s5, $zero", "b\tLexit", "move\t$s4, $t6")
        g.ended = True
        g.C('GSU.vStatusReg &= ~FLG_G; GSU.vInstCount = 0; if (!(GSU.pvRegisters[GSU_CFGR] & 0x80)) GSU.vStatusReg |= FLG_IRQ; '
            'GSU.vPlotOptionReg = 0; pipe = 1; altb = T0; r15++; cnt = 0; goto exit_wb;')
        return g
    if kind in ('plot', 'rpix'):   # ('plot', alt) alt 0/2, ('rpix', alt) alt 1/3
        alt = key[1]; g = G(lab, None); P = kind
        slot = FR[{'plot': 'psel', 'rpix': 'rsel'}[kind] + str(alt)]
        cv = {'plot': 'psel', 'rpix': 'rsel'}[kind] + str(alt)
        first = alt in (0, 1)          # the first handler carries the 4-bit body inline
        if first:
            g.A(f"lw\t$t9, {slot}($sp)", "lw\t$t3, 4($s0)", f"bnez\t$t9, L{P}sel", "lw\t$t4, 8($s0)")
            if kind == 'plot':
                body, tr, cold, cb = plot_body(4, f'L{P}4', True); g.cold += cold
                g.post += tr                   # transparent pixel: right after the handler (hot)
            else: body, cb = rpix_body(4, f'L{P}4')
            g.A(*body)
            g.C(f'sel = {cv}; if (__builtin_expect(sel != 0, 0)) goto {P}sel; {P}4: {cb}')
            # selector dispatch and the 2-bit / 8-bit bodies (cold)
            g.cold += [f"L{P}sel:", "addiu\t$t9, $t9, -1", f"beqz\t$t9, L{P}2", "addiu\t$t9, $t9, -1",
                       f"beqz\t$t9, L{P}8", "nop", "b\tLfallback", "nop"]
            g.ccold.append(f'{P}sel: if (sel == 1) goto {P}2; if (sel == 2) goto {P}8; op = 0x4c; goto Lfallback;')
            for dd in (2, 8):
                if kind == 'plot': body, tr, cold, cb = plot_body(dd, f'L{P}{dd}', False); g.cold += body + NEXT + tr + cold
                else: body, cb = rpix_body(dd, f'L{P}{dd}'); g.cold += body + NEXT
                g.ccold.append(f'{P}{dd}: {cb} NEXT;')
        else:
            g.A(f"lw\t$t9, {slot}($sp)", "lw\t$t3, 4($s0)", f"beqz\t$t9, L{P}4", "lw\t$t4, 8($s0)",
                f"b\tL{P}sel", "nop")
            g.ended = True
            g.C(f'sel = {cv}; if (sel == 0) goto {P}4; goto {P}sel;')
        return g
    if kind in ('mwith', 'mfrom'):  # WITH R15 / FROM R15 (B clear): enter state M (Sreg = R15)
        g = G(lab, None)
        g.A("bal\tLwbmode", "nop", "addiu\t$t3, $s0, 60", f"sw\t$t3, {OFF['pvSreg']}($s0)")
        if kind == 'mwith':
            g.A(f"sw\t$t3, {OFF['pvDreg']}($s0)", f"lw\t$t4, {OFF['vStatusReg']}($s0)", "ori\t$t4, $t4, 0x1000",
                f"sw\t$t4, {OFF['vStatusReg']}($s0)")
        g.A(f"addiu\t$s4, $t6, {K_M * TBLB}")
        g.inc()
        g.C('WBMODE; GSU.pvSreg = &R[15];' + (' GSU.pvDreg = &R[15]; GSU.vStatusReg |= FLG_B;' if kind == 'mwith' else '')
            + f' altb = T0 + {K_M * 256}; r15++;')
        return g
    if kind == 'to':         # ('to', n, src) src: 'D' or (alt, ds)
        n, src = key[1], key[2]; g = G(lab, None)
        g.A(f"addiu\t$a1, $s0, {4 * n}")
        if src == 'D':
            tk = kP(0, 0, ds_of(n))
            g.A("move\t$a0, $s0", f"addiu\t$s4, $t6, {tk * TBLB}")
            g.C(f'dreg = &R[{n}]; sreg = &R[0]; altb = T0 + {tk * 256}; r15++;')
        else:
            alt, ds = src; tk = kP(alt, 0, ds_of(n))
            if ds != ds_of(n): g.A(f"addiu\t$s4, $t6, {tk * TBLB}")
            g.C(f'dreg = &R[{n}];' + (f' altb = T0 + {tk * 256};' if ds != ds_of(n) else '') + ' r15++;')
        g.inc(); return g
    if kind == 'move':       # ('move', n): TO with B set
        n = key[1]; g = G(lab, 'P'); s = g.S()
        if n == 15: g.A(f"move\t$s1, {s}")
        else: g.wreg(n, s); g.inc()
        g.clr()
        if n == 15: g.C('r15 = *sreg; altb = T0;')
        else: g.C(f'{g.cWREG(n, "*sreg")} altb = T0; r15++;')
        return g
    if kind == 'from':       # ('from', n, src) src 'D' or 'P'
        n, src = key[1], key[2]; g = G(lab, None)
        g.A(f"addiu\t$a0, $s0, {4 * n}")
        if src == 'D':
            tk = kP(0, 0, 0); g.A("move\t$a1, $s0", f"addiu\t$s4, $t6, {tk * TBLB}")
            g.C(f'sreg = &R[{n}]; dreg = &R[0]; altb = T0 + {tk * 256}; r15++;')
        else: g.C(f'sreg = &R[{n}]; r15++;')
        g.inc(); return g
    if kind == 'moves':      # ('moves', n, ds): FROM with B set
        n, ds = key[1], key[2]; g = G(lab, 'PS' if ds else 'P')
        v = g.R(n)
        g.A(f"move\t$s6, {v}", "andi\t$t9, $s6, 0x80", "sll\t$t8, $t9, 16", "move\t$s7, $s6")
        g.inc(); g.dtail('$s6')
        g.C(f'{{ uint32_t v = {g.cR(n)}; r15++; {g.cDW("v")} vO = (v & 0x80) << 16; vS = v; vZ = v; }}')
        return g
    if kind == 'with':       # ('with', n, src) src 'D' or (alt, b, ds)
        n, src = key[1], key[2]; g = G(lab, None)
        if src == 'D': alt, b, ds = 0, 0, 0
        else: alt, b, ds = src
        tk = kP(alt, 1, ds_of(n))
        g.A(f"addiu\t$a0, $s0, {4 * n}", "move\t$a1, $a0")
        same = src != 'D' and (b, ds) == (1, ds_of(n))
        if not same: g.A(f"addiu\t$s4, $t6, {tk * TBLB}")
        g.C(f'sreg = dreg = &R[{n}];' + ('' if same else f' altb = T0 + {tk * 256};') + ' r15++;')
        g.inc(); return g
    if kind == 'alt':        # ('alt', x, src) src 'D' or (alt, b, ds)
        x, src = key[1], key[2]; g = G(lab, None)
        if src == 'D':
            tk = kP(x, 0, 0); g.A("move\t$a0, $s0", "move\t$a1, $s0", f"addiu\t$s4, $t6, {tk * TBLB}")
            g.C(f'sreg = dreg = &R[0]; altb = T0 + {tk * 256}; r15++;')
        else:
            alt, b, ds = src; tk = kP(alt | x, 0, ds)
            same = tk == kP(alt, b, ds)
            if not same: g.A(f"addiu\t$s4, $t6, {tk * TBLB}")
            g.C(('' if same else f'altb = T0 + {tk * 256}; ') + 'r15++;')
        g.inc(); return g
    raise SystemExit(f'unknown key {key}')

def entry_key(k, op):
    """handler key for table k, opcode op; also returns whether the entry is a P entry of a nosd/stop body"""
    if k == K_M: return ('fb',), False
    if k == 0: alt, b, ds = 0, 0, 0
    else: alt, b, ds = decodeP(k)
    fn = TABLE[(alt << 8) | op]; fm, n = famof(fn)
    cls = FAM[fm][0]
    if cls == 'fb': return ('fb',), False
    if cls in ('nosd', 'stop'):
        return (('stop',) if cls == 'stop' else ('nosd', fn)), k != 0
    if cls in ('s', 'd', 'sd'):
        if k == 0: return ('sd', fn, 'D'), False
        if cls != 's' and ds: return ('sd', fn, 'PS'), False
        return ('sd', fn, 'P'), False
    if cls == 'br': return ('br', fm), False
    if cls == 'plot': return ('plot', alt), False
    if cls == 'rpix': return ('rpix', alt), False
    if cls == 'to':
        if b: return ('move', n), False
        return ('to', n, 'D' if k == 0 else (alt, ds)), False
    if cls == 'from':
        if b: return ('moves', n, ds), False
        if n == 15: return ('mfrom',), False
        return ('from', n, 'D' if k == 0 else 'P'), False
    if cls == 'with':
        if n == 15: return ('mwith',), False
        return ('with', n, 'D' if k == 0 else (alt, b, ds)), False
    if cls == 'alt':
        x = {'alt1': 1, 'alt2': 2, 'alt3': 3}[fm]
        return ('alt', x, 'D' if k == 0 else (alt, b, ds)), False
    raise SystemExit(fn)

def state_share(k):
    if k == 0: return 1.0
    if k == K_M: return 0.0
    alt, b, ds = decodeP(k)
    return (0.6 if alt == 0 else 0.3) * (0.15 if ds else 1.0) * (0.3 if b else 1.0)

TAB = [[None] * 256 for _ in range(NSTATE)]   # (key, is_pentry)
for k in range(NSTATE):
    for op in range(256):
        key, pe = entry_key(k, op)
        TAB[k][op] = (key, pe)
        if key not in handlers:
            handlers[key] = build(key); order_hint[key] = len(order_hint)
        if k == 0: alt = 0
        elif k == K_M: alt = 0
        else: alt = decodeP(k)[0]
        fn = TABLE[(alt << 8) | op]
        w = W.get(fn, 0.0)
        if key[0] == 'plot':    # 0x4c is patched at run time to the plot routine of the screen mode
            w = sum(W.get(f, 0.0) for f in ('fx_plot_2bit', 'fx_plot_4bit', 'fx_plot_8bit', 'fx_obj_func'))
        if key[0] == 'rpix':
            w = sum(W.get(f, 0.0) for f in ('fx_rpix_2bit', 'fx_rpix_4bit', 'fx_rpix_8bit'))
        hweight[key] = hweight.get(key, 0.0) + w * state_share(k)

if args.counts:     # measured (state, opcode) counts, normalised per file; the profile model only breaks ties
    cw = {}
    for cf in args.counts:
        ent = {}
        for l in open(cf):
            if l.startswith('gsu_count_k '):
                p = l.split(); k = int(p[1])
                for t in p[2:]:
                    o, n = t.split(':'); ent[(k, int(o, 16))] = int(n)
        tot = sum(ent.values()) or 1
        for (k, o), n in ent.items():
            key = TAB[k][o][0]; cw[key] = cw.get(key, 0.0) + n / tot
    for key in hweight: hweight[key] = cw.get(key, 0.0) + 1e-6 * hweight[key]
order = sorted((k for k in handlers if handlers[k] is not None), key=lambda k: (-hweight[k], order_hint[k]))
pentry_needed = set(k for row in TAB for (k, pe) in row if pe)

# --------------------------------------------------------------------------
# COMPACT (--compact, asm core only).  The 16 register (or 4-bit immediate)
# variants of a family are one handler that decodes the operand from the
# opcode ($t0 = op * 4 at every handler entry: NEXT computes it before the
# jump, the fallback relies on it too): R[n] is 0x3c & $t0 from GSU.avReg.
# Kept per-register: every operand whose semantics differ (R15 = $s1 read or
# a jump, R14 writes refill the ROM buffer, Dreg R14/R15 changes the ds
# table).  Generic operand ranges:
GEN_SDR = {'add', 'adc', 'sub', 'sbc', 'cmp', 'and', 'bic', 'or', 'xor', 'mult', 'umult'}   # Rn read, n < 15
GEN_SDI = {'add_i', 'adc_i', 'sub_i', 'and_i', 'bic_i', 'or_i', 'xor_i', 'mult_i', 'umult_i'}  # all n
GEN_LDST = {'stw', 'stb', 'ldw', 'ldb'}            # address register Rn (n < 12 exist)
GEN_NOSDW = {'inc', 'dec', 'ibt', 'iwt', 'lms', 'lm'}   # Rn write, n < 14
GEN_NOSDR = {'sms', 'sm'}                            # Rn read, n < 15
def asm_key(key):
    kind = key[0]
    if kind in ('sd', 'nosd'):
        fm, n = famof(key[1])
        if n is None: return key
        if kind == 'sd' and ((fm in GEN_SDR and n < 15) or fm in GEN_SDI or fm in GEN_LDST):
            return ('gsd', fm, key[2])
        w14 = 15 if 'gn_r14w' in MUT else 14       # mutation: R14 writes made generic (no refill)
        r15 = 16 if 'gn_r15' in MUT else 15        # mutation: R15 reads made generic (stale R15)
        if kind == 'sd' and fm in GEN_SDR and n < r15:
            return ('gsd', fm, key[2])
        if kind == 'nosd' and ((fm in GEN_NOSDW and n < w14) or (fm in GEN_NOSDR and n < r15)):
            return ('gnosd', fm)
        return key
    if kind == 'to' and key[1] < 14: return ('gto', key[2])
    if kind == 'from' and key[1] < 15: return ('gfrom', key[2])
    if kind == 'with' and key[1] < 14: return ('gwith', key[2])
    if kind == 'move' and key[1] < 14: return ('gmove',)
    if kind == 'moves' and key[1] < 15: return ('gmoves', key[2])
    return key
if args.compact:
    handlersA = {}; hweightA = {}; hintA = {}
    TABA = [[None] * 256 for _ in range(NSTATE)]
    for k in range(NSTATE):
        for op in range(256):
            key, pe = TAB[k][op]
            ka = asm_key(key)
            TABA[k][op] = (ka, pe)
            if ka not in handlersA:
                handlersA[ka] = handlers[key] if ka == key else build(ka); hintA[ka] = len(hintA)
    for key, w in hweight.items():
        ka = asm_key(key); hweightA[ka] = hweightA.get(ka, 0.0) + w
    orderA = sorted((k for k in handlersA if handlersA[k] is not None), key=lambda k: (-hweightA[k], hintA[k]))
    pentryA = set(k for row in TABA for (k, pe) in row if pe)
else:
    handlersA, hweightA, TABA, orderA, pentryA = handlers, hweight, TAB, order, pentry_needed

def lab_of(key, pe):
    if key == ('fb',): return 'Lfallback'
    return key_label(key) + ('_p' if pe else '')

# --------------------------------------------------------------------------
# asm emission
O = OFF
out = []
def E(*ls):
    for l in ls: out.append(l if l.endswith(':') or l.startswith(('.', '#')) else '\t' + l)

E('/* Generated by gen_gsu.py -- do not edit.  Mutations: %s */' % (','.join(sorted(MUT)) or 'none'))
FRSZ = FR['size']
def jit_only(*ls):           # lines of the GSU_JIT build only
    if args.jit: E('#ifdef GSU_JIT', *ls, '#endif')
def jit_alt(new, old):       # new with GSU_JIT, old without
    if args.jit: E('#ifdef GSU_JIT', *new, '#else', *old, '#endif')
    else: E(*old)
if args.jit:                 # two more frame words: FR_JT (probe table), FR_JP (profile table or 0)
    FRSZ = 'GSU_FRSZ'
    E('#ifdef GSU_JIT', f'#define GSU_FRSZ {FR["size"] + 8}', '#else', f'#define GSU_FRSZ {FR["size"]}', '#endif')
E('#if defined(GSU_ASM) || (defined(GSU_CHECK) && !defined(GSU_CHECK_CG))',
  '\t.set\tnoreorder', '\t.set\tnoat', '\t.abicalls',
  '\t.section .text.gsu_run,"ax",@progbits', '\t.align\t5', '\t.globl\tgsu_run', '\t.ent\tgsu_run',
  '\t.type\tgsu_run, @function', 'gsu_run:', f'\t.frame\t$sp, {FRSZ}, $ra', '\t.mask\t0xc0ff0000, -4')
E('.cpload\t$25')
SAVED = ['$s0', '$s1', '$s2', '$s3', '$s4', '$s5', '$s6', '$s7', '$fp', '$ra']
E(f"addiu\t$sp, $sp, -{FRSZ}", *[f"sw\t{r}, {FR['save'] + 4 * i}($sp)" for i, r in reversed(list(enumerate(SAVED)))],
  f"sw\t$gp, {FR['gp']}($sp)", f"sw\t$a0, {FR['n']}($sp)",
  "lw\t$s0, %got(GSU)($gp)", "lw\t$t3, %got(fx_apfOpcodeTable)($gp)", f"sw\t$t3, {FR['tbl']}($sp)",
  "lw\t$t7, %got(gsu_cbase)($gp)", "addiu\t$t7, $t7, %lo(gsu_cbase)", f"sw\t$t7, {FR['cbase']}($sp)",
  "lw\t$t6, %got(gsu_tables)($gp)", "addiu\t$t6, $t6, %lo(gsu_tables)", f"sw\t$t6, {FR['T0']}($sp)",
  "lw\t$t4, %got(fx_apfPlotTable)($gp)")
jit_only("lw\t$t0, %got(gsu_jit_ctx)($gp)", "lw\t$t1, 0($t0)", f"sw\t$t1, {FR['size']}($sp)",
         "lw\t$t1, 4($t0)", f"sw\t$t1, {FR['size'] + 4}($sp)")
# PLOT/RPIX selectors: which routine the live table entries hold (see plot_body)
for slot, ent, base in ((FR['psel0'], 0x04c, 0), (FR['psel2'], 0x24c, 0), (FR['rsel1'], 0x14c, 5), (FR['rsel3'], 0x34c, 5)):
    E(f"lw\t$a2, {4 * ent}($t3)", f"lw\t$a3, {4 * (base + 1)}($t4)", "beq\t$a2, $a3, 1f", "move\t$v1, $zero",
      f"lw\t$a3, {4 * base}($t4)", "beq\t$a2, $a3, 1f", "addiu\t$v1, $zero, 1",
      f"lw\t$a3, {4 * (base + 3)}($t4)", "beq\t$a2, $a3, 1f", "addiu\t$v1, $zero, 2", "addiu\t$v1, $zero, 3",
      '1:', f"sw\t$v1, {slot}($sp)")
if 'plot_noalign' not in MUT:   # odd screen base: PLOT through Snes9x's C routine (halfword planes)
    E(f"lw\t$a2, {O['pvScreenBase']}($s0)", f"lw\t$a3, {O['apvScreen']}($s0)", "or\t$a2, $a2, $a3",
      "andi\t$a2, $a2, 1", "beqz\t$a2, 1f", "addiu\t$v1, $zero, 3", f"sw\t$v1, {FR['psel0']}($sp)",
      f"sw\t$v1, {FR['psel2']}($sp)", '1:')
E(f"sw\t$a0, {O['vCounter']}($s0)",
  f"lw\t$t9, {O['pvRomBank']}($s0)", "lw\t$t4, 56($s0)", "andi\t$t4, $t4, 0xffff", "addu\t$t9, $t9, $t4",
  "lbu\t$t9, 0($t9)")
jit_only("lw\t$t1, 12($t0)", "bltz\t$t1, 1f", "nop")   # a cut session goes on (frogos_gsujit.c, jgo): its ROM buffer stays
E(f"sb\t$t9, {O['vRomBuffer']}($s0)", *(['1:'] if args.jit else []),
  f"lw\t$t3, {O['vStatusReg']}($s0)", "andi\t$t3, $t3, 0x20", "beqz\t$t3, Lret", "nop", "b\tLreload", "nop")
# exit on budget: s5 is already 0xffffffff (post-decrement)
E('Lexit_budget:', 'Lexit:',
  "sw\t$s1, 60($s0)", f"sb\t$s2, {O['vPipe']}($s0)", f"sw\t$s6, {O['vSign']}($s0)", f"sw\t$s7, {O['vZero']}($s0)",
  f"sw\t$s8, {O['vCarry']}($s0)", f"sw\t$t8, {O['vOverflow']}($s0)", f"sw\t$s5, {O['vCounter']}($s0)",
  "bal\tLwbmode", "nop",
  'Lret:', f"lw\t$t3, {O['vInstCount']}($s0)", f"lw\t$t4, {FR['n']}($sp)", "subu\t$v0, $t4, $t3",
  *[f"lw\t{r}, {FR['save'] + 4 * i}($sp)" for i, r in reversed(list(enumerate(SAVED)))],
  "jr\t$ra", f"addiu\t$sp, $sp, {FRSZ}")
E('gsu_cbase:')
# R14/R15 destination fixup for ds=1 tables (value already stored through Dreg,
# R15 incremented) and the shared Lnext: every Dreg = R14/R15 write passes here,
# so it sits in the hot area, in front of the handlers
E('Ldfix:', "addiu\t$t3, $s0, 56", "bne\t$a1, $t3, 1f", "lw\t$t4, 56($s0)",
  f"lw\t$t9, {O['pvRomBank']}($s0)", "andi\t$t4, $t4, 0xffff", "addu\t$t9, $t9, $t4", "lbu\t$t9, 0($t9)",
  "b\tLnext", f"sb\t$t9, {O['vRomBuffer']}($s0)", '1:', "lw\t$s1, 60($s0)")
jit_only("b\tLjprobe", "nop")
E('Lnext:', *NEXT)
if args.compact:    # the shared tail: NEXT without its opcode scaling (done in the branch delay slot)
    E('Lnextc:', *[l for l in NEXT if l != "sll\t$t0, $s2, 2"])

# --------------------------------------------------------------------------
# Block translator hooks (--jit).  A taken transfer, or a LOOP that falls through, in the default prefix
# state (every table except k = 0 leaves through Ljbrk) looks the state
# (host address of R15, pipe byte) up in the 512-entry probe table (FR_JT, 4 KiB
# aligned, 8 bytes per entry: host address, code).  The index is
# (R15 ^ pipe) & 0x1ff, so an address match also proves the pipe byte; the
# block's own entry checks the bits of R15 above 16.  On a miss with FR_JP set
# (a profiling session) Ljtrain counts the state in the profile table
# (1 << JP_BITS entries, 4 KiB aligned: host address, count << 8 | pipe; the word
# at -4 counts all of them), else the interpreter goes on.
FR_JT, FR_JP = FR['size'], FR['size'] + 4
JP_BITS = 7                                 # GSU_JIT_NPROF of gsu_jit_gen.h (gen_jit.py)
JPROBE = ['Ljprobe:', "andi\t$t2, $s1, 0xffff", f"lw\t$t9, {FR_JT}($sp)", "xor\t$t1, $t2, $s2", "addu\t$t2, $t2, $s3",
          '.set push', '.set mips32r2', "ins\t$t9, $t1, 3, 9", '.set pop', "lw\t$t0, 0($t9)", "lw\t$t1, 4($t9)",
          "bne\t$t0, $t2, Ljmiss", "sll\t$t0, $s2, 2", "jr\t$t1", "nop",
          'Ljmiss:', f"lw\t$t9, {FR_JP}($sp)", "addu\t$t1, $t0, $s4", "bnez\t$t9, Ljtrain", "lw\t$t1, 0($t1)",
          "beqz\t$s5, Lexit_budget", "addiu\t$s5, $s5, -1", "addu\t$t1, $t1, $t7", "jr\t$t1", "lbu\t$s2, 0($t2)"]
JCOLD = ['Ljbr:', "bne\t$s4, $t6, Ljbrk", "addu\t$s1, $s1, $t3", "b\tLjprobe", "addiu\t$s1, $s1, -1",
         'Ljbrk:', "b\tLnext", "addiu\t$s1, $s1, -1",
         'Ljtrain:', "lw\t$t0, -4($t9)", "srl\t$t1, $s1, 16", "bnez\t$t1, Lnext", "addiu\t$t0, $t0, 1", "sw\t$t0, -4($t9)",
         "sll\t$t0, $s2, 4", "xor\t$t0, $t0, $t2", '.set push', '.set mips32r2', f"ins\t$t9, $t0, 3, {JP_BITS}", '.set pop',
         "lw\t$t1, 0($t9)", "lw\t$t3, 4($t9)", "bne\t$t1, $t2, 1f", "andi\t$t4, $t3, 0xff", "bne\t$t4, $s2, 1f",
         "addiu\t$t5, $t3, 256", "b\tLnext", "sw\t$t5, 4($t9)",
         '1:', "srl\t$t4, $t3, 8", "beqz\t$t4, 2f", "addiu\t$t3, $t3, -256", "b\tLnext", "sw\t$t3, 4($t9)",
         '2:', "ori\t$t3, $s2, 256", "sw\t$t2, 0($t9)", "b\tLnext", "sw\t$t3, 4($t9)"]
def jit_handler(key, tail):
    """the GSU_JIT variant of a handler that ends in a taken transfer, or None"""
    if key == ('nosd', 'fx_loop'):
        return ["lw\t$t3, 48($s0)", "lw\t$t4, 52($s0)", "addiu\t$s6, $t3, -1", "andi\t$t5, $s6, 0xffff", "sw\t$s6, 48($s0)",
                "bnez\t$t5, Ljloop", "move\t$s7, $s6", "b\tLjprobe", "addiu\t$s1, $s1, 1", *["nop"] * (len(NEXT) - 1),   # the code behind a loop is looked up, too; the nops keep the handlers' places
                'Ljloop:', "addiu\t$t9, $s2, -0x4c", "beqz\t$t9, Ljspi", "addiu\t$t9, $s2, -0xd1", "beqz\t$t9, Ljfli",
                "move\t$s1, $t4", *JPROBE]
    if key[0] == 'br':
        g = handlersA[key]; a = list(g.a)
        if key[1] == 'bra': assert a[-1] == "addu\t$s1, $s1, $t3"; a.pop(); return schedule(a) + ["b\tLjbr", "addiu\t$s1, $s1, 1"]
        assert a[-1] == "addu\t$s1, $s1, $a2" and a[-3] == "addiu\t$a2, $zero, 1"
        mv = a[-2].split('\t')[0]; assert a[-2] == f"{mv}\t$a2, $t3, $t5"
        return schedule(a[:-3]) + [('bnez' if mv == 'movn' else 'beqz') + "\t$t5, Ljbr", "addiu\t$s1, $s1, 1", *tail]
    if key[0] == 'nosd' and (key[1].startswith('fx_jmp_') or key[1] == 'fx_iwt_r15'):
        a = schedule(handlersA[key].a); assert a[-1].split('\t')[1].startswith('$s1'), a
        return a[:-1] + ["b\tLjprobe", a[-1]]
    if key == ('move', 15) or (key[0] == 'sd' and key[1].startswith('fx_ljmp_')):
        a = schedule(handlersA[key].a)
        return a + ["b\tLjprobe", "nop"]
    return None
# --------------------------------------------------------------------------
# SPAN AND FILL (--jit).  Two loops as one operation each:
#   span   LOOP with PLOT in its delay slot and itself as the target (R13): the
#          polygon filler.  Rounds of (PLOT, LOOP).
#   fill   STW (R1) ; INC R1 ; LOOP ; INC R1 (delay slot), R13 at the STW, source
#          R0: the memory clear.  Rounds of (INC R1, STW, INC R1, LOOP).
# Callers: the translator's block of that shape (frogos_gsujit.c, H_SPAN and
# H_FILL) and the interpreter's LOOP handler (Ljspi, Ljfli: they check the
# shape; never in a profiling session, so the profile stays the one of the
# single instructions).
# Entry: $t1 = the loop's address, compared with R13 (all 32 bits), the state "R15 = R13, pipe byte = the delay
# slot's opcode, default prefix, R12 rounds to go", $s5 = the budget.
# Done: back to $ra in the state after the LOOP that falls through (its delay
# slot is in the pipe); the caller sets R15 and the pipe byte.
# Refused or cut short: on at Lnext in the entry state (R15 = $t1), so the
# interpreter runs the next round instruction by instruction.
# The span is refused outside the plain case: a PLOT routine other than the
# 4-bit one (or an odd screen base: psel0), x passing 255, a row at or below
# the screen height, a budget that ends inside.  Else it reads and writes every
# character cell it touches once.  A pixel at even x has bit 7, 5, 3 or 1
# (mask 0xaa), at odd x bit 6, 4, 2 or 0: in row y the pixels with (x ^ y)
# even are m = 0xaa >> (y & 1) and take the low nibble, the others the high one
# (dither); without dither both nibbles are the low one.  P = the colour's plane
# bytes, O = the pixels that are plotted at all (transparency).
# The fill takes min(R12, budget / 4) rounds, is refused at an odd address (byte
# swapped stores) and wraps at 64 KiB inside the RAM bank.
def sm(mut, new, old): return list(new) if mut in MUT else list(old)
JSPAN = ['Ljspan:', f"lw\t$t9, {FR['psel0']}($sp)", "lw\t$t3, 4($s0)", "lw\t$t5, 48($s0)",
         *sm('span_mode', ["nop"], ["bnez\t$t9, Ljspno"]), "lw\t$t2, 52($s0)", "lw\t$t4, 8($s0)",
         *sm('span_r13', ["nop"], ["bne\t$t2, $t1, Ljspno"]),
         "addiu\t$t0, $t5, -1", "andi\t$a2, $t3, 0xff", "andi\t$t0, $t0, 0xffff", "addu\t$a3, $a2, $t0",    # x, k - 1, last x
         "sltiu\t$t9, $a3, 256", *sm('span_xwrap', ["nop"], ["beqz\t$t9, Ljspno"]), f"lw\t$t9, {OFF['vScreenHeight']}($s0)",
         "andi\t$t4, $t4, 0xff", "sltu\t$t9, $t4, $t9", *sm('span_row', ["nop"], ["beqz\t$t9, Ljspno"]), "addiu\t$t0, $t0, 1",
         "sll\t$t2, $t0, 1", "sltu\t$t9, $s5, $t2", *sm('span_budget', ["nop"], ["bnez\t$t9, Ljspno"]),
         "addu\t$t9, $t3, $t0", "subu\t$s6, $t5, $t0",                                                            # R12, both flag words
         *sm('span_flags', ["nop"], ["move\t$s7, $s6"]), *sm('span_r12', ["sw\t$t5, 48($s0)"], ["sw\t$s6, 48($s0)"]),
         *sm('span_r1', ["addiu\t$t9, $t9, -1"], []), f"lw\t$t5, {OFF['vColorReg']}($s0)", "sw\t$t9, 4($s0)",
         f"lw\t$t9, {OFF['vPlotOptionReg']}($s0)", "subu\t$s5, $s5, $t2",
         # v1, t1 = the nibbles of the even and odd (x ^ y); a0, a1 = their pixels; t0 = P
         "andi\t$v1, $t5, 0xf", "srl\t$t1, $t5, 4", "andi\t$t1, $t1, 0xf", "andi\t$t0, $t9, 2", "movz\t$t1, $v1, $t0",
         "lui\t$a0, 0xaaaa", "ori\t$a0, $a0, 0xaaaa", *sm('span_dith', ["move\t$t2, $zero"], ["andi\t$t2, $t4, 1"]), "srlv\t$a0, $a0, $t2",
         "sll\t$t0, $v1, 2", "addu\t$t0, $t0, $t6", f"lw\t$t0, {PMASK_OFF}($t0)", "sll\t$t2, $t1, 2", "addu\t$t2, $t2, $t6",
         f"lw\t$t2, {PMASK_OFF}($t2)", "nor\t$a1, $a0, $zero", "and\t$t0, $t0, $a0", "and\t$t2, $t2, $a1", "or\t$t0, $t0, $t2",
         # a0 = O
         *sm('span_trans', ["nop", "nop"], ["movz\t$a0, $zero, $v1", "movz\t$a1, $zero, $t1"]),
         "or\t$a0, $a0, $a1", "andi\t$t9, $t9, 1", "addiu\t$t1, $zero, -1", "movn\t$a0, $t1, $t9",
         "beqz\t$a0, Ljspx", "andi\t$t1, $t4, 0xf8",
         # t1 = the row in cell column 0; v1, a1 = s0 + 4 * the first and last column; a2, a3 = their pixels
         "srl\t$t1, $t1, 1", "addu\t$t1, $t1, $s0", f"lw\t$t1, {OFF['apvScreen']}($t1)", "andi\t$t4, $t4, 7", "sll\t$t4, $t4, 1",
         "addu\t$t1, $t1, $t4", "srl\t$v1, $a2, 3", "sll\t$v1, $v1, 2", "addu\t$v1, $v1, $s0", "srl\t$a1, $a3, 3",
         "sll\t$a1, $a1, 2", "addu\t$a1, $a1, $s0", "andi\t$a2, $a2, 7", "addiu\t$t9, $zero, 0xff", "srlv\t$a2, $t9, $a2",
         "andi\t$a3, $a3, 7", "addiu\t$t9, $zero, 0x7f", "srlv\t$a3, $t9, $a3", "xori\t$a3, $a3, 0xff",
         *sm('span_last', ["addiu\t$a3, $zero, 0xff"], []), "beq\t$v1, $a1, Ljspc", "and\t$t9, $a2, $a3", "move\t$t9, $a2",
         # one cell: t9 = its pixels
         'Ljspc:', f"lw\t$t4, {OFF['x']}($v1)", "sll\t$a2, $t9, 8", "or\t$t9, $t9, $a2", "addu\t$t4, $t4, $t1", "lhu\t$t5, 0($t4)",
         "lhu\t$t2, 0x10($t4)", "and\t$t9, $t9, $a0", "nor\t$t3, $t9, $zero", "and\t$t5, $t5, $t3", "and\t$t2, $t2, $t3",
         "and\t$a2, $t0, $t9", "srl\t$t3, $t0, 16", "or\t$t5, $t5, $a2", "and\t$t3, $t3, $t9", "or\t$t2, $t2, $t3", "sh\t$t5, 0($t4)",
         "beq\t$v1, $a1, Ljspx", "sh\t$t2, 0x10($t4)", "addiu\t$v1, $v1, 4", "beq\t$v1, $a1, Ljspc", "move\t$t9, $a3",
         "nor\t$t9, $a0, $zero", "bnez\t$t9, Ljspc", "addiu\t$t9, $zero, 0xff",
         # whole cells of an opaque span
         "srl\t$t3, $t0, 16", 'Ljspw:', f"lw\t$t4, {OFF['x']}($v1)", "addiu\t$v1, $v1, 4", "addu\t$t4, $t4, $t1", "sh\t$t0, 0($t4)",
         "bne\t$v1, $a1, Ljspw", "sh\t$t3, 0x10($t4)", "b\tLjspc", "move\t$t9, $a3",
         'Ljspx:', "jr\t$ra", "nop",
         'Ljspno:', "move\t$s1, $t1", "b\tLnext", "addiu\t$s2, $zero, 0x4c"]
JFILL = ['Ljfill:', "lw\t$t3, 4($s0)", "lw\t$t5, 48($s0)", "lw\t$t2, 52($s0)", "addiu\t$a0, $t3, 1", "andi\t$t9, $a0, 1",
         *sm('fill_r13', ["nop"], ["bne\t$t2, $t1, Ljflno"]), "lw\t$t0, 0($s0)",
         *sm('fill_odd', ["nop"], ["bnez\t$t9, Ljflno"]), "addiu\t$t2, $t5, -1", "andi\t$t2, $t2, 0xffff", "addiu\t$t2, $t2, 1",   # k
         "srl\t$t4, $s5, 2", *sm('fill_partial', ["nop"], ["sltu\t$t9, $t4, $t2"]), "movn\t$t2, $t4, $t9", "beqz\t$t2, Ljflno", "sll\t$a2, $t2, 1",
         "subu\t$s6, $t5, $t2", "sw\t$s6, 48($s0)", "move\t$s7, $s6", "sll\t$t9, $t2, 2", "subu\t$s5, $s5, $t9",
         *sm('fill_k', ["addiu\t$a2, $a2, 2"], []), "addu\t$t3, $t3, $a2", "sw\t$t3, 4($s0)", "addiu\t$t9, $t3, -1",
         *sm('fill_last', ["nop"], [f"sw\t$t9, {OFF['vLastRamAdr']}($s0)"]), "andi\t$t0, $t0, 0xffff", "sll\t$t9, $t0, 16", "or\t$t0, $t0, $t9",
         "andi\t$a0, $a0, 0xffff",
         # a0 = address, a2 = bytes to go: up to the end of the bank, then on from its start
         'Ljfls:', "lui\t$t9, 1", "subu\t$t9, $t9, $a0", *sm('fill_wrap', ["move\t$t9, $a2"], []), "sltu\t$t4, $a2, $t9", "movn\t$t9, $a2, $t4", "subu\t$a2, $a2, $t9",
         "addu\t$a0, $a0, $v0", "addu\t$a1, $a0, $t9", "andi\t$t4, $a0, 2", "beqz\t$t4, 1f", "addiu\t$t4, $a1, -32",
         "sh\t$t0, 0($a0)", "addiu\t$a0, $a0, 2", '1:', "sltu\t$t9, $t4, $a0", "bnez\t$t9, 3f", "nop",
         '2:', *[f"sw\t$t0, {4 * i}($a0)" for i in range(8)], "addiu\t$a0, $a0, 32", "sltu\t$t9, $t4, $a0", "beqz\t$t9, 2b", "nop",
         '3:', "beq\t$a0, $a1, 5f", "nop", '4:', "sh\t$t0, 0($a0)", "addiu\t$a0, $a0, 2", "bne\t$a0, $a1, 4b", "nop",
         '5:', "bnez\t$a2, Ljfls", "move\t$a0, $zero", "andi\t$t9, $s6, 0xffff", "bnez\t$t9, Ljflno", "nop", "jr\t$ra", "nop",
         'Ljflno:', "move\t$s1, $t1", "b\tLnext", "addiu\t$s2, $zero, 0xd1"]
def jshape(pat, no, mut):      # the interpreter's test: not profiling, R13 below $FFF0, program not in GSU RAM, the code bytes
    a = [f"lw\t$t9, {FR_JP}($sp)", "andi\t$t2, $s1, 0xffff", f"bnez\t$t9, {no}", "ori\t$t9, $zero, 0xfff0", "sltu\t$t9, $t2, $t9", f"beqz\t$t9, {no}", f"lw\t$t9, {OFF['vPrgBankReg']}($s0)",
              "addiu\t$t9, $t9, -0x70", "sltiu\t$t9, $t9, 4", *sm(mut + '_ram', ["nop"], [f"bnez\t$t9, {no}"]), "addu\t$t2, $t2, $s3"]
    for i, b in pat:
        if mut + '_shape' in MUT and i: continue
        a += [f"lbu\t$t9, {i}($t2)", f"addiu\t$t9, $t9, -{b:#x}", f"bnez\t$t9, {no}", "nop"]
    return a
JINT = ['Ljspi:', "move\t$s1, $t4", *jshape([(0, 0x3c), (1, 0x4c)], 'Ljprobe', 'span'),
        "bal\tLjspan", "move\t$t1, $s1", "b\tLjprobe", "addiu\t$s1, $s1, 2",
        'Ljfli:', *jshape([(0, 0x31), (1, 0xd1), (2, 0x3c), (3, 0xd1)], 'Ljprobe', 'fill'),
        "bal\tLjfill", "move\t$t1, $s1", "b\tLjprobe", "addiu\t$s1, $s1, 4"]
asm_counts = {}
lu_before = lu_after = 0.0
for hi, key in enumerate(orderA):
    g = handlersA[key]
    if key in pentryA:
        E(lab_of(key, True) + ':', "move\t$s4, $t6")
    E(lab_of(key, False) + ':')
    sa = schedule(g.a)
    assert sorted(sa) == sorted(g.a), key
    jv = args.jit and jit_handler(key, NEXT if hi < args.inline_next else NEXTC)
    if jv: E('#ifdef GSU_JIT', *jv, '#else')
    lu_before += hweightA[key] * load_use_pairs(g.a); lu_after += hweightA[key] * load_use_pairs(sa)
    E(*sa)
    # --compact: all but the hottest handlers end in a branch to the shared
    # tail Lnextc, with NEXT's opcode scaling in the delay slot
    tail = NEXT if not args.compact or hi < args.inline_next else NEXTC
    if not g.ended: E(*tail)
    E(*g.post)
    if jv: E('#endif')
    asm_counts[key] = sum(1 for l in g.a if not l.endswith(':') and not l.startswith('.')) + (0 if g.ended else len(tail))
E('# ---- shared slow paths')
# write SFR alt/B, pvSreg, pvDreg from the table state (D, P or M)
E('Lwbmode:', "subu\t$t3, $s4, $t6", "srl\t$t3, $t3, 10", "beqz\t$t3, 2f", "sltiu\t$t4, $t3, 17",
  "beqz\t$t4, 3f", "addiu\t$t3, $t3, -1", "andi\t$t4, $t3, 3", "sll\t$t4, $t4, 8", ".set push", ".set mips32r2",
  "ext\t$t5, $t3, 2, 1", ".set pop", "sll\t$t5, $t5, 12", "or\t$t4, $t4, $t5", f"sw\t$a0, {O['pvSreg']}($s0)",
  "b\t4f", f"sw\t$a1, {O['pvDreg']}($s0)",
  '2:', "move\t$t4, $zero", f"sw\t$s0, {O['pvSreg']}($s0)", f"sw\t$s0, {O['pvDreg']}($s0)",
  '4:', f"lw\t$t5, {O['vStatusReg']}($s0)", f"addiu\t$t9, $zero, {~0x1300}", "and\t$t5, $t5, $t9",
  "or\t$t5, $t5, $t4", "jr\t$ra", f"sw\t$t5, {O['vStatusReg']}($s0)", '3:', "jr\t$ra", "nop")
# fallback: t0 = op*4, pipe already refetched, R15 not yet incremented, s5 decremented
E('Lfallback:', "sw\t$s1, 60($s0)", f"sb\t$s2, {O['vPipe']}($s0)", f"sw\t$s6, {O['vSign']}($s0)",
  f"sw\t$s7, {O['vZero']}($s0)", f"sw\t$s8, {O['vCarry']}($s0)", f"sw\t$t8, {O['vOverflow']}($s0)",
  f"sw\t$s5, {O['vCounter']}($s0)", "bal\tLwbmode", "nop",
  f"lw\t$t3, {O['vStatusReg']}($s0)", "srl\t$t4, $t0, 2", "andi\t$t3, $t3, 0x300", "or\t$t3, $t3, $t4",
  "sll\t$t3, $t3, 2", f"lw\t$t9, {FR['tbl']}($sp)", "addu\t$t9, $t9, $t3", "lw\t$t9, 0($t9)", "jalr\t$t9", "nop",
  f"lw\t$t3, {O['vStatusReg']}($s0)", "andi\t$t3, $t3, 0x20", "beqz\t$t3, Lret", "nop")
# reload everything from GSU and derive the table state
E('Lreload:', f"lw\t$t7, {FR['cbase']}($sp)", f"lw\t$t6, {FR['T0']}($sp)", "lw\t$s1, 60($s0)", f"lbu\t$s2, {O['vPipe']}($s0)",
  f"lw\t$s3, {O['pvPrgBank']}($s0)", f"lw\t$v0, {O['pvRamBank']}($s0)", f"lw\t$s6, {O['vSign']}($s0)",
  f"lw\t$s7, {O['vZero']}($s0)", f"lw\t$s8, {O['vCarry']}($s0)", f"lw\t$t8, {O['vOverflow']}($s0)",
  f"lw\t$s5, {O['vCounter']}($s0)", f"lw\t$a0, {O['pvSreg']}($s0)", f"lw\t$a1, {O['pvDreg']}($s0)",
  f"lw\t$t3, {O['vStatusReg']}($s0)", "addiu\t$t9, $s0, 60", "beq\t$a0, $t9, 7f", ".set push", ".set mips32r2",
  "ext\t$t4, $t3, 8, 2", "ext\t$t5, $t3, 12, 1", ".set pop", "or\t$t9, $t4, $t5", "bnez\t$t9, 6f", "nop",
  "bne\t$a0, $s0, 6f", "nop", "bne\t$a1, $s0, 6f", "nop")
jit_alt(["b\tLjprobe", "move\t$s4, $t6"], ["b\tLnext", "move\t$s4, $t6"])
E('6:', "addiu\t$t9, $s0, 56", "sltu\t$t9, $a1, $t9", "xori\t$t9, $t9, 1", "sll\t$t9, $t9, 3", "sll\t$t5, $t5, 2",
  "or\t$t9, $t9, $t5", "or\t$t9, $t9, $t4", "addiu\t$t9, $t9, 1", "sll\t$t9, $t9, 10", "b\tLnext",
  "addu\t$s4, $t6, $t9", '7:', f"addiu\t$t9, $zero, {K_M * TBLB}", "b\tLnext", "addu\t$s4, $t6, $t9")
jit_only(*JCOLD)
if args.jit:                 # PLOT for the blocks: the 4-bit body as a subroutine ($ra; $t3 = R1 is loaded in the delay slot)
    body, tr, cold, _ = plot_body(4, 'Ljplot', False)
    body = [l for l in body if l not in ("addiu\t$s1, $s1, 1", "move\t$s4, $t6", 'Ljplot:')]
    assert len(body) == sum(1 for l in plot_body(4, 'Ljplot', False)[0]) - 3 and tr[-2:] == ["b\tLnext", "nop"]
    jit_only('Ljplot:', "lw\t$t4, 8($s0)", *schedule(body)[:-1], "jr\t$ra", schedule(body)[-1], *tr[:-2], "jr\t$ra", "nop", *cold)
E('# ---- cold paths of handlers')
for key in orderA: E(*handlersA[key].cold)
jit_only(*JSPAN, *JFILL, *JINT)      # last, so that no handler moves; measured against 1.5, 3 and 4.5 KiB further on: here is best
E('gsu_core_end:', '\t.end\tgsu_run', '\t.size\tgsu_run, .-gsu_run')
# the probes make gsu_run larger: pad the section to its size without them (GSU_RUN_SIZE) plus one cache way,
# so that everything the order file places after it keeps its cache sets
jit_only('#ifdef GSU_RUN_SIZE', '\t.space\tGSU_RUN_SIZE + 8192 - (. - gsu_run)', '#endif')
E('\t.section .rodata.gsu_tables,"a",@progbits', '\t.align\t5')
jit_only('\t.globl\tgsu_jit_tabs', 'gsu_jit_tabs:')
E('gsu_tables:')
for k in range(NSTATE):
    E(f'# table {k}')
    for op in range(0, 256, 4):
        E('\t.word\t' + ', '.join(f'{lab_of(*TABA[k][o])} - gsu_cbase' for o in range(op, op + 4)))
E(f'# PLOT plane masks, at gsu_tables + {PMASK_OFF}', 'gsu_pmask:')
for i in range(0, 16, 4): E('\t.word\t' + ', '.join(f'0x{m:08x}' for m in PMASK[i:i + 4]))
if args.jit:
    exec(compile(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'gen_jit.py')).read(), 'gen_jit.py', 'exec'))
E('#endif /* GSU_ASM || GSU_CHECK */')
# all code labels become assembler-local (.L...): the object then carries only
# gsu_run, so profilers attribute the whole interpreter to it
_loc = re.compile(r'(?<![\w.$%])(H_\w+|L\w+|gsu_cbase|gsu_tables|gsu_pmask|gsu_core_end)\b')
out = [l if l.startswith(('/*', '#')) else _loc.sub(lambda m: '.L' + m.group(1), l) for l in out]
os.makedirs(args.out, exist_ok=True)
open(os.path.join(args.out, 'gsu_core.S'), 'w').write('\n'.join(out) + '\n')

# --------------------------------------------------------------------------
# C twin emission
C = []
C.append(f'/* Generated by gen_gsu.py -- do not edit.  Computed-goto C twin of gsu_core.S.  Mutations: {",".join(sorted(MUT)) or "none"} */')
C.append('#include <stddef.h>\n#include <stdint.h>\n#include <stdbool.h>\n#include "fxemu.h"\n#include "fxinst.h"')
C.append('/* FxRegs_s layout (mipsel o32) used by gsu_core.S: checked whenever gsu_core.S is assembled */')
C.append('#if defined(GSU_ASM) || (defined(GSU_CHECK) && !defined(GSU_CHECK_CG))')
for f, o in OFF.items():
    C.append(f'_Static_assert(offsetof(FxRegs_s, {f}) == {o}, "FxRegs_s.{f} moved: regenerate gsu_core.S");')
C.append('#endif')
C.append('#if defined(GSU_CG) || defined(GSU_CHECK_CG)')
C.append('''/* computed goto and label differences are GNU C: silence -Wpedantic/-Wpointer-arith */
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wpointer-arith"
#pragma GCC diagnostic ignored "-Wunused-label"''')
C.append('extern FxRegs_s GSU;')
C.append('/* PLOT plane masks (see gen_gsu.py PMASK) */')
C.append('static const uint32_t PMASK[16] = { ' + ', '.join(f'0x{m:08x}u' for m in PMASK) + ' };')
C.append('''/* PLOT/RPIX routine selector of a live opcode-table entry: 0 = 4-bit, 1 = 2-bit,
 * 2 = 8-bit, 3 = other (generic fallback) */
static uint32_t gsu_plotsel(void (*f)(void), int base)
{
   if (f == fx_apfPlotTable[base + 1]) return 0;
   if (f == fx_apfPlotTable[base]) return 1;
   if (f == fx_apfPlotTable[base + 3]) return 2;
   return 3;
}''')
C.append('''#undef TEST_S
#undef TEST_Z
#undef TEST_OV
#undef TEST_CY
#define TEST_S (vS & 0x8000)
#define TEST_Z (USEX16(vZ) == 0)
#define TEST_OV (vO >= 0x8000 || vO < -0x8000)
#define TEST_CY (vC & 1)
#define FETCH pipe = prg[USEX16(r15)]
#undef READR14
#define READR14 GSU.vRomBuffer = GSU.pvRomBank[USEX16(R[14])]
/* the opcode is not kept live across the dispatch: fallback entries are per-opcode stubs */
#define NEXT do { if (cnt-- == 0) goto exit_budget; { uint32_t o_ = pipe; FETCH; goto *(&&gsu_cbase + altb[o_]); } } while (0)
/* write SFR ALT1/ALT2/B and pvSreg/pvDreg from the table state (D or P; M keeps GSU's) */
#define WBMODE do { int k_ = (int)(altb - T0) >> 8; \\
   if (k_ == 0) { GSU.pvSreg = GSU.pvDreg = &R[0]; GSU.vStatusReg &= ~0x1300; } \\
   else if (k_ < %d) { int m_ = k_ - 1; GSU.pvSreg = sreg; GSU.pvDreg = dreg; \\
      GSU.vStatusReg = (GSU.vStatusReg & ~0x1300) | ((m_ & 3) << 8) | (((m_ >> 2) & 1) << 12); } } while (0)''' % K_M)
if args.cg_attr: C.append(f'__attribute__(({args.cg_attr}))')
C.append('uint32_t gsu_run_cg(uint32_t nInstructions)\n{')
tab_lines = []
for k in range(NSTATE):
    tab_lines.append('      ' + ', '.join(
        ('&&' + (f'FB_{o:02x}' if TAB[k][o][0] == ('fb',) else lab_of(*TAB[k][o])) + ' - &&gsu_cbase') for o in range(256)) + ',')
C.append('   static const int32_t T[%d * 256] = {\n%s\n   };' % (NSTATE, '\n'.join(tab_lines)))
C.append('''   uint32_t *const R = GSU.avReg;
   const int32_t *const T0 = T;
   uint32_t r15, pipe, vS, vZ, vC, cnt, op, sel;
   uint32_t psel0 = gsu_plotsel(fx_apfOpcodeTable[0x04c], 0), psel2 = gsu_plotsel(fx_apfOpcodeTable[0x24c], 0);
   const uint32_t rsel1 = gsu_plotsel(fx_apfOpcodeTable[0x14c], 5), rsel3 = gsu_plotsel(fx_apfOpcodeTable[0x34c], 5);
   int32_t vO;
   uint8_t *prg, *ram;
   uint32_t *sreg, *dreg;
   const int32_t *altb;

''' + ('' if 'plot_noalign' in MUT else '''   /* odd screen base: PLOT through Snes9x's C routine (halfword plane writes) */
   if ((((uintptr_t)GSU.pvScreenBase) | (uintptr_t)GSU.apvScreen[0]) & 1) psel0 = psel2 = 3;
''') + '''   GSU.vCounter = nInstructions;
   READR14;
   if (!(GSU.vStatusReg & FLG_G)) goto out;
reload:
   r15 = R[15]; pipe = GSU.vPipe; prg = GSU.pvPrgBank; ram = GSU.pvRamBank;
   vS = GSU.vSign; vZ = GSU.vZero; vC = GSU.vCarry; vO = GSU.vOverflow; cnt = GSU.vCounter;
   sreg = GSU.pvSreg; dreg = GSU.pvDreg;
   {
      uint32_t alt = (GSU.vStatusReg >> 8) & 3, b = (GSU.vStatusReg >> 12) & 1;
      if (sreg == &R[15]) altb = T0 + %d * 256;
      else if (!alt && !b && sreg == &R[0] && dreg == &R[0]) altb = T0;
      else altb = T0 + 256 * (1 + alt + 4 * b + 8 * (dreg >= &R[14]));
   }
   NEXT;
gsu_cbase:''' % K_M)
for key in order:
    g = handlers[key]
    if key in pentry_needed:
        C.append(f'{lab_of(key, True)}: altb = T0;')
    C.append(f'{lab_of(key, False)}: ' + ' '.join(x for x in g.c if x) + (' goto dfix;' if g.cdfix else '' if g.ended else ' NEXT;'))
COLD = ' __attribute__((cold));' if args.cg_cold else ''
for key in order:
    for l in handlers[key].ccold:
        lab, _, rest = l.partition(': '); C.append(f'{lab}:{COLD} {rest}')
fbops = sorted(set(o for k in range(NSTATE) for o in range(256) if TAB[k][o][0] == ('fb',)))
for i in range(0, len(fbops), 8):
    C.append(' '.join(f'FB_{o:02x}:{COLD} op = 0x{o:02x}; goto Lfallback;' for o in fbops[i:i + 8]))
C.append('''dfix:
   if (dreg == &R[14]) READR14; else r15 = R[15];
   NEXT;
Lfallback:%s
   R[15] = r15; GSU.vPipe = pipe; GSU.vSign = vS; GSU.vZero = vZ; GSU.vCarry = vC; GSU.vOverflow = vO;
   GSU.vCounter = cnt;
   WBMODE;
   (*fx_apfOpcodeTable[(GSU.vStatusReg & 0x300) | op])();
   if (!(GSU.vStatusReg & FLG_G)) goto out;
   goto reload;
exit_budget:%s
exit_wb:
   R[15] = r15; GSU.vPipe = pipe; GSU.vSign = vS; GSU.vZero = vZ; GSU.vCarry = vC; GSU.vOverflow = vO;
   GSU.vCounter = cnt;
   WBMODE;
out:
   return nInstructions - GSU.vInstCount;
}
#endif /* GSU_CG || GSU_CHECK_CG */''' % (COLD, COLD))
open(os.path.join(args.out, 'gsu_cg.c'), 'w').write('\n'.join(C) + '\n')

# --------------------------------------------------------------------------
# report
nat = sum(1 for k in range(NSTATE) for op in range(256) if TAB[k][op][0] != ('fb',))
print(f'{len(orderA)} asm handlers ({len(order)} C twin), {nat}/{NSTATE * 256} table entries native, '
      f'{sum(asm_counts.values())} hot-path instructions emitted; mutations: {",".join(sorted(MUT)) or "none"}',
      file=sys.stderr)
print(f'load-use pairs in handler bodies (incl. handler entry after the $s2 refetch), profile-weighted '
      f'per weighted handler execution: {lu_before / sum(hweightA.values()):.4f} before scheduling, '
      f'{lu_after / sum(hweightA.values()):.4f} after', file=sys.stderr)
with open(os.path.join(args.out, 'gsu_handlers.txt'), 'w') as f:
    for key in orderA:
        f.write(f'{hweightA[key]:.5f} {asm_counts[key]:3d} {lab_of(key, False)}\n')
# entry -> asm handler index map for the harness's coverage count (0 = fallback)
hidx = {key: i + 1 for i, key in enumerate(orderA)}
with open(os.path.join(args.out, 'entry_handler.inc'), 'w') as f:
    f.write(f'#define GSU_NHANDLERS {len(orderA)}\nstatic const unsigned short gsu_entry_handler[{NSTATE} * 256] = {{\n')
    for k in range(NSTATE):
        f.write(','.join(str(hidx.get(TABA[k][op][0], 0)) for op in range(256)) + ',\n')
    f.write('};\n')
