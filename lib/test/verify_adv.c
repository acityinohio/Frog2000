/* SPDX-License-Identifier: MIT
 *
 * verify_adv.c: adversarial checks of libfrog written by the verifier
 * (independent of the unit tests).  Built by verify_adv.sh natively with
 * ASan/UBSan from the library sources and for MIPS (qemu-mipsel) against
 * the mipshost archive.  argv[1] = fixture dir (verify_fixtures.py).
 * Prints "ok"/"FAIL" per check and "FINDING" for behaviour worth reporting.
 */
#define _GNU_SOURCE
#include "frog_ab.h"
#include "frog_draw.h"
#include "frog_fb.h"
#include "frog_image.h"
#include "frog_sys.h"
#include "frog_zip.h"
#include "frog_pad.h"
#include "frog_batt.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <malloc.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
static const char *FIX;

#define CK(c, ...)                                                    \
	do {                                                          \
		if (c) {                                              \
			printf("ok   ");                              \
		} else {                                              \
			printf("FAIL ");                              \
			fails++;                                      \
		}                                                     \
		printf(__VA_ARGS__);                                  \
		printf("\n");                                         \
	} while (0)

/* ---- allocation tracking (linked with --wrap=malloc,...) ---- */
void *__real_malloc(size_t);
void *__real_realloc(void *, size_t);
void *__real_calloc(size_t, size_t);
void __real_free(void *);
static size_t cur, peak, nallocs;
#define HDR 16
void *__wrap_malloc(size_t n)
{
	unsigned char *p = __real_malloc(n + HDR);

	if (!p)
		return NULL;
	*(size_t *)p = n;
	cur += n;
	nallocs++;
	if (cur > peak)
		peak = cur;
	return p + HDR;
}
void __wrap_free(void *q)
{
	unsigned char *p = q;

	if (!p)
		return;
	p -= HDR;
	cur -= *(size_t *)p;
	__real_free(p);
}
void *__wrap_calloc(size_t a, size_t b)
{
	void *p = __wrap_malloc(a * b);

	if (p)
		memset(p, 0, a * b);
	return p;
}
void *__wrap_realloc(void *q, size_t n)
{
	unsigned char *p;
	size_t old;

	if (!q)
		return __wrap_malloc(n);
	p = (unsigned char *)q - HDR;
	old = *(size_t *)p;
	p = __real_realloc(p, n + HDR);
	if (!p)
		return NULL;
	*(size_t *)p = n;
	cur = cur - old + n;
	nallocs++;
	if (cur > peak)
		peak = cur;
	return p + HDR;
}

static int count_fds(void)
{
	DIR *d = opendir("/proc/self/fd");
	struct dirent *e;
	int n = 0;

	if (!d)
		return -1;
	while ((e = readdir(d)))
		if (e->d_name[0] != '.')
			n++;
	closedir(d);
	return n - 1; /* the DIR's own fd */
}

static char *fix(const char *name)
{
	static char buf[8][1024];
	static int k;
	char *b = buf[k++ & 7];

	snprintf(b, 1024, "%s/%s", FIX, name);
	return b;
}

static int read_all(const char *path, uint8_t **data, size_t *n)
{
	struct stat st;
	int fd = open(path, O_RDONLY | O_CLOEXEC);

	if (fd < 0 || fstat(fd, &st) < 0)
		return -1;
	*n = (size_t)st.st_size;
	*data = malloc(*n + 1);
	if (read(fd, *data, *n) != (ssize_t)*n) {
		close(fd);
		return -1;
	}
	close(fd);
	return 0;
}

static int write_all(const char *path, const void *d, size_t n)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	int r;

	if (fd < 0)
		return -1;
	r = write(fd, d, n) == (ssize_t)n ? 0 : -1;
	close(fd);
	return r;
}

static int utf8_valid(const char *s)
{
	const unsigned char *p = (const unsigned char *)s;

	while (*p) {
		int n = *p < 0x80 ? 0 : (*p & 0xe0) == 0xc0 ? 1 : (*p & 0xf0) == 0xe0 ? 2 :
			(*p & 0xf8) == 0xf0 ? 3 : -1;
		int i;

		if (n < 0)
			return 0;
		for (i = 1; i <= n; i++)
			if ((p[i] & 0xc0) != 0x80)
				return 0;
		p += n + 1;
	}
	return 1;
}

