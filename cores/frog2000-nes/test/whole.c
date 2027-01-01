/* SPDX-License-Identifier: MIT
 *
 * test/whole.c: the whole core as the player uses it, through the functions of libretro alone, with small games that are
 * made here.  test/whole.sh builds it with all parts and the compiler's checks for memory and undefined behaviour.
 *
 *   whole [ROUNDS]      so many damaged states and wild programs; 40
 *
 * What has to hold, whatever the parts do inside:
 *   - the same buttons give the same pictures, sound and states, also after another game
 *   - pictures that nobody sees change nothing but that they are not drawn
 *   - a state brings everything back, also into a game that was just started
 *   - a damaged state is refused or can be played on: no access beside the memory, no endless loop
 *   - the same for programs that write anything anywhere, on every board
 *
 * No source of an emulator was read for it.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
#include "../nes.h"

static unsigned checks, wrong;
__attribute__((format(printf, 2, 3))) static void check(bool good, const char *what, ...)
{
	va_list a;

	checks++;
	if (good)
		return;
	wrong++;
	va_start(a, what);
	vprintf(what, a);
	putchar('\n');
	va_end(a);
}
static uint32_t dice;
static uint32_t any(void)
{
	dice ^= dice << 13;
	dice ^= dice >> 17;
	dice ^= dice << 5;
	return dice;
}
static uint32_t sum(uint32_t h, const void *from, size_t n)
{
	const uint8_t *p = from;

	while (n--)
		h = (h ^ *p++) * 16777619u;
	return h;
}

/* ---------------------------------------------------------------- the player */

static unsigned keys, hide;		/* hide: this picture is for nobody */
static uint32_t picture, sound;		/* sums of the last picture and of all sound */
static unsigned pictures, samples;

static bool env(unsigned what, void *data)
{
	if (what == RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE)
		*(int *)data = hide ? 2 : 3;
	return what == RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE || what == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT;
}
static void show(const void *from, unsigned w, unsigned h, size_t pitch)
{
	picture = 1;
	for (unsigned y = 0; y < h; y++)
		picture = sum(picture, (const uint8_t *)from + y * pitch, w * 2);
	pictures++;
}
static size_t hear(const int16_t *from, size_t n)
{
	sound = sum(sound, from, n * 4);
	samples += (unsigned)n;
	return n;
}
static void poll(void) { }
static int16_t key(unsigned port, unsigned device, unsigned index, unsigned id)
{
	(void)device; (void)index;
	return keys >> (port * 16 + id) & 1;
}

/* ---------------------------------------------------------------- a small game */

static uint8_t rom[16 + 0x100000 + 0x100000];
static uint32_t rom_size;

static void make_head(unsigned mapper, unsigned prg16, unsigned chr8, unsigned flags)
{
	static const uint8_t word[4] = { 'N', 'E', 'S', 26 };

	memset(rom, 0, sizeof(rom));
	memcpy(rom, word, 4);
	rom[4] = (uint8_t)prg16;
	rom[5] = (uint8_t)chr8;
	rom[6] = (uint8_t)(mapper << 4 | flags);
	rom[7] = (uint8_t)(mapper & 0xf0);
	rom_size = 16 + prg16 * 0x4000 + chr8 * 0x2000;
}
/* waits twice for the picture chip, fills tiles (with its own bytes; without effect on a ROM), colours, names and sprites,
 * then scrolls, moves a sprite with the pad, counts in the battery memory and plays two notes, all in the interrupt.
 * The main loop waits for the interrupt and then looks once at the flag of sprite 0: who reads 2002 all the time loses
 * interrupts (facts/ppu.md, the race for bit 7) */
