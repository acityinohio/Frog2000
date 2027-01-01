# The processor of the Game Boy and Game Boy Color (SM83): fact sheet

What somebody needs to write this part, in our own words, from descriptions of the hardware and from test programs
that were tried on consoles. No source of an emulator was read for it. Timer, picture chip, sound and DMA have their
own sheets; here they appear only where the processor meets them.

**The machines.** DMG: CPU revision B or C, for games without the CGB flag. CGB: revision E or D, for games with it.
Where no machine is named, the fact holds for both.

**Sources.** The letters are used below.

| Letter | Document |
|---|---|
| G | Gekkio, "Game Boy: Complete Technical Reference": chapters CPU and instruction set, appendix external bus |
| P | Pan Docs, with the name of the page. "P STOP chart" is the drawing by Lior Halphon on the page Reducing Power Consumption |
| T | Antonio Nino Diaz, "The Cycle-Accurate Game Boy Docs", with the section. Says itself that it can be wrong |
| S | SonoSooS, note on how the decode ROM of the chip works, read from a photograph of the chip (gist c0055300..., named by P) |
| N | Nintendo, Game Boy Programming Manual, with the page |
| R | the manual page gbz80(7) of the assembler RGBDS |
| E | Vicki Pfau, article "Holy grail bugs revisited" (2018), what two games need. An article, no code |
| W | gbdev wiki, page "Tricky-to-emulate games" |
| K16, K17 | Gekkio, blog, "Game Boy research status", September 2016 and March 2017 |
| me: name | Mooneye Test Suite, test `name.s`; its header says on which consoles it passes |
| mi: name | GBMicrotest, test `name.s`; made and passed on a DMG, says its README |
| bl: name | Blargg's test programs |
| sa: name | SameSuite, test `name.asm` |
| hw: name | Antonio Nino Diaz, gbc-hw-tests, test `name`. Beside each test lies the memory that consoles wrote: DMG or MGB, CGB (one console, probably the CPU D that T names), Game Boy Advance SP |
| ag: name | c-sp, age-test-roms. The name says where it passes: DMG C; CGB B, C, E |
| dh | nitro2k01, little-things-gb, test double-halt-cancel and the page that explains it |
| L | sm83/v1: 498,000 single instructions with their bus accesses. Made by a program (its README: derived from an emulator), not measured. Used only to compare our finished table with, never as a source |

S, N, E, W, K16 and K17 were read through a tool that retells web pages; the others as files.

**Marks.** [M] measured: a test program says it and passes on consoles. [D] a document says it. [C] calculated or
concluded here, from the facts named. [?] documents disagree or nobody tried it; see "Open". "general knowledge"
means: no source found.

**Words.** Numbers with `$` are hexadecimal. Bit 0 is the lowest. A *clock* is 1/4,194,304 s (CGB in double speed:
1/8,388,608 s, for the processor only). An *M-cycle* is 4 clocks. *Pending* means `IE AND IF AND $1F` is not 0.

---

## 1. Time

1.1. [D] Everything the processor does takes whole M-cycles of 4 clocks. At most one access to memory happens in an
M-cycle. 1,048,576 M-cycles a second in normal speed, 2,097,152 in double speed. (G CPU core timing, clocks; P CGB
Registers)

1.2. [D] The chip fetches the first byte of an instruction while it finishes the instruction before. So every
instruction really lasts one M-cycle longer than its number, and its last M-cycle lies under the fetch of the next
one. (G Fetch/execute overlap; S)

1.3. [C] For us it is enough to put instructions one after the other: M1 is the fetch of the first byte, the table in
chapter 3 says what M2, M3 ... do, and results that the chip writes in the hidden last M-cycle count as written at the
end of ours. Nothing outside can see the difference: every access stays in its own M-cycle. Two places need the truth:
when interrupts are looked at (8.7) and HALT (chapter 9). (from 1.2; all tests in 13.3 pass this way)

1.4. [D] On the outer bus (cartridge, work RAM) the byte that is read is taken at the beginning of clock 4 of the
M-cycle; a byte that is written is on the bus in clocks 3 and 4, the write signal is active from the beginning of
clock 3 to the middle of clock 4. (G appendix External bus, drawings) Registers inside the chip: O18.

1.5. [C] Rule for the simple version: an M-cycle is "let timer, picture, sound, DMA run 4 clocks; then do the access".
So a read sees what happened in its own M-cycle, and a write of the processor comes after it and wins. All timing
tests in 13.3 pass with this rule.

1.6. [M] Accesses lie in the M-cycle the table says, not only the sum is right. (bl: mem_timing, mem_timing-2; me:
div_timing, pop_timing, push_timing, call_timing, call_timing2, call_cc_timing, call_cc_timing2, ret_timing,
ret_cc_timing, reti_timing, rst_timing, jp_timing, jp_cc_timing, add_sp_e_timing, ld_hl_sp_e_timing; all consoles)
Mooneye counts from "M = 0", so its M = 1 is our M2.

## 2. Registers and flags

2.1. [D] Eight registers of 8 bits: A, F, B, C, D, E, H, L. In pairs: AF, BC, DE, HL (the first is the upper byte). SP
and PC have 16 bits. Not readable: IME (interrupts on or off). IE lies in the processor, at $FFFF. (P CPU registers
and flags; G Simple model)

2.2. [D] F: bit 7 Z, bit 6 N, bit 5 H, bit 4 C.

2.3. [M] Bits 3-0 of F are always 0. POP AF throws the four bits away. (me: bits/reg_f; bl: cpu_instrs 01)

2.4. [C] 16-bit registers wrap: $FFFF + 1 = 0. This holds for PC, SP, HL+, HL-, `LD (nn),SP` with nn = $FFFF (second
byte to $0000) and JR over the ends of memory. (from the 16-bit counter of G)

2.5. [D] The order r in the operation bytes: 0 B, 1 C, 2 D, 3 E, 4 H, 5 L, 6 (HL), 7 A. Pairs: 0 BC, 1 DE, 2 HL, 3 SP;
for PUSH and POP 3 is AF. Conditions: 0 NZ, 1 Z, 2 NC, 3 C. (P CPU Instruction Set)

## 3. All operation bytes

3.1. [M] The table. M-cycles: bl: instr_timing measures all of them except STOP, HALT and the illegal ones; places of
the accesses: 1.6 and G. The result of each instruction: bl: cpu_instrs 01 to 11.

How to read it: every row starts with M1, the fetch, which is not written down. Then comes one entry for each further
M-cycle. `n`, `lo`, `hi`, `e` = read the byte at PC, PC + 1. `R[x]`, `W[x]` = read, write at address x. `i` =
internal, no access. Where operands come as register / (HL) / n, the columns have three parts. Flags are Z N H C; a
letter = set by the result, 0 and 1 = fixed, `-` = not touched.

