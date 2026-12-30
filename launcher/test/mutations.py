#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""launcher/test/mutations.py [NAME...]

Mutation check of the launcher tests: each mutation breaks one docs/design.md §5
rule in a private copy of the launcher sources, the copy is built as the
x86-64 FROG_HOST launcher (the same flags and --wrap list as build.sh), and
the test that owns the rule (run.py --mutant) must FAIL on it.  The real
tree is never modified.  Needs a prior launcher/build.sh (it uses the
fixture-SD libfrog archives under $OUT/launcher/fx/lib).

Output: "mutation <name>: CAUGHT|SURVIVED|BROKEN (<tests>)" per mutation and
"mutations: <caught>/<total> caught"; per-mutation logs and verdicts in
$OUT/launcher/mut/<name>/.  Exit 0 only when every mutation is caught.
"""
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
FROG2000 = os.path.dirname(SRC)
LIB = os.path.join(FROG2000, "lib")
OUT = os.environ.get("OUT") or os.environ.get("FROG2000_OUT") or \
    FROG2000 + "/build/out"
D = os.path.join(OUT, "launcher")
FXLIB = os.path.join(D, "fx", "lib", "host")
HOSTCC = os.environ.get("HOSTCC", "gcc")
SRCS = ["main.c", "games.c", "art.c", "ui.c", "icons.c", "uidat.c", "ident.c", "hostio.c"]
WRAPS = ["-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free",
         "-Wl,--wrap=frog_fb_open,--wrap=frog_fb_close,--wrap=frog_fb_present",
         "-Wl,--wrap=frog_fb_present_rows,--wrap=frog_backlight"]

# name: (file, old, new, tests, rule)
MUTATIONS = [
    ("toast_hang_is_crash", "main.c",
     "\tcase FROG_EXIT_HANG:\n\t\treturn \"The game stopped responding\";\n", "",
     ["toasts"], "exit status 4 must give \"The game stopped responding\" (frog_sys.h)"),
    ("argv_no_batt", "main.c", "\targv[5] = a_batt;\n", "\targv[5] = NULL;\n",
     ["launch"], "the player argv carries --batt=<frog_batt_seed> (§5.3 step 4)"),
    ("tmp_not_emptied", "main.c", "\trm_children(FROG_TMP_ROM_DIR);\n#ifdef FROG_HOST\n\thost_child_returned",
     "#ifdef FROG_HOST\n\thost_child_returned",
     ["launch", "toasts"], "/tmp/frog2000 is emptied after every waitpid (§5.3 step 5)"),
    ("no_repeat_reset", "main.c", "\tfrog_repeat_reset(&L.rep, frog_pad_scan());\n\tshow_toast(bench",
     "\t(void)frog_pad_scan();\n\tshow_toast(bench",
     ["held"], "frog_repeat_reset with the held mask after the child (§5.3 step 5)"),
    ("uidat_at_cutoff", "main.c", "\tif (L.batt.level == FROG_BATT_CUTOFF) {\n\t\tfrog_mark(\"ui.dat skipped",
     "\tif (L.batt.level == FROG_BATT_CUTOFF && 0) {\n\t\tfrog_mark(\"ui.dat skipped",
     ["persist"], "no ui.dat write at CUTOFF (§5.3 step 2)"),
    ("art_lazy_arena", "art.c",
     "\tarena = malloc(SLOT_PX * sizeof(uint16_t) * L_ART_SLOTS);\n\tif (!arena)\n\t\treturn -ENOMEM;\n"
     "\tmemset(slots, 0, sizeof(slots));\n\treturn 0;\n}",
     "\tmemset(slots, 0, sizeof(slots));\n\treturn 0;\n}\n\nstatic int lazy(void)\n{\n"
     "\tif (!arena)\n\t\tarena = malloc(SLOT_PX * sizeof(uint16_t) * L_ART_SLOTS);\n"
     "\treturn arena != NULL;\n}",
     ["art"], "the 48-slot arena is allocated once at start, never later (§5.2)"),
    ("art_no_rest", "launcher.h", "#define L_ART_REST_US 120000u", "#define L_ART_REST_US 0u",
     ["art"], "decode only after the cursor rested 120 ms (§5.2)"),
    ("lr_wraps", "main.c",
     "\t\t\tL.sel = L.sel + L_LIST_ROWS < n ? L.sel + L_LIST_ROWS : n - 1;",
     "\t\t\tL.sel = (L.sel + L_LIST_ROWS) % n;",
     ["nav"], "R moves a page (11 rows), clamped at the end (§5.1)"),
    ("no_fb_close", "main.c",
     "\tfrog_mark(\"launch sys=%s core=%s rom=\\\"%s\\\"\", frog_systems[sys].id, frog_systems[sys].core, rom);\n"
     "\ttick_close();\n\tfrog_fb_close();\n",
     "\tfrog_mark(\"launch sys=%s core=%s rom=\\\"%s\\\"\", frog_systems[sys].id, frog_systems[sys].core, rom);\n"
     "\ttick_close();\n",
     ["launch", "cycles"], "frog_fb_close() before the player starts (§5.3 step 3)"),
    ("marquee_no_pause", "launcher.h", "#define L_MARQUEE_PAUSE_US 1000000u", "#define L_MARQUEE_PAUSE_US 0u",
     ["marquee"], "the marquee pauses 1 s at each end (§5.1)"),
    # idle pacing (main.c "Pacing")
    ("pace_never_idle", "main.c", "\tif (active)\n\t\treturn 1;\n\td = next_deadline();",
     "\tif (active || 1)\n\t\treturn 1;\n\td = next_deadline();",
     ["idle"], "a static screen drops to the IDLE rate (20 wakes/s) after the 1 s hold-over"),
    ("pace_no_holdover", "launcher.h", "#define L_HOLDOVER_US 1000000u", "#define L_HOLDOVER_US 0u",
     ["idle"], "60 Hz scans for 1 s after the last input edge (hold-over)"),
    ("pace_idle_ignores_marquee", "main.c", "\t\t\tdl_min(&d, L.rest_since + m);", "\t\t\t(void)m;",
     ["marqueeref"], "an idle sleep ends at the next marquee pixel change (same pixels at the same times)"),
    ("pace_idle_ignores_batt", "main.c", "\tif (L.batt.next_us)\n\t\tdl_min(&d, L.batt.next_us);\n", "",
     ["timing"], "an idle sleep ends at the next battery sample (samples on the 60 Hz loop's frames)"),
    ("pace_idle_ignores_toast", "main.c", "\tif (L.toast)\n\t\tdl_min(&d, L.toast_until);\n", "",
     ["timing"], "an idle sleep ends at the toast end"),
    ("pace_idle_scan_10hz", "launcher.h", "#define L_IDLE_SCAN_HZ 20u", "#define L_IDLE_SCAN_HZ 10u",
     ["idlepress"], "out of IDLE a press counts within 50 ms (pad scanned at 20 Hz)"),
    ("held_not_active", "main.c", "\tint active = held || L.now < L.active_until ||",
     "\tint active = L.now < L.active_until ||",
     ["holdover"], "a held button keeps the loop ACTIVE (every frame) however long it is held"),
    ("no_holdover_on_release", "main.c", "\t\tif (ev || held != L.held_prev)\n", "\t\tif (ev)\n",
     ["holdover"], "a release edge restarts the 1 s hold-over"),
    ("no_holdover_after_child", "main.c",
     "\tL.held_prev = L.rep.prev;\n\tL.active_until = L.now + L_HOLDOVER_US;\n\tL.tick_at",
     "\tL.held_prev = L.rep.prev;\n\tL.tick_at",
     ["holdreturn"], "a player return restarts the 1 s hold-over"),
    ("marquee_skip_scrollback", "ui.c", "\t\t\tcand = scroll_us + L_MARQUEE_PAUSE_US;\n", "\t\t\tcand = period;\n",
     ["marqueenext"], "ui_marquee_next is the exact next change of ui_marquee_px (end pause -> scroll back)"),
    # the pre-fix code, with the device's 32-bit long modelled by int32_t on
    # the x86-64 host build (the second edit, in uidat.c, is in EXTRA)
    ("uidat_index_unchecked", "main.c",
     "\tlong idx = L.ui.per[slot].index < L_MAX_GAMES ? (long)L.ui.per[slot].index : L_MAX_GAMES - 1;",
     "\tlong idx = (int32_t)L.ui.per[slot].index;",
     ["persist"], "a CRC-valid ui.dat index of 2^31 or more never becomes a negative cursor"),
    # more systems than rows, and what the launcher remembers of them
    ("systems_no_scroll", "main.c",
     "\telse if (L.sys_sel >= L.sys_top + L_SYS_ROWS)\n\t\tL.sys_top = L.sys_sel - (L_SYS_ROWS - 1);\n", "",
     ["scroll"], "the SYSTEMS list follows the cursor past the seventh row (§5.1)"),
    ("systems_empty_shown", "main.c", "\t\tif (c > 0) {\n\t\t\tL.rows[L.nrows].id = sys;", "\t\tif (c >= 0) {\n\t\t\tL.rows[L.nrows].id = sys;",
     ["systems"], "a system without games in its folder has no row (§5.1)"),
    ("systems_no_place", "main.c", "L.screen == SCR_SYSTEMS && L.nrows > L_SYS_ROWS ? pos : NULL", "NULL",
     ["scroll"], "the header tells the place when there are more systems than rows (§5.1)"),
    ("uidat_bench_moves", "uidat.c",
     "\treturn slot < UI_OLD_BENCH ? slot : slot == L_SYS_BENCH ? UI_OLD_BENCH : slot + 1;", "\treturn slot;",
     ["later"], "Benchmark keeps its row number in ui.dat: older and newer cards agree"),
    ("uidat_no_hash", "main.c", "\tif (want[0] || hash) {", "\tif (want[0]) {",
     ["later"], "the later systems' cursor follows the name's checksum"),
    ("uidat_hash_lost", "uidat.c", "\t\t\t\t\t\t\t   u->per[slot].hash);", "\t\t\t\t\t\t\t   0);",
     ["later"], "a launch elsewhere keeps the cursor of a list that was not opened"),
    ("sega_zip_header", "ident.c", "\tcase FROG_SYS_SMS:\n\tcase FROG_SYS_GG:\n\t\treturn usize % 16384u == 512u;\n", "",
     ["sega8"], "a zipped Master System ROM with a 512-byte header is identified without it"),
    ("pce_zip_header", "ident.c", "\tcase FROG_SYS_PCE:\n\t\treturn usize % 8192u == 512u;\n", "",
     ["pce"], "a zipped PC Engine ROM with a 512-byte header is identified without it"),
    # ROM identification, titles, art at once, hints (docs/design.md §5.4)
    ("ident_no_name_match", "ident.c",
     "\t\tint idx = I.db[k].fd >= 0 ? frog_tdb_by_name(&I.db[k], key) : -1;",
     "\t\tint idx = -1;",
     ["ident"], "a file named like a No-Intro game is identified by its name, without reading it"),
    ("ident_no_zip_extract", "ident.c",
     "\t\tif (!resolve_crc(g) && needs_inner(l->sys, inner, usize) && usize <= L_IDENT_ZIP_MAX) {",
     "\t\tif (!resolve_crc(g) && 0) {",
     ["ident"], "a zipped headered NES ROM whose CD CRC misses is extracted and hashed without the header"),
    ("ident_no_sibling", "ident.c",
     "\treturn sys == FROG_SYS_GB ? FROG_SYS_GBC : sys == FROG_SYS_GBC ? FROG_SYS_GB : -1;",
     "\treturn -1;",
     ["ident"], "rom/gb looks in the Game Boy Color database and pack too"),
    ("code_none", "games.c", "\t\t\t\tcodes += ident_code(l, i);", "\t\t\t\tcodes = 0;",
     ["code"], "the code in the header gives title and picture before the list is drawn"),
    ("code_all_at_once", "games.c", "\t\t\tif (codes < L_IDENT_CODES_OPEN)\n", "",
     ["code"], "at most L_IDENT_CODES_OPEN files are opened before the list is drawn"),
    ("code_never_dropped", "ident.c", "\tif (g->guess != GUESS_NAME) {", "\tif (!g->guess) {",
     ["code"], "a changed game does not keep the title of its code"),
    ("code_over_name", "ident.c", "\tif (!guess(l, i, key))\n\t\tpending(l, i);\n}", "\tpending(l, i);\n}",
     ["code"], "a file name that names a game goes before its code"),
    ("ident_unbounded", "main.c", "\tuint32_t budget = L_IDENT_BYTES_PER_FRAME;",
     "\tuint32_t budget = 0xffffffffu;",
     ["ident"], "at most L_IDENT_BYTES_PER_FRAME of ROM hashed per frame (the UI never blocks)"),
    ("loose_none", "ident.c", "\t\tidx = I.db[k].fd >= 0 ? frog_tdb_by_loose(&I.db[k], key) : -1;",
     "\t\tidx = -1;",
     ["loose"], "a file not named like No-Intro's has title and picture at once"),
    ("loose_never_corrected", "ident.c", "\t(void)resolve_crc(g);\n\tg->need = 0;",
     "\tif (!g->guess)\n\t\t(void)resolve_crc(g);\n\tg->need = 0;",
     ["loose"], "the ROM's hash corrects a wrong guess"),
    ("loose_right_redrawn", "main.c", "\tif (g->art == ART_NONE ? img < 0 : ", "\tif (g->art == ART_NONE ? img < 0 : 0 && ",
     ["loose"], "a right guess is neither decoded nor drawn again"),
    ("hash_not_preempted", "ident.c", "\tif (I.hash_idx >= 0 && I.hash_idx != sel && ", "\tif (0 && I.hash_idx != sel && ",
     ["loose"], "the cursor's game does not wait for another one's hash"),
    ("hash_stale_index", "ident.c", "\t\tif (I.hash_idx >= 0)\n\t\t\tI.hash_held = 1;\n\t\tI.hash_idx = -1;\n", "",
     ["loose"], "a hash in progress stays with its ROM when the list is read again"),
    ("hash_while_held", "main.c", "\t\tif (!worked && !L.held_prev)", "\t\tif (!worked)",
     ["loose"], "no ROM is read while a button is held"),
    ("hash_only_in_list", "main.c", "\tif (!L.ident_busy || (!shown && L.screen != SCR_SYSTEMS))",
     "\tif (!L.ident_busy || !shown)",
     ["loose"], "the identification goes on while the system screen is shown"),
    ("idcache_no_verify", "ident.c",
     "\t\t\tif (c >= 0 && stat(path, &st) == 0 && (uint32_t)st.st_size == cache[c].size &&\n"
     "\t\t\t    (uint32_t)st.st_mtime == cache[c].mtime) {",
     "\t\t\tif (c >= 0 && stat(path, &st) == 0) {",
     ["idcache"], "a cached CRC is used only while the ROM's size and mtime are unchanged"),
    ("idcache_size_only", "ident.c",
     " &&\n\t\t\t    (uint32_t)st.st_mtime == cache[c].mtime) {", ") {",
     ["idcache"], "a changed mtime with the same size invalidates the cached CRC"),
    ("art_pack_not_at_move", "main.c", "\t\t(void)art_load(L.sel, ART_PACK_ONLY);", "\t\t(void)0;",
     ["loose"], "moving onto a game with pack art shows the art in that frame (no name flash)"),
    ("art_not_at_open", "main.c",
     "\t\t(void)art_load(L.sel, ART_FILE_SMALL);\n}\n\nstatic void idcache_flush",
     "\t\t(void)0;\n}\n\nstatic void idcache_flush",
     ["art"], "the list's first frame already shows the selected game's art"),
    ("art_pack_over_user", "main.c", "\t\tif (l->dir_art[g->dir]) {", "\t\tif (0) {",
     ["ident"], "user art in rom/<sys>/art wins over the art pack"),
    ("titles_no_disambiguate", "games.c", "\t\t\t\tchanged |= disambiguate(l, ord, i, j);",
     "\t\t\t\t(void)disambiguate;",
     ["ident"], "two games with the same title keep a distinguishing tag"),
    ("titles_dup_one_bare", "games.c", "\t\tif (!how[i - a])\n\t\t\tcontinue;",
     "\t\tif (!how[i - a] || i == a)\n\t\t\tcontinue;",
     ["ident"], "every copy of one dump gets a suffix, not all but one"),
    ("titles_dup_ext_only", "games.c", "if ((how[i - a] & 2) || !ext)", "if (!ext)",
     ["ident"], "two copies of the same file type are told apart by file name"),
    ("idcache_at_cutoff", "main.c",
     "\tif (L.batt.level == FROG_BATT_CUTOFF) {\n\t\tfrog_mark(\"idcache skipped",
     "\tif (L.batt.level == FROG_BATT_CUTOFF && 0) {\n\t\tfrog_mark(\"idcache skipped",
     ["idcache"], "no identity-cache write at CUTOFF battery"),
    ("idwrite_waits", "ident.c", "\tW.on = 1;\n\treturn 1;", "\tW.on = 1;\n\t(void)ident_write_wait();\n\treturn 1;",
     ["idwrite"], "the main loop does not wait for the identity cache's write"),
    ("idwrite_reads_on", "ident.c", "\tif (ident_writing())\n\t\treturn -1;\n", "",
     ["idwrite"], "no ROM is read while the cache is being written"),
    ("idwrite_launch_early", "main.c",
     "\t(void)ident_write_wait();\n\tidcache_flush();\n\t(void)ident_write_wait();\n", "\tidcache_flush();\n",
     ["idwrite"], "a player starts only when the write is done"),
    ("idwrite_half_read", "ident.c",
     "\twhile (W.sys == sys && ident_writing())", "\twhile (0)",
     ["idwrite"], "a cache file is not read while it is being written"),
    ("idwrite_art_lookup", "main.c", "\treturn L.list->dir_art[L.list->g[i].dir] && ident_writing();", "\t(void)i;\n\treturn 0;",
     ["idwrite"], "no name is looked up on the card while the cache is being written"),
    ("idwrite_art_forgotten", "main.c", "\t\t\tif (!worked && rested && !ident_writing())", "\t\t\tif (!worked && rested)",
     ["idwrite"], "a picture that waited for the write is shown after it"),
    ("idwrite_fail_forgotten", "ident.c", "\tif (r && I.sys == W.sys)\n\t\tI.dirty = 1;\n", "",
     ["idwrite"], "a write that failed is tried again"),
    ("openkeys_lost", "main.c", "\t\tpressed &= ~FROG_BTN_A;\n\tpress_keep(pressed);", "\t\tpressed &= ~FROG_BTN_A;",
     ["openkeys"], "a press while a list opens is not lost"),
    ("openkeys_not_read", "games.c", "\t\t\tmenu_look();\n\t\t\tident_quick(l, i);", "\t\t\tident_quick(l, i);",
     ["openkeys"], "the pad is read between the games of a list that opens"),
    ("openkeys_folder_unread", "games.c", "\t\tif (l)\n\t\t\tmenu_look();\n", "",
     ["openkeys"], "the pad is read between the files of the folder"),
    ("openkeys_a_starts", "main.c", "\tif (O.again)\n\t\tpressed &= ~FROG_BTN_A;\n", "",
     ["openkeys"], "A again while the list opens starts no game"),
    ("openkeys_a_dead", "main.c", "\tif (pressed & ~FROG_BTN_A)\n\t\tO.again = 0;\n", "",
     ["openkeys"], "A after another button counts"),
    ("openkeys_repeats", "main.c", "frog_repeat_step(&L.rep, frog_pad_scan(), now) & ~before;",
     "frog_repeat_step(&L.rep, frog_pad_scan(), now);\n\n\t(void)before;",
     ["openkeys"], "a button held while the list opens moves once"),
    ("openkeys_new_first", "main.c", "\tif (!O.n)\n\t\treturn ev;\n\tpress_keep(ev);", "\tif (!O.n || ev)\n\t\treturn ev;",
     ["openkeys"], "the presses count in their order"),
    ("openkeys_after_game", "main.c", "\tO.n = 0; /* pressed before the game */\n", "",
     ["openkeys"], "what was pressed before a game does nothing after it"),
    ("openkeys_folder_blocks", "main.c", "\twhile (ident_card_busy()) /* the first name looked up would wait as long */\n\t\tmenu_wait();\n", "",
     ["openkeys"], "no name is looked up while the first write makes its folder"),
    ("openkeys_waits_all", "main.c", "\twhile (ident_card_busy())", "\twhile (ident_writing())",
     ["openkeys"], "the next list does not wait for the whole write"),
    ("no_footer_systems", "main.c", "\t\tui_footer(&cv, hint_sys, 2);", "",
     ["screens"], "the systems screen has the button-hint footer"),
    ("wrap_no_word_break", "ui.c", "\t\t\tif (s[i] == ' ') {", "\t\t\tif (0) {",
     ["wrap"], "names wrap at word boundaries"),
    ("art_no_placeholder", "main.c", "\treturn g->art != ART_NONE && g->art != ART_BAD;",
     "\treturn 0 && g->art != ART_NONE && g->art != ART_BAD;",
     ["ident"], "pending identification shows the system icon, not the name the art would replace"),
    ("pack_no_crc_lookup", "ident.c", "\tif (!g->has_crc)\n\t\treturn -1;\n\tfor (k = 0;",
     "\treturn -1;\n\tfor (k = 0;",
     ["ident"], "pack art is also found by the ROM's CRC (frog_pak_find_crc)"),
    ("titles_never_verified", "ident.c",
     "\t\tif (I.db[k].fd >= 0 && memcmp(&vst_now[k], &vst_saved[k], sizeof(vst_t)) != 0) {",
     "\t\tif (0) {",
     ["idcache"], "a new or changed title database is CRC-checked whole before use"),
    ("titles_verified_every_boot", "ident.c",
     "\t\tif (I.db[k].fd >= 0 && memcmp(&vst_now[k], &vst_saved[k], sizeof(vst_t)) != 0) {",
     "\t\tif (I.db[k].fd >= 0) {",
     ["idcache"], "an unchanged database (stamp in the cache) is not read whole again"),
    ("splash_no_batt_tick", "main.c",
     "\t\t\tfrog_batt_tick(&L.batt, now);\n\t\t\tif (L.batt.next_us && L.batt.next_us < t)",
     "\t\t\tif (L.batt.next_us && L.batt.next_us < t)",
     ["splash"], "the battery's cold start-up is ticked under the 2 s splash hold (seen on the console)"),
    ("splash_no_batt_redraw", "main.c",
     "\t\t    L.batt.bars != L.hdr_bars)\n\t\t\tdraw_header();\n\t\tL.batt.critical_edge = 0;",
     # (no redraw at all: "&& 0" on the last term alone left the level
     # and validity terms, and the cold start-up changes the level)
     "\t\t    L.batt.bars != L.hdr_bars)\n\t\t\t(void)0;\n\t\tL.batt.critical_edge = 0;",
     ["splash"], "the header is redrawn after the hold when the battery moved under the splash"),
    ("tick_not_closed", "main.c", "\ttick_close();\n\tfrog_fb_close();\n\tL.fb_ok = 0;\n#ifdef FROG_HOST\n"
     "\thost_before_spawn(&cv);\n#endif\n\t/* docs/design.md",
     "\tfrog_fb_close();\n\tL.fb_ok = 0;\n#ifdef FROG_HOST\n\thost_before_spawn(&cv);\n#endif\n\t/* docs/design.md",
     ["tick"], "the sound device is free before a player starts (§5 Menu tick)"),
    ("tick_not_moved", "main.c", "\t\tif (L.sel != old) {\n\t\t\ttick(FROG_TICK_MOVE);",
     "\t\tif (ev)\n\t\t\ttick(FROG_TICK_MOVE);\n\t\tif (L.sel != old) {",
     ["tick"], "no tick when the highlight cannot move (§5 Menu tick)"),
    ("tick_low_batt", "main.c", "return !(L.batt.valid && L.batt.level >= FROG_BATT_LOW);", "return 1;",
     ["tick"], "silent menus at a low battery (§5 Menu tick)"),
    ("tick_never_stops", "main.c", "\tfrog_tick_run(&L.tick, &L.pcm, L.now);\n", "",
     ["tick"], "engine and amplifier off 2 s after the last tick (§5 Menu tick)"),
]

# art_lazy_arena needs a second edit in art_decode: use the lazy allocator.
EXTRA = {
    "art_lazy_arena": [("art.c", "\tif (!arena || !id)\n\t\treturn -ENOMEM;\n\ti = find(id);\n\tif (i >= 0)\n\t\treturn 0;",
                        "\tif (!lazy() || !id)\n\t\treturn -ENOMEM;\n\ti = find(id);\n\tif (i >= 0)\n\t\treturn 0;")],
    "uidat_index_unchecked": [
        ("main.c", "\treturn idx >= 0 && idx < L.list->n ? (int)idx : L.list->n - 1;",
         "\treturn idx < L.list->n ? (int)idx : L.list->n - 1;"),
        ("uidat.c", "\t\tif (u->per[slot].index >= L_MAX_GAMES)\n\t\t\tu->per[slot].index = L_MAX_GAMES - 1;\n", "")],
}


def build(mdir):
    """Compile the mutated copy like build.sh's host build; returns the binary or None."""
    flags = ["-O2", "-g", "-std=c11", "-Wall", "-Wextra"] + \
        open(os.path.join(FXLIB, "frog.cflags")).read().split() + \
        ["-I" + mdir, "-I" + os.path.join(LIB, "third_party", "stb")]
    objs = []
    log = open(os.path.join(mdir, "build.log"), "w")
    for s in SRCS:
        o = os.path.join(mdir, s[:-2] + ".o")
        r = subprocess.run([HOSTCC] + flags + ["-c", os.path.join(mdir, s), "-o", o], stdout=log,
                           stderr=subprocess.STDOUT)
        if r.returncode:
            return None
        objs.append(o)
    exe = os.path.join(mdir, "frog2000-launcher")
    r = subprocess.run([HOSTCC, "-o", exe] + objs + [os.path.join(FXLIB, "libfrog.a"), "-lm"] + WRAPS,
                       stdout=log, stderr=subprocess.STDOUT)
    return exe if r.returncode == 0 else None


