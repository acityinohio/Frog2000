/* SPDX-License-Identifier: MIT
 *
 * frog_snd.c: sound configurations, choice file, snd_sf2000 parameters,
 * rate policy and the ALSA stream (frog_snd.h; docs/design.md 6.5).
 */
#define _GNU_SOURCE
#include "frog_snd.h"
#include "frog_sys.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sound/asound.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *const keys[FROG_SND_N] = {
	"standard", "stereo", "speakerb", "classic", "earlier",
};
static const char *const names[FROG_SND_N] = {
	"Standard", "Stereo", "Speaker B", "Classic", "Earlier card",
};
static const char *const captions[FROG_SND_N] = {
	"The stock firmware's sound settings.",
	"Standard, sent to the chip as two channels.",
	"Standard with the speaker line set the other way.",
	"The sound path of the earlier cards.",
	"The earlier cards' sound settings.",
};

const char *frog_snd_key(int cfg)
{
	return cfg >= 0 && cfg < FROG_SND_N ? keys[cfg] : "?";
}

const char *frog_snd_name(int cfg)
{
	return cfg >= 0 && cfg < FROG_SND_N ? names[cfg] : "?";
}

const char *frog_snd_caption(int cfg)
{
	return cfg >= 0 && cfg < FROG_SND_N ? captions[cfg] : "";
}

int frog_snd_from_key(const char *key)
{
	int i;

	for (i = 0; i < FROG_SND_N; i++)
		if (!strcmp(key, keys[i]))
			return i;
	if (!strcmp(key, "speaker")) /* the driver's name since round 5 */
		return FROG_SND_SPEAKERB;
	return -1;
}

/* ---- choice file ---- */

#define CHOICE FROG_SD "/system/frogos-sound-choice"
#define CHOICE_REV 1

int frog_snd_choice_parse(const char *buf, size_t n, int *cfg, int *level)
{
	char key[16], again[64];
	int lv, rev, c, m;

	if (n < 2 || n >= sizeof(again) || buf[n - 1] != '\n' || memchr(buf, 0, n) ||
	    memchr(buf, '\n', n - 1))
		return -1;
	if (sscanf(buf, "sound=%15[a-z] level=%d rev=%d", key, &lv, &rev) != 3)
		return -1;
	c = frog_snd_from_key(key);
	if (c < 0 || lv < 1 || lv > FROG_SND_LEVELS || rev != CHOICE_REV)
		return -1;
	/* the whole line, byte for byte, as the writer writes it */
	m = snprintf(again, sizeof(again), "sound=%s level=%d rev=%d\n", key, lv, rev);
	if (m != (int)n || memcmp(again, buf, n))
		return -1;
	*cfg = c;
	*level = lv;
	return 0;
}

/* 1: valid, 0: missing or empty, -1: other content */
static int choice_load(const char *path, int *cfg, int *level)
{
	char buf[64];
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	ssize_t n;

	if (fd < 0)
		return 0;
	n = read(fd, buf, sizeof(buf));
	close(fd);
	if (n <= 0)
		return 0;
	return frog_snd_choice_parse(buf, (size_t)n, cfg, level) == 0 ? 1 : -1;
}

int frog_snd_choice_read(struct frog_snd_choice *c)
{
	int cfg, level, r;

	c->cfg = FROG_SND_STANDARD;
	c->level = FROG_SND_LEVEL_DEFAULT;
	r = choice_load(CHOICE, &cfg, &level);
	if (r > 0) {
		c->cfg = cfg;
		c->level = level;
		c->src = "ok";
		return 0;
	}
	c->src = r == 0 ? "none" : "bad";
	if (choice_load(CHOICE ".tmp", &cfg, &level) > 0) {
		c->cfg = cfg;
		c->level = level;
		c->src = "tmp";
		/* a write interrupted between fsync and rename: finish it */
		(void)rename(CHOICE ".tmp", CHOICE);
		return 0;
	}
	return -1;
}

int frog_snd_choice_write(int cfg, int level)
{
	char buf[64];
	int fd, n, r = 0;

	if (cfg < 0 || cfg >= FROG_SND_N || level < 1 || level > FROG_SND_LEVELS)
		return -EINVAL;
	n = snprintf(buf, sizeof(buf), "sound=%s level=%d rev=%d\n", keys[cfg], level, CHOICE_REV);
	fd = open(CHOICE ".tmp", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0)
		return -errno;
	if (write(fd, buf, (size_t)n) != n)
		r = -EIO;
	if (fsync(fd) < 0 && !r)
		r = -errno;
	if (close(fd) < 0 && !r)
		r = -errno;
	if (!r && rename(CHOICE ".tmp", CHOICE) < 0)
		r = -errno;
	if (r)
		unlink(CHOICE ".tmp");
	return r;
}

