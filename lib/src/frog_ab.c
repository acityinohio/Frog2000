/* SPDX-License-Identifier: MIT
 *
 * frog_ab.c: A/B save container, asynchronous SRAM writer, CRC-32 and ROM
 * identity.  The protocol is the one documented in include/frog_ab.h.
 *
 * Geometry: H = 512 + cap rounded up to 4096; half A at 0, half B at H,
 * file size 2H.  A file is saved in place only when its size is exactly 2H
 * and at least one header with that cap is valid (or the file is the
 * all-zero file an older library created).  Anything else (a file torn by an
 * earlier crash, cut short, or with a payload larger than cap) is replaced
 * through "<path>.new" + rename(), so the old file stays readable until the
 * rename commits.
 *
 * Refinement over the header text: a half whose header is valid but whose
 * payload fails its CRC, or cannot be read, is remembered (per process) and
 * the next save to that file targets it even if its seq is the higher one, so
 * the only good copy is never the one overwritten.  That save still gets the
 * newest seq + 1: a number is never used twice, or what is remembered of the
 * old half would be held against the new one.
 *
 * The asynchronous writer (frog_ab_write_async) runs in a raw-clone child
 * (CLONE_VM | SIGCHLD; never CLONE_FILES or CLONE_FS) on a private stack.
 * It does every kind of save: in place, the creation of a container, its
 * replacement by a larger one, and the recovery of a whole "<path>.new"; the
 * caller only reads headers and copies the payload.  Its steps and their
 * order are those of ab_write_sync() (the t_ab_async_crash test compares the
 * two at every cut).
 * Its code, frog_ab_writer() and the clone trampoline below, issues inline
 * syscalls only: no libc call, no errno, no malloc.  All signals are blocked
 * in the parent around the clone, so the child starts (and stays) with
 * every signal blocked and can never run a handler of the parent.
 */
#define _GNU_SOURCE
#include "frog_ab.h"
#include "frog_sys.h"
#include "frog_priv.h"
#include "frog_test_hooks.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef CLONE_VM
#define CLONE_VM 0x00000100
#endif

#define AB_MAGIC "FROGAB01"
#define AB_VERSION 1u
#define AB_ALIGN 4096u
#define AB_STACK_SIZE 16384u

/* ------------------------------------------------------------------ */
/* CRC-32 (IEEE 802.3, reflected, poly 0xEDB88320), slice-by-4.        */

static uint32_t crc_tab[4][256];
static int crc_ready;

static void crc_init(void)
{
	uint32_t i, j, c;

	for (i = 0; i < 256; i++) {
		c = i;
		for (j = 0; j < 8; j++)
			c = (c & 1) ? (c >> 1) ^ 0xedb88320u : c >> 1;
		crc_tab[0][i] = c;
	}
	for (i = 0; i < 256; i++) {
		c = crc_tab[0][i];
		for (j = 1; j < 4; j++) {
			c = crc_tab[0][c & 0xff] ^ (c >> 8);
			crc_tab[j][i] = c;
		}
	}
	crc_ready = 1;
}

