/* SPDX-License-Identifier: MIT
 *
 * frog_sys.h: SD card layout, the fixed system table, ROM names.
 *
 * SD card (FAT32, mounted at /mnt/sd):
 *   /bios/bisrv.asd              Frog2000 boot image; keep it the only file in /bios
 *   /rom/<system>/               ROMs (folder names below, any letter case;
 *                                /roms works too)
 *   /rom/<system>/art/<name>.png|.jpg   optional box art, <name> = ROM file
 *                                name without its extension (zip: the zip's name)
 *   /save/<system>/<name>.sav    battery save (A/B container)
 *   /save/<system>/<name>.sta    save state, slot 1 (A/B container); .st2-.st4
 *   /save/<system>/<name>.pic    picture of that state (A/B container); .pi2-.pi4
 *   /save/<system>/<name>.slt    the slot used last (A/B container)
 *   /system/                     Frog2000 files: cores/, bios/, ui/ui.dat, licenses/,
 *                                fallback/
 *   /bench/                      optional benchmark suite (bin/, *.fbench, results/)
 */
#ifndef FROG_SYS_H
#define FROG_SYS_H

#include <stddef.h>

/* Host builds (unit tests, screenshot renderer, qemu-user player tests)
 * point these at a fixture tree with -DFROG_SD='"/path"' and
 * -DFROG_TMP_DIR='"/path"'. */
#ifndef FROG_SD
#define FROG_SD           "/mnt/sd"
#endif
#ifndef FROG_TMP_DIR
#define FROG_TMP_DIR      "/tmp"
#endif
#define FROG_SYSTEM_DIR   FROG_SD "/system"
#define FROG_CORES_DIR    FROG_SYSTEM_DIR "/cores"
#define FROG_SYSBIOS_DIR  FROG_SYSTEM_DIR "/bios"   /* the only BIOS location */
/* ui.dat sits alone in its own directory so a torn directory-sector write
 * can never reach the entries of cores/. */
#define FROG_UI_DIR       FROG_SYSTEM_DIR "/ui"
#define FROG_UI_DAT       FROG_UI_DIR "/ui.dat"
#define FROG_DEBUG_FLAG   FROG_SYSTEM_DIR "/frog2000-debug"
#define FROG_SAVE_DIR     FROG_SD "/save"
#define FROG_BENCH_DIR    FROG_SD "/bench"
#define FROG_BENCH_BIN    FROG_BENCH_DIR "/bin"
#define FROG_TMP_ROM_DIR  FROG_TMP_DIR "/frog2000"   /* RAM: unzipped ROMs; the
						      launcher empties it after
						      every player exit */
#define FROG_CORE_TMP_DIR FROG_TMP_ROM_DIR "/core" /* SAVE_DIRECTORY given to
						      cores: never a save folder */
/* Written by frog2000-init when no SD partition mounted before its deadline;
 * the launcher then shows "SD card not readable" instead of "No games". */
#define FROG_SD_FAIL_FLAG "/run/frog2000-sd-failed"
#define FROG_PATH_MAX     512

/* Player exit status, the one table the launcher, the player and
 * frogbench-run share.  The launcher maps:
 *   FROG_EXIT_OK          no toast
 *   FROG_EXIT_LOADFAIL    "Could not load this game"
 *   FROG_EXIT_INITFAIL    "Emulator failed to start"
 *   FROG_EXIT_HANG        "The game stopped responding"
 *   FROG_EXIT_NOMEM       "Not enough memory to load this game"
 *   FROG_EXIT_EXECFAIL    "Emulator missing" (execve failed in the vfork child)
 *   status >= 128, killed by a signal, or any other code:
 *                         "The emulator crashed"
 * The player's fault handler exits with 128 + signal number. */
enum {
	FROG_EXIT_OK = 0,
	FROG_EXIT_LOADFAIL = 2,
	FROG_EXIT_INITFAIL = 3,
	FROG_EXIT_HANG = 4,
	FROG_EXIT_NOMEM = 5,
	FROG_EXIT_EXECFAIL = 127,
	FROG_EXIT_CRASH_BASE = 128,
};

/* These numbers are in every save on a card (frog_ab.h "system"), in the title
 * databases and in the art packs: a new system goes to the end. */
typedef enum {
	FROG_SYS_GB = 0,
	FROG_SYS_GBC,
	FROG_SYS_GBA,
	FROG_SYS_NES,
	FROG_SYS_SNES,
	FROG_SYS_GENESIS,
	FROG_SYS_SMS,
	FROG_SYS_GG,
	FROG_SYS_PCE,
	FROG_SYS_COUNT
} frog_sys_t;

typedef struct {
	const char *id;                 /* "gb": save folder name, marker id */
	const char *title;              /* "Game Boy" */
	const char *const *aliases;     /* folder names, matched case-insensitively,
					   spaces/'-'/'_' ignored: gb, gameboy, ... */
	const char *const *exts;        /* ".gb", ...; ".zip" is accepted for every system */
	const char *const *zip_exts;    /* extensions searched for inside a .zip */
	const char *core;               /* player: /mnt/sd/system/cores/frog2000-<core> */
	const char *save_core;          /* the core's name in the headers of the saves (frog_ab.h).
					   It never changes: with another one a card would
					   neither load the battery saves of an older card nor
					   an older card those of this one.  A new core tells
					   the states of the one before it apart by its abi */
} frog_system_info_t;

/* Order = order on the systems screen. */
extern const frog_system_info_t frog_systems[FROG_SYS_COUNT];

int frog_sys_from_dirname(const char *dirname);  /* -1 if no alias matches */
int frog_sys_from_id(const char *id);            /* "gb" -> FROG_SYS_GB, else -1 */
int frog_rom_ext_ok(int sys, const char *filename); /* 1 if listed for sys (incl. .zip) */
int frog_is_zip(const char *filename);

/* Every existing folder for sys: /mnt/sd/{rom,roms}/<alias> in any case.
 * Returns the count written to dirs. */
int frog_sys_dirs(int sys, char dirs[][FROG_PATH_MAX], int max);

/* "Super Metroid (Japan, USA) (En,Ja).sfc" -> "Super Metroid";
 * "Legend of Zelda, The - Link's Awakening DX (USA).zip" ->
 * "The Legend of Zelda - Link's Awakening DX".  Falls back to the bare
 * file name when stripping leaves nothing. */
void frog_display_name(const char *filename, char *out, size_t n);
/* The save/art key: file name without its last extension. */
void frog_rom_key(const char *filename, char *out, size_t n);
/* Natural, case-insensitive order ("Game 2" < "Game 10"). */
int frog_natcmp(const char *a, const char *b);

void frog_save_path(int sys, const char *key, const char *ext /* ".sav"/".sta"/".pic" */,
		    char *out, size_t n);
/* Payload capacity used when a battery-save container is created, so an
 * SRAM container never has to grow: max(current SAVE_RAM+RTC size, the
 * system's largest known save): gb/gbc 128 KiB + 64, gba 128 KiB,
 * nes 64 KiB, snes 256 KiB, genesis 64 KiB, sms, gg and pce 32 KiB. */
size_t frog_sram_cap(int sys, size_t current);
/* First existing /rom-folder/art/<key>.png|.jpg|.jpeg for sys, any case. */
int frog_art_path(int sys, const char *rom_dir, const char *key, char *out, size_t n);
int frog_mkdirs(const char *path); /* mkdir -p */

#endif
