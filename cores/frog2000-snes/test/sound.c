/* SPDX-License-Identifier: MIT
 *
 * test/sound.c: does the sound side do what the descriptions say?  Each check names what it is about; the
 * numbers are worked out from Fullsnes ("SNES APU ..."), not what the program happened to give.
 * Only what comes out between two samples is not as there: README.md, "Heard on a console".
 */
#include <stdio.h>
#include <stdlib.h>
#include "../dsp.c"
#include "../apu.c"

snes_t sn;
cart_t cart;
static int bad, checks;

static void is(const char *what, long got, long want)
{
	checks++;
	if (got != want) {
		bad++;
		printf("  WRONG %s: %ld (%lx), should be %ld (%lx)\n", what, got, got, want, want);
	}
}
static void cycles(unsigned n) { run_to(sn.apu.clock + n); }	/* of the SPC700, exactly */
static void samples(unsigned n) { cycles(n * 32); }
static uint8_t *ram;
static void put(unsigned a, const uint8_t *p, unsigned n) { memcpy(ram + a, p, n); }
#define PUT(a, ...) do { static const uint8_t b_[] = { __VA_ARGS__ }; put(a, b_, sizeof(b_)); } while (0)

/* a quiet machine: the SPC700 stands, the DSP is in the first cycle of a sample whose last cycle looks at KON */
static void quiet(void)
{
	memset(&sn, 0, sizeof(sn));
	apu_power();
	ram = sn.apu.ram;
	memset(ram, 0, sizeof(sn.apu.ram));
	sn.apu.control = 0;
	sn.apu.cpu.stopped = 1;
	dsp_write(FLG, 0x20);
	dsp_write(MVOLL, 0x7f);
	dsp_write(MVOLL + 16, 0x7f);
	dsp_write(DIR, 0x02);
	dsp_write(ENDX, 0);
}
/* sample 0 at 0300, and voice 0 set to play it, at full level at once */
static void voice0(unsigned loop)
{
	PUT(0x200, 0x00, 0x03, 0x00, 0x03);
	ram[0x202] = (uint8_t)loop;
	ram[0x203] = (uint8_t)(loop >> 8);
	dsp_write(VOLL, 0x7f);
	dsp_write(VOLR, 0x40);
	dsp_write(PITCHH, 0x10);
	dsp_write(ADSR1, 0);
	dsp_write(GAIN, 0x7f);
}

/* ---------------------------------------------------------------- start-up program, ports, time */

