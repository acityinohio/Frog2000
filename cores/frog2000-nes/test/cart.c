/* SPDX-License-Identifier: MIT
 *
 * cart.c: checks ../cart.c against facts/cartridges.md; the numbers of the facts stand with the checks.
 *
 * The files are made here.  Each KiB of program, patterns and memory is full of its own number, so one look at an
 * address says which bank lies there.  The picture chip, the sound and the boards of boards.c are simple stand-ins: a
 * line of the picture is the list of accesses in facts/ppu.md 7.3.
 * - heads of files: both forms, text in them, sizes, files that are too short, trainer, region, CRC, battery memory;
 * - each board: what its registers do, one by one, as the sheet says it;
 * - interrupts: in which step, and in which clock;
 * - behind EVERY write of every check: the tables that were changed in parts are those that cart_maps() makes anew;
 * - writes and accesses by chance to all boards: no table points beside the memory, cart_irq_at() says the clock in
 *   which the interrupt then comes, calls of cart_to() for each clock or seldom give the same, and so does a
 *   cart_rebase();
 * - states by chance: nothing is read or written beside the memory (with -fsanitize=address,undefined).
 * Returns 1 if anything is wrong.  cart_mutants.txt has mistakes that it must find.
 *
 *   cc -std=gnu11 -g -O1 -Wall -Wextra -fsanitize=address,undefined -o cart cart.c && ./cart
 *
 * No source of an emulator was read for it.
 */
#include <stdarg.h>
#include <stdio.h>
#include "../cart.c"

nes_t nes;
static unsigned checks, wrong;
__attribute__((format(printf, 3, 4))) static void check(bool ok, int at, const char *text, ...)
{
	va_list more;

	checks++;
	if (ok || ++wrong > 40)
		return;
	printf("line %d, board %d.%d: ", at, cart.mapper, cart.submapper);
	va_start(more, text);
	vprintf(text, more);
	va_end(more);
	puts("");
}
#define CHECK(ok, ...) check(ok, __LINE__, __VA_ARGS__)

/* ---------------------------------------------------------------- stand-ins */

static int32_t ppu_was_at = -1, apu_was_at = -1;
static uint8_t heard, sound_reg, sound_value, sound_line, listened[2];
void ppu_to(int32_t clock) { ppu_was_at = clock; }
unsigned ppu_address(int32_t clock) { ppu_to(clock); return nes.ppu.address; }
void ppu_maps(int32_t clock) { ppu_to(clock); }
void ppu_store(uint8_t *at, uint8_t v) { *at = v; }
void apu_to(int32_t clock) { apu_was_at = clock; }
int32_t ppu_clock_of(int32_t dot) { return dot >= 0 ? dot / 3 : -((2 - dot) / 3); }
void mmc5_sound_write(unsigned reg, uint8_t v) { sound_reg = (uint8_t)reg; sound_value = v; }
uint8_t mmc5_sound_read(unsigned reg) { sound_line = 0; return (uint8_t)(reg | 0x40); }
int32_t mmc5_sound(unsigned clocks) { return (int32_t)clocks * 5; }
void mmc5_sound_seen(uint8_t v) { heard = v; listened[0]++; }
bool mmc5_sound_irq(void) { return sound_line; }
static bool sound_quiet;
bool mmc5_sound_rests(void) { return sound_quiet; }
void sunsoft5b_write(unsigned reg, uint8_t v) { sound_reg = (uint8_t)reg; sound_value = v; }
int32_t sunsoft5b_sound(unsigned clocks) { return (int32_t)clocks * 7; }

static unsigned buttons;
static void chip_maps(void) { prg32(0); chr8(0); }
static void chip_reset(void) { buttons++; }
static void outer_maps(void) { mmc3_maps_in(0x0f, 0x10, 0x7f, 0x80); }
static void outer_write(uint16_t a, uint8_t v, int32_t clock) { if (a >= 0x8000) mmc3_write(a, v, clock); }
const board_kind_t board_rare[] = {
	/* a memory in a chip */
	{ .mapper = 250, .maps = chip_maps, .write = no_write, .prg_ram = 0x80, .reset = chip_reset },
	{ .mapper = 251, .maps = outer_maps, .write = outer_write, .power = mmc3_power, .look = mmc3_look,
		.to = mmc3_to,
		.irq_at = mmc3_irq_at, .watch = WATCH_A12 },
	{ .maps = NULL }
};

/* ---------------------------------------------------------------- files */

static uint8_t file[16 + 512 + 0x410000];
static uint32_t file_size;

/* each KiB has its number, low byte at even addresses, high byte at odd ones */
enum { OF_PRG = 0, OF_CHR = 0x8000, OF_RAM = 0x2000, OF_CHR_RAM = 0x4000 };
static void number(uint8_t *p, uint32_t size, unsigned of)
{
	for (uint32_t i = 0; i < size; i++)
		p[i] = (uint8_t)((of + (i >> 10)) >> (i & 1) * 8);
}

static void make(unsigned mapper, uint32_t prg, uint32_t chr, unsigned flags)		/* iNES; sizes in KiB */
{
	uint32_t at = flags & 4 ? 16 + 512 : 16;

	memset(file, 0, 16);
	memcpy(file, "NES\x1a", 4);
	file[4] = (uint8_t)(prg / 16);
	file[5] = (uint8_t)(chr / 8);
	file[6] = (uint8_t)((mapper & 15) << 4 | flags);
	file[7] = mapper & 0xf0;
	for (unsigned i = 16; i < at; i++)
		file[i] = (uint8_t)(i * 7);
	number(file + at, prg * 1024, OF_PRG);
	number(file + at + prg * 1024, chr * 1024, OF_CHR);
	file_size = at + (prg + chr) * 1024;
}
static void make2(unsigned mapper, unsigned sub, uint32_t prg, uint32_t chr, unsigned flags, unsigned ram,
	unsigned chr_ram)
{
	make(mapper, prg, chr, flags);
	file[4] = (uint8_t)(prg / 16);
	file[9] = (uint8_t)(prg / 16 >> 8 | (chr / 8 >> 8) << 4);
	file[7] |= 8;
	file[8] = (uint8_t)(mapper >> 8 | sub << 4);
	file[10] = (uint8_t)ram;
	file[11] = (uint8_t)chr_ram;
}

static int32_t clk;				/* the clock of the next write */
static void power(void)				/* and puts numbers into the memories */
{
	memset(&nes, 0, sizeof nes);
	nes.cpu.bus = 0xa5;
	cart_power();
	nes.board.ram_used = 1;				/* 2.20: test_no_ram() */
	cart_maps();
	if (cart.prg_ram)
		number(cart.prg_ram, cart.prg_ram_size, OF_RAM);
	if (cart.chr_ram)
		number(cart.chr_ram, cart.chr_ram_size, OF_CHR_RAM);
	clk = 100;
}
static void start(void)				/* plays the file */
{
	const char *why = cart_load(file, file_size);

	CHECK(!why, "does not load: %s", why);
	if (why)
		exit(1);
	power();
}
static void ines(unsigned mapper, uint32_t prg, uint32_t chr, unsigned flags) { make(mapper, prg, chr,
	flags); start(); }
static void nes2(unsigned mapper, unsigned sub, uint32_t prg, uint32_t chr, unsigned flags, unsigned ram,
	unsigned chr_ram)
{
	make2(mapper, sub, prg, chr, flags, ram, chr_ram);
	start();
}

/* ---------------------------------------------------------------- what lies where */

static uintptr_t tables[96];
static void copy_tables(uintptr_t *to)
{
	memcpy(to, nes_rd, sizeof nes_rd);
	memcpy(to + 32, nes_wr, sizeof nes_wr);
	memcpy(to + 64, nes_vrd, sizeof nes_vrd);
	memcpy(to + 80, nes_vwr, sizeof nes_vwr);
}
static void same_as_maps(const char *what, unsigned a)
{
	uintptr_t anew[96];

	copy_tables(tables);
	cart_maps();
	copy_tables(anew);
	for (unsigned i = 0; i < 96; i++)
		if (tables[i] != anew[i]) {
			CHECK(0, "%s %X: entry %u is not what cart_maps() makes", what, a, i);
			return;
		}
	CHECK(1, " ");
}

/* nes_map_new and nes_vrd_new say where the tables have changed */
static void new_is_told(const uintptr_t *before, unsigned a)
{
	uintptr_t now[96];

	copy_tables(now);
	for (unsigned i = 0; i < 80; i++)
		if (now[i] != before[i] && !(i < 64 ? nes_map_new >> (i >> 2 & 7) & 1 : nes_vrd_new)) {
			CHECK(0, "write %X: entry %u has changed, and nobody was told", a, i);
			return;
		}
	CHECK(1, " ");
}

static void write_at(uint16_t a, uint8_t v, int32_t clock)
{
	uintptr_t before[96];
	board_t was;

	cart_to(clock);
	if (nes_wr[a >> 11]) {
		*(uint8_t *)(nes_wr[a >> 11] + a) = v;
		same_as_maps("write", a);
		return;
	}
	copy_tables(before);
	was = nes.board;
	nes_map_new = nes_vrd_new = 0;
	cart_write(a, v, clock);
	new_is_told(before, a);
	if (a >= cart.calm && a < cart.calm_end)
		CHECK(was.irq == nes.board.irq && was.irq_on == nes.board.irq_on && was.count == nes.board.count && was.latch == nes.board.latch &&
			!memcmp(was.when, nes.board.when, sizeof was.when) && (cart.mapper != 5 || !memcmp(was.reg + 19, nes.board.reg + 19, 2)),
			"write %X changes something of the interrupt", a);
	same_as_maps("write", a);
}
static void w(uint16_t a, uint8_t v) { write_at(a, v, clk); clk += 2; }
static uint8_t rd(uint16_t a)
{
	return nes_rd[a >> 11] ? *(const uint8_t *)(nes_rd[a >> 11] + a) : cart_read(a, clk);
}
static unsigned kib(uint16_t a) { return (unsigned)(rd(a & 0xfc00) | rd((a & 0xfc00) | 1) << 8); }
enum { NOTHING = 0xa5a5 };
static bool lies(uint16_t a, unsigned size, unsigned first)	/* size KiB from a on are number first and so on */
{
	for (unsigned i = 0; i < size; i++)
		if (kib((uint16_t)(a + i * 1024)) != (first == NOTHING ? NOTHING : first + i))
			return false;
	return true;
}
#define PRG8(a, bank) CHECK(lies(a, 8, (bank) * 8u), "%04X has KiB %X, not bank %X", a, kib(a), (unsigned)(bank))
#define PRG16(a, bank) CHECK(lies(a, 16, (bank) * 16u), "%04X has KiB %X, not bank %X", a, kib(a), (unsigned)(bank))
#define PRG32(bank) CHECK(lies(0x8000, 32, (bank) * 32u), "8000 has KiB %X, not bank %X", kib(0x8000), (unsigned)(bank))
#define RAM8(a, bank) CHECK(lies(a, 8, OF_RAM + (bank) * 8u), "%04X has KiB %X, not RAM %X", a, kib(a), \
	(unsigned)(bank))
#define OPEN(a) CHECK(lies(a, 8, NOTHING) && !nes_wr[(a) >> 11], "%04X has KiB %X, not nothing", a, kib(a))
#define WRITABLE(a, yes) CHECK(!nes_wr[(a) >> 11] == !(yes) && !nes_wr[((a) >> 11) + 3] == !(yes), \
	"%04X: writable is %d", a, !!nes_wr[(a) >> 11])

static unsigned pattern(unsigned i)
{
	const uint8_t *p = (const uint8_t *)(nes_vrd[i] + (i << 10));

	return nes_vrd[i] ? (unsigned)(p[0] | p[1] << 8) : NOTHING;
}
static bool patterns_lie(unsigned first, unsigned size, unsigned number_of_it, unsigned of)
{
	for (unsigned i = 0; i < size; i++)
		if (pattern(first + i) != of + number_of_it + i || !nes_vwr[first + i] != (of != OF_CHR_RAM))
			return false;
	return true;
}
#define CHR(place, size, n) CHECK(patterns_lie(place, size, n, OF_CHR), "KiB %d of the patterns is %X, not %X", \
	place, pattern(place), (unsigned)(n))
