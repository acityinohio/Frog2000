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
	unsigned n, sound;	/* sound: that round has asked the sound processor, too */
};
/* the clocks of one round of the loop that begins at these registers, or 0 if it does more than wait */
int32_t cpu_round(const ref_t *c, const struct pages *pages, struct dry_chip *said);
/* for each instruction the most clocks it can take, or some more */
void cpu_longest(uint8_t to[256]);
#endif