static void wait_for(unsigned port, uint8_t v)
{
	for (int i = 0; i < 100000 && apu_read(port) != v; i++)
		sn.clock += 6;
	is("the start-up program answers", apu_read(port), v);
}
static void put_port(unsigned port, uint8_t v)
{
	sn.clock += 6;
	apu_write(port, v);
}
/* the uploader of the description */
static uint8_t kick;
static void upload(unsigned to, const uint8_t *p, unsigned n)
{
	put_port(2, (uint8_t)to);
	put_port(3, (uint8_t)(to >> 8));
	put_port(1, 1);
	put_port(0, kick);
	wait_for(0, kick);
	for (unsigned i = 0; i < n; i++) {
		put_port(1, p[i]);
		put_port(0, (uint8_t)i);
		for (int k = 0; k < 1000 && apu_read(0) != (uint8_t)i; k++)
			sn.clock += 6;
	}
	kick = (uint8_t)((n + 1) | 1);
	if (!kick)
		kick = 1;
}
static void jump(unsigned to)
{
	put_port(2, (uint8_t)to);
	put_port(3, (uint8_t)(to >> 8));
	put_port(1, 0);
	put_port(0, kick);
	wait_for(0, kick);
}
static void test_start(void)
{
	static uint8_t data[700];
	/* says its registers, then waits for 77 and begins again at FFC0 or FFC9 */
	static const uint8_t program[] = {
		0xc5, 0x00, 0x05, 0xc9, 0x01, 0x05, 0xcc, 0x02, 0x05,	/* mov !0500,a  !0501,x  !0502,y */
		0x9d, 0xc9, 0x03, 0x05, 0x8f, 0x55, 0xf4,		/* mov x,sp  mov !0503,x  mov $f4,#$55 */
		0x78, 0x77, 0xf4, 0xd0, 0xfb, 0x5f, 0xc9, 0xff		/* cmp $f4,#$77  bne  jmp !$ffc9 */
	};

	memset(&sn, 0, sizeof(sn));
	apu_power();
	ram = sn.apu.ram;
	is("memory after power on", ram[0x5f] == 0 && ram[0x7f] == 0xff && ram[0x80] == 0, 1);	/* 64 bytes: 32 of 00, 32 of FF */
	is("memory after power on: 00", ram[0x300], 0);
	is("memory after power on: FF", ram[0x320], 0xff);
	wait_for(0, 0xaa);
	wait_for(1, 0xbb);
	for (int i = 2; i < 0xf0; i++)
		if (ram[i]) {
			is("0002-00EF are cleared", i, 0);
			break;
		}
	for (unsigned i = 0; i < sizeof(data); i++)
		data[i] = (uint8_t)(i * 7 + (i >> 8));	/* the first is 0: that must not be taken for an order */
	kick = 0xcc;
	upload(0x1234, data, sizeof(data));		/* over the ends of two pages */
	upload(0x0600, program, sizeof(program));
	upload(0x3000, data, 1);
	cycles(100);
	is("a block of 700 bytes arrives", memcmp(ram + 0x1234, data, sizeof(data)), 0);
	is("nothing before it", ram[0x1233], (0x1233 & 32) ? 0xff : 0);
	is("nothing behind it", ram[0x1234 + 700], ((0x1234 + 700) & 32) ? 0xff : 0);
	is("a block of one byte", ram[0x3000], data[0]);
	jump(0x0600);
	wait_for(0, 0x55);
	is("a is 0 in the program", ram[0x500], 0);
	is("x is 0 in the program", ram[0x501], 0);
	is("y is 0 in the program", ram[0x502], 0);
	is("the stack begins at EF", ram[0x503], 0xef);
	ram[0x10] = 0x99;
	put_port(0, 0x77);
	wait_for(0, 0xaa);
	wait_for(1, 0xbb);
	is("FFC9: nothing is cleared", ram[0x10], 0x99);
	kick = 0xcc;
	program[0] == 0xc5 ? upload(0x0616, (const uint8_t *)"\xc0", 1) : (void)0;	/* now jmp !$ffc0 */
	jump(0x0600);
	wait_for(0, 0x55);
	put_port(0, 0x77);
	wait_for(0, 0xaa);
	is("FFC0: cleared again", ram[0x10], 0);
}

static void test_ports(void)
{
	static const uint8_t p[] = {
		0x8f, 0x11, 0xf4, 0x8f, 0x44, 0xf7,		/* mov $f4,#$11  $f7,#$44 */
		0xe4, 0xf4, 0xc4, 0x10, 0xe4, 0xf7, 0xc4, 0x11,	/* what the 65816 wrote */
		0x8f, 0x10, 0xf1, 0xe4, 0xf4, 0xc4, 0x12, 0xe4, 0xf7, 0xc4, 0x13,	/* clears F4, F5 */
		0x8f, 0x20, 0xf1, 0xe4, 0xf7, 0xc4, 0x14,	/* clears F6, F7 */
		0x8f, 0x5a, 0xf8, 0xe4, 0xf8, 0xc4, 0x15, 0xe4, 0xfa, 0xc4, 0x16,
		0xe5, 0xc0, 0xff, 0xc4, 0x17,			/* FFC0: memory */
		0xe8, 0x33, 0xc5, 0xc1, 0xff,
		0x8f, 0x80, 0xf1, 0xe5, 0xc0, 0xff, 0xc4, 0x18,	/* FFC0: the start-up program */
		0xe8, 0x77, 0xc5, 0xc2, 0xff,			/* writes go to the memory under it */
		0xff
	};
	static const uint8_t in[4] = { 0xa1, 0xa2, 0xa3, 0xa4 };

	quiet();
	put(0x200, p, sizeof(p));
	ram[0xffc0] = 0x66;
	sn.apu.cpu.pc = 0x200;
	sn.apu.cpu.stopped = 0;
	for (unsigned i = 0; i < 4; i++)
		apu_write(i, in[i]);
	cycles(400);
	is("the program came to its end", sn.apu.cpu.stopped, 1);
	is("2140 reads what the SPC700 wrote", apu_read(0), 0x11);
	is("2143 reads what the SPC700 wrote", apu_read(3), 0x44);
	is("F4 reads what the 65816 wrote", ram[0x10], 0xa1);
	is("F7 reads what the 65816 wrote", ram[0x11], 0xa4);
	is("F1, bit 4 clears F4", ram[0x12], 0);
	is("F1, bit 4 leaves F7", ram[0x13], 0xa4);
	is("F1, bit 5 clears F7", ram[0x14], 0);
	is("F8 is like memory", ram[0x15], 0x5a);
	is("FA cannot be read", ram[0x16], 0);
	is("FFC0 is memory without the start-up program", ram[0x17], 0x66);
	is("FFC0 with it is not", ram[0x18] != 0x66, 1);
	is("what is written there goes to the memory", ram[0xffc1] << 8 | ram[0xffc2], 0x3377);
	is("writes to ports go to the memory too", ram[0xf8], 0x5a);
}

