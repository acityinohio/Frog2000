/* SPDX-License-Identifier: MIT
 *
 * frog_title.c: ROM CRC rules, the title database and art pack readers,
 * display titles (frog_title.h; formats in tools/artpack/README.md).
 *
 * The readers never trust the files: every offset and count is checked
 * against the file size before it is used, the database body and the pack
 * index carry CRC-32s (checked when asked to verify) and every art image
 * carries its own CRC-32, checked before it is decoded.  A failed check
 * reads as "no title" / "no art", never as wrong data on the screen.
 */
#define _GNU_SOURCE
#include "frog_title.h"
#include "frog_ab.h"
#include "frog_priv.h"
#include "frog_stb.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TDB_MAGIC "FROGTDB1"
#define PAK_MAGIC "FROGPAK1"
#define HDR_LEN 64u
#define PAK_CODEC_PAL8 1u
/* decoder buffers: a compressed image (the 144x192 ones of the shipped
 * packs are 2-24 KiB; artpack.py refuses more than 64 KiB) and the
 * palette indexes of one image (at most 48 KiB pixels) */
#define PAK_MAX_BLOB (64u * 1024u)
#define PAK_MAX_PIXELS (48u * 1024u)

uint64_t frog_title_hash(const char *s)
{
	uint64_t h = 0xcbf29ce484222325ull;
	const unsigned char *p = (const unsigned char *)s;

	for (; *p; p++) {
		unsigned c = *p;

		if (c >= 'A' && c <= 'Z')
			c += 32;
		h ^= c;
		h *= 0x100000001b3ull;
	}
	return h;
}

/* ---- CRC rules ---- */

static int has_ext(const char *name, const char *ext)
{
	return name && frog_has_suffix_ci(name, ext);
}

void frog_romcrc_init(frog_romcrc_t *s, int sys, const char *name, uint64_t size,
		      const uint8_t *head, size_t head_len)
{
	s->mode = FROG_CRC_PLAIN;
	s->skip = 0;
	s->pos = 0;
	s->plain = 0;
	s->full = 0;
	s->blk_fill = 0;
	switch (sys) {
	case FROG_SYS_NES:
		if (size > 16 && head_len >= 4 && memcmp(head, "NES\x1a", 4) == 0) {
			s->mode = FROG_CRC_SKIP;
			s->skip = 16;
		}
		break;
	case FROG_SYS_SNES:
		if (size > 512 && size % 1024 == 512) {
			s->mode = FROG_CRC_SKIP;
			s->skip = 512;
		}
		break;
	case FROG_SYS_GENESIS:
		if (size > 512 && size % 16384 == 512 &&
		    (has_ext(name, ".smd") || (head_len >= 10 && head[8] == 0xaa && head[9] == 0xbb))) {
			s->mode = FROG_CRC_SMD;
			s->skip = 512;
		}
		break;
	case FROG_SYS_SMS:
	case FROG_SYS_GG:
		if (size > 512 && size % 16384 == 512) {
			s->mode = FROG_CRC_SKIP;
			s->skip = 512;
		}
		break;
	case FROG_SYS_PCE:
		if (size > 512 && size % 8192 == 512) {
			s->mode = FROG_CRC_SKIP;
			s->skip = 512;
		}
		break;
	default:
		break;
	}
}

static void smd_block(frog_romcrc_t *s)
{
	uint8_t out[1024];
	uint32_t i, o;

	/* even bytes from the second half, odd bytes from the first */
	for (i = 0; i < s->blk_fill / 2; i += 512) {
		uint32_t n = s->blk_fill / 2 - i < 512 ? s->blk_fill / 2 - i : 512;

		for (o = 0; o < n; o++) {
			out[2 * o] = s->blk[8192 + i + o];
			out[2 * o + 1] = s->blk[i + o];
		}
		s->plain = frog_crc32(s->plain, out, 2 * n);
	}
	s->blk_fill = 0;
}

void frog_romcrc_feed(frog_romcrc_t *s, const void *data, size_t len)
{
	const uint8_t *p = data;

	if (s->mode == FROG_CRC_PLAIN) { /* full is the same */
		s->plain = frog_crc32(s->plain, p, len);
		s->pos += len;
		return;
	}
	s->full = frog_crc32(s->full, p, len);
	if (s->pos < s->skip) {
		uint64_t n = s->skip - s->pos;

		if (n > len)
			n = len;
		p += n;
		len -= (size_t)n;
		s->pos += n;
	}
	s->pos += len;
	if (s->mode == FROG_CRC_SKIP) {
		s->plain = frog_crc32(s->plain, p, len);
		return;
	}
	while (len) {
		size_t n = sizeof(s->blk) - s->blk_fill;

		if (n > len)
			n = len;
		memcpy(s->blk + s->blk_fill, p, n);
		s->blk_fill += (uint32_t)n;
		p += n;
		len -= n;
		if (s->blk_fill == sizeof(s->blk))
			smd_block(s);
	}
}

