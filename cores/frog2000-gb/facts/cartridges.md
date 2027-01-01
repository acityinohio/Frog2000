# Facts: cartridges and files

What is in a game's file, and what a cartridge does on the bus of the Game Boy and the Game Boy Color: the head, the bank
registers of each memory controller, battery memory, clocks, serial memory, sensors. In our own words, for writing
`cart.c` from, once simply (machine cycle by machine cycle) and once lazily. No source of an emulator was read for it.

One warning. The page of Pan Docs about the Game Boy Camera ends with a section "Sample code for emulators", and that
code is from an emulator. It came onto the screen once while this sheet was written, because the page was printed whole.
Nothing here is taken from it, and where the text before it does not say something, it is left open (17.14). Whoever
writes the core stops reading that page at that heading (line 304 of the clone; a search for `#` in the file shows lines
of the code, too).

## 0. How to read it

| Mark | Meaning |
|---|---|
| S | the maker of the console or of the chip says it (Nintendo's text as others hand it on; Microchip's data sheet) |
| M | somebody measured or saw it on a real cartridge, or a test program proves it that ran on a real cartridge |
| T | a test program expects it, but its text does not say that it ran on a console |
| W | somebody who works with the hardware writes it; how he knows is not said. Mostly a good belief |
| G | general knowledge, none of our documents has it: **needs a source** |
| C | computed or concluded here, from the facts named |
| D | our decision for this core; not a fact about a console |
| O | our own look into files: the heads of the test programs and of the free games in this repository |

| Short | Document |
|---|---|
| PAN | Pan Docs (gbdev.io/pandocs), the page is named where it is not plain |
| CTR | Gekkio (Joonas Javanainen), "Game Boy: Complete Technical Reference" (gb-ctr), the chapters about cartridges and the external bus |
| ME | mooneye-test-suite, `emulator-only/mbc1`, `mbc2`, `mbc5`: the text and the expected tables of the tests. The heads of the tests say: checked with a flash cartridge that carries a genuine MBC1B1, MBC2A or MBC5 |
| TC | Antonio Niño Díaz, "The Cycle-Accurate Game Boy Docs", 2014, chapter 11 |
| R3 | `rtc3test` by aaaaaa123456789: `tests.md` and the limits in the test program |
| MB | mealybug-tearoom-tests by Matt Currie, `src/mbc/mbc3_rtc.asm`: comments and expected results |
| MAG | MagenTests by alloncm, `mbc_oob_sram`: text and photographs of a console that passes |
| GBM | GBMicrotest, `mbc1_rom_banks` and `mbc1_ram_banks` |
| TAU | Tauwasser's wiki, MMM01, MMM01 games, MBC2 |
| F n | forum of gbdev (gbdev.gg8.se), thread n: 297 large cartridges; 448 MBC7; 469 TAMA5; 544 MBC6; 744 HuC3; 948 HuC1 (endrift, Tauwasser, cuavas, skaman, nitro2k01, Lesserkuma, CasualPokePlayer) |
| JR | jrra.zone, page about the HuC1 |
| RZ | Reiner Ziegler, `cgbmbc5.pdf` and `mbc3.txt`: Nintendo's developer texts about MBC5 and MBC3, retold |
| DS | Microchip, data sheets 93XX56 (21794G) and 93XX66 (21795C) |
| GK | Gekkio's blog, and the lists of opened cartridges in his Game Boy hardware database (gbhwdb.gekkio.fi): they name the chips, not the sizes; a size from there is read from the number of the chip |
| NW | NIWA network wiki, lists of games by controller |
| GBX | hhug.me/gbx, the GBX file format 1.0 and its list of boards |
| BGS | bgb.bircd.org/rtcsave.html, "MBC3 RTC save format": a page that describes the file, no program |
| CAM | the text of PAN about the camera before the code; notes of Raphael Boichot and of Retroisle about the camera |
| DAN | Shonumi, "Dan Docs" |
| ICE | iceboy, `np_gb_memory`, notes about the Nintendo Power cartridge (GB Memory) |
| RGF | manual page of `rgbfix` |

Conventions. Numbers in facts are hexadecimal where they are addresses, register values or bank numbers; sizes, times
and counts are decimal; `h` stands behind a hexadecimal number where it could be mistaken. KB = 1024 bytes, MB = 1024 KB;
Mbit = 128 KB. ROM bank = 16 KB, RAM bank = 8 KB, where nothing else is said. "Clock" = one period of 4,194,304 Hz (the
`gb.clock` of `gb.h`); "M-cycle" = 4 clocks at normal speed, 2 at double speed. "Power-on" values of a controller are
also those after its RESET pin; the console has no reset button, so both are the same (C). `&`, `|`, `<<` as in C. "Off"
for RAM means: the register RAMG holds no value that enables.

Names of registers are those of CTR: RAMG (RAM gate), ROMB (ROM bank), RAMB (RAM bank).

---

## 1. Files

| No. | | Fact | Source |
|---|---|---|---|
| 1.1 | O | `.gb`, `.gbc`, `.sgb`: the bytes of the ROM from bank 0 on, nothing else. All test programs and free games here are so, with the logo at 0104 | files |
| 1.2 | O, D | **The size of the file decides, not the head.** `mbc1_rom_banks.gb` of GBMicrotest is 2 MB long, its head says 32 KB (0148 = 00), type 03 and RAM code 04 (see 2.18). Number of banks = size of the file / 16 KB, rounded up to the next power of two, at least 2 | GBM |
| 1.3 | D | What the file does not have up to that power of two reads FF. So a file of 1.5 MB gets 128 banks and the last 32 are FF. (C: on a board with two chips of different size something would repeat there; no game is known that reads it.) | |
| 1.4 | C | Real ROM chips have sizes of a power of two from 32 KB to 8 MB; `rgbfix` pads to the same sizes, mostly with FF. An unpadded file (own programs) ends anywhere, 1.3 covers it | RGF |
| 1.5 | G, D | A head of 512 bytes from a copier can stand in front of old files. Rule: if (size mod 16384) = 512 and the logo is not at 0104 but at 0304, the first 512 bytes are dropped. Needs both, so an unpadded file is not hurt | |
| 1.6 | W | `.gbx`: the ROM, then 64 bytes. The last four are `GBX!`. Counted from the start of the 64, all numbers of 32 bits with the high byte first: 00-03 name of the board; 04 battery, 05 rumble, 06 clock (each 00 or 01); 08 size of the ROM; 0C size of the RAM; 10-2F eight numbers for the board; 30 size of this block (40h); 34 version (1); 38 (0). Names, filled with 00: `ROM`, `MBC1`, `MBC2`, `MBC3`, `MBC5`, `MBC7`, `MB1M` (MBC1M), `MMM1`, `CAMR`, `HUC1`, `HUC3`, `TAM5`, `M161`, `MBC6`, `WISD` (Wisdom Tree), `TPP1`, and boards without licence (`SNTX`, `NTN`, `LICH`, `BBD`, `HITK`, `LBMC`, `LIBA`, `NTO1`, `NTO2`, `SAM1`, `SAM2` and others) | GBX |
| 1.7 | D | If a file ends with `GBX!`, its block goes before everything in chapter 20: it names the board and the sizes. It is the only format that can say "MBC1M", "M161" or "Wisdom Tree" without guessing. Cheap to add, not urgent | |
| 1.8 | D | Refused: an empty file, more than 8 MB (16 MB with a GBX block: refused, too). A file under 32 KB is filled with FF to 32 KB. A file under 0150h bytes has no head: refused | |
| 1.9 | D | Not refused: a wrong logo, a wrong checksum, an unknown type byte. Hacks and boards without licence have them, and the game starts at 0100 all the same. On a console such a cartridge would not start (2.3, 2.14) | |

## 2. The head, 0100-014F

