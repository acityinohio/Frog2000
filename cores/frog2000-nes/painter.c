/* SPDX-License-Identifier: MIT
 *
 * painter.c: draws what lines.c has noted.  The inner loops are in painter_mips.S; the same in C is here, for other
 * computers and for the tests.
 *
 * Writing a picture costs 0.34 ms, whatever is in it, so as little as possible is written.  Four things do that:
 *
 * 1. THE WINDOW.  The picture that is shown (nes_shown) is a window in a larger area, and the window moves in it as
 *    most lines of the picture move over the maps: follow().  Then only the columns and rows are drawn that come into
 *    sight.  One line has room for 33 groups of 8 dots, and no dot has to lie in a certain place, so the area needs
 *    more room only above and below; if the window would leave it, it is put to the other end and all is drawn once.  A
 *    group is one line of the data cache.  Lines whose dots begin elsewhere in the group than those of the window
 *    (status lines) are made of the tiles of two columns: paint_mixed().
 * 2. STRIPS.  Up to 8 lines that show the same row of tiles are a strip.  strips[] says what is drawn there: tiles,
 *    colours, banks.  Maps, colours and banks are compared with that, and only groups that are others are drawn:
 *    strip().  Strips belong to lines of the area, and a tile to a column of it, so they stay right when the window
 *    moves.  A run of lines that is what it was in the last picture, and for which nothing else has changed, is not
 *    even looked at: steady().
 * 3. SPRITES are compared first: other_sprites().  In the strips that have a line with another sprite than before, the
 *    background comes back where sprites were, and all sprites are drawn again, from the last one to the first.  Others
 *    stay.
 * 4. THE SAME PICTURE AGAIN.  Two of three pictures of a game are the last one again, but for sprites: same_picture().
 *    Then no strip is looked at, but for those with other sprites: only_sprites().
 *
 * Before all that tidy() makes few runs out of many: a program that touches a register without a change, or that writes
 * into the maps while the picture is off, ends a run that goes on.  A line in several parts becomes one again if it has
 * one colour all over: one_colour().  Lines that are drawn by themselves in every picture are left: those that lines.c
 * has drawn, and the others in several parts: draw_alone().
 *
 * Colours, banks and sets of sprites that are in use have numbers (look_of(), bank_of(), set_of()), so that one
 * comparison says whether they are the same.  If those of banks run out, everything is forgotten and drawn once.
 *
 * Patterns are kept a second time (tiles_of()), with the two bits of each dot side by side: a row is 16 bits, dot 0 in
 * bits 14-15.  Four bits, two dots, are looked up at once.  lines.c says which bytes of patterns in RAM change; the
 * tiles are made anew with the next lines that are drawn, and `epochs' knows which ones changed since a strip was
 * drawn.
 *
 * No source of an emulator was read for it.
 */
#include <stddef.h>
#include <string.h>
#include "lines.h"

#define RARE(x) __builtin_expect(!!(x), 0)
/* FAR: seldom needed; it must not lie between what is always needed (cache of the instructions) */
#define FAR __attribute__((noinline, cold))
#define APART __attribute__((noinline))

enum { GROUPS = 33, PITCH = GROUPS * 8, SPARE = 256, LINES = 240 };
static uint16_t area[(LINES + SPARE) * PITCH] __attribute__((aligned(16)));
const uint16_t *nes_shown = area + SHOWN_FIRST * PITCH;
uint8_t lines_maps_written;
_Static_assert(NES_PITCH == PITCH * 2, "nes.h says another pitch");
_Static_assert(offsetof(nes_t, ppu.oam) % 4 == 0 && offsetof(nes_t, board.exram) % 4 == 0, "they are read as words");

typedef uint32_t __attribute__((may_alias)) word_t;
typedef struct { uint32_t w; } __attribute__((packed, may_alias)) any_t;		/* a word at any address */
typedef uint16_t __attribute__((may_alias)) half_t;

/* ---------------------------------------------------------------- what is remembered */

/* The ring: 64 places, one for each column of two maps side by side.  A group of the screen is at the place of the tile
 * that it shows, so it stays there when the window moves.  A set of places has a bit for each of them: */
typedef uint64_t ring_t;
typedef union { ring_t all; uint32_t half[2]; } half_ring_t;

/* A strip is about lines of an endless picture, of which the area is a part: P.row0 is its line at the top of the
 * screen.  There is one for each of 256 lines, and those that begin 256 lines further share it */
enum { K_TILES, K_CELLS, K_PLAIN };		/* K_PLAIN: one colour, attr[0] */
typedef struct {
	uint32_t picture;		/* when it was looked at last; 0: it is not there any more */
	/* bits 24-31 look, 16-23 banks, 0-15 state of the patterns in RAM.  K_PLAIN: the colour */
	uint32_t how;
	/* SHAPE(), bits 16-19 and 20-23: the rows of the tiles from .. to - 1 are there.  The line to which the strip
	 * belongs shows the first one of them */
	uint32_t shape;
	/* bits 0-5 the row in the maps, bits 6-7 which of the lines that share the strip, bits 8-15 and 16-23 the lines of
	 * the screen of row 0 and behind the last one, bits 24-31 the set of the sprites over it */
	uint32_t place;
	half_ring_t over;		/* groups with sprites over them */
	uint32_t attr[2];		/* ring: the palettes, 2 bits for two tiles */
	uint8_t tiles[64];		/* ring: the tiles as they lie in the maps */
} strip_t;
/* column: the place in the ring of group 0 of the screen, less P.column0 */
#define SHAPE(kind, clip, shift, column) ((kind) << 12 | (clip) << 11 | (shift) << 8 | (column))
#define KIND(s) ((s)->shape >> 12 & 3)
#define CLIP(s) ((s)->shape & 0x800)
#define SHIFT(s) ((s)->shape >> 8 & 7)
#define COLUMN(s) (((s)->shape + P.column0) & 63)
#define TOP(s) ((s)->place >> 8 & 255)
#define BOTTOM(s) ((s)->place >> 16 & 255)
static strip_t strips[256];
/* K_CELLS, in place of tiles and attr: where the tile begins in cart.tiles | palette */
static uint32_t cells_then[256][64];
static uint8_t strip_of[256];			/* the strip of each line of the screen */

enum { LOOKS = 16, BANKS = 32, SETS = 8, EPOCHS = 8, MEMOS = 8 };
typedef struct {			/* colours of the background */
	uint32_t key[4], mask;
	uint32_t serial;		/* its number: 1-255; the place in looks[] is serial % LOOKS */
	uint32_t call;			/* of painter_draw(), in which it was used last */
	uint32_t mixed;			/* pairs[1] to [3] are made */
	uint16_t colours[16];
	uint32_t pairs[4][16][4];	/* [(b - a) & 3][first dot << 2 | second dot][a]: a and b are their palettes */
} look_t;
typedef struct {
	const uint8_t *raw[4], *map[4];	/* as in banks_t */
	uintptr_t tiles[4];		/* less 400 x number: tile t is at tiles[t >> 6] + 16 x t */
} bank_t;
typedef struct {			/* all that sprites need beside OAM */
	uint32_t key[4];
	const uint8_t *chr[8];		/* of those banks that sprites can use */
	const uint8_t *(*pattern)(unsigned);
	uint32_t mode;			/* bits of 2001 and 2000 */
	uint32_t serial, used;
	uint32_t lines[9];		/* to be drawn: a bit for each line of the screen */
	uint16_t colours[16];
	const uint8_t *tiles[8];
} set_t;
typedef struct { uint32_t was, is, made, any, tile[8]; } memo_t;
typedef struct {			/* a run as it was in the last picture, or in this one if it is done */
	uint32_t picture;
	uint32_t since;			/* since this picture it has the same strips, and they went with the window */
	uint32_t key;			/* first line, end, kind */
	uint32_t how;
	uint16_t x, y;			/* where its first line begins in the maps: y has 256 lines for each of them */
	uint32_t set;
} kept_t;
static look_t looks[LOOKS + 1];			/* the last one is that of lines in parts: part_look() */
static bank_t banks[BANKS];
static set_t sets[SETS];
static memo_t memos[MEMOS];
static kept_t kept[256];

static struct {
	uint16_t *line0;		/* group 0 of line 0 of the screen */
	uint32_t shift;			/* dot 0 of the screen is this dot of group 0 */
	uint32_t row0, column0;		/* line 0 and group 0 in the endless picture */
	uint32_t picture;		/* the number of this one */
	uint32_t valid;			/* strips with this picture or a later one are still as they say.  NONE: no strip */
	uint32_t kept_n;		/* runs of the last picture, those that are in kept[] from `runs' on */
	uint32_t spoiled, call;
	uint32_t was, is, other;	/* other_colours(): the last answer */
	bool settled;			/* settle() was there in this picture */
	int dx, dy, groups;		/* how the window moved since the last picture, in dots, lines and groups */
	uint32_t compare_until;		/* in the pictures up to this one the maps have to be compared */
	bool compare;
	uint32_t runs;			/* of this picture that are done: kept[] */
	uint32_t next_line;
	uint32_t looks_n, sets_n;	/* the last number that was given: next_number() */
	uint32_t banks_n, memos_n;	/* how many were made */
	uint32_t set;			/* the last one that was used */
	uint32_t listed, list_of;		/* find_sprites(): how many, and with which call of painter_draw() */
	uint32_t tall_until, mixed_until;	/* pictures: there may be sprites of 16 lines, of more than one set */
	uint8_t dotted[4];		/* lines in parts that were not of one colour: nobody asks for some pictures */
	uint32_t epoch;
	uint32_t changed_from, changed_to;	/* words of changed[] */
	uint32_t redo[9];		/* lines whose sprites have changed since they were drawn */
	uint32_t oam[64];
} P;
/* tiles in RAM that have to be made.  The head of a file can ask for 2 x 2 MiB: read_head() in cart.c */
static uint32_t changed[0x400000 / 16 / 32];
/* tiles that changed with the last epochs, those 8 KiB from each other share a bit */
static uint32_t epochs[EPOCHS][16];

