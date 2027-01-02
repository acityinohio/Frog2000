/* SPDX-License-Identifier: MIT
 *
 * boards.c: checks ../boards.c together with ../cart.c, which has the helpers and reads the files that are made here.
 * Stand-ins: a picture chip and a sound part that only write down up to which clock they were brought, and sound chips
 * that write down what they got.
 *
 * Most facts stand in the table facts[], one line for a few of them.  A line begins with the file: number, or
 * number.submapper (then the head is NES 2.0), pN and cN: KiB of program and patterns (c0: none), v: vertical
 * mirroring, 4: four name tables, b: battery, rN and kN: KiB of memory without and with battery.  Behind the colon, one
 * after the other:
 *   8000=1f      this write, in the next clock                  8000?1f     a read gives this; A5 was on the bus before
 *   P=0,1,2,3    the 8 KiB of program at 8000, A000, C000, E000
 *   P16=0,1 P32=0   the same in 16 and 32 KiB                   6=          what is at 6000, 6800, 7000, 7800: r plain
 *                                                               memory, p memory that is protected, a number: that
 *                                                               8 KiB of the program, - nothing
 *   C=0,...,7    the 1 KiB of patterns; C2=, C4=, C8= in larger pieces.  m0: of the memory, if there are patterns in
 *                the file too; n0: of the console's name tables, - nothing
 *   w=0          the patterns cannot be written, 1: they can
 *   N=0101       the four name tables are these KiB of the console's (or the cartridge's) memory
 *   T=1,2,3,4    the four name tables are these KiB of the patterns
 *   I=100        the interrupt comes 100 clocks behind the last write, and not before.  Asked in three ways: clock by
 *                clock, in one jump, and cart_irq_at()          I=-         it never comes
 *   i=1          the line is active now                         W=100       so many clocks go by
 *   L=3          so many lines of the picture go by             M=3         the interrupt comes with the third line
 *   !            the reset button
 *   @8010=f0     this byte of the program is changed
 * Behind each write is checked that the picture chip was brought up first if anything changed for it, and that
 * cart_maps() gives the same once more: a state has nothing but nes.board.
 *
 * Behind the table: which boards have conflicts; the EEPROMs as a program talks to them; flash memory; the boards
 * that look at the addresses of the picture chip; what sound chips get and what a battery keeps; all boards with
 * random writes, reads and states, also those that cannot be, for the compiler's checks.
 * Returns 1 if anything is wrong.  boards_mutants.txt has mistakes that it must find.
 *
 *   cc -std=gnu11 -O1 -Wall -Wextra -o boards boards.c && ./boards
 *
 * Written from facts/cartridges.md; the numbers of the facts stand beside them.
 * No source of an emulator was read for it.
 */
#include <stdio.h>
#include "../cart.c"
#include "../boards.c"

/* ---- stand-ins ---- */
nes_t nes;
static int32_t ppu_at, apu_at;
void ppu_to(int32_t clock) { ppu_at = clock; }
unsigned ppu_address(int32_t clock) { ppu_to(clock); return nes.ppu.address; }
void ppu_maps(int32_t clock) { ppu_to(clock); }
void ppu_store(uint8_t *at, uint8_t v) { *at = v; }
void apu_to(int32_t clock) { apu_at = clock; }
int32_t ppu_clock_of(int32_t dot) { return dot / 3; }

static char heard[256];			/* what the sound chips got, as text */
static void hear(const char *who, unsigned reg, unsigned v)
{
	size_t n = strlen(heard);

	snprintf(heard + n, sizeof heard - n, "%s%u=%02x ", who, reg, v);
}
void vrc6_sound_write(unsigned reg, uint8_t v) { hear("v", reg, v); }
int32_t vrc6_sound(unsigned clocks) { return 1000 + (int32_t)clocks; }
void mmc5_sound_write(unsigned reg, uint8_t v) { hear("m", reg, v); }
uint8_t mmc5_sound_read(unsigned reg) { return (uint8_t)reg; }
int32_t mmc5_sound(unsigned clocks) { return (int32_t)clocks; }
void mmc5_sound_seen(uint8_t v) { (void)v; }
bool mmc5_sound_irq(void) { return false; }
bool mmc5_sound_rests(void) { return false; }
void sunsoft5b_write(unsigned reg, uint8_t v) { hear("s", reg, v); }
int32_t sunsoft5b_sound(unsigned clocks) { return (int32_t)clocks; }
void namco163_write(unsigned reg, uint8_t v)		/* the real one has its address elsewhere */
{
	hear("n", reg, v);
	if (!reg)
		nes.board.sound[0] = v;
	else
		nes.board.exram[nes.board.sound[0]++ & 127] = v;
}
uint8_t namco163_read(void) { return nes.board.exram[nes.board.sound[0]++ & 127]; }
int32_t namco163_sound(unsigned clocks) { return 1000 + (int32_t)clocks; }
void vrc7_sound_write(unsigned reg, uint8_t v) { hear("f", reg, v); }
int32_t vrc7_sound(unsigned clocks) { return 1000 + (int32_t)clocks; }

/* ---- counting ---- */
static unsigned checks, wrong;
static const char *line_now = "", *place_now = "";
static void check(bool good, const char *what)
{
	checks++;
	if (!good && wrong++ < 40)
		printf("WRONG: %s\n       in \"%s\"\n       at \"%.40s\"\n", what, line_now, place_now);
}

/* ---- a file ---- */
static uint8_t file[16 + 0x800000];
static int32_t now;			/* the clock of the next access */

static unsigned shift_of(unsigned bytes)
{
	unsigned n = 0;

	while (bytes > 64u << n)
		n++;
	return bytes ? n : 0;
}
static bool load(const char *head)
{
	unsigned mapper = 0, sub = 0, prg = 512, chr = 256, flags = 0, ram = 0, kept = 0, chr_ram = 0;
	bool new_form = false;
	const char *p = head;
	const char *why;
	char *end;

	mapper = (unsigned)strtoul(p, &end, 10);
	if (*end == '.') {
		new_form = true;
		sub = (unsigned)strtoul(end + 1, &end, 10);
	}
	for (p = end; *p && *p != ':'; p++) {
		if (*p == 'p')
			prg = (unsigned)strtoul(p + 1, &end, 10), p = end - 1;
		else if (*p == 'c')
			chr = (unsigned)strtoul(p + 1, &end, 10), p = end - 1;
		else if (*p == 'r')
			ram = (unsigned)(strtod(p + 1, &end) * 1024), p = end - 1;
		else if (*p == 'k')
			kept = (unsigned)(strtod(p + 1, &end) * 1024), p = end - 1;
		else if (*p == 'm')
			chr_ram = (unsigned)strtoul(p + 1, &end, 10) * 1024, p = end - 1;
		else if (*p == 'v')
			flags |= 1;
		else if (*p == '4')
			flags |= 8;
		else if (*p == 'b')
			flags |= 2;
	}
	memset(file, 0, 16);
	memcpy(file, "NES\x1a", 4);
	file[4] = (uint8_t)(prg / 16);
	file[5] = (uint8_t)(chr / 8);
	file[6] = (uint8_t)(mapper << 4 | flags);
	file[7] = mapper & 0xf0;
	if (new_form) {
		file[7] |= 8;
		file[8] = (uint8_t)(mapper >> 8 | sub << 4);
		file[9] = (uint8_t)((chr / 8) >> 8 << 4 | (prg / 16) >> 8);
		file[10] = (uint8_t)(shift_of(kept) << 4 | shift_of(ram));
		file[11] = (uint8_t)shift_of(chr_ram);
	}
	memset(file + 16, 0xff, (size_t)(prg + chr) * 1024);		/* no conflict if nobody wants one */
	nes.cpu.bus = 0xa5;
	why = cart_load(file, 16 + (prg + chr) * 1024);
	if (why) {
		check(false, why);
		return false;
	}
	now = 100;
	nes.board.now = 100;
	heard[0] = 0;
	return true;
}

/* ---- what lies where ---- */
enum { NOTHING = -1, MEMORY = 1000, NAMES = 2000, STRANGE = -2 };
static int of_block(const uint8_t *p, const uint8_t *block, uint32_t size, unsigned a, unsigned piece)
{
	if (!block || p < block || p >= block + size || (unsigned)(p - block) % piece != a % piece)
		return -1;
	return (int)((unsigned)(p - block) / piece);
}
static int program(unsigned a, unsigned piece)
{
	const uint8_t *p = (const uint8_t *)(nes_rd[a >> 11] + a);
	int n;

	if (!nes_rd[a >> 11])
		return NOTHING;
	n = of_block(p, cart.prg, cart.prg_size, a, piece);
	if (n >= 0)
		return nes_wr[a >> 11] ? STRANGE : n;
	n = of_block(p, cart.prg_ram, cart.prg_ram_size, a, 0x800);
	return n >= 0 ? MEMORY + n : STRANGE;
}
static int pattern(unsigned i)				/* the 1 KiB at piece i of the 16 */
{
	const uint8_t *p = (const uint8_t *)(nes_vrd[i] + (i << 10));
	int n;

	if (!nes_vrd[i])
		return nes_vwr[i] ? STRANGE : NOTHING;
	n = of_block(p, cart.chr, cart.chr_size, 0, 0x400);
	if (n >= 0)
		return nes_vwr[i] ? STRANGE : n;
	n = of_block(p, cart.chr_ram, cart.chr_ram_size, 0, 0x400);
	if (n >= 0)
		return n + (cart.chr ? MEMORY : 0);
	n = of_block(p, nes.vram, sizeof nes.vram, 0, 0x400);
	return n >= 0 && nes_vwr[i] == nes_vrd[i] ? NAMES + n : STRANGE;
}

static uintptr_t kept[4][32];
static void keep_maps(void)
{
	memcpy(kept[0], nes_rd, sizeof nes_rd);
	memcpy(kept[1], nes_wr, sizeof nes_wr);
	memcpy(kept[2], nes_vrd, sizeof nes_vrd);
	memcpy(kept[3], nes_vwr, sizeof nes_vwr);
}
static bool same_patterns(void)
{
	return !memcmp(kept[2], nes_vrd, sizeof nes_vrd) && !memcmp(kept[3], nes_vwr, sizeof nes_vwr);
}
static bool same_maps(void)
{
	return same_patterns() && !memcmp(kept[0], nes_rd, sizeof nes_rd) && !memcmp(kept[1], nes_wr, sizeof nes_wr);
}

