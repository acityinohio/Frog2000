/* SPDX-License-Identifier: MIT
 *
 * frog2000-launcher: the resident Frog2000 menu (docs/design.md §5).
 *
 *   SYSTEMS  -> A -> GAME LIST (box art) -> A -> player (vfork + execve)
 *            -> A on "Benchmark" -> BENCHMARK list -> A -> frogbench-run
 *
 * Main loop on a 60 Hz frame grid (frame k at t0 + k * 16.67 ms,
 * CLOCK_MONOTONIC): frog_pad_scan, frog_repeat_step, frog_batt_tick,
 * handle_input, update, draw only if something changed (input, marquee
 * pixel, art arrival, battery display, toast end), then sleep to the next
 * frame the loop must run (a frame that ran late rebases the grid instead
 * of bursting; so does a player run).
 *
 * Pacing (launcher.h L_IDLE_SCAN_HZ, L_HOLDOVER_US).  The pad is polled
 * MMIO with nothing to block on, so the loop chooses which grid frames to
 * wake for:
 *   ACTIVE  every frame (60 Hz scans, exactly the old loop) while any
 *           button is held, while box art is decoding (one unit per frame),
 *           and for 1 s after the last input edge (press, release, repeat
 *           event), launcher start or player return;
 *   IDLE    otherwise: the first frame at or after the earliest of the
 *           next marquee pixel change (ui_marquee_next(): none during the
 *           1 s end pauses or when the name fits), the 120 ms art rest,
 *           the toast end, the next battery sample (frog_batt's 100 ms
 *           grid), the 10 s battery marker and the framebuffer retry, but
 *           never more than L_FPS / L_IDLE_SCAN_HZ = 3 frames (50 ms) after
 *           the previous wake, which also scans the pad.
 * Every wake scans the pad.  Every timed change is processed on the first
 * grid frame at or after its time, as the 60 Hz loop did, so the screen
 * (marquee pixel positions, toast end, art, battery icon, the battery
 * filter's samples) is the same at every instant; only frames on which
 * nothing could change are skipped.  The battery samples (6 frames apart)
 * phase-lock with the 3-frame idle scans, so a static screen wakes 20
 * times a second (QEMU, systems screen: 40.4 ctxt/s and 40.6 timer IRQ/s;
 * the fixed 60 Hz loop: 120.3 and 120.8).  The marquee steps 30 px/s,
 * every second frame, so it wakes 30 times a second while it scrolls (up
 * to 40 with the battery samples that fall between) and 20 during its
 * 1 s pauses; a list without a marquee wakes 20 times a second.
 * Hold-over: it restarts on every input edge (press, release, repeat
 * event), at launcher start and at a player return (the person has just
 * been pressing buttons, and a quick second press or a release-then-press
 * should be seen at 60 Hz).  It deliberately does not restart on timed
 * screen changes (toast end, art arrival, marquee pixel, battery icon):
 * they say nothing about input coming, they already land on their exact
 * frame through the deadlines above, so 60 Hz would draw nothing
 * different, and a marquee changing every second frame would otherwise
 * keep the loop ACTIVE for as long as it scrolls.
 * Input: frog_pad_scan confirms a changed raw value with an immediate
 * second scan, so a press counts on the first scan that sees it.  Out of
 * IDLE that is at most about 50 ms late (3 frames), plus the wake latency
 * of the sleep, plus contact bounce: if the confirm scan lands in the
 * bounce, the press is confirmed one idle scan (50 ms) later.  Likewise
 * any press of about 50 ms or more is seen (in ACTIVE, of 16.7 ms or
 * more).  Out of IDLE, presses shorter than about 50 ms may be missed (a
 * press and its release between two idle scans are never seen), and two
 * buttons pressed 1-2 frames apart (e.g. DOWN then A) can both first show
 * in the same idle scan: they are one event mask, handle_input gives A
 * (and B) precedence over the moves, so A acts on the entry the cursor
 * was on and the DOWN move is dropped (the 60 Hz loop would move first).
 * The first press switches to ACTIVE at once; menu auto-repeat (300 ms,
 * then 15 Hz) only runs while held, i.e. in ACTIVE, unchanged.
 *
 * While a list opens the loop stands still, on a slow card for a second or
 * more; the pad is read all the same and the presses are used afterwards
 * ("buttons while a list opens" below).
 *
 * Menu tick (docs/design.md §5 "Menu tick", frog_tick.h): every step of the
 * highlight that moves it ticks; opening a list and going back tick a
 * little higher and lower.  The device is opened in a quiet frame and
 * stays prepared (engine and amplifier off, as in the pause menu); the
 * stream runs from the first tick until 2 s after the last, one wake
 * each for the check and the stop.  Closed before a player starts, at a
 * low battery; never opened after an L+R start or on the message screens.
 *
 * Launch protocol (§5.3): stop the tick -> loading card -> the identity
 * cache's writer is done -> ui.dat (A/B, synchronous, not at CUTOFF) ->
 * close the sound device -> frog_fb_close() -> frog_mem_exec_prepare (no free block for the player's
 * image even after dropping the page cache: no execve, the FROG_EXIT_NOMEM
 * toast) -> vfork + execve (the child only calls execve and _exit(127)) ->
 * waitpid -> empty /tmp/frog2000 -> frog_fb_open() -> frog_pad_open() ->
 * frog_batt_init(no seed) -> frog_repeat_reset(held) ->
 * redraw on the same game, with the toast of the exit status.
 *
 * Markers (frog_mark, debug cards only):
 *   launcher start t_ms=<ms> / launcher first-frame t_ms=<ms>
 *     hdr=<level>/<bars> batt=<level>/<bars>  (the battery icon in the
 *     presented header, and the module's state then: equal)
 *   launcher splash-hold lit_t_ms=<ms> waited_ms=<ms>  (the first launcher
 *     of a boot only: the boot splash was lit at lit_t_ms, the first
 *     present waited until lit + L_SPLASH_HOLD_US; splash_hold())
 *   launcher splash t_ms=<ms> lit_by=<screen|launcher|previous-launcher>
 *   launcher splash none: the screen did not start the display
 *   bootlog: written bytes=<n> text=<n> | write failed errno=<e> |
 *     skipped (<why>) | deferred (battery cutoff)
 *   screen=systems sel=<id|bench|none> [msg=no-games|sd-not-readable]
 *   screen=games sys=<id> sel=<idx> key="<key>" art=<loaded|missing|pending>
 *     title="<display title>"
 *   list open sys=<id> ms=<n> longest_ms=<n> kept=<n>  (from the press until the
 *     list was on the screen, the longest time in it without a look at the
 *     pad, the presses that wait)
 *   ident open sys=<id> db=<0|1>,<0|1> pak=<0|1>,<0|1> cache=<n>
 *   ident sys=<id> key="<key>" crc=<hex> full=<hex> id=<known|unknown>
 *   idcache load|write begin|write end ... (ident.c; a child writes, the
 *     end is when the loop has its result)
 *   titles sorted sys=<id> n=<n>   (the list was sorted again after the
 *     background identification changed titles)
 *   screen=bench sel=<idx> key="<job>"
 *   launch sys=<id> core=<core> rom="<path>"     launch bench job="<path>"
 *   player exit status=<n> | player exit signal=<n>   (bench exit ...)
 *   toast text="<text>"
 *   tick open rc=<0|-errno>[ stage=<where>] | tick close   (the menu
 *     tick's sound device)
 *   batt raw=<r> filt=<q8> pct=<p> bars=<b> level=<L> acked=<a> unacked=<u>
 *     (every 10 s)
 */
#define _GNU_SOURCE
#include "launcher.h"
#include "frog_fb.h"
#include "frog_hw.h"
#include "frog_screen.h"
#include "frog_snd.h"
#include "frog_tick.h"
#include "frog_zip.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

#ifdef FROG_HOST
/* frog2000-init writes /run/frog2000-sd-failed; host runs use their own tmp. */
#define L_SD_FAIL_FLAG FROG_TMP_DIR "/frog2000-sd-failed"
#else
#define L_SD_FAIL_FLAG FROG_SD_FAIL_FLAG
#endif
/* sf2000-screen writes the time it lit the boot splash (os/screen
 * patch, CLOCK_MONOTONIC microseconds, before its ready flag). */
#ifdef FROG_HOST
#define L_SPLASH_LIT_FLAG FROG_TMP_DIR "/frog2000-splash-lit"
#else
#define L_SPLASH_LIT_FLAG "/run/frog2000-splash-lit"
#endif

enum { SCR_SYSTEMS, SCR_GAMES, SCR_BENCH, SCR_NOGAMES, SCR_SDFAIL };
enum { D_ALL = 1, D_HEADER = 2, D_ROW = 4, D_ART = 8 };

static uint16_t frame_px[FROG_SCREEN_W * FROG_SCREEN_H];
static frog_canvas_t cv = { frame_px, FROG_SCREEN_W, FROG_SCREEN_H, FROG_SCREEN_W };

static struct {
	int screen;
	sysrow_t rows[L_ROWS_MAX];
	int dev, nrows, sys_sel, sys_top;
	glist_t *list;
	int sel, top;
	uint64_t now, rest_since;
	frog_batt_t batt;
	frog_repeat_t rep;
	uimem_t ui;
	const char *toast;
	uint64_t toast_until;
	int marquee_px;
	int dirty;
	int hdr_valid, hdr_level, hdr_bars;
	char last_mark[640];
	int fb_ok;
	uint64_t fb_retry_at, batt_mark_at;
	unsigned launches;
	uint64_t frames; /* grid frame of this iteration (FROG_HOST script clock) */
	int input_this_frame;
	uint32_t held_prev;
	uint64_t active_until; /* ACTIVE pacing until then (input hold-over) */
	int art_idle;          /* art_step() found nothing to do since the last move */
	int ident_busy;        /* background identification work is queued */
	int step;              /* the last cursor step in a list (the direction of travel) */
	int titles_changed;    /* titles changed since the list was last sorted */
	uint64_t idcache_at;   /* write the identity cache by then (while dirty) */
	struct frog_pcm pcm;   /* the menu tick's device, fd -1: closed */
	struct frog_tick tick;
	uint64_t tick_at;      /* open the device from then on; 0: never */
} L;

/* ---- clock ---- */

static uint64_t now_us(void)
{
#ifdef FROG_HOST
	if (host_vclock())
		return host_now();
#endif
	return frog_now_us();
}

static void sleep_until(uint64_t t)
{
#ifdef FROG_HOST
	if (host_vclock()) {
		host_set_now(t);
		return;
	}
#endif
	frog_sleep_until_us(t);
}

