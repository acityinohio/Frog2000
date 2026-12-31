# The FM sound chip YM2612: facts

What the documents say about the sound chip of the Genesis, in our own words, for writing `fm.c` and for checking it.
No source of an emulator was read for it. The documents were read as text from a scanner, which breaks digits, tables
and pictures. Where a number was read twice, or fits a calculation, that is said; where not, it has a **(?)**.

Marks: **[B]** behaviour of the chip. **[R]** a rule for programmers; what happens if it is broken is not told.
**[C]** calculated here from facts of the documents. **O7** and so on: the question with that number in the last
section, "Open". Bits are numbered from 0 (lowest). `$` is hexadecimal. "Clock" is one clock of the chip.

Sources:

| Short | Document |
|---|---|
| Y2612 | Yamaha, YM2612 application manual, 24 December 1988, English translation, bound into one scan of Sega's Genesis Software Manual; page numbers of the translation in brackets. Its figures and most tables are missing |
| Y2608 | Yamaha, YM2608 (OPNA) application manual, Japanese, two scans; section numbers. Its FM part is the same design with the same register numbers |
| Y3438 | Yamaha, YM3438 (OPN2C) data sheet, Japanese, pages 2-45 to 2-56. The CMOS version of the YM2612 |
| Y2413 | Yamaha, YM2413 (OPLL) application manual, Japanese; section numbers. Another family; used only for general hints |
| OV | Sega, Genesis Technical Overview 1.00; page numbers of the overview |
| SW | Sega, Genesis Sound Software Manual, 21 February 1992, in the first scan of the Software Manual; nearly the text of OV |
| TB11 | Sega, Genesis Technical Bulletin 11, 9 September 1991 (in both scans) |

Two words are used differently: Yamaha calls each of the four operators a "slot"; Sega calls only the operators that
are heard "slots" (OV p. 93). Here: operator, S1 to S4; carrier (heard) and modulator (changes another one).

## 1. What it is

1. Six channels with four operators each, all heard at once. One low frequency oscillator (LFO), two timers, one 8-bit
   sample channel in the place of channel 6, stereo output with a converter of 9 bits (Y2612 [2], [3]; Y3438 p. 2-45).
2. It has the FM part of the YM2203 (OPN) and runs its software; new are the LFO, stereo and channels 4 to 6 (Y2612
   [2], [12]). There are no square waves in it, and no ports (Y3438 p. 2-45); the Genesis has a separate PSG.
3. There is only one operator unit. It works 24 times for each sample, once for each operator of each channel (Y2608
   2-1-3).
4. The YM2612 is NMOS, the YM3438 CMOS (Y2612 [2]; Y3438 p. 2-45). The register maps are the same (Y3438 p. 2-49,
   2-50).

## 2. Clock and sample rate

5. **[C]** One sample takes 144 clocks: the frequency formula (fact 37) has the factor 144, and 8 MHz / 144 = 55,556
   Hz is the 55.5 kHz that Y2612 [3] and Y2608 1-1 name. 144 = 24 operators x 6 clocks; Y2608 2-2-1 gives the 6 as the
   divider that is set after a reset there. The YM2612 has no register for this divider.
6. Yamaha's numbers in hertz and seconds are all for a clock of 8 MHz (Y2612 [2]).
7. **[C]** If the chip runs with the clock of the 68000 (OV p. 72: 7.67 MHz for NTSC, 7.60 MHz for PAL; that the chip
   gets this clock is not written: **O5**), the sample rate is 53.26 kHz for NTSC and 52.78 kHz for PAL. Everything
   that the manuals give in hertz is then lower by 4.1 % and 5 %.

## 3. Ports

| 68000 | Z80 | A1 A0 | Write | Read |
|---|---|---|---|---|
| $A04000 | $4000 | 0 0 | register number, lower half | status |
| $A04001 | $4001 | 0 1 | data, lower half | do not use |
| $A04002 | $4002 | 1 0 | register number, upper half | do not use |
| $A04003 | $4003 | 1 1 | data, upper half | do not use |

8. The lower half has the registers for all channels and those of channels 1 to 3, the upper half those of channels 4
   to 6 (OV p. 90, 98, 99; Y2612 [6], [7]; Y3438 p. 2-49).
9. **[B]** The register number stays until another one is written, so the same register can be written again and again
   with one number (Y2612 [8]; Y2608 1-5). Whether the two halves have one place for it or two: **O19**.
10. **[R]** The 68000 has to use bytes ("timing problem", OV p. 77), and it has to take the bus of the Z80 first,
    because the chip hangs on that bus (OV p. 91). The Z80 is the one that normally drives the chip; for it Sega names
    no condition (OV p. 91).
11. **[R]** $A04004 to $A05FFF, for the Z80 $4004 to $5FFF, is marked as not to be used (OV p. 77, memory maps in OV
    and SW). What is there: **O19**. A hint: for the emulator boards of developers Sega gives the chip the whole range
    $A04000 to $A04FFF (OV p. 85, all three scans).
12. The registers cannot be read back: the only way to read that is listed is the status (Y2612 [6], [8]; Y2608 1-5).
    One sentence of the translation ([8], address write) speaks of reading registers; the YM2608 can do that, in parts
    that the YM2612 does not have.

### Status

| Bit | |
|---|---|
| 7 | busy: 1 while the last write is being taken in |
| 6-2 | not used (value: **O11**) |
| 1 | flag of timer B |
| 0 | flag of timer A |

(OV p. 99; bit 1 and 0 also Y2608 5-3; Y2612 [13] names the two bits.)

13. OV p. 99 and SW say that the status can be read at all four addresses. TB11 corrects that: only $4000 (A1 = A0 =
    0) is right. **[B]** At $4001 the YM2612 puts nothing defined on the bus; it was then read as "not busy", and
    games lost their sound. What is really read: **O11**.
14. **[R]** Wait until bit 7 is 0 before each write (OV p. 99), or wait a fixed time. With the flag no other wait is
    needed, neither before a number nor before data; it is 1 while data is loaded into a register (Y2608 5-3). A read
    must not follow a write at once: the YM3438 forbids that for a time whose number is lost (p. 2-53, 2-55).
