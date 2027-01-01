# Facts: the sound chip of the Game Boy and Game Boy Color

All four channels, the sequencer, wave memory, mixing and the analogue side. In our own words, for writing the C
version from. No source of an emulator was read for it, only descriptions of the hardware and test programs.

Machines: DMG (CPU B/C) for games without the CGB flag, CGB (CPU CGB E; D differs in one known place, 17.3) for games
with it. Where nothing is said, we take a fact for both. But what has only SS or AG as source is proven for the CGB
alone: a DMG has no register that shows the output of a channel (O3, O15).

## How to read it

Each fact has a number, a mark and a source. Numbers never change; later facts stand out of order.

| Mark | Meaning, and how sure |
|---|---|
| T | tested: a test program that was passed on real machines proves it, and a model built from this sheet passes it too (chapter 18). Sure for the models named |
| D | a document says it, and its writer measured consoles. Quite sure, no number checked by us |
| C | computed or concluded here, from the facts named |
| S | said, without telling how the writer knows it |
| ? | sources disagree or leave a gap; the text says what is not sure, and there is a question in chapter 19 |

| Short | Document |
|---|---|
| PD | Pan Docs: Audio, Audio registers, Audio details, CGB registers, Power-up sequence, Timer obscure behaviour |
| SG | Shay Green (blargg), "Game Boy Sound Operation" and the page "Gameboy sound hardware" of the gbdev wiki, which is the same text, carried on. Measured on DMG-03/05/06, MGB-01, CGB-02/04/05 (numbers of the boards, not of the CPU). Read through a tool that retells pages |
| SS name | SameSuite, folder `apu`: tests of Lior Halphon for a CGB, they read PCM12/34. "CPU CGB E passes all, D all but one"; DMG-B passes `div_write_trigger` and `div_write_trigger_10` |
| dmg n, cgb n | Shay Green's `dmg_sound` and `cgb_sound`, test n; "dmg 03 #9" is part 9 of it |
| AG | AGE test roms of Christoph Sprenger (github c-sp/age-test-roms, MIT), only the test `speed-switch/spsw-ch2-lc-delay`: passed on CPU CGB B, C, E |
| GH | gbc-hw-tests of Antonio Nino Diaz (github AntonioND, MIT), only `sound/fade_double_speed` with its recorded result |
| MO | mooneye-test-suite: `boot_hwio-*`, `unused_hwio-GS`, `unused_hwio-C` |
| TC | TCAGBD, Antonio Nino Diaz |
| KS | Ken Shirriff, two articles on the amplifier chips of the Game Boys (righto.com, May and June 2020) |
| SCH | Joonas Javanainen (Gekkio), gb-schematics: DMG-CPU-06, DMG-JACK, MGB-xCPU, sheet `audio` |
| PSG | psgcabal, "Game Boy sound comparison": recordings of all models with notes |
| TG | gbdev wiki, "Tricky-to-emulate games" |
| WB | gbdev wiki, "Gameboy Bootstrap ROM": what the boot program of the DMG does, in which order. TG and WB were read through the same tool as SG |
| ND | a talk on nesdev about `dmg_sound` (t=13730): what people found by trying |

Numbers with `$` are hexadecimal, bit 0 is the lowest. NRxy names as usual: NR10 = `$FF10`. `On` is a question in
chapter 19.

---

## 1. Time

| No. | | Fact | Source |
|---|---|---|---|
| 1.1 | C | **Words in this sheet.** *clock*: 1/4,194,304 s, always, also in double speed. *M-cycle*: 4 clocks in normal speed, 2 in double speed. *step*: 4 clocks (1 MHz), the beat of channels 1, 2, 4 and of the sweep. *half step*: 2 clocks (2 MHz), the beat of channel 3. *event*: a tick of the sequencer (chapter 4) | our choice |
| 1.2 | C | **When an access happens.** All tests agree if we say: a read or write by the CPU happens at the very end of its M-cycle, after everything the chip does in that M-cycle. So "N M-cycles after a write" counts from the end of the write's M-cycle to the end of the read's. `ldh [NR14],a` and then `ld a,[hl]` is a read at N = 2; with n NOPs between, N = n + 2. The true moment inside the M-cycle is not known, and only distances between accesses matter | chapter 18 |
| 1.3 | T | **Order inside one M-cycle**: (1) DIV counts, and if its bit falls, the event happens with all its effects; (2) the steps and half steps of this M-cycle, one after the other; (3) the access of the CPU. An event changes the frequency before a timer that ends in the same M-cycle is loaded; with the order turned round the three sweep tests fail. After a speed switch (1) can come behind (3): 4.9 | SS channel_1_sweep, _sweep_restart, _sweep_restart_2 |
| 1.4 | T | **The one exception to (3): the value that a timer is loaded with.** If a timer (channel 1, 2 or the divider of channel 4) ends and is loaded in the same M-cycle as the CPU writes its frequency, the new value counts at once: the step itself was done with the old duty, width and shift, but the load takes the new number (8.8, 12.11) | SS channel_1_freq_change_timing-cgbDE, channel_4_freq_change, channel_1_duty_delay |
| 1.5 | T | The 1 MHz beat starts when the chip is switched on (NR52 bit 7 from 0 to 1): steps lie at 4, 8, 12 ... clocks after that write. In normal speed every M-cycle then has one step, at its end, and nothing has to be thought of. In double speed the M-cycle is half a step: a write can lie on a step ("even") or between two ("odd") | SS channel_1_align, _align_cpu, channel_4_align |
| 1.6 | T | A trigger of channel 1, 2 or 4 that is written between two steps acts as if it were written half a step (2 clocks) later. Channel 3 does not care, it runs on half steps | the same; SS channel_3_delay |
| 1.7 | D | Double speed changes nothing in the chip: all pitches and lengths stay. Only the CPU's M-cycle and DIV are faster, and the sequencer takes another bit of DIV (4.1) | PD; TC; GH: an envelope takes the same time in both speeds |
| 1.8 | C | After a speed switch the CPU can lie "odd" in normal speed too, if the chip was switched on at an odd place in double speed. The rules 1.5 and 1.6 hold unchanged if the core keeps one bit "half step since power on". The chip goes on during the switch (4.8) | 1.5 |

## 2. Registers

2.1 (T; dmg 01, cgb 01, MO). **What a read gives**: the value written last, OR this mask. Bits that are always 1 are
not there or cannot be read.

| | NRx0 | NRx1 | NRx2 | NRx3 | NRx4 |
|---|---|---|---|---|---|
| channel 1, `$FF10`-`$FF14` | `$80` | `$3F` | `$00` | `$FF` | `$BF` |
| channel 2, `$FF15`-`$FF19` | `$FF` (no register) | `$3F` | `$00` | `$FF` | `$BF` |
| channel 3, `$FF1A`-`$FF1E` | `$7F` | `$FF` | `$9F` | `$FF` | `$BF` |
| channel 4, `$FF1F`-`$FF23` | `$FF` (no register) | `$FF` | `$00` | `$00` | `$BF` |
| `$FF24`, `$FF25`, `$FF26` | NR50 `$00` | NR51 `$00` | NR52 `$70` and 2.3 | | |

2.2 (D; PD). **What the bits mean.**

