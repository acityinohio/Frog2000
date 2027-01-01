# Facts: the Genesis around its chips

Everything of the machine that is not a processor, the picture chip or the YM2612: clocks, memory, the bus of the Z80,
controllers, the cartridge and its battery memory, the PSG, start and reset. In our own words, for writing the C version
from. No source of an emulator was read for it.

The papers of the makers came first. On 2026-12-31 what people of the community measured and wrote down was added; most
of the facts at the ends of the sections come from there.

## How to read it

Each fact has a number, a mark and a source. Numbers never change, so facts that came later stand out of order.

| Mark | Meaning |
|---|---|
| B | behaviour: what the machine does, as a document says |
| R | rule for programmers. The document says what a game should do, not what happens if it does not |
| C | computed or concluded here, from the facts named |
| ? | the scan is unclear, or documents disagree; the text says what is not sure |
| M | measured on a console by the person named |
| P | read from a photograph of the chip by the person named |
| S | said by the person named, without telling how he knows it: his belief, or what is told in the community |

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
| PD name | Plutiedev, the pages of Sik about programming the console (`pl-name.txt`) |
| KAB | Kabuto of TiTAN, hardware notes 1.5, written while the demo Overdrive 2 was made: four years of tests on his consoles (`pl-mirror_kabuto-hardware-notes.txt`; mirror on Plutiedev) |
| p=n | post n of the forum SpritesMind (gendev.spritesmind.net), with the name of its writer. Read as reports: `web-z80-bus.txt`, `web-pad-eeprom.txt`, `web-vdp-status.txt`, `web-video-timing.txt` |
| SMSP | SMS Power, page SN76489, and Charles MacDonald's notes on the Master System there (`web-psg.txt`, `web-sms.txt`, `web-sms2.txt`) |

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
| 1.6 | B | Lines in a picture: 262 (NTSC), 312 (PAL). Shown: 224 of them, in PAL 240 if chosen. The ancestor of the picture chip has 313 lines for PAL, and so has this one: 1.11 | TO 14; TMS 3.6.2 |
| 1.7 | B | The clocks of two consoles differ by up to one picture in about two minutes, so no game can depend on the exact frequency | XB 4 |
| 1.8 | B | The time of the 68000 is not regular either: refresh of dynamic memory and the Z80 reaching for the cartridge ("sound DMA") take cycles from it. No numbers are given here; they are in 1.9 and 3.16 | XB 4 |
| 1.9 | M | "Something on the bus" takes 2 of every 128 clocks of the 68000: the next access after them is 2 clocks longer. Not while it writes to the picture chip, and no sign of it during a DMA. Code in the work RAM is a little slower still. All together it does about 480 clocks of work in a line instead of 488 4/7 | KAB, the bus system |
| 1.10 | M | The YM2612 makes a sample in 144 clocks of the 68000, or 67.2 of the Z80. (C: that is 6 x 24 clocks of the 68000, so this is its clock; 1008 of the common clock, 53,267 samples a second in NTSC) | KAB, the YM2612 (33.6 clocks of the Z80 are half of it); PD ym2612-operations |
| 1.11 | M | NTSC: 262 lines. PAL: 313, with 224 and with 240 lines shown. So the 312 of 1.6 is wrong, like Sega's 98 in the same row. Interlace is not said | Nemesis p=35660; for NTSC also Jorge Nuno p=7843 with an oscilloscope |

With one common clock everything is a whole number (C, from 1.4 to 1.6):

| | NTSC | PAL |
|---|---|---|
| common clock | 53,693,175 Hz (15 x 3,579,545) | 53,203,425 Hz (12 x 4,433,618.75) |
| 68000 | / 7 | / 7 |
| Z80, PSG | / 15 | / 15 |
| line | 3420 = 488 4/7 clocks of the 68000 = 228 of the Z80 | the same number, 64.28 us |
| picture | 262 lines, 59.92 Hz | 313 lines (1.11), 49.70 Hz |

`md.h` has 53,203,424 for PAL: one part in 53 million less, which nobody can notice.

