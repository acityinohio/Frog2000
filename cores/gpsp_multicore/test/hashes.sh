#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/hashes.sh NAME [OUTDIR]
#   Output hashes of one gpSP multicore build over every GBA ROM we have,
#   under qemu-user on the hc15xx CPU model and on 24Kc.
#
#   NAME     archive $OUT/cores/NAME.a (gpsp_multicore, gpsp_multicore-base,
#            gpsp_multicore-<variant>); its frogbench is
#            $OUT/bench/qemu/frogbench-NAME (frogbench-gpsp_multicore-frog2000
#            for NAME=gpsp_multicore), override with FB=path.
#   OUTDIR   default $OUT/gba/hashes/NAME
#
#   ROMs (22): the homebrew in $GBAROMS (tigermoth, voxelburg) with HB_ARGS
#   (default --warmup=600 --frames=1800, the power-on jobs' window); every
#   jsmolka gba-tests ROM under $GBATESTS with TEST_ARGS (default
#   --warmup=0 --frames=900: the 360-frame splash plus time to reach the
#   result screen); the Frog2000 gate ROMs built from test/roms (smc: self-
#   modifying code and DMA onto code; smcstress: SMC flushes as
#   generations, block revival, G8; smcfill: the RAM cache's room per
#   generation with kept code, G8; staletag: a G8 revival that fills the
#   cache outside the code bounds; drcfuzz-arm, drcfuzz-thumb: DRC
#   coverage; memib: loads/stores over every region and mirror, and
#   indirect branches, G5/G6) with ROM_ARGS (default --warmup=0
#   --frames=900).  OPTS is
#   appended to all (e.g. "--opt gpsp_drc=disabled").  CPUS (default
#   "hc15xx 24Kc"), JOBS parallel runs (default 2).
#
#   Determinism: every run goes through qemu-mipsel-gate
#   (tools/qemu-hc15xx): empty guest environment, guest wall clock
#   pinned to 0 (gpSP's splash draws the date from time(); the SF2000 has
#   no RTC and boots at 0, so this is also what the device shows: test/
#   selftest.sh checks two device-run hashes), stepped monotonic clock,
#   fixed AT_RANDOM.  Each run gets its own empty system and save directories
#   (no BIOS, no .sav from an earlier run; nothing is written to the cwd).
#   gbadrv prints the guest time it saw; a run that did not see 0 gets
#   status "time<T>" (so it can never match the baseline).
#
#   Each ROM/CPU runs frogbench (the hash the device benchmark prints) and
#   test/gbadrv (same frames; dumps the final frame to OUTDIR/ppm/*.ppm and
#   reads the gba-tests result line with test/gbatext.py, the smc ROM's
#   blocks with test/romresult.py; --tc-scan counts instructions the HC15xx
#   lacks in the emitted code, and ext or ins behind which it could mix up a
#   register).  The two hashes must agree; a crash (e.g.
#   SIGILL from a forbidden opcode on hc15xx) is recorded as the status.
#   On hc15xx gbadrv runs under the icoh plugin (tools/qemu-hc15xx/
#   plugins/icoh.c): JIT code executed without a cacheflush after its last
#   write (classed by test/icoh.py), forbidden opcodes in every cacheflushed
#   range, and call counts of the translation-cache flush functions.
#
#   OUTDIR/hashes.tsv columns:
#     1 rom  2 cpu  3 args  4 video_hash  5 audio_hash  6 final_frame
#     7 result  8 status  9 tc_forbidden  10 icoh  11 icoh_forbidden
#     12 counts
#   tc_forbidden: gbadrv --tc-scan count, forbidden opcodes and "mixup"
#   ("-" if the run crashed);
#   icoh: violation classes WRITER>EXEC:count;... ("none"; "-" on 24Kc or
#   when the run crashed); icoh_forbidden: forbidden opcodes in cacheflushed
#   ranges; counts: calls of flush_translation_cache_ram (flush_ram),
#   flush_translation_cache_rom (flush_rom), partial_flush_ram_safe_dma
#   (dma_flush), the smc_write stub (smc_write) and cacheflush syscalls
#   (cacheflush), "name=N,..." (a symbol the build lacks is left out).
#   OUTDIR/stats.tsv: rom, cpu and the build's frogcore_stats() line
#   (gbadrv's "core_stats", G2 counters; "-" when the build has none).
#   OUTDIR/roms.sha256: the ROM files used.  Compare two runs with
#   test/compare.sh (columns 3-8); test/gate.sh checks the rest.
#   Two runs on the same OUTDIR at once are refused (lock).
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$HERE/test
. "$HERE/../common.sh"
QG=${QEMU_GATE:-$OUT/qemu-hc15xx/inst/bin/qemu-mipsel-gate}
ICOH=${ICOH:-$OUT/qemu-hc15xx/inst/lib/libicoh.so}
GBAROMS=${GBAROMS:-$FROG2000/build/roms/gba}
GBATESTS=${GBATESTS:-$FROG2000/build/ext/gba-tests}
GATEROMS=${GATEROMS:-$OUT/gba/roms}
HB_ARGS=${HB_ARGS:---warmup=600 --frames=1800}
TEST_ARGS=${TEST_ARGS:---warmup=0 --frames=900}
ROM_ARGS=${ROM_ARGS:---warmup=0 --frames=900}
OPTS=${OPTS:-}
CPUS=${CPUS:-hc15xx 24Kc}
TMO=${TIMEOUT:-900}

