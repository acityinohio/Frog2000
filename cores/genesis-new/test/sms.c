/* SPDX-License-Identifier: MIT
 *
 * sms.c: checks ../sms.c, ../vdp4.c and ../painter4.c, the Master System and the Game Gear around their Z80.  Cartridge
 * and sound are small stand-ins that write down what they are asked.  The rules of ports, counters, interrupts and
 * status are tried one by one; lines of the picture with random memory and registers are compared with a second
 * formulation that knows no lines and no characters, only "what is at dot x, y".
 * Returns 1 if anything is wrong.  sms_mutants.txt has mistakes that it must find.
 *
 *   cc -std=gnu11 -O2 -Wall -Wextra -o sms sms.c && ./sms
 *
 * With -DSIMPLE_PICTURE it takes ../picture4.c and the others as they are without FAST_PICTURE.
 *
 * Written from: ../facts/sms.md; the number of the fact stands with each check.  "own" is what the heads of the three
 * files decided by themselves: such a check only keeps it as it is.
 * No source of an emulator was read for it.
 */
#include <stdio.h>
#include <stdlib.h>
#ifndef SIMPLE_PICTURE
#undef FAST_PICTURE
#define FAST_PICTURE
#endif
#include "../sms.c"
#include "../vdp4.c"
#ifdef SIMPLE_PICTURE
#include "../picture4.c"
#else
#include "../painter4.c"
#endif

/* ---- stand-ins ---- */
md_t md;
cart_t cart;
#ifdef md_picture			/* with FAST_PICTURE it lies in something else (md.h) */
struct md_shown md_shown;
#else
uint16_t md_picture[LINES_MOST][320];
#endif
uint16_t md_width, md_lines;
uint16_t md_rgb[3][16];			/* plain steps: then md_picture is the same with FAST_PICTURE */
uint8_t md_blind;
void (*md_trace)(void);

static uint8_t rom[0xc000];
static struct { unsigned n, address, value; } wrote;
static struct { unsigned n, value; uint32_t clock, sound; } psg;
static uint32_t sound_at;
static unsigned powered;
void cart_power(void) { powered++; }
uint8_t cart_sms_read(uint16_t a) { return rom[a]; }
void cart_sms_write(uint16_t a, uint8_t v)
{
	wrote.n++;
	wrote.address = a;
	wrote.value = v;
}
void sound_power(void) { sound_at = 0; powered += 16; }
void sound_to(uint32_t clock) { sound_at = clock; }
void sound_psg(uint8_t v, uint32_t now)
{
	sound_at = now;
	psg.n++;
	psg.value = v;
	psg.clock = md.clock;
	psg.sound = sound_at;
}

/* ---- helpers ---- */
static unsigned checks, failed, group_checks, group_failed;
static void check(const char *what, unsigned got, unsigned want)
{
	group_checks++;
	if (got == want)
		return;
	if (group_failed++ < 12)
		printf("  wrong: %s: %x, not %x\n", what, got, want);
}
static void group(const char *name)
{
	printf("%-34s %6u checks, %u wrong\n", name, group_checks, group_failed);
	checks += group_checks;
	failed += group_failed;
	group_checks = group_failed = 0;
}
static uint32_t seed = 1;
static uint32_t any(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}
static unsigned chance(unsigned n) { return (any() >> 8) % n; }	/* 0 to n - 1; always the same row */
static uint8_t *video(void) { return (uint8_t *)md.vram; }
/* The painter paints, and looks at the sprites, when it is asked to, and what this test writes into md itself is news
 * to it */
static void look(void) { PICTURE(painter4_finish()); }
static void news(void) { PICTURE(painter4_loaded()); }
static void line(unsigned y)
{
	news();
	md.vdp.line = (uint16_t)y;
	md.vdp.flags = 0;			/* as at the start of a line */
	picture4_line(y);
	look();
}

static void power(unsigned machine, unsigned pal, unsigned overseas)
{
	memset(&cart, 0, sizeof(cart));
	cart.machine = (uint8_t)machine;
	cart.pal = (uint8_t)pal;
	cart.overseas = (uint8_t)overseas;
	cart.first_chip = machine == MASTER_SYSTEM && !overseas;
	memset(rom, 0, sizeof(rom));
	memset(&wrote, 0, sizeof(wrote));
	memset(&psg, 0, sizeof(psg));
	memset(&md, 0x55, sizeof(md));		/* nothing of what was there may count */
	sms_power();
}
static void control(unsigned first, unsigned second)
{
	vdp4_write(1, (uint8_t)first);
	vdp4_write(1, (uint8_t)second);
}
static void set(unsigned reg, unsigned v) { control(v, 0x80 | reg); }
/* the clock at the start of a line (dot counter F4) of picture number n, the first after power on is 0 */
static uint32_t at(unsigned n, unsigned line) { return (n * (cart.pal ? 313 : 262) + line) * 3420; }
/* 1 if a is b or up to 30 clocks of the processor away: a picture ends behind an instruction */
static unsigned near(uint32_t a, uint32_t b) { return a - b + 30 * 15 <= 60 * 15; }
static void go(uint32_t clock)
{
	md.clock = clock;
	vdp4_to(clock);
}

/* ---- power on, memory, clocks ---- */
static void start(void)
{
	static const uint8_t registers[11] = { 0x36, 0xa0, 0xff, 0xff, 0xff, 0xff, 0xfb, 0, 0, 0, 0xff };
	static const uint8_t gear[7] = { 0xc0, 0x7f, 0xff, 0x00, 0xff, 0x00, 0xff };
	unsigned dirt = 0;

	powered = 0;
	power(MASTER_SYSTEM, 0, 1);
	check("cartridge and sound, too", powered, 17);
	check("C000 has what is in port 3E (2.22)", md.zram[0], 0xab);
	check("port 3E (2.22)", md.ports[P_3E], 0xab);
	for (unsigned i = 1; i < sizeof(md.zram); i++)
		dirt |= md.zram[i];
	for (unsigned i = 0; i < 0x4000; i++)
		dirt |= video()[i];
	check("the rest of the memory (own)", dirt, 0);
	check("stack (2.5, 2.23)", md.z80.sp, 0xdff0);
	check("the Z80 after its reset (z80.h)", md.z80.af, 0xffff);
	check("interrupt mode (2.16)", md.z80.im, 1);
	check("no interrupts", md.z80.iff1, 0);
	check("first instruction (2.14)", md.z80.pc, 0);
	for (unsigned i = 0; i < 11; i++)
		check("register of the picture chip (2.16)", md.vdp.reg[i], registers[i]);
	check("both sides on", md.psg.stereo, 0xff);
	check("battery memory stays", md.sram[0], 0x55);
	check("the clock starts", md.clock, 0);

	power(GAME_GEAR, 0, 1);
	for (unsigned i = 0; i < 7; i++)
		check("Game Gear port (12.8)", port_read(i), gear[i]);
	for (unsigned i = 0; i < 2; i++)
		check("Game Gear register 0, 1 (5.3)", md.vdp.reg[i], 0);
	for (unsigned i = 7; i < 10; i++)
		check("Game Gear register 7 to 9 (5.3)", md.vdp.reg[i], 0);
	check("Game Gear: both sides on (12.2)", md.psg.stereo, 0xff);
	group("power on");
}

static void run(unsigned instructions)
{
	while (instructions--)
		z80_step(&md.z80);
}
static void memory(void)
{
	/* LD A,12  LD (C123),A  LD (FFFE),A  LD A,(E123)  LD (4001),A  LD A,(BFFF)  PUSH AF  OUT (7F),A  IN A,(BF) */
	static const uint8_t code[] = { 0x3e, 0x12, 0x32, 0x23, 0xc1, 0x32, 0xfe, 0xff, 0x3a, 0x23, 0xe1, 0x32, 0x01,
		0x40, 0x3a, 0xff, 0xbf, 0xf5, 0xd3, 0x7f, 0xdb, 0xbf };
	uint32_t before;
	unsigned wrong = 0;

	power(MASTER_SYSTEM, 0, 1);
	memcpy(rom, code, sizeof(code));
	rom[0xbfff] = 0x77;
	run(2);
	check("C123 (1)", md.zram[0x123], 0x12);
	check("the cartridge sees the write", wrote.address << 8 | wrote.value, 0xc12312);
	check("7 + 13 clocks", md.clock, 20 * 15);
	run(1);
	check("FFFE is work memory, too (2.2)", md.zram[0x1ffe], 0x12);
	check("and the cartridge sees it", wrote.address << 8 | wrote.value, 0xfffe12);
	md.zram[0x123] = 0x34;
	run(1);
	check("E123 is C123 (1)", md.z80.a, 0x34);
	run(1);
	check("a write to 4001 goes to the cartridge", wrote.address << 8 | wrote.value, 0x400134);
	check("and not into the work memory", md.zram[1], 0);
	run(1);
	check("BFFF comes from the cartridge", md.z80.a, 0x77);
	run(1);
	check("stack in the work memory", md.zram[0x1fef], 0x77);
	before = md.clock;
	run(1);
	check("OUT writes to the sound chip (11.1)", psg.n << 8 | psg.value, 0x177);
	check("at the end of its 11 clocks (own)", psg.clock - before, 11 * 15);
	check("the sound is there already", psg.sound, psg.clock);
	before = md.clock;
	run(1);
	check("IN takes 11 clocks", md.clock - before, 11 * 15);
	check("the port is BF, whatever A is (3.2)", md.z80.a & 0x1f, 0x1f);
	/* both ends of the work memory and its copy (1) */
	for (unsigned a = 0xbf00; a < 0x10000; a++) {
		uint8_t was = md.zram[a & 0x1fff], v = (uint8_t)(a * 7 + (a >> 8) + 1);

		bus_write((uint16_t)a, v);
		if (a < 0xc000)
			wrong += md.zram[a & 0x1fff] != was || bus_read((uint16_t)a, 3) != rom[a];
		else
			wrong += md.zram[a & 0x1fff] != v || bus_read((uint16_t)(a ^ 0x2000), 3) != v;
	}
	check("C000 to DFFF, and once more from E000 on (1)", wrong, 0);
	group("memory and clocks");
}