The clock of the YM2612 is not in Sega's papers; Yamaha's say "8 MHz" as an example. It is that of the 68000 (1.10).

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
| 2.1 | R | "Forbidden" and "reserved" is all the manuals say about the gaps. They give no mirrors and no values for reads: see 2.7 to 2.11, O6 | SM 1-4 |
| 2.2 | B | An access to an address where nothing answers may stop the 68000 for good: it waits for DTACK, which never comes. Which addresses these are is not said | SM, note "SUPER TARGET IC 19", 2/9/1993 |
| 2.3 | B | A11000 bit 8, write only: 0 = cartridge with ROM, 1 = development cartridge with dynamic RAM (the machine then makes its refresh signal). Byte access works. Games for sale have ROM and need nothing here | SM 76, TO 76 |
| 2.4 | B | The picture chip can fetch for DMA from 000000-3FFFFF and FF0000-FFFFFF. The 68000 stands still for that time | SM 26, TO 36 |
| 2.5 | B | When the 68000 writes a byte, the same byte is on both halves of its data bus; only one of the two strobes is active. So a byte written to A11100 or A11200 brings its bit 0 to bit 8 of the word | UM68 table 3-1 |
| 2.6 | B | The 68000 has 24 bits of address. The upper byte of a long word used as an address counts for nothing. Programs rely on it: the SGDK sample has its variables at E0FF0000, that is FF0000 | UM68 3.1; FREE, 1A8 in the head of `sgdk_cube3d.bin` |
| 2.7 | S | Nobody answers (2.2) at 800000-9FFFFF, A15000-A15FFF, B00000-BFFFFF "as well as a bunch of other ranges": there the 68000 stands for ever, unless the cartridge answers. For 000000-7FFFFF and A13000-A130FF the console answers itself | PD cartridge-slot; B00000 also Sik p=35205. Mask of Destiny agrees (2019, same thread) |
| 2.8 | S | C00000-DFFFFF: address bit 4 chooses, 0 the picture chip, 1 the PSG; bits 8-15 do not matter. If one of the bits 5-7 or 16-18 is 1, the machine stands. It also stands if the PSG is read or the counter written. The writer says that he did not try it. The PSG is at C00011, 13, 15 and 17 | byuu p=35205; SMSP for the four addresses |
| 2.9 | S | A10020-A100FF is probably A10000-A1001F again and again, since only address bits 1-4 are looked at. "Not 100% sure" | Sik p=35205 |
| 2.10 | M | The cartridge has a line of its own for A13000-A130FF, 256 bytes; near it, but outside, the bus stands | 8bitwizard p=2841, from his own cartridge; PD cartridge-slot, a130xx-usage |
| 2.11 | M | Where nobody drives the bus, the word that was on it last is read. For `move.w address,Dn` that is the next instruction, since the 68000 fetches it before it reads the operand. Seen at C00018 and C0001C, and in the upper 6 bits of the status. Now and then all bits are 1, probably when the Z80 was on the bus in between | KAB, the VDP ports |
| 2.12 | C | So the bits that nobody drives are the word that the 68000 fetched last: the one behind the instruction with all its extension words. A fast version knows it from the program counter | 2.11 |
| 2.13 | S | TAS: on most consoles the write of its undivided cycle does not happen, it only sets the flags. On the Mega Drive 3, board VA2, it writes. Which addresses that means is not said. (C: all of them, since it is said of the console and not of a memory) | PD hardware-issues |
| 2.14 | ? | A11000: no effect was seen on a console without TMSS, board VA6 (M). Somebody else remembers that the 68000 ran at a third of its speed with it, on boards up to VA4 (S) | KAB, footnote 3 (Kabuto; Jorge) |
| 2.15 | S | "The E00000-FFFFFF range (which is work RAM)": no output enable goes to the cartridge there. (C: that agrees with the rough map, so the 64 KB lie there again and again) | PD cartridge-slot |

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
| 8000-FFFF | A08000-A0FFFF: forbidden (3.23) | window of 32 KB to the memory of the 68000 |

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
| 3.9 | B | Each access to the window takes the bus from the 68000 for a moment (bus request, grant, acknowledge). What it costs both processors: 3.16 | Add 5, 1.8 |
| 3.10 | B | If the 68000 uses A10000-A100FF just before such an access, the access is cut from 250 ns to 110 ns, and the Z80 reads or writes wrong data. So games take the Z80's bus before they read the pads. (C: a good game never shows this; the simple version need not copy it) | TB of 9/7/90 "Reading the controller pads", Add 5 |
| 3.11 | R | The busy flag of the YM2612 is only good when read at 4000. At 4001 it may say "not busy" too early | TB 11 |
| 3.12 | R | During a DMA from the memory of the 68000 a game should hold the Z80's bus. (C: that keeps the Z80 away from the window, 3.8; a fill or copy inside the picture chip does not need it) | Add 4, I |
| 3.13 | M | The 68000 writes a word: the upper byte goes to the even address, the lower byte is lost, the odd address stays as it was. BEEF at A00002 gives BE there and leaves A00003 alone | Miquel (2019, Mega Drive 1, with the bus held) and the test program of Mask of Destiny, both p=36194; `gen-hw.txt` quoted there |
| 3.14 | ? | The 68000 reads a word: the byte of the even address twice (S). Why: the chip between the two buses takes the upper strobe of the 68000 as address bit 0 of the Z80's side (P) | `gen-hw.txt`, quoted by Eke p=36194; HardWareMan p=36194 |
| 3.15 | S | Without the bus (4.4) a read gives what 2.11 says, mostly the next instruction. What a write does is not said. (C: it cannot reach the memory, whose address lines the Z80 drives, so nothing) | Eke p=36194, about a test of Miquel that had gone wrong for this reason |
| 3.16 | M | An access of the Z80 to the bus of the 68000 takes it 2 to 5 clocks more, 3.3 on average, and costs the 68000 about 11. Reads and writes are alike. On a Mega Drive 3 it is a little less than 3 for the Z80. Kabuto's own player of samples is too fast without it, and "a default value of 3.3" is enough for it | KAB, the bus system and footnote 1 (with the formula for each case) |
| 3.17 | M | If the picture chip does DMA from the memory of the 68000, or the 68000 stands at a port of the picture chip, the Z80 waits until this is over | KAB, the bus system |
| 3.18 | M | The Z80 and the work RAM: writes work, reads always fail. What they give: FF, but it "varies by system" | Mask of Destiny ("different machines") and Stef, both 2019; bgvanbur; all p=35205 |
| 3.19 | S | The Z80's way to the picture chip and the PSG (7F00-7FFF) goes over the bus of the 68000, too. (C: so 3.16 and 3.17 hold for it) | PD hardware-issues, "PSG is on the 68000 bus" and "Z80 and DMA bus clash". The PSG is at 7F11, 13, 15, 17: SMSP |
| 3.20 | M | If the Z80 reaches for the bus while a DMA begins or runs, the DMA can fetch wrong words, or the work RAM can change. Rare with a normal game, worse on early consoles. (C: a fault that no game wants; the simple version leaves it out) | KAB, footnote 2; PD hardware-issues, using-the-z80 |
| 3.21 | S | The Z80 at A00000-A1FFFF through its window: the machine stands, and no game does it | Stef p=35205 |
| 3.22 | M | More to 3.11: in the first consoles the busy flag can only be read at 4000, in the later ones, where the chip is part of a larger one, at all four addresses. A game that reads elsewhere plays its music at another speed on one of the two | Eke p=30937; PD hardware-issues |
| 3.23 | S | For the 68000 the address bit A15 does not matter in A00000-A0FFFF. (C: so A08000-A0FFFF is A00000-A07FFF again, not the window.) He had not tried it | byuu p=35205 |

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
| A11200 bit 8 | 0: the Z80 is held in reset. 1: it is let go | see 4.18 |

