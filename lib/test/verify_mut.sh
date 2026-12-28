#!/bin/sh
# SPDX-License-Identifier: MIT
#
# verify_mut.sh: the verifier's own mutation checks (independent of
# mutations.sh).  Each mutation is applied to a private copy of lib
# under $OUT/lib/verify/mut/<name>; that copy's run.sh runs the owning test
# (filter) natively and under qemu-mipsel.  Caught = run.sh fails with the
# owning test among the failures.  The real tree is never modified.
set -u
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}
HERE=$(cd "$(dirname "$0")" && pwd)
LIB=$(cd "$HERE/.." && pwd)
OUT=${OUT:-$FROG2000/build/out}
M=$OUT/lib/verify/mut
mkdir -p "$M"

mut() { # NAME FILE FILTER (OLD/NEW in env)
	d=$M/$1
	rm -rf "$d"
	mkdir -p "$d/out"
	cp -a "$LIB" "$d/lib"
	rm -f "$d/lib/test/verify_"*
	python3 -I -c '
import os, sys
p = sys.argv[1]; old = os.environ["OLD"]; new = os.environ["NEW"]
s = open(p).read()
if s.count(old) != 1: sys.exit("anchor count %d in %s" % (s.count(old), p))
open(p, "w").write(s.replace(old, new))' "$d/lib/$2" || { echo "ANCHOR $1" > "$d/verdict"; return; }
	diff -u "$LIB/$2" "$d/lib/$2" > "$d/diff"
	OUT=$d/out "$d/lib/test/run.sh" "$3" > "$d/run.log" 2>&1
	rc=$?
	if [ $rc != 0 ] && grep -q "^FAIL $3" "$d/run.log"; then v=CAUGHT; else v=MISSED; fi
	echo "$v $1 (rc=$rc; $(grep -c '^FAIL t_' "$d/run.log") failing test lines)" > "$d/verdict"
}

OLD='	if (frog_crc32(0, out, e.usize) != e.crc) {' NEW='	if (0) {' \
	mut zip_no_crc src/frog_zip.c t_zip &
OLD='			p->target = seq_newer(a->seq, b->seq) ? ab_half_size(cap) : 0;' \
NEW='			p->target = seq_newer(a->seq, b->seq) ? 0 : ab_half_size(cap);' \
	mut ab_overwrite_newest src/frog_ab.c t_ab &
OLD="		if (*s == ' ' || *s == '-' || *s == '_')" NEW="		if (*s == ' ' || *s == '_')" \
	mut alias_keep_dash src/frog_sys.c t_sys_aliases &
OLD='#define LOW_CLEAR_PCT 15' NEW='#define LOW_CLEAR_PCT 11' \
	mut batt_low_clear_11 src/frog_batt.c t_batt_levels &
wait
OLD='	(void)frog_ab_wait();
	return ab_write_sync(path, id, payload, len, payload_cap);
}

/* ---' NEW='	return ab_write_sync(path, id, payload, len, payload_cap);
}

/* ---' \
	mut ab_sync_no_wait src/frog_ab.c t_ab_async &
OLD='	fit = max_w / f->w - 2;' NEW='	fit = max_w / f->w - 1;' \
	mut fit_overhang src/frog_draw.c t_draw_fit &
OLD='		confirmed = scan_sf2000();' NEW='		confirmed = raw;' \
	mut pad_no_confirm src/frog_pad.c t_pad_debounce &
wait
cat "$M"/*/verdict
