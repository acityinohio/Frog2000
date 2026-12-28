#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/states.sh NAME... : gameplay-state gate (round 3).
# Runs every (ROM, player save state) pair listed in $STATES_LIST (default
# $OUT/snes/states.list: lines "label pad rom_path state_path", pad "-" for
# no input or a frogbench --pad=SPEC script (gameplay: e.g. hold B to drive);
# the state path may contain blanks; ROMs and states are your own
# and never in the repository) headless with
#   frogbench ROM --state=STATE [--pad=SPEC] --warmup=$WARMUP --frames=$FRAMES
# (default 120 + 1800) under qemu-user, for each build NAME
# (snes9x2005 = the shipped frogbench, else frogbench-NAME), twice for the
# first NAME (determinism).  Writes $OUT/snes/states/NAME.txt
# ("label video_hash audio_hash audio_frames payload_sha256") and compares
# every NAME against the first (the reference: snes9x2005-ref6 = frontend
# patches + 0006 only, the original emulation with the complete state
# format; the stock baseline cannot read ABI-3 states).
# Exit 1 on any difference or failed run.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
WARMUP=${WARMUP:-120}; FRAMES=${FRAMES:-1800}
LIST=${STATES_LIST:-$OUT/snes/states.list}
[ $# -ge 1 ] || { echo "usage: states.sh REF NAME..." >&2; exit 2; }
[ -f "$LIST" ] || { echo "no $LIST" >&2; exit 2; }
D=$OUT/snes/states; mkdir -p "$D"
run1() { # BIN ROM STATE PAD -> "video audio frames sha"
	pa=; [ "$4" = - ] || pa="--pad=$4"
	"$QEMU" -cpu 24Kc "$1" "$2" --state="$3" $pa --warmup="$WARMUP" --frames="$FRAMES" 2>/dev/null |
	awk '/^state=/{for(i=1;i<=NF;i++) if($i ~ /^payload_sha256=/) s=substr($i,16)}
	     /^warmup=/{split($3,a,"="); af=a[2]}
	     /^hash=v2/{split($2,v,"="); split($3,u,"="); vh=v[2]; ah=u[2]}
	     END{if(vh=="" || s=="") print "FAIL"; else print vh, ah, af, s}'
}
rc=0; first=
for NAME in "$@"; do
	case $NAME in snes9x2005) BN=snes9x2005-frog2000 ;; *) BN=$NAME ;; esac
	BIN=$OUT/bench/qemu/frogbench-$BN
	[ -x "$BIN" ] || { echo "no $BIN" >&2; exit 2; }
	W=$D/.$NAME.work; mkdir -p "$W"; n=0
	# every row (and its determinism rerun for the first NAME) in parallel
	while read -r label pad rom st; do
		case $label in ''|\#*) continue ;; esac
		n=$((n + 1))
		echo "$label" > "$W/$n.label"
		run1 "$BIN" "$rom" "$st" "$pad" < /dev/null > "$W/$n.a" &
		[ -z "$first" ] && run1 "$BIN" "$rom" "$st" "$pad" < /dev/null > "$W/$n.b" &
	done < "$LIST"
	wait
	T=$D/$NAME.txt.tmp; : > "$T"; i=1
	while [ $i -le $n ]; do
		label=$(cat "$W/$i.label"); r=$(cat "$W/$i.a")
		[ -z "$first" ] && { r2=$(cat "$W/$i.b"); [ "$r" = "$r2" ] || { echo "$NAME $label NONDETERMINISTIC: $r / $r2"; rc=1; }; }
		echo "$label $r" >> "$T"
		case $r in FAIL*) echo "$NAME $label FAIL"; rc=1 ;; esac
		i=$((i + 1))
	done
	rm -f "$W"/*.label "$W"/*.a "$W"/*.b; rmdir "$W"
	mv "$T" "$D/$NAME.txt"
	if [ -z "$first" ]; then first=$NAME; echo "$NAME: $n rows${n:+, deterministic unless reported above}"
	elif cmp -s "$D/$first.txt" "$D/$NAME.txt"; then echo "$NAME == $first ($n rows)"
	else echo "$NAME DIFFERS from $first:"; diff "$D/$first.txt" "$D/$NAME.txt" | head; rc=1
	fi
done
exit $rc
