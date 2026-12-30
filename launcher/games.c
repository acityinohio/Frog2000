/* SPDX-License-Identifier: MIT
 *
 * games.c: ROM and benchmark-job discovery for frog2000-launcher (docs/design.md §2,
 * §5.1).  Every folder of a system (frog_sys_dirs: /rom and /roms, every
 * alias, any letter case) is listed; files are kept when frog_rom_ext_ok()
 * accepts them (hidden files and macOS "._" forks never are), folders are
 * skipped (an "art" folder is remembered for the box-art lookup).  The list
 * lives in a static table and a static string pool and is sorted naturally
 * and case-insensitively by display title.
 *
 * Titles (docs/design.md §5.4): an identified ROM shows its No-Intro name cleaned
 * for display (frog_title_display: tags stripped, ", The" moved); any
 * other its file name (frog_title_from_file: '_' read as a space or an
 * apostrophe).  When two entries of the list would show the same title,
 * each gets the tags of its No-Intro name (or file name) that the others
 * do not share ("Tetris (Japan)" / "Tetris (Rev 1)"), and if that still
 * leaves two alike, its file type ("(zip)").
 */
#define _GNU_SOURCE
#include "launcher.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static game_t game_table[L_MAX_GAMES];
static char name_pool[L_POOL_BYTES];
static glist_t the_list = { .sys = -1, .g = game_table, .pool = name_pool };
/* frog_sys_dirs() output, static: 8 x 512 bytes is too much stack to
 * repeat in every caller. */
static char sys_dirs[L_MAX_DIRS][FROG_PATH_MAX];

glist_t *games_list(void)
{
	return &the_list;
}

/* Jobs of earlier cards: never listed, even when a copy over an older card
 * left them there (frog_snd_retire() deletes them at the next start). */
static const char *const retired_jobs[] = { "screen-picker.fbench", "sound-picker.fbench",
						   "sound-compare.fbench", "audiotest.fbench",
						   "disptest.fbench", NULL };

int bench_name_ok(const char *name)
{
	size_t n = strlen(name);
	int i;

	for (i = 0; retired_jobs[i]; i++)
		if (strcasecmp(name, retired_jobs[i]) == 0)
			return 0;
	return name[0] != '.' && n > 7 && strcasecmp(name + n - 7, ".fbench") == 0;
}

/* 1 directory, 0 other, -1 cannot tell */
static int entry_is_dir(const char *dir, const struct dirent *e)
{
	char path[FROG_PATH_MAX];
	struct stat st;

#ifdef DT_DIR
	if (e->d_type == DT_DIR)
		return 1;
	if (e->d_type == DT_REG)
		return 0;
#endif
	if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, e->d_name) >= sizeof(path))
		return -1;
	if (stat(path, &st) < 0)
		return -1;
	return S_ISDIR(st.st_mode) ? 1 : S_ISREG(st.st_mode) ? 0 : -1;
}

static int name_ok(int sys, const char *name)
{
	return sys == L_SYS_BENCH ? bench_name_ok(name) : frog_rom_ext_ok(sys, name);
}

static int dirs_of(int sys)
{
	if (sys == L_SYS_BENCH) {
		snprintf(sys_dirs[0], FROG_PATH_MAX, "%s", FROG_BENCH_DIR);
		return 1;
	}
	return frog_sys_dirs(sys, sys_dirs, L_MAX_DIRS);
}

static uint32_t pool_add(glist_t *l, const char *s)
{
	size_t n = strlen(s) + 1;
	uint32_t off = l->used;

	if (n > L_POOL_BYTES - l->used)
		return UINT32_MAX;
	memcpy(l->pool + off, s, n);
	l->used += (uint32_t)n;
	return off;
}

