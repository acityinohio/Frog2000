# The FM sound chip YM2612: facts

What the documents say about the sound chip of the Genesis, in our own words, for writing `fm.c` and for checking it.
No source of an emulator was read for it. The documents were read as text from a scanner, which breaks digits, tables
and pictures. Where a number was read twice, or fits a calculation, that is said; where not, it has a **(?)**.

Marks: **[B]** behaviour of the chip. **[R]** a rule for programmers; what happens if it is broken is not told.
**[C]** calculated here from facts of the documents. **O7** and so on: the question with that number in the last
section, "Open". Bits are numbered from 0 (lowest). `$` is hexadecimal. "Clock" is one clock of the chip.

Facts 96 to 133 came later, from what the community found out. They stand at the end of their sections, and each
says what it rests on: **[M]** measured on a console or on the chip, by the person named; **[P]** read from a
photograph of the opened chip; **[S]** somebody says so, without telling how he knows. Where one of them settles an
older fact, that one points to it.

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
| p=5718 ... | Forum SpritesMind (gendev.spritesmind.net), thread "New Documentation: An authoritative reference on the YM2612", by the number of the post. Nemesis measured with test programs, an oscilloscope and by reading the chip's output through its test registers; p=7696 (February 2009) corrects p=5718. Others: Eke, TmEE, HardWareMan, GManiac. Read as reports of the pages, without the program code in them |
| Sauraen | in the same thread, p=27098, p=30087, p=30937 (2015 to 2017): photographs of an opened YM2203 and YM2612, and measurements at a YM3438 through its test registers |
| Kabuto | Kabuto, hardware notes (mirror at Plutiedev): measurements at several consoles |
| PLU | Plutiedev (Sik), "YM2612 register reference" and "Common YM2612 operations" |
| OPL | Olli Niemitalo and Matthew Gambrell, report on the opened YM3812 and YMF262, 18 April 2008: the two tables in Yamaha's chips |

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
96. **[M, P]** The order in time: S1 of channels 1 to 6, then S3 of all six, then S2, then S4 (Sauraen, read out of a
    YM3438, p=30087). What an operator gives is ready 12 of the 24 places after it was begun, that is two operators
    later, and not before (Sauraen, photograph, p=27098). What follows from it: fact 105.

## 2. Clock and sample rate

5. **[C]** One sample takes 144 clocks: the frequency formula (fact 37) has the factor 144, and 8 MHz / 144 = 55,556
   Hz is the 55.5 kHz that Y2612 [3] and Y2608 1-1 name. 144 = 24 operators x 6 clocks; Y2608 2-2-1 gives the 6 as the
   divider that is set after a reset there. The YM2612 has no register for this divider.
6. Yamaha's numbers in hertz and seconds are all for a clock of 8 MHz (Y2612 [2]).
7. **[C]** If the chip runs with the clock of the 68000 (OV p. 72: 7.67 MHz for NTSC, 7.60 MHz for PAL; that the chip
   gets this clock: fact 97), the sample rate is 53.26 kHz for NTSC and 52.78 kHz for PAL. Everything
   that the manuals give in hertz is then lower by 4.1 % and 5 %.
97. The chip has the clock of the 68000, master clock / 7 (PLU, with the frequencies; Nemesis' PAL console had 7.61
    MHz and a sample rate of that / 144, p=5718 **[M]**). **[C]** One sample is 144 x 7 = **1008 master clocks**:
    53,267 Hz for NTSC, 52,781 Hz for PAL.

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
   with one number (Y2612 [8]; Y2608 1-5). Both halves have one place for it: fact 98.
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
| 7 | busy: 1 while the last write is being taken in (fact 99) |
| 6-2 | not used (value: **O11**) |
| 1 | flag of timer B |
| 0 | flag of timer A |

(OV p. 99; bit 1 and 0 also Y2608 5-3; Y2612 [13] names the two bits.)

13. OV p. 99 and SW say that the status can be read at all four addresses. TB11 corrects that: only $4000 (A1 = A0 =
    0) is right. **[B]** At $4001 the YM2612 puts nothing defined on the bus; it was then read as "not busy", and
    games lost their sound. Which chip does so: fact 99.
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

16. The only reason given is the way the chip handles data inside (Y2612 [8]; Y2608 1-5). **[C]** That a write is
    first held and reaches its register later is our conclusion from it; no manual says so. 144 clocks are one round
    over all 24 operators, so 83 is less than a round. How long the busy flag really lasts: fact 99.
98. **[M]** There is one place for the register number, with 9 bits: the number and the half ($4000 or $4002). A
    data write goes there, whether it comes to $4001 or $4003. Number to $4000, data to $4003: that is a register of
    the lower half (Nemesis, tried on a Mega Drive 1 and 2, p=7696).
99. **[M]** Busy (Eke, 2 April 2017, p=30937; a first console with a YM2612 and a Mega Drive 2 with the chip in one
    part with others): only a data write sets it, not a register number. It lasts 32 internal clocks, that is **192
    clocks** or 1344 master clocks, for every register the same, on both consoles; he also tried 24, 30 and 48,
    which did not fit. The YM2612 shows the status only at $4000, the later chip at all four addresses.
100. **[M]** The registers from $30 on lie in memory that turns round all the time, and a write has to wait until
    its place comes by. So after data one has to wait about half a sample (Kabuto). One write for each sample loses
    none (TmEE, p=30937).

### Interrupt and reset

17. The chip has an interrupt pin, low while a timer flag is set (Y2612 [6], [14]). In the Genesis it does nothing:
    Sega says that the timers make no interrupt and have to be read (OV p. 93), and the Z80 gets only the vertical
    interrupt (OV p. 90).