| Register | Bits |
|---|---|
| NR10 | 6-4 sweep period, 3 direction (1 = the number goes down), 2-0 shift |
| NR11, NR21 | 7-6 duty, 5-0 length: the counter gets 64 minus it |
| NR31 | 7-0 length: the counter gets 256 minus it |
| NR41 | 5-0 length, as NR11 |
| NR12, NR22, NR42 | 7-4 start volume, 3 direction (1 = up), 2-0 envelope period |
| NR13, NR23, NR33 | low 8 bits of the frequency number |
| NR14, NR24, NR34 | 7 trigger, 6 length on, 2-0 high bits of the frequency number |
| NR44 | 7 trigger, 6 length on |
| NR30 | 7 DAC on |
| NR32 | 6-5 level: 0 silent, 1 full, 2 half, 3 quarter |
| NR43 | 7-4 shift s, 3 width (1 = 7 bits), 2-0 divider r |
| NR50 | 7 VIN to the left, 6-4 left volume, 3 VIN to the right, 2-0 right volume |
| NR51 | 7-4 channels 4, 3, 2, 1 to the left, 3-0 channels 4, 3, 2, 1 to the right |
| NR52 | 7 chip on, 3-0 channels 4, 3, 2, 1 are on (read only) |

| No. | | Fact | Source |
|---|---|---|---|
| 2.3 | T | NR52 bits 0-3 say whether a channel is on. Not whether its DAC is on, and a volume of 0 leaves the bit at 1. Writing them does nothing | dmg 02 #13-#16; PD |
| 2.4 | T | `$FF15`, `$FF1F` and `$FF27`-`$FF2F` read `$FF` | MO |
| 2.5 | D | The registers read back what was written. The chip's own changes (envelope, sweep) cannot be seen: NR12 keeps the start volume, and NR13/14 cannot be read anyway | PD; dmg 01 |
| 2.6 | T | CGB: `$FF76` (PCM12) and `$FF77` (PCM34) are read only, see 14.6. They also answer on a CGB that runs a game without the CGB flag. DMG: `$FF` | MO unused_hwio-C, -GS |

## 3. Switching the chip off and on (NR52 bit 7)

| No. | | Fact | Source |
|---|---|---|---|
| 3.1 | T | From 1 to 0: all channels off at once, NR10-NR51 become 0 (reads then give the masks of 2.1), NR52 reads `$70` | dmg 01 #3, #5, #7; dmg 11, cgb 11 |
| 3.2 | T | While it is off, writes to NR10-NR51 are ignored. **DMG only:** the length part of NR11, NR21, NR31, NR41 is still taken; the duty bits are not. CGB: nothing is taken | dmg 01 #6, dmg 11 #4, cgb 11 #4; duty bits: ND |
| 3.3 | T | **Length counters.** DMG: power off does not change them, they stand still while it is off and go on with the same numbers. CGB: they are 0 after power on, so the next trigger loads the maximum | dmg 08 (reads back 33 44 11 22), cgb 08 (40 00 40 40) |
| 3.4 | T | Wave memory is not touched, and can be read and written freely while the chip is off | dmg 01 #2, #4; dmg 09 |
| 3.5 | T | From 0 to 1: the sequencer starts again (4.4), the duty position of channels 1 and 2 becomes 0 and their output is 0 until the first step, the sample buffer of channel 3 becomes 0, the 1 MHz beat starts (1.5) | SS channel_1_duty, channel_3_delay, channel_1_align_cpu |
| 3.6 | S | Writing 1 when it is already 1 does nothing of this | ND; fits all tests |
| 3.7 | T | DIV and its bits run on whatever NR52 does; only the count of the events starts again | dmg 07 #5 |
| 3.8 | D | The frequency numbers, NR50 and NR51 are 0 after power on too, so nothing is heard until NR51 is written | dmg 11 #3; 3.1 |

## 4. The sequencer

| No. | | Fact | Source |
|---|---|---|---|
| 4.1 | T | There is no timer of its own. An **event** happens when a bit of the 16-bit counter behind DIV falls from 1 to 0: bit 12 in normal speed (bit 4 of DIV), bit 13 in double speed (bit 5 of DIV). That is every 8192 clocks, 512 times a second, in both speeds. (TC 5.1.1 names one bit higher and 256 Hz; the tests say no) | SS channel_3_stop_div (double), channel_1_stop_div (normal), div_write_trigger; PD |
| 4.2 | T | A write to DIV clears the counter. If the bit was 1, that is an event at once, in the M-cycle of the write. If it was 0, no event, and the next one comes 8192 clocks after the write. We do this event like every other one, before the steps of that M-cycle (1.3), although the write comes at its end; no test looks that close | SS div_write_trigger: a game can make events as fast as it likes |
| 4.3 | T | Events go through steps 0 to 7 and begin again: | SS div_write_trigger, _volume, channel_1_volume_div; dmg 07 |

| Event is step | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| length counters (256 Hz) | x | | x | | x | | x | |
| sweep timer (128 Hz) | | | x | | | | x | |
| envelope timers (64 Hz) | | | | | | | | x |
| volume may move (CGB-E, 6.5) | | x | | x | | x | | x |

| No. | | Fact | Source |
|---|---|---|---|
| 4.4 | T | After power on the next event is step 0. **But if the bit of 4.1 is 1 at that moment, the first event does nothing**, and the second is step 0. Until that first event the chip behaves as if step 7 came next: a write to NRx4 clocks the length (5.5). A core can simply start at step 7 in this case, if it has rule 6.4; that gives the same results in all tests. (The two ways differ only if 6.6 happens before that first event.) DMG and CGB | SS div_write_trigger_10 (DMG-B too), _volume_10, div_trigger_volume_10 |
| 4.5 | C | "The next event does not clock the length" in the facts below means: the next step is 1, 3, 5 or 7 | 4.3 |
| 4.6 | T | The effects of an event are there at once: in the M-cycle in which DIV shows the new value NR52 shows the channel off, and PCM12 shows 0. Exception: 4.9 | SS channel_1_stop_div, channel_1_volume_div |
| 4.7 | S | STOP without a speed switch. DMG: the whole machine stands still, no sound. CGB: the sound goes on. Our core gives silence on both (`cpu.md` 10.7) | TC 3.5 |
| 4.8 | T | **Speed switch** (KEY1, then STOP). For the sequencer it is a write to DIV: one event if the bit of the **old** speed is 1 in the M-cycle before the one that clears the counter (s+1 in `machine.md` 10.4). Then the CPU stands for 32,768 M-cycles of the new speed, and in them DIV counts, the channels play and the events come as always: 8 on the way to double speed, 16 on the way back. PD says something else: 2050 M-cycles in which DIV stands, so that events are missing. With that one value of every pair in the test comes out wrong | AG: this rule and 4.9 give all its 60 values; `machine.md` 10.3, 10.4 |
| 4.9 | T | **Late by one M-cycle.** If the chip was switched on in normal speed, then in double speed after the first switch the effect of an event is seen one M-cycle later than in 4.6: in the M-cycle in which DIV shows the new value the channel is still on. In double speed after the second such switch it is not late, after the third it is again. Neither a write to DIV nor a new start of the channel changes that; switching the chip off and on in double speed ends it. A core needs one bit: 0 when the chip is switched on, turned over at every switch from normal to double speed. While it is 1 and the speed is double, the event is done behind the access of the CPU | AG. Seen only on channel 2 that goes off by its length: O10 |
| 4.10 | C | The likely reason for 4.9: a pair of switches moves the M-cycles by 1 clock against the rest of the machine (`machine.md` 10.9), so they end between two half steps of the chip | 4.9 |