/* ------------------------------------------------------------------ */
static void v_sys(void)
{
	char dirs[8][FROG_PATH_MAX], out[FROG_PATH_MAX];
	int n, i;
	char gba[FROG_PATH_MAX];

	n = frog_sys_dirs(FROG_SYS_GBA, dirs, 8);
	for (i = 0; i < n; i++)
		printf("     gba dir: %s\n", dirs[i]);
	CK(n == 3, "sys_dirs GBA finds rom/Gameboy Advance + ROMS/gba + ROMS/GAME_BOY_ADVANCE (%d)", n);
	CK(frog_sys_dirs(FROG_SYS_GBA, dirs, 1) == 1, "sys_dirs honours max");
	n = frog_sys_dirs(FROG_SYS_GENESIS, dirs, 8);
	CK(n == 1 && strstr(dirs[0], "Sega Genesis"), "sys_dirs GENESIS: a file named megadrive is skipped (%d)", n);
	n = frog_sys_dirs(FROG_SYS_SNES, dirs, 8);
	CK(n == 1, "sys_dirs SNES: ._SNES skipped (%d)", n);
	n = frog_sys_dirs(FROG_SYS_GBC, dirs, 8);
	CK(n == 1 && strstr(dirs[0], "Gameboy Color"), "sys_dirs GBC: Gameboy Color");
	CK(frog_sys_dirs(-1, dirs, 8) == 0 && frog_sys_dirs(FROG_SYS_COUNT, dirs, 8) == 0,
	   "sys_dirs bad sys");

	snprintf(gba, sizeof(gba), "%s/rom/Gameboy Advance", FROG_SD);
	CK(frog_art_path(FROG_SYS_GBA, gba, "Tony Hawk's \"Pro\" Skater 2", out, sizeof(out)) == 0 &&
		   strstr(out, "/ART/TONY HAWK'S \"PRO\" SKATER 2.PNG"),
	   "art: ART/ folder + upper-case .PNG with quotes (%s)", out);
	CK(frog_art_path(FROG_SYS_GBA, NULL, "Tony Hawk's \"Pro\" Skater 2", out, sizeof(out)) == 0,
	   "art: lookup through the system folders");
	CK(frog_art_path(FROG_SYS_GBA, gba, "jpegkey", out, sizeof(out)) == 0 && strstr(out, ".jpeg"),
	   "art: .jpeg");
	CK(frog_art_path(FROG_SYS_GBA, gba, "dir", out, sizeof(out)) == -ENOENT,
	   "art: a directory named dir.png is not art");
	CK(frog_art_path(FROG_SYS_GBA, gba, "missing", out, sizeof(out)) == -ENOENT, "art: missing");
	CK(frog_art_path(FROG_SYS_GBA, gba, "Tony Hawk's \"Pro\" Skater 2", out, 10) == -ENAMETOOLONG,
	   "art: small out buffer");
	{
		char sd_nes[FROG_PATH_MAX];

		snprintf(sd_nes, sizeof(sd_nes), "%s/rom/NES", FROG_SD);
		CK(frog_art_path(FROG_SYS_NES, sd_nes, "Game 1 (USA)", out, sizeof(out)) == -ENOENT,
		   "art: no art folder at all");
	}

	/* names */
	{
		char big[2048], o[FROG_PATH_MAX], small[64];
		size_t k = 0;

		for (i = 0; i < 300; i++) {
			big[k++] = (char)0xc3;
			big[k++] = (char)0xa9;
		}
		strcpy(big + k, " (USA).gb");
		frog_display_name(big, o, sizeof(o));
		if (!utf8_valid(o))
			printf("FINDING display_name of a 600-byte UTF-8 name ends in a cut UTF-8 sequence "
			       "(len %zu, last byte 0x%02x)\n",
			       strlen(o), (unsigned char)o[strlen(o) - 1]);
		CK(utf8_valid(o), "display_name: 600-byte UTF-8 name gives valid UTF-8 (len %zu)", strlen(o));
		frog_display_name(big, small, sizeof(small));
		CK(utf8_valid(small) && strlen(small) <= 63, "display_name: small buffer valid UTF-8");
		frog_rom_key(big, small, sizeof(small));
		CK(utf8_valid(small), "rom_key: small buffer valid UTF-8");
		frog_display_name("Game \"Quoted\" 'x' (USA).gb", o, sizeof(o));
		CK(strcmp(o, "Game \"Quoted\" 'x'") == 0, "display_name quotes: [%s]", o);
		frog_display_name("  Spaces   Galore  (J) .nes", o, sizeof(o));
		CK(strcmp(o, "Spaces Galore") == 0, "display_name spaces: [%s]", o);
		frog_save_path(FROG_SYS_GB, big, ".sav", o, sizeof(o));
		CK(o[0] == 0, "save_path: too long -> empty");
	}
}

