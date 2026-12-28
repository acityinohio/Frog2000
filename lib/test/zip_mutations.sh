#!/bin/sh
# SPDX-License-Identifier: MIT
#
# lib/test/zip_mutations.sh: deliberate breaks of the large-ROM
# rules in frog_zip.c, each in a private copy of lib under
# $OUT/lib/zmut/<name>/lib, built and tested by that copy's run.sh t_zip.
# A mutation is caught when run.sh fails with "FAIL t_zip".
#   no_crc         the CRC check after inflating is skipped
#   keep_partial   extract_to keeps a half-written file after an error
#   big_window     the sink window grows from 128 KiB to 512 KiB
#   order_off      frog_mem_order_for answers one order too low
#   sink_err_lost  a sink error is ignored (inflating goes on)
#   one_copy       frog_mem_rom_fits counts room for one ROM copy, not two
#   hold_any       frog_mem_hold_order holds whenever one block of the copy's
#                  order is free, also when a larger one would leave a piece
#   exec_nostack   frog_mem_exec_order leaves out the kernel's 128 KiB stack
#   exec_lastload  frog_mem_exec_order measures only the last PT_LOAD
#   cache_kept     frog_cache_drop does nothing: a ROM read leaves its pages
#                  in the page cache (the s14 ui failure, order:12)
#   sink_cached    extract_to does not write back and drop the end of its
#                  output (the last MiB stays as dirty page cache)
# Verdict: $OUT/lib/zmut/summary.txt ("zip mutations: N/11 caught").
set -u
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}

HERE=$(cd "$(dirname "$0")" && pwd)
LIB=$(cd "$HERE/.." && pwd)
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
M=$OUT/lib/zmut
mkdir -p "$M"

mutate() {
	name=$1
	d=$M/$name
	rm -rf "$d"
	mkdir -p "$d/out"
	cp -a "$LIB" "$d/lib"
	python3 -I -c '
import os, sys
p, old, new = sys.argv[1], os.environ["OLD"], os.environ["NEW"]
s = open(p).read()
if s.count(old) != 1:
    sys.exit("mutation anchor not found exactly once in " + p)
open(p, "w").write(s.replace(old, new))
' "$d/lib/src/frog_zip.c" || { echo 2 > "$d/rc"; return; }
	diff -u "$LIB/src/frog_zip.c" "$d/lib/src/frog_zip.c" > "$d/mutation.diff"
	OUT=$d/out "$d/lib/test/run.sh" t_zip > "$d/run.log" 2>&1
	echo $? > "$d/rc"
}

OLD='		if (crc != e->crc)
			r = -EBADMSG;' NEW='		if (0 && crc != e->crc)
			r = -EBADMSG;' mutate no_crc &
p1=$!
OLD='	if (r)
		unlink(out_path);' NEW='	if (0)
		unlink(out_path);' mutate keep_partial &
p2=$!
OLD='#define INF_OBUF   (4u * INF_WIN)' NEW='#define INF_OBUF   (16u * INF_WIN)' mutate big_window &
p3=$!
OLD='	while (((size_t)1 << o) < pages)' NEW='	while (((size_t)1 << (o + 1)) < pages)' mutate order_off &
p4=$!
OLD='		r = s->sink(s->ctx, s->out + s->flushed, s->opos - s->flushed);
		if (r)
			return r;' NEW='		r = s->sink(s->ctx, s->out + s->flushed, s->opos - s->flushed);
		(void)r;' mutate sink_err_lost &
p5=$!
OLD='	return frog_mem_units(m, o) >= FROG_MEM_ROM_COPIES;' NEW='	return frog_mem_units(m, o) >= 1;' mutate one_copy &
p6=$!
wait $p1 $p2 $p3 $p4 $p5 $p6
OLD='	if (m->max_order != need || m->blocks[need] != 1)' NEW='	if (frog_mem_units(m, need) < 1)' mutate hold_any &
p7=$!
OLD='	r = frog_mem_order_for((size_t)EXEC_PAGE(hi - lo) + EXEC_STACK_BYTES);' NEW='	r = frog_mem_order_for((size_t)EXEC_PAGE(hi - lo));' mutate exec_nostack &
p8=$!
OLD='		if (vaddr < lo)
			lo = vaddr;' NEW='		lo = vaddr;' mutate exec_lastload &
p9=$!
wait $p7 $p8 $p9
OLD='	if (fd >= 0)
		(void)posix_fadvise(fd, (off_t)off, (off_t)len, POSIX_FADV_DONTNEED);' NEW='	(void)fd; (void)off; (void)len;' mutate cache_kept &
p10=$!
OLD='	if (!r)
		file_sink_writeback(&f);' NEW='' mutate sink_cached &
p11=$!
wait $p10 $p11

caught=0
: > "$M/summary.txt.tmp"
ALL="no_crc keep_partial big_window order_off sink_err_lost one_copy hold_any exec_nostack exec_lastload cache_kept sink_cached"
for name in $ALL; do
	d=$M/$name
	rc=$(cat "$d/rc" 2>/dev/null || echo "?")
	if [ "$rc" != 0 ] && [ "$rc" != 2 ] && grep -q "^FAIL t_zip\$" "$d/run.log"; then
		v=CAUGHT
		caught=$((caught + 1))
	else
		v=MISSED
	fi
	{
		echo "$v $name (run.sh rc=$rc)"
		sed 's/^/    /' "$d/mutation.diff" 2>/dev/null
		grep -hE "^FAIL t_zip .*:[0-9]+: " "$d/run.log" 2>/dev/null | head -3 | sed 's/^/    | /'
	} >> "$M/summary.txt.tmp"
done
echo "zip mutations: $caught/11 caught" >> "$M/summary.txt.tmp"
mv -f "$M/summary.txt.tmp" "$M/summary.txt"
cat "$M/summary.txt"
for name in $ALL; do rm -rf "$M/$name/lib" "$M/$name/out"; done
[ "$caught" = 11 ]
