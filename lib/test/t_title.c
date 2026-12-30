/* SPDX-License-Identifier: MIT
 *
 * t_title.c: frog_title (ROM CRC rules, title database, art pack, display
 * titles) and frog_zip_stat.  The .db and .pak files are written here
 * from the format description in tools/artpack/README.md (an
 * independent writer: launcher/test checks the readers against
 * files from the real builder, artpack.py).
 */
#define _GNU_SOURCE
#include "ftest.h"
#include "frog_ab.h"
#include "frog_priv.h"
#include "frog_sys.h"
#include "frog_title.h"
#include "frog_zip.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- helpers ---- */

static void fill(uint8_t *p, size_t n, uint32_t seed)
{
	size_t i;

	for (i = 0; i < n; i++)
		p[i] = (uint8_t)(fx_rand(&seed) >> 13);
}

static void romcrc_chunked(int sys, const char *name, const uint8_t *d, size_t n, size_t step,
			   uint32_t *plain, uint32_t *full, int *hf)
{
	static frog_romcrc_t s;
	size_t pos = 0;

	frog_romcrc_init(&s, sys, name, n, d, n < 16 ? n : 16);
	while (pos < n) {
		size_t k = n - pos < step ? n - pos : step;

		frog_romcrc_feed(&s, d + pos, k);
		pos += k;
	}
	frog_romcrc_final(&s, plain, full, hf);
}

void t_title_hash(void)
{
	ft_current = "t_title_hash";
	/* the values of artpack.py name_hash() */
	CHECK(frog_title_hash("Tetris (World) (Rev 1)") == 0xd587e4da839dac46ull);
	CHECK(frog_title_hash("TETRIS (world) (REV 1)") == 0xd587e4da839dac46ull);
	CHECK(frog_title_hash("") == 0xcbf29ce484222325ull);
	CHECK(frog_title_hash("Tetris (World)") != frog_title_hash("Tetris (World) (Rev 1)"));
}

void t_title_romcrc(void)
{
	static uint8_t d[3 * 16384 + 512 + 7], de[3 * 16384];
	uint32_t p, f, p2, f2, want;
	int hf, hf2;
	size_t i, b;

	ft_current = "t_title_romcrc";
	fill(d, sizeof(d), 7);
	/* GB / GBA: whole file */
	frog_romcrc_mem(FROG_SYS_GB, "x.gb", d, 32768, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d, 32768) && f == p && hf == 0);
	frog_romcrc_mem(FROG_SYS_GBA, "x.gba", d, 1000, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d, 1000) && hf == 0);
	/* NES with an iNES header: plain skips 16 bytes, full is the file */
	memcpy(d, "NES\x1a", 4);
	frog_romcrc_mem(FROG_SYS_NES, "x.nes", d, 16 + 40960, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d + 16, 40960));
	CHECK(f == frog_crc32(0, d, 16 + 40960));
	CHECK(hf == 1);
	/* chunked in odd sizes, including chunks inside the header */
	for (b = 1; b < 40; b += 7) {
		romcrc_chunked(FROG_SYS_NES, "x.nes", d, 16 + 40960, b, &p2, &f2, &hf2);
		CHECK(p2 == p && f2 == f && hf2 == 1);
	}
	/* NES without the magic: whole file */
	d[0] = 'X';
	frog_romcrc_mem(FROG_SYS_NES, "x.nes", d, 40960, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d, 40960) && hf == 0);
	/* the magic on another system means nothing */
	memcpy(d, "NES\x1a", 4);
	frog_romcrc_mem(FROG_SYS_GB, "x.gb", d, 40960, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d, 40960) && hf == 0);
	/* SNES: 512 mod 1024 is a copier header */
	frog_romcrc_mem(FROG_SYS_SNES, "x.smc", d, 512 + 32768, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d + 512, 32768) && f == frog_crc32(0, d, 512 + 32768) && hf == 1);
	frog_romcrc_mem(FROG_SYS_SNES, "x.sfc", d, 32768, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d, 32768) && hf == 0);
	frog_romcrc_mem(FROG_SYS_SNES, "x.sfc", d, 32768 + 256, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d, 32768 + 256) && hf == 0);
	/* Genesis SMD: de-interleave 16 KiB blocks after the 512-byte header */
	for (b = 0; b < 3; b++)
		for (i = 0; i < 8192; i++) {
			de[b * 16384 + 2 * i] = d[512 + b * 16384 + 8192 + i];
			de[b * 16384 + 2 * i + 1] = d[512 + b * 16384 + i];
		}
	want = frog_crc32(0, de, 3 * 16384);
	frog_romcrc_mem(FROG_SYS_GENESIS, "x.smd", d, 512 + 3 * 16384, &p, &f, &hf);
	CHECK(p == want && f == frog_crc32(0, d, 512 + 3 * 16384) && hf == 1);
	for (b = 1000; b < 20000; b += 4093) {
		romcrc_chunked(FROG_SYS_GENESIS, "x.smd", d, 512 + 3 * 16384, b, &p2, &f2, &hf2);
		CHECK(p2 == want && f2 == f);
	}
	/* recognised by the header bytes 0xAA 0xBB without the extension */
	d[8] = 0xaa;
	d[9] = 0xbb;
	frog_romcrc_mem(FROG_SYS_GENESIS, "x.bin", d, 512 + 3 * 16384, &p, &f, &hf);
	CHECK(hf == 1);
	/* a plain .md (and a .bin without the marker) is hashed as it is */
	d[8] = 0;
	frog_romcrc_mem(FROG_SYS_GENESIS, "x.bin", d, 512 + 3 * 16384, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d, 512 + 3 * 16384) && hf == 0);
	frog_romcrc_mem(FROG_SYS_GENESIS, "x.md", d, 3 * 16384, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d, 3 * 16384) && hf == 0);
	/* Master System and Game Gear: 512 over whole 16 KiB banks is a header */
	frog_romcrc_mem(FROG_SYS_SMS, "x.sms", d, 512 + 3 * 16384, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d + 512, 3 * 16384) && f == frog_crc32(0, d, 512 + 3 * 16384) && hf == 1);
	romcrc_chunked(FROG_SYS_SMS, "x.sms", d, 512 + 3 * 16384, 100, &p2, &f2, &hf2);
	CHECK(p2 == p && f2 == f && hf2 == 1);
	frog_romcrc_mem(FROG_SYS_GG, "x.gg", d, 512 + 16384, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d + 512, 16384) && hf == 1);
	frog_romcrc_mem(FROG_SYS_SMS, "x.sms", d, 3 * 16384, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d, 3 * 16384) && hf == 0);
	/* 40 KiB and a half: not whole banks */
	frog_romcrc_mem(FROG_SYS_SMS, "x.sms", d, 40960 + 512, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d, 40960 + 512) && hf == 0);
	/* PC Engine: 512 over whole 8 KiB banks is a header */
	frog_romcrc_mem(FROG_SYS_PCE, "x.pce", d, 512 + 40960, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d + 512, 40960) && f == frog_crc32(0, d, 512 + 40960) && hf == 1);
	frog_romcrc_mem(FROG_SYS_PCE, "x.pce", d, 40960, &p, &f, &hf);
	CHECK(p == frog_crc32(0, d, 40960) && hf == 0);
}

