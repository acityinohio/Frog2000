# gen_jit.py -- block translator part of gen_gsu.py --jit (exec'd by it, shares its namespace).
#
# Templates: for every Super FX instruction family the translator handles, the
# instructions of the interpreter's own handler body (the same FAM emitters),
# without dispatch, R15 upkeep and prefix writes, with the GSU registers as
# holes in the 16-bit immediate fields.  source/gsu_jit.c copies them and fills:
#   N   4 * n (the register operand's offset in GSU.avReg)     S, D  4 * Sreg, 4 * Dreg
#   I   n, J  -n, K  ~n (the 4-bit immediate)                   C     a 16-bit constant
#   B   branch to the bail stub (the interpreter runs the instruction instead)
# A template writes nothing the interpreter would not write again the same way
# before its last bail.  Register use: t0, t1, t3..t5, t9, v1, a0..a3 are free
# inside a block; everything the interpreter pins keeps its meaning.
HOLES = '-NSDIJKCB'
class GJ(G):
    def __init__(self, name): super().__init__('jt_' + name, 'P')
    def S(self, t='$t3'): self.A(f"lw\t{t}, @S($s0)"); return t
    def R(self, n, t='$t4'):
        if n is GN: self.A(f"lw\t{t}, @N($s0)"); return t
        assert n < 14; return super().R(n, t)
    def imm(self, t='$t9'): self.A(f"addiu\t{t}, $zero, @I"); return t
    def inc(self): pass
    def clr(self): pass
    def fetch(self, dst='$s2'): raise SystemExit('fetch in a template')
    def wreg(self, n, v, r14=True):
        assert n is GN; self.A(f"sw\t{v}, @N($s0)")
    def dtail(self, v, post=()): self.A(f"sw\t{v}, @D($s0)", *post)
_even_odd = even_odd
def even_odd(g, addr_reg, even, odd, ret_lab):
    if not isinstance(g, GJ): return _even_odd(g, addr_reg, even, odd, ret_lab)
    g.A(f"andi\t$t9, {addr_reg}, 1", "bnez\t$t9, @B", "addu\t$t5, $t5, $v0", *even)
def peep(a):                                  # fold the immediate operand into the operation
    for i in range(len(a) - 1):
        if a[i] != "addiu\t$t9, $zero, @I": continue
        b = a[i + 1]; mm = re.match(r'(\w+)\t(\$\w+), (\$\w+), \$t9$', b)
        if mm and mm.group(1) in ('addu', 'subu', 'and', 'or', 'xor'):
            op, d, s_ = mm.groups()
            nw = {'addu': f"addiu\t{d}, {s_}, @I", 'subu': f"addiu\t{d}, {s_}, @J", 'and': f"andi\t{d}, {s_}, @I",
                  'or': f"ori\t{d}, {s_}, @I", 'xor': f"xori\t{d}, {s_}, @I"}[op]
            return a[:i] + [nw] + a[i + 2:]
        if b == "nor\t$t9, $t9, $zero": return a[:i] + ["addiu\t$t9, $zero, @K"] + a[i + 2:]
    return a

T = []                      # (name, lines)
def tpl(name, *lines): T.append((name, schedule(list(lines), None)))
F_S, F_D, F_NR, F_NW = 1, 2, 4, 8
KINDS = ['END', 'OP', 'IBT', 'IWT', 'LMS', 'SMS', 'LM', 'SM', 'BR', 'LOOP', 'JMP', 'LINK', 'CACHE', 'PLOT', 'TO', 'FROM', 'WITH', 'ALT']
famt = {}                   # family -> (kind, flags, template or branch condition)
tpl('MOVE', "lw\t$t3, @S($s0)", "sw\t$t3, @N($s0)")
tpl('MOVES', "lw\t$s6, @N($s0)", "andi\t$t9, $s6, 0x80", "sll\t$t8, $t9, 16", "move\t$s7, $s6", "sw\t$s6, @D($s0)")
tpl('R14', f"lw\t$t9, {OFF['pvRomBank']}($s0)", "lhu\t$t5, 56($s0)", "addu\t$t9, $t9, $t5", "lbu\t$t9, 0($t9)",
    f"sb\t$t9, {OFF['vRomBuffer']}($s0)")