/* nes_map_new and nes_vrd_new say where the tables have changed */
static bool new_is_told(void)
{
	bool good = nes_vrd_new || !memcmp(kept[2], nes_vrd, sizeof nes_vrd);

	for (unsigned i = 0; i < 32; i++)
		good = good && ((kept[0][i] == nes_rd[i] && kept[1][i] == nes_wr[i]) || nes_map_new >> (i >> 2) & 1);
	return good;
}

static void put(unsigned a, unsigned v)
{
	board_t before;

	cart_to(now);
	if (nes_wr[a >> 11]) {
		*(uint8_t *)(nes_wr[a >> 11] + a) = (uint8_t)v;
		now++;
		return;
	}
	keep_maps();
	ppu_at = -1;
	nes_map_new = nes_vrd_new = 0;
	cart_write((uint16_t)a, (uint8_t)v, now);
	check(new_is_told(), "the tables have changed, and nobody was told");
	check(same_patterns() || ppu_at == now, "the picture chip was not brought up to this write");
	keep_maps();
	before = nes.board;
	cart_maps();
	check(same_maps() && !memcmp(&before, &nes.board, sizeof before),
		"cart_maps() does not give the same once more");
	now++;
	cart_to(now);
}
static uint8_t get(unsigned a)
{
	uint8_t v;

	cart_to(now);
	nes.cpu.bus = 0xa5;
	v = nes_rd[a >> 11] ? *(const uint8_t *)(nes_rd[a >> 11] + a) : cart_read((uint16_t)a, now);
	now++;
	return v;
}

/* ---- time ---- */
enum { FOR_EVER = 200000 };
static void interrupt(int32_t n)			/* n: FOR_EVER: none */
{
	board_t before;
	int32_t k, at = cart_irq_at();

	cart_to(now);
	check(!nes.board.irq || !n, "the interrupt is there already");
	if (!n)
		return;
	before = nes.board;
	for (k = 0; k < (n == FOR_EVER ? 70000 : n + 2) && !nes.board.irq; k++)
		cart_to(now + k + 1);
	if (n == FOR_EVER) {
		check(!nes.board.irq && at == NEVER, "an interrupt came");
		now += k;
		return;
	}
	check(nes.board.irq && k == n, "the interrupt came too early or too late");
	check(at == now + n - 1, "cart_irq_at() says another time");
	nes.board = before;
	cart_to(now + n - 1);
	check(!nes.board.irq, "in a jump it came too early");
	cart_to(now + n);
	check(nes.board.irq, "in a jump it did not come");
	nes.board = before;
	cart_to(now + n / 3);
	cart_to(now + n);
	now += n;
}
static int32_t dot_now(void) { return now * 3; }
static void lines(unsigned n)
{
	while (n--) {
		cart_look(0x0010, LOOK_LOW, dot_now());
		cart_to(now += 40);
		cart_look(0x1010, LOOK_SPRITE_LOW, dot_now());
		cart_to(now += 70);
	}
}

/* ---- the table ---- */
static int number(const char **p)			/* one of a list, as in the head of this file */
{
	int from = 0;
	char *end;

	if (**p == ',')
		++*p;
	if (**p == '-') {
		++*p;
		return NOTHING;
	}
	if (**p == 'm' || **p == 'n')
		from = *(*p)++ == 'm' ? MEMORY : NAMES;
	from += (int)strtol(*p, &end, 10);
	*p = end;
	return from;
}
static void steps(const char *p)
{
	while (*p) {
		unsigned a, v, n = 0;
		int used;

		place_now = p;
		if (*p == ' ') {
			p++;
		} else if (*p == '!') {
			cart_reset();
			p++;
		} else if (sscanf(p, "@%4x=%2x%n", &a, &v, &used) == 2) {
			*(uint8_t *)(nes_rd[a >> 11] + a) = (uint8_t)v;
			p += used;
		} else if (sscanf(p, "I=%u%n", &n, &used) == 1) {
			interrupt((int32_t)n);
			p += used;
		} else if (!strncmp(p, "I=-", 3)) {
			interrupt(FOR_EVER);
			p += 3;
		} else if (sscanf(p, "i=%u%n", &n, &used) == 1) {
			cart_to(now);
			check(nes.board.irq == n, "the line of the interrupt");
			p += used;
		} else if (sscanf(p, "w=%u%n", &n, &used) == 1) {
			for (unsigned i = 0; i < 8; i++)
				check(nes_vwr[i] == (n ? nes_vrd[i] : 0) && nes_vrd[i], "writing to the patterns");
			p += used;
		} else if (sscanf(p, "W=%u%n", &n, &used) == 1) {
			cart_to(now += (int32_t)n);
			p += used;
		} else if (sscanf(p, "L=%u%n", &n, &used) == 1) {
			lines(n);
			p += used;
		} else if (sscanf(p, "M=%u%n", &n, &used) == 1) {
			lines(n - 1);
			check(!nes.board.irq, "a line too early");
			lines(1);
			check(nes.board.irq, "no interrupt in this line");
			p += used;
		} else if (p[0] == 'P' && (p[1] == '=' || p[1] == '1' || p[1] == '3')) {
			unsigned size = p[1] == '=' ? 1 : p[1] == '1' ? 2 : 4;

			p = strchr(p, '=') + 1;
			for (unsigned i = 0; i < 16; i += 4 * size) {
				int bank = number(&p);

				for (unsigned k = 0; k < 4 * size; k++)
					check(program(0x8000 + (i + k) * 0x800, 0x2000 * size) == bank, "the program");
			}
		} else if (!strncmp(p, "6=", 2)) {
			p += 2;
			for (unsigned i = 12; i < 16; i++) {
				const char *from = *p == ',' ? ++p : p;
				int is = program(i << 11, 0x2000);
				int bank = *p == 'r' || *p == 'p' ? (p++, -9) : number(&p);

				check(bank == -9 ? is >= MEMORY && !!nes_wr[i] == (*from == 'r') &&
					(!nes_wr[i] || nes_wr[i] == nes_rd[i]) : is == bank, "6000");
				if (i < 15 && (*p == ' ' || !*p))
					p = from;			/* one for all four */
			}
		} else if (p[0] == 'C' && (p[1] == '=' || p[2] == '=')) {
			unsigned size = p[1] == '=' ? 1 : (unsigned)(p[1] - '0');

			p = strchr(p, '=') + 1;
			for (unsigned i = 0; i < 8; i += size) {
				int bank = number(&p), from = bank < 0 ? 0 : bank / MEMORY * MEMORY;

				for (unsigned k = 0; k < size; k++)
					check(pattern(i + k) == (bank < 0 ? bank :
						from + (bank - from) * (int)size + (int)k), "the patterns");
			}
		} else if (!strncmp(p, "N=", 2)) {
			for (unsigned i = 0; i < 8; i++)
				check(pattern(8 + i) == NAMES + p[2 + (i & 3)] - '0', "the name tables");
			p += 6;
		} else if (!strncmp(p, "T=", 2)) {
			p += 2;
			for (unsigned i = 0; i < 4; i++) {
				int bank = number(&p);

				check(pattern(8 + i) == bank && pattern(12 + i) == bank,
					"name tables from the patterns");
			}
		} else if (sscanf(p, "%4x=%2x%n", &a, &v, &used) == 2) {
			put(a, v);
			p += used;
		} else if (sscanf(p, "%4x?%2x%n", &a, &v, &used) == 2) {
			uint8_t is = get(a);

			if (is != v)
				printf("%04x gives %02x\n", a, is);
			check(is == v, "a read");
			p += used;
		} else {
			check(false, "this line cannot be read");
			return;
		}
	}
}

