/* SPDX-License-Identifier: MIT
 *
 * frog_zip.h: read one ROM out of a .zip (stored or deflated), and the
 * memory helpers that ROM loading needs on the NOMMU kernel.
 *
 * Parses the end-of-central-directory record and the central directory
 * (ZIP64 is not supported), picks the first entry whose name ends in one of
 * exts (case-insensitive; macOS "__MACOSX/" and "._" entries are skipped),
 * inflates it with a streaming decoder (the compressed data is read from the
 * file 16 KiB at a time; no copy of it is held in memory) and checks its
 * CRC-32.
 *
 * Why the memory rules below (docs/design.md §2 "Large ROMs and memory"): on the
 * NOMMU kernel every mapping is one physically contiguous run of pages, and
 * mm/nommu.c takes it from the buddy allocator as a block of
 * 2^ceil(log2(pages)) pages before trimming the excess.  A malloc() of
 * 4 MiB through the players' allocator (a 16-byte header in front of every
 * mapping) is 4 MiB + 4 KiB, so it needs a free, aligned 8 MiB block; an
 * exact 4 MiB mapping needs a 4 MiB block.  After a long session the page
 * cache leaves the free memory in small pieces and nothing moves pages back
 * together (no compaction without an MMU), so large blocks run out first.
 */
#ifndef FROG_ZIP_H
#define FROG_ZIP_H

#include <stddef.h>
#include <stdint.h>

/* Find the entry; returns 0 and fills inner_name/size, or a negative errno. */
int frog_zip_find(const char *zip_path, const char *const *exts, char *inner_name, size_t n,
		  uint32_t *uncompressed_size);
/* As frog_zip_find, plus the entry's CRC-32 as the central directory
 * records it (no data is read: the launcher's ROM identification). */
int frog_zip_stat(const char *zip_path, const char *const *exts, char *inner_name, size_t n,
		  uint32_t *uncompressed_size, uint32_t *crc);
/* Extract it into a malloc'd buffer (caller frees). */
int frog_zip_extract(const char *zip_path, const char *const *exts, void **data_out,
		     size_t *size_out, char *inner_name, size_t n);
/* Extract it into a ROM buffer: frog_rombuf_alloc() of exactly the entry's
 * size, released with frog_rombuf_free(data, size).  That buffer is the
 * only large allocation. */
int frog_zip_extract_rombuf(const char *zip_path, const char *const *exts, void **data_out,
			    size_t *size_out, char *inner_name, size_t n);
/* Extract it to out_path (written with O_TRUNC; used for cores that need a
 * file path: gpSP), streaming through a 128 KiB window: no
 * buffer of the ROM's size.  out_path's directory must exist.  The file is
 * removed again on any error. */
int frog_zip_extract_to(const char *zip_path, const char *const *exts, const char *out_path,
			char *inner_name, size_t n);
/* Stream the entry's bytes to sink, in order, in chunks of at most 128 KiB.
 * The CRC-32 is checked after the last chunk: on -EBADMSG the sink has seen
 * data that must be thrown away.  A sink returning nonzero stops the
 * extraction and frog_zip_stream returns that value.  size_out (optional)
 * gets the entry's size from the central directory before the first chunk
 * is read (also on errors after the entry was found). */
typedef int (*frog_zip_sink_fn)(void *ctx, const void *data, size_t len);
int frog_zip_stream(const char *zip_path, const char *const *exts, frog_zip_sink_fn sink, void *ctx,
		    char *inner_name, size_t n, uint32_t *size_out);

/* ---- memory for ROM images (NOMMU) ---- */

/* Every reader above drops the page cache of the archive as it reads
 * (POSIX_FADV_DONTNEED per 256 KiB, the whole file at the end; find and
 * stat drop the central directory's pages they read) and
 * frog_zip_extract_to writes the output back and drops it every MiB: a
 * page-cache page is a movable allocation the kernel takes from the
 * largest free block of another migrate type when the movable lists are
 * empty, so an 8 MiB ROM read through the cache split the free 16 MiB
 * block the core's own copy needed next (frog_zip.c, docs/design.md §2).
 * frog_read_nocache: size bytes of fd from offset 0 into buf the same way;
 * 0, -errno or -EIO (short file).  frog_cache_drop: POSIX_FADV_DONTNEED of
 * [off, off + len) (len 0: to the end); errors ignored. */
int frog_read_nocache(int fd, void *buf, size_t size);
void frog_cache_drop(int fd, uint64_t off, uint64_t len);

/* One anonymous mapping of size rounded up to whole pages and nothing more:
 * on NOMMU the smallest buddy block that holds it (an exact 4 MiB ROM needs
 * a 4 MiB block, not 8 MiB).  Zero-filled.  NULL and errno = ENOMEM on
 * failure.  On the device, when frog_mem_hold_order() names a block, that
 * one free block is mapped (held) while the buffer is mapped and unmapped
 * right after, so the buffer does not split it. */
