/* SPDX-License-Identifier: MIT
 *
 * run.c: runs a game file on a computer, in the simple version.  It is not in the core.
 *
 *   gb-run [options] FILE
 *     -n N        so many runs (pictures), default 60
 *     -k SCRIPT   buttons: lines "RUN MASK", MASK in hex, bits as libretro numbers them (1 B, 4 select, 8 start,
 *                 10 up, 20 down, 40 left, 80 right, 100 A)
 *     -b          stop when LD B,B is done (40): mooneye's tests and others say so that they are ready
 *     -p FILE     the last picture as a PPM file;  -P DIR  all of them, DIR/000000.ppm ...
 *     -w FILE     the sound as a WAV file
 *     -m A:N      N bytes of memory from A on at the end, in hex; can be given more than once
 *     -s          what goes out of the serial port, as text
 *     -S FILE     battery memory: read at the start, written at the end
 *     -t N        write the registers before each of the first N instructions to stderr
 *     -g N        -t begins with instruction N
 *     -d          the machine as a DMG, -c as a CGB, whatever the game says
 *     -r          at the end a line with the registers of the processor
 *     -H FILE     a line for each run: its number, gb.clock, sums of the state but the battery memory, of that, of the
 *                 picture and of the sound: two versions of the core can be compared by them
 *     -o RUN:FILE the state (the block gb) before this run, any number of times;  -l FILE  starts from one
 *     -R N        each Nth run is done twice, the second time from a saved state: they must be the same; exit code 4
 *     -x HEX      run R is blind (nobody sees its picture) if bit R % 32 is set
 *
 * It prints a line at the end: "runs N clock C registers AF BC DE HL SP PC, sums of picture and sound".
 * No source of an emulator was read for it.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gb.h"

static unsigned long long steps, trace_from;
static long trace_n;
static int stop_at_ldbb, stopped;
static uint8_t serial_before;
static int serial_out;

static void each(void)
{
	const sm83_t *c = &gb.cpu;
	const uint8_t op = gb_read(c->pc);

	if (trace_n && steps >= trace_from) {
		fprintf(stderr, "%04x %02x af=%04x bc=%04x de=%04x hl=%04x sp=%04x ime=%d "
			"clock=%u line=%u dot=%u mode=%u if=%02x ie=%02x\n",
			c->pc, op, c->af, c->bc, c->de, c->hl, c->sp, c->ime, gb.clock, gb.lcd.line, gb.lcd.dot, gb.lcd.mode,
			gb.iflag, gb.ie);
		trace_n--;
	}
	steps++;
	if (stop_at_ldbb && op == 0x40)
		stopped = 1;
	if (serial_out) {
		if ((gb.sc & 0x81) == 0x81 && !(serial_before & 0x80))
			putchar(gb.sb);
		serial_before = gb.sc;
	}
}

static uint8_t *load(const char *name, size_t *n)
{
	FILE *f = fopen(name, "rb");
	uint8_t *p;

	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	*n = (size_t)ftell(f);
	rewind(f);
	p = malloc(*n + 1);
	if (fread(p, 1, *n, f) != *n)
		*n = 0;
	fclose(f);
	return p;
}

static void picture(const char *name)
{
	FILE *f = fopen(name, "wb");

	if (!f) {
		perror(name);
		return;
	}
	fprintf(f, "P6\n%d %d\n255\n", GB_WIDTH, GB_HEIGHT);
	for (unsigned y = 0; y < GB_HEIGHT; y++)
		for (unsigned x = 0; x < GB_WIDTH; x++) {
			const unsigned c = gb_picture[y][x];

			fputc((int)((c >> 11) * 255 / 31), f);
			fputc((int)((c >> 5 & 63) * 255 / 63), f);
			fputc((int)((c & 31) * 255 / 31), f);
		}
	fclose(f);
}

static uint32_t sum(uint32_t h, const void *p, size_t n)
{
	const uint8_t *q = p;

	while (n--)
		h = (h ^ *q++) * 16777619u;
	return h;
}

/* the picture: what lies beyond its edges does not count */
static uint32_t sum_picture(uint32_t h)
{
	for (unsigned y = 0; y < GB_HEIGHT; y++)
		h = sum(h, gb_picture[y], GB_WIDTH * 2);
	return h;
}

/* this run, then back to where it began by a saved state, and once more: is all the same?  The second time anything that
 * lies outside of gb must have been made anew, so it is spoilt before by a run with other buttons */