/* ---- exit status -> toast (frog_sys.h table) ---- */

const char *launcher_toast_for(int st)
{
	if (!WIFEXITED(st))
		return "The emulator crashed";
	switch (WEXITSTATUS(st)) {
	case FROG_EXIT_OK:
		return NULL;
	case FROG_EXIT_LOADFAIL:
		return "Could not load this game";
	case FROG_EXIT_INITFAIL:
		return "Emulator failed to start";
	case FROG_EXIT_HANG:
		return "The game stopped responding";
	case FROG_EXIT_NOMEM:
		return "Not enough memory to load this game";
	case FROG_EXIT_EXECFAIL:
		return "Emulator missing";
	default:
		return "The emulator crashed";
	}
}

const char *launcher_bench_toast_for(int st)
{
	if (!WIFEXITED(st))
		return "The benchmark crashed";
	if (WEXITSTATUS(st) == 0)
		return NULL;
	if (WEXITSTATUS(st) == FROG_EXIT_EXECFAIL)
		return "frogbench-run missing";
	return "The benchmark failed";
}

/* ---- presentation ---- */

static void present_rows(int y0, int h)
{
	if (!L.fb_ok)
		return;
	if (y0 <= 0 && h >= FROG_SCREEN_H)
		(void)frog_fb_present(frame_px);
	else
		(void)frog_fb_present_rows(frame_px, y0, h);
}

static const char *level_name(frog_batt_level_t l)
{
	switch (l) {
	case FROG_BATT_OK:
		return "ok";
	case FROG_BATT_LOW:
		return "low";
	case FROG_BATT_CRITICAL:
		return "critical";
	case FROG_BATT_CUTOFF:
		return "cutoff";
	default:
		return "unknown";
	}
}

static int text_w_of_screen(void)
{
	return L.screen == SCR_BENCH ? L_BENCH_TEXT_W : L_LIST_TEXT_W;
}

static int width_of_screen(void)
{
	return L.screen == SCR_BENCH ? FROG_SCREEN_W : L_LIST_W;
}

static const char *sel_name(void)
{
	return L.list->n ? game_disp(L.list, L.sel) : "";
}

static const uint16_t *current_art(void)
{
	const game_t *g;

	if (L.screen != SCR_GAMES || !L.list->n)
		return NULL;
	g = &L.list->g[L.sel];
	return g->art == ART_FILE || g->art == ART_PACK ? art_get(game_id(L.list, L.sel)) : NULL;
}

static void show_toast(const char *text) /* NULL: none */
{
	L.toast = text;
	if (!text)
		return;
	L.toast_until = L.now + L_TOAST_US;
	frog_mark("toast text=\"%s\"", text);
}

/* No image: the name panel only once it is certain there is no art; until
 * then the neutral placeholder, so text is never replaced by a picture. */
static int art_placeholder(void)
{
	const game_t *g = &L.list->g[L.sel];

	return g->art != ART_NONE && g->art != ART_BAD;
}

static void draw_art(void)
{
	ui_art(&cv, current_art(), sel_name(), art_placeholder(), L.list->sys);
}

static void draw_header(void)
{
	char pos[32];

	switch (L.screen) {
	case SCR_GAMES:
	case SCR_BENCH:
		snprintf(pos, sizeof(pos), "%d/%d", L.list->n ? L.sel + 1 : 0, L.list->n);
		ui_header(&cv, L.screen == SCR_BENCH ? "Benchmark" : frog_systems[L.list->sys].title, pos,
			  &L.batt);
		break;
	default:
		/* the cursor's place when there are more rows than fit */
		snprintf(pos, sizeof(pos), "%d/%d", L.sys_sel + 1, L.nrows);
		ui_header(&cv, "Frog2000", L.screen == SCR_SYSTEMS && L.nrows > L_SYS_ROWS ? pos : NULL,
			  &L.batt);
		break;
	}
#ifdef FROG_HOST
	{
		static int logged = -1;
		int v = L.batt.valid << 8 | (int)L.batt.level << 4 | L.batt.bars;

		if (v != logged)
			host_log("header batt valid=%d level=%s bars=%d pct=%d", L.batt.valid,
				 level_name(L.batt.level), L.batt.bars, L.batt.percent);
		logged = v;
	}
#endif
	L.hdr_valid = L.batt.valid;
	L.hdr_level = (int)L.batt.level;
	L.hdr_bars = L.batt.bars;
}

/* The rows of SYSTEMS that are seen: they move only when the cursor would
 * leave them. */
static void fix_sys_top(void)
{
	if (L.sys_sel < L.sys_top)
		L.sys_top = L.sys_sel;
	else if (L.sys_sel >= L.sys_top + L_SYS_ROWS)
		L.sys_top = L.sys_sel - (L_SYS_ROWS - 1);
}

static void draw_all(void)
{
	static const char *const nogames[] = { "No games yet.",
					       "On a computer, make a folder \"rom\" on",
					       "the SD card. In it, make one folder",
					       "per system and put the games there:",
					       "gb gbc gba nes snes genesis sms gg pce" };
	static const int nogames_f[] = { FROG_FONT_12x24, FROG_FONT_8x16, FROG_FONT_8x16, FROG_FONT_8x16,
					  FROG_FONT_8x16 };
	static const uint16_t nogames_c[] = { FROG_C_TEXT, FROG_C_DIM, FROG_C_DIM, FROG_C_DIM,
					       FROG_C_ACCENT };
	static const char *const sdfail[] = { "SD card not readable.",
					      "Turn the console off and on again." };
	static const int sdfail_f[] = { FROG_FONT_12x24, FROG_FONT_8x16 };
	static const uint16_t sdfail_c[] = { FROG_C_TEXT, FROG_C_DIM };
	static const char *const hint_sys[] = { "A", "Open" };
	static const char *const hint_games[] = { "A", "Play", "B", "Back" };
	static const char *const hint_bench[] = { "A", "Run", "B", "Back" };

	frog_fill(&cv, 0, L_HEADER_H, FROG_SCREEN_W, FROG_SCREEN_H - L_HEADER_H, FROG_C_BG);
	draw_header();
	switch (L.screen) {
	case SCR_SYSTEMS:
		fix_sys_top();
		ui_systems(&cv, L.rows, L.nrows, L.sys_top, L.sys_sel);
		/* a new card: only the Benchmark row */
		if (L.nrows == 1 && L.rows[0].id == L_SYS_BENCH)
			ui_message(&cv, L_SYS_Y0 + L_SYS_ROW_H, nogames, nogames_f, nogames_c, 5);
		ui_footer(&cv, hint_sys, 2);
		break;
	case SCR_GAMES:
		ui_list_rows(&cv, L.list, L.top, L.sel, L_LIST_TEXT_W, L_LIST_W, L.marquee_px);
		if (L.list->n)
			draw_art();
		ui_footer(&cv, hint_games, 4);
		break;
	case SCR_BENCH:
		ui_list_rows(&cv, L.list, L.top, L.sel, L_BENCH_TEXT_W, FROG_SCREEN_W, L.marquee_px);
		ui_footer(&cv, hint_bench, 4);
		break;
	case SCR_NOGAMES:
		ui_message(&cv, L_HEADER_H, nogames, nogames_f, nogames_c, 5);
		break;
	case SCR_SDFAIL:
		ui_message(&cv, L_HEADER_H, sdfail, sdfail_f, sdfail_c, 2);
		break;
	}
	if (L.toast) {
		int y0 = 0, y1 = 0;

		if ((L.screen == SCR_GAMES || L.screen == SCR_BENCH) && L.list->n) {
			y0 = L_LIST_Y0 + (L.sel - L.top) * L_LIST_ROW_H;
			y1 = y0 + L_LIST_ROW_H;
		}
		ui_toast(&cv, L.toast, y0, y1);
	}
}

static void draw(void)
{
	int y0 = FROG_SCREEN_H, y1 = 0;

	if (!L.dirty)
		return;
	if ((L.dirty & D_ALL) || L.toast) {
		draw_all();
		present_rows(0, FROG_SCREEN_H);
		L.dirty = 0;
		return;
	}
	if (L.dirty & D_HEADER) {
		draw_header();
		y0 = 0;
		y1 = L_HEADER_H;
	}
	if ((L.dirty & D_ROW) && (L.screen == SCR_GAMES || L.screen == SCR_BENCH)) {
		int y = L_LIST_Y0 + (L.sel - L.top) * L_LIST_ROW_H;

		ui_list_row(&cv, L.list, L.top, L.sel, text_w_of_screen(), width_of_screen(), L.marquee_px);
		if (y < y0)
			y0 = y;
		if (y + L_LIST_ROW_H > y1)
			y1 = y + L_LIST_ROW_H;
	}
	if ((L.dirty & D_ART) && L.screen == SCR_GAMES && L.list->n) {
		draw_art();
		if (L_ART_Y < y0)
			y0 = L_ART_Y;
		if (L_ART_Y + L_ART_H > y1)
			y1 = L_ART_Y + L_ART_H;
	}
	if (y1 > y0)
		present_rows(y0, y1 - y0);
	L.dirty = 0;
}

/* ---- markers ---- */

static const char *art_state(void)
{
	const game_t *g = &L.list->g[L.sel];

	if (g->art == ART_NONE || g->art == ART_BAD)
		return "missing";
	if ((g->art == ART_FILE || g->art == ART_PACK) && art_has(game_id(L.list, L.sel)))
		return "loaded";
	return "pending";
}

static void mark_screen(void)
{
	char m[sizeof(L.last_mark)], key[L_KEY_MAX];

	/* release cards: no frog2000-debug flag, no per-frame formatting */
	if (!frog_debug_enabled())
		return;
	switch (L.screen) {
	case SCR_SYSTEMS:
		snprintf(m, sizeof(m), "screen=systems sel=%s",
			 L.rows[L.sys_sel].id == L_SYS_BENCH ? "bench" : frog_systems[L.rows[L.sys_sel].id].id);
		break;
	case SCR_GAMES:
		if (!L.list->n) {
			snprintf(m, sizeof(m), "screen=games sys=%s sel=0 key=\"\" art=missing",
				 frog_systems[L.list->sys].id);
			break;
		}
		game_key(L.list, L.sel, key, sizeof(key));
		snprintf(m, sizeof(m), "screen=games sys=%s sel=%d key=\"%s\" art=%s title=\"%s\"",
			 frog_systems[L.list->sys].id, L.sel, key, art_state(), sel_name());
		break;
	case SCR_BENCH:
		key[0] = 0;
		if (L.list->n)
			game_key(L.list, L.sel, key, sizeof(key));
		snprintf(m, sizeof(m), "screen=bench sel=%d key=\"%s\"", L.sel, key);
		break;
	case SCR_NOGAMES:
		snprintf(m, sizeof(m), "screen=systems sel=none msg=no-games");
		break;
	default:
		snprintf(m, sizeof(m), "screen=systems sel=none msg=sd-not-readable");
		break;
	}
	if (strcmp(m, L.last_mark) != 0) {
		memcpy(L.last_mark, m, sizeof(m));
#ifdef FROG_HOST
		host_log("at frame=%llu t_us=%llu top=%d", (unsigned long long)L.frames,
			 (unsigned long long)L.now, L.top);
#endif
		frog_mark("%s", m);
	}
}