/* What the last picture was made of, if it was drawn in one go and may come again: same_picture().  Only its strips
 * count: lines that are drawn by themselves are drawn again in any case.  Of banks and colours the numbers in a run say
 * nothing */
typedef struct {
	run_t run;
	const look_t *look;			/* NULL: no background, */
	uint32_t rgb;				/* but this colour of the screen */
	const bank_t *bank;
	const set_t *set;			/* NULL: no sprites */
} last_t;
static last_t last[12];
static uint32_t last_n;				/* 0: it was another kind of picture */

/* What the inner loops have to do */
typedef struct {
	half_ring_t groups;		/* these are drawn */
	uintptr_t to[2];		/* where the first row of place 0 and of place 32 would be */
	const strip_t *strip;		/* tiles and attr */
	const uint32_t *cells;		/* ring, in place of them; or NULL */
	const uintptr_t *banks;		/* bank_t.tiles; of cells: cart.tiles */
	const uint32_t (*pairs)[16][4];
	uint32_t from, rows;
	uint32_t shift;			/* the first dots of a group belong to the tile before */
	uint32_t colour;		/* K_PLAIN, twice */
	uintptr_t uses;			/* uses_at() of a tile at address a is here + a / 16 */
} job_t;
static job_t job;

static void all_sprites(void);

#define NONE 0xffffffffu
static void forget(void) { P.valid = NONE; P.spoiled = P.picture; }

static APART bool same(const void *a, const void *b, unsigned words)
{
	const word_t *p = a, *q = b;

	do
		if (*p++ != *q++)
			return false;
	while (--words);
	return true;
}

/* bits for lines of the screen: up to 16 from `line' on */
static inline void lines_set(uint32_t *to, unsigned line, uint32_t rows)
{
	((any_t *)((uint8_t *)to + (line >> 3)))->w |= rows << (line & 7);
}
static inline uint32_t lines_get(const uint32_t *from, unsigned line)
{
	return ((const any_t *)((const uint8_t *)from + (line >> 3)))->w >> (line & 7);
}

/* ---------------------------------------------------------------- tiles */

static inline uint32_t tile_of(const uint8_t *p)	/* where in cart.tiles */
{
	uintptr_t at = (uintptr_t)(p - cart.chr_ram);		/* all of it: on other computers both can lie far apart */

	return at < cart.chr_ram_size ? cart.chr_size + (uint32_t)at : (uint32_t)(p - cart.chr);
}
const uint8_t *tiles_of(const uint8_t *p) { return cart.tiles + tile_of(p); }
/* What is known of a tile; these bytes lie behind all tiles.  Bits 1-3: it has dots of the colours 1-3; bit 4: all rows
 * are the same */
static inline uint8_t *uses_at(uint32_t tile) { return cart.tiles + cart.chr_size + cart.chr_ram_size + (tile >> 4); }
static void make_tile(const uint8_t *from, uint32_t tile)
{
	uint8_t *to = cart.tiles + tile;
	uint32_t one = 0, two = 0, three = 0, others = 0;

	for (unsigned r = 0; r < 8; r += 2) {
		uint32_t x = from[r] | (uint32_t)from[r + 8] << 8, t;

		x |= (uint32_t)from[r + 1] << 16 | (uint32_t)from[r + 9] << 24;
		t = (x ^ x >> 4) & 0x00f000f0;
		x ^= t ^ t << 4;
		t = (x ^ x >> 2) & 0x0c0c0c0c;
		x ^= t ^ t << 2;
		t = (x ^ x >> 1) & 0x22222222;
		x ^= t ^ t << 1;
		*(word_t *)(to + 2 * r) = x;
		others |= x ^ *(const half_t *)to * 0x10001u;
		t = x >> 1 & 0x55555555;
		x &= 0x55555555;
		one |= x & ~t;
		two |= t & ~x;
		three |= x & t;
	}
	*uses_at(tile) = (uint8_t)((one ? 2 : 0) | (two ? 4 : 0) | (three ? 8 : 0) | (others ? 0 : 16));
}
void tiles_changed(const uint8_t *p)
{
	uint32_t tile = (uint32_t)(p - cart.chr_ram) >> 4, word = tile >> 5;

	changed[word] |= 1u << (tile & 31);
	if (word < P.changed_from)
		P.changed_from = word;
	if (word > P.changed_to)
		P.changed_to = word;
}

void painter_loaded(void)
{
	if (!cart.tiles_made)
		for (uint32_t i = 0; i < cart.chr_size; i += 16)
			make_tile(cart.chr + i, i);
	cart.tiles_made = 1;
	job.uses = (uintptr_t)uses_at(0) - ((uintptr_t)cart.tiles >> 4);
	for (uint32_t i = 0; i < cart.chr_ram_size; i += 16)
		make_tile(cart.chr_ram + i, cart.chr_size + i);
	if (P.changed_from <= P.changed_to)
		memset(changed + P.changed_from, 0, (P.changed_to - P.changed_from + 1) * 4);
	P.changed_from = ~0u;
	P.changed_to = 0;
	if (!P.line0)
		P.line0 = area + SPARE / 2 * PITCH;
	forget();
	last_n = 0;
	P.next_line = 255;
	P.looks_n = P.banks_n = P.set = P.sets_n = 0;
	memset(P.dotted, 0, sizeof(P.dotted));
	memset(kept, 0, sizeof(kept));
	memset(looks, 0, sizeof(looks));
	memset(memos, 0, sizeof(memos));
	memset(sets, 0, sizeof(sets));
}

/* ---------------------------------------------------------------- colours, banks: each that is in use has a number */

static inline uint16_t rgb_of(unsigned c, unsigned mask)
{
	return nes_rgb[(c & (mask & 1 ? 0x30 : 0x3f)) | (mask & 0xe0) << 1];
}

static FAR void make_look(look_t *l, const uint32_t *key, uint32_t mask, uint32_t serial)
{
	memcpy(l->key, key, 16);
	l->mask = mask;
	l->serial = serial;
	l->mixed = 0;
	for (unsigned i = 0; i < 16; i++)
		l->colours[i] = rgb_of(((const uint8_t *)key)[i & 3 ? i : 0], mask);
	for (unsigned i = 0; i < 16; i++)
		for (unsigned p = 0; p < 4; p++)
			l->pairs[0][i][p] = l->colours[p << 2 | i >> 2] | (uint32_t)l->colours[p << 2 | (i & 3)] << 16;
}
/* Numbers of looks and sets: 1-255, and then they begin again.  Nothing that was drawn with the same number long ago is
 * taken for the new one: each run asks for its number in each picture and gets one new number at most, and there are
 * fewer than 255 runs from a run to the same one in the next picture */
static inline uint32_t next_number(uint32_t n) { return n % 255 + 1; }
static FAR look_t *other_look(const uint32_t *key, uint32_t mask)
{
	look_t *l;

	for (l = looks; l < looks + LOOKS; l++)
		if (l->serial && l->mask == mask && same(l->key, key, 4))
			return l;
	P.looks_n = next_number(P.looks_n);
	l = &looks[P.looks_n % LOOKS];
	if (l->call == P.call)				/* sprites that are not drawn yet need it */
		all_sprites();
	make_look(l, key, mask, P.looks_n);
	P.was = 0;
	return l;
}
static look_t *look_of(const run_t *r, uint32_t hint)		/* hint: this could be it */
{
	const uint32_t *key = (const uint32_t *)(const void *)lines_colours[r->colours].pal;
	uint32_t mask = r->mask & 0xe1;
	look_t *l = &looks[hint % LOOKS];

	if (RARE(!l->serial || l->mask != mask || !same(l->key, key, 4)))
		l = other_look(key, mask);
	l->call = P.call;
	return l;
}
/* For lines in parts: nothing that a strip uses may go away for them, so there is one look more */
static APART const look_t *part_look(const run_t *r)
{
	const uint32_t *key = (const uint32_t *)(const void *)lines_colours[r->colours].pal;
	uint32_t mask = r->mask & 0xe1;
	look_t *l = looks;

	for (; l <= looks + LOOKS; l++)
		if (l->serial && l->mask == mask && same(l->key, key, 4))
			return l;
	l = looks + LOOKS;
	make_look(l, key, mask, 1);
	return l;
}
static FAR void mix(look_t *l)				/* pairs whose dots have palettes a and a + d */
{
	for (unsigned d = 1; d < 4; d++)
		for (unsigned i = 0; i < 16; i++)
			for (unsigned p = 0; p < 4; p++)
				l->pairs[d][i][p] = (l->pairs[0][i][p] & 0xffff) | (l->pairs[0][i][(p + d) & 3] & 0xffff0000);
	l->mixed = 1;
}
/* Which colours of look number `was' are not those of l?  Bit 0: the one behind everything, and then all are others */
static uint32_t other_colours(uint32_t was, const look_t *l)
{
	const look_t *o = &looks[was % LOOKS];

	if (P.was == was && P.is == l->serial)
		return P.other;				/* all strips of a run ask the same */
	P.was = was;
	P.is = l->serial;
	P.other = 0;
	if (!was || o->serial != was || o->mask != l->mask || (o->key[0] ^ l->key[0]) & 0xff)
		P.other = 1;
	for (unsigned i = 0; i < 16; i++)
		if (i & 3 && ((const uint8_t *)o->key)[i] != ((const uint8_t *)l->key)[i])
			P.other |= 1u << i;
	return P.other;
}

