#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""console.py: the test pieces on a console, beside what the model says (issue 37, before step 3).

    console.py card RECORDS PROGRAMS CARD       puts programs, scenes and the list into CARD/bench
    console.py compare RECORDS PROGRAMS RESULTS prints measured and modelled times, scene by scene

RECORDS and PROGRAMS as for speed.py.  RESULTS is the file that the benchmark wrote on the card.  The model
(docs/hardware.md, loads and stores apart) counts the same objects, linked for qemu-mipsel.
The card holds memory of games: it is for the person who tries it, not for the repository.
"""
import concurrent.futures, os, re, shutil, subprocess, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(HERE + '/../../..')
QEMU = os.environ.get('QEMU_PREFIX', TOP + '/build/in/qemu-pr/inst')
OUT = TOP + '/build/snes-step1/console'
NM = TOP + '/build/in/toolchain/mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-nm'
SCENES = {'furry-m7': 'furryrpg.sfc', 'nwarp-title': 'nwarpdaisakusen.smc', 'bucket': 'bucket.smc', 'jet-fly': 'jetpilotrising.sfc',
          'hilda-forest': 'hilda.sfc', 'quest-play': 'questformoney.sfc', 'sbg-room': 'superbossgaiden.sfc', 'nd-math': 'SNES_12.sfc',
          'kannagi': 'kannagi.smc', 'bb-water': 'colourmath.sfc', 'furry-area': 'furryrpg.sfc', 'saf-title': 'saf.smc'}
JOBS = [('65816', s) for s in SCENES if s not in ('nd-math', 'bb-water')] + [('picture', s) for s in SCENES if s != 'saf-title']
LINE = re.compile(r'^step1 piece=(\S+) pass=(\d+) caches=(\w+) first=(\d+) step=(\d+) ns=(\S+)$', re.M)


def ms(c):
    return (1.71 * c[0] + 137.2 * c[1] + 181 * c[2] + 63.7 * c[3]) / 918000


def card(rec, roms, to):
    subprocess.run(['sh', HERE + '/console.sh'], check=True)
    for d in ('bin', 'step1'):
        os.makedirs(f'{to}/bench/{d}', exist_ok=True)
    for p in ('65816', 'picture', 'cache'):
        shutil.copy(f'{OUT}/snes-step1-{p}', f'{to}/bench/bin/')
    for s, rom in SCENES.items():
        shutil.copy(f'{rec}/{s}.rec', f'{to}/bench/step1/')
        shutil.copy(f'{roms}/{rom}', f'{to}/bench/step1/')
    with open(to + '/bench/New-core.fbench', 'w') as f:
        f.write('# Speed test of the design for a new Super NES core. No button is needed.\n#!timeout=120\n')
        for p, s in JOBS:
            f.write(f'snes-step1-{p} ' + (f'step1/{SCENES[s]} /mnt/sd/bench/step1/{s}.rec\n' if p == '65816' else f'step1/{s}.rec\n'))
        f.write('snes-step1-cache step1/bucket.smc\n')


def model(job, rec, roms):
    """-> the program's output, and what lies between two calls of pr_frame, from the first call on"""
    p, s = job
    at = re.search(r'^(\w+) \w pr_frame$', subprocess.run([NM, f'{OUT}/obj/{p}'], check=True, capture_output=True, text=True).stdout, re.M)[1]
    r = subprocess.run(['setarch', '-R', QEMU + '/bin/qemu-mipsel', '-cpu', '24Kc', '-plugin', f'{OUT}/pr-cost.so,skip=0,n=200,frame={at}', '-d', 'plugin',
                        f'{OUT}/obj/{p}'] + ([f'{roms}/{SCENES[s]}'] if p == '65816' else []) + [f'{rec}/{s}.rec'], capture_output=True, text=True)
    t = r.stdout + r.stderr
    f = {}
    for m in re.findall(r'^F (.*)$', t, re.M):
        x = [int(v) for v in m.split()]
        f[x[0]] = (x[1], x[4], x[5], x[6])
    return t, f