void t_title_romcrc_file(void)
{
	static uint8_t d[200000], buf[4096];
	static frog_romcrc_file_t f;
	const char *dir = fx_tmpdir("title_file");
	char path[FROG_PATH_MAX];
	uint32_t p, fu, mp, mf;
	int hf, mhf, r, steps = 0;

	ft_current = "t_title_romcrc_file";
	fill(d, sizeof(d), 99);
	memcpy(d, "NES\x1a", 4);
	snprintf(path, sizeof(path), "%s/a.nes", dir);
	CHECK(fx_write(path, d, sizeof(d)) == 0);
	CHECK(frog_romcrc_file_open(&f, FROG_SYS_NES, path) == 0);
	while ((r = frog_romcrc_file_step(&f, buf, sizeof(buf))) == 1)
		steps++;
	CHECK_EQ(r, 0);
	CHECK_EQ(steps, (int)(sizeof(d) / sizeof(buf)));
	CHECK_EQ(f.fd, -1);
	frog_romcrc_final(&f.c, &p, &fu, &hf);
	frog_romcrc_mem(FROG_SYS_NES, "a.nes", d, sizeof(d), &mp, &mf, &mhf);
	CHECK(p == mp && fu == mf && hf == 1);
	CHECK(frog_romcrc_file_open(&f, FROG_SYS_NES, "/nonexistent/x.nes") == -ENOENT);
	CHECK(frog_romcrc_file_open(&f, FROG_SYS_NES, dir) < 0); /* a directory */
	/* empty file: done at once */
	snprintf(path, sizeof(path), "%s/e.gb", dir);
	CHECK(fx_write(path, d, 0) == 0);
	CHECK(frog_romcrc_file_open(&f, FROG_SYS_GB, path) == 0);
	CHECK_EQ(frog_romcrc_file_step(&f, buf, sizeof(buf)), 0);
	frog_romcrc_final(&f.c, &p, NULL, NULL);
	CHECK(p == 0);
}

/* ---- a .db writer (README.md format) ---- */

typedef struct {
	const char *name;
	uint32_t crc[2];
	const char *stem; /* extra name key, or NULL */
} dbent_t;

static int cmp_u32pair(const void *a, const void *b)
{
	const uint32_t *x = a, *y = b;

	return x[0] < y[0] ? -1 : x[0] > y[0] ? 1 : (x[1] > y[1]) - (x[1] < y[1]);
}

static int cmp_key(const void *a, const void *b)
{
	const uint32_t *x = a, *y = b;
	uint64_t kx = (uint64_t)x[1] << 32 | x[0], ky = (uint64_t)y[1] << 32 | y[0];

	return kx < ky ? -1 : kx > ky;
}

/* entries must be sorted by name (the name index is the position). */
static size_t write_db(uint8_t *out, const dbent_t *e, int n)
{
	uint32_t crcs[64][2], keys[64][3], noff[32];
	int nc = 0, nk = 0, i, k;
	size_t o, strs = 0;
	uint8_t *s;

	for (i = 0; i < n; i++) {
		for (k = 0; k < 2; k++)
			if (e[i].crc[k]) {
				crcs[nc][0] = e[i].crc[k];
				crcs[nc++][1] = (uint32_t)i;
			}
		for (k = 0; k < 2; k++) {
			const char *nm = k ? e[i].stem : e[i].name;
			uint64_t h;

			if (!nm)
				continue;
			h = frog_title_hash(nm);
			keys[nk][0] = (uint32_t)h;
			keys[nk][1] = (uint32_t)(h >> 32);
			keys[nk++][2] = (uint32_t)i;
		}
	}
	qsort(crcs, (size_t)nc, sizeof(crcs[0]), cmp_u32pair);
	qsort(keys, (size_t)nk, sizeof(keys[0]), cmp_key);
	o = 64;
	for (i = 0; i < nc; i++, o += 8) {
		frog_put_le32(out + o, crcs[i][0]);
		frog_put_le32(out + o + 4, crcs[i][1]);
	}
	for (i = 0; i < nk; i++, o += 12)
		for (k = 0; k < 3; k++)
			frog_put_le32(out + o + 4 * k, keys[i][k]);
	s = out + o + 4 * n;
	for (i = 0; i < n; i++) {
		noff[i] = (uint32_t)strs;
		memcpy(s + strs, e[i].name, strlen(e[i].name) + 1);
		strs += strlen(e[i].name) + 1;
	}
	for (i = 0; i < n; i++)
		frog_put_le32(out + o + 4 * i, noff[i]);
	memcpy(out, "FROGTDB1", 8);
	frog_put_le32(out + 8, 1);
	frog_put_le32(out + 12, FROG_SYS_NES);
	frog_put_le32(out + 16, 0x1234);
	frog_put_le32(out + 20, (uint32_t)n);
	frog_put_le32(out + 24, (uint32_t)nc);
	frog_put_le32(out + 28, (uint32_t)nk);
	frog_put_le32(out + 32, 64);
	frog_put_le32(out + 36, 64 + 8 * (uint32_t)nc);
	frog_put_le32(out + 40, 64 + 8 * (uint32_t)nc + 12 * (uint32_t)nk);
	frog_put_le32(out + 44, (uint32_t)(o + 4 * (size_t)n));
	frog_put_le32(out + 48, (uint32_t)strs);
	frog_put_le32(out + 52, (uint32_t)(o + 4 * (size_t)n + strs));
	frog_put_le32(out + 56, frog_crc32(0, out + 64, o + 4 * (size_t)n + strs - 64));
	frog_put_le32(out + 60, frog_crc32(0, out, 60));
	return o + 4 * (size_t)n + strs;
}

