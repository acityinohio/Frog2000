#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""rtc3.py RUN FILE [MBC3_RTC] [-v]: the clock of MBC3, tested by github.com/aaaaaa123456789/rtc3test.

RUN is run.c as test/suites.py takes it, FILE is rtc3test.gb.  The program has a menu with three pages.  For each page
it is started anew, the cursor goes down to it, A starts it, and what it wrote is read from the tile map at 9C00: a
letter is a tile of its own, bit 6 says green (right), bit 7 red (wrong).  A page is right if all its tests are there,
each of them green, and the line "Return" says that it has ended.  Its tests.md says what each one wants.

MBC3_RTC is src/mbc/mbc3_rtc.asm of github.com/mattcurrie/mealybug-tearoom-tests, which is not in the zip file there:
rgbasm -i mgblib/ -o rtc.o src/mbc/mbc3_rtc.asm && rgblink -o rtc.gb rtc.o && rgbfix -v -p 255 rtc.gb
It needs 20 seconds and then has the numbers of Fibonacci in the registers, as the programs of mooneye.
"""
import re, subprocess, sys, tempfile

LETTERS = '0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz. '
# page, pictures that it needs at most, tests
PAGES = (
    ('Basic tests', 1500, ('RTC on', 'Tick', 'RTC off', 'Register writes', 'Seconds increment', 'Rollovers',
                           'Overflow', 'Overflow stickiness')),
    ('Range tests', 1500, ('All bits clear', 'All bits set', 'Valid bits', 'Invalid value tick', 'Invalid rollovers',
                           'High minutes', 'High hours')),
    ('Sub-second writes', 1900, ('RTCS/500', 'RTCS/900', 'RTCM/50', 'RTCM/600', 'RTCH/200', 'RTCDL/800', 'RTCDH/300',
                                 'RTC off/400')))
A, DOWN = 0x100, 0x20


def buttons(page):
    """lines for run.c -k: page times down, then A"""
    keys = [DOWN] * page + [A]
    return ''.join('%d %x\n%d 0\n' % (60 + 20 * i, k, 65 + 20 * i) for i, k in enumerate(keys))


def lines(text):
    b = bytes.fromhex(re.search(r'^9c00: (.*)$', text, re.M).group(1))
    out = []
    for y in range(18):
        row = b[y * 32:y * 32 + 20]
        signs = {0xc0: '>', 0xc1: '*', 0xc2: ':', 0xc3: '/', 0xc4: '-'}
        out.append((''.join(signs.get(c) or LETTERS[c & 63] for c in row).rstrip(),
                    any(c & 0xc0 == 0x40 for c in row), any(c & 0xc0 == 0x80 for c in row)))
    return out


def main():
    a = [x for x in sys.argv[1:] if x != '-v']
    bad = 0
    for n, (page, runs, tests) in enumerate(PAGES):
        with tempfile.NamedTemporaryFile('w', suffix='.txt') as f:
            f.write(buttons(n))
            f.flush()
            r = subprocess.run([a[0], '-n', str(runs), '-k', f.name, '-m', '9c00:240', a[1]], capture_output=True,
                               timeout=120)
        rows = lines(r.stdout.decode('latin1'))
        text = [x[0] for x in rows]
        right = sum(g and not r for _, g, r in rows)
        found = [t for t in tests if any(x.startswith(t) for x in text)]
        ok = text[0].strip() == page and right == len(tests) == len(found) and not any(r for _, _, r in rows) and \
            text[17].endswith('Return')
        bad += not ok
        print('%-20s %d of %d right%s' % (page, right, len(tests), '' if ok else ', WRONG'))
        if not ok or '-v' in sys.argv:
            print('\n'.join('    ' + x for x in text if x))
    if len(a) > 2:
        r = subprocess.run([a[0], '-b', '-r', '-n', '2400', a[2]], capture_output=True, timeout=120)
        ok = b'bc=0305 de=080d hl=1522' in r.stdout
        bad += not ok
        print('%-20s %s' % ('mbc3_rtc', 'right' if ok else 'WRONG: ' + r.stdout.decode('latin1')))
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