uint32_t frog_crc32(uint32_t crc, const void *data, size_t len)
{
	const uint8_t *p = data;

	if (!crc_ready)
		crc_init();
	crc = ~crc;
	while (len && ((uintptr_t)p & 3)) {
		crc = crc_tab[0][(crc ^ *p++) & 0xff] ^ (crc >> 8);
		len--;
	}
	while (len >= 4) {
		/* byte-wise load: endian independent, no alignment trap */
		crc ^= (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
		       (uint32_t)p[3] << 24;
		crc = crc_tab[3][crc & 0xff] ^ crc_tab[2][(crc >> 8) & 0xff] ^
		      crc_tab[1][(crc >> 16) & 0xff] ^ crc_tab[0][crc >> 24];
		p += 4;
		len -= 4;
	}
	while (len--)
		crc = crc_tab[0][(crc ^ *p++) & 0xff] ^ (crc >> 8);
	return ~crc;
}

/* ------------------------------------------------------------------ */
/* ROM identity                                                       */

#define ROM_ID_SPAN 65536u

void frog_rom_identity(const void *rom, size_t size, uint32_t *size_out, uint32_t *crc_out)
{
	const uint8_t *p = rom;
	size_t head = size < ROM_ID_SPAN ? size : ROM_ID_SPAN;
	size_t tail = size > ROM_ID_SPAN ? size - ROM_ID_SPAN : 0;
	uint32_t crc;

	if (tail < head)
		tail = head; /* the last 64 KiB overlap the first: no byte twice */
	crc = frog_crc32(0, p, head);
	crc = frog_crc32(crc, p + tail, size - tail);
	if (size_out)
		*size_out = (uint32_t)size;
	if (crc_out)
		*crc_out = crc;
}

static int crc_file_range(int fd, off_t off, size_t len, uint32_t *crc)
{
	uint8_t buf[2048];

	while (len) {
		size_t n = len < sizeof(buf) ? len : sizeof(buf);
		int r = frog_pread_full(fd, buf, n, off);

		if (r)
			return r;
		*crc = frog_crc32(*crc, buf, n);
		off += (off_t)n;
		len -= n;
	}
	return 0;
}

int frog_rom_identity_file(const char *path, uint32_t *size_out, uint32_t *crc_out)
{
	struct stat st;
	size_t size, head, tail;
	uint32_t crc = 0;
	int fd, r;

	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	if (fstat(fd, &st) < 0) {
		r = -errno;
		close(fd);
		return r;
	}
	size = (size_t)st.st_size;
	head = size < ROM_ID_SPAN ? size : ROM_ID_SPAN;
	tail = size > ROM_ID_SPAN ? size - ROM_ID_SPAN : 0;
	if (tail < head)
		tail = head;
	r = crc_file_range(fd, 0, head, &crc);
	if (!r)
		r = crc_file_range(fd, (off_t)tail, size - tail, &crc);
	close(fd);
	if (r)
		return r;
	if (size_out)
		*size_out = (uint32_t)size;
	if (crc_out)
		*crc_out = crc;
	return 0;
}

/* ------------------------------------------------------------------ */
/* Headers                                                            */

typedef struct {
	int valid;
	uint32_t kind, system, core_abi;
	char core[16];
	uint64_t seq;
	uint32_t len, crc, cap, rom_size, rom_crc;
	uint64_t off; /* where this header sits in the file */
} ab_half_t;

typedef struct {
	uint64_t size;
	uint64_t h;        /* half size, 0 when unknown */
	ab_half_t half[2]; /* A, B */
	int unread;        /* a header could not be read: there may be more */
} ab_file_t;

#ifdef FROG_HOST
/* frog_ab_test_eio(): card errors in the reads of headers and payloads */
static struct {
	char end[16]; /* of the file's name */
	unsigned long long from, to;
	long left; /* -1: $FROG_HOST_AB_EIO not looked at yet */
	long skip;
} eio = { "", 0, 0, -1, 0 };

void frog_ab_test_eio(const char *spec)
{
	eio.skip = 0;
	if (!spec || sscanf(spec, "%15[^:]:%llu:%llu:%ld:%ld", eio.end, &eio.from, &eio.to, &eio.left,
			    &eio.skip) < 4)
		eio.left = 0;
}

static int ab_pread(int fd, void *buf, size_t len, off_t off)
{
	char link[32], name[FROG_PATH_MAX];
	size_t e;
	ssize_t n;

	if (eio.left < 0)
		frog_ab_test_eio(getenv("FROG_HOST_AB_EIO"));
	if (eio.left > 0 && (uint64_t)off < eio.to && (uint64_t)off + len > eio.from) {
		snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
		n = readlink(link, name, sizeof(name));
		e = strlen(eio.end);
		if (n >= (ssize_t)e && memcmp(name + n - e, eio.end, e) == 0 && eio.skip-- <= 0) {
			eio.left--;
			return -EIO;
		}
	}
	return frog_pread_full(fd, buf, len, off);
}
#else
#define ab_pread frog_pread_full
#endif

static uint64_t ab_half_size(uint32_t cap)
{
	return ((uint64_t)FROG_AB_HEADER + cap + AB_ALIGN - 1) / AB_ALIGN * AB_ALIGN;
}

/* Serial-number order, so a wrapped seq is still "newer". */
static int seq_newer(uint64_t a, uint64_t b)
{
	return (int64_t)(a - b) > 0;
}

static void copy_field(uint8_t *dst, const char *src, size_t n)
{
	size_t i;

	for (i = 0; i < n && src[i]; i++)
		dst[i] = (uint8_t)src[i];
}

static void build_header(uint8_t *h, const frog_ab_id_t *id, uint64_t seq, uint32_t len,
			 uint32_t crc, uint32_t cap)
{
	memset(h, 0, FROG_AB_HEADER);
	memcpy(h, AB_MAGIC, 8);
	frog_put_le32(h + 8, AB_VERSION);
	frog_put_le32(h + 12, id->kind);
	frog_put_le32(h + 16, id->system);
	frog_put_le32(h + 20, id->core_abi);
	copy_field(h + 24, id->core, sizeof(id->core));
	frog_put_le64(h + 40, seq);
	frog_put_le32(h + 48, len);
	frog_put_le32(h + 52, crc);
	frog_put_le32(h + 56, cap);
	frog_put_le32(h + 60, id->rom_size);
	frog_put_le32(h + 64, id->rom_crc);
	copy_field(h + 68, id->name, sizeof(id->name));
	frog_put_le32(h + 508, frog_crc32(0, h, 508));
}

static void parse_header(const uint8_t *h, uint64_t off, ab_half_t *o)
{
	memset(o, 0, sizeof(*o));
	o->off = off;
	if (memcmp(h, AB_MAGIC, 8) != 0 || frog_get_le32(h + 8) != AB_VERSION)
		return;
	if (frog_get_le32(h + 508) != frog_crc32(0, h, 508))
		return;
	o->kind = frog_get_le32(h + 12);
	o->system = frog_get_le32(h + 16);
	o->core_abi = frog_get_le32(h + 20);
	memcpy(o->core, h + 24, sizeof(o->core));
	o->seq = frog_get_le64(h + 40);
	o->len = frog_get_le32(h + 48);
	o->crc = frog_get_le32(h + 52);
	o->cap = frog_get_le32(h + 56);
	o->rom_size = frog_get_le32(h + 60);
	o->rom_crc = frog_get_le32(h + 64);
	if (o->cap == 0 || o->cap > 0x40000000u || o->len > o->cap)
		return;
	o->valid = 1;
}

/* Read both headers.  A half counts as valid when its header checks out
 * and its payload lies inside the file; B must sit where its own cap puts
 * it.  When A is valid B is only looked for at A's H; otherwise at size/2,
 * then at every other 4096-byte boundary. */
static int try_half_b(int fd, ab_file_t *f, uint64_t off)
{
	uint8_t h[FROG_AB_HEADER];
	ab_half_t b;

	if (!off || off + FROG_AB_HEADER > f->size)
		return 0;
	if (ab_pread(fd, h, sizeof(h), (off_t)off)) {
		f->unread = 1;
		return 0;
	}
	parse_header(h, off, &b);
	if (!b.valid || ab_half_size(b.cap) != off || off + FROG_AB_HEADER + b.len > f->size)
		return 0;
	f->half[1] = b;
	f->h = off;
	return 1;
}

static int scan_file(int fd, ab_file_t *f)
{
	uint8_t h[FROG_AB_HEADER];
	struct stat st;
	uint64_t mid, off;

	memset(f, 0, sizeof(*f));
	if (fstat(fd, &st) < 0)
		return -errno;
	f->size = (uint64_t)st.st_size;
	if (f->size >= FROG_AB_HEADER) {
		if (ab_pread(fd, h, sizeof(h), 0))
			f->unread = 1;
		else
			parse_header(h, 0, &f->half[0]);
		if (f->half[0].valid && FROG_AB_HEADER + (uint64_t)f->half[0].len > f->size)
			f->half[0].valid = 0;
	}
	if (f->half[0].valid) {
		uint64_t want = ab_half_size(f->half[0].cap);

		if (!try_half_b(fd, f, want))
			f->h = want;
	} else {
		mid = f->size / 2 / AB_ALIGN * AB_ALIGN;
		if (!try_half_b(fd, f, mid))
			for (off = AB_ALIGN; off + FROG_AB_HEADER <= f->size; off += AB_ALIGN)
				if (off != mid && try_half_b(fd, f, off))
					break;
	}
	f->half[0].off = 0;
	f->half[1].off = f->h;
	return 0;
}

static int id_matches(const ab_half_t *h, const frog_ab_id_t *e)
{
	if (!e)
		return 1;
	if (e->kind && e->kind != h->kind)
		return 0;
	if (e->system && e->system != h->system)
		return 0;
	if (e->core_abi && e->core_abi != h->core_abi)
		return 0;
	if (e->core[0] && strncmp(e->core, h->core, sizeof(h->core)) != 0)
		return 0;
	if (e->rom_size && e->rom_size != h->rom_size)
		return 0;
	if (e->rom_crc && e->rom_crc != h->rom_crc)
		return 0;
	return 1;
}

/* Per-process memo of halves that did not read back (see top).  Both halves of
 * all files of a game fit (battery save, four states, their pictures, the slot
 * used last), so reading one file never makes the player forget what it knows
 * of another.  AB_DAMAGED: the CRC is wrong, and such a half is read last and
 * named by no peek; AB_UNREAD: the card reported an error, which may pass, so
 * it is only the next save's target. */
#define AB_BAD 20u
enum { AB_UNREAD = 1, AB_DAMAGED = 2 };
static struct {
	int how; /* 0: empty */
	char path[FROG_PATH_MAX];
	uint64_t off, seq;
	uint32_t crc;
} ab_bad[AB_BAD];
static unsigned ab_bad_next;

static int bad_find(const char *path, uint64_t off, uint64_t seq, uint32_t crc)
{
	unsigned i;

	for (i = 0; i < AB_BAD; i++)
		if (ab_bad[i].how && off == ab_bad[i].off && seq == ab_bad[i].seq &&
		    crc == ab_bad[i].crc && strcmp(path, ab_bad[i].path) == 0)
			return (int)i;
	return -1;
}

/* What a read of that half has shown: 0 it is good, else AB_UNREAD, AB_DAMAGED. */
static void bad_note(const char *path, uint64_t off, uint64_t seq, uint32_t crc, int how)
{
	size_t n = strlen(path);
	int i = bad_find(path, off, seq, crc);

	if (i >= 0) {
		ab_bad[i].how = how;
		return;
	}
	/* what stood there before has been written over */
	for (i = 0; i < (int)AB_BAD; i++)
		if (ab_bad[i].how && off == ab_bad[i].off && strcmp(path, ab_bad[i].path) == 0)
			ab_bad[i].how = 0;
	if (!how || n >= sizeof(ab_bad[0].path))
		return;
	for (i = 0; i < (int)AB_BAD && ab_bad[ab_bad_next].how; i++)
		ab_bad_next = (ab_bad_next + 1u) % AB_BAD;
	memcpy(ab_bad[ab_bad_next].path, path, n + 1);
	ab_bad[ab_bad_next].off = off;
	ab_bad[ab_bad_next].seq = seq;
	ab_bad[ab_bad_next].crc = crc;
	ab_bad[ab_bad_next].how = how;
	ab_bad_next = (ab_bad_next + 1u) % AB_BAD;
}

static int bad_is(const char *path, const ab_half_t *h)
{
	int i = h->valid ? bad_find(path, h->off, h->seq, h->crc) : -1;

	return i < 0 ? 0 : ab_bad[i].how;
}

/* ------------------------------------------------------------------ */
/* Read                                                               */

/* "<path>.new" into out (n bytes); -ENAMETOOLONG when it does not fit. */
static int new_path(const char *path, char *out, size_t n)
{
	size_t len = strlen(path);

	if (len + 5 > n)
		return -ENAMETOOLONG;
	memcpy(out, path, len);
	memcpy(out + len, ".new", 5);
	return 0;
}

/* 1 when "<path>.new" holds a valid half in a file of exact geometry (a
 * save an interrupted rename left behind, see frog_ab_read): an
 * unfinished one (cut before its fsync) is never read or renamed. */
static int new_is_whole(const char *np)
{
	ab_file_t f;
	int fd = open(np, O_RDONLY | O_CLOEXEC), ok = 0;

	if (fd < 0)
		return 0;
	if (scan_file(fd, &f) == 0)
		ok = (f.half[0].valid && f.size == 2 * ab_half_size(f.half[0].cap)) ||
		     (f.half[1].valid && f.h && f.size == 2 * f.h);
	close(fd);
	return ok;
}

/* only: -1 the newer half, then the older one, but one known to be damaged last
 * (what frog_ab_peek has named is what is read); 0 or 1: that one alone, and
 * damage is not remembered (frog_ab_read_half). */
static int read_one(const char *path, const frog_ab_id_t *expect, int only, void *buf, size_t cap,
		    size_t *len_out, uint64_t *seq_out)
{
	ab_file_t f;
	int order[2], i, r, fd, stale = 0, nvalid = 0;

	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	r = scan_file(fd, &f);
	if (r) {
		close(fd);
		return r;
	}
	if (f.half[0].valid && f.half[1].valid && seq_newer(f.half[1].seq, f.half[0].seq)) {
		order[0] = 1;
		order[1] = 0;
	} else {
		order[0] = 0;
		order[1] = 1;
	}
	if (only < 0 && f.half[order[1]].valid && bad_is(path, &f.half[order[0]]) == AB_DAMAGED &&
	    bad_is(path, &f.half[order[1]]) != AB_DAMAGED) {
		order[0] = order[1];
		order[1] = 1 - order[0];
	}
	for (i = 0; i < 2; i++) {
		const ab_half_t *h = &f.half[order[i]];

		if (!h->valid || (only >= 0 && i != only))
			continue;
		nvalid++;
		if (!id_matches(h, expect)) {
			stale = 1;
			continue;
		}
		if (h->len > cap || (!buf && h->len)) {
			if (len_out)
				*len_out = h->len;
			close(fd);
			return -ENOBUFS;
		}
		r = ab_pread(fd, buf, h->len, (off_t)(h->off + FROG_AB_HEADER));
		r = r ? AB_UNREAD : frog_crc32(0, buf, h->len) == h->crc ? 0 : AB_DAMAGED;
		if (only < 0)
			bad_note(path, h->off, h->seq, h->crc, r);
		if (!r) {
			close(fd);
			if (len_out)
				*len_out = h->len;
			if (seq_out)
				*seq_out = h->seq;
			return 0;
		}
	}
	close(fd);
	(void)nvalid;
	return stale ? -ESTALE : -EBADMSG;
}

/* A power cut inside a rename() can leave <path> empty (or missing) next to
 * the whole "<path>.new" it was about to replace: frog_ab fsyncs the new file
 * before the rename, and the Frog2000 kernel (os/patches/0005) writes the
 * target's directory entry (empty when it did not exist) before it removes
 * the source entry.  When <path> has no valid half at all, its ".new" is
 * read instead, if it is whole (exact geometry; ab_plan renames exactly
 * those into place) and then only a half with a valid header and payload
 * CRC: an unfinished ".new" (a cut mid-write) is never taken, and a valid
 * <path> always wins over any ".new". */
static int read_any(const char *path, const frog_ab_id_t *expect, int only, void *buf, size_t cap,
		    size_t *len_out, uint64_t *seq_out)
{
	char np[FROG_PATH_MAX];
	int r = read_one(path, expect, only, buf, cap, len_out, seq_out), r2;

	if ((r == -ENOENT || r == -EBADMSG) && new_path(path, np, sizeof(np)) == 0 &&
	    new_is_whole(np)) {
		r2 = read_one(np, expect, only, buf, cap, len_out, seq_out);
		if (r2 == 0 || r2 == -ENOBUFS)
			return r2;
	}
	return r;
}

int frog_ab_read(const char *path, const frog_ab_id_t *expect, void *buf, size_t cap,
		 size_t *len_out, uint64_t *seq_out)
{
	return read_any(path, expect, -1, buf, cap, len_out, seq_out);
}

int frog_ab_read_half(const char *path, const frog_ab_id_t *expect, int older, void *buf,
		      size_t cap, size_t *len_out)
{
	return read_any(path, expect, older != 0, buf, cap, len_out, NULL);
}

/* 1: a valid half matches (*ref: the newest that does); -1: none does but one
 * is valid for another identity (frog_ab_read's -ESTALE); 0: none valid
 * (-ENOENT, -EBADMSG). */
static int has_one(const char *path, const frog_ab_id_t *expect, frog_ab_ref_t *ref)
{
	ab_file_t f;
	int fd, i, ok = 0, stale = 0;

	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return 0;
	/* the headers alone: frog_ab_check() reads the rest, and where the kernel has
	 * read ahead once it goes on doing so, whatever that asks for */
	(void)posix_fadvise(fd, 0, 0, POSIX_FADV_RANDOM);
	if (scan_file(fd, &f) == 0)
		for (i = 0; i < 2; i++) {
			if (!f.half[i].valid)
				continue;
			if (!id_matches(&f.half[i], expect)) {
				stale = 1;
			} else if (bad_is(path, &f.half[i]) != AB_DAMAGED &&
				   (!ok || seq_newer(f.half[i].seq, ref->seq))) {
				memset(ref, 0, sizeof(*ref));
				ref->seq = f.half[i].seq;
				ref->len = f.half[i].len;
				ref->crc = f.half[i].crc;
				ref->off = f.half[i].off;
				ref->unread = f.unread;
				ok = 1;
			}
		}
	close(fd);
	return ok ? 1 : stale ? -1 : 0;
}

int frog_ab_peek(const char *path, const frog_ab_id_t *expect, frog_ab_ref_t *ref)
{
	char np[FROG_PATH_MAX];
	int r = has_one(path, expect, ref);

	/* as frog_ab_read: ".new" only when <path> has no valid half */
	if (r == 0 && new_path(path, np, sizeof(np)) == 0 && new_is_whole(np)) {
		r = has_one(np, expect, ref);
		if (r == 1)
			ref->in_new = 1;
	}
	return r == 1;
}

int frog_ab_has_valid(const char *path, const frog_ab_id_t *expect)
{
	frog_ab_ref_t ref;

	return frog_ab_peek(path, expect, &ref);
}

int frog_ab_check(const char *path, frog_ab_ref_t *ref, void *buf, size_t n)
{
	char np[FROG_PATH_MAX];
	int fd, r;

	if (ref->in_new) {
		r = new_path(path, np, sizeof(np));
		if (r)
			return r;
		path = np;
	}
	if (n > ref->len - ref->done)
		n = ref->len - ref->done;
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	/* These n bytes and no more: the kernel's own read-ahead would make the
	 * caller, a menu that has to see every button, wait for up to 128 KiB.
	 * The next piece is only asked for. */
	(void)posix_fadvise(fd, 0, 0, POSIX_FADV_RANDOM);
	r = ab_pread(fd, buf, n, (off_t)(ref->off + FROG_AB_HEADER + ref->done));
	if (!r && n < ref->len - ref->done)
		(void)posix_fadvise(fd, (off_t)(ref->off + FROG_AB_HEADER + ref->done + n), (off_t)n,
				    POSIX_FADV_WILLNEED);
	close(fd);
	if (r) {
		bad_note(path, ref->off, ref->seq, ref->crc, AB_UNREAD);
		return r == -EBADMSG ? -EIO : r;
	}
	ref->sum = frog_crc32(ref->sum, buf, n);
	ref->done += (uint32_t)n;
	if (ref->done < ref->len && n)
		return 1;
	r = ref->sum == ref->crc ? 0 : -EBADMSG;
	bad_note(path, ref->off, ref->seq, ref->crc, r ? AB_DAMAGED : 0);
	return r;
}

/* ------------------------------------------------------------------ */
/* Synchronous write, with the FROG_HOST crash simulation             */

#ifdef FROG_HOST
static long crash_at = -1, crash_steps;
static int crash_mode, crash_dead;
static uint32_t crash_rng = 1;

void frog_ab_test_crash(long at, int mode, uint32_t seed)
{
	crash_at = at;
	crash_mode = mode;
	crash_rng = seed ? seed : 1;
	crash_steps = 0;
	crash_dead = 0;
}

long frog_ab_test_steps(void)
{
	return crash_steps;
}

/* Returns 1 when the step must not run normally (the power is cut). */
static int crash_step(int *mode_out)
{
	long s = crash_steps++;

	if (crash_dead) {
		*mode_out = FROG_AB_CRASH_NONE;
		return 1;
	}
	if (crash_at >= 0 && s == crash_at) {
		crash_dead = 1;
		*mode_out = crash_mode;
		return 1;
	}
	return 0;
}

static uint32_t crash_rand(void)
{
	crash_rng ^= crash_rng << 13;
	crash_rng ^= crash_rng >> 17;
	crash_rng ^= crash_rng << 5;
	return crash_rng;
}
#endif

#ifdef FROG_HOST
/* A card that does not answer: no writer starts while "<path>.hold" is there. */
static void io_hold(const char *path)
{
	const struct timespec ts = { 0, 5000000 };
	char hold[FROG_PATH_MAX + 8];

	snprintf(hold, sizeof(hold), "%s.hold", path);
	while (access(hold, F_OK) == 0)
		(void)nanosleep(&ts, NULL);
}
#else
#define io_hold(path) ((void)0)
#endif

static int io_pwrite(int fd, const void *buf, size_t len, uint64_t off)
{
#ifdef FROG_HOST
	int mode;

	if (crash_step(&mode)) {
		if (mode == FROG_AB_CRASH_PREFIX) {
			(void)frog_pwrite_full(fd, buf, len / 2, (off_t)off);
		} else if (mode == FROG_AB_CRASH_FULL) {
			(void)frog_pwrite_full(fd, buf, len, (off_t)off);
		} else if (mode == FROG_AB_CRASH_GARBLE) {
			uint8_t junk[512];
			size_t done = 0;

			while (done < len) {
				size_t n = len - done < sizeof(junk) ? len - done : sizeof(junk), i;

				for (i = 0; i < n; i++)
					junk[i] = (uint8_t)crash_rand();
				(void)frog_pwrite_full(fd, junk, n, (off_t)(off + done));
				done += n;
			}
		}
		return -EIO;
	}
#endif
	return frog_pwrite_full(fd, buf, len, (off_t)off);
}

static int io_sync(int fd, int data_only)
{
	int r;

#ifdef FROG_HOST
	int mode;

	if (crash_step(&mode)) {
		if (mode == FROG_AB_CRASH_FULL)
			(void)(data_only ? fdatasync(fd) : fsync(fd));
		return -EIO;
	}
#endif
	do
		r = data_only ? fdatasync(fd) : fsync(fd);
	while (r < 0 && errno == EINTR);
	return r < 0 ? -errno : 0;
}

static int io_rename(const char *from, const char *to)
{
#ifdef FROG_HOST
	int mode;

	/* The Frog2000 kernel's rename (os/patches/0005): an absent target
	 * first gets an empty entry, then the source entry goes, then the
	 * target entry takes the data.  PREFIX: cut after the first write;
	 * GARBLE: cut after the second (the data are lost clusters). */
	if (crash_step(&mode)) {
		if (mode == FROG_AB_CRASH_FULL) {
			(void)rename(from, to);
		} else if (mode == FROG_AB_CRASH_PREFIX || mode == FROG_AB_CRASH_GARBLE) {
			int fd = open(to, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);

			if (fd >= 0)
				close(fd);
			if (mode == FROG_AB_CRASH_GARBLE)
				(void)unlink(from);
		}
		return -EIO;
	}
#endif
	return rename(from, to) < 0 ? -errno : 0;
}

static const uint8_t ab_zeros[8192];

static int write_zeros(int fd, uint64_t off, uint64_t len)
{
	while (len) {
		size_t n = len < sizeof(ab_zeros) ? (size_t)len : sizeof(ab_zeros);
		int r = io_pwrite(fd, ab_zeros, n, off);

		if (r)
			return r;
		off += n;
		len -= n;
	}
	return 0;
}

static int parent_dirs(const char *path)
{
	char dir[FROG_PATH_MAX];
	const char *slash = strrchr(path, '/');
	size_t n;

	if (!slash || slash == path)
		return 0;
	n = (size_t)(slash - path);
	if (n >= sizeof(dir))
		return -ENAMETOOLONG;
	memcpy(dir, path, n);
	dir[n] = 0;
	return frog_mkdirs(dir);
}

/* Commit the FAT entries of a file that was just grown, before its own
 * fsync writes the directory entry with the new size.  On the Frog2000
 * kernel fat_file_fsync() writes the file's directory entry first and the
 * shared FAT buffers last, so a power cut between the two leaves an entry
 * whose size runs past a chain that ends in a free cluster; the next
 * truncate or unlink of that file trips fat_fs_error() ("deleting FAT
 * entry beyond EOF") and remounts the card read-only.  fsync() on the
 * parent directory flushes the FAT buffers without writing the file's
 * (still dirty, in-memory) entry, so after it a cut leaves at worst
 * allocated clusters with no owner (lost clusters, harmless).  Errors are
 * returned: the caller's later fsync would fail the same way. */
static int sync_parent_dir(const char *path)
{
	char dir[FROG_PATH_MAX];
	const char *slash = strrchr(path, '/');
	size_t n = slash ? (size_t)(slash - path) : 0;
	int fd, r = 0;

	if (n >= sizeof(dir))
		return -ENAMETOOLONG;
	if (!slash)
		strcpy(dir, ".");
	else if (n == 0)
		strcpy(dir, "/");
	else {
		memcpy(dir, path, n);
		dir[n] = 0;
	}
	fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	while (fsync(fd) < 0) {
		if (errno != EINTR) {
			r = -errno;
			break;
		}
	}
	(void)close(fd);
	return r;
}

/* Build "<path>.new": half A = header + payload, the rest zeros; commit
 * the FAT chain (sync_parent_dir); fsync; rename over path.  One that does
 * not fit on the card is deleted again. */
static int write_new_file(const char *path, uint32_t cap, const uint8_t *hdr, const void *payload,
			  size_t len)
{
	char tmp[FROG_PATH_MAX];
	uint64_t h = ab_half_size(cap), used = FROG_AB_HEADER + len;
	int fd, r;

	r = new_path(path, tmp, sizeof(tmp));
	if (r)
		return r;
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0)
		return -errno;
	r = io_pwrite(fd, payload, len, FROG_AB_HEADER);
	if (!r)
		r = io_pwrite(fd, hdr, FROG_AB_HEADER, 0);
	if (!r)
		r = write_zeros(fd, used, 2 * h - used);
	if (!r)
		r = sync_parent_dir(tmp);
	if (!r)
		r = io_sync(fd, 0);
	if (close(fd) < 0 && !r)
		r = -errno;
	if (r == -ENOSPC)
		(void)unlink(tmp);
	if (!r)
		r = io_rename(tmp, path);
	return r;
}