static void test_time(void)
{
	quiet();
	sn.clock = 21477270 / 2;
	apu_run();
	sn.clock = 21477270;
	apu_run();
	is("1,024,000 cycles a second", sn.apu.clock, 1024000);
	quiet();
	cart.pal = 1;
	sn.clock = 21281370;
	apu_run();
	is("the same on a PAL console", sn.apu.clock, 1024000);
	cart.pal = 0;

	/* timers: 8,000 and 64,000 a second, that is each 128 and 16 cycles */
	quiet();
	port_write(0xa, 2);
	port_write(0xb, 0);
	port_write(0xc, 5);
	port_write(0x1, 7);
	cycles(128 * 2 * 9);
	is("timer 0: 9 steps", port_read(0xd), 9);
	is("reading takes them away", port_read(0xd), 0);
	is("timer 1: 0 means 256", port_read(0xe), 0);
	is("timer 2: 144 / 5 is 28, 4 bits", port_read(0xf), 28 & 15);
	cycles(128 * (256 - 18));
	is("timer 1: now", port_read(0xe), 1);
	port_write(0x1, 0);
	cycles(4096);
	port_read(0xd);
	cycles(128 * 2 * 3);
	is("a timer that is off stands", port_read(0xd), 0);
	port_write(0x1, 1);
	cycles(128 * 3);
	port_write(0x1, 1);				/* on already: nothing begins again */
	cycles(128);
	is("two steps", port_read(0xd), 2);
	cycles(128);
	port_write(0x1, 0);
	port_write(0x1, 1);
	cycles(128);
	is("switched on it begins again", port_read(0xd), 0);
}

/* stopping at any cycle must not change anything */
static void test_pieces(void)
{
	static const uint8_t p[] = {
		0x8f, 0x05, 0xfa, 0x8f, 0x01, 0xf1,		/* timer 0 */
		0xeb, 0xfd, 0xf0, 0xfc,				/* mov y,$fd  beq */
		0xe4, 0xf4, 0x9f, 0xcf, 0xda, 0x40, 0xcd, 0x07, 0x9e,	/* reads a port, multiplies, divides */
		0xd7, 0x30, 0xab, 0x30, 0xd0, 0x02, 0xab, 0x31,	/* mov [$30]+y,a  incw */
		0x2d, 0x6d, 0x3f, 0x00, 0x06, 0xee, 0xae, 0xc4, 0xf5,	/* push push call pop pop  mov $f5,a */
		0x5f, 0x06, 0x02
	};
	static snes_t whole, state;

	for (int kind = 0; kind < 4; kind++) {
		quiet();
		put(0x200, p, sizeof(p));
		PUT(0x600, 0x0b, 0x32, 0x6e, 0x33, 0x01, 0x6f, 0x6f);
		ram[0x31] = 0x10;
		sn.apu.cpu.pc = 0x200;
		sn.apu.cpu.stopped = 0;
		sn.apu.cpu.s = 0xef;
		for (unsigned i = 0; i < 40; i++) {
			unsigned left = 4999, n = 0;

			if (kind == 3 && i == 20)
				state = sn;
			if (kind == 3 && i == 30 && state.apu.clock) {	/* back to it, once */
				sn = state;
				state.apu.clock = 0;
				i = 20;
			}
			apu_write(0, (uint8_t)(i * 37));
			for (; left; left -= n) {
				n = kind == 0 ? left : kind == 1 ? 1 : 1 + (unsigned)rand() % 40;
				if (n > left)
					n = left;
				cycles(n);
			}
		}
		if (!kind)
			whole = sn;
		is(kind < 3 ? "stopping in between changes nothing" : "a state is complete", memcmp(&whole.dsp, &sn.dsp, sizeof(sn.dsp)) || memcmp(whole.apu.ram, sn.apu.ram, 65536) ||
		   memcmp(&whole.apu.cpu, &sn.apu.cpu, sizeof(spc_t)) || memcmp(whole.apu.timer, sn.apu.timer, 3), 0);
		is("and the program did something", whole.apu.ram[0x30] != 0, 1);
	}
}