static void mark_batt(void)
{
	frog_mark("batt raw=%d filt=%u pct=%d bars=%d level=%s acked=%u unacked=%u", L.batt.raw_last,
		  (unsigned)L.batt.filt_q8, L.batt.percent, L.batt.bars, level_name(L.batt.level),
		  (unsigned)L.batt.n_acked, (unsigned)L.batt.n_unacked);
}

/* ---- cursor ---- */

static void fix_top(int center)
{
	int n = L.list->n, max_top = n > L_LIST_ROWS ? n - L_LIST_ROWS : 0;

	if (center)
		L.top = L.sel - L_LIST_ROWS / 2;
	else if (L.sel < L.top)
		L.top = L.sel;
	else if (L.sel >= L.top + L_LIST_ROWS)
		L.top = L.sel - (L_LIST_ROWS - 1);
	if (L.top > max_top)
		L.top = max_top;
	if (L.top < 0)
		L.top = 0;
}

/* ---- box art (docs/design.md §5.2) ---- */

/* Decide where game i's art comes from, when it can be decided: a user
 * file in rom/<sys>/art/ (looked for once), else, once the game is
 * identified, the art pack, else none.  Stays ART_UNKNOWN while the
 * identification is pending. */
static void art_resolve(int i)
{
	glist_t *l = L.list;
	game_t *g = &l->g[i];
	const frog_pak_t *pak = NULL;
	int img;

	if (g->art != ART_UNKNOWN)
		return;
	if (!g->artchk) {
		char key[FROG_PATH_MAX], path[FROG_PATH_MAX];

		g->artchk = 1;
		if (l->dir_art[g->dir]) {
			game_key(l, i, key, sizeof(key));
			if (frog_art_path(l->sys, l->dirs[g->dir], key, path, sizeof(path)) == 0) {
				g->art = ART_FILE;
				return;
			}
		}
	}
	if (!ident_final(l, i))
		return;
	img = ident_pack_image(l, i, &pak);
	if (img >= 0) {
		g->art = ART_PACK;
		g->pimg = img;
		g->pdb = (uint8_t)ident_pack_no(pak);
	} else {
		g->art = ART_NONE;
	}
}

/* Game i was identified (ident.c): 1 when that changes its art.  Nothing is
 * decoded or drawn again when a guessed name was right. */
static int art_recheck(int i)
{
	game_t *g = &L.list->g[i];
	const frog_pak_t *pak = NULL;
	int img;

	if (g->art == ART_UNKNOWN)
		return 1;
	if (g->art != ART_PACK && g->art != ART_NONE)
		return 0;
	img = ident_pack_image(L.list, i, &pak);
	if (g->art == ART_NONE ? img < 0 : img == g->pimg && ident_pack_no(pak) == g->pdb)
		return 0;
	if (g->art == ART_PACK)
		art_forget(game_id(L.list, i));
	g->art = ART_UNKNOWN;
	return 1;
}

/* A user's picture is looked up by its name, and while the identity cache's
 * first write makes its folder on a full card, FAT lets nobody look up a name
 * (for seconds, on a slow card): the placeholder until the write is done.
 * Pack images come from a file that is open already. */
static int art_waits(int i)
{
	return L.list->dir_art[L.list->g[i].dir] && ident_writing();
}

/* Decode game i's art if it is not cached: always from a pack (a few ms);
 * from a user file only when allowed (ART_FILE_SMALL: up to
 * L_ART_SYNC_FILE_MAX, ART_FILE_ANY: any size).  Returns 1 if a decode
 * ran. */
enum { ART_PACK_ONLY = 0, ART_FILE_SMALL, ART_FILE_ANY };
static int art_load(int i, int allow_file)
{
	glist_t *l = L.list;
	game_t *g = &l->g[i];
	uint64_t id = game_id(l, i);
	uint32_t us = 0;
	int r;

	if (art_waits(i))
		return 0;
	art_resolve(i);
	if ((g->art != ART_FILE && g->art != ART_PACK) || art_has(id))
		return 0;
	if (g->art == ART_PACK) {
		const frog_pak_t *pak = NULL;
		int img = ident_pack_image(l, i, &pak);

		r = img >= 0 && pak ? art_decode_pack(id, pak, img, &us) : -ENOENT;
	} else {
		char key[FROG_PATH_MAX], path[FROG_PATH_MAX];
		struct stat st;

		game_key(l, i, key, sizeof(key));
		if (frog_art_path(l->sys, l->dirs[g->dir], key, path, sizeof(path))) {
			g->art = ART_UNKNOWN; /* gone: look at the pack */
			art_resolve(i);
			return 0;
		}
		if (allow_file == ART_PACK_ONLY)
			return 0;
		if (allow_file == ART_FILE_SMALL &&
		    (stat(path, &st) < 0 || (uint64_t)st.st_size > L_ART_SYNC_FILE_MAX))
			return 0;
		r = art_decode(id, path, &us);
#ifdef FROG_HOST
		host_log("art decode idx=%d sel=%d r=%d us=%u frame=%llu path=%s", i, L.sel, r,
			 (unsigned)us, (unsigned long long)L.frames, path);
#endif
	}
#ifdef FROG_HOST
	if (g->art == ART_PACK)
		host_log("art pack idx=%d sel=%d img=%d r=%d frame=%llu", i, L.sel, g->pimg, r,
			 (unsigned long long)L.frames);
#endif
	if (r) {
		frog_mark("art decode failed err=%d", r);
		g->art = ART_BAD;
	}
	return 1;
}

static void moved(void)
{
	L.rest_since = L.now;
	L.marquee_px = -1;
	L.art_idle = 0;
	L.dirty |= D_ALL;
	/* the art of the new entry for the same frame, when it is quick */
	if (L.screen == SCR_GAMES && L.list->n)
		(void)art_load(L.sel, ART_PACK_ONLY);
}

static int slot_of_list(void)
{
	return L.screen == SCR_BENCH ? L_SYS_BENCH : L.list->sys;
}

static void remember_cursor(void)
{
	int slot = slot_of_list();

	if (!L.list->n)
		return;
	L.ui.per[slot].index = (uint32_t)L.sel;
	game_key(L.list, L.sel, L.ui.per[slot].key, L_KEY_MAX);
}

static int restore_sel(int slot)
{
	const char *want = L.ui.per[slot].key;
	/* uidat_load() keeps indexes below L_MAX_GAMES; clamp again so a bad
	 * value can never become a negative or out-of-range cursor. */
	long idx = L.ui.per[slot].index < L_MAX_GAMES ? (long)L.ui.per[slot].index : L_MAX_GAMES - 1;
	uint32_t hash = want[0] ? 0 : L.ui.per[slot].hash;
	int i, best = -1;

	if (!L.list->n)
		return 0;
	if (want[0] || hash) {
		char key[L_KEY_MAX];

		for (i = 0; i < L.list->n; i++) {
			game_key(L.list, i, key, sizeof(key));
			if ((hash ? uidat_hash(key) == hash : strcmp(key, want) == 0) &&
			    (best < 0 || labs(i - idx) < labs(best - idx)))
				best = i;
		}
	}
	if (best >= 0)
		return best;
	return idx >= 0 && idx < L.list->n ? (int)idx : L.list->n - 1;
}

/* host tests: the list as shown (at open, and again once identified) */
static void log_list(int id, const char *when)
{
#ifdef FROG_HOST
	char path[FROG_PATH_MAX];
	int i;

	host_log("list sys=%s n=%d truncated=%d %s", id == L_SYS_BENCH ? "bench" : frog_systems[id].id,
		 L.list->n, L.list->truncated, when);
	for (i = 0; i < L.list->n; i++) {
		game_path(L.list, i, path, sizeof(path));
		host_log("item %d disp=\"%s\" path=\"%s\"", i, game_disp(L.list, i), path);
	}
#else
	(void)id;
	(void)when;
#endif
}

/* ---- buttons while a list opens (docs/design.md §5.1) ----
 *
 * The folder, the title databases and the picture come from the card before a
 * list can be drawn, and all that in one frame of the loop.  So everything that
 * takes a while there calls menu_look(), and the main loop acts on the presses
 * once the list is on the screen, one a frame, in their order.  Only new presses
 * count, no repeats: nobody sees where a held button would lead.  And an A before
 * any other button is the A that opened the list once more, by somebody who saw
 * nothing happen: it does not start a game that they have not seen. */
static struct {
	int on;         /* a list opens */
	int again;      /* since then nothing but A was pressed */
	uint32_t press[L_PRESSES];
	unsigned n;     /* presses that wait */
	uint64_t t0, last_us;
	uint32_t longest_us;
} O;

static void press_keep(uint32_t pressed)
{
	if (pressed && O.n < L_PRESSES)
		O.press[O.n++] = pressed;
}

/* The press the loop acts on now, ev the one of this frame: behind those that
 * wait. */
static uint32_t press_next(uint32_t ev)
{
	if (!O.n)
		return ev;
	press_keep(ev);
	ev = O.press[0];
	memmove(O.press, O.press + 1, --O.n * sizeof(O.press[0]));
	return ev;
}

static void look(uint64_t now)
{
	const uint32_t before = L.rep.prev;
	uint32_t pressed = frog_repeat_step(&L.rep, frog_pad_scan(), now) & ~before;

	if (now - O.last_us > O.longest_us)
		O.longest_us = (uint32_t)(now - O.last_us);
	O.last_us = now;
	if (pressed & ~FROG_BTN_A)
		O.again = 0;
	if (O.again)
		pressed &= ~FROG_BTN_A;
	press_keep(pressed);
}

void menu_look(void)
{
	uint64_t now;

	if (!O.on)
		return;
#ifdef FROG_HOST
	if (host_vclock())
		host_look(); /* lets some time go by */
#endif
	now = now_us();
	if (now - O.last_us >= L_LOOK_US)
		look(now);
}

