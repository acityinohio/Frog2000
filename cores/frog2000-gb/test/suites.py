#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The free test programs for the Game Boy, run in the core on this computer.

   suites.py RUN FOLDER [-only PART] [-v] [-list FILE]

RUN is run.c built with -DPLAIN_COLOURS (test/run.sh does it).  FOLDER has the clones of the repositories below, built as
their own instructions say; what is missing is left out, and said so.  -only PART: only those with PART in their name.
-v: each one that is wrong; without it only the sums.  -list FILE: the programs that are known to be wrong, with the
reason behind a "#": then the answer is bad only if something else is wrong, or something in the list is right.

   blargg     github.com/retrio/gb-test-roms             gb-test-roms/
   mooneye    github.com/Gekkio/mooneye-test-suite       mooneye-test-suite/build/
   samesuite  github.com/LIJI32/SameSuite                SameSuite/
   micro      github.com/aappleby/GBMicrotest            GBMicrotest/bin/
   mealybug   github.com/mattcurrie/mealybug-tearoom-tests   .../roms/ (its zip file), expected/
   hwtests    github.com/AntonioND/gbc-hw-tests          gbc-hw-tests/ with the bytes that each left on a console
   age        github.com/c-sp/age-test-roms              age-test-roms/build/
   acid       github.com/mattcurrie/dmg-acid2, cgb-acid2, cgb-acid-hell: NAME/NAME.gb or .gbc, img/