#define CHR_RAM(place, size, n) CHECK(patterns_lie(place, size, n, OF_CHR_RAM), \
	"KiB %d of the patterns is %X, not RAM %X", place, pattern(place), (unsigned)(n))

static bool tables_are(unsigned a, unsigned b, unsigned c, unsigned d)
{
	const unsigned which[4] = { a, b, c, d };

	for (unsigned i = 8; i < 16; i++)
		if (nes_vrd[i] + (i << 10) != (uintptr_t)nes.vram + which[i & 3] * 0x400 || nes_vwr[i] != nes_vrd[i])
			return false;
	return true;
}
#define VM CHECK(tables_are(0, 1, 0, 1), "the name tables are not 0 1 0 1")
#define HM CHECK(tables_are(0, 0, 1, 1), "the name tables are not 0 0 1 1")
#define ONE(n) CHECK(tables_are(n, n, n, n), "the name tables are not all %d", n)
#define FOUR CHECK(tables_are(0, 1, 2, 3), "the name tables are not four")

/* ---------------------------------------------------------------- time, and lines of the picture */

static int32_t dots, came;			/* came: the first clock in which the interrupt was seen, or NEVER */
static void begin(void) { dots = clk * 3; came = NEVER; }
static void dots_to(int32_t to)			/* ppu_to(c) has done the dots below 3 * c */
{
	for (; dots < to; dots++)
		if (dots % 3 == 0) {
			clk = dots / 3;
			cart_to(clk);			/* right for the access of clk - 1 */
			if (nes.board.irq && came == NEVER)
				came = clk - 1;
		}
}
/* the line falls in this dot: the first clock whose first dot is this one or a later one (ppu.md 6.2) */
static int32_t sees(int32_t dot) { return (dot + 2) / 3; }
static uint8_t look(uint16_t a, unsigned kind_of)		/* at the dot under way */
{
	nes.ppu.address = a;
	return cart_look(a, kind_of, dots);
}
/* one line: facts/ppu.md 7.3.  background and sprites: where their patterns are.  from: what the tile numbers give */
static uint16_t name_at = 0x2000;
static uint8_t got[34][4], got_sprite[2];
static unsigned fetched;
static void line(uint16_t background, uint16_t sprites)
{
	int32_t from = dots;

	look(background | 0x450, LOOK_IDLE);					/* dot 0 */
	for (unsigned k = 0; k < 42; k++) {
		int32_t at = from + 1 + (int32_t)k * 8;
		bool sprite = k >= 32 && k < 40;
		unsigned tile = k < 32 ? k + 2 : k - 40;
		uint16_t name = (uint16_t)(name_at + (tile & 31)),
			attr = (uint16_t)((name_at & 0x2c00) | 0x3c0 | (tile & 31) >> 2);
		uint8_t v[4];

		dots_to(at);
		v[0] = look(name, sprite ? LOOK_SPRITE_TILE : LOOK_TILE);
		dots_to(at + 2);
		v[1] = look(sprite ? name : attr, sprite ? LOOK_SPRITE_ATTR : LOOK_ATTR);
		dots_to(at + 4);
		v[2] = look((sprite ? sprites : background) | 0x450, sprite ? LOOK_SPRITE_LOW : LOOK_LOW);
		dots_to(at + 6);
		v[3] = look((sprite ? sprites : background) | 0x458, sprite ? LOOK_SPRITE_HIGH : LOOK_HIGH);
		if (sprite)
			memcpy(got_sprite, v + 2, 2), fetched = 0;
		else
			memcpy(got[fetched++ % 34], v, 4);
	}
	dots_to(from + 337);
	look(name_at + 2, LOOK_END);
	dots_to(from + 339);
	look(name_at + 2, LOOK_END);
	dots_to(from + 341);
}
static void quiet_lines(unsigned n) { dots_to(dots + (int32_t)n * 341); }

/* ---------------------------------------------------------------- the head of a file */

static bool refused(const char *word)
{
	const char *why = cart_load(file, file_size);

	return why && strstr(why, word);
}

static void test_heads(void)
{
	static const struct { uint8_t b7, b12, b15; unsigned mapper; } kinds[] = {			/* 1.9 */
		{ 0x40, 0, 0, 66 }, { 0x44, 0, 0, 2 }, { 0x40, 0, '!', 2 }, { 0x4c, 0, 0, 2 }, { 0x40, 1, 0, 2 } };

	for (unsigned i = 0; i < 5; i++) {
		make(2, 32, 8, 0);
		file[7] = kinds[i].b7;
		file[12] = kinds[i].b12;
		file[15] = kinds[i].b15;
		CHECK(!cart_load(file, file_size) && cart.mapper == kinds[i].mapper, "head %u", i);
	}
	make(2, 32, 8, 0);
	file[7] = 0x48, file[9] = 0x11;							/* NES 2.0, but it cannot be */
	CHECK(!cart_load(file, file_size) && cart.mapper == 2 && cart.prg_size == 0x8000,
		"sizes that are not in the file");
	make(235, 32, 8, 0);
	CHECK(refused("number 235") && !cart.prg && !nes_more && !cart_load(file, 0) == 0, "235 is played");
	make2(1234, 0, 32, 8, 0, 0, 0);
	CHECK(refused("number 1234"), "1234");
	make(6, 32, 8, 0);
	CHECK(refused("number 6") && !refused("number 64") && !refused("number 6 "), "6");

	make(0, 32, 8, 0);
	file[0] = 'M';
	CHECK(refused("not a file"), "NES is not asked for");
	make(0, 32, 8, 0);
	for (file_size = 0; file_size < 17; file_size++)
		CHECK(cart_load(file, file_size), "%u bytes are played", file_size);
	make(0, 0, 8, 0);
	CHECK(refused("no program"), "PRG 0");
	memcpy(file, "FDS\x1a", 4);
	CHECK(refused("Disk"), "FDS");
	memcpy(file, "UNIF", 4);
	CHECK(refused("UNIF"), "UNIF");
	make2(0, 0, 32, 8, 0, 0, 0);
	file[7] |= 3, file[13] = 6;
	CHECK(refused("another kind"), "VT02");
	file[13] = 4;
	CHECK(!cart_load(file, file_size), "EPSM");

	/* sizes: 1.14, 1.15 */
	make2(4, 0, 2048, 512, 2, 0x97, 0x80);
	CHECK(!cart_load(file, file_size) && cart.prg_size == 0x200000 && cart.chr_size == 0x80000, "2 MiB");
	CHECK(cart.prg_ram_size == 0x8000 + 0x2000 && cart.battery_size == 0x8000 && cart.chr_ram_size == 0x4000,
		"RAM");
	CHECK(cart.chr_ram == nes_more + 0xa000 && cart.prg_ram == nes_more && nes_more_size == 0xe000, "order");
	make2(0, 0, 32, 8, 0, 0, 0);
	file[4] = 12 << 2 | 1, file[9] = 0x0f;				/* 3 * 4 KiB; CHR: 8 KiB of what follows */
	cart_load(file, file_size);
	CHECK(cart.prg_size == 0x4000 && cart.chr[0] == 12 && cart.prg[0x2c00] == 11 && cart.prg[0x3000] == 0xff,
		"12 KiB");
	file[4] = 12 << 2, file[5] = 10 << 2, file[9] = 0xff;		/* 4 KiB and 1 KiB: seen several times */
	cart_load(file, file_size);
	CHECK(cart.prg_size == 0x2000 && cart.prg[0x1400] == 1 && cart.chr_size == 0x2000 && cart.chr[0x1c00] == 4,
		"4 KiB");
	file[4] = 60 << 2;
	cart_load(file, file_size);				/* 2^60 bytes: no NES 2.0 then, and ROM sizes of iNES */
	CHECK(cart.prg_size != 0 || !cart.prg, "2^60");
	CHECK(!((uintptr_t)cart.prg & 0x1fff) && !((uintptr_t)cart.chr & 0x1fff) && !((uintptr_t)nes_more & 0x1fff),
		"round");

	/* region: 1.13, 1.2 */
	for (unsigned i = 0; i < 4; i++) {
		static const uint8_t region[4] = { NTSC, PAL, NTSC, DENDY };

		make2(0, 0, 32, 8, 0, 0, 0);
		file[12] = (uint8_t)i;
		cart_load(file, file_size);
		CHECK(cart.region == region[i], "region %u", i);
	}
	make(0, 32, 8, 0);
	cart_load(file, file_size);
	CHECK(cart.region == NTSC, "nothing said is NTSC");
	file[9] = 1;
	cart_load(file, file_size);
	CHECK(cart.region == PAL, "byte 9");
	file[9] = 0, file[10] = 2;
	cart_load(file, file_size);
	CHECK(cart.region == PAL, "byte 10");
	file[9] = 'D', file[10] = 'u', file[7] = 'D';
	cart_load(file, file_size);
	CHECK(cart.region == NTSC && cart.mapper == 0, "text");

	/* mirroring: 1.3, 1.5 */
	ines(0, 32, 8, 0); HM;
	ines(0, 32, 8, 1); VM;
	ines(0, 32, 8, 8); FOUR;
	ines(0, 32, 8, 9); FOUR;
	CHECK(cart.wires == 9 && cart.mirror == MIRROR_FOUR, "the two bits");

	/* CRC-32 of everything behind the head; "123456789" has a well known one */
	memcpy(file + 16, "123456789", 9);
	CHECK(crc32_of(file + 16, 9) == 0xcbf43926, "CRC %08X", crc32_of(file + 16, 9));
	make(0, 16, 8, 4);
	file_size += 5;
	cart_load(file, file_size);
	CHECK(cart.crc == crc32_of(file + 16, file_size - 16), "CRC: trainer and what is behind count");

	/* files that do not fit: 1.12, O10 */
	make(0, 32, 8, 0);
	file_size -= 0x1001;
	CHECK(!cart_load(file, file_size) && cart.chr[0xffe] == 0x03 && cart.chr[0xfff] == 0xff &&
		cart.chr[0x1fff] == 0xff,
		"patterns cut off");
	make(2, 32, 0, 0);
	file_size -= 1;
	CHECK(!cart_load(file, file_size) && cart.prg[0x7ffe] == 31 && cart.prg[0x7fff] == 0xff, "one byte missing");
	file_size -= 3;
	CHECK(refused("cut off") && !cart.prg && !kind, "no first address");
	make(4, 256, 8, 0);
	file_size = 16 + 0x20000;
	CHECK(refused("cut off"), "the last bank is missing");
	make2(4, 0, 256, 128, 0, 0, 0);					/* cut off in the patterns, and still NES 2.0 */
	file[8] = 0x40;
	file_size -= 0x8000;
	CHECK(!cart_load(file, file_size) && cart.submapper == 4, "a short NES 2.0 file");
	make(0, 16, 8, 0);
	file_size += 1000;
	CHECK(!cart_load(file, file_size) && cart.chr[0x1c00] == 7, "too long");

	/* trainer: 1.6 */
	ines(0, 32, 8, 4);
	cart_power();
	CHECK(!memcmp(cart.prg_ram + 0x1000, file + 16, 512) && cart.prg_ram[0xfff] == 0xff, "trainer");
	cart.prg_ram[0x1000] ^= 1;
	cart_power();
	CHECK(cart.prg_ram[0x1000] == file[16], "trainer, power on again");
	PRG32(0);
	ines(1, 32, 8, 6);
	CHECK(!cart_load(file, file_size) && !memcmp(cart.prg_ram + 0x1000, file + 16, 512), "trainer and battery");
	cart.prg_ram[0x1000] ^= 1;
	cart_power();
	CHECK(cart.prg_ram[0x1000] == (file[16] ^ 1), "a trainer does not come over what is kept");
	make2(0, 0, 32, 8, 4, 0, 0);
	CHECK(!cart_load(file, file_size) && cart.prg_ram_size == 0x2000, "a trainer needs memory");
}

