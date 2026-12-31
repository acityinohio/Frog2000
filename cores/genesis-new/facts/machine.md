# Facts: the Genesis around its chips

Everything of the machine that is not a processor, the picture chip or the YM2612: clocks, memory, the bus of the Z80,
controllers, the cartridge and its battery memory, the PSG, start and reset. In our own words, for writing the C version
from. No source of an emulator was read for it.

## How to read it

Each fact has a number, a mark and a source. Numbers never change, so facts that came later stand out of order.

| Mark | Meaning |
|---|---|
| B | behaviour: what the machine does, as a document says |
| R | rule for programmers. The document says what a game should do, not what happens if it does not |
| C | computed or concluded here, from the facts named |
| ? | the scan is unclear, or documents disagree; the text says what is not sure |

| Short | Document |
|---|---|
| SM | Sega, Genesis Software Manual, scan 1 (`gen-software.txt`), page as printed; SM2 is scan 2 (`gen-software2.txt`) |
| TO | Sega, Genesis Technical Overview 1.00 (`gen-overview.txt`). Much of it is the same text as SM |
| SND | Genesis Sound Software Manual, bound into SM and TO; its own page numbers |
| TB n | Sega of America, Genesis Technical Bulletin n, bound into SM (11 to 14 also into SM2). Where the number cannot be read, the date stands instead |
| Add n | "Addendum n" to the Software Manual, bound into SM behind the bulletins |
| GG | Sega, Game Gear Hardware Reference Manual (`gg-hw.txt`) |
| MK3 | Sega, Mark III Hardware Reference Manual (`mk3-hw.txt`, `mk3-sw.txt`) |
| UM68 | Motorola, M68000 User's Manual (`m68k-um.txt`) |
| UMZ | Zilog, Z80 CPU User Manual UM0080 (`z80-um.txt`) |
| UND | Sean Young, The Undocumented Z80 Documented (`z80-undoc.txt`) |
| YM | Yamaha, YM3438 data sheet (`ym3438.txt`): sister chip of the YM2612 |
| TMS | Texas Instruments, TMS9918A data manual (`tms9918.txt`): ancestor of the picture chip |
| XB | Sega and Catapult, note on XBAND of 30-Jan-95, bound into SM; its own page numbers |
| FREE | program code of the free games in `bench/homebrew-roms/LICENSES.txt`: used for 2.6, 3.2, 8.1 and O2, and named there. No emulator is among them |

`On` points to question n in the last section. What stands there as "expected" is general knowledge and has no source
yet.

Addresses are hexadecimal. "Byte at A11100" means the upper half of the word there (68000: even address = bits 15-8).

---

## 1. Clocks

| No. | | Fact | Source |
|---|---|---|---|
| 1.1 | B | 68000: 7.67 MHz in NTSC machines, 7.60 MHz in PAL machines. The "8 MHz" in the summaries is rounded | SM 72, TO 72; TO 2 |
| 1.2 | ? | Z80: "4 MHz". Rounded, too: see 1.4 | TO 2 |
| 1.3 | B | The clock of the PSG comes from a crystal and never changes. In the Game Gear, Z80 and PSG both have 3.579545 MHz; the Z80 of the Mark III has "3.58 MHz" | SND 19, TO 120; GG 3, 35; MK3 4 |
| 1.4 | C | Z80 and PSG of the Genesis run at 3.579545 MHz (NTSC). Reason: 228 of these clocks make a line (GG 33), that is 63.695 us, and Add 3 gives 63.7 us for a line of the Genesis. The machine also has to run Master System games | GG 33, Add 3 |
| 1.5 | C | 68000 : Z80 = 15 : 7. 3.579545 x 15 / 7 = 7.6705 MHz (NTSC); 4.43361875 x 4 / 5 x 15 / 7 = 7.6005 MHz (PAL). Both agree with 1.1. The ratio is the simplest that fits, no paper names it. The colour carrier of PAL is "4.43 MHz" in TMS 3.4.2; its other digits, and that the clock hangs on it, are general knowledge | 1.1, 1.4 |
| 1.6 | B | Lines in a picture: 262 (NTSC), 312 (PAL). Shown: 224 of them, in PAL 240 if chosen. The ancestor of the picture chip has 313 lines for PAL: O16 | TO 14; TMS 3.6.2 |
| 1.7 | B | The clocks of two consoles differ by up to one picture in about two minutes, so no game can depend on the exact frequency | XB 4 |
| 1.8 | B | The time of the 68000 is not regular either: refresh of dynamic memory and the Z80 reaching for the cartridge ("sound DMA") take cycles from it. No numbers are given: O12, O17 | XB 4 |

With one common clock everything is a whole number (C, from 1.4 to 1.6):

| | NTSC | PAL |
|---|---|---|
| common clock | 53,693,175 Hz (15 x 3,579,545) | 53,203,425 Hz (12 x 4,433,618.75) |
| 68000 | / 7 | / 7 |
| Z80, PSG | / 15 | / 15 |
| line | 3420 = 488 4/7 clocks of the 68000 = 228 of the Z80 | the same number, 64.28 us |
| picture | 262 lines, 59.92 Hz | 312 lines, 49.86 Hz (313: 49.70 Hz) |

`md.h` has 53,203,424 for PAL: one part in 53 million less, which nobody can notice.

The clock of the YM2612 is not in Sega's papers; Yamaha's say "8 MHz" as an example. Expected: that of the 68000 (O4).

## 2. Memory of the 68000