const char *const frog_snd_retired[] = {
	"bench/sound-picker.fbench",
	"bench/bin/soundpick",
	/* round 3's diagnostic job, never removed by round 4 */
	"bench/audiotest.fbench",
	"bench/bin/audiotest",
	"system/frogos-sound-choice",
	"system/frogos-sound-choice.tmp",
	/* round 5's one-time sound comparison (its results files stay) */
	"bench/sound-compare.fbench",
	"bench/bin/soundcompare",
	/* round 4's screen picker and its choice, round 5's screen state:
	 * nothing reads them any more (frog_screen.h) */
	"bench/screen-picker.fbench",
	"bench/bin/screenpick",
	"system/frogos-screen-choice",
	"system/frogos-screen-choice.tmp",
	"system/frogos-screen-state",
	"system/frogos-screen-state.tmp",
	"system/frogos-screen-smooth",
	NULL
};

int frog_snd_is_retired(const char *rel)
{
	int i;

	if (!rel)
		return 0;
	while (*rel == '/')
		rel++;
	for (i = 0; frog_snd_retired[i]; i++)
		if (!strcmp(rel, frog_snd_retired[i]))
			return 1;
	return 0;
}

int frog_snd_retire(void)
{
	char path[256];
	int i, n = 0;

	for (i = 0; frog_snd_retired[i]; i++) {
		snprintf(path, sizeof(path), "%s/%s", FROG_SD, frog_snd_retired[i]);
		if (unlink(path) == 0)
			n++;
	}
	return n;
}

int frog_snd_choice_reset(void)
{
	int n = frog_snd_retire();

	(void)frog_snd_param_write("safe", "1");
	return n;
}

/* ---- driver parameters ---- */

#define PARAMS "/module/snd_sf2000/parameters/"
#define PRIV_MNT "/tmp/frog2000-snd-sys"

/* Opens parameter `name` with flags; the private sysfs mount, if one was
 * needed, is detached at once (the descriptor stays valid). */
static int param_open(const char *name, int flags)
{
	char path[512];
	int fd;

#ifdef FROG_HOST
	const char *root = getenv("FROG_HOST_SND_SYS");

	if (!root || !*root)
		return -ENOENT;
	snprintf(path, sizeof(path), "%s" PARAMS "%s", root, name);
	fd = open(path, flags | O_CLOEXEC);
	return fd < 0 ? -errno : fd;
#else
	int mounted = 0, e;

	if (access("/sys" PARAMS, F_OK) == 0) {
		snprintf(path, sizeof(path), "/sys" PARAMS "%s", name);
	} else {
		(void)mkdir(PRIV_MNT, 0755);
		if (access(PRIV_MNT PARAMS, F_OK) != 0) {
			if (mount("sysfs", PRIV_MNT, "sysfs", 0, "") != 0)
				return -errno;
			mounted = 1;
		}
		snprintf(path, sizeof(path), PRIV_MNT PARAMS "%s", name);
	}
	fd = open(path, flags | O_CLOEXEC);
	e = errno;
	if (mounted) {
		(void)umount2(PRIV_MNT, MNT_DETACH);
		(void)rmdir(PRIV_MNT);
	}
	return fd < 0 ? -e : fd;
#endif
}

int frog_snd_param_write(const char *name, const char *value)
{
	size_t n = strlen(value);
	int fd = param_open(name, O_WRONLY), r = 0;

	if (fd < 0)
		return fd;
	if (write(fd, value, n) != (ssize_t)n)
		r = errno ? -errno : -EIO;
	close(fd);
	return r;
}

int frog_snd_param_read(const char *name, char *buf, size_t n)
{
	int fd = param_open(name, O_RDONLY);
	ssize_t got;

	if (fd < 0)
		return fd;
	got = read(fd, buf, n - 1);
	close(fd);
	if (got < 0)
		return -errno;
	buf[got] = 0;
	buf[strcspn(buf, "\n")] = 0;
	return (int)strlen(buf);
}

int frog_snd_level(int level)
{
	char v[8];

	snprintf(v, sizeof(v), "%d", level);
	return frog_snd_param_write("level", v);
}

int frog_snd_select(int cfg, int level)
{
	int r = frog_snd_param_write("sound", frog_snd_key(cfg));

	if (!r)
		r = frog_snd_level(level);
	return r;
}

int frog_snd_health_open(void)
{
	return param_open("health", O_RDONLY);
}

int frog_snd_kv(const char *line, const char *key, char *out, size_t n)
{
	size_t kl = strlen(key);
	const char *p = line;

	while ((p = strstr(p, key)) != NULL) {
		if ((p == line || p[-1] == ' ') && p[kl] == '=') {
			size_t l = strcspn(p + kl + 1, " \n");

			if (l >= n)
				l = n - 1;
			memcpy(out, p + kl + 1, l);
			out[l] = 0;
			return 0;
		}
		p += kl;
	}
	return -1;
}

