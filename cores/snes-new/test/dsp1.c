/* SPDX-License-Identifier: MIT
 *
 * test/dsp1.c [ask SEED COUNT | sums]: does chips/dsp1.c do what its descriptions say, and what was measured?
 *
 * The ports, the places and the times are those of Fullsnes, SnesLab and Nintendo's manual.  The answers of the commands stand here as a sum over
 * 4,000 random questions for each command; the present core gave the same answers (test/dsp1.sh asks it again), but for the second
 * number of 0E: see test_places_on_the_ground().
 *
 *   ask    writes random questions with the answers of the chip instead: a byte for the command, how many numbers go in, how many
 *          come out, and the numbers, in the order in which they were asked
 *   sums   the same with the questions of the sums, and the sums themselves for the table below
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../chip.h"

static uint8_t rom[0x200000], keep[CHIP_MOST];
static int bad, checks;
static uint32_t seed = 1, dr = 0x308000, sr = 0x30c000;

static void is(const char *what, long got, long want)
{
	checks++;
	if (got != want) {
		bad++;
		printf("  WRONG %s: %ld (%lx), should be %ld (%lx)\n", what, got, (unsigned long)got, want, (unsigned long)want);
	}
}
static uint32_t chance(uint32_t n)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return (seed >> 3) % n;
}
/* a cartridge with this header; 0: it was refused */
static int begin(const char *title, int hirom, uint32_t size, unsigned chipset, unsigned battery)
{
	uint8_t *h = rom + (hirom ? 0xffc0 : 0x7fc0);

	memset(rom, 0xea, sizeof(rom));
	rom[hirom ? 0x8000 : 0] = 0x78;
	memset(h, ' ', 21);
	memcpy(h, title, strlen(title));
	h[0x15] = (uint8_t)(0x20 | hirom);
	h[0x16] = (uint8_t)chipset;
	h[0x17] = 10;
	h[0x18] = (uint8_t)battery;
	h[0x19] = 1;
	h[0x3c] = 0;
	h[0x3d] = 0x80;
	if (cart_load(rom, size))
		return 0;
	snes_power();
	return 1;
}
static void byte(unsigned v) { chip->write(dr, (uint8_t)v); }
static void word(int v) { byte(v & 0xff); byte(v >> 8 & 0xff); }
/* for how long the status stays V */
static long stays(unsigned v) { return (long)chip->silent(&(chip_byte_t){ sr, (uint8_t)v }, 1, 100); }
static int get(void)
{
	int v = chip->read(dr);

	return (int16_t)(v | chip->read(dr) << 8);
}

/* ---------------------------------------------------------------- what the commands give */

