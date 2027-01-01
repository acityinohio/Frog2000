# The sound part of the 2A03 (APU): fact sheet

What somebody needs to write the sound of the NES, in our own words, from descriptions of the hardware. No source of an
emulator was read for it. Sound chips in cartridges are not in here, nor the pads (`$4016`, reads of `$4017`) or the
sprite DMA (`$4014`). What the DMA of the sample channel does on the bus is in `facts/cpu.md`; here only when it is
asked for.

**Sources.** The short names are used below.

| Short | Document |
|---|---|
| APU, Pulse, Envelope, Triangle, Noise | nesdev.org/wiki: APU, APU_Pulse (with the sweep), APU_Envelope and so on |
| Length, Frame, DMC, Mixer, basics | the same: APU_Length_Counter, APU_Frame_Counter, APU_DMC, APU_Mixer, APU_basics |
| ref | nesdev.org/apu_ref.txt. Older than the pages of the wiki |
| cpu.md | our sheet `facts/cpu.md`; here its facts from the pages "DMA" and "CPU power up state" of the wiki |
| E | Martin Korth, "Everynes" (problemkaputt.de), the chapters about the APU. Older than the wiki in many places |

The wiki and ref were retrieved from 2026-12-29 to 2027-01-01 and are used here through notes that were made from them.
E names as its base Brad Taylor's "2A03 technical reference", first release, April 2004.

Where E and the wiki disagree, the wiki counts; section 18 has the list. Examples of programs and listings of period
tables on the page basics were skipped.

**Marks.** No mark: the named page says it of the chip. **[calc]**: calculated or concluded here from other facts.
**[from memory, to check]**: none of the sources above says it; the writer of this sheet remembers it from the
community's documents. It needs a look at a page or a test on a console before it counts as known. **[test]**: a test
program that people ran on consoles wants it so, and our core passes the program: blargg's `apu_test`,
`blargg_apu_2005.07.30` and `apu_reset` (nes-test-roms), or AccuracyCoin (AC). Where the calculation of this sheet was
another one, the test counts. **Q7** and so on: the question with that number in section 19, with what we do until
somebody knows.

**Words.**

| Word | Here |
|---|---|
| clock | one clock of the CPU, which is one access to the bus |
| APU clock | two clocks. The first is the GET clock, the second the PUT clock (names of the page Frame; 1.4) |
| quarter | the signal that clocks the envelopes and the linear counter, about 240 times in a second |
| half | the signal that clocks the length counters and the sweep units, about 120 times in a second |
| period | of a pulse or the triangle: the 11 bits in the two timer registers. Called t |
| level | what a channel gives to the mixer: 0-15, the sample channel 0-127 |

Numbers with `$` are hexadecimal. Bit 0 is the lowest.

## 1. Clocks and the parts that count

- 1.1. The APU is a part of the RP2A03 (NTSC) and of the RP2A07 (PAL). It has five channels: pulse 1, pulse 2, triangle,
  noise and DMC, which plays samples. (APU)
- 1.2. The clocks. (Pulse, Frame, ref; the other rows [calc])

| | NTSC | PAL |
|---|---|---|
| clock of the CPU | 1,789,773 Hz = 21.47727 MHz / 12 | 1,662,607 Hz |
| APU clocks in a second | 894,886.5 | 831,303.5 |
| clocks in one picture of the PPU | 29,780.5 | 33,247.5 |
| clocks in one line of the PPU | 113.667 (341 / 3) | 106.5625 (341 / 3.2) |

- 1.3. The timer of the triangle counts at every clock. The timers of both pulses, of the noise and of the DMC count
  once in each APU clock, that is at every second clock. The frame counter also counts APU clocks, but some of its
  signals come half an APU clock later (section 10). (APU, Frame) So the periods of noise and DMC, which the tables give
  in clocks, are all even. (APU; the tables agree)
- 1.4. GET and PUT. The page Frame marks each step of the frame counter with one of these words and does not explain
  them. The order of its steps does: 14914 GET, 14914 PUT, then 14915 GET. So within one number GET comes first, and
  **APU count n is clock 2n when it is GET and 2n + 1 when it is PUT** [calc]. They are the words of the DMA: its units
  read in GET clocks and write in PUT clocks, the two halves of an APU clock. (cpu.md, section 1) Which clock after
  power-on is the first GET clock is a matter of chance (cpu.md, section 2); what we take: Q1.
- 1.5. In which of the two clocks the timers of pulse, noise and DMC count is not said: Q2.
- 1.6. A divider has a reload value P and a counter. At each count: if the counter is 0, it is loaded with P and the
  divider gives out one signal; otherwise it goes down by 1. So it gives one signal in P + 1 counts. (APU)
- 1.7. Writing a new P does not change the counter: it is used at the next reload. Some dividers can be reloaded from
  outside; then they give no signal. (APU) So a new period of a pulse, the triangle, the noise or the DMC is heard only
  after the count that is under way has ended [calc].
- 1.8. In the chip the dividers of noise, DMC and frame counter are not down-counters but shift registers, which saves
  transistors. (APU) Their periods are the numbers of the tables; nothing else of it can be seen from outside [calc].
- 1.9. The parts run side by side. A write changes what one part holds, and the others go on. The change is seen the
  next time that the part does something. (APU, ref)
- 1.10. The interrupt line of the CPU looks at the level, not at the edge: it is active as long as one of the two flags
  of `$4015` is set (or a cartridge asks for it), and the CPU starts the interrupt again and again until the flags are
  cleared. (ref)

## 2. Registers

- 2.1. `$4000` - `$4003` are pulse 1, `$4004` - `$4007` pulse 2, `$4008` - `$400B` the triangle, `$400C` - `$400F` the
  noise, `$4010` - `$4013` the DMC. `$4014` (sprite DMA), `$4016` and the read of `$4017` (pads) are not parts of the
  APU. (APU, basics)
- 2.2. All bits. A dash is a bit without a use. (the page of each channel; APU; Frame)

| Address | 7 | 6 | 5 | 4 | 3 | 2 | 1 | 0 |
|---|---|---|---|---|---|---|---|---|
| `$4000`, `$4004` | duty | duty | halt / loop | constant | V | V | V | V |
| `$4001`, `$4005` | sweep on | P | P | P | negate | S | S | S |
| `$4002`, `$4006` | t7 | t6 | t5 | t4 | t3 | t2 | t1 | t0 |
| `$4003`, `$4007` | L4 | L3 | L2 | L1 | L0 | t10 | t9 | t8 |
| `$4008` | halt / control | R | R | R | R | R | R | R |
| `$4009` | - | - | - | - | - | - | - | - |
| `$400A` | t7 | t6 | t5 | t4 | t3 | t2 | t1 | t0 |
| `$400B` | L4 | L3 | L2 | L1 | L0 | t10 | t9 | t8 |
| `$400C` | - | - | halt / loop | constant | V | V | V | V |
| `$400D` | - | - | - | - | - | - | - | - |
| `$400E` | short | - | - | - | rate | rate | rate | rate |
| `$400F` | L4 | L3 | L2 | L1 | L0 | - | - | - |
| `$4010` | IRQ on | loop | - | - | rate | rate | rate | rate |
| `$4011` | - | D6 | D5 | D4 | D3 | D2 | D1 | D0 |
| `$4012` | A7 | A6 | A5 | A4 | A3 | A2 | A1 | A0 |
| `$4013` | N7 | N6 | N5 | N4 | N3 | N2 | N1 | N0 |
| `$4015` write | - | - | - | DMC | noise | triangle | pulse 2 | pulse 1 |
| `$4015` read | DMC IRQ | frame IRQ | open bus | DMC | noise | triangle | pulse 2 | pulse 1 |
| `$4017` write | mode | IRQ off | - | - | - | - | - | - |

- 2.3. Bit 5 of `$4000`, `$4004`, `$400C` is one bit with two jobs at the same time: it halts the length counter and
  lets the envelope loop. Bit 7 of `$4008` does the same kind of double duty: it halts the length counter and controls
  the reload of the linear counter. (Pulse, Length, Envelope, Triangle)
- 2.4. Only `$4015` can be read. The others are for writing, and a read of them gets no answer from the chip (ref; E,
  APU Control and Status Registers), so it gives the open bus [calc].