/* what is offered as a save file: size, and that its bytes are those at 6000 */
static void battery(unsigned size)
{
	CHECK(cart.battery_size == size, "battery memory %X, not %X", cart.battery_size, size);
	if (size) {
		memset(cart.prg_ram, 0x11, cart.prg_ram_size);
		if (cart.battery_size < cart.prg_ram_size)
			cart.prg_ram[cart.battery_size] = 0x22;
		cart_power();
		CHECK(cart.prg_ram[0] == 0x11 && cart.prg_ram[size - 1] == 0x11, "power on clears the battery memory");
		CHECK(size == cart.prg_ram_size || cart.prg_ram[size] == 0xff, "power on leaves the other memory");
	}
}
static void test_batteries(void)
{
	static const uint8_t boards[] = { 0, 1, 2, 3, 4, 7, 9, 10, 11, 34, 66, 69, 71, 118, 119, 206 };

	for (unsigned i = 0; i < sizeof boards; i++) {				/* as the former core has it */
		ines(boards[i], 128, 32, 0); battery(0);
		ines(boards[i], 128, 32, 2); battery(0x2000);
		CHECK(cart_load(file, file_size) == NULL && cart.prg_ram[0] == 0xff && cart.prg_ram[0x1fff] == 0xff,
			"not FF");
	}
	ines(1, 128, 0, 2); battery(0x2000);
	ines(1, 512, 0, 2); battery(0x2000);
	ines(5, 128, 32, 2); battery(0x8000);
	ines(5, 128, 32, 0); battery(0);
	make(1, 512, 0, 2), file[8] = 4, start(); battery(0x8000);
	make(1, 256, 0, 2), file[8] = 2, start(); battery(0x2000);
	make(2, 128, 0, 2), file[10] = 0x10, start(); battery(0); OPEN(0x6000);
	nes2(1, 0, 256, 0, 2, 0x77, 7); battery(0x2000); CHECK(cart.prg_ram_size == 0x4000, "SOROM");
	nes2(1, 0, 256, 0, 2, 0x90, 7); battery(0x8000);
	nes2(4, 0, 256, 128, 0, 0x07, 0); battery(0);
	nes2(4, 1, 256, 128, 2, 0x40, 0); battery(0x2000);
	nes2(2, 0, 128, 0, 0, 0, 7); battery(0); OPEN(0x6000);
	nes2(0, 0, 32, 8, 0, 0x05, 0);						/* 2.18: 2 KiB, four times */
	CHECK(lies(0x6000, 2, OF_RAM) && lies(0x6800, 2, OF_RAM) && lies(0x7800, 2, OF_RAM) && nes_wr[15], "2 KiB");
	nes2(0, 0, 32, 8, 0, 0x06, 0);
	CHECK(lies(0x6000, 4, OF_RAM) && lies(0x7000, 4, OF_RAM), "4 KiB");
	nes2(0, 0, 32, 8, 0, 0x01, 0);
	CHECK(cart.prg_ram_size == 0x800, "128 bytes");
	nes2(250, 0, 32, 8, 2, 0, 0);						/* 1.17: a memory in a chip */
	CHECK(cart.prg_ram_size == 0x80 && cart.battery_size == 0x80, "in a chip"); OPEN(0x6000);
	ines(250, 32, 8, 2);
	CHECK(cart.prg_ram_size == 0x80 && cart.battery_size == 0x80, "in a chip, old file"); OPEN(0x6000);
	nes2(0, 0, 32, 0, 0, 0, 0); CHR_RAM(0, 8, 0);
	nes2(0, 0, 32, 0, 0, 0, 9); CHECK(cart.chr_ram_size == 0x8000, "32 KiB of CHR-RAM");
	cart_reset();
	CHECK(buttons == 0, "the button, other board");
	ines(250, 32, 8, 0);
	cart_reset();
	CHECK(buttons == 1, "the button");
}

/* 2.20: an old file without a battery does not say whether there is memory; M4.26 */
static void test_no_ram(void)
{
	ines(4, 128, 32, 0);
	for (unsigned i = 0; i < 2; i++) {
		cart_power(); OPEN(0x6000);
		w(0x6123, 0x42);
		CHECK(rd(0x6123) == 0x42 && rd(0x6124) == 0xff && nes_wr[13], "memory, as soon as it is used");
	}
	ines(4, 128, 32, 0), cart_power(), w(0xa001, 0), w(0x6000, 1);
	CHECK(!nes.board.ram_used, "it was off"); w(0xa001, 0x80); OPEN(0x6000); w(0x6000, 1);
	CHECK(rd(0x6000) == 1, "on");
	ines(4, 128, 32, 2), cart_power(); CHECK(rd(0x6000) == 0x00 && nes_rd[12], "with a battery: always");
	nes2(4, 0, 128, 32, 0, 7, 0), cart_power(); CHECK(nes_rd[12], "NES 2.0: as it says");
	make(4, 128, 32, 0), file[8] = 1, start(), cart_power(); CHECK(nes_rd[12], "byte 8: as it says");
	ines(1, 128, 32, 0), cart_power(); CHECK(nes_rd[12], "only with an MMC3");
}

/* ---------------------------------------------------------------- banks: 2.6, O11 */

static void test_banks(void)
{
	static const struct { int n; uint32_t count, is; } some[] = {
		{ 0, 1, 0 }, { 5, 1, 0 }, { -1, 1, 0 }, { -2, 1, 0 }, { 7, 4, 3 }, { -1, 4, 3 }, { -3, 4, 1 },
		{ 255, 32, 31 },
		{ 2, 3, 2 }, { 3, 3, 2 }, { 5, 3, 1 }, { 7, 3, 2 },			/* 2 + 1 */
		{ 6, 6, 4 }, { 7, 6, 5 }, { 15, 6, 5 }, { -1, 6, 5 },			/* 4 + 2 */
		{ 7, 7, 6 }, { 5, 7, 5 }, { 9, 7, 1 },					/* 4 + 2 + 1 */
		{ 5, 5, 4 }, { 6, 5, 4 }, { 7, 5, 4 }, { 48, 40, 32 }, { 47, 40, 39 }, { 63, 40, 39 } };

	for (unsigned i = 0; i < sizeof some / sizeof *some; i++)
		CHECK(bank_of(some[i].n, some[i].count) == some[i].is, "%d of %u is %u", some[i].n, some[i].count,
			bank_of(some[i].n, some[i].count));
	for (int n = -300; n < 2000; n++)
		for (uint32_t count = 1; count < 70; count++)
			CHECK(bank_of(n, count) < count, "%d of %u is %u", n, count, bank_of(n, count));
}

/* ---------------------------------------------------------------- the simple boards */

static void no_conflicts(void) { cart.conflicts = 0; }
static void test_simple(void)
{
	/* 0: M0.1, M0.3, M0.5; 2.16, 2.17 */
	ines(0, 16, 8, 0); PRG16(0x8000, 0); PRG16(0xc000, 0); CHR(0, 8, 0);
	w(0x8000, 1); PRG16(0x8000, 0);
	CHECK(rd(0x5000) == 0xa5 && cart_byte(0x1234) == cart.chr[0x1234], "open bus");
	nes_vrd[4] = 0;
	CHECK(cart_byte(0x1234) == 0x34, "2.17");
	ines(0, 32, 0, 0); PRG32(0); CHR_RAM(0, 8, 0); RAM8(0x6000, 0); WRITABLE(0x6000, 1);
	ines(0, 48, 8, 0);
	CHECK(lies(0x4800, 46, 2) && !nes_wr[12], "NROM-368: 4800 has KiB %X", kib(0x4800));
	CHECK(!nes_rd[8], "4000-47FF");

	/* 2: M2.1, M2.2 */
	ines(2, 128, 0, 1); VM; no_conflicts(); PRG16(0x8000, 0); PRG16(0xc000, 7); CHR_RAM(0, 8, 0);
	w(0x8000, 3); PRG16(0x8000, 3); w(0xffff, 0x15); PRG16(0x8000, 5); PRG16(0xc000, 7);
	w(0x7fff, 1); PRG16(0x8000, 5);
	nes2(2, 0, 4096, 0, 0, 0, 7); w(0x8000, 0xfe); PRG16(0x8000, 0xfe); PRG16(0xc000, 255);

	/* 3: M3.1, M3.2, M3.7 */
	ines(3, 32, 32, 0); no_conflicts(); PRG32(0); CHR(0, 8, 0); w(0x8000, 2); CHR(0, 8, 16); w(0xabcd, 0x31);
	CHR(0, 8, 8);
	ines(3, 16, 128, 0); no_conflicts(); w(0x8000, 15); CHR(0, 8, 120); PRG16(0xc000, 0);
	nes2(3, 3, 32, 32, 0, 0, 0); no_conflicts(); w(0x6000, 0x41); CHR(0, 8, 0); w(0x8000, 1);
	CHECK(ppu_was_at == clk - 2, "3: ppu_to");

	/* 7: M7.1, M7.2 */
	ines(7, 256, 0, 0); no_conflicts(); ONE(0); PRG32(0); w(0x8000, 0x13); ONE(1); PRG32(3); w(0x8000, 0x07);
	ONE(0); PRG32(7);
	ines(7, 512, 0, 0); no_conflicts(); w(0x8000, 0xe9); PRG32(9); ONE(0);

	/* 11: M11.1; 66: M66.1, M66.2 */
	ines(11, 128, 128, 1); no_conflicts(); w(0x8000, 0xb2); PRG32(2); CHR(0, 8, 88); VM; w(0x8000, 0xbe); PRG32(2);
	ines(66, 128, 32, 1); no_conflicts(); w(0x8000, 0x21); PRG32(2); CHR(0, 8, 8); VM; w(0x8000, 0xdf); PRG32(1);
	CHR(0, 8, 24);
	ines(66, 512, 128, 0); no_conflicts(); w(0x8000, 0xfe); PRG32(15); CHR(0, 8, 112);

	/* 13: M13.1 */
	ines(13, 32, 0, 1); no_conflicts(); CHECK(cart.chr_ram_size == 0x4000, "CPROM");
	CHR_RAM(0, 4, 0); CHR_RAM(4, 4, 0); w(0x8000, 3); CHR_RAM(0, 4, 0); CHR_RAM(4, 4, 12); w(0x8000, 0xfd);
	CHR_RAM(4, 4, 4);

	/* 34: M34.1, M34.2 */
	ines(34, 128, 0, 0); no_conflicts(); w(0x8000, 3); PRG32(3); CHR_RAM(0, 8, 0); w(0x7ffd, 1); PRG32(3);
	ines(34, 64, 64, 1); VM; w(0x8000, 1); PRG32(0); w(0x7ffd, 0xff); PRG32(1); w(0x7ffe, 0xf3); CHR(0, 4, 12);
	w(0x7fff, 0x1e); CHR(4, 4, 56); CHR(0, 4, 12);
	CHECK(rd(0x7ffd) == 0xff && rd(0x7ffe) == 0xf3 && rd(0x7fff) == 0x1e, "the memory below the registers");
	w(0x7ffc, 0x77), w(0x6001, 0x66);
	CHECK(rd(0x7ffc) == 0x77 && rd(0x6001) == 0x66 && cart.conflicts == 0, "NINA: memory"); PRG32(1);
	nes2(34, 1, 64, 8, 0, 0, 0); w(0x7ffd, 1); PRG32(1); nes2(34, 2, 64, 64, 0, 0, 0); no_conflicts(); w(0x7ffd, 1);
	PRG32(0);

	/* 71: M71.1, M71.2 */
	ines(71, 256, 0, 1); PRG16(0x8000, 0); PRG16(0xc000, 15); VM; w(0xc000, 0xf6); PRG16(0x8000, 6);
	w(0x8000, 0x10); VM;
	w(0xbfff, 0x10); VM; PRG16(0x8000, 6); w(0x9000, 0x10); ONE(1); w(0x9fff, 0xef); ONE(0); PRG16(0xc000, 15);

	/* 206: M206.1, M206.2 */
	ines(206, 128, 64, 1); VM; PRG16(0xc000, 7);
	for (unsigned i = 0; i < 8; i++)
		/* bits 7-6 are not there */
		w(0x8000, (uint8_t)(0xf8 | i)), w(0x8001, (uint8_t)(0xc0 | (0x25 + i)));
	CHR(0, 2, 0x24); CHR(2, 2, 0x26); CHR(4, 4, 0x27); PRG8(0x8000, 0xb); PRG8(0xa000, 0xc); PRG16(0xc000, 7); VM;
	w(0xa000, 1); VM; w(0xc001, 0); w(0xe001, 0);
	nes2(206, 1, 32, 32, 0, 0, 0); w(0x8000, 6); w(0x8001, 3); PRG32(0);
	ines(206, 128, 64, 8); FOUR;
}