/* the numbers that go in and come out; a command with none out is seen through the next ones */
static const struct { uint8_t in, out; uint16_t cycles; uint32_t sum; } want[64] = {
	/* 00 */ { 2, 1,  26, 0x3a8f36b2 },	/* 01 */ { 4, 0, 164, 0x00000000 },
	/* 02 */ { 7, 4, 892, 0xcac87562 },	/* 03 */ { 3, 3,  44, 0xf373ba21 },
	/* 04 */ { 2, 2,  59, 0xeb86bcc4 },	/* 05 */ { 4, 0, 164, 0x00000000 },
	/* 06 */ { 3, 3, 627, 0x22588b28 },	/* 07 */ { 1, 1,   0, 0x157bb6c5 },
	/* 08 */ { 3, 2,  34, 0x3fc4f103 },	/* 09 */ { 3, 3,  45, 0xe4278644 },
	/* 0a */ { 1, 4, 433, 0xaa8c8a3e },	/* 0b */ { 3, 1,  36, 0x3cfd6865 },
	/* 0c */ { 3, 2,  64, 0x6a4c722a },	/* 0d */ { 3, 3,  45, 0x693379cf },
	/* 0e */ { 2, 2, 228, 0x79099103 },	/* 0f */ { 1, 1,   0, 0x157bb6c5 },
	/* 10 */ { 2, 2,  98, 0xdf801e09 },	/* 11 */ { 4, 0, 164, 0x00000000 },
	/* 12 */ { 7, 4, 892, 0x25c587f1 },	/* 13 */ { 3, 3,  44, 0xbf937350 },
	/* 14 */ { 6, 3, 444, 0x74464bcc },	/* 15 */ { 4, 0, 164, 0x00000000 },
	/* 16 */ { 3, 3, 627, 0xb53686b1 },	/* 17 */ { 1, 1,   0, 0x00000000 },
	/* 18 */ { 4, 1,  38, 0x129eb353 },	/* 19 */ { 3, 3,  45, 0x5bb1c08a },
	/* 1a */ { 1, 4, 433, 0xc1914e02 },	/* 1b */ { 3, 1,  36, 0x1b88ec84 },
	/* 1c */ { 6, 3, 147, 0x92dc1a1f },	/* 1d */ { 3, 3,  45, 0xf26db31c },
	/* 1e */ { 2, 2, 228, 0x9fff6968 },	/* 1f */ { 1, 1,   0, 0x00000000 },
	/* 20 */ { 2, 1,  26, 0x02021d5c },	/* 21 */ { 4, 0, 164, 0x00000000 },
	/* 22 */ { 7, 4, 892, 0xc23e2d76 },	/* 23 */ { 3, 3,  44, 0xaac67def },
	/* 24 */ { 2, 2,  59, 0x53016ff2 },	/* 25 */ { 4, 0, 164, 0x00000000 },
	/* 26 */ { 3, 3, 627, 0xb496907c },	/* 27 */ { 1, 1,   0, 0x0799b545 },
	/* 28 */ { 3, 1, 156, 0x25a4563e },	/* 29 */ { 3, 3,  45, 0x7803f986 },
	/* 2a */ { 1, 4, 433, 0xb69acec5 },	/* 2b */ { 3, 1,  36, 0x1eb73384 },
	/* 2c */ { 3, 2,  64, 0x090fa8ea },	/* 2d */ { 3, 3,  45, 0xfa799bb4 },
	/* 2e */ { 2, 2, 228, 0x91971209 },	/* 2f */ { 1, 1,   0, 0x0799b545 },
	/* 30 */ { 2, 2,  98, 0xfe36d0fc },	/* 31 */ { 4, 0, 164, 0x00000000 },
	/* 32 */ { 7, 4, 892, 0x0ef58b18 },	/* 33 */ { 3, 3,  44, 0x7cdd4e3a },
	/* 34 */ { 6, 3, 444, 0xb2fec518 },	/* 35 */ { 4, 0, 164, 0x00000000 },
	/* 36 */ { 3, 3, 627, 0x71b27422 },	/* 37 */ { 1, 1,   0, 0x00000000 },
	/* 38 */ { 4, 1,  38, 0xd18d5472 },	/* 39 */ { 3, 3,  45, 0x44fbb3ca },
	/* 3a */ { 1, 4, 433, 0xe5cd7cbf },	/* 3b */ { 3, 1,  36, 0x399f11a3 },
	/* 3c */ { 6, 3, 147, 0xe084ab58 },	/* 3d */ { 3, 3,  45, 0xd4a42147 },
	/* 3e */ { 2, 2, 228, 0x98ecf3c3 },	/* 3f */ { 1, 1,   0, 0x00000000 },
};
static int some(void)			/* a number: often a small one or one at the edge */
{
	static const int16_t edge[8] = { 0, 1, -1, 32767, -32768, 16384, -16384, -32767 };
	int v = (int16_t)chance(65536);
	unsigned k = chance(20);

	return k < 8 ? v : k < 17 ? v / (1 << chance(12)) : edge[chance(8)];
}
static uint32_t add(uint32_t h, int v) { return ((h ^ (v & 0xff)) * 16777619u ^ (v >> 8 & 0xff)) * 16777619u; }
/* 1F and its like give out the table of the chip, which we do not have */
static int known(unsigned c) { return (c & 0x17) != 0x17; }
enum { ANY, ZERO, NEAR } numbers;	/* any; all 0; a view as in a game, and points near what it looks at */
static uint32_t question(unsigned c, FILE *f, uint32_t h)
{
	static int at[3];		/* what the view looks at */
	int n[20], k = 0, out = want[c].out;

	for (; k < want[c].in; k++)
		n[k] = numbers == ZERO ? 0 : some();
	if (numbers == NEAR && (c & 15) == 2) {
		for (int i = 0; i < 3; i++)
			n[i] = at[i] = (int)chance(i < 2 ? 4096 : 256);
		n[3] = 64 + (int)chance(2000);
		n[4] = chance(2) ? 256 : 32 + (int)chance(500);
		n[5] = (int16_t)chance(65536);
		n[6] = 0x1000 + (int)chance(0x3000);
	}
	if (numbers == NEAR && (c & 15) == 6)
		for (int i = 0; i < 3; i++)
			n[i] = at[i] + (int)chance(800) - 400;
	if (numbers == NEAR && ((c & 15) == 10 || (c & 15) == 14))
		for (int i = 0; i < k; i++)
			n[i] = (int)chance(256) - 128;
	if ((c & 15) == 10)
		out *= 1 + (int)chance(3);	/* some lines more */
	byte(c);
	for (int i = 0; i < k; i++)
		word(n[i]);
	for (int i = 0; i < out; i++)
		h = add(h, n[k + i] = get());
	if ((c & 15) == 10)
		for (int i = 0; i < 4; i++)
			word(0x8000);
	if (f) {
		fputc((int)c, f);
		fputc(k, f);
		fputc(out, f);
		for (int i = 0; i < k + out; i++) {
			fputc(n[i] & 0xff, f);
			fputc(n[i] >> 8 & 0xff, f);
		}
	}
	return h;
}
/* the matrices and the view first: new ones now and then, and always all three, so that one is not taken for another */
static void set_up(unsigned c, FILE *f)
{
	static const uint8_t by[16] = { 0, 0, 0, 1, 0, 0, 2, 0, 0, 1, 2, 1, 0, 1, 2, 0 };

	for (unsigned m = 1; m < 0x31 && by[c & 15] == 1; m += 16)
		question(m, f, 0);
	if (by[c & 15] == 2)
		question(2, f, 0);
}
static void test_sums(FILE *f)
{
	for (unsigned c = 0; c < 64; c++) {
		uint32_t h = 2166136261u;
		char what[64];

		if (!want[c].out || !known(c))
			continue;
		seed = 1000 + c;
		chip->power(0);
		for (int i = 0; i < 4000; i++) {
			numbers = !i ? ZERO : i % 8 < 4 ? ANY : NEAR;
			if (i % 4 == 0)
				set_up(c, f);
			h = question(c, f, h);
		}
		numbers = ANY;
		snprintf(what, sizeof(what), "the answers of command %02x", c);
		if (f)
			fprintf(stderr, "%02x %08x\n", c, (unsigned)h);
		else
			is(what, (long)h, (long)want[c].sum);
	}
}

