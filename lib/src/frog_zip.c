/* SPDX-License-Identifier: MIT
 *
 * frog_zip.c: find and extract one ROM from a .zip; ROM buffers and memory
 * reports for the NOMMU kernel (frog_zip.h).
 *
 * Supported: single-disk archives, entries stored (0) or deflated (8),
 * sizes from the central directory.  Not supported (-ENOTSUP): ZIP64,
 * multi-disk, encryption, other methods.  Errors: -ENOENT no file or no
 * matching entry, -EBADMSG corrupt archive or CRC mismatch, -EFBIG entry
 * larger than FROG_ZIP_MAX (64 MiB), -ENOMEM.
 *
 * The inflater is a streaming one written for this file (RFC 1951; the
 * table-driven decode follows stb_image's zlib reader and the canonical
 * slow path Mark Adler's puff.c): input is pulled from the file through a
 * 16 KiB buffer, output goes either straight into the caller's buffer of
 * the entry's size (the window is the buffer itself) or through a 128 KiB
 * window that is handed to a sink whenever it fills, keeping the last
 * 32 KiB for back-references.  So extracting never holds the compressed
 * data, and extracting to a file or a checksum never holds the ROM.
 */
#define _GNU_SOURCE
#include "frog_zip.h"
#include "frog_ab.h"
#include "frog_priv.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define FROG_ZIP_MAX (64u << 20)
#define ZIP_CD_MAX (4u << 20)
#define EOCD_SIG 0x06054b50u
#define CDIR_SIG 0x02014b50u
#define LOCAL_SIG 0x04034b50u
#define EOCD_LEN 22u
#define EOCD_SEARCH (EOCD_LEN + 0xffffu)

/* ---- the page cache of a ROM read once (docs/design.md §2 "Large ROMs and memory")
 * A page-cache page is a movable allocation; when the movable free lists are
 * empty the kernel serves it from the LARGEST free block of another migrate
 * type (__rmqueue_claim).  So reading an 8 MiB zip left 8 MiB of page cache
 * that had split a free 16 MiB block, the one Gambatte's own 8 MiB + 64 KiB
 * copy of the ROM needed next (s14 ui cycles: "page allocation failure:
 * order:12" with o12=2 at the start).  ROM files are read once: the pages
 * read are dropped as the read goes on (POSIX_FADV_DONTNEED; the freed pages
 * merge back into their block), and the whole file when it is closed. */
#define NOCACHE_STEP (256u << 10)
#define PAGE_DOWN(x) ((x) & ~(uint64_t)4095u)

void frog_cache_drop(int fd, uint64_t off, uint64_t len)
{
	if (fd >= 0)
		(void)posix_fadvise(fd, (off_t)off, (off_t)len, POSIX_FADV_DONTNEED);
}

int frog_read_nocache(int fd, void *buf, size_t size)
{
	size_t done = 0;

	while (done < size) {
		size_t want = size - done < NOCACHE_STEP ? size - done : NOCACHE_STEP;
		int r = frog_pread_full(fd, (char *)buf + done, want, (off_t)done);

		if (r)
			return r;
		/* [page of done, done + want): the partial last page goes next time */
		frog_cache_drop(fd, PAGE_DOWN(done), done + want - PAGE_DOWN(done));
		done += want;
	}
	frog_cache_drop(fd, 0, 0);
	return 0;
}

typedef struct {
	uint16_t method, flags;
	uint32_t crc, csize, usize, local_off;
} zip_entry_t;

static int skip_name(const char *name, size_t len)
{
	const char *base;
	size_t i;

	if (!len || name[len - 1] == '/')
		return 1; /* directory */
	if (len >= 9 && strncasecmp(name, "__MACOSX/", 9) == 0)
		return 1;
	base = name;
	for (i = 0; i < len; i++)
		if (name[i] == '/')
			base = name + i + 1;
	return base[0] == '.' && base[1] == '_';
}

static int name_matches(const char *name, size_t len, const char *const *exts)
{
	int i;

	for (i = 0; exts && exts[i]; i++) {
		size_t el = strlen(exts[i]);

		if (len > el && strncasecmp(name + len - el, exts[i], el) == 0)
			return 1;
	}
	return 0;
}