/* Scan one folder.  l == NULL: count only. */
static int scan_dir(glist_t *l, int dir_index, const char *dir, int sys)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	int count = 0;

	if (!d)
		return 0;
	while ((e = readdir(d))) {
		const char *name = e->d_name;
		int isdir;

		if (l)
			menu_look();
		if (name[0] == '.')
			continue;
		isdir = entry_is_dir(dir, e);
		if (isdir) {
			if (isdir > 0 && l && strcasecmp(name, "art") == 0)
				l->dir_art[dir_index] = 1;
			continue;
		}
		if (!name_ok(sys, name))
			continue;
		/* a path the launcher could not hand to the player */
		if (strlen(dir) + 1 + strlen(name) >= FROG_PATH_MAX)
			continue;
		count++;
		if (!l)
			continue;
		if (l->n >= L_MAX_GAMES) {
			l->truncated = 1;
			continue;
		}
		{
			char disp[FROG_PATH_MAX];
			game_t *g = &l->g[l->n];
			uint32_t used = l->used;

			if (sys == L_SYS_BENCH)
				frog_rom_key(name, disp, sizeof(disp));
			else
				frog_title_from_file(name, disp, sizeof(disp));
			memset(g, 0, sizeof(*g));
			g->file = pool_add(l, name);
			g->disp = pool_add(l, disp);
			if (g->file == UINT32_MAX || g->disp == UINT32_MAX) {
				l->used = used;
				l->truncated = 1;
				continue;
			}
			g->base = g->disp;
			g->dir = (uint8_t)dir_index;
			g->art = ART_UNKNOWN;
			g->id = ID_UNKNOWN;
			g->name = -1;
			g->pimg = -1;
			l->n++;
		}
	}
	closedir(d);
	return count;
}

int games_count(int sys)
{
	int nd = dirs_of(sys), i, count = 0;

	for (i = 0; i < nd; i++)
		count += scan_dir(NULL, i, sys_dirs[i], sys);
	return count;
}

static const glist_t *sort_list;

/* "Omni-Bench" (every test in one go) comes first in the Benchmark list. */
static int is_omni(const glist_t *l, const game_t *g)
{
	return l->sys == L_SYS_BENCH && strcasecmp(l->pool + g->file, "Omni-Bench.fbench") == 0;
}

int bench_omni_first(const glist_t *l)
{
	return l->n > 0 && is_omni(l, &l->g[0]);
}

static int cmp_game(const void *pa, const void *pb)
{
	const game_t *a = pa, *b = pb;
	int c = is_omni(sort_list, b) - is_omni(sort_list, a);

	if (!c)
		c = frog_natcmp(sort_list->pool + a->disp, sort_list->pool + b->disp);
	if (c)
		return c;
	c = frog_natcmp(sort_list->pool + a->file, sort_list->pool + b->file);
	if (c)
		return c;
	return (int)a->dir - (int)b->dir;
}

int games_load(glist_t *l, int sys)
{
	int i, sel = 0, codes = 0;

	l->sys = sys;
	l->n = 0;
	l->used = 0;
	l->truncated = 0;
	l->ndirs = dirs_of(sys);
	for (i = 0; i < l->ndirs; i++) {
		memcpy(l->dirs[i], sys_dirs[i], FROG_PATH_MAX);
		l->dir_art[i] = 0;
		scan_dir(l, i, l->dirs[i], sys);
	}
	if (sys != L_SYS_BENCH) {
		ident_open(sys);
		for (i = 0; i < l->n; i++) {
			menu_look();
			ident_quick(l, i);
			if (codes < L_IDENT_CODES_OPEN)
				codes += ident_code(l, i);
			if (l->g[i].id == ID_KNOWN)
				games_set_title(l, i);
		}
	}
	games_finish(l, &sel);
	if (sys != L_SYS_BENCH)
		ident_loaded(l);
	return l->n;
}

/* Replace the string at *off with s unless equal; 1 when it changed.  own:
 * nothing else points at the old string, a shorter one goes into its place
 * (thousands of games fit the pool that way).  A full pool keeps the old
 * string. */
static int pool_set(glist_t *l, uint32_t *off, const char *s, int own)
{
	uint32_t o;

	if (strcmp(l->pool + *off, s) == 0)
		return 0;
	if (own && strlen(s) < strlen(l->pool + *off)) {
		strcpy(l->pool + *off, s);
		return 1;
	}
	o = pool_add(l, s);
	if (o == UINT32_MAX)
		return 0;
	*off = o;
	return 1;
}

