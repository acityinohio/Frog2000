# Cartridges of the NES: files, boards, chips
What somebody needs to read a game file and to build the circuits in the cartridge, in our own words, from descriptions
of the hardware. No source of an emulator was read for it. The processor, the picture chip and the sound of the console
have sheets of their own (`cpu.md`, `ppu.md`, `apu.md`). The Famicom Disk System (number 20) is not a cartridge and is
not in here.

**Sources.** [page] is a page of the NESdev wiki, nesdev.org/wiki/page, from notes made of copies of December 2026 and
January 2027. E is Martin Korth, "Everynes", text version: the chapters on cartridges, mappers and the Vs. System. A
section names its pages in its title; a fact without a name is from those.

Skipped, one line each: the snippet that recognises NES 2.0 [NES 2.0]; program examples on [MMC1], [Bus conflict] and
[MMC5 audio]; pseudo code of the interrupt on [RAMBO-1], of the line detection on [MMC5] and of the channel update on
[Namco 163 audio]; a loop in E, mapper 90 (E tells its meaning in words as well: M90.2).

**Which one counts.** Where the wiki and E disagree both are written down. The wiki counts for us: it has measurements
and pictures of opened chips, E is older and often deduced from a game file.

**Marks.**

| Mark | Meaning |
|---|---|
| none | the page named in the head of the section says it |
| **[E]** | only E says it. For rare boards that often means: seen in the code of one game |
| **[calc]** | concluded or calculated here from other facts |
| **[mem]** | from memory, to check: general knowledge without a document at hand. Needs a source before it counts |
| **[?]** | the source itself is unsure, or contradicts itself |
| O1, O2 ... | the question with that number in the last chapter |

**Numbers.** `1.x` the file, `2.x` rules for all boards, `M4.3` fact 3 about mapper number 4, `V.x` the interrupt of the
VRC chips, `L.x` collections, `S1.x` and so on the sound chips, `O` the open questions. Comments in the code name these
numbers, so they never change; a gap is a fact that was taken out. Common boards come first, then all others by number.
`$` is hexadecimal, bit 0 is the lowest. K = 1024 bytes. "Clock" is one clock of the processor (one period of M2), "dot"
one dot of the picture chip: 3 dots for each clock on NTSC and Dendy, 3.2 on PAL.

**Words.** PRG: what the processor reads. CHR: patterns, what the picture chip reads at `$0000-$1FFF`. CIRAM: the 2K in
the console for name tables. "Bank n of 8K" begins at byte n x 8192 of the ROM. "Last" is the last bank of the ROM,
"last but one" the one before. Kinds of mirroring are written **VM, HM, 1A, 1B, 4S**: see 2.9. The wiki speaks of
"arrangement" on some pages and of "mirroring" on others, which are opposite words for the same wire; here everything is
brought to these five.

## 1. The file
### The old header, iNES [INES]
- **1.1** Order of the file: header, 16 bytes; trainer, 512 bytes, only if byte 6 bit 2 is set; PRG-ROM; CHR-ROM; for
  PlayChoice-10 perhaps 8192 bytes of hint screen and 32 bytes of key data (often missing); perhaps a title of 128 (or
  127) bytes of text.
- **1.2** The header.

| Byte | Meaning |
|---|---|
| 0-3 | `$4E $45 $53 $1A` |
| 4 | PRG-ROM in units of 16K |
| 5 | CHR-ROM in units of 8K; 0: the board has CHR-RAM |
| 6 | bit 0 mirroring, bit 1 battery, bit 2 trainer, bit 3 other name table circuit, bits 7-4 = mapper bits 3-0 |
| 7 | bit 0 Vs. System, bit 1 PlayChoice-10, bits 3-2 = 2: NES 2.0 (1.9), bits 7-4 = mapper bits 7-4 |
| 8 | PRG-RAM in units of 8K; 0 stands for 8K. Rarely filled in |
| 9 | bit 0: 0 NTSC, 1 PAL. Rarely filled in |
| 10 | not official: bits 1-0 0 NTSC, 2 PAL, 1 or 3 both; bit 4 = 1: no PRG-RAM; bit 5 = 1: bus conflicts. Rare |
| 11-15 | 0 |
- **1.3** Byte 6 bit 0: 0 = HM, 1 = VM. Boards that switch the mirroring themselves ignore it.
- **1.4** Byte 6 bit 1: memory at `$6000-$7FFF`, or other memory of the cartridge, keeps its content without power. With
  mapper 30 and the board GTROM it means that the game writes into its own flash ROM.
- **1.5** Byte 6 bit 3: 4S, with memory for name tables on the cartridge. Used with mapper 4 (Rad Racer 2) and 206
  (Gauntlet). Other meanings: mapper 30 (M30.3) and 218 (M218.1); old files with 78 and 70 use it for the kind of
  switching. Mapper 77, Vs. System and GTROM always have four name tables, whatever the bit says.
- **1.6** Trainer: 512 bytes that lie at `$7000-$71FF` when the game starts. Made for copiers; games as they were sold
  have none. So a file with a trainer needs PRG-RAM there [calc].
- **1.7** Old files carry text in bytes 7 to 15, for example `DiskDude!`. Then byte 7 is a letter: the mapper number is
  wrong by 64 for a `D`. Such files have only four bits of mapper number, 0 to 15.
- **1.8** Three generations: archaic (only bytes 0-6 count, mappers 0-15), iNES (bytes 7-9, mappers 0-255), NES 2.0.
- **1.9** Telling them apart, in this order:

| Test | Kind |
|---|---|
| (byte 7 and `$0C`) = `$08`, and the size that bytes 4, 5, 9 give is not more than the file | NES 2.0 |
| (byte 7 and `$0C`) = `$04` | archaic: ignore bytes 7-15 |
| (byte 7 and `$0C`) = `$00` and bytes 12-15 all 0 | iNES |
| anything else | older iNES or archaic: ignore bytes 7-15, or at least mapper bits 7-4 |

`DiskDude!` gives `$44` and falls into the second line [calc]. **[E]** tells it by byte 15 alone: not 0 means bytes 7-15
are all garbage. Same result for that text.
- **1.10** Many PlayChoice files count the hint screen as another 8K of CHR-ROM instead of setting byte 7 bit 1. **[E]**
- **1.11** Old files of games with a small PRG-ROM are padded: Galaxian has 8K and its files have 16K (the same twice).
  The file format cannot say less than 16K without NES 2.0. [NROM]
- **1.12** Length of the file. Needed are 16 + trainer + PRG + CHR. More than that: PlayChoice data, a title, or in NES
  2.0 further ROMs (1.24). Less than that is not described anywhere: O10. PRG size 0: not described: O10.

### NES 2.0 [NES 2.0]
- **1.13** The header.

| Byte | Bits 7-4 | Bits 3-0 |
|---|---|---|
| 4 | PRG-ROM size, low 8 bits | |
| 5 | CHR-ROM size, low 8 bits | |
| 6 | mapper bits 3-0 | bit 3 other name table circuit, 2 trainer, 1 battery, 0 mirroring, as in iNES |
| 7 | mapper bits 7-4 | bits 3-2 = `10`; bits 1-0 console: 0 NES/Famicom/Dendy, 1 Vs., 2 PlayChoice-10, 3 see byte 13 |
| 8 | submapper | mapper bits 11-8 |
| 9 | CHR-ROM size, high 4 bits | PRG-ROM size, high 4 bits |
| 10 | PRG-RAM with battery, or EEPROM: shift | PRG-RAM without battery: shift |
| 11 | CHR-RAM with battery: shift | CHR-RAM without battery: shift |
| 12 | - | bits 1-0 timing: 0 NTSC (2C02), 1 PAL (2C07), 2 works on several, 3 Dendy (UA6538) |
| 13 | Vs.: kind of hardware | Vs.: picture chip; or with console 3: the extended kind (1.22) |
| 14 | - | bits 1-0 number of further ROMs |
| 15 | bits 6-0: what is plugged in by default (1.23) | |
- **1.14** ROM sizes. If the high 4 bits are `$0-$E`: size = 12-bit number x 16K for PRG, x 8K for CHR. If they are
  `$F`: the low byte is E (bits 7-2) and M (bits 1-0), and the size is 2^E x (2M + 1) bytes. This form is only for sizes
  that the first one cannot express.
- **1.15** RAM sizes: shift 0 = none, otherwise 64 << shift bytes; 7 = 8K, 9 = 32K.
- **1.16** CHR-RAM has to be named in byte 11. No CHR-ROM does not mean 8K of RAM here, unlike in iNES.
- **1.17** Not counted in bytes 10 and 11: memory that always lies at `$2000-$2FFF` (4S); the 1K inside the MMC5; the
  128 bytes inside the Namco 163. Battery bit without battery memory in bytes 10 and 11 therefore means memory inside a
  chip, or flash.
- **1.18** Byte 6 bit 0 is only valid for boards that cannot switch mirroring. Bit 3: 4S for mappers 4, 206 and 262;
  other use for 30 and 218.
- **1.19** Byte 12: licensed games have the value of the region they were sold in, 2 if the same PRG was sold for NTSC
  and PAL. 3 only for clones. A convention, not a property of the hardware.
- **1.20** Vs. System, byte 13 bits 3-0: the picture chip.

| Value | Chip | Value | Chip |
|---|---|---|---|
| 0 | 2C03 (any) | 8 | 2C05-01, signature unknown; its only game does not look |
| 2, 3, 4, 5 | 2C04-0001, -0002, -0003, -0004 | 9 | 2C05-02: (`$2002` and `$3F`) = `$3D` |
| 1, 6, 7, `$C-$F` | reserved | `$A` | 2C05-03: (`$2002` and `$1F`) = `$1C` |
| | | `$B` | 2C05-04: (`$2002` and `$1F`) = `$1B` |

The 2C05 chips have `$2000` and `$2001` exchanged.
- **1.21** Vs. System, byte 13 bits 7-4: 0 one machine; 1 protection of RBI Baseball; 2 of TKO Boxing; 3 of Super
  Xevious; 4 of Ice Climber (Japan); 5 two machines; 6 two machines, Raid on Bungeling Bay. More in M99.
- **1.22** Extended kind of console: 3 clone with decimal mode, 4 console with EPSM (a sound module), 5 VT01 with red
  and cyan palette, 6 VT02, 7 VT03, 8 VT09, 9 VT32, `$A` VT369, `$B` UM6578, `$C` Famicom Network System. All but 3 and
  4 are other machines and not in this sheet.
- **1.23** Byte 15, what is plugged in. 00 not told; 01 two pads; 02 Four Score; 03 Famicom 4 players; 04, 05 Vs.,
  player 1 at `$4016`, at `$4017`; 06 eight players; 07 Vs. Zapper; 08, 49 Zapper at `$4017`, at `$4016`; 09 two
  Zappers; 0A Bandai Hyper Shot gun; 0B, 0C Power Pad A, B; 0D, 0E Family Trainer A, B; 0F, 10, 4A Vaus of NES, of
  Famicom, prototype; 11 two Vaus and recorder; 12 Konami Hyper Shot; 13 Pachinko; 14 Exciting Boxing; 15 Jissen
  Mahjong; 16 Party Tap; 17 Oeka Kids tablet; 18 Barcode Battler; 19 Miracle Piano; 1A Pokkun Moguraa; 1B Top Rider; 1F,
  2E R.O.B.; 20 data recorder; 21 Turbo File; 23 Family BASIC keyboard; 29, 48 SNES mouse at `$4016`, at `$4017`; 2B two
  SNES pads; 2D U-Force; 50 Hori Track. All others to 4F are rarer: keyboards, mice, mats and toys.
- **1.24** Further ROMs lie behind CHR-ROM and take the rest of the file: PlayChoice-10 (8K program, 16 + 16 bytes,
  number 3), the speech ROM of mapper 86 submapper 1, the PARCOR ROMs of mapper 3 submapper 3 (M3.7), the controller ROM
  of mapper 355, trainers of 561 and 562.
- **1.25** Vs. machines with two processors: the first half of PRG is for the first, the second half for the second. 32K
  of CHR: 16K each; 16K: both have the same. 24K for each processor lie at `$A000-$FFFF`. Two odd ones: Gumshoe (one
  processor) 32K + 8K (M99.1), Raid on Bungeling Bay 32K + 8K at `$E000` of the second.
- **1.26** Submappers. 0 always means what iNES means: "not told". The values stand with each mapper below. Withdrawn
  numbers (mapper 1: 1, 2, 3, 4; 16: 1, 2, 3; 19: 1; 78: 2) mean nothing any more.
- **1.27** UNIF is another format: 32 bytes of header that begin with `UNIF`, then pieces with a name of 4 letters, a
  length of 4 bytes (low byte first) and data. `MAPR` names the board in words, `PRG0`-`PRGF` and `CHR0`-`CHRF` are the
  ROMs, `MIRR` one byte (0 HM, 1 VM, 2 1A, 3 1B, 4 4S, 5 by the board), `BATR` battery, `TVCI` 0 NTSC, 1 PAL, 2 both.
  **[E]**

## 2. Rules for all boards
### What the cartridge sees
- **2.1** Lines at the connector that matter. **[E, pin-outs; PRG RAM circuit]**

| Line | What |
|---|---|
| A0-A14, D0-D7, R/W | address, data, direction (1 = read) of the processor. A15 is missing |
| M2 | clock of the processor; high in the second part of a clock, when the address is valid |
| /ROMSEL (E: /PRG) | NOT (M2 AND A15): low for every access to `$8000-$FFFF`. Falls up to 33 ns after M2 rises |
| /IRQ | interrupt to the processor, active while low |
| PPU A0-A13, D0-D7, /RD, /WR | address, data, read, write of the picture chip |
| CIRAM A10, CIRAM /CE | inputs of the console's 2K: which half, and whether it answers. The cartridge drives both |
| PPU /A13 | A13 inverted; most boards tie CIRAM /CE to it |
- **2.2** `$6000-$7FFF` is decoded as: /ROMSEL high, M2 high, A14 and A13 high. [PRG RAM circuit]
- **2.3** There is no reset line. A mapper keeps its registers when the reset button is pressed, unless it notices that
  M2 stands still, or that `$FFFC` is read. **[E]** Boards that do: MMC5, after more than about 11.2 us without M2
  (M5.30); 41, 226, 234: registers to 0 **[E]**; 52: register to 0 and open for one write again **[E]**; 230, 233: go to
  the other game or half (L.1).
- **2.4** State after power on: registers are undefined unless a fact below says more. E often writes "initially 1st
  bank"; E itself calls most of that unproved. Games that work on the console have valid vectors in each bank that can
  lie at `$E000-$FFFF`, or the board has a fixed bank there.
- **2.5** When a write takes effect. Boards with a 74161 latch: clock = /ROMSEL, load = R/W **[E]**, so the latch takes
  the data when /ROMSEL rises, which is the end of the write clock. The next clock of the processor already reads from
  the new bank; the picture chip has the new bank from that moment on, in the middle of a fetch if it must be [calc].
  Chips (MMC1, MMC3 and so on) also take the value at the end of the clock [mem].
- **2.6** A bank number that is too large for the ROM: the board has no wire for the upper bits, so they do not count,
  and the number is taken modulo the number of banks [calc]. "Last bank" is the number with all ones, taken the same way
  [calc]. ROMs whose size is not a power of two: O11.
- **2.7** Instructions that read, change and write back (INC, ASL ...) write twice: the old value in the last clock but
  one, the new one in the last. Every latch takes both; only the MMC1 ignores the second (M1.5).
- **2.8** Counters that count clocks see M2, and M2 goes on while the processor is halted for sprite or sample DMA
  [mem].

### Name tables
- **2.9** The kinds of mirroring. The number is the half of CIRAM that answers.

| Name | CIRAM A10 is | `$2000` | `$2400` | `$2800` | `$2C00` | Also called |
|---|---|---|---|---|---|---|
| VM | PPU A10 | 0 | 1 | 0 | 1 | vertical mirroring, horizontal arrangement |
| HM | PPU A11 | 0 | 0 | 1 | 1 | horizontal mirroring, vertical arrangement |
| 1A | 0 | 0 | 0 | 0 | 0 | one screen, lower, "BLK0" |
| 1B | 1 | 1 | 1 | 1 | 1 | one screen, upper, "BLK1" |
| 4S | - | own | own | own | own | four tables: 2K or 4K of RAM in the cartridge |
- **2.10** `$3000-$3EFF` is the same memory as `$2000-$2EFF`: PPU A12 does not go to CIRAM [calc].
- **2.11** Boards whose CHR bank lines go to CIRAM A10 (95, 118, 154, 158, 207) or that switch ROM into the name tables
  (5, 19, 24, 68, 90) decode PPU A10-A12 also for addresses with A13 = 1. At `$2000-$2FFF` PPU A12 is 0 [calc].

### Bus conflicts [Bus conflict]
- **2.12** If the ROM does not switch its output off during a write, processor and ROM both drive the data bus. A 0 is
  stronger than a 1, for the processor and for mask ROMs: the board sees **written value AND ROM byte at that address**.
- **2.13** Games write a value to an address that holds the same value, so most of them do not notice. Programs made
  without knowledge of this (early homebrew, conversions, hacks) fail if the conflict is there.
- **2.14** Which boards have it:

| Conflicts | Boards (mapper) |
|---|---|
| yes | 2, 3, 7 with AMROM, 11, 13, 34 with BNROM, 66, 72, 185 |
| | **[E]** 70, 77, 89, 92, 93, 94, 96, 97, 180, 188, 244; [mem] 78, 152 |
| no | all with a chip of their own (MMC, VRC, Namco, Irem, Taito, Bandai FCG, Sunsoft, RAMBO-1, 71, 232, 28) |
| | 7 with ANROM or AN1ROM; 34 with NINA-001; 30 with flash; registers outside `$8000-$FFFF` |
| depends | AOROM (7), by the wiring of the ROM |
- **2.15** NES 2.0 tells it for 2, 3, 7, 11 by submapper 1 (no) and 2 (yes), for 30 by 1 and 2. Submapper 0: O19.

