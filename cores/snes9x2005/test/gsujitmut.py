#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gsujitmut.py PATCH0026 SOURCE OUTDIR [NAME...]: mutants of the Super FX block
translator (SOURCE = source/frogos_gsujit.c with the whole patch series), one extra patch gsujit-<NAME>.patch each (build.sh EXTRA_PATCHES).
Without NAME: all.  Prints the names.  test/gsujit.sh mut builds and runs them.
span_* and fill_*: mutants of the loop helpers in gsu_core.S, made by
cores/snes9x2005/gen/gsu/gen_gsu.py --mut ($GSUDIR, and the pinned fxinst.c in $DEPS).
memo_*: mutants of patch 0028 (PATCHES/0028-*.patch beside PATCH0026)."""
import difflib
import glob
import os
import re
import subprocess
import sys

M = {
    'budget': ('entry budget test off by one', [('jm->b[2] |= n;', 'jm->b[2] |= n - 1;')]),
    'refund': ('side exit gives back one instruction too many',
               [('(int32_t) (n - x->n);', '(int32_t) (n - x->n) + (x->at != 0xffff);')]),
    'pipe': ('pipe byte not written on a side exit', [('emit(ADDIU(S2, r0, x->op));', 'emit(x->at != 0xffff && x->n ? 0 : ADDIU(S2, r0, x->op));')]),
    'prefix': ('prefix state dropped at a prefixed exit', [('      if (x->k)\n', '      if (x->k == 255)\n')]),
    'ramcode': ('code in GSU RAM is translated', [
        ('#define JNONE ', '#define INRAM(h) ((h) >= GSU.pvRam && (h) < GSU.pvRam + 0x20000)\n#define JNONE '),
        ('(uint32_t) (host - GSU.pvRom) & 0xffff', '(uint32_t) (host - (INRAM(host) ? GSU.pvRam : GSU.pvRom)) & 0xffff'),
        ('((uint32_t) ((h) - GSU.pvRom) ^ (pipe))', '((uint32_t) ((h) - (INRAM(h) ? GSU.pvRam : GSU.pvRom)) ^ (pipe))'),
        ('   return h >= GSU.pvRom && h <', '   if (INRAM(h))\n      return ((uint32_t) (h - GSU.pvRam) & 0xffff) < 0xfff0;\n   return h >= GSU.pvRom && h <')]),
    'key': ('blocks looked up without the pipe byte', [('jm->blk[i - 1].host == host && jm->blk[i - 1].pipe == pipe', 'jm->blk[i - 1].host == host'), ('(uint32_t) (uintptr_t) (h) ^ (pipe) << 3)', '(uint32_t) (uintptr_t) (h) ^ (pipe) * 0)')]),
    'odd': ('bail for odd addresses dropped', [('            bail = tpl(t, nn, &st, 0);\n', '            bail = tpl(t, nn, &st, 0);\n         if (bail >= 0 && t >= JT_STW && t <= JT_LDB)\n         {\n            jm->b[bail] = 0;\n            bail = -1;\n         }\n')]),
    'incflag': ('INC does not set the zero flag word',
                [('            bail = tpl(t, nn, &st, 0);\n', '            bail = tpl(t, nn, &st, 0);\n         if (t == JT_INC)\n            for (i = 5; i < jm->n; i++)\n               if ((jm->b[i] & ~4u) == MOVE(S7, S6))\n                  jm->b[i] = 0;\n')]),
    'wrap': ('blocks run on over R15 = $FFFF', [('if (pc >= 0xfff0) ', 'if (pc >= 0x1ffff) ')]),
    'load': ('nothing dropped on a load or reset', [('      jclear();\n      jm->sess', '      jm->sess')]),
    'cheat': ('ROM write hook does nothing', [('&& *p != byte)', '&& *p != byte && !byte && byte)')]),
    'cheatoff': ('S9xGsuJitRomWrite() is not called', [('   if (jm && GSU.pvRom && p >=', '   if (0 && jm && GSU.pvRom && p >=')]),
    'romhook': ('a ROM write starts a new profile but keeps the blocks', [('gsu_jit_stat.romclears++;\n      jclear();\n', 'gsu_jit_stat.romclears++;\n')]),
    'bramax': ('a taken branch may leave the 16-bit range of R15', [('if (tgt >= 0xfff0) ', 'if (tgt >= 0x1fff0) ')]),
    'link': ('link lands one instruction late', [('((l - (org + jm->n + 1)) & 0xffff)', '((l + 1 - (org + jm->n + 1)) & 0xffff)')]),
    'high': ('block entered with R15 above 16 bits', [('emit(BNE(T9, r0));                    /* -> word 0', 'emit(BNE(r0, r0));                    /* -> word 0')]),
    'loop32': ('LOOP inside a block compares 16 bits of R13', [('emit(XORI(T9, T4, pc0));', 'emit(ANDI(T9, T4, 0xffff));\n            emit(XORI(T9, T9, pc0));')]),
    'cachebase': ('CACHE takes the base from R15 - 1', [('tpl(JT_CACHE, 0, &st, pc & 0xfff0);', 'tpl(JT_CACHE, 0, &st, (pc - 1) & 0xfff0);')]),
    'noflush': ('no cacheflush after a build (strict icoh)', [('      if (!jflushed(at, jm->used))', '      if (0)')]),
    'nopatchflush': ('no cacheflush of an exit that became a link (strict icoh)', [('if (jm->pat[i] < at && !jflushed(jm->pat[i], jm->pat[i] + 1))', 'if (0)')]),
    'flushshort': ('jflush() covers the first 16 bytes only (strict icoh)', [('return cacheflush(p, (int) (words * 4), BCACHE) == 0;', 'return cacheflush(p, words ? 16 : 0, BCACHE) == 0;')]),
    'flushdcache': ('jflush() writes the D-cache back and leaves the I-cache (strict icoh)', [('return cacheflush(p, (int) (words * 4), BCACHE) == 0;', 'return cacheflush(p, (int) (words * 4), DCACHE) == 0;')]),
    'bound': ('a full code area may start anew at once (the bound row)', [('jm->wait = GSU_JIT_GAP;', 'jm->wait = 0;')]),
    'boundstuck': ('the bound is never released (the bound row)', [('jm->wait -= jm->wait < (uint32_t) d ? jm->wait : (uint32_t) d;', '')]),
    'boundreset': ('a reset or load does not release the bound (the reset part of the bound row)', [('jm->sess = jm->wait = jm->bk = 0;', 'jm->sess = jm->bk = 0;')]),
    'stats': ('frogcore_stats() reports a failed self-test as an active translator (the row check of core_stats)',
              [('ADDIU(rV0, r0, i);', 'ADDIU(rV0, r0, 1);'), ('(unsigned) (on && jm->live),', '1u,')]),
    'resume': ('a session that was cut reads the ROM buffer again when it goes on', [('jm->cont = 0x80000000u;', 'jm->cont = 0;')]),
    'fallprefix': ('a block may end by its length inside a prefix sequence, whose state is lost at that exit', [('n >= GSU_JIT_MAXI) && !k)', 'n >= GSU_JIT_MAXI))')]),
    'chainbudget': ('a link enters the next block behind its budget check', [('b->chain = at + 2;', 'b->chain = at + 4;'), ('jm->code + jm->blk[k].chain - 2;', 'jm->code + jm->blk[k].chain - 4;')]),
    'patchlate': ('an exit turned into a link lands one instruction late', [('((b->chain - (p->at + 1)) & 0xffff)', '((b->chain + 1 - (p->at + 1)) & 0xffff)')]),
    'patchpipe': ('an exit is linked to a block of the same address with another pipe byte', [('p->host == b->host && p->pipe == b->pipe', 'p->host == b->host')]),
    'dense': ('the clean-up pass thinks that a side exit reads no register', [('         live |= ~D_TEMP;\n', '')]),
    'selftest': ('the self-test sees stale code: the translator must stay off (no failure expected)', [('ADDIU(rV0, r0, i);', 'ADDIU(rV0, r0, 1);')]),
}

M['fillbytes'] = ('the translator takes any loop of four with INC R1 in the delay slot for a memory clear',
                  [('n == 4 && pipe == 0xd1 && h[0] == 0x31 && h[1] == 0xd1 && h[2] == 0x3c && h[3] == 0xd1', 'n == 4 && pipe == 0xd1')])

GEN = {
    'span_dith': 'dither parity ignored', 'span_trans': 'transparency test dropped', 'span_r1': 'R1 one short at the end',
    'span_r12': 'R12 not written', 'span_flags': 'Z not written', 'span_budget': 'the budget may end inside a span',
    'span_xwrap': 'X past 255 not refused', 'span_row': 'a row off the screen not refused (survives: PLOT draws such a row, too, at the same place)', 'span_mode': 'other colour modes not refused',
    'span_r13': 'R13 not compared with the loop (bit 16)', 'span_last': 'the last cell is written whole',
    'span_ram': 'code in GSU RAM not refused', 'span_shape': 'the code bytes behind the first not compared',
    'fill_wrap': 'no 64 KiB wrap', 'fill_last': 'last-address register not written', 'fill_odd': 'odd addresses not refused',
    'fill_partial': 'the budget may end inside a fill', 'fill_k': 'one word too many', 'fill_ram': 'code in GSU RAM not refused',
    'fill_shape': 'the code bytes behind the first not compared', 'fill_r13': 'R13 not compared with the loop (bit 16)',
}
MEMO = {                                    # what the skip of fx_computeScreenPointers() must look at
    'memo_mode': ('the mode is not compared', ' && GSU.vMode == GSU.vPrevMode', ''),
    'memo_height': ('the height is not compared', ' && GSU.vScreenHeight == GSU.vPrevScreenHeight', ''),
    'memo_base': ('the screen base is not compared', ' && GSU.apvScreen[0] == GSU.pvScreenBase', ''),
    'memo_load': ('the memo survives a state load', '   GSU.bCacheActive_ScreenValid = (uint8_t) s.bCacheActive; ', '   GSU.bCacheActive = (uint8_t) s.bCacheActive; '),
    'memo_dirty': ('vSCBRDirty is left set by the skip', '   GSU.vSCBRDirty = false;\n   if (GSU.bScreenValid', '   if (!GSU.bScreenValid)\n      GSU.vSCBRDirty = false;\n   if (GSU.bScreenValid'),
}


def diff(name, a, b):
    return difflib.unified_diff(a.splitlines(True), b.splitlines(True), 'a/source/' + name, 'b/source/' + name)


def gen_mutant(n, out, cache={}):
    here = os.path.dirname(os.path.abspath(__file__))
    g = os.environ.get('GSUDIR') or os.path.join(here, '../gen/gsu')

    def run(m):
        d = os.path.join(out, 'gen-' + (m or 'base')); os.makedirs(d, exist_ok=True)
        subprocess.run([sys.executable, '-B', g + '/gen_gsu.py', '--src', os.environ['DEPS'] + '/snes9x2005/source/fxinst.c', '--out', d, '--compact', '--jit',
                        *(['--mut', m] if m else []), '--prof', g + '/prof_sfx1.txt', g + '/prof_sfx2.txt'], check=True, stdout=subprocess.DEVNULL)
        return open(d + '/gsu_core.S').read()
    if not cache:
        cache['base'] = run(None)
    t = run(n)
    assert t != cache['base'], n
    return diff('gsu_core.S', cache['base'], t)


def memo_mutant(n, patch):
    """the mutated line in a patch on top of 0028: context from the patch itself"""
    p = open(glob.glob(os.path.join(os.path.dirname(patch), '0028-*.patch'))[0], encoding='latin1').read()
    h = re.search(r'^\+\+\+ b/source/fxemu\.c.*\n((?:[-+ @].*\n)+)', p, re.M).group(1)
    for k in re.split(r'^@@ .*\n', h, flags=re.M)[1:]:
        new = ''.join(x[1:] for x in k.splitlines(True) if x[0] in '+ ')
        at = int(re.findall(r'^@@ -\S+ \+(\d+)', h, re.M)[re.split(r'^@@ .*\n', h, flags=re.M)[1:].index(k)])
        if MEMO[n][1] in new:
            assert new.count(MEMO[n][1]) == 1
            t = new.replace(MEMO[n][1], MEMO[n][2])
            a, b = new.splitlines(True), t.splitlines(True)
            return ['--- a/source/fxemu.c\n', '+++ b/source/fxemu.c\n', '@@ -%d,%d +%d,%d @@\n' % (at, len(a), at, len(b)), *('-' + x for x in a), *('+' + x for x in b)]
    raise AssertionError(n)


def main():
    body = open(sys.argv[2]).read()
    for n in sys.argv[4:] or [*M, *GEN, *MEMO]:
        if n in GEN or n in MEMO:
            d = gen_mutant(n, sys.argv[3]) if n in GEN else memo_mutant(n, sys.argv[1])
            open('%s/gsujit-%s.patch' % (sys.argv[3], n), 'w', encoding='latin1').writelines(d)
            print(n)
            continue
        t = body
        for a, b in M[n][1]:
            assert t.count(a) == 1, (n, a, t.count(a))
            t = t.replace(a, b)
        d = difflib.unified_diff(body.splitlines(True), t.splitlines(True), 'a/source/frogos_gsujit.c', 'b/source/frogos_gsujit.c')
        open('%s/gsujit-%s.patch' % (sys.argv[3], n), 'w').writelines(d)
        print(n)


main()
