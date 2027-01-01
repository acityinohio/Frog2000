# The Game Boy and Game Boy Color around their chips: fact sheet

Everything of the machine that is not the processor, the picture chip, the sound chip or the cartridge: memory,
registers, timer, serial port, controller, the three DMAs, double speed, and what the boot program leaves behind. In our
own words, from descriptions of the hardware, from test programs and from results that people recorded on consoles. No
source of an emulator was read for it.

**The machines.** DMG: CPU revision B or C (the MGB is the same here), for games without the CGB flag. CGB: for games
with it. We build revision E. Most recorded numbers for the CGB come from a revision D (`an:` below). Where E and D
are known to differ it is said; the list is in 1.9.

## How to read it

Each fact has a number, a mark and a source. Numbers never change. Addresses and bytes are hexadecimal; counts of
clocks, M-cycles and dots are decimal. `On` points to question n in the last chapter.

| Mark | Meaning |
|---|---|
| M | measured: a test program proves it and passes on consoles, or its result was recorded on one |
| D | a document says it |
| C | computed or concluded here, from the facts named |
| ? | documents disagree, or nobody tried it: see "Open" |

A `+` behind M means: also run in our own small checker (chapter 14), which gives the same bytes as the console.

| Short | Document |
|---|---|
| P name | Pan Docs, page name (gbdev) |
| T n | Antonio Nino Diaz, The Cycle-Accurate Game Boy Docs, section n. Says itself that it can be wrong |
| G name | Gekkio, Game Boy: Complete Technical Reference, chapter name |
| an: name | gbc-hw-tests of the same Antonio Nino Diaz (github AntonioND, MIT, 2015). Each test has the bytes it left on a GB, GBP, GBC, GBA, GBA SP. His GBC is a revision D. The best source for this sheet |
| ag: name | AGE test roms of Christoph Sprenger (github c-sp/age-test-roms, MIT). Only the tests. Passed on DMG C, CGB B, C, E |
| me: name | Mooneye Test Suite |
| mi: name | GBMicrotest, made on a DMG |
| sa: name | SameSuite |
| mb: name | Mealybug Tearoom tests |
| mt: name | MagenTests |
| wiki | gbdev wiki, article on the DMG boot program; TCRF: The Cutting Room Floor, notes on the CGB boot program. Read through a tool that retells pages; only addresses and the 8 bytes of the sign (R) were taken |

---

## 1. Time, and the order inside an M-cycle

**Words.** A *clock* is the clock of the processor: 4,194,304 a second, in double speed 8,388,608. An *M-cycle* is 4
clocks. A *dot* is the clock of the picture chip: always 4,194,304 a second. So an M-cycle has 4 dots, in double speed 2.

**Clock 0 in this sheet.** M0 is the M-cycle in which a write happens (the last M-cycle of `LDH (n),A`). M1, M2 ... are
the M-cycles behind it. "Read in M5" means that the read access lies in M5: for `LDH A,(n)` the third M-cycle.

| No. | | Fact | Source |
|---|---|---|---|
| 1.1 | C+ | Order that gives the right result in all tests of chapter 14. In each M-cycle: (1) if TIMA overflowed in the M-cycle before: TIMA = TMA, IF bit 2 = 1; (2) the 16-bit counter grows by 4, and everything that hangs on a falling bit of it moves: TIMA, serial, sound; (3) the picture chip makes its 4 (2) dots; (4) the OAM DMA copies its byte; (5) the processor makes its access. A read sees all that happened in (1) to (4), a write comes after it and wins | chapter 14 |
| 1.2 | C+ | Interrupts: in the M-cycle of an instruction's first byte, IF is looked at after (1) to (4). So an IF bit that is set in M-cycle k lets the dispatch begin in k itself (without HALT), out of HALT in k+1. Exceptions for the picture chip: `cpu.md` 8 and 9 | an: interrupts/*; me: intr_timing |
| 1.3 | M+ | The counter: 16 bits, +1 per clock. Register DIV is its upper half. A read of DIV in Mk after a write to DIV sees the counter at 4k: M63 gives 00, M64 gives 01 | me: div_timing; mi: div_inc_timing_a b, timer_div_phase_c d |
| 1.4 | D | A write to DIV clears all 16 bits, whatever is written | P Timer Obscure; T 5.1 |
| 1.5 | M+ | DMG, at the M-cycle that fetches the first byte at 0100, the counter is ABCC. (A read in M-cycle 13 after it gives AC for the first time, M-cycle 12 gives AB) | T 5.1; me: boot_div-dmgABCmgb; mi: poweron_div_004 005; an: timers/sys_clocks_init_dmg_mode |
| 1.6 | M+ | CGB with a CGB game: 1EA0. Recorded on revision D with a game that is not by Nintendo. See O2 | T 5.1; an: timers/sys_clocks_init_gbc_mode |
| 1.7 | M+ | CGB with a DMG game (not our case): 267C in an:, 2678 in me: on A to E, 2884 on revision 0. AGB and AGS are 4 clocks later than the CGB. The program runs for a time that depends on the head of the cartridge and on buttons | T 5.1; an: timers/sys_clocks_init_dmg_mode; me: misc boot_div-cgbABCDE, -cgb0, -A; P Power-Up |
| 1.8 | C+ | Picture chip at the same moment on the DMG: line 153, dot 400, 14 M-cycles before line 0; LY reads 00 already. STAT reads 85 up to M-cycle 13 after the fetch, 84 in 14, 86 from 15; LY reads 01 from M-cycle 128 on, 02 from 242 (= 128 + 114). For the CGB: O3 | counted from mi: poweron_ly_*, poweron_stat_* |
| 1.9 | M | Known differences between CGB D and E in this sheet: memory FEA0-FEFF (2.9); the M-cycle in which STOP clears the counter (10.5). Two machines of revision D differ from each other in one thing: TIMA when TAC switches the timer on (4.12) | the facts named |

## 2. Memory map

| No. | | Fact | Source |
|---|---|---|---|
| 2.1 | D | The map, next table | P Memory Map; T 2.1 |

| Addresses | What | Bus | Notes |
|---|---|---|---|
| 0000-3FFF, 4000-7FFF | cartridge ROM, fixed and switched part | cartridge | `cartridges.md` |
| 8000-9FFF | video memory. CGB: 2 banks, register VBK | VRAM | closed for the processor in mode 3: reads FF, writes are lost |
| A000-BFFF | cartridge RAM or registers | cartridge | |
| C000-CFFF | work memory, bank 0 | DMG: cartridge; CGB: its own | |
| D000-DFFF | work memory. DMG: the second half. CGB: bank 1 to 7, register SVBK | the same | |
| E000-FDFF | echo of C000-DDFF | the same | 2.5 to 2.7 |
| FE00-FE9F | OAM, 160 bytes | inside | closed in modes 2 and 3 and during an OAM DMA: FF, writes lost |
| FEA0-FEFF | see 2.8 to 2.10 | inside | |
| FF00-FF7F | registers, chapter 3 | inside | |
| FF80-FFFE | HRAM, 127 bytes | inside | always works, in every DMA |
| FFFF | IE | inside | |

