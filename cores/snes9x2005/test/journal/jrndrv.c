/* SPDX-License-Identifier: MIT
 * test/journal/jrndrv.c: runs a ROM without a window, commands on standard input (journal.sh builds it with an archive):
 *   run N        N frames
 *   av MASK      from now on frame n is drawn only if bit n mod 32 of MASK is set (ffffffff: all)
 *   save FILE / load FILE   a raw save state
 *   buf          from now on the picture hash also takes the 239 lines of the screen buffer after every frame
 *   hash         the hashes of all pictures handed over and of all sound since the start or the last load */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
#define SEED 1469598103934665603ULL
static uint64_t hv = SEED, ha = SEED;
static uint32_t mask = 0xffffffffu, nth;
static uint64_t mix(uint64_t h, const void* p, size_t n)
{
   uint32_t a = h >> 32, b = (uint32_t) h, w;
   const uint8_t* q = p;
   for (; n >= 4; n -= 4, q += 4)
   {
      memcpy(&w, q, 4);
      a = (a ^ w) * 0x01000193u;
      b = (b ^ w) * 0x5bd1e995u;
   }
   return ((uint64_t) a << 32) | b;
}
static bool env(unsigned c, void* d)
{
   switch (c)
   {
   case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return true;
   case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
   case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char**) d = "."; return true;
   case RETRO_ENVIRONMENT_GET_VARIABLE: ((struct retro_variable*) d)->value = NULL; return false;
   case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool*) d = false; return true;
   case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool*) d = true; return true;
   case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
      if (mask == 0xffffffffu)
         return false;
      *(int*) d = 2 | (int) ((mask >> (nth++ & 31)) & 1);
      return true;
   }
   return false;
}
static const char* scr;
static size_t scrp;
static bool buf;
static void video(const void* d, unsigned w, unsigned h, size_t p)
{
   unsigned y;
   if (d)
   {
      scr = d;
      scrp = p;
   }
   for (y = 0; d && y < h; y++)
      hv = mix(hv, (const char*) d + y * p, w * 2);
}
static size_t batch(const int16_t* d, size_t n) { ha = mix(ha, d, n * 4); return n; }
static void one(int16_t l, int16_t r) { int16_t x [2] = {l, r}; batch(x, 1); }
static void poll(void) {}
static int16_t input(unsigned a, unsigned b, unsigned c, unsigned d) { (void) a; (void) b; (void) c; (void) d; return 0; }

int main(int ac, char** av)
{
   static char ln [4096], c [16], a [4000];
   struct retro_game_info g = {0};
   size_t cap;
   void* st;
   FILE* f = ac > 1 ? fopen(av [1], "rb") : NULL;
   if (!f)
      return 2;
   fseek(f, 0, SEEK_END);
   g.path = av [1];
   g.size = ftell(f);
   rewind(f);
   g.data = malloc(g.size);
   if (fread((void*) g.data, 1, g.size, f) != g.size)
      return 2;
   fclose(f);
   retro_set_environment(env);
   retro_set_video_refresh(video);
   retro_set_audio_sample(one);
   retro_set_audio_sample_batch(batch);
   retro_set_input_poll(poll);
   retro_set_input_state(input);
   retro_init();
   if (!retro_load_game(&g))
      return 2;
   cap = retro_serialize_size();
   st = calloc(1, cap);
   while (fgets(ln, sizeof(ln), stdin))
   {
      int k = sscanf(ln, "%15s %3999s", c, a);
      if (k < 1)
         continue;
      if (!strcmp(c, "run"))
         for (k = atoi(a); k > 0; k--)
         {
            unsigned y;
            retro_run();
            for (y = 0; buf && scr && y < 239; y++)
               hv = mix(hv, scr + y * scrp, 512);
         }
      else if (!strcmp(c, "buf"))
         buf = true;
      else if (!strcmp(c, "av"))
      {
         mask = strtoul(a, NULL, 16);
         nth = 0;
      }
      else if (!strcmp(c, "save"))
      {
         if (!retro_serialize(st, cap) || !(f = fopen(a, "wb")) || fwrite(st, 1, cap, f) != cap || fclose(f))
            return 3;
      }
      else if (!strcmp(c, "load"))
      {
         if (!(f = fopen(a, "rb")) || fread(st, 1, cap, f) != cap || fclose(f) || !retro_unserialize(st, cap))
            return 3;
         hv = ha = SEED;
      }
      else if (!strcmp(c, "hash"))
         printf("video %016llx audio %016llx\n", (unsigned long long) hv, (unsigned long long) ha);
      else
         return 2;
      fflush(stdout);
   }
   return 0;
}