long frog_snd_kvl(const char *line, const char *key, long fallback)
{
	char v[24], *end;
	long x;

	if (frog_snd_kv(line, key, v, sizeof(v)))
		return fallback;
	x = strtol(v, &end, 10);
	return end == v ? fallback : x;
}

int frog_snd_health_read(int fd, struct frog_snd_health *h)
{
	ssize_t n;

	memset(h, 0, sizeof(*h));
	if (fd < 0)
		return -EBADF;
	n = pread(fd, h->line, sizeof(h->line) - 1, 0);
	if (n <= 0)
		return n < 0 ? -errno : -ENODATA;
	h->line[n] = 0;
	h->line[strcspn(h->line, "\n")] = 0;
	if (frog_snd_kv(h->line, "cfg", h->cfg, sizeof(h->cfg)))
		return -EINVAL;
	(void)frog_snd_kv(h->line, "state", h->state, sizeof(h->state));
	h->rung = (int)frog_snd_kvl(h->line, "rung", 0);
	h->floor = (int)frog_snd_kvl(h->line, "floor", 0);
	h->level = (int)frog_snd_kvl(h->line, "level", 0);
	h->dac0_dirty = (int)frog_snd_kvl(h->line, "dac0_dirty", 0);
	h->rate = (unsigned)frog_snd_kvl(h->line, "rate", 0);
	h->starts = (unsigned)frog_snd_kvl(h->line, "starts", 0);
	h->reinit = (unsigned)frog_snd_kvl(h->line, "reinit", 0);
	h->rungup = (unsigned)frog_snd_kvl(h->line, "rungup", 0);
	h->passive = (unsigned)frog_snd_kvl(h->line, "passive", 0);
	h->sreinit = (unsigned)frog_snd_kvl(h->line, "sreinit", 0);
	h->null_ms = (unsigned long)frog_snd_kvl(h->line, "null_ms", 0);
	h->valid = 1;
	return 0;
}

/* ---- rate policy ---- */

unsigned frog_snd_rate(int cfg, int floor, unsigned core_rate)
{
	if (cfg >= FROG_SND_STANDARD && cfg <= FROG_SND_SPEAKERB && floor < 2)
		return 44100u;
	switch (core_rate) {
	case 8000: case 11025: case 12000: case 16000: case 22050:
	case 24000: case 32000: case 44100: case 48000:
		return core_rate;
	default:
		return 32000u;
	}
}

/* ---- ALSA stream ---- */

static int libc_open(const char *p, int f) { return open(p, f | O_CLOEXEC); }
static int libc_close(int fd) { return close(fd); }
static int libc_ioctl(int fd, unsigned long r, void *a) { return ioctl(fd, r, a); }
static ssize_t libc_write(int fd, const void *d, size_t n) { return write(fd, d, n); }
static const struct frog_snd_io libc_io = { libc_open, libc_close, libc_ioctl, libc_write };
static const struct frog_snd_io *io = &libc_io;

void frog_snd_set_io(const struct frog_snd_io *x)
{
	io = x ? x : &libc_io;
}

static void set_mask(struct snd_pcm_hw_params *p, unsigned n, unsigned v)
{
	struct snd_mask *m = &p->masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK];

	memset(m, 0, sizeof(*m));
	m->bits[v >> 5] = 1u << (v & 31);
}

static void set_iv(struct snd_pcm_hw_params *p, unsigned n, unsigned v)
{
	struct snd_interval *i = &p->intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];

	memset(i, 0, sizeof(*i));
	i->min = i->max = v;
	i->integer = 1;
}

static int fail(struct frog_pcm *p, const char *stage)
{
	int e = errno ? errno : EIO;

	p->stage = stage;
	p->err = e;
	if (p->fd >= 0)
		io->close(p->fd);
	p->fd = -1;
	return -e;
}

