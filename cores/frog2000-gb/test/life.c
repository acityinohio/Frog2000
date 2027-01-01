/* SPDX-License-Identifier: MIT
 *
 * life.c: a long random life of the whole core in one process, through the interface that the player uses.
 *
 * Written from the head of gb.h, libretro.h (MIT), and our player: player/player.c and player/saves.c say when it reads
 * and writes what.  No source of an emulator was read for it.
 *
 * The fast parts keep much outside of the block gb: pages, what the picture chip will do next, palettes, what the last
 * picture was made from, samples on their way.  All of it has to be made anew whenever gb changes from outside.  So
 * this program lives: it loads a game, writes the battery memory and the clock that the player has kept, runs pictures
 * (shown, hidden, or now this and now that), saves states and loads them, pushes the button, loads another game or the
 * same again, is refused, and says for each picture what came out: a sum of it, and how many samples with which sum;
 * and now and then a sum of the state and of the battery memory.  life.sh runs the same life
 * - with the simple version and with the fast parts: every line has to be the same;
 * - with detours and without (NODETOUR=1).  A detour saves a state, does something, and loads the state again: nothing
 *   at all, a second time, a refused one, a few pictures, the button, another game, a state of another moment, a state
 *   with spoiled bytes, a game for which there is no memory.  Its lines begin with ~, and without them the life has to
 *   be the same as if it had not been.
 * And these it looks at itself (WRONG, and the answer 1):
 * - a story: a game is loaded, and the same happens to it for 40 pictures.  Whatever was before, each time that it is
 *   told it is the same story, picture by picture;
 * - a state that is loaded is there, byte by byte; one that is refused has changed nothing; a game begins as it began
 *   the first time; the button leaves battery memory and clock alone;
 * - sizes and places of the memories stay as they are; each picture is given once, or not at all if it is hidden; the
 *   sound is as long as the time; the buttons arrive;
 * - the eight bytes of the clock: when they may change and when they must, and what they do to the clock;
 * - memory: what the core takes is full of rubbish, it gives back all of it, and it can do with none.
 *
 *   life SEED STEPS GAME[=STATE]...	STATE, up to four times: what retro_serialize() gave, for the life to load
 * Environment: NODETOUR=1; CALM=1: no spoiled states; DUMP=STEP,FILE: each state that is taken
 * in that step, as FILE.0, FILE.1 ...
 * It is linked with --wrap=malloc,--wrap=calloc,--wrap=free,--wrap=cart_write.
 */
#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "libretro.h"
#include "gb.h"

enum { GAMES = 32, STATES = 4, STORIES = 3, STORY = 40, HEAD = 16 /* of a state, before gb */ };
#define SAMPLES(dots) ((dots) * 125.0 / 16384)

/* ---------------------------------------------------------------- dice: each step has its own, for life and detours */

typedef struct { uint64_t s; } dice_t;
static dice_t life, aside, *dice = &life;	/* dice: whose turn it is */

static uint32_t roll(dice_t *d)
{
	uint64_t z = d->s += 0x9e3779b97f4a7c15u;

	z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9u;
	z = (z ^ z >> 27) * 0x94d049bb133111ebu;
	return (uint32_t)(z ^ z >> 31);
}
/* at most one of these in a call or a sum: C does not say who is asked first, and two compilers would live two lives */
static unsigned below(unsigned n) { return roll(dice) % n; }
static int once_in(unsigned n) { return !below(n); }

/* ---------------------------------------------------------------- what is said */

static const char *mark = "";			/* "~ " in a detour */
static unsigned step, wrongs;
static const char *dump;			/* DUMP */

static __attribute__((format(printf, 1, 2))) void say(const char *how, ...)
{
	va_list a;

	printf("%s%u ", mark, step);
	va_start(a, how);
	vprintf(how, a);
	va_end(a);
	putchar('\n');
	wrongs += !strncmp(how, "WRONG", 5);
}
static uint32_t sum(uint32_t h, const void *p, size_t n)
{
	const uint8_t *b = p;
	uint32_t w;

	for (; n >= 4; n -= 4, b += 4) {
		memcpy(&w, b, 4);
		h = (h ^ w) * 16777619u;
		h ^= h >> 15;
	}
	while (n--)
		h = (h ^ *b++) * 16777619u;
	return h;
}

/* ---------------------------------------------------------------- the computer around it */

static time_t host;				/* what its clock shows */
time_t time(time_t *t)
{
	if (t)
		*t = host;
	return host;
}
enum { SET = 0x10000000 };			/* a clock that shows less counts from power on: cart.c */
static int64_t now_is(void) { return host < SET ? 0 : host; }

