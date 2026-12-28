/* SPDX-License-Identifier: MIT
 *
 * t_ab.c: A/B container tests.
 *   - basic read/write, alternation, identity (-ESTALE), -ENOBUFS, grow;
 *   - crash simulation: every mutating I/O step of every write path
 *     (create, in-place into either half, grow, replace of a torn file) is
 *     cut with the in-flight write lost, half-written, garbled or complete;
 *     after each cut the newest valid header must have a good payload and
 *     the last good save (or the new one) must load; then a second write is
 *     cut at every step too (a new process, no memo) and something must
 *     still load;
 *   - a cut inside a rename (kernel patch 0005 order): the ".new" is read
 *     when <path> has no valid half, and renamed into place by the next
 *     save;
 *   - damage: truncated or garbled halves, junk files;
 *   - which save would load, checked in pieces (frog_ab_peek, frog_ab_check),
 *     one half alone (frog_ab_read_half), a full card (/dev/full), a child or
 *     nothing (frog_ab_try_async);
 *   - what is remembered of a damaged or unreadable half (t_ab_memo);
 *   - seq wrap-around;
 *   - asynchronous writer: CLONE_VM | SIGCHLD only (or, under qemu-user,
 *     the SIGCHLD-only fallback), parent descriptors untouched, payload
 *     copied, serialisation with synchronous writes.
 */
#define _GNU_SOURCE
#include "ftest.h"
#include "frog_ab.h"
#include "frog_priv.h"
#include "frog_sys.h"
#include "frog_test_hooks.h"

#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef CLONE_VM
#define CLONE_VM 0x00000100
#endif
#ifndef CLONE_FS
#define CLONE_FS 0x00000200
#endif
#ifndef CLONE_FILES
#define CLONE_FILES 0x00000400
#endif

#define MAXF (64 * 1024)

static frog_ab_id_t mkid(void)
{
	frog_ab_id_t id;

	memset(&id, 0, sizeof(id));
	id.kind = FROG_AB_KIND_SRAM;
	id.system = FROG_SYS_SNES;
	id.core_abi = 3;
	strcpy(id.core, "snes9x2005");
	id.rom_size = 1048576;
	id.rom_crc = 0xdeadbeefu;
	strcpy(id.name, "Test Game");
	return id;
}

static void pattern(uint8_t *p, size_t n, uint32_t tag)
{
	uint32_t s = tag * 2654435761u + 1;
	size_t i;

	for (i = 0; i < n; i++)
		p[i] = (uint8_t)fx_rand(&s);
}

/* ---- an independent reader of the on-disk format ---- */
typedef struct {
	int valid;
	uint64_t seq;
	uint32_t len, crc, cap;
	int payload_ok;
} rawh_t;

static size_t hsize(uint32_t cap)
{
	return (512 + (size_t)cap + 4095) / 4096 * 4096;
}

static void rawh(const uint8_t *f, size_t fsize, size_t off, rawh_t *h)
{
	memset(h, 0, sizeof(*h));
	if (off + 512 > fsize || memcmp(f + off, "FROGAB01", 8) != 0 ||
	    frog_get_le32(f + off + 8) != 1 ||
	    frog_get_le32(f + off + 508) != frog_crc32(0, f + off, 508))
		return;
	h->seq = frog_get_le64(f + off + 40);
	h->len = frog_get_le32(f + off + 48);
	h->crc = frog_get_le32(f + off + 52);
	h->cap = frog_get_le32(f + off + 56);
	/* as the library: a half is valid only with its payload inside the file */
	if (!h->cap || h->len > h->cap || off + 512 + h->len > fsize)
		return;
	h->valid = 1;
	h->payload_ok = frog_crc32(0, f + off + 512, h->len) == h->crc;
}

static uint8_t fbuf[2 * MAXF];

/* Both halves as found on disk (B at A's H, or at size/2). */
static size_t raw_halves(const char *path, rawh_t *a, rawh_t *b, size_t *H)
{
	size_t n = 0;

	memset(a, 0, sizeof(*a));
	memset(b, 0, sizeof(*b));
	*H = 0;
	if (fx_read(path, fbuf, sizeof(fbuf), &n) != 0)
		return 0;
	rawh(fbuf, n, 0, a);
	*H = a->valid ? hsize(a->cap) : n / 2 / 4096 * 4096;
	if (*H)
		rawh(fbuf, n, *H, b);
	if (b->valid && hsize(b->cap) != *H)
		b->valid = 0;
	return n;
}

static int newer(uint64_t x, uint64_t y)
{
	return (int64_t)(x - y) > 0;
}

/* Invariant of the protocol: the newest valid header has a good payload. */
static int newest_ok(const char *path)
{
	rawh_t a, b;
	size_t H;

	raw_halves(path, &a, &b, &H);
	if (a.valid && b.valid)
		return newer(a.seq, b.seq) ? a.payload_ok : b.payload_ok;
	if (a.valid)
		return a.payload_ok;
	if (b.valid)
		return b.payload_ok;
	return 1;
}

/* <path> itself has a valid header (not only its ".new") */
static int path_has_valid(const char *path)
{
	rawh_t a, b;
	size_t H;

	raw_halves(path, &a, &b, &H);
	return a.valid || b.valid;
}

/* ---- file snapshots (the file and its "<path>.new") ---- */
typedef struct {
	int exists, new_exists;
	size_t len, new_len;
	uint8_t *data, *new_data;
} snap_t;

static void snap_take(const char *path, snap_t *s)
{
	char np[1100];

	memset(s, 0, sizeof(*s));
	snprintf(np, sizeof(np), "%s.new", path);
	s->data = malloc(2 * MAXF);
	s->new_data = malloc(2 * MAXF);
	s->exists = fx_read(path, s->data, 2 * MAXF, &s->len) == 0;
	s->new_exists = fx_read(np, s->new_data, 2 * MAXF, &s->new_len) == 0;
}

static void snap_restore(const char *path, const snap_t *s)
{
	char np[1100];

	snprintf(np, sizeof(np), "%s.new", path);
	unlink(path);
	unlink(np);
	if (s->exists)
		fx_write(path, s->data, s->len);
	if (s->new_exists)
		fx_write(np, s->new_data, s->new_len);
}

static void snap_free(snap_t *s)
{
	free(s->data);
	free(s->new_data);
}

/* Read the file; returns which of the candidate payloads it holds
 * (index), -1 for none of them, or the negative read error - 100. */
static int which(const char *path, const uint8_t *const *cands, const size_t *lens, int n)
{
	static uint8_t got[MAXF];
	size_t len = 0;
	uint64_t seq;
	frog_ab_id_t id = mkid();
	int r = frog_ab_read(path, &id, got, sizeof(got), &len, &seq), i;

	if (r)
		return r - 100;
	for (i = 0; i < n; i++)
		if (lens[i] == len && memcmp(cands[i], got, len) == 0)
			return i;
	return -1;
}