void t_title_db(void)
{
	static const dbent_t ents[] = {
		{ "Legend of Zelda, The (USA)", { 0x3fe272fb, 0x38027b14 }, NULL },
		{ "Super Mario Bros. (World)", { 0x3337ec46, 0xd445f698 }, NULL },
		{ "Tetris (World) (Rev 1)", { 0x46df91ad, 0 }, NULL },
		{ "Zoo (World) (Proto)", { 0x00000001, 0xffffffff },
		  "Zoo (World) (Proto) (Aftermarket) (Unl)" },
	};
	static uint8_t file[8192], arena[1024];
	const char *dir = fx_tmpdir("title_db");
	char path[FROG_PATH_MAX], name[128];
	frog_tdb_t db;
	size_t len = write_db(file, ents, 4), i;

	ft_current = "t_title_db";
	snprintf(path, sizeof(path), "%s/nes.db", dir);
	CHECK(fx_write(path, file, len) == 0);
	CHECK_EQ(frog_tdb_open(&db, path, arena, sizeof(arena), 1), 0);
	CHECK_EQ(db.n_names, 4);
	CHECK_EQ(db.n_crc, 7);
	CHECK_EQ(db.build_id, 0x1234);
	CHECK_EQ(frog_tdb_by_crc(&db, 0x3337ec46), 1);
	CHECK_EQ(frog_tdb_by_crc(&db, 0xd445f698), 1);
	CHECK_EQ(frog_tdb_by_crc(&db, 0x46df91ad), 2);
	CHECK_EQ(frog_tdb_by_crc(&db, 0x00000001), 3);
	CHECK_EQ(frog_tdb_by_crc(&db, 0xffffffff), 3);
	CHECK_EQ(frog_tdb_by_crc(&db, 0x00000000), -1);
	CHECK_EQ(frog_tdb_by_crc(&db, 0x46df91ae), -1);
	CHECK_EQ(frog_tdb_by_name(&db, "tetris (world) (rev 1)"), 2);
	CHECK_EQ(frog_tdb_by_name(&db, "Tetris (World)"), -1);
	CHECK_EQ(frog_tdb_by_name(&db, "Zoo (World) (Proto) (Aftermarket) (Unl)"), 3);
	CHECK_EQ(frog_tdb_by_name(&db, ""), -1);
	CHECK_EQ(frog_tdb_name(&db, 0, name, sizeof(name)), 0);
	CHECK_STR(name, "Legend of Zelda, The (USA)");
	CHECK_EQ(frog_tdb_name(&db, 3, name, sizeof(name)), 0);
	CHECK_STR(name, "Zoo (World) (Proto)");
	CHECK_EQ(frog_tdb_name(&db, 3, name, 5), -ENAMETOOLONG);
	CHECK_STR(name, "");
	CHECK_EQ(frog_tdb_name(&db, 4, name, sizeof(name)), -EINVAL);
	CHECK_EQ(frog_tdb_name(&db, -1, name, sizeof(name)), -EINVAL);
	frog_tdb_close(&db);
	CHECK_EQ(db.fd, -1);
	CHECK_EQ(frog_tdb_by_crc(&db, 0x3337ec46), -1); /* closed: no match */
	/* arena too small */
	CHECK_EQ(frog_tdb_open(&db, path, arena, 8 * 7 + 12 * 5 - 1, 0), -E2BIG);
	CHECK_EQ(db.fd, -1);
	CHECK_EQ(frog_tdb_open(&db, path, arena, 8 * 7 + 12 * 5, 0), 0);
	frog_tdb_close(&db);
	/* every single-byte corruption of the file is refused with verify
	 * (the header by its own CRC, the body by the body CRC); without
	 * verify, the header still is */
	for (i = 0; i < len; i++) {
		int r;

		file[i] ^= 0x40;
		CHECK(fx_write(path, file, len) == 0);
		r = frog_tdb_open(&db, path, arena, sizeof(arena), 1);
		if (r == 0)
			fprintf(stderr, "t_title_db: corruption at %zu accepted\n", i);
		CHECK(r == -EBADMSG);
		if (i < 64) {
			r = frog_tdb_open(&db, path, arena, sizeof(arena), 0);
			CHECK(r == -EBADMSG);
		}
		if (db.fd >= 0)
			frog_tdb_close(&db);
		file[i] ^= 0x40;
	}
	/* truncated / grown file: refused by the size field */
	CHECK(fx_write(path, file, len - 1) == 0);
	CHECK_EQ(frog_tdb_open(&db, path, arena, sizeof(arena), 0), -EBADMSG);
	file[len] = 0;
	CHECK(fx_write(path, file, len + 1) == 0);
	CHECK_EQ(frog_tdb_open(&db, path, arena, sizeof(arena), 0), -EBADMSG);
	CHECK_EQ(frog_tdb_open(&db, "/nonexistent/nes.db", arena, sizeof(arena), 0), -ENOENT);
}