static const uint8_t small[] = {
	0x78, 0xd8, 0xa2, 0xff, 0x9a, 0x2c, 0x02, 0x20, 0x10, 0xfb, 0x2c, 0x02, 0x20, 0x10, 0xfb,	/* 8000 */
	0xa9, 0x00, 0x8d, 0x06, 0x20, 0x8d, 0x06, 0x20, 0xa8, 0xa2, 0x20,				/* 800f: 0000 */
	0xb9, 0x00, 0x80, 0x8d, 0x07, 0x20, 0xc8, 0xd0, 0xf7, 0xca, 0xd0, 0xf4,			/* 801a: 8 KiB of tiles */
	0xa9, 0x3f, 0x8d, 0x06, 0x20, 0xa9, 0x00, 0x8d, 0x06, 0x20, 0xa2, 0x00,			/* 8026: 3F00 */
	0x8a, 0x0a, 0x69, 0x01, 0x8d, 0x07, 0x20, 0xe8, 0xe0, 0x20, 0xd0, 0xf4,			/* 8032: colours */
	0xa9, 0x20, 0x8d, 0x06, 0x20, 0xa9, 0x00, 0x8d, 0x06, 0x20, 0xa2, 0x08, 0xa0, 0x00,		/* 803e: 2000 */
	0x98, 0x8d, 0x07, 0x20, 0xc8, 0xd0, 0xf9, 0xca, 0xd0, 0xf6,				/* 804c: 2 KiB of names */
	0xa2, 0x00, 0x8a, 0x9d, 0x00, 0x02, 0xe8, 0xd0, 0xf9,					/* 8056: sprites in 0200 */
	0xa9, 0x0f, 0x8d, 0x15, 0x40, 0xa9, 0x90, 0x8d, 0x00, 0x20, 0xa9, 0x1e, 0x8d, 0x01, 0x20,	/* 805f: on */
	0xa5, 0x10, 0xc5, 0x10, 0xf0, 0xfc, 0x2c, 0x02, 0x20, 0x70, 0x02, 0xe6, 0x11, 0xe6, 0x11,	/* 806e: main loop */
	0x4c, 0x6e, 0x80,
	/* 8080: the interrupt */
	0xa9, 0x02, 0x8d, 0x14, 0x40, 0xe6, 0x10, 0xa5, 0x10, 0x8d, 0x05, 0x20, 0x8d, 0x05, 0x20,
	0xa9, 0x01, 0x8d, 0x16, 0x40, 0x4a, 0x8d, 0x16, 0x40, 0xa2, 0x08,				/* 808f: the pad */
	0xad, 0x16, 0x40, 0x4a, 0x26, 0x12, 0xca, 0xd0, 0xf7, 0xa5, 0x12, 0x4d, 0x00, 0x02, 0x8d, 0x00, 0x02,
	0xee, 0x00, 0x60, 0xa9, 0xbf, 0x8d, 0x00, 0x40, 0xa5, 0x10, 0x8d, 0x02, 0x40, 0xa9, 0x08, 0x8d, 0x03, 0x40,
	0xa9, 0xff, 0x8d, 0x08, 0x40, 0xa5, 0x11, 0x8d, 0x0a, 0x40, 0xa9, 0x10, 0x8d, 0x0b, 0x40, 0x40,
};
static void make_small(unsigned chr, unsigned seed)
{
	make_head(0, 2, chr, 2 | 1);
	memcpy(rom + 16, small, sizeof(small));
	rom[16 + 0x7000] = (uint8_t)seed;
	memcpy(rom + 16 + 0x7ffa, (const uint8_t[]){ 0x80, 0x80, 0x00, 0x80, 0xff & (sizeof(small) - 1), 0x80 }, 6);
	dice = seed + 1;
	for (unsigned i = 0; i < chr * 0x2000; i++)
		rom[16 + 0x8000 + i] = (uint8_t)(any() >> 7);
}
static uint8_t *battery(void) { return retro_get_memory_data(RETRO_MEMORY_SAVE_RAM); }
static bool load(void)
{
	struct retro_game_info g = { .data = rom, .size = rom_size };

	picture = samples = pictures = 0;
	sound = 1;
	if (!retro_load_game(&g))
		return false;
	if (battery())			/* as the player does it with a save file: behind the start of the game */
		memset(battery(), 100, retro_get_memory_size(RETRO_MEMORY_SAVE_RAM));
	return true;
}
static void run(unsigned from, unsigned to)
{
	for (unsigned i = from; i < to; i++) {
		keys = i / 7 * 0x9e3779b1u;
		retro_run();
	}
}

enum { LENGTH = 90 };
typedef struct { uint32_t picture, sound, samples, state; } result_t;
static result_t result(void)
{
	size_t n = retro_serialize_size();
	uint8_t *state = malloc(n);
	result_t r = { picture, sound, samples, 0 };

	check(retro_serialize(state, n), "no state");
	r.state = sum(1, state, n);
	free(state);
	return r;
}
static bool same(result_t a, result_t b) { return !memcmp(&a, &b, sizeof(a)); }

