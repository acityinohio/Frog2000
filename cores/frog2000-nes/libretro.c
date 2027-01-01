/* SPDX-License-Identifier: MIT
 *
 * libretro.c: how the player starts the core, runs a picture, and saves and loads.
 *
 * Written from: the interface itself (libretro.h of libretro-common, MIT licence), and facts/ for the clocks.
 * No source of an emulator was read for it.
 *
 * Picture: 256 x 224 in RGB565.  The chip makes 240 lines; the 8 at the top and the 8 at the bottom lay outside of most
 * televisions, and the player has always shown the others over the whole screen (docs/design.md 6.9).
 *
 * Sound: 32,000 samples a second (apu.c), the same on both sides.
 *
 * A state is the block nes and the memory in the cartridge behind a short head.  The player's file around it knows game
 * and core and has a checksum; the head is for a state that is not from this version or not from this game.  Bytes that
 * cannot be a state of this machine are refused (nes_fits()), and then nothing has changed.
 */
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
#include "pads.h"

#define STATE_MAGIC 0x534e5246u		/* "FRNS" */
#define STATE_VERSION 1u		/* one more whenever nes_t changes: also "abi" in build.sh */
#define FILE_MOST 0x1000000u		/* no board in facts/cartridges.md has more */
enum { WIDTH = 256, LINES = 224, FIRST = 8 };

typedef struct {
	uint32_t magic, version, size;	/* size of all of it */
	uint32_t game;			/* cart.crc */
	uint32_t board;			/* the same bytes can be in two files with other heads */
} head_t;

static retro_environment_t environment;
static retro_video_refresh_t video;
static retro_audio_sample_batch_t audio;
static retro_input_poll_t poll;
static retro_input_state_t pressed;
static bool loaded;

void retro_set_environment(retro_environment_t f) { environment = f; }
void retro_set_video_refresh(retro_video_refresh_t f) { video = f; }
void retro_set_audio_sample(retro_audio_sample_t f) { (void)f; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t f) { audio = f; }
void retro_set_input_poll(retro_input_poll_t f) { poll = f; }
void retro_set_input_state(retro_input_state_t f) { pressed = f; }
void retro_set_controller_port_device(unsigned port, unsigned device) { (void)port; (void)device; }
unsigned retro_api_version(void) { return RETRO_API_VERSION; }
unsigned retro_get_region(void) { return cart.region == NTSC ? RETRO_REGION_NTSC : RETRO_REGION_PAL; }
void retro_cheat_reset(void) { }
void retro_cheat_set(unsigned i, bool on, const char *code) { (void)i; (void)on; (void)code; }
bool retro_load_game_special(unsigned t, const struct retro_game_info *g, size_t n)
{
	(void)t; (void)g; (void)n;
	return false;
}
void retro_init(void) { }
void retro_deinit(void) { }

void retro_get_system_info(struct retro_system_info *i)
{
	memset(i, 0, sizeof(*i));
	i->library_name = "Frog NES";
	i->library_version = "1";
	i->valid_extensions = "nes";
	i->need_fullpath = false;
}
void retro_get_system_av_info(struct retro_system_av_info *i)
{
	/* dots in a line times lines; the processor takes 3 dots for a clock, in PAL 3.2.  When something is shown every
	 * other picture of NTSC is one dot shorter (facts/ppu.md): that is the half */
	double dots = cart.region == NTSC ? 341 * 262 - 0.5 : 341 * 312;
	double rate = cart.region == NTSC ? CPU_HZ_NTSC * 3.0 : cart.region == PAL ? CPU_HZ_PAL * 3.2 : CPU_HZ_DENDY * 3.0;

	memset(i, 0, sizeof(*i));
	i->geometry.base_width = i->geometry.max_width = WIDTH;
	i->geometry.base_height = i->geometry.max_height = LINES;
	i->geometry.aspect_ratio = 4.0f / 3.0f;
	i->timing.fps = rate / dots;
	i->timing.sample_rate = SOUND_RATE;
}

bool retro_load_game(const struct retro_game_info *g)
{
	enum retro_pixel_format format = RETRO_PIXEL_FORMAT_RGB565;
	struct retro_message no = { NULL, 300 };

	retro_unload_game();
	if (!g || !g->data || !g->size || !environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format))
		return false;
	no.msg = g->size > FILE_MOST ? "The file is larger than any cartridge" : cart_load(g->data, (uint32_t)g->size);
	if (no.msg) {
		environment(RETRO_ENVIRONMENT_SET_MESSAGE, &no);	/* why: for a player that shows it */
		cart_unload();
		return false;
	}
	colours_make();
	nes_power();
	nes_sounds = 0;
	loaded = true;
	return true;
}
void retro_unload_game(void)
{
	if (loaded)
		cart_unload();
	loaded = false;
}
void retro_reset(void)
{
	if (!loaded)
		return;
	nes_reset();
	nes_sounds = 0;
}

