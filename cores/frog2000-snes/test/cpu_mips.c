/* SPDX-License-Identifier: MIT
 *
 * cpu_mips.c: the same random instructions by cpu.h and by the assembly, each on a machine of its own.
 *
 *   cpu-mips-test [INSTRUCTIONS [SEED]]		runs on the console's processor only: test/cpu_mips.sh
 *
 * After each instruction the registers, the clock, the place in the line and all registers of the machine must be equal,
 * and after every 32 also all memories.  Every instruction begins with new registers; many addresses lie where memory
 * ends or registers begin.  Four cartridges: both maps, with battery memory of 0, 2, 8 and 32 KiB.
 *
 * Every 16th time something long instead, with interrupts, HDMA and the reading of the controllers switched on by chance:
 * a loop that the assembly runs until some things have happened (every other one changes the speed of its memory; an
 * interrupt goes to another loop or comes back at once), a move of a block, or WAI; then some instructions more.
 */
static int longest;		/* very much: the assembly stops after each instruction.  85: it goes on as in the core */
#define LONGEST longest
#define NEAR near_
#define ONE_BY_ONE !near_
static int near_;		/* 0: only one instruction */
#include <stdio.h>
#include "../machine.c"

static struct side {
	snes_t *block;
	uint32_t *map, tables;
	uint8_t *none, *rd[2048], *wr[2048], clocks[2048];
	uint16_t mask[2048];
	int calm;
} side[2];
static uint32_t rnd_ = 1;
static uint32_t rnd(void) { rnd_ ^= rnd_ << 13; rnd_ ^= rnd_ >> 17; rnd_ ^= rnd_ << 5; return rnd_; }
static unsigned long in_c, in_asm, rows, ops[256], registers;
static unsigned now, steps_c, events;	/* events: after so many the assembly has to stop */
static int32_t began;
static unsigned long looped, blocks, wais;