- 2.5. Writes to `$4009` and `$400D` do nothing. (Triangle, Noise, E)

## 3. Pulse channels: timer and sequencer

- 3.1. The way of the signal: timer, then sequencer, then three gates: length counter, sweep unit, sequencer. What
  passes is the volume of the envelope. (Pulse)
- 3.2. The timer is a divider with P = t, the 11 bits of `$4002` and `$4003`. It counts once in each APU clock, from t
  down to 0, and then begins at t again. When it goes from 0 to t it moves the sequencer by one step. (Pulse) So one
  step takes 2 (t + 1) clocks and the wave of eight steps 16 (t + 1) clocks.

      frequency = clock / (16 (t + 1))          t = clock / (16 x frequency) - 1

- 3.3. The waves, as they come out after the phase was reset (3.5). 1: the volume, 0: silence. (Pulse)

| Duty | Step 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | |
|---|---|---|---|---|---|---|---|---|---|
| 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 12.5 % |
| 1 | 0 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 25 % |
| 2 | 0 | 1 | 1 | 1 | 1 | 0 | 0 | 0 | 50 % |
| 3 | 1 | 0 | 0 | 1 | 1 | 1 | 1 | 1 | 75 %: duty 1 turned over |

- 3.4. Inside, the chip counts down: 0, 7, 6, 5, 4, 3, 2, 1, and looks into tables that are written the other way round:
  duty 0 is 0000 0001, duty 1 is 0000 0011, duty 2 is 0000 1111, duty 3 is 1111 1100 (places 0 to 7 from left to right).
  Read in that order they give the table of 3.3. (Pulse; compared [calc])
- 3.5. A write to `$4003` or `$4007` sets the sequencer to step 0. (Pulse, APU, E) The timer is not reloaded by it [from
  memory, to check; 1.7 says the same of dividers in general]. So the first step lasts as long as the count that is
  under way, and only the next ones have the new length [calc].
- 3.6. A write to `$4002` or `$4006`, a change of the duty, and a change of the period by the sweep unit do not touch
  the phase. (ref, basics; the sweep [calc]) A new duty is seen at once, at the step where the sequencer is [calc].
- 3.7. The channel gives the level 0 when one of these is true, and the volume of its envelope otherwise: (Pulse)

| Gate | Silent when |
|---|---|
| sequencer | the step is 0 in the table of 3.3 |
| length counter | it is 0 |
| sweep unit | the target period is above `$7FF` (4.5) |
| period | t is below 8 |

"The timer value is less than 8" means the period t, not the counter that runs down; E says it of the "current 11bit
wavelength value". [calc]

- 3.8. The gates only stop what goes out. Timer, sequencer, envelope, sweep unit and length counter go on behind them,
  as far as the page shows its parts. [calc] So a channel that was silent by t < 8 or by the sweep comes back at the
  place in the wave where it has got to.
- 3.9. The range that can be heard: 54.6 Hz to 12,429 Hz; PAL 50.7 Hz to 11,546 Hz. [calc; E gives the NTSC numbers]

## 4. Sweep units

Each pulse channel has one. It is made of a divider, a reload flag, and an adder that works all the time.

- 4.1. The adder. Change = t shifted right by S bits. Negate off: target = t + change. Negate on: target = t minus
  change, with the difference of 4.2. A target below 0 becomes 0. (Pulse)
- 4.2. **The two channels are not the same.** (Pulse, ref, E)

| | Negate on | With a change of 20 | Target |
|---|---|---|---|
| pulse 1 | adds the ones' complement | -21 | t - (t >> S) - 1 |
| pulse 2 | adds the two's complement | -20 | t - (t >> S) |

- 4.3. Examples. [calc]

| t | S | Negate | Target, pulse 1 | Target, pulse 2 |
|---|---|---|---|---|
| 1000 | 3 | off | 1125 | 1125 |
| 1000 | 3 | on | 874 | 875 |
| 100 | 7 | on | 99 | 100 |
| 9 | 1 | on | 4 | 5 |
| 1023 | 0 | off | 2046 | 2046 |
| 1024 | 0 | off | 2048: silent | 2048: silent |

- 4.4. The target belongs to what t, S and negate are now. The notes name two moments when it is worked out again: a
  write to the period, and a change by the sweep unit itself (Pulse). That a write to `$4001` or `$4005` also changes it
  at once: [from memory, to check], Q3.
- 4.5. Silent: **when the target is above `$7FF`, whether the unit is switched on or not, and also when S is 0.**
  (Pulse, E) The divider plays no part in it.
- 4.6. So with negate off the channel is silent above a certain period, even with `$4001` = `$00`: [calc]

| S | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| highest t that is heard | `$3FF` | `$555` | `$666` | `$71C` | `$787` | `$7C1` | `$7E0` | `$7F0` |

With negate on the target is never above t, and nothing is silenced. That is why programs write `$08` to switch the unit
off. (Pulse)

- 4.7. At each half signal, in this order: (Pulse)

| | If | Then |
|---|---|---|
| 1 | the divider is 0, the unit is on, S is not 0, and neither 4.5 nor t < 8 silences the channel | t = target |
| 2 | the divider is 0, or the reload flag is set | divider = P, reload flag = 0 |
| | otherwise | divider = divider - 1 |

- 4.8. So one change comes every P + 1 half signals. (Pulse, ref) With the numbers of section 10 that is
  120 Hz / (P + 1) in mode 0 and 96 Hz / (P + 1) in mode 1 (NTSC). [calc]
- 4.9. A write to `$4001` or `$4005` sets the reload flag. The divider itself is loaded at the next half signal, not at
  the write. (Pulse, ref) If the divider happens to be 0 at that signal, the period is changed at it, too, with the new
  values; if not, the first change comes P + 1 half signals after it. [calc]
- 4.10. The divider also counts while the unit is off. (Pulse: step 2 has no condition)
- 4.11. ref tells the order the other way round: count first, then reload if there was a write. The result is the same.
  [calc]
- 4.12. The new t goes into the same 11 bits that `$4002` and `$4003` write. (ref) So a later write to `$4002` alone
  keeps the upper three bits that the sweep made. [calc]
- 4.13. E adds a condition: the length counter must not be 0. No other source has it: 18.2, Q4.
- 4.14. Pulse 1 with S = 7 and negate on goes down by 1 at each change as long as t is below 128; pulse 2 stays. [calc]

## 5. Envelopes: pulse 1, pulse 2, noise

- 5.1. The parts: a start flag, a divider with P = V, and the decay level, 0-15. (Envelope)
- 5.2. At each quarter signal: (Envelope, ref)

| If | Then |
|---|---|
| the start flag is set | start flag = 0, decay level = 15, divider = V. Nothing else happens at this signal |
| it is not set, and the divider is above 0 | divider = divider - 1 |
| it is not set, and the divider is 0 | divider = V, and the decay level is clocked (5.3) |

- 5.3. Clocking the decay level: above 0 it goes down by 1. At 0 it becomes 15 if the loop bit is set, and stays 0 if
  not. (Envelope, ref)
- 5.4. The start flag is set by a write to `$4003`, `$4007` or `$400F`. (Envelope)
- 5.5. What goes out: V itself if the constant bit is set, otherwise the decay level. (Envelope)
- 5.6. The constant bit only chooses. The decay level goes on behind it. (Envelope, Pulse, E) So clearing the bit in the
  middle of a note shows the level that the envelope has reached by then. [calc]
- 5.7. V is both the constant volume and the reload value of the divider. (Envelope)
- 5.8. Times. The start comes at the first quarter signal after the write. From there each level lasts V + 1 quarter
  signals: 15 (V + 1) until 0, which is 62.5 ms for V = 0 and 1.0 s for V = 15 (NTSC, mode 0). One turn of a loop takes
  16 (V + 1). [calc]
- 5.9. Until the first quarter signal after the write the old volume is still heard, because the write only sets the
  flag. [calc]

## 6. Length counters: pulse 1, pulse 2, triangle, noise

- 6.1. The table. Index: bits 7-3 of `$4003`, `$4007`, `$400B`, `$400F`. (Length; E gives the same lengths, see 18.4)

