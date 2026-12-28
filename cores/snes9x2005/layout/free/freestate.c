/* SPDX-License-Identifier: MIT */
/* freestate.c: runs a program from power-on with a script of buttons and saves the state, so that a training need not run the
 * minutes before a scene again and again.  freestate ROM FRAMES PAD OUT.sta [OUT.ppm]; PAD as --pad= of bench/frogbench.c, "-":
 * none.  The state is a file as the player writes it; bench/frogbench.c --state= reads it.  Built and used by scenes.sh. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "frog_ab.h"
#include "libretro.h"
void frog_rom_identity(const void *rom, size_t n, uint32_t *size, uint32_t *crc);
static struct { unsigned id, period, on, phase; } pad[12];
static unsigned npad, frame, vw, vh;
static size_t vp;
static const void *vd;
static bool env_cb(unsigned c, void *d)
{
	switch (c) {
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return true;
	case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *) d = true; return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *) d = false; return true;
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char **) d = "."; return true;
	default: return false;
	}
}
static void video(const void *d, unsigned w, unsigned h, size_t p) { if (d) { vd = d; vw = w; vh = h; vp = p; } }
static void sample(int16_t l, int16_t r) { (void) l; (void) r; }
static size_t batch(const int16_t *d, size_t n) { (void) d; return n; }
static void poll(void) { }
static int16_t input(unsigned port, unsigned dev, unsigned i, unsigned id)
{
	(void) dev; (void) i;
	for (unsigned k = 0; k < npad && port == 0; k++)
		if (pad[k].id == id && frame >= pad[k].phase && (frame - pad[k].phase) % pad[k].period < pad[k].on) return 1;
	return 0;
}
int main(int ac, char **av)
{
	static const char *const nm[12] = { "B", "Y", "SELECT", "START", "UP", "DOWN", "LEFT", "RIGHT", "A", "X", "L", "R" };
	if (ac < 5) return 2;
	FILE *f = fopen(av[1], "rb"); long n = 0;
	if (f) { fseek(f, 0, SEEK_END); n = ftell(f); rewind(f); }
	void *rom = n > 0 ? malloc(n) : NULL;
	if (!rom || fread(rom, 1, n, f) != (size_t) n) { fprintf(stderr, "cannot read %s\n", av[1]); return 1; }
	fclose(f);
	for (char *t = strtok(av[3], ","); t && strcmp(t, "-"); t = strtok(NULL, ",")) {
		char b[8] = ""; unsigned p = 1, o = 1, h = 0, k = 0;
		sscanf(t, "%7[A-Z]:%u:%u:%u", b, &p, &o, &h);
		while (k < 12 && strcmp(nm[k], b)) k++;
		if (k == 12 || !p || npad == 12) { fprintf(stderr, "bad pad %s\n", t); return 2; }
		pad[npad].id = k; pad[npad].period = p; pad[npad].on = o; pad[npad++].phase = h;
	}
	retro_set_environment(env_cb); retro_set_video_refresh(video); retro_set_audio_sample(sample);
	retro_set_audio_sample_batch(batch); retro_set_input_poll(poll); retro_set_input_state(input); retro_init();
	struct retro_game_info gi = { av[1], rom, n, NULL };
	if (!retro_load_game(&gi)) { fprintf(stderr, "%s does not load\n", av[1]); return 1; }
	for (unsigned k = atoi(av[2]); frame < k; frame++) retro_run();
	frog_ab_id_t id; memset(&id, 0, sizeof id);
	id.kind = FROG_AB_KIND_STATE; id.core_abi = 3; strcpy(id.core, "snes9x2005"); frog_rom_identity(rom, n, &id.rom_size, &id.rom_crc);
	size_t cap = retro_serialize_size(); void *buf = malloc(cap);
	remove(av[4]);
	if (!buf || !retro_serialize(buf, cap) || frog_ab_write(av[4], &id, buf, cap, cap) < 0) { fprintf(stderr, "no state\n"); return 1; }
	if (ac > 5 && vd && (f = fopen(av[5], "wb"))) {
		fprintf(f, "P6\n%u %u\n255\n", vw, vh);
		for (unsigned y = 0; y < vh; y++)
			for (unsigned x = 0; x < vw; x++) {
				uint16_t c = ((const uint16_t *) ((const char *) vd + y * vp))[x];
				uint8_t o[3] = { (c >> 11) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3 };
				fwrite(o, 1, 3, f);
			}
		fclose(f);
	}
	return 0;
}
