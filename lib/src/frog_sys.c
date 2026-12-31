/* SPDX-License-Identifier: MIT
 *
 * frog_sys.c: the fixed system table (docs/design.md §2), SD paths, ROM names and
 * natural sort.
 */
#define _GNU_SOURCE
#include "frog_sys.h"
#include "frog_priv.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>

static const char *const gb_alias[] = { "gb", "gameboy", NULL };
static const char *const gbc_alias[] = { "gbc", "gameboycolor", "gameboycolour", NULL };
static const char *const gba_alias[] = { "gba", "gameboyadvance", NULL };
static const char *const nes_alias[] = { "nes", "famicom", "fc", "nintendo", NULL };
static const char *const snes_alias[] = { "snes", "supernintendo", "sfc", "superfamicom", NULL };
static const char *const md_alias[] = { "genesis", "segagenesis", "md", "megadrive", NULL };
static const char *const sms_alias[] = { "sms", "mastersystem", "segamastersystem", "markiii", "segamarkiii", NULL };
static const char *const gg_alias[] = { "gg", "gamegear", "segagamegear", NULL };
static const char *const pce_alias[] = { "pce", "pcengine", "tg16", "turbografx16", "turbografx", NULL };

static const char *const gb_ext[] = { ".gb", NULL };
static const char *const gbc_ext[] = { ".gbc", ".gb", ".cgb", NULL };
static const char *const gb_zip[] = { ".gb", ".gbc", ".cgb", NULL };
static const char *const gbc_zip[] = { ".gbc", ".gb", ".cgb", NULL };
static const char *const gba_ext[] = { ".gba", NULL };
static const char *const nes_ext[] = { ".nes", NULL };
static const char *const snes_ext[] = { ".sfc", ".smc", NULL };
static const char *const md_ext[] = { ".gen", ".md", ".bin", ".smd", NULL };
static const char *const sms_ext[] = { ".sms", NULL };
/* .sms: the Game Gear cartridges with a Master System game on them; the core
 * goes by this ending */
static const char *const gg_ext[] = { ".gg", ".sms", NULL };
static const char *const pce_ext[] = { ".pce", NULL };

const frog_system_info_t frog_systems[FROG_SYS_COUNT] = {
	[FROG_SYS_GB] = { "gb", "Game Boy", gb_alias, gb_ext, gb_zip, "gambatte", "gambatte" },
	[FROG_SYS_GBC] = { "gbc", "Game Boy Color", gbc_alias, gbc_ext, gbc_zip, "gambatte", "gambatte" },
	[FROG_SYS_GBA] = { "gba", "Game Boy Advance", gba_alias, gba_ext, gba_ext, "gpsp_multicore", "gpsp_multicore" },
	[FROG_SYS_NES] = { "nes", "NES", nes_alias, nes_ext, nes_ext, "quicknes", "quicknes" },
	[FROG_SYS_SNES] = { "snes", "Super NES", snes_alias, snes_ext, snes_ext, "snes", "snes9x2005" },
	[FROG_SYS_GENESIS] = { "genesis", "Genesis", md_alias, md_ext, md_ext, "picodrive", "picodrive" },
	[FROG_SYS_SMS] = { "sms", "Master System", sms_alias, sms_ext, sms_ext, "picodrive", "picodrive" },
	[FROG_SYS_GG] = { "gg", "Game Gear", gg_alias, gg_ext, gg_ext, "picodrive", "picodrive" },
	[FROG_SYS_PCE] = { "pce", "PC Engine", pce_alias, pce_ext, pce_ext, "pce_fast", "pce_fast" },
};

/* Lower case, with ' ', '-' and '_' dropped. */
static void alias_norm(const char *s, char *out, size_t n)
{
	size_t k = 0;

	for (; *s && k + 1 < n; s++) {
		if (*s == ' ' || *s == '-' || *s == '_')
			continue;
		out[k++] = (char)tolower((unsigned char)*s);
	}
	out[k] = 0;
}

int frog_sys_from_dirname(const char *dirname)
{
	char norm[128];
	int sys, i;

	if (!dirname)
		return -1;
	alias_norm(dirname, norm, sizeof(norm));
	if (!norm[0])
		return -1;
	for (sys = 0; sys < FROG_SYS_COUNT; sys++)
		for (i = 0; frog_systems[sys].aliases[i]; i++)
			if (strcmp(norm, frog_systems[sys].aliases[i]) == 0)
				return sys;
	return -1;
}

