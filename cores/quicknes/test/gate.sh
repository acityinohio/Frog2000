#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/gate.sh: QuickNES gates (docs/design.md §7, §7.3) under qemu-user.
#
#   gate.sh [NEW] [REF]
#     NEW, REF  frogbench names: $OUT/bench/qemu/frogbench-<name>, core
#               archive $OUT/cores/<name>.a (NEW=quicknes-frog2000 uses
#               quicknes.a).  Defaults NEW=quicknes-frog2000 REF=quicknes-base.
#
#   For every ROM in the list (test/roms.sh): frogbench NEW and REF with
#   --warmup=0 --frames=$FRAMES (default 1500) under qemu-mipsel -cpu 24Kc;
#   the video hashes must be equal.  Audio, by AUDIO=:
#     hash   audio hashes must be equal too (bit-exact builds);
#     corr   (default) test/nesdump.c builds of REF and NEW write raw PCM and
#            test/audiocorr.py checks NEW correlates >= 0.99 with REF
#            resampled to NEW's rate (rates from each archive's .info,
#            corrected to Blip_Buffer's effective rates at the NES clock,
#            see audiocorr.py --blip-clock); ROMs silent in both builds pass
#            as SILENT;
#     none   no audio check.
#   ROMs that fail to load must fail in both builds.
#   VARS="key=value,..." sets core options (frogbench cannot): the hashes
#   then come from the nesdump builds run with NESDUMP_VARS=$VARS, e.g.
#   VARS=quicknes_use_overscan_h=enabled for the Frog2000 player's 256x224.
#   Output: $OUT/small/quicknes/gate-<NEW>-vs-<REF>.txt (one line per ROM)
#   and a summary; exit 1 on any failure.  JOBS (default nproc) runs ROMs in
#   parallel; ROMS=FILE overrides the list ("KEY PATH" lines).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
NEW=${1:-quicknes-frog2000}; REF=${2:-quicknes-base}
FRAMES=${FRAMES:-1500}; AUDIO=${AUDIO:-corr}; JOBS=${JOBS:-$(nproc)}; VARS=${VARS:-}
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
D=$OUT/small/quicknes; mkdir -p "$D"
arch() { case $1 in quicknes-frog2000) echo quicknes ;; *) echo "$1" ;; esac; }
rate() { sed -n 's/.* rate=\([0-9]*\) .*/\1/p' "$OUT/cores/$(arch "$1").info"; }

# Per-ROM worker (the script re-enters itself: POSIX sh cannot export
# functions).  Prints one result line.
if [ "${GATE_ONE:-}" = 1 ]; then
	k=$3; r=$4; t=$GATE_TMP/$(echo "$k" | tr '/ ' '__')
	h() { # NAME PCMTAG
		if [ -n "$VARS" ]; then
			NESDUMP_VARS=$VARS timeout 900 "$QEMU" -cpu 24Kc "$D/nesdump-$1" "$r" "$FRAMES" "$t.$2.pcm" 2>/dev/null
		else
			timeout 900 "$QEMU" -cpu 24Kc "$OUT/bench/qemu/frogbench-$1" "$r" --warmup=0 --frames="$FRAMES" 2>/dev/null
		fi | sed -n 's/^hash=v2 video_hash=\([0-9a-f]*\) audio_hash=\([0-9a-f]*\)$/\1 \2/p'; }
	a=$(h "$NEW" new)
	# REF's frogbench hashes are cached per ROM (see GATE_RCACHE below)
	c=${GATE_RCACHE:+$GATE_RCACHE/$(echo "$k" | tr '/ ' '__')}
	if [ -n "$c" ] && [ -s "$c" ]; then b=$(cat "$c"); else
		b=$(h "$REF" ref); [ -z "$c" ] || [ -z "$b" ] || echo "$b" > "$c"; fi
	[ -n "$a" ] || a="loadfail -"; [ -n "$b" ] || b="loadfail -"
	va=${a% *}; vb=${b% *}; aa=${a#* }; ab=${b#* }
	res=PASS; v=same
	[ "$va" = "$vb" ] || { v="DIFF($va/$vb)"; res=FAIL; }
	[ "$res $va" = "PASS loadfail" ] && v="loadfail(both)"
	au=-
	case $AUDIO in
	hash) if [ "$aa" = "$ab" ]; then au=same; else au="DIFF($aa/$ab)"; res=FAIL; fi ;;
	corr) if [ "$va" != loadfail ] && [ "$vb" != loadfail ]; then
		if [ -n "$VARS" ] || { timeout 900 "$QEMU" -cpu 24Kc "$D/nesdump-$NEW" "$r" "$FRAMES" "$t.new.pcm" >/dev/null 2>&1 &&
		   timeout 900 "$QEMU" -cpu 24Kc "$D/nesdump-$REF" "$r" "$FRAMES" "$t.ref.pcm" >/dev/null 2>&1; }; then
			au=$(python3 -I "$HERE/test/audiocorr.py" "$t.ref.pcm" "$GATE_RREF" "$t.new.pcm" "$GATE_RNEW" \
				--blip-clock=1789773) || res=FAIL
		else au="nesdump-failed"; res=FAIL; fi
		rm -f "$t.new.pcm" "$t.ref.pcm"
	fi ;;
	esac
	rm -f "$t.new.pcm" "$t.ref.pcm"
	echo "$res $k video=$v audio=$au"
	exit 0