static int cmp_nat(const void *a, const void *b)
{
	return frog_natcmp(*(char *const *)a, *(char *const *)b);
}

static void v_natsort(void)
{
	static char store[1200][64];
	char *v[1200];
	DIR *d;
	struct dirent *e;
	char nes[FROG_PATH_MAX];
	int n = 0, i, j, bad = 0, anti = 0;
	uint32_t s = 12345;

	snprintf(nes, sizeof(nes), "%s/rom/NES", FROG_SD);
	d = opendir(nes);
	while (d && (e = readdir(d)) && n < 1000)
		if (e->d_name[0] != '.')
			snprintf(store[n++], 64, "%.63s", e->d_name);
	if (d)
		closedir(d);
	CK(n == 1000, "1000-entry folder read (%d)", n);
	for (i = 0; i < 200; i++) {
		int len = 1 + (int)((s = s * 1103515245u + 12345u) >> 16) % 12, k;
		static const char al[] = "aAbB0123 09.-_\xc3\xa9zZ";

		for (k = 0; k < len; k++) {
			s = s * 1103515245u + 12345u;
			store[n][k] = al[(s >> 16) % (sizeof(al) - 1)];
		}
		store[n][len] = 0;
		n++;
	}
	for (i = 0; i < n; i++)
		v[i] = store[i];
	qsort(v, (size_t)n, sizeof(v[0]), cmp_nat);
	for (i = 0; i + 1 < n; i++)
		if (frog_natcmp(v[i], v[i + 1]) > 0)
			bad++;
	for (i = 0; i < n; i += 7)
		for (j = 0; j < n; j += 11) {
			int a = frog_natcmp(v[i], v[j]), b = frog_natcmp(v[j], v[i]);

			if ((a > 0) - (a < 0) != -((b > 0) - (b < 0)))
				anti++;
			if (i < j && a > 0)
				bad++;
		}
	CK(bad == 0 && anti == 0, "natcmp: total order over 1200 names (bad %d, antisym %d)", bad, anti);
	{
		int g2 = -1, g10 = -1;

		for (i = 0; i < n; i++) {
			if (!strcmp(v[i], "Game 2 (USA).nes"))
				g2 = i;
			if (!strcmp(v[i], "Game 10 (USA).nes"))
				g10 = i;
		}
		CK(g2 >= 0 && g2 < g10, "natcmp: Game 2 before Game 10");
	}
}

