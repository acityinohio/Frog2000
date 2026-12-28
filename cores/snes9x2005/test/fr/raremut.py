#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""raremut.py SOURCE_DIR NAME: puts one fault of patch 0035 into a copy of the sources; --list: their names."""
import sys
R, D, E = 'fr_rare.c', 'fr_draw.h', 'fr_engine.c'
M = {
    # mosaic
    'mos-line': (R, 'VOffset + y - y % m;', 'VOffset + y;'),
    'mos-scroll': (R, 'if (fr_r.key [n][0] == (H | 0x80000000u) && fr_r.key [n][1] == vy)', 'if (fr_r.key [n][0] && fr_r.key [n][1] == vy)'),
    'mos-key': (R, 'if (fr_r.key [n][0] == (H | 0x80000000u) && fr_r.key [n][1] == vy)', 'if (fr_r.key [n][0] == (H | 0x80000000u))'),
    'mos-row': (R, '(vy >> 3) << 16 | 0x80000000u;', '(vy >> 4) << 16 | 0x80000000u;'),
    'mos-stale': (R, 'fr_r.key [n][0] = fr_r.c.a.sl [n].key = 0;', 'fr_r.key [n][0] = 0;'),
    'mos-stale2': (R, 'fr_r.key [n][0] = fr_r.c.a.sl [n].key = 0;', 'fr_r.c.a.sl [n].key = 0;'),
    'mos-t16': (R, 'fr_bg [n].t16 ? 0x3ff : 0x1ff', '0x1ff'),
    'mos-vflip': (R, '(cls & 2) ? -(int32_t) r : (int32_t) r', '(int32_t) r'),
    'mos-hflip': (R, '(cls & 1) ? fr_rev(b) : a', 'a'),
    'mos-span': (R, 'e = m - x % m;', 'e = m;'),
    'mos-clip': (R, 'if (e > r)\n            e = r;', ''),
    'mos-two': (R, 'q [i] = v | v << 8;', 'q [i] = v;'),
    'mos-pair': (R, 'const uint32_t v = ((const uint32_t*) T) [i] & 0x00ff00ffu;', 'const uint32_t v = ((const uint32_t*) T) [i] >> 8 & 0x00ff00ffu;'),
    'mos-one-window': (R, 'fr_r.two |= 1u << n;', ';'),
    'mos-sub-window': (R, 'fr_r.mk [n][0] = (mainl & (1u << n)) ? mkm [n] : mks [n];', 'fr_r.mk [n][0] = mkm [n];'),
    'mos-swap': (R, 'if (rare & fr_r.two & (1u << n))', 'if (0)'),
    'mos-pri': (R, 'for (c = (p << 2) + 1; c < 9; c++)', 'for (c = 1; c < 9; c++)'),
    'mos-pri2': (R, 'e->cls = (uint8_t) (p << 2);', 'e->cls = 0;'),
    'mos-prib2': (R, 'o->s.pri |= (uint16_t) ((j != j0) << p);', 'o->s.pri |= (uint16_t) (j != j0);'),
    'mos-mask': (R, 'mkm [n] = mks [n] = NULL;', ''),
    'mos-half': (E, 'return FR_MOSAIC;', ';'),
    'mos-overlap': (E, '(PPU.BGMode == 2 || (PPU.BGMosaic [n] && PPU.Mosaic > 1))', '(PPU.BGMode == 2)'),
    # OBJ windows
    'objw-main': (R, '*o &= *(const uint32_t*) (mm - FR_PAD + j);', ''),
    'objw-save': (R, '*o = (mm ? *s : *o) &', '*o = *o &'),
    'objw-sub': (R, '(ms ? *(const uint32_t*) (ms - FR_PAD + j) : 0xffffffffu)', '0xffffffffu'),
    'objw-pad': (R, '(ms - FR_PAD + j)', '(ms + j)'),
    'objw-same': (D, 'mkm [4] != mks [4]))', '0))'),
    'objw-built': (D, '      mko = NULL;\n', ''),
    'objw-objonly': (D, '''               if (FR_RARE(rare))
                  fr_rare_sub(''', '''               if (0)
                  fr_rare_sub('''),
    'objw-general': (D, '''         if (FR_RARE(rare))
            fr_rare_sub(''', '''         if (0)
            fr_rare_sub('''),
    # mode 2 spans
    'optw-room': (R, 'room = 8 - (x & 7);', 'room = 8;'),
    'optw-room2': (R, 'if (c != e && c->left == x && room == 8)', 'if (c != e && c->left == x)'),
    'optw-room3': (R, '         room = 8;\n', ''),
    'optw-right': (R, 'fr_paint_ocol(L, ML, c, c->left, (int32_t) r, mf);', 'fr_paint_ocol(L, ML, c, c->left, 264, mf);'),
    'optw-right1': (R, '(int32_t) (end < r ? end : r)', '(int32_t) end'),
    'optw-left': (R, 'if (l > x)\n         v &= 0xffffffffu << ((l - x) << 3);', ''),
    'optw-flip': (R, 'if (c->cls & 1)', 'if (0)'),
    'optw-pri': (R, 'if (!((t.cls ^ want) & 0xfc))', 'if (t.cls != 0xff)'),
    'optw-math': (E, 'fr_paint_optw(L, ML, oc [n], p [i].pri, (bgmath >> n) & 1 ? 0xffffffffu : 0, mk [n])', 'fr_paint_optw(L, ML, oc [n], p [i].pri, 0, mk [n])'),
    'optw-overlap': (E, '(PPU.BGMode == 2 || (PPU.BGMosaic [n] && PPU.Mosaic > 1))', '(PPU.BGMode != 2 && PPU.BGMosaic [n] && PPU.Mosaic > 1)'),
    # the blend of a pixel with itself
    'half-empty': (E, 'if (ops == FR_OP_ADD1_2 && sw == fw && !z)', 'if (ops == FR_OP_ADD1_2 && sw == fw)'),
    'half-op': (E, 'if (ops == FR_OP_ADD1_2 && sw == fw && !z)', 'if ((ops == FR_OP_ADD1_2 || ops == FR_OP_ADD) && sw == fw && !z)'),
    'half-any': (E, 'if (ops == FR_OP_ADD1_2 && sw == fw && !z)', 'if (ops == FR_OP_ADD1_2 && !((sw ^ fw) & 0xffffffu) && !z)'),
}
if __name__ == '__main__':
    if sys.argv[1] == '--list': print(' '.join(M)); sys.exit()
    f, a, b = M[sys.argv[2]]; p = sys.argv[1] + '/' + f; s = open(p).read()
    if s.count(a) != 1: print(sys.argv[2], 'fits', s.count(a), 'times'); sys.exit(1)
    open(p, 'w').write(s.replace(a, b))
