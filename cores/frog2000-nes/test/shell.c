/* SPDX-License-Identifier: MIT
 *
 * test/shell.c: what the player sees of the core: ../libretro.c and ../pads.h, with simple stand-ins for the machine, the
 * cartridge and the colours.  The stand-ins count who was called and when, and make a picture and a sound that are easy
 * to know again.  Prints one line, and returns 1 if something is wrong.
 *
 * Checked against: libretro.h, docs/design.md 6.9, and the head of ../nes.h.  No source of an emulator was read for it.
 */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include "../libretro.c"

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

/* ---------------------------------------------------------------- stand-ins for the other parts */

nes_t nes;
uint8_t *nes_more;
uint32_t nes_more_size;
cart_t cart;
uint16_t nes_picture[240][256], nes_rgb[512];
uint8_t nes_blind;
int16_t nes_sound[SOUND_MOST];
unsigned nes_sounds;

static char calls[64];			/* who was called: L cart_load, U cart_unload, C colours, P power, R reset, F frame, l loaded */
static void call(char c)
{
	size_t n = strlen(calls);

	if (n < sizeof(calls) - 1) {
		calls[n] = c;
		calls[n + 1] = 0;
	}
}
static const char *refuse;
static uint32_t more = 0x2000, battery = 0x2000;
static uint8_t region;
static uint16_t mapper = 1;
static bool fits = true;
static unsigned samples_made = 532;

const char *cart_load(const uint8_t *file, uint32_t size)
{
	call('L');
	memset(&cart, 0, sizeof(cart));
	cart.crc = size * 0x01000193u ^ file[0];
	nes_more = more ? calloc(1, more) : NULL;	/* also if it refuses: then somebody has to call cart_unload() */
	nes_more_size = more;
	cart.prg_ram = nes_more;
	cart.prg_ram_size = more;
	cart.battery_size = battery;
	cart.region = region;
	cart.mapper = mapper;
	return refuse;
}
void cart_unload(void)
{
	call('U');
	free(nes_more);
	nes_more = NULL;
	nes_more_size = 0;
	memset(&cart, 0, sizeof(cart));
}
void colours_make(void)
{
	call('C');
	for (unsigned i = 0; i < 512; i++)
		nes_rgb[i] = (uint16_t)(i * 40503u + 7);
}
void nes_power(void)
{
	call('P');
	memset(&nes, 0, sizeof(nes));
	nes.region = cart.region;
	nes_sounds = 3;			/* whatever was left there has nothing to do with the new game */
}
void nes_reset(void) { call('R'); nes_sounds = 5; }
void nes_saving(void) { nes.apu.phase = 4711; }		/* nes is as it should be only behind this */
void nes_loaded(void) { call('l'); nes_sounds = 5; }
bool nes_fits(const nes_t *n) { return fits && !((uintptr_t)n & 3); }
static unsigned dot(unsigned x, unsigned y) { return (x * 7 + y * 131 + nes.ram[0] * 5u) & 511; }
void nes_frame(void)
{
	call('F');
	nes.ram[0]++;
	if (nes_more_size)
		nes_more[nes_more_size - 1]++;
	if (!nes_blind)
		for (unsigned y = 0; y < 240; y++)
			for (unsigned x = 0; x < 256; x++)
				nes_picture[y][x] = (uint16_t)dot(x, y);
	for (unsigned i = 0; i < samples_made; i++)
		nes_sound[i] = (int16_t)(i * 61u + nes.ram[0]);
	nes_sounds = samples_made;
}

/* ---------------------------------------------------------------- the player */

static bool no_format, no_enable;
static int seen_now = 3;
static const char *told;
static unsigned keys_down[2], polls;
static uint16_t shown[224][256];
static unsigned shows, show_w, show_h;
static int16_t heard[4096][2];
static unsigned heard_n, takes;		/* how many samples at once: 0 all */
static unsigned asked_wrong;