18. **[B]** The reset line of the Z80 ($A11200) also resets this chip (OV p. 91; SW p. 2). The reset "initializes the
    internal registers" (Y2612 [6]; Y3438 p. 2-47); their values: **O13**. That it resets the chip and not the PSG
    also Plutiedev, cartridge slot, /VRES. **[R]** Sega's sample for power on does not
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
22. $30 to $9E: register = base + channel (0, 1, 2) + 4 x column (0 to 3). Numbers that end with 3, 7, $B or $F do
    not exist (Y3438 p. 2-49; Y2608 1-5). Sega says columns 0, 1, 2, 3 are operators 1, 2, 3, 4 (OV p. 100). Yamaha
    has a table for this (Y2612 [16] table 2.1; Y2608 table 2-2) that cannot be read in the scans. **Sega is wrong
    here: fact 101.**
23. $A0 to $B6: register = base + channel (0, 1, 2).
24. **[R]** $21 and $2C are for tests in the factory and stay 0 (Y3438 p. 2-50; Y2612 [12], [15]).
25. $29, $2D to $2F of the YM2608 (three or six channels, interrupt enable, divider) are in none of the documents
    about the YM2612 and YM3438. OV p. 100 shows an empty row for $29.
101. The columns 0, 1, 2, 3 of $30 to $9E are the operators **S1, S3, S2, S4**: $30 S1, $34 S3, $38 S2, $3C S4 (PLU,
    tables for each register). It names them as Yamaha's data sheet of the YM3438 does. The operators in $28 (fact
    26) go in plain order.
133. **[M, P]** What the test registers do (Sauraen, p=27098, p=30087, mostly at a YM3438). $21: bits 6, 7 and 0 let
    the outputs of the operators be read in place of the status, bit 1 speeds up the LFO. $2C: bit 7 makes a pin an
    output, bit 6 belongs to it, bit 4 chooses operators or channels for reading; bit 3 is the ninth, lowest bit of
    the sample channel; with bit 5 the sample channel takes the time of other channels, too: Kabuto measured about 5
    times the loudness on a Mega Drive 2 and 30 times on a first one. TmEE saw a bit of $2C that stops all envelopes
    (p=16574, a YMF276). Shinobi III writes rubbish there (TmEE). Here all of them do nothing.

### Key on and off, $28

26. One write sets all four operators of one channel: bits 4 to 7 are S1 to S4, 1 is on, 0 is off (Y2612 [15]; Y2608
    2-2-1; OV p. 106). $28 is in the lower half only, also for channels 4 to 6.
27. The channel (OV p. 107; Y2612 [15]): 0, 1, 2 are channels 1, 2, 3; 4, 5, 6 are channels 4, 5, 6. 3 and 7 are not
    listed (**O19**; the test there: nothing). Both tables are damaged; what is left of them fits, and Sega's sample
    switches all channels off with values up to 6 (OV p. 117).
28. The operators of one channel may be switched at different times (OV p. 93, 106).
102. Bits 4 to 7 are S1, S2, S3, S4 (PLU). An operator whose bit stays the same goes on undisturbed; only the change
    from 0 to 1 starts the attack, and from 1 to 0 the release (PLU).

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
    operator can shift the phase of another: fact 104.
103. The arithmetic of one operator. **[P]** It adds in logarithms and turns the sum back (Sauraen, p=27098). The
    tables are those of the OPL chips, whose formulas are known (OPL): a quarter of the sine, for i = 0 to 255:
    round(-log2(sin((i + 1/2) x pi / 512)) x 256); and the power table, for i = 0 to 255: round((2^(i/256) - 1) x
    1024), to which 1024 is added. **[C]** So: the upper 10 bits of the phase choose the sine: bit 9 is the sign,
    bit 8 mirrors the place, 8 bits are the place in the table. The attenuation in steps of 0.09375 dB (10 bits)
    times 4 is added; that makes a loss of 256 for each halving. The result is (1024 + power[255 - lower 8 bits of
    the loss]) x 4, shifted right by the rest of the loss, then the sign: **14 bits with the sign**, at most 8168.
    **[M]** That the tables are the same in this chip fits three outputs that Nemesis names (p=7696): $1FE8 = 8168
    is the loudest, $21 is the last one of a release with SSG-EG, $1F another at the end of a run. **[C]** These
    formulas give just that for the attenuations 0, $1FC and $200 or $201, the ones that belong to these moments.
    That an operator gives 14 bits he also measured directly (p=6021). The width fits the photograph: 11 bits from
    the sine, the attenuation added to the upper 10 of 12 bits, 10 bits from the power table (Sauraen).
104. **[P]** The modulation is an adder of 10 bits in front of the sine (Sauraen, p=27098): 1024 are a full turn,
    and what is over is lost. **[S]** The outputs of the modulators, 14 bits each, are added, and the sum is shifted
    right by 1 (GManiac, p=18777, about his own program; for the feedback he names "special tests", without saying
    how). So a full modulator shifts by 4 turns each way. S1 feeds back the sum of its last two outputs (GManiac).
    **[C]** Shifted right by 10 - FB, that gives exactly Yamaha's table of fact 32: the feedback is safe. For the
    shift between two operators there is no such table, see **O23**. What fits it: two modulators sound like one at
    twice the level (TmEE, p=15664).
105. **[P]** Which output a modulated operator sees (Sauraen, 3 October 2015, p=27098, from a summary of the page):
    S2 sees S1 of the same sample; S3 sees S1 and S2 of the sample **before**; S4 sees S1 and S3 of the same sample,
    but S2 of the one before; S1 sees its own last two. **[C]** That is just what fact 96 gives: order S1, S3, S2,
    S4, each ready two places later. So the two readings support each other. Calculated in the order S3, S1, S4, S2,
    each finds the right one in place.