static const char *const facts[] = {
	/* latches, address or value: M15, L.1, L.2, L.4 */
	"15 p1024 c0: P16=0,1 C8=0 N=0101 8000=05 P16=5,5 8000=04 P16=4,5 8001=0a P16=10,15 8002=85 P=11,11,11,11",
	"15 p1024 c0: 8002=05 P=10,10,10,10 8003=07 P16=7,7 8000=7f P16=63,63 N=0011 fffc=02 P16=2,3 N=0101 w=1",
	"41 p256 c128: P32=0 C8=0 6003=0 P32=3 6024=0 P32=4 N=0011 8010=3 C8=3 601c=0 C8=15 N=0101 8010=1 C8=13 6=-",
	"41 p256 c128: 6004=0 8010=1 6003=0 8010=2 C8=1 6807=0 P32=3 6004=0 8010=7 C8=3 6027=0 ! P32=0 C8=0 N=0101",
	"43 p1536 c0: P32=0 8005=0 P32=5 N=0101 a805=0 P16=10,10 N=0011 b805=0 P16=11,11 8105=0 P32=37 8200=0 P32=-",
	"46 p1024 c1024: P32=0 C8=0 6000=21 P32=2 C8=16 8000=31 P32=3 C8=19 8000=72 P32=2 C8=23 6000=ff P32=30 C8=127",
	"57 p128 c128: P16=0,0 C8=0 N=0101 8000=42 C8=10 8800=31 P32=0 C8=11 8800=a9 P16=5,5 N=0011 C8=11 8000=0 C8=1",
	"58 p128 c64: P32=0 c00d=0 P32=2 C8=1 c0cd=0 P16=5,5 C8=1 N=0011 8007=0 P16=5,5 c03f=0 P32=3 C8=7 N=0101",
	"213 p128 c64: P32=0 c00d=0 P32=2 C8=1 c0cd=0 P16=5,5 C8=1 N=0011",
	"60 p64 c32: P16=0,0 C8=0 8000=1 P16=0,0 ! P16=1,1 C8=1 ! ! P16=3,3 C8=3 ! P16=0,0 C8=0",
	"61 p512 c0: P32=0 N=0101 8003=0 P32=3 8013=0 P16=6,6 8033=0 P16=7,7 808f=0 N=0011 P32=15",
	"62 p2048 c1024: P32=0 bf7f=3 P16=127,127 C8=127 N=0101 8183=2 P32=0 C8=14 N=0011 c000=0 C8=14",
	"225 p2048 c1024: P32=0 ffff=0 P16=127,127 C8=127 N=0011 8040=0 P32=0 C8=0 N=0101 80c5=0 P32=1 C8=5",
	"225: 5800=c 5800?ac 5803=f3 5807?a3 5801?a0 5fff?a3 5000?a5", "255: 9043=0 P16=1,1 C8=3 5802=7 5802?a7",
	"226 p2048 c0: P32=0 N=0011 8000=25 P16=5,5 8000=c4 P32=18 N=0101 8001=1 P32=50 w=1 8001=3 w=0 8ffe=20"
		" P16=64,64",
	"226 p2048 c0: 8000=e5 8001=3 ! P32=0 N=0011 w=1",
	"227 c0: P16=0,0 N=0101 8094=0 P16=5,5 w=0 8095=0 P16=4,5 8014=0 P16=5,0 w=1 8214=0 P16=5,7 8216=0 N=0011",
	"227 c0: 8054=0 P16=21,16 8254=0 P16=21,23 8255=0 P16=20,23 80fd=0 P16=30,31", "227 c0 b: 8094=0 P16=5,5 w=1",
	"228 p1536 c512: P32=0 80a0=0 P16=2,2 80c0=0 P32=1 8800=0 P32=16 9000=0 P32=- 9800=0 P32=32 b80f=3 C8=63"
		" N=0011",
	"229 c256: P32=0 C8=0 8001=0 P32=0 C8=1 8002=0 P16=2,2 C8=2 N=0101 803f=0 P16=31,31 C8=31 N=0011",
	"230 p640 c0: P16=0,7 N=0101 8000=b P16=3,7 ! P32=4 N=0011 8000=65 P16=13,13 N=0101 8000=4 P32=6 ! P16=0,7"
		" N=0101",
	"231 c0: P16=0,0 N=0101 8003=0 P16=2,2 8022=0 P16=2,3 80be=0 P16=30,31 N=0011",
	"232 p256 c0: P16=0,3 8000=8 P16=4,7 c000=2 P16=6,7 bfff=18 P16=14,15 C8=0",
	"232.1 p256 c0: 8000=8 c000=1 P16=9,11",
	"233 p1024 c0: P32=0 N=0001 8000=40 N=0101 8000=80 N=0011 8000=c0 N=1111 8000=25 P16=5,5 ! P32=16 8000=25"
		" P16=37,37",
	"233 p1024 c0: ! ! P32=0", "242 c0: P32=0 N=0101 8028=0 P32=5 802a=0 N=0011 ffff=0 P32=15 6=r",
	"200 p256 c128: 800b=0 P16=11,11 C8=11 N=0011 8003=0 N=0101",
	"200.1 p256 c128: 800f=0 P16=7,7 C8=7 N=0011 800b=0 N=0101",
	"201 p128 c32: 8002=0 P32=2 C8=2 8003=0 P32=3 C8=3",
	"202 p128 c64: 8006=0 P16=3,3 C8=3 N=0101 8007=0 N=0011 P16=3,3 800f=0 P32=3 C8=7 800e=0 P16=7,7",
	"203 p256 c32: 8000=17 P16=5,5 C8=3",
	"212 p128 c64: 800d=0 P16=5,5 C8=5 N=0011 c004=0 P32=2 C8=4 N=0101 6000?a0 6010?20",
	/* latches with one value: M70, M77, M79, M140, M185, M188, M218, M240 */
	"70 p256 c128: P16=0,15 C8=0 8010=f3 P16=15,15 C8=3 ffff=2f P16=2,15 C8=15 N=0011", "70 v: 8010=ff N=0101",
	"152 p128 c128: N=0000 8010=a5 P16=2,7 C8=5 N=1111 8010=25 N=0000",
	"78.1 p128 c128: 8010=a3 P16=3,7 C8=10 N=0000 8010=ab N=1111", "78 p128: 8010=8 N=1111",
	"78.3 p128 c128: 8010=72 P16=2,7 C8=7 N=0011 8010=8 N=0101", "78 4: 8010=0 N=0011 8010=8 N=0101",
	"77 p128 c32: N=0123 8010=21 P32=1 C=4,5,m2,m3,m4,m5,m6,m7 8010=f3 P32=3 C=30,31,m2,m3,m4,m5,m6,m7",
	"79 p64 c64: 4100=b P32=1 C8=3 N=0011 5f00=2 P32=0 C8=2 4200=b P32=0 C8=2 8000=b C8=2 6100=b C8=2",
	"146 p64 c64 v: 4100=d P32=1 C8=5 N=0101", "133 p64 c32: 4120=7 P32=1 C8=3 4120=0 P32=0 C8=0",
	"113 p256 c128: N=0011 4100=3d P32=7 C8=5 N=0011 4100=c2 P32=0 C8=10 N=0101 8000=0 C8=10",
	"86 p128 c64: 6000=73 P32=3 C8=7 7000=0 P32=3 6fff=20 P32=2 C8=0 6=-",
	"87 p32 c32: P32=0 6000=1 C8=2 7fff=2 C8=1 6000=3 C8=3 8000=0 C8=3 6=-",
	"89 p128 c128: 8010=93 P16=1,7 C8=11 N=0000 8010=7c P16=7,7 C8=4 N=1111",
	"93 p128 c0: C8=- 8010=31 P16=3,7 C8=0 w=1 8010=70 P16=7,7 C8=-",
	"94 p128 c0: 8010=14 P16=5,7 8010=fc P16=7,7 C8=0",
	"97 p256 c0: P16=15,0 N=0011 8000=85 P16=15,5 N=0101 c000=1 P16=15,5 8000=1f P16=15,15 N=0011",
	"140 p128 c128: 6000=2a P32=2 C8=10 8000=0 P32=2 7fff=35 P32=3 C8=5 6=-",
	"180 p128 c0: P16=0,0 8010=3 P16=0,3 8010=f P16=0,7",
	"184 p32 c32: C4=0,4 6000=21 C4=1,6 7fff=77 C4=7,7 8000=0 C4=7,7 P32=0 6=-",
	"185.4 p32 c8: C8=0 8010=1 C8=- 8010=4 C8=0", "185.5 p32 c8: C8=- 8010=1 C8=0",
	"185.6 p32 c8: 8010=2 C8=0 8010=3 C8=-",
	"185.7 p32 c8: 8010=ff C8=0 8010=0 C8=-",
	"185 p32 c8: C8=- 8010=0f C8=0 8010=f0 C8=- 8010=33 C8=0 8010=13 C8=- 8010=11 C8=0",
	"185 p32 c8: 8010=22 C8=0 8010=20 C8=- 8010=ff C8=0 8010=0 C8=- 8010=21 C8=0 P32=0",
	"188 p256 c0: P16=8,7 8010=3 P16=11,7 8010=8 P16=0,7 6=- 6000?a0 C8=0",
	"218 p32 c0: P32=0 C=n0,n0,n1,n1,n0,n0,n1,n1 N=0011", "218 p32 c0 v: C=n0,n1,n0,n1,n0,n1,n0,n1 N=0101",
	"218 p32 c0 4: C=n0,n0,n0,n0,n1,n1,n1,n1 N=0000", "218 p32 c0 4v: C=n0,n0,n0,n0,n0,n0,n0,n0 N=1111",
	"240 p512 c128: 4120=5a P32=5 C8=10 5800=f1 P32=15 C8=1 8000=22 C8=1 6=r",
	"241 c0: 8000=7 P32=7 5ff0?e5 5fef?a5 6=r ffff=f P32=15",
	"246 c512: P=0,0,0,63 6000=1 6001=2 6002=3 P=1,2,3,63 6003=4 P=1,2,3,4 6004=5 6005=6 6006=7 67ff=ff"
		" C2=5,6,7,255",
	"246 c512: 6=-,r,r,r 6800=12 6800?12 6000?a5 P=0,0,0,63 8000=1 P=0,0,0,63",
	/* M72 */
	"72 p128 c128: 8010=83 P16=3,7 8010=4 P16=3,7 8010=c5 P16=5,7 C8=5 8010=c6 P16=5,7 C8=5 8010=46 8010=0 8010=4f"
		" P16=5,7 C8=15",
	"92 p256 c128: P16=0,0 8010=8c P16=0,12 C8=0 8010=0 8010=c7 P16=0,7 C8=7",
	/* M244 */
	"244 p128 c64: 8010=1 P32=1 8010=21 P32=2 8010=11 P32=2 8010=31 P32=1 8010=3 P32=3 C8=0",
	"244 p128 c64: 8010=9 C8=1 8010=19 C8=2 8010=29 C8=1 8010=2a C8=4 8010=49 C8=4 8010=59 C8=2 8010=79 C8=6"
		" 8010=39 C8=4 P32=0",
	/* M36, M150, M163 */
	"36 p128 c128: P32=0 4200=f C8=15 4102=10 4100=0 4100?95 P32=0 8000=0 P32=1 4103=10 4100=0 4100?a5 8000=0"
		" P32=2",
	"36 p128 c128: 4102=30 4101=10 4100=0 4100?85 4101=0 4100=0 4100?b5 ffff=0 P32=3 4103=10 4100=0 4100?85"
		" 4200?a5",
	"150 p128 c128: 4100=4 4101=1 4100=6 4101=2 C8=6 4100=2 4101=1 C8=14 4100=5 4101=3 P32=3 4101?a3 4100?a5",
	"150: N=0001 4100=7 4101=2 N=0011 4101=4 N=0101 7f01=6 N=1111 4101=0 N=0001 8100=5 4101=2 N=0011",
	"243 p64 c128: 4100=2 4101=1 4100=4 4101=1 4100=6 4101=2 C8=13 4100=5 4101=1 P32=1",
	"163 p1024 c0: P32=3 C8=0 5300=4 P32=0 5000=5 P32=5 5200=1 P32=21 5200=2 P32=21 5300=0 P32=23 6=r",
	"163 p2048 c0: 5300=4 5200=1 P32=16 5200=2 P32=32 5300=5 5000=1 P32=34 5000=8 P32=40 5200=1 P32=40 5300=2"
		" 5200=1 P32=27",
	"163: 5500?a5 5100=4 5500?a1 5100=1 5500?a5 5101=1 5500?a1 5101=2 5500?a1 5101=1 5500?a5 5400?a5",
	"163: 5300=4 5400=5 5700=1 5600=2 P32=0 5500=4 5500?a5 50ff=5 P32=5",
	/* homebrew: M28, M30 */
	"28 p1024 c0: P16=62,63 5000=80 8000=0 5000=81 8000=5 P16=10,11 N=0000 5000=80 8000=1 N=1111 8000=2 N=0101"
		" 8000=3 N=0011",
	"28 p1024 c0: 5000=81 8000=5 5000=1 8000=2 5000=80 ffff=10 P16=8,9 8000=20 P16=12,13 8000=30 P16=4,5 8000=4"
		" P16=10,11",
	"28 p1024 c0: 5000=81 8000=5 5000=1 8000=7 5000=80 8000=8 P16=10,11 8000=18 P16=10,11 8000=28 P16=10,15"
		" 8000=38 P16=10,7",
	"28 p1024 c0: 5000=81 8000=5 5000=1 8000=7 5000=80 8000=c P16=11,11 8000=1c P16=11,11 8000=2c P16=15,11"
		" 8000=3c P16=7,11",
	"28 p1024 c0: 5fff=0 8000=2 C8=2 8000=13 C8=3 5000=80 8000=0 5000=0 8000=10 N=1111 8000=0 N=0000 5000=1"
		" 8000=10 N=1111",
	"28 p1024 c0: 5000=80 8000=2 5000=1 8000=10 N=0101 4444=81 8000=0 P16=62,63 ! P16=62,63",
	"30 c0: P16=0,31 C8=0 6=- 8010=ff P16=31,31 C8=3 N=0011 8010=23 P16=3,31 C8=1 @c010=7 c010=ff P16=7,31",
	"30 c0 v: N=0101",
	"30 c0 4: 8010=80 N=1111 8010=0 N=0000", "30 c0 4v: T=24,25,26,27 8010=80 T=24,25,26,27",
	"30.1 c0: @c010=0 8010=3 P16=0,31 c010=3 P16=3,31", "30.2 c0: @8010=3 8010=7 P16=3,31",
	"30.3 c0: N=0101 8010=80 N=0101 c010=83 P16=3,31 N=0011", "30.4 c0: 8010=3 P16=0,31 c010=3 P16=3,31",
	/* Bandai: M16 */
	"16.5 p256 k.25: 8000=1 8001=2 8002=3 8003=4 8004=5 8005=6 8006=7 8007=ff C=1,2,3,4,5,6,7,255 8008=f3 P16=3,15"
		" 6000?b5",
	"16.5 p256: 8009=0 N=0101 8009=1 N=0011 8009=2 N=0000 8009=3 N=1111 6008=2 P16=0,15 6=- fff8=4 P16=4,15"
		" 5000?a5 6000?b5",
	"16.5: 800b=64 800c=01 I=- 800a=1 I=356 800b=5 i=1 800c=0 i=1 800a=0 i=0 I=- 800a=1 I=5 800a=1 I=5 800a=0",
	"16.5: 800b=0 800c=0 800a=1 I=0 800a=0 800b=10 800a=1 W=4 800b=20 800c=5 I=10",
	"16.4 p256: 8008=2 P16=0,15 6008=2 P16=2,15 600b=10 600c=0 600a=1 I=16 600a=0 i=0 I=- 600b=2 600c=1 600a=1"
		" I=258 6000?a5",
	"16.4: 600b=0 600c=0 600a=1 I=0 600b=10 600c=0 i=1 600a=1 W=4 600b=20 I=32 7ffa=0 i=0",
	"16 p256: 7ff8=3 P16=3,15 fff8=4 P16=4,15 600b=3 600c=0 600a=1 I=3 600a=0 800b=4 800c=0 800a=1 I=4 6=-",
	"153 p512 c0 b: P16=0,15 C8=0 6=- 8000=1 P16=16,31 8008=3 P16=19,31 8003=0 P16=3,15 800d=20 6=r 6000=12"
		" 6000?12 800d=0 6=-",
	"153 p512 c0: 6000?a5 8009=2 N=0000 800b=7 800a=1 I=7 8004=1 P16=0,15 6008=1 P16=0,15",
	"157 p256 c0: 6000?b5 8008=2 P16=2,15 6=- C8=0 800b=7 800a=1 I=7",
	"159 p256: 8008=2 P16=2,15 6000?b5 8001=5 C=0,5,0,0,0,0,0,0",
	/* Jaleco: M18 */
	"18: P=0,0,0,63 6=- 8000=5 8001=1 8002=f 8003=3 9000=1 9001=2 P=21,63,33,63 8000=f6 P=22,63,33,63 8001=f0"
		" P=6,63,33,63",
	"18: a000=1 a001=2 a002=3 a003=4 b000=5 b001=6 b002=7 b003=8 c000=9 c001=a c002=b c003=c d000=d d001=e d002=f"
		" d003=f"
		" C=33,67,101,135,169,203,237,255 dfff=0 C=33,67,101,135,169,203,237,15",
	"18: f002=0 N=0011 f002=1 N=0101 f002=2 N=0000 f002=3 N=1111 9002=1 6=p 9002=3 6=r 9002=2 6=-",
	"18: e000=3 e001=2 e002=1 e003=0 f000=0 I=- f001=1 I=292 f000=0 i=0 f001=1 f001=0 f000=0 f001=3 I=292 f001=0"
		" i=0",
	"18: e000=3 e001=2 e002=1 e003=1 f000=0 f001=5 I=36 f001=0 f000=0 f001=7 I=36 f001=0 f000=0 f001=9 I=4 f001=0"
		" f001=5 I=47",
	"18: e003=1 f000=0 f001=1 I=4097 f001=1 i=0", "18: e003=1 e000=2 f000=0 f001=f I=3 f001=0 f001=3 I=15",
	/* Namco: M19, M210, M206 */
	"19: P=0,0,0,63 e000=41 e800=2 f000=ff P=1,2,63,63 8000=1 8800=2 9000=3 9800=4 a000=5 a800=6 b000=7 b800=df"
		" C=1,2,3,4,5,6,7,223",
	"19: c000=0 c800=10 d000=e0 d800=e1 T=0,16,n0,n1 c000=fe c800=ff T=n0,n1,n0,n1 bfff=9 C=0,0,0,0,0,0,0,9",
	"19: 8000=e0 8800=e1 a000=ff C=n0,n1,0,0,n1,0,0,0 e800=40 C=224,225,0,0,n1,0,0,0 e800=80 C=n0,n1,0,0,255,0,0,0",
	"19.3 c128 m32: 8000=e5 a000=ff C=m5,0,0,0,m31,0,0,0 c000=e1 T=n1,0,0,0",
	"19: f800=40 6=r f800=4e 6=r,p,p,p f800=4f 6=p f800=0 6=p f800=c0 6=p f800=42 6=r,p,r,r", "19.3: 6=-",
	"19: 5000=f0 5800=ff I=15 W=9 5000?ff i=1 5800?7f i=1 5000=0 i=0 I=255 57ff=1 5800=7f i=0 I=- 5000=f0 5800=f0"
		" I=3855",
	"19: 5000=34 5800=12 5000?34 5800?12 5800=92 W=5 5000?39 5800?12", "19: 4000=1 7fff=1 6=p",
	"210.1 r8: e000=41 e800=2 f000=3 P=1,2,3,63 N=0011 8000=1 b800=e1 C=1,0,0,0,0,0,0,225 6=- c000=1 6=r c7ff=0"
		" 6=-",
	"210.1 r2: c000=1 6=r 6000=12 7800?12", "210 b: e000=40 N=0011 c000=1 6=r",
	"210.2 r8: 6=- c000=1 6=- e000=0 N=0000",
	"210: e000=40 N=0101 e000=80 N=1111 e000=c0 N=0011 P=0,0,0,63 6000?a5",
	"76 p128 c128: P=0,1,14,15 C2=4,5,6,7 8000=2 8001=3 C2=3,5,6,7 8000=5 9fff=3f C2=3,5,6,63 8000=6 8001=5 8000=7"
		" 8001=6 P=5,6,14,15",
	"88 p128 c128: C=0,1,2,3,68,69,70,71 8000=0 8001=5 C=4,5,2,3,68,69,70,71 8000=4 8001=7f C=4,5,2,3,68,69,127,71"
		" N=0011 a001=0 P=0,1,14,15",
	"154 p128 c128: N=0000 c000=40 N=1111 8000=0 N=0000 8000=47 N=1111 8001=5 P=0,5,14,15 N=0000",
	"95 p128 c32: N=0000 8000=0 8001=22 N=1100 C=2,3,2,3,4,5,6,7 8000=1 8001=2a N=1111 8000=0 8001=2 N=0011 8000=2"
		" 8001=3f C=2,3,10,11,31,5,6,7",
	/* Konami: M21, V */
	"21.1 r8 c512: P=0,0,62,63 8000=ff a000=2 P=31,2,62,63 9004=2 P=62,2,31,63 9000=0 N=0101 9000=1 N=0011 9002=2"
		" N=0000 9000=3 N=1111",
	"21.1 r8: 6=- 9004=1 6=r 9004=0 6=- 8006=5 a006=6 P=5,6,62,63",
	"21.1 r2: 9004=1 6=r,r,-,- 6000=12 6800?12 7000?a5",
	"21.1 c512: b000=1 b002=f2 b004=3 b006=4 c000=5 c002=6 c004=7 c006=8 d000=9 d002=a d004=b d006=c e000=d e002=e"
		" e004=f e006=1f"
		" C=289,67,101,135,169,203,237,511",
	"21.2 c512: b000=1 b040=2 b080=3 b0c0=4 C=33,67,0,0,0,0,0,0 b002=5 C=37,67,0,0,0,0,0,0",
	"21: b000=1 b002=2 b004=3 b006=4 C=33,67,0,0,0,0,0,0 b040=3 b080=4 b0c0=5 C=49,84,0,0,0,0,0,0 6=r 9080=2"
		" P=62,0,0,63",
	"22 p128 c128: b000=2 b002=1 b001=4 b003=2 C=9,18,0,0,0,0,0,0 e001=f e003=ff C=9,18,0,0,0,0,0,127 9003=ff"
		" N=0011 9002=fe N=0101",
	"22.0 p128 c128: 8003=5 a001=6 P=5,6,14,15 6000?a4 6fff=1 6000?a5 6000=fe 6800?a4 7000?a5 7000=1 6000?a4",
	"23.3: 9000=ff N=0011 9002=0 N=0101 9003=3 N=0011 P=0,0,62,63 b000=1 b001=f2 b002=3 b003=4 C=33,67,0,0,0,0,0,0"
		" f002=2 f000=f I=-",
	"23.1: b001=2 b002=3 C=32,3,0,0,0,0,0,0 9000=2 N=0000 9002=2 P=62,0,0,63",
	"23.2: b004=2 b008=3 C=32,3,0,0,0,0,0,0 b001=5 C=37,3,0,0,0,0,0,0",
	"23: b000=1 b001=2 b002=3 b003=4 C=33,67,0,0,0,0,0,0 b004=5 b008=6 C=81,70,0,0,0,0,0,0 9000=ff N=0011 9000=2"
		" N=0000 6=r",
	"25.1: b002=2 b001=3 C=32,3,0,0,0,0,0,0", "25.3: b002=2 b001=3 C=32,3,0,0,0,0,0,0 9001=ff N=0011",
	"25.2: b008=2 b004=3 C=32,3,0,0,0,0,0,0",
	"25: b002=2 b001=3 C=32,3,0,0,0,0,0,0 b008=4 b004=5 C=64,5,0,0,0,0,0,0 6=r",
	"21.1: f000=f f002=f f004=2 I=114 f006=0 i=0 I=-", "21.1: f000=e f002=f f004=2 I=228",
	"21.1: f000=d f002=f f004=2 I=341",
	"21.1: f000=c f002=f f004=2 I=455 f004=0 i=0 I=-", "21.1: f000=0 f002=f f004=6 I=16 f006=0 i=0 I=-",
	"21.1: f004=2 I=29099",
	"21.1: f000=f0 f002=ff f004=7 I=16 f006=0 i=0 I=15 f006=0 I=15 f004=6 I=16", "21.1: f004=5 I=- f006=0 I=256",
	"21.1: f000=f f002=f f004=3 I=114 f006=0 I=113 f006=0 I=112 f006=0 I=113 f004=3 I=114 W=500 i=1",
	"21.1: f004=1 I=- f006=0 I=29099",
	"21.1: f000=f f002=f f004=2 W=50 f000=0 f002=0 I=62 f006=0 f004=0 I=-",
	"23.2: f000=c f004=f f008=6 I=4 f00c=0 i=0",
	/* M24 */
	"24 p256: P=0,1,0,31 8000=3 c000=1f P=6,7,31,31 8003=f4 c003=2 P=8,9,2,31 6=- b003=a0 6=r b003=20 6=-",
	"24: d000=1 d001=2 d002=3 d003=4 e000=5 e001=6 e002=7 e003=8 C=1,2,3,4,5,6,7,8 N=0101 b003=21"
		" C=0,1,2,3,2,3,4,5 N=1010"
		" b003=22 C=1,2,3,4,4,5,6,7 b003=23 C=1,2,3,4,4,5,6,7 b003=1 C=1,1,2,2,3,3,4,4 b003=2"
			" C=1,2,3,4,5,5,6,6",
	"24: b003=24 N=0011 b003=28 N=0000 b003=2c N=1111 b003=20 N=0101",
	"24: e000=5 e001=6 e002=7 e003=8 b003=30 T=6,7,8,9 b003=34 T=6,8,7,9 b003=38 T=6,6,8,8 b003=3c T=7,9,7,9"
		" b003=31 T=5,6,7,8"
		" b003=35 T=5,6,7,8 b003=39 T=5,6,7,8 b003=3d T=5,6,7,8 b003=32 T=7,8,7,8 b003=3a T=7,8,7,8 b003=36"
			" T=7,7,8,8"
		" b003=3e T=7,7,8,8 b003=33 T=6,8,7,9 b003=37 T=6,7,8,9 b003=3b T=7,9,7,9 b003=3f T=6,6,8,8 b003=10"
			" T=7,7,8,8",
	"24: f000=ff f001=2 I=114 f002=0 i=0 I=- f003=0 i=0",
	"26: f000=ff f002=2 I=114 f001=0 i=0 d001=7 C=0,0,7,0,0,0,0,0 b003=24 N=0011",
	/* M73, M56, M75, M85 */
	"73 p128 c0: f000=3 P16=3,7 C8=0 8000=c 9000=f a000=f b000=ff c000=2 I=4 d000=0 i=0 I=- 6=r",
	"73: 8000=c 9000=f a000=f b000=f c000=3 I=4 d000=0 i=0 I=3 c000=0 i=0 I=- c000=2 I=4",
	"73: b000=f c000=2 I=4096",
	"73: 9000=f a000=2 b000=1 c000=6 I=16 c000=7 I=16 d000=0 I=15 c000=7 W=4 c000=1 I=- d000=0 I=60683",
	"56 p128 c128: f000=1 f001=2 f002=3 P=1,2,3,15 f400=9 f407=8 C=9,0,0,0,0,0,0,8 f003=5 8000=8 9000=f a000=f"
		" b000=f c000=ff I=8 e000=1",
	"56: 8000=8 9000=f a000=f b000=f c000=ff I=8 d000=ff i=0 I=7 c000=0 i=0 I=- c000=ff I=8",
	"75 p128 c128: 8000=1 a000=2 c000=3 P=1,2,3,15 e000=5 f000=6 C4=5,6 9000=6 C4=21,22 9000=2 C4=21,6 9000=1"
		" N=0011 C4=5,6 9000=0 N=0101",
	"75 4: N=0123 9000=1 N=0123", "151 p128 c128: N=0123 8000=ff P=15,0,0,15",
	"85.2 r8: 8000=1 8010=2 9000=ff P=1,2,63,63 a000=1 a010=2 b000=3 b010=4 c000=5 c010=6 d000=7 d010=ff"
		" C=1,2,3,4,5,6,7,255 8008=3 P=3,2,63,63",
	"85.2 r8: e000=0 N=0101 e000=1 N=0011 e000=2 N=0000 e000=3 N=1111 6=- e000=80 6=r e010=ff f000=2 I=114 f010=0"
		" i=0",
	"85.1: 8008=2 P=0,2,0,63 a008=5 C=0,5,0,0,0,0,0,0 e008=fe f000=6 I=2 f008=0 i=0 8010=4 P=4,2,0,63",
	"85: 8008=2 P=0,2,0,63 8010=3 P=0,3,0,63",
	/* Irem: M32, M65 */
	"32 p256: P=0,0,30,31 8000=ff a000=6 P=31,6,30,31 9000=3 P=30,6,31,31 N=0011 9fff=0 N=0101",
	"32: b000=1 b001=2 b002=3 b003=4 b004=5 b005=6 b006=7 bfff=ff C=1,2,3,4,5,6,7,255",
	"32.1: N=1111 9000=3 N=1111 P=0,0,62,63",
	"65: P=0,1,62,63 8000=5 a000=6 P=5,6,62,63 9000=80 P=62,6,5,63 9000=7f P=5,6,62,63 8001=9 P=5,6,62,63 c000=9"
		" P=5,6,62,63",
	"65: 9001=0 N=0101 9001=80 N=0011 9001=40 N=0000 9001=c0 N=0000 b000=1 b001=2 b002=3 b003=4 b004=5 b005=6"
		" b006=7 b007=ff C=1,2,3,4,5,6,7,255",
	"65: 9006=64 9004=0 9003=80 W=200 i=1 9003=80 i=0 I=-",
	"65: 9005=1 9006=2 I=- 9004=0 I=- 9003=80 I=258 9003=80 i=0 I=- 9004=0 I=258 9004=0 i=0 W=8 9003=0 I=- 9003=80"
		" I=249",
	/* Sunsoft: M67, M68 */
	"67 p256 c128: 8800=1 9800=2 a800=3 b800=ff C2=1,2,3,63 f800=3 P16=3,15 e800=0 N=0101 e800=1 N=0011 e800=2"
		" N=0000 ffff=14 P16=4,15",
	"67: c800=1 c800=2 I=- d800=10 I=259 d800=10 i=1 d800=0 i=1 8000=0 i=0 c800=5 d800=0 c800=0 c800=4 d800=10 I=5"
		" 9000=0 i=0 I=- e800=3 N=1111",
	"68 p256: 8000=1 9000=2 a000=3 b000=7f C2=1,2,3,127 f000=13 P16=3,15 6=r f000=3 6=- 6000?a5 e000=1 N=0011"
		" e000=0 N=0101 e000=2 N=0000",
	"68: c000=5 d000=86 e000=10 T=133,134,133,134 e000=11 T=133,133,134,134 e000=12 T=133,133,133,133 e000=13"
		" T=134,134,134,134 e000=3 N=1111",
	"68.1 p144 r8: f000=8 P16=0,7 f000=fb P16=3,7 f000=3 P=-,-,14,15 8000?a5 @c000=12 6000=0 W=107517 8000?ff"
		" bfff?ff 8000?a5 7fff=0 8000?ff",
	/* Taito: M33, M80 */
	"33 c512: 8000=5 8001=3f P=5,63,62,63 N=0101 8000=45 P=5,63,62,63 N=0011 8002=1 8003=ff a000=9 a001=a a002=b"
		" bfff=ff C=2,3,510,511,9,10,11,255",
	"33: c001=4 P=0,4,62,63 e003=7 C=0,1,0,1,0,0,0,7",
	"48: 8000=45 N=0101 P=5,0,62,63 e000=40 N=0011 a003=7 C=0,1,0,1,0,0,0,7 e000=0 N=0101",
	"48: c000=fc c001=0 c002=0 M=4 c003=0 i=0 L=9 i=0 c002=0 c000=fe c001=0 M=2 dffc=ff",
	"80: 7ef0=5 7ef1=7 7ef2=1 7ef3=2 7ef4=3 7ef5=ff C=4,5,6,7,1,2,3,255 7efa=3 7efc=4 7efe=ff P=3,4,63,63 7efb=5"
		" 7efd=6 7eff=7 P=5,6,7,63",
	"80: N=0011 7ef6=1 N=0101 7ef6=0 7ef7=1 N=0011 7e7a=7 P=7,0,0,63 7f7a=8 P=7,0,0,63 7f00?a5 7ef8=a3 7f00=12"
		" 7f80?12 7f00?12 7ef9=0 7f00?a5 6=-",
	"207: 7ef0=85 C=4,5,0,1,0,0,0,0 N=1100 7ef1=80 N=1111 7ef6=1 N=1111 7ef8=a3 7f7f=5 7fff?5",
	"207.0 k.125: 7ef8=a3 7f7f=5 7fff?5",
	"82 p128: 7efa=10 7efb=14 7efc=1b P=4,5,6,15 7ef0=9 7ef1=a 7ef2=1 7ef3=2 7ef4=3 7ef5=4 C=8,9,10,11,1,2,3,4"
		" 7ef6=2 C=1,2,3,4,8,9,10,11 N=0011 7ef6=1 N=0101",
	"82: 6000?00 7ef7=ca 6000=12 6000?12 6800?00 7ef8=69 6800=13 6800?13 7ef9=84 7000=14 7000?14 7400?00 7ef7=0"
		" 6000?00 6800?13 6=-",
	/* disk games: M40 */
	"40 p64 c0: P=4,5,0,7 6=6 e000=3 P=4,5,3,7 I=- a000=0 I=4096 8000=0 i=0 I=- a000=0 W=100 8000=0 a000=0 I=4096"
		" N=0011 c000=1 P=4,5,3,7",
	"50 p128 c0: P=8,9,0,11 6=15 4022=8 P=8,9,8,11 4022=1 P=8,9,4,11 4022=2 P=8,9,1,11 4022=4 P=8,9,2,11 4022=9"
		" P=8,9,12,11 4122=1 I=4096 4122=0 i=0 I=-",
	"42 p128 c128: P32=3 6=0 e000=5 6=5 e001=8 N=0011 e001=0 N=0101 8000=3 C8=3 f000=6 6=6 fffc=17 6=7 e002=2"
		" I=24576 i=1 e002=0 i=0 I=-",
	/* copies: M56 */
	"91 p128: 6000=1 6001=2 6002=3 6fff=4 C2=1,2,3,4 7000=3 7001=4 P=3,4,14,15 N=0101 L=20 i=0 7007=0 M=8 7007=0"
		" i=0 M=8 7006=0 i=0 L=20 i=0",
	"112: P=0,1,62,63 8000=0 a000=3 8000=1 a000=4 P=3,4,62,63 8000=2 a000=9 8000=3 a000=b 8000=4 a000=1 8000=5"
		" a000=2 8000=6 a000=3 8000=7 a000=ff"
		" C=8,9,10,11,1,2,3,255 N=0101 e000=1 N=0011",
	"117: 8000=1 8001=2 8002=3 P=1,2,3,63 a000=1 a001=2 a002=3 a003=4 a004=5 a005=6 a006=7 a007=ff a008=1"
		" C=1,2,3,4,5,6,7,255 d000=1 N=0011 d000=0 N=0101",
	"117: c001=2 e000=1 M=3 c002=0 i=0 M=3 e000=0 i=0 L=10 i=0 c003=1 e000=1 M=2",
	/* an MMC3 and something else: M37, M114, M205 */
	"37 p256: P=0,1,6,7 C8=0 6000=2 P=0,1,6,7 6000=3 P=8,9,14,15 C8=0 6000=4 P=16,17,30,31 C8=16 7fff=6"
		" P=16,17,30,31 6000=7 P=24,25,30,31 C8=16",
	"37 p256: 6000=7 a001=0 6000=0 P=24,25,30,31 a001=c0 6000=0 P=24,25,30,31 a001=80 6000=0 P=0,1,6,7 c000=2"
		" c001=0 e001=0 M=3 e000=0 i=0 6=- a000=1 N=0011",
	"44 p1024 c1024: P=0,1,14,15 C8=0 a001=85 P=80,81,94,95 C8=80 a001=86 P=96,97,126,127 C8=96 a001=87"
		" P=96,97,126,127 a001=1 P=16,17,30,31 C8=16",
	"45 p1024 c1024 b: P=0,1,62,63 6000=80 6000=10 6000=1e 6000=30 P=16,17,30,31 C=384,385,386,387,388,389,390,391"
		" 6=- 6000=0 C=256,257,258,259,260,261,262,263"
		" 6000=20 6000=8 6000=70 P=32,33,46,47 C=0,1,0,1,0,1,0,1 6=r 6000=ff P=32,33,46,47",
	"45.0 p1024 c1024: a001=80 6000=80 6000=10 6000=1e 6000=70 P=16,17,30,31 C4=96,97 6=- 6000=0 6000=0 6000=0"
		" P=16,17,30,31 C4=96,97",
	"45 p1024 c1024: a001=0 6000=80 C=0,0,0,0,0,0,0,0 a001=80 6000=80 C=128,128,128,128,128,128,128,128",
	"47 p256: P=0,1,14,15 C8=0 6000=1 P=16,17,30,31 C8=16 a001=0 6000=0 C8=16 6=-",
	"49 c512: P32=0 6000=1 P=0,1,14,15 6000=41 P=16,17,30,31 C8=16 6000=c1 P=48,49,62,63 C8=48 6000=e0 P32=14"
		" a001=0 6000=0 P32=14",
	"52 p1024 c1024: P=0,1,30,31 C8=0 6=- 6800=f P=112,113,126,127 C8=32 6=r 6800=0 P=112,113,126,127 !"
		" P=0,1,30,31 6=- 6800=58 P=0,1,14,15 C8=16",
	"52 p1024 c1024: 6800=20 C8=64 P=0,1,30,31 ! 6800=45 P=64,65,94,95 C8=32 ! a001=0 6800=f P=0,1,30,31",
	"74: 8000=2 8001=8 8000=3 8001=9 8000=4 8001=a C=0,1,2,3,m0,m1,10,7",
	"192: 8000=2 8001=8 8000=3 8001=9 8000=4 8001=a 8000=5 8001=b C=0,1,2,3,m0,m1,m2,m3",
	"194: C=m0,m1,2,3,4,5,6,7 8000=2 8001=2 C=m0,m1,2,3,2,5,6,7",
	"191: 8000=2 8001=80 8000=3 8001=81 8000=4 8001=7f C=0,1,2,3,m0,m1,127,7",
	"245 p1024 c0: P=0,1,62,63 C8=0 8000=0 8001=2 P=64,65,126,127 C8=0 8000=80 C4=1,0",
	"115 p256 c512: P=0,1,30,31 6000=a4 P=8,9,10,11 6000=83 P=6,7,6,7 6001=1 C8=32 6000=0 P=0,1,30,31 6001=0 C8=0"
		" 6=-",
	"114 p256: a000=4 c000=5 P=5,1,30,31 a000=5 c000=6 P=5,6,30,31 a000=1 c000=21 C=0,1,2,3,4,33,6,7 a000=2"
		" c000=22 C=0,1,34,35,4,33,6,7"
		" a000=0 c000=24 C=36,37,34,35,4,33,6,7 a000=3 c000=25 a000=6 c000=26 a000=7 c000=27"
			" C=36,37,34,35,38,33,39,37",
	"114 p256: 8001=1 N=0011 8001=0 N=0101 8000=1 N=0101 a001=2 c001=0 e001=0 M=3 e000=0 i=0 6000=84 P=8,9,8,9"
		" 6001=1 a000=44 c000=3 6000=0 P=30,1,3,31",
	"182 p256: a000=4 c000=5 P=5,1,30,31",
	"189 p256: P32=0 6100=12 P32=3 4132=20 P32=2 8000=0 8001=8 C=8,9,2,3,4,5,6,7 P32=2 4000=7 P32=2",
	"205 c512: P=0,1,30,31 C8=0 6000=1 P=16,17,30,31 C8=16 6000=2 P=32,33,46,47 C8=32 6000=3 P=48,49,62,63 C8=48"
		" 6000=fc P=0,1,30,31 6=-",
};

