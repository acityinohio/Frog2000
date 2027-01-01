/* SPDX-License-Identifier: MIT
 *
 * frog_ab.h: A/B save container.
 *
 * One file per game and kind.  Layout: half A at offset 0, half B at offset
 * H, where H = 512 + cap rounded up to 4096 and cap is the payload capacity
 * chosen when the file is created.  Each half = 512-byte header + payload.
 *
 * Header (little endian, zero padded to 512 bytes):
 *   0  char  magic[8]      "FROGAB01"
 *   8  u32   version       1
 *  12  u32   kind          FROG_AB_KIND_*
 *  16  u32   system        frog_sys_t
 *  20  u32   core_abi      per-core state layout version (0 for SRAM/UI)
 *  24  char  core[16]      frog_sys.h save_core, the core the system had first,
 *                          e.g. "snes9x2005" for the Super NES
 *  40  u64   seq           sequence number, higher is newer
 *  48  u32   payload_len
 *  52  u32   payload_crc   CRC-32 (IEEE) of the payload
 *  56  u32   cap           payload capacity of each half
 *  60  u32   rom_size      ROM identity: file size ...
 *  64  u32   rom_crc       ... and CRC-32 of its first and last 64 KiB
 *  68  char  name[64]      display name, informational
 * 508  u32   header_crc    CRC-32 of bytes 0..507
 *
 * The SD is mounted MS_LAZYTIME | MS_NOATIME | MS_DIRSYNC (docs/design.md §3.2).
 * Only creation ever writes the file's directory entry; after that the
 * file's size and cluster chain never change, so fdatasync covers payload
 * and header, and the mtime stays in memory (lazytime) instead of
 * rewriting the directory sector shared with sibling files (hw review 4).
 *
 * Create: write the whole file under "<path>.new" (half A = the first save,
 * seq 1; the rest zeros), fsync its directory (commits the new FAT chain:
 * this kernel's FAT fsync writes the file's directory entry before the FAT,
 * and a cut between the two left a size past a short chain, which the next
 * truncate turns into "deleting FAT entry beyond EOF" and a read-only card),
 * fsync it, then rename() it to <path> (DIRSYNC makes the rename durable).
 * (Libraries before 2026-12 created an all-zero file and saved into it in
 * place; such a file is still saved in place.)
 * cap is chosen at creation (frog_sram_cap, or serialize_size for states).
 * Grow: a payload larger than cap is written into a fresh "<path>.new"
 * (new cap, half A = the new payload, seq continues), directory and file
 * fsync'd as above, and renamed over <path>, so the old file stays
 * valid until the rename.
 * Save: pick the half whose header is invalid or has the lower seq; pwrite
 * its payload; fdatasync; pwrite its header (seq = newest + 1) last;
 * fdatasync.  Never fsync after creation.
 * Load: take the valid half with the highest seq whose payload CRC matches;
 * otherwise the other half; otherwise, when <path> is missing or has no
 * valid header at all, the same from "<path>.new"; otherwise none.  (A power
 * cut inside the rename can leave <path> empty or missing next to the whole
 * ".new": Frog2000 kernel patch 0005 writes the target's entry, empty when it
 * did not exist, before it removes the source.)  The next save to such a
 * path first renames the whole ".new" into place, then saves in place.
 * A ".new" that did not fit on a full card (ENOSPC) is deleted again, so it
 * does not hold the last clusters; one whose rename failed is whole and stays.
 * Serialisation: every frog_ab_write / frog_ab_write_async first calls
 * frog_ab_wait(), so at most one writer ever touches a file, and the half
 * and seq are chosen only after the previous write has finished.
 */
#ifndef FROG_AB_H
#define FROG_AB_H

#include <stddef.h>
#include <stdint.h>

#define FROG_AB_HEADER 512

enum {
	FROG_AB_KIND_SRAM = 1,  /* battery save: SAVE_RAM followed by RTC bytes */
	FROG_AB_KIND_STATE = 2, /* save state: retro_serialize payload */
	FROG_AB_KIND_UI = 3,    /* launcher cursor memory (/system/ui/ui.dat) */
	FROG_AB_KIND_IDS = 4,   /* launcher ROM identity cache (/system/cache/<sys>.ids) */
	FROG_AB_KIND_PIC = 5,   /* picture of a save state (<key>.pic; player/statepic.h) */
	FROG_AB_KIND_SLOT = 6,  /* the save state slot used last (<key>.slt; player.c) */
};

typedef struct {
	uint32_t kind;
	uint32_t system;
	uint32_t core_abi;
	char core[16];
	uint32_t rom_size;
	uint32_t rom_crc;
	char name[64];
} frog_ab_id_t;

/* Errors are negative errno values. */
#define FROG_AB_OK 0
/* -ENOENT: no file; -EBADMSG: no valid half; -ESTALE: valid, but kind,
 * system, core, core_abi or ROM identity differ from *expect (compare only
 * the fields that are non-zero in *expect). */

int frog_ab_read(const char *path, const frog_ab_id_t *expect, void *buf, size_t cap,
		 size_t *len_out, uint64_t *seq_out);