15. **[R]** The fixed waits, in clocks (Y2612 [9], tables 1.3 and 1.4; the numbers are in one scan only **(?)**). They
    run until the next write: from a number to its data, and from data to the next number or to more data for the same
    register (Y3438 p. 2-53, notes 1 to 3, which has the same groups of registers; its numbers are lost).

| After | Clocks | at 7.67 MHz **[C]** |
|---|---|---|
| a register number, $21-$B6 | 17 | 2.2 us |
| data for $21-$9E | 83 | 10.8 us |
| data for $A0-$B6 | 47 | 6.1 us |

The scan of Y2612 shows "$8E" as the end of the second group; Y3438 has $9E, and only that leaves no gap up to $A0.

16. The only reason given is the way the chip handles data inside (Y2612 [8]; Y2608 1-5). **[C]** That a write is first
    held and reaches its register later is our conclusion from it; no manual says so. 144 clocks are one round over all
    24 operators, so 83 is less than a round. How long the busy flag really lasts, and what a write during busy does:
    **O11**.

### Interrupt and reset

17. The chip has an interrupt pin, low while a timer flag is set (Y2612 [6], [14]). In the Genesis it does nothing:
    Sega says that the timers make no interrupt and have to be read (OV p. 93), and the Z80 gets only the vertical
    interrupt (OV p. 90).
18. **[B]** The reset line of the Z80 ($A11200) also resets this chip (OV p. 91; SW p. 2). The reset "initializes the
    internal registers" (Y2612 [6]; Y3438 p. 2-47); their values: **O13**. **[R]** Sega's sample for power on does not
    rely on it: it writes 0 to $22, $27 and $2B, all keys off, 0 to $90+ and $C0 to $B4 (OV p. 117, 118).
19. The reset has to last at least 192 clocks (Y3438 p. 2-53; the YM2608 has the same 192, Y2608 3-6). Sega's text
    says "this period requires 26ms". **[C]** 192 clocks at 7.67 MHz are 25.0 us, so 26 microseconds must be meant: it
    is a wait of about 200 clocks, not of one and a half pictures.

## 4. Registers

A cross means not used. Registers from $30 on exist in both halves.

| Reg. | 7 | 6 | 5 | 4 | 3 | 2 | 1 | 0 |
|---|---|---|---|---|---|---|---|---|
| $21 | test | | | | | | | |
| $22 | x | x | x | x | LFO on | LFO speed 2 | 1 | 0 |
| $24 | timer A 9 | 8 | 7 | 6 | 5 | 4 | 3 | 2 |
| $25 | x | x | x | x | x | x | timer A 1 | 0 |
| $26 | timer B 7 | 6 | 5 | 4 | 3 | 2 | 1 | 0 |
| $27 | mode of ch. 3: 1 | 0 | reset B | reset A | enable B | enable A | load B | load A |
| $28 | key S4 | S3 | S2 | S1 | x | half | channel 1 | 0 |
| $2A | sample 7 | 6 | 5 | 4 | 3 | 2 | 1 | 0 |
| $2B | sample on | x | x | x | x | x | x | x |
| $2C | test | | | | | | | |
| $30+ | x | DT 2 (sign) | 1 | 0 | MUL 3 | 2 | 1 | 0 |
| $40+ | x | TL 6 | 5 | 4 | 3 | 2 | 1 | 0 |
| $50+ | KS 1 | 0 | x | AR 4 | 3 | 2 | 1 | 0 |
| $60+ | AM on | x | x | DR 4 | 3 | 2 | 1 | 0 |
| $70+ | x | x | x | SR 4 | 3 | 2 | 1 | 0 |
| $80+ | SL 3 | 2 | 1 | 0 | RR 3 | 2 | 1 | 0 |
| $90+ | x | x | x | x | SSG-EG 3 | 2 | 1 | 0 |
| $A0+ | F 7 | 6 | 5 | 4 | 3 | 2 | 1 | 0 |
| $A4+ | x | x | block 2 | 1 | 0 | F 10 | 9 | 8 |
| $A8+ | F of channel 3, operator by operator, as $A0 | | | | | | | |
| $AC+ | block and F of channel 3, as $A4 | | | | | | | |
| $B0+ | x | x | FB 2 | 1 | 0 | ALG 2 | 1 | 0 |
| $B4+ | L | R | AMS 1 | 0 | x | PMS 2 | 1 | 0 |

(OV p. 100, 101 and the pages for each register after it; Y2612 [10], [12]-[32]; Y2608 1-5, 2-2 to 2-8; Y3438 p.
2-49.)

20. Sega's names differ: DT1 = DT, RS = KS, D1R = DR, D2R = SR, D1L = SL, FMS = PMS. Here Yamaha's are used.
21. **[C]** A check of the layout: Sega's sample program (OV p. 118) writes $22 to $A4 and $69 to $A0. That is block 4
    and F = $269 = 617, the lowest number of Sega's own list of notes (OV p. 114).
22. $30 to $9E: register = base + channel (0, 1, 2) + 4 x column (0 to 3). Numbers that end with 3, 7, $B or $F do not
    exist (Y3438 p. 2-49; Y2608 1-5). Sega says columns 0, 1, 2, 3 are operators 1, 2, 3, 4 (OV p. 100). Yamaha has a
    table for this (Y2612 [16] table 2.1; Y2608 table 2-2) that cannot be read in the scans. **This matters most of
    all: see O1.**
23. $A0 to $B6: register = base + channel (0, 1, 2).
24. **[R]** $21 and $2C are for tests in the factory and stay 0 (Y3438 p. 2-50; Y2612 [12], [15]).
25. $29, $2D to $2F of the YM2608 (three or six channels, interrupt enable, divider) are in none of the documents
    about the YM2612 and YM3438. OV p. 100 shows an empty row for $29.

### Key on and off, $28

