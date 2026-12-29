/* SPDX-License-Identifier: MIT
 *
 * run.c: runs a game file on a computer and writes down what it does, shows and plays
 *
 *   run GAME [-n FRAMES] [-t FROM-TO] [-x] [-m FILE] [-d FILE] [-w FILE] [-p FILE] [-v FILE] [-b FRAME:BUTTONS]...
 *
 *   -t   a line for each instruction of these frames: bank and address, registers, line and clock
 *   -x   the text on the screen, as far as the first map holds plain letters (the programs of PeterLemon/SNES)
 *   -m   writes a sum of each memory for each frame: frame, wram, vram, cgram, oam
 *   -d   writes WRAM and VRAM after each frame, 196,608 bytes
 *   -w   writes the sound to a file: a WAV of 32,000 samples a second, two channels
 *   -p   writes the last picture as a PPM file of 512 x 448 (or 478) pixels
 *   -v   writes all pictures: 512 x 478 pixels of 16 bits, 0bbbbbgggggrrrrr, then the brightness of the 478 rows
 *   -b   from this frame on, these buttons are down (hex, as in 4218)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "snes.h"

static void line(void)
{
	const ref_t *c = &sn.cpu;

	printf("%02x%04x a%04x x%04x y%04x s%04x d%04x db%02x p%02x e%d v%03u h%04d\n", c->pb, c->pc, c->a, c->x, c->y,
	       c->s, c->d, c->db, c->p, c->e, sn.v, sn.h);
}
static uint32_t sum(const uint8_t *p, size_t n)		/* FNV-1a */
{
	uint32_t h = 2166136261u;

	while (n--)
		h = (h ^ *p++) * 16777619u;
	return h;
}
/* the text on the screen; whenever a program clears it, what was there is printed first */
static void screen(int last)
{
	static char was[33 * 32 + 1];
	static unsigned had;
	char now[33 * 32 + 1], *p = now;
	unsigned at = (sn.reg[0x07] & 0xfcu) << 9, letters = 0;

	for (unsigned y = 0; y < 32; y++) {
		char *end = p;

		for (unsigned x = 0; x < 32; x++) {
			uint8_t c = sn.vram[(at + (y * 32 + x) * 2) & 0xffff];

			*p++ = c > 0x20 && c < 0x7f ? (char)c : ' ';
			if (p[-1] != ' ') {
				end = p;
				letters++;
			}
		}
		if (end != p - 32) {
			p = end;
			*p++ = '\n';
		} else
			p = end;
	}
	*p = 0;
	if (letters < had)
		printf("%s", was);
	memcpy(was, now, sizeof(was));
	had = letters;
	if (last)
		printf("%s", now);
}
/* a part of a colour, 0-31, with the brightness of its row */
static unsigned part(unsigned row, unsigned x, int shift)
{
	unsigned b = snes_bright[row];

	return b ? (snes_picture[row][x] >> shift & 31u) * (b + 1) / 16 : 0;
}
static void ppm(FILE *f)
{
	unsigned rows = sn.reg[0x33] & 4 ? 478 : 448;

	fprintf(f, "P6\n512 %u\n255\n", rows);
	for (unsigned y = 0; y < rows; y++)
		for (unsigned x = 0; x < 512; x++)
			for (int s = 0; s < 15; s += 5)
				fputc((int)(part(y, x, s) * 255 / 31), f);
}
static void le(FILE *f, uint32_t v, int bytes)
{
	for (; bytes--; v >>= 8)
		fputc((int)(v & 0xff), f);
}
static void wav(FILE *f, uint32_t bytes)
{
	fwrite("RIFF", 1, 4, f);
	le(f, 36 + bytes, 4);
	fwrite("WAVEfmt ", 1, 8, f);
	le(f, 16, 4);
	le(f, 1, 2);
	le(f, 2, 2);
	le(f, 32000, 4);
	le(f, 128000, 4);
	le(f, 4, 2);
	le(f, 16, 2);
	fwrite("data", 1, 4, f);
	le(f, bytes, 4);
}
int main(int n, char **v)
{
	unsigned frames = 60, from = 1, to = 0, nb = 0, text = 0;
	struct { unsigned frame, mask; } b[1024];
	FILE *f, *m = NULL, *d = NULL, *w = NULL, *pf = NULL, *vf = NULL;
	uint8_t *rom;
	long size;
	const char *why;

	if (n < 2 || !(f = fopen(v[1], "rb"))) {
		fprintf(stderr, "run GAME [-n FRAMES] [-t FROM-TO] [-x] [-m FILE] [-d FILE] [-w FILE] [-p FILE] [-v FILE] [-b FRAME:BUTTONS]...\n");
		return 2;
	}
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	rewind(f);
	rom = malloc((size_t)size + 1);
	if (!rom || fread(rom, 1, (size_t)size, f) != (size_t)size)
		return 2;
	fclose(f);
	for (int i = 2; i < n; i++) {
		if (!strcmp(v[i], "-x"))
			text = 1;
		else if (i + 1 == n)
			return 2;
		else if (!strcmp(v[i], "-n"))
			frames = (unsigned)atoi(v[++i]);
		else if (!strcmp(v[i], "-t"))
			sscanf(v[++i], "%u-%u", &from, &to);
		else if (!strcmp(v[i], "-m"))
			m = fopen(v[++i], "w");
		else if (!strcmp(v[i], "-d"))
			d = fopen(v[++i], "wb");
		else if (!strcmp(v[i], "-p"))
			pf = fopen(v[++i], "wb");
		else if (!strcmp(v[i], "-v"))
			vf = fopen(v[++i], "wb");
		else if (!strcmp(v[i], "-w")) {
			if ((w = fopen(v[++i], "wb")))
				wav(w, 0);
		} else if (!strcmp(v[i], "-b") && nb < 1024 && sscanf(v[++i], "%u:%x", &b[nb].frame, &b[nb].mask) == 2)
			nb++;
	}
	if ((why = cart_load(rom, (uint32_t)size))) {
		fprintf(stderr, "%s: %s\n", v[1], why);
		return 1;
	}
	snes_power();
	for (unsigned i = 0; i < frames; i++) {
		for (unsigned k = 0; k < nb; k++)
			if (b[k].frame <= i)
				sn.joy_in[0] = (uint16_t)b[k].mask;
		snes_trace = i >= from && i <= to ? line : NULL;
		snes_frame();
		if (w)
			for (unsigned k = 0; k < snes_sounds; k++) {
				le(w, (uint16_t)snes_sound[k][0], 2);
				le(w, (uint16_t)snes_sound[k][1], 2);
			}
		snes_sounds = 0;
		if (vf) {
			for (unsigned y = 0; y < SCREEN_ROWS; y++)
				for (unsigned x = 0; x < 512; x++)
					le(vf, snes_picture[y][x], 2);
			fwrite(snes_bright, 1, sizeof(snes_bright), vf);
		}
		if (text)
			screen(0);
		if (d) {
			fwrite(sn.wram, 1, sizeof(sn.wram), d);
			fwrite(sn.vram, 1, sizeof(sn.vram), d);
		}
		if (m)
			fprintf(m, "%u %08x %08x %08x %08x\n", i, sum(sn.wram, sizeof(sn.wram)), sum(sn.vram, sizeof(sn.vram)),
				sum(sn.cgram, sizeof(sn.cgram)), sum(sn.oam, sizeof(sn.oam)));
	}
	if (text)
		screen(1);
	printf("%s: %u frames, pc %02x%04x%s, forced blank %d\n", cart.title, frames, sn.cpu.pb, sn.cpu.pc,
	       sn.cpu.stopped ? " (stopped)" : "", sn.reg[0] >> 7);
	if (pf) {
		ppm(pf);
		fclose(pf);
	}
	if (vf)
		fclose(vf);
	if (d)
		fclose(d);
	if (w) {
		uint32_t bytes = (uint32_t)ftell(w) - 44;

		rewind(w);
		wav(w, bytes);
		fclose(w);
	}
	if (m)
		fclose(m);
	free(rom);
	return 0;
}