/* frog_title_between(): called at least once for every 16 KiB that an open reads */
static int n_between;
static void count_between(void)
{
	n_between++;
}

void t_title_between(void)
{
	enum { N = 6000 }; /* 48 KB of checksums, 72 KB of names' hashes, 84 KB of names */
	static uint8_t file[300000];
	static uint32_t arena[(8 * N + 12 * N) / 4];
	const char *dir = fx_tmpdir("title_between");
	char path[FROG_PATH_MAX];
	uint32_t off_names = 64 + 20 * N, off_strs = off_names + 4 * N, len = off_strs + 10 * N;
	frog_tdb_t db;
	frog_pak_t p;
	int i;

	ft_current = "t_title_between";
	memcpy(file, "FROGTDB1", 8);
	frog_put_le32(file + 8, 1);
	frog_put_le32(file + 20, N);
	frog_put_le32(file + 24, N);
	frog_put_le32(file + 28, N);
	frog_put_le32(file + 32, 64);
	frog_put_le32(file + 36, 64 + 8 * N);
	frog_put_le32(file + 40, off_names);
	frog_put_le32(file + 44, off_strs);
	frog_put_le32(file + 48, 10 * N);
	frog_put_le32(file + 52, len);
	for (i = 0; i < N; i++) {
		frog_put_le32(file + 64 + 8 * i, (uint32_t)i * 3);
		frog_put_le32(file + 64 + 8 * i + 4, (uint32_t)i);
		frog_put_le32(file + off_names + 4 * i, (uint32_t)i * 10);
		snprintf((char *)file + off_strs + 10 * i, 10, "game %04d", i);
	}
	frog_put_le32(file + 56, frog_crc32(0, file + 64, len - 64));
	frog_put_le32(file + 60, frog_crc32(0, file, 60));
	snprintf(path, sizeof(path), "%s/nes.db", dir);
	CHECK(fx_write(path, file, len) == 0);
	CHECK_EQ(frog_tdb_open(&db, path, arena, sizeof(arena), 1), 0);
	CHECK_EQ(n_between, 0);
	frog_tdb_close(&db);
	frog_title_between(count_between);
	CHECK_EQ(frog_tdb_open(&db, path, arena, sizeof(arena), 0), 0);
	CHECK(n_between >= 20 * N / 16384);
	CHECK_EQ(memcmp(arena, file + 64, sizeof(arena)), 0);
	CHECK_EQ(frog_tdb_by_crc(&db, 3 * (N - 1)), N - 1);
	frog_tdb_close(&db);
	n_between = 0;
	CHECK_EQ(frog_tdb_open(&db, path, arena, sizeof(arena), 1), 0);
	CHECK(n_between >= (int)(len - 64) / 16384);
	frog_tdb_close(&db);
	/* an art pack: only its index is read, and only to be checked */
	memset(file, 0, 64);
	memcpy(file, "FROGPAK1", 8);
	frog_put_le32(file + 8, 1);
	frog_put_le32(file + 20, N);
	frog_put_le32(file + 32, 64);
	frog_put_le32(file + 36, 64 + 12 * N);
	frog_put_le32(file + 40, 64 + 12 * N);
	frog_put_le32(file + 56, frog_crc32(0, file + 64, 12 * N));
	frog_put_le32(file + 60, frog_crc32(0, file, 60));
	snprintf(path, sizeof(path), "%s/nes.pak", dir);
	CHECK(fx_write(path, file, 64 + 12 * N) == 0);
	n_between = 0;
	CHECK_EQ(frog_pak_open(&p, path, 1), 0);
	CHECK(n_between >= 12 * N / 16384);
	frog_pak_close(&p);
	frog_title_between(NULL);
}

/* Append a loose-match table (README.md "Loose match") to the .db of len
 * bytes in file: n x {hash, name index} sorted by hash, footer. */
static uint32_t loose_h(const char *key, char region)
{
	char k[128];
	size_t n = strlen(key);
	uint64_t h;

	memcpy(k, key, n);
	if (region) {
		k[n++] = 1;
		k[n++] = region;
	}
	k[n] = 0;
	h = frog_title_hash(k);
	return (uint32_t)(h ^ h >> 32);
}

static size_t add_loose(uint8_t *file, size_t len, uint32_t (*e)[2], int n)
{
	uint32_t strs = frog_get_le32(file + 48);
	int i;

	while (strs & 3) {
		file[len++] = 0;
		strs++;
	}
	qsort(e, (size_t)n, sizeof(e[0]), cmp_u32pair);
	for (i = 0; i < n; i++, len += 8) {
		frog_put_le32(file + len, e[i][0]);
		frog_put_le32(file + len + 4, e[i][1]);
	}
	frog_put_le32(file + len, strs);
	frog_put_le32(file + len + 4, (uint32_t)n);
	frog_put_le32(file + len + 8, 1);
	memcpy(file + len + 12, "FTDL", 4);
	len += 16;
	frog_put_le32(file + 48, strs + 8 * (uint32_t)n + 16);
	frog_put_le32(file + 52, (uint32_t)len);
	frog_put_le32(file + 56, frog_crc32(0, file + 64, len - 64));
	frog_put_le32(file + 60, frog_crc32(0, file, 60));
	return len;
}