/* 2.12 - 2.15, O19 */
static void test_conflicts(void)
{
	static const struct { uint16_t mapper; uint8_t sub, yes; } some[] = { { 2, 0, 0 }, { 2, 1, 0 }, { 2, 2, 1 },
		{ 3, 0, 1 },
		{ 3, 1, 0 }, { 3, 2, 1 }, { 7, 0, 0 }, { 7, 1, 0 }, { 7, 2, 1 }, { 11, 0, 0 }, { 11, 2, 1 },
		{ 13, 0, 1 }, { 34, 2, 1 },
		{ 34, 1, 0 }, { 66, 0, 1 }, { 1, 0, 0 }, { 4, 0, 0 }, { 5, 0, 0 }, { 69, 0, 0 }, { 71, 0, 0 },
		{ 9, 0, 0 },
		{ 206, 0, 0 } };

	for (unsigned i = 0; i < sizeof some / sizeof *some; i++) {
		nes2(some[i].mapper, some[i].sub, 128, some[i].mapper == 13 ? 0 : 32, 0, 0, 0);
		CHECK(cart.conflicts == some[i].yes, "conflicts: %u", cart.conflicts);
	}
	make(2, 128, 0, 0), file[10] = 0x20, start();
	CHECK(cart.conflicts == 1, "conflicts in byte 10");
	w(0xc000 + 6 * 1024, 0xff);					/* KiB 112 + 6 = 76: bits 6, 5, 4, 2, 1 */
	CHECK(R[0] == 0x76, "written AND what lies there: %X", R[0]); PRG16(0x8000, 6);
	w(0xc000, 0x05); PRG16(0x8000, 0);				/* KiB 70 */
}

/* ---------------------------------------------------------------- 1: M1 */

static void m1(uint16_t a, unsigned v)
{
	for (unsigned i = 0; i < 5; i++)
		/* M1.4 */
		w(i == 4 ? a : (uint16_t)(0x8000 | i * 0x1e0f), (uint8_t)((v >> i & 1) | 0x7e * (i & 1)));
}
enum { M1C = 0x8000, M1A = 0xa000, M1B = 0xdfff, M1P = 0xffff };
static void test_mmc1(void)
{
	ines(1, 256, 128, 1);
	PRG16(0x8000, 0); PRG16(0xc000, 15); RAM8(0x6000, 0); WRITABLE(0x6000, 1);		/* M1.10 */
	m1(M1P, 5); PRG16(0x8000, 5); PRG16(0xc000, 15);
	m1(M1C, 0x0c); ONE(0); m1(M1C, 0x0d); ONE(1); m1(M1C, 0x0e); VM; m1(M1C, 0x0f); HM;	/* M1.7 */
	m1(M1C, 0x0b); PRG16(0x8000, 0); PRG16(0xc000, 5); HM;
	m1(M1C, 0x07); PRG32(2); m1(M1C, 0x03); PRG32(2); m1(M1P, 4); PRG32(2);
	m1(M1A, 7); CHR(0, 8, 24); m1(M1B, 9); CHR(0, 8, 24);					/* M1.8 */
	m1(M1C, 0x1f); CHR(0, 4, 28); CHR(4, 4, 36); m1(M1A, 31); CHR(0, 4, 124); CHR(4, 4, 36); PRG16(0xc000, 15);
	m1(M1P, 0x15); OPEN(0x6000); PRG16(0x8000, 5); m1(M1P, 0x05); RAM8(0x6000, 0);		/* M1.9 */

	/* M1.3: bit 7 */
	m1(M1C, 0x12); w(0x8000, 1), w(0x8000, 1), w(0x8000, 1); w(0xe000, 0x80);
	CHECK(R[M1_CONTROL] == 0x1e && R[M1_PRG] == 5 && R[M1_CHR] == 31 && R[M1_N] == 0, "reset: %X", R[M1_CONTROL]);
	m1(M1P, 6); PRG16(0x8000, 6);

	/* M1.5: two writes in two clocks */
	static const uint8_t twice[4][3] = { { 0x80, 0x01, 0 }, { 0x01, 0x00, 1 }, { 0x01, 0x81, 0 },
		{ 0x80, 0x80, 0 } };
	for (unsigned i = 0; i < 4; i++) {
		w(0x8000, 0x80);
		w(0x8000, 0);
		write_at(0x8000, twice[i][0], clk), write_at(0x8000, twice[i][1], clk + 1), clk += 9;
		CHECK(R[M1_N] == (twice[i][2] ? 2 : 0) && (!twice[i][2] || R[M1_BITS] == 2), "twice %u: %u bits, %X", i,
			R[M1_N],
			R[M1_BITS]);
	}
	w(0x8000, 0x80);
	/* the picture ended between them */
	write_at(0x8000, 1, clk), cart_rebase(clk + 1), write_at(0x8000, 0, 0), clk = 10;
	CHECK(R[M1_N] == 1, "twice, over the end of a picture");
	write_at(0x8000, 1, clk), write_at(0x8000, 1, clk + 1), write_at(0x8000, 1, clk + 2), clk += 9;
	CHECK(R[M1_N] == 2, "three in a row count once: each has one in front of it");

	/* 512 KiB: M1.13.  Memory: M1.9, M1.11 */
	ines(1, 512, 0, 0); PRG16(0xc000, 15); m1(M1A, 0x10); PRG16(0xc000, 31); PRG16(0x8000, 16); RAM8(0x6000, 0);
	m1(M1P, 3); PRG16(0x8000, 19); m1(M1C, 0x08); PRG16(0x8000, 16); PRG16(0xc000, 19); m1(M1C, 0); PRG32(9);
	m1(M1A, 1); PRG32(1); CHR_RAM(0, 8, 0); m1(M1C, 0x1c); CHR_RAM(0, 4, 4); CHR_RAM(4, 4, 0);	/* M1.8 */
	/* both halves differ in bit 4: M1.12 */
	m1(M1B, 0x10);
	CHECK(!nes_rd[16] && !nes_rd[31] && !nes_rd[12], "asked");
	nes.ppu.address = 0x0ff0; PRG16(0x8000, 3); PRG16(0xc000, 15);
	nes.ppu.address = 0x1ff0; PRG16(0x8000, 19); PRG16(0xc000, 31); RAM8(0x6000, 0);
	w(0x6005, 0x5a); CHECK(ppu_was_at == clk - 2 && cart.prg_ram[5] == 0x5a, "memory, asked");
	m1(M1A, 0x10); CHECK(nes_rd[16] && nes_rd[31] && nes_rd[12], "not asked any more"); PRG16(0x8000, 19);

	nes2(1, 0, 512, 0, 0, 0x90, 7);							/* SXROM */
	for (unsigned i = 0; i < 4; i++)
		m1(M1A, i << 2), RAM8(0x6000, i);
	m1(M1A, 1 << 2); RAM8(0x6000, 1); m1(M1A, 2 << 2); RAM8(0x6000, 2); m1(M1A, 0x10); RAM8(0x6000, 0);
	nes2(1, 0, 256, 0, 0, 0x08, 7);							/* SOROM, no battery */
	m1(M1A, 8); RAM8(0x6000, 1); m1(M1A, 4); RAM8(0x6000, 0); m1(M1A, 0x14); RAM8(0x6000, 0);
	nes2(1, 0, 256, 0, 2, 0x77, 7);					/* SOROM: the second chip has the battery */
	RAM8(0x6000, 1); m1(M1A, 8); RAM8(0x6000, 0);
	nes2(1, 0, 256, 64, 2, 0x77, 0);						/* SZROM: M1.15 */
	RAM8(0x6000, 1); m1(M1A, 0x18); RAM8(0x6000, 0); CHR(0, 8, 32); m1(M1A, 0x08); RAM8(0x6000, 1);
	nes2(1, 0, 256, 0, 2, 0x70, 7);							/* SNROM: M1.14 */
	m1(M1A, 0x10); OPEN(0x6000); m1(M1A, 0); RAM8(0x6000, 0); m1(M1P, 0x10); OPEN(0x6000);
	nes2(1, 0, 256, 128, 2, 0x70, 0); m1(M1A, 0x10); RAM8(0x6000, 0);	/* SKROM: bit 4 is a bank of patterns */
	nes2(1, 0, 256, 0, 0, 0, 7); OPEN(0x6000);

	/* an old file with patterns in memory: SNROM until bits 3-2 are used */
	ines(1, 256, 0, 2); m1(M1A, 0x10); OPEN(0x6000); m1(M1A, 0); RAM8(0x6000, 0);
	m1(M1A, 8); RAM8(0x6000, 2); m1(M1A, 0x10); RAM8(0x6000, 0); m1(M1A, 0x0c); RAM8(0x6000, 3);
	ines(1, 512, 0, 2); m1(M1A, 0x10); RAM8(0x6000, 0);					/* SUROM */
	ines(1, 256, 128, 2); m1(M1A, 0x1f); RAM8(0x6000, 0); CHECK(cart.prg_ram_size == 0x2000, "SKROM");

	nes2(1, 5, 32, 128, 0, 0, 0); m1(M1P, 1); PRG32(0); m1(M1C, 8); PRG32(0);		/* M1.16 */
	nes2(1, 7, 128, 128, 0, 0, 0); m1(M1C, 0x0e); HM; PRG16(0xc000, 7);			/* M1.17 */
	ines(155, 256, 128, 0); m1(M1P, 0x12); RAM8(0x6000, 0); PRG16(0x8000, 2); PRG16(0xc000, 7);	/* M1.9 */
	m1(M1P, 0x1b); PRG16(0x8000, 11); PRG16(0xc000, 15); m1(M1P, 0x0b); PRG16(0xc000, 15);
	m1(M1C, 8); PRG16(0x8000, 0); PRG16(0xc000, 11); m1(M1P, 0x1b); PRG16(0x8000, 8);
}

/* ---------------------------------------------------------------- 4, 118, 119: M4 */

static void m3(unsigned reg, unsigned v) { w(0x8000, (uint8_t)((R[M3_SELECT] & 0xc0) | reg)); w(0x9fff, (uint8_t)v); }
static int32_t a12_step(void)			/* A12 falls, and rises much later: one step.  The answer: its dot */
{
	look(0x0450, LOOK_IDLE);
	dots_to(dots + 20);
	look(0x1450, LOOK_IDLE);
	return dots;
}
static unsigned steps_to_irq(unsigned most)
{
	for (unsigned i = 1; i <= most; i++) {
		int32_t dot;

		came = NEVER;
		dot = a12_step();
		dots_to(dots + 9);
		if (came != NEVER) {
			CHECK(came == sees(dot), "the interrupt comes in clock %d, not %d", came, sees(dot));
			return i;
		}
	}
	return 0;
}
static void mmc3_irq(unsigned latch)
{
	w(0xc000, (uint8_t)latch), w(0xc001, 0), w(0xe000, 0), w(0xe001, 0);
	begin();
}