/* ---- ports ---- */
/* what a read of the port answered, by what it leaves or gives: V counter, H counter, data, status, DC, DD, nothing */
enum { NOTHING, V, H, DATA, STATUS, DC, DD, GEAR };
static unsigned who_reads(unsigned port)
{
	uint8_t v;

	/* line 0x12, held dot counter 34, waiting byte 56; the status clears "half", DC and DD follow the pads */
	md.ports[P_3E] = 0;
	md.ports[P_3F] = 0xff;
	md.vdp.hv = 0x34;
	md.vdp.ahead = 0x56;
	md.vdp.addr = 0;
	md.vdp.half = 1;
	md.pressed[0] = PAD_UP;
	md.pressed[1] = PAD_RIGHT;
	v = bus_in((uint16_t)(chance(256) << 8 | port));
	if (md.vdp.addr == 1)
		return v == 0x56 ? DATA : 99;
	if (!md.vdp.half)
		return v == 0x1f ? STATUS : 98;
	return v == 0x12 ? V : v == 0x34 ? H : v == 0xfe ? DC : v == 0xfd ? DD : v == 0xff ? NOTHING : 97;
}
enum { P3E = 20, P3F, SOUND, COMMAND, STEREO };
static unsigned who_writes(unsigned port)
{
	unsigned n = psg.n;

	md.ports[P_3E] = md.ports[P_3F] = md.psg.stereo = 0x11;
	md.vdp.addr = 0;
	md.vdp.half = 0;
	memset(md.ports + 1, 0x11, 6);
	bus_out((uint16_t)(chance(256) << 8 | port), 0x22);
	if (psg.n != n)
		return psg.value == 0x22 && psg.sound == md.clock ? SOUND : 97;
	if (md.vdp.half)
		return md.vdp.addr == 0x22 ? COMMAND : 96;
	if (md.vdp.addr == 1)
		return DATA;
	if (md.ports[P_3E] == 0x22)
		return P3E;
	if (md.ports[P_3F] == 0x22)
		return P3F;
	if (md.psg.stereo == 0x22)
		return sound_at == md.clock ? STEREO : 95;
	return port < 7 && md.ports[port] == 0x22 ? GEAR : NOTHING;
}
static void ports(void)
{
	char text[60];

	for (unsigned gear = 0; gear < 2; gear++) {
		const char *name = gear ? "Game Gear" : "Master System";

		power(gear ? GAME_GEAR : MASTER_SYSTEM, 0, 1);
		go(at(0, 0x12));
		for (unsigned port = 0; port < 256; port++) {
			unsigned odd = port & 1, range = port >> 6, in, out;

			/* facts 3.3 to 3.5 */
			in = range == 0 ? NOTHING : range == 1 ? V + odd : range == 2 ? DATA + odd : DC + odd;
			out = range == 0 ? P3E + odd : range == 1 ? SOUND : range == 2 ? odd ? COMMAND : DATA : NOTHING;
			if (gear) {
				if (range == 3 && port != 0xc0 && port != 0xc1 && port != 0xdc && port != 0xdd)
					in = NOTHING;
				if (port < 7) {
					in = NOTHING;
					out = port == 0 || port == 4 ? NOTHING : port == 6 ? STEREO : GEAR;
				}
			}
			md.clock = at(0, 0x12) + 100;
			if (!gear || port >= 7) {
				snprintf(text, sizeof(text), "%s, read of port %02X", name, port);
				/* on the Game Gear nobody is player 2, so DD is FF there */
				if (gear && port >= 0xc0 && in == DD)
					in = NOTHING;
				check(text, who_reads(port), in);
			}
			md.clock = at(0, 0x12) + 100;
			snprintf(text, sizeof(text), "%s, write to port %02X", name, port);
			check(text, who_writes(port), out);
		}
	}
	/* the Game Gear's own (12.2, 12.9) */
	power(GAME_GEAR, 0, 0);
	check("Japan", port_read(0), 0x80);
	md.pressed[0] = PAD_START;
	check("START is 0 (12.2)", port_read(0), 0x00);
	cart.overseas = cart.pal = 1;
	check("not Japan, PAL (10.7)", port_read(0), 0x60);
	port_write(1, 0x05);
	check("pins that are inputs read 1", port_read(1), 0x7f);
	port_write(2, 0xf0);
	check("outputs read what was written", port_read(1), 0x75);
	check("directions", port_read(2), 0xf0);
	port_write(3, 0x5a);
	check("the byte to send", port_read(3), 0x5a);
	port_write(5, 0xff);
	check("ready to send, nothing came", port_read(5), 0xf8);
	power(GAME_GEAR, 0, 1);
	port_write(2, 0);
	check("pins that nobody has written (12.8)", port_read(1), 0x7f);
	md.vdp.hv = 0x5555;
	port_write(7, 0x55);
	check("07 is not one of them but 3F (3.5)", md.ports[P_3F] << 8 | (vdp4_read(3) != 0x55), 0x5501);
	check("and nobody answers there", port_read(7), 0xff);
	group("ports");
}

static void controllers(void)
{
	/* part 10.1 */
	static const struct { uint16_t pad; uint8_t bit1, port2, bit2; } b[] = {
		{ PAD_UP, 0, 0, 6 }, { PAD_DOWN, 1, 0, 7 }, { PAD_LEFT, 2, 1, 0 }, { PAD_RIGHT, 3, 1, 1 },
		{ PAD_B, 4, 1, 2 }, { PAD_C, 5, 1, 3 } };

	power(MASTER_SYSTEM, 0, 1);
	check("DC, nothing pressed (10.1)", port_read(0xdc), 0xff);
	check("DD, nothing pressed (10.1, 10.15)", port_read(0xdd), 0xff);
	for (unsigned i = 0; i < 6; i++) {
		md.pressed[0] = b[i].pad;
		check("DC, pad 1", port_read(0xdc), 0xffu & ~(1u << b[i].bit1));
		check("DD, pad 1", port_read(0xdd), 0xff);
		md.pressed[0] = 0;
		md.pressed[1] = b[i].pad;
		check("DC, pad 2", port_read(0xdc), b[i].port2 ? 0xff : 0xffu & ~(1u << b[i].bit2));
		check("DD, pad 2", port_read(0xdd), b[i].port2 ? 0xffu & ~(1u << b[i].bit2) : 0xff);
		md.pressed[1] = 0;
	}
	md.pressed[0] = PAD_START | PAD_A | PAD_X | PAD_Y | PAD_Z | PAD_MODE;
	check("other buttons are not there", port_read(0xdc) << 8 | port_read(0xdd), 0xffff);
	md.pressed[0] = md.pressed[1] = PAD_B | PAD_UP;
	port_write(0x3e, 0xaf);
	check("3E bit 2: pads off (2.19)", port_read(0xdc) << 8 | port_read(0xdd), 0xffff);
	port_write(0x3e, 0xfb);
	check("the other bits of 3E do not matter", port_read(0xdc) << 8 | port_read(0xdd), 0xaefb);

	power(GAME_GEAR, 0, 1);
	md.pressed[0] = PAD_B | PAD_UP;
	md.pressed[1] = PAD_B | PAD_UP;
	port_write(0x3e, 0xff);
	check("Game Gear: one pad, and 3E does nothing (2.19, own)", port_read(0xdc) << 8 | port_read(0xdd), 0xeeff);

	power(MASTER_SYSTEM, 0, 0);
	check("Japan: all pins are inputs at power on (own)", port_read(0xdc) << 8 | port_read(0xdd), 0xffff);

	/* port 3F: level and direction (10.4, 10.13), country (10.14) */
	for (unsigned overseas = 0; overseas < 2; overseas++) {
		power(MASTER_SYSTEM, 0, overseas);
		for (unsigned v = 0; v < 256; v++) {
			/* in both halves: TR of socket 1, TH of 1, TR of 2, TH of 2 */
			unsigned level = overseas ? v >> 4 : 0, pins = level | (v & 15);

			port_write(0x3f, (uint8_t)v);
			md.pressed[0] = md.pressed[1] = 0;
			check("DC by port 3F", port_read(0xdc), 0xdf | (pins & 1) << 5);
			check("DD by port 3F", port_read(0xdd),
			      0x37 | (pins >> 2 & 1) << 3 | (pins >> 1 & 1) << 6 | (pins >> 3) << 7);
			md.pressed[0] = md.pressed[1] = PAD_C;
			check("button 2 pulls TR down", (port_read(0xdc) & 0x20) | (port_read(0xdd) & 8), 0);
		}
		port_write(0x3f, 0xf5);
		check("the usual question, high", port_read(0xdd) & 0xc0, overseas ? 0xc0 : 0);
		port_write(0x3f, 0x55);
		check("the usual question, low", port_read(0xdd) & 0xc0, 0);
	}
	group("pads and country");
}

