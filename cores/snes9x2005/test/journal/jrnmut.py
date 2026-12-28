# SPDX-License-Identifier: MIT
"""jrnmut.py SOURCE_DIR NAME|--list : applies one mutant of the register journal (0034) to a copy of the sources.
Every rule of fr_journal.c has one; the programs of journal.py (or the digest of an FR_DIFF build) must catch each.
Not in the list, because nothing can tell them: $2118/$2119 in S9xFlushDMA (S9xDoDMA flushes for them itself), "Mosaic > 1" of
$2106 (its readers test it too), ColorsChanged when only the blank bit of $2100 changes (the table does not depend on it),
DirectColourMapsNeedRebuild when the brightness changes (this emulator's direct colours do not depend on it), "e->line != PreviousLine" of the replay (saves a call that draws no line),
S9xFixedFrom = 0 after a replay (it is not above PreviousLine then, so no line still to draw is below it; a new frame clears it).
COVERED (can be applied, not in --list): rules for lines that nobody has drawn when a picture ends.  Since retro_run draws them (0036) nothing
tells these five any more: 40 seeds, plain and --full, with and without --over, and the digest on three.  With that call taken out of both
builds the first --over programs tell all five.  The rules stay: they cost nothing and hold without the call."""
import sys
J, G, P, D, H = 'fr_journal.c', 'gfx.c', 'ppu.c', 'dma.c', 'ppu.h'
M = {
 'undo-order': (J, 'for (e = end; e-- != S9xJrn; )\n      sf_jrn_swap(e);', 'for (e = S9xJrn; e != end; e++)\n      sf_jrn_swap(e);'),
 'merge-line': (J, 'e [-1].reg == reg && e [-1].line == line', 'e [-1].reg == reg'),
 'merge-reg': (J, 'e [-1].reg == reg && e [-1].line == line', 'e [-1].line == line'),
 'defer-line': (J, '      S9xFlushDefer = IPPU.CurrentLine; /* no range', '      ; /* no range'),
 'push-line': (J, '   S9xFlushDefer = line;\n', ''),
 'fixed-line': (J, '   else\n      S9xFlushDefer = IPPU.CurrentLine;\n   raw', '   raw'),
 'onefixed-split': (J, 'sf_jrn_push(FR_JRN_FIXED | FR_JRN_SPLIT, 0);', 'S9xFlushDefer = IPPU.CurrentLine;'),
 'height': (J, 'IPPU.DoubleWidthPixels ||\n            (uint32_t) IPPU.CurrentLine > PPU.ScreenHeight)', 'IPPU.DoubleWidthPixels)'),
 'mode5-now': (J, 'return !(PPU.BGMode == 5 || PPU.BGMode == 6 || IPPU.Interlace ||\n            IPPU.DoubleHeightPixels || IPPU.DoubleWidthPixels ||', 'return !('),
 'mode5-next': (J, '(r == 5 && ((v & 7) == 5 || (v & 7) == 6)) ||', ''),
 'reset-blank': (J, '          (r == 0 && PPU.ForcedBlanking != (bool) (old >> 7)))', '          0)'),
 'reset-window': (J, 'old = (&PPU.Window1Left) [r - 0x26];', ''),
 'win-sub': (J, '(f [0x2c] & f [0x2e]) | (f [0x2d] & f [0x2f])', '(f [0x2c] & f [0x2e])'),
 'win-main': (J, '(f [0x2c] & f [0x2e]) | (f [0x2d] & f [0x2f])', '(f [0x2d] & f [0x2f])'),
 'win-colour': (J, 'return en [5] && ((c ^ (c << 1)) & 0xa0);', 'return false;'),
 'win-colour-sub': (J, '(c << 1)) & 0xa0)', '(c << 1)) & 0x80)'),
 'win-which': (J, 'r < 0x28 ? PPU.ClipWindow1Enable : PPU.ClipWindow2Enable', 'PPU.ClipWindow1Enable'),
 'blank-2100': (J, 'if (!PPU.ForcedBlanking || reg == 0 || late)', 'if (!PPU.ForcedBlanking || late)'),
 'log-hidden': (J, 'if ((reg & FR_JRN_SPLIT) || S9xFlushSegs)', 'if (reg & FR_JRN_SPLIT)'),
 'late': (J, 'if (late && sf_late(reg, vis))', 'if (0)'),
 'late-frame': (J, '(finishedFrame || !IPPU.RenderThisFrame || IPPU.PreviousLine > IPPU.CurrentLine)', '(!IPPU.RenderThisFrame || IPPU.PreviousLine > IPPU.CurrentLine)'),
 'late-undrawn': (J, '(finishedFrame || !IPPU.RenderThisFrame || IPPU.PreviousLine > IPPU.CurrentLine)', '(finishedFrame || IPPU.PreviousLine > IPPU.CurrentLine)'),
 'late-again': (J, '(finishedFrame || !IPPU.RenderThisFrame || IPPU.PreviousLine > IPPU.CurrentLine)', '(finishedFrame || !IPPU.RenderThisFrame)'),
 'late-32': (J, '(vis && k >= 32)', '0'),
 'late-32-lines': (J, '&& S9xJrn [i].line != line)', ')'),
 'late-fixed': (J, '|| (SF_LATE && (SF_ONE_FIXED(f) || IPPU.OBJChanged))', ''),
 'late-dma': (J, '(b & 0xfe) == 0x18)) || SF_LATE)', '(b & 0xfe) == 0x18)))'),
 'onefixed-layers': (J, '((((f) [0x31] & 0x1f) && PPU.BGMode > 1) || ((f) [0x33] & 8))', '((f) [0x33] & 8)'),
 'onefixed-hires': (J, '((((f) [0x31] & 0x1f) && PPU.BGMode > 1) || ((f) [0x33] & 8))', '(((f) [0x31] & 0x1f) && PPU.BGMode > 1)'),
 'band-colour': (J, 'if (a < from && SF_ONE_FIXED(Memory.FillRAM + 0x2100))', 'if (0)'),
 'band-from': (J, 'if (a < from && SF_ONE_FIXED(', 'if (SF_ONE_FIXED('),
 'fixed-from': (J, 'for (y = S9xFixedFrom ? S9xFixedFrom : IPPU.PreviousLine;', 'for (y = IPPU.PreviousLine;'),
 'dma-oam': (J, '(b == 0x04 || (b & 0xfe) == 0x18)', '((b & 0xfe) == 0x18)'),
 'read-2138': (J, 'if (address == 0x2138 || SF_LATE)', 'if (SF_LATE)'),
 'late-read': (J, 'if (address == 0x2138 || SF_LATE)', 'if (address == 0x2138)'),
 'late-caught-up': (J, 'else if (S9xFlushSegs && r - 0x26 < 4)', 'else if (0)'),
 'late-caught-defer': (J, '         S9xFlushDefer = d;', '         ;'),
 'late-blank': (J, 'reg == 0 || late)', 'reg == 0)'),
 'write-oam': (P, '(Address == 0x2102 || Address == 0x2103 ||\n       Address == 0x2104 || ', '('),
 'write-oamaddr': (P, '(Address == 0x2102 || Address == 0x2103 ||', '('),
 'write-vram': (P, 'Address == 0x2118 || Address == 0x2119 ||', ''),
 'write-2133': (P, '(Address >= 0x2133 && Address <= 0x213f)', 'Address == 0x213f'),
 'full': (J, '      S9xFlushDefer = 0;\n      S9xUpdateScreen();\n      return;\n   }\n   if (n &&', '      return;\n   }\n   if (n &&'),
 'swap-memo': (J, '      sf_col_written(i);\n', ''),
 'swap-colour': (J, '      PPU.CGDATA [i] = (uint16_t) v; /*', '      /*'),
 'swap-reg': (J, '      S9xRegSet(r, v);\n      if (r == 0 && fr_csync)', '      Memory.FillRAM [0x2100 + r] = v;\n      if (r == 0 && fr_csync)'),
 'colour-now': (H, 'S9xJrnColour(); } while (0)', '; } while (0)'),
 'colour-first': (J, 'FR_JRN_COL | PPU.CGADD, PPU.CGDATA [PPU.CGADD], true', 'FR_JRN_COL | PPU.CGADD, PPU.CGDATA [PPU.CGADD], PPU.CGADD != 0'),
 'set-recompute': (J, 'if (r >= 0x23 && r != 0x31)', 'if (r >= 0x23 && r < 0x2c)'),
 'set-recompute-win': (J, 'if (r >= 0x23 && r != 0x31)', 'if (r >= 0x2a && r != 0x31)'),
 'set-bright': (J, '         IPPU.ColorsChanged = true;\n         IPPU.DirectColour', '         IPPU.DirectColour'),
 'set-m7': (J, '      if (PPU.Mode7Repeat == 1)\n         PPU.Mode7Repeat = 0;\n', ''),
 'set-bg3': (J, '(v & 0x0f) == 0x09', '(v & 0x08) != 0'),
 'last-band': (J, '   if (IPPU.PreviousLine != cur)\n      sf_jrn_band();', '   IPPU.PreviousLine = cur;'),
 'flush-213e': (P, '         FLUSH_REDRAW();\n         byte = (PPU.OpenBus1', '         byte = (PPU.OpenBus1'),
}
COVERED = ('late-frame', 'late-32-lines', 'late-dma', 'late-caught-up', 'late-caught-defer')
if sys.argv[1] == '--list':
    print('\n'.join(m for m in M if m not in COVERED))
else:
    f, a, b = M[sys.argv[2]]
    s = open(sys.argv[1] + '/' + f).read()
    assert s.count(a) == 1, (sys.argv[2], s.count(a))
    open(sys.argv[1] + '/' + f, 'w').write(s.replace(a, b))
