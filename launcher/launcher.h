/* SPDX-License-Identifier: MIT
 *
 * launcher.h: internal interfaces of frog2000-launcher (docs/design.md §5).
 *
 * Memory: everything the launcher keeps is fixed at start-up (NOMMU: no
 * heap growth while it stays resident under a player).  The game list is
 * a static table plus a static string pool, the box-art cache one arena of
 * L_ART_SLOTS slots allocated once by art_init(), the identity cache's writer
 * a buffer and a stack allocated once by ident_init().  The only allocations
 * after start-up are the transient ones inside frog_image_load_fit() (the
 * file and the decoded image, freed before it returns), inside the ROM
 * identification's zip reads (ident.c: the zip directory, a small zipped
 * NES/SNES/SMD ROM extracted to hash it; freed before the step returns)
 * and libc's own opendir() buffers.
 */
#ifndef FROG2000_LAUNCHER_H
#define FROG2000_LAUNCHER_H

#include <stddef.h>
#include <stdint.h>

#include "frog_batt.h"
#include "frog_draw.h"
#include "frog_hw.h"
#include "frog_pad.h"
#include "frog_sys.h"
#include "frog_title.h"

/* The Benchmark row and list use this id next to the FROG_SYS_* ids. */
#define L_SYS_BENCH FROG_SYS_COUNT
#define L_SLOTS (FROG_SYS_COUNT + 1)
#define L_ROWS_MAX L_SLOTS /* the systems + Benchmark */

/* Game list */
#define L_MAX_GAMES 4096
#define L_POOL_BYTES (512u * 1024u)
#define L_MAX_DIRS 8

/* Layout, docs/design.md §5.1.  The footer (y 220-239) holds the button hints. */
#define L_HEADER_H 20
#define L_FOOTER_Y 220
#define L_FOOTER_H 20
#define L_SYS_Y0 22
#define L_SYS_ROW_H 28
#define L_SYS_ROWS 7          /* seen at a time: y 22..217 */
#define L_LIST_Y0 26
#define L_LIST_ROW_H 17
#define L_LIST_ROWS 11        /* y 26..212 */
#define L_LIST_W 168          /* x 0..167 */
#define L_LIST_TEXT_X 4
#define L_LIST_TEXT_W 160     /* 20 glyphs of 8 px */
#define L_BENCH_TEXT_W 312    /* full width: 39 glyphs */
#define L_ART_X 172
#define L_ART_Y 26
#define L_ART_W 144
#define L_ART_H 192
#define L_ART_SLOTS 48
#define L_BATT_X 292
#define L_BATT_Y 5

/* Timing, docs/design.md §5 / §5.1 / §5.2 / §5.3 */
#define L_FRAME_US_NUM 1000000ull /* frame k ends at t0 + k * 1e6 / 60 */
#define L_FPS 60u
#define L_ART_REST_US 120000u
/* a user art file (rom/<sys>/art/) up to this size is decoded before the
 * first frame of a list; larger ones show the placeholder until decoded */
#define L_ART_SYNC_FILE_MAX (256u * 1024u)
/* ROM identification work per frame (ident.c): bytes hashed, and a wall
 * clock guard.  Only while the pad has been left alone for L_ART_REST_US
 * and the pictures around the cursor are decoded, so the guard may take
 * most of a frame; the card is the limit (about 2 MiB/s on the console,
 * the CRC takes 0.5 ms for 32 KiB), and it reads ahead while the loop
 * sleeps (frog_title.c ROMCRC_AHEAD). */
#define L_IDENT_BYTES_PER_FRAME (256u * 1024u)
#define L_IDENT_GUARD_US 12000u
#define L_IDENT_CHUNK (32u * 1024u)
/* so many Game Boy Advance games whose names say nothing are looked up by the
 * code in their header before the list is drawn (4 KiB of the card each); more
 * of them in the background */
#define L_IDENT_CODES_OPEN 32
/* write the identity cache at least this often while it changes */
#define L_IDCACHE_FLUSH_US 10000000u
#define L_MARQUEE_DELAY_US 500000u
#define L_MARQUEE_PAUSE_US 1000000u
#define L_MARQUEE_PX_PER_S 30u
#define L_TOAST_US 2000000u
#define L_BATT_MARK_US 10000000u