int frog_sys_from_id(const char *id)
{
	int sys;

	if (!id)
		return -1;
	for (sys = 0; sys < FROG_SYS_COUNT; sys++)
		if (strcasecmp(id, frog_systems[sys].id) == 0)
			return sys;
	return -1;
}

int frog_is_zip(const char *filename)
{
	return filename && frog_has_suffix_ci(filename, ".zip");
}

int frog_rom_ext_ok(int sys, const char *filename)
{
	int i;

	if (sys < 0 || sys >= FROG_SYS_COUNT || !filename)
		return 0;
	/* Hidden files, including the macOS "._name" resource forks that a
	 * Mac leaves on FAT cards, are never ROMs. */
	if (filename[0] == '.')
		return 0;
	if (frog_is_zip(filename))
		return 1;
	for (i = 0; frog_systems[sys].exts[i]; i++)
		if (frog_has_suffix_ci(filename, frog_systems[sys].exts[i]))
			return 1;
	return 0;
}

static int is_dir(const char *parent, const struct dirent *e)
{
	char path[FROG_PATH_MAX];
	struct stat st;

#ifdef DT_DIR
	if (e->d_type == DT_DIR)
		return 1;
	if (e->d_type != DT_UNKNOWN && e->d_type != DT_LNK)
		return 0;
#endif
	if ((size_t)snprintf(path, sizeof(path), "%s/%s", parent, e->d_name) >= sizeof(path))
		return 0;
	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int cmp_path(const void *a, const void *b)
{
	return strcmp((const char *)a, (const char *)b);
}

int frog_sys_dirs(int sys, char dirs[][FROG_PATH_MAX], int max)
{
	char roots[4][FROG_PATH_MAX];
	int nroots = 0, count = 0, r;
	DIR *d;
	struct dirent *e;

	if (sys < 0 || sys >= FROG_SYS_COUNT || max <= 0)
		return 0;
	d = opendir(FROG_SD);
	if (!d)
		return 0;
	while ((e = readdir(d)) && nroots < 4) {
		if (strcasecmp(e->d_name, "rom") != 0 && strcasecmp(e->d_name, "roms") != 0)
			continue;
		if (!is_dir(FROG_SD, e))
			continue;
		if ((size_t)snprintf(roots[nroots], FROG_PATH_MAX, "%s/%s", FROG_SD, e->d_name) <
		    FROG_PATH_MAX)
			nroots++;
	}
	closedir(d);
	qsort(roots, (size_t)nroots, FROG_PATH_MAX, cmp_path);
	for (r = 0; r < nroots && count < max; r++) {
		d = opendir(roots[r]);
		if (!d)
			continue;
		while ((e = readdir(d)) && count < max) {
			if (e->d_name[0] == '.' || frog_sys_from_dirname(e->d_name) != sys)
				continue;
			if (!is_dir(roots[r], e))
				continue;
			if ((size_t)snprintf(dirs[count], FROG_PATH_MAX, "%s/%s", roots[r], e->d_name) <
			    FROG_PATH_MAX)
				count++;
		}
		closedir(d);
	}
	qsort(dirs, (size_t)count, FROG_PATH_MAX, cmp_path);
	return count;
}

/* ---- names ---- */

static size_t ext_dot(const char *s)
{
	const char *dot = strrchr(s, '.');

	return dot && dot != s ? (size_t)(dot - s) : strlen(s);
}

/* Copy at most n-1 bytes, never cutting a UTF-8 sequence. */
static void copy_utf8(char *out, size_t n, const char *s, size_t len)
{
	if (!n)
		return;
	if (len > n - 1) {
		len = n - 1;
		while (len && ((unsigned char)s[len] & 0xc0) == 0x80)
			len--;
	}
	memcpy(out, s, len);
	out[len] = 0;
}

void frog_rom_key(const char *filename, char *out, size_t n)
{
	if (!n)
		return;
	if (!filename) {
		out[0] = 0;
		return;
	}
	copy_utf8(out, n, filename, ext_dot(filename));
}

static int is_space(char c)
{
	return c == ' ' || c == '\t';
}

/* Move a ", The" / ", A" that ends the title, or ends its first part before
 * " - ", to the front. */
static void move_article(char *s, size_t cap)
{
	static const char *const arts[] = { "The", "A", NULL };
	char tmp[FROG_PATH_MAX];
	size_t len = strlen(s), i;
	int a;

	for (i = 0; s[i]; i++) {
		if (s[i] != ',' || s[i + 1] != ' ')
			continue;
		for (a = 0; arts[a]; a++) {
			size_t al = strlen(arts[a]);
			const char *after = s + i + 2 + al;

			if (strncasecmp(s + i + 2, arts[a], al) != 0)
				continue;
			if (*after != 0 && strncmp(after, " - ", 3) != 0)
				continue;
			/* "<art> <s[0..i)><after>" */
			if (len + 2 >= sizeof(tmp) || len + 1 > cap)
				return;
			memcpy(tmp, s + i + 2, al);
			tmp[al] = ' ';
			memcpy(tmp + al + 1, s, i);
			strcpy(tmp + al + 1 + i, after);
			strcpy(s, tmp);
			return;
		}
	}
}

void frog_display_name(const char *filename, char *out, size_t n)
{
	char buf[FROG_PATH_MAX];
	size_t len, i, k = 0;

	if (!n)
		return;
	if (!filename) {
		out[0] = 0;
		return;
	}
	len = ext_dot(filename);
	if (len >= sizeof(buf))
		len = sizeof(buf) - 1;
	/* strip (...) and [...]; an unmatched bracket is kept as text */
	for (i = 0; i < len; i++) {
		char c = filename[i];

		if (c == '(' || c == '[') {
			char close = c == '(' ? ')' : ']';
			const char *end = memchr(filename + i + 1, close, len - i - 1);

			if (end) {
				i = (size_t)(end - filename);
				continue;
			}
		}
		buf[k++] = c;
	}
	buf[k] = 0;
	/* collapse blank runs, trim, drop a dangling " -" left by a tag */
	{
		size_t r, w = 0;

		for (r = 0; buf[r]; r++) {
			if (is_space(buf[r])) {
				if (w && buf[w - 1] != ' ')
					buf[w++] = ' ';
			} else {
				buf[w++] = buf[r];
			}
		}
		while (w && (buf[w - 1] == ' ' || (buf[w - 1] == '-' && w >= 2 && buf[w - 2] == ' ')))
			w--;
		buf[w] = 0;
	}
	move_article(buf, sizeof(buf));
	if (!buf[0]) {
		frog_rom_key(filename, buf, sizeof(buf));
		if (!buf[0])
			copy_utf8(buf, sizeof(buf), filename, strlen(filename));
	}
	copy_utf8(out, n, buf, strlen(buf));
}

static int digit(char c)
{
	return c >= '0' && c <= '9';
}

int frog_natcmp(const char *a, const char *b)
{
	const unsigned char *p = (const unsigned char *)a, *q = (const unsigned char *)b;

	while (*p && *q) {
		if (digit((char)*p) && digit((char)*q)) {
			const unsigned char *ps, *qs;
			size_t lp, lq;

			while (*p == '0' && digit((char)p[1]))
				p++;
			while (*q == '0' && digit((char)q[1]))
				q++;
			for (ps = p; digit((char)*p); p++)
				;
			for (qs = q; digit((char)*q); q++)
				;
			lp = (size_t)(p - ps);
			lq = (size_t)(q - qs);
			if (lp != lq)
				return lp < lq ? -1 : 1;
			{
				int c = memcmp(ps, qs, lp);

				if (c)
					return c < 0 ? -1 : 1;
			}
			continue;
		}
		{
			int cp = tolower(*p), cq = tolower(*q);

			if (cp != cq)
				return cp < cq ? -1 : 1;
		}
		p++;
		q++;
	}
	if (*p || *q)
		return *p ? 1 : -1;
	/* equal for the user: keep the order total and stable */
	{
		int c = strcmp(a, b);

		return c < 0 ? -1 : c > 0;
	}
}

void frog_save_path(int sys, const char *key, const char *ext, char *out, size_t n)
{
	const char *id = sys >= 0 && sys < FROG_SYS_COUNT ? frog_systems[sys].id : "unknown";

	if (!n)
		return;
	if ((size_t)snprintf(out, n, "%s/%s/%s%s", FROG_SAVE_DIR, id, key ? key : "",
			     ext ? ext : "") >= n)
		out[0] = 0; /* never hand out a truncated save path */
}

size_t frog_sram_cap(int sys, size_t current)
{
	size_t cap;

	switch (sys) {
	case FROG_SYS_GB:
	case FROG_SYS_GBC:
		cap = 128 * 1024 + 64;
		break;
	case FROG_SYS_GBA:
		cap = 128 * 1024;
		break;
	case FROG_SYS_NES:
		cap = 64 * 1024;
		break;
	case FROG_SYS_SNES:
		cap = 256 * 1024;
		break;
	case FROG_SYS_GENESIS:
		cap = 64 * 1024;
		break;
	case FROG_SYS_SMS:
	case FROG_SYS_GG:
	case FROG_SYS_PCE: /* 2 KiB, only Populous has 32 */
		cap = 32 * 1024;
		break;
	default:
		cap = 0;
		break;
	}
	return current > cap ? current : cap;
}

/* ---- art ---- */

static const char *const art_exts[] = { ".png", ".jpg", ".jpeg", NULL };

/* Name of the entry in dir equal to want (ASCII case-insensitive), with
 * want_dir: must be a directory.  Exact case wins. */
static int find_ci(const char *dir, const char *want, int want_dir, char *out, size_t n)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	int found = 0;

	if (!d)
		return 0;
	while ((e = readdir(d))) {
		if (strcasecmp(e->d_name, want) != 0)
			continue;
		if (want_dir && !is_dir(dir, e))
			continue;
		if (strlen(e->d_name) < n) {
			strcpy(out, e->d_name);
			found = 1;
			if (strcmp(e->d_name, want) == 0)
				break;
		}
	}
	closedir(d);
	return found;
}