## 5. Length counters

Channels 1, 2, 4: 1 to 64. Channel 3: 1 to 256. "Maximum" is 64 or 256.

| No. | | Fact | Source |
|---|---|---|---|
| 5.1 | T | A write to NRx1 loads the counter at any time, channel on or off: 64 (256) minus the number, so 0 gives the maximum | dmg 02 #3, #4, #12 |
| 5.2 | T | At an event of step 0, 2, 4, 6: if length is on (NRx4 bit 6) and the counter is not 0, it goes down by 1. If it becomes 0 the channel goes off. It counts also while the channel is off | dmg 02 #2, #9, #11 |
| 5.3 | T | At 0 it stays at 0 and does nothing more, until NRx1 or a trigger loads it. Switching length off, or loading NRx1, does not bring the channel back | dmg 02 #8, #10; 03 #6 |
| 5.4 | T | Trigger: only if the counter is 0 it is loaded with the maximum. Otherwise a trigger leaves it alone | dmg 02 #5-#7; 03 #10 |
| 5.5 | T | **The extra clock.** A write to NRx4 while the next event does not clock the length (4.5): if length was off before, is on now, and the counter is not 0, the counter goes down by 1 at once. If it becomes 0 and the write has no trigger bit, the channel goes off | dmg 03 #2-#6; SS channel_3_stop_div |
| 5.6 | T | On to on, on to off and off to off do not clock. (CPU CGB B and older: off to off clocks too, 17.2) | dmg 03 #4 |
| 5.7 | T | **Trigger in the same half.** If a trigger loads the maximum (5.4) while the next event does not clock the length, and length is on after this write, the counter gets the maximum minus 1 (63 or 255) | dmg 03 #8 |
| 5.8 | T | Order in one write: first 5.5, then the trigger. So length 1, `$C0` written in that half: the extra clock makes 0, the trigger loads 64 and takes one off: 63. The channel stays on | dmg 03 #9 |
| 5.9 | T | All of this also happens when the DAC is off and the trigger cannot switch the channel on | dmg 03 #11, #12 |

## 6. Envelopes (channels 1, 2, 4)

| No. | | Fact | Source |
|---|---|---|---|
| 6.1 | T | Trigger: the volume becomes NRx2 bits 7-4, direction and period are taken, the timer starts new. It can be heard and read at once (a read 2 M-cycles later shows it) | SS channel_1_restart_nrx2_glitch |
| 6.2 | T | Period p from 1 to 7: the volume moves by 1 at every p-th event of step 7 after the trigger. With p = 1 the first move comes at the next step 7 | SS channel_1_volume_div, div_write_trigger_volume |
| 6.3 | D | The volume stays between 0 and 15. When a move would leave that range the volume stays and the envelope has stopped: no moves until the next trigger | SG |
| 6.4 | D | If the trigger comes when the next event is step 7, the timer starts with p + 1, so that event does not count. No test checks it alone; 4.4 fits it | SG; PD |
| 6.5 | T | **CGB-E, how the timer works.** A timer counts down at step 7. When it is at 0 and the period is not 0, the volume moves and the timer is loaded with the period; this is looked at in every event of step 1, 3, 5, 7, and at step 7 after the counting. With period 0 the timer rests at 0. In normal play that is the same as 6.2 | SS channel_1_nrx2_speed_change, channel_1_nrx2_glitch |
| 6.6 | T | **So switching an envelope on by a write gives one move early.** NRx2 from period 0 to period p while the channel plays: the volume moves at the very next step 1, 3, 5 or 7, and from then on every p-th step 7. Seen: `$08`, then `$09` 1024 M-cycles after a DIV reset: volume 1 (7.2), 2 at the second event, 3 at the 8th. With `$0A` instead: 1, 2, and 3 at the 16th | the same |
| 6.7 | T | A new period (not 0) instead of another one (not 0) counts from the next load: the running count goes to its end. Seen: `$09` to `$0A` and `$0A` to `$09` | SS channel_1_nrx2_speed_change, its tests 1 and 2 |
| 6.8 | T | Period 0 written: no more moves, from now on | the same, its test 5 |
| 6.9 | ? | "Period 0 counts as 8" (SG, PD) is not what CGB-E does: see 6.6. It could be true for other models; SG lists "an extra clock in some cases" after period 0 as not finished | O2 |
| 6.10 | T | The envelope reaching 0 does not switch the channel off | dmg 02 #16 |

## 7. Writing NRx2 while the channel plays ("zombie mode")

A game can move the volume without a trigger. Prehistorik Man, Shantae (to stop a sound) and the music program LSDj use
it (TG; for LSDj a report at mgba.io, no. 2029, text only). V is the volume before the write, all results modulo 16.

| No. | | Fact | Source |
|---|---|---|---|
| 7.1 | T | First: if bits 7-3 of the new value are all 0, the DAC goes off and the channel with it, whatever follows. The start volume in the new value is never used before the next trigger | dmg 02 #13 |
| 7.2 | T | **CGB-E**, for an envelope that has not stopped. Tried with V = 0, 1, 4, 7, 8, 10, 14, 15; V = 0 with the old direction down could not be tried (the DAC is off then): | SS channel_1_volume and channel_2_volume (128 cases each), _nrx2_glitch, _restart_nrx2_glitch |

| Old direction, old period | new: up | new: down, period 0 | new: down, period not 0 |
|---|---|---|---|
| up, 0 | V + 1 | 16 - V | 15 - V |
| up, not 0 | V | 16 - V | 16 - V |
| down, 0 | 15 - V | V | V - 1 |
| down, not 0 | 14 - V | V | V |

| No. | | Fact | Source |
|---|---|---|---|
| 7.3 | D | **CGB-02 and CGB-04** (older CPUs): (a) old period 0 and the envelope has not stopped: V + 1; otherwise, if the old direction was down: V + 2. (b) then, if the direction changes: 16 - V. Worked out, that is the table of 7.2 in 7 of its 12 cells. The others: down 0 to down (both) gives V + 1, down not 0 to down (both) gives V + 2, up 0 to down 0 gives 15 - V | SG; compared here |
| 7.4 | D | **DMG and MGB**: writes that find an old period of 0 or of 7 (old value `$x0` or `$x7`) give erratic results. Not described any further, and whether `$xF` belongs to them is not said. For the rest of the cases nothing else is said, so 7.3 is the best guess | SG; O1 |
| 7.5 | D | **The one thing that all measured models do**: old value `$x8` (up, period 0), new value `$x8`: V + 1. Fifteen times gives V - 1. So a program that wants to run everywhere uses only this | SG; 7.2 agrees for CGB-E |
| 7.6 | ? | CGB-05 after SG: if the direction does not change, only old `$x8` changes the volume. Of a change of direction it only says that it is not quite as in 7.3. 7.2 adds down 0 to down not 0 (V - 1), measured later on CPU CGB E. The board CGB-05 is not one CPU revision | SG against SS. We take 7.2 |
| 7.7 | T | Direction and period of the new value are valid at once for the envelope (6.6-6.8) | SS channel_1_nrx2_speed_change |
| 7.8 | T | A trigger later sets everything right: volume and timer as in 6.1 | SS channel_1_restart_nrx2_glitch |