static bool env(unsigned what, void *data)
{
	switch (what) {
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return !no_format && *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
	case RETRO_ENVIRONMENT_SET_MESSAGE: told = ((struct retro_message *)data)->msg; return true;
	case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
		if (no_enable) {
			*(int *)data = 0;	/* what somebody writes who says no counts for nothing */
			return false;
		}
		*(int *)data = seen_now;
		return true;
	default: return false;
	}
}
static void show_it(const void *from, unsigned w, unsigned h, size_t pitch)
{
	shows++;
	show_w = w;
	show_h = h;
	for (unsigned y = 0; y < h && y < 224; y++)
		memcpy(shown[y], (const uint8_t *)from + y * pitch, (w < 256 ? w : 256) * 2);
}
static size_t hear(const int16_t *from, size_t n)
{
	if (takes && n > takes)
		n = takes;
	if (takes == ~0u)
		return 0;
	memcpy(heard[heard_n], from, n * 4);
	heard_n += (unsigned)n;
	return n;
}
static void poll_it(void) { polls++; }
static int16_t key(unsigned port, unsigned device, unsigned index, unsigned id)
{
	if (port > 1 || device != RETRO_DEVICE_JOYPAD || index || id > 15 || !polls) {
		asked_wrong++;
		return 0;
	}
	return keys_down[port] >> id & 1 ? id & 1 ? 1 : 0x100 : 0;	/* any number but 0 is "pressed" */
}

static struct retro_game_info game_of(const void *data, size_t size)
{
	struct retro_game_info g = { .data = data, .size = size };

	calls[0] = 0;
	told = NULL;
	return g;
}
static bool load(const void *data, size_t size)
{
	struct retro_game_info g = game_of(data, size);

	return retro_load_game(&g);
}
static void run(void)
{
	shows = polls = heard_n = 0;
	retro_run();
}

/* ---------------------------------------------------------------- */

static void test_info(void)
{
	static const double rates[3] = { 60.0988, 50.0070, 50.0070 };
	struct retro_system_info i;
	struct retro_system_av_info av;

	retro_get_system_info(&i);
	check(!strcmp(i.library_name, "Frog NES") && !i.need_fullpath && !strcmp(i.valid_extensions, "nes"), "system info");
	check(i.library_version && retro_api_version() == RETRO_API_VERSION, "version");
	for (region = NTSC; region <= DENDY; region++) {
		check(load("game", 4), "region %u: not loaded", region);
		retro_get_system_av_info(&av);
		check(fabs(av.timing.fps - rates[region]) < 0.0001, "region %u: %.5f pictures a second", region, av.timing.fps);
		check(av.timing.sample_rate == 32000, "sample rate");
		check(av.geometry.base_width == 256 && av.geometry.base_height == 224 && av.geometry.max_width == 256 &&
		      av.geometry.max_height == 224 && av.geometry.aspect_ratio == 4.0f / 3.0f, "size of the picture");
		check(retro_get_region() == (region ? RETRO_REGION_PAL : RETRO_REGION_NTSC), "region %u as libretro calls it", region);
	}
	region = NTSC;
}

static void test_keys(void)
{
	static const uint8_t number[8] = { 8, 0, 2, 3, 4, 5, 6, 7 };		/* A B Select Start up down left right */

	check(PAD_A == 1 && PAD_B == 2 && PAD_SELECT == 4 && PAD_START == 8 && PAD_UP == 16 && PAD_DOWN == 32 &&
	      PAD_LEFT == 64 && PAD_RIGHT == 128, "the order in which a pad shifts its buttons out");
	for (unsigned keys = 0; keys < 512; keys++) {
		unsigned want = 0;

		for (unsigned i = 0; i < 8; i++)
			want |= (keys >> number[i] & 1) << i;
		if ((want & 0x30) == 0x30)
			want &= 0xcf;
		if ((want & 0xc0) == 0xc0)
			want &= 0x3f;
		keys_down[0] = keys | (keys & 1) << 9 | 0xfc00;	/* X, L, R and so on are not on this pad */
		keys_down[1] = keys ^ 0x1ff;
		run();
		check(nes.cpu.pressed[0] == want, "keys %03x: %02x and not %02x", keys, nes.cpu.pressed[0], want);
		check(nes.cpu.pressed[1] == pad_of(keys ^ 0x1ff), "keys %03x on the second pad", keys ^ 0x1ff);
		check(pad_of(keys | 0xfe00) == want, "keys %04x", keys | 0xfe00);
	}
	check(!asked_wrong, "it asked for what no pad has, or before it polled");
	keys_down[0] = keys_down[1] = 0;
}