int games_set_title(glist_t *l, int i)
{
	char name[FROG_PATH_MAX], disp[FROG_PATH_MAX];
	game_t *g = &l->g[i];

	if (l->sys == L_SYS_BENCH)
		return 0;
	if (g->id == ID_KNOWN && ident_name(l, i, name, sizeof(name)) == 0)
		frog_title_display(name, disp, sizeof(disp));
	else
		frog_title_from_file(game_file(l, i), disp, sizeof(disp));
	/* disp follows base below: the old title is nobody else's */
	if (!pool_set(l, &g->base, disp, 1))
		return 0;
	g->disp = g->base;
	return 1;
}

static int cmp_base(const void *pa, const void *pb)
{
	const game_t *a = &sort_list->g[*(const int *)pa], *b = &sort_list->g[*(const int *)pb];
	int c = strcasecmp(sort_list->pool + a->base, sort_list->pool + b->base);

	return c ? c : *(const int *)pa - *(const int *)pb;
}

#define MAX_TAGS 8

/* the tags of game i: of its No-Intro name when identified, else of its
 * file name; into buf, as (pointer, length) pairs */
static int tags_of(glist_t *l, int i, char *buf, size_t n, const char **t, size_t *tl)
{
	int k = 0;

	if (ident_name(l, i, buf, n) != 0)
		frog_rom_key(game_file(l, i), buf, n);
	while (k < MAX_TAGS && frog_title_tag(buf, k, &t[k], &tl[k]))
		k++;
	return k;
}

static int has_tag(const char *const *t, const size_t *tl, int n, const char *tag, size_t len)
{
	int k;

	for (k = 0; k < n; k++)
		if (tl[k] == len && strncasecmp(t[k], tag, len) == 0)
			return 1;
	return 0;
}

/* Disambiguate the group ord[a..b) of equal base titles. */
static int disambiguate(glist_t *l, const int *ord, int a, int b)
{
	static char names[2][FROG_PATH_MAX];
	static unsigned char how[L_MAX_GAMES]; /* bit 0: file type, bit 1: file name */
	char disp[FROG_PATH_MAX];
	const char *t[MAX_TAGS], *o[MAX_TAGS];
	size_t tl[MAX_TAGS], ol[MAX_TAGS];
	int i, j, k, nt, no, changed = 0;

	for (i = a; i < b; i++) {
		game_t *g = &l->g[ord[i]];
		size_t len;

		nt = tags_of(l, ord[i], names[0], sizeof(names[0]), t, tl);
		snprintf(disp, sizeof(disp), "%s", l->pool + g->base);
		len = strlen(disp);
		for (k = 0; k < nt; k++) {
			int common = 1;

			/* a tag every other member has too says nothing */
			for (j = a; j < b && common; j++) {
				if (j == i)
					continue;
				no = tags_of(l, ord[j], names[1], sizeof(names[1]), o, ol);
				common = has_tag(o, ol, no, t[k], tl[k]);
			}
			if (common || len + 1 + tl[k] >= sizeof(disp))
				continue;
			disp[len++] = ' ';
			memcpy(disp + len, t[k], tl[k]);
			len += tl[k];
			disp[len] = 0;
		}
		changed |= pool_set(l, &g->disp, disp, g->disp != g->base);
	}
	/* still alike (same tags): every entry of such a set gets the file
	 * type when that tells them apart (a .gb and a .zip of one dump),
	 * else the file name (two copies of one dump, both .nes).  Decided
	 * for all entries first, then applied, so no entry stays bare. */
	for (i = a; i < b; i++) {
		const char *ei = strrchr(game_file(l, ord[i]), '.');

		how[i - a] = 0;
		for (j = a; j < b; j++) {
			const char *ej = strrchr(game_file(l, ord[j]), '.');

			if (i == j || strcasecmp(l->pool + l->g[ord[i]].disp, l->pool + l->g[ord[j]].disp))
				continue;
			how[i - a] |= ei && ej && strcasecmp(ei, ej) ? 1 : 2;
		}
	}
	for (i = a; i < b; i++) {
		const char *f = game_file(l, ord[i]), *ext = strrchr(f, '.');

		if (!how[i - a])
			continue;
		if ((how[i - a] & 2) || !ext)
			snprintf(disp, sizeof(disp), "%s (%s)", l->pool + l->g[ord[i]].disp, f);
		else
			snprintf(disp, sizeof(disp), "%s (%s)", l->pool + l->g[ord[i]].disp, ext + 1);
		changed |= pool_set(l, &l->g[ord[i]].disp, disp, l->g[ord[i]].disp != l->g[ord[i]].base);
	}
	return changed;
}