static FAR unsigned other_bank(const uint8_t *const *raw, const uint8_t *const *map)
{
	bank_t *b;
	unsigned n;

	for (n = 0; n < P.banks_n; n++)
		if (same(banks[n].raw, raw, sizeof(b->raw) / 4) && same(banks[n].map, map, sizeof(b->map) / 4))
			return n;
	if (P.banks_n == BANKS) {
		all_sprites();
		P.banks_n = 0;
		memset(memos, 0, sizeof(memos));
		forget();
	}
	b = &banks[P.banks_n++];
	for (unsigned i = 0; i < 4; i++) {
		b->raw[i] = raw[i];
		b->map[i] = map[i];
		b->tiles[i] = (uintptr_t)tiles_of(raw[i]) - 0x400 * i;
	}
	return P.banks_n - 1;
}
static unsigned bank_of(const run_t *r, unsigned hint)
{
	const uint8_t *const *raw = &lines_banks[r->banks].chr[r->ctrl >> 2 & 4];
	const uint8_t *const *map = lines_banks[r->banks].map;
	const bank_t *b = &banks[hint % BANKS];

	if (RARE(hint >= P.banks_n || !same(b->raw, raw, sizeof(b->raw) / 4) || !same(b->map, map, sizeof(b->map) / 4)))
		return other_bank(raw, map);
	return hint;
}

/* Which tiles of the banks `is' do not look as those of `was' did at that time? */
static FAR const memo_t *other_tiles(uint32_t was, uint32_t is)
{
	const bank_t *o = &banks[was >> 16], *n = &banks[is >> 16];
	uint32_t age = (P.epoch - was) & 0xffff;
	memo_t *m;

	for (unsigned i = 0; i < MEMOS; i++)
		if (memos[i].was == was && memos[i].is == is && memos[i].made)
			return &memos[i];
	m = &memos[P.memos_n++ % MEMOS];
	m->was = was;
	m->is = is;
	m->made = 1;
	m->any = 0;
	memset(m->tile, 0, sizeof(m->tile));
	for (unsigned i = 0; i < 4; i++) {
		uintptr_t ram = (uintptr_t)(n->raw[i] - cart.chr_ram);
		uint32_t *to = &m->tile[2 * i];
		bool in_ram = cart.chr_ram && ram < cart.chr_ram_size;

		if (o->raw[i] != n->raw[i]) {
			bool was_ram = cart.chr_ram && (uintptr_t)(o->raw[i] - cart.chr_ram) < cart.chr_ram_size;

			for (unsigned t = 0; t < 64; t++)
				if (in_ram || was_ram || memcmp(o->raw[i] + 16 * t, n->raw[i] + 16 * t, 16))
					to[t >> 5] |= 1u << (t & 31);
		} else if (in_ram && age) {
			if (age > EPOCHS)
				to[0] = to[1] = ~0u;
			for (uint32_t e = 0; e < age && e < EPOCHS; e++) {
				to[0] |= epochs[(P.epoch - e) % EPOCHS][ram >> 9 & 15];
				to[1] |= epochs[(P.epoch - e) % EPOCHS][(ram >> 9 & 15) + 1];
			}
		}
		m->any |= to[0] | to[1];
	}
	return m;
}

/* ---------------------------------------------------------------- the inner loops */

static const half_t *tile_at(const job_t *j, unsigned place, unsigned *palette)
{
	unsigned t = j->cells ? j->cells[place] : j->strip->tiles[place];

	if (j->cells) {
		*palette = t & 3;
		return (const half_t *)((const uint8_t *)j->banks + (t & ~15u));
	}
	*palette = j->strip->attr[place >> 5] >> (place & 30) & 3;
	return (const half_t *)(j->banks[t >> 6] + 16 * t);
}
static inline uint32_t turned(uint32_t w)	/* a row of a tile, right to left */
{
	w = (w >> 8 | w << 8) & 0xffff;
	w = (w >> 4 & 0x0f0f) | (w & 0x0f0f) << 4;
	return (w >> 2 & 0x3333) | (w & 0x3333) << 2;
}
static inline uint32_t there(uint32_t w)	/* dots that are not 0 */
{
	w = (w | w >> 1) & 0x55555555;
	return w | w << 1;
}
#ifdef PAINTER_ASM		/* painter_mips.S */
void paint_mixed(const job_t *j);
void paint_groups(const job_t *j);
void fill_groups(const job_t *j);
void paint_sprite(uint16_t *to, const half_t *tile, const uint16_t *colours, uint32_t rows, uint32_t keep,
	uint32_t way);
_Static_assert(offsetof(job_t, groups) == 0 && offsetof(job_t, to) == 8 && offsetof(job_t, strip) == 16 &&
	offsetof(job_t, cells) == 20 && offsetof(job_t, banks) == 24 && offsetof(job_t, pairs) == 28 &&
	offsetof(job_t, from) == 32 && offsetof(job_t, rows) == 36 && offsetof(job_t, shift) == 40 &&
	offsetof(job_t, colour) == 44 && offsetof(job_t, uses) == 48 && offsetof(strip_t, attr) == 24 &&
	offsetof(strip_t, tiles) == 32, "painter_mips.S knows these places");
#else
static void paint_mixed(const job_t *j)
{
	for (unsigned h = 0; h < 2; h++)
		for (uint32_t m = j->groups.half[h]; m; m &= m - 1) {
			unsigned i = (unsigned)__builtin_ctz(m), b, a, k = j->shift;
			word_t *to = (word_t *)(j->to[h] + 16 * i);
			const half_t *tb = tile_at(j, 32 * h + i, &b), *ta = k ? tile_at(j, (32 * h + i - 1) & 63, &a) : tb;

			for (unsigned r = j->from; r < j->from + j->rows; r++, to += PITCH / 2) {
				uint32_t w = k ? (uint32_t)ta[r] << (16 - 2 * k) | tb[r] >> 2 * k : tb[r];

				for (unsigned p = 0; p < 4; p++) {
					unsigned x = k > 2 * p ? a : b, y = k > 2 * p + 1 ? a : b;

					to[p] = j->pairs[(y - x) & 3][w >> (12 - 4 * p) & 15][x];
				}
			}
		}
}
static void paint_groups(const job_t *j) { paint_mixed(j); }
static void fill_groups(const job_t *j)
{
	for (unsigned h = 0; h < 2; h++)
		for (uint32_t m = j->groups.half[h]; m; m &= m - 1) {
			word_t *to = (word_t *)(j->to[h] + 16 * (unsigned)__builtin_ctz(m));

			for (unsigned r = 0; r < j->rows; r++, to += PITCH / 2)
				to[0] = to[1] = to[2] = to[3] = j->colour;
		}
}

/* Eight rows of a sprite.  rows: bits 0-7, which are drawn; keep: the dots of the tile that may be seen, two bits each,
 * the left one highest; way: bits 6 and 7 of its attributes: it is turned right to left, upside down */
static void paint_sprite(uint16_t *to, const half_t *tile, const uint16_t *colours, uint32_t rows, uint32_t keep,
	uint32_t way)
{
	for (unsigned r = 0; r < 8; r++, to += PITCH) {
		uint32_t w = tile[way & 0x80 ? 7 - r : r] & keep;

		if (!(rows >> r & 1))
			continue;
		if (way & 0x40)
			w = turned(w);
		for (unsigned x = 0; x < 8; x++)
			if (w >> (14 - 2 * x) & 3)
				to[x] = colours[w >> (14 - 2 * x) & 3];
	}
}

#endif

/* ---------------------------------------------------------------- a strip */

static struct {				/* the run that is under way */
	const banks_t *map;
	const look_t *look;
	const cell_t *cells;
	uint32_t how, valid, set;
	ring_t groups;			/* the 33 that are to be seen */
	ring_t news;			/* those that were not in the last picture */
	ring_t edge;			/* those behind the first 8 dots, if these do not show the background */
	unsigned kind, clip, shift, shape, column;
	unsigned first, tiles;		/* places in the maps of the tiles that are to be seen: the first one, how many */
	unsigned new_first, new_tiles;	/* of the news.  None: 0 */
	unsigned wait;			/* cells: the first place is the one before the first cell; it is not seen */
	bool always;			/* nobody knows whether its sprites are the same */
} R;

/* colours of 32 tiles out of a map: 2 bits for two tiles */
static inline uint32_t packed(const uint8_t *p, unsigned s)
{
	uint32_t a = ((const word_t *)p)[0] >> s & 0x0f0f0f0f, b = ((const word_t *)p)[1] >> s & 0x0f0f0f0f;

	a = (a | a >> 4) & 0x00ff00ff;
	b = (b | b >> 4) & 0x00ff00ff;
	return ((a | a >> 8) & 0xffff) | (b | b >> 8) << 16;
}
/* The tiles at n places from `first' on, and their colours, as they are in the maps now.  The answer: those that are
 * others. row: bits 0-4 row of the map, bit 5 the lower one */
static APART ring_t compare(strip_t *s, unsigned row, unsigned first, unsigned n)
{
	half_ring_t d = { 0 };
	const uint8_t *const *two = R.map->map + (row >> 4 & 2);
	unsigned a = first >> 2, b = (first + n - 1) >> 2;

	row &= 31;
	for (unsigned k = a; k <= b; k++) {
		const word_t *from = (const word_t *)(two[k >> 3 & 1] + row * 32) + (k & 7);
		word_t *to = (word_t *)s->tiles + (k & 15);
		uint32_t x = *from ^ *to;

		if (x) {
			uint32_t m = (x & 255 ? 1 : 0) | (x & 0xff00 ? 2 : 0) | (x & 0xff0000 ? 4 : 0) | (x >> 24 ? 8 : 0);

			*to = *from;
			d.half[k >> 3 & 1] |= m << (k & 7) * 4;
		}
	}
	for (unsigned h = a >> 3; h <= b >> 3; h++) {
		uint32_t v = packed(two[h & 1] + 0x3c0 + (row >> 2) * 8, (row & 2) << 1), x = v ^ s->attr[h & 1];

		if (x) {
			s->attr[h & 1] = v;
			x = (x | x >> 1) & 0x55555555;
			d.half[h & 1] |= x | x << 1;
		}
	}
	return d.all;
}
static APART ring_t compare_cells(uint32_t *then)
{
	half_ring_t d = { 0 };
	const cell_t *c = R.cells;
	unsigned place = R.first, wait = R.wait;

	for (unsigned n = R.tiles; n; n--, place = (place + 1) & 63) {
		uint32_t v = tile_of(c->pattern) | c->colours;

		if (then[place] != v) {
			then[place] = v;
			d.half[place >> 5] |= 1u << (place & 31);
		}
		c += !wait;
		wait = 0;
	}
	return d.all;
}

