/* SPDX-License-Identifier: MIT
 *
 * t_sys.c: system table, folder aliases (with common folder
 * names), ROM extensions, display names, keys, natural sort, save paths,
 * SRAM capacities, folder discovery, box-art lookup and mkdirs.
 */
#define _GNU_SOURCE
#include "ftest.h"
#include "frog_sys.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

void t_sys_table(void)
{
	static const char *const ids[] = { "gb", "gbc", "gba", "nes", "snes", "genesis",
					   "sms", "gg", "pce" };
	static const char *const cores[] = { "gambatte", "gambatte", "gpsp_multicore",
					     "quicknes", "snes", "picodrive",
					     "picodrive", "picodrive", "pce_fast" };
	/* in the headers of all saves that are out there: these never change */
	static const char *const saves[] = { "gambatte", "gambatte", "gpsp_multicore",
					     "quicknes", "snes9x2005", "picodrive",
					     "picodrive", "picodrive", "pce_fast" };
	int i;

	/* the numbers are in the saves: a new system goes to the end */
	CHECK_EQ(FROG_SYS_COUNT, (int)(sizeof(ids) / sizeof(ids[0])));
	CHECK_EQ(FROG_SYS_GENESIS, 5);
	CHECK_EQ(FROG_SYS_SMS, 6);
	CHECK_EQ(FROG_SYS_GG, 7);
	CHECK_EQ(FROG_SYS_PCE, 8);
	for (i = 0; i < FROG_SYS_COUNT; i++) {
		CHECK_STR(frog_systems[i].id, ids[i]);
		CHECK_STR(frog_systems[i].core, cores[i]);
		CHECK_STR(frog_systems[i].save_core, saves[i]);
		CHECK(frog_systems[i].title && frog_systems[i].title[0]);
		CHECK(frog_systems[i].aliases[0] && frog_systems[i].exts[0] &&
		      frog_systems[i].zip_exts[0]);
		CHECK_EQ(frog_sys_from_id(ids[i]), i);
	}
	CHECK_STR(frog_systems[FROG_SYS_SNES].title, "Super NES");
	CHECK_STR(frog_systems[FROG_SYS_SMS].title, "Master System");
	CHECK_STR(frog_systems[FROG_SYS_GG].title, "Game Gear");
	CHECK_STR(frog_systems[FROG_SYS_PCE].title, "PC Engine");
	CHECK_EQ(frog_sys_from_id("GBA"), FROG_SYS_GBA);
	CHECK_EQ(frog_sys_from_id("psx"), -1);
	CHECK_EQ(frog_sys_from_id(NULL), -1);
}

void t_sys_aliases(void)
{
	static const struct {
		const char *dir;
		int sys;
	} cases[] = {
		/* common folder names */
		{ "SNES", FROG_SYS_SNES },
		{ "Gameboy Advance", FROG_SYS_GBA },
		{ "Sega Genesis", FROG_SYS_GENESIS },
		{ "NES", FROG_SYS_NES },
		{ "Gameboy", FROG_SYS_GB },
		{ "Gameboy Color", FROG_SYS_GBC },
		/* other spellings */
		{ "gb", FROG_SYS_GB },
		{ "Game Boy", FROG_SYS_GB },
		{ "game_boy", FROG_SYS_GB },
		{ "GBC", FROG_SYS_GBC },
		{ "Game Boy Colour", FROG_SYS_GBC },
		{ "game-boy-color", FROG_SYS_GBC },
		{ "GBA", FROG_SYS_GBA },
		{ "Game Boy Advance", FROG_SYS_GBA },
		{ "Famicom", FROG_SYS_NES },
		{ "FC", FROG_SYS_NES },
		{ "Nintendo", FROG_SYS_NES },
		{ "Super Nintendo", FROG_SYS_SNES },
		{ "SFC", FROG_SYS_SNES },
		{ "Super Famicom", FROG_SYS_SNES },
		{ "super_famicom", FROG_SYS_SNES },
		{ "Genesis", FROG_SYS_GENESIS },
		{ "MD", FROG_SYS_GENESIS },
		{ "Mega Drive", FROG_SYS_GENESIS },
		{ "MEGADRIVE", FROG_SYS_GENESIS },
		{ "Sega-Genesis", FROG_SYS_GENESIS },
		{ "SMS", FROG_SYS_SMS },
		{ "Master System", FROG_SYS_SMS },
		{ "Sega Master System", FROG_SYS_SMS },
		{ "Mark III", FROG_SYS_SMS },
		{ "GG", FROG_SYS_GG },
		{ "Game Gear", FROG_SYS_GG },
		{ "sega_game-gear", FROG_SYS_GG },
		{ "Sega", -1 },
		{ "PCE", FROG_SYS_PCE },
		{ "PC Engine", FROG_SYS_PCE },
		{ "TurboGrafx-16", FROG_SYS_PCE },
		{ "TG16", FROG_SYS_PCE },
		{ "PC-FX", -1 },
		{ "PSX", -1 },
		{ "Arcade", -1 },
		{ "", -1 },
		{ " - _", -1 },
		{ "gameboys", -1 },
		{ "art", -1 },
	};
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		int got = frog_sys_from_dirname(cases[i].dir);

		if (got != cases[i].sys)
			fprintf(stderr, "     alias '%s' -> %d, want %d\n", cases[i].dir, got,
				cases[i].sys);
		CHECK_EQ(got, cases[i].sys);
	}
	CHECK_EQ(frog_sys_from_dirname(NULL), -1);
}