static void test_small(unsigned chr)
{
	result_t a, b;
	uint32_t shown[LENGTH];
	uint8_t *state;
	size_t n;

	make_small(chr, 1);
	check(load(), "the small game is refused");
	for (unsigned i = 0; i < LENGTH; i++) {
		run(i, i + 1);
		shown[i] = picture;
	}
	a = result();
	check(nes.ram[0x10] > LENGTH - 8 && nes.ram[0x10] < LENGTH && nes.ram[0x11], "the small game does not run: %u pictures, %u",
	      nes.ram[0x10], nes.ram[0x11]);
	check(battery() && battery()[0] == 100 + nes.ram[0x10] && battery()[0x1fff] == 100, "its battery memory");
	check(shown[LENGTH - 1] != shown[LENGTH - 2], "its picture stands still");
	check(samples > LENGTH * 32000 / 61 && samples < LENGTH * 32000 / 60 + 2, "%u samples in %u pictures", samples, LENGTH);

	make_small(chr, 2);			/* another game in between */
	check(load(), "another one");
	run(0, 20);
	make_small(chr, 1);
	check(load(), "once more");
	run(0, LENGTH);
	check(same(a, result()), "the second time it is another one");

	check(load(), "hidden");
	for (unsigned i = 0; i < LENGTH; i++) {
		hide = i % 3 == 1 || (i > 40 && i < 60);
		run(i, i + 1);
		if (!hide)
			check(picture == shown[i], "picture %u is another one if some before it were hidden", i);
	}
	hide = 0;
	b = result();
	b.picture = a.picture;
	check(same(a, b), "hidden pictures change the machine");

	n = retro_serialize_size();
	state = malloc(n);
	for (unsigned at = 3; at < LENGTH; at += 17) {
		check(load(), "state");
		run(0, at);
		check(retro_serialize(state, n), "no state at %u", at);
		run(at, at + 5);
		check(retro_unserialize(state, n), "the state at %u is refused", at);
		sound = 1;
		run(at, LENGTH);
		b = result();
		check(b.state == a.state && b.picture == a.picture, "played on from the state at %u it is another game", at);
		check(load() && retro_unserialize(state, n), "the state at %u in a new game", at);
		run(at, LENGTH);
		b = result();
		check(b.state == a.state && b.picture == a.picture, "played on in a new game from the state at %u", at);
	}
	free(state);

	check(load(), "reset");
	run(0, 30);
	retro_reset();
	n = nes.ram[0x10];
	check(battery()[0] == (uint8_t)(100 + n) && n > 20, "a reset clears memory: %u", (unsigned)n);
	run(0, 20);			/* as at the start: some pictures go by until the interrupt is on */
	check(nes.ram[0x10] == n + n - 10 && pictures == 50, "behind a reset: %u interrupts, then %u", (unsigned)n, nes.ram[0x10]);
	retro_unload_game();
}

/* ---------------------------------------------------------------- damaged states */

static void damage(unsigned rounds)
{
	uint8_t *good, *bad;
	unsigned taken = 0;
	size_t n;

	make_small(1, 3);
	check(load(), "damage");
	run(0, 25);
	n = retro_serialize_size();
	good = malloc(n);
	bad = malloc(n);
	check(retro_serialize(good, n), "no state");
	for (unsigned i = 0; i < rounds; i++) {
		size_t from = 20 + 0x1800, k = sizeof(nes) - 0x1800;	/* behind the head and the plain memory */

		memcpy(bad, good, n);
		for (unsigned m = 1 + any() % (i % 4 ? 3 : 200); m--; )
			bad[from + any() % k] = (uint8_t)any();
		if (retro_unserialize(bad, n)) {
			taken++;
			run(0, 2);
		}
	}
	check(retro_unserialize(good, n), "and the good one");
	for (unsigned i = 0; i < rounds / 20; i++) {	/* nothing but rubbish */
		for (size_t k = 20; k < n; k++)
			bad[k] = (uint8_t)any();
		memcpy(bad, good, 20);
		if (retro_unserialize(bad, n))
			run(0, 2);
	}
	printf("damaged states: %u of %u taken, and played on\n", taken, rounds);
	check(taken, "no damaged state is taken: then this says nothing");
	free(good);
	free(bad);
	retro_unload_game();
}