/* What random numbers seldom meet, with the answers of the present core: a point exactly beside the eye, neither before nor behind */
static void test_beside(void)
{
	static const int16_t t[4][13] = {
		{ 2440, 3491, 0, 283, 145, -17056, 13059, 2758, 3793, 0, -32767, 26960, 32767 },
		{ 292, 3830, 0, 391, 328, -23720, 13149, 582, 3554, 30, 15552, 32767, 32767 },
		{ 500, 700, 0, 1600, 256, 8192, 10240, -453, 1628, 888, -9072, 64, 32767 },
		{ 500, 700, 0, 1600, 256, 0, 10240, 488, 2030, 888, -6144, -160, 32767 },
	};

	for (int i = 0; i < 4; i++) {
		byte(0x02);
		for (int k = 0; k < 7; k++)
			word(t[i][k]);
		for (int k = 0; k < 4; k++)
			get();
		byte(0x06);
		for (int k = 7; k < 10; k++)
			word(t[i][k]);
		for (int k = 10; k < 13; k++)
			is("06, a point beside the eye", get(), t[i][k]);
	}
	byte(0x28);
	word(0); word(0); word(0);
	is("28, the length of nothing", get(), 0);
	sn.clock += 100;
}

/* ---------------------------------------------------------------- the ports and the time */