| Bytes | Instruction | Length | Flags | M-cycles | after the fetch |
|---|---|---|---|---|---|
| 00 | NOP | 1 | ---- | 1 | |
| 01 11 21 31 | LD rr,nn | 3 | ---- | 3 | lo hi |
| 02 12 | LD (BC),A; LD (DE),A | 1 | ---- | 2 | W[rr] |
| 22 32 | LD (HL+),A; LD (HL-),A | 1 | ---- | 2 | W[HL] |
| 0A 1A | LD A,(BC); LD A,(DE) | 1 | ---- | 2 | R[rr] |
| 2A 3A | LD A,(HL+); LD A,(HL-) | 1 | ---- | 2 | R[HL] |
| 03 13 23 33 | INC rr | 1 | ---- | 2 | i |
| 0B 1B 2B 3B | DEC rr | 1 | ---- | 2 | i |
| 09 19 29 39 | ADD HL,rr | 1 | -0HC | 2 | i |
| 04 0C 14 1C 24 2C 3C | INC r | 1 | Z0H- | 1 | |
| 34 | INC (HL) | 1 | Z0H- | 3 | R[HL] W[HL] |
| 05 0D 15 1D 25 2D 3D | DEC r | 1 | Z1H- | 1 | |
| 35 | DEC (HL) | 1 | Z1H- | 3 | R[HL] W[HL] |
| 06 0E 16 1E 26 2E 3E | LD r,n | 2 | ---- | 2 | n |
| 36 | LD (HL),n | 2 | ---- | 3 | n W[HL] |
| 07 0F 17 1F | RLCA, RRCA, RLA, RRA | 1 | 000C | 1 | |
| 08 | LD (nn),SP | 3 | ---- | 5 | lo hi W[nn] W[nn+1] |
| 10 | STOP | | | | chapter 10 |
| 18 | JR e | 2 | ---- | 3 | e i |
| 20 28 30 38 | JR cc,e | 2 | ---- | 3 jump, 2 none | e i |
| 27 | DAA | 1 | Z-0C | 1 | |
| 2F | CPL | 1 | -11- | 1 | |
| 37 | SCF | 1 | -001 | 1 | |
| 3F | CCF | 1 | -00C | 1 | |
| 40-45 47-4D 4F 50-55 57-5D 5F 60-65 67-6D 6F 78-7D 7F | LD r,r | 1 | ---- | 1 | |
| 46 4E 56 5E 66 6E 7E | LD r,(HL) | 1 | ---- | 2 | R[HL] |
| 70-75 77 | LD (HL),r | 1 | ---- | 2 | W[HL] |
| 76 | HALT | | | | chapter 9 |
| 80-85 87 / 86 / C6 | ADD A | 1 / 1 / 2 | Z0HC | 1 / 2 / 2 | / R[HL] / n |
| 88-8D 8F / 8E / CE | ADC A | 1 / 1 / 2 | Z0HC | 1 / 2 / 2 | / R[HL] / n |
| 90-95 97 / 96 / D6 | SUB A | 1 / 1 / 2 | Z1HC | 1 / 2 / 2 | / R[HL] / n |
| 98-9D 9F / 9E / DE | SBC A | 1 / 1 / 2 | Z1HC | 1 / 2 / 2 | / R[HL] / n |
| A0-A5 A7 / A6 / E6 | AND A | 1 / 1 / 2 | Z010 | 1 / 2 / 2 | / R[HL] / n |
| A8-AD AF / AE / EE | XOR A | 1 / 1 / 2 | Z000 | 1 / 2 / 2 | / R[HL] / n |
| B0-B5 B7 / B6 / F6 | OR A | 1 / 1 / 2 | Z000 | 1 / 2 / 2 | / R[HL] / n |
| B8-BD BF / BE / FE | CP A | 1 / 1 / 2 | Z1HC | 1 / 2 / 2 | / R[HL] / n |
| C0 C8 D0 D8 | RET cc | 1 | ---- | 5 jump, 2 none | i R[SP] R[SP+1] i |
| C1 D1 E1 | POP rr | 1 | ---- | 3 | R[SP] R[SP+1] |
| F1 | POP AF | 1 | all from memory | 3 | R[SP] R[SP+1] |
| C2 CA D2 DA | JP cc,nn | 3 | ---- | 4 jump, 3 none | lo hi i |
| C3 | JP nn | 3 | ---- | 4 | lo hi i |
| C4 CC D4 DC | CALL cc,nn | 3 | ---- | 6 jump, 3 none | lo hi i W[SP-1] W[SP-2] |
| CD | CALL nn | 3 | ---- | 6 | lo hi i W[SP-1] W[SP-2] |
| C5 D5 E5 F5 | PUSH rr | 1 | ---- | 4 | i W[SP-1] W[SP-2] |
| C7 CF D7 DF E7 EF F7 FF | RST | 1 | ---- | 4 | i W[SP-1] W[SP-2] |
| C9 | RET | 1 | ---- | 4 | R[SP] R[SP+1] i |
| D9 | RETI | 1 | ---- | 4 | R[SP] R[SP+1] i |
| CB | prefix | 2 | | | chapter 4 |
| E0 | LD ($FF00+n),A | 2 | ---- | 3 | n W[$FF00+n] |
| F0 | LD A,($FF00+n) | 2 | ---- | 3 | n R[$FF00+n] |
| E2 | LD ($FF00+C),A | 1 | ---- | 2 | W[$FF00+C] |
| F2 | LD A,($FF00+C) | 1 | ---- | 2 | R[$FF00+C] |
| EA | LD (nn),A | 3 | ---- | 4 | lo hi W[nn] |
| FA | LD A,(nn) | 3 | ---- | 4 | lo hi R[nn] |
| E8 | ADD SP,e | 2 | 00HC | 4 | e i i |
| F8 | LD HL,SP+e | 2 | 00HC | 3 | e i |
| E9 | JP HL | 1 | ---- | 1 | |
| F9 | LD SP,HL | 1 | ---- | 2 | i |
| F3 | DI | 1 | ---- | 1 | |
| FB | EI | 1 | ---- | 1 | |
| D3 DB DD E3 E4 EB EC ED F4 FC FD | illegal | 1 | | never ends | chapter 7 |

3.2. [M] When a jump is not taken, the operand bytes are still read and the instruction ends after the last of them;
RET cc has its one internal M-cycle in both cases. (bl: instr_timing; G JP cc, JR cc, CALL cc, RET cc)

3.3. [D] Bytes of a word: the lower one lies at the lower address. CALL, RST, PUSH and interrupts write the **upper**
byte first, at SP-1, then the lower at SP-2. POP and RET read the lower first. LD (nn),SP writes the lower byte of SP
first, to nn. (G; me: push_timing, call_timing2, rst_timing) In the short drawing of G for LD (nn),SP the two writes
are exchanged; its long drawing and its program text have the order given here.

3.4. [D] CALL and RST push the address of the byte after the instruction. JR adds e (-128 to 127) to that same
address.

3.5. [D] RST jumps to (operation byte AND $38). (G)

3.6. [C] M-cycles as a map, conditions not met. Where a condition is met: 20 28 30 38 = 3; C0 C8 D0 D8 = 5; C2 CA D2
DA = 4; C4 CC D4 DC = 6. `*`: chapters 9, 10 and 4. (made from 3.1)