Source: SM 76, TO 76. As words the values are 0100 and 0000; bytes at A11100 and A11200 (bit 0) work too.

| No. | | Fact | Source |
|---|---|---|---|
| 4.1 | ? | The sound manual gives the read value the other way round and names "bit 0". Corrected by Sega: 0 = the 68000 can use the bus; bit 8 of a word, bit 0 of a byte. Sega's own pad programs do so: they test bit 0 of the byte at A11100 and wait until it is 0 | SND 2, TB 29, TB 29A, TB 27 |
| 4.2 | B | A Z80 gives its bus away at the end of the machine cycle in which it is asked, so after some clocks. (C: the simple version may let the read say 0 at once: 4.15) | UMZ 11 |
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
otherwise (but see 4.16). The 68000 reaches A00000-A07FFF if `bus` is 1, whatever `reset` is (4.16); else see 3.15.

### Interrupt of the Z80

| No. | | Fact | Source |
|---|---|---|---|
| 4.11 | B | The Z80 has one source of interrupts: the vertical one of the picture chip, once a picture (about 16 ms). Line interrupts do not reach it, and the timers of the YM2612 do not either | SND 1, SND 4 |
| 4.12 | ? | It lasts "64 ms" (three scans). C: microseconds must be meant, since 64 ms is longer than the 16 ms from one to the next. 64 us is one line, 228 clocks of the Z80 | SND 1 |
| 4.13 | B | The line has a level, it is not stored. If interrupts are off during the whole 64 us, this one is lost. If the program is done and switches them on again within them, it is taken a second time | UND 5.2 |
| 4.14 | B | Mode 1 jumps to 0038. Mode 0 and 2 take a byte from the data bus; nothing is said about who puts one there (O3) | UMZ 19 |
| 4.15 | M | The grant comes 0 or 1 instructions of the 68000 after the request: sometimes one read of A11100 still says 1. (C: the simple version lets the first read say 0) | Mask of Destiny (2015) p=27567 |
| 4.16 | S | While the Z80 is in reset it never gives the bus: who waits for it there waits for ever, and its memory cannot be reached. Ask for the bus and let go of reset, then it works. The two lines have nothing to do with each other. (C: this contradicts 4.6. No game can wait in reset or need such a write, or it would not run on a console. So a version that says "granted" and lets the write through is right for every game, and cannot fail if 4.16 is wrong. Without the request there is no access, 4.15 and 3.15) | Sik p=27567, PD using-the-z80; Stef p=27567 |
| 4.17 | ? | The other bits of A11100: not all 0, "at least one buggy game" needs that (M). Somebody else has bits 15-9 as 0 and bits 7-0 as 2.11 (S). Taken: all 15 bits as 2.11 | Mask of Destiny (2015) p=27567; byuu p=35205 |
| 4.18 | S | A11200 read: bit 8 is the bit as it was written. "Should", not tried. The other bits as in 4.17 | byuu p=35205 |
| 4.19 | S | A byte counts at the even address only (bit 0 of it is bit 8 of the word); at A11101 and A11201 it does nothing | byuu p=35205; Chilly Willy p=14698 for bit 0 |
| 4.20 | S | Step 4 of 4.9 has to last 192 clocks of the 68000. Below that one console made "weird noises"; another one had no trouble. (C: so 4.10 is 25 us. The time does not matter to a version that resets at once) | Sik, TmEE (2019) p=27567; PD using-the-z80 |
| 4.21 | S | The Z80 gives its bus away between two accesses, also in the middle of an instruction. A word that it writes can be half done then. (C: the simple version ends the instruction first: a good game cannot depend on it, since it does not know where the Z80 is) | PD using-the-z80; 4.2 |
| 4.22 | ? | The interrupt line goes on at the same moment as the frame interrupt, when H is 02 in the first line behind the picture, and off again a line later at the same place, whether the Z80 took it or not. "Needs to be confirmed". It agrees with 4.12. Whether IE0 matters is not said (O3) | Eke (2010) p=11687 |
| 4.23 | S | The byte for the modes 0 and 2 is FF: mode 0 does RST 38, mode 2 takes its address from I x 256 + FF | SMSP, InterruptVectors, and Charles MacDonald's notes |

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
| 9 | 1 | not valid: must not be used | | | | 6.17 |

