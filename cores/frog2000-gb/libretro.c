/* SPDX-License-Identifier: MIT
 *
 * libretro.c: how the player starts the core, runs a picture, and saves and loads.
 *
 * Written from the interface itself: libretro.h of libretro-common (MIT licence).
 * No source of an emulator was read for it.
 *
 * A state is the block gb, with as much battery memory as the cartridge has, behind a short head.  The player's file
 * around it knows game and core and has a checksum; the head is for a state that is not from this version.
 *
 * Sound: 32,000 samples a second, because for this rate the player has a table of weights that keeps the high tones
 * (lib/include/frog_resample.h).  It adds left and right; both are the same here, and already half of their sum.
 *
 * The clock of a cartridge (MBC3 and others): cart.c has it in gb, and it goes on with the game.  The save file wants
 * what the core before this one wrote, see cart_clock_out().  The player looks at these bytes again and again and
 * writes the file when they have changed, so they change only when the game has changed its battery memory, or a state
 * was loaded.
 *
 * test/life.sh runs all of this at random, and the two versions of the core side by side.
 */
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "libretro.h"
#include "gb.h"

#define STATE_MAGIC 0x42475246u		/* "FRGB" */
#define STATE_VERSION 1u		/* one more whenever gb_t changes or its meaning does: also "abi" in build.sh */
#define ROUND 0x1000u
#define MOST 0x800000u			/* bytes of a program; a file may have 512 in front of it and 64 behind it */
enum { SOUNDS = (DOTS_FRAME * 125 + 8192) / 16384 };	/* in the time of a picture */

typedef struct {
	uint32_t magic, version, size;	/* size of all of it */
	uint32_t game;			/* a sum of the cartridge */
} head_t;

static retro_environment_t environment;
static retro_video_refresh_t video;
static retro_audio_sample_batch_t audio;
static retro_input_poll_t poll;
static retro_input_state_t pressed;
static uint8_t *room;
static uint32_t game;
static uint8_t clock_file[RTC_BYTES], clock_seen[RTC_BYTES];
static int16_t both[SOUND_MOST][2];

void retro_set_environment(retro_environment_t f) { environment = f; }
void retro_set_video_refresh(retro_video_refresh_t f) { video = f; }
void retro_set_audio_sample(retro_audio_sample_t f) { (void)f; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t f) { audio = f; }
void retro_set_input_poll(retro_input_poll_t f) { poll = f; }
void retro_set_input_state(retro_input_state_t f) { pressed = f; }
void retro_set_controller_port_device(unsigned port, unsigned device) { (void)port; (void)device; }
unsigned retro_api_version(void) { return RETRO_API_VERSION; }
unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }
void retro_cheat_reset(void) { }
void retro_cheat_set(unsigned i, bool on, const char *code) { (void)i; (void)on; (void)code; }
bool retro_load_game_special(unsigned t, const struct retro_game_info *g, size_t n)
{
	(void)t; (void)g; (void)n;
	return false;
}
void retro_init(void) { }
void retro_deinit(void) { retro_unload_game(); }

void retro_get_system_info(struct retro_system_info *i)
{
	memset(i, 0, sizeof(*i));
	i->library_name = "Frog Game Boy";
	i->library_version = "1";
	i->valid_extensions = "gb|gbc|cgb";
	i->need_fullpath = false;
}
void retro_get_system_av_info(struct retro_system_av_info *i)
{
	memset(i, 0, sizeof(*i));
	i->geometry.base_width = i->geometry.max_width = GB_WIDTH;
	i->geometry.base_height = i->geometry.max_height = GB_HEIGHT;
	i->geometry.aspect_ratio = (float)GB_WIDTH / GB_HEIGHT;
	i->timing.fps = (double)GB_HZ / DOTS_FRAME;
	i->timing.sample_rate = 32000;
}

bool retro_load_game(const struct retro_game_info *g)
{
	enum retro_pixel_format format = RETRO_PIXEL_FORMAT_RGB565;
	struct retro_message no = { NULL, 300 };

	retro_unload_game();
	if (!g || !g->data || !g->size || g->size > MOST + 512 + 64 ||
	    !environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format))
		return false;
	if (!(room = malloc(CART_ROOM(g->size > MOST ? MOST : g->size) + ROUND)))
		return false;			/* the player finds ENOMEM in errno, and says it */
	no.msg = cart_load(g->data, (uint32_t)g->size,
		(uint8_t *)(((uintptr_t)room + ROUND - 1) & ~(uintptr_t)(ROUND - 1)));
	if (no.msg) {
		environment(RETRO_ENVIRONMENT_SET_MESSAGE, &no);	/* why: for a player that shows it */
		retro_unload_game();
		return false;
	}
	game = 2166136261u;
	for (uint32_t i = 0; i < cart.size; i += 4) {
		uint32_t w;

		memcpy(&w, cart.rom + i, 4);
		game = (game ^ w) * 16777619u;
		game ^= game >> 15;
	}
	/* the same program on another board: its registers would mean something else */
	game = (game ^ (uint32_t)(cart.board | cart.clock << 8 | cart.battery << 9 | cart.cgb << 10)) * 16777619u;
	cart_first();
	gb_power();
	if (cart.clock)
		cart_clock_out(clock_file, time(NULL));
	memcpy(clock_seen, clock_file, sizeof(clock_seen));
	gb_sounds = 0;
	return true;
}
void retro_unload_game(void)
{
	free(room);
	room = NULL;
	memset(&cart, 0, sizeof(cart));
}
void retro_reset(void)
{
	if (!room)
		return;
	gb_power();				/* battery memory and clock of the cartridge stay: cart_first() has those */
	gb_sounds = 0;
}