/* the chip has just got or given a number: it is busy for so many cycles of 7.6 MHz, and then the status is this */
static void busy(const char *what, unsigned cycles, unsigned then)
{
	uint32_t n = cycles * 723u / 256;		/* 21.477 / 7.6 */

	is(what, chip->read(sr) & 0x80, 0);
	is(what, (long)chip->silent(&(chip_byte_t){ sr, (uint8_t)(then & 0x7f) }, 1, 10000), (long)n);
	sn.clock += n - 1;
	is(what, chip->read(sr) & 0x80, 0);
	sn.clock++;
	is(what, chip->read(sr), (long)then);
}
static void test_ports(void)
{
	is("nothing asked: ready, one byte", chip->read(sr), 0x84);
	is("nothing asked: 80 in the port", chip->read(dr), 0x80);
	byte(0x00);
	busy("after the command: two bytes", 6, 0x80);
	byte(0x00);
	is("half of a number", chip->read(sr), 0x90);
	byte(0x40);
	busy("after the first number", 12, 0x80);
	word(0x2000);
	is("this is not what is there", stays(0x80), 0);
	busy("after the second one", 4, 0x80);
	is("it stays, too", stays(0x80), 100);
	is("that is over", stays(0x00), 0);
	is("two halves of the status", (long)chip->silent((const chip_byte_t[]){ { sr, 0x80 }, { sr + 1, 0x80 } }, 2, 100), 100);
	is("the data goes on when it is read", (long)chip->silent((const chip_byte_t[]){ { sr, 0x80 }, { dr, 0x80 } }, 2, 100), 0);
	is("4000 * 2000, low", chip->read(dr), 0x00);
	is("half of the answer", chip->read(sr), 0x90);
	is("4000 * 2000, high", chip->read(dr), 0x10);
	busy("after the answer", 4, 0x84);
	is("over", chip->read(sr), 0x84);
	is("80 behind it", chip->read(dr), 0x80);
	is("and again", chip->read(dr), 0x80);
	is("which starts nothing", chip->read(sr), 0x84);
	byte(0x04);					/* who does not wait gets the answer all the same */
	byte(0x00);
	is("not asked, so it is not busy any more", chip->read(sr), 0x90);
	byte(0x40);
	word(0x7fff);
	is("without a look at the status", get(), 0x7ffe);
	get();
	sn.clock += 20;
	for (unsigned c = 0x40; c < 0x100; c++) {
		byte(c);
		is("no command", chip->read(sr), 0x84);
	}
	/* the chip does not see whether the port was read or written */
	byte(0x20);
	chip->read(dr);
	chip->read(dr);
	word(0x4000);
	is("a number that was read, not written: what was in the port", get(), 0x11);
	byte(0x04);
	word(0);
	word(0x7fff);
	word(0x1234);
	is("a number that was written, not read: the next one", get(), 0x7ffe);
	sn.clock += 20;
	is("over, too", chip->read(sr), 0x84);
	chip->write(sr, 0x02);
	is("nobody writes the status", chip->read(sr), 0x84);
	/* the times after the single numbers (the manual) are together that of the command (SnesLab); each: the sum below */
	uint32_t each = 2166136261u;

	for (unsigned c = 0; c < 64; c++) {
		int line = (c & 15) == 10, n = 1 + want[c].in + (line ? 7 : want[c].out);
		long all = 0, just = want[c].cycles + (line ? 9 : 0);	/* 0A: with the second line, which ends it */
		char what[64];

		for (int i = 0; i < n; i++) {
			long before = all;

			if (!i)
				byte(c);
			else if (i <= want[c].in || i == n - 1)
				line || i <= want[c].in ? word(1000) : (void)get();
			else
				get();
			for (; !(chip->read(sr) & 0x80); all++)
				sn.clock++;
			each = add(each, (int)(all - before));
		}
		if (line) {
			is("0A waits for the last number", chip->read(sr), 0x80);
			word(0x8000);
			for (; !(chip->read(sr) & 0x80); all++)
				sn.clock++;
		}
		snprintf(what, sizeof(what), "how long command %02x takes: %ld clocks for %ld cycles", c, all, just);
		if (just)
			is(what, all <= just * 723 / 256 && all >= just * 723 / 256 - n - 1, 1);
		is(what, chip->read(sr), 0x84);
	}
	is("the time after each single number", (long)each, 0x800baae3L);
	/* a clock that has gone round between two questions */
	for (int by_run = 0; by_run < 2; by_run++) {
		byte(0x08);
		word(1); word(2); word(3);
		for (int i = 0; i < 12000; i++) {
			sn.clock += 357368;
			if (i % 60 == 0 || by_run)
				chip->run(sn.clock);
		}
		is("a command nobody asked for, 200 seconds later", chip->read(sr), 0x80);
		is("its answer", get(), 28);
		get();
	}
}
static void test_lines(void)			/* 0A goes on with the next line until the last number is written */
{
	int16_t a[4][4];

	byte(0x02);
	for (int i = 0; i < 7; i++)
		word(((const int[]){ 100, 200, 3000, 50, 256, 4000, 9000 })[i]);
	for (int i = 0; i < 4; i++)
		get();
	for (int k = 0; k < 4; k++) {
		byte(0x1a);
		word(40 + k);
		for (int i = 0; i < 4; i++)
			a[k][i] = (int16_t)get();
		busy("a line, and then the next one", 200, 0x80);
		for (int i = 0; i < 4; i++)
			word(0x8000);
		busy("the end of the lines", 7, 0x84);
	}
	byte(0x0a);
	word(40);
	for (int k = 0; k < 4; k++) {
		for (int i = 0; i < 4; i++)
			is("the next line by itself", get(), a[k][i]);
		busy("each line", 200, 0x80);
	}
	get(); get(); get();
	word(0x8000);
	busy("the last number was written: over", 7, 0x84);
	is("lines differ", a[0][0] != a[3][0], 1);
}