| Index | +0 | +1 | +2 | +3 | +4 | +5 | +6 | +7 |
|---|---|---|---|---|---|---|---|---|
| `$00` | 10 | 254 | 20 | 2 | 40 | 4 | 80 | 6 |
| `$08` | 160 | 8 | 60 | 10 | 14 | 12 | 26 | 14 |
| `$10` | 12 | 16 | 24 | 18 | 48 | 20 | 96 | 22 |
| `$18` | 192 | 24 | 72 | 26 | 16 | 28 | 32 | 30 |

- 6.2. The same by the bits of the index. Lowest bit 1: the other four bits n give 2n, but n = 0 gives 254. Lowest bit
  0: lengths of notes, for a beat made of 10 (index below `$10`) or 12 (from `$10`). (Length; the formula [calc])
- 6.3. At each half signal: if the counter is not 0 and the halt bit is not set, it goes down by 1. (Length)
- 6.4. The channel is silent while the counter is 0, whether the halt bit is set or not. (Length, Pulse)
- 6.5. In the chip the stored number is one less, and the channel falls silent at the signal that finds 0. The table of
  6.1 has the number plus one, so that "0 means silent" is right. (Length) Seen from outside both are the same. [calc]
- 6.6. Loading. A write to the fourth register of the channel loads the counter from the table at once, **but only if
  the channel is switched on in `$4015`**. (Length) Everything else that the write does (12.1) happens also when it is
  off. [calc: the page puts the condition only on the length]
- 6.7. Switching off. A 0 in the channel's bit of `$4015` makes the counter 0 at once and keeps it there. The old value
  is lost. A 1 changes nothing in the counter: the channel stays silent until the fourth register is written. (Length,
  ref)
- 6.8. How long: a length of n ends at the n-th half signal after the write. That is between n - 1 and n half periods:
  for n = 2 on NTSC in mode 0 between 8.3 and 16.7 ms. [calc]
- 6.9. Halting freezes the counter; clearing the halt bit lets it go on from where it was. (Length, Pulse, E) Writes in
  the same clock as a half signal: 13.4.

## 7. Triangle

- 7.1. The way of the signal: timer, then a gate by the linear counter, then a gate by the length counter, then the
  sequencer of 32 steps. (Triangle)
- 7.2. The timer is a divider with P = t, the 11 bits of `$400A` and `$400B`, and it counts at **every** clock. One step
  takes t + 1 clocks, the wave 32 (t + 1). (Triangle)

      frequency = clock / (32 (t + 1))          t = clock / (32 x frequency) - 1

With the same t it is one octave below a pulse channel. (basics)

- 7.3. The 32 levels: 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12,
  13, 14, 15. So 0 and 15 come twice in a row. (Triangle, ref)
- 7.4. The timer moves the sequencer only while the linear counter **and** the length counter are not 0. (Triangle, ref)
  The timer itself goes on. [calc: the gates come behind it]
- 7.5. **When it stops, the level stays where it was.** It does not go to 0. (Triangle, ref, E) It goes on from there
  when both counters are above 0 again.
- 7.6. Nothing that a program does sets the phase back. (Triangle) For power-on and reset see 16.
- 7.7. There is no volume. The only thing that changes how loud it is, is the level of the DMC (14.7). (Triangle, Mixer)
- 7.8. No period is silenced. At t = 0 the wave has 55,930 Hz (NTSC). What is heard is the mean: ref puts the output
  between 7 and 8 for t = 0 and t = 1, Triangle near the half. (Triangle, ref) The mean of 7.3 is 7.5. [calc] Going
  there and back gives a click. (Triangle)

### Linear counter

- 7.9. It has a reload flag and the reload value R, bits 6-0 of `$4008`. A write to `$400B` sets the flag. (Triangle)
- 7.10. At each quarter signal, in this order: (Triangle, ref)

| | If | Then |
|---|---|---|
| 1 | the reload flag is set | counter = R |
| | otherwise, if the counter is not 0 | counter = counter - 1 |
| 2 | the control bit (bit 7 of `$4008`) is 0 | reload flag = 0 |

- 7.11. So while the control bit is 1 the flag stays set once it is set, and the counter is loaded anew at each quarter
  signal: the note has no end. (Triangle) If the flag was not set when the control bit was written, the counter goes on
  down to 0. [calc]
- 7.12. With the control bit 0 the note lasts from the first quarter signal after the write to `$400B` for R quarter
  signals: at most 127, which is 529 ms (NTSC, mode 0). R = 0 stops the sequencer at that first signal. [calc; the 127
  from Triangle]
- 7.13. Both counters run independently; the one that ends first stops the channel. Bit 7 of `$4008` halts the length
  counter; the linear counter has no halt of its own, only the reload. (Triangle, Length)
- 7.14. After a write to `$400B` the sequencer does not wait for the quarter signal if the linear counter is still above
  0 from before. If it is 0, the channel starts at the quarter signal. [calc]
- 7.15. Two ways in which games stop the channel. (Triangle) With `$80` in `$4008`: when the flag is set, the next
  quarter signal loads 0. Or by `$4015`, which makes the length counter 0 at once. In both cases 7.5 holds.

## 8. Noise

- 8.1. The way of the signal: timer, then shift register, then two gates: bit 0 of the shift register, length counter.
  What passes is the volume of the envelope. (Noise)
- 8.2. The timer clocks the shift register once in the number of clocks given here. (Noise; the NTSC column also ref,
  both also E as its second version)

| Rate | NTSC | PAL | Rate | NTSC | PAL |
|---|---|---|---|---|---|
| `$0` | 4 | 4 | `$8` | 202 | 188 |
| `$1` | 8 | 8 | `$9` | 254 | 236 |
| `$2` | 16 | 14 | `$A` | 380 | 354 |
| `$3` | 32 | 30 | `$B` | 508 | 472 |
| `$4` | 64 | 60 | `$C` | 762 | 708 |
| `$5` | 96 | 88 | `$D` | 1016 | 944 |
| `$6` | 128 | 118 | `$E` | 2034 | 1890 |
| `$7` | 160 | 148 | `$F` | 4068 | 3778 |

- 8.3. These are whole periods: nothing is added. In APU clocks they are half of it. [calc]
- 8.4. The shift register has 15 bits. At each of its clocks: (Noise, ref)

1. new bit = bit 0 XOR bit 1; if the short bit of `$400E` is set, bit 0 XOR bit 6;
2. all bits move one place down: bit 1 to bit 0, and so on;
3. the new bit goes into bit 14.

- 8.5. The level is 0 when bit 0 is **1** or the length counter is 0, otherwise the volume of the envelope. (Noise)
- 8.6. Length of the pattern: 32,767 steps; with the short bit 93 or 31 steps, which depends on what was in the register
  when the bit was set. (Noise) Counted here: of the 32,767 states 31 lie on the short ring of 31 steps (`$0737` is one
  of them), the others on 352 rings of 93. From the state 1 it is a ring of 93. [calc]
- 8.7. Writing `$400E` changes the rate and the kind of pattern and leaves the register as it is. [calc: no page names a
  write that changes the register; E is not sure] No write can set it back.
- 8.8. The first states from 1, for checking: [calc]

| | |
|---|---|
| short bit 0 | 0001 4000 2000 1000 0800 0400 0200 0100 0080 0040 0020 0010 0008 0004 0002 4001 6000 3000 1800 0C00 |
| short bit 1 | 0001 4000 2000 1000 0800 0400 0200 0100 0080 0040 4020 2010 1008 0804 0402 0201 4100 2080 1040 4820 |

- 8.9. With the short bit the pattern has a pitch: clock / (period x 93). NTSC: rate 0 gives 4811 Hz, rate `$F` 4.7 Hz.
  (Noise) On the ring of 31 steps it is three times as high. [calc]
- 8.10. The first 2A03 chips had no short bit: they always used bits 0 and 1. They also had a shorter period for rate
  `$F`: the page gives 2046. They were in the first Famicoms, which were called back, and in Vs. System and other arcade
  boards. (Noise) Not for us; what the unit of the 2046 is: Q5.
- 8.11. E describes the register as a mirror: output at bit 14, moving up, XOR of bits 14 and 13 or 14 and 8. Turned
  round it is the same as 8.4; tried for all 32,768 states. [calc] Only the start is another one: 18.9.

## 9. DMC

### 9a. Registers