/* Other colours, banks or patterns in RAM than when the strip was drawn: which tiles look different now?  Only those
 * that are to be seen count.  Of other colours a tile knows nothing if it has no dot of them */
static APART ring_t how_changed(const strip_t *s)
{
	half_ring_t d = { 0 };
	uint32_t was = s->how, other = (was ^ R.how) >> 24 ? other_colours(was >> 24, R.look) : 0;
	uintptr_t uses[4];				/* of tile t: uses[t >> 6] + t */
	unsigned i = R.first & 62;

	if (R.kind == K_PLAIN || other & 1 || (R.kind == K_CELLS && (was ^ R.how) & 0xffff && cart.chr_ram))
		return ~(ring_t)0;
	if (R.kind == K_CELLS) {
		i = R.first;				/* at other places there may be tiles of another game */
		for (unsigned n = R.tiles; n; n--, i = (i + 1) & 63) {
			uint32_t t = cells_then[s - strips][i];

			if (*uses_at(t) & other >> 4 * (t & 3))
				d.half[i >> 5] |= 1u << (i & 31);
		}
		return d.all;
	}
	if (other) {
		for (unsigned k = 0; k < 4; k++)
			uses[k] = job.uses + (banks[R.how >> 16 & 255].tiles[k] >> 4);
		for (unsigned n = R.tiles / 2 + 1; n; n--, i = (i + 2) & 62) {	/* two tiles have the same palette */
			unsigned a = s->tiles[i], b = s->tiles[i + 1];
			uint32_t mine = other >> 4 * (s->attr[i >> 5] >> (i & 31) & 3);

			a = *(const uint8_t *)(uses[a >> 6] + a) & mine ? 1 : 0;
			if (*(const uint8_t *)(uses[b >> 6] + b) & mine)
				a += 2;
			d.half[i >> 5] |= a << (i & 31);
		}
	}
	if ((was ^ R.how) & 0xffffff) {
		const memo_t *m = other_tiles(was & 0xffffff, R.how & 0xffffff);

		i = R.first;
		for (unsigned n = m->any ? R.tiles : 0; n; n--, i = (i + 1) & 63) {
			unsigned t = s->tiles[i];

			d.half[i >> 5] |= (m->tile[t >> 5] >> (t & 31) & 1) << (i & 31);
		}
	}
	return d.all;
}

/* the first 8 dots, which do not show the background */
static APART void fill8(uint16_t *to, uint32_t two, unsigned rows)
{
	unsigned odd = (uintptr_t)to >> 1 & 1;

	for (; rows; rows--, to += PITCH) {
		word_t *w = (word_t *)(to + odd);

		to[0] = (uint16_t)two;
		w[0] = w[1] = w[2] = two;
		*(any_t *)(to + 6) = (any_t){ two };
	}
}

static APART ring_t places(unsigned from, unsigned n)			/* n of them, 0 to 33 */
{
	unsigned h = from >> 5 & 1, k = from & 31;
	uint32_t m = n > 31 ? ~0u : (1u << n) - 1;
	half_ring_t g;

	g.half[h] = m << k;
	g.half[h ^ 1] = n == 33 ? (2u << k) - 1 : k ? m >> (32 - k) : 0;
	return g.all;
}

/* the strip of a line of the endless picture.  Those that follow each other on the screen lie together in memory */
static inline strip_t *strip_at(unsigned line) { return &strips[(line & 7) << 5 | (line >> 3 & 31)]; }

/* These groups of a strip, as it says itself */
static APART void paint(const strip_t *s, ring_t groups)
{
	unsigned column = COLUMN(s), from = s->shape >> 16 & 15;
	const look_t *l = &looks[(s->how >> 24) % LOOKS];
	uint16_t *to = P.line0 + (TOP(s) + from) * PITCH;
	uintptr_t at = (uintptr_t)to - 16 * column;

	job.groups.all = groups;
	job.to[0] = column < 32 ? at : at + 16 * 64;
	job.to[1] = at + 16 * 32;
	job.strip = s;
	job.from = from;
	job.rows = (s->shape >> 20 & 15) - from;
	job.shift = SHIFT(s);
	job.pairs = l->pairs;
	job.cells = NULL;
	if (RARE(KIND(s) == K_PLAIN)) {
		job.colour = s->how * 0x10001u;
		fill_groups(&job);
		return;
	}
	job.banks = banks[s->how >> 16 & 255].tiles;
	if (RARE(KIND(s) == K_CELLS)) {
		job.banks = (const uintptr_t *)cart.tiles;
		job.cells = cells_then[s - strips];
	}
	if (RARE(job.shift))
		paint_mixed(&job);
	else
		paint_groups(&job);
	if (RARE(CLIP(s)) && groups & places(column, 2))
		fill8(to + P.shift, l->pairs[0][0][0], job.rows);
}

/* All sprites over a strip, or a part of it that is to be seen, have to be drawn again: the answer are the groups where
 * the background has to come back before */
static inline ring_t bare(strip_t *s, unsigned line, unsigned n, uint32_t set)
{
	ring_t g = s->over.all;

	s->over.all = 0;
	if (set) {
		set_t *sprites = &sets[set % SETS];

		lines_set(sprites->lines, line, (1u << n) - 1);
		sprites->used = 1;
	}
	return g;
}

/* the lines line to line + n - 1 show the rows from y on of tiles.  row: as in compare() */
static void strip(unsigned line, unsigned n, unsigned y, unsigned row)
{
	unsigned top = line - y, end = y + n, at, place;
	uint32_t shape;
	ring_t d = 0, g;
	bool fresh;
	strip_t *s;

	if (RARE(line == SHOWN_FIRST))
		y = 0;					/* what is above and below of the screen is nobody's */
	if (RARE(line + n == SHOWN_END))
		end = 8;
	at = P.row0 + top + y;
	place = (at >> 2 & 0xc0) | row;
	s = strip_at(at);

	shape = R.shape | y << 16 | end << 20;
	fresh = s->picture < R.valid || (s->shape ^ shape) & 0xfffff || (s->shape >> 20 & 15) < end ||
		(s->place ^ place) & 0xc0;
	g = R.news;
	if (RARE(fresh)) {
		g = R.groups;
		s->over.all = 0;
	}
	if (!RARE(R.kind != K_TILES)) {
		if (fresh || P.compare || (s->place ^ place) & 0x3f || (s->how ^ R.how) & 0xff0000)
			d = compare(s, row, R.first, R.tiles);
		else if (R.new_tiles)
			d = compare(s, row, R.new_first, R.new_tiles);
	} else if (R.kind == K_CELLS) {
		d = compare_cells(cells_then[s - strips]);
	}
	if (RARE(s->how != R.how)) {
		if (!fresh)
			d |= how_changed(s);
		s->how = R.how;
	}
	if (RARE(R.shift))
		d |= d << 1 | d >> 63;			/* a tile has dots in the next group, too */
	g |= d & R.groups;
	if (RARE(R.clip)) {
		if (RARE(P.dx < 0))		/* what was behind the edge in the last picture comes into sight */
			g |= places(R.column + (unsigned)((int)P.shift - P.dx) / 8, 2) & R.groups;
		if (P.dx || g & R.edge)
			g |= R.edge;
	}
	if (fresh || s->place >> 24 != R.set || R.always || g & s->over.all || lines_get(P.redo, line) & ((1u << n) - 1))
		g |= bare(s, line, n, R.set) & R.groups;
	s->picture = P.picture;
	s->shape = shape;
	s->place = place | top << 8 | (line + n) << 16 | R.set << 24;
	if (!RARE(n != 8))
		((any_t *)(strip_of + line))->w = ((any_t *)(strip_of + line + 4))->w =
			(uint32_t)(s - strips) * 0x01010101u;
	else
		memset(strip_of + line, (int)(s - strips), n);
	if (g)
		paint(s, g);
}

/* ---------------------------------------------------------------- lines for which there is no short way */

static inline bool alone(const run_t *r) { return r->kind == RUN_DRAWN || r->from | r->to; }

/* The line under way: dot 0 of the screen is dots[fine].  rows: two bits for each dot as in the patterns, 0 where
 * nothing is; taken: 3 for each dot that no sprite can change any more */
static uint16_t dots[34 * 8] __attribute__((aligned(4)));
static uint16_t rows[35], taken[35];

/* The background, tiles k to end - 1 */
static APART void part_tiles(const run_t *r, unsigned k, unsigned end, const look_t *l)
{
	const banks_t *b = &lines_banks[r->banks];
	unsigned y = r->v >> 5 & 31, row = r->v >> 12;

	for (; k < end; k++) {
		word_t *to = (word_t *)(dots + 8 * k);
		unsigned p = 0, w = 0;

		if (!(r->mask & 8)) {
			;
		} else if (r->kind == RUN_CELLS) {
			w = ((const half_t *)tiles_of(r->cells[k].pattern))[row];
			p = r->cells[k].colours;
		} else {
			unsigned v = (r->v & 31) + k, t;
			const uint8_t *map = b->map[(r->v >> 10 & 3) ^ (v >> 5 & 1)];

			v &= 31;
			t = map[y << 5 | v];
			w = ((const half_t *)tiles_of(b->chr[(r->ctrl >> 2 & 4) | t >> 6] + (t & 63) * 16))[row];
			p = map[0x3c0 | (y & 0x1c) << 1 | v >> 2] >> ((y & 2) << 1 | (v & 2)) & 3;
		}
		rows[k] = (uint16_t)w;
		to[0] = l->pairs[0][w >> 12][p];
		to[1] = l->pairs[0][w >> 8 & 15][p];
		to[2] = l->pairs[0][w >> 4 & 15][p];
		to[3] = l->pairs[0][w & 15][p];
	}
}
/* The sprites, from the first one on: a dot that one of them has is no other one's, also where the background hides
 * it */
