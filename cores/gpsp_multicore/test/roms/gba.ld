/* SPDX-License-Identifier: MIT
 * gba.ld: linker script for the Frog2000 GBA gate ROMs (test/roms/*.S).
 * Everything runs from cartridge ROM (0x08000000); the tests copy their
 * self-modifying routines to IWRAM/EWRAM themselves.
 */
ENTRY(_start)
SECTIONS
{
	. = 0x08000000;
	.text : {
		KEEP(*(.text.start))
		*(.text .text.*)
		*(.rodata .rodata.*)
	}
	/DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes) *(.comment) *(.note*) }
}
