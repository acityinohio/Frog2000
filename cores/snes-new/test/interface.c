/* SPDX-License-Identifier: MIT
 *
 * test/interface.c: does the core keep the promises of libretro.h to the player, and are states and battery
 * memory safe?  It is a very small player itself.
 */
#include <stdio.h>
#include "../libretro.c"

static uint8_t file[0x10200], small[0x4000];
static int bad, checks;
static unsigned width, height, pictures, samples, polls, most = 0xffff;
static size_t pitch;
static uint16_t shown[SCREEN_ROWS * 512];
static int av = 3, format = -1;
static unsigned held[2];
static snes_t kept, after;

static void is(const char *what, long long got, long long want)
{
	checks++;
	if (got != want) {
		bad++;
		printf("  WRONG %s: %lld, should be %lld\n", what, got, want);
	}
}
static bool env(unsigned c, void *d)
{
	if (c == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT)
		format = *(const enum retro_pixel_format *)d;
	else if (c == RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE)
		*(int *)d = av;
	else
		return false;
	return true;
}
static void picture(const void *d, unsigned w, unsigned h, size_t p)
{
	width = w;
	height = h;
	pitch = p;
	pictures++;
	for (unsigned y = 0; y < h; y++)
		memcpy(shown + y * w, (const uint8_t *)d + y * p, w * 2);
}
static size_t sound(const int16_t *d, size_t n)
{
	(void)d;
	n = n > most ? most : n;
	samples += (unsigned)n;
	return n;
}
static void look(void) { polls++; }
static int16_t button(unsigned port, unsigned dev, unsigned i, unsigned id)
{
	return dev == RETRO_DEVICE_JOYPAD && !i && port < 2 && id < 16 ? (int16_t)(held[port] >> id & 1) : 0;
}

/* a cartridge: counts in 7E:0010, writes the number to colour 0, and to battery memory at 70:0000 */
static const uint8_t program[] = {
	0x78, 0x18, 0xfb,			/* SEI, CLC, XCE */
	0xe2, 0x30,				/* SEP #30 */
	0xa9, 0x0f, 0x8d, 0x00, 0x21,		/* 2100 = 0F */
	0xa9, 0x01, 0x8d, 0x00, 0x42,		/* 4200 = 01: read the controllers */
	0xe6, 0x10,				/* loop: INC 10 */
	0x9c, 0x21, 0x21,			/* 2121 = 0 */
	0xa5, 0x10, 0x8d, 0x22, 0x21,
	0x9c, 0x22, 0x21,
	0x8f, 0x00, 0x00, 0x70,			/* 70:0000 = the number */
	0x80, 0xed,				/* back to the loop */
};
static struct retro_game_info cartridge(unsigned kind, unsigned ram, unsigned country)
{
	static struct retro_game_info g;
	uint8_t *h = file + 0x7fc0;

	memset(file, 0xea, sizeof(file));
	memcpy(file, program, sizeof(program));
	memset(h, ' ', 21);
	h[0x15] = 0x20;
	h[0x16] = (uint8_t)kind;
	h[0x17] = 6;
	h[0x18] = (uint8_t)ram;
	h[0x19] = (uint8_t)country;
	h[0x3c] = 0;
	h[0x3d] = 0x80;
	memset(&g, 0, sizeof(g));
	g.data = file;
	g.size = 0x10000;
	return g;
}
static bool put(unsigned kind, unsigned ram, unsigned country)
{
	struct retro_game_info g = cartridge(kind, ram, country);

	return retro_load_game(&g);
}
static void run(unsigned n)
{
	while (n--)
		retro_run();
}