static APART void part_sprites(const run_t *r)
{
	const uint8_t *pal = lines_colours[r->colours].pal + 16;
	unsigned tall = r->sprite_ctrl & 0x20 ? 16 : 8, n = 0;

	for (unsigned s = 0; s < 64; s++) {
		const uint8_t *o = nes.ppu.oam + 4 * s, *t;
		unsigned up = r->first - 1u - o[0], tile = o[1], table = r->sprite_ctrl >> 1 & 4;
		unsigned x = o[3] + r->fine, k = x >> 3;
		uint32_t w, now;

		if (up >= tall)
			continue;
		if (++n > 8)
			return;
		if (o[2] & 0x80)
			up = tall - 1 - up;
		if (tall == 16) {
			table = tile << 2 & 4;
			tile = (tile & 0xfe) | up >> 3;
		}
		if (r->sprite_pattern)
			t = r->sprite_pattern(s) + (up & 8) * 2;
		else
			t = lines_banks[r->sprite_banks].chr[table | tile >> 6] + (tile & 63) * 16;
		w = ((const half_t *)tiles_of(t))[up & 7];
		if (o[2] & 0x40)
			w = turned(w);
		w <<= 16 - 2 * (x & 7);					/* two tiles of the background are behind it */
		now = there(w) & ~((uint32_t)taken[k] << 16 | taken[k + 1]);
		taken[k] |= now >> 16;
		taken[k + 1] |= now & 0xffff;
		if (o[2] & 0x20)
			now &= ~there((uint32_t)rows[k] << 16 | rows[k + 1]);
		for (; now; now &= now - 1, now &= now - 1) {
			unsigned at = (unsigned)__builtin_ctz(now);

			dots[8 * k + 15 - at / 2] = rgb_of(pal[(o[2] & 3) * 4 + (w >> at & 3)], r->mask);
		}
	}
}
static void draw_part(const run_t *r, uint16_t *to)		/* to: dot 0 of the line */
{
	unsigned from = r->from, end = 256u - r->to, fine = r->fine;
	unsigned first = (from + fine) >> 3, last = (end - 1 + fine) >> 3;	/* tiles */
	const look_t *l = part_look(r);

	part_tiles(r, first, last + 1, l);
	if (!(r->mask & 2)) {				/* no background in the first 8 dots */
		for (unsigned x = 0; x < 8; x++)
			dots[fine + x] = l->colours[0];
		rows[0] = 0;
		rows[1] &= 0xffff >> 2 * fine;
	}
	if (!(r->mask & 4) && from < 8)			/* and no sprites */
		first = (8 + fine) >> 3, from = 8;
	if (r->sprites && r->mask & 0x10 && from < end) {
		memset(taken, 0xff, sizeof(taken));
		for (unsigned k = first; k <= last; k++)
			taken[k] = 0;
		taken[first] = (uint16_t)~(0xffff >> 2 * ((from + fine) & 7));
		taken[last] |= 0x3fff >> 2 * ((end - 1 + fine) & 7);
		part_sprites(r);
	}
	from = r->from;
	memcpy(to + from, dots + fine + from, 2 * (end - from));
}
/* Lines that are no strips: lines.c has drawn them, or they have several parts */
static APART void draw_alone(const run_t *r)
{
	unsigned line = r->first, from = r->from, n = 256u - r->to - from;
	uint16_t *to = P.line0 + line * PITCH + P.shift;

	if (r->kind == RUN_DRAWN) {
		do
			memcpy(to + from, nes_picture[line] + from, 2 * n);
		while (to += PITCH, ++line < r->end);
	} else if (r->kind == RUN_COLOUR) {
		uint16_t c = rgb_of(r->backdrop, r->mask);

		for (to += from; n; n--)
			*to++ = c;
	} else {
		draw_part(r, to);
	}
}

/* ---------------------------------------------------------------- sprites */

/* Lines whose sprites are not those with which they were drawn.  If the window has moved, all of them lie elsewhere,
 * and the old ones went with the lines on which they were drawn.  The answer: there are others */
static APART bool other_sprites(int dx, int dy)
{
	const word_t *now = (const word_t *)nes.ppu.oam;
	uint32_t rows = P.picture <= P.tall_until ? 0xffff : 0xff;
	bool moved = dx | dy, others = false;

	for (word_t *then = P.oam; then < P.oam + 64; then++, now++) {
		uint32_t a = *now, b = *then;
		int y = (int)(b & 255) + 1 - dy;

		if (a == b && !moved)
			continue;
		*then = a;
		others = true;
		if ((a & 255) < SHOWN_END - 1)
			lines_set(P.redo, (a & 255) + 1, rows);
		if ((b & 255) < SHOWN_END - 1 && y < LINES && y > -16)	/* also below the screen: move_redo() */
			lines_set(P.redo, y < 0 ? 0 : (unsigned)y, y < 0 ? rows >> -y : rows);
	}
	return others;
}

/* The two tiles of the background behind 8 dots from x on, and their palettes.  The answer: the first of these dots is
 * this one of the first tile */
static APART unsigned behind(const strip_t *s, unsigned x, const half_t *tile[2], unsigned palette[2])
{
	unsigned fine = (P.shift - SHIFT(s)) & 7, at = x + fine;
	unsigned place = (COLUMN(s) - (P.shift < fine) + (at >> 3)) & 63;

	job.strip = s;
	job.banks = KIND(s) == K_CELLS ? (const uintptr_t *)cart.tiles : banks[s->how >> 16 & 255].tiles;
	job.cells = KIND(s) == K_CELLS ? cells_then[s - strips] : NULL;
	tile[0] = tile[1] = tile_at(&job, place, &palette[0]);
	palette[1] = palette[0];
	if (at & 7 && at >> 3 < 32)				/* else the other one is not to be seen */
		tile[1] = tile_at(&job, (place + 1) & 63, &palette[1]);
	return at & 7;
}
/* Has the background any dot there that is not 0?  Mostly not, and then a sprite behind it is as good as one before
 * it */
static inline uint32_t uses_of(const half_t *tile) { return *(const uint8_t *)(job.uses + ((uintptr_t)tile >> 4)); }
static APART bool hides(const strip_t *s, unsigned x)
{
	const half_t *tile[2];
	unsigned palette[2], fine, at, place, a, b;
	const uintptr_t *to;

	if (KIND(s) == K_PLAIN)
		return false;
	if (RARE(KIND(s) == K_CELLS)) {
		behind(s, x, tile, palette);
		return (uses_of(tile[0]) | uses_of(tile[1])) & 14;
	}
	/* most of the time nothing else is needed: the same in short */
	fine = (P.shift - SHIFT(s)) & 7;
	at = x + fine;
	place = COLUMN(s) - (P.shift < fine) + (at >> 3);
	to = banks[s->how >> 16 & 255].tiles;
	a = b = s->tiles[place & 63];
	if (at & 7 && at >> 3 < 32)
		b = s->tiles[(place + 1) & 63];
	return (uses_of((const half_t *)(to[a >> 6] + 16 * a)) | uses_of((const half_t *)(to[b >> 6] + 16 * b))) & 14;
}
/* Eight rows of a sprite that lies behind the background: it is seen where the background has dots of value 0.  Where
 * the background has others, they come back (under), because this sprite hides those that come after it and are drawn
 * already */
static APART void paint_behind(unsigned line, unsigned x, const half_t *tile, const uint16_t *colours, uint32_t rows,
	uint32_t keep, uint32_t way, bool under)
{
	static uint16_t front[8] __attribute__((aligned(4))), back[8] __attribute__((aligned(4)));
	uint16_t *to = P.line0 + (int)line * PITCH + P.shift + x;
	uint32_t left = rows;

	for (unsigned r = 0; r < 8; r++) {
		uint32_t w = tile[way & 0x80 ? 7 - r : r] & keep;

		front[r] = (uint16_t)(way & 0x40 && w ? turned(w) : w);
	}
	while (left) {
		unsigned r = (unsigned)__builtin_ctz(left), end, p[2], turn;
		const strip_t *s = &strips[strip_of[line + r]];
		const uint16_t *c = looks[(s->how >> 24) % LOOKS].colours;
		const half_t *t[2];
		uint32_t seen = 0xffff, mine, any = 0;
		int first = (int)line - (int)TOP(s);		/* the row of the strip that has row 0 of the sprite */

		end = BOTTOM(s) - line;
		if (end > 8)
			end = 8;
		mine = left & ~(~0u << end);
		left &= ~0u << end;
		if (KIND(s) == K_PLAIN)
			continue;
		turn = 2 * behind(s, x, t, p);
		if (CLIP(s) && x < 8)
			seen >>= 2 * (8 - x);
		for (; r < end; r++) {
			uint32_t w = (uint32_t)t[0][first + (int)r] << turn | t[1][first + (int)r] >> (16 - turn), f = front[r];

			w &= seen;
			back[r] = (uint16_t)(w & there(f));
			any |= back[r];
			front[r] = (uint16_t)(f & ~there(w));
		}
		if (!under || !any)
			continue;
		if (p[0] == p[1]) {
			paint_sprite(to, back, c + 4 * p[0], mine, 0xffff, 0);
		} else {
			paint_sprite(to, back, c + 4 * p[0], mine, 0xffffu << turn & 0xffff, 0);
			paint_sprite(to, back, c + 4 * p[1], mine, 0xffffu >> (16 - turn), 0);
		}
	}
	paint_sprite(to, front, colours, rows, 0xffff, 0);
}

/* All sprites that have a line on the screen: which of their lines are among the first eight of a line?  height: 8 or
 * 16 */