static void test_mmc3(void)
{
	ines(4, 256, 256, 1);
	PRG16(0xc000, 15); CHR(0, 8, 0); RAM8(0x6000, 0); WRITABLE(0x6000, 1);			/* M4.6 */
	for (unsigned i = 0; i < 6; i++)
		m3(i, 0x41 + 0x10 * i);
	m3(6, 0x46), m3(7, 0xc9);								/* M4.3: bits 7-6 */
	PRG8(0x8000, 6); PRG8(0xa000, 9); PRG16(0xc000, 15);
	/* M4.4 */
	CHR(0, 2, 0x40); CHR(2, 2, 0x50); CHR(4, 1, 0x61); CHR(5, 1, 0x71); CHR(6, 1, 0x81); CHR(7, 1, 0x91);
	w(0x8000, 0x40); PRG8(0x8000, 30); PRG8(0xa000, 9); PRG8(0xc000, 6); PRG8(0xe000, 31);	/* M4.5 */
	m3(6, 3); PRG8(0xc000, 3); PRG8(0x8000, 30); m3(7, 4); PRG8(0xa000, 4);
	w(0x9ffe, 0xc0); CHR(4, 2, 0x40); CHR(6, 2, 0x50); CHR(0, 1, 0x61); CHR(1, 1, 0x71); CHR(2, 1, 0x81);
	CHR(3, 1, 0x91);
	m3(1, 0x23); CHR(6, 2, 0x22); m3(4, 0x12); CHR(2, 1, 0x12);
	w(0xa000, 0); VM; w(0xbffe, 0xff); HM;
	w(0xa001, 0); OPEN(0x6000); w(0xbfff, 0xc0); RAM8(0x6000, 0); WRITABLE(0x6000, 0); w(0xa001, 0x80);
	WRITABLE(0x6000, 1);
	CHECK(mmc3_ram_writable() && mmc3_prg(0) == -2 && mmc3_prg(2) == 3 && mmc3_chr(6) == 0x22,
		"what boards can ask");
	ines(4, 256, 256, 8); FOUR; w(0xa000, 1); FOUR;						/* M4.25 */
	nes2(4, 2, 256, 256, 1, 0, 0); w(0xa000, 1); VM;					/* M4.20 */

	/* the filter: M4.7.  low for so many dots, beginning in each dot of a clock */
	ines(4, 256, 256, 0);
	for (int32_t low = 1; low < 14; low++)
		for (int32_t phase = 0; phase < 3; phase++) {
			mmc3_irq(0);
			look(0x1000, LOOK_IDLE);
			dots_to(dots + 30 + phase);
			w(0xc001, 0), w(0xe000, 0), w(0xe001, 0), came = NEVER;
			look(0x0000, LOOK_IDLE);
			int32_t falls = 0;	/* of M2: it falls at the end of each access, in front of dot 3 * c */
			for (int32_t k = dots + 1; k <= dots + low; k++)
				falls += k % 3 == 0;
			dots_to(dots + low);
			look(0x1000, LOOK_2007);
			dots_to(dots + 9);
			CHECK((came != NEVER) == (falls >= 3), "A12 low for %d dots, %d falls of M2: %d", low, falls,
				came);
			clk += 2;
		}

	for (unsigned old = 0; old < 3; old++) {				/* M4.13, M4.14; 2: an MMC6, M4.23 */
		nes2(4, old == 2 ? 1 : old * 4, 256, 256, 0, 0, 0);
		look(0x1000, LOOK_IDLE);
		for (unsigned latch = 1; latch < 256; latch += 1 + latch / 3) {
			mmc3_irq(latch);
			CHECK(steps_to_irq(300) == latch + 1, "latch %u: first", latch);
			w(0xe000, 0), w(0xe001, 0);
			CHECK(steps_to_irq(300) == latch + 1, "latch %u: again", latch);
			CHECK(nes.board.irq && (a12_step(), dots_to(dots + 9), nes.board.irq), "it stays");
		}
		mmc3_irq(0);
		CHECK(steps_to_irq(3) == 1, "latch 0");
		w(0xe000, 0), w(0xe001, 0);
		CHECK(steps_to_irq(3) == (old ? 0 : 1), "latch 0, again");
		w(0xe000, 0), w(0xe001, 0), w(0xc001, 0);
		CHECK(steps_to_irq(3) == 1, "latch 0, a wish");

		mmc3_irq(2);									/* M4.15 */
		CHECK(steps_to_irq(9) == 3, "latch 2");
		w(0xe000, 0), w(0xe001, 0), a12_step(), a12_step();
		w(0xc000, 3), w(0xc001, 0), w(0xc000, 4);
		CHECK(steps_to_irq(9) == 5, "the latch is read in the step");
		mmc3_irq(5), a12_step(), a12_step(), w(0xc000, 1);
		CHECK(steps_to_irq(9) == 4, "a new latch does not change what is running");

		mmc3_irq(2), w(0xe000, 0);							/* M4.16 */
		CHECK(steps_to_irq(1) == 0, "off");
		w(0xe001, 0);
		dots_to(dots + 30);
		CHECK(came == NEVER && !nes.board.irq, "turning it on brings nothing back");
		CHECK(steps_to_irq(9) == 2, "the counter went on");
		w(0xe000, 0);
		CHECK(!nes.board.irq && mmc3_irq_at() == NEVER, "withdrawn");
		mmc3_irq(0), look(0x0450, LOOK_IDLE);				/* a step in the dot before the write */
		dots_to(dots / 3 * 3 + 32), look(0x1450, LOOK_IDLE);
		CHECK(nes.board.when[1] == clk + 1, "a step in the last dot");
		cart_write(0xe000, 0, clk + 1), cart_to(clk + 9);
		CHECK(!nes.board.irq, "withdrawn before anybody saw it");
		clk += 10;
	}

	/* lines: M4.9, ppu.md 7.9 */
	for (unsigned k = 0; k < 4; k++) {
		uint16_t background = k & 1 ? 0x1000 : 0, sprites = k & 2 ? 0x1000 : 0;
		static const int16_t dot[4] = { -1, 325, 261, -1 };
		int32_t from;

		ines(4, 256, 256, 0);
		begin();
		line(background, sprites), line(background, sprites), line(background, sprites);
		cart_write(0xc000, 7, clk), cart_write(0xc001, 0, clk), cart_write(0xe001, 0, clk);
		from = dots, came = NEVER;
		for (unsigned i = 0; i < 20; i++)
			line(background, sprites);
		if (dot[k] < 0)
			CHECK(came == NEVER, "lines %u: %d", k, came);
		else
			CHECK(came == sees(from + 7 * 341 + dot[k]), "lines %u: clock %d, dot %d", k, came,
				came * 3 - from);
	}

	/* what a fast version knows in advance: the head of cart.c */
	nes2(4, 0, 256, 256, 0, 0, 0);
	mmc3_irq(9), a12_step(), a12_step(), a12_step();
	CHECK(nes.board.count == 7 && !R[M3_WISH] && steps_to_irq(99) == 7, "count");

	/* MMC6: M4.23, and where its bytes lie in a save file */
	for (unsigned told = 0; told < 2; told++) {
		if (told)
			nes2(4, 1, 256, 128, 2, 0x40, 0);
		else
			ines(4, 256, 128, 2);
		if (!told) {
			RAM8(0x6000, 0);					/* an MMC3 until it shows what it is */
			w(0xa001, 0xf0);
		}
		w(0x8000, 0x20);
		OPEN(0x6000);
		CHECK(!R[M3_RAM], "A001 is 0 before");
		w(0xa001, 0xf0);
		w(0x7000, 0x12), w(0x71ff, 0x13), w(0x7200, 0x14), w(0x73ff, 0x15), w(0x6000, 0x16);
		CHECK(cart.prg_ram[0x1000] == 0x12 && cart.prg_ram[0x11ff] == 0x13 && cart.prg_ram[0x1200] == 0x14 &&
			cart.prg_ram[0x13ff] == 0x15, "MMC6: written");
		CHECK(rd(0x7400) == 0x12 && rd(0x7e00) == 0x14 && rd(0x7fff) == 0x15 && rd(0x6000) == 0xa5,
			"MMC6: read");
		w(0xa001, 0xb0), w(0x7200, 1), w(0x7000, 2);			/* the upper half only for reading */
		CHECK(rd(0x7200) == 0x14 && rd(0x7000) == 2, "MMC6: bit 6");
		w(0xa001, 0xd0), w(0x7200, 1), w(0x7000, 3);		/* bit 5 is off: the lower one is not there */
		CHECK(rd(0x7200) == 1 && rd(0x7000) == 0 && cart.prg_ram[0x1000] == 2, "MMC6: bit 5");
		w(0xa001, 0x50);
		CHECK(rd(0x7200) == 0xa5 && rd(0x7000) == 0xa5, "MMC6: none");
		w(0xa001, 0xf0), w(0x8000, 0);
		CHECK(rd(0x7200) == 0xa5, "MMC6: off");
		w(0xa001, 0xf0), w(0x8000, 0x20);
		CHECK(rd(0x7200) == 0xa5, "MMC6: A001 stays 0 while it is off");
	}
	ines(4, 256, 128, 0); w(0x8000, 0x20); RAM8(0x6000, 0);				/* no battery: no MMC6 */

	/* M118, M119 */
	ines(118, 128, 128, 1);
	m3(0, 0x84), m3(1, 0x06), m3(2, 0x80), m3(3, 0), m3(4, 0), m3(5, 0x90);
	CHECK(tables_are(1, 1, 0, 0), "118"); CHR(0, 2, 4); CHR(7, 1, 0x10);
	w(0x8000, 0x80); CHECK(tables_are(1, 0, 0, 1), "118, the other way"); w(0xa000, 1);
	CHECK(tables_are(1, 0, 0, 1), "118: A000");
	ines(119, 128, 64, 1);
	m3(0, 0x42), m3(1, 0x3e), m3(2, 0x47), m3(3, 0x07);
	CHR_RAM(0, 2, 2); CHR(2, 2, 0x3e); CHR_RAM(4, 1, 7); CHR(5, 1, 7); w(0xa000, 1); HM;
	nes2(119, 0, 128, 64, 1, 0, 0); m3(0, 0x42); CHR_RAM(0, 2, 2);

	/* an MMC3 in a larger board */
	ines(251, 512, 256, 1);
	PRG8(0xe000, 0x1f); PRG8(0xc000, 0x1e); m3(6, 0x35); PRG8(0x8000, 0x15); m3(0, 0x84); CHR(0, 2, 0x84); m3(2, 1);
	CHR(4, 1, 0x81);
	w(0xa001, 0); OPEN(0x6000); w(0xa000, 1); HM;
}

/* ---------------------------------------------------------------- 64, 158: M64 */