static int again(unsigned r)
{
	static gb_t before, after;
	static int16_t sound[SOUND_MOST];
	const uint8_t pressed = gb.pressed;
	unsigned sounds;
	uint32_t picture;
	int bad;

	memcpy(&before, &gb, sizeof(gb));
	gb_frame();
	memcpy(&after, &gb, sizeof(gb));
	picture = sum_picture(1);
	memcpy(sound, gb_sound, gb_sounds * 2);
	sounds = gb_sounds;
	gb_sounds = 0;
	gb.pressed = (uint8_t)~pressed;
	gb_frame();
	gb_sounds = 0;
	if (!gb_fits(&before))
		return printf("run %u: its own state does not fit\n", r), 1;
	memcpy(&gb, &before, sizeof(gb));
	gb_loaded();
	gb_frame();
	bad = memcmp(&after, &gb, sizeof(gb)) || (gb_new && !gb_blind && picture != sum_picture(1)) || sounds != gb_sounds ||
		memcmp(sound, gb_sound, sounds * 2);
	if (bad) {
		const uint8_t *a = (const uint8_t *)&after, *b = (const uint8_t *)&gb;
		size_t i = 0;

		while (i < sizeof(gb) && a[i] == b[i])
			i++;
		printf("run %u is not the same from a saved state: byte %zx of %zx, picture %d, sound %u %u\n", r, i, sizeof(gb),
			picture == sum_picture(1), sounds, gb_sounds);
	}
	return bad;
}