void t_ab_basic(void)
{
	const char *dir = fx_tmpdir("ab-basic");
	char path[1024];
	static uint8_t p1[1000], p2[700], p3[5000], got[8000];
	frog_ab_id_t id = mkid(), e;
	rawh_t a, b;
	size_t H, len;
	uint64_t seq;

	snprintf(path, sizeof(path), "%s/sub/dir/game.sav", dir);
	pattern(p1, sizeof(p1), 1);
	pattern(p2, sizeof(p2), 2);
	pattern(p3, sizeof(p3), 3);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), -ENOENT);
	CHECK_EQ(frog_ab_has_valid(path, &id), 0);
	CHECK_EQ(frog_ab_write(path, &id, p1, sizeof(p1), 2000), 0); /* creates sub/dir */
	CHECK_EQ(fx_size(path), 2 * 4096);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK_EQ(len, sizeof(p1));
	CHECK_EQ(seq, 1);
	CHECK(memcmp(got, p1, len) == 0);
	CHECK_EQ(frog_ab_has_valid(path, &id), 1);
	raw_halves(path, &a, &b, &H);
	CHECK(a.valid && a.seq == 1 && a.cap == 2000 && a.payload_ok);
	CHECK(!b.valid);

	CHECK_EQ(frog_ab_write(path, &id, p2, sizeof(p2), 2000), 0);
	raw_halves(path, &a, &b, &H);
	CHECK(b.valid && b.seq == 2 && b.len == sizeof(p2) && b.payload_ok);
	CHECK(a.valid && a.seq == 1);
	CHECK_EQ(frog_ab_read(path, NULL, got, sizeof(got), &len, &seq), 0);
	CHECK_EQ(seq, 2);
	CHECK(len == sizeof(p2) && memcmp(got, p2, len) == 0);
	/* alternation */
	CHECK_EQ(frog_ab_write(path, &id, p1, sizeof(p1), 2000), 0);
	raw_halves(path, &a, &b, &H);
	CHECK(a.seq == 3 && b.seq == 2);
	CHECK_EQ(frog_ab_write(path, &id, p2, sizeof(p2), 2000), 0);
	raw_halves(path, &a, &b, &H);
	CHECK(a.seq == 3 && b.seq == 4);
	CHECK_EQ(fx_size(path), 2 * 4096); /* in place: the size never changes */

	/* -ENOBUFS, then identity checks */
	len = 0;
	CHECK_EQ(frog_ab_read(path, &id, got, 10, &len, &seq), -ENOBUFS);
	CHECK_EQ(len, sizeof(p2));
	e = id;
	e.rom_crc = 0x1234;
	CHECK_EQ(frog_ab_read(path, &e, got, sizeof(got), &len, &seq), -ESTALE);
	CHECK_EQ(frog_ab_has_valid(path, &e), 0);
	e = id;
	strcpy(e.core, "gambatte");
	CHECK_EQ(frog_ab_read(path, &e, got, sizeof(got), &len, &seq), -ESTALE);
	e = id;
	e.kind = FROG_AB_KIND_STATE;
	CHECK_EQ(frog_ab_read(path, &e, got, sizeof(got), &len, &seq), -ESTALE);
	e = id;
	e.core_abi = 4;
	CHECK_EQ(frog_ab_read(path, &e, got, sizeof(got), &len, &seq), -ESTALE);
	e = id;
	e.system = FROG_SYS_NES;
	CHECK_EQ(frog_ab_read(path, &e, got, sizeof(got), &len, &seq), -ESTALE);
	e = id;
	e.rom_size = 99;
	CHECK_EQ(frog_ab_read(path, &e, got, sizeof(got), &len, &seq), -ESTALE);
	memset(&e, 0, sizeof(e)); /* all zero: nothing compared */
	CHECK_EQ(frog_ab_read(path, &e, got, sizeof(got), &len, &seq), 0);
	e.kind = FROG_AB_KIND_SRAM; /* only the non-zero fields count */
	strcpy(e.name, "other name is informational");
	CHECK_EQ(frog_ab_read(path, &e, got, sizeof(got), &len, &seq), 0);

	/* grow: seq continues, new cap, old file valid until the rename */
	CHECK_EQ(frog_ab_write(path, &id, p3, sizeof(p3), 2000), 0);
	CHECK_EQ(fx_size(path), 2 * 8192);
	raw_halves(path, &a, &b, &H);
	CHECK(a.valid && a.seq == 5 && a.cap == sizeof(p3) && a.payload_ok);
	CHECK(!b.valid);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 5 && len == sizeof(p3) && memcmp(got, p3, len) == 0);
	CHECK_EQ(frog_ab_write(path, &id, p1, sizeof(p1), 2000), 0);
	raw_halves(path, &a, &b, &H);
	CHECK(b.valid && b.seq == 6 && b.cap == sizeof(p3));
	CHECK_EQ(fx_size(path), 2 * 8192);
	CHECK(!fx_exists(strcat(strcpy((char *)got, path), ".new")));

	/* zero-length payload */
	CHECK_EQ(frog_ab_write(path, &id, NULL, 0, 2000), 0);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(len == 0 && seq == 7);
	CHECK_EQ(frog_ab_write(path, NULL, p1, 1, 1), -EINVAL);
	CHECK_EQ(frog_ab_write(path, &id, NULL, 5, 1), -EINVAL);
}

/* ---- crash simulation ---- */

struct scen {
	const char *name;
	int setup; /* 0 none, 1 one save, 2 two saves, 3 two saves + torn (cut) */
	size_t new_len;
};

static void setup_scen(const char *path, int setup, const uint8_t *p1, const uint8_t *p2)
{
	frog_ab_id_t id = mkid();
	char np[1100];

	snprintf(np, sizeof(np), "%s.new", path);
	unlink(path);
	unlink(np);
	frog_ab_test_crash(-1, FROG_AB_CRASH_NONE, 0);
	if (setup >= 1)
		CHECK_EQ(frog_ab_write(path, &id, p1, 900, 1000), 0);
	if (setup >= 2)
		CHECK_EQ(frog_ab_write(path, &id, p2, 800, 1000), 0);
	if (setup == 3)
		CHECK_EQ(truncate(path, 4096 + 600), 0); /* B's payload cut short */
	frog_ab_test_forget();
}