void menu_wait(void)
{
	sleep_until(now_us() + L_LOOK_US);
	menu_look();
}

static void look_begin(void)
{
	O.on = O.again = 1;
	O.longest_us = 0;
	O.t0 = O.last_us = now_us();
}

/* The list is on the screen: from now on A means the game that is seen. */
static void look_end(void)
{
	look(now_us());
	O.on = 0;
	frog_mark("list open sys=%s ms=%u longest_ms=%u kept=%u",
		  L.list->sys == L_SYS_BENCH ? "bench" : frog_systems[L.list->sys].id,
		  (unsigned)((O.last_us - O.t0) / 1000u), (unsigned)(O.longest_us / 1000u), O.n);
}

static void idcache_flush(void);

static void open_list(int id)
{
	look_begin();
	idcache_flush(); /* identified since the last list was left */
	while (ident_card_busy()) /* the first name looked up would wait as long */
		menu_wait();
	L.step = 1;
	games_load(L.list, id);
	log_list(id, "open");
	L.screen = id == L_SYS_BENCH ? SCR_BENCH : SCR_GAMES;
	/* Omni-Bench is one press away every time; without it the remembered
	 * job, as in the game lists */
	L.sel = bench_omni_first(L.list) ? 0 : restore_sel(id);
	fix_top(1);
	L.ident_busy = id != L_SYS_BENCH && ident_pending(L.list);
	L.titles_changed = 0;
	L.idcache_at = L.now + L_IDCACHE_FLUSH_US;
	if (L.list->truncated) {
		static char msg[48];

		snprintf(msg, sizeof(msg), "Too many games: only %d shown", L.list->n);
		show_toast(msg);
	}
	moved();
	menu_look();
	/* first frame of the list: its art too (a pack image, or a cached or
	 * small user file), never the name first */
	if (L.screen == SCR_GAMES && L.list->n)
		(void)art_load(L.sel, ART_FILE_SMALL);
}

static void idcache_flush(void)
{
	int r;

	if (!ident_dirty())
		return;
	if (L.batt.level == FROG_BATT_CUTOFF) {
		frog_mark("idcache skipped (battery cutoff)");
		return;
	}
	r = ident_flush(L.list); /* a child writes it: no button is missed */
	if (r < 0)
		frog_mark("idcache write failed err=%d", r);
	L.idcache_at = L.now + L_IDCACHE_FLUSH_US;
}

/* Before a player starts: written, and nobody else at the card. */
static void idcache_finish(void)
{
	(void)ident_write_wait();
	idcache_flush();
	(void)ident_write_wait();
}

/* The Benchmark entry is on development cards only: their boot image has the
 * file /etc/frog2000-dev (os/build.sh --dev).  A release image never shows the
 * entry, also when an older card left a /bench folder.  Host builds are
 * development builds unless FROG2000_RELEASE is set. */
static int dev_build(void)
{
#ifdef FROG_HOST
	return !getenv("FROG2000_RELEASE");
#else
	return access("/etc/frog2000-dev", F_OK) == 0;
#endif
}

static void build_rows(void)
{
	int sys, c;

	L.dev = dev_build();
	L.nrows = 0;
	for (sys = 0; sys < FROG_SYS_COUNT; sys++) {
		c = games_count(sys);
		if (c > 0) {
			L.rows[L.nrows].id = sys;
			L.rows[L.nrows].count = c;
			L.nrows++;
		}
	}
	c = L.dev ? games_count(L_SYS_BENCH) : 0;
	if (c > 0) {
		L.rows[L.nrows].id = L_SYS_BENCH;
		L.rows[L.nrows].count = c;
		L.nrows++;
	}
}

/* ---- boot splash ---- */

/* Boot splash (os/README.md "Boot splash").  sf2000-screen lights
 * the splash once the RGB scanout shows it and writes the time to
 * L_SPLASH_LIT_FLAG; frog2000-init writes L_BOOT_FILE before the boot's
 * first launcher starts.  That file is what makes this the boot's first
 * start (the lit flag alone cannot tell a screen that failed from a
 * relaunch); without it (a relaunch after the first menu frame, a return
 * from a player is no start at all, host runs) nothing below happens.
 *
 * First start: right after /dev/fb0 opens, the launcher presents the
 * splash itself (the same picture: frog2000-splash.h is mksplash.py's
 * output, the same RLE the screen decodes, so the panel does not change)
 * and switches the backlight on.  If the screen had lit it, nothing
 * visible happens, but the hold no longer depends on what the screen left
 * on the scanout.  If the screen had not (no flag: the screen failed or
 * never lit it), this is the moment the splash is lit, and the launcher
 * writes the flag itself ("<us> launcher") for a relaunch and frog2000-init's
 * error screen.  Then the start-up work (SD scan, ui.dat, the first
 * frame's drawing) runs, the first menu frame is held until the splash
 * has been lit for L_SPLASH_HOLD_US (never more than that from now,
 * whatever the flag says), presented, and both files are removed: so the
 * splash is never dark-held and is lit for 2 s once per boot.  A launcher
 * that dies during the hold leaves both files: the next one shows the
 * splash again and holds to the same 2 s.  If the screen never handed the
 * display over (no lit flag and the record does not say screen=ready: the
 * screen failed before the RGB scanout ran), nothing the launcher presents
 * reaches the panel: no splash, no hold, the menu at once.  Debug cards
 * also get the boot log (boot_log_write). */
#ifdef FROG_HOST
#define L_BOOT_FILE FROG_TMP_DIR "/frog2000-boot"
#else
#define L_BOOT_FILE "/run/frog2000-boot"
#endif
#define L_BOOT_LOG FROG_SYSTEM_DIR "/frog2000-boot.log"

#include "frog2000-splash.h"

_Static_assert(FROG2000_SPLASH_W == FROG_SCREEN_W && FROG2000_SPLASH_H == FROG_SCREEN_H,
	       "the splash is one full frame");

static struct {
	int first;              /* the boot's first launcher start (L_BOOT_FILE) */
	char init[640];         /* frog2000-init's record, verbatim */
	uint64_t lit_us;        /* when the splash was lit; 0 unknown */
	int lit_by;             /* 0 nobody, 1 sf2000-screen, 2 a launcher */
	int lit_here;           /* this launcher lit it (the fallback) */
	int handoff;            /* the screen started the display (lit or ready) */
	uint64_t start_us, splash_us, hold_from_us, hold_until_us, first_frame_us;
	uint64_t waited_us;
	int splash_shown;
	frog_batt_t batt_seed;  /* the battery state right after frog_batt_init */
	uint64_t log_at;        /* write the boot log then; 0: not (any more) */
	uint64_t log_due_us;    /* when it was first due (log_at moves at CUTOFF) */
	uint32_t c0, c1;        /* CP0 Count at the splash present and the hold end */
	uint64_t m0, m1;        /* CLOCK_MONOTONIC us at the same moments */
} B;

static uint32_t cp0_count(void);

/* mksplash.py's run format, decoded exactly as the screen patch does. */
static void splash_decode(uint16_t *frame)
{
	const uint8_t *p = frog2000_splash_rle;
	const uint8_t *end = frog2000_splash_rle + sizeof(frog2000_splash_rle);
	unsigned run = 0, colour = frog2000_splash_pal[0];
	size_t i;

	for (i = 0; i < (size_t)FROG2000_SPLASH_W * FROG2000_SPLASH_H; i++) {
		if (!run) {
			if (p + 1 < end) {
				unsigned idx = p[0] >> 3;

				run = (((unsigned)p[0] & 7u) << 8 | p[1]) + 1u;
				colour = idx < FROG2000_SPLASH_NPAL ? frog2000_splash_pal[idx] :
								    frog2000_splash_pal[0];
				p += 2;
			} else {
				run = ~0u;
				colour = frog2000_splash_pal[0];
			}
		}
		frame[i] = (uint16_t)colour;
		run--;
	}
}

static ssize_t read_small(const char *path, char *buf, size_t size)
{
	ssize_t n;
	int fd = open(path, O_RDONLY | O_CLOEXEC);

	if (fd < 0)
		return -1;
	n = read(fd, buf, size - 1);
	close(fd);
	buf[n > 0 ? n : 0] = 0;
	return n;
}

/* The lit flag: microseconds, " launcher" after them when a launcher wrote
 * it.  0 when missing or unreadable. */
static uint64_t lit_flag_read(int *by)
{
	char buf[48], *end;
	unsigned long long v;

	*by = 0;
	if (read_small(L_SPLASH_LIT_FLAG, buf, sizeof(buf)) <= 0)
		return 0;
	v = strtoull(buf, &end, 10);
	if (end == buf || !v)
		return 0;
	*by = strstr(end, "launcher") ? 2 : 1;
	return (uint64_t)v;
}

/* At start: is this the boot's first launcher start? */
static void boot_begin(void)
{
	B.start_us = now_us();
	B.first = read_small(L_BOOT_FILE, B.init, sizeof(B.init)) >= 0;
}