```
     0 1 2 3 4 5 6 7 8 9 A B C D E F
00   1 3 2 2 1 1 2 1 5 2 2 2 1 1 2 1
10   * 3 2 2 1 1 2 1 3 2 2 2 1 1 2 1
20   2 3 2 2 1 1 2 1 2 2 2 2 1 1 2 1
30   2 3 2 2 3 3 3 1 2 2 2 2 1 1 2 1
40   1 1 1 1 1 1 2 1 1 1 1 1 1 1 2 1
50   1 1 1 1 1 1 2 1 1 1 1 1 1 1 2 1
60   1 1 1 1 1 1 2 1 1 1 1 1 1 1 2 1
70   2 2 2 2 2 2 * 2 1 1 1 1 1 1 2 1
80   1 1 1 1 1 1 2 1 1 1 1 1 1 1 2 1
90   1 1 1 1 1 1 2 1 1 1 1 1 1 1 2 1
A0   1 1 1 1 1 1 2 1 1 1 1 1 1 1 2 1
B0   1 1 1 1 1 1 2 1 1 1 1 1 1 1 2 1
C0   2 3 3 4 3 4 2 4 2 4 3 * 3 6 2 4
D0   2 3 3 - 3 4 2 4 2 4 3 - 3 - 2 4
E0   3 3 2 - - 4 2 4 4 1 4 - - - 2 4
F0   3 3 2 1 - 4 2 4 3 2 4 1 - - 2 4
```

## 4. Operation bytes after CB

4.1. [M] M1 fetches CB, M2 the second byte, then the access to (HL) if there is one. (bl: instr_timing, mem_timing 01
and 03; G)

| Second byte | Instruction | Flags | on a register | on (HL) |
|---|---|---|---|---|
| 00-07 | RLC | Z00C | 2 | 4: cb R[HL] W[HL] |
| 08-0F | RRC | Z00C | 2 | 4: cb R[HL] W[HL] |
| 10-17 | RL | Z00C | 2 | 4: cb R[HL] W[HL] |
| 18-1F | RR | Z00C | 2 | 4: cb R[HL] W[HL] |
| 20-27 | SLA | Z00C | 2 | 4: cb R[HL] W[HL] |
| 28-2F | SRA | Z00C | 2 | 4: cb R[HL] W[HL] |
| 30-37 | SWAP | Z000 | 2 | 4: cb R[HL] W[HL] |
| 38-3F | SRL | Z00C | 2 | 4: cb R[HL] W[HL] |
| 40-7F | BIT b | Z01- | 2 | 3: cb R[HL] |
| 80-BF | RES b | ---- | 2 | 4: cb R[HL] W[HL] |
| C0-FF | SET b | ---- | 2 | 4: cb R[HL] W[HL] |

4.2. [D] Second byte: bits 5-3 = the bit b (or the kind of shift), bits 2-0 = the operand as in 2.5. (P CPU
Instruction Set)

4.3. [D] No interrupt can come between CB and its second byte. (G: the prefix reads the second byte without looking)

## 5. What they do, the flags, the odd ones

5.1. [D] ADD, ADC: H = carry out of bit 3, C = carry out of bit 7. ADC adds the old C in both. SUB, SBC, CP: H =
borrow into bit 3 (lower half of A is smaller than lower half of the operand, plus old C for SBC), C = borrow (A is
smaller than operand, plus old C). Z: the 8 bits of the result are 0; the old Z does not matter. CP is SUB without the
result. (G; bl: cpu_instrs 04, 09, 11)

5.2. [D] INC r: H = lower half of the result is 0. DEC r: H = lower half of the result is $F. C stays. INC and DEC of
16 bits touch no flag. (G)

5.3. [D] ADD HL,rr: H = carry out of bit 11, C = carry out of bit 15, N = 0, Z stays. (G: it adds the lower bytes,
then the upper ones with carry; the flags come from the second addition)

5.4. [D] ADD SP,e and LD HL,SP+e: Z = 0 and N = 0 always. H and C come from adding the **byte** e, taken without sign,
to the **lower byte** of SP: H = carry out of bit 3, C = carry out of bit 7. Also for negative e. The sum itself uses
e with its sign over 16 bits. Example: SP = $0000, e = -1 gives $FFFF with H = C = 0; SP = $0001, e = -1 gives $0000
with H = C = 1 and Z = 0. (G; bl: cpu_instrs 03)

5.5. [D] RLCA, RRCA, RLA, RRA set Z = 0 whatever A is. The same operation on A with CB in front sets Z by the result.
(G)

5.6. [D] Shifts. C = the bit that falls out. RLC, RRC: that bit comes in at the other end. RL, RR: the old C comes in.
SLA, SRL: 0 comes in. SRA: bit 7 stays as it is. SWAP exchanges the halves, C = 0. (G)

5.7. [D] BIT b: Z = 1 if the bit is 0; N = 0, H = 1, C stays. (G, R)

5.8. [D] AND sets H = 1, C = 0. OR, XOR: H = C = 0. CPL: N = H = 1, others stay. SCF, CCF: N = H = 0, Z stays. (G)

5.9. [M] DAA. If N = 0: add $06 if H = 1 or the lower half of A is over 9; add $60 and set C if C = 1 or A (as it was
before) is over $99. If N = 1: subtract $06 if H = 1, subtract $60 if C = 1; A is not looked at and C stays. Then Z =
result is 0, H = 0, N stays. (rule: R; all 4096 cases of A and flags: me: instr/daa, bl: cpu_instrs 01) Run with this
rule both tests pass.

| A | N H C | gives A | C |
|---|---|---|---|
| $00 | 0 1 1 | $66 | 1 |
| $9A | 0 0 0 | $00 (Z) | 1 |
| $FA | 0 0 0 | $60 | 1 |
| $00 | 1 1 1 | $9A | 1 |
| $00 | 1 1 0 | $FA | 0 |

5.10. [D] JP HL takes the value of HL as the new PC. It reads no memory. (G)

5.11. [D] LD A,(HL+) and its relatives change HL after the access, in the same M-cycle. (G)

5.12. [D] LD r,r with the same register does nothing. LD B,B ($40) is used by the Mooneye tests as "finished": a test
bench can stop there. (me: README)

5.13. [D] The 16-bit counter. It counts in the same M-cycle in which the register stands on the address bus, also if
nothing is read or written. On the DMG this matters for the damage to OAM ($FE00 to $FEFF while the picture chip reads
OAM): INC rr, DEC rr in M2 with rr; (HL+), (HL-) in M2 with HL; PUSH, RST in M2 with SP and M3 with SP-1; CALL in M4
and M5 the same way; the dispatch of an interrupt in its M-cycles 3 and 4 the same way; POP, RET, RETI in M2 and M3
with SP, SP+1; RET cc in M3 and M4; PC in every fetch. ADD HL,rr, ADD SP,e and LD HL,SP+e do not use it. (G, columns
"IDU op"; P OAM Corruption Bug; bl: oam_bug 2 and 3, which try INC, DEC, POP, PUSH, (HL+), (HL-) and the three that do
nothing) Two more by G, tried by nobody: LD SP,HL in M2 with HL, LD (nn),SP in M4 with nn. What the damage is, and how
often it strikes in one instruction: sheet of the picture chip.