## 6. Phase and frequency

34. A phase generator for each operator adds an amount to a phase once for each sample; the phase is the place in the
    sine table (Y2612 [17], [23]; Y2413 III-2).
35. The amount comes from F (11 bits), the block (3 bits, the octave), DT and MUL (Y2608 2-4). F and block are the
    same for all operators of a channel, DT and MUL belong to the operator.
36. **[R]** Write $A4 (block and upper bits) first and $A0 second (Y2612 [23]; Y2608 2-4-1; OV p. 114). What the chip
    does between the two writes: fact 108.
37. The formula of the manuals (Y2612 [23]; Y2608 2-4-1): F = (144 x note x 2^20 / clock) / 2^(block - 1). In the
    scans the exponents are damaged; the example settles them: 440 Hz, 8 MHz, block 4 gives 1038.1, which is what
    comes out.
38. **[C]** Solved for the chip: the phase has 20 bits for one turn and grows for each sample by **step = F x 2^block
    / 2**; the frequency is step x clock / (144 x 2^20). For block 0 the half of an odd F is lost: fact 106.
39. MUL multiplies: 0 means x 1/2, 1 to 15 mean x 1 to x 15 (OV p. 108; Y2608 2-4-2).
40. DT adds a small fixed amount that depends on DT and on the key code (Y2608 2-4-3; Y2612 [25]). Bit 2 of DT is the
    sign (0 plus, 1 minus), bits 0 and 1 the size: 0 and 4 change nothing, 1, 2, 3 raise and 5, 6, 7 lower (OV p. 108,
    109; Y2612 [25]).
41. **[C]** Yamaha prints the amount in hertz for 8 MHz, as 0.053, 0.106, 0.159 and so on. One unit of the 20-bit
    phase is 8 MHz / 144 / 2^20 = 0.05298 Hz, and all printed values are whole multiples of it within the last digit.
    So the table is a table of small whole numbers that are added to the step, independent of the clock.
42. Sega describes DT as a factor (1 + n x E) on the frequency after MUL (OV p. 108, 109). That fits an amount that is
    added **before** the multiplication: fact 106.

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

46. **[C]** All 72 values are the whole part of **2^(KC / 8 + c)**, with c = -1/2 for size 1, 1/2 for size 2 and 1
    for size 3. So the amount doubles every two octaves, and the columns are one curve, shifted. The formula was
    found from the table; no manual prints it. The rows KC 24 to 31 (blocks 6 and 7) cannot be read in either scan.
    By the formula **(?)** they are:

| KC | 24 | 25 | 26 | 27 | 28 | 29 | 30 | 31 |
|---|---|---|---|---|---|---|---|---|
| size 1 | 5 | 6 | 6 | 7 | 8 | 8 | 9 | 10 |
| size 2 | 11 | 12 | 13 | 14 | 16 | 17 | 19 | 20 |
| size 3 | 16 | 17 | 19 | 20 | 22 | 24 | 26 | 29 |

Whether the growth really goes on to the end: **O20**.

106. **[M]** The steps from F to the phase (Nemesis, p=8908): F with 11 bits; the change by the LFO is added;
    shifted by the block to 17 bits; the detune is added or subtracted, still 17 bits; multiplied by MUL to 20 bits;
    added to the phase of 20 bits. **[P]** The photograph has the adder for the detune with 17 bits and no way out
    for a carry (Sauraen, p=30937). So a detune under 0 becomes a very high frequency. **[C]** F x 2^7 / 2 just fits
    17 bits, so in block 0 the lowest bit is cut.
107. **[P]** The key code is made from block and F as they were written, before the LFO changes F, and it is made
    for each operator when its turn comes; the same five bits go to the detune and to the envelope (Sauraen,
    p=30937, from a summary of the page). **[C]** So in the modes of channel 3 each operator has its own key code,
    for DT and for the rates.
108. **[M]** What is written to $A4 to $A6 is only held; it works with the next write to $A0 to $A2 of its channel
    (Nemesis, test program with a tone, p=9175; also PLU). $A0 of channel 3 does not let a value held for channel 2
    work on channel 2. Whether there is one such place for all channels: **O7**.

### Notes

47. **[C]** Sega's list of twelve numbers for an octave (OV p. 114: 617, 653, 692, 733, 777, 823, 872, 924, 979, 1037,
    1099, 1164) runs from C to B and is right for 8 MHz: 1037 is A, and none is off by more than 3 cents. On the
    Genesis a game that uses it sounds 4.1 % (0.7 of a semitone) lower. That is how the machine sounds, and nothing to
    correct.

## 7. Channel 3: four frequencies, and CSM

48. Bits 7 and 6 of $27. Yamaha (Y2612 [14]; Y2608 2-8-4) and Sega (OV p. 104) disagree:

| Bits 7 6 | Yamaha | Sega |
|---|---|---|
| 0 0 | normal | normal |
| 0 1 | CSM: four frequencies, and timer A does key on and off | special: four frequencies |
| 1 0 | effect: four frequencies | illegal |
| 1 1 | not listed | illegal |

Settled by fact 110, a measurement: 0 1 is what Sega calls special, and **1 0 is CSM**. Why Yamaha's table has it the
other way round is not known.

49. In these modes the operators of channel 3 have a block and an F each. One uses the normal $A2 and $A6 of the lower
    half, the others $A8 to $AA with $AC to $AE. In normal mode $A8 to $AE do nothing (Y2612 [16]; Y2608 2-2-2).
50. Which is which, by Sega (OV p. 101, 105, 113): S1 $A2/$A6, S2 $A8/$AC, S3 $A9/$AD, S4 $AA/$AE. (OV p. 113 has "A7"
    once in place of $A2, a slip.) Sega's order is wrong: fact 109.
