/* SPDX-License-Identifier: MIT
 *
 * test/rare.c: the chips that only one to three games have: OBC1, S-RTC, S-DD1, SPC7110.  Everything goes over the bus, as a
 * program would do it.  The numbers are those of Fullsnes, of the Super Famicom Development Wiki and, for the RTC-4513, of the
 * maker's manual, or made by test/rare.py; * where the descriptions leave something open, the check only says what the core does (it is marked "ours").
 * No game was at hand.
 */
#include <stdio.h>
#include <stdlib.h>
#include "../machine.c"

enum { MB = 0x100000, SECOND = 21477273 };
static uint8_t rom[6 * MB], file[4 * MB], *record;
static size_t file_size;
static int bad, checks;

static void is(const char *what, long got, long want)
{
	checks++;
	if (got != want) {
		if (bad++ < 40)
			printf("  WRONG %s: %ld (%lx), should be %ld (%lx)\n", what, got, got, want, want);
	}
}
static unsigned any(unsigned n)			/* 0 to n - 1 */
{
	static uint32_t x = 1995;

	x = x * 1664525u + 1013904223u;
	return (x >> 8) % n;
}
static void begin(unsigned hirom, unsigned kind, unsigned ram, uint32_t size)
{
	uint8_t *h = rom + (hirom ? 0xffc0 : 0x7fc0);

	for (uint32_t i = 0; i < size; i++)
		rom[i] = (uint8_t)(i * 7 ^ i >> 8 ^ i >> 16);
	memset(h - 16, 0, 80);
	memset(h, ' ', 21);
	h[0x15] = (uint8_t)(0x20 | hirom);
	h[0x16] = (uint8_t)kind;
	h[0x17] = 12;
	h[0x18] = (uint8_t)ram;
	h[0x3d] = 0x80;				/* the program at 8000: BRA to itself */
	rom[hirom ? 0x8000 : 0] = 0x80;
	rom[hirom ? 0x8001 : 1] = 0xfe;
	if (cart_load(rom, size) || !chip) {
		printf("cart_load: no\n");
		exit(1);
	}
	snes_power();
	bus_write(0x2100, 0x80);
}
static void to(int v, int h)			/* the processor waits until there */
{
	do
		cycle(6);
	while (sn.v != v || sn.h < h);
}
static void later(unsigned long seconds)	/* the time goes on, nothing else happens */
{
	while (seconds) {
		uint32_t n = seconds < 90 ? (uint32_t)seconds : 90;

		sn.clock += n * SECOND;
		sn.apu.seen += n * SECOND;
		chip->run(sn.clock);
		seconds -= n;
	}
}
static void state_again(void)			/* what is in a save state is enough */
{
	static uint8_t copy[CHIP_MOST];

	memcpy(copy, sn.chip, chip->state);
	is("the state is of a size that fits", chip->state <= CHIP_MOST, 1);
	is("a good state is taken", !chip->fits || chip->fits(copy), 1);
	memset(sn.chip, 0xaa, CHIP_MOST);
	memcpy(sn.chip, copy, chip->state);
	if (chip->loaded)
		chip->loaded();
	snes_map();
}

static int refused(int v)			/* how many bytes of the state may not have this value */
{
	static uint8_t copy[CHIP_MOST];
	int n = 0;

	for (unsigned i = 0; i < chip->state; i++) {
		memcpy(copy, sn.chip, chip->state);
		copy[i] = (uint8_t)v;
		n += !chip->fits(copy);
	}
	return n;
}

/* a clock that is asked seldom shows the same as one that is asked often */
static void twice(const char *what, uint32_t t, uint32_t n)
{
	static uint8_t from[CHIP_MOST], often[CHIP_MOST];

	memcpy(from, sn.chip, chip->state);
	chip->run(sn.clock + t);
	chip->run(sn.clock + n);
	memcpy(often, sn.chip, chip->state);
	memcpy(sn.chip, from, chip->state);
	chip->run(sn.clock + n);
	is(what, memcmp(sn.chip, often, chip->state), 0);
	memcpy(sn.chip, from, chip->state);
}
static void test_often(const char *what)
{
	uint32_t n = any(4) ? any(SECOND / 20) : any(1 << 24) * 60;

	twice(what, any(n + 1), n);
	sn.clock += n;
	sn.apu.seen += n;
	chip->run(sn.clock);
}

/* ---------------------------------------------------------------- DMA */

static void dma(unsigned channel, unsigned param, unsigned port, uint32_t from, unsigned n)
{
	unsigned r = 0x4300 | channel << 4;

	bus_write(r, (uint8_t)param);
	bus_write(r + 1, (uint8_t)port);
	bus_write(r + 2, (uint8_t)from);
	bus_write(r + 3, (uint8_t)(from >> 8));
	bus_write(r + 4, (uint8_t)(from >> 16));
	bus_write(r + 5, (uint8_t)n);
	bus_write(r + 6, (uint8_t)(n >> 8));
}
static void go(unsigned channels)
{
	bus_write(0x420b, (uint8_t)channels);
	for (int i = 0; i < 4; i++)
		step();
	is("DMA is over", sn.dma_on, 0);
}
static void to_vram(unsigned at)		/* bytes come from "at" on, two in turn */
{
	bus_write(0x2115, 0x80);
	bus_write(0x2116, (uint8_t)(at / 2));
	bus_write(0x2117, (uint8_t)(at / 2 >> 8));
}
static void to_wram(unsigned at)
{
	bus_write(0x2181, (uint8_t)at);
	bus_write(0x2182, (uint8_t)(at >> 8));
	bus_write(0x2183, 1);
}

/* ---------------------------------------------------------------- the file of rare.py */

static unsigned word(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24; }
static int next(unsigned *kind, unsigned *number, const uint8_t **a, unsigned *na, const uint8_t **b, unsigned *nb)
{
	if (record >= file + file_size)
		return 0;
	*kind = word(record);
	*number = word(record + 4);
	*na = word(record + 8);
	*nb = word(record + 12);
	*a = record + 16;
	*b = *a + *na;
	record = (uint8_t *)(uintptr_t)*b + *nb;
	return 1;
}

/* ---------------------------------------------------------------- OBC1 */

