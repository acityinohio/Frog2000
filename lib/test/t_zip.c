/* SPDX-License-Identifier: MIT
 *
 * t_zip.c: zip reading.  The archives are written here, entry by entry
 * (local header, data, central directory, end record), with stored and
 * deflated (stb_image_write's zlib, header and Adler-32 stripped) entries.
 */
#define _GNU_SOURCE
#include "ftest.h"
#include "frog_ab.h"
#include "frog_priv.h"
#include "frog_sys.h"
#include "frog_zip.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

typedef struct {
	const char *name;
	const uint8_t *data;
	size_t len;
	int method;      /* 0 stored, 8 deflate, other: written as is */
	uint16_t flags;
	int bad_crc;
	int corrupt;     /* flip bytes of the compressed stream */
} zent_t;

struct zbuf {
	uint8_t *p;
	size_t n;
};

static void put(struct zbuf *z, const void *d, size_t n)
{
	memcpy(z->p + z->n, d, n);
	z->n += n;
}

static void put16(struct zbuf *z, unsigned v)
{
	uint8_t b[2] = { (uint8_t)v, (uint8_t)(v >> 8) };

	put(z, b, 2);
}

static void put32(struct zbuf *z, uint32_t v)
{
	uint8_t b[4];

	frog_put_le32(b, v);
	put(z, b, 4);
}

/* Build a zip.  zip64 != 0 writes 0xFFFF entry counts (ZIP64 marker);
 * comment appends an archive comment. */
static int mkzip(const char *path, const zent_t *e, int n, int zip64, const char *comment)
{
	struct zbuf z;
	uint32_t offs[16], csz[16], crcs[16];
	uint8_t *cdata[16];
	size_t cd_start, cd_end;
	int i, r;

	z.p = malloc(4 << 20);
	z.n = 0;
	if (!z.p)
		return -ENOMEM;
	for (i = 0; i < n; i++) {
		size_t cl = e[i].len;

		cdata[i] = (uint8_t *)e[i].data;
		if (e[i].method == 8) {
			cdata[i] = fx_deflate(e[i].data, e[i].len, &cl);
			if (e[i].corrupt && cl > 8) {
				cdata[i][cl / 2] ^= 0xff;
				cdata[i][cl / 2 + 1] ^= 0x5a;
				cdata[i][0] ^= 0x06; /* invalid block type */
			}
		}
		csz[i] = (uint32_t)cl;
		crcs[i] = frog_crc32(0, e[i].data, e[i].len) ^ (e[i].bad_crc ? 1u : 0u);
		offs[i] = (uint32_t)z.n;
		put32(&z, 0x04034b50u);
		put16(&z, 20);
		put16(&z, e[i].flags);
		put16(&z, (unsigned)e[i].method);
		put16(&z, 0);
		put16(&z, 0);
		put32(&z, crcs[i]);
		put32(&z, csz[i]);
		put32(&z, (uint32_t)e[i].len);
		put16(&z, (unsigned)strlen(e[i].name));
		put16(&z, 4); /* a 4-byte extra field, to check data offsets */
		put(&z, e[i].name, strlen(e[i].name));
		put32(&z, 0xcafe0000u);
		put(&z, cdata[i], cl);
	}
	cd_start = z.n;
	for (i = 0; i < n; i++) {
		put32(&z, 0x02014b50u);
		put16(&z, 0x031e);
		put16(&z, 20);
		put16(&z, e[i].flags);
		put16(&z, (unsigned)e[i].method);
		put16(&z, 0);
		put16(&z, 0);
		put32(&z, crcs[i]);
		put32(&z, csz[i]);
		put32(&z, (uint32_t)e[i].len);
		put16(&z, (unsigned)strlen(e[i].name));
		put16(&z, 0);
		put16(&z, 3); /* entry comment */
		put16(&z, 0);
		put16(&z, 0);
		put32(&z, 0);
		put32(&z, offs[i]);
		put(&z, e[i].name, strlen(e[i].name));
		put(&z, "hey", 3);
		if (cdata[i] != e[i].data)
			free(cdata[i]);
	}
	cd_end = z.n;
	put32(&z, 0x06054b50u);
	put16(&z, 0);
	put16(&z, 0);
	put16(&z, zip64 ? 0xffff : (unsigned)n);
	put16(&z, zip64 ? 0xffff : (unsigned)n);
	put32(&z, (uint32_t)(cd_end - cd_start));
	put32(&z, (uint32_t)cd_start);
	put16(&z, comment ? (unsigned)strlen(comment) : 0);
	if (comment)
		put(&z, comment, strlen(comment));
	r = fx_write(path, z.p, z.n);
	free(z.p);
	return r;
}

