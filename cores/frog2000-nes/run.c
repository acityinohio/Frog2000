/* SPDX-License-Identifier: MIT
 *
 * run.c: runs a game file on a computer and writes down what it does, shows and plays
 *
 *   run GAME [-n PICTURES] [-e 1] [-u TEXT]... [-t FROM-TO] [-m FILE] [-w FILE] [-p PICTURE:FILE]... [-v FILE]
 *       [-b PICTURE:BUTTONS]... [-k FILE] [-r PICTURE]... [-x REGION] [-s PICTURE] [-l STATE] [-o PICTURE:STATE]...
 *       [-d FILE] [-f BYTES] [--text] [-a NUMBER]
 *
 *   -n   so many pictures; they are counted from 0
 *   -e   ends before that when the test program in the file says in 6000 that it is done
 *   -u   ends before that, when this text stands on the screen (looked for in every tenth picture)
 *   -t   a line for each instruction in these pictures: number of the picture, clock in it, address, bytes, registers,
 *        line and dot of the picture chip
 *   -m   writes a sum of each memory behind each picture: number, work memory, name tables, processor, picture chip,
 *        sound chip, cartridge, memory in the cartridge, samples, picture
 *   -w   writes the sound to a file: a WAV with one channel
 *   -p   writes this picture as a PPM file, all 240 lines of it, in the colours of the screen; any number of times
 *   -v   writes all pictures: the 240 x 256 dots as in nes_picture
 *   -b   from this picture on, these buttons are down (hex; the numbers are those of libretro: bit 0 B, 2 Select, 3 Start,
 *        4 up, 5 down, 6 left, 7 right, 8 A; the second pad in the upper 16 bits)
 *   -k   the same from a file with lines PICTURE BUTTONS, as tools/pr-run.c reads it
 *   -r   the reset button before this picture, any number of times
 *   -x   pal or dendy: the head of the file is changed to say so; few files do, also if they are for such a console
 *   -s   a state is taken behind this picture and loaded again at once: nothing may change
 *   -l   starts from a state (nes and nes_more, as -o writes them)
 *   -o   writes the state behind this picture, any number of times
 *   -d   writes the work memory (2 KiB) at the end
 *   -f   the work memory is full of these bytes when the power comes (hex, again and again: ff, or 00000000ffffffff): nobody
 *        knows what is in it, and some games do not clear it before they read it
 *   --text   at the end: what stands on the screen, as letters, and what a test program has written to 6000-7FFF
 *   -a   the letters of this program: tile 0 is the one with this number in ASCII (0)
 *
 * Many test programs write their result to 6000, if 6001-6003 are DE B0 61: 80 while they run, 81 when somebody should
 * press the reset button, but not before 100 ms are over, else what came out of it; 0 is good.  Their text is from 6004
 * on (readme.txt of nes-test-roms/apu_reset).  Whoever asks for 81 gets it: the reset comes 8 pictures later.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pads.h"

enum { MOST = 4096, RESET_AFTER = 8, END_AFTER = 20 };
typedef struct { unsigned at; const char *name; } task_t;
static uint16_t rgb[512];		/* the colours of the screen; nes_rgb is made even, so that nes_picture keeps numbers */
static unsigned picture_now;

/* ---------------------------------------------------------------- the trace */