/* what the fast version has ready for later belongs to one machine */
static void keep_side(struct side *s)
{
	last = 0;
	hdma_forget();
	guard_none();
	loops_forget();
	math_forget();
	s->block = snes_block; s->map = map; s->tables = tables; s->none = none; s->calm = calm;
	memcpy(s->rd, rd_page, sizeof(rd_page)); memcpy(s->wr, wr_page, sizeof(wr_page));
	memcpy(s->clocks, page_clocks, sizeof(page_clocks)); memcpy(s->mask, page_mask, sizeof(page_mask));
}
static void take(const struct side *s)
{
	hdma.n = hdma.known = 0;
	snes_block = s->block; map = s->map; tables = s->tables; none = s->none; calm = s->calm;
	memcpy(rd_page, s->rd, sizeof(rd_page)); memcpy(wr_page, s->wr, sizeof(wr_page));
	memcpy(page_clocks, s->clocks, sizeof(page_clocks)); memcpy(page_mask, s->mask, sizeof(page_mask));
	paid = owe();
}
/* can the assembly begin with sn.cpu?  Then all is ready for that */
static int begin(void)
{
	if (!fits(&sn.cpu) || !nothing_waits(!(sn.cpu.p & FI)))
		return 0;
	to_raw();
	look_ahead(allowed());
	st.stop = 0;
	st.hard = (uint32_t)near_;
	return 1;
}
/* instead of cpu_c(): the instruction is over, or has not begun because it is rare */
static void enough_(void)
{
	int32_t used = left - (int32_t)st.cy;

	if (last && !st.pcb)
		once_over();
	last = 0;
	catch_up();
	from_raw(&sn.cpu);
	steps_c = !used && left == began;
	if (steps_c)
		step();
	st.stop = 1;
}
/* instead of cpu_late() */
static void late_(void)
{
	cpu_late();
	if (!last && !events--)
		leave();
}
/* does a program get from one memory into another without a jump? */
static int over_the_end(uint16_t from, uint16_t to)
{
	return (from ^ to) & 0x8000 || (from < 0x8000 && !(sn.cpu.pb & 0x40) && (from ^ to) & 0x6000);
}
static uint8_t *byte(uint32_t a)
{
	uint8_t *p = rd_page[a >> 13];

	return p ? p + (a & page_mask[a >> 13]) : NULL;
}
static uint8_t *cartridge(int k)
{
	static const struct { unsigned at, mode, ram; } kind[4] = { { 0x7fc0, 0x20, 1 }, { 0xffc0, 0x31, 3 }, { 0x7fc0, 0x30, 5 }, { 0xffc0, 0x21, 0 } };
	uint8_t *rom = calloc(1, 0x200000 + 0x2000);

	rom += -(uintptr_t)rom & 0x1fff;
	for (unsigned i = 0; i < 0x200000; i += 4)
		*(uint32_t *)(void *)(rom + i) = rnd();
	memset(rom + kind[k].at, ' ', 21);
	rom[kind[k].at + 0x15] = (uint8_t)kind[k].mode;
	rom[kind[k].at + 0x16] = 2;
	rom[kind[k].at + 0x17] = 11;
	rom[kind[k].at + 0x18] = (uint8_t)kind[k].ram;
	rom[kind[k].at + 0x19] = 1;
	rom[kind[k].at + 0x1a] = 0;
	memcpy(rom + kind[k].at + 0x1c, "\x00\xff\xff\x00", 4);
	memcpy(rom + kind[k].at + 0x2a, "\x00\x1e\x00\x00\x00\x1e", 6);		/* NMI and IRQ: long_one() */
	memcpy(rom + kind[k].at + 0x3c, "\x00\x80", 2);
	rom[kind[k].at & 0x8000] = 0x78;
	return rom;
}
static void show(const char *n, const ref_t *c, uint32_t clock, int h)
{
	printf("  %s %02x:%04x a %04x x %04x y %04x s %04x d %04x db %02x p %02x e %d  clock %u h %d\n", n, c->pb, c->pc, c->a, c->x, c->y,
	       c->s, c->d, c->db, c->p, c->e, clock, h);
}
static uint16_t place16(void)		/* where something begins or ends */
{
	static const uint16_t at[] = { 0x0000, 0x1fff, 0x2000, 0x20ff, 0x2100, 0x2133, 0x2140, 0x2143, 0x2180, 0x21ff, 0x3fff, 0x4000, 0x4016, 0x41ff,
				       0x4200, 0x4202, 0x4203, 0x4206, 0x4207, 0x4210, 0x4211, 0x4212, 0x4214, 0x4218, 0x4300, 0x5fff, 0x6000,
				       0x6800, 0x7fff, 0x8000, 0x9fff, 0xffff };
	return (uint16_t)(at[rnd() % (sizeof(at) / sizeof(at[0]))] + rnd() % 3 - 1);
}
/* the same on both sides: what can happen in a line */
static void switches(const uint32_t *r)
{
	cpu_reg_write(0x4207, (uint8_t)r[0]);
	cpu_reg_write(0x4208, (r[0] >> 8 & 7) == 0);
	cpu_reg_write(0x4209, (uint8_t)r[1]);
	cpu_reg_write(0x420a, (r[1] >> 8 & 7) == 0);
	cpu_reg_write(0x4200, r[2] & 0xb1);
	cpu_reg_write(0x420c, r[2] >> 8 & 3 ? 0 : (uint8_t)(r[2] >> 16));
	ppu_write(0x33, (uint8_t)(r[1] >> 16 & 7) ? 0 : 4);
	for (unsigned i = 0; i < 8; i++) {	/* tables in the program, that is: by chance */
		sn.dma[i].param = (uint8_t)(r[3] >> i & 0x47);
		sn.dma[i].port = (uint8_t)(0x40 + (r[3] >> i & 3));
		sn.dma[i].a = (uint16_t)(0x8000 | r[4] >> i);
		sn.dma[i].bank = sn.dma[i].ibank = 0x80;
	}
	sn.joy_in[0] = (uint16_t)r[5];
}
static void run_assembly(void)
{
	((void (*)(struct cpu_mips *))(uintptr_t)(tables + (uint32_t)(cpu_mips_run - cpu_mips_tables)))(&st);
}
/* the C version, on side 0: is it not yet where the assembly has stopped?  That can also be behind DMA or HDMA, before the next
 * instruction */