### Memory at $6000-$7FFF and reads that nobody answers
- **2.16** Open bus: where nothing answers, the processor reads what was on the data bus last. After `LDA $6000` that is
  the high byte of the address, `$60` [calc]. Boards without PRG-RAM, and those whose RAM is switched off, do that.
- **2.17** For the picture chip: the low 8 address lines and the data lines share pins; with no CHR answering it reads
  back the low byte of the address it has just put out [mem]. Named for mapper 185: "open bus, differs between
  consoles".
- **2.18** RAM of less than 8K is repeated up to `$7FFF` unless the section says otherwise.
- **2.19** Where a cartridge keeps its saves. PRG-RAM of 8K: 1, 4, 5, 10, 18, 19, 69, 85, 153 and more; 2K or 4K: 0
  (Family BASIC); 16K (one of two chips) and 32K: 1, 5. Inside a chip: MMC6 1K (4 submapper 1); Namco 163 128 bytes
  (19); X1-005 128 bytes (80, 207) and X1-17 5K (82) [mem]. EEPROM: 256 bytes (16 submapper 5, 157), 128 bytes (159).
  The PRG-ROM itself as flash, in sectors of 4K: 30.
- **2.20** iNES files cannot tell 8K from "none" (byte 8 = 0 stands for 8K), so a game that relies on open bus there
  cannot be recognised by its header. Named in the sources: Low G Man (4). We do: with an old file of number 4 that
  names no memory and has no battery, `$6000-$7FFF` is open bus until something is written there.

## M0: NROM [NROM]
- **M0.1** No register. PRG 16K or 32K, 16K is seen twice (`$8000` and `$C000`). CHR-ROM 8K. Mirroring fixed, HM or VM
  by solder pads. No interrupt.
- **M0.2** PRG-RAM only with Family BASIC: 2K, version 3: 4K, at `$6000-$7FFF`, with batteries and a switch that closes
  it.
- **M0.3** Homebrew uses number 0 with 8K of CHR-RAM. Boards of Nintendo do not do that.
- **M0.4** Files with an unknown board were often given number 0; more than 32K + 8K is a sign of it. **[E]**
- **M0.5** NROM-368, homebrew: number 0 with 48K of PRG in the file. 46K of them lie at `$4800-$FFFF`, the last byte at
  `$FFFF`; the first 2K of the file are not seen. No memory at `$6000`. [the linker file and the program `test1` of the
  test nrom368]

## M1: MMC1, boards SxROM [MMC1]
- **M1.1** PRG-ROM to 256K, to 512K with the trick of M1.13. PRG-RAM none, 8K, 16K or 32K. CHR to 128K, ROM or RAM. No
  interrupt, no bus conflicts.

### The serial port
- **M1.2** Every write to `$8000-$FFFF` goes to one port. It has a shift register of 5 bits.
- **M1.3** Written value with bit 7 = 1: the shift register is emptied, and the control register becomes (control OR
  `$0C`): PRG mode 3. The address does not matter. The other three registers and the other bits of control stay.
- **M1.4** Bit 7 = 0: bit 0 of the value is taken, lowest bit of the later value first. With the fifth such write the 5
  bits go to a register, and the shift register is empty again. The register is chosen by **A14 and A13 of the fifth
  write**, the addresses of the first four do not matter: `$8000-$9FFF` control, `$A000-$BFFF` CHR bank 0, `$C000-$DFFF`
  CHR bank 1, `$E000-$FFFF` PRG bank.
- **M1.5** **Writes in two clocks that follow each other:** of the second one only bit 7 counts. If its bit 7 is 0 it is
  ignored: nothing is shifted. If its bit 7 is 1 it resets as always. Only INC, DEC, ASL, LSR, ROL, ROR and their
  unofficial relatives write twice in a row to one address; pushes to the stack go elsewhere [calc]. What follows
  [calc]:

| Old value (first write) | New value (second write) | Effect |
|---|---|---|
| bit 7 = 1 | bit 7 = 0 | reset; the second is ignored |
| bit 7 = 0 | bit 7 = 0 | one bit, bit 0 of the **old** value |
| bit 7 = 0 | bit 7 = 1 | bit 0 of the old value, then reset: in the end a reset |
| bit 7 = 1 | bit 7 = 1 | reset |

Bill & Ted's Excellent Adventure and Shinsenden need this.
- **M1.6** The shift register keeps its bits for any time between two writes, also through an interrupt [calc].

### Registers
- **M1.7** Control, bits 4-0 = `CPPMM`.

| Bits | Values |
|---|---|
| 1-0 mirroring | 0 1A, 1 1B, 2 VM, 3 HM |
| 3-2 PRG mode | 0, 1: 32K at `$8000`, bit 0 of the bank number ignored |
| | 2: bank 0 fixed at `$8000`, 16K switched at `$C000` |
| | 3: 16K switched at `$8000`, last bank fixed at `$C000` |
| 4 CHR mode | 0: 8K, number from CHR bank 0, its bit 0 ignored |
| | 1: 4K at `$0000` from CHR bank 0, 4K at `$1000` from CHR bank 1 |
- **M1.8** CHR bank 0 and 1: 5 bits, in units of 4K. With 8K of CHR only bit 0 chooses memory (in 4K mode; in 8K mode
  nothing).
- **M1.9** PRG bank: bits 3-0 in units of 16K. Bit 4 depends on the chip. MMC1B and later (mapper 1): 1 = PRG-RAM off,
  `$6000-$7FFF` is open bus; 0 after power on. MMC1A (155): PRG-RAM is always on; bit 4 = 0: the fixed bank is first or
  last of 256K, as in the MMC1B; 1: bit 3 of the register goes straight to PRG A17, for the fixed bank too. Two games
  need the MMC1A: they write PRG values `$10-$1F` and still use the RAM.
- **M1.10** Power on: PRG mode 3 on most chips; tests found exceptions. Several games have a reset vector only each 32K,
  so mode 2 does not happen there. The other registers are not told. **[E]** first bank at `$8000`, last at `$C000`.

### What else the CHR registers switch
- **M1.11** On boards with little CHR the free upper bits of the CHR registers do other work. A bit has all the meanings
  whose condition is true:

| Bit | CHR | Other |
|---|---|---|
| 0 | A12 | |
| 1 | A13, CHR 16K or more | |
| 2 | A14, CHR 32K or more | PRG-RAM A13 if there are 32K |
| 3 | A15, CHR 64K or more | PRG-RAM A13 if there are 16K (SOROM), A14 if there are 32K (SXROM) |
| 4 | A16, CHR 128K | PRG-ROM A18 if it has 512K; SNROM: PRG-RAM off while 1; SZROM: PRG-RAM A13 |
- **M1.12** In 8K CHR mode CHR bank 0 is the one that counts. In 4K mode it is the register of the half that the picture
  chip is reading: PPU A12 = 0 register 0, A12 = 1 register 1. If the two differ in such a bit, PRG or RAM change while
  the picture is drawn. Games keep both the same, or use 8K mode.
- **M1.13** PRG of 512K (SUROM, SXROM): bit 4 chooses the half for everything, the fixed bank too. So the "last bank" is
  bank 15 or 31.
- **M1.14** SNROM: the RAM answers only if bit 4 of the PRG register and bit 4 of the CHR register are both 0.
- **M1.15** SZROM (A Ressha de Ikou): CHR-ROM and 16K of RAM; bit 4 is the RAM bank, bits 3-0 CHR. In NES 2.0: 8K
  without and 8K with battery, CHR 16K or more. Of 16K only one chip has the battery (SOROM too): "the first RAM chip will
  not retain its data, but the second one will". So it is bank 1, if the first chip is the one of bank 0 [calc]. [SxROM]
- **M1.16** SEROM, SHROM, SH1ROM (submapper 5): PRG A14 does not come from the MMC1. 32K fixed, the PRG register does
  nothing. What the boards have at most (PRG-ROM, PRG-RAM, CHR-ROM if no RAM is named):

| Boards | What |
|---|---|
| SAROM; SBROM; SCROM | 64K, 8K, 64K; 64K, -, 64K; 64K, -, 128K |
| SEROM; SHROM; SIROM | 32K, -, 64K; 32K, -, 128K; 32K, 8K, 64K |
| SFROM; SGROM, SMROM; SLROM | 256K, -, 64K; 256K, -, 8K RAM; 256K, -, 128K |
| SJROM; SKROM; SNROM | 256K, 8K, 64K; 256K, 8K, 128K; 256K, 8K, 8K RAM |
| SOROM; SUROM; SXROM; SZROM | 256K, 16K, 8K RAM; 512K, 8K, 8K RAM; 512K, 32K, 8K RAM; 256K, 16K, 64K |
- **M1.17** Other numbers and submappers: 155 is the MMC1A; submapper 6 the board 2ME of the Famicom Network System
  (M155); 7 Kaiser KS-7058 with fixed mirroring; 105 see M105. 161 is the same as 1 **[E]**.

## M2: UxROM [UxROM]
- **M2.1** 16K at `$8000` switched, last bank fixed at `$C000`. CHR-RAM 8K, not switched. Mirroring fixed (header). No
  interrupt. Write `$8000-$FFFF`: bank for `$8000-$BFFF`, bits 2-0 on UNROM (128K), 3-0 on UOROM (256K). Bus conflicts
  on Nintendo's boards; submapper 1 none, 2 yes, 0 not told.
- **M2.2** Larger boards (homebrew, 512K and more) use up to all 8 bits. Number 2 with the full value as the bank covers
  everything (2.6).
- **M2.3** PRG-RAM only on a few: Alwa's Awakening 8K with battery, some Subor cartridges without.
- **M2.4** Related: 71 (M71), 94, 180, 188, 30.

## M3: CNROM [CNROM]
- **M3.1** PRG 32K or 16K (twice), fixed. CHR-ROM in banks of 8K, to 32K. Mirroring fixed (header). No interrupt. Write
  `$8000-$FFFF`, bits 1-0: bank of 8K for `$0000-$1FFF`. Bus conflicts always on the original board; submapper 1 none, 2
  yes, 0 not told.
- **M3.2** Boards of Bandai to 128K: bits 3-0 (Family Trainer: Jogging Race).
- **M3.3** Security diodes on Japanese boards of 1986 and 1987 hang on two more latch bits (the wiki: 3-2; **[E]** 5-4,
  wired to PPU A12 and A10). Games write the value that fits. Nothing to see on the screen if it does.
- **M3.4** PRG-RAM of 2K, repeated at `$6000-$7FFF`, only in Hayauchi Super Igo (Namco).
- **M3.7** Submapper 3, Family Trainer: Aerobics Studio, speech chip M50805: write `$6000-$7FFF`; bits 2-0 = message,
  bit 6: its falling edge starts it. Further ROMs in the file: 312 + 960 + 16 = 1288 bytes.

## M4: MMC3, boards TxROM [MMC3]
- **M4.1** PRG-ROM to 512K in banks of 8K. CHR to 256K in two banks of 2K and four of 1K. PRG-RAM 8K, not on all boards.
  Interrupt counter for lines. No bus conflicts.
- **M4.2** Registers: A15-A13 and A0 count, so each pair is repeated every 2 bytes over 8K.

| Write | Register |
|---|---|
| `$8000-$9FFF` even | select: bits 2-0 register R0-R7; bit 6 PRG mode; bit 7 CHR mode; bit 5 only MMC6 |
| `$8000-$9FFF` odd | value for the selected register |
| `$A000-$BFFF` even | bit 0 mirroring: 0 VM, 1 HM. No effect on 4S boards |
| `$A000-$BFFF` odd | PRG-RAM: bit 7 = 1 on, 0 off (open bus, no writing); bit 6 = 1 writing forbidden |
| `$C000-$DFFF` even | interrupt: latch, 8 bits |
| `$C000-$DFFF` odd | interrupt: reload at the next step, any value |
| `$E000-$FFFF` even | interrupt: off, and a pending one is withdrawn, any value |
| `$E000-$FFFF` odd | interrupt: on, any value |
- **M4.3** PRG. R6 and R7 have 6 bits (bits 7-6 ignored; some hacks use all 8).

| | `$8000` | `$A000` | `$C000` | `$E000` |
|---|---|---|---|---|
| bit 6 = 0 | R6 | R7 | last but one | last |
| bit 6 = 1 | last but one | R7 | R6 | last |
- **M4.4** CHR. R0 and R1 count in 1K too, but their bit 0 is ignored.

| | `$0000` | `$0400` | `$0800` | `$0C00` | `$1000` | `$1400` | `$1800` | `$1C00` |
|---|---|---|---|---|---|---|---|---|
| bit 7 = 0 | R0 | R0+1 | R1 | R1+1 | R2 | R3 | R4 | R5 |
| bit 7 = 1 | R2 | R3 | R4 | R5 | R0 | R0+1 | R1 | R1+1 |
- **M4.5** A write to `$8000` changes the two modes at once; R0-R7 keep their values.
- **M4.6** Power on: R6, R7 and the select register are undefined, so only `$E000-$FFFF` is sure. **[E]** the first 8K
  of CHR is at `$0000`.

### The interrupt
- **M4.7** The counter is stepped by a **rising edge of PPU A12, if A12 was low before it for at least three falling
  edges of M2**. Edges after a shorter time low are not seen. It does not matter why A12 moves: fetches for the picture,
  a write to `$2006`, or `$2007` adding to the address, also in the vertical blank and with the picture off.
- **M4.8** What that is in dots [calc]: A12 has to be low for more than two clocks, that is more than 6 dots on NTSC and
  Dendy and 6.4 on PAL; 9 dots (PAL 9.6) are always enough; in between it depends on how dots and clocks lie to each
  other. Name table fetches have A12 = 0. Between two fetches from `$1000` it is low for the 4 dots of two name table
  fetches: never enough. With the background at `$1000` the end of a line is no exception: dots 337-340 are low, but in
  dot 0 the chip already shows the next pattern address, then 1-4 are low again: 4 and 4, not 8 (`ppu.md` 7.3, 7.9).
- **M4.9** Steps in a line in which background or sprites are on:

| Background | Sprites 8x8 | Step |
|---|---|---|
| `$0000` | `$1000` | one each line at dot 260, the first sprite pattern |
| `$1000` | `$0000` | one each line at dot 324 of the line **before**, the first pattern fetched for the next line |
| `$0000` | `$0000` | none: A12 is always low [calc] |
| `$1000` | `$1000` | none in the picture: A12 is never low for long [calc]; **[E]** two in each picture on one chip |

