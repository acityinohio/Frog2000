# The processor of the NES (2A03): fact sheet

What somebody needs to write this part: 6502 without decimal mode, DMA, interrupts, memory, controllers. In our own
words, from descriptions of the hardware. No source of an emulator was read for it. The sound channels and the frame
counter are in `apu.md`, the picture chip in `ppu.md`, the boards of the games in `cartridges.md`.

**Sources.** The short names are used below. The pages of the NESdev wiki (nesdev.org) were read on 2026-12-31 and
2027-01-01; this sheet was made from notes of them, not from the pages themselves.

| Short | Document |
|---|---|
| CPU, 2A03, ADR, CYC | wiki, "CPU", "2A03", "CPU addressing modes", "6502 cycle times" |
| FLAG, POW | wiki, "Status flags", "CPU power up state" |
| INT, IRQ, DMA | wiki, "CPU interrupts", "IRQ", "DMA" |
| UN1, UN2 | wiki, "CPU unofficial opcodes", "Programming with unofficial opcodes" |
| MAP, OPEN | wiki, "CPU memory map", "Open bus behavior" |
| CTRL, PAD | wiki, "Controller reading", "Standard controller" |
| REF | wiki, "Cycle reference chart" (also reached as "Clock rate") |
| C64 | `6502_cpu.txt`, kept on nesdev.org: an old text on the 6510 and its relatives in the C64, clock by clock |
| EN | Martin Korth, "Everynes" (problemkaputt.de), with the title of the chapter |
| COIN | the texts in `AccuracyCoin.asm` and its README, a test program for the console (MIT). Read later, for what was open |
| LIST | the lists `nes6502/v1` of github.com/SingleStepTests/65x02, and their README |

Left out on purpose: the C64 text shows pieces of program code in C for ADC, SBC, ARR and SBX, and packed test
programs. They were skipped, not read for this sheet.

**Marks.** No mark: the source says it of the NES. (C64) alone: said of the 6510; ADR says that the 2A03 has the same
modes with the same timing, so it counts here, but nobody is named who saw it on a NES. **[calc]**: calculated or
concluded here from other facts. **[?]**: the notes are not clear enough to be sure. **[from memory, to check]**: no
source of ours says it. A number like 19.3 in brackets points to an open question in section 19. Where EN and the wiki
do not agree, the wiki counts; section 18 has the list.

## 1. Words

- 1.1. `$` is hexadecimal. Bit 0 is the lowest. "Page" is 256 bytes with the same high byte. `H:L` is the address with
  high byte H and low byte L. Lines and dots of the picture count from 0.
- 1.2. **Clock** without another word is one clock of the processor. Each clock is one access to the bus, a read or a
  write; there is no clock without an access. (CPU) **Master clock** is the clock of the crystal, **dot** the clock of
  the picture chip. A clock has two halves, φ1 and then φ2.
- 1.3. **Get** and **put** are the two kinds of clocks of the DMA units: in a get clock they can read, in a put clock
  they can write. Get and put take turns, one clock each, and never stop. They are the first and the second half of
  one clock of the sound part ("APU clock" = 2 clocks). (DMA)
- 1.4. **Dummy** read or write: an access whose result nobody uses. It is on the bus like any other, so a register
  that does something when it is touched does it. (C64; EN, CPU Glitches)

## 2. Clock rates, and the processor beside the picture chip

- 2.1. The rates. (CPU, REF; EN, PPU Dimensions & Timings)

| | NTSC (2A03) | PAL (2A07) | Dendy (UA6527P) |
|---|---|---|---|
| Colour clock | 315/88 MHz = 3,579,545.45 Hz | 4,433,618.75 Hz | 4,433,618.75 Hz |
| Master clock = 6 x colour clock | 21,477,272.7 Hz | 26,601,712.5 Hz | 26,601,712.5 Hz |
| Master clocks for one clock | 12 | 16 | 15 |
| **Clock of the processor** | 1,789,772.7 Hz | 1,662,607.0 Hz | 1,773,447.5 Hz |
| Length of a clock | about 559 ns | about 601 ns | about 564 ns |
| Master clocks for one dot | 4 | 5 | 5 |
| **Dots for one clock** | 3 | 3.2 | 3 |

- 2.2. Lines and pictures. A line has 341 dots everywhere. (REF; EN, PPU Dimensions & Timings)

| | NTSC | PAL | Dendy |
|---|---|---|---|
| Clocks for one line | 113 2/3 | 106 9/16 | 113 2/3 |
| Lines in a picture | 262 | 312 | 312 |
| Dots in a picture | 89,342, and 89,341 in the short ones (2.3) | 106,392 | 106,392 |
| Clocks in a picture | 29,780 2/3, short 29,780 1/3 | 33,247 1/2 | 35,464 |
| Clocks in two pictures | 59,561 (one is short) | 66,495 | 70,928 |
| Pictures in a second | 60.0988 | 50.0070 | 50.0070 |
| Lines: picture, pause, vertical blank, pre-render | 240, 1, 20, 1 | 240, 1, 70, 1 | 240, 51, 20, 1 |
| From the NMI to the end of the vertical blank | 20 lines = 2,273 1/3 clocks | 70 lines = 7,459 3/8 | 2,273 1/3 |

The PAL chip shows only 239 of its 240 lines. (REF; EN)

- 2.3. On NTSC every second picture is one dot shorter, in the pre-render line, if the picture chip draws. If drawing
  is off there, all pictures have 89,342 dots. The PAL and Dendy chips never do it. The RGB chips (arcade) have the
  clocks of NTSC and always 89,342 dots. (REF; where exactly the dot is missing: `ppu.md`)
- 2.4. NTSC and Dendy: a clock is 3 whole dots, so the phase of power on stays. PAL: 5 clocks are 16 dots; they begin
  0, 3.2, 6.4, 9.6 and 12.8 dots after the first one, then it repeats. [calc]
- 2.5. The phase at power on is not the same each time. On NTSC a clock has 12 master clocks and a dot has 4, so the
  beginning of a clock can lie at 4 places in a dot. [from memory, to check] At which place of its clock an access
  reaches the picture chip is not in our sources: 19.1.
- 2.6. The two phases of get and put (1.3) are also a matter of chance at power on, and they do not depend on whether
  the number of a clock is even. (DMA)
- 2.7. How often the DMA of the samples can come: a byte of samples lasts 8 periods of the register `$4010`, at least
  8 x 54 = 432 clocks on NTSC and 8 x 50 = 400 on PAL, at most 3,424 and 3,184. ([calc] from EN, APU Channel 5;
  `apu.md` has the table)

## 3. Registers and flags

- 3.1. A, X, Y: 8 bits each. S: the stack pointer, 8 bits; the stack is `$0100` + S. PC: 16 bits. P: the flags. (EN,
  CPU Registers and Flags; MAP)
- 3.2. S points to the first free byte. A push writes to `$0100` + S and then takes 1 from S; a pull adds 1 to S and
  then reads. S goes round from `$00` to `$FF` and back inside the page; the high byte stays `$01`. (EN; the turn:
  [calc], S has 8 bits)
- 3.3. The flags. (FLAG)

| Bit | Name | |
|---|---|---|
| 7 | N | bit 7 of the result |
| 6 | V | signed overflow of ADC and SBC; bit 6 of the operand of BIT |
| 5 | - | no flag: 1 in each byte that is pushed |
| 4 | B | no flag: 1 in the byte pushed by PHP and BRK, 0 in the byte pushed by IRQ and NMI |
| 3 | D | can be set, cleared, pushed and pulled, and does nothing else |
| 2 | I | 1: IRQ is not taken. NMI, BRK and reset do not care |
| 1 | Z | the result is 0 |
| 0 | C | carry; after a subtraction or comparison 1 means "no borrow" |

- 3.4. PLP and RTI ignore bits 4 and 5 of the byte that they pull. (FLAG)
- 3.5. There is no decimal mode: ADC and SBC calculate in binary with D = 1 too. (CPU; EN, CPU Local Usage) So do the
  unofficial instructions that add or subtract: RRA, ISC, ARR. (UN1; for RRA and ISC [calc]) The input that sets V
  from outside (SO) is not there on the NES. (FLAG)
- 3.6. I is set by SEI, by each interrupt sequence, by BRK and by reset; cleared by CLI; loaded by PLP and RTI. CLI,
  SEI and PLP work one instruction late for the IRQ: 9.5. (FLAG, INT)

## 4. Power on and reset

- 4.1. The registers, tried on an NTSC console with an RP2A03G. (POW)

| | At power on | After reset |
|---|---|---|
| A, X, Y | 0 | as before |
| S | `$FD` (`$00` - 3) | 3 less than before |
| PC | from `$FFFC`, `$FFFD` | from `$FFFC`, `$FFFD` |
| I | 1 | 1 |
| N, V, D, Z, C | 0 | as before |

- 4.2. Reset is the interrupt sequence of 9.7 with reads in the place of the three writes: S goes down by 3 and the
  stack is not changed. I is set. (POW, INT) On the bus [calc]:

