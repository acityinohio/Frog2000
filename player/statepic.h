/* SPDX-License-Identifier: MIT
 *
 * statepic.h: the small picture of a save state (docs/design.md §6.5 "Preview").
 *
 * /save/<sys>/<key>.pic is an A/B container (frog_ab.h, kind PIC) beside
 * <key>.sta; slots 2 to 4 are <key>.st2 to .st4 with <key>.pi2 to .pi4, and
 * <key>.slt says which slot was used last.  Each file of /save is the whole key
 * and one of these four-letter endings (or .sav, .srm), so no two games share a
 * name, whatever a ROM is called.  Its payload is a frog_pic_t: a tag that names the one state the
 * picture belongs to (its sequence number, length and payload CRC) and the
 * whole screen scaled to 128x96 RGB565.  The state's own file knows nothing of
 * it.  Both halves are looked at, so a state that comes from the older half of
 * its container finds its picture too; one that no tag names has none.
 * Here is only what needs no player: the scaling, the tag, the blank test.
 */
#ifndef FROG_STATEPIC_H
#define FROG_STATEPIC_H

#include <stddef.h>
#include <stdint.h>
#include "frog_ab.h"

#define FROG_PIC_W 128u
#define FROG_PIC_H 96u
#define FROG_PIC_TAG 32u
#define FROG_PIC_FILE 57344 /* bytes of its file: two halves of 512 + 24608, in 4 KiB */

#define FROG_SLOTS 4 /* save states of a game */

/* The endings of the files of a slot, 1 to FROG_SLOTS. */
const char *frog_state_ext(int slot);
const char *frog_pic_ext(int slot);
/* 1 when ext is the ending of a picture. */
int frog_pic_name(const char *ext);

typedef struct {
	/* little endian: 0 "FPIC", 4 u32 version (1), 8 u64 seq, 16 u32 crc,
	 * 20 u32 len of the state's payload, 24 u16 width, 26 u16 height,
	 * 28 u32 0 */
	uint8_t tag[FROG_PIC_TAG];
	uint16_t px[FROG_PIC_W * FROG_PIC_H];
} frog_pic_t;

/* A w x h picture (stride in pixels, 2 pixels to 512x320) as the full screen shows
 * it, averaged over the area of every output pixel.  Static work space. */
void frog_pic_scale(uint16_t *out, const uint16_t *src, unsigned w, unsigned h, unsigned stride);
/* 1 when the picture is of one colour (every 4th pixel and row looked at)
 * inside a border of bx, by pixels: a blanked screen. */
int frog_pic_blank(const uint16_t *src, unsigned w, unsigned h, unsigned stride, unsigned bx,
		   unsigned by);
/* Name the state p belongs to. */
void frog_pic_tag(frog_pic_t *p, const frog_ab_ref_t *state);
/* 1 when p (len bytes read) is the picture of that state. */
int frog_pic_is_of(const frog_pic_t *p, size_t len, const frog_ab_ref_t *state);

#endif