| No. | | Fact | Source |
|---|---|---|---|
| 6.9 | B | The table. In step 6 a pad with three buttons gives 0, 0, down, up: a game knows the pads apart by down and up both being 0 | TB 27, 4 |
| 6.10 | ? | When the pad starts again with step 1 is not described: see 6.14 to 6.17. Sega wants this pad to be read in the vertical interrupt, once a picture (C: so the time-out is shorter than 16 ms) | XB 9 |
| 6.11 | B | Identification: read bits 3-0 with TH = 1 and with TH = 0. Code bit 3 = right or left, bit 2 = down or up (TH = 1); bit 1 = right or left, bit 0 = down or up (TH = 0). D: pad, three or six buttons. 3: mouse. 7: adapter for four players. F: nothing, or a pad of the Master System | Add 1, TB 27 |
| 6.14 | M | After how long without a change of TH the pad starts again. Sega's pad: 4201 and 4159 (hexadecimal), another maker's: 2B7B and 2C28. The unit is not written there. (C: the other numbers of this list are clocks of the 68000, 4 for a NOP. Then it is 2.20 and 2.18 ms, and 1.45 and 1.47 ms) | r57shell p=28668 |
| 6.15 | S | It is a resistor and a capacitor, so the time varies from pad to pad and with the temperature | Mask of Destiny p=31672 |
| 6.16 | S | If TH is 0 when the time is over, the pad goes on with step 2, else with step 1 | Sik p=31672 |
| 6.17 | M | Sega's pads can be left after any step and are right again a sixtieth of a second later. Some of other makers cannot: they need all four rounds of TH 0 and 1. (C: so there the pad counts four rounds and begins again by itself. That is step 9 = step 1 of the next round, and the simple version does the same) | Chilly Willy p=31672 |
| 6.18 | ? | Step 8 as 0000 instead of 1111 stands in one post and is taken back in the next. The table of Sega stands | TmEE, Chilly Willy p=31672 |
| 6.19 | M | More to 6.7: 4 clocks between the write and the read are enough for Sega's pads, and after a read none are needed | r57shell p=28668 |
| 6.20 | M | TH does not change by itself, also not with the reset button. Only power on sets the port back | TmEE p=31672 |
| 6.21 | S | The data register reads the pins of all bits, inputs and outputs. This agrees with 6.12 | PD io-ports |
| 6.22 | S | A pin that was an output with 0 and becomes an input stays 0 for a moment, since only a resistor pulls it up. One game (Decap Attack) needs that for TL. (C: with a pad plugged in TL is driven by the pad; the simple version changes at once) | PD hardware-issues |
| 6.23 | S | A pad with six buttons that is plugged in or switched on while Mode is held down behaves like one with three | PD controllers |
| 6.24 | S | More codes to 6.11: 0 light gun Menacer, 1 light gun Justifier, 5 and B things for the Saturn, A printer, C a pad after a reset in the middle of its steps | PD peripheral-id |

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