void frog_romcrc_final(frog_romcrc_t *s, uint32_t *plain, uint32_t *full, int *has_full)
{
	if (s->mode == FROG_CRC_SMD && s->blk_fill) {
		/* a partial last block (never in a well-formed file): hash it
		 * as it is, so the result stays deterministic */
		s->plain = frog_crc32(s->plain, s->blk, s->blk_fill);
		s->blk_fill = 0;
	}
	if (plain)
		*plain = s->plain;
	if (full)
		*full = s->mode == FROG_CRC_PLAIN ? s->plain : s->full;
	if (has_full)
		*has_full = s->mode != FROG_CRC_PLAIN;
}

void frog_romcrc_mem(int sys, const char *name, const void *data, size_t size, uint32_t *plain,
		     uint32_t *full, int *has_full)
{
	static frog_romcrc_t s; /* 16 KiB: not on the stack */

	frog_romcrc_init(&s, sys, name, size, data, size < 16 ? size : 16);
	frog_romcrc_feed(&s, data, size);
	frog_romcrc_final(&s, plain, full, has_full);
}

/* The card reads this much ahead while the caller does something else (a
 * frame of a card of 2 MiB/s is 35 KiB).  Instead of the kernel's own
 * window of 128 KiB: a picture asked for in between waits behind it. */
#define ROMCRC_AHEAD (64u * 1024u)

int frog_romcrc_file_open(frog_romcrc_file_t *f, int sys, const char *path)
{
	struct stat st;
	uint8_t head[16];
	size_t hl;
	int r;

	f->fd = open(path, O_RDONLY | O_CLOEXEC);
	if (f->fd < 0)
		return -errno;
	if (fstat(f->fd, &st) < 0 || !S_ISREG(st.st_mode)) {
		r = errno ? -errno : -EINVAL;
		close(f->fd);
		f->fd = -1;
		return r;
	}
	f->size = (uint64_t)st.st_size;
	f->pos = 0;
	f->ahead = 0;
	(void)posix_fadvise(f->fd, 0, 0, POSIX_FADV_RANDOM);
	hl = f->size < sizeof(head) ? (size_t)f->size : sizeof(head);
	r = frog_pread_full(f->fd, head, hl, 0);
	if (r) {
		close(f->fd);
		f->fd = -1;
		return r;
	}
	frog_romcrc_init(&f->c, sys, path, f->size, head, hl);
	return 0;
}

int frog_romcrc_file_step(frog_romcrc_file_t *f, void *buf, size_t buf_len)
{
	size_t n;
	int r;

	if (f->fd < 0)
		return -EBADF;
	n = f->size - f->pos < buf_len ? (size_t)(f->size - f->pos) : buf_len;
	if (n) {
		r = frog_pread_full(f->fd, buf, n, (off_t)f->pos);
		if (r) {
			frog_romcrc_file_close(f);
			return r;
		}
		f->pos += n;
		if (f->ahead < f->pos)
			f->ahead = f->pos;
		while (f->ahead < f->size && f->ahead < f->pos + ROMCRC_AHEAD) {
			(void)posix_fadvise(f->fd, (off_t)f->ahead, ROMCRC_AHEAD / 2, POSIX_FADV_WILLNEED);
			f->ahead += ROMCRC_AHEAD / 2;
		}
		frog_romcrc_feed(&f->c, buf, n);
	}
	if (f->pos < f->size)
		return 1;
	frog_romcrc_file_close(f);
	return 0;
}

void frog_romcrc_file_close(frog_romcrc_file_t *f)
{
	if (f->fd >= 0)
		close(f->fd);
	f->fd = -1;
}

/* ---- shared file helpers ---- */

static void (*between)(void);

void frog_title_between(void (*fn)(void))
{
	between = fn;
}

/* len bytes at off into to, in pieces: the caller of frog_title_between() has
 * something to do that cannot wait for all of them.  The file is read without the
 * kernel's own read-ahead (open_ro), which would make the first piece wait for
 * 128 KiB; the next piece is asked for here instead, so the card is not idle. */
#define PIECE 16384u
static int read_pieces(int fd, void *to, size_t len, uint64_t off)
{
	uint8_t *p = to;

	while (len) {
		size_t n = len < PIECE ? len : PIECE;
		int r;

		(void)posix_fadvise(fd, (off_t)off, (off_t)(2 * PIECE), POSIX_FADV_WILLNEED);
		r = frog_pread_full(fd, p, n, (off_t)off);
		if (r)
			return r;
		if (between)
			between();
		p += n;
		off += n;
		len -= n;
	}
	return 0;
}

/* CRC-32 of len bytes at off, continuing *crc (start with 0). */
static int file_crc(int fd, uint64_t off, uint64_t len, uint32_t *crc)
{
	uint8_t buf[4096];
	uint32_t c = *crc;
	unsigned k;
	int r;

	for (k = 0; len; k++) {
		size_t n = len < sizeof(buf) ? (size_t)len : sizeof(buf);

		if (k % (PIECE / sizeof(buf)) == 0)
			(void)posix_fadvise(fd, (off_t)off, (off_t)(2 * PIECE), POSIX_FADV_WILLNEED);
		r = frog_pread_full(fd, buf, n, (off_t)off);
		if (r)
			return r;
		if (between)
			between();
		c = frog_crc32(c, buf, n);
		off += n;
		len -= n;
	}
	*crc = c;
	return 0;
}