static void test_start(void)
{
	struct retro_system_info i;
	struct retro_system_av_info a;
	struct retro_game_info g;

	is("version", retro_api_version(), RETRO_API_VERSION);
	retro_get_system_info(&i);
	is("the file comes as memory", i.need_fullpath, 0);
	is("kinds of files", strcmp(i.valid_extensions, "sfc|smc"), 0);
	is("no size without a game", (long long)retro_serialize_size(), 0);
	is("no memory without a game", retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) != NULL, 0);
	is("no game", retro_load_game(NULL), 0);
	g = cartridge(0, 0, 1);
	g.data = small;
	g.size = sizeof(small);
	is("a file that is too small", retro_load_game(&g), 0);
	g.size = 0x900000;
	is("a file that is too large", retro_load_game(&g), 0);
	is("SA-1: refused", put(0x35, 5, 1), 0);
	is("Super FX: refused", put(0x15, 5, 1), 0);
	is("DSP: refused", put(0x03, 0, 1), 0);
	is("and then there is no game", (long long)retro_serialize_size(), 0);
	is("a clock is no reason", put(0x55, 5, 1), 1);
	is("565", format, RETRO_PIXEL_FORMAT_RGB565);
	retro_get_system_av_info(&a);
	is("pictures in 1,000 seconds, NTSC", (long long)(a.timing.fps * 1000), 60098);
	is("samples in a second", (long long)a.timing.sample_rate, 32000);
	is("the largest picture", a.geometry.max_width * 1000LL + a.geometry.max_height, 512478);
	put(0, 0, 2);
	retro_get_system_av_info(&a);
	is("pictures in 1,000 seconds, PAL", (long long)(a.timing.fps * 1000), 50006);	/* 50.00698 */
	is("region", retro_get_region(), RETRO_REGION_PAL);
	put(0, 0, 1);
	run(3);
	memset(file, 0, sizeof(file));		/* the player takes its copy back */
	samples = 0;
	run(3);
	is("the core has a copy of the file", sn.cpu.pc >= 0x800f && sn.cpu.pc < 0x8000 + sizeof(program), 1);
}

static void test_run(void)
{
	static const uint16_t bit[12] = { 0x8000, 0x4000, 0x2000, 0x1000, 0x0800, 0x0400, 0x0200, 0x0100, 0x80, 0x40, 0x20, 0x10 };
	unsigned n;

	put(0, 0, 1);
	run(2);
	pictures = samples = polls = 0;
	run(300);
	is("a picture each time", pictures, 300);
	is("the buttons are asked for each time", polls, 300);
	is("samples of 300 pictures", samples > 159700 && samples < 159780, 1);	/* 32,000 * 300 / 60.0985 = 159,738 */
	is("256 wide", width, 256);
	is("224 high", height, 224);
	is("bytes in a row", (long long)pitch, 512);
	most = 100;
	samples = 0;
	run(10);
	is("somebody who takes 100 samples at a time gets all", samples > 5200 && samples < 5450, 1);
	most = 0xffff;
	for (unsigned id = 0; id < 12; id++) {
		held[0] = 1u << id;
		run(2);
		is("button", sn.joy[0], bit[id]);
	}
	held[0] = 0;
	held[1] = 1;
	run(2);
	is("the second controller", sn.joy[0] * 0x10000LL + sn.joy[1], 0x8000);
	held[1] = 0;

	/* the forms of the picture */
	sn.reg[0x33] = 4;
	run(1);
	is("239 lines", width * 1000 + height, 256239);
	sn.reg[0x33] = 8;
	run(1);
	is("512 dots", width * 1000 + height, 512224);
	is("bytes in a row of 512", (long long)pitch, 1024);
	sn.reg[0x33] = 1;
	run(1);
	is("interlace", width * 1000 + height, 256448);
	sn.reg[0x33] = 13;
	run(1);
	is("all of them", width * 1000 + height, 512478);
	sn.reg[0x33] = 0;
	run(1);
	is("and back", width * 1000 + height, 256224);

	/* interlace in the upper half only: what is shown has all of this picture, nothing of the one before */
	for (unsigned odd = 0; odd < 2; odd++) {
		memset(snes_picture, 0xff, sizeof(snes_picture));
		snes_alone = 0;
		sn.field = (uint8_t)odd;
		sn.reg[0x33] = 1;
		sn.reg[0x00] = 15;
		sn.cgram[0] = 5;
		sn.cgram[1] = 0;
		snes_wide = 0;
		for (sn.v = 1; sn.v <= 224; sn.v++) {
			if (sn.v == 100)
				sn.reg[0x33] = 0;
			ppu_line();
		}
		show();
		n = 0;
		for (unsigned i = 0; i < 224 * 256; i++)
			n += shown[i] != shown[0] || shown[i] == 0xffff;
		is("interlace that ends within the picture: dots of the one before", n, 0);
	}
	put(0, 0, 1);

	/* colours: 0bbbbbgggggrrrrr with the brightness becomes rrrrrggggggbbbbb */
	for (unsigned y = 0; y < SCREEN_ROWS; y++) {
		snes_newest[y / 2] = (uint16_t)(y & ~1u);
		snes_picture[y][1] = 31;
		snes_picture[y][3] = 31 << 5;
		snes_picture[y][5] = 31 << 10;
		snes_picture[y][7] = 0x7fff;
		snes_bright[y] = 15;
	}
	snes_bright[2] = 7;
	snes_bright[4] = 0;
	snes_wide = 0;
	show();
	is("red", shown[0], 0xf800);
	is("green", shown[1], 0x07e0);
	is("blue", shown[2], 0x001f);
	is("white", shown[3], 0xffff);
	is("white at brightness 7, half", shown[256 + 3], 15 << 11 | 31 << 5 | 15);
	is("white at brightness 0", shown[512 + 3], 0);

	/* pictures that nobody sees: the machine must not notice */
	put(0x02, 3, 1);
	run(20);
	kept = sn;
	run(30);
	after = sn;
	sn = kept;
	apu_new();
	av = 2;
	pictures = polls = 0;
	n = samples;
	run(30);
	is("no picture when none is wanted", pictures, 0);
	is("but sound", samples - n > 15000, 1);
	is("and the buttons", polls, 30);
	is("and the same machine", memcmp(&after, &sn, sizeof(sn)), 0);
	av = 3;

	/* a DMA of eight times 32 KiB begins near the end of a picture that nobody sees: the lines of the next one that it
	 * goes over are there when somebody looks at that */
	put(0, 0, 1);
	sn.reg[0x00] = 15;
	av = 2;
	sn.v = 200;
	for (unsigned i = 0; i < 8; i++) {
		sn.dma[i].param = 8;			/* always the same byte, to 2134, where nothing happens */
		sn.dma[i].port = 0x34;
		sn.dma[i].count = 0x8000;
	}
	memset(snes_picture, 0xff, sizeof(snes_picture));
	memcpy(sn.wram, "\xa9\xff\x8d\x0b\x42\x80\xfe", 7);	/* LDA #FF, STA 420B, stop here */
	sn.cpu.pc = 0;
	run(1);
	is("the DMA ends within the next picture", sn.v > 20 && sn.v < 224, 1);
	av = 3;
	run(1);
	n = 0;
	for (unsigned y = 0; y < 224; y++)
		n += snes_picture[y * 2][0] == 0xffff;
	is("lines that are missing", n, 0);
}