26. One write sets all four operators of one channel: bits 4 to 7 are S1 to S4, 1 is on, 0 is off (Y2612 [15]; Y2608
    2-2-1; OV p. 106). $28 is in the lower half only, also for channels 4 to 6.
27. The channel (OV p. 107; Y2612 [15]): 0, 1, 2 are channels 1, 2, 3; 4, 5, 6 are channels 4, 5, 6. 3 and 7 are not
    listed (**O19**). Both tables are damaged; what is left of them fits, and Sega's sample switches all channels off
    with values up to 6 (OV p. 117).
28. The operators of one channel may be switched at different times (OV p. 93, 106).

## 5. Algorithms and feedback

29. ALG selects how the operators are connected (Y2612 [19], [20]; Y2608 2-3). The pictures are lost; the table is
    made from the text, which describes each one. An arrow means "modulates", a plus means that outputs are added.

| ALG | Connection | Heard |
|---|---|---|
| 0 | S1 -> S2 -> S3 -> S4 | S4 |
| 1 | (S1 + S2) -> S3 -> S4 | S4 |
| 2 | (S1 + (S2 -> S3)) -> S4 | S4 |
| 3 | ((S1 -> S2) + S3) -> S4 | S4 |
| 4 | S1 -> S2, S3 -> S4 | S2 + S4 |
| 5 | S1 -> S2, S1 -> S3, S1 -> S4 | S2 + S3 + S4 |
| 6 | S1 -> S2 | S2 + S3 + S4 |
| 7 | none | S1 + S2 + S3 + S4 |

30. S4 is heard in every algorithm (Y2612 [19]; Y2608 2-3-1).
31. For 2 and 3 the text says only this: S4 is modulated by two chains; in 2 the basic tone comes from S1 and S4, and
    S2 and S3 add to it; in 3 the part of S3 has no feedback, and S1 and S2 make the noise. The table is the one
    reading that fits all of it.
32. Only S1 can feed its output back into its own phase, in all algorithms (Y2612 [22]; Y2608 2-3-2). FB sets how
    much, as the largest shift of the phase (Y2608 table 2-3; 360 degrees are 2 pi). FB 0 to 4 can be read in both
    scans, 5 to 7 in one; each step is twice the one before:

| FB | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| shift | none | pi/16 | pi/8 | pi/4 | pi/2 | pi | 2 pi | 4 pi |
| turns **[C]** | 0 | 1/32 | 1/16 | 1/8 | 1/4 | 1/2 | 1 | 2 |

33. The rule for one operator: output = A x sin(phase + modulation) (Y2608 2-1-1; Y3438 p. 2-48). It is the phase that
    is modulated, not the frequency. With feedback the modulation of S1 is a part of its own output. How far one
    operator can shift the phase of another is given in no document: **O4**.

## 6. Phase and frequency

34. A phase generator for each operator adds an amount to a phase once for each sample; the phase is the place in the
    sine table (Y2612 [17], [23]; Y2413 III-2).
35. The amount comes from F (11 bits), the block (3 bits, the octave), DT and MUL (Y2608 2-4). F and block are the
    same for all operators of a channel, DT and MUL belong to the operator.
36. **[R]** Write $A4 (block and upper bits) first and $A0 second (Y2612 [23]; Y2608 2-4-1; OV p. 114). What the chip
    does between the two writes: **O7**.
37. The formula of the manuals (Y2612 [23]; Y2608 2-4-1): F = (144 x note x 2^20 / clock) / 2^(block - 1). In the
    scans the exponents are damaged; the example settles them: 440 Hz, 8 MHz, block 4 gives 1038.1, which is what
    comes out.
38. **[C]** Solved for the chip: the phase has 20 bits for one turn and grows for each sample by **step = F x 2^block
    / 2**; the frequency is step x clock / (144 x 2^20). For block 0 the half of an odd F is lost or kept: **O14**.
39. MUL multiplies: 0 means x 1/2, 1 to 15 mean x 1 to x 15 (OV p. 108; Y2608 2-4-2).
40. DT adds a small fixed amount that depends on DT and on the key code (Y2608 2-4-3; Y2612 [25]). Bit 2 of DT is the
    sign (0 plus, 1 minus), bits 0 and 1 the size: 0 and 4 change nothing, 1, 2, 3 raise and 5, 6, 7 lower (OV p. 108,
    109; Y2612 [25]).
41. **[C]** Yamaha prints the amount in hertz for 8 MHz, as 0.053, 0.106, 0.159 and so on. One unit of the 20-bit
    phase is 8 MHz / 144 / 2^20 = 0.05298 Hz, and all printed values are whole multiples of it within the last digit.
    So the table is a table of small whole numbers that are added to the step, independent of the clock.
42. Sega describes DT as a factor (1 + n x E) on the frequency after MUL (OV p. 108, 109). That fits an amount that is
    added **before** the multiplication. No document says it plainly: **O14**.

### Key code

43. The key code KC has 5 bits: block x 4 + 2 x N4 + N3, made from the four highest bits of F, here F10 to F7 (Yamaha
    counts from 1 and calls them F11 to F8) (Y2608 2-4-1 B, both scans; Y2612 [24]): N4 = F10. N3 = F10 and (F9 or F8
    or F7), or not F10 and F9 and F8 and F7. Sega only says "the frequency's top five bits" (OV p. 110), which would
    make N3 = F9. That is a short form; Yamaha's formula counts. **[C]** With it Sega's twelve notes (fact 47) fall
    into four groups of 7, 2, 2 and 1; with F9 there would be only two, of 9 and 3.
44. **[C]** The same as ranges of F:

| F | 0-895 | 896-1023 | 1024-1151 | 1152-2047 |
|---|---|---|---|---|
| N4 N3 | 0 0 | 0 1 | 1 0 | 1 1 |

### Detune table

45. The amount in units of the 20-bit phase, from Y2608 table 2-6. Only one scan shows this table, and it prints a
    value only where it changes. KC 0 to 23 are good: each value that can be read is a multiple of the unit, the
    columns only grow, and the formula of fact 46 gives all of them. In KC 16 one value (size 3) stood a line higher
    than its row.

