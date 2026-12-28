#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""install.py NAME "how": make build NAME's plan the default: lay/NAME.order -> layout/snes9x2005.order (its header comment kept
up to the line "   Trained:", then HOW), GEN_ASM_PAD and FROGOS_SA1_POST in build.sh, and the plan itself -> layout/retrain/plan/,
where the next retrain starts."""
import os, re, shutil, sys, textwrap
L = os.environ['RT'] + '/lay/'; C = os.environ['C'] + '/'; n, how = sys.argv[1:3]
pad, post = (open(L + n + x).read().strip() for x in ('.pad', '.post'))
p = C + 'layout/snes9x2005.order'; old = open(p).read(); head, body = old.split('*/', 1)
head = re.sub(r'(?s)\n   Trained:.*', '', head).rstrip()
txt = 'Trained: ' + how + '  Belongs to -DGEN_ASM_PAD=%s -DFROGOS_SA1_POST=%s and gen/place65816.txt.' % (pad, post)
new = head + '\n' + textwrap.fill(txt, 112, initial_indent='   ', subsequent_indent='   ') + ' */\n' + open(L + n + '.order').read()
open(p, 'w').write(new)
p = C + 'build.sh'; s = open(p).read()
i = s.index('\nFROG2000_DEFS='); j = s.index('\n', i + 1); d = s[i:j]
d = re.sub(r'GEN_ASM_PAD=\d+', 'GEN_ASM_PAD=' + pad, d); d = re.sub(r'FROGOS_SA1_POST=\d+', 'FROGOS_SA1_POST=' + post, d)
open(p, 'w').write(s[:i] + d + s[j:])
shutil.copy(L + 'units-sp.txt', C + 'layout/retrain/plan/units-sp.txt'); shutil.copy(L + n + '.off', C + 'layout/retrain/plan/plan.off')
print('installed: GEN_ASM_PAD=%s FROGOS_SA1_POST=%s' % (pad, post))