void *__real_malloc(size_t n);
void __real_free(void *p);
void *__wrap_malloc(size_t n);
void *__wrap_calloc(size_t n, size_t of);
void __wrap_free(void *p);
static int inside;				/* the core is asking */
static int starve;				/* there is no memory */
static struct { uint8_t *p; size_t n; } taken[16];	/* by the core */

static void rubbish(void *to, size_t n)
{
	static uint32_t x = 12345;
	uint8_t *p = to;

	for (; n >= 4; n -= 4, p += 4) {
		x = x * 1664525 + 1013904223;
		memcpy(p, &x, 4);
	}
	while (n--)
		*p++ = (uint8_t)(x >> n);
}
void *__wrap_malloc(size_t n)
{
	unsigned i = 0;
	uint8_t *p;

	if (!inside)
		return __real_malloc(n);
	if (starve || !(p = __real_malloc(n))) {
		errno = ENOMEM;
		return NULL;
	}
	rubbish(p, n);
	while (i < 15 && taken[i].p)
		i++;
	taken[i].p = p;
	taken[i].n = n;
	return p;
}
void *__wrap_calloc(size_t n, size_t of)
{
	void *p = __wrap_malloc(n * of);

	if (p)
		memset(p, 0, n * of);
	return p;
}
void __wrap_free(void *p)
{
	for (unsigned i = 0; p && i < 16; i++)
		if (taken[i].p == p) {
			rubbish(p, taken[i].n);
			taken[i].p = NULL;
		}
	__real_free(p);
}
static void nothing_taken(const char *when)
{
	for (unsigned i = 0; i < 16; i++)
		if (taken[i].p)
			say("WRONG: %s, and %zu bytes are still taken", when, taken[i].n);
}
static void *take(size_t n)
{
	void *p = __real_malloc(n ? n : 1);

	if (!p)
		exit(2);
	return p;
}

static int touched;				/* the program has written to A000-BFFF */
void __real_cart_write(uint16_t a, uint8_t v);
void __wrap_cart_write(uint16_t a, uint8_t v);
void __wrap_cart_write(uint16_t a, uint8_t v)
{
	touched |= a >= 0xa000;
	__real_cart_write(a, v);
}

/* ---------------------------------------------------------------- the player's side */

static unsigned seen = 3, buttons;		/* buttons: bits as libretro numbers them */
static int mute;				/* the environment does not know the question for sound and picture */
static int polled;
static struct { unsigned w, h, n, pictures; uint32_t dots, sound; } got;
static int anew;				/* a state was just loaded, or would have been without NODETOUR */
static int hidden;				/* the last picture was */
static int spoilt;				/* the state is none that a game can come to */

static bool environment(unsigned what, void *data)
{
	const int was = inside;

	inside = 0;
	if (what == RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE && !mute) {
		*(int *)data = (int)seen;
		return true;
	}
	if (what == RETRO_ENVIRONMENT_SET_MESSAGE)
		say("message: %s", ((struct retro_message *)data)->msg);
	inside = was;
	return what == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT && *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
}
static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{
	got.w = w;
	got.h = h;
	got.pictures++;
	got.dots = 0;
	for (unsigned y = 0; y < h; y++)
		got.dots = sum(got.dots, (const uint8_t *)data + y * pitch, w * 2);
}
static size_t audio(const int16_t *data, size_t n)
{
	for (size_t i = 0; i < n; i++)
		if (data[2 * i] != data[2 * i + 1] || got.n + i >= SOUND_MOST || data[2 * i] != gb_sound[got.n + i]) {
			say("WRONG: sample %u is not the one of the machine, on both sides", got.n + (unsigned)i);
			break;
		}
	if (n > 300)				/* the player may take a part only */
		n -= n / 3;
	got.sound = sum(got.sound, data, n * 4);
	got.n += (unsigned)n;
	return n;
}
static void audio1(int16_t l, int16_t r) { (void)l; (void)r; }
static void poll(void) { polled = 1; }
static int16_t pressed(unsigned port, unsigned device, unsigned index, unsigned id)
{
	if (!polled)
		say("WRONG: asked for a button before the poll");
	return !port && device == RETRO_DEVICE_JOYPAD && !index && id < 16 ? buttons >> id & 1 : 0;
}
/* what the game gets of them: no two sides of the cross at once */
static uint8_t pads(void)
{
	static const uint8_t pad[16] = { PAD_B, 0, PAD_SELECT, PAD_START, PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_A };
	unsigned m = 0;

	for (unsigned i = 0; i < 16; i++)
		m |= buttons >> i & 1 ? pad[i] : 0u;
	if ((m & 3) == 3)
		m &= ~3u;
	if ((m & 12) == 12)
		m &= ~12u;
	return (uint8_t)m;
}