| No. | | Fact | Source |
|---|---|---|---|
| 2.2 | D | "Bus" decides who disturbs whom in an OAM DMA (chapter 7). DMG: two outer buses, cartridge (with the work memory on it) and VRAM. CGB: three, the work memory has its own | G External bus, OAM DMA; an: dma/dma_valid_sources_* |
| 2.3 | D | Reading where nothing answers: inside the chip every bit reads 1. On the cartridge bus also FF, but bits that were 0 just before can stay 0 for a while (pull-up resistors) | G Internal data bus, External bus |
| 2.4 | D | The chip select of the work memory and cartridge RAM is active for A000-FDFF, that of ROM for A15 = 0. For FE00-FFFF nothing goes to the outer bus | G External bus |
| 2.5 | D | Echo: E000-FDFF reads and writes the same bytes as C000-DDFF. CGB: E000-EFFF is bank 0, F000-FDFF the bank in SVBK | P Memory Map; T 2.9 |
| 2.6 | M+ | CGB: nothing else happens at E000-FDFF, the cartridge is not touched | an: memory/echo_ram_read, _write |
| 2.7 | M+ | DMG: some cartridges answer there, too, because they look only at A13 and the select. Then a write goes to both memories and a read gives *work memory AND cartridge RAM* (address - 4000, so E000 is A000), if the RAM is switched on. Whether a cartridge does it belongs to `cartridges.md`. It is true for the flash cartridge of an:; me: oam_dma/sources-GS passes with a cartridge whose RAM is off | T 2.9; an: memory/echo_ram_read, _write; C for the AND in an: dma/dma_valid_sources_dmg_mode |
| 2.8 | M+ | DMG, FEA0-FEFF: reads 00, writes are lost. FF while OAM is closed (modes 2, 3, DMA) | T 2.10; an: memory/oam_echo_ram_read, _read_2, oam_echo_ram_lcd_on |
| 2.9 | M+ | CGB D, FEA0-FEFF: 48 bytes of real memory. FEA0-FEBF are 32 bytes; FEC0-FECF are 16 bytes that show up again at FED0, FEE0 and FEF0. The same with a DMG game. Closed like OAM (reads FF, writes lost) | T 2.10; an: memory/oam_echo_ram_read, _read_2, _gbc_in_dmg_mode, _lcd_on |
| 2.10 | D | CGB E, AGB, AGS: no memory. FEx0-FExF read as the digit x twice: FEA5 gives AA, FEF0 gives FF. Writes are lost. Closed like OAM. **We take this** (revision E) | P Memory Map; T 2.10; the GBA SP in an: oam_echo_ram_lcd_on |
| 2.11 | D | On the DMG a 16-bit register that is counted up or down while it points at FE00-FEFF during mode 2 damages OAM. That is for the sheet of the picture chip | P OAM Corruption Bug |

## 3. Registers FF00-FFFF

| No. | | Fact | Source |
|---|---|---|---|
| 3.1 | M+ | Bits that do not exist read 1. Addresses without a register read FF and swallow writes | me: bits/unused_hwio-GS, misc unused_hwio-C |
| 3.2 | M+ | The table. "bits": R readable, W writable, others read 1. "DMG": value at 0100. "CGB": value at 0100 with a CGB game. That column is only D: it stands in P and no test checks it, because me: boot_hwio-C runs as a DMG game | me: boot_hwio-dmgABCmgb, misc boot_hwio-C; an: memory/misc_rw_registers_*, timer_read_write_registers; mi: poweron_*; P Power-Up; T 2.5 |

| Address | Name | Bits | DMG | CGB | Notes |
|---|---|---|---|---|---|
| FF00 | P1 | 5-4 RW, 3-0 R | CF | CF ? | chapter 6. P gives C7 or CF for the CGB. With a DMG game the CGB gives FF: nothing selected |
| FF01 | SB | 7-0 RW | 00 | 00 | chapter 5 |
| FF02 | SC | 7, 0 RW; CGB also 1 | 7E | 7F ? | unused bits make 7E on the DMG, 7C on the CGB. O4 |
| FF03 | - | | FF | FF | |
| FF04 | DIV | R; any write clears | AB | 1E | 1.5, 1.6 |
| FF05 | TIMA | 7-0 RW | 00 | 00 | |
| FF06 | TMA | 7-0 RW | 00 | 00 | |
| FF07 | TAC | 2-0 RW | F8 | F8 | |
| FF08-0E | - | | FF | FF | |
| FF0F | IF | 4-0 RW | E1 | E1 | VBlank is waiting at the start |
| FF10 | NR10 | 6-0 RW | 80 | 80 | |
| FF11 | NR11 | 7-6 RW, 5-0 W | BF | BF | |
| FF12 | NR12 | 7-0 RW | F3 | F3 | |
| FF13 | NR13 | 7-0 W | FF | FF | |
| FF14 | NR14 | 6 RW, 7, 2-0 W | BF | BF | |
| FF15 | - | | FF | FF | |
| FF16-19 | NR21-24 | as NR11-14 | 3F 00 FF BF | the same | |
| FF1A | NR30 | 7 RW | 7F | 7F | |
| FF1B | NR31 | 7-0 W | FF | FF | |
| FF1C | NR32 | 6-5 RW | 9F | 9F | |
| FF1D, 1E | NR33, NR34 | as NR13, NR14 | FF BF | FF BF | |
| FF1F | - | | FF | FF | |
| FF20 | NR41 | 5-0 W | FF | FF | |
| FF21, 22 | NR42, NR43 | 7-0 RW | 00 00 | 00 00 | |
| FF23 | NR44 | 6 RW, 7 W | BF | BF | |
| FF24, 25 | NR50, NR51 | 7-0 RW | 77 F3 | 77 F3 | |
| FF26 | NR52 | 7 RW, 3-0 R | F1 | F1 | bits 6-4 read 1. Channel 1 still counts as on |
| FF27-2F | - | | FF | FF | |
| FF30-3F | wave memory | `sound.md` | O5 | O5 | |
| FF40 | LCDC | 7-0 RW | 91 | 91 | |
| FF41 | STAT | 6-3 RW, 2-0 R | 85 | O3 | bit 7 reads 1. With the screen off bits 1-0 are 0; bit 2 stays as it was when the screen went off, whatever is written to LYC (me: ppu/stat_lyc_onoff) |
| FF42, 43 | SCY, SCX | 7-0 RW | 00 00 | 00 00 | |
| FF44 | LY | R | 00 | O3 | writes do nothing |
| FF45 | LYC | 7-0 RW | 00 | 00 | |
| FF46 | DMA | 7-0 RW | FF | 00 | reads the byte written last, always: 7.2 |
| FF47 | BGP | 7-0 RW | FC | FC | |
| FF48, 49 | OBP0, OBP1 | 7-0 RW | FF FF ? | 00 00 ? | the boot program does not set them, O6 |
| FF4A, 4B | WY, WX | 7-0 RW | 00 00 | 00 00 | |
| FF4C | KEY0 | none | FF | FF | 3.3 |
| FF4D | KEY1 | 7 R, 0 RW | FF | 7E | chapter 10 |
| FF4E | - | | FF | FF | |
| FF4F | VBK | 0 RW | FF | FE | FE also with a DMG game on a CGB, and cannot be changed then |
| FF50 | BANK | 0 W, once | FF | FF | 3.4 |
| FF51-54 | HDMA1-4 | 7-0 W | FF | FF | chapter 8 |
| FF55 | HDMA5 | 7-0 RW | FF | FF | chapter 8 |
| FF56 | RP | 7-6, 0 RW, 1 R | FF | 3E | chapter 11 |
| FF57-67 | - | | FF | FF | |
| FF68 | BCPS | 7, 5-0 RW | FF | C8 ? | bit 6 reads 1. The C8 was measured with a DMG game only |
| FF69 | BCPD | 7-0 RW | FF | O3 | FF with a DMG game on a CGB |
| FF6A | OCPS | 7, 5-0 RW | FF | D0 ? | as FF68 |
| FF6B | OCPD | 7-0 RW | FF | O3 | as FF69 |
| FF6C | OPRI | 0 RW | FF | FE | 3.5 |
| FF6D-6F | - | | FF | FF | |
| FF70 | SVBK | 2-0 RW | FF | F8 | 3.6 |
| FF71 | - | | FF | FF | |
| FF72, 73 | - | 7-0 RW | FF | 00 00 | real bytes without a use. Work with a DMG game on a CGB, too |
| FF74 | - | 7-0 RW | FF | 00 | FF with a DMG game |
| FF75 | - | 6-4 RW | FF | 8F | the same with a DMG game |
| FF76, 77 | PCM12, PCM34 | R | FF | 00 00 | outputs of the sound channels, `sound.md` |
| FF78-7F | - | | FF | FF | |
| FF80-FFFE | HRAM | 7-0 RW | random | 9.3 | |
| FFFF | IE | 7-0 RW | 00 | 00 | all 8 bits are kept, 7-5 do nothing |