/* STOP: the time of the machine stands still, but not that of the player.  Silence for the rest of the picture */
static void stands_still(void)
{
	int v = gb_sounds ? gb_sound[gb_sounds - 1] : 0;

	while (gb_sounds < SOUNDS)
		gb_sound[gb_sounds++] = (int16_t)(v = v * 15 / 16);
}

void retro_run(void)
{
	static const struct { uint8_t id, pad; } keys[] = {
		{ RETRO_DEVICE_ID_JOYPAD_UP, PAD_UP }, { RETRO_DEVICE_ID_JOYPAD_DOWN, PAD_DOWN },
		{ RETRO_DEVICE_ID_JOYPAD_LEFT, PAD_LEFT }, { RETRO_DEVICE_ID_JOYPAD_RIGHT, PAD_RIGHT },
		{ RETRO_DEVICE_ID_JOYPAD_A, PAD_A }, { RETRO_DEVICE_ID_JOYPAD_B, PAD_B },
		{ RETRO_DEVICE_ID_JOYPAD_START, PAD_START }, { RETRO_DEVICE_ID_JOYPAD_SELECT, PAD_SELECT },
	};
	int seen = 3;
	unsigned m = 0;

	if (!room)
		return;
	if (!environment(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &seen))
		seen = 3;
	poll();
	for (unsigned i = 0; i < sizeof(keys) / sizeof(*keys); i++)
		if (pressed(0, RETRO_DEVICE_JOYPAD, 0, keys[i].id))
			m |= keys[i].pad;
	/* the cross of a Game Boy cannot be pressed on two sides at once, and games crash if it is */
	if ((m & (PAD_LEFT | PAD_RIGHT)) == (PAD_LEFT | PAD_RIGHT))
		m &= ~(unsigned)(PAD_LEFT | PAD_RIGHT);
	if ((m & (PAD_UP | PAD_DOWN)) == (PAD_UP | PAD_DOWN))
		m &= ~(unsigned)(PAD_UP | PAD_DOWN);
	gb.pressed = (uint8_t)m;
	if (cart.clock && memcmp(clock_file, clock_seen, sizeof(clock_seen)))
		cart_clock_in(clock_file, time(NULL));		/* the player has loaded a save file */

	gb_blind = !(seen & 1);
	gb_frame();
	cart_run();
	if (cart.clock && cart_changed) {
		cart_clock_out(clock_file, time(NULL));
		cart_changed = 0;
	}
	memcpy(clock_seen, clock_file, sizeof(clock_seen));

	if (!gb_blind)
		video(gb_picture, GB_WIDTH, GB_HEIGHT, sizeof(gb_picture[0]));
	if (gb.cpu.halted == HALT_STOP)
		stands_still();
	for (unsigned i = 0; i < gb_sounds; i++)
		both[i][0] = both[i][1] = gb_sound[i];
	for (unsigned at = 0; at < gb_sounds; ) {
		size_t n = audio(both[at], gb_sounds - at);

		if (!n)
			break;
		at += (unsigned)n;
	}
	gb_sounds = 0;
}

/* ---------------------------------------------------------------- states and memory */

size_t retro_serialize_size(void)
{
	return room ? sizeof(head_t) + offsetof(gb_t, sram) + cart.sram_size : 0;
}
bool retro_serialize(void *to, size_t n)
{
	head_t h = { STATE_MAGIC, STATE_VERSION, (uint32_t)retro_serialize_size(), game };

	if (!room || n < h.size)
		return false;
	memcpy(to, &h, sizeof(h));
	memcpy((uint8_t *)to + sizeof(h), &gb, h.size - sizeof(h));
	return true;
}
bool retro_unserialize(const void *from, size_t n)
{
	head_t h;

	if (!room || n < sizeof(h))
		return false;
	memcpy(&h, from, sizeof(h));
	if (h.magic != STATE_MAGIC || h.version != STATE_VERSION || h.game != game ||
	    h.size != retro_serialize_size() || n < h.size || !gb_fits((const uint8_t *)from + sizeof(h)))
		return false;
	memcpy(&gb, (const uint8_t *)from + sizeof(h), h.size - sizeof(h));
	gb_loaded();
	gb_sounds = 0;
	/* the clock is the one in the state, also if the player read a save file just before; and that file gets it, at
	 * once: the battery memory is that of the state, too */
	if (cart.clock)
		cart_clock_out(clock_file, time(NULL));
	memcpy(clock_seen, clock_file, sizeof(clock_seen));
	cart_changed = 0;
	return true;
}

void *retro_get_memory_data(unsigned id)
{
	switch (room ? id : ~0u) {
	case RETRO_MEMORY_SAVE_RAM: return cart.battery && cart.sram_size ? gb.sram : NULL;
	case RETRO_MEMORY_RTC: return cart.clock ? clock_file : NULL;
	case RETRO_MEMORY_SYSTEM_RAM: return gb.wram;
	case RETRO_MEMORY_VIDEO_RAM: return gb.vram;
	default: return NULL;
	}
}
size_t retro_get_memory_size(unsigned id)
{
	switch (room ? id : ~0u) {
	case RETRO_MEMORY_SAVE_RAM: return cart.battery ? cart.sram_size : 0;
	case RETRO_MEMORY_RTC: return cart.clock ? RTC_BYTES : 0;
	case RETRO_MEMORY_SYSTEM_RAM: return cart.cgb ? sizeof(gb.wram) : 0x2000;
	case RETRO_MEMORY_VIDEO_RAM: return cart.cgb ? sizeof(gb.vram) : 0x2000;
	default: return 0;
	}
}