## 8. Channels 1 and 2: timer and duty

F is the 11-bit frequency number, **L = 2048 - F**, from 1 to 2048.

| No. | | Fact | Source |
|---|---|---|---|
| 8.1 | T | The duty position (0 to 7) goes forward by one every L steps = 4 L clocks. Tone: 131072 / L Hz | SS channel_1_delay, _freq_change; PD |
| 8.2 | T | **Duty tables**, with position 0 after power on, and the position going forward before it is looked at: | SS channel_1_duty; SG has the same |

| Duty | position 0 1 2 3 4 5 6 7 | high |
|---|---|---|
| 0 | 0 0 0 0 0 0 0 1 | 1/8 |
| 1 | 1 0 0 0 0 0 0 1 | 2/8 |
| 2 | 1 0 0 0 0 1 1 1 | 4/8 |
| 3 | 0 1 1 1 1 1 1 0 | 6/8 |

| No. | | Fact | Source |
|---|---|---|---|
| 8.3 | T | The output is the volume where the table has a 1 and 0 where it has a 0. It is looked up when the position moves, and held until the next move. After power on it is held at 0 until the first move, although table 1 and 2 have a 1 at position 0 | SS channel_1_duty, _duty_delay; PD |
| 8.4 | T | **First move after a trigger, channel was off: 4 (L + 2) clocks after the write** (+2 if odd, 1.6) | SS channel_1_delay (L = 1, 2), channel_1_stop_div (L = 2047) |
| 8.5 | T | **First move after a trigger, channel was on: 4 (L + 1) clocks after the write** (+2 if odd). The old count is thrown away | SS channel_1_restart |
| 8.6 | T | A trigger never changes the duty position. After a retrigger the output goes on with the value it has, with the new volume at once, and the next move goes to the position the old tone would have had next. Only power off sets it to 0. Triggering more often than every L + 1 steps makes the channel stand still | SS channel_1_restart, _stop_restart, _restart_nrx2_glitch |
| 8.7 | T | While the channel is off the position and the timer stand still. After the DAC was switched off and on and the channel triggered, the tone goes on at the old position | SS channel_1_stop_restart |
| 8.8 | T | **New frequency without trigger**: taken when the running count ends. If the write is in the same M-cycle as the end, it counts for the load of that moment. In double speed on CGB-D and E also one M-cycle later (2 clocks after the move); two M-cycles later it waits for the next one. (AGB, and CPU CGB C and older as far as the test can be read there: only in the M-cycle of the move) | SS channel_1_freq_change, _freq_change_timing-cgbDE, -A |
| 8.9 | T | **New duty**: counts from the next move. If the write is in the same M-cycle as a move, that move still used the old duty | SS channel_1_duty_delay |
| 8.10 | C | SG says that a trigger does not change "the low two bits of the frequency timer" (a timer that counts clocks). That is the same as: everything happens on the 1 MHz beat (1.5) | SG |

Examples to check a program with. PCM12 is read N M-cycles after the write to NR14, normal speed, chip fresh from power
on, volume 8. (SS channel_1_delay, channel_1_freq_change)

| Case | N | read |
|---|---|---|
| F = `$7FF`, duty 3 | 2, 3-8, 9 | 0, 8, 0 |
| F = `$7FE`, duty 3 | 2, 3, 4-15, 16, 17 | 0, 0, 8, 0, 0 |
| F = `$7FC`, duty 2; then, in M-cycle 2, NR13 = `$FE` | 4-13, 14-19 | 0, 8 |

In the last case the first move comes at 6, with the old L = 4, the others 2 apart (8, 10, 12, 14). The fifth gives 1.

## 9. The sweep of channel 1

"Calculate" means: new = shadow + (shadow >> shift), or shadow - (shadow >> shift) if NR10 bit 3 is 1.

| No. | | Fact | Source |
|---|---|---|---|
| 9.1 | T | Trigger: the shadow number becomes F (with the high bits of this very write). The sweep timer is loaded with the period, or 8 if it is 0. The sweep is on if period or shift is not 0, otherwise off; that stays so until the next trigger. "Down was used" (9.7) is cleared | dmg 04 #8-#10; 05 #2, #3 |
| 9.2 | T | Trigger with shift not 0: one calculation for the check alone. Above 2047 the channel goes off (9.9 for when). With shift 0: no check | dmg 04 #2, #3; 06 |
| 9.3 | T | At an event of step 2 or 6 the timer goes down by 1. At 0 it is loaded again with the period of NR10 as it is now (0 counts as 8), also while the period is 0. Then, if the sweep is on **and** the period is not 0: calculate. Above 2047: channel off. Otherwise, if the shift is not 0: shadow and F become the new number, and a second calculation from the new number is made for the check alone; above 2047 the channel goes off | dmg 04 #4-#7, #11, #12; 05 #2, #9 |
| 9.4 | T | With shift 0 and period not 0 the calculation is made, so F above 1023 switches the channel off (2 F above 2047), but F does not change. Down with shift 0 gives 0 and never stops it | dmg 04 #3, #11; 05 #5 |
| 9.5 | T | The sweep works on the shadow. NR13/NR14 written without a trigger change the tone at once (8.8), but the next sweep writes its own number over it | dmg 05 #3, #9 |
| 9.6 | T | Down is a true subtraction (no missing 1). Test: F = `$5B0`, shift 4 down, gives `$555`; then shift 1 up gives `$7FF`, which is allowed. With `$5B1` the channel goes off | dmg 05 #7, #8. DMG and CGB |
| 9.7 | T | **Down used once, then cleared**: if since the last trigger any calculation was made with bit 3 = 1 (at the trigger, at an event, also with shift 0), a write to NR10 with bit 3 = 0 switches the channel off at once. If there was none (period 0 at the event, no shift at the trigger), nothing happens. Changing period and shift while bit 3 stays 1 does no harm | dmg 05 #4-#6 |
| 9.8 | T | The highest F that a trigger with "up" allows, shift 1 to 7: `$555 $666 $71C $787 $7C1 $7E0 $7F0`. One more switches the channel off | dmg 06, cgb 06 |

**When, exactly.** In steps. E is the M-cycle of the event, W the one of the write.

| No. | | Fact | Source |
|---|---|---|---|
| 9.9 | T | The new F is there in E, before a timer that ends in E is loaded. If the first calculation fails (seen with shift 0), a read in E still shows the channel on, in E + 1 off. If the second fails: off at **E + 8** with shift 7. The check of a trigger: off at **W + 9** with shift 7. It fits that the chip needs a step for each place it shifts: E + 1 + shift, W + 2 + shift | SS channel_1_sweep (its last part), _sweep_restart, _sweep_restart_2. Only shift 7 (and 0) measured: O4 |
| 9.10 | T | Until then a write can change the result. NR10 with shift 0: the waiting check is dropped, the channel stays on. NR10 with another shift, not 0: the check is made at the old moment; the test overflows with the old and with the new shift, so which one counts is not known (our core: the new one). A new trigger: the check starts again from that trigger, with the F that the event had made | SS channel_1_sweep_restart, rounds 2-9 |
| 9.11 | T | A trigger one or two M-cycles before the event of step 2 or 6 comes too late for it: this event does not count for the sweep timer. Three M-cycles before it counts. Seen with period 1 and shift 0 on a channel that was on; whether the timer misses the event or only the calculation is lost cannot be seen. CGB-E; CGB-D is known to give something else | SS channel_1_sweep_restart_2; 17.3 |
| 9.13 | ? | PD says that a period other than 0, written after a period of 0, loads the timer at once. The tests say no: the timer runs on with its 8 and takes the new period when it ends. We take the tests | PD against dmg 05 #2, cgb 05 #2 |
| 9.12 | S | "GBC sweep differs from DMG" and Shantae needs it. No document says what would differ. Both test sets ask the same of both machines | TG; O11 |