/* file names as people have them, and the key and region letters of each */
void t_title_loose_key(void)
{
	static const struct {
		const char *name, *key, *reg;
	} t[] = {
		{ "Mortal Kombat II", "mortalkombat2", "" },
		{ "MORTAL KOMBAT 2", "mortalkombat2", "" },
		{ "Mortal_Kombat_II_(U)_[!]", "mortalkombat2", "u" },
		{ "Mega Man X", "megamanx", "" },
		{ "Mega Man X3 (USA)", "megamanx3", "u" },
		{ "Legend of Zelda, The - A Link to the Past (USA)", "legendofzeldaalinktopast", "u" },
		{ "The Legend of Zelda: A Link to the Past", "legendofzeldaalinktopast", "" },
		{ "Legend of Zelda, The - Link's Awakening", "legendofzeldalinksawakening", "" },
		{ "Bug's Life, A (Europe)", "bugslife", "e" },
		{ "A Bug\xe2\x80\x99s Life", "bugslife", "" },
		{ "Donkey Kong Country 2 - Diddy_s Kong Quest (E) (M3)", "donkeykongcountry2diddyskongquest", "e" },
		{ "Pok\xc3\xa9mon - Red Version (USA, Europe)", "pokemonredversion", "ue" },
		{ "POKE\xcc\x81MON Red Version", "pokemonredversion", "" },
		{ "Super Mario Brothers (JUE)", "supermariobros", "jue" },
		{ "Super Mario Bros. (JU) (PRG0) [!]", "supermariobros", "ju" },
		{ "Tom & Jerry", "tomjerry", "" },
		{ "Tom and Jerry (US)", "tomjerry", "u" },
		{ "Ghouls 'n Ghosts", "ghoulsghosts", "" },
		{ "Ghouls'n Ghosts (W) (REV01)", "ghoulsghosts", "w" },
		{ "Street Fighter II Turbo - Hyper Fighting", "streetfighter2turbohyperfighting", "" },
		{ "Final Fantasy VI v1.1", "finalfantasy6", "" },
		{ "Super Mario All-Stars + Super Mario World", "supermarioallstars+supermarioworld", "" },
		{ "Aladdin (1993)(Virgin)(EU-US)[a]", "aladdin", "eu" },
		{ "Game (En,Fr,De)", "game", "" },   /* languages, not regions */
		{ "Game (Beta) (Japan)", "game", "j" },
		{ "Mega Man (Unclosed", "megamanunclosed", "" },
		{ "The", "", "" },
		{ "", "", "" },
	};
	char key[128], reg[8], tiny[5];
	size_t i;

	ft_current = "t_title_loose_key";
	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		frog_title_loose(t[i].name, key, sizeof(key), reg, sizeof(reg));
		CHECK_STR(key, t[i].key);
		CHECK_STR(reg, t[i].reg);
	}
	frog_title_loose("Mortal Kombat", tiny, sizeof(tiny), NULL, 0); /* cut, not overrun */
	CHECK_STR(tiny, "mort");
}