void t_ab_crash(void)
{
	static const struct scen scens[] = {
		{ "create", 0, 700 },
		{ "inplace-B", 1, 700 },
		{ "inplace-A", 2, 700 },
		{ "grow", 2, 3000 },
		{ "replace-torn", 3, 700 },
	};
	static uint8_t p1[MAXF], p2[MAXF], p3[MAXF], p4[MAXF];
	const char *dir = fx_tmpdir("ab-crash");
	frog_ab_id_t id = mkid();
	char path[1024];
	size_t s;
	unsigned long cuts = 0, double_cuts = 0, rename_window = 0, from_new = 0;
	int mid_from_new;

	snprintf(path, sizeof(path), "%s/crash.sav", dir);
	pattern(p1, sizeof(p1), 11);
	pattern(p2, sizeof(p2), 12);
	pattern(p3, sizeof(p3), 13);
	pattern(p4, sizeof(p4), 14);
	for (s = 0; s < sizeof(scens) / sizeof(scens[0]); s++) {
		const struct scen *sc = &scens[s];
		const uint8_t *cands[4] = { p1, p2, p3, p4 };
		size_t lens[4] = { 900, 800, sc->new_len, 600 };
		int old_idx = sc->setup == 0 ? -1 : sc->setup == 1 ? 0 : sc->setup == 2 ? 1 : 0;
		long steps, at;
		int mode;
		snap_t base;

		setup_scen(path, sc->setup, p1, p2);
		snap_take(path, &base);
		frog_ab_test_crash(-1, FROG_AB_CRASH_NONE, 0);
		CHECK_EQ(frog_ab_write(path, &id, p3, sc->new_len, 1000), 0);
		steps = frog_ab_test_steps();
		CHECK(steps >= 4);
		CHECK_EQ(which(path, cands, lens, 4), 2);
		printf("     %s: %ld write steps\n", sc->name, steps);
		for (at = 0; at < steps; at++) {
			for (mode = FROG_AB_CRASH_NONE; mode <= FROG_AB_CRASH_FULL; mode++) {
				snap_t mid;
				int w, at2, mode2;

				snap_restore(path, &base);
				frog_ab_test_forget();
				frog_ab_test_crash(at, mode, (uint32_t)(at * 4 + mode + 1));
				CHECK_EQ(frog_ab_write(path, &id, p3, sc->new_len, 1000), -EIO);
				frog_ab_test_crash(-1, FROG_AB_CRASH_NONE, 0);
				cuts++;
				if (!newest_ok(path)) {
					CHECK(!"newest valid header has a bad payload");
					fprintf(stderr, "     scenario %s cut at %ld mode %d\n", sc->name,
						at, mode);
				}
				w = which(path, cands, lens, 4);
				if (w >= 0 && !path_has_valid(path))
					from_new++;
				if (old_idx >= 0) {
					/* the last good save or the new one */
					if (!(w == old_idx || w == 2)) {
						CHECK(w == old_idx || w == 2);
						fprintf(stderr, "     scenario %s cut at %ld mode %d -> %d\n",
							sc->name, at, mode, w);
					}
				} else {
					CHECK(w == 2 || w == -ENOENT - 100 || w == -EBADMSG - 100);
				}
				/* second cut, in a new process (no memo), at every step */
				snap_take(path, &mid);
				mid_from_new = w >= 0 && !path_has_valid(path);
				for (at2 = 0;; at2++) {
					int done = 0;

					for (mode2 = FROG_AB_CRASH_NONE; mode2 <= FROG_AB_CRASH_FULL; mode2++) {
						int r, w2;

						snap_restore(path, &mid);
						frog_ab_test_forget();
						frog_ab_test_crash(at2, mode2, (uint32_t)(at2 * 7 + mode2 + 3));
						r = frog_ab_write(path, &id, p4, 600, 1000);
						frog_ab_test_crash(-1, FROG_AB_CRASH_NONE, 0);
						w2 = which(path, cands, lens, 4);
						if (r == 0) {
							CHECK_EQ(w2, 3);
							done = 1;
							break;
						}
						double_cuts++;
						CHECK(newest_ok(path));
						/* the one window frog_ab cannot close: w came from
						 * "<path>.new" alone (the first cut was inside the
						 * creation's rename) and this cut falls between the
						 * removal of the source entry and the new target
						 * entry of the rename that recovers it (patch 0005) */
						if (w >= 0 && mid_from_new && at2 == 0 &&
						    mode2 == FROG_AB_CRASH_GARBLE && w2 == -EBADMSG - 100) {
							rename_window++;
							continue;
						}
						if (w >= 0 && !(w2 == w || w2 == 3 || w2 == old_idx ||
								w2 == 2)) {
							CHECK(!"double cut lost every save");
							fprintf(stderr,
								"     %s cut %ld/%d then %d/%d -> %d (was %d)\n",
								sc->name, at, mode, at2, mode2, w2, w);
						}
					}
					if (done || at2 > 64)
						break;
				}
				snap_free(&mid);
				/* recovery: a plain write always succeeds afterwards */
				snap_restore(path, &base);
				frog_ab_test_forget();
				frog_ab_test_crash(at, mode, 5);
				(void)frog_ab_write(path, &id, p3, sc->new_len, 1000);
				frog_ab_test_crash(-1, FROG_AB_CRASH_NONE, 0);
				CHECK_EQ(frog_ab_write(path, &id, p4, 600, 1000), 0);
				CHECK_EQ(which(path, cands, lens, 4), 3);
			}
		}
		snap_free(&base);
	}
	printf("     %lu single cuts, %lu double cuts checked; %lu loads from \"<path>.new\", "
	       "%lu second cuts inside its recovering rename\n",
	       cuts, double_cuts, from_new, rename_window);
	CHECK(from_new > 0);
	CHECK(rename_window > 0);
	frog_ab_test_crash(-1, FROG_AB_CRASH_NONE, 0);
}

/* A power cut inside a rename (Frog2000 kernel patch 0005 order): <path>
 * empty or missing next to the whole "<path>.new" is read from the ".new";
 * the next save renames it into place first; a valid <path>, a stale one
 * or an unfinished ".new" never take the ".new". */