| No. | | Fact | Source |
|---|---|---|---|
| 6.25 | S | Before each byte, sent or received, the serial register has to be read, or the port may send or give the byte of last time. (Only the modem uses it) | PD io-ports |

## 7. Security program (TMSS)

| No. | | Fact | Source |
|---|---|---|---|
| 7.1 | R | A game reads A10001 at its start. If the version (bits 3-0) is not 0, it writes the long word "SEGA" (53454741) to A14000. This is called the American security software | SM 82, TO 82 |
| 7.2 | - | What the machine does if a game does not, and the register A14101, are in none of the documents: O21 | |
| 7.3 | S | A console with this program does not start a cartridge without "SEGA" at 100 | PD rom-header |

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
| 8.4 | B | Letters at 190: J pad with three buttons, 6 pad with six, M mouse, K keyboard, R serial, P printer, C CD (this one is poor in the scan). The letters for the pad of the Master System, tablet, ball, paddle, disk drive and the adapter for four players cannot be read in any scan: 8.10 | SM2, TO 83, TB 28 |
| 8.5 | B | Countries, old: letters, J = Japan and Asia, U = America, E = Europe, the rest is spaces | SM 84, TB 28 |
| 8.6 | B | Countries, from November 1994: one hexadecimal digit as a character at 1F0, the rest is spaces. Bit n of the digit is 1 if the game runs on machines whose A10001 bits 7-6 are n: bit 0 Japan NTSC, 1 Japan PAL, 2 overseas NTSC, 3 overseas PAL. 4 = only America, F = everywhere | TB 31 |
| 8.7 | C | "E" alone can be both. As a digit it means all but Japan NTSC; as a letter Europe. Overseas PAL is right in both cases. By these two papers all other signs are clear: J and U are letters, 0-9, A-D and F digits; two or more signs are letters. Which machine a game gets that runs on several is for us to choose, not a fact | 8.5, 8.6 |
| 8.8 | B | Games lock themselves: they compare what they are allowed with A10001. (C: so the hardware does not) | TB 31 |
| 8.9 | B | Sega wanted programs in pieces of 128 KB: piece 0 the even bytes, piece 1 the odd bytes of the first 256 KB, and so on. (C: two chips of 8 bits on one bus) | TB 14 |
| 8.10 | S | All letters at 190: J pad with three buttons, 6 with six, 0 pad of the Master System, A analog stick, 4 adapter for four players, G light gun, L Activator, M mouse, B ball, T tablet, V paddle, K keyboard, R serial, P printer, C CD, F disk drive, D download (not sure) | PD rom-header |
| 8.11 | S | The old letters for countries can stand anywhere in the three bytes from 1F0, with spaces between them. "E" alone can be taken for Europe | PD rom-header |
| 8.12 | S | "SEGA SSF" at 100 marks a new game that uses the bank registers (`cartridges.md` 2.5) | PD beyond-4mb |

## 9. Battery memory