/* First start, right after frog_fb_open: the splash as the first present. */
static void splash_show(void)
{
	if (!B.first)
		return;
	B.lit_us = lit_flag_read(&B.lit_by);
	/* the screen wrote the lit flag, or reached its ready flag (RGB
	 * scanout running): only then does a present reach the panel */
	B.handoff = B.lit_us || strstr(B.init, "\nscreen=ready") != NULL;
	if (!B.handoff) {
		frog_mark("launcher splash none: the screen did not start the display");
		return;         /* the menu at once, as before the splash */
	}
	if (!L.fb_ok)
		return;         /* nothing to show it with; hold only a lit one */
	splash_decode(frame_px);
	present_rows(0, FROG_SCREEN_H);
	frog_backlight(1);
	B.splash_us = now_us();
	B.c0 = cp0_count();
	B.m0 = frog_now_us();
	B.splash_shown = 1;
	if (!B.lit_us) {
		char buf[48];
		int fd, n;

		/* the screen did not light it: it is lit now, by us */
		B.lit_us = B.splash_us;
		B.lit_by = 2;
		B.lit_here = 1;
		n = snprintf(buf, sizeof(buf), "%llu launcher\n", (unsigned long long)B.lit_us);
		fd = open(L_SPLASH_LIT_FLAG, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
		if (fd >= 0) {
			(void)!write(fd, buf, (size_t)n);
			close(fd);
		}
	}
	frog_mark("launcher splash t_ms=%llu lit_by=%s", (unsigned long long)(B.splash_us / 1000u),
		  B.lit_here ? "launcher" : B.lit_by == 2 ? "previous-launcher" : "screen");
}

/* Hold the first menu frame until the splash has been lit for
 * L_SPLASH_HOLD_US (never more than that from now).  Returns the time
 * waited (us). */
static uint64_t splash_hold(void)
{
	uint64_t now, until;

	if (!B.first || !B.lit_us)
		return 0;
	now = now_us();
	until = B.lit_us + L_SPLASH_HOLD_US;
	if (until > now + L_SPLASH_HOLD_US)
		until = now + L_SPLASH_HOLD_US;
	B.hold_from_us = now;
	B.hold_until_us = until;
	if (until > now) {
		B.waited_us = until - now;
		/* the battery's start-up runs under the splash (frog_batt's
		 * 100 ms samples): the first menu frame shows its state */
		for (;;) {
			uint64_t t = until;

			frog_batt_tick(&L.batt, now);
			if (L.batt.next_us && L.batt.next_us < t)
				t = L.batt.next_us;
			sleep_until(t);
			now = now_us();
			if (now >= until)
				break;
		}
		frog_batt_tick(&L.batt, now);
	}
	B.c1 = cp0_count();
	B.m1 = frog_now_us();
	frog_mark("launcher splash-hold lit_t_ms=%llu waited_ms=%llu lit_by=%s",
		  (unsigned long long)(B.lit_us / 1000u), (unsigned long long)(B.waited_us / 1000u),
		  B.lit_by == 2 ? "launcher" : "screen");
	return B.waited_us;
}

/* After the first menu frame: the first start is done. */
static void boot_first_frame(void)
{
	B.first_frame_us = now_us();
	if (!B.first)
		return;
	(void)unlink(L_SPLASH_LIT_FLAG);
	(void)unlink(L_BOOT_FILE);
	if (frog_debug_enabled())
		B.log_at = B.log_due_us = B.first_frame_us + L_BOOT_LOG_DELAY_US;
}

/* ---- boot log (debug cards) ---- */

static size_t lprintf(char *buf, size_t size, size_t n, const char *fmt, ...)
	__attribute__((format(printf, 4, 5)));

static size_t lprintf(char *buf, size_t size, size_t n, const char *fmt, ...)
{
	va_list ap;
	int r;

	if (n >= size)
		return n;
	va_start(ap, fmt);
	r = vsnprintf(buf + n, size - n, fmt, ap);
	va_end(ap);
	if (r < 0)
		return n;
	return n + (size_t)r < size ? n + (size_t)r : size;
}

static size_t log_batt(char *buf, size_t size, size_t n, const char *what, const frog_batt_t *b)
{
	return lprintf(buf, size, n,
		       "%s raw=%d filt=%u.%02u pct=%d bars=%d level=%s valid=%d mode=%s samples=%u "
		       "acked=%u unacked=%u misses=%u raw_min=%d raw_max=%d\n",
		       what, b->raw_last, (unsigned)(b->filt_q8 >> 8),
		       (unsigned)((b->filt_q8 & 0xffu) * 100u / 256u), b->percent, b->bars,
		       level_name(b->level), b->valid, b->unacked_mode ? "unacked" : "acked",
		       (unsigned)b->n_samples, (unsigned)b->n_acked, (unsigned)b->n_unacked,
		       (unsigned)b->n_misses, b->raw_min, b->raw_max);
}

/* The start-up fields of the battery module, where it has them. */
static size_t log_batt_startup(char *buf, size_t size, size_t n, const frog_batt_t *b)
{
#ifdef FROG_BATT_RING
	int i;

	/* cold_by_boot: the registers looked warm at the boot's first start;
	 * ring: the last samples, oldest first (after init: its polls) */
	n = lprintf(buf, size, n, "startup cold=%d cold_by_boot=%d in_startup=%d discarded=%u init_us=%u "
		    "jumps=%u ring=", b->cold, b->cold_by_boot, b->startup, (unsigned)b->n_discarded,
		    (unsigned)b->init_us, (unsigned)b->n_jumps);
	for (i = 0; i < b->ring_n && i < FROG_BATT_RING; i++)
		n = lprintf(buf, size, n, "%s%d", i ? "," : "",
			    b->ring[(b->ring_head + FROG_BATT_RING - b->ring_n + i) % FROG_BATT_RING]);
	return lprintf(buf, size, n, "\n");
#else
	(void)buf;
	(void)size;
	(void)b;
	return n;
#endif
}

static unsigned long long ms_of(uint64_t us)
{
	return (unsigned long long)(us / 1000u);
}

#ifndef FROG_HOST
/* frog2k's progress journal (uncached RAM at physical 0x07a00000, the
 * layout of sf2000-screen.c struct progress_log): named marks of the
 * kernel, the stage-2 loader and sf2000-screen.  Read only.  The screen's
 * performance marks (kind 0x40, microseconds since the screen started:
 * screen-panel-init-us, screen-rgb-ready-us, ...) and any abort or failure
 * mark tell where the screen's ~2 s went on the device. */
#define J_BASE 0xa7a00000u
#define J_MAGIC 0x52504653u
#define J_ENTRIES 1024u
#define J_NAME 32u
#define J_MAX 40u

struct j_entry {
	uint32_t seq, kind, value, name_ptr;
	char name[J_NAME];
};

static size_t log_journal(char *buf, size_t size, size_t n)
{
	const volatile uint32_t *hdr = (const volatile uint32_t *)(uintptr_t)J_BASE;
	const volatile struct j_entry *e = (const volatile struct j_entry *)(uintptr_t)(J_BASE + 32u);
	struct j_entry *pick;
	unsigned i, j, np = 0;

	if (hdr[0] != J_MAGIC || hdr[1] != 1u)
		return lprintf(buf, size, n, "journal: none (magic %08x)\n", (unsigned)hdr[0]);
	/* on the heap for the one write: no resident cost on any card */
	pick = malloc(J_MAX * sizeof(*pick));
	if (!pick)
		return lprintf(buf, size, n, "journal: no memory\n");
	for (i = 0; i < J_ENTRIES; i++) {
		struct j_entry x;

		x.seq = e[i].seq;
		x.kind = e[i].kind;
		x.value = e[i].value;
		for (j = 0; j < J_NAME; j++)
			x.name[j] = e[i].name[j];
		x.name[J_NAME - 1] = 0;
		if (!x.seq)
			continue;
		if (x.kind != 0x40u && !strstr(x.name, "abort") && !strstr(x.name, "fail") &&
		    !strstr(x.name, "frog2000") && !strstr(x.name, "handoff-kernel"))
			continue;
		if (np < J_MAX) {
			pick[np++] = x;
		} else {
			/* keep the newest */
			unsigned lo = 0;

			for (j = 1; j < np; j++)
				if (pick[j].seq < pick[lo].seq)
					lo = j;
			if (x.seq > pick[lo].seq)
				pick[lo] = x;
		}
	}
	for (i = 1; i < np; i++)         /* by seq */
		for (j = i; j > 0 && pick[j - 1].seq > pick[j].seq; j--) {
			struct j_entry t = pick[j];

			pick[j] = pick[j - 1];
			pick[j - 1] = t;
		}
	n = lprintf(buf, size, n, "seq=%u selected=%u (performance marks in us, others in hex)\n",
		    (unsigned)hdr[2], np);
	for (i = 0; i < np; i++)
		n = lprintf(buf, size, n, pick[i].kind == 0x40u ? "%s=%u\n" : "%s=0x%08x\n",
			    pick[i].name, (unsigned)pick[i].value);
	free(pick);
	return n;
}

#endif

static uint32_t cp0_count(void)
{
#ifdef FROG_HOST
	return 0;
#else
	uint32_t v;

	/* frog2000 programs run in kernel mode on this NOMMU kernel (they map
	 * KSEG1 MMIO directly), so Count is readable */
	__asm__ volatile("mfc0 %0, $9" : "=r"(v));
	return v;
#endif
}

/* Debug cards only: /system/frog2000-boot.log, a fixed-size text file
 * (L_BOOT_LOG_BYTES, padded with spaces and one final newline, so an
 * editor shows the text and no page of blank lines) rewritten in place with one
 * pwrite and fdatasync.  The launcher never creates, extends or truncates
 * it: the card ships it pre-allocated (os/frog2000-boot.log, written
 * by the PC that unpacks the card zip), and a file that is missing or not
 * exactly L_BOOT_LOG_BYTES is left alone (no log).  So a boot changes only
 * the file's data sectors (no FAT, directory or size update; the mount's
 * lazytime keeps the new mtime in memory), and a power cut can at worst
 * leave a mix of two boots' text in it: creating a file on vfat is not
 * cut-safe (a directory entry can reach the card before its FAT chain,
 * and a later write into it sets the card read-only).  Never written
 * without the flag, and not at battery CUTOFF (the launcher's rule for
 * card writes, as ui.dat and the identity cache): it waits, and goes out
 * once the reading has left CUTOFF (a bogus start-up reading does). */
static void boot_log_write(void)
{
	char *buf;
	size_t n = 0, sz = L_BOOT_LOG_BYTES;
	uint64_t now = now_us();
	struct stat st;
	int fd;

	if (!B.log_at)
		return;
	if (!frog_debug_enabled()) {
		B.log_at = 0;
		return;
	}
	if (L.batt.level == FROG_BATT_CUTOFF) {
		if (B.log_at == B.log_due_us)
			frog_mark("bootlog: deferred (battery cutoff)");
		B.log_at = now + 1000000u;      /* look again in 1 s */
		return;
	}
	B.log_at = 0;
	fd = open(L_BOOT_LOG, O_WRONLY | O_CLOEXEC);   /* never O_CREAT */
	if (fd < 0) {
		frog_mark("bootlog: skipped (no pre-allocated file, errno=%d)", errno);
		return;
	}
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size != (off_t)sz) {
		frog_mark("bootlog: skipped (size %lld, not %u)", (long long)st.st_size, (unsigned)sz);
		close(fd);
		return;
	}
	buf = malloc(sz);       /* debug cards only, for this one write */
	if (!buf) {
		frog_mark("bootlog: skipped (no memory)");
		close(fd);
		return;
	}
	n = lprintf(buf, sz, n, "Frog2000 boot log: written once per boot, %llu ms after the menu "
		    "appeared (or when a game started); each boot overwrites it.\n"
		    "Times: ms since Linux started (CLOCK_MONOTONIC).\n\n",
		    ms_of(now - B.first_frame_us));
	if (now > B.log_due_us + 500000u && B.log_due_us)
		n = lprintf(buf, sz, n, "deferred_ms=%llu (battery at CUTOFF when it was due)\n\n",
			    ms_of(now - B.log_due_us));
	n = lprintf(buf, sz, n, "[frog2000-init]\n%s", B.init);
	if (n && buf[n - 1] != '\n')
		n = lprintf(buf, sz, n, "\n");
	n = lprintf(buf, sz, n, "\n[launcher]\nlauncher_start_ms=%llu\n", ms_of(B.start_us));
	if (B.lit_by == 1)
		n = lprintf(buf, sz, n, "splash_lit_ms=%llu lit_by=sf2000-screen\n", ms_of(B.lit_us));
	else if (B.lit_us)
		n = lprintf(buf, sz, n, "splash_lit_ms=%llu lit_by=%s\n", ms_of(B.lit_us),
			    B.lit_here ? "launcher (fallback: no lit flag from sf2000-screen)" :
					 "an earlier launcher of this boot (fallback)");
	else if (!B.handoff)
		n = lprintf(buf, sz, n, "splash_lit_ms=missing (no lit flag, screen not ready)\n");
	else
		n = lprintf(buf, sz, n, "splash_lit_ms=missing (no lit flag and no framebuffer)\n");
	if (B.splash_shown)
		n = lprintf(buf, sz, n, "splash_present_ms=%llu\n", ms_of(B.splash_us));
	else
		n = lprintf(buf, sz, n, "splash_present_ms=none (%s)\n",
			    B.handoff ? "framebuffer not open" : "the screen did not start the display");
	if (B.hold_from_us)
		n = lprintf(buf, sz, n, "hold_start_ms=%llu hold_end_ms=%llu waited_ms=%llu\n",
			    ms_of(B.hold_from_us), ms_of(B.hold_until_us), ms_of(B.waited_us));
	else
		n = lprintf(buf, sz, n, "hold=none\n");
	n = lprintf(buf, sz, n, "first_frame_ms=%llu screen=%s\n", ms_of(B.first_frame_us),
		    L.screen == SCR_SDFAIL ? "sd-not-readable" :
		    L.screen == SCR_NOGAMES ? "no-games" : "systems");
	if (B.lit_us)
		n = lprintf(buf, sz, n, "splash_seen_ms=%llu\n",
			    ms_of(B.first_frame_us > B.lit_us ? B.first_frame_us - B.lit_us : 0));
	n = lprintf(buf, sz, n, "fallback=%s\n",
		    !B.handoff ? "no splash, no hold: the screen did not start the display" :
		    !B.lit_us ? "no splash (no lit flag, no framebuffer)" :
		    B.lit_here ? "launcher drew and lit the splash, held 2 s from then" :
		    B.lit_by == 2 ? "relaunch: held to the earlier launcher's lit time" :
				    "none (held to the screen's lit time)");
	n = lprintf(buf, sz, n, "\n[battery]\n");
	n = log_batt(buf, sz, n, "seed", &B.batt_seed);
	n = log_batt_startup(buf, sz, n, &B.batt_seed);
	n = lprintf(buf, sz, n, "now_ms=%llu ", ms_of(now));
	n = log_batt(buf, sz, n, "now", &L.batt);
	n = log_batt_startup(buf, sz, n, &L.batt);
#ifndef FROG_HOST
	if (B.m1 > B.m0 + 100000u) {
		/* CP0 Count, read at the splash present and at the hold end (2 s
		 * apart, well inside one wrap): its rate under Linux, and its
		 * value when Linux's clock read 0.  If Count started at 0 at
		 * power-on, count_at_linux_start / rate is the time from power-on
		 * to Linux (boot ROM, stock loader reading BISRV.ASD, frog2k's
		 * loader): a lower bound, as the stages before frog2k's 918 MHz
		 * PLL switch ran Count at most as fast.  It also assumes Count
		 * was not reset by a loader and did not wrap before the splash
		 * (32 bits wrap every 9.36 s at 459 MHz): a negative value means
		 * one of the two happened; a positive one does not rule them out
		 * (a reset shortly before Linux leaves a small positive value). */
		uint64_t dc = (uint32_t)(B.c1 - B.c0);
		uint64_t hz = dc * 1000000u / (B.m1 - B.m0);
		/* integer: hz < 2^31, m0 < 2^32 us (Linux's clock at the splash) */
		uint64_t at0 = (uint64_t)B.c0 - hz * B.m0 / 1000000u;

		n = lprintf(buf, sz, n, "\n[clock]\ncp0_count=%u mono_us=%llu cp0_hz=%llu "
			    "count_at_linux_start=%lld pre_linux_ms_lower_bound=%lld\n",
			    (unsigned)B.c0, (unsigned long long)B.m0, (unsigned long long)hz,
			    (long long)(int64_t)at0,
			    hz ? (long long)((int64_t)at0 * 1000 / (int64_t)hz) : -1LL);
	} else {
		n = lprintf(buf, sz, n, "\n[clock]\nnone (no hold to measure over)\n");
	}
	n = lprintf(buf, sz, n, "\n[journal]\n");
	n = log_journal(buf, sz, n);
#endif
	n = lprintf(buf, sz, n, "--- end ---\n");
	if (n > sz)
		n = sz;
	memset(buf + n, ' ', sz - n);
	if (n < sz)
		buf[sz - 1] = '\n';
	if (pwrite(fd, buf, sz, 0) == (ssize_t)sz && fdatasync(fd) == 0)
		frog_mark("bootlog: written bytes=%u text=%u", (unsigned)sz, (unsigned)n);
	else
		frog_mark("bootlog: write failed errno=%d", errno);
	free(buf);
	close(fd);
}