/* ---------------------------------------------------------------- the games of this life */

typedef struct {
	char name[1000];
	struct retro_game_info info;
	uint8_t *state[STATES];
	size_t size;				/* of a state */
	uint8_t *battery;			/* as the player keeps it: the memory and, behind it, the clock */
	size_t battery_size;
	unsigned board;				/* and what else the core found out: 0, not yet loaded */
	uint32_t new;				/* the sum of its state when it was loaded the first time */
	uint32_t fresh;				/* and one of the machine alone */
	uint32_t story[STORIES][STORY + 1];
} game_t;
static game_t games[GAMES];
static unsigned many, here;			/* the one that is loaded */

static uint8_t *read_file(const char *name, size_t *size)
{
	FILE *f = fopen(name, "rb");
	uint8_t *p;

	if (!f) {
		perror(name);
		exit(2);
	}
	fseek(f, 0, SEEK_END);
	*size = (size_t)ftell(f);
	rewind(f);
	p = take(*size);
	if (fread(p, 1, *size, f) != *size)
		exit(2);
	fclose(f);
	return p;
}
static void add_game(const char *what)
{
	game_t *g = &games[many++];
	char *state;

	snprintf(g->name, sizeof(g->name), "%s", what);
	state = strchr(g->name, '=');
	for (unsigned i = 0; state && i < STATES; i++) {
		char *next;

		*state++ = 0;
		next = strchr(state, '=');
		if (next)
			*next = 0;
		g->state[i] = read_file(state, &g->size);
		if (next)
			*next = '=';
		state = next;
	}
	g->info.data = read_file(g->name, &g->info.size);
	g->info.path = g->name;
}
/* the same program, maybe on another board: then a GBX block behind it says so */
static int same_program(unsigned a, unsigned b)
{
	const size_t n = games[a].info.size & ~(size_t)1023, m = games[b].info.size & ~(size_t)1023;

	return n == m && !memcmp((const uint8_t *)games[a].info.data + (games[a].info.size & 512),	/* of a copier */
		(const uint8_t *)games[b].info.data + (games[b].info.size & 512), n);
}
static int same_game(unsigned a, unsigned b)
{
	return same_program(a, b) && games[a].board == games[b].board;
}

/* ---------------------------------------------------------------- battery memory and clock, as player/saves.c has them */

static struct { uint8_t *p, *clock; size_t n, clock_n; } battery;	/* as they were when the game was loaded */
static int clock_given;				/* the player has written the eight bytes */
static int64_t clock_wants;			/* seconds that the clock should show then; -1: nobody knows */
static int clock_news;				/* a state was loaded: the eight bytes are written anew */
static int doubt;				/* The eight bytes are not the same with detours and without: loading a state
						 * writes them.  Until the game changes its battery memory */
static uint8_t before[RTC_BYTES];