/* ---- the ports of the picture chip ---- */
static void commands(void)
{
	unsigned wrong = 0;
	uint8_t *v;

	power(MASTER_SYSTEM, 0, 1);
	v = video();
	v[0x1234] = 0xa1;
	v[0x1235] = 0xa2;
	v[0x1236] = 0xa3;
	control(0x34, 0x12);
	check("command 00 fetches a byte at once (4.4)", md.vdp.ahead, 0xa1);
	check("and goes on (4.4)", md.vdp.addr, 0x1235);
	check("first read (4.4)", vdp4_read(0), 0xa1);
	check("second read", vdp4_read(0), 0xa2);
	check("address after them", md.vdp.addr, 0x1237);
	vdp4_write(0, 0x77);
	check("a write after command 00 goes to the address reached (4.14)", v[0x1237], 0x77);

	control(0x00, 0x50);
	check("command 01 fetches nothing (4.13)", md.vdp.ahead, 0x77);
	vdp4_write(0, 0x11);
	check("write (4.1)", v[0x1000], 0x11);
	check("what was written can be read next (4.13)", vdp4_read(0), 0x11);
	vdp4_write(0, 0x22);
	check("a read moves the address on, too (4.5)", v[0x1002] << 8 | v[0x1001], 0x2200);

	control(0xff, 0x7f);
	vdp4_write(0, 0x33);
	vdp4_write(0, 0x44);
	check("3FFF is followed by 0 (4.3)", v[0x3fff] << 8 | v[0], 0x3344);

	control(0, 0x40);
	for (unsigned i = 0; i < 0x4000; i++)
		vdp4_write(0, (uint8_t)(i * 7 + i / 256));
	for (unsigned i = 0; i < 0x4000; i++)
		wrong += v[i] != (uint8_t)(i * 7 + i / 256);
	check("all 16 KB written in one go (4.3)", wrong, 0);
	control(0, 0);
	for (unsigned i = 0; i < 0x4000; i++)
		wrong += vdp4_read(0) != (uint8_t)(i * 7 + i / 256);
	check("and read (4.4)", wrong, 0);

	control(0x99, 0x40);
	vdp4_write(1, 0x12);
	check("the first byte counts at once (4.12)", md.vdp.addr, 0x0012);
	vdp4_write(0, 0x55);
	check("so the data goes there", v[0x12], 0x55);
	vdp4_write(1, 0x40);
	vdp4_write(1, 0x41);
	check("access to the data makes the next byte the first one (4.2)", md.vdp.addr, 0x0140);
	vdp4_write(1, 0x40);
	(void)vdp4_read(0);
	vdp4_write(1, 0x50);
	check("a read of the data, too", md.vdp.half << 16 | md.vdp.addr, 0x10150);
	(void)vdp4_read(1);
	vdp4_write(1, 0x60);
	check("the status, too", md.vdp.half << 16 | md.vdp.addr, 0x10160);
	(void)vdp4_read(2);
	(void)vdp4_read(3);
	check("the counters do not", md.vdp.half, 1);
	vdp4_write(1, 0x40);

	for (unsigned r = 0; r < 16; r++)
		md.vdp.reg[r] = 0;
	for (unsigned r = 0; r < 16; r++)
		set(r, 0x30 + r);
	for (unsigned r = 0; r < 16; r++)
		check("registers 0 to 10, and no others (4.1, 4.6)", md.vdp.reg[r], r < 11 ? 0x30 + r : 0);
	control(0x5a, 0xb9);
	check("bits 5 and 4 do not matter (4.1)", md.vdp.reg[9], 0x5a);
	check("a register moves the address, too (4.14)", md.vdp.addr, 0x395a);
	vdp4_write(0, 0x66);
	check("a write then goes to the video memory (4.14)", v[0x395a], 0x66);

	control(0x05, 0xc0);
	vdp4_write(0, 0xff);
	vdp4_write(0, 0x1b);
	check("colours: 6 bits (4.9)", md.vdp.cram[5] << 8 | md.vdp.cram[6], 0x3f1b);
	v[7] = 0x71;
	check("a colour that was written can be read next (4.13)", vdp4_read(0), 0x1b);
	check("then comes the video memory (4.13)", vdp4_read(0), 0x71);
	control(0x1f, 0xc0);
	vdp4_write(0, 1);
	vdp4_write(0, 2);
	check("31 is followed by 0 (4.3)", md.vdp.cram[31] << 8 | md.vdp.cram[0], 0x102);
	control(0x25, 0xff);
	vdp4_write(0, 9);
	check("only 5 bits of the address count (4.3)", md.vdp.cram[5], 9);

	power(GAME_GEAR, 0, 1);
	control(0x20, 0xc0);
	vdp4_write(0, 0xff);
	check("the even byte waits (4.10)", md.vdp.cram[16], 0);
	vdp4_write(0, 0x0f);
	check("until the odd one comes (4.10)", md.vdp.cram[16], 0x0fff);
	vdp4_write(0, 0x21);
	vdp4_write(0, 0xf3);
	check("blue, green, red; 12 bits", md.vdp.cram[17], 0x0321);
	control(0x25, 0xc0);
	vdp4_write(0, 0x05);
	check("an odd byte alone takes the one kept last (4.10)", md.vdp.cram[18], 0x0521);
	control(0x3f, 0xc0);
	vdp4_write(0, 0x06);
	vdp4_write(0, 0xab);
	vdp4_write(0, 0x07);
	check("63 is followed by 0 (4.3)", md.vdp.cram[31] << 16 | md.vdp.cram[0], 0x62107ab);
	group("commands and data");
}

/* ---- counters ---- */
static void counters(void)
{
	/* fact 6.21: the values of one picture, one after the other; 100 stands for a second 00 */
	static const struct { uint8_t pal; uint8_t r1; unsigned from1, to1, from2, to2, lines; } t[] = {
		{ 0, 0x00, 0, 0xda, 0xd5, 0xff, 262 }, { 0, 0x10, 0, 0xea, 0xe5, 0xff, 262 },
		{ 0, 0x08, 0, 0x105, 1, 0, 262 },		/* 240 lines at 60 Hz: no jump (own) */
		{ 1, 0x00, 0, 0xf2, 0xba, 0xff, 313 }, { 1, 0x10, 0, 0x102, 0xca, 0xff, 313 },
		{ 1, 0x08, 0, 0x10a, 0xd2, 0xff, 313 },
		{ 0, 0x18, 0, 0xda, 0xd5, 0xff, 262 },		/* both bits: 192 lines (5.7) */
	};
	unsigned was;

	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {
		unsigned n = 0;

		power(MASTER_SYSTEM, t[i].pal, 1);
		set(1, t[i].r1);
		for (unsigned v = t[i].from1; v <= t[i].to1; v++, n++)
			for (unsigned end = 0; end < 2; end++) {	/* the first and the last clock of the line */
				md.clock = at(1, n) + end * 3419;
				check("line counter (6.21)", vdp4_read(2), v & 0xff);
			}
		for (unsigned v = t[i].from2; v <= t[i].to2; v++, n++) {
			md.clock = at(1, n);
			check("line counter after the jump (6.21)", vdp4_read(2), v);
		}
		check("lines of a picture (6.24)", n, t[i].lines);
		md.clock = at(1, n);
		check("and from the start", vdp4_read(2), 0);
	}
	/* the height needs mode 4 and both lower bits of register 0 (5.7), and no other bit of the two */
	for (unsigned i = 0; i < 64; i++)
		for (unsigned r0 = i & 7, r1 = 0; r1 < 0x20; r1 += 8) {
			power(MASTER_SYSTEM, 0, 1);
			set(0, r0 | (chance(32) << 3));
			set(1, r1 | (chance(256) & 0xe7));
			check("the height changes only at the top (own)", md.vdp.lines, 192);
			go(at(1, 0));
			check("height (5.7)", md.vdp.lines, r0 < 6 ? 192 : r1 == 0x10 ? 224 : r1 == 8 ? 240 : 192);
		}

	/* dot counter: F4 to FF, 00 to 93, E9 to F3, two dots each (6.6, 6.8, 6.22) */
	power(MASTER_SYSTEM, 0, 1);
	was = 0xf4;
	for (unsigned step = 0; step < 171; step++) {
		for (unsigned end = 0; end < 2; end++) {
			md.clock = at(3, 7) + step * 20 + end * 19;
			port_write(0x3f, 0xff);		/* both pins of the pads up ... */
			md.vdp.hv = 0x5555;
			port_write(0x3f, step & 1 ? 0xdd : 0x77);	/* ... and one of them down */
			check("dot counter (6.6)", vdp4_read(3), was);
		}
		was = was == 0xff ? 0 : was == 0x93 ? 0xe9 : was + 1;
	}
	check("171 steps (6.2)", was, 0xf4);
	md.clock += 1000;
	check("it stands still between two pulses (6.22)", vdp4_read(3), 0xf3);
	port_write(0x3f, 0x77);
	check("without a change of a pin, too", vdp4_read(3), 0xf3);
	port_write(0x3f, 0x66);
	check("the other pins do not matter", vdp4_read(3), 0xf3);
	port_write(0x3f, 0xff);
	check("a pin that goes up counts, too (own)", vdp4_read(3) != 0xf3, 1);
	group("line and dot counter");
}