51. **[R]** $AC to $AE before $A8 to $AA, as in fact 36.
52. Only the frequency is named as different (Y2612 [14], [16]; OV p. 105), so DT, MUL, envelope, algorithm and
    feedback stay as in the normal mode. Each operator then also takes its own key code: fact 107.
53. CSM was made for speech: the timer A overflows and gives a key on and off (Y2612 [14]; Y2608 2-8-4). How: fact
    111.
54. Sega writes several times that channel 6 has the four frequencies too (OV p. 92, 95, 104). No document of Yamaha
    says so, and there is no mode bit and no register for it. Treat it as a mistake.
109. Which register belongs to which operator of channel 3 (PLU): **S1 $A9/$AD, S2 $AA/$AE, S3 $A8/$AC, S4 $A2/$A6**.
110. **[M]** The key of CSM works only if bits 7 and 6 of $27 are 1 0 (Nemesis, p=7696; PLU has the same table: 0 1
    special, 1 0 CSM). **[C]** 1 1 then gives four frequencies without CSM.
111. **[M]** CSM (Nemesis, p=7696): an overflow of timer A sets a key flag; the next sample looks at it and clears
    it. The key of an operator is this flag or the bit of $28; an attack or a release starts when that changes from
    one sample to the next. So the key is on for one sample, and with the shortest time ($3FF) it stays on. If CSM
    is switched off, its key goes at once. (His sentence that the key off may come later, with a register write, was
    not understood: O17.)

## 8. Envelope

55. The envelope is an attenuation in decibels: 0 dB is loudest, 96 dB silent (Y2612 [26], [30]; Y2608 2-5).
56. Four phases (Y2612 [26], [27]; Y2608 2-5-1; Y2413 III-3):

| Phase | Rate | From | Until | Shape |
|---|---|---|---|---|
| attack | AR | key on | 0 dB | exponential: fast first, then slower |
| decay | DR | 0 dB | the sustain level | straight line in dB |
| sustain | SR | the sustain level | key off | straight line in dB |
| release | RR | key off, from any phase | 96 dB | straight line in dB |

57. The attack ends exactly when 0 dB is reached, and the decay when the sustain level is reached (Y2413 III-3, for
    the sister chip; Y2608 2-5-1 describes the phases in the same way, its picture is lost).
58. SL: bits 3 to 0 are 24, 12, 6 and 3 dB; so 3 dB for each step. All bits set is a special case: 93 dB in place of
    45 (Y2608 2-5-1 and table 2-7; Y2612 [27]). Only 24, 12 and the 93 can be read, each in one scan; 6 and 3
    follow. SL = 0: there is no decay phase to hear, the sustain rate works from 0 dB on. Sega disagrees: SL times 8
    is to be compared with TL (OV p. 112), which would be 6 dB for each step. By Yamaha's numbers it is times 4, and
    they count (Nemesis measured the same: steps of $20 of the envelope, p=7696).
59. AR = 0: the envelope does not start, the operator stays silent. DR = 0: it stays at 0 dB. SR = 0: it stays at the
    sustain level (Y2612 [26], [27]; Y2608 2-5-1).
60. TL is added to the envelope: 0.75 dB for each step, 0 to 95.25 dB; the manuals say 96 dB for $7F (Y2612 [30];
    Y2608 2-5-3; OV p. 109).
61. **[C]** One step of the envelope is probably 96 dB / 1024 = 0.09375 dB (10 bits): the three LFO depths (fact 75)
    are whole multiples of it. Then TL counts 8 steps, SL 32 (and SL 15 is at 992). No manual names the width;
    Nemesis measured it: 10 bits, $20 are 3 dB (p=5718).

### Rates

62. Each phase has a rate from 0 to 63 (Y2612 [28]; Y2608 2-5-1): **rate = 2 x R + Rks**, at most 63. If R is 0, the
    rate is 0. R is AR, DR or SR. For the release R = 2 x RR + 1, so it is never 0.
63. Rks makes high notes shorter: **Rks = KC >> (3 - KS)**, rounded down (OV p. 110: KC / 8, / 4, / 2, / 1 for KS 0,
    1, 2, 3). Yamaha has a table (Y2612 table 2.6; Y2608 table 2-8). The few numbers of it that can be read fit: 15 as
    the end of the row for KS 2, and 17 to 22, 30 and 31 from the row for KS 3, where Rks is KC itself.
64. A disagreement: Yamaha's text says that KS = 0 has no effect (Y2612 [27]; Y2608 2-5-1); by Sega's formula it adds
    0 to 3, and Sega says that in words too (OV p. 110). Nemesis takes Rks from Yamaha's table
    and names no exception (p=5718); PLU says that 0 does nothing. Here the formula is used: **O3**.
65. A larger rate is faster (all). How rates turn into steps and time is not in any of these documents for this
    family; the community measured it: facts 112 to 116.
66. A hint from the sister chip, which has rates of 0 to 63 too (Y2413 III-1-5, table of times, at 3.58 MHz): four
    rates more are twice as fast, and the rates between go as 4 : 5 : 6 : 7. Its decay by 48 dB takes 2.55, 2.05,
    1.71, 1.47 ms at 56 to 59 (two damaged digits settled by this rule) and 1.27 ms at all of 60 to 63, so the last
    four are equal. Its attack is much shorter than its decay at the same rate (0.28 ms against 2.55 ms at 56), and 0
    ms from 60 on.

### Key on and off

67. Key on starts the attack, key off starts the release (Y2612 [26], [27]; OV p. 96). If the key goes off during the
    attack, the release starts at once, from the level reached so far (so we read OV p. 96: with a slow attack a short
    note never gets loud).