/* ---------------------------------------------------------------- the DSP */

/* between two samples: a straight line, from the second of the four to the third.  Every place, and all that can go wrong */
static void test_lines(void)
{
	static const int16_t ends[] = { 0, 1, -1, 0x3800, -0x3800, 0x3fff, -0x4000, 0x1234, -0x2345 };
	voice_t *v = &sn.dsp.v[0];
	int wrong = 0, bent = 0;

	quiet();
	for (int i = 0; i < 8; i++)
		v->s[i] = (int16_t)(0x1000 * i - 0x3000);
	v->at = 0;
	is("at a whole place: the second of the four", between(v), -0x2000);
	v->at = 0x3000;
	is("and three further", between(v), 0x1000);
	v->at = 0x0800;
	is("half way", between(v), -0x1800);
	v->at = 0x080f;
	is("only the upper 8 of the 12 bits count", between(v), -0x1800);
	v->at = 0x0810;
	is("one step further", between(v), -0x17f0);
	v->s[1] = 1;
	v->s[2] = 0;
	v->at = 0x0010;
	is("what is behind the point falls away", between(v), 0);
	v->s[1] = v->s[2] = -1;
	is("both parts are cut down, so it can be one lower", between(v), -2);
	for (unsigned a = 0; a < sizeof(ends) / sizeof(ends[0]); a++)
		for (unsigned b = 0; b < sizeof(ends) / sizeof(ends[0]); b++) {
			int from = ends[a], to = ends[b], least = from < to ? from : to, most = from < to ? to : from;

			v->s[0] = v->s[3] = (int16_t)(a & 1 ? 0x3fff : -0x4000);	/* these two do not count */
			v->s[1] = (int16_t)from;
			v->s[2] = (int16_t)to;
			for (v->at = 0; v->at < 0x1000; v->at += 16) {
				int t = between(v), line = (from * (int)(4096 - v->at) + to * (int)v->at) >> 12;

				wrong += t > most || t < least - 1 || t < -0x4000;
				bent += t > line || t < line - 1;
			}
		}
	is("the line never leaves the two samples", wrong, 0);
	is("and is a line", bent, 0);
}

static void test_samples(void)
{
	voice_t *v = &sn.dsp.v[0];

	quiet();
	voice0(0x300);
	v->block = 0x300;
	PUT(0x300, 0xc0, 0x17, 0x8f);			/* loudest, no filter */
	decode(v, 0);
	is("nibble 1, shift 12", v->s[4], 0x800);
	is("nibble 7", v->s[5], 0x3800);
	is("nibble 8", v->s[6], -0x4000);
	is("nibble F", v->s[7], -0x800);
	PUT(0x303, 0x00);
	v->part = 0;
	PUT(0x300, 0x00, 0x7f, 0x00);
	decode(v, 0);
	is("shift 0 loses the lowest bit", v->s[4], 3);
	is("shift 0, F", v->s[5], -1);
	v->part = 0;
	PUT(0x300, 0xd0, 0x7f, 0x80);
	decode(v, 0);
	is("shift 13, 7", v->s[4], 0);
	is("shift 13, F", v->s[5], -0x800);
	is("shift 13, 8", v->s[6], -0x800);

	/* the filters: old 1000, older 2000 (they are s[7] and s[6] before) */
	for (int f = 1; f < 4; f++) {
		static const int want[4] = { 0, 16 + 1000 - 63, 16 + 2000 - 94 - 2000 + 125, 16 + 2000 - 204 - 2000 + 375 };

		v->part = 0;
		v->s[6] = 2000;
		v->s[7] = 1000;
		ram[0x300] = (uint8_t)(0x50 | f << 2);
		ram[0x301] = 0x10;
		decode(v, 0);
		is(f == 1 ? "filter 1" : f == 2 ? "filter 2" : "filter 3", v->s[4], want[f]);
	}
	/* too large: cut to 16 bits, then the highest of them is lost */
	v->part = 0;
	v->s[6] = -0x4000;
	v->s[7] = 0x3fff;
	PUT(0x300, 0xc8, 0x70, 0x00);
	decode(v, 0);
	is("7FFF becomes -1", v->s[4], -1);
	v->part = 0;
	v->s[7] = 0x3800;
	PUT(0x300, 0xc4, 0x70, 0x00);
	decode(v, 0);					/* 3800 + 3800 - 380 = 6C80 */
	is("6C80 becomes negative", v->s[4], 0x6c80 - 0x8000);
}