| Clock | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|
| Access | r PC | r PC | r `$0100`+S | r `$0100`+(S-1) | r `$0100`+(S-2) | R `$FFFC` | R `$FFFD` |

S - 1 and S - 2 stay in page 1 (3.2). At power on these are `$0100`, `$01FF`, `$01FE`. The length: 18.6, 19.13.

- 4.3. Registers of the sound part and the ports (POW; more in `apu.md`): at power on `$4000` - `$4013`, `$4015` and
  `$4017` are 0, so all channels are off and the IRQ of the frame counter is **on**. After a reset `$4015` is 0, of
  `$4011` only bit 0 is kept (EN: all 0; 19.18), the others are as before (for `$4000` - `$400F` [?]).
- 4.4. So the IRQ of the frame counter comes up without the game having done anything, and waits until I is 0.
  ([calc]; EN, APU Control) What get and put are then: 2.6, 19.13.
- 4.5. The 2 KB of RAM and the RAM of a cartridge have no fixed contents at power on, and keep theirs over a reset.
  (POW) Ours begins with four bytes 00 and four bytes FF in turn. With 00 everywhere one game (Paperboy 2) takes the
  first press of Start for a pause, because it reads `$01CE` before it writes there; with this pattern 145 games that
  were tried begin as they should. [test]

## 5. Arithmetic and flags

M is the operand (the byte from memory or the one in the instruction). "Z N from R" means: Z = 1 if R is 0, N = bit 7
of R. (FLAG; EN, CPU Arithmetic/Logical Operations, CPU Rotate and Shift Instructions; the formulas in C and V are the
usual ones, [calc] from what FLAG says)

- 5.1. Load, move, logic, count.

| Instruction | Result | Flags |
|---|---|---|
| TAX, TAY, TXA, TYA, TSX | as the name says | Z N from the new value |
| **TXS** | S = X | **none** |
| STA, STX, STY, PHA, PHP | memory = register; PHP: P with bits 4 and 5 = 1 | none |
| LDA, LDX, LDY, PLA | register = M; PLA: A = byte from the stack | Z N from it |
| PLP | P = byte from the stack (3.4) | all |
| AND, ORA, EOR | A = A and / or / exclusive or M | Z N from A |
| BIT | nothing is stored | Z = 1 if (A and M) is 0; N = bit 7 of M; V = bit 6 of M |
| INC, DEC | memory = M + 1, M - 1 (8 bits) | Z N from it; C stays |
| INX, INY, DEX, DEY | register + 1, - 1 (8 bits) | Z N from it; C stays |

- 5.2. Add, subtract, compare.

| Instruction | Result | C | V | Z N |
|---|---|---|---|---|
| ADC | A = A + M + C | carry out of bit 7 | see below | from the new A |
| SBC | A = A + (M with all bits turned over) + C | carry out of bit 7: 1 if nothing was borrowed | see below | new A |
| CMP, CPX, CPY | register - M, without C, not stored | 1 if register >= M, without sign | stays | the 8 bits |

V of ADC: 1 if A and M have the same bit 7 and the result has the other one. V of SBC: the same with M turned over,
that is, A and M have different bits 7 and the result has not that of A.

- 5.3. Shift. The bit that goes out goes to C. Z N from the result. To the left (bit 0 to bit 1): **ASL**, 0 comes in;
  **ROL**, the C from before comes in. To the right: **LSR**, 0 comes in, so N becomes 0; **ROR**, the C from before
  comes in.
- 5.4. Flags alone: CLC, SEC, CLI, SEI, CLD, SED, CLV. There is no instruction that only sets V. (FLAG)
- 5.5. Jumps and returns change no flag, except RTI, which loads all from the stack, and BRK, which sets I. (EN, CPU
  Jump and Control Instructions)

## 6. The 256 operation codes

- 6.1. The modes. `d` is the byte after the operation code, `a` the 16 bits after it, low byte first. (ADR; EN, CPU
  Memory Addressing)

| Mode | Written | Address |
|---|---|---|
| imp, acc | - | none; acc works on A |
| imm | `#n` | the operand is the byte after the operation code |
| zp | `d` | `$00:d` |
| zpx, zpy | `d,X` `d,Y` | `$00`:(d + X) or (d + Y), only the low 8 bits: never leaves page 0 |
| abs | `a` | a |
| abx, aby | `a,X` `a,Y` | a + X, a + Y, 16 bits |
| izx | `(d,X)` | low byte at `$00`:(d + X), high byte at `$00`:(d + X + 1), both sums in 8 bits |
| izy | `(d),Y` | low byte at `$00`:d, high byte at `$00`:(d + 1) in 8 bits; then + Y, 16 bits |
| ind | `(a)` | only JMP: low byte at a, high byte at a + 1 **in the same page** (7.7) |
| rel | | address of the next instruction + the byte as a signed number |

- 6.2. How to read the table: the code is the one at the left plus the number above. Then name, mode, **bytes**,
  **clocks**, **kind**. `+p`: 1 clock more if the index crosses a page. `+b`: 1 more if the branch is taken, and 1
  more again if its target lies in another page than the **next** instruction. Kind: R read, W write, M
  read-modify-write, S stack, J jump, B branch, X stops, `-` only registers. For W and M the clock for the page is
  always in the number. `*`: not official. `**`: not official and not stable (8.8, 8.9). The flags are in sections 5
  and 8. (CYC, UN1, UN2; EN; checked: 20.1)
- 6.3. 151 codes are official, 105 are not. [calc] All work the same way on 2A03 and 2A07. (CPU)
- 6.4. Other names for the unofficial ones: SLO = ASO; RLA = RLN; SRE = LSE; RRA = RRD; DCP = DCM; ISC = ISB, INS; ALR
  = ASR; AXS = SBX; LXA = LAX #n, ATX; ANE = XAA; SHA = AHX, AXA; TAS = SHS; SHX = SXA; SHY = SYA; LAS = LAR; JAM =
  STP, KIL, HLT. (UN1, C64, EN; names that are in none of them: [from memory, to check])