tpl('LIS', "addiu\t$t3, $zero, @C", "sw\t$t3, @N($s0)")
tpl('LIU', "ori\t$t3, $zero, @C", "sw\t$t3, @N($s0)")
_vl = f"{OFF['vLastRamAdr']}($s0)"
tpl('LML', "ori\t$t3, $zero, @C", f"sw\t$t3, {_vl}", "lhu\t$t4, @C($v0)", "sw\t$t4, @N($s0)")
tpl('LMH', "ori\t$t3, $zero, @C", f"sw\t$t3, {_vl}", "addu\t$t5, $t3, $v0", "lhu\t$t4, 0($t5)", "sw\t$t4, @N($s0)")
tpl('SML', "lw\t$t4, @N($s0)", "ori\t$t3, $zero, @C", f"sw\t$t3, {_vl}", "sh\t$t4, @C($v0)")
tpl('SMH', "lw\t$t4, @N($s0)", "ori\t$t3, $zero, @C", f"sw\t$t3, {_vl}", "addu\t$t5, $t3, $v0", "sh\t$t4, 0($t5)")
tpl('LINK', "ori\t$t3, $zero, @C", "sw\t$t3, 44($s0)")
tpl('CACHE', "ori\t$t3, $zero, @C", "addiu\t$t4, $zero, 1", f"sw\t$t3, {OFF['vCacheBaseReg']}($s0)", f"sb\t$t4, {OFF['bCacheActive']}($s0)")
tpl('LOOP', "lw\t$t3, 48($s0)", "lw\t$t4, 52($s0)", "addiu\t$s6, $t3, -1", "sw\t$s6, 48($s0)", "andi\t$t5, $s6, 0xffff",
    "move\t$s7, $s6")
for d, nm in ((1, 'inc'), (-1, 'dec')):
    tpl(nm.upper(), "lw\t$t3, @N($s0)", f"addiu\t$s6, $t3, {d}", "move\t$s7, $s6", "sw\t$s6, @N($s0)")
    famt[nm] = ('OP', F_NR | F_NW, nm.upper())
tpl('C_Z', "andi\t$t5, $s7, 0xffff"); tpl('C_S', "andi\t$t5, $s6, 0x8000"); tpl('C_C', "andi\t$t5, $s8, 1")
tpl('C_OV', "sra\t$t5, $t8, 15", "addiu\t$t5, $t5, 1", "sltiu\t$t5, $t5, 2")
tpl('C_SOV', ".set push", ".set mips32r2", "ext\t$t4, $s6, 15, 1", ".set pop", "sra\t$t5, $t8, 15", "addiu\t$t5, $t5, 1",
    "sltiu\t$t5, $t5, 2", "xor\t$t5, $t5, $t4")
for x in (0, 2):
    tpl(f'PLOT{x}', f"lw\t$t9, {FR[f'psel{x}']}($sp)", "bnez\t$t9, @B", "addiu\t$t9, $t7, @C", "jalr\t$t9", "lw\t$t3, 4($s0)")
famt['plot_2bit'] = ('PLOT', 0, None)
famt['nop'] = ('OP', 0, None)
for nm in ('lsr rol not swap sex asr div2 ror lob hib merge add adc add_i adc_i sub sbc sub_i cmp and bic and_i bic_i or xor or_i '
           'xor_i mult umult mult_i umult_i fmult lmult stw stb sbk ldw ldb getb getbh getbl getbs color getc ramb romb').split():
    cls, f = FAM[nm]; g = GJ(nm)
    n = GN if nm in GEN_SDR | GEN_SDI | GEN_LDST else None
    f(g, n, nm)
    tpl(nm.upper(), *peep(g.a))
    famt[nm] = ('OP', (F_S if cls in ('s', 'sd') else 0) | (F_D if cls in ('d', 'sd') and nm != 'cmp' else 0) |
                (F_NR if nm in GEN_SDR | GEN_LDST else 0), nm.upper())
for nm, fl in (('ibt', F_NW), ('iwt', F_NW), ('lms', F_NW), ('lm', F_NW), ('sms', F_NR), ('sm', F_NR), ('loop', 0), ('link', 0),
               ('cache', 0), ('jmp', F_NR)):
    famt[nm] = (nm.upper(), fl, None)
for nm in BR: famt[nm] = ('BR', 0, 'BRA' if nm == 'bra' else nm)
for i, nm in enumerate(('to', 'from', 'with')): famt[nm] = (nm.upper(), 0, None)
for x in (1, 2, 3): famt[f'alt{x}'] = ('ALT', x, None)
even_odd = _even_odd
tid = {nm: i for i, (nm, _) in enumerate(T)}

# family info table and the (alt, opcode) -> family map
fams = ['']; rows = ['{ JK_END, 0, 0, 0 }']
opmap = []
for a_op in range(1024):
    fn = TABLE[a_op]; fm, n = famof(fn)
    if fm not in famt: opmap.append(0); continue
    if n is not None and fm != 'link': assert n == a_op & 15, (fn, a_op)
    if fm == 'link': assert n == a_op & 15 and 1 <= n <= 4
    if fm not in fams:
        k, fl, t = famt[fm]; inv = 0
        if k == 'BR':
            if t == 'BRA': tt = 'JT_NONE'
            else: kind, mv = BR[t]; tt = 'JT_C_' + kind.upper(); inv = int(mv == 'movz')     # inv: taken if t5 == 0
        else: tt = 'JT_' + t if t else 'JT_NONE'
        fams.append(fm); rows.append(f'{{ JK_{k}, {fl}, {tt}, {inv} }}')
    opmap.append(fams.index(fm))