| From | To | What | Notes |
|---|---|---|---|
| 000000 | 3FFFFF | cartridge | 4 MB. The summary says "1 MB": what cartridges had at that time |
| 400000 | 9FFFFF | reserved for Sega | |
| A00000 | A0FFFF | memory of the Z80, see 3 | bytes only (3.3) |
| A10000 | A1001F | version and controller ports, see 5 and 6 | lower byte of each word |
| A10020 | A10FFF | access forbidden | |
| A11000 | A11001 | memory mode, see 2.3 | bit 8 |
| A11100 | A11101 | bus of the Z80, see 4 | bit 8 |
| A11200 | A11201 | reset of the Z80, see 4 | bit 8 |
| A11002-A110FF, A11102-A111FF, A11202-A11FFF | | access forbidden | |
| A12000 | BFFFFF | reserved for Sega (the closer map calls A12000-A1FFFF forbidden). The register of the RAM card at A130F0 (9.6) and that of the security program at A14000 (7) lie in it | |
| C00000 | C00003 | picture chip, data | both words do the same |
| C00004 | C00007 | picture chip, control | both words do the same |
| C00008 | C00009 | H and V counter | |
| C0000A | C0000F | access forbidden | |
| C00010 | C00011 | PSG: write a byte to C00011 | |
| C00012 | DFFFFF | access forbidden | |
| E00000 | FEFFFF | access forbidden. The rough map calls all of E00000-FFFFFF "work RAM" | |
| FF0000 | FFFFFF | work RAM, 64 KB | |

Source of the table: SM 1-4, TO 7-10; C00000-C00007: TO 18-20.

| No. | | Fact | Source |
|---|---|---|---|
| 2.1 | R | "Forbidden" and "reserved" is all the manuals say about the gaps. They give no mirrors and no values for reads: O11, O6 | SM 1-4 |
| 2.2 | B | An access to an address where nothing answers may stop the 68000 for good: it waits for DTACK, which never comes. Which addresses these are is not said | SM, note "SUPER TARGET IC 19", 2/9/1993 |
| 2.3 | B | A11000 bit 8, write only: 0 = cartridge with ROM, 1 = development cartridge with dynamic RAM (the machine then makes its refresh signal). Byte access works. Games for sale have ROM and need nothing here | SM 76, TO 76 |
| 2.4 | B | The picture chip can fetch for DMA from 000000-3FFFFF and FF0000-FFFFFF. The 68000 stands still for that time | SM 26, TO 36 |
| 2.5 | B | When the 68000 writes a byte, the same byte is on both halves of its data bus; only one of the two strobes is active. So a byte written to A11100 or A11200 brings its bit 0 to bit 8 of the word | UM68 table 3-1 |
| 2.6 | B | The 68000 has 24 bits of address. The upper byte of a long word used as an address counts for nothing. Programs rely on it: the SGDK sample has its variables at E0FF0000, that is FF0000 | UM68 3.1; FREE, 1A8 in the head of `sgdk_cube3d.bin` |

## 3. Memory of the Z80

| Z80 | 68000 | What |
|---|---|---|
| 0000-1FFF | A00000-A01FFF | sound RAM, 8 KB: program, data, stack |
| 2000-3FFF | A02000-A03FFF | reserved for Sega (O6) |
| 4000 | A04000 | YM2612: address for channels 1-3; reading gives the status |
| 4001 | A04001 | YM2612: data for channels 1-3 |
| 4002 | A04002 | YM2612: address for channels 4-6 |
| 4003 | A04003 | YM2612: data for channels 4-6 |
| 4004-5FFF | A04004-A05FFF | access forbidden (O6) |
| 6000 | A06000 | bank register, write only, bit 0 |
| 6001-7F10 | A06001-A07FFF | access forbidden |
| 7F11 | none: use C00011 | PSG, write only |
| 7F12-7FFF | | access forbidden |
| 8000-FFFF | A08000-A0FFFF: forbidden | window of 32 KB to the memory of the 68000 |

Source of the table: SM 2, 77; TO 8, 77, 90; SND 1.

| No. | | Fact | Source |
|---|---|---|---|
| 3.1 | B | The bank register holds 9 bits: A23 to A15 of the address on the side of the 68000. The rest, A14-A0, is the lower part of the Z80's address. So: address = bank << 15, or'ed with (Z80 address and 7FFF) | SM 78, TO 78, SND 1 |
| 3.2 | C | It is set with nine writes to 6000, each brings one bit in bit 0. **The first write brings A15, the ninth A23.** Sega's table says the contrary: it pairs write 1 with A23 and write 9 with A15 (TO 78, and SM2 at the same place; the text there and in SND 1 only names the nine bits). Shown below that the table cannot be right | TO 78, SM2, SND 1; FREE |
| 3.3 | R | The 68000 uses bytes in the sound RAM and for the YM2612 ("timing problem") | SM 77, SND 3 |
| 3.4 | R | The 68000 must have the bus of the Z80 (4.4) for everything in A00000-A07FFF, the YM2612 included | SND 3 |
| 3.5 | ? | May the 68000 set the bank register? SM 77 says yes; TB 13 takes it back: only the Z80 may. A note by hand in SM2 says the same. What such a write does is not said. (C: no game may count on it. Simplest: the 68000 goes through the same map as the Z80, and the write works) | SM 77; TB 13 |
| 3.6 | R | The 68000 must not use the window A08000-A0FFFF | SM 77 |
| 3.7 | B | The Z80 reaches all memory of the 68000 through the window. The papers name reading the cartridge as its use | SND 1, TO 4 |
| 3.8 | B | While the picture chip does DMA from the 68000's memory, the Z80 runs on as long as it stays out of the window. (C: an access to the window waits until the DMA is over) | SM 26, TO 36 |
| 3.9 | B | Each access to the window takes the bus from the 68000 for a moment (bus request, grant, acknowledge). What it costs both processors is not given: O12 | Add 5, 1.8 |
| 3.10 | B | If the 68000 uses A10000-A100FF just before such an access, the access is cut from 250 ns to 110 ns, and the Z80 reads or writes wrong data. So games take the Z80's bus before they read the pads. (C: a good game never shows this; the simple version need not copy it) | TB of 9/7/90 "Reading the controller pads", Add 5 |
| 3.11 | R | The busy flag of the YM2612 is only good when read at 4000. At 4001 it may say "not busy" too early | TB 11 |
| 3.12 | R | During a DMA from the memory of the 68000 a game should hold the Z80's bus. (C: that keeps the Z80 away from the window, 3.8; a fill or copy inside the picture chip does not need it) | Add 4, I |