## 6. Bus while nothing is read

6.1. [D] In an internal M-cycle nothing is selected on the cartridge bus; no memory and no register notices it. (G
External bus, idle M-cycle) The only exception is 5.13.

6.2. [D] Which address stands there then: G gives $0000 or SP or rr, depending on the instruction. No way is known to
see it, except 5.13. Our core: nothing.

## 7. Illegal bytes

7.1. [D] D3 DB DD E3 E4 EB EC ED F4 FC FD stop the processor for good, until power off. (P CPU Instruction Set; T 3.9)

7.2. [D] No interrupt ends it, because the processor never fetches again and only looks at interrupts when it fetches.
(S) IME, IE and IF do not matter.

7.3. [D] Picture and sound go on, also envelopes. (T 3.9) Our core: the processor does nothing any more, everything
else runs, so the player can still open the menu.

## 8. Interrupts

8.1. [M] IF is $FF0F. Bits 4-0 can be read and written, bits 7-5 read as 1. (me: bits/unused_hwio-GS, misc
unused_hwio-C; T 4.7)

8.2. [M] IE is $FFFF. All eight bits can be written and read back; only bits 4-0 do something. (the same tests; T 4.8)
IE = $E1 with IF reading $E0 is not "pending". (bl: halt_bug, its printed table)

| Bit | Source | Address | Rank |
|---|---|---|---|
| 0 | VBlank | $0040 | 1 (first) |
| 1 | STAT | $0048 | 2 |
| 2 | timer | $0050 | 3 |
| 3 | serial | $0058 | 4 |
| 4 | joypad | $0060 | 5 |

8.3. [D] The table: if more than one is pending, the lowest bit goes first. (P Interrupts; N 26)

8.4. [M] A source sets its bit once, when its event begins (an edge, not a level), whatever IE and IME are. (mi:
is_if_set_during_ime0; P Interrupts) Nothing but an interrupt being served or a write clears it.

8.5. [M] If the program writes IF in the same M-cycle in which a source sets its bit, the written value stays; the
event is lost. (mi: vblank2_int_if_a to d, vblank_int_if_a to d, oam_int_if_edge_a to d, lyc1_int_if_edge_a to d: the
last one of each group writes 0 exactly then, and reads 0 afterwards; hw: timer_irq_delay_disable_irq the same for the
timer, on MGB and CGB; T 4.7)

### When it is looked at

8.6. [D] With IME = 1, the processor looks at `IE AND IF` whenever it fetches the **first** byte of an instruction. If
something is pending, the fetched byte is thrown away and the dispatch (8.11) runs instead. An instruction that has
begun always ends. (N 27; G; S; T 4.9)

8.7. [M] Exactly when. Let c be the first M-cycle in which a read of IF would show the bit. If the fetch of a first
byte lies in M-cycle c, that very fetch is thrown away. If an instruction is running in c, it ends, and the next fetch
is the one thrown away. (mi: hblank_int_scx0_if_a to d and the same for SCX 1 to 7; table below; with our model also
the groups in 13.3)

| `LD A,(HL)` with HL = $FF0F | it reads | interrupt comes |
|---|---|---|
| fetched in c-3, reads in c-2 | bit 0 | after one more instruction (here DI, which then prevents it) |
| fetched in c-2, reads in c-1 | bit 0 | directly after it |
| fetched in c-1, reads in c | bit 1 | directly after it |
| fetched in c | not executed | instead of it |

8.8. [M] An interrupt that the program makes itself by writing IF comes directly after the writing instruction; the
pushed address is that of the next one. (bl: cpu_instrs 02; me: intr_timing) A write to IE that makes something
pending works the same way. [C]

8.9. [D] A bit that comes and goes again inside one instruction (for example set by an event, then cleared by the
write of the same instruction) makes no interrupt. (E: Pokemon Pinball; it also follows from 8.6)

8.10. [C] Longest wait: the longest instruction has 6 M-cycles, EI adds one instruction. Then 5 M-cycles of dispatch.

### The dispatch

8.11. [M] Five M-cycles from the thrown away fetch to the fetch of the first byte of the handler. (me: intr_timing;
bl: interrupt_time: 13 M-cycles for dispatch, JP and RET, that is 5 + 4 + 4, in normal and in double speed) What each
does:

| M-cycle | does | bus |
|---|---|---|
| 1 | the fetch that is thrown away | read at PC |
| 2 | PC goes back to the address of that byte | internal |
| 3 | SP - 1 | internal |
| 4 | upper byte of PC | write at SP |
| 5 | SP - 1, lower byte of PC; the address of the handler is chosen | write at SP |

The order comes from S (read from the chip). It is the order of RST with one M-cycle more in front. P and T have the
two writes in M-cycles 3 and 4 and "jump" in 5, taken from papers of the Z80: O1.

8.12. [M] Which interrupt it is, is decided **after** the upper byte was written and **before** the lower byte is.
Only then the bit in IF is cleared. So if SP points so that a push changes IE, this happens (me: interrupts/ie_push,
all consoles):

| SP before | written to IE | result |
|---|---|---|
| $0000 | upper byte; nothing is pending any more | PC = $0000. IF keeps its bit. IME = 0 |
| $0000 | upper byte; another one is pending | that one is served, only its bit in IF is cleared |
| $0001 | lower byte | too late: served as if nothing had happened, bit cleared |

8.13. [D] From the same rule: an interrupt of higher rank that arrives during M-cycles 1 to 4 takes the place of the
first one, whose bit stays set. (S; E and W: Pinball Fantasies and Pinball Deluxe break without it: VBlank arrives
while STAT is being served) Last moment: O2.

8.14. [M] The dispatch sets IME = 0, also in the case PC = $0000. (me: ie_push round 2; P) IE is not changed.

### EI, DI, RETI

8.15. [M] EI sets IME after the instruction that follows it. That instruction is always executed; the interrupt comes
after it at the earliest. (me: ei_timing; bl: cpu_instrs 02)

8.16. [M] EI after EI does not push the moment further: in a row of EI with an interrupt pending, the interrupt comes
after the second one. (me: ei_sequence: first EI at $01A0, pushed address $01A2) [C] So EI with IME already 1 changes
nothing.

8.17. [M] EI, DI: no interrupt in between, and none after. EI, NOP, DI: one interrupt, after NOP. (me: rapid_di_ei,
all consoles)

8.18. [M] DI works at once: if an event comes in the M-cycle in which DI is fetched, DI is not executed; if it comes
one later, there is no interrupt. (me: di_timing-GS on DMG, MGB, SGB; mi: hblank_int_di_timing_a and b) The same on
the CGB in both speeds: hw: set_clear_ime_delays lets the timer event come in every M-cycle around EI and DI. Why
di_timing-GS fails on the CGB: O4.

8.19. [M] RETI sets IME without delay: if something is pending, it is served before any instruction at the return
address. The pushed address is the return address again. (me: reti_intr_timing; T 3.3)