void t_ab_rename_cut(void)
{
	static uint8_t p1[900], p2[800], p3[3000], got[MAXF];
	const char *dir = fx_tmpdir("ab-rename");
	frog_ab_id_t id = mkid(), e;
	char path[1024], np[1100];
	rawh_t a, b;
	size_t len, H;
	uint64_t seq;
	long steps;

	snprintf(path, sizeof(path), "%s/r.sav", dir);
	snprintf(np, sizeof(np), "%s.new", path);
	pattern(p1, sizeof(p1), 31);
	pattern(p2, sizeof(p2), 32);
	pattern(p3, sizeof(p3), 33);

	/* the creation is one file and one rename: its last step */
	frog_ab_test_crash(-1, FROG_AB_CRASH_NONE, 0);
	CHECK_EQ(frog_ab_write(path, &id, p1, sizeof(p1), 1000), 0);
	steps = frog_ab_test_steps();
	raw_halves(path, &a, &b, &H);
	CHECK(a.valid && a.seq == 1 && a.payload_ok && !b.valid);
	CHECK(!fx_exists(np));

	/* cut after the target's empty entry: <path> empty, ".new" whole */
	unlink(path);
	frog_ab_test_crash(steps - 1, FROG_AB_CRASH_PREFIX, 1);
	CHECK_EQ(frog_ab_write(path, &id, p1, sizeof(p1), 1000), -EIO);
	frog_ab_test_crash(-1, FROG_AB_CRASH_NONE, 0);
	CHECK_EQ(fx_size(path), 0);
	CHECK(fx_exists(np));
	len = 0;
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(len == sizeof(p1) && seq == 1 && memcmp(got, p1, len) == 0);
	CHECK_EQ(frog_ab_has_valid(path, &id), 1);
	CHECK_EQ(frog_ab_read(path, &id, got, 10, &len, &seq), -ENOBUFS);
	CHECK_EQ(len, sizeof(p1));
	e = id;
	e.rom_crc = 1;
	CHECK_EQ(frog_ab_read(path, &e, got, sizeof(got), &len, &seq), -EBADMSG);
	CHECK_EQ(frog_ab_has_valid(path, &e), 0);
	/* the next save renames it into place and goes into the other half */
	CHECK_EQ(frog_ab_write(path, &id, p2, sizeof(p2), 1000), 0);
	CHECK(!fx_exists(np));
	raw_halves(path, &a, &b, &H);
	CHECK(a.valid && a.seq == 1 && a.payload_ok && b.valid && b.seq == 2 && b.payload_ok);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 2 && len == sizeof(p2) && memcmp(got, p2, len) == 0);

	/* cut after the source entry went too: the first save is lost, cleanly */
	unlink(path);
	frog_ab_test_crash(steps - 1, FROG_AB_CRASH_GARBLE, 1);
	CHECK_EQ(frog_ab_write(path, &id, p1, sizeof(p1), 1000), -EIO);
	frog_ab_test_crash(-1, FROG_AB_CRASH_NONE, 0);
	CHECK_EQ(fx_size(path), 0);
	CHECK(!fx_exists(np));
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), -EBADMSG);
	CHECK_EQ(frog_ab_has_valid(path, &id), 0);
	CHECK_EQ(frog_ab_write(path, &id, p2, sizeof(p2), 1000), 0);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 1 && len == sizeof(p2) && memcmp(got, p2, len) == 0);

	/* cut before the rename: no <path>, ".new" whole */
	unlink(path);
	frog_ab_test_crash(steps - 1, FROG_AB_CRASH_NONE, 1);
	CHECK_EQ(frog_ab_write(path, &id, p1, sizeof(p1), 1000), -EIO);
	frog_ab_test_crash(-1, FROG_AB_CRASH_NONE, 0);
	CHECK(!fx_exists(path) && fx_exists(np));
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(len == sizeof(p1) && memcmp(got, p1, len) == 0);
	CHECK_EQ(frog_ab_write(path, &id, p2, sizeof(p2), 1000), 0);
	CHECK(!fx_exists(np));
	raw_halves(path, &a, &b, &H);
	CHECK(a.seq == 1 && b.seq == 2 && a.payload_ok && b.payload_ok);

	/* grow cut inside its rename: the old file stays, whatever the step */
	{
		int mode;

		for (mode = FROG_AB_CRASH_NONE; mode <= FROG_AB_CRASH_GARBLE; mode++) {
			unlink(path);
			unlink(np);
			CHECK_EQ(frog_ab_write(path, &id, p1, sizeof(p1), 1000), 0);
			frog_ab_test_crash(-1, FROG_AB_CRASH_NONE, 0);
			CHECK_EQ(frog_ab_write(path, &id, p3, sizeof(p3), 1000), 0);
			steps = frog_ab_test_steps();
			unlink(path);
			unlink(np);
			CHECK_EQ(frog_ab_write(path, &id, p1, sizeof(p1), 1000), 0);
			frog_ab_test_crash(steps - 1, mode, 2);
			CHECK_EQ(frog_ab_write(path, &id, p3, sizeof(p3), 1000), -EIO);
			frog_ab_test_crash(-1, FROG_AB_CRASH_NONE, 0);
			CHECK_EQ(fx_exists(np), mode != FROG_AB_CRASH_GARBLE);
			CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
			CHECK(seq == 1 && len == sizeof(p1) && memcmp(got, p1, len) == 0);
			/* a valid <path> wins: the next save is in place, ".new" untouched */
			CHECK_EQ(frog_ab_write(path, &id, p2, sizeof(p2), 1000), 0);
			CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
			CHECK(seq == 2 && len == sizeof(p2) && memcmp(got, p2, len) == 0);
			CHECK_EQ(fx_size(path), 2 * 4096);
		}
	}

	/* a stale <path> (another identity) never takes the ".new" */
	unlink(path);
	unlink(np);
	e = id;
	e.rom_crc = 7;
	CHECK_EQ(frog_ab_write(path, &e, p2, sizeof(p2), 1000), 0);
	CHECK_EQ(frog_ab_write(np, &id, p1, sizeof(p1), 1000), 0);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), -ESTALE);
	CHECK_EQ(frog_ab_has_valid(path, &id), 0);

	/* an unfinished ".new" (payload CRC fails, or a torn file) is never
	 * taken, and the next save replaces it */
	unlink(path);
	CHECK_EQ(fx_write(path, "", 0), 0);
	{
		int fd = open(np, O_WRONLY | O_CLOEXEC);

		CHECK(fd >= 0);
		if (fd >= 0) {
			CHECK_EQ(frog_pwrite_full(fd, "xx", 2, 512 + 10), 0);
			close(fd);
		}
	}
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), -EBADMSG);
	CHECK_EQ(truncate(np, 4096 + 100), 0);
	CHECK_EQ(frog_ab_has_valid(path, &id), 0);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), -EBADMSG);
	CHECK_EQ(frog_ab_write(path, &id, p3, sizeof(p3), 1000), 0);
	CHECK(!fx_exists(np));
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 1 && len == sizeof(p3) && memcmp(got, p3, len) == 0);
	frog_ab_test_forget();
}

static void garble(const char *path, long off, size_t n, uint32_t seed)
{
	uint8_t junk[4096];
	size_t i;
	int fd = open(path, O_WRONLY | O_CLOEXEC);

	for (i = 0; i < n && i < sizeof(junk); i++)
		junk[i] = (uint8_t)fx_rand(&seed);
	if (fd >= 0) {
		CHECK_EQ(frog_pwrite_full(fd, junk, n, off), 0);
		close(fd);
	}
}

