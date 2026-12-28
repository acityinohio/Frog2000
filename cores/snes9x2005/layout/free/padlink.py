#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""padlink.py ORDER OUTDIR: the device player with $OUT/cores/snes9x2005.a in the order of the file ORDER, padded until the core's start, the
C library's memset and the core's data have the cache phase of test/layout/snes9x2005.ref -> OUTDIR/frog2000-snes9x2005{,.debug}.
Goes by single symbols, so functions may have moved or changed size (test/pad-player.sh compares every symbol: it is for a core whose
reference exists; `test/layout-player.sh -w OUTDIR/frog2000-snes9x2005.debug` writes the new one from this link).  About ten links.
Environment: FROG2000, OUT, X (tool prefix), as env.sh sets them: padlink.sh runs this."""
import os, shutil, subprocess, sys
order, D = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]); X, OUT, F = os.environ['X'], os.environ['OUT'], os.environ['FROG2000']
W = D + '/pad'; os.makedirs(W, exist_ok=True); A = OUT + '/cores/snes9x2005'
ref = {'memset': int(os.environ.get('MEMSET', 6208))}
for l in open(F + '/test/layout/snes9x2005.ref'):
    p = l.split()
    if len(p) >= 5 and p[2] in ('FUNC', 'OBJECT'): ref.setdefault(p[-1], int(p[0], 16))
def syms(f):
    r = {}
    for l in subprocess.run([X + 'nm', f], capture_output=True, text=True, check=True).stdout.split('\n'):
        p = l.split()
        if len(p) == 3: r.setdefault(p[2], int(p[0], 16))
    return r
# pad section, flags, kind, the symbol behind it (in the order of the image: a pad moves everything after it)
# .data goes by its first object: a later one that is aligned to 16 bytes would let those before it slip by 4 to 12
PADS = [('.text.frogpad0', 'ax', 'progbits', 'gen_asm_run'), ('.text.frogpad1', 'ax', 'progbits', 'st_ref.part.0'), ('.text.frogpad7', 'ax', 'progbits', 'memset'),
        ('.rodata.frogpad', 'a', 'progbits', 'snes_lut.0'), ('.data.rel.ro.frogpad', 'aw', 'progbits', 'S9xDSPStateVars'), ('.data.frogpad', 'aw', 'progbits', 'audio_low_pass_range'),
        ('.sbss.frogpad', 'aw', 'nobits', 'S9xColsBright'), ('.bss.frogpad', 'aw', 'nobits', 'st_dsp')]
size = [0] * len(PADS)
def pad(name, which):
    with open(W + '/' + name + '.S', 'w') as f:
        for i in which:
            s, fl, kind, _ = PADS[i]
            f.write('.section %s,"%s",@%s\n.globl frogpad%d\nfrogpad%d:\n' % (s, fl, kind, i, i) + ('\t.space %d\n' % size[i] if size[i] else ''))
    subprocess.run([X + 'gcc', '-c', '-march=mips32', '-mabi=32', '-msoft-float', '-mabicalls', '-fPIC', W + '/' + name + '.S', '-o', W + '/' + name + '.o'], check=True)
with open(W + '/core.order', 'w') as f:
    for l in open(order):
        f.write(l)
        if l.startswith('.text') and '{' in l: f.write('  *(.text.frogpad0)\n')
shutil.copy(A + '.info', W + '/core.info')
open(W + '/core.a', 'w').write('EXTERN(%s) INPUT(%s/pad.o %s.a %s/pad2.o)\n' % (' '.join('frogpad%d' % i for i in range(len(PADS))), W, A, W))
for n in range(1, 25):
    pad('pad', [i for i in range(len(PADS)) if i != 2]); pad('pad2', [2])
    r = subprocess.run(['nice', '-n', '19', 'sh', './build.sh', 'snes9x2005', W + '/core.a'], cwd=F + '/player', capture_output=True, text=True,
                       env=dict(os.environ, PLAYER_DEVICE_ONLY='1', PLAYER_OUT=D, ORDER_FILE=W + '/core.order'))
    if r.returncode: sys.exit('padlink.py: the player does not link:\n' + (r.stdout + r.stderr)[-1500:])
    at = syms(D + '/frog2000-snes9x2005.debug'); off = [(ref[s] - at[s]) % 8192 for _, _, _, s in PADS]
    bad = [i for i, d in enumerate(off) if d]
    if not bad: print('padlink.py: in place after %d links: %s/frog2000-snes9x2005' % (n, D)); break
    size[bad[0]] = (size[bad[0]] + off[bad[0]]) % 8192
else: sys.exit('padlink.py: not in place: %s' % [(PADS[i][3], off[i]) for i in bad])
