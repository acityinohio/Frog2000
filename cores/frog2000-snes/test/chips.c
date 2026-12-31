/* SPDX-License-Identifier: MIT
 *
 * test/chips.c: does the machine keep to what chip.h promises to a chip?  With the chip of test/chip.c, and with
 * -DNAMES: does each cartridge get the chip that its header names?
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../chip.h"
static int bad, checks;
static void is(const char *what, long got, long want)
{
	checks++;
	if (got != want) {
		bad++;
		printf("  WRONG %s: %ld (%lx), should be %ld (%lx)\n", what, got, got, want, want);
	}
}
static uint8_t file[0x40000 + 512];
static void header(unsigned kind, unsigned more)
{
	uint8_t *h = file + 0x7fc0;

	for (unsigned i = 0; i < 0x40000; i++)
		file[i] = 0xea;
	for (unsigned i = 0; i < 8; i++)
		file[i * 0x8000 + 0x100] = (uint8_t)i;
	memset(h - 16, 0, 16);
	h[-1] = (uint8_t)more;
	memset(h, ' ', 21);
	h[0x15] = 0x20;
	h[0x16] = (uint8_t)kind;
	h[0x17] = 8;
	h[0x18] = 0;
	h[0x19] = 1;
	h[0x20] = 0x34;			/* the vector of the chip: 9234 */
	h[0x21] = 0x92;
	h[0x2e] = 0x00;			/* that of the cartridge: 9000 */
	h[0x2f] = 0x90;
	h[0x3c] = 0;
	h[0x3d] = 0x80;
}

#ifdef NAMES
snes_t sn;
static int yes(void) { return 1; }
#define CHIP(N) const chip_t chip_##N = { .name = #N, .begin = yes };
CHIP(dsp1) CHIP(fx) CHIP(obc1) CHIP(sa1) CHIP(sdd1) CHIP(srtc) CHIP(spc7110) CHIP(cx4)
int main(void)
{
	static const struct { unsigned kind, more; const char *name; } which[] = {
		{ 0x03, 0, "dsp1" }, { 0x05, 0, "dsp1" }, { 0x13, 0, "fx" }, { 0x15, 0, "fx" }, { 0x1a, 0, "fx" }, { 0x25, 0, "obc1" },
		{ 0x32, 0, "sa1" }, { 0x34, 0, "sa1" }, { 0x35, 0, "sa1" }, { 0x43, 0, "sdd1" }, { 0x45, 0, "sdd1" }, { 0x55, 0, "srtc" },
		{ 0xf5, 0, "spc7110" }, { 0xf9, 0, "spc7110" }, { 0xf3, 0x10, "cx4" }, { 0xf6, 1, "none" }, { 0xe3, 0, "none" },
		{ 0x00, 0, "none" }, { 0x02, 0, "none" },
	};

	for (unsigned i = 0; i < sizeof(which) / sizeof(*which); i++) {
		header(which[i].kind, which[i].more);
		is("a cartridge that can run", cart_load(file, 0x40000) == NULL, 1);
		if (strcmp(chip ? chip->name : "none", which[i].name))
			printf("%02x: ", which[i].kind);
		is(which[i].name, strcmp(chip ? chip->name : "none", which[i].name), 0);
		is("cart.chip says whether there is one", !!cart.chip, which[i].kind > 2);
	}
	printf("names of the chips: %d checks, %d wrong\n", checks, bad);
	return bad != 0;
}
#else
#include "../machine.c"
#include "../libretro.c"

extern unsigned chip_test_runs, chip_test_loaded, chip_test_wrong;
extern int chip_test_cannot;
#define AT (((uint32_t *)(void *)sn.chip)[0])		/* the beginning of its state */
#define ENDS (((uint32_t *)(void *)sn.chip)[1])
static snes_t kept, after_;