| No. | | Fact | Source |
|---|---|---|---|
| 2.1 | W | 0100-0103: the boot program jumps to 0100. There is mostly `nop`, `jp 0150` (00 C3 50 01) | PAN, TC |
| 2.2 | W | 0104-0133, the logo, 48 bytes: CE ED 66 66 CC 0D 00 0B 03 73 00 83 00 0C 00 0D 00 08 11 1F 88 89 00 0E DC CC 6E E6 DD DD D9 99 BB BB 67 63 6E 0E EC CC DD DC 99 9F BB B9 33 3E | PAN |
| 2.3 | W | DMG, MGB compare all 48 bytes, CGB and later only the first 24 (0104-011B). If one differs, the boot program stops for ever. The boot program of the SGB does not compare; the program on the SNES side does | PAN, TC |
| 2.4 | W | 0134-0143 title, capitals, filled with 00: 16 characters in old games, 15 or 11 in later ones, because 0143 and 013F-0142 (code of the game, four letters) were taken from it. No rule in the file says which; so a title is read to the first 00, and byte 0143 only if it is below 80 | PAN |
| 2.5 | W | 0143, Color flag: 80 = knows the Color, runs on old ones too; C0 = only Color. The hardware looks at bit 7 alone, bit 6 is ignored | PAN |
| 2.6 | W | With bit 7 set the boot program of the CGB writes the byte itself to FF4C (KEY0): Color mode. Without bit 7 it writes 04 (old mode). Bit 7 together with bit 3 (TC: 2 or 3) gives an unknown mode ("PGB"); no game is known with it | PAN, TC |
| 2.7 | D | **Which machine: bit 7 of 0143.** Set: CGB. Not set: DMG. Bits 2 and 3 are ignored | |
| 2.8 | W | 0144-0145 (maker, two letters) count only if 014B (old maker byte) is 33. 0146 = 03: the game uses SGB functions, and the SGB only believes it if 014B = 33 | PAN |
| 2.9 | W | 0147, type of the board: table 2.A | PAN, TC |
| 2.10 | W | 0148, size of the ROM: 32 KB << n, n = 00 to 08. 52, 53, 54 (1.1, 1.2, 1.5 MB) stand in old lists only; no cartridge and no file with them is known | PAN |
| 2.11 | W | 0149, size of the RAM: 00 none; 02 8 KB; 03 32 KB; 04 128 KB; 05 64 KB. 01 ("2 KB") was never in a licensed cartridge; some free programs have it by mistake and mostly use no RAM. MBC2 and MBC7 say 00 although they have memory inside | PAN |
| 2.12 | D | RAM for the board from 0149; exceptions: code 01 gives 8 KB; code above 05 is taken as 03; a type "with RAM" and code 00 gives 8 KB; a type "without RAM" and a code from 01 to 05 gives the RAM of the code, without battery. MBC2, MBC6, MBC7, camera, TAMA5 have their own fixed size. (No harm: a program that has no RAM does not look) | |
| 2.13 | W | 014A: 00 sold in Japan, 01 elsewhere. 014C: version of the program | PAN |
| 2.14 | W | 014D, sum of the head: start with c = 0, for each byte b of 0134-014C: c = c - b - 1, 8 bits; c must be 014D. If not, the boot program of every DMG, MGB, CGB stops for ever | PAN, TC |
| 2.15 | W | 014E-014F, sum of the file, high byte first: all bytes except these two, 16 bits. **No console looks at it.** (Only Pokémon Stadium's Game Boy Tower does.) | PAN |
| 2.16 | O | All test programs here have the right logo and a right 014D. The sum of the file is wrong in `cpu_instrs.gb` and `mem_timing.gb` of Blargg and `boot_div-S`, `boot_div2-S` of mooneye: it must not be a reason for anything | files |
| 2.17 | W | In old mode the CGB chooses colours from the title and the maker. 014B = 33 with 0144-0145 = "01", or 014B = 01, and the sum of the 16 title bytes; for some sums the fourth letter decides. The tables are not a matter of this sheet | PAN |
| 2.18 | C, D | **RAM from 0149 is cut to what the board can reach**, (the chip, not the size of the save file, see 21.A): MBC1, MBC3, HuC1 32 KB; MBC30 and MBC5 with rumble 64 KB; the others 128 KB. `mbc1_rom_banks.gb` (MBC1, code 04 = 128 KB) is such a head | GBM, chapters 5 to 16 |

**2.A Type byte 0147.** B = a battery keeps the memory.

| Byte | Board | B | Byte | Board | B |
|---|---|---|---|---|---|
| 00 | ROM only | | 19 | MBC5 | |
| 01 | MBC1 | | 1A | MBC5 + RAM | |
| 02 | MBC1 + RAM | | 1B | MBC5 + RAM | B |
| 03 | MBC1 + RAM | B | 1C | MBC5 + rumble | |
| 05 | MBC2 | | 1D | MBC5 + rumble + RAM | |
| 06 | MBC2 | B | 1E | MBC5 + rumble + RAM | B |
| 08 | ROM + RAM | | 20 | MBC6 | B |
| 09 | ROM + RAM | B | 22 | MBC7 (sensor, EEPROM) | keeps itself |
| 0B | MMM01 | | FC | Pocket Camera | B |
| 0C | MMM01 + RAM | | FD | Bandai TAMA5 | B |
| 0D | MMM01 + RAM | B | FE | HuC3 | B |
| 0F | MBC3 + clock | B | FF | HuC1 + RAM | B |
| 10 | MBC3 + clock + RAM | B | | | |
| 11 | MBC3 | | | | |
| 12 | MBC3 + RAM | | | | |
| 13 | MBC3 + RAM | B | | | |

Not used by licensed games: 04, 07, 0A, 0E, 14-18, 1F, 21 (TC). 1F for the camera in old lists is wrong, it is FC (GK).
No cartridge with an MBC4 is known (PAN, GK). C0 (with 014A = D1), BE, and 1B with 014A = E1 are marks that homebrew
uses for other boards (19.4, 19.6).
The bytes say nothing about: MBC1M, MBC30, M161, Wisdom Tree.

## 3. The bus between console and cartridge

| No. | | Fact | Source |
|---|---|---|---|
| 3.1 | W | The cartridge answers at 0000-7FFF (ROM; writes go to the controller) and A000-BFFF (RAM, registers). Everything else is inside the console | CTR, PAN |
| 3.2 | W | A controller has only a few address lines. So each register is a range, and every address in it is the same | CTR |
| 3.3 | M | `bits_*` of mooneye write to every address of 0000-1FFF and try all 256 values: no address in a range is special | ME |
| 3.4 | C | All bank registers are write-only. A read at 0000-7FFF gives ROM, always, also when RAM is off or in a state where a register was written just now | CTR |
| 3.5 | W, C | Clock 0 = start of the M-cycle. In a write the write line is low from clock 2 to 3.5 and the controller takes the value when it rises. In a read the console takes the byte at clock 3. Both are drawn so in CTR (external bus). So **a bank written in M-cycle n is there for the whole of M-cycle n+1**: the next byte of the program is already fetched from the new bank | CTR |
| 3.6 | C | Same at double speed, only the M-cycle is half as long. There is no delay that a program could see | |
| 3.7 | W | If nobody drives the data lines (RAM off, no RAM, no cartridge), resistors pull them up and a read gives FF. Bits that were driven low shortly before can still be low, so single bits may be wrong; that is no stable behaviour | CTR, PAN |
| 3.8 | M | With RAM off the tests of mooneye demand FF, for MBC1 and MBC2. They look at 16 bytes from A000 and 16 from B000 | ME |
| 3.9 | D | **RAM off, no RAM, register that does not exist: always FF.** Writes there do nothing. Exceptions stand at the boards (HuC1, HuC3, camera) | |
| 3.10 | C | RAM off changes nothing in the memory. Enabled again, the same bytes are there | ME |
| 3.11 | M | **A RAM bank that is not there repeats one that is:** the bank number is cut to the number of banks (`bank & (banks-1)`). With 8 KB of RAM, banks 0, 1, 2 are the same memory. Photographs show MBC1, MBC3, MBC5 passing; in the MBC1 test mode stays 0, so there it proves little | MAG, PAN |
| 3.12 | M | **A ROM bank that is not there repeats, too:** `bank & (banks-1)`. Proved for ROM of 256 KB to 8 MB with MBC1, MBC2, MBC5 by the tables of the tests. (The one of MBC5 writes only banks 0-FF, the loop ends there; so bit 8 is not proved by it) | ME, C |
| 3.13 | C | The cut comes last, after all rules about 0. So bank 0 can appear at 4000-7FFF by writing the number of banks (MBC1 with 256 KB: 10h gives bank 0) | ME |
| 3.14 | W | Memory of a new cartridge, and memory without battery at each start, holds anything. D: FF for battery memory that was never saved; 00 or FF without battery is the same to us, FF | PAN |
| 3.15 | W | The select line for cartridge RAM is low for A000-FDFF when the processor reads or writes, and for A000-FFFF when the DMA for sprites reads; the board must decode A13, A14 itself. Some flash cartridges and cheap boards do not and also answer at E000-FDFF (on a DMG): a write goes to both, a read gives both ANDed. D: not built | CTR, TC, PAN |
| 3.16 | W | The cartridge gets the clock PHI (one period per M-cycle; twice as fast at double speed). It stops in HALT (PAN, MBC7). Of the boards here only the camera and the sensor of MBC7 are known to use it. The MBC3 clock has its own crystal | PAN |
| 3.17 | W | Nintendo promised double speed only for MBC5. No report says what goes wrong with the others: a home-made MBC1 card ran well at double speed, and Color games with MBC3 exist (Pokémon Crystal). D: no difference | PAN, C |
| 3.18 | C | DMA (OAM, HDMA) reads the cartridge as the processor does, with the banks that are set in that moment | |

## 4. No controller (00, 08, 09)

| No. | | Fact | Source |
|---|---|---|---|
| 4.1 | W | 32 KB ROM directly at 0000-7FFF. Writes there do nothing | PAN |
| 4.2 | W | Up to 8 KB RAM at A000-BFFF is possible with a small decoder on the board (types 08, 09). No licensed game has it, and nobody can say exactly how it behaves | PAN |
| 4.3 | D | With 08, 09 or a RAM code: 8 KB, always enabled (there is no register to enable it) | |
| 4.4 | C | Type 00 and a file above 32 KB: a Wisdom Tree board, an M161 or a wrong head. See 20.3 | |
| 4.5 | W | Games: Tetris, Tennis, Alleyway, Yakuman and other small ones of the first years. No save | PAN (M161) |

## 5. MBC1 (01, 02, 03)

Up to 2 MB ROM, up to 32 KB RAM, not both large at once.

| No. | | Fact | Source |
|---|---|---|---|
| 5.1 | M | **RAMG, 0000-1FFF.** Low four bits = A: RAM on. Anything else: off. Bits 4-7 are ignored. Power-on: off | ME, CTR |
| 5.2 | M | **BANK1, 2000-3FFF.** Five bits, bits 5-7 ignored. Power-on: 1. Value 0 acts as 1 | ME, CTR |
| 5.3 | M | The rule 0 -> 1 looks at all five bits, also when the ROM is small. So 20h, 40h, 60h written (low five bits 0) act as 1; and 10h in a ROM of 256 KB is not 0 for the rule, it gives bank 10 & 0F = 0 | ME, CTR |
| 5.4 | M | **BANK2, 4000-5FFF.** Two bits, others ignored. Power-on: 0. 0 stays 0 | ME, CTR |
| 5.5 | M | **MODE, 6000-7FFF.** Bit 0. Power-on: 0 | ME, CTR |
| 5.6 | M | 0000-3FFF: bank `MODE ? BANK2<<5 : 0`. 4000-7FFF: bank `BANK2<<5 \| BANK1`, **in both modes**. A000-BFFF: RAM bank `MODE ? BANK2 : 0`. Each cut to what is there (3.11, 3.12) | ME, CTR |
| 5.7 | C | The formulas of 5.6 were compared by program with every expected table of `mbc1/rom_512kb` to `rom_16Mb`: all equal | ME |
| 5.8 | M | So banks 20, 40, 60 can never be at 4000-7FFF (21, 41, 61 come instead), only at 0000-3FFF with MODE = 1. Of 128 banks 124 can be at 4000 | ME |
| 5.9 | M | Two sources differ: TC says that with MODE = 1 the upper two bits of 4000-7FFF become 0. The tests with the real chip say they stay. **Take 5.6** | ME against TC |
| 5.10 | C | Two sources differ without effect: CTR says a written 0 is stored as 1; PAN says 0 is stored and acts as 1. No program can tell | |
| 5.11 | C | A change of MODE or BANK2 acts at once on all three ranges. A program that runs in 0000-3FFF and changes them in a 1 MB ROM changes the bank under itself | 5.6 |
| 5.12 | W | On the boards BANK2 goes either to the ROM (1 MB and more, then at most 8 KB RAM) or to the RAM (32 KB, then at most 512 KB ROM). The cutting of 5.6 gives both by itself: the other one is too small to see BANK2 | CTR, PAN |
| 5.13 | M | 8 KB RAM: BANK2 and MODE change nothing there. 32 KB: with MODE = 0 always bank 0, with MODE = 1 the bank in BANK2 | ME, GBM |
| 5.14 | M | A large MBC1 game: Dragon Quest Monsters, Terry no Wonderland (Japan), 2 MB ROM and 8 KB RAM | F 297 |
| 5.15 | W | Games: most of the games for the DMG, above all those up to 1996. Super Mario Land 1 and 2, Wario Land, Zelda Link's Awakening, Donkey Kong, Pokémon Red and Green (Japan). Versions of one game for other countries can have another board: the head says it | CTR, NW |
| 5.16 | C | Save with type 03: 8 KB or 32 KB, the whole RAM from bank 0 on | 2.11, 2.18 |
| 5.17 | W | Pocket Sonar has an "MBC1S": a write to 4000 sends the sound, 6000 a mode, a read at A000 gives the echo. No RAM. D: not built; it runs as MBC1 and measures nothing | DAN |

Examples, each from a table of ME (BANK1, BANK2 as written; M = MODE):

| ROM | BANK1 | BANK2 | at 4000 | at 0000, M = 0 | at 0000, M = 1 |
|---|---|---|---|---|---|
| 2 MB | 00 | 2 | 41 | 00 | 40 |
| 2 MB | 12 | 1 | 32 | 00 | 20 |
| 1 MB | 05 | 3 | 25 | 00 | 20 |
| 512 KB | 00 | 3 | 01 | 00 | 00 |
| 256 KB | 10 | 0 | 00 | 00 | 00 |
| 256 KB | 11 | 0 | 01 | 00 | 00 |

## 6. MBC1M: several games on an MBC1

| No. | | Fact | Source |
|---|---|---|---|
| 6.1 | W | The same chip. On the board bit 4 of BANK1 is not connected, and BANK2 sits one place lower: four games of 256 KB (16 banks) each | CTR, PAN |
| 6.2 | M | 4000-7FFF: bank `BANK2<<4 \| (BANK1 & 0F)`. 0000-3FFF: bank `MODE ? BANK2<<4 : 0`. RAM as 5.6 | ME, CTR |
| 6.3 | M | The rule 0 -> 1 still looks at all five bits **before** bit 4 is lost: BANK1 = 00 gives 1, BANK1 = 10h gives 0 of the chosen game. The expected table of `multicart_rom_8Mb` is equal to 6.2 with this rule (compared by program) | ME |
| 6.4 | M | All known ones have 1 MB. Mooneye's author: no other size exists, and nobody knows how it would be wired | ME, CTR |
| 6.5 | M | **The head does not tell it.** Type and size are as in an ordinary MBC1 with 1 MB | ME |
| 6.6 | W, D | How to know it: type 01-03, exactly 64 banks, and the logo (48 bytes) also at 40104, that is in bank 10, where the second game begins. CTR: most of them have logos at 00104, 40104, 80104, C0104; one place may be empty if there are two games and a menu. PAN names bank 10 alone. Rule: **the logo at 40104, or at both 80104 and C0104**, and not a bad file (6.8) | CTR, PAN |
| 6.7 | O | Tried: `multicart_rom_8Mb.gb` has the logo at all four; `rom_8Mb.gb` and every other test program and free game only at 0104 | files |
| 6.8 | W, C | There are bad files: made with a reader that took the board for an ordinary MBC1. Banks 10-1F are then a copy of 00-0F, and 30-3F of 20-2F (PAN). One of Mortal Kombat I & II is going round. By 6.2 the reader got banks 00-0F of the chip for file banks 00-0F and 10-1F, and 10-1F of the chip for 20-2F and 30-3F. So chip banks 20-3F are missing, the third and the fourth game, and what is there has the order of 6.9. **D: if file banks 10-1F are equal to 00-0F it is run as an ordinary MBC1**, in spite of the logos: then the first two games work | PAN, 6.2 |
| 6.9 | C | Such a game can also be written as an ordinary MBC1 file of 2 MB: each group of 16 banks twice. Then 5.6 gives the same picture. Good for a fast version with only one MBC1: `bank5 = BANK2<<5 \| BANK1` looked up in a doubled map | PAN, C |
| 6.10 | M | Opened cartridges: Mortal Kombat I & II, Momotarou Collection (8 KB RAM). Further: Bomberman Collection (named in the text of the test). **Needs a source** (G): Genjin Collection, Bomberman Selection, Super Chinese Land 1-2-3 | GK, ME, F 297 |
| 6.11 | C | Save: as MBC1, 8 KB where there is RAM | |

## 7. MBC2 (05, 06)

Up to 256 KB ROM; RAM of 512 x 4 bits inside the chip.

| No. | | Fact | Source |
|---|---|---|---|
| 7.1 | M | **Both registers are in 0000-3FFF; address bit 8 decides.** A8 = 0: RAMG. A8 = 1: ROMB | ME, CTR, PAN |
| 7.2 | M | RAMG: low four bits = A: on; else off. Power-on: off. ROMB: four bits, 0 -> 1, power-on 1 | ME, CTR |
| 7.3 | M | Two sources differ: TC has RAMG only at 0000-1FFF and ROMB at 2000-3FFF. The tests with the real chip reach RAMG up to 3EFF. **Take 7.1** | ME against TC |
| 7.4 | M | Writes to 4000-7FFF do nothing (`bits_unused`) | ME |
| 7.5 | M | 0000-3FFF: bank 0. 4000-7FFF: ROMB, cut to what is there | ME |
| 7.6 | M | RAM: 512 places at A000-A1FF, repeated 16 times up to BFFF (address & 01FF). A write keeps bits 0-3. A read gives **F0 \| value** | ME, CTR |
| 7.7 | W | Bits 4-7 are not driven, so they are open lines; FF with RAM off. The test demands F in them | CTR, ME |
| 7.8 | W | The RAM is in the chip also with type 05, where no battery keeps it | CTR, C |
| 7.9 | C | Head: RAM code 00. So RAM must be given by the type, not by the code | 2.11 |
| 7.10 | M | Games: Kirby's Pinball Land, Golf, F-1 Race, Final Fantasy Legend (SaGa), Dragon Slayer Gaiden, Dragon Ball Z, Jinsei Game, Daisenryaku | GK |
| 7.11 | D | Save with type 06: one place per byte, written as F0 \| value, 512 of them. The file has 8 KiB, because the core before this one wrote so many (21.A). When reading a file the upper half of each byte is thrown away, so other people's files with 0 there work, too | |

## 8. MBC3 and MBC30: banks (0F-13)

| No. | | Fact | Source |
|---|---|---|---|
| 8.1 | W | **RAMG, 0000-1FFF.** 0A: RAM **and clock registers** on. 00: off. TC: the low four bits count. D: low four bits = A, else off | PAN, TC |
| 8.2 | W | **ROMB, 2000-3FFF.** Seven bits, 0 -> 1. Banks 20, 40, 60 are ordinary. Power-on 1 (D; by analogy and because a game that never writes needs it) | PAN, CTR |
| 8.3 | W | 0000-3FFF is always bank 0. ROM up to 2 MB, RAM up to 32 KB | PAN |
| 8.4 | W | **RAMB, 4000-5FFF.** 00-03: RAM bank (PAN writes 00-07, for MBC30). 08-0C: a register of the clock is at A000-BFFF instead of RAM, at every address of it. Power-on 0 (D) | PAN, TC |
| 8.5 | M | 04-07 on a board with 8 or 32 KB, and 01-03 with 8 KB: cut (3.11) | MAG, C |
| 8.6 | D | 0D-0F: reads FF, writes nothing. Bits 4-7 of RAMB are ignored. Nobody describes either | |
| 8.7 | W | **LATCH, 6000-7FFF.** See 9.10 | PAN |
| 8.8 | W | **MBC30** is the same with one bit more each: ROMB eight bits (256 banks, 4 MB), RAMB 00-07 (64 KB). Only Pocket Monsters Crystal (Japan) has it, with 2 MB of ROM. A RAM chip of 128 KB is on its board, and half of it can never be reached | PAN, CTR |
| 8.9 | D | It is an MBC30 if the type is 0F-13 and the ROM is above 2 MB or the RAM code is 04 or 05 (an MBC3 cannot reach more than 32 KB). All hacks of Crystal with 4 MB work with that. For an ordinary MBC3 bit 7 of ROMB is then cut by 3.12 anyway: **so one program with eight bits is enough**, if the rule 0 -> 1 looks at seven bits for MBC3. (80h on a real MBC3 gives 1, on MBC30 80h) | C |
| 8.10 | W | Without clock (11-13) registers 08-0C: no crystal on the board. D: they read FF | C |
| 8.11 | W | Games with clock: Pokémon Gold, Silver, Crystal; Harvest Moon GB (Japan); Itsudemo! Nyan to Wonderful; Kandume Monsters; Mini Yonku GB; Barcode Taisen Bardigun. Without clock: Pokémon Red and Blue outside Japan, Wario Land II | GK, NW |
| 8.12 | C | Save: 8 or 32 KB, 64 KB of RAM with MBC30 (the file: 21.A), and the clock behind it (21.4) | |

## 9. The clock of MBC3

### Registers

| No. | | Fact | Source |
|---|---|---|---|
| 9.1 | W | A crystal of 32,768 Hz. It runs on the battery, also with the console off. One second = 32,768 ticks = **4,194,304 clocks = 1,048,576 M-cycles at normal speed**, 2,097,152 at double speed. The clock does not know the speed of the processor | PAN, C |
| 9.2 | T | 08 seconds: six bits. 09 minutes: six bits. 0A hours: five bits. 0B days, low eight bits. 0C: bit 0 = bit 8 of the days, bit 6 = halt, bit 7 = carry of the days | R3, PAN |
| 9.3 | T | Bits that do not exist cannot be written and read 0. After writing FF to all of them: seconds 3F, minutes 3F, hours 1F, days FF, 0C gives C1 | R3, MB |
| 9.4 | T | Each counter keeps any value its bits allow, also 63 seconds or 31 hours | R3 |
| 9.5 | C | There is a part below the seconds, 15 bits, which nobody can read. In this sheet: the divider | R3 |
| 9.6 | C | There are **two sets** of the five registers: the running ones, and the latched ones. A read gives the latched one. A write goes to the running one | PAN, MB |
| 9.7 | T | **A written value cannot be read until the next latch.** MB: latch with value 10 in it, write 20, read: 10; latch, read: 20. TC was not sure about it. (C: most programs write, then latch, then read) | MB |
| 9.8 | W | RAM off: clock registers read FF and take no write (8.1). The clock goes on | PAN, C |
| 9.9 | S | Between two accesses to clock registers a program should wait 4 M-cycles. What happens otherwise nobody says. D: nothing | RZ, PAN |

### Latch

| No. | | Fact | Source |
|---|---|---|---|
| 9.10 | W, S | Writing 00 and then 01 to 6000-7FFF copies all running registers into the latched ones in one moment. They stay until the next 00, 01. The clock runs on | PAN, TC, RZ |
| 9.11 | W | Games do it in different ways. Crystal writes 00, 01, 00. Cardcaptor Sakura mostly writes only 01 and seldom 00 before it (TC), so with the strict rule it mostly reads an old time, and lives with it | TC |
| 9.12 | S | RZ: if the register already holds 01, write 00 and then 01. So what counts is the step from 0 to 1 | RZ |
| 9.13 | D | Kept: the last written value. A write with bit 0 = 1 after one with bit 0 = 0 latches. Which bits count is not known; 00 and 01 are right in any case. The value at power-on is not known; here it is as if 00 had been written, so that a first 01 latches | |
| 9.14 | C | The latch does not touch the running clock nor the divider | MB (9.20) |
| 9.15 | D | The latch works also when RAM is off. Not known | |
| 9.16 | D | Latched registers at the start: a copy of the running ones at that moment. Not known | |

### How it counts

| No. | | Fact | Source |
|---|---|---|---|
| 9.17 | T | Once a second: seconds + 1. If they **were 59**: seconds 0 and minutes + 1. If these were 59: 0 and hours + 1. If these were 23: 0 and days + 1 | R3, MB |
| 9.18 | T | **Values beyond the clock** (written as hours:minutes:seconds). Seconds 60-63: + 1, and after 63 comes 0 **without** a minute. Minutes 60-63: + 1 (only when the seconds go from 59 to 0), after 63 comes 0 without an hour. Hours 24-31: + 1, after 31 comes 0 without a day. R3: 28:63:60 becomes 28:63:61; minutes 60-62 with 59 seconds become one more and 0 seconds; hours 24-30 with 59:59 become one more and 0:0. R3 also: 63 seconds, or 63 minutes with 59 seconds, or 31 hours with 59:59: all three counters that run over are 0 and the next higher one is unchanged. MB: minutes 63, seconds 59: minutes 0, hours unchanged | R3, MB |
| 9.19 | T | Days 511 -> 0 sets the carry (bit 7 of 0C). It stays until a program writes 0 there; a second overflow leaves it set. Days 255 -> 256 is ordinary: 0B = 00, bit 0 of 0C = 1 | R3, MB, PAN |
| 9.20 | T | Latching in the middle of a second does not change when the next one comes | MB |
| 9.21 | T | **Writing the seconds sets the divider to 0**: the next second comes exactly one second later, whenever it was written (R3: 500 ms or 100 ms after the last tick, both give 1000 ms) | R3, MB |
| 9.22 | T | **Writing minutes, hours, days or 0C does not touch the divider**: with 50 ms left (minutes), 600 (minutes), 200 (hours), 800 (days), 300 (0C), the second comes after just these times | R3, MB |
| 9.23 | T | **Halt** (bit 6 of 0C = 1): counters and divider stand still and the divider keeps its value. R3: halted with 400 ms left, half a second later on again: 400 ms. MB: half a second, one second halted, half a second: one second has passed | R3, MB |
| 9.24 | T | While halted everything can be written and reads back (after a latch) as written | R3 |
| 9.25 | W | A program should halt the clock before it writes. Without it nothing is lost either (R3 writes while it runs) | PAN, R3 |
| 9.26 | C | Seconds written while halted: the divider is 0 and the first second after starting is a whole one. Follows from 9.21 and 9.23. Tested from one side only: after MB 8 writes 59 seconds while halted and starts the clock, the minute comes at the latest 1 s + D later | MB 8 |

### Expected numbers of the tests

MB `mbc3_rtc`, in its order; D = 128 M-cycles (122 microseconds, 4 ticks of the crystal) is the tolerance, and the
program adds 10 M-cycles up to the latch, 22 where a register is written in between. Registers are written as
0C 0B 0A 09 08. The last rows are from R3.

| No. | | What is done | Expected | Source |
|---|---|---|---|---|
| 9.27 | T | Seconds = 0; wait 1 s + D; the same with 1 s - D | 1; 0 | MB 1 |
| 9.28 | T | Seconds = 59; half a second; minutes = 0; half a second + D; the same with - D | 01:00; 00:3B (minutes:seconds) | MB 2 |
| 9.29 | T | Halted, 00 00 00 00 3B, wait | 40 00 00 00 3B | MB 3 |
| 9.30 | T | 00 00 00 00 3B + 1 s | 00 00 00 01 00 | MB 3 |
| 9.31 | T | 00 00 00 3B 3B + 1 s | 00 00 01 00 00 | MB 3 |
| 9.32 | T | 00 00 17 3B 3B + 1 s | 00 01 00 00 00 | MB 3 |
| 9.33 | T | 00 FF 17 3B 3B + 1 s | 01 00 00 00 00 | MB 3, R3 |
| 9.34 | T | 01 FF 17 3B 3B + 1 s | 80 00 00 00 00 | MB 3, R3 |
| 9.35 | T | 81 FF 17 3B 3B + 1 s | 0C = 80: carry still set (only 0C is read) | R3 |
| 9.36 | T | Latch in the middle of the second before a minute; + D; - D | 01:00; 00:3B | MB 4 |
| 9.37 | T | Half a second, halt for 1 s, on again, half a second + D; - D | 1; 0 | MB 5 |
| 9.38 | T | Seconds 59, minutes 0; 2 s go by without an access; seconds = 0; latch | 01:00 | MB 6 |
| 9.39 | T | Write without latch, read; latch, read | old value; new value | MB 7 |
| 9.40 | T | Halted: hours 0, minutes 3F, seconds 3B; started; 1 s + D | hours 0, minutes 0 (seconds are not read) | MB 8 |
| 9.41 | T | One tick of the clock against the processor | 999.0 to 1001.0 ms | R3 |
| 9.42 | T | Clock halted for about 4 s | no tick | R3 |
| 9.43 | T | Time left after a write (9.21 to 9.23) | the named time, 1.5 ms more or less | R3 |

The README of MB and the text of R3 do not say on which cartridge they ran; both agree with each other where they test the
same. Type and sizes of the test programs: MB type 10, 32 KB ROM, RAM code 03; R3 type 0F, 32 KB ROM, RAM code 00, so
the clock must answer although there is no RAM. The last thing in MB is FF written to each register: 9.3.

### For the lazy version

| No. | | Fact | Source |
|---|---|---|---|
| 9.44 | C | Enough state: five running registers, five latched, `since` (clocks since the last second, 0 to 4,194,303) and the `gb.clock` up to which this is right. It is brought up to date in four moments only: latch, write to a clock register, save, and often enough that the 32-bit clock does not run over (1,024 seconds; 512 if the difference is taken with a sign, as `gb_past()` does) | 9.17 to 9.23 |
| 9.45 | T | **Before a write the clock must be brought up to date**, otherwise the minutes that went by are lost (9.38) | MB 6 |
| 9.46 | C | n seconds at once, also with values beyond the clock: single seconds while seconds are above 59 (at most 4); then whole minutes while minutes are above 59 (at most 4); then whole hours while hours are above 23 (at most 8); then it is an ordinary clock and can be divided: days + 1 for each 86,400. If days come above 511: carry on, days & 511 | 9.17, 9.18 |
| 9.47 | D | Console off: the save holds the running registers and the time of day of the player in seconds. On loading, the difference is added by 9.46, if halt is off and the difference is positive. A negative one (the player's clock was set back) counts as 0. **Our console has no clock that runs while it is off,** so there the clock of the cartridge goes on from where it stood when the game was saved last: head of `cart.c` | |
| 9.48 | D | A new cartridge: all registers 0, not halted, no carry. Games ask for the time anyway | |
| 9.49 | C | The clock of the player and the 4,194,304 Hz of the emulated machine drift apart (the screen is not exactly as fast as the original). While a game runs the clock goes with `gb.clock`, otherwise the tests fail; only the time with the game closed comes from the player | |

## 10. MBC5 (19-1E)

Up to 8 MB ROM, up to 128 KB RAM.

| No. | | Fact | Source |
|---|---|---|---|
| 10.1 | M, S | **RAMG, 0000-1FFF.** CTR: all eight bits count, only 0A enables, and 8A for example disables. RZ (Nintendo) says the same: anything but 0A disables | CTR, RZ |
| 10.2 | W | Against it PAN and TC: the low four bits decide, as in MBC1. Nobody names a measurement for a certain revision of the chip. D: eight bits (10.1). If a game or hack finds no RAM, this is the first thing to try | PAN, TC |
| 10.3 | M | **ROMB0, 2000-2FFF**: bits 0-7 of the bank. **ROMB1, 3000-3FFF**: bit 0 is bit 8 of the bank, others ignored (the test writes FE \| b) | ME, CTR |
| 10.4 | M | **Bank 0 is bank 0**, no rule 0 -> 1. Power-on: ROMB0 = 1, ROMB1 = 0 | ME, CTR |
| 10.5 | S | RZ gives ROMB0 after reset as 00 in one place and bank 1 in another. CTR: 1. Take 1: programs of 32 KB that never write need it | RZ, CTR |
| 10.6 | S | Old programs made for MBC1 that write the bank to 3000-3FFF hit ROMB1 here. Of the value only bit 0 counts | RZ |
| 10.7 | W | **RAMB, 4000-5FFF**: four bits, others ignored. Power-on 0. RAM of 8, 32, 128 KB | CTR, PAN |
| 10.8 | S | 6000-7FFF: nothing. A game that writes an MBC1 mode there is not disturbed | RZ |
| 10.9 | W | 0000-3FFF: always bank 0. 4000-7FFF: `(ROMB1<<8 \| ROMB0)`, cut | CTR |
| 10.10 | C | Compared by program with all tables of `mbc5/rom_512kb` to `rom_64Mb`: equal; bit 8 is not tested there (3.12) | ME |
| 10.11 | W | **Rumble (1C, 1D, 1E): bit 3 of RAMB is the motor**, 1 = on, and not a bank. So at most 8 banks (64 KB) of RAM. TC writes bit 4; that is counted from 1 | PAN, TC |
| 10.12 | W | The motor knows only on and off; the strength is made by switching (Pokémon Pinball does it in each picture with different shares) | PAN |
| 10.13 | D | For us: bit 3 is taken away before the bank is cut. The player can have the bit as an event if the handheld has a motor | |
| 10.14 | W | If rumble types are not separated, a game with 32 KB still works by 3.11 (bit 3 is cut), only 128 KB would not | C |
| 10.15 | M | Largest: Densha de Go! 2, 8 MB in two chips. All others up to 4 MB | GK, TC |
| 10.16 | W | Games: most of the Color games. Rumble: Pokémon Pinball (32 KB RAM), Perfect Dark, Star Wars Racer, Top Gear Pocket, Vigilante 8, Missile Command, Ready 2 Rumble, 10 Pin Bowling, Polaris SnoCross, Zebco Fishing and others | CTR, GK |
| 10.17 | C | RAM with 1B: 8, 32 or 128 KB (64 KB with code 05); with 1E at most 64 KB. The file: 21.A | 2.11, 2.18 |

## 11. MBC6 (20)

One game: Net de Get Minigame @ 100 (Japan, needs the mobile adapter). ROM 1 MB, RAM 32 KB, flash memory 1 MB (GK: chips
MSM538011E, the same kind as in the camera, W24257 and MX29F008TC).

| No. | | Fact | Source |
|---|---|---|---|
| 11.1 | W | 0000-3FFF: bank 0. Then two windows of **8 KB**: 4000-5FFF (A), 6000-7FFF (B), each with a bank of 8 KB, 00-7F (F 544: with bit 7 set no ROM seems to answer). RAM in two windows of **4 KB**: A000-AFFF (A), B000-BFFF (B), banks 0-7. CTR names more for the chip itself: 2 MB ROM, 512 KB RAM | PAN, F 544, CTR |
| 11.2 | W | 0000-03FF: RAM on with 0A, off with 00. 0400-07FF: RAM bank A. 0800-0BFF: RAM bank B | PAN |
| 11.3 | W | 0C00-0FFF: bit 0 connects the flash. 1000: bit 0 = 1 allows erasing and writing of block 0 and of the hidden bytes, 0 at the start; the other blocks do not ask for it | PAN |
| 11.4 | W | 2000-27FF: bank of A. 2800-2FFF: A shows ROM (00) or flash (08). 3000-37FF: bank of B. 3800-3FFF: the same for B | PAN |
| 11.5 | W | The game writes C6 to one of the 28xx/38xx registers, nobody knows why | F 544 |
| 11.6 | W | Flash MX29F008TC-14, 1 MB, 8 blocks of 128 KB and 256 hidden bytes, identification C2, 81. Commands as usual in flash: AA to 5555, 55 to 2AAA, then 90 identify, F0 end, A0 write 128 bytes, 80 AA 55 30 erase a block, 10 erase all. Bit 7 of the state = ready | PAN, F 544 |
| 11.7 | W | Two sources differ: blocks of 128 KB (PAN), of 4 KB (F 544, endrift) | |
| 11.8 | W | The game can be played with the banks of ROM and RAM alone; the flash holds games that were downloaded | F 544 |
| 11.9 | D | If it is built: 11.1 to 11.4 without flash; a window that shows flash reads FF. Start: A = 2, B = 3 (then 32 KB lie as without controller), RAM banks 0, 0 (not known) | |
| 11.10 | C | Save: 32 KB; with flash 1 MB + 256 bytes more | |

## 12. MBC7 (22)

ROM up to 2 MB; an acceleration sensor ADXL202 with two axes; serial EEPROM 93LC56. Kirby Tilt 'n' Tumble (U),
Korokoro Kirby (J), Command Master (J).

### Registers

| No. | | Fact | Source |
|---|---|---|---|
| 12.1 | W | 0000-1FFF: 0A = first lock open, else closed. 4000-5FFF: 40 = second lock open, else closed. Only if **both** are open the registers at A000 answer; otherwise reads FF, writes nothing. Power-on: closed (D) | PAN, F 448 |
| 12.2 | W | 2000-3FFF: ROM bank, seven bits. PAN: bank 0 is bank 0, "needs confirmation". Power-on 1 (D) | PAN |
| 12.3 | W | A000-AFFF: bits 4-7 of the address choose the register, bits 0-3 and 8-11 are ignored. B000-BFFF reads FF | PAN |
| 12.4 | W | Ax0x: write 55: the latched values become 8000. Ax1x: write AA: new values are latched, but only if they were erased since the last time. Both read FF. Other values do nothing (not fully sure) | PAN |
| 12.5 | W | Ax2x low, Ax3x high byte of X. Ax4x low, Ax5x high byte of Y. 8000 before the first latch | PAN |
| 12.6 | W | Ax6x reads 00. Ax7x reads FF. Ax9x-AxFx read FF | PAN |
| 12.7 | W | Lying flat: about 81D0 in both. Gravity makes about 70h. X: smaller = to the right, larger = to the left. Y: smaller = to the bottom, larger = to the top. A shake gives more; the largest value is not known | PAN |
| 12.8 | W | After a latch a program must not HALT for 1.2 ms, because the sensor needs the clock. Without meaning for us: the value is there at once | PAN |
| 12.9 | D | **Without a sensor:** nothing pressed = 81D0, 81D0. An analogue stick, or the direction pad as a second use of it: X = 81D0 - 70h * right, Y = 81D0 - 70h * down, with -1 to 1; a pad better in steps (some 8h per picture) than at once. Kirby uses the pad in menus only, so both at the same time are possible; to be tried with the game | |
| 12.10 | W | Ax8x: the pins of the EEPROM. Bit 7 CS, bit 6 CLK, bit 1 DI (to the chip), bit 0 DO (from the chip). CS, CLK, DI read as written. Bits 2-5: not described; D: 0 | PAN, F 448 |

### EEPROM 93LC56, 128 words of 16 bits

| No. | | Fact | Source |
|---|---|---|---|
| 12.11 | S | CS low: the chip forgets a command that is not finished, and DO is not driven. **D: DO reads 1 then, and always when no answer of 12.14 or 12.17 is there**: Kirby raises CS after a write and waits in a loop until bit 0 is 1 | DS, F 448 |
| 12.12 | S | With CS high, DI is taken at each rising edge of CLK. First a 1 is waited for (start); 0 before it is ignored. Then 2 bits of command, then 8 bits of address, high bit first. For 128 words the first of the 8 is ignored | DS |
| 12.13 | S | Commands, after the start bit: table 12.A | DS, PAN |
| 12.14 | S | READ: after the last bit of the address DO is 0 (a dummy bit); each rising edge after that gives one bit, D15 first. With the start bit as edge 1: edge 11 takes the last address bit, edges 12 to 27 give D15 to D0. If CS stays high the next word follows, without dummy | DS, C |
| 12.15 | S | WRITE, WRAL: after edge 27 (16 bits of data) the chip starts when CS falls. ERASE, ERAL: after edge 11 the same. If bits are missing, nothing is written | DS |
| 12.16 | S | At the start writing is forbidden. EWEN allows it, EWDS forbids it. Without permission WRITE, WRAL, ERASE, ERAL do nothing. Erased = FFFF; WRITE erases by itself | DS |
| 12.17 | S | After CS falls and rises again DO shows: 0 = still working, 1 = ready, until the next start bit. A write takes at most 6 ms, WRAL 15 ms. D: ready at once, DO = 1 | DS |
| 12.18 | C | How a program begins: 00 (CS low), 80 (CS high), C0 (a 0), 82, C2 (the start bit), then each bit with CLK low and CLK high | PAN |

**12.A**

| Start, command, address | | Then |
|---|---|---|
| 1 10 xAAAAAAA | READ | 16 bits out |
| 1 01 xAAAAAAA | WRITE | 16 bits in |
| 1 11 xAAAAAAA | ERASE one word | |
| 1 00 11xxxxxx | EWEN, allow writing | |
| 1 00 00xxxxxx | EWDS, forbid writing | |
| 1 00 10xxxxxx | ERAL, erase all | |
| 1 00 01xxxxxx | WRAL, write all | 16 bits in |

| No. | | Fact | Source |
|---|---|---|---|
| 12.19 | M | **All three games have the 93LC56**: the chip says LC56 in the opened Command Master, too (GK). In F 448 skaman says Command Master has the larger 93LC66 (256 words, the same number of edges, the first address bit counts); Tauwasser answers there that the boards take either chip and the size of the ROM does not tell which | GK, F 448, DS |
| 12.20 | D | 128 words, first address bit ignored, for every game | 12.19 |
| 12.21 | C | No battery, the EEPROM keeps itself. Save: 256 bytes. A file of 512 bytes from another program: see O18. RAM code in the head 00. D: each word low byte first; what other programs do is open | |

## 13. MMM01 (0B, 0C, 0D)

Several games and a menu. Built like an MBC1 for each game.

| No. | | Fact | Source |
|---|---|---|---|
| 13.1 | W | At the start it is **unmapped**: 0000-7FFF show the **last 32 KB** of the ROM, whatever the registers say. There is the menu with its own head. (TAU and PAN suspect that the lowest bit of the bank at 4000 still works in this state.) | PAN, TAU |
| 13.2 | W | All registers have seven bits and are 0 at the start | PAN |
| 13.3 | W | 0000-1FFF: bits 0-3 RAM on with A; bits 4-5 RAM mask; bit 6 = 1: map | PAN, TAU |
| 13.4 | W | 2000-3FFF: bits 0-4 ROM low; bits 5-6 ROM mid | PAN |
| 13.5 | W | 4000-5FFF: bits 0-1 RAM low; bits 2-3 RAM high; bits 4-5 ROM high; bit 6 = 1: the mode can no longer be changed | PAN |
| 13.6 | W | 6000-7FFF: bit 0 mode; bits 2-5 ROM mask for bits 1-4 of ROM low (bit 1 is ignored: bit 0 of ROM low can never be masked); bit 6 multiplex | PAN |
| 13.7 | W | When mapped, only RAM on, ROM low, RAM low and mode can be written. Everything else is fixed until the power goes off. There is no other way back to the menu | PAN |
| 13.8 | W | A bit that is set in a mask cannot be changed in ROM low or RAM low, neither mapped nor unmapped | PAN |
| 13.9 | W | Mapped, without multiplex. 0000-3FFF: `high<<7 \| mid<<5 \| (low & mask)`. 4000-7FFF: `high<<7 \| mid<<5 \| low`, where low gets bit 0 if all bits of it that are **not** masked are 0. RAM: `RAMhigh<<2 \| (mode ? RAMlow : RAMlow & RAMmask)` | PAN |
| 13.10 | W | With multiplex RAM low and ROM mid change places: 0000-3FFF `high<<7 \| (mode ? RAMlow : RAMlow & RAMmask)<<5 \| (low & mask)`; 4000-7FFF `high<<7 \| RAMlow<<5 \| low`; RAM `RAMhigh<<2 \| mid`. For games of 1 MB and more. Never used in a shop cartridge | PAN |
| 13.11 | W | The rule 0 -> 1 is worked out from the registers at each access; it does not change them. A new mask changes the result at once | PAN |
| 13.12 | W | Size of a game by ROM mask: 00000 512 KB, 10000 256 KB, 11000 128 KB, 11100 64 KB, 11110 32 KB. By RAM mask: 00 32 KB, 10 16 KB, 11 8 KB | PAN |
| 13.13 | C | The layout was tried by program with what the menus of five cartridges write for their 18 games (TAU): first bank and size by 13.3 to 13.9 come out as TAU lists them, all 18. Table 13.A | TAU |
| 13.14 | M | Cartridges: Momotarou Collection 2 (1 MB, the only one with RAM and battery), Taito Variety Pack, Mani 4 in 1 (Taito, Tomy, Irem; 512 KB each), Hudson 4 in 1 (1 MB) | TAU, GK |
| 13.15 | M, C, D | The RAM of Momotarou Collection 2 is **8 KB**: the chip on five opened boards is a 6265 of Rohm, 8192 x 8 bits (data sheet of the BR6265BF), and the letter for 64 Kbit is in the name of the board (TAU, names of boards). TAU says 64 KB on the page about the MMM01, and that the upper lines of the RAM are not connected. The menu gives one game bank 1 and the other bank 0; with 8 KB both are the same memory (3.11). D: size by 0149 of the head at the end (2.12, 2.18) | GK, TAU |
| 13.16 | D | RAM while unmapped: as mapped. Not known | PAN |
| 13.17 | D | The mask bits that come in the same write as the map bit count. Not known; the only cartridge with RAM writes them before | PAN, TAU |
| 13.18 | C | **The head at 0100 of the file is that of the first game**, with that game's type (for example 01 or 03). The right one is at size - 32 KB + 0100. So the last 32 KB must be looked at: 20.3 | PAN |
| 13.19 | G | Files where the menu stands first are said to exist, because of programs that look only at 0100. See Open | |

**13.A What the menus write**, then jump to 0100 of the game.

| Cartridge | Game | 2000 | 4000 | 6000 | 0000 | First bank | Size |
|---|---|---|---|---|---|---|---|
| Momotarou Collection 2 | Dengeki 2 | 00 | 01 | 01 | 3A, 7A | 00 | 512 KB |
| | Gaiden | 20 | 40 | 21 | 3A, 7A | 20 | 256 KB |
| Taito Variety Pack | Sagaia | 60 | 70 | 30 | 40 | 00 | 128 KB |
| | Chase H.Q. | 68 | 70 | 30 | 40 | 08 | 128 KB |
| | Bubble Bobble | 70 | 70 | 30 | 40 | 10 | 128 KB |
| | Elevator Action | 78 | 70 | 38 | 40 | 18 | 64 KB |
| Mani (Tomy) | 1, 2 | 00, 08 | 40 | 30 | 40 | 00, 08 | 128 KB |
| | 3, 4 | 10, 14 | 40 | 38 | 40 | 10, 14 | 64 KB |
| Mani (Irem) | 1, 2 | 00, 08 | 40 | 30 | 40 | 00, 08 | 128 KB |
| | 3, 4 | 10, 14 | 40 | 38, 3C | 40 | 10, 14 | 64, 32 KB |
| Hudson | 1 | 00 | 40 | 20 | 40 | 00 | 256 KB |
| | 2, 3, 4 | 10, 18, 20 | 40 | 30 | 40 | 10, 18, 20 | 128 KB |

## 14. M161

| No. | | Fact | Source |
|---|---|---|---|
| 14.1 | W | One cartridge: Mani 4 in 1 with Tetris, Tennis, Alleyway, Yakuman. One ordinary counter chip 74HC161 | PAN |
| 14.2 | W | A bank is 32 KB, at 0000-7FFF. Any write to 0000-7FFF sets it from bits 0-2. Start: bank 0 | PAN |
| 14.3 | W | **Only the first write after the power comes on counts**, also if it writes 0. After that the bank is fixed | PAN |
| 14.4 | W | No RAM, no battery, no save | PAN |
| 14.5 | C | The type byte in its head is in none of our documents. See 20.3 and Open | |

## 15. HuC1 (FF)

| No. | | Fact | Source |
|---|---|---|---|
| 15.1 | W | 0000-1FFF: **0E puts the infrared register at A000-BFFF; every other value puts RAM there. RAM can never be off.** Games still write 0A and 00 as with MBC1 | JR, PAN |
| 15.2 | W | 2000-3FFF: ROM bank, at least six bits (1 MB). Whether 0 gives 0 or 1 is not known. D: eight bits, cut; 0 gives 1 | PAN, CTR |
| 15.3 | W | 4000-5FFF: RAM bank, at least two bits (32 KB). 6000-7FFF: nothing known; games write there | PAN |
| 15.4 | W | Infrared read: C0 = no light, C1 = light. Write: bit 0 = 1 lamp on, 0 off | JR |
| 15.5 | D | Without another console: always C0 | |
| 15.6 | M | Games (8, all from Japan): Pokémon Trading Card Game, Pocket Bomberman, Nectaris GB, Super B-Daman Fighting Phoenix, Daikaijuu Monogatari: The Miracle of the Zone I and II, GB Kiss Mini Games, Chousoku Spinner. From general knowledge (G): the versions of the card game and of Bomberman for other countries have MBC5 | F 948, GK, NW |
| 15.7 | C | Battery yes. Save: as RAM code, 32 KB in the opened ones | GK |

## 16. HuC3 (FE)

RAM, infrared, a clock with an alarm and a beeper, which a small processor inside keeps.

| No. | | Fact | Source |
|---|---|---|---|
| 16.1 | W | 0000-1FFF, low four bits, what is at A000-BFFF: 0 = RAM, read only; A = RAM; B = command (write); C = answer (read); D = ready bit; E = infrared; others: reads FF, writes nothing | PAN, F 744 |
| 16.2 | W | 2000-3FFF: ROM bank, seven bits, 0 gives bank 0. 4000-5FFF: RAM bank, at least two bits (PAN); CTR gives up to 16 banks, so four. D: four, cut. All games have 32 KB (GK). 6000-7FFF: nothing seen; games write 01 | PAN, CTR |
| 16.3 | W | For B to E the address inside A000-BFFF does not matter. Line D7 is not connected: bit 7 reads 1 and is ignored when written | PAN |
| 16.4 | W | B, write: bits 4-6 command, bits 0-3 argument. That alone does nothing | PAN |
| 16.5 | W | D, write with bit 0 = 0: the command is done. D, read: bit 0 = 1 ready, 0 busy | PAN |
| 16.6 | W | C, read: bits 4-6 the last command, bits 0-3 the result | PAN |
| 16.7 | D | The command is done at once and D always reads FF (ready). How long it really takes is not known | |
| 16.8 | W | E: bit 0 as in HuC1, 0 without light. D: read gives 80 | PAN |
| 16.9 | W | Commands work on 256 places of 4 bits, and a pointer of eight bits. 1: read place, pointer + 1. 3: write argument, pointer + 1. 4: low half of the pointer. 5: high half. 6: see 16.10. 0 and 2: as 1 and 3, without + 1 (F 744; PAN: not known). 7: nothing seen | PAN, F 744 |
| 16.10 | W | 60: copy the time into places 00-06. 61: take the time from 00-06. 62: a question about the state; **the result must be 1, or the game does not start**. 6E twice: a sound | PAN |
| 16.11 | W | Places, low half first: 10-12 minute of the day (0 to 1439), 13-15 day (12 bits). In 00-06: 00-02 minute, 03-05 day. 26 kind of sound, 27 = 1 sound on, 58-5A and 5B-5D minute and day of the alarm | PAN, F 744 |
| 16.12 | W | 61 also moves the alarm, so that the time left until it stays. The alarm sounds only with the console off, unless place 07 is 1 | PAN, F 744 |
| 16.13 | W | Pocket Family GB2 sends 20 at the start (by 16.9 that writes 0 to the place under the pointer; others read it as "read". Nobody knows; we take 16.9) | PAN, F 744 |
| 16.14 | D | Seconds below the minute are kept by us, set to 0 by 61. Day 4095 -> 0. No alarm, no sound | |
| 16.15 | M | Games: Robopon Sun, Star, Moon and its Comic BomBom version; Pocket Family GB and GB2 | F 744, NW |
| 16.16 | C | Battery yes. Save: RAM by code (32 KB), and for the clock minute, day, the 256 places and the player's time | |
| 16.17 | W | Places 08-1F cannot be written by 3, places 20-FF can. CasualPokePlayer counts 00-05 as the time for 60 and 61, PAN 00-06; 06 and 07 switch the setting of the clock. From 20 on lies a list of alarms (minute, day, kind of sound). D: a write to 08-1F does nothing | F 744 |

## 17. Pocket Camera (FC)

ROM 1 MB, RAM 128 KB, controller MAC-GBD, sensor M64282FP.

| No. | | Fact | Source |
|---|---|---|---|
| 17.1 | W | **RAMG, 0000-1FFF: 0A allows only writing to RAM.** Reading RAM, and reading and writing the registers, is always possible. Power-on: not allowed | CAM |
| 17.2 | W | 2000-3FFF: ROM bank, six bits, 0 gives bank 0. Power-on 1 | CAM |
| 17.3 | W | 4000-5FFF: 00-0F a RAM bank; with bit 4 set: the camera registers. Power-on: RAM bank 0 | CAM |
| 17.4 | W | Registers repeat every 80h bytes in A000-BFFF. Only A000 can be read: bits 0-2 (1 and 2 as written), the others 0. All other registers read 00. All are 00 at the start | CAM |
| 17.5 | W | A000: writing bit 0 = 1 takes a picture. It reads 1 while the camera works and 0 when it is done. Bits 1 and 2 belong to the filter | CAM |
| 17.6 | W | While it works every RAM bank reads 00 and takes no write. A000 can be read | CAM |
| 17.7 | W | Writing bit 0 = 0 while it works stops it and RAM is there again. The next 1 goes on with the old picture and its old settings | CAM |
| 17.8 | W | A001: gain, edges, bit 7 = N. A002, A003: time of exposure, high and low byte. A004: voltage, edges, invert. A005: voltage, zero point. A006-A035: 4 x 4 places with 3 bytes each, for dithering and contrast, row by row | CAM |
| 17.9 | W | **How long it works, in periods of PHI: 32446 + (N ? 0 : 512) + 16 * exposure.** PHI is 1,048,576 Hz at normal speed, twice that at double speed: so it is M-cycles at either speed. 31 ms to 1.03 s | CAM, C |
| 17.10 | W | The sensor gives 128 x 128; the first and the last 8 lines are bad and are thrown away. The picture is 128 x 112: 16 x 14 tiles of 16 bytes, 3584 bytes | CAM |
| 17.11 | W | 0000-0FFF of the RAM hold the last picture of the sensor with all 128 lines, tile after tile, row after row, in the ordinary form of tiles. The 112 good lines are 0100-0EFF (A100-AEFF in bank 0); these the program copies when it keeps a photograph | CAM (Boichot) |
| 17.12 | W | In RAM: 30 photographs of 4 KB from 2000h on (E00h picture, 100h small picture, 100h notes); before it the own data of the program and the Game Face | CAM |
| 17.13 | D | **Without a sensor:** bit 0 is set for the time of 17.9, RAM reads 00 for that time, then a fixed picture of grey steps (or a picture from the player) is put to 0000-0FFF of the RAM (all 128 lines, 17.11), and bit 0 becomes 0. Never leave bit 0 at 1: the program waits for it | |
| 17.14 | D | The fixed picture is made without the matrix A006-A035: the text does not say how the three bytes are compared with the light, and the rest of that page must not be read (see the top) | |
| 17.15 | W | RAM can only be written while PHI is high. That matters for readers of cartridges, not for us | CAM |
| 17.16 | C | Battery yes. Save: 128 KB. Needs 128 KB of RAM whatever the head says | |
| 17.17 | W | Games: Game Boy Camera (U, E), Pocket Camera (J), the golden Zelda version | CAM |

## 18. TAMA5 (FD)

One game: Game de Hakken!! Tamagotchi Osutchi to Mesutchi (Japan). ROM 512 KB. Everything is from F 469.

| No. | | Fact | Source |
|---|---|---|---|
| 18.1 | W | No registers in 0000-7FFF. A001: number of a register; A000: its value, four bits. Both repeat through A000-BFFF (C) | F 469 |
| 18.2 | W | At the start the game writes 0A to A001 and reads A000 until it gets F1 (bits 4-7 read 1) | F 469 |
| 18.3 | W | Register 0: bits 0-3 of the ROM bank (16 KB); 1: bit 4. 4, 5: value to write, low and high. 6, 7: command and address, high and low; writing 7 starts it. C, D: answer, low and high | F 469 |
| 18.4 | W | 6 and 7 together: 00-1F write a byte of RAM (32 bytes); 20-3F read one; 40-6F commands of a small processor (40, 41 clock off and on, 41 also seconds = 0; 44, 45 set minute, hour; 46, 47 get them; 50, 51 alarm off and on); 70-7F nothing; 80-BF the clock chip itself | F 469 |
| 18.5 | W | Clock chip TC8521AM: four pages of 13 places of 4 bits. Processor TMP47C243M | F 469, GK |
| 18.6 | D | Not in the first version. What the small processor does is not known well enough. A file with FD gets a clear message instead of a hanging picture | |
| 18.7 | C | Save would be: 32 bytes and the clock | |

## 19. Boards without licence, and flash cartridges

| No. | | Fact | Source |
|---|---|---|---|
| 19.1 | W | **Wisdom Tree** (the Bible and games about it): one chip 74LS377. A bank is 32 KB, at 0000-7FFF. Any write to 0000-7FFF sets it: **the bank is the low byte of the address; the written value does not matter** | PAN |
| 19.2 | W | At the start the chip holds anything; so every bank has a head and a start of its own. D: bank 0 | PAN |
| 19.3 | W | No RAM | PAN |
| 19.4 | W | How to know it: title "WISDOM TREE" (the space may be 00), 0147 = 00, 0148 = 00 and the file larger than 32 KB. Or 0147 = C0 and 014A = D1 (homebrew) | PAN |
| 19.5 | W | It is a good board also for other files: types 00 above 32 KB that are collections of 32 KB games | PAN, C |
| 19.6 | W | EMS flash cartridge (title "EMSMENU" or "GB16M", or 0147 = 1B and 014A = E1): an outer bank is ORed to the ROM bank; 1000 with A5 opens and 98 closes the setting, 2000 remembers, 7000 takes it. PAN says it is not verified. Bung: 0147 = BE, nothing more known. A homebrew board TPP1 exists, too (GBX); its type byte BC is general knowledge (G). D: none of them | PAN, GBX |
| 19.7 | G | Boards of Sachen, Sintax, Li Cheng, BBD, Hitek and others mix the order of address or data lines, or ask for values against copying. GBX has names for them, but no document of ours describes them. D: they get what the type byte says | GBX |
| 19.8 | W | Nintendo Power cartridges (GB Memory) have a controller and flash of their own, and a menu. D: a file of the whole flash is not supported; a single game from it has its ordinary head and runs by it | ICE |

## 20. Which board is it, and what we build

### 20.1 Order of importance

D. How many games need it, and how much work it is. "First" = the core is no Game Boy without it.

| Rank | Board | Why | Work |
|---|---|---|---|
| 1 | none | Tetris | none |
| 2 | MBC1 | most DMG games | small |
| 3 | MBC5, with rumble types | most Color games; free games and homebrew | small |
| 4 | MBC3 with clock | Pokémon; the clock needs care | middle |
| 5 | MBC2 | some 20 to 30 games (G; 15 titles were opened, GK), Kirby's Pinball Land | small |
| 6 | MBC30 | Crystal (Japan), hacks with 4 MB | falls out of 4 |
| 7 | MBC1M | a handful of collections; a mooneye test | small, once it is known (6.6) |
| 8 | HuC1 | 8 games | small |
| 9 | Wisdom Tree | a handful of games (G) | very small |
| 10 | MMM01 | 6 collections | middle |
| 11 | MBC7 | 3 games, a good one among them; needs 12.9 | middle |
| 12 | HuC3 | 6 games | middle |
| 13 | Pocket Camera | 1 program, of little use without a camera; its save with photographs can be looked at | middle |
| 14 | M161 | 1 collection | very small, if it is known |
| 15 | MBC6 | 1 game, without flash | small |
| - | TAMA5, EMS, Bung, TPP1, Sachen ... | not built | |

First version: ranks 1 to 8. Ranks 9, 10, 11 next.

### 20.2 What decides

D. In this order; the first that fits.

| No. | | Rule |
|---|---|---|
| 20.3 | D | 1. `GBX!` at the end (1.6): what it says. 2. The logo at (size - 32 KB + 0104), size above 32 KB, and the type there (size - 32 KB + 0147) is 0B, 0C or 0D: **MMM01**; the head for RAM and battery is that one. 3. Type 0B-0D at 0147 itself: MMM01, too (and if the last 32 KB have no logo: the file has the menu in front; then the first 32 KB are taken for the last, G). 4. Type 01-03, 1 MB, logos as 6.6 and no bad file (6.8): **MBC1M**. 5. Title "WISDOM TREE", or C0 with 014A = D1 (19.4), both only if the type byte is in no table, or type 00 and more than 32 KB: **Wisdom Tree**. 6. 0F-13 and more than 2 MB, or RAM code 04 or 05: **MBC30**. 7. Otherwise table 2.A |
| 20.4 | D | M161 would fall under type 00 above 32 KB and get the Wisdom Tree board if nothing else is known. To tell it: 256 KB, type 00 or whatever its head says, title of the collection. Needs the head of that file (Open) |
| 20.5 | D | Type byte unknown: up to 32 KB none; up to 2 MB as MBC1 if bit 7 of 0143 is 0, otherwise MBC5; no battery unless 0149 is not 0, then with battery, because lost saves are worse than a file too many |
| 20.6 | D | Type says "none" but the program writes banks as with MBC1 (wrong head, G): no automatic help. The player may offer a choice of the board |
| 20.7 | D | TAMA5 (FD): message "this cartridge is not supported". Everything else starts |
| 20.8 | C | A hack that made a file larger keeps its type: an MBC1 file above 2 MB or an MBC3 file above 4 MB cannot be right. Cut as 3.12, no message |

### 20.9 One picture for the fast version

| No. | | Fact | Source |
|---|---|---|---|
| 20.10 | C | All boards except MBC6 can be held as two pointers for ROM (0000-3FFF, 4000-7FFF) and one for RAM (or none). They change only in a write to 0000-7FFF: reads of ROM need no question at all. MBC6 needs four for ROM (each 8 KB) and two for RAM | 4 to 19 |
| 20.11 | C | RAM is plain memory (pointer) unless: RAM is off or absent (reads FF, writes lost); MBC2 (4 bits, 512 places); a clock register; MBC7; HuC1, HuC3 in another mode than RAM; camera at work, camera registers, or camera with writing not allowed | |
| 20.12 | C | For RAM that is off one page of 8 KB of FF serves for reads. For MBC2 a page of 8 KB with F0 \| value, repeated 16 times, serves for reads; each write then goes to 16 places | |
| 20.13 | C | A write to ROM must end the block of a recompiler or reader that runs in 4000-7FFF (or in 0000-3FFF, for MBC1 in mode 1, MMM01, Wisdom Tree, M161): the next byte is from the new bank (3.5) | |

### 20.14 What A000-BFFF gives, in one table

| Board | RAM on | RAM off or other | No RAM on the board |
|---|---|---|---|
| none | - | - | FF |
| MBC1, MBC1M, MBC5, MMM01 | RAM | FF | FF |
| MBC2 | F0 \| value | FF | always there |
| MBC3 | RAM or latched clock | FF | FF; the clock answers |
| MBC7 | registers, if both locks are open | FF | - |
| HuC1 | RAM | RAM (never off); C0 in infrared mode | FF |
| HuC3 | RAM | 0: RAM, read only; B, 1-9, F: FF; C: answer; D: FF; E: 80 | FF |
| Camera | RAM, read and write | RAM, read only; 00 while it takes a picture | - |
| MBC6 | RAM in two windows | FF | - |
| M161, Wisdom Tree | - | - | FF |

## 21. Save files

| No. | | Fact | Source |
|---|---|---|---|
| 21.1 | D | A save exists if the type byte has B in table 2.A, or for MBC7. Otherwise nothing is written, also if there is RAM | 2.A |
| 21.2 | C | The file (`.sav`, `.srm`) is the RAM from bank 0 on, as the chip has it. Sizes: table 21.A | |
| 21.3 | D | A file that is shorter than the RAM fills the first part, the rest is FF. A longer one: the first part is the RAM, the rest can be a clock (21.4) | |
| 21.4 | M | In this repository the player writes the RAM and then the 8 bytes of the clock that the core offers. What they mean was found from outside, with small cartridges of our own in the core before this one: a number with sign, low byte first, **seconds of the host's clock less those of the cartridge's**. That core writes it when the game writes a clock register, cannot keep "halted", values above 59 and day 511, and hangs for good if the number lies in the future (issue 175). What we write: head of `cart.c` | runs of the present core as a black box |
| 21.5 | W, D | Other programs put 44 or 48 bytes behind the RAM: the five running registers (08 to 0C in this order), then the five latched ones, each in 4 bytes with the low byte first and the upper three 0; then, from byte 40, the time of writing in seconds since 1970 (UTC), low byte first, 4 bytes in the short form and 8 in the long one. A device without a clock writes a time far in the future, which a reader takes as "no time passed". D: known by the size (RAM + 44 or + 48); read both; 9.47 then adds the time | BGS |
| 21.6 | D | On a machine with a clock the time of day goes into the save when it is written, so the clock is right again after a pull of the battery, up to the last save | |
| 21.7 | W, C | When to write: programs are told to switch RAM off after using it (PAN, MBC1); a good moment for "the save has changed", better than each byte. Not for HuC1 (never off) and the camera; there and for games that leave RAM on a few seconds of quiet are needed | |

**21.A**

| Board | Bytes |
|---|---|
| MBC1, MBC3, MBC5, HuC1, none with RAM | by 0149 alone, as the core before this one: 8192 for 01 and 02, 32768 for 03, 131072 for 04 and everything above. What the chip does not have (2.18) is FF |
| MBC2 | 8192, the first 512 count |
| MBC3 with clock | the same as above (also 0 with type 0F), and the clock |
| MBC6 | 32768 (with flash 1048576 + 256 more) |
| MBC7 | 256 |
| MMM01 | by 0149 of the head at the end; the one cartridge has 8192 (13.15) |
| HuC3 | 32768, and the clock with its 256 places |
| Camera | 131072 |
| TAMA5 | 32, and the clock |

---

## 22. Open

Each with what our core does until somebody knows.

| No. | Question | Until then |
|---|---|---|
| O1 | **MBC5, RAMG**: eight bits (CTR, Nintendo) or four (PAN, TC)? Perhaps it differs between MBC5 and clones in flash cartridges. Answer: mooneye's `mbc5` has no test for it; a test on a genuine MBC5 | eight bits |
| O2 | **MBC3, RAMG**: four bits (TC) or all (PAN writes only 0A)? | four bits |
| O3 | **MBC3, RAMB**: 0D-0F; bits 4-7; does 04-07 repeat on an MBC3 as in 8.5 for each revision (MBC3, A, B)? | FF; ignored; yes |
| O4 | **MBC3, latch**: other values than 00 and 01; state at power-on; does it work with RAM off; the latched registers after power-on | 9.13, 9.15, 9.16 |
| O5 | **Did `rtc3test` and `mbc3_rtc` pass on a real MBC3?** Their texts do not say it, nor do the release notes of R3. They are the only source for 9.18, 9.21 to 9.23 | we follow them |
| O6 | Clock, accesses that follow each other faster than 4 M-cycles (9.9); the tick in the moment of a latch or write | nothing special |
| O7 | Clock, divider when seconds are written while halted (9.26) | 0 |
| O8 | Answered: the 8 bytes of the core before this one (21.4), the form of other programs (21.5). The player takes a clock only if the file is exactly RAM + 8 bytes long, so 21.5 is not read | 21.4 |
| O9 | **M161**: type byte, size and title in the head of the file, to recognise it | gets the board of its type byte, or the Wisdom Tree board; will probably not get past its menu |
| O10 | **MMM01**: lowest bit of the bank while unmapped; RAM while unmapped; mask bits in the write that maps; files with the menu in front | 13.1 without that bit, 13.16, 13.17, 20.3 |
| O11 | MMM01: which type bytes and RAM codes stand in the heads of the six files, at 0147 and in the last 32 KB. Rule 2 of 20.3 and the RAM of 13.15 depend on it | 20.3 |
| O12 | **Types 08, 09**: is RAM always on? | yes |
| O13 | MBC1 with 1 MB or more and 32 KB RAM in the head: no such board is known; BANK2 would go to both | formulas as they are |
| O14 | MBC1M: others than 1 MB; the complete list of games; whether a game exists that has a logo in bank 10 and is no MBC1M | 6.6 |
| O15 | HuC1: does bank 0 give 0 or 1; how many bits; 6000-7FFF | 1; eight; nothing |
| O16 | HuC3: how long a command takes; command 20; what the other commands answer; the day after 4095; seconds | 16.7, 16.14 |
| O17 | MBC7: bank 0; bits 2-5 at Ax8x; direction and size of the tilt as the games feel it; the byte order in other people's saves | 12.2, 12.9, 12.10, 12.21 |
| O18 | MBC7: Command Master, 93LC56 (GK, one cartridge opened) or 93LC66 (skaman)? Saves of other programs with 512 bytes: is the second half a copy of the first? | 256 bytes; of a longer file the first 256 |
| O19 | MBC6: registers at power-on, the value C6, size of a flash block | 11.9 |
| O20 | Camera: how the matrix is compared with the light (must come from a text that is no emulator code: the data sheet of the sensor or the notes of AntonioND's research, as a PDF) | 17.13, 17.14 |
| O21 | TAMA5: the commands of the small processor | not built |
| O22 | RAM code 01: no cartridge. Are there programs that test for 2 KB, repeated four times? | 8 KB |
| O23 | Copier heads of 512 bytes (1.5): general knowledge, needs a source or a file | 1.5 |
| O24 | Files and boards whose size is no power of two (1.3) | FF |
| O25 | Exact value of undriven lines (3.7): a byte that went over the bus just before can be seen. No licensed game is known to need it | FF |
| O26 | Wisdom Tree: start value; list of the games and whether all have the title; does a file of type 00 above 32 KB exist that wants another board | bank 0; 20.3 |
| O27 | Numbers of games for each board (20.1, rank 5 and 9 are estimates). Gekkio's database has a page for each board, but only with cartridges that somebody opened | |
| O28 | Nintendo's own manual (Game Boy Programming Manual, the chapter on controllers) could be read only through RZ and PAN. With it many W of chapters 5 to 10 and 12 could become S | |