static struct { uint16_t rows; uint8_t i, spare; } list[64];
static APART void find_sprites(unsigned height)
{
	static uint32_t count[68];	/* a byte for each line: 78 and so many sprites.  80: there are eight already */
	unsigned n = 0;

	for (unsigned i = 0; i < 68; i += 4)
		count[i] = count[i + 1] = count[i + 2] = count[i + 3] = 0x78787878;
	for (unsigned i = 0; i < 64; i++) {
		unsigned y = nes.ppu.oam[4 * i] + 1u;
		uint32_t full = 0;

		if (y >= SHOWN_END)
			continue;
		for (unsigned k = 0; k < height; k += 4) {
			any_t *c = (any_t *)((uint8_t *)count + y + k);
			uint32_t v = c->w, h = v & 0x80808080;

			c->w = v + 0x01010101;
			if (RARE(h))
				full |= ((h >> 7) * 0x10204080u >> 28) << k;
		}
		list[n].i = (uint8_t)i;
		list[n++].rows = (uint16_t)(~(~0u << height) & ~full);
	}
	P.listed = n;
	P.list_of = P.call << 5 | height;
}

static void sprites_of(set_t *set)
{
	unsigned tall = set->mode & 0x20, height = tall ? 16 : 8, n;

	if (P.list_of != (P.call << 5 | height))
		find_sprites(height);
	n = P.listed;
	while (n--) {
		const uint8_t *o = nes.ppu.oam + 4 * list[n].i;
		unsigned y = o[0] + 1u, x = o[3], tile = o[1], way = o[2], table = set->mode >> 1 & 4, a, column;
		uint32_t rows = list[n].rows & lines_get(set->lines, y), keep = 0xffff, r = rows, under = 0, two;
		bool hidden = false;			/* some of it may be behind the background */
		const uint16_t *colours = set->colours + (way & 3) * 4;
		const uint8_t *t;

		if (!rows)
			continue;
		if (tall) {
			table = tile << 2 & 4;
			tile &= 0xfe;
		}
		if (RARE(set->pattern))
			t = tiles_of(set->pattern(list[n].i));
		else
			t = set->tiles[table | tile >> 6] + (tile & 63) * 16;
		if (RARE(x < 8 && !(set->mode & 4)))
			keep = way & 0x40 ? 0xffffu << 2 * (8 - x) & 0xffff : 0xffffu >> 2 * (8 - x);
		if (RARE(x > 248))
			keep = way & 0x40 ? 0xffffu >> 2 * (x - 248) : 0xffffu << 2 * (x - 248) & 0xffff;
		a = P.shift + x;
		two = (a & 7 && a >> 3 < GROUPS - 1) ? 3 : 1;	/* groups of the screen */
		column = (a >> 3) + P.column0;
		do {
			strip_t *s = &strips[strip_of[y + (unsigned)__builtin_ctz(r)]];
			unsigned i = (column + s->shape) & 63;
			uint32_t *over = &s->over.half[i >> 5], is = *over, m = two << (i & 31);

			if (way & 0x20) {
				hidden |= hides(s, x);
				under |= is & m;
			}
			*over = is | m;
			if (RARE(i == 31 || i == 63) && two == 3) {	/* the other one is in the other half */
				over = &s->over.half[~i >> 5 & 1];
				under |= *over & 1;
				*over |= 1;
			}
			r &= ~0u << (BOTTOM(s) - y);
		} while (r);
		if (tall && way & 0x80)
			t += 16;
		for (;;) {
			const half_t *from = (const half_t *)t;

			if (!(rows & 255))
				;
			else if (hidden)
				paint_behind(y, x, from, colours, rows & 255, keep, way, under);
			else
				paint_sprite(P.line0 + y * PITCH + P.shift + x, from, colours, rows & 255, keep, way);
			rows >>= 8;
			if (!rows)
				break;
			y += 8;
			t += way & 0x80 ? -16 : 16;
		}
	}
	memset(set->lines, 0, sizeof(set->lines));
	set->used = 0;
}
static APART void all_sprites(void)
{
	for (set_t *s = sets; s < sets + SETS; s++)
		if (s->used)
			sprites_of(s);
}

/* Those banks that the sprites can use */
static inline bool same_chr(const set_t *s, const uint8_t *const *chr, uint32_t mode)
{
	return same(s->chr + (mode >> 1 & 4), chr + (mode >> 1 & 4), (mode & 0x20 ? 8 : 4) * sizeof(*chr) / 4);
}
static FAR set_t *other_set(const uint32_t *key, const uint8_t *const *chr, uint32_t mode, const run_t *r)
{
	set_t *s;
	unsigned i;

	for (s = sets; s < sets + SETS; s++)
		if (s->serial && s->mode == mode && s->pattern == r->sprite_pattern && same(s->key, key, 4) &&
				same_chr(s, chr, mode))
			return s;
	P.sets_n = next_number(P.sets_n);
	s = &sets[P.sets_n % SETS];
	if (s->used)
		sprites_of(s);
	memcpy(s->key, key, 16);
	s->mode = mode;
	s->pattern = r->sprite_pattern;
	s->serial = P.sets_n;
	for (i = 0; i < 16; i++)
		s->colours[i] = rgb_of(((const uint8_t *)key)[i], r->mask);
	for (i = 0; i < 8; i++) {
		s->chr[i] = chr[i];
		s->tiles[i] = chr[i] ? tiles_of(chr[i]) : NULL;
	}
	return s;
}
static void set_of(const run_t *r, uint32_t hint)
{
	const uint32_t *key = (const uint32_t *)(const void *)(lines_colours[r->colours].pal + 16);
	const uint8_t *const *chr = lines_banks[r->sprite_banks].chr;
	/* of 2001 the bits for colours and for the first 8 dots, of 2000 the size and, for 8 x 8, the table */
	uint32_t mode = (r->mask & 0xe1u) << 8 | (r->mask & 4) | (r->sprite_ctrl & 0x20 ? 0x20 : r->sprite_ctrl & 8);
	set_t *s = &sets[hint % SETS];

	if (RARE(!s->serial || s->mode != mode || s->pattern != r->sprite_pattern || !same(s->key, key, 4) ||
			!same_chr(s, chr, mode)))
		s = other_set(key, chr, mode, r);
	if (RARE(P.set != s->serial))
		P.mixed_until = P.picture + 1;
	R.set = P.set = s->serial;
	if (mode & 0x20)
		P.tall_until = P.picture + 1;
}

/* Patterns in RAM have changed: new tiles, a note of which, and the lines of the sprites that are made of them */
static FAR void new_tiles(void)
{
	uint32_t *e = epochs[++P.epoch % EPOCHS];
	const set_t *s = &sets[P.set % SETS];
	unsigned tall = s->mode & 0x20;

	memset(e, 0, sizeof(epochs[0]));
	for (uint32_t w = P.changed_from; w <= P.changed_to; w++) {
		e[w & 15] |= changed[w];
		for (uint32_t m = changed[w]; m; m &= m - 1) {
			uint32_t at = (w * 32 + (uint32_t)__builtin_ctz(m)) * 16;

			make_tile(cart.chr_ram + at, cart.chr_size + at);
		}
		changed[w] = 0;
	}
	P.changed_from = ~0u;
	P.changed_to = 0;
	if (P.picture <= P.mixed_until || s->pattern) {
		memset(P.redo, 0xff, sizeof(P.redo));
		return;
	}
	for (const word_t *o = P.oam; o < P.oam + 64; o++) {
		unsigned y = *o & 255, tile = *o >> 8 & 255, table = s->mode >> 1 & 4;
		uintptr_t at;

		if (y >= SHOWN_END - 1)
			continue;
		if (tall) {
			table = tile << 2 & 4;
			tile &= 0xfe;
		}
		at = (uintptr_t)(s->chr[table | tile >> 6] - cart.chr_ram) + (tile & 63) * 16;
		if (at >= cart.chr_ram_size)
			continue;
		at >>= 4;
		if (e[at >> 5 & 15] >> (at & 31) & (tall ? 3 : 1))
			lines_set(P.redo, y + 1, tall ? 0xffff : 0xff);
	}
}

/* ---------------------------------------------------------------- where the picture goes */

static inline int down(unsigned y) { return (int)(y - (y >> 8) * 16); }	/* kept_t.y, but the maps have 240 lines */

/* Notes of lines whose sprites have changed and that nobody drew again go with the window, too: a program can change
 * sprites below the lines where they are, and above and below of the screen nothing is drawn, but a strip that is half
 * to be seen can have an old sprite there */
static APART void move_redo(int dy)
{
	uint32_t was[9];

	memcpy(was, P.redo, sizeof(was));
	memset(P.redo, 0, sizeof(P.redo));
	for (unsigned line = 0; line < 256; line++) {
		if (!was[line >> 5])
			line |= 31;
		else if (was[line >> 5] >> (line & 31) & 1 && line - (unsigned)dy < 256)
			lines_set(P.redo, line - (unsigned)dy, 1);
	}
}
static void move(int dx, int dy)
{
	int s = (int)P.shift + dx, at;

	P.dx = dx;
	P.dy = dy;
	P.shift = s & 7;
	s >>= 3;
	P.groups = s;
	P.column0 += (unsigned)s;
	P.row0 += (unsigned)dy;
	at = (int)(P.line0 - area) + s * 8 + dy * PITCH;
	if (dy)
		move_redo(dy);
	if (RARE(s <= -32 || s >= 32))
		P.valid = NONE;
	if (RARE((unsigned)at > SPARE * PITCH)) {
		at = at < 0 ? (SPARE - 16) * PITCH : 16 * PITCH;
		P.valid = NONE;
	}
	P.line0 = area + at;
}

static inline unsigned x_of(const run_t *r) { return (r->v & 31) * 8 + r->fine + (r->v >> 2 & 0x100); }
static inline unsigned y_of(const run_t *r) { return (r->v >> 2 & 0xf8) + (r->v >> 12) + (r->v >> 3 & 0x100); }

/* Another picture.  Most lines go the same way from picture to picture: the window goes with them.  kept[] is still the
 * last one */