static void look_at_sizes(int first)
{
	__typeof__(battery) b = { retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), retro_get_memory_data(RETRO_MEMORY_RTC),
		retro_get_memory_size(RETRO_MEMORY_SAVE_RAM), retro_get_memory_size(RETRO_MEMORY_RTC) };
	static size_t size;

	if (!b.p != !b.n || !b.clock != !b.clock_n || (b.clock && b.clock_n != RTC_BYTES))
		say("WRONG: a memory without a size, or a size without a memory");
	if (first) {
		battery = b;
		size = retro_serialize_size();
	} else if (memcmp(&b, &battery, sizeof(b)) || size != retro_serialize_size())
		say("WRONG: a size or a place has changed while the game runs");
}
static int is_huc3(void)
{
	const game_t *g = &games[here];

	return ((const uint8_t *)g->info.data)[(g->info.size % 0x4000 == 512 ? 512 : 0) + 0x147] == 0xfe;
}
static int64_t number(const uint8_t *p)
{
	uint64_t v = 0;

	for (unsigned i = RTC_BYTES; i--; )
		v = v << 8 | p[i];
	return (int64_t)v;
}
static void clock_as_it_is(uint8_t *to)		/* what the eight bytes should be for the clock in gb */
{
	const board_t b = gb.board;

	cart_clock_out(to, host);
	gb.board = b;
}
/* the seconds that it shows, if it goes on from there as any clock does; else -1: a game can set it to 63 seconds */
static int64_t clock_shows(void)
{
	const uint8_t *t = gb.board.mbc3.now;
	uint8_t is[RTC_BYTES];
	int64_t s;

	clock_as_it_is(is);
	s = now_is() - number(is);
	return s > 510ll * 86400 || (!is_huc3() && (t[0] > 59 || t[1] > 59 || t[2] > 23)) ? -1 : s;
}
static void write_clock(int64_t base)
{
	const int64_t s = now_is() - base;

	for (unsigned i = 0; i < RTC_BYTES; i++)
		battery.clock[i] = (uint8_t)((uint64_t)base >> 8 * i);
	clock_given = memcmp(before, battery.clock, RTC_BYTES) != 0;
	clock_wants = !clock_given || s >= 511ll * 86400 ? -1 : s < 0 ? 0 : s;
}
/* right behind retro_load_game(): apply() there.  The clock is only taken from a file that has exactly both */
static void load_battery(int kept)
{
	game_t *g = &games[here];
	const unsigned how = kept ? below(8) : 5 + below(2);

	if (battery.clock)
		memcpy(before, battery.clock, RTC_BYTES);
	if (g->battery && how < 5) {
		if (battery.n)
			memcpy(battery.p, g->battery, battery.n);
		if (battery.clock && how)
			write_clock(number(g->battery + battery.n));
	} else if (how == 6) {
		for (size_t i = 0; i < battery.n; i++)
			battery.p[i] = (uint8_t)roll(dice);
		if (battery.clock) {
			const uint64_t high = roll(dice), low = roll(dice);
			int64_t ago = roll(dice) % 90000000;

			ago /= 1 + below(2000);
			if (once_in(8))				/* it will come */
				ago = -ago;
			write_clock(once_in(4) ? (int64_t)(high << 32 | low) : now_is() - ago);
		}
	}
}
/* in the menu, and when the game is over: gather() there */
static void keep_battery(void)
{
	game_t *g = &games[here];

	if (!(battery.n + battery.clock_n))
		return;
	if (!g->battery)
		g->battery = take(battery.n + RTC_BYTES);
	if (battery.n)
		memcpy(g->battery, battery.p, battery.n);
	if (battery.clock) {
		if (doubt)
			clock_as_it_is(g->battery + battery.n);
		else
			memcpy(g->battery + battery.n, battery.clock, RTC_BYTES);
	}
	say("battery %zu %zu %08x", battery.n, battery.clock_n, sum(0, g->battery, battery.n + battery.clock_n));
}

/* ---------------------------------------------------------------- pictures */

static unsigned runs;
static double heard;				/* samples more than the time since this began to count */
static void listen_anew(void) { heard = 0; }

/* One.  The answer: nobody can know what stands in a part of it.  A run ends in the middle of a picture that will be
 * seen only in STOP, or in a state that is spoilt; what was drawn before is in no state, and nobody draws it while the
 * picture is hidden */
static int one_run(void)
{
	const int part = (anew || hidden) && gb.lcd.lcdc & 0x80 && !gb.lcd.first && gb.lcd.line &&
		gb.lcd.line < GB_HEIGHT;
	const uint32_t memory = battery.clock && battery.n ? sum(0, battery.p, battery.n) : 0;
	uint8_t is[RTC_BYTES];

	if (!(++runs % 60))
		host++;
	if (battery.clock && !clock_given) {
		memcpy(before, battery.clock, RTC_BYTES);
		clock_wants = clock_shows();
	}
	anew = touched = polled = 0;
	hidden = !mute && !(seen & 1);
	memset(&got, 0, sizeof(got));
	retro_run();
	look_at_sizes(0);
	if (got.pictures != !hidden || (!hidden && (got.w != GB_WIDTH || got.h != GB_HEIGHT)))
		say("WRONG: %u pictures of %u x %u", got.pictures, got.w, got.h);
	if (gb.pressed != pads())
		say("WRONG: buttons %04x came as %02x", buttons, gb.pressed);
	/* the sound: a run ends at most half a picture too early or too late, and a GDMA behind that; see gb.h */
	heard += got.n - SAMPLES(DOTS_FRAME);
	if (gb.cpu.halted == HALT_STOP) {
		if (got.n < 535 || got.n > 537)
			say("WRONG: %u samples while the time stands still", got.n);
		listen_anew();
	}
	if (!spoilt && (!got.n || got.n > 1100 || heard > 575 || heard < -575)) {
		say("WRONG: %u samples, and with those before it %.0f too many", got.n, heard);
		listen_anew();
	}
	if (battery.clock) {
		const int other = memcmp(before, battery.clock, RTC_BYTES);

		clock_as_it_is(is);
		if (!touched && clock_wants >= 0) {		/* it goes on, and nothing else */
			const int64_t s = now_is() - number(is) - clock_wants;

			if (s < 0 || s > 2)
				say("WRONG: the clock had %lld seconds, and has %lld more", (long long)clock_wants, (long long)s);
		}
		if (battery.n && sum(0, battery.p, battery.n) != memory) {
			doubt = 0;
			if (memcmp(is, battery.clock, RTC_BYTES))
				say("WRONG: the battery memory has changed, and its clock is an old one");
		} else if (other && !touched && !clock_given && !clock_news)
			say("WRONG: nobody has touched it, and the player would write the clock");
		clock_given = clock_news = 0;
	}
	return part;
}

