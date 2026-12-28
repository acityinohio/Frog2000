// SPDX-License-Identifier: MIT
//
// cctest: exhaustive gbcToRgb32 dump (all 65536 inputs) under a sequence of
// colour settings, through the public gambatte::GB API of a core archive.
// Output: one binary file of uint16 results; compare base vs new with cmp.
#include <stdint.h>
#include <gambatte.h>
#include <cstdio>
#include <cstdlib>
int main(int argc, char **argv)
{
	if (argc != 2) return 2;
	FILE *f = std::fopen(argv[1], "wb");
	if (!f) return 1;
	static gambatte::GB gb;
	struct C { bool cc; unsigned mode; float br; unsigned dark; } cfg[] = {
		{ true, 0, 0.5f, 0 }, { true, 0, 1.0f, 0 }, { true, 0, 0.0f, 0 },
		{ true, 0, 0.5f, 0 }, { true, 1, 0.5f, 0 }, { false, 0, 0.5f, 0 },
		{ true, 0, 0.5f, 5 }, { true, 0, 0.5f, 25 }, { false, 0, 0.5f, 50 },
		{ true, 1, 0.5f, 50 }, { true, 0, 0.25f, 15 }, { true, 0, 0.5f, 0 },
		{ true, 0, 0.75f, 0 }, { true, 0, 2.0f, 0 }, { true, 0, 0.5f, 0 },
	};
	unsigned long n = 0;
	for (unsigned c = 0; c < sizeof cfg / sizeof cfg[0]; ++c) {
		gb.setColorCorrection(cfg[c].cc);
		gb.setColorCorrectionMode(cfg[c].mode);
		gb.setColorCorrectionBrightness(cfg[c].br);
		gb.setDarkFilterLevel(cfg[c].dark);
		for (unsigned pass = 0; pass < 2; ++pass)        // fill, then memo hits
			for (unsigned i = 0; i < 0x10000; ++i) {
				unsigned j = pass ? (i * 40503u) & 0xFFFF : i; // scrambled order
				gambatte::video_pixel_t v = gb.gbcToRgb32(j);
				std::fwrite(&v, sizeof v, 1, f); ++n;
			}
	}
	// settings changed in a different order: brightness only, then back
	gb.setColorCorrection(true); gb.setColorCorrectionMode(0); gb.setDarkFilterLevel(0);
	for (unsigned k = 0; k < 4; ++k) {
		gb.setColorCorrectionBrightness(k & 1 ? 1.0f : 0.5f);
		for (unsigned i = 0; i < 0x8000; i += 7) {
			gambatte::video_pixel_t v = gb.gbcToRgb32(i);
			std::fwrite(&v, sizeof v, 1, f); ++n;
		}
	}
	std::fclose(f);
	std::printf("values=%lu\n", n);
	return 0;
}