| No. | | Fact | Source |
|---|---|---|---|
| 3.3 | D | KEY0 (FF4C): the boot program writes the byte 0143 of the cartridge there for a CGB game and 04 for a DMG game. Bit 2 is the DMG mode. The write to FF50 locks it: no game can change it (tried on a console) | P CGB Registers; mt: key0_lock_after_boot |
| 3.4 | D | FF50: writing bit 0 = 1 takes the boot program away for good. At 0100 it is done. Later writes do nothing | G Boot ROM; P Power-Up |
| 3.5 | D | OPRI: 0 = the object that comes first in OAM is in front, 1 = the one with the smaller X. The boot program writes 1 for a DMG game. A game can change the bit, but this has no effect after the start: O7 | P CGB Registers |
| 3.6 | D | SVBK: 0 maps bank 1, as 1 does, but reads back as F8 | P CGB Registers; T 2.5 |
| 3.7 | M+ | All registers from FF4C to FF77 do not exist in a DMG: they read FF, writes do nothing. Games for both machines write them without asking | me: bits/unused_hwio-GS; an: memory/misc_rw_registers_gb_mode |
| 3.8 | D | If the processor writes IF in the same M-cycle in which the hardware sets a bit, the processor wins: a 0 stays 0 | T 4.7; C from 1.1; an: timers/timer_irq_delay_if_tima |

## 4. Timer