static void some_buttons(void)
{
	static const uint16_t some[8] = { 0, 1, 0x100, 8, 0x10, 0x80, 0xffff, 0x3c };

	buttons = once_in(3) ? roll(dice) & 0xffff & roll(dice) : some[below(8)];
}

static uint8_t *take_state(size_t *size)
{
	uint8_t *p;

	*size = retro_serialize_size();
	p = take(*size);
	if (!*size || retro_serialize(p, *size - 1) || !retro_serialize(p, *size))
		say("WRONG: no state, or one in too little room");
	if (dump && (unsigned)atoi(dump) == step && strchr(dump, ',')) {
		static unsigned k;
		char name[1000];
		FILE *f;

		snprintf(name, sizeof(name), "%s.%u", strchr(dump, ',') + 1, k++);
		say("%s", name);
		if (!(f = fopen(name, "wb")) || fwrite(p, 1, *size, f) != *size || fclose(f))
			exit(2);
	}
	return p;
}
static void say_state(const char *why)
{
	size_t n;
	uint8_t *p = take_state(&n);

	say("%s: state %zu %08x", why, n, sum(0, p, n));
	__real_free(p);
}

static void pictures(unsigned n)
{
	const unsigned how = below(8), sound = once_in(4) ? 0 : 2;	/* without sound: the core may give it all the same */

	for (unsigned i = 0; i < n; i++) {
		if (once_in(5))
			some_buttons();
		seen = sound | (how < 4 ? 1 : how == 4 ? 0 : how == 5 ? i & 1 : below(2));
		mute = once_in(50);
		if (one_run())
			say("a part only, sound %u %08x", got.n, got.sound);
		else
			say("%ux%u %08x sound %u %08x", got.w, got.h, got.dots, got.n, got.sound);
		if (once_in(8))
			say_state("run");
	}
}

/* ---------------------------------------------------------------- what can happen */

/* a sum of the machine without what stays in the cartridge */
static uint32_t machine_sum(void)
{
	const size_t behind = offsetof(gb_t, board) + sizeof(gb.board);

	return sum(sum(0, &gb, offsetof(gb_t, board)), (const uint8_t *)&gb + behind, offsetof(gb_t, sram) - behind);
}
static void push_the_button(void)
{
	void *was = take(battery.n);
	uint8_t clock[2][RTC_BYTES] = { { 0 }, { 0 } };

	if (battery.clock)
		clock_as_it_is(clock[0]);
	if (battery.n)
		memcpy(was, battery.p, battery.n);
	retro_reset();
	look_at_sizes(0);
	if (battery.clock)
		clock_as_it_is(clock[1]);
	if ((battery.n && memcmp(was, battery.p, battery.n)) || memcmp(clock[0], clock[1], RTC_BYTES))
		say("WRONG: the button has changed battery memory or clock");
	if (machine_sum() != games[here].fresh)
		say("WRONG: behind the button the game does not begin anew");
	__real_free(was);
	anew = 1;					/* that is not a state, but the picture is none of before either */
	listen_anew();
}