static void test_obc1(void)
{
	static uint8_t want[0x2000];

	begin(0, 0x25, 3, MB);
	is("OBC1 is there", strcmp(chip->name, "OBC1"), 0);
	is("OBC1: battery memory", cart.sram_size, 0x2000);
	for (unsigned i = 0; i < 0x1ff0; i++)
		bus_write(0x6000 + i, want[i] = (uint8_t)any(256));
	for (unsigned base = 0; base < 2; base++) {
		unsigned table = base ? 0x1800 : 0x1c00;

		bus_write(0x7ff5, (uint8_t)(base | any(128) << 1));
		for (int i = 0; i < 1000; i++) {
			unsigned n = any(128), port = any(5), v = any(256), bank = (any(2) << 7 | any(64)) << 16;

			bus_write(bank | 0x7ff6, (uint8_t)(n | any(2) << 7));
			bus_write(bank | (0x7ff0 + port), (uint8_t)v);
			if (port < 4) {
				want[table + n * 4 + port] = (uint8_t)v;
				is("OBC1: a byte of a sprite comes back", bus_read(0x7ff0 + port), (long)v);
			} else {
				uint8_t *p = want + table + 0x200 + n / 4;
				unsigned shift = n % 4 * 2;

				*p = (uint8_t)((*p & ~(3u << shift)) | (v & 3) << shift);
				is("OBC1: a read of 7FF4 gives the whole byte", bus_read(0x7ff4), *p);
			}
		}
	}
	is("OBC1: the battery memory with both tables", memcmp(sn.sram, want, 0x1ff0), 0);
	is("OBC1: also through the bus", bus_read(0xbf7234), want[0x1234]);
	is("OBC1: no memory in bank 70, but ROM", bus_read(0x700123), rom[0x80123]);
	bus_write(0x700123, (uint8_t)~want[0x123]);
	is("OBC1: a write there does nothing", sn.sram[0x123], want[0x123]);
	bus_write(0x7ff7, 0x0a);
	is("OBC1: 7FF7 keeps its value (ours)", bus_read(0x7ff7), 0x0a);
	bus_write(0x407ff0, 0x11);
	bus_write(0x7ff6, 5);
	is("OBC1: and none in the banks from 40 on", bus_read(0x407ff0), rom[0x207ff0 & (MB - 1)]);
	/* the table goes to the picture chip as it is */
	bus_write(0x2102, 0);
	bus_write(0x2103, 0);
	dma(1, 0, 0x04, 0x7800, 544);
	go(2);
	is("OBC1: the table is what the picture chip wants", memcmp(sn.oam, want + 0x1800, 544), 0);
	snes_reset();
	is("OBC1: the reset button leaves the memory alone", memcmp(sn.sram, want, 0x1ff0), 0);
}

/* ---------------------------------------------------------------- S-RTC */

static unsigned s_read(void) { return bus_read(0x2800) & 15; }
static void s_send(unsigned v) { bus_write(0x2801, (uint8_t)v); }
static void s_set(const char *t)		/* YYYYMMDDhhmmss */
{
	static const uint8_t at[12] = { 13, 12, 11, 10, 9, 8, 7, 6, 0, 3, 2, 0 };

	s_send(14); s_send(4); s_send(13); s_send(14); s_send(0);
	for (int i = 0; i < 12; i++)
		s_send(i == 8 ? (unsigned)((t[4] - '0') * 10 + t[5] - '0') : i == 11 ? (unsigned)((t[0] - '0') * 10 + t[1] - '0' - 10) : (unsigned)(t[at[i]] - '0'));
	s_send(13);
}
static void s_text(char *t, const uint8_t *d)	/* the same, and the day of the week */
{
	sprintf(t, "%02u%u%u%02u%u%u%u%u%u%u%u%u%u", d[11] + 10, d[10], d[9], d[8], d[7], d[6], d[5], d[4], d[3], d[2], d[1], d[0], d[12]);
}
static void s_get(char *t)
{
	uint8_t d[13];

	is("S-RTC: F, then the time", s_read(), 15);
	for (int i = 0; i < 13; i++)
		d[i] = (uint8_t)s_read();
	s_text(t, d);
}
static void s_is(const char *what, const char *want)
{
	char t[64];

	s_get(t);
	is(what, strcmp(t, want), 0);
	if (strcmp(t, want))
		printf("    %s, should be %s\n", t, want);
}
static void test_srtc(void)
{
	uint8_t *kept, old[16];
	unsigned changes = 0;
	char t[64];

	begin(1, 0x55, 5, MB);
	is("S-RTC is there", strcmp(chip->name, "S-RTC"), 0);
	is("S-RTC: size of the clock in the save file", chip->clock_size, 16);
	kept = sn.chip + chip->clock_at;
	s_is("S-RTC: a clock that was never set (ours)", "199601010000001");
	s_set("19951231235958");
	s_is("S-RTC: set, and read at once", "199512312359580");
	later(1);
	s_is("S-RTC: a second later", "199512312359590");
	is("S-RTC: the time is taken when the F is read", s_read(), 15);
	for (int i = 0; i < 6; i++)
		s_read();
	later(1);
	is("S-RTC: day, lower digit", s_read(), 1);
	is("S-RTC: day, upper digit", s_read(), 3);
	is("S-RTC: month", s_read(), 12);
	s_send(13);				/* begins anew */
	s_is("S-RTC: one more second, and a new year", "199601010000001");
	bus_read(0x7e0000);
	bus_write(0x7e0000, 0xc3);
	is("S-RTC: the upper bits are what was on the bus", bus_read(0x802800) & 0xf0, sn.mdr & 0xf0);
	s_send(13);
	is("S-RTC: only 2800 can be read", bus_read(0x2801), (bus_write(0x7e0000, 0x5a), 0x5a));
	/* over the length of a picture, too */
	s_set("20240229120000");
	for (int i = 0; i < 61; i++)
		snes_frame();
	s_is("S-RTC: 61 pictures take a second", "202402291200014");
	for (int i = 0; i < 180; i++) {
		char u[64];
		int ahead;

		memcpy(old, kept, 16);
		later(30);
		changes += memcmp(old, kept, 16) != 0;
		s_get(t);
		s_text(u, kept);
		ahead = ((u[8] - t[8]) * 600 + (u[9] - t[9]) * 60 + (u[10] - t[10]) * 10 + u[11] - t[11]) * 60 + (u[12] - t[12]) * 10 + u[13] - t[13];
		is("S-RTC: the time in the file is a minute ahead at least, and ten at most", ahead >= 60 && ahead <= 600 && strcmp(u, t) > 0, 1);
	}
	is("S-RTC: the file changes every nine minutes", changes, 10);
	/* the power goes off and on: the time does not go back, and at most ten minutes ahead */
	s_set("20240229120000");
	later(100);
	memcpy(old, kept, 16);
	snes_power();
	memcpy(sn.chip + chip->clock_at, old, 16);
	chip->run(sn.clock);
	s_is("S-RTC: after power off the time is the one in the file", "202402291210004");
	later(5);
	s_read();
	s_read();
	snes_reset();
	s_is("S-RTC: the reset button does not stop it, but ends the reading (ours)", "202402291210054");
	later(3);
	s_is("S-RTC: and it goes on", "202402291210084");
	state_again();
	s_is("S-RTC: after a state was loaded", "202402291210084");
	s_send(14);
	s_send(3);
	s_send(7);
	s_send(13);
	s_is("S-RTC: an unknown command does nothing (ours)", "202402291210084");
	s_send(14); s_send(0);
	for (int i = 0; i < 13; i++) {
		static const uint8_t d[13] = { 8, 0, 0, 1, 2, 1, 9, 2, 2, 4, 2, 10, 6 };

		s_send(d[i]);
	}
	s_send(13);
	s_is("S-RTC: a 13th digit is the day of the week (ours)", "202402291210086");
	is("S-RTC: a state that would read outside of its table", refused(255), 1);
	for (int i = 0; i < 300; i++)
		test_often("S-RTC: asked often or seldom");
	for (int i = 0; i < 16; i++) {		/* a file with nonsense in it: one digit is no digit, or all */
		static const uint8_t good[16] = { 9, 5, 9, 5, 3, 2, 9, 2, 2, 4, 2, 10, 4 }, wrong[13] = { 10, 6, 10, 6, 4, 3, 10, 3, 13, 10, 10, 16, 7 };

		snes_power();
		memcpy(sn.chip + chip->clock_at, good, 16);
		if (i < 13 && i != 11)
			sn.chip[chip->clock_at + (unsigned)i] = wrong[i];
		else if (i > 13)
			memset(sn.chip + chip->clock_at, i == 14 ? 0 : 255, 16);
		s_is("S-RTC: a file with nonsense in it (ours)", i == 11 || i == 13 ? "202402292359594" : "199601010000001");
	}
}