static unsigned bytes_of(unsigned op)	/* the length of an instruction follows from where it stands in the table */
{
	static const char column[] = "?2?2222212?23333";		/* ?: another one in each line */

	switch (op & 15) {
	case 0: return op == 0x20 ? 3 : op == 0x40 || op == 0x60 ? 1 : 2;
	case 2: return (op & 0x90) == 0x80 ? 2 : 1;
	case 9: case 11: return op & 16 ? 3 : 2;
	case 10: return 1;
	default: return (unsigned)(column[op & 15] - '0');
	}
}
static void line(void)
{
	const cpu_t *c = &nes.cpu;
	unsigned n = bytes_of(nes_peek(c->pc));
	char b[3][3] = { "  ", "  ", "  " };

	for (unsigned i = 0; i < n; i++)
		snprintf(b[i], sizeof(b[i]), "%02x", nes_peek((uint16_t)(c->pc + i)));
	printf("%u %5d  %04x  %s %s %s  a%02x x%02x y%02x p%02x s%02x  v%03d h%03d%s\n", picture_now, nes.clk, c->pc,
	       b[0], b[1], b[2], c->a, c->x, c->y, c->p, c->s, nes.ppu.line, nes.ppu.dot,
	       c->take == TAKE_IRQ ? " IRQ" : c->take == TAKE_NMI ? " NMI" : c->take == TAKE_RESET ? " RESET" : "");
}

/* ---------------------------------------------------------------- files */

static uint32_t sum(const void *from, size_t n)				/* FNV-1a */
{
	const uint8_t *p = from;
	uint32_t h = 2166136261u;

	while (n--)
		h = (h ^ *p++) * 16777619u;
	return h;
}
static uint32_t sum_of_picture(void) { return sum(nes_picture[8], 224 * sizeof(*nes_picture)); }	/* what is shown */
static void word(FILE *f, unsigned v, int n)
{
	while (n--) {
		fputc((int)(v & 255), f);
		v >>= 8;
	}
}
static void wav_head(FILE *f, unsigned samples)
{
	fwrite("RIFF", 1, 4, f); word(f, 36 + samples * 2, 4);
	fwrite("WAVEfmt ", 1, 8, f); word(f, 16, 4); word(f, 1, 2); word(f, 1, 2);
	word(f, SOUND_RATE, 4); word(f, SOUND_RATE * 2, 4); word(f, 2, 2); word(f, 16, 2);
	fwrite("data", 1, 4, f); word(f, samples * 2, 4);
}
static FILE *open_or_end(const char *name, const char *how)
{
	FILE *f = fopen(name, how);

	if (!f) {
		perror(name);
		exit(2);
	}
	return f;
}
static uint8_t *all_of(const char *name, size_t *size)
{
	FILE *f = open_or_end(name, "rb");
	uint8_t *to;

	fseek(f, 0, SEEK_END);
	*size = (size_t)ftell(f);
	rewind(f);
	to = malloc(*size + 1);
	if (!to || fread(to, 1, *size, f) != *size) {
		perror(name);
		exit(2);
	}
	to[*size] = 0;
	fclose(f);
	return to;
}
static void write_ppm(const char *name)
{
	FILE *f = open_or_end(name, "wb");

	fprintf(f, "P6 256 240 255\n");
	for (unsigned y = 0; y < 240; y++)
		for (unsigned x = 0; x < 256; x++) {
			unsigned c = rgb[nes_picture[y][x] & 511];

			fputc((int)((c >> 11) * 255 / 31), f);
			fputc((int)((c >> 5 & 63) * 255 / 63), f);
			fputc((int)((c & 31) * 255 / 31), f);
		}
	fclose(f);
}

/* The older kind of head has one bit for PAL and nothing for Dendy: then it becomes one of NES 2.0, with the 8 KiB of memory
 * that the older kind takes for granted (facts/cartridges.md 1) */
static void other_region(uint8_t *file, size_t size, const char *name)
{
	bool pal = !strcmp(name, "pal"), two = size > 16 && (file[7] & 12) == 8;

	if (size <= 16 || (!pal && strcmp(name, "dendy"))) {
		fprintf(stderr, "run: -x pal or -x dendy\n");
		exit(2);
	}
	if (!two && pal) {
		file[9] |= 1;
		return;
	}
	if (!two) {
		file[7] = (uint8_t)((file[7] & 0xf3) | 8);
		memset(file + 8, 0, 8);
		file[10] = file[6] & 2 ? 0x70 : 0x07;
		file[11] = file[5] ? 0 : 7;
	}
	file[12] = (uint8_t)((file[12] & ~3) | (pal ? 1 : 3));
}

