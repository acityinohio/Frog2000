/* SPDX-License-Identifier: MIT
 *
 * play.c: recorded work of a real scene (the format is in issue 37) through the 65816.
 *
 *   play ROM SCENE.rec [ref|asm [cold]]
 *
 * First the reference plays the record and must end with its registers and memory.  It notes at which
 * clock each interrupt, each copy into memory and each frame comes.  Then the same is played again,
 * by the reference or by the assembly, with pr_frame() called at each frame: tools/pr-cost.c counts
 * what lies between two calls.  Registers of the machine answer from the record.
 */
#include <stdio.h>
#include "glue.h"

typedef struct { const uint32_t *p; uint32_t n; } block_t;
static uint8_t *file;
static long filelen;
static block_t block(const char *name)
{
	block_t b = { NULL, 0 };

	for (long at = 8; at + 8 <= filelen; ) {
		uint32_t n = *(uint32_t *)(void *)(file + at + 4);

		if (!memcmp(file + at, name, 4)) {
			b.p = (const uint32_t *)(void *)(file + at + 8);
			b.n = n;
			return b;
		}
		at += 8 + ((n + 3) & ~3u);
	}
	return b;
}
static uint8_t *slurp(const char *name, long *n, size_t al)
{
	FILE *f = fopen(name, "rb");
	uint8_t *p;

	if (!f) { perror(name); exit(2); }
	fseek(f, 0, SEEK_END);
	*n = ftell(f);
	rewind(f);
	p = aligned((size_t)*n + 16, al);
	if (fread(p, 1, (size_t)*n, f) != (size_t)*n) exit(2);
	fclose(f);
	return p;
}

enum { E_NMI, E_IRQ, E_MEM, E_FRAME, E_END };
typedef struct { uint32_t clock, kind, arg; } ev_t;
static ev_t *ev;
static uint32_t nev, iev, target;	/* now = target - st.cy */
static uint32_t insns;
static const uint32_t *iord;
static uint32_t niord, iio, wrongio;
static uint8_t *rom, *sram;
static uint32_t romsize, sramsize;
static int hirom, fast, learning;

static uint8_t *place(uint32_t a, int w)	/* where a page lies, or NULL */
{
	uint32_t b = a >> 16, o = a & 0xffff;

	if ((b & 0x7f) >= 0x7e && b < 0x80)
		return wram + (a & 0x1ffff);
	if (!(b & 0x40)) {
		if (o < 0x2000)
			return wram + o;
		if (hirom && sramsize && b & 0x20 && o >= 0x6000 && o < 0x8000)
			return sram + ((b & 31) * 8192 + (o - 0x6000)) % sramsize;
		if (o < 0x8000)
			return NULL;
	}
	if (!hirom && (b & 0x7f) >= 0x70 && o < 0x8000)
		return sramsize ? sram + ((b & 15) * 32768 + o) % sramsize : NULL;
	if (w)
		return dummy;
	if (hirom) {
		uint32_t r = (b & 0x3f) << 16 | o;

		return rom + (romsize > 0x400000 && !(b & 0x80) ? 0x400000 + r % (romsize - 0x400000) : r % romsize);
	}
	return rom + ((b & 0x7f) << 15 | (o & 0x7fff)) % romsize;
}
static void set_map(void)
{
	for (uint32_t i = 0; i < 2048; i++) {
		uint32_t a = i << 13, k = i >= 1024 && (a >> 22 & 1 || a & 0x8000) && fast ? 6 : 8;

		for (int w = 0; w < 2; w++) {
			uint8_t *p = place(a, w);

			map[i + (w ? 2048 : 0)] = p ? (uint32_t)(uintptr_t)p | k : 0;
		}
	}
}
static int io_read(uint32_t a, unsigned *k)
{
	*k = (a & 0xfe00) == 0x4000 ? 12 : 6;
	if (iio >= niord) { wrongio++; return 0; }
	if (iord[3 * iio + 1] != a) {
		if (!wrongio++) printf("read %u: address %06x, the record has %06x at instruction %u\n", iio, a, iord[3 * iio + 1], iord[3 * iio]);
	}
	return (int)iord[3 * iio++ + 2];
}
static void io_write(uint32_t a, uint8_t v, unsigned *k)
{
	*k = (a & 0xfe00) == 0x4000 ? 12 : 6;
	if ((a & 0x40ffff) == 0x420d && (v & 1) != fast) {
		fast = v & 1;
		set_map();
	}
}
__attribute__((noinline)) void pr_frame(void) { __asm__ volatile(""); }
/* "cold": between two frames all of both caches is lost, as if the rest of the machine had used them */
static int cold;
static uint8_t *wipe_data;
static void (*wipe_code)(void);
static void frame_mark(void)
{
	pr_frame();
	if (!cold)
		return;
	for (int i = 0; i < 32768; i += 16)
		*(volatile uint8_t *)(wipe_data + i);
	wipe_code();
	pr_frame();
}