void t_sys_exts(void)
{
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GB, "Tetrap.gb"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GB, "TETRAP.GB"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GB, "Crystal.gbc"), 0);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GBC, "Crystal.gbc"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GBC, "Tetrap.gb"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GBC, "x.cgb"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GBA, "Tony Duck's Pro Skater 2.gba"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GBA, "x.gb"), 0);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_NES, "Kitty_s Adventure.nes"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_SNES, "Donkey Zap Country 2 - Daisy_s Trek Quest.smc"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_SNES, "x.SFC"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GENESIS, "Grapes _N Gravel.gen"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GENESIS, "x.md"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GENESIS, "x.bin"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GENESIS, "x.smd"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GENESIS, "x.sms"), 0);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_SMS, "Lynx Boy.sms"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_SMS, "x.SMS"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_SMS, "x.zip"), 1);
	/* the core tells the two machines apart by the file type alone */
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_SMS, "x.gg"), 0);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_SMS, "x.bin"), 0);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GG, "x.gg"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GG, "x.zip"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GG, "x.sms"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GG, "x.bin"), 0);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_PCE, "x.PCE"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_PCE, "x.zip"), 1);
	/* no games on CD */
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_PCE, "x.cue"), 0);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_PCE, "x.chd"), 0);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_PCE, "x.bin"), 0);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GB, "Poketan Red.zip"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_SNES, "a.ZIP"), 1);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GB, "._Tetrap.gb"), 0); /* macOS fork */
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GB, ".hidden.gb"), 0);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GB, "gb"), 0);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_GB, "notes.txt"), 0);
	CHECK_EQ(frog_rom_ext_ok(-1, "a.gb"), 0);
	CHECK_EQ(frog_rom_ext_ok(FROG_SYS_COUNT, "a.gb"), 0);
	CHECK_EQ(frog_is_zip("a.zip"), 1);
	CHECK_EQ(frog_is_zip("a.Zip"), 1);
	CHECK_EQ(frog_is_zip("a.zipx"), 0);
	CHECK_EQ(frog_is_zip("zip"), 0);
}

static void dn(const char *file, const char *want)
{
	char out[FROG_PATH_MAX];

	frog_display_name(file, out, sizeof(out));
	if (strcmp(out, want) != 0)
		fprintf(stderr, "     display '%s' -> '%s', want '%s'\n", file, out, want);
	CHECK_STR(out, want);
}