typedef struct {
	int fd;          /* open O_RDWR on path, or -1 */
	int action;      /* AB_IN_PLACE, AB_CREATE, AB_REPLACE */
	int novalid;     /* path is missing or has no valid header */
	uint32_t cap;
	uint64_t target; /* offset of the target half (in place) */
	uint64_t seq;
} ab_plan_t;

enum { AB_IN_PLACE, AB_CREATE, AB_REPLACE };

static size_t max_sz(size_t a, size_t b)
{
	return a > b ? a : b;
}

/* Open path and decide how the save goes.  On success plan->fd is open
 * (except for AB_CREATE). */
static int plan_once(const char *path, size_t len, size_t payload_cap, int rw, ab_plan_t *p)
{
	ab_file_t f;
	ab_half_t *a, *b;
	size_t cap0 = max_sz(payload_cap, len);
	int r, va, vb, any = 0;
	uint64_t newest = 0;

	memset(p, 0, sizeof(*p));
	p->fd = -1;
	if (len > 0x40000000u || cap0 > 0x40000000u)
		return -EFBIG;
	p->fd = open(path, (rw ? O_RDWR : O_RDONLY) | O_CLOEXEC);
	if (p->fd < 0) {
		if (errno != ENOENT)
			return -errno;
		p->action = AB_CREATE;
		p->novalid = 1;
		p->cap = (uint32_t)cap0;
		p->seq = 1;
		p->target = 0;
		return 0;
	}
	r = scan_file(p->fd, &f);
	if (r)
		return r;
	a = &f.half[0];
	b = &f.half[1];
	/* the newest seq of any valid header continues, whatever its geometry */
	if (a->valid) {
		newest = a->seq;
		any = 1;
	}
	if (b->valid && (!any || seq_newer(b->seq, newest))) {
		newest = b->seq;
		any = 1;
	}
	p->seq = any ? newest + 1 : 1;
	p->novalid = !any;
	/* in-place candidates: exact geometry, not remembered as bad */
	va = a->valid && f.size == 2 * ab_half_size(a->cap) && !bad_is(path, a);
	vb = b->valid && f.h && f.size == 2 * f.h && !bad_is(path, b);
	if (va && vb && a->cap != b->cap)
		vb = 0;
	if (va || vb) {
		uint32_t cap = va ? a->cap : b->cap;

		if (len > cap) {
			p->action = AB_REPLACE; /* grow */
			p->cap = (uint32_t)cap0;
			return 0;
		}
		p->action = AB_IN_PLACE;
		p->cap = cap;
		if (!va)
			p->target = 0;
		else if (!vb)
			p->target = ab_half_size(cap);
		else
			p->target = seq_newer(a->seq, b->seq) ? ab_half_size(cap) : 0;
		return 0;
	}
	if (!any && f.size == 2 * ab_half_size((uint32_t)cap0)) {
		/* the zero file of a creation interrupted before its first save
		 * (libraries before 2026-12 created it all zero) */
		p->action = AB_IN_PLACE;
		p->cap = (uint32_t)cap0;
		p->target = 0;
		p->seq = 1;
		return 0;
	}
	p->action = AB_REPLACE;
	p->cap = (uint32_t)cap0;
	return 0;
}