static const uint32_t *memw;
static void next_target(void)
{
	uint32_t now = target - st.cy;

	if (rc.waiting)
		now = ev[iev].clock;
	target = ev[iev].clock - 1;	/* below 0 as soon as the clock of the event is reached */
	st.cy = target - now;
}
static void machine_event(void)
{
	if (learning)
		return;
	while ((int32_t)st.cy < 0) {
		ev_t *e = &ev[iev];

		switch (e->kind) {
		case E_NMI: ref_interrupt(&rc, 1); break;
		case E_IRQ: ref_interrupt(&rc, 0); break;
		case E_MEM: {
			const uint32_t *m = memw + e->arg;
			const uint8_t *s = (const uint8_t *)(m + 3);

			for (uint32_t i = 0; i < m[2]; i++) *place(m[1] + i, 0) = s[i];
			break;
		}
		case E_FRAME: frame_mark(); break;
		default: st.stop = 1; st.cy = 0; return;
		}
		iev++;
		next_target();
		if (rc.waiting)
			st.cy = (uint32_t)-1;	/* nothing to do until the next event */
	}
}

static void start(void)
{
	const uint32_t *c0 = block("CPU0").p;
	const uint16_t *h = (const uint16_t *)c0;
	const uint8_t *b = (const uint8_t *)c0 + 12;
	block_t s = block("SRAM");

	memset(&rc, 0, sizeof rc);
	rc.a = h[0]; rc.x = h[1]; rc.y = h[2]; rc.s = h[3]; rc.d = h[4]; rc.pc = h[5];
	rc.db = b[0]; rc.pb = b[1]; rc.p = b[2]; rc.e = b[3];
	fast = b[4] & 1;
	rfix(&rc);
	memcpy(wram, block("WRAM").p, 131072);
	if (s.n) memcpy(sram, s.p, s.n);
	set_map();
	iio = 0; iev = 0; insns = 0; target = 0; st.cy = 0; st.stop = 0;
}
static int regs_ok(const uint32_t *r, const char *what, uint32_t at)
{
	const uint16_t *h = (const uint16_t *)r;
	const uint8_t *b = (const uint8_t *)r + 12;

	if (rc.a == h[0] && rc.x == h[1] && rc.y == h[2] && rc.s == h[3] && rc.d == h[4] && (rc.pc == h[5] || (rc.waiting && rc.pc == h[5] + 1)) && rc.db == b[0] && rc.pb == b[1] && rc.p == b[2] && rc.e == b[3])
		return 1;
	printf("%s %u: pc %02x:%04x a %04x x %04x y %04x s %04x d %04x db %02x p %02x e %d | record %02x:%04x a %04x x %04x y %04x s %04x d %04x db %02x p %02x e %d\n", what, at,
	       rc.pb, rc.pc, rc.a, rc.x, rc.y, rc.s, rc.d, rc.db, rc.p, rc.e, b[1], h[5], h[0], h[1], h[2], h[3], h[4], b[0], b[2], b[3]);
	return 0;
}
static int end_ok(const char *who)
{
	int ok = regs_ok(block("CPU1").p + 1, who, 0) && !memcmp(wram, block("WRM1").p, 131072) && !wrongio && iio == niord;

	if (memcmp(wram, block("WRM1").p, 131072)) for (int i = 0, k = 0; i < 131072 && k < 5; i++)
		if (wram[i] != ((const uint8_t *)block("WRM1").p)[i]) { printf(" wram %05x: %02x, record %02x\n", i, wram[i], ((const uint8_t *)block("WRM1").p)[i]); k++; }
	printf("%s: %s, %u reads of registers (%u in the record), %u wrong, %u clocks\n", who, ok ? "ends as the record" : "DIFFERS", iio, niord, wrongio, target - st.cy);
	return ok;
}
int main(int n, char **v)
{
	long romlen;
	block_t intr, mw, fr, cput;
	uint32_t total, k_i = 0, k_f = 0, frames, k_t = 0, k_m = 0;
	int ok, asm_ = n > 3 && !strcmp(v[3], "asm");
	uint8_t *raw;

	setvbuf(stdout, NULL, _IONBF, 0);
	if (n < 3) return 2;
	glue_init();
	raw = slurp(v[1], &romlen, 8192);
	if (romlen % 1024 == 512) { romlen -= 512; rom = aligned((size_t)romlen + 16, 8192); memcpy(rom, raw + 512, (size_t)romlen); } else rom = raw;
	romsize = (uint32_t)romlen;
	file = slurp(v[2], &filelen, 16);
	wram = aligned(131072 + 16, 131072);
	sramsize = block("SRAM").n;
	sram = aligned(sramsize + 8192, 8192);
	hirom = strstr((const char *)block("INFO").p, "HiROM") != NULL;
	iord = block("IORD").p; niord = block("IORD").n / 12;
	intr = block("INTR"); mw = block("MEMW"); fr = block("FRAM"); cput = block("CPUT");
	memw = mw.p;
	frames = fr.n / 12;
	total = block("CPU1").p[0];
	ev = malloc(sizeof *ev * (intr.n / 8 + mw.n / 12 + frames + 2));

	/* the reference, and when things happen */
	learning = 1;
	start();
#define NOTE(k, a) (ev[nev].clock = target - st.cy, ev[nev].kind = (k), ev[nev++].arg = (a))
	for (insns = 0; ; insns++) {
		while (k_m * 4 < mw.n && mw.p[k_m] <= insns) {
			uint32_t len = mw.p[k_m + 2];

			NOTE(E_MEM, k_m);
			for (uint32_t i = 0; i < len; i++) *place(mw.p[k_m + 1] + i, 0) = ((const uint8_t *)(mw.p + k_m + 3))[i];
			k_m += 3 + (len + 3) / 4;
		}
		while (k_f < frames && fr.p[3 * k_f] <= insns) { NOTE(E_FRAME, k_f); k_f++; }
		while (k_i * 8 < intr.n && intr.p[2 * k_i] <= insns) {
			NOTE(intr.p[2 * k_i + 1] ? E_IRQ : E_NMI, 0);
			ref_interrupt(&rc, intr.p[2 * k_i + 1] ? 0 : 1);
			k_i++;
		}
		if (insns == total) break;
		if (k_t * 24 < cput.n && cput.p[6 * k_t] == insns) { if (!regs_ok(cput.p + 6 * k_t + 1, "instruction", insns)) return 1; k_t++; }
		ref_step(&rc);
	}
	NOTE(E_FRAME, frames);
	NOTE(E_END, 0);
	ok = end_ok("first, by the reference");
	printf("%u instructions, %u interrupts, %u copies, %u events\n", total, intr.n / 8, k_m ? 1 : 0, nev);
	if (!ok) return 1;

	learning = 0;
	wrongio = 0;
#ifdef __mips__
	if (n > 4) {
		uint32_t *c = aligned(32768 + 8, 4096);

		cold = 1;
		wipe_data = aligned(32768, 4096);
		mprotect(c, 32768 + 4096, PROT_READ | PROT_WRITE | PROT_EXEC);
		memset(c, 0, 32768 + 8);
		c[8192] = 0x03e00008;		/* jr $31 */
		wipe_code = (void (*)(void))(uintptr_t)c;
	}
#endif
	memset(nrare, 0, sizeof nrare);
	start();
	next_target();
	if (asm_) {
#ifdef __mips__
		if ((int32_t)st.cy < 0) machine_event();
		run_asm();
#endif
	} else
		while (!st.stop) {
			if ((int32_t)st.cy < 0) machine_event();
			else ref_step(&rc);
		}
	ok = end_ok(asm_ ? "again, by the assembly" : "again, by the reference");
	if (asm_) { printf("left to the reference:"); for (int i = 0; i < 256; i++) if (nrare[i]) printf(" %02x:%lu", i, nrare[i]); printf("\n"); }
	return !ok;
}