void t_sys_names(void)
{
	char out[64];

	dn("Super Meteors (Japan, USA) (En,Ja).sfc", "Super Meteors");
	dn("Legend of Zebra, The - Lynx's Awakening DX (USA).zip",
	   "The Legend of Zebra - Lynx's Awakening DX");
	dn("Legend of Zebra - Lynx's Awakening DX.zip", "Legend of Zebra - Lynx's Awakening DX");
	dn("Donkey Zap Country 2 - Daisy_s Trek Quest.smc",
	   "Donkey Zap Country 2 - Daisy_s Trek Quest");
	dn("Poketan Red.zip", "Poketan Red");
	dn("Tony Duck's Pro Skater 2.gba", "Tony Duck's Pro Skater 2");
	dn("Grapes _N Gravel.gen", "Grapes _N Gravel");
	dn("Kitty_s Adventure.nes", "Kitty_s Adventure");
	dn("Boy and His Blob, A - Trouble on Blobolonia (USA).nes",
	   "A Boy and His Blob - Trouble on Blobolonia");
	dn("Lion King, The (Europe).md", "The Lion King");
	dn("Title, The.gb", "The Title");
	dn("Theme Park, The Game.gb", "Theme Park, The Game");
	dn("Game [!] (U) [T+Fre].gb", "Game");
	dn("Mango   Bros.nes", "Mango Bros");
	dn("Sunny - (Beta).md", "Sunny");
	dn("Unclosed (tag.gb", "Unclosed (tag");
	dn("(Beta).gb", "(Beta)");
	dn("[BIOS] (World).gb", "[BIOS] (World)");
	dn("noext", "noext");
	dn(".hidden", ".hidden");
	dn("a.b.c", "a.b");
	dn("Pok\xc3\xa9mon Gold (USA).gbc", "Pok\xc3\xa9mon Gold");
	/* UTF-8-safe truncation */
	frog_display_name("Pok\xc3\xa9mon.gb", out, 5);
	CHECK_STR(out, "Pok");
	frog_display_name("Pok\xc3\xa9mon.gb", out, 6);
	CHECK_STR(out, "Pok\xc3\xa9");
	frog_display_name("abc.gb", out, 1);
	CHECK_STR(out, "");
	frog_display_name(NULL, out, sizeof(out));
	CHECK_STR(out, "");

	frog_rom_key("Poketan Red.zip", out, sizeof(out));
	CHECK_STR(out, "Poketan Red");
	frog_rom_key("Super Meteors (Japan, USA) (En,Ja).sfc", out, sizeof(out));
	CHECK_STR(out, "Super Meteors (Japan, USA) (En,Ja)");
	frog_rom_key("a.b.c", out, sizeof(out));
	CHECK_STR(out, "a.b");
	frog_rom_key("noext", out, sizeof(out));
	CHECK_STR(out, "noext");
	frog_rom_key(".hidden", out, sizeof(out));
	CHECK_STR(out, ".hidden");
}

static int cmp_nat(const void *a, const void *b)
{
	return frog_natcmp(*(const char *const *)a, *(const char *const *)b);
}

void t_sys_natsort(void)
{
	const char *list[] = {
		"Tony Duck's Pro Skater 2.gba", "game 10", "Game 2", "Game 1", "alpha", "Beta",
		"Kitty_s Adventure.nes", "Poketan Red.zip", "Game 02", "x9", "x010",
		"Legend of Zebra - Lynx's Awakening DX.zip", "Donkey Zap Country 2 - Daisy_s Trek Quest.smc",
		"Grapes _N Gravel.gen", "Alpha",
	};
	const char *want[] = {
		"Alpha", "alpha", "Beta", "Donkey Zap Country 2 - Daisy_s Trek Quest.smc", "Game 1",
		"Game 02", "Game 2", "game 10", "Grapes _N Gravel.gen", "Kitty_s Adventure.nes",
		"Legend of Zebra - Lynx's Awakening DX.zip", "Poketan Red.zip",
		"Tony Duck's Pro Skater 2.gba", "x9", "x010",
	};
	size_t i, n = sizeof(list) / sizeof(list[0]);

	CHECK(frog_natcmp("Game 2", "Game 10") < 0);
	CHECK(frog_natcmp("game 2", "Game 10") < 0);
	CHECK(frog_natcmp("Game 10", "Game 2") > 0);
	CHECK(frog_natcmp("a", "B") < 0);
	CHECK(frog_natcmp("B", "a") > 0);
	CHECK(frog_natcmp("x9", "x10") < 0);
	CHECK(frog_natcmp("x010", "x9") > 0);
	CHECK(frog_natcmp("file1a", "file1b") < 0);
	CHECK(frog_natcmp("abc", "abcd") < 0);
	CHECK(frog_natcmp("abc", "abc") == 0);
	CHECK(frog_natcmp("a", "A") != 0);
	CHECK((frog_natcmp("a", "A") > 0) == (frog_natcmp("A", "a") < 0));
	CHECK(frog_natcmp("Game 007", "Game 7") != 0);
	CHECK(frog_natcmp("Game 2 B", "Game 10 A") < 0);
	CHECK(frog_natcmp("18446744073709551616x", "18446744073709551617") < 0); /* > 64 bit */
	CHECK(frog_natcmp("", "a") < 0);
	qsort(list, n, sizeof(list[0]), cmp_nat);
	for (i = 0; i < n; i++)
		CHECK_STR(list[i], want[i]);
}