- 9.1. `$4010`: bit 7 lets the end of a sample set the interrupt flag, bit 6 is the loop, bits 3-0 the rate. (DMC)
- 9.2. A write to `$4010` with bit 7 = 0 clears the interrupt flag of the DMC at once. (DMC, ref) A write with bit 7 = 1
  after the end of a sample does not set it: it is set only in step 5 of 9.16. [calc]
- 9.3. The rates: clocks for one bit of the sample. (DMC; the NTSC column also ref, both also E)

| Rate | NTSC | PAL | Rate | NTSC | PAL |
|---|---|---|---|---|---|
| `$0` | 428 | 398 | `$8` | 190 | 176 |
| `$1` | 380 | 354 | `$9` | 160 | 148 |
| `$2` | 340 | 316 | `$A` | 142 | 132 |
| `$3` | 320 | 298 | `$B` | 128 | 118 |
| `$4` | 286 | 276 | `$C` | 106 | 98 |
| `$5` | 254 | 236 | `$D` | 84 | 78 |
| `$6` | 226 | 210 | `$E` | 72 | 66 |
| `$7` | 214 | 198 | `$F` | 54 | 50 |

These are whole periods. (DMC) One byte takes eight times as long. Bits in a second: clock / period, from 4181.7 to
33,143.9 on NTSC.

- 9.4. The page thinks that the PAL values of rate `$4` and `$C` are off in pitch, compared with the others. No page
  gives other values, so the table stands.
- 9.5. `$4011` sets the level of the channel, 0-127, at once. It works whether a sample plays or not and whether the
  channel is on or not. (DMC, APU) Programs play sound with it alone.
- 9.6. `$4012`: start address `$C000` + 64 A, so `$C000` - `$FFC0`. `$4013`: length 16 N + 1 bytes, so 1 - 4081. (DMC,
  ref) Both are only looked at when a sample starts or starts again. (DMC) A write while one plays counts for the next
  start or the next turn of a loop. [calc]

### 9b. Output unit

- 9.7. It has an 8-bit shift register, a counter of bits (8 to 0), a silence flag and the level, 7 bits. It always runs,
  whether a sample plays or not. (DMC, ref)
- 9.8. At each signal of the timer, in this order, all in the same clock: (DMC, ref)

| | If | Then |
|---|---|---|
| 1 | silence flag 0, bit 0 of the shift register 1, level below 126 | level = level + 2 |
| | silence flag 0, bit 0 of the shift register 0, level above 1 | level = level - 2 |
| 2 | always | the shift register moves one place down |
| 3 | always | counter of bits - 1 |
| 4 | the counter is 0 now | counter = 8, and 9.9 |

- 9.9. A new round of eight bits: (DMC, ref)

| Sample buffer | Silence flag | Besides |
|---|---|---|
| full | 0 | the byte goes into the shift register. The buffer is empty now and asks for the next byte (9.13) |
| empty | 1 | the level stays as it is for eight signals of the timer |

- 9.10. The lowest bit of a byte comes first. (DMC, E)
- 9.11. The level does not go round at its ends: 126 and 127 stay with a 1, 0 and 1 stay with a 0. Bit 0 of the level is
  changed only by `$4011`. [calc from 9.8] E says the same in other words: a counter of six bits that goes by 1, and one
  bit below it.
- 9.12. The timer and the counter of bits are not started anew by anything that a program writes. [calc: no page names
  such a write] So a sample that is switched on is heard when the round under way has ended: after 0 to 8 signals of the
  timer. (DMC)

### 9c. Memory reader

- 9.13. It has an address, a number of bytes that are still to come, and a sample buffer for one byte. It asks for a
  byte whenever the buffer is empty **and** the number is not 0. (DMC, ref) There are three cases. The start: `$4015` is
  written with bit 4 = 1, the number was 0, the buffer is empty. The next byte: step 4 of 9.8 has emptied the buffer.
  The loop: a sample began anew (9.16), so the number is not 0, and its first byte follows the last one like any other.
- 9.14. The start: address and number are loaded from `$4012` and `$4013`. (DMC) If the buffer still holds the last byte
  of the sample before, the first byte is fetched only when the output unit has taken that one. [calc]
- 9.15. The CPU is stopped while a byte is read. For how long: DMC says 1 to 4 clocks, ref says 4, E says 2. The rule,
  from the page DMA: (cpu.md, section 12)

| | Start (after `$4015`) | Next byte |
|---|---|---|
| first try to stop it | a GET clock, the 3rd or 4th after the write | the PUT clock after the buffer became empty |
| then | 1 clock for nothing, then the read, a GET clock | 2 clocks for nothing, then the read, a GET clock |
| altogether | 3 clocks | 4 clocks |

So a start is tried at W + 3 if the write to `$4015` was in a PUT clock, and at W + 4 if it was in a GET clock. A clock
in which the CPU writes cannot be stopped: the stop waits for the next read, and 3 and 4 can change places by it. During
a sprite DMA a byte costs 1 to 3 clocks, mostly 2. A start or a stop at the wrong moment gives a DMA of one clock. All
of this clock by clock: cpu.md, sections 12 and 13. When a byte is asked for, seen from the timer: Q2.

- 9.16. After the byte was read, in this order: (DMC, ref)

| | |
|---|---|
| 1 | the byte goes into the buffer |
| 2 | address + 1; after `$FFFF` comes `$8000`, not `$C000` |
| 3 | number - 1 |
| 4 | if it is 0 now and the loop bit is 1: address and number are loaded anew from `$4012` and `$4013` |
| 5 | if it is 0 now and the loop bit is 0 and bit 7 of `$4010` is 1: the interrupt flag is set |

- 9.17. With the loop bit set there is never an interrupt. (DMC, E)
- 9.18. So the interrupt comes when the last byte is **read**, not when it was heard. (DMC) At that moment the buffer is
  full, and the shift register may still be busy with the byte before: 8 to 16 signals of the timer are still to come.
  [calc]
- 9.19. For a sample of one byte: if the buffer is empty when it is started, the byte is read at once and the interrupt
  comes with it, a few clocks after the write to `$4015`. If the buffer is full, it comes when the output unit takes the
  old byte. (DMC; the second half [calc]) Programs that use the channel as a clock for the picture start it several
  times in a row for this reason. (DMC)

### 9d. Switching on and off

- 9.20. `$4015` with bit 4 = 0: the number becomes 0. What is in the buffer and in the shift register is still played;
  then there is silence, and the level stays. (DMC, APU)
- 9.21. `$4015` with bit 4 = 1: if the number is 0, the sample starts. If it is not 0, nothing happens: a sample that
  plays is not started again. (DMC, ref)
- 9.22. Every write to `$4015` clears the interrupt flag of the DMC, whatever is written. (DMC, E)
- 9.23. The flag is cleared by a write to `$4015`, by a write to `$4010` with bit 7 = 0 and by nothing else that a
  program can do. Reading `$4015` does not clear it. (DMC, ref, E) The notes speak of three ways and list these two. The
  third is probably the reset, which E names. [calc]
- 9.24. Bit 4 of `$4015` reads 1 while the number is not 0. (DMC) So it reads 0 from the moment when the last byte was
  read, while its bits are still to be heard. With the loop it always reads 1. [calc]

### 9e. Times

- 9.25. A sample of N bytes takes 8 N x period clocks for its bits. In lines of the PPU, divided by 113.667 or 106.5625.
  The page has a table of it for samples of 1, 17, 33 and 49 bytes; each of its numbers is this formula, rounded up.
  [calc, all of them compared] For example, one byte takes 3424 clocks or 30.1 lines at rate `$0` and 432 clocks or 3.8
  lines at rate `$F` (NTSC); PAL 3184 (29.9) and 400 (3.75).
- 9.26. Two reads of a playing sample are 8 x period clocks apart, at least 432 (NTSC) or 400 (PAL), give or take the
  few clocks by which the CPU can put off the stop. The time in which the output unit takes the buffer does not move.
  [calc]

### 9f. What the reads do to others

- 9.27. On the 2A03 a stop that falls on a read of the CPU lets that read happen more than once. Registers that change
  when they are read then lose something: `$2002`, `$2007`, `$4016`, `$4017`, and such registers in cartridges. Writes
  are not hurt. (DMC, E) The details: cpu.md, section 14.