static void test_battery(void)
{
	put(0x02, 0, 1);
	is("no memory: size", (long long)retro_get_memory_size(RETRO_MEMORY_SAVE_RAM), 0);
	is("no memory: place", retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) != NULL, 0);
	for (unsigned kind = 0; kind < 3; kind++)
		for (unsigned ram = 1; ram < 12; ram++) {
			put(kind, ram, 1);
			/* as measured with the present core, 40 headers: only the size counts, 128 KiB are the most */
			is("size of the battery memory", (long long)retro_get_memory_size(RETRO_MEMORY_SAVE_RAM), ram < 7 ? 1024L << ram : 131072);
		}
	put(0x02, 3, 1);
	is("a new one is empty", sn.sram[0] | sn.sram[8191], 0);
	((uint8_t *)retro_get_memory_data(RETRO_MEMORY_SAVE_RAM))[1] = 0x5a;	/* the player puts in what it saved */
	run(5);
	is("the game writes into it", sn.sram[0] != 0, 1);
	is("what was there stays", sn.sram[1], 0x5a);
	is("place", retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) == sn.sram, 1);
	sn.cpu.pc = 0x9000;
	sn.vram[7] = 1;
	retro_reset();
	is("reset: from the beginning", sn.cpu.pc, 0x8000);
	is("reset: the battery memory stays", sn.sram[1], 0x5a);
	is("reset: the picture memory stays", sn.vram[7], 1);
	is("reset: the picture is dark", sn.reg[0], 0x80);
	is("other memories", retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 131072 &&
	   retro_get_memory_size(RETRO_MEMORY_VIDEO_RAM) == 65536 && !retro_get_memory_size(RETRO_MEMORY_RTC), 1);
}