/* ---- lines, interrupts, status ---- */
static void line_interrupt(void)
{
	/* Sega's example, GG 24-25, facts 6.14, 6.15 and 7.7: what the routine writes after the requests */
	static const struct { uint8_t line; int r10, r8; } does[] = { { 10, 0, -1 }, { 22, -1, 3 }, { 23, -1, 5 },
		{ 24, 92, 7 }, { 25, 0, -1 }, { 118, -1, 9 }, { 119, -1, 11 } };
	unsigned n = 0;

	power(GAME_GEAR, 0, 1);
	go(at(0, 200));
	(void)vdp4_read(1);
	set(0, 0x16);
	set(1, 0x40);
	set(10, 11);
	for (unsigned line = 0; line < 121; line++) {
		go(at(1, line));
		if (line == 24 || line == 25 || line == 26 || line == 119 || line == 120)
			check("scroll of the line (7.7)", md.vdp.scroll_x,
			      line == 24 ? 3 : line == 25 ? 5 : line == 120 ? 9 : 7);
		if (!vdp4_interrupt())
			continue;
		if (n < 7) {
			check("request after line (6.15)", line - 1, does[n].line);
			check("F is not set (6.13)", vdp4_read(1) >> 7, 0);
			check("the status takes the request back (6.18)", vdp4_interrupt(), 0);
			if (does[n].r10 >= 0)
				set(10, (unsigned)does[n].r10);
			if (does[n].r8 >= 0)
				set(8, (unsigned)does[n].r8);
			if (n == 6)
				set(0, 0x06);
		}
		n++;
	}
	check("seven requests (6.15)", n, 7);

	/* every value of register 10: 193 lines count (6.14), so the last request can come at C0 */
	for (unsigned high = 0; high < 2; high++)
		for (unsigned r = 0; r < 256; r++) {
			unsigned lines = high ? 224 : 192, first = 999, last = 999;

			power(MASTER_SYSTEM, high, 1);
			set(1, high ? 0x10 : 0);
			set(10, r);
			go(at(1, 0) - 1);
			(void)vdp4_read(1);
			n = 0;
			for (unsigned line = 0; line < (high ? 313 : 262); line++) {
				go(at(1, line) - 1);
				check("no request before", md.vdp.hint, 0);
				go(at(1, line));
				if (md.vdp.hint) {
					n++;
					last = line;
					if (first == 999)
						first = line;
				}
				(void)vdp4_read(1);
			}
			check("requests in a picture (6.14)", n, (lines + 1) / (r + 1));
			check("the first one (6.14)", first, r <= lines ? r : 999);
			check("the last one (6.14)", last, r <= lines ? (lines + 1) / (r + 1) * (r + 1) - 1 : 999);
		}
	/* noted without being allowed (6.25), and a new value counts only after the next one */
	power(MASTER_SYSTEM, 0, 1);
	set(10, 20);
	set(0, 0x06);
	go(at(1, 5));
	(void)vdp4_read(1);
	set(10, 2);
	go(at(1, 20) - 1);
	check("no request yet (6.14)", md.vdp.hint, 0);
	go(at(1, 20));
	check("not allowed (6.11)", vdp4_interrupt(), 0);
	set(0, 0x16);
	check("allowed later, it comes at once (6.25)", vdp4_interrupt(), 1);
	set(0, 0x06);
	check("and can be stopped again", vdp4_interrupt(), 0);
	(void)vdp4_read(1);
	go(at(1, 23) - 1);
	check("three lines more", md.vdp.hint, 0);
	go(at(1, 23));
	check("then the new value counts", md.vdp.hint, 1);
	group("line interrupt");
}

static void frame_flag(void)
{
	static const struct { uint8_t pal, r1; unsigned line; } t[] = { { 0, 0, 0xc1 }, { 0, 0x10, 0xe1 },
		{ 0, 0x08, 0xf1 }, { 1, 0, 0xc1 }, { 1, 0x10, 0xe1 }, { 1, 0x08, 0xf1 } };

	for (unsigned i = 0; i < 6; i++) {
		power(MASTER_SYSTEM, t[i].pal, 1);
		set(1, t[i].r1);
		set(10, 0xff);
		go(at(1, 100));
		(void)vdp4_read(1);
		md.clock = at(1, t[i].line) - 1;
		check("F is not there yet (6.12)", vdp4_read(1), 0x1f);
		md.clock = at(1, t[i].line);
		check("line counter where F comes (6.12)", vdp4_read(2), t[i].line);
		check("not allowed (6.11)", vdp4_interrupt(), 0);
		set(1, t[i].r1 | 0x20);
		check("allowed (6.11)", vdp4_interrupt(), 1);
		set(0, 0x26);
		check("the other switch has nothing to do with it", vdp4_interrupt(), 1);
		check("status (6.4)", vdp4_read(1), 0x9f);
		check("read, and gone (6.18)", vdp4_interrupt() << 8 | vdp4_read(1), 0x1f);
		go(at(2, t[i].line) - 1);
		check("once in a picture", md.vdp.vint, 0);
		go(at(2, t[i].line));
		check("and again in the next one", md.vdp.vint, 1);
		go(at(4, 5));
		check("it stays (6.18)", vdp4_read(1), 0x9f);
	}
	for (unsigned v = 0; v < 256; v++) {		/* only this bit is the switch (6.11, 6.25) */
		md.vdp.reg[0] = md.vdp.reg[1] = (uint8_t)v;
		md.vdp.vint = 1;
		md.vdp.hint = 0;
		check("register 1 bit 5 is for F", vdp4_interrupt() != 0, v >> 5 & 1);
		md.vdp.vint = 0;
		md.vdp.hint = 1;
		check("register 0 bit 4 is for the lines", vdp4_interrupt() != 0, v >> 4 & 1);
	}
	/* scroll up is taken over at the top (7.5), the height as well */
	power(MASTER_SYSTEM, 0, 1);
	set(9, 100);
	go(at(1, 0) - 1);
	check("register 9 waits (7.5)", md.vdp.scroll_y, 0);
	go(at(1, 0));
	check("for the top (7.5)", md.vdp.scroll_y, 100);
	set(9, 50);
	go(at(1, 261));
	check("and changes in the picture do not count (7.5)", md.vdp.scroll_y, 100);
	set(8, 9);
	check("register 8 waits for the next line (7.7)", md.vdp.scroll_x, 0);
	go(at(2, 0));
	check("then both", md.vdp.scroll_x << 8 | md.vdp.scroll_y, 9 << 8 | 50);
	group("end of the picture");
}