static const char *const gb_exts[] = { ".gb", ".gbc", ".cgb", NULL };
static const char *const gbc_exts[] = { ".gbc", NULL };

struct t_sink {
	uint32_t crc;
	size_t total, max_chunk;
	int calls; /* < 0: fail the next call */
};

static int t_zip_sink(void *ctx, const void *d, size_t n)
{
	struct t_sink *k = ctx;

	if (k->calls < 0)
		return -EIO;
	k->crc = frog_crc32(k->crc, d, n);
	k->total += n;
	if (n > k->max_chunk)
		k->max_chunk = n;
	k->calls++;
	return 0;
}

/* Pages of path in the page cache (mincore), or -1. */
static long cached_pages(const char *path)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	long size = fx_size(path), n = 0, i, pages;
	unsigned char *vec;
	void *m;

	if (fd < 0 || size <= 0) {
		if (fd >= 0)
			close(fd);
		return -1;
	}
	pages = (size + 4095) / 4096;
	m = mmap(NULL, (size_t)size, PROT_READ, MAP_SHARED, fd, 0);
	vec = malloc((size_t)pages);
	if (m == MAP_FAILED || !vec || mincore(m, (size_t)size, vec) < 0)
		n = -1;
	for (i = 0; n >= 0 && i < pages; i++)
		n += vec[i] & 1;
	if (m != MAP_FAILED)
		munmap(m, (size_t)size);
	free(vec);
	close(fd);
	return n;
}

/* Reads path through the page cache (a plain read) and returns the pages
 * cached afterwards. */
static long warm(const char *path)
{
	static char b[65536];
	int fd = open(path, O_RDONLY | O_CLOEXEC);

	if (fd < 0)
		return -1;
	(void)fsync(fd); /* written pages: clean, so they can be dropped */
	while (read(fd, b, sizeof(b)) > 0)
		;
	close(fd);
	return cached_pages(path);
}

