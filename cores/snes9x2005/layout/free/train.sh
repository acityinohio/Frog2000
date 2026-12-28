#!/bin/bash
# SPDX-License-Identifier: MIT
# train.sh [SECONDS]: a new link order after a change of the core, with the free scenes only.  After fetch.sh and scenes.sh, with the
# changed core built ($OUT/cores/snes9x2005.a with the order file it had).
#   SECONDS       of the search (600); it starts from the link and never gets worse on the free scenes
#   MOVE=changed  (default) only functions that are new or have another size than in PLAN/units.txt move; the others go to the place
#                 in PLAN/plan.off, trained with many commercial games.  MOVE=all: every function; MOVE=scratch:
#                 every function, and the search starts without the trained order (README: both cost games that the set does not have; they are for judging it)
#   PLAN=DIR      the training that the present order file is from (../round10)
# Leaves $RT/new.order and two links of the player, both at the reference's cache places: $RT/pl-old (the old order) and $RT/pl-new.
# About SECONDS + 5 minutes, 700 MB in $RT/lay/tr (TRDIR=/dev/shm/frog-tr: in memory) and nothing in the tree.
. "$(dirname "$0")/env.sh"; set -eu
SEC=${1:-600} PL=$RT/pl-old/frog2000-snes9x2005.debug V=$RT/lay I=$C/layout/icopt R10=$C/layout/round10 P=${PLAN:-$C/layout/round10} A=$OUT/cores/snes9x2005
[ -f "$A.order" ] && [ -f "$JOBS_TSV" ] || { echo "train.sh: needs $A.order and $JOBS_TSV" >&2; exit 2; }
bash "$FD/padlink.sh" "$A.order" "$RT/pl-old"          # gen_asm_run where the plan has it: nothing below is right without
if [ -n "${TRDIR:-}" ] && [ ! -L "$V/tr" ]; then mkdir -p "$TRDIR"; rmdir "$V/tr"; ln -s "$TRDIR" "$V/tr"; fi
KEYS=$(awk -F'\t' '!/^[#=]/&&NF{print $1}' "$FD/scenes.tsv")
# SKIPTR=1: keep the traces of the last run.  Their addresses are of that core with that order file: with another one they are nonsense
ID=$(cat "$A.a" "$A.order" | md5sum | cut -c1-32)
[ "${SKIPTR:-0}" = 0 ] || [ "$(cat "$V/tr.id" 2> /dev/null)" = "$ID" ] || { echo "train.sh: the traces are of another core or order file; run without SKIPTR" >&2; exit 2; }
bash "$C/layout/round9/trace.sh" snes9x2005 "$PL" "$(for k in $KEYS; do echo "$k:10:1:60:240"; done)" > "$RT/log/trace.log"
echo "$ID" > "$V/tr.id"
python3 -I "$R10/start.py" "$PL" "$P/units.txt" "$P/plan.off"
python3 -I "$FD/movable.py" "$V" "$P" "$R10/exec.txt" "${MOVE:-changed}"
gcc -O3 -march=native -o "$RT/bin/lopt2" "$I/lopt2.c" -lm
TR=(); while IFS=$'\t' read -r k _ _ _ w _; do case $k in \#*|=|'') ;; *) TR+=("$V/tr/$k.tr:4:$w:0") ;; esac; done < "$FD/scenes.tsv"
case ${MOVE:-} in scratch) T0=${T0:-40} ;; esac
OFFIN=$V/start.off T0=${T0:-0} CAPW=20 nice -n 19 "$RT/bin/lopt2" "$V/units-t.txt" "$V/new.off" "$SEC" 1 "${TR[@]}" > "$RT/log/lopt2.log" 2>&1
grep -E '^(start|final)' "$RT/log/lopt2.log" | cut -c1-40
bash "$R10/order.sh" "$V/units-a.txt" "$V/new.off" "$V/exec.txt" > "$RT/new.order" 2> "$RT/log/order.log"
echo "train.sh: $RT/new.order; $(grep -c miss "$RT/log/order.log" || true) sections could not get their exact place"
bash "$FD/padlink.sh" "$RT/new.order" "$RT/pl-new"
echo "next: bash $FD/measure.sh $RT/pl-old/frog2000-snes9x2005.debug $RT/pl-new/frog2000-snes9x2005.debug"
