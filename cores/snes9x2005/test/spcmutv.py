#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""spcmutv.py list | info NAME | make NAME TREE OUT.patch

Verifier's extra mutants of the SPC700 catch-up (patch 0007), same
interface and kinds as test/spcmut.py (run with test/spcmutv.sh):
  bsearch_gt  replay after an SPC700 stop ends at the first target > a
              instead of >= a (off by one on an exact cycle tie);
  hblank_late HBlank-end sync moved after the APU cycle rebase and the
              SPC700 timer update (C loops);
  idle_late   CPU idle loops (cpuops.c): sync only inside the
              "if (IAPU.APUExecuting)" test, i.e. on a stale flag (C loops);
  rec_ms      asm core: every ring record is cyc + MemSpeed (the target
              after the opcode fetch instead of before it);
  wr16_one    port writes: sync only on odd port addresses (the second
              byte of a 16-bit write, and ports 1 and 3).
"""
import difflib
import sys

MUTS = {
    'bsearch_gt': ('ta', 'lockstep', 'source/spc_catchup.c',
                   'if (spc_add(ring[mid], bias) >= a)', 'if (spc_add(ring[mid], bias) > a)', 1),
    'hblank_late': ('tc', 'lockstep', 'source/cpuexec.c',
                    '      SPC_SYNC();\n      CPU.Cycles -= Settings.H_Max;\n      if (IAPU.APUExecuting)\n'
                    '         APU.Cycles -= Settings.H_Max;\n      else\n         APU.Cycles = 0;\n',
                    '      CPU.Cycles -= Settings.H_Max;\n      if (IAPU.APUExecuting)\n'
                    '         APU.Cycles -= Settings.H_Max;\n      else\n         APU.Cycles = 0;\n      SPC_SYNC();\n', 0),
    'idle_late': ('tc', 'lockstep', 'source/cpuops.c',
                  'SPC_SYNC();\n', '\n', 0),
    'rec_ms': ('ta', 'lockstep', 'source/cpu_gen_asm.c',
               '"\tsw\t$s1, 0($ra)\\n"\n', '"\taddu\t$t9, $s1, $s4\\n"\n"\tsw\t$t9, 0($ra)\\n"\n', 0),
    'wr16_one': ('ta', 'lockstep', 'source/ppu.c',
                 '         SPC_PORT(Address);\n         Memory.FillRAM [Address] = Byte;',
                 '         if (Address & 1) SPC_SYNC();\n         SPC_TRACE_PORT(Address);\n'
                 '         Memory.FillRAM [Address] = Byte;', 1),
}


def make(name, tree, out):
    base, kind, f, old, new, count = MUTS[name]
    path = tree + '/' + f
    src = open(path).read()
    n = src.count(old)
    if n == 0 or (count == 1 and n != 1):
        sys.exit('spcmutv.py: %s: %d matches in %s' % (name, n, path))
    mut = src.replace(old, new)
    if name == 'idle_late':
        # put the sync inside the APUExecuting test instead
        o = '         if (IAPU.APUExecuting)\n         {\n            ICPU.CPUExecuting = false;'
        o2 = '      if (IAPU.APUExecuting)\n      {\n         ICPU.CPUExecuting = false;'
        o3 = '   if (IAPU.APUExecuting)\n   {\n      ICPU.CPUExecuting = false;'
        k = mut.count(o) + mut.count(o2) + mut.count(o3)
        mut = mut.replace(o, '         if (IAPU.APUExecuting)\n         {\n            SPC_SYNC();\n            ICPU.CPUExecuting = false;')
        mut = mut.replace(o2, '      if (IAPU.APUExecuting)\n      {\n         SPC_SYNC();\n         ICPU.CPUExecuting = false;')
        mut = mut.replace(o3, '   if (IAPU.APUExecuting)\n   {\n      SPC_SYNC();\n      ICPU.CPUExecuting = false;')
        if k != 3:
            sys.exit('spcmutv.py: idle_late: %d idle loops' % k)
    d = difflib.unified_diff(src.splitlines(True), mut.splitlines(True), 'a/' + f, 'b/' + f)
    open(out, 'w').write('spcmutv %s\n\n' % name + ''.join(d))


def main(a):
    if a[:1] == ['list']:
        print(' '.join(MUTS))
    elif a[:1] == ['info'] and len(a) == 2:
        print(MUTS[a[1]][0], MUTS[a[1]][1])
    elif a[:1] == ['make'] and len(a) == 4:
        make(a[1], a[2], a[3])
    else:
        sys.stderr.write(__doc__)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
