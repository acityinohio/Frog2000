# The picture chip of the Game Boy and Game Boy Color: fact sheet

Registers, modes, interrupts of the picture chip, the locks on video memory and OAM, how a line is drawn dot by dot,
window, objects, palettes, priorities, and what the screen shows. In our own words, from descriptions of the hardware,
from test programs (their text, comments and expected results) and from results that people recorded on consoles. No
source of an emulator was read for it.

**The machines.** DMG: CPU revision C, for games without the CGB flag. The pictures that Mealybug calls "DMG blob" come out
with the same rules as those of revision C in AGE. Revision B differs in what 11.14 says. CGB: revision E, for games with the flag.
Most recorded numbers come from a revision D. Where B, C, D and E differ it is said; the list is in 2.12.

## How to read it

Each fact has a number, a mark and a source. Numbers never change. Addresses and bytes are hexadecimal; counts of
dots, M-cycles, lines and pixels are decimal. `On` points to question n in the last chapter. "Object" is what others
call sprite. `/` in a formula is a division without rest, AND works on bits, `SCX AND 7` is always called **s**.

| Mark | Meaning |
|---|---|
| M | measured: a test program proves it and passes on consoles, or its result was recorded on one |
| D | a document says it |
| C | computed or concluded here, from the facts named |
| ? | documents disagree, or nobody tried it: see "Open" |

A `+` behind M means: also run in our own small checker (chapter 16), which gives the same result.

| Short | Document |
|---|---|
| P name | Pan Docs, page name (gbdev) |
| T n | Antonio Nino Diaz, The Cycle-Accurate Game Boy Docs, section n. Says itself that it can be wrong |
| K | Kevin Horton, notes on the picture chip, measured with a logic analyser on a Super Game Boy (copy at gist 3730564) |
| me: name | Mooneye Test Suite. Names with -GS pass on DMG, MGB, SGB and fail on the CGB, and that is a fact too |
| mi: name | GBMicrotest, made on a DMG; some files have comments from a GBA SP |
| ag: name | AGE test roms (github c-sp/age-test-roms, MIT). Only the tests. Tried on DMG C, CGB B, C, E, with photos |
| an: name | gbc-hw-tests of Antonio Nino Diaz. Each test has the bytes it left on a GB, GBP, GBC (revision D), GBA, GBA SP |
| mb: name | Mealybug Tearoom tests. **Their expected pictures are screenshots of the author's own emulator**; he believes them right, and photos of consoles lie beside them. "M" here means: the picture, and nothing in the photos against it |
| mb: text | the author's description of LCDC and SCY that lies beside these tests |
| wv | windesync-validate of nitro2k01 (github nitro2k01/little-things-gb): text, test, and its picture taken from the signals of a real Super Game Boy |
| sa: name | SameSuite |
| ca | cgb-acid2, dmg-acid2, cgb-acid-hell (Matt Currie), with reference pictures |
| mt: name | MagenTests |

---

## 1. Registers and memory

| No. | | Fact | Source |
|---|---|---|---|
| 1.1 | D | Video memory 8000-9FFF: tiles at 8000-97FF (384 tiles of 16 bytes), two maps of 32 x 32 bytes at 9800 and 9C00. The CGB has two banks of it; bank 1 holds 384 more tiles and, at the places of the maps, the attributes | P Tile Data, Tile Maps |
| 1.2 | D | A tile has 8 rows of 2 bytes. First byte: bit 0 of the colour number (plane 0); second byte: bit 1 (plane 1). Bit 7 is the left pixel | P Tile Data |
| 1.3 | D | Tile n of background and window lies at 8000 + 16n if LCDC.4 = 1, at 9000 + 16 x (n as a signed number) if LCDC.4 = 0. Objects always use 8000 + 16n | P Tile Data |
| 1.4 | D | OAM FE00-FE9F: 40 objects of 4 bytes: Y + 16, X + 8, tile, attributes | P OAM |
| 1.5 | M+ | The registers, next table. Bits that do not exist read 1 | P LCDC, STAT; me: bits/unused_hwio-GS |

| Address | Name | Bits | Notes |
|---|---|---|---|
| FF40 | LCDC | RW | 7 LCD on; 6 map of the window (1 = 9C00); 5 window on; 4 tiles of background and window (1 = 8000); 3 map of the background (1 = 9C00); 2 objects 8 x 16; 1 objects on; 0 background and window on (DMG), priority (CGB), 12.5. Never locked |
| FF41 | STAT | 6-3 RW, 2-0 R, 7 reads 1 | interrupt sources: 6 LY = LYC, 5 mode 2, 4 mode 1, 3 mode 0. Bit 2: LY = LYC now. Bits 1-0: mode |
| FF42, FF43 | SCY, SCX | RW | upper left corner of the screen in the 256 x 256 map, wraps round |
| FF44 | LY | R | line. Writes do nothing |
| FF45 | LYC | RW | |
| FF47 | BGP | RW | DMG: shade of colour numbers 0 to 3 in bits 1-0, 3-2, 5-4, 7-6. 0 white, 3 black |
| FF48, FF49 | OBP0, OBP1 | RW | the same for objects; colour 0 is never used |
| FF4A, FF4B | WY, WX | RW | window: upper left corner is at line WY, pixel WX - 7 |
| FF4F | VBK | 0 RW | CGB: bank of video memory for the processor. Others read 1 |
| FF68, FF6A | BGPI, OBPI | 7, 5-0 RW | CGB: address in palette memory; bit 7: count up after each write. Bit 6 reads 1 |
| FF69, FF6B | BGPD, OBPD | RW | CGB: palette memory, 64 bytes each: 8 palettes of 4 colours of 2 bytes, low byte first; red bits 4-0, green 9-5, blue 14-10. Bit 15 is kept and ignored |
| FF6C | OPRI | 0 RW | CGB: 1 = objects ordered as on the DMG. Set by the boot program; later writes: `machine.md` O7 |

| No. | | Fact | Source |
|---|---|---|---|
| 1.6 | M | BGPI and OBPI count up after every write to the data register with bit 7 set, also if the write is lost in mode 3. A read never counts | sa: ppu/blocking_bgpi_increase; P Palettes |
| 1.7 | D | Values when a game starts: `machine.md` chapter 3. In short LCDC 91, STAT 85 (DMG), SCY SCX WY WX 00, BGP FC. On the CGB all background colours are white, object colours are random | P Power Up, Palettes; me: boot_hwio-* |
| 1.8 | M+ | DMG at address 0100: line 153, dot 400 (`machine.md` 1.8) | mi: poweron_* |

## 2. Time: what "dot d" and "M-cycle c" mean here

| No. | | Fact | Source |
|---|---|---|---|
| 2.1 | D | A dot is 1/4,194,304 s in both speeds. A line has **456 dots**, a picture **154 lines**, so 70,224 dots, 59.73 pictures a second. Lines 0 to 143 are drawn, 144 to 153 are VBlank. Nothing makes a line longer or shorter but 2.4 | P Rendering; an: lcd/vertical_refresh_clocks; me: intr_1_2_timing-GS |
| 2.2 | C+ | **M-cycle c of a line.** A line is 114 M-cycles, c = 0 to 113, dots 4c to 4c + 3. **c = 0 is the first M-cycle in which a read of LY gives the new number.** All "dot d" in this sheet are counted so. Others begin the line 4 dots later (where mode 2 is seen), for instance T and the comments in ag: | |
| 2.3 | C+ | **An event at dot d shows in every read whose M-cycle has d or comes later.** A read in M-cycle c gives the state after dot 4c + 3. A write in M-cycle c comes after that, except for the registers of chapter 11, which can count some dots earlier or later | all tests of chapter 16 |
| 2.4 | M+ | **Switching on.** Let k count M-cycles from the one that writes LCDC with bit 7 = 1 (k = 0). Line 0 of this first picture, called **line 0\***, is different (chapter 4) and short: **line 1 begins at k = 113**, line n at k = 114n - 1. To have one dot count for everything: in line 0\* let c = k + 1, so that after the M-cycle of the write the chip has just done dot 7 | me: lcdon_timing-GS; mi: poweron_ly_*, lcdon_to_ly*; ag: ly |
| 2.5 | M+ | **Double speed**, LCD switched on in double speed: an M-cycle has 2 dots, a line 228 M-cycles, c' = 0 to 227, again c' = 0 is the first read of the new LY. **A read in c' gives the state after dot 2c' + 2.** Line 1 begins at k = 226 (after the M-cycle of the write the chip has done dot 6) | ag: ly, stat-mode-ds, oam-read, vram-read (double speed halves), m3-bg-*-ds |
| 2.6 | C+ | All three sets of numbers (DMG, CGB normal, CGB double) come out of **one** list of events in dots, 3.9. That is the best way to build it | |
| 2.7 | M+ | **The speed is switched while the LCD is on:** the picture goes on. From the M-cycle that fetches STOP to the next fetch are 65,547 dots to double speed and 131,078 back (`cpu.md` 11.10). Together that is 1 more than a multiple of 4, so after each pair of switches the M-cycles lie **one dot later** against the picture than before, and 2.3 must be read as "the state after the dots that are done". With these two numbers every test below passes; with 65,546 and 131,079, as `machine.md` 10.9 splits the same sum, or 65,545 and 131,080, the first three fail | ag: lcd-align-ly-cgbBC, -cgbE, speed-switch/spsw-mode0; all an: *_gbc_mode, which switch with the LCD on |
| 2.8 | M+ | **LY read in the middle of its change gives (old AND new).** It needs one of the shifted positions of 2.7. Rule for D, E in normal speed: if the last dot done is exactly dot 2 of lines 1 to 153, the read gives (n - 1) AND n, from dot 3 on n. In double speed: dot 1, from dot 2 on n. B, C in normal speed: dots 1 and 2. Example: 7F to 80 reads 00 | ag: lcd-align-ly-*; an: ly_equals_lyc/alt_ly_timings_gbc_mode and ly_timings_*_gbc_mode; T 8.9.3 (his table for normal speed shows it in every line because his test had switched the speed twice) |
| 2.9 | C | In the positions of 2.4 and 2.5, so for nearly all games, 2.8 never happens | |
| 2.10 | C | Reason for the half steps in 2.5 and 2.8: the processor of the CGB has a clock of 8 MHz, so in double speed an M-cycle can begin in the middle of a dot. Nothing in this sheet needs more than the whole dots given | |
| 2.11 | C+ | HALT. DMG: a sleeping processor looks at IF two dots before the end of the M-cycle, so it sees events up to dot 4c + 1. CGB: it sees what a running one sees, and then needs one M-cycle more. Both for all sources of the picture chip and both speeds. This also answers O3 of `cpu.md`: with "one more" for mode 0 and mode 2, too, the checker passes and fails the tests of me: exactly as a CGB does | mi: int_hblank_halt_scx*, int_oam_halt_*; an: interrupts/lcd_irq_delay_timer_halt_*, int_timing_halt_*; me: intr_2_*, hblank_ly_scx_timing-GS |

