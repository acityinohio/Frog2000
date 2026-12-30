/* SPDX-License-Identifier: MIT
 *
 * ident.c: ROM identification for titles and box art (docs/design.md §5.4).
 *
 * Per game, in this order:
 *   1. the file name (without extension; a zip's own name) is a No-Intro
 *      name or ROM file name of the title database: identified, no I/O;
 *   2. the identity cache /system/cache/<sys>.ids has the ROM's CRC-32s
 *      (keyed by the path, checked against size and mtime in the
 *      background): looked up at once;
 *   3. otherwise the file name says which game it most likely is, however
 *      it is written (frog_tdb_by_loose, no I/O): title and picture at once,
 *      as a guess (game_t.guess);
 *      A Game Boy Advance game whose name says nothing: the four letters in
 *      its header (frog_tdb_by_code), read when the list opens, or in the
 *      background after the first L_IDENT_CODES_OPEN;
 *   4. with or without a guess, in the background (ident_step, a bounded
 *      amount per frame while no button is in use, the cursor's game first,
 *      games without a guess before the others):
 *        .zip   the entry's CRC-32 from the central directory (no data
 *               read); a zipped NES/SNES ROM with a header or an SMD
 *               Genesis ROM that does not match is inflated (at most
 *               L_IDENT_ZIP_MAX) straight into the hash by the rules of
 *               frog_title.h (frog_zip_stream: a 128 KiB window, never a
 *               buffer of the ROM's size: NOMMU, frog_zip.h); a button
 *               pressed meanwhile stops it (zcrc_sink);
 *        other  frog_romcrc_file_* over the file, L_IDENT_BYTES_PER_FRAME
 *               per frame;
 *      the result goes into the cache.  A CRC in the database corrects a
 *      wrong guess; a ROM no database knows (a translation, a patched or
 *      bad dump) keeps the guess its name gave, but not the one of its code:
 *      a changed game has the code of the original.
 * Game Boy and Game Boy Color look in both databases and art packs (each
 * folder holds the other's ROMs too).  User art in rom/<sys>/art/ wins over
 * the pack (main.c).
 *
 * The cache is an A/B container (frog_ab, kind FROG_AB_KIND_IDS) alone in
 * /system/cache/: a power cut during a write leaves the previous half
 * valid, and a lost or damaged cache only costs hashing again.  Payload:
 *    0 u32 magic "FID1", 4 u32 count, then count x 28 bytes sorted by key:
 *    u64 key (frog_title_hash of the full path: FAT names are case
 *    insensitive), u32 size, u32 mtime, u32 crc, u32 crc_full, u32 flags
 *    (bit 0: crc_full is meaningful).
 * After the entries the payload may hold a verification stamp (older
 * launchers ignore it): u32 "VST1", then for the databases and art packs
 * opened with this list (db[0], db[1], pak[0], pak[1]) u32 size, u32
 * mtime, u32 content CRC from its header (zeros when absent).  A database or pack is
 * CRC-checked whole (frog_tdb_open / frog_pak_open verify) only when its
 * stamp differs from the saved one, so after a card change it is read
 * whole once, and later boots read only what lookups need (for NES the
 * 218 KiB of tables, not the 471 KiB database and 172 KiB pack index).
 * It is written when the background queue drains, when the list is left,
 * before a launch and every L_IDCACHE_FLUSH_US while it changes, never at
 * CUTOFF battery (main.c), and holds only the ROMs of the current list.
 *
 * A child writes it (frog_ab_write_async, as the player's battery saves), so
 * that the main loop goes on reading the buttons: on a slow, nearly full card
 * the first write takes seconds (FAT looks for free space from the start of
 * the card).  While it runs no ROM is read (ident_step): that would wait for
 * the card behind it.  So nothing new comes up that would have to be written
 * at the same time.
 *
 * Memory is static: the database tables (IDENT_ARENA), the cache, the
 * hashing state and one read buffer; and the child's copy of the file with
 * its stack, allocated once by ident_init().
 */
#define _GNU_SOURCE
#include "launcher.h"
#include "frog_ab.h"
#include "frog_zip.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define IDENT_ARENA (384u * 1024u)
#define L_IDENT_ZIP_MAX (8u << 20)
#define IDC_MAGIC 0x31444946u /* "FID1" */
#define IDC_ENT 28u
#define IDC_HDR 8u
#define IDC_MAX L_MAX_GAMES
#define IDC_VST_MAGIC 0x31545356u /* "VST1" */
#define IDC_VST_LEN (4u + 4u * 12u)

