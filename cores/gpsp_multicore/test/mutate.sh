#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/mutate.sh [NAME...]
#   Gate self-test: every test/mutations/*.patch (or the listed names, e.g.
#   m4-nosmcflush) is a deliberate bug; each is built as VARIANT=mut-<name>
#   and gated with test/gate.sh against the recorded baseline.  m*: a bug in
#   the baseline core (frog2k's patches + the mutation, built with DEFS=""
#   so that, like BASELINE=1, no Frog2000 define reaches CFLAGS or
#   $OUT/cores/<name>.flags: gate.sh picks its step 3 from .flags, and with
#   the default FROG2000_DEFS it would route a base-core mutant through the
#   G9/no-splash comparisons, which every such build fails whether or not
#   the mutation does anything; mutate.sh checks the .flags before gating);
#   g3-*, g5-*, g6-*, g8-*, g9-*: a bug
#   in a Frog2000 feature (the Frog2000 series with the default FROG2000_DEFS,
#   which hold -DFROGOS_SMC_BLOCKS (G8) , + the mutation;
#   before that g5/g6/g9 mutants were built without G8; gated
#   splash-aware against gpsp_multicore-base, which needs a test/hashes.sh
#   gpsp_multicore-base run).  The gate must FAIL on
#   every one.  Prints per mutation which gate steps caught it:
#     rows      rows (ROMs, splash-aware) differing from the baseline (step 3)
#     cpus      ROMs whose hc15xx and 24Kc rows differ (step 4)
#     forbid    rows with forbidden opcodes or a "mixup" behind ext, ins (step 5)
#     icoh      rows with new unflushed-code writers (step 6)
#     r2audit   static check (step 7)
#   and exits 0 iff the gate failed on all of them.  The name "control" is
#   a no-op control (the base core built exactly as an m* mutant, with no
#   mutation patch): it must PASS the gate, and is reported as "control ok"
#   (counted like a caught mutation) or "control FAILED"; it runs first
#   when no names are given.  Logs:
#   $OUT/gba/mut/<name>.{build,gate}.log.  PAR mutations at a time
#   (default 2), each gate with JOBS (default 2) parallel runs.  REUSE=1
#   skips the build of a mutation whose archive and frogbench are newer
#   than its patch.  One mutate.sh at a time (lock).
#
#   Mutations (see each patch):
#     m1-cond-gt       ARM condition GT ignores Z (translator bug)
#     m2-rotr          immediate rotates emitted as rotr (R2-only opcode:
#                      a rotate on 24Kc, a shift on the HC15xx)
#     m3-nocacheflush  platform_cache_sync does nothing (no cacheflush
#                      after emitting code; qemu-user would not notice)
#     m4-nosmcflush    the smc_write stub no longer flushes the RAM cache
#     m5-deadseb       a never executed seb in the handler padding
#     m6-nodmaalert    DMA onto translated code no longer raises the SMC
#                      alert, so the RAM cache is not flushed after it
#     m7-noioflush     write_io_epilogue ignores the SMC alert
#     m8-halfflush     only the first half of new ROM-cache code is
#                      cacheflushed
#     g3-palette       the code that turns a colour, with an ext where the
#                      console's processor gives it a wrong register (steps
#                      4 and 5: right on every other processor)
#     g5-noclearram-flush    G5: a full RAM flush keeps them
#     g5-dual-tbit     G5: a BX hit on a Thumb target leaves the T bit clear
#     g5-thumbkey      G5: Thumb blocks cached under the ARM key
#     g6-vrammirror    G6: inline VRAM path subtracts 0x8000 everywhere
#     g6-iwrammask     G6: inline IWRAM path mirrors every 16 KiB
#     g6-nosmc         G6: inline RAM stores skip the SMC tag test
#     g6-sext          G6: inline LDRSH zero-extends
#     g6-noalign       G6: inline EWRAM stores do not align the address
#     g6-fold          G6: folded ARM literals read PC + 4, not PC + 8
#     g8-nocompare     G8: blocks revived without comparing guest bytes
#     g8-lastunit      G8: the last instruction of an ARM block not compared
#     g8-notags        G8: revival sets no code tags
#     g8-tag16         G8: ARM revival tags 16 bits, not the whole word
#     g8-nolimits      G8: revival does not widen the code bounds (the next
#                      flush leaves its tags set)
#     g8-norelink      G8: exits not re-pointed to a retranslated target
#     g8-nosync        G8: re-pointed exits not cacheflushed (qemu-user
#                      runs it right: only the icoh step catches it)
#     g8-noibc         G8: generations keep the indirect-branch cache's RAM
#                      entries
#     g8-cmplo16       G8: ARM revival compares only the low halfword of
#                      each guest word
#     g8-thumbtaglast  G8: Thumb revival does not tag the last unit
#     g8-dirtyfirst    G8: only the first exit re-pointed in a sync window
#                      is cacheflushed (only the icoh step catches it)
#     g8-novbias       G8: kept code counts against the generation's room
#                      (a "cache full" flush where the base has none)
#     g8-physlimit     G8: a generation may use the whole larger cache (no
#                      "cache full" flush where the base has one)
#     g8-norevivesize  G8: revived blocks do not count against the room
#     g8-norevivechk   G8: a revival does not check the room
#     g8-noreclaim     G8: SMC flushes keep any amount of code
#     g8-revivebounds  G8: a revival's "cache full" flush does not widen the
#                      code bounds for pc first (stale entry tag: verifier 2)
#     g9-skip          G9: the SF2000 early return is back with the define
#                      (the original bug: no samples while sound is off)
#     g9-overrun       G9: the ring runs one stereo frame per update fast
#                      while sound is off (too much silence)
#     g9-noise         G9: the silence while sound is off is not zero
#   (g9-*: caught by the G9 steps of test/gate.sh, 3b/3c.)
#   (g8-novbias .. g8-noreclaim are caught by test/roms/smcfill.S,
#   g8-revivebounds by test/roms/staletag.S.)
#   Not a mutation: making partial_flush_ram_safe_dma() a no-op changes
#   nothing in this build.  At SF2000_OPTIMIZATION_LEVEL=2 it calls
#   should_skip_cache_flush() twice in a row (DMA, then SMC reason), each
#   call bumps a shared counter and lets the flush through only when the
#   counter is a multiple of 6, so it never flushes; DMA onto code is
#   handled by the SMC alert alone (hence m6), and a DMA started by VBlank
#   or HBlank, whose alert update_gba() ignores, is never flushed
#   (test/roms/smc.S test 11 differs from a GBA on the baseline).
#   G8: skipping the "live in this generation" test in frogos_revive() is
#   equivalent here too: a block of the current generation reaches a lookup
#   miss only after a partial flush's tag clear.
#   For the same reason dropping G5's frogos_ibc_clear_ram() from
#   partial_flush_ram_safe() (where it precedes the tag clear) is an
#   equivalent mutant here: that code is never reached at this level (the
#   call stays, for builds where it is).
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$HERE/test
OUT=${FROG2000_OUT:-$FROG2000/build/out}
L=$OUT/gba/mut; mkdir -p "$L"
exec 9>"$L.lock"
flock -n 9 || { echo "mutate.sh: another mutate.sh is running" >&2; exit 2; }
if [ $# -eq 0 ]; then
	set -- control
	for p in "$T"/mutations/*.patch; do set -- "$@" "$(basename "$p" .patch)"; done
fi
one() {
	n=$1
	a=$OUT/cores/gpsp_multicore-mut-$n.a; fb=$OUT/bench/qemu/frogbench-gpsp_multicore-mut-$n
	xp=$T/mutations/$n.patch; [ "$n" = control ] && xp=
	if [ "${REUSE:-0}" = 1 ] && [ -n "$xp" ] && [ "$a" -nt "$xp" ] && [ "$fb" -nt "$xp" ]; then
		echo "reused $a" > "$L/$n.build.log"
	elif ! (
		case $n in
		g[0-9]*) BASE_PATCHES=0 ;;  # the Frog2000 series with FROG2000_DEFS (DEFS unset)
		*) BASE_PATCHES=1; DEFS=; export DEFS ;;  # frog2k's core, no Frog2000 define
		esac
		export BASE_PATCHES
		unset G8  # g*: the default FROG2000_DEFS, G8 included (on )
		VARIANT="mut-$n" XPATCHES="$xp" "$HERE/build.sh"
	) > "$L/$n.build.log" 2>&1; then
		echo "$n build-failed"; return
	fi
	case $n in
	g[0-9]*) ;;
	*)	if grep -q -e '-DFROGOS_' "$OUT/cores/gpsp_multicore-mut-$n.flags"; then
			echo "$n bad-flags (Frog2000 defines in $OUT/cores/gpsp_multicore-mut-$n.flags)"; return
		fi ;;
	esac
	g=0; JOBS=${JOBS:-2} "$T/gate.sh" "gpsp_multicore-mut-$n" > "$L/$n.gate.log" 2>&1 || g=$?
	rows=$(sed -n -e 's/^[0-9]* rows, \([0-9]*\) differ (A=.*/\1/p' \
		-e 's/^.*result\.tsv: \([0-9]*\) ROM(s) differ$/\1/p' "$L/$n.gate.log")
	cpus=$(sed -n 's/^[0-9]* roms, \([0-9]*\) differ between.*/\1/p' "$L/$n.gate.log")
	forb=$(sed -n 's/^\([0-9]*\) rows with forbidden opcodes$/\1/p' "$L/$n.gate.log")
	icoh=$(sed -n 's/^[0-9]* hc15xx rows, \([0-9]*\) with new.*/\1/p' "$L/$n.gate.log")
	r2=$(grep -c '^r2audit FAIL' "$L/$n.gate.log" || true)
	v=SURVIVED; [ "$g" = 1 ] && v=caught; [ "$g" -gt 1 ] && v="gate-error(rc=$g)"
	if [ "$n" = control ]; then
		v=FAILED; [ "$g" = 0 ] && v=ok; [ "$g" -gt 1 ] && v="gate-error(rc=$g)"
	fi
	echo "$n $v rows=${rows:-?} cpus=${cpus:-?} forbid=${forb:-?} icoh=${icoh:-?} r2audit=$r2"
}
# PAR mutations at a time, in batches; results in input order.
n=0
for m; do
	rm -f "$L/$m.result"
	one "$m" > "$L/$m.result" &
	n=$((n + 1)); if [ $((n % ${PAR:-2})) = 0 ]; then wait; fi
done
wait
rc=0
for m; do
	cat "$L/$m.result"; grep -q -e "^$m caught " -e "^control ok " "$L/$m.result" || rc=1
done
[ $rc = 0 ] && echo "MUTATE PASS: the gate caught every mutation" || echo "MUTATE FAIL"
exit $rc