| | +0 | +1 | +2 | +3 |
|---|---|---|---|---|
| `00` | BRK imp 2 7 S | ORA izx 2 6 R | JAM imp 1 - X * | SLO izx 2 8 M * |
| `04` | NOP zp 2 3 R * | ORA zp 2 3 R | ASL zp 2 5 M | SLO zp 2 5 M * |
| `08` | PHP imp 1 3 S | ORA imm 2 2 R | ASL acc 1 2 - | ANC imm 2 2 R * |
| `0C` | NOP abs 3 4 R * | ORA abs 3 4 R | ASL abs 3 6 M | SLO abs 3 6 M * |
| `10` | BPL rel 2 2+b B | ORA izy 2 5+p R | JAM imp 1 - X * | SLO izy 2 8 M * |
| `14` | NOP zpx 2 4 R * | ORA zpx 2 4 R | ASL zpx 2 6 M | SLO zpx 2 6 M * |
| `18` | CLC imp 1 2 - | ORA aby 3 4+p R | NOP imp 1 2 - * | SLO aby 3 7 M * |
| `1C` | NOP abx 3 4+p R * | ORA abx 3 4+p R | ASL abx 3 7 M | SLO abx 3 7 M * |
| `20` | JSR abs 3 6 S | AND izx 2 6 R | JAM imp 1 - X * | RLA izx 2 8 M * |
| `24` | BIT zp 2 3 R | AND zp 2 3 R | ROL zp 2 5 M | RLA zp 2 5 M * |
| `28` | PLP imp 1 4 S | AND imm 2 2 R | ROL acc 1 2 - | ANC imm 2 2 R * |
| `2C` | BIT abs 3 4 R | AND abs 3 4 R | ROL abs 3 6 M | RLA abs 3 6 M * |
| `30` | BMI rel 2 2+b B | AND izy 2 5+p R | JAM imp 1 - X * | RLA izy 2 8 M * |
| `34` | NOP zpx 2 4 R * | AND zpx 2 4 R | ROL zpx 2 6 M | RLA zpx 2 6 M * |
| `38` | SEC imp 1 2 - | AND aby 3 4+p R | NOP imp 1 2 - * | RLA aby 3 7 M * |
| `3C` | NOP abx 3 4+p R * | AND abx 3 4+p R | ROL abx 3 7 M | RLA abx 3 7 M * |
| `40` | RTI imp 1 6 S | EOR izx 2 6 R | JAM imp 1 - X * | SRE izx 2 8 M * |
| `44` | NOP zp 2 3 R * | EOR zp 2 3 R | LSR zp 2 5 M | SRE zp 2 5 M * |
| `48` | PHA imp 1 3 S | EOR imm 2 2 R | LSR acc 1 2 - | ALR imm 2 2 R * |
| `4C` | JMP abs 3 3 J | EOR abs 3 4 R | LSR abs 3 6 M | SRE abs 3 6 M * |
| `50` | BVC rel 2 2+b B | EOR izy 2 5+p R | JAM imp 1 - X * | SRE izy 2 8 M * |
| `54` | NOP zpx 2 4 R * | EOR zpx 2 4 R | LSR zpx 2 6 M | SRE zpx 2 6 M * |
| `58` | CLI imp 1 2 - | EOR aby 3 4+p R | NOP imp 1 2 - * | SRE aby 3 7 M * |
| `5C` | NOP abx 3 4+p R * | EOR abx 3 4+p R | LSR abx 3 7 M | SRE abx 3 7 M * |
| `60` | RTS imp 1 6 S | ADC izx 2 6 R | JAM imp 1 - X * | RRA izx 2 8 M * |
| `64` | NOP zp 2 3 R * | ADC zp 2 3 R | ROR zp 2 5 M | RRA zp 2 5 M * |
| `68` | PLA imp 1 4 S | ADC imm 2 2 R | ROR acc 1 2 - | ARR imm 2 2 R * |
| `6C` | JMP ind 3 5 J | ADC abs 3 4 R | ROR abs 3 6 M | RRA abs 3 6 M * |
| `70` | BVS rel 2 2+b B | ADC izy 2 5+p R | JAM imp 1 - X * | RRA izy 2 8 M * |
| `74` | NOP zpx 2 4 R * | ADC zpx 2 4 R | ROR zpx 2 6 M | RRA zpx 2 6 M * |
| `78` | SEI imp 1 2 - | ADC aby 3 4+p R | NOP imp 1 2 - * | RRA aby 3 7 M * |
| `7C` | NOP abx 3 4+p R * | ADC abx 3 4+p R | ROR abx 3 7 M | RRA abx 3 7 M * |
| `80` | NOP imm 2 2 R * | STA izx 2 6 W | NOP imm 2 2 R * | SAX izx 2 6 W * |
| `84` | STY zp 2 3 W | STA zp 2 3 W | STX zp 2 3 W | SAX zp 2 3 W * |
| `88` | DEY imp 1 2 - | NOP imm 2 2 R * | TXA imp 1 2 - | ANE imm 2 2 R ** |
| `8C` | STY abs 3 4 W | STA abs 3 4 W | STX abs 3 4 W | SAX abs 3 4 W * |
| `90` | BCC rel 2 2+b B | STA izy 2 6 W | JAM imp 1 - X * | SHA izy 2 6 W ** |
| `94` | STY zpx 2 4 W | STA zpx 2 4 W | STX zpy 2 4 W | SAX zpy 2 4 W * |
| `98` | TYA imp 1 2 - | STA aby 3 5 W | TXS imp 1 2 - | TAS aby 3 5 W ** |
| `9C` | SHY abx 3 5 W ** | STA abx 3 5 W | SHX aby 3 5 W ** | SHA aby 3 5 W ** |
| `A0` | LDY imm 2 2 R | LDA izx 2 6 R | LDX imm 2 2 R | LAX izx 2 6 R * |
| `A4` | LDY zp 2 3 R | LDA zp 2 3 R | LDX zp 2 3 R | LAX zp 2 3 R * |
| `A8` | TAY imp 1 2 - | LDA imm 2 2 R | TAX imp 1 2 - | LXA imm 2 2 R ** |
| `AC` | LDY abs 3 4 R | LDA abs 3 4 R | LDX abs 3 4 R | LAX abs 3 4 R * |
| `B0` | BCS rel 2 2+b B | LDA izy 2 5+p R | JAM imp 1 - X * | LAX izy 2 5+p R * |
| `B4` | LDY zpx 2 4 R | LDA zpx 2 4 R | LDX zpy 2 4 R | LAX zpy 2 4 R * |
| `B8` | CLV imp 1 2 - | LDA aby 3 4+p R | TSX imp 1 2 - | LAS aby 3 4+p R * |
| `BC` | LDY abx 3 4+p R | LDA abx 3 4+p R | LDX aby 3 4+p R | LAX aby 3 4+p R * |
| `C0` | CPY imm 2 2 R | CMP izx 2 6 R | NOP imm 2 2 R * | DCP izx 2 8 M * |
| `C4` | CPY zp 2 3 R | CMP zp 2 3 R | DEC zp 2 5 M | DCP zp 2 5 M * |
| `C8` | INY imp 1 2 - | CMP imm 2 2 R | DEX imp 1 2 - | AXS imm 2 2 R * |
| `CC` | CPY abs 3 4 R | CMP abs 3 4 R | DEC abs 3 6 M | DCP abs 3 6 M * |
| `D0` | BNE rel 2 2+b B | CMP izy 2 5+p R | JAM imp 1 - X * | DCP izy 2 8 M * |
| `D4` | NOP zpx 2 4 R * | CMP zpx 2 4 R | DEC zpx 2 6 M | DCP zpx 2 6 M * |
| `D8` | CLD imp 1 2 - | CMP aby 3 4+p R | NOP imp 1 2 - * | DCP aby 3 7 M * |
| `DC` | NOP abx 3 4+p R * | CMP abx 3 4+p R | DEC abx 3 7 M | DCP abx 3 7 M * |
| `E0` | CPX imm 2 2 R | SBC izx 2 6 R | NOP imm 2 2 R * | ISC izx 2 8 M * |
| `E4` | CPX zp 2 3 R | SBC zp 2 3 R | INC zp 2 5 M | ISC zp 2 5 M * |
| `E8` | INX imp 1 2 - | SBC imm 2 2 R | NOP imp 1 2 - | SBC imm 2 2 R * |
| `EC` | CPX abs 3 4 R | SBC abs 3 4 R | INC abs 3 6 M | ISC abs 3 6 M * |
| `F0` | BEQ rel 2 2+b B | SBC izy 2 5+p R | JAM imp 1 - X * | ISC izy 2 8 M * |
| `F4` | NOP zpx 2 4 R * | SBC zpx 2 4 R | INC zpx 2 6 M | ISC zpx 2 6 M * |
| `F8` | SED imp 1 2 - | SBC aby 3 4+p R | NOP imp 1 2 - * | ISC aby 3 7 M * |
| `FC` | NOP abx 3 4+p R * | SBC abx 3 4+p R | INC abx 3 7 M | ISC abx 3 7 M * |

## 7. What is on the bus in each clock

All of this section: C64 (its tables, clock by clock), with the numbers of clocks from CYC, UN1 and UN2, if nothing
else is said.

- 7.1. How to read the tables. `0:d` is `$0000` + d, `1:S` is `$0100` + S. **R**, **W**: a read or write that counts.
  **r**: a dummy read, the value is thrown away. **w**: a dummy write, of the old value (7.4). PC is the address of
  the operation code. `d` the byte after it; L and H the low and the high byte of the address that is in the
  instruction or in the pointer. `L+i`: L plus the index, only the low 8 bits. `H'` is H, plus 1 if L plus the index
  was more than `$FF`. So `H:L+i` is the address **before** the high byte is put right, and `H':L+i` the right one. EA
  is the address from 6.1. "(...)": the clock is only there if a page is crossed.
- 7.2. Modes that touch no memory have 2 clocks. imp and acc (kind -): R PC, r PC+1, and PC stays there. imm: R PC, R
  PC+1.
- 7.3. Modes with an address.

| Mode | Kind | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|---|
| zp | R | R PC | R PC+1 | R `0:d` | | | | | |
| zp | W | R PC | R PC+1 | W `0:d` | | | | | |
| zp | M | R PC | R PC+1 | R `0:d` | w `0:d` | W `0:d` | | | |
| zpx, zpy | R | R PC | R PC+1 | r `0:d` | R `0:d+i` | | | | |
| zpx, zpy | W | R PC | R PC+1 | r `0:d` | W `0:d+i` | | | | |
| zpx | M | R PC | R PC+1 | r `0:d` | R `0:d+X` | w `0:d+X` | W `0:d+X` | | |
| abs | R | R PC | R PC+1 | R PC+2 | R `a` | | | | |
| abs | W | R PC | R PC+1 | R PC+2 | W `a` | | | | |
| abs | M | R PC | R PC+1 | R PC+2 | R `a` | w `a` | W `a` | | |
| abx, aby | R | R PC | R PC+1 | R PC+2 | R `H:L+i` | (R `H':L+i`) | | | |
| abx, aby | W | R PC | R PC+1 | R PC+2 | r `H:L+i` | W `H':L+i` | | | |
| abx, aby | M | R PC | R PC+1 | R PC+2 | r `H:L+i` | R `H':L+i` | w `H':L+i` | W `H':L+i` | |
| izx | R | R PC | R PC+1 | r `0:d` | R `0:d+X` | R `0:d+X+1` | R EA | | |
| izx | W | R PC | R PC+1 | r `0:d` | R `0:d+X` | R `0:d+X+1` | W EA | | |
| izx | M | R PC | R PC+1 | r `0:d` | R `0:d+X` | R `0:d+X+1` | R EA | w EA | W EA |
| izy | R | R PC | R PC+1 | R `0:d` | R `0:d+1` | R `H:L+Y` | (R `H':L+Y`) | | |
| izy | W | R PC | R PC+1 | R `0:d` | R `0:d+1` | r `H:L+Y` | W `H':L+Y` | | |
| izy | M | R PC | R PC+1 | R `0:d` | R `0:d+1` | r `H:L+Y` | R `H':L+Y` | w `H':L+Y` | W `H':L+Y` |