| No. | | Fact | Source |
|---|---|---|---|
| 9.1 | B | Where it is: 8.2 | |
| 9.2 | B | A new cartridge has mostly FF in it, but games must not rely on it: they look for their mark and clear it themselves | Add 4, IV |
| 9.3 | R | Nothing important in the first and the last word: these are damaged most often | Add 4, IV |
| 9.4 | C | "Only odd addresses" means a memory of 8 bits on the lower half of the bus. The file with the save then has (last - first) / 2 + 1 bytes | 8.2 |
| 9.5 | B | Sega's development board 171-5642-02 has 1 MB of dynamic RAM at 000000-0FFFFF and 16 KB of battery memory at 200000-203FFF | SM 86, TO 85 |
| 9.6 | B | On this board: 1 written to A130F0 = battery memory on (green light), 3 = on and protected against writing (red light), 1 again = writing allowed. Before that, 0100 goes to A11000 (2.3) | SM 86, TO 85 |
| 9.7 | C | So bit 0 of the register switches the memory on and bit 1 protects it. Word or byte is not said for A130F0. With a word the 1 is in the lower byte, at A130F1, the address by which the register is known (`cartridges.md` 4.7) | 9.6 |
| 9.8 | - | Cartridges for sale, the bank registers A130F3-A130FF and EEPROM are in none of the makers' documents. They are in `cartridges.md` | |
| 9.9 to 9.18 | - | What the community found out about cartridges for sale is in `cartridges.md`: kinds of memory in the head (4.2, 4.4 there), battery memory and A130F1 (part 4), more than 4 MB (2.5 to 2.7), programs that repeat (2.2, 2.3), A130xx (6.1), EEPROM with the table of games (part 5) | |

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
| 10.9 | B | The noise comes from a shift register. It is cleared each time the noise register "changes". Whether a write of the same value counts: 10.22 | GG 37 |
| 10.10 | B | It is shifted N / 512, N / 1024, N / 2048 times a second for speed 0, 1, 2, and once a wave of tone 3 for speed 3. (C: so speeds 0, 1, 2 are the wave of a tone with n = 16, 32, 64. At which edge of the wave it shifts is not said; one edge, always the same) | GG 37 |
| 10.11 | ? | Genesis and Mark III manuals say "clock / 2, / 4, / 8". The same thing if their clock is N / 256; the ratio is right, "clock" is not explained. GG proves its numbers with a table of notes, so 10.10 holds (C) | SND 19, MK3 28 |
| 10.12 | B | Kind 0 ("periodic"): one shift up, 15 down, over and over. The tone is 1/16 of the shifts: 437, 218, 109 Hz for speeds 0, 1, 2; N / (512 n) for speed 3. Kind 1: white noise, with exclusive-or in the feedback | GG 37, 38, 39, 42 |
| 10.13 | C | So the register is 16 bits long in the Game Gear (for the Genesis this is taken over, no paper of the Genesis says it), and "cleared" (10.9) means one bit set and 15 not: all 0 would stay 0 for ever | 10.12 |
| 10.14 | - | From which bits the white noise is made: 10.21 | |
| 10.15 | B | Off for sure: write 9F, BF, DF, FF | SND 20, MK3 29 |
| 10.16 | ? | After power on it is silent in the Game Gear (GG 35). The Mark III manual lets the program silence it at the start (MK3 29). For the Genesis nothing is said | as named |
| 10.17 | - | How loud it is beside the YM2612: 10.24. For the YM2612 stereo is described (heard only at the plug for headphones, SND 4), for the PSG nothing (expected: the same on both sides) | |
| 10.18 | - | Which voltage the lower half of a wave has is not said. (C: count 0 for down and the factor of 10.8 for up, for the noise as well. The other way, minus and plus, differs only by a steady part, which a filter takes away; but it makes a change of the volume sound different while the output stands. Decided: 0 and the factor, see the head of `psg.c`) | |
| 10.19 | S | Every byte works at once. The first byte of a tone changes its lower four bits and leaves the upper six; the second one does not wait for a first: it goes to the register that was chosen last, again and again. After a volume or the noise was chosen, a byte with bit 7 = 0 sets that from its lower four or three bits. Two games need it (Alex Kidd in Miracle World, Micro Machines) | SMSP |
| 10.20 | S | A tone with n = 0 or 1 does not swing: its output stays up, and changes of the volume are heard as samples. As the clock of the noise (speed 3) tone 3 with n = 1 works like any other: 6991 Hz for the periodic one. (C: After Burner II plays its samples in this way, with all three tones at once: found by running it) | SMSP |
| 10.21 | S | Noise: 16 bits. The lowest bit is the output. At a shift all move down by one, and at the top comes in: for white noise bit 0 exclusive-or bit 3, for the periodic one bit 0. It shifts when its own square wave goes up. Charles MacDonald recorded a Master System, a Game Gear and a Genesis: all three have this noise (M) | SMSP |
| 10.22 | S | Every write to the noise register, by either kind of byte, sets the shift register to 8000 | SMSP |
| 10.23 | S | In Sega's chips the tones and the noise register are 0 after power on, the volumes 15: silent | SMSP |
| 10.24 | M | All four channels at their loudest together are as loud as one channel of the YM2612 at its loudest (Nemesis). How he compared is not told. (C: here from the lowest to the highest value: 4 x 4096 = 16,384 beside -8192 to 8160) | SpritesMind p=6021 |
| 10.25 | B | Game Gear, port 06: bits 7-4 send noise, tone 3, 2, 1 to the left, bits 3-0 the same to the right; 1 is on. Only at the headphones: the speaker always has all | GG 6, 11; SMSP |
| 10.26 | M | The steps of 2 dB were found at a Master System 1 and a Mega Drive. A Master System 2 has the three loudest steps alike, a fault of its amplifier (not done here). The list of numbers at SMS Power has a slip at step 7 (6568 for 6538) (C) | SMSP |
| 10.27 | S | The outputs of the real chip do not stand still but sink slowly towards the middle, since a capacitor is behind them. (C: `sound.c` takes the steady part away, below 8 Hz; how fast the console does it is in no document) | SMSP |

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
| 11.8 | S | The cartridge has two lines for reset. Power on pulls both. The button pulls one: it resets both processors and the YM2612, but neither the picture chip nor the PSG. (C: the Z80 then is as after power on, in reset without the bus requested. The registers of the ports keep their values, 6.20) | PD cartridge-slot |
| 11.9 | S | The memories hold garbage after power on, work RAM, picture memory and the Z80's. (C: 0 is a fair choice; most copiers and other programs do that, and a game that needs something else does not run on a console) | PD hardware-issues, vdp-setup; for the Z80's also SMSP |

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
| 12.6 | ? | Which edge of TH: "when the signal HL goes high" (SM 25, TO 35). In the Game Gear the similar input acts when it falls (GG 4), and the light gun of the Mark III gives a pulse downwards (MK3 25). HL can be TH turned round inside. See 12.8 | as named |
| 12.7 | M | A waiting interrupt goes away only when the 68000 takes one: not by reading the status, not by switching it off, not with the next picture. When the 68000 acknowledges, the picture chip clears the one whose level it asks for itself at this moment. This agrees with 12.2 | Eke (2010) p=11687, with a program of his own; that it ran on a console is not said for each test |
| 12.8 | S | External: when TH of a port is an input and goes from 1 to 0. Tried for the counter that stops (12.5) with TH of port 2 (M). This answers 12.6 | PD io-ports; Eke p=11687 |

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
this list was read in the source of an emulator. Settled since the first round, with the place of the answer: O1 (3.2),
O4 (1.10), O12 (3.16, 3.17), O14 (3.13, 3.14), O16 (1.11), O19 (2.13), O22 (12.8), O24 (8.10). O5, O13, O18 and O23 are
about cartridges and files, and went to `cartridges.md`: 2.5, part 4, part 5, 1.2 to 1.5, and its list of what is open.
These numbers are not used again.