/* As plan_once.  For a write (rw) to a path with no valid header whose
 * "<path>.new" holds a whole container (the save frog_ab_read falls back
 * to), that file is first renamed into place, so the save that follows
 * goes into its other half and the recovered one stays on the card until
 * then; a ".new" left as it is would be truncated by the next creation. */
static int ab_plan(const char *path, size_t len, size_t payload_cap, int rw, ab_plan_t *p)
{
	char np[FROG_PATH_MAX];
	int r = plan_once(path, len, payload_cap, rw, p);

	if (r || !rw || !p->novalid || new_path(path, np, sizeof(np)) || !new_is_whole(np))
		return r;
	if (p->fd >= 0)
		close(p->fd);
	p->fd = -1;
	/* on failure the save fails too: creating "<path>.new" again would
	 * truncate the only copy */
	r = io_rename(np, path);
	return r ? r : plan_once(path, len, payload_cap, rw, p);
}

static int save_in_place(int fd, uint64_t off, const uint8_t *hdr, const void *payload, size_t len)
{
	int r = io_pwrite(fd, payload, len, off + FROG_AB_HEADER);

	if (!r)
		r = io_sync(fd, 1);
	if (!r)
		r = io_pwrite(fd, hdr, FROG_AB_HEADER, off);
	if (!r)
		r = io_sync(fd, 1);
	return r;
}