In the rows of kind R for abx, aby and izy the access to `H:L+i` is the real one if no page is crossed; if one is
crossed it is a dummy read and the next clock is the real one. Stores and M do the dummy read **always**, also when no
page is crossed: then it goes to the right address. The five odd stores (8.9) have other addresses in the last clock.

- 7.4. Instructions of kind M write twice: first the value that they have read, unchanged, in the clock right after
  the read; then the new one. (C64; DMA says the same of `INC $4014`) EN has it otherwise: 18.1.
- 7.5. Stack, jump and return.

| | 1 | 2 | 3 | 4 | 5 | 6 |
|---|---|---|---|---|---|---|
| PHA, PHP | R PC | r PC+1 | W `1:S` | | | |
| PLA, PLP | R PC | r PC+1 | r `1:S` | R `1:S+1` | | |
| JSR `a` | R PC | R PC+1 (L) | r `1:S` | W `1:S` (high byte) | W `1:S-1` (low byte) | R PC+2 (H) |
| RTS | R PC | r PC+1 | r `1:S` | R `1:S+1` (low) | R `1:S+2` (high) | r at the address pulled |
| RTI | R PC | r PC+1 | r `1:S` | R `1:S+1` (P) | R `1:S+2` (low) | R `1:S+3` (high) |
| JMP `a` | R PC | R PC+1 (L) | R PC+2 (H) | | | |
| JMP `(a)` | R PC | R PC+1 (L) | R PC+2 (H) | R `H:L` (low) | R `H:L+1` (high) | |

S is the stack pointer before the instruction; all sums with it stay in page 1 (3.2). BRK and the interrupts: 9.7.

- 7.6. JSR pushes the address of its own last byte, PC + 2, and it reads that byte only after the two pushes. RTS goes
  on at the address that it pulled, plus 1. RTI goes on at the address that it pulled. (C64; EN)
- 7.7. `JMP (a)`: the 1 in `H:L+1` is added to the low byte only. With a = `$03FF` the high byte comes from `$0300`.
  (C64; EN)
- 7.8. Branches. T is the target, PC + 2 + the signed byte.

| | 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| not taken | R PC | R PC+1 | | |
| taken, T in the page of PC+2 | R PC | R PC+1 | r PC+2 | |
| taken, T in another page | R PC | R PC+1 | r PC+2 | r (high byte of PC+2):(low byte of T) |

The next clock is the fetch of the next operation code. The C64 text counts that fetch as the last clock of the
branch, so its tables have one row more. (C64; [calc])

- 7.9. PC goes round from `$FFFF` to `$0000`. [calc: 16 bits] That ADC, EOR and others finish their calculation while
  the next code is fetched (C64, UN2) cannot be seen from outside.
- 7.10. What a dummy access does to registers. [calc] from 7.3 and section 15:

| Instruction | Accesses after the fetches | Effect |
|---|---|---|
| `LDA $20F2,X`, X = `$10` | r `$2002`, R `$2102` (= `$2002`) | the status is read twice; the second time bit 7 is 0 |
| `LDA $2007` or NOP `$0C` with `$2007` | R `$2007` | the video address goes on once, also for the NOP (8.3) |
| `STA $2000,X`, X = 7 | r `$2007`, W `$2007` | the address goes on twice |
| `STA $4000,X`, X = `$15` | r `$4015`, W `$4015` | the read clears the flag of the frame IRQ |
| `STA $4000,X`, X = `$16` | r `$4016`, W `$4016` | port 1 gets a clock, then the strobe is written |
| `INC $2007` | R, w, W `$2007` | one read and two writes in three clocks in a row (18.1) |
| `INC $4014` | R, w, W `$4014` | the sprite DMA takes the page of the second write (11.5) |
| `INC $E000` | R, w, W `$E000` | a mapper register is written twice; some boards ignore the second: `cartridges.md` |

- 7.11. Also the dummy read of the byte after a one-byte instruction (PC+1), and those of a taken branch, are real
  reads. A program that runs close to `$2000` - `$401F` would touch registers with them. [calc]
- 7.12. At most three writes come one after the other. (C64) Which [calc]: 3 in BRK, IRQ and NMI (clocks 3 - 5); 2 at
  the end of kind M and in JSR (clocks 4, 5); otherwise 1. The clock after them is always a read. It matters for the
  DMA (10.5).

## 8. Unofficial instructions

- 8.1. They come from the way the processor decodes: many codes switch on parts of two instructions at once, and the
  result is the sum of both. Games use some of them, so all are needed. (UN1)
- 8.2. **Stop** (JAM): the processor stops until a reset. (UN1) No interrupt is taken [calc]; EN is not sure. EN says
  that the data bus is then `$FF`. What is on the bus: 19.12.
- 8.3. **NOP** with an operand: does everything on the bus that a read in this mode does (7.3), with the dummy reads,
  and throws the value away. No register and no flag changes. (UN1, UN2; EN)
- 8.4. **Change of memory plus arithmetic**: the bus of kind M; the value that is written last is also the operand of
  the second part. (UN1, UN2; EN, CPU Illegal Opcodes)

| Name | Memory | Then | Flags at the end |
|---|---|---|---|
| SLO | ASL | A = A or new value | C from the shift, Z N from A |
| RLA | ROL | A = A and new value | C from the shift, Z N from A |
| SRE | LSR | A = A exclusive or new value | C from the shift, Z N from A |
| RRA | ROR | ADC of the new value, with the C that came out of ROR | C V Z N from the ADC |
| DCP | DEC | CMP of A with the new value | C Z N from the CMP |
| ISC | INC | SBC of the new value, with the C from before | C V Z N from the SBC |

- 8.5. **SAX**: memory = A and X. No flags. **LAX**: A = X = M, Z N from it. (UN2; EN)
- 8.6. **With an immediate operand**, 2 clocks each. (UN2; EN)

| Code | Name | Result | Flags |
|---|---|---|---|
| `0B`, `2B` | ANC | A = A and M | Z N from A; C = N |
| `4B` | ALR | A = (A and M), shifted to the right by one, 0 comes in | C = bit 0 of (A and M); Z from A; N = 0 |
| `6B` | ARR | A = (A and M), shifted to the right by one, the old C comes in at bit 7 | see 8.7 |
| `CB` | AXS | X = (A and X) - M, without the old C; A stays | C = 1 if (A and X) >= M; Z N from X; V stays |
| `EB` | SBC | as `E9` | as `E9` |
| `8B` | ANE | A = (A or K) and X and M | Z N from A |
| `AB` | LXA | A = X = (A or K) and M | Z N from A |

- 8.7. ARR: Z N from the new A; C = bit 6 of the new A; V = bit 6 exclusive or bit 5 of the new A. The special rules
  for decimal mode are not there on the NES. (UN2; EN says the same in other words)
- 8.8. ANE and LXA are not stable. K is not a number but what the lines inside happen to have; it can depend on the
  chip and on the temperature. C64 gives K = `$EE`, sometimes `$FE` and others, on a C64; EN gives formulas that are
  the same as K = `$FF`. A multicart (mapper 242) needs the right result of `8B`. (UN1, UN2, C64, EN) Which K: 19.6.
- 8.9. **The odd stores.** H is the high byte before the index is added: the third byte of the instruction, or for
  `93` the byte from `0:d+1`. Q is the value of the registers: Y for SHY (`9C`, abx); X for SHX (`9E`, aby); A and X
  for SHA (`9F`, aby; `93`, izy) and TAS (`9B`, aby). TAS also sets S = A and X, without (H + 1). They have the clocks
  of a store in their mode: 5, for `93` 6. No flags. (UN2; EN)

| | Value written | Address of the last clock |
|---|---|---|
| no page crossed | Q and (H + 1) | `H:L+i` |
| page crossed | Q and (H + 1) | (Q and (H + 1)):`L+i` |
| a DMA stops the processor at the dummy read before (clock 4, `93`: clock 5) | Q | as in the rows above |

COIN has seen SHA and TAS behave in four ways on different consoles, and takes each; SHX and SHY only as above. That the
part "and (H + 1)" drops out with a DMA is measured for all five. (COIN)

The address in the second row is the usual `H':L+i` with its high byte put through "and Q". The sources say this of
SHX and SHY (UN2); for SHA and TAS it is [calc]. Of the third row UN2 only says that the value is another one; that
the part "and (H + 1)" drops out follows from EN ("sometimes") and is [calc]. Open: 19.7.

- 8.10. **LAS** (`BB`, aby, kind R): A = X = S = M and S; Z N from it. 4 clocks, 5 if a page is crossed. (C64; EN)

## 9. Interrupts

- 9.1. The three inputs. All are active when the line is low. (INT, IRQ, MAP)

| Input | Looks at | Who pulls | Vector |
|---|---|---|---|
| NMI | the **edge** from high to low | the picture chip | `$FFFA`, `$FFFB` |
| RESET | the line | the console | `$FFFC`, `$FFFD` |
| IRQ | the **level**, and only if I = 0 | frame counter, DMC, cartridge | `$FFFE`, `$FFFF`, the same as BRK |