static void test_run(void)
{
	bool same = true;

	calls[0] = 0;
	run();
	check(!strcmp(calls, "F"), "a run is one picture: %s", calls);
	check(polls == 1 && shows == 1 && show_w == 256 && show_h == 224, "polls and pictures");
	for (unsigned y = 0; y < 224; y++)
		for (unsigned x = 0; x < 256; x++)
			same &= shown[y][x] == (uint16_t)(dot(x, y + 8) * 40503u + 7);
	check(same, "the picture: lines 8 to 231, in the colours of nes_rgb");
	for (unsigned part = 0; part < 3; part++) {
		takes = part ? part * 100 - 1 : 0;
		run();
		same = heard_n == samples_made && !nes_sounds;
		for (unsigned i = 0; i < heard_n; i++)
			same &= heard[i][0] == (int16_t)(i * 61u + nes.ram[0]) && heard[i][1] == heard[i][0];
		check(same, "the sound, %u at once: %u samples", takes, heard_n);
	}
	takes = ~0u;
	run();
	check(!nes_sounds, "a player that takes no sound: what is left is for nobody");
	takes = 0;
	samples_made = 0;
	run();
	check(!heard_n, "no samples");
	samples_made = SOUND_MOST;
	run();
	check(heard_n == SOUND_MOST && heard[SOUND_MOST - 1][1] == (int16_t)((SOUND_MOST - 1) * 61u + nes.ram[0]), "as many as fit");
	samples_made = 532;

	for (seen_now = 0; seen_now < 8; seen_now++) {
		unsigned before = nes.ram[0];

		run();
		check(shows == (seen_now & 1) && nes_blind == !(seen_now & 1), "seen %d: %u pictures", seen_now, shows);
		check(nes.ram[0] == (uint8_t)(before + 1) && heard_n == 532, "seen %d: the machine runs on", seen_now);
	}
	seen_now = 3;
	no_enable = true;
	run();
	check(shows == 1 && !nes_blind, "a player that does not know of hidden pictures sees all");
	no_enable = false;
	calls[0] = 0;
	retro_reset();
	check(!strcmp(calls, "R") && !nes_sounds, "reset: %s", calls);
}

static void test_load(void)
{
	static uint8_t large[FILE_MOST + 1];
	struct retro_game_info g;

	region = mapper = 0;
	check(load("game", 4) && !strcmp(calls, "ULCP") && !nes_sounds && !told, "another game: %s", calls);
	retro_unload_game();
	check(!strcmp(calls, "ULCPU"), "unload: %s", calls);
	retro_unload_game();
	check(!strcmp(calls, "ULCPU"), "unload once more: %s", calls);
	calls[0] = 0;
	run();
	retro_reset();
	check(!calls[0] && !shows && !heard_n, "without a game nothing runs: %s", calls);
	check(!retro_serialize_size() && !retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) &&
	      !retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) && !retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM) &&
	      !retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) && !retro_serialize(large, sizeof(large)) &&
	      !retro_unserialize(large, sizeof(large)), "without a game there is no memory and no state");

	check(load("game", 4) && !strcmp(calls, "LCP"), "the first game: %s", calls);
	refuse = "because";
	check(!load("bad", 3) && !strcmp(calls, "ULU"), "a file that is refused: %s", calls);
	check(told && !strcmp(told, "because"), "the player is told why");
	check(!retro_serialize_size() && !retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM) && !nes_more, "nothing is left of it");
	retro_unload_game();
	check(!strcmp(calls, "ULU"), "unload behind it: %s", calls);
	refuse = NULL;
	check(!load(large, sizeof(large)) && !strchr(calls, 'L') && told && strstr(told, "larger"), "a file that is too large");
	check(load(large, sizeof(large) - 1) && !told, "the largest");
	check(!load(large, 0) && !load(NULL, 5) && !retro_load_game(NULL) && !strchr(calls, 'L'), "no file");
	g = game_of(large, 5);
	no_format = true;
	check(!retro_load_game(&g) && !strchr(calls, 'L'), "a player that has no RGB565");
	no_format = false;
	check(!retro_load_game_special(0, &g, 1), "special");
}