/* Locate the entry; fills e and inner_name.  fd stays open. */
static int zip_locate(int fd, const char *const *exts, zip_entry_t *e, char *inner_name, size_t n)
{
	struct stat st;
	uint8_t *tail = NULL, *cd = NULL;
	uint64_t size;
	size_t tlen, i, pos;
	uint32_t cd_size, cd_off, count, k;
	int r, found = -ENOENT;

	if (fstat(fd, &st) < 0)
		return -errno;
	size = (uint64_t)st.st_size;
	if (size < EOCD_LEN)
		return -EBADMSG;
	tlen = size < EOCD_SEARCH ? (size_t)size : EOCD_SEARCH;
	tail = malloc(tlen);
	if (!tail)
		return -ENOMEM;
	r = frog_pread_full(fd, tail, tlen, (off_t)(size - tlen));
	if (r)
		goto out;
	r = -EBADMSG;
	for (i = tlen - EOCD_LEN + 1; i-- > 0;)
		if (frog_get_le32(tail + i) == EOCD_SIG &&
		    i + EOCD_LEN + frog_get_le16(tail + i + 20) <= tlen)
			break;
	if (i == (size_t)-1)
		goto out;
	if (frog_get_le16(tail + i + 4) != 0 || frog_get_le16(tail + i + 6) != 0 ||
	    frog_get_le16(tail + i + 8) != frog_get_le16(tail + i + 10)) {
		r = -ENOTSUP; /* multi-disk */
		goto out;
	}
	count = frog_get_le16(tail + i + 10);
	cd_size = frog_get_le32(tail + i + 12);
	cd_off = frog_get_le32(tail + i + 16);
	if (count == 0xffffu || cd_size == 0xffffffffu || cd_off == 0xffffffffu) {
		r = -ENOTSUP; /* ZIP64 */
		goto out;
	}
	if ((uint64_t)cd_off + cd_size > size || cd_size > ZIP_CD_MAX)
		goto out;
	cd = malloc(cd_size ? cd_size : 1);
	if (!cd) {
		r = -ENOMEM;
		goto out;
	}
	r = frog_pread_full(fd, cd, cd_size, (off_t)cd_off);
	if (r)
		goto out;
	r = found;
	for (pos = 0, k = 0; k < count; k++) {
		const uint8_t *c = cd + pos;
		size_t nl, xl, cl;

		if (pos + 46 > cd_size || frog_get_le32(c) != CDIR_SIG) {
			r = -EBADMSG;
			goto out;
		}
		nl = frog_get_le16(c + 28);
		xl = frog_get_le16(c + 30);
		cl = frog_get_le16(c + 32);
		if (pos + 46 + nl + xl + cl > cd_size) {
			r = -EBADMSG;
			goto out;
		}
		if (!skip_name((const char *)c + 46, nl) && name_matches((const char *)c + 46, nl, exts)) {
			e->flags = frog_get_le16(c + 8);
			e->method = frog_get_le16(c + 10);
			e->crc = frog_get_le32(c + 16);
			e->csize = frog_get_le32(c + 20);
			e->usize = frog_get_le32(c + 24);
			e->local_off = frog_get_le32(c + 42);
			if (inner_name && n) {
				size_t m = nl < n - 1 ? nl : n - 1;

				memcpy(inner_name, c + 46, m);
				inner_name[m] = 0;
			}
			if (e->csize == 0xffffffffu || e->usize == 0xffffffffu ||
			    e->local_off == 0xffffffffu)
				r = -ENOTSUP;
			else if (e->flags & 1u)
				r = -ENOTSUP; /* encrypted */
			else if (e->method != 0 && e->method != 8)
				r = -ENOTSUP;
			else if (e->usize > FROG_ZIP_MAX)
				r = -EFBIG;
			else if (e->method == 0 && e->csize != e->usize)
				r = -EBADMSG;
			else if ((uint64_t)e->local_off + 30 + e->csize > size)
				r = -EBADMSG;
			else
				r = 0;
			goto out;
		}
		pos += 46 + nl + xl + cl;
	}
out:
	free(tail);
	free(cd);
	return r;
}

