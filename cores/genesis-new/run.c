/* SPDX-License-Identifier: MIT
 *
 * run.c: runs a game file on a computer and writes down what it does, shows and plays
 *
 *   run GAME [-n FRAMES] [-t FROM-TO] [-z FROM-TO] [-m FILE] [-w FILE] [-p FILE] [-v FILE] [-b FRAME:BUTTONS]...
 *       [-s FRAME] [-l STATE] [-o FRAME:STATE]... [-f 1]
 *
 *   -t   a line for each instruction of the first processor in these frames: address, registers, line and clock in it
 *   -z   the same for the Z80 of the Genesis
 *   -m   writes a sum of each memory for each frame: frame, work memory, picture memory, memory of the Z80, colours,
 *        VSRAM, registers of the picture chip, sound, picture
 *   -w   writes the sound to a file: a WAV with two channels
 *   -p   writes the last picture as a PPM file
 *   -v   writes all pictures: width and height as 16 bits, then the dots as in md_picture
 *   -b   from this frame on, these buttons are down (hex, PAD_... of md.h; the second pad in the upper 16 bits)
 *   -s   a state is taken after this frame and loaded again at once: nothing may change
 *   -l   starts from a state (the block md, as -o writes it)
 *   -o   writes the state after this frame, any number of times
 *   -f   1: the Z80 is brought up behind each instruction of the 68000: the result has to be the same (md_fine in md.h)
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "md.h"

static unsigned clock_in_line(uint32_t clock) { return clock - md.vdp.line_at; }

static void line_z80(void)
{
	const z80_t *c = &md.z80;

	printf("%04x af%02x%02x bc%02x%02x de%02x%02x hl%02x%02x ix%04x iy%04x sp%04x i%02x %d%d v%03u h%04u\n",
	       c->pc, c->a, c->f, c->b, c->c, c->d, c->e, c->h, c->l, c->ix, c->iy, c->sp, c->i, c->iff1, c->im,
	       md.vdp.line, clock_in_line(cart.machine == GENESIS ? md.z80_clock : md.clock));
}
static void line_68k(void)
{
	const m68k_t *c = &md.cpu;

	printf("%06x %04x d", c->pc & 0xffffff, c->next[0]);
	for (int i = 0; i < 8; i++)
		printf(" %08x", c->d[i]);
	printf(" a");
	for (int i = 0; i < 8; i++)
		printf(" %08x", c->a[i]);
	printf(" sr%04x v%03u h%04u\n", c->sr, md.vdp.line, clock_in_line(md.clock));
}
static uint32_t sum_on(uint32_t h, const void *from, size_t n)		/* FNV-1a */
{
	const uint8_t *p = from;

	while (n--)
		h = (h ^ *p++) * 16777619u;
	return h;
}
static uint32_t sum(const void *from, size_t n) { return sum_on(2166136261u, from, n); }
static uint32_t sum_of_picture(void)			/* what is beside it counts for nobody */
{
	uint32_t h = 2166136261u;

	for (unsigned y = 0; y < md_lines; y++)
		h = sum_on(h, md_picture[y], md_width * sizeof(**md_picture));
	return h;
}
static void word(FILE *f, unsigned v, int n)
{
	while (n--) {
		fputc((int)(v & 255), f);
		v >>= 8;
	}
}
static void wav_head(FILE *f, unsigned samples)
{
	unsigned rate = (cart.pal ? MCLK_PAL : MCLK_NTSC) / MCLK_FM;

	fwrite("RIFF", 1, 4, f); word(f, 36 + samples * 4, 4);
	fwrite("WAVEfmt ", 1, 8, f); word(f, 16, 4); word(f, 1, 2); word(f, 2, 2);
	word(f, rate, 4); word(f, rate * 4, 4); word(f, 4, 2); word(f, 16, 2);
	fwrite("data", 1, 4, f); word(f, samples * 4, 4);
}
static FILE *open_or_end(const char *name)
{
	FILE *f = fopen(name, "wb");

	if (!f) {
		perror(name);
		exit(2);
	}
	return f;
}

static unsigned machine_of(const char *name)		/* what the name of the file says */
{
	const char *dot = strrchr(name, '.');

	if (dot && !strcasecmp(dot, ".sms"))
		return MASTER_SYSTEM;
	return dot && !strcasecmp(dot, ".gg") ? GAME_GEAR : GENESIS;
}

uint16_t md_rgb[3][16];			/* md_picture keeps its plain steps */