static int ab_write_sync(const char *path, const frog_ab_id_t *id, const void *payload, size_t len,
			 size_t payload_cap)
{
	uint8_t hdr[FROG_AB_HEADER];
	ab_plan_t p;
	uint32_t crc;
	int r;

	if (!path || !id || (!payload && len))
		return -EINVAL;
	io_hold(path);
	r = ab_plan(path, len, payload_cap, 1, &p);
	if (r)
		goto out;
	crc = frog_crc32(0, payload, len);
	if (p.action == AB_CREATE) {
		/* the first save goes into "<path>.new" with the file: one
		 * fsync'd file and one rename, never a file without a save */
		r = parent_dirs(path);
		if (r)
			goto out;
		p.action = AB_REPLACE;
	}
	build_header(hdr, id, p.seq, (uint32_t)len, crc, p.cap);
	if (p.action == AB_REPLACE) {
		if (p.fd >= 0)
			close(p.fd);
		p.fd = -1;
		r = write_new_file(path, p.cap, hdr, payload, len);
	} else {
		r = save_in_place(p.fd, p.target, hdr, payload, len);
	}
out:
	if (p.fd >= 0 && close(p.fd) < 0 && !r)
		r = -errno;
	return r;
}

int frog_ab_write(const char *path, const frog_ab_id_t *id, const void *payload, size_t len,
		  size_t payload_cap)
{
	(void)frog_ab_wait();
	return ab_write_sync(path, id, payload, len, payload_cap);
}

/* ------------------------------------------------------------------ */
/* Asynchronous writer                                                */

typedef struct {
	char path[FROG_PATH_MAX];
	char tmp[FROG_PATH_MAX]; /* "<path>.new" (recover, create) */
	char dir[FROG_PATH_MAX]; /* its directory (create) */
	const uint8_t *hdr;     /* FROG_AB_HEADER bytes */
	const uint8_t *payload;
	const uint8_t *zeros;   /* ab_zeros */
	uint32_t len;
	uint32_t off_lo, off_hi; /* offset of the target half (in place) */
	uint32_t fill;          /* create: zeros after the payload */
	int recover;            /* first rename tmp over path */
	int create;             /* write tmp, then rename it over path */
#ifdef FROG_HOST
	char hold[FROG_PATH_MAX + 8]; /* io_hold(), in the child */
	struct timespec nap;
	long crash_at;          /* frog_ab_test_crash(), for the child */
	int crash_mode;
	uint32_t crash_rng;
#endif
} ab_job_t;