- 9.28. The 2A07 (PAL) does not have this fault. DMC says that it stops the CPU only in the first clock of an
  instruction, where it reads from the program; the page DMA says that it is not understood how (cpu.md, 14.8). Q6.

## 10. Frame counter

- 10.1. `$4017`, bit 7: mode 0 (four steps) or mode 1 (five steps). Bit 6 = 1: no interrupt. (Frame) The modes are not
  NTSC and PAL, although E names them so: both chips have both. [calc from the tables of Frame]
- 10.2. The steps, in APU counts from the moment when the counter was 0. (Frame) Q: quarter signal, H: half signal, F:
  the frame interrupt flag is set, if bit 6 is 0.

| Mode 0 | NTSC | PAL | | Mode 1 | NTSC | PAL | |
|---|---|---|---|---|---|---|---|
| 1 | 3728 PUT | 4156 PUT | Q | 1 | 3728 PUT | 4156 PUT | Q |
| 2 | 7456 PUT | 8313 PUT | Q H | 2 | 7456 PUT | 8313 PUT | Q H |
| 3 | 11185 PUT | 12469 PUT | Q | 3 | 11185 PUT | 12469 PUT | Q |
| 4 | 14914 GET | 16626 GET | F | 4 | 14914 PUT | 16626 PUT | nothing |
| 4b | 14914 PUT | 16626 PUT | Q H F | 5 | 18640 PUT | 20782 PUT | Q H |
| 4c | 14915 GET | 16627 GET | F, and this is count 0 | end | 18641 GET | 20783 GET | this is count 0 |

- 10.3. **The same in clocks.** Z is the clock in which the counter is 0. [calc, with 1.4]

| Mode 0 | NTSC | PAL | | Mode 1 | NTSC | PAL | |
|---|---|---|---|---|---|---|---|
| 1 | Z + 7457 | Z + 8313 | Q | 1 | Z + 7457 | Z + 8313 | Q |
| 2 | Z + 14913 | Z + 16627 | Q H | 2 | Z + 14913 | Z + 16627 | Q H |
| 3 | Z + 22371 | Z + 24939 | Q | 3 | Z + 22371 | Z + 24939 | Q |
| 4 | Z + 29828 | Z + 33252 | F | 4 | Z + 29829 | Z + 33253 | nothing |
| 4b | Z + 29829 | Z + 33253 | Q H F | 5 | Z + 37281 | Z + 41565 | Q H |
| 4c | Z + 29830 | Z + 33254 | F; the new Z | end | Z + 37282 | Z + 41566 | the new Z |

- 10.4. So one turn takes 29,830 clocks in mode 0 and 37,282 in mode 1 (NTSC); 33,254 and 41,566 on PAL. (the first and
  the third number also Frame; the others [calc])
- 10.5. The distances from one signal to the next. [calc]

| | Quarter signals | Half signals |
|---|---|---|
| NTSC, mode 0 | 7456, 7458, 7458, 7458 | 14916, 14914 |
| NTSC, mode 1 | 7456, 7458, 14910, 7458 | 22368, 14914 |
| PAL, mode 0 | 8314, 8312, 8314, 8314 | 16626, 16628 |
| PAL, mode 1 | 8314, 8312, 16626, 8314 | 24938, 16628 |

Each list begins behind step 1 (quarter) or step 2 (half) and goes round.

- 10.6. In a second, on the average. NTSC, mode 0: 240.0 quarter signals, 120.0 half signals, 60.0 interrupts; mode 1:
  192.0, 96.0, none. PAL, mode 0: 200.0, 100.0, 50.0; mode 1: 160.0, 80.0, none. (Frame, ref; calculated again)
- 10.7. ref derives 240 Hz from the master clock / 89,490, and E from the edges of the CPU clock / 14,915. Both are
  7457.5 clocks, and four times that is the 29,830 of 10.4. [calc] The single steps are where 10.3 says, not at equal
  distances.
- 10.8. The counter is not tied to the picture: one turn of mode 0 is 49.5 clocks longer than a picture (NTSC; 0.17 %),
  on PAL 6.5 clocks. (Frame; the clocks [calc])

### After a write to $4017

- 10.9. The write does not work at once: the counter becomes 0 three or four clocks after the clock of the write. Three
  if the write falls "during an APU cycle", four if it falls "between" two. (Frame)
- 10.10. Which is which: count 0 is a GET clock (10.2), and no program can move the grid of GET and PUT clocks. So **a
  write in a GET clock makes Z 4 clocks later, a write in a PUT clock 3 clocks later**. In other words: both clocks of
  one APU clock lead to the same Z, the beginning of the second APU clock after it. [calc]
- 10.11. **From the write, in clocks.** W is the clock in which the CPU writes `$4017`. [calc] The first number is for a
  W that is a GET clock, the second for a PUT clock. All but the first row come again after one turn (10.4).

| Event | NTSC, W GET / W PUT | PAL, W GET / W PUT |
|---|---|---|
| mode 1 only: Q H besides (10.12) | W + 4 / W + 3 | W + 4 / W + 3 |
| both modes: Q | W + 7461 / W + 7460 | W + 8317 / W + 8316 |
| both modes: Q H | W + 14917 / W + 14916 | W + 16631 / W + 16630 |
| both modes: Q | W + 22375 / W + 22374 | W + 24943 / W + 24942 |
| mode 0: F | W + 29832 / W + 29831 | W + 33256 / W + 33255 |
| mode 0: Q H F | W + 29833 / W + 29832 | W + 33257 / W + 33256 |
| mode 0: F, and count 0 | W + 29834 / W + 29833 | W + 33258 / W + 33257 |
| mode 1: Q H | W + 37285 / W + 37284 | W + 41569 / W + 41568 |
| mode 1: count 0 | W + 37286 / W + 37285 | W + 41570 / W + 41569 |

A test by blargg names 29,831 clocks from the write to the first of three clocks with the flag [from memory, to check].
That is the first row with F, for a PUT clock.

- 10.12. A write with bit 7 = 1 gives one quarter and one half signal besides. (Frame, ref) The pages say "immediately",
  and that the effects of a write come after 3 or 4 clocks. Here both come at Z: Q7. With bit 7 = 0 there is no extra
  signal: the first one is the quarter at Z + 7457. (Frame; E: "starting with a skipped step")
- 10.13. In mode 0 the flag is not set at the Z that a write makes: F at count 0 belongs to the end of a turn. [calc]
  Q8.
- 10.14. Between W and Z the old turn goes on, in the old mode, and its signals in these clocks still happen. [calc: the
  counter is set back only at Z] So a quarter and half signal of the old turn can come at Z - 1, and those of a write
  with bit 7 = 1 at Z: two length steps in two clocks. Q8.
- 10.15. Bits 5-0 of `$4017` have no effect. (Frame)
- 10.16. Games write `$C0` or `$80` once in each picture, in the vertical blank: then mode 1 never comes to its end, and
  the signals stay at the same places of the picture. (Frame)

### The frame interrupt flag

- 10.17. It is set at the three clocks F of mode 0, if bit 6 of `$4017` is 0. In mode 1 it is never set. (Frame, ref)
  With bit 6 = 1 `$4015` shows it all the same in the first two of the three clocks, but it goes off by itself at the
  third, and the interrupt line never sees it. [test: AC, "Frame Counter IRQ" I to M]