- 9.2. **NMI.** In φ2 of each clock the processor compares the line with the clock before. If it fell, a signal inside
  goes up in φ1 of the next clock and stays up until the NMI is taken. So one edge gives one NMI, even if the line
  stays low, and an edge is never forgotten because other instructions are running. (INT)
- 9.3. **IRQ.** If the line is low in φ2 of a clock, a signal inside is up during the next clock, and only that one.
  If the line is high again before the processor looks, no interrupt comes. If it is still low when the handler ends,
  the next one comes. (INT; EN)
- 9.4. **When the processor looks.** Not in the last clock of an instruction, but at the end of the clock before it:
  what the lines were at the end of the second last clock decides. (INT) So with an instruction of n clocks: if the
  line falls in clock 1 to n - 1, the sequence (9.7) begins right after this instruction. If it falls in clock n, the
  **next** instruction is done as well, then the sequence. For an instruction of 2 clocks only clock 1 is in time.
  [calc] For the IRQ only the level in clock n - 1 counts (9.3); an NMI edge is kept from any earlier clock (9.2).
- 9.5. **Instructions that differ.** (INT; the clocks: [calc])

| Instruction | Looks at the end of clock | With which I |
|---|---|---|
| CLI, SEI | 1 | the old one; I changes in clock 2 |
| PLP | 3 | the old one; I changes in clock 4 |
| RTI | 5 | the **new** one, pulled in clock 4 |
| branch, not taken (2 clocks) | 1 | |
| branch, taken, same page (3 clocks) | **1 only**, not 2 | |
| branch, taken, other page (4 clocks) | **1 and 3**; one of them is enough | |
| BRK, and the sequence of IRQ and NMI | not at all | |

- 9.6. What follows. [calc] from 9.4 and 9.5; the first three are also in INT.
  - An IRQ that waits while CLI or PLP opens the way is taken after the **next** instruction, not at once.
  - An IRQ that waits with I = 0 is still taken after SEI. The P on the stack then has I = 1. So `CLI`, `SEI` in a row
    let one IRQ through, after SEI.
  - An IRQ that waits when RTI brings back I = 0 is taken right after RTI, without one instruction of the main
    program.
  - A line that falls in clock 2 of a taken branch in the same page waits for the end of the instruction after it.
  - After a sequence at least one instruction of the handler is done before the next sequence.
- 9.7. **The sequence**: 7 clocks. (INT)

| Clock | BRK | IRQ, NMI |
|---|---|---|
| 1 | R PC: the code `00` | r PC: the code of the next instruction is fetched and thrown away; `00` takes its place |
| 2 | r PC+1 | r PC, the same address again |
| 3 | W `1:S` high byte of PC + 2 | W `1:S` high byte of PC |
| 4 | W `1:S-1` low byte of PC + 2 | W `1:S-1` low byte of PC |
| | here the vector is chosen: 9.8 | the same |
| 5 | W `1:S-2` P with bit 5 = 1, bit 4 (B) = **1** | W `1:S-2` P with bit 5 = 1, bit 4 (B) = **0** |
| 6 | R vector, low byte; I becomes 1 | the same |
| 7 | R vector + 1, high byte | the same |

The P that is pushed has the I from before. D and the other flags stay. PC is here the address of BRK, or of the
instruction that is not done. S goes down by 3.

- 9.8. **The vector is chosen after clock 4, not at the beginning** ("hijacking"). Whoever began the sequence: if the
  signal of an NMI is up by then, the vector is `$FFFA`, and this NMI counts as taken. (INT) An edge in the last clock
  of the instruction before is the same as one in clock 1. [calc]

| Began as | NMI edge in clock 1 - 4 | NMI edge in clock 5 - 7 | IRQ line low in clock 1 - 4 |
|---|---|---|---|
| BRK | vector `$FFFA`; the pushed P has B = 1 | `$FFFE`, then see below | `$FFFE`, B = 1: nothing to see |
| IRQ | vector `$FFFA`; B = 0 | `$FFFE`, then see below | no change |

An edge in clock 5 - 7 is kept: the first instruction of the handler is done, then the NMI comes. ([calc] from 9.2,
9.6) When NMI has taken over a BRK, the BRK is lost, unless the handler looks at bit 4 on the stack. An IRQ that lost
to an NMI is not lost as long as its line stays low.

- 9.9. If NMI and IRQ both wait at the end of an instruction, the NMI is taken. The IRQ comes when I is 0 again and
  the line is still low: normally right after the RTI of the NMI. (INT; [calc])
- 9.10. The IRQ sources inside the 2A03. Frame counter: on with `$4017` bits 7, 6 = 0 0, off if one of them is 1; the
  flag is cleared by reading `$4015`. End of the samples (DMC): on with `$4010` bit 7 = 1, off with 0; the flag is
  cleared by writing `$4015`, or `$4010` with bit 7 = 0. Both and the cartridge pull the same line; it is low as long
  as one of them pulls. (IRQ; EN, APU Channel 5, APU Control; more in `apu.md`)
- 9.11. From an edge of the NMI to the fetch of the first instruction of the handler, in clocks after the clock of the
  edge, if no DMA comes between: 9 if the edge comes in clock n - 1 of an instruction (clock n, 7 for the sequence,
  then the fetch). If it comes in clock n, 8 and the clocks of the next instruction, so 10 to 16. In clock 2 of a
  taken branch in the same page one more. In clock 1 - 4 of a sequence that it takes over only 7 - 4. [calc]

## 10. DMA: how the processor is stopped

- 10.1. The 2A03 has two DMA units: one copies 256 bytes to the sprite memory (section 11), one fetches the bytes of
  the samples, "DMC" (section 12). Both stop the processor through its input RDY. (DMA)
- 10.2. The processor can only be stopped in a clock in which it reads. A write goes through, and the unit tries again
  in the next clock, until it meets a read. (DMA, C64)
- 10.3. The clock in which the stop succeeds is the **halt clock**: the processor puts its address on the bus and
  reads, but does not go on. From then on it repeats this same read in each clock in which no DMA unit uses the bus.
  When the DMA is over, it does the read once more; only this last one counts. (DMA) On the 2A03 all these reads can
  be seen from outside: section 14. On the 2A07: 14.8.
- 10.4. A unit reads only in get clocks and writes only in put clocks. If the kind is the wrong one, it waits one
  clock (**alignment clock**). (DMA)
- 10.5. How long a stop can be put off: 0 to 3 clocks, by the writes of 7.12. An odd number turns a put clock into a
  get clock and back. (DMA) Where the processor stops then [calc]: after 1 write (stores, PHA, PHP) or 2 writes (kind
  M) at the fetch of the next operation code; after the 2 writes of JSR at its last clock, R PC+2; after the 3 writes
  of BRK, IRQ and NMI at the low byte of the vector.
- 10.6. What a DMA takes from the processor is only the clocks between the halt clock and the last clock of the DMA,
  both counted. The clocks of writes that put it off are normal work. [calc]

## 11. DMA of the sprites (`$4014`)

- 11.1. A write of `xx` to `$4014` copies `$xx00` - `$xxFF` to the sprite memory: each byte is a read in a get clock
  and a write to `$2004` in the put clock after it. (DMA)
- 11.2. The unit tries to stop the processor in the first clock after the write, normally the fetch of the next
  operation code. (DMA) It takes **513 clocks**, or **514** if the halt clock is a get clock. (DMA, REF)

| Clock after the write | Write in a get clock: 513 | Write in a put clock: 514 |
|---|---|---|
| +1 | put: halt, r A | get: halt, r A |
| +2 | get: R `$xx00` | put: alignment, r A |
| +3 | put: W `$2004` | get: R `$xx00` |
| ... | | |
| +513 | put: W `$2004`, byte `$FF` | get: R `$xxFF` |
| +514 | get: R A, the processor goes on | put: W `$2004` |
| +515 | | get: R A, the processor goes on |

A is the address at which the processor was stopped.

- 11.3. So after a sprite DMA the first clock of the processor is always a get clock, if no DMC DMA comes at its end.
  (CTRL; [calc]) Programs use it: 14.9.
- 11.4. The bytes go through `$2004` as if the program wrote them: the first one goes to the address in `$2003`, which
  goes on by 1 each time and from `$FF` to `$00`. (EN, PPU SPR-RAM Access Registers; more in `ppu.md`)
- 11.5. If `$4014` is written again before the unit could stop the processor, the last value counts. Only kind M can
  do that: `INC $4014` writes twice in a row; the try after the first write meets the second one and fails. There is
  one DMA, from the page of the second value. (DMA; [calc])
- 11.6. The source can be every page. Reads have their effects as always, for example from `$2007` in page `$20`.
  [calc] Page `$40`: 14.7.

## 12. DMA of the samples (DMC)

- 12.1. It fetches one byte. There are two cases. (DMA)