/* Cheap check used to grey out "Load State": headers only, no payload CRC. */
int frog_ab_has_valid(const char *path, const frog_ab_id_t *expect);
/* The same check, and which save it is: the half frog_ab_read would take when
 * its payload is sound.  A half whose payload is known to be damaged
 * (frog_ab_read or frog_ab_check found a wrong CRC) is passed over. */
typedef struct {
	uint64_t seq;
	uint32_t len, crc;  /* of the payload, from the header */
	uint64_t off;       /* where the half sits ... */
	int in_new;         /* ... in <path>, or in "<path>.new" */
	int unread;         /* a header could not be read: there may be a newer one */
	uint32_t done, sum; /* frog_ab_check's progress */
} frog_ab_ref_t;
int frog_ab_peek(const char *path, const frog_ab_id_t *expect, frog_ab_ref_t *ref);
/* Check that payload in pieces of at most n bytes (buf: scratch): 1 more to
 * read, 0 sound, -EBADMSG damaged (then remembered: the next frog_ab_peek
 * names the other half, and frog_ab_read tries that one first), any other
 * negative errno: it could not be read, which may pass; call again to go on. */
int frog_ab_check(const char *path, frog_ab_ref_t *ref, void *buf, size_t n);
/* As frog_ab_read, but only the newer (older = 0) or only the older half, and
 * a damaged one is not remembered: for files that nobody would miss. */
int frog_ab_read_half(const char *path, const frog_ab_id_t *expect, int older, void *buf,
		      size_t cap, size_t *len_out);
/* Synchronous save.  Calls frog_ab_wait() first.  Creates parent
 * directories as needed.  payload_cap is the capacity to use if the file has
 * to be created or grown (>= len). */
int frog_ab_write(const char *path, const frog_ab_id_t *id, const void *payload, size_t len,
		  size_t payload_cap);

/* Asynchronous save for in-game SRAM flushes.  Calls frog_ab_wait() first.
 * In the caller (normal libc code): reads both headers, chooses the target
 * half and seq, copies the payload into a buffer owned by libfrog (allocated
 * once, sized by frog_ab_async_init) and builds the header there.  Nothing
 * is written there, also when the file has to be created or grown: the
 * first save of a game holds up the caller as little as any other.
 * Then it starts the writer with the raw clone syscall: flags CLONE_VM |
 * SIGCHLD only (no CLONE_FILES, no CLONE_FS), on a private stack allocated
 * once.  The writer runs a routine of inline syscalls only, which never
 * touch errno, malloc or any libc state (uClibc-ng is built
 * __HAS_NO_THREADS__): close_range(0, ~0U, 0) so it holds none of the
 * player's descriptors (GE, PCM), then for a save in place open(path,
 * O_WRONLY), pwrite payload, fdatasync, pwrite header, fdatasync, close; for
 * a creation or a grow the whole protocol above on "<path>.new" (mkdir when
 * the directory is missing, write, fsync of the directory, fsync, rename);
 * a whole "<path>.new" is renamed into place first.  Then exit_group(status).
 * Returns 0 when started, a negative errno when the path cannot be planned
 * (nothing written); without a buffer, a stack or a child it falls back to a
 * synchronous write and returns its result (frog_ab_async_how()).
 * frog_ab_wait() reaps the child with wait4(pid, &st, 0)
 * (exit signal SIGCHLD).  The player calls frog_ab_wait() before exit, in
 * its fault handler, before a CUTOFF lock-out and before any other save.
 * If the player dies anyway, the writer is reparented to PID 1, which reaps
 * it. */
int frog_ab_async_init(size_t max_payload); /* once at player start */
int frog_ab_write_async(const char *path, const frog_ab_id_t *id, const void *payload,
			size_t len, size_t payload_cap);
/* The same, but never in the caller: -EAGAIN (nothing written) where
 * frog_ab_write_async would fall back to a synchronous write. */
int frog_ab_try_async(const char *path, const frog_ab_id_t *id, const void *payload,
		      size_t len, size_t payload_cap);
/* How the last frog_ab_write_async() went. */
enum {
	FROG_AB_HOW_SYNC = 0,     /* in the caller (or not at all) */
	FROG_AB_HOW_IN_PLACE = 1, /* by the writer, into the other half */
	FROG_AB_HOW_CREATE = 2,   /* by the writer, a new or larger file */
};
int frog_ab_async_how(void);
/* 1 while the writer runs; its result stays for frog_ab_wait(). */
int frog_ab_busy(void);
/* Wait for the in-flight write; returns its result, once (0 when none). */
int frog_ab_wait(void);

/* ROM identity: size + CRC-32 over the first 64 KiB and the last 64 KiB. */
void frog_rom_identity(const void *rom, size_t size, uint32_t *size_out, uint32_t *crc_out);
int frog_rom_identity_file(const char *path, uint32_t *size_out, uint32_t *crc_out);

uint32_t frog_crc32(uint32_t crc, const void *data, size_t len); /* IEEE, slice-by-4 */

#endif
