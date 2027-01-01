/* SPDX-License-Identifier: MIT
 *
 * memhog.c: guest-side helper of the memory scenario
 * (test/qemu/s14_bigrom.py).  Built static PIE for the SF2000 like
 * test/guest; one binary, several personalities by argv[0]:
 *
 * frogbench-memprobe-*   a bench "binary": prints /proc/meminfo and
 *                        /proc/buddyinfo (with the largest free order) to
 *                        stdout, so a frogbench-run results file records
 *                        the memory state between jobs (also with the
 *                        shipped binaries, which print no "# mem" lines),
 *                        and exits 0.
 * frogbench-memhogbg-*   a bench "binary": starts the background hog (see
 *                        "bg" below) and exits 0 once it holds its memory.
 * anything else          the low-memory wrapper: installed as
 *                        /mnt/sd/system/cores/frog2000-<core> with the real
 *                        player next to it as frog2000-<core>.real.  What it
 *                        does depends on /mnt/sd/system/memhog-mode:
 *   (absent) "hog"       drops the page cache, takes every free block of
 *                        order >= 10 (4 MiB) so none is left, gives back
 *                        memory in pieces that cannot merge into an
 *                        order-10 block until MemFree >= HOG_FREE_KB, then
 *                        frees exactly one block of the order the real
 *                        player's execve needs (its ELF image + 128 KiB
 *                        stack: order 10, QuickNES's 9), runs the real
 *                        player (vfork + execv, same arguments) and exits
 *                        with its status.  A memory-loaded 4 MiB ROM then
 *                        cannot be had however the player tries: the
 *                        graceful "not enough memory" path runs for real.
 *   "hold12"             drops the page cache, leaves exactly one free
 *                        16 MiB block (unmovable, with an unmovable 4 MiB
 *                        block for the player's execve), then runs the
 *                        real player: an 8 MiB GBC ROM loads only if the
 *                        player's ROM buffer leaves that block to
 *                        Gambatte's own copy (frog_rombuf_alloc /
 *                        frog_mem_hold_order); details at the code.
 *   "two12"              drops the page cache, takes every free block of
 *                        order >= 10, then gives back two whole 16 MiB
 *                        blocks and two 4 MiB blocks (for the player's
 *                        execve and its other start-up allocations): no
 *                        8 MiB block is free, so an 8 MiB ROM
 *                        buffer splits one 16 MiB block and Gambatte's own
 *                        copy needs the other.  Before that it reads
 *                        /mnt/sd/system/memhog-fill (if present) so the
 *                        page cache drains the movable free lists, as late
 *                        in a session.  Reading the ROM must not
 *                        leave page cache in it (frog_zip.h: the page cache
 *                        takes the largest free block when the movable
 *                        lists run dry; s14 ui cycle failure, order:12).
 *   "bg SECONDS"         starts a background hog (execs itself as
 *                        "memhog-daemon"): it takes every free block of
 *                        order >= 10 (4 MiB), so no program whose image
 *                        needs one (every player but QuickNES's) can be
 *                        exec'd, gives back HOG_FREE_KB in blocks of 2 MiB,
 *                        holds the rest for SECONDS and exits; the wrapper
 *                        exits 0 as soon as the hog holds its memory (the
 *                        launcher then shows no toast).
 * frogbench-crcprobe-*,  diagnosis (below).
 * frogbench-ioprobe-*
 *
 * Markers on /dev/kmsg: "frog2000-test: memhog ..." (tg.h).
 */
#include "tg.h"

#include <signal.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/wait.h>

#define MiB (1u << 20)
#define HOG_FREE_KB (20 * 1024)
#define HOG_MAX 64

static char buf[8192];

static long read_file(const char *p)
{
	int fd = open(p, O_RDONLY);
	long n = 0;

	buf[0] = 0;
	if (fd < 0)
		return -1;
	for (;;) {
		ssize_t r = read(fd, buf + n, sizeof(buf) - 1 - (size_t)n);

		if (r <= 0)
			break;
		n += r;
	}
	buf[n] = 0;
	close(fd);
	return n;
}