static ab_job_t ab_job;
static uint8_t *ab_buf;     /* header + payload, allocated once */
static size_t ab_buf_cap;   /* payload capacity of ab_buf */
static uint8_t *ab_stack;   /* writer stack, allocated once */
static pid_t ab_pid;        /* in-flight writer, 0 when none */
static int ab_last;         /* result of the last reaped writer, until taken */
static int ab_how;          /* FROG_AB_HOW_* of the last async write */
static unsigned long ab_last_flags;
static int ab_used_fallback;

#if defined(__mips__) && defined(_ABIO32)
#define AB_ASYNC 1
#define AB_NR_CLOSE 4006
#define AB_NR_FSYNC 4118
#define AB_NR_FDATASYNC 4152
#define AB_NR_PWRITE64 4201
#define AB_NR_OPENAT 4288
#define AB_NR_MKDIRAT 4289
#define AB_NR_UNLINKAT 4294
#define AB_NR_RENAMEAT 4295
#define AB_NR_CLOSE_RANGE 4436
#define AB_NR_NANOSLEEP 4166 /* FROG_HOST only */

#define AB_CLOBBER "$1", "$3", "$11", "$12", "$13", "$14", "$15", "$24", "$25", "hi", "lo", "memory"

static inline __attribute__((always_inline)) long ab_sys4(long n, long a, long b, long c, long d)
{
	register long r4 __asm__("$4") = a;
	register long r5 __asm__("$5") = b;
	register long r6 __asm__("$6") = c;
	register long r7 __asm__("$7") = d;
	register long r2 __asm__("$2");

	__asm__ __volatile__("addu $2,$0,%2 ; syscall"
			     : "=&r"(r2), "+r"(r7)
			     : "ir"(n), "0"(r2), "r"(r4), "r"(r5), "r"(r6)
			     : AB_CLOBBER, "$8", "$9", "$10");
	return r7 && r2 > 0 ? -r2 : r2;
}

static inline __attribute__((always_inline)) long ab_sys6(long n, long a, long b, long c, long d,
							  long e, long f)
{
	register long r4 __asm__("$4") = a;
	register long r5 __asm__("$5") = b;
	register long r6 __asm__("$6") = c;
	register long r7 __asm__("$7") = d;
	register long r8 __asm__("$8") = e;
	register long r9 __asm__("$9") = f;
	register long r2 __asm__("$2");

	__asm__ __volatile__("subu $sp,$sp,32 ; sw $8,16($sp) ; sw $9,20($sp) ; "
			     "addu $2,$0,%4 ; syscall ; "
			     "addu $sp,$sp,32"
			     : "=&r"(r2), "+r"(r7), "+r"(r8), "+r"(r9)
			     : "ir"(n), "0"(r2), "r"(r4), "r"(r5), "r"(r6)
			     : AB_CLOBBER, "$10");
	return r7 && r2 > 0 ? -r2 : r2;
}

/* o32 pwrite64(fd, buf, count, pad, off_lo, off_hi) */
static inline __attribute__((always_inline)) long ab_pwrite64(long fd, const void *buf, long n,
							      uint32_t lo, uint32_t hi)
{
	return ab_sys6(AB_NR_PWRITE64, fd, (long)buf, n, 0, (long)lo, (long)hi);
}

/* long frog_ab_clone_raw(flags, stack_top, fn, arg): raw clone (o32
 * order: flags, newsp, parent_tid, tls, child_tid).  The child calls
 * fn(arg) on the new stack and exit_group()s with its return value.
 * Returns the child pid, or a negative errno. */
__asm__(".text\n"
	".align 2\n"
	".globl frog_ab_clone_raw\n"
	".hidden frog_ab_clone_raw\n"
	".type frog_ab_clone_raw, @function\n"
	".set push\n"
	".set noreorder\n"
	".set nomips16\n"
	".ent frog_ab_clone_raw\n"
	"frog_ab_clone_raw:\n"
	"	li	$8, -8\n"
	"	and	$5, $5, $8\n"
	"	addiu	$5, $5, -32\n"
	"	sw	$6, 0($5)\n"
	"	sw	$7, 4($5)\n"
	"	move	$6, $0\n"
	"	move	$7, $0\n"
	"	addiu	$sp, $sp, -32\n"
	"	sw	$0, 16($sp)\n"
	"	li	$2, 4120\n"
	"	syscall\n"
	"	bnez	$7, 1f\n"
	"	nop\n"
	"	beqz	$2, 2f\n"
	"	nop\n"
	"	jr	$ra\n"
	"	addiu	$sp, $sp, 32\n"
	"1:	addiu	$sp, $sp, 32\n"
	"	jr	$ra\n"
	"	subu	$2, $0, $2\n"
	"2:	lw	$25, 0($sp)\n"
	"	lw	$4, 4($sp)\n"
	"	jalr	$25\n"
	"	nop\n"
	"	move	$4, $2\n"
	"	li	$2, 4246\n"
	"	syscall\n"
	"	break\n"
	".end frog_ab_clone_raw\n"
	".size frog_ab_clone_raw, .-frog_ab_clone_raw\n"
	".set pop\n");

#elif defined(__x86_64__)
#define AB_ASYNC 1
#define AB_NR_CLOSE 3
#define AB_NR_FSYNC 74
#define AB_NR_FDATASYNC 75
#define AB_NR_PWRITE64 18
#define AB_NR_OPENAT 257
#define AB_NR_MKDIRAT 258
#define AB_NR_UNLINKAT 263
#define AB_NR_RENAMEAT 264
#define AB_NR_CLOSE_RANGE 436
#define AB_NR_NANOSLEEP 35

static inline __attribute__((always_inline)) long ab_sys4(long n, long a, long b, long c, long d)
{
	register long r10 __asm__("r10") = d;
	unsigned long ret;

	__asm__ __volatile__("syscall"
			     : "=a"(ret)
			     : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10)
			     : "rcx", "r11", "memory");
	return (long)ret;
}

static inline __attribute__((always_inline)) long ab_pwrite64(long fd, const void *buf, long n,
							      uint32_t lo, uint32_t hi)
{
	return ab_sys4(AB_NR_PWRITE64, fd, (long)buf, n, (long)((uint64_t)hi << 32 | lo));
}

/* x86-64 clone(flags, newsp, parent_tid, child_tid, tls) */
__asm__(".text\n"
	".globl frog_ab_clone_raw\n"
	".hidden frog_ab_clone_raw\n"
	".type frog_ab_clone_raw, @function\n"
	"frog_ab_clone_raw:\n"
	"	and	$-16, %rsi\n"
	"	sub	$16, %rsi\n"
	"	mov	%rcx, 8(%rsi)\n"
	"	mov	%rdx, %r9\n"
	"	xor	%edx, %edx\n"
	"	xor	%r10d, %r10d\n"
	"	xor	%r8d, %r8d\n"
	"	mov	$56, %eax\n"
	"	syscall\n"
	"	test	%rax, %rax\n"
	"	jnz	1f\n"
	"	xor	%ebp, %ebp\n"
	"	mov	8(%rsp), %rdi\n"
	"	call	*%r9\n"
	"	mov	%eax, %edi\n"
	"	mov	$231, %eax\n"
	"	syscall\n"
	"	hlt\n"
	"1:	ret\n"
	".size frog_ab_clone_raw, .-frog_ab_clone_raw\n");
#endif

#ifdef AB_ASYNC
long frog_ab_clone_raw(unsigned long flags, void *stack_top, int (*fn)(void *), void *arg)
	__attribute__((visibility("hidden")));

static inline __attribute__((always_inline)) long ab_pwrite_all(long fd, const uint8_t *p,
								 uint32_t len, uint32_t lo,
								 uint32_t hi)
{
	while (len) {
		long r = ab_pwrite64(fd, p, (long)len, lo, hi);

		if (r == -EINTR)
			continue;
		if (r < 0)
			return r;
		if (r == 0)
			return -EIO;
		p += r;
		len -= (uint32_t)r;
		hi += (lo + (uint32_t)r) < lo;
		lo += (uint32_t)r;
	}
	return 0;
}