# Internal: one ROM on one CPU -> one TSV line on stdout.
if [ "${1:-}" = --one ]; then
	shift; FBB=$1; DRV=$2; O=$3; CNT=$4; ROM=$5; ID=$6; CPU=$7; shift 7; ARGS="$*"
	K=$(echo "$ID" | tr / _).$CPU
	R=$O/run/$K; rm -rf "$R"; mkdir -p "$R/fb" "$R/drv"
	# rc 124 = timeout, 132 = SIGILL (forbidden instruction), 139 = SIGSEGV
	status=ok
	# shellcheck disable=SC2086
	timeout "$TMO" "$QG" -cpu "$CPU" "$FBB" "$ROM" $ARGS $OPTS --system="$R/fb" --save="$R/fb" \
		> "$O/logs/$K.fb" 2>&1 || status="fb-rc$?"
	PL=
	if [ "$CPU" = hc15xx ]; then
		PL="-plugin $ICOH$CNT -d plugin -D $O/logs/$K.icoh"
	fi
	rc=0
	# shellcheck disable=SC2086
	timeout "$TMO" "$QG" -cpu "$CPU" $PL "$DRV" "$ROM" $ARGS $OPTS --system="$R/drv" --save="$R/drv" \
		--ppm="$O/ppm/$K.ppm" --tc-scan > "$O/logs/$K.drv" 2>&1 || rc=$?
	if [ "$rc" != 0 ] && [ "$status" = ok ]; then status="drv-rc$rc"; fi
	h1=$(sed -n 's/^hash=v2 \(.*\)$/\1/p' "$O/logs/$K.fb")
	h2=$(sed -n 's/^hash=v2 \(.*\)$/\1/p' "$O/logs/$K.drv")
	[ "$status" = ok ] && [ "$h1" != "$h2" ] && status=fb-drv-mismatch
	gt=$(sed -n 's/^guest_time=//p' "$O/logs/$K.drv")
	[ "$status" = ok ] && [ "$gt" != 0 ] && status="time${gt:-?}"
	vh=$(echo "$h1" | sed -n 's/.*video_hash=\([0-9a-f]*\).*/\1/p')
	ah=$(echo "$h1" | sed -n 's/.*audio_hash=\([0-9a-f]*\).*/\1/p')
	ff=$(sed -n 's/^final_frame .* hash=\([0-9a-f]*\)$/\1/p' "$O/logs/$K.drv")
	tc=$(sed -n 's/^tc_scan forbidden=\([0-9+]*\) .*/\1/p' "$O/logs/$K.drv")
	res=-
	if [ -f "$O/ppm/$K.ppm" ]; then
		case $ID in
		gba-tests/*) res=$(python3 -I "$T/gbatext.py" "$GBATESTS/lib/glyphs.asm" "$O/ppm/$K.ppm" | cut -f2) ;;
		gate/smc*) res=$(python3 -I "$T/romresult.py" "$O/ppm/$K.ppm") ;;
		esac
	fi
	ic=- icf=- cn=-
	if [ "$CPU" = hc15xx ] && [ "$rc" = 0 ]; then
		# shellcheck disable=SC2046
		set -- $(NM=${X}nm python3 -I "$T/icoh.py" "$DRV" "$O/logs/$K.drv" "$O/logs/$K.icoh")
		ic=${1:--}; icf=${2:--}
		cn=$(awk '/^icoh_count / { sub(/^icoh_count /, ""); printf "%s%s", s, $0; s="," }
			/^icoh flushes=/ { split($2, a, "="); c=a[2] }
			END { printf "%scacheflush=%s", s, c }' "$O/logs/$K.icoh")
	fi
	printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$ID" "$CPU" "$(echo $ARGS $OPTS)" \
		"${vh:--}" "${ah:--}" "${ff:--}" "$res" "$status" "${tc:--}" "$ic" "$icf" "$cn"
	rm -rf "$R"
	exit 0
fi

NAME=$1
case $NAME in gpsp_multicore) BN=gpsp_multicore-frog2000 ;; *) BN=$NAME ;; esac
FBB=${FB:-$OUT/bench/qemu/frogbench-$BN}
[ -x "$FBB" ] || { echo "no $FBB: run cores/gpsp_multicore/build.sh" >&2; exit 1; }
[ -x "$QG" ] && [ -f "$ICOH" ] || { echo "no $QG or $ICOH: run tools/qemu-hc15xx/build.sh" >&2; exit 1; }
O=${2:-$OUT/gba/hashes/$NAME}
mkdir -p "$(dirname "$O")"
# one run per OUTDIR at a time (gate.sh holds this lock for its whole run)
if [ "${HASHES_LOCKED:-}" != "$O" ]; then
	exec 8>"$O.lock"
	flock -n 8 || { echo "hashes.sh: another run is using $O" >&2; exit 2; }
fi
DRV=$("$T/build-driver.sh" "$NAME" ${DRV_ARCHIVE:+"$DRV_ARCHIVE"})
# the RAM translation cache's size, for test/icoh.py's regions (G8 makes it
# 192 KiB larger: gpsp_config.h FROGOS_RAM_TC_SIZE)
RAM_TC_SIZE=0x60000
grep -q -e '-DFROGOS_SMC_BLOCKS\b' "$OUT/cores/$NAME.flags" 2>/dev/null && RAM_TC_SIZE=0x90000
export RAM_TC_SIZE
"$T/roms/build.sh" "$GATEROMS" > /dev/null
rm -rf "$O"; mkdir -p "$O/logs" "$O/ppm" "$O/run"

# icoh call counters: entry points of the flush functions in this driver
CNT=$(${X}nm "$DRV" | awk '
	$3 == "flush_translation_cache_ram" { n["flush_ram"] = $1 }
	$3 == "flush_translation_cache_rom" { n["flush_rom"] = $1 }
	$3 == "partial_flush_ram_safe_dma"  { n["dma_flush"] = $1 }
	$3 == "smc_write"                   { n["smc_write"] = $1 }
	END { split("flush_ram flush_rom dma_flush smc_write", k, " ")
		for (i = 1; i <= 4; i++) if (k[i] in n) printf ",count=%s:0x%s", k[i], n[k[i]] }')

jobs=$O/jobs
: > "$jobs"
for r in "$GBAROMS"/*.gba "$GBATESTS"/*/*.gba "$GATEROMS"/*.gba; do
	[ -f "$r" ] || { echo "missing ROM $r" >&2; exit 1; }
	sha256sum "$r" | awk -v f="$(basename "$r")" '{ print $1 "  " f }'
done | sort -k2 > "$O/roms.sha256"
for cpu in $CPUS; do
	for r in "$GBAROMS"/*.gba; do
		echo "$r hb/$(basename "$r" .gba) $cpu $HB_ARGS" >> "$jobs"
	done
	for r in "$GBATESTS"/*/*.gba; do
		rel=${r#"$GBATESTS"/}
		echo "$r gba-tests/${rel%.gba} $cpu $TEST_ARGS" >> "$jobs"
	done
	for r in "$GATEROMS"/*.gba; do
		echo "$r gate/$(basename "$r" .gba) $cpu $ROM_ARGS" >> "$jobs"
	done
done
# shellcheck disable=SC2016
xargs -P "${JOBS:-2}" -L 1 sh -c 'exec "$0" --one "$@"' "$T/hashes.sh" "$FBB" "$DRV" "$O" "$CNT" \
	< "$jobs" > "$O/rows"
{
	printf 'rom\tcpu\targs\tvideo_hash\taudio_hash\tfinal_frame\tresult\tstatus\ttc_forbidden\ticoh\ticoh_forbidden\tcounts\n'
	sort -k1,1 -k2,2 "$O/rows"
} > "$O/hashes.tsv"
# G2 counters (frogcore_stats, "core_stats" line of gbadrv; "-" for a build
# without them or a run that crashed): OUTDIR/stats.tsv, rom cpu stats
{
	printf 'rom\tcpu\tcore_stats\n'
	while read -r _ id cpu _; do
		k=$(echo "$id" | tr / _).$cpu
		st=$(sed -n 's/^core_stats //p' "$O/logs/$k.drv" 2>/dev/null || true)
		printf '%s\t%s\t%s\n' "$id" "$cpu" "${st:--}"
	done < "$jobs" | sort -k1,1 -k2,2
} > "$O/stats.tsv"
rm -rf "$O/rows" "$jobs" "$O/run"
printf '# %s  frogbench=%s  driver=%s  qemu=%s (sha256 %s)\n' "$NAME" "$FBB" "$DRV" "$QG" \
	"$(sha256sum "$OUT/qemu-hc15xx/inst/bin/qemu-mipsel" | cut -c1-16)" > "$O/README"
awk -F'\t' '{ printf "%-36s %-7s %-16s %-16s %-16s %-17s %-10s %s\n", $1, $2, $4, $5, $6, $7, $8, $9 }' "$O/hashes.tsv"
n=$(($(wc -l < "$O/hashes.tsv") - 1)); want=$(($(wc -l < "$O/roms.sha256") * $(echo $CPUS | wc -w)))
bad=$(awk -F'\t' 'NR>1 && $8!="ok"' "$O/hashes.tsv" | wc -l)
tcb=$(awk -F'\t' 'NR>1 && $9!="0" && $9!="-"' "$O/hashes.tsv" | wc -l)
echo "$O/hashes.tsv: $n rows (want $want), $bad not ok, $tcb with forbidden opcodes"
[ "$n" = "$want" ] || { echo "hashes.sh: rows missing" >&2; exit 1; }
