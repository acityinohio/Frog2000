#!/bin/sh
# SPDX-License-Identifier: MIT
#
# lib/test/mutations.sh: twenty-three deliberate policy breaks, each in a
# private copy of lib under $OUT/lib/mut/<name>/lib, each built and
# tested by that copy's run.sh with OUT=$OUT/lib/mut/<name>/out.  A mutation
# is caught when run.sh fails AND the unit test that owns the policy is
# among the failures.  The real tree is never modified.
#   ab_header_first  frog_ab.c save_in_place(): header written (and synced)
#                    before the payload -> torn saves look valid until CRC
#                    (owner: t_ab_crash)
#   pad_swap_xy      frog_pad.c buttons[]: X and Y logical codes swapped
#                    (owner: t_pad_mapping)
#   batt_unacked_5   frog_batt.c: unacked fallback after 5 misses, not 20
#                    (owner: t_batt_unacked)
#   image_no_budget  frog_image.c: the stb decode budget armed without
#                    limits (NOMMU block/live caps off) (owner: t_image_budget)
#   ab_no_new_read   frog_ab.c frog_ab_read(): never falls back to the whole
#                    "<path>.new" a cut inside a rename left (owner:
#                    t_ab_rename_cut)
#   ab_no_recover    frog_ab.c ab_plan(): the next save does not rename that
#                    ".new" into place first, so it truncates the only copy
#                    (owner: t_ab_rename_cut)
#   ab_create_held   frog_ab.c frog_ab_write_async(): a new container is
#                    written by the caller again (owner: t_ab_async)
#   ab_child_rename  frog_ab.c w_create(): the child renames "<path>.new"
#                    before its fsync (owner: t_ab_async_crash)
#   ab_busy_drops    frog_ab.c frog_ab_wait(): the failure of a writer that
#                    frog_ab_busy() has reaped is lost (owner: t_ab_async)
#   ab_one_memo      frog_ab.c bad_note(): only the last damaged half is
#                    remembered (owner: t_ab_check)
#   ab_full_left     frog_ab.c w_create(): on a full card the unfinished
#                    "<path>.new" stays (owner: t_ab_check)
#   ab_peek_first    frog_ab.c frog_ab_peek(): the first valid half, not the
#                    newest (owner: t_ab_check)
#   ab_seq_again     frog_ab.c plan_once(): a save over a damaged half gets
#                    that half's number again (owner: t_ab_memo)
#   ab_eio_damaged   frog_ab.c frog_ab_check(): a read error counts as damage
#                    (owner: t_ab_memo)
#   ab_read_newest   frog_ab.c read_one(): the newest half first, though it is
#                    known to be damaged (owner: t_ab_memo)
#   ab_small_memo    frog_ab.c AB_BAD: room for the files of two slots only
#                    (owner: t_ab_memo)
#   ab_memo_piles    frog_ab.c bad_note(): an entry for what a save has written
#                    over stays (owner: t_ab_memo)
#   sys_renumbered   frog_sys.h: Game Gear before Master System; the numbers
#                    are in the saves (owner: t_sys_table)
#   sys_save_name    frog_sys.c: the saves of the Super NES carry the name of the
#                    core that plays it now, not of the first (owner: t_sys_table)
#   sys_save_sega    frog_sys.c: the same for the Genesis (owner: t_sys_table)
#   sega_header      frog_title.c: the 512-byte header of a Master System file
#                    counts for its checksum (owner: t_title_romcrc)
#   pce_header       frog_title.c: the same for a PC Engine file, whose banks
#                    have 8 KiB (owner: t_title_romcrc)
#   title_one_read   frog_title.c read_pieces(): a table is read in one piece,
#                    the menu sees no button until it is there (owner:
#                    t_title_between)
#   title_crc_blind  frog_title.c file_crc(): nor while a file is checked
#                    (owner: t_title_between)
#   title_code_any   frog_title.c frog_tdb_by_code(): any four bytes of a Game
#                    Boy Advance header are looked up (owner: t_title_loose_db)
# Verdict: $OUT/lib/mut/summary.txt ("mutations: N/25 caught").
set -u
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}

HERE=$(cd "$(dirname "$0")" && pwd)
LIB=$(cd "$HERE/.." && pwd)
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
export TC="${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}" FROG2000_WORK="${FROG2000_WORK:-$FROG2000/build/in}"
M=$OUT/lib/mut
mkdir -p "$M"

# mutate NAME FILE OWNER_TEST: OLD and NEW come from the environment.
mutate() {
	name=$1 file=$2 owner=$3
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
' "$d/lib/$file" || return 2
	diff -u "$LIB/$file" "$d/lib/$file" > "$d/mutation.diff"
	OUT=$d/out "$d/lib/test/run.sh" > "$d/run.log" 2>&1
	echo $? > "$d/rc"
	echo "$owner" > "$d/owner"
}

