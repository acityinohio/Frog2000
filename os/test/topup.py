#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host unit test of the sound driver's faded top-up (kernel patch 0007;
docs/design.md §6.5).

When the player's queue runs under the driver's top-up mark the driver
queues zeros.  It fades the last 8 ms of queued game audio to zero
in place first (sf2000_tu_fade), never nearer than 8 ms to the DMA
consumer (what is that near may already be in the engine's fetch, so a
rewrite there would play half faded), and ramps the first audio after the
zeros in over 4 ms (sf2000_tu_rearm, sf2000_ramp).  The QEMU model reads
the ring at the cursor it publishes, so it cannot show a rewrite under
the consumer; this test can.

It applies 0007 to a copy of sound/drivers/sf2000-pcm.c from the
pristine kernel tree, takes sf2000_ms_frames, sf2000_ms_blocks,
sf2000_queued, sf2000_tu_fade, sf2000_ramp and sf2000_tu_rearm out of it
unchanged, compiles them on the host against a stand-in for the driver's
state, and checks, mono and 2-channel, 32 and 44.1 kHz, for every queue
length from 0 to 80 blocks, every part-block fill and a ring wrap:

  - guard   no frame in the first ceil(8 ms) blocks after the consumer
            is rewritten, nor anything outside the queue;
  - fade    with at least 2 ms beyond the guard: the last min(8 ms, what
            is beyond the guard) frames, the staged part block included,
            are scaled k/len (the newest frame 0), nothing before them
            changes, tu_fade counts it;
  - hard    with less: nothing is rewritten and tu_hard counts it;
  - ramp    after a rearm with the fade on, the next 4 ms of frames come
            in linearly from 1/len to full; with it off (safe=1) nothing
            is scaled.

The expected 8 / 2 / 4 ms are this test's own (docs/design.md), not read from
the patch.  --mutants builds broken copies and expects each to fail: the
guard 0 ms, the fade 0 ms, no minimum, the gain inverted, the staged part
block skipped, the ramp 0 ms and the ramp ignoring tu_soft.

Environment: KSHARED (default build/in/linux-7.1.4), CC
(default cc).  Prints PASS/FAIL; exit status 0 on PASS, 77 (SKIP) without
the kernel tree.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
HERE = os.path.dirname(os.path.abspath(__file__))
PATCHES = [os.path.join(HERE, "..", "patches", "0007-alsa-sf2000-pcm-sound-driver.patch")]
KSHARED = os.environ.get("KSHARED", FROG2000 + "/build/in/linux-7.1.4")
DRIVER = "sound/drivers/sf2000-pcm.c"
FUNCS = ("sf2000_ms_frames", "sf2000_ms_blocks", "sf2000_queued", "sf2000_ramp",
         "sf2000_tu_fade", "sf2000_tu_rearm")
DEFINES = r"#define SF2000_(BLOCK_BYTES|TU_FADE_MS|TU_GUARD_MS|TU_MIN_MS|TU_RAMP_MS)\s+\S"

MOCK = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef int16_t s16; typedef int32_t s32; typedef uint32_t u32;
typedef int64_t s64;
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define dma_wmb() do { } while (0)
#define NBLK 1024
struct sf2000_pcm {
	unsigned int rate, fpb, nblk, prod, zc, fill, hwch;
	u8 *ring;
	s16 stage[SF2000_BLOCK_BYTES / 2];
	unsigned int tu_hard, tu_fade, ramp_pos, ramp_len;
	bool tu_tail, tu_soft;
};
"""

HARNESS = r"""
#define V 10000
static u8 ringbuf[NBLK * SF2000_BLOCK_BYTES];
static int fails;

static void fail(const char *what, struct sf2000_pcm *c, unsigned q, int i, int got, int want)
{
	if (fails++ < 8)
		printf("FAILED %s: rate=%u ch=%u q=%u fill=%u zc=%u frame %d: %d, want %d\n",
		       what, c->rate, c->hwch, q, c->fill, c->zc, i, got, want);
}

/* the queued frames, oldest first: ring blocks zc..prod-1, then the stage */
static s16 *frame_at(struct sf2000_pcm *c, unsigned q, unsigned i)
{
	if (i < q * c->fpb) {
		unsigned b = (c->zc + i / c->fpb) % c->nblk;

		return (s16 *)(ringbuf + b * SF2000_BLOCK_BYTES) + (i % c->fpb) * c->hwch;
	}
	return c->stage + (i - q * c->fpb) * c->hwch;
}

