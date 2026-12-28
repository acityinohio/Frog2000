#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""jobs.py SCENES.tsv FREE RUNLIST > jobs.tsv: the jobs table of ../retrain/env.sh for the free scenes (state + the rest of the pad
script, moved to the frame the state is from) and RUNLIST for scenes.sh ("KEY FILE FRAMES PAD").
jobs.py --sheet FREE: all pictures of FREE/st in one, FREE/scenes.png."""
import glob, os, sys
if sys.argv[1] == '--sheet':
    from PIL import Image, ImageDraw
    d = sys.argv[2]; s = sorted(glob.glob(d + '/st/*.ppm')); sh = Image.new('RGB', (9 * 170, (len(s) + 8) // 9 * 162), (30, 30, 30))
    dr = ImageDraw.Draw(sh)
    for i, p in enumerate(s):
        x, y = i % 9 * 170, i // 9 * 162
        sh.paste(Image.open(p).resize((166, 145)), (x, y)); dr.text((x, y + 146), os.path.basename(p)[:-4], fill=(255, 255, 0)); os.remove(p)
    sh.save(d + '/scenes.png'); sys.exit()
DEFAULT = 'START:240:6:240,A:30:4:150,B:30:4:150,RIGHT:360:180:360'
scenes, free, runs = sys.argv[1:4]
with open(runs, 'w') as r:
    for l in open(scenes):
        if l[0] in '#=\n': continue
        k, f, n, pad = l.rstrip('\n').split('\t')[:4]; n = int(n); pad = DEFAULT if pad == 'default' else pad
        r.write('%s %s %d %s\n' % (k, f, n, pad)); rest = []
        for t in pad.split(','):
            if t == '-': continue
            b, per, on, ph = (t + ':0').split(':')[:4]; per, on, ph = int(per), int(on), int(ph)
            ph = ph - n if ph >= n else (per - (n - ph) % per) % per        # the next press after the state
            if ph < 600: rest.append('%s:%d:%d:%d' % (b, per, on, ph))
        a = '--frog2000 --state=%s/st/%s.sta' % (free, k) + (' --pad=' + ','.join(rest) if rest else '')
        print(k, '-', '-', free + '/' + f, 10, 300, a, k, sep='\t')
