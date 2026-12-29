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
/* the clocks of one round of the loop that begins at these registers, or 0 if it does more than wait */
int32_t cpu_round(const ref_t *c, const struct pages *pages);
/* for each instruction the most clocks it can take, or some more */
void cpu_longest(uint8_t to[256]);
#endif