"""
import glob, os, re, subprocess, sys, tempfile, zlib, struct
from concurrent.futures import ThreadPoolExecutor

FIB = 'bc=0305 de=080d hl=1522'


def png(path):
    """a PNG file as rows of (r, g, b), 8 bits each"""
    d = open(path, 'rb').read()
    at, z, pal = 8, b'', None
    while at < len(d):
        n, kind = struct.unpack('>I4s', d[at:at + 8])
        c = d[at + 8:at + 8 + n]
        if kind == b'IHDR':
            w, h, depth, colour, _, _, lace = struct.unpack('>IIBBBBB', c)
            assert not lace, path
        elif kind == b'PLTE':
            pal = [tuple(c[i:i + 3]) for i in range(0, n, 3)]
        elif kind == b'IDAT':
            z += c
        at += 12 + n
    parts = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[colour]
    bpp, line = max(1, parts * depth // 8), (w * parts * depth + 7) // 8
    raw, rows, old = zlib.decompress(z), [], bytearray(line)
    for y in range(h):
        kind, row = raw[y * (line + 1)], bytearray(raw[y * (line + 1) + 1:(y + 1) * (line + 1)])
        for i in range(line):
            a = row[i - bpp] if i >= bpp else 0
            b = old[i]
            c = old[i - bpp] if i >= bpp else 0
            if kind == 1:
                row[i] = row[i] + a & 255
            elif kind == 2:
                row[i] = row[i] + b & 255
            elif kind == 3:
                row[i] = row[i] + (a + b) // 2 & 255
            elif kind == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                row[i] = row[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c) & 255
        old = row
        out = []
        for x in range(w):
            if depth == 8:
                v = row[x * parts:x * parts + parts]
            elif depth == 16:
                v = row[x * parts * 2:(x * parts + parts) * 2:2]
            else:
                v = [row[x * depth // 8] >> (8 - depth - x * depth % 8) & (1 << depth) - 1]
            if colour == 3:
                v = pal[v[0]]
            elif colour in (0, 4):
                v = [v[0] * 255 // ((1 << depth) - 1) if depth < 8 else v[0]] * 3
            out.append(tuple(v[:3]))
        rows.append(out)
    return rows


def ppm(path):
    d = open(path, 'rb').read()
    d = d[len(b'P6\n160 144\n255\n'):]
    return [[tuple(d[(y * 160 + x) * 3:(y * 160 + x) * 3 + 3]) for x in range(160)] for y in range(144)]


def dots_apart(a, b):
    return sum(any(p >> 3 != q >> 3 for p, q in zip(s, t)) for u, v in zip(a, b) for s, t in zip(u, v))


def run(exe, rom, *args):
    try:
        r = subprocess.run([exe, *args, rom], capture_output=True, timeout=120)
    except subprocess.TimeoutExpired:
        return 'no end'
    return r.stdout.decode('latin1') + ('' if r.returncode == 0 else ' exit code %d %s' %
                                        (r.returncode, r.stderr.decode('latin1')[-300:]))


def by_registers(exe, rom, model):
    o = run(exe, rom, model, '-b', '-r', '-n', '1200')
    m = re.search(r'af=.*', o)
    return FIB in o, (m.group(0) if m else o[-200:]) + ('' if ' stopped' in o else ', no end')


def blargg(exe, rom, model):
    """the older ones say it by the serial port, the newer ones at A000: DE B0 61 and a text at A004"""
    o = run(exe, rom, model, '-s', '-n', '4000', '-m', 'a000:100')
    m = re.search(r'^a000: (.*)$', o, re.M)
    b = bytes.fromhex(m.group(1)) if m else b''
    text = o[:m.start()] if m else o
    if b[1:4] == b'\xde\xb0\x61':
        text = b[4:].split(b'\0')[0].decode('latin1')
        return b[0] == 0, '%d %s' % (b[0], ' '.join(text.split())[-90:])
    return 'Passed' in text and 'ailed' not in text, ' '.join(text.split())[-90:]


def micro(exe, rom, model):
    for runs in ('12', '60'):
        o = run(exe, rom, model, '-n', runs, '-m', 'ff80:3')
        m = re.search(r'^ff80: (..) (..) (..)', o, re.M)
        if m and m.group(3) != '00':
            break           # it has said something
    return bool(m) and m.group(3) == '01', 'got %s, real %s' % m.group(1, 2) if m else o[-200:]


def picture(exe, rom, model, want, runs='60'):
    with tempfile.NamedTemporaryFile(suffix='.ppm') as f:
        o = run(exe, rom, model, '-n', runs, '-p', f.name)
        try:
            n = dots_apart(ppm(f.name), png(want))
        except (OSError, IndexError):
            return False, o[-200:]
    return n == 0, '%d dots are different' % n


def recorded(exe, rom, model, wants, runs='450'):
    """the battery memory at the end against what it was on a console (one of them): up to the mark 12 34 56 78"""
    with tempfile.TemporaryDirectory() as t:
        keys = []
        if any('press' in open(x, encoding='latin1').read().lower() for x in glob.glob(os.path.dirname(rom) + '/*.txt')):
            open(t + '/keys', 'w').write(''.join('%d %x\n' % (n, n // 10 % 2 * 0x1ff) for n in range(0, 450, 10)))
            keys = ['-k', t + '/keys']
        o = run(exe, rom, model, '-n', runs, '-S', t + '/sav', *keys)
        try:
            got = open(t + '/sav', 'rb').read()
        except OSError:
            return False, o[-200:]
    best = None
    for w in wants:
        want = open(w, 'rb').read()
        n = want.find(b'\x12\x34\x56\x78')
        n = n + 4 if n > 0 else min(len(want), 0x8000)
        bad = [i for i in range(n) if i >= len(got) or got[i] != want[i]]
        if best is None or len(bad) < len(best[0]):
            best = bad, n, want
    bad, n, want = best
    if runs == '450' and bad and got[n - 4:n] != want[n - 4:n]:      # no mark: perhaps it is not ready yet
        return recorded(exe, rom, model, wants, '1800')
    return not bad, '%d of %d bytes differ: %s' % (len(bad), n, ' '.join(
        '%x: %02x, real %02x' % (i, got[i] if i < len(got) else 0, want[i]) for i in bad[:4]))


def age_models(name):
    """their names say on which machines they pass: dmgC, cgbBCE (ncm: a CGB with a DMG game)"""
    m = re.findall(r'(dmg|cgb|ncm)([A-E]*)', name)
    return ['-d'] * any(a == 'dmg' for a, _ in m) + ['-c'] * any(a == 'cgb' and ('E' in b or not b) for a, b in m)


def models(rom, source):
    """on which machines a program of mooneye passes: -d, -c or both, by the words in its source"""
    try:
        t = open(source, encoding='latin1').read()
    except OSError:
        return ['-d', '-c']
    p = re.search(r'^;\s*pass:(.*)$', t, re.M)
    if not p:
        return ['-d', '-c']
    out = []
    for m, names in (('-d', ('DMG', 'DMG ABC', 'DMG ABC,')), ('-c', ('CGB', 'CGB ABCDE'))):
        if any(x.strip() in names for x in p.group(1).split(',')):
            out.append(m)
    return out


def main():
    a = sys.argv[1:]
    only = known = None
    loud = '-v' in a
    a = [x for x in a if x != '-v']
    if '-only' in a:
        i = a.index('-only')
        only = a[i + 1]
        del a[i:i + 2]
    if '-list' in a:
        i = a.index('-list')
        known = {x.split('#')[0].strip() for x in open(a[i + 1]) if x.split('#')[0].strip()}
        del a[i:i + 2]
    exe, top = a
    jobs = []

    def add(suite, name, f, *more):
        jobs.append((suite, suite + ' ' + name, f, more))

    def files(folder, pattern='**/*.gb*'):
        r = sorted(glob.glob(os.path.join(top, folder, pattern), recursive=True))
        if not r:
            print('%s: not there, left out' % folder)
        return r

    for r in files('gb-test-roms'):
        n = os.path.relpath(r, os.path.join(top, 'gb-test-roms'))
        if os.path.basename(r) in ('cpu_instrs.gb', 'mem_timing.gb', 'dmg_sound.gb', 'cgb_sound.gb', 'oam_bug.gb'):
            continue        # the same as the single ones
        for m in ('-d', '-c'):
            if n.startswith(('dmg_sound', 'oam_bug')) and m == '-c' or n.startswith(('cgb_sound',)) and m == '-d':
                continue
            if n.startswith('interrupt_time') and m == '-d':
                continue    # it needs the speed switch
            add('blargg', n + ' ' + m, blargg, r, m)
    for r in files('mooneye-test-suite/build'):
        n = os.path.relpath(r, os.path.join(top, 'mooneye-test-suite/build'))
        if n.startswith(('utils', 'manual-only', 'madness')):
            continue
        for m in models(r, os.path.join(top, 'mooneye-test-suite', n[:-3] + '.s')):
            add('mooneye', n + ' ' + m, by_registers, r, m)
    for r in files('SameSuite'):
        n = os.path.relpath(r, os.path.join(top, 'SameSuite'))
        if not n.startswith('sgb'):
            add('samesuite', n, by_registers, r, '-c')
    for r in files('GBMicrotest/bin'):
        add('micro', os.path.basename(r), micro, r, '-d')
    for r in files('mealybug-tearoom-tests/roms'):
        n = os.path.basename(r)[:-3]
        for m, folders in (('-d', ('DMG-blob', 'DMG-CPU B')), ('-c', ('CPU CGB D', 'CPU CGB C'))):
            w = [w for w in (os.path.join(top, 'mealybug-tearoom-tests/expected', x, n + '.png') for x in folders)
                 if os.path.exists(w)]
            if w:
                add('mealybug', n + ' ' + m, picture, r, m, w[0])
    for d in sorted({os.path.dirname(x) for x in glob.glob(os.path.join(top, 'gbc-hw-tests/**/real_gb*.sav'), recursive=True)}):
        r = glob.glob(d + '/*.gbc') + glob.glob(d + '/*.gb')
        n = os.path.relpath(d, os.path.join(top, 'gbc-hw-tests'))
        for m, names in (('-d', 'real_gb.sav'), ('-c', 'real_gbc*.sav')):
            w = sorted(glob.glob(os.path.join(d, names)))
            if r and w:
                add('hwtests', n + ' ' + m, recorded, r[0], m, w)
    for r in files('age-test-roms/build'):
        n = os.path.relpath(r, os.path.join(top, 'age-test-roms/build'))[:-3]
        w = glob.glob(os.path.join(top, 'age-test-roms/src', n + '-*.png'))
        w = [(x, re.fullmatch(r'-(dmg|cgb|ncm)([A-E]+)', x[x.index(n) + len(n):-4])) for x in w]
        w = [(x, m) for x, m in w if m]
        for x, m in w:      # it makes a picture
            if m.group(1) == 'dmg' or 'E' in m.group(2):
                m = '-d' if m.group(1) == 'dmg' else '-c'
                add('age', n + ' ' + m, picture, r, m, x)
        for m in [] if w else age_models(os.path.basename(n)):
            add('age', n + ' ' + m, by_registers, r, m)
    for n, m, rom, want in (('dmg-acid2', '-d', 'dmg-acid2.gb', 'reference-dmg.png'),
                            ('dmg-acid2', '-c', 'dmg-acid2.gb', 'reference-cgb.png'),
                            ('cgb-acid2', '-c', 'cgb-acid2.gbc', 'reference.png'),
                            ('cgb-acid-hell', '-c', 'cgb-acid-hell.gbc', 'reference.png')):
        r = [x for x in (os.path.join(top, n, rom), os.path.join(top, n, 'build', rom)) if os.path.exists(x)]
        if r:
            add('acid', n + ' ' + m, picture, r[0], m, os.path.join(top, n, 'img', want))
        else:
            print(n + ': not there, left out')
    jobs = [j for j in jobs if not only or only in j[1]]
    sums, bad = {}, set()
    with ThreadPoolExecutor(int(os.environ.get('JOBS', os.cpu_count()))) as pool:
        for (suite, name, _, _), (ok, text) in zip(jobs, pool.map(lambda j: j[2](exe, *j[3]), jobs)):
            s = sums.setdefault(suite, [0, 0])
            s[1] += 1
            s[0] += ok
            if not ok:
                bad.add(name)
                if loud:
                    print('WRONG %-70s %s' % (name, text))
    for s, (right, all_) in sums.items():
        print('%-10s %4d of %4d right' % (s, right, all_))
    if known is None:
        return bool(bad)
    here = {j[1] for j in jobs}
    for n in sorted(bad - known):
        print('NEW: ' + n)
    for n in sorted((known & here) - bad):
        print('right now, take it out of the list: ' + n)
    return bool(bad - known or (known & here) - bad)


if __name__ == '__main__':
    sys.exit(main())