| KC (block, N) | size 1 | size 2 | size 3 | | KC | size 1 | size 2 | size 3 |
|---|---|---|---|---|---|---|---|---|
| 0 (0, 0) | 0 | 1 | 2 | | 12 (3, 0) | 2 | 4 | 5 |
| 1 | 0 | 1 | 2 | | 13 | 2 | 4 | 6 |
| 2 | 0 | 1 | 2 | | 14 | 2 | 4 | 6 |
| 3 | 0 | 1 | 2 | | 15 | 2 | 5 | 7 |
| 4 (1, 0) | 1 | 2 | 2 | | 16 (4, 0) | 2 | 5 | 8 |
| 5 | 1 | 2 | 3 | | 17 | 3 | 6 | 8 |
| 6 | 1 | 2 | 3 | | 18 | 3 | 6 | 9 |
| 7 | 1 | 2 | 3 | | 19 | 3 | 7 | 10 |
| 8 (2, 0) | 1 | 2 | 4 | | 20 (5, 0) | 4 | 8 | 11 |
| 9 | 1 | 3 | 4 | | 21 | 4 | 8 | 12 |
| 10 | 1 | 3 | 4 | | 22 | 4 | 9 | 13 |
| 11 | 1 | 3 | 5 | | 23 | 5 | 10 | 14 |

46. **[C]** All 72 values are the whole part of **2^(KC / 8 + c)**, with c = -1/2 for size 1, 1/2 for size 2 and 1 for
    size 3. So the amount doubles every two octaves, and the columns are one curve, shifted. The formula was found from
    the table; no manual prints it. The rows KC 24 to 31 (blocks 6 and 7) cannot be read in either scan. By the formula
    **(?)** they are:

| KC | 24 | 25 | 26 | 27 | 28 | 29 | 30 | 31 |
|---|---|---|---|---|---|---|---|---|
| size 1 | 5 | 6 | 6 | 7 | 8 | 8 | 9 | 10 |
| size 2 | 11 | 12 | 13 | 14 | 16 | 17 | 19 | 20 |
| size 3 | 16 | 17 | 19 | 20 | 22 | 24 | 26 | 29 |

Whether the growth really goes on to the end: **O20**.

### Notes

47. **[C]** Sega's list of twelve numbers for an octave (OV p. 114: 617, 653, 692, 733, 777, 823, 872, 924, 979, 1037,
    1099, 1164) runs from C to B and is right for 8 MHz: 1037 is A, and none is off by more than 3 cents. On the
    Genesis a game that uses it sounds 4.1 % (0.7 of a semitone) lower, if the clock is as in fact 7 (**O5**). That is
    how the machine sounds then, and nothing to correct.

## 7. Channel 3: four frequencies, and CSM

48. Bits 7 and 6 of $27. Yamaha (Y2612 [14]; Y2608 2-8-4) and Sega (OV p. 104) disagree:

| Bits 7 6 | Yamaha | Sega |
|---|---|---|
| 0 0 | normal | normal |
| 0 1 | CSM: four frequencies, and timer A does key on and off | special: four frequencies |
| 1 0 | effect: four frequencies | illegal |
| 1 1 | not listed | illegal |

Yamaha made the chip, so its column is what the program does. Games may use both values, because both give four
frequencies. But a game that follows Sega and writes 0 1 while timer A runs gets a key on and off from the timer
as well (fact 53), if Yamaha is right.

49. In these modes the operators of channel 3 have a block and an F each. One uses the normal $A2 and $A6 of the lower
    half, the others $A8 to $AA with $AC to $AE. In normal mode $A8 to $AE do nothing (Y2612 [16]; Y2608 2-2-2).
50. Which is which, by Sega (OV p. 101, 105, 113): S1 $A2/$A6, S2 $A8/$AC, S3 $A9/$AD, S4 $AA/$AE. (OV p. 113 has "A7"
    once in place of $A2, a slip.) Yamaha's table for it cannot be read, and Sega's order is doubtful: **O1**.
51. **[R]** $AC to $AE before $A8 to $AA, as in fact 36.
52. Only the frequency is named as different (Y2612 [14], [16]; OV p. 105), so DT, MUL, envelope, algorithm and
    feedback stay as in the normal mode. That each operator then also takes its own key code, for DT and for the rates,
    is likely and not written: **O17**.
53. CSM was made for speech: the timer A overflows and gives a key on and off (Y2612 [14]; Y2608 2-8-4). Which
    operators, and how long the key is on: **O17**.
54. Sega writes several times that channel 6 has the four frequencies too (OV p. 92, 95, 104). No document of Yamaha
    says so, and there is no mode bit and no register for it. Treat it as a mistake.

## 8. Envelope

55. The envelope is an attenuation in decibels: 0 dB is loudest, 96 dB silent (Y2612 [26], [30]; Y2608 2-5).
56. Four phases (Y2612 [26], [27]; Y2608 2-5-1; Y2413 III-3):

| Phase | Rate | From | Until | Shape |
|---|---|---|---|---|
| attack | AR | key on | 0 dB | exponential: fast first, then slower |
| decay | DR | 0 dB | the sustain level | straight line in dB |
| sustain | SR | the sustain level | key off | straight line in dB |
| release | RR | key off, from any phase | 96 dB | straight line in dB |

57. The attack ends exactly when 0 dB is reached, and the decay when the sustain level is reached (Y2413 III-3, for the
    sister chip; Y2608 2-5-1 describes the phases in the same way, its picture is lost).
58. SL: bits 3 to 0 are 24, 12, 6 and 3 dB; so 3 dB for each step. All bits set is a special case: 93 dB in place of 45
    (Y2608 2-5-1 and table 2-7; Y2612 [27]). Only 24, 12 and the 93 can be read, each in one scan; 6 and 3 follow. SL =
    0: there is no decay phase to hear, the sustain rate works from 0 dB on. Sega disagrees: SL times 8 is to be
    compared with TL (OV p. 112), which would be 6 dB for each step. By Yamaha's numbers it is times 4, and they count.