/* n sprites on line 50, all on one place if together is set; their characters are full */
static void crowd(unsigned n, unsigned together)
{
	uint8_t *v = video();

	set(0, 0x06);
	set(1, 0x40);
	set(5, 0xff);
	set(6, 0xfb);
	memset(v, 0xff, 32);
	memset(v + 0x3f00, 0xe0, 64);
	for (unsigned i = 0; i < n; i++) {
		v[0x3f00 + i] = 49;
		v[0x3f80 + 2 * i] = (uint8_t)(together ? 80 : 10 * i);
		v[0x3f81 + 2 * i] = 0;
	}
	news();
}
static void sprite_flags(void)
{
	power(MASTER_SYSTEM, 0, 1);
	crowd(9, 0);
	go(at(0, 51) - 1);
	look();
	check("nothing in the status while line 50 is on its way (6.20)", md.vdp.over | md.vdp.hit, 0);
	md.clock = at(0, 51);
	check("a ninth sprite (6.4)", vdp4_read(1), 0x5f);
	check("gone (6.18)", vdp4_read(1), 0x1f);
	go(at(0, 58));
	check("the last line of the sprites", vdp4_read(1), 0x5f);
	go(at(0, 140));
	check("no more", vdp4_read(1), 0x1f);
	go(at(1, 40));
	check("F is there", md.vdp.vint, 1);
	go(at(1, 60));
	check("then the ninth is not noted (6.4)", vdp4_read(1), 0x9f);
	crowd(8, 0);
	go(at(2, 40));
	(void)vdp4_read(1);
	go(at(2, 60));
	check("eight are not too many (8.11)", vdp4_read(1), 0x1f);

	crowd(2, 1);
	go(at(3, 40));
	(void)vdp4_read(1);
	go(at(3, 51) - 1);
	look();
	check("touching is not in the status yet (6.20)", md.vdp.hit, 0);
	go(at(3, 51));
	check("two sprites touch (6.4)", vdp4_read(1), 0x3f);
	go(at(4, 60));
	check("that is noted with F, too (6.4)", vdp4_read(1), 0xbf);
	crowd(9, 1);
	go(at(4, 200));
	go(at(5, 200));
	crowd(0, 0);
	go(at(6, 100));
	check("the flags stay (6.18)", vdp4_read(1), 0xbf);
	crowd(9, 1);
	set(1, 0);
	go(at(6, 192));
	go(at(7, 60));
	check("no flags with the display off (8.18)", vdp4_read(1), 0x9f);

	/* the last line of the picture, and the one below it, which is not shown (own) */
	for (unsigned y = 190; y < 192; y++) {
		power(MASTER_SYSTEM, 0, 1);
		crowd(9, 1);
		memset(video() + 4, 0, 28);		/* only their first line has dots */
		memset(video() + 0x3f00, (int)y, 9);
		news();
		go(at(0, 192));
		check("flags of line 191", vdp4_read(1), y == 190 ? 0x7f : 0x1f);
		go(at(0, 200));
		check("only F after it", vdp4_read(1), 0x9f);
	}
	/* old modes: the number of the fifth sprite (9.9) */
	power(MASTER_SYSTEM, 0, 1);
	set(0, 0);
	set(1, 0x40);
	set(5, 0);
	set(6, 7);
	for (unsigned i = 0; i < 32; i++)
		video()[4 * i] = i % 3 == 1 ? 9 : 100;		/* sprites 1, 4, 7, 10, 13 on line 10 */
	news();
	go(at(0, 11));
	check("the fifth sprite and its number (9.9)", vdp4_read(1), 0x40 | 13);
	for (unsigned i = 1; i < 32; i++)
		video()[4 * i] = i % 6 == 2 ? 20 : i % 6 == 1 ? 40 : 100;	/* 26 on line 21, 25 on line 41 */
	news();
	go(at(1, 22));
	look();
	check("only the first number until the status is read (own)", md.vdp.over, 0x40 | 26);
	go(at(1, 0xc1));
	check("with F (6.4)", vdp4_read(1), 0xc0 | 26);
	go(at(2, 0xc1));
	set(0, 4);
	check("in mode 4 there is no number (own)", vdp4_read(1), 0xdf);
	group("flags of the sprites");
}

/* the moment at which a line is drawn (part 15), shown with the border colour of a picture that is off */
static void left_edge_of_a_line(void)
{
	power(MASTER_SYSTEM, 0, 1);
	md.vdp.cram[16] = 0x3f;
	news();
	md_picture[0][0] = 7;
	go(239);
	look();
	check("the first line of all is not there yet", md_picture[0][0], 7);
	go(240);
	look();
	check("and now it is", md_picture[0][0], 0xfff);
	power(GAME_GEAR, 0, 1);
	set(0, 0x06);
	for (unsigned i = 16; i < 32; i++)
		md.vdp.cram[i] = (uint16_t)i;
	news();
	set(7, 1);
	go(at(0, 30) + 239);
	set(7, 2);
	go(at(0, 31) + 240);
	set(7, 3);
	go(at(0, 190));
	look();
	/* lines 29 to 32 of the picture are 5 to 8 of the screen */
	check("dot 0 is 24 dots behind the start of the line (6.23)", md_picture[5][0] << 8 | md_picture[6][0], 0x1112);
	check("what comes at dot 0 is too late", md_picture[7][0] << 8 | md_picture[8][0], 0x1213);
	go(at(0, 191) + 239);
	check("the last line is not there yet", md.vdp.frame_done, 0);
	go(at(0, 191) + 240);
	check("and now the picture is done", md.vdp.frame_done, 1);

	/* scroll sideways comes from the start of the line (7.7): character 1 is full and stands in column 6 only */
	power(GAME_GEAR, 0, 1);
	set(0, 0x06);
	set(1, 0x40);
	md.vdp.cram[1] = 7;
	memset(video() + 0x3f00, 0xe0, 64);
	for (unsigned i = 0; i < 0x700; i += 2)
		video()[0x3800 + i] = (i & 63) != 12;	/* empty is character 0, in column 6 */
	for (unsigned y = 0; y < 8; y++)
		video()[32 + 4 * y] = 0xff;
	news();
	go(at(0, 40) - 1);
	set(8, 8);
	go(at(0, 41));
	set(8, 16);
	go(at(0, 43));
	look();
	check("line 39: not yet", md_picture[15][0] << 8 | md_picture[15][8], 0x007);
	check("line 40: one column to the right", md_picture[16][0] << 8 | md_picture[16][8], 0x700);
	check("line 41: written one moment too late", md_picture[17][0] << 8 | md_picture[17][8], 0x700);
	check("line 42", md_picture[18][8] << 8 | md_picture[18][16], 0x700);
	group("moments in a line");
}

/* ---- the machine as a whole ---- */
static unsigned traced;
static void trace(void) { traced++; }

static void frames(void)
{
	/* 0000: IM 1; EI; HALT; JR back to the EI.  0038: IN A,(7E); LD HL,(C100); LD (HL),A; INC L; IN A,(BF);
	 * LD (HL),A; INC L; LD (C100),HL; EI; RET.  0066: PUSH HL; LD HL,C200; INC (HL); POP HL; RETN */
	static const uint8_t main0[] = { 0xed, 0x56, 0xfb, 0x76, 0x18, 0xfc };
	static const uint8_t irq[] = { 0xdb, 0x7e, 0x2a, 0x00, 0xc1, 0x77, 0x2c, 0xdb, 0xbf, 0x77, 0x2c, 0x22, 0x00,
		0xc1, 0xfb, 0xc9 };
	static const uint8_t nmi[] = { 0xe5, 0x21, 0x00, 0xc2, 0x34, 0xe1, 0xed, 0x45 };
	uint32_t before;

	power(MASTER_SYSTEM, 0, 1);
	memcpy(rom, main0, sizeof(main0));
	memcpy(rom + 0x38, irq, sizeof(irq));
	memcpy(rom + 0x66, nmi, sizeof(nmi));
	md.zram[0x101] = 0xc3;
	set(0, 0x16);
	set(1, 0x20);
	set(10, 99);
	md_trace = trace;
	sms_frame();
	md_trace = NULL;
	check("somebody looks on before each instruction", traced > 1000, 1);
	check("the picture ends with the drawing of line 191", md.vdp.line, 191);
	check("size", md_width << 16 | md_lines, 256 << 16 | 192);
	check("the sound is there", sound_at, md.clock);
	before = md.clock;
	sms_frame();
	check("a picture has 59736 clocks (6.3)", near(md.clock - before, 59736 * 15), 1);
	/* C300: the pairs line counter, status.  Register 10 becomes 99 at the first load after line 192 only */
	check("requests: end of the picture", md.zram[0x300] << 8 | md.zram[0x301], 0xc19f);
	check("requests: line 99", md.zram[0x302] << 8 | md.zram[0x303], 0x631f);
	sms_frame();
	check("requests: the next end", md.zram[0x304] << 8 | md.zram[0x305], 0xc19f);
	check("requests: the next line", md.zram[0x306] << 8 | md.zram[0x307], 0x631f);
	check("no others", md.zram[0x100], 8);
	check("no NMI", md.zram[0x200], 0);
	for (unsigned i = 0; i < 3; i++) {
		md.pressed[0] = PAD_START;
		sms_frame();
	}
	check("PAUSE: one NMI for each press (10.3)", md.zram[0x200], 1);
	md.pressed[0] = 0;
	sms_frame();
	md.pressed[0] = PAD_START;
	sms_frame();
	check("PAUSE again", md.zram[0x200], 2);
	md.sram[5] = 0x66;
	sms_reset();
	check("reset is power on (own)", md.z80.pc << 8 | md.zram[0x200], 0);
	check("but the battery memory stays", md.sram[5], 0x66);

	power(GAME_GEAR, 0, 1);
	memcpy(rom, main0, sizeof(main0));
	memcpy(rom + 0x38, irq, sizeof(irq));
	memcpy(rom + 0x66, nmi, sizeof(nmi));
	sms_frame();
	md.pressed[0] = PAD_START;
	sms_frame();
	check("START of the Game Gear is no NMI (10.3)", md.zram[0x200], 0);
	check("size of the Game Gear (12.1)", md_width << 16 | md_lines, 160 << 16 | 144);

	/* 240 lines, 50 pictures a second */
	power(MASTER_SYSTEM, 1, 1);
	set(1, 0x08);
	sms_frame();
	sms_frame();
	check("size with 240 lines", md_width << 16 | md_lines, 256 << 16 | 240);
	before = md.clock;
	sms_frame();
	check("a picture has 71364 clocks (6.4)", near(md.clock - before, 71364 * 15), 1);
	set(1, 0x10);
	sms_frame();
	check("size with 224 lines", md_width << 16 | md_lines, 256 << 16 | 224);
	/* a spoiled state must not write beside the picture (own) */
	md.vdp.lines = 255;
	md.vdp.line = 5000;
	vdp4_loaded();
	check("a spoiled state", md.vdp.lines << 16 | md.vdp.line, 192 << 16);
	for (unsigned i = 0; i < 9; i++) {
		static const struct { uint16_t lines, line; uint8_t event; uint16_t next, now, good; } t[9] = {
			{ 240, 312, 0, 3420, 3419, 1 }, { 240, 313, 0, 3420, 0, 0 },	/* one line too many */
			{ 192, 191, 1, 240, 239, 1 }, { 192, 192, 1, 240, 0, 0 },	/* it is not shown */
			{ 192, 20, 2, 240, 0, 0 },					/* nothing that can happen */
			{ 192, 20, 1, 3420, 0, 0 }, { 192, 20, 0, 240, 0, 0 },		/* at another time than it can */
			{ 192, 20, 1, 240, 240, 0 }, { 192, 20, 0, 3420, 3420, 0 }	/* or it should have been already */
		};

		md.vdp.lines = (uint8_t)t[i].lines;
		md.vdp.line = t[i].line;
		md.vdp.event = t[i].event;
		md.vdp.line_at = md.clock - t[i].now;
		md.vdp.next = md.vdp.line_at + t[i].next;
		vdp4_loaded();
		check("a good state, or one line too many, or a time that cannot be",
		      md.vdp.lines << 16 | md.vdp.line << 4 | md.vdp.event,
		      t[i].lines << 16 | (t[i].good ? t[i].line << 4 | t[i].event : 1));
	}
	for (unsigned i = 0; i < 4; i++) {	/* a picture would end after many seconds */
		*(i == 0 ? &md.vdp.next : i == 1 ? &md.vdp.line_at : &md.clock) += i == 3 ? 3u << 30 : 1u << 30;
		vdp4_loaded();
		before = md.clock;
		sms_frame();
		check("clocks that do not fit", md.clock - before < 313 * 3420 && md.clock - md.vdp.line_at < 3420, 1);
	}
	group("frames");
}