/* ---------------------------------------------------------------- what a test program says */

static bool speaks(void) { return nes_peek(0x6001) == 0xde && nes_peek(0x6002) == 0xb0 && nes_peek(0x6003) == 0x61; }

/* What stands on the screen, from the place on that the chip begins at: 30 lines of 32 letters, and a 0 behind each */
static void read_screen(char to[30][33], unsigned letter)
{
	unsigned v = nes.ppu.t;

	for (unsigned y = 0; y < 30; y++) {
		unsigned n = 0, row = (v >> 5 & 31) + y, table = v >> 10 & 3;

		if (row >= 30) {
			row -= 30;
			table ^= 2;
		}
		for (unsigned x = 0; x < 32; x++) {
			unsigned column = (v & 31) + x, t = table ^ (column >> 5), a = 0x2000 | t << 10 | row << 5 | (column & 31);
			unsigned c = nes_vrd[a >> 10] ? *(uint8_t *)(nes_vrd[a >> 10] + a) + letter : 0;

			to[y][x] = (char)(!c ? ' ' : c < 32 || c > 126 ? '.' : (int)c);
			if (to[y][x] != ' ')
				n = x + 1;
		}
		to[y][n] = 0;
	}
}
static bool stands(const char *text, unsigned letter)
{
	char screen[30][33];

	read_screen(screen, letter);
	for (unsigned y = 0; y < 30; y++)
		if (strstr(screen[y], text))
			return true;
	return false;
}

static void text(unsigned pictures, int loudest, unsigned letter)
{
	unsigned different = 0;
	static uint8_t seen[512];
	char screen[30][33];

	read_screen(screen, letter);
	printf("SCREEN\n");
	for (unsigned y = 0; y < 30; y++)
		if (screen[y][0])
			printf("%s\n", screen[y]);
	memset(seen, 0, sizeof(seen));
	for (unsigned y = 8; y < 232; y++)
		for (unsigned x = 0; x < 256; x++)
			seen[nes_picture[y][x] & 511] = 1;
	for (unsigned i = 0; i < 512; i++)
		different += seen[i];
	printf("PICTURE %08x, %u colours, the %uth; loudest sample %d\n", sum_of_picture(), different, pictures, loudest);
	if (speaks()) {
		printf("STATUS %02x\n", nes_peek(0x6000));
		for (unsigned a = 0x6004; a < 0x8000 && nes_peek((uint16_t)a); a++) {
			unsigned c = nes_peek((uint16_t)a);

			putchar(c == '\n' || (c >= 32 && c < 127) ? (int)c : '.');
		}
		putchar('\n');
	}
}

/* ---------------------------------------------------------------- states */

static size_t state_size(void) { return sizeof(nes) + nes_more_size; }
static uint8_t *state_now(void)
{
	uint8_t *to = malloc(state_size());

	if (!to)
		exit(2);
	nes_saving();
	memcpy(to, &nes, sizeof(nes));
	if (nes_more_size)
		memcpy(to + sizeof(nes), nes_more, nes_more_size);
	return to;
}
static bool state_back(const uint8_t *from)
{
	static nes_t other;

	memcpy(&other, from, sizeof(other));
	if (!nes_fits(&other))
		return false;
	nes = other;
	if (nes_more_size)
		memcpy(nes_more, from + sizeof(nes), nes_more_size);
	nes_loaded();
	return true;
}

/* ---------------------------------------------------------------- */

