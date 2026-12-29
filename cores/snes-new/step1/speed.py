#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""speed.py RECORDS PROGRAMS [OUT]: builds the test pieces, checks them and times them (issue 37, step 1).

RECORDS   the folder with SCENE.rec and costs.tsv (the costs of the present core for the same frames)
PROGRAMS  the folder with the free programs: bash cores/snes9x2005/layout/free/fetch.sh gets them
OUT       where to build, build/snes-step1 if not given

Needs the toolchain (tools/fetch.sh) and qemu with plugins (tools/pr-qemu.sh).  All times are from the
model in docs/hardware.md; none is from a console.
"""
import collections, concurrent.futures, os, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(HERE + '/../../..')
QEMU = os.environ.get('QEMU_PREFIX', TOP + '/build/in/qemu-pr/inst')
CROSS = os.environ.get('CROSS_COMPILE', TOP + '/build/in/toolchain/mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-')
FLAGS = ('-O2 -EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC -fomit-frame-pointer '
         '-fno-strict-aliasing').split()
SCENES = {'furry-m7': 'furryrpg.sfc', 'nwarp-title': 'nwarpdaisakusen.smc', 'saf-title': 'saf.smc', 'bucket': 'bucket.smc',
          'jet-fly': 'jetpilotrising.sfc', 'bb-text': 'smalltext.sfc', 'hilda-forest': 'hilda.sfc',
          'quest-play': 'questformoney.sfc', 'sbg-room': 'superbossgaiden.sfc', 'nd-math': 'SNES_12.sfc',
          'kannagi': 'kannagi.smc', 'bb-water': 'colourmath.sfc', 'furry-area': 'furryrpg.sfc'}
NO_WORK = ('bb-text', 'nd-math', 'bb-water')    # these do next to nothing but wait
NO_PICTURE = ('bb-text', 'saf-title')           # 512 points wide, which the painter cannot do; switched off


def run(cmd, **k):
    return subprocess.run(cmd, check=True, capture_output=True, text=True, **k).stdout


def ms(c):
    return (1.65 * c[0] + 171 * c[1] + 108 * c[2] + 41 * c[3] + 141 * c[4]) / 918000


def ms_old(c):      # costs.tsv was counted with the rule of before issue 84: a store brings its line into the cache
    return (1.71 * c[0] + 137.2 * c[1] + 181 * c[2] + 63.7 * c[3]) / 918000


def build(out):
    os.makedirs(out, exist_ok=True)
    with open(out + '/cpu65816.S', 'w') as f:
        subprocess.run([sys.executable, HERE + '/gen65816.py', out + '/cpu65816.h'], check=True, stdout=f)
    for p, asm in (('play', out + '/cpu65816.S'), ('fuzz', out + '/cpu65816.S'), ('paint', HERE + '/painter_asm.S')):
        run([CROSS + 'gcc', *FLAGS, '-I' + out, '-I' + HERE, '-static', '-no-pie', '-o', f'{out}/{p}', f'{HERE}/{p}.c', asm])
        syms = run([CROSS + 'nm', '-n', f'{out}/{p}'])
        end = re.search(r'^(\w+) \w _end$', syms, re.M)[1]          # the loop is copied to behind the program
        with open(f'{out}/{p}.syms', 'w') as f:
            f.write(syms + f'{end} t the_65816_loop\n')
    glib = run(['pkg-config', '--cflags', '--libs', 'glib-2.0']).split()
    for src in (TOP + '/tools/pr-cost.c', HERE + '/cost-by-function.c'):
        run(['gcc', '-O2', '-shared', '-fPIC', f'-I{QEMU}/include', src, '-o', f'{out}/{os.path.basename(src)[:-2]}.so', *glib])


def qemu(out, prog, args, plugin):
    at = re.search(r'^(\w+) \w pr_frame$', open(f'{out}/{prog}.syms').read(), re.M)[1]
    r = subprocess.run(['setarch', '-R', QEMU + '/bin/qemu-mipsel', '-cpu', '24Kc', '-plugin', plugin.format(at=at, syms=f'{out}/{prog}.syms'),
                        '-d', 'plugin', f'{out}/{prog}', *args], capture_output=True, text=True)
    return r.stdout + r.stderr


def main():
    rec, roms = sys.argv[1:3]
    out = os.path.abspath(sys.argv[3]) if len(sys.argv) > 3 else TOP + '/build/snes-step1'
    build(out)
    old = collections.defaultdict(lambda: [0] * 4)
    for l in open(rec + '/costs.tsv').read().split('\n')[1:]:
        f = l.split('\t')
        for i in range(4 if len(f) > 7 else 0):
            old[f[0], f[1], f[3]][i] += int(f[4 + i]) / 10

    def cpu(s):
        return qemu(out, 'play', [f'{roms}/{SCENES[s]}', f'{rec}/{s}.rec', 'asm', 'cold'], out + '/cost-by-function.so,odd=1,frame={at},syms={syms}')

    def paint(s, cold):
        return qemu(out, 'paint', [f'{rec}/{s}.rec'] + cold, out + '/pr-cost.so,skip=0,n=20,frame={at}')

    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        c = {s: pool.submit(cpu, s) for s in SCENES}
        p = {(s, cold): pool.submit(paint, s, ['cold'] * cold) for s in SCENES if s not in NO_PICTURE for cold in (0, 1)}

    print('65816, ms a frame, both caches empty at the start of each frame. The new loop runs every waiting loop.')
    print('%-13s %8s %7s %7s | %8s %6s | %8s %6s  %s' % ('scene', 'insns', 'new', 'reads', 'shipped', '', 'no skip', '', 'the record'))
    tot = [0] * 3
    for s in SCENES:
        t = c[s].result()
        new, feed = [0] * 5, [0] * 5
        for m in re.finditer(r'^P (\S+) +[\d.]+ ms +(\d+) insns +(\d+) code +(\d+) load +(\d+) store +(\d+) back$', t, re.M):
            if m[1] in ('bcmp', 'memcmp'):          # the comparison at the end of the record
                continue
            to = feed if re.match(r'io_|c_rd|c_wr', m[1]) else new
            for i in range(5):
                to[i] += int(m[i + 2])
        a, b = (ms_old(old[s, k, 'processor']) for k in ('as shipped', 'waiting loops run'))
        print('%-13s %8d %7.2f %7.2f | %8.2f x%-5.1f| %8.2f x%-5.1f  %s' % (s, new[0], ms(new), ms(feed), a, a / ms(new), b, b / ms(new),
              'equal' if len(re.findall(r'ends as the record', t)) == 2 else 'NOT EQUAL'))
        if s not in NO_WORK:
            tot = [x + y for x, y in zip(tot, (ms(new), a, b))]
    print('sum of the ten that do some work: new %.2f, shipped %.2f (x%.2f), no skip %.2f (x%.2f)\n' % (tot[0], tot[1], tot[1] / tot[0], tot[2], tot[2] / tot[0]))

    print('picture, ms a frame: caches warm, worst frame, caches empty at the start; the present core as shipped')
    print('%-13s %8s %6s %6s %6s %6s %6s | %7s         %s' % ('scene', 'insns', 'code', 'data', 'warm', 'worst', 'empty', 'present', 'points that differ, ten frames'))
    tot = [0] * 3
    for s in SCENES:
        if s in NO_PICTURE:
            continue
        r = []
        for cold in (0, 1):
            t = p[s, cold].result()
            f = [[int(x) for x in m.split()] for m in re.findall(r'^F (.*)$', t, re.M)][0::2]
            f = [(x[1], *x[4:]) for x in f]
            r.append(([sum(x) / len(f) for x in zip(*f)], max(map(ms, f)), re.findall(r': (\d+) pixels differ', t)[-1]))
        a = ms_old(old[s, 'as shipped', 'picture'])
        m = r[0][0]
        print('%-13s %8d %6d %6d %6.2f %6.2f %6.2f | %7.2f x%-5.1f  %s' % (s, m[0], m[1], m[2] + m[3], ms(m), r[0][1], ms(r[1][0]), a, a / ms(m), r[0][2]))
        tot = [x + y for x, y in zip(tot, (ms(m), ms(r[1][0]), a))]
    print('sum: warm %.1f, empty %.1f, present %.1f (x%.2f, x%.2f)' % (*tot, tot[2] / tot[0], tot[2] / tot[1]))


main()