59. AR = 0: the envelope does not start, the operator stays silent. DR = 0: it stays at 0 dB. SR = 0: it stays at the
    sustain level (Y2612 [26], [27]; Y2608 2-5-1).
60. TL is added to the envelope: 0.75 dB for each step, 0 to 95.25 dB; the manuals say 96 dB for $7F (Y2612 [30]; Y2608
    2-5-3; OV p. 109).
61. **[C]** One step of the envelope is probably 96 dB / 1024 = 0.09375 dB (10 bits): the three LFO depths (fact 75) are
    whole multiples of it. Then TL counts 8 steps, SL 32 (and SL 15 is at 992). No manual names the width.

### Rates

62. Each phase has a rate from 0 to 63 (Y2612 [28]; Y2608 2-5-1): **rate = 2 x R + Rks**, at most 63. If R is 0, the
    rate is 0. R is AR, DR or SR. For the release R = 2 x RR + 1, so it is never 0.
63. Rks makes high notes shorter: **Rks = KC >> (3 - KS)**, rounded down (OV p. 110: KC / 8, / 4, / 2, / 1 for KS 0,
    1, 2, 3). Yamaha has a table (Y2612 table 2.6; Y2608 table 2-8). The few numbers of it that can be read fit: 15 as
    the end of the row for KS 2, and 17 to 22, 30 and 31 from the row for KS 3, where Rks is KC itself.
64. A disagreement: Yamaha's text says that KS = 0 has no effect (Y2612 [27]; Y2608 2-5-1); by Sega's formula it adds
    0 to 3, and Sega says that in words too (OV p. 110). The formula is probably right: **O3**.
65. A larger rate is faster (all). How rates turn into steps and time is not in any of these documents for this
    family; the table of times that Yamaha has for it in other manuals is missing: **O3**.
66. A hint from the sister chip, which has rates of 0 to 63 too (Y2413 III-1-5, table of times, at 3.58 MHz): four
    rates more are twice as fast, and the rates between go as 4 : 5 : 6 : 7. Its decay by 48 dB takes 2.55, 2.05,
    1.71, 1.47 ms at 56 to 59 (two damaged digits settled by this rule) and 1.27 ms at all of 60 to 63, so the last
    four are equal. Its attack is much shorter than its decay at the same rate (0.28 ms against 2.55 ms at 56), and 0
    ms from 60 on.

### Key on and off

67. Key on starts the attack, key off starts the release (Y2612 [26], [27]; OV p. 96). If the key goes off during the
    attack, the release starts at once, from the level reached so far (so we read OV p. 96: with a slow attack a short
    note never gets loud).
68. Where the attack starts, if the last note still sounds, and what happens with the phase: **O6**.

### SSG-EG

69. $90 to $9E give the envelope a repeating shape, as the envelope of Yamaha's square wave part (SSG) has (Y2612
    [29]; Y2608 2-5-2). Four bits select one of eight shapes; the shapes are the same as with register $0D of the SSG
    part of the YM2608, where the four bits are called, from bit 3 to bit 0, C, ATT, ALT, HLD (Y2608 3-5; we take the
    names as continue, attack, alternate, hold). The picture of the shapes is lost.
70. **[R]** Set AR to $1F with it. The speed and the levels come from DR, SR and SL; the release works as always
    (Y2612 [29]).
71. **[R]** Sega did not know what the register does and says to write 0 (OV p. 97, 112), so few games can be expected
    to use it. Details: **O18**.

## 9. LFO

72. Bit 3 of $22 switches it on, bits 0 to 2 are the speed (Y2612 [31]; Y2608 2-6). There is one for all six channels
    (Y2608 2-6, block diagram). Frequencies for 8 MHz, the same in Y2608 (both scans; speed 7 only in one) and OV p.
    102:

| Speed | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| Hz at 8 MHz | 3.98 | 5.56 | 6.02 | 6.37 | 6.88 | 9.63 | 48.1 | 72.2 |
| samples for 1/128 turn **[C]** | 109 | 78 | 72 | 68 | 63 | 45 | 9 | 6 |
| Hz at 7.67 MHz **[C]** | 3.82 | 5.33 | 5.78 | 6.12 | 6.61 | 9.25 | 46.2 | 69.4 |

73. **[C]** The second row is found by dividing: 55,556 Hz / frequency / 128 comes within 0.14 of a whole number for
    all eight speeds. With 256 it does not. So a turn has 128 steps, and a divider counts the samples.
74. All manuals call its wave a sine (Y2612 [3], [31]; Y2608 2-6; Y3438 only "oscillator"). Whether it is one:
    **O10**.
75. AMS and PMS set the depth for each channel (OV p. 116, the only readable scan; the pattern checks them; the units
    also Y2612 [31]). Sega: with the LFO off the two have no effect (OV p. 111, 116).

| AMS | 0 | 1 | 2 | 3 |
|---|---|---|---|---|
| dB | 0 | 1.4 | 5.9 | 11.8 |
| steps of 0.09375 dB **[C]** | 0 | 15 | 63 | 126 |

| PMS | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| cents, up and down | 0 | 3.4 | 6.7 | 10 | 14 | 20 | 40 | 80 |
| n **[C]** | 0 | 1 | 2 | 3 | 4 | 6 | 12 | 24 |

76. **[C]** 15, 63 and 126 are 126 shifted right by 3, 1 and 0. A wave from 0 to 126 and back in 128 steps gives them,
    for example 2 x i for step i = 0 to 63 and 2 x (127 - i) for 64 to 127. That it has this shape, and at which end it
    starts, is not written: **O10**.
77. **[C]** The depths of PMS fit a change of the frequency by at most F x n / 512 up and down: that gives 3.4, 6.8,
    10.1, 13.5, 20.2, 40.1 and 79 to 83 cents. How the chip rounds it for each F: **O10**.
78. The pitch change works on the frequency of the whole channel, set by F and block (Y2612 [31]; Y2608 2-6).
79. The volume change is added to TL, so it only makes quieter, and only in operators whose bit "AM on" ($60+, bit 7)
    is set (Y2612 [31], [32]; Y2608 2-6; OV p. 111). In carriers it changes the volume, in modulators the colour.