#define LOUD 0x3800			/* what comes out between samples of 3800 */

static void on(int bits) { dsp_write(KON, (uint8_t)bits); }
/* until the last cycle that looks at KON is over */
static void poll(void)
{
	do
		cycles(1);
	while (sn.apu.clock & 31 || !sn.dsp.half);
}

static void test_voice(void)
{
	voice_t *v = &sn.dsp.v[0];
	int n;

	/* two blocks, the second ends and goes back to itself */
	quiet();
	voice0(0x309);
	PUT(0x300, 0xc0, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0xc3, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99);
	on(1);
	is("KON can be read back", dsp_read(KON), 1);
	poll();
	is("KON: the level is 0", v->level, 0);
	is("KON: the voice attacks", v->phase, ATTACK);
	snes_sounds = 0;
	samples(5);
	is("five samples without sound", dsp_read(OUTX), 0);
	is("and without a level", dsp_read(ENVX), 0);
	samples(1);
	is("then the level is there", dsp_read(ENVX), 0x7f);
	samples(1);
	/* level 7F0 */
	is("and the sound", v->out, LOUD * 0x7f0 >> 11);
	is("OUTX: the upper 8 bits", dsp_read(OUTX), (LOUD * 0x7f0 >> 11) >> 7);
	n = (LOUD * 0x7f0 >> 11) * 0x7f >> 6;
	is("left", snes_sound[6][0], n * 0x7f >> 7);
	n = (LOUD * 0x7f0 >> 11) * 0x40 >> 6;
	is("right", snes_sound[6][1], n * 0x7f >> 7);
	is("ENDX: not yet", dsp_read(ENDX), 0);
	/* the player takes what is there between the two halves of a sample */
	cycles(29);
	snes_sounds = 0;
	memset(snes_sound, 0, sizeof(snes_sound));
	cycles(3);
	is("the left half of a sample that a picture ends in", snes_sounds == 1 && snes_sound[0][0] == (v->out * 0x7f >> 6) * 0x7f >> 7, 1);
	/* four samples lie ready and four more: sample 16 is needed when the place comes to 12, after 17 samples */
	samples(16 - 8);
	is("ENDX: before the last block begins", dsp_read(ENDX), 0);
	samples(1);
	is("ENDX: when the last block begins", dsp_read(ENDX), 1);
	samples(100);
	is("the loop goes on", v->out, -LOUD * 0x7f0 >> 11);
	is("in the second block", v->block, 0x309);
	dsp_write(ENDX, 0xff);
	is("writing ENDX clears it", dsp_read(ENDX), 0);

	/* a block that ends without a loop */
	quiet();
	voice0(0x300);
	PUT(0x300, 0xc0, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0xc1, 0x77);
	on(1);
	poll();
	samples(16);
	is("before the end", dsp_read(ENVX), 0x7f);
	samples(1);
	is("the end: silent at once", dsp_read(ENVX), 0);
	is("and released", v->phase, RELEASE);

	/* pitch: 0800 takes 2 samples for one, 3FFF nearly 4 at once */
	quiet();
	voice0(0x300);
	PUT(0x300, 0xc3);
	dsp_write(PITCHH, 0x08);
	on(1);
	poll();
	samples(5 + 6);
	is("pitch 0800", v->at + v->part * 0x4000, 0x3000 + 2 * 0x4000);
	dsp_write(PITCHH, 0xff);			/* two bits are not used */
	dsp_write(PITCHL, 0xff);
	samples(1);
	is("pitch 3FFF", v->at, 0x2fff);

	/* a voice shakes the pitch of the next one */
	for (n = 0; n < 3; n++) {
		static const int amp[3] = { 0, 0x2000, -0x4000 }, want[3] = { 0x1000, 0x1800, 0 };
		voice_t *w = &sn.dsp.v[1];

		quiet();
		dsp_write(PMON, 3);
		dsp_write(0x13, 0x10);
		sn.dsp.v[0].out = (int16_t)amp[n];
		w->at = 0;
		voice(1);
		is("pitch by the voice before", w->at, want[n]);
		dsp_write(0x03, 0x10);
		sn.dsp.v[0].at = 0;
		sn.dsp.v[7].out = 0x2000;
		voice(0);
		is("not for voice 0", sn.dsp.v[0].at, 0x1000);
	}
	/* 3000 * 1.5: more than four samples are not possible */
	quiet();
	dsp_write(PMON, 2);
	dsp_write(0x13, 0x30);
	sn.dsp.v[0].out = 0x2000;
	voice(1);
	is("the pitch is cut at 3FFF", sn.dsp.v[1].at, 0x3fff);
}

