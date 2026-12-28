/* SPDX-License-Identifier: MIT
 *
 * art.c: the box-art cache (docs/design.md §5.2).  L_ART_SLOTS slots of
 * L_ART_W x L_ART_H RGB565, allocated once at start as one arena (about
 * 2.6 MB) so the resident launcher never allocates or frees a slot and
 * does not fragment the NOMMU physical memory.  Least recently used slot is
 * replaced.  frog_image_load_fit() decodes straight into the slot; its own
 * file and decode buffers are transient.
 */
#define _GNU_SOURCE
#include "launcher.h"
#include "frog_hw.h"
#include "frog_image.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define SLOT_PX ((size_t)L_ART_W * L_ART_H)

static uint16_t *arena;
static struct {
	uint64_t id;   /* 0: free */
	uint32_t used; /* LRU stamp */
} slots[L_ART_SLOTS];
static uint32_t clock_stamp;
static unsigned n_decodes, n_evictions;

int art_init(void)
{
	if (arena)
		return 0;
	arena = malloc(SLOT_PX * sizeof(uint16_t) * L_ART_SLOTS);
	if (!arena)
		return -ENOMEM;
	memset(slots, 0, sizeof(slots));
	return 0;
}

static int find(uint64_t id)
{
	int i;

	for (i = 0; i < L_ART_SLOTS; i++)
		if (slots[i].id == id)
			return i;
	return -1;
}

int art_has(uint64_t id)
{
	return arena && id && find(id) >= 0;
}

const uint16_t *art_get(uint64_t id)
{
	int i;

	if (!arena || !id)
		return NULL;
	i = find(id);
	if (i < 0)
		return NULL;
	slots[i].used = ++clock_stamp;
	return arena + (size_t)i * SLOT_PX;
}

/* The slot to decode into: a free one, else the least recently used. */
static int victim_slot(void)
{
	int i, victim = 0;

	for (i = 0; i < L_ART_SLOTS; i++) {
		if (!slots[i].id)
			return i;
		if (slots[i].used < slots[victim].used)
			victim = i;
	}
	n_evictions++;
	return victim;
}

/* An art pack image: a few KiB read and inflated straight into the slot
 * (no heap; frog_pak_decode's buffers are static). */
int art_decode_pack(uint64_t id, const frog_pak_t *p, int img, uint32_t *us_out)
{
	uint64_t t0;
	int victim, r;

	if (!arena || !id)
		return -ENOMEM;
	if (find(id) >= 0)
		return 0;
	victim = victim_slot();
	slots[victim].id = 0;
	t0 = frog_now_us();
#ifdef FROG_HOST
	host_decode_begin();
#endif
	r = frog_pak_decode(p, img, arena + (size_t)victim * SLOT_PX, L_ART_W, L_ART_H, FROG_C_BG);
#ifdef FROG_HOST
	host_decode_end();
#endif
	if (us_out)
		*us_out = (uint32_t)(frog_now_us() - t0);
	n_decodes++;
	if (r)
		return r;
	slots[victim].id = id;
	slots[victim].used = ++clock_stamp;
	return 0;
}

void art_forget(uint64_t id)
{
	int i = id ? find(id) : -1;

	if (i >= 0)
		slots[i].id = 0;
}

int art_decode(uint64_t id, const char *path, uint32_t *us_out)
{
	uint64_t t0;
	int i, victim = 0, r;

	if (!arena || !id)
		return -ENOMEM;
	i = find(id);
	if (i >= 0)
		return 0;
	for (i = 0; i < L_ART_SLOTS; i++) {
		if (!slots[i].id) {
			victim = i;
			break;
		}
		if (slots[i].used < slots[victim].used)
			victim = i;
	}
	if (i == L_ART_SLOTS)
		n_evictions++;
	slots[victim].id = 0;
	t0 = frog_now_us();
#ifdef FROG_HOST
	host_decode_begin();
#endif
	r = frog_image_load_fit(path, arena + (size_t)victim * SLOT_PX, L_ART_W, L_ART_H, FROG_C_BG);
#ifdef FROG_HOST
	host_decode_end();
#endif
	if (us_out)
		*us_out = (uint32_t)(frog_now_us() - t0);
	n_decodes++;
	if (r)
		return r;
	slots[victim].id = id;
	slots[victim].used = ++clock_stamp;
	return 0;
}

void art_stats(unsigned *decodes, unsigned *evictions, unsigned *used)
{
	unsigned u = 0;
	int i;

	for (i = 0; i < L_ART_SLOTS; i++)
		u += slots[i].id != 0;
	if (decodes)
		*decodes = n_decodes;
	if (evictions)
		*evictions = n_evictions;
	if (used)
		*used = u;
}
