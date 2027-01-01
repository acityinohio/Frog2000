/* SPDX-License-Identifier: MIT
 *
 * saves.c: battery saves (see saves.h).
 */
#define _GNU_SOURCE
#include "saves.h"
#include "frog_hw.h"
#include "frog_sys.h"
#include "statepic.h"

#include <errno.h>
#include <fcntl.h>
#include <libretro.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

/* frog2k's save folder (its frontend wrote <stem>.srm here, and gpSP wrote
 * raw <rom stem>.sav because frog2k never set gpsp_save_method). */
#define FROG2K_SAVES FROG_SD "/saves"

static struct {
	int active;
	int sys;
	char path[FROG_PATH_MAX];
	frog_ab_id_t id;
	uint8_t *buf;            /* staging payload, cap bytes, allocated once */
	size_t cap;
	uint32_t seen_hash;      /* last hash computed */
	size_t seen_len;
	uint32_t saved_hash;     /* content of the container (or what was loaded) */
	size_t saved_len;
	int saved_valid;
	uint64_t last_change_frame; /* hash frame at which the last change was seen */
	uint64_t dirty_since;    /* hash frame at which the content became dirty */
	int dirty_seen;          /* dirty_since is set (cleared by every flush) */
	uint64_t credit_us;      /* token bucket of automatic flushes, in us */
	uint64_t credit_t;       /* time of the last refill (0: not started) */
	int container;           /* the .sav container exists (read or written) */
	/* the automatic save under way (one at a time) */
	int writing;             /* started and not yet collected */
	int had_container;       /* S.container before it */
	int how;                 /* FROG_AB_HOW_* */
	unsigned pending;        /* battery edges seen while it runs */
	uint64_t t0_us;          /* its start */
	uint64_t now_us;         /* the last frog_sram_frame call */
	int watch;               /* a save ran, or began, since then */
	int full;                /* the last one found the card full */
	struct frog_sram_stats st;
} S;

/* The writer child lent to the state's picture (frog_sram_lend). */
static struct {
	int on;   /* it runs, or its result has not been taken */
	int done; /* rc holds the result */
	int rc;
} lent;
static char spare[FROG_PATH_MAX]; /* frog_sram_spare; empty: delete nothing */

/* Cartridges with work memory for their chip (Super FX, SA-1) and no battery.
 * The core reports that memory as battery memory, and the games change it all the
 * time.  The CRC-32 of the whole ROM (No-Intro, without a copier header), and
 * nothing less exact: the header can say "no battery" in a game that does save.
 * Only cartridges whose board is known to have none (of Star Fox's two Rev 1 it
 * is not, but no other Star Fox has a battery).  Not here: Winter Gold has one,
 * whatever some lists say, and of Doom and Dragon Ball Z: Hyper Dimension the
 * Japanese boards are not known. */
static const uint32_t no_battery[] = {
	0x41a60b3f, 0xad668a41,             /* Star Fox (Japan), Rev 1 */
	0x0bae0941, 0xb18676b2, 0x8fc4e6d0, /* Star Fox (USA), Rev 1, Rev 2 */
	0xcd1f04b8,                         /* Super Star Fox Weekend (USA) */
	0x865f1a71, 0xba64da2b,             /* Starwing (Europe), Rev 1 */
	0xb48ca238,                         /* Starwing (Germany) */
	0x17c8fe56, 0xb25f606a,             /* Starwing Competition (Europe), (Germany) */
	0x360243e4, 0x09e85ea6,             /* Doom (Europe), (USA) */
	0xc6867604, 0x31b1ad00, 0x51e8a19c, /* Vortex (Europe), (USA), (Japan) */
	0x9dbc2330, 0x61a86c7f,             /* Dirt Trax FX (Europe), (USA) */
	0x0354f4b1,                         /* Dirt Racer (Europe) */
	0xa6dc166b,                         /* Dragon Ball Z: Hyper Dimension (France) */
	0xfc633ecb,                         /* Super Bomberman: Panic Bomber W (Japan) */
};
static int work_ram; /* frog_sram_rom: the game is one of these */

static size_t cur_sizes(size_t *save, size_t *rtc)
{
	*save = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) ?
		retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) : 0;
	*rtc = retro_get_memory_data(RETRO_MEMORY_RTC) ?
		retro_get_memory_size(RETRO_MEMORY_RTC) : 0;
	return *save + *rtc;
}

