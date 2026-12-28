#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/asmmut-verify.sh [MUTANT...]
#   Independent mutation checks of the asm 65816 core (verifier's set, not
#   the generator's own --asm-mut list).  Each mutant edits the GENERATED
#   source/cpu_gen_asm.c of a 0004-patched tree (python string edit, turned
#   into an EXTRA_PATCHES patch), so it also covers code the generator
#   cannot mutate itself (the C glue, the non-trace dispatch tails):
#     adcbcd   ADC #imm (M1) decimal: high-digit adjust threshold 9 -> 10
#     mvncyc   MVN (X0): CPU.Cycles += MemSpeedx2 + 6 instead of + 12
#     e1push   PHA (E1): the "SH = 1" store after the push is dropped
#     apudl    gen_sync(): the APU deadline is ignored (dl = evdl)
#     ndisp    non-CPU_TRACE dispatch tails: the CPU.PCAtOpcodeStart store
#              is dropped (code the trace build, the lockstep and the cpugen
#              harness never run; only the hash gate can see it)
#   Trace mutants (all but ndisp): VARIANT vm-<m> (0003 + 0004 + 0017 + mutant,
#   -DCPU_TRACE -DCPU_GEN_ASM), then test/cpugen.sh ASM=1 (-s 1), then, if
#   it survives, test/lockstep.sh vf-ref vs vm-<m> over LOCK_FRAMES (300)
#   on LOCK_RX (homebrew, gsu_alu, CPUTest/CPU).
#   ndisp: VARIANT vm-ndisp (0001-0004, 0017 + mutant, -DGSU_ASM -DCPU_GEN_ASM),
#   frogbench hashes on HASH_RX ROMs (default homebrew + CPUTest/CPU +
#   gsu_alu, 1200 frames) compared with those of snes9x2005-vf-asm.
#   DRY=1 only writes the mutant patches.
#   Output: $OUT/snes/verify/mut/; one KILLED/SURVIVED line per mutant.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
[ $# -ge 1 ] || set -- adcbcd mvncyc e1push apudl ndisp
M=$OUT/snes/verify/mut; mkdir -p "$M"
LOCK_FRAMES=${LOCK_FRAMES:-300}; LOCK_RX=${LOCK_RX:-^(homebrew|gsu/gsu_alu|pl/CPUTest/CPU)/}
HASH_RX=${HASH_RX:-^(homebrew|gsu/gsu_alu |pl/CPUTest/CPU/)}
REF=${REF:-snes9x2005-vf-ref}; GOOD=${GOOD:-snes9x2005-vf-asm}
REV=b60356971fc9caae02cd0853676dced886a08be7
# pristine generated file
P0=$M/pristine; rm -rf "$P0"; mkdir -p "$P0"
git -C "$DEPS/snes9x2005" archive --format=tar "$REV" | tar -x -C "$P0"
for p in "$FRONT"/patches/snes9x2005/*.patch "$HERE"/patches/0004-*.patch; do patch -s -d "$P0" -p1 < "$p"; done
mkpatch() { # MUTANT OUT.patch
	rm -rf "$M/a" "$M/b"; mkdir -p "$M/a/source" "$M/b/source"
	cp "$P0/source/cpu_gen_asm.c" "$M/a/source/"
	python3 -I - "$1" "$P0/source/cpu_gen_asm.c" "$M/b/source/cpu_gen_asm.c" <<'PY'
import sys
m, src, dst = sys.argv[1:4]
s = open(src).read()
def in_block(s, start, old, new, nth=1):
    i = s.index(start)
    j = i
    for _ in range(nth):
        j = s.index(old, j + (1 if j != i else 0))
    return s[:j] + new + s[j + len(old):]
if m == 'adcbcd':
    lab = s[s.index('"GA_Op69M1:\\n"'):]
    uc = lab[lab.index('bnez\t$t4, .Luc') + len('bnez\t$t4, '):].split('\\n')[0]
    s = in_block(s, '"' + uc + ':\\n"', '"\taddiu\t$t1, $zero, 9\\n"', '"\taddiu\t$t1, $zero, 10\\n"', 2)
elif m == 'mvncyc':
    s = in_block(s, '"GA_Op54X0:\\n"', '"\taddiu\t$t1, $t1, 12\\n"', '"\taddiu\t$t1, $t1, 6\\n"')
elif m == 'e1push':
    s = in_block(s, '"GA_Op48E1:\\n"', '"\tsb\t$t2, 17($s6)\\n"', '')
elif m == 'apudl':
    i = s.index('static void gen_sync(void)')
    old = '   if (IAPU.APUExecuting && APU.Cycles < d)\n      d = APU.Cycles;\n'
    j = s.index(old, i)
    s = s[:j] + s[j + len(old):]
elif m == 'ndisp':
    out, intr, n = [], False, 0
    for line in s.split('\n'):
        if line == '#else':
            intr = True
        elif line == '#endif':
            intr = False
        if intr and line == '"\tsw\t$s0, 20($s7)\\n"':
            n += 1
            continue
        out.append(line)
    assert n > 100, n   # 139 tails since the round-4 0004 regeneration (was > 400)
    s = '\n'.join(out)
else:
    raise SystemExit('unknown mutant ' + m)
open(dst, 'w').write(s)
PY
	(cd "$M" && diff -u a/source/cpu_gen_asm.c b/source/cpu_gen_asm.c > "$2") || true
	[ -s "$2" ] || { echo "$1: empty mutation" >&2; exit 1; }
}
R=$M/results.txt; : > "$R"
surv=0
for m in "$@"; do
	P=$M/vm-$m.patch; mkpatch "$m" "$P"
	echo "$m: $(grep -c '^[-+][^-+]' "$P") changed lines" >&2
	[ "${DRY:-0}" = 1 ] && continue
	if [ "$m" = ndisp ]; then
		VARIANT=vm-$m PATCHES="0001 0002 0003 0004 0017" EXTRA_PATCHES="$P" DEFS="-DGSU_ASM -DCPU_GEN_ASM" \
			sh "$HERE/build.sh" > "$M/vm-$m.build.log" 2>&1 || { echo "$m: BUILD FAILED" | tee -a "$R"; surv=1; continue; }
		nd=0; nt=0
		grep -E "^[^ ]*($HASH_RX)" "$OUT/snes/roms.list" > "$M/hash.list"
		while read -r key rom; do
			nt=$((nt + 1))
			a=$("$QEMU" -cpu 24Kc "$OUT/bench/qemu/frogbench-$GOOD" "$rom" --warmup=0 --frames=1200 2>/dev/null | grep '^hash=' || echo FAIL)
			b=$("$QEMU" -cpu 24Kc "$OUT/bench/qemu/frogbench-snes9x2005-vm-$m" "$rom" --warmup=0 --frames=1200 2>/dev/null | grep '^hash=' || echo FAIL)
			[ "$a" = "$b" ] || { nd=$((nd + 1)); echo "  $key: $a | $b" >> "$M/vm-$m.hashdiff"; }
		done < "$M/hash.list"
		if [ $nd -gt 0 ]; then echo "$m: KILLED by hashes ($nd of $nt ROMs differ)" | tee -a "$R"
		else echo "$m: SURVIVED hashes ($nt ROMs)" | tee -a "$R"; surv=1; fi
		continue
	fi
	VARIANT=vm-$m PATCHES="0003 0004 0017" EXTRA_PATCHES="$P" DEFS="-DCPU_TRACE -DCPU_GEN_ASM" \
		sh "$HERE/build.sh" > "$M/vm-$m.build.log" 2>&1 || { echo "$m: BUILD FAILED" | tee -a "$R"; surv=1; continue; }
	if ASM=1 sh "$HERE/test/cpugen.sh" vm-$m > "$M/vm-$m.cpugen.log" 2>&1; then
		if sh "$HERE/test/lockstep.sh" "$REF" snes9x2005-vm-$m "$LOCK_FRAMES" "$LOCK_RX" > "$M/vm-$m.lockstep.log" 2>&1; then
			echo "$m: SURVIVED (cpugen and lockstep pass)" | tee -a "$R"; surv=1
		else
			echo "$m: KILLED by lockstep: $(grep -v PASS "$OUT/snes/lockstep/$REF--snes9x2005-vm-$m/summary.txt" | head -1)" | tee -a "$R"
		fi
	else
		echo "$m: KILLED by cpugen: $(grep -E 'differing|DIFF|FAIL|signal' "$M/vm-$m.cpugen.log" | head -2 | tr '\n' ' ')" | tee -a "$R"
	fi
done
exit $surv