static int ask_load(const struct retro_game_info *g)
{
	int ok;

	inside = 1;
	ok = retro_load_game(g);
	inside = 0;
	return ok;
}
static void unload(void)
{
	inside = 1;
	retro_unload_game();
	inside = 0;
	nothing_taken("unloaded");
}
static void nothing_there(const char *when)
{
	uint8_t b[64] = { 0 };

	nothing_taken(when);
	if (retro_serialize_size() || retro_serialize(b, sizeof(b)) || retro_unserialize(b, sizeof(b)))
		say("WRONG: %s, and there is a state", when);
	for (unsigned i = RETRO_MEMORY_SAVE_RAM; i <= RETRO_MEMORY_VIDEO_RAM; i++)
		if (retro_get_memory_data(i) || retro_get_memory_size(i))
			say("WRONG: %s, and there is memory of kind %u", when, i);
	memset(&got, 0, sizeof(got));
	retro_reset();
	retro_run();
	if (got.pictures || got.n)
		say("WRONG: %s, and there is a picture or sound", when);
}
static void failed_load(void)
{
	struct retro_game_info info = { "x.gb", NULL, 0x8000, NULL };
	const unsigned what = below(7);
	uint8_t *junk;

	info.size = what == 1 ? 1 + below(0x14f) : what == 2 ? 0x1000001 : what == 3 ? 0x800001 + below(0x200000) : 0x8000;
	junk = take(info.size);
	rubbish(junk, info.size);
	junk[0x147 % info.size] = 0xfd;		/* a board that is not built */
	info.data = junk;
	if (what == 0)
		info.size = 0;
	if (what == 4)
		info.data = NULL;
	if (what == 5)
		info = games[below(many)].info;
	starve = what == 5;
	errno = 0;
	if (ask_load(what == 6 ? NULL : &info))
		say("WRONG: loaded, kind %u", what);
	if (what == 5 && errno != ENOMEM)
		say("WRONG: no memory, and the player does not hear of it");
	starve = 0;
	nothing_there("a load failed");
	__real_free(junk);
}
static void load_game(unsigned n)
{
	struct retro_system_av_info av;
	size_t size;
	uint8_t *p;
	uint32_t now;

	here = n;
	if (!ask_load(&games[n].info)) {
		say("cannot load %s", games[n].name);
		exit(2);
	}
	retro_get_system_av_info(&av);
	look_at_sizes(1);
	games[n].board = 1u << 12 | cart.board | cart.clock << 8 | cart.battery << 9 | cart.cgb << 10;
	say("%s: %ux%u %.3f %.0f board %u %s battery %zu %zu", games[n].name, av.geometry.base_width,
	    av.geometry.base_height, av.timing.fps, av.timing.sample_rate, cart.board, cart.cgb ? "CGB" : "DMG",
	    battery.n, battery.clock_n);
	if (battery.clock && number(battery.clock) != now_is())
		say("WRONG: a new clock is not at 0");
	p = take_state(&size);
	now = sum(1, p, size);
	if (games[n].new && games[n].new != now)
		say("WRONG: it does not begin as the first time");
	games[n].new = now;
	games[n].fresh = machine_sum();
	__real_free(p);
	clock_given = clock_news = doubt = spoilt = 0;
	anew = 1;
	listen_anew();
}
/* What the next game finds in the memory of the core, where the one before has left something, or the computer */
static void unload_maybe(void)
{
	if (once_in(3))
		return;
	unload();
	nothing_there("unloaded");
	if (once_in(2)) {
		rubbish(&gb, sizeof(gb));
		rubbish(&gb_shown, sizeof(gb_shown));
		rubbish(gb_sound, sizeof(gb_sound));
		gb_sounds = below(SOUND_MOST);
		gb_new = (uint8_t)below(256);
		cart_changed = (uint8_t)below(2);
	}
}
static void change_game(unsigned n)
{
	unload_maybe();
	while (once_in(4))
		failed_load();
	if (once_in(8)) {
		if (once_in(2))
			unload();
		inside = 1;
		retro_deinit();
		inside = 0;
		nothing_taken("at the end");
		retro_init();
	}
	load_game(n);
}
static int load_state(const uint8_t *p, size_t n)
{
	int ok = retro_unserialize(p, n);

	say("state %s", ok ? "loaded" : "refused");
	if (ok && battery.clock) {
		uint8_t is[RTC_BYTES];

		clock_as_it_is(is);
		if (memcmp(is, battery.clock, RTC_BYTES))	/* the player may write the file before the next picture */
			say("WRONG: the clock for the file is not that of the state");
	}
	if (ok) {
		anew = clock_news = 1;
		clock_given = 0;
		listen_anew();
	}
	return ok;
}
static void same_state(const uint8_t *p, size_t n, const char *when)
{
	size_t m, i = 0;
	uint8_t *q = take_state(&m);

	while (i < n && i < m && p[i] == q[i])
		i++;
	if (i < n || m != n)
		say("WRONG: %s the state is another one, from byte %zx of gb on", when, i - HEAD);
	__real_free(q);
}
static const uint8_t *a_state(unsigned n)
{
	for (unsigned i = 0; i < STATES; i++)
		if (games[n].state[i])
			return games[n].state[i];
	return NULL;
}
/* one that has to be refused, and change nothing */
static void refused(const uint8_t *p, size_t n)
{
	static const struct { size_t at; uint8_t v; } never[] = {
		{ offsetof(gb_t, lcd.object_n) + 3, 40 }, { offsetof(gb_t, lcd.line), 154 }, { offsetof(gb_t, svbk), 8 },
		{ offsetof(gb_t, lcd.objects), 11 }, { offsetof(gb_t, cpu.halted), HALT_LOCKED + 1 }, { offsetof(gb_t, cgb), 2 },
		{ offsetof(gb_t, dma_at), 162 }, { offsetof(gb_t, snd.step), 8 }, { offsetof(gb_t, snd.level) + 3, 0x70 },
		{ offsetof(gb_t, lcd.vbk), 2 }, { offsetof(gb_t, run_end) + 3, 0x80 } };
	const unsigned what = below(7), k = below(sizeof(never) / sizeof(*never));
	size_t len = n, m;
	uint8_t *q = take(n);

	memcpy(q, p, n);
	switch (what) {
	case 0: len = below((unsigned)n); break;
	case 1: m = below(8 * HEAD); q[m >> 3] ^= 1u << (m & 7); break;	/* the head: another version, game, size */
	case 2: len = below(HEAD + 1); break;
	case 3:								/* of another game, if there is one */
		len = 0;
		for (unsigned twice = k & 1 ? 0 : many, i; twice < 2 * many; twice++)	/* or the same program elsewhere */
			if (i = (k + twice) % many, !same_game(i, here) && a_state(i) &&
			    (twice >= many || same_program(i, here))) {
				__real_free(q);
				q = take(games[i].size);
				memcpy(q, a_state(i), len = games[i].size);
				break;
			}
		break;
	case 4: q[4 * below(4)]++; break;			/* each word of it */
	default:
		q[HEAD + never[k].at] = never[k].v;
		if (never[k].at == offsetof(gb_t, run_end) + 3)
			q[HEAD + offsetof(gb_t, run_end) + 3] = p[HEAD + offsetof(gb_t, run_end) + 3] ^ 0x80;
	}
	p = memcpy(take(len + !len), q, len);			/* so that a look behind its end is seen, too */
	if (retro_unserialize(p, len))
		say("WRONG: not refused, kind %u %u", what, k);
	__real_free((void *)(uintptr_t)p);
	__real_free(q);
}
/* bytes of chance where the chips are, or anywhere.  If it is taken, whatever happens then: behind it all has to be
 * forgotten */
