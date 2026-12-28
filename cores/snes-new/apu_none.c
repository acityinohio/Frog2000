/* SPDX-License-Identifier: MIT
 *
 * apu_none.c: stands where the sound side will be: it only answers the way the SPC700's start-up
 * program does while it is given data, so that programs without sound of their own run.
 *
 * Source: Fullsnes, "SNES APU Main CPU Communication Port".  No source of an emulator was read for it.
 */
#include "snes.h"

void apu_power(void)
{
	sn.apu_out[0] = 0xaa;
	sn.apu_out[1] = 0xbb;
}
uint8_t apu_read(unsigned port) { return sn.apu_out[port]; }
void apu_write(unsigned port, uint8_t v)
{
	sn.apu_in[port] = v;
	if (!port && (sn.apu_boot || v == 0xcc)) {	/* it says back the number of the byte */
		sn.apu_boot = 1;
		sn.apu_out[0] = v;
	}
}