/* ---------------------------------------------------------------- S-DD1 */

static unsigned long s_offset(uint32_t a)	/* where the ROM of an S-DD1 has this address */
{
	return (unsigned long)sn.chip[4 + (a >> 20 & 3)] << 20 | (a & 0xfffff);
}
static void test_sdd1(void)
{
	unsigned kind, header, plain_n, packed_n, count = 0;
	const uint8_t *plain, *packed;

	begin(0, 0x45, 3, 6 * MB);
	is("S-DD1 is there", strcmp(chip->name, "S-DD1"), 0);
	for (unsigned i = 0; i < 4; i++)
		is("S-DD1: after power on the ROM is there in order (ours)", bus_read(0xc12345 + i * MB), rom[0x12345 + i * MB]);
	is("S-DD1: bank 00 like a LoROM", bus_read(0x008123), rom[0x123]);
	is("S-DD1: bank 83", bus_read(0x839123), rom[0x19123]);
	bus_write(0x4806, 5);
	is("S-DD1: 4806", bus_read(0xe54321), rom[0x554321]);
	is("S-DD1: 4806 leaves its neighbours alone", bus_read(0xf54321), rom[0x354321]);
	is("S-DD1: 4806 can be read", bus_read(0x4806), 5);
	bus_write(0x4804, 3);
	bus_write(0x804807, 0);
	is("S-DD1: 4804", bus_read(0xc00001), rom[0x300001]);
	is("S-DD1: 4807", bus_read(0xffffff), rom[0x0fffff]);
	is("S-DD1: 4804 does not move the program", bus_read(0x008123), rom[0x123]);
	state_again();
	is("S-DD1: the windows after a state was loaded", bus_read(0xe54321), rom[0x554321]);
	bus_write(0x700123, 0x5a);
	is("S-DD1: battery memory in both places (ours)", bus_read(0x306123), 0x5a);
	bus_write(0x807fff, 0xa5);
	is("S-DD1: the last byte of it", sn.sram[0x1fff], 0xa5);
	bus_write(0xf00123, 0x77);
	is("S-DD1: bank F0 is ROM", bus_read(0x700123), 0x5a);

	while (next(&kind, &header, &plain, &plain_n, &packed, &packed_n) && plain_n) {
		unsigned channel = any(8), param = any(2) ? 1 : any(2) ? 9 : 0x11, wram = any(4) == 0, other;
		uint32_t from;
		uint8_t *there;

		if (kind != 'S')
			continue;
		count++;
		bus_write(0x4804 + any(4), (uint8_t)any(6));	/* one window after the other, in any order */
		from = 0xc00000 + any(4) * MB + any(MB - packed_n - 2);
		if (count % 4 == 0)			/* over the end of a window: it goes on in the ROM (ours) */
			from = 0xd00000 + any(3) * MB - any(packed_n + 2);
		while (s_offset(from) < 0x10000 || s_offset(from) + packed_n > sizeof(rom))	/* not into the header */
			bus_write(0x4804 + (from >> 20 & 3), (uint8_t)any(6));
		memcpy(rom + s_offset(from), packed, packed_n);
		/* for the channel of the DMA a bit is set in both; others do not matter */
		other = any(256);
		bus_write(0x4800, (uint8_t)(1 << channel | other));
		bus_write(0x4801, (uint8_t)(1 << channel | (~other & any(256))));
		other = bus_read(0x4801);
		if (wram) {
			there = sn.wram + 0x10000;
			to_wram(0);
			dma(channel, param & 0x18, 0x80, from, plain_n);
		} else {
			there = sn.vram;
			to_vram(0);
			dma(channel, param, 0x18, from, plain_n);
		}
		memset(there, 0x33, plain_n + 1);
		go(1 << channel);
		is("S-DD1: unpacked by DMA", memcmp(there, plain, plain_n), 0);
		is("S-DD1: and no byte more", there[plain_n], 0x33);
		is("S-DD1: then the bit in 4801 goes off, but no other", bus_read(0x4801), other & ~(1 << channel));
		is("S-DD1: 4800 stays", bus_read(0x4800) >> channel & 1, 1);
		if (count % 16 == 0) {			/* only one of the bits: a copy as always */
			bus_write(count & 16 ? 0x4800 : 0x4801, 0);
			bus_write(count & 16 ? 0x4801 : 0x4800, 0xff);
			to_vram(0);
			dma(channel, 1, 0x18, from & 0xff0000, 100);
			go(1 << channel);
			for (unsigned i = 0; i < 100; i++)
				is("S-DD1: a DMA with only one bit set", sn.vram[i], bus_read((from & 0xff0000) + i));
			is("S-DD1: then the bit in 4801 is off, also without the one in 4800 (ours)", bus_read(0x4801) >> channel & 1, 0);
		}
		if (plain_n == 6000) {			/* HDMA copies in between, also from the ROM and with its bits set */
			unsigned h = (channel + 1 + any(7)) & 7, r;

			for (unsigned i = 0; i < 100; i++) {
				uint8_t *row = rom + 0x8001 + 4 * i;

				rom[0x8000] = 0xe4;
				row[0] = (uint8_t)i;
				row[1] = (uint8_t)(i ^ 0x55);
				row[2] = (uint8_t)(i + 3);
				row[3] = (uint8_t)(i * 7);
			}
			dma(h, 4, 0x26, 0x018000, 0);
			bus_write(0x420c, (uint8_t)(1 << h));
			to(261, 0);
			bus_write(0x4800, 0xff);
			bus_write(0x4801, 0xff);
			to_vram(0);
			dma(channel, 1, 0x18, from, plain_n);
			memset(sn.vram, 0x33, plain_n);
			go(1 << channel);
			bus_write(0x420c, 0);
			is("S-DD1: unpacked with HDMA in between", memcmp(sn.vram, plain, plain_n), 0);
			r = sn.reg[0x26];
			is("S-DD1: HDMA is a copy as always", r > 20 && r < 100 && sn.reg[0x27] == (r ^ 0x55) && sn.reg[0x28] == r + 3 && sn.reg[0x29] == (uint8_t)(r * 7), 1);
			is("S-DD1: and leaves its bit in 4801 alone", bus_read(0x4801), 0xff & ~(1 << channel));
		}
		if (count % 16 == 8) {			/* not from the ROM */
			for (unsigned i = 0; i < 100; i++)
				sn.wram[0x10000 + i] = (uint8_t)(i * 5);
			to_vram(0);
			bus_write(0x4800, 0xff);
			bus_write(0x4801, 0xff);
			dma(channel, 1, 0x18, 0x7f0000, 100);
			go(1 << channel);
			is("S-DD1: a DMA from WRAM is a copy as always", memcmp(sn.vram, sn.wram + 0x10000, 100), 0);
			is("S-DD1: but the bit in 4801 goes off (ours)", bus_read(0x4801), 0xff & ~(1 << channel));
		}
		if (count % 16 == 1) {			/* the same twice at once, by two channels, with a plain one between them */
			bus_write(0x4800, 0x81);
			bus_write(0x4801, 0x81);
			memset(sn.vram, 0, 0x10000);
			to_vram(0);
			dma(0, 1, 0x18, from, plain_n & ~1u);
			dma(3, 1, 0x18, 0x008000, 2);
			dma(7, 1, 0x18, from, plain_n & ~1u);
			go(0x89);
			is("S-DD1: two in one go, the first", memcmp(sn.vram, plain, plain_n & ~1u), plain_n < 2 ? memcmp(sn.vram, plain, 0) : 0);
			if (plain_n >= 2)
				is("S-DD1: two in one go, the second", memcmp(sn.vram + (plain_n & ~1u) + 2, plain, plain_n & ~1u), 0);
			bus_write(0x4801, 0);
		}
	}
	is("S-DD1: enough was unpacked", count > 50, 1);
}