/* ---- the head of a file and conflicts: 2.14 ---- */
static void test_conflicts(void)
{
	static const uint8_t yes[] = { 30, 41, 70, 72, 77, 78, 89, 92, 93, 94, 96, 152, 180, 185, 188, 234, 244 };

	for (const board_kind_t *b = board_rare; b->maps; b++) {
		char head[32];
		bool want = false;

		for (unsigned i = 0; i < sizeof yes; i++)
			want |= yes[i] == b->mapper;
		snprintf(head, sizeof head, "%u", b->mapper);
		line_now = place_now = head;
		if (load(head))
			check(!!cart.conflicts == want, "conflicts on the bus");
		for (const board_kind_t *other = b + 1; other->maps; other++)
			check(other->mapper != b->mapper, "two boards with the same number");
		for (const board_kind_t *other = cart_common; other->maps; other++)
			check(other->mapper != b->mapper, "a number that is in cart.c too");
	}
	line_now = "conflicts";
	load("180 p128 c0");
	steps("@8010=f2 8010=7 P16=0,2");
}

/* ---- M16.8: a program that talks to an EEPROM ---- */
static unsigned ee_port;
static uint8_t ee_other;				/* 157: the second one has its clock in 8000, bit 3 */
static void ee_lines(unsigned clock, unsigned data)
{
	if (ee_other) {
		put(0x800d, data << 6);
		put(0x8000, clock << 3);
	} else {
		put(ee_port, clock << 5 | data << 6);
	}
}
static void ee_start(void) { ee_lines(0, 1); ee_lines(1, 1); ee_lines(1, 0); ee_lines(0, 0); }
static void ee_stop(void) { ee_lines(0, 0); ee_lines(1, 0); ee_lines(1, 1); }
static unsigned ee_bit(void)				/* lets the line free and reads a bit */
{
	unsigned v;

	if (ee_other) {
		put(0x800d, 0x80);
		put(0x8000, 8);
		v = get(0x6000) >> 4 & 1;
		put(0x8000, 0);
		return v;
	}
	put(ee_port, 0x80);
	put(ee_port, 0xa0);
	v = get(0x7fff) >> 4 & 1;
	put(ee_port, 0x80);
	return v;
}
static unsigned ee_send(unsigned v)			/* the answer: 0 is good */
{
	for (int i = 7; i >= 0; i--) {
		ee_lines(0, v >> i & 1);
		ee_lines(1, v >> i & 1);
		ee_lines(0, v >> i & 1);
	}
	return ee_bit();
}
static unsigned ee_get(unsigned last)
{
	unsigned v = 0;

	for (unsigned i = 0; i < 8; i++)
		v = v << 1 | ee_bit();
	ee_lines(0, last);
	ee_lines(1, last);
	ee_lines(0, last);
	return v;
}
static void test_eeprom(const char *head, unsigned size, unsigned at)
{
	bool old = size == 128;
	unsigned page = old ? 4 : 8;

	line_now = place_now = head;
	if (!load(head))
		return;
	check(cart.prg_ram_size >= at + size, "its memory");
	ee_port = 0x800d;
	check((get(0x6000) & 0x10) == 0x10, "the line is free");
	for (unsigned i = 0; i < size; i += 37) {			/* single bytes, of a name that is right */
		ee_start();
		if (!old)
			check(ee_send(0xa0) == 0, "no answer to the name");
		check(ee_send(old ? i << 1 : i) == 0, "no answer to the address");
		check(ee_send(i * 7 + 1) == 0, "no answer to a byte");
		ee_stop();
		check(cart.prg_ram[at + i] == (uint8_t)(i * 7 + 1), "the byte did not arrive");
	}
	if (!old) {
		ee_start();
		check(ee_send(0x50) == 1, "an answer to a strange name");
		check(ee_send(0x00) == 1, "it still listens");
		ee_stop();
	}
	for (unsigned i = 0; i < size; i++)
		cart.prg_ram[at + i] = (uint8_t)(i * 5 + 3);
	ee_start();						/* more than one page: it goes round */
	if (!old)
		ee_send(0xa0);
	ee_send(old ? 17 << 1 : 17);
	for (unsigned i = 0; i < page + 1; i++)
		ee_send(0x80 + i);
	ee_stop();
	for (unsigned i = 0; i < size; i++) {
		unsigned k = (i - 17) % page, want = i * 5 + 3;

		if (i / page == 17 / page)
			want = k == 0 ? 0x80 + page : 0x80 + k;
		check(cart.prg_ram[at + i] == (uint8_t)want, "a page");
	}
	ee_start();						/* many bytes in a row, over the end */
	if (!old) {
		ee_send(0xa0);
		ee_send(size - 3);
		ee_start();					/* in the middle: a start without a stop */
		check(ee_send(0xa1) == 0, "no answer to reading");
	} else {
		check(ee_send((size - 3) << 1 | 1) == 0, "no answer to reading");
	}
	for (unsigned i = 0; i < 20; i++)
		check(ee_get(i == 19) == cart.prg_ram[at + (size - 3 + i) % size], "reading");
	check(ee_bit() == 1 && ee_bit() == 1, "the line is free behind the last one");
	ee_stop();
	if (!old) {						/* from where it was: behind the last one */
		unsigned next;

		ee_start();
		ee_send(0xa1);
		next = ee_get(1);
		ee_stop();
		check(next == cart.prg_ram[at + 17] || next == cart.prg_ram[at + 16], "the address goes on");
	}
	check(at == 0 || cart.prg_ram[0] == 0xff, "the other one got something");
}
static void test_eeproms(void)
{
	test_eeprom("16.5 p256 k.25", 256, 0);
	test_eeprom("16 p256 b", 256, 0);
	check(cart.battery_size == 256, "the save file");
	test_eeprom("159 p256 b", 128, 0);
	check(cart.battery_size == 128, "the save file");
	test_eeprom("157 p256 c0 b", 256, 0);
	check(cart.battery_size == 384, "the save file");
	ee_other = 1;
	test_eeprom("157 p256 c0", 128, 256);
	ee_other = 0;
	line_now = "16.5 without";
	load("16.5 p256");
	ee_start();
	check(ee_send(0xa0) == 1, "an EEPROM that is not there answers");
}

