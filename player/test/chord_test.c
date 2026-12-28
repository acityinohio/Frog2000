/* SPDX-License-Identifier: MIT
 *
 * chord_test.c: host unit tests of the Start+Select chord filter
 * (player/chord.c, docs/design.md §6.4).  Exits 0 when every case passes.
 *
 * Each case feeds a physical button timeline frame by frame and compares
 * what the core sees (and when pause opens) with the rule text, including
 * the window edges (partner on the last frame of the window and on the
 * first frame after it, releases on every frame of the window).  A random
 * property test compares single-key timelines with an independent model of
 * rule 3.
 */
#include "chord.h"
#include "frog_pad.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ST FROG_BTN_START
#define SE FROG_BTN_SELECT
#define N 64

static int failures, cases;

/* Run held[0..n-1]; out[] gets the core mask, pause[] the open flag. */
static void run(frog_chord_t *c, const uint32_t *held, int n, uint32_t *out, int *pause)
{
	int i;

	for (i = 0; i < n; i++)
		out[i] = frog_chord_step(c, held[i], &pause[i]);
}

static void expect(const char *name, const uint32_t *held, int n, const uint32_t *want,
		   const int *want_pause)
{
	frog_chord_t c;
	uint32_t out[N];
	int pause[N], i, bad = 0;

	cases++;
	frog_chord_reset(&c);
	run(&c, held, n, out, pause);
	for (i = 0; i < n; i++) {
		int wp = want_pause ? want_pause[i] : 0;

		if (out[i] != want[i] || pause[i] != wp) {
			if (!bad)
				printf("FAIL %s\n", name);
			printf("  frame %2d held=%03x out=%03x want=%03x pause=%d want=%d\n", i,
			       held[i], out[i], want[i], pause[i], wp);
			bad = 1;
		}
	}
	if (bad)
		failures++;
	else
		printf("ok   %s\n", name);
}

/* fill a[from..to) with v */
static void fill(uint32_t *a, int from, int to, uint32_t v)
{
	int i;

	for (i = from; i < to; i++)
		a[i] |= v;
}

/* A single key held for frames [0, d): rule 3. */
static void single_hold(uint32_t key, int d, const char *what)
{
	uint32_t held[N] = { 0 }, want[N] = { 0 };
	char name[96];

	fill(held, 0, d, key);
	if (d >= (int)FROG_CHORD_WINDOW)
		fill(want, (int)FROG_CHORD_WINDOW, d + (int)FROG_CHORD_WINDOW, key);
	else
		fill(want, d, d + (int)FROG_CHORD_SYNTH, key);
	snprintf(name, sizeof(name), "%s held %d frame(s): %s", what, d,
		 d >= (int)FROG_CHORD_WINDOW ? "delivered 3 late, full duration" :
		 "synthesised 2-frame press on release");
	expect(name, held, 30, want, NULL);
}

/* Model of rule 3 for one key and well separated presses. */
static void model(const uint32_t *held, int n, uint32_t key, uint32_t *want)
{
	int i = 0;

	memset(want, 0, sizeof(uint32_t) * (size_t)n);
	while (i < n) {
		int s, e;

		if (!(held[i] & key)) {
			i++;
			continue;
		}
		s = i;
		while (i < n && (held[i] & key))
			i++;
		e = i;
		if (e - s >= (int)FROG_CHORD_WINDOW)
			fill(want, s + 3, e + 3 < n ? e + 3 : n, key);
		else
			fill(want, e, e + 2 < n ? e + 2 : n, key);
	}
}