/* ---------------------------------------------------------------- SPC7110 */

static void p(unsigned port, unsigned v) { bus_write(0x4800 + port, (uint8_t)v); }
static unsigned g(unsigned port) { return bus_read(0x4800 + port); }
static void p2(unsigned port, unsigned v) { p(port, v); p(port + 1, v >> 8); }
static void p3(unsigned port, unsigned v) { p2(port, v); p(port + 2, v >> 16); }
static unsigned g2(unsigned port) { unsigned v = g(port); return v | g(port + 1) << 8; }
static unsigned g3(unsigned port) { unsigned v = g2(port); return v | g(port + 2) << 16; }

static void test_unpacking(void)
{
	unsigned kind, mode, plain_n, packed_n, count = 0;
	const uint8_t *plain, *packed;
	static uint8_t got[0x10000];

	begin(1, 0xf5, 3, 5 * MB);
	while (next(&kind, &mode, &plain, &plain_n, &packed, &packed_n) && plain_n) {
		unsigned index = any(256), table = any(1000), at = 0x10000 + any(4 * MB - 0x10000 - packed_n), skip = 0, i = 0, by;
		uint8_t *e = rom + MB + table + 4 * index;

		if (kind != 'P')
			continue;
		count++;
		e[0] = (uint8_t)mode;
		e[1] = (uint8_t)(at >> 16);
		e[2] = (uint8_t)(at >> 8);
		e[3] = (uint8_t)at;
		memcpy(rom + MB + at, packed, packed_n);
		p3(1, table);
		p(4, index);
		p(0x0b, 0);
		if (count % 3 == 0) {			/* some bytes are left out at the beginning; 480B: ours */
			skip = any(plain_n);
			if (count % 2) {
				p(0x0b, 2);
				skip >>= mode;
			}
		}
		p2(9, plain_n);
		p2(5, skip);
		i = count % 3 == 0 && count % 2 ? skip << mode : skip;
		by = any(3);
		is("SPC7110: 480C says that it is ready (ours: at once)", g(0x0c) & 0x80, 0x80);
		is("SPC7110: 480C, read again (ours)", g(0x0c) & 0x80, 0);
		if (by == 0)				/* as the games do it: a DMA from 4800 */
			while (i < plain_n) {
				unsigned n = 1 + any(plain_n - i);

				to_vram(0);
				if (any(4))
					dma(2, 9, 0x18, 0x004800, n);
				else			/* ours */
					dma(2, 1, 0x18, 0x500000 + i, n);
				go(4);
				memcpy(got + i, sn.vram, n);
				i += n;
				if (any(4) == 0)
					state_again();
			}
		else
			for (; i < plain_n; i++) {
				got[i] = bus_read(by == 1 ? 0x804800 : (any(2) ? 0x500000 : 0x580000) + i);	/* ours */
				if (any(500) == 0)
					state_again();
			}
		i = count % 3 == 0 && count % 2 ? skip << mode : skip;
		is("SPC7110: unpacked", memcmp(got + i, plain + i, plain_n - i), 0);
		is("SPC7110: 4809 counts down", g2(9), i & 0xffff);
	}
	is("SPC7110: enough was unpacked", count > 50, 1);
	p3(1, 0x030201);
	p(4, 4);
	to_vram(0);
	dma(2, 1, 0x18, 0x004801, 4);
	go(4);
	is("SPC7110: a DMA over the ports, not only from 4800", (long)word(sn.vram), 0x04030201);
	p2(9, 1000);
	is("SPC7110: bank 51 is nobody's", (bus_read(0x510000), g2(9)), 1000);
	p3(1, 0);
	p(4, 0);
	p2(5, 0);
	rom[MB] = 3;
	p(6, 0);
	is("SPC7110: a mode that does not exist gives zeros (ours)", g(0) | g(0) | g(0) | g(0), 0);
	/* states that would lead outside of a table: how sure a place is, the colours, each of them once, and three numbers */
	p3(1, 0);
	p(4, 0);
	p2(5, 0);
	rom[MB] = 2;
	p(6, 0);
	is("SPC7110: a state with bytes that are too large", refused(255), 32 + 16 + 3);
	is("SPC7110: a state with bytes that are too small", refused(0), 15 + 2);
	is("SPC7110: a state behind the last row of the table", refused(106) - refused(105), 32);
	rom[MB] = 1;
	p(6, 0);
	is("SPC7110: a state in mode 1", refused(4), 4 + 2);
}
static void test_spc7110_map(void)
{
	begin(1, 0xf5, 3, 5 * MB);
	is("SPC7110 is there", strcmp(chip->name, "SPC7110"), 0);
	is("SPC7110: C0-CF is the program", bus_read(0xc12345), rom[0x12345]);
	is("SPC7110: 00-0F, upper half", bus_read(0x059876), rom[0x59876]);
	is("SPC7110: 80-8F, upper half", bus_read(0x859876), rom[0x59876]);
	is("SPC7110: 10-1F is the program, too", bus_read(0x159876), rom[0x59876]);
	is("SPC7110: D0 is the first data after power on", bus_read(0xd00001), rom[MB + 1]);
	is("SPC7110: E0 the second", bus_read(0xe00001), rom[2 * MB + 1]);
	is("SPC7110: F0 the third", bus_read(0xf00001), rom[3 * MB + 1]);
	p(0x31, 3);
	is("SPC7110: 4831", bus_read(0xd23456), rom[4 * MB + 0x23456]);
	is("SPC7110: 4831 does not change bank 10", bus_read(0x159876), rom[0x59876]);
	p(0x32, 2);
	is("SPC7110: 4832", bus_read(0xe23456), rom[3 * MB + 0x23456]);
	is("SPC7110: 4832 in bank 22, upper half", bus_read(0x22a456), rom[3 * MB + 0x2a456]);
	is("SPC7110: 4832 in bank A2", bus_read(0xa2a456), rom[3 * MB + 0x2a456]);
	p(0x33, 0);
	is("SPC7110: 4833", bus_read(0xff3456), rom[MB + 0xf3456]);
	is("SPC7110: 4833 in bank BF", bus_read(0xbfa456), rom[MB + 0xfa456]);
	is("SPC7110: 4833 can be read", g(0x33), 0);
	bus_write(0x006010, 0x11);
	is("SPC7110: no battery memory before 4830 allows it", sn.sram[0x10], 0);
	p(0x30, 0x80);
	bus_write(0x006010, 0x5a);
	is("SPC7110: battery memory", bus_read(0xbf6010), 0x5a);
	bus_write(0x957fff, 0xa5);
	is("SPC7110: the last byte of it", sn.sram[0x1fff], 0xa5);
	state_again();
	is("SPC7110: the map after a state was loaded", bus_read(0xd23456), rom[4 * MB + 0x23456]);
	is("SPC7110: the battery memory after a state was loaded", bus_read(0x006010), 0x5a);
	p(0x30, 0);
	bus_write(0x006010, 0x12);
	is("SPC7110: 4830 takes the battery memory away", sn.sram[0x10], 0x5a);
	bus_write(0x7e0000, 0xc7);
	is("SPC7110: nothing in bank 40", bus_read(0x400000), 0xc7);
	snes_reset();
	is("SPC7110: the reset button puts the map back", bus_read(0xd23456), rom[MB + 0x23456]);
	for (uint32_t size = 1; size <= 3; size++) {	/* the smaller games: the data repeats (ours) */
		begin(1, 0xf5, 3, size * MB);
		for (int k = 0; k < 2; k++) {
			for (unsigned i = 1; i < 4; i++) {
				uint32_t want = MB + ((k ? 7 : i - 1) * MB + 0xf4321) % (size == 1 ? 1 : (size - 1) * MB);

				is("SPC7110: a window of a smaller cartridge", bus_read(0xcf4321 + i * MB), size == 1 ? sn.mdr : rom[want]);
				if (i > 1 && size > 1)
					is("SPC7110: the same in the banks below 40", bus_read(0x0fc321 + i * MB), rom[want + 0x8000]);
				p(0x30 + i, 7);
			}
		}
		is("SPC7110: the program of a smaller cartridge", bus_read(0xcf4321), rom[0xf4321]);
		p3(0x11, 0x7ffffe);
		is("SPC7110: 4810 of a smaller cartridge", g(0x10), size == 1 ? 0 : rom[size * MB - 2]);
	}
}
static uint8_t at_data(uint32_t a) { return rom[MB + a % (4 * MB)]; }
static void test_direct(void)
{
	begin(1, 0xf5, 3, 5 * MB);
	is("4810: works before anything was written to 4813 (ours)", g(0x10), at_data(0));
	for (unsigned i = 0; i < 3; i++) {
		static const uint8_t at[3] = { 0x07, 0x08, 0x34 };

		p(at[i], 0x5a + i);
		is("4807, 4808, 4834 keep their value (ours)", g(at[i]), 0x5a + i);
	}
	/* 4811-3 the place, 4814-5 the offset, 4816-7 the step, 4818 how */
	p3(0x11, 0x23456);
	p2(0x14, 0);
	is("4810: a byte of the data", g(0x10), at_data(0x23456));
	is("4810: the next one", g(0x10), at_data(0x23457));
	is("4811-3 count", (long)g3(0x11), 0x23458);
	p2(0x16, 0x0102);
	p2(0x14, 0x8005);
	p(0x18, 0x01);				/* with the step */
	p2(0x14, 0x8005);
	is("4818.0: the first", g(0x10), at_data(0x23458));
	is("4818.0: a step further", g(0x10), at_data(0x2355a));
	p2(0x16, 0xffff);
	is("4818.0: the step has no sign", g(0x10), at_data(0x2365c));
	is("4818.0: a step of FFFF", (long)g3(0x11), 0x3365b);
	p(0x18, 0x05);
	p2(0x14, 0x8005);
	is("4818.2: a step with a sign", (g(0x10), (long)g3(0x11)), 0x3365a);
	p(0x18, 0x02);
	p2(0x14, 0x8005);
	is("4818.1: with the offset", g(0x10), at_data(0x3365a + 0x8005));
	is("4818.1: the place goes on by 1", (long)g3(0x11), 0x3365b);
	p(0x18, 0x0a);
	p2(0x14, 0x8005);
	is("4818.3: the offset has a sign", g(0x10), at_data(0x3365b - 0x7ffb));
	p(0x18, 0x12);
	p2(0x14, 0x0010);
	is("4818.4: the offset counts instead", g(0x10), at_data(0x3365c + 0x10));
	is("4818.4: the next one", g(0x10), at_data(0x3365c + 0x11));
	is("4818.4: the place stays", (long)g3(0x11), 0x3365c);
	is("4818.4: the offset", g2(0x14), 0x12);
	p3(0x11, 0x1000);
	p2(0x14, 0x0234);
	is("481A: the byte at the offset", g(0x1a), at_data(0x1234));
	is("481A: nothing moves", (long)g3(0x11), 0x1000);
	p(0x18, 0x60);
	p2(0x14, 0x0234);
	is("4818.5-6 = 3: 481A", g(0x1a), at_data(0x1234));
	is("4818.5-6 = 3: adds the offset after it", (long)g3(0x11), 0x1234);
	p(0x18, 0x20);
	p2(0x14, 0x0010);
	p3(0x11, 0x1000);
	p(0x14, 0x81);
	is("4818.5-6 = 1: a write to 4814 adds 8 bits (ours: without 4815)", (long)g3(0x11), 0x1081);
	p(0x18, 0x28);
	p2(0x14, 0x0010);
	p3(0x11, 0x1000);
	p(0x14, 0x81);
	is("4818.5-6 = 1: with a sign (ours: without 4815)", (long)g3(0x11), 0x1000 - 0x7f);
	p(0x18, 0x40);
	p2(0x14, 0x0010);
	p3(0x11, 0x1000);
	p(0x14, 0x02);
	is("4818.5-6 = 2: 4814 alone does nothing", (long)g3(0x11), 0x1000);
	p(0x15, 0x90);
	is("4818.5-6 = 2: then 4815 adds 16 bits", (long)g3(0x11), 0xa002);
	p(0x18, 0x48);
	p2(0x14, 0x0010);
	p3(0x11, 0x20000);
	p2(0x14, 0x9002);
	is("4818.5-6 = 2: with a sign", (long)g3(0x11), 0x20000 - 0x6ffe);
	is("4818 can be read (ours)", g(0x18), 0x48);
	p(0x18, 0x01);
	p2(0x16, 0x100);
	is("4818 counts only when 4814 and 4815 were written after it", (g(0x10), (long)g3(0x11)), 0x20000 - 0x6ffe + 1);
	p(0x18, 0x68);
	p2(0x14, 0x8001);
	p3(0x11, 0x20000);
	is("481A: an offset with a sign", g(0x1a), at_data(0x18001));
	is("481A: added with its sign", (long)g3(0x11), 0x18001);
	p(0x18, 0x17);
	p2(0x16, 0xfffe);
	p2(0x14, 0x0010);
	is("4818.4: the offset goes on by a step with a sign", (g(0x10), g2(0x14)), 0x000e);
	p(0x18, 0);
	p2(0x14, 0);
	p3(0x11, 0xffffff);
	is("4810: the last address, then the first", (g(0x10), (long)g3(0x11)), 0);
}
static void test_arithmetic(void)
{
	begin(1, 0xf5, 3, 5 * MB);
	p(0x2e, 0);
	for (int i = 0; i < 2000; i++) {
		unsigned a = any(65536), b = any(i & 1 ? 65536 : 300), c = any(65536), sign = i >> 1 & 1;
		uint32_t n = a | c << 16;

		p(0x2e, sign);
		is("482E takes back what was there", g2(0x20) | g2(0x22) | g2(0x24) | g2(0x26) | g2(0x28) | g2(0x2a) | g2(0x2c), 0);
		if (i & 4) {
			p2(0x20, a);
			p2(0x24, b);
			is("4825: multiply", g2(0x28) | (int64_t)g2(0x2a) << 16, sign ? (uint32_t)((int16_t)a * (int16_t)b) : a * b);
		} else {
			b |= !b;
			p2(0x20, a);
			p2(0x22, c);
			p2(0x26, b);
			is("4827: divide", g2(0x28) | (int64_t)g2(0x2a) << 16, sign ? (uint32_t)((int64_t)(int32_t)n / (int16_t)b) : n / b);
			is("4827: the rest", g2(0x2c), sign ? (uint16_t)((int64_t)(int32_t)n % (int16_t)b) : n % b);
		}
		is("482F: ready", g(0x2f) & 0x80, 0);
	}
	p(0x2e, 0);
	p2(0x20, 0x1234);
	p2(0x22, 0x5678);
	p2(0x26, 0);
	is("4827: by 0", g2(0x28) | g2(0x2a), 0);
	is("4827: by 0, the rest", g2(0x2c), 0x1234);
	p(0x2e, 1);
	p2(0x20, 0x1234);
	p2(0x22, 0x9678);
	p2(0x26, 0);
	is("4827: by 0, with a sign", g2(0x28) | g2(0x2a), 0);
	is("4827: by 0, with a sign, the rest", g2(0x2c), 0x1234);
}