- 10.18. It is cleared by reading `$4015`, and by writing `$4017` with bit 6 = 1. (Frame, APU) A write with bit 6 = 0
  leaves it as it is, also when it changes to mode 1. [calc: the page names only the write with bit 6 = 1] A read clears
  it only in the next GET clock behind the read: a second read one clock later can still give 1. [test: AC, "Frame
  Counter IRQ" 6 and 7]
- 10.19. When it is set in the same clock in which `$4015` is read, the read gives 1 and the flag is **not** cleared.
  (APU) ref says that an interrupt may be lost there and calls it unreliable. The wiki counts: 18.12. But this is so
  only in the first two of the three clocks: 10.20.
- 10.20. So for reads around the end of a turn in mode 0, NTSC: [test: apu_test 6, AC "Frame Counter IRQ" H; on PAL add
  3424, calc]

| `$4015` is read at | Bit 6 reads | The flag afterwards |
|---|---|---|
| Z + 29827, flag 0 before | 0 | 0, and 1 from the next clock on |
| Z + 29828, Z + 29829 | 1 | 1 |
| Z + 29830 and later | 1 | 0 |

- 10.21. The interrupt line is active from the first F on, until the flag is cleared. When the CPU takes the interrupt
  is in cpu.md.

## 11. $4015

- 11.1. Write: (APU, Length, DMC)

| Bit | 0 | 1 |
|---|---|---|
| 0, 1, 2, 3 | the length counter of pulse 1, pulse 2, triangle, noise becomes 0 and stays 0 | it can be loaded again |
| 4 | no more bytes are read (9.20) | the sample starts, if none plays (9.21) |
| 7-5 | no use is known | |

Every write clears the DMC interrupt flag. It does not touch the frame interrupt flag. (DMC; the second [calc])

- 11.2. Read: (APU, Length, DMC)

| Bit | 1 means |
|---|---|
| 0, 1, 2, 3 | the length counter is not 0. For the triangle the linear counter does not matter |
| 4 | the number of bytes to come is not 0 |
| 5 | nothing: open bus |
| 6 | frame interrupt flag. The read clears it, after it was read |
| 7 | DMC interrupt flag. The read does not clear it |

- 11.3. Bits 0-3 show the counter, not the bit that was written: after writing `$0F` they read 0 until the fourth
  registers are written. [calc from 6.7] They read 1 also when the counter is halted. [calc from 6.3]
- 11.4. Bit 5 is what was last on the data bus. For `LDA $4015` that is the last byte of the instruction, `$40`: bit 5
  reads 0. [calc] The value of the read stays inside the chip (cpu.md, section 15), so it does not become the new open
  bus [calc]: Q10.

## 12. What a write sets going, and when

- 12.1. The whole list. "At once": the value holds from the clock of the write on. (the facts in the last column)

| Write | At once | Later | Facts |
|---|---|---|---|
| `$4000`, `$4004` | duty, halt / loop, constant, V as volume | V in the divider: its next reload | 3.6, 5.5, 6.9 |
| `$4001`, `$4005` | P, S, negate, on; target and silence (Q3); reload flag | divider: next half | 4.4, 4.9 |
| `$4002`, `$4006` | lower bits of t; target; silence | timer: its next reload | 1.7, 3.7, 4.4 |
| `$4003`, `$4007` | upper bits of t; target; silence; step 0 | timer: its next reload | 1.7, 3.5, 4.4 |
| `$4003`, `$4007`, `$400F` | length, if the channel is on; start flag | envelope: next quarter | 5.4, 6.6 |
| `$4008` | halt / control bit, R | counter: next quarter, if the flag is set | 7.9, 7.10 |
| `$400A` | lower bits of t | timer: its next reload | 1.7 |
| `$400B` | upper bits of t; length, if on; reload flag | timer: next reload. Counter: next quarter | 6.6, 7.9 |
| `$400C` | halt / loop, constant, V as volume | V in the divider: its next reload | 5.5, 6.9 |
| `$400E` | short bit, for the next clock of the shift register | period: next reload of the timer | 8.4, 8.7 |
| `$4010` | loop bit, bit 7; if that is 0, DMC flag = 0 | period: next reload of the timer | 9.2 |
| `$4011` | the level | | 9.5 |
| `$4012`, `$4013` | | next start, or next turn of the loop | 9.6 |
| `$4015`, bits 0-3 | a 0: length = 0. A 1: nothing | a 1: lengths can be loaded | 6.7 |
| `$4015`, bit 4 | DMC flag = 0; number = 0, or the start | first byte: 9.15. Its sound: 9.12 | 9.20 - 9.22 |
| `$4017` | bit 6 = 1: frame flag = 0 (Q9) | count 0, mode, extra signals: 3 or 4 clocks later | 10.9 - 10.18 |

- 12.2. What no write changes: the count under way in any timer; the phase of the triangle; the decay levels; the shift
  register of the noise; of the DMC the shift register, the counter of bits and a byte that is in the buffer. The phase
  of a pulse is changed only by its fourth register, the linear counter only at quarter signals. [calc: no page names
  such a write]

## 13. Several things in the same clock

- 13.1. The quarter signal and the half signal come in the same clock at steps 2, 4b and 5. The order does not matter:
  the quarter changes envelopes and the linear counter, the half changes length counters and sweep units, and none of
  them looks at the other. [calc]
- 13.2. The four length counters, and the two sweep units, do not look at each other either. [calc]
- 13.3. Inside one sweep unit: change of the period first, then the divider (4.7). Inside one envelope: 5.2. Inside the
  linear counter: reload or count first, then the flag (7.10). Inside the DMC: 9.8 and 9.16. (the named pages)
- 13.4. A write in the clock of a signal. The pages are silent about most of it. "Memory" is **[from memory, to
  check]**; it comes from the descriptions of blargg's test programs.

| In the same clock | What counts | How sure |
|---|---|---|
| half; write to a halt bit (2.3) | the **old** bit decides about this signal | test, Q11 |
| half; write to the fourth register, counter not 0 | the counter goes down, the new length is **lost** | test, Q11 |
| half; write to the fourth register, counter 0 | the new length is loaded, and not counted down | test, Q11 |
| half; `$4015` switches the channel off | the counter is 0 | [calc]: in either order |
| half; write to `$4001`, `$4002`, `$4003` | nobody says | Q12 |
| quarter; write to `$4000`, `$4003`, `$4008`, `$400B` and so on | nobody says | Q12 |
| count of a timer; write to its period | nobody says | Q12 |
| timer of the DMC starts anew; write to `$4010` | the **new** period counts | AC, "DMC Reload Timing" |
| the first two F; read of `$4015` | reads 1, the flag stays (10.19, 10.20) | APU, test |
| F; write to `$4017` with bit 6 = 1 | nobody says | Q9 |
| Z after a write; F of the old turn | nobody says | Q8 |
| timer of the DMC; write to `$4011` | the write may have no effect, sometimes | ref, "unreliable"; Q13 |
| last byte is read; write to `$4010` or `$4015` | cannot be: the CPU stands still | [calc] |
| a byte comes; the output unit takes one (9.9) | it is too late: silence, and it waits | AC, "Implicit DMA Abort" 4 |
| a byte is asked for; `$4015` with bit 4 = 0 | a DMA of one clock, no byte | cpu.md, section 12 |

- 13.5. Two writes in neighbouring clocks, as an instruction of the kind `INC $4017` makes: each write works by itself.
  Both lead to the same Z if the first falls in a GET clock, otherwise to two that are 2 clocks apart. [calc] Whether
  mode 1 then gives its signals twice: Q8.

## 14. Mixer

- 14.1. Two converters, two pins. Pin 1: pulse 1 and pulse 2. Pin 2: triangle, noise and DMC. Outside the chip both are
  added. (APU, E) The converters are not linear, and the channels of one pin change each other. (APU, Mixer) Pulse and
  the other group do not. [calc from 14.2]
- 14.2. The levels p1, p2, tr, no are 0-15, dm is 0-127. (Mixer, ref)

      pulse  = 95.88 / (8128 / (p1 + p2) + 100)                              (0 if p1 + p2 = 0)
      others = 159.79 / (1 / (tr / 8227 + no / 12241 + dm / 22638) + 100)    (0 if all three are 0)
      out    = pulse + others                                                (from 0.0 to 1.0)

- 14.3. The pulse pin for each sum. [calc from 14.2]

| p1 + p2 | +0 | +1 | +2 | +3 | +4 | +5 | +6 | +7 |
|---|---|---|---|---|---|---|---|---|
| 0 | 0 | 0.01165 | 0.02303 | 0.03413 | 0.04497 | 0.05556 | 0.06591 | 0.07603 |
| 8 | 0.08591 | 0.09558 | 0.10504 | 0.11429 | 0.12334 | 0.13221 | 0.14088 | 0.14938 |
| 16 | 0.15770 | 0.16585 | 0.17384 | 0.18166 | 0.18934 | 0.19686 | 0.20424 | 0.21147 |
| 24 | 0.21857 | 0.22554 | 0.23237 | 0.23908 | 0.24567 | 0.25213 | 0.25848 | |

- 14.4. The other pin with one channel alone. [calc from 14.2]

| Level | Triangle | Noise | Level | Triangle | Noise | DMC level | DMC |
|---|---|---|---|---|---|---|---|
| 0 | 0 | 0 | 8 | 0.14161 | 0.09802 | 1 | 0.00703 |
| 1 | 0.01919 | 0.01295 | 9 | 0.15757 | 0.10944 | 2 | 0.01399 |
| 2 | 0.03792 | 0.02569 | 10 | 0.17318 | 0.12068 | 8 | 0.05454 |
| 3 | 0.05622 | 0.03822 | 11 | 0.18845 | 0.13175 | 16 | 0.10548 |
| 4 | 0.07409 | 0.05056 | 12 | 0.20340 | 0.14266 | 32 | 0.19790 |
| 5 | 0.09155 | 0.06271 | 13 | 0.21804 | 0.15341 | 64 | 0.35218 |
| 6 | 0.10861 | 0.07466 | 14 | 0.23237 | 0.16400 | 96 | 0.47583 |
| 7 | 0.12530 | 0.08643 | 15 | 0.24641 | 0.17443 | 127 | 0.57426 |

All three at their highest: 0.74152. With both pulses at 15: 1.00000.

- 14.5. A version with two tables. (Mixer, ref)

      pulse  = 95.52 / (8128 / n + 100),     n = p1 + p2, 0 to 30              (0 if n = 0)
      others = 163.67 / (24329 / n + 100),   n = 3 tr + 2 no + dm, 0 to 202    (0 if n = 0)

The first is 14.2 times 0.9962. The second is near to it: the pages say within 4 %. Tried for all 32,768 cases: at most
0.0130 off in size, and up to 4.7 % in proportion, the worst at dm = 1 alone. [calc]

- 14.6. A straight version: pulse = 0.00752 (p1 + p2); others = 0.00851 tr + 0.00494 no + 0.00335 dm. Less exact,
  samples are a little too loud in it, its highest value is 0.853. (Mixer, ref; the 0.853 [calc]) It does not have 14.7.
- 14.7. **The DMC's level makes triangle and noise quieter.** Games use `$4011` for it, for instance Super Mario Bros.
  (Mixer, APU, E) How much is left of a swing from 0 to 15 at dm = 127: triangle 43.4 %, noise 42.7 % of what it is at
  dm = 0. [calc from 14.2] E says 57 %, see 18.13.
- 14.8. The DMC's level always reaches the mixer, also when the channel is off. So do the levels of a triangle that
  stands still. (APU, DMC, Triangle) A jump of the level is a click. [calc]
- 14.9. The two pins are brought together by resistors of 20 kOhm (pin 1) and 12 kOhm (pin 2). (E) The formulas of 14.2
  have the weights of both groups in them already, so this is not to be counted again. [calc: with them the sum is 1.0]

## 15. Filters behind the chip

- 15.1. The NES, at its audio socket: a high-pass of first order at 90 Hz (time constant 1.768 ms), then a low-pass of
  first order at 14 kHz (11.37 us), then a low-pass of second order far above what can be heard, which the page says can
  be left out. (Mixer; the times [calc]) Another high-pass of first order at 440 Hz is in older lists [from memory]. The
  console does not have it: Q14.
- 15.2. The Famicom: a high-pass of first order at 37 Hz (4.301 ms), then the modulator for the antenna and the
  television, which nobody has described. (Mixer) A television takes away much of the heights. (APU)
- 15.3. A filter of first order lets half of the power through at its corner (-3 dB) and goes down by 6 dB with each
  octave beyond. What is left, in dB: [calc]

| Hz | 30 | 60 | 90 | 200 | 440 | 1000 | 4000 | 10,000 | 14,000 | 20,000 |
|---|---|---|---|---|---|---|---|---|---|---|
| NES, 90 Hz and 14 kHz | -10.0 | -5.1 | -3.0 | -0.8 | -0.2 | -0.1 | -0.3 | -1.8 | -3.0 | -4.8 |
| the same and 440 Hz | -33.4 | -22.5 | -17.0 | -8.5 | -3.2 | -0.8 | -0.4 | -1.8 | -3.0 | -4.8 |
| Famicom, 37 Hz | -4.0 | -1.4 | -0.7 | -0.2 | 0.0 | 0.0 | 0.0 | 0.0 | 0.0 | 0.0 |

- 15.4. All of them have a high-pass. So a constant level, such as a triangle that stands still at 15, is not heard;
  only the change is. [calc]
- 15.5. The Famicom leads the sound through the cartridge, where chips can add theirs; the NES socket does not have
  these pins. (E, APU External Sound Channels) Where in the chain that is: not in the sources.

## 16. Power-on and reset

- 16.1. What is known. "Memory" is **[from memory, to check]**.

| Part | Power-on | Reset | From |
|---|---|---|---|
| `$4015` | as if `$00` was written | the same | APU |
| length counters, number of DMC bytes | 0 | 0 | [calc] from `$4015` |
| `$4000` - `$4013` without `$4011` | 0 | as before | cpu.md |
| `$4017` | `$00`: mode 0, interrupt allowed | the last value counts again. E: `$00` | cpu.md; E |
| frame counter | as if `$4017` was written 9 to 12 clocks before the program begins | the same | test; Q15 |
| frame interrupt flag | 0 | 0 | nobody says; Q15 |
| DMC interrupt flag | 0 | 0 | E, of the reset |
| shift register of the noise | 1 | not changed. E: 1 | Noise, ref; E |
| level of the DMC | 0 | only bit 0 stays. E: 0 | ref, cpu.md; E |
| place of the triangle in 7.3 | the first, level 15. E: level 0 | the same | blargg, apu_mixer; E; Q17 |
| everything else | nobody has looked | | ref; Q20 |

- 16.2. The interrupt of the frame counter is allowed after power-on, but the CPU begins with its own interrupt mask
  set, so it is not taken until the program clears the mask. (E)
- 16.3. E says that the channels cannot be used in the first 2048 clocks after a reset. The wiki pages do not have it.
  Q18.
- 16.4. Programs write `$0F` to `$4015` and `$40` to `$4017` before they use the sound. (basics) That is their habit,
  not what the chip has.

## 17. PAL and the clones

- 17.1. Different on the 2A07: the clock of the CPU and with it the pitch of pulse and triangle (1.2; 7.1 % lower for
  the same t), the periods of the noise (8.2) and of the DMC (9.3), the counts of the frame counter (10.2, 10.3, 10.11),
  and it has no double reads (9.28). The pages name nothing else, so units, lengths, waves and mixer are taken to be the
  same. [calc] Nobody says whether the filters of the PAL console are others.
- 17.2. "Dendy", the clone for 50 Hz television: it has the rates of the DMC from the NTSC column. (DMC) Its clock is
  1,773,448 Hz (cpu.md, section 2). That the noise and the frame counter also go by the NTSC columns: Q19.
- 17.3. Some clones have duty 1 and duty 2 the other way round. (Pulse: the two bits are swapped) Not for us.

## 18. Where the sources disagree

What counts for us is printed bold.

- 18.1. Bit 5 of `$4000`, `$4004`, `$400C`. E: it halts the length only if bit 4 is 1, and loops only if bit 4 is 0; E
  doubts it itself. Wiki: both jobs at all times. **Wiki.**
- 18.2. Sweep while the length counter is 0. E: the period is not changed. Wiki, ref: no such condition. **Wiki**, Q4.
- 18.3. Length counters and frame interrupt. E: once in a turn, 60 or 48 Hz. Wiki: the lengths twice in a turn, the
  interrupt once and only in mode 0. **Wiki.**
- 18.4. Size of the length counters. E: 7 bits (5, 127, 10, 1, ...). Wiki: 8 bits (10, 254, 20, 2, ...). **Wiki.** All
  32 values of E are the half, so with 18.3 the notes have about the same length. [calc]
- 18.5. The modes of `$4017`. E: NTSC and PAL. Wiki: four and five steps, on both chips. **Wiki.**
- 18.6. Half signal on PAL. E and the sweep section of Pulse: 96 Hz. Frame: 100 Hz in mode 0. **Frame**, 10.3. The 96 Hz
  are mode 1 on NTSC. [calc]
- 18.7. The waves of the pulse channels. E: they begin with the high part. Pulse: 3.3. **Pulse.**
- 18.8. The triangle. E: the list begins 0, 1, 2. Wiki, ref: 15, 14, 13. **Wiki.** It is the same ring [calc]; for the
  start see Q17.
- 18.9. The noise at the start. E: its mirrored register (8.11) is 1 after a reset. Wiki, ref: 1 in the form of 8.4, at
  power-on only. **Wiki.** E's start is one step later in the same ring. [calc]
- 18.10. Periods of the noise. E has two lists; the first is the half, with "N + 1" in its formula, the second is 8.2.
  **8.2.**
- 18.11. Clocks for a byte of the DMC at rate `$D`. E: `$2A8`. Wiki: 8 x 84 = `$2A0`; ref calls `$2A8` a mistake of an
  older table. **`$2A0`.** The other 15 agree, and E's
  table for one bit has the right 84. [calc]
- 18.12. `$4015` is read as the frame flag is set. APU: reads 1, the flag stays. ref: the interrupt may be lost.
  **APU.**
- 18.13. Triangle and noise at `$4011` = 127. E: only 57 % are left. The formula of Mixer leaves 43 to 45 %. **The
  formula.** Perhaps the 57 % are what is missing. [calc]
- 18.14. The stop of the CPU for a byte of the DMC. E: 2 clocks. ref: 4. DMC: 1 to 4. DMA: 3 or 4, and the cases of
  9.15. **DMA.**
- 18.15. The level of the DMC. E: 6 bits that go by 1, and one bit below. Wiki: 7 bits that go by 2. The same. [calc]
- 18.16. `$4017` with bit 7 = 1. Wiki, ref: signals "immediately". Frame: effects after 3 or 4 clocks. **Both at Z**,
  Q7.
- 18.17. Reset. E: the noise register is 1, the DMC level 0, `$4017` is 0. Wiki: the noise register stays, of the level
  bit 0 stays, `$4017` counts again as before. **Wiki.**
- 18.18. The first 2048 clocks after a reset. E: no sound is possible. Wiki: not mentioned. Q18.

## 19. Open questions

- **Q1. Which clock after power-on is a GET clock?** A matter of chance, and nobody says what a reset does to it. It
  decides between W + 3 and W + 4, and how many clocks a DMA takes. Until then, as in cpu.md: the 7 clocks with which
  the CPU begins after power-on and after a reset start with a GET clock.
- **Q2. In which clock of the APU clock do the timers of pulse, noise and DMC count?** Not said (1.5). For the sound it
  is a shift by half a microsecond. For the DMC it decides the clock in which the CPU is stopped: GET clocks, so that
  the CPU can be stopped in the PUT clock behind it, as 9.15 has it. [test: AC needs it for all its DMA tests] For pulse
  and noise nobody knows; until then PUT clocks.
- **Q3. Does a write to `$4001` or `$4005` change the silence at once?** Until then: yes. The adder has no clock of its
  own. To check: the sweep section of APU_Pulse, the sentence about when the target changes.
- **Q4. Does the sweep unit stop when the length counter is 0?** Only E says so (18.2). Until then: no. It can be heard
  only when a note is started again with `$4003` and the old `$4002`.
- **Q5. The early 2A03 and its period for rate `$F`.** The notes give 2046 "M2 (APU) cycles"; M2 is the clock of the
  CPU, so the unit contradicts itself. Until then: we do not have this chip.
- **Q6. The stops for the DMC.** The rule is known (9.15). The unit that does them learns in the first GET clock at
  least 3 clocks after a write to `$4015`, or after the last byte of a sample, that the channel is on or off; with this
  one rule all answers of AC come out right ("Explicit DMA Abort", "Implicit DMA Abort", "Delta Modulation Channel" L to
  N). [test] Open are: how the 2A07 avoids the double reads (9.28), and if it has the DMA of one clock; what ref means
  by a reader that looks at the buffer only every few clocks (probably just GET and PUT [calc]). Until then: as in
  cpu.md, section 19: PAL takes the same number of clocks but has no DMA of one clock, and registers see only the read
  that counts.
- **Q7. When do the extra signals of mode 1 come?** At Z (W + 3 or W + 4), or earlier? Until then: at Z.
- **Q8. The old turn between W and Z.** Until then: it goes on, its signals at or before Z - 1 happen, at Z only what
  the write makes. Two writes with bit 7 = 1 give their signals twice when they have two different Z, and once when they
  have the same.
- **Q9. Bit 6 of `$4017` and the flag.** That the flag can be seen in the first two of its three clocks even with
  bit 6 = 1 is settled: 10.17. Open: when does a write with bit 6 = 1 clear it, at W or at Z? Until then: at W; the new
  bit 6 counts from W on, the new mode from Z on.
- **Q10. The open bus and `$4015`.** Until then: bit 5 is the last value of the data bus, and the read does not change
  that value. cpu.md has the same question.
- **Q11. Lengths in the clock of a half signal.** Settled: our core passes 10.len_halt_timing and 11.len_reload_timing
  of `blargg_apu_2005.07.30` and of `pal_apu_tests` with 13.4. The write that counts as "in the same clock" is the one
  in the clock before that in which a read of `$4015` first sees the change. Open: a new length while the halt bit holds
  the counter. Until then it is loaded, because the counter does not count.
- **Q12. Other writes in the clock of a signal.** Nobody says. Until then: the signal comes first, with the old values;
  then the write works. So a start flag or reload flag that is set in the clock of a quarter signal waits for the next
  one, and a sweep change is overwritten by a write to `$4002` in the same clock. Only for `$4010` it is known: 13.4.
- **Q13. `$4011` in the clock of the DMC's timer.** ref says that the write sometimes has no effect. Until then: the
  timer comes first, then the write sets the level.
- **Q14. Is there a high-pass at 440 Hz in the NES?** No. Measured with `volume_tests/recordings/nes-001.ogg` of
  nes-test-roms, which was made from the audio socket of an NES: the pulse of 999 Hz with half width and its 9 overtones
  fit a high-pass at 90 Hz and a low-pass at 14 kHz within 5 % (root of squares); with another high-pass at 440 Hz they
  are 40 % off, with 440 Hz alone 31 %. A single recording through a sound card: 60 Hz instead of 90 fits as well.
- **Q15. Where does the frame counter begin after power-on and reset?** See 16.1; the time differs from console to
  console and from start to start. For us: count 0 is the first of the 7 clocks with which the CPU begins, a GET clock
  by Q1 (a write would have been 10 or 11 clocks before the first instruction); both flags are 0. apu_reset and
  09.reset_timing take that.
- **Q16. The DMC while a reset is held.** That the level keeps only bit 0 is known from cpu.md; what becomes of a byte
  in the buffer and in the shift register is not. Until then: the buffer is empty and the silence flag set.
- **Q17. The triangle at power-on.** Level 15 (a comment in the source of blargg's apu_mixer) or 0 (E). Until then:
  place 0 of 7.3, level 15, at power-on and at reset. It can be heard only as a click when the sound begins.
- **Q18. The first 2048 clocks.** Until then: the sound can be used from the first clock. Games wait longer than that
  for the PPU.
- **Q19. The clones.** Until then: Dendy takes all numbers from the NTSC columns, with its own clock.
- **Q20. What the units hold at power-on.** Until then: 0 for timers, dividers, decay levels, linear counter, registers
  and all flags; the sequencers at step 0; the noise timer and the DMC timer at a full period of rate 0; the DMC's
  counter of bits at 8, its silence flag set, its buffer empty.

## 20. How the numbers were checked

With small scripts: 3.3 against 3.4; the limits of 4.6 and the examples of 4.3; the list of 6.1 against the three lists
of E; the tables 8.2 and 9.3 against the hexadecimal lists of E and of ref; the rings of 8.6 by going through all
states; 8.11 for all states and both kinds; all numbers of the page's table behind 9.25; 10.3 to 10.7 and 10.11 from
10.2; 14.3 to 14.7; 15.3. That shows that the facts fit each other. It does not show that the chip does it: nothing in
here was tried on a console by us. What is marked [test] was tried on consoles by others.

Not used from the sources: the advice which sample is best for which waiting time, the formulas for notes, and the
program examples.