/* ---------------------------------------------------------------- wild programs on every board */

/* each 8 KiB of the program are the same, so that it goes on in whatever bank comes: writes and reads of any register with
 * any value, more often of those that switch something */
static void wild(unsigned mapper, unsigned chr8)
{
	static const uint16_t often[] = { 0x2000, 0x2001, 0x2003, 0x2004, 0x2005, 0x2006, 0x2007, 0x4014, 0x4015, 0x4017, 0x4010 };
	uint8_t page[0x2000];
	unsigned at = 0, size8 = 32;

	make_head(mapper, size8 / 2, chr8, any() & 11);
	memset(page, 0xea, sizeof(page));
	while (at < 0x1f00) {
		unsigned what = any() % 16, a = 0x8000 | (any() & 0x7fff);

		if (what < 5)
			a = often[any() % (sizeof(often) / sizeof(*often))];
		else if (what < 8)
			a = 0x4020 + any() % 0x3fe0;
		if (what & 1)
			a &= 0xf0ff;
		if (any() % 3) {
			page[at++] = 0xa9;			/* LDA # STA */
			page[at++] = (uint8_t)any();
			page[at++] = 0x8d;
		} else {
			page[at++] = 0xad;			/* LDA */
		}
		page[at++] = (uint8_t)a;
		page[at++] = (uint8_t)(a >> 8);
	}
	page[at++] = 0x4c;
	page[at++] = 0x00;
	page[at++] = 0xe0;
	page[0x1ff0] = 0x40;
	memcpy(page + 0x1ffa, (const uint8_t[]){ 0xf0, 0xff, 0x00, 0xe0, 0xf0, 0xff }, 6);
	for (unsigned i = 0; i < size8; i++)
		memcpy(rom + 16 + i * 0x2000, page, sizeof(page));
	for (unsigned i = 0; i < chr8 * 0x2000; i++)
		rom[16 + size8 * 0x2000 + i] = (uint8_t)any();
}
static void boards(unsigned rounds)
{
	unsigned known = 0;
	uint32_t seed = 12345;

	for (unsigned mapper = 0; mapper < 256; mapper++) {
		unsigned taken = 0;

		for (unsigned i = 0; i < 1 + rounds / 100; i++) {
			result_t a;
			size_t n;
			uint8_t *state;

			dice = seed += 77777;
			wild(mapper, i % 3 == 2 ? 0 : 16);
			if (!load())
				continue;
			taken = 1;
			run(0, 4);
			n = retro_serialize_size();
			state = malloc(n);
			check(retro_serialize(state, n), "mapper %u: no state", mapper);
			run(4, 8);
			a = result();
			check(load() && retro_unserialize(state, n), "mapper %u: its state is refused", mapper);
			run(4, 8);
			check(a.state == result().state && a.picture == picture, "mapper %u: played on from a state it is another game", mapper);
			for (unsigned k = 0; k < 8; k++) {	/* damage in what the board keeps */
				uint8_t *bad = malloc(n);
				size_t at = 20 + offsetof(nes_t, board);

				memcpy(bad, state, n);
				for (unsigned m = 1 + any() % 40; m--; )
					bad[at + any() % (k & 1 ? 200 : sizeof(board_t))] = (uint8_t)any();
				if (retro_unserialize(bad, n))
					run(0, 1);
				free(bad);
			}
			free(state);
		}
		known += taken;
	}
	printf("wild programs: %u mapper numbers are known\n", known);
	check(known > 20, "only %u boards", known);
	retro_unload_game();
}

int main(int n, char **v)
{
	unsigned rounds = n > 1 ? (unsigned)atoi(v[1]) : 40;

	setvbuf(stdout, NULL, _IOLBF, 0);
	retro_set_environment(env);
	retro_set_video_refresh(show);
	retro_set_audio_sample_batch(hear);
	retro_set_input_poll(poll);
	retro_set_input_state(key);
	retro_init();
	test_small(1);
	test_small(0);
	damage(rounds);
	boards(rounds);
	retro_deinit();
	printf("%u checks, %u wrong\n", checks, wrong);
	return !!wrong;
}