/* ---- M30.4 ---- */
static void flash(unsigned bank, unsigned a, unsigned v) { put(0xc010, bank); put(a, v); }
static void flash_begin(unsigned command) { flash(1, 0x9555, 0xaa); flash(0, 0xaaaa, 0x55); flash(1, 0x9555, command); }
static void flash_erase(unsigned bank, unsigned a)
{
	flash_begin(0x80);
	flash(1, 0x9555, 0xaa);
	flash(0, 0xaaaa, 0x55);
	flash(bank, a, 0x30);
}
static void test_flash(const char *head)
{
	uint8_t *prg;

	line_now = place_now = head;
	if (!load(head))
		return;
	check(cart.battery_size == 0x8000 && !cart.conflicts, "room for what is changed");
	prg = cart.prg;
	memset(prg + 5 * 0x4000 + 0x1000, 0x77, 0x1000);
	memset(prg + 31 * 0x4000, 0x66, 0x4000);
	put(0xc010, 5);
	steps("P16=5,31 9000?77 d000?66");
	put(0x8123, 3);						/* a write to the program does nothing by itself */
	steps("P16=5,31 8123?ff");
	flash_begin(0xa0);
	flash(5, 0x9123, 0x0f);					/* 77 and 0f */
	steps("9123?07 9122?77 9124?77 8fff?ff a000?ff");
	flash(5, 0x9124, 0);					/* only one byte for each command */
	steps("9124?77");
	flash_erase(5, 0x9000);
	steps("9123?ff 9fff?ff 9000?ff 8000?ff");
	check(prg[5 * 0x4000 + 0x1123] == 0x77, "the file itself is changed");
	flash_begin(0xa0);
	flash(5, 0x9123, 0x12);
	steps("9123?12 9124?ff c010=6 9123?ff c010=5 9123?12 c010=25 9123?12");
	flash(1, 0x9555, 0xaa);					/* the wrong order */
	flash(1, 0x9555, 0xa0);
	flash(5, 0x9124, 0);
	flash_begin(0x80);
	flash(5, 0x9000, 0x30);
	flash(1, 0x9555, 0xaa);
	flash(0, 0xaaaa, 0x54);
	flash(1, 0x9555, 0xa0);
	flash(5, 0x9124, 0);
	steps("9124?ff 9123?12");
	flash_erase(31, 0xb000);				/* a sector that is also in the fixed half */
	steps("b000?ff f000?ff e000?66 c010=0 f000?ff b000?ff");
	for (unsigned i = 0; i < 6; i++)			/* 7 sectors, no more */
		flash_erase(10 + i, 0x8000);
	flash_begin(0xa0);
	flash(14, 0x8000, 1);
	steps("8000?01");
	flash_begin(0xa0);
	flash(15, 0x8000, 1);
	steps("8000?ff");
	cart_power();						/* and after power off they are still there */
	steps("c010=5 9123?12 9124?ff c010=e 8000?01 c010=1e f000?ff");
	memset(cart.prg_ram, 0xff, 0x8000);			/* the save file comes behind the start */
	cart_power();
	cart.prg_ram[0] = 1;
	memset(cart.prg_ram + 0x1000, 0x44, 0x1000);
	steps("c010=0 9000?44 8000?ff");
}