| No. | Question | Who needs it | Expected, needs a source | What would answer it |
|---|---|---|---|---|
| O2 | The Z80's bus. Nearly settled: 4.15 to 4.19, 3.15. Left: what a write to the YM2612 does while it is in reset; whether 4.6 or 4.16 is right about the memory in reset | nothing that runs on a console | expected: it is lost. Taken: it is written, which only a faulty game could notice | a test on a console |
| O3 | The Z80's interrupt: begin and end are 4.22, but "to be confirmed"; the byte is 4.23. Does IE0 matter? | sound of most games | expected: no, it comes whatever IE0 says | SpritesMind |
| O6 | Mirrors: sound RAM at 2000, YM2612 at 4004-5FFF, bank register beside 6000. For the others see 2.8, 2.9, 2.15 and `cartridges.md` 2.2, which are beliefs, too | quite a few games: sound RAM | expected: sound RAM a second time at 2000-3FFF; YM2612 every 4 bytes; bank register at 6000-60FF | SpritesMind |
| O7 | answered: 10.21, 10.22 | | | |
| O8 | Pad with six buttons: 6.14 to 6.17 have nearly all. Left: the unit of the numbers in 6.14, and what is after step 9 on Sega's own pad | games that read a pad with three buttons more than four times within 2 ms | expected: step 9 is as step 1, and it goes on from there | a console and a pad |
| O9 | How loud the PSG is: 10.24. Open: which filter comes after both chips? | every game, for the ear | the first console has a simple one, the Mega Drive 2 one of second order (`fm.md` 132), no numbers. Until then: none, only the steady part goes | measurements of a console |
| O10 | answered: 10.19, 10.20. Left: does the output go up at once when n = 0 or 1 is written, or when the counter is through? | a sample may begin up to 5 ms late | done: when the counter is through | SMS Power |
| O11 | What the 68000 reads where nothing is: 2.11, 2.12, 4.17. Left: the upper byte of A100xx. The simple version never stops the machine (2.7, 2.8) | a few games by mistake | expected: the version and port bytes appear on both halves | SpritesMind (open bus) |
| O15 | Port registers: values at power on. (Reading back: 6.12, 6.21) | games that test A10008 to tell reset from power on | expected: data and control 0, send FF, others 0 | SpritesMind |
| O17 | Waits of the 68000 on the Z80's side and at the YM2612, and in the work RAM ("a little slower", 1.9). Refresh is 1.9 | exact timing only | expected: 1 to 2 clocks more on the Z80's side | SpritesMind (measurements) |
| O20 | RESET of the 68000: does its line reach the Z80 and the YM2612, like the button (11.8)? What does the button do to the bank register of the Z80, the bus request and the registers of the cartridge? | few | expected: RESET does what the button does, without the 68000 itself. Taken: it does nothing, and the button gives the bus back and leaves the bank registers | SpritesMind |
| O21 | TMSS: what is locked until "SEGA" is at A14000, and what does A14101 do? (7.3 is about the head) | no game, if the version is 0 (5.3) | expected: any access to the picture chip stops the machine until it is written. A14101 bit 0 chooses cartridge or built-in program. Leave both out | Sonic Retro |
| O25 | How long the 68000 takes for the acknowledge of an interrupt. It is told by VPA to make the number itself (UM68 5.1.4), and a cycle that ends with VPA goes in step with E, a tenth of its clock. The appendix with the times (B.1, B.2) is not in the scan | effects in the middle of a line that count clocks from the interrupt | expected: up to about 10 clocks more than the 44 of the table, a few dots. Taken: 44, always | the appendix, or a measurement |
| O26 | An interrupt whose vector is odd makes an address error. Its frame has a place for the operation word in work (UM68 6.3.10, figure 6-7), but no instruction is in work. What does it stack? | only a program with a fault that looks at its own stack | no expectation. Taken: 0, in both versions of the 68000 (`m68k.h`) | a test on a console |