static void one(unsigned rate, unsigned ch, unsigned q, unsigned fill, unsigned zc)
{
	struct sf2000_pcm c;
	unsigned i, k, total, guard_f, avail, len, hard0, fade0, f8 = rate * 8 / 1000;
	unsigned min = rate * 2 / 1000;

	memset(&c, 0, sizeof(c));
	c.rate = rate; c.hwch = ch; c.fpb = SF2000_BLOCK_BYTES / 2 / ch; c.nblk = NBLK;
	c.ring = ringbuf; c.zc = zc; c.prod = (zc + q) % NBLK; c.fill = fill;
	for (i = 0; i < sizeof(ringbuf) / 2; i++)
		((s16 *)ringbuf)[i] = V;
	for (i = 0; i < SF2000_BLOCK_BYTES / 2; i++)
		c.stage[i] = V;
	if (sf2000_queued(&c) != q) {
		fail("queued", &c, q, -1, (int)sf2000_queued(&c), (int)q);
		return;
	}
	hard0 = c.tu_hard; fade0 = c.tu_fade;
	sf2000_tu_fade(&c, q);
	total = q * c.fpb + fill;
	guard_f = (f8 + c.fpb - 1) / c.fpb * c.fpb;   /* whole blocks, 8 ms or more */
	avail = total > guard_f ? total - guard_f : 0;
	len = avail >= min ? (avail < f8 ? avail : f8) : 0;
	for (i = 0; i < total; i++) {
		s16 *f = frame_at(&c, q, i);
		int want = V;

		if (len && i >= total - len) {
			k = total - 1 - i;            /* frames back from the newest */
			want = V * (int)k / (int)len;
		}
		for (k = 0; k < ch; k++)
			if (f[k] != want) {
				fail(i < guard_f ? "guard (rewritten near the consumer)" :
				     len ? "fade" : "hard (rewritten)", &c, q, (int)i, f[k], want);
				return;
			}
	}
	/* nothing outside the queue */
	for (i = 0; i < NBLK; i++) {
		unsigned b = (c.prod + i) % NBLK;

		if (i >= NBLK - q)
			break;
		for (k = 0; k < SF2000_BLOCK_BYTES / 2; k++)
			if (((s16 *)(ringbuf + b * SF2000_BLOCK_BYTES))[k] != V) {
				fail("outside the queue", &c, q, (int)b, 0, V);
				return;
			}
	}
	for (i = fill * ch; i < SF2000_BLOCK_BYTES / 2; i++)
		if (c.stage[i] != V) {
			fail("stage beyond fill", &c, q, (int)i, c.stage[i], V);
			return;
		}
	if (len && (c.tu_fade != fade0 + 1 || c.tu_hard != hard0))
		fail("tu_fade count", &c, q, -1, (int)c.tu_fade, (int)fade0 + 1);
	if (!len && (c.tu_hard != hard0 + 1 || c.tu_fade != fade0))
		fail("tu_hard count", &c, q, -1, (int)c.tu_hard, (int)hard0 + 1);
}

static void ramp(unsigned rate, unsigned ch, bool soft)
{
	struct sf2000_pcm c;
	s16 buf[2 * 512];
	unsigned i, k, n = rate * 4 / 1000, done = 0;

	memset(&c, 0, sizeof(c));
	c.rate = rate; c.hwch = ch; c.fpb = SF2000_BLOCK_BYTES / 2 / ch; c.tu_soft = soft;
	c.ramp_pos = c.ramp_len = 7; /* finished from before */
	sf2000_tu_rearm(&c);
	if (!c.tu_tail)
		fail("rearm: tu_tail", &c, 0, -1, 0, 1);
	if (c.ramp_len != (soft ? n : 0)) {
		fail("rearm: ramp length (frames)", &c, 0, -1, (int)c.ramp_len, soft ? (int)n : 0);
		return;
	}
	/* frames come in as the writer converts them: 7, then 100 at a time */
	while (done < n + 50) {
		unsigned m = done ? 100 : 7;

		for (i = 0; i < m * ch; i++)
			buf[i] = V;
		sf2000_ramp(&c, buf, m);
		for (i = 0; i < m; i++) {
			unsigned idx = done + i;
			int want = soft && idx < n ? V * (int)(idx + 1) / (int)n : V;

			for (k = 0; k < ch; k++)
				if (buf[i * ch + k] != want) {
					fail(soft ? "ramp" : "ramp with the fade off", &c, 0, (int)idx,
					     buf[i * ch + k], want);
					return;
				}
		}
		done += m;
	}
}