void t_sys_paths(void)
{
	char out[FROG_PATH_MAX];

	frog_save_path(FROG_SYS_SNES, "Super Meteors", ".sav", out, sizeof(out));
	CHECK_STR(out, FROG_SD "/save/snes/Super Meteors.sav");
	frog_save_path(FROG_SYS_GENESIS, "Grapes _N Gravel", ".sta", out, sizeof(out));
	CHECK_STR(out, FROG_SD "/save/genesis/Grapes _N Gravel.sta");
	frog_save_path(FROG_SYS_GB, "a", ".sav", out, 5); /* too small: empty, never cut */
	CHECK_STR(out, "");
	CHECK_EQ(frog_sram_cap(FROG_SYS_GB, 8192), 128 * 1024 + 64);
	CHECK_EQ(frog_sram_cap(FROG_SYS_GBC, 0), 128 * 1024 + 64);
	CHECK_EQ(frog_sram_cap(FROG_SYS_GBA, 0), 128 * 1024);
	CHECK_EQ(frog_sram_cap(FROG_SYS_NES, 8192), 64 * 1024);
	CHECK_EQ(frog_sram_cap(FROG_SYS_SNES, 2048), 256 * 1024);
	CHECK_EQ(frog_sram_cap(FROG_SYS_GENESIS, 0), 64 * 1024);
	CHECK_EQ(frog_sram_cap(FROG_SYS_SMS, 0), 32 * 1024);
	CHECK_EQ(frog_sram_cap(FROG_SYS_GG, 32768), 32 * 1024);
	CHECK_EQ(frog_sram_cap(FROG_SYS_PCE, 2048), 32 * 1024);
	CHECK_EQ(frog_sram_cap(FROG_SYS_NES, 100000), 100000);
	CHECK_STR(FROG_UI_DAT, FROG_SD "/system/ui/ui.dat");
	CHECK_STR(FROG_CORE_TMP_DIR, FROG_TMP_DIR "/frog2000/core");
}

static void touch(const char *root, const char *rel)
{
	char p[FROG_PATH_MAX], d[FROG_PATH_MAX];
	char *slash;

	snprintf(p, sizeof(p), "%s/%s", root, rel);
	strcpy(d, p);
	slash = strrchr(d, '/');
	*slash = 0;
	CHECK_EQ(frog_mkdirs(d), 0);
	CHECK_EQ(fx_write(p, "x", 1), 0);
}

