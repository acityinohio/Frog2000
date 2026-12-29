/* SPDX-License-Identifier: MIT
 *
 * round.h: what cpu_mips.h asks of round.c.
 */
#ifndef ROUND_H
#define ROUND_H
#include "snes.h"

#define ROUND_MOST 16		/* instructions in a round */

struct pages {			/* the memory map of machine.c */
	uint8_t *const *rd, *const *wr;
	const uint16_t *mask;
	const uint8_t *clocks;
};
struct dry_chip {		/* what the chip in the cartridge gave for the n bytes from a on */
	uint32_t a, n;
	uint8_t got[2];
};
/* the clocks of one round of the loop that begins at these registers, or 0 if it does more than wait */
int32_t cpu_round(const ref_t *c, const struct pages *pages, const struct dry_chip *said);
/* for each instruction the most clocks it can take, or some more */
void cpu_longest(uint8_t to[256]);
#endif