8.20. [C] EI, RET: RET is the instruction that follows, so the interrupt comes at the return address, not inside the
handler. (8.15)

8.21. [D] RETI sets IME also if DI was used in the handler; RET leaves IME as it is. (N 27)

## 9. HALT ($76)

9.1. [D] HALT stops the processor until something is pending. IME does not matter for waking, IE does: a bit in IF
that IE does not allow never wakes it. Timer, DIV, serial, picture and sound go on. (P halt; N 22)

9.2. [M] OAM DMA stands still while the processor is halted, and goes on afterwards; exactly: 9.16. (T 9.1; hw:
dma_halt_stop_speedchange: the copy is complete after HALT, STOP mode and speed switch) DMA to VRAM in HBlank waits
too. (P VDMA; mealybug hdma_during_halt-C)

9.3. [M] The processor reads the byte after HALT in the M-cycle after the fetch of HALT, but does **not** move PC. (S;
ag: halt-prefetch) Everything odd below follows from this. Let h be the M-cycle of the fetch of HALT; then it reads
that byte and looks for interrupts in h+1. If it does not sleep, this byte is what it executes next, and h+2 reads
from the same address once more: a real second read, which can give another value. (ag: halt-prefetch, dh)

9.4. What happens in h+1:

| IME | pending in h+1 | |
|---|---|---|
| 1 | no | sleeps. Later: dispatch, pushed address is that of the byte after HALT. [M] (me: halt_ime1_timing; sa: ei_delay_halt, third line) |
| 0 | no | sleeps. Later: goes on with the byte after HALT, normally. IF is not changed. [M] (me: halt_ime0_nointr_timing; mi: int_hblank_halt_bug_a) |
| 0 | yes | does not sleep: the HALT bug, 9.6 |
| becomes 1 just now (EI, HALT) | yes | does not sleep: dispatch; pushed address is that of **HALT itself**, 9.8 |
| 1 for longer | yes, came just in h+1 | expected like the line above: O5 |

[M] This look in h+1 is the normal one, after all 4 clocks, on both machines: 9.10 begins in h+2. (ag:
halt-m0-interrupt, IME = 0, HALT fetched in cycle 62 of a line: with SCX mod 8 = 0 to 2 the mode 0 bit comes in cycle
63 and gives the HALT bug, with 3 to 7 it sleeps)

9.5. [M] HALT that does not sleep takes 1 M-cycle, like NOP. (T 3.3 and 4.10; mi: halt_bug counts 20 M-cycles: it fits
with 1 M-cycle and the counter of 12.3, not with 2) Comments in mi that say "halt takes two cycles" count as in 1.2.

9.6. [M] **The HALT bug**: the byte after HALT is fetched, but PC stays on it. So it is read again as the next byte.
(mi: halt_bug, halt_op_dupe, int_hblank_halt_bug_b; bl: halt_bug; hw: halt_bug_test, halt_bug_timing; P halt; T 4.10)

| after HALT stands | executed is |
|---|---|
| `INC A` | INC A twice |
| `LD A,$14` (3E 14) | LD A,$3E, then the byte 14 as INC D |
| `LDH A,($8C)` (F0 8C) | LDH A,($F0), then the byte 8C as ADC A,H |
| `RST x` | RST pushes its own address, so its RET comes back to the RST (P halt) |
| `NOP` | NOP twice: harmless |

The Smurfs (Super Game Boy version) needs the third line. (W)

9.7. [C] Simple way to build it: after such a HALT, fetch one byte without adding 1 to PC; everything else stays as
always. The models of 13.3 do it this way.

9.8. [M] EI directly before HALT, something pending: the interrupt is served, and its handler returns to HALT. What
HALT does then depends on IME and IF as always. After RETI it sleeps, or is interrupted again with the same address.
(sa: ei_delay_halt: with VBlank and STAT pending, both handlers see the address of HALT; the timer interrupt that
comes later sees HALT + 1; P halt) After RET it is a HALT with IME = 0: it sleeps, or gives the HALT bug if more is
pending. (ag: ei-halt, both machines) This is the HALT bug with IME = 1: PC was not moved, and the dispatch takes 1
from it. Nothing pending: EI, HALT sleeps like HALT with IME = 1. (me: halt_ime0_ei)

### How long waking takes

9.9. [M] Waking itself costs nothing. If the sleeping processor sees the interrupt in M-cycle w, then w is M-cycle 1
of the dispatch (IME = 1), or the fetch of the next instruction (IME = 0). The handler starts in w+5. (me:
halt_ime0_nointr_timing, all consoles: IME = 0 and 1 differ by exactly the 5 M-cycles; me: halt_ime1_timing2-GS: the
same as with NOPs, on DMG, MGB, SGB)

9.10. [M] **On the DMG the sleeping processor looks 2 clocks earlier in the M-cycle than the running one.** Take the
four clocks whose events all show in the same M-cycle c (8.7). An event in the first two of them wakes it in c; an
event in the last two wakes it in c+1. So depending on the source and its exact clock, an interrupt out of HALT comes
0 or 1 M-cycle later than one out of a row of NOPs. (C from: mi: int_hblank_halt_scx0 to 7 against
int_hblank_nops_scx0 to 7; me: hblank_ly_scx_timing-GS, which uses HALT, against mi: hblank_int_scx0 to 7, which do
not. Two authors, and one rule fits all. E says in general words that the delay depends on machine and source)

For the simple version: a running processor looks at IF after all 4 clocks of the M-cycle, a sleeping one after the
first 2. So every source must set its bit in the right half of the M-cycle: the timer in the second half, VBlank and
LY = LYC in the first, mode 2 in the second, mode 0 by its dot. The sheets of timer and picture chip have the last
word on the clock; the table that follows is what must come out.

9.11. [M] What it means for each source on the DMG. "Cycle" is c, counted from the M-cycle that writes LCDC and turns
the LCD on (that one is 0); a line has 114.

| Source | c | wakes in | tests |
|---|---|---|---|
| timer | the M-cycle in which TIMA is loaded from TMA | c+1 | mi: int_timer_halt, _nops, _incs, int_timer_halt_div_a b, int_timer_nops_div_a b |
| VBlank (bit 0) | 16416 = 144 x 114 | c | mi: vblank2_int_*, int_vblank2_*, lcdon_*_to_vblank_int_*; me: halt_ime1_timing2-GS |
| STAT, mode 1 | 16416 | c | mi: vblank_int_*, int_vblank1_* |
| STAT, mode 2 | 113, 227, ... (1 before the line) | c+1 | mi: oam_int_*, int_oam_* |
| STAT, LY = LYC | 114, ... | c | mi: lyc1_int_*, int_lyc_* |
| STAT, mode 0, first line after LCD on | 63 (SCX mod 8 = 0), 64 (1 to 4), 65 (5 to 7) | 64 (0 to 2), 65 (3 to 6), 66 (7) | mi: int_hblank_*_scx0 to 7 |
| STAT, mode 0, all other lines: cycle in the line | 63 (0 to 2), 64 (3 to 6), 65 (7) | 63 (0), 64 (1 to 4), 65 (5 to 7) | mi: hblank_int_scx0 to 7; me: hblank_ly_scx_timing-GS |
| serial | the M-cycle in which bit 7 of SC becomes 0 | c+1 | hw: serial_int_handle_timing_dmg_mode, which fails with c |
| joypad | not tested | O13 | |