void t_ab_damage(void)
{
	static uint8_t p1[900], p2[800], p3[700], got[MAXF], before[4096];
	const uint8_t *cands[3] = { p1, p2, p3 };
	size_t lens[3] = { sizeof(p1), sizeof(p2), sizeof(p3) }, n, H;
	const char *dir = fx_tmpdir("ab-damage");
	frog_ab_id_t id = mkid();
	char path[1024];
	rawh_t a, b;
	size_t len;
	uint64_t seq;

	snprintf(path, sizeof(path), "%s/d.sav", dir);
	pattern(p1, sizeof(p1), 21);
	pattern(p2, sizeof(p2), 22);
	pattern(p3, sizeof(p3), 23);
#define TWO_SAVES()                                                      \
	do {                                                             \
		unlink(path);                                            \
		frog_ab_test_forget();                                   \
		CHECK_EQ(frog_ab_write(path, &id, p1, sizeof(p1), 1000), 0); \
		CHECK_EQ(frog_ab_write(path, &id, p2, sizeof(p2), 1000), 0); \
	} while (0)

	/* garbled header of the newest half (B): the older one loads */
	TWO_SAVES();
	garble(path, 4096, 512, 1);
	CHECK_EQ(which(path, cands, lens, 3), 0);
	CHECK_EQ(frog_ab_has_valid(path, &id), 1);
	CHECK_EQ(frog_ab_write(path, &id, p3, sizeof(p3), 1000), 0);
	raw_halves(path, &a, &b, &H);
	CHECK(a.seq == 1 && b.valid && b.seq == 2); /* the broken half was rewritten */
	CHECK_EQ(which(path, cands, lens, 3), 2);

	/* garbled header of A: B is found at size/2 */
	TWO_SAVES();
	garble(path, 0, 512, 2);
	CHECK_EQ(which(path, cands, lens, 3), 1);
	/* ... and by scanning when the file has grown a tail */
	{
		int fd = open(path, O_WRONLY | O_APPEND | O_CLOEXEC);

		CHECK(fd >= 0);
		if (fd >= 0) {
			CHECK_EQ(write(fd, before, 4096), 4096);
			CHECK_EQ(write(fd, before, 4096), 4096);
			close(fd);
		}
	}
	CHECK_EQ(fx_size(path), 4 * 4096);
	CHECK_EQ(which(path, cands, lens, 3), 1);
	CHECK_EQ(frog_ab_write(path, &id, p3, sizeof(p3), 1000), 0); /* rebuilt */
	CHECK_EQ(fx_size(path), 2 * 4096);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 3 && len == sizeof(p3));

	/* garbled payload of the newest half: older loads; the memo makes the
	 * next save overwrite the broken half, never the only good one */
	TWO_SAVES();
	garble(path, 4096 + 512 + 100, 50, 3);
	CHECK_EQ(which(path, cands, lens, 3), 0);
	CHECK_EQ(fx_read(path, before, sizeof(before), &n), 0); /* half A */
	CHECK_EQ(frog_ab_write(path, &id, p3, sizeof(p3), 1000), 0);
	CHECK_EQ(fx_read(path, got, 4096, &n), 0);
	CHECK(memcmp(before, got, 4096) == 0); /* A untouched */
	CHECK_EQ(which(path, cands, lens, 3), 2);
	raw_halves(path, &a, &b, &H);
	CHECK(a.seq == 1 && b.seq == 3 && b.payload_ok); /* a new number: t_ab_memo */

	/* B cut off: A loads; the next save rebuilds the file */
	TWO_SAVES();
	CHECK_EQ(truncate(path, 4096), 0);
	CHECK_EQ(which(path, cands, lens, 3), 0);
	CHECK_EQ(frog_ab_write(path, &id, p3, sizeof(p3), 1000), 0);
	CHECK_EQ(fx_size(path), 2 * 4096);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 2 && len == sizeof(p3) && memcmp(got, p3, len) == 0); /* A's seq + 1 */
	/* B's payload cut short */
	TWO_SAVES();
	CHECK_EQ(truncate(path, 4096 + 600), 0);
	CHECK_EQ(which(path, cands, lens, 3), 0);
	/* A truncated inside its own payload: nothing valid */
	TWO_SAVES();
	CHECK_EQ(truncate(path, 700), 0);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), -EBADMSG);
	CHECK_EQ(frog_ab_has_valid(path, &id), 0);
	CHECK_EQ(frog_ab_write(path, &id, p3, sizeof(p3), 1000), 0);
	CHECK_EQ(which(path, cands, lens, 3), 2);

	/* both headers garbled: nothing loads; a save starts over in place */
	TWO_SAVES();
	garble(path, 0, 512, 4);
	garble(path, 4096, 512, 5);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), -EBADMSG);
	CHECK_EQ(frog_ab_write(path, &id, p3, sizeof(p3), 1000), 0);
	CHECK_EQ(fx_size(path), 2 * 4096);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 1 && len == sizeof(p3));

	/* junk and empty files */
	{
		uint8_t junk[5000];
		uint32_t s = 77;
		size_t i;

		for (i = 0; i < sizeof(junk); i++)
			junk[i] = (uint8_t)fx_rand(&s);
		CHECK_EQ(fx_write(path, junk, sizeof(junk)), 0);
		CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), -EBADMSG);
		CHECK_EQ(frog_ab_write(path, &id, p1, sizeof(p1), 1000), 0);
		CHECK_EQ(which(path, cands, lens, 3), 0);
		CHECK_EQ(fx_write(path, junk, 0), 0);
		CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), -EBADMSG);
		CHECK_EQ(frog_ab_write(path, &id, p2, sizeof(p2), 1000), 0);
		CHECK_EQ(which(path, cands, lens, 3), 1);
	}
#undef TWO_SAVES
}

/* frog_ab_check() to its end, n bytes at a time: its result; *steps calls */
static int check_all(const char *path, frog_ab_ref_t *ref, size_t n, int *steps)
{
	uint8_t buf[4096];
	int r;

	for (*steps = 1; (r = frog_ab_check(path, ref, buf, n)) == 1; ++*steps)
		;
	return r;
}

void t_ab_check(void)
{
	static uint8_t p1[900], p2[800], p3[700], got[MAXF];
	const char *dir = fx_tmpdir("ab-check");
	frog_ab_id_t id = mkid(), other = mkid();
	frog_ab_ref_t ref;
	char path[1024], two[1024], np[1100];
	size_t len;
	uint64_t seq;
	int n;

	other.rom_crc ^= 1;
	snprintf(path, sizeof(path), "%s/c.sta", dir);
	snprintf(two, sizeof(two), "%s/c.sav", dir);
	pattern(p1, sizeof(p1), 51);
	pattern(p2, sizeof(p2), 52);
	pattern(p3, sizeof(p3), 53);
	frog_ab_test_forget();
	CHECK_EQ(frog_ab_peek(path, &id, &ref), 0);
	CHECK_EQ(frog_ab_write(path, &id, p1, sizeof(p1), 1000), 0);
	CHECK_EQ(frog_ab_write(path, &id, p2, sizeof(p2), 1000), 0);
	CHECK_EQ(frog_ab_peek(path, &other, &ref), 0);
	/* the newest half (B), in pieces and at once */
	CHECK_EQ(frog_ab_peek(path, &id, &ref), 1);
	CHECK(ref.seq == 2 && ref.len == sizeof(p2) && ref.off == 4096 && !ref.in_new &&
	      ref.crc == frog_crc32(0, p2, sizeof(p2)));
	CHECK_EQ(check_all(path, &ref, 300, &n), 0);
	CHECK_EQ(n, 3); /* 300 + 300 + 200 */
	CHECK_EQ(frog_ab_peek(path, &id, &ref), 1);
	CHECK_EQ(check_all(path, &ref, sizeof(p2), &n), 0);
	CHECK_EQ(n, 1);
	/* one half alone */
	CHECK_EQ(frog_ab_read_half(path, &id, 0, got, sizeof(got), &len), 0);
	CHECK(len == sizeof(p2) && memcmp(got, p2, len) == 0);
	CHECK_EQ(frog_ab_read_half(path, &id, 1, got, sizeof(got), &len), 0);
	CHECK(len == sizeof(p1) && memcmp(got, p1, len) == 0);
	CHECK_EQ(frog_ab_read_half(path, &other, 0, got, sizeof(got), &len), -ESTALE);
	/* the newest payload damaged: read_half says so and nobody remembers,
	 * the check remembers: peek then names the older half, which loads */
	garble(path, 4096 + 512 + 700, 50, 7);
	CHECK_EQ(frog_ab_read_half(path, &id, 0, got, sizeof(got), &len), -EBADMSG);
	CHECK_EQ(frog_ab_peek(path, &id, &ref), 1);
	CHECK(ref.seq == 2);
	CHECK_EQ(check_all(path, &ref, 300, &n), -EBADMSG);
	CHECK_EQ(frog_ab_peek(path, &id, &ref), 1);
	CHECK(ref.seq == 1 && ref.off == 0);
	CHECK_EQ(check_all(path, &ref, 4096, &n), 0);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == ref.seq && len == ref.len);
	/* damage in another file does not make it forget this one */
	CHECK_EQ(frog_ab_write(two, &id, p1, sizeof(p1), 1000), 0);
	garble(two, 512, 50, 8);
	CHECK_EQ(frog_ab_read(two, &id, got, sizeof(got), &len, &seq), -EBADMSG);
	CHECK_EQ(frog_ab_has_valid(two, &id), 0);
	CHECK_EQ(frog_ab_peek(path, &id, &ref), 1);
	CHECK(ref.seq == 1);
	/* and the save after that goes over the damaged half */
	CHECK_EQ(frog_ab_write(path, &id, p3, sizeof(p3), 1000), 0);
	CHECK_EQ(frog_ab_read_half(path, &id, 1, got, sizeof(got), &len), 0);
	CHECK(len == sizeof(p1) && memcmp(got, p1, len) == 0);
	/* a whole ".new" beside an empty file (a cut inside the rename) */
	snprintf(np, sizeof(np), "%s.new", path);
	CHECK_EQ(rename(path, np), 0);
	CHECK_EQ(fx_write(path, p1, 0), 0);
	CHECK_EQ(frog_ab_peek(path, &id, &ref), 1);
	CHECK(ref.in_new && ref.len == sizeof(p3));
	CHECK_EQ(check_all(path, &ref, 512, &n), 0);
	CHECK_EQ(frog_ab_read_half(path, &id, 0, got, sizeof(got), &len), 0);
	CHECK(len == sizeof(p3) && memcmp(got, p3, len) == 0);
	CHECK_EQ(unlink(np), 0);
	CHECK_EQ(unlink(path), 0);

	/* a full card: nothing is left behind, by the caller or the child */
	CHECK_EQ(symlink("/dev/full", np), 0);
	CHECK_EQ(frog_ab_write(path, &id, p1, sizeof(p1), 1000), -ENOSPC);
	CHECK(!fx_exists(np) && !fx_exists(path));
	CHECK_EQ(frog_ab_async_init(4000), 0);
	CHECK_EQ(symlink("/dev/full", np), 0);
	CHECK_EQ(frog_ab_try_async(path, &id, p1, sizeof(p1), 1000), 0);
	CHECK_EQ(frog_ab_wait(), -ENOSPC);
	CHECK(!fx_exists(np) && !fx_exists(path));
	/* any other failure leaves it alone */
	CHECK_EQ(mkdir(np, 0755), 0);
	CHECK_EQ(frog_ab_try_async(path, &id, p1, sizeof(p1), 1000), 0);
	CHECK(frog_ab_wait() < 0);
	CHECK(fx_exists(np));
	CHECK_EQ(rmdir(np), 0);
	/* no child (no buffer of that size): not at all */
	CHECK_EQ(frog_ab_try_async(path, &id, got, 5000, 5000), -EAGAIN);
	CHECK(!fx_exists(path) && !fx_exists(np));
	CHECK_EQ(frog_ab_try_async(path, &id, p2, sizeof(p2), 1000), 0);
	CHECK_EQ(frog_ab_wait(), 0);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 1 && len == sizeof(p2) && memcmp(got, p2, len) == 0);
	frog_ab_test_forget();
}