static void v_zip(void)
{
	static const char *const gba[] = { ".gba", NULL };
	static const char *const nes[] = { ".nes", NULL };
	static const char *const sfc[] = { ".sfc", ".smc", NULL };
	static const char *const gb[] = { ".gb", ".gbc", ".cgb", NULL };
	uint8_t *rom, *zip;
	size_t romn, zipn, n;
	void *data;
	char inner[256];
	uint32_t us;
	int r, len, ok_wrong = 0, crashes = 0, accepted = 0, other_entry = 0;
	uint32_t s = 99;
	char tpath[1024];

	read_all(fix("rom.bin"), &rom, &romn);
	r = frog_zip_extract(fix("multi.zip"), gba, &data, &n, inner, sizeof(inner));
	CK(r == 0 && n == romn && !memcmp(data, rom, n) && !strcmp(inner, "Game Name (USA).GBA"),
	   "zip several files + macOS junk: picks [%s] r=%d", inner, r);
	if (!r)
		free(data);
	r = frog_zip_find(fix("multi.zip"), gba, inner, 8, &us);
	CK(r == 0 && strlen(inner) == 7 && us == romn, "zip_find truncates inner name safely");
	r = frog_zip_extract(fix("datadesc.zip"), nes, &data, &n, NULL, 0);
	CK(r == 0 && n == romn && !memcmp(data, rom, n), "zip with data descriptors r=%d", r);
	if (!r)
		free(data);
	r = frog_zip_extract(fix("stored.zip"), sfc, &data, &n, NULL, 0);
	CK(r == 0 && n == romn && !memcmp(data, rom, n), "zip stored r=%d", r);
	if (!r)
		free(data);
	r = frog_zip_extract(fix("fakeeocd.zip"), gb, &data, &n, NULL, 0);
	if (r)
		printf("FINDING zip whose comment holds a fake end-of-central-directory record: r=%d\n", r);
	CK(r == 0 || r == -EBADMSG || r == -ENOENT, "zip fake EOCD in comment: r=%d (no crash)", r);
	if (!r)
		free(data);
	r = frog_zip_extract(fix("zip64.zip"), gb, &data, &n, NULL, 0);
	CK(r == -ENOTSUP || r == 0, "zip64 entry: r=%d", r);
	if (!r) {
		printf("     (zip64 extra on a small entry: sizes are 32-bit, accepted)\n");
		free(data);
	}
	CK(frog_zip_extract(fix("empty.zip"), gb, &data, &n, NULL, 0) == -ENOENT, "empty zip -> ENOENT");
	CK(frog_zip_extract(fix("junkonly.zip"), gb, &data, &n, NULL, 0) == -ENOENT, "junk-only zip -> ENOENT");
	CK(frog_zip_extract(fix("short.zip"), gb, &data, &n, NULL, 0) == -ENOENT, "1-char name at CD end");
	CK(frog_zip_extract(fix("nonexist.zip"), gb, &data, &n, NULL, 0) == -ENOENT, "missing zip");
	CK(frog_zip_extract(FIX, gb, &data, &n, NULL, 0) < 0, "directory as zip -> error");
	snprintf(tpath, sizeof(tpath), "%s/no/such/dir/out.gba", FIX);
	CK(frog_zip_extract_to(fix("multi.zip"), gba, tpath, NULL, 0) == -ENOENT, "extract_to missing dir");

	/* truncation at every length, then random single-byte corruption */
	read_all(fix("multi.zip"), &zip, &zipn);
	snprintf(tpath, sizeof(tpath), "%s/t.zip", FIX);
	for (len = 0; len < (int)zipn; len++) {
		write_all(tpath, zip, (size_t)len);
		r = frog_zip_extract(tpath, gba, &data, &n, NULL, 0);
		if (r == 0) {
			accepted++;
			if (n != romn || memcmp(data, rom, n))
				ok_wrong++;
			free(data);
		} else if (r > 0) {
			crashes++;
		}
	}
	CK(ok_wrong == 0 && crashes == 0, "zip truncated at all %zu lengths: %d accepted, %d wrong", zipn,
	   accepted, ok_wrong);
	accepted = 0;
	for (len = 0; len < 3000; len++) {
		uint8_t save;
		size_t at;

		s = s * 1103515245u + 12345u;
		at = (s >> 8) % zipn;
		save = zip[at];
		zip[at] ^= (uint8_t)(1u << ((s >> 4) & 7));
		write_all(tpath, zip, zipn);
		zip[at] = save;
		r = frog_zip_extract(tpath, gba, &data, &n, inner, sizeof(inner));
		if (r == 0) {
			static const char *const others[] = { "junk-resource-fork", "junk2", "junk3",
							      "junk4", "second", NULL };
			int k, legit = n == romn && !memcmp(data, rom, n);

			for (k = 0; others[k]; k++)
				if (n == strlen(others[k]) && !memcmp(data, others[k], n))
					legit = 2;
			accepted++;
			if (legit == 2)
				other_entry++;
			if (!legit) {
				ok_wrong++;
				printf("     flip at %zu bit %u -> accepted %zu bytes from [%s]\n", at,
				       (s >> 4) & 7, n, inner);
			}
			free(data);
		}
	}
	CK(ok_wrong == 0, "zip 3000 random bit flips: %d accepted (%d another valid entry), %d with data of no entry",
	   accepted, other_entry, ok_wrong);
	free(zip);
	free(rom);
}