/* ---- boards that look at the addresses of the picture chip: M96.1, M163, M33.2 ---- */
static void look(unsigned a, unsigned kind)
{
	keep_maps();
	check(cart_look((uint16_t)a, kind, dot_now()) == cart_byte((uint16_t)a), "the byte for the picture chip");
	keep_maps();
	cart_maps();
	check(same_maps(), "cart_maps() after a look");
	now++;
}
static void tile(unsigned a)				/* one tile as the picture chip reads it */
{
	look(a, LOOK_TILE);
	look(0x23c0 | (a & 0xc00), LOOK_ATTR);
	look(0x0010, LOOK_LOW);
	look(0x0018, LOOK_HIGH);
}
static void test_looks(void)
{
	line_now = place_now = "96";
	load("96 p128 c0");
	steps("P32=0 C4=0,3 8010=3 P32=3 C4=0,3 8010=4 C4=4,7 8010=0 w=1 N=0011");
	tile(0x2100);
	steps("C4=1,3");
	tile(0x22ff);
	steps("C4=2,3");
	tile(0x2b00);
	steps("C4=3,3 8010=4 C4=7,7");
	tile(0x2000);
	steps("C4=4,7");
	look(0x2200, LOOK_IDLE);					/* by 2006 alone */
	steps("C4=6,7");
	look(0x3f00, LOOK_IDLE);					/* A13 stays 1 */
	steps("C4=6,7");

	line_now = place_now = "163";
	load("163 p1024 c0");
	tile(0x2200);
	steps("C8=0 5000=80 C4=1,1");
	tile(0x21e0);
	steps("C4=0,0");
	tile(0x2200);
	steps("C4=1,1 5000=0 C8=0");

	line_now = place_now = "48";
	load("48");
	steps("c000=ff c001=0 c002=0");
	now += 10;
	cart_look(0x0010, LOOK_LOW, dot_now());
	now += 10;
	cart_look(0x1010, LOOK_LOW, dot_now());
	cart_to(now + 4);
	check(!nes.board.irq, "about 4 clocks later than an MMC3");
	cart_to(now + 7);
	check(nes.board.irq, "about 4 clocks later than an MMC3");
}