void t_zip(void)
{
	const char *dir = fx_tmpdir("zip");
	static uint8_t rom[300000], junk[1000];
	char path[1024], out[1024], name[256];
	uint32_t seed = 5, usize;
	void *data;
	size_t size, i;

	for (i = 0; i < sizeof(rom); i++)
		rom[i] = (uint8_t)(i % 251 < 120 ? i % 7 : fx_rand(&seed)); /* compressible */
	for (i = 0; i < sizeof(junk); i++)
		junk[i] = (uint8_t)fx_rand(&seed);

	/* stored */
	{
		zent_t e[] = { { "Game.GB", rom, 40000, 0, 0, 0, 0 } };

		snprintf(path, sizeof(path), "%s/stored.zip", dir);
		CHECK_EQ(mkzip(path, e, 1, 0, NULL), 0);
		CHECK_EQ(frog_zip_find(path, gb_exts, name, sizeof(name), &usize), 0);
		CHECK_STR(name, "Game.GB");
		CHECK_EQ(usize, 40000);
		CHECK_EQ(frog_zip_extract(path, gb_exts, &data, &size, name, sizeof(name)), 0);
		CHECK(size == 40000 && memcmp(data, rom, size) == 0);
		free(data);
	}
	/* deflate, behind macOS junk, a directory and a non-ROM entry */
	{
		zent_t e[] = {
			{ "__MACOSX/._Game.gbc", junk, 100, 8, 0, 0, 0 },
			{ "roms/._Game.gbc", junk, 200, 0, 0, 0, 0 },
			{ "roms/", junk, 0, 0, 0, 0, 0 },
			{ "readme.txt", junk, 300, 8, 0, 0, 0 },
			{ "roms/Pokemon Crystal.gbc", rom, sizeof(rom), 8, 0, 0, 0 },
			{ "second.gbc", junk, 10, 0, 0, 0, 0 },
		};

		snprintf(path, sizeof(path), "%s/deflate.zip", dir);
		CHECK_EQ(mkzip(path, e, 6, 0, "archive comment"), 0);
		CHECK_EQ(frog_zip_find(path, gbc_exts, name, sizeof(name), &usize), 0);
		CHECK_STR(name, "roms/Pokemon Crystal.gbc");
		CHECK_EQ(usize, sizeof(rom));
		CHECK_EQ(frog_zip_extract(path, gbc_exts, &data, &size, NULL, 0), 0);
		CHECK(size == sizeof(rom) && memcmp(data, rom, size) == 0);
		free(data);
		/* extract_to */
		snprintf(out, sizeof(out), "%s/rom.gbc", dir);
		CHECK_EQ(frog_zip_extract_to(path, gbc_exts, out, name, 8), 0);
		CHECK_STR(name, "roms/Po"); /* truncated to the buffer */
		CHECK_EQ(fx_size(out), (long)sizeof(rom));
		{
			uint8_t *back = malloc(sizeof(rom));
			size_t n = 0;

			CHECK(back && fx_read(out, back, sizeof(rom), &n) == 0);
			CHECK(back && n == sizeof(rom) && memcmp(back, rom, n) == 0);
			free(back);
		}
		/* nothing matches */
		{
			static const char *const none[] = { ".nes", NULL };

			CHECK_EQ(frog_zip_find(path, none, name, sizeof(name), &usize), -ENOENT);
			CHECK_EQ(frog_zip_extract(path, none, &data, &size, name, sizeof(name)), -ENOENT);
		}
	}
	/* CRC error (stored and deflated); extract_to leaves no file */
	{
		zent_t e1[] = { { "bad.gb", rom, 5000, 0, 0, 1, 0 } };
		zent_t e2[] = { { "bad.gb", rom, 50000, 8, 0, 1, 0 } };

		snprintf(path, sizeof(path), "%s/crc1.zip", dir);
		CHECK_EQ(mkzip(path, e1, 1, 0, NULL), 0);
		CHECK_EQ(frog_zip_extract(path, gb_exts, &data, &size, NULL, 0), -EBADMSG);
		snprintf(path, sizeof(path), "%s/crc2.zip", dir);
		CHECK_EQ(mkzip(path, e2, 1, 0, NULL), 0);
		CHECK_EQ(frog_zip_find(path, gb_exts, NULL, 0, &usize), 0); /* find does not inflate */
		CHECK_EQ(frog_zip_extract(path, gb_exts, &data, &size, NULL, 0), -EBADMSG);
		snprintf(out, sizeof(out), "%s/crc.gb", dir);
		CHECK_EQ(frog_zip_extract_to(path, gb_exts, out, NULL, 0), -EBADMSG);
		CHECK(!fx_exists(out));
	}
	/* corrupt deflate stream */
	{
		zent_t e[] = { { "c.gb", rom, 60000, 8, 0, 0, 1 } };

		snprintf(path, sizeof(path), "%s/corrupt.zip", dir);
		CHECK_EQ(mkzip(path, e, 1, 0, NULL), 0);
		CHECK_EQ(frog_zip_extract(path, gb_exts, &data, &size, NULL, 0), -EBADMSG);
	}
	/* unsupported: ZIP64, encryption, other methods */
	{
		zent_t e[] = { { "z.gb", rom, 100, 0, 0, 0, 0 } };
		zent_t enc[] = { { "z.gb", rom, 100, 0, 1, 0, 0 } };
		zent_t bz[] = { { "z.gb", rom, 100, 12, 0, 0, 0 } };

		snprintf(path, sizeof(path), "%s/z64.zip", dir);
		CHECK_EQ(mkzip(path, e, 1, 1, NULL), 0);
		CHECK_EQ(frog_zip_find(path, gb_exts, NULL, 0, &usize), -ENOTSUP);
		snprintf(path, sizeof(path), "%s/enc.zip", dir);
		CHECK_EQ(mkzip(path, enc, 1, 0, NULL), 0);
		CHECK_EQ(frog_zip_extract(path, gb_exts, &data, &size, NULL, 0), -ENOTSUP);
		snprintf(path, sizeof(path), "%s/bz.zip", dir);
		CHECK_EQ(mkzip(path, bz, 1, 0, NULL), 0);
		CHECK_EQ(frog_zip_extract(path, gb_exts, &data, &size, NULL, 0), -ENOTSUP);
	}
	/* not a zip, too short, missing */
	snprintf(path, sizeof(path), "%s/junk.zip", dir);
	CHECK_EQ(fx_write(path, junk, sizeof(junk)), 0);
	CHECK_EQ(frog_zip_find(path, gb_exts, NULL, 0, &usize), -EBADMSG);
	CHECK_EQ(fx_write(path, junk, 10), 0);
	CHECK_EQ(frog_zip_find(path, gb_exts, NULL, 0, &usize), -EBADMSG);
	snprintf(path, sizeof(path), "%s/missing.zip", dir);
	CHECK_EQ(frog_zip_find(path, gb_exts, NULL, 0, &usize), -ENOENT);
	CHECK_EQ(frog_zip_extract(path, gb_exts, &data, &size, NULL, 0), -ENOENT);
	/* empty stored entry */
	{
		zent_t e[] = { { "empty.gb", rom, 0, 0, 0, 0, 0 } };

		snprintf(path, sizeof(path), "%s/empty.zip", dir);
		CHECK_EQ(mkzip(path, e, 1, 0, NULL), 0);
		CHECK_EQ(frog_zip_extract(path, gb_exts, &data, &size, NULL, 0), 0);
		CHECK_EQ(size, 0);
		free(data);
	}
	/* large-ROM paths (frog_zip.h): exact mapping, streaming, memory info */
	{
		zent_t e[] = { { "big.gbc", rom, sizeof(rom), 8, 0, 0, 0 } };
		struct t_sink sk = { 0, 0, 0, 0 };
		frog_meminfo_t mi;
		char line[200];

		snprintf(path, sizeof(path), "%s/big.zip", dir);
		CHECK_EQ(mkzip(path, e, 1, 0, NULL), 0);
		data = NULL;
		CHECK_EQ(frog_zip_extract_rombuf(path, gbc_exts, &data, &size, name, sizeof(name)), 0);
		CHECK_STR(name, "big.gbc");
		CHECK(size == sizeof(rom) && data && memcmp(data, rom, size) == 0);
		frog_rombuf_free(data, size);
		CHECK_EQ(frog_zip_stream(path, gbc_exts, t_zip_sink, &sk, name, sizeof(name), &usize), 0);
		CHECK_EQ(usize, sizeof(rom));
		CHECK_EQ(sk.total, sizeof(rom));
		CHECK(sk.calls >= 2 && sk.max_chunk <= (128u << 10)); /* windowed */
		CHECK_EQ(sk.crc, frog_crc32(0, rom, sizeof(rom)));
		/* a sink error ends the stream with that error */
		sk.calls = -1;
		CHECK_EQ(frog_zip_stream(path, gbc_exts, t_zip_sink, &sk, NULL, 0, NULL), -EIO);
		/* a damaged stream: no mapping is left behind */
		{
			zent_t d[] = { { "big.gbc", rom, sizeof(rom), 8, 0, 0, 1 } };

			CHECK_EQ(mkzip(path, d, 1, 0, NULL), 0);
			data = (void *)1;
			CHECK(frog_zip_extract_rombuf(path, gbc_exts, &data, &size, NULL, 0) < 0);
			CHECK(data == NULL);
		}
		CHECK_EQ(frog_mem_order_for(4096), 0);
		CHECK_EQ(frog_mem_order_for(4u << 20), 10);
		CHECK_EQ(frog_mem_order_for((4u << 20) + 1), 11);
		CHECK_EQ(frog_mem_order_for((8u << 20) + 0x8200), 12);
		/* the load policy: units count larger blocks as several */
		{
			frog_meminfo_t f;
			int k;

			memset(&f, 0, sizeof(f));
			for (k = 0; k < FROG_MEM_ORDERS; k++)
				f.blocks[k] = 0;
			f.max_order = 12;
			f.blocks[12] = 1;
			f.blocks[11] = 1;
			CHECK_EQ(frog_mem_units(&f, 11), 3);
			CHECK_EQ(frog_mem_units(&f, 12), 1);
			CHECK_EQ(frog_mem_units(&f, 10), 6);
			CHECK(frog_mem_rom_fits(&f, 4u << 20));       /* order 11: 3 units */
			CHECK(!frog_mem_rom_fits(&f, 8u << 20));      /* order 12: 1 unit */
			f.blocks[12] = 2;
			CHECK(frog_mem_rom_fits(&f, 8u << 20));
			CHECK(frog_mem_rom_fits(&f, 0));
			f.max_order = 11;
			f.blocks[12] = 0;
			f.blocks[11] = 9;
			CHECK(!frog_mem_rom_fits(&f, 1u << 20));      /* no 16 MiB block */
			f.max_order = -1;
			CHECK(frog_mem_rom_fits(&f, 8u << 20));       /* unknown: go on */
		}
		/* which block frog_rombuf_alloc keeps whole (frog_zip.h) */
		{
			frog_meminfo_t f;
			int k;

			memset(&f, 0, sizeof(f));
			for (k = 0; k < FROG_MEM_ORDERS; k++)
				f.blocks[k] = 0;
			/* 8 MiB GBC late in a session: one 16 MiB block, an 8 MiB
			 * one: the buffer must take the 8 MiB block */
			f.max_order = 12;
			f.blocks[12] = 1;
			f.blocks[11] = 1;
			CHECK_EQ(frog_mem_hold_order(&f, 8u << 20), 12);
			/* only a 4 MiB block below: the buffer cannot use it */
			f.blocks[11] = 0;
			f.blocks[10] = 3;
			CHECK_EQ(frog_mem_hold_order(&f, 8u << 20), -1);
			/* two 16 MiB blocks: one stays whole anyway */
			f.blocks[11] = 1;
			f.blocks[12] = 2;
			CHECK_EQ(frog_mem_hold_order(&f, 8u << 20), -1);
			/* 4 MiB ROM (copy: order 11): only when the largest block
			 * is the one 8 MiB block, and a 4 MiB block exists */
			f.blocks[12] = 1;
			CHECK_EQ(frog_mem_hold_order(&f, 4u << 20), -1); /* 16 MiB splits to 8+4+4 */
			f.max_order = 11;
			f.blocks[12] = 0;
			f.blocks[11] = 1;
			f.blocks[10] = 1;
			CHECK_EQ(frog_mem_hold_order(&f, 4u << 20), 11);
			f.blocks[10] = 0;
			CHECK_EQ(frog_mem_hold_order(&f, 4u << 20), -1);
			/* the copy needs no larger block than the buffer: nothing */
			f.blocks[10] = 4;
			f.max_order = 12;
			f.blocks[12] = 1;
			CHECK_EQ(frog_mem_hold_order(&f, 3u << 20), -1);
			CHECK_EQ(frog_mem_hold_order(&f, 4096), -1);
			f.max_order = -1;
			CHECK_EQ(frog_mem_hold_order(&f, 8u << 20), -1);
		}
		/* execve's block (fs/binfmt_elf_nommu.c: PT_LOAD span + 128 KiB) */
		{
			unsigned char elf[52 + 3 * 32];
			char ep[600];
			int o = -1;

			memset(elf, 0, sizeof(elf));
			memcpy(elf, "\177ELF\1\1\1", 7);
			elf[16] = 3;                      /* ET_DYN */
			elf[28] = 52;                     /* e_phoff */
			elf[42] = 32;                     /* e_phentsize */
			elf[44] = 3;                      /* e_phnum */
			/* PT_LOAD text 0..0x1c58e0, PT_LOAD data 0x1d6000 + 0x59b770
			 * (a player with 5.6 MiB of .bss, PicoDrive's), a PT_GNU_STACK */
			elf[52] = 1;
			elf[52 + 20] = 0xe0; elf[52 + 21] = 0x58; elf[52 + 22] = 0x1c;
			elf[84] = 1;
			elf[84 + 9] = 0x60; elf[84 + 10] = 0x1d;
			elf[84 + 20] = 0x70; elf[84 + 21] = 0xb7; elf[84 + 22] = 0x59;
			elf[116] = 0x51; elf[117] = 0xe5; elf[118] = 0x74; elf[119] = 0x64;
			snprintf(ep, sizeof(ep), "%s/pie.elf", dir);
			CHECK_EQ(fx_write(ep, elf, sizeof(elf)), 0);
			CHECK_EQ(frog_mem_exec_order(ep), 11);  /* 7.4 MiB + 128 KiB: 8 MiB */
			/* Gambatte's player: 0x1e0cc0 + 128 KiB > 2 MiB: order 10 */
			elf[84 + 9] = 0x44; elf[84 + 10] = 0x11; elf[84 + 8] = 0x40;
			elf[84 + 20] = 0x80; elf[84 + 21] = 0xc8; elf[84 + 22] = 0x0c;
			CHECK_EQ(fx_write(ep, elf, sizeof(elf)), 0);
			CHECK_EQ(frog_mem_exec_order(ep), 10);
			elf[16] = 2;                      /* ET_EXEC: fixed, no block */
			CHECK_EQ(fx_write(ep, elf, sizeof(elf)), 0);
			CHECK_EQ(frog_mem_exec_order(ep), 0);
			elf[16] = 3;
			elf[4] = 2;                       /* ELFCLASS64 */
			CHECK_EQ(fx_write(ep, elf, sizeof(elf)), 0);
			CHECK_EQ(frog_mem_exec_order(ep), -ENOEXEC);
			CHECK_EQ(fx_write(ep, "#!/bin/sh\n", 10), 0);
			CHECK_EQ(frog_mem_exec_order(ep), -ENOEXEC);
			snprintf(ep, sizeof(ep), "%s/none.elf", dir);
			CHECK_EQ(frog_mem_exec_order(ep), -ENOENT);
			/* the host never looks at its own memory */
			CHECK_EQ(frog_mem_exec_prepare(ep, &o), 1);
			CHECK_EQ(o, -ENOENT);
		}
		CHECK_EQ(frog_meminfo(&mi), 0);
		CHECK(mi.free_kb > 0 && mi.avail_kb > 0);
		frog_meminfo_line(&mi, line, sizeof(line));
		CHECK(strncmp(line, "free_kb=", 8) == 0 && strstr(line, " max_order=") != NULL);
	}
	/* the system table's zip extensions are what the player passes */
	{
		zent_t e[] = { { "Sonic.md", rom, 1000, 8, 0, 0, 0 } };

		snprintf(path, sizeof(path), "%s/sonic.zip", dir);
		CHECK_EQ(mkzip(path, e, 1, 0, NULL), 0);
		CHECK_EQ(frog_zip_find(path, frog_systems[FROG_SYS_GENESIS].zip_exts, name,
				       sizeof(name), &usize), 0);
		CHECK_STR(name, "Sonic.md");
		CHECK_EQ(frog_zip_find(path, frog_systems[FROG_SYS_SNES].zip_exts, name, sizeof(name),
				       &usize), -ENOENT);
	}
	/* ROMs are read once: the page cache of the archive (and of a plain
	 * ROM, and of extract_to's output) does not stay (frog_zip.h; on the
	 * device a cached 8 MiB zip split the 16 MiB block the core's copy
	 * needed).  Needs a file system that keeps and drops a page cache;
	 * skipped (noted) where a dropped page stays cached. */
	{
		size_t big = 3u << 20;
		uint8_t *b = malloc(big);
		zent_t es[] = { { "big.gbc", NULL, 0, 0, 0, 0, 0 } };
		zent_t ed[] = { { "big.gbc", NULL, 0, 8, 0, 0, 0 } };
		char zs[1024], zd[1024], plain[1024];
		long pages = (long)(big / 4096), w, c;
		int fd;

		CHECK(b != NULL);
		for (i = 0; b && i < big; i++)
			b[i] = (uint8_t)fx_rand(&seed); /* incompressible: a big archive */
		es[0].data = ed[0].data = b;
		es[0].len = ed[0].len = big;
		snprintf(zs, sizeof(zs), "%s/nc-stored.zip", dir);
		snprintf(zd, sizeof(zd), "%s/nc-deflate.zip", dir);
		snprintf(plain, sizeof(plain), "%s/nc-plain.gbc", dir);
		snprintf(out, sizeof(out), "%s/nc-out.gbc", dir);
		CHECK_EQ(mkzip(zs, es, 1, 0, NULL), 0);
		CHECK_EQ(mkzip(zd, ed, 1, 0, NULL), 0);
		CHECK_EQ(fx_write(plain, b, big), 0);
		w = warm(plain);
		fd = open(plain, O_RDONLY | O_CLOEXEC); /* can this file system drop? */
		if (fd >= 0)
			(void)posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
		c = cached_pages(plain);
		if (fd >= 0)
			close(fd);
		if (w < pages * 9 / 10 || c < 0 || c > pages / 20) {
			fprintf(stderr, "     t_zip: page-cache checks skipped (cached %ld of %ld pages "
				"after a read, %ld after DONTNEED)\n", w, pages, c);
		} else {
			/* plain ROM: frog_read_nocache */
			CHECK(warm(plain) >= pages * 9 / 10);
			fd = open(plain, O_RDONLY | O_CLOEXEC);
			data = malloc(big);
			CHECK(fd >= 0 && data && frog_read_nocache(fd, data, big) == 0);
			CHECK(data && memcmp(data, b, big) == 0);
			if (fd >= 0)
				close(fd);
			free(data);
			CHECK(cached_pages(plain) <= pages / 20);
			fd = open(plain, O_RDONLY | O_CLOEXEC);
			data = malloc(big + 1);
			CHECK(fd >= 0 && data && frog_read_nocache(fd, data, big + 1) == -EIO); /* short */
			if (fd >= 0)
				close(fd);
			free(data);
			/* stored and deflated entries into a ROM buffer, a stream */
			CHECK(warm(zs) >= pages * 9 / 10);
			data = NULL;
			CHECK_EQ(frog_zip_extract_rombuf(zs, gbc_exts, &data, &size, NULL, 0), 0);
			CHECK(data && size == big && memcmp(data, b, big) == 0);
			frog_rombuf_free(data, size);
			CHECK(cached_pages(zs) <= pages / 20);
			CHECK(warm(zd) >= pages * 9 / 10);
			data = NULL;
			CHECK_EQ(frog_zip_extract_rombuf(zd, gbc_exts, &data, &size, NULL, 0), 0);
			CHECK(data && size == big && memcmp(data, b, big) == 0);
			frog_rombuf_free(data, size);
			CHECK(cached_pages(zd) <= pages / 20);
			{
				struct t_sink sk = { 0, 0, 0, 0 };

				CHECK(warm(zd) >= pages * 9 / 10);
				CHECK_EQ(frog_zip_stream(zd, gbc_exts, t_zip_sink, &sk, NULL, 0, NULL), 0);
				CHECK_EQ(sk.crc, frog_crc32(0, b, big));
				CHECK(cached_pages(zd) <= pages / 20);
			}
			/* find and stat: the central directory's pages do not stay */
			CHECK(warm(zd) >= pages * 9 / 10);
			CHECK_EQ(frog_zip_find(zd, gbc_exts, NULL, 0, &usize), 0);
			CHECK(cached_pages(zd) <= pages / 20);
			CHECK(warm(zd) >= pages * 9 / 10);
			CHECK_EQ(frog_zip_stat(zd, gbc_exts, NULL, 0, &usize, NULL), 0);
			CHECK(cached_pages(zd) <= pages / 20);
			/* extract_to: neither the archive nor the written file stays */
			CHECK(warm(zs) >= pages * 9 / 10);
			CHECK_EQ(frog_zip_extract_to(zs, gbc_exts, out, NULL, 0), 0);
			CHECK(cached_pages(zs) <= pages / 20);
			CHECK(cached_pages(out) <= pages / 20);
			data = malloc(big);
			CHECK(data && fx_read(out, data, big, &size) == 0 && size == big &&
			      memcmp(data, b, big) == 0);
			free(data);
		}
		unlink(zs);
		unlink(zd);
		unlink(plain);
		unlink(out);
		free(b);
	}
}
