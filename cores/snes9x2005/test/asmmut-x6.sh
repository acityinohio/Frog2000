#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/asmmut-x6.sh [MUTANT...]
#   Second independent verifier mutation set for the asm 65816 core
#   (cpu_gen_asm.c, -DCPU_GEN_ASM); none overlaps gen_65816.py's --mut /
#   --asm-mut list or test/asmmut-verify.sh.  Each mutant is a text edit of
#   the GENERATED source/cpu_gen_asm.c of a 0004-patched tree, applied with
#   EXTRA_PATCHES:
#     xbaz      XBA: _Zero stored from the stale (pre-swap) AL register
#               (models a register-cache / CSE bug of the back end)
#     sbcdec16  SBC #imm (M0) decimal: 2nd digit's borrow into the 3rd dropped
#     nmiwai    gen_asm_full(): NMI out of WAI no longer steps PC past WAI
#     idlenoapu BNE shutdown (idle-loop) path: SPC700 catch-up idle skipped
#     bnecyc    BNE non-CPU_TRACE dispatch tail: next opcode's MemSpeed not
#               added (code only the hash gate runs)
#     sa1wb     STA dp (M0) fast write hitting an SA-1 WaitByte address:
#               SA-1 restarted but the deadline not forced (the main loop
#               notices SA1.Executing late); not in the default list, run
#               with LOCK_RX/FROG2000_OUT pointing at test/sa1lock.py ROMs
#     sa1wball  the same in every fast write path.  The handlers share four such
#               paths now, so sa1wb finds no path of its own: run sa1wball
#   Trace mutants: VARIANT x6m-<m> (0003 + 0004 + 0017 + mutant, -DCPU_TRACE
#   -DCPU_GEN_ASM); BOTH gates are run and reported separately:
#   test/cpugen.sh ASM=1 (-s 1) and test/lockstep.sh REF (default
#   snes9x2005-x6ref) vs x6m-<m> over LOCK_FRAMES (300) on LOCK_RX.
#   bnecyc: VARIANT x6m-bnecyc (0001-0004, 0017 + mutant, -DGSU_ASM -DCPU_GEN_ASM),
#   frogbench hashes (1200 frames) on HASH_RX ROMs vs GOOD (snes9x2005-x6asm).
#   A mutant is KILLED when any gate fails.  Output $OUT/snes/v6/mut/.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
[ $# -ge 1 ] || set -- xbaz sbcdec16 nmiwai idlenoapu bnecyc
M=$OUT/snes/v6/mut; mkdir -p "$M"
LOCK_FRAMES=${LOCK_FRAMES:-300}; LOCK_RX=${LOCK_RX:-^(homebrew|gsu/gsu_alu|pl/CPUTest/CPU)/}
HASH_RX=${HASH_RX:-^(homebrew|gsu/gsu_alu |pl/CPUTest/CPU/)}
REF=${REF:-snes9x2005-x6ref}; GOOD=${GOOD:-snes9x2005-x6asm}
REV=b60356971fc9caae02cd0853676dced886a08be7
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
def sub_after(s, anchor, old, new, stop=None):
    i = s.index(anchor)
    j = s.index(old, i)
    if stop is not None:
        assert j < s.index(stop, i + 1), (m, 'old text not inside the block')
    return s[:j] + new + s[j + len(old):]
if m == 'xbaz':
    s = sub_after(s, '"GA_OpEB:\\n"', '"\tsb\t$t2, 25($s6)\\n"', '"\tsb\t$t1, 25($s6)\\n"', '".LOpEB_disp:')
elif m == 'sbcdec16':
    blk = s[s.index('"GA_OpE9M0:\\n"'):]
    uc = blk[blk.index('bnez\t$t4, .Luc') + len('bnez\t$t4, '):].split('\\n')[0]
    i = s.index('"' + uc + ':\\n"')
    # first "$t8 - 1" of the cold area: digit 2 > 9 -> digit 3 borrow
    k = s.index('"\taddiu\t$t1, $t8, -1\\n"', i)
    s = s[:k] + '"\taddiu\t$t1, $t8, 0\\n"' + s[k + len('"\taddiu\t$t1, $t8, -1\\n"'):]
elif m == 'nmiwai':
    i = s.index('int gen_asm_full(int first)')
    old = '            if (CPU.WaitingForInterrupt)\n            {\n               CPU.WaitingForInterrupt = false;\n               CPU.PC++;\n            }\n            S9xOpcode_NMI();'
    j = s.index(old, i)
    s = s[:j] + old.replace('               CPU.PC++;\n', '') + s[j + len(old):]
elif m == 'idlenoapu':
    blk = s[s.index('"GA_OpD0:\\n"'):]
    uc = blk[blk.index('bnez\t$t3, .Luc') + len('bnez\t$t3, '):].split('\\n')[0]
    i = s.index('"' + uc + ':\\n"')
    j = s.index('"\tbeqz\t$t4, .Lie', i)
    e = s.index('\\n"', j)
    lab = s[j + len('"\tbeqz\t$t4, '):e]
    assert s.index('gen_asm_apu_idle', i) > j
    s = s[:j] + '"\tb\t' + lab + s[e:]
elif m == 'sa1wb':
    i = s.index('"GA_Op85M0:\\n"')
    wb = s[i:]
    lab = wb[wb.index('bnez\t$t5, .Lwb') + len('bnez\t$t5, '):].split('\\n')[0]
    j = s.index('"' + lab + ':\\n"')
    k = s.index('"\tsw\t$zero, 52($t9)\\n"', j) + len('"\tsw\t$zero, 52($t9)\\n"\n')
    e = s.index('"\tb\t', k)
    tail = s[k:e]
    assert tail.count('\n') == 6 and 'lui\t$at, 49152' in tail, tail
    s = s[:k] + s[e:].replace('"\tsubu\t$s1, $s1, $at\\n"', '"\tnop\\n"', 1)
elif m == 'sa1wball':
    import re
    rx = re.compile(r'("\tsw\t\$zero, 52\(\$t9\)\\n"\n)'
                    r'"\tlw\t\$t9, %got\(gen_asm\)\(\$gp\)\\n"\n"\tlw\t\$at, 0\(\$t9\)\\n"\n'
                    r'"\taddu\t\$s1, \$s1, \$at\\n"\n"\tlui\t\$at, 49152\\n"\n"\tsw\t\$at, 0\(\$t9\)\\n"\n'
                    r'"\tsw\t\$at, 4\(\$t9\)\\n"\n("\tb\t[^"]*"\n)"\tsubu\t\$s1, \$s1, \$at\\n"\n')
    s, n = rx.subn(lambda mo: mo.group(1) + mo.group(2) + '"\tnop\\n"\n', s)
    assert n >= 4, n
    print('sa1wball: %d sites' % n, file=sys.stderr)
elif m == 'bnecyc':
    i = s.index('"GA_OpD0:\\n"')
    a = s.index('#else\n', i)
    b = s.index('#endif\n', a)
    old = '"\taddu\t$s1, $s1, $s4\\n"'
    j = s.index(old, a)
    assert j < b
    s = s[:j] + '"\taddu\t$s1, $s1, $zero\\n"' + s[j + len(old):]
else:
    raise SystemExit('unknown mutant ' + m)
open(dst, 'w').write(s)
PY
	(cd "$M" && diff -u a/source/cpu_gen_asm.c b/source/cpu_gen_asm.c > "$2") || true
	[ -s "$2" ] || { echo "$1: empty mutation" >&2; exit 1; }
}
R=$M/results.txt; : >> "$R"
surv=0
for m in "$@"; do
	P=$M/x6m-$m.patch; mkpatch "$m" "$P"
	echo "$m: $(grep -c '^[-+][^-+]' "$P") changed lines" >&2
	[ "${DRY:-0}" = 1 ] && continue
	if [ "$m" = bnecyc ]; then
		VARIANT=x6m-$m PATCHES="0001 0002 0003 0004 0017" EXTRA_PATCHES="$P" DEFS="-DGSU_ASM -DCPU_GEN_ASM" \
			sh "$HERE/build.sh" > "$M/x6m-$m.build.log" 2>&1 || { echo "$m: BUILD FAILED" | tee -a "$R"; surv=1; continue; }
		nd=0; nt=0; : > "$M/x6m-$m.hashdiff"
		grep -E "^[^ ]*($HASH_RX)" "$OUT/snes/roms.list" > "$M/hash.list"
		while read -r key rom; do
			nt=$((nt + 1))
			a=$("$QEMU" -cpu 24Kc "$OUT/bench/qemu/frogbench-$GOOD" "$rom" --warmup=0 --frames=1200 2>/dev/null | grep '^hash=' || echo FAIL)
			b=$("$QEMU" -cpu 24Kc "$OUT/bench/qemu/frogbench-snes9x2005-x6m-$m" "$rom" --warmup=0 --frames=1200 2>/dev/null | grep '^hash=' || echo FAIL)
			[ "$a" = "$b" ] || { nd=$((nd + 1)); echo "  $key: $a | $b" >> "$M/x6m-$m.hashdiff"; }
		done < "$M/hash.list"
		if [ $nd -gt 0 ]; then echo "$m: KILLED by hashes ($nd of $nt ROMs differ)" | tee -a "$R"
		else echo "$m: SURVIVED hashes ($nt ROMs)" | tee -a "$R"; surv=1; fi
		continue
	fi
	VARIANT=x6m-$m PATCHES="0003 0004 0017" EXTRA_PATCHES="$P" DEFS="-DCPU_TRACE -DCPU_GEN_ASM" \
		sh "$HERE/build.sh" > "$M/x6m-$m.build.log" 2>&1 || { echo "$m: BUILD FAILED" | tee -a "$R"; surv=1; continue; }
	if ASM=1 sh "$HERE/test/cpugen.sh" x6m-$m > "$M/x6m-$m.cpugen.log" 2>&1; then c="cpugen PASS"
	else c="cpugen FAIL: $(grep -E 'differing|DIFF|FAIL|signal' "$M/x6m-$m.cpugen.log" | head -1 | cut -c1-160)"; fi
	if sh "$HERE/test/lockstep.sh" "$REF" snes9x2005-x6m-$m "$LOCK_FRAMES" "$LOCK_RX" > "$M/x6m-$m.lockstep.log" 2>&1; then l="lockstep PASS"
	else l="lockstep FAIL: $(grep -c -v ' PASS ' "$OUT/snes/lockstep/$REF--snes9x2005-x6m-$m/summary.txt") ROMs differ, first: $(grep -v ' PASS ' "$OUT/snes/lockstep/$REF--snes9x2005-x6m-$m/summary.txt" | head -1 | cut -c1-200)"; fi
	case "$c$l" in *FAIL*) echo "$m: KILLED [$c] [$l]" | tee -a "$R" ;; *) echo "$m: SURVIVED [$c] [$l]" | tee -a "$R"; surv=1 ;; esac
done
exit $surv