static void test_memory(void)
{
	check(load("game", 4), "not loaded");
	check(retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) == cart.prg_ram && retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) == 0x2000,
	      "save memory");
	check(retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM) == nes.ram && retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 0x800,
	      "work memory");
	check(!retro_get_memory_data(RETRO_MEMORY_RTC) && !retro_get_memory_size(RETRO_MEMORY_RTC), "no clock");
	battery = 0x400;
	check(load("game", 4) && retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) == 0x400, "only so much as has a battery");
	battery = 0;
	check(load("game", 4) && !retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) && !retro_get_memory_size(RETRO_MEMORY_SAVE_RAM),
	      "no battery");
	battery = 0x2000;
}

static void test_states(void)
{
	size_t size;
	uint8_t *a, *b;

	more = 0x2000;
	mapper = 1;
	check(load("game", 4), "not loaded");
	size = retro_serialize_size();
	check(size == sizeof(head_t) + sizeof(nes_t) + 0x2000, "size %zu", size);
	a = malloc(size + 1);
	b = malloc(size);
	for (unsigned i = 0; i < 5; i++)
		run();
	nes_more[0] = 77;
	memset(a, 0xee, size + 1);
	check(!retro_serialize(a, size - 1) && a[0] == 0xee, "no room");
	nes.apu.phase = 0;
	check(retro_serialize(a, size + 1) && a[size] == 0xee, "save");
	check(((const nes_t *)(const void *)(a + sizeof(head_t)))->apu.phase == 4711, "behind nes_saving()");
	run();
	nes_more[0] = 1;
	nes_sounds = 9;
	calls[0] = 0;
	check(retro_unserialize(a, size) && !strcmp(calls, "l") && !nes_sounds, "load: %s", calls);
	check(nes.ram[0] == 5 && nes_more[0] == 77 && nes_more[0x1fff] == 5, "all of it is back");
	check(retro_serialize(b, size) && !memcmp(a, b, size), "the same state once more");

	/* bytes at an odd address, and more of them than needed */
	memmove(a + 1, a, size);
	run();
	check(retro_unserialize(a + 1, size) && nes.ram[0] == 5, "from an odd address");
	memmove(a, a + 1, size);

	/* what is refused changes nothing */
	run();
	calls[0] = 0;
	check(!retro_unserialize(a, size - 1) && !retro_unserialize(a, 3) && !retro_unserialize(a, 0), "too short");
	for (unsigned i = 0; i < sizeof(head_t); i++) {
		a[i] ^= 1;
		check(!retro_unserialize(a, size), "byte %u of the head is wrong", i);
		a[i] ^= 1;
	}
	fits = false;
	check(!retro_unserialize(a, size), "nes_fits() says no");
	fits = true;
	check(nes.ram[0] == 6 && nes_more[0x1fff] == 6 && !calls[0], "what was refused changed something: %s", calls);
	check(retro_unserialize(a, size) && nes.ram[0] == 5, "and now it is taken");

	/* other games */
	check(load("Game", 4) && !retro_unserialize(a, size), "a state of another game");
	check(load("game", 4) && retro_unserialize(a, size), "the same game once more");
	mapper = 4;
	check(load("game", 4) && !retro_unserialize(a, size), "the same bytes on another board");
	mapper = 1;
	region = PAL;
	check(load("game", 4) && !retro_unserialize(a, size), "the same bytes in another region");
	region = NTSC;
	more = battery = 0;
	check(load("game", 4) && retro_serialize_size() == sizeof(head_t) + sizeof(nes_t), "no memory in the cartridge");
	check(!retro_unserialize(a, size) && retro_serialize(b, size) && retro_unserialize(b, size), "its states");
	more = battery = 0x2000;
	free(a);
	free(b);
	retro_unload_game();
}

int main(void)
{
	retro_set_environment(env);
	retro_set_video_refresh(show_it);
	retro_set_audio_sample_batch(hear);
	retro_set_input_poll(poll_it);
	retro_set_input_state(key);
	retro_init();
	test_info();
	test_keys();
	test_run();
	test_load();
	test_memory();
	test_states();
	retro_deinit();
	printf("%u checks, %u wrong\n", checks, wrong);
	return !!wrong;
}