# asm: the template words (assembled here, so the assembler and the audits see them), holes, offsets
E('#ifdef GSU_JIT', '\t.section .text.zz_gsujitdata,"ax",@progbits', '\t.align\t2')
E('\t.globl\tgsu_jit_words', '\t.globl\tgsu_jit_holes', '\t.globl\tgsu_jit_tpls', '\t.globl\tgsu_jit_labs', 'gsu_jit_words:')
holes = []; tpls = []
for nm, ls in T:
    st = len(holes); E(f'# {nm}')
    for l in ls:
        if l.startswith('.'): E(l); continue
        mm = re.search(r'@(\w)', l); holes.append(HOLES.index(mm.group(1)) if mm else 0)
        E(re.sub(r'@B', '.+4', re.sub(r'@[NSDIJKC]', '0', l)))
    tpls.append((st, len(holes) - st))
# the data: 8 KiB of .rodata, one cache way, so that all later data keeps its cache sets
E('\t.section .rodata.gsu_jit,"a",@progbits', '\t.align\t2', 'gsu_jit_holes:')
for i in range(0, len(holes), 24): E('\t.byte\t' + ', '.join(map(str, holes[i:i + 24])))
E('\t.align\t2', 'gsu_jit_tpls:')
for i in range(0, len(tpls), 8): E('\t.half\t' + ', '.join(f'{a}, {b}' for a, b in tpls[i:i + 8]))
E('\t.align\t2', 'gsu_jit_labs:', '\t.word\tLnext - gsu_cbase, Ljprobe - gsu_cbase', '\t.word\tLjplot - gsu_cbase', f'\t.word\t{len(holes)}', '\t.word\tLjspan - gsu_cbase, Ljfill - gsu_cbase')
E('\t.globl\tgsu_jit_fam', '\t.globl\tgsu_jit_opmap', 'gsu_jit_fam:', '# kind, flags, template, inverted branch')
_enum = {**{'JK_' + k: i for i, k in enumerate(KINDS)}, **{f'JT_{nm}': i for i, (nm, _) in enumerate(T)}, 'JT_NONE': 255}
for f, r_ in zip(fams, rows):
    v = [_enum.get(x.strip(), x.strip()) for x in r_.strip('{ }').split(',')]
    E(f"\t.byte\t{', '.join(map(str, v))}\t# {f or 'not translated'}")
E('gsu_jit_opmap:', '# (SFR ALT bits << 8 | opcode) -> gsu_jit_fam, from fx_apfOpcodeTable')
for i in range(0, 1024, 32): E('\t.byte\t' + ', '.join(map(str, opmap[i:i + 32])))
# frogcore_stats()'s words live in this unit's unused part, so that they move no other data
E('\t.globl\tgsu_jit_msg', '\t.globl\tgsu_jit_fmt', '\t.globl\tgsu_jit_off', 'gsu_jit_msg:', '# self-test results, 12 bytes each (frogos_gsujit.c, ST_*)')
for m in ('not-run', 'ok', 'FAILED', 'no-memory', 'no-flush', 'bad-tables'): E(f'\t.ascii\t"{m}"', f'\t.space\t{12 - len(m)}')
E('gsu_jit_fmt:', '\t.asciz\t"gsujit active=%u selftest=%s blocks=%u builds=%u rebuilds=%u aborted=%u flushes=%u flush_us=%u/%u flush_frame=%u flush_failed=%u '
  'fallbacks=%u drops=%u sessions=%u interpreted=%u cover=%u/256 map_mod8k=%u build_words_max=%u romwrite_clears=%u checks=%u refused=%u looks=%u hot=%u"')
E('gsu_jit_off:', '\t.asciz\t"gsujit off: self-test %s"')
E('\t.space\t8192 - (. - gsu_jit_holes)', '#endif /* GSU_JIT */')

h = ['/* Generated by gen_gsu.py --jit (gen_jit.py) -- do not edit.  Block translator tables. */', '#ifndef GSU_JIT_GEN_H', '#define GSU_JIT_GEN_H']
h.append('enum { ' + ', '.join('JK_' + k for k in KINDS) + ' };')
h.append('enum { ' + ', '.join(f'JT_{nm}' for nm, _ in T) + ', JT_COUNT, JT_NONE = 255 };')
h.append('enum { ' + ', '.join(f'JH_{c}' if c != '-' else 'JH_0' for c in HOLES) + ' };')
h.append('enum { JF_S = 1, JF_D = 2, JF_NR = 4, JF_NW = 8 };')
h.append(f'#define GSU_JIT_NWORDS {len(holes)}')
h.append(f'#define GSU_JIT_NPROF {1 << JP_BITS}')      # entries of the profile table, as Ljtrain indexes it (gen_gsu.py)
h.append('#endif')
open(os.path.join(args.out, 'gsu_jit_gen.h'), 'w').write('\n'.join(h) + '\n')
print(f'jit: {len(T)} templates, {len(holes)} words, {len(fams) - 1} families; not translated: '
      + ' '.join(sorted({famof(f)[0] for f in TABLE} - set(famt))), file=sys.stderr)