OLD='	int r = io_pwrite(fd, payload, len, off + FROG_AB_HEADER);

	if (!r)
		r = io_sync(fd, 1);
	if (!r)
		r = io_pwrite(fd, hdr, FROG_AB_HEADER, off);' \
NEW='	int r = io_pwrite(fd, hdr, FROG_AB_HEADER, off);

	if (!r)
		r = io_sync(fd, 1);
	if (!r)
		r = io_pwrite(fd, payload, len, off + FROG_AB_HEADER);' \
	mutate ab_header_first src/frog_ab.c t_ab_crash &
p1=$!

OLD='	{ "Y", FROG_BTN_Y },
	{ "X", FROG_BTN_X },' \
NEW='	{ "Y", FROG_BTN_X },
	{ "X", FROG_BTN_Y },' \
	mutate pad_swap_xy src/frog_pad.c t_pad_mapping &
p2=$!

OLD='#define UNACKED_AFTER_MISSES 20' \
NEW='#define UNACKED_AFTER_MISSES 5' \
	mutate batt_unacked_5 src/frog_batt.c t_batt_unacked &
p3=$!

OLD='	frog_stb_budget_arm(FROG_IMAGE_MAX_BLOCK, FROG_IMAGE_MAX_LIVE, size);' \
NEW='	frog_stb_budget_arm((size_t)-1, (size_t)-1, size);' \
	mutate image_no_budget src/frog_image.c t_image_budget &
p4=$!

OLD='	if ((r == -ENOENT || r == -EBADMSG) && new_path(path, np, sizeof(np)) == 0 &&' \
NEW='	if (0 && (r == -ENOENT || r == -EBADMSG) && new_path(path, np, sizeof(np)) == 0 &&' \
	mutate ab_no_new_read src/frog_ab.c t_ab_rename_cut &
p5=$!

OLD='	if (r || !rw || !p->novalid || new_path(path, np, sizeof(np)) || !new_is_whole(np))' \
NEW='	if (1 || r || !rw || !p->novalid || new_path(path, np, sizeof(np)) || !new_is_whole(np))' \
	mutate ab_no_recover src/frog_ab.c t_ab_rename_cut &
p6=$!

wait $p1 $p2 $p3 $p4 $p5 $p6

OLD='	ab_job.create = p.action != AB_IN_PLACE;' \
NEW='	if (p.action != AB_IN_PLACE)
		return must ? ab_write_sync(path, id, payload, len, payload_cap) : -EAGAIN;
	ab_job.create = p.action != AB_IN_PLACE;' \
	mutate ab_create_held src/frog_ab.c t_ab_async &
p7=$!

OLD='	if (!r)
		r = w_sync(j, step, AB_NR_FSYNC, fd);
	dfd = ab_sys4(AB_NR_CLOSE, fd, 0, 0, 0);
	if (!r)
		r = dfd;
	if (r == -ENOSPC)
		(void)ab_sys4(AB_NR_UNLINKAT, AT_FDCWD, (long)j->tmp, 0, 0);
	if (!r)
		r = w_rename(j, step, j->tmp, j->path);' \
NEW='	if (!r)
		r = w_rename(j, step, j->tmp, j->path);
	if (!r)
		r = w_sync(j, step, AB_NR_FSYNC, fd);
	dfd = ab_sys4(AB_NR_CLOSE, fd, 0, 0, 0);
	if (!r)
		r = dfd;' \
	mutate ab_child_rename src/frog_ab.c t_ab_async_crash &
p8=$!