| | Load | Reload |
|---|---|---|
| When | a write to `$4015` with bit 4 = 1; buffer empty, bytes left | the buffer ran empty in play; bytes left |
| Tries to stop the processor | in a **get** clock | in a **put** clock |
| Which one | the one in the second APU clock after the write (12.2) | 19.3 |
| Length if nothing puts it off | 3 clocks | 4 clocks |

- 12.2. Load, if W is the clock of the write to `$4015`. W is a put clock: try in W + 3, the byte is read in W + 5,
  the processor goes on in W + 6. W is a get clock: W + 4, W + 6, W + 7. (DMA: "3rd or 4th clock"; which of the two:
  [calc], and the example there agrees)
- 12.3. The parts: halt, dummy, alignment if needed, then the read in a get clock. In the first three the processor
  repeats its read of A. (DMA)

| | Halt clock is a get clock | Halt clock is a put clock |
|---|---|---|
| 1 | get: halt, r A | put: halt, r A |
| 2 | put: dummy, r A | get: dummy, r A |
| 3 | get: R sample byte | put: alignment, r A |
| 4 | put: R A, the processor goes on | get: R sample byte |
| 5 | | put: R A, the processor goes on |
| **Taken from the processor** | **3 clocks** | **4 clocks** |

- 12.4. Put off by writes. n is the number of writes that it meets. ([calc] from 10.5 and 12.3; for the reload the
  page DMA gives the same lengths)

| n | Load: halt in / length / read, after the first try | Reload: halt in / length / read, after the first try |
|---|---|---|
| 0 | get / 3 / +2 | put / 4 / +3 |
| 1 | put / 4 / +4 | get / 3 / +3 |
| 2 | get / 3 / +4 | put / 4 / +5 |
| 3 | put / 4 / +6 | get / 3 / +5 |

- 12.5. The first address is `$C000` + `$40` x `$4012`, the number of bytes `$10` x `$4013` + 1. After `$FFFF` comes
  `$8000`. So the highest start is `$FFC0`, the longest sample `$FF1` = 4,081 bytes. (2A03, MAP; EN, APU Channel 5)
  The read goes through the memory of the cartridge as it is switched at that moment, and the cartridge sees it like a
  read of the processor. [calc]
- 12.6. **Aborted DMA.** If the sample is stopped shortly before a reload would try, the DMA begins and is given up
  after one clock: only the halt clock is taken, and no byte is read. "Shortly before": in the APU clock before the
  one of the try, that is 2 or 3 clocks before the try. The stop can be a write to `$4015` with bit 4 = 0, or the end
  of a sample of one byte without loop. If a write puts off the halt, nothing of it happens. (DMA) For the end of the
  sample the page names a write 8 or 9 clocks before the reload [?]: 19.4.
- 12.7. **Unexpected DMA.** If a sample of one byte without loop ends in the same APU clock as a reload, 1 clock
  before its try, the byte is fetched once more from the same address and played after the first one. (DMA)
- 12.8. Which chips do it. (DMA) Aborted: all RP2A03, UA6527P (Dendy). Unexpected: RP2A03H, the later RP2A03G (from
  1990) and UA6527P, not the earlier RP2A03. The 2A07 (PAL) is not known to do either. On the UA6527P samples end one
  APU clock later.
- 12.9. **A byte that comes in the clock of the timer.** If the byte of a load arrives in the same clock in which the
  output unit looks for the next one, the unit has looked already: it is silent for 8 periods, and the byte waits in the
  buffer. So no second DMA follows at once. ([calc] from COIN, "Implicit DMA Abort" 4: a sample that loops, started 8 or
  9 clocks before the end of a period, takes the clocks of one DMA and not of two)

## 13. Both at once

- 13.1. Each unit counts its clocks on its own; halt, dummy and alignment of one may lie on clocks in which the other
  works. Only if both want the bus in the same get clock, the DMC has it. The sprite DMA then waits: one alignment
  clock, and it reads in the next get clock. (DMA)
- 13.2. What a DMC DMA costs inside a sprite DMA. L is the last clock of the sprite DMA (a put clock). (DMA; the
  clocks: [calc], they give the same numbers as the page)

| Reload tries to halt in | DMC reads in | Clocks more than the sprite DMA alone |
|---|---|---|
| the halt clock of the sprite DMA, or a write just before it | the first or second get clock for a sprite byte | 2 |
| a put clock up to L - 4 | 3 clocks later, in place of a sprite byte | 2: the read of the DMC and one alignment clock |
| L - 2 (the last write but one) | L + 1 | 1 |
| L (the last write) | L + 3 | 3: dummy L + 1, alignment L + 2, read L + 3 |
| L + 2 or later | as in section 12 | 4, a DMA of its own |

- 13.3. The clocks in the middle case. P is the try of the reload:

| P, put | P + 1, get | P + 2, put | P + 3, get | P + 4, put | P + 5, get | P + 6, put |
|---|---|---|---|---|---|---|
| W `$2004` | R byte i | W `$2004` | R sample byte | alignment, r A | R byte i + 1 | W `$2004` |

[calc] from 13.1; that the alignment clock shows a read of A follows from 10.3.

- 13.4. After a sprite DMA with a DMC DMA at L - 2 or L, the processor goes on in a put clock. [calc] So not even a
  sprite DMA makes the phase sure while samples play. (DMA)

## 14. Reads that are repeated

- 14.1. When a DMC DMA stops the processor in a read of a register that does something, the register sees all reads of
  A in 12.3, and then the one that counts. (DMA: 3 more for `$2007`, 1 or 3 more for `$4016`; the rest of the table
  [calc])

| The DMA takes | Reads of A | Clocks at the port: NES-001, AV Famicom (14.3) | RF Famicom | Without a DMA |
|---|---|---|---|---|
| 4 clocks | 3 in a row; the sample byte; 1 that counts | 2 | 4 | 1 |
| 3 clocks | 2 in a row; the sample byte; 1 that counts | 2 | 3 | 1 |
| 1 clock (12.6) | 1, and at once the 1 that counts | 1 | 2 | 1 |

- 14.2. What it does to others than the controllers (14.3). ([calc] from 14.1; that bits and bytes are lost: DMA,
  CTRL; EN, APU DMC-DMA Glitch)

| A | Effect |
|---|---|
| `$2002` | the first read clears bit 7 and the switch for the two writes; the one that counts gives bit 7 = 0 |
| `$2007` | the video address goes on with each read: 2 or 3 bytes are skipped |
| `$4015` | the first read clears the flag of the frame IRQ; the one that counts gives bit 6 = 0 |
| registers of a cartridge that react to a read | each read counts |

- 14.3. **Controllers.** The clock line of a port is not made from the address on the bus but comes straight from the
  chip. It stays low as long as reads of the same port follow each other without a gap. On the NES-001 and the AV
  Famicom such a run is **one** clock for the controller; on the older Famicom (RF) each read is one. (DMA) The read
  of the sample breaks the run. One bit is lost; the rest moves up, and a 1 comes in at the end: the game sees "right"
  pressed. (CTRL)
- 14.4. Runs without a DMA. [calc] `LDA $4016` twice: between the two reads are fetches, so 2 clocks. `INC $4016,X`
  with X = 0: the dummy read and the read follow each other: 1 clock on the NES-001, 2 on the RF Famicom.
- 14.5. **The address of the sample can hit registers, too.** A register of the 2A03 is chosen by bits 4 - 0 of the
  address on the bus and bits 15 - 5 of the address that the processor itself holds. (DMA) So while the processor is
  stopped at an address in `$4000` - `$401F`, each read of a DMA also touches the register whose number is in the low
  5 bits of its address. [calc]
- 14.6. With the processor stopped at `$4016`, DMC DMA of 4 clocks. (DMA)

| Low 5 bits of the sample address | More clocks at port 1: NES-001 / RF | Also |
|---|---|---|
| `$16` (such as `$C016`) | 0 / 4 | the run is not broken; the sample byte and the controller are on the bus together |
| `$17` (`$C017`) | 1 / 3 | port 2 gets 1 clock; both on the bus together |
| `$15` (`$C015`) | 1 / 3 | `$4015` is read inside the chip: the flag of the frame IRQ is cleared [calc] |
| others | 1 / 3 | |

What byte comes out when two drive the bus: 19.11.

- 14.7. Sprite DMA from page `$40`: the processor is normally stopped at a fetch from ROM or RAM, so by 14.5 no
  register answers, and all bytes are open bus (section 16): the operation code that was fetched in the halt clock,
  256 times. (DMA says so of the 2A07; for the 2A03 [calc]) If the program itself runs in `$4000` - `$401F`, the
  registers answer, and again every 32 bytes. ([calc]; COIN, "APU Register Activation")
- 14.8. **PAL (2A07):** these conflicts are repaired; how is not understood. (DMA, 2A03, CTRL; EN) What is known: the
  processor still reads in the halt clock; in the clocks after it another address is on the bus, probably that of the
  DMA; a sample address with the low bits of the other port gives that port no clock. (DMA) How a halt clock in a read
  of `$4016` stays without effect: 19.5.
