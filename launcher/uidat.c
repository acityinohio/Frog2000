/* SPDX-License-Identifier: MIT
 *
 * uidat.c: cursor memory in /system/ui/ui.dat (docs/design.md §5.1, §5.3 step 2):
 * an A/B container of kind FROG_AB_KIND_UI written synchronously before
 * every launch (never at CUTOFF battery; the caller checks).
 *
 * Payload (little endian, L_UIDAT_LEN bytes):
 *    0  u32  magic "FUI1"
 *    4  u32  last row: a row number (below), 0xffffffff none
 *    8  UI_OLD x { u32 index; char key[128] (NUL terminated) }
 *  932  one { u32 index; u32 CRC-32 of the key, 0 none } for each further
 *       system
 * Row numbers are fixed: 0-5 the first six systems, 6 Benchmark, from 7 on
 * the systems that came later.  Older cards read a file of at most 1024
 * bytes and use its first 932: they still find their systems, and take a
 * last row they do not know for none.  That is why the later systems have a
 * checksum in place of the name.  A file of an older card ends after 932.
 */
#define _GNU_SOURCE
#include "launcher.h"
#include "frog_ab.h"

#include <string.h>

#define UI_MAGIC 0x31495546u /* "FUI1" */
#define SLOT_BYTES (4 + L_KEY_MAX)
#define UI_OLD 7 /* rows with their name: six systems and Benchmark */
#define UI_OLD_BENCH 6
#define UI_OLD_LEN (8 + UI_OLD * SLOT_BYTES)
#define UI_NEW_BYTES 8
#define L_UIDAT_LEN (UI_OLD_LEN + (L_SLOTS - UI_OLD) * UI_NEW_BYTES)
#define L_UIDAT_CAP 1024

_Static_assert(L_UIDAT_LEN <= L_UIDAT_CAP, "older cards read at most 1024 bytes");
_Static_assert(FROG_SYS_GENESIS == UI_OLD_BENCH - 1, "the first six systems keep their rows");

/* row number in the file <-> slot (FROG_SYS_* or L_SYS_BENCH) */
static int row_of(int slot)
{
	return slot < UI_OLD_BENCH ? slot : slot == L_SYS_BENCH ? UI_OLD_BENCH : slot + 1;
}

static int slot_of(int row)
{
	return row < UI_OLD_BENCH ? row : row == UI_OLD_BENCH ? L_SYS_BENCH : row - 1;
}

uint32_t uidat_hash(const char *key)
{
	return key[0] ? frog_crc32(0, key, strlen(key)) : 0;
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void ui_id(frog_ab_id_t *id)
{
	memset(id, 0, sizeof(*id));
	id->kind = FROG_AB_KIND_UI;
	memcpy(id->core, "launcher", 9);
	memcpy(id->name, "ui", 3);
}

void uidat_load(uimem_t *u)
{
	uint8_t buf[L_UIDAT_CAP];
	frog_ab_id_t expect;
	size_t len = 0;
	int i;

	memset(u, 0, sizeof(*u));
	u->last = -1;
	memset(&expect, 0, sizeof(expect));
	expect.kind = FROG_AB_KIND_UI;
	if (frog_ab_read(FROG_UI_DAT, &expect, buf, sizeof(buf), &len, NULL) != 0)
		return;
	if (len < UI_OLD_LEN || get32(buf) != UI_MAGIC)
		return;
	{
		uint32_t last = get32(buf + 4);

		u->last = last < L_SLOTS ? slot_of((int)last) : -1;
	}
	for (i = 0; i < L_SLOTS; i++) {
		int slot = slot_of(i);
		const uint8_t *p = i < UI_OLD ? buf + 8 + i * SLOT_BYTES :
				   buf + UI_OLD_LEN + (i - UI_OLD) * UI_NEW_BYTES;

		if (i >= UI_OLD && (size_t)(p + UI_NEW_BYTES - buf) > len)
			break; /* of an older card */
		/* A CRC-valid file may still hold any index (a future layout or a
		 * hand edit).  Indexes are list positions below L_MAX_GAMES; past
		 * that, keep "after the end", which restore_sel() maps to the last
		 * game, and never let a value of 2^31 or more turn negative on the
		 * 32-bit device. */
		u->per[slot].index = get32(p);
		if (u->per[slot].index >= L_MAX_GAMES)
			u->per[slot].index = L_MAX_GAMES - 1;
		if (i >= UI_OLD) {
			u->per[slot].hash = get32(p + 4);
			continue;
		}
		memcpy(u->per[slot].key, p + 4, L_KEY_MAX);
		u->per[slot].key[L_KEY_MAX - 1] = 0;
	}
}

int uidat_save(const uimem_t *u)
{
	uint8_t buf[L_UIDAT_LEN];
	frog_ab_id_t id;
	int i;

	memset(buf, 0, sizeof(buf));
	put32(buf, UI_MAGIC);
	put32(buf + 4, u->last >= 0 && u->last < L_SLOTS ? (uint32_t)row_of(u->last) : 0xffffffffu);
	for (i = 0; i < L_SLOTS; i++) {
		int slot = slot_of(i);
		uint8_t *p = i < UI_OLD ? buf + 8 + i * SLOT_BYTES :
			     buf + UI_OLD_LEN + (i - UI_OLD) * UI_NEW_BYTES;

		put32(p, u->per[slot].index);
		if (i >= UI_OLD) {
			put32(p + 4, u->per[slot].key[0] ? uidat_hash(u->per[slot].key) :
							   u->per[slot].hash);
			continue;
		}
		memcpy(p + 4, u->per[slot].key, L_KEY_MAX);
		p[4 + L_KEY_MAX - 1] = 0;
	}
	ui_id(&id);
	return frog_ab_write(FROG_UI_DAT, &id, buf, sizeof(buf), L_UIDAT_CAP);
}