OLD='	(void)reap(0);
	r = ab_last; /*' \
NEW='	if (!ab_pid)
		return 0;
	(void)reap(0);
	r = ab_last; /*' \
	mutate ab_busy_drops src/frog_ab.c t_ab_async &
p9=$!

wait $p7 $p8 $p9

OLD='	if (!how || n >= sizeof(ab_bad[0].path))
		return;' \
NEW='	if (!how || n >= sizeof(ab_bad[0].path))
		return;
	ab_bad_next = 0;
	memset(ab_bad, 0, sizeof(ab_bad));' \
	mutate ab_one_memo src/frog_ab.c t_ab_check &
p10=$!

OLD='	if (r == -ENOSPC)
		(void)ab_sys4(AB_NR_UNLINKAT, AT_FDCWD, (long)j->tmp, 0, 0);' \
NEW='' \
	mutate ab_full_left src/frog_ab.c t_ab_check &
p11=$!

OLD='				   (!ok || seq_newer(f.half[i].seq, ref->seq))) {' \
NEW='				   !ok) {' \
	mutate ab_peek_first src/frog_ab.c t_ab_check &
p12=$!

wait $p10 $p11 $p12

OLD='		p->action = AB_IN_PLACE;
		p->cap = cap;' \
NEW='		p->action = AB_IN_PLACE;
		p->seq = (va && (!vb || seq_newer(a->seq, b->seq)) ? a->seq : b->seq) + 1;
		p->cap = cap;' \
	mutate ab_seq_again src/frog_ab.c t_ab_memo &
p13=$!

OLD='		bad_note(path, ref->off, ref->seq, ref->crc, AB_UNREAD);' \
NEW='		bad_note(path, ref->off, ref->seq, ref->crc, AB_DAMAGED);' \
	mutate ab_eio_damaged src/frog_ab.c t_ab_memo &
p14=$!

OLD='	if (only < 0 && f.half[order[1]].valid' \
NEW='	if (0 && f.half[order[1]].valid' \
	mutate ab_read_newest src/frog_ab.c t_ab_memo &
p15=$!

wait $p13 $p14 $p15

OLD='#define AB_BAD 20u' \
NEW='#define AB_BAD 4u' \
	mutate ab_small_memo src/frog_ab.c t_ab_memo &
p16=$!

OLD='		if (ab_bad[i].how && off == ab_bad[i].off && strcmp(path, ab_bad[i].path) == 0)' \
NEW='		if (0)' \
	mutate ab_memo_piles src/frog_ab.c t_ab_memo &
p17=$!

OLD='	FROG_SYS_SMS,
	FROG_SYS_GG,' \
NEW='	FROG_SYS_GG,
	FROG_SYS_SMS,' \
	mutate sys_renumbered include/frog_sys.h t_sys_table &
p18=$!

wait $p16 $p17 $p18

OLD='		if (size > 512 && size % 16384 == 512) {
			s->mode = FROG_CRC_SKIP;' \
NEW='		if (0) {
			s->mode = FROG_CRC_SKIP;' \
	mutate sega_header src/frog_title.c t_title_romcrc &
p19=$!

OLD='		if (size > 512 && size % 8192 == 512) {' \
NEW='		if (size > 512 && size % 16384 == 512) {' \
	mutate pce_header src/frog_title.c t_title_romcrc &
p20=$!

OLD='		size_t n = len < PIECE ? len : PIECE;' \
NEW='		size_t n = len;' \
	mutate title_one_read src/frog_title.c t_title_between &
p21=$!

wait $p19 $p20 $p21

OLD='		if (between)
			between();
		c = frog_crc32(c, buf, n);' \
NEW='		c = frog_crc32(c, buf, n);' \
	mutate title_crc_blind src/frog_title.c t_title_between &
p22=$!

OLD="		if (!(code[i] >= 'A' && code[i] <= 'Z') && !(code[i] >= '0' && code[i] <= '9'))" \
NEW='		if (!code[i])' \
	mutate title_code_any src/frog_title.c t_title_loose_db &
p23=$!

OLD='"snes9x2005"' NEW='"snes"' \
	mutate sys_save_name src/frog_sys.c t_sys_table &
p24=$!

wait $p22 $p23 $p24

OLD='md_ext, "genesis", "picodrive" }' NEW='md_ext, "genesis", "genesis" }' \
	mutate sys_save_sega src/frog_sys.c t_sys_table &
p25=$!

wait $p25

caught=0
: > "$M/summary.txt.tmp"
for name in ab_header_first pad_swap_xy batt_unacked_5 image_no_budget ab_no_new_read ab_no_recover \
	ab_create_held ab_child_rename ab_busy_drops ab_one_memo ab_full_left ab_peek_first \
	ab_seq_again ab_eio_damaged ab_read_newest ab_small_memo ab_memo_piles sys_renumbered sys_save_name sys_save_sega \
	sega_header pce_header title_one_read title_crc_blind title_code_any; do
	d=$M/$name
	rc=$(cat "$d/rc" 2>/dev/null || echo "?")
	owner=$(cat "$d/owner" 2>/dev/null || echo "?")
	fails=$(grep -hE "^FAIL t_[a-z0-9_]+$" "$d/run.log" 2>/dev/null | sort | uniq -c | tr -s ' ' | tr '\n' ';')
	if [ "$rc" != 0 ] && [ "$rc" != "?" ] && grep -q "^FAIL $owner\$" "$d/run.log"; then
		v=CAUGHT
		caught=$((caught + 1))
	else
		v=MISSED
	fi
	{
		echo "$v $name (run.sh rc=$rc, owner $owner; failing tests:$fails)"
		sed 's/^/    /' "$d/mutation.diff"
		grep -hE "^FAIL $owner .*:[0-9]+: " "$d/run.log" 2>/dev/null | head -3 | sed 's/^/    | /'
	} >> "$M/summary.txt.tmp"
done
echo "mutations: $caught/25 caught" >> "$M/summary.txt.tmp"
mv -f "$M/summary.txt.tmp" "$M/summary.txt"
cat "$M/summary.txt"
[ "$caught" = 25 ]