/* What is remembered of a half that did not read back holds for that half
 * only, not for what is saved there next, and frog_ab_peek names what
 * frog_ab_read then takes.  Damage (a wrong CRC) and card errors (which may
 * pass) in the newest state, saves after it by the caller and by the child. */
void t_ab_memo(void)
{
	static uint8_t p[6][900], got[MAXF], whole[MAXF];
	const char *dir = fx_tmpdir("ab-memo");
	frog_ab_id_t id = mkid();
	frog_ab_ref_t ref;
	rawh_t a, b;
	char path[1024];
	size_t len, H;
	uint64_t seq;
	int async, n, i;

	for (i = 0; i < 6; i++)
		pattern(p[i], sizeof(p[i]), 60 + (uint32_t)i);
	CHECK_EQ(frog_ab_async_init(1000), 0);
#define PUT(k) CHECK_EQ(async ? frog_ab_write_async(path, &id, p[k], sizeof(p[k]), 1000) || frog_ab_wait() : \
			frog_ab_write(path, &id, p[k], sizeof(p[k]), 1000), 0)
#define PEEK(s) do {                                                              \
		CHECK_EQ(frog_ab_peek(path, &id, &ref), 1);                       \
		CHECK_EQ(ref.seq, s);                                             \
	} while (0)
#define GET(s, k) do {                                                            \
		CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0); \
		CHECK(seq == (s) && len == sizeof(p[k]) && memcmp(got, p[k], len) == 0); \
	} while (0)
	for (async = 0; async < 2; async++) {
		snprintf(path, sizeof(path), "%s/m%d.sta", dir, async);
		/* damaged, found by the menu's check, then three saves: each is
		 * the one named and loaded, and they take turns */
		frog_ab_test_forget();
		PUT(0);
		PUT(1);
		CHECK_EQ(fx_read(path, whole, sizeof(whole), &len), 0);
		garble(path, 4096 + 512 + 700, 50, 9);
		PEEK(2);
		CHECK_EQ(check_all(path, &ref, 300, &n), -EBADMSG);
		PEEK(1);
		GET(1, 0);
		/* it reads well after all: what is named is still what loads */
		CHECK_EQ(fx_write(path, whole, len = 2 * 4096), 0);
		PEEK(1);
		GET(1, 0);
		PUT(2);
		PEEK(3);
		CHECK_EQ(check_all(path, &ref, 300, &n), 0);
		GET(3, 2);
		raw_halves(path, &a, &b, &H);
		CHECK(a.seq == 1 && b.seq == 3 && a.payload_ok && b.payload_ok);
		PUT(3);
		raw_halves(path, &a, &b, &H);
		CHECK(a.seq == 4 && b.seq == 3 && a.payload_ok && b.payload_ok);
		PEEK(4);
		GET(4, 3);
		PUT(4);
		raw_halves(path, &a, &b, &H);
		CHECK(a.seq == 4 && b.seq == 5 && a.payload_ok && b.payload_ok);
		PEEK(5);
		/* the content that was there before the damage, saved again */
		garble(path, 4096 + 512 + 700, 50, 9);
		PEEK(5);
		CHECK_EQ(check_all(path, &ref, 300, &n), -EBADMSG);
		PUT(4);
		PEEK(6);
		GET(6, 4);
	}

	/* a card error that passes: the newest state stays the one named, the
	 * check goes on where it stopped, and nothing is held against it */
	frog_ab_test_forget();
	PEEK(6);
	CHECK_EQ(frog_ab_check(path, &ref, got, 300), 1);
	frog_ab_test_eio("m1.sta:4908:6000:2");
	CHECK_EQ(frog_ab_check(path, &ref, got, 300), -EIO);
	PEEK(6); /* (starts again, as the next menu would) */
	CHECK_EQ(frog_ab_check(path, &ref, got, 300), 1);
	CHECK_EQ(frog_ab_check(path, &ref, got, 300), -EIO);
	CHECK_EQ(frog_ab_check(path, &ref, got, 300), 1);
	CHECK_EQ(frog_ab_check(path, &ref, got, 300), 0);
	GET(6, 4);
	PUT(5); /* over the older one */
	raw_halves(path, &a, &b, &H);
	CHECK(a.seq == 7 && b.seq == 6);
	/* one while the state is loaded: the older one loads, the newest is
	 * still the one named, and it is the one that loads when it can */
	frog_ab_test_eio("m1.sta:512:1000:1");
	GET(6, 4);
	PEEK(7);
	GET(7, 5);
	/* one that stays: the next save goes there, not over the good one */
	frog_ab_test_eio("m1.sta:512:1000:1");
	GET(6, 4);
	frog_ab_test_eio(NULL);
	PUT(0);
	raw_halves(path, &a, &b, &H);
	CHECK(a.seq == 8 && b.seq == 6);
	PEEK(8);
	CHECK_EQ(ref.unread, 0);
	/* one in the newest header: the other half is named, with a warning */
	frog_ab_test_eio("m1.sta:0:512:1");
	PEEK(6);
	CHECK_EQ(ref.unread, 1);
	PEEK(8);
	CHECK_EQ(ref.unread, 0);
	frog_ab_test_eio(NULL);
	frog_ab_test_forget();

	/* all files of a game, the newest half of each damaged: every one is
	 * still known when all have been read, also when one half is damaged
	 * again and again; no save goes over the good half */
	async = 0;