68. Where the attack starts, if the last note still sounds, and what happens with the phase: fact 118.

### Steps of the envelope

All of this Nemesis measured (p=5718, corrected in p=7696), except where another name stands.

112. **[M]** The envelopes move once in **three samples**. (Earlier he had 351 clocks for it in place of 432.) One
    counter that never stops counts these ticks for all operators, with at least 14 bits.
113. **[M]** How often: at rate r an envelope moves in every tick whose number can be divided by 2^s, where s = 11 -
    r / 4 (without the rest) for rates under 48 and 0 from there on.
114. **[M]** How far: his table 2 has eight numbers for each rate; the number is chosen by (tick / 2^s) mod 8. As a
    rule **[C]**, with q = r mod 4:

| Rate | Steps in eight turns |
|---|---|
| 0, 1 | none (1 never occurs) |
| 2 to 5 | 0 1 0 1 0 1 0 1 |
| 6, 7 | 0 1 1 1 0 1 1 1 |
| 8 to 47, q = 0, 1, 2, 3 | 0 1 0 1 0 1 0 1; 0 1 0 1 1 1 0 1; 0 1 1 1 0 1 1 1; 0 1 1 1 1 1 1 1 |
| 48 to 51, q = 0, 1, 2, 3 | 1 1 1 1 1 1 1 1; 1 1 1 2 1 1 1 2; 1 2 1 2 1 2 1 2; 1 2 2 2 1 2 2 2 |
| 52 to 55, 56 to 59 | twice and four times the row above |
| 60 to 63 | 8 in every tick |

    In eight turns that is 4, 5, 6 or 7 steps where fact 66 has 4 : 5 : 6 : 7. The fastest decay takes 128 ticks,
    384 samples. (PLU says 128 samples for the fastest release: it may have taken a tick for a sample.)
115. **[M]** Decay, sustain and release add n steps, up to 1023. The attack makes the level a smaller:
    **a = a + ((not a) x n >> 4)**, where "not a" is -(a + 1) and the shift rounds down. So n sixteenths of a + 1 go,
    rounded up once, and it ends at 0. At rate 60 that is ten steps from 1023 to 0, as he says.
116. **[M]** If the rate of the attack is 62 or 63 when it begins, the level is 0 at once, without waiting for a
    tick. If the rate only becomes 62 or 63 on the way, the attack stands still until the rate is lower again or the
    key goes off.
117. **[M]** The rate is worked out anew at every tick, so a new AR, DR, SR, RR or KS works at once; so do TL, DT,
    MUL, AMS, PMS, L, R, block and F. The decay ends when the level has reached SL or passed it; it is not put back
    to SL, and sustain begins with the next tick. After that SL does not matter any more. **[C]** SL = 0 goes from
    the attack to the sustain phase without a step of the decay rate: he does not say so, but Yamaha does (fact 58).
118. **[M]** Key on sets the phase of the operator to 0. **[S]** The attack starts from the level that is there: he
    first thought it was cleared, then that it is not (p=5718), and the formula of fact 115 needs no clearing. Keys
    are looked at once in each sample, not only in the ticks. So off and on again between two samples is not seen.
119. SL 15: by Yamaha 93 dB, that is $3E0 (fact 58); Nemesis writes $3FF (p=7696). Here: $3E0. **[C]** It cannot
    be heard: by fact 103 an operator gives 0 at both, in a carrier as in a modulator. Only the next attack starts
    31 of 1024 steps lower.

### SSG-EG

69. $90 to $9E give the envelope a repeating shape, as the envelope of Yamaha's square wave part (SSG) has (Y2612
    [29]; Y2608 2-5-2). Four bits select one of eight shapes; the shapes are the same as with register $0D of the SSG
    part of the YM2608, where the four bits are called, from bit 3 to bit 0, C, ATT, ALT, HLD (Y2608 3-5; we take the
    names as continue, attack, alternate, hold). The picture of the shapes is lost.
70. **[R]** Set AR to $1F with it. The speed and the levels come from DR, SR and SL; the release works as always
    (Y2612 [29]).
71. **[R]** Sega did not know what the register does and says to write 0 (OV p. 97, 112), so few games can be expected
    to use it. Details: facts 120 to 123.

All **[M]** by Nemesis (p=7696), who compared a recording of a console with his calculation:

120. With bit 3 set, decay, sustain and release go **four times** as far in each step (not six times, as in p=5718),
    as long as the level is under $200 (48 dB). From $200 on the level does not move by itself any more. The attack
    is as always.
121. The volume can be turned over: then ($200 - level), 10 bits of it, is used in place of the level, before TL and
    the LFO are added ($001 gives $1FF, $110 gives $0F0, $250 gives $3B0). It is turned over if exactly one of these
    is 1: bit 2 of the register (ATT) and a flag that each key on clears. A new ATT works at once. It is never
    turned over in the release.
122. When the level is $200 or more, the chip does this in **every sample**, before the tick of the envelope and
    before the output, so one sample at $200 is still heard:
    a. If bit 1 (ALT) is set, the flag changes. With bit 0 (HLD) set, too, it changes only once.
    b. If ALT and HLD are both 0, the phase of the operator is held at 0.
    c. If HLD is 0 and the operator is in decay or sustain, a new attack begins. With AR 31 the level is 0 at once.
       The level is not put to $200 before.
    d. Else, if it is not in the attack and not turned over, the level becomes $3FF: silent. (A release at the
       slowest steps goes from $21 to 0; he read that from the chip.) If it is turned over and held, it stays loud.

    With a slow attack and ALT the flag changes in every sample until the level is under $200, which is heard as
    noise, and not the same each time.

    **[C]** A fast run may pass $200. With the rates 49 to 51, 53 to 55 and 57 to 59 the steps are not all alike, and
    it depends on the place of the counter (114) if one of them ends at $200 or up to $10 behind it. Turned over, $208
    is $3F8. So a shape that is held loud is silent in some of the notes with such a rate, by chance.