| No. | | Fact | Source |
|---|---|---|---|
| 4.1 | D | TAC bits 1-0 choose a bit of the counter: 00 bit 9 (TIMA counts every 1024 clocks), 01 bit 3 (16), 10 bit 5 (64), 11 bit 7 (256). TAC bit 2 switches it on | P Timer Obscure; T 5.5 |
| 4.2 | M+ | TIMA grows by 1 when (chosen bit AND bit 2 of TAC) goes from 1 to 0, whatever is the reason: counting, a write to DIV, a write to TAC, STOP | me: timer/*; an: timers/* |
| 4.3 | M+ | Ordinary counting after a write to DIV: TIMA grows in M256, M4, M16, M64 and all multiples, for 00, 01, 10, 11; a read in the same M-cycle sees it | me: tim00, tim01, tim10, tim11 |
| 4.4 | M+ | A write to DIV in M-cycle k makes one tick at once if the chosen bit is 1. It is 1 in the second half of each period. This tick can overflow TIMA like any other | me: tim00_div_trigger and sisters; an: timers/div_resets_tima_*, div_resets_timer_overflow; mi: timer_tima_write_* |
| 4.5 | M+ | A write to TIMA in the M-cycle of a tick wins: the written value stays | me: tim01; mi: timer_tima_write_d; an: timers/tima_set_when_inc |
| 4.6 | M+ | Overflow. TIMA goes from FF to 00 in M-cycle A. In the next one, B, it gets TMA, and IF bit 2 is set. So a read in A gives 00. All cases are in the table below. (P Timer and Divider Registers says that a write to TMA in B comes too late for TIMA; the test proves the opposite) | me: tima_reload, tima_write_reloading, tma_write_reloading; P Timer Obscure; T 5.6 |
| 4.7 | M+ | Only counting from FF overflows. Writing 00 over FF by hand does nothing | an: timers/tima_manual_overflow_fail |
| 4.8 | D | Writes to DIV or TAC in A do not stop the reload | P Timer Obscure; T 5.6 |

What a write does around an overflow (M+). Example of me: TAC = 6, overflow in M32.

| Write in | TIMA = x | TMA = x | IF = x |
|---|---|---|---|
| A-1 (M31) | written; then the tick of A counts it up: reads x + 1 in A | loaded in B | set in B anyway |
| A (M32) | written, and **nothing more happens: no TMA, no interrupt** | loaded in B | set in B anyway |
| B (M33) | ignored, TIMA = TMA | goes into TIMA, too: TIMA = x | x stays: a 0 swallows the interrupt (3.8) |
| B+1 (M34) | written | too late, TIMA keeps the old TMA | written |

Numbers to test with (M+). TIMA read after n NOPs, one value per n from 0 up:

| Test | Start | Values |
|---|---|---|
| mi: timer_tima_phase_a to j | TAC 5, TIMA FD, TMA 80 | FE FF FF FF FF 00 80 80 80 81 |
| mi: timer_tima_reload_256k_a to k | | FF FF 00 34 34 34 35 35 35 35 36 |
| mi: timer_tima_inc_256k_a to k | | 01 01 02 02 02 02 03 03 03 03 04 |
| mi: timer_tima_inc_64k_a to d | | 13 NOPs 01, 14 and 29 NOPs 02, 30 NOPs 03 |

| No. | | Fact | Source |
|---|---|---|---|
| 4.9 | M+ | Writing TAC while the timer is **on**, DMG and CGB D alike: one tick if the old chosen bit is 1 and (the new TAC is off, or its chosen bit is 0). So switching off ticks when the bit is 1. Every pair of old and new value was recorded at 256 places of the counter; all 16,384 values of the DMG, and on the CGB all with the timer on, agree | an: timers/tac_set_everything (GB, GBP, two GBCs), tac_set_disabled, tac_set_when_inc_* |
| 4.10 | ? | P Timer Obscure and T 5.5 say that on the CGB switching off gives no tick. The recorded bytes of two CGB D say the opposite, and me: timer/rapid_toggle, which needs these ticks, passes on the CGB, too. **We take 4.9 for both machines** | the facts named |
| 4.11 | M+ | Writing TAC while the timer is **off**: DMG never ticks | an: timers/tac_set_everything |
| 4.12 | M | The same on the CGB: some changes from off to on tick once. It differs from machine to machine, see the table; O8 | an: timers/tac_set_everything real_gbc_1, real_gbc_2; P Timer Obscure "varies between consoles" |
| 4.13 | D | The sound chip gets its 512 Hz step when bit 12 of the same counter falls (bit 13 in double speed), also by a write to DIV: `sound.md` | P Audio details; T 5.1.1 |
| 4.14 | C | In double speed nothing changes if one counts in clocks or M-cycles; in real time all is twice as fast | P CGB Registers; the second halves of all an: timers/* are equal to the first |

Table for 4.12: old TAC off, new TAC on, and these bits of the counter make one extra tick. Not named: no tick.

| From, to | first CGB D | second CGB D |
|---|---|---|
| 0 to 5 | bit 9 = 1, bit 3 = 0 | the same and bit 7 = 1 |
| 0 to 7 | bit 9 = 1, bit 7 = 0, bit 5 = 1 | never |
| 2 to 5 | bit 9 = 1, bit 5 = 1, bit 3 = 0 | the same and bit 7 = 1 |
| 2 to 7 | bit 5 = 1, bit 7 = 0 | the same |
| 3 to 6 | bit 7 = 1, bit 5 = 0 | the same and bit 9 = 1 (in normal speed one value more) |

## 5. Serial port

| No. | | Fact | Source |
|---|---|---|---|
| 5.1 | D | SB is one shift register of 8 bits: the upper bit goes out, a bit comes in at the lower end. So a read in the middle of a transfer shows a mixture | P Serial; T 6 |
| 5.2 | D | SC bit 7 = 1 starts and reads 1 as long as the transfer lasts. Bit 0: 1 = this machine gives the clock. Bit 1, only on the CGB with a CGB game: fast clock | P Serial |
| 5.3 | D | Speed: 8192 bits a second, fast 262,144; in double speed twice as many of both. One bit is 512 clocks, fast 16 | P Serial |
| 5.4 | M+ | How the clock is made: bit 7 of the counter (fast: bit 2) AND bit 0 of SC. Each time this falls, a flip-flop turns over; each second turn moves one bit. So a byte needs **16 falls of bit 7**, and the end hangs on multiples of 256 clocks, not of 512 | T 6 (drawing, there with a counter of its own: O9); an: serial/sio_irq_delay (DMG: all 128 values; CGB: 256) |
| 5.5 | M+ | A write to SC with bit 7 = 1 sets the flip-flop and the count of bits back, also in the middle of a transfer | an: serial/sio_irq_delay, sc_change_freq_gbc |
| 5.6 | C+ | The end: let c be the counter in the M-cycle of the write to SC. The transfer ends when the counter reaches 256 x (floor(c / 256) + 16); fast: 8 x (floor(c / 8) + 16). That is 961 to 1024 M-cycles after the write, fast 31 or 32. In this M-cycle SC bit 7 becomes 0 and IF bit 3 becomes 1; a dispatch can begin in the same M-cycle (1.2) | from 5.4, 5.5; me: serial/boot_sclk_align-dmgABCmgb: SC written at counter AC30, the end at BC00 |
| 5.7 | M+ | CGB, SC written while a transfer runs and bit 1 changes: if the bit of the counter that was chosen is 1 and the newly chosen one is 0, this counts as a fall, after the setting back of 5.5. With it all 4096 recorded values agree | an: serial/sc_change_freq_gbc |
| 5.8 | D | Nobody at the other end: only ones come in. After a transfer with the own clock SB is FF, and the interrupt comes as always | P Serial |
| 5.9 | D | With bit 0 = 0 and nobody at the other end the transfer never ends: bit 7 stays 1, no interrupt | P Serial |
| 5.10 | ? | Does a write to DIV disturb the serial clock? O9 | |
| 5.11 | M+ | During HALT and during a speed switch the serial clock goes on. In STOP mode it stands | an: interrupts/serial_int_handle_timing_*; P Reducing Power Consumption |

## 6. Controller

| No. | | Fact | Source |
|---|---|---|---|
| 6.1 | D | P1 bits 5 and 4 choose a group: bit 5 = 0 Start, Select, B, A; bit 4 = 0 Down, Up, Left, Right, each in bits 3, 2, 1, 0. A pressed button reads 0. Bits 7-6 read 1 | P Joypad |
| 6.2 | D | Both groups chosen: a bit is 0 if either of its two buttons is pressed. None chosen: F | P Joypad, Interrupt Sources; T 7.1 |
| 6.3 | D | IF bit 4 is set when one of the four lower bits goes from 1 to 0: by a button, or by a write to P1 that chooses a group in which a button is held | P Interrupt Sources; T 7.3, 7.4; an: interrupts/joy_interrupt, joy_interrupt_manual (DMG, MGB, CGB, AGS) |
| 6.4 | D | The four lines go together into the detector: with one button of the chosen group down, a second one gives no interrupt | P Interrupt Sources; T 7.3, 7.4; not tried by a test |
| 6.5 | M | The interrupt from a write to P1 is late. The write of 00 is in M0, `LD A,30` in M1 and M2, `LDH (P1),A` in M3 to M5, then `INC A` five times. A is 30 in the interrupt, on GB, GBP, GBC and GBA SP: so the dispatch begins in M3 or M6, not in M1, and IF is set somewhere from M2 to M6. We take M2. O15 | counted in an: interrupts/joy_interrupt_manual_delay |
| 6.6 | D | Real buttons bounce: several interrupts per press. We need not do it | an: interrupts/joy_interrupt results |
| 6.7 | C | On the console the lines need some time after a write to P1, so games read several times and take the last value. We show the new group already in the next M-cycle | P Joypad; T 7.2 |

## 7. OAM DMA (FF46)

| No. | | Fact | Source |
|---|---|---|---|
| 7.1 | D | Writing xx copies xx00-xx9F to FE00-FE9F, one byte per M-cycle | P OAM DMA; G OAM DMA |
| 7.2 | M+ | FF46 reads the byte written last, at any time, also before a new DMA has begun | me: oam_dma/reg_read |
| 7.3 | M+ | Time: M0 the write; M1 nothing, OAM is still open; M2 to M161 bytes 0 to 159, byte k in M(k+2); from M162 all is open again. So a read of OAM gives FF from M2 to M161 | me: oam_dma_start, oam_dma_timing; mi: dma_timing_a; an: dma/dma_timing_1, _2 |
| 7.4 | M+ | A new write while a DMA runs: the old one goes on in M0 and M1, the new one starts with its byte 0 in M2. OAM stays closed all the time | me: oam_dma_start, oam_dma_restart; an: dma/dma_restart |
| 7.5 | M+ | Double speed: the same M-cycles, so half the real time | an: dma/dma_timing_dblspeed |
| 7.6 | M+ | OAM can be written by the DMA in every mode of the picture chip | an: dma/dma_timing_lcd_on |
| 7.7 | D | What the picture chip sees: in mode 2 objects read during a DMA are treated as off the screen; in mode 3 it gets the word that is just being written. `lcd.md` | P OAM DMA |
| 7.8 | M+ | Source pages E0-FF on the DMG: like C0-DF. FE00-FE9F is DE00-DE9F of the work memory, FF00 is DF00. For A0-FF the DMA selects the outer RAM, as 2.4 does for A000-FDFF. (If the cartridge answers there: AND, 2.7. The text in an: takes the bytes for VRAM at 8000; they fit both, the test of me: decides) | me: oam_dma/sources-GS; G OAM DMA; an: dma/dma_valid_sources_dmg_mode |
| 7.9 | M+ | Source pages E0-FF on the **CGB: the cartridge RAM** at address AND BFFF. E0 is A000, FE is BE00, FF is BF00. RAM that is off gives FF. The same with a DMG game | an: dma/dma_valid_sources_gbc_mode, _dmg_mode |

**What the processor gets during M2 to M161** (M+; an: dma/dma_valid_sources_dmg_mode, _gbc_mode: every pair of 16
sources and 16 addresses). D is the byte that the DMA copies in this same M-cycle.

| Source | DMG: reads that give D | CGB: reads that give D | Everything else |
|---|---|---|---|
| ROM, cartridge RAM (00-7F, A0-BF) | 0000-7FFF, A000-FDFF | 0000-7FFF, A000-BFFF | works; but 7.11 |
| VRAM (80-9F) | 8000-9FFF | 8000-9FFF | works |
| work memory (C0-DF) | 0000-7FFF, A000-FDFF | C000-FDFF | works |
| E0-FF | as C0-DF | as cartridge RAM | works; but 7.11 |
| any | OAM and FEA0-FEFF give FF. FF00-FFFF always works | the same | |

| No. | | Fact | Source |
|---|---|---|---|
| 7.10 | C | So on the DMG, unless the source is VRAM, a game can run only from HRAM (or VRAM) during a DMA. An interrupt in this time fetches D as its program: the console hangs. With VRAM as source the ROM and the work memory go on working. On the CGB with the work memory as source the ROM works, and so do interrupts if the stack is not in the work memory | an: dma/dma_irq with its text |
| 7.11 | M+ | CGB, source on the cartridge's bus, processor reads C000-FDFF: it gets work memory, but **address bit 12 comes from the DMA's source address**, bits 11-0 from the processor. Bit 12 of the source 0: bank 0; 1: the bank in SVBK. Example: source 0000, read D123: gives C123 | an: dma/dma_valid_sources_gbc_mode, _dmg_mode. Tried with sources 0000, 4000, A0-BF and E0-FF and with SVBK = 1; that the bit comes from the source, and the other banks, is C |
| 7.12 | M+ | DMG: writes of the processor to the busy bus are lost (tried with cartridge RAM, source in work memory). They work again in M162. On the CGB the same write works, because the bus is another one | an: dma/dma_timing_1 |
| 7.13 | ? | Writes on a busy bus on the CGB; writes to work memory in the case of 7.11: O10 | |
| 7.14 | M+ | HALT, STOP and a speed switch put the DMA to sleep, on DMG and CGB. It goes on afterwards and ends right. With h the M-cycle that fetches HALT or STOP: a byte is copied in h, h+1 and h+2, and the one of h+2 stays on the bus; the next one comes in the M-cycle behind the one that wakes (`cpu.md` 9.16, which has more programs for it than this sheet had) | an: dma/dma_halt_stop_speedchange, dma_copy_during_halt_speed |
| 7.15 | D | OAM stays closed while the DMA sleeps, and the picture chip sees the frozen DMA | me: madness/mgb_oam_dma_halt_sprites |
| 7.16 | ? | OAM DMA and a DMA to VRAM at the same time: O11 | |

## 8. DMA to video memory (CGB with a CGB game)

| No. | | Fact | Source |
|---|---|---|---|
| 8.1 | M+ | FF51, FF52: source, upper and lower byte; bits 3-0 are ignored. FF53, FF54: destination; bits 15-13 and 3-0 are ignored, so it is always in 8000-9FF0. Recorded: 0000, C010, A020, E030 as destination mean 8000, 8010, 8020, 8030; 4001 to 8002 is 4000 to 8000 | sa: gdma_addr_mask; an: dma/hdma_valid_dest_swap_bank |
| 8.2 | M+ | These are the running pointers. They count on by 16 per block; a second transfer without new addresses goes on behind the first. A write during a DMA in HBlank changes the rest at once, and only the byte that is written | sa: gbc_dma_cont; an: dma/hdma_start_3, hdma_modify_address |
| 8.3 | M+ | FF55: bits 6-0 = blocks of 16 bytes, minus 1. Bit 7 = 0: all at once (GDMA). Bit 7 = 1: one block in each HBlank (HDMA) | P VDMA; T 9.6; an: dma/* |
| 8.4 | M+ | Destination bank: VBK at the time of each block. ROM bank and SVBK also count at the time of the block | an: dma/hdma_valid_dest_swap_bank; T 9.6.2 |
| 8.5 | M+ | Sources: ROM, cartridge RAM, work memory. E000-FFFF reads the cartridge RAM at address AND BFFF | an: dma/hdma_valid_sources |
| 8.6 | M | Source 8000-9FFF: two bytes of rubbish, then FF. In HDMA the rubbish comes again in every block. On the GBA SP one byte. Recorded 3E 3E FF ...; C: 3E is the first byte of the instruction behind the write to FF55, the last thing on the bus | T 9.6.3; an: dma/hdma_valid_sources |
| 8.7 | D | A destination that goes over 9FFF goes on at 8000, because only the lower 13 bits are used. The pointer itself counts on with 16 bits; the transfer stops only when it goes from FFFF to 0000. O12 | P VDMA; the 13 bits: 8.1 |
| 8.8 | D | In mode 3 the copy runs, but its writes are lost | T 9.6.1 |

### Time

| No. | | Fact | Source |
|---|---|---|---|
| 8.9 | M+ | The processor stands still. GDMA of n blocks: 1 + 8n M-cycles; in double speed 1 + 16n. So the copy itself takes 32 dots per block in both speeds. With the write to FF55 in M0, the next instruction begins in M(2 + 8n) or M(2 + 16n) | an: dma/gdma_timing_fine (512 values), gdma_timing_coarse; T 9.6.1 |
| 8.10 | M+ | HDMA: every block costs 1 + 8 M-cycles, in double speed 1 + 16 | an: dma/hdma_timing_fine; mb: dma/hdma_timing-C |
| 8.11 | M+ | Timer, serial, picture and sound go on. Interrupts wait for the end | an: dma/gdma_irq; T 9.6 |
| 8.12 | M+ | It can stand between any two M-cycles, also in the middle of an instruction | C from mb: dma/hdma_timing-C |

### HDMA: when

| No. | | Fact | Source |
|---|---|---|---|
| 8.13 | M+ | Where a block lies: let k be the M-cycle at whose end HBlank has lasted for at least 1 dot (STAT shows mode 0 from its first dot on). The processor still has k+1, then it stands. The same rule in both speeds | C, the only rule of its kind that passes mb: dma/hdma_timing-C; table below |
| 8.14 | M+ | Started in HBlank (mode 0), or with the screen off: the first block goes at once, in M1 to M9 (M17). Screen off: only this one; the rest when the screen is on again, from the HBlank of line 0 on | an: dma/hdma_start, _2, _3; sa: hdma_mode0, hdma_lcd_off |
| 8.15 | M+ | No blocks in lines 144 to 153 | an: dma/hdma_start_2, _3 |
| 8.16 | M+ | Screen switched off while an HDMA waits: one block is copied at this moment. Then as 8.14. Recorded in line 150 only. O16 | T 9.6.2; an: dma/hdma_start_3: FF55 11 before, 10 after |
| 8.17 | M+ | Processor in HALT for the whole HBlank: no block, and it is not made up for: the next one goes in the next HBlank after waking. Waking inside an HBlank: O18 | mb: dma/hdma_during_halt-C; mt: hblank_vram_dma |
| 8.18 | M | In STOP mode and during a speed switch: none | T 3.8, 9.6.2; an: dma/hdma_halt. But O13 |

mb: dma/hdma_timing-C. FF55 = 80 is written in M0 somewhere in a line; then n NOPs, then the register is read (in
M(n+3)):

| | STAT after n NOPs | FF55 after n NOPs, SCX = 1 | SCX = 2 |
|---|---|---|---|
| single speed | n 44: 83, 45: 80, 86: 80, 87: 82 | n 46: 00, 47 48 49: FF | 46 47: 00, 48 49: FF |
| double speed | n 107: 83, 108: 80, 191: 80, 192: 82 | n 109: 00, 110 111 112: FF | 109 110: 00, 111 112: FF |

### FF55 when read

| No. | | Fact | Source |
|---|---|---|---|
| 8.19 | M+ | HDMA running: bit 7 = 0, bits 6-0 = blocks left, minus 1. All done, or a GDMA done: FF | T 9.6.2; an: dma/hdma_start_2 |
| 8.20 | M+ | Writing bit 7 = 0 while an HDMA runs stops it; no GDMA starts. Then FF55 reads **80 OR the written value**: written 00 gives 80, 0F gives 8F | an: dma/hdma_start; sa: hdma_mode0, hdma_lcd_off; T 9.6.2 |
| 8.21 | ? | P VDMA says that after stopping bits 6-0 give the blocks that were left. The recorded values say no. We take 8.20 | the facts named |
| 8.22 | M+ | Writing bit 7 = 1 while an HDMA runs: it goes on with the new length, pointers as they are | an: dma/hdma_start_2: length made smaller and bigger |
| 8.23 | M+ | On the DMG, and with a DMG game on a CGB, FF51-FF55 read FF and do nothing | an: memory/misc_rw_registers_gb_mode |

## 9. What the boot program leaves

| No. | | Fact | Source |
|---|---|---|---|
| 9.1 | D | Registers: 3.2. Processor: `cpu.md` 12. Counter: 1.5, 1.6. Picture: 1.8 | |
| 9.2 | D | Work memory and HRAM are random at power on, and the boot program does not clear them (but it uses a part of HRAM for the stack; on the CGB also for the logo). We fill with a fixed pattern | P Power-Up |
| 9.3 | D | The CGB copies the logo of the head (48 bytes) to HRAM, looks there at the first half only, and lets it lie. Where: O1 | P Power-Up |
| 9.4 | D | DMG: video memory is set to 0, then the logo of the cartridge's own head is unpacked into it. What lies there at 0100 is in the next table. Games use it: they let the logo run on or fall apart | wiki; P Power-Up, Cartridge Header; mi: poweron_vram_000: 8000 reads 00; sa: include/common.inc clears the map rows of the logo "left by boot ROM" |

| Where | What |
|---|---|
| 8000-800F | tile 00: 0 |
| 8010-818F | tiles 01 to 18: the logo. Byte i of the head (0104 + i, i from 0 to 47) gives 4 rows of 8 pixels: the upper 4 bits twice, then the lower 4 bits twice, each bit doubled in width. They go to 8010 + 8i, +2, +4, +6; the bytes between (the upper plane) stay 0 |
| 8190-819F | tile 19: the sign (R), not from the cartridge: 3C 42 B9 A5 B9 A5 42 3C at 8190, 8192 ... 819E, the bytes between stay 0 |
| 9904-990F | 01 to 0C, upper half of the logo |
| 9910 | 19 |
| 9924-992F | 0D to 18, lower half |
| the rest of 8000-9FFF | 0 |

| No. | | Fact | Source |
|---|---|---|---|
| 9.5 | C | 48 bytes with 4 rows each are 192 rows = 24 tiles = numbers 01 to 18, so the numbers fit the places | from the header's layout in P Cartridge Header: 0104-011B is the upper half of the logo, 011C-0133 the lower, each 4 bits are 4 pixels, highest bit left |
| 9.6 | D | CGB: unpacks the logo of the head into video memory in the same way, then draws its own picture. The map of the logo is written only for some DMG games. What is left at 0100 for a CGB game: O1 | P Power-Up |
| 9.7 | D | CGB game: all colours of the background are white (7FFF). Those of the objects are not set (only the first byte of colour 0 of palette 0 is 00) | P Palettes |
| 9.8 | D | Colours for DMG games on a CGB: from the licence code, the sum of the 16 letters of the title and its fourth letter, or from the buttons. The way is in P Power-Up, all colours are on TCRF, "Notes: Game Boy Color Bootstrap ROM". Not needed as long as DMG games get a DMG | P Power-Up |

## 10. Double speed (CGB with a CGB game)

| No. | | Fact | Source |
|---|---|---|---|
| 10.1 | D | KEY1 (FF4D) bit 0 = 1, then STOP: the speed changes. Bit 7 tells the speed (1 = double). Bit 0 is 0 afterwards. What STOP does in all other cases: `cpu.md` 10 | P CGB Registers |
| 10.2 | D | Twice as fast: processor, counter with DIV and TIMA, serial clock, OAM DMA. As before: picture, sound (4.13), DMA to video memory per byte, real-time clock of the cartridge | P CGB Registers; T 3.8 |
| 10.3 | M+ | **The switch takes 131,072 clocks (20000) of the new speed.** DIV, TIMA and serial count all the time at the new speed, TIMA with TAC = 4 grows by 128. The processor stands. To double 65,536 dots = 15.6 ms, back 131,072 dots = 31.3 ms | ag: speed-switch/spsw-tima, -div, -mode0; an: cpu/speed_change_timing_coarse, _fine |
| 10.4 | M+ | Exactly, with s the M-cycle that fetches STOP, and no interrupt waiting: s+1 reads the second byte; in s+2 the counter is 0; then 32,768 M-cycles; the next instruction is fetched in **s + 32,771, and the counter is 0004 (mod 10000) there**. From s+2 on the M-cycles have the new length | C from the same tests, all pass |
| 10.5 | M+ | Setting the counter to 0 can give TIMA a tick (4.2). CGB B, C: for bits 3, 5, 7 what counts is the bit in s+2, for bit 9 the bit in s+1. CGB E: bit 3 in s+2, bits 5, 7, 9 in s+1 | ag: speed-switch/spsw-tima-cgbBC, -cgbE |
| 10.6 | M+ | An interrupt that gets ready (IF AND IE) in this time ends it early, as in HALT: dispatch in the next M-cycle, and the speed is the new one. (C: with IME = 0 the next instruction follows instead.) Nintendo forbids it; one console became unstable for a while | ag: speed-switch/caution/spsw-interrupts-*, and the warning there; an: cpu/speed_change_cancel |
| 10.7 | M+ | An interrupt is ready before STOP, and IME = 1 (also by EI directly before): no waiting. The dispatch begins in s+1 (CGB B, C) or s+2 (CGB E, which we take: `cpu.md` 11.9), the second byte of STOP is not skipped, the speed is the new one, the counter becomes 0 in s+2 | ag: the same |
| 10.8 | M+ | The byte behind STOP is read before the wait: a change of it during the wait has no effect. It is not executed (`cpu.md` 10.3) | ag: speed-switch/spsw-stop-prefetch |
| 10.9 | M+ | In dots, from the beginning of s to the beginning of the next fetch: to double 65,545 or 65,546, back 131,079 or 131,080, both together 196,625. So with 10.4 alone one dot per pair is too much. After each pair of switches the M-cycles lie 1 dot later against the picture. We take 65,547 and 131,078 (`lcd.md` 2.7, `cpu.md` 11.10), from the fetch of STOP to the next one: the same sum | C from ag: lcd-align-ly/*, spsw-mode0 |
| 10.10 | ? | P CGB Registers says: the switch takes 2050 M-cycles, and DIV stands still. T 3.8 says 131,072 - 76 clocks: that is the same as 10.3, he counted from his write to DIV and did not know that STOP clears DIV, 76 clocks later. We take 10.3 | the facts named |
| 10.11 | D | Picture during the switch: it goes on. But the way to video memory and OAM stays as it was in the moment of STOP: in mode 0 or 1 the picture is black, in mode 2 there are no objects, in mode 3 it is right | P CGB Registers |
| 10.12 | D | A button that is held and chosen in P1 during the switch: the console hangs until a reset. C: the first line of the table in `cpu.md` 10.3 with IE = 0 | T 3.8; an: cpu/speed_change_cancel, real_gbc_pressed |
| 10.13 | M | Sound: after the first switch to double speed the steps of the length counter come 1 M-cycle late, after the second one not, after the third one late again. The step of the sound (4.13) also gets a tick when STOP clears the counter | ag: speed-switch/spsw-ch2-lc-delay |
| 10.14 | D | OAM DMA sleeps (7.14), HDMA stands (8.18) | |

## 11. Infrared port, RP (FF56)

| No. | | Fact | Source |
|---|---|---|---|
| 11.1 | D | Bit 0: 1 = light on. Bits 7-6 = 11: reading is on. Bit 1, read only: 0 = light comes in. Bits 5-2 read 1. Reading off: bit 1 is 1 | P CGB Registers, IR |
| 11.2 | D | The sensor gets used to light: after about 3 ms of it bit 1 is 1 again | P IR |
| 11.3 | M | On one CGB D all values 80-BF gave bit 1 = 0, all others 1, when 00 to FF were written one after the other. It fits the remark that switching the sensor on sees the light of the room for a moment | an: memory/misc_rw_registers_gbc_mode; P IR |
| 11.4 | C | We have no light: bit 1 is always 1. So RP reads 3E OR (written AND C1) | |

## 12. What these things do with a DMG game on a CGB

For the case that somebody wants it later. We run DMG games as a DMG.

| No. | | Fact | Source |
|---|---|---|---|
| 12.1 | M+ | FF4D, FF51-56, FF6C, FF70, FF74 read FF and do nothing; FF4F reads FE. FF68 and FF6A can still be read, FF69 and FF6B give FF. FF72, 73, 75, 76, 77 work. SC bit 1 does nothing | me: misc unused_hwio-C, boot_hwio-C; an: memory/misc_rw_registers_gb_mode |
| 12.2 | M+ | The buses stay those of a CGB: 7.9, 7.11. Timer and DMA as on the CGB | an: dma/dma_valid_sources_dmg_mode, real_gbc |

## 13. For the fast version

| No. | | Fact | Source |
|---|---|---|---|
| 13.1 | C | DIV: keep the time z at which the counter was 0. DIV = ((now - z) / 256) AND FF, in clocks. At the start z = now - ABCC (CGB 1EA0) | 1.3 to 1.6 |
| 13.2 | C | TIMA: with period p (1024, 16, 64, 256), ticks between two values c1 and c2 of the counter, not cut to 16 bits: floor(c2 / p) - floor(c1 / p). Overflow when 100 - TIMA ticks are reached: that is M-cycle A. The interrupt is in A+1 | 4.2, 4.6 |
| 13.3 | C | What must settle the timer before it acts: read or write of TIMA; write of DIV, TAC, TMA; STOP; a change of speed. A read of TIMA in A must give 00 | 4.4 to 4.9 |
| 13.4 | C | Serial: one event, with the formula of 5.6. SB is needed only if somebody reads it during the transfer: bits done = (falls of bit 7 so far) / 2; SB = (SB << 1 OR 1) that many times | 5.4 to 5.8 |
| 13.5 | C | OAM DMA: almost every game waits in HRAM until it is over. Copy all at M2 if no page of the source can change, keep "busy from M2 to M161", and go to the slow way only if the processor leaves HRAM in this time. On the CGB games run from ROM with a source in work memory: then only C000-FDFF and OAM are special | chapter 7 |
| 13.6 | C | HDMA: at the beginning of HBlank, 9 or 17 M-cycles and 16 bytes. Only if it is running and the processor is not in HALT (O18) | 8.10, 8.17 |
| 13.7 | C | Order if more things fall into one M-cycle: 1.1 | |

## 14. How the numbers were checked

A small model (processor, counter, timer, serial, the DMAs, speed switch, and lines with modes of fixed length) was
written from these facts only, and ran the test programs on a PC. It is in no repository. `+` marks facts that it needs.

- Same bytes as the console, all of them: an: timers/* (35 folders), serial/*, dma/* except the three below, memory/*
  except oam_echo_ram_lcd_on and the RP values of 11.3, interrupts/* about HALT, timer, serial and EI,
  cpu/speed_change_*. Each for DMG and CGB D, and in both speeds where the test does both. Two result files in timers/*
  come from another version of their program and cannot be compared: tac_set_enabled for the GBC, tma_set for the GB.
  Without the glitch of 4.12 tac_set_everything on the CGB differs in 512 values of 32,768, all from off to on.
- Passed: me: acceptance without ppu, SGB and the other models; misc boot_div, boot_hwio-C, unused_hwio-C. mi: all
  timer_*, div_*, dma_0x*, dma_timing_a, int_timer_*, poweron_* for registers of this sheet. sa: dma/*.
  ag: speed-switch/spsw-tima (both versions), -div, -stop-prefetch, caution/spsw-interrupts (both).
  mb: dma/hdma_timing-C; of all rules "x dots of mode 0, then y M-cycles" only the one of 8.13 passes it.
- Not the same: an: dma/dma_timing_lcd_on and memory/oam_echo_ram_lcd_on (they need exact modes, and the DMG one the
  damage of 2.11), dma/hdma_halt (somebody must press a button; O13), dma/hdma_valid_sources (the 2 bytes of 8.6), mb:
  dma/hdma_during_halt-C (one value: memory closes 1 M-cycle before STAT shows mode 3), ag: spsw-mode0 (needs exact
  modes; all but one of its values of LY agree).

Good order for the core: me: timer/*, oam_dma*, serial; an: timers/tac_set_everything, tima_set, tma_set;
an: serial/sio_irq_delay; an: dma/dma_valid_sources_*; an: dma/gdma_timing_fine, hdma_timing_fine, hdma_start*;
mb: hdma_timing-C; ag: speed-switch. The results of an: are files `real_gb.sav`, `real_gbc.sav` ...: compare them with the
cartridge RAM up to the bytes 12 34 56 78.

---

## Open

What nobody knows, or where sources disagree, and what our core does until somebody knows.

| No. | Question | Who needs it | Expected, needs a source | What would answer it |
|---|---|---|---|---|
| O1 | Video memory and HRAM at the start | games that use the logo | DMG: table of 9.4. CGB game: where the 48 bytes lie in HRAM is not known; logo tiles and the map of the big logo may be left, unknown. Taken: DMG the table; CGB the same tiles in bank 0, map all 0, attributes 0; no logo in HRAM | a ROM that prints 8000-9FFF and FF80-FFFE before it changes anything |
| O2 | Is the counter 1EA0 for every CGB game? | nobody, most likely | P says that the time depends on the head; for DMG games 4 clocks are seen. Taken: 1EA0 | an: sys_clocks_init_gbc_mode with other heads |
| O3 | LY, STAT and palette memory on the CGB at 0100 | a game that waits for VBlank first does not care | not known; the two palette indexes C8 and D0 are only proven with a DMG game. Taken: as on the DMG: line 153, dot 400 | the same, with STAT and LY read in a row of NOPs |
| O4 | SC at the start of a CGB game: P table says 7F, which means both clock bits are 1. Not tried | nobody | Taken: 7F on read, bits 1 and 0 set | read FF02 first |
| O5 | Wave memory at the start | `sound.md` | random on the DMG, 00 FF 00 FF ... on the CGB (general knowledge). Taken: what `sound.md` says | |
| O6 | OBP0, OBP1 at the start | games that forget to set them | P: most often 00 or FF; the DMG of mi: poweron_obp0_000, _obp1_000 gave FF. Taken: FF on the DMG, 00 on the CGB | |
| O7 | Writing OPRI after the start | nobody known | P: no effect, at least not at once, "to be verified". Taken: the bit is kept and read back, the order of objects stays that of the start. The PGB mode (bit 3 of KEY0) is left out | |
| O8 | TAC from off to on, CGB | nobody: one tick of TIMA | two machines of the same revision differ (4.12), revision E is not recorded. Taken: no tick, as on the DMG. So an: tac_set_everything must be compared without those pairs | |
| O9 | Does a write to DIV move the serial clock? | games that write DIV during a transfer; with nobody at the other end only the time of the interrupt | T 5.1 and 6: no, it has a counter that nothing can set back. That may rest on an: timers/div_reset_serial, which cannot decide: it sets bit 3 of IF by hand. All other tests with serial in an: and me: pass with both, none writes DIV in a transfer; boot_sclk_align shows only that both run in step after the start. Taken, against T: the same counter (from general knowledge, needs a source), so a write to DIV counts as a fall if bit 7 is 1 (fast: bit 2), and so does STOP | SC = 81, then DIV at known places, then the time of the interrupt |
| O10 | Writes of the processor during an OAM DMA | none that works on a console | proven: DMG, cartridge bus, lost (7.12). Not known: whether the byte spoils the DMA; CGB on a busy bus; CGB work memory with the strange bit 12. Taken: lost on a busy bus; in the case of 7.11 the write goes where the read would come from | dma_valid_sources with writes |
| O11 | OAM DMA while a block goes to video memory | a few CGB games may start both | not known: whether it goes on, and what it copies if both want the same bus. Taken: goes on, one byte per M-cycle, right bytes | |
| O12 | DMA whose pointer goes from FFFF to 0000 | none known | P: it stops, what the registers say then is not known. None of the tests named in this sheet does it, nor the simple way over 9FFF. Taken: 8.7, for both kinds of it; after the stop FF55 = FF | a GDMA to 9FF0 with 2 blocks, FF53 = 9F and FF53 = FF, then look at 8000 and FF55 |
| O13 | HDMA around STOP | none | an: dma/hdma_halt: on the GBC one block was copied between STOP and the next read of FF55, on the GBA SP none; and some lines after a speed switch FF55 was 78 on the GBC, which no rule explains (FF on the GBA SP). Taken: as HALT | |
| O14 | SC bit 7 = 0 written during a transfer | games that give up waiting for a partner | stops it, no interrupt; SB keeps what it has. Taken: so | |
| O15 | Exact M-cycle of the joypad interrupt | nobody | from M2 to M6 (6.5). Taken: M2 after a write; for a button the begin of a run of `gb_frame()`, where the player gives us the buttons: with the LCD on that is always line 144. A game that takes chance from DIV or LY in this interrupt gets less of it than on a console | |
| O16 | Screen going off: when exactly does the block of 8.16 go, and does it also go in an HBlank that has had its block? | nobody | Taken: in the M-cycle after the write to LCDC, always | |
| O17 | An interrupt ready, switch prepared, IME = 0, then STOP | none | P: the processor goes wild. Taken: as 10.7, without a dispatch | |
| O18 | HDMA: HBlank begins during HALT and the processor wakes before it ends, as with the STAT interrupt of mode 0 | games that wait for each line with HALT while an HDMA runs | not tried: in mb: the processor wakes at the start of a line, in mt: it is to sleep all the time. P VDMA says only that the transfer goes on when the processor does. Taken: the block goes at once after waking, as a start in HBlank does (8.14). With the other rule such a game would never finish its transfer | hdma_during_halt-C with the interrupt of mode 0 |
| O19 | The pointers of FF51-FF54 at the start | none | P VDMA: not known, and they cannot be read. Taken: 0 | |
| O20 | Writing SB during a transfer | none known | not described. Taken: it replaces what is in the shift register, the bits still to come are shifted into it | |