No window and no sprites in the lines for mode 0. Mode 2 was measured in line 1 and later; line 0 of a frame and line
144: sheet of the picture chip. Each step of SCX is one clock, which is how the 2 clocks of 9.10 show.

9.12. [M] **On the CGB the sleeping processor wakes in c+1, with every source that was tried**, in DMG games, CGB
games and both speeds: the timer (hw: halt_exit_timings_*, int_timing_halt_* against int_timing_no_halt_*), serial (hw:
serial_int_handle_timing_*), LY = LYC (hw: lcd_irq_delay_timer_halt_* against _no_halt_*) and VBlank (hw:
vbl_irq_delay_timer_*; me: halt_ime1_timing2-GS and di_timing-GS fail there for this reason). Mode 2 and mode 0: O3.

9.13. [M] HALT with IME = 0 wakes in the same M-cycle as with IME = 1 also on the CGB. (me: halt_ime0_nointr_timing;
hw: halt_exit_timings_ime_disabled_* and _enabled_*)

9.14. [C] HALT with IE = 0, or when no allowed source can ever fire (LCD off and only VBlank allowed), sleeps for
ever. The core has to go on counting time and give the player its pictures.

9.15. [D] Nintendo tells the makers to put a NOP after every HALT, and not to use HALT while a DMA to VRAM in HBlank
is active. (N 116) So in most games the HALT bug does no harm; in The Smurfs it does.

9.16. [M] OAM DMA and HALT, exactly. In h, h+1 and h+2 the DMA moves one byte each, as always. The byte of h+2 then
stays on the bus until the processor wakes in w (9.9), and the next one moves in w+1: from h+2 to w only one byte
moves, however long it is. (hw: dma_copy_during_halt_speed, DMG, MGB and CGB: the processor reads the work RAM that
the DMA is reading and gets the bytes $05, $0B, $5F; me: madness mgb_oam_dma_halt_sprites: the DMA is frozen while it
writes its third byte, the one of h+2) The speed switch does the same, with the fetch of 11.8 as w. (the same hw test:
$00, $05, $59)

## 10. STOP ($10)

10.1. [D] STOP is meant to stop the clock of the whole machine until a button is pressed; on the CGB it also switches
the speed. No licensed game uses it for anything but the speed switch. (P Reducing Power Consumption; N 22, 34)

10.2. [D] STOP is written with a second byte, which should be $00. Whether that byte is skipped ("2 bytes") or
executed as the next instruction ("1 byte") depends on the table. Its value is not looked at. Dr. Rin ni Kiitemite!
has another value there and works. (P; W; O12)

10.3. [D] All cases. "Button": one that is held down and selected by bits 4, 5 of JOYP, so that one of P10-P13 is low.
"Switch": bit 0 of KEY1 is 1, CGB only. "Pending" as always, whatever IME is. (P STOP chart; S has the same for the
first four) [M] on the CGB for the first line (hw: speed_change_cancel, with a button held) and the lines 5 and 6 (11.8,
11.9).

| Button | Switch | Pending | IME | Length | Then | DIV | Our core |
|---|---|---|---|---|---|---|---|
| yes | any | no | any | 2 | HALT mode | goes on | the same |
| yes | any | yes | any | 1 | goes on at once, like NOP | goes on | the same |
| no | no | no | any | 2 | STOP mode | set to 0 | the same |
| no | no | yes | any | 1 | STOP mode | set to 0 | the same |
| no | yes | no | any | 2 | speed changes, HALT mode that ends by itself (11.4) | set to 0 | the same |
| no | yes | yes | 1 | 1 | speed changes, goes on at once: dispatch, 11.9 | set to 0 | the same |
| no | yes | yes | 0 | ? | the processor does random things | ? | as if IME were 1: O11 |

10.4. [D] In STOP mode the oscillator stands: DIV, timer, picture, sound and serial with own clock all stand. Only
serial with a clock from outside could move. (N 22; P Timer Obscure Behaviour: the counter stands) On the CGB sound is
still heard, says T 3.5.

10.5. [D] STOP mode ends when one of P10-P13 goes low: a selected button is pressed. If JOYP selects nothing (bits 4
and 5 both 1), it never ends. IE and IF do not end it. (P; N 22; T 3.6)

10.6. [D] After the button, 2^17 = 131,072 clocks pass until the processor runs, at the address after STOP. (N 22; K17
saw about the same after a reset) At 4.19 MHz this is 31 ms, in double speed half of it. Details: O7.

10.7. [D] The screen in STOP mode: O8. Our core: white picture on the DMG, black on the CGB; no sound.

10.8. [C] What a core alone should do, without a second console on the cable: only the buttons can end STOP mode. Draw
the still picture of 10.7 once per frame, give silence, ask for the buttons, and count no time. When a selected button
goes down: let 2^17 clocks pass and go on. Keep "in STOP mode" in the saved state.

10.9. [C] Do not confuse STOP mode with a crash: a game that runs into data often meets $10 with nothing selected in
JOYP and then stands for ever. That is what the console does.

## 11. Speed switch, as the processor sees it (CGB games only)

11.1. [D] KEY1 is $FF4D. Bit 7 (read only): 1 = double speed. Bit 0: 1 = the next STOP switches. Bits 6-1 read as 1.
So it reads $7E at the start, $7F when prepared, $FE in double speed. (P CGB Registers, Power-Up Sequence; T 3.7) On
the DMG, and on a CGB with a DMG game, it reads $FF and does nothing. (me: misc unused_hwio-C)

11.2. [D] STOP with bit 0 set switches from one speed to the other; bit 0 becomes 0, bit 7 changes. (P; N 34)

11.3. [D] The way Nintendo tells: IE = 0, IF = 0, JOYP = $30, KEY1 = 1, STOP. (N 36; P and T 3.8 the same without IF)
Then the fifth line of 10.3 is the only one that can happen.

11.4. [M] How long it takes: 2^17 clocks = 32,768 M-cycles of the **new** speed, 15.6 ms to double and 31.3 ms back,
and 3 M-cycles of the old speed in front. Exactly: 11.8. N 35 says about 16 and 32 ms, P STOP chart about $20000
clocks. T 3.8 has 76 clocks less, P CGB Registers 2050 M-cycles: both are ruled out by the tests in 11.8.

11.5. [M] An interrupt that gets pending in this time ends it early, like HALT (9.12). (ag: caution/spsw-interrupts;
hw: speed_change_cancel; P STOP chart) With a button held and selected at STOP the processor hangs if IE = 0: it is
the first line of 10.3, HALT mode, and the speed does not change. (hw: speed_change_cancel; T 3.8)

11.6. [D] In double speed the processor, timer, DIV, serial clock and OAM DMA run twice as fast; picture, sound and
DMA to VRAM do not. An M-cycle is then 2 dots. (P CGB Registers) All numbers of M-cycles in this sheet stay the same.
(bl: interrupt_time for interrupts; T 4.9)