fi

ROMS=${ROMS:-$("$HERE/test/roms.sh")}
for n in "$NEW" "$REF"; do
	[ -x "$OUT/bench/qemu/frogbench-$n" ] || { echo "missing frogbench-$n (run build.sh)" >&2; exit 1; }
done
GATE_RNEW=; GATE_RREF=
if [ "$AUDIO" = corr ] || [ -n "$VARS" ]; then
	# nesdump binaries (static, qemu-user) for the audio correlation and
	# for runs with core options.
	for n in "$NEW" "$REF"; do
		${X}gcc $(core_flags O2) -std=c11 -Wall -Wextra -I"$LRINC" -c "$HERE/test/nesdump.c" -o "$D/nesdump-$n.o"
		${X}g++ $(core_flags O2) -static -no-pie -Wl,--gc-sections -o "$D/nesdump-$n" \
			"$D/nesdump-$n.o" "$OUT/cores/$(arch "$n").a" "$OUT/cores/lrc.a" -lm 2>&1 |
			grep -v 'linking abicalls files with non-abicalls' || true
		test -x "$D/nesdump-$n"
	done
fi
[ "$AUDIO" = corr ] && { GATE_RNEW=$(rate "$NEW"); GATE_RREF=$(rate "$REF"); }
GATE_TMP=$(mktemp -d "$D/gate.XXXXXX"); trap 'rm -rf "$GATE_TMP"' EXIT
# frogbench REF hashes of earlier gates with the same REF binary and FRAMES
# are reused (not with VARS: those runs also write REF's PCM).
GATE_RCACHE=
if [ -z "$VARS" ]; then
	GATE_RCACHE=$D/refcache/$REF-f$FRAMES
	[ -d "$GATE_RCACHE" ] && [ "$OUT/bench/qemu/frogbench-$REF" -nt "$GATE_RCACHE" ] && rm -rf "$GATE_RCACHE"
	mkdir -p "$GATE_RCACHE"
fi
export QEMU FRAMES AUDIO VARS GATE_TMP GATE_RNEW GATE_RREF GATE_RCACHE
G=$D/gate-$NEW-vs-$REF${VARS:+-vars}.txt
awk 'NF>=2 {k=$1; $1=""; sub(/^ /,""); printf "%s%c%s%c", k, 0, $0, 0}' "$ROMS" |
	xargs -0 -n2 -P"$JOBS" env GATE_ONE=1 "$0" "$NEW" "$REF" | tee "$G.partial" | LC_ALL=C sort -k2 > "$G"
rm -f "$G.partial"
n=$(wc -l < "$G"); f=$(grep -c '^FAIL' "$G" || true)
lf=$(grep -c 'loadfail(both)' "$G" || true); sil=$(grep -c 'verdict=SILENT' "$G" || true)
echo "gate $NEW vs $REF: frames=$FRAMES audio=$AUDIO${VARS:+ vars=$VARS} roms=$n fail=$f loadfail_both=$lf audio_silent=$sil -> $G"
if [ "$AUDIO" = corr ]; then
	awk '/verdict=PASS/ {s=$0; sub(/.*corr=/,"",s); split(s,a," "); if (min=="" || a[1]+0<min+0) {min=a[1]; k=$2}}
		END {if (min!="") print "min audio corr (non-silent ROMs): " min " (" k ")"}' "$G"
fi
grep '^FAIL' "$G" || true
[ "$f" = 0 ]