#define AB_INLINE static inline __attribute__((always_inline))

AB_INLINE long ab_open(const char *path, int flags)
{
	return ab_sys4(AB_NR_OPENAT, AT_FDCWD, (long)path, flags | O_CLOEXEC, 0644);
}

AB_INLINE long ab_sync_fd(long nr, long fd)
{
	long r;

	do
		r = ab_sys4(nr, fd, 0, 0, 0);
	while (r == -EINTR);
	return r;
}

/* The mutating steps of the writer.  *step counts them for the FROG_HOST
 * crash simulation, which cuts the power in the child exactly as io_pwrite,
 * io_sync and io_rename do in the synchronous writer. */
#ifdef FROG_HOST
#define AB_CUT(j, step) ((j)->crash_at >= 0 && (*(step))++ == (j)->crash_at)
#else
#define AB_CUT(j, step) ((void)(step), 0)
#endif

AB_INLINE long w_pwrite(const ab_job_t *j, long *step, long fd, const uint8_t *p, uint32_t len,
			uint32_t lo, uint32_t hi)
{
#ifdef FROG_HOST
	if (AB_CUT(j, step)) {
		if (j->crash_mode == FROG_AB_CRASH_PREFIX) {
			(void)ab_pwrite_all(fd, p, len / 2, lo, hi);
		} else if (j->crash_mode == FROG_AB_CRASH_FULL) {
			(void)ab_pwrite_all(fd, p, len, lo, hi);
		} else if (j->crash_mode == FROG_AB_CRASH_GARBLE) {
			volatile uint8_t junk[512];
			uint32_t rng = j->crash_rng, done = 0, i, n;

			for (; done < len; done += n) {
				n = len - done < sizeof(junk) ? len - done : sizeof(junk);
				for (i = 0; i < n; i++) {
					rng ^= rng << 13;
					rng ^= rng >> 17;
					rng ^= rng << 5;
					junk[i] = (uint8_t)rng;
				}
				(void)ab_pwrite_all(fd, (const uint8_t *)junk, n, lo + done, hi);
			}
		}
		return -EIO;
	}
#endif
	(void)j;
	(void)step;
	return ab_pwrite_all(fd, p, len, lo, hi);
}

AB_INLINE long w_sync(const ab_job_t *j, long *step, long nr, long fd)
{
#ifdef FROG_HOST
	if (AB_CUT(j, step)) {
		if (j->crash_mode == FROG_AB_CRASH_FULL)
			(void)ab_sync_fd(nr, fd);
		return -EIO;
	}
#endif
	(void)j;
	(void)step;
	return ab_sync_fd(nr, fd);
}

AB_INLINE long w_rename(const ab_job_t *j, long *step, const char *from, const char *to)
{
#ifdef FROG_HOST
	if (AB_CUT(j, step)) {
		if (j->crash_mode == FROG_AB_CRASH_FULL) {
			(void)ab_sys4(AB_NR_RENAMEAT, AT_FDCWD, (long)from, AT_FDCWD, (long)to);
		} else if (j->crash_mode != FROG_AB_CRASH_NONE) {
			long fd = ab_open(to, O_WRONLY | O_CREAT);

			if (fd >= 0)
				(void)ab_sys4(AB_NR_CLOSE, fd, 0, 0, 0);
			if (j->crash_mode == FROG_AB_CRASH_GARBLE)
				(void)ab_sys4(AB_NR_UNLINKAT, AT_FDCWD, (long)from, 0, 0);
		}
		return -EIO;
	}
#endif
	(void)j;
	(void)step;
	return ab_sys4(AB_NR_RENAMEAT, AT_FDCWD, (long)from, AT_FDCWD, (long)to);
}

/* As save_in_place(): payload, fdatasync, header, fdatasync. */
AB_INLINE long w_in_place(const ab_job_t *j, long *step)
{
	uint32_t hlo = j->off_lo, hhi = j->off_hi, plo = hlo + FROG_AB_HEADER;
	uint32_t phi = hhi + (plo < hlo);
	long fd = ab_open(j->path, O_WRONLY), r;

	if (fd < 0)
		return fd;
	r = w_pwrite(j, step, fd, j->payload, j->len, plo, phi);
	if (!r)
		r = w_sync(j, step, AB_NR_FDATASYNC, fd);
	if (!r)
		r = w_pwrite(j, step, fd, j->hdr, FROG_AB_HEADER, hlo, hhi);
	if (!r)
		r = w_sync(j, step, AB_NR_FDATASYNC, fd);
	(void)ab_sys4(AB_NR_CLOSE, fd, 0, 0, 0);
	return r;
}

/* As write_new_file(): the whole "<path>.new", fsync of its directory (the
 * FAT chain), fsync of the file, rename.  The directory is made when it is
 * missing.  A file that does not fit on the card is deleted again (not one
 * whose rename failed: that is whole, and frog_ab_read may need it). */
AB_INLINE long w_create(ab_job_t *j, long *step)
{
	uint32_t off = FROG_AB_HEADER + j->len, left = j->fill;
	long fd = ab_open(j->tmp, O_WRONLY | O_CREAT | O_TRUNC), dfd, r;

	if (fd == -ENOENT) {
		char *c;

		for (c = j->dir + 1; j->dir[0] && *c; c++) {
			if (*c != '/')
				continue;
			*(volatile char *)c = 0;
			(void)ab_sys4(AB_NR_MKDIRAT, AT_FDCWD, (long)j->dir, 0755, 0);
			*(volatile char *)c = '/';
		}
		(void)ab_sys4(AB_NR_MKDIRAT, AT_FDCWD, (long)j->dir, 0755, 0);
		fd = ab_open(j->tmp, O_WRONLY | O_CREAT | O_TRUNC);
	}
	if (fd < 0)
		return fd;
	r = w_pwrite(j, step, fd, j->payload, j->len, FROG_AB_HEADER, 0);
	if (!r)
		r = w_pwrite(j, step, fd, j->hdr, FROG_AB_HEADER, 0, 0);
	while (!r && left) {
		uint32_t n = left < sizeof(ab_zeros) ? left : (uint32_t)sizeof(ab_zeros);

		r = w_pwrite(j, step, fd, j->zeros, n, off, 0);
		off += n;
		left -= n;
	}
	if (!r) {
		dfd = ab_open(j->dir, O_RDONLY | O_DIRECTORY);
		if (dfd < 0) {
			r = dfd;
		} else {
			r = ab_sync_fd(AB_NR_FSYNC, dfd);
			(void)ab_sys4(AB_NR_CLOSE, dfd, 0, 0, 0);
		}
	}
	if (!r)
		r = w_sync(j, step, AB_NR_FSYNC, fd);
	dfd = ab_sys4(AB_NR_CLOSE, fd, 0, 0, 0);
	if (!r)
		r = dfd;
	if (r == -ENOSPC)
		(void)ab_sys4(AB_NR_UNLINKAT, AT_FDCWD, (long)j->tmp, 0, 0);
	if (!r)
		r = w_rename(j, step, j->tmp, j->path);
	return r;
}

/* The writer child: inline syscalls only (checked by the gates on the
 * disassembly: no call instruction may appear in this function). */
