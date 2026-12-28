#!/bin/sh
# SPDX-License-Identifier: MIT
#
# layout/icopt/wpset.sh BIN OUTDIR [KEYREGEX]
#   wp.sh (the device cost model) of the cost-model link BIN (simlink.sh) on
#   every workload of $WORKLOADS (default $OUT/snes/workloads.list; lines
#   "key skip frames pad state rom": pad "-" or a frogbench --pad=SPEC,
#   state "-" or a player .sta (path without blanks; the private ROMs and
#   states stay out of the repository)), JOBS (default 4) at a time.
#   Writes OUTDIR/<key>.txt (wp.sh's line) and, with PERPC=1, OUTDIR/<key>.pc;
#   prints "key insns imiss dmiss ms" sorted as the list.
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
. "$HERE/../common.sh"
BIN=$1; D=$2; RX=${3:-.}
L=${WORKLOADS:-$OUT/snes/workloads.list}
mkdir -p "$D"
grep -v '^#' "$L" | grep -E "^($RX)" | while read -r key skip n pad st rom; do
	echo "$key $skip $n $pad $st $rom"
done | xargs -P"${JOBS:-4}" -L1 sh -c '
	key=$0; ex=
	[ "$3" = - ] || ex="--pad=$3"
	[ "$4" = - ] || ex="$ex --state=$4"
	pc=; [ "${PERPC:-0}" = 1 ] && pc="'"$D"'/$key.pc"
	EXTRA="$ex" sh "'"$HERE"'/layout/icopt/wp.sh" "'"$BIN"'" "$5" "$1" "$2" $pc > "'"$D"'/$key.txt" 2>&1 || echo "FAIL $key"'
grep -v '^#' "$L" | grep -E "^($RX)" | while read -r key rest; do
	printf '%-14s %s\n' "$key" "$(sed 's/frames=[0-9]*//' "$D/$key.txt")"
done
