#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# gbatext.py GLYPHS_ASM PPM...
#   Reads the result line of a jsmolka gba-tests screen ("All tests passed",
#   "Failed test NNN", "Hello world!") from a 240x160 frame dumped by gbadrv.
#   The tests print 8x8 tonclib glyphs (gba-tests/lib/glyphs.asm) at y=76 in
#   background mode 4; this matches 8x8 cells against those glyphs, so no
#   font is vendored here.  Prints "PPM<TAB>text" ("-" when no text matches,
#   e.g. the graphical ppu tests).
import re
import sys


def load_glyphs(path):
    words = []
    for line in open(path):
        m = re.match(r'\s*dw\s+(.*)', line)
        if m:
            words += [int(w, 16) for w in m.group(1).split(',')]
    glyphs = {}
    for c in range(32, 32 + len(words) // 2):
        lo, hi = words[2 * (c - 32)], words[2 * (c - 32) + 1]
        rows = [(lo >> (8 * r)) & 0xff for r in range(4)] + [(hi >> (8 * r)) & 0xff for r in range(4)]
        # bit x of a row is pixel x (text_glyph_data shifts from the LSB)
        glyphs.setdefault(tuple(rows), chr(c))  # blank = ' ', not DEL
    return glyphs


def read_ppm(path):
    data = open(path, 'rb').read()
    m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+(\d+)\s', data)
    w, h = int(m.group(1)), int(m.group(2))
    px = data[m.end():]
    return w, h, px


def cell(w, px, x0, y0, ink):
    rows = []
    for y in range(8):
        bits = 0
        for x in range(8):
            o = 3 * ((y0 + y) * w + x0 + x)
            if (px[o], px[o + 1], px[o + 2]) == ink:
                bits |= 1 << x
        rows.append(bits)
    return tuple(rows)


def read_line(glyphs, w, h, px, y0=76):
    best = ''
    # Ink = the colour of the first non-background pixel on the text row.
    colours = {}
    for y in range(y0, y0 + 8):
        for x in range(w):
            o = 3 * (y * w + x)
            c = (px[o], px[o + 1], px[o + 2])
            colours[c] = colours.get(c, 0) + 1
    if len(colours) < 2:
        return '-'
    bg = max(colours, key=colours.get)
    for ink in colours:
        if ink == bg:
            continue
        for x0 in range(0, 8):
            s = ''
            ok = 0
            for x in range(x0, w - 7, 8):
                g = glyphs.get(cell(w, px, x, y0, ink))
                if g is None:
                    s = None
                    break
                s += g
                ok += g != ' '
            if s is not None and ok > len(best.strip()):
                best = s
    return best.strip() or '-'


def main():
    glyphs = load_glyphs(sys.argv[1])
    for p in sys.argv[2:]:
        w, h, px = read_ppm(p)
        print('%s\t%s' % (p, read_line(glyphs, w, h, px)))


if __name__ == '__main__':
    main()
