/* SPDX-License-Identifier: MIT
 *
 * frog_title.h: ROM identification for the launcher's game titles and box
 * art (docs/design.md §5.4).
 *
 *   /system/titles/<sys>.db   title database: ROM CRC-32 and No-Intro
 *                             names -> canonical No-Intro name (FROGTDB1)
 *   /system/art/<sys>.pak     optional art pack: pre-scaled 144x192 art,
 *                             keyed by the canonical name and by CRC-32
 *                             (FROGPAK1)
 * Both are built by tools/artpack from libretro-database's No-Intro
 * DATs and libretro-thumbnails; the formats are in
 * tools/artpack/README.md.  All integers are little endian.
 *
 * CRC rules (how the DATs define a ROM's checksum, frog_romcrc_*):
 *   gb, gbc, gba   CRC-32 of the whole file.
 *   nes            the DAT lists each game twice: the iNES/NES 2.0 file
 *                  (16-byte header included) and the headerless data.
 *                  A file starting "NES\x1a" gives plain = CRC of the data
 *                  after the 16-byte header (matches whatever header the
 *                  file carries) and full = CRC of the whole file.
 *   snes           headerless.  A size of 512 mod 1024 is a copier
 *                  header: plain = CRC after the first 512 bytes, full =
 *                  whole file.
 *   genesis        plain binary (.md/.bin/.gen).  A Super Magic Drive
 *                  file (.smd, or 512 mod 16384 bytes with 0xAA 0xBB at
 *                  offsets 8-9) is de-interleaved first (16 KiB blocks:
 *                  even bytes from the second 8 KiB, odd bytes from the
 *                  first), plain = CRC of the binary, full = whole file.
 *   sms, gg        headerless.  A size of 512 mod 16384 is a copier
 *                  header, as for snes.
 *   pce            headerless; a size of 512 mod 8192 is a copier header.
 * Look plain up first, then full (has_full).
 */
#ifndef FROG_TITLE_H
#define FROG_TITLE_H

#include <stddef.h>
#include <stdint.h>

#include "frog_sys.h"

#define FROG_TITLES_DIR  FROG_SYSTEM_DIR "/titles"  /* <sys>.db */
#define FROG_ARTPACK_DIR FROG_SYSTEM_DIR "/art"     /* <sys>.pak */
/* the launcher's ROM identity cache, <sys>.ids (A/B, FROG_AB_KIND_IDS),
 * alone in its folder like ui.dat */
#define FROG_IDCACHE_DIR FROG_SYSTEM_DIR "/cache"

/* FNV-1a 64 over the UTF-8 bytes, ASCII letters folded to lower case (the
 * name keys of both files). */
uint64_t frog_title_hash(const char *s);

/* ---- ROM CRC by the rules above ---- */
enum { FROG_CRC_PLAIN = 0, FROG_CRC_SKIP = 1, FROG_CRC_SMD = 2 };

typedef struct {
	int mode;        /* FROG_CRC_* */
	uint32_t skip;   /* header bytes not in plain (SKIP, SMD) */
	uint64_t pos;    /* bytes fed so far */
	uint32_t plain, full;
	uint32_t blk_fill;
	uint8_t blk[16384]; /* SMD block being de-interleaved */
} frog_romcrc_t;

/* head: the first bytes of the file (up to 16 used; may be shorter only
 * when the file is); name: the file name (".smd" extension); size: the
 * file size. */
void frog_romcrc_init(frog_romcrc_t *s, int sys, const char *name, uint64_t size,
		      const uint8_t *head, size_t head_len);
void frog_romcrc_feed(frog_romcrc_t *s, const void *data, size_t len);
/* has_full = 1 when full differs in meaning from plain (a header was
 * skipped or the file de-interleaved). */
void frog_romcrc_final(frog_romcrc_t *s, uint32_t *plain, uint32_t *full, int *has_full);
/* The whole computation over a buffer. */
void frog_romcrc_mem(int sys, const char *name, const void *data, size_t size, uint32_t *plain,
		     uint32_t *full, int *has_full);

/* Incremental computation over a file, a bounded amount per call, so a
 * caller with a UI never blocks on a 32 MiB ROM. */
typedef struct {
	frog_romcrc_t c;
	int fd;
	uint64_t size, pos, ahead; /* ahead: read ahead up to here */
} frog_romcrc_file_t;
int frog_romcrc_file_open(frog_romcrc_file_t *f, int sys, const char *path);
/* Read and hash at most buf_len bytes into buf.  Returns 1 while bytes
 * remain, 0 when done (then frog_romcrc_final(&f->c, ...)), or a negative
 * errno (the file is closed on error and when done). */
int frog_romcrc_file_step(frog_romcrc_file_t *f, void *buf, size_t buf_len);
void frog_romcrc_file_close(frog_romcrc_file_t *f);

/* ---- title database ---- */
typedef struct {
	int fd;
	uint32_t sys, build_id, n_names, n_crc, n_keys;
	uint32_t off_names, off_strs, strs_len;
	const uint32_t *crc;  /* n_crc x {crc, name index}, sorted by crc */
	const uint32_t *keys; /* n_keys x {hash lo, hash hi, name index}, sorted */
	uint32_t body_crc;    /* from the header: CRC of everything after it */
	const uint32_t *loose; /* n_loose x {hash, name index}, sorted by hash */
	uint32_t n_loose;     /* 0: a database without the loose match */
} frog_tdb_t;

