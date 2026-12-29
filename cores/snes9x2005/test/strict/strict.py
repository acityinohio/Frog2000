# SPDX-License-Identifier: MIT
"""strict.py DIR [-v] [REGEX] | DIR mut [NAME...]: the part of strict.sh that makes the programs, runs them and judges."""
import concurrent.futures
import fnmatch
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(HERE + '/../../../..')
T = 'cores/snes9x2005/test/'
QEMU, BENCH, FRAMES, JOBS = os.environ['QEMU'], os.environ['BENCH'], os.environ['FRAMES'], int(os.environ['JOBS'])
# RAM that nobody has written, and picture registers: worth a look, but no rule
NOTES = {'n1', 'n2', 'n5'}


def stop(why):
    print(why, file=sys.stderr, flush=True)
    os._exit(2)


def programs():
    """name: script and arguments; '@' is the file to write, a script that ends in '/' writes to the current directory"""
    p = {}

    def add(name, script, *args):
        p[name] = (script if '/' in script else T + script, *(str(a) for a in args))

    def variants(name, vs, seeds=(None,), script=None, extra=()):
        for s in seeds:
            for v in vs:
                add('%s-%sv%d' % (name, '' if s is None else 's%d' % s, v), script or name + '.py', '@', *([] if s is None else [s]), '--variant', v, *extra)
    # the programs of genroms.sh
    for s in range(1, 5): add('cputorture-s%d' % s, 'cputorture.py', '@', '--seed', s)
    for s in range(1, 9): add('fuzz-%d' % s, 'fuzzrom.py', s, '@')
    add('rtotest', 'rtotest.py', '@')
    variants('sa1lock', range(4)); variants('dmaedge', range(3)); variants('spcsync', [*range(8), *range(16, 24)])
    variants('spcfuzz', range(4), range(1, 7)); variants('spcfuzz', (4, 5), range(1, 4))
    for k in ('dsp1state', 'gsustate', 'gsuslice', 'gsuprefix', 'gsustale', 'spckeyon'): add(k, 'mkstaterom.py', k, '@')
    add('sramexec', 'mksramexec.py', '@'); add('speedhack', 'speedhack.py', '@')
    variants('flushdefer', range(6)); variants('fixedcolour', range(5)); variants('opttest', range(4)); variants('winseg', range(3))
    variants('vramdma', range(4)); variants('waitloop', range(23))
    # the programs of the other tests
    variants('hdmaport', range(6)); variants('softreset', range(9)); variants('sa1idle', range(4))
    for s in (1, 5): add('ppufuzz-%d' % s, 'ppufuzz.py', s, '@')
    add('sramtop', 'sramtop.py', '@')
    for s in (1, 2, 3): add('waitfuzz-%d' % s, 'waitfuzz.py', '@', s)
    for s in range(1, 9): add('ppumix-%d' % s, 's3/ppumix.py', '@', '--seed', s, *(['--full'] if s > 4 else []))
    for s in (1, 2, 3):
        for x in ((), ('--over',)): add('journal-%d%s' % (s, ''.join(x)[1:]), 'journal/journal.py', '@', '--seed', s, *x)
        for x in ((), ('--irq',)): add('hdmafx-%d%s' % (s, ''.join(x)[1:]), 'journal/hdmafx.py', '@', '--seed', s, *x)
    for k in ('hvb', 'apu', 'vram', 'ram'): add('ioloop-' + k, 'ioloop.py', k, '@')
    for k in ('edge', 'high', 'wrap', 'ramcode', 'top', 'alu', 'span', 'fill', 'memo', 'thrash', 'cheat'): add('jit-' + k, 'gsujitrom.py', k, '@')
    add('jit-cheat2', 'gsujitrom.py', 'cheat', '@', '--seed', 2)
    for k, seeds in (('fuzz', range(1, 7)), ('budget', range(2, 8)), ('rand', (33, 34))):
        for s in seeds: add('jit-%s-%d' % (k, s), 'gsujitrom.py', k, '@', '--seed', s)
    for k in ('field', 'cave', 'battle', 'run', 'sa1', 'sa1b', 'race', 'poly', 'spin'):
        for s in (1, 2): add('scene-%s-%d' % (k, s), 'scene/scene.py', k, '@', '--seed', s)
    for k in ('gsu_alu', 'gsu_plot'): add(k, 'cores/snes9x2005/gen/gsu/roms/mkrom.py')
    add('sramrom', 'test/qemu/sramrom.py', '@')
    return {n: (T + a[0] if a[0].startswith(('s3/', 'journal/', 'scene/')) else a[0], *a[1:]) for n, a in p.items()}