## 10. Sample channel

80. If bit 7 of $2B is 1, the value in $2A is heard in the place of channel 6; if 0, channel 6 plays FM (OV p. 107).
    The translation of Y2612 [15] has this sentence garbled; its other text ([15], start of 2-1-2) and Y3438 p. 2-49
    agree with Sega.
81. $2A holds 8 bits with an offset: $80 is the middle, $FF the highest, $00 the lowest (Y2612 [15]).
82. Of the registers of channel 6 only L and R ($B6 in the upper half) still count (OV p. 107, SW).
83. There is no buffer and no timer for it. The program writes each sample at the right moment (OV p. 92). Sega's
    sentence that FM cannot be used at the same time is about the work for the program: channels 1 to 5 go on.

## 11. Timers

84. Timer A has 10 bits, NA = $24 x 4 + the two low bits of $25. Timer B has 8 bits, NB = $26 (Y2612 [13]; Y2608 2-8).
    **[R]** $24 first, then $25 (OV p. 99, 103); Yamaha does not ask for an order here.
85. They count up from the number set; at the overflow the flag is set (OV p. 99; Y2612 [14]) and counting goes on
    from the start again (OV p. 105: "keeps cycling").
86. **The documents disagree by a factor of two about the time:**

| | Timer A | Timer B |
|---|---|---|
| Yamaha: clocks (Y2612 [13]; Y2608 2-8) | 72 x (1024 - NA) | 1152 x (256 - NB) |
| Yamaha: one step at 8 MHz | 9 us | 144 us |
| Sega (OV p. 103, 104; SW), us | 18 x (1024 - NA) | 288 x (256 - NB) |
| Sega in clocks, if meant for 8 MHz **[C]** | 144 x (1024 - NA) | 2304 x (256 - NB) |

Yamaha's example fits its formula (9 us shortest, 9216 us longest), Sega's fits Sega's (18.4 ms longest; for B it
prints 73.44 ms, the formula gives 73.73). In both a step of B is 16 steps of A. 144 clocks are one sample, which
speaks for Sega; but Sega also writes that nobody there has used the timers (OV p. 105). **[C]** 72 clocks are 12
operators x 6, one sample of a chip with three channels, as the YM2203 is (Y2608 2-2-1, "OPN mode"): Yamaha's formula
may have been kept from there. A game that takes its tempo from a timer plays at half or double speed if this is wrong:
**O2**.

87. $27 (Y2612 [14]; Y2608 2-8-3; OV p. 105):

| Bits | |
|---|---|
| 0 (A), 1 (B) load | 1: the timer runs, 0: it stands still |
| 2 (A), 3 (B) enable | 1: an overflow sets the flag, 0: the flag stays as it is; the timer runs all the same |
| 4 (A), 5 (B) reset | 1: the flag is cleared; the bit goes back to 0 by itself. 0: no effect |

88. The mode of channel 3 is in the same register, so each write for a timer sets it again.
89. Timer A also drives CSM (fact 53). When exactly a new number or a start works: **O12**.

## 12. Output

90. The converter has 9 bits (Y2612 [2], [3]; Y3438 p. 2-45, 2-48). Yamaha says that this is 54 dB of real range
    (Y2612 [30]; **[C]** 20 x log10(512) = 54.2), though the envelopes have 96 dB.
91. **[B]** So the same settings may sound different from an OPN: loud ones overflow and very quiet ones fall under the
    last step (Y2612 [30]). Whether "overflow" is a limit or a jump to the other sign: **O4**.
92. L and R ($B4+, bits 7 and 6): 1 sends the channel to that side, 0 does not (Y2612, section on output selection
    after [32]; OV p. 115). Both can be on.
93. **[B]** With 0 something may still be heard on that side, depending on the sound (Y2612, the same section). A
    fault of the analog part: **O4**.
94. Two analog outputs, left (MOL) and right (MOR), as source followers (Y2612 [6]). Sega: stereo is heard only at the
    headphones (OV p. 93, 115); so the other output of the console is mono.
95. How the six channels share the converter, in which order, is not told: **O4**. A hint: the YM2413 gives its channels
    to the converter one after the other, without adding them; the analog part behind it does that (Y2413 III-4).

## 13. One sample, put together

A plan for the simple version. All of it is from the facts above; what they leave open is named. There the program does
what stands after "Expected" or "Until then" in section 14, with a comment that names the question, until a source says
otherwise. So two people write the same thing, and it can be changed in one place.

1. Timers: one step of A, and of B each 16th time (O2). Overflow: flag if enabled; in CSM mode key on (O17).
2. LFO: after the number of samples of fact 72 one step of 128 (O10).
3. Each operator: step = F x 2^block / 2, with F changed by the LFO (77); add or subtract detune (45, 46) by the key
   code (43) of the F that was written (O10); times MUL, MUL = 0 halves (O14); add to the 20-bit phase. In channel 3
   with four frequencies each operator with its own F, block and key code (O17).
4. Each operator: move the envelope by its rate (62), in every third sample (O3), and change the phase of the envelope
   (56).
5. Attenuation = envelope + 8 x TL + LFO part if "AM on" (75, 79), in steps of 0.09375 dB, at most 1023.
6. For each channel, in the order S1, S3, S2, S4 (O4): output = sine(phase + modulation), made smaller by the
   attenuation. The modulation is the sum of the last outputs of the modulators by the table (29), so where S2 modulates
   S3 it is the output of the sample before. S1 takes its own last two outputs by FB (32, O4).
7. For each channel: add the carriers, limit, cut to 9 bits (90, O4); channel 6: the sample if $2B bit 7 is set (80,
   O8). Give it to left and right by L and R (92), and add the channels of each side.

### Numbers for a test

All **[C]**, and safe, because they need nothing from "Open" but O14 for the last bit. The clock is given with each.