## 10. Channel 3: timer and samples

L = 2048 - F. Positions 0 to 31; position 0 is the high half of `$FF30`, 1 the low half, and so on.

| No. | | Fact | Source |
|---|---|---|---|
| 10.1 | T | Every L half steps = 2 L clocks the position goes forward by one and the chip fetches: it reads the byte at position / 2 into the sample buffer. The output is the half of the buffer that the position means. The byte is fetched at every position, so twice each. Tone: 65536 / L Hz | SS channel_3_first_sample, _wave_ram_sync; dmg 09 |
| 10.2 | T | Trigger: position 0, but nothing is fetched. The buffer and the output stay as they were. **The first fetch comes 2 (L + 3) clocks after the write, and it is position 1**; then every 2 L clocks. Position 0 is heard for the first time after 31 more. Channel on or off before makes no difference. DMG and CGB | SS channel_3_delay, _first_sample, _restart_delay, _restart_during_delay, _restart_stop_delay; dmg 09, 10, 12, cgb 09 |
| 10.3 | C | The output between trigger and first fetch: position is 0 now, so it is the high half of the old buffer (PD says it so). Test _restart_delay cannot tell: its buffer holds the same twice | PD; 10.2 |
| 10.4 | T | After power on the buffer is 0. Nothing else clears it, no trigger and no switching of the DAC | SS channel_3_delay; _restart_delay |
| 10.5 | T | Level, NR32: the sample goes right by 0, 1 or 2 places (levels 1, 2, 3); level 0 gives 0. A write is heard at once, in the middle of a sample too; it changes no timing | SS channel_3_shift_delay, _shift_skip_delay; cgb 12 #9 |
| 10.6 | T | New frequency without trigger: counts from the next fetch | SS channel_3_freq_change_delay; cgb 12 #7. Same moment: O7 |
| 10.7 | T | NR30 bit 7 = 0: channel off at once, output 0. While it is off the timer stands still | SS channel_3_stop_delay, _restart_stop_delay |
| 10.8 | T | F = 0 is a normal number (L = 2048). NR51 = 0 or level 0 change nothing in the timing | cgb 12 #8-#10 |

## 11. Wave memory, `$FF30`-`$FF3F`

| No. | | Fact | Source |
|---|---|---|---|
| 11.1 | T | Channel 3 off (NR52 bit 2 = 0): plain memory, also with the DAC on or the chip off | SS channel_3_wave_ram_dac_on_rw; cgb 12 #5; dmg 01 |
| 11.2 | T | **CGB, channel 3 on**: every read, at any of the 16 addresses, gives the byte at position / 2, at any time. Every write goes to that byte. Between trigger and first fetch that is byte 0. (AGB: reads give `$FF`, writes are lost) | SS channel_3_wave_ram_locked_write, _wave_ram_sync, _restart_during_delay; cgb 09, cgb 12 #3, #6 |
| 11.3 | T | **DMG, channel 3 on**: an access works only in the M-cycle at whose end (1.2) the chip fetches, and then it goes to the byte just fetched, whatever the address. In all other M-cycles a read gives `$FF` and a write is lost. One half step beside is beside | dmg 09, dmg 12 |
| 11.4 | C | So on the DMG: with W the write to NR34, an access K M-cycles later works if K = (L + 3 + j L) / 2 is a whole number, for a j from 0 on. With L even that never happens (L + 3 is odd), if the frequency is not changed. With L odd it happens at every second fetch. L = 1: in every M-cycle | 10.2, 11.3; the tests start with another L |
| 11.5 | T | **DMG: a trigger while the channel plays can spoil wave memory.** It happens if the next fetch would have come exactly 2 clocks after the write to NR34, in the middle of the next M-cycle. Let b be the byte of that fetch (the next position / 2). b from 0 to 3: byte 0 becomes byte b. b from 4 to 15: bytes 0-3 become the group of four that b lies in. No other moment does it. CGB: never | PD, SG; dmg 10, cgb 10. Of all moments around it only this one gives the right result |
| 11.6 | D | TG tells the copy the other way round (bytes 0-3 over the later ones); the check sum of dmg 10 comes out only as in 11.5. Games that do this: DuckTales. The way around is NR30 = 0, then `$80`, then the trigger | SG, TG |
| 11.7 | S | After the boot program. CGB: `00 FF` eight times. DMG: random, but mostly the same on one machine, for example `84 40 43 AA 2D 78 92 3C 60 59 59 B0 34 B8 2E DA`. R-Type never fills it and plays what it finds | SG, TG |

## 12. Channel 4: noise

r = NR43 bits 2-0, s = bits 7-4. This chapter is a model made here from the tests named. It also explains
`channel_4_freq_change`, whose author calls the logic unclear. The chip need not be built like this, but the results are
right in all tests.

| No. | | Fact | Source |
|---|---|---|---|
| 12.1 | T | **The shift register** has 15 bits, here written so that a trigger clears it to 0. One shift: new = 1 if bits 0 and 1 are equal, else 0; everything goes right by one; new goes into bit 14, and with the 7-bit width into bit 6 too. Output: the volume if bit 0 is 1, else 0. (SG says it turned round: all 1 at trigger, exclusive or, output inverted. The same.) | SS channel_4_lfsr, _lfsr15, _lfsr_restart; PD |
| 12.2 | T | The width may change at any time. Nothing but the next shifts is different, and bits 7-14 go on being filled in 7-bit mode. A shift in the M-cycle of the write still has the old width | SS channel_4_lfsr_15_7, _lfsr_7_15 |
| 12.3 | C | 15 bits: repeats after 32767 shifts, 16383 of them give the volume. 7 bits: after 127, 63 with the volume. If bits 0-6 are all 1 when 7-bit mode is chosen, only 1 follows: constant output until a trigger or until 15-bit mode finds a 0. All fifteen 1 is stuck for good | computed from 12.1; PD |
| 12.4 | C | To check a program: 15 bits, from 0: after 1, 2, 7, 8, 15, 16, 31, 100, 1000 shifts `4000 6000 7F00 7F80 3FFF 5FFF 4FFF 5FE6 55E6`. 7 bits: `4040 6060 3F3F 5FDF 4FCF 67E7 30B0 34B4 3131` | computed |
| 12.5 | T | **The clock.** A divider makes counts; a counter N of 14 bits counts them; a shift happens when bit s of N goes from 0 to 1. A count comes every step if r = 0, every 2 r steps otherwise. So a shift comes every 2^(s+1) counts: every 8 x 2^s clocks for r = 0, 16 r x 2^s clocks for the others | SS channel_4_delay, _frequency_alignment, _equivalent_frequencies |
| 12.6 | D | s = 14 and 15: no shifts at all (N has no such bits) | SG, PD |
| 12.7 | T | For r not 0 the divider works on a fixed beat of 8 clocks that starts with power on and that no trigger moves: it can act only at **odd** steps after power on (the write to NR52 is step 0) | SS channel_4_frequency_alignment, _freq_change |
| 12.8 | T | **Trigger**: register and N become 0. With W the step of the write to NR44 (rounded up if odd, 1.6), the first count comes at: | the same; r = 5 to 7 by the formula |

