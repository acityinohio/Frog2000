// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SF2000 Linux frontend contributors (frog2k-linux-frontend,
// src/content.c); Frog2000: exact-size ROM mappings, zip entries inflated in
// place, extraction for path cores and the memory policy of content.h.
#define _GNU_SOURCE
#include "content.h"

#include "frog_hw.h"
#include "frog_sys.h"
#include "frog_zip.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

/* The largest ROM the player reads into memory (the Super NES core:
 * 8 MiB plus a copier header; Gambatte: 8 MiB). */
#define CONTENT_MEM_MAX (16u << 20)

void content_mem_mark(const char *stage, int to_stderr)
{
	frog_meminfo_t m;
	char line[200];

	if (!to_stderr && !frog_debug_enabled())
		return;
	(void)frog_meminfo(&m);
	frog_meminfo_line(&m, line, sizeof(line));
	frog_mark("mem stage=%s %s", stage, line);
	if (to_stderr)
		fprintf(stderr, "# mem stage=%s %s\n", stage, line);
}

static int drop_caches(const char *why, int to_stderr)
{
	int r;

	sync(); /* dirty pages are not dropped: write them first */
	r = frog_mem_drop_caches();
	frog_mark("mem drop_caches why=%s rc=%d", why, r);
	if (to_stderr)
		fprintf(stderr, "# mem drop_caches why=%s rc=%d\n", why, r);
	return r;
}

/* Power-cut leftovers of the SD fallback (content_extract). */
static void clean_sd_tmp(void)
{
	DIR *d = opendir(CONTENT_SD_TMP_DIR);
	struct dirent *e;
	char p[FROG_PATH_MAX];

	if (!d)
		return;
	while ((e = readdir(d)) != NULL) {
		if (e->d_name[0] == '.')
			continue;
		if ((size_t)snprintf(p, sizeof(p), "%s/%s", CONTENT_SD_TMP_DIR, e->d_name) < sizeof(p) &&
		    unlink(p) == 0)
			frog_mark("rom tmp removed leftover \"%s\"", p);
	}
	closedir(d);
}

size_t content_rom_size(const char *path, const char *const *zip_exts)
{
	struct stat st;
	uint32_t usize = 0;

	if (frog_is_zip(path))
		return frog_zip_find(path, zip_exts, NULL, 0, &usize) == 0 ? usize : 0;
	return stat(path, &st) == 0 && st.st_size > 0 ? (size_t)st.st_size : 0;
}

void content_prepare(int to_stderr, size_t rom_size)
{
	frog_meminfo_t m;

	clean_sd_tmp();
	content_mem_mark("start", to_stderr);
	if (frog_meminfo(&m) == 0 && !frog_mem_rom_fits(&m, rom_size)) {
		(void)drop_caches("init", to_stderr);
		content_mem_mark("dropped", to_stderr);
	}
}

static void rombuf_failed(size_t size)
{
	frog_mark("mem rombuf fail bytes=%zu order=%d: dropping caches", size, frog_mem_order_for(size));
	(void)drop_caches("rombuf", 0);
}

/* A CRC mismatch: once more from the card, without the page cache.  The
 * 7.1.4 SF2000 kernel's exception return writes 12 bytes into physical page
 * 0x013f0000 (arch/mips/kernel/entry.S), which is not reserved: a cached
 * page of the archive there reads back wrong until it is dropped. */
static void crc_failed(void)
{
	frog_mark("rom zip crc mismatch: dropping caches, reading again");
	(void)drop_caches("crc", 0);
}

int content_read(const char *path, void **data, size_t *size)
{
	struct stat st;
	void *buf;
	int fd, r;

	*data = NULL;
	*size = 0;
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
	    (uint64_t)st.st_size > CONTENT_MEM_MAX) {
		close(fd);
		return -EINVAL;
	}
	buf = frog_rombuf_alloc((size_t)st.st_size);
	if (!buf) {
		rombuf_failed((size_t)st.st_size);
		buf = frog_rombuf_alloc((size_t)st.st_size);
	}
	if (!buf) {
		close(fd);
		return -ENOMEM;
	}
	/* not through a lasting page cache: it would split the free 16 MiB
	 * block the core's own copy needs next (frog_zip.h) */
	r = frog_read_nocache(fd, buf, (size_t)st.st_size);
	close(fd);
	if (r) {
		frog_rombuf_free(buf, (size_t)st.st_size);
		return r;
	}
	*data = buf;
	*size = (size_t)st.st_size;
	return 0;
}

int content_unzip(const char *zip, const char *const *exts, void **data, size_t *size, char *inner,
		  size_t inner_n)
{
	uint32_t usize = 0;
	int r;

	*data = NULL;
	*size = 0;
	r = frog_zip_find(zip, exts, inner, inner_n, &usize);
	if (r)
		return r;
	if (!usize || usize > CONTENT_MEM_MAX)
		return -EINVAL;
	r = frog_zip_extract_rombuf(zip, exts, data, size, inner, inner_n);
	if (r == -ENOMEM) {
		rombuf_failed(usize);
		r = frog_zip_extract_rombuf(zip, exts, data, size, inner, inner_n);
	}
	if (r == -EBADMSG) {
		crc_failed();
		r = frog_zip_extract_rombuf(zip, exts, data, size, inner, inner_n);
	}
	return r;
}

