/* SPDX-License-Identifier: MIT
 *
 * round.h: what cpu_mips.h asks of round.c.
 */
#ifndef ROUND_H
#define ROUND_H
#include "chip.h"

#define ROUND_MOST 16		/* instructions in a round */

struct pages {			/* the memory map of machine.c */
	uint8_t *const *rd, *const *wr;
	const uint16_t *mask;
	const uint8_t *clocks;
};
struct dry_chip {		/* the last bytes that the chip in the cartridge gave: the newest at last - 1 */
	chip_byte_t said[4];
	unsigned last;
	chip_byte_t used[4];	/* those of them that a round has asked for */
	unsigned n;
};
struct round {			/* the last round that cpu_round() has found to be one that only waits */
	uint8_t step[ROUND_MOST];	/* the clocks of each of its instructions, without the pause for the memory; what ends WAI
					 * belongs to the one after it: DMA comes before that */
	uint8_t begins[ROUND_MOST];	/* and of the first cycle of each */
	unsigned n;		/* so many */
	int blank, sound;	/* it asks 4212, or the sound processor */
};
extern struct round cpu_rounds;
/* the clocks of one round of the loop that begins at these registers, or 0 if it does more than wait */
int32_t cpu_round(const ref_t *c, const struct pages *pages, struct dry_chip *said);
/* The same for a loop that asks 4212 once in a round, which says "is" now, and goes on also when the blank of a line begins or
 * ends: after gets the registers behind a round that has asked outside of it */
int32_t cpu_round_blank(const ref_t *c, const struct pages *pages, struct dry_chip *said, int is, ref_t *after);
/* for each instruction the most clocks it can take, or some more */
void cpu_longest(uint8_t to[256]);
#endif