static int open_ro(const char *path, uint64_t *size)
{
	struct stat st;
	int fd = open(path, O_RDONLY | O_CLOEXEC);

	if (fd < 0)
		return -errno;
	if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode)) {
		close(fd);
		return -EBADMSG;
	}
	*size = (uint64_t)st.st_size;
	(void)posix_fadvise(fd, 0, 0, POSIX_FADV_RANDOM); /* until it is open: read_pieces() */
	return fd;
}

/* ---- title database ---- */

/* The loose match's table, behind the last name inside the string area (so
 * readers that do not know it see a database as before): entries, then
 * u32 offset of the entries in the string area, u32 count, u32 version 1,
 * "FTDL" at the very end of the file.  Without it, or when it does not fit
 * into the arena, there is no loose match. */
static void load_loose(frog_tdb_t *db, uint8_t *to, size_t room)
{
	uint8_t f[16];
	uint32_t pos, n;

	if (db->strs_len < sizeof(f) ||
	    frog_pread_full(db->fd, f, sizeof(f), (off_t)db->off_strs + db->strs_len - 16) != 0 ||
	    memcmp(f + 12, "FTDL", 4) != 0 || frog_get_le32(f + 8) != 1)
		return;
	pos = frog_get_le32(f);
	n = frog_get_le32(f + 4);
	if (n > (1u << 24) || (uint64_t)pos + 8u * (uint64_t)n + sizeof(f) != db->strs_len ||
	    8u * (size_t)n > room)
		return;
	if (read_pieces(db->fd, to, 8u * (size_t)n, (uint64_t)db->off_strs + pos) != 0)
		return;
	db->loose = (const uint32_t *)to;
	db->n_loose = n;
}

int frog_tdb_open(frog_tdb_t *db, const char *path, void *arena, size_t arena_len, int verify)
{
	uint8_t h[HDR_LEN];
	uint64_t size;
	uint32_t off_crc, off_keys, file_size, body_crc;
	size_t crc_bytes, key_bytes;
	int fd, r;

	memset(db, 0, sizeof(*db));
	db->fd = -1;
	fd = open_ro(path, &size);
	if (fd < 0)
		return fd;
	r = -EBADMSG;
	if (size < HDR_LEN || frog_pread_full(fd, h, HDR_LEN, 0) != 0)
		goto fail;
	if (memcmp(h, TDB_MAGIC, 8) != 0 || frog_get_le32(h + 8) != 1 ||
	    frog_get_le32(h + 60) != frog_crc32(0, h, 60))
		goto fail;
	db->sys = frog_get_le32(h + 12);
	db->build_id = frog_get_le32(h + 16);
	db->n_names = frog_get_le32(h + 20);
	db->n_crc = frog_get_le32(h + 24);
	db->n_keys = frog_get_le32(h + 28);
	off_crc = frog_get_le32(h + 32);
	off_keys = frog_get_le32(h + 36);
	db->off_names = frog_get_le32(h + 40);
	db->off_strs = frog_get_le32(h + 44);
	db->strs_len = frog_get_le32(h + 48);
	file_size = frog_get_le32(h + 52);
	body_crc = frog_get_le32(h + 56);
	db->body_crc = body_crc;
	/* the layout is fixed: tables back to back after the header */
	if (file_size != size || off_crc != HDR_LEN || db->n_crc > (1u << 24) ||
	    db->n_keys > (1u << 24) || db->n_names > (1u << 24) ||
	    off_keys != off_crc + 8u * db->n_crc || db->off_names != off_keys + 12u * db->n_keys ||
	    db->off_strs != db->off_names + 4u * db->n_names ||
	    (uint64_t)db->off_strs + db->strs_len != size)
		goto fail;
	crc_bytes = 8u * (size_t)db->n_crc;
	key_bytes = 12u * (size_t)db->n_keys;
	r = -E2BIG;
	if (crc_bytes + key_bytes > arena_len || ((uintptr_t)arena & 3u))
		goto fail;
	r = read_pieces(fd, arena, crc_bytes + key_bytes, off_crc);
	if (r)
		goto fail;
	if (verify) {
		/* the body is the two tables (just read) and then the names and
		 * strings: each byte is read from the card once */
		uint32_t c = frog_crc32(0, arena, crc_bytes + key_bytes);

		r = file_crc(fd, db->off_names, size - db->off_names, &c);
		if (r)
			goto fail;
		r = -EBADMSG;
		if (c != body_crc)
			goto fail;
	}
	db->crc = arena;
	db->keys = (const uint32_t *)((uint8_t *)arena + crc_bytes);
	db->fd = fd;
	load_loose(db, (uint8_t *)arena + crc_bytes + key_bytes, arena_len - crc_bytes - key_bytes);
	(void)posix_fadvise(fd, 0, 0, POSIX_FADV_NORMAL);
	return 0;
fail:
	close(fd);
	memset(db, 0, sizeof(*db));
	db->fd = -1;
	return r;
}

