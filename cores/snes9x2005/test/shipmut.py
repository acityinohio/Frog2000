#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""shipmut.py IN OUT: the mutant ship_b0 of test/asmmut.sh, a copy of cpu_gen_asm.c in which the prefetch in the
shipped (not CPU_TRACE) dispatch tail of $B0 reads one byte too far."""
import sys
s = open(sys.argv[1]).read(); i = s.index('"GA_B0:'); j = s.index('"GA_', i + 5); t = s[i:j]
assert t.count('lbu\t$t0, 0($s0)') == 1
open(sys.argv[2], 'w').write(s[:i] + t.replace('lbu\t$t0, 0($s0)', 'lbu\t$t0, 1($s0)') + s[j:])