static uint32_t frog_get_le32_l(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void frog_put_le32_l(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static int frog_has_suffix_ci_l(const char *s, const char *suf)
{
	size_t n = strlen(s), m = strlen(suf);

	return n >= m && strcasecmp(s + n - m, suf) == 0;
}

typedef struct {
	uint64_t key;
	uint32_t size, mtime, crc, crc_full, flags;
} idc_t;

static uint8_t arena[IDENT_ARENA] __attribute__((aligned(8)));
static uint8_t rbuf[L_IDENT_CHUNK];
static uint8_t cbuf[IDC_HDR + IDC_ENT * IDC_MAX + IDC_VST_LEN];

/* verification stamps of db[0], db[1], pak[0], pak[1] */
typedef struct {
	uint32_t size, mtime, build;
} vst_t;
static vst_t vst_saved[4], vst_now[4];
static uint64_t keys_tmp[L_MAX_GAMES];
static idc_t cache[IDC_MAX];
static frog_romcrc_file_t rf;

static struct {
	int sys; /* opened for, -1 none */
	frog_tdb_t db[2];
	frog_pak_t pak[2];
	int ndb, npak, have;
	int ncache, dirty;
	int hash_idx; /* game being hashed, -1 */
	uint64_t hash_key; /* its path_key */
	int hash_held;     /* rf is open, its game's index is not known: the
			      list was read again (ident_loaded) */
	int no_pending;    /* every game without a guess is identified */
	int no_code;       /* no game waits for a look at its code */
	uint32_t hash_size, hash_mtime;
	int scan;
	uint8_t verified[FROG_SYS_COUNT];
} I = { .sys = -1, .hash_idx = -1 };

/* the cache file on its way to the card; not in I, which close_all() empties */
static struct {
	int on, sys, n;
	int folder; /* it makes the folder first */
#ifdef FROG_HOST
	uint64_t t0;
#endif
} W;

static int sibling(int sys)
{
	return sys == FROG_SYS_GB ? FROG_SYS_GBC : sys == FROG_SYS_GBC ? FROG_SYS_GB : -1;
}

static void hash_drop(void)
{
	if (I.hash_idx >= 0 || I.hash_held)
		frog_romcrc_file_close(&rf);
	I.hash_idx = -1;
	I.hash_held = 0;
}

static void close_all(void)
{
	int i;

	for (i = 0; i < 2; i++) {
		/* never opened (the static zero state has fd 0): only reset */
		if (I.sys >= 0) {
			frog_tdb_close(&I.db[i]);
			frog_pak_close(&I.pak[i]);
		}
		I.db[i].fd = -1;
		I.pak[i].fd = -1;
	}
	hash_drop();
	I.no_pending = I.no_code = 0;
	I.ndb = I.npak = I.have = 0;
	I.ncache = 0;
	I.dirty = 0;
	I.sys = -1;
}

static void cache_path(int sys, char *out, size_t n)
{
	snprintf(out, n, "%s/%s.ids", FROG_IDCACHE_DIR, frog_systems[sys].id);
}

/* The child's result is in: say so; when it failed, the cache is still to be
 * written (if its list is still the open one). */
static int written(int r)
{
	W.on = 0;
	frog_mark("idcache write end sys=%s n=%d r=%d", frog_systems[W.sys].id, W.n, r);
	if (r && I.sys == W.sys)
		I.dirty = 1;
	return r;
}

int ident_writing(void)
{
	if (!W.on)
		return 0;
#ifdef FROG_HOST
	/* the test runner's clock is not the child's: it says how long a write takes */
	if (host_vclock() && host_now() < W.t0 + host_write_us())
		return 1;
	if (!host_vclock() && frog_ab_busy())
		return 1;
#else
	if (frog_ab_busy())
		return 1;
#endif
	(void)written(frog_ab_wait());
	return 0;
}

int ident_card_busy(void)
{
	if (!ident_writing() || !W.folder)
		return 0;
#ifdef FROG_HOST
	if (host_vclock() && host_now() >= W.t0 + host_folder_us())
		return 0;
#endif
	return 1;
}

int ident_write_wait(void)
{
	return W.on ? written(frog_ab_wait()) : 0;
}

void ident_init(void)
{
	if (frog_ab_async_init(sizeof(cbuf)))
		frog_mark("idcache: no memory for the writer"); /* the menu writes it itself */
}

static void cache_load(int sys)
{
	char path[FROG_PATH_MAX];
	frog_ab_id_t expect;
	size_t len = 0;
	uint32_t count, i;
	int r;

	while (W.sys == sys && ident_writing()) /* the list left a moment ago */
		menu_wait();
	I.ncache = 0;
	memset(vst_saved, 0, sizeof(vst_saved));
	cache_path(sys, path, sizeof(path));
	memset(&expect, 0, sizeof(expect));
	expect.kind = FROG_AB_KIND_IDS;
	expect.system = (uint32_t)sys;
	r = frog_ab_read(path, &expect, cbuf, sizeof(cbuf), &len, NULL);
	if (r) {
		if (r != -ENOENT)
			frog_mark("idcache read sys=%s err=%d (rebuilt)", frog_systems[sys].id, r);
		return;
	}
	if (len < IDC_HDR || frog_get_le32_l(cbuf) != IDC_MAGIC)
		return;
	count = frog_get_le32_l(cbuf + 4);
	if (count > IDC_MAX || len < IDC_HDR + (size_t)count * IDC_ENT)
		return;
	if (len >= IDC_HDR + (size_t)count * IDC_ENT + IDC_VST_LEN) {
		const uint8_t *v = cbuf + IDC_HDR + (size_t)count * IDC_ENT;

		if (frog_get_le32_l(v) == IDC_VST_MAGIC)
			for (i = 0; i < 4; i++) {
				vst_saved[i].size = frog_get_le32_l(v + 4 + 12 * i);
				vst_saved[i].mtime = frog_get_le32_l(v + 8 + 12 * i);
				vst_saved[i].build = frog_get_le32_l(v + 12 + 12 * i);
			}
	}
	for (i = 0; i < count; i++) {
		const uint8_t *p = cbuf + IDC_HDR + i * IDC_ENT;
		idc_t *e = &cache[I.ncache];

		e->key = (uint64_t)frog_get_le32_l(p) | (uint64_t)frog_get_le32_l(p + 4) << 32;
		e->size = frog_get_le32_l(p + 8);
		e->mtime = frog_get_le32_l(p + 12);
		e->crc = frog_get_le32_l(p + 16);
		e->crc_full = frog_get_le32_l(p + 20);
		e->flags = frog_get_le32_l(p + 24);
		/* keep the table sorted and unique even from a hand-made file */
		if (I.ncache && e->key <= cache[I.ncache - 1].key)
			continue;
		I.ncache++;
	}
	frog_mark("idcache load sys=%s n=%d", frog_systems[sys].id, I.ncache);
}

static int cache_find(uint64_t key)
{
	int lo = 0, hi = I.ncache;

	while (lo < hi) {
		int mid = lo + (hi - lo) / 2;

		if (cache[mid].key < key)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo < I.ncache && cache[lo].key == key ? lo : -1;
}

static void cache_del(uint64_t key)
{
	int i = cache_find(key);

	if (i < 0)
		return;
	memmove(&cache[i], &cache[i + 1], (size_t)(I.ncache - i - 1) * sizeof(cache[0]));
	I.ncache--;
	I.dirty = 1;
}

static void cache_put(const idc_t *e)
{
	int lo = 0, hi = I.ncache;

	while (lo < hi) {
		int mid = lo + (hi - lo) / 2;

		if (cache[mid].key < e->key)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (lo < I.ncache && cache[lo].key == e->key) {
		cache[lo] = *e;
	} else {
		if (I.ncache >= IDC_MAX)
			return; /* full: this one is hashed again next time */
		memmove(&cache[lo + 1], &cache[lo], (size_t)(I.ncache - lo) * sizeof(cache[0]));
		cache[lo] = *e;
		I.ncache++;
	}
	I.dirty = 1;
}

static void stamp(int fd, uint32_t build, vst_t *v)
{
	struct stat st;

	memset(v, 0, sizeof(*v));
	if (fd >= 0 && fstat(fd, &st) == 0) {
		v->size = (uint32_t)st.st_size;
		v->mtime = (uint32_t)st.st_mtime;
		v->build = build;
	}
}

static int open_db(int k, int sy, size_t off, int verify)
{
	char path[FROG_PATH_MAX];
	int r;

	snprintf(path, sizeof(path), "%s/%s.db", FROG_TITLES_DIR, frog_systems[sy].id);
	if (verify)
		frog_mark("titles verify %s", path);
	r = frog_tdb_open(&I.db[k], path, arena + off, IDENT_ARENA - off, verify);
	if (r == 0 && I.db[k].sys != (uint32_t)sy) {
		frog_tdb_close(&I.db[k]);
		r = -EBADMSG;
	}
	if (r && r != -ENOENT)
		frog_mark("titles %s err=%d", path, r);
	return r;
}

static int open_pak(int k, int sy, int verify)
{
	char path[FROG_PATH_MAX];
	int r;

	snprintf(path, sizeof(path), "%s/%s.pak", FROG_ARTPACK_DIR, frog_systems[sy].id);
	if (verify)
		frog_mark("art pack verify %s", path);
	r = frog_pak_open(&I.pak[k], path, verify);
	if (r == 0 && (I.pak[k].sys != (uint32_t)sy || I.pak[k].slot_w != L_ART_W ||
		       I.pak[k].slot_h != L_ART_H)) {
		frog_pak_close(&I.pak[k]);
		r = -EBADMSG;
	}
	if (r && r != -ENOENT)
		frog_mark("art pack %s err=%d", path, r);
	return r;
}

/* Databases and packs open without the whole-file CRC (the lookup tables
 * only); then each one whose stamp differs from the cache's, and that was
 * not checked yet this boot, is opened again with it (once per card
 * change: the new stamp is saved with the cache). */
void ident_open(int sys)
{
	size_t used = 0, off[2] = { 0, 0 };
	int k, sy[2] = { sys, sibling(sys) };

	if (I.sys == sys) {
		/* the same list read again: its order may differ */
		if (I.hash_idx >= 0)
			I.hash_held = 1;
		I.hash_idx = -1;
		I.no_pending = I.no_code = 0;
		return;
	}
	close_all();
	I.sys = sys;
	memset(vst_now, 0, sizeof(vst_now));
	for (k = 0; k < 2; k++) {
		if (sy[k] < 0)
			continue;
		off[k] = used;
		if (open_db(k, sy[k], used, 0) == 0)
			used += (8u * I.db[k].n_crc + 12u * I.db[k].n_keys + 8u * I.db[k].n_loose + 7u) & ~7u;
		(void)open_pak(k, sy[k], 0);
	}
	if (I.db[0].fd >= 0 || I.db[1].fd >= 0 || I.pak[0].fd >= 0 || I.pak[1].fd >= 0)
		cache_load(sys);
	for (k = 0; k < 2; k++) {
		if (sy[k] < 0)
			continue;
		stamp(I.db[k].fd, I.db[k].body_crc, &vst_now[k]);
		stamp(I.pak[k].fd, I.pak[k].idx_crc, &vst_now[2 + k]);
		if (I.verified[sy[k]])
			continue;
		if (I.db[k].fd >= 0 && memcmp(&vst_now[k], &vst_saved[k], sizeof(vst_t)) != 0) {
			frog_tdb_close(&I.db[k]);
			if (open_db(k, sy[k], off[k], 1) != 0)
				memset(&vst_now[k], 0, sizeof(vst_t));
			I.dirty = 1;
		}
		if (I.pak[k].fd >= 0 && memcmp(&vst_now[2 + k], &vst_saved[2 + k], sizeof(vst_t)) != 0) {
			frog_pak_close(&I.pak[k]);
			if (open_pak(k, sy[k], 1) != 0)
				memset(&vst_now[2 + k], 0, sizeof(vst_t));
			I.dirty = 1;
		}
		I.verified[sy[k]] = 1;
	}
	for (k = 0; k < 2; k++) {
		I.ndb += I.db[k].fd >= 0;
		I.npak += I.pak[k].fd >= 0;
	}
	I.have = I.ndb || I.npak;
	frog_mark("ident open sys=%s db=%d,%d pak=%d,%d cache=%d", frog_systems[sys].id,
		  I.db[0].fd >= 0, I.db[1].fd >= 0, I.pak[0].fd >= 0, I.pak[1].fd >= 0, I.ncache);
}

static uint64_t path_key(const glist_t *l, int i)
{
	char path[FROG_PATH_MAX];

	if (game_path(l, i, path, sizeof(path)))
		return 0;
	return frog_title_hash(path);
}

/* The guess the file name gives, 1 when there is one.  GB and GBC: the
 * database the file type names first. */
static int guess(const glist_t *l, int i, const char *key)
{
	game_t *g = &l->g[i];
	const char *f = game_file(l, i);
	int k, n, first = 0;

	if (I.db[1].fd >= 0 && frog_has_suffix_ci_l(f, I.db[1].sys == FROG_SYS_GBC ? ".gbc" : ".gb"))
		first = 1;
	for (n = 0; n < 2; n++) {
		int idx;

		k = n ^ first;
		idx = I.db[k].fd >= 0 ? frog_tdb_by_loose(&I.db[k], key) : -1;
		if (idx >= 0) {
			g->id = ID_KNOWN;
			g->guess = GUESS_NAME;
			g->name = idx;
			g->db = (uint8_t)k;
			return 1;
		}
	}
	return 0;
}

/* Nothing is known of game i but its file: what is still to do. */
static void pending(const glist_t *l, int i)
{
	game_t *g = &l->g[i];

	g->id = ID_PENDING;
	I.no_pending = 0;
	if (l->sys == FROG_SYS_GBA && !frog_is_zip(game_file(l, i))) {
		g->need |= NEED_CODE;
		I.no_code = 0;
	}
}

#define GBA_CODE_AT 0xAC

int ident_code(glist_t *l, int i)
{
	game_t *g = &l->g[i];
	char path[FROG_PATH_MAX];
	uint8_t code[4];
	int fd, idx = -1;

	if (!(g->need & NEED_CODE))
		return 0;
	g->need &= (uint8_t)~NEED_CODE;
	if (game_path(l, i, path, sizeof(path)))
		return 0;
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return 1;
	(void)posix_fadvise(fd, 0, 0, POSIX_FADV_RANDOM); /* one page, not what follows */
	if (pread(fd, code, sizeof(code), GBA_CODE_AT) == (ssize_t)sizeof(code))
		idx = frog_tdb_by_code(&I.db[0], code);
	close(fd);
	if (idx >= 0) {
		g->id = ID_KNOWN;
		g->guess = GUESS_CODE;
		g->name = idx;
		g->db = 0;
	}
	return 1;
}

/* KNOWN when a CRC of game g is in a database (then 1), else UNKNOWN, or
 * still the guess of its name */
static int resolve_crc(game_t *g)
{
	int k, idx;

	for (k = 0; k < 2; k++) {
		if (I.db[k].fd < 0)
			continue;
		idx = frog_tdb_by_crc(&I.db[k], g->crc);
		if (idx < 0 && g->has_full)
			idx = frog_tdb_by_crc(&I.db[k], g->crc_full);
		if (idx >= 0) {
			g->id = ID_KNOWN;
			g->name = idx;
			g->db = (uint8_t)k;
			g->guess = 0;
			return 1;
		}
	}
	if (g->guess != GUESS_NAME) {
		g->id = ID_UNKNOWN;
		g->guess = 0;
		g->name = -1;
	}
	return 0;
}

/* game g cannot be read: nothing more to do */
static void give_up(game_t *g)
{
	g->need = 0;
	if (!g->guess)
		g->id = ID_UNKNOWN;
}

void ident_quick(glist_t *l, int i)
{
	game_t *g = &l->g[i];
	char key[FROG_PATH_MAX];
	int k, c;

	g->id = ID_UNKNOWN;
	g->need = 0;
	g->name = -1;
	g->pimg = -1;
	g->has_crc = g->has_full = 0;
	g->db = 0;
	g->guess = 0;
	if (!I.have || l->sys != I.sys)
		return;
	frog_rom_key(game_file(l, i), key, sizeof(key));
	for (k = 0; k < 2; k++) {
		int idx = I.db[k].fd >= 0 ? frog_tdb_by_name(&I.db[k], key) : -1;

		if (idx >= 0) {
			g->id = ID_KNOWN;
			g->name = idx;
			g->db = (uint8_t)k;
			return;
		}
	}
	c = cache_find(path_key(l, i));
	if (c >= 0) {
		g->crc = cache[c].crc;
		g->crc_full = cache[c].crc_full;
		g->has_full = (uint8_t)(cache[c].flags & 1u);
		g->has_crc = 1;
		if (!resolve_crc(g))
			(void)guess(l, i, key);
		g->need = NEED_VERIFY;
		return;
	}
	g->need = NEED_HASH;
	if (!guess(l, i, key))
		pending(l, i);
}

void ident_loaded(const glist_t *l)
{
	int i, n = 0;

	if (l->sys != I.sys)
		return;
	for (i = 0; i < l->n; i++) {
		n += l->g[i].guess != 0;
		if (I.hash_held && (l->g[i].need & NEED_HASH) && path_key(l, i) == I.hash_key) {
			I.hash_idx = i;
			I.hash_held = 0;
		}
	}
	if (I.hash_held) /* its file is gone */
		hash_drop();
	frog_mark("ident names sys=%s n=%d guessed=%d", frog_systems[l->sys].id, l->n, n);
}

int ident_pending(const glist_t *l)
{
	int i;

	if (!I.have || l->sys != I.sys)
		return 0;
	if (I.hash_idx >= 0)
		return 1;
	for (i = 0; i < l->n; i++)
		if (l->g[i].need)
			return 1;
	return 0;
}

int ident_final(const glist_t *l, int i)
{
	return l->g[i].id != ID_PENDING;
}

int ident_name(const glist_t *l, int i, char *out, size_t n)
{
	const game_t *g = &l->g[i];

	if (g->id != ID_KNOWN || l->sys != I.sys)
		return -ENOENT;
	return frog_tdb_name(&I.db[g->db], g->name, out, n);
}

int ident_pack_no(const frog_pak_t *pak)
{
	return pak == &I.pak[1];
}

int ident_pack_image(const glist_t *l, int i, const frog_pak_t **pak)
{
	const game_t *g = &l->g[i];
	char name[FROG_PATH_MAX];
	int k, img;

	if (!I.npak || l->sys != I.sys)
		return -1;
	if (g->id == ID_KNOWN && I.pak[g->db].fd >= 0 && ident_name(l, i, name, sizeof(name)) == 0) {
		img = frog_pak_find_name(&I.pak[g->db], frog_title_hash(name));
		if (img >= 0) {
			*pak = &I.pak[g->db];
			return img;
		}
	}
	if (!g->has_crc)
		return -1;
	for (k = 0; k < 2; k++) {
		if (I.pak[k].fd < 0)
			continue;
		img = frog_pak_find_crc(&I.pak[k], g->crc);
		if (img < 0 && g->has_full)
			img = frog_pak_find_crc(&I.pak[k], g->crc_full);
		if (img >= 0) {
			*pak = &I.pak[k];
			return img;
		}
	}
	return -1;
}

/* ---- background work ---- */

/* the next game to look up by its code, the cursor's and those on the screen
 * first; -1: none */
static int pick_code(const glist_t *l, int sel, int top)
{
	int i, n = l->n;

	if (I.no_code)
		return -1;
	if (sel >= 0 && sel < n && (l->g[sel].need & NEED_CODE))
		return sel;
	for (i = top < 0 ? 0 : top; i < top + L_LIST_ROWS && i < n; i++)
		if (l->g[i].need & NEED_CODE)
			return i;
	for (i = 0; i < n; i++)
		if (l->g[i].need & NEED_CODE)
			return i;
	I.no_code = 1;
	return -1;
}

static int pick(const glist_t *l, int sel, int top)
{
	int i, n = l->n, pass;

	if (sel >= 0 && sel < n && l->g[sel].need)
		return sel;
	for (pass = 0; pass < 2; pass++)
		for (i = top; i < top + L_LIST_ROWS && i < n; i++)
			if (i >= 0 && l->g[i].need && (pass || l->g[i].id == ID_PENDING))
				return i;
	for (pass = I.no_pending; pass < 2; pass++) {
		for (i = 0; i < n; i++) {
			int j = (I.scan + i) % n;

			if (l->g[j].need && (pass || l->g[j].id == ID_PENDING)) {
				I.scan = j;
				return j;
			}
		}
		I.no_pending = 1;
	}
	return -1;
}

static void hashed(glist_t *l, int i, uint32_t size, uint32_t mtime)
{
	game_t *g = &l->g[i];
	int was = g->guess ? g->name : -1, was_db = g->db;
	idc_t e;

	e.key = path_key(l, i);
	e.size = size;
	e.mtime = mtime;
	e.crc = g->crc;
	e.crc_full = g->crc_full;
	e.flags = g->has_full ? 1u : 0u;
	if (e.key)
		cache_put(&e);
	(void)resolve_crc(g);
	g->need = 0;
	{
		char key[L_KEY_MAX];

		game_key(l, i, key, sizeof(key));
		frog_mark("ident sys=%s key=\"%s\" crc=%08x full=%08x id=%s", frog_systems[l->sys].id, key,
			  (unsigned)g->crc, (unsigned)g->crc_full,
			  g->id == ID_KNOWN && !g->guess ? "known" : "unknown");
		if (was >= 0)
			frog_mark("ident guess sys=%s key=\"%s\" %s", frog_systems[l->sys].id, key,
				  g->guess ? "kept" :
				  g->name < 0 ? "dropped" :
				  g->name == was && g->db == was_db ? "right" : "corrected");
	}
}

static int needs_inner(int sys, const char *inner, uint32_t usize)
{
	switch (sys) {
	case FROG_SYS_NES:
		return usize % 1024u == 16u;
	case FROG_SYS_SNES:
		return usize % 1024u == 512u;
	case FROG_SYS_SMS:
	case FROG_SYS_GG:
		return usize % 16384u == 512u;
	case FROG_SYS_PCE:
		return usize % 8192u == 512u;
	case FROG_SYS_GENESIS:
		return usize % 16384u == 512u || frog_has_suffix_ci_l(inner, ".smd");
	default:
		return 0;
	}
}

/* frog_zip_stream sink: the ROM's bytes into the frog_title.h hash.  The
 * first chunk is the whole entry or at least 96 KiB, so it carries the
 * header bytes frog_romcrc_init looks at.  Up to 8 MiB are inflated in one
 * go, longer than a tap on a button lasts: the pad is read before every
 * further chunk, and a button held stops the work (ZCRC_BUTTON), so that
 * the main loop sees the press.  The game is hashed from its start again
 * once no button is held. */
#define ZCRC_BUTTON 1
typedef struct {
	frog_romcrc_t *c;
	int sys;
	const char *inner;
	uint32_t usize;
	int started;
} zcrc_t;

static int zcrc_sink(void *ctx, const void *data, size_t len)
{
	zcrc_t *z = ctx;

	if (!z->started) {
		frog_romcrc_init(z->c, z->sys, z->inner, z->usize, data, len < 16 ? len : 16);
		z->started = 1;
	} else if (frog_pad_scan()) {
		return ZCRC_BUTTON;
	}
	frog_romcrc_feed(z->c, data, len);
	return 0;
}

/* 0: game i is done; -1: stopped by a button, still to do */
static int zip_step(glist_t *l, int i, const char *path, const struct stat *st)
{
	game_t *g = &l->g[i];
	int stopped = 0, id = g->id;
	char inner[FROG_PATH_MAX];
	uint32_t usize = 0, crc = 0;
	int r;

#ifdef FROG_HOST
	host_decode_begin();
#endif
	r = frog_zip_stat(path, frog_systems[l->sys].zip_exts, inner, sizeof(inner), &usize, &crc);
	if (r == 0) {
		g->crc = crc;
		g->crc_full = crc;
		g->has_full = 0;
		g->has_crc = 1;
		if (!resolve_crc(g) && needs_inner(l->sys, inner, usize) && usize <= L_IDENT_ZIP_MAX) {
			static frog_romcrc_t zc; /* 16 KiB: not on the stack */
			zcrc_t z = { &zc, l->sys, inner, usize, 0 };

			int zr = frog_zip_stream(path, frog_systems[l->sys].zip_exts, zcrc_sink, &z, NULL,
						 0, NULL);

			stopped = zr == ZCRC_BUTTON;
			if (zr == 0) {
				int hf = 0;

				if (!z.started) /* an empty entry */
					frog_romcrc_init(&zc, l->sys, inner, 0, NULL, 0);
				frog_romcrc_final(&zc, &g->crc, &g->crc_full, &hf);
				g->has_full = (uint8_t)hf;
			}
		}
	}
#ifdef FROG_HOST
	host_decode_end();
#endif
	if (stopped) {
		g->id = id;
		g->has_crc = 0;
		return -1;
	}
	if (r) {
		/* not readable as a zip: unknown, and not retried this session */
		give_up(g);
		return 0;
	}
	hashed(l, i, (uint32_t)st->st_size, (uint32_t)st->st_mtime);
	return 0;
}

/* what a stat or a zip central-directory read is charged, in ROM bytes */
#define COST_STAT 2048u
#define COST_ZIP (16u * 1024u)
#define COST_CODE (4u * 1024u)

static void charge(uint32_t *budget, uint32_t n)
{
	*budget = *budget > n ? *budget - n : 0;
}

int ident_step(glist_t *l, int sel, int top, uint32_t *budget)
{
	uint64_t t0 = frog_now_us();
	int i;
	char path[FROG_PATH_MAX];
	struct stat st;

	if (!I.have || l->sys != I.sys || !l->n)
		return -2;
	if (ident_writing())
		return -1;
	/* the cursor rests on a game nothing is known of: another one's hash
	 * must not keep it waiting */
	if (I.hash_idx >= 0 && I.hash_idx != sel && sel >= 0 && sel < l->n &&
	    l->g[sel].need && l->g[sel].id == ID_PENDING)
		hash_drop();
	/* the codes before any hash: a few bytes give the title and the picture */
	while ((i = pick_code(l, sel, top)) >= 0) {
		if (!*budget || frog_now_us() - t0 > L_IDENT_GUARD_US)
			return -1;
		charge(budget, COST_CODE);
		(void)ident_code(l, i);
		if (l->g[i].id == ID_KNOWN)
			return i;
	}
	for (;;) {
		game_t *g;

		i = I.hash_idx >= 0 ? I.hash_idx : pick(l, sel, top);
		if (i < 0)
			return -2;
		if (!*budget || frog_now_us() - t0 > L_IDENT_GUARD_US)
			return -1;
		g = &l->g[i];
		if (game_path(l, i, path, sizeof(path))) {
			give_up(g);
			continue;
		}
		if (g->need & NEED_VERIFY) {
			/* a cached CRC: still the same file? */
			int c = cache_find(path_key(l, i));

			charge(budget, COST_STAT);
			if (c >= 0 && stat(path, &st) == 0 && (uint32_t)st.st_size == cache[c].size &&
			    (uint32_t)st.st_mtime == cache[c].mtime) {
				g->need = 0;
				continue;
			}
			/* changed (or gone): forget it and identify again */
			cache_del(path_key(l, i));
			g->need = NEED_HASH;
			g->has_crc = 0;
			g->guess = 0;
			g->name = -1;
			{
				char key[FROG_PATH_MAX];

				game_key(l, i, key, sizeof(key));
				if (!guess(l, i, key))
					pending(l, i);
			}
			return i;
		}
		/* NEED_HASH */
		if (I.hash_idx < 0) {
			charge(budget, COST_STAT);
			if (stat(path, &st) < 0 || !S_ISREG(st.st_mode)) {
				give_up(g);
				return i;
			}
			if (frog_is_zip(path)) {
				charge(budget, COST_ZIP);
				return zip_step(l, i, path, &st) ? -1 : i;
			}
			if (frog_romcrc_file_open(&rf, l->sys, path) != 0) {
				give_up(g);
				return i;
			}
			I.hash_idx = i;
			I.hash_key = path_key(l, i);
			I.hash_size = (uint32_t)st.st_size;
			I.hash_mtime = (uint32_t)st.st_mtime;
		}
		while (*budget) {
			size_t want = *budget < sizeof(rbuf) ? *budget : sizeof(rbuf);
			int r = frog_romcrc_file_step(&rf, rbuf, want);

			charge(budget, (uint32_t)want);
			if (r < 0) {
				I.hash_idx = -1;
				give_up(g);
				return i;
			}
			if (r == 0) {
				int hf = 0;

				I.hash_idx = -1;
				frog_romcrc_final(&rf.c, &g->crc, &g->crc_full, &hf);
				g->has_full = (uint8_t)hf;
				g->has_crc = 1;
				hashed(l, i, I.hash_size, I.hash_mtime);
				return i;
			}
			if (frog_now_us() - t0 > L_IDENT_GUARD_US)
				break;
		}
		return -1;
	}
}

int ident_dirty(void)
{
	return I.dirty;
}

static int cmp_u64(const void *a, const void *b)
{
	uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;

	return x < y ? -1 : x > y;
}

int ident_flush(const glist_t *l)
{
	char path[FROG_PATH_MAX];
	frog_ab_id_t id;
	size_t len, cap;
	int i, n = 0, nk = 0, r;

	if (ident_writing() || !I.dirty || l->sys != I.sys || I.sys < 0)
		return 0;
	/* keep only the ROMs of this list (renamed or removed ones go) */
	for (i = 0; i < l->n && nk < L_MAX_GAMES; i++)
		keys_tmp[nk++] = path_key(l, i);
	qsort(keys_tmp, (size_t)nk, sizeof(keys_tmp[0]), cmp_u64);
	for (i = 0; i < I.ncache; i++) {
		uint8_t *p = cbuf + IDC_HDR + (size_t)n * IDC_ENT;

		if (!bsearch(&cache[i].key, keys_tmp, (size_t)nk, sizeof(keys_tmp[0]), cmp_u64))
			continue;
		cache[n] = cache[i];
		frog_put_le32_l(p, (uint32_t)cache[i].key);
		frog_put_le32_l(p + 4, (uint32_t)(cache[i].key >> 32));
		frog_put_le32_l(p + 8, cache[i].size);
		frog_put_le32_l(p + 12, cache[i].mtime);
		frog_put_le32_l(p + 16, cache[i].crc);
		frog_put_le32_l(p + 20, cache[i].crc_full);
		frog_put_le32_l(p + 24, cache[i].flags);
		n++;
	}
	I.ncache = n;
	frog_put_le32_l(cbuf, IDC_MAGIC);
	frog_put_le32_l(cbuf + 4, (uint32_t)n);
	len = IDC_HDR + (size_t)n * IDC_ENT;
	frog_put_le32_l(cbuf + len, IDC_VST_MAGIC);
	for (i = 0; i < 4; i++) {
		frog_put_le32_l(cbuf + len + 4 + 12 * i, vst_now[i].size);
		frog_put_le32_l(cbuf + len + 8 + 12 * i, vst_now[i].mtime);
		frog_put_le32_l(cbuf + len + 12 + 12 * i, vst_now[i].build);
	}
	len += IDC_VST_LEN;
	cap = (len + 16383u) & ~(size_t)16383u;
	memset(&id, 0, sizeof(id));
	id.kind = FROG_AB_KIND_IDS;
	id.system = (uint32_t)I.sys;
	memcpy(id.core, "launcher", 9);
	snprintf(id.name, sizeof(id.name), "ids %s", frog_systems[I.sys].id);
	cache_path(I.sys, path, sizeof(path));
	frog_mark("idcache write begin sys=%s n=%d", frog_systems[I.sys].id, n);
	W.sys = I.sys;
	W.n = n;
	W.folder = access(FROG_IDCACHE_DIR, F_OK) != 0;
#ifdef FROG_HOST
	W.t0 = host_now();
#endif
	I.dirty = 0;
	r = frog_ab_write_async(path, &id, cbuf, len, cap);
	if (r || frog_ab_async_how() == FROG_AB_HOW_SYNC) /* no child: it is done */
		return written(r) ? r : 1;
	W.on = 1;
	return 1;
}
