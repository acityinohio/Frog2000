// SPDX-License-Identifier: MIT
/*
 * launcher/test/packbench.c: the launcher's per-frame work items
 * for tools/qbench.sh (the qemu-user cache cost model), with
 * frogbench's command line:
 *
 *   packbench FILE --warmup=N --frames=M [--nohash] [--sys=ID]
 *
 * FILE *.pak: a "frame" is one art-pack image decode into a 144x192 slot
 * (frog_pak_decode, images taken in a fixed stride over the pack).
 * Any other FILE: a "frame" is one L_IDENT_CHUNK (32 KiB) step of the
 * ROM CRC (frog_romcrc_file_step), with the rules of --sys (default nes),
 * restarting at the end of the file.
 * --open: a "frame" is one open with verification and close of FILE, a
 * title database (frog_tdb_open into a 384 KiB arena, as ident.c) or an
 * art pack (frog_pak_open): the launcher's first open after the file
 * changed.  --openfast: the same without verification (every other open).
 * Warm-up frames run first; qbench subtracts a --frames=0 run, so the
 * open and the warm-up are not counted.  Prints a hash of the results
 * unless --nohash.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "frog_sys.h"
#include "frog_title.h"
#include "frog_ab.h"

static uint16_t slot[144 * 192];
static uint8_t arena[384 * 1024] __attribute__((aligned(8)));
static uint8_t chunk[32 * 1024];

int main(int argc, char **argv)
{
	long warm = 0, frames = 0, i;
	int nohash = 0, sys = FROG_SYS_NES, a, open_only = 0;
	const char *file = NULL;
	uint32_t h = 0;
	size_t n;

	for (a = 1; a < argc; a++) {
		if (!strncmp(argv[a], "--warmup=", 9))
			warm = atol(argv[a] + 9);
		else if (!strncmp(argv[a], "--frames=", 9))
			frames = atol(argv[a] + 9);
		else if (!strcmp(argv[a], "--nohash"))
			nohash = 1;
		else if (!strcmp(argv[a], "--open"))
			open_only = 1;
		else if (!strcmp(argv[a], "--openfast"))
			open_only = 2;
		else if (!strncmp(argv[a], "--sys=", 6))
			sys = frog_sys_from_id(argv[a] + 6);
		else
			file = argv[a];
	}
	if (!file || sys < 0) {
		fprintf(stderr, "usage: packbench FILE --warmup=N --frames=M [--nohash] [--sys=ID]\n");
		return 2;
	}
	n = strlen(file);
	if (open_only) {
		int pak = n > 4 && !strcmp(file + n - 4, ".pak");

		for (i = 0; i < warm + frames; i++) {
			static frog_pak_t p;
			static frog_tdb_t db;
			int v = open_only == 1;
			int r = pak ? frog_pak_open(&p, file, v)
				    : frog_tdb_open(&db, file, arena, sizeof(arena), v);

			if (r) {
				fprintf(stderr, "packbench: open %s: %d\n", file, r);
				return 1;
			}
			if (!nohash && i >= warm)
				h = frog_crc32(h, pak ? (const void *)&p.n_img : (const void *)&db.n_crc, 4);
			if (pak)
				frog_pak_close(&p);
			else
				frog_tdb_close(&db);
		}
		printf("packbench: open %s %s=%ld hash=%08x\n", pak ? "pak" : "db",
		       open_only == 1 ? "verified" : "opened", frames, (unsigned)h);
		return 0;
	}
	if (n > 4 && !strcmp(file + n - 4, ".pak")) {
		static frog_pak_t p;
		uint32_t k = 0;
		int r = frog_pak_open(&p, file, 0);

		if (r) {
			fprintf(stderr, "packbench: %s: %d\n", file, r);
			return 1;
		}
		for (i = 0; i < warm + frames; i++) {
			k = (k + 7919) % p.n_img;
			r = frog_pak_decode(&p, (int)k, slot, 144, 192, 0x10a3);
			if (r) {
				fprintf(stderr, "packbench: image %u: %d\n", (unsigned)k, r);
				return 1;
			}
			if (!nohash && i >= warm)
				h = frog_crc32(h, slot, sizeof(slot));
		}
		frog_pak_close(&p);
		printf("packbench: pak images=%u decodes=%ld hash=%08x\n", (unsigned)p.n_img, frames,
		       (unsigned)h);
		return 0;
	}
	for (i = 0; i < warm + frames;) {
		static frog_romcrc_file_t f;
		uint32_t plain, full;
		int hf, r = frog_romcrc_file_open(&f, sys, file);

		if (r) {
			fprintf(stderr, "packbench: %s: %d\n", file, r);
			return 1;
		}
		for (r = 1; r == 1 && i < warm + frames; i++)
			r = frog_romcrc_file_step(&f, chunk, sizeof(chunk));
		if (r < 0) {
			fprintf(stderr, "packbench: crc step: %d\n", r);
			return 1;
		}
		if (r == 0) {
			frog_romcrc_final(&f.c, &plain, &full, &hf);
			h ^= plain;
		}
		if (r)
			frog_romcrc_file_close(&f);
	}
	printf("packbench: crc chunks=%ld hash=%08x\n", frames, nohash ? 0u : (unsigned)h);
	return 0;
}