/* ---- M105: the serial port, and a counter that takes 6 minutes ---- */
static void serial(unsigned a, unsigned v)
{
	for (unsigned i = 0; i < 5; i++) {
		put(a, v >> i & 1);
		now++;
	}
}
static void test_105(void)
{
	line_now = place_now = "105";
	load("105 p256 c0");
	steps("P32=0 6=r C8=0");
	serial(0xa000, 0x1a);
	steps("P32=0");						/* not before bit 4 was 0 and then 1 */
	serial(0xa000, 0x02);
	steps("P32=0");
	serial(0xa000, 0x12);
	steps("P32=1");
	serial(0xa000, 0x06);
	steps("P32=3");
	serial(0xa000, 0x1e);					/* the second half, 16 KiB at 8000 */
	serial(0xe000, 2);
	steps("P16=10,15");
	serial(0x8000, 0x0a);
	steps("P16=8,10 N=0101");
	serial(0x8000, 0x03);
	steps("P16=10,11 N=0011");
	serial(0x8000, 0);
	steps("N=0000");
	serial(0x8000, 1);
	serial(0xe000, 0x17);
	steps("N=1111 P16=14,15 6=- 6000?a5");
	put(0xe000, 1);
	put(0xe000, 0x80);					/* in the clock behind another write: ignored */
	now++;
	for (unsigned i = 0; i < 4; i++, now++)
		put(0xe000, 0);
	steps("P16=8,9 6=r 8000=80 W=1 P16=9,15");			/* bit 7: mode 3 */

	serial(0xa000, 0x1a);
	cart_to(now += 1000000);
	check(cart_irq_at() == NEVER && !nes.board.irq, "bit 4 holds the counter");
	for (unsigned i = 0; i < 5; i++)
		put(0xa000, 0), now += i < 4;
	check(cart_irq_at() == now - 1 + 0x28000000, "6:14 minutes");
	for (int32_t left = 0x28000000; left > 30000; left -= 29781) {	/* in pictures, as the machine does it */
		cart_to(now += 29781);
		if (left == 0x28000000) {
			board_t before = nes.board;

			check(cart_fits(&before), "a state of it");
		}
		check(!nes.board.irq, "too early");
		cart_rebase(now);
		now = 0;
	}
	check(cart_irq_at() == now - 1 + 0x28000000 % 29781 + (0x28000000 % 29781 > 219 ? 0 : 29781), "the end of it");
	cart_to(now + 29781);
	check(nes.board.irq, "it did not come");
	now += 29781;
	serial(0xa000, 0x1a);
	check(!nes.board.irq, "bit 4 withdraws");
}