static int follows(void)
{
	const snes_t *o = side[1].block;

	return (int32_t)(o->clock - sn.clock) > 0 || (o->clock == sn.clock && bus_wanted() && !(o->dma_on | o->hdma_due | o->hdma_init_due));
}
static void one(void)
{
	if (bus_wanted())
		others(next_clocks());
	else
		step();
}
/* gives 0 if the assembly cannot begin here */
static int long_one(ref_t *c)
{
	uint32_t r[6], more = rnd();
	uint8_t code[8] = { 0x1a, 0xe8, 0xea, 0x48, 0x68, 0x4c, 0x00, 0x40 };	/* INC, INX, NOP, PHA, PLA, JMP */
	uint8_t other[8] = { 0x1a, 0xe8, 0xea, 0x48, 0x68, 0x4c, 0x00, 0x1e };	/* where an interrupt goes */
	int kind = more % 3, did;
	uint16_t at = 0x4000;			/* of the block */

	for (unsigned i = 0; i < 6; i++) r[i] = rnd();
	c->pb = 0x7e; c->pc = 0x4000; c->e = 0; c->p &= (uint8_t)~FD;
	if (kind == 0 && more & 0x100) {	/* in a program that changes its own speed: INC, STA 00420D, NOP, JMP to NOP */
		static const uint8_t faster[] = { 0x1a, 0x8f, 0x0d, 0x42, 0x00, 0xea, 0x4c, 0x05, 0x90 };

		take(&side[0]);
		c->pb = 0x80; c->pc = 0x9000;
		c->p |= FM;
		memcpy(byte(0x809000), faster, sizeof(faster));
	}
	if (c->s < 0x200 || c->s > 0x1df0) c->s = 0x2f0;
	if (more & 0x800000) other[5] = 0x40;
	if (kind == 1) {
		code[0] = more & 0x100 ? 0x54 : 0x44; code[1] = 0x7f; code[2] = more & 0x200 ? 0x80 : 0x7e; code[3] = 0xea;
		c->p &= (uint8_t)~FX; c->a &= more >> 10 & 0x7ff;
		if (!(more >> 12 & 3)) {	/* across the end of 8 KiB, and its last byte is written over; or across that of the bank */
			at = more & 0x4000 ? 0x5ffe : 0xfffe;
			if (more & 0x8000) { code[1] = 0x7e; c->y = (uint16_t)(at + 2 + (more >> 16 & 3) - 1); }
		}
	}
	if (kind == 2) code[0] = 0xcb;
	rfix(c);
	for (now = 0; now < 2; now++) {
		take(&side[now]);
		memcpy(sn.wram + 0x4000, code, 8);
		for (unsigned i = 0; i < 8; i++)
			sn.wram[(at + i) & 0xffff] = code[i];
		memcpy(sn.wram + 0x1e00, other, 8);
		sn.cpu = *c;
		if (kind == 1) sn.cpu.pc = at;
		sn.frame_done = 0;
		switches(r);
		if (kind == 2) step();		/* WAI itself */
		keep_side(&side[now]);
	}
	longest = near_ = 85;
	events = more >> 28;
	if (kind == 2) {
		if (by_hand())
			from_raw(&sn.cpu);
		wais++;
	} else {
		if (!begin()) return 0;
		if (kind == 1) {
			if (!block_move((const uint8_t *)(uintptr_t)st.pc)) return 0;
			catch_up();
			from_raw(&sn.cpu);
			blocks++;
		} else { began = left; run_assembly(); looped++; }
	}
	keep_side(&side[1]);
	take(&side[0]);
	while (follows()) one();
	did = (int)(more >> 24 & 15);
	for (int i = 0; i < did; i++) step();
	keep_side(&side[0]);
	take(&side[1]);
	for (int i = 0; i < did; i++) step();
	if (!did) sn.mdr = side[0].block->mdr;
	keep_side(&side[1]);
	return 1;
}
int main(int n, char **v)
{
	unsigned long count = n > 1 ? strtoul(v[1], NULL, 0) : 200000;
	uint8_t *rom[4];
	unsigned bad = 0;

	rnd_ = n > 2 ? (uint32_t)atoi(v[2]) * 2654435761u | 1 : 12345;
	snes_blind = 1;
	for (int k = 0; k < 4; k++)
		rom[k] = cartridge(k);
	for (int k = 0; k < 4 && !bad; k++) {
		for (int i = 0; i < 2; i++) {
			snes_block = k ? side[i].block : NULL;
			if (k) { map = side[i].map; tables = side[i].tables; none = side[i].none; }
			if (cart_load(rom[k], 0x200000)) { printf("the cartridge is not accepted\n"); return 2; }
			snes_power();
			if (!map[(0xc08000) >> 13]) { printf("skipped: the memory lies too low here\n"); return 3; }
			for (unsigned j = 0; j < 8; j++)	/* behind this map: an address above FFFFFF is one of bank 00 */
				map[4096 + j] = 0xffff0000;
			keep_side(&side[i]);
		}
		st.f_out = (uint32_t)(uintptr_t)enough_;
		st.f_late = (uint32_t)(uintptr_t)late_;
		for (unsigned i = 0; i < sizeof(sn.wram); i += 4)
			*(uint32_t *)(void *)(side[0].block->wram + i) = *(uint32_t *)(void *)(side[1].block->wram + i) = rnd();
		for (unsigned long i = 0; i < count / 4; i++) {
			ref_t c = { 0 }, *is = &side[0].block->cpu;
			uint32_t r = rnd(), at, more = rnd();
			uint8_t code[4], *p;
			int fast, over;

			if (is->waiting | is->stopped) { is->waiting = is->stopped = 0; }
			c.a = (uint16_t)rnd(); c.x = (uint16_t)rnd(); c.y = (uint16_t)rnd();
			if (r & 1) c.x &= 0xff;
			if (r & 2) c.y &= 0xff;
			if ((r & 0x3f0) == 0) c.a = place16();
			c.s = (uint16_t)((r & 12) == 0 ? 0x20 + rnd() % 6 : (r & 12) == 4 ? 0x1ff9 + rnd() % 7 : 0x20 + rnd() % 0x1fe0);
			if ((r & 0xfc0) == 0) c.s = (uint16_t)rnd();
			c.d = (uint16_t)(rnd() % 0x1f80);
			if (r & 0x1000) c.d = 0;
			if ((r & 0x6000) == 0) c.d &= 0xff00;
			if ((r & 0x78000) == 0) c.d = place16();
			if ((r & 0x78000) == 0x8000) c.d = (uint16_t)rnd();
			c.db = (uint8_t)rnd(); if (r & 0x80000) c.db &= 0xbf;
			c.pb = (uint8_t)rnd(); c.pc = (uint16_t)rnd();
			c.p = (uint8_t)rnd();
			if ((r & 0xf00000) != 0) c.p &= (uint8_t)~FD;
			c.e = (r & 0xff000000) == 0;
			rfix(&c);
			take(&side[0]);
			if ((c.pc & 0x7fff) > 0x7ff8 || (c.pc > 0x1ff8 && c.pc < 0x2000)) c.pc -= 8;	/* it runs on: see cpu_mips.h */
			if (!(map[((uint32_t)c.pb << 16 | c.pc) >> 13] & CODE)) c.pc |= 0x8000;
			if (!byte((uint32_t)c.pb << 16 | c.pc)) c.pc |= 0x8000;
			at = (uint32_t)c.pb << 16 | c.pc;
			fast = 1;
			if (i % 16 == 15) {
				code[0] = code[1] = code[2] = code[3] = 0xea;
				longest = near_ = 86;
				if (long_one(&c)) goto look;
				take(&side[0]);
				sn.cpu = c;
				memcpy(side[1].block, side[0].block, sizeof(snes_t));
				at = (uint32_t)c.pb << 16 | c.pc;
			}
			for (unsigned b = 0; b < 4; b++)	/* a page can end here */
				code[b] = byte(at + b) ? *byte(at + b) : 0;
			code[0] = (uint8_t)rnd();
			if (more & 3) { uint16_t o = place16(); code[1] = (uint8_t)o; code[2] = (uint8_t)(o >> 8); }
			if (more & 4) { code[1] = (uint8_t)(rnd() % 8); }
			for (now = 0; now < 2; now++) {
				take(&side[now]);
				for (unsigned b = 0; b < 4; b++)
					if ((p = byte(at + b))) *p = code[b];
				sn.cpu = c;
				if (more & 8) sn.htime = 20;
			}
			/* by the assembly: one, or as many as it can */
			ops[code[0]]++;
			take(&side[1]);
			longest = near_ = 85;
			events = 0;
			if (more & 0x70 && quiet(!(c.p & FI)) >= 85)
				longest = 0x1000000, near_ = 0;
			fast = begin();
			if (fast) {
				if (!near_)
					st.cy = (uint32_t)(left = 0);
				began = left;
				run_assembly();
				if (st.pb > 255 && bad++ < 8)		/* nobody below sees it: sn.cpu.pb is a byte */
					printf("WRONG cartridge %d, instruction %lu: %02x leaves a bank of the program above FF: %x\n", k, i, code[0], st.pb);
				if (left < -1) registers++;
				if (steps_c) in_c++; else in_asm++;
			} else
				step();
			sn.frame_done = 0;
			keep_side(&side[1]);		/* the speed of the pages can be another now */
			/* the same by the C version */
			take(&side[0]);
			over = fast && code[0] == 0xfc && (uint16_t)(c.s - c.pc - 2) < 2;
			do {
				uint16_t from = sn.cpu.pc;

				over |= over_the_end(from, (uint16_t)(from + 3));
				if (fast)
					one();
				else
					step();
				rows++;
				if ((uint16_t)(sn.cpu.pc - from + 130) < 260)
					over |= over_the_end(from, sn.cpu.pc);
			} while (fast && (near_ || bus_wanted()) && follows());
			sn.frame_done = 0;
			keep_side(&side[0]);
			if (over && longest == 85) {	/* the known differences: see cpu_mips.h */
				memcpy(side[1].block, side[0].block, sizeof(snes_t));
				take(&side[1]);
				snes_map();
				keep_side(&side[1]);
				take(&side[0]);
			}
			if (fast)
				side[1].block->mdr = sn.mdr;	/* nobody asks for it before the next instruction */
look:
			side[0].block->frame_done = side[1].block->frame_done = 0;
			for (now = 0; now < 2; now++) {		/* what both would do before anybody looks */
				take(&side[now]);
				if (i % 32 == 0) apu_run();
			}
			if (memcmp(side[0].block, side[1].block, offsetof(snes_t, apu)) ||
			    (i % 32 == 0 && memcmp(side[0].block, side[1].block, offsetof(snes_t, sram) + cart.sram_size))) {
				size_t d = 0;

				while (((uint8_t *)side[0].block)[d] == ((uint8_t *)side[1].block)[d]) d++;
				printf("WRONG cartridge %d, instruction %lu: %02x %02x %02x %02x, %s; first byte that differs: %zu\n", k, i, code[0], code[1],
				       code[2], code[3], i % 16 == 15 && longest == 85 ? "a long one" : !fast ? "C" : longest == 85 ? "assembly, several" : "assembly", d);
				show("before  ", &c, 0, 0);
				show("C       ", &side[0].block->cpu, side[0].block->clock, side[0].block->h);
				show("assembly", &side[1].block->cpu, side[1].block->clock, side[1].block->h);
				if (d == offsetof(snes_t, apu) || ++bad == 8) break;
				memcpy(side[1].block, side[0].block, sizeof(snes_t));
			}
		}
	}
	for (int i = 0; i < 256; i++)
		if (!ops[i]) { printf("WRONG: instruction %02x was never tried\n", i); bad++; }
	printf("%lu loops, %lu blocks, %lu waits; %lu instructions; the assembly began %lu times, %lu times with a register or two pages, and left the first one to C %lu times; %s\n", looped, blocks, wais, rows, in_asm, registers, in_c,
	       bad ? "NOT the same" : "all the same");
	return bad != 0;
}