static long mem_free_kb(void)
{
	char *p;

	if (read_file("/proc/meminfo") < 0 || !(p = strstr(buf, "MemFree:")))
		return -1;
	return strtol(p + 8, NULL, 10);
}

/* Largest order with a free block (all zones), or -1. */
static int max_order(long *counts, int n)
{
	char *line, *save = NULL;
	int best = -1;

	for (int i = 0; i < n; i++)
		counts[i] = 0;
	if (read_file("/proc/buddyinfo") < 0)
		return -1;
	for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
		char *z = strstr(line, "zone");
		char *q;
		int o = 0;

		if (!z)
			continue;
		q = z + 4;
		while (*q == ' ')
			q++;
		while (*q && *q != ' ')
			q++; /* zone name */
		while (*q && o < n) {
			char *e;
			long v = strtol(q, &e, 10);

			if (e == q)
				break;
			counts[o] += v;
			if (v > 0 && o > best)
				best = o;
			o++;
			q = e;
		}
	}
	return best;
}

static void state(const char *what)
{
	long c[14];
	int mo = max_order(c, 14);

	tg_mark("memhog %s free_kb=%ld max_order=%d o9=%ld o10=%ld o11=%ld o12=%ld", what,
		mem_free_kb(), mo, c[9], c[10], c[11], c[12]);
}

/* Free 8 and 16 MiB blocks per migrate type (/proc/pagetypeinfo), so the
 * log shows which list a request of that order is served from. */