2.12. Where the CGB revisions differ:

| What | B, C | D | E (we take this) | Fact |
|---|---|---|---|---|
| LY in line 153, normal speed | 99 only in c = 0 | 99 in c = 0, 1 | as D | 3.4 |
| STAT in c = 0 of line 0, normal speed | mode 0 | mode 1 | mode 1 | 3.5 |
| LY in a shifted position | AND for 2 dots | 1 dot | 1 dot | 2.8 |
| OAM read, end of mode 3, normal speed | with STAT | ? | 1 dot later | 6.5 |
| OAM read, begin of the line, double speed | from c' = 1 | ? | from c' = 0 | 6.5 |
| BGP, OBP written in mode 3 (DMG games only) | dot 2 | dot 1 | dot 1 | 11.2 |
| SCY for the two planes of a tile | read for each | one value for both | as D | 11.6 |
| LCDC.4 from 1 to 0 in the dot of a tile read | tile number comes as data | other byte | as B, C | 11.10 |

## 3. LY, LY = LYC and the mode, M-cycle by M-cycle

"cmp" is the number that LYC is compared with; "-" means: with nothing, STAT bit 2 is 0. x is the length of mode 3 above
172 (chapter 7), for the tables 0 to 3.

**3.1. DMG** (M+; me: lcdon_timing-GS, intr_2_*, intr_1_2_timing-GS; mi: poweron_*, lcdon_to_*, line_*, stat_*; ag: ly,
stat-mode -dmgC-cgbBC; an: lcd_frame_timings/* real_gb)

| Line | c | LY | mode | cmp |
|---|---|---|---|---|
| 0\* (after switching on) | 2 to 20 | 0 | **0** | 0 |
| | 21 to 63 | 0 | 3 | 0 |
| | 64 to 113 | 0 | 0 | 0 |
| 1 to 143 | 0 | n | **0** | **-** |
| | 1 to 20 | n | 2 | n |
| | 21 to 63 | n | 3 | n |
| | 64 to 113 | n | 0 | n |
| 144 | 0 | 144 | **0** | - |
| | 1 to 113 | 144 | 1 | 144 |
| 145 to 152 | 0 | n | 1 | - |
| | 1 to 113 | n | 1 | n |
| 153 | 0 | **153** | 1 | - |
| | 1 | **0** | 1 | 153 |
| | 2 | 0 | 1 | - |
| | 3 to 113 | 0 | 1 | 0 |
| 0 | 0 | 0 | **0** | 0 |
| | 1 to 20, 21 to 63, 64 to 113 | 0 | 2, 3, 0 | 0 |

**3.2. CGB E, normal speed** (M+; ag: ly-cgbE, -ncmE, stat-mode-cgbE, -ncmE; an: lcd_frame_timings/* real_gbc). Lines that
are missing here are as on the DMG.

| Line | c | LY | mode | cmp |
|---|---|---|---|---|
| 1 to 143 | 0 | n | 0 | **n - 1** |
| 144 | 0 | 144 | 0 | 143 |
| 145 to 152 | 0 | n | 1 | n - 1 |
| 153 | 0 | 153 | 1 | 152 |
| | 1 | **153** | 1 | 153 |
| | 2 | **0** | 1 | **153** |
| | 3 to 113 | 0 | 1 | 0 |
| 0 | 0 | 0 | **1** | 0 |

**3.3. CGB, double speed** (M+; ag: ly, stat-mode-ds-cgbBCE; an: *_gbc_mode, real_gbc; the same for B, C, D, E)

| Line | c' | LY | mode | cmp |
|---|---|---|---|---|
| 0\* | k = 1 to 39 | 0 | 0 | 0 |
| | k = 40 to 125 | 0 | 3 | 0 |
| | k = 126 to 225 | 0 | 0 | 0 |
| 1 to 143 | 0 | n | 0 | n - 1 |
| | 1 to 40 | n | 2 | n |
| | 41 to 126 | n | 3 | n |
| | 127 to 227 | n | 0 | n |
| 144 | 0 | 144 | 0 | 143 |
| | 1 to 227 | 144 | 1 | 144 |
| 145 to 152 | 0; 1 to 227 | n | 1 | n - 1; n |
| 153 | 0 | 153 | 1 | 152 |
| | 1, 2 | 153 | 1 | 153 |
| | 3, 4 | **0** | 1 | 153 |
| | 5 to 227 | 0 | 1 | 0 |
| 0 | 0 | 0 | 1 | 0 |
| | 1 to 40, 41 to 126, 127 to 227 | 0 | 2, 3, 0 | 0 |

With x: double speed is finer: mode 0 is seen from c' = 127 for x = 0, 128 for 1 and 2, 129 for 3 and 4, 130 for 5 and 6,
131 for 7. In normal speed c = 64 for x = 0 to 3, 65 for 4 to 7. In general: the first M-cycle that has done dot 256 + x.

| No. | | Fact | Source |
|---|---|---|---|
| 3.4 | M+ | CGB B and C in normal speed: line 153 reads 153 only in c = 0, then 0, as the DMG | ag: ly-dmgC-cgbBC, -ncmBC |
| 3.5 | M+ | CGB B and C in normal speed: line 0, c = 0 reads mode 0, as the DMG | ag: stat-mode-dmgC-cgbBC, -ncmBC |
| 3.6 | C | 3.4, 3.5 and 2.8 together look as if B and C in normal speed give the AND of two dots, 4c + 3 and 4c + 4 | |
| 3.7 | M+ | STAT bit 2 is set exactly while LYC = cmp. Writing LYC compares anew at once; the M-cycle behind the write shows the result | me: stat_lyc_onoff; mi: line_153_lyc*, lyc* |
| 3.8 | M+ | The flag and its interrupt always go together (5.5) | an: ly_equals_lyc/stat_timings_*, if_timings_* |

**3.9. The events in dots.** (C+: this list and 2.2 to 2.8 give every table above and every test of chapter 16. Where
the tests leave room, the room is given in brackets.)

| Dot | Lines | What | DMG | CGB |
|---|---|---|---|---|
| 2 | all | LY = n; cmp = "-" (DMG) or n - 1 (CGB) | 0 to 3 | 2 |
| 2 | 0 | mode (LY is 0 already) | becomes 0 | stays 1 |
| 2 | 0 to 143 | OAM closes for reads | yes | reads and writes (B, C in double speed: dot 3 or 4) |
| 2 | 1 to 144 | interrupt source "mode 2" on, until before dot 6 (O3) | 2, 3 | 2 |
| 4 | 0 | the same for line 0 | same | same |
| 4 | 0 to 143 | mode 2; cmp = n; OAM closed for writes, too | same | same |
| 4 | 144 | mode 1, IF bit 0, source "mode 1" on | same | same |
| 4 | 145 to 153 | cmp = n | same | same |
| 4 | 0 | source "mode 1" off | same | same |
| 4 | 153 | LY = 0 | yes | see 7, 8 |
| 7 | 153 | LY = 0 | | double speed; B, C |
| 8 | 153 | | cmp = "-" | LY = 0: normal speed, D and E |
| 12 | 153 | cmp = 0 | same | same |
| 80 | 0 to 143 | video memory closes for reads; OAM opens for writes | both (80 to 83) | neither |
| 84 | 0 to 143 | mode 3; everything closed | same | same; video memory reads: 6.3 |
| 256 + x | 0 to 143 | mode 0; everything open | same | same |
| 257 + x | 0 to 143 | source "mode 0" on, until dot 4 of the next line (O3) | same | same; in double speed 256 + x |

## 4. LCD off and on

| No. | | Fact | Source |
|---|---|---|---|
| 4.1 | D | LCDC.7 = 0: the chip stops at once. LY reads 0, mode 0, all memory is open, no interrupts. Nintendo allows it only in VBlank, because the last line can burn in | P LCDC |
| 4.2 | M+ | While off, STAT bit 2 keeps the value it had when the LCD went off, and a new LYC does not change it. The interrupt line (5.1) stays with it | me: stat_lyc_onoff; mt: ppu_disabled_state for mode 0 |
| 4.3 | M+ | At the moment of switching on LYC is compared with 0. If that makes the line of 5.1 rise, the interrupt comes in the same M-cycle | me: stat_lyc_onoff |
| 4.4 | M+ | **Line 0\***: no mode 2. STAT shows mode 0, and video memory and OAM are open, up to k = 19. Mode 3 begins 2 dots later than in other lines, dot 86, and ends 2 dots later, **dot 258 + x**; its interrupt source at 259 + x (double speed 258 + x) | me: lcdon_timing-GS, lcdon_write_timing-GS; mi: int_hblank_*_scx*, poweron_stat_*; ag: stat-mode*, stat-int |
| 4.5 | M+ | Table for line 0\* (k, normal speed / double): STAT mode 3 from 20 / 40; mode 0 from 63 / 126 (x = 0) | the same |
| 4.6 | C | Line 0\* has no search for objects, so it can have none. Nobody has looked: O2 | |
| 4.7 | M+ | DMG and CGB have the same numbers in 4.4 and 4.5, and the same speed rule as everywhere | ag: the same |
| 4.8 | D | LCDC.7 = 0 written in the very M-cycle in which an IF bit of this chip rises: the bit is set. One M-cycle earlier: it is not. That is 2.3 again | T 8.2, marked there as not tested |

## 5. The STAT interrupt and VBlank

| No. | | Fact | Source |
|---|---|---|---|
| 5.1 | M+ | There is one line: the OR of (source AND its enable bit in STAT) for the four sources. **IF bit 1 is set only when this line goes from 0 to 1.** While one source holds it, another one does nothing: "STAT blocking" | me: stat_irq_blocking; P Interrupt Sources |
| 5.2 | M+ | VBlank, IF bit 0, has nothing to do with it: dot 4 of line 144, in every picture, also if STAT bit 4 is set | me: vblank_stat_intr-GS; mi: vblank*; an: mode1/* |
| 5.3 | M+ | **Source mode 2** is a short pulse, not the whole mode: from dot 2 in lines 1 to 143 and in **line 144** too; from dot 4 in line 0; none in 145 to 153 (O26). So a running processor sees IF already in c = 0, in line 0 in c = 1. In line 144 it comes one M-cycle before VBlank | me: intr_2_0_timing, intr_1_2_timing-GS, vblank_stat_intr-GS; mi: oam_int_*, int_oam_*; an: mode2/timings_mode2int_*; ag: stat-int |
| 5.4 | C | Its end (before dot 6) and the end of source mode 0 (dot 4) are chosen from a range in which all tests pass (O3). What matters: mode 0 and the mode 2 of the next line touch, so **with both enabled the mode 2 interrupt does not come**. Nor does mode 1 after mode 0 | me: stat_irq_blocking; O3 |
| 5.5 | M+ | **Source LY = LYC** is STAT bit 2: dot 4 of the line, c = 1. LYC = 0: dot 12 of line **153**, c = 3, and not again in line 0. LYC = 153: dot 4 of line 153 | mi: int_lyc_*, line_153_*; an: ly_equals_lyc/if_timings_* |
| 5.6 | C | LYC = n and mode 2 both enabled: one interrupt at dot 2, the pulse reaches into the other source | 5.1, 5.3, 5.5 |
| 5.7 | M+ | **Source mode 1** from dot 4 of line 144 to dot 4 of line 0 | mi: vblank_int_*; an: mode1/timings_mode1int_* |
| 5.8 | M+ | **Source mode 0** one dot after STAT shows it: 257 + x. In double speed in the same M-cycle as STAT | mi: hblank_int_scx*, int_hblank_*; me: hblank_ly_scx_timing-GS; ag: stat-int (both speeds) |
| 5.9 | C | LYC = 144 and source mode 1 come in the same dot: one rise. VBlank comes in the same M-cycle and is served first (bit 0 before bit 1, `cpu.md` 8) | 5.1, 3.9 |

**When each source is seen,** first M-cycle with the bit in IF (C+, from 3.9 and 2.11). "Runs": a running processor, or a
read of IF. "HALT": the last M-cycle of the sleep; the dispatch begins with the next one (`cpu.md` 9.10 to 9.12).

| Source | Line | DMG runs | DMG HALT | CGB runs | CGB HALT | double, runs, c' | double, HALT, c' |
|---|---|---|---|---|---|---|---|
| mode 2 | 1 to 144 | 0 | 1 | 0 | 1 | 0 | 1 |
| mode 2 | 0 | 1 | 1 | 1 | 2 | 1 | 2 |
| LY = LYC | 1 to 153 | 1 | 1 | 1 | 2 | 1 | 2 |
| LY = LYC, LYC = 0 | 153 | 3 | 3 | 3 | 4 | 5 | 6 |
| mode 1, VBlank | 144 | 1 | 1 | 1 | 2 | 1 | 2 |
| mode 0, x = 0 | 0 to 143 | 64 | 64 | 64 | 65 | 127 | 128 |

5.10. First M-cycle in which the mode 0 bit is in IF (for a read of IF and for a running processor; M+), no window, no
objects. "HALT" is the M-cycle in which the processor wakes; CGB: add 1 to "running".

| s | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| STAT shows mode 0, c | 64 | 64 | 64 | 64 | 65 | 65 | 65 | 65 |
| running, c | 64 | 64 | 64 | 65 | 65 | 65 | 65 | 66 |
| HALT on the DMG, c | 64 | 65 | 65 | 65 | 65 | 66 | 66 | 66 |
| line 0\*: running, k | 63 | 64 | 64 | 64 | 64 | 65 | 65 | 65 |
| line 0\*: HALT on the DMG, k | 64 | 64 | 64 | 65 | 65 | 65 | 65 | 66 |
| double speed, STAT and running, c' | 127 | 128 | 128 | 129 | 129 | 130 | 130 | 131 |

| No. | | Fact | Source |
|---|---|---|---|
| 5.11 | M+ | **DMG only: a write to STAT, whatever value, acts for a moment as if FF were written.** If one of the sources is active just then and the line of 5.1 was low, IF bit 1 is set. So it happens in mode 0, in mode 1, while LY = LYC, and in the pulse of 5.3; not in mode 3, not in the rest of mode 2 | mi: stat_write_glitch_l0_*, l1_*, l143_*, l154_*; P STAT |
| 5.12 | ? | P says for 5.11 "during OAM scan". The tests say no for c = 1 and later: O4 | |
| 5.13 | D | The CGB does not do 5.11, not even with a DMG game. Road Rash and Xerd no Densetsu need it | P STAT |
| 5.14 | M+ | If STAT or LYC is written so that an active source becomes enabled, the line rises at once and IF is set in the M-cycle of the write | me: stat_irq_blocking, stat_lyc_onoff |
| 5.15 | D | Not served is not lost: IF bit 1 stays 1 until it is served or written | P Interrupts |

## 6. When the processor reaches video memory, OAM and palettes

Closed means: reads give FF, writes are lost. c as in 2.2. x = 0 to 3; the end moves with STAT (3.9). In the lines 144 to
153 and with the LCD off everything is open.

**6.1. DMG, lines 0 to 143** (M+; me: lcdon_timing-GS, lcdon_write_timing-GS, intr_2_oam_ok_timing; mi: oam_read_*,
oam_write_*, vram_read_*, vram_write_*; ag: oam-read, vram-read; an: mode2/mode2_oam_timing_*)

| c | STAT | OAM read | OAM write | video read | video write |
|---|---|---|---|---|---|
| 0 | 0 | **closed** | open | open | open |
| 1 to 19 | 2 | closed | closed | open | open |
| 20 | 2 | closed | **open** | **closed** | open |
| 21 to 63 | 3 | closed | closed | closed | closed |
| 64 to 113 | 0 | open | open | open | open |

**6.2. CGB E**

| | normal speed, c | double speed, c' | Source |
|---|---|---|---|
| OAM read closed | 0 to 63, and see 6.5 | 0 to 126 | M+ ag: oam-read-cgbE, -ncmE; an: mode2_oam_timing_*_gbc_mode |
| OAM write closed | 0 to 63, without the holes of the DMG | 0 to 126 | M+ ag: oam-write-cgbBCE, -ncmBCE |
| video read closed | 21 to 63 | 41 to 126 | M+ ag: vram-read-cgbBCE, -ncmBCE; but O16 |
| video write closed | 21 to 63 | 41 to 126 | C: with STAT |
| palette memory closed, read and write | 21 to 63 | 41 to 126 | D P Palettes: mode 3; the edges: O17 |

| No. | | Fact | Source |
|---|---|---|---|
| 6.3 | M+ | Line 0\*, k, normal / double. DMG: all four closed 20 to 62. CGB: OAM read 20 / 40, OAM write 20 / 39, video read **21** / 40 (C: video write 20 / 40); all up to 62 / 125 | me: lcdon_*; ag: oam-*, vram-read |
| 6.4 | M+ | In line 0 after VBlank the same as in 1 to 143 | ag: the same |
| 6.5 | M+ | CGB E, normal speed: an OAM **read** opens one dot later than STAT shows mode 0, 257 + x: with x = 3 or 7 one M-cycle later. In line 0\* with x = 1 or 5. Not on B and C. In double speed E closes OAM for reads from c' = 0, B and C from c' = 1 | ag: oam-read-cgbE against -dmgC-cgbBC |
| 6.6 | D | FEA0-FEFF is closed together with OAM | P Accessing VRAM; `machine.md` 2.8 |
| 6.7 | D | BGP, OBP, SCX, SCY, WX, WY, LCDC are never closed | P Accessing VRAM |
| 6.8 | D | DMA writes OAM in every mode. What the chip then sees: in mode 2 an object that is read during a DMA is as if off the screen, in mode 3 tile and attributes are the word that is being written. Our core does so, and no test decides it: with FF, or with the bytes of OAM, all of them pass as well. Games do it: O27 | P OAM DMA; `machine.md` 7.7 |
| 6.9 | D | STOP in the middle of a picture keeps the locks as they are; then the chip can lack video memory (reads FF) or palettes (black). List in P pixel FIFO. We do not build it | P pixel FIFO, CGB Registers |

## 7. The length of mode 3

Mode 3 is **172 + x** dots, from dot 84 to 256 + x. x is the sum of 7.1 to 7.3.

| No. | | Fact | Source |
|---|---|---|---|
| 7.1 | M+ | **SCX:** + s, all machines. So SCX = 8 is as 0 | me: hblank_ly_scx_timing-GS; mi: hblank_int_scx*; ag: stat-mode* |
| 7.2 | M+ | **Window:** + 6 in every line where it starts (chapter 9), for WX = 1 to 165, wherever it is. WX = 0: + 6 if s = 0, **+ 7 if s > 0**. WX = 166: + 6 on the CGB, **0 on the DMG**. WX = 167 and more: 0 | ag: stat-mode-window-dmgC, -cgbBCE, -ds-cgbBCE (WX 0 to 9 and 162 to 167, each with s = 0 to 7); mb: m3_window_timing, _wx_0 |
| 7.3 | M+ | **Objects.** Take the objects of the line (10.1) in order of X, equal X in order of OAM. X >= 168 costs nothing. For each other one: let t = (X + s) / 8 and p = (X + s) AND 7. The first object with this t costs **11 - min(5, p)**, each further one with the same t costs **6**. X = 0 always counts as p = 0, so 11 | me: intr_2_mode0_timing_sprites: all 105 cases; mi: ppu_spritex_vs_scx: all 153 cases, X 0 to 16 with SCX 0 to 8; ag: stat-mode-sprites, both speeds. Rule also in P Rendering |
| 7.4 | M+ | Objects at the right of the start of the window (X > WX): t and p from X - WX - 1 in place of X + s, and these t are new ones. WX = 0: from X - 1 + s | C; the checker, drawing dot by dot, agrees in 400,000 random lines with 7.1 to 7.5, except WX = 0 with an object at X = 0 (O6) |
| 7.5 | C+ | DMG only, in a line in which 9.16 puts its pixel in: objects with X > WX: let j = X - WX - 1. j < 9: p = j, and all these have the same t = 0. Else p = (j - 1) AND 7, t = (j - 1) / 8 | the same |
| 7.6 | M+ | With LCDC.1 = 0 objects cost nothing on the DMG. On the CGB they cost the same as if on: O13 | DMG mb: m3_lcdc_obj_en_change; CGB P pixel FIFO |
| 7.7 | M+ | Height, colour, flips, priority do not matter. 8 x 16 as 8 x 8 | an: mode2_stat_timing_spr_en_*_8x16, mode3_stat_timing_spr_en_gbc_mode_8x16 |
| 7.8 | C | Most possible: x = 7 + 6 + about 110; P gives 289 dots for mode 3. Shortest 172 | P Rendering |
| 7.9 | ? | P pixel FIFO says: WX = 0 with s > 0 is one dot *shorter*. Three programs say longer. K says + 1 also for s = 0: ag: in double speed says no. And P has an object at X = 0 cost s more if s > 0: mi: ppu_spritex_vs_scx finds 11, as 7.3 | 7.2, 7.3 |

Examples (me: intr_2_mode0_timing_sprites, s = 0; the M-cycles that mode 0 comes later are x / 4): one object at X = 0
to 3: 11, 10, 9, 8 dots, 2 M-cycles; X = 4 to 7: 7, 6, 6, 6 dots, 1 M-cycle; X = 167: 6 dots, 1; X = 168: 0. Ten at X = 0: 65
dots, 16. Two at X = 0 and 8: 22 dots, 5. Ten at 0, 8, 16 ... 72: 110 dots, 27.

## 8. How a line is drawn, dot by dot

The model of this and the next chapters gives all pictures of chapter 16 without one wrong pixel. Words: the *fetcher*
reads tiles; the *background FIFO* holds up to 8 pixels (colour number, on the CGB also the attributes); the *object
FIFO* holds 8 pixels (colour number, palette, priority bits, on the CGB the number in OAM). **X** is a counter of
pixels, starting with 0; a pixel leaves the screen's side at position X - 8.

| No. | | Fact | Source |
|---|---|---|---|
| 8.1 | M+ | **Fetcher.** A fetch has steps f = 0, 1, 2 ... one per dot. The tile number is read at f = 1, plane 0 at f = 3, plane 1 at f = 5. (Each read takes two dots, the second one counts.) From f = 6 on the tile is ready and waits | mb: all m3_* fix these dots; K: 2 dots per access |
| 8.2 | M+ | **Push:** in a dot where the background FIFO is empty and the tile is ready, its 8 pixels go into the FIFO, and the next fetch begins with f = 0 in the same dot. The first of the 8 pixels can leave in the same dot | the same |
| 8.3 | M+ | Order inside a dot: push if possible; compare for the window (9.3); compare for objects (10.6); if nothing stops it and the FIFO is not empty, one pixel leaves; the fetcher makes its step | C+ |
| 8.4 | M+ | **The normal line,** no window, no objects, s = 0. First fetch: dot 82 is f = 0, so reads at 83, 85, 87; push at 88. Its pixels are not shown. Next fetch is the tile of the left edge: reads at 89, 91, 93, push at 96. Pixel i of the screen leaves at dot **96 + i**, the last at 255. Dot 256 is mode 0. (Only the distance to the n of 11.1 is measured: if all pixels came one dot later, all n would be one larger) | mb: m3_bgp_change, m3_scx_*, m3_scy_change |
| 8.5 | M+ | Tile n of the line (n = 0 at the left edge): number at 89 + 8n, plane 0 at 91 + 8n, plane 1 at 93 + 8n, push at 96 + 8n; add all stops that came before. That does not depend on s | the same |
| 8.6 | M+ | **Fine scroll.** At the beginning of the line, before the first pixel counts, pixels leave the FIFO without moving X, until s of them are gone. s is looked at in each of these dots: the count of thrown pixels is compared with SCX AND 7 as it is now. Once equal, this is over for the line. Pixel i leaves at 96 + s + i | mb: m3_scx_low_3_bits |
| 8.7 | C+ | So 8 + s pixels are not shown: X runs from 0 to 7 before the left edge (object and window positions count from there) | 8.4, 8.6 |
| 8.8 | M+ | **Which tile.** Row of the map: ((LY + SCY) AND FF) / 8. Row in the tile: (LY + SCY) AND 7. Column: **((X + SCX) / 8) AND 1F, with X as it stands at the begin of the dot of the read**, both new for every fetch. Nothing remembers a column | mb: m3_scx_high_5_bits, m3_scy_change; ag: m3-bg-scx (the column with all combinations of old and new low bits, all machines) |
| 8.9 | M+ | CGB: column, row and map bit are put together one dot before the read, at f = 0, with the X of that dot. It only shows if SCX changes in the middle of the line | ag: m3-bg-scx-cgbBCE, -ncmBCE; mb: m3_scx_high_5_bits_change2 |
| 8.10 | C | With SCX constant X + SCX in 8.8 gives for tile n simply SCX / 8 + n | |
| 8.11 | M | The tile at the left edge is really read twice (8.4): the first time for nothing | K; 8.8 with X = 0 |
| 8.12 | D | CGB: attribute and tile number are read in the same dot, from bank 1 and bank 0 | P pixel FIFO |
| 8.13 | M+ | The pixel goes to the screen with colour and palette as of this dot: BGP, OBP, LCDC.0, LCDC.1 are looked at when the pixel leaves, not when it is fetched | mb: m3_bgp_change, m3_lcdc_bg_en_change, m3_lcdc_obj_en_change; 11.1 |
| 8.14 | C | The processor cannot change video memory in mode 3, so a line uses the bytes that stood there at its beginning. What a DMA to video memory does then: `machine.md` chapter 8 | 6.1, 6.2 |

## 9. The window

| No. | | Fact | Source |
|---|---|---|---|
| 9.1 | D | **Y condition:** false at the beginning of a picture. It becomes true in a line with WY = LY and stays true for the rest of the picture, also if WY changes | P Window |
| 9.2 | ? | When in the line WY is compared: P: at its beginning. The tests pass with "at any dot of the line" as well: O11 | |
| 9.3 | M+ | **Start:** in a dot where the FIFO is not empty, with **X = WX + 1**, Y condition true, LCDC.5 = 1, and the window not running. Then: the FIFO is cleared; the fetcher begins with f = 0 in this dot, with window tiles; the window's line counter goes up by 1. 6 dots later the first window pixel leaves, at screen position WX - 7 | mb: m3_window_timing, m3_wx_*; P Window |
| 9.4 | M+ | **The window has its own line counter.** It is set to -1 at the beginning of a picture and goes up only at a start. So lines in which the window does not appear are not counted | mb: m2_win_en_toggle; P Window; ca (dmg-acid2, cgb-acid2) |
| 9.5 | M+ | Tile of the window: map LCDC.6, row = counter / 8, row in the tile = counter AND 7, column 0, 1, 2 ... from the start. SCX and SCY do nothing | the same |
| 9.6 | M+ | **WX = 1 to 6:** as 9.3: the start comes before the left edge, 7 - WX columns are not shown | mb: m3_wx_4_change, 5, 6; ag: stat-mode-window |
| 9.7 | M+ | **WX = 0:** the start comes one dot after the first push (dot 89), before the fine scroll is over. At the left edge of the screen stands column 7 + s of the window, so it is s pixels further left than it should. Length: 7.2 | D for the shift, P Window; M+ for the length, mb: m3_window_timing_wx_0, ag: stat-mode-window; O6 |
| 9.8 | M+ | **WX = 7 + 160 = 167 and more:** never. WX = 166: one pixel at the right edge on the CGB. DMG: no longer mode 3; what is drawn: O5 | ag: stat-mode-window |
| 9.9 | M+ | **One pixel too many.** If X = WX + 1 is met in a dot in which the FIFO was just filled (f = 0), and the window does not start because of 9.15 or 9.16, then **one pixel of colour 0 is put in front of the FIFO**. All that follows in this line is one pixel further right; mode 3 is not longer (C). Objects do not move, and an object with the priority bit shows on this pixel. WX = 0 is no exception: X = 1, not the dot of 9.7 | P Window, pixel FIFO; 9.15, 9.16; wv |
| 9.10 | M+ | **LCDC.5 set to 0 in the middle:** the window goes on until the next read of a tile number (f = 1). This fetch and all later ones are background, by the rule of 8.8. The edges between the tiles stay where the window had put them | mb: m3_lcdc_win_en_change_multiple, _wx; column: C, O7 |
| 9.11 | M+ | **Set to 1 again in the same line,** and X = WX + 1 is still to come (WX made larger): a new start, and the counter of 9.4 goes up once more. So the next row of the window is in the same line | mb: m3_lcdc_win_en_change_multiple_wx (DMG) |
| 9.12 | M+ | The compare X = WX + 1 is remembered for one dot more, on DMG blob: if LCDC.5 becomes 1 one dot too late, the window still starts, one pixel later. Not on CPU B | mb: m3_lcdc_win_en_change_multiple_wx (DMG-blob, DMG-CPU B) |
| 9.13 | M | CGB: LCDC.5 = 0 does **not** make the Y condition false, though P says so. With WY = 0 and LCDC.5 switched in mode 2 of every line, so off for whole lines, the window is there again in every second line | mb: m2_win_en_toggle, expected pictures and photos of CGB C and D; against P Window |
| 9.14 | D | DMG, LCDC.0 = 0: no window is seen. Whether it still starts and counts: O12 | P LCDC |
| 9.15 | M+ | Case (a) of 9.9, all machines: the window is running already. That needs a new WX in the middle of the line | mb: m3_wx_4_change_sprites (DMG, CGB C, D), m3_wx_4_change, 5 (DMG) |
| 9.16 | M+ | Case (b) of 9.9, DMG only: **the window has started at least once in this picture** (counter of 9.4 is 0 or more), LCDC.5 = 0 now, and (WX + 1 + s) AND 7 = 0, WX = 0 to 166. Then every such line has the pixel; no write in the middle of a line is needed. A game that never shows the window in a picture does not have it, whatever WX and WY. Star Trek 25th Anniversary has it, as a line at the left edge; Prehistorik Man avoids it with a WX off the screen. What "has started" means to the dot: O25 | wv: no wrong pixel (1415 if the glitch is left out, 74 if only WX = 0 is left out); ag: stat-mode-sprites-dmgC has WX = WY = 0, s = 7 and a window that was never on: not there; mb: m3_lcdc_win_en_change_multiple_wx, lines 15 and 39 (DMG-blob); P Window. Not on the CGB: ca cgb-acid2 and the same test |

## 10. Objects

| No. | | Fact | Source |
|---|---|---|---|
| 10.1 | M+ | **Search** in mode 2, 40 objects in the order of OAM, 2 dots each. An object is in line LY if Y <= LY + 16 < Y + 8 (or + 16 with LCDC.2 = 1). The first 10 are taken. X does not matter: an object at X = 0 or X >= 168 takes a place, too | P OAM; ca (both acid2 test the limit of 10); mi: ppu_spritex_vs_scx and me: intr_2_mode0_timing_sprites for X = 0 |
| 10.2 | C | LCDC.2 and OAM count as they are in the 2 dots of the object. Our checker takes all 40 at dot 80, and no test sees a difference | P Rendering (80 dots for 40), P LCDC (a new size in mode 2 has an effect). ag: _in-progress/mode2-obj-size asks it, but has no result |
| 10.3 | M+ | **8 x 16:** bit 0 of the tile number is ignored: upper half n AND FE, lower half n OR 1. Y flip turns the whole object: also the halves change places | P OAM; ca |
| 10.4 | D | Attributes: 7: background colours 1 to 3 over this object; 6: Y flip; 5: X flip; 4: OBP1 (DMG); 3: bank (CGB); 2-0: palette (CGB) | P OAM |
| 10.5 | M+ | **Order of the fetches:** from left to right, as X reaches them; same X: order of OAM | 7.3; mb: m3_obp0_change |
| 10.6 | M+ | **Fetch.** In a dot with a pixel ready, where the counter X is equal to the X of an object of the list that has not been done: no pixel leaves. First the background fetch goes on until it has done f = 4 (that is 5 - f dots, if f < 5). Then 6 dots, in which the object's tile, attributes and row are read: plane 0 in the 3rd, plane 1 in the 5th; in the first of the 6 the background fetch does its f = 5 and then waits. After the 6th the pixels go into the object FIFO. If a further object has the same X, its 6 dots follow. Then X goes on | 7.3; mb: m3_bgp_change_sprites, m3_lcdc_obj_size_change, _scx, m3_lcdc_tile_sel_change |
| 10.7 | C+ | f in 10.6 is (X + s) AND 7 if nothing else has stopped the line: this is where 11 - min(5, p) comes from | |
| 10.8 | M+ | **X = 0 to 7:** X starts at 0, so these are met before the left edge, in the same way. Their first 8 - X pixels are lost. X = 0: nothing is seen, 11 dots | 7.3; me: intr_2_mode0_timing_sprites |
| 10.9 | M+ | **Mixing into the object FIFO:** its place i is pixel X + i. A pixel with colour number 0 changes nothing. DMG: a new pixel goes in only where there is none (colour 0). So smaller X wins, then the smaller number in OAM | P OAM, pixel FIFO; ca; mb: m3_obp0_change |
| 10.10 | M+ | CGB: a new pixel also replaces one of an object with a larger number in OAM. So the smaller number wins, whatever X | P OAM; ca; mt: oam_internal_priority |
| 10.11 | D | The choice between objects comes first, then that between object and background. An object with the bit "behind" hides the objects under it even where the background then covers it | P OAM |
| 10.12 | M+ | LCDC.1 = 0: no object pixel is shown (looked at per pixel), on all machines. DMG: an object stops the line only if LCDC.1 = 1 | mb: m3_lcdc_obj_en_change, _variant |
| 10.13 | M+ | DMG, LCDC.1 is switched off while an object waits for the background fetch: the waiting dots are lost, the 6 dots and the object do not come. If it is switched off later, in the 6 dots: O14 | mb: m3_lcdc_obj_en_change_variant |
| 10.14 | C | An object that was met while LCDC.1 was 0 does not come later: X has gone past it | mb: m3_lcdc_obj_en_change |
| 10.15 | M+ | The row of an object is LY + 16 - Y. With LCDC.2 changed after the search: row AND 7 and the tile as given if the size is 8 now; row AND 15, tile AND FE if 16. Y flip: 7 or 15 minus the row | mb: m3_lcdc_obj_size_change, _scx |

## 11. Registers written in the middle of mode 3

**11.1. From which dot a new value counts.** The write is in M-cycle c. The value is used in dots **>= 4c + n**. So n = 4
is "after the M-cycle". (M+: each n is the only one without a wrong pixel in the pictures named, unless a range is given)

| Register | used for | DMG blob | CGB C | CGB D | CGB E | Pictures |
|---|---|---|---|---|---|---|
| BGP | pixel | **1**, 11.3 | 2 | 1 | 1 | mb: m3_bgp_change, _sprites; ag: m3-bg-bgp (dmgC, ncmBC, ncmE) |
| OBP0, OBP1 | pixel | 1 | 2 | 1 | 1 (C) | mb: m3_obp0_change |
| SCX | fine scroll and column | 2 | 4 | 4 | 4 | mb: m3_scx_*; ag: m3-bg-scx* |
| SCY | row, at the reads f = 1, 3, 5 | 2 | 4 | 4, only f = 1 | as D (D) | mb: m3_scy_change, _change2; 11.6 |
| LCDC.3, LCDC.6 | map, at f = 1 | 2 | 4 | 4 | 4 | mb: m3_lcdc_bg_map_change, _win_map_change, _change2; ag: m3-bg-lcdc* |
| LCDC.4 | tile address, f = 3, 5 | 2 | 3, 11.8 | 3, 11.8 | 3, 11.8 | mb: m3_lcdc_tile_sel_change, _win_, _change2; ag: m3-bg-lcdc*; ca cgb-acid-hell |
| LCDC.0 | pixel | 2, 11.4 | 3 | 3 | as D (C) | mb: m3_lcdc_bg_en_change, _change2 |
| LCDC.1 | pixel | 2, 11.4 | 3 | 3 | as D (C) | mb: m3_lcdc_obj_en_change, _variant |
| LCDC.1 | stop for an object | 0 or 1 | no effect, O13 | the same | the same | the same |
| LCDC.2 | object read, 3rd and 5th dot of 10.6 | 0, 11.5 | 3 | 3 | as D (C) | mb: m3_lcdc_obj_size_change, _scx |
| LCDC.5 | start, and at f = 1 | 2 | 0 to 6: O15 | the same | the same | mb: m3_lcdc_win_en_change_multiple* |
| WX | compare | 3 | 2 or more: O15 | the same | the same | mb: m3_wx_4_change, 5, 6, m3_wx_4_change_sprites |

| No. | | Fact | Source |
|---|---|---|---|
| 11.2 | M+ | BGP, OBP: in C the pixels change one dot later than in D and E. Only for DMG games on a CGB, which we do not build | ag: m3-bg-bgp-ncmBC against -ncmE |
| 11.3 | M+ | **DMG, BGP:** the pixel of dot 4c + 1 itself is drawn with (old OR new). From 4c + 2 on with the new value. Not for the first pixel of the line, which takes the new one. OBP0, OBP1: no OR | mb: m3_bgp_change, _sprites; ag: m3-bg-bgp-dmgC (lines 9 and 21 for the first pixel, also in the photo) |
| 11.4 | M+ | DMG: the first pixel of the line takes LCDC.0 and LCDC.1 one dot later than it leaves. BGP: as of the dot in which it leaves. OBP0, OBP1: not tried; taken: as LCDC | mb: m3_lcdc_bg_en_change, m3_lcdc_obj_en_change (DMG-blob) |
| 11.5 | C | DMG, LCDC.2: the same pictures come out with n = 2 if one says that the object's planes are read two dots later than in 10.6 | |
| 11.6 | M+ | SCY: DMG and CGB B, C form the row new for each of the three reads, so one tile can have its number from one row and its planes from others. D and later keep the row of f = 1 for the planes | mb: m3_scy_change, _change2 (C against D); mb: text; P Scrolling |
| 11.7 | M+ | SCX: s counts only in the fine scroll (8.6), the column always. A change of the low bits later in the line can move the column by one (8.8), but never the pixels | ag: m3-bg-scx; mb: m3_scx_low_3_bits |
| 11.8 | M+ | **CGB, LCDC.4 written so that dot 4c + 3 is just the dot of a plane read** (f = 3 or 5): the read gives a wrong byte, 11.9 and 11.10. Dots before: old value, later: new | mb: m3_lcdc_tile_sel_change, _change2, _win_change, _win_change2; ca cgb-acid-hell |
| 11.9 | M+ | LCDC.4 from 0 to 1 in this dot: the byte is the last one that came from 8000-8FFF: a plane of an object, a plane of a tile read with LCDC.4 = 1, or, if there was a wrong read of 11.10 in between, the byte that this read would have given with LCDC.4 = 1. This is our own rule, made to fit all these pictures; mb: text says it a little differently (plane 1 of the last object or tile, or what was read at the right edge of the line before) | the same |
| 11.10 | M+ | LCDC.4 from 1 to 0 in this dot: B, C and E: **the byte is the tile number itself**. D: plane 1 gives the byte of plane 0, plane 0 is right | the same (C, D); ag: m3-bg-lcdc-cgbBCE, -ncmBCE: one picture for B, C, E; mb: text |
| 11.11 | M+ | **Double speed:** SCX and the map bits count from the first dot after the M-cycle of the write: with 2.5, a write in c' counts from dot 2c' + 3. LCDC.4: from dot 2c' + 2 or 2c' + 3. The wrong bytes of 11.8 are not needed for these pictures. The others: not tried, O15 | ag: m3-bg-scx-ds, m3-bg-lcdc-ds |
| 11.12 | C | WY: 9.2. STAT and LYC: after the M-cycle. LCDC.7: 2.4 and 4.1 | |
| 11.13 | C | In games: LCDC, SCX, SCY, WX are mostly written in mode 0 or mode 2. Then all of this chapter is without effect. P names one game that writes in mode 3 on purpose: Prehistorik Man, palettes, for the text before its title. Others: from general knowledge there are some, needs a list | P Accessing VRAM |
| 11.14 | M+ | **DMG CPU B** against blob: LCDC.0 and LCDC.5 (for the start) count as (old OR new) in dot 4c + 1: switching on counts from n = 1, switching off from n = 2. And 9.12. Only two pictures exist for it | mb: DMG-CPU B: m3_lcdc_bg_en_change, m3_lcdc_win_en_change_multiple_wx |

## 12. Priorities and attributes

| No. | | Fact | Source |
|---|---|---|---|
| 12.1 | M+ | **DMG:** LCDC.0 = 0: background and window are colour number 0, objects are shown. The object pixel is shown if its colour number is not 0 and (attribute bit 7 = 0 or background number = 0) | mb: m3_lcdc_bg_en_change; P LCDC; ca dmg-acid2 |
| 12.2 | D | It has the shade that BGP gives to number 0. P LCDC says "white" instead; in all tests BGP makes 0 white: O24 | T 8.2; P pixel FIFO |
| 12.3 | M+ | **CGB:** the object pixel is shown if its number is not 0 and one of these is true: background number = 0; LCDC.0 = 0; object bit 7 = 0 and background attribute bit 7 = 0 | P Tile Maps; ca cgb-acid2; mt: color_bg_oam_priority |
| 12.4 | M+ | CGB, attribute of a background or window tile (bank 1 of the map): 2-0 palette; 3 bank of the tile; 5 X flip; 6 Y flip; 7 background over objects. Bit 4 is kept and does nothing | P Tile Maps; ca cgb-acid2 |
| 12.5 | M+ | CGB, LCDC.0 = 0 does not hide anything: background and window are drawn, they only lose the priority | P LCDC; ca cgb-acid2 |
| 12.6 | C | The pixel of 9.9 on the CGB: number 0. Its attribute: taken 0 (palette 0, no priority). The tests that show it are DMG games, so they cannot tell | mb: m3_wx_4_change_sprites |
| 12.7 | D | A DMG game on a CGB is drawn as on the DMG (order of objects, LCDC.0, no attributes), then the number of BGP picks a colour of background palette 0, that of OBP0 or OBP1 of object palette 0 or 1. Not our case | P Palettes, Power Up |

## 13. What the screen shows

| No. | | Fact | Source |
|---|---|---|---|
| 13.1 | D | LCD off: the screen is blank. DMG: lighter than colour 0. CGB: white. A Super Game Boy keeps the last picture | P LCDC, Accessing VRAM |
| 13.2 | D | **The first picture after switching on is not shown;** the screen stays blank. The chip works as in any picture (STAT, LY, interrupts, locks), only line 0\* is different | P LCDC; an: power_on_off/only_2_3_frames: "on, off at once" in a loop: nothing is seen |
| 13.3 | M | Recorded for programs that switch the LCD off and on without end: if the chip comes into line 1 of the second picture before it goes off, the GBC shows the picture with normal strength, GB and GBP "very light"; after two pictures normal on the GBC and "light" on the GB. Only line 0 comes from the second picture, the other lines are those of the first one | an: power_on_off/only_2_3_frames, _switchpal, _stopdraw (output.txt, by eye) |
| 13.4 | C | Explanation of 13.3: what is missing in the first picture is only the signal that sends the screen back to line 0. The lines are sent, and the screen shows them where it stood. We do not build that: O18 | |
| 13.5 | M | The LCD is switched off in the middle of a picture: GBC: the lines that were not drawn are white | an: only_2_3_frames_stopdraw |
| 13.6 | C | For our core: a picture is ready at line 144. After switching on give a white picture first. The time does not stop while the LCD is off: give a white picture after every 70,224 dots | |
| 13.7 | D | **DMG colours:** the tests use four greys, FF, AA, 55, 00. The real screen has four shades of green, the MGB of grey. Numbers for the green: no source found | mb: and ag: README; P Specifications |
| 13.8 | D | **CGB colours:** 5 bits each. The tests use (v x 8) OR (v / 4). On the real screen white is a light grey, the steps are not even (10 to 1F all look bright), and one colour changes the others: 03EF looks yellow, not green | P Palettes; README of mb:, ag:, ca |
| 13.9 | M | A measurement of a real CGB screen: user Pokefan531 in the libretro forum, "Real GBA and DS-Phat colors", from September 2025 on, with a ColorMunki Photo and ArgyllCMS: white near D50 to D55, contrast only about 4 : 1. He says himself that the curve (gamma 0.8) is of no use, and the primaries are only in a data file we could not open. So there is no table that we could build in: O19 | forum posts 281, 298 to 301, 328 |
| 13.10 | D | The first GBA shows CGB games much darker: 00 to 07 look black. GBA SP (later ones) and Game Boy Player do not. P gives GBA = GBC x 3/4 + 8 for each colour | P Palettes |
| 13.11 | D | CGB: after switching off, the last picture stays for one more picture time, then the screen is white. We do not build it: white at once | T 8.2 |

## 14. OAM damage on the DMG (left out)

| No. | | Fact | Source |
|---|---|---|---|
| 14.1 | D | DMG, MGB, SGB only. In mode 2 the chip reads OAM in 20 rows of 8 bytes, one row per M-cycle (c = 1 to 20 of 3.1). If in such an M-cycle a 16-bit register with FE00-FEFF in it is counted up or down, or OAM is read or written, the row is mixed with the one before. Row 0 is safe | P OAM Corruption Bug |
| 14.2 | M | It is real: an: mode2_read_oam_* read FE00 in mode 2 and later find 60 there on the GB and GBP, 00 on the GBC | recorded files |
| 14.3 | C | We leave it out. Programs that do it break themselves. The formulas are in P, tests in blargg's oam_bug | |

## 15. For the fast version

| No. | | Fact | Source |
|---|---|---|---|
| 15.1 | C | **A whole line can be drawn at once at dot 256 + x** (or later), if since dot 80 nobody wrote BGP, OBP0, OBP1, SCX, SCY, WX, LCDC, and no OAM DMA ran since dot 4. It depends only on: these registers, the 10 objects, the Y condition and counter of the window, video memory, palettes. Video memory and palettes cannot change in mode 3 | chapters 6, 8 to 12 |
| 15.2 | C | If one of them is written in mode 3: draw the pixels up to this dot with the old value. Which pixels: 8.4, 8.5 with the stops of 7.3 added, and 11.1. The stops can be found from the list of objects alone, without drawing | |
| 15.3 | C | A write in mode 0, 1 or in mode 2 before dot 80 needs nothing but "draw what is due first" | |
| 15.4 | C | Order of work at a write to SCX etc.: work out the dot; if the chip is in mode 3 of a line, go to the slow way for this line; else store | |
| 15.5 | C | STAT, LY at any time: from the dot number with 3.9. Needs x only from dot 256 on, or if something waits for mode 0 | |
| 15.6 | C | **Next interrupt:** VBlank is fixed. For STAT: go through the enabled sources of the line in the order LY = LYC or mode 2, mode 0, and keep the level of 5.1. Almost every game uses one source at a time. x is needed for the line only if mode 0 is enabled or an HDMA runs | |
| 15.7 | C | x is a function of: s, WX, LCDC.5, Y condition, LCDC.1, LCDC.2 and the X of the objects in the line. Most lines have the same x as the line before | |
| 15.8 | C | Lines in VBlank need nothing but 3.1 to 3.3 | |
| 15.9 | C | Glitches that a normal line can have and the fast way must know: the one pixel of 9.16 on the DMG, only behind a line with the window in the same picture; WX = 166 on the DMG; WX = 0 with s > 0 | |

---

## Open

What nobody knows, or where sources disagree, and what our core does until somebody knows.

| No. | Question | Who needs it | What is known, and what we take | What would answer it |
|---|---|---|---|---|
| O1 | DMG, OAM writes at the edges | nobody: it is one M-cycle | me: lcdon_write_timing-GS and mi: give 6.1. ag: oam-write-dmgC passes on his DMG C and has other results around c = 20, 21 and 63, 64; the author writes that it seems to depend on when the LCD was last switched off and that he does not understand it. Taken: 6.1. This test stays red | his test with the time of the switching off as a parameter |
| O2 | Objects in line 0\* | nobody: that picture is not shown. But x would change | not tried. Taken: none | mi: int_hblank in line 0 with an object at Y = 16 |
| O3 | Exact end of the pulse of mode 2 and of the source mode 0 (5.4) | a game that enables two sources | the pulse may end before dot 4, 5, 6 or 7 in lines 1 to 144 (8 fails in mi: stat_write_glitch_*, oam_int_if_level_d; for line 0 nothing tests it); source mode 0 may end at dot 2 to 7 (1 fails in me: stat_irq_blocking on the CGB, 8 in mi:). Taken: before 6, and 4 | STAT written in these M-cycles on a DMG (5.11 shows the level) |
| O4 | The STAT bug in mode 2 (5.12) | none known | P: also in mode 2. mi: stat_write_glitch_* in c = 1 and later: no. Taken: only in the pulse of 5.3 | the same test in every M-cycle of mode 2 |
| O5 | WX = 166 on the DMG | games that move the window out with 166 | Two sources see something, we have no picture. P: the window covers the whole screen, one line lower. K (measured; also on DMG and GBP): mode 3 as without a window; the lines show the window's map in place of the background's, beginning with its second tile, moved left by s. With WY up to 8F screen line 0 always shows window row 0; then WY lines of background; then the window from row 2 on (WY = 0: from row 1 on). ag: says only that mode 3 is not longer. Taken: no window, the counter does not move | a photo of a window with WX = 166 over a map with numbers |
| O6 | WX = 0 with s > 0 | games with the window at the very left and a scrolled background | length: sure. Shift by s: P; the tests have no content that shows it. s + 1 would fit the length as well (the one dot more, 7.2). Objects at X = 0 then: length not tried. Taken: s, and the extra dot is lost before the window's fetch | mb: m3_window_timing_wx_0 with stripes in the tile |
| O7 | Background column after the window was switched off in the line (9.10) | status bars that cut the window | 8.8 gives it for free; the pictures have only one background tile. Taken: 8.8 | the same test with numbers in the map |
| O8 | CGB, WX changed while the window runs | none known | photos of m3_wx_4_change, 5, 6 on CGB C show more than 9.15: a match in the middle of a tile spoils a row of the next tile (lines 15, 23, 31 ...). The expected pictures for the CGB are empty placeholders. Taken: 9.15 only. These 3 pictures cannot be compared | |
| O9 | CGB, window cut off in its first fetch | none known | photo of m3_lcdc_win_en_change_multiple_wx on CGB C: extra white stretches of 8 pixels. The expected picture is a placeholder. Taken: as on the DMG | |
| O10 | (answered, see 9.13) | | P's sentence may be true for CGB A or B: the pictures are from C and D. Taken: 9.13 for all | |
| O11 | WY: compared once, or all the time? | games that write WY in the middle of the picture | P: once at the beginning of the line. Tests pass with both. T and K say nothing. Taken: all the time in lines 0 to 143 while the LCD is on, so a write of WY = LY counts in the same line if it comes before the start (from general knowledge, needs a source) | write WY = LY in mode 2, mode 3, mode 0 |
| O12 | DMG, LCDC.0 = 0: does the hidden window start, cost 6 dots, and count its lines? | games that switch LCDC.0 for single lines | P: LCDC.5 is ignored then. T 8.2: no window, whatever WX. an: video/bg_disabled_dmg, _dmg_wx and mb: src/ppu/win_without_bg.asm (measures the length of the lines) ask this, but no result is written down. Taken: it starts, costs and counts as always, only the colour is 0 | run these ROMs on a DMG |
| O13 | CGB, LCDC.1 = 0: do objects still cost time? | timing of mode 0 only | P pixel FIFO: yes, the bit is ignored for the fetch. The pictures of mb: m3_lcdc_obj_en_change on C and D agree. Nobody measured STAT. Taken: yes | me: intr_2_mode0_timing_sprites with LCDC.1 = 0 |
| O14 | DMG, LCDC.1 to 0 during the 6 dots of an object | none | P: the fetch can be broken off up to the last address. The pictures do not decide it. Taken: it is finished, its pixels are hidden while LCDC.1 = 0 | |
| O15 | CGB: n of 11.1 for LCDC.5 and WX; everything but SCX, LCDC.3, .4 in double speed; SCY on E | games that change them in mode 3 | ranges in 11.1. Taken: LCDC.5 as LCDC.0: 3; WX 4; double speed: after the M-cycle. SCY on E as D | mb: tests built for double speed |
| O16 | CGB: does video memory close at c = 20 or 21? | nobody | ag: vram-read, B, C, E: 21. mb: dma/hdma_during_halt-C needs one read of FF where STAT still shows 2, that is 20. Taken: 21. That test stays red in one value | |
| O17 | Palette memory: the M-cycle in which it closes and opens | games that write palettes up to the last moment | P: mode 3. Not tried to the M-cycle. Taken: with STAT | ag: vram-read with BGPD |
| O18 | First picture after switching on | games that switch the LCD off in every picture (13.3) | Taken: always blank. If such a game is found: show the first picture, too | |
| O19 | Colours of the CGB | taste | no usable table (13.9). Taken: plain 5 bits to the 5, 6, 5 bits of our screen. A softer table can be an option later | the data file of 13.9 |
| O20 | LCD off in the middle of a picture | demos | GBC: 13.5. GB: an: only_2_3_frames_stopdraw says, with a question mark, that the lower lines then show the first lines of the next picture; T 8.2 says the same for DMG and MGB if the LCD goes on again at once. Taken: the picture is dropped, the screen is white | |
| O21 | LYC or STAT written in the very M-cycle in which cmp changes | nobody | not tried. Taken: the write comes last | |
| O22 | Are the expected pictures of mb: right? | all of chapter 11 | made with the author's emulator. ag: has photos for its own 9 pictures and agrees with the same rules, for B, C, E too | |
| O23 | OPRI written after the start; LCD of a CGB at 0100 | none | `machine.md` O7, O3 | |
| O24 | DMG, LCDC.0 = 0: white, or BGP's shade of number 0? (12.2) | a game that inverts BGP and switches LCDC.0 off | T 8.2: BGP. P LCDC: white. Taken: number 0 through BGP | a photo with BGP = 1B, LCDC.0 = 0 |
| O25 | DMG: which start makes 9.16 possible? | games that switch the window off in the lower part of the picture with LCDC.5 | wv: "the window was shown before in this picture". That fits everything. "LCDC.5 was 1 in the line with WY = LY", without a start, fits all tests as well. P asks only for the Y condition: that is not enough (9.16). Whether WX = 166 does it: wv: yes, not in its picture. Mode 3 one dot longer: taken no (9.9). Taken: counter of 9.4 is 0 or more, WX = 0 to 166 | wv with WX = 167 in the lines in which the window is on |
| O26 | Mode 2 interrupt in lines 145 to 153 (5.3) | a handler that counts lines with it | T 8.11, marked as unfinished, has one in each of 145 to 152, in the second M-cycle. DMG: me: intr_1_2_timing-GS counts from VBlank to the next one and finds line 0, so none in 145. CGB: it fails there by the HALT of 2.11, which says nothing about this. Taken: none on both | an: timings_mode2int_* for line 145 |
| O27 | Objects that were found before a DMA for OAM began, and are fetched while it runs (6.8) | games that start the DMA in mode 2 or 3; two of 42 games do it now and then, in one line of a picture | P: the word that is being written. Taken: that | github Hacktix/strikethrough.gb on a console |
| O28 | 8.8 when an object holds the pixels up in the very dot in which the fetch of a tile begins | a game that writes SCX in mode 3 with objects in the line | X is then one smaller when the number is read. So if SCX has just lost one in its low bits, the tile is the one before. That is 8.8 by the letter; ag: m3-bg-scx has no objects, and all tests also pass if the dot is made up for. Taken: by the letter | ag: m3-bg-scx with an object at the begin of a tile |

---

## 16. How the numbers were checked

A small model of processor and picture chip was written from these facts only and ran the test programs on a PC. It draws
dot by dot with the rules of 8 to 11. It is in no repository. Where documents were silent, a number was tried in all its
possible values, and taken only if one value (or the range that is named) made every picture and every test right.

- **Registers, modes, interrupts.** me: acceptance/ppu 12 of 12 as DMG; as CGB the same ones pass and fail as on a real
  CGB, misc/ppu/vblank_stat_intr-C passes. mi: 473 of 482 programs pass. ag: ly, stat-mode, stat-mode-sprites,
  stat-mode-window, stat-int, oam-read, oam-write, vram-read, lcd-align-ly: all versions, as DMG C, CGB C (B) and CGB E,
  both speeds, except oam-write-dmgC (O1).
- **Same bytes as the console** (an:, as GB and as GBC revision D, both speeds where the test has them):
  lcd/lcd_frame_timings/* (all of ly_equals_lyc, mode1, mode2), lcd/mode2/*, lcd/mode3/*, lcd/last_ly_clocks,
  last_ly_ly_change, interrupts/lcd_irq_delay_*, int_timing_*. Only mode2_read_oam_* on the GB differs, by 14.2.
- **Pictures, no wrong pixel:** mb: DMG-blob 24 of 24, DMG-CPU B 2 of 2, CGB C 27, CGB D 20 (four pictures each are
  placeholders: O8, O9). ag: m3-bg-bgp, m3-bg-lcdc, m3-bg-scx: all 11. ca: dmg-acid2,
  cgb-acid2 (C, D, E), cgb-acid-hell (C and E; as D 21 pixels differ, by 11.10).
- **Length of mode 3:** formulas of chapter 7 against the dot model: 400,000 random lines each for DMG and CGB.
- **A second look by somebody else:** the tables of chapters 3, 5 and 6 and the cases of me: and mi: for objects counted again by hand
  or with another script; wv added (no wrong pixel). The core of this repository, written from this sheet by another hand, passes the
  same tests of me:, mi:, ag:, mb: and ca as CGB E and DMG.
- **A third one:** that core against the small model of above, both with the same random writes to all registers, memory and the
  LCD's switch in any M-cycle: STAT, LY, IF, the four locks in every M-cycle and all dots of 1.1 million lines (DMG, CGB, double speed,
  DMG games on a CGB). It found one mistake in the core (LCDC.1 written in the M-cycle of dot 80 on a DMG), none in the sheet.
  One line differs: a window that starts by 9.12 in the dot in which an object is met, which nobody has tried.
- **The 9 others of mi:**, and why it does not matter here: line_153_lyc_b (the built programs a, b and c have the same
  delay, so they cannot want different results), stat_write_glitch_l154_d (wants IF without the VBlank bit), and 7 tests of
  DMA, HALT, MBC1, serial and timer that the checker does not do fully.
- **Not checked by a program:** everything marked D or C, above all: palette memory locks, objects in line 0\*, DMA during
  mode 2 and 3 (a test to try: github Hacktix/strikethrough.gb; it has no expected picture), the LCD switched off in the middle of a picture, attributes together with 9.9.

Good order for the core: mi: lcdon_*, poweron_*, line_*; me: ppu/*; ag: ly, stat-mode, stat-int; an: lcd_frame_timings
(compare the cartridge RAM with real_gb.sav, real_gbc.sav); ca; mb: m3_scx_*, m3_scy_change, m3_window_timing*,
m3_bgp_change*, m3_lcdc_*; ag: m3-bg-*.