static void test_rambo(void)
{
	static const uint8_t value[16] = { 0x10, 0x21, 0x32, 0x43, 0x54, 0x65, 6, 7, 0x76, 0x87, 0, 0, 0, 0, 0, 5 };

	ines(64, 128, 256, 0);
	PRG8(0xe000, 15);
	for (unsigned i = 0; i < 16; i++)
		w(0x8000, (uint8_t)i), w(0x8001, value[i]);
	PRG8(0x8000, 6); PRG8(0xa000, 7); PRG8(0xc000, 5); PRG8(0xe000, 15);			/* M64.2 */
	/* M64.3 */
	CHR(0, 2, 0x10); CHR(2, 2, 0x20); CHR(4, 1, 0x32); CHR(5, 1, 0x43); CHR(6, 1, 0x54); CHR(7, 1, 0x65);
	w(0x8000, 0x20); CHR(0, 1, 0x10); CHR(1, 1, 0x76); CHR(2, 1, 0x21); CHR(3, 1, 0x87); CHR(4, 1, 0x32);
	w(0x8000, 0xe0); CHR(4, 1, 0x10); CHR(5, 1, 0x76); CHR(6, 1, 0x21); CHR(7, 1, 0x87); CHR(0, 1, 0x32);
	CHR(3, 1, 0x65);
	PRG8(0x8000, 5); PRG8(0xa000, 7); PRG8(0xc000, 6);
	/* one bit of the select after the other, and the numbers of the program */
	w(0x8000, 0xa6); PRG8(0x8000, 6); PRG8(0xc000, 5); w(0x8001, 9); PRG8(0x8000, 9); PRG8(0xc000, 5);
	w(0x8000, 0xe7); PRG8(0x8000, 5); PRG8(0xc000, 9); w(0x8001, 3); PRG8(0xa000, 3); CHR(5, 1, 0x76);
	w(0x8000, 0xcf); CHR(4, 2, 0x10); CHR(0, 1, 0x32); w(0x8001, 4); PRG8(0x8000, 4); PRG8(0xc000, 9);
	w(0x8000, 0x4f); CHR(0, 2, 0x10); CHR(4, 1, 0x32); PRG8(0x8000, 4);
	w(0xa000, 0); VM; w(0xa000, 1); HM; w(0xa001, 0); RAM8(0x6000, 0);

	/* M64.6, M64.7: clocks.  The first step is 4 clocks behind the write to C001, the line one behind a step */
	for (unsigned latch = 0; latch < 256; latch += 5) {
		unsigned first = latch ? (latch | 1) + 1 : 1, next = latch + 1;
		int32_t at;

		w(0xc000, (uint8_t)latch), w(0xe000, 0);
		at = clk;
		w(0xc001, 1), w(0xe001, 0);
		CHECK(cart_irq_at() == at + 4 * (int32_t)first + 1, "irq_at %d", cart_irq_at() - at);
		begin(), dots_to(dots + 3500);
		CHECK(came == at + 4 * (int32_t)first + 1, "latch %u: %d clocks", latch, came - at);
		clk++, w(0xe000, 0), w(0xe001, 0);
		at += 4 * (int32_t)first;
		while (at + 4 * (int32_t)next + 1 < clk - 1)
			at += 4 * (int32_t)next;
		CHECK(cart_irq_at() == at + 4 * (int32_t)next + 1, "latch %u, again: %d, not %d", latch, cart_irq_at(),
			at + 4 * (int32_t)next + 1);
		begin(), dots_to(dots + 3500);
		CHECK(came == at + 4 * (int32_t)next + 1, "latch %u: the next comes after %d", latch, came - at);
		clk++;
	}
	/* M64.5: A12 */
	w(0xc001, 0), w(0xe000, 0);
	begin(), look(0x1000, LOOK_IDLE);
	for (unsigned latch = 2; latch < 9; latch++) {
		int32_t dot = 0;
		unsigned n = 0;

		w(0xc000, (uint8_t)latch), w(0xc001, 0), w(0xe000, 0), w(0xe001, 0), begin();
		while (came == NEVER && n++ < 20)
			dot = a12_step(), dots_to(dots + 30);
		CHECK(n == (latch | 1) + 1 && came == sees(dot) + 2, "latch %u: step %u, %d clocks", latch, n,
			came - sees(dot));
	}
	ines(158, 128, 128, 0);									/* M64.9 */
	w(0x8000, 0), w(0x8001, 0x82), w(0x8000, 1), w(0x8001, 2); CHECK(tables_are(1, 1, 0, 0), "158"); CHR(0, 2, 2);
	w(0x8000, 0xa2), w(0x8001, 0x80); CHECK(tables_are(1, 0, 0, 0), "158, K"); w(0xa000, 1);
	CHECK(tables_are(1, 0, 0, 0), "158: A000");
}

/* ---------------------------------------------------------------- 9, 10: M9, M10 */

static void test_mmc2(void)
{
	for (unsigned four = 0; four < 2; four++) {
		ines(four ? 10 : 9, 128, 128, 0);
		w(0xa000, 0xf5);
		if (four) {
			PRG16(0x8000, 5); PRG16(0xc000, 7);
		} else {
			PRG8(0x8000, 5); PRG8(0xa000, 13); PRG8(0xc000, 14); PRG8(0xe000, 15);
		}
		w(0xb000, 0xe1), w(0xcfff, 2), w(0xd000, 3), w(0xe000, 4);
		CHR(0, 4, 8); CHR(4, 4, 16);							/* M9.5: FE */
		w(0xf000, 0); VM; w(0xffff, 1); HM; w(0x9fff, 9); CHR(0, 4, 8);
		begin();
		/* M9.2 */
		look(0x0fd0, LOOK_LOW), look(0x1fd0, LOOK_LOW), look(0x0fd8, LOOK_IDLE); CHR(0, 4, 8); CHR(4, 4, 16);
		/* M9.3 */
		CHECK(look(0x0fd8, LOOK_HIGH) == cart.chr[2 * 4096 + 0xfd8], "the byte comes from the old bank");
		CHR(0, 4, 4); CHR(4, 4, 16); same_as_maps("look", 0xfd8);
		look(0x0fef, LOOK_HIGH); CHR(0, 4, four ? 8 : 4);
		look(0x0fe8, LOOK_2007); CHR(0, 4, 8);							/* M9.4 */
		look(0x0fdf, LOOK_SPRITE_HIGH); CHR(0, 4, four ? 4 : 8);
		look(0x1fdb, LOOK_SPRITE_HIGH); CHR(4, 4, 12); look(0x1fe0, LOOK_LOW), look(0x1fe7, LOOK_LOW);
		CHR(4, 4, 12);
		look(0x1fef, LOOK_HIGH); CHR(4, 4, 16); look(0x2fd8, LOOK_TILE), look(0x3fd8, LOOK_2007); CHR(4, 4, 16);
		w(0xd000, 7); CHR(4, 4, 16); look(0x1fd8, LOOK_HIGH); CHR(4, 4, 28); w(0xd000, 0x18); CHR(4, 4, 96);
	}
}

/* ---------------------------------------------------------------- 69: M69 */

static void f7(unsigned reg, unsigned v) { w(0x9fff, (uint8_t)(0xf0 | reg)); w(0xa000, (uint8_t)v); }
static void test_fme7(void)
{
	ines(69, 256, 256, 1);
	PRG8(0xe000, 31);
	for (unsigned i = 0; i < 8; i++)
		f7(i, 0x80 + i * 9), CHR(i, 1, 0x80 + i * 9);
	f7(9, 0xc5), f7(10, 6), f7(11, 7); PRG8(0x8000, 5); PRG8(0xa000, 6); PRG8(0xc000, 7); PRG8(0xe000, 31);
	f7(12, 0); VM; f7(12, 1); HM; f7(12, 2); ONE(0); f7(12, 0xff); ONE(1);
	f7(8, 0x07); PRG8(0x6000, 7); WRITABLE(0x6000, 0); f7(8, 0x40); OPEN(0x6000); f7(8, 0xc3); RAM8(0x6000, 0);
	WRITABLE(0x6000, 1);
	f7(8, 0x85); PRG8(0x6000, 5);
	nes2(69, 0, 256, 256, 0, 0x09, 0); f7(8, 0x43); RAM8(0x6000, 3); WRITABLE(0x6000, 1);		/* M69.3 */
	nes2(69, 0, 256, 256, 0, 0x05, 0); f7(8, 0x43); CHECK(lies(0x6000, 2, OF_RAM) && nes_wr[12], "2 KiB");
	w(0xc000, 7); CHECK(sound_reg == 0 && sound_value == 7 && apu_was_at == clk - 2, "5B");
	w(0xffff, 9); CHECK(sound_reg == 1 && sound_value == 9 && cart_sound(3) == 21 && cart.sound, "5B");

	for (unsigned n = 0; n < 3000; n += 1 + n / 2) {					/* M69.4 */
		int32_t at;

		f7(13, 0), f7(14, n & 255), f7(15, n >> 8);
		clk += 50, cart_to(clk), clk++;
		CHECK(nes.board.count == (int32_t)n, "it does not run: %X", nes.board.count);
		at = clk + 2;
		f7(13, 0x81);
		CHECK(cart_irq_at() == at + (int32_t)n + 1, "irq_at");
		begin(), dots_to(dots + 9300);
		CHECK(came == at + (int32_t)n + 1, "%u: interrupt after %d clocks", n, came - at);
		clk++;
		CHECK(nes.board.irq && (f7(14, 1), nes.board.irq) && (f7(13, n & 1 ? 0x81 : 0), !nes.board.irq),
			"withdrawn by each write to D");
	}
	f7(13, 0x80), f7(14, 9), f7(15, 0), clk += 40, cart_to(clk), clk++;			/* M69.5, O6 */
	CHECK(!nes.board.irq && nes.board.count > 0xff00, "it goes on, no interrupt");
	f7(13, 1); cart_to(clk += 3), clk++; CHECK(!nes.board.irq && cart_irq_at() == NEVER, "not remembered");
	f7(14, 5), f7(15, 0); clk += 99; cart_to(clk), clk++; CHECK(nes.board.count == 5 && !nes.board.irq, "bit 7");
}

/* ---------------------------------------------------------------- 5: M5 */

static uint8_t v5(uint16_t a, unsigned kind_of) { return cart_look(a, kind_of, dots); }
static void frame_lines(unsigned n) { for (unsigned i = 0; i < n; i++) line(0, 0x1000); }

static void test_mmc5_banks(void)
{
	static const uint8_t ram_banks[5][9] = {						/* M5.5; 9: nothing */
		{ 0, 9, 9, 9, 9, 9, 9, 9, 9 }, { 7, 0, 0, 0, 0, 9, 9, 9, 9 }, { 8, 0, 0, 0, 0, 1, 1, 1, 1 },
		{ 9, 0, 1, 2, 3, 9, 9, 9, 9 }, { 10, 0, 1, 2, 3, 4, 5, 6, 7 } };

	ines(5, 512, 512, 0);
	PRG8(0xe000, 63); CHR(0, 8, 0); RAM8(0x6000, 0); WRITABLE(0x6000, 0);
	CHECK(cart.prg_ram_size == 0x10000, "64 KiB");
	w(0x5114, 0x85), w(0x5115, 0x86), w(0x5116, 0x8b), w(0x5117, 0x2d);			/* M5.3 */
	PRG8(0x8000, 5); PRG8(0xa000, 6); PRG8(0xc000, 11); PRG8(0xe000, 0x2d);
	w(0x5100, 0xfe); PRG8(0x8000, 6); PRG8(0xa000, 7); PRG8(0xc000, 11); PRG8(0xe000, 0x2d);
	w(0x5100, 1); PRG16(0x8000, 3); PRG16(0xc000, 0x16); w(0x5100, 0); PRG32(0x2c / 4);
	w(0x5100, 3), w(0x5114, 2), w(0x5115, 3), w(0x5116, 7);
	RAM8(0x8000, 2); RAM8(0xa000, 3); RAM8(0xc000, 7); WRITABLE(0x8000, 0);
	/* M5.6 */
	w(0x5102, 2); WRITABLE(0x8000, 0); w(0x5103, 1); WRITABLE(0x8000, 1); WRITABLE(0x6000, 1); WRITABLE(0xe000, 0);
	w(0x5100, 2); RAM8(0x8000, 2); RAM8(0xa000, 3); RAM8(0xc000, 7); w(0x5100, 1); RAM8(0x8000, 2); RAM8(0xa000, 3);
	PRG8(0xe000, 0x2d);
	w(0x5102, 1); WRITABLE(0x6000, 0); w(0x5102, 0xfe); WRITABLE(0x6000, 1); w(0x5103, 2); WRITABLE(0x6000, 0);
	for (unsigned k = 0; k < 5; k++) {
		nes2(5, 0, 256, 128, 0, ram_banks[k][0], 0);
		for (unsigned i = 0; i < 8; i++) {
			w(0x5113, (uint8_t)i), w(0x5114, (uint8_t)i);
			if (ram_banks[k][i + 1] == 9) {
				OPEN(0x6000); OPEN(0x8000);
			} else {
				RAM8(0x6000, ram_banks[k][i + 1]); RAM8(0x8000, ram_banks[k][i + 1]);
			}
		}
	}
	nes2(5, 0, 256, 128, 2, 0x77, 0); CHECK(cart.battery_size == 0x2000 && cart.prg_ram_size == 0x4000, "ETROM");

	/* patterns: M5.7, M5.8 */
	ines(5, 256, 1024, 0);
	for (unsigned i = 0; i < 12; i++)
		w(0x5130, (uint8_t)(i & 1)), w((uint16_t)(0x5120 + i), (uint8_t)(0x21 + i * 3));
	w(0x5130, 3);
	for (unsigned i = 0; i < 8; i++)
		CHR(i, 1, 0x21 + i * 3 + (i & 1) * 256);
	w(0x5101, 2); CHR(0, 2, 0x124 * 2); CHR(2, 2, 0x12a * 2); CHR(6, 2, 0x136 * 2);
	w(0x5101, 1); CHR(0, 4, 0x12a * 4 % 1024); CHR(4, 4, 0x136 * 4 % 1024); w(0x5101, 0);
	CHR(0, 8, 0x136 * 8 % 1024);
	/* set B: M5.9 */
	begin();
	nes.ppu.ctrl = 0x20, nes.ppu.mask = 0x18;
	for (unsigned mode = 0; mode < 4; mode++)
		for (unsigned i = 0; i < 8; i++) {
			unsigned k = mode == 3 ? i & 3 : mode == 2 ? (i & 2) | 1 : 3, unit = 8u >> mode;
			unsigned want = ((0x21 + (8 + k) * 3 + (k & 1) * 256) * unit + (i & (unit - 1))) & 1023;
			uint16_t a = (uint16_t)(i << 10);

			w(0x5101, (uint8_t)mode);
			CHECK((v5(a, LOOK_LOW) | v5(a | 1, LOOK_HIGH) << 8) == (int)(want | OF_CHR),
				"set B, mode %u, %04X", mode, a);
			CHECK(v5(a, LOOK_SPRITE_LOW) == (uint8_t)pattern(i), "sprites have set A");
			CHECK(v5(a, LOOK_2007) == (uint8_t)want, "2007: the set that was written last");
		}
	w(0x5127, 0);
	CHECK(v5(0x1c00, LOOK_2007) == (uint8_t)pattern(7), "2007: set A");
	w(0x5127, 9), w(0x512b, 5), w(0x5127, 9);
	CHECK(v5(0x1c00, LOOK_2007) == (uint8_t)pattern(7) && pattern(7) != pattern(3), "set A again, though the bank is the same as before");
	nes.ppu.ctrl = 0;
	CHECK(v5(0x1c00, LOOK_LOW) == (uint8_t)pattern(7), "8 x 8: set A for all");
	nes.ppu.ctrl = 0x20, nes.ppu.mask = 0;
	CHECK(v5(0x1c00, LOOK_LOW) == (uint8_t)pattern(7), "picture off");
}