int frog_zip_find(const char *zip_path, const char *const *exts, char *inner_name, size_t n,
		  uint32_t *uncompressed_size)
{
	zip_entry_t e;
	int fd, r;

	fd = open(zip_path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	r = zip_locate(fd, exts, &e, inner_name, n);
	frog_cache_drop(fd, 0, 0); /* the central directory's pages (frog_zip.h) */
	close(fd);
	if (!r && uncompressed_size)
		*uncompressed_size = e.usize;
	return r;
}

int frog_zip_stat(const char *zip_path, const char *const *exts, char *inner_name, size_t n,
		  uint32_t *uncompressed_size, uint32_t *crc)
{
	zip_entry_t e;
	int fd, r;

	fd = open(zip_path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	r = zip_locate(fd, exts, &e, inner_name, n);
	frog_cache_drop(fd, 0, 0); /* the central directory's pages (frog_zip.h) */
	close(fd);
	if (!r) {
		if (uncompressed_size)
			*uncompressed_size = e.usize;
		if (crc)
			*crc = e.crc;
	}
	return r;
}

/* ---- streaming inflate ---- */

#define INF_IBUF   (16u << 10)        /* compressed bytes read per pread */
#define INF_WIN    32768u             /* deflate's back-reference window */
#define INF_OBUF   (4u * INF_WIN)     /* sink mode: window + 96 KiB chunk */
#define INF_FAST   10                 /* bits resolved by one table lookup */
#define INF_MAXLEN 15

typedef struct {
	uint16_t fast[1u << INF_FAST];    /* (len << 9) | symbol; 0 = slow path */
	uint16_t count[INF_MAXLEN + 1];   /* codes per length */
	uint16_t sym[288];                /* symbols ordered by code */
} inf_huff_t;

typedef struct {
	int fd;
	uint64_t in_off;                  /* next file offset to read */
	uint64_t drop_off;                /* page cache dropped below this offset */
	uint32_t in_left;                 /* compressed bytes not yet read */
	uint8_t *ibuf;
	size_t ipos, ilen;
	unsigned phantom;                 /* zero bytes fed past the end */
	uint32_t bitbuf;
	unsigned bitcnt;
	uint8_t *out;                     /* destination, or the sink window */
	size_t opos, ocap;
	uint64_t total, limit;            /* bytes produced; the entry's size */
	frog_zip_sink_fn sink;
	void *ctx;
	size_t flushed;                   /* out[0..flushed) went to the sink */
	uint32_t crc;
	int err;                          /* first error (negative errno) */
	inf_huff_t lit, dist;
} inf_t;

static int inf_refill(inf_t *s)
{
	size_t want;
	ssize_t got;

	if (!s->in_left) {
		/* Lookahead past the end reads zeros; a stream that really
		 * needs them is caught by the final position check. */
		if (++s->phantom > 8 && !s->err)
			s->err = -EBADMSG;
		return 0;
	}
	want = s->in_left < INF_IBUF ? s->in_left : INF_IBUF;
	do
		got = pread(s->fd, s->ibuf, want, (off_t)s->in_off);
	while (got < 0 && errno == EINTR);
	if (got <= 0) {
		if (!s->err)
			s->err = got < 0 ? -errno : -EBADMSG;
		s->in_left = 0;
		return 0;
	}
	s->in_off += (uint64_t)got;
	s->in_left -= (uint32_t)got;
	if (s->in_off - s->drop_off >= NOCACHE_STEP) {
		frog_cache_drop(s->fd, s->drop_off, s->in_off - s->drop_off);
		s->drop_off = PAGE_DOWN(s->in_off);
	}
	s->ipos = 1;
	s->ilen = (size_t)got;
	return s->ibuf[0];
}

static inline unsigned inf_byte(inf_t *s)
{
	if (s->ipos < s->ilen)
		return s->ibuf[s->ipos++];
	return (unsigned)inf_refill(s);
}

static inline void inf_need(inf_t *s, unsigned n)
{
	while (s->bitcnt < n) {
		s->bitbuf |= (uint32_t)inf_byte(s) << s->bitcnt;
		s->bitcnt += 8;
	}
}

static inline unsigned inf_bits(inf_t *s, unsigned n)
{
	unsigned v;

	if (!n)
		return 0;
	inf_need(s, n);
	v = s->bitbuf & ((1u << n) - 1u);
	s->bitbuf >>= n;
	s->bitcnt -= n;
	return v;
}

/* Build a decoder from code lengths.  0: complete code; > 0: incomplete
 * (allowed only where deflate allows it, checked by the caller); < 0:
 * over-subscribed.  (puff.c's construct, plus the fast table.) */
static int inf_build(inf_huff_t *h, const uint8_t *len, unsigned n)
{
	uint16_t offs[INF_MAXLEN + 1];
	unsigned code, i, l;
	int left;

	memset(h->count, 0, sizeof(h->count));
	memset(h->fast, 0, sizeof(h->fast));
	for (i = 0; i < n; i++)
		h->count[len[i]]++;
	if (h->count[0] == n)
		return 0; /* no codes: complete, but decoding any symbol fails */
	left = 1;
	for (l = 1; l <= INF_MAXLEN; l++) {
		left <<= 1;
		left -= h->count[l];
		if (left < 0)
			return left;
	}
	offs[1] = 0;
	for (l = 1; l < INF_MAXLEN; l++)
		offs[l + 1] = (uint16_t)(offs[l] + h->count[l]);
	for (i = 0; i < n; i++)
		if (len[i])
			h->sym[offs[len[i]]++] = (uint16_t)i;
	/* fast table: canonical codes, bit-reversed (deflate sends them MSB
	 * first into an LSB-first stream) */
	code = 0;
	i = 0;
	for (l = 1; l <= INF_FAST; l++) {
		unsigned k;

		for (k = 0; k < h->count[l]; k++, code++, i++) {
			unsigned rev = 0, b, fill;

			for (b = 0; b < l; b++)
				rev |= ((code >> b) & 1u) << (l - 1u - b);
			for (fill = rev; fill < (1u << INF_FAST); fill += 1u << l)
				h->fast[fill] = (uint16_t)(l << 9 | h->sym[i]);
		}
		code <<= 1;
	}
	return left;
}

/* puff.c's decode: one bit at a time from the current position. */
static int inf_decode_slow(inf_t *s, const inf_huff_t *h)
{
	int code = 0, first = 0, index = 0, count;
	unsigned l;

	for (l = 1; l <= INF_MAXLEN; l++) {
		code |= (int)inf_bits(s, 1);
		count = h->count[l];
		if (code - count < first)
			return h->sym[index + (code - first)];
		index += count;
		first += count;
		first <<= 1;
		code <<= 1;
	}
	return -1; /* ran out of codes */
}

static inline int inf_decode(inf_t *s, const inf_huff_t *h)
{
	unsigned e;

	inf_need(s, INF_MAXLEN);
	e = h->fast[s->bitbuf & ((1u << INF_FAST) - 1u)];
	if (e) {
		s->bitbuf >>= e >> 9;
		s->bitcnt -= e >> 9;
		return (int)(e & 511u);
	}
	return inf_decode_slow(s, h);
}

/* Hand out[flushed..opos) to the sink and keep the last 32 KiB. */
static int inf_flush(inf_t *s)
{
	size_t keep;
	int r;

	if (s->opos > s->flushed) {
		s->crc = frog_crc32(s->crc, s->out + s->flushed, s->opos - s->flushed);
		r = s->sink(s->ctx, s->out + s->flushed, s->opos - s->flushed);
		if (r)
			return r;
	}
	keep = s->opos < INF_WIN ? s->opos : INF_WIN;
	memmove(s->out, s->out + s->opos - keep, keep);
	s->opos = keep;
	s->flushed = keep;
	return 0;
}

/* Room for n more output bytes (n <= 258 or a stored chunk <= 64 KiB). */
static int inf_room(inf_t *s, size_t n)
{
	int r;

	if (s->total + n > s->limit)
		return -EBADMSG; /* more data than the directory says */
	if (s->opos + n <= s->ocap)
		return 0;
	if (!s->sink)
		return -EBADMSG;
	r = inf_flush(s);
	if (r)
		return r;
	return s->opos + n <= s->ocap ? 0 : -EBADMSG;
}

static const uint16_t len_base[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
				       35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const uint8_t len_extra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
				       3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const uint16_t dist_base[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
					193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
					6145, 8193, 12289, 16385, 24577 };
static const uint8_t dist_extra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
					6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static int inf_codes(inf_t *s)
{
	for (;;) {
		int sym = inf_decode(s, &s->lit), r;

		if (s->err)
			return s->err;
		if (sym < 0)
			return -EBADMSG;
		if (sym < 256) {
			r = inf_room(s, 1);
			if (r)
				return r;
			s->out[s->opos++] = (uint8_t)sym;
			s->total++;
		} else if (sym == 256) {
			return 0;
		} else {
			unsigned len, dist;
			uint8_t *d, *from;

			sym -= 257;
			if (sym >= 29)
				return -EBADMSG;
			len = len_base[sym] + inf_bits(s, len_extra[sym]);
			sym = inf_decode(s, &s->dist);
			if (sym < 0 || sym >= 30)
				return -EBADMSG;
			dist = dist_base[sym] + inf_bits(s, dist_extra[sym]);
			if (s->err)
				return s->err;
			r = inf_room(s, len);
			if (r)
				return r;
			if (dist > s->opos)
				return -EBADMSG; /* before the start of the data */
			d = s->out + s->opos;
			from = d - dist;
			s->opos += len;
			s->total += len;
			if (dist >= len) {
				memcpy(d, from, len);
			} else {
				while (len--)
					*d++ = *from++;
			}
		}
	}
}

static int inf_stored(inf_t *s)
{
	unsigned len, nlen;
	int r;

	s->bitbuf >>= s->bitcnt & 7u; /* to a byte boundary */
	s->bitcnt -= s->bitcnt & 7u;
	len = inf_bits(s, 16);
	nlen = inf_bits(s, 16);
	if (s->err)
		return s->err;
	if (len != (~nlen & 0xffffu))
		return -EBADMSG;
	r = inf_room(s, len);
	if (r)
		return r;
	while (len && s->bitcnt) { /* whole bytes still in the bit buffer */
		s->out[s->opos++] = (uint8_t)s->bitbuf;
		s->bitbuf >>= 8;
		s->bitcnt -= 8;
		s->total++;
		len--;
	}
	while (len) {
		size_t n;

		if (s->ipos == s->ilen) {
			s->out[s->opos++] = (uint8_t)inf_refill(s);
			s->total++;
			len--;
			if (s->err)
				return s->err;
			continue;
		}
		n = s->ilen - s->ipos;
		if (n > len)
			n = len;
		memcpy(s->out + s->opos, s->ibuf + s->ipos, n);
		s->ipos += n;
		s->opos += n;
		s->total += n;
		len -= (unsigned)n;
	}
	return s->err;
}

static void inf_fixed(inf_t *s)
{
	uint8_t l[288];
	unsigned i;

	for (i = 0; i < 144; i++)
		l[i] = 8;
	for (; i < 256; i++)
		l[i] = 9;
	for (; i < 280; i++)
		l[i] = 7;
	for (; i < 288; i++)
		l[i] = 8;
	(void)inf_build(&s->lit, l, 288);
	for (i = 0; i < 30; i++)
		l[i] = 5;
	(void)inf_build(&s->dist, l, 30);
}

static int inf_dynamic(inf_t *s)
{
	static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
	uint8_t lengths[320];
	unsigned nlen, ndist, ncode, i;
	int err;

	nlen = inf_bits(s, 5) + 257;
	ndist = inf_bits(s, 5) + 1;
	ncode = inf_bits(s, 4) + 4;
	if (nlen > 286 || ndist > 30)
		return -EBADMSG;
	memset(lengths, 0, sizeof(lengths));
	for (i = 0; i < ncode; i++)
		lengths[order[i]] = (uint8_t)inf_bits(s, 3);
	if (inf_build(&s->lit, lengths, 19) != 0)
		return -EBADMSG; /* the code-length code must be complete */
	for (i = 0; i < nlen + ndist;) {
		int sym = inf_decode(s, &s->lit);
		unsigned rep, val = 0;

		if (s->err)
			return s->err;
		if (sym < 0)
			return -EBADMSG;
		if (sym < 16) {
			lengths[i++] = (uint8_t)sym;
			continue;
		}
		if (sym == 16) {
			if (!i)
				return -EBADMSG;
			val = lengths[i - 1];
			rep = 3 + inf_bits(s, 2);
		} else if (sym == 17) {
			rep = 3 + inf_bits(s, 3);
		} else {
			rep = 11 + inf_bits(s, 7);
		}
		if (i + rep > nlen + ndist)
			return -EBADMSG;
		while (rep--)
			lengths[i++] = (uint8_t)val;
	}
	if (!lengths[256])
		return -EBADMSG; /* no end-of-block code */
	err = inf_build(&s->lit, lengths, nlen);
	if (err && (err < 0 || nlen != (unsigned)s->lit.count[0] + s->lit.count[1]))
		return -EBADMSG; /* incomplete only for a single length-1 code */
	err = inf_build(&s->dist, lengths + nlen, ndist);
	if (err && (err < 0 || ndist != (unsigned)s->dist.count[0] + s->dist.count[1]))
		return -EBADMSG;
	return s->err;
}

static int inf_run(inf_t *s)
{
	unsigned last;
	int r;

	do {
		unsigned type;

		last = inf_bits(s, 1);
		type = inf_bits(s, 2);
		if (s->err)
			return s->err;
		if (type == 0) {
			r = inf_stored(s);
		} else if (type == 1) {
			inf_fixed(s);
			r = inf_codes(s);
		} else if (type == 2) {
			r = inf_dynamic(s);
			if (!r)
				r = inf_codes(s);
		} else {
			r = -EBADMSG;
		}
		if (r)
			return r;
	} while (!last);
	/* every zero byte invented past the end must still be unread */
	if (s->phantom * 8u > s->bitcnt)
		return -EBADMSG;
	return s->err;
}

/* ---- extraction ---- */

/* Open the archive and find the entry; on success *fd is open and *data_off
 * is the entry's data offset. */
static int zip_open_entry(const char *zip_path, const char *const *exts, zip_entry_t *e,
			  char *inner_name, size_t n, int *fd, uint64_t *data_off)
{
	uint8_t lh[30];
	int r;

	*fd = open(zip_path, O_RDONLY | O_CLOEXEC);
	if (*fd < 0)
		return -errno;
	r = zip_locate(*fd, exts, e, inner_name, n);
	if (!r)
		r = frog_pread_full(*fd, lh, sizeof(lh), (off_t)e->local_off);
	if (!r && frog_get_le32(lh) != LOCAL_SIG)
		r = -EBADMSG;
	if (!r) {
		*data_off = (uint64_t)e->local_off + 30 + frog_get_le16(lh + 26) + frog_get_le16(lh + 28);
		if (*data_off + e->csize > (uint64_t)lseek(*fd, 0, SEEK_END))
			r = -EBADMSG; /* entry runs past the end of the file */
	}
	if (r) {
		close(*fd);
		*fd = -1;
	}
	return r;
}

/* The entry's bytes into out (out_cap >= usize: direct) or through sink
 * (out = a window of INF_OBUF bytes).  Checks size and CRC. */
static int zip_inflate_entry(int fd, const zip_entry_t *e, uint64_t data_off, uint8_t *out,
			     size_t out_cap, frog_zip_sink_fn sink, void *ctx)
{
	inf_t *s;
	int r;

	if (e->method == 0 && !sink) {
		/* stored, into memory: no buffers; the page cache dropped as
		 * the read goes on */
		uint64_t done = 0;

		while (done < e->usize) {
			size_t want = e->usize - done < NOCACHE_STEP ? (size_t)(e->usize - done) : NOCACHE_STEP;
			uint64_t at = data_off + done;

			r = frog_pread_full(fd, out + done, want, (off_t)at);
			if (r)
				return r == -EIO ? -EBADMSG : r;
			frog_cache_drop(fd, PAGE_DOWN(at), at + want - PAGE_DOWN(at));
			done += want;
		}
		return frog_crc32(0, out, e->usize) == e->crc ? 0 : -EBADMSG;
	}
	s = calloc(1, sizeof(*s));
	if (!s)
		return -ENOMEM;
	s->ibuf = malloc(INF_IBUF);
	if (!s->ibuf) {
		free(s);
		return -ENOMEM;
	}
	s->fd = fd;
	s->in_off = data_off;
	s->drop_off = PAGE_DOWN(data_off);
	s->in_left = e->csize;
	s->out = out;
	s->ocap = out_cap;
	s->limit = e->usize;
	s->sink = sink;
	s->ctx = ctx;
	if (e->method == 0) {
		/* stored, through the sink: window-sized reads */
		while (!s->err && s->total < s->limit) {
			size_t want = s->limit - s->total < (INF_OBUF - INF_WIN) ?
					      (size_t)(s->limit - s->total) : (INF_OBUF - INF_WIN);

			r = inf_room(s, want);
			if (r) {
				s->err = r;
				break;
			}
			r = frog_pread_full(fd, s->out + s->opos, want, (off_t)s->in_off);
			if (r) {
				s->err = r == -EIO ? -EBADMSG : r;
				break;
			}
			frog_cache_drop(fd, PAGE_DOWN(s->in_off), s->in_off + want - PAGE_DOWN(s->in_off));
			s->in_off += want;
			s->opos += want;
			s->total += want;
		}
		r = s->err;
	} else {
		r = inf_run(s);
	}
	if (!r && s->total != s->limit)
		r = -EBADMSG;
	if (!r && sink)
		r = inf_flush(s);
	if (!r) {
		uint32_t crc = sink ? s->crc : frog_crc32(0, out, (size_t)s->total);

		if (crc != e->crc)
			r = -EBADMSG;
	}
	free(s->ibuf);
	free(s);
	return r;
}

typedef void *(*zip_alloc_fn)(size_t size);

static void *zip_malloc(size_t size)
{
	return malloc(size ? size : 1);
}

static int zip_extract_mem(const char *zip_path, const char *const *exts, zip_alloc_fn alloc,
			   void **data_out, size_t *size_out, char *inner_name, size_t n)
{
	zip_entry_t e;
	uint64_t data_off;
	uint8_t *out;
	int fd, r;

	if (!data_out)
		return -EINVAL;
	*data_out = NULL;
	r = zip_open_entry(zip_path, exts, &e, inner_name, n, &fd, &data_off);
	if (r)
		return r;
	out = alloc(e.usize);
	if (!out) {
		close(fd);
		return -ENOMEM;
	}
	r = zip_inflate_entry(fd, &e, data_off, out, e.usize, NULL, NULL);
	frog_cache_drop(fd, 0, 0); /* the central directory too */
	close(fd);
	if (r) {
		if (alloc == zip_malloc)
			free(out);
		else
			frog_rombuf_free(out, e.usize);
		return r;
	}
	*data_out = out;
	if (size_out)
		*size_out = e.usize;
	return 0;
}

int frog_zip_extract(const char *zip_path, const char *const *exts, void **data_out,
		     size_t *size_out, char *inner_name, size_t n)
{
	return zip_extract_mem(zip_path, exts, zip_malloc, data_out, size_out, inner_name, n);
}

int frog_zip_extract_rombuf(const char *zip_path, const char *const *exts, void **data_out,
			    size_t *size_out, char *inner_name, size_t n)
{
	return zip_extract_mem(zip_path, exts, frog_rombuf_alloc, data_out, size_out, inner_name, n);
}

int frog_zip_stream(const char *zip_path, const char *const *exts, frog_zip_sink_fn sink, void *ctx,
		    char *inner_name, size_t n, uint32_t *size_out)
{
	zip_entry_t e;
	uint64_t data_off;
	uint8_t *win;
	int fd, r;

	if (!sink)
		return -EINVAL;
	r = zip_open_entry(zip_path, exts, &e, inner_name, n, &fd, &data_off);
	if (r)
		return r;
	if (size_out)
		*size_out = e.usize;
	win = frog_rombuf_alloc(INF_OBUF); /* exactly 128 KiB */
	if (!win) {
		close(fd);
		return -ENOMEM;
	}
	r = zip_inflate_entry(fd, &e, data_off, win, INF_OBUF, sink, ctx);
	frog_rombuf_free(win, INF_OBUF);
	frog_cache_drop(fd, 0, 0); /* the central directory too */
	close(fd);
	return r;
}

typedef struct {
	int fd;
	off_t off, synced;
} file_sink_t;

/* Written pages are page cache too, dirty until written back: every MiB is
 * written back and dropped (on tmpfs both are no-ops: the file is the
 * memory). */
#define SINK_SYNC_STEP (1u << 20)

static void file_sink_writeback(file_sink_t *f)
{
	off_t from = (off_t)PAGE_DOWN((uint64_t)f->synced);

	if (f->off <= from)
		return;
	(void)sync_file_range(f->fd, from, f->off - from,
			      SYNC_FILE_RANGE_WAIT_BEFORE | SYNC_FILE_RANGE_WRITE | SYNC_FILE_RANGE_WAIT_AFTER);
	frog_cache_drop(f->fd, (uint64_t)from, (uint64_t)(f->off - from));
	f->synced = f->off;
}

static int file_sink(void *ctx, const void *data, size_t len)
{
	file_sink_t *f = ctx;
	int r = frog_pwrite_full(f->fd, data, len, f->off);

	f->off += (off_t)len;
	if (!r && f->off - f->synced >= (off_t)SINK_SYNC_STEP)
		file_sink_writeback(f);
	return r;
}

int frog_zip_extract_to(const char *zip_path, const char *const *exts, const char *out_path,
			char *inner_name, size_t n)
{
	file_sink_t f;
	int r;

	f.fd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (f.fd < 0)
		return -errno;
	f.off = 0;
	f.synced = 0;
	r = frog_zip_stream(zip_path, exts, file_sink, &f, inner_name, n, NULL);
	if (!r)
		file_sink_writeback(&f);
	if (close(f.fd) < 0 && !r)
		r = -errno;
	if (r)
		unlink(out_path);
	return r;
}

/* ---- memory ---- */

#define PAGE_BYTES 4096u

static void *anon_map(size_t len)
{
	return mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
}

void *frog_rombuf_alloc(size_t size)
{
	size_t len = (size + PAGE_BYTES - 1) & ~(size_t)(PAGE_BYTES - 1);
	void *p = MAP_FAILED;

	if (len < size) {
		errno = ENOMEM;
		return NULL;
	}
	if (!len)
		len = PAGE_BYTES;
#ifndef FROG_HOST
	{
		frog_meminfo_t m;
		int hold_order = frog_meminfo(&m) == 0 ? frog_mem_hold_order(&m, len) : -1;

		if (hold_order >= 0) {
			/* exactly the one free block that frog_meminfo saw: no
			 * allocation is made to fail (each failure costs a
			 * kernel "page allocation failure" report) */
			size_t hold_len = (size_t)PAGE_BYTES << hold_order;
			void *hold = anon_map(hold_len);

			if (hold != MAP_FAILED) {
				p = anon_map(len);
				(void)munmap(hold, hold_len);
			}
		}
	}
#endif
	if (p == MAP_FAILED)
		p = anon_map(len);
	if (p == MAP_FAILED) {
		errno = ENOMEM;
		return NULL;
	}
	return p;
}

void frog_rombuf_free(void *p, size_t size)
{
	size_t len = (size + PAGE_BYTES - 1) & ~(size_t)(PAGE_BYTES - 1);

	if (p)
		(void)munmap(p, len ? len : PAGE_BYTES);
}

int frog_mem_order_for(size_t size)
{
	size_t pages = (size + PAGE_BYTES - 1) / PAGE_BYTES;
	int o = 0;

	while (((size_t)1 << o) < pages)
		o++;
	return o;
}

long frog_mem_units(const frog_meminfo_t *m, int order)
{
	long n = 0;
	int k;

	if (order < 0)
		order = 0;
	for (k = order; k < FROG_MEM_ORDERS; k++) {
		if (m->blocks[k] <= 0)
			continue;
		if (k - order >= 20)
			return 1L << 20; /* plenty */
		n += m->blocks[k] << (k - order);
	}
	return n;
}

int frog_mem_rom_fits(const frog_meminfo_t *m, size_t rom_size)
{
	int o;

	if (m->max_order < 0)
		return 1;
	if (m->max_order < FROG_MEM_WANT_ORDER)
		return 0;
	if (rom_size == 0)
		return 1;
	o = frog_mem_order_for(rom_size + FROG_MEM_ROM_SLACK);
	return frog_mem_units(m, o) >= FROG_MEM_ROM_COPIES;
}

int frog_mem_hold_order(const frog_meminfo_t *m, size_t len)
{
	int o = frog_mem_order_for(len), need = frog_mem_order_for(len + FROG_MEM_ROM_SLACK), k;

	if (m->max_order < 0 || need <= o || need >= FROG_MEM_ORDERS)
		return -1;
	/* a larger block leaves a piece of order >= need when split; a
	 * second block of that order is still whole afterwards */
	if (m->max_order != need || m->blocks[need] != 1)
		return -1;
	for (k = o; k < need; k++)
		if (m->blocks[k] > 0)
			return need;
	return -1; /* nothing smaller fits the buffer: it takes that block */
}

/* fs/binfmt_elf_nommu.c (the SF2000 kernel): a static PIE gets one mapping
 * of its PT_LOAD span plus a 128 KiB stack */
#define EXEC_STACK_BYTES 0x20000u
#define EXEC_PAGE(x) (((x) + PAGE_BYTES - 1) & ~(uint32_t)(PAGE_BYTES - 1))

static uint32_t le32(const unsigned char *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint16_t le16(const unsigned char *p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

int frog_mem_exec_order(const char *exe)
{
	unsigned char eh[52], ph[32];
	uint32_t phoff, lo = UINT32_MAX, hi = 0;
	unsigned i, phnum, phentsize;
	int fd = open(exe, O_RDONLY | O_CLOEXEC), r = -ENOEXEC;

	if (fd < 0)
		return -errno;
	if (pread(fd, eh, sizeof(eh), 0) != (ssize_t)sizeof(eh) || memcmp(eh, "\177ELF", 4) ||
	    eh[4] != 1 || eh[5] != 1) /* ELFCLASS32, little-endian */
		goto out;
	if (le16(eh + 16) != 3) { /* not ET_DYN: no allocation (fixed address) */
		r = 0;
		goto out;
	}
	phoff = le32(eh + 28);
	phentsize = le16(eh + 42);
	phnum = le16(eh + 44);
	if (phentsize != sizeof(ph) || !phnum || phnum > 64)
		goto out;
	for (i = 0; i < phnum; i++) {
		uint32_t vaddr, memsz;

		if (pread(fd, ph, sizeof(ph), (off_t)phoff + (off_t)i * sizeof(ph)) != (ssize_t)sizeof(ph))
			goto out;
		if (le32(ph) != 1) /* PT_LOAD */
			continue;
		vaddr = le32(ph + 8);
		memsz = le32(ph + 20);
		if (vaddr + memsz < vaddr)
			goto out;
		if (vaddr < lo)
			lo = vaddr;
		if (vaddr + memsz > hi)
			hi = vaddr + memsz;
	}
	if (hi <= lo)
		goto out;
	r = frog_mem_order_for((size_t)EXEC_PAGE(hi - lo) + EXEC_STACK_BYTES);
out:
	close(fd);
	return r;
}

int frog_mem_exec_prepare(const char *exe, int *order_out)
{
	int o = frog_mem_exec_order(exe);

	if (order_out)
		*order_out = o;
#ifdef FROG_HOST
	/* never the build host's buddy allocator (unit tests, qemu-user) */
	if (getenv("FROG_HOST_EXEC_NOMEM"))
		return 0;
	return 1;
#else
	frog_meminfo_t m;

	if (o <= 0 || frog_meminfo(&m) < 0 || m.max_order < 0)
		return 1; /* unknown: let execve decide */
	if (frog_mem_units(&m, o) >= 1)
		return 1;
	sync();
	(void)frog_mem_drop_caches();
	if (frog_meminfo(&m) < 0 || m.max_order < 0)
		return 1;
	return frog_mem_units(&m, o) >= 1;
#endif
}

/* small /proc files, without stdio or the heap */
static ssize_t read_small(const char *path, char *buf, size_t n)
{
	ssize_t got, total = 0;
	int fd = open(path, O_RDONLY | O_CLOEXEC);

	if (fd < 0)
		return -1;
	while ((size_t)total < n - 1) {
		got = read(fd, buf + total, n - 1 - (size_t)total);
		if (got < 0 && errno == EINTR)
			continue;
		if (got <= 0)
			break;
		total += got;
	}
	close(fd);
	buf[total] = 0;
	return total;
}

static long meminfo_field(const char *text, const char *key)
{
	const char *p = strstr(text, key);

	if (!p)
		return -1;
	p += strlen(key);
	while (*p == ' ' || *p == ':')
		p++;
	return strtol(p, NULL, 10);
}

int frog_meminfo(frog_meminfo_t *m)
{
	static char buf[4096];
	const char *p;
	int o;

	m->free_kb = m->avail_kb = m->cached_kb = -1;
	m->max_order = -1;
	for (o = 0; o < FROG_MEM_ORDERS; o++)
		m->blocks[o] = -1;
	if (read_small("/proc/meminfo", buf, sizeof(buf)) > 0) {
		m->free_kb = meminfo_field(buf, "\nMemFree");
		if (m->free_kb < 0)
			m->free_kb = meminfo_field(buf, "MemFree");
		m->avail_kb = meminfo_field(buf, "\nMemAvailable");
		m->cached_kb = meminfo_field(buf, "\nCached");
	}
	if (read_small("/proc/buddyinfo", buf, sizeof(buf)) <= 0)
		return m->free_kb >= 0 ? 0 : -ENOENT;
	for (o = 0; o < FROG_MEM_ORDERS; o++)
		m->blocks[o] = 0;
	/* "Node 0, zone   Normal   12 3 ..." per zone */
	for (p = buf; (p = strstr(p, "zone")) != NULL;) {
		char *end;

		p += 4;
		while (*p == ' ')
			p++;
		while (*p && *p != ' ' && *p != '\n')
			p++; /* the zone name */
		for (o = 0; o < FROG_MEM_ORDERS; o++) {
			long v = strtol(p, &end, 10);

			if (end == p)
				break;
			m->blocks[o] += v;
			p = end;
		}
	}
	for (o = FROG_MEM_ORDERS - 1; o >= 0; o--)
		if (m->blocks[o] > 0) {
			m->max_order = o;
			break;
		}
	return 0;
}

void frog_meminfo_line(const frog_meminfo_t *m, char *buf, size_t n)
{
	snprintf(buf, n, "free_kb=%ld avail_kb=%ld cached_kb=%ld max_order=%d o8=%ld o9=%ld o10=%ld "
		 "o11=%ld o12=%ld", m->free_kb, m->avail_kb, m->cached_kb, m->max_order, m->blocks[8],
		 m->blocks[9], m->blocks[10], m->blocks[11], m->blocks[12]);
}

int frog_mem_drop_caches(void)
{
#ifdef FROG_HOST
	return -ENOSYS; /* never the build host's caches (qemu-user, unit tests) */
#else
	int fd = open("/proc/sys/vm/drop_caches", O_WRONLY | O_CLOEXEC), r = 0;

	if (fd < 0)
		return -errno;
	if (write(fd, "3\n", 2) != 2)
		r = -errno;
	close(fd);
	return r;
#endif
}