enum { BUTTONS_MOST = 4096, OUTS_MOST = 4096 };
int main(int n, char **v)
{
	static unsigned at[BUTTONS_MOST], what[BUTTONS_MOST];
	static const char *out[OUTS_MOST];
	unsigned frames = 60, from = 1, to = 0, zfrom = 1, zto = 0, buttons = 0, samples = 0, state = ~0u, outs = 0;
	FILE *f, *sums = NULL, *wav = NULL, *all = NULL;
	const char *last = NULL, *why, *start = NULL;
	uint8_t *file;
	uint16_t *room;
	long size;

	if (n < 2 || !(f = fopen(v[1], "rb"))) {
		fprintf(stderr, "run GAME [options], see the top of run.c\n");
		return 2;
	}
	for (unsigned i = 0; i < 48; i++)
		md_rgb[i / 16][i % 16] = (uint16_t)(i % 16 << i / 16 * 4);
	for (int i = 2; i + 1 < n; i += 2) {
		const char *a = v[i + 1];

		switch (v[i][0] == '-' ? v[i][1] : 0) {
		case 'n': frames = (unsigned)strtoul(a, NULL, 0); break;
		case 't': sscanf(a, "%u-%u", &from, &to); break;
		case 'z': sscanf(a, "%u-%u", &zfrom, &zto); break;
		case 'm': sums = open_or_end(a); break;
		case 'w': wav = open_or_end(a); break;
		case 'p': last = a; break;
		case 'v': all = open_or_end(a); break;
		case 's': state = (unsigned)strtoul(a, NULL, 0); break;
		case 'l': start = a; break;
		case 'o':
			if (outs == OUTS_MOST || !strchr(a, ':')) {
				fprintf(stderr, "run: -o %s: FRAME:STATE, up to %d times\n", a, OUTS_MOST);
				return 2;
			}
			out[outs++] = a;
			break;
		case 'f': md_fine = *a != '0'; break;
		case 'b':
			if (buttons == BUTTONS_MOST || sscanf(a, "%u:%x", &at[buttons], &what[buttons]) != 2) {
				fprintf(stderr, "run: -b %s: FRAME:BUTTONS, up to %d times\n", a, BUTTONS_MOST);
				return 2;
			}
			buttons++;
			break;
		default: fprintf(stderr, "run: %s?\n", v[i]); return 2;
		}
	}
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	rewind(f);
	file = malloc((size_t)size + 1);
	room = aligned_alloc(0x10000, ((size_t)size + 0x80000 + 0xffff) & ~(size_t)0xffff);
	if (!file || !room || fread(file, 1, (size_t)size, f) != (size_t)size)
		return 2;
	fclose(f);
	memset(room, 0, ((size_t)size + 0x80000 + 0xffff) & ~(size_t)0xffff);
	why = cart_load(file, (uint32_t)size, room, machine_of(v[1]));
	free(file);
	if (why) {
		free(room);
		fprintf(stderr, "run: %s\n", why);
		return 1;
	}
	md_power();
	if (start) {
		size_t k = offsetof(md_t, sram) + cart.sram_size;
		uint8_t *copy = malloc(k + 1);

		f = fopen(start, "rb");
		if (!f || fread(copy, 1, k + 1, f) != k || !md_fits(copy)) {
			fprintf(stderr, "run: %s is no state of this game\n", start);
			return 1;
		}
		fclose(f);
		memcpy(&md, copy, k);
		cart.machine == GENESIS ? vdp_loaded() : vdp4_loaded();
		free(copy);
	}
	if (wav)
		wav_head(wav, 0);
	for (unsigned i = 0; i < frames; i++) {
		for (unsigned k = 0; k < buttons; k++)
			if (at[k] == i) {
				md.pressed[0] = (uint16_t)what[k];
				md.pressed[1] = (uint16_t)(what[k] >> 16);
			}
		md_trace = i >= from && i <= to ? cart.machine == GENESIS ? line_68k : line_z80 : NULL;
		md_trace_z80 = i >= zfrom && i <= zto ? line_z80 : NULL;
		md_frame();
		if (i == state) {
			size_t k = offsetof(md_t, sram) + cart.sram_size;
			uint8_t *copy = malloc(k);

			memcpy(copy, &md, k);
			memset(&md, 0xa5, sizeof(md));
			if (!md_fits(copy)) {
				fprintf(stderr, "run: the state is refused\n");
				return 1;
			}
			memcpy(&md, copy, k);
			cart.machine == GENESIS ? vdp_loaded() : vdp4_loaded();
			free(copy);
		}
		for (unsigned k = 0; k < outs; k++)
			if (strtoul(out[k], NULL, 0) == i) {
				f = open_or_end(strchr(out[k], ':') + 1);
				fwrite(&md, 1, offsetof(md_t, sram) + cart.sram_size, f);
				fclose(f);
			}
		if (sums)
			fprintf(sums, "%u %08x %08x %08x %08x %08x %08x %08x %08x\n", i, sum(md.ram, sizeof(md.ram)),
				sum(md.vram, sizeof(md.vram)), sum(md.zram, sizeof(md.zram)),
				sum(md.vdp.cram, sizeof(md.vdp.cram)), sum(md.vdp.vsram, sizeof(md.vdp.vsram)),
				sum(md.vdp.reg, sizeof(md.vdp.reg)), sum(md_sound, md_sounds * sizeof(*md_sound)),
				sum_of_picture());
		if (wav)
			fwrite(md_sound, sizeof(*md_sound), md_sounds, wav);
		samples += md_sounds;
		md_sounds = 0;
		if (all) {
			word(all, md_width, 2);
			word(all, md_lines, 2);
			for (unsigned y = 0; y < md_lines; y++)
				fwrite(md_picture[y], 2, md_width, all);
		}
	}
	if (last) {
		unsigned most = cart.machine == GENESIS ? 14 : 15;

		f = open_or_end(last);
		fprintf(f, "P6 %u %u 255\n", md_width, md_lines);
		for (unsigned y = 0; y < md_lines; y++)
			for (unsigned x = 0; x < md_width; x++)
				for (int k = 0; k < 12; k += 4)
					fputc((int)((md_picture[y][x] >> k & 15) * 255 / most), f);
		fclose(f);
	}
	if (wav) {
		rewind(wav);
		wav_head(wav, samples);
		fclose(wav);
	}
	return 0;
}