size_t frog_sram_size(void)
{
	size_t s, r;

	return cur_sizes(&s, &r);
}

size_t frog_sram_cap_bytes(void)
{
	return S.active ? S.cap : 0;
}

/* Hash of SAVE_RAM followed by RTC, clamped to the container capacity. */
static uint32_t content_hash(size_t *len_out)
{
	size_t save, rtc, len = cur_sizes(&save, &rtc);
	uint32_t h = 0;

	if (save > S.cap)
		save = S.cap;
	if (rtc > S.cap - save)
		rtc = S.cap - save;
	if (save)
		h = frog_crc32(h, retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), save);
	if (rtc)
		h = frog_crc32(h, retro_get_memory_data(RETRO_MEMORY_RTC), rtc);
	len = save + rtc;
	*len_out = len;
	return h ^ (uint32_t)(len * 2654435761u);
}

static size_t gather(void)
{
	size_t save, rtc;

	cur_sizes(&save, &rtc);
	if (save > S.cap)
		save = S.cap;
	if (rtc > S.cap - save)
		rtc = S.cap - save;
	if (save)
		memcpy(S.buf, retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), save);
	if (rtc)
		memcpy(S.buf + save, retro_get_memory_data(RETRO_MEMORY_RTC), rtc);
	return save + rtc;
}

static void apply(const uint8_t *data, size_t len)
{
	size_t save, rtc, n;

	cur_sizes(&save, &rtc);
	n = len < save ? len : save;
	if (n)
		memcpy(retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), data, n);
	if (rtc && len == save + rtc)
		memcpy(retro_get_memory_data(RETRO_MEMORY_RTC), data + save, rtc);
}

/* Read a raw save file (import).  reject_container: the file sits at the
 * container path, so accept it only when it cannot be a (damaged)
 * container: no FROGAB01 magic and no larger than the battery memory (a
 * container is a header plus two halves of at least that size).  Returns
 * bytes read, or -1. */
static long read_raw(const char *path, int reject_container, size_t total)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	size_t got = 0;
	struct stat st;

	if (fd < 0)
		return -1;
	if (reject_container && (fstat(fd, &st) < 0 || st.st_size <= 0 ||
			(uint64_t)st.st_size > total)) {
		close(fd);
		return -1;
	}
	while (got < S.cap) {
		ssize_t r = read(fd, S.buf + got, S.cap - got);

		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			break;
		got += (size_t)r;
	}
	close(fd);
	if (!got || (reject_container && got >= 8 && !memcmp(S.buf, "FROGAB01", 8)))
		return -1;
	return (long)got;
}