Two ways to answer some of them without the web: O6 with the free games and test programs that
`tools/fetch.sh` gets, by watching which choice gives sensible addresses (O1 was settled this way); O2, O9 with a
console.

## What was left out

- `sn76489.txt` lies beside the other documents but is not in the list of sources of this project. Its first page says
  that it is the manual of a program that imitates the chip. It was closed there; nothing in this sheet comes from it.
  It may have an answer to O7 and O10: whoever keeps the list has to decide.
- Mouse (a whole driver with its handshake is in TB 27 and in PD mouse), adapter for four players, keyboard, modem, CD
  and 32X: not needed here.
- The fixed registers of the picture chip, DMA and the order of its interrupts: `vdp.md`.

## What the core does in its own way

No facts about the console, but rules of this core. They are there because a fast version can keep them, too: it does
much at once, and everything still comes out the same as in the simple one, to the byte. So they hold for both.

| Rule | On the console | Why so, and what it costs |
|---|---|---|
| The Z80 of the Genesis comes up to the 68000 when the 68000 reads something of its side or exchanges pieces of the cartridge, and at the end of the picture (`md.h`, "Who runs when"). What the 68000 writes to its side, bus request and reset too, waits with its clock and arrives at that clock. Only a byte for the Z80's memory goes there at once if the 68000 has the bus and nothing waits before it: then the Z80 stands, and it is the same | both run at the same time | Each turn of the Z80 brings its code into the cache again. Nothing is lost: each side sees what the other one did at its clock, but only between two instructions of the Z80 (4.21) |
| When the Z80 comes up, the picture chip does it first (`z80_up()`) | the two do not wait for each other | The picture chip sets the interrupt of the Z80 (4.22). If the Z80 went first it would be past that clock before it is told |
| Once the Z80 has reached anything else than plain program and the PSG over the bus of the 68000, each write of the 68000 brings it up at once, until the next power on (`md.z80_near`). And while its window shows anything else than plain program it comes up at the start of each line (`near_window()`) | as above | Work memory, banks and the picture chip belong to both. There the Z80 may not stay behind for a picture: what it writes has to be there when the 68000 looks. Program never changes, and the PSG cannot be read |
| What the Z80 takes from the 68000 (3.16) is added up in a picture and paid in the next one, in each line the same part (`md.stolen`) | the time goes at each access | The 68000 has run already when the Z80 comes up. A driver that plays samples does about as many accesses in each picture. |
| Both sides of the sound are added to one and halved (`sound.c`) | two sides at the headphones | The console that this core is for has one loudspeaker, and its player added them anyway. A channel that is on one side only is half as loud, also on the Game Gear (10.25) |

## What the core leaves out

Parts of the hardware that games use and that this core does not have. The console has one pad, so most of them would
need somebody else to hold something. "Works" means that the game runs without it.

| What | Which games | What happens here |
|---|---|---|
| Pads 3 and 4: Sega's and EA's adapters (described in PD sega-multitap and ea-multitap), the sockets of a J-Cart | sports games, Micro Machines | works with two pads; pad 2 is in the core, the player has no buttons for it |
| Mouse, light guns with level 2 and the caught counters (12.5, `vdp.md` 6.8) | a few | games that need a gun cannot be played |
| Modem, keyboard, printer, serial port | none without them | works; a byte is never received |
| The processor SVP in Virtua Racing (`cartridges.md` 6.6) | one | refused, with a message |
| 32X, CD, Pico | their own games | refused, or no file for this core |
| The jump of the first console's converter at zero, the filters of both (`fm.md` O15, O16) | sound of all games | sounds like the Mega Drive 2 without its filter |
| Writes to the FM chip while it is busy (`fm.md` O11), waits of the 68000 there (O17) | a game with a fault, perhaps | all writes arrive |
| Old modes and mode 4 of the picture chip on the Genesis (section 13) | none known | shows mode 5 |
| Half of a line with other registers or colours (`vdp.md` 18.8, 18.18) | effects at a line's edge | counts from the next line on |
| On the small machines: FM unit, paddle, track ball, gun, glasses, cable (`sms.md` 18), 50 Hz, SG-1000 files | a few each | works without, or cannot be played (paddle, gun) |
