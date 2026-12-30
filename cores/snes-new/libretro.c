/* SPDX-License-Identifier: MIT
 *
 * libretro.c: how the player starts the core, runs a picture, and saves and loads.
 *
 * Sources: the interface itself (libretro.h of libretro-common, MIT licence), and Fullsnes for the clock ("SNES
 * Timings") and the brightness ("SNES PPU Control").  No source of an emulator was read for it.
 *
 * A state is the block sn, with as much battery memory as the cartridge has, and what its chip needs, behind a short
 * head.  The player's file around it knows game and core and has a checksum; the head is for a state that is not from
 * this version.
 */
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
#include "chip.h"

#define STATE_MAGIC 0x534e5346u		/* "FSNS" */
#define ROUND 0x2000u
#define STATE_VERSION 2u		/* one more whenever snes_t changes: also "abi" in build.sh */

typedef struct {
	uint32_t magic, version, size;	/* size of all of it */
	uint32_t game;			/* a sum of the cartridge */
} head_t;

static retro_environment_t environment;
static retro_video_refresh_t video;
static retro_audio_sample_batch_t audio;
static retro_input_poll_t poll;
static retro_input_state_t pressed;
static uint8_t *rom, *rom_room;
static uint32_t game;
static uint16_t screen[SCREEN_ROWS * 512];
uint8_t snes_sixth[16][32];

void retro_set_environment(retro_environment_t f) { environment = f; }
void retro_set_video_refresh(retro_video_refresh_t f) { video = f; }
void retro_set_audio_sample(retro_audio_sample_t f) { (void)f; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t f) { audio = f; }
void retro_set_input_poll(retro_input_poll_t f) { poll = f; }
void retro_set_input_state(retro_input_state_t f) { pressed = f; }
void retro_set_controller_port_device(unsigned port, unsigned device) { (void)port; (void)device; }
unsigned retro_api_version(void) { return RETRO_API_VERSION; }
unsigned retro_get_region(void) { return cart.pal ? RETRO_REGION_PAL : RETRO_REGION_NTSC; }
void retro_cheat_reset(void) { }
void retro_cheat_set(unsigned i, bool on, const char *code) { (void)i; (void)on; (void)code; }
bool retro_load_game_special(unsigned t, const struct retro_game_info *g, size_t n) { (void)t; (void)g; (void)n; return false; }

void retro_init(void)
{
	/* the brightness of the console works finer than its colours: 8 bits, then the upper 6 */
	for (unsigned b = 1; b < 16; b++)
		for (unsigned c = 0; c < 32; c++)
#ifdef GATE	/* test/games.py: the brightness of the present core, so that everything else can be compared */
			snes_sixth[b][c] = (uint8_t)((2 * c * b + 15) / 30 << 1);
#else
			snes_sixth[b][c] = (uint8_t)((c << 3 | c >> 2) * (b + 1) / 16 >> 2);
#endif
}
void retro_deinit(void) { }

void retro_get_system_info(struct retro_system_info *i)
{
	memset(i, 0, sizeof(*i));
	i->library_name = "Frog SNES";
	i->library_version = "1";
	i->valid_extensions = "sfc|smc";
}
void retro_get_system_av_info(struct retro_system_av_info *i)
{
	memset(i, 0, sizeof(*i));
	i->geometry.base_width = 256;
	i->geometry.base_height = 224;
	i->geometry.max_width = 512;
	i->geometry.max_height = SCREEN_ROWS;
	i->geometry.aspect_ratio = 4.0f / 3.0f;
	/* clocks in a second / clocks in a picture; every other one has a line that is 4 clocks shorter */
	i->timing.fps = cart.pal ? 21281370.0 / (312 * 1364) : 21477272.7 / (262 * 1364 - 2);
	i->timing.sample_rate = 32000.0;
}

bool retro_load_game(const struct retro_game_info *g)
{
	enum retro_pixel_format format = RETRO_PIXEL_FORMAT_RGB565;

	retro_unload_game();
	if (!g || !g->data || !g->size || g->size > 0x800200 || !environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format))
		return false;
	/* the player gives its copy back.  The fast processor wants the program at a round address, without the header of a
	 * copier; and what lies behind a file that ends within 8 KiB must not be chance */
	if (!(rom_room = calloc(1, g->size + 3 * ROUND)))
		return false;
	rom = (uint8_t *)(((uintptr_t)rom_room + 2 * ROUND - 1) & ~(uintptr_t)(ROUND - 1)) -
	      ((g->size & 0x3ff) == 0x200 ? 512 : 0);
	memcpy(rom, g->data, g->size);
	/* a chip that is not there: say so instead of a black screen.  Only the clock (S-RTC) is nothing a game waits for */
	if (cart_load(rom, (uint32_t)g->size) || (cart.chip && !chip && cart.chip != 5 + 1)) {
		retro_unload_game();
		return false;
	}
	game = 2166136261u;
	for (uint32_t i = 0; i < cart.size; i++)
		game = (game ^ cart.rom[i]) * 16777619u;
	snes_power();
	snes_alone = 1;
	snes_sounds = 0;
	return true;
}
void retro_unload_game(void)
{
	free(rom_room);
	rom = rom_room = NULL;
	memset(&cart, 0, sizeof(cart));
	chip = NULL;
}
void retro_reset(void)
{
	snes_reset();
	snes_sounds = 0;
}