static void types(const char *what)
{
	static char pb[8192];
	char out[400], *line, *save = NULL;
	int fd = open("/proc/pagetypeinfo", O_RDONLY), n = 0;
	ssize_t r;
	size_t got = 0;

	if (fd < 0)
		return;
	while (got < sizeof(pb) - 1 && (r = read(fd, pb + got, sizeof(pb) - 1 - got)) > 0)
		got += (size_t)r;
	close(fd);
	pb[got] = 0;
	out[0] = 0;
	for (line = strtok_r(pb, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
		char *t = strstr(line, "type "), *q, *e;
		long v[14];
		int k = 0;

		if (!t || !strstr(line, "zone"))
			continue;
		t += 5;
		while (*t == ' ')
			t++;
		q = t;
		while (*q && *q != ' ')
			q++;
		if (q - t > 12 || !*q)
			continue;
		*q++ = 0;
		while (k < 14) {
			v[k] = strtol(q, &e, 10);
			if (e == q)
				break;
			q = e;
			k++;
		}
		if (k > 12 && (v[11] || v[12]))
			n += snprintf(out + n, sizeof(out) - (size_t)n, " %s:o11=%ld,o12=%ld", t, v[11], v[12]);
		if (n >= (int)sizeof(out) - 40)
			break;
	}
	tg_mark("memhog %s types%s", what, out[0] ? out : " none");
}

/* The buddy order execve of path needs (fs/binfmt_elf_nommu.c: the
 * PT_LOAD span plus a 128 KiB stack in one mapping), or 10. */
static int exec_order(const char *path)
{
	unsigned char eh[52], ph[32];
	uint32_t lo = 0xffffffffu, hi = 0, pages;
	int fd = open(path, O_RDONLY), o = 0;

	if (fd < 0)
		return 10;
	if (pread(fd, eh, sizeof(eh), 0) == (ssize_t)sizeof(eh) && !memcmp(eh, "\177ELF", 4)) {
		uint32_t phoff = eh[28] | eh[29] << 8 | eh[30] << 16 | (uint32_t)eh[31] << 24;
		unsigned phnum = eh[44] | eh[45] << 8;

		for (unsigned i = 0; i < phnum && i < 64; i++) {
			uint32_t va, ms;

			if (pread(fd, ph, sizeof(ph), (off_t)(phoff + i * 32u)) != (ssize_t)sizeof(ph))
				break;
			if (ph[0] != 1 || ph[1] || ph[2] || ph[3])
				continue;
			va = ph[8] | ph[9] << 8 | ph[10] << 16 | (uint32_t)ph[11] << 24;
			ms = ph[20] | ph[21] << 8 | ph[22] << 16 | (uint32_t)ph[23] << 24;
			if (va < lo)
				lo = va;
			if (va + ms > hi)
				hi = va + ms;
		}
	}
	close(fd);
	if (hi <= lo)
		return 10;
	pages = ((hi - lo + 4095u) >> 12) + (0x20000u >> 12);
	while ((1u << o) < pages)
		o++;
	return o;
}

static void drop_caches(void)
{
	int fd;

	sync();
	fd = open("/proc/sys/vm/drop_caches", O_WRONLY);
	if (fd >= 0) {
		(void)!write(fd, "3\n", 2);
		close(fd);
	}
}

static void *grab(size_t len)
{
	void *p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

	return p == MAP_FAILED ? NULL : p;
}

static int probe(void)
{
	long c[14];
	int mo;

	if (read_file("/proc/meminfo") > 0)
		fputs(buf, stdout);
	if (read_file("/proc/buddyinfo") > 0)
		fputs(buf, stdout);
	mo = max_order(c, 14);
	printf("memprobe max_order=%d o10=%ld o11=%ld o12=%ld\n", mo, c[10], c[11], c[12]);
	return 0;
}

/* frogbench-ioprobe-*: reads argv[1] with read() and again with pread()
 * in 16 KiB pieces at the same offsets, reports the first difference. */
static int ioprobe(const char *path)
{
	static unsigned char a[16384], b2[16384];
	int fd = open(path, O_RDONLY), fd2 = open(path, O_RDONLY);
	long long off = 0, bad = 0, shortr = 0;

	if (fd < 0 || fd2 < 0) {
		printf("ioprobe: cannot open %s\n", path);
		return 1;
	}
	for (;;) {
		ssize_t n = read(fd, a, sizeof(a)), m;

		if (n <= 0)
			break;
		m = pread(fd2, b2, (size_t)n, (off_t)off);
		if (m != n)
			shortr++;
		if (m != n || memcmp(a, b2, (size_t)n)) {
			if (!bad)
				printf("ioprobe: first difference at %lld (read %zd, pread %zd)\n", off, n, m);
			bad++;
		}
		off += n;
	}
	printf("ioprobe: %s bytes=%lld bad_pieces=%lld short=%lld\n", path, off, bad, shortr);
	return 0;
}

/* frogbench-crcprobe-* FILE CRCS: per 64 KiB CRC-32 of FILE against the
 * host's list CRCS (one hex value per line); reports the bad chunks, then
 * drops the page cache and reads again (cache vs card). */
static uint32_t crc_tab[256];

static uint32_t crc32b(uint32_t c, const unsigned char *p, size_t n)
{
	if (!crc_tab[1])
		for (uint32_t i = 0; i < 256; i++) {
			uint32_t v = i;

			for (int k = 0; k < 8; k++)
				v = v & 1 ? 0xedb88320u ^ (v >> 1) : v >> 1;
			crc_tab[i] = v;
		}
	c = ~c;
	while (n--)
		c = crc_tab[(c ^ *p++) & 0xff] ^ (c >> 8);
	return ~c;
}

static int crcprobe(const char *path, const char *list)
{
	static unsigned char a[65536];
	static char lb[65536];
	int pass, fd;

	fd = open(list, O_RDONLY);
	if (fd < 0)
		return 1;
	lb[read(fd, lb, sizeof(lb) - 1) > 0 ? sizeof(lb) - 1 : 0] = 0;
	close(fd);
	for (pass = 0; pass < 3; pass++) {
		char *lp = lb;
		long long off = 0;
		int bad = 0;

		fd = open(path, O_RDONLY);
		for (;;) {
			size_t got = 0;
			ssize_t n;

			while (got < sizeof(a) && (n = read(fd, a + got, sizeof(a) - got)) > 0)
				got += (size_t)n;
			if (!got)
				break;
			if (crc32b(0, a, got) != (uint32_t)strtoul(lp, &lp, 16)) {
				if (bad < 8)
					printf("crcprobe pass %d: bad chunk at %lld\n", pass, off);
				if (!bad) {
					char dp[600];
					int dfd;

					snprintf(dp, sizeof(dp), "%s.bad%d-%lld", list, pass, off);
					dfd = open(dp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
					if (dfd >= 0) {
						(void)!write(dfd, a, got);
						close(dfd);
					}
				}
				bad++;
			}
			off += (long long)got;
		}
		close(fd);
		printf("crcprobe pass %d: %s bytes=%lld bad_chunks=%d\n", pass, path, off, bad);
		if (pass != 1)
			continue; /* pass 1 reads the cache pass 0 filled */
		sync();
		fd = open("/proc/sys/vm/drop_caches", O_WRONLY);
		if (fd >= 0) {
			(void)!write(fd, "3\n", 2);
			close(fd);
		}
	}
	return 0;
}

/* "memhog-daemon SECONDS FD": every free block of order >= 10, held for
 * SECONDS but for HOG_FREE_KB in single blocks of order 9; one byte on FD once
 * they are held. */
static int daemon_main(long secs, int fd)
{
	static void *held[HOG_MAX];
	static size_t held_len[HOG_MAX];
	size_t n = 0, last;
	struct timespec ts;

	for (size_t len = 16 * MiB; len >= 4 * MiB; len /= 2)
		while (n < HOG_MAX && (held[n] = grab(len)) != NULL)
			held_len[n++] = len;
	/* from the last one: give it back and take its first half, a quarter, ... so that 2 MiB of it stay free, whose
	 * neighbour is ours (the only free block of that order is the one just given back) */
	for (last = n; last > 0 && mem_free_kb() < HOG_FREE_KB; ) {
		size_t len = held_len[--last];

		munmap(held[last], len);
		held[last] = NULL;
		while ((len /= 2) >= 2 * MiB && n < HOG_MAX && (held[n] = grab(len)) != NULL)
			held_len[n++] = len;
	}
	state("bg holding");
	types("bg holding");
	(void)!write(fd, "1", 1);
	close(fd);
	ts.tv_sec = secs;
	ts.tv_nsec = 0;
	while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
		;
	tg_mark("memhog bg done after %ld s (%zu blocks)", secs, n);
	return 0;
}

/* Starts the daemon (vfork + exec of ourselves), returns when it holds. */
static int start_bg(const char *self, long secs)
{
	static char a1[32], a2[16];
	char *av[5];
	int p[2];
	char c;
	pid_t pid;

	if (pipe(p) < 0)
		return 97;
	snprintf(a1, sizeof(a1), "%ld", secs);
	snprintf(a2, sizeof(a2), "%d", p[1]);
	av[0] = (char *)"memhog-daemon";
	av[1] = a1;
	av[2] = a2;
	av[3] = NULL;
	pid = vfork();
	if (pid == 0) {
		execv(self, av);
		_exit(127);
	}
	close(p[1]);
	if (pid < 0)
		return 99;
	while (read(p[0], &c, 1) < 0 && errno == EINTR)
		;
	close(p[0]);
	tg_mark("memhog bg started pid=%d for %ld s", (int)pid, secs);
	return 0;
}

static int run_real(char **argv)
{
	static char real[512];
	pid_t pid;
	int st;

	if (snprintf(real, sizeof(real), "%s.real", argv[0]) >= (int)sizeof(real))
		return 98;
	pid = vfork();
	if (pid == 0) {
		execv(real, argv);
		_exit(127);
	}
	if (pid < 0)
		return 99;
	while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
		;
	tg_mark("memhog child status=0x%x", st);
	if (WIFSIGNALED(st)) {
		signal(WTERMSIG(st), SIG_DFL);
		raise(WTERMSIG(st));
		_exit(128 + WTERMSIG(st));
	}
	return WEXITSTATUS(st);
}

int main(int argc, char **argv)
{
	static void *big[HOG_MAX], *keep[HOG_MAX];
	static size_t big_len[HOG_MAX];
	static char real[512], mode[64];
	size_t nb = 0, nk = 0;
	const char *b = strrchr(argv[0], '/');
	int fd, eo;
	long c[14];

	b = b ? b + 1 : argv[0];
	if (!strncmp(b, "frogbench-memprobe", 18))
		return probe();
	if (!strncmp(b, "frogbench-crcprobe", 18))
		return argc > 2 ? crcprobe(argv[argc - 2], argv[argc - 1]) : 1;
	if (!strncmp(b, "frogbench-ioprobe", 17))
		return argc > 1 ? ioprobe(argv[1]) : 1;
	if (!strcmp(b, "memhog-daemon"))
		return argc > 2 ? daemon_main(strtol(argv[1], NULL, 10), (int)strtol(argv[2], NULL, 10)) : 1;
	if (!strncmp(b, "frogbench-memhogbg", 18))
		return start_bg(argv[0], 40);
	fd = open("/mnt/sd/system/memhog-mode", O_RDONLY);
	if (fd >= 0) {
		ssize_t r = read(fd, mode, sizeof(mode) - 1);

		mode[r > 0 ? r : 0] = 0;
		close(fd);
	}
	if (!strncmp(mode, "bg", 2))
		return start_bg(argv[0], mode[2] ? strtol(mode + 2, NULL, 10) : 30);
	drop_caches();
	state("start");
	if (!strncmp(mode, "hold12", 6)) {
		/* Every free 16 MiB block, then two of them back: one as an
		 * unmovable 4 MiB block (the player's execve and its small
		 * allocations are served from the unmovable free list first,
		 * smallest block first, and leave the 16 MiB block alone) and
		 * one whole, unmovable too, as the only free 16 MiB block.
		 * The movable 8 MiB blocks stay free.  A ROM buffer of 8 MiB is
		 * then served from that 16 MiB block (the smallest unmovable
		 * block that fits) unless the player holds it while it maps
		 * the buffer (frog_mem_hold_order); Gambatte's own 8 MiB +
		 * 64 KiB copy needs it next. */
		long n12;

		(void)max_order(c, 14);
		for (n12 = c[12]; n12 > 0 && nb < HOG_MAX && (big[nb] = grab(16 * MiB)) != NULL; n12--)
			nb++;
		if (nb >= 2) {
			munmap(big[--nb], 16 * MiB);
			keep[nk++] = grab(8 * MiB);
			keep[nk++] = grab(4 * MiB);
			munmap(big[--nb], 16 * MiB);
		}
		state("hold12 ready");
		types("hold12 ready");
		return run_real(argv);
	}
	if (!strncmp(mode, "two12", 5)) {
		/* 16 MiB, 8 MiB, 4 MiB blocks, all of them; then one 8 MiB grab
		 * becomes 4 MiB held + 4 MiB free (the execve's block, unmovable,
		 * the smallest that fits), and two 16 MiB grabs go back whole */
		size_t n16 = 0, i8[2] = { HOG_MAX, HOG_MAX }, n8 = 0;

		for (size_t len = 16 * MiB; len >= 4 * MiB; len /= 2)
			while (nb < HOG_MAX && (big[nb] = grab(len)) != NULL) {
				big_len[nb] = len;
				if (len == 16 * MiB)
					n16++;
				else if (len == 8 * MiB && n8 < 2)
					i8[n8++] = nb;
				nb++;
			}
		state("two12 grabbed");
		/* page cache over all the rest: the movable free lists run dry
		 * (a long session's state), so the next page-cache page is
		 * taken from the largest free block of another type */
		static const char *rom_zip;
		const char *fill[3] = { "/mnt/sd/system/memhog-fill", NULL, real };

		/* the player's own file last (the most recently used pages are
		 * the last to be reclaimed): its execve reads it, and that page
		 * cache would otherwise be what splits a 16 MiB block.  Before
		 * it, a zipped ROM's last 256 KiB: the player reads the zip's
		 * central directory (content_rom_size) before its stage=start
		 * mark, and with the movable lists dry that read alone split a
		 * 16 MiB block (the zipped case never
		 * reached o11=0 o12=2); the data the test is about (the ROM's
		 * compressed stream) is still read cold */
		snprintf(real, sizeof(real), "%s.real", argv[0]);
		for (int a = 1; argv[a]; a++) {
			size_t l = strlen(argv[a]);

			if (!strncmp(argv[a], "--rom=", 6) && l > 10 && !strcasecmp(argv[a] + l - 4, ".zip"))
				rom_zip = argv[a] + 6;
		}
		fill[1] = rom_zip;
		for (size_t f = 0; f < 3; f++) {
			static char fb[65536];

			if (!fill[f])
				continue;
			fd = open(fill[f], O_RDONLY);
			if (fd < 0)
				continue;
			if (f == 1) {
				off_t end = lseek(fd, 0, SEEK_END);

				(void)lseek(fd, end > 256 * 1024 ? end - 256 * 1024 : 0, SEEK_SET);
			}
			while (read(fd, fb, sizeof(fb)) > 0)
				;
			close(fd);
		}
		state("two12 filled");
		types("two12 filled");
		/* two unmovable 4 MiB blocks: the player's execve (order 10) and
		 * its other start-up allocations, so those do not split a 16 MiB
		 * block */
		if (i8[0] < HOG_MAX && i8[1] < HOG_MAX) {
			/* halves of two different 8 MiB blocks, so they cannot
			 * merge (the buddy allocator serves smallest-first, so the
			 * second grab would take the first free half: hold it
			 * meanwhile) */
			void *tmp;

			munmap(big[i8[0]], 8 * MiB);
			keep[nk++] = grab(4 * MiB);
			tmp = grab(4 * MiB);
			munmap(big[i8[1]], 8 * MiB);
			keep[nk++] = grab(4 * MiB);
			if (tmp)
				munmap(tmp, 4 * MiB);
		}
		for (size_t i = 0; i < nb && n16 > 0 && i < 2; i++)
			if (big_len[i] == 16 * MiB)
				munmap(big[i], 16 * MiB);
		state("two12 ready");
		types("two12 ready");
		return run_real(argv);
	}
	/* every block of order >= 10: 8 MiB grabs (order 11, splitting larger
	 * blocks), then 4 MiB grabs (order 10) */
	for (size_t len = 8 * MiB; len >= 4 * MiB; len /= 2)
		while (nb < HOG_MAX && (big[nb] = grab(len)) != NULL)
			big_len[nb++] = len;
	state("grabbed");
	/* give memory back in pieces below order 10: free a block and take
	 * its first half plus a page at once (the only free block of that
	 * order is the one just freed), so it cannot merge again; the rest of
	 * it is free as orders <= 9 (an 8 MiB block: 4 MiB + 4 KiB kept,
	 * a 4 MiB block: 2 MiB + 4 KiB kept) */
	eo = snprintf(real, sizeof(real), "%s.real", argv[0]) < (int)sizeof(real) ? exec_order(real) : 10;
	while (mem_free_kb() < HOG_FREE_KB && nb > 0 && nk < HOG_MAX) {
		size_t i = nb - 1;

		/* keep one 8 MiB grab for a player whose execve needs it */
		if (eo >= 11 && big_len[i] == 8 * MiB) {
			size_t j;

			for (j = 0; j < i && big_len[j] == 8 * MiB; j++)
				;
			if (j == i)
				break; /* only 8 MiB grabs left: one is for the exec */
		}
		nb--;
		munmap(big[nb], big_len[nb]);
		keep[nk] = grab(big_len[nb] / 2 + 4096);
		if (!keep[nk])
			break;
		nk++;
	}
	/* one free block for the player's own execve (its image and stack are
	 * one mapping: order 10 for most players); the
	 * ROM buffer then finds none */
	if (eo >= 11) {
		size_t i;

		for (i = 0; i < nb && big_len[i] != 8 * MiB; i++)
			;
		if (i < nb) {
			munmap(big[i], big_len[i]);
			big[i] = big[--nb];
			big_len[i] = big_len[nb];
		}
	} else if (nb > 0) {
		nb--;
		munmap(big[nb], big_len[nb]);
		if (big_len[nb] == 8 * MiB && nk < HOG_MAX)
			keep[nk++] = grab(4 * MiB); /* half stays, half is free */
	}
	tg_mark("memhog exec_order=%d", eo);
	state("ready");
	return run_real(argv);
}
