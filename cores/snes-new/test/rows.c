/* SPDX-License-Identifier: MIT
 *
 * test/rows.c: linked into tools/pr-run.c with -Wl,--wrap=ppu_write, writes each byte that a program sends to 2132 (the
 * fixed colour) into the file $ROWS_LOG.  test/rows.py reads it. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

void __real_ppu_write(unsigned reg, uint8_t v);
void __wrap_ppu_write(unsigned reg, uint8_t v);

void __wrap_ppu_write(unsigned reg, uint8_t v)
{
	static FILE *f;

	if (reg == 0x32 && !f && !(f = fopen(getenv("ROWS_LOG"), "wb"))) {
		perror("ROWS_LOG");
		exit(9);
	}
	if (reg == 0x32)
		fputc(v, f);
	__real_ppu_write(reg, v);
}
