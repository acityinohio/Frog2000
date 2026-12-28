#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""spcmut.py list | info NAME | make NAME TREE OUT.patch

Mutants of the SPC700 catch-up (patch 0007, -DSPC_CATCHUP, and its
generated-core side in 0004) for test/spcmut.sh.  Each mutant is a text
replacement in one source file of a patched tree; `make` writes it as a
patch (applied with build.sh EXTRA_PATCHES on top of the base series).
`info` prints "BASE KIND": BASE names the build the mutant goes on (ta:
asm core, tc: cpuexec.c loops, tg: C twin, dg: non-trace asm build with
test/spcdigest.patch); KIND is lockstep (trace build, checked by
test/lockstep.sh against the lockstep reference, which records the SPC700
state at every port access) or digest (non-trace build, checked by the
SPC700 state digests at every port access and frame end, and the
frame/audio hashes, against test/spcdigest.sh's dg-ref table).
"""
import difflib
import sys

ASM_REC = '"\tsw\t$s1, 0($ra)\\n"\n"\taddiu\t$ra, $ra, 4\\n"\n'

# name: (base, kind, file, old, new, count)   count 0 = every occurrence,
# 1 = the only one, 'LABEL' = the first after the asm label LABEL
MUTS = {
    # 0007: drop a sync point (keep the port trace record)
    'port_wr': ('ta', 'lockstep', 'source/ppu.c',
                '         SPC_PORT(Address);\n         Memory.FillRAM [Address] = Byte;',
                '         SPC_TRACE_PORT(Address);\n         Memory.FillRAM [Address] = Byte;', 1),
    'port_rd': ('ta', 'lockstep', 'source/ppu.c',
                '         SPC_PORT(Address);\n         IAPU.APUExecuting = Settings.APUEnabled;',
                '         SPC_TRACE_PORT(Address);\n         IAPU.APUExecuting = Settings.APUEnabled;', 1),
    'hblank': ('ta', 'lockstep', 'source/cpuexec.c',
               '      SPC_SYNC();\n      CPU.Cycles -= Settings.H_Max;',
               '      CPU.Cycles -= Settings.H_Max;', 0),
    'dma': ('ta', 'lockstep', 'source/dma.c',
            '   SPC_SYNC();\n   IAPU.APUExecuting = Settings.APUEnabled;',
            '   IAPU.APUExecuting = Settings.APUEnabled;', 1),
    'idle': ('tc', 'lockstep', 'source/cpuops.c', 'SPC_SYNC();\n', '\n', 0),
    # 0007: the replay
    'clear': ('ta', 'lockstep', 'source/spc_catchup.c',
              '      t = spc_add(ring[lo], bias);\n', '      t = spc_add(ring[n - 1], bias);\n', 1),
    'lt': ('ta', 'lockstep', 'source/spc_catchup.c',
           '   while (APU.Cycles <= t)\n   {', '   while (APU.Cycles < t)\n   {', 1),
    'early': ('ta', 'lockstep', 'source/spc_catchup.h',
              'IAPU.APUExecuting && APU.Cycles <= (int32_t)', 'IAPU.APUExecuting && APU.Cycles < (int32_t)', 1),
    'bias': ('ta', 'lockstep', 'source/spc_catchup.h',
             '   if (bias != spc_rb)\n   {\n      spc_sync();\n', '   if (bias != spc_rb)\n   {\n', 1),
    'topb': ('ta', 'lockstep', 'source/spc_catchup.h',
             '*spc_p_++ = (int32_t) ((uint32_t) CPU.Cycles - (uint32_t) spc_rb);',
             '*spc_p_++ = (int32_t) CPU.Cycles;', 1),
    # generated cores
    'g_idle': ('tg', 'lockstep', 'source/cpu_gen.c',
               '   spc_sync();\n   if (!IAPU.APUExecuting)\n      return;',
               '   if (!IAPU.APUExecuting)\n      return;', 1),
    'a_idle': ('ta', 'lockstep', 'source/cpu_gen_asm.c',
               '   spc_sync();\n   if (!IAPU.APUExecuting)\n      return;',
               '   if (!IAPU.APUExecuting)\n      return;', 1),
    'a_fetch': ('ta', 'lockstep', 'source/cpu_gen_asm.c',
                '".Lga_fetch:\\n"\n' + ASM_REC, '".Lga_fetch:\\n"\n', 1),
    'a_sync': ('ta', 'lockstep', 'source/cpu_gen_asm.c',
               '   spc_set_bias((int32_t) gen_asm.dl);\n', '\n', 1),
    # the non-trace inline dispatch tail of BNE (only the non-trace build
    # runs these tails; checked by the SPC700 state digests of
    # test/spcdigest.patch): the next target is often the port read of a
    # polling loop, the last target before a sync.  (The same mutant on
    # DEX, whose next instruction is mostly a short branch, survives and is
    # equivalent in practice: a missing target t[k] only changes where the
    # replay stops after an SPC700 stop when t[k+1] - t[k-1] is longer than
    # the stopping SPC700 branch, 4 SPC700 cycles = 84 master cycles at
    # the default IAPU.OneCycle.)
    'a_tail2': ('dg', 'digest', 'source/cpu_gen_asm.c',
                '"\tsw\t$s0, 20($s7)\\n"\n#ifdef SPC_CATCHUP\n' + ASM_REC + '#endif\n',
                '"\tsw\t$s0, 20($s7)\\n"\n#ifdef SPC_CATCHUP\n#endif\n', 'GA_OpD0'),
}


def make(name, tree, out):
    base, kind, f, old, new, count = MUTS[name]
    path = tree + '/' + f
    src = open(path).read()
    n = src.count(old)
    if n == 0 or (count == 1 and n != 1):
        sys.exit('spcmut.py: %s: %d matches in %s' % (name, n, path))
    if isinstance(count, str):
        # the first occurrence after the label named by count
        i = src.index('"%s:\\n"' % count)
        j = src.index(old, i)
        mut = src[:j] + new + src[j + len(old):]
    else:
        mut = src.replace(old, new)
    d = difflib.unified_diff(src.splitlines(True), mut.splitlines(True), 'a/' + f, 'b/' + f)
    open(out, 'w').write('spcmut %s\n\n' % name + ''.join(d))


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