int frog_pcm_open(struct frog_pcm *p, unsigned rate)
{
	struct snd_pcm_hw_params hw;
	struct snd_pcm_sw_params sw;
	unsigned i;

	p->rate = rate;
	p->stage = "open";
	p->err = 0;
	p->fd = io->open("/dev/snd/pcmC0D0p", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
	if (p->fd < 0)
		return fail(p, "open");
	memset(&hw, 0, sizeof(hw));
	for (i = 0; i < sizeof(hw.masks) / sizeof(hw.masks[0]); i++)
		memset(&hw.masks[i], 0xff, sizeof(hw.masks[i]));
	for (i = 0; i < sizeof(hw.intervals) / sizeof(hw.intervals[0]); i++)
		hw.intervals[i].max = UINT_MAX;
	/* only what is fixed (the derived times would reject 44.1 kHz:
	 * 1024 frames at 44100 Hz is not an integer number of us) */
	hw.rmask = (1u << SNDRV_PCM_HW_PARAM_ACCESS) | (1u << SNDRV_PCM_HW_PARAM_FORMAT) |
		   (1u << SNDRV_PCM_HW_PARAM_SUBFORMAT) | (1u << SNDRV_PCM_HW_PARAM_CHANNELS) |
		   (1u << SNDRV_PCM_HW_PARAM_RATE) | (1u << SNDRV_PCM_HW_PARAM_PERIOD_SIZE) |
		   (1u << SNDRV_PCM_HW_PARAM_PERIODS) | (1u << SNDRV_PCM_HW_PARAM_BUFFER_SIZE);
	set_mask(&hw, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
	set_mask(&hw, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S16_LE);
	set_mask(&hw, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
	set_iv(&hw, SNDRV_PCM_HW_PARAM_CHANNELS, 1);
	set_iv(&hw, SNDRV_PCM_HW_PARAM_RATE, rate);
	set_iv(&hw, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, FROG_PCM_PERIOD);
	set_iv(&hw, SNDRV_PCM_HW_PARAM_PERIODS, FROG_PCM_PERIODS);
	set_iv(&hw, SNDRV_PCM_HW_PARAM_BUFFER_SIZE, FROG_PCM_BUFFER);
	errno = 0;
	if (io->ioctl(p->fd, SNDRV_PCM_IOCTL_HW_PARAMS, &hw) < 0)
		return fail(p, "hw_params");
	/* the boundary first (the kernel reports it), then thresholds at it */
	memset(&sw, 0, sizeof(sw));
	sw.tstamp_mode = SNDRV_PCM_TSTAMP_NONE;
	sw.period_step = 1;
	sw.avail_min = FROG_PCM_PERIOD;
	sw.start_threshold = FROG_PCM_BUFFER;
	sw.stop_threshold = FROG_PCM_BUFFER;
	sw.proto = SNDRV_PCM_VERSION;
	if (io->ioctl(p->fd, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) < 0)
		return fail(p, "sw_params");
	p->boundary = sw.boundary ? sw.boundary : (unsigned long)LONG_MAX;
	sw.start_threshold = p->boundary; /* START is explicit */
	sw.stop_threshold = p->boundary;  /* never stopped for being late */
	if (io->ioctl(p->fd, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) < 0)
		return fail(p, "sw_params");
	if (io->ioctl(p->fd, SNDRV_PCM_IOCTL_PREPARE, NULL) < 0)
		return fail(p, "prepare");
	return 0;
}

int frog_pcm_start(struct frog_pcm *p, unsigned prime)
{
	static const int16_t zeros[512];

	if (p->fd < 0)
		return -EBADF;
	while (prime) {
		unsigned n = prime > 512u ? 512u : prime;
		long w = frog_pcm_write(p, zeros, n);

		if (w <= 0)
			break;
		prime -= (unsigned)w;
	}
	if (io->ioctl(p->fd, SNDRV_PCM_IOCTL_START, NULL) < 0)
		return -errno;
	return 0;
}

int frog_pcm_prepare(struct frog_pcm *p)
{
	if (p->fd < 0)
		return -EBADF;
	return io->ioctl(p->fd, SNDRV_PCM_IOCTL_PREPARE, NULL) < 0 ? -errno : 0;
}

int frog_pcm_restart(struct frog_pcm *p, unsigned prime)
{
	if (p->fd < 0)
		return -EBADF;
	if (io->ioctl(p->fd, SNDRV_PCM_IOCTL_PREPARE, NULL) < 0)
		return -errno;
	return frog_pcm_start(p, prime);
}

int frog_pcm_drop(struct frog_pcm *p)
{
	if (p->fd < 0)
		return -EBADF;
	return io->ioctl(p->fd, SNDRV_PCM_IOCTL_DROP, NULL) < 0 ? -errno : 0;
}

void frog_pcm_close(struct frog_pcm *p)
{
	if (p->fd < 0)
		return;
	(void)io->ioctl(p->fd, SNDRV_PCM_IOCTL_DROP, NULL);
	io->close(p->fd);
	p->fd = -1;
}

long frog_pcm_write(struct frog_pcm *p, const int16_t *s, unsigned frames)
{
	ssize_t b;

	if (p->fd < 0)
		return -EBADF;
	b = io->write(p->fd, s, (size_t)frames * 2u);
	if (b < 0)
		return -errno;
	return (long)(b / 2);
}

long frog_pcm_delay(struct frog_pcm *p)
{
	snd_pcm_sframes_t d = 0;

	if (p->fd < 0)
		return -EBADF;
	if (io->ioctl(p->fd, SNDRV_PCM_IOCTL_DELAY, &d) < 0)
		return -errno;
	return (long)d;
}
