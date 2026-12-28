/* SPDX-License-Identifier: MIT
 *
 * frog_snd.h: the player's side of the sound driver (docs/design.md 6.5
 * "Audio", round 4): the five sound configurations, the choice file, the
 * snd_sf2000 parameters and `health`, the sink-rate policy and the ALSA
 * stream (open, prime, start, stop).  One implementation for the player,
 * the Sound picker (frog_soundpick.h) and the bench tool.
 *
 * Choice file FROG_SD/system/frogos-sound-choice, one line
 *     sound=<standard|stereo|speakerb|classic|earlier> level=<1-6> rev=1\n
 * written through a .tmp file, fsync and rename.  The reader accepts the
 * whole line exactly or nothing: a missing or empty file is "none", any
 * other content (an unknown name included) "bad"; either is replaced by a
 * matching .tmp when there is one ("tmp"), else Standard level 3 is used.
 * Audio never waits on this file.
 *
 * The parameters live in /sys/module/snd_sf2000/parameters (Frog2000 mounts
 * no sysfs: a private mount is made, used and detached).  FROG_HOST builds
 * read them from $FROG_HOST_SND_SYS/module/snd_sf2000/parameters when set
 * (tests), else there is no driver.
 */
#ifndef FROG_SND_H
#define FROG_SND_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

enum {
	FROG_SND_STANDARD = 0,
	FROG_SND_STEREO,
	FROG_SND_SPEAKERB,
	FROG_SND_CLASSIC,
	FROG_SND_EARLIER,
	FROG_SND_N
};
#define FROG_SND_LEVEL_DEFAULT 3
#define FROG_SND_LEVELS 6

const char *frog_snd_key(int cfg);     /* "standard", ...; "?" out of range */
const char *frog_snd_name(int cfg);    /* "Standard", "Stereo", "Speaker B", "Classic", "Earlier card" */
const char *frog_snd_caption(int cfg); /* one plain sentence */
int frog_snd_from_key(const char *key); /* -1 when unknown */

/* ---- choice file ---- */
struct frog_snd_choice {
	int cfg, level;
	const char *src; /* "ok", "none", "bad" or "tmp" */
};
/* Always fills c (the defaults when nothing valid is found); returns 0 when a
 * valid line was found (src "ok" or "tmp"), else -1. */
int frog_snd_choice_read(struct frog_snd_choice *c);
int frog_snd_choice_write(int cfg, int level); /* 0 or -errno */
/*
 * Round 5: the card has no sound settings.  The driver plays its one set-up
 * (Speaker B, level 3) and refuses `sound`/`level`/`volume` writes; the
 * choice file and the Sound picker are retired (the picker and the choice
 * functions above stay for the QEMU tests, under bench/dev).
 * frog_snd_choice_reset() is the launcher's L+R recovery: it removes the
 * retired files and sets the driver's `safe` (round 4's play-time
 * behaviour until power-off); returns how many files were removed.
 */
int frog_snd_choice_reset(void);
/* Files of earlier cards that a copied-over card still carries, relative to
 * the SD root, NULL-terminated. */
extern const char *const frog_snd_retired[];
/* 1 when `rel` (relative to the SD root, no leading slash) is retired. */
int frog_snd_is_retired(const char *rel);
/* Unlink the retired files (launcher start): how many were removed. */
int frog_snd_retire(void);
/* Strict parse of one choice line (tests): 0 and cfg/level, or -1. */
int frog_snd_choice_parse(const char *buf, size_t n, int *cfg, int *level);

/* ---- driver parameters ---- */
int frog_snd_param_write(const char *name, const char *value); /* 0 or -errno */
/* Read a parameter into buf (NUL-terminated, trailing newline removed);
 * the length or -errno. */
int frog_snd_param_read(const char *name, char *buf, size_t n);
/* sound=<key> then level=<level>: 0 or the first -errno. */
int frog_snd_select(int cfg, int level);
int frog_snd_level(int level);
/* A descriptor on `health` kept open for frog_snd_health_read (-errno). */
int frog_snd_health_open(void);

struct frog_snd_health {
	char line[1024];  /* the raw line ("" when unreadable) */
	char cfg[12], state[12];
	int rung, floor, level, dac0_dirty;
	unsigned rate, starts, reinit, rungup, passive, sreinit;
	unsigned long null_ms;
	int valid;
};
/* pread at 0 + parse; 0 or -errno (h->valid 0). */
int frog_snd_health_read(int fd, struct frog_snd_health *h);
/* key=value lookup in a line: copies the value (up to a blank) into out.
 * 0 when found, else -1. */
int frog_snd_kv(const char *line, const char *key, char *out, size_t n);
long frog_snd_kvl(const char *line, const char *key, long fallback);

/* ---- rate policy ---- */
/* The sink rate for cfg: 44100 for Standard, Stereo and Speaker B (unless
 * the driver's floor is Classic: floor >= 2); Classic and Earlier card keep
 * the rounds 2-3 policy, the core's rate when the SoC has it, else 32000. */
unsigned frog_snd_rate(int cfg, int floor, unsigned core_rate);
/* frames for ms at rate */
static inline unsigned frog_snd_ms(unsigned rate, unsigned ms)
{
	return (unsigned)((uint64_t)rate * ms / 1000u);
}

/* ---- ALSA stream (mono S16) ---- */
struct frog_snd_io {
	int (*open)(const char *path, int flags);
	int (*close)(int fd);
	int (*ioctl)(int fd, unsigned long request, void *arg);
	ssize_t (*write)(int fd, const void *data, size_t size);
};
/* NULL: libc (the default).  The FROG_HOST player routes through its
 * stand-ins. */
void frog_snd_set_io(const struct frog_snd_io *io);

#define FROG_PCM_PERIOD 1024u
#define FROG_PCM_PERIODS 16u
#define FROG_PCM_BUFFER (FROG_PCM_PERIOD * FROG_PCM_PERIODS)

struct frog_pcm {
	int fd;
	unsigned rate;
	unsigned long boundary;
	const char *stage; /* where the last open failed */
	int err;           /* its errno */
};
/* Open /dev/snd/pcmC0D0p non-blocking, 1 channel S16 at rate, 16384-frame
 * buffer, no automatic start or stop (start and stop thresholds at the
 * boundary: a late frame never stops the engine, the driver's top-up
 * plays), PREPAREd.  0 or -errno (p->stage, p->err). */
int frog_pcm_open(struct frog_pcm *p, unsigned rate);
/* From PREPARED: queue `prime` frames of silence, then START.  0 or -errno. */
int frog_pcm_start(struct frog_pcm *p, unsigned prime);
/* PREPARE (from any state) then frog_pcm_start. */
int frog_pcm_restart(struct frog_pcm *p, unsigned prime);
/* PREPARE only (round 5: the player starts lazily, after a present). */
int frog_pcm_prepare(struct frog_pcm *p);
int frog_pcm_drop(struct frog_pcm *p);   /* soft stop: DROP */
void frog_pcm_close(struct frog_pcm *p); /* DROP + close */
/* Frames written (may be fewer), or -errno (-EAGAIN when full). */
long frog_pcm_write(struct frog_pcm *p, const int16_t *s, unsigned frames);
/* Queued frames, or -errno. */
long frog_pcm_delay(struct frog_pcm *p);

#endif