void *frog_rombuf_alloc(size_t size);
void frog_rombuf_free(void *p, size_t size);

/* Free memory as the buddy allocator sees it (/proc/meminfo and
 * /proc/buddyinfo, summed over zones).  Fields are -1 when unknown. */
#define FROG_MEM_ORDERS 14
typedef struct {
	long free_kb, avail_kb, cached_kb;
	int max_order;                    /* largest order with a free block */
	long blocks[FROG_MEM_ORDERS];     /* free blocks per order */
} frog_meminfo_t;
int frog_meminfo(frog_meminfo_t *m);
/* "free_kb=.. avail_kb=.. cached_kb=.. max_order=.. o8=.. o9=.. o10=..
 * o11=.. o12=.." (o8..o12: free 1, 2, 4, 8, 16 MiB blocks). */
void frog_meminfo_line(const frog_meminfo_t *m, char *buf, size_t n);
/* The buddy order an exact mapping of size bytes needs (4 KiB pages). */
int frog_mem_order_for(size_t size);
/* Free blocks of 2^order pages; a larger free block counts as several. */
long frog_mem_units(const frog_meminfo_t *m, int order);
/* Room to load a ROM of rom_size bytes in one go: a free 16 MiB block
 * (Gambatte's copy of an 8 MiB GBC ROM is 8 MiB + up to 64 KiB; the Super NES
 * core takes the size of the file and 24 KiB, the Genesis core the size and
 * 576 KiB, 8 MiB for a game of 4, so for those and for small ROMs this is
 * conservative: a page-cache drop more than needed, never a refusal) and FROG_MEM_ROM_COPIES blocks of the
 * ROM's order (with FROG_MEM_ROM_SLACK), for the loader's copy and the
 * core's own.  Two, not one: an unmovable allocation the kernel cannot
 * serve from its own free list steals the largest free block of another
 * migrate type, so an 8 MiB ROM buffer can split the only 16 MiB block
 * that Gambatte's 8 MiB + 64 KiB copy then needs.  1 when unknown. */
#define FROG_MEM_ROM_COPIES 2
#define FROG_MEM_ROM_SLACK  (64u << 10)
#define FROG_MEM_WANT_ORDER 12
int frog_mem_rom_fits(const frog_meminfo_t *m, size_t rom_size);
/* The block frog_rombuf_alloc must keep whole while it maps a buffer of len
 * bytes, as a buddy order, or -1 for none.  The core's own copy of the ROM
 * (len + FROG_MEM_ROM_SLACK) comes next and needs a block of order
 * need = frog_mem_order_for(len + FROG_MEM_ROM_SLACK).  An unmovable
 * request the kernel cannot serve from its own free list takes the largest
 * free block of another migrate type (__rmqueue_claim), so the buffer may
 * split the only block of order need (8 MiB GBC: the only 16 MiB block, and
 * Gambatte's 8 MiB + 64 KiB copy then fails).  That matters only when the
 * largest free block is of order need, there is exactly one, and a smaller
 * block (order frog_mem_order_for(len) .. need - 1) can take the buffer:
 * then that order is returned.  A larger block, or a second one, leaves a
 * piece of order need whole; nothing is held then (holding zero-fills the
 * block: 16 MiB is some 20-40 ms of memset on the device). */
int frog_mem_hold_order(const frog_meminfo_t *m, size_t len);
/* The buddy order execve() of exe needs on the SF2000 kernel
 * (fs/binfmt_elf_nommu.c: a static PIE is one mapping of its PT_LOAD span
 * plus a 128 KiB stack, taken after the point of no return; without a free
 * block of that order the new program dies with SIGSEGV before main).
 * The players need order 10 (a 4 MiB block), QuickNES's order 9; the one
 * of PicoDrive, which the card had first, needed order 11.
 * 0 for a fixed-address ELF (no allocation), -errno or -ENOEXEC. */
int frog_mem_exec_order(const char *exe);
/* Before execve(exe): 1 when a free block of frog_mem_exec_order(exe)
 * exists, after dropping the page cache if there was none; 0 when there is
 * none even then (the caller reports "not enough memory" instead of
 * starting a program that would die before main).  1 when unknown.
 * order_out (optional) gets the order or the negative errno.  FROG_HOST
 * builds never look at the host's memory: 1, or 0 when the environment has
 * FROG_HOST_EXEC_NOMEM (tests). */
int frog_mem_exec_prepare(const char *exe, int *order_out);
/* Write "3" to /proc/sys/vm/drop_caches: the clean page cache, dentries and
 * inodes are freed (dirty pages are not), so the buddy allocator can merge
 * the pages into large blocks again.  0 or -errno. */
int frog_mem_drop_caches(void);

#endif