def run(root, name, args, d):
    """makes the program from the generators under root and runs it: {rule: [lines]}"""
    d = os.path.join(d, name); os.makedirs(d)
    rom = os.path.join(d, name + '.sfc')
    g = subprocess.run([sys.executable, '-B', '-I', os.path.join(root, args[0]), *(rom if a == '@' else a for a in args[1:])], cwd=d, capture_output=True, text=True)
    if g.returncode or not os.path.exists(rom):
        stop('strict: %s: the generator failed\n%s' % (name, g.stderr[-500:]))
    try:
        r = subprocess.run([QEMU, '-cpu', '24Kc', BENCH, rom, '--warmup=0', '--frames=' + FRAMES], cwd=d, capture_output=True, text=True, errors='replace', timeout=600)
    except subprocess.TimeoutExpired:
        stop('strict: %s does not end' % name)
    shutil.rmtree(d)
    rows = [x.split('\t')[1:] for x in r.stderr.splitlines() if x.startswith('strict\t')]
    if not rows or rows[-1][0] != 'end':
        stop('strict: %s: no report (exit %d)\n%s' % (name, r.returncode, r.stderr[-500:]))
    out = {}
    for x in rows[:-1]:
        out.setdefault(x[0], []).append('%s %s at %s, address %s, %s times, first in frame.line %s: %s' % tuple(x))
    return out


def allowed():
    rows, rules = [], {}
    for x in open(HERE + '/strict.txt'):
        x = x.split('#')[0].split()
        if x and x[0] == 'rule':
            rules[x[1]] = ' '.join(x[2:])
        elif x:
            rows.append((x[0], set(x[1:])))
    return rows, rules


key = lambda r: (r[0].islower(), r[0], int(r[1:]))
say = lambda s: ' '.join(sorted(s, key=key)) or 'none'


def check(d, args):
    verbose = '-v' in args
    rx = ([a for a in args if a != '-v'] or ['.'])[0]
    rows, rules = allowed()
    todo = {n: a for n, a in programs().items() if re.search(rx, n)}
    if not todo:
        stop('strict: no program matches ' + rx)
    with concurrent.futures.ThreadPoolExecutor(JOBS) as ex:
        got = dict(zip(todo, ex.map(lambda n: run(ROOT, n, todo[n], d), todo)))
    bad, clean, seen = 0, 0, {}
    for n, g in got.items():
        broken = set(g) - NOTES
        if broken - set(rules):
            stop('strict: a rule that strict.txt does not name: ' + say(broken - set(rules)))
        line = next((r for r in rows if fnmatch.fnmatchcase(n, r[0])), None)
        ok = line[1] if line else set()
        if line:
            seen.setdefault(line[0], [ok, set(), 0])
            seen[line[0]][1] |= broken; seen[line[0]][2] += 1
        else:
            clean += not broken
        if broken - ok:
            bad += 1
            print('BAD  %-18s breaks %s' % (n, say(broken - ok)))
        elif verbose:
            print('ok   %-18s %s' % (n, say(set(g))))
        if broken - ok or verbose:
            for r in sorted(g, key=key):
                for x in g[r] if verbose else [y for y in g[r][:3] if r in broken - ok]: print('       ' + x)
    for pat, (want, have, count) in seen.items():
        total = sum(fnmatch.fnmatchcase(n, pat) for n in programs())
        if want - have and count == total:
            bad += 1
            print('BAD  %-18s no longer breaks %s: change strict.txt' % (pat, say(want - have)))
        else:
            print('own  %-18s %2d programs, %s' % (pat, count, say(have)))
    print('strict: %d programs, %d keep to the descriptions, %d only for this core, %d bad' % (len(got), clean, sum(x[2] for x in seen.values()), bad))
    return 1 if bad else 0