#define FILE_NO(i) snprintf(path, sizeof(path), "%s/all%d.sta", dir, i)
	for (i = 0; i < 10; i++) {
		FILE_NO(i);
		PUT(0);
		PUT(1);
		garble(path, 4096 + 512 + 700, 50, 9);
	}
	for (i = 0; i < 10; i++) {
		FILE_NO(i);
		GET(1, 0);
	}
	for (n = 0; n < 40; n++) {
		PUT(1 + n % 4);
		garble(path, 4096 + 512 + 700, 50, 9);
		GET(1, 0);
	}
	for (i = 0; i < 9; i++) {
		FILE_NO(i);
		PUT(2);
		raw_halves(path, &a, &b, &H);
		CHECK(a.seq == 1 && a.payload_ok && b.seq == 3 && b.payload_ok);
	}
#undef FILE_NO
	frog_ab_test_forget();
#undef PUT
#undef PEEK
#undef GET
}

static void set_seq(const char *path, long off, uint64_t seq)
{
	uint8_t h[512];
	int fd = open(path, O_RDWR | O_CLOEXEC);

	CHECK(fd >= 0);
	if (fd < 0)
		return;
	CHECK_EQ(frog_pread_full(fd, h, sizeof(h), off), 0);
	frog_put_le64(h + 40, seq);
	frog_put_le32(h + 508, frog_crc32(0, h, 508));
	CHECK_EQ(frog_pwrite_full(fd, h, sizeof(h), off), 0);
	close(fd);
}

void t_ab_seq_wrap(void)
{
	static uint8_t p1[300], p2[300], p3[300], p4[300], got[1000];
	const char *dir = fx_tmpdir("ab-wrap");
	frog_ab_id_t id = mkid();
	char path[1024];
	rawh_t a, b;
	size_t len, H;
	uint64_t seq;

	snprintf(path, sizeof(path), "%s/w.sav", dir);
	pattern(p1, sizeof(p1), 31);
	pattern(p2, sizeof(p2), 32);
	pattern(p3, sizeof(p3), 33);
	pattern(p4, sizeof(p4), 34);
	CHECK_EQ(frog_ab_write(path, &id, p1, sizeof(p1), 1000), 0);
	CHECK_EQ(frog_ab_write(path, &id, p2, sizeof(p2), 1000), 0);
	set_seq(path, 0, UINT64_MAX - 1);
	set_seq(path, 4096, UINT64_MAX);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == UINT64_MAX && memcmp(got, p2, sizeof(p2)) == 0);
	CHECK_EQ(frog_ab_write(path, &id, p3, sizeof(p3), 1000), 0);
	raw_halves(path, &a, &b, &H);
	CHECK(a.seq == 0 && b.seq == UINT64_MAX); /* wrapped, into the older half */
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 0 && memcmp(got, p3, sizeof(p3)) == 0);
	CHECK_EQ(frog_ab_write(path, &id, p4, sizeof(p4), 1000), 0);
	raw_halves(path, &a, &b, &H);
	CHECK(a.seq == 0 && b.seq == 1);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 1 && memcmp(got, p4, sizeof(p4)) == 0);
}

/* ---- asynchronous writer ---- */

static void check_flags(void)
{
	unsigned long f = frog_ab_test_clone_flags();

	CHECK(!(f & CLONE_FILES));
	CHECK(!(f & CLONE_FS));
	if (frog_ab_test_used_fork_fallback())
		CHECK_EQ(f, SIGCHLD);
	else
		CHECK_EQ(f, CLONE_VM | SIGCHLD);
}