/* the clock of the SPC7110 */
static void e_open(unsigned at) { p(0x40, 0); p(0x40, 1); p(0x41, 3); p(0x41, at); }
static unsigned e_get(unsigned at) { unsigned v; e_open(at); v = g(0x41); p(0x40, 0); return v; }
static void e_put(unsigned at, unsigned v) { e_open(at); p(0x41, v); p(0x40, 0); }
static void e_set(const char *t)		/* YYYYMMDDhhmmss and the day of the week */
{
	static const uint8_t at[13] = { 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 14 };

	e_open(0);
	for (int i = 0; i < 13; i++)
		p(0x41, (unsigned)(t[at[i]] - '0'));
	p(0x40, 0);
}
static void e_is(const char *what, const char *want)
{
	static const uint8_t at[13] = { 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 14 };
	char t[17] = "  ";
	int wrong;

	e_open(0);
	for (int i = 0; i < 13; i++)
		t[at[i]] = (char)('0' + g(0x41));
	p(0x40, 0);
	is(what, wrong = strcmp(t + 2, want + 2), 0);
	if (wrong)
		printf("    %s, should be %s\n", t + 2, want + 2);
}
static void part(unsigned n)			/* n 1000ths of a second */
{
	uint32_t t = (uint32_t)((uint64_t)n * SECOND / 1000);

	sn.clock += t;
	sn.apu.seen += t;
}
static void test_rtc4513(void)
{
	uint8_t *kept, old[16];
	unsigned changes = 0;

	begin(1, 0xf5, 3, 5 * MB);
	is("RTC-4513: only one of the three games has it", cart.no_clock, 1);
	begin(1, 0xf9, 3, 5 * MB);
	is("RTC-4513: this one", cart.no_clock, 0);
	kept = sn.chip + chip->clock_at;
	is("RTC-4513: not chosen", g(0x40), 0);
	is("RTC-4513: always ready", g(0x42) & 0x80, 0x80);
	is("RTC-4513: after power on it says that the time was lost", e_get(1) & 8, 8);
	e_put(13, 2);				/* with a calendar, not held */
	e_put(14, 0);
	e_put(15, 4);				/* 24 hours, goes on */
	e_put(1, 0);
	is("RTC-4513: that can be taken back", e_get(1) & 8, 0);
	e_put(1, 8);
	is("RTC-4513: and set by hand", e_get(1), 8);
	e_put(1, 0);
	is("RTC-4513: F", e_get(15), 4);
	e_set("199602282359586");
	e_is("RTC-4513: set, and read at once", "199602282359586");
	later(1);
	e_is("RTC-4513: a second later", "199602282359596");
	later(1);
	e_is("RTC-4513: a leap year, and the first day of the week again", "199602290000000");
	/* the bit in front of the tens says that the time went on in the middle of it */
	e_open(0);
	is("RTC-4513: seconds", g(0x41), 0);
	later(1);
	is("RTC-4513: tens of the seconds have no such bit", g(0x41), 0);
	g(0x41);
	is("RTC-4513: the time has changed", g(0x41), 8);
	is("RTC-4513: it can be asked if it is chosen", g(0x40), 1);
	p(0x40, 0);
	is("RTC-4513: not any more when it is chosen again", e_get(3), 0);
	later(3);
	p(0x40, 1);
	p(0x41, 3);
	p(0x41, 3);
	is("RTC-4513: what was before it was chosen does not count", g(0x41), 0);
	p(0x40, 0);
	e_open(12);
	g(0x41); g(0x41); g(0x41);
	is("RTC-4513: after F comes 0", (g(0x41), g(0x41)), 4);
	p(0x40, 0);
	is("RTC-4513: an unknown command: silence (ours)", (p(0x40, 1), p(0x41, 5), p(0x41, 15), g(0x41)), 0);
	p(0x40, 0);
	is("RTC-4513: the other command", (p(0x40, 1), p(0x41, 12), p(0x41, 15), g(0x41)), 4);
	p(0x40, 0);
	/* hold: a second at most is made up for */
	e_set("199512312359580");
	e_put(13, 3);
	later(5);
	e_is("RTC-4513: held", "199512312359580");
	e_put(13, 2);
	e_is("RTC-4513: let go", "199512312359590");
	e_put(13, 3);
	e_put(13, 2);
	e_is("RTC-4513: held for a moment", "199512312359590");
	later(1);
	e_is("RTC-4513: a new year", "199601010000001");
	/* 30 seconds */
	e_set("199512312359290");
	e_put(13, 10);
	e_is("RTC-4513: to the minute, down", "199512312359000");
	e_set("199512312359300");
	e_put(13, 10);
	e_is("RTC-4513: to the minute, up", "199601010000001");
	is("RTC-4513: that bit does not stay", e_get(13) & 8, 0);
	/* stop and reset */
	e_set("199512312359300");
	e_put(15, 6);
	later(100);
	e_is("RTC-4513: stopped", "199512312359300");
	e_put(15, 4);
	later(1);
	e_is("RTC-4513: goes on", "199512312359310");
	e_open(15);
	p(0x41, 5);
	later(3);
	p(0x40, 0);
	e_is("RTC-4513: reset: 0 seconds", "199512312359000");
	is("RTC-4513: the reset bit goes off", e_get(15), 4);
	e_put(15, 12);
	is("RTC-4513: the test bit goes off", e_get(15), 4);
	e_open(15);
	p(0x41, 13);
	for (int i = 0; i < 15; i++)
		g(0x41);
	is("RTC-4513: and at once with the reset bit", g(0x41), 5);
	p(0x40, 0);
	/* a second that ended while it was held was before the seconds went to 0 */
	for (int i = 0; i < 3; i++) {
		e_set(i == 2 ? "199512311200590" : "199512311200100");
		e_put(13, 3);
		later(1);
		if (i == 0) {
			e_put(15, 7);
			e_set("199512311200000");
			e_put(15, 4);
			e_put(13, 2);
		} else
			e_put(13, 10);
		e_is("RTC-4513: held, and then to 0 seconds", i == 2 ? "199512311201000" : "199512311200000");
	}
	/* the maker's two examples of a date that cannot be */
	e_set("199302292359590");
	later(1);
	e_is("RTC-4513: after 29 February 1993", "199303010000001");
	e_set("199311311200002");
	e_is("RTC-4513: 31 November", "199311311200002");
	state_again();
	memcpy(old, kept, 16);
	snes_power();
	memcpy(sn.chip + chip->clock_at, old, 16);
	e_is("RTC-4513: 31 November, from the file", "199311311210002");
	later(11 * 3600 + 50 * 60);
	e_is("RTC-4513: after 31 November", "199312010000003");
	e_put(5, 7);
	is("RTC-4513: with 24 hours there is no afternoon", e_get(5), 3);
	/* 12 hours: 12, 1, 2 ... 11.  4 in front of the tens is the afternoon */
	e_set("199512301159595");
	e_put(15, 0);
	later(1);
	is("RTC-4513: noon, tens", e_get(5), 1 | 4);
	is("RTC-4513: noon", e_get(4), 2);
	is("RTC-4513: noon, no new day", e_get(6), 0);
	later(3600);
	is("RTC-4513: one o'clock, tens", e_get(5), 4);
	is("RTC-4513: one o'clock", e_get(4), 1);
	later(11 * 3600 - 1);
	is("RTC-4513: before midnight, tens", e_get(5), 1 | 4);
	is("RTC-4513: before midnight, still that day", e_get(6), 0);
	is("RTC-4513: before midnight", e_get(4), 1);
	later(1);
	is("RTC-4513: midnight, tens", e_get(5), 1);
	is("RTC-4513: midnight", e_get(4), 2);
	is("RTC-4513: midnight, the next day", e_get(6), 1);
	is("RTC-4513: midnight, the next day of the week", e_get(12), 6);
	e_put(5, 7);
	is("RTC-4513: with 12 hours there are no twenties", e_get(5), 5);
	e_put(15, 4);
	/* without a calendar those places are only memory */
	e_put(13, 0);
	e_set("197799992359596");
	later(1);
	is("RTC-4513: without calendar, year", e_get(11), 7);
	is("RTC-4513: without calendar, day", e_get(6), 9);
	is("RTC-4513: without calendar, day of the week", e_get(12), 0);
	for (unsigned k = 0; k < 16; k += 8) {
		e_open(6);
		for (unsigned i = 0; i < 6; i++)
			p(0x41, (15 - i) ^ k);
		p(0x40, 0);
		e_open(6);
		later(k / 8);
		for (unsigned i = 0; i < 6; i++)
			is("RTC-4513: without calendar, six places with 4 bits", g(0x41), (15 - i) ^ k);
		is("RTC-4513: without calendar, has the time changed?", g(0x41) & 8, k);
		p(0x40, 0);
	}
	e_put(13, 2);
	is("RTC-4513: with a calendar again", e_get(7), 6);
	e_set("197711110000000");
	e_open(6);
	later(1);
	for (unsigned i = 6; i < 12; i++)
		is("RTC-4513: with a calendar, two of the six say that the time has changed", g(0x41) & 8, i == 7 || i == 9 ? 8 : 0);
	p(0x40, 0);
	/* IRQ-F */
	e_put(14, 1);
	e_get(13);
	e_set("199512312358580");
	e_put(14, 4 | 0);			/* each second, 7.8 ms */
	is("RTC-4513: no IRQ-F yet", e_get(13), 2);
	part(995);
	is("RTC-4513: IRQ-F, just before the second", e_get(13), 2);
	part(6);
	is("RTC-4513: IRQ-F, just after it", e_get(13), 6);
	is("RTC-4513: IRQ-F goes off early when it is read", e_get(13), 2);
	part(1000);
	part(8);
	is("RTC-4513: IRQ-F, 9 ms after it", e_get(13), 2);
	e_put(14, 4 | 1);
	part(992);
	is("RTC-4513: IRQ-F, but masked", e_get(13), 2);
	e_put(14, 4 | 2 | 1);
	later(1);
	e_put(14, 4 | 2);
	is("RTC-4513: what was over behind the mask does not count", e_get(13), 2);
	later(1);
	e_put(14, 4 | 2 | 1);
	e_put(14, 4 | 2);
	is("RTC-4513: but what was there before goes on waiting", e_get(13), 6);
	later(1);
	e_put(14, 4 | 2 | 1);
	is("RTC-4513: and does not show behind the mask", e_get(13), 2);
	for (int i = 0; i < 2; i++) {
		e_put(14, 4);
		later(1);
		part(500);
		if (i)
			e_put(14, 4 | 2);
		else
			e_put(15, 5);
		is("RTC-4513: what went off by itself does not come back", e_get(13), 2);
	}
	for (unsigned held = 0; held < 2; held++) {	/* the one of a minute went off, and does not come back with the next second */
		e_set("199512312358000");
		e_put(15, 5);
		later(59);
		e_put(14, held ? 4 : 8);
		part(1001);
		part(100);
		e_put(13, 2 | held);
		part(901);
		is("RTC-4513: IRQ-F, nothing new with a second later or held", e_get(13), 2 | held);
		e_put(13, 2);
	}
	e_put(14, 1);
	e_get(13);
	e_set("199512312359000");
	e_put(14, 8 | 2);			/* each minute, until it is read */
	part(1000);
	is("RTC-4513: a second is no minute", e_get(13), 2);
	later(58);
	is("RTC-4513: IRQ-F with a new minute", (later(1), part(3250), e_get(13)), 6);
	is("RTC-4513: IRQ-F goes off when it is read", e_get(13), 2);
	e_put(14, 12 | 2);			/* each hour */
	later(60);
	is("RTC-4513: a minute is no hour", e_get(13), 2);
	later(3540);
	is("RTC-4513: IRQ-F with a new hour", e_get(13), 6);
	for (unsigned i = 0; i < 12; i++) {	/* set to the minute: up or down, to a new hour or not */
		static const char *const t[3] = { "199512312359290", "199512312358300", "199512312359300" };
		static const uint8_t often[4] = { 4 | 2, 8 | 2, 12 | 2, 8 | 2 | 1 }, is_there[4] = { 0, 6, 4, 0 };

		e_put(14, often[i / 3]);
		e_set(t[i % 3]);
		e_put(13, 10);
		is("RTC-4513: IRQ-F when it is set to the minute", e_get(13), is_there[i / 3] >> i % 3 & 1 ? 6 : 2);
	}
	e_put(15, 5);				/* the parts of a second begin anew */
	e_put(14, 0);				/* 64 times a second */
	is("RTC-4513: IRQ-F, no part is over", (part(1), e_get(13)), 2);
	is("RTC-4513: IRQ-F at the end of a part", (part(16), e_get(13)), 6);
	is("RTC-4513: IRQ-F 64 times a second goes off when it is read", e_get(13), 2);
	is("RTC-4513: IRQ-F at the end of the next part, too late", (part(24), e_get(13)), 2);
	is("RTC-4513: IRQ-F at the end of the one after that", (part(7), e_get(13)), 6);
	part(16);
	e_put(14, 1);
	part(65);
	e_put(14, 0);
	is("RTC-4513: IRQ-F 64 times a second, what went off behind the mask stays off", e_get(13), 2);
	e_put(14, 2);
	part(16);
	e_put(14, 3);
	part(40);
	e_put(14, 2);
	is("RTC-4513: IRQ-F 64 times a second, until it is read: what waits goes on waiting behind the mask", e_get(13), 6);
	for (unsigned e = 0; e < 4; e += 2) {
		e_put(14, e);
		e_put(13, 3);
		later(1);
		e_get(13);
		e_put(13, 2);
		is("RTC-4513: IRQ-F 64 times a second, HOLD goes off: nothing new", e_get(13), 2);
	}
	e_put(15, 5);
	part(1);
	e_put(14, 2);
	is("RTC-4513: IRQ-F 64 times a second, until it is read, not yet", (part(3), e_get(13)), 2);
	is("RTC-4513: then", (part(14), e_get(13)), 6);
	is("RTC-4513: and again not", e_get(13), 2);
	e_put(14, 2 | 1);
	part(32);
	e_put(14, 2);
	is("RTC-4513: IRQ-F 64 times a second, not from behind the mask", e_get(13), 2);
	e_put(14, 1);
	/* the save file */
	e_set("199602290000003");
	for (int i = 0; i < 90; i++) {
		memcpy(old, kept, 16);
		for (int k = 0; k < 6; k++) {
			later(9);
			e_put(13, 3);		/* a game may hold it each time when it reads it */
			later(1);
			e_put(13, 2);
		}
		changes += memcmp(old, kept, 16) != 0;
	}
	is("RTC-4513: the file changes every nine minutes", changes, 10);
	for (int i = 0; i < 6; i++) {
		later(20);
		memcpy(old, kept, 16);
		e_put(14, 1);
		e_put(15, 4);
		is("RTC-4513: no new file for a value that was there already", memcmp(old, kept, 16), 0);
	}
	e_put(13, 3);				/* held and stopped: the second that is made up for is in the file */
	later(2);
	e_put(15, 6);
	e_put(13, 2);
	is("RTC-4513: the time in the file of a stopped clock", memcmp(kept, sn.chip + chip->clock_at + 16, 13), 0);
	e_put(15, 4);
	e_put(13, 3);
	e_set("199602290000003");		/* held while it is set */
	later(1);
	state_again();
	memcpy(old, kept, 16);
	snes_power();
	memcpy(sn.chip + chip->clock_at, old, 16);
	chip->run(sn.clock);
	e_is("RTC-4513: after power off the time is the one in the file", "199602290010003");
	later(1);
	e_is("RTC-4513: and it goes on, also if it was held then", "199602290010013");
	e_open(4);
	snes_reset();
	is("RTC-4513: after a reset it is not chosen", g(0x40), 0);
	later(1);
	e_is("RTC-4513: but goes on", "199602290010023");
	for (int i = 0; i < 3000; i++) {
		if (any(4) == 0) {
			static const uint8_t f[4] = { 4, 4, 0, 6 };

			e_put(14, any(16));
			e_put(13, any(4));
			e_put(15, f[any(4)]);
		}
		test_often("RTC-4513: asked often or seldom");
	}
	e_put(14, 2);				/* the last 64th of a second is a little shorter than the others */
	e_put(13, 3);
	e_put(15, 5);
	part(999);
	while (e_get(13) & 4)
		;
	for (uint32_t t = 0; t < SECOND / 500; t += 16)
		twice("RTC-4513: asked just after the end of a second", t, t + 400);
	/* a file with nonsense in it: one digit is no digit, or all.  Without a calendar the date is only memory */
	for (int i = 0; i < 15; i++) {
		static const uint8_t good[16] = { 9, 5, 9, 5, 3, 2, 9, 2, 2, 0, 6, 9, 4, 2, 0, 4 }, wrong[12] = { 10, 6, 10, 6, 4, 3, 10, 3, 13, 1, 10, 10 };

		snes_power();
		memcpy(sn.chip + chip->clock_at, good, 16);
		if (i < 12)
			sn.chip[chip->clock_at + (unsigned)i] = wrong[i];
		else if (i > 12)
			memset(sn.chip + chip->clock_at, i == 13 ? 0 : 255, 16);
		is("RTC-4513: a file with nonsense in it: the time was lost (ours)", e_get(1), i == 12 || i == 9 ? 5 : 8);
		is("RTC-4513: a file with nonsense in it: the day (ours)", e_get(6), i == 12 || i == 9 ? 9 : 1);
		if (i > 5 && i < 12 && i != 9) {
			snes_power();
			memcpy(sn.chip + chip->clock_at, good, 16);
			sn.chip[chip->clock_at + (unsigned)i] = wrong[i];
			sn.chip[chip->clock_at + 13] = 0;
			is("RTC-4513: any date without a calendar", e_get(i), wrong[i]);
		}
	}
	snes_power();
	memcpy(old, sn.chip + chip->clock_at, 16);
	later(1000);
	is("RTC-4513: a clock that nobody sets needs no new file", memcmp(old, sn.chip + chip->clock_at, 16), 0);
}