11.7. [D] The wait happens only with STOP. Writing KEY1 does nothing by itself.

11.8. [M] The M-cycles of the switch, fifth line of 10.3, both directions, CGB B, C, D and E:

| M-cycle | |
|---|---|
| h | fetch of STOP |
| h+1 | the byte after it is read; pending is looked at |
| h+2 | the whole counter behind DIV is set to 0, the speed changes |
| h+3 to h+32770 | the processor sleeps, in the new speed |
| h+32771 | fetch of the next instruction. The counter has just reached 4 again, so DIV reads $00 |

(ag: spsw-div, spsw-stop-prefetch, spsw-tima; hw: speed_change_timing_fine: a wait one M-cycle longer or shorter
fails) In this time DIV, TIMA, serial and the picture chip run on as in HALT, and a timer interrupt can come. (ag:
spsw-tima, spsw-mode0, caution/spsw-interrupts) OAM DMA stands (9.16), DMA to VRAM too (T 3.8).

11.9. [M] Something pending and IME = 1, sixth line of 10.3: no wait; the dispatch begins (its M-cycle 1) in h+2 on CGB
E, in h+1 on CGB B and C. (ag: caution/spsw-interrupts-cgbE and -cgbBC, which warns that this can make a real CGB
unstable) Our core: as E. No sane game does it.

11.10. [C] In dots, from the first clock of the fetch of STOP to the first clock of the next fetch: 65,547 to double,
131,078 back. That is 12 + 65,536 - 1 and 6 + 131,072; the single dot is how the two clocks lie to each other after
the change. Found by fitting; gives 119 of the 120 values of ag: spsw-mode0 (CGB B, C, E), with a simple picture chip.

11.11. [M] The reset of the counter in h+2 can count TIMA up once, like a write to DIV, if the counter bit that TAC
selects is 1. But in some cases the bit must have been 1 already one M-cycle before: on CGB E with the TAC clocks 00,
10 and 11, on B and C with 00 only. (ag: spsw-tima-cgbE and -cgbBC) Our core: as E. Sheet of the timer.

## 12. State when the game starts

12.1. [M] Registers when the first byte at $0100 is fetched. We do not run the boot program, so the core sets them.

| | DMG (A, B, C) | CGB, CGB game | CGB, DMG game | DMG 0 | MGB |
|---|---|---|---|---|---|
| A | $01 | $11 | $11 | $01 | $FF |
| F | $B0, see 12.2 | $80 | $80 | $00 | $B0, see 12.2 |
| BC | $0013 | $0000 | $0000, see 12.2 | $FF13 | $0013 |
| DE | $00D8 | $FF56 | $0008 | $00C1 | $00D8 |
| HL | $014D | $000D | $007C, see 12.2 | $8403 | $014D |
| SP | $FFFE | $FFFE | $FFFE | $FFFE | $FFFE |
| PC | $0100 | $0100 | $0100 | $0100 | $0100 |
| test | me: boot_regs-dmgABC; hw: cpu_registers_initial_dmg | hw: cpu_registers_initial_gbc | me: misc boot_regs-cgb | me: boot_regs-dmg0 | me: boot_regs-mgb |

The first two columns are ours. Games tell a CGB by A = $11; a CGB game must find it.

12.2. [D] Parts that depend on the cartridge. DMG, MGB: if the checksum of the header ($014D) is 0, H and C in F are
0, so F = $80. CGB with a DMG game made by Nintendo (old licence byte $01, or $33 with the letters "01"): B = sum of
the 16 bytes of the title; HL = $991A if B is then $43 or $58. (P Power-Up Sequence)

12.3. [M] The counter behind DIV (16 bits, DIV is its upper byte) has reached this value in the M-cycle that fetches
the byte at $0100; a read of DIV in that M-cycle would give its upper byte, and it grows by 4 in each M-cycle. Found
by running the tests with the model of 13.3 and many start values in steps of 4; for each machine exactly one passes.
(me: boot_div-dmgABCmgb, boot_div-dmg0, misc boot_div-cgbABCDE, boot_div-cgb0, boot_div-A; hw: sys_clocks_init_*; mi:
poweron_div_000, 004, 005 agree for the DMG; T 5.1 gives the values of hw)

| DMG A B C, MGB | DMG 0 | **CGB, CGB game** | CGB A to E, DMG game | CGB 0, DMG game | AGB, CGB game | AGB, DMG game |
|---|---|---|---|---|---|---|
| $ABCC | $1830 | **$1EA0** | $2678 or $267C | $2884 | $1EA4 | $267C or $2680 |

On the CGB the time of the boot program depends on the header: $2678 with the one of Mooneye (old licence byte $33, new
one "ZZ"), $267C with the one of hw (old licence byte $00). $1EA0 was measured with the header of hw (flag $C0, old
licence byte $00), in one console; other headers: O16.

12.4. [M] IME = 0. IE = $00. IF reads $E1: a VBlank is pending from the first moment. (me: boot_hwio-dmgABCmgb, misc
boot_hwio-C; P) A game that sets IE = 1 and EI without clearing IF gets an interrupt at once. TAC = $F8, TIMA = TMA =
0.

12.5. [D] RAM is random at power on. (P Power-Up Sequence) Our core: fixed content, so that two runs are the same.

## 13. For the fast version, and how this was checked

13.1. [C] Only these things can change whether an interrupt is taken: an event of timer, picture, serial or joypad; a
write to $FF0F or $FFFF, also by PUSH, CALL, RST, LD (nn),SP or a dispatch with a strange SP; EI, DI, RETI; the
dispatch itself. Between two of them nothing has to be checked. So: compute the M-cycle c of the next event, run
instructions until the first fetch in or after c, then look (8.7).

13.2. [C] What changes the next event: writes to DIV, TIMA, TMA, TAC, LCDC, STAT, LYC, SCX, WX, WY, SC, JOYP, KEY1
with STOP, IE, and a DMA to VRAM (it takes time from the processor). Each has to count with the exact M-cycle of the
write, which is not always the last one of the instruction: LD (nn),SP, PUSH, CALL and RST write twice; INC (HL) and
its relatives read and write in two M-cycles that follow each other.

13.3. How the numbers were checked. Two small models of the processor were written from these facts only, by two
writers, the first for the DMG, the second for DMG and CGB and with timer, serial, OAM DMA, speed switch and a simple
picture chip (they are in no repository). On bl, me, mi and sa both agree. What passes: bl: cpu_instrs 01 to 11,
instr_timing, mem_timing, mem_timing-2, halt_bug; me: every test of `acceptance` about instructions, interrupts, EI,
DI, HALT, timer and OAM DMA, ppu/hblank_ly_scx_timing-GS, misc boot_div and boot_regs; mi: 168 tests about interrupts
and HALT; sa: ei_delay_halt; ag: ei-halt, halt-prefetch, halt-m0-interrupt, spsw-div, spsw-stop-prefetch,
caution/spsw-interrupts-cgbE; hw, compared with the memory of the consoles: halt_bug_test, halt_bug_timing, halt_if,
halt_strange_things, speed_change_*, cpu_registers_initial_*, halt_exit_timings_*, int_timing_*,
set_clear_ime_delays, timer_ and serial_int_handle_timing_*. As on the real CGB, me: di_timing-GS and
halt_ime1_timing2-GS fail in its CGB. Without the rule of 9.10, hblank_ly_scx_timing-GS and eight tests of mi about
HALT fail. Not in the models, so not checked: boot_hwio, unused_hwio, timer/tima_write_reloading, tma_write_reloading,
the edges of 11.11.