123. Key off while the volume is turned over: the level becomes $200 - level, so the release goes on from what is
    heard. **[C]** The eight shapes of O18 all follow from these rules.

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
74. All manuals call its wave a sine (Y2612 [3], [31]; Y2608 2-6; Y3438 only "oscillator"). For the volume it is a
    triangle: fact 124.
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
    for example 2 x i for step i = 0 to 63 and 2 x (127 - i) for 64 to 127. It starts at the other end: fact 124.
77. **[C]** The depths of PMS fit a change of the frequency by at most F x n / 512 up and down: that gives 3.4, 6.8,
    10.1, 13.5, 20.2, 40.1 and 79 to 83 cents. How the chip calculates it: fact 125.
78. The pitch change works on the frequency of the whole channel, set by F and block (Y2612 [31]; Y2608 2-6).
79. The volume change is added to TL, so it only makes quieter, and only in operators whose bit "AM on" ($60+, bit 7)
    is set (Y2612 [31], [32]; Y2608 2-6; OV p. 111). In carriers it changes the volume, in modulators the colour.
124. The volume. **[P]** A counter of 7 bits; the envelope gets its bits 1 to 6 (Sauraen, p=30937). **[S]** The wave
    is a triangle that starts at its highest attenuation: 126 at step 0, down to 0 at 63, 0 at 64, up to 126 at 127
    (Nemesis, a comment in his program, p=15664. It does not say how he knows; elsewhere, p=18777, he writes that all
    parts of that program were tried on a console and that its comments say which. Eke says the same of his own
    program, and TmEE had to turn the wave over in his to get California Games right: beliefs, not measurements).
    With the LFO off the counter stands at 0, so an operator with "AM on" is then quieter by the full depth of AMS
    (Nemesis, the same comment). Sega says that AMS does nothing then (fact 75). Here: as Nemesis; **O10**.
125. The pitch. **[P]** The photograph shows that F is changed, not the phase, by adding: bits 4 to 10 of F,
    multiplied by the state of the LFO, and one bit more comes out than goes in (Sauraen, p=30937; the last from a
    summary of the page). **[M]** Nemesis (p=8905, p=8908, p=9175): if the upper six bits of F are 0, nothing
    changes; over the top F runs round (11 bits); the first half of the turn goes up. **[S]** There are eight values
    in a quarter of a turn, for each PMS; those for bit 10 of F are twice those for bit 9, for bit 8 half of them,
    and so on, cut (Nemesis; the values stand only in program code and were not read). **[C]** With the largest
    values of fact 77 that is for bit 10: 2, 4, 6, 8, 12, 24, 48 for PMS 1 to 7. With one bit more (F in halves) bit
    4 still counts for PMS 7 (24 x 4 / 64 = 1), and bit 3 does not, as the photograph has it. That with 11 bits only
    six bits count is what Nemesis saw; later he found notes of his that speak against it (p=9175): **O10**. How the
    eight values rise: **O10**, too.

## 10. Sample channel

80. If bit 7 of $2B is 1, the value in $2A is heard in the place of channel 6; if 0, channel 6 plays FM (OV p. 107).
    The translation of Y2612 [15] has this sentence garbled; its other text ([15], start of 2-1-2) and Y3438 p. 2-49
    agree with Sega.
81. $2A holds 8 bits with an offset: $80 is the middle, $FF the highest, $00 the lowest (Y2612 [15]).
82. Of the registers of channel 6 only L and R ($B6 in the upper half) still count (OV p. 107, SW).
83. There is no buffer and no timer for it. The program writes each sample at the right moment (OV p. 92). Sega's
    sentence that FM cannot be used at the same time is about the work for the program: channels 1 to 5 go on.
126. The value has $80 subtracted, and is as loud as a channel: it goes to the upper 8 of the 9 bits (Nemesis,
    p=6021 **[M]**: its highest value is a little under that of an FM channel). The ninth is bit 3 of $2C (Sauraen
    **[P]**), and usually 0; Kabuto measured the steps with both **[M]**. The chip takes $2A once in each sample
    (Kabuto **[M]**); at which moment differs between consoles. More than about 26,000 values a second sound bad
    (TmEE **[M]**).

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
operators x 6, one sample of a chip with three channels, as the YM2203 is (Y2608 2-2-1, "OPN mode"): Yamaha's
formula may have been kept from there. A game that takes its tempo from a timer plays at half or double speed if
this is wrong. Settled by fact 127: Sega is right.

87. $27 (Y2612 [14]; Y2608 2-8-3; OV p. 105):

| Bits | |
|---|---|
| 0 (A), 1 (B) load | 1: the timer runs, 0: it stands still |
| 2 (A), 3 (B) enable | 1: an overflow sets the flag, 0: the flag stays as it is; the timer runs all the same |
| 4 (A), 5 (B) reset | 1: the flag is cleared; the bit goes back to 0 by itself. 0: no effect |

88. The mode of channel 3 is in the same register, so each write for a timer sets it again.
89. Timer A also drives CSM (fact 53). When exactly a new number or a start works: **O12**.
127. One step of timer A is one sample, 144 clocks; one of timer B is 16 samples, 2304 clocks. (PLU: 18.77 us and
    300.34 us at 7.67 MHz **[C]**: 144.0 and 2304. Nemesis saw that timer A with $3FF runs over in every sample,
    p=7696 **[M]**.) Timer A counts from NA to 1024, then again from NA; timer B from NB to 256 (PLU).
