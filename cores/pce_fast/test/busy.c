/* SPDX-License-Identifier: MIT
 *
 * busy.c, for HuC: the most that a card game can plausibly ask for at 256
 * pixels.  A full background that scrolls, 64 moving sprites of 32 x 32 (16
 * cells on nearly every line, no empty pixels), six wave channels with notes
 * that change, and tiles that are random numbers.  For measuring; it is not
 * a game and has nothing of one.  How to build it: README.md, "Programs".
 */
#include <huc.h>
unsigned int f, i, x, seed;
unsigned char ch, n;
const unsigned int notes[] = { 254, 202, 170, 127, 101, 85, 226, 190, 151, 113, 95, 75 };
int tile[16];
int map[32];
const int pal[] = { 0x000,0x007,0x038,0x1c0,0x03f,0x1f8,0x1c7,0x1ff,0x092,0x124,0x0db,0x16d,0x052,0x111,0x0aa,0x155 };

void sound(void)
{
	for (ch = 0; ch < 6; ch++) {
		poke(0x0800, ch);
		x = notes[(f >> 4) + ch + ch & 7] ;
		poke(0x0802, x & 255);
		poke(0x0803, x >> 8);
		poke(0x0804, 0x80 | 28 - (f & 15 ) );
		poke(0x0805, 0xff);
	}
}

void main(void)
{
	cls();
	disp_off();
	load_palette(0, pal, 1);
	load_palette(16, pal, 1);
	seed = 1;
	for (i = 0; i < 256; i++) {	/* tiles and sprites with a pattern that is never empty */
		for (n = 0; n < 16; n++) {
			seed = seed * 25173 + 13849;
			tile[n] = seed;
		}
		load_vram(0x1000 + i * 16, tile, 16);
		load_vram(0x5000 + i * 16, tile, 16);
	}
	for (i = 0; i < 64; i++) {
		for (n = 0; n < 32; n++) {
			seed = seed * 25173 + 13849;
			map[n] = 0x100 + ((seed >> 5) & 255);
		}
		load_vram(i * 32, map, 32);
	}
	poke(0x0801, 0xff);
	for (ch = 0; ch < 6; ch++) {
		poke(0x0800, ch);
		poke(0x0804, 0);
		for (n = 0; n < 32; n++)
			poke(0x0806, (n * (ch + 3)) & 31);
	}
	init_satb();
	for (i = 0; i < 64; i++) {
		spr_set(i);
		spr_pattern(0x5000 + (i & 7) * 0x100);
		spr_ctrl(FLIP_MAS | SIZE_MAS, SZ_32x32);
		spr_pal(0);
		spr_pri(i & 1);
	}
	disp_on();
	for (;;) {
		for (i = 0; i < 64; i++) {
			spr_set(i);
			spr_x(((i & 7) << 5) + (f + i & 7));
			spr_y((i >> 3) * 28);
		}
		satb_update();
		scroll(0, f, f >> 1, 0, 223, 0xC0);
		sound();
		f++;
		vsync(0);
	}
}