static uint32_t sum(const void *p, size_t n)
{
	const uint8_t *b = p;
	uint32_t h = 2166136261u;

	while (n--)
		h = (h ^ *b++) * 16777619u;
	return h;
}

/* fills memory, colours and registers by chance, with many zeros in the characters and sprites near line y */
static void noise(unsigned y)
{
	uint8_t *v = video();
	unsigned sparse = chance(4);

	for (unsigned i = 0; i < 0x4000; i += 4) {
		uint32_t four = sparse ? any() & any() : any();

		memcpy(v + i, &four, 4);
	}
	for (unsigned i = 0; i < 32; i++)
		md.vdp.cram[i] = (uint16_t)chance(cart.machine == GAME_GEAR ? 4096 : 64);
	for (unsigned r = 0; r < 11; r++)
		md.vdp.reg[r] = (uint8_t)chance(256);
	md.vdp.reg[1] |= chance(8) ? 0x40 : 0;
	md.vdp.scroll_x = (uint8_t)chance(256);
	md.vdp.scroll_y = (uint8_t)chance(256);
	if (md.vdp.reg[0] & 4) {
		uint8_t *s = v + ((md.vdp.reg[5] & 0x7e) << 7);
		unsigned far = 1 + chance(5) * 20;

		for (unsigned i = 0; i < 64; i++) {
			s[i] = (uint8_t)(chance(150) ? y + 3 - chance(far) : 0xd0);
			if (!chance(3))
				s[0x80 + 2 * i] = (uint8_t)(chance(2) ? chance(20) : 255 - chance(20));
		}
	} else {
		uint8_t *s = v + ((md.vdp.reg[5] & 0x7f) << 7);

		for (unsigned i = 0; i < 32; i++) {
			s[4 * i] = (uint8_t)(chance(80) ? y + 3 - chance(100) : 0xd0);
			if (!chance(3))
				s[4 * i + 1] = (uint8_t)(chance(2) ? chance(60) : 255 - chance(20));
		}
	}
}

/* the clock runs over after 80 seconds (md.h): nothing may be different then.  Six pictures with both interrupts */
static uint32_t runs_over(uint32_t from)
{
	/* EI; HALT; INC (HL); JR back to the EI */
	static const uint8_t code[] = { 0xfb, 0x76, 0x34, 0x18, 0xfb };
	static const uint8_t irq[] = { 0xdb, 0xbf, 0x12, 0x13, 0xdb, 0x7e, 0x12, 0x13, 0xd3, 0x3f, 0xdb, 0x7f, 0x12,
		0x13, 0xc9 };	/* the status, the line counter (to port 3F, too), the dot counter to where DE points */

	power(MASTER_SYSTEM, 0, 1);
	memcpy(rom, code, sizeof(code));
	memcpy(rom + 0x38, irq, sizeof(irq));
	set(0, 0x16);
	set(10, 6);
	md.z80.d = 0xc1;
	md.z80.h = 0xc0;
	md.clock += from;
	md.vdp.line_at += from;
	md.vdp.next += from;
	for (unsigned i = 0; i < 6; i++)
		sms_frame();
	return sum(md.zram, sizeof(md.zram)) ^ (md.clock - from);
}

/* the machine does not notice whether somebody looks, in how many steps it is brought up to a clock, or that it was put
 * away and taken back */
static void same(unsigned machine)
{
	static md_t away;
	uint32_t seen[4], pictures[4], start_seed;

	for (unsigned way = 0; way < 4; way++) {
		uint32_t clock = 0;

		seed = 77;
		power(machine, 0, 1);
		noise(90);
		news();
		md_blind = way == 1;
		start_seed = seed;
		seen[way] = 0;
		memset(md_picture, 0, sizeof(md_picture));
		for (unsigned i = 0; i < 3000; i++) {
			unsigned what;

			seed = start_seed + i * 7919 + 1;
			chance(2);
			chance(2);
			clock += chance(1500);
			what = chance(20);
			if (way == 2)
				while (md.clock + 7 < clock)
					go(md.clock + 7);
			md.clock = clock;
			if (what < 3)
				seen[way] = seen[way] * 31 + vdp4_read(what);
			else if (what < 8)
				vdp4_write(0, (uint8_t)chance(256));
			else if (what < 10)
				set(chance(11), chance(256));
			else if (what < 12)
				control(chance(256), chance(256));
			if (way == 3 && i % 100 == 0) {		/* a state is a copy, taken when all are at one clock */
				go(clock);
				look();
				memcpy(&away, &md, sizeof(md));
				memset(&md, 0xaa, sizeof(md));
				memcpy(&md, &away, sizeof(md));
				vdp4_loaded();
			}
		}
		go(clock);
		look();
		seen[way] ^= sum(&md, offsetof(md_t, sram));
		pictures[way] = sum(md_picture, sizeof(md_picture));
	}
	md_blind = 0;
	check("blind (md.h)", seen[1], seen[0]);
	check("in small steps", seen[2], seen[0]);
	check("and the same picture", pictures[2], pictures[0]);
	check("with states", seen[3], seen[0]);
	check("and the same picture", pictures[3], pictures[0]);
	check("blind draws nothing", pictures[1] != pictures[0], 1);
}

/* ---- the picture, dot by dot ---- */
static unsigned bit(unsigned a, unsigned n) { return video()[a & 0x3fff] >> n & 1; }
/* dot x, y of character n, whose memory begins at 0 or 2000 (7.2) */
static unsigned character(unsigned from, unsigned n, unsigned x, unsigned y)
{
	unsigned colour = 0;

	for (unsigned plane = 4; plane--; )
		colour = colour * 2 + bit(from + n * 32 + y * 4 + plane, 7 - x);
	return colour;
}

/* the sprites on line y, in the order of their numbers, at most limit; returns whether there is one more, and which */
static int on_line(unsigned y, unsigned list[8], unsigned *n, unsigned limit, unsigned height)
{
	unsigned all = limit == 8 ? 64 : 32, step = limit == 8 ? 1 : 4;
	unsigned base = limit == 8 ? (md.vdp.reg[5] >> 1 & 63) * 256 : (md.vdp.reg[5] & 127) * 128u;

	*n = 0;
	for (unsigned i = 0; i < all; i++) {
		unsigned top = video()[base + i * step], in = 0;

		if (top == 208 && md.vdp.lines == 192)		/* 8.4, 8.15 */
			return -1;
		for (unsigned r = 0; r < height; r++)	/* it begins on line top + 1, 255 is followed by 0 (8.3, 8.5) */
			in |= (top + 1 + r) % 256 == y;
		if (!in)
			continue;
		if (*n == limit)
			return (int)i;
		list[(*n)++] = i;
	}
	return -1;
}