static void v_image(void)
{
	static uint16_t box[144 * 192];
	const uint16_t bg = 0x1234;
	int r, i, ok;
	char dpath[1024];

#define IMG(name) frog_image_load_fit(fix(name), box, 144, 192, bg)
	r = IMG("one.png");
	ok = r == 0 && box[0] == bg && box[96 * 144 + 72] == FROG_RGB565(255, 0, 0) &&
	     box[(24) * 144 + 0] == FROG_RGB565(255, 0, 0) && box[23 * 144] == bg;
	CK(ok, "image 1x1 -> 144x144 centred, bg above (r=%d)", r);
	CK(IMG("tall1x4096.png") == 0, "image 1x4096");
	CK(IMG("wide4096x1.png") == 0, "image 4096x1");
	CK(IMG("wide4097x1.png") == -E2BIG, "image 4097x1 -> E2BIG");
	peak = cur;
	{
		size_t base = cur;

		r = IMG("mpx1024.png");
		printf("     1024x1024 RGB PNG: r=%d peak heap during decode %.1f MiB\n", r,
		       (double)(peak - base) / 1048576.0);
		CK(r == 0, "image 1 Mpx accepted");
	}
	r = IMG("mpx1025.png");
	CK(r == -E2BIG, "image 1025x1024 rejected E2BIG (r=%d)", r);
	if (r == -E2BIG)
		printf("FINDING frog_image rejects 1025x1024 with -E2BIG; frog_image.h documents -E2BIG "
		       "only for sources larger than 4096x4096\n");
	r = IMG("boxart1200x1600.jpg");
	if (r)
		printf("FINDING a 1200x1600 JPEG box-art scan (30 KB file) is rejected r=%d: art shows as "
		       "missing\n", r);
	CK(1, "image 1200x1600 jpg r=%d", r);
	CK(IMG("prog.jpg") == 0, "image progressive JPEG");
	CK(IMG("greyalpha.png") == 0, "image grey+alpha");
	CK(IMG("palette.png") == 0, "image palette");
	CK(IMG("sixteen.png") == 0, "image 16-bit");
	r = IMG("transparent.png");
	ok = r == 0;
	for (i = 0; i < 144 * 192; i++)
		if (box[i] != bg)
			ok = 0;
	CK(ok, "image fully transparent -> all bg (r=%d)", r);
	CK(IMG("trunc.png") == -EINVAL, "image truncated PNG -> EINVAL");
	CK(IMG("empty.png") == -EINVAL, "image empty file -> EINVAL");
	CK(IMG("notimage.png") == -EINVAL, "image garbage -> EINVAL");
	CK(IMG("bomb.png") == -E2BIG, "image 4000x4000 header bomb -> E2BIG");
	CK(IMG("badidat.png") == -EINVAL, "image corrupt IDAT -> EINVAL");
	CK(IMG("missing.png") == -ENOENT, "image missing -> ENOENT");
	snprintf(dpath, sizeof(dpath), "%s", FIX);
	CK(frog_image_load_fit(dpath, box, 144, 192, bg) == -EINVAL, "image directory -> EINVAL");
	CK(frog_image_load_fit(fix("one.png"), box, 0, 192, bg) == -EINVAL, "image zero box");
	CK(frog_image_load_fit(fix("one.png"), box, 1, 1, bg) == 0 && box[0] == FROG_RGB565(255, 0, 0),
	   "image into a 1x1 box");
#undef IMG
}

static void v_draw(void)
{
	static uint16_t px[320 * 240];
	frog_canvas_t c = { px, 320, 240, 320 };
	int i, n;

	memset(px, 0, sizeof(px));
	frog_fill(&c, 10, 0, INT_MAX, 1, 0xffff);
	for (n = 0, i = 10; i < 320; i++)
		n += px[i] == 0xffff;
	if (n != 310)
		printf("FINDING frog_fill(x=10, w=INT_MAX) fills %d of 310 pixels (int overflow in the clip on "
		       "32-bit long)\n", n);
	CK(1, "fill with w=INT_MAX: %d/310 filled", n);
	memset(px, 0, sizeof(px));
	frog_fill(&c, INT_MIN, INT_MIN, INT_MAX, INT_MAX, 0xffff);
	frog_text(&c, INT_MAX - 3, 5, "abc", 0xffff, FROG_FONT_8x16);
	frog_text(&c, -INT_MAX, 5, "abc", 0xffff, FROG_FONT_8x16);
	frog_text_scroll(&c, 300, 100, "long marquee text", 0xffff, FROG_FONT_12x24, 100, -50);
	frog_text_fit(&c, 310, 230, "\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9", 0xffff, 0, 40);
	frog_dim(&c, -5, -5, 400, 400);
	frog_blit(&c, -100, -100, px, 320, 240, 320);
	CK(1, "extreme coordinates: no crash");
	/* text_fit: UTF-8 counted as glyphs */
	{
		int w = frog_text_fit(&c, 0, 0, "\xc3\xa9\xc3\xa9\xc3\xa9", 0xffff, FROG_FONT_8x16, 24);

		CK(w == 24, "text_fit: 3 two-byte glyphs fit 24 px exactly (w=%d)", w);
		w = frog_text_fit(&c, 0, 0, "abcdefghijklmnopqrstu", 0xffff, FROG_FONT_8x16, 160);
		CK(w == 160, "text_fit: 21 chars into 20 cells = 18 + \"..\" (w=%d)", w);
	}
}