- F = 1038, block 4, MUL 1, DT 0: step 8304, that is 439.96 Hz at 8 MHz and 421.8 Hz at 7.67 MHz.
- The same with MUL 0: step 4152. With DT 3: key code 18, step 8313. With DT 7: step 8295.
- F = 895, 896, 1023, 1024, 1151, 1152 in block 0: key codes 0, 1, 1, 2, 2, 3.
- AR 31, KS 3, key code 31: 2 x 31 + 31 is more than 63, so rate 63. RR 0, KS 3, key code 0: rate 2.
- Key code 31, KS 0, 1, 2, 3: Rks 3, 7, 15, 31. Key code 18: 2, 4, 9, 18.
- TL 8 halves the output (6 dB); SL 14 is 42 dB, SL 15 is 93 dB.
- LFO speed 7: one turn every 768 samples; speed 0: every 13952.
- A first sound: the sample program of Sega (OV p. 117, 118), which it calls tested. It sets all of channel 1 (ALG 2, FB
  6). $3C, the last column, is S4 in every order that is in question (O1), and has MUL 1 and DT 0. So the note is F 617
  in block 4: step 4936, that is 261.5 Hz at 8 MHz and 250.7 Hz at 7.67 MHz.

## 14. Open

Sorted by how much games depend on it; that order, and words as "many games" and "few games", are estimates. "Expected"
is general knowledge or a guess that these documents do not prove: **it needs a source** before it counts as a fact.
"Until then" is our own choice for the simple version, made only so that it is not left to chance. The community has
measured the chip; the places are the forum SpritesMind (tests on a real console, above all the long thread about the
YM2612 with its measurements of envelope, LFO and SSG-EG), Plutiedev and Sega Retro (register descriptions), and SMS
Power for the sister chips. None could be read here. Some answers are printed in Yamaha's manuals and are only lost in
the scan: then a look at the picture of the page is enough.

**O1. Which operator is in which column of the registers $30 to $9E, and in $A8 to $AE?** All games depend on it.
Sega: in plain order 1, 2, 3, 4. Expected: the columns are S1, S3, S2, S4 (while $28 has S1, S2, S3, S4 in bits 4 to
7), and in channel 3 S1 has $A9/$AD, S2 $AA/$AE, S3 $A8/$AC, S4 $A2/$A6. Needs a source: the pictures of Y2612 page
[16], table 2.1, or Y2608 table 2-2 (what is left of it in the scan shows the numbers in rising order, $90, $94, $98,
$9C, under a heading that is broken); Plutiedev or Sega Retro. A wrong order still makes sounds, but wrong ones. In the
program: one small table in one place.

**O2. Timer steps: 72 or 144 clocks for A, 1152 or 2304 for B?** The tempo of the music of many games. Expected:
Sega's 144 and 2304, so one step of A for each sample. Needs a source: Plutiedev, or any measured time of a timer.

**O3. How a rate becomes a speed.** All sounds. How often does the envelope move, by how much, in what pattern; the
formula of the attack; and is KS = 0 really KC >> 3? Expected: the envelope has 10 bits and one tick for every third
sample; at rate 48 each tick is one step of 0.09375 dB; four rates less halve that, four more double it, up to 60 where
it stays; the rates between take 5, 6 or 7 steps where the first takes 4 (as fact 66), spread evenly over eight turns.
In the attack each step takes away a sixteenth of what is left, rounded up, so that it ends at 0; from rate 62 on the
attack is over at once. Sega's formula for KS = 0 holds. Rates 0 and 1 do not move at all. Needs a source: SpritesMind
(measurements of the envelope); as a check the table of attack and decay times that Yamaha prints for the YM2203, YM2151
or in the English YM2608 manual. The same as a formula, which says no more than the sentences above: in eight ticks a
rate makes m = (4 + rate mod 4) x 2^(rate / 4 - 11) steps, with rate / 4 without its rest, and 61 to 63 as 60; for 48 to
51 that is 8, 10, 12, 14. Until then: after tick t the number of steps made since the start of a counter that all
operators share is the whole part of t x m / 8; and an attack that has n steps in one tick takes away n sixteenths,
rounded up once.

**O4. The arithmetic of an operator and the way out.** All sounds. The manuals give only "sine", 96 dB, 0.75 dB for TL,
9 bits. Missing: how wide the sine and the power table are and how they are rounded, how many bits an operator has, how
far it shifts the phase of the next, what S1 feeds back, where the sum of the carriers is limited, how it is cut to 9
bits and whether that happens before or after the carriers are added, the order in time. Expected: the sine is kept as a
logarithm, for a quarter of a turn in 256 entries: -log2(sin((i + 1/2) x pi / 512)) in 1/256; the upper 10 of the 20
bits of the phase select it; the attenuation is added to it (4 units for one envelope step, because 0.09375 dB is 1/64
of a halving of 6 dB); a power table of 256 entries, 2^-x, turns it back; the result has 14 bits with its sign. A full
modulator shifts the phase by 4 turns each way (output / 2 in units of 1/1024 turn). S1 feeds back the sum of its last
two outputs, shifted right by 10 - FB; that gives exactly the table of fact 32 **[C]**. The sum of the carriers is
limited to 14 bits, then the lowest 5 bits are cut. The operators are calculated in the order S1, S3, S2, S4, so that
some modulators work with the output of the sample before. The converter gives the channels one after the other; the
YM2612, but not the YM3438, has a jump around zero there that makes quiet sounds louder and rougher, and is the reason
of fact 93. Until then: both tables rounded to the nearest whole number, the power table as 8191 x 2^(-x / 256) for x =
0 to 255 and then shifted right by the whole halvings, and no jump. Needs a source: SpritesMind; for the two tables the
measurements of the opened OPL chips by Gambrell and Niemitalo.

**O5. The clock of the chip in the console.** All pitches. Expected: the clock of the 68000 (master clock / 7) for
NTSC and PAL. Needs a source: Sega Retro, a circuit diagram; `machine.md` has the clocks.

**O6. Key on.** All sounds. Expected: the phase of the operator starts again at 0; the attack starts from the
attenuation that is just there, not from silence; a key on for an operator that is already on does nothing, so a new
note needs key off first; after key off the phase goes on. Also: does a key off and on between two samples count?
Needs a source: SpritesMind, Plutiedev.