- 14.9. **How games get around it.** They read the controller until two results are the same. Or they start a sprite
  DMA and read right after it, with an even number of clocks between all reads of `$4016` and `$4017`. (CTRL, DMA) The
  reason [calc]: a reload tries in put clocks, so a read in a get clock is hit only if a write has put the DMA off.
  The first clock after the sprite DMA is a get clock (11.3), and so is each one that comes an even number of clocks
  later.
- 14.10. A DMC DMA leaves its byte on the (outer: 16.7) data bus. If the processor was stopped at an address where
  nobody answers, it then gets the sample byte, not the value of section 16. The same with bits 7 - 5 of `$4016` and
  `$4017`. (OPEN says that the value can change; which one: [calc])

## 15. Memory map and registers

- 15.1. The map. (MAP, 2A03)

| Address | What |
|---|---|
| `$0000` - `$07FF` | 2 KB of RAM in the console; `$0000` - `$00FF` page 0, `$0100` - `$01FF` stack |
| `$0800` - `$1FFF` | the same RAM three times more: only bits 10 - 0 of the address count |
| `$2000` - `$2007` | registers of the picture chip |
| `$2008` - `$3FFF` | the same 8 again and again, with their effects: only bits 2 - 0 count; `$3FFA` is `$2002` |
| `$4000` - `$4017` | registers of the 2A03 (15.2) |
| `$4018` - `$401F` | parts of the 2A03 for tests, switched off (15.6) |
| `$4020` - `$FFFF` | the cartridge; usual: RAM at `$6000` - `$7FFF`, ROM and mapper registers from `$8000` |
| `$FFFA` - `$FFFF` | the vectors: NMI, reset, IRQ and BRK; low byte first. They come from the cartridge |

- 15.2. The registers of the 2A03. (2A03; EN, I/O Map, APU Control; what the sound registers do: `apu.md`)

| Address | Write | Read |
|---|---|---|
| `$4000` - `$4013` | pulse 1, pulse 2, triangle, noise, DMC: 4 addresses each | open bus |
| `$4014` | page for the sprite DMA | open bus |
| `$4015` | bits 4 - 0: channels on | 15.3 |
| `$4016` | bits 2 - 0: outputs; bit 0 = strobe of both controllers | port 1 (section 17) |
| `$4017` | bit 7: 5 steps, bit 6: no IRQ of the frame counter | port 2 (section 17) |

- 15.3. `$4015`, read. Bit 7: IRQ of the DMC. Bit 6: IRQ of the frame counter; the read clears it. Bit 5: open bus.
  Bit 4: the DMC has bytes left. Bits 3 - 0: the length counter of noise, triangle, pulse 2, pulse 1 is not 0. (EN,
  APU Control; IRQ)
- 15.4. It is the only register inside the 2A03 that can be read. (MAP; EN) `$4016` and `$4017` are read from circuits
  outside the chip, which it only switches on. (EN, APU Control)
- 15.5. The cartridge sees every access of the processor and the DMA units, also those to RAM and to `$2000` -
  `$401F`, with the data; only the value read from `$4015` stays inside. (MAP; the last part is the sense of the
  sentence there, 19.14)
- 15.6. `$4018` - `$401A`: tests of the sound part. `$401C` - `$401F`: a timer with an IRQ that was never finished.
  Some versions of the chip have them, and a console has them switched off: a write does nothing and a read gives open
  bus. Mapper registers that are only written may lie there. (MAP, 2A03; the open bus [calc])

## 16. Open bus

- 16.1. If nobody answers a read, the processor gets the last byte that was on the data bus, whoever put it there: a
  fetch, a read, a write, a dummy access, a DMA. (OPEN; that writes count as well: [calc], the lines keep what was
  last put on them)
- 16.2. So in normal instructions the value is the last byte of the fetches, mostly the high byte of the address.
  (OPEN; EN, Unpredictable Things; the lines with [calc] follow from 7.3)

| Instruction, nobody at the address | Last byte on the bus | Value |
|---|---|---|
| `LDA $5000` | third byte of the instruction | `$50` |
| `LDA $5000,X`, no page crossed | the same | `$50` |
| `LDA $50F0,X`, page crossed | the dummy read at `$50xx` gave `$50` | `$50`, not `$51` |
| `LDA ($04),Y`, pointer `$73FA`, Y = `$31` | reads of `$0004`, `$0005`, `$732B`, `$742B` | `$73` |
| `LDA (d,X)` | high byte of the pointer | that byte [calc] |
| `LDA $3FF0,X`, X = `$18` | the dummy read of `$3F08` (= `$2000`) | what the picture chip gave there, not `$40` |
| `LDA $4000` - `$4014`, `$4018` - `$401F` | third byte | `$40` |
| `INC $5000` | third byte | reads `$50`, writes `$50`, then `$51` [calc] |
| a program that runs where nobody answers, after `JMP $5000` | third byte of JMP | each fetch gives `$50` [calc] |

- 16.3. Registers with some bits that nobody drives mix both: `$4016`, `$4017` bits 7 - 5 and `$4015` bit 5 are open
  bus, the others are driven. (OPEN, CTRL; EN) `LDA $4016` gives `$40` or `$41`. Some games compare with just these
  two values. (OPEN, PAD)
- 16.4. Reading a register of the picture chip that can only be written, or the low 5 bits of `$2002`, gives what the
  picture chip itself has kept, not the open bus of the processor: `ppu.md`. (EN; OPEN)
- 16.5. On some cartridges the value is not exact: single bits, mostly bit 7, become 1, more often near the end of a
  page. (OPEN)
- 16.6. Battletoads & Double Dragon can crash if a read near `$6000` gives `$00` in the place of open bus. (OPEN)
- 16.7. **There are two data buses**, one inside the 2A03 and one outside. (COIN, "Internal Data Bus") Every read and
  write is on both, with two exceptions. What `$4015` gives is only on the inner one: a read of open bus behind it gives
  the byte from before. The byte of a DMC DMA is only on the outer one: bit 5 of `$4015` does not show it. Bit 5 of
  `$4015` (15.3) comes from the inner bus, open bus at all other addresses from the outer one.

## 17. Controllers

- 17.1. **Write to `$4016`**: bits 2 - 0 are kept in the 2A03 and drive three lines until the next write. Bit 0 goes
  to both controller ports (strobe); bits 2, 1 go only to the expansion port. (CTRL; EN, Controllers - I/O Ports)
  Exactly when the line changes: 19.10.
- 17.2. **Read of `$4016` or `$4017`**: the clock line of port 1 or port 2 is low during the read and high otherwise.
  When it falls, the console takes the data lines; when it rises again, at the end of the read, the controller moves
  on by one bit. So the first read after the strobe gives the first button. (CTRL) The data lines are turned over
  inside the console: a low line reads as 1. (CTRL; EN)
- 17.3. **The standard controller** is a shift register of 8 bits (type 4021). Strobe = 1: it takes in the 8 buttons
  again and again; each read gives button A as it is now, and nothing moves. Strobe = 0: it keeps what it took last;
  each read gives one bit and moves on. (CTRL, PAD; EN, Controllers - Joypads)
- 17.4. The order of the bits; 1 means pressed. (PAD; EN)

| Read | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 and more |
|---|---|---|---|---|---|---|---|---|---|
| Button | A | B | Select | Start | Up | Down | Left | Right | 1 (made by Nintendo), 0 in some others |

Reading one port does not move the other one. (CTRL)

- 17.5. **The whole byte on an NES-001.** (CTRL, OPEN, PAD)

| Bit | `$4016` | `$4017` |
|---|---|---|
| 7 - 5 | open bus, normally 0 1 0 | open bus, normally 0 1 0 |
| 4, 3 | 0, or a device (light gun, EN: 4 trigger, 3 **no** light) | the same; the gun is usually here |
| 2, 1 | 0 (only the expansion port leads there) | 0 |
| 0 | controller 1; 0 if nothing is connected | controller 2; 0 if nothing is connected |

- 17.6. Other consoles, as far as the table could be read (CTRL [?]; EN):

| Bit | NES-101 `$4016` | NES-101 `$4017` | Famicom `$4016` | Famicom `$4017` |
|---|---|---|---|---|
| 0 | controller, else 0 | controller, else 0 | controller 1 | controller 2, and the expansion port |
| 1 | always 0 | [?] | expansion port, else 0 | expansion port, else 0 |
| 2 | open bus | always 0 | microphone of controller 2 | expansion port, else 0 |
| 3, 4 | port, else 0 | [?] | open bus | expansion port, else 0 |
| 7 - 5 | open bus | open bus | open bus | open bus |

- 17.7. Famicom: controller 2 has no Select and no Start; these bits read 0. Its microphone is bit 2 of `$4016`, one
  bit in each read, without a shift register. Controllers in the expansion port come in bit 1, and games often take
  bits 0 and 1 together. (PAD, CTRL)
- 17.8. Four Score and Satellite (four controllers on an NES): 24 bits for one strobe. `$4016`: controller 1,
  controller 3, then 0 0 0 1 0 0 0 0. `$4017`: controller 2, controller 4, then 0 0 1 0 0 0 0 0. What comes after them
  is not known. (EN, Controllers - Four-Player Adaptors) They pass on bit 0 only. (CTRL)