/* ---------------------------------------------------------------- dates, for both clocks */

static void test_dates(void)
{
	unsigned kind, seconds, na, nb, count = 0;
	const uint8_t *a, *b;
	uint8_t *from = record;

	for (int which = 0; which < 2; which++) {
		record = from;
		if (which) {
			begin(1, 0xf9, 3, 5 * MB);
			e_put(15, 4);
			e_put(14, 1);
			e_put(13, 2);
		} else
			begin(1, 0x55, 3, MB);
		while (next(&kind, &seconds, &a, &na, &b, &nb)) {
			char t[16] = "", u[16] = "";
			int year;

			memcpy(t, a, 15);
			memcpy(u, b, 15);
			year = (t[0] - '0') * 1000 + (t[1] - '0') * 100 + (t[2] - '0') * 10 + t[3] - '0';
			if (which && year % 100 == 0 && year % 400)	/* it knows only two digits, and 00 is a leap year */
				continue;
			if (!which && year >= 2300)	/* a D or an E as the century cannot be told: they are commands */
				continue;
			count++;
			if (which) {
				e_set(t);
				later(seconds);
				if (u[2] == '0' && u[3] == '0' && t[3] != '0')
					continue;
				e_is("RTC-4513: a date", u);
			} else {
				s_set(t);
				if (seconds > 1000)
					later(seconds - seconds / 3), later(seconds / 3);
				else
					later(seconds);
				s_is("S-RTC: a date", u);
			}
		}
	}
	is("enough dates", count > 150, 1);
}

int main(int argc, char **argv)
{
	FILE *f = argc > 1 ? fopen(argv[1], "rb") : NULL;

	if (!f || (file_size = fread(file, 1, sizeof(file), f)) == 0) {
		printf("test/rare.c wants the file of test/rare.py\n");
		return 1;
	}
	fclose(f);
	test_obc1();
	test_srtc();
	record = file;
	test_sdd1();
	record = file;
	test_unpacking();
	test_dates();
	test_spc7110_map();
	test_direct();
	test_arithmetic();
	test_rtc4513();
	printf("rare chips: %d checks, %d wrong\n", checks, bad);
	return bad != 0;
}