Why 3.2 is right (C, from the program code of two free games, read with UMZ; that they play right on a console is
general knowledge). Both players of samples send the bits of one byte, the lowest first. In `sgdk_cube3d.bin` this
byte is made of bits 22-15 of the address of the sample, with A15 in bit 0; seven or eight of its bits go out, and
then 0 up to the ninth write. With A15 first that is the address of the sample. With A23 first the last 0 would be
A15: no odd bank could be reached, and a sample at 018000 would be looked for at C00000. In `dragons_castle_witch.bin`
the eighth write is always 0: right for A22, nonsense for A16.

So a C version keeps nine bits and does at each write: bank = (bank >> 1) or'ed with (bit 0 of the value << 8).

## 4. Bus and reset of the Z80

| Register | Write | Read |
|---|---|---|
| A11100 bit 8 | 1: the 68000 wants the bus, the Z80 stops. 0: gives it back | **0: the 68000 has the bus. 1: the Z80 is running** |
| A11200 bit 8 | 0: the Z80 is held in reset. 1: it is let go | not described (O2) |

Source: SM 76, TO 76. As words the values are 0100 and 0000; bytes at A11100 and A11200 (bit 0) work too.

| No. | | Fact | Source |
|---|---|---|---|
| 4.1 | ? | The sound manual gives the read value the other way round and names "bit 0". Corrected by Sega: 0 = the 68000 can use the bus; bit 8 of a word, bit 0 of a byte. Sega's own pad programs do so: they test bit 0 of the byte at A11100 and wait until it is 0 | SND 2, TB 29, TB 29A, TB 27 |
| 4.2 | B | A Z80 gives its bus away at the end of the machine cycle in which it is asked, so after some clocks. (C: the simple version may let the read say 0 at once) | UMZ 11 |
| 4.3 | B | While its bus is away the Z80 takes no interrupt. (C: if that lasts as long as 4.12, the interrupt is lost.) The YM2612 and the PSG play on (C: they have clocks of their own) | UMZ 11-12 |
| 4.4 | R | To use the Z80's side: write 0100 to A11100, wait until bit 8 reads 0, do the work, write 0000 | SM 76 |
| 4.5 | R | If an interrupt program does the same in between and gives the bus back, the main program writes without the bus, and the sound RAM is damaged. So interrupts are switched off around 4.4 | TB 3 |
| 4.6 | B | Power on resets the Z80 without help of a program, and the 68000 can use the bus of the Z80 then. (C: it stays in reset until a program lets go, since 4.9 begins with that) | SM 76 |
| 4.7 | B | A reset clears PC, I, R and the interrupt switches and sets interrupt mode 0; it needs at least 3 clocks. After it the program starts at 0000. The sound RAM stays as it is (C: otherwise 4.9 could not work). Somebody measured that AF and SP become FFFF | UMZ 6; UND, pin RESET |
| 4.8 | B | The reset of the Z80 also resets the YM2612 | SND 2 |
| 4.9 | R | To start a program: (1) take the bus, (2) let go of reset, (3) copy the program byte by byte, (4) reset, (5) give the bus back, (6) let go of reset. The Z80 runs from 0000 after step 6 | SND 2 |
| 4.10 | ? | How long step 4 has to last: "26 ms" in all three scans. C: microseconds must be meant. The YM chips need 192 of their clocks (YM), that is 25.0 us at 7.67 MHz | SND 2 |

What a C version needs (C, from the above): two flags. `bus` is the bit last written to A11100. `reset` is 1 while the
bit last written to A11200 is 0. The Z80 runs only if both are 0. When `reset` goes from 0 to 1, the Z80 and the
YM2612 are reset. At power on `bus` = 0 and `reset` = 1. A11100 bit 8 reads 0 if `bus` is 1, else 1. The reset does
not change that answer here: 4.6 says that the bus can be used in reset, and a game that waits in reset would hang
otherwise (but see O2). The 68000 reaches A00000-A07FFF if one of the two flags is 1 (4.4, 4.6); if none is, see O2.

### Interrupt of the Z80

| No. | | Fact | Source |
|---|---|---|---|
| 4.11 | B | The Z80 has one source of interrupts: the vertical one of the picture chip, once a picture (about 16 ms). Line interrupts do not reach it, and the timers of the YM2612 do not either | SND 1, SND 4 |
| 4.12 | ? | It lasts "64 ms" (three scans). C: microseconds must be meant, since 64 ms is longer than the 16 ms from one to the next. 64 us is one line, 228 clocks of the Z80 | SND 1 |
| 4.13 | B | The line has a level, it is not stored. If interrupts are off during the whole 64 us, this one is lost. If the program is done and switches them on again within them, it is taken a second time | UND 5.2 |
| 4.14 | B | Mode 1 jumps to 0038. Mode 0 and 2 take a byte from the data bus; nothing is said about who puts one there (O3) | UMZ 19 |

## 5. Version register, A10001, read only

| Bit | Name | 0 | 1 |
|---|---|---|---|
| 7 | MODE | Japanese model | model for overseas |
| 6 | VMOD | NTSC, 7.67 MHz | PAL, 7.60 MHz |
| 5 | DISK | a disk drive is connected | none |
| 4 | RSV | not used; which value it has is not said | |
| 3-0 | VER | version of the machine, 0-F. When the manual was written: 0 | |