/* ---- children ---- */

/* ---- menu tick (frog_tick.h) ---- */

#ifdef FROG_HOST
#define L_SAFE_FLAG FROG_SD "/.run-frog2000-safe"
#else
#define L_SAFE_FLAG FROG_SCREEN_SAFE
#endif

static int tick_allowed(void)
{
	return !(L.batt.valid && L.batt.level >= FROG_BATT_LOW);
}

static void tick(int kind)
{
	(void)frog_tick_play(&L.tick, &L.pcm, kind, now_us());
}

/* The device is free when this returns. */
static void tick_close(void)
{
	if (L.pcm.fd < 0)
		return;
	frog_tick_stop(&L.tick, &L.pcm);
	frog_pcm_close(&L.pcm);
	frog_mark("tick close");
}

/* Once per loop: stop the stream in time, open and close the device. */
static void tick_update(void)
{
	int rc;

	frog_tick_run(&L.tick, &L.pcm, L.now);
	if (!tick_allowed()) {
		if (L.pcm.fd >= 0) {
			tick_close();
			L.tick_at = L.now; /* again when it is charged */
		}
		return;
	}
	if (!L.tick_at || L.now < L.tick_at || L.held_prev || L.input_this_frame)
		return;
	L.tick_at = 0;
	if ((L.screen == SCR_NOGAMES || L.screen == SCR_SDFAIL) || access(L_SAFE_FLAG, F_OK) == 0)
		return;
	rc = frog_pcm_open(&L.pcm, L_TICK_RATE);
	if (rc)
		frog_mark("tick open rc=%d stage=%s", rc, L.pcm.stage); /* silent menus */
	else
		frog_mark("tick open rc=0");
	frog_tick_init(&L.tick, 1, now_us());
}

static int spawn_wait(const char *exe, char *const argv[])
{
	pid_t pid, w;
	int st = 0;

	/* debug cards: the boot log goes out before the first child runs */
	if (B.log_at)
		boot_log_write();
	pid = vfork();
	if (pid == 0) {
		/* NOMMU vfork child: shares our memory; execve or _exit only. */
		execve(exe, argv, environ);
		_exit(FROG_EXIT_EXECFAIL);
	}
	if (pid < 0) {
		frog_mark("spawn failed errno=%d", errno);
		return FROG_EXIT_INITFAIL << 8;
	}
	do
		w = waitpid(pid, &st, 0);
	while (w < 0 && errno == EINTR);
	if (w < 0) {
		/* cannot happen (SIGCHLD is not ignored); no status to report */
		frog_mark("waitpid failed errno=%d", errno);
		st = 0;
	}
	return st;
}

static void after_child(int st, int bench)
{
	const char *who = bench ? "bench" : "player";

	if (WIFSIGNALED(st))
		frog_mark("%s exit signal=%d", who, WTERMSIG(st));
	else
		frog_mark("%s exit status=%d", who, WEXITSTATUS(st));
	/* unzipped ROMs and core scratch files a crashed player left in RAM */
	rm_children(FROG_TMP_ROM_DIR);
#ifdef FROG_HOST
	host_child_returned();
#endif
	L.fb_ok = frog_fb_open() == 0;
	if (!L.fb_ok)
		frog_mark("fb: reopen failed");
	(void)frog_pad_open();
	frog_batt_init(&L.batt, 0);
	L.now = now_us();
	frog_repeat_reset(&L.rep, frog_pad_scan());
	show_toast(bench ? launcher_bench_toast_for(st) : launcher_toast_for(st));
	L.launches++;
	O.n = 0; /* pressed before the game */
	L.rest_since = L.now;
	L.marquee_px = -1;
	L.art_idle = 0;
	L.held_prev = L.rep.prev;
	L.active_until = L.now + L_HOLDOVER_US;
	L.tick_at = L.now + L_TICK_OPEN_US;
	L.last_mark[0] = 0; /* report the screen again: back on the same game */
	if (L.screen == SCR_GAMES && L.list->n)
		(void)art_load(L.sel, ART_FILE_SMALL);
	L.dirty = D_ALL;
	draw();
	frog_backlight(1);
#ifdef FROG_HOST
	host_cycle_report(L.launches);
#endif
}

static void loading_card(const char *title, const char *name)
{
	frog_tick_stop(&L.tick, &L.pcm); /* the engine is off when the device is closed */
	L.toast = NULL;
	L.marquee_px = -1;
	draw_all();
	ui_loading(&cv, title, name);
	present_rows(0, FROG_SCREEN_H);
}

static void save_ui(int slot)
{
	int r;

	idcache_finish();
	remember_cursor();
	L.ui.last = slot;
	if (L.batt.level == FROG_BATT_CUTOFF) {
		frog_mark("ui.dat skipped (battery cutoff)");
		return;
	}
	r = uidat_save(&L.ui);
	if (r)
		frog_mark("ui.dat write failed err=%d", r);
}

