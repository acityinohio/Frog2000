#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""orderprof.py: glue between qemu profiles and tools/mkorder.py.

mkorder.py (tools/) turns frogbench --profile sample buckets into an ld
--section-ordering-file.  On the device those come from SIGPROF sampling;
here the profile is exact: executed guest instructions per translated block
(tools/plugins/liballblocks.so), which is the fetch density the I-cache sees.

  orderprof.py syms UNITS SYMS PATS
      UNITS: tools/layout/mapunits.py output of the qemu link map ("ADDR SIZE
      SECTION FILE").  Writes SYMS in mkorder.py's format ("ADDR SIZE t NAME",
      one entry per movable input section) and PATS (NAME -> ld pattern).
      Core sections .text.X are named X (mkorder.py emits *(.text.X)); other
      core or libc/libgcc sections get a token @N whose pattern names the
      archive member.  frogbench.o, libfrog and nommu_new are left out: the
      player has its own frontend objects, so only the core and the C
      runtime are ordered.  Every GSU (gsu_run) and 65816 handler (GA_*,
      inside .text.gen_asm_run) address falls inside its section's entry,
      so handler samples count towards the section that holds them.
  orderprof.py prof SYMS KEY WEIGHT BLOCKS0 BLOCKSN
      Prints one mkorder.py job: per-section instructions of run N minus
      run 0 (ROM load and warm-up excluded) as "prof-raw ADDR COUNT", with
      "profile hz=1 samples=T", T = total / WEIGHT, so the job counts
      WEIGHT times in mkorder.py's sum of per-job shares.
  orderprof.py post PATS < mkorder.out > ORDER
      Replaces the @N tokens with their patterns."""
import bisect, re, sys

def units_syms(units, syms_out, pats_out):
    so, po = open(syms_out, 'w'), open(pats_out, 'w')
    n = 0
    for line in open(units):
        a, s, sec, f = line.split(None, 3)
        f = f.strip()
        m = re.match(r'(.*/)?([^/()]+\.a)\((.+)\)$', f)
        arch, mem = (m.group(2), m.group(3)) if m else (None, f.split('/')[-1])
        if arch is None or arch.startswith('libfrog') or mem in ('frogbench.o', 'nommu_new.o'):
            continue
        core = arch.startswith('snes9x2005')
        if core and sec.startswith('.text.'):
            name = sec[len('.text.'):]
        else:
            n += 1
            name = '@%d' % n
            pat = ('*:%s(%s)' % (mem, sec)) if core else ('*%s:%s(%s)' % (arch, mem, sec))
            po.write('%s %s\n' % (name, pat))
        so.write('%s %s t %s\n' % (a, s, name))

def prof(syms, key, weight, b0, bn):
    addr, size = [], []
    for line in open(syms):
        a, s = line.split()[:2]
        addr.append(int(a, 16)); size.append(int(s, 16))
    def load(path):
        c, total = {}, 0
        for line in open(path, errors='replace'):
            if not line.startswith('0x'):
                continue
            p = [x.strip() for x in line.split(',')]
            pc, ins = int(p[0], 16), int(p[2]) * int(p[3])
            total += ins
            i = bisect.bisect_right(addr, pc) - 1
            if i >= 0 and pc < addr[i] + size[i]:
                c[i] = c.get(i, 0) + ins
        return c, total
    c0, t0 = load(b0)
    cn, tn = load(bn)
    total = tn - t0
    if total <= 0:
        sys.exit('%s: empty profile' % key)
    print('## job %s weight=%s insns=%d' % (key, weight, total))
    print('profile hz=1 samples=%d outside_text=0' % max(1, int(total / float(weight))))
    for i in sorted(cn):
        d = cn[i] - c0.get(i, 0)
        if d > 0:
            print('prof-raw %08x %d' % (addr[i], d))

def post(pats):
    p = dict(l.split(None, 1) for l in open(pats))
    for line in sys.stdin:
        m = re.match(r'(\s*)\*\(\.text\.(@\d+)\)(.*)$', line.rstrip('\n'))
        if m:
            line = '%s%s%s\n' % (m.group(1), p[m.group(2)].strip(), m.group(3))
        sys.stdout.write(line)

if __name__ == '__main__':
    cmd = sys.argv[1]
    if cmd == 'syms': units_syms(*sys.argv[2:5])
    elif cmd == 'prof': prof(*sys.argv[2:7])
    elif cmd == 'post': post(sys.argv[2])
    else: sys.exit(__doc__)
