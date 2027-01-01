/* SPDX-License-Identifier: MIT
 *
 * t_misc.c: CRC-32, ROM identity, core options, time, backlight, debug
 * markers and the host frame-buffer stand-in (PPM frames).
 */
#define _GNU_SOURCE
#include "ftest.h"
#include "frog_ab.h"
#include "frog_coreopts.h"
#include "frog_fb.h"
#include "frog_hw.h"
#include "frog_screen.h"
#include "frog_test_hooks.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* bit-at-a-time reference CRC-32 */
static uint32_t ref_crc(const uint8_t *p, size_t n)
{
	uint32_t c = 0xffffffffu;
	size_t i;
	int k;

	for (i = 0; i < n; i++) {
		c ^= p[i];
		for (k = 0; k < 8; k++)
			c = (c & 1) ? (c >> 1) ^ 0xedb88320u : c >> 1;
	}
	return ~c;
}

void t_crc32(void)
{
	static uint8_t buf[4099];
	uint32_t seed = 7, c;
	size_t i, off, split;

	CHECK_EQ(frog_crc32(0, "123456789", 9), 0xcbf43926u);
	CHECK_EQ(frog_crc32(0, "", 0), 0);
	for (i = 0; i < sizeof(buf); i++)
		buf[i] = (uint8_t)fx_rand(&seed);
	for (off = 0; off < 4; off++)
		for (i = 0; i < 70; i++)
			CHECK_EQ(frog_crc32(0, buf + off, i), ref_crc(buf + off, i));
	CHECK_EQ(frog_crc32(0, buf, sizeof(buf)), ref_crc(buf, sizeof(buf)));
	for (split = 0; split < sizeof(buf); split += 511) {
		c = frog_crc32(0, buf, split);
		c = frog_crc32(c, buf + split, sizeof(buf) - split);
		CHECK_EQ(c, ref_crc(buf, sizeof(buf)));
	}
}

void t_rom_identity(void)
{
	static const size_t sizes[] = { 0, 1, 1000, 65536, 65537, 100000, 131072, 131073, 300000 };
	const char *dir = fx_tmpdir("romid");
	uint8_t *rom = malloc(300000);
	uint32_t seed = 99, sz, crc, fsz, fcrc, want;
	char path[1024];
	size_t i, k;

	if (!rom) {
		CHECK(rom != NULL);
		return;
	}
	for (i = 0; i < 300000; i++)
		rom[i] = (uint8_t)fx_rand(&seed);
	snprintf(path, sizeof(path), "%s/rom.bin", dir);
	for (k = 0; k < sizeof(sizes) / sizeof(sizes[0]); k++) {
		size_t n = sizes[k];

		frog_rom_identity(rom, n, &sz, &crc);
		CHECK_EQ(sz, n);
		if (n <= 131072) {
			want = frog_crc32(0, rom, n); /* first and last 64 KiB cover it all */
		} else {
			want = frog_crc32(0, rom, 65536);
			want = frog_crc32(want, rom + n - 65536, 65536);
		}
		CHECK_EQ(crc, want);
		CHECK_EQ(fx_write(path, rom, n), 0);
		CHECK_EQ(frog_rom_identity_file(path, &fsz, &fcrc), 0);
		CHECK_EQ(fsz, n);
		CHECK_EQ(fcrc, crc);
	}
	CHECK_EQ(frog_rom_identity_file("/nonexistent/x.rom", &fsz, &fcrc), -ENOENT);
	free(rom);
}