static void launch_game(void)
{
	static char exe[FROG_PATH_MAX], rom[FROG_PATH_MAX], key[FROG_PATH_MAX];
	static char a_sys[48], a_rom[FROG_PATH_MAX + 16], a_key[FROG_PATH_MAX + 16];
	static char a_name[FROG_PATH_MAX + 16], a_batt[32];
	const glist_t *l = L.list;
	int sys = l->sys, st, eo = 0;
	char *argv[7];

	if (!l->n || game_path(l, L.sel, rom, sizeof(rom)))
		return;
	game_key(l, L.sel, key, sizeof(key));
	snprintf(exe, sizeof(exe), "%s/frog2000-%s", FROG_CORES_DIR, frog_systems[sys].core);
	snprintf(a_sys, sizeof(a_sys), "--system=%s", frog_systems[sys].id);
	snprintf(a_rom, sizeof(a_rom), "--rom=%s", rom);
	snprintf(a_key, sizeof(a_key), "--key=%s", key);
	snprintf(a_name, sizeof(a_name), "--name=%s", game_disp(l, L.sel));
	snprintf(a_batt, sizeof(a_batt), "--batt=%u", (unsigned)frog_batt_seed(&L.batt));
	argv[0] = exe;
	argv[1] = a_sys;
	argv[2] = a_rom;
	argv[3] = a_key;
	argv[4] = a_name;
	argv[5] = a_batt;
	argv[6] = NULL;

	loading_card("Loading", game_disp(l, L.sel));
	save_ui(sys);
	frog_mark("launch sys=%s core=%s rom=\"%s\"", frog_systems[sys].id, frog_systems[sys].core, rom);
	tick_close();
	frog_fb_close();
	L.fb_ok = 0;
#ifdef FROG_HOST
	host_before_spawn(&cv);
#endif
	/* docs/design.md §2 "Large ROMs and memory": execve needs one free block for
	 * the player's whole image (8 MiB for PicoDrive's); without it the
	 * player would die before main ("The emulator crashed"). */
	if (!frog_mem_exec_prepare(exe, &eo)) {
		frog_mark("player exec skipped: no free block of order %d", eo);
		st = FROG_EXIT_NOMEM << 8; /* exited with FROG_EXIT_NOMEM */
	} else {
		st = spawn_wait(exe, argv);
	}
	after_child(st, 0);
}

static void launch_bench(void)
{
	static char exe[FROG_PATH_MAX], job[FROG_PATH_MAX];
	char *argv[3];
	int st;

	if (!L.list->n || game_path(L.list, L.sel, job, sizeof(job)))
		return;
	snprintf(exe, sizeof(exe), "%s/frogbench-run", FROG_BENCH_BIN);
	argv[0] = exe;
	argv[1] = job;
	argv[2] = NULL;
	loading_card("Benchmark", game_disp(L.list, L.sel));
	save_ui(L_SYS_BENCH);
	frog_mark("launch bench job=\"%s\"", job);
	tick_close();
	frog_fb_close();
	L.fb_ok = 0;
#ifdef FROG_HOST
	host_before_spawn(&cv);
#endif
	st = spawn_wait(exe, argv);
	after_child(st, 1);
}

/* ---- input ---- */

/* Returns 1 when a child ran (the frame clock must be rebased). */
static int handle_input(uint32_t ev)
{
	L.input_this_frame = ev != 0;
	if (!ev)
		return 0;
	switch (L.screen) {
	case SCR_SYSTEMS:
		if (!L.nrows)
			return 0;
		if (ev & FROG_BTN_A) {
			tick(FROG_TICK_ENTER);
			open_list(L.rows[L.sys_sel].id);
			return 0;
		}
		{
			int old = L.sys_sel;

			if (ev & FROG_BTN_UP) {
				L.sys_sel = (L.sys_sel + L.nrows - 1) % L.nrows;
				L.dirty |= D_ALL;
			}
			if (ev & FROG_BTN_DOWN) {
				L.sys_sel = (L.sys_sel + 1) % L.nrows;
				L.dirty |= D_ALL;
			}
			if (L.sys_sel != old)
				tick(FROG_TICK_MOVE);
		}
		return 0;
	case SCR_GAMES:
	case SCR_BENCH: {
		int n = L.list->n, old = L.sel;

		if (ev & FROG_BTN_A) {
			if (n) {
				if (L.screen == SCR_BENCH)
					launch_bench();
				else
					launch_game();
				return 1;
			}
			return 0;
		}
		if (ev & FROG_BTN_B) {
			tick(FROG_TICK_BACK);
			remember_cursor();
			idcache_flush();
			L.screen = SCR_SYSTEMS;
			L.dirty |= D_ALL;
			return 0;
		}
		if (!n)
			return 0;
		if (ev & FROG_BTN_UP)
			L.sel = (L.sel + n - 1) % n;
		if (ev & FROG_BTN_DOWN)
			L.sel = (L.sel + 1) % n;
		if (ev & FROG_BTN_L)
			L.sel = L.sel >= L_LIST_ROWS ? L.sel - L_LIST_ROWS : 0;
		if (ev & FROG_BTN_R)
			L.sel = L.sel + L_LIST_ROWS < n ? L.sel + L_LIST_ROWS : n - 1;
		if (L.sel != old) {
			tick(FROG_TICK_MOVE);
			L.step = ev & FROG_BTN_L ? -L_LIST_ROWS : ev & FROG_BTN_R ? L_LIST_ROWS :
				 ev & FROG_BTN_UP ? -1 : 1;
			fix_top(0);
			moved();
		}
		return 0;
	}
	default:
		return 0;
	}
}

/* ---- box art scheduling (docs/design.md §5.2) ---- */

/* One unit of art work: the selected game first, then the ones a next press
 * can reach: the next step the same way, the one back, further steps, and
 * the pages up and down (steps wrap like the cursor, pages do not).  A unit
 * is an art lookup and, when art exists and is not cached, its decode.
 * ART_FILE_ANY, once the cursor rested 120 ms: everything.  ART_PACK_ONLY,
 * before that: pack images only (a few ms each), and with a button held
 * (repeating) only the next step, so that its picture is decoded in a quiet frame
 * and not in the one that moves the list.  Returns 1 if work was done. */
static int art_step(int allow_file, int repeating)
{
	const int d = L.step < 0 ? -1 : 1;
	const int offs[] = { 0, L.step, d, -d, 2 * d, -2 * d, L_LIST_ROWS, -L_LIST_ROWS,
			     3 * d, 4 * d, 5 * d, -3 * d };
	glist_t *l = L.list;
	unsigned k;

	for (k = 0; k < (repeating ? 2 : sizeof(offs) / sizeof(offs[0])); k++) {
		int i = L.sel + offs[k];
		game_t *g;
		int before;

		if (offs[k] == L_LIST_ROWS || offs[k] == -L_LIST_ROWS)
			i = i < 0 ? 0 : i >= l->n ? l->n - 1 : i;
		else
			i = (i % l->n + l->n) % l->n;
		if (k && i == L.sel)
			continue;
		g = &l->g[i];
		before = g->art;
		if (art_load(i, allow_file)) {
			if (i == L.sel)
				L.dirty |= D_ART;
			return 1;
		}
		if (g->art != before) {
			if (i == L.sel)
				L.dirty |= D_ART;
#ifdef FROG_HOST
			if (g->art == ART_NONE)
				host_log("art none idx=%d frame=%llu", i, (unsigned long long)L.frames);
#endif
			return 1;
		}
	}
	return 0;
}

/* One frame of ROM identification (ident.c), in the list and on the system
 * screen after it.  A game whose identification finished gets its title and
 * art when they differ from what its file name gave; once nothing is left
 * the list is disambiguated and sorted again (the cursor stays on its game,
 * on the same screen row) and the cache written. */
static void ident_update(void)
{
	glist_t *l = L.list;
	uint32_t budget = L_IDENT_BYTES_PER_FRAME;
	uint64_t t0 = frog_now_us();
	int i, shown = L.screen == SCR_GAMES;

	if (!L.ident_busy || (!shown && L.screen != SCR_SYSTEMS))
		return;
	/* as many games as fit in this frame's budget (bytes and time) */
	do {
		i = ident_step(l, L.sel, L.top, &budget);
		if (i >= 0) {
			if (games_set_title(l, i)) {
				L.titles_changed = 1;
				if (shown && i >= L.top && i < L.top + L_LIST_ROWS)
					L.dirty |= D_ALL;
			}
			if (art_recheck(i)) {
				if (shown && i == L.sel) {
					(void)art_load(i, ART_PACK_ONLY);
					L.dirty |= D_ART;
				}
				L.art_idle = 0;
			}
		}
	} while (i >= 0 && budget && frog_now_us() - t0 <= L_IDENT_GUARD_US);
	if (i == -2) {
		int row = L.sel - L.top;

		L.ident_busy = 0;
		if (L.titles_changed && games_finish(l, &L.sel)) {
			L.top = L.sel - row;
			fix_top(0);
			if (shown)
				L.dirty |= D_ALL;
			frog_mark("titles sorted sys=%s n=%d", frog_systems[l->sys].id, l->n);
		}
		if (L.titles_changed)
			log_list(l->sys, "identified");
		L.titles_changed = 0;
		idcache_flush();
	} else if (ident_dirty() && L.now >= L.idcache_at) {
		idcache_flush();
	}
}

static void update(void)
{
	(void)ident_writing(); /* takes the child's result */
	/* background work: only on frames without input, the pictures first,
	 * then (never with a button held: it waits for the card) a frame's
	 * share of the identification */
	if (!L.input_this_frame) {
		int worked = 0;

		if (L.screen == SCR_GAMES && L.list->n && !L.art_idle) {
			int rested = L.now - L.rest_since >= L_ART_REST_US;

			worked = art_step(rested ? ART_FILE_ANY : ART_PACK_ONLY, !rested && L.held_prev);
			if (!worked && rested && !ident_writing())
				L.art_idle = 1;
		}
		if (!worked && !L.held_prev)
			ident_update();
	}
	/* marquee on the selected row */
	if ((L.screen == SCR_GAMES || L.screen == SCR_BENCH) && L.list->n) {
		int px = ui_marquee_px(sel_name(), text_w_of_screen(), L.now - L.rest_since);

		if (px != L.marquee_px) {
#ifdef FROG_HOST
			host_log("marquee px=%d", px);
#endif
			L.marquee_px = px;
			L.dirty |= D_ROW;
		}
	}
	/* battery icon */
	if (L.batt.valid != L.hdr_valid || (int)L.batt.level != L.hdr_level || L.batt.bars != L.hdr_bars)
		L.dirty |= D_HEADER;
	L.batt.critical_edge = 0; /* nothing to flush in the launcher */
	if (L.toast && L.now >= L.toast_until) {
#ifdef FROG_HOST
		host_log("toast end");
#endif
		L.toast = NULL;
		L.dirty |= D_ALL;
	}
	if (!L.fb_ok && L.now >= L.fb_retry_at) {
		L.fb_retry_at = L.now + 1000000u;
		L.fb_ok = frog_fb_open() == 0;
		if (L.fb_ok)
			L.dirty |= D_ALL;
	}
	if (L.now >= L.batt_mark_at) {
		L.batt_mark_at = L.now + L_BATT_MARK_US;
		mark_batt();
	}
	if (B.log_at && L.now >= B.log_at)
		boot_log_write();
}