/* KON and KOFF are looked at in every other sample */
static void test_keys(void)
{
	voice_t *v = &sn.dsp.v[0];

	quiet();
	voice0(0x300);
	PUT(0x300, 0xc3, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77);
	poll();
	on(1);
	samples(1);
	is("one sample later: nothing", v->phase, RELEASE);
	samples(1);
	is("two samples later: on", v->phase, ATTACK);
	samples(10);
	is("KON works once", dsp_read(ENVX), 0x7f);
	dsp_write(ENDX, 0);
	samples(20);
	is("ENDX is set by the loop", dsp_read(ENDX), 1);
	poll();
	on(1);
	on(2);						/* only the second counts */
	poll();
	is("the first KON is forgotten", v->start, 0);
	is("the second is not", sn.dsp.v[1].start, 5);
	poll();
	on(1);
	poll();
	is("KON clears ENDX", dsp_read(ENDX) & 1, 0);
	samples(10);
	dsp_write(KOFF, 1);
	poll();
	is("KOFF releases", v->phase, RELEASE);
	is("the level is still there", v->level, 0x7f0);
	samples(1);
	is("8 less in each sample", v->level, 0x7e8);
	samples(252);
	is("nearly 0", v->level, 8);
	samples(1);
	is("0", v->level, 0);
	on(1);
	poll();
	samples(20);
	is("KON while KOFF is set: silent", dsp_read(ENVX), 0);
	dsp_write(KOFF, 0);
	on(1);
	poll();
	samples(20);
	is("without KOFF: not", dsp_read(ENVX), 0x7f);
	dsp_write(FLG, 0xa0);
	samples(1);
	is("FLG, bit 7: silent at once", dsp_read(ENVX), 0);
	is("and released", v->phase, RELEASE);
}

/* samples from the start of the voice until the level has this value */
static int until_level(int want)
{
	int i;

	for (i = 0; i < 200000 && sn.dsp.v[0].level != want; i++)
		samples(1);
	return i;
}
static void begin_level(int adsr1, int adsr2, int gain)
{
	quiet();
	voice0(0x300);
	PUT(0x300, 0xc3, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77);
	dsp_write(ADSR1, (uint8_t)adsr1);
	dsp_write(ADSR2, (uint8_t)adsr2);
	dsp_write(GAIN, (uint8_t)gain);
	on(1);
	poll();
	samples(5);
	sn.dsp.tick = 0;				/* the counter of the rates: a known place */
}
static void test_levels(void)
{
	voice_t *v = &sn.dsp.v[0];

	begin_level(0x8f, 0xe0, 0);			/* attack F: 1024 in each sample */
	samples(1);
	is("attack F, one sample", v->level, 0x400);
	samples(1);
	is("attack F, two samples: cut at 7FF", v->level, 0x7ff);
	is("then it decays", v->phase, DECAY);

	begin_level(0x8e, 0xe0, 0);			/* attack E: rate 29, 3 samples for 32 */
	is("attack E: 7E0 after 63 steps", until_level(0x7e0), 63 * 3 - 2);
	is("7E0 is the end of the attack", v->phase, DECAY);
	begin_level(0x80, 0xe0, 0);			/* attack 0: rate 1, 2048 samples: 4 s in all */
	is("attack 0: 7E0", until_level(0x7e0), 62 * 2048 + 1);

	/* decay 7: rate 30, 2 samples; from 7FF down to (N+1)*100h by 1/256 of the level */
	begin_level(0xff, 0x40, 0);
	samples(2);
	until_level(0x300);
	is("decay: goes to 300 for level 2", v->phase, SUSTAIN);
	samples(5000);
	is("sustain 0: stays", v->level, 0x300);
	{
		int n = 0, l = 0x7ff;

		for (; l > 0x300; n++)
			l -= ((l - 1) >> 8) + 1;
		begin_level(0xff, 0x40, 0);
		samples(2);
		is("decay: a step in every second sample", (until_level(l) + 1) / 2, n);
	}
	begin_level(0xff, 0x5f, 0);			/* sustain 1F: a step in each sample */
	samples(2);
	until_level(0x300);
	samples(1);
	is("sustain: 1/256 less, rounded up", v->level, 0x300 - 3);
	samples(900);
	is("sustain ends at 0", v->level, 0);

	begin_level(0, 0, 0x20);
	samples(1);
	is("GAIN 20: 200 at once", v->level, 0x200);
	dsp_write(GAIN, 0xdf);				/* 32 more in each sample */
	samples(3);
	is("GAIN: straight up", v->level, 0x260);
	dsp_write(GAIN, 0xff);
	samples(29 + 4);
	is("GAIN: from 600 on only 8", v->level, 0x600 + 4 * 8);
	samples(100);
	is("GAIN: not over 7FF", v->level, 0x7ff);
	dsp_write(GAIN, 0x9f);
	samples(2);
	is("GAIN: straight down", v->level, 0x7ff - 64);
	samples(100);
	is("GAIN: not under 0", v->level, 0);
	dsp_write(GAIN, 0x7f);
	samples(1);
	dsp_write(GAIN, 0xbf);
	samples(1);
	is("GAIN: down by 1/256", v->level, 0x7f0 - 8);
	dsp_write(GAIN, 0x80);
	samples(3000);
	is("GAIN: rate 0 stands", v->level, 0x7f0 - 8);
	dsp_write(GAIN, 0x9c);				/* rate 1C: 4 samples */
	samples(40);
	is("GAIN: rate 1C is 4 samples", v->level, 0x7f0 - 8 - 10 * 32);
}