static void v_ab(void)
{
	char dir[1024], path[1100];
	static uint8_t p1[1000], p2[900], got[8192];
	frog_ab_id_t id;
	size_t len;
	uint64_t seq;
	struct rlimit old, lim;
	int r, k, spins;

	memset(&id, 0, sizeof(id));
	id.kind = FROG_AB_KIND_SRAM;
	id.system = FROG_SYS_GBA;
	strcpy(id.core, "gpsp_multicore");
	for (k = 0; k < 1000; k++)
		p1[k] = (uint8_t)k;
	for (k = 0; k < 900; k++)
		p2[k] = (uint8_t)(k * 3);
	snprintf(dir, sizeof(dir), "%s/ab", FIX);
	frog_mkdirs(dir);
	snprintf(path, sizeof(path), "%s/x.sav", dir);
	unlink(path);
	CK(frog_ab_async_init(4096) == 0, "async_init");
	CK(frog_ab_write(path, &id, p1, 1000, 1000) == 0, "ab create");

	/* async failure: RLIMIT_FSIZE below half B makes the writer's pwrite fail */
	signal(SIGXFSZ, SIG_IGN);
	getrlimit(RLIMIT_FSIZE, &old);
	lim = old;
	lim.rlim_cur = 4096;
	setrlimit(RLIMIT_FSIZE, &lim);
	r = frog_ab_write_async(path, &id, p2, 900, 1000);
	CK(r == 0, "async started (r=%d)", r);
	r = frog_ab_wait();
	CK(r == -EFBIG, "frog_ab_wait() reports the writer's failure (r=%d, want %d)", r, -EFBIG);
	r = frog_ab_write_async(path, &id, p2, 900, 1000);
	for (spins = 0; frog_ab_busy() && spins < 5000; spins++)
		usleep(1000);
	r = frog_ab_wait();
	if (r == 0)
		printf("FINDING an async write failure reaped by frog_ab_busy() is lost: frog_ab_wait() "
		       "then returns 0\n");
	CK(1, "after busy() reaped a failed writer, wait() = %d", r);
	setrlimit(RLIMIT_FSIZE, &old);
	r = frog_ab_read(path, &id, got, sizeof(got), &len, &seq);
	CK(r == 0 && len == 1000 && !memcmp(got, p1, 1000) && seq == 1, "after failed async: old save intact");

	/* truncation of a two-save file at every length */
	{
		int wrong = 0, okn = 0, errn = 0, recov = 0;
		uint8_t *file;
		size_t fn;
		long L;

		unlink(path);
		frog_ab_write(path, &id, p1, 1000, 1000);
		frog_ab_write(path, &id, p2, 900, 1000);
		read_all(path, &file, &fn);
		for (L = 0; L <= (long)fn; L += 7) {
			char tp[1200];

			snprintf(tp, sizeof(tp), "%s/t%ld.sav", dir, L % 2);
			write_all(tp, file, (size_t)L);
			r = frog_ab_read(tp, &id, got, sizeof(got), &len, &seq);
			if (r == 0) {
				okn++;
				if (!((len == 1000 && !memcmp(got, p1, 1000)) ||
				      (len == 900 && !memcmp(got, p2, 900))))
					wrong++;
			} else {
				errn++;
			}
			if (frog_ab_write(tp, &id, p1, 1000, 1000) == 0 &&
			    frog_ab_read(tp, &id, got, sizeof(got), &len, &seq) == 0 && len == 1000 &&
			    !memcmp(got, p1, 1000))
				recov++;
		}
		CK(wrong == 0 && recov == okn + errn,
		   "ab truncation sweep: %d loads, %d errors, %d wrong, %d/%d recovered by next save", okn,
		   errn, wrong, recov, okn + errn);
		free(file);
	}
	/* parent path is a regular file */
	{
		char bad[1200];

		snprintf(bad, sizeof(bad), "%s/x.sav/child.sav", dir);
		r = frog_ab_write(bad, &id, p1, 10, 10);
		CK(r == -ENOTDIR || r == -EEXIST, "ab write below a file: r=%d", r);
		r = frog_ab_write_async(bad, &id, p1, 10, 10);
		CK(r < 0, "ab async write below a file: r=%d", r);
	}
	CK(frog_mkdirs("") == -EINVAL, "mkdirs empty");
	{
		char m[1200];

		snprintf(m, sizeof(m), "%s/x.sav/sub", dir);
		frog_ab_write(path, &id, p1, 10, 10);
		CK(frog_mkdirs(m) == -ENOTDIR, "mkdirs through a file -> ENOTDIR");
		snprintf(m, sizeof(m), "%s/a/b/c///", dir);
		CK(frog_mkdirs(m) == 0, "mkdirs with trailing slashes");
	}
}