static int art_in(const char *rom_dir, const char *key, char *out, size_t n)
{
	char art[FROG_PATH_MAX], path[FROG_PATH_MAX], name[FROG_PATH_MAX], artname[256];
	struct stat st;
	int i;

	/* fast path: exact case */
	for (i = 0; art_exts[i]; i++) {
		if ((size_t)snprintf(path, sizeof(path), "%s/art/%s%s", rom_dir, key, art_exts[i]) >=
		    sizeof(path))
			return -ENAMETOOLONG;
		if (stat(path, &st) == 0 && S_ISREG(st.st_mode))
			goto found;
	}
	/* any case: the art folder, then the file */
	if (!find_ci(rom_dir, "art", 1, artname, sizeof(artname)))
		return -ENOENT;
	if ((size_t)snprintf(art, sizeof(art), "%s/%s", rom_dir, artname) >= sizeof(art))
		return -ENAMETOOLONG;
	for (i = 0; art_exts[i]; i++) {
		char want[FROG_PATH_MAX];

		if ((size_t)snprintf(want, sizeof(want), "%s%s", key, art_exts[i]) >= sizeof(want))
			return -ENAMETOOLONG;
		if (!find_ci(art, want, 0, name, sizeof(name)))
			continue;
		if ((size_t)snprintf(path, sizeof(path), "%s/%s", art, name) >= sizeof(path))
			return -ENAMETOOLONG;
		if (stat(path, &st) == 0 && S_ISREG(st.st_mode))
			goto found;
	}
	return -ENOENT;
found:
	if (strlen(path) >= n)
		return -ENAMETOOLONG;
	strcpy(out, path);
	return 0;
}

