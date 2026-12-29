#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""cores/pce_fast/test/core.py: PC Engine cores without a console.

  core.py cost ARCHIVE ROM[:FRAME]...   what a frame costs in the model of docs/hardware.md
  core.py same [--short] OLD NEW ROM... picture, sound, memory and states of two builds

  core.py skip [--short] ARCHIVE ROM...   frames that nobody sees change nothing

ARCHIVE, OLD and NEW are what build.sh makes: build/out/cores/pce_fast.a, pce_fast-base.a ...
cost loads a state of frame FRAME (default 900) and counts 150 frames after 30 more, for 16 places
of the functions in the cache.  same plays 1500 frames with two scripts of random buttons and loads
each state in both; --short is 400 frames with one script.  skip plays once with every
frame drawn and once with some left out: sound, memory, a state and the frames that are drawn are the same.  test/gate.sh
uses both.

It uses tools/pr-speed.py (pr-run.c, pr-cost.c) and needs tools/pr-qemu.sh and one build of a core.
"""
import concurrent.futures
import importlib.util
import os
import shutil
import statistics
import sys

TOP = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
CORE = 'pce_fast'
os.environ['PR_WORK'] = f'{TOP}/build/out/pr-{CORE}-{os.getpid()}'     # ours alone: removed at the end
spec = importlib.util.spec_from_file_location('prspeed', TOP + '/tools/pr-speed.py')
ps = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ps)
ps.CORES[CORE] = ('', (0, 8), '')       # only the buttons matter here: II and I
WARM, N, P = 30, 150, ps.PLACES


def prepare(sides, roms):
    os.makedirs(ps.BOX + '/roms')
    shutil.copy(TOP + '/build/out/cores/lrc.a', ps.WORK + '/lrc.a')
    shutil.copy(ps.QEMU + '/bin/qemu-mipsel', ps.BOX + '/qemu')
    for side, a in sides.items():
        os.makedirs(f'{ps.WORK}/{side}/out/cores')
        shutil.copy(a, ps.archive(CORE, side))
        ps.link(CORE, side)
    for r in roms:
        shutil.copy(r, ps.BOX + '/roms/')


def state(side, name, s, at, *more):
    got = ps.play(side, 'roms/' + name, f'--frames={at + 1}', f'--script={s}', f'--save={at}', *more)
    if ':' in got[0] or not got[2] or not got[2][0]:
        raise ps.Stop(f'{name}: no state at frame {at} ({got[0]})')
    f = f'state-{name}-{at}'
    with open(f'{ps.BOX}/{f}', 'wb') as o:
        o.write(got[2][0])
    return f


def cost(job, frame):
    name, at = job
    s = ps.script(CORE, 'speed', 6000)
    t = ps.count('old', 'roms/' + name, f'--frames={WARM + N}', f'--script={s}', f'--load={state("old", name, s, at)}',
                 options=f'frame={frame:x},skip={WARM},n={N},place=old.place')
    rows = [list(map(int, r.split()[2:])) for r in t.split('\n') if r.startswith('F ')]
    if len(rows) != N:
        raise ps.Stop(f'{name}: {len(rows)} frames counted, {N} wanted')
    ms = sorted(statistics.fmean(ps.cost(r[0], r[3 + k], r[3 + P + k], r[3 + 2 * P + k], r[3 + 3 * P + k], r[1], r[2]) for k in range(P))
                for r in rows)

    def misses(o):
        return statistics.fmean(statistics.fmean(r[3 + o:3 + o + P]) for r in rows)
    return (f'{name + " @" + str(at):24} {statistics.fmean(ms):6.2f} {ms[int(.95 * N)]:6.2f} {ms[-1]:6.2f} '
            f'{statistics.fmean(r[0] for r in rows) / 1e6:7.2f} {misses(0):8.0f} {misses(P):8.0f} {misses(2 * P):8.0f}')


def same(job):
    name, seed, n = job
    s = ps.script(CORE, seed + name, 1500)
    x, y = (ps.play(k, 'roms/' + name, f'--frames={n}', f'--script={s}', f'--save={n * 2 // 3}') for k in ('old', 'new'))
    bad = ps.differ(x, y) or ps.states(x[2], y[2])
    if not bad:
        f = f'{name}-{seed}.state'
        with open(f'{ps.BOX}/{f}', 'wb') as o:
            o.write(x[2][0])
        u, v = (ps.play(k, 'roms/' + name, '--frames=300', f'--script={s}', f'--load={f}') for k in ('old', 'new'))
        bad = ps.differ(u, v)
        bad = bad and 'after a state: ' + bad
    pictures, sounds = (len({getattr(f, k) for f in x[1]}) for k in ('picture', 'sound'))
    return bad, f'{name:32} {len(x[1])} frames, {pictures} pictures, {sounds} sounds: {bad or "same"}'


SKIP = 0x6db4a4c1                       # one and two frames in a row, as the player does at most, and three


def skip(job):
    name, seed, n = job
    s, at = ps.script(CORE, seed + name, 1500), n * 2 // 3 // 32 * 32 + 8      # the state: right after a frame that was left out
    x, y = (ps.play('old', 'roms/' + name, f'--frames={n}', f'--script={s}', f'--save={at}', *more) for more in ((), (f'--skip={SKIP:x}',)))
    left = [k for k in range(1, n) if SKIP >> k % 32 & 1]      # the first is always drawn
    for k in left:                      # these repeat the picture before
        if k < len(y[1]) and y[1][k].picture != y[1][k - 1].picture:
            return True, f'{name:32} frame {k} is drawn'
    here = set(left)
    x = (x[0], [f._replace(picture=b'') if k in here else f for k, f in enumerate(x[1])]) + x[2:]
    y = (y[0], [f._replace(picture=b'') if k in here else f for k, f in enumerate(y[1])]) + y[2:]
    bad = ps.differ(x, y) or ps.states(x[2], y[2])
    return bad, f'{name:32} {len(y[1])} frames, {len(left)} left out: {bad or "same"}'


def main(argv):
    if len(argv) >= 3 and argv[0] == 'cost':
        jobs = [(os.path.basename(r.split(':')[0]), int((r.split(':') + ['900'])[1])) for r in argv[2:]]
        prepare({'old': argv[1]}, {r.split(':')[0] for r in argv[2:]})
        frame = ps.places('old')
        ps.plugin()
        print(f'{"program and frame":24} {"mean":>6} {"95 %":>6} {"worst":>6} {"M insns":>7} {"I misses":>8} {"loads":>8} {"stores":>8}')
        with concurrent.futures.ThreadPoolExecutor(ps.JOBS) as ex:
            for line in ex.map(lambda j: cost(j, frame), jobs):
                print(line, flush=True)
        return 0
    if argv[:1] == ['same'] and len(argv) >= 4 + ('--short' in argv):
        short = '--short' in argv
        argv = [a for a in argv if a != '--short']
        prepare({'old': argv[1], 'new': argv[2]}, argv[3:])
        jobs = [(os.path.basename(r), s, 400 if short else 1500) for r in argv[3:] for s in ('one', 'two')[:1 if short else 2]]
        ok = True
        with concurrent.futures.ThreadPoolExecutor(ps.JOBS) as ex:
            for bad, line in ex.map(same, jobs):
                ok &= not bad
                print(line, flush=True)
        return 0 if ok else 1
    if argv[:1] == ['skip'] and len(argv) >= 3 + ('--short' in argv):
        n = 400 if '--short' in argv else 1500
        argv = [a for a in argv if a != '--short']
        prepare({'old': argv[1]}, argv[2:])
        ok = True
        with concurrent.futures.ThreadPoolExecutor(ps.JOBS) as ex:
            for bad, line in ex.map(skip, [(os.path.basename(r), 'one', n) for r in argv[2:]]):
                ok &= not bad
                print(line, flush=True)
        return 0 if ok else 1
    print(__doc__)
    return 2


if __name__ == '__main__':
    try:
        code = main(sys.argv[1:])
    except ps.Stop as e:
        print('core.py:', e, file=sys.stderr)
        code = 2
    finally:
        shutil.rmtree(ps.WORK, ignore_errors=True)
    sys.exit(code)