This is for the lines 0-239 and the line before them: 241 steps in a picture in the first case. `ppu.md` 7.9 has the
same fetches at 261 and 325, one dot later: its O8.
- **M4.10** Second case: the line before the picture steps the counter twice in every other picture, so the interrupt
  moves by one line from picture to picture (Wario's Woods).
- **M4.11** Sprites 8x16: the table of each sprite is bit 0 of its tile number, and for each of the 8 places that stays
  empty the chip reads tile `$FF`, at `$1FE0-$1FFF`. A12 has to be followed fetch by fetch: a sprite from `$0000` makes
  it low for 12 dots before the next one from `$1000` [calc], so there can be up to four steps in one line, and a line
  with fewer than 8 sprites has one even if all tiles are in `$0000`.
- **M4.12** What a step does, in this order:
  1. counter = 0 or reload wanted: counter = latch. Otherwise counter = counter - 1. The wish is cleared.
  2. counter = 0 now: interrupt if it is on. The two behaviours in M4.13.
- **M4.13** **Counter at 0: two kinds of chip.** "Changed to 0" means: it was not 0 before the step, or the step was a
  reload wanted by `$C001`.

| | Chips | Interrupt in step 2 | With latch = 0 |
|---|---|---|---|
| new | Sharp MMC3B, MMC3C; submapper 0 | whenever the counter is 0 after the step | one in every line |
| old | Sharp MMC3A, all of NEC, MMC6; submappers 4 and 1 | only if it **changed to 0** | a single one after `$C001`, then none |
- **M4.14** So with latch N the interrupt comes with step N + 1 after a write to `$C001`, and then every N + 1 steps.
  The smallest N that goes on by itself: 0 for the new kind, 1 for the old.
- **M4.15** The latch is read only in a step that reloads. A new value written to `$C000` counts from the next reload
  on; the running count is not changed. Mega Man 6 writes it after the interrupt, before the next step. **[E]** confirms
  with a test: latch 2; three steps to the interrupt; two more steps; then 3 to `$C000`, `$C001`, 4 to `$C000`: five
  steps.
- **M4.16** `$E000` stops interrupts and withdraws one that is pending; the counter goes on. `$E001` lets them come; it
  does not touch the counter and brings back nothing that happened while they were off. The counter cannot be stopped or
  read.
- **M4.17** `$C001` in detail: measured chips do not set the counter to 0 but set upper bits in it, so that it cannot be
  0 in the next step by itself: Sharp A-C: OR `$80`; NEC A: OR `$F0`; NEC B-C: OR `$FF`. And they set the wish to
  reload; it cannot be set again before the next step is over. If a wish gets lost that way the counter goes on from
  above 127 and the interrupt is late or missing. As long as no wish is lost the result is the same as with "counter =
  0, reload" [calc], and it explains the old kind in M4.13: the change is from a large number to 0 [calc]. When exactly
  one is lost: O3.
- **M4.18** /IRQ goes low in the moment of the step [calc]: the dots of M4.9. For the delay until the processor looks:
  `cpu.md`. Measured to the dot by the test `mmc3_test_2` 4: right, if A12 rises in the dots of `ppu.md` 7.9 and the
  processor looks at /IRQ behind the first dot of its clock, as it does for the NMI (`ppu.md` 6.2).
- **M4.19** Older text of Kevin Horton in **[E]**: the counter never counts while bits 3 and 4 of `$2000` are both 0,
  not even by `$2006`; the steps come from A13 and from 42 edges in each line; there is a pause in the vertical blank.
  The wiki counts: every filtered edge of A12 is a step. In a running picture the first claim is true all the same:
  M4.9.

### Boards and relatives
- **M4.20** Submappers: 0 Sharp; 1 MMC6; 2 MMC3C with fixed mirroring; 3 MC-ACC; 4 NEC; 5 T9552 (scrambled bits, not
  described).
- **M4.21** MC-ACC (Acclaim, 13 games: Alien 3, Roger Clemens' MVP Baseball, The Simpsons: Bart vs. the World ...):
  steps on the **falling** edge of A12, through a divider by 8 instead of the filter; interrupts about 4 dots later than
  Sharp; an interrupt in every line is possible. How the divider starts: O4.
- **M4.22** AX5202P (Mindkids): like NEC, without the matter of M4.17.
- **M4.23** MMC6, board HKROM, StarTropics 1 and 2: PRG-RAM is 1K inside the chip, with battery. Select register bit 5 =
  1 turns it on. iNES files have number 4 like all others, so `$A001` cannot be followed for both chips. It lies at
  `$7000-$73FF`, repeated up to `$7FFF`; `$6000-$6FFF` is open bus; `$A001` has bit 7 read upper 512 bytes, 6 write them,
  5 read lower 512, 4 write them; writing a half needs its reading, too. If only one half may be read the other gives 0,
  if none, all is open bus. While bit 5 of the select register is 0 `$A001` stays 0. [MMC6] Interrupt: the wiki says "like Sharp" on one page and "single one at latch 0, like NEC"
  on the other; the test program `mmc3_test` 6, "MMC6-specific behavior", wants the second.
- **M4.25** 4S boards: TVROM (Rad Racer II), TR1ROM and Tengen's (Gauntlet); byte 6 bit 3. 2K more in the cartridge.
  Other boards, PRG and CHR at most **[E]**: TEROM 64K, 64K and TFROM 512K, 64K (mirroring may be fixed); TGROM 512K, 8K
  RAM; TLROM 512K, 256K; TSROM the same with 8K of PRG-RAM, TKROM with battery; TQROM 128K, 64K + 8K RAM (M119); TLSROM,
  TKSROM 512K [?], 128K (M118).
- **M4.26** By game: Low G Man reads `$6000-$7FFF` without RAM and needs open bus. Wario's Woods: M4.10. Many dumps of
  mapper 206 and of Tengen's MIMIC-1 (only `$8000`, `$8001`) have number 4 **[E]**.

## M7: AxROM [AxROM]
- **M7.1** 32K at `$8000` switched. CHR-RAM 8K. Mirroring 1A or 1B by the register. No PRG-RAM, no interrupt. Write
  `$8000-$FFFF`: bits 2-0 bank of 32K; bit 4: 0 1A, 1 1B (which is which: **[E]**; the wiki only says "page").
- **M7.2** Bit 3 as a fourth bank bit: 512K, Hot Dance 2000. NES 2.0 number 470 adds an outer bank.
- **M7.3** Bus conflicts: AMROM yes, ANROM and AN1ROM no, AOROM depends on the ROM. Submapper 1 no, 2 yes, 0 not told:
  then none. Double Dare and Wheel of Fortune break with conflicts. **[E]** gives AOROM conflicts in general; the wiki
  counts.
- **M7.4** Power on: not told; the vectors are in every bank [calc].

## M9: MMC2, board PNROM [MMC2]
- **M9.1** Only Punch-Out!!. PRG 128K: 8K at `$8000` switched, the last three banks of 8K fixed at `$A000-$FFFF`.
  CHR-ROM 128K in banks of 4K. No interrupt. 8K of PRG-RAM only in the PlayChoice version.

| Write (A15-A12 count) | Bits |
|---|---|
| `$A000-$AFFF` | 3-0: bank of 8K at `$8000` |
| `$B000-$BFFF` | 4-0: bank of 4K at `$0000` while latch 0 is `$FD` |
| `$C000-$CFFF` | 4-0: bank of 4K at `$0000` while latch 0 is `$FE` |
| `$D000-$DFFF` | 4-0: bank of 4K at `$1000` while latch 1 is `$FD` |
| `$E000-$EFFF` | 4-0: bank of 4K at `$1000` while latch 1 is `$FE` |
| `$F000-$FFFF` | 0: 0 VM, 1 HM |
- **M9.2** Two latches are set by what the picture chip reads:

| Read of | Sets | MMC4 (M10) |
|---|---|---|
| `$0FD8` | latch 0 = `$FD` | `$0FD8-$0FDF` |
| `$0FE8` | latch 0 = `$FE` | `$0FE8-$0FEF` |
| `$1FD8-$1FDF` | latch 1 = `$FD` | same |
| `$1FE8-$1FEF` | latch 1 = `$FE` | same |

These are the fetches of the **second** plane of tiles `$FD` and `$FE`; for latch 0 of the MMC2 only in the top row of
the tile. **[E]** has `$xFD0-$xFEF`, with the first plane, and is unsure about latch 0: the wiki counts.
- **M9.3** The latch changes **after** the byte was read. Both planes of the tile itself still come from the old bank;
  the next tile has the new one. The background runs two tiles ahead: the tile may lie in the 34th place, outside the
  picture.
- **M9.4** Sprites count as well, and so do reads through `$2007` [calc]. With sprites 8x16 empty places read tile
  `$FF`, and tiles `$FD` and `$FE` are halves of a sprite: the latch can change at the end of a line.
- **M9.5** Power on: not told. **[E]** latches `$FE`, first bank at `$8000`.

## M10: MMC4, boards FJROM, FKROM [MMC4]
- **M10.1** Fire Emblem, Fire Emblem Gaiden, Famicom Wars. As M9 with these differences: PRG to 256K, **16K** at `$8000`
  switched (`$A000-$AFFF` bits 3-0), last 16K fixed at `$C000`; PRG-RAM 8K at `$6000`, always there; latch 0 has ranges
  like latch 1 (table in M9.2).

## M5: MMC5, boards ExROM [MMC5; sound: S4]
- **M5.1** PRG-ROM to 1024K, CHR to 1024K, PRG-RAM to 64K (128K in theory), 1K of RAM inside (EXRAM), multiplier,
  interrupt at a line, two pulse channels and a PCM converter. No bus conflicts.

### Registers
- **M5.2** All. "Reset": value after power on or after more than 11.2 us without M2; "-": not reset or not told.

| Address | | Bits | Reset |
|---|---|---|---|
| `$5000-$5015` | w, r | sound: S4 | |
| `$5100` | w | 1-0 PRG mode | 3 |
| `$5101` | w | 1-0 CHR mode: 0 8K, 1 4K, 2 2K, 3 1K | - |
| `$5102` | w | 1-0 must be 2 for writing to PRG-RAM | 1 |
| `$5103` | w | 1-0 must be 1 for writing to PRG-RAM | 2 |
| `$5104` | w | 1-0 use of EXRAM | 3 |
| `$5105` | w | name tables, 2 bits each: 1-0 `$2000`, 3-2 `$2400`, 5-4 `$2800`, 7-6 `$2C00` | - |
| `$5106` | w | 7-0 tile of the fill mode | - |
| `$5107` | w | 1-0 palette of the fill mode | - |
| `$5113` | w | PRG-RAM bank at `$6000` | - |
| `$5114-$5116` | w | bit 7: 1 ROM, 0 RAM; 6-0 bank of 8K | - |
| `$5117` | w | 6-0 bank of 8K, always ROM | `$FF` |
| `$5120-$5127` | w | CHR banks, set A | - |
| `$5128-$512B` | w | CHR banks, set B | - |
| `$5130` | w | 1-0 upper bits of CHR banks | 0 |
| `$5200` | w | split: 7 on, 6 side (0 left, 1 right), 4-0 tile | 0 (bits 7, 6, 4-0) |
| `$5201` | w | split: vertical scroll | 0 |
| `$5202` | w | split: CHR bank of 4K | - |
| `$5203` | w | line of the interrupt | - |
| `$5204` | w | 7: interrupt on | 0 |
| `$5204` | r | 7 pending, 6 in the picture, 0 an odd order of M2 and A0 was seen (no use known) | 0 |
| `$5205`, `$5206` | w | two factors, without sign | - |
| `$5205`, `$5206` | r | product, low and high byte, ready at once | |
| `$5207`, `$5208` | | pins SL3, CL3 (only MMC5A); no game | |
| `$5209`, `$520A` | | timer (only MMC5A): M5.32 | |
| `$5800-$5BFF` | | pins; no memory. Just Breed writes 3, 1, 0; no effect known | |
| `$5C00-$5FFF` | | EXRAM | |

### PRG
- **M5.3** Which register counts where. In brackets: kind of memory.

| | mode 3 | mode 2 | mode 1 | mode 0 |
|---|---|---|---|---|
| `$6000` | `$5113` (RAM) | `$5113` | `$5113` | `$5113` |
| `$8000` | `$5114` (either) | `$5115` (either), 16K | `$5115` (either), 16K | `$5117` (ROM), 32K |
| `$A000` | `$5115` (either) | " | " | " |
| `$C000` | `$5116` (either) | `$5116` (either) | `$5117` (ROM), 16K | " |
| `$E000` | `$5117` (ROM) | `$5117` (ROM) | " | " |

Numbers are always in units of 8K. For 16K bit 0 is ignored and the processor's A13 takes its place, for 32K bits 1-0
and A14, A13; this is true for RAM too.
- **M5.4** After power on: mode 3, last bank at `$E000`. The games of Koei rely on it. Castlevania III uses mode 2, all
  others mode 3. **[E]** all ROM windows have the last bank; the wiki says it only of `$5117`.
- **M5.5** PRG-RAM. Bits 1-0 of the number: bank in a chip, bit 2: which chip.

| Cartridge | number and 7 = 0 1 2 3 | 4 5 6 7 |
|---|---|---|
| ELROM, no RAM | open bus | open bus |
| EKROM, 8K | the same 8K | open bus |
| ETROM, 2 x 8K | first chip, with battery | second chip, without |
| EWROM, 32K | 0, 1, 2, 3 | open bus |
| all in one, 64K | 0, 1, 2, 3 | 4, 5, 6, 7 |

64K in the last form works for all games but those that write through one number and read through another: Uncharted
Waters and Bandit Kings of Ancient China need their real table.
- **M5.6** Writing needs `$5102` = 2 and `$5103` = 1, at `$6000` and in the windows above `$8000`. Reading always works.

### CHR
- **M5.7** A bank number has 10 bits: the byte that is written, and above it the two bits of `$5130` **as they are at
  that moment**. A later write to `$5130` changes nothing in the stored numbers. The number counts in units of the
  present size: address = number x size + the lower PPU address bits, modulo the ROM [calc, from the table of the page].
  If the mode changes, the stored number stays and means something else.
- **M5.8** Which register for which address:

| Size | Set A | Set B |
|---|---|---|
| 1K | `$5120` ... `$5127` for `$0000`, `$0400` ... `$1C00` | `$5128-$512B` for `$x000`, `$x400`, `$x800`, `$xC00` |
| 2K | `$5121`, `$5123`, `$5125`, `$5127` for `$0000`, `$0800`, `$1000`, `$1800` | `$5129`, `$512B`: `$x000`, `$x800` |
| 4K | `$5123`, `$5127` for `$0000`, `$1000` | `$512B` for both |
| 8K | `$5127` | `$512B` |

Set B does not look at PPU A12: the same banks at `$0000` and `$1000`; only in 8K it does.
- **M5.9** Which set when:

| State | Sprites | Background | `$2007` |
|---|---|---|---|
| sprites 8x8 | A | A | A |
| sprites 8x16, picture on | A | B | the set that was written last |
| sprites 8x16, picture off (`$2001` bits 3, 4 = 0) | - | - | O15 |

The chip sees writes to `$2000` (bit 5) and `$2001` (bits 4, 3) on the bus and keeps them; only the exact address
`$2001` counts. **[E]** says the background always uses B; the wiki limits it to 8x16.
- **M5.10** Sprites and background are told apart by counting fetches since the start of the line was seen (M5.20). In
  reads of 2 dots each [calc]: 1-128 background (dots 1-256), 129-160 sprites (257-320), 161-168 the first two tiles of
  the next line (321-336), 169-170 two name table reads (337-340).
- **M5.11** Commercial games use 1K, only Metal Slader Glory 4K; it is also the only one with more than 256K of CHR.

### Name tables and EXRAM
- **M5.12** `$5105`: 0 CIRAM first half, 1 second half, 2 EXRAM, 3 fill mode. VM = `$44`, HM = `$50`, 1A `$00`, 1B
  `$55`.
- **M5.13** Fill mode: each name table read gives `$5106`, each attribute read the two bits of `$5107` four times. CHR
  banks work as always.
- **M5.14** `$5104`, use of EXRAM. "In the picture" is the flag in `$5204` bit 6.

| Mode | Processor, in the picture | Processor, outside | As name table | Extended attributes |
|---|---|---|---|---|
| 0 | write | a write is lost or destroys a byte [?]; reads open bus | yes | no |
| 1 | write | the same | yes | yes |
| 2 | read and write | read and write | reads as 0 | no |
| 3 | read | read | reads as 0 | no |

Through `$2006`/`$2007` EXRAM can be read and written outside the picture in modes 0 and 1 if `$5105` maps it. **[E]**
guesses the opposite (access in modes 0 and 1 only in the vertical blank): the wiki counts.
- **M5.15** **Extended attributes** (mode 1), only for the background. The byte of EXRAM at the same offset (0 to
  `$3BF`) as the tile in the name table says: bits 7-6 palette of this one tile, bits 5-0 bank of 4K; bits 7-6 of the
  bank are `$5130` bits 1-0 as they are now. Pattern address = bank x 4096 + tile x 16 + row, without regard to `$2000`
  bit 4 [calc]. `$5101` and `$5120-$512B` do not count for the background. The attribute read gives the palette, also
  where the table is the fill mode (`$5107` is overridden).

### Split
- **M5.16** `$5200` needs EXRAM mode 0 or 1. In each line the chip counts the 34 background tiles that are fetched, the
  first being the one at dots 321-328 of the line before [calc]. Left: tiles 0 to T-1 are from the split, right: tiles
  from T on. The border is at a tile, so fine horizontal scrolling moves it by up to 7 dots. Games: Uchuu Keibitai SDF
  in the introduction, Bandit Kings at the end.
- **M5.17** In the split the name table is EXRAM, tiles and attributes [mem; the page says it only by the condition on
  the mode], without horizontal scrolling. The line comes from a counter of its own that is loaded from `$5201` in each
  vertical blank. 0-239 are good; from 240 on the attribute bytes are shown as tiles for some lines; at the end it goes
  on at the top.
- **M5.18** Patterns in the split: bank of 4K from `$5202`, all 8 bits, without `$5130` and without the CHR mode. In the
  wiring that Nintendo used ("CL") bits 2-0 of `$5201` must be the same as the fine vertical scroll of the picture, or
  rows are mixed up.

### Lines and the interrupt
- **M5.20** Start of a line: the picture chip reads the same name table address three times in a row, which happens at
  dots 337-340 and 1-2. The **next read**, whatever address, is the start: the attribute read at **dot 4** of the line.
- **M5.21** At that moment: if "in the picture" was 0 it becomes 1, the line counter becomes 0, and a pending interrupt
  is withdrawn. Otherwise the counter goes up by 1 and is compared with `$5203`; if equal, pending becomes 1.
- **M5.22** So `$5203` = n gives the interrupt at dot 4 of line n, n from 1 to 239 [calc]. 0 never fits. Values above
  239 never come.
- **M5.23** /IRQ is low while pending = 1 and `$5204` bit 7 = 1. Pending is set also while it is off; turning it on
  later brings the interrupt at once. Turning it off lets /IRQ rise, pending stays.
- **M5.24** A read of `$5204` withdraws pending (after giving it). "In the picture" and the counter stay.
- **M5.25** "In the picture" goes to 0: after three clocks (rising edges of M2) without a read of the picture chip,
  which is at the start of line 240, or when the picture is switched off; when the processor reads `$FFFA` or `$FFFB`
  (the NMI vector); and, says the page, at line 241. Then pending is withdrawn and the counter begins anew [calc: with
  the next line that is seen]. Believed but not tested: a write to `$4014`, and a change of `$2001` from off to on.
- **M5.26** A larger line can be written to `$5203` in the handler: another interrupt in the same picture.
- **M5.27** The chip also watches `$2002` (a value with bit 7 set, read by the processor, resets the line counter), the
  second write to `$2005` (3 low bits are taken, meaning not understood) and, MMC5A, `$2006` (unknown).
- **M5.28** **[E]** calls the counter "like the MMC3, going down". Wrong: it goes up from 0, and `$5203` is a line.

### The rest
- **M5.29** When the special functions are off: sprites 8x16 with two sets, extended attributes and split need `$2001`
  bit 3 or 4, and pin 92 of the chip high. The fill mode and `$5105` always work.
- **M5.30** Reset (M2 standing still): registers with a reset value in M5.2 get it; the interrupt goes off. `$5203`,
  pending and the line counter stay.
- **M5.32** MMC5A timer: 16 bits, `$5209` low, `$520A` high. A write to `$5209` starts it if the 16 bits are not 0.
  Minus 1 in each clock; from 1 to 0 comes an interrupt and it stands still. Reading `$5209`: bit 7 = came; reading
  withdraws it. No commercial game uses it.
- **M5.34** Games: Castlevania III, Just Breed, Uchuu Keibitai SDF, Laser Invasion, Metal Slader Glory, Shin 4 Nin Uchi
  Mahjong and Koei's (Nobunaga's Ambition II, Bandit Kings, L'Empereur, Gemfire, Uncharted Waters, Romance of the Three
  Kingdoms II ...). Most of them use extended attributes; not Castlevania III. **[E]**

## M64: RAMBO-1 of Tengen, board 800032 [RAMBO-1]
- **M64.1** An MMC3 with more: PRG to 256K, CHR to 256K, no PRG-RAM, no bus conflicts. Registers at the same addresses
  as M4.2. Klax, Skull & Crossbones, Shinobi, Rolling Thunder.

| Write | Register |
|---|---|
| `$8000` even | bits 3-0 register R0-R15; bit 5 K: CHR all in 1K; bit 6 PRG mode; bit 7 CHR mode |
| `$8001` odd | value, 8 bits |
| `$A000` even | bit 0: 0 VM, 1 HM |
| `$A001` odd | nothing |
| `$C000` even | interrupt: latch, 8 bits |
| `$C001` odd | interrupt: bit 0 source: 0 PPU A12, 1 clock / 4; and reload at the next step |
| `$E000` even | interrupt: off and withdrawn |
| `$E001` odd | interrupt: on; does not withdraw |
- **M64.2** PRG. **The sources disagree for mode 1:**

| | `$8000` | `$A000` | `$C000` | `$E000` |
|---|---|---|---|---|
| bit 6 = 0 | R6 | R7 | R15 | last |
| bit 6 = 1, the wiki (counts) | R15 | R7 | R6 | last |
| bit 6 = 1, **[E]** | R15 | R6 | R7 | last |

Which is right: O5.
- **M64.3** CHR, with bit 7 = 0; with bit 7 = 1 the halves `$0000-$0FFF` and `$1000-$1FFF` change places.

| | `$0000` | `$0400` | `$0800` | `$0C00` | `$1000` | `$1400` | `$1800` | `$1C00` |
|---|---|---|---|---|---|---|---|---|
| K = 0 | R0 even | R0 odd | R1 even | R1 odd | R2 | R3 | R4 | R5 |
| K = 1 | R0 | R8 | R1 | R9 | R2 | R3 | R4 | R5 |
- **M64.4** Power on: R6, R7, R15 and the select register undefined.
- **M64.5** Interrupt with A12: the filtered edge of M4.7 steps the counter, but /IRQ falls later than on the MMC3:
  after M2 has fallen twice more.
- **M64.6** Interrupt with the clock: one step in every 4 clocks. A write to `$C001` begins the 4 anew, so the first
  step comes 4 clocks later. /IRQ falls one clock later than one would count.
- **M64.7** A step:
  1. `$C001` was written since the last step: counter = latch, and if that is not 0, bit 0 is set as well.
  2. Else, counter = 0: counter = latch.
  3. Else counter - 1.
  4. Counter = 0 now and interrupts on: /IRQ. In one place the page says "4 clocks later", in another the delays of
     M64.5 and M64.6: O5.

Why bit 0 is set is not understood; Klax needs it.
- **M64.8** **[E]**: latch N gives an interrupt after N + 1 steps; after a write to `$C001` after N + 2, also with N = 0
  (2 steps) and 255 (257); N = 0 without `$C001` gives none. With M64.7 the first is right, the second only for even N
  other than 0. The wiki counts. O5.
- **M64.9** 158: the same chip, Alien Syndrome. Name tables as in M118.2: bit 7 of the CHR number at the same place
  below `$1000` goes to CIRAM A10; `$A000` does nothing.

## M66: GNROM, MHROM [GxROM]
- **M66.1** PRG in 32K, CHR-ROM in 8K. Mirroring fixed (header). No RAM, no interrupt. Bus conflicts. Write
  `$8000-$FFFF`: bits 5-4 the 32K for `$8000-$FFFF`, bits 1-0 the 8K of CHR; the others nothing.
- **M66.2** GNROM has 128K + 32K, MHROM 64K (bit 5 nothing) + 16K or 32K. Larger: to 512K and 128K with bits 7-4 and
  3-0.
- **M66.3** Same idea at other addresses or with other bits: 11, 46, 70, 86, 140, 152, 240; 271 (one PRG bit switches
  mirroring).

## M11: Color Dreams [Color Dreams]
- **M11.1** PRG in 32K, CHR-ROM in 8K. Mirroring fixed (header). Write `$8000-$FFFF`: bits 7-4 the 8K of CHR (to 128K),
  bits 1-0 the 32K of PRG (to 128K), bits 3-2 a trick against the lockout chip. Bus conflicts on all games that were
  sold; prototypes (Free Fall) have none and break with them. Submapper 1 none, 2 yes, 0: better none.
- **M11.2** **[E]** takes bits 3-0 as the PRG bank. The wiki counts: with 128K it makes no difference (2.6).

## M69: Sunsoft FME-7, 5A, 5B [Sunsoft FME-7; sound: S3]
- **M69.1** PRG to 512K (5A, 5B: 256K), CHR to 256K, PRG-RAM to 512K, no bus conflicts. Batman: Return of the Joker,
  Gimmick!, Hebereke, Gremlins 2 (Japan), Barcode World.

| Command: write `$8000`, bits 3-0 | Value: write `$A000`; this carries it out. Each register is 8K wide |
|---|---|
| 0-7 | 1K of CHR for `$0000`, `$0400` ... `$1C00`, 8 bits |
| 8 | `$6000-$7FFF`: bit 7 RAM on; bit 6: 1 RAM, 0 ROM; bits 5-0 bank of 8K |
| 9, `$A`, `$B` | bits 5-0: 8K of PRG for `$8000`, `$A000`, `$C000` |
| `$C` | bits 1-0: 0 VM, 1 HM, 2 1A, 3 1B |
| `$D` | interrupt: bit 0 on; bit 7 counter runs. **Every write withdraws a pending interrupt** |
| `$E`, `$F` | counter, low and high byte, directly; there is no latch |
- **M69.2** `$E000-$FFFF`: last 8K. Bit 5 of PRG numbers only on the FME-7.
- **M69.3** Command 8: bits 7-6 = `01` (RAM chosen and off): open bus. On boards with RAM of 2K, 32K or 512K bit 7 does
  nothing. The bank number also goes to the RAM, which would give 256K (elsewhere on the page: 512K); no game has that.
- **M69.4** Interrupt: 16 bits, minus 1 in each clock while bit 7 is set. When it goes from `$0000` to `$FFFF` the
  interrupt is pending, and /IRQ is low if bit 0 is set, until the next write to `$D`. Counter N: N + 1 clocks [calc].
  It goes on counting from `$FFFF`.
- **M69.5** The counter also runs while bit 0 = 0; whether an overflow is remembered then is not told: O6.

# The rest, by number
## M6, M8, M12, M17: games changed for copiers of Front Far East [E]
- **M6.1** Converted copies with a loader, often with a trainer at `$7000`. Common registers:

| Write | |
|---|---|
| `$42FC-$42FF` | A0: 0 one screen (bit 4 chooses 1A or 1B [?]), 1 two screens (bit 4: 0 VM, 1 HM [?]). Bits 7-5 mode |
| `$4501` | interrupt off and withdrawn |
| `$4502`, `$4503` | counter low; high, and start. Plus 1 in each clock, interrupt on overflow |

| Number | `$8000-$FFFF` |
|---|---|
| 6 | bits 5-2: 16K at `$8000`; bits 1-0: 8K of CHR-RAM (32K); `$C000`: **bank 7** |
| 6, other form | bits 3-0: 16K at `$8000`, bits 5-4: 8K of CHR. One in ten files |
| 8 | as M66: bits 5-4 32K, bits 1-0 8K of CHR |
| 12 | not known. Newer lists use number 12 for other boards [mem] |
| 17 | `$4504-$4507`: 8K of PRG for `$8000` ... `$E000` (at first 0, 1, last two); `$4510-$4517`: 1K of CHR |

## M13: CPROM [CPROM]
- **M13.1** Videomation. PRG 32K fixed. CHR-RAM 16K: first 4K fixed at `$0000`; `$8000-$FFFF` bits 1-0: 4K at `$1000`.
  Mirroring fixed; the page says "vertical": take the header. Bus conflicts. No interrupt.

## M15: 100-in-1 Contra [E]
- **M15.1** Write `$8000-$FFFF`, address and value count. CHR-RAM 8K. Value: bits 5-0 X (16K), bit 6: 0 VM, 1 HM, bit 7
  Y. A1-A0 = 0: X at `$8000`, X or 1 at `$C000`; 1: X, and the last of its 128K, X or 7 [mem; E: "last"]; 2: the 8K bank
  2X + Y in all four windows; 3: X at both.
- **M15.2** Power on: first 32K.

## M16, M153, M157, M159: Bandai FCG-1, FCG-2, LZ93D50 [INES Mapper 016, 153, 157, 159]
- **M16.1** 16K at `$8000` switched, last fixed. CHR in 8 x 1K. The low 4 bits of the address choose the register.

| +0-7 | +8 | +9 | +A | +B, +C | +D |
|---|---|---|---|---|---|
| 1K of CHR | 3-0: 16K at `$8000` | 1-0: 0 VM, 1 HM, 2 1A, 3 1B | interrupt: bit 0 runs | counter low, high | EEPROM |
- **M16.2** The two kinds.

| | FCG-1, FCG-2 (submapper 4) | LZ93D50 (submapper 5) |
|---|---|---|
| Registers at | `$6000-$7FFF` | `$8000-$FFFF` |
| +B, +C | go into the counter itself | go into a latch |
| +A | starts or stops; withdraws the interrupt | the same, and copies the latch to the counter |
| +D | nothing | bit 7 direction (1 read), 6 data, 5 clock of the EEPROM |
| Read `$6000-$7FFF` | open bus | bit 4: data of the EEPROM, the rest open bus |
| EEPROM | none | none or 24C02, 256 bytes |

Submapper 0: not told; each kind is then expected at its own addresses. **[E]** also writes at `$7FF0-$7FFD`.
- **M16.3** Counter: 16 bits, minus 1 in each clock while it runs; interrupt when it is 0. Started at 0, the FCG-1/2
  interrupts at once. What happens after 0: O6.
- **M16.4** Dragon Ball: Daimaou Fukkatsu (FCG-1), Akuma-kun (FCG-2); Dragon Ball Z II (24C02); Crayon Shin-chan
  (LZ93D50 without).
- **M16.5** 153 (Famicom Jump II): LZ93D50, 8K of PRG-RAM with battery at `$6000` in place of the EEPROM, CHR-RAM 8K.
  PRG is 512K, bit 0 of registers +0 to +3 chooses the 256K, for the fixed bank too; +D bit 5 turns the RAM on.
- **M16.6** 157 (Datach): CHR-RAM 8K, 256 bytes of EEPROM in the base unit, a second EEPROM of 128 bytes in some games,
  and a reader for bar codes: read `$6000` bit 3: 0 black, 1 white **[E]**. The clock of the second EEPROM is bit 3
  of registers +0 to +3. A card: white border, 95 bars of equal width for 12 or 13 digits, white border, each about
  300 to 4600 clocks **[E]**.
- **M16.7** 159: EEPROM of 128 bytes (24C01), otherwise submapper 5.
- **M16.8** How the 24C02 talks [mem]: data change while the clock is low; data falling while the clock is high = start,
  rising = stop. After start: 8 bits, highest first: `1010`, three address bits, bit 0 (1 read); the EEPROM answers with
  a 0 in the ninth clock. Writing: address byte, then data bytes, each answered; the address goes round in pages of 8.
  Reading: bytes follow as long as the reader answers with 0. The 24C01 of number 159 is an older kind: after start come
  7 address bits and the direction, without `1010`. O13.

## M18: Jaleco SS 88006 [INES Mapper 018]
- **M18.1** PRG to 512K, CHR to 256K, PRG-RAM 8K on some. A14-A12, A1, A0 and D3-D0 are connected, so each 8-bit number
  is two writes.

| Address | |
|---|---|
| `$8000` / `$8001` | 8K at `$8000`, bits 3-0 / bits 5-4 |
| `$8002` / `$8003` | 8K at `$A000` |
| `$9000` / `$9001` | 8K at `$C000`; `$E000` last |
| `$9002` | bit 0: RAM on; bit 1: 1 writing allowed |
| `$A000` / `$A001`, `$A002` / `$A003` ... `$D003` | 1K of CHR for `$0000`, `$0400` ... `$1C00`, bits 3-0 / 7-4 |
| `$E000-$E003` | interrupt: latch, bits 3-0, 7-4, 11-8, 15-12 |
| `$F000` | counter = latch; withdraws |
| `$F001` | bit 0 runs; bits 3-1 width: 000 16 bits, 001 12, 01x 8, 1xx 4. Withdraws |
| `$F002` | 0 HM, 1 VM, 2 1A, 3 1B (see M18.3) |
| `$F003` | speech chip uPD7755/7756: number in bits 7-2, bits 1-0 start and reset [?] |
- **M18.2** Counter: minus 1 in each clock; interrupt when the chosen lower bits go below 0. The bits above the width
  stand still. Writing `$F001` does not change the counter.
- **M18.3** Mirroring: **[E]** and the older notes on the page say 0 = horizontal; the register text of the page labels
  the wires slightly differently. 3: **[E]** says 1A for 2 and 3. O7.
- **M18.4** **[E]** calls `$9002` bit 0 "0 = on". The wiki counts.
- **M18.5** The speech chip has its samples inside; they are not in the file.

## M19: Namco 129, 163 [INES Mapper 019; sound: S2]
- **M19.1** PRG to 512K, CHR to 256K, PRG-RAM 8K on some, 128 bytes of RAM in the chip (sound, or saves with a battery).
  Registers each 2K wide.

| Address | |
|---|---|
| `$4800` w, r | chip RAM at the address in `$F800` |
| `$5000` w, r | counter, low 8 bits |
| `$5800` w, r | counter, bits 6-0 upper bits; bit 7: 1 runs and interrupts (read: another thing, 0 on real boards) |
| `$8000`, `$8800` ... `$B800` | 1K of CHR for `$0000`, `$0400` ... `$1C00` |
| `$C000`, `$C800`, `$D000`, `$D800` | 1K for `$2000`, `$2400`, `$2800`, `$2C00` |
| `$E000` | bits 5-0: 8K at `$8000`; bit 6: 1 sound off |
| `$E800` | bits 5-0: 8K at `$A000`; bits 6, 7: M19.2 |
| `$F000` | bits 5-0: 8K at `$C000`; bits 7-6 an output pin. `$E000`: last |
| `$F800` | bit 7 address goes on by itself, bits 6-0 address of the chip RAM; also write protection: M19.5 |
- **M19.2** Values `$E0-$FF` in the CHR registers: CIRAM, bit 0 chooses the half, if `$E800` bit 6 = 0 (for
  `$0000-$0FFF`) or bit 7 = 0 (for `$1000-$1FFF`); otherwise normal banks `$E0-$FF`. In the four name table registers
  `$E0-$FF` always means CIRAM. Lower values are CHR, for name tables too.
- **M19.3** Boards with CHR-RAM besides CHR-ROM have it at `$E0-$FF` in place of CIRAM, to 32K.
- **M19.4** Counter: 15 bits, **plus** 1 in each clock while bit 7 is set. At `$7FFF` it interrupts and stands still.
  Writes to `$5000` and `$5800` withdraw, reads do not (Namco Classic II needs that). Value N: `$7FFF` - N clocks
  [calc].
- **M19.5** Writing to PRG-RAM: bits 7-4 of `$F800` must be `0100`; bits 3-0 = 1 each protect 2K from `$6000` up. So
  `$40` opens all, `$4F` and everything outside `$40-$4E` closes all.
- **M19.6** The RAM in the chip is undefined at power on if there is no battery; the sound can give a short noise.
- **M19.7** Submappers say how loud the sound is: S2.11.
- **M19.8** Headers: M19 games with battery and without PRG-RAM save in the chip: battery bit set, both RAM sizes 0.
  With PRG-RAM and battery: 8K with battery.
- **M19.9** Many files with number 19 are really 210 (M210), the other way round too.
- **M19.10** Namco 129 differs only in the sound: S2.9. Only Star Wars.
- **M19.12** Who has what. Nothing: Dragon Ninja, Namco Classic, Star Wars. Only sound: Erika to Satoru no Yume Bouken,
  Final Lap, Mappy Kids, Namco Classic II, Rolling Thunder, Youkai Douchuuki. Only battery (saves in the chip): Battle
  Fleet, Dokuganryuu Masamune, Famista '90, Hydlide 3, Kaijuu Monogatari, Mindseeker. Battery and PRG-RAM: Juvei Quest.
  All three: Megami Tensei II, King of Kings, Sangokushi, Sangokushi II.

## VRC: the chips of Konami
- **V.1** The interrupt of VRC4, VRC6, VRC7 [VRC IRQ]: a latch of 8 bits, a counter of 8 bits that goes up, a divider.
  Three registers. **Latch**: the value for the counter. **Control**: bit 0 A, bit 1 E runs, bit 2 M: 1 counts clocks, 0
  counts lines. Every write to it withdraws and sets the divider back; with E = 1 the counter becomes the latch, with E
  = 0 it stays. **Acknowledge**, any value: withdraws, and E = A; counter and divider stay.
- **V.2** A step: counter = `$FF`: counter = latch, interrupt. Otherwise plus 1. So 256 - latch steps from one to the
  next [calc].
- **V.3** M = 1: a step in each clock. M = 0: a step after 114, 114, 113 clocks, over and over; the first 114 clocks
  after the control write. That is 341 dots / 3, one line of NTSC, without looking at the picture chip. So the place in
  the line is where the control register was written, and it goes on in the vertical blank. E = 0: nothing moves.
- **V.4** The same numbers on PAL, where a line has 106 9/16 clocks (the page writes 106 5/16; 341 / 3.2 = 106.56
  [calc]).
- **V.5** **[E]** has 113.75 clocks for each line, and "bit 0 = on, bit 1 = not one time only". The wiki counts.
- **V.6** **[E]** calls mirroring value 2 "BLK1" and 3 "BLK0" for VRC2, 4, 6, 7. The wiki has 2 = 1A, 3 = 1B and counts.

## M21, M22, M23, M25: VRC2, VRC4 [VRC2 and VRC4]
- **M21.1** Each register is chosen by A15-A12 and two more lines, which differ from board to board. Below `$x000-$x003`
  means the two lines as bits 1, 0 (chip pins A1, A0).

| Chip | pin A0 is | pin A1 is | 0, 1, 2, 3 at | Number, submapper |
|---|---|---|---|---|
| VRC2a | A1 | A0 | `$x000 $x002 $x001 $x003` | 22 |
| VRC2b | A0 | A1 | `$x000 $x001 $x002 $x003` | 23, 3 |
| VRC2c | A1 | A0 | `$x000 $x002 $x001 $x003` | 25, 3 |
| VRC4a | A1 | A2 | `$x000 $x002 $x004 $x006` | 21, 1 |
| VRC4b | A1 | A0 | `$x000 $x002 $x001 $x003` | 25, 1 |
| VRC4c | A6 | A7 | `$x000 $x040 $x080 $x0C0` | 21, 2 |
| VRC4d | A3 | A2 | `$x000 $x008 $x004 $x00C` | 25, 2 |
| VRC4e | A2 | A3 | `$x000 $x004 $x008 $x00C` | 23, 2 |
| VRC4f | A0 | A1 | `$x000 $x001 $x002 $x003` | 23, 1 (no board known) |
- **M21.2** Submapper 0: the two kinds of one number use different lines, and the unused ones are 0 in the games. So
  both pairs joined with OR serve both **[E]**.
- **M21.3** The registers.

| Address | VRC4 | VRC2 |
|---|---|---|
| `$8000-$8003` | bits 4-0: 8K at `$8000` (or `$C000`) | bits 4-0: 8K at `$8000` |
| `$9000`, `$9001` | bits 1-0: 0 VM, 1 HM, 2 1A, 3 1B | `$9000-$9003` bit 0: 0 VM, 1 HM |
| `$9002` | bit 0 PRG-RAM on; bit 1 PRG mode | (as `$9000`) |
| `$9003` | an output, not used | (as `$9000`) |
| `$A000-$A003` | bits 4-0: 8K at `$A000` | the same |
| `$B000` / `$B001` | CHR for `$0000`: bits 3-0 / bits 8-4 | bits 3-0 / bits 7-4 |
| `$B002` / `$B003` ... `$E002` / `$E003` | `$0400`, `$0800` ... `$1C00` | the same |
| `$F000`, `$F001` | interrupt: latch bits 3-0, 7-4 | - |
| `$F002`, `$F003` | interrupt: control, acknowledge (V.1) | - |
- **M21.4** PRG: mode 0: `$8000` switched, `$C000` last but one; mode 1: exchanged. `$E000` last. VRC2 is always mode 0.
- **M21.5** VRC2a: the CHR number is shifted right by 1; its lowest bit is lost. CHR to 256K on VRC2, 512K on VRC4.
- **M21.6** VRC2 must not switch to one screen: Wai Wai World writes `$FF` to `$9000`, and only bit 0 counts.
- **M21.7** VRC2 at `$6000-$6FFF`: one bit of memory. Reads give open bus in bits 7-1 and that bit in bit 0. Contra
  (Japan) and Ganbare Goemon 2 test it. On 351618 and 351948 the wire is grounded [?].
- **M21.8** PRG-RAM of the VRC4: 2K, seen twice in `$6000-$6FFF`; 8K in Ganbare Goemon Gaiden 2. Of the VRC2 boards only
  351948 has RAM.
- **M21.9** Goal! and Moe Pro! withdraw interrupts by writing 0 to control, not by acknowledge **[E]**; by V.1 that
  works.
- **M21.10** Games: Wai Wai World 2 (VRC4a), Ganbare Goemon Gaiden 2 (VRC4c), TwinBee 3 (VRC2a), Contra, Getsufuu Maden,
  Wai Wai World (VRC2b), Parodius da!, Crisis Force (VRC4e), Gradius II, Bio Miracle (VRC4b), Turtles 1 and 2 of Japan
  (VRC4d). Ganbare Goemon Gaiden: the wiki VRC2c, E VRC4b.

## M24, M26: VRC6 [VRC6; sound: S1]
- **M24.1** PRG to 256K, CHR to 256K, PRG-RAM 8K. Register = address and `$F003`. **26 (VRC6b: Madara, Esper Dream 2)
  has A0 and A1 exchanged**; the table is for 24 (VRC6a: Akumajou Densetsu).

| Address | |
|---|---|
| `$8000-$8003` | bits 3-0: 16K at `$8000` |
| `$9000-$B002` | sound |
| `$B003` | bit 7 PRG-RAM on; bit 5 A10 rule; bit 4: 1 name tables from CHR-ROM; bits 3-2, 1-0 modes |
| `$C000-$C003` | bits 4-0: 8K at `$C000`; `$E000` last |
| `$D000-$D003`, `$E000-$E003` | CHR registers R0-R3, R4-R7 |
| `$F000`, `$F001`, `$F002` | interrupt: latch, control, acknowledge (V.1) |
- **M24.2** All games keep bit 5 = 1, bit 4 = 0 and bits 1-0 = 0: 8 x 1K of CHR, R0-R7 in order, and bits 3-2: 0 VM, 1
  HM, 2 1A, 3 1B. Values seen: `$20 $24 $28 $2C $A0 $A4 $A8 $AC`.
- **M24.3** All CHR modes (bit 5 = 1: in windows of 2K the register's bit 0 is ignored and PPU A10 takes its place):

| bits 1-0 | `$0000` | `$0400` | `$0800` | `$0C00` | `$1000` | `$1400` | `$1800` | `$1C00` |
|---|---|---|---|---|---|---|---|---|
| 0 | R0 | R1 | R2 | R3 | R4 | R5 | R6 | R7 |
| 1 | R0 | R0 | R1 | R1 | R2 | R2 | R3 | R3 |
| 2, 3 | R0 | R1 | R2 | R3 | R4 | R4 | R5 | R5 |
- **M24.4** Name tables, by the low 4 bits of `$B003`, bit 5 = 1. e: bit 0 of the number taken as 0, o: as 1. With bit 4
  = 0 that bit is CIRAM A10; with 1 the number is a 1K bank of CHR-ROM.

| Low 4 bits | `$2000` | `$2400` | `$2800` | `$2C00` |
|---|---|---|---|---|
| 0 | R6e | R6o | R7e | R7o |
| 4 | R6e | R7e | R6o | R7o |
| 8 | R6e | R6e | R7e | R7e |
| C | R6o | R7o | R6o | R7o |
| 1, 5, 9, D | R4 | R5 | R6 | R7 |
| 2, A | R6 | R7 | R6 | R7 |
| 6, E | R6 | R6 | R7 | R7 |
| 3 | R6e | R7e | R6o | R7o |
| 7 | R6e | R6o | R7e | R7o |
| B | R6o | R7o | R6o | R7o |
| F | R6e | R6e | R7e | R7e |

Bit 5 = 0: the registers' own bit 0 is used everywhere. No game does it, the page's table for it was not readable.

## M28: Action 53 [Action 53 mapper]
- **M28.1** PRG to 8M, CHR-RAM 32K, no conflicts, no interrupt. Homebrew collections. Write `$5000-$5FFF`: number of a
  register (`$00`, `$01`, `$80`, `$81`); write `$8000-$FFFF`: value for it.

| Number | |
|---|---|
| `$00` | bits 1-0: 8K of CHR-RAM; bit 4: goes to bit 0 of `$80` if its bit 1 is 0 |
| `$01` | bits 3-0: inner PRG bank; bit 4: the same |
| `$80` | bits 1-0: 0 1A, 1 1B, 2 VM, 3 HM; bits 3-2 PRG mode; bits 5-4 size of the outer bank: 32K, 64K, 128K, 256K |
| `$81` | outer bank of 32K, 8 bits |
- **M28.2** PRG, in banks of 16K. o = bits of `$81`, i = bits of `$01`; the size says how many low bits of o give way to
  i.

| Mode | Size | `$8000` | `$C000` |
|---|---|---|---|
| 0, 1 | 32K / 64K / 128K / 256K | `oooooooo0` / `oooooooi0` / `ooooooii0` / `oooooiii0` | the same, last bit 1 |
| 2 | " | `oooooooo0` always | `ooooooooi` / `oooooooii` / `ooooooiii` / `oooooiiii` |
| 3 | " | `ooooooooi` / `oooooooii` / `ooooooiii` / `oooooiiii` | `oooooooo1` always |
- **M28.3** The fixed half in modes 2 and 3 uses all bits of `$81`.
- **M28.4** Power on: last 16K at `$C000`, the rest undefined. The reset button changes nothing. `$4444` is ignored.

## M30: UNROM 512 [UNROM 512]
- **M30.1** 16K at `$8000` switched, last fixed, to 512K. CHR-RAM 8K, 16K or 32K (iNES: 32K) in banks of 8K. Latch: bits
  4-0 the 16K at `$8000`; 6-5 the 8K of CHR-RAM; 7 one screen: 0 1A, 1 1B; submapper 3: 0 VM, 1 HM [?] (O7).
- **M30.2** Submappers.

| Submapper | Latch at | Conflicts | |
|---|---|---|---|
| 0 without battery bit, 2 | `$8000-$FFFF` | yes | |
| 0 with battery bit, 1, 3, 4 | `$C000-$FFFF` | no | 0, 1, 4 with battery bit: flash at `$8000-$BFFF` |
| 4 | | | writes to `$8000-$BFFF` also switch lights in the shell, 0 = lit |
- **M30.3** Mirroring by byte 6, bits 3 and 0: 00 HM, 01 VM (as 1.3; the page lists them as "vertical" and "horizontal"
  arrangement), 10 one screen by latch bit 7, 11 4S with the last 8K of CHR-RAM. Submapper 3: latch bit 7.
- **M30.4** Flash SST39SF040: writes to `$8000-$BFFF` go to the chip, with the bank in the latch. The command addresses
  `$5555` and `$2AAA` of the chip are `$9555` in bank 1 and `$AAAA` in bank 0 [calc].

| What | Writes |
|---|---|
| erase 4K | `$9555`=`$AA`, `$AAAA`=`$55`, `$9555`=`$80`, `$9555`=`$AA`, `$AAAA`=`$55`, then `$30` to the sector: |
| | `$8000`, `$9000`, `$A000` or `$B000` in its bank |
| write a byte | `$9555`=`$AA`, `$AAAA`=`$55`, `$9555`=`$A0`, then the byte to its address |

The program runs from RAM meanwhile and reads until two reads give the same: `$FF`, or the byte.

## M32: Irem G-101 [INES Mapper 032]
- **M32.1** PRG-RAM: not told [mem: 8K on some]. CHR 8 x 1K. No interrupt.

| Address | |
|---|---|
| `$8000-$8FFF` | bits 4-0: 8K at `$8000`, or at `$C000` in mode 1 |
| `$9000-$9FFF` | bit 0: 0 VM, 1 HM; bit 1: PRG mode |
| `$A000-$AFFF` | bits 4-0: 8K at `$A000` |
| `$B000-$B007` | 1K of CHR for `$0000` ... `$1C00` |
- **M32.2** The window of `$8000`/`$C000` that is not switched has the last but one. `$E000` last. **[E]** says: the
  first bank in mode 1, and mirroring the other way round. The wiki counts.
- **M32.3** Major League (submapper 1): always one screen, CIRAM A10 = 1 (1B); `$9000` does nothing.

## M33, M48: Taito TC0190, TC0690 [INES Mapper 033, 048]
- **M33.1** The registers. No conflicts, CHR-ROM, last 16K fixed.

| 33 | 48 | |
|---|---|---|
| `$8000` | `$8000` | bits 5-0: 8K at `$8000`; 33: bit 6: 0 VM, 1 HM |
| `$8001` | `$8001` | bits 5-0: 8K at `$A000` |
| `$8002`, `$8003` | same | **2K** of CHR for `$0000`, `$0800`, in units of 2K, no bit ignored: to 512K |
| `$A000-$A003` | same | 1K of CHR for `$1000`, `$1400`, `$1800`, `$1C00`: to 256K |
| - | `$C000`, `$C001` | interrupt: latch; reload at the next step |
| - | `$C002`, `$C003` | interrupt: on; off and withdrawn |
| - | `$E000` | bit 6: 0 VM, 1 HM |

Address lines that count: `$A003` for 33, `$E003` for 48.
- **M33.2** 48: the counter is that of the MMC3 (M4.7 to M4.15), but the latch is written **inverted**: value `$06` is
  `$F9`. And /IRQ falls about 4 clocks later. Games seem to need slightly different delays: O4.
- **M33.3** Many files with number 33 are really 48: The Flintstones, Don Doko Don 2, Bubble Bobble 2, Captain Saver ...
  No game of 33 uses an interrupt.

## M34: BNROM, and NINA-001/002 [INES Mapper 034]
- **M34.1** Two boards with one number. Submapper 1 is NINA, 2 BNROM. Without it: more than 8K of CHR-ROM is NINA
  (Impossible Mission II), else BNROM (Mashou, Deadly Towers).

| | BNROM | NINA-001/002 |
|---|---|---|
| PRG | 32K: `$8000-$FFFF` bits 1-0 | 32K: `$7FFD` bit 0 |
| CHR | RAM 8K | ROM: `$7FFE` bits 3-0: 4K at `$0000`; `$7FFF` bits 3-0: 4K at `$1000` |
| PRG-RAM | none | 8K at `$6000` |
| Conflicts | yes | no |
- **M34.2** Both: mirroring from the header, registers undefined after power on. NINA: a write to `$7FFD-$7FFF` goes
  into the register **and** into the RAM below; reads give the RAM.
- **M34.3** 241 and 177 are like BNROM with 8K of PRG-RAM at `$6000` and without conflicts; 177 switches mirroring too.

## M36: TXC 01-22000-400 [INES Mapper 036]
- **M36.1** Strike Wolf, Policeman. CHR: write `$4200` (address and `$E200` = `$4200`), bits 3-0: 8K.
- **M36.2** PRG through a chip with two registers of 2 bits, P and R, on data bits 5-4.

| Access | |
|---|---|
| read `$4100` (and `$E100`) | bits 5-4: R, the rest open bus |
| write `$4100` (and `$E103`) | R = R + 1 if counting is on; else R = P, or P inverted |
| write `$4101` | bit 4: invert |
| write `$4102` | P = bits 5-4 |
| write `$4103` | bit 4: counting |
| write `$8000-$FFFF` | R goes out as the number of the 32K bank |
- **M36.3** Three games of Gluk have the board without the chip and behave like 79. 132 and 173 have the same chip with
  other wires.

## Collections with an MMC3
- **M37.1** The MMC3 counts inside a block that an outer register chooses. The register at `$6000-$7FFF` only takes
  writes if the MMC3 has the RAM on and writable (`$A001`). All power on with the outer register 0.

| Number | Outer register |
|---|---|
| 37 [mem] | `$6000` bits 2-0. PRG: 0-2: 64K from 0; 3: 64K from `$10000`; 4-6: 128K from `$20000`; |
| | 7: 64K from `$30000`. CHR: 128K, bit 2 |
| 44 **[E]** | `$A001` bits 2-0: block of 128K PRG and CHR, 0-5; 6: the last 256K |
| 45 **[E]** | four writes to `$6000`: M37.2 |
| 47 | `$6000` bit 0: 128K of PRG and of CHR (Super Spike V'Ball + Nintendo World Cup) **[E]** |
| 49 **[E]** | `$6000-$7FFF` bits 7-6: 128K; bit 0 = 1 MMC3, 0: 32K of PRG fixed by bits 5-4 [mem] |
| 52 **[E]** | `$6800`, one write, then locked. Bit 6: CHR block 0 256K, 1 128K, number bits 5, 2, 4; |
| | bit 3: PRG block the same, number bits 2, 1, 0. In blocks of 256K the last bit named does not count |
| 114 | `$6000`: bit 7 = 1: PRG bank directly [mem]. Registers mixed: M114 |
| 115 | as 114 but not mixed: M115 |
- **M37.2** 45 **[E]**: 32 bits, first write = bits 7-0. 7-0 CHR base in 1K; 15-8 PRG base in 8K; 19-16 CHR size: mask =
  (2 << (bits 18-16)) - 1 if bit 19 is set, else 0 [mem; the formula in E is garbled]; 23-20 CHR base in 256K; 29-24 PRG
  mask, inverted; 30 lock. Bank = (MMC3 bank AND mask) OR base.
- **M37.3** MMC3 with CHR-RAM besides CHR-ROM, games of Waixing: [mem] 74: 1K banks 8 and 9 are RAM (2K); 192: banks
  8-11 (4K); 194: banks 0-1 (2K); 191: banks `$80` up (2K); 119: M119. **[E]** saw 74 only as "like MMC3". 245: CHR-RAM,
  bit 1 of R0 is PRG bit 6 [mem].

## M40, M42, M50: disk games on a cartridge [E]
- **M40.1** PRG in 8K banks, CHR-RAM 8K (42: RAM or ROM), ROM also at `$6000-$7FFF`. Mirroring fixed unless told.

| | 40 (Super Mario Bros. 2, Japan) | 50 (the same) | 42 (Mario Baby) |
|---|---|---|---|
| `$6000` | bank 6 | bank 15 | `$E000`, bits 3-0 |
| `$8000`, `$A000` | 4, 5 | 8, 9 | last 32K for all four |
| `$C000` | write `$E000-$FFFF` | write `$4022`: M40.2 | |
| `$E000` | 7 | 11 | |
| Interrupt off, counter 0 | write `$8000-$9FFF` | `$4122` bit 0 = 0 | `$E002` bit 1 = 0 |
| Interrupt on | write `$A000-$BFFF` | `$4122` bit 0 = 1 | `$E002` bit 1 = 1 |
| Comes after | 4096 clocks | 4096 clocks | 24576 clocks |
| Mirroring | header | header | `$E001` bit 3: 0 VM, 1 HM |
- **M40.2** 50: E saw the values for bank 0 and bank 12 only. [mem]: bank = bit 3, then bits 0, 2, 1 of the value.
- **M40.3** 42 repeats its registers every 4 bytes from `$E000`. A second game (Ai Senshi Nicol) has 8K of CHR at
  `$8000` and the bank for `$6000` at `$F000`.

## Collections and conversions with latches
- **L.1** In this table "address" means that the address lines of the write carry the information, not the data. All
  CHR-RAM of 8K if no CHR is named. Power on: first 32K, all bits 0, unless told. Everything **[E]** unless marked. "16K
  twice": the same bank at `$8000` and `$C000`.

| Number | Write | Bits |
|---|---|---|
| 41 | `$6000-$67FF` address | A2-A0: 32K; A4-A3: CHR bits 3-2; A5: 0 VM, 1 HM. Reset clears |
| | `$8000-$FFFF` value | bits 1-0: CHR bits 1-0; only if A2 above is 1. Conflicts [mem] |
| 43 | `$8000-$FFFF` address | A7-A0: 32K; A9-A8 chip (none: open bus); A11: 1 16K twice, half A12; A13: 0 VM, 1 HM |
| 46 | `$6000-$7FFF` value | bits 3-0: block of 64K PRG; bits 7-4: block of 64K CHR |
| | `$8000-$FFFF` value | bit 0 [mem; E: bit 1]: 32K; bits 6-4: 8K of CHR. No conflicts |
| 51 | `$6000` value | bit 1: 0 128K mode, 1 32K mode [?] |
| | `$8000` value | X: 32K mode: bank X. 128K mode: `$C000` = 16K bank 2X or 7; `$6000` = 8K bank 4X or `$23` |
| | `$C000` value | 128K mode: 16K at `$8000`. Needs a check as a whole |
| 57 | `$8000`, `$8800` value | CHR = low 3 bits of both, OR; `$8000` bit 6: second 64K |
| | `$8800` value | bit 3: 0 VM, 1 HM; bit 4: 1 32K, 0 16K twice; bits 7-5: 16K |
| 58 | `$C000-$FFFF` address | A2-A0: 16K; A5-A3: 8K of CHR; A6: 0 32K, 1 16K twice; A7: 0 VM, 1 HM |
| 61 | `$8000-$FFFF` address | A3-A0: 32K; A4: 1 = 16K twice, half by A5; A7: 0 VM, 1 HM |
| 62 | `$8000-$BFFF` both | A4-A0, D1-D0: 8K of CHR; A6, A13-A8: 16K; A5: 0 32K, 1 twice; A7: 0 VM, 1 HM |
| 225, 255 | `$8000-$FFFF` address | A14, A5-A0: 8K of CHR; A14, A11-A6: 16K; A12: 0 32K, 1 twice; A13: 0 VM, 1 HM |
| | `$5800-$5FFF` | 4 cells of 4 bits by A1-A0, read and write |
| 226 | `$8000` even value | bits 4-0, and bit 7 as bit 5: 16K; bit 5: 0 32K, 1 twice; bit 6: 0 HM, 1 VM |
| | `$8001` odd value | bit 0: bit 6 of the bank; bit 1: CHR-RAM write protected. The reset button clears both |
| 227 | `$8000-$FFFF` address | A6-A2 X; A0: 1 32K; A1: 0 VM, 1 HM; A7, A9: `$C000` (L.2) |
| 228 | `$8000-$FFFF` both | A3-A0, D1-D0: 8K of CHR; A12-A7: 32K |
| | | [mem]: A5: 1 16K twice, half A6; A13: 0 VM, 1 HM |
| 229 | `$8000-$FFFF` address | A4-A0: 16K twice and 8K of CHR; value 1 (and 0 [mem]): 32K bank 0; A5: 0 VM, 1 HM |
| 230 | as 226, and reset | first 128K: Contra, as M2; the rest as 226. The reset button exchanges them [mem] |
| 231 | `$8000-$FFFF` address | A4-A1: 32K; A0: 1 = first half twice [?]; A7-A6: 0 one screen [?], 1 VM, 2 HM |
| 233 | as 226, and reset | two halves of 512K; the reset button (E: a read of `$FFFD`) goes to the other |
| 234 | reads and writes of `$FF80-$FFF7` | L.3 |
| 242 | `$8000-$FFFF` address | A6-A3: 32K; A1: 0 VM, 1 HM. PRG-RAM 8K [mem] |
- **L.2** 227: `$8000` is X. `$C000`: A7 = 1: X in 16K mode, X or 1 with A0 (then `$8000` is X with bit 0 = 0); A7 = 0:
  bank 0 of its 128K, or with A9 = 1 the last of its 128K (X or 7) [mem, and E in other words].
- **L.3** 234 (Maxi 15, AVE): the value on the bus counts for **reads too**, with conflicts. `$FF80-$FF9F` R1: bit 7: 0
  VM, 1 HM; bit 6: 0 32K, 1 64K games; bits 5-0 block. `$FFE8-$FFF7` R2: bits 6-4 CHR, bit 0 PRG. Banks: 32K games: PRG
  = R1, CHR = R1 x 4 + R2 bits 5-4; 64K games: PRG = R1 without bit 0 + R2 bit 0, CHR = (R1 without bit 0) x 4 + R2 bits
  6-4 [calc]. R1 bit 5 = 1: ROM off. Once R1 is not 0 it is locked until the reset button, which clears R1 and R2.
  `$FFC0-$FFDF`: lockout chip.
- **L.4** 228: Action 52 has three chips of 512K; the numbers of the missing one give open bus [mem]; **[E]** thinks of
  a repetition. E names cells at `$5FF0-$5FF3`.
- **L.5** From the pages [INES Mapper 226, 227, 228, 230, 231, 233, 234], where they say more than the table or
  something else. 226: a reset clears both registers. 227: CHR-RAM cannot be written while A7 = 1, but on boards with a
  battery it can. 230: Contra has vertical mirroring; the rest lies behind its 128K; the reset button exchanges them.
  231: A4-A1 and A5: `$8000` is the 16K with number A4-A1 and lowest bit 0, `$C000` the same with A5 as lowest bit; A7:
  0 VM, 1 HM. 233: bits 7-6: 0 "almost, but not quite" 1A: tables 0, 0, 0, 1 [?], 1 VM, 2 HM, 3 1B. 234: locked as soon
  as bits 5-0 are not 0; bit 5 chooses ROMs 3 and 4 in place of 1 and 2 (32K of PRG and 8K of CHR each in blocks, 512K a
  chip), bit 4 = 1 keeps 3 and 4 off.

## M60, M200 to M205, M212, M213: more collections [INES Mapper 060, 200 to 205, 212, 213]
- **M60.1** 60: no register. Each press of the reset button goes on by one game of four: 16K of PRG, seen twice, and 8K
  of CHR with the same number. That the number has 2 bits is a guess of the page.
- **M200.1** Writes to `$8000-$FFFF`; address as in L.1.

| Number | Write | Bits |
|---|---|---|
| 200 | address | A3-A0: 16K twice and 8K of CHR; A3: 0 VM, 1 HM. Submapper 1: A2-A0 and A2 |
| 201 | address | A7-A0: 32K and 8K of CHR |
| 202 | address [?] | A3-A1: 16K twice and 8K of CHR; A0: 0 VM, 1 HM; A3 and A0 both 1: 32K |
| 203 | value | bits 7-2: 16K twice; bits 1-0: 8K of CHR |
| 204 | | the page has no register |
| 212 | address | A2-A0: 16K and 8K of CHR; A14: 0 16K twice, 1 32K; A3: 0 VM, 1 HM |
| | | read `$6000-$7FFF`: bit 7 = not A4, low bits: menu by solder pads |
| 213 | address | as 58 |
- **M205.1** 205: an MMC3 in a block; write `$6000-$7FFF`, bits 1-0. 0: the first 256K of PRG and of CHR; 1: the
  same, with PRG bit 4 and CHR bit 7 always 1; 2 and 3: the third and fourth 128K.

## M150, M243: Sachen [INES Mapper 150, 243]
- **M150.1** Registers at addresses with (A AND `$C101`) = `$4100` (number, bits 2-0) and `$4101` (value, 3 bits; can be
  read, the upper bits are open bus). 2: bit 0 CHR bit 3; 4: bit 0 CHR; 5: 32K of PRG; 6: bits 1-0 CHR; 7: bits 2-1:
  mirroring: 0 tables 0, 0, 0, 1, 1 HM, 2 VM, 3 1B. CHR of 150: bit 2 from R4, bits 1-0 from R6; of 243: bits 2-1 from
  R6, bit 0 from R4 (M240).

## M163: Nanjing [INES Mapper 163]
- **M163.1** PRG 32K, CHR-RAM 8K, PRG-RAM 8K with battery, mirroring fixed. Write `$5000-$50FF`: bits 3-0: PRG bits 3-0;
  bit 7: M163.3. `$5200-$52FF` bits 1-0: PRG bits 5-4, with 1 MiB both are bit 4. `$5300-$53FF` bit 2 = 0: PRG bits 1-0
  are 1; bit 0 = 1: bits 1 and 0 of a value for the others are exchanged. All 0 after power on, so bank 3.
- **M163.2** Copy protection: `$5100` (A0 = 0) keeps bit 2; `$5101` (A0 = 1) turns it over if bit 0 is 1. Read where (A
  AND `$F300`) = `$5100`, the games: `$5500`: bit 2, inverted. Whether the exchange of M163.1 counts here the page
  leaves open; we do: yes.
- **M163.3** Bit 7 of `$5000` = 1: PPU A9 is kept when PPU A13 rises, and chooses the 4K of CHR-RAM for both halves. So
  the upper half of a name table has the first 256 tiles, the lower half the others.

## M56, M222 and others copied from known games [E]
| Number | Registers |
|---|---|
| 56 (Super Mario Bros. 3) | `$8000-$B000`: latch, 4 x 4 bits, low first; `$C000` on, off; `$D000` withdraw: like M73 |
| | `$F000-$F002`: 8K at `$8000`, `$A000`, `$C000`, last 8K; `$F400-$F407`: 1K of CHR |
| 91 (Street Fighter 3) | `$6000-$6003`: 2K of CHR; `$7000`, `$7001`: 8K at `$8000`, `$A000`, last 16K; VM |
| | `$7006` interrupt off, `$7007` on: one every 8 lines of the picture |
| 112 (Asder) | `$8000` number, `$A000` value: 0, 1: 8K at `$8000`, `$A000`, last 16K; 2, 3: 2K of CHR at `$0000`, |
| | `$0800`; 4-7: 1K from `$1000`. [mem]: `$E000` bit 0: 0 VM, 1 HM |
| 117 (Sangokushi 4) | `$8000-$8002`: 8K, last 8K; `$A000-$A007`: 1K of CHR; `$C001`, `$C003` line counter, |
| | `$C002` withdraw, `$E000` bit 0 on. [mem]: `$D000` bit 0: 0 VM, 1 HM |
| 222 (Dragon Ninja) | PRG and CHR as VRC2 (M21.3), last 16K; `$F000-$F002`: counter, about a step in 120 clocks [?] |
| 83 (Cony) | M83.1 |
- **M56.1** 56: seen were `$C000` = `$FF` for on and 0 for off, `$D000` = `$FF` or `$EF`. So nobody knows which bit it
  is; we do: bit 0, and `$D000` does not stop the counter.
- **M91.1** 91: the line counter begins again with each write to `$7006`, `$7007`; what counts is a rise of PPU A12, as
  on an MMC3 [calc].
- **M112.1** 112: no counter. Power on as the Namco 108: 8K banks 0 and 1 [calc].
- **M117.1** 117: after N written to `$C001` the interrupt comes as from an MMC3 with latch N and a reload [calc].
- **M83.1** Three sizes. All: `$8200` counter low and withdraw, `$8201` counter high and start; the counter counts
  clocks [?].

| | A (Fatal Fury 2) | B (World Heroes 2) | C (Dragon Ball Z 4 in 1) |
|---|---|---|---|
| PRG | `$8300-$8302`: 8K, last 8K | `$8000`: 16K, last of 256K | as B, in the block |
| CHR | `$8310-$8317`: 1K | `$8310`, `$8311`, `$8316`, `$8317`: 2K | as A, in the block |
| Interrupt on | `$8100` bit 7 | bit 7 | bit 1 |
| Block of 256K | - | - | `$B000` bits 5-4 and 7-6 |

## M65: Irem H3001 [INES Mapper 065]
- **M65.1** Daiku no Gen San 2, Kaiketsu Yanchamaru 3, Spartan X 2.

| Address (`$F007` counts) | |
|---|---|
| `$8000`, `$A000` | 8K at `$8000` (or `$C000`), at `$A000`. Power on: 0 and 1; the games need that |
| `$9000` | bit 7: 1 exchanges `$8000` and `$C000`; the one that is not switched is bank `$3E`. `$E000`: `$3F` |
| `$9001` | bits 7-6: 00 VM, 10 HM, 01 and 11 1A |
| `$9003` | bit 7: counter runs; withdraws |
| `$9004` | counter = latch; withdraws |
| `$9005`, `$9006` | latch, **high**, low |
| `$B000-$B007` | 1K of CHR |
- **M65.2** Counter: 16 bits, minus 1 in each clock; at 0 it interrupts and stands still. N: N clocks [calc].
- **M65.3** **[E]** has a third PRG register at `$C000`. The page says that this is an error.

## M67: Sunsoft-3 [INES Mapper 067]
- **M67.1** Fantasy Zone II, Mito Koumon II, Vs. Platoon. PRG to 256K, CHR to 128K, no RAM.

| Address | |
|---|---|
| `$8000` (`$8800` counts) | withdraws the interrupt |
| `$8800`, `$9800`, `$A800`, `$B800` | bits 5-0: 2K of CHR for `$0000`, `$0800`, `$1000`, `$1800` |
| `$C800` | counter: first write high byte, second low byte, directly |
| `$D800` | bit 4 runs; the next write to `$C800` is a first one again. Does **not** withdraw |
| `$E800` | bits 1-0: 0 VM, 1 HM, 2 1A, 3 1B |
| `$F800` | bits 3-0: 16K at `$8000`. Last fixed |
- **M67.2** Counter: minus 1 in each clock; from `$0000` to `$FFFF` it interrupts and stops itself. N: N + 1 clocks
  [calc].

## M68: Sunsoft-4 [INES Mapper 068]
- **M68.1** After Burner, Maharaja, Nantettatte!! Baseball. PRG to 256K, CHR to 256K, PRG-RAM 8K.

| Address | |
|---|---|
| `$8000`, `$9000`, `$A000`, `$B000` | 2K of CHR for `$0000`, `$0800`, `$1000`, `$1800` |
| `$C000`, `$D000` | bits 6-0: 1K of CHR-ROM in place of the first, second half of CIRAM; bit 7 counts as 1 |
| `$E000` | bits 1-0: 0 VM, 1 HM, 2 first half, 3 second half everywhere; bit 4: 1 name tables from CHR-ROM |
| `$F000` | bits 3-0: 16K at `$8000`; bit 4: PRG-RAM on, else open bus. Last fixed |
- **M68.2** **[E]** has mirroring the other way round. The wiki counts.
- **M68.3** Nantettatte!! (submapper 1): a second cartridge with 16K. `$F000` bit 3: 1 own ROM, bits 2-0; 0 the second
  one. It is readable at `$8000` only for a time after a write to `$6000-$7FFF` with the RAM off: the game wants 107516
  to 107575 clocks; 107520 = 1024 x 105 is likely.

## M70, M152, M78: 74161 boards [E; GxROM; NES 2.0 submappers]
- **M70.1** 16K at `$8000`, last fixed, CHR-ROM in 8K, conflicts. Write `$8000-$FFFF`:

| Number | PRG | CHR | Mirroring |
|---|---|---|---|
| 70 | bits 6-4 (7-4 [mem]) | bits 3-0 | header |
| 152 | bits 6-4 | bits 3-0 | bit 7: 0 1A, 1 1B |
| 78, submapper 1, Cosmo Carrier | bits 2-0 | bits 7-4 | bit 3: 0 1A, 1 1B |
| 78, submapper 3, Holy Diver | bits 2-0 | bits 7-4 | bit 3: 0 HM, 1 VM |
- **M70.2** **[E]** has one number for 70 and 152, with bit 7 for one screen. Files of 70 that set bit 7 belong to 152.
  Without a submapper 78 cannot be told apart; some old files set byte 6 bit 3 for Holy Diver [mem].

## M71, M232: Camerica, Codemasters [INES Mapper 071]
- **M71.1** 16K at `$8000`, last fixed, CHR-RAM 8K, no conflicts.

| | 71 | 232 (Quattro) |
|---|---|---|
| `$C000-$FFFF` | bits 3-0: 16K at `$8000` (2, 3 or 4 bits by chip) | bits 1-0: 16K in the block |
| `$8000-$BFFF` | only Fire Hawk, `$9000-$9FFF`: bit 4: 0 1A, 1 1B | bits 4-3: block of 64K, for the fixed bank too |
| `$E000-$FFFF` | bit 0: lockout chip | |
- **M71.2** Other games of 71 write `$00` to `$8000` at the start and have fixed mirroring. Submapper 1 marks Fire Hawk.
  232 submapper 1 (Aladdin): the two bits of the block are exchanged.
- **M71.3** MiG 29 depends on the exact moment of the sample channel's interrupt. Bee 52 uses the sprite overflow flag.
  Many files have number 2 instead **[E]**.

## M72, M92: Jaleco JF-17, JF-19 [INES Mapper 072; E]
- **M72.1** Write `$8000-$FFFF`, conflicts. Bit 7 going from 0 to 1: PRG bank = low bits; bit 6 going from 0 to 1: CHR
  bank (8K) = bits 3-0. 72: bits 2-0, 16K at `$8000`, last fixed. **92: bits 3-0, 16K at `$C000`, first fixed at
  `$8000`** **[E]**. Mirroring header.
- **M72.2** Speech uPD7756 on some: bit 5 = 0 holds it in reset, a change of bit 4 starts the sample in A4-A0. Samples
  are not in the file.
- **M72.3** **[E]** sees the edge the other way round (1 to 0). The wiki counts; the games write the number with the bit
  and then without.

## M73: VRC3 [VRC3]
- **M73.1** Salamander. PRG 128K: `$F000` bits 2-0: 16K at `$8000`, last fixed. PRG-RAM 8K, CHR-RAM 8K, mirroring fixed.
  Latch of 16 bits: `$8000`, `$9000`, `$A000`, `$B000` take bits 3-0, 7-4, 11-8, 15-12. `$C000`: bit 0 A, bit 1 E runs,
  bit 2: 1 only 8 bits; withdraws; with E = 1 counter = latch, all 16 bits. `$D000`: withdraws, and E = A.
- **M73.2** Plus 1 in each clock while E = 1. From `$FFFF` on: interrupt, counter = latch. With 8 bits: only the low
  byte counts and is loaded again, the high one stays. `$10000` - latch clocks from one to the next [calc]. **[E]** has
  one step in 256 clocks: wrong.

## M75, M151: VRC1 [VRC1]
- **M75.1** 8K of PRG, CHR-ROM in 4K, no RAM, no interrupt. `$8000`, `$A000`, `$C000` bits 3-0: 8K there; `$E000` is the
  last. `$9000`: bit 0: 0 VM, 1 HM (not with 4S); bit 1 and bit 2: bit 4 of the two CHR numbers. `$E000`, `$F000` bits
  3-0: 4K of CHR for `$0000`, `$1000`. 151 is the same with four name tables on Vs. machines **[E]**.

## Boards with the Namco 108: M206, M76, M88, M95, M154 [INES Mapper 076; NES 2.0 submappers; MMC3; E]
- **M206.1** The forerunner of the MMC3. `$8000` even: bits 2-0 number R0-R7; `$8001` odd: value, 6 bits. No modes, no
  mirroring, no interrupt, no RAM control. Last 16K fixed at `$C000`.

| Number | CHR | Mirroring |
|---|---|---|
| 206 | R0, R1: 2K at `$0000`, `$0800`; R2-R5: 1K from `$1000`; to 64K | header; 4S: Gauntlet |
| 88 | the same; `$0000-$0FFF` from the first 64K, `$1000-$1FFF` from the second **[E]** | header |
| 154 | as 88 | any write `$8000-$FFFF`, bit 6: 0 1A, 1 1B [mem] |
| 95 (Dragon Buster) | as 206, 32K | bit 5 of R0 for `$2000`, `$2400`; of R1 for `$2800`, `$2C00` [calc] |
| 76 (Megami Tensei) | R2-R5: **2K** at `$0000`, `$0800`, `$1000`, `$1800`; to 128K | not told: header |
- **M206.2** R6, R7: 8K at `$8000`, `$A000`. 206 submapper 1 (Family Jockey, Metro-Cross, Sky Kid, Super Chinese): 32K
  fixed.

## M77, M79, M86, M87, M89, M93, M94, M96, M97: latches [E; number 94: UxROM]
| Number | Write | PRG | CHR | Else |
|---|---|---|---|---|
| 77 Napoleon Senki | `$8000-$FFFF` | bits 1-0: 32K | bits 7-4: 2K ROM at `$0000`; 6K RAM above | 4S |
| 79, 146 [mem] NINA-03 | `$4100-$5FFF`, A8 = 1, A13 = 0 | bit 3: 32K [mem] | bits 2-0 (E: 1-0) | header |
| 113 Sachen and others | the same | bits 5-3 (E: 4-3): 32K | bits 6 [mem], 2-0 | bit 7: 0 HM, 1 VM [mem] |
| 133 Jovial Race | `$4120` | bit 2: 32K | bits 1-0 | header |
| 86 Jaleco JF-13 | `$6000-$6FFF` | bits 5-4: 32K | bits 6, 1, 0 | `$7000`: speech |
| 87 Jaleco, Konami | `$6000-$7FFF` | fixed | bit 1; bit 0 is the upper bit [mem] | header |
| 89 Mito Koumon | `$8000-$FFFF` | bits 6-4: 16K | bits 7, 2-0 | bit 3: 0 1A, 1 1B |
| 93 Fantasy Zone | `$8000-$FFFF` | bits 6-4: 16K | RAM; bit 0: on | header |
| 94 Senjou no Ookami | `$8000-$FFFF` | bits 4-2: 16K | RAM | header |
| 97 Kaiketsu Yanchamaru | `$8000-$FFFF` | bits 4-0: 16K, M77.2 | RAM | bit 7: 0 HM, 1 VM |
- **M77.1** CHR in banks of 8K if nothing else is said. Writes to `$8000-$FFFF` have conflicts. Number 89: E takes bits
  3-0 as CHR.
- **M77.2** Banks of 16K: at `$8000`, last fixed. 97 is turned round: **last** fixed at `$8000`, switched at `$C000`.
  Its register listens at `$8000-$BFFF` only, without conflicts. The pages 089, 093 and 097 were read.
- **M96.1** 96 (Oeka Kids, conflicts): bits 1-0: 32K of PRG; bit 2: 16K of the 32K of CHR-RAM. `$1000-$1FFF`: last 4K of
  that. `$0000-$0FFF`: the 4K whose number was in PPU A9-A8 when PPU A13 last **rose**, so at the first address
  `$2000-$2FFF` behind one below `$2000`, also by `$2006` alone. Not at each address up there: the attributes lie at
  `$23C0-$23FF`, and would always give 3 [calc]. So each quarter of the name table has its own patterns. Mirroring: E
  guesses one screen; take the header.

## M80, M82, M207: Taito X1-005, X1-17 [E]
| Address | 80, 207 | 82 |
|---|---|---|
| `$7EF0`, `$7EF1` | 2K of CHR at `$0000`, `$0800`, in units of 1K | the same |
| `$7EF2-$7EF5` | 1K of CHR from `$1000` | the same |
| `$7EF6` | bit 0: 0 HM, 1 VM; 207: nothing | bit 1: exchange the CHR halves; bit 0: 0 HM, 1 VM |
| `$7EF7` | nothing | `$CA` opens `$6000-$67FF` |
| `$7EF8` | `$A3` opens the RAM | `$69` opens `$6800-$6FFF` |
| `$7EF9` | as `$7EF8` | `$84` opens `$7000-$73FF` |
| `$7EFA`, `$7EFC`, `$7EFE` (80: also +1) | 8K at `$8000`, `$A000`, `$C000` | `$7EFA`, `$7EFB`, `$7EFC`, bits 7-2 |
| RAM | 128 bytes at `$7F00`, seen twice | 5K |
- **M80.1** Last 8K fixed. 207 (Fudou Myouou Den): bit 7 of `$7EF0` is CIRAM A10 for `$2000`, `$2400`; bit 7 of `$7EF1`
  for `$2800`, `$2C00`.
- **M80.2** [INES Mapper 080, 082, 207]: 80 and 207 listen where (A AND `$FF70`) = `$7E70`. The RAM answers only while
  `$7EF8` is `$A3`. Bit 0 of the 2K numbers does not count. 82: RAM that is closed, and addresses without a register,
  read as 0; `$7EFD-$7EFF` belong to an interrupt that no game uses.

## M85: VRC7 [VRC7; sound: S5]
- **M85.1** PRG to 512K, CHR to 256K (or CHR-RAM: Lagrange Point), PRG-RAM 8K. The second register of each pair is at
  +`$10` on the VRC7a (Lagrange Point, submapper 2) and at +`$08` on the VRC7b (Tiny Toon Adventures 2, submapper 1).

| Address | first | second |
|---|---|---|
| `$8000` | bits 5-0: 8K at `$8000` | 8K at `$A000` |
| `$9000` | 8K at `$C000`; `$E000` last | sound: number at `$9010`, value at `$9030` |
| `$A000` ... `$D000` | 1K of CHR for `$0000`, `$0800`, `$1000`, `$1800` | for `$0400`, `$0C00`, `$1400`, `$1C00` |
| `$E000` | bits 1-0: 0 VM, 1 HM, 2 1A, 3 1B; bit 6: 1 no sound; bit 7: 1 PRG-RAM on | interrupt: latch |
| `$F000` | interrupt: control | acknowledge (V.1) |

## M90, M160: J.Y. Company [E]
- **M90.1** Many pirate games. PRG, CHR, name tables from ROM, multiplier, interrupt.

| Address | |
|---|---|
| `$5000`, `$5001` | factors; read `$5000`: product, low byte [mem: `$5001` high byte, ready after 8 clocks] |
| `$8000-$8003` | PRG banks |
| `$9000-$9007`, `$A000-$A007` | CHR banks, low and high byte |
| `$B000-$B003`, `$B004-$B007` | name table banks of 1K, low and high byte |
| `$C002`, `$C003` | interrupt off and withdrawn; on |
| `$C005` | counter |
| `$D000` | bits 1-0 PRG: 0 last 32K, 1 16K and last 16K, 2 8K, 3 8K, bits in reverse order; bit 2: last from `$8003` |
| | bits 4-3 CHR: 8K, 4K, 2K, 1K; bit 5: name tables from ROM; bit 7: ROM at `$6000` |
| `$D001` | 0 VM, 1 HM, 2 1A, 3 1B [E: 1A] |
| `$D003` | outer bank on larger boards |
- **M90.2** With `$D000` bit 5 set and the four banks 0, 1, 2, 3 the tables come from CIRAM after all. The interrupt has
  several sources (clocks, A12, reads) chosen at `$C001`, which E does not know: O9.

## M99: Vs. System without a daughterboard [E; NES 2.0]
- **M99.1** PRG 32K fixed (fewer chips: from `$A000` up). Write `$4016` bit 2: 8K of CHR. Gumshoe has 40K: bit 2 also
  takes 8K bank 0 or 4 for `$8000-$9FFF`; its files are filled up to 48K. Bit 1: interrupt to the second processor.
  Always 4S.
- **M99.2** Protections: RBI Baseball and TKO Boxing: read `$5E00` sets a list back, each read of `$5E01` gives the next
  byte. TKO: `FF BF B7 97 97 17 57 4F 6F 6B EB A9 B1 90 94 14 56 4E 6F 6B EB A9 B1 90 D4 5C 3E 26 87 83 13 51`. RBI: 5th
  byte `$B4`, 10th `$6F`, others not known. Super Xevious: reads in `$5400-$57FF` give in turn `05 01 89 37 05 00 D1
  3E`. Raid on Bungeling Bay waits for an interrupt from the second processor.
- **M99.3** Boards with a chip have its number: 1, 2, 67, 75, 206.

## M105: Nintendo World Championships 1990 [E; MMC1]
- **M105.1** An MMC1 whose CHR register 0 has other work. CHR-RAM 8K, PRG 256K, PRG-RAM 8K. Power on: first 32K.
- **M105.2** CHR register 0: bit 4 = 1 holds the counter at 0 and withdraws; bit 3 = 0: 32K from the first 128K
  by bits 2-1; 1: the second 128K as MMC1. After power on the first 32K stay until bit 4 was 0 and then 1 once. The
  counter runs with the clock and interrupts after 2^29 + s x 2^25 clocks, s = the 4 switches on the board: 5:00 to 9:41
  minutes. [INES Mapper 105] says the same and that the contest had s = 4, 6:14 minutes.

## M114, M115 [E]
- **M115.1** 115: MMC3, and `$6000` bit 7 = 1: PRG by bits 3-0 directly (16K twice; bit 5: 32K) [mem]; `$6001` bit 0:
  CHR bit 8 [mem]. E saw `$A4` put bank 8 (8K) at `$8000`: fits.
- **M114.1** 114 (and 182): the same with mixed registers: `$A000` number, `$C000` value, `$A001` latch, `$C001` reload,
  `$E000` off and withdraw, `$E001` on, `$8001` mirroring [mem]. Order of the numbers 0-7: R0, R3, R1, R5, R6, R7, R2,
  R4. Submapper 1 (Boogerman): another order, not told.

## M118, M119: TxSROM, TQROM [INES Mapper 118, 119]
- **M118.1** MMC3 (M4) with another wire.
- **M118.2** 118: bit 7 of the CHR number that the MMC3 has selected goes to CIRAM A10. For an address `$2000-$2FFF` PPU
  A12 is 0, so the numbers of `$0000-$0FFF` count (2.11): `$8000` bit 7 = 0: R0 for `$2000`, `$2400`, R1 for `$2800`,
  `$2C00`; bit 7 = 1: R2, R3, R4, R5, one each. `$A000` does nothing. CHR to 128K. Armadillo, Goal! Two, NES Play Action
  Football, Pro Sport Hockey, Ys III.
- **M119.1** 119: bit 6 of a CHR number: 0 ROM, bits 5-0; 1 RAM of 8K, banked the same way (bits 2-0). High Speed,
  Pin-Bot.

## M140, M180, M184, M185, M188, M189
| Number | Write | |
|---|---|---|
| 140 Jaleco [GxROM] | `$6000-$7FFF` | bits 5-4: 32K; bits 3-0: 8K of CHR [mem]. No conflicts |
| 180 Crazy Climber [UxROM] | `$8000-$FFFF`, conflicts | bits 2-0: 16K at `$C000`; **first** bank fixed at `$8000` |
| 184 Sunsoft **[E]** | `$6000-$7FFF` | bits 2-0: 4K of CHR at `$0000`; bits 5-4: at `$1000`, upper bit 1 |
| 188 Karaoke Studio **[E]** | `$8000-$FFFF`, conflicts | as M2, bit 3 inverted, fixed bank 7. Read `$6000`: 3 buttons |
| 189 Master Fighter II **[E]** | `$6100`, others `$4132` | 32K of PRG (upper OR lower 4 bits [mem]); the rest MMC3 |
- **M185.1** 185 [CNROM]: board of M3 with 8K of CHR-ROM that answers only for one value of latch bits 1-0: submapper 4:
  0, 5: 1, 6: 2, 7: 3. Otherwise open bus (2.17). Conflicts.
- **M185.2** Submapper 0: the value is not in the file. The games read CHR at the start and want to see that it is off.
  The page's rule: the first two reads of `$2007` after a reset do not see the ROM. Values the games write, off / on
  **[E]**: Bird Week `F0 0F`, B-Wings `00 33`, Mighty Bomb Jack `00 11`, Sansuu 1 and 2 `20 22`, Sansuu 3 `00 FF`, Spy
  vs Spy `13 21`. Off = value `$13`, or low 4 bits 0.

## M155: 2ME, Famicom Network System [MMC1]
- **M155.1** MMC1A with EEPROM 93LC46 (64 words of 16 bits) and up to 32K of PRG-RAM. Control bits 1-0: EEPROM selected
  if 01, bit 4: lets data in. CHR register 0: bit 0 data, 1 clock, 3-2 PRG-RAM bank, 4: 1 EEPROM in place of the RAM.
  PRG bit 4: 1 open bus at `$6000`.

## M168: RacerMate Challenge II [E]
- **M168.1** CHR-RAM 64K with battery: 4K fixed at `$0000`, 4K at `$1000`. Write `$8000-$BFFF` (the game: `$B000`): bits
  7-6: 16K at `$8000`, last fixed; bits 3-0: CHR-RAM. `$F080` stops, `$F000` starts a counter of clocks; length not
  known [mem: 1024].

## M210: Namco 175, 340 [NES 2.0 submappers]
- **M210.1** Like M19 without sound, chip RAM, interrupt and name table registers. Submapper 1 (N175): mirroring fixed,
  PRG-RAM 2K at `$6000`, opened by `$C000` bit 0. Submapper 2 (N340): mirroring by `$E000` bits 7-6: 0 1A, 1 VM, 2 1B, 3
  HM; no RAM. [INES Mapper 210]. Without submapper: N175 if there is a battery [calc].

## M218: one chip [E]
- **M218.1** No CHR: the 2K of CIRAM are patterns too. CIRAM A10 by byte 6, bits 3, 0: 00 PPU A11, 01 A10, 10 A12, 11
  A13; for patterns and name tables. PRG 32K.

## M240 to M246 [E; GxROM; INES Mapper 034]
| Number | Write | |
|---|---|---|
| 240 | `$4020-$5FFF` | bits 5-4 (7-4 [mem]): 32K; bits 3-0: 8K of CHR. E: seen at `$4120`, `$4800`. PRG-RAM 8K [mem] |
| 241 | `$8000-$FFFF` | 32K; 8K of PRG-RAM; no conflicts. Read `$5FF0-$5FFF` bit 6 = 1: ready (speech) |
| 243 | `$4100` number, `$4101` value | 5: 32K; CHR 8K = R2 x 8 + (R6 and 3) x 2 + (R4 and 1). R7: mirroring [mem] |
| 244 | `$8000-$FFFF`, conflicts | bit 3: 0 PRG, 1 CHR; bits 2-0 number, mixed by bits 6-4: M244.1 |
| 246 | `$6000-$6003` | 8K at `$8000` ... `$E000`. Power on: last at `$E000`. RAM 2K at `$6800` [mem] |
| | `$6004-$6007` | 2K of CHR at `$0000` ... `$1800` |
- **M244.1** PRG (2 bits): bit 5: exchange bits 0 and 1; bit 4: then both inverted. CHR (3 bits): bits 6-4 all 1: invert
  all; else bit 4: exchange 0 and 1; bit 5: then 1 and 2; bit 6: then 2 and 0.

## Numbers of which only a name is known
- **N.1** Not described in either source: 14, 27, 29, 31, 35, 38, 39, 53-55, 59, 60, 63, 81, 84, 98, 100-104, 106-111,
  116, 120-132, 134-139, 141-145, 147-150, 156, 162-167, 169-176, 178, 179, 181, 183, 186, 187, 190, 193, 195-205, 208,
  209, 211-217, 219-221, 223, 224, 235-239, 247-254; from 256 up: 256 (VT machines), 268 (Coolboy `$6000-$6003`,
  Mindkids `$5000-$5003`: outer banks of an MMC3), 271, 355, 470, 527, 561, 562. 20 is the disk system.

# Sound chips in cartridges
- **S0.1** The Famicom sends its sound through the cartridge (pins 45, 46), which adds its own. The NES connector has no
  such pins. **[E]** So the sound of these chips was heard on the Famicom only.
- **S0.2** Loudness. The pages give: VRC6 pulses at most like the pulses of the console; MMC5 pulses the same; Namco 163
  in S2.11. [NSFe] has a table ("mixe") of what people measured, against a square wave of the console at full volume:
  VRC6 0 dB, MMC5 0 dB, VRC7 +11 dB (a square wave as S5.11 makes it), Namco 163 +11 to +19 dB, 5B -1.3 dB at volume 12.

## S1: VRC6 [VRC6 audio]
- **S1.1** Addresses for number 24; for 26 A0 and A1 are exchanged.

| Address | |
|---|---|
| `$9000`, `$A000` | pulse 1, 2: bit 7 no duty; bits 6-4 duty D; bits 3-0 volume V |
| `$B000` | saw: bits 5-0 rate A |
| `$9001`, `$A001`, `$B001` | period, low 8 bits |
| `$9002`, `$A002`, `$B002` | bit 7 E on; bits 3-0 period, upper 4 bits |
| `$9003` | bit 0 all three stand still; bit 1: period >> 4; bit 2: period >> 8 (wins over bit 1). Games write 0 once |
- **S1.2** Pulse: a divider counts down in each clock; at 0 it is loaded with the period t and steps a sequence of 16
  steps, 15 down to 0. Output = V while step <= D, else 0; with bit 7 always V. One wave = 16 x (t + 1) clocks. High for
  D + 1 of 16 steps.
- **S1.3** E = 0: output 0, the sequence is set back and stands. E = 1 begins at the start: so off and on sets the
  phase.
- **S1.4** Saw: the same divider; 14 steps make a wave, 14 x (t + 1) clocks. The accumulator has 8 bits. With each
  second step A is added, six times; with the 14th it becomes 0. Value in step s (0-13) = A x (s >> 1) and `$FF`; output
  = its upper 5 bits. A = 8: 0 0 1 1 2 2 3 3 4 4 5 5 6 6. A above 42 wraps.
- **S1.5** E = 0 holds the accumulator at 0; the divider goes on, so the first step after E = 1 can be shorter.
- **S1.6** The three are added to a number of 6 bits (at most 15 + 15 + 31 = 61) and go to a linear converter. The sign
  is opposite to that of the console's pulses.

## S2: Namco 163 [Namco 163 audio; INES Mapper 019]
- **S2.1** 128 bytes of chip RAM hold samples and the registers of up to 8 channels. Access: address to `$F800` (bit 7:
  goes on by 1 after each read or write of `$4800`, stops at `$7F`), data at `$4800`. `$E000` bit 6 = 1 stops the sound.
- **S2.2** Channel 1 at `$40-$47`, 2 at `$48` ... 8 at `$78-$7F`:

| Offset | |
|---|---|
| +0, +2, +4 bits 1-0 | frequency F, 18 bits: low, middle, high |
| +1, +3, +5 | phase P, 24 bits: low, middle, high. The chip writes them back |
| +4 bits 7-2 | L: length = 256 - 4 x L samples |
| +6 | start W of the wave, in samples |
| +7 bits 3-0 | volume V |
| `$7F` bits 6-4 | C: number of channels - 1. C = 0: only channel 8; 1: 8 and 7, and so on |
- **S2.3** Samples have 4 bits, two in a byte, the **low half first**: sample n is in byte n >> 1.
- **S2.4** Update of a channel: P = (P + F) modulo (length x 65536); sample number = (P >> 16) + W, modulo 256; output =
  (sample - 8) x V [calc from the page's text and its formula; its program lines were not read]. Whether the output uses
  P before or after the sum: O14.
- **S2.5** Every 15 clocks **one** channel is updated. So each of c channels every 15 x c clocks. Frequency = clock x F
  / (15 x 65536 x length x c).
- **S2.6** Nothing is added up: the output is that of one channel at a time, held for 15 clocks. With one channel it
  changes at 119.3 kHz, with 8 each is heard at 14.9 kHz (a whistle). The mean over a round is (sum of the channels) /
  c. Order of the channels: from 8 down [mem].
- **S2.8** Games write F = 0 first, then the phase. Reading `$4800` with bit 7 set while the sample channel of the
  console plays loses bytes, because a halted read happens twice.
- **S2.9** Namco 129: frequency bits 17-16 always 0; +4 is only a length, in single samples.
- **S2.10** **[E]** has other fields (length in bits 4-2, offset in bits 7-1). The wiki counts.
- **S2.11** Loudness: square wave of the 163, one channel, against the loudest pulse of the console: submapper 3: +11 to
  13 dB, 4: +16 to 17 dB, 5: +18 to 19.5 dB, 2: no sound, 0: not told. Games: 3: Final Lap, Megami Tensei II, Namco
  Classic II, Sangokushi II; 4: Rolling Thunder; 5: Erika, King of Kings, Mappy Kids, Sangokushi, Youkai Douchuuki.
  Dividing the sum by c is a little too loud from 6 channels on. Most games use 4 channels; King of Kings and Erika 8.

## S3: Sunsoft 5B [Sunsoft 5B audio]
- **S3.1** Only Gimmick! uses it. It is a relative of the YM2149. The page was read later and agrees with all that
  stands here.
- **S3.2** Write `$C000-$DFFF`: bits 3-0 number of a register; if bits 7-4 are not 0 the next values are ignored. Write
  `$E000-$FFFF`: value.

| Register | |
|---|---|
| 0/1, 2/3, 4/5 | period of channel A, B, C: 8 low bits, 4 high bits |
| 6 | period of the noise, 5 bits |
| 7 | bits 2-0: 1 = no tone in C, B, A; bits 5-3: 1 = no noise |
| 8, 9, 10 | bits 3-0 volume of A, B, C; bit 4: volume from the envelope |
| 11/12 | period of the envelope, 16 bits |
| 13 | shape: bit 3 goes on, 2 begins upwards, 1 changes direction, 0 holds. A write starts it again |
- **S3.3** Tone: the output turns over every 16 x period clocks: clock / (32 x period). Period 0 is like 1. Noise: 17
  bits, bits 16 and 13 fed back (counted from 0), one step every 32 x period clocks. Envelope: 32 levels, one every
  16 x period clocks. A shorter period counts at once: the long one does not go to its end first. Nothing stands
  still while it cannot be heard. [phase_5b.s of nes-audio-tests, which says what a real one does]
- **S3.4** A channel is on if (tone OR tone off) AND (noise OR noise off); then its level goes out. Level: 5 bits, 1.5
  dB each; volume v of 4 bits is level 2v + 1, 0 is silence. The three are added. It is much louder than the console and
  its amplifier distorts.
- **S3.5** Shapes with bit 3 = 0: one ramp (bit 2 = 1 up, 0 down), then 0. With bit 3 = 1: bit 0 = 0 repeats (bit 1:
  turning round each time); bit 0 = 1: one ramp, then holds its last level, or the opposite one if bit 1 = 1.
- **S3.6** Levels 0 and 1 of the 32 are both silent. Volume 12, level 25, is 1.3 dB below a pulse of the console at full
  volume (S0.2), so level 31 is 7.7 dB above it [calc].

## S4: MMC5 [MMC5 audio]
- **S4.1** Two pulse channels like those of the console (`apu.md`), and a converter.

| Address | |
|---|---|
| `$5000`, `$5004` | as `$4000`: duty, hold, constant volume, volume |
| `$5002`, `$5003`; `$5006`, `$5007` | as `$4002`, `$4003` |
| `$5001`, `$5005` | nothing: no sweep |
| `$5010` w | bit 0: 0 by writing, 1 by reading; bit 7: interrupt on |
| `$5010` r | bit 7: interrupt pending, the read withdraws it; bit 0: 1 = MMC5A |
| `$5011` w | value of the converter, 8 bits |
| `$5015` w, r | bit 0 pulse 1 on, bit 1 pulse 2; r: length not 0, as `$4015` [calc] |
- **S4.2** Different from the console: periods below 8 are not silent. No frame counter: envelope and length are both
  stepped every 7424 clocks (241.08 Hz on NTSC; read from a picture of the chip, not measured). So notes are half as
  long.
- **S4.3** Length table, for `$5003` bits 7-3 = 0 to 31; the same numbers as in the console [calc]: `0A FE 14 02 28 04
  50 06 A0 08 3C 0A 0E 0C 1A 0E 0C 10 18 12 30 14 60 16 C0 18 48 1A 10 1C 20 1E`. **[E]** has half of these numbers
  counted at 120 Hz: the same time.
- **S4.4** Writing `$5003`/`$5007` starts envelope and phase again. Duty as in the console, and all outputs upside down
  against it. E calls the duty "inverse" (87.5, 75, 50, 25 % high): the same seen from the other side.
- **S4.5** Converter, written: a value other than 0 goes out at once. **0 changes nothing** and sets the interrupt flag.
  Mode 1: every read of `$8000-$BFFF` does the same with the byte that is read; then `$5011` is ignored **[E]**. /IRQ
  low while flag and bit 7 are set [calc].
- **S4.6** Voltage: 0.1 + 0.4 x value / 255 of the supply, no load. At power on `$EF` or `$FF` was seen. As loud as the
  console's converter for the same number, upside down; with the eighth bit twice as loud.
- **S4.7** Reset (M2 standing still) clears the interrupt flag, not `$5015`. Only Shin 4 Nin Uchi Mahjong uses the
  converter; Just Breed and Metal Slader Glory use the pulses **[E]**.

## S5: VRC7 [VRC7; VRC7 audio; E; YM2413 notes]
"YM2413 notes" are the "YM2413 Reverse Engineering Notes" of 2015 to 2017 on smspower.org: measurements and pictures of
the chip that the VRC7 is a relative of. "Manual" is the YM2413 application manual there.

- **S5.1** Only Lagrange Point (the board of Tiny Toon Adventures 2 has no resonator). Six channels of two operators,
  FM, a relative of Yamaha's YM2413. `$9010` number, `$9030` value. `$E000` bit 6 = 1: silence;
  the registers of the sound are cleared, and writes to them do nothing meanwhile.

| Register **[E]** | |
|---|---|
| `$10-$15` | frequency f, low 8 bits |
| `$20-$25` | bit 5 sustain [mem]; bit 4 key on; bits 3-1 octave o; bit 0 frequency bit 8 |
| `$30-$35` | bits 7-4 instrument (0: own), bits 3-0 volume, 0 loudest, 3 dB each |
| `$00` modulator, `$01` carrier | bits 7 tremolo, 6 vibrato, 5 holds sustain level, 4 scales rates, 3-0 multiplier |
| `$02` | bits 7-6 key scaling of level, modulator; 5-0 level of the modulator, 0.75 dB each |
| `$03` | bits 7-6 key scaling of level, carrier (E: unused); 4 carrier, 3 modulator: half sine; 2-0 feedback |
| `$04` modulator, `$05` carrier | bits 7-4 attack, 3-0 decay |
| `$06` modulator, `$07` carrier | bits 7-4 sustain level, 3-0 release |
- **S5.2** Frequency = 49716 x f / 2^(19 - o) Hz: a sample every 72 periods of a resonator of 3.58 MHz on the board
  [mem]; E writes 49722. The resonator is not the clock of the console, so the pitch is the same on PAL [calc].
- **S5.3** Tremolo 4.3 dB, vibrato 14 cent deep by E, who compares with the OPL2. Notes and manual: tremolo 210 places
  of 64 samples, 3.7 Hz, up to 13 steps of S5.8, 4.8 dB. Vibrato 8 places of 1024 samples, 6.1 Hz: f changes by 0, 1/2,
  1, 1/2, 0, -1/2, -1, -1/2 times its upper three bits (f / 64), 14 cent.
- **S5.4** Instruments, registers 0-7, as they were read out of the chip in its test mode [VRC7 audio]. The older
  tables, E's too, were made by ear.

| | | | |
|---|---|---|---|
| 1 `03 21 05 06 E8 81 42 27` | 2 `13 41 14 0D D8 F6 23 12` | 3 `11 11 08 08 FA B2 20 12` |
| 4 `31 61 0C 07 A8 64 61 27` | 5 `32 21 1E 06 E1 76 01 28` | 6 `02 01 06 00 A3 E2 F4 F4` |
| 7 `21 61 1D 07 82 81 11 07` | 8 `23 21 22 17 A2 72 01 17` | 9 `35 11 25 00 40 73 72 01` |
| 10 `B5 01 0F 0F A8 A5 51 02` | 11 `17 C1 24 07 F8 F8 22 12` | 12 `71 23 11 06 65 74 18 16` |
| 13 `01 02 D3 05 C9 95 03 02` | 14 `61 63 0C 00 94 C0 33 F6` | 15 `21 72 0D 00 C1 D5 56 06` |
- **S5.5** One sample of all six channels takes 72 periods of the resonator, which are 36 clocks of an NTSC console.
  Multiplier: 1/2, 1 to 10, 10, 12, 12, 15, 15. The waiting times between two writes (6 and 42 clocks [VRC7 audio]) do
  not matter here.
- **S5.6** An operator: 1024 places in a wave; the logarithm of a quarter of a sine in 256 places, in units of 1/256
  octave, plus the attenuation, 16 units for each step of S5.8; then back by a table of 256 powers of 2. [YM2413 notes]
  The second operator gets the output of the first one, which bends it by up to 4 waves, **one sample late**. Feedback
  1-7: the sum of the last two outputs, from 1/16 wave to 4 waves [manual].
- **S5.7** A half sine (`$03`) is 0 where the sine is negative.
- **S5.8** Envelope: 7 bits, 0 loudest, 3/8 dB each; from 124 up the operator is silent. Speed: R = 4 x the register +
  K, at most 63, register 0: stands still. K = octave x 2 + frequency bit 8, a quarter of it without bit 4 of `$00`,
  `$01`. Falling: every 2^(13 - R / 4) samples a step or none, by a rhythm of 8 places: R mod 4 = 0: 4 of 8, 1: 5, 2: 6,
  3: 7. From R = 52 up more than one step; R 60 and above: 2 in each sample. Attack: the same times, and each step takes
  away 1/16 of what is left and 1 (from R = 48 up a larger part); R 60 and above: at once. Manual: R = 16: attack 216.27
  ms, decay 2616 ms; the rule gives 10753 samples = 216.3 ms.
- **S5.9** Key on while nothing sounds, or while a sound still goes on: it is first damped at speed 12, then the wave
  begins at place 0 and the attack at level 127. Decay until the upper 4 bits are the sustain level; then it stands
  still, or without bit 5 of `$00`, `$01` falls with the release speed. Key off: only the second operator goes on to
  release: speed 5 with the sustain bit of `$20`, else the register with bit 5, else 7. The first operator has no
  release.
- **S5.10** Key scaling of level (`$02`, `$03` bits 7-6): a table by the upper 4 bits of f: 0, 48, 64, 74, 80, 86, 90,
  94, 96, 100, 102, 104, 106, 108, 110, 112, less 16 x (7 - octave), at least 0, in steps of S5.8; then 0, 1/4, 1/2 or
  all of it: 0, 1.5, 3, 6 dB for an octave.
- **S5.11** Loudness: the instrument `22 21 20 07 F0 F0 0F 0F` is nearly a square wave, and at full volume 11 dB louder
  than a square wave of the console (S0.2). The six outputs take turns in the converter, 9 bits each.

# Open
Roughly sorted by how many games depend on it. "We do" holds until somebody knows.

- **O1. Pages that were not read.** Mappers 70, 77-79, 86-88, 92, 94-96, 112, 113, 140, 152, 154, 180, 206, 232, 240,
  241, 246. All facts with
  [mem] should be compared with them. We do: what stands here; [mem] last, and each one tried with its game.
- **O2. The amplifiers of 5B and VRC7** bend loud sums; nobody gives numbers. We do: straight, as loud as S0.2 says. And
  the first operator of the VRC7: whether it is damped as well before a new note (S5.9). We do: yes.
- **O3. When is a wish to reload lost on the MMC3 (M4.17)?** Nobody names a clock. We do: never; `$C001` = counter 0 and
  reload.
- **O4. Delays of relatives of the MMC3.** TC0690: "about 4 clocks"; MC-ACC: start of the divider, 4 dots. We do: 4
  clocks; MC-ACC as Sharp. (The MMC6 was a question here, too: M4.23.)
- **O5. RAMBO-1.** PRG mode 1 (M64.2); the delay of the interrupt, which the page gives as 2 falls of M2, as 1 clock
  more and as 4 clocks; bit 0 on reload against E's N + 2. We do: the wiki's order of R6 and R7, 2 falls of M2, 1 clock
  in clock mode. Klax and Skull & Crossbones are the test.
- **O6. What clock counters do after they have come, and while their interrupt is off.** LZ93D50 after 0; FME-7 with bit
  7 = 1, bit 0 = 0. We do: LZ93D50 goes on to `$FFFF`; FME-7 remembers nothing while bit 0 = 0.
- **O7. Mirroring values with words that contradict each other.** SS 88006 (M18.3), Namco 340 (M210.1), UNROM 512
  submapper 3, CPROM. We do: SS 88006 0 HM, 1 VM, 2 1A, 3 1B; Namco 340 as its page (M210.1); the other two as
  written there. One game each settles it.
- **O8. Mapper 105.** The switches are not in the file. We do: 6:14 minutes, as in the contest.
- **O9. Mapper 90.** Interrupt sources and the larger boards. We do: leave it out.
- **O10. Files that do not fit their header.** Too short; PRG size 0. We do: refuse PRG 0; fill a short file with `$FF`
  [not a fact]; ignore what is behind the last part that is named.
- **O11. ROMs whose size is not a power of two.** Board by board: missing chips are open bus, missing address lines
  repeat. We do: repeat the last power of two that fits, except in 228.
- **O12. Which 8K of SOROM and SZROM has the battery.** The second chip (M1.15); that the first one is bank 0 is our
  guess. And old files do not say that there is more than 8K: then only the first 8K are kept, and these games lose what
  they save. We do: as written here; a file with an NES 2.0 header is right.
- **O13. EEPROM.** How long one is busy with writing. We do: no time at all (M16.8).
- **O14. Namco 163.** Output before or after the sum; order of the channels; whether a stopped sound unit keeps its last
  value. We do: after the sum, from 8 down, output 0.
- **O15. `$2007` with sprites 8x16 on the MMC5 while the picture is off.** One sentence: the set that was written last;
  another: with both bits of `$2001` at 0 the chip behaves as with 8x8, so set A. We do: the set written last.
- **O16. PRG-RAM after power on** (MMC1B on, MMC3, VRC4, FME-7 and others not told), **and which iNES files have RAM**
  (2.20). We do: on after power on for 1 and 4, off where a register has to open it; 8K for every iNES file of a board
  that can have it, with 4 from the first write on (2.20).
- **O17. PAL.** No page says anything about other dividers on PAL. We do: everything that counts clocks counts clocks,
  and the filter of M4.7 counts M2, at 3.2 dots for each clock.
- **O18. The MMC5's length counter and frame on PAL, and its real rate.** 7424 clocks are read from a picture of the
  chip. We do: 7424.
- **O19. Bus conflicts with submapper 0 and in old files: 2, 3, 7, 11.** The pages advise none for 2, 7 and 11 and say
  nothing for 3. We do: 3 with conflicts (Cybernoid needs them [mem]), the others without.