void t_coreopts(void)
{
	const frog_coreopt_t *o;
	int n = 0;

	CHECK_STR(frog_core_option("gambatte", "gambatte_gb_colorization"), "disabled");
	CHECK_STR(frog_core_option("gambatte", "gambatte_gbc_color_correction"), "GBC only");
	CHECK_STR(frog_core_option("gambatte", "gambatte_gb_bootloader"), "disabled");
	CHECK_STR(frog_core_option("quicknes", "quicknes_use_overscan_h"), "enabled");
	CHECK_STR(frog_core_option("quicknes", "quicknes_use_overscan_v"), "disabled");
	CHECK_STR(frog_core_option("picodrive", "picodrive_sound_rate"), "32000");
	CHECK_STR(frog_core_option("picodrive", "picodrive_input1"), "3 button pad");
	CHECK_STR(frog_core_option("picodrive", "picodrive_smsfm"), "off");
	CHECK_STR(frog_core_option("picodrive", "picodrive_ggghost"), "off");
	CHECK_STR(frog_core_option("pce_fast", "pce_fast_initial_scanline"), "3");
	CHECK_STR(frog_core_option("pce_fast", "pce_fast_last_scanline"), "242");
	CHECK_STR(frog_core_option("pce_fast", "pce_fast_turbo_toggling"), "disabled");
	CHECK_STR(frog_core_option("gpsp_multicore", "gpsp_drc"), "enabled");
	CHECK_STR(frog_core_option("gpsp_multicore", "gpsp_save_method"), "libretro");
	CHECK(frog_core_option("snes", "snes_region") == NULL);
	CHECK(frog_core_option("genesis", "picodrive_sound_rate") == NULL);
	CHECK(frog_core_option("gambatte", "nope") == NULL);
	CHECK(frog_core_option(NULL, "x") == NULL);
	for (o = frog_coreopts; o->core; o++) {
		CHECK(o->key != NULL && o->value != NULL);
		CHECK(strcmp(o->core, "snes") != 0 && strcmp(o->core, "genesis") != 0);
		n++;
	}
	CHECK(n >= 16);
}

void t_hw(void)
{
	uint64_t t0 = frog_now_us(), t1;
	char buf[256];
	size_t len = 0;
	const char *mark = getenv("FROG_HOST_MARK_FILE");

	frog_sleep_until_us(t0 + 20000);
	t1 = frog_now_us();
	CHECK(t1 >= t0 + 20000);
	CHECK(t1 < t0 + 2000000);
	frog_sleep_until_us(t0); /* in the past: returns at once */
	CHECK(frog_now_us() - t1 < 1000000);
	CHECK_EQ(frog_host_backlight_state(), -1);
	frog_backlight(1);
	CHECK_EQ(frog_host_backlight_state(), 1);
	frog_backlight(0);
	CHECK_EQ(frog_host_backlight_state(), 0);
	CHECK_EQ(frog_debug_enabled(), 1);
	frog_mark("hello %d", 42);
	CHECK(mark != NULL);
	if (mark) {
		CHECK_EQ(fx_read(mark, buf, sizeof(buf) - 1, &len), 0);
		buf[len] = 0;
		CHECK(strstr(buf, "frog2000: hello 42\n") != NULL);
	}
}

static int read_ppm(const char *path, uint8_t *rgb)
{
	static uint8_t file[320 * 240 * 3 + 64];
	size_t len = 0;
	const char *head = "P6\n320 240\n255\n";

	if (fx_read(path, file, sizeof(file), &len) != 0)
		return -1;
	if (len != strlen(head) + 320 * 240 * 3 || memcmp(file, head, strlen(head)) != 0)
		return -1;
	memcpy(rgb, file + strlen(head), 320 * 240 * 3);
	return 0;
}