static void test_noise(void)
{
	int seen = 1, n = 0;
	long first;

	quiet();
	is("noise begins at -4000", sn.dsp.noise, -0x4000);
	samples(100);
	is("rate 0: it stands", sn.dsp.noise, -0x4000);
	dsp_write(FLG, 0x3f);
	samples(1);
	is("noise, one step", sn.dsp.noise, 0x2000);
	samples(12);
	is("noise, 13 steps", sn.dsp.noise, 2);
	samples(1);					/* bits 0 and 1 are now different */
	is("noise, 14 steps", sn.dsp.noise, 1 - 0x4000);
	first = sn.dsp.noise;
	do {
		samples(1);
		n++;
	} while (sn.dsp.noise != first && n < 40000);
	is("noise comes again after 32,767 steps", n, 32767);
	dsp_write(FLG, 0x3d);				/* rate 1D: 3 samples */
	first = sn.dsp.noise;
	for (n = 0; n < 30; n++) {
		samples(1);
		if (sn.dsp.noise != first)
			seen++;
		first = sn.dsp.noise;
	}
	is("noise with rate 1D", seen, 1 + 10);

	voice0(0x300);
	PUT(0x300, 0xc3);
	dsp_write(NON, 1);
	dsp_write(FLG, 0x20);
	on(1);
	poll();
	samples(8);
	is("a voice can play it", sn.dsp.v[0].out, sn.dsp.noise * 0x7f0 >> 11);
}