/* ---- what is not in the table ---- */
static void test_rest(void)
{
	board_t before;

	line_now = place_now = "234";
	load("234 p512 c512");
	steps("C8=0 N=0101 ffe8=71 C8=3 N=0101 ff80=82 C8=11 N=0011 ff80=3 C8=11");	/* locked */
	check(program(0x8000, 0x8000) == 2, "32 KiB");
	cart_reset();
	steps("C8=0 N=0101");
	check(program(0x8000, 0x8000) == 0, "the reset button");
	*(uint8_t *)(cart.prg + 0x7f9f) = 0x47;				/* reads count too */
	steps("ffe8=71 ffa0=5 C8=3 ff9f?47 C8=31");
	check(program(0x8000, 0x8000) == 7, "64 KiB: 6 and the bit of the second register");
	steps("fff7=30 C8=27 fff8=0 C8=27");
	check(program(0x8000, 0x8000) == 6, "64 KiB");
	cart_reset();
	steps("ff90=21 C8=- P=-,-,-,- ff90?a5");				/* the other two ROMs are not there */
	load("234 p1024 c1024");
	steps("ff90=21 C8=68");
	check(program(0x8000, 0x8000) == 17, "the other two ROMs");
	load("234");
	*(cart.prg + 0x7f90) = 0x04;
	steps("ff90=7 C8=16");						/* a conflict */

	line_now = place_now = "68.1: the second cartridge";
	load("68.1 p144 r8");
	cart.prg[0x20000] = 0x31;
	cart.prg[0x23fff] = 0x32;
	steps("f000=0 8000?a5 6000=0 8000?31 bfff?32 f000=8 8000?ff 6000=0 f000=0 8000?31");
	steps("f000=10 6=r 6000=0 W=110000 8000?a5");			/* the memory gets it, not the timer */

	line_now = place_now = "19: the memory in the chip";
	load("19 b");
	check(cart.battery_size == 0x2080, "room for both");
	steps("f800=80 4800=11 4fff=22 f800=80 4800?11 4800?22");
	check(cart.prg_ram[0x2000] == 0x11 && cart.prg_ram[0x2001] == 0x22, "the copy for the battery");
	cart_power();
	steps("f800=81 4800?22");
	cart_power();
	steps("4800?11");						/* read before anything was written */
	load("19 b");
	steps("f800=83 4800?00");					/* a new save file: not FF */
	load("19");
	steps("f800=80 4800=11");
	check(cart.prg_ram[0x2000] == 0xff && !cart.battery_size, "no battery, no copy");
	heard[0] = 0;
	steps("f800=12 4800=34 e000=40");
	check(!strcmp(heard, "n0=12 n1=34 ") && apu_at == now - 1, "what the sound gets");
	check(cart_sound(5) == 0, "it can be switched off");
	steps("e000=3f");
	check(cart_sound(5) == 1005, "and on");

	line_now = place_now = "sound of Konami's chips";
	load("24");
	steps("9000=1 9002=2 9003=4 a001=5 b002=3 b003=20");
	check(!strcmp(heard, "v0=01 v2=02 v3=04 v5=05 v10=03 ") && cart_sound(7) == 1007 && apu_at == now - 2, "VRC6");
	load("26");
	steps("9001=2 9002=1 a001=2 b001=3");
	check(!strcmp(heard, "v2=02 v1=01 v6=02 v10=03 ") && cart_sound(7) == 1007, "VRC6b");
	load("85.2");
	steps("9010=5 9030=6 e000=40");
	check(!strcmp(heard, "f0=05 f1=06 f2=40 ") && cart_sound(7) == 1007 && apu_at == now - 1, "VRC7");
	load("85.1");
	steps("9010=5 9030=6 9008=3");
	check(!strstr(heard, "f1") && cart_sound(7) == 0, "the other VRC7 has none");
	check(program(0xc000, 0x2000) == 6, "9030 is 9000 there");

	line_now = place_now = "the save file";
	load("80 b");
	steps("7ef8=a3 7f05=9");
	check(cart.prg_ram[0x1f05] == 9 && cart.battery_size == 0x2000, "80: where it lies at 6000");
	load("80.0 k.125");
	steps("7ef8=a3 7f85=9");
	check(cart.prg_ram[5] == 9 && cart.battery_size == 128, "80: alone");
	load("82 b");
	steps("7ef9=84 73ff=9 7ef8=69 6fff=8 7ef7=ca 67ff=7");
	check(cart.prg_ram[0x13ff] == 9 && cart.prg_ram[0xfff] == 8 && cart.prg_ram[0x7ff] == 7, "82");
	load("30 c0 b");
	check(cart.battery_size == 0x8000, "30");

	line_now = place_now = "a write in the clock in which the counter is over";
	load("21.1");
	/* the next clock brings it, and the write takes it back */
	steps("f000=f f002=f f004=6");
	before = nes.board;
	steps("f006=0 i=0");
	nes.board = before;
	steps("9000=0 i=1");

	line_now = place_now = "times over the end of a picture";
	load("18");
	steps("e001=f f000=0 f001=1 W=100");
	cart_rebase(now);
	now = 0;
	interrupt(141);
}

/* ---- everything with everything ---- */
static uint32_t seed = 1;
static uint32_t chance(uint32_t n)
{
	seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
	return seed % n;
}
static bool all_is_somewhere(void)
{
	for (unsigned a = 0x6000; a < 0x10000; a += 0x800)
		if (program(a, 0x800) == STRANGE)
			return false;
	for (unsigned i = 0; i < 16; i++)
		if (pattern(i) == STRANGE || (nes_vwr[i] && nes_vwr[i] != nes_vrd[i]))
			return false;
	return true;
}
static void at_random(unsigned n)
{
	static const uint16_t edges[] = {
		0x8010, 0x9555, 0xaaaa, 0xff80, 0xffe8, 0x7ef0, 0x4100, 0x5000, 0x5800, 0x6000 };

	while (n--) {
		unsigned what = chance(16), a = 0x4020 + chance(0xbfe0);

		if (chance(3) == 0)
			a = edges[chance(10)] + chance(16);
		if (what < 9) {
			put(a, chance(4) ? chance(256) : chance(8));
		} else if (what < 11) {
			get(a);
		} else if (what < 15 && cart.watch) {
			cart_look((uint16_t)chance(0x4000), chance(11), dot_now());
			cart_to(now += (int32_t)chance(20));
		} else {
			board_t before;
			int32_t at;

			cart_to(now);
			at = cart_irq_at();
			before = nes.board;
			if (at != NEVER && at > now && !nes.board.irq) {	/* all boards: as they say in advance */
				cart_to(at);
				check(!nes.board.irq, "earlier than it said");
				cart_to(at + 1);
				check(nes.board.irq, "later than it said");
				nes.board = before;
			}
			cart_to(now += (int32_t)chance(3000));
			if (now > 20000)
				cart_rebase(now), now = 0;
		}
		if (chance(500) == 0)
			cart_reset();
		check(all_is_somewhere(), "a bank lies outside");
	}
}
static void test_random(void)
{
	char head[64];

	line_now = head;
	for (const board_kind_t *b = board_rare; b->maps; b++) {
		for (unsigned sub = 0; sub < 9; sub++) {
			uint8_t *state = (uint8_t *)&nes.board;

			snprintf(head, sizeof head, sub < 8 ? "%u.%u p%u c%u r%u k%u" : "%u", b->mapper, sub,
				(unsigned)(32u << chance(6)), (unsigned)(chance(4) ? 8u << chance(7) : 0),
				chance(2) * 8, chance(2) * 32);
			place_now = "at random";
			if (!load(head))
				continue;
			check(all_is_somewhere(), "a bank lies outside after power on");
			at_random(300);
			place_now = "a state that cannot be";
			for (unsigned i = 0; i < 2; i++) {
				do {
					for (unsigned k = 0; k < sizeof nes.board; k++)
						state[k] = (uint8_t)chance(256);
					nes.board.count = (int32_t)chance(0x2000000) - 0x1000000 + 1;
					nes.board.latch = (int32_t)chance(0x2000000) - 0x1000000 + 1;
					if (cart.steps)				/* 8 bits that count lines */
						nes.board.count &= 255, nes.board.latch &= 255;
					nes.board.now = now - (int32_t)chance(1000);
					for (unsigned k = 0; k < 4; k++)
						nes.board.when[k] = chance(2) ? NEVER :
							now + (int32_t)chance(2000) - 1000;
					nes.board.irq &= 1;
					nes.board.mirror %= 6;
				} while (!cart_fits(&nes.board));
				cart_maps();
				check(all_is_somewhere(), "a bank lies outside");
				at_random(150);
			}
		}
	}
}

int main(void)
{
	for (unsigned i = 0; i < sizeof facts / sizeof facts[0]; i++) {
		line_now = facts[i];
		if (load(facts[i]))
			steps(strchr(facts[i], ':') + 1);
	}
	test_conflicts();
	test_eeproms();
	test_flash("30 c0 b");
	test_looks();
	test_105();
	test_rest();
	test_random();
	cart_unload();
	printf("boards: %u checks, %u wrong; %u lines of facts\n", checks, wrong,
		(unsigned)(sizeof facts / sizeof facts[0]));
	return wrong != 0;
}