int main(int argc, char **argv)
{
	static const uint8_t pads[16] = { PAD_B, 0, PAD_SELECT, PAD_START, PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_A };
	static struct { unsigned run, mask; } keys[20000];
	static struct { unsigned a, n; } dumps[16];
	static struct { unsigned run; const char *name; } states[64];
	const char *game = NULL, *last = NULL, *all = NULL, *wav = NULL, *save = NULL, *sums = NULL, *state = NULL, *no;
	unsigned runs = 60, nkeys = 0, ndumps = 0, nstates = 0, blind = 0, at = 0, twice = 0, bad = 0, r;
	int force = -1, registers = 0;
	size_t n;
	uint8_t *file, *room;
	uint32_t hp = 2166136261u, hs = 2166136261u, samples = 0;
	FILE *w = NULL, *h = NULL;

	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];

		if (a[0] != '-') {
			game = a;
			continue;
		}
		if (strchr("nkpPwmStgHolxR", a[1]) && i + 1 >= argc)
			return fprintf(stderr, "%s: what?\n", a), 2;
		switch (a[1]) {
		case 'n': runs = (unsigned)atoi(argv[++i]); break;
		case 'b': stop_at_ldbb = 1; break;
		case 'p': last = argv[++i]; break;
		case 'P': all = argv[++i]; break;
		case 'w': wav = argv[++i]; break;
		case 's': serial_out = 1; break;
		case 'S': save = argv[++i]; break;
		case 't': trace_n = atol(argv[++i]); break;
		case 'g': trace_from = strtoull(argv[++i], NULL, 10); break;
		case 'd': force = 0; break;
		case 'c': force = 1; break;
		case 'r': registers = 1; break;
		case 'H': sums = argv[++i]; break;
		case 'l': state = argv[++i]; break;
		case 'R': twice = (unsigned)atoi(argv[++i]); break;
		case 'x': blind = (unsigned)strtoul(argv[++i], NULL, 16); break;
		case 'o': {
			char *e;

			states[nstates].run = (unsigned)strtoul(argv[++i], &e, 10);
			if (*e != ':' || nstates == 63)
				return fprintf(stderr, "-o RUN:FILE\n"), 2;
			states[nstates++].name = e + 1;
			break;
		}
		case 'm':
			if (ndumps == 16 || sscanf(argv[++i], "%x:%x", &dumps[ndumps].a, &dumps[ndumps].n) != 2)
				return fprintf(stderr, "-m A:N in hex\n"), 2;
			ndumps++;
			break;
		case 'k': {
			FILE *f = fopen(argv[++i], "r");

			if (!f)
				return perror(argv[i]), 2;
			while (nkeys < 20000 && fscanf(f, "%u %x", &keys[nkeys].run, &keys[nkeys].mask) == 2)
				nkeys++;
			fclose(f);
			break;
		}
		default: return fprintf(stderr, "%s?  See the top of run.c\n", a), 2;
		}
	}
	if (!game || !(file = load(game, &n)))
		return fprintf(stderr, "gb-run: no game\n"), 2;
	room = aligned_alloc(0x1000, (CART_ROOM(n) + 0xfffu) & ~0xfffu);
	no = cart_load(file, (uint32_t)n, room);
	if (no)
		return printf("cannot be played: %s\n", no), 3;
	if (force >= 0)
		cart.cgb = (uint8_t)force;
	cart_first();
	gb_power();
	if (save) {
		size_t k;
		uint8_t *s = load(save, &k);

		if (s)
			memcpy(gb.sram, s, k < cart.sram_size ? k : cart.sram_size);
		free(s);
	}
	if (state) {
		size_t k;
		uint8_t *s = load(state, &k);

		if (!s || k != sizeof(gb) || !gb_fits(s))
			return fprintf(stderr, "%s: not a state for this\n", state), 2;
		memcpy(&gb, s, sizeof(gb));
		gb_loaded();
		free(s);
	}
	if (trace_n || stop_at_ldbb || serial_out)
		gb_trace = each;
	if (sums && !(h = fopen(sums, "w")))
		return perror(sums), 2;
	if (wav && !(w = fopen(wav, "wb")))
		return perror(wav), 2;
	if (w)
		fwrite("RIFF....WAVEfmt \20\0\0\0\1\0\1\0\0\x7d\0\0\0\xfa\0\0\2\0\20\0data....", 1, 44, w);
	for (r = 0; r < runs && !stopped; r++) {
		for (; at < nkeys && keys[at].run <= r; at++) {
			gb.pressed = 0;
			for (unsigned b = 0; b < 16; b++)
				if (keys[at].mask >> b & 1)
					gb.pressed |= pads[b];
		}
		for (unsigned i = 0; i < nstates; i++)
			if (states[i].run == r) {
				FILE *f = fopen(states[i].name, "wb");

				if (!f || fwrite(&gb, sizeof(gb), 1, f) != 1 || fclose(f))
					return perror(states[i].name), 2;
			}
		gb_blind = blind >> r % 32 & 1;
		if (twice && r % twice == twice - 1)
			bad += (unsigned)again(r);
		else
			gb_frame();
		cart_run();
		if (h)
			fprintf(h, "%u %u %08x %08x %08x %08x\n", r, gb.clock, sum(1, &gb, offsetof(gb_t, sram)),
				sum(1, gb.sram, cart.sram_size),
				gb_blind ? 0 : sum_picture(1), sum(1, gb_sound, gb_sounds * 2));
		hp = sum_picture(hp);
		hs = sum(hs, gb_sound, gb_sounds * 2);
		samples += gb_sounds;
		if (w)
			fwrite(gb_sound, 2, gb_sounds, w);
		gb_sounds = 0;
		if (all) {
			char name[4096];

			snprintf(name, sizeof(name), "%s/%06u.ppm", all, r);
			picture(name);
		}
	}
	if (h)
		fclose(h);
	if (w) {
		uint32_t v = samples * 2 + 36;

		fseek(w, 4, SEEK_SET), fwrite(&v, 4, 1, w);
		v -= 36;
		fseek(w, 40, SEEK_SET), fwrite(&v, 4, 1, w);
		fclose(w);
	}
	if (last)
		picture(last);
	for (unsigned i = 0; i < ndumps; i++) {
		printf("%04x:", dumps[i].a);
		for (unsigned k = 0; k < dumps[i].n; k++)
			printf(" %02x", gb_read((uint16_t)(dumps[i].a + k)));
		printf("\n");
	}
	if (registers)
		printf("af=%04x bc=%04x de=%04x hl=%04x sp=%04x pc=%04x\n", gb.cpu.af, gb.cpu.bc, gb.cpu.de, gb.cpu.hl,
			gb.cpu.sp, gb.cpu.pc);
	printf("runs %u%s clock %u instructions %llu picture %08x sound %08x samples %u\n", r, stopped ? " stopped" : "",
		gb.clock, steps, hp, hs, samples);
	if (save) {
		FILE *f = fopen(save, "wb");

		if (f) {
			fwrite(gb.sram, 1, cart.sram_size, f);
			fclose(f);
		}
	}
	free(room);
	free(file);
	return bad ? 4 : 0;
}
