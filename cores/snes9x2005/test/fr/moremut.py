#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""moremut.py SOURCE_DIR NAME: puts one fault of patch 0036 into a copy of the sources.  --list: the names of those that an
FR_DIFF build with FR_EVFUZZ shows (mutants.sh); --walk: those in code that only other builds have (../journal/journal.sh mut)."""
import sys
J, D, E = 'fr_journal.c', 'fr_draw.h', 'fr_engine.c'
M = {
    # fr_more: the entries
    'more-regs': (J, 'regs |= ~e->reg & FR_JRN_COL;', ';'),
    'more-same': (J, 'while (e != end && (!(e->reg & FR_JRN_SPLIT) || e->line == y));', 'while (e != end && e->line == y);'),
    'more-one': (J, 'while (e != end && (!(e->reg & FR_JRN_SPLIT) || e->line == y));', 'while (0);'),
    'more-last': (J, 'to = e == end ? fr_g.s.ev_to : e->line;', 'to = e == end ? PPU.ScreenHeight : e->line;'),
    'more-height': (J, 'last = (to > PPU.ScreenHeight ? PPU.ScreenHeight : to) - 1;', 'last = to - 1;'),
    'more-line': (J, '   IPPU.CurrentLine = to;\n   fr_g', '   IPPU.CurrentLine = last;\n   fr_g'),
    # ... what sf_update_screen and S9xUpdateScreenRange do for a new range
    'more-31': (J, 'if (regs || PPU.ForcedBlanking)\n   {\n      GFX.r2131 = f [0x31];', 'if (regs || PPU.ForcedBlanking)\n   {'),
    'more-2c': (J, '      GFX.r212c = f [0x2c];\n      GFX.r212d = f [0x2d];\n      GFX.r2130 = f [0x30];\n      S9X', '      GFX.r212d = f [0x2d];\n      GFX.r2130 = f [0x30];\n      S9X'),
    'more-2d': (J, '      GFX.r212d = f [0x2d];\n      GFX.r2130 = f [0x30];\n      S9X', '      GFX.r2130 = f [0x30];\n      S9X'),
    'more-30': (J, '      GFX.r2130 = f [0x30];\n      S9X', '      S9X'),
    'more-bright': (J, '      GFX.r2130 = f [0x30];\n      S9X_COLS_CHECK();', '      GFX.r2130 = f [0x30];'),
    'more-clip': (J, '      S9X_COLS_CHECK();\n      if (PPU.RecomputeClipWindows)', '      S9X_COLS_CHECK();\n      if (0)'),
    'more-mode': (J, 'if (m2 != (PPU.BGMode == 7 ? 2u : PPU.BGMode == 2 ? 1u : PPU.BGMode < 2 ? 0u : 3u) ||', 'if ('),
    'more-fixed': (J, '(y < S9xFixedFrom && SF_ONE_FIXED(f)) ||\n#ifndef', '0 ||\n#ifndef'),
    'more-reason': (J, 'fr_reason(y, last) != FR_OK)', '0)'),
    'more-rto': (J, '   PPU.RangeTimeOver |= GFX.OBJLines [last].RTOFlags;\n   IPPU.CurrentLine = to;', '   IPPU.CurrentLine = to;'),
    'more-blank': (J, 'if (regs || PPU.ForcedBlanking)', 'if (regs && !PPU.ForcedBlanking)'),
    # the colours, one by one
    'col-none': (J, '         fr_col_patch(i); /* 0036 */', '         ;'),
    'col-bright': (J, '         fr_csync = 1; /* 0036', '         ; /* 0036'),
    'col-cols': (E, '   fr_g.s.t2cols [i] = c;\n   if (i == 0)', '   if (i == 0)'),
    'col-back': (E, '      fr_g.s.t2op = 0; /* the backdrop', '      ; /* the backdrop'),
    'col-tf': (E, 'fr_g.s.tf [i] = fr_op((key >> 16) - 1, c, (uint16_t) key);', ';'),
    'col-tfop': (E, 'fr_g.s.tf [i] = fr_op((key >> 16) - 1, c, (uint16_t) key);', 'fr_g.s.tf [i] = fr_op((key >> 16), c, (uint16_t) key);'),
    'col-ti': (E, 'fr_op(((key >> 16) & 15) - 1, c, (uint16_t) key) : c;', 'c : c;'),
    'col-ti-obj': (E, 'i >= 0xc0 ? 1u << 21 : 0)) ? fr_op', '1u << 21)) ? fr_op'),
    'col-ti-bg': (E, '(key & (i < 0x80 ? 1u << 20 : i', '(key & (i < 0x80 ? 1u << 21 : i'),
    'col-t2': (E, 'fr_t2 [i] = op == 0 && back == 0 ? c : fr_op(op, back, c);', ';'),
    'col-t2back': (E, 'fr_t2 [i] = op == 0 && back == 0 ? c : fr_op(op, back, c);', 'fr_t2 [i] = fr_op(op, back, c);'),
    'col-kback': (E, '   k->back = k->cols [0];\n   k->bdnone = k->c0', '   k->bdnone = k->c0'),
    'col-kbdnone': (E, '   k->bdnone = k->c0 && k->bdmath && k->bdop == 0 && k->back == 0;\n   if (k->bds)', '   if (k->bds)'),
    'col-kt2': (E, '   if (k->bds)\n   {\n      fr_cols_check(k->cols);\n      fr_t2_band(k);', '   if (0)\n   {\n      fr_cols_check(k->cols);\n      fr_t2_band(k);'),
    'col-replay-end': (J, '      sf_jrn_band();\n   fr_csync = 0;', '      sf_jrn_band();'),
    # the set-up made again
    'again-lines': (D, '         starty = y;\n         pre = 0;', '         pre = 0;'),
    'again-math': (D, '         if (math)\n            fr_recolour(&k);', ''),
    'again-regs': (D, 'if (n >> 16 == 1)', 'if (n)'),
    # the walk (production build only)
    'walk-fixed': (J, 'if (e->line > IPPU.PreviousLine && !((uint32_t) IPPU.PreviousLine < S9xFixedFrom && SF_ONE_FIXED(Memory.FillRAM + 0x2100)))\n            fr_g', 'if (e->line > IPPU.PreviousLine)\n            fr_g'),
    'walk-skip': (J, '            e = fr_g.s.ev;\n            fr_g.s.ev = NULL;\n            continue;', '            e = fr_g.s.ev + 1;\n            fr_g.s.ev = NULL;\n            continue;'),
    'walk-to': (J, '         fr_g.s.ev_to = cur;\n         sf_jrn_band();', '         fr_g.s.ev_to = PPU.ScreenHeight;\n         sf_jrn_band();'),
    'walk-decline': ('gfx.c', '      fr_g.s.ev = NULL; /* 0036', '      ; /* 0036'),
}
# set once before the label `again`, not again after it
for n, x in (('again-mask', '   for (n = 0; n < 5; n++)\n      mkm [n] = mks [n] = NULL;\n'), ('again-wm', '   wm = ws = rare = 0;\n'),
             ('again-math0', '   bgmath = objmath = bdmath = mixed = gen = plainw = 0;\n'),
             ('again-objonly', '   objonly = m7f = 0;\n')):
    M[n] = (D, 'again: /* 0036', x)
if __name__ == '__main__':
    if sys.argv[1] in ('--list', '--walk'): print(' '.join(m for m in M if m.startswith('walk-') == (sys.argv[1] == '--walk'))); sys.exit()
    f, a, b = M[sys.argv[2]]; p = sys.argv[1] + '/' + f; s = open(p).read()
    if s.count(a) != 1: print(sys.argv[2], 'fits', s.count(a), 'times'); sys.exit(1)
    if a.startswith('again:'):
        i = s.index(a)
        if s[i:].count(b) != 1: print(sys.argv[2], 'fits', s[i:].count(b), 'times'); sys.exit(1)
        s = s[:i] + s[i:].replace(b, ''); b += a
    open(p, 'w').write(s.replace(a, b))