# name: rule, program, generator (from cores/snes9x2005/test/), what stands there once or so many times, what comes instead
C, M, J, L, SC = 'scene/chips.py', 'mkstaterom.py', 'gsujitrom.py', 'sa1lock.py', 'scene/scene.py'
STORE_RGB = '0x09, 0x20, 0x8D, 0x32, 0x21'
MUTANTS = {
    'wait-in-rom': ('G1', 'scene-spin-1', C, 'jsr $1d00', 'jsr stub', 3),
    'nmi-vector': ('G1', 'scene-poly-1', C, '0x7fea: 0x108', '0x7fea: 0x100'),
    'nmi-rom-kept': ('G1', 'scene-poly-1', C, 'nmi_in: rep #$20\n pha\n sep #$20\n lda #GSU_OFF\n', 'nmi_in: rep #$20\n pha\n sep #$20\n lda.l scmr\n'),
    'hdma-table-rom': ('G1', 'scene-poly-1', SC, "t = '%s-tabs+$%x' % (t, chips.TABS)", 'pass'),
    'ram-read': ('G2', 'scene-spin-1', C, 'stub1: lda $3030', 'stub1: lda.l $700000\n lda $3030'),
    'bank-by-cpu': ('G3', 'gsustate', M, 'a(0x9C, 0x34, 0x30, 0xA9, 0x20', 'a(0x9C, 0x36, 0x30, 0x9C, 0x34, 0x30, 0xA9, 0x20'),
    'busy-register': ('G4', 'scene-spin-1', C, 'stub1: lda $3030', 'stub1: lda $3000\n lda $3030'),
    'no-romb': ('G5', 'scene-poly-1', C, 'g_solid: ibt r0,#^SOLID0     ; its banks and how it plots: nobody else can set them\n romb', 'g_solid: ibt r0,#^SOLID0'),
    'no-ramb': ('G5', 'gsustate', M, 'RAMB0 = [0xA0, 0x00, 0x3E, 0xDF]', 'RAMB0 = [0xA0, 0x00]'),
    'ram-bank': ('G6', 'gsustate', M, 'RAMB0 = [0xA0, 0x00, 0x3E, 0xDF]', 'RAMB0 = [0xA0, 0x02, 0x3E, 0xDF]'),
    'no-nop': ('G7', 'scene-spin-1', C, ' dec r11\n bne @row\n nop\n rpix\n stop\n nop', ' dec r11\n bne @row\n nop\n rpix\n stop\n inc r1'),
    'no-rpix': ('G8', 'scene-spin-1', C, ' dec r11\n bne @row\n nop\n rpix\n', ' dec r11\n bne @row\n nop\n'),
    'stop-after-store': ('G9', 'gsustate', M, 'END = [0x01, 0x01, 0x00, 0x01]', 'END = [0x00, 0x01]'),
    'cache-early': ('G10', 'scene-poly-1', C, ' cache\n lm r14,($1e)', ' lm r14,($1e)\n cache'),
    'cache-kept': ('G11', 'jit-top', J, 'a(0xAD, 0x30, 0x30, 0x29, 0xDE, 0x8D, 0x30, 0x30)', 'a()'),
    'fmult-r4': ('G12', 'scene-poly-1', C, ' from r1\n to r5\n fmult', ' from r1\n to r4\n fmult'),
    'no-r14': ('G13', 'scene-poly-1', C, 'lm r14,($1e)', 'lm r6,($1e)'),
    'fast-twice': ('G15', 'scene-spin-1', C, 'lda #$80                    ; no IRQ at its end', 'lda #$a0'),
    'screen-mode': ('G16', 'scene-poly-1', C, 'nmi_in: rep #$20\n pha\n sep #$20\n lda #GSU_OFF\n', 'nmi_in: rep #$20\n pha\n sep #$20\n lda #0\n'),
    'plot-options': ('g17', 'scene-spin-1', C, ' ramb\n cmode\n lm', ' ramb\n lm'),
    'ram-uncleared': ('n3', 'gsustate', M, 'gsu_on(a, ((0x0000, 0x0400), (0x8000, 0x4000)))', 'gsu_on(a, ((0x0300, 0x0100), (0x8000, 0x4000)))'),
    'rpix-to': ('x1', 'gsuslice', M, '0xE1, 0x3D, 0x4C, 0x29, 0x50,', '0x16, 0x3D, 0x4C, 0x29, 0x50,'),
    'rpix-flag': ('x1', 'scene-spin-1', C, ' dec r11\n bne @row\n nop\n rpix\n stop\n nop', ' dec r11\n rpix\n bne @row\n nop\n stop\n nop'),
    'four-colours': ('x1', 'gsuslice', M, 'GO, GSU_OFF = 0x0300, 0x01', 'GO, GSU_OFF = 0x0300, 0x00'),
    'iram-shut': ('S1', 'scene-sa1-1', C, ' lda #$ff\n sta $2229\n', ''),
    'stack-shut': ('S1', 'scene-sa1-1', C, ' lda #$ff\n sta $222a ', ' ;'),
    'bwram-shut': ('S2', 'scene-sa1-1', C, ' lda #$80\n sta $2226\n', ''),
    'bwram-shut-sa1': ('S2', 'sa1idle-v3', L, 's.e(0xa9, 0x80, 0x8d).w(0x2227)', 's.e(0xa9, 0x00, 0x8d).w(0x2227)'),
    'other-side': ('S3', 'sa1lock-v0', L, "m.lab('sa1_up')", "m.e(0x9c).w(0x2209); m.lab('sa1_up')"),
    'result-early': ('S4', 'sa1lock-v0', L, 's.e(0xea, 0xc2, 0x20, 0xad).w(0x2306)', 's.e(0xad).w(0x2306).e(0xc2, 0x20)'),
    'sa1-work-ram': ('S5', 'sa1lock-v0', L, 's.e(0x85, 0x08) ', 's.e(0x85, 0x08, 0xaf).l(0x7e0300) '),
    'iram-uncleared': ('n4', 'sa1lock-v0', L, 'main_start(m, (0x3000, 0x3002,', 'main_start(m, (0x3000,'),
    'dsp-bank': ('D1', 'dsp1state', M, 'DR = (0x00, 0x80, 0x30)', 'DR = (0x00, 0x80, 0x20)'),
    'dsp-no-wait': ('D2', 'scene-race-1', C, ' pha\n@w: lda.l SR\n bpl @w\n pla\n sta.l DR', ' sta.l DR'),
    'dsp-status-write': ('D3', 'scene-race-1', C, ' pla\n sta.l DR\n', ' pla\n sta.l SR\n sta.l DR\n'),
    'vram-now': ('P1', 'dsp1state', M, STORE_RGB, '0x09, 0x20, 0x8D, 0x18, 0x21'),
    'oam-now': ('P2', 'dsp1state', M, STORE_RGB, '0x09, 0x20, 0x8D, 0x04, 0x21'),
    'cgram-now': ('P3', 'dsp1state', M, STORE_RGB, '0x09, 0x20, 0x8D, 0x22, 0x21'),
    'dma-long': ('P4', 'scene-poly-1', C, ' stx $4304\n lda #$1000\n', ' stx $4304\n lda #$2000\n'),
    'pads-early': ('J1', 'sa1lock-v0', L, 'm.e(0xad).w(0x4210) ', 'm.e(0xad).w(0x4218) '),
}


