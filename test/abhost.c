// SPDX-License-Identifier: MIT
/*
 * abhost: host driver for libfrog's A/B container code (frog_ab.c built
 * with -DFROG_HOST), used by abcheck_test.py to cross-check abcheck.py
 * against the real reader and writer, including torn files made by the
 * FROG_HOST crash simulation.
 *
 *   abhost write PATH CAP PAYLOAD KIND SYSTEM CORE ABI ROMSIZE ROMCRC NAME
 *                [CRASH_AT MODE SEED]
 *       -> "write r=<int> steps=<n>"
 *   abhost read PATH [KIND SYSTEM CORE ABI ROMSIZE ROMCRC]
 *       -> "read r=<int> len=<n> seq=<n> crc=<hex>"
 *   abhost hasvalid PATH [KIND SYSTEM CORE ABI ROMSIZE ROMCRC]
 *       -> "hasvalid valid=<0|1>"
 *   abhost romid FILE  -> "romid r=<int> size=<n> crc=<hex>"
 * Numbers accept 0x prefixes; CORE "-" means empty.
 */
#define _GNU_SOURCE
#include "frog_ab.h"
#include "frog_test_hooks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned long num(const char *s)
{
	return strtoul(s, NULL, 0);
}

static void fill_id(frog_ab_id_t *id, char **a)
{
	memset(id, 0, sizeof(*id));
	id->kind = (uint32_t)num(a[0]);
	id->system = (uint32_t)num(a[1]);
	if (strcmp(a[2], "-"))
		snprintf(id->core, sizeof(id->core), "%s", a[2]);
	id->core_abi = (uint32_t)num(a[3]);
	id->rom_size = (uint32_t)num(a[4]);
	id->rom_crc = (uint32_t)num(a[5]);
}

static void *slurp(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	char *buf = NULL;
	size_t cap = 0, n = 0, r;

	if (!f)
		return NULL;
	do {
		if (n == cap) {
			cap = cap ? cap * 2 : 65536;
			buf = realloc(buf, cap);
			if (!buf)
				exit(2);
		}
		r = fread(buf + n, 1, cap - n, f);
		n += r;
	} while (r);
	fclose(f);
	*len = n;
	return buf ? buf : malloc(1);
}

int main(int argc, char **argv)
{
	frog_ab_id_t id;

	if (argc >= 12 && !strcmp(argv[1], "write")) {
		size_t len;
		void *p = slurp(argv[4], &len);

		if (!p)
			return 2;
		fill_id(&id, argv + 5);
		snprintf(id.name, sizeof(id.name), "%s", argv[11]);
		if (argc >= 15)
			frog_ab_test_crash(strtol(argv[12], NULL, 0), (int)num(argv[13]),
					   (uint32_t)(argc >= 15 ? num(argv[14]) : 1));
		int r = frog_ab_write(argv[2], &id, p, len, (size_t)num(argv[3]));
		printf("write r=%d steps=%ld\n", r, frog_ab_test_steps());
		return 0;
	}
	if (argc >= 3 && (!strcmp(argv[1], "read") || !strcmp(argv[1], "hasvalid"))) {
		const frog_ab_id_t *e = NULL;

		if (argc >= 9) {
			fill_id(&id, argv + 3);
			e = &id;
		}
		if (!strcmp(argv[1], "hasvalid")) {
			printf("hasvalid valid=%d\n", frog_ab_has_valid(argv[2], e));
			return 0;
		}
		static unsigned char buf[1 << 22];
		size_t len = 0;
		uint64_t seq = 0;
		int r = frog_ab_read(argv[2], e, buf, sizeof(buf), &len, &seq);

		printf("read r=%d len=%zu seq=%llu crc=%08x\n", r, r ? (size_t)0 : len,
		       (unsigned long long)(r ? 0 : seq), r ? 0u : frog_crc32(0, buf, len));
		return 0;
	}
	if (argc == 3 && !strcmp(argv[1], "romid")) {
		uint32_t size = 0, crc = 0;
		int r = frog_rom_identity_file(argv[2], &size, &crc);

		printf("romid r=%d size=%u crc=%08x\n", r, size, crc);
		return 0;
	}
	fprintf(stderr, "usage: see the comment at the top of abhost.c\n");
	return 64;
}