/* Pacing (main.c, "Pacing" in its header comment).  The loop stays on the
 * 60 Hz frame grid but skips the frames on which nothing can change:
 *   ACTIVE  every frame (pad scan at 60 Hz) while a button is held, while
 *           box art is being decoded, and for L_HOLDOVER_US after the last
 *           input edge (press, release, repeat), launcher start or player
 *           return;
 *   IDLE    otherwise: wake on the first frame at or after the earliest
 *           timed change (marquee pixel, art rest, toast end, battery
 *           sample, battery marker, framebuffer retry), and at least every
 *           L_FPS / L_IDLE_SCAN_HZ frames to scan the pad.
 * L_IDLE_SCAN_HZ bounds the extra latency of a first press out of IDLE
 * (about 1 / L_IDLE_SCAN_HZ; 20 Hz -> 50 ms, plus wake latency and one
 * more scan when the confirm scan lands in contact bounce) and is about
 * the shortest press that is always seen there; shorter ones may be
 * missed (main.c "Pacing").  It should divide L_FPS (it is rounded to
 * whole frames, up in rate). */
#define L_IDLE_SCAN_HZ 20u
#define L_IDLE_FRAMES (L_FPS / L_IDLE_SCAN_HZ > 0 ? L_FPS / L_IDLE_SCAN_HZ : 1u)
#define L_HOLDOVER_US 1000000u
/* While a list opens the pad is read this often, or as soon after as a read of
 * the card is done; presses that wait for the list to be there. */
#define L_LOOK_US 4000u
#define L_PRESSES 32

/*
 * The menu tick (main.c "menu tick", frog_tick.h).  The sound device is
 * opened in the first quiet frame this long after the first frame and
 * after a player's return: the open wakes the DAC, about 16 ms, which is
 * one frame in which nothing moves.
 */
#define L_TICK_OPEN_US 100000u
#define L_TICK_RATE 44100u /* what the player opens */

/* Boot splash hold (main.c "Boot splash"): the first menu frame of a boot
 * is presented no earlier than this after the splash was lit (by
 * sf2000-screen, or by the launcher itself when the screen did not), so
 * the splash is seen: 2 s (the first device test found 500 ms "very
 * brief").  Launcher start-up runs during it; returns from a player and
 * relaunches never wait. */
#define L_SPLASH_HOLD_US 2000000u
/* Debug cards (/system/frog2000-debug): the boot log
 * (/system/frog2000-boot.log) is written this long after the first menu
 * frame, or before the first game or benchmark starts if that is sooner,
 * so the battery filter has settled (not at battery CUTOFF: then once the
 * reading has left it); L_BOOT_LOG_BYTES is its fixed size: the card ships
 * the file pre-allocated (os/frog2000-boot.log) and the launcher only
 * rewrites it in place, never creates or resizes it (no FAT or directory
 * write). */
#define L_BOOT_LOG_DELAY_US 10000000u
#define L_BOOT_LOG_BYTES 8192u

/* art: UNKNOWN not looked up yet (or waiting for the identification);
 * NONE no art anywhere; FILE a user file in rom/<sys>/art/ (wins); PACK an
 * art pack image (game_t.pimg); BAD the file or image failed to decode. */
enum { ART_UNKNOWN = 0, ART_NONE, ART_FILE, ART_BAD, ART_PACK };
/* identification (ident.c): PENDING work queued (hash, zip directory,
 * cache check); KNOWN a database entry (game_t.db/name); UNKNOWN final, no
 * entry (or no database) */
enum { ID_PENDING = 0, ID_KNOWN, ID_UNKNOWN };
/* game_t.need: background work still to do */
enum { NEED_HASH = 1, NEED_VERIFY = 2, NEED_CODE = 4 /* with NEED_HASH: before it */ };
/* game_t.guess */
enum { GUESS_NAME = 1, GUESS_CODE = 2 };

typedef struct {
	uint32_t file; /* pool offset: file name */
	uint32_t disp; /* pool offset: display title (disambiguated) */
	uint32_t base; /* pool offset: display title before disambiguation */
	uint32_t crc, crc_full; /* ROM CRC-32s once known (has_crc) */
	int32_t name;  /* title database name index (KNOWN), else -1 */
	int32_t pimg;  /* art pack image (ART_PACK), else -1 */
	uint8_t dir;   /* index into glist_t.dirs */
	uint8_t art;   /* ART_* */
	uint8_t id;    /* ID_* */
	uint8_t db;    /* which database name refers to (ident.c: 0 own system,
			  1 the sibling: gb <-> gbc) */
	uint8_t need;  /* NEED_* */
	uint8_t guess; /* GUESS_*: KNOWN from the file name's loose match or the
			  code in the ROM's header only, not (yet) from its CRC */
	uint8_t pdb;   /* which art pack pimg is of (ident_pack_no) */
	uint8_t has_crc, has_full;
	uint8_t artchk; /* rom/<sys>/art/ was looked at (main.c art_resolve) */
} game_t;