static void frog2k_stem(const char *rom_path, char *out, size_t n, int sanitize)
{
	const char *base = strrchr(rom_path, '/');
	const char *dot;
	size_t len, i;

	base = base ? base + 1 : rom_path;
	dot = strrchr(base, '.');
	len = dot && dot != base ? (size_t)(dot - base) : strlen(base);
	if (len >= n)
		len = n - 1;
	for (i = 0; i < len; i++) {
		unsigned char ch = (unsigned char)base[i];

		if (sanitize && !((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
				  (ch >= '0' && ch <= '9') || ch == '-' || ch == '_'))
			ch = '_';
		out[i] = (char)ch;
	}
	out[len] = 0;
}

void frog_sram_rom(int sys, const void *rom, size_t size)
{
	const uint8_t *p = rom;
	uint32_t crc;
	size_t i;

	work_ram = 0;
	if (!p || sys != FROG_SYS_SNES)
		return;
	if (size % 1024u == 512u) { /* a copier header */
		p += 512;
		size -= 512;
	}
	/* Super FX or SA-1; no other game is read a second time */
	if (size < 0x8000 || ((p[0x7fd6] & 0xf0) != 0x10 && (p[0x7fd6] & 0xf0) != 0x30))
		return;
	crc = frog_crc32(0, p, size);
	for (i = 0; i < sizeof(no_battery) / sizeof(no_battery[0]); i++)
		work_ram |= crc == no_battery[i];
}

int frog_sram_open(int sys, const char *key, const char *rom_path, const frog_ab_id_t *id)
{
	frog_ab_id_t expect;
	size_t save, rtc, len = 0, total;
	uint64_t seq = 0;
	int rc;

	memset(&S, 0, sizeof(S));
	total = cur_sizes(&save, &rtc);
	if (!total) {
		frog_mark("sram none");
		return 0;
	}
	S.sys = sys;
	S.id = *id;
	S.id.kind = FROG_AB_KIND_SRAM;
	S.id.core_abi = 0;
	frog_save_path(sys, key, ".sav", S.path, sizeof(S.path));
	S.cap = frog_sram_cap(sys, total);
	S.buf = malloc(S.cap);
	if (!S.buf) {
		frog_mark("sram fail err=%d", ENOMEM);
		return 0;
	}
	if (frog_ab_async_init(S.cap) < 0)
		frog_mark("sram async-init failed");
	S.active = 1;
	memset(&expect, 0, sizeof(expect));
	expect.kind = FROG_AB_KIND_SRAM;
	expect.system = S.id.system;
	memcpy(expect.core, S.id.core, sizeof(expect.core));
	rc = frog_ab_read(S.path, &expect, S.buf, S.cap, &len, &seq);
	if (rc == 0) {
		apply(S.buf, len);
		S.container = 1;
		frog_mark("sram load ok bytes=%zu seq=%llu", len, (unsigned long long)seq);
		S.saved_hash = content_hash(&S.saved_len);
		S.saved_valid = 1;
	} else {
		char p[FROG_PATH_MAX], stem[256];
		const char *from = NULL;
		long got = -1;

		if (rc != -ENOENT)
			frog_mark("sram container unusable err=%d", rc);
		frog_save_path(sys, key, ".srm", p, sizeof(p));
		if ((got = read_raw(p, 0, total)) > 0)
			from = p;
		if (!from) {
			frog2k_stem(rom_path, stem, sizeof(stem), 1);
			snprintf(p, sizeof(p), "%s/%s.srm", FROG2K_SAVES, stem);
			if ((got = read_raw(p, 0, total)) > 0)
				from = p;
		}
		if (!from && sys == FROG_SYS_GBA) {
			frog2k_stem(rom_path, stem, sizeof(stem), 0);
			snprintf(p, sizeof(p), "%s/%s.sav", FROG2K_SAVES, stem);
			if ((got = read_raw(p, 0, total)) > 0)
				from = p;
		}
		if (!from && rc == -EBADMSG) {
			snprintf(p, sizeof(p), "%s", S.path);
			if ((got = read_raw(p, 1, total)) > 0)
				from = p;
		}
		if (from) {
			apply(S.buf, (size_t)got);
			frog_mark("sram import from=\"%s\" bytes=%ld", from, got);
			/* Not yet in a container: dirty, written by the first flush. */
			S.saved_valid = 0;
		} else {
			S.saved_hash = content_hash(&S.saved_len);
			S.saved_valid = 1;
		}
	}
	S.seen_hash = content_hash(&S.seen_len);
	S.last_change_frame = 0;
	if (work_ram) {
		/* The game starts as it always did, also with a file that an
		 * older card wrote.  Nothing is written from here on. */
		S.active = 0;
		frog_mark("sram work-ram");
		return 0;
	}
	return 1;
}

void frog_sram_divert(const char *path)
{
	snprintf(S.path, sizeof(S.path), "%s", path);
}

static int is_dirty(void)
{
	/* Never create a container for an empty payload: PicoDrive reports
	 * SAVE_RAM as 0 bytes once the frame count is non-zero while the game
	 * has written nothing to it. */
	if (!S.container && !S.seen_len)
		return 0;
	return !S.saved_valid || S.seen_hash != S.saved_hash || S.seen_len != S.saved_len;
}

int frog_sram_dirty(void)
{
	return S.active && is_dirty();
}

static void rehash(uint64_t frame)
{
	size_t len;
	uint32_t h = content_hash(&len);

	if (h != S.seen_hash || len != S.seen_len) {
		S.seen_hash = h;
		S.seen_len = len;
		S.last_change_frame = frame;
	}
}

static void note_ms(uint64_t us, char how)
{
	unsigned ms = us / 1000u > 99999u ? 99999u : (unsigned)(us / 1000u);

	if (S.st.how == 0 || ms > S.st.max_ms) {
		S.st.max_ms = ms;
		S.st.how = how;
	}
}

static void lent_take(void)
{
	lent.rc = frog_ab_wait();
	lent.on = 0;
	lent.done = 1;
}

/* The pictures of one folder, in the order of the folder, until need bytes are
 * free; the size tells a picture from anything else of that name.  A static
 * buffer: this may run beside a game. */
static uint64_t free_folder(int sys, uint64_t need)
{
	static uint64_t ent[128]; /* struct linux_dirent64: u16 at 16 the length, name at 19 */
	char p[FROG_PATH_MAX];
	uint64_t freed = 0;
	char *name;
	long n, at;
	int fd;

	frog_save_path(sys, "x", "", p, sizeof(p));
	name = strrchr(p, '/') + 1;
	*name = 0;
	fd = open(p, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (fd < 0)
		return 0;
	while (freed < need && (n = syscall(SYS_getdents64, fd, ent, sizeof(ent))) > 0)
		for (at = 0; at < n && freed < need;) {
			const char *d = (const char *)ent + at;
			const char *file = d + 19;
			size_t len = strlen(file);
			struct stat st;

			at += *(const uint16_t *)(const void *)(d + 16);
			if (len < 5 || len >= sizeof(p) - (size_t)(name - p) ||
					!frog_pic_name(file + len - 4))
				continue;
			memcpy(name, file, len + 1);
			if (stat(p, &st) == 0 && st.st_size == FROG_PIC_FILE && unlink(p) == 0)
				freed += FROG_PIC_FILE;
		}
	close(fd);
	return freed;
}

int frog_sram_room(int rc, uint64_t need)
{
	uint64_t freed = 0;
	int sys;

	if (rc != -ENOSPC || !spare[0])
		return 0;
	if (unlink(spare) == 0)
		freed = FROG_PIC_FILE;
	for (sys = 0; sys < FROG_SYS_COUNT && freed < need; sys++)
		freed += free_folder(sys, need - freed);
	if (freed)
		frog_mark("card full: pictures deleted bytes=%llu", (unsigned long long)freed);
	return freed != 0;
}

/* The same for the battery save's own container (two halves). */
static int make_room(int rc)
{
	return frog_sram_room(rc, 2u * ((uint64_t)S.cap + 8192u));
}

/* Collect the writer.  now_us: the time, or 0 when it is not known (outside
 * the game loop: the save then counts as long as it was last seen). */
static int collect(uint64_t now_us)
{
	int rc;

	if (lent.on) { /* then no battery save runs */
		lent_take();
		return 0;
	}
	rc = frog_ab_wait();
	if (!S.writing)
		return rc;
	S.writing = 0;
	if (!now_us)
		now_us = S.now_us;
	note_ms(now_us > S.t0_us ? now_us - S.t0_us : 0,
		S.how == FROG_AB_HOW_CREATE ? 'n' : 'a');
	if (rc < 0) {
		frog_mark("sram write fail err=%d", rc);
		S.saved_valid = 0; /* the async write failed: still dirty */
		S.container = S.had_container;
		S.st.failed++;
		S.full = rc == -ENOSPC; /* it is due again */
	}
	return rc;
}

int frog_sram_wait(void)
{
	return collect(0);
}

int frog_sram_saving(void)
{
	return S.watch;
}

const struct frog_sram_stats *frog_sram_stats(void)
{
	return &S.st;
}

int frog_sram_lend(const char *path, const frog_ab_id_t *id, const void *payload, size_t len)
{
	int rc;

	if (S.writing || lent.on)
		return -EBUSY;
	rc = frog_ab_try_async(path, id, payload, len, len);
	lent.on = rc == 0;
	lent.done = 0;
	return rc;
}

int frog_sram_lent(int *rc)
{
	if (lent.on && !frog_ab_busy())
		lent_take();
	if (!lent.done)
		return lent.on;
	lent.done = 0;
	*rc = lent.rc;
	return -1;
}

void frog_sram_spare(const char *path)
{
	snprintf(spare, sizeof(spare), "%s", path);
}

/* The payload CRC for the markers only (tests compare it with the
 * container on the card); not computed when markers are off. */
static uint32_t mark_crc(size_t len)
{
	return frog_debug_enabled() ? frog_crc32(0, S.buf, len) : 0;
}

static void flush_async(uint64_t frame, const char *why)
{
	size_t len = gather();
	int rc;

	/* frog_ab_write_async reaps a previous writer itself and drops its
	 * result, so collect it here first. */
	(void)frog_sram_wait();
	S.t0_us = S.now_us;
	S.watch = 1;
	if (S.full)
		(void)make_room(-ENOSPC);
	S.full = 0;
	rc = frog_ab_write_async(S.path, &S.id, S.buf, len, S.cap);
	S.how = frog_ab_async_how();
	if (rc < 0) {
		frog_mark("sram write fail err=%d why=%s", rc, why);
		S.st.failed++;
		S.full = rc == -ENOSPC;
		return;
	}
	if (S.how == FROG_AB_HOW_SYNC) {
		S.st.held++; /* no writer: it is done, in the game's time */
	} else {
		S.writing = 1;
		S.had_container = S.container;
		S.st.async++;
		S.st.created += S.how == FROG_AB_HOW_CREATE;
	}
	S.saved_hash = S.seen_hash;
	S.saved_len = S.seen_len;
	S.saved_valid = 1;
	S.container = 1;
	S.dirty_seen = 0;
	frog_mark("sram flush %s bytes=%zu why=%s frame=%llu crc=%08x",
		  S.how == FROG_AB_HOW_SYNC ? "held" : "async", len, why,
		  (unsigned long long)frame, (unsigned)mark_crc(len));
}

/* Can the container take len payload bytes in place (no create, no grow,
 * so no directory entry and no FAT sector is written)?  Conservative:
 * the file is exactly two halves of H bytes, one header at 0 or H names a
 * cap whose half size is H and that holds len, and a valid half exists
 * (frog_ab.h geometry: H = 512 + cap rounded up to 4096). */
static int in_place_ok(size_t len)
{
	struct stat st;
	uint8_t h[FROG_AB_HEADER];
	uint64_t half;
	int fd, i, ok = 0;

	if (!S.container || stat(S.path, &st) < 0 || st.st_size <= 0 ||
			(st.st_size & 8191) != 0)
		return 0;
	half = (uint64_t)st.st_size / 2u;
	fd = open(S.path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return 0;
	for (i = 0; i < 2 && !ok; i++) {
		uint32_t cap;

		if (pread(fd, h, sizeof(h), (off_t)(i ? half : 0)) != (ssize_t)sizeof(h) ||
				memcmp(h, "FROGAB01", 8))
			continue;
		cap = (uint32_t)h[56] | (uint32_t)h[57] << 8 | (uint32_t)h[58] << 16 |
			(uint32_t)h[59] << 24;
		ok = len <= cap && (((uint64_t)FROG_AB_HEADER + cap + 4095u) & ~4095ull) == half;
	}
	close(fd);
	if (ok) {
		frog_ab_id_t expect;

		memset(&expect, 0, sizeof(expect));
		expect.kind = FROG_AB_KIND_SRAM;
		expect.system = S.id.system;
		memcpy(expect.core, S.id.core, sizeof(expect.core));
		ok = frog_ab_has_valid(S.path, &expect) == 1;
	}
	return ok;
}

/* Automatic flushes are paid from a token bucket: FROG_SRAM_BUCKET flushes
 * at once, refilled at one per FROG_SRAM_REFILL_US. */
static void bucket_refill(uint64_t now_us)
{
	const uint64_t full = (uint64_t)FROG_SRAM_BUCKET * FROG_SRAM_REFILL_US;

	if (!S.credit_t) {
		S.credit_t = now_us ? now_us : 1;
		S.credit_us = full;
		return;
	}
	if (now_us > S.credit_t) {
		S.credit_us += now_us - S.credit_t;
		if (S.credit_us > full)
			S.credit_us = full;
		S.credit_t = now_us;
	}
}

/* One battery-edge flush (LOW, CRITICAL, CUTOFF): outside the bucket.  At
 * CUTOFF only an in-place write into the existing container. */
static void edge_flush(uint64_t frame, const char *why, int in_place_only)
{
	rehash(frame);
	if (!is_dirty())
		return;
	if (in_place_only) {
		(void)frog_sram_wait();
		if (!in_place_ok(gather())) {
			frog_mark("sram flush refused why=%s cutoff", why);
			return;
		}
		S.full = 0; /* nothing is deleted now */
	}
	flush_async(frame, why);
}

void frog_sram_frame(uint64_t frame, uint64_t now_us, int cutoff, unsigned edges)
{
	if (!S.active)
		return;
	if (S.watch) {
		/* the frame in which a save began or ran */
		unsigned ms = (unsigned)((now_us - S.now_us) / 1000u);

		if (S.how == FROG_AB_HOW_SYNC)
			note_ms(now_us - S.t0_us, 's');
		if (ms > S.st.gap_ms)
			S.st.gap_ms = ms;
	}
	/* A save never waits for the one before it: while the writer runs, a
	 * due flush and a battery edge stay due.  The same goes for a writer
	 * that is lent. */
	if ((S.writing || lent.on) && !frog_ab_busy())
		(void)collect(now_us);
	S.now_us = now_us;
	S.watch = S.writing;
	bucket_refill(now_us);
	if (edges & FROG_SRAM_EDGE_CUTOFF)
		edge_flush(frame, "cutoff", 1);
	if (cutoff) {
		S.pending = 0;
		return;
	}
	edges |= S.pending;
	S.pending = 0;
	if (S.writing || lent.on)
		S.pending = edges & (FROG_SRAM_EDGE_CRITICAL | FROG_SRAM_EDGE_LOW);
	else if (edges & FROG_SRAM_EDGE_CRITICAL)
		edge_flush(frame, "critical", 0);
	else if (edges & FROG_SRAM_EDGE_LOW)
		edge_flush(frame, "low", 0);
	if (frame % FROG_SRAM_HASH_FRAMES)
		return;
	rehash(frame);
	if (!is_dirty()) {
		S.dirty_seen = 0;
		return;
	}
	if (!S.dirty_seen) {
		S.dirty_seen = 1;
		S.dirty_since = S.last_change_frame > frame ? frame : S.last_change_frame;
		frog_mark("sram dirty frame=%llu", (unsigned long long)S.dirty_since);
	}
	if (frame - S.last_change_frame >= FROG_SRAM_QUIET_FRAMES ||
			frame - S.dirty_since >= FROG_SRAM_BUSY_FRAMES) {
		const char *why = frame - S.last_change_frame >= FROG_SRAM_QUIET_FRAMES ?
			"quiet" : "busy";

		if (S.writing || lent.on)
			return; /* the next hash frame asks again */
		if (S.credit_us < FROG_SRAM_REFILL_US)
			return; /* rate limit: wait for the next token */
		S.credit_us -= FROG_SRAM_REFILL_US;
		flush_async(frame, why);
	}
}

int frog_sram_due(void)
{
	if (!S.active)
		return 0;
	if (!lent.on) /* else no battery save is on its way */
		(void)frog_sram_wait();
	rehash(S.last_change_frame);
	return is_dirty();
}

int frog_sram_flush_sync(int cutoff, const char *why)
{
	size_t len;
	int rc;

	if (!S.active)
		return 0;
	S.watch = 0;   /* a menu or the end: not a frame of the game */
	S.pending = 0; /* all of it is written here */
	if (!frog_sram_due())
		return 0;
	if (cutoff) {
		frog_mark("sram flush refused why=%s cutoff", why);
		return -1;
	}
	(void)frog_sram_wait(); /* a writer that is lent */
	len = gather();
	rc = frog_ab_write(S.path, &S.id, S.buf, len, S.cap);
	if (make_room(rc))
		rc = frog_ab_write(S.path, &S.id, S.buf, len, S.cap);
	if (rc < 0) {
		frog_mark("sram write fail err=%d why=%s", rc, why);
		return -1;
	}
	S.saved_hash = S.seen_hash;
	S.saved_len = S.seen_len;
	S.saved_valid = 1;
	S.container = 1;
	S.dirty_seen = S.full = 0;
	frog_mark("sram flush sync bytes=%zu why=%s crc=%08x", len, why,
		  (unsigned)mark_crc(len));
	return 0;
}