void t_ab_async(void)
{
	static uint8_t p[32][2000], got[MAXF], tmp[2000];
	const char *dir = fx_tmpdir("ab-async");
	frog_ab_id_t id = mkid();
	char path[1024], other[1024];
	int i, fd, pfd[2], spins;
	rawh_t a, b;
	size_t len, H;
	uint64_t seq;

	snprintf(path, sizeof(path), "%s/a.sav", dir);
	snprintf(other, sizeof(other), "%s/other.txt", dir);
	for (i = 0; i < 32; i++)
		pattern(p[i], sizeof(p[i]), 100 + (uint32_t)i);
	frog_ab_test_crash(-1, FROG_AB_CRASH_NONE, 0);
	CHECK_EQ(frog_ab_wait(), 0);
	CHECK_EQ(frog_ab_busy(), 0);
	/* not initialised: synchronous */
	CHECK_EQ(frog_ab_write_async(path, &id, p[0], 1000, 4000), 0);
	CHECK_EQ(frog_ab_busy(), 0);
	CHECK_EQ(frog_ab_async_init(4000), 0);
	CHECK_EQ(frog_ab_async_init(4000), 0); /* again: no-op */

	/* descriptors of the parent survive the writer's close_range */
	fd = open(other, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
	CHECK(fd >= 0);
	CHECK_EQ(pipe2(pfd, O_CLOEXEC), 0);

	memcpy(tmp, p[1], sizeof(tmp));
	CHECK_EQ(frog_ab_write_async(path, &id, tmp, 1500, 4000), 0);
	memset(tmp, 0xee, sizeof(tmp)); /* the writer owns a copy */
	check_flags();
	printf("     async writer: %s\n", frog_ab_test_used_fork_fallback() ?
	       "qemu-user fallback (SIGCHLD-only child, same writer)" : "CLONE_VM | SIGCHLD");
	for (spins = 0; frog_ab_busy() && spins < 5000; spins++)
		usleep(1000);
	CHECK_EQ(frog_ab_busy(), 0);
	CHECK_EQ(frog_ab_wait(), 0);
	CHECK_EQ(frog_ab_wait(), 0);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 2 && len == 1500 && memcmp(got, p[1], 1500) == 0);
	CHECK(fcntl(fd, F_GETFD) >= 0);
	CHECK(fcntl(pfd[0], F_GETFD) >= 0 && fcntl(pfd[1], F_GETFD) >= 0);
	CHECK_EQ(write(pfd[1], "x", 1), 1);
	CHECK_EQ(read(pfd[0], tmp, 1), 1);
	CHECK_EQ(write(fd, "ok", 2), 2);

	/* async then sync at once: the sync write waits, then takes the
	 * other half with the next seq */
	CHECK_EQ(frog_ab_write_async(path, &id, p[2], 2000, 4000), 0);
	CHECK_EQ(frog_ab_write(path, &id, p[3], 900, 4000), 0);
	CHECK_EQ(frog_ab_busy(), 0);
	raw_halves(path, &a, &b, &H);
	CHECK(a.valid && b.valid && a.payload_ok && b.payload_ok);
	CHECK((a.seq == 3 && b.seq == 4 && b.len == 900 && a.len == 2000) ||
	      (b.seq == 3 && a.seq == 4 && a.len == 900 && b.len == 2000));
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 4 && len == 900 && memcmp(got, p[3], 900) == 0);

	/* a stream of async writes, each waited for by the next */
	for (i = 4; i < 32; i++) {
		CHECK_EQ(frog_ab_write_async(path, &id, p[i], 1000 + (size_t)i, 4000), 0);
		if (i % 5 == 0) {
			CHECK_EQ(frog_ab_wait(), 0);
			CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
			CHECK(seq == (uint64_t)i + 1 && len == 1000 + (size_t)i &&
			      memcmp(got, p[i], len) == 0);
		}
	}
	CHECK_EQ(frog_ab_wait(), 0);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 32 && len == 1031 && memcmp(got, p[31], len) == 0);
	check_flags();

	/* larger than the async buffer: synchronous, still correct */
	CHECK_EQ(frog_ab_async_how(), FROG_AB_HOW_IN_PLACE);
	CHECK_EQ(frog_ab_write_async(path, &id, got, 4001, 8000), 0);
	CHECK_EQ(frog_ab_async_how(), FROG_AB_HOW_SYNC);
	CHECK_EQ(frog_ab_busy(), 0);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 33 && len == 4001);
	snprintf(path, sizeof(path), "%s/new/b.sav", dir);
	/* a new file (in a directory that does not exist yet), a file to grow:
	 * by the writer too */
	CHECK_EQ(frog_ab_write_async(path, &id, p[5], 700, 1000), 0);
	CHECK_EQ(frog_ab_async_how(), FROG_AB_HOW_CREATE);
	check_flags();
	CHECK_EQ(frog_ab_wait(), 0);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 1 && len == 700 && memcmp(got, p[5], 700) == 0);
	CHECK_EQ(frog_ab_write_async(path, &id, p[6], 1500, 1000), 0); /* grow */
	CHECK_EQ(frog_ab_async_how(), FROG_AB_HOW_CREATE);
	CHECK_EQ(frog_ab_wait(), 0);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 2 && len == 1500 && memcmp(got, p[6], 1500) == 0);
	/* async into a file whose second half is broken: written in place */
	CHECK_EQ(frog_ab_write_async(path, &id, p[7], 1400, 1000), 0);
	CHECK_EQ(frog_ab_wait(), 0);
	CHECK_EQ(frog_ab_read(path, &id, got, sizeof(got), &len, &seq), 0);
	CHECK(seq == 3 && len == 1400 && memcmp(got, p[7], 1400) == 0);
	/* a writer that fails and is reaped by frog_ab_busy(): the failure is
	 * there for frog_ab_wait(), once (root ignores modes, so the parent
	 * "directory" is a file) */
	snprintf(path, sizeof(path), "%s/other.txt/c.sav", dir);
	i = frog_ab_write_async(path, &id, p[8], 700, 1000);
	CHECK(i < 0); /* seen at the plan: ENOTDIR */
	snprintf(path, sizeof(path), "%s/full.sav", dir);
	snprintf(other, sizeof(other), "%s/full.sav.new", dir);
	CHECK_EQ(mkdir(other, 0755), 0);
	CHECK_EQ(frog_ab_write_async(path, &id, p[8], 700, 1000), 0);
	for (spins = 0; frog_ab_busy() && spins < 5000; spins++)
		usleep(1000);
	CHECK_EQ(frog_ab_wait(), -EISDIR);
	CHECK_EQ(frog_ab_wait(), 0);
	CHECK_EQ(rmdir(other), 0);
	if (fd >= 0)
		close(fd);
	close(pfd[0]);
	close(pfd[1]);
}

/* The writer child against the synchronous writer: for every kind of save,
 * cut at every step in every way, both leave the same files, byte for byte.
 * So everything t_ab_crash and t_ab_rename_cut prove for the synchronous
 * writer holds for the automatic saves of a running game. */
static int snap_same(const snap_t *a, const snap_t *b)
{
	return a->exists == b->exists && a->new_exists == b->new_exists && a->len == b->len &&
	       a->new_len == b->new_len && !memcmp(a->data, b->data, a->len) &&
	       !memcmp(a->new_data, b->new_data, a->new_len);
}

void t_ab_async_crash(void)
{
	/* setup 4: a whole "<path>.new" beside an empty <path> */
	static const struct scen scens[] = {
		{ "create", 0, 700 },	    { "inplace-B", 1, 700 },
		{ "inplace-A", 2, 700 },    { "grow", 2, 3000 },
		{ "replace-torn", 3, 700 }, { "recover", 4, 700 },
		{ "recover-grow", 4, 3000 },
	};
	static uint8_t p1[MAXF], p2[MAXF], p3[MAXF];
	const char *dir = fx_tmpdir("ab-async-crash");
	frog_ab_id_t id = mkid();
	char path[1024], np[1100];
	unsigned long cuts = 0;
	size_t s;

	snprintf(path, sizeof(path), "%s/c.sav", dir);
	snprintf(np, sizeof(np), "%s.new", path);
	pattern(p1, sizeof(p1), 21);
	pattern(p2, sizeof(p2), 22);
	pattern(p3, sizeof(p3), 23);
	CHECK_EQ(frog_ab_async_init(4000), 0);
	for (s = 0; s < sizeof(scens) / sizeof(scens[0]); s++) {
		const struct scen *sc = &scens[s];
		long steps = 1, at;
		int mode;
		snap_t base;

		setup_scen(path, sc->setup == 4 ? 1 : sc->setup, p1, p2);
		if (sc->setup == 4) {
			int fd;

			CHECK_EQ(rename(path, np), 0);
			fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
			CHECK(fd >= 0);
			close(fd);
		}
		snap_take(path, &base);
		for (at = -1; at < steps; at++) {
			for (mode = FROG_AB_CRASH_NONE; mode <= FROG_AB_CRASH_FULL; mode++) {
				snap_t want, have;
				int rs, ra;

				snap_restore(path, &base);
				frog_ab_test_forget();
				frog_ab_test_crash(at, mode, (uint32_t)(at * 4 + mode + 9));
				rs = frog_ab_write(path, &id, p3, sc->new_len, 1000);
				if (at < 0)
					steps = frog_ab_test_steps();
				snap_take(path, &want);
				snap_restore(path, &base);
				frog_ab_test_forget();
				frog_ab_test_crash(at, mode, (uint32_t)(at * 4 + mode + 9));
				ra = frog_ab_write_async(path, &id, p3, sc->new_len, 1000);
				CHECK_EQ(ra, 0);
				CHECK(frog_ab_async_how() != FROG_AB_HOW_SYNC);
				ra = frog_ab_wait();
				frog_ab_test_crash(-1, FROG_AB_CRASH_NONE, 0);
				snap_take(path, &have);
				CHECK_EQ(ra, rs);
				if (!snap_same(&want, &have)) {
					CHECK(!"the writer child leaves other files than the synchronous writer");
					fprintf(stderr, "     scenario %s cut at %ld mode %d\n", sc->name,
						at, mode);
				}
				snap_free(&want);
				snap_free(&have);
				cuts++;
			}
		}
		printf("     %s: %ld steps\n", sc->name, steps);
		CHECK(steps >= 4);
		snap_free(&base);
	}
	printf("     %lu cuts: the same files as the synchronous writer\n", cuts);
}