__attribute__((noinline, used, no_stack_protector)) int frog_ab_writer(void *arg)
{
	ab_job_t *j = arg;
	long fd, r, step = 0;

	r = ab_sys4(AB_NR_CLOSE_RANGE, 0, (long)~0u, 0, 0);
	if (r == -ENOSYS) {
		for (fd = 0; fd < 1024; fd++)
			(void)ab_sys4(AB_NR_CLOSE, fd, 0, 0, 0);
	}
#ifdef FROG_HOST
	while ((fd = ab_open(j->hold, O_RDONLY)) >= 0) {
		(void)ab_sys4(AB_NR_CLOSE, fd, 0, 0, 0);
		(void)ab_sys4(AB_NR_NANOSLEEP, (long)&j->nap, 0, 0, 0);
	}
#endif
	r = 0;
	if (j->recover)
		r = w_rename(j, &step, j->tmp, j->path);
	if (!r)
		r = j->create ? w_create(j, &step) : w_in_place(j, &step);
	if (!r)
		return 0;
	return -r > 0 && -r < 256 ? (int)-r : EIO;
}
#endif

int frog_ab_async_init(size_t max_payload)
{
	(void)frog_ab_wait();
	if (ab_buf && ab_buf_cap >= max_payload)
		return 0;
	free(ab_buf);
	ab_buf = malloc(FROG_AB_HEADER + max_payload);
	ab_buf_cap = ab_buf ? max_payload : 0;
	if (!ab_stack)
		ab_stack = malloc(AB_STACK_SIZE);
	return ab_buf && ab_stack ? 0 : -ENOMEM;
}

static int reap(int options)
{
	int st = 0;
	pid_t r;

	if (!ab_pid)
		return 0;
	do
		r = wait4(ab_pid, &st, options, NULL);
	while (r < 0 && errno == EINTR);
	if (r == 0)
		return 1; /* still running (WNOHANG) */
	if (r < 0)
		ab_last = -errno;
	else if (WIFEXITED(st))
		ab_last = -WEXITSTATUS(st);
	else
		ab_last = -EIO;
	ab_pid = 0;
	return 0;
}

int frog_ab_busy(void)
{
	return reap(WNOHANG);
}

int frog_ab_wait(void)
{
	int r;

	(void)reap(0);
	r = ab_last; /* also of a writer that frog_ab_busy() has reaped */
	ab_last = 0;
	return r;
}

int frog_ab_async_how(void)
{
	return ab_how;
}

#ifdef AB_ASYNC
/* ab_plan() for the asynchronous writer: nothing is written here.  A whole
 * "<path>.new" beside a path without a valid header is planned as if it were
 * already in place; the child renames it first (job->recover). */
static int ab_plan_async(const char *path, size_t len, size_t payload_cap, ab_plan_t *p,
			 ab_job_t *j)
{
	int r = plan_once(path, len, payload_cap, 0, p);

	if (p->fd >= 0)
		close(p->fd);
	p->fd = -1;
	j->recover = 0;
	if (r || !p->novalid || new_path(path, j->tmp, sizeof(j->tmp)) || !new_is_whole(j->tmp))
		return r;
	r = plan_once(j->tmp, len, payload_cap, 0, p);
	if (p->fd >= 0)
		close(p->fd);
	p->fd = -1;
	j->recover = 1;
	return r;
}
#endif

/* must: write here when no child can, else -EAGAIN.  (noipa: one clone call in
 * one function, which the writer gate looks at.) */
static __attribute__((noipa)) int write_async(const char *path, const frog_ab_id_t *id, const void *payload, size_t len,
		       size_t payload_cap, int must)
{
#ifdef AB_ASYNC
	ab_plan_t p;
	sigset_t all, old;
	long pid;
	size_t n;
	int r;
	uint64_t total;
	const char *slash;

	(void)frog_ab_wait();
	ab_how = FROG_AB_HOW_SYNC;
	if (!path || !id || (!payload && len))
		return -EINVAL;
	n = strlen(path);
	if (!ab_buf || !ab_stack || len > ab_buf_cap || n >= sizeof(ab_job.path))
		return must ? ab_write_sync(path, id, payload, len, payload_cap) : -EAGAIN;
	r = ab_plan_async(path, len, payload_cap, &p, &ab_job);
	if (r)
		return r;
	ab_job.create = p.action != AB_IN_PLACE;
	total = 2 * ab_half_size(p.cap);
	if (ab_job.create && (total > 0xffffffffu ||
			      new_path(path, ab_job.tmp, sizeof(ab_job.tmp))))
		return must ? ab_write_sync(path, id, payload, len, payload_cap) : -EAGAIN;
	slash = strrchr(path, '/');
	if (!slash) {
		strcpy(ab_job.dir, ".");
	} else {
		n = slash == path ? 1 : (size_t)(slash - path);
		memcpy(ab_job.dir, path, n);
		ab_job.dir[n] = 0;
		n = strlen(path);
	}

	memcpy(ab_buf + FROG_AB_HEADER, payload, len);
	build_header(ab_buf, id, p.seq, (uint32_t)len, frog_crc32(0, payload, len), p.cap);
	memcpy(ab_job.path, path, n + 1);
	ab_job.hdr = ab_buf;
	ab_job.payload = ab_buf + FROG_AB_HEADER;
	ab_job.zeros = ab_zeros;
	ab_job.len = (uint32_t)len;
	ab_job.off_lo = (uint32_t)p.target;
	ab_job.off_hi = (uint32_t)(p.target >> 32);
	ab_job.fill = (uint32_t)(total - FROG_AB_HEADER - len);
#ifdef FROG_HOST
	snprintf(ab_job.hold, sizeof(ab_job.hold), "%s.hold", path);
	ab_job.nap.tv_nsec = 5000000;
	ab_job.crash_at = crash_at;
	ab_job.crash_mode = crash_mode;
	ab_job.crash_rng = crash_rng;
#endif

	sigfillset(&all);
	sigprocmask(SIG_SETMASK, &all, &old);
	ab_last_flags = CLONE_VM | SIGCHLD;
	ab_used_fallback = 0;
	pid = frog_ab_clone_raw(CLONE_VM | SIGCHLD, ab_stack + AB_STACK_SIZE, frog_ab_writer, &ab_job);
#ifdef FROG_HOST
	/* qemu-user refuses CLONE_VM without the thread flags (EINVAL); host
	 * test builds then run the same writer in a SIGCHLD-only child
	 * (fork semantics, same private stack).  Never in the device build. */
	if (pid == -EINVAL) {
		ab_last_flags = SIGCHLD;
		ab_used_fallback = 1;
		pid = frog_ab_clone_raw(SIGCHLD, ab_stack + AB_STACK_SIZE, frog_ab_writer, &ab_job);
	}
#endif
	sigprocmask(SIG_SETMASK, &old, NULL);
	if (pid <= 0)
		return must ? ab_write_sync(path, id, payload, len, payload_cap) : -EAGAIN;
	ab_pid = (pid_t)pid;
	ab_last = 0;
	ab_how = ab_job.create ? FROG_AB_HOW_CREATE : FROG_AB_HOW_IN_PLACE;
	return 0;
#else
	(void)frog_ab_wait();
	return must ? ab_write_sync(path, id, payload, len, payload_cap) : -EAGAIN;
#endif
}

int frog_ab_write_async(const char *path, const frog_ab_id_t *id, const void *payload, size_t len,
			size_t payload_cap)
{
	return write_async(path, id, payload, len, payload_cap, 1);
}

int frog_ab_try_async(const char *path, const frog_ab_id_t *id, const void *payload, size_t len,
		      size_t payload_cap)
{
	return write_async(path, id, payload, len, payload_cap, 0);
}

#ifdef FROG_HOST
unsigned long frog_ab_test_clone_flags(void)
{
	return ab_last_flags;
}

int frog_ab_test_used_fork_fallback(void)
{
	return ab_used_fallback;
}

void frog_ab_test_forget(void)
{
	memset(ab_bad, 0, sizeof(ab_bad));
}
#endif