128. **[M]** The interrupt pin is just both flags together: it goes when the flags are reset (Nemesis, p=7696).

## 12. Output

90. The converter has 9 bits (Y2612 [2], [3]; Y3438 p. 2-45, 2-48). Yamaha says that this is 54 dB of real range
    (Y2612 [30]; **[C]** 20 x log10(512) = 54.2), though the envelopes have 96 dB.
91. **[B]** So the same settings may sound different from an OPN: loud ones overflow and very quiet ones fall under
    the last step (Y2612 [30]). "Overflow" is a limit: fact 129.
92. L and R ($B4+, bits 7 and 6): 1 sends the channel to that side, 0 does not (Y2612, section on output selection
    after [32]; OV p. 115). Both can be on.
93. **[B]** With 0 something may still be heard on that side, depending on the sound (Y2612, the same section). A
    fault of the analog part: fact 130.
94. Two analog outputs, left (MOL) and right (MOR), as source followers (Y2612 [6]). Sega: stereo is heard only at the
    headphones (OV p. 93, 115); so the other output of the console is mono.
95. The six channels share the converter, one after the other (fact 129). A hint of it: the YM2413 gives its channels
    to the converter one after the other, without adding them; the analog part behind it does that (Y2413 III-4).
129. **[P]** Only the upper 9 of the 14 bits of an operator go to the sum of the carriers, cut and not rounded; the
    adder has 9 bits (Sauraen, p=27032, p=30087). **[M]** The sum stops at the ends, -256 and 255 (Sauraen at a
    YM3438; Nemesis saw the wave of two and four loud operators cut off at the top, p=6021). The channels then go to
    the converter one after the other, each for a sixth of the sample, and are never added in the chip (HardWareMan
    with an oscilloscope, p=6021; Kabuto). The order: 1, 5, 3, 2, 6, 4 (p=30087). So the whole output is not
    limited.
130. **[M]** The converter of the YM2612 has a jump in the middle: about three steps between $7F and $80 of the
    sample channel, and a few other values are off, too; on the Mega Drive 2 it is mostly gone (Kabuto). **[P]** It
    is a chain of resistors with two halves that do not meet (Sauraen, HardWareMan). It makes quiet sounds louder
    and rougher, and is the reason of fact 93. Nobody there has the 512 values.
131. **[M]** All four channels of the PSG at their loudest are as loud as one channel of this chip at its loudest
    (Nemesis, p=6021). See `machine.md`, 10.24.
132. **[M]** Behind the chip the first console has a simple filter, the Mega Drive 2 one of second order, and its
    amplifier distorts much (Kabuto, who prefers the first one; Nemesis says the same of the distortion, p=6021). No
    numbers in the text.

## 13. One sample, put together

What `fm.c` does for each sample, in this order.

1. For each channel and operator: the key, from $28 and CSM (118, 111). SSG-EG (122). In every third sample a step
   of the envelope (112 to 117). The step of the phase from F, LFO, block, DT, MUL (106, 125), in channel 3 with
   four frequencies from the operator's own F and block (109).
2. The operators in the order S3, S1, S4, S2, so that each finds the outputs of the right sample in place (105):
   attenuation = level (or 121) + 8 x TL + LFO if "AM on" (124), at most 1023; output = sine(phase + modulation),
   made smaller by it (103, 104). Then the phases go on.
3. The carriers, each cut to 9 bits, added, limited (129); channel 6: the sample if $2B bit 7 is set (126). Times
   32, to left and right by L and R (92), all channels added without a limit.
4. The LFO: after the number of samples of fact 72 one step of 128. The timers (127).

### Numbers for a test

All **[C]**. The clock is given with each.

- F = 1038, block 4, MUL 1, DT 0: step 8304, that is 439.96 Hz at 8 MHz and 421.8 Hz at 7.67 MHz.
- The same with MUL 0: step 4152. With DT 3: key code 18, step 8313. With DT 7: step 8295.
- F = 895, 896, 1023, 1024, 1151, 1152 in block 0: key codes 0, 1, 1, 2, 2, 3.
- AR 31, KS 3, key code 31: 2 x 31 + 31 is more than 63, so rate 63. RR 0, KS 3, key code 0: rate 2.
- Key code 31, KS 0, 1, 2, 3: Rks 3, 7, 15, 31. Key code 18: 2, 4, 9, 18.
- TL 8 halves the output (6 dB); SL 14 is 42 dB, SL 15 is 93 dB.
- LFO speed 7: one turn every 768 samples; speed 0: every 13952.
- Outputs of an operator that Nemesis read from the chip: fact 103. From 1023 to 0 in ten steps at rate 60: 1023,
  511, 255, 127, 63, 31, 15, 7, 3, 1, 0 (115). At rate 48 the first are 959, 899, 842, 789, 739, 692, 648.
- A first sound: the sample program of Sega (OV p. 117, 118), which it calls tested. It sets all of channel 1 (ALG
  2, FB 6). $3C is S4 and has MUL 1 and DT 0. So the note is F 617 in block 4: step 4936, that is 261.5 Hz at 8 MHz
  and 250.7 Hz at 7.67 MHz.

## 14. Open

What was asked here and is answered now: **O1** (facts 101, 109), **O2** (127), **O5** (97), **O9** (131), **O14**
(106). The other questions keep their numbers; what is left of each stands here, with what `fm.c` does until somebody
knows better. We think that most games do not depend on any of it; that is an estimate.

