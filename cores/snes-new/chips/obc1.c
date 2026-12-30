/* SPDX-License-Identifier: MIT
 *
 * chips/obc1.c: the OBC1, a chip that puts sprites into a table in the battery memory (Metal Combat).
 *
 * Source: Fullsnes, "SNES Cart OBC1 (OBJ Controller) (1 game)".  No source of an emulator was read for it.
 *
 * The chip has eight ports at 7FF0 to 7FF7, on top of 8 KiB of battery memory at 6000 to 7FFF.  7FF6 chooses a
 * sprite, 7FF5 one of two tables, and 7FF0 to 7FF4 are the bytes of this sprite in the table.
 *
 * The bytes of the memory that lie under the ports are free, as nobody can get at them.  Here they always hold what a
 * read of the ports would give.  So the chip has no state of its own, and reads and DMA of the whole area are reads of
 * plain memory.  Only writes have to come here.
 *
 * What the description leaves open, and how it is done here:
 * - A read of 7FF4 gives the whole byte with the bits of four sprites ("reportedly").
 * - 7FF7 (a game writes 00 or 0A) does nothing but keep its value.
 * - Bits 5 and 7 of 7FF6 "reportedly" switch the memory at 6000 to 77FF on.  Here it is always on.
 * - The memory is not in the banks 70-7D and F0-FF, where other cartridges of this kind have it.  There is ROM.
 */
#include <string.h>
#include "chip.h"

enum { PORTS = 0x1ff0, TABLE = PORTS + 5, SPRITE, TABLES = 0x1800 };

static int area(uint32_t a) { return !(a & 0x400000) && (a & 0xe000) == 0x6000; }
static int begin(void)
{
	if (cart.sram_size < 0x2000)		/* the ports lie at its end */
		cart.sram_size = 0x2000;
	return 1;
}
static void power(int reset) { (void)reset; }	/* what the ports were is in the memory, and nobody knows better */
static uint8_t *place(uint32_t a, int write)
{
	if (area(a))
		return write ? NULL : sn.sram;
	if ((a & 0x7fffff) >= 0x700000 && a >> 16 != 0x7e && a >> 16 != 0x7f)
		return write ? NULL : (uint8_t *)(uintptr_t)cart_rom((a & 0x7f0000) >> 1 | (a & 0x7fff));
	return AS_USUAL;
}
static int read(uint32_t a) { (void)a; return -1; }
static void write(uint32_t a, uint8_t v)
{
	uint8_t *ram = sn.sram;
	unsigned o = a & 0x1fff;
	unsigned n = ram[SPRITE] & 127, port = o - PORTS;
	uint8_t *table = ram + (ram[TABLE] & 1 ? 0x1800 : 0x1c00), *high = table + 0x200 + n / 4;

	if (!area(a))
		return;
	if (port < 4)
		table[4 * n + port] = v;
	else if (port == 4) {			/* two bits: they belong to one of the four sprites of this byte */
		unsigned at = n % 4 * 2;

		*high = (uint8_t)((*high & ~(3u << at)) | (v & 3u) << at);
	} else
		ram[o] = v;			/* the other ports, and all of the memory */
	if (o < TABLES)
		return;
	/* what the ports give from now on */
	n = ram[SPRITE] & 127;
	table = ram + (ram[TABLE] & 1 ? 0x1800 : 0x1c00);
	memcpy(ram + PORTS, table + 4 * n, 4);
	ram[PORTS + 4] = table[0x200 + n / 4];
}

const chip_t chip_obc1 = { .name = "OBC1", .begin = begin, .power = power, .read = read, .write = write, .place = place };