int main(void)
{
	static const unsigned rates[] = { 32000, 44100 };
	unsigned r, ch, q, fill, cases = 0;

	for (r = 0; r < 2; r++)
		for (ch = 1; ch <= 2; ch++) {
			for (q = 0; q <= 80; q++)
				for (fill = 0; fill < SF2000_BLOCK_BYTES / 2 / ch; fill++) {
					one(rates[r], ch, q, fill, 5);
					one(rates[r], ch, q, fill, NBLK - 7); /* the queue wraps */
					cases += 2;
				}
			ramp(rates[r], ch, true);
			ramp(rates[r], ch, false);
			cases += 2;
		}
	printf("topup: %u cases, %d failures\n", cases, fails);
	return fails ? 1 : 0;
}
"""

MUTANTS = (
    ("guard-0ms", r"(#define SF2000_TU_GUARD_MS\s+)\d+", r"\g<1>0"),
    ("fade-0ms", r"(#define SF2000_TU_FADE_MS\s+)\d+", r"\g<1>0"),
    ("no-minimum", r"(#define SF2000_TU_MIN_MS\s+)\d+", r"\g<1>0"),
    ("gain-inverted", r"\(s32\)k / \(s32\)len", r"(s32)(len - k) / (s32)len"),
    ("stage-skipped", r"if \(k < chip->fill\) \{", r"if (0) {"),
    ("ramp-0ms", r"(#define SF2000_TU_RAMP_MS\s+)\d+", r"\g<1>0"),
    ("ramp-ignores-soft", r"(sf2000_tu_rearm\(struct sf2000_pcm \*chip\)\n\{\n(?:.*\n){2}"
     r"\tchip->ramp_len = )chip->tu_soft \?", r"\g<1>1 ?"),
)


def extract(src, name):
    m = re.search(r"^static [^\n(]*\b%s\(.*?^}\n" % name, src, re.S | re.M)
    if not m:
        raise SystemExit("topup: %s not found in the patched driver" % name)
    return m.group(0)


def patched_driver(tmp):
    d = os.path.join(tmp, "k")
    os.makedirs(os.path.join(d, "sound/drivers"))
    shutil.copy(os.path.join(KSHARED, DRIVER), os.path.join(d, DRIVER))
    for p in PATCHES:
        with open(p) as f:
            r = subprocess.run(["patch", "-d", d, "-p1", "--batch", "-s", "--no-backup-if-mismatch"],
                               stdin=f, capture_output=True, text=True)
        if r.returncode:
            raise SystemExit("topup: %s does not apply: %s" % (os.path.basename(p),
                                                               (r.stdout + r.stderr)[-400:]))
    with open(os.path.join(d, DRIVER)) as f:
        return f.read()


def build_run(tmp, tag, src):
    defines = "\n".join(ln for ln in src.splitlines() if re.match(DEFINES, ln))
    body = "\n".join(extract(src, f) for f in FUNCS)
    c = os.path.join(tmp, tag + ".c")
    with open(c, "w") as f:
        f.write(defines + "\n" + MOCK + body + HARNESS)
    exe = os.path.join(tmp, tag)
    r = subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-O1", "-Wall",
                        "-Wno-unused-function", "-o", exe, c], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("topup: %s does not compile:\n%s" % (tag, r.stderr[-1500:]))
    r = subprocess.run([exe], capture_output=True, text=True, timeout=120)
    return r.returncode, r.stdout


def main():
    if not os.path.isfile(os.path.join(KSHARED, DRIVER)):
        print("topup: SKIP (no %s in KSHARED=%s)" % (DRIVER, KSHARED))
        return 77
    tmp = tempfile.mkdtemp(prefix="topup.")
    try:
        src = patched_driver(tmp)
        rc, out = build_run(tmp, "topup", src)
        sys.stdout.write(out)
        ok = rc == 0
        if "--mutants" in sys.argv[1:]:
            for tag, pat, rep in MUTANTS:
                msrc, n = re.subn(pat, rep, src, flags=re.M)
                if n != 1:
                    print("mutant %s: pattern not found (%d)" % (tag, n))
                    ok = False
                    continue
                mrc, mout = build_run(tmp, "mut-" + tag, msrc)
                caught = mrc != 0
                last = mout.strip().splitlines()[-1] if mout.strip() else "no output"
                print("mutant %-18s %s (%s)" % (tag, "caught" if caught else "NOT CAUGHT", last))
                ok = ok and caught
        print("topup: %s" % ("PASS" if ok else "FAIL"))
        return 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