void t_sys_dirs_art(void)
{
	char dirs[8][FROG_PATH_MAX], out[FROG_PATH_MAX], want[FROG_PATH_MAX];
	int n;

	fx_rm_rf(FROG_SD);
	CHECK_EQ(frog_sys_dirs(FROG_SYS_SNES, dirs, 8), 0); /* no card */
	/* a card with such folders plus extra ones */
	touch(FROG_SD, "rom/SNES/Donkey Zap Country 2 - Daisy_s Trek Quest.smc");
	touch(FROG_SD, "rom/Gameboy Advance/Tony Duck's Pro Skater 2.gba");
	touch(FROG_SD, "rom/Sega Genesis/Grapes _N Gravel.gen");
	touch(FROG_SD, "rom/NES/Kitty_s Adventure.nes");
	touch(FROG_SD, "rom/Gameboy/Poketan Red.zip");
	touch(FROG_SD, "rom/Gameboy Color/Legend of Zebra - Lynx's Awakening DX.zip");
	touch(FROG_SD, "rom/PSX/x.bin");
	touch(FROG_SD, "rom/gba"); /* a file named like a system: not a folder */
	touch(FROG_SD, "ROMS/Super Nintendo/Super Meteors.sfc");
	touch(FROG_SD, "ROMS/.snes/hidden.sfc");
	touch(FROG_SD, "Roms2/SNES/no.sfc");
	touch(FROG_SD, "rom/SNES/art/Donkey Zap Country 2 - Daisy_s Trek Quest.png");
	touch(FROG_SD, "rom/SNES/art/Donkey Zap Country 2 - Daisy_s Trek Quest.jpg");
	touch(FROG_SD, "rom/NES/ART/kitty_s adventure.JPG");
	touch(FROG_SD, "rom/Gameboy/Art/Poketan Red.jpeg");
	touch(FROG_SD, "ROMS/Super Nintendo/art/Super Meteors.jpg");

	n = frog_sys_dirs(FROG_SYS_SNES, dirs, 8);
	CHECK_EQ(n, 2);
	if (n == 2) {
		CHECK_STR(dirs[0], FROG_SD "/ROMS/Super Nintendo");
		CHECK_STR(dirs[1], FROG_SD "/rom/SNES");
	}
	CHECK_EQ(frog_sys_dirs(FROG_SYS_SNES, dirs, 1), 1);
	n = frog_sys_dirs(FROG_SYS_GBA, dirs, 8);
	CHECK_EQ(n, 1);
	CHECK_STR(dirs[0], FROG_SD "/rom/Gameboy Advance");
	n = frog_sys_dirs(FROG_SYS_GENESIS, dirs, 8);
	CHECK(n == 1 && !strcmp(dirs[0], FROG_SD "/rom/Sega Genesis"));
	n = frog_sys_dirs(FROG_SYS_GBC, dirs, 8);
	CHECK(n == 1 && !strcmp(dirs[0], FROG_SD "/rom/Gameboy Color"));
	n = frog_sys_dirs(FROG_SYS_GB, dirs, 8);
	CHECK(n == 1 && !strcmp(dirs[0], FROG_SD "/rom/Gameboy"));
	n = frog_sys_dirs(FROG_SYS_NES, dirs, 8);
	CHECK(n == 1 && !strcmp(dirs[0], FROG_SD "/rom/NES"));

	/* art: exact case first, .png before .jpg */
	CHECK_EQ(frog_art_path(FROG_SYS_SNES, FROG_SD "/rom/SNES",
			       "Donkey Zap Country 2 - Daisy_s Trek Quest", out, sizeof(out)), 0);
	CHECK_STR(out, FROG_SD "/rom/SNES/art/Donkey Zap Country 2 - Daisy_s Trek Quest.png");
	/* any case: folder ART, file .JPG, key in another case */
	CHECK_EQ(frog_art_path(FROG_SYS_NES, FROG_SD "/rom/NES", "Kitty_s Adventure", out,
			       sizeof(out)), 0);
	CHECK_STR(out, FROG_SD "/rom/NES/ART/kitty_s adventure.JPG");
	CHECK_EQ(frog_art_path(FROG_SYS_GB, FROG_SD "/rom/Gameboy", "Poketan Red", out,
			       sizeof(out)), 0);
	CHECK_STR(out, FROG_SD "/rom/Gameboy/Art/Poketan Red.jpeg");
	/* rom_dir NULL: every folder of the system */
	CHECK_EQ(frog_art_path(FROG_SYS_SNES, NULL, "Super Meteors", out, sizeof(out)), 0);
	CHECK_STR(out, FROG_SD "/ROMS/Super Nintendo/art/Super Meteors.jpg");
	CHECK_EQ(frog_art_path(FROG_SYS_SNES, NULL, "Missing", out, sizeof(out)), -ENOENT);
	CHECK_EQ(frog_art_path(FROG_SYS_GBA, FROG_SD "/rom/Gameboy Advance",
			       "Tony Duck's Pro Skater 2", out, sizeof(out)), -ENOENT);
	CHECK_EQ(frog_art_path(FROG_SYS_SNES, FROG_SD "/rom/SNES", "", out, sizeof(out)), -EINVAL);
	CHECK(frog_art_path(FROG_SYS_SNES, FROG_SD "/rom/SNES",
			    "Donkey Zap Country 2 - Daisy_s Trek Quest", out, 10) < 0);

	/* mkdirs */
	snprintf(want, sizeof(want), "%s/a/b//c/", FROG_TMP_DIR "/ft-mkdirs");
	fx_rm_rf(FROG_TMP_DIR "/ft-mkdirs");
	CHECK_EQ(frog_mkdirs(want), 0);
	CHECK_EQ(frog_mkdirs(want), 0);
	CHECK(fx_exists(FROG_TMP_DIR "/ft-mkdirs/a/b/c"));
	CHECK_EQ(fx_write(FROG_TMP_DIR "/ft-mkdirs/file", "x", 1), 0);
	CHECK(frog_mkdirs(FROG_TMP_DIR "/ft-mkdirs/file/sub") < 0);
	CHECK(frog_mkdirs(FROG_TMP_DIR "/ft-mkdirs/file") < 0);
	CHECK_EQ(frog_mkdirs(""), -EINVAL);
}