/* what is at dot x, y: number of the colour, 0 to 31; and into *hits how many sprites have a dot there */
static unsigned dot_mode4(int x, unsigned y, const unsigned *list, unsigned n, unsigned *hits)
{
	const uint8_t *r = md.vdp.reg;
	unsigned border = 16 + r[7] % 16, size = r[1] & 1 ? 2 : 1, sprite = 0, back = border, front = 0;
	unsigned scroll = r[0] >> 6 & 1 && y < 16 ? 0 : md.vdp.scroll_x;

	*hits = 0;
	for (unsigned i = 0; i < n; i++) {		/* 8.6 to 8.12 */
		unsigned base = (r[5] >> 1 & 63) * 256, s = list[i], name = video()[base + 129 + 2 * s], colour;
		int dx = x - video()[base + 128 + 2 * s] + (r[0] & 8 ? 8 : 0);
		unsigned dy = (y + 512 - video()[base + s] - 1) % 256 / size;

		if (dx < 0 || dx >= (int)(8 * size))
			continue;
		if (r[1] & 2)
			name = name / 2 * 2 + dy / 8;
		colour = character(r[6] & 4 ? 0x2000 : 0, name, (unsigned)dx / size, dy % 8);
		*hits += colour != 0;
		if (!sprite)
			sprite = colour;
	}
	if (r[0] >> 5 & 1 && x < 8)			/* 7.10 */
		return border;
	if ((unsigned)x >= scroll % 8) {		/* 7.12 */
		unsigned column = (256 + (unsigned)x - scroll) % 256, line = y, base, name, dx, dy;

		if (!(r[0] >> 7) || ((unsigned)x - scroll % 8) / 8 < 24)		/* 7.9 */
			line = (y + md.vdp.scroll_y) % (md.vdp.lines == 192 ? 224 : 256);	/* 7.4, 7.15 */
		base = (r[2] >> 1 & 7) * 0x800u;		/* 5.1 */
		if (md.vdp.lines != 192)
			base = (r[2] >> 2 & 3) * 0x1000u + 0x700;	/* 5.6 */
		if (cart.first_chip && md.vdp.lines == 192 && !(r[2] & 1))	/* 7.14 */
			line %= 128;
		name = base + line / 8 * 64 + column / 8 * 2;
		dx = bit(name + 1, 1) ? 7 - column % 8 : column % 8;
		dy = bit(name + 1, 2) ? 7 - line % 8 : line % 8;
		back = character(0, video()[name] + 256 * bit(name + 1, 0), dx, dy);
		front = back && bit(name + 1, 4);		/* 7.1, 8.13 */
		back += 16 * bit(name + 1, 3);
	}
	return sprite && !front ? 16 + sprite : back;
}

/* the same for the old modes (part 9): 0 to 15 */
static unsigned dot_old(int x, unsigned y, const unsigned *list, unsigned n, unsigned *hits)
{
	const uint8_t *r = md.vdp.reg;
	unsigned zoom = r[1] & 1 ? 2 : 1, size = r[1] & 2 ? 16 : 8, sprite = 0, colour, name;
	unsigned names = r[2] % 16 * 0x400u, characters = r[4] % 8 * 0x800u;
	unsigned row = y / 8, column = (unsigned)x / 8, line = y % 8;

	*hits = 0;
	for (unsigned i = 0; i < n; i++) {
		unsigned s = r[5] % 128 * 128u + 4 * list[i], from = r[6] % 8 * 0x800u, at = video()[s + 2];
		int dx = x - video()[s + 1] + (video()[s + 3] >> 7 ? 32 : 0) + (r[0] & 8 ? 8 : 0);
		unsigned dy = (y + 512 - video()[s] - 1) % 256 / zoom;

		if (dx < 0 || dx >= (int)(size * zoom))
			continue;
		if (size == 16)		/* upper left, lower left, upper right, lower right (9.8) */
			at = at / 4 * 4 + (unsigned)dx / zoom / 8 * 2 + dy / 8;
		if (!bit(from + at * 8 + dy % 8, 7 - (unsigned)dx / zoom % 8))
			continue;
		++*hits;
		if (!sprite)
			sprite = video()[s + 3] % 16;
	}
	if (x < 0 || x > 255)
		return 0;
	if (sprite)
		return sprite;
	if (r[1] & 0x10) {		/* text: 6 dots wide, from dot 6 (9.5) */
		colour = 0;
		if (x >= 6 && x < 246) {
			unsigned dot = (unsigned)x - 6;

			name = video()[names + row * 40 + dot / 6];
			colour = bit(characters + name * 8 + line, 7 - dot % 6) ? r[7] / 16 : r[7] % 16;
		}
	} else {
		name = video()[names + row * 32 + column];
		if (r[1] & 8) {		/* multicolour (9.4) */
			colour = video()[characters + name * 8 + row % 4 * 2 + line / 4];
			colour = x % 8 < 4 ? colour / 16 : colour % 16;
		} else {
			unsigned shape = characters + name * 8 + line, colours = r[3] * 64u + name / 8;

			if (r[0] & 2) {		/* Graphics II: a table for each third of the picture */
				unsigned here = y / 64 * 0x800 + name * 8 + line;

				shape = r[4] / 4 % 2 * 0x2000u + here;
				colours = r[3] / 128 * 0x2000u + here;
			}
			colour = video()[colours];
			colour = bit(shape, 7 - (unsigned)x % 8) ? colour / 16 : colour % 16;	/* 9.2 */
		}
	}
	return colour ? colour : r[7] % 16;		/* 9.6 */
}

/* part 9, the table of colours, red, green, blue; the last step is 15 for 255 */
static unsigned fixed_colour(unsigned n)
{
	static const uint8_t t[16][3] = { { 0, 0, 0 }, { 0, 0, 0 }, { 33, 200, 66 }, { 94, 219, 120 }, { 84, 86, 237 },
		{ 125, 118, 252 }, { 212, 81, 77 }, { 66, 236, 245 }, { 252, 85, 84 }, { 255, 121, 120 },
		{ 212, 192, 84 }, { 230, 205, 128 }, { 33, 175, 59 }, { 201, 92, 186 }, { 204, 204, 204 },
		{ 255, 255, 255 } };

	return (t[n][0] + 8u) / 17 | (t[n][1] + 8u) / 17 << 4 | (t[n][2] + 8u) / 17 << 8;
}
static unsigned on_screen(unsigned entry, unsigned mode4)
{
	unsigned c = md.vdp.cram[entry];

	if (cart.machine == GAME_GEAR)
		return c;
	return mode4 ? (c % 4) * 5 + (c / 4 % 4) * 5 * 16 + c / 16 * 5 * 256 : fixed_colour(entry % 16);
}

static unsigned lines_compared, sprites_seen, with_over, with_hit;
static unsigned compare(unsigned y)	/* returns the number of wrong dots */
{
	const uint8_t *r = md.vdp.reg;
	unsigned mode4 = r[0] >> 2 & 1, on = r[1] >> 6 & 1, list[8], n = 0, flags = 0, bad = 0;
	unsigned gear = cart.machine == GAME_GEAR, height = gear ? 144 : md.vdp.lines;
	unsigned top = (md.vdp.lines - height) / 2;
	int more = -1;

	if (on && mode4)
		more = on_line(y, list, &n, 8, (r[1] & 2 ? 16u : 8) * (r[1] & 1 ? 2 : 1));
	else if (on && !(r[1] & 0x10))
		more = on_line(y, list, &n, 4, (r[1] & 2 ? 16u : 8) * (r[1] & 1 ? 2 : 1));
	if (more >= 0)
		flags = 0x40 | (mode4 ? 0 : (unsigned)more);
	memset(md_picture, 0xee, sizeof(md_picture));
	line(y);
	for (int x = mode4 ? 0 : -40; x < (mode4 ? 256 : 290); x++) {
		unsigned hits = 0, want = 16 + r[7] % 16u;

		if (on)
			want = mode4 ? dot_mode4(x, y, list, n, &hits) : 16 + dot_old(x, y, list, n, &hits);
		if (hits > 1)
			flags |= 0x20;
		if (x < 0 || x > 255 || y < top || y >= top + height || (gear && (x < 48 || x > 207)))
			continue;
		bad += md_picture[y - top][gear ? x - 48 : x] != on_screen(want, mode4);
	}
	for (unsigned i = 0; i < 320 * LINES_MOST; i++) {	/* nothing beside it; the painter needs some room there */
#ifndef SIMPLE_PICTURE
		if (i % 320 >= (gear ? 160 : 256))
			continue;
#endif
		if (md_picture[i / 320][i % 320] != 0xeeee && (i / 320 != y - top || i % 320 >= (gear ? 160 : 256)))
			bad++;
	}
	lines_compared++;
	sprites_seen += n;
	with_over += more >= 0;
	with_hit += flags >> 5 & 1;
	check("flags of a line (8.11, 8.12, 9.9, 9.10)", md.vdp.flags, flags);
	return bad;
}