| r | 0 | 1 | 2 | 3 | 4 | r from 2 on |
|---|---|---|---|---|---|---|
| W even (steps since power on) | W + 3 | W + 5 | W + 5 | W + 7 | W + 9 | W + 2 r + 1 |
| W odd | W + 3 | W + 4 | W + 6 | W + 8 | W + 10 | W + 2 r + 2 |

| No. | | Fact | Source |
|---|---|---|---|
| 12.9 | T | How that comes about: the divider is loaded with r at the first odd step from W + 1 on, goes down by 1 at each odd step after it, and at 0 makes a count and is loaded again. A count that would come at W + 3 is lost (that happens only with r = 1 and W even) | model; all 144 values of _frequency_alignment |
| 12.10 | C | First shift: first count + (2^s - 1) x (1 or 2 r) steps. First volume at the output: 14 shifts later with 15 bits, 6 with 7 bits. Measured first shifts, W even / odd: `$09` 5 / 4, `$18` 4 / 4, `$0A` 5 / 6, `$28` 6 / 6, `$0B` 7 / 8, `$1A` 9 / 10, `$0C` 9 / 10, `$29` 11 / 10, `$38` 10 / 10 | the same |
| 12.11 | T | **NR43 written while it plays**: N and the register go on. The new s picks another bit of N from the next count on. A bit that is 1 where the new one is 0 makes no shift. The new r is used when the divider is loaded next, and if it is loaded in the M-cycle of the write, at once. From r not 0 to 0: counts come at every step from the next one on. From 0 to r: the divider is loaded at the next odd step (the step of the write itself counts, and a count due in it still comes), so the first new count is 2 r steps after that | SS channel_4_freq_change, all 64 values |
| 12.12 | ? | If the bit picked before is 0 and the new one is 1: a shift at once? No test does it | O6 |
| 12.13 | T | **Trigger while the channel is on**, r = 0: one step later, or two, than 12.8; the test reads only every second step. The register is cleared in this case too | SS channel_4_lfsr_restart, _lfsr_restart_fast. Other r: O5 |
| 12.14 | T | Length, envelope and DAC are those of channels 1 and 2 | SS channel_4_volume_div |

## 13. DACs, channel on and off

| No. | | Fact | Source |
|---|---|---|---|
| 13.1 | T | DAC of channel 1, 2, 4: on if NRx2 bits 7-3 are not all 0. Channel 3: NR30 bit 7. It follows the register at once, and the envelope does not touch it | dmg 02 #13-#15; PD |
| 13.2 | T | DAC off switches the channel off at once. DAC on does not bring it back. A trigger with the DAC off does not switch the channel on (its effect on the length counter stays, 5.9) | dmg 02 #13-#15; 03 #11 |
| 13.3 | C | A channel goes off by: DAC off, length, sweep (9.2, 9.3, 9.7), power off. By nothing else | 2.3 |
| 13.4 | T | A channel that is off gives the digital value 0 | SS channel_3_stop_delay, channel_1_stop_div |
| 13.5 | D | DAC on: the values 0 to 15 become levels from one end to the other in equal parts, 7.5 is the middle. So a channel that is off with its DAC on is **not** silence but the end of the range: a constant level. DAC off: the middle | PD, SG |
| 13.6 | D | When a DAC goes off the level does not jump but slides to the middle; how fast is not the same every time, and differs between the models. No numbers | PD; O8 |
| 13.7 | ? | Which end is 0? SG: 0 is the lower, 15 the upper. PD: turned round. It cannot be heard. We take PD's, it is newer | O8 |

## 14. Mixing and the digital outputs

| No. | | Fact | Source |
|---|---|---|---|
| 14.1 | D | For each side: the sum of the DAC levels of the channels that NR51 lets through. A channel not let through adds the middle (0), not an end | PD, SG |
| 14.2 | D | NR50 multiplies each side by its volume + 1: 1 to 8. 0 is not silence. One channel at 2 with NR50 at 7 is about as loud as at 15 with NR50 at 0 | PD, SG |
| 14.3 | C | In whole numbers: side = (volume + 1) x sum of (15 - 2 d) over the channels let through whose DAC is on, d = digital value. From -480 to +480. NR50 and NR51 count from the M-cycle of the write | 13.5, 14.1, 14.2 |
| 14.4 | D | The four channels count alike: one DAC each, the same range. So channel 3 at level 1 is as loud as a tone at volume 15 with the same form. No document gives other weights, and nobody cited measured them | PD; O8 |
| 14.5 | D | VIN, the sound pin of the cartridge, is a fifth input with the bits 7 and 3 of NR50. No licensed game uses it; not connected it is the middle. Ranges: DMG 0.847 V = value 0, 3.710 V = 15; CGB 1.920 V to 2.740 V | SG, PD. Our core: nothing comes from VIN |
| 14.6 | T | PCM12: low half channel 1, high half channel 2. PCM34: low half channel 3, high half channel 4. They show the digital value (0 to 15) after envelope, duty and level, before NR50/51, DAC and filter | all of SS; PD |
| 14.7 | S | CPU CGB C and older: a read in the M-cycle in which the value of channel 1, 2 or 4 changes gives a wrong value, by a comment in the tests the old AND the new one. D and E do not have it, channel 3 never | SS README; channel_3_and_glitch |

## 15. The analogue side

| No. | | Fact | Source |
|---|---|---|---|
| 15.1 | D | Behind the mixer each side goes through a high-pass filter: a capacitor that charges up to the average. Per clock: out = in - cap, then cap = in - k x out. **k = 0.999958 for the DMG, 0.998943 for MGB and CGB** | SG, PD |
| 15.2 | C | As times: DMG 5.68 ms, -3 dB at 28 Hz. CGB 0.225 ms, -3 dB at **706 Hz**. For output at rate R take k^(4194304 / R): | computed from 15.1 |

| R | 32768 | 44100 | 48000 | 65536 |
|---|---|---|---|---|
| DMG | 0.994638 | 0.996013 | 0.996337 | 0.997316 |
| CGB | 0.873395 | 0.904310 | 0.911730 | 0.934556 |