typedef struct {
	int sys; /* FROG_SYS_* or L_SYS_BENCH; -1: nothing loaded */
	int ndirs;
	char dirs[L_MAX_DIRS][FROG_PATH_MAX];
	uint8_t dir_art[L_MAX_DIRS]; /* the folder has an art/ subfolder */
	int n;
	int truncated;
	game_t *g;
	char *pool;
	uint32_t used;
} glist_t;

/* main.c: the buttons are read while a list opens ("buttons while a list
 * opens"); everything that takes a while there calls it often */
void menu_look(void);
void menu_wait(void); /* a moment's sleep and a look */

/* games.c */
int games_count(int sys);                /* ROMs (or *.fbench) for sys */
int games_load(glist_t *l, int sys);     /* scan, identify (quick), titles, sort */
/* Set game i's title from its identification (KNOWN: the database name,
 * else the file name).  Returns 1 when the title changed. */
int games_set_title(glist_t *l, int i);
/* Disambiguate equal titles and sort again; *sel follows its game.
 * Returns 1 when the order or a title changed. */
int games_finish(glist_t *l, int *sel);
const char *game_file(const glist_t *l, int i);
const char *game_disp(const glist_t *l, int i);
int game_path(const glist_t *l, int i, char *out, size_t n); /* 0 or -ENAMETOOLONG */
void game_key(const glist_t *l, int i, char *out, size_t n);
uint64_t game_id(const glist_t *l, int i); /* art cache identity */
int bench_name_ok(const char *name);
/* The list is the Benchmark list and starts with Omni-Bench. */
int bench_omni_first(const glist_t *l);
void rm_children(const char *dir); /* empty a directory tree, keep dir */
glist_t *games_list(void);           /* the one static list */

/* art.c */
int art_init(void);                          /* allocate the arena once */
const uint16_t *art_get(uint64_t id);        /* cached image (touches LRU) or NULL */
int art_has(uint64_t id);                    /* cached, no LRU touch */
int art_decode(uint64_t id, const char *path, uint32_t *us_out);
/* the same from an art pack image */
int art_decode_pack(uint64_t id, const frog_pak_t *p, int img, uint32_t *us_out);
void art_forget(uint64_t id);                /* drop a cached image */

/* ident.c: ROM identification (docs/design.md §5.4) */
void ident_open(int sys);                 /* databases, packs, cache of sys */
void ident_quick(glist_t *l, int i);      /* name match / cached CRC / guess
					     from the name (no I/O but the
					     database's name reads) */
int ident_code(glist_t *l, int i);        /* where the name said nothing: the code
					     in the header (4 KiB of the card);
					     1 when it looked */
void ident_loaded(const glist_t *l);      /* the list is complete and sorted: go
					     on with a hash begun before */
/* Background work, nearest the cursor first, charged to *budget (bytes
 * of ROM read; a stat or a zip directory read costs a fixed amount): the
 * caller gives L_IDENT_BYTES_PER_FRAME per frame and calls again while
 * budget remains.  Returns the index of a game whose identification
 * finished (its title may have changed), -1 when the budget or the time
 * guard ran out first, -2 when nothing is left. */
int ident_step(glist_t *l, int sel, int top, uint32_t *budget);
int ident_pending(const glist_t *l);
/* 1 when game i's art can be decided: identified, or nothing to wait for */
int ident_final(const glist_t *l, int i);
/* the art pack image of game i, or -1; *pak gets its pack */
int ident_pack_image(const glist_t *l, int i, const frog_pak_t **pak);
int ident_pack_no(const frog_pak_t *pak);  /* 0, or 1: the sibling system's */
/* canonical No-Intro name of a KNOWN game (for tags); 0 or -errno */
int ident_name(const glist_t *l, int i, char *out, size_t n);
void ident_init(void);                    /* once, at the start */
/* Write the identity cache if it changed (A/B, power-cut safe).  A child does
 * it: this returns at once, 1 when it was started (or, without a child,
 * written), 0 when there is nothing to do or the last one still runs (then
 * ident_dirty() stays), or a negative errno. */