/*
 * 0E gives the place on the ground that the screen shows at a point (the manual).  So 06 must lead from there back to the point, and
 * the road that is drawn with 0A must have the place there, in any direction.  (In the present core it is so to the north and to the
 * south only.)  3 is what the rounding of all three leaves.
 */
static int far(int a, int b) { return a > b ? a - b : b - a; }
static void test_places_on_the_ground(void)
{
	for (int angle = -32768; angle < 32768; angle += 4096)
		for (int down = 0x2000; down <= 0x3000; down += 0x800)
			for (int h = -100; h <= 100; h += 50)
				for (int v = -20; v <= 80; v += 50) {
					int x, y, cx, cy, a, b, c, d;
					char what[96];

					snprintf(what, sizeof(what), "angle %d, %d, point %d %d", angle, down, h, v);
					byte(0x02);
					word(500); word(700); word(0); word(1600); word(256); word(angle); word(down);
					get(); get();
					cx = get(); cy = get();
					byte(0x0e);
					word(h); word(v);
					x = get(); y = get();
					byte(0x06);
					word(x); word(y); word(0);
					is(what, far(get(), h) <= 3, 1);
					is(what, far(get(), v) <= 3, 1);
					get();
					byte(0x1a);
					word(v);
					a = get(); b = get(); c = get(); d = get();
					for (int i = 0; i < 4; i++)
						word(0x8000);
					is(what, far(x, cx + (a * h + b * v) / 256) <= 3, 1);
					is(what, far(y, cy + (c * h + d * v) / 256) <= 3, 1);
				}
}

/* ---------------------------------------------------------------- where it lies, and in which cartridges */

