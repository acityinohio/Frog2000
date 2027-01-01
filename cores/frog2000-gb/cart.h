/* SPDX-License-Identifier: MIT
 *
 * cart.h: what the cartridge can change, for gb.h.  cart.c alone knows what is in it.
 */
#ifndef CART_H
#define CART_H
#include <stdint.h>

typedef struct {
	/* the registers of the board as they were written, without the bits that it does not have */
	uint16_t rom;			/* the bank of the program that was asked for */
	uint8_t on;			/* 0000-1FFF: RAM is on; HuC1, HuC3: what is at A000 */
	uint8_t ram;			/* 4000-5FFF: the bank of RAM; MBC1: BANK2; MBC7: its second lock */
	uint8_t mode;			/* 6000-7FFF: MBC1, MMM01: mode; MBC3: bit 0 written last; M161: it is set */
	uint8_t spare[3];

	/* the clock of MBC3 and HuC3: right up to gb.clock = at; part: clocks since its last second, 0 to 4,194,303 */
	uint32_t at, part;
	union {
		struct { uint8_t now[5], latched[5]; } mbc3;	/* registers 08-0C: seconds, minutes, hours, days */
		struct {
			uint16_t day, minute;
			uint8_t second;
			uint8_t pointer, command, result;
			uint8_t place[256];	/* 4 bits each */
		} huc3;
		struct {
			uint8_t mapped, fixed;	/* the menu is over; the mode cannot be changed any more */
			uint8_t rom_mask, ram_mask, swap;
		} mmm01;
		struct {
			uint16_t command, bits;	/* the EEPROM: 10 bits that came in; data on its way in or out */
			uint8_t latched;	/* the sensor: its numbers were taken, not erased */
			uint8_t pins;		/* as written: CS 80, CLK 40, DI 02 */
			uint8_t out;		/* DO */
			uint8_t edges;		/* of CLK since the start bit, which is 1; 0: it has not come */
			uint8_t allowed;	/* to write */
			uint8_t spare;
		} mbc7;
		struct {
			uint32_t end, left;	/* when the picture is ready; dots to go for one that was stopped */
			uint8_t reg[4];		/* A000-A003 */
		} camera;
		struct { uint8_t bank[2], flash[2], ram[2]; } mbc6;	/* for 4000 and 6000; A000 and B000 */
	};
} board_t;
#endif