| No. | | Fact | Source |
|---|---|---|---|
| 5.1 | B | The table | SM 72, TO 72; bits 7 and 6 again in TB 28 and TB 31, bits 3-0 again in the program of SM 82 |
| 5.2 | C | With bit 4 as 0, version 0 and no disk drive: Japan 20, America A0, Europe E0. Japan with PAL (60) stands in the table of TB 31, but no such machine is named | 5.1 |
| 5.3 | C | Version 0 is the simplest machine to copy: games then leave A14000 alone, see 7 | SM 82 |
| 5.4 | B | 00 = Japan, South Korea, Taiwan. 10 = North America, Brazil. 11 = Europe, Hong Kong (bits 7 and 6) | TB 28, TB 31 |

## 6. Controller ports

Three ports that work the same: 1 and 2 at the front, 3 is the EXT plug. Each has five registers of a byte at an odd
address (SM 72-74, TO 72-74). With p = 1, 2, 3:

| Register | Address | p = 1 | 2 | 3 | Access |
|---|---|---|---|---|---|
| data | A10001 + 2p | 03 | 05 | 07 | read, write |
| control | A10007 + 2p | 09 | 0B | 0D | read, write |
| send (TxData) | A10009 + 6p | 0F | 15 | 1B | read, write |
| receive (RxData) | A1000B + 6p | 11 | 17 | 1D | read |
| serial control | A1000D + 6p | 13 | 19 | 1F | read, write |

| No. | | Fact | Source |
|---|---|---|---|
| 6.1 | B | Bytes and words work. Of a word only the lower byte counts | SM 74 |
| 6.2 | B | Data bits and pins: 0 up, 1 down, 2 left, 3 right, 4 TL, 5 TR, 6 TH. Bit 7 can be written and read but has no pin | SM 74, TO 74 |
| 6.3 | B | Control bits 6-0: 1 makes the pin of the same number an output, 0 an input. Bit 7: 1 lets TH make an interrupt, see 12.4 | SM 75, TO 75 |
| 6.12 | C | So a data register reads: for each of the bits 6-0 the written bit if the pin is an output, else what is on the pin; bit 7 as it was written. That an output reads back what was written is shown for TH only: bit 6 in the tables below is TH itself. The serial register comes before the control register for TL and TR (SM 74), see Serial | 6.2, 6.3, TB 27; O15 |
| 6.4 | C | Nothing connected: the inputs read 1. The identification code (6.11) is F then, which needs at least one 1 in each pair of directions, with TH = 0 as well as with TH = 1 | TB 27, Add 1 |
| 6.5 | C | A pressed button reads 0. Sega's program inverts what it read before it looks for buttons; and a pad has the code D while nobody touches it, which needs ones for the directions | TB of 9/7/90, Add 1 |

### Pad with three buttons

The game makes TH an output (control 40) and writes data 40 or 00. 0 means pressed.

| TH | bit 6 | 5 | 4 | 3 | 2 | 1 | 0 |
|---|---|---|---|---|---|---|---|
| 1 | 1 | C | B | right | left | down | up |
| 0 | 0 | Start | A | 0 | 0 | down | up |

| No. | | Fact | Source |
|---|---|---|---|
| 6.6 | B | The table | TB 27 (rows 1 and 2 of the pad with six buttons), Add 1; program in the TB of 9/7/90 |
| 6.13 | C | As long as the game has not made TH an output, the pad sees a 1 there and answers with the row for 1 | 6.4 |
| 6.7 | R | After TH changes, wait 2 us (4 NOPs) before reading: until then the value is not sure. (C: 2 us are 15.3 clocks, 4 NOPs 16. The simple version may answer at once) | TB 27 |
| 6.8 | B | Worn pads can give up and down, or left and right, together. (C: a pad in order cannot. The simple version should not pass on such pairs: some games may not expect them) | SM, TB of 4/2/91 |

### Pad with six buttons

It counts the changes of TH. Bits 6 to 4 are as above in every step; only bits 3-0 differ:

| Step | TH | bit 3 | 2 | 1 | 0 | Use |
|---|---|---|---|---|---|---|
| 1, 3, 5 | 1 | right | left | down | up | as with three buttons |
| 2, 4 | 0 | 0 | 0 | down | up | as with three buttons |
| 6 | 0 | 0 | 0 | 0 | 0 | shows that it has six buttons |
| 7 | 1 | Mode | X | Y | Z | |
| 8 | 0 | 1 | 1 | 1 | 1 | |
| 9 | 1 | not valid: must not be used | | | | O8 |

| No. | | Fact | Source |
|---|---|---|---|
| 6.9 | B | The table. In step 6 a pad with three buttons gives 0, 0, down, up: a game knows the pads apart by down and up both being 0 | TB 27, 4 |
| 6.10 | ? | When the pad starts again with step 1 is not described: O8. Sega wants this pad to be read in the vertical interrupt, once a picture (C: so the time-out is shorter than 16 ms) | XB 9 |
| 6.11 | B | Identification: read bits 3-0 with TH = 1 and with TH = 0. Code bit 3 = right or left, bit 2 = down or up (TH = 1); bit 1 = right or left, bit 0 = down or up (TH = 0). D: pad, three or six buttons. 3: mouse. 7: adapter for four players. F: nothing, or a pad of the Master System | Add 1, TB 27 |

### Serial

Tx, Rx and the serial register make a simple serial port out of TL and TR. For pads it is not needed.

