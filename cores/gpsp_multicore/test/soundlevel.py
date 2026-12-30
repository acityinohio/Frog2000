# SPDX-License-Identifier: MIT
"""soundlevel.py RAW: verdict of test/targeted/dsound.S from what it plays.

RAW is gbadrv's --audio-raw: 16 bit, stereo, 22050 Hz.  The ROM has eight
parts of 60 frames (see there); each is looked at between its frames 10 and
50, so the exact start does not matter.  What must come out:
  sampled sound   64 of the 128 steps is half of the scale, 16384; between
                  two samples a straight line, so no step from one output
                  value to the next is larger than the line's
  tones           with full volume -8/7 of the 1024 of the scale per channel,
                  -8192 and 7168; a fade from 0 to 15 takes 14 more steps of
                  1/64 second after the first that is heard
Prints "N/M pass" or "N/M pass, wrong: part, ...".
"""
import array
import sys

RATE = 22050
FRAME = RATE / 59.7275


def main():
    a = array.array('h', open(sys.argv[1], 'rb').read())
    if sys.byteorder != 'little':
        a.byteswap()
    sides = (a[0::2], a[1::2])

    def part(n, side):
        return sides[side][int((n * 60 + 10) * FRAME):int((n * 60 + 50) * FRAME)]

    def line(x, top):
        # from top to -top in one sample of 2048 a second
        most = 2 * top * 2048 / RATE + 32
        return (len(x) > 0 and max(x) == top and min(x) == -top and
                max(abs(q - p) for p, q in zip(x, x[1:])) <= most)

    def still(x, value):
        return len(x) > 0 and all(v == value for v in x)

    def fade(n, side):
        x = sides[side][int((n * 60 - 10) * FRAME):int((n * 60 + 50) * FRAME)]
        # behind the last sound of the part before
        at = next((i for i in range(len(x)) if not any(x[i:i + 200])), None)
        if at is None:
            return False
        first = next((i for i in range(at, len(x)) if x[i]), None)
        if first is None or min(x[first:]) != -8192 or max(x[first:]) != 7168:
            return False
        return abs(x.index(-8192, first) - first - 14 * RATE / 64) < 250

    tests = [
        ('0 always 64', all(still(part(0, s), 16384) for s in (0, 1))),
        ('1 up and down', all(line(part(1, s), 16384) for s in (0, 1))),
        ('2 half, left', line(part(2, 0), 8192) and still(part(2, 1), 0)),
        ('3 right', line(part(3, 1), 16384) and still(part(3, 0), 0)),
        ('4 fade in, channel 1', fade(4, 0) and fade(4, 1)),
        ('5 fade in, channel 2', fade(5, 0) and fade(5, 1)),
        ('6 fade in, noise', fade(6, 0) and fade(6, 1)),
        ('7 nothing', all(still(part(7, s), 0) for s in (0, 1))),
    ]
    bad = [name for name, ok in tests if not ok]
    print('%d/%d pass' % (len(tests) - len(bad), len(tests)) +
          (', wrong: ' + ', '.join(bad) if bad else ''))


if __name__ == '__main__':
    main()