static int is_memory(uint32_t a) { return cart_place(a & ~0x1fffu, 0) != NULL; }
static void place(const char *what, uint32_t a, int kind)	/* 0 nobody, 1 data, 2 status */
{
	for (uint32_t b = a; b <= (a | 0x800000); b += 0x800000) {
		char s[96];

		snprintf(s, sizeof(s), "%s at %06x", what, (unsigned)b);
		is(s, is_memory(b) ? 3 : 0, kind == 3 ? 3 : 0);
		if (kind == 3)
			continue;
		is(s, cart_place(b & ~0x1fffu, 1) == NULL, 1);
		is(s, chip->read(b), kind == 0 ? -1 : kind == 1 ? 0x80 : 0x84);
		/* 21 goes to the chip only at its data port */
		chip->write(b, 0x21);
		sn.clock += 6 * 723 / 256;
		is(s, chip->read(kind == 0 ? sr : a | (cart.map == LOROM ? 0x4000 : 0x1000)), kind == 1 ? 0x80 : 0x84);
		chip->power(1);
	}
}
static void test_places(void)
{
	is("LoROM", begin("FROG", 0, 0x100000, 3, 0), 1);
	sr = 0x30c000;
	place("LoROM", 0x308000, 1);
	place("LoROM", 0x3fbfff, 1);
	place("LoROM", 0x30c000, 2);
	place("LoROM", 0x3fffff, 2);
	place("LoROM", 0x2f8000, 3);
	place("LoROM", 0x608000, 3);
	place("LoROM", 0x408000, 3);
	place("LoROM, work memory", 0x300000, 3);
	place("LoROM, work memory", 0x3f0000, 3);
	place("LoROM, nobody", 0x306000, 0);
	is("LoROM with a battery", begin("FROG", 0, 0x100000, 5, 3), 1);
	place("LoROM with a battery", 0x208000, 1);
	place("LoROM with a battery", 0x3fc000, 2);
	place("LoROM with a battery", 0x1f8000, 3);
	place("LoROM with a battery", 0x700000, 3);
	place("LoROM with a battery, work memory", 0x200000, 3);
	is("its memory", (long)cart.sram_size, 8192);
	is("LoROM of 2 MB", begin("FROG", 0, 0x200000, 5, 3), 1);
	sr = 0x604000;
	place("LoROM of 2 MB", 0x600000, 1);
	place("LoROM of 2 MB", 0x6f3fff, 1);
	place("LoROM of 2 MB", 0x6f4000, 2);
	place("LoROM of 2 MB", 0x308000, 3);
	place("LoROM of 2 MB", 0x700000, 3);
	place("LoROM of 2 MB", 0x608000, 3);
	place("LoROM of 2 MB", 0x5f8000, 3);
	is("HiROM", begin("FROG", 1, 0x80000, 3, 0), 1);
	sr = 0x007000;
	place("HiROM", 0x006000, 1);
	place("HiROM", 0x1f6fff, 1);
	place("HiROM", 0x1f7000, 2);
	place("HiROM", 0x2f7fff, 2);
	place("HiROM", 0x006000, 1);
	place("HiROM", 0x008000, 3);
	place("HiROM", 0x406000, 3);
	place("HiROM, nobody", 0x005000, 0);
	is("HiROM with a battery", begin("SUPER MARIO KART", 1, 0x80000, 5, 1), 1);
	place("HiROM with a battery", 0x006000, 1);
	place("HiROM with a battery", 0x1f7000, 2);
	place("HiROM with a battery", 0x206000, 3);
	place("HiROM with a battery", 0x306000, 3);
	is("its memory, too", (long)cart.sram_size, 2048);
	is("no DSP-1: DSP-2", begin("DUNGEON MASTER", 0, 0x100000, 5, 5), 0);
	is("no DSP-1: DSP-3", begin("SD \xb6\xde\xdd\xc0\xde\xd1GX", 0, 0x100000, 5, 3), 0);
	is("no DSP-1: DSP-4", begin("TOP GEAR 3000", 0, 0x100000, 3, 3), 0);
	is("no DSP-1: DSP-4 in Japan", begin("PLANETS CHAMP TG3000", 0, 0x100000, 3, 3), 0);
	is("a DSP-1 all the same", begin("SD F-1 GRAND PRIX", 1, 0x80000, 5, 1), 1);
	is("a DSP-1 all the same", begin("FROG GX", 0, 0x100000, 3, 0), 1);
	is("no chip", begin("FROG", 0, 0x100000, 2, 3), 1);
	is("no chip", chip == NULL, 1);
	is("LoROM again", begin("FROG", 0, 0x100000, 3, 0), 1);
	sr = 0x30c000;
}

