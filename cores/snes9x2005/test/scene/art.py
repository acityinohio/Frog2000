# SPDX-License-Identifier: MIT
"""art.py: pictures, maps, songs and packed data for scene.py.  All of it is computed here from a seed; nothing is taken from a game."""
import math, random


def tile(px, bpp):              # 64 pixels -> bytes of one tile
    o = bytearray()
    for p in range(0, bpp, 2):
        for y in range(8):
            for b in (p, p + 1): o.append(sum((px[y * 8 + x] >> b & 1) << 7 - x for x in range(8)))
    return bytes(o)


def cut(img, w, h, bpp):        # w * h pixels -> tiles, row by row
    return b''.join(tile([img[(ty + y) * w + tx + x] for y in range(8) for x in range(8)], bpp) for ty in range(0, h, 8) for tx in range(0, w, 8))


def metas(r):                   # 64 blocks of 16 x 16 pixels, 4 tiles each: ground, walls, leaves, water, clouds, hills, bricks, frames
    out = b''
    for m in range(64):
        kind, img = m // 8, [0] * 256; base = 1 + r.randrange(3)
        for y in range(16):
            for x in range(16):
                n = r.random()
                if kind == 0: v = base + (n > .8) + (n > .95) * 2
                elif kind == 1: v = 5 + (y % 8 == 0 or (x + (y // 8) * 8) % 16 == 0) * 4 + (n > .7)
                elif kind == 2: v = 2 + int(3 * abs(math.sin(x * .7 + m) * math.cos(y * .6))) + (n > .6) if (x - 8) ** 2 + (y - 8) ** 2 < 70 else base
                elif kind == 3: v = 8 + int(2 + 2 * math.sin((x + 2 * y + m * 3) * math.pi / 8)) + (n > .9)
                elif kind == 4: v = 0 if math.sin(x * math.pi / 8 + m) + math.cos(y * math.pi / 8 + m * 2) < m % 8 / 4 - .8 else 10 + int(n * 4)
                elif kind == 5: v = 1 + (y + (x if m & 1 else 15 - x)) // 5 + (n > .7)
                elif kind == 6: v = 12 - (x in (0, 15)) * 6 - (y in (0, 15)) * 6 + (n > .5) if (x ^ y) & 15 else 3
                else: v = 14 if x in (1, 14) or y in (1, 14) else 1 + (x + y) % 2
                img[y * 16 + x] = max(0, min(15, v))
        if m == 32: img = [0] * 256
        out += cut(img, 16, 16, 4)
    return out


def font(r):                    # 128 tiles of 2 bits: 0 empty, 16.. digits, 32.. letters nobody can read, 1..8 frames and bars
    rows = ['75557', '26227', '71747', '71717', '55711', '74717', '74757', '71122', '75757', '75717']
    out = bytearray(tile([0] * 64, 2))
    for t in range(1, 128):
        px = [0] * 64
        if t < 16: px = [3 if y in (0, 7) or x in (0, 7) else 1 + (x < t % 9) for y in range(8) for x in range(8)]
        else:
            g = rows[t - 16] if 16 <= t < 26 else ''.join(str(r.randrange(1, 8)) for _ in range(5))
            for y in range(5):
                for x in range(3):
                    if int(g[y]) >> (2 - x) & 1:
                        px[(y + 1) * 8 + x * 2 + 1] = px[(y + 1) * 8 + x * 2 + 2] = 3; px[(y + 2) * 8 + x * 2 + 2] |= 1
        out += tile(px, 2)
    return bytes(out)


def sprites(r):                 # 128 x 256 pixels: 512 tiles, creatures of 16 x 16 and 32 x 32, symmetric blobs with eyes
    img = [0] * (128 * 256)

    def blob(x0, y0, s, f):
        a = [r.uniform(.6, 1) for _ in range(6)]; c = r.randrange(2, 9)
        for y in range(s):
            for x in range(s // 2):
                dx, dy = (x + .5 - s / 2) / (s / 2), (y + .5 - s / 2) / (s / 2); d = math.hypot(dx, dy)
                w = a[int((math.atan2(dy, -dx) + math.pi) / math.pi * 2.99)] - .1 * math.sin(f * 1.6 + dy * 5)
                if d < w:
                    v = 1 if d > w - 2.5 / s * 2 else c + int((1 - d) * 5) + (r.random() > .8)
                    if .2 < -dx < .45 and -.35 < dy < -.1: v = 15 - f % 2
                    img[(y0 + y) * 128 + x0 + x] = img[(y0 + y) * 128 + x0 + s - 1 - x] = min(15, v)
    for i in range(32): blob(i % 8 * 16, i // 8 * 16, 16, i % 4)
    for i in range(24): blob(i % 4 * 32, 64 + i // 4 * 32, 32, i % 4)
    return cut(img, 128, 256, 4)


def palette(r, dark=1.0):       # 256 colours: 16 ramps with an accent
    o = bytearray()
    for p in range(16):
        h = r.random()
        for i in range(16):
            l = .15 + .8 * i / 15; hh = h if i < 11 else h + .4
            c = [int(31 * dark * max(0, min(1, l * (.75 + .5 * math.cos(2 * math.pi * (hh + k / 3)))))) for k in range(3)]
            v = c[0] | c[1] << 5 | c[2] << 10 if i else 0
            o += v.to_bytes(2, 'little')
    return bytes(o)


def world(r, side):             # 128 x 32 blocks; side: seen from the side (ground, platforms), else from above
    m = [[r.randrange(8) for _ in range(128)] for _ in range(32)]
    if side:
        h = 24
        for x in range(128):
            if r.random() < .3: h = max(18, min(28, h + r.choice((-1, 1))))
            for y in range(32): m[y][x] = 32 if y < h else 48 + r.randrange(8) if y == h else 8 + r.randrange(8)
        for _ in range(60):
            x, y, n = r.randrange(120), r.randrange(6, 20), r.randrange(2, 7)
            for i in range(n): m[y][x + i] = 48 + r.randrange(8)
        for _ in range(60): m[r.randrange(4, 18)][r.randrange(128)] = 16 + r.randrange(8)
    else:
        for _ in range(70):
            x, y, w, h, k = r.randrange(120), r.randrange(28), r.randrange(2, 9), r.randrange(1, 5), r.choice((8, 16, 16, 24))
            for j in range(h):
                for i in range(w): m[min(31, y + j)][min(127, x + i)] = k + r.randrange(8)
    return bytes(b for l in m for b in l)


def metatab(r):                 # 64 blocks x 4 map entries
    o = bytearray()
    for m in range(64):
        pal = [1, 2, 3, 4, 5, 6, 7, 2][m // 8]
        for i in range(4): o += (m * 4 + i | pal << 10).to_bytes(2, 'little')
    return bytes(o)


def layer(r, kinds):            # a 64 x 32 tile map of blocks out of kinds, in the order of the video memory
    m = [[r.choice(kinds) for _ in range(32)] for _ in range(16)]; o = bytearray()
    for s in range(2):
        for y in range(32):
            for x in range(32):
                b = m[y // 2][x // 2 + s * 16]; o += (b * 4 + (y & 1) * 2 + (x & 1) | [1, 2, 3, 4, 5, 6, 7, 2][b // 8] << 10).to_bytes(2, 'little')
    return bytes(o)


def pack(d):                    # flag byte, then 8 items: bit set = a byte, clear = word: distance - 1 (12 bits) and length - 3 (4 bits)
    o, i = bytearray(), 0
    while i < len(d):
        f, body = 0, bytearray()
        for b in range(8):
            if i >= len(d): break
            best, at = 0, 0
            for j in range(max(0, i - 1024), i):
                n = 0
                while n < 18 and i + n < len(d) and d[j + n] == d[i + n]: n += 1
                if n > best: best, at = n, j
            if best >= 3: body += (i - at - 1 | best - 3 << 12).to_bytes(2, 'little'); i += best
            else: f |= 1 << b; body.append(d[i]); i += 1
        o.append(f); o += body
    return bytes(o)


def brr(wave):                  # 16 n samples of -7..7 -> a looping sample without filters
    o = bytearray()
    for i in range(0, len(wave), 16):
        o.append(0xb0 | 2 | (i + 16 >= len(wave)))
        for k in range(0, 16, 2): o.append((wave[i + k] & 15) << 4 | wave[i + k + 1] & 15)
    return bytes(o)


def waves(r):
    s = [[round(7 * math.sin(2 * math.pi * i / 32)) for i in range(32)], [i % 32 * 14 // 31 - 7 for i in range(32)], [6 if i % 32 < 10 else -6 for i in range(32)],
         [round(4 * math.sin(2 * math.pi * i / 32) + 3 * math.sin(6 * math.pi * i / 32)) for i in range(64)], [r.randrange(-7, 8) for _ in range(1024)],
         [round(7 * math.sin(2 * math.pi * (i / 40 - i * i / 60000))) for i in range(512)]]
    return [brr(w) for w in s]


def song(r):                    # 8 voices: bytes < $60 a note and its length; $60 rest; $70+n sample; $80+n volume; $90+n pan; $FF again
    root = r.randrange(6); chords = [r.choice((0, 5, 7, 9, 3)) for _ in range(8)]; scale = (0, 2, 4, 5, 7, 9, 11); out = []
    for v in range(8):
        o = bytearray([0x70 + (3, 0, 1, 2, 0, 1, 5, 4)[v], 0x80 + (13, 9, 12, 7, 8, 7, 14, 6)[v], 0x90 + (8, 4, 8, 12, 2, 14, 8, 10)[v]])
        for c in chords:
            t = 0
            while t < 32:
                if v == 0: n, l = 36 + root + c + r.choice(scale), r.choice((2, 4, 4, 8))
                elif v == 2: n, l = 12 + root + c + r.choice((0, 0, 7, 12)), 4
                elif v == 3: n, l = 24 + root + c + (0, 4, 7, 12)[t // 2 % 4], 2
                elif v == 6: n, l = 14, 8
                elif v == 7: n, l = 40 + r.randrange(8), r.choice((2, 4))
                else: n, l = 24 + root + c + (0, 4, 7, 12, 16, 19)[v], 16
                l = min(l, 32 - t); t += l
                o += bytes([0x60 if r.random() < .1 and v not in (1, 4, 5) else n, l])
        o.append(0xff); out.append(bytes(o))
    return out