int frog_art_path(int sys, const char *rom_dir, const char *key, char *out, size_t n)
{
	char dirs[8][FROG_PATH_MAX];
	int count, i, r = -ENOENT;

	if (!key || !key[0] || !out || !n)
		return -EINVAL;
	if (rom_dir)
		return art_in(rom_dir, key, out, n);
	count = frog_sys_dirs(sys, dirs, 8);
	for (i = 0; i < count; i++) {
		r = art_in(dirs[i], key, out, n);
		if (r == 0)
			return 0;
	}
	return r == 0 ? 0 : -ENOENT;
}

int frog_mkdirs(const char *path)
{
	char buf[FROG_PATH_MAX];
	size_t len, i;
	struct stat st;

	if (!path || !path[0])
		return -EINVAL;
	len = strlen(path);
	if (len >= sizeof(buf))
		return -ENAMETOOLONG;
	memcpy(buf, path, len + 1);
	while (len > 1 && buf[len - 1] == '/')
		buf[--len] = 0;
	for (i = 1; i <= len; i++) {
		if (buf[i] != '/' && buf[i] != 0)
			continue;
		buf[i] = 0;
		if (mkdir(buf, 0755) < 0 && errno != EEXIST) {
			int e = errno;

			if (stat(buf, &st) < 0 || !S_ISDIR(st.st_mode))
				return -e;
		}
		if (i < len)
			buf[i] = '/';
	}
	if (stat(buf, &st) < 0)
		return -errno;
	return S_ISDIR(st.st_mode) ? 0 : -ENOTDIR;
}