- 17.9. There is no lower or upper limit for the time between reads. (EN) Lost bits come from the DMC only: 14.3.

## 18. Where the sources do not agree

| No | Subject | One says | The other says | For us |
|---|---|---|---|---|
| 18.1 | first write of kind M | C64, DMA: the old value | EN: on the NES the new one, not stable | the old value |
| 18.2 | dummy read of stores and kind M | C64: always | EN: only reads have one, when a page is crossed | always |
| 18.3 | sprite DMA | DMA, REF: 513 or 514 clocks | EN: 512; maybe one instruction later | 513 or 514, 11.2 |
| 18.4 | DMC DMA | DMA: 4 or 3 clocks | EN: 2 clocks | 4 or 3 |
| 18.5 | read hit by a DMC DMA | DMA: 2 or 3 more, controllers by runs | EN: done twice | 14.1 to 14.3 |
| 18.6 | length of reset | INT: as an interrupt, so 7 | C64: "probably" 6; EN: "T+6?" | 7 |
| 18.7 | `BF` LAX | UN2, C64: aby | EN: abx, surely a slip | aby |
| 18.8 | BRK | C64, INT: returns to PC + 2 | EN: one byte, and one behind it is skipped | 2 bytes |
| 18.9 | ANE, LXA | C64: K = `$EE` and others | EN: as with K = `$FF` | 19.6 |
| 18.10 | odd stores | UN2, C64: and (H + 1) | EN: and H, "probably" the high byte | H + 1 |
| 18.11 | `$4011` after reset | POW: bit 0 is kept | EN: all 0 | POW, 19.18 |
| 18.12 | D at power on | POW: 0 | EN: not known | 0 |
| 18.13 | `$4018` - `$401F` | MAP: part of the 2A03 | EN: belongs to the cartridge | 15.6 |
| 18.14 | pictures a second, NTSC | REF: 60.0988 | EN: 60.0991 (takes every picture as a short one [calc]) | 60.0988 |
| 18.15 | NMI takes over BRK | INT: in clocks 1 - 4 | C64: before the "fourth" clock, the push of P | 1 - 4, 19.8 |
| 18.16 | TAS | UN2, EN: a store, 5 clocks | C64: in the list of the reads | a store |
| 18.17 | vertical blank of Dendy | REF, EN: 20 lines, 51 before it | a line of our notes: as PAL | 20 lines |
| 18.18 | `$4000` - `$4014`, read | EN: none can be read | our notes of 2A03 mix up the columns | open bus |
| 18.19 | 21,441,960 Hz, for just 60 pictures | our notes: the processor's | 89,341.5 x 4 x 60 [calc] | master clock |

## 19. Open

Each with what we do until somebody knows. No source of an emulator may be read to find out.

- **19.1. The phase of the processor's clock and the dots, and where in the clock an access works.** How many dots
  after the beginning of a clock does the picture chip see a read of `$2002` or a write to `$2000`, `$2001`, `$2006`?
  Is that the same for reads and writes? [from memory, to check]: outside, the address counts only while M2 is high,
  the later and longer part of the clock; what is read is taken at its end. Until then: one fixed phase, the same at
  each start; all dots of a clock are done before the access of that clock works. `ppu.md` has the cases in which a
  dot matters (flag of the vertical blank, NMI).
- **19.2. Interrupts while the processor is stopped.** Does an edge or a level that comes during a DMA count for the
  instruction that is stopped? INT says that the signals inside are used in the last clock of an instruction. If that
  clock is the stopped one, it is really done only after the DMA. Until then: the clocks of a DMA stand in front of
  the clock that they stopped, and the processor looks at the lines as they were in the clock just before its last
  one, even if that was a clock of the DMA. NMI edges are seen during a DMA like always.
- **19.3. When does a reload try?** From the clock in which the buffer runs empty to the first try: 1 or 2 clocks, the
  next put clock? That decides which read of a controller is hit. Until then: the first put clock after the one in
  which the buffer ran empty. The timer of the DMC and how it lies to get and put: `apu.md`.
- **19.4. Samples of one byte.** 12.6: the sentence about a write 8 or 9 clocks before the reload is not clear in our
  notes, and 12.7 depends on the version of the chip. Until then: we are an RP2A03G from before 1990. A stop by
  `$4015` 2 or 3 clocks before the try gives a DMA of one clock; so does the end of a one-byte sample then. No
  unexpected DMA.
- **19.5. DMC DMA on PAL.** Nobody knows how the 2A07 avoids the conflicts, and the facts of 14.8 do not fit together:
  a read of `$4016` in the halt clock should give a clock too many. Until then: the same numbers of clocks as on NTSC,
  and registers see only the read that counts. 12.6 and 12.7 do not happen. Dendy: as NTSC.
- **19.6. K of ANE and LXA** (8.8). LIST has K = `$EE` for both. instr_test-v5 of nes-test-roms, whose sums come from a
  console, is only content with K = `$FF` for `AB`, as EN has it, and does not try `8B`. COIN takes every K. So consoles
  differ. Until then: `$FF` for `AB` (`LXA_K` in `cpu.h`), because that is from a console, and `$EE` for `8B` (`ANE_K`), as the lists. The games
  of mapper 242 would show what is right for `8B`.
- **19.7. SHA and TAS over a page** (8.9): four ways were seen. Until then: as in 8.9, which LIST has too and COIN
  takes. Only test programs do it. With a DMA: answered in 8.9.
- **19.8. The last moment for an NMI to take over a BRK or IRQ** (9.8). INT and C64 may mean the same: the flags are
  pushed in the fifth clock, which is number 4 if one counts from 0. Until then: an edge in clock 4 is in time, one in
  clock 5 is not. The test program "cpu_interrupts_v2" (named by INT) tries it.
- **19.9. An NMI that is short.** The picture chip can take the line back after a few dots, when `$2002` is read or
  `$2000` bit 7 is cleared. By 9.2 each edge counts that is still low in a φ2. [from memory, to check]: on old 6502 an
  NMI that begins and ends within clocks 5 - 7 of a sequence can get lost. Until then: none gets lost.
- **19.10. When does the strobe line change?** Answered by COIN, "Controller Strobing": at the end of each get clock the
  line takes what is in the register. So a 1 that is there for a single clock (`DEC $4016` writes `$41`, then `$40`)
  works if it was written in a get clock, and is never seen if it was written in a put clock.
- **19.11. Two on the data bus** (14.6). What do the DMC and the processor get when a controller and the cartridge drive
  the bus together? On an NES-001 the bus then shows the low 5 bits of the controller and the high 3 of the cartridge
  (COIN, "DMC DMA Bus Conflicts"). What the DMC gets nobody says. Until then: the sample byte is the one of the
  cartridge, and the controller only gets its clocks. The processor's own read comes later and is not touched.
- **19.12. JAM.** [from memory, to check]: after the code and the byte behind it the processor reads `$FFFF`, `$FFFE`,
  `$FFFE`, then `$FFFF` for ever. LIST has the same. Picture, sound and the DMA of samples go on; nothing but reset
  gets out.
- **19.13. Power on and reset.** How long is the time between them and the first clock of 4.2, and where is the
  picture chip then? What are get and put then? Until then: the sequence of 4.2 begins in clock 0, which is a get
  clock, each time; where the picture begins says `ppu.md`. Values of RAM: a fixed pattern, so that each start is the
  same.
- **19.14. `$4015` and the bus.** Answered: 16.7. Does the flag in bit 6 survive if it is set in the same clock as the
  read? `apu.md`.
- **19.15. `$2007` touched in clocks that follow each other** (`INC $2007`, 14.2): does the picture chip do all of
  them? EN says that the first of two writes is not always noticed. Until then: each one counts. More in `ppu.md`.
- **19.16. NES-101 and the Famicom** (17.6): half of the table could not be read, and nobody says how the NES-101
  counts runs (14.3). Until then: we are an NES-001 in all things. The microphone gives 0.
- **19.17. Small things.** Versions of the 2A03 that answer at `$4018` - `$401A`: until then 15.6. The 9th read of
  controllers by other makers (17.4): until then 1, like those of Nintendo.
- **19.18. `$4011` after a reset** (18.11). A matter of one step of the loudness. Until then: bit 0 is kept.

## 20. How the numbers were checked

- 20.1. The table of section 6 was written by a program from the modes and compared with 175 lines of the lists in EN:
  bytes, clocks, extra clocks, and the flags of sections 5 and 8. What differs is in 18.7 and 18.8, and names. The
  clocks in the tables of section 7 and 9.7 were counted for each mode and kind: as many as in the table for all codes
  that end.
- 20.2. The numbers in 2.1 and 2.2 were calculated again from the colour clocks. 12.4 and 13.2 were played through
  clock by clock, with the rules of sections 10 to 13 and nothing else: they give the numbers of the page DMA (513,
  514; 3, 4; 2, 1, 3).
