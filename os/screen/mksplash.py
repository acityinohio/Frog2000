#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mksplash.py: the Frog2000 boot splash (320x240), original pixel art.

    mksplash.py OUT_HEADER [PREVIEW_PNG]

Composes the splash and writes a C header for the patched sf2000-screen
(os/screen/patches/0001-*) and for the launcher (launcher/frog2000-splash.h):

    static const uint16_t frog2000_splash_pal[FROG2000_SPLASH_NPAL];  RGB565
    static const uint8_t  frog2000_splash_rle[];                      runs

Each run is two bytes, b0 = index << 3 | (len - 1) >> 8, b1 = (len - 1)
& 0xff (index < 32, 1 <= len <= 2048), in raster order over the 76,800
pixels; runs never cross the end of the image.  The optional PNG is the
same picture after the RGB565 round trip, i.e. exactly what the panel gets.

The picture: a friendly nod to the pale start screens of the year 2000,
with nothing taken from one.  A pale page, a soft colour band at the top,
our frog, beside it the plain word "Frog" with a light "2000" (drawn below
from lines and arcs, no font file), and the six systems in a row at the
bottom.  No logos, no trademarks, no foreign artwork.
The output is deterministic (no timestamps), so the header is
reproducible byte for byte.
"""
import math
import sys

W, H = 320, 240

# Palette (RGB888; converted to RGB565 for the header).
PAL = {
    ".": (0xf3, 0xf6, 0xf0),   # the page
    "K": (0x14, 0x14, 0x18),   # icon outline
    "G": (0xc4, 0xc4, 0xbc),   # light grey
    "g": (0x98, 0x98, 0xa0),   # mid grey
    "d": (0x58, 0x58, 0x60),   # dark grey
    "k": (0x2c, 0x2c, 0x32),   # near black
    "S": (0x8c, 0xb0, 0x2c),   # DMG screen
    "C": (0x50, 0xa8, 0xd8),   # colour screen
    "R": (0xd8, 0x30, 0x50),   # red
    "P": (0x8a, 0x4c, 0xc4),   # purple
    "I": (0x50, 0x48, 0xb8),   # indigo
    "N": (0x38, 0xa8, 0x48),   # green
    "B": (0x38, 0x60, 0xd0),   # blue
    "Y": (0xf0, 0xc8, 0x30),   # yellow
    "W": (0xff, 0xff, 0xff),   # white
    "F": (0x7c, 0xd0, 0x6c),   # frog
    "f": (0x3a, 0x7b, 0x4c),   # frog shade
    "L": (0xc8, 0xec, 0xa8),   # frog belly
    "p": (0xf0, 0x88, 0x98),   # cheeks
    "m": (0x1c, 0x3c, 0x24),   # mouth, frog outline, the word
    "h": (0xd8, 0xe4, 0xd4),   # the thin line
    # the band, dark to light, and the steps between word and page
    "0": (0x2c, 0x6c, 0x5c), "1": (0x3c, 0x84, 0x68), "2": (0x54, 0x9c, 0x78),
    "3": (0x74, 0xb4, 0x8c), "4": (0x98, 0xcc, 0xa4), "5": (0xbc, 0xe0, 0xbc),
    "6": (0xd8, 0xec, 0xd4),
    "x": (0x52, 0x6b, 0x57), "y": (0x88, 0x99, 0x8a), "z": (0xbd, 0xc8, 0xbd),
}

# ---- the six systems: launcher/icons.c maps (24x24) ----------------------
ICON_GB = [
    "....KKKKKKKKKKKKKKKK....",
    "....KGGGGGGGGGGGGGGK....",
    "....KGddddddddddddGK....",
    "....KGdSSSSSSSSSSdGK....",
    "....KGdSSSSSSSSSSdGK....",
    "....KGdSSSSSSSSSSdGK....",
    "....KGdSSSSSSSSSSdGK....",
    "....KGdSSSSSSSSSSdGK....",
    "....KGdSSSSSSSSSSdGK....",
    "....KGddddddddddddGK....",
    "....KGGGGGGGGGGGGGGK....",
    "....KGGGGGGGGGGGGGGK....",
    "....KGGKGGGGGGGGGGGK....",
    "....KGKKKGGGGGGGRRGK....",
    "....KGGKGGGGGRRGRRGK....",
    "....KGGGGGGGGRRGGGGK....",
    "....KGGGGGGGGGGGGGGK....",
    "....KGGGGddGddGGGGGK....",
    "....KGGGGGGGGGGGGGGK....",
    "....KGGGGGGGGGGGdGdK....",
    "....KGGGGGGGGGGdGdGK....",
    "....KGGGGGGGGGGGGGGK....",
    "....KGGGGGGGGGGGGGGK....",
    "....KKKKKKKKKKKKKKKK....",
]
ICON_GBA = [
    "...KKKKKKKKKKKKKKKKKK...",
    "..KIIIIIIIIIIIIIIIIIIK..",
    ".KIIIIIKKKKKKKKKKIIIIIK.",
    ".KIIIIIKCCCCCCCCKIIIIIK.",
    ".KIIIIIKCCCCCCCCKIIRRIK.",
    ".KIIKIIKCCCCCCCCKIIRRIK.",
    ".KIKKKIKCCCCCCCCKRRIIIK.",
    ".KIIKIIKCCCCCCCCKRRIIIK.",
    ".KIIIIIKCCCCCCCCKIIIIIK.",
    ".KIIIIIKKKKKKKKKKIIIIIK.",
    "..KIIIIIIIIIIIIIIIIIIK..",
    "...KKKKKKKKKKKKKKKKKK...",
]
ICON_NES = [
    ".KKKKKKKKKKKKKKKKKKKKKK.",
    ".KGGGGGGGGGGGGGGGGGGGGK.",
    ".KGddddddddddddddddddGK.",
    ".KGddddddddddddddddddGK.",
    ".KGdddKddddddddddddddGK.",
    ".KGddKKKddggdggRRdRRdGK.",
    ".KGdddKddddddddRRdRRdGK.",
    ".KGddddddddddddddddddGK.",
    ".KGddddddddddddddddddGK.",
    ".KGGGGGGGGGGGGGGGGGGGGK.",
    ".KKKKKKKKKKKKKKKKKKKKKK.",
]
ICON_SNES = [
    "..KKKKKK........KKKKKK..",
    ".KGGGGGGKKKKKKKKGGGGGGK.",
    "KGGGGGGGGGGGGGGGGGBBGGGK",
    "KGGGGKGGGGGGGGGGGGBBGGGK",
    "KGGGGKGGGGGGGGGGNNGGRRGK",
    "KGGKKKKKGGGGGGGGNNGGRRGK",
    "KGGGGKGGGGddGddGGGYYGGGK",
    "KGGGGKGGGGGGGGGGGGYYGGGK",
    "KGGGGGGGGGGGGGGGGGGGGGGK",
    ".KGGGGGGKKKKKKKKGGGGGGK.",
    "..KKKKKK........KKKKKK..",
]
ICON_GENESIS = [
    "...gggggggggggggggggg...",
    "..gkkkkkkkkkkkkkkkkkkg..",
    ".gkkkkkkkkkkkkkkkkkkkkg.",
    ".gkkkdkkkkkkkkkkkkkkkkg.",
    ".gkkkdkkkkkkkkkkkkRRkkg.",
    ".gkdddddkkkkkkkRRkRRkkg.",
    ".gkkkdkkkkkkRRkRRkkkkkg.",
    ".gkkkdkkkkkkRRkkkkkkkkg.",
    ".gkkkkkkkkkkkkkkkkkkkkg.",
    "..gkkkkkkkkkkkkkkkkkkg..",
    "...gggggggggggggggggg...",
]


def remap(rows, pairs):
    """icons.c color_of() remap: Game Boy Color = Game Boy with G -> P
    (purple body), S -> C (colour screen), R -> Y (yellow buttons)."""
    t = {pairs[i]: pairs[i + 1] for i in range(0, len(pairs), 2)}
    return ["".join(t.get(c, c) for c in r) for r in rows]


ICON_GBC = remap(ICON_GB, "GPSCRY")

# ---- the frog (32x24) -----------------------------------------------------
FROG = [
    "....mmmmmm............mmmmmm....",
    "...mWWWWWWm..........mWWWWWWm...",
    "..mWWWWWWWWm........mWWWWWWWWm..",
    "..mWWWkkkkWm........mWkkkkWWWm..",
    "..mWWWkWkkWm........mWkWkkWWWm..",
    "..mWWWkkkkWmmmmmmmmmmWkkkkWWWm..",
    "..mFWWkkkkWFFFFFFFFFFWkkkkWWFm..",
    ".mFFFWWWWWFFFFFFFFFFFFWWWWWFFFm.",
    ".mFFFFFFFFFFFFFFFFFFFFFFFFFFFFm.",
    "mFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFm",
    "mFpppFFFFFFFFFFFFFFFFFFFFFFFpppm",
    "mFpppFFFmFFFFFFFFFFFFFFmFFFFpppm",
    "mFFFFFFFFmmFFFFFFFFFFmmFFFFFFFFm",
    "mFFFFFFFFFFmmmmmmmmmmFFFFFFFFFFm",
    ".mFFFFFFFFFFFFFFFFFFFFFFFFFFFFm.",
    ".mfFFFFFFFLLLLLLLLLLLLFFFFFFFfm.",
    "..mfFFFFFLLLLLLLLLLLLLLFFFFFfm..",
    "..mffFFFLLLLLLLLLLLLLLLLFFFffm..",
    ".mfffFFFLLLLLLLLLLLLLLLLFFFfffm.",
    "mFFffFFFFLLLLLLLLLLLLLLFFFFffFFm",
    "mFFFFffFFFLLLLLLLLLLLLFFFffFFFFm",
    "mFFFFFfffFFFFFFFFFFFFFFFfffFFFFm",
    ".mFFFmmffffffffffffffffffmmFFFm.",
    "..mmm..mmmmmmmmmmmmmmmmmm..mmm..",
]

# ---- the word, from lines and arcs ----------------------------------------
# A letter is a list of strokes in a box of height 1 (0 top, 1 base line):
# ("l", x0, y0, x1, y1) a line, ("a", cx, cy, rx, ry, from, to) an arc in
# degrees, clockwise from the right.  The second value is the advance.
LETTERS = {
    "F": ([("l", .08, 0, .08, 1), ("l", .08, 0, .56, 0), ("l", .08, .47, .48, .47)], .62),
    "r": ([("l", .08, .34, .08, 1), ("a", .34, .62, .26, .28, 180, 285)], .47),
    "o": ([("a", .36, .67, .30, .33, 0, 360)], .73),
    "g": ([("a", .36, .67, .30, .33, 0, 360), ("l", .66, .34, .66, 1.08), ("a", .36, 1.08, .30, .25, 0, 140)], .78),
    "2": ([("a", .30, .28, .26, .28, 185, 385), ("l", .537, .40, .04, 1), ("l", .04, 1, .58, 1)], .70),
    "0": ([("a", .32, .5, .28, .5, 0, 360)], .73),
}


def dist(s, x, y):
    """How far (x, y) is from stroke s."""
    if s[0] == "l":
        _, ax, ay, bx, by = s
        dx, dy = bx - ax, by - ay
        t = max(0.0, min(1.0, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy)))
        return math.hypot(x - ax - t * dx, y - ay - t * dy)
    _, cx, cy, rx, ry, a0, a1 = s
    n = 160
    return min(math.hypot(x - cx - rx * math.cos(math.radians(a0 + (a1 - a0) * k / n)),
                          y - cy - ry * math.sin(math.radians(a0 + (a1 - a0) * k / n))) for k in range(n + 1))


def word_width(text, h):
    return sum(LETTERS[c][1] for c in text) * h


def word(cv, x0, y0, text, h, pen, ramp):
    """Draws text with its top at y0; pen: stroke width in pixels; ramp: colours from full to faint."""
    for ch in text:
        strokes, adv = LETTERS[ch]
        for py in range(int(y0) - 6, int(y0 + h * 1.45) + 6):
            for px in range(int(x0) - 6, int(x0 + adv * h) + 8):
                d = min(dist(s, (px + .5 - x0) / h, (py + .5 - y0) / h) for s in strokes) * h
                cover = pen / 2 + .5 - d
                if cover > .12:
                    cv.put(px, py, ramp[0] if cover >= .88 else ramp[1] if cover >= .6 else
                           ramp[2] if cover >= .35 else ramp[3])
        x0 += adv * h


class Canvas:
    def __init__(self):
        self.px = [["."] * W for _ in range(H)]

    def put(self, x, y, ch):
        if 0 <= x < W and 0 <= y < H:
            self.px[y][x] = ch

    def rect(self, x, y, w, h, ch):
        for yy in range(y, y + h):
            for xx in range(x, x + w):
                self.put(xx, yy, ch)

    def sprite(self, x, y, rows, scale, colour=None):
        """Draws a character map; '.' is transparent, '#' takes colour."""
        for r, row in enumerate(rows):
            for c, ch in enumerate(row):
                if ch == ".":
                    continue
                self.rect(x + c * scale, y + r * scale, scale, scale,
                          colour if ch == "#" else ch)

    def disc(self, cx, cy, rx, ry, ch):
        for y in range(H):
            for x in range(W):
                if ((x - cx + 0.5) / rx) ** 2 + ((y - cy + 0.5) / ry) ** 2 <= 1.0:
                    self.put(x, y, ch)


INK = "mxyz"


def both(cv, y, h, bold, thin, x=None):
    """"Frog" bold and "2000" light on one base line, centred or from x."""
    if x is None:
        x = (W - word_width("Frog", h) - word_width("2000", h) - .06 * h) / 2
    word(cv, x, y, "Frog", h, bold, INK)
    word(cv, x + word_width("Frog", h) + .06 * h, y, "2000", h, thin, INK)


def soft_band(cv, y, rows):
    for ch, h in rows:
        cv.rect(0, y, W, h, ch)
        y += h


def systems():
    return [ICON_GB, ICON_GBC, ICON_GBA, ICON_NES, ICON_SNES, ICON_GENESIS]


def picture():
    cv = Canvas()
    soft_band(cv, 0, [("0", 4), ("1", 5), ("2", 5), ("3", 5), ("4", 5), ("5", 5), ("6", 5)])
    cv.sprite(20, 72, FROG, 3)
    both(cv, 90, 31, 5.6, 2.2, 128)
    cv.rect(0, 160, W, 1, "h")
    x = 14
    for rows in systems():
        cv.sprite(x + 1, 200 - len(rows), rows, 2)
        x += 50
    return cv


def rgb565(c):
    r, g, b = c
    return (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)


def expand(v):
    r5, g6, b5 = v >> 11, (v >> 5) & 0x3f, v & 0x1f
    return (r5 << 3 | r5 >> 2, g6 << 2 | g6 >> 4, b5 << 3 | b5 >> 2)


def main(argv):
    if len(argv) not in (2, 3):
        sys.stderr.write(__doc__)
        return 2
    cv = picture()
    used = []
    for row in cv.px:
        for ch in row:
            if ch not in used:
                used.append(ch)
    used.sort(key=lambda c: (c != ".", list(PAL).index(c)))   # background first
    if len(used) > 32:
        raise SystemExit("mksplash: %d colours, the run format holds 32" % len(used))
    idx = {c: i for i, c in enumerate(used)}
    flat = [idx[ch] for row in cv.px for ch in row]
    runs = []
    i = 0
    while i < len(flat):
        j = i
        while j < len(flat) and flat[j] == flat[i] and j - i < 2048:
            j += 1
        runs.append((flat[i], j - i))
        i = j
    data = bytearray()
    for v, n in runs:
        data += bytes([v << 3 | (n - 1) >> 8, (n - 1) & 0xff])
    pal = [rgb565(PAL[c]) for c in used]
    out = []
    out.append("/* SPDX-License-Identifier: MIT */\n")
    out.append("/* Generated by os/screen/mksplash.py: do not edit. */\n")
    out.append("/* Frog2000 boot splash, %dx%d, %d colours, %d runs, %d bytes. */\n"
               % (W, H, len(pal), len(runs), len(data)))
    out.append("#define FROG2000_SPLASH_W %d\n#define FROG2000_SPLASH_H %d\n" % (W, H))
    out.append("#define FROG2000_SPLASH_NPAL %d\n" % len(pal))
    out.append("static const uint16_t frog2000_splash_pal[FROG2000_SPLASH_NPAL] = {\n")
    for k in range(0, len(pal), 8):
        out.append("\t" + " ".join("0x%04x," % p for p in pal[k:k + 8]) + "\n")
    out.append("};\n")
    out.append("static const uint8_t frog2000_splash_rle[%d] = {\n" % len(data))
    for k in range(0, len(data), 16):
        out.append("\t" + " ".join("0x%02x," % b for b in data[k:k + 16]) + "\n")
    out.append("};\n")
    with open(argv[1], "w") as f:
        f.write("".join(out))
    if len(argv) == 3:
        from PIL import Image
        im = Image.new("RGB", (W, H))
        im.putdata([expand(pal[v]) for v in flat])
        im.save(argv[2])
    sys.stderr.write("mksplash: %d colours, %d runs, %d bytes\n" % (len(pal), len(runs), len(data)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