void content_release(void *data, size_t size)
{
	frog_rombuf_free(data, size);
}

int content_extract(const char *zip, const char *const *exts, char *out, size_t out_n, char *inner,
		    size_t inner_n, int *on_sd)
{
	frog_meminfo_t m;
	uint32_t usize = 0;
	const char *ext, *dir = FROG_TMP_ROM_DIR;
	int r;

	*on_sd = 0;
	out[0] = 0;
	r = frog_zip_find(zip, exts, inner, inner_n, &usize);
	if (r)
		return r;
	if ((frog_meminfo(&m) == 0 && m.avail_kb >= 0 &&
	     (uint64_t)m.avail_kb * 1024u < 2u * (uint64_t)usize + CONTENT_RAM_MARGIN) ||
	    (frog_debug_enabled() && access(CONTENT_TEST_SD_FLAG, F_OK) == 0)) {
		dir = CONTENT_SD_TMP_DIR;
		*on_sd = 1;
	}
	if (frog_mkdirs(dir) < 0)
		return -errno;
	ext = strrchr(inner, '.');
	if ((size_t)snprintf(out, out_n, "%s/rom%s", dir, ext && !strchr(ext, '/') ? ext : "") >= out_n)
		return -ENAMETOOLONG;
	frog_mark("rom extract bytes=%u to=%s avail_kb=%ld", (unsigned)usize, *on_sd ? "sd" : "ram",
		  m.avail_kb);
	r = frog_zip_extract_to(zip, exts, out, inner, inner_n);
	if ((r == -ENOSPC || r == -ENOMEM) && !*on_sd) {
		/* RAM ran out after all: the card instead */
		dir = CONTENT_SD_TMP_DIR;
		*on_sd = 1;
		if (frog_mkdirs(dir) < 0)
			return -errno;
		snprintf(out, out_n, "%s/rom%s", dir, ext && !strchr(ext, '/') ? ext : "");
		frog_mark("rom extract retry to=sd");
		r = frog_zip_extract_to(zip, exts, out, inner, inner_n);
	}
	if (r == -EBADMSG) {
		crc_failed();
		r = frog_zip_extract_to(zip, exts, out, inner, inner_n);
	}
	return r;
}

/* ---- the core's allocations (content.h, docs/design.md §2) ----
 * build.sh links the player with --wrap=mmap,--wrap=mmap64: every mmap of
 * the process comes here first, the allocator's (nommu_new.cpp maps each
 * malloc and operator new), gpSP's JIT cache and PicoDrive's ROM buffer
 * included.  Only failures are recorded, nothing is changed. */
static volatile sig_atomic_t watch_on, watch_closed, watch_failures;
static volatile size_t watch_first_len;

void *__real_mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off);
void *__real_mmap64(void *addr, size_t len, int prot, int flags, int fd, long long off);
void *__wrap_mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off);
void *__wrap_mmap64(void *addr, size_t len, int prot, int flags, int fd, long long off);

static void watch_note(void *p, size_t len)
{
	if (p != MAP_FAILED || !watch_on)
		return;
	if (!watch_failures)
		watch_first_len = len;
	if (watch_failures < 1000000)
		watch_failures++;
}

void *__wrap_mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off)
{
	void *p = __real_mmap(addr, len, prot, flags, fd, off);

	watch_note(p, len);
	return p;
}

void *__wrap_mmap64(void *addr, size_t len, int prot, int flags, int fd, long long off)
{
	void *p = __real_mmap64(addr, len, prot, flags, fd, off);

	watch_note(p, len);
	return p;
}

void content_alloc_watch(int on)
{
	if (watch_closed)
		return;
	watch_on = on;
#ifdef FROG_HOST
	/* test hook (test/qemu/s14_bigrom.py phase "late"): one failed
	 * mapping of N bytes as the core starts, like gpSP's gamepak buffers
	 * on a fragmented device, which it tolerates (swap mode) */
	if (on && !watch_failures) {
		const char *v = getenv("FROG_HOST_ALLOC_FAIL");

		if (v && *v)
			watch_note(MAP_FAILED, (size_t)strtoul(v, NULL, 0));
	}
#endif
}

int content_alloc_watch_close(size_t *first_len)
{
	int n = watch_failures;

	if (first_len)
		*first_len = watch_first_len;
	watch_on = 0;
	watch_closed = 1;
	return n;
}

int content_alloc_failed(size_t *first_len)
{
	if (first_len)
		*first_len = watch_first_len;
	return watch_closed ? 0 : watch_failures;
}