static APART void follow(void)
{
	struct { int dx, dy, lines; } way[4], *best = way, *end = way, *w;
	unsigned old = 0, most = 0, fine = P.shift;

	for (const run_t *r = lines_runs; r < lines_runs + lines_n; r++) {
		unsigned x = x_of(r), n = (unsigned)r->end - r->first;
		const kept_t *k;
		int dx, dy, lines;

		if (r->kind > RUN_CELLS || r->from | r->to)
			continue;
		if (n > most) {
			most = n;
			fine = x & 7;
		}
		while (old < P.runs && (kept[old].key >> 8 & 255) <= (unsigned)(r->first + r->end) >> 1)
			old++;
		k = &kept[old];
		if (old >= P.runs || k->picture != P.picture || k->key >> 16 >= SHAPE(K_PLAIN, 0, 0, 0) >> 8)
			continue;
		dx = (int)((x - k->x + 256) & 511) - 256;
		dy = down(y_of(r)) - r->first - down(k->y) + (int)(k->key & 255);
		if (dy < -240)
			dy += 480;
		if (dy >= 240)
			dy -= 480;
		lines = (int)n * (240 - (dy < 0 ? -dy : dy)) * (256 - (dx < 0 ? -dx : dx));	/* what stays to be seen */
		if (lines <= 0)
			continue;
		for (w = way; w < end && (w->dx != dx || w->dy != dy); w++)
			;
		if (w == end) {
			if (end == way + 4)
				continue;
			end++;
			w->dx = dx;
			w->dy = dy;
			w->lines = 0;
		}
		w->lines += lines;
		if (w->lines > best->lines)
			best = w;
	}
	if (end == way) {
		best->dx = (int)fine - (int)P.shift;
		best->dy = 0;
	}
	P.dx = P.dy = P.groups = 0;
	if (best->dx | best->dy)
		move(best->dx, best->dy);
}

/* ---------------------------------------------------------------- all of it */

/* The strips of steady runs are not looked at.  Now the runs are others: for each strip that was to be seen in the last
 * picture a note that it was */
static FAR void settle(void)
{
	P.settled = true;
	for (const kept_t *k = &kept[P.runs]; k < &kept[P.kept_n]; k++) {
		unsigned line = k->key & 255, end = k->key >> 8 & 255, y = k->y & 7, at = P.row0 - (unsigned)P.dy;

		if (k->picture != P.picture - 1 || k->since == k->picture)
			continue;
		for (; line < end; line += 8 - y, y = 0)
			strip_at(at + line - (line == SHOWN_FIRST ? y : 0))->picture = P.picture - 1;
	}
}

/* Is this run what it was in the last picture, and did it move as the window did?  Then its strips are where they were.
 * The answer: nothing else has changed, too.  y: that of its first line */
static inline bool steady(const run_t *r, unsigned y)
{
	kept_t *k = &kept[P.runs];
	unsigned x = x_of(r);
	uint32_t key = r->first | r->end << 8 | (R.shape >> 8) << 16, since = P.picture;
	bool still;

	R.valid = P.valid;
	if (k->picture == P.picture - 1 && k->key == key && k->y == y && !P.dy && !((x - k->x - (unsigned)P.dx) & 511)) {
		since = k->since;
		if (R.valid != NONE)
			R.valid = since;
	} else if (!P.settled) {
		settle();
	}
	still = k->how == R.how && k->set == R.set && since != P.picture && R.valid != NONE;
	k->picture = P.picture;
	k->since = since;
	k->key = key;
	k->how = R.how;
	k->x = (uint16_t)x;
	k->y = (uint16_t)y;
	k->set = R.set;
	P.runs += P.runs < 255;
	return still;
}

static void draw_run(const run_t *r)
{
	const kept_t *then = &kept[P.runs];	/* this run in the last picture, if it has as many before it */
	unsigned line = r->first, end = r->end, y = (P.row0 + line) & 7, row = 0;
	look_t *l = NULL;
	bool all;

	if (RARE(alone(r))) {
		draw_alone(r);
		return;
	}
	R.set = R.clip = R.shift = R.always = 0;
	R.column = P.column0 & 63;
	R.kind = K_PLAIN;
	if (RARE(r->kind == RUN_COLOUR)) {
		R.how = rgb_of(r->backdrop, r->mask);
	} else {
		if (r->sprites && r->mask & 0x10) {
			set_of(r, then->set);
			R.always = r->sprite_pattern;
		}
		R.look = l = look_of(r, then->how >> 24);
		R.how = l->colours[0];
	}
	if (!RARE(r->kind > RUN_CELLS || !(r->mask & 8))) {
		unsigned before;

		R.kind = r->kind == RUN_CELLS ? K_CELLS : K_TILES;
		R.shift = (P.shift - r->fine) & 7;
		before = R.shift != 0;
		R.column = ((r->v & 31) + (r->v >> 5 & 32) + (P.shift < r->fine)) & 63;
		R.clip = !(r->mask & 2);
		R.how = l->serial << 24 | (P.epoch & 0xffff);
		R.first = (R.column - before) & 63;
		R.tiles = GROUPS + before;
		if (!RARE(R.kind != K_TILES)) {
			unsigned b = bank_of(r, then->how >> 16 & 255);

			R.how |= b << 16;
			R.map = &lines_banks[r->banks];
		} else {
			R.cells = r->cells;
			R.wait = P.shift > r->fine;
		}
		if (RARE(before && !l->mixed))
			mix(l);
		y = y_of(r);
		row = y >> 3;
		y &= 7;
	}
	R.shape = SHAPE(R.kind, R.clip != 0, R.shift, (R.column - P.column0) & 63);
	R.groups = places(R.column, GROUPS);
	R.news = R.new_tiles = 0;
	all = !steady(r, R.kind == K_PLAIN ? y : y_of(r)) || P.compare || R.kind == K_CELLS || R.always ||
		(R.clip && P.dx);
	if (RARE(P.groups)) {
		unsigned n = (unsigned)(P.groups < 0 ? -P.groups : P.groups) & 31;
		unsigned from = R.column + (P.groups > 0 ? GROUPS - n : 0);

		R.news = places(from, n);
		R.new_first = (from - (R.tiles - GROUPS)) & 63;
		R.new_tiles = n + R.tiles - GROUPS;
		all = true;
	}
	if (RARE(R.clip))
		R.edge = places(R.column, 2);
	while (line < end) {
		unsigned n = 8 - y;

		if (n > end - line)
			n = end - line;
		if (all || lines_get(P.redo, line) & ((1u << n) - 1))
			strip(line, n, y, row);
		line += n;
		y = 0;
		if ((++row & 31) == 30)
			row = (row & 32) ^ 32;
		else if (!(row & 31))
			row = (row - 1) & 32;
	}
}

/* y_of() n lines below.  8.3: from row 29 to the other map, from row 31 to the same */
static inline unsigned later(unsigned y, unsigned n)
{
	while (n) {
		unsigned rest = ((y & 255) < 240 ? 240 : 256) - (y & 255);

		if (!RARE(n >= rest))
			return y + n;
		n -= rest;
		y = (y & 256) ^ ((y & 255) < 240 ? 256 : 0);
	}
	return y;
}
/* Two runs with the same registers; nothing is said of their lines, of v, and of banks and colours */
static inline bool same_registers(const run_t *a, const run_t *b)
{
	const word_t *p = (const word_t *)a, *q = (const word_t *)b;

	_Static_assert(offsetof(run_t, kind) == 2 && offsetof(run_t, ctrl) == 6 && offsetof(run_t, sprite_ctrl) == 10 &&
		offsetof(run_t, sprites) == 12, "they are compared as words");
	return !((((p[0] ^ q[0]) | (p[1] ^ q[1])) & 0xffff0000) | ((p[2] ^ q[2]) & 0xff0000) | (p[3] ^ q[3])) &&
		a->sprite_pattern == b->sprite_pattern;
}
static inline bool goes_on(const run_t *a, const run_t *b)
{
	if (b->kind == RUN_CELLS || b->from | b->to || !same_registers(a, b))
		return false;
	return b->kind > RUN_CELLS || (!((a->v ^ b->v) & 0x41f) && y_of(b) == later(y_of(a), b->first - a->first) &&
		(a->banks == b->banks || same(&lines_banks[a->banks], &lines_banks[b->banks], sizeof(banks_t) / 4)) &&
		(a->sprite_banks == b->sprite_banks ||
			same(&lines_banks[a->sprite_banks], &lines_banks[b->sprite_banks], sizeof(banks_t) / 4)) &&
		(a->colours == b->colours ||
			same(&lines_colours[a->colours], &lines_colours[b->colours], sizeof(colours_t) / 4)));
}
/* Is the background of this part of one colour?  Its number, and 64 more if it is not the one behind everything, for then
 * it hides sprites.  Else NO_COLOUR */
enum { HIDES = 64, NO_COLOUR = 255 };
static APART unsigned colour_of_part(const run_t *r)
{
	const uint8_t *pal = lines_colours[r->colours].pal;
	const banks_t *b = &lines_banks[r->banks];
	unsigned k = (r->from + r->fine) >> 3, end = (255u - r->to + r->fine) >> 3, y = r->v >> 5 & 31, c = NO_COLOUR;
	uint32_t was = 256, w = 0;

	if (r->kind == RUN_COLOUR)
		return r->backdrop;
	if (!(r->mask & 8))
		return pal[0];
	for (; k <= end; k++) {
		unsigned v = (r->v & 31) + k, t, now = pal[0];
		const uint8_t *map = b->map[(r->v >> 10 & 3) ^ (v >> 5 & 1)], *p;

		v &= 31;
		t = map[y << 5 | v];
		if (t != was) {				/* mostly it is the same one again */
			was = t;
			/* as it is in the cartridge: tiles that have changed are not made anew yet */
			p = b->chr[(r->ctrl >> 2 & 4) | t >> 6] + (t & 63) * 16 + (r->v >> 12);
			w = p[0] | (uint32_t)p[8] << 8;
			if ((w & 0xfefe) >> 1 != (w & 0x7f7f))
				return NO_COLOUR;
			w = (w & 1) | (w >> 7 & 2);
		}
		if (w) {
			unsigned palette = map[0x3c0 | (y & 0x1c) << 1 | v >> 2] >> ((y & 2) << 1 | (v & 2)) & 3;

			now = pal[4 * palette + w] | HIDES;
		}
		if (c == NO_COLOUR)
			c = now;
		else if (c != now)
			return NO_COLOUR;
	}
	return c & HIDES && !(r->mask & 2) && r->from < 8 ? NO_COLOUR : c;	/* the first dots do not show it */
}
/* r is the first part of a line.  Has the line one colour all over, but for sprites?  Then the last part becomes the
 * whole line, without a background, and is the answer; else it is r.  Most lines in parts are so: games split the
 * picture where nobody can see it, and a program that fills the maps while the picture is off makes many of them
 * (lines.c draws the dots where it writes) */