static void spoiled(const uint8_t *p, size_t n)
{
	uint8_t *q = take(n);

	memcpy(q, p, n);
	for (unsigned i = 1 + below(once_in(3) ? 60 : 6); i; i--) {
		const size_t a = once_in(3) ? below((unsigned)n - HEAD) :
			offsetof(gb_t, high) + below(offsetof(gb_t, sram) - offsetof(gb_t, high));

		q[HEAD + a] = (uint8_t)roll(dice);
	}
	spoilt = 1;
	if (load_state(q, n)) {
		if (!battery.clock)		/* that is brought up to now when the state is loaded: a game's always is */
			same_state(q, n, "loaded, and");
		pictures(1 + below(4));
		if (once_in(4))
			push_the_button();
	}
	spoilt = 0;
	__real_free(q);
}
/* The same things happen to a game, whatever was before.  k: which story */
static void story(unsigned g, unsigned k)
{
	dice_t own = { 1000 * g + k + 1 }, *const was = dice;
	const time_t then = host;
	uint8_t *p = NULL;
	size_t n = 0;
	uint32_t line[STORY + 1], *const old = games[g].story[k];

	host = k ? 1700000000 : 7;
	load_game(g);
	dice = &own;
	runs = buttons = 0;
	if (k == 2) {				/* a state from before the first picture */
		p = take_state(&n);
		if (!retro_unserialize(p, n))
			say("WRONG: its first state is refused");
		__real_free(p);
		clock_news = 1;
	}
	load_battery(0);
	for (unsigned i = 0; i < STORY; i++) {
		if (once_in(4))
			some_buttons();
		seen = k == 2 ? 2 | below(2) : 3;
		mute = 0;
		line[i] = one_run() ? got.sound : got.dots ^ got.sound;
		if (i == 12)
			p = take_state(&n);
		if (i == 25 && !retro_unserialize(p, n))
			say("WRONG: its own state is refused");
		anew |= i == 25;
		clock_news |= i == 25;
		if (i == 31 && k == 1)
			push_the_button();
	}
	__real_free(p);
	p = take_state(&n);
	line[STORY] = sum(sum(1, p, n), battery.clock, battery.clock_n);
	__real_free(p);
	dice = was;
	host = then;
	for (unsigned i = 0; i <= STORY; i++)
		if (old[STORY] && old[i] != line[i]) {
			say("WRONG: story %u is another one from picture %u on", k, i);
			break;
		}
	say("story %u of %u: %08x", k, g, sum(1, line, sizeof(line)));
	memcpy(old, line, sizeof(line));
}

