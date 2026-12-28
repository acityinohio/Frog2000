/* SPDX-License-Identifier: MIT
 *
 * monocmp: the Gambatte mono gate (docs/design.md §7.3), host tool.
 *
 *   monocmp BASE.raw NEW.raw
 *
 * BASE.raw is the stereo output of the baseline build, NEW.raw the output
 * of the mono build (both raw int16 L,R interleaved, from gbdump --audio).
 * Passes (exit 0) when
 *   - both streams hold the same, non-zero number of frames (a run that
 *     produced no audio at all is a failure, not a vacuous pass),
 *   - every NEW frame has L == R (mono duplicated to both channels),
 *   - |NEW - (BASE.L + BASE.R)/2| <= 1 LSB for every frame, i.e.
 *     |2*NEW - (BASE.L + BASE.R)| <= 2, with no rounding of the reference.
 * Prints the frame count, the largest deviation (in LSB) and a histogram
 * of 2*NEW - (L+R).
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

static int16_t *load(const char *path, long *frames)
{
	FILE *f = fopen(path, "rb");
	if (!f) {
		perror(path);
		exit(2);
	}
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (n % 4) {
		fprintf(stderr, "%s: size %ld is not a whole number of frames\n", path, n);
		exit(2);
	}
	int16_t *b = malloc(n ? (size_t)n : 4);
	if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) {
		fprintf(stderr, "%s: read error\n", path);
		exit(2);
	}
	fclose(f);
	*frames = n / 4;
	return b;
}

int main(int argc, char **argv)
{
	if (argc != 3) {
		fprintf(stderr, "usage: %s BASE.raw NEW.raw\n", argv[0]);
		return 2;
	}
	long nb, nn;
	int16_t *b = load(argv[1], &nb), *m = load(argv[2], &nn);
	long hist[9] = { 0 }, notdup = 0, out = 0, nonzero = 0;
	int worst = 0;
	long n = nb < nn ? nb : nn, first_bad = -1;
	for (long i = 0; i < n; i++) {
		int l = b[2 * i], r = b[2 * i + 1], ml = m[2 * i], mr = m[2 * i + 1];
		if (ml != mr) {
			notdup++;
			if (first_bad < 0)
				first_bad = i;
		}
		int d = 2 * ml - (l + r); /* in half-LSB units */
		int ad = d < 0 ? -d : d;
		if (ad > worst)
			worst = ad;
		if (d)
			nonzero++;
		if (ad > 2) {
			out++;
			if (first_bad < 0)
				first_bad = i;
		}
		hist[d < -4 ? 0 : d > 4 ? 8 : d + 4]++;
	}
	/* stereo content: frames where the base channels differ */
	long stereo = 0;
	for (long i = 0; i < nb; i++)
		stereo += b[2 * i] != b[2 * i + 1];
	printf("frames base=%ld new=%ld stereo_frames=%ld max_dev=%d.%d_lsb nonzero=%ld "
	       "out_of_tol=%ld not_dup=%ld hist(2new-(l+r)) <=-4:%ld -3:%ld -2:%ld -1:%ld 0:%ld "
	       "1:%ld 2:%ld 3:%ld >=4:%ld\n",
	       nb, nn, stereo, worst / 2, worst % 2 ? 5 : 0, nonzero, out, notdup,
	       hist[0], hist[1], hist[2], hist[3], hist[4], hist[5], hist[6], hist[7], hist[8]);
	int pass = nb == nn && nb > 0 && !out && !notdup;
	if (!pass && first_bad >= 0)
		printf("first failing frame %ld: base %d,%d new %d,%d\n", first_bad,
		       b[2 * first_bad], b[2 * first_bad + 1], m[2 * first_bad], m[2 * first_bad + 1]);
	printf("%s\n", pass ? "PASS" : "FAIL");
	return pass ? 0 : 1;
}