void frog_tdb_close(frog_tdb_t *db)
{
	if (db->fd >= 0)
		close(db->fd);
	memset(db, 0, sizeof(*db));
	db->fd = -1;
}

/* The tables are little endian on disk and in the arena; the device and
 * the host test machines are little endian too (frog_get_le32 keeps the
 * code correct elsewhere). */
static uint32_t tbl(const uint32_t *t, size_t i)
{
	return frog_get_le32((const uint8_t *)(t + i));
}

int frog_tdb_by_crc(const frog_tdb_t *db, uint32_t crc)
{
	size_t lo = 0, hi;

	if (db->fd < 0)
		return -1;
	hi = db->n_crc;
	while (lo < hi) {
		size_t mid = lo + (hi - lo) / 2;

		if (tbl(db->crc, 2 * mid) < crc)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (lo < db->n_crc && tbl(db->crc, 2 * lo) == crc) {
		uint32_t idx = tbl(db->crc, 2 * lo + 1);

		return idx < db->n_names ? (int)idx : -1;
	}
	return -1;
}

int frog_tdb_by_name(const frog_tdb_t *db, const char *name)
{
	uint64_t want = frog_title_hash(name);
	size_t lo = 0, hi;

	if (db->fd < 0 || !name[0])
		return -1;
	hi = db->n_keys;
	while (lo < hi) {
		size_t mid = lo + (hi - lo) / 2;
		uint64_t k = (uint64_t)tbl(db->keys, 3 * mid) | (uint64_t)tbl(db->keys, 3 * mid + 1) << 32;

		if (k < want)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (lo < db->n_keys &&
	    ((uint64_t)tbl(db->keys, 3 * lo) | (uint64_t)tbl(db->keys, 3 * lo + 1) << 32) == want) {
		uint32_t idx = tbl(db->keys, 3 * lo + 2);

		return idx < db->n_names ? (int)idx : -1;
	}
	return -1;
}

/* ---- the loose match (tools/artpack/artpack.py loose_title(): the same) ---- */

/* U+00C0..U+017F without their accents; '*': not a letter; upper case
 * letters here are two: S = ss, A = ae, O = oe, T = th */
static const char fold_tab[] = "aaaaaaAceeeeiiiidnooooo*ouuuuyTSaaaaaaAceeeeiiiidnooooo*ouuuuyTy"
			       "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkk"
			       "llllllllllnnnnnnnnnooooooOOrrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
_Static_assert(sizeof(fold_tab) == 0x180 - 0xc0 + 1, "fold_tab: U+00C0..U+017F");

static int loose_word(unsigned char c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '+' || c >= 0x80;
}

/* name in lower case without accents and tags; returns its length */
static size_t loose_fold(const char *name, char *out, size_t n)
{
	const unsigned char *p = (const unsigned char *)name;
	size_t k = 0;

	while (*p && k + 3 < n) {
		unsigned c = *p;

		if (c == '(' || c == '[') {
			const char *e = strchr((const char *)p + 1, c == '(' ? ')' : ']');

			if (e) {
				out[k++] = ' ';
				p = (const unsigned char *)e + 1;
				continue;
			}
		}
		if (c >= 'A' && c <= 'Z') {
			out[k++] = (char)(c + 32);
		} else if (c >= 0xc3 && c <= 0xc5 && (p[1] & 0xc0) == 0x80) {
			char f = fold_tab[((c & 0x1fu) << 6 | (p[1] & 0x3fu)) - 0xc0];

			p++;
			if (f >= 'a')
				out[k++] = f;
			else if (f == '*')
				out[k++] = ' ';
			else {
				out[k++] = f == 'S' ? 's' : f == 'A' ? 'a' : f == 'O' ? 'o' : 't';
				out[k++] = f == 'S' ? 's' : f == 'T' ? 'h' : 'e';
			}
		} else if ((c == 0xcc || c == 0xcd) && (p[1] & 0xc0) == 0x80) {
			p++; /* a combining accent (U+0300..U+036F and a few after) */
		} else if (c == 0xe2 && p[1] == 0x80 && p[2] >= 0x90 && p[2] <= 0x9f) {
			/* typographic dashes and quotes */
			out[k++] = p[2] == 0x98 || p[2] == 0x99 ? '\'' : ' ';
			p += 2;
		} else {
			out[k++] = c == '`' ? '\'' : (char)c;
		}
		p++;
	}
	out[k] = 0;
	return k;
}

/* the region a tag word names (artpack.py LOOSE_REGIONS), 0: none */
static char loose_region(const char *s, size_t n)
{
	static const struct {
		const char *w;
		char r;
	} t[] = { { "usa", 'u' }, { "us", 'u' }, { "u", 'u' }, { "europe", 'e' }, { "eu", 'e' },
		  { "e", 'e' }, { "japan", 'j' }, { "jp", 'j' }, { "j", 'j' }, { "world", 'w' },
		  { "w", 'w' }, { "france", 'f' }, { "fr", 'f' }, { "f", 'f' }, { "germany", 'g' },
		  { "de", 'g' }, { "g", 'g' }, { "spain", 's' }, { "es", 's' }, { "s", 's' },
		  { "italy", 'i' }, { "it", 'i' }, { "i", 'i' }, { "korea", 'k' }, { "kr", 'k' },
		  { "k", 'k' }, { "brazil", 'b' }, { "br", 'b' }, { "australia", 'a' }, { "au", 'a' },
		  { "china", 'c' }, { "cn", 'c' }, { "taiwan", 't' }, { "tw", 't' } };
	size_t i;

	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++)
		if (strlen(t[i].w) == n && strncasecmp(s, t[i].w, n) == 0)
			return t[i].r;
	return 0;
}

/* The regions named in the first tag that names any: "(USA, Europe)", "(U)",
 * "(JUE)", "(US-EU)".  Returns -1 when a tag calls the file a hack. */
static int loose_tags(const char *stem, char *out, size_t n)
{
	const char *t;
	size_t tl, k = 0, i, j;
	int m;

	for (m = 0; frog_title_tag(stem, m, &t, &tl); m++) {
		size_t k0 = k;

		for (i = 1; i + 3 < tl; i++)
			if (strncasecmp(t + i, "hack", 4) == 0)
				return -1;
		if (k || t[0] != '(')
			continue;
		for (i = 1; i < tl - 1; i = j + 1) {
			char r;

			for (j = i; j < tl - 1 && t[j] != ',' && t[j] != '-'; j++)
				;
			while (i < j && t[i] == ' ')
				i++;
			r = loose_region(t + i, j - i);
			if (!r) { /* every part must be a region: "(En,Fr,De)" is none */
				k = k0;
				break;
			}
			if (k + 1 < n)
				out[k++] = r;
		}
		if (k == k0 && tl >= 4 && tl <= 5) { /* "(JU)", "(UE)", "(JUE)" */
			for (i = 1; i < tl - 1 && strchr("JUE", t[i]) && k + 1 < n; i++)
				out[k++] = (char)(t[i] + 32);
			if (i < tl - 1)
				k = k0;
		}
	}
	if (n)
		out[k] = 0;
	return 0;
}

void frog_title_loose(const char *stem, char *key, size_t n, char *regions, size_t rn)
{
	static const char *const roman[] = { "ii", "2", "iii", "3", "iv", "4", "v", "5", "vi", "6",
					     "vii", "7", "viii", "8", "ix", "9", "xi", "11", "xii", "12",
					     "xiii", "13", "xiv", "14", "xv", "15", "brothers", "bros",
					     "versus", "vs", NULL };
	char s[FROG_PATH_MAX], tok[FROG_PATH_MAX];
	size_t len = loose_fold(stem, s, sizeof(s)), i, k = 0, tl = 0;
	int comma = 0;

	if (regions && rn)
		(void)loose_tags(stem, regions, rn);
	if (!n)
		return;
	/* " v1.1" at the end */
	for (i = len; i && s[i - 1] == ' '; i--)
		;
	if (i && s[i - 1] >= 'a' && s[i - 1] <= 'z')
		i--;
	{
		size_t e = i;

		while (i && ((s[i - 1] >= '0' && s[i - 1] <= '9') || s[i - 1] == '.'))
			i--;
		if (e > i && i >= 2 && s[i - 1] == 'v' && s[i - 2] == ' ' && s[i] != '.') {
			const char *dot = memchr(s + i, '.', e - i);

			if (dot && dot + 1 < s + e && dot[1] != '.') {
				len = i - 1;
				s[len] = 0;
			}
		}
	}
	for (i = 0; i <= len; i++) {
		unsigned char c = (unsigned char)s[i];
		const char *w = tok;
		size_t wl, j;

		if (i < len && loose_word(c)) {
			tok[tl++] = (char)c;
			continue;
		}
		if (c == '\'' && !(s[i + 1] == 'n' && !loose_word((unsigned char)s[i + 2])) &&
		    !(tl == 1 && tok[0] == 'n'))
			continue;
		tok[tl] = 0;
		wl = tl;
		tl = 0;
		if (wl) {
			int drop = !strcmp(tok, "the") || !strcmp(tok, "and") || !strcmp(tok, "n") ||
				   (!k && !strcmp(tok, "disneys"));

			if (!drop && (!strcmp(tok, "a") || !strcmp(tok, "an"))) {
				/* at the start (unless it is all), or after a comma */
				for (j = i; j < len && !loose_word((unsigned char)s[j]) && s[j] != ','; j++)
					;
				drop = comma || (!k && j < len);
			}
			comma = 0;
			for (j = 0; !drop && roman[j]; j += 2)
				if (!strcmp(tok, roman[j])) {
					w = roman[j + 1];
					wl = strlen(w);
					break;
				}
			if (!drop) {
				if (wl > n - 1 - k)
					wl = n - 1 - k;
				memcpy(key + k, w, wl);
				k += wl;
			}
		}
		if (c == ',')
			comma = 1;
	}
	key[k] = 0;
}

static int loose_find(const frog_tdb_t *db, const char *key, char region)
{
	char k[FROG_PATH_MAX + 2];
	size_t lo = 0, hi = db->n_loose, n = strlen(key);
	uint64_t h64;
	uint32_t h;

	memcpy(k, key, n);
	if (region) {
		k[n++] = 1;
		k[n++] = region;
	}
	k[n] = 0;
	h64 = frog_title_hash(k);
	h = (uint32_t)(h64 ^ h64 >> 32);
	while (lo < hi) {
		size_t mid = lo + (hi - lo) / 2;

		if (tbl(db->loose, 2 * mid) < h)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (lo < db->n_loose && tbl(db->loose, 2 * lo) == h) {
		uint32_t idx = tbl(db->loose, 2 * lo + 1);

		return idx < db->n_names ? (int)idx : -1;
	}
	return -1;
}

/* the name behind a list number ("012 ", "3. ", "07 - "), NULL: none */
static const char *loose_number(const char *s)
{
	const char *p = s;
	size_t d;

	while (*p >= '0' && *p <= '9')
		p++;
	d = (size_t)(p - s);
	if (!d || d > 4)
		return NULL;
	if (*p == '.' || *p == '-' || *p == '_' || strncmp(p, " - ", 3) == 0)
		p += *p == ' ' ? 3 : 1;
	else if (*p != ' ' || (d < 3 && s[0] != '0'))
		return NULL;
	while (*p == ' ')
		p++;
	return *p ? p : NULL;
}

/* the release of a key, in the first of the regions that has its own */
static int loose_release(const frog_tdb_t *db, const char *key, const char *reg)
{
	int idx;

	for (; *reg; reg++) {
		idx = loose_find(db, key, *reg);
		if (idx >= 0)
			return idx;
	}
	return loose_find(db, key, 0);
}

/* "X - Z" is no title: the game that starts with X, when it is the only one
 * and Z the beginning of its subtitle (a name cut off at some length).  Any
 * other Z may be another game of the series. */
static int loose_start(const frog_tdb_t *db, const char *stem, const char *key, const char *reg)
{
	char x[FROG_PATH_MAX], k[FROG_PATH_MAX];
	size_t e = strlen(stem);
	int idx;

	if (e >= sizeof(x))
		return -1;
	memcpy(x, stem, e + 1);
	while (e--) {
		if (strncmp(x + e, " - ", 3) != 0)
			continue;
		x[e] = 0;
		frog_title_loose(x, k, sizeof(k), NULL, 0);
		idx = strlen(k) >= 3 ? loose_release(db, k, reg) : -1;
		if (idx < 0)
			continue;
		if (loose_find(db, k, '-') >= 0 || frog_tdb_name(db, idx, x, sizeof(x)) != 0)
			return -1;
		frog_title_loose(x, k, sizeof(k), NULL, 0);
		return strncmp(k, key, strlen(key)) == 0 ? idx : -1;
	}
	return -1;
}

int frog_tdb_by_loose(const frog_tdb_t *db, const char *stem)
{
	char key[FROG_PATH_MAX], reg[8];
	int pass, idx;

	if (db->fd < 0 || !db->n_loose || loose_tags(stem, reg, sizeof(reg)) < 0)
		return -1;
	for (pass = 0; pass < 2 && stem; pass++, stem = loose_number(stem)) {
		frog_title_loose(stem, key, sizeof(key), NULL, 0);
		if (!key[0])
			continue;
		idx = loose_release(db, key, reg);
		if (idx < 0)
			idx = loose_start(db, stem, key, reg);
		if (idx >= 0)
			return idx;
	}
	return -1;
}

int frog_tdb_by_code(const frog_tdb_t *db, const uint8_t *code)
{
	char k[5];
	int i;

	if (db->fd < 0)
		return -1;
	for (i = 0; i < 4; i++) {
		if (!(code[i] >= 'A' && code[i] <= 'Z') && !(code[i] >= '0' && code[i] <= '9'))
			return -1;
		k[i] = (char)code[i];
	}
	k[4] = 0;
	return loose_find(db, k, '#');
}

int frog_tdb_name(const frog_tdb_t *db, int idx, char *out, size_t n)
{
	uint8_t b[4];
	uint32_t off;
	size_t want, got;
	int r;

	if (!n)
		return -EINVAL;
	out[0] = 0;
	if (db->fd < 0 || idx < 0 || (uint32_t)idx >= db->n_names)
		return -EINVAL;
	r = frog_pread_full(db->fd, b, 4, (off_t)db->off_names + 4 * (off_t)idx);
	if (r)
		return r;
	off = frog_get_le32(b);
	if (off >= db->strs_len)
		return -EBADMSG;
	want = db->strs_len - off < n ? db->strs_len - off : n;
	r = frog_pread_full(db->fd, out, want, (off_t)db->off_strs + off);
	if (r) {
		out[0] = 0;
		return r;
	}
	got = strnlen(out, want);
	if (got == want) {
		/* no NUL inside the buffer: too long (or corrupt) */
		out[0] = 0;
		return got == n ? -ENAMETOOLONG : -EBADMSG;
	}
	return 0;
}

/* ---- art pack ---- */

int frog_pak_open(frog_pak_t *p, const char *path, int verify)
{
	uint8_t h[HDR_LEN];
	uint64_t size, idx_end;
	int fd, r;

	memset(p, 0, sizeof(*p));
	p->fd = -1;
	fd = open_ro(path, &size);
	if (fd < 0)
		return fd;
	r = -EBADMSG;
	if (size < HDR_LEN || frog_pread_full(fd, h, HDR_LEN, 0) != 0)
		goto fail;
	if (memcmp(h, PAK_MAGIC, 8) != 0 || frog_get_le32(h + 8) != 1 ||
	    frog_get_le32(h + 60) != frog_crc32(0, h, 60))
		goto fail;
	p->sys = frog_get_le32(h + 12);
	p->slot_w = frog_get_le16(h + 16);
	p->slot_h = frog_get_le16(h + 18);
	p->build_id = frog_get_le32(h + 44);
	p->idx_crc = frog_get_le32(h + 56);
	p->n_img = frog_get_le32(h + 20);
	p->n_name = frog_get_le32(h + 24);
	p->n_crc = frog_get_le32(h + 28);
	p->off_img = frog_get_le32(h + 32);
	p->off_name = frog_get_le32(h + 36);
	p->off_crc = frog_get_le32(h + 40);
	if (p->n_img > (1u << 24) || p->n_name > (1u << 24) || p->n_crc > (1u << 24) ||
	    p->off_img != HDR_LEN || p->off_name != p->off_img + 12u * p->n_img ||
	    p->off_crc != p->off_name + 12u * p->n_name)
		goto fail;
	idx_end = (uint64_t)p->off_crc + 8u * p->n_crc;
	if (idx_end > size)
		goto fail;
	if (verify) {
		uint32_t c = 0;

		r = file_crc(fd, p->off_img, idx_end - p->off_img, &c);
		if (r)
			goto fail;
		r = -EBADMSG;
		if (c != frog_get_le32(h + 56))
			goto fail;
	}
	(void)posix_fadvise(fd, 0, 0, POSIX_FADV_NORMAL);
	p->size = size;
	p->fd = fd;
	return 0;
fail:
	close(fd);
	memset(p, 0, sizeof(*p));
	p->fd = -1;
	return r;
}

void frog_pak_close(frog_pak_t *p)
{
	if (p->fd >= 0)
		close(p->fd);
	memset(p, 0, sizeof(*p));
	p->fd = -1;
}

/* Binary search of a table on disk: n entries of esz bytes at off whose
 * key is the u32 (klen 4) or u64 (klen 8) at the start; returns the u32
 * value at vpos of the first entry with that key, or -1. */
static int disk_search(int fd, uint32_t off, uint32_t n, unsigned esz, unsigned klen,
		       unsigned vpos, uint64_t want, uint32_t limit)
{
	uint8_t e[12];
	uint32_t lo = 0, hi = n, v;

	if (fd < 0)
		return -1;
	while (lo < hi) {
		uint32_t mid = lo + (hi - lo) / 2;
		uint64_t k;

		if (frog_pread_full(fd, e, esz, (off_t)off + (off_t)mid * esz))
			return -1;
		k = klen == 8 ? frog_get_le64(e) : frog_get_le32(e);
		if (k < want)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (lo >= n || frog_pread_full(fd, e, esz, (off_t)off + (off_t)lo * esz))
		return -1;
	if ((klen == 8 ? frog_get_le64(e) : frog_get_le32(e)) != want)
		return -1;
	v = frog_get_le32(e + vpos);
	return v < limit ? (int)v : -1;
}

int frog_pak_find_name(const frog_pak_t *p, uint64_t hash)
{
	return disk_search(p->fd, p->off_name, p->n_name, 12, 8, 8, hash, p->n_img);
}

int frog_pak_find_crc(const frog_pak_t *p, uint32_t crc)
{
	return disk_search(p->fd, p->off_crc, p->n_crc, 8, 4, 4, crc, p->n_img);
}

int frog_pak_decode(const frog_pak_t *p, int img, uint16_t *out, int box_w, int box_h,
		    uint16_t bg)
{
	static uint8_t blob[PAK_MAX_BLOB];
	static uint8_t idx[PAK_MAX_PIXELS];
	uint16_t pal[256];
	uint8_t e[12];
	uint32_t off, len, w, h, ncol, codec, x, y, i;
	size_t npx;
	int r, ox, oy;

	if (p->fd < 0 || img < 0 || (uint32_t)img >= p->n_img || box_w <= 0 || box_h <= 0)
		return -EINVAL;
	r = frog_pread_full(p->fd, e, sizeof(e), (off_t)p->off_img + 12 * (off_t)img);
	if (r)
		return r;
	off = frog_get_le32(e);
	len = frog_get_le32(e + 4);
	if (len < 8 || (uint64_t)off + len > p->size)
		return -EBADMSG;
	if (len > sizeof(blob))
		return -E2BIG;
	r = frog_pread_full(p->fd, blob, len, (off_t)off);
	if (r)
		return r;
	if (frog_crc32(0, blob, len) != frog_get_le32(e + 8))
		return -EBADMSG;
	w = frog_get_le16(blob);
	h = frog_get_le16(blob + 2);
	ncol = frog_get_le16(blob + 4);
	codec = frog_get_le16(blob + 6);
	if (codec != PAK_CODEC_PAL8)
		return -ENOTSUP;
	if (!w || !h || !ncol || ncol > 256 || 8 + 2 * ncol > len)
		return -EBADMSG;
	if (w > (uint32_t)box_w || h > (uint32_t)box_h || (size_t)w * h > sizeof(idx))
		return -E2BIG;
	npx = (size_t)w * h;
	for (i = 0; i < ncol; i++)
		pal[i] = frog_get_le16(blob + 8 + 2 * i);
	for (; i < 256; i++)
		pal[i] = bg; /* an index past the palette draws as background */
	if (frog_inflate_raw(blob + 8 + 2 * ncol, len - 8 - 2 * ncol, idx, npx) != (int)npx)
		return -EBADMSG;
	ox = (box_w - (int)w) / 2;
	oy = (box_h - (int)h) / 2;
	for (y = 0; y < (uint32_t)box_h; y++) {
		uint16_t *row = out + (size_t)y * (size_t)box_w;

		if (y < (uint32_t)oy || y >= (uint32_t)oy + h) {
			for (x = 0; x < (uint32_t)box_w; x++)
				row[x] = bg;
			continue;
		}
		for (x = 0; x < (uint32_t)ox; x++)
			row[x] = bg;
		{
			const uint8_t *s = idx + (size_t)(y - (uint32_t)oy) * w;
			uint16_t *d = row + ox;

			for (x = 0; x < w; x++)
				d[x] = pal[s[x]];
		}
		for (x = (uint32_t)ox + w; x < (uint32_t)box_w; x++)
			row[x] = bg;
	}
	return 0;
}

/* ---- display titles ---- */

void frog_title_display(const char *nointro, char *out, size_t n)
{
	char buf[FROG_PATH_MAX + 4];
	size_t len = strlen(nointro);

	if (!n)
		return;
	if (len > FROG_PATH_MAX - 1)
		len = FROG_PATH_MAX - 1;
	/* frog_display_name() strips an extension; give it one so a name
	 * like "Super Mario Bros. 3 (USA)" keeps its "." */
	memcpy(buf, nointro, len);
	memcpy(buf + len, ".x", 3);
	frog_display_name(buf, out, n);
}

static int is_alnum(unsigned char c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0x80;
}

/* "_" stands in for an apostrophe: "x_s", "x_t", "x_d", "x_m", "x_ll",
 * "x_re", "x_ve" at the end of a word, or " _N " (Ghouls 'N Ghosts). */
static int apostrophe_at(const char *s, size_t i, size_t len)
{
	static const char *const tails[] = { "s", "t", "d", "m", "ll", "re", "ve", NULL };
	int k;

	if (i + 1 >= len)
		return 0;
	if (i > 0 && s[i - 1] == ' ' && (s[i + 1] == 'N' || s[i + 1] == 'n') &&
	    (i + 2 >= len || s[i + 2] == ' ' || s[i + 2] == '_'))
		return 1;
	if (i == 0 || !is_alnum((unsigned char)s[i - 1]))
		return 0;
	for (k = 0; tails[k]; k++) {
		size_t tl = strlen(tails[k]);

		if (i + 1 + tl <= len && strncmp(s + i + 1, tails[k], tl) == 0 &&
		    (i + 1 + tl == len || !is_alnum((unsigned char)s[i + 1 + tl])))
			return 1;
	}
	return 0;
}

void frog_title_from_file(const char *filename, char *out, size_t n)
{
	char buf[FROG_PATH_MAX];
	const char *dot = strrchr(filename, '.');
	size_t len = strlen(filename), stem = dot && dot != filename ? (size_t)(dot - filename) : len, i;

	if (!n)
		return;
	if (len >= sizeof(buf))
		len = sizeof(buf) - 1;
	if (stem > len)
		stem = len;
	memcpy(buf, filename, len);
	buf[len] = 0;
	for (i = 0; i < stem; i++)
		if (buf[i] == '_')
			buf[i] = apostrophe_at(filename, i, stem) ? '\'' : ' ';
	frog_display_name(buf, out, n);
	for (i = 0; out[i] == ' '; i++)
		;
	if (!out[i]) /* nothing but underscores: keep the file's own name */
		frog_display_name(filename, out, n);
}

int frog_title_tag(const char *name, int i, const char **tag, size_t *len)
{
	const char *p = name;

	for (;;) {
		const char *open = strpbrk(p, "([");
		const char *close;

		if (!open)
			return 0;
		close = strchr(open + 1, *open == '(' ? ')' : ']');
		if (!close)
			return 0;
		if (i-- == 0) {
			*tag = open;
			*len = (size_t)(close - open) + 1;
			return 1;
		}
		p = close + 1;
	}
}