| No. | | Fact | Source |
|---|---|---|---|
| 15.3 | D | While all four DACs are off the outputs are cut from the mixer: 0. The capacitor keeps its charge and is not moved | SG, PD |
| 15.4 | D | So a constant level is heard as a click that fades, when a DAC goes on or off, or NR50 or NR51 changes while a DAC is on. Real machines do that too | PD |
| 15.5 | D | **The parts, DMG-CPU-06**: each side goes from the CPU through 1 uF, then 510 ohm, then the volume wheel of 10 k to ground; its middle pin goes to the amplifier (IR3R40). Behind it 47 nF to ground, and 100 uF in the headphone jack. **MGB**: the same 1 uF, 510 ohm, 10 k, with another amplifier (IR3R53N, which the CGB has too) and 100 uF in the common return of the headphones. Each amplifier also has a pin with a capacitor to ground: 10 uF on the DMG (headphones only), 2.2 uF on the MGB (loudspeaker, too) | SCH; KS |
| 15.6 | C | 1 uF into 10.5 k alone is 15 Hz, and has no place for 706 Hz. The capacitors of the last sentence of 15.5 can make both numbers of 15.2: KS believes that they turn the amplifiers of the MGB and CGB into high-pass filters. 2.2 uF with 103 ohm inside the chip would be 706 Hz, 10 uF with 570 ohm 28 Hz. Nobody gives these resistors, and nobody measured 15.1 a second time | 15.2, 15.5; KS; O8 |
| 15.7 | D | By ear and by the circuit the direction of 15.1 is right. DMG: amplifiers with a fixed gain; much bass, nearly square waves. CGB: another kind of amplifier with a capacitor in its feedback; less bass, sharper edges, more hum and noise | KS, PSG |
| 15.8 | C | No document gives a low-pass filter. The 47 nF (15.5) are behind the amplifier. Everything above half the output rate must be averaged away by us | 15.5 |
| 15.9 | D | The loudspeaker gets the sum of both sides | PD, KS |

## 16. State when the game starts (PC = `$0100`)

16.1 (T; MO boot_hwio-dmgABCmgb, -C; PD). Registers as read: NR10 `$80`, NR11 `$BF`, NR12 `$F3`, NR13 `$FF`, NR14 `$BF`,
NR21 `$3F`, NR22 `$00`, NR23 `$FF`, NR24 `$BF`, NR30 `$7F`, NR31 `$FF`, NR32 `$9F`, NR33 `$FF`, NR34 `$BF`, NR41 `$FF`,
NR42 `$00`, NR43 `$00`, NR44 `$BF`, NR50 `$77`, NR51 `$F3`, NR52 `$F1`. The same on DMG, MGB, CGB. CGB: PCM12 and PCM34
read 0.

| No. | | Fact | Source |
|---|---|---|---|
| 16.2 | C | So the chip is on, and channel 1 is still on from the start sound: duty 2, start volume 15, down, period 3. Its volume has reached 0: that takes 15 x 3 / 64 = 0.7 s, and the boot program of the DMG waits 32 rounds of its scroll loop after the last note, each about two pictures. (CGB: PCM12 = 0 fits.) DMG: F = `$7C1`, NR10 was never written, so no sweep. Its DAC is on, those of the others are off: a constant level | 16.1, 6.2, 13.5; WB |
| 16.3 | C | **DMG: the next event is step 1, and it comes 5172 clocks after `$0100`.** The boot program clears the video memory first (8192 rounds of 28 clocks) and then writes NR52, 229,436 clocks after its start. That is 60 clocks after the 28th fall of bit 12, and the bit is 0: so the 29th fall is step 0. 65,536 clocks are 8 events; the counter is `$ABCC` at `$0100`, 3020 clocks after the 5th fall of a round, and the 29th is a 5th, too: step 0 was the last one. True if the counter starts together with the CPU, or up to 60 clocks behind it | WB; `machine.md` 1.5; 4.1, 4.4 |
| 16.4 | ? | CGB: the bit is 1 at `$0100` (counter `$1EA0`), and the next event comes 352 clocks later. Which step it is, and on both machines the duty position and the 1 MHz beat: not written down anywhere | `machine.md` 1.6; O9 |

## 17. Where the models differ

17.1. Together, for the two machines we make:

| | DMG | CGB-E |
|---|---|---|
| power off: length counters | kept; can be loaded while off (3.2, 3.3) | cleared, no writes |
| wave memory while channel 3 plays | only in the M-cycle of a fetch (11.3) | always, current byte (11.2) |
| trigger of channel 3 while it plays | can spoil bytes 0-3 (11.5) | harmless |
| NRx2 while it plays | 7.4, 7.5 | 7.2 |
| PCM12, PCM34 | none | 14.6 |
| sequencer bit | 12 | 12, or 13 in double speed |
| high-pass factor | 0.999958 | 0.998943 |
| start delays of channels 1, 2, 4 | cannot be measured by a program; taken from CGB (O3) | 8.4, 8.5, 12.8 |

| No. | | Fact | Source |
|---|---|---|---|
| 17.2 | T | CPU CGB B and older (boards CGB-02): in 5.5 it is enough that length was off before; on or off now does not matter. CGB B's channel 3 even needs two such writes. Prehistorik Man and Panel Action Bingo sound wrong there. C and later: as in chapter 5. **We do not do this** | SS channel_*_extra_length_clocking-cgb0B, channel_3_...-cgbB; SG, TG |
| 17.3 | S | CPU CGB D fails SS channel_1_sweep_restart_2 (9.11), nobody knows how it behaves instead. Everything else like E. **We take E** | SS README |
| 17.4 | S | CPU CGB C and older: 14.7, and another "zombie mode" (7.3) | SS README, SG |

## 18. For the fast version, and how the numbers were checked

### What can be computed in one go

| No. | | Fact | Source |
|---|---|---|---|
| 18.1 | C | The CPU can see only these things of the running chip: NR52 bits 0-3, wave memory while channel 3 is on, PCM12/34. So the chip may stay behind until one of them is read, a sound register or DIV is written, the speed is switched, or sound is due | 2.1-2.6 |
| 18.2 | C | All slow changes (length, sweep, envelope) happen at events, at known times: 8192 clocks apart as long as DIV is not written and the speed not switched. The only things between events are the delayed checks of the sweep (9.9). About 8.6 events a picture | 4.1 |
| 18.3 | C | NR52 alone needs no wave at all: a channel goes off at a length event (the n-th event of steps 0, 2, 4, 6 from now, n = counter), at a sweep check, or by a write | 13.3 |
| 18.4 | C | Channels 1, 2, 3: with t1 the time of the next move and P = 4 L (or 2 L) clocks, the moves up to time t are 0 if t < t1, else 1 + (t - t1) / P, rounded down. Position = old + moves, modulo 8 or 32. Time above a level: whole rounds x (1, 2, 4 or 6 parts of 8, or the sum of 32 samples) plus two partial ones, from a table of running sums | 8.1, 10.1 |
| 18.5 | C | Without a write of F, duty or level and without a sweep, nothing in 18.4 depends on the order of things. Volume changes only cut the time at events | |
| 18.6 | C | Channel 4: counts up to t as in 18.4 with P = 4 or 8 r clocks; shifts between counter values N1 and N2 = (N2 + 2^s) >> (s+1) minus (N1 + 2^s) >> (s+1), N not cut to 14 bits in between, and none for s > 13 | 12.5 |
| 18.7 | C | Many shifts at once, register x. 15 bits: **14 shifts**: n = the low 14 bits of NOT (x XOR (x >> 1)); new x = (x >> 14) OR (n << 1). The 14 outputs after the shifts are bits 1-14 of the old x. 7 bits: **6 shifts**: n = the low 6 bits of the same; bit 0 = old bit 6, bits 1-6 = n, bits 7 and 8 = old bits 13 and 14, bits 9-14 = n. Checked with 2000 random x against single shifts | 12.1 |
| 18.8 | C | A table of all 32767 outputs (4 KB) with running sums gives the noise of any stretch without shifting, if the place in the sequence is kept instead of x. Changing the width needs x itself. The fastest noise is 524,288 shifts a second, 8,780 a picture | 12.3, 12.5 |
| 18.9 | C | Trigger again and again, NR32, NR50, NR51 and NRx2 written many times a picture, and wave memory filled while it plays are how games play recorded sound: the fast version must keep the time of each such write | 8.6, 10.5, 14.3 |
| 18.10 | C | The level of 14.3 is constant between moves, so the filter can run at the output rate on averages over an output sample, with k of 15.2. The constant part (15 for each DAC that is on) may not be left out: it makes the clicks of 15.4. It may be added once per write instead of per sample | 15.1 |