static uint8_t *state, *other, *later;
static void refused(const char *what, const uint8_t *s, size_t n)
{
	kept = sn;
	is(what, retro_unserialize(s, n), 0);
	is("and nothing has changed", memcmp(&kept, &sn, sizeof(sn)), 0);
}
static void test_states(void)
{
	size_t n;
	uint32_t seed = 1, taken = 0;
#define HURT(field, value) do { \
	__typeof__(sn.field) v_ = (__typeof__(sn.field))(value); \
	memcpy(other, state, n); \
	memcpy(other + sizeof(head_t) + offsetof(snes_t, field), &v_, sizeof(v_)); \
	refused("a state with a wrong " #field, other, n); \
} while (0)

	put(0x02, 1, 1);
	run(3);
	sn.cpu.pb = 0x80;			/* where 420D makes a difference */
	run(14);
	n = retro_serialize_size();
	is("size: the head, the block, 2 KiB of battery memory", (long long)n, (long long)(16 + offsetof(snes_t, sram) + 2048));
	state = malloc(n);
	other = malloc(n);
	later = malloc(n);
	is("too little room", retro_serialize(state, n - 1), 0);
	is("save", retro_serialize(state, n), 1);	/* the fast sound side is a little behind before that */
	kept = sn;
	is("save again", retro_serialize(other, n), 1);
	is("saving changes nothing", memcmp(&kept, &sn, sizeof(sn)) || memcmp(state, other, n), 0);
	run(40);
	after = sn;
	retro_serialize(later, n);
	run(3);
	is("load", retro_unserialize(state, n), 1);
	is("it is the same machine", memcmp(&kept, &sn, sizeof(sn)), 0);
	run(40);
	is("and 40 pictures later, too", memcmp(&after, &sn, sizeof(sn)), 0);
	retro_unserialize(state, n);
	for (int i = 0; i < 40; i++) {
		run(1);
		is("a state after each picture", retro_serialize(other, n), 1);
	}
	is("makes no difference to what comes", memcmp(later, other, n), 0);
	sn.memsel = 1;				/* the memory map must follow */
	snes_map();
	retro_unserialize(state, n);
	run(40);
	is("also after a time with a fast cartridge", memcmp(&after, &sn, sizeof(sn)), 0);
	memcpy(other, state, n);
	other[sizeof(head_t) + offsetof(snes_t, sram)] ^= 0xff;
	retro_unserialize(other, n);
	is("the battery memory belongs to the state", sn.sram[0], other[sizeof(head_t) + offsetof(snes_t, sram)]);

	refused("a state that is too short", state, n - 1);
	refused("nothing", state, 0);
	for (unsigned i = 0; i < 16; i++) {	/* what it is, version, size, game */
		memcpy(other, state, n);
		other[i] ^= 1;
		refused("a state with another head", other, n);
	}
	HURT(v, 313);
	HURT(h, -1);
	HURT(next, 1369);
	HURT(refresh, 5000);
	HURT(length, 3);
	HURT(field, 2);
	HURT(irq_h, 3000);
	HURT(joy_end, 1000000);
	HURT(math_left, 17);
	HURT(chip_waits, 1);			/* and the cartridge has no chip */
	HURT(wmadd, 0x20000);
	HURT(cg_addr, 0x200);
	HURT(oam_addr, 0x400);
	HURT(oam_reload, 0x200);
	HURT(mosaic_size, 17);
	HURT(apu.seen, sn.clock + 5000000);
	HURT(apu.rest, 0xffffffff);
	HURT(apu.cycle, 17);
	HURT(dsp.fir_at, 8);
	HURT(dsp.echo_at, 0x2000);
	HURT(dsp.echo_size, 0x2000);
	HURT(dsp.v[7].part, 4);
	HURT(dsp.v[7].at, 0x4000);
	HURT(dsp.v[7].start, 6);
	HURT(dsp.v[2].level, -1825);
	HURT(dsp.v[3].level, 0x800);
	put(0x02, 1, 2);
	refused("a state of another game", state, n);
	put(0x02, 1, 1);

	/* any damage that is not refused must be harmless: built with the compiler's checks */
	av = 2;
	for (unsigned i = 0; i < 4000; i++) {
		memcpy(other, state, n);
		for (unsigned k = 0; k < 4; k++) {
			seed = seed * 1103515245u + 12345u;
			unsigned at = (seed >> 8) % (offsetof(snes_t, apu.ram) + offsetof(snes_t, oam) - offsetof(snes_t, dsp));

			if (at >= offsetof(snes_t, apu.ram))	/* all but the memories */
				at += (unsigned)(offsetof(snes_t, dsp) - offsetof(snes_t, apu.ram));
			other[sizeof(head_t) + at] = (uint8_t)(seed >> 3);
		}
		if (retro_unserialize(other, n)) {
			taken++;
			if (taken % 16 == 0)
				run(1);
		}
	}
	av = 3;
	is("some damaged states can be loaded", taken > 100, 1);
	free(state);
	free(other);
}

int main(void)
{
	retro_set_environment(env);
	retro_set_video_refresh(picture);
	retro_set_audio_sample_batch(sound);
	retro_set_input_poll(look);
	retro_set_input_state(button);
	retro_init();
	test_start();
	test_run();
	test_battery();
	test_states();
	retro_unload_game();
	retro_unload_game();
	retro_deinit();
	printf("interface: %d checks, %d wrong\n", checks, bad);
	return bad != 0;
}