/* Open path and load its lookup tables into arena (8 * n_crc +
 * 12 * n_keys bytes, and 8 * n_loose behind them when the database has the
 * loose match and they fit; the names stay on disk).  verify: also check the CRC
 * of the whole file (reads each byte once: the tables, then the rest).  Returns 0, -ENOENT, -EBADMSG (bad
 * magic, version, header or body CRC, offsets), -E2BIG (arena too small)
 * or another negative errno.  On failure db->fd is -1. */
int frog_tdb_open(frog_tdb_t *db, const char *path, void *arena, size_t arena_len, int verify);
void frog_tdb_close(frog_tdb_t *db);
/* Name index of a CRC / of a No-Intro name or ROM file name stem (any
 * letter case), or -1. */
int frog_tdb_by_crc(const frog_tdb_t *db, uint32_t crc);
int frog_tdb_by_name(const frog_tdb_t *db, const char *name);
/* The loose match (tools/artpack/README.md "Loose match"): the release a
 * file name (stem, no extension) most likely means when it is not written
 * exactly as No-Intro does ("Mortal Kombat II", "012 Super Mario World (U)
 * [!]", "Legend of Zelda, The - A Link to the Past").  Letter case,
 * punctuation, accents, articles, tags and II..XV against 2..15 do not
 * count; a region in the tags chooses among the releases.  -1: no such
 * title, several different games with that title, or a file that calls
 * itself a hack: then only the ROM's CRC can tell.  "X - Z" with a
 * cut-off Z stands for the game X - ... when only one starts that way.  A
 * guess: the caller checks it with the CRC.  No I/O but for "X - Z": the
 * read of one name. */
int frog_tdb_by_loose(const frog_tdb_t *db, const char *stem);
/* The game of the four letters at 0xAC of a Game Boy Advance ROM (code: at
 * least 4 bytes), or -1.  Changed games keep the letters of the original, so
 * this too is a guess that the CRC has to confirm.  No I/O. */
int frog_tdb_by_code(const frog_tdb_t *db, const uint8_t *code);
/* The key of the loose match ("" when nothing is left), and the letters of the regions named in
 * the tags (NULL: not wanted); for the tests. */
void frog_title_loose(const char *stem, char *key, size_t n, char *regions, size_t rn);
/* The canonical No-Intro name of index idx.  0 or a negative errno. */
int frog_tdb_name(const frog_tdb_t *db, int idx, char *out, size_t n);

/* ---- art pack ---- */
typedef struct {
	int fd;
	uint32_t sys, n_img, n_name, n_crc, off_img, off_name, off_crc;
	uint16_t slot_w, slot_h;
	uint64_t size;
	uint32_t build_id, idx_crc; /* from the header (idx_crc: of the index) */
} frog_pak_t;

/* Header check only (magic, version, header CRC, table bounds): the index
 * is read on demand.  verify: also check the index CRC. */
int frog_pak_open(frog_pak_t *p, const char *path, int verify);

/* fn is called between the reads of frog_tdb_open() and frog_pak_open(), at
 * least once for every 16 KiB: on a slow card a whole file takes some tenths
 * of a second, and the menu looks at the buttons meanwhile.  NULL: nothing
 * is called (as at the start). */
void frog_title_between(void (*fn)(void));
void frog_pak_close(frog_pak_t *p);
/* Image number for a canonical-name hash / a ROM CRC, or -1. */
int frog_pak_find_name(const frog_pak_t *p, uint64_t hash);
int frog_pak_find_crc(const frog_pak_t *p, uint32_t crc);
/* Decode image img centred into a box_w x box_h RGB565 box (stride box_w)
 * filled with bg.  The image's CRC is checked.  Returns 0, -EBADMSG
 * (corrupt), -E2BIG (larger than the box or than the decoder's buffers),
 * -ENOTSUP (unknown codec) or another negative errno.  Uses static buffers
 * (one caller at a time); no heap. */
int frog_pak_decode(const frog_pak_t *p, int img, uint16_t *out, int box_w, int box_h,
		    uint16_t bg);

/* ---- display titles ---- */
/* No-Intro name -> display title: "(...)"/"[...]" tags stripped, a ", The"
 * / ", A" before the end or before " - " moved to the front:
 * "Legend of Zelda, The - A Link to the Past (USA)" ->
 * "The Legend of Zelda - A Link to the Past". */
void frog_title_display(const char *nointro, char *out, size_t n);
/* File name of an unidentified ROM -> display title: as frog_display_name
 * (extension and tags stripped, article moved), and '_' read as a space,
 * or as an apostrophe where file names stand it in for one ("Diddy_s",
 * "Don_t", "Ghouls _N Ghosts"). */
void frog_title_from_file(const char *filename, char *out, size_t n);
/* The i-th "(...)"/"[...]" tag of name (brackets included) as a pointer
 * and length; 0 when there is no such tag. */
int frog_title_tag(const char *name, int i, const char **tag, size_t *len);

#endif
