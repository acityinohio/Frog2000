/* SPDX-License-Identifier: MIT
 *
 * test/mixfuzz.c CASES SEED: the S-DSP mixer of patch 0021 against the
 * functions it replaced, on random sound states (test/mixfuzz.sh builds it
 * with the tree's soundux.c and -DFROGOS_MIX_CHECK: S9xMixSamples() then
 * runs both on the same state and aborts on a difference in the samples or
 * the sound state).  Each case: random channels (all envelope modes, noise,
 * pitch modulation, frequencies on both sides of 1.0, block ends, loops),
 * echo (delay, FIR taps, feedback) and volumes, then 1-6 frames with random
 * register writes between them.  Every frame S9xMixSamplesLowPass() with
 * range 0, which passes the samples through, is compared with
 * S9xMixSamples() on a copy of the state. */
#include "soundux.c"
#include <stdio.h>

int32_t Echo [24000], MixBuffer [SOUND_BUFFER_SIZE], EchoBuffer [SOUND_BUFFER_SIZE], FilterTaps [8], Loop [16];
uint32_t Z;
SSoundData SoundData;
SoundStatus so;
SAPU APU;
SIAPU IAPU;
SSettings Settings;
int32_t NoiseFreq [32], FilterValues [4][2];
static uint8_t ram [0x10000 + 64];
void S9xFixEnvelope(int32_t channel, uint8_t gain, uint8_t adsr1, uint8_t adsr2)   /* (apu.c; not reached) */
{
   (void) channel; (void) gain; (void) adsr1; (void) adsr2;
   abort();
}

static uint32_t rs;
static uint32_t rnd(void)
{
   rs ^= rs << 13;
   rs ^= rs >> 17;
   rs ^= rs << 5;
   return rs;
}
#define R(n) (rnd() % (uint32_t) (n))

static uint32_t cov [8];

static void channel(int32_t j)
{
   static const int32_t modes [] = { SOUND_ATTACK, SOUND_DECAY, SOUND_SUSTAIN, SOUND_RELEASE, SOUND_GAIN,
      SOUND_INCREASE_LINEAR, SOUND_INCREASE_BENT_LINE, SOUND_DECREASE_LINEAR, SOUND_DECREASE_EXPONENTIAL };
   Channel* ch = &SoundData.channels [j];
   int32_t* echo = ch->echo_buf_ptr;
   int32_t i;
   memset(ch, 0, sizeof(*ch));
   ch->echo_buf_ptr = echo;
   ch->block = ch->decoded;
   if (!R(6))
      return;   /* silent */
   ch->state = modes [R(9)];
   ch->type = R(5) ? SOUND_SAMPLE : SOUND_NOISE;
   ch->volume_left = (int16_t) (R(256) - 128);
   ch->volume_right = (int16_t) (R(256) - 128);
   ch->frequency = R(3) ? R(0x10000) : R(4) ? 0x10000 + R(0x30000) : R(8) << 15;
   ch->count = R(0x10000);
   ch->loop = R(2);
   ch->envx = R(128);
   ch->envxx = (ch->envx << ENVX_SHIFT) + (int32_t) R(1 << ENVX_SHIFT);
   ch->envx_target = R(128);
   ch->left_vol_level = (int16_t) ((ch->envx * ch->volume_left) / 128);
   ch->right_vol_level = (int16_t) ((ch->envx * ch->volume_right) / 128);
   ch->env_error = R(0x10000);
   ch->erate = R(4) ? R(0x4000) : R(3) ? R(0x40000) : 0;
   ch->sustain_level = 1 + R(8);
   ch->decay_rate = R(2);
   ch->sustain_rate = R(3) ? 1 : R(2) ? 0 : ~0u;
   ch->env_ind_attack = R(16);
   ch->env_ind_decay = R(8);
   ch->env_ind_sustain = R(32);
   for (i = 0; i < 16; i++)
      ch->decoded [i] = (int16_t) rnd();
   ch->sample = (int16_t) rnd();
   ch->next_sample = R(3) ? (int16_t) rnd() : ch->sample;
   ch->interpolate = R(3) ? (int32_t) R(0x10000) - 0x8000 : 0;
   ch->previous [0] = (int16_t) rnd();
   ch->previous [1] = (int16_t) rnd();
   ch->sample_number = R(256);
   ch->last_block = R(2);
   ch->needs_decode = !R(3);
   ch->block_pointer = R(0x10000);
   ch->sample_pointer = R(20) ? R(16) : LAST_SAMPLE;
   ch->mode = R(8);
}

static void globals(void)
{
   int32_t i;
   for (i = 0; i < 8; i++)
      S9xSetFilterCoefficient(i, R(3) ? (int32_t) R(256) - 128 : i ? 0 : 127);
   if (!R(6))
      for (i = 0; i < 8; i++)
         S9xSetFilterCoefficient(i, i ? 0 : 127);
   SoundData.echo_write_enabled = R(8) != 0;
   APU.DSP [APU_EON] = (uint8_t) (R(4) ? rnd() : 0);
   S9xSetEchoDelay(R(16));
   S9xSetEchoFeedback((int32_t) R(256) - 128);
   S9xSetEchoVolume((int16_t) (R(256) - 128), (int16_t) (R(256) - 128));
   S9xSetMasterVolume((int16_t) (R(256) - 128), (int16_t) (R(256) - 128));
   S9xSetFrequencyModulationEnable((uint8_t) (R(3) ? 0 : rnd()));
   APU.DSP [APU_NON] = (uint8_t) (R(3) ? 0 : rnd());
}