int ident_flush(const glist_t *l);
int ident_dirty(void);
int ident_writing(void);                  /* 1 while the child writes */
/* 1 while the child writes and nobody else can look up a name on the card: the
 * first write makes the folder, and on a nearly full card FAT searches long for
 * a free place for it */
int ident_card_busy(void);
int ident_write_wait(void);               /* until it is done; 0 or -errno */
void art_stats(unsigned *decodes, unsigned *evictions, unsigned *used);

/* uidat.c: ui.dat cursor memory (A/B container, kind UI) */
#define L_KEY_MAX 128
typedef struct {
	int last; /* row id (FROG_SYS_* or L_SYS_BENCH), -1 none */
	struct {
		uint32_t index;
		uint32_t hash; /* uidat_hash() of the key when the file does not
				  have the key itself (key[0] == 0); 0 none */
		char key[L_KEY_MAX];
	} per[L_SLOTS];
} uimem_t;
void uidat_load(uimem_t *u);
int uidat_save(const uimem_t *u);
uint32_t uidat_hash(const char *key); /* 0 for "" */

/* ui.c: drawing */
typedef struct {
	int id, count;
} sysrow_t;

void ui_header(frog_canvas_t *c, const char *title, const char *pos, const frog_batt_t *b);
/* rows top.. of the list, L_SYS_ROWS at most */
void ui_systems(frog_canvas_t *c, const sysrow_t *rows, int nrows, int top, int sel);
void ui_list_rows(frog_canvas_t *c, const glist_t *l, int top, int sel, int text_w, int width,
		  int marquee_px);
void ui_list_row(frog_canvas_t *c, const glist_t *l, int top, int sel, int text_w, int width,
		 int marquee_px);
/* img: the art; else placeholder != 0: the neutral panel (art not known
 * yet, system icon placeholder); else the name panel */
void ui_art(frog_canvas_t *c, const uint16_t *img, const char *name, int placeholder, int sys);
/* the button-hint footer: pairs of button letter and label */
void ui_footer(frog_canvas_t *c, const char *const *hints, int n);
/* centred lines on the screen below y0 */
void ui_message(frog_canvas_t *c, int y0, const char *const *lines, const int *fonts,
		const uint16_t *colors, int n);
void ui_loading(frog_canvas_t *c, const char *title, const char *name);
void ui_toast(frog_canvas_t *c, const char *text, int avoid_y0, int avoid_y1);
int ui_wrap(const char *s, int max_glyphs, int max_lines, int starts[], int lens[]);
int ui_marquee_px(const char *s, int text_w, uint64_t rest_us);
/* The first rest time > rest_us at which ui_marquee_px() returns another
 * value; UINT64_MAX when it never changes again (the name fits). */
uint64_t ui_marquee_next(const char *s, int text_w, uint64_t rest_us);

/* icons.c */
#define L_ICON 24
void icon_draw(frog_canvas_t *c, int x, int y, int id);

/* Exit status -> toast text (docs/design.md §5.3, frog_sys.h table); NULL: none. */
const char *launcher_toast_for(int wait_status);
const char *launcher_bench_toast_for(int wait_status);

#ifdef FROG_HOST
/* hostio.c: the FROG_HOST test runner (scripted input, virtual clock,
 * screenshots, heap and fd accounting).  Not in the device binary. */
void host_init(void);
int host_vclock(void);
uint64_t host_now(void);
void host_set_now(uint64_t t);
uint64_t host_write_us(void); /* FROG_LAUNCHER_WRITE_US: how long the cache's writer runs */
uint64_t host_folder_us(void); /* FROG_LAUNCHER_FOLDER_US: how long it makes its folder */
void host_look(void); /* the script's next look at the pad, if it has one */
int host_fixed60(void); /* FROG_LAUNCHER_FIXED60=1: the pre-idle 60 Hz loop */
void host_frame_begin(uint64_t frame);
int host_frame_end(uint64_t frame, const frog_canvas_t *c); /* 1: quit */
void host_before_spawn(const frog_canvas_t *c);
void host_child_returned(void);
void host_cycle_report(unsigned launches);
void host_decode_begin(void);
void host_decode_end(void);
void host_snd_init(void); /* the sound device's stand-in, logged */
void host_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* libfrog's FROG_HOST backlight stand-in (lib/src/frog_test_hooks.h) */
int frog_host_backlight_state(void);
#endif

#endif