static void one_launch(int i)
{
	static const char *const gba[] = { ".gba", NULL };
	static uint16_t box[144 * 192], frame[320 * 240];
	char path[1100], out[FROG_PATH_MAX], dirs[8][FROG_PATH_MAX];
	static uint8_t p[3000], got[4000];
	frog_ab_id_t id;
	void *data;
	size_t n, len;
	uint64_t seq;
	uint32_t sz, crc;
	frog_batt_t b;

	memset(&id, 0, sizeof(id));
	id.kind = FROG_AB_KIND_STATE;
	memset(p, i, sizeof(p));
	snprintf(path, sizeof(path), "%s/ab/launch.sta", FIX);
	frog_fb_open();
	frog_fb_present(frame);
	frog_pad_open();
	frog_pad_scan();
	frog_batt_init(&b, 0);
	frog_sys_dirs(FROG_SYS_GBA, dirs, 8);
	frog_art_path(FROG_SYS_GBA, NULL, "Tony Hawk's \"Pro\" Skater 2", out, sizeof(out));
	frog_art_path(FROG_SYS_GBA, NULL, "missing", out, sizeof(out));
	frog_image_load_fit(fix("prog.jpg"), box, 144, 192, 0);
	frog_image_load_fit(fix("trunc.png"), box, 144, 192, 0);
	frog_image_load_fit(fix("mpx1025.png"), box, 144, 192, 0);
	if (frog_zip_extract(fix("multi.zip"), gba, &data, &n, NULL, 0) == 0)
		free(data);
	frog_zip_extract(fix("junkonly.zip"), gba, &data, &n, NULL, 0);
	snprintf(out, sizeof(out), "%s/rom.gba", FIX);
	frog_zip_extract_to(fix("multi.zip"), gba, out, NULL, 0);
	frog_rom_identity_file(out, &sz, &crc);
	frog_ab_write(path, &id, p, sizeof(p), 4000);
	frog_ab_write_async(path, &id, p, sizeof(p), 4000);
	frog_ab_has_valid(path, &id);
	frog_ab_read(path, &id, got, sizeof(got), &len, &seq);
	frog_ab_wait();
	frog_fb_close();
}

static void v_leaks(void)
{
	int fd0, fd1, i;
	size_t h0, h1;

	one_launch(0);
	one_launch(1);
	fd0 = count_fds();
	h0 = cur;
	for (i = 0; i < 50; i++)
		one_launch(i + 2);
	fd1 = count_fds();
	h1 = cur;
	CK(fd0 == fd1, "50 launches: fds %d -> %d", fd0, fd1);
	CK(h0 == h1, "50 launches: live heap bytes %zu -> %zu (allocations %zu)", h0, h1, nallocs);
}

int main(int argc, char **argv)
{
	FIX = argc > 1 ? argv[1] : ".";
	setvbuf(stdout, NULL, _IOLBF, 0);
	v_sys();
	v_natsort();
	v_zip();
	v_image();
	v_draw();
	v_ab();
	v_leaks();
	printf("verify_adv: %d failures\n", fails);
	return fails ? 1 : 0;
}