/* ---------------------------------------------------------------- states */

static void test_states(void)
{
	uint8_t *was = malloc(chip->state), *then = malloc(chip->state);
	unsigned kept = 0, outside = 0;

	/* a state at any byte: from there on everything is the same */
	seed = 77;
	for (int i = 0; i < 300; i++) {
		uint32_t s = seed, clock = sn.clock;
		int stop = (int)chance(30);
		uint32_t h[2] = { 0, 0 };

		memcpy(was, sn.chip, chip->state);
		for (int again = 0; again < 2; again++) {
			memcpy(sn.chip, was, chip->state);
			sn.clock = clock;
			seed = s + 1;
			for (int k = 0; k < 60; k++) {
				if (again && k == stop) {	/* somebody else's machine in between */
					is("a state of its own fits", chip->fits(sn.chip), 1);
					memcpy(then, sn.chip, chip->state);
					memset(sn.chip, 0xff, chip->state);
					memcpy(sn.chip, then, chip->state);
				}
				sn.clock += chance(500);
				switch (chance(4)) {
				case 0: h[again] = add(h[again], chip->read(sr)); break;
				case 1: h[again] = add(h[again], chip->read(dr)); break;
				default: chip->write(dr, (uint8_t)chance(chance(2) ? 64 : 256)); break;
				}
			}
		}
		is("the same after a state", (long)h[0], (long)h[1]);
	}
	/* a reset keeps the matrices */
	chip->power(0);
	byte(0x01);
	word(0x7fff); word(0); word(0); word(0);
	byte(0x0d);
	word(5);
	byte(7);				/* and half of the next number */
	chip->power(1);
	is("after a reset it waits for a command", chip->read(sr), 0x84);
	byte(0x0d);
	word(0x4000); word(0); word(0);
	is("and has its matrix", get(), 0x1ffe);
	get(); get();
	/* what fits, leads nowhere outside: the bytes behind the state stay */
	for (int i = 0; i < 100000; i++) {
		for (unsigned k = 0; k < sizeof(keep); k++)
			keep[k] = (uint8_t)(k >= chip->state ? 0xa5 : chance(k < 16 && chance(4) ? 4 : 256));
		if (!chip->fits(keep))
			continue;
		kept++;
		memcpy(sn.chip, keep, sizeof(keep));
		for (int k = 0; k < 40; k++)
			chance(3) ? chip->write(dr, (uint8_t)chance(256)) : (void)chip->read(chance(2) ? dr : sr);
		outside += memcmp((const uint8_t *)sn.chip + chip->state, keep + chip->state, sizeof(keep) - chip->state) != 0;
	}
	is("a state that fits writes nothing outside", outside, 0);
	memset(sn.chip, 0, sizeof(keep));
	is("some of the random states fit", kept > 100, 1);
	is("not all of them", kept < 150000, 1);
	chip->power(0);
	free(was);
	free(then);
}

int main(int n, char **v)
{
	if (!begin("FROG", 0, 0x100000, 3, 0) || !chip || strcmp(chip->name, "DSP-1")) {
		printf("  WRONG: no DSP-1\n");
		return 1;
	}
	if (n > 3 && !strcmp(v[1], "ask")) {
		seed = (uint32_t)atoi(v[2]) * 2654435761u | 1;
		for (int i = atoi(v[3]); i > 0; i--) {
			unsigned c = chance(2) ? chance(64) : (const uint8_t[]){ 0x02, 0x06, 0x0a, 0x0e, 0x14, 0x1c, 0x28, 0x10 }[chance(8)];

			numbers = i % 64 >= 32 ? NEAR : ANY;
			if (i % 32 == 0)
				question(2, stdout, 0);
			if (known(c))
				question(c, stdout, 0);
		}
		return 0;
	}
	if (n > 1 && !strcmp(v[1], "sums")) {
		test_sums(stdout);
		return 0;
	}
	test_ports();
	test_beside();
	test_lines();
	test_places_on_the_ground();
	test_places();
	test_states();
	test_sums(NULL);
	printf("DSP-1: %d checks, %d wrong\n", checks, bad);
	return bad != 0;
}
