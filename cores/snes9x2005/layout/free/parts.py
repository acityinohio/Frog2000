#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""parts.py: for parts.sh, where a frame of the core goes.
parts.py map LINK.map LINK NM OUT   which part of the core every address belongs to, by object file and function (wparts.c reads it)
parts.py table DIR JOBS.tsv         tables from the runs DIR/KEY/raw: games and demos, their slowest 5 %, our test programs, every scene
Times are the 4-term MODEL of ../retrain/run.sh: (1.71 instructions + 137.2 Imiss + 181 Dload + 63.7 Dstore) / 918000 ms."""
import bisect, os, re, subprocess, sys

PARTS = ['Super FX, translated', '65816', 'end of line, events', 'registers', 'DMA and HDMA', 'SPC700', 'sound mixer', 'Super FX', 'picture: line compositor',
         'picture: tiles decoded', 'picture: sprites set up', 'picture: tile renderer', 'other chips', 'C library', 'frame, benchmark', 'loading']


def part(o, f):
    if o in ('cpu_gen_asm.o', 'cpu_gen.o', 'cpuops.o', 'frogos_wait.o', 'getset.o'): return 1
    if o == 'cpuexec.o': return 1 if 'MainLoop' in f else 2
    if o == 'ppu.o': return 3
    if o == 'gfx.o':
        if f == 'S9xSetupOBJ': return 10
        if f.startswith(('sf_jrn_w', 'sf_jrn_push', 'S9xRegWrite', 'S9xFlush', 'S9xJrnColour', 'frw_old')): return 3
        if f in ('RenderLine', 'S9xStartScreenRefresh', 'S9xEndScreenRefresh'): return 2
        if f in ('DrawBackground', 'RenderScreen', 'DrawOBJS', 'DrawBGMode7Background16', 'DrawBGMode7Background16Add'): return 11
        return 8
    if o in ('m7_span.o', 'clip.o'): return 8
    if o == 'tile.o': return 9 if 'onvert' in f else 11
    if o == 'dma.o': return 4
    if o in ('spc_catchup.o', 'spc_asm.o', 'spc700.o', 'apu.o'): return 5
    if o == 'soundux.o': return 6
    if o in ('gsu_core.o', 'gsu_cg.o', 'fxinst.o', 'fxemu.o', 'frogos_gsujit.o'): return 7
    if o.startswith(('sa1', 'dsp1', 'c4', 'obc1', 'sdd1', 'srtc', 'spc7110', 'seta')): return 12
    if o in ('memmap.o', 'cpu.o', 'cheats.o', 'cheats2.o', 'data.o', 'globals.o'): return 15
    if o == 'libretro.o' or 'frog' in o: return 14
    return 13


def make_map(mapf, link, nm, out):
    secs, last = [], None
    for l in open(mapf):
        m = re.match(r'^ (\.\S+)\s*$', l)
        if m: last = m.group(1); continue
        m = re.match(r'^ (\.\S+)?\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$', l)
        if m:
            s, a, n = m.group(1) or last, int(m.group(2), 16), int(m.group(3), 16)
            o = re.search(r'\(([^)]*)\)$', m.group(4))
            if s and a and n and s.startswith(('.text', '.init', '.fini', '.MIPS.stubs')): secs.append((a, a + n, o.group(1) if o else m.group(4).rsplit('/', 1)[-1]))
        last = None
    secs.sort(); syms = []
    for l in subprocess.run([nm, '-n', '-S', link], capture_output=True, text=True, check=True).stdout.split('\n'):
        p = l.split()
        if len(p) == 4 and p[2] in 'tTwW': syms.append((int(p[0], 16), int(p[0], 16) + int(p[1], 16), p[3]))
    syms.sort(); at = [s[0] for s in syms]
    if not secs or not syms: sys.exit('parts.py: no code in %s or %s' % (mapf, link))
    with open(out, 'w') as f:
        def put(a, b, g):
            if a < b: f.write('%x %x %d\n' % (a, b, g))
        for a, b, o in secs:
            cur = a
            for x, y, n in syms[bisect.bisect_left(at, a):]:
                if x >= b: break
                put(cur, x, part(o, '')); put(max(cur, x), min(b, y), part(o, n)); cur = max(cur, min(b, y))
            put(cur, b, part(o, ''))


def ms(v): return (1.71 * v[0] + 137.2 * v[1] + 181 * v[3] + 63.7 * v[4]) / 918e3
def time(f): return sum(ms(v) for v in f.values())


def table(title, fr):
    n, t = len(fr), {}
    for f in fr:
        for g, v in f.items(): t[g] = [x + y for x, y in zip(t.get(g, [0] * 6), v)]
    t = {g: [x / n for x in v] for g, v in t.items()}; t['all'] = [sum(v[i] for v in t.values()) for i in range(6)]; tot = ms(t['all'])
    s = sorted(map(time, fr))
    print('\n%s: %d frames, mean %.2f ms, 95 %% %.2f, worst %.2f, late %d' % (title, n, tot, s[int(.95 * n)], s[-1], sum(x > 16.64 for x in s)))
    print('| part | ms | share | instructions | code misses | data misses | thousand instructions | code misses | pushed out by another part | loads missed | stores missed |')
    print('|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|--:|')
    for g, v in sorted(t.items(), key=lambda x: -ms(x[1])):
        if ms(v) < .005: continue
        print('| %s | %.2f | %.0f %% | %.2f | %.2f | %.2f | %.0f | %.0f | %.0f | %.0f | %.0f |' % (g if g == 'all' else PARTS[g], ms(v), 100 * ms(v) / tot, 1.71 * v[0] / 918e3,
              137.2 * v[1] / 918e3, (181 * v[3] + 63.7 * v[4]) / 918e3, v[0] / 1e3, v[1], v[2], v[3], v[4]))


def tables(d, jobs):
    sc = {}
    for k in [l.split('\t')[0].strip() for l in open(jobs) if l.strip()]:
        if not os.path.exists('%s/%s/raw' % (d, k)): print('parts.py: no run of ' + k, file=sys.stderr); continue
        fr = {}
        for l in open('%s/%s/raw' % (d, k)):
            if l.startswith('G '): n, g, *v = map(int, l.split()[1:]); fr.setdefault(n, {})[g] = v
        if fr: sc[k] = list(fr.values())
    own = lambda k: k.startswith('g-') or k == 'sa1-speed'
    a = sorted((f for k in sc if not own(k) for f in sc[k]), key=time); b = [f for k in sc if own(k) for f in sc[k]]
    if a: table('Games and demos, %d scenes' % sum(not own(k) for k in sc), a); table('Their slowest 5 %', a[int(.95 * len(a)):])
    if b: table('Test programs, %d' % sum(own(k) for k in sc), b)
    print('\nScene: mean, worst, the dearest parts')
    for k in sorted(sc, key=lambda k: -sum(map(time, sc[k])) / len(sc[k])):
        fr, t = sc[k], {}
        for f in fr:
            for g, v in f.items(): t[g] = t.get(g, 0) + ms(v) / len(fr)
        print('%-13s %5.2f %5.2f  ' % (k, sum(t.values()), max(map(time, fr))) + ', '.join('%s %.2f' % (PARTS[g], x) for g, x in sorted(t.items(), key=lambda x: -x[1])[:4]))


if len(sys.argv) == 6 and sys.argv[1] == 'map': make_map(*sys.argv[2:])
elif len(sys.argv) == 4 and sys.argv[1] == 'table': tables(*sys.argv[2:])
else: sys.exit(__doc__)
