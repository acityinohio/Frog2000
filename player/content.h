/* SPDX-License-Identifier: MIT
 *
 * content.h: the player's ROM loading (content.c; docs/design.md §2 "Large ROMs and
 * memory", §6.10).
 *
 * Memory-loaded cores (Gambatte, QuickNES, Snes9x 2005) get the ROM in one
 * exact-size mapping (frog_rombuf_alloc): a plain file is read into it, a
 * zip entry is inflated straight into it.  Cores that need a path (gpSP,
 * PicoDrive) get a .zip extracted to a file: RAM (/tmp/frog2000) when the
 * entry and the core's copy fit in the available memory with a margin,
 * else the SD card
 * (/mnt/sd/system/cache/rom; removed at exit, and by the next player start
 * after a power cut; a cut in the middle of the write can also leave lost
 * clusters, free space only fsck reclaims, as any FAT write can:
 * os/README.md "The power switch").
 */
#ifndef FROG2000_PLAYER_CONTENT_H
#define FROG2000_PLAYER_CONTENT_H

#include <stddef.h>
#include <stdint.h>

/* SD fallback for extracted ROMs (path cores), one file at a time. */
#define CONTENT_SD_TMP_DIR FROG_SD "/system/cache/rom"
/* Test cards only (with /mnt/sd/system/frog2000-debug): this file sends every
 * extraction to the SD fallback, so QEMU can exercise it with 128 MiB. */
#define CONTENT_TEST_SD_FLAG FROG_SD "/system/frog2000-test-rom-sd"
/* A path core's entry goes to RAM when MemAvailable - 2 x size >= this:
 * the file and the core's own copy (PicoDrive reads it into a power-of-two
 * buffer; gpSP into its 1 MiB gamepak buffers, and keeps the file open
 * until unload, so an unlinked RAM file stays resident all session). */
#define CONTENT_RAM_MARGIN (16u << 20)

/* Memory marker "mem stage=<stage> free_kb=.. avail_kb=.. ..." (frog_mark;
 * also on stderr in bench mode so results files carry it). */
void content_mem_mark(const char *stage, int to_stderr);
/* Before retro_init: remove SD leftovers of a power cut, and free the page
 * cache unless frog_mem_rom_fits(rom_size) (a free 16 MiB block for core
 * init, two blocks of the ROM's order for our copy and the core's). */
void content_prepare(int to_stderr, size_t rom_size);
/* The ROM's size for content_prepare: the zip entry's, or the file's; 0
 * when unknown. */
size_t content_rom_size(const char *path, const char *const *zip_exts);
/* Plain ROM into an exact mapping, read past the page cache
 * (frog_read_nocache: cached pages of the ROM would split the free 16 MiB
 * block the core's own copy needs).  0, or a negative errno (-ENOMEM when
 * the buffer cannot be had even after dropping the page cache). */
int content_read(const char *path, void **data, size_t *size);
/* Zip entry into an exact mapping, as content_read. */
int content_unzip(const char *zip, const char *const *exts, void **data, size_t *size, char *inner,
		  size_t inner_n);
void content_release(void *data, size_t size);
/* Zip entry to a file for a path core: out gets "<dir>/rom<ext>" (RAM or
 * SD, see above); *on_sd says which.  0 or a negative errno; on error no
 * file is left. */
int content_extract(const char *zip, const char *const *exts, char *out, size_t out_n, char *inner,
		    size_t inner_n, int *on_sd);

/* Records failed mappings while on (player.c: retro_init, retro_load_game
 * and the first retro_run): a core whose allocation failed may go on and
 * crash on the NULL it got (Snes9x 2005 ignores S9xInitMemory's result;
 * gpSP's JIT cache; PicoDrive).  The player then reports "not enough
 * memory" for that crash instead of "the emulator crashed".  Failures that
 * a core tolerates are recorded too (gpSP maps up to 32 gamepak buffers of
 * 1 MiB and stops at the first that fails); they matter only if a crash
 * follows. */
void content_alloc_watch(int on);
/* Ends the window for good (player.c: after the first frame), returns the
 * failures it recorded (failures the core tolerated: the game runs) and
 * their first size.  From then on content_alloc_failed() is 0: a crash
 * later in the session is a crash ("The emulator crashed", 128 + signal),
 * not "not enough memory". */
int content_alloc_watch_close(size_t *first_len);
/* Failed mappings recorded in the window, 0 once it has closed
 * (async-signal-safe); first_len (optional) gets the size of the first. */
int content_alloc_failed(size_t *first_len);

#endif
