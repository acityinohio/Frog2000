/* SPDX-License-Identifier: MIT
 *
 * libretro.c: how the player starts the core, runs a picture, and saves and loads.
 *
 * Written from: the interface itself (libretro.h of libretro-common, MIT licence), and facts/ for clocks and colours.
 * No source of an emulator was read for it.
 *
 * A state is the block md, with as much battery memory as the cartridge has, behind a short head.  The player's file
 * around it knows game and core and has a checksum; the head is for a state that is not from this version.
 *
 * Sound: 53,267 samples a second (50 Hz: 52,781), one for each of the FM chip, the same on both sides (sound.c).  The
 * player takes any rate: it adds both sides and draws straight lines from sample to sample to its own 44,100 (lib/include/frog_resample.h).  It would
 * like 32,000 (GET_TARGET_SAMPLE_RATE), but a fast version should give 53,267 as well: these lines lose 1 dB at 10 kHz
 * then, and 2.9 from 32,000; a filter down to 32,000 would be work for the core; and a sample more costs the player
 * some twenty instructions (counted in its source, not measured).  Nobody hears it if both sides are (l + r) >> 1.
 */
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "libretro.h"
#include "md.h"

#define STATE_MAGIC 0x444d5246u		/* "FRMD" */
#define STATE_VERSION 3u		/* one more whenever md_t changes: also "abi" in build.sh */
#define ROUND 0x10000u
#define ROOM_MORE 0x80000u		/* cart_load() may fill up behind the program */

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
static uint16_t screen[LINES_MOST * 320] __attribute__((aligned(4)));
uint16_t md_rgb[3][16];			/* the steps in RGB565 */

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
	i->library_name = "Frog Genesis";
	i->library_version = "1";
	i->valid_extensions = "md|gen|bin|smd|sms|gg";
	i->need_fullpath = false;
}
void retro_get_system_av_info(struct retro_system_av_info *i)
{
	double clock = cart.pal ? MCLK_PAL : MCLK_NTSC;

	memset(i, 0, sizeof(*i));
	i->geometry.base_width = cart.machine == GENESIS ? 320 : cart.machine == GAME_GEAR ? 160 : 256;
	i->geometry.base_height = cart.machine == GENESIS ? 224 : cart.machine == GAME_GEAR ? 144 : 192;
	i->geometry.max_width = 320;
	i->geometry.max_height = LINES_MOST;
	i->geometry.aspect_ratio = 4.0f / 3.0f;
	i->timing.fps = clock / (MCLK_LINE * (cart.pal ? 313.0 : 262.0));
	i->timing.sample_rate = clock / MCLK_FM;
}

/* The brightness of the 15 steps of the Genesis, 0 to 255, as measured (facts/vdp.md 11.7).  The steps of the small
 * machines are even */
static const uint8_t ramp[15] = { 0, 29, 52, 70, 87, 101, 116, 130, 144, 158, 172, 187, 206, 228, 255 };
static uint16_t part(unsigned step, unsigned full)
{
	unsigned v = cart.machine != GENESIS ? step * 17 : step < 15 ? ramp[step] : 255;

	return (uint16_t)((v * full + 127) / 255);
}

static unsigned machine_of(const struct retro_game_info *g)
{
	const char *dot = g->path ? strrchr(g->path, '.') : NULL;

	if (dot && !strcasecmp(dot, ".sms"))
		return MASTER_SYSTEM;
	return dot && !strcasecmp(dot, ".gg") ? GAME_GEAR : GENESIS;
}

bool retro_load_game(const struct retro_game_info *g)
{
	enum retro_pixel_format format = RETRO_PIXEL_FORMAT_RGB565;
	struct retro_message no = { NULL, 300 };
	uint16_t *at;

	retro_unload_game();
	if (!g || !g->data || !g->size || g->size > 0x1000000 ||
	    !environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format))
		return false;
	/* the player gives its copy back, and the words have to be turned round anyway */
	if (!(room = calloc(1, g->size + ROOM_MORE + ROUND)))
		return false;
	at = (uint16_t *)(void *)(((uintptr_t)room + ROUND - 1) & ~(uintptr_t)(ROUND - 1));
	no.msg = cart_load(g->data, (uint32_t)g->size, at, machine_of(g));
	if (no.msg) {
		environment(RETRO_ENVIRONMENT_SET_MESSAGE, &no);	/* why: for a player that shows it */
		retro_unload_game();
		return false;
	}
	game = 2166136261u;
	for (uint32_t i = 0; i < cart.size / 2; i++)
		game = (game ^ cart.rom[i]) * 16777619u;
	for (unsigned i = 0; i < 16; i++) {
		md_rgb[0][i] = (uint16_t)(part(i, 31) << 11);
		md_rgb[1][i] = (uint16_t)(part(i, 63) << 5);
		md_rgb[2][i] = part(i, 31);
	}
	md_power();
	md_sounds = 0;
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
	md_reset();
	md_sounds = 0;
}

/* Where the dots are not in the colours of the screen yet.  The width is even.  Most dots look like the one before them, so
 * two of them are looked at together, and the last colours are kept */