static void show(void)
{
#ifdef FAST_PICTURE		/* the dots are in the colours of the screen already (painter.c) */
	video(nes_picture[FIRST], WIDTH, LINES, sizeof(*nes_picture));
#else
	static uint16_t screen[LINES][WIDTH];

	for (unsigned y = 0; y < LINES; y++)
		for (unsigned x = 0; x < WIDTH; x++)
			screen[y][x] = nes_rgb[nes_picture[FIRST + y][x] & 511];
	video(screen, WIDTH, LINES, sizeof(*screen));
#endif
}

static void play(void)
{
#ifdef FAST_SOUND			/* both sides are there (sound_fast.c) */
	const int16_t (*both)[2] = (const int16_t (*)[2])nes_sound;
#else
	static int16_t both[SOUND_MOST][2];

	for (unsigned i = 0; i < nes_sounds; i++)
		both[i][0] = both[i][1] = nes_sound[i];
#endif
	for (unsigned at = 0; at < nes_sounds; ) {
		size_t n = audio(both[at], nes_sounds - at);

		if (!n)
			break;
		at += (unsigned)n;
	}
	nes_sounds = 0;
}

void retro_run(void)
{
	int seen = 3;

	if (!loaded)
		return;
	if (!environment(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &seen))
		seen = 3;
	poll();
	for (unsigned port = 0; port < 2; port++) {
		unsigned keys = 0;

		for (unsigned i = 0; i <= RETRO_DEVICE_ID_JOYPAD_A; i++)
			keys |= (unsigned)!!pressed(port, RETRO_DEVICE_JOYPAD, 0, i) << i;
		nes.cpu.pressed[port] = pad_of(keys);
	}
	nes_blind = !(seen & 1);
	nes_frame();
	if (!nes_blind)
		show();
	play();
}

/* ---------------------------------------------------------------- states and memory */

size_t retro_serialize_size(void)
{
	return loaded ? sizeof(head_t) + sizeof(nes) + nes_more_size : 0;
}
static head_t head(void)
{
	return (head_t){ STATE_MAGIC, STATE_VERSION, (uint32_t)retro_serialize_size(), cart.crc,
		(uint32_t)cart.mapper << 16 | (uint32_t)cart.submapper << 8 | (uint32_t)cart.region << 4 | cart.mirror };
}
bool retro_serialize(void *to, size_t n)
{
	head_t h = head();

	if (!loaded || n < h.size)
		return false;
	nes_saving();
	memcpy(to, &h, sizeof(h));
	memcpy((uint8_t *)to + sizeof(h), &nes, sizeof(nes));
	if (nes_more_size)
		memcpy((uint8_t *)to + sizeof(h) + sizeof(nes), nes_more, nes_more_size);
	return true;
}
bool retro_unserialize(const void *from, size_t n)
{
	static nes_t other;		/* the player's bytes may lie at an odd address */
	head_t h = head();

	if (!loaded || n < h.size || memcmp(from, &h, sizeof(h)))
		return false;
	memcpy(&other, (const uint8_t *)from + sizeof(h), sizeof(other));
	if (!nes_fits(&other))
		return false;
	nes = other;
	if (nes_more_size)
		memcpy(nes_more, (const uint8_t *)from + sizeof(h) + sizeof(nes), nes_more_size);
	nes_loaded();
	nes_sounds = 0;
	return true;
}

void *retro_get_memory_data(unsigned id)
{
	switch (loaded ? id : ~0u) {
	case RETRO_MEMORY_SAVE_RAM: return cart.battery_size ? cart.prg_ram : NULL;
	case RETRO_MEMORY_SYSTEM_RAM: return nes.ram;
	default: return NULL;
	}
}
size_t retro_get_memory_size(unsigned id)
{
	switch (loaded ? id : ~0u) {
	case RETRO_MEMORY_SAVE_RAM: return cart.battery_size;
	case RETRO_MEMORY_SYSTEM_RAM: return sizeof(nes.ram);
	default: return 0;
	}
}