void t_title_loose_db(void)
{
	static const dbent_t ents[] = {
		{ "Legend of Zelda, The (Europe)", { 1, 0 }, NULL },
		{ "Legend of Zelda, The (USA)", { 2, 0 }, NULL },
		{ "Super Mario World (USA)", { 3, 0 }, NULL },
		{ "007 Golden (USA)", { 4, 0 }, NULL },
		{ "10-Yard Fight (USA)", { 5, 0 }, NULL },
		{ "Kong - Trouble Ahead! (USA)", { 6, 0 }, NULL },
		{ "Turbo (USA)", { 7, 0 }, NULL },
		{ "Turbo (Europe)", { 8, 0 }, NULL },
	};
	uint32_t e[][2] = { { loose_h("legendofzelda", 0), 1 }, { loose_h("legendofzelda", 'e'), 0 },
			    { loose_h("supermarioworld", 0), 2 }, { loose_h("007golden", 0), 3 },
			    { loose_h("10yardfight", 0), 4 }, { loose_h("broken", 0), 77 },
			    /* "Kong" alone names it */
			    { loose_h("kongtroubleahead", 0), 5 }, { loose_h("kong", 0), 5 },
			    { loose_h("turbo", 0), 6 }, { loose_h("turbo", 'e'), 7 },
			    /* other games start with "Legend of Zelda" */
			    { loose_h("legendofzelda", '-'), 1 },
			    /* codes of a Game Boy Advance header; the last
			     * one lies there without being one */
			    { loose_h("AB1E", '#'), 4 }, { loose_h("AB E", '#'), 5 } };
	const int n_e = (int)(sizeof(e) / sizeof(e[0]));
	static const struct {
		const char *name;
		int idx;
	} t[] = {
		{ "legend of zelda", 1 }, { "Legend of Zelda, The (E)", 0 }, { "Legend of Zelda (J)", 1 },
		{ "Zelda", -1 }, { "Super Mario World (Kaizo Hack)", -1 }, { "Super Mario World [h1]", 2 },
		{ "012 Super Mario World (U)", 2 }, { "0123 - Super Mario World", 2 },
		{ "7. Super Mario World", 2 }, { "07 Super Mario World", 2 },
		{ "7 Super Mario World", -1 }, /* could be a title: "7 ..." */
		{ "007 Golden", 3 }, { "003 007 - Golden", 3 }, { "10-Yard Fight", 4 }, { "Yard Fight", -1 },
		{ "Broken", -1 }, { "012", -1 }, { "", -1 },
		{ "Kong - Trouble Ah", 5 }, { "Kong - Another One", -1 }, { "Kong", 5 },
		{ "012 Kong - Trouble Ah (U)", 5 },
		/* perhaps another game of the series */
		{ "Turbo - Hyper Edition", -1 }, { "Turbo - ", 6 },
		{ "Legend of Zelda - Hyper Edition", -1 }, { "12 - Turbo", 6 }, { "Go - Turbo", -1 },
	};
	static uint8_t file[8192], arena[1024], bad[8192];
	const char *dir = fx_tmpdir("title_loose");
	char path[FROG_PATH_MAX], name[128];
	frog_tdb_t db;
	size_t len = write_db(file, ents, 8), i, need = 8 * 8 + 12 * 8;

	ft_current = "t_title_loose_db";
	snprintf(path, sizeof(path), "%s/nes.db", dir);
	/* a database without the table: no loose match, everything else */
	CHECK(fx_write(path, file, len) == 0);
	CHECK_EQ(frog_tdb_open(&db, path, arena, sizeof(arena), 1), 0);
	CHECK_EQ(db.n_loose, 0);
	CHECK_EQ(frog_tdb_by_loose(&db, "Super Mario World"), -1);
	CHECK_EQ(frog_tdb_by_name(&db, "Super Mario World (USA)"), 2);
	frog_tdb_close(&db);
	len = add_loose(file, len, e, n_e);
	CHECK(fx_write(path, file, len) == 0);
	CHECK_EQ(frog_tdb_open(&db, path, arena, sizeof(arena), 1), 0);
	CHECK_EQ(db.n_loose, n_e);
	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		int idx = frog_tdb_by_loose(&db, t[i].name);

		if (idx != t[i].idx)
			fprintf(stderr, "t_title_loose_db: \"%s\" -> %d\n", t[i].name, idx);
		CHECK_EQ(idx, t[i].idx);
	}
	CHECK_EQ(frog_tdb_by_code(&db, (const uint8_t *)"AB1E96"), 4);
	CHECK_EQ(frog_tdb_by_code(&db, (const uint8_t *)"AB2E"), -1);
	CHECK_EQ(frog_tdb_by_code(&db, (const uint8_t *)"ab1e"), -1);
	CHECK_EQ(frog_tdb_by_code(&db, (const uint8_t *)"AB E"), -1);
	CHECK_EQ(frog_tdb_by_code(&db, (const uint8_t *)"\0\0\0"), -1);
	CHECK_EQ(frog_tdb_by_loose(&db, "AB1E"), -1); /* no title */
	CHECK_EQ(frog_tdb_by_crc(&db, 3), 2);
	CHECK_EQ(frog_tdb_name(&db, 4, name, sizeof(name)), 0);
	CHECK_STR(name, "10-Yard Fight (USA)");
	frog_tdb_close(&db);
	CHECK_EQ(frog_tdb_by_loose(&db, "Super Mario World"), -1); /* closed */
	CHECK_EQ(frog_tdb_by_code(&db, (const uint8_t *)"AB1E"), -1);
	/* no room for the table: the database works without it */
	CHECK_EQ(frog_tdb_open(&db, path, arena, need + 8 * (size_t)n_e - 1, 1), 0);
	CHECK_EQ(db.n_loose, 0);
	CHECK_EQ(frog_tdb_by_crc(&db, 3), 2);
	frog_tdb_close(&db);
	/* a footer that points anywhere else is no table (offset, count,
	 * version, magic) */
	for (i = 0; i < 4; i++) {
		memcpy(bad, file, len);
		bad[len - 16 + 4 * i] ^= 8;
		CHECK(fx_write(path, bad, len) == 0);
		CHECK_EQ(frog_tdb_open(&db, path, arena, sizeof(arena), 0), 0);
		CHECK_EQ(db.n_loose, 0);
		frog_tdb_close(&db);
	}
}

/* ---- a .pak writer ---- */

static size_t pak_blob(uint8_t *out, int w, int h, int ncol, int codec, uint32_t seed)
{
	static uint8_t idx[256 * 256];
	uint8_t *z;
	size_t zn, i;

	for (i = 0; i < (size_t)w * h; i++)
		idx[i] = (uint8_t)((fx_rand(&seed) >> 7) % (uint32_t)ncol);
	z = fx_deflate(idx, (size_t)w * h, &zn);
	frog_put_le32(out, (uint32_t)w | (uint32_t)h << 16);
	frog_put_le32(out + 4, (uint32_t)ncol | (uint32_t)codec << 16);
	for (i = 0; i < (size_t)ncol; i++) {
		out[8 + 2 * i] = (uint8_t)(0x1000 + i * 37);
		out[9 + 2 * i] = (uint8_t)((0x1000 + i * 37) >> 8);
	}
	memcpy(out + 8 + 2 * ncol, z, zn);
	free(z);
	return 8 + 2 * (size_t)ncol + zn;
}

/* images: 0 = 100x150, 1 = 144x192 full slot, 2 = 200x10 (too wide for
 * the slot), 3 = codec 9 (unknown); name keys and crc keys */
