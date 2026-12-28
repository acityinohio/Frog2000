/* SPDX-License-Identifier: MIT
 *
 * uidat.c: cursor memory in /system/ui/ui.dat (docs/design.md §5.1, §5.3 step 2):
 * an A/B container of kind FROG_AB_KIND_UI written synchronously before
 * every launch (never at CUTOFF battery; the caller checks).
 *
 * Payload (little endian, L_UIDAT_LEN bytes):
 *    0  u32  magic "FUI1"
 *    4  u32  last row: FROG_SYS_* id, 6 = Benchmark, 0xffffffff none
 *    8  L_SLOTS x { u32 index; char key[128] (NUL terminated) }
 */
#define _GNU_SOURCE
#include "launcher.h"
#include "frog_ab.h"

#include <string.h>

#define UI_MAGIC 0x31495546u /* "FUI1" */
#define SLOT_BYTES (4 + L_KEY_MAX)
#define L_UIDAT_LEN (8 + L_SLOTS * SLOT_BYTES)
#define L_UIDAT_CAP 1024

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
	if (len < L_UIDAT_LEN || get32(buf) != UI_MAGIC)
		return;
	{
		uint32_t last = get32(buf + 4);

		u->last = last < L_SLOTS ? (int)last : -1;
	}
	for (i = 0; i < L_SLOTS; i++) {
		const uint8_t *p = buf + 8 + i * SLOT_BYTES;

		/* A CRC-valid file may still hold any index (a future layout or a
		 * hand edit).  Indexes are list positions below L_MAX_GAMES; past
		 * that, keep "after the end", which restore_sel() maps to the last
		 * game, and never let a value of 2^31 or more turn negative on the
		 * 32-bit device. */
		u->per[i].index = get32(p);
		if (u->per[i].index >= L_MAX_GAMES)
			u->per[i].index = L_MAX_GAMES - 1;
		memcpy(u->per[i].key, p + 4, L_KEY_MAX);
		u->per[i].key[L_KEY_MAX - 1] = 0;
	}
}

int uidat_save(const uimem_t *u)
{
	uint8_t buf[L_UIDAT_LEN];
	frog_ab_id_t id;
	int i;

	memset(buf, 0, sizeof(buf));
	put32(buf, UI_MAGIC);
	put32(buf + 4, u->last >= 0 && u->last < L_SLOTS ? (uint32_t)u->last : 0xffffffffu);
	for (i = 0; i < L_SLOTS; i++) {
		uint8_t *p = buf + 8 + i * SLOT_BYTES;

		put32(p, u->per[i].index);
		memcpy(p + 4, u->per[i].key, L_KEY_MAX);
		p[4 + L_KEY_MAX - 1] = 0;
	}
	ui_id(&id);
	return frog_ab_write(FROG_UI_DAT, &id, buf, sizeof(buf), L_UIDAT_CAP);
}
