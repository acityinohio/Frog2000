/* SPDX-License-Identifier: MIT
 *
 * smoke.c: links the DEVICE libfrog.a (no FROG_HOST) and libhcge.a.
 *   smoke DIR        pure parts under qemu-user: CRC, names, draw, image,
 *                    A/B (the async writer's CLONE_VM clone is refused by
 *                    qemu-user, so the device build falls back to a
 *                    synchronous write, as designed), core options; and
 *                    frog_fb_open(), which fails cleanly without /dev/fb0.
 *   smoke DIR hw     also the MMIO paths (keypad, ADC, backlight): device only.
 * Built twice by gates.sh: static PIE with the full device recipe (checked
 * by audit.sh, contains every device code path) and -static -no-pie to run
 * under qemu-mipsel.
 */
#define _GNU_SOURCE
#include "frog_ab.h"
#include "frog_batt.h"
#include "frog_coreopts.h"
#include "frog_draw.h"
#include "frog_fb.h"
#include "frog_hw.h"
#include "frog_image.h"
#include "frog_pad.h"
#include "frog_sys.h"
#include "frog_zip.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"
#pragma GCC diagnostic pop

static int fails;

#define OK(c)                                                              \
	do {                                                               \
		if (!(c)) {                                                \
			fails++;                                           \
			printf("smoke FAIL line %d: %s\n", __LINE__, #c);  \
		}                                                          \
	} while (0)

struct mem {
	unsigned char p[65536];
	size_t n;
};

static void put(void *ctx, void *data, int size)
{
	struct mem *m = ctx;

	if (size > 0 && m->n + (size_t)size <= sizeof(m->p)) {
		memcpy(m->p + m->n, data, (size_t)size);
		m->n += (size_t)size;
	}
}

int main(int argc, char **argv)
{
	static uint16_t px[320 * 240], art[64 * 64];
	static uint8_t rgb[32 * 16 * 3], buf[4096];
	static struct mem png;
	frog_canvas_t c = { px, 320, 240, 320 };
	frog_ab_id_t id;
	char path[600], name[128];
	size_t len, i;
	uint64_t seq;
	int r, n, fd;

	if (argc < 2) {
		fprintf(stderr, "usage: smoke DIR [hw]\n");
		return 2;
	}
	OK(frog_crc32(0, "123456789", 9) == 0xcbf43926u);
	OK(frog_sys_from_dirname("Gameboy Advance") == FROG_SYS_GBA);
	OK(frog_sys_from_dirname("Sega Genesis") == FROG_SYS_GENESIS);
	frog_display_name("Legend of Zelda, The - Link's Awakening DX (USA).zip", name, sizeof(name));
	OK(strcmp(name, "The Legend of Zelda - Link's Awakening DX") == 0);
	OK(frog_natcmp("Game 2", "Game 10") < 0);
	OK(strcmp(frog_core_option("gambatte", "gambatte_gb_colorization"), "disabled") == 0);

	/* draw */
	frog_fill(&c, 0, 0, 320, 240, FROG_C_BG);
	OK(frog_text(&c, -4, -4, "Frog2000 \xe2\x96\x88", FROG_C_TEXT, FROG_FONT_12x24) == 10 * 12);
	for (n = 0, i = 0; i < 320 * 240; i++)
		n += px[i] == FROG_C_TEXT;
	OK(n > 12 * 24);
	{
		frog_batt_t b;

		memset(&b, 0, sizeof(b));
		b.level = FROG_BATT_OK;
		b.bars = 4;
		frog_fill(&c, 0, 0, 320, 240, 0);
		frog_battery_icon(&c, 300, 0, &b, 0);
		for (n = 0, i = 0; i < 320 * 240; i++)
			n += px[i] == FROG_C_ACCENT;
		OK(n == 4 * 18);
	}

	/* image */
	for (i = 0; i < sizeof(rgb); i += 3) {
		rgb[i] = 255;
		rgb[i + 1] = 0;
		rgb[i + 2] = 0;
	}
	OK(stbi_write_png_to_func(put, &png, 32, 16, 3, rgb, 32 * 3) != 0);
	snprintf(path, sizeof(path), "%s/smoke.png", argv[1]);
	/* no fopen(): uClibc-ng here lacks the "e" mode (no O_CLOEXEC) */
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	OK(fd >= 0);
	if (fd >= 0) {
		OK(write(fd, png.p, png.n) == (ssize_t)png.n);
		close(fd);
	}
	OK(frog_image_load_fit(path, art, 64, 64, 0) == 0);
	OK(art[0] == 0 && art[32 * 64] == FROG_RGB565(255, 0, 0));

	/* A/B, sync and "async" */
	memset(&id, 0, sizeof(id));
	id.kind = FROG_AB_KIND_SRAM;
	strcpy(id.core, "smoke");
	snprintf(path, sizeof(path), "%s/save/smoke.sav", argv[1]);
	for (i = 0; i < sizeof(buf); i++)
		buf[i] = (uint8_t)(i * 7);
	OK(frog_ab_write(path, &id, buf, 1000, 2000) == 0);
	OK(frog_ab_async_init(2000) == 0);
	buf[0] = 42;
	OK(frog_ab_write_async(path, &id, buf, 1500, 2000) == 0);
	OK(frog_ab_wait() == 0);
	memset(buf, 0, sizeof(buf));
	OK(frog_ab_read(path, &id, buf, sizeof(buf), &len, &seq) == 0);
	OK(len == 1500 && seq == 2 && buf[0] == 42 && buf[1] == 7);
	{
		uint32_t usize;

		OK(frog_zip_find(path, frog_systems[0].zip_exts, name, sizeof(name), &usize) < 0);
	}

	/* fb: no /dev/fb0 under qemu-user -> a clean error */
	r = frog_fb_open();
	printf("smoke: frog_fb_open() = %d\n", r);
	if (r == 0) { /* device only: shows the battery icon frame */
		OK(frog_fb_present(px) == 0);
		OK(frog_fb_present_rows(px, 0, 16) == 0);
		frog_fb_close();
	}

	if (argc > 2 && strcmp(argv[2], "hw") == 0) {
		frog_batt_t b;
		uint64_t t0 = frog_now_us();

		frog_backlight(1);
		frog_pad_open();
		printf("smoke: pad=0x%03x\n", (unsigned)frog_pad_scan());
		frog_batt_init(&b, 0);
		frog_batt_tick(&b, t0);
		printf("smoke: batt raw=%d percent=%d level=%d acked=%u unacked=%u\n", b.raw_last,
		       b.percent, (int)b.level, (unsigned)b.n_acked, (unsigned)b.n_unacked);
	}
	printf("smoke: %s\n", fails ? "FAIL" : "ok");
	return fails ? 1 : 0;
}