static size_t write_pak(uint8_t *out, size_t *blob_off)
{
	struct {
		int w, h, ncol, codec;
	} im[4] = { { 100, 150, 200, 1 }, { 144, 192, 3, 1 }, { 200, 10, 16, 1 }, { 10, 10, 4, 9 } };
	uint64_t names[3] = { frog_title_hash("Alpha (USA)"), frog_title_hash("Beta (Japan)"),
			      frog_title_hash("Gamma (Europe)") };
	uint32_t nimg[3] = { 0, 1, 2 }, crcs[3][2] = { { 5, 1 }, { 77, 0 }, { 0x80000000u, 3 } };
	size_t o = 64 + 12 * 4 + 12 * 3 + 8 * 3, i, j;

	/* names sorted by hash */
	for (i = 0; i < 3; i++)
		for (j = i + 1; j < 3; j++)
			if (names[j] < names[i]) {
				uint64_t t = names[i];
				uint32_t u = nimg[i];

				names[i] = names[j];
				nimg[i] = nimg[j];
				names[j] = t;
				nimg[j] = u;
			}
	for (i = 0; i < 4; i++) {
		size_t n = pak_blob(out + o, im[i].w, im[i].h, im[i].ncol, im[i].codec, (uint32_t)i + 1);

		blob_off[i] = o;
		frog_put_le32(out + 64 + 12 * i, (uint32_t)o);
		frog_put_le32(out + 68 + 12 * i, (uint32_t)n);
		frog_put_le32(out + 72 + 12 * i, frog_crc32(0, out + o, n));
		o += n;
	}
	for (i = 0; i < 3; i++) {
		frog_put_le64(out + 112 + 12 * i, names[i]);
		frog_put_le32(out + 120 + 12 * i, nimg[i]);
	}
	for (i = 0; i < 3; i++) {
		frog_put_le32(out + 148 + 8 * i, crcs[i][0]);
		frog_put_le32(out + 152 + 8 * i, crcs[i][1]);
	}
	memset(out, 0, 64);
	memcpy(out, "FROGPAK1", 8);
	frog_put_le32(out + 8, 1);
	frog_put_le32(out + 12, FROG_SYS_SNES);
	frog_put_le32(out + 16, 144u | 192u << 16);
	frog_put_le32(out + 20, 4);
	frog_put_le32(out + 24, 3);
	frog_put_le32(out + 28, 3);
	frog_put_le32(out + 32, 64);
	frog_put_le32(out + 36, 112);
	frog_put_le32(out + 40, 148);
	frog_put_le32(out + 56, frog_crc32(0, out + 64, 172 - 64));
	frog_put_le32(out + 60, frog_crc32(0, out, 60));
	return o;
}

void t_title_pak(void)
{
	static uint8_t file[300000], idx[256 * 256];
	static uint16_t box[144 * 192];
	const char *dir = fx_tmpdir("title_pak");
	char path[FROG_PATH_MAX];
	size_t boff[4], len, i, bad;
	frog_pak_t p;
	int x, y;
	const uint16_t BG = 0x1234;

	ft_current = "t_title_pak";
	len = write_pak(file, boff);
	snprintf(path, sizeof(path), "%s/snes.pak", dir);
	CHECK(fx_write(path, file, len) == 0);
	CHECK_EQ(frog_pak_open(&p, path, 1), 0);
	CHECK_EQ(p.n_img, 4);
	CHECK_EQ(p.slot_w, 144);
	CHECK_EQ(p.slot_h, 192);
	CHECK_EQ(frog_pak_find_name(&p, frog_title_hash("Alpha (USA)")), 0);
	CHECK_EQ(frog_pak_find_name(&p, frog_title_hash("beta (japan)")), 1);
	CHECK_EQ(frog_pak_find_name(&p, frog_title_hash("Gamma (Europe)")), 2);
	CHECK_EQ(frog_pak_find_name(&p, frog_title_hash("Delta")), -1);
	CHECK_EQ(frog_pak_find_crc(&p, 5), 1);
	CHECK_EQ(frog_pak_find_crc(&p, 77), 0);
	CHECK_EQ(frog_pak_find_crc(&p, 0x80000000u), 3);
	CHECK_EQ(frog_pak_find_crc(&p, 6), -1);
	/* image 0: 100x150 centred at (22,21) on BG, pixels = palette[index] */
	CHECK_EQ(frog_pak_decode(&p, 0, box, 144, 192, BG), 0);
	{
		uint32_t seed = 1;
		int ok = 1;

		for (i = 0; i < 100 * 150; i++)
			idx[i] = (uint8_t)((fx_rand(&seed) >> 7) % 200u);
		for (y = 0; y < 192; y++)
			for (x = 0; x < 144; x++) {
				uint16_t want = BG;

				if (x >= 22 && x < 122 && y >= 21 && y < 171)
					want = (uint16_t)(0x1000 + idx[(y - 21) * 100 + (x - 22)] * 37);
				if (box[y * 144 + x] != want)
					ok = 0;
			}
		CHECK(ok);
	}
	CHECK_EQ(frog_pak_decode(&p, 1, box, 144, 192, BG), 0);
	CHECK(box[0] != BG || box[144 * 192 - 1] != BG); /* full slot, no border */
	CHECK_EQ(frog_pak_decode(&p, 2, box, 144, 192, BG), -E2BIG);
	CHECK_EQ(frog_pak_decode(&p, 3, box, 144, 192, BG), -ENOTSUP);
	CHECK_EQ(frog_pak_decode(&p, 4, box, 144, 192, BG), -EINVAL);
	CHECK_EQ(frog_pak_decode(&p, 0, box, 99, 192, BG), -E2BIG);
	frog_pak_close(&p);
	/* any flipped byte of an image is caught by the image CRC */
	for (bad = 0, i = boff[0]; i < boff[1]; i += 97) {
		file[i] ^= 0x08;
		CHECK(fx_write(path, file, len) == 0);
		CHECK_EQ(frog_pak_open(&p, path, 1), 0);
		if (frog_pak_decode(&p, 0, box, 144, 192, BG) != -EBADMSG)
			bad++;
		frog_pak_close(&p);
		file[i] ^= 0x08;
	}
	CHECK_EQ(bad, 0);
	/* index corruption: refused with verify; header corruption always */
	file[120] ^= 1;
	CHECK(fx_write(path, file, len) == 0);
	CHECK_EQ(frog_pak_open(&p, path, 1), -EBADMSG);
	CHECK_EQ(frog_pak_open(&p, path, 0), 0);
	frog_pak_close(&p);
	file[120] ^= 1;
	file[20] ^= 1;
	CHECK(fx_write(path, file, len) == 0);
	CHECK_EQ(frog_pak_open(&p, path, 0), -EBADMSG);
	file[20] ^= 1;
	/* a truncated pack: the index fits, an image past the end is corrupt */
	CHECK(fx_write(path, file, boff[3] - 1) == 0);
	CHECK_EQ(frog_pak_open(&p, path, 1), 0);
	CHECK_EQ(frog_pak_decode(&p, 2, box, 144, 192, BG), -EBADMSG);
	CHECK_EQ(frog_pak_decode(&p, 0, box, 144, 192, BG), 0);
	frog_pak_close(&p);
	CHECK(fx_write(path, file, 100) == 0);
	CHECK_EQ(frog_pak_open(&p, path, 0), -EBADMSG);
	CHECK_EQ(frog_pak_find_crc(&p, 5), -1);
}

