#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Writes sound_table.h, the kernel of sound.c:   python3 sound_table.py > sound_table.h

A step of a channel lies between two samples.  K[r] spreads it over 16 of them so that nothing above half the rate of
32,000 comes back as a wrong tone.  r: in which 32nd of the sample the step lies; its middle is taken.  The middle of
the kernel is 7 samples and that place behind the begin of the sample, as for the coarse kernel of sound.c.

The form: a low-pass that ends at 437/1000 of the rate, under a Kaiser window of 15 samples, and then the mean over one
sample.  (sound.c adds the numbers up from sample to sample.  The mean and the sum together are a plain integral, which
is what makes a wave out of steps.)

   sound_table.py -show     what becomes of a tone of so many kHz, in dB: from 17 on it is the wrong tone at 32 - kHz
"""
import cmath
import math
import sys

END, BETA, HALF, N = .437, 4.2, 7.5, 200


def bessel(x):
    s = t = 1.0
    for k in range(1, 40):
        t *= (x / 2 / k) ** 2
        s += t
    return s


def low(x):
    """the low-pass, x samples from its middle"""
    if abs(x) >= HALF:
        return 0.0
    s = math.sin(2 * math.pi * END * x) / (math.pi * x) if x else 2 * END
    return s * bessel(BETA * math.sqrt(1 - (x / HALF) ** 2)) / bessel(BETA)


def form(x):
    """its mean over one sample"""
    return sum(low(x - .5 + (i + .5) / N) for i in range(N)) / N


def row(r):
    """whole numbers; what is missing to 32768 goes to the greatest"""
    h = [form(k - 7 - (r + .5) / 32) for k in range(16)]
    v = [round(x * 32768 / sum(h)) for x in h]
    v[v.index(max(v))] += 32768 - sum(v)
    return v


def main():
    k = [row(r) for r in range(16)]
    k += [x[::-1] for x in k[::-1]]         # the other half of the sample is the mirror of the first
    if '-show' in sys.argv:
        for f in range(1, 65):
            if f % 32:
                h = sum(k[r][i] * cmath.exp(-2j * math.pi * f / 32 * (i - (r + .5) / 32))
                        for r in range(32) for i in range(16)) / 32768 / 32
                x = math.pi * f / 32
                print('%3d %7.2f' % (f, 20 * math.log10(abs(h) * x / abs(math.sin(x)))))
        return
    print('/* SPDX-License-Identifier: MIT\n *\n * sound_table.h: made by sound_table.py, which says what it is.'
          '  Each row adds up to 32768 */')
    print('static const int16_t K[32][16] = {')
    for v in k:
        print('\t{ ' + ', '.join('%d' % x for x in v) + ' },')
    print('};')


main()
