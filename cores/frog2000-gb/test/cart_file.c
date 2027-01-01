/* SPDX-License-Identifier: MIT
 *
 * test/cart_file.c: the clock of a cartridge on its way through libretro.c: into the eight bytes of the save file, out
 * of them, into a state, and both in the order in which the player does it.  cart.c alone is tested in test/cart.c.
 *
 *   gcc -std=gnu11 -O1 -I. -I$LRINC -o /tmp/t test/cart_file.c libretro.c machine.c cart.c lcd.c lcd_rgb.c sound.c
 *   /tmp/t
 *
 * LRINC: the folder with libretro.h (build/in/deps/libretro-common/include).  It returns 1 if something is wrong.
 */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "libretro.h"
#include "../gb.h"

static time_t host;				/* what the clock of the player shows */
time_t time(time_t *t)
{
	if (t)
		*t = host;
	return host;
}

static bool environment(unsigned what, void *data) { (void)data; return what == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT; }
static void video(const void *d, unsigned w, unsigned h, size_t n) { (void)d; (void)w; (void)h; (void)n; }
static size_t audio(const int16_t *d, size_t n) { (void)d; return n; }
static void poll(void) { }
static int16_t pressed(unsigned a, unsigned b, unsigned c, unsigned d) { (void)a; (void)b; (void)c; (void)d; return 0; }

static uint8_t file[0x8000], state[0x40000];
static const struct retro_game_info game = { NULL, file, sizeof(file), NULL };
static unsigned looks, wrong;

static void is(int line, const char *what, long got, long want)
{
	looks++;
	if (got != want)
		wrong++, printf("line %d: %s is %ld, not %ld\n", line, what, got, want);
}
#define IS(got, want) is(__LINE__, #got, (long)(got), (long)(want))

static long clock_now(void)			/* seconds.  The program of the cartridge never latches: now is then */
{
	long s = 0;

	cart_write(0, 10), cart_write(0x6000, 0), cart_write(0x6000, 1);
	for (unsigned r = 12; r-- > 8; ) {
		cart_write(0x4000, (uint8_t)r);
		s = s * (r == 11 ? 1 : r == 10 ? 24 : 60) + cart_read(0xa000);
	}
	return s;
}
static void set_hours(uint8_t h) { cart_write(0, 10), cart_write(0x4000, 10), cart_write(0xa000, h); }
static void write_ram(uint8_t v) { cart_write(0, 10), cart_write(0x4000, 0), cart_write(0xa000, v); }
static int64_t base(void)
{
	int64_t b = 0;

	for (unsigned i = 8; i--; )
		b = (int64_t)((uint64_t)b << 8 | ((const uint8_t *)retro_get_memory_data(RETRO_MEMORY_RTC))[i]);
	return b;
}
static void put_base(int64_t b)			/* as the player does when it has read a save file */
{
	for (unsigned i = 0; i < 8; i++)
		((uint8_t *)retro_get_memory_data(RETRO_MEMORY_RTC))[i] = (uint8_t)((uint64_t)b >> 8 * i);
}
static void power_on(time_t now)
{
	host = now;
	retro_unload_game();
	IS(retro_load_game(&game), 1);
}

int main(void)
{
	enum { HOUR = 3600 };

	file[0x100] = 0x18, file[0x101] = 0xfe;		/* jr to itself */
	file[0x147] = 0x10, file[0x149] = 3;		/* MBC3, clock, 32 KiB */
	retro_set_environment(environment), retro_set_video_refresh(video), retro_set_audio_sample_batch(audio);
	retro_set_input_poll(poll), retro_set_input_state(pressed), retro_init();

	power_on(300), retro_run();			/* the console was switched on five minutes ago */
	IS(retro_get_memory_size(RETRO_MEMORY_RTC), 8), IS(retro_get_memory_size(RETRO_MEMORY_SAVE_RAM), 0x8000);
	IS(clock_now(), 0), IS(base(), 0);
	set_hours(5), retro_run();
	IS(clock_now(), 5 * HOUR), IS(base(), -5 * HOUR);
	for (unsigned i = 0; i < 600; i++)		/* ten seconds: the file only changes with the battery memory */
		retro_run();
	IS(clock_now(), 5 * HOUR + 10), IS(base(), -5 * HOUR);
	write_ram(7), retro_run();
	IS(base(), -5 * HOUR - 10);
	IS(retro_serialize_size() <= sizeof(state) && retro_serialize(state, sizeof(state)), 1);

	power_on(20), put_base(-3 * HOUR), retro_run();	/* a save file */
	IS(clock_now(), 3 * HOUR);
	/* a state brings its own clock, and the file gets it */
	IS(retro_unserialize(state, sizeof(state)), 1), retro_run();
	IS(clock_now(), 5 * HOUR + 10), IS(base(), -5 * HOUR - 10);
	retro_reset(), retro_run();
	IS(clock_now(), 5 * HOUR + 10);

	/* a save file, and a state before the first picture: the state counts */
	power_on(20), put_base(-3 * HOUR);
	IS(retro_unserialize(state, sizeof(state)), 1), retro_run();
	IS(clock_now(), 5 * HOUR + 10), IS(base(), -5 * HOUR - 10);

	printf("cart_file: %u looks, %u wrong\n", looks, wrong);
	return wrong != 0;
}