#ifdef PAINTER
static void show(void)
{
	unsigned wide = snes_wide ? 512 : 256, laced = sn.reg[0x33] & 1, lines = sn.reg[0x33] & 4 ? 239 : 224;

	video(painter_show(lines, laced, screen), wide, laced ? lines * 2 : lines, wide * sizeof(*screen));
}
#else
static void show(void)
{
	unsigned wide = snes_wide ? 512 : 256, laced = sn.reg[0x33] & 1, lines = sn.reg[0x33] & 4 ? 239 : 224;
	unsigned rows = laced ? lines * 2 : lines, step = 512 / wide;
	uint16_t *to = screen;

	for (unsigned y = 0; y < rows; y++) {
		unsigned row = laced ? y : snes_newest[y];	/* a program can end interlace within the picture */
		const uint16_t *from = snes_picture[row] + step - 1;
		const uint8_t *s = snes_sixth[snes_bright[row]];

		for (unsigned x = 0; x < wide; x++, from += step)
			*to++ = (uint16_t)(s[*from & 31] >> 1 << 11 | s[*from >> 5 & 31] << 5 | s[*from >> 10 & 31] >> 1);
	}
	video(screen, wide, rows, wide * sizeof(*screen));
}
#endif

void retro_run(void)
{
	int seen = 3;

	if (!environment(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &seen))
		seen = 3;
	poll();
	for (unsigned port = 0; port < 2; port++) {
		unsigned m = 0;

		/* B Y Select Start up down left right A X L R: the console sends them in the order of libretro */
		for (unsigned id = 0; id < 12; id++)
			if (pressed(port, RETRO_DEVICE_JOYPAD, 0, id))
				m |= 0x8000u >> id;
		sn.joy_in[port] = (uint16_t)m;
	}
	snes_blind = !(seen & 1);
	snes_frame();
	if (!snes_blind)
		show();
	snes_alone = snes_blind;
	for (unsigned at = 0; at < snes_sounds; ) {
		size_t n = audio(snes_sound[at], snes_sounds - at);

		if (!n)
			break;
		at += (unsigned)n;
	}
	snes_sounds = 0;
}

/* ---------------------------------------------------------------- states and memory */

static size_t chip_size(void) { return chip ? chip->state : 0; }
size_t retro_serialize_size(void)
{
	return rom ? sizeof(head_t) + offsetof(snes_t, sram) + cart.sram_size + chip_size() : 0;
}
bool retro_serialize(void *to, size_t n)
{
	head_t h = { STATE_MAGIC, STATE_VERSION, (uint32_t)retro_serialize_size(), game };

	if (!rom || n < h.size)
		return false;
	apu_state();
	memcpy(to, &h, sizeof(h));
	memcpy((uint8_t *)to + sizeof(h), &sn, h.size - chip_size() - sizeof(h));
	memcpy((uint8_t *)to + h.size - chip_size(), sn.chip, chip_size());
	return true;
}
bool retro_unserialize(const void *from, size_t n)
{
	head_t h;

	if (!rom || n < sizeof(h))
		return false;
	memcpy(&h, from, sizeof(h));
	if (h.magic != STATE_MAGIC || h.version != STATE_VERSION || h.game != game || h.size != retro_serialize_size() ||
	    n < h.size || !snes_fits((const uint8_t *)from + sizeof(h), (const uint8_t *)from + h.size - chip_size()))
		return false;
	memcpy(&sn, (const uint8_t *)from + sizeof(h), h.size - chip_size() - sizeof(h));
	memcpy(sn.chip, (const uint8_t *)from + h.size - chip_size(), chip_size());
	if (chip && chip->loaded)
		chip->loaded();
	snes_map();
#ifdef PAINTER
	painter_new();
#endif
	apu_new();
	snes_alone = 1;
	snes_sounds = 0;
	return true;
}

static size_t clock_size(void) { return chip && !cart.no_clock ? chip->clock_size : 0; }
void *retro_get_memory_data(unsigned id)
{
	switch (rom ? id : ~0u) {
	case RETRO_MEMORY_SAVE_RAM: return cart.sram_size ? sn.sram : NULL;
	case RETRO_MEMORY_RTC: return clock_size() ? sn.chip + chip->clock_at : NULL;
	case RETRO_MEMORY_SYSTEM_RAM: return sn.wram;
	case RETRO_MEMORY_VIDEO_RAM: return sn.vram;
	default: return NULL;
	}
}
size_t retro_get_memory_size(unsigned id)
{
	switch (rom ? id : ~0u) {
	case RETRO_MEMORY_SAVE_RAM: return cart.sram_size;
	case RETRO_MEMORY_RTC: return clock_size();
	case RETRO_MEMORY_SYSTEM_RAM: return sizeof(sn.wram);
	case RETRO_MEMORY_VIDEO_RAM: return sizeof(sn.vram);
	default: return 0;
	}
}