void t_title_names(void)
{
	char out[256];
	const char *tag;
	size_t tl;

	ft_current = "t_title_names";
	frog_title_display("Legend of Zelda, The - A Link to the Past (USA)", out, sizeof(out));
	CHECK_STR(out, "The Legend of Zelda - A Link to the Past");
	frog_title_display("Super Mario Bros. 3 (USA) (Rev 1)", out, sizeof(out));
	CHECK_STR(out, "Super Mario Bros. 3");
	frog_title_display("Addams Family, The (USA) [!]", out, sizeof(out));
	CHECK_STR(out, "The Addams Family");
	frog_title_display("Pokemon - Red Version (USA, Europe) (SGB Enhanced)", out, sizeof(out));
	CHECK_STR(out, "Pokemon - Red Version");
	frog_title_display("Dr. Mario (World)", out, sizeof(out));
	CHECK_STR(out, "Dr. Mario");
	frog_title_from_file("super_tilt_bro_E.nes", out, sizeof(out));
	CHECK_STR(out, "super tilt bro E");
	frog_title_from_file("Donkey Kong Country 2 - Diddy_s Kong Quest.smc", out, sizeof(out));
	CHECK_STR(out, "Donkey Kong Country 2 - Diddy's Kong Quest");
	frog_title_from_file("Ghouls _N Ghosts.gen", out, sizeof(out));
	CHECK_STR(out, "Ghouls 'N Ghosts");
	frog_title_from_file("Don_t Pull.gba", out, sizeof(out));
	CHECK_STR(out, "Don't Pull");
	frog_title_from_file("tigermoth-20210617-jamedition.gba", out, sizeof(out));
	CHECK_STR(out, "tigermoth-20210617-jamedition");
	frog_title_from_file("Kirby_s Adventure (USA)_v2.nes", out, sizeof(out));
	CHECK_STR(out, "Kirby's Adventure v2");
	frog_title_from_file("snake_my_game.gb", out, sizeof(out));
	CHECK_STR(out, "snake my game");
	frog_title_from_file("a_.gb", out, sizeof(out));
	CHECK_STR(out, "a");
	frog_title_from_file("_.gb", out, sizeof(out));
	CHECK_STR(out, "_");
	CHECK(frog_title_tag("Tetris (World) (Rev 1) [!]", 0, &tag, &tl) && tl == 7 &&
	      strncmp(tag, "(World)", tl) == 0);
	CHECK(frog_title_tag("Tetris (World) (Rev 1) [!]", 1, &tag, &tl) && tl == 7 &&
	      strncmp(tag, "(Rev 1)", tl) == 0);
	CHECK(frog_title_tag("Tetris (World) (Rev 1) [!]", 2, &tag, &tl) && tl == 3 &&
	      strncmp(tag, "[!]", tl) == 0);
	CHECK(!frog_title_tag("Tetris (World) (Rev 1) [!]", 3, &tag, &tl));
	CHECK(!frog_title_tag("Tetris (World", 0, &tag, &tl));
}

void t_title_zipstat(void)
{
	static uint8_t data[5000];
	const char *dir = fx_tmpdir("title_zip");
	char path[FROG_PATH_MAX], inner[64];
	uint8_t z[6000];
	uint32_t crc = 0, us = 0;
	size_t o = 0;
	const char *nm = "game.nes";
	uint16_t nl = 8;

	ft_current = "t_title_zipstat";
	fill(data, sizeof(data), 3);
	/* stored entry: local header + data + central directory + end */
	memcpy(z, "PK\3\4", 4);
	memset(z + 4, 0, 26);
	frog_put_le32(z + 14, frog_crc32(0, data, sizeof(data)));
	frog_put_le32(z + 18, sizeof(data));
	frog_put_le32(z + 22, sizeof(data));
	z[26] = (uint8_t)nl;
	memcpy(z + 30, nm, nl);
	memcpy(z + 30 + nl, data, sizeof(data));
	o = 30 + nl + sizeof(data);
	{
		size_t cd = o;

		memcpy(z + o, "PK\1\2", 4);
		memset(z + o + 4, 0, 42);
		frog_put_le32(z + o + 16, frog_crc32(0, data, sizeof(data)));
		frog_put_le32(z + o + 20, sizeof(data));
		frog_put_le32(z + o + 24, sizeof(data));
		z[o + 28] = (uint8_t)nl;
		memcpy(z + o + 46, nm, nl);
		o += 46 + nl;
		memcpy(z + o, "PK\5\6", 4);
		memset(z + o + 4, 0, 18);
		z[o + 8] = 1;
		z[o + 10] = 1;
		frog_put_le32(z + o + 12, (uint32_t)(o - cd));
		frog_put_le32(z + o + 16, (uint32_t)cd);
		o += 22;
	}
	snprintf(path, sizeof(path), "%s/g.zip", dir);
	CHECK(fx_write(path, z, o) == 0);
	{
		static const char *const exts[] = { ".nes", NULL };

		CHECK_EQ(frog_zip_stat(path, exts, inner, sizeof(inner), &us, &crc), 0);
		CHECK_STR(inner, "game.nes");
		CHECK_EQ(us, sizeof(data));
		CHECK(crc == frog_crc32(0, data, sizeof(data)));
		CHECK_EQ(frog_zip_stat("/nonexistent.zip", exts, NULL, 0, NULL, NULL), -ENOENT);
	}
}