int main(void)
{
	int d;

	/* Rule 3, both keys, every duration around the window edge. */
	for (d = 1; d <= 6; d++) {
		single_hold(ST, d, "Start");
		single_hold(SE, d, "Select");
	}

	/* Other buttons pass straight through, also inside the window. */
	{
		uint32_t held[N] = { 0 }, want[N] = { 0 };

		fill(held, 0, 10, FROG_BTN_A | FROG_BTN_RIGHT);
		fill(held, 2, 8, ST);
		fill(want, 0, 10, FROG_BTN_A | FROG_BTN_RIGHT);
		fill(want, 5, 11, ST);
		expect("A+RIGHT immediate while Start is withheld", held, 16, want, NULL);
	}

	/* Rule 2: partner inside the window (frames 1 and 2 = last frame). */
	{
		int k;

		for (k = 0; k < (int)FROG_CHORD_WINDOW; k++) {
			uint32_t held[N] = { 0 }, want[N] = { 0 };
			int pause[N] = { 0 };
			char name[96];

			fill(held, 0, 12, ST);
			fill(held, k, 12, SE);
			pause[k] = 1;
			snprintf(name, sizeof(name),
				 "Select arrives on window frame %d: pause, neither key reaches the core",
				 k);
			expect(name, held, 20, want, pause);
		}
	}
	/* Select first, Start inside the window. */
	{
		uint32_t held[N] = { 0 }, want[N] = { 0 };
		int pause[N] = { 0 };

		fill(held, 0, 9, SE);
		fill(held, 2, 9, ST);
		pause[2] = 1;
		expect("Select then Start on window frame 2: pause", held, 16, want, pause);
	}
	/* Partner on the first frame after the window: rule 4 still opens pause
	 * before the late Start is delivered (frame 3 would be its first). */
	{
		uint32_t held[N] = { 0 }, want[N] = { 0 };
		int pause[N] = { 0 };

		fill(held, 0, 10, ST);
		fill(held, 3, 10, SE);
		pause[3] = 1;
		expect("Select on frame 3 (just after the window): pause, Start never seen",
		       held, 16, want, pause);
	}
	/* Partner one frame later: Start was delivered on frame 3, then pause. */
	{
		uint32_t held[N] = { 0 }, want[N] = { 0 };
		int pause[N] = { 0 };

		fill(held, 0, 10, ST);
		fill(held, 4, 10, SE);
		want[3] = ST;
		pause[4] = 1;
		expect("Select on frame 4: Start seen on frame 3 only, then pause", held, 16,
		       want, pause);
	}
	/* Rule 4: simultaneous press opens at once; holding does not reopen. */
	{
		uint32_t held[N] = { 0 }, want[N] = { 0 };
		int pause[N] = { 0 };

		fill(held, 2, 12, ST | SE);
		pause[2] = 1;
		expect("simultaneous press: pause on the same frame, once per hold", held, 20,
		       want, pause);
	}
	/* Masked after the chord until each key is released; a key released
	 * and pressed again starts a new window. */
	{
		uint32_t held[N] = { 0 }, want[N] = { 0 };
		int pause[N] = { 0 };

		fill(held, 0, 6, ST | SE);
		fill(held, 6, 10, ST);   /* Select let go, Start still held */
		fill(held, 12, 20, ST);  /* new Start press */
		pause[0] = 1;
		fill(want, 15, 23, ST);
		expect("chord keys masked until released, then a fresh window", held, 28, want,
		       pause);
	}
	/* A short press while the other is masked is a normal press. */
	{
		uint32_t held[N] = { 0 }, want[N] = { 0 };
		int pause[N] = { 0 };

		fill(held, 0, 3, ST | SE);
		fill(held, 3, 20, ST);   /* Start stays held (masked) */
		fill(held, 6, 7, SE);    /* Select tapped again: Start is masked */
		pause[0] = 1;
		fill(want, 7, 9, SE);    /* synthesised 2-frame Select */
		expect("tap Select while masked Start is held: no pause, Select delivered",
		       held, 24, want, pause);
	}

	/* Rule 5: resume masking. */
	{
		frog_chord_t c;
		uint32_t out;
		int p, bad = 0;

		cases++;
		frog_chord_reset(&c);
		frog_chord_resume(&c, FROG_BTN_A | FROG_BTN_RIGHT | ST);
		/* still held: nothing */
		out = frog_chord_step(&c, FROG_BTN_A | FROG_BTN_RIGHT | ST, &p);
		bad |= out != 0 || p;
		/* RIGHT released, A held, B newly pressed: only B */
		out = frog_chord_step(&c, FROG_BTN_A | FROG_BTN_B | ST, &p);
		bad |= out != FROG_BTN_B || p;
		/* A released */
		out = frog_chord_step(&c, ST, &p);
		bad |= out != 0 || p;
		/* A pressed again: passes */
		out = frog_chord_step(&c, FROG_BTN_A | ST, &p);
		bad |= out != FROG_BTN_A || p;
		/* Select pressed while masked Start is held: not a chord */
		out = frog_chord_step(&c, FROG_BTN_A | ST | SE, &p);
		bad |= (out & ~FROG_BTN_A) != 0 || p;
		/* everything released, then a real chord opens pause */
		(void)frog_chord_step(&c, 0, &p);
		(void)frog_chord_step(&c, 0, &p);
		(void)frog_chord_step(&c, 0, &p);
		(void)frog_chord_step(&c, 0, &p);
		out = frog_chord_step(&c, ST | SE, &p);
		bad |= out != 0 || !p;
		printf("%s resume masks held buttons until released\n", bad ? "FAIL" : "ok  ");
		failures += bad;
	}

	/* Property test: random single-key timelines against the model. */
	{
		unsigned seed = 12345;
		int t, k;

		cases++;
		for (t = 0; t < 2000; t++) {
			uint32_t key = (t & 1) ? ST : SE;
			uint32_t held[N] = { 0 }, want[N], out[N];
			int pause[N], i = 1;
			frog_chord_t c;

			/* presses of 1..8 frames separated by gaps of >= 4 frames */
			while (i < N - 12) {
				int len, gap;

				seed = seed * 1103515245u + 12345u;
				len = 1 + (int)((seed >> 16) % 8u);
				seed = seed * 1103515245u + 12345u;
				gap = 4 + (int)((seed >> 16) % 6u);
				fill(held, i, i + len, key);
				i += len + gap;
			}
			model(held, N, key, want);
			frog_chord_reset(&c);
			run(&c, held, N, out, pause);
			for (k = 0; k < N; k++) {
				if (out[k] != want[k] || pause[k]) {
					printf("FAIL random timeline %d frame %d out=%03x want=%03x\n", t,
					       k, out[k], want[k]);
					failures++;
					t = 1 << 30;
					break;
				}
			}
		}
		if (t < (1 << 30))
			printf("ok   2000 random Start/Select timelines match the rule-3 model\n");
	}

	printf("chord_test: %d case groups, %d failed\n", cases, failures);
	return failures ? 1 : 0;
}