static void test_mmc5_names(void)
{
	ines(5, 128, 256, 0);
	w(0x5105, 0x44); VM; w(0x5105, 0x50); HM; w(0x5105, 0); ONE(0); w(0x5105, 0x55); ONE(1);	/* M5.12 */
	w(0x5104, 0), w(0x5105, 0xe4);							/* CIRAM 0, 1, EXRAM, fill */
	w(0x5106, 0x77), w(0x5107, 0xfe);
	begin();
	for (unsigned i = 0; i < 1024; i++)
		nes.board.exram[i] = (uint8_t)(i * 5), nes.vram[i] = (uint8_t)(i * 3),
			nes.vram[1024 + i] = (uint8_t)(i * 7);
	CHECK(v5(0x2005, LOOK_TILE) == 15 && v5(0x2405, LOOK_TILE) == 35 && v5(0x2805, LOOK_TILE) == 25,
		"three tables");
	CHECK(v5(0x2c05, LOOK_TILE) == 0x77 && v5(0x2fbf, LOOK_2007) == 0x77 && v5(0x2fc0, LOOK_ATTR) == 0xaa,
		"fill: M5.13");
	CHECK(nes_vwr[10] && !nes_vwr[11] && v5(0x3805, LOOK_2007) == 25, "EXRAM can be written by 2007");
	w(0x5104, 2); CHECK(v5(0x2805, LOOK_TILE) == 0 && !nes_vwr[10], "EXRAM reads as 0 in mode 2");
	w(0x5104, 3); CHECK(v5(0x2805, LOOK_TILE) == 0, "and in mode 3");

	/* the processor: M5.14 */
	w(0x5c10, 0x99); CHECK(rd(0x5c10) == 0x50, "mode 3: read only, %X", rd(0x5c10));
	w(0x5104, 2), w(0x5c10, 0x98); CHECK(rd(0x5c10) == 0x98, "mode 2");
	w(0x5104, 1), w(0x5c10, 0x97);
	CHECK(rd(0x5c10) == 0xa5 && nes.board.exram[0x10] == 0, "mode 1, outside of the picture");
	w(0x5104, 0); nes.ppu.mask = 0x18;
	begin(), frame_lines(2);
	CHECK(R[M5_IN], "in the picture");
	cart_write(0x5c10, 0x96, clk); CHECK(nes.board.exram[0x10] == 0x96, "mode 0, in the picture");

	/* M5.15: extended attributes */
	w(0x5104, 1), w(0x5105, 0), w(0x5130, 1);
	for (unsigned i = 0; i < 1024; i++)
		nes.board.exram[i] = (uint8_t)(i * 37);
	name_at = 0x2040;
	begin(), frame_lines(2);
	for (unsigned k = 0; k < 34; k++) {
		unsigned x = nes.board.exram[0x40 + (k & 31)], a = (((x & 63) | 64) << 12 | 0x450) & 0x3ffff;

		CHECK(got[k][0] == nes.vram[0x40 + (k & 31)] && got[k][1] == (x >> 6) * 0x55, "tile %u: colour", k);
		CHECK(got[k][2] == cart.chr[a] && got[k][3] == cart.chr[a | 8], "tile %u: pattern", k);
	}
	CHECK(got_sprite[0] == cart_byte(0x1450), "sprites as always");
	w(0x5105, 0xff), frame_lines(2);
	CHECK(got[5][0] == 0x77 && got[5][1] == (nes.board.exram[0x45] >> 6) * 0x55, "fill mode: the colour of EXRAM");
	name_at = 0x2000;
}

static void test_mmc5_split(void)					/* M5.16 - M5.18 */
{
	ines(5, 128, 256, 0);
	w(0x5104, 0), w(0x5105, 0), w(0x5202, 0x23), w(0x5201, 229);
	nes.ppu.mask = 0x18;
	for (unsigned i = 0; i < 1024; i++)
		nes.board.exram[i] = (uint8_t)(i * 37 + (i >> 5)), nes.vram[i] = (uint8_t)(i * 3);
	for (unsigned right = 0; right < 2; right++) {
		w(0x5200, (uint8_t)(0x80 | right << 6 | 10));
		begin(), quiet_lines(3);
		for (unsigned n = 0; n < 40; n++) {		/* the first one is the one before the picture */
			unsigned y = (229 + n - 1) % 240, bad = 0;

			memset(got, 0, sizeof got);
			line(0, 0x1000);
			if (n < 1)
				continue;
			/* of this line: its first two came in the line before */
			for (unsigned k = 2; k < 32; k++) {
				bool in = right ? k >= 10 : k < 10;
				unsigned t = nes.board.exram[y / 8 * 32 + k];
				unsigned c = nes.board.exram[0x3c0 + y / 32 * 8 + k / 4];

				c = c >> ((y / 16 & 1) * 4 + (k / 2 & 1) * 2) & 3;

				if (in)
					bad += got[k][0] != t || got[k][1] >> 6 != c || (got[k][1] & 3) != c ||
						got[k][2] != cart.chr[0x23 * 4096 + 0x450];
				else
					bad += got[k][0] != nes.vram[k] || got[k][2] != cart.chr[0x450];
			}
			CHECK(!bad, "split, line %u, %s: %u tiles are wrong", n - 1, right ? "right" : "left", bad);
		}
	}
	w(0x5104, 2), begin(), frame_lines(2);
	CHECK(got[20][0] == nes.vram[20], "no split in mode 2");
}

static void test_mmc5_lines(void)					/* M5.20 - M5.26 */
{
	int32_t from;

	ines(5, 128, 128, 0);
	nes.ppu.mask = 0x18;
	w(0x5203, 20), w(0x5204, 0x80);
	begin(), quiet_lines(2);
	CHECK(rd(0x5204) == 0, "not in the picture");
	for (unsigned round = 0; round < 2; round++) {
		line(0, 0x1000);					/* the line before the picture */
		CHECK(rd(0x5204) == 0, "not in the picture before its first line");
		from = dots;
		came = NEVER;
		line(0, 0x1000);
		CHECK(rd(0x5204) == 0x40, "in the picture");
		frame_lines(19);
		CHECK(came == NEVER, "too early: %d", came);
		line(0, 0x1000);
		CHECK(came == sees(from + 20 * 341 + 4), "line 20, clock %d, dot %d", came, came * 3 - from - 20 * 341);
		CHECK(rd(0x5204) == 0xc0 && !nes.board.irq && rd(0x5204) == 0x40, "5204 withdraws it");	/* M5.24 */
		came = NEVER;
		w(0x5203, 30), dots = clk * 3, line(0, 0x1000);					/* M5.26 */
		frame_lines(12);
		CHECK(came != NEVER && nes.board.count == 33, "a second one: %d, line %d", came, nes.board.count);
		cart_write(0x5204, 0, clk);							/* M5.23 */
		CHECK(!nes.board.irq && R[M5_PENDING], "off, and it stays pending");
		cart_write(0x5204, 0x80, clk), cart_to(clk + 1);
		CHECK(!nes.board.irq, "not in the clock of the write");
		cart_to(clk + 2);
		CHECK(nes.board.irq, "on again: at once");
		frame_lines(5);
		/* M5.25: the last access of the line is in dots 339 and 340 */
		from = dots;
		while (R[M5_IN] && dots < from + 300)
			dots_to(dots + 1);
		CHECK(clk == ppu_clock_of(from) + 4, "the picture ends after %d clocks, dot %d",
			clk - ppu_clock_of(from), dots - from);
		cart_to(clk + 1);
		CHECK(!nes.board.irq && !R[M5_PENDING], "and with it the interrupt");
		clk += 2, w(0x5203, 20), begin(), quiet_lines(3);
	}
	w(0x5203, 0), begin(), frame_lines(200);
	CHECK(came == NEVER, "line 0 never comes");

	/* the same address three times does not count outside of 2000-2FFF, and the third one alone is not the start */
	ines(5, 128, 128, 0), begin();
	look(0x0450, LOOK_2007), look(0x0450, LOOK_2007), look(0x0450, LOOK_2007), look(0x0450, LOOK_2007);
	CHECK(!R[M5_IN], "patterns");
	look(0x2450, LOOK_2007), look(0x2450, LOOK_2007), look(0x2450, LOOK_2007);
	CHECK(!R[M5_IN], "three");
	look(0x2450, LOOK_IDLE); CHECK(!R[M5_IN], "nobody reads");
	look(0x0450, LOOK_2007); CHECK(R[M5_IN], "the fourth");
}

static void test_mmc5_rest(void)
{
	ines(5, 128, 128, 0);
	for (unsigned i = 0; i < 256; i += 15)
		for (unsigned k = 0; k < 256; k += 17) {
			w(0x5205, (uint8_t)i), w(0x5206, (uint8_t)k);
			CHECK((rd(0x5205) | rd(0x5206) << 8) == (int)(i * k), "%u * %u", i, k);
		}
	CHECK(rd(0x5113) == 0xa5 && rd(0x5800) == 0xa5, "open bus");
	w(0x5003, 0x12);
	CHECK(sound_reg == 3 && sound_value == 0x12 && apu_was_at == clk - 2 && cart_sound(2) == 10, "sound");
	sound_quiet = false; CHECK(!cart_sound_rests(), "sound that does not rest");
	sound_quiet = true; CHECK(cart_sound_rests(), "sound that rests");
	CHECK(rd(0x5015) == (0x15 | 0x40) && apu_was_at == clk, "5015");
	sound_line = 1, cart_to(clk), sound_line = 0;
	CHECK(nes.board.irq, "the interrupt of the converter");
	cart_to(clk), CHECK(!nes.board.irq, "and it goes");
	w(0x5114, 0x83), w(0x5010, 1), listened[0] = 0;						/* S4.5 */
	CHECK(rd(0x8400) == 25 && heard == 25 && listened[0] == 1 && rd(0xc000) == 120 && listened[0] == 1,
		"the converter listens");
	w(0x5114, 2), CHECK(rd(0x8000) == 16 && heard == 16, "to memory, too");
	w(0x5010, 0), rd(0x8000), CHECK(listened[0] == 2, "no more"); PRG8(0xe000, 15);

	w(0x5100, 0), w(0x5101, 1), w(0x5104, 1), w(0x5117, 0x81), w(0x5203, 7), w(0x5204, 0x80), w(0x5200, 0xff),
		w(0x5130, 3);	/* M5.30 */
	cart_reset();
	CHECK(R[M5_PRG_MODE] == 3 && R[M5_CHR_MODE] == 1 && R[M5_EXRAM] == 3 && R[M5_IRQ] == 0 && R[M5_LINE] == 7 &&
		!R[M5_SPLIT] &&
		!R[M5_UPPER], "reset");
	PRG8(0xe000, 15);
}