def passes(text):
    return [(m[3], [int(v) / 1e6 for v in m[6].split(',')], int(m[4]), int(m[5])) for m in LINE.finditer(text)]


def ends(text):      # what each pass found when it compared the end with the record; must be the same on both
    return re.findall(r'^again, by the assembly: .*|\d+ pixels differ$', text, re.M)


def compare(rec, roms, results):
    glib = subprocess.run(['pkg-config', '--cflags', '--libs', 'glib-2.0'], check=True, capture_output=True, text=True).stdout.split()
    subprocess.run(['gcc', '-O2', '-shared', '-fPIC', f'-I{QEMU}/include', TOP + '/tools/pr-cost.c', '-o', OUT + '/pr-cost.so', *glib], check=True)
    found = {}
    for part in re.split(r'^(?=## job \d)', open(results, errors='replace').read(), flags=re.M):
        if passes(part):
            p = LINE.search(part)[1]
            s = re.search(r'step1/([\w-]+)\.rec', part)
            if s:
                found[p, s[1]] = part
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        models = dict(zip(found, pool.map(lambda j: model(j, rec, roms), found)))
    print('ms a frame: MEASURED on the console, MODEL for the same objects; mean of ten frames, of the fastest pass')
    print('%-8s %-13s | %8s %6s %6s | %8s %6s %6s | %8s %6s | %s' % ('piece', 'scene', 'empty', 'model', '', 'warm', 'model', '', 'worst', 'model', 'result'))
    total, bad = {}, 0
    for job in JOBS:
        if job not in found:
            print('%-8s %-13s   no result' % job)
            bad += 1
            continue
        text, cost = models[job]
        got, want = passes(found[job]), passes(text)
        row = {}
        for kind in ('empty', 'warm'):
            # the first pass with warm caches also unpacks every tile and fetches memory: it is not used
            a = min((g[1] for k, g in enumerate(got) if g[0] == kind and k), key=sum)
            g = [w for k, w in enumerate(want) if w[0] == kind and k][0]
            b = [ms(cost[g[2] + k * g[3]]) for k in range(len(a))]
            row[kind] = sum(a) / len(a), sum(b) / len(b), max(a), max(b)
            t = total.setdefault((job[0], kind), [0, 0])
            t[0] += row[kind][0]
            t[1] += row[kind][1]
        same = ends(found[job]) == ends(text) and len(got) == 6
        bad += not same
        e, w = row['empty'], row['warm']
        print('%-8s %-13s | %8.2f %6.2f %+5.0f%% | %8.2f %6.2f %+5.0f%% | %8.2f %6.2f | %s' % (*job, e[0], e[1], 100 * (e[0] / e[1] - 1), w[0], w[1],
              100 * (w[0] / w[1] - 1), e[2], e[3], 'same as on a computer' if same else 'NOT THE SAME'))
    for p in ('65816', 'picture'):
        if (p, 'empty') in total:
            e, w = total[p, 'empty'], total[p, 'warm']
            print('%-8s %-13s | %8.2f %6.2f %+5.0f%% | %8.2f %6.2f %+5.0f%% |' % (p, 'sum', *e, 100 * (e[0] / e[1] - 1), *w, 100 * (w[0] / w[1] - 1)))
    text = open(results, errors='replace').read()
    for name, crc in sorted(set(re.findall(r'^step1 file=(\S+) bytes=\d+ crc=(\w+)', text, re.M))):
        n = os.path.basename(name)
        good = zlib.crc32(open((rec if n.endswith('.rec') else roms) + '/' + n, 'rb').read())
        if int(crc, 16) != good:
            print(f'{n}: read wrong from the card, crc {crc}, should be {good:08x}')
            bad += 1
    for l in re.findall(r'^step1 (?:wrong pass=0|cache) .*', text, re.M):
        if 'cache' in l or not re.search('jet-fly|quest-play', text[:text.index(l)].rsplit('## job', 1)[-1]):     # known to differ
            print(l)
    return bad != 0


sys.exit({'card': card, 'compare': compare}[sys.argv[1]](*sys.argv[2:5]))
