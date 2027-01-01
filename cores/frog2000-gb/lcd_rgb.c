/* SPDX-License-Identifier: MIT
 *
 * lcd_rgb.c: what the colours of the two machines are on our screen.
 *
 * The Game Boy Color's screen is not one of today: its colours are paler and run into each other.  How they look there
 * nobody has published as a formula, so this one is fitted to what the card showed until now: our own test program
 * showed all 32,768 colours in the core before this one, as a black box, and the numbers below are the best three sums
 * for what came out (less than one step of 31 off on average; red and blue are the same in 97 of 100 colours; green
 * has one bit more here).  Each of red, green and blue becomes light (step / 31) ^ 1.7, the screen's three are sums
 * of the three lights in 256ths, and light becomes a step again with ^ (1 / 2.2).
 * No source of an emulator was read for it.
 */
#include "gb.h"

#ifdef PLAIN_COLOURS		/* for test/suites.py: the numbers as the chip has them */
const uint16_t lcd_grey[4] = { 0xffff, 0xad55, 0x52aa, 0x0000 };
uint16_t lcd_rgb(unsigned c)
{
	return (uint16_t)((c & 31) << 11 | (c >> 5 & 31) << 6 | (c >> 9 & 1) << 5 | (c >> 10 & 31));
}
#else
/* 65535 * (i / 31) ^ 1.7 */
static const uint16_t light[32] = {
	0, 191, 621, 1237, 2017, 2947, 4018, 5222, 6553, 8005, 9575, 11260, 13055, 14958,
	16966, 19077, 21289, 23601, 26009, 28513, 31111, 33801, 36583, 39454, 42415, 45463, 48597, 51818,
	55122, 58511, 61982, 65535 };
/* the least light for each step but the first: of 31, and of 63 */
static const uint16_t step31[31] = {
	8, 84, 258, 541, 939, 1460, 2109, 2889, 3804, 4859, 6055, 7397, 8886, 10525,
	12317, 14263, 16366, 18628, 21051, 23635, 26384, 29299, 32381, 35631, 39052, 42645, 46411, 50352,
	54468, 58761, 63233 };
static const uint16_t step63[63] = {
	2, 18, 55, 114, 198, 307, 443, 607, 800, 1021, 1273, 1555, 1867, 2212,
	2588, 2997, 3439, 3914, 4423, 4966, 5544, 6156, 6804, 7487, 8206, 8961, 9752, 10580,
	11445, 12347, 13286, 14263, 15279, 16332, 17424, 18554, 19723, 20932, 22179, 23466, 24793, 26160,
	27567, 29014, 30502, 32030, 33599, 35209, 36861, 38553, 40288, 42063, 43881, 45741, 47643, 49588,
	51574, 53604, 55676, 57792, 59950, 62152, 64397 };

const uint16_t lcd_grey[4] = { 0xffdf, 0xa514, 0x528a, 0x0000 };

/* light / 64 -> RGB565 of that much green, and behind it of red and blue */
static uint16_t green[1024], red_blue[1024];

static void make(void)
{
	unsigned a = 0, b = 0;

	for (unsigned i = 0; i < 1024; i++) {
		while (a < 31 && i * 64 + 32 >= step31[a])
			a++;
		while (b < 63 && i * 64 + 32 >= step63[b])
			b++;
		green[i] = (uint16_t)(b << 5);
		red_blue[i] = (uint16_t)(a << 11 | a);
	}
}

uint16_t lcd_rgb(unsigned colour)
{
	const int r = light[colour & 31], g = light[colour >> 5 & 31], b = light[colour >> 10 & 31];
	int red = 197 * r + 58 * g - 15 * b;

	if (!green[1023])
		make();
	if (red < 0)
		red = 0;
	return (uint16_t)((red_blue[red >> 14] & 0xf800) | green[(29 * r + 154 * g + 49 * b) >> 14] |
		(red_blue[(47 * r + 18 * g + 176 * b) >> 14] & 31));
}
#endif