/* ---------------------------------------------------------------- by chance */

static uint32_t seed;
static uint32_t dice(uint32_t n)
{
	seed = seed * 1103515245 + 12345;
	return (seed >> 8) % n;
}
static bool inside(uintptr_t p, uint32_t size, const void *of, uint32_t its)
{
	return of && p >= (uintptr_t)of && p + size <= (uintptr_t)of + its;
}
static void nothing_beside(void)
{
	const char *bad = NULL;

	for (unsigned i = 0; i < 64; i++) {
		uintptr_t e = i < 32 ? nes_rd[i] : nes_wr[i - 32], p = e + ((i & 31) << 11);

		if (e && !inside(p, 0x800, nes.ram, 0x800) && !inside(p, 0x800, cart.prg_ram, cart.prg_ram_size) &&
				(i >= 32 || !inside(p, 0x800, cart.prg, cart.prg_size)))
			bad = i < 32 ? "nes_rd" : "nes_wr";
	}
	for (unsigned i = 0; i < 32; i++) {
		uintptr_t e = i < 16 ? nes_vrd[i] : nes_vwr[i - 16], p = e + ((i & 15) << 10);

		if (e && !inside(p, 0x400, nes.vram, 0x1000) && !inside(p, 0x400, cart.chr_ram, cart.chr_ram_size) &&
				!inside(p, 0x400, nes.board.exram, 0x400) &&
					(i >= 16 || (!inside(p, 0x400, cart.chr, cart.chr_size) &&
				!inside(p, 0x400, pages, sizeof pages))))
			bad = i < 16 ? "nes_vrd" : "nes_vwr";
	}
	CHECK(!bad, "%s points beside the memory", bad);
}

static const uint16_t all_boards[][4] = {			/* mapper, program, patterns, memory (NES 2.0) */
	{ 0, 32, 8, 7 }, { 1, 256, 128, 7 }, { 1, 512, 0, 9 }, { 1, 256, 0, 0x77 }, { 1, 256, 64, 0x77 },
	{ 1, 256, 0, 0 }, { 155, 256, 0, 7 },
	{ 2, 256, 0, 0 }, { 3, 32, 32, 0 }, { 4, 512, 256, 7 }, { 4, 384, 160, 0 }, { 5, 1024, 512, 10 },
	{ 5, 128, 128, 0x77 },
	{ 5, 128, 0, 5 }, { 5, 160, 128, 0 }, { 7, 256, 0, 0 }, { 9, 128, 128, 0 }, { 10, 256, 128, 7 },
	{ 11, 128, 128, 0 }, { 13, 32, 0, 0 },
	{ 34, 128, 64, 7 }, { 34, 128, 0, 0 }, { 64, 128, 256, 0 }, { 158, 128, 128, 0 }, { 66, 128, 32, 0 },
	{ 69, 256, 256, 9 },
	{ 69, 256, 256, 7 }, { 71, 256, 0, 0 }, { 118, 128, 128, 7 }, { 119, 128, 64, 0 }, { 206, 128, 64, 0 },
	{ 251, 512, 256, 7 } };
enum { BOARDS = sizeof all_boards / sizeof *all_boards };

static uint16_t some_register(void)
{
	if (cart.mapper == 5 && dice(8))
		return (uint16_t)(dice(5) ? 0x5100 + dice(0x30) : dice(4) ? 0x5200 + dice(7) : 0x5000 + dice(0x1000));
	if (cart.mapper == 34 && dice(2))
		return (uint16_t)(0x7ffc + dice(4));
	return (uint16_t)((dice(5) ? 0x8000 + dice(0x8000) : 0x5000 + dice(0x3000)) & (dice(3) ? 0xf001 : 0xffff));
}
/* One thing that can happen.  seldom: cart_to() is not called for each clock */
static void something(bool seldom)
{
	int32_t until;

	switch (dice(6)) {
	case 0:
	case 1: write_at(some_register(), (uint8_t)(dice(4) ? dice(256) : 1u << dice(8)), clk), clk++; break;
	case 2: rd((uint16_t)(0x5000 + dice(0xb000))); break;
	case 3:
		for (unsigned i = dice(20); i--;) {
			if (cart.watch)
				cart_look((uint16_t)(dice(3) ? dice(0x3000) : dice(2) << 12 | (0xfd0 + dice(0x20))),
					dice(LOOK_IDLE + 1), clk * 3);
			clk += (int32_t)dice(4);
		}
		break;
	case 4:
		if (!cart.watch)
			break;
		for (unsigned i = dice(6); i--;) {		/* one address several times, as at the end of a line */
			cart_look(0x2345, LOOK_END, clk * 3), clk += 1;
		}
		break;
	default:
		for (until = clk + (int32_t)dice(dice(20) ? 60 : 3000); clk < until; clk++)
			if (!seldom)
				cart_to(clk);
	}
	nes.ppu.ctrl = (uint8_t)(dice(2) << 5);
	nes.ppu.mask = (uint8_t)(dice(4) ? 0x18 : 0);
	nes.ppu.address = (uint16_t)dice(0x4000);
}

/* the same things once more, in another way: the board must be the same */
static void same_board(const board_t *a, int32_t gone, const char *what, unsigned n)
{
	board_t b = nes.board;

	for (unsigned i = 0; i < 4; i++)
		if (b.when[i] != NEVER)
			b.when[i] += gone;
	if (b.now || gone)
		b.now += gone;
	CHECK(!memcmp(a, &b, sizeof b), "board %u (%s), round %u: the board is another one", cart.mapper, what, n);
}

static void test_chance(void)
{
	for (unsigned b = 0; b < BOARDS; b++) {
		const uint16_t *k = all_boards[b];

		make2(k[0], 0, k[1], k[2], k[3] == 0x77 ? 2 : 0, k[3], 0);
		start();
		for (unsigned round = 0; round < 60; round++) {
			board_t end;
			int32_t clk_end, gone = 0;
			unsigned things = 1 + round * 3;
			static uint8_t memory[0x20000];
			uint32_t first = round * 1000 + b;

			/* each clock */
			power(), seed = first, nes.board.ram_used = round & 1, cart_maps();
			for (unsigned i = 0; i < things; i++)
				something(false), nothing_beside();
			cart_to(clk);
			end = nes.board, clk_end = clk;
			if (nes_more)
				memcpy(memory, nes_more, nes_more_size);

			/* seldom */
			power(), seed = first, nes.board.ram_used = round & 1, cart_maps();
			for (unsigned i = 0; i < things; i++)
				something(true);
			cart_to(clk);
			same_board(&end, 0, "seldom", round);
			CHECK(!nes_more || !memcmp(memory, nes_more, nes_more_size), "its memory is another one");

			/* with pictures that end */
			power(), seed = first, nes.board.ram_used = round & 1, cart_maps();
			for (unsigned i = 0; i < things; i++) {
				something(false);
				if (i % 5 == 4) {
					cart_to(clk);
					gone += clk;
					cart_rebase(clk);
					clk = 0;
				}
			}
			cart_to(clk);
			CHECK(clk + gone == clk_end, "another time");
			if (cart.counts || nes.board.when[0] != NEVER)
				same_board(&end, gone, "rebase", round);

			/* cart_irq_at() */
			if (cart.counts && !cart.watch) {
				int32_t at = cart_irq_at(), until = clk + 70000;

				while (!nes.board.irq && clk < until)
					cart_to(++clk);
				CHECK(nes.board.irq ? at == clk - 1 || at == NEVER : at == NEVER,
					"irq_at says %d, it comes %d", at, clk - 1);
			}
		}
	}
}

/* states that cannot be: nothing may happen beside the memory (the compiler's checks see it) */
static void test_states(void)
{
	for (unsigned b = 0; b < BOARDS; b++) {
		const uint16_t *k = all_boards[b];

		make2(k[0], 0, k[1], k[2], k[3] == 0x77 ? 2 : 0, k[3], 0);
		start();
		seed = b + 77;
		for (unsigned round = 0; round < 60; round++) {
			board_t old = nes.board;
			bool fits;

			for (unsigned i = 0; i < sizeof nes.board; i++)
				if (!dice(round % 3 + 1))
					((uint8_t *)&nes.board)[i] = (uint8_t)dice(256);
			fits = cart_fits(&nes.board);
			for (unsigned i = 0; i < 4; i++)
				if (nes.board.when[i] > NEVER || nes.board.when[i] < -1000000) {
					CHECK(!fits, "a time that cannot be");
					nes.board.when[i] = old.when[i];
				}
			if (k[0] == 9 || k[0] == 10)				/* which of two: cart_latches_are() */
				CHECK(!((nes.board.reg[6] | nes.board.reg[7]) & ~1) || !cart_fits(&nes.board), "a latch that cannot be");
			if (!cart_fits(&nes.board)) {
				nes.board.now = old.now, nes.board.count = old.count, nes.board.latch = old.latch;
				memcpy(nes.board.when, old.when, sizeof old.when);
				if (k[0] == 64 || k[0] == 158)
					nes.board.reg[TENGEN_CLOCKS] = old.reg[TENGEN_CLOCKS];
				if (k[0] == 9 || k[0] == 10)
					nes.board.reg[6] = old.reg[6], nes.board.reg[7] = old.reg[7];
			}
			CHECK(cart_fits(&nes.board), "this fits");
			cart_maps();
			nothing_beside();
			clk = 10;
			for (unsigned i = 0; i < 40; i++)
				something(i & 1), nothing_beside();
			cart_to(clk);
			cart_rebase(clk);
			CHECK(cart_fits(&nes.board), "behind it, too");
		}
	}
}

/* states with which the fast picture chip would go wrong */
static void test_bad_states(void)
{
	board_t good;

	make2(4, 0, 128, 128, 0, 0, 0);
	start();
	good = nes.board;
	CHECK(cart_fits(&good), "MMC3");
	nes.board.latch = -1; CHECK(!cart_fits(&nes.board), "a latch below 0");
	nes.board = good; nes.board.count = 256; CHECK(!cart_fits(&nes.board), "9 bits count");
	nes.board = good; nes.board.when[0] = 5; CHECK(!cart_fits(&nes.board), "A12 went down in the time to come");
	make2(64, 0, 128, 128, 0, 0, 0);
	start();
	good = nes.board;
	CHECK(cart_fits(&good), "Tengen");
	nes.board.reg[TENGEN_CLOCKS] ^= 1; CHECK(!cart_fits(&nes.board), "clocks count, or not?");
	make2(9, 0, 128, 128, 0, 0, 0);
	start();
	good = nes.board;
	CHECK(cart_fits(&good), "MMC2");
	nes.board.reg[6] = 2; CHECK(!cart_fits(&nes.board), "the first latch is 2");
	nes.board = good; nes.board.reg[7] = 2; CHECK(!cart_fits(&nes.board), "the second latch is 2");
}

int main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	test_heads();
	test_batteries();
	test_no_ram();
	test_banks();
	test_simple();
	test_conflicts();
	test_mmc1();
	test_mmc3();
	test_rambo();
	test_mmc2();
	test_fme7();
	test_mmc5_banks();
	test_mmc5_names();
	test_mmc5_split();
	test_mmc5_lines();
	test_mmc5_rest();
	test_chance();
	test_states();
	test_bad_states();
	cart_unload();
	cart_unload();
	printf("cart: %u checks, %u wrong\n", checks, wrong);
	return wrong != 0;
}