int main(int argc, char** argv)
{
   static int16_t a [SOUND_BUFFER_SIZE], b [SOUND_BUFFER_SIZE];
   static struct { SSoundData sd; SAPU apu; SoundStatus so; int32_t echo [24000], loop [16]; uint32_t z; } s0, s1;
   uint32_t cases = argc > 1 ? strtoul(argv [1], NULL, 0) : 1000, c;
   int32_t i, j;
   rs = (argc > 2 ? strtoul(argv [2], NULL, 0) : 1) * 2654435761u | 1;
   IAPU.RAM = ram;
   so.playback_rate = 32040;
   so.freqbase = 0x10000;
   so.noise_gen = 1;
   for (i = 0; i < 32; i++)
      NoiseFreq [i] = 16 << (i / 3);
   for (i = 0; i < 16 * 10; i++)
      (&AttackERate [0][0]) [i] = R(0x3000);
   for (i = 0; i < 8 * 10; i++)
      (&DecayERate [0][0]) [i] = R(0x3000);
   for (i = 0; i < 32 * 10; i++)
   {
      (&SustainERate [0][0]) [i] = R(0x3000);
      (&IncreaseERate [0][0]) [i] = R(0x3000);
      (&DecreaseERateExp [0][0]) [i] = R(0x3000);
   }
   for (i = 0; i < 0x10000; i++)
      ram [i] = (uint8_t) rnd();
   for (c = 0; c < cases; c++)
   {
      int32_t frames = 1 + R(6);
      Settings.InterpolatedSound = R(8) != 0;
      so.mute_sound = false;
      for (i = 0; i < 256; i++)
         ram [R(0x10000)] = (uint8_t) (R(4) ? rnd() : R(4));
      APU.DSP [APU_DIR] = (uint8_t) rnd();
      globals();
      for (j = 0; j < 8; j++)
         channel(j);
      if (!R(4))
         for (i = 0; i < 24000; i++)
            Echo [i] = (int32_t) (rnd() >> 14) - (1 << 17);
      while (frames--)
      {
         int32_t n = R(5) ? 1068 : 2 * (1 + (int32_t) R(SOUND_BUFFER_SIZE / 2));
         for (j = 0; j < 8; j++)
            cov [0] += SoundData.channels [j].state == SOUND_SILENT, cov [1] += SoundData.channels [j].type == SOUND_NOISE;
         cov [2] += SoundData.echo_enable != 0;
         cov [3] += SoundData.echo_enable && SoundData.echo_buffer_size == 0;
         cov [4] += SoundData.echo_enable && !FilterTapDefinitionBitfield;
         cov [5] += (SoundData.pitch_mod & ~APU.DSP [APU_NON]) != 0;
#define SAVE(s) (memcpy(&s.sd, &SoundData, sizeof(s.sd)), memcpy(&s.apu, &APU, sizeof(APU)), memcpy(&s.so, &so, sizeof(so)), \
                 memcpy(s.echo, Echo, sizeof(Echo)), memcpy(s.loop, Loop, sizeof(Loop)), s.z = Z)
         SAVE(s0);
         if (!(SoundData.pitch_mod & ~APU.DSP [APU_NON]))   /* (mix_wave persists) */
         {
            MixOutputPrev [0] = MixOutputPrev [1] = 0;
            S9xMixSamplesLowPass(b, n, 0);
            SAVE(s1);
            memcpy(&SoundData, &s0.sd, sizeof(SoundData));
            memcpy(&APU, &s0.apu, sizeof(APU));
            memcpy(&so, &s0.so, sizeof(so));
            memcpy(Echo, s0.echo, sizeof(Echo));
            memcpy(Loop, s0.loop, sizeof(Loop));
            Z = s0.z;
            S9xMixSamples(a, n);
            SAVE(s0);
            if (memcmp(a, b, n * sizeof(a [0])) || memcmp(&s0, &s1, sizeof(s0)))
            {
               printf("mixfuzz: LowPass DIFFERENCE in case %lu\n", (unsigned long) c);
               return 1;
            }
         }
         else
            S9xMixSamples(a, n);
         if (!R(3))
            globals();
         for (j = 0; j < 8; j++)
            if (!R(5))
               channel(j);
            else if (!R(6))
               S9xSetSoundKeyOff(j);
      }
   }
   printf("mixfuzz: %lu cases, 0 differences; channel-frames silent %lu noise %lu; frames echo %lu (delay 0: %lu, no filter: %lu) pitch modulation %lu\n",
          (unsigned long) cases, (unsigned long) cov [0], (unsigned long) cov [1], (unsigned long) cov [2], (unsigned long) cov [3],
          (unsigned long) cov [4], (unsigned long) cov [5]);
   return 0;
}