void t_fb_host(void)
{
	static uint16_t frame[320 * 240];
	static uint8_t rgb[320 * 240 * 3];
	const char *dir = fx_tmpdir("fb");
	char path[1024];
	int i;

	setenv("FROG_HOST_FB_DIR", dir, 1);
	CHECK_EQ(frog_fb_present(frame), -EBADF); /* not open */
	CHECK_EQ(frog_fb_open(), 0);
	for (i = 0; i < 320 * 240; i++)
		frame[i] = (uint16_t)(i < 320 * 120 ? 0xf800 : 0x07e0);
	frame[0] = 0xffff;
	frame[1] = 0x001f;
	CHECK_EQ(frog_fb_present(frame), 0);
	snprintf(path, sizeof(path), "%s/frame-0000.ppm", dir);
	CHECK_EQ(read_ppm(path, rgb), 0);
	CHECK(rgb[0] == 255 && rgb[1] == 255 && rgb[2] == 255);
	CHECK(rgb[3] == 0 && rgb[4] == 0 && rgb[5] == 255);
	CHECK(rgb[6] == 255 && rgb[7] == 0 && rgb[8] == 0);
	CHECK(rgb[(320 * 200) * 3] == 0 && rgb[(320 * 200) * 3 + 1] == 255);

	/* present_rows: only rows 10..11 change in the shadow */
	for (i = 0; i < 320 * 240; i++)
		frame[i] = 0x001f;
	CHECK_EQ(frog_fb_present_rows(frame, 10, 2), 0);
	snprintf(path, sizeof(path), "%s/frame-0001.ppm", dir);
	CHECK_EQ(read_ppm(path, rgb), 0);
	CHECK(rgb[(320 * 10) * 3 + 2] == 255 && rgb[(320 * 10) * 3] == 0);
	CHECK(rgb[(320 * 11 + 319) * 3 + 2] == 255);
	CHECK(rgb[(320 * 12) * 3] == 255);  /* row 12: still red */
	CHECK(rgb[(320 * 9) * 3] == 255);   /* row 9: still red */
	/* clipped and empty row ranges */
	CHECK_EQ(frog_fb_present_rows(frame, 238, 10), 0);
	CHECK_EQ(frog_fb_present_rows(frame, 300, 5), 0); /* nothing to do */
	/* an existing frame file is skipped, never overwritten */
	snprintf(path, sizeof(path), "%s/frame-0003.ppm", dir);
	CHECK_EQ(fx_write(path, "keep", 4), 0);
	CHECK_EQ(frog_fb_present(frame), 0);
	CHECK_EQ(fx_size(path), 4);
	snprintf(path, sizeof(path), "%s/frame-0004.ppm", dir);
	CHECK(fx_exists(path));
	frog_fb_close();
	CHECK_EQ(frog_fb_present(frame), -EBADF);
	unsetenv("FROG_HOST_FB_DIR");
	CHECK_EQ(frog_fb_open(), 0);
	CHECK_EQ(frog_fb_present(frame), 0); /* no directory: nothing written */
	frog_fb_close();
}

/* Screen modes (docs/design.md 6.11): v_total per game rate; Smooth
 * only for 58-62 Hz games (a 50 Hz
 * game would get a blanking the picker never showed). */
void t_screen_vtotal(void)
{
	CHECK_EQ(frog_screen_vtotal(FROG_SCREEN_STOCK, 50.0), 304);
	CHECK_EQ(frog_screen_vtotal(FROG_SCREEN_STOCK, 60.0), 304);
	/* NES/SNES 60.0988, GB/GBA 59.7275, MD NTSC 59.92 */
	CHECK_EQ(frog_screen_vtotal(FROG_SCREEN_SMOOTH, 60.0988), 337);
	CHECK_EQ(frog_screen_vtotal(FROG_SCREEN_SMOOTH, 59.7275), 339);
	CHECK(frog_screen_vtotal(FROG_SCREEN_SMOOTH, 59.92) > 0);
	/* PAL games and nonsense rates: Stock */
	CHECK_EQ(frog_screen_vtotal(FROG_SCREEN_SMOOTH, 50.0), 0);
	CHECK_EQ(frog_screen_vtotal(FROG_SCREEN_SMOOTH, 50.007), 0);
	CHECK_EQ(frog_screen_vtotal(FROG_SCREEN_SMOOTH, 57.9), 0);
	CHECK_EQ(frog_screen_vtotal(FROG_SCREEN_SMOOTH, 62.1), 0);
	CHECK_EQ(frog_screen_vtotal(FROG_SCREEN_SMOOTH, 0.0), 0);
	CHECK_EQ(frog_screen_vtotal(-1, 60.0), 0);
}