**O7. Writing $A4 and $A0.** Pitch slides in many games. Expected: $A4 is only held, and works together with the next
write to $A0; there is one such place for all six channels, and a second one for $AC to $AE. Needs a source:
Plutiedev, SpritesMind.

**O8. The sample channel.** All games with samples, for loudness. How is the 8-bit value put into the 9 bits
(expected: value - $80, times two, so a full sample is as loud as a full channel)? At what moment of a round is $2A
taken? Does channel 6 go on unheard (expected: yes)? Needs a source: SpritesMind.

**O9. How loud is it against the PSG?** All games. In no document. Needs a source: measurements of consoles, and they
differ between models (Sega Retro, SpritesMind).

**O10. The LFO.** Vibrato and tremolo, in many games. Expected: for the volume a triangle, not a sine, 0 to 126 and back
in 128 steps; for the pitch 32 steps in a turn, eight for each quarter, near to a sine, with the change calculated from
the upper seven bits of F by shifting and adding, not with an exact product; off means that it stands at 0. Whether the
key code comes from the changed F or from the written one, and where in its turn the LFO starts, is open too. Until
then: both start at step 0 of their turn, the volume with the wave of fact 76; the pitch, for step p = 0 to 31 (the step
of 128, divided by 4), with F + F x n x s / 4096, where s = 8 x sin(2 pi x p / 32) rounded to the nearest whole number,
and the change is cut towards 0 (so its largest value is that of fact 77); the key code from the written F; no effect
while the LFO is off. Needs a source: SpritesMind (LFO tables).

**O11. Busy.** Some games wait for it, a few read it at the wrong address. How long is it 1 (Yamaha only says that
waits of 83 and 47 clocks are enough)? What is read in bits 6 to 2, and at $4001 to $4003? Is a write while busy lost,
or does it replace the one before? Is it set by a register number too (Y2608 5-3 speaks only of data)? Expected: the
wrong addresses give something left over from before, which fades to 0. Until then: busy for 83 or 47 clocks
after data, by the groups of fact 15, not after a number; bits 6 to 2 are 0; $4001 to $4003 read 0; a write while
busy works like any other. Needs a source: SpritesMind.

**O12. Details of the timers.** The tempo of a few games. Expected: writing load 1 where it was 0 sets the counter to
NA; writing 1 again does nothing; a new NA is used at the next overflow; load 0 stops and does not clear the flag; the
divider by 16 of B runs always, so the first period of B can be shorter by up to one step. Needs a source:
SpritesMind, Plutiedev.

**O13. Values after a reset.** Games that do not set everything. "Initialized" is all that is said. A hint: in the
YM2413 a reset sets all registers to 0 (Y2413 III-1). Expected: all registers 0, but L and R of all channels on; the
envelopes silent, in release. Needs a source: SpritesMind.

**O14. The rounding of the step.** All sounds, but little to hear. Expected: F x 2^block is shifted right by one and
the lost bit is cut; the detune is added before MUL; the step has 17 bits before MUL, so that a negative result at
very low notes becomes a very high frequency; for MUL = 0 the result is halved and cut. Needs a source: SpritesMind.

**O15. Which chip?** The first consoles have a YM2612, later ones the FM part of the YM3438 in a larger chip. Expected
differences: no jump around zero (O4), and the status can be read at all four addresses. The simple version needs a
decision. Until then: no jump, and the status only at $4000 (O11); a game that reads it elsewhere then never waits, and
no write is lost. Needs a source: Sega Retro for the models.

**O16. The analog filter behind the chip.** All sounds, a matter of taste. Not in these documents. Needs a source:
circuit diagrams and measurements (Sega Retro).

**O17. Channel 3.** A few games. Does each operator use its own key code (expected: yes)? What does 1 1 do (expected:
the same as 1 0)? CSM: which operators get the key (expected: all four, with the state of $28 or-ed to it), for how
long (expected: one sample)? Needs a source: SpritesMind.

**O18. SSG-EG.** A small number of games. Expected from the names of the bits: bit 3 switches it on (0: the normal
envelope). Then:

| Bits 2 1 0 (ATT ALT HLD) | Volume |
|---|---|
| 0 0 0 | falls, again and again |
| 0 0 1 | falls once, then silent |
| 0 1 0 | falls, rises, falls ... |
| 0 1 1 | falls once, then loud |
| 1 0 0 | rises, again and again |
| 1 0 1 | rises once, then loud |
| 1 1 0 | rises, falls, rises ... |
| 1 1 1 | rises once, then silent |

Expected too: the decays run four times as fast, a run ends at half of the range (48 dB), the phase of the sine starts
again when the shape repeats without changing direction, and with ATT the value is turned over at the output, not in
the envelope. Needs a source: SpritesMind (measurements of SSG-EG); the shapes: the picture on page [29] of Y2612 or
page 31 of Y2608.

**O19. Addresses that are not listed.** Few games. Does $4004 to $5FFF repeat the four ports (expected: yes)? Is there
one place for the register number or two, and does data written to $4003 after a number written to $4000 go somewhere
(expected: one place, which also remembers the half)? What do $28 with channel 3 or 7, and registers with 3, 7, $B, $F
at the end do (expected: nothing)? Needs a source: Plutiedev, SpritesMind.

**O20. Detune for KC 24 to 31.** Only very high notes. The formula of fact 46 gives values; does the growth go on to KC
31, or stop before? Expected: it stops at KC 28, and 29 to 31 have the same values as 28. Needs a source: the picture of
table 2-6 in the YM2608 manual, or of table 2.4 on page [25] of the YM2612 manual. It is one look at a page.

**O21. When does a write work within a sample?** Hardly to hear, except for samples in $2A. Expected: at the turn of
the operator or channel concerned, up to one sample later. The simple version can take a write at the start of the
next sample. Needs a source: SpritesMind.

**O22. The test registers $21 and $2C.** No known game. Expected: they stop or show parts of the chip. The simple
version ignores them.
