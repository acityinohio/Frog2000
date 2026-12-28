# SPDX-License-Identifier: MIT
"""romresult.py PPM: verdict of a Frog2000 gate ROM (test/roms) from a frame.

The ROMs draw one 8x8 block per test at x = 8 * i, y = 2..9: green = the
result a GBA gives, red = not, and a white block after the last test.
Prints "N/M pass" or "N/M pass, differ from GBA: i,j", or "-" when the
frame does not show the blocks (e.g. the core never reached the ROM).
"""
import sys


def main():
    data = open(sys.argv[1], 'rb').read()
    magic, dims, maxv, px = data.split(b'\n', 3)
    w, h = map(int, dims.split())
    if magic != b'P6' or h < 10:
        print('-')
        return

    def rgb(x, y):
        o = (y * w + x) * 3
        return px[o], px[o + 1], px[o + 2]

    ok, bad = [], []
    for i in range(w // 8):
        r, g, b = rgb(8 * i + 4, 5)
        if r >= 200 and g >= 200 and b >= 200:
            n = len(ok) + len(bad)
            print('%d/%d pass' % (len(ok), n) +
                  (', differ from GBA: ' + ','.join(map(str, bad)) if bad else ''))
            return
        if g >= 128 and r < 64 and b < 64:
            ok.append(i)
        elif r >= 128 and g < 64 and b < 64:
            bad.append(i)
        else:
            break
    print('-')


if __name__ == '__main__':
    main()