static unsigned colour_of(unsigned c) { return md_rgb[0][c & 15] | md_rgb[1][c >> 4 & 15] | md_rgb[2][c >> 8 & 15]; }
typedef uint32_t __attribute__((may_alias)) pair_t;
static void show(void)
{
	pair_t *to = (pair_t *)(void *)screen;
	uint32_t had = 0, shown = colour_of(0) * 0x10001;

#ifdef FAST_PICTURE
	if (cart.machine == GENESIS) {
		video(md_picture, md_width, md_lines, sizeof(*md_picture));
		return;
	}
#endif
	for (unsigned y = 0; y < md_lines; y++) {
		const pair_t *from = (const pair_t *)(const void *)md_picture[y], *end = from + md_width / 2;

		while (from < end) {
			uint32_t two = *from++;

			if (two != had) {
				had = two;
				shown = colour_of(two & 0xffff) | colour_of(two >> 16) << 16;
			}
			*to++ = shown;
		}
	}
	video(screen, md_width, md_lines, md_width * sizeof(*screen));
}

void retro_run(void)
{
	/* the three buttons A B C lie on Y B A, X Y Z on L X R; buttons 1 and 2 of the small machines on B and A */
	static const struct { uint8_t id; uint16_t pad; } keys[] = {
		{ RETRO_DEVICE_ID_JOYPAD_UP, PAD_UP }, { RETRO_DEVICE_ID_JOYPAD_DOWN, PAD_DOWN },
		{ RETRO_DEVICE_ID_JOYPAD_LEFT, PAD_LEFT }, { RETRO_DEVICE_ID_JOYPAD_RIGHT, PAD_RIGHT },
		{ RETRO_DEVICE_ID_JOYPAD_Y, PAD_A }, { RETRO_DEVICE_ID_JOYPAD_B, PAD_B },
		{ RETRO_DEVICE_ID_JOYPAD_A, PAD_C }, { RETRO_DEVICE_ID_JOYPAD_START, PAD_START },
		{ RETRO_DEVICE_ID_JOYPAD_L, PAD_X }, { RETRO_DEVICE_ID_JOYPAD_X, PAD_Y },
		{ RETRO_DEVICE_ID_JOYPAD_R, PAD_Z }, { RETRO_DEVICE_ID_JOYPAD_SELECT, PAD_MODE },
	};
	int seen = 3;

	if (!environment(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &seen))
		seen = 3;
	poll();
	for (unsigned port = 0; port < 2; port++) {
		unsigned m = 0;

		for (unsigned i = 0; i < sizeof(keys) / sizeof(*keys); i++)
			if (pressed(port, RETRO_DEVICE_JOYPAD, 0, keys[i].id))
				m |= keys[i].pad;
		md.pressed[port] = (uint16_t)m;
	}
	md_blind = !(seen & 1);
	md_frame();
	if (!md_blind)
		show();
	for (unsigned at = 0; at < md_sounds; ) {
		size_t n = audio(md_sound[at], md_sounds - at);

		if (!n)
			break;
		at += (unsigned)n;
	}
	md_sounds = 0;
}

/* ---------------------------------------------------------------- states and memory */

size_t retro_serialize_size(void)
{
	return room ? sizeof(head_t) + offsetof(md_t, sram) + cart.sram_size : 0;
}
bool retro_serialize(void *to, size_t n)
{
	head_t h = { STATE_MAGIC, STATE_VERSION, (uint32_t)retro_serialize_size(), game };

	if (!room || n < h.size)
		return false;
	memcpy(to, &h, sizeof(h));
	memcpy((uint8_t *)to + sizeof(h), &md, h.size - sizeof(h));
	return true;
}
bool retro_unserialize(const void *from, size_t n)
{
	head_t h;

	if (!room || n < sizeof(h))
		return false;
	memcpy(&h, from, sizeof(h));
	if (h.magic != STATE_MAGIC || h.version != STATE_VERSION || h.game != game ||
	    h.size != retro_serialize_size() || n < h.size || !md_fits((const uint8_t *)from + sizeof(h)))
		return false;
	memcpy(&md, (const uint8_t *)from + sizeof(h), h.size - sizeof(h));
	cart.machine == GENESIS ? vdp_loaded() : vdp4_loaded();
	md_sounds = 0;
	return true;
}

void *retro_get_memory_data(unsigned id)
{
	switch (room ? id : ~0u) {
	case RETRO_MEMORY_SAVE_RAM: return cart.battery ? md.sram : NULL;
	case RETRO_MEMORY_SYSTEM_RAM: return cart.machine == GENESIS ? (void *)md.ram : (void *)md.zram;
	case RETRO_MEMORY_VIDEO_RAM: return md.vram;
	default: return NULL;
	}
}
size_t retro_get_memory_size(unsigned id)
{
	switch (room ? id : ~0u) {
	case RETRO_MEMORY_SAVE_RAM: return cart.battery ? cart.sram_size : 0;
	case RETRO_MEMORY_SYSTEM_RAM: return cart.machine == GENESIS ? sizeof(md.ram) : sizeof(md.zram);
	case RETRO_MEMORY_VIDEO_RAM: return cart.machine == GENESIS ? sizeof(md.vram) : 0x4000;
	default: return 0;
	}
}