static void press(unsigned keys)
{
	nes.cpu.pressed[0] = pad_of(keys & 0xffff);
	nes.cpu.pressed[1] = pad_of(keys >> 16);
}
static void fill(const char *bytes)
{
	size_t n = strlen(bytes) / 2;
	unsigned b;

	for (size_t i = 0; i < sizeof(nes.ram); i++) {
		if (!n || sscanf(bytes + i % n * 2, "%2x", &b) != 1) {
			fprintf(stderr, "run: -f %s: BYTES in hex\n", bytes);
			exit(2);
		}
		nes.ram[i] = (uint8_t)b;
	}
}
static task_t task(const char *a)
{
	char *name;
	task_t t;

	t.at = (unsigned)strtoul(a, &name, 10);
	t.name = name + 1;
	if (name == a || *name != ':' || !name[1]) {
		fprintf(stderr, "run: %s: PICTURE:FILE\n", a);
		exit(2);
	}
	return t;
}
static unsigned enough(unsigned n)
{
	if (n == MOST) {
		fprintf(stderr, "run: no option more than %d times\n", MOST);
		exit(2);
	}
	return n;
}

int main(int n, char **v)
{
	static struct { unsigned at, keys; } press_at[MOST];
	static task_t out[MOST], shot[MOST];
	static const char *until[MOST];
	static unsigned reset_at[MOST];
	unsigned frames = 60, from = 1, to = 0, presses = 0, samples = 0, state = ~0u, outs = 0, shots = 0, resets = 0;
	unsigned end_early = 0, answer = ~0u, asked = 0, done = ~0u, words = 0, keys = 0, letter = 0, untils = 0;
	FILE *sums = NULL, *wav = NULL, *all = NULL, *f;
	const char *start = NULL, *dump = NULL, *region = NULL, *full = NULL, *why;
	uint8_t *file, *copy;
	int loudest = 0;
	size_t size;

	if (n < 2) {
		fprintf(stderr, "run GAME [options], see the top of run.c\n");
		return 2;
	}
	for (int i = 2; i < n; i++) {
		const char *a = v[i + 1];

		if (!strcmp(v[i], "--text")) {
			words = 1;
			continue;
		}
		if (i + 1 == n || v[i][0] != '-' || v[i][2]) {
			fprintf(stderr, "run: %s?\n", v[i]);
			return 2;
		}
		switch (v[i++][1]) {
		case 'n': frames = (unsigned)strtoul(a, NULL, 0); break;
		case 'e': end_early = *a != '0'; break;
		case 'u': until[enough(untils)] = a; untils++; break;
		case 't': sscanf(a, "%u-%u", &from, &to); break;
		case 'm': sums = open_or_end(a, "w"); break;
		case 'w': wav = open_or_end(a, "wb"); break;
		case 'v': all = open_or_end(a, "wb"); break;
		case 's': state = (unsigned)strtoul(a, NULL, 0); break;
		case 'l': start = a; break;
		case 'd': dump = a; break;
		case 'x': region = a; break;
		case 'f': full = a; break;
		case 'a': letter = (unsigned)strtoul(a, NULL, 0); break;
		case 'p': shot[enough(shots)] = task(a); shots++; break;
		case 'o': out[enough(outs)] = task(a); outs++; break;
		case 'r': reset_at[enough(resets)] = (unsigned)strtoul(a, NULL, 0); resets++; break;
		case 'b':
			if (sscanf(a, "%u:%x", &press_at[enough(presses)].at, &press_at[presses].keys) != 2) {
				fprintf(stderr, "run: -b %s: PICTURE:BUTTONS\n", a);
				return 2;
			}
			presses++;
			break;
		case 'k': {
			char *script = (char *)all_of(a, &size), *at = script, *end;

			for (;; presses++) {
				press_at[enough(presses)].at = (unsigned)strtoul(at, &end, 10);
				if (end == at)
					break;
				press_at[presses].keys = (unsigned)strtoul(end, &at, 16);
			}
			free(script);
			break;
		}
		default: fprintf(stderr, "run: %s?\n", v[i - 1]); return 2;
		}
	}
	file = all_of(v[1], &size);
	if (region)
		other_region(file, size, region);
	why = cart_load(file, (uint32_t)size);
	free(file);		/* cart.c has its own copy */
	if (why) {
		fprintf(stderr, "run: refused: %s\n", why);
		return 1;
	}
	colours_make();
	memcpy(rgb, nes_rgb, sizeof(rgb));
	for (unsigned i = 0; i < 512; i++)
		nes_rgb[i] = (uint16_t)i;
	nes_power();
	if (full)
		fill(full);
	nes_sounds = 0;
	if (start) {
		copy = all_of(start, &size);
		if (size != state_size() || !state_back(copy)) {
			fprintf(stderr, "run: %s is no state of this game\n", start);
			return 1;
		}
		free(copy);
	}
	if (wav)
		wav_head(wav, 0);
	for (unsigned i = 0; i < frames && i <= done; i++) {
		picture_now = i;
		for (unsigned k = 0; k < presses; k++)
			if (press_at[k].at == i)
				keys = press_at[k].keys;
		for (unsigned k = 0; k < resets; k++)
			if (reset_at[k] == i)
				nes_reset();
		if (i == answer) {
			nes_reset();
			answer = ~0u;
		}
		press(keys);
		nes_trace = i >= from && i <= to ? line : NULL;
		nes_frame();
		if (i == state) {
			copy = state_now();
			memset(&nes, 0xa5, sizeof(nes));
			nes.region = cart.region;	/* nes_fits() looks at it */
			if (nes_more_size)
				memset(nes_more, 0xa5, nes_more_size);
			if (!state_back(copy)) {
				fprintf(stderr, "run: the state is refused\n");
				return 1;
			}
			free(copy);
		}
		for (unsigned k = 0; k < outs; k++)
			if (out[k].at == i) {
				copy = state_now();
				f = open_or_end(out[k].name, "wb");
				fwrite(copy, 1, state_size(), f);
				fclose(f);
				free(copy);
			}
		for (unsigned k = 0; k < shots; k++)
			if (shot[k].at == i)
				write_ppm(shot[k].name);
		if (sums)
			nes_saving();
		if (sums)
			fprintf(sums, "%u %08x %08x %08x %08x %08x %08x %08x %08x %08x\n", i, sum(nes.ram, sizeof(nes.ram)),
				sum(nes.vram, sizeof(nes.vram)), sum(&nes.cpu, sizeof(nes.cpu)), sum(&nes.ppu, sizeof(nes.ppu)),
				sum(&nes.apu, sizeof(nes.apu)), sum(&nes.board, sizeof(nes.board)),
				sum(nes_more, nes_more_size), sum(nes_sound, nes_sounds * sizeof(*nes_sound)), sum_of_picture());
		if (wav)
			fwrite(nes_sound, sizeof(*nes_sound), nes_sounds, wav);
		if (all)
			fwrite(nes_picture, sizeof(nes_picture), 1, all);
		for (unsigned k = 0; k < nes_sounds; k++)
			if (abs(nes_sound[k]) > loudest)
				loudest = abs(nes_sound[k]);
		samples += nes_sounds;
		nes_sounds = 0;
		for (unsigned k = 0; k < untils && i % 10 == 9 && done == ~0u; k++)
			if (stands(until[k], letter))
				done = i;
		if (speaks()) {
			unsigned s = nes_peek(0x6000);

			if (s == 0x81 && !asked)	/* 81 stays there for a while behind the reset: that is no new wish */
				answer = i + RESET_AFTER;
			asked = s == 0x81;
			if (s < 0x80 && end_early && done == ~0u)	/* the last line comes to the screen behind it */
				done = i + END_AFTER;
			else if (s >= 0x80)
				done = ~0u;
		}
	}
	if (words)
		text(picture_now, loudest, letter);
	if (dump) {
		f = open_or_end(dump, "wb");
		fwrite(nes.ram, 1, sizeof(nes.ram), f);
		fclose(f);
	}
	if (wav) {
		rewind(wav);
		wav_head(wav, samples);
		fclose(wav);
	}
	if (all)
		fclose(all);
	if (sums)
		fclose(sums);
	cart_unload();
	return 0;
}
