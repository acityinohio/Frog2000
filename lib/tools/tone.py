#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tone.py: makes lib/src/frog_tone.c, the weights that turn sound of 32000 Hz into another rate (frog_resample.h).

For each of 128 places between two samples: the eight weights that give all tones up to 11.5 kHz the wanted loudness and
the delay of that place, with the smallest square error; what lies above counts a little only.  The weights of a place
add up to 16384.

    python3 lib/tools/tone.py > lib/src/frog_tone.c       writes the table
    python3 lib/tools/tone.py --check                     compares the table in the repository, prints what it does to tones
"""
import cmath
import math
import os
import sys

RATE, TAPS, PLACES, EDGE = 32000.0, 8, 128, 11500.0
WANTED = [(0, 0.0), (16000, 0.0)]                       # Hz, dB


def wanted(f):
    for (a, x), (b, y) in zip(WANTED, WANTED[1:]):
        if f <= b:
            return 10 ** ((x + (y - x) * (f - a) / (b - a)) / 20)
    return 10 ** (WANTED[-1][1] / 20)


def solve(m, r):
    n = len(r)
    m = [row[:] + [r[i]] for i, row in enumerate(m)]
    for i in range(n):
        k = max(range(i, n), key=lambda j: abs(m[j][i]))
        m[i], m[k] = m[k], m[i]
        for j in range(n):
            if j != i:
                q = m[j][i] / m[i][i]
                for c in range(i, n + 1):
                    m[j][c] -= q * m[i][c]
    return [m[i][n] / m[i][i] for i in range(n)]


def place(p):
    tones = [(EDGE * i / 139, 1.0) for i in range(140)] + [(EDGE + (16000 - EDGE) * i / 49, 0.0004) for i in range(1, 50)]
    m = [[0.0] * (TAPS + 1) for _ in range(TAPS + 1)]
    r = [0.0] * (TAPS + 1)
    for f, weight in tones:
        w, g = 2 * math.pi * f / RATE, wanted(f)
        for a in range(TAPS):
            r[a] += weight * g * math.cos(w * ((p + 0.5) / PLACES - (a - 3)))
            for b in range(TAPS):
                m[a][b] += weight * math.cos(w * (a - b))
    for a in range(TAPS):                               # the sum has to be exact
        m[a][TAPS] = m[TAPS][a] = 1.0
    r[TAPS] = wanted(0)
    q = [math.floor(x * 16384 + 0.5) for x in solve(m, r)[:TAPS]]
    q[max(range(TAPS), key=lambda i: abs(q[i]))] += 16384 - sum(q)
    return q


def heard(table, f):
    """loudness of a tone, and of what comes with it that was not there, in dB"""
    w = 2 * math.pi * f / RATE
    h = [sum(c * cmath.exp(1j * w * (a - 3 - (p + 0.5) / PLACES)) for a, c in enumerate(row)) / 16384 for p, row in enumerate(table)]
    mean = sum(h) / len(h)
    rest = math.sqrt(sum(abs(x - mean) ** 2 for x in h) / len(h))
    return 20 * math.log10(abs(mean)), 20 * math.log10(rest + 1e-9)


def text(table):
    out = ["/* SPDX-License-Identifier: MIT", " *", " * frog_tone.c: made by lib/tools/tone.py; do not change it by hand.", " */",
           '#include "frog_resample.h"', "", "const int16_t frog_tone32[%d][%d] = {" % (PLACES, TAPS)]
    out += ["\t{ %s }," % ", ".join(str(c) for c in row) for row in table]
    return "\n".join(out + ["};"]) + "\n"


if __name__ == "__main__":
    t = [place(p) for p in range(PLACES)]
    if sys.argv[1:] == ["--check"]:
        for f in (1000, 2000, 4000, 6000, 8000, 10000, 12000):
            print("%5d Hz: %5.1f dB, not from the sound %4.0f dB" % ((f,) + heard(t, f)))
        name = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "frog_tone.c")
        same = open(name).read() == text(t)
        print("frog_tone.c: %s" % ("as made here" if same else "DIFFERENT"))
        sys.exit(not same)
    sys.stdout.write(text(t))