/* ---- pacing ---- */

static uint64_t frame_us(uint64_t t0, uint64_t k)
{
	return t0 + k * L_FRAME_US_NUM / L_FPS;
}

static void dl_min(uint64_t *d, uint64_t t)
{
	if (t < *d)
		*d = t;
}

/* The earliest time at which a timed change of the screen or a timed
 * service is due; UINT64_MAX: none. */
static uint64_t next_deadline(void)
{
	uint64_t d = UINT64_MAX;
	unsigned i;

	if (L.batt.next_us)
		dl_min(&d, L.batt.next_us);
	dl_min(&d, L.batt_mark_at);
	if (B.log_at)
		dl_min(&d, B.log_at);
	if (L.toast)
		dl_min(&d, L.toast_until);
	if (!L.fb_ok)
		dl_min(&d, L.fb_retry_at);
	if (L.screen == SCR_GAMES && L.list->n && !L.art_idle)
		dl_min(&d, L.rest_since + L_ART_REST_US);
	if ((L.screen == SCR_GAMES || L.screen == SCR_BENCH) && L.list->n) {
		uint64_t m = ui_marquee_next(sel_name(), text_w_of_screen(), L.now - L.rest_since);

		if (m != UINT64_MAX)
			dl_min(&d, L.rest_since + m);
	}
	if (frog_tick_due(&L.tick))
		dl_min(&d, frog_tick_due(&L.tick));
	if (L.tick_at && tick_allowed())
		dl_min(&d, L.tick_at);
	/* auto-repeat (a held button keeps the loop ACTIVE anyway) */
	for (i = 0; i < FROG_BTN_COUNT; i++)
		if ((L.rep.prev & (1u << i)) && L.rep.next_us[i])
			dl_min(&d, L.rep.next_us[i]);
	return d;
}

/* How many grid frames to the next iteration (>= 1), from frame k. */
static uint64_t frames_to_next(uint64_t t0, uint64_t k, uint32_t held)
{
	uint64_t n = 1, d;
	int active = held || L.now < L.active_until || O.n ||
		     ((L.screen == SCR_GAMES || L.screen == SCR_SYSTEMS) && L.ident_busy) ||
		     (!L.art_idle && L.screen == SCR_GAMES && L.list->n &&
		      L.now - L.rest_since >= L_ART_REST_US);

#ifdef FROG_HOST
	{
		static int logged = -1;

		if (host_fixed60())
			active = 1;
		if (active != logged)
			host_log("pace %s frame=%llu", active ? "active" : "idle", (unsigned long long)L.frames);
		logged = active;
	}
#endif
	if (active)
		return 1;
	d = next_deadline();
	while (n < L_IDLE_FRAMES && frame_us(t0, k + n) < d)
		n++;
	return n;
}

/*
 * The blind recovery (README-Frog2000 "If the screen or sound goes wrong",
 * docs/design.md §6.5/§6.11): L and R held together at the boot's first start
 * (sampled when the launcher starts and again when its first frame is
 * due, after the splash) put every game of this power-on into Stock
 * (frog_screen_safe(): /run/frog2000-safe) and the sound driver into its safe
 * behaviour (frog_snd_choice_reset()).  Nothing is kept for the next
 * power-on.  Works without seeing the screen or hearing anything.  Only
 * the first start of a boot: a relaunch after a game
 * never resets.
 */
#define L_RESET_BTNS (FROG_BTN_L | FROG_BTN_R)
static void safe_check(uint32_t held_start, uint32_t held_now)
{
	int s;

	if ((held_start & L_RESET_BTNS) != L_RESET_BTNS && (held_now & L_RESET_BTNS) != L_RESET_BTNS)
		return;
	s = frog_snd_choice_reset();
	frog_screen_safe();
	frog_mark("launcher safe power-on held=0x%x/0x%x removed=%d", (unsigned)held_start,
		  (unsigned)held_now, s);
}

int main(int argc, char **argv)
{
	uint64_t t0, k = 0;
	uint32_t held_start;
	int err_screen;

	/* frog2000-init, before its error screen: back to the boot screen mode
	 * when a program died in another one (frog_screen.h) */
	if (argc > 1 && strcmp(argv[1], "--screen-restore") == 0)
		return frog_screen_restore() < 0 ? 1 : 0;

#ifdef FROG_HOST
	host_init();
	host_snd_init();
#endif
	frog_mark("launcher start t_ms=%llu", (unsigned long long)(frog_now_us() / 1000u));
	boot_begin();
	/* files of earlier cards that nothing reads any more */
	(void)frog_snd_retire();
	L.list = games_list();
	L.marquee_px = -1;
	L.pcm.fd = -1;
	(void)frog_pad_open();
	held_start = B.first ? frog_pad_scan() : 0;
	/* the boot's first start is a cold start whatever the ADC registers
	 * say (frog_batt.h "Start-up"); a relaunch is warm */
	if (B.first)
		frog_batt_init_boot(&L.batt);
	else
		frog_batt_init(&L.batt, 0);
	B.batt_seed = L.batt;
	L.fb_ok = frog_fb_open() == 0;
	if (!L.fb_ok)
		frog_mark("fb: open failed");
	/* the boot's first start: the splash, lit, before the start-up work */
	splash_show();
	if (art_init())
		frog_mark("art: arena allocation failed; box art disabled");
	ident_init();
	frog_title_between(menu_look);
	rm_children(FROG_TMP_ROM_DIR);

	if (access(L_SD_FAIL_FLAG, F_OK) == 0) {
		L.screen = SCR_SDFAIL;
	} else {
		int i;

		uidat_load(&L.ui);
		build_rows();
		L.screen = L.nrows ? SCR_SYSTEMS : SCR_NOGAMES;
#ifdef FROG_HOST
		{
			char buf[256];
			size_t k = 0;

			buf[0] = 0;
			for (i = 0; i < L.nrows; i++)
				k += (size_t)snprintf(buf + k, sizeof(buf) - k, " %s:%d",
						      L.rows[i].id == L_SYS_BENCH ? "bench" : frog_systems[L.rows[i].id].id,
						      L.rows[i].count);
			host_log("rows n=%d%s", L.nrows, buf);
		}
#endif
		for (i = 0; i < L.nrows; i++)
			if (L.rows[i].id == L.ui.last)
				L.sys_sel = i;
	}
	L.now = now_us();
	frog_repeat_reset(&L.rep, frog_pad_scan());
	L.held_prev = L.rep.prev;
	L.rest_since = L.now;
	L.active_until = L.now + L_HOLDOVER_US;

	/* First frame, then the backlight (on already over the boot splash;
	 * off if sf2000-screen failed and this is a relaunch).  An error
	 * screen gets the backlight first: it must be seen even if the present
	 * path misbehaves.  The frame is drawn, then held back until the
	 * splash has been seen (splash_hold: the boot's first start only),
	 * then presented. */
	err_screen = L.screen == SCR_SDFAIL || L.screen == SCR_NOGAMES || !L.fb_ok;
	if (err_screen)
		frog_backlight(1);
	draw_all();
	if (splash_hold()) {
		/* the battery ran under the splash: redraw its icon if it moved */
		if (L.batt.valid != L.hdr_valid || (int)L.batt.level != L.hdr_level ||
		    L.batt.bars != L.hdr_bars)
			draw_header();
		L.batt.critical_edge = 0;
		/* buttons pressed over the splash count as held from here on */
		L.now = now_us();
		frog_repeat_reset(&L.rep, frog_pad_scan());
		L.held_prev = L.rep.prev;
		L.rest_since = L.now;
		L.active_until = L.now + L_HOLDOVER_US;
	}
	if (B.first)
		safe_check(held_start, frog_pad_scan());
	present_rows(0, FROG_SCREEN_H);
	L.dirty = 0;
	if (!err_screen)
		frog_backlight(1);
#ifdef FROG_HOST
	host_log("first frame presented, backlight=%d (on %s the first present)",
		 frog_host_backlight_state(), err_screen ? "before" : "after");
#endif
	/* hdr: the battery icon the presented header shows (its state when
	 * draw_header() last ran); batt: the module's state now */
	frog_mark("launcher first-frame t_ms=%llu hdr=%s/%d batt=%s/%d",
		  (unsigned long long)(frog_now_us() / 1000u), level_name((frog_batt_level_t)L.hdr_level),
		  L.hdr_bars, level_name(L.batt.level), L.batt.bars);
	boot_first_frame();

	t0 = now_us();
	L.tick_at = t0 + L_TICK_OPEN_US;
	for (;;) {
		uint64_t t;
		uint32_t held, ev;

#ifdef FROG_HOST
		host_frame_begin(L.frames);
#endif
		L.now = now_us();
		held = frog_pad_scan();
		ev = frog_repeat_step(&L.rep, held, L.now);
		if (ev || held != L.held_prev)
			L.active_until = L.now + L_HOLDOVER_US;
		L.held_prev = held;
		frog_batt_tick(&L.batt, L.now);
		if (handle_input(press_next(ev))) {
			/* a child ran: start the frame clock again */
			t0 = now_us();
			k = 0;
			L.now = t0;
		}
		tick_update();
		update();
		draw();
		if (O.on)
			look_end();
		mark_screen();
#ifdef FROG_HOST
		if (host_frame_end(L.frames, &cv))
			break;
#endif
		t = now_us();
		if (t > frame_us(t0, k + 1) + 2 * L_FRAME_US_NUM / L_FPS) {
			/* late (an art decode, a slow SD): rebase, no burst */
			t0 = t;
			k = 0;
			L.frames++;
		} else {
			uint64_t n = frames_to_next(t0, k, held);

			k += n;
			L.frames += n;
			sleep_until(frame_us(t0, k));
		}
	}
	(void)ident_write_wait();
	tick_close();
	frog_fb_close();
	return 0;
}