| Bit | Name | Meaning when 1 |
|---|---|---|
| 7, 6 | BPS | speed: 00 = 4800, 01 = 2400, 10 = 1200, 11 = 300 bits per second |
| 5 | SIN | TR is the serial input |
| 4 | SOUT | TL is the serial output |
| 3 | RINT | a received byte makes an interrupt (level 2, 12.4) |
| 2 | RERR | read only: error in the received byte |
| 1 | RRDY | read only: a byte is there. Reading RxData clears it (Add 3) |
| 0 | TFUL | read only: the last byte is not sent yet |

Source: TO 75, SM 75 (both scans poor); order and speeds checked against port 05 of the Game Gear, which has the same
layout (GG 5). There SIN and SOUT also overrule the direction of their pins; for the Genesis SM 74 says that both
registers set it.

## 7. Security program (TMSS)

| No. | | Fact | Source |
|---|---|---|---|
| 7.1 | R | A game reads A10001 at its start. If the version (bits 3-0) is not 0, it writes the long word "SEGA" (53454741) to A14000. This is called the American security software | SM 82, TO 82 |
| 7.2 | - | What the machine does if a game does not, and the register A14101, are in none of the documents: O21 | |

## 8. Head of the cartridge

It starts at 100, after the vectors of the 68000 (000-0FF; the first two long words are stack and start address).
Lengths are C, from the start of the next field.

| At | Bytes | What |
|---|---|---|
| 100 | 16 | "SEGA MEGA DRIVE " or "SEGA GENESIS    " |
| 110 | 16 | copyright, "(C)" + company, year.month. Other companies: "(C)T-" + number |
| 120 | 48 | name in Japan (may be in Japanese characters) |
| 150 | 48 | name overseas |
| 180 | 14 | kind ("GM" game, "AI" education), space, product number, "-", two digits version. The version is at 18B-18D |
| 18E | 2 | checksum |
| 190 | 16 | controllers it can use, one letter each |
| 1A0 | 4 + 4 | first and last address of the ROM: 00000000, for example 0007FFFF |
| 1A8 | 4 + 4 | first and last address of the RAM: 00FF0000, 00FFFFFF |
| 1B0 | 12 | external (battery) memory, below; spaces if there is none |
| 1BC | 12 | modem: "MO", company (4), number "yy.z"; else spaces |
| 1C8 | 40 | notes |
| 1F0 | 16 | countries |

Source: SM 83-84, TO 83, SM2; the samples for companies in the TB of 11/26/90; 18B-18D: TB 27, 5.

| No. | | Fact | Source |
|---|---|---|---|
| 8.1 | R | Checksum: add all words from 200 to the last address in 1A4, keep 16 bits. Free places in the ROM are FF. (C: no paper says that the console looks at it; if anybody checks it, it is the game.) The rule gives the 5873 that stands in the head of `miniplanets_remix_rev04.bin`; the other two free games have another number or 0 there, so a wrong sum must not stop a game | SM 85, TO 84; FREE |
| 8.2 | B | External memory: 1B0 "RA"; 1B2 one byte, `1 x 1 yz 000` in binary; 1B3 20; 1B4 first address; 1B8 last address. x = 1: with battery. yz = 00: even and odd addresses, 10: only even, 11: only odd | SM 84, TO 83, SM2 |
| 8.3 | C | So 1B2 is E0, F0 or F8 with battery (all, even, odd), A0, B0 or B8 without | 8.2 |
| 8.4 | B | Letters at 190: J pad with three buttons, 6 pad with six, M mouse, K keyboard, R serial, P printer, C CD (this one is poor in the scan). The letters for the pad of the Master System, tablet, ball, paddle, disk drive and the adapter for four players cannot be read in any scan (O24) | SM2, TO 83, TB 28 |
| 8.5 | B | Countries, old: letters, J = Japan and Asia, U = America, E = Europe, the rest is spaces | SM 84, TB 28 |
| 8.6 | B | Countries, from November 1994: one hexadecimal digit as a character at 1F0, the rest is spaces. Bit n of the digit is 1 if the game runs on machines whose A10001 bits 7-6 are n: bit 0 Japan NTSC, 1 Japan PAL, 2 overseas NTSC, 3 overseas PAL. 4 = only America, F = everywhere | TB 31 |
| 8.7 | C | "E" alone can be both. As a digit it means all but Japan NTSC; as a letter Europe. Overseas PAL is right in both cases. By these two papers all other signs are clear: J and U are letters, 0-9, A-D and F digits; two or more signs are letters. Which machine a game gets that runs on several is for us to choose, not a fact | 8.5, 8.6 |
| 8.8 | B | Games lock themselves: they compare what they are allowed with A10001. (C: so the hardware does not) | TB 31 |
| 8.9 | B | Sega wanted programs in pieces of 128 KB: piece 0 the even bytes, piece 1 the odd bytes of the first 256 KB, and so on. (C: two chips of 8 bits on one bus) | TB 14 |

## 9. Battery memory

| No. | | Fact | Source |
|---|---|---|---|
| 9.1 | B | Where it is: 8.2 | |
| 9.2 | B | A new cartridge has mostly FF in it, but games must not rely on it: they look for their mark and clear it themselves | Add 4, IV |
| 9.3 | R | Nothing important in the first and the last word: these are damaged most often | Add 4, IV |
| 9.4 | C | "Only odd addresses" means a memory of 8 bits on the lower half of the bus. The file with the save then has (last - first) / 2 + 1 bytes | 8.2 |
| 9.5 | B | Sega's development board 171-5642-02 has 1 MB of dynamic RAM at 000000-0FFFFF and 16 KB of battery memory at 200000-203FFF | SM 86, TO 85 |
| 9.6 | B | On this board: 1 written to A130F0 = battery memory on (green light), 3 = on and protected against writing (red light), 1 again = writing allowed. Before that, 0100 goes to A11000 (2.3) | SM 86, TO 85 |
| 9.7 | C | So bit 0 of the register switches the memory on and bit 1 protects it. Word or byte is not said for A130F0. With a word the 1 is in the lower byte, at A130F1, the address by which the register is known (general knowledge, needs a source) | 9.6 |
| 9.8 | - | Cartridges for sale, the bank registers A130F3-A130FF and EEPROM are in none of the documents: O5, O13, O18 | |