def main():
    want = sys.argv[1:]
    base = os.path.join(D, "mut")
    os.makedirs(base, exist_ok=True)
    if not os.path.exists(os.path.join(FXLIB, "libfrog.a")):
        sys.exit("mutations.py: run launcher/build.sh first")
    total = caught = 0
    lines = []
    for name, fname, old, new, tests, rule in MUTATIONS:
        if want and name not in want:
            continue
        total += 1
        mdir = os.path.join(base, name)
        if os.path.isdir(mdir):
            shutil.rmtree(mdir)
        os.makedirs(mdir)
        for f in os.listdir(SRC):
            if f.endswith((".c", ".h")):
                shutil.copy(os.path.join(SRC, f), mdir)
        ok = True
        for f, o, n in [(fname, old, new)] + EXTRA.get(name, []):
            p = os.path.join(mdir, f)
            text = open(p).read()
            if text.count(o) != 1:
                ok = False
                break
            open(p, "w").write(text.replace(o, n))
        exe = build(mdir) if ok else None
        if not exe:
            verdict = "BROKEN"
            detail = "mutation did not apply" if not ok else "mutant did not build (see build.log)"
        else:
            r = subprocess.run([sys.executable, os.path.join(HERE, "run.py"), "--mode", "host", "--mutant",
                                "--launcher", exe] + tests, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            out = r.stdout.decode("utf-8", "replace")
            open(os.path.join(mdir, "run.log"), "w").write(out)
            fails = [l[7:].strip() for l in out.splitlines() if l.startswith("  FAIL ")]
            verdict = "CAUGHT" if r.returncode != 0 and fails else "SURVIVED"
            detail = fails[0][:300] if fails else "no failing check"
            caught += verdict == "CAUGHT"
        open(os.path.join(mdir, "verdict"), "w").write("%s %s\n" % (verdict, detail))
        line = "mutation %s: %s (%s; rule: %s) first failure: %s" % (name, verdict, ",".join(tests), rule, detail)
        print(line)
        lines.append(line)
    summary = "mutations: %d/%d caught" % (caught, total)
    print(summary)
    open(os.path.join(base, "summary.txt"), "w").write("\n".join(lines + [summary]) + "\n")
    sys.exit(0 if caught == total and total else 1)


if __name__ == "__main__":
    main()