**O3. KS = 0.** Does it add KC / 8 to the rate (Sega's formula, Yamaha's table) or nothing (Yamaha's text,
Plutiedev)? Until then: the formula. It changes the speed of notes from block 2 on only, by up to 3 rates of 63: at the
most 1.75 times as fast (KC 24 and higher). For the formula: Sega gives it for KS 0 to 3 and says in words that KS 0
adds 0 to 3, in both prints; Nemesis takes Yamaha's table and names no exception (64). Many games leave KS at 0 for
notes from block 2 on, so it is worth a measurement: does a note with KC 31 and KS 0 last as long as one with KC 0,
or 4/7 of that?

**O4. The way out.** Is the sum of the carriers limited after each one or at the end? Until then: at the end. It is
the same unless three or four loud carriers pull in different directions. Does each operator's output go to the
converter in the sample in which the next one uses it? Until then: yes; a difference would be one sample. The 512
values of the converter of the YM2612 (fact 130) are not known: nobody has measured them.

**O6. Key on.** That the attack starts from the level that is there is what Nemesis came to think (fact 118), not a
measurement that he tells of. Until then: so. The other way, always from silence, would make a soft gap before each new
note that comes while the last one still sounds.

**O7. $A4: one place or six?** Expected: one for all six channels, and a second one for $AC to $AE. Nemesis' test
fits both. Until then: as expected. It matters only for a program that writes $A4 of several channels before $A0 of
the first.

**O8. The sample channel.** Does channel 6 go on unheard? Expected, and done: yes.

**O10. The LFO.** How the eight values in a quarter of a turn rise is not in a text that could be read. Until then:
n x sine, from 0 at the first to n (fact 75) at the eighth, rounded; F in halves gets 4 times that for bit 10, and
for each lower bit of F the half, each cut by itself. The largest values are Yamaha's, so the depth is right; a step
between may be off by one or two of 24. Do the lower bits of F count, too? By fact 125 not; but Nemesis' older notes
show a change in the falling half with only the lowest bits set, and he thinks it likely that the chip calculates with
all bits and cuts afterwards (p=9175, not tried to the end). **[C]** Between the two ways lie 1 to 5 hundredths of a
semitone at the most, for PMS 1 to 7: only a comparison sample by sample would show it.

Is the volume with the LFO off at its quietest (fact 124, a comment of Nemesis) or untouched (Sega)? Until then:
Nemesis. A game with AMS set and the LFO off is the test, and there is one: Ecco the Dolphin has instruments with
AMS 3 and "AM on" in all operators, and switches the LFO off after it has loaded them. Their carriers are 11.8 dB
quieter here than by Sega's words.

**O11. Busy.** What is read in bits 6 to 2? Until then: 0. What does a write while busy do? Sauraen supposes that it
is lost for the registers from $30 on, and works for $2X; not tried. Until then: it works. A game that relies on a
loss is not known.

**O12. Details of the timers.** Until then, as expected: load 0 to 1 sets the counter to its start, 1 to 1 does
nothing; a new number is used at the next overflow; load 0 stops the counter and leaves the flag; the sixteenth of
timer B runs always, so its first turn can be shorter by up to 15 samples.

**O13. Values after a reset.** Until then: all registers 0, but L and R of all channels on; the envelopes silent, in
release. And $2A at $80, the middle (fact 81): eleven games that we looked at switch the sample channel on before they
send the first sample, and with 0 there each of them begins with a click of a quarter of full scale.

**O15. Which chip?** Decided: the later one (YM3438 in one chip with others). No jump at zero, the status at all four
addresses.

**O16. The analog filter.** The kinds are known (fact 132), no numbers. Until then: none, only the steady part is
taken away (`sound.c`).

**O17. CSM.** Which operators get the key? Until then: all four. Does it need the enable bit of timer A? Until then:
no. Nemesis writes that the key off "runs on a separate cycle and can be delayed until a register write"; until
then: one sample later. A game in this mode: Vectorman 2 writes $BF to $27 for each sample that it plays while an
effect sounds in channel 3, so the effect gets a key in one sample of ten after its key off, too. Here nothing of that
is heard; at the worst place of the counters it is a tone of 32 of 32768 under the music.

**O18. SSG-EG.** The shapes follow from facts 120 to 123, and are those that the names of the bits promise:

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

One sentence of the report could also mean that a shape that is held loud ends at an output of $1F, nearly silent. That
would contradict rule d of fact 122 and Yamaha's shapes, so it is not taken. **[C]** It is the reason for the rule: the
level $3FF, turned over, is $201, and an operator gives $1F at that (103). So the level must not become $3FF while it
is turned over, and rule d leaves it.

With an attack slower than 31, which Yamaha forbids: does a run that is not turned over start its attack from $200
or from $3FF? The report of Nemesis' text can be read both ways. Until then: from where the level is. Strider II has one
effect of this kind (shape 0 0 0, AR 24, SR 27): its runs come 168 times a second so, and 153 times the other way.

**O19. Addresses that are not listed.** What do $28 with channel 3 or 7, registers with 3, 7, $B, $F at the end, and
$21 to $2F of the upper half do? Until then: nothing. Whether $4004 to $5FFF repeats the four ports belongs to
`machine.md`.

**O20. Detune for KC 29 to 31.** Only the highest notes. Expected: as KC 28. Needs one look at the picture of table
2-6 in the YM2608 manual, or of table 2.4 on page [25] of the YM2612 manual.

**O21. When does a write work within a sample?** It depends on the console even for $2A (fact 126). Until then: at
the start of the sample in which it comes.

**O22. The test registers** (fact 133) do nothing here.

**O23. How deep an operator changes the pitch of the next one** (fact 104): 4 turns each way at full volume, on the
word of one person who wrote it about his own program. Until then: that. It decides the colour of nearly every
instrument, so a mistake would be heard at once: with half or double the depth all games sound wrong. The present core
gives the same waves (`test/present_sound.py`), which is no proof. A recording of one instrument with a single
modulator from a console would settle it.