## 10. PSG

A Texas Instruments SN76489 by its registers (TO 4, 12): three tones, one noise, each with its own volume. It is write
only.

| No. | | Fact | Source |
|---|---|---|---|
| 10.1 | B | The 68000 writes bytes to C00011, the Z80 to 7F11. The PSG takes both at any time; the 68000 does not need the Z80's bus | SND 3, TO 91 |
| 10.2 | R | The two should agree who writes. (C: a tone takes two bytes, and the other processor's byte can come between them) | SND 3 |
| 10.3 | B | It can be written during a fill or copy of the picture chip | SM 28, TO 38, 42 |
| 10.4 | B | Bytes are taken at once, without waiting | GG 35 |

### Registers

A byte with bit 7 = 1 chooses a register (bits 6-4) and gives its lower four bits (3-0). A byte with bit 7 = 0 gives
the upper six bits (5-0) of the tone that was chosen; bit 6 does not matter (SND 18-20, TO 119-120, MK3 27-29, GG
36-39).

| Bits 6-4 | Register | First byte |
|---|---|---|
| 000, 010, 100 | tone 1, 2, 3: ten bits, n | 8x, Ax, Cx, then the second byte |
| 001, 011, 101 | volume of tone 1, 2, 3 | 9x, Bx, Dx |
| 110 | noise: bit 2 = kind, bits 1-0 = speed | Ex |
| 111 | volume of the noise | Fx |

### Tone, volume, noise

N is the clock of the PSG, 3.579545 MHz (1.4).

| No. | | Fact | Source |
|---|---|---|---|
| 10.5 | B | A tone is a square wave, half of the time up: N / (32 n). n counts down; at 0 the output turns round and n is loaded again (C: so a new n is heard from the next loading on). n = 254 is 440.4 Hz; the highest is n = 1, 111,861 Hz | SND 18, MK3 27, GG 35, 36, 41 |
| 10.6 | C | So a counter goes down once every 16 clocks (240 of the common clock), and n of these are half a wave | 10.5 |
| 10.7 | B | Volume v: 2 dB down for each step, 0 is loudest, 15 is off. As a factor: 10 ^ (-v / 10) | SND 19, MK3 29, GG 37 |
| 10.8 | C | The factors for 0-15: 1, 0.7943, 0.6310, 0.5012, 0.3981, 0.3162, 0.2512, 0.1995, 0.1585, 0.1259, 0.1, 0.0794, 0.0631, 0.0501, 0.0398, 0 | 10.7 |
| 10.9 | B | The noise comes from a shift register. It is cleared each time the noise register "changes". Whether a write of the same value counts is not said (expected: every write) | GG 37 |
| 10.10 | B | It is shifted N / 512, N / 1024, N / 2048 times a second for speed 0, 1, 2, and once a wave of tone 3 for speed 3. (C: so speeds 0, 1, 2 are the wave of a tone with n = 16, 32, 64. At which edge of the wave it shifts is not said; one edge, always the same) | GG 37 |
| 10.11 | ? | Genesis and Mark III manuals say "clock / 2, / 4, / 8". The same thing if their clock is N / 256; the ratio is right, "clock" is not explained. GG proves its numbers with a table of notes, so 10.10 holds (C) | SND 19, MK3 28 |
| 10.12 | B | Kind 0 ("periodic"): one shift up, 15 down, over and over. The tone is 1/16 of the shifts: 437, 218, 109 Hz for speeds 0, 1, 2; N / (512 n) for speed 3. Kind 1: white noise, with exclusive-or in the feedback | GG 37, 38, 39, 42 |
| 10.13 | C | So the register is 16 bits long in the Game Gear (for the Genesis this is taken over, no paper of the Genesis says it), and "cleared" (10.9) means one bit set and 15 not: all 0 would stay 0 for ever | 10.12 |
| 10.14 | - | From which bits the white noise is made: in none of the documents, O7 | |
| 10.15 | B | Off for sure: write 9F, BF, DF, FF | SND 20, MK3 29 |
| 10.16 | ? | After power on it is silent in the Game Gear (GG 35). The Mark III manual lets the program silence it at the start (MK3 29). For the Genesis nothing is said | as named |
| 10.17 | - | How loud it is beside the YM2612: in none of the documents, O9. For the YM2612 stereo is described (heard only at the plug for headphones, SND 4), for the PSG nothing (expected: the same on both sides) | |
| 10.18 | - | Which voltage the lower half of a wave has is not said. (C: count 0 for down and the factor of 10.8 for up, for the noise as well. The other way, minus and plus, differs only by a steady part, which a filter takes away; but it makes a change of the volume sound different while the output stands) | |

## 11. Power on and reset button

| No. | | Fact | Source |
|---|---|---|---|
| 11.1 | B | 68000, both cases: supervisor, no trace, interrupts masked at 7 (status register 27xx), stack pointer from 000000, program counter from 000004. The other registers keep what they had (at power on: anything) | UM68 5.5, 6.3.1 |
| 11.2 | B | Power on: the Z80 is in reset, 4.6 | SM 76 |
| 11.3 | B | Power on: the registers of the picture chip are 0 (this line is damaged in the scan). So bit 2 of register 1 is 0, and it is in the mode of the Mark III; its registers 11 and up cannot be written until the game sets the bit | Add 4, III |
| 11.4 | B | The reset button resets the 68000 but not the picture chip. A DMA goes on, and what a program writes to the picture chip meanwhile is lost | TB 12 |
| 11.5 | C | The work RAM outlives the reset button: Sega's rules for games ask that high scores and options do | SM, Game Standards, the part between V and VII |
| 11.6 | B | The instruction RESET of the 68000 pulls its reset line for 124 clocks and changes nothing inside it. What hangs on this line in the Genesis is not said (O20) | UM68 5.5 |
| 11.7 | - | What is in the memories at power on, in the port registers and in the bank register: O15, O20. (C: until somebody knows better, all of it 0, but `reset` = 1 as in section 4 and the four volumes 15, as 10.16) | |

## 12. Interrupts of the 68000

| Level | From | Vector at | Allowed by |
|---|---|---|---|
| 6 | start of the vertical blank | 78 | picture chip, register 1 bit 5 (IE0) |
| 4 | end of a line, counted by register 10 | 70 | register 0 bit 4 (IE1) |
| 2 | external: TH of a port, or a received byte | 68 | register 11 bit 3 (IE2), and 12.4 |

Levels: SM 9, TO 16. Vectors (C): autovectors, number 24 + level (UM68 5.1.4), four bytes each. No other level is used.

| No. | | Fact | Source |
|---|---|---|---|
| 12.1 | B | An interrupt is taken if its level is higher than the mask in the status register, between two instructions | UM68 6.3.2 |
| 12.2 | B | The picture chip hears that an interrupt is taken, but not which one. (C: it clears the highest that waits.) With a line interrupt after every line, the last one comes 14.7 us before the vertical one. If the 68000 is just taking it when the vertical one comes, the vertical one is cleared and lost, and the line interrupt is taken twice | Add 3 |
| 12.3 | B | An interrupt that came while it was switched off waits: when and how long is a matter of `vdp.md`. Waiting ones are not counted: during a DMA longer than a picture a whole vertical interrupt can be missed | XB 5 |
| 12.4 | B | External: bit 7 of the port's control register is 1 and TH is an input that changes; or RINT is 1 and a byte came (6). All three ports share the level | SM 10, 73, 75 |
| 12.5 | B | If register 0 bit 1 (M3) is 1, the same signal stops the H and V counter for reading: light guns | SM 10, 25; TO 17, 35 |
| 12.6 | ? | Which edge of TH: "when the signal HL goes high" (SM 25, TO 35). In the Game Gear the similar input acts when it falls (GG 4), and the light gun of the Mark III gives a pulse downwards (MK3 25). HL can be TH turned round inside: O22 | as named |

## 13. As a Master System

| No. | | Fact | Source |
|---|---|---|---|
| 13.1 | B | The Genesis can run Mark III and Master System games. It has no system program (BIOS): no logo, the work RAM is not cleared, and the number of the slot is not left at C000 | SM 71, TO 71 |
| 13.2 | B | Cartridge or card is chosen by hardware. It has no FM sound of its own (the YM2413 of the Japanese machine) | SM 71 |
| 13.3 | R | Sega: treat the Japanese Genesis as a Japanese Master System without FM and system program, the overseas one as a Master System without system program | SM 71 |

Everything else of these machines is in `sms.md`.

---

## Open

Questions that somebody who writes the simple version has, and that these documents do not answer. Sorted: what most
games need comes first. "Expected" is general knowledge, needs a source, and must not be taken for a fact. Nothing in
this list was read in the source of an emulator.

| No. | Question | Who needs it | Expected, needs a source | What would answer it |
|---|---|---|---|---|
| O1 | The order of the nine writes to 6000: settled, see 3.2. The table in Sega's manual is the wrong way round | all games whose Z80 plays from the cartridge | - | a second opinion does no harm: Plutiedev (Z80 side) |
| O2 | The Z80's bus: does A11100 read 0 if the bus is asked for while the Z80 is in reset? What does A11200 read? What happens to an access without the bus, and to a write to the YM2612 while it is in reset? | nearly all games once at the start | expected: 0 only if the bus is asked for and reset is let go; Sega's own program (TB 27) lets go of reset before it waits, which fits, and so do the places in the free games that start the Z80. A game that waits in reset would hang then, so the rule of section 4 is the safer one: it can only answer too early. Without the bus: nothing is written; the same for the YM2612 in reset | SpritesMind, Plutiedev |
| O3 | The Z80's interrupt: exact start and length, does IE0 matter, which byte is on the bus for mode 0 and 2? | sound of most games | expected: one line from the start of the vertical blank, whatever IE0 says; the byte is FF | SpritesMind |
| O4 | The clock of the YM2612 | the pitch of all music | expected: that of the 68000. With Yamaha's 8 MHz everything would be 4 % too high | SpritesMind, a tuned console; see also `fm.md` |
| O5 | Battery memory in cartridges for sale: is it there without A130F1? What if the ROM is larger than 2 MB and lies in the same place? What do the other bytes of an 8-bit memory read? Which heads are wrong? | all games that save | expected: there from the start unless the ROM reaches to 200000; then A130F1 bit 0 chooses it, bit 1 protects it. A handful of heads are wrong and need a list | Plutiedev (saving), Sonic Retro, SpritesMind |
| O6 | Mirrors: work RAM, sound RAM at 2000, YM2612 at 4004-5FFF, bank register beside 6000, picture chip and PSG in C00000-DFFFFF, ROM beyond its size | quite a few games: work RAM and sound RAM | expected: work RAM every 64 KB from E00000; sound RAM a second time at 2000-3FFF; YM2612 every 4 bytes; bank register at 6000-60FF; picture chip every 32 bytes, PSG at the odd addresses 11-17 of them; ROM repeats at the next power of two | Plutiedev, SpritesMind |
| O7 | White noise: which bits of the 16 are combined, which bit is the output, which one is set at the start? | every game with drums or effects on the PSG | expected: bits 0 and 3, output bit 0, new bit at the top, start with the top bit alone. The original chip of Texas Instruments is shorter by a bit. Until then the simple version takes this | SMS Power (SN76489) |
| O8 | Pad with six buttons: after how long without a change of TH does it start again, and with which step if TH is 0 then? What is in step 9 and after it? | all games for six buttons; and games that read a pad with three buttons more than once a picture | expected: about 1.5 ms; then it is in step 1 if TH is 1, in step 2 if TH is 0. Step 9 is as step 1, and it goes on from there | Plutiedev (controllers), measurements on SpritesMind |
| O9 | How loud is the PSG beside the YM2612? Which filter comes after both? | every game, for the ear | expected: differs between models; the first one is said to sound best | SpritesMind, measurements of a console |
| O10 | Tone with n = 0. Does the first byte act before the second comes? What does a byte with bit 7 = 0 do after a volume or noise byte? | games that play samples through the PSG; some effects | expected: 0 acts like 1 here (1024 in the original chip), so the output seems to stand still; the first byte acts at once; the data byte goes to the register chosen last, its lower four bits | SMS Power (SN76489) |
| O11 | What does the 68000 read where nothing is, and in the bits that a register does not have (A11100 bits 15-9 and 7-0, upper byte of A100xx)? Which addresses stop the machine (2.2)? | a few games by mistake; protection of some | expected: the word that was last on the bus, mostly the next instruction; the version and port bytes appear on both halves. Never stop in the simple version | Plutiedev, SpritesMind (open bus) |
| O12 | What an access to the window costs the Z80 and the 68000; what it does during DMA | speed of samples; few games break | expected: about 3 clocks more for the Z80 and about 10 lost for the 68000 | SpritesMind (measurements) |
| O13 | EEPROM instead of battery memory: which games, which chips, on which address bits? | about two dozen games that save, sports most of all | expected: serial chips of 128 bytes to 8 KB with two wires near 200000 | lists on SpritesMind and Plutiedev; data sheets of 24C01-24C65 |
| O14 | Words of the 68000 to A00000-A0FFFF, writes and reads | some games write words by mistake | expected: the upper byte goes to the even address, the lower is lost; a read gives the byte twice | Plutiedev, SpritesMind |
| O15 | Port registers: values at power on. Do output bits and bit 7 read back what was written? | games that test A10008 to tell reset from power on | expected: data and control 0, send FF, others 0; outputs read back | Plutiedev, SpritesMind |
| O16 | PAL: 312 lines (TO 14) or 313? | speed of PAL games, sound against picture | expected: 313 without interlace, 49.70 Hz. The ancestor of the picture chip has 313 (TMS 3.6.2), and Sega's table has another wrong number in the same rows: 312 - 224 is 88, not 98 | measurements on SpritesMind, SMS Power |
| O17 | Refresh and waits of the 68000: ROM, work RAM, the Z80's side, the YM2612 | exact timing only | expected: no waits for ROM and RAM but about 2 clocks in 128 for refresh; 1 to 2 more on the Z80's side | SpritesMind (measurements) |
| O18 | Bank registers A130F3-A130FF | one game of 5 MB, and new free games | expected: seven registers for 080000-3FFFFF, 512 KB each, the value is the number of the 512 KB piece; at the start piece n in place n | Plutiedev (beyond 4 MB) |
| O19 | TAS on memory: does the machine carry out the write of its undivided cycle? | two or three games | expected: no, neither on work RAM nor on the Z80's side | SpritesMind, Plutiedev |
| O20 | Reset button and RESET: what happens to the Z80, the YM2612, the PSG, the bank and battery registers? What is in the memories at power on? | few | expected: the button puts the Z80 and YM2612 into reset; memory stays. At power on the memory holds anything; 0 is a fair choice | SpritesMind |
| O21 | TMSS: what is locked until "SEGA" is at A14000, and what does A14101 do? | no game, if the version is 0 (5.3) | expected: any access to the picture chip stops the machine until it is written. A14101 bit 0 chooses cartridge or built-in program. Leave both out | Plutiedev, Sonic Retro |
| O22 | Edge of TH for the interrupt, and that an output does not make one | light guns, modem | expected: falling edge at the plug | SpritesMind |
| O23 | Files in the format .smd (interleaved). Not a thing of the machine: nothing in Sega's papers | old files only | expected: 512 bytes in front, then blocks of 16 KB, in each first the 8 KB of odd bytes, then the 8 KB of even ones. File size mod 1024 = 512 gives them away, and "SEGA" is not at 100 | description of the copier's format on SMS Power or Sonic Retro |
| O24 | The letters at 190 that cannot be read (8.4) | only a menu that shows them | expected: 0 pad of the Master System, 4 adapter for four players, T tablet, B ball, V paddle, F disk drive | Plutiedev (ROM head), a better scan |

Two ways to answer some of them without the web: O2, O5 and O6 with the free games and test programs that
`tools/fetch.sh` gets, by watching which choice gives sensible addresses (O1 was settled this way); O9, O12, O16 with a
console.

## What was left out

- `sn76489.txt` lies beside the other documents but is not in the list of sources of this project. Its first page says
  that it is the manual of a program that imitates the chip. It was closed there; nothing in this sheet comes from it.
  It may have an answer to O7 and O10: whoever keeps the list has to decide.
- Mouse (a whole driver with its handshake is in TB 27), adapter for four players, keyboard, modem, CD and 32X: not
  needed here.
- The fixed registers of the picture chip, DMA and the order of its interrupts: `vdp.md`.