/* one loud sample, then silence, into the echo: what comes out when? */
static void click(int fir, int feedback, int edl)
{
	quiet();
	voice0(0x309);
	PUT(0x300, 0xc0, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	dsp_write(GAIN, 0x7f);
	dsp_write(VOLL, 0);
	dsp_write(VOLR, 0);
	dsp_write(ESA, 0x40);
	dsp_write(EDL, (uint8_t)edl);
	dsp_write(FIR + 16 * fir, 0x40);
	dsp_write(EFB, (uint8_t)feedback);
	dsp_write(EVOLL, 0x7f);
	dsp_write(EON, 1);
	dsp_write(FLG, 0);
	samples(10 * 512);				/* the new length is taken when the buffer begins again */
	sn.dsp.echo_at = 0;
	memset(ram + 0x4000, 0, 0x7800);
	ram[0x4000] = 0x00;				/* as if a voice had said 2000 in sample 0 */
	ram[0x4001] = 0x20;
	snes_sounds = 0;
	samples((unsigned)(edl ? edl * 512 : 1) * 2 + 20);
}
static int heard(int from)		/* the next sample that is not 0 */
{
	for (; from < (int)snes_sounds; from++)
		if (snes_sound[from][0])
			return from;
	return -1;
}
static void test_echo(void)
{
	int first;

	click(7, 0, 1);
	is("FIR7 takes the newest", heard(0), 0);
	is("and gives half of it", snes_sound[0][0], (0x1000 * 0x40 >> 6) * 0x7f >> 7);
	is("nothing comes back without EFB", heard(1), -1);
	click(0, 0, 1);
	is("FIR0 takes the oldest, 7 samples later", heard(0), 7);
	click(7, 0x40, 1);
	first = heard(1);
	is("with EFB it comes again after 512 samples", first, 512);
	is("half as loud", snes_sound[first][0], ((0x1000 * 0x40 >> 7 >> 1) * 0x40 >> 6) * 0x7f >> 7);
	click(0, 0x40, 2);
	is("EDL 2, FIR0", heard(8), 1024 + 7 + 7);
	click(7, 0xc0, 1);
	is("EFB below 0", snes_sound[512][0] < 0, 1);

	/* the memory */
	quiet();
	voice0(0x300);
	PUT(0x300, 0xc3, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77);
	dsp_write(ESA, 0x40);
	dsp_write(EDL, 1);
	dsp_write(EON, 1);
	dsp_write(VOLR, 0x81);
	on(1);
	poll();
	samples(3000);
	is("FLG, bit 5: nothing is written", ram[0x4000] | ram[0x47ff], 0);
	dsp_write(FLG, 0);
	samples(1500);
	first = ((LOUD * 0x7f0 >> 11) * 0x7f >> 6) & 0xfffe;
	is("the echo memory, left", ram[0x4000] | ram[0x4001] << 8, first);
	is("the echo memory, right", (int16_t)(ram[0x47fe] | ram[0x47ff] << 8), ((LOUD * 0x7f0 >> 11) * -0x7f >> 6) & ~1);
	is("2 K are used", ram[0x4800] | ram[0x4801] | ram[0x3fff], 0);
	dsp_write(EDL, 0);
	samples(600);
	memset(ram + 0x4000, 0, 0x800);
	samples(600);
	is("EDL 0: only 4 bytes", (ram[0x4001] != 0) << 1 | (ram[0x4005] != 0), 2);
	dsp_write(EON, 0);
	samples(2);
	is("EON: only voices that want it", ram[0x4000] | ram[0x4001], 0);
	dsp_write(EDL, 1);
	samples(600);
	sn.dsp.echo_at = 100;
	dsp_write(EDL, 15);
	samples(411);
	is("a new length waits", sn.dsp.echo_at, 511);
	samples(1);
	is("until the buffer begins again", sn.dsp.echo_at, 0);
	samples(4000);
	is("then it is there", sn.dsp.echo_at, 4000);
}

static void test_mix(void)
{
	quiet();
	for (int i = 0; i < 8; i++) {
		sn.dsp.v[i].level = 0x7ff;
		sn.dsp.v[i].phase = SUSTAIN;
		for (int k = 0; k < 8; k++)
			sn.dsp.v[i].s[k] = i & 1 ? -0x3800 : 0x3800;
		dsp_write((unsigned)i * 16 + VOLL, i & 1 ? 0x80 : 0x7f);
		dsp_write((unsigned)i * 16 + VOLR, i < 4 ? 0x7f : 0);
		dsp_write((unsigned)i * 16 + GAIN, 0x7f);
	}
	snes_sounds = 0;
	samples(1);
	is("eight loud voices are cut at 7FFF", snes_sound[0][0], 0x7fff * 0x7f >> 7);
	is("two up, two down: nothing", snes_sound[0][1] > -8 && snes_sound[0][1] < 8, 1);
	dsp_write(MVOLL, 0x81);
	samples(1);
	is("a master volume below 0", snes_sound[1][0] < -32000, 1);
	dsp_write(FLG, 0x60);
	samples(1);
	is("FLG, bit 6: silent", snes_sound[2][0], 0);

	port_write(2, 0x9c);
	port_write(3, 0x12);
	is("registers 80-FF cannot be written", dsp_read(MVOLL + 16), 0x7f);
	is("but read like 00-7F", port_read(3), 0x7f);
	port_write(2, 0x1a);
	port_write(3, 0x12);
	is("a register without a use is memory", port_read(3), 0x12);
}

int main(void)
{
	test_start();
	test_ports();
	test_time();
	test_pieces();
	test_lines();
	test_samples();
	test_voice();
	test_keys();
	test_levels();
	test_noise();
	test_echo();
	test_mix();
	printf("sound: %d checks, %d wrong\n", checks, bad);
	return bad != 0;
}