static bool only_the_format(unsigned c, void *d) { (void)d; return c == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT; }
static void no_picture(const void *d, unsigned w, unsigned h, size_t p) { (void)d; (void)w; (void)h; (void)p; }
static size_t no_sound(const int16_t *d, size_t n) { (void)d; return n; }
static void no_look(void) { }
static int16_t no_button(unsigned a, unsigned b, unsigned c, unsigned d) { (void)a; (void)b; (void)c; (void)d; return 0; }
static bool load(void)
{
	struct retro_game_info g = { .data = file, .size = 0x40000 };

	return retro_load_game(&g);
}
static void begin(void)
{
	header(0x35, 0);
	load();
	bus_write(0x4200, 0);
}
static void w16(uint32_t a, unsigned v)
{
	bus_write(a, (uint8_t)v);
	bus_write(a + 1, (uint8_t)(v >> 8));
}

static void test_bus(void)
{
	begin();
	is("the chip says how much memory", (long)retro_get_memory_size(RETRO_MEMORY_SAVE_RAM), 8192);
	is("the clock of the chip", (long)retro_get_memory_size(RETRO_MEMORY_RTC), chip->clock_size);
	is("where it is", (uint8_t *)retro_get_memory_data(RETRO_MEMORY_RTC) == sn.chip + chip->clock_at, 1);
	bus_write(0x006812, 0x5a);
	is("what was written", bus_read(0x806812), 0x5a);
	is("at another place nothing", bus_read(0x006813), 0);
	sn.wram[0] = 0xc3;
	bus_read(0x7e0000);
	is("nobody answers: the last byte", bus_read(0x007400), 0xc3);
	bus_write(0x046123, 0x21);
	is("the memory of the cartridge", sn.sram[0x123], 0x21);
	bus_write(0x056124, 0x21);
	is("the chip writes there", sn.sram[0x124], 0x21 ^ 0x55);
	is("and it is read without the chip", bus_read(0x856124), 0x21 ^ 0x55);
	is("banks 40-7D: the program as usual", bus_read(0x418100), 1);
	bus_write(0x6003, 32);
	bus_write(0x6005, 0);
	bus_read(0x418100);
	is("and then the chip", sn.mdr, sn.chip[12]);			/* the number */
}
static void test_map_changes(void)
{
	begin();
	is("the program at 08", bus_read(0x088100), 2);
	bus_write(0x6004, 5);
	is("another one", bus_read(0x088100), 5);
	is("in the upper banks, too", bus_read(0x888100), 5);
	is("elsewhere nothing changes", bus_read(0x098100), 1);
	for (unsigned how = 0; how < 128; how += 64) {
		bus_write(0x046000, 0x77);
		bus_write(0x6003, how | 8);
		sn.wram[1] = 0x99;
		is("WRAM is always there", bus_read(0x7e0001), 0x99);
		bus_read(0x006800);
		is("the chip has the memory", bus_read(0x046000), 0);
		bus_write(0x046000, 0x88);
		bus_write(0x6003, how | 24);
		is("and the program", rd_page[0x088000 >> 13] == NULL && rd_page[0x888000 >> 13] == NULL, 1);
		is("which it gives itself", bus_read(0x088100), 5);
		bus_write(0x6003, how);
		is("the memory is back", bus_read(0x046000), 0x77);
		is("the program, too", rd_page[0x088000 >> 13] != NULL, 1);
	}
	bus_write(0x6004, 6);			/* the ready maps know the old one */
	bus_write(0x6003, 64);
	is("a ready map that was void", bus_read(0x088100), 6);
	bus_write(0x6003, 64 + 8);
	bus_write(0x6004, 5);
	bus_write(0x6003, 64);
	is("another one that was void", bus_read(0x088100), 5);
	bus_write(0x6003, 64 + 8);
	bus_write(0x420d, 1);
	bus_write(0x6003, 64);
	{
		uint32_t was = sn.clock;

		bus_read(0x888100);
		is("a ready map and the fast program", (long)(sn.clock - was) % 40, 6);
	}
	bus_write(0x6003, 32);
	is("40-41", rd_page[0x400000 >> 13] == NULL && rd_page[0x41ffff >> 13] == NULL && rd_page[0x420000 >> 13] != NULL, 1);
	is("the ROM repeats", cart_rom(0x40000 + 0x8100) == cart_rom(0x8100) && cart_rom(0x8100)[0] == 1, 1);
}
static void test_time(void)
{
	long late = 0, early = 0, seen = 0;

	begin();
	for (unsigned i = 0; i < 400; i++) {		/* also over ends of lines, pictures and the pause for the memory */
		bus_write(0x6001, (uint8_t)(i * 7));
		uint8_t was = sn.sram[1];
		uint32_t ends = ENDS;

		while (sn.sram[1] == was && sn.clock - ends + 100000 < 100200)
			cycle(6);
		early += (int32_t)(sn.clock - ends) < 0;
		late += (int32_t)(sn.clock - ends) >= 6 + 40;	/* the pause can lie between */
		seen += (int32_t)(sn.clock - ends) < 6;
	}
	is("run() too early", early, 0);
	is("run() too late", late, 0);
	is("in the very cycle", seen > 380, 1);
	is("run() before the moment, or although it waits no more", chip_test_wrong, 0);
	late = 0;
	for (unsigned i = 0; i < 3000; i++) {		/* the very clock, wherever in a line that is, and where it ends */
		unsigned runs = chip_test_runs;

		snes_chip_at(sn.clock + 7);
		pass(7);
		late += chip_test_runs != runs + 1;
	}
	is("not at the very clock", late, 0);
	bus_write(0x6001, 1);
	seen = chip_test_runs;
	for (unsigned i = 0; i < 100; i++)
		cycle(6);
	is("run() comes once", chip_test_runs - seen, 1);
	snes_chip_at(sn.clock - 5);
	uint8_t was = sn.sram[1];
	bus_write(0x6001, 0);
	is("a moment that is over comes at once", (cycle(6), cycle(6), sn.sram[1] - was), 1);
	bus_write(0x6001, 1);
	snes_chip_never();
	was = sn.sram[1];
	for (unsigned i = 0; i < 40; i++)
		cycle(6);
	is("never", sn.sram[1] - was, 0);
	retro_run();
	is("at the end of a picture the chip is as far as the machine", (long)(sn.clock - AT) < 12, 1);
	snes_chip_at(sn.clock + 500);
	retro_reset();
	is("a reset forgets the moment", sn.chip_waits, 0);
	is("the chip knows that it was a reset", sn.chip[12] | sn.chip[13] << 8, 0x1234);
	snes_power();
	is("and that it was not", sn.chip[12] | sn.chip[13] << 8, 0x4321);
}
static void test_interrupt(void)
{
	for (unsigned own = 0; own < 2; own++) {
		begin();
		sn.cpu.p = 0x30;
		sn.cpu.e = 0;
		sn.cpu.pc = 0x8200;			/* NOP */
		bus_write(0x6003, (uint8_t)(1 + 2 * own));
		bus_write(0x6001, 3);
		for (unsigned i = 0; i < 40 && sn.cpu.pc < 0x9000; i++)
			step();
		is("the interrupt of the chip", sn.cpu.pc & 0xff00, own ? 0x9200 : 0x9000);
		is("4211 does not know it", bus_read(0x4211) & 0x80, 0);
		is("it stays", sn.chip_irq, 1);
		bus_read(0x6002);
		is("until the chip takes it back", sn.chip_irq, 0);
		sn.cpu.p |= 4;
		sn.cpu.waiting = 1;
		sn.chip_irq = 1;
		step();
		step();
		is("it ends WAI, also when it is not allowed", sn.cpu.waiting, 0);
	}
}
static void clock6(void)			/* DMA and HDMA come between two instructions */
{
	if (bus_wanted())
		others(6);
	cycle(6);
}
static void test_copies(void)
{
	long wrong = 0;
	uint32_t bytes;

	begin();
	bus_write(0x2100, 0x80);
	bus_write(0x2115, 0x80);
	bus_write(0x6003, 4);				/* other bytes: each number times 7, and the channel */
	for (unsigned k = 0; k < 2; k++) {		/* channel 1, bank 41; and one after the other */
		w16(0x2116, 0x1000);
		bus_write(0x4310, 1);
		bus_write(0x4311, 0x18);
		w16(0x4312, 0x9f01);
		bus_write(0x4314, k ? 0x01 : 0x41);
		w16(0x4315, 3000);
		bus_write(0x420b, 2);
		others(6);
		for (unsigned i = 0; i < 3000; i++)
			wrong += sn.vram[0x2000 + i] != (k ? 0xea : (uint8_t)(i * 7 + 1));
	}
	is("DMA gets the bytes of the chip, or those of the memory", wrong, 0);
	bus_write(0x6003, 0);
	for (unsigned i = 0; i < 300; i++)
		bus_write(0x6800 + i, (uint8_t)(i * 3 + (i >> 8)));
	w16(0x2116, 0x3000);
	bus_write(0x4300, 1);
	bus_write(0x4301, 0x18);
	w16(0x4302, 0x6800);
	bus_write(0x4304, 0);
	w16(0x4305, 300);
	bus_write(0x420b, 1);
	others(6);
	for (unsigned i = 0; i < 300; i++)
		wrong += sn.vram[0x6000 + i] != (uint8_t)(i * 3 + (i >> 8));
	is("DMA asks the chip", wrong, 0);
	w16(0x2181, 0x100);
	bus_write(0x2183, 0);
	for (unsigned i = 0; i < 64; i++)
		sn.wram[0x100 + i] = (uint8_t)(200 - i);
	bus_write(0x4300, 0x80);
	bus_write(0x4301, 0x80);
	w16(0x4302, 0x6a00);
	w16(0x4305, 64);
	bus_write(0x420b, 1);
	others(6);
	for (unsigned i = 0; i < 64; i++)
		wrong += bus_read(0x6a00 + i) != 200 - i;
	is("DMA writes to the chip", wrong, 0);
	bus_write(0x6003, 4);				/* backwards, and always the same place: the chip gives them one by one */
	for (unsigned k = 0; k < 2; k++) {
		w16(0x2116, 0x5000);
		bus_write(0x4310, (uint8_t)(k ? 0x09 : 0x11));
		bus_write(0x4311, 0x18);
		w16(0x4312, 0x9f01);
		bus_write(0x4314, 0x41);
		w16(0x4315, 1000);
		bus_write(0x420b, 2);
		others(6);
		for (unsigned i = 0; i < 1000; i++)
			wrong += sn.vram[0xa000 + i] != (uint8_t)((i + 3000 + k * 1000) * 7 + 1);
	}
	is("DMA backwards and on the spot", wrong, 0);
	begin();					/* HDMA: the table comes from the chip */
	bus_write(0x4300, 0);
	bus_write(0x4301, 0x26);
	w16(0x4302, 0x7000);
	bus_write(0x4304, 0);
	while (sn.v != 230)
		clock6();
	bus_write(0x420c, 1);
	while (sn.v != 0)
		clock6();
	for (int v = 0; v < 224; v++) {
		while (sn.h < 1300 || sn.v != v)
			clock6();
		wrong += sn.reg[0x26] != (v % 8 < 3 ? 0x11 : v % 8 == 3 ? 0x22 : v % 8 - 3);
	}
	is("HDMA asks the chip for its table", wrong, 0);
	begin();					/* and the bytes, with a table in the memory of the cartridge */
	bus_write(0x6003, 4);
	sn.sram[0] = 0xff;
	sn.sram[1 + 127 * 2] = 0xff;
	bus_write(0x4300, 1);
	bus_write(0x4301, 0x26);
	w16(0x4302, 0x6000);
	bus_write(0x4304, 4);
	while (sn.v != 230)
		clock6();
	bus_write(0x420c, 1);
	while (sn.v != 0)
		clock6();
	for (int v = 0; v < 224; v++) {
		if (v == 50) {				/* a DMA of the same channel is lost, and the chip knows that it is not that */
			sn.dma[0].count = 0x4000;
			bus_write(0x420b, 1);
		}
		while (sn.h < 1300 || sn.v != v)
			clock6();
		bytes = ((uint32_t *)(void *)sn.chip)[2];
		wrong += v == 50 && !sn.dma[0].count;	/* lost: it did not go on to its end */
		wrong += sn.reg[0x26] != (uint8_t)(bytes * 7 + 50) || sn.reg[0x27] != (uint8_t)(bytes * 7 + 57);
	}
	is("HDMA gets the bytes of the chip", wrong, 0);
}
static void test_states(void)
{
	size_t n;
	uint8_t *state;
	unsigned loaded;

	begin();
	n = retro_serialize_size();
	is("size of a state", (long)n, (long)(sizeof(head_t) + offsetof(snes_t, sram) + 8192 + chip->state));
	state = malloc(n);
	bus_write(0x6004, 3);
	bus_write(0x6abc, 9);
	bus_write(0x6001, 255);
	retro_serialize(state, n);
	kept = sn;
	retro_run();
	retro_run();
	after_ = sn;
	bus_write(0x6004, 7);
	bus_write(0x6abc, 1);
	loaded = chip_test_loaded;
	is("load", retro_unserialize(state, n), 1);
	is("the chip hears of it", chip_test_loaded - loaded, 1);
	is("the same machine", memcmp(&kept, &sn, sizeof(sn)), 0);
	is("and the same map", bus_read(0x088100), 3);
	retro_unserialize(state, n);
	retro_run();
	retro_run();
	is("and two pictures later, too", memcmp(&after_, &sn, sizeof(sn)), 0);
	kept = sn;
	loaded = chip_test_loaded;
	state[n - chip->state + 18] = 8;		/* its bank */
	is("a state that the chip does not want", retro_unserialize(state, n), 0);
	is("and nothing has changed", memcmp(&kept, &sn, sizeof(sn)) | (int)(chip_test_loaded - loaded), 0);
	free(state);
	chip_test_cannot = 1;
	is("a cartridge that the chip cannot run", load(), 0);
	chip_test_cannot = -1;
	load();
	is("one that has no clock", retro_get_memory_data(RETRO_MEMORY_RTC) || retro_get_memory_size(RETRO_MEMORY_RTC), 0);
	chip_test_cannot = 0;
	is("and one that it can", load(), 1);
	retro_unload_game();
	is("no clock without a game", (long)retro_get_memory_size(RETRO_MEMORY_RTC), 0);
	header(0x02, 0);
	load();
	is("a cartridge without a chip", chip != NULL, 0);
	is("has no clock", (long)retro_get_memory_size(RETRO_MEMORY_RTC) || retro_get_memory_data(RETRO_MEMORY_RTC), 0);
	is("and 6000 is empty", (sn.wram[0] = 0x3c, bus_read(0x7e0000), bus_read(0x006800)), 0x3c);
}
int main(void)
{
	retro_set_environment(only_the_format);
	retro_set_video_refresh(no_picture);
	retro_set_audio_sample_batch(no_sound);
	retro_set_input_poll(no_look);
	retro_set_input_state(no_button);
	retro_init();
	test_bus();
	test_map_changes();
	test_time();
	test_interrupt();
	test_copies();
	test_states();
	retro_unload_game();
	retro_deinit();
	printf("chips: %d checks, %d wrong\n", checks, bad);
	return bad != 0;
}
#endif