static APART run_t *one_colour(run_t *r, const run_t *stop)
{
	const run_t *c = r->kind == RUN_DRAWN ? r + 1 : r;
	bool tiles = false, others = false;		/* others: sprites are not the same in all parts, or hidden */
	unsigned colour;
	uint16_t rgb;
	run_t line;

	if (c == stop || c->kind >= RUN_DRAWN || c->kind == RUN_CELLS || (colour = colour_of_part(c)) == NO_COLOUR)
		return r;
	rgb = rgb_of(colour & 63, c->mask);
	line = *c;
	line.backdrop = colour & 63;
	line.v = line.fine = line.ctrl = line.from = line.to = 0;
	line.mask &= ~0x0a;
	for (run_t *p = r; p < stop; p++) {			/* the last part has 0 in `to' */
		if (p->kind == RUN_DRAWN) {
			for (unsigned x = p->from; x < 256u - p->to; x++)
				if (nes_picture[p->first][x] != rgb)
					return r;
			others = true;
		} else {
			if (p != c)
				colour = p->kind == RUN_CELLS ? NO_COLOUR : colour_of_part(p);
			if (colour == NO_COLOUR || rgb_of(colour & 63, p->mask) != rgb)
				return r;
			tiles |= p->kind == RUN_TILES;
			others |= colour & HIDES || p->kind != c->kind || (p->mask ^ c->mask) & 0xf5 ||
				p->sprite_ctrl != c->sprite_ctrl || p->sprites != c->sprites ||
				p->sprite_banks != c->sprite_banks || p->colours != c->colours ||
				p->sprite_pattern != c->sprite_pattern;
		}
		if (p->to)
			continue;
		if (tiles && others) {				/* this line must have none */
			for (const uint8_t *o = nes.ppu.oam; o < nes.ppu.oam + 256; o += 4)
				if (p->first - 1u - o[0] < 16)
					return r;
			line.kind = RUN_COLOUR;
			line.mask &= 0xe1;
			line.sprites = line.sprite_ctrl = 0;
			line.sprite_pattern = NULL;
		}
		*p = line;
		return p;
	}
	return r;
}
/* Only lines that are to be seen, and a run that goes on like the one before is a part of it: a program may have
 * touched a register without a change */
static inline void tidy(void)
{
	run_t *to = lines_runs;

	for (run_t *r = lines_runs, *stop = r + lines_n; r < stop; r++) {
		run_t *b = to - 1;

		if (r->sprite_ctrl & 0x20)
			P.tall_until = P.picture + 2;
		if (r->end <= SHOWN_FIRST || r->first >= SHOWN_END)
			continue;
		if (r->first < SHOWN_FIRST) {
			unsigned y = later(y_of(r), SHOWN_FIRST - r->first);

			r->v = (uint16_t)((r->v & 0x41f) | (y & 0xf8) << 2 | (y & 0x100) << 3 | (y & 7) << 12);
			r->first = SHOWN_FIRST;
		}
		if (r->end > SHOWN_END)
			r->end = SHOWN_END;
		if (RARE(r->to) && !r->from && (P.dotted[r->first & 3] != r->first || !(P.call & 15))) {
			run_t *one = one_colour(r, stop);

			P.dotted[r->first & 3] = one == r ? r->first : 0;
			r = one;
		}
		if (b >= lines_runs && b->end == r->first && goes_on(b, r)) {
			b->end = r->end;
			continue;
		}
		if (to != r)
			*to = *r;
		to++;
	}
	lines_n = (unsigned)(to - lines_runs);
}

/* Is this picture the last one again, but for the sprites and for lines that are drawn by themselves?  Every second
 * picture of most games is */
static inline bool same_picture(void)
{
	const last_t *l = last, *stop = last + last_n;

	if (!last_n || lines_maps_written || P.changed_from <= P.changed_to ||
			lines_runs[lines_n - 1].end != SHOWN_END || lines_runs[lines_n - 1].to)	/* the rest comes later */
		return false;
	for (const run_t *r = lines_runs; r < lines_runs + lines_n; r++) {
		const banks_t *b = &lines_banks[r->banks];
		const uint32_t *pal = (const uint32_t *)(const void *)lines_colours[r->colours].pal;

		if (RARE(alone(r)))
			continue;
		if (l == stop || l->run.first != r->first || l->run.end != r->end || l->run.v != r->v ||
				!same_registers(&l->run, r))
			return false;
		if (!l->look && r->kind == RUN_TILES && rgb_of(pal[0] & 63, r->mask) != l->rgb)
			return false;
		if (l->look && !(same(l->look->key, pal, 4) &&
				same(l->bank->raw, b->chr + (r->ctrl >> 2 & 4), sizeof(l->bank->raw) / 4) &&
				same(l->bank->map, b->map, sizeof(b->map) / 4)))
			return false;
		if (l->set && !(same(l->set->key, pal + 4, 4) &&
				same_chr(l->set, lines_banks[r->sprite_banks].chr, l->set->mode)))
			return false;
		l++;
	}
	return l == stop;
}
/* The sprites of these lines are right now.  Notes of lines above and below of the screen stay: move_redo() */
static inline void redo_done(unsigned first, unsigned end)
{
	for (unsigned w = first >> 5; w <= (end - 1) >> 5; w++) {
		uint32_t m = ~0u;

		if (w == first >> 5)
			m <<= first & 31;
		if (w == (end - 1) >> 5)
			m &= ~0u >> (31 - ((end - 1) & 31));
		P.redo[w] &= ~m;
	}
}
/* Then only the strips with other sprites need something */
static inline void only_sprites(void)
{
	bool others = other_sprites(0, 0);

	for (const run_t *r = lines_runs; r < lines_runs + lines_n; r++)
		if (RARE(alone(r))) {
			draw_alone(r);
			for (unsigned line = r->first; line < r->end; line++)
				P.redo[line >> 5] &= ~(1u << (line & 31));
		}
	if (!others)
		return;
	for (unsigned line = SHOWN_FIRST; line < SHOWN_END; ) {
		uint32_t w = lines_get(P.redo, line);
		unsigned from;
		strip_t *s;
		ring_t g;

		if (!w) {
			line += 24;
			continue;
		}
		line += (unsigned)__builtin_ctz(w);
		if (line >= SHOWN_END)
			break;
		s = &strips[strip_of[line]];
		from = TOP(s) + (s->shape >> 16 & 15);
		if (from < SHOWN_FIRST)
			from = SHOWN_FIRST;
		line = BOTTOM(s);
		g = bare(s, from, line - from, s->place >> 24) & places(COLUMN(s), GROUPS);
		if (g)
			paint(s, g);
	}
	all_sprites();
	redo_done(SHOWN_FIRST, SHOWN_END);
}
/* Notes what same_picture() needs, if the picture came in one call */
static inline void note_picture(void)
{
	last_t *l = last;
	const kept_t *k = kept;

	for (const run_t *r = lines_runs; r < lines_runs + lines_n; r++) {
		if (RARE(alone(r)))
			continue;
		if (r->kind == RUN_CELLS || r->sprite_pattern || l == last + sizeof(last) / sizeof(*last))
			return;
		l->run = *r;
		l->look = r->kind == RUN_TILES && r->mask & 8 ? &looks[(k->how >> 24) % LOOKS] : NULL;
		l->rgb = k->how;
		l->bank = &banks[k->how >> 16 & 255];
		l->set = k->set ? &sets[k->set % SETS] : NULL;
		/* a run below may have taken the place of its colours or sprites */
		if (RARE((l->look && l->look->serial != k->how >> 24) || (l->set && l->set->serial != k->set)))
			return;
		k++;
		l++;
	}
	last_n = (uint32_t)(l - last);
}

void painter_draw(void)
{
	unsigned first, end;
	int dx = 0, dy = 0;
	bool begins = false;			/* a picture; most of them come in one call */

	if (nes_blind)
		lines_n = 0;
	else
		tidy();
	if (!lines_n)
		return;
	first = lines_runs[0].first;
	P.call++;
	if (first < P.next_line) {		/* another picture */
		if (same_picture()) {
			only_sprites();
			lines_n = 0;
			return;
		}
		P.valid = P.spoiled == P.picture ? NONE : P.picture;
		follow();
		dx = P.dx;
		dy = P.dy;
		nes_shown = P.line0 + SHOWN_FIRST * PITCH + P.shift;
		P.kept_n = P.runs;
		P.runs = 0;
		P.settled = false;
		P.picture++;
		begins = true;
		if (lines_maps_written)
			P.compare_until = P.picture;
	} else if (lines_maps_written) {	/* the lines that are drawn already may be others now */
		P.compare_until = P.picture + 1;
	}
	end = lines_runs[lines_n - 1].end;
	P.next_line = end - (lines_runs[lines_n - 1].to != 0);	/* the rest of a line can come with the next call */
	lines_maps_written = 0;
	P.compare = P.picture <= P.compare_until;
	other_sprites(dx, dy);
	if (RARE(P.changed_from <= P.changed_to))
		new_tiles();
	for (unsigned i = 0; i < lines_n; i++)
		draw_run(&lines_runs[i]);
	all_sprites();
	redo_done(first, end);
	last_n = 0;
	if (begins && P.spoiled != P.picture)
		note_picture();
	lines_n = 0;
}