13.4. The first model agrees with all 498,000 cases of L (all bytes but 10 and 76): registers, flags, memory, and kind,
place and order of each bus access. The tables of 3.1, 3.6 and 4.1 were read out of this file by a script and compared
with the model: all 512 bytes (256 and 256) are there, each once, with the same M-cycles, accesses and fixed flags.

13.5. [C] mi: halt_op_dupe_delay expects DIV = $55 some 64 M-cycles after DIV was set to 0. Only $00 or $01 is
possible there; the number looks like a leftover. Do not use this test.

13.6. Test programs for this part of the core, in this order: bl: cpu_instrs, instr_timing, mem_timing; me: acceptance
(without ppu, serial, timer), interrupts/ie_push; sa: ei_delay_halt; bl: halt_bug; ag: halt/*; mi: int_*, *_halt_*;
me: hblank_ly_scx_timing-GS; for the CGB hw: interrupts/*, cpu/speed_change_*, ag: speed-switch/*. Mooneye tests end
with `LD B,B` and B C D E H L = 3 5 8 13 21 34. GBMicrotest puts 1 into $FF82 for "passed", $FF for "failed", with the
value found in $FF80 and the one expected in $FF81. hw writes its results to cartridge RAM from $A000, to be compared
with its .sav files; the tests with CGB mode run once per speed.

---

## Open

What nobody knows, or where sources disagree, and what our core does until somebody knows.

**O1. The two writes of the dispatch.** M-cycles 4 and 5 (S, from the chip) or 3 and 4 (P, T; T says it was taken from
the Z80 and not tested). The sum is 5 in both. It shows only if SP points at a register that changes, or into OAM
during a DMA. No test for it was found. Our core: 4 and 5.

**O2. The exact moment of 8.12 and 8.13.** Known: after the write of the upper byte, before the lower. Not known:
whether an event in M-cycle 5 itself still counts; what stays in IF if the source sets the same bit again just then;
what happens if the pushes hit $FF0F (SP = $FF10 or $FF11). None of the tests in 13.3 comes to this moment (looked for
with the model). Our core: chosen and cleared at the beginning of M-cycle 5, before the events of that M-cycle and
before its write. So a push of the upper byte to $FF0F changes what is served, one of the lower byte comes after the
clearing and stays.

**O3. Mode 0 and mode 2 out of HALT on the CGB.** The other sources are measured: c+1 (9.12). For mode 2 mi:
oam_int_halt_* pass on a Game Boy Advance SP, which fits c+1. For mode 0 nobody compared HALT with NOPs on a CGB. Our
core: c+1 for both. Keep it as a small table (source, machine), so that a later finding changes only numbers.

**O4. DI on the CGB.** Closed: no delay (8.18). me: di_timing-GS fails on the CGB because it starts its count with a
HALT, which wakes later there (9.12); its comment blames DI.

**O5. An interrupt that comes exactly in the M-cycle after the fetch of HALT, with IME = 1 for longer.** By the
mechanism of 9.3 the pushed address is that of HALT itself, so the program sleeps again after the handler, until the
next interrupt. Proven only for EI, HALT (9.8); none of the tests in 13.3 comes to the other case (looked for with the
model). Our core: the same for both.

**O6. HALT, HALT with IME = 0 and something pending.** Closed: the processor fetches the second HALT again and again,
for ever, and would go on with another byte if memory gave one. (dh: the second HALT lies in VRAM; when mode 3 begins
the read gives $FF, and RST $38 is executed) Our core: the same. The fast version must let time run in this loop.

**O7. Waking from STOP.** N: 2^17 clocks. S: a joypad interrupt with IME = 1 during waking can jump to $0000 or leave
SP unchanged. Our core: 2^17 clocks in which the processor and the DMAs stand, and the timer and the picture run, as in
a speed switch; then the next instruction; if joypad is pending and IME = 1, a normal dispatch. The counter behind DIV
begins with 0, and is 0 again at the end.

**O8. Screen in STOP mode.** T 3.5: LCD on: white, on all models; LCD off: black on the CGB. P: DMG with the LCD off:
a black line, can damage the LCD; CGB with the LCD on: black, but in mode 3 it keeps drawing (P Pixel FIFO lists per
mode which of VRAM and palettes the picture chip can still reach at the moment of STOP). Our core: 10.7.

**O9. Length of the speed switch.** Closed: 11.8.

**O10. What the picture chip draws during the speed switch.** That everything but the processor and the DMAs runs is
measured (11.8), against P CGB Registers, where DIV stands. Open is the picture: P says black in mode 0 and 1, no
objects if STOP came in mode 2, as always in mode 3. Our core: draws as always.

**O11. STOP with the switch prepared, something pending, IME = 0.** P: random. Our core: length 1, speed changes, DIV
= 0, no wait.

**O12. Second byte of STOP not $00.** T 3.9 says it "turns the LCD on"; P says it is ignored; a game does it (10.2).
[C] T's test (hw: corrupted_stop) selects all buttons and waits for a press; its next STOP comes while the button is
still held, which is the first line of 10.3: HALT mode, and the LCD runs. So no contradiction. Our core: ignored.

**O13. Joypad out of HALT.** Not measured (serial: 9.11, 9.12). Known is only this, on all machines: if a button is
held and the program selects its line by writing JOYP, the bit in IF is not yet seen in the M-cycle of the write, but
comes 2 to 6 M-cycles later. (hw: joy_interrupt_manual_delay: the handler finds A from after the LD A,n that follows)
Our core: wakes in c+1.

**O14. "HALT can be late by up to 6 cycles" on machines before the CGB** (K16). The writer saw it with a different
number of NOPs before HALT and did not know why. It may be the rule of 9.10 and clocks instead of M-cycles, or
something else. Our core: nothing more than 9.10.

**O15. Illegal bytes.** Whether OAM DMA and serial go on is not said (T: "probably" for serial). Our core: all go on.

**O16. The counter behind DIV at the start of a CGB game with another header.** Measured is $1EA0 for one header
(12.3). A DMG cartridge shows steps of 4 clocks between two headers; more with licence bytes and title is expected.
(P: cannot be given) Our core: $1EA0 for every CGB game.

**O17. HALT or STOP in the same M-cycle as the start of a DMA to VRAM.** Sheet of DMA. N 116 tells games not to do it.

**O18. Clock of the access inside an M-cycle for registers in the chip.** 1.4 is for the outer bus. G does not say it
for $FF00 to $FFFF. For the picture chip it matters in dots. Our core: as in 1.5, at the end of the M-cycle; the sheet
of the picture chip may say more.