### How the numbers were checked

A small test bench was written from this sheet: a processor that counts M-cycles and the chip with these rules, in the
order of 1.3. It ran the built test programs and compared every byte of their result tables.

- SameSuite `apu`: 63 of 70 pass as CGB-E. The other 7 are for other revisions: three `-cgb0B`, `channel_3_...-cgb0`,
  `-cgbB`, `freq_change_timing-A`, `-cgb0BC`. With the rules of 17.2 and 8.8 for older CPUs five of them pass;
  `channel_3_...-cgbB` (two writes) and `-cgb0BC` (14.7) stay open.
- `dmg_sound` and `cgb_sound`: all 12 and 12 pass, 09, 10 and 12 with their check sums.
- A second model of the chip was written by somebody else, who had only this sheet. It gives the same: 63 of 70, 12 and
  12. With 4.8 and 4.9 it also gives all values of AG's test; without 4.9, or with PD's 2050 M-cycles, it does not.
- Then single rules were changed to see whether a test notices: + or - 1 in each delay, the order of 1.3, the rules 4.4,
  5.5, 5.7, 6.5, 8.6, 8.7, 8.9, 9.3, 9.7, 9.10, 9.11, 10.4, 11.3, 11.5, 12.9, 12.11. All of these are noticed.
- Not noticed, so not proven by any test: 6.3, 6.4, 9.9 for other shifts than 7, 10.3, 12.12, 12.13 (one or two
  steps), what the timer of an envelope does when it is switched off and on again, and O7, O12, O13.

**A trap with the SameSuite programs.** The sources write `ld [rDIV], a`. The assembler of their time made the short
form of it (`ldh`, 3 M-cycles) by itself: rgbds did so up to 0.5, from 0.6 on only with a switch, and since 0.8 never
(its manual, rgbasm-old). The present one makes the long form (4). Built with it, six programs ask for wrong numbers:
`channel_1_stop_div`, `_sweep`, `_sweep_restart`, `_volume_div`, `channel_2_stop_div`, `_volume_div`. With every `ld
[rXX], a` changed to `ldh` all six pass, and no other result changes. Do not tune the core to the wrong ones.

## 19. Open

"Until then" is what our core does until somebody knows.

| No. | Question | Who notices | What is known, and where to look | Until then |
|---|---|---|---|---|
| O1 | DMG: NRx2 written while it plays, old period 0 or 7 (7.4) | music that changes volume without trigger | only old `$x8`, new `$x8` is sure: + 1. A program on a DMG cannot read the volume; somebody has to record the sound pins | the rule 7.3 for all cases |
| O2 | CGB-E: NRx2 written after the envelope has stopped at 0 or 15; does the enabling of 6.6 still work then, is the + 1 of 7.2 still made? And what does a timer do that is switched off and on again (`$09`, `$08`, `$09`)? DMG: is there an extra move as in 6.6? | the same | SG: in 7.3 a stopped envelope makes no + 1 but the + 2, if down. A PCM12 test on a CGB-E would answer the first two | 7.2 always; no moves after a stop; 6.5 as it stands, also on the DMG |
| O3 | DMG: start delays of channels 1, 2 and 4, and the sweep's 9.9-9.11 | nobody can hear it | channel 3's delay is the same on both (10.2, by dmg 09), which speaks for the others | as CGB-E |
| O4 | How long the overflow check takes for shifts 1 to 6 (9.9) | a program that looks at NR52 within 9 M-cycles | 8 and 9 steps for shift 7. Tests pass also if it is always 8 and 9. At most 9 for shift 1 (dmg 04 #2) | E + 1 + shift, W + 2 + shift |
| O5 | Retrigger of channel 4 while it is on: one or two steps later (12.13), and with r not 0? | nobody can hear it | test in double speed, or with r from 1 to 7 | one step: W becomes W + 1 in 12.8, 12.9 |
| O6 | NR43 from a bit that is 0 to one that is 1: a shift at once? (12.12) | noise effects that write NR43 often: a slightly other noise | the timer does so when TAC picks another bit (PD) | yes, one shift, with the new width |
| O7 | F of channel 3 written in the M-cycle of a fetch: old or new? (10.6) | nobody can hear it | channels 1 and 2 take the new one (8.8) | the new one, if the fetch is at the end of that M-cycle |
| O8 | The analogue side: the high-pass filter of the CGB (15.6), loudness of the channels to each other, how a DAC fades (13.6), polarity (13.7) | everybody, for the ear | 15.1 is one person's number. A change request for SameBoy (no. 790, "from hardware recordings") is said to have measured a DMG; it is full of an emulator's code, so somebody who does not work on our core should read it and write down the numbers. Or: record a console | the factors of 15.1; equal channels; DAC off jumps to the middle; 0 is the upper end. The factor is one constant per machine, to be set by ear: with 706 Hz a game loses its bass |
| O9 | State of the chip and of wave memory at `$0100` (16.3, 16.4, 11.7) | a game that never switches the chip off, by less than 1/256 s; R-Type | CGB: the moment at which its boot program switches the chip on gives the step, as in 16.3 | next step: DMG 1, CGB 0; duty position 0, length counters 64 and 256, channel 1 on with volume 0; wave memory as in 11.7 |
| O10 | The state of 4.9: do envelopes, the sweep and the extra clock of 5.5 come late, too? And where does the 1 MHz beat lie after a switch? (What the switch does to the events was asked here first; 4.8 answers it) | nobody can hear it | AG looks only at the length of channel 2. A test like it with PCM12 | the whole event is late; the beat simply goes on through the M-cycles of the switch |
| O11 | What Shantae needs of a "GBC sweep" (9.12) | Shantae, when she ducks | tried in sound.c: the game writes `$2E` and, 67 ms later, `$26` to NR10. By 9.7 that switches channel 1 off, and the sound stops there, as it must | chapter 9 for both |
| O12 | CGB: a write to wave memory while channel 3 plays: does the sample that is heard change, or only the memory? (11.2) | nobody can hear it | the author of SS asks the same in `channel_3_wave_ram_locked_write` | only the memory; the next fetch brings it |
| O13 | Channel 1 or 2 after it was off: what does it give between the trigger and the first move: 0, or the value it held when it went off? | nobody can hear it | after power on it is 0 (8.3). SS `_stop_restart` begins to read 8 NOPs too late | the value it held |
| O14 | Does a trigger with the DAC off still load envelope, sweep and timer? | nobody | the length counter: yes (5.9) | yes for the sweep's shadow and "down was used"; the channel stays off, so the rest cannot be seen |
| O15 | DMG: does DIV's bit in normal speed act in the same M-cycle as on the CGB? | nobody | DMG-B passes `div_write_trigger`, which looks no closer than some M-cycles | as CGB |