def mutant(name, d):
    rule, prog, f, old, new, *n = MUTANTS[name]
    root = os.path.join(d, 'm-' + name)
    shutil.copytree(os.path.join(ROOT, T), os.path.join(root, T), ignore=lambda p, names: [x for x in names if not (x.endswith('.py') or os.path.isdir(os.path.join(p, x)))])
    f = os.path.join(root, T, f); t = open(f).read()
    if t.count(old) != (n or [1])[0]:
        stop('strict: mutant %s: its place is there %d times' % (name, t.count(old)))
    open(f, 'w').write(t.replace(old, new))
    g = run(root, prog, programs()[prog], root)
    return rule, prog, set(g) - NOTES


def mutants(d, names):
    names = names or list(MUTANTS)
    with concurrent.futures.ThreadPoolExecutor(JOBS) as ex:
        res = list(ex.map(lambda n: mutant(n, d), names))
    rc = 0
    for n, (rule, prog, got) in zip(names, res):
        rc |= rule not in got
        print('MUT %-16s %-13s %s %s (reported: %s)' % (n, prog, rule, 'KILLED' if rule in got else 'SURVIVED', say(got)))
    print('strict: %d mutants, %d survived' % (len(names), sum(r not in g for r, _, g in res)))
    return rc


if __name__ == '__main__':
    d, args = sys.argv[1], sys.argv[2:]
    sys.exit(mutants(d, args[1:]) if args[:1] == ['mut'] else check(d, args))