static void detour(void)
{
	size_t n;
	uint8_t *p = take_state(&n);
	const unsigned old = here, what = below(getenv("CALM") ? 13 : 16), had = buttons, had_runs = runs;
	const int was_hidden = hidden;
	const time_t then = host;
	int back = 1;
	unsigned m;

	say("detour %u", what);
	switch (what) {
	case 0: back = 0; break;			/* only saved */
	case 1: load_state(p, n); break;
	case 2:
		refused(p, n);
		same_state(p, n, "refused, and");
		back = once_in(2);
		break;
	case 3: load_state(p, n); refused(p, n); break;
	case 4: pictures(1 + below(6)); break;
	case 5:
		push_the_button();
		pictures(below(6));
		break;
	case 6:
		change_game(here);
		load_battery(1);
		pictures(below(6));
		break;
	case 7:
		change_game(below(many));
		load_battery(1);
		pictures(below(6));
		if (once_in(2))
			push_the_button();
		break;
	case 8:						/* a state of another moment */
		m = below(STATES);
		if (games[here].state[m])
			load_state(games[here].state[m], games[here].size);
		pictures(below(4));
		break;
	case 9:
		for (size_t i = 0; i < battery.n; i++)
			battery.p[i] = (uint8_t)roll(dice);
		if (once_in(2))
			push_the_button();
		break;
	case 10: failed_load(); break;
	case 11: case 12:
		unload_maybe();
		m = below(many);
		story(m, below(STORIES));
		break;
	default: spoiled(p, n);
	}
	if (what == 6 || what == 7 || what == 10 || what == 11 || what == 12) {
		if (what != 10 || once_in(2))
			unload_maybe();
		load_game(old);
		if (once_in(2))
			load_battery(1);
		pictures(below(3));
	}
	if (back) {
		if (!load_state(p, n))
			say("WRONG: its own state is refused");
		same_state(p, n, "loaded, and");
	}
	__real_free(p);
	buttons = had;
	hidden = was_hidden;
	host = then;
	runs = had_runs;
}

static void one_step(void)
{
	game_t *g = &games[here];
	const unsigned what = below(18);
	unsigned i;

	if (what < 6)
		pictures(1 + below(once_in(4) ? 60 : 8));
	else if (what < 9) {
		i = below(STATES);
		__real_free(g->state[i]);
		g->state[i] = take_state(&g->size);
		say("save %u: %08x", i, sum(0, g->state[i], g->size));
	} else if (what < 12) {
		for (i = below(STATES); i < STATES && !g->state[i]; i++)
			;
		if (i < STATES && load_state(g->state[i], g->size))
			same_state(g->state[i], g->size, "loaded, and");
		pictures(1 + below(3));
	} else if (what == 12)
		push_the_button();
	else if (what < 15)
		keep_battery();
	else if (what == 15)
		host += below(once_in(3) ? 100000000 : 100000);
	else {						/* the next one, or the same once more */
		if (once_in(4))
			keep_battery();
		change_game(what == 16 ? here : below(many));
		load_battery(1);
		if (once_in(3))				/* a state, and no picture was between */
			for (i = 0; i < STATES && !games[here].state[i]; i++)
				;
		else
			i = STATES;
		if (i < STATES)
			load_state(games[here].state[i], games[here].size);
		pictures(1);				/* the core takes the clock when it runs, and a detour would not wait */
	}
}

int main(int argc, char **argv)
{
	static char out[1 << 16];
	uint64_t seed;
	unsigned steps;

	dump = getenv("DUMP");
	setvbuf(stdout, out, _IOFBF, sizeof(out));
	if (argc < 4)
		return fprintf(stderr, "life SEED STEPS GAME...: see the top of life.c\n"), 2;
	seed = strtoull(argv[1], NULL, 0);
	steps = (unsigned)atoi(argv[2]);
	for (int i = 3; i < argc && many < GAMES; i++)
		add_game(argv[i]);
	host = seed & 2 ? 1750000000 : 20;		/* a computer, or the console: it has no clock */
	retro_set_environment(environment);
	retro_set_video_refresh(video);
	retro_set_audio_sample(audio1);
	retro_set_audio_sample_batch(audio);
	retro_set_input_poll(poll);
	retro_set_input_state(pressed);
	retro_init();
	life.s = seed * 0xd1342543de82ef95u;
	nothing_there("at the begin");
	if (once_in(2)) {
		rubbish(&gb, sizeof(gb));
		rubbish(&gb_shown, sizeof(gb_shown));
	}
	load_game(below(many));
	for (step = 1; step <= steps; step++) {
		life.s = (seed << 32 ^ step) * 0xd1342543de82ef95u;
		aside.s = ~life.s;
		one_step();
		if (once_in(2)) {
			if (!getenv("NODETOUR")) {
				mark = "~ ";
				dice = &aside;
				detour();
				dice = &life;
				mark = "";
			}
			anew = doubt = clock_news = 1;
			listen_anew();
		}
		fflush(stdout);
	}
	unload();
	retro_deinit();
	say("the end, %u things wrong", wrongs);
	return wrongs != 0;
}