static void picture(void)
{
	static const struct { const char *name; unsigned machine, lines, r0, r1, japan, cases; } t[] = {
		{ "mode 4, 192 lines", MASTER_SYSTEM, 192, 4, 0, 0, 3000 },
		{ "mode 4, 224 lines", MASTER_SYSTEM, 224, 4, 0, 0, 1500 },
		{ "mode 4, 240 lines", MASTER_SYSTEM, 240, 4, 0, 0, 1500 },
		{ "mode 4, Japan", MASTER_SYSTEM, 192, 4, 0, 1, 600 },
		{ "mode 4, Japan, 224 lines", MASTER_SYSTEM, 224, 4, 0, 1, 300 },
		{ "mode 4, Game Gear", GAME_GEAR, 192, 4, 0, 0, 1500 },
		{ "mode 4, Game Gear, Japan", GAME_GEAR, 192, 4, 0, 1, 500 },
		{ "mode 4, Game Gear, 224", GAME_GEAR, 224, 4, 0, 0, 500 },
		{ "Graphics I", MASTER_SYSTEM, 192, 0, 0, 0, 1000 },
		{ "Graphics II", MASTER_SYSTEM, 192, 2, 0, 0, 1000 },
		{ "multicolour", MASTER_SYSTEM, 192, 0, 8, 0, 1000 },
		{ "text", MASTER_SYSTEM, 192, 0, 16, 0, 600 },
		{ "Graphics II, Game Gear", GAME_GEAR, 192, 2, 0, 0, 600 },
	};

	seed = 4;
	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {
		unsigned bad = 0;

		power(t[i].machine, 0, !t[i].japan);
		lines_compared = sprites_seen = with_over = with_hit = 0;
		for (unsigned k = 0; k < t[i].cases; k++) {
			unsigned y = chance(8) ? chance(t[i].lines) : chance(2) ? t[i].lines - 1 : 0;

			noise(y);
			md.vdp.lines = (uint8_t)t[i].lines;
			if (t[i].r0 & 4) {
				md.vdp.reg[0] |= 4;
			} else {	/* sprites were put for the other table: once more */
				uint8_t *s;

				md.vdp.reg[0] = (uint8_t)((md.vdp.reg[0] & ~6) | t[i].r0);
				md.vdp.reg[1] = (uint8_t)((md.vdp.reg[1] & ~0x18) | t[i].r1);
				s = video() + (md.vdp.reg[5] & 0x7f) * 128;
				for (unsigned n = 0; n < 32; n++)
					s[4 * n] = (uint8_t)(chance(80) ? y + 3 - chance(100) : 0xd0);
			}
			bad += compare(y);
		}
		check(t[i].name, bad, 0);
		if (t[i].r1 != 16) {	/* the cases must have in them what they are for */
			check("enough sprites", sprites_seen > t[i].cases, 1);
			check("enough lines with too many", with_over > t[i].cases / 20, 1);
			check("enough that touch", with_hit > t[i].cases / 20, 1);
		}
		printf("  %-24s %5u lines, %u sprites, %u too many, %u touch\n", t[i].name, lines_compared,
		       sprites_seen, with_over, with_hit);
	}
	/* the same colours mean something else on the other machine, and in the old modes */
	power(MASTER_SYSTEM, 0, 1);
	for (unsigned k = 0; k < 200; k++) {
		noise(50);
		md.vdp.lines = 192;
		for (unsigned way = 0; way < 6; way++) {
			cart.machine = way % 3 == 1 ? GAME_GEAR : MASTER_SYSTEM;
			md.vdp.reg[0] = (uint8_t)((md.vdp.reg[0] & ~4) | (way % 3 == 2 ? 0 : 4));
			check("other machine, other mode, same colours", compare(50), 0);
		}
	}
	group("picture, dot by dot");
}

/* some lines whose dots are worked out by hand, because the second formulation comes from the same head */
static void by_hand(void)
{
	/* GG 29, lines 44551111 and 87654321 */
	static const uint8_t example[8] = { 0x3f, 0x00, 0xf0, 0x00, 0x55, 0x66, 0x78, 0x80 };
	static const uint8_t dots[2][8] = { { 4, 4, 5, 5, 1, 1, 1, 1 }, { 8, 7, 6, 5, 4, 3, 2, 1 } };
	uint8_t *v;

	power(GAME_GEAR, 0, 1);
	v = video();
	for (unsigned i = 0; i < 32; i++)
		md.vdp.cram[i] = (uint16_t)(0x100 + i);
	md.vdp.reg[0] = 0x06;
	md.vdp.reg[1] = 0x40;
	memcpy(v + 32, example, 8);
	for (unsigned i = 0; i < 0x700; i += 2)
		v[0x3800 + i] = 2;		/* empty */
	memset(v + 0x3f00, 0xe0, 64);
	v[0x3800 + 3 * 64 + 6 * 2] = 1;		/* row 3, column 6: the first of the screen of the Game Gear (12.1) */
	for (unsigned y = 24; y < 26; y++) {
		line(y);
		for (unsigned x = 0; x < 8; x++)
			check("GG 29 (7.2)", md_picture[y - 24][x], 0x100u + dots[y - 24][x]);
		check("beside it (7.3)", md_picture[y - 24][8], 0x100);
	}
	md.vdp.scroll_x = 1;
	line(24);
	check("scroll 1 is one dot to the right (7.6)", md_picture[0][0] << 16 | md_picture[0][1], 0x1000104);
	md.vdp.scroll_x = 255;
	line(24);
	check("scroll 255 is one to the left (7.6)", md_picture[0][2] << 16 | md_picture[0][3], 0x1050101);
	md.vdp.scroll_x = 0;
	md.vdp.scroll_y = 1;
	line(24);
	check("scroll up (7.4)", md_picture[0][0], 0x108);

	/* a sprite with y = 23 begins on line 24, x = 48 is the left of the screen (8.3, 12.1) */
	md.vdp.scroll_y = 0;
	md.vdp.reg[6] = 0xfb;
	v[0x3f00] = 23;
	v[0x3f80] = 50;
	v[0x3f81] = 1;
	line(24);
	check("sprite, first dot, second palette (8.9)", md_picture[0][1] << 16 | md_picture[0][2], 0x1040114);
	check("and its last", md_picture[0][9] << 16 | md_picture[0][10], 0x1110100);
	v[0x3f00] = 24;
	line(24);
	check("not on the line before (8.3)", md_picture[0][2], 0x105);
	md_picture[0][0] = md_picture[143][0] = md_picture[144][0] = 7;
	line(23);
	line(168);
	check("lines 24 to 167 are the screen (12.1)", md_picture[0][0] << 16 | md_picture[144][0], 0x70007);
	line(167);
	check("the last one", md_picture[143][0] != 7, 1);
	line(24);
	/* over and under the background (8.13): there the background has the colours 5, 5, 1, 1 from dot 2 on */
	v[0x3f00] = 23;
	v[0x3800 + 3 * 64 + 6 * 2 + 1] = 0x10;
	line(24);
	check("a character in front (7.1)", md_picture[0][2] << 16 | md_picture[0][8], 0x1050111);

	power(MASTER_SYSTEM, 0, 1);
	md.vdp.reg[0] = 6;
	md.vdp.reg[7] = 0xf3;
	md.vdp.cram[0x13] = 0x1b;	/* blue 1, green 2, red 3 */
	md_picture[0][256] = 7;
	line(0);
	check("display off: border colour (5.5)", md_picture[0][0] << 16 | md_picture[0][255], 0x5af05af);
	check("not wider than 256", md_picture[0][256], 7);
	md_blind = 1;
	md_picture[0][0] = 7;
	line(0);
	check("blind", md_picture[0][0], 7);
	md_blind = 0;
	for (unsigned i = 0; i < 16; i++)
#ifdef SIMPLE_PICTURE
		check("colours of the old modes (part 9)", old_colour(i), fixed_colour(i));
#else
		check("colours of the old modes (part 9)", old_colours[i], fixed_colour(i));
#endif
	group("picture, worked out by hand");
}

int main(void)
{
	for (unsigned i = 0; i < 48; i++)
		md_rgb[i / 16][i % 16] = (uint16_t)(i % 16 << i / 16 * 4);
	start();
	memory();
	ports();
	controllers();
	commands();
	counters();
	line_interrupt();
	frame_flag();
	sprite_flags();
	frames();
	same(MASTER_SYSTEM);
	same(GAME_GEAR);
	for (unsigned i = 0; i < 20; i++)
		check("the clock runs over", runs_over(0u - 200000 * (i + 1)), runs_over(0));
	group("same result on other ways");
	left_edge_of_a_line();
	by_hand();
	picture();
	printf("%u checks, %u wrong\n", checks, failed);
	return failed != 0;
}