int games_finish(glist_t *l, int *sel)
{
	static int ord[L_MAX_GAMES];
	uint32_t sel_file = l->n && *sel >= 0 && *sel < l->n ? l->g[*sel].file : UINT32_MAX;
	int i, changed = 0;

	sort_list = l;
	if (l->sys != L_SYS_BENCH) {
		for (i = 0; i < l->n; i++)
			ord[i] = i;
		qsort(ord, (size_t)l->n, sizeof(ord[0]), cmp_base);
		for (i = 0; i < l->n;) {
			int j = i + 1;

			while (j < l->n && !strcasecmp(l->pool + l->g[ord[i]].base,
						       l->pool + l->g[ord[j]].base))
				j++;
			if (j - i > 1)
				changed |= disambiguate(l, ord, i, j);
			else
				changed |= pool_set(l, &l->g[ord[i]].disp, l->pool + l->g[ord[i]].base,
						    1);
			i = j;
		}
	}
	for (i = 1; i < l->n && !changed; i++)
		if (cmp_game(&l->g[i - 1], &l->g[i]) > 0)
			changed = 1;
	if (!changed)
		return 0;
	qsort(l->g, (size_t)l->n, sizeof(l->g[0]), cmp_game);
	for (i = 0; i < l->n; i++)
		if (l->g[i].file == sel_file)
			*sel = i;
	return 1;
}

const char *game_file(const glist_t *l, int i)
{
	return l->pool + l->g[i].file;
}

const char *game_disp(const glist_t *l, int i)
{
	return l->pool + l->g[i].disp;
}

int game_path(const glist_t *l, int i, char *out, size_t n)
{
	if ((size_t)snprintf(out, n, "%s/%s", l->dirs[l->g[i].dir], game_file(l, i)) >= n) {
		if (n)
			out[0] = 0;
		return -ENAMETOOLONG;
	}
	return 0;
}

void game_key(const glist_t *l, int i, char *out, size_t n)
{
	frog_rom_key(game_file(l, i), out, n);
}

/* FNV-1a 64 over the system id and the full path. */
uint64_t game_id(const glist_t *l, int i)
{
	uint64_t h = 0xcbf29ce484222325ull;
	const char *parts[3];
	int p;

	parts[0] = l->dirs[l->g[i].dir];
	parts[1] = "/";
	parts[2] = game_file(l, i);
	h ^= (uint64_t)(unsigned)l->sys;
	h *= 0x100000001b3ull;
	for (p = 0; p < 3; p++) {
		const unsigned char *s = (const unsigned char *)parts[p];

		while (*s) {
			h ^= *s++;
			h *= 0x100000001b3ull;
		}
	}
	return h ? h : 1;
}

/* Remove everything below dir (unzipped ROMs and the cores' scratch
 * folder a crashed player left in /tmp/frog2000), keeping dir itself.
 * Symlinks are removed, never followed. */
static void rm_tree(const char *dir, int depth)
{
	char path[FROG_PATH_MAX];
	DIR *d;
	struct dirent *e;
	int pass;

	/* Unlinking while reading a directory may skip entries: repeat until
	 * a pass removes nothing (at most a few passes). */
	for (pass = 0; pass < 4; pass++) {
		int removed = 0;

		d = opendir(dir);
		if (!d)
			return;
		while ((e = readdir(d))) {
			struct stat st;

			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
				continue;
			if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, e->d_name) >= sizeof(path))
				continue;
			if (lstat(path, &st) < 0)
				continue;
			if (S_ISDIR(st.st_mode)) {
				if (depth < 8)
					rm_tree(path, depth + 1);
				if (rmdir(path) == 0)
					removed++;
			} else if (unlink(path) == 0) {
				removed++;
			}
		}
		closedir(d);
		if (!removed)
			break;
	}
}

void rm_children(const char *dir)
{
	rm_tree(dir, 0);
}
