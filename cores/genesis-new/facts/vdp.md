# The picture chip of the Genesis (VDP 315-5313, "mode 5"): fact sheet

What somebody needs to write this part, in our own words, from the documents of the makers. No source of an emulator
was read for it. Mode 4 (Master System, Game Gear) is not in here.

**Sources.** The letters are used below, with the printed page.

| Letter | Document |
|---|---|
| O | Sega, Genesis Technical Overview 1.00 |
| S | Sega, Genesis Software Manual, the scan with pages revised in 1992 |
| S2 | the same manual, an older scan |
| A3, A4 | addendum 3 (interrupts) and addendum 4 (DMA, Mark III mode), bound into S |
| B12, B13 | Sega technical bulletins 12 (reset) and 13 (corrections), bound into S and S2 |
| X | Sega and Catapult Entertainment, "Getting Games Ready For XBAND" (modem games), January 1995, bound into S |
| N1, N2 | notes bound into S: "Corrections to the Manual"; "WAIT during Mega Drive VRAM READ" (February 1993) |
| G | Sega, Game Gear Hardware Reference Manual |
| M | Sega, Mark III Hardware Reference Manual |
| T | Texas Instruments, TMS9918A data manual |
| U | Motorola, M68000 User's Manual |

**Marks.** No mark: the document says it of the chip. **[rule]**: Sega tells programmers to do or avoid it; what the
chip does otherwise is not said. **[calc]**: calculated or concluded here from other facts. **[?]**: the scans are not
readable enough to be sure, or it is read out of a drawing. **[sister]**: said of the older chip of the Mark III or
Game Gear (or of the TMS9918A), not of this one. A hint, no proof.

Numbers with `$` are hexadecimal. Bit 0 is the lowest. "Word" is 16 bits. A cell is 8 x 8 dots. H32 and H40: picture 32
or 40 cells wide. V28 and V30: 28 or 30 cells high. Lines and columns count from 0.

## 1. Ports as the 68000 sees them

1.1. The ports. (O p.10, 18, 19, 21; S p.7, 10)

| Address | Read | Write |
|---|---|---|
| `$C00000`, `$C00002` | data port | data port |
| `$C00004`, `$C00006` | status word | control port |
| `$C00008` | H and V counter | - |
| `$C0000A` - `$C0000F` | [rule] do not touch | [rule] do not touch |
| `$C00010` / `$C00011` | [rule] | high byte forbidden; low byte is the PSG (sound chip, not part of this sheet) |
| from `$C00012` | [rule] do not touch | [rule] do not touch |

1.2. The two addresses of the data port do the same, and so do the two of the control port. (O p.19, 20)

1.3. A long access is two word accesses; bits 31-16 go first. This is true for data and control port. (O p.20, 27, 32)

1.4. [rule] The control port takes words or longs only. (O p.20)

1.5. The manual first allows byte writes to the data port (O p.28, 32). Sega took that back: data access is by word or
long only. (B13; N1; in S p.19 the sentence is struck out, in S p.23 it still stands) The reason given: after the
address was set, a bus cycle of word size, such as an instruction fetch, makes the chip treat the next access as a word
too. (N1) So do not build what the old text describes: one byte alone is written, to the address with bit 0 turned
over. (O p.28-30, tables)

1.6. When the 68000 writes a byte it puts the same byte on both halves of the data bus. Motorola calls it a property
of the present chip. (U table 3-1) So a byte write that the VDP takes as a word would be the byte twice [calc]. It
fits 14.12. If it is so: open (18.13).

## 2. Control port, address and code

2.1. A word whose top bits are `10` writes a register: (O p.20; column positions checked)

    15 14 13 | 12 .. 8     | 7 .. 0
     1  0  0 | register no | value

2.2. Any other first word is the first half of an address command. The second half follows as the next word. (O p.20,
27)

    first    15 14 = code bits 1, 0     13 .. 0 = address bits 13 .. 0
    second   7 6 5 4 = code bits 5, 4, 3, 2     1 0 = address bits 15, 14     the other bits are 0

As one long: `cmd = (code & 3) << 30 | (addr & $3FFF) << 16 | (code >> 2) << 4 | addr >> 14`. [calc]

2.3. So there is a state "first half seen" between the two words. Which events end it other than the second half: open
(18.4). [sister] On the Game Gear the next byte is a first one after power on, after the second byte, after a read of
the status, and after a read or write of the data port. (G p.17; the status also M p.12)

2.4. The codes. (O p.20, 27; read from the column positions of the table, and the same in both places)

| Code bits 5-0 | Meaning | Long for address 0 [calc] | In the older name |
|---|---|---|---|
| 000000 | read VRAM | `$00000000` | |
| 000001 | write VRAM | `$40000000` | |
| 001000 | read CRAM | `$00000020` | colours |
| 000011 | write CRAM | `$C0000000` | colours |
| 000100 | read VSRAM | `$00000010` | vertical scroll |
| 000101 | write VSRAM | `$40000010` | vertical scroll |

2.5. Code bit 5 starts a DMA (section 14). Memory to VRAM, CRAM, VSRAM: the write code plus bit 5 (long + `$80`). Fill:
100001 (`$40000080`). Copy: 110000 (`$000000C0`). (O p.37, 39, 44)

2.6. The other codes are not described: open (18.4).

2.7. After each access through the data port, read or write, register 15 is added to the address. The size of the access
does not matter: a word adds it once, a long twice. (O p.25, 28, 31, 32)

2.8. All 16 bits of the address are used for VRAM. For CRAM the manual shows bits 6-0, for VSRAM bits 6-0. (O p.28,
32, 33) Whether higher bits are ignored there, and that the address goes on at 0 after `$FFFF`, is not said: open
(18.13).

## 3. The three memories

3.1. VRAM: 65536 bytes, `$0000`-`$FFFF`. It is accessed a byte at a time inside the chip. (O p.28, 34, 36)

3.2. Writing a word to VRAM. Address bits 15-1 choose the pair of bytes, bit 0 chooses the order. A word never goes over
into the next pair. (O p.28; S p.19)

    even = addr & $FFFE
    bit 0 = 0:  vram[even] = data bits 15-8,  vram[even + 1] = data bits 7-0
    bit 0 = 1:  vram[even] = data bits 7-0,   vram[even + 1] = data bits 15-8

3.3. Bit 0 stays in the address for the addition of register 15. (O p.28) Test cases, worked out in the manual and also
got from 3.2 [calc], for the words W1, W2, ... : (O p.29, 30)

| Start | Register 15 | Bytes 0, 1, 2, 3 afterwards |
|---|---|---|
| 0 | 2 | high W1, low W1, high W2, low W2 |
| 0 | 1 | low W2, high W2, low W4, high W4 |
| 1 | 2 | low W1, high W1, low W2, high W2 |
| 1 | 1 | low W1, high W1, low W3, high W3 |

3.4. Reading VRAM gives the word at the even address. Bit 0 does not swap the bytes, but it counts in the next
address. (O p.31)

3.5. CRAM: 64 words of 9 bits, byte addresses `$00`-`$7F`. (O p.12, 32) Format: (O p.32, positions the same in the
read format)

    15-12 | 11 10 9 | 8 | 7 6 5 | 4 | 3 2 1 | 0
      -   |  blue   | - | green | - |  red  | -

3.6. The entry is `16 * palette + colour code`; its byte address is twice that. (S p.67)

3.7. VSRAM: 40 words, byte addresses `$00`-`$4F`. (O p.33) Bits 10-0 count (O p.33, 50); the glossary says 10 bits (O
p.12). Both are right in a way: outside interlace mode 2 only 10 bits have an effect (8.7).

3.8. Bit 0 of the address is not decoded for CRAM and VSRAM, but it counts in the addition. The manual says that
writes to odd addresses have "side effects" and does not say which. (O p.32, 33) Whether the bytes are swapped there:
open (18.13).

3.9. The unused bits of a word read from CRAM or VSRAM have no given value. (O p.32, 33)

3.10. Data that is read must not be followed too soon by a new address, or the read can go wrong. Between the last
read and the next address: more than 116 clocks of the 68000 in the picture, more than 12 in vertical blanking. Reads
after each other need no wait. (N2) [rule] A likely reason, but only a guess: after a read the chip already fetches the
next word.

3.11. All tables but the patterns can lie anywhere their base registers allow, and can overlap. Patterns of planes and
sprites always start at VRAM 0. (O p.79)

## 4. Registers

4.1. 24 registers, 0-23, write only. (O p.22) Bits shown as `0` or `1` are to be written like that [rule].

4.2. Bit 2 of register 1 is the switch of the modes: 1 is mode 5, all of this sheet. While it is 0, registers 11-23
take no value. Registers 0-10 are the ones the Mark III has too. (A4 part II)

| Reg | Bit 7 | 6 | 5 | 4 | 3 | 2 | 1 | 0 | Source |
|---|---|---|---|---|---|---|---|---|---|
| 0 | 0 | 0 | 0 | IE1 | 0 | 1 | M3 | 0 | O p.22 |
| 1 | 0 | DISP | IE0 | M1 | M2 | 1 | 0 | 0 | O p.22 |
| 2 | 0 | 0 | A15 | A14 | A13 | 0 | 0 | 0 | O p.22, plane A name table |
| 3 | 0 | 0 | A15 | A14 | A13 | A12 | A11 | 0 | O p.22, window name table |
| 4 | 0 | 0 | 0 | 0 | 0 | A15 | A14 | A13 | O p.23, plane B name table |
| 5 | 0 | A15 | A14 | A13 | A12 | A11 | A10 | A9 | O p.23, sprite table |
| 6 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | O p.23 |
| 7 | 0 | 0 | PAL1 | PAL0 | COL3 | COL2 | COL1 | COL0 | O p.23, backdrop |
| 8, 9 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | O p.23 |
| 10 | N7 | N6 | N5 | N4 | N3 | N2 | N1 | N0 | O p.23, line interrupt |
| 11 | 0 | 0 | 0 | 0 | IE2 | VSCR | HSCR | LSCR | O p.24 |
| 12 | RS0 | 0 | 0 | 0 | S/TE | LSM1 | LSM0 | RS1 | O p.24 |
| 13 | 0 | 0 | A15 | A14 | A13 | A12 | A11 | A10 | O p.24, H scroll table |
| 14 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | O p.24 |
| 15 | INC7 | INC6 | INC5 | INC4 | INC3 | INC2 | INC1 | INC0 | O p.25 |
| 16 | 0 | 0 | VSZ1 | VSZ0 | 0 | 0 | HSZ1 | HSZ0 | O p.25 |
| 17 | RIGT | 0 | 0 | WHP5 | WHP4 | WHP3 | WHP2 | WHP1 | O p.25 |
| 18 | DOWN | 0 | 0 | WVP4 | WVP3 | WVP2 | WVP1 | WVP0 | O p.25 |
| 19 | L7 | L6 | L5 | L4 | L3 | L2 | L1 | L0 | O p.26, DMA length |
| 20 | L15 | L14 | L13 | L12 | L11 | L10 | L9 | L8 | O p.26 |
| 21 | SA8 | SA7 | SA6 | SA5 | SA4 | SA3 | SA2 | SA1 | O p.26, DMA source |
| 22 | SA16 | SA15 | SA14 | SA13 | SA12 | SA11 | SA10 | SA9 | O p.26 |
| 23 | DMD1 | DMD0 | SA22 | SA21 | SA20 | SA19 | SA18 | SA17 | O p.26 |

4.3. What the single bits do. (O p.22-25)

| Bit | 0 | 1 |
|---|---|---|
| IE1 | line interrupt (level 4) off | on |
| M3 | H and V counter can be read | counter stopped, see 6.8 |
| DISP | picture off | picture on |
| IE0 | frame interrupt (level 6) off | on |
| M1 | DMA not allowed | DMA allowed |
| M2 | V28 | V30; [rule] only in a PAL machine |
| IE2 | external interrupt (level 2) off | on |
| VSCR | one vertical scroll value for each plane | one for every 2 cells of width |
| S/TE | shadow and highlight off | on |
| RS0, RS1 | both 0: H32 | both 1: H40. [rule] always set both alike |

| HSCR LSCR | Horizontal scroll | | LSM1 LSM0 | Interlace | | VSZ or HSZ | Plane size |
|---|---|---|---|---|---|---|---|
| 0 0 | whole plane | | 0 0 | none | | 0 0 | 32 cells |
| 0 1 | [rule] forbidden | | 0 1 | mode 1 | | 0 1 | 64 cells |
| 1 0 | every 8 lines | | 1 0 | [rule] forbidden | | 1 0 | [rule] forbidden |
| 1 1 | every line | | 1 1 | mode 2, double lines | | 1 1 | 128 cells |

4.4. Base addresses, all checked against the examples of O p.80, 81: [calc]

| Table | Base | Smallest step | Example |
|---|---|---|---|
| plane A | `(r2 & $38) << 10` | `$2000` | `$30` is `$C000` |
| window | `(r3 & $3E) << 10` | `$0800`; in H40 `$1000`, A11 is to be 0 [rule] | `$2C` is `$B000` |
| plane B | `(r4 & 7) << 13` | `$2000` | `$07` is `$E000` |
| sprites | `(r5 & $7F) << 9` | `$0200`; in H40 `$0400`, A9 is to be 0 [rule] | `$5F` is `$BE00` |
| H scroll | `(r13 & $3F) << 10` | `$0400` | `$2B` is `$AC00` |

4.5. Changing registers in the middle of a picture is allowed and used for effects: from the line interrupt (O p.16),
even the change between mode 4 and mode 5 (O p.22). When a new value counts: 7.6.

## 5. Status word (read of the control port)

5.1. The bits. (O p.19; order of the low byte after O p.44 and S2, because O p.19 and p.38 leave out DMA in the row)

| Bit | Name | 1 means |
|---|---|---|
| 15-10 | - | not used, no value given |
| 9 | EMPT | the write FIFO is empty |
| 8 | FULL | the write FIFO is full |
| 7 | F | the frame interrupt has happened |
| 6 | SOVR | too many sprites in one line: the 17th in H32, the 21st in H40 |
| 5 | C | two sprites have dots that are not colour code 0 at the same place |
| 4 | ODD | in interlace: the odd field is shown (0: the even one) |
| 3 | VB | in vertical blanking |
| 2 | HB | in horizontal blanking |
| 1 | DMA | a DMA is running |
| 0 | PAL | PAL machine (0: NTSC) |

5.2. What clears F, SOVR and C is not said for this chip: open (18.2, 18.7). [sister] On the TMS9918A and the Mark
III, reading the status clears the frame flag, the sprite flags and the interrupt. (T 2.3; G p.16; M p.5, 14) F also
comes when its interrupt is switched off; the interrupt is there as long as F and the switch are both 1. (T 2.3.1; G
p.16) The flag for too many sprites is only set while F is 0. (T 2.3.3; G p.16)

5.3. A program may wait for blanking with the VB bit instead of the interrupt. (A3 part 4)

## 6. Lines, clocks and counters

6.1. Picture: 256 x 224 (H32) or 320 x 224 (H40) dots; with V30 240 lines. (O p.13)

6.2. Lines in a frame. The blanking lines that Sega prints for PAL do not add up; the calculated ones are right. (O
p.14; S p.8)

| Machine | All lines | Picture | Blanking, printed | Blanking [calc] |
|---|---|---|---|---|
| NTSC, V28 | 262 | 224 | 38 | 38 |
| PAL, V28 | 312 | 224 | 98 | 88 |
| PAL, V30 | 312 | 240 | 82 | 72 |

With one wrong number in these rows the 312 is not safe either. [sister] The PAL chip of TI has 313 lines. (T 3.6.2)
Open: 18.3.

6.3. 68000 clock: NTSC 7.67 MHz, PAL 7.60 MHz. (O p.72)

6.4. One line takes 63.7 microseconds in an NTSC machine. (A3 part 2)

6.5. [sister] H32 line of the Game Gear: 342 dots, which are 228 clocks of 3.579545 MHz. (G p.3, 33) That is 63.695
us, the 63.7 of 6.4, and 488.5 clocks of the 68000; a frame of 262 lines is then 59.92 Hz. [calc] If all clocks come
from one crystal, the 68000 has 228 * 15 / 7 = 488.57 clocks in a line. [calc, the 15 / 7 is a guess that fits 7.67]
With the same number a PAL line at 7.60 MHz takes 64.3 us, a frame of 312 lines has 49.9 Hz. [calc]

6.6. Dot clock [calc]: H32 5.369 MHz (from 6.5). H40 6.71 MHz, 5/4 of it, from the waiting times of 13.4 if both stand
for 32 dots. How many dots an H40 line has, blanking included, is not in the documents: open (18.3).

6.7. The counter word at `$C00008`. High byte: V counter. Low byte: H counter without its lowest bit, so one step is
two dots. (O p.21, 35)

| | High byte | Low byte |
|---|---|---|
| no interlace | V7-V0 | H8-H1 |
| interlace | V7-V1, then V8 in bit 0 | H8-H1 |

In the picture V goes `$00`-`$DF` (V28) or `$00`-`$EF` (V30), H `$00`-`$7F` (H32) or `$00`-`$9F` (H40). (O p.35) The
row "interlace" is printed without saying if it is mode 1, mode 2 or both: open (18.15).

6.8. M3 = 1 makes the counter keep its value when the input HL (light gun, modem) goes high; the same signal can raise
the level 2 interrupt. (O p.17, 35) With M3 = 0 HL does not stop it. (O p.35) The register list says shorter that M3 =
1 stops the counter. (O p.22) Whether it already stands before HL comes: open (18.16). HL comes from the pin TH of a
control port and is let through by bit 7 of the port's control register. (O p.75; O p.73 drawing [?]; more in
`machine.md`)

6.9. [rule] The V counter is not to be trusted in vertical blanking. (O p.35) Its values there: open (18.3).

6.10. [sister] Game Gear: H counts `$00`-`$93`, then `$E9`-`$FF` (171 steps); both counters have 9 bits inside; V
steps and the line interrupt comes when H is `$F4`. (G p.33) The number of steps may be used as a hint for H32. The
place `$F4` must not: see 7.5.

## 7. Interrupts

7.1. Three sources, autovectors of the 68000. (O p.16) Vector number `$18` + level (U 5.1.4), address four times that.
[calc]

| Source | Switch | Level | Vector address |
|---|---|---|---|
| frame (V) | IE0, register 1 | 6 | `$78` |
| line (H) | IE1, register 0 | 4 | `$70` |
| external (HL input) | IE2, register 11 | 2 | `$68` |

7.2. The frame interrupt comes just after vertical blanking has begun, the line interrupt just before the beam goes
back. (O p.16)

7.3. Register 10 holds N: the line interrupt comes after every N + 1 lines. 0: every line; 1: every second. (O p.16)
The first one of a picture comes at the end of line N, then N + 1 lines later and so on. For N = 0 this follows from
7.5; for other N it is [sister] (M p.18: value 94 means after the 95th line).

7.4. How the counter works. [sister] (G p.24, 25) In blanking it is loaded with N in each line and gives no interrupt.
In the picture it goes down by 1 in each line; if it is 0, the event comes instead and it gets N again. So a new N is
used only after the next event, unless it is written in blanking. (also M p.18) As a program, at the end of each line L:
[calc]

    L in the picture (0-223, V30: 0-239):   if cnt == 0:  line interrupt, cnt = r10;   else:  cnt = cnt - 1
    every other L:                          cnt = r10

**The two sister manuals differ by one line.** The Game Gear also counts in the line before the picture. There the
first event is one line earlier: with N = 11 after line 10 (G p.24). The Mark III manual has it after line N (M p.18).
The Genesis cannot do it like the Game Gear: with N = 0 the event No. 224 would then be at the end of line 222, and the
frame interrupt could not follow 14.7 us later (7.5). [calc, if Sega counts from the first event of a picture] Whether
the Genesis counts in the line after the picture instead: open (18.10).

7.5. With N = 0 the line interrupts are 63.7 us apart, and No. 224 of a V28 picture comes 14.7 us before the frame
interrupt. (A3 part 2) So No. 224 is the end of line 223, No. 1 the end of line 0. [calc] 14.7 us are about 113 clocks
of the 68000, 79 dots in H32 or 99 dots in H40. [calc] On the Game Gear both come at the same H position (G p.33, 34),
so its `$F4` is not true here. A "No. 225" is named too, but there it is No. 224 taken a second time (7.8). Whether a
true event also comes at the end of line 224 is not said.

7.6. The chip loads registers and tables for a line in about 36 clocks of the 68000 around the end of the line before.
A routine of the line interrupt is too late for the line that is loaded just then; it changes the one after that. (O
p.16, text and drawing [?]) [sister] The same on the Game Gear, with an example: a horizontal scroll that is written
after line 23 shows from line 25 on. (G p.25) Colours and the single registers: open (18.8).

7.7. Each source stays pending until the 68000 takes it. The VDP sees only "an interrupt was taken" and not which
level. If line and frame are pending it takes it for the frame interrupt. (A3 part 2, the numbered steps of the drawing)
With the external interrupt the same happens: a line or frame interrupt that comes in between is cleared instead. (A3
part 4) So the rule is: each acknowledge clears the pending source with the highest level. [calc]

7.8. The case that this makes, with N = 0 and both on: the 68000 decides for the 224th line interrupt while a long
instruction (a multiplication) runs. Before it takes it, the frame interrupt arrives. The VDP clears the frame
interrupt and keeps the line interrupt. The 68000 runs the line routine twice and never the frame routine. (A3 part 2)
The opposite case, one of Sega's ways out: the program holds back level 4 with the status register of the 68000 (mask
5) from line 223 on. Then the frame routine comes first, and No. 224 after it, when the mask is lowered. (A3 part 2)

7.9. A line interrupt that comes while IE1 is 0 is not lost: one of Sega's ways out clears IE1 before the 224th and
sets it again, and then the 224th counts. (A3 part 2, solution A [?], one word unreadable)

7.10. A frame interrupt that comes while a DMA holds the 68000 waits; more than one of them are not counted. (X section
4.1: a DMA longer than a frame loses one)

## 8. Planes and scrolling

8.1. Two planes, A and B. Size of both from register 16, height x width in cells: 32x32, 32x64, 32x128, 64x32, 64x64,
128x32. (O p.47) The others would need more than 8192 bytes of table [calc] and are not listed.

8.2. A name table is rows of words, `width` words for each row, no gaps: entry at `base + 2 * (row * width + column)`.
(O p.47, 48; last entries `$7FE` and `$1FFE` checked)

8.3. An entry of planes and window: (O p.52)

| Bit 15 | 14, 13 | 12 | 11 | 10-0 |
|---|---|---|---|---|
| priority | palette | upside down | left and right swapped | pattern number |

8.4. A pattern: 32 bytes at `32 * number`, 4 bytes for each row from the top, two dots in a byte, the left dot in the
high half. A dot is a colour code 0-15; code 0 is transparent. (O p.53; S p.67)

8.5. Horizontal scroll table: pairs of words, plane A first, then B. Bits 9-0 count, 15-10 are free for the program.
(O p.49) The pair for a screen line L lies at base + (O p.49)

| Mode | Offset | Size used |
|---|---|---|
| whole plane | 0 | 4 bytes |
| every 8 lines | `4 * (L & ~7)`, so `$00`, `$20`, `$40` ... | the pairs between are not read |
| every line | `4 * L` | 896 bytes (V28), 960 (V30) (O p.47; S p.79; O p.79 has 980, see 17) |

8.6. A larger horizontal value moves the plane to the right. (O p.48, arrow; [sister] G p.24 says it in words, M p.17
says left; the drawing and G agree)

8.7. Vertical scroll in VSRAM: words, A and B in turn. Whole plane: words 0 and 1. Every 2 cells: words `2n` (A) and
`2n + 1` (B) for the screen columns `2n` and `2n + 1`, n = 0-19. (O p.51) 10 bits count, in interlace mode 2 11 bits.
(O p.50)

8.8. A larger vertical value moves the plane up, [?] from the drawing O p.50; [sister] G p.24 and M p.17 say it in
words.

8.9. The scroll modes are the same for A and B. (O p.48, 50) Planes wrap around at their edges: [sister] G p.24, M p.17;
for this chip it follows from the 10 bits and the smaller sizes. [calc]

8.10. A dot of a plane, from the facts above [calc]. W, H: plane size in cells; X, L: screen dot and line; no interlace.

    x     = (X - hscroll) & (8 * W - 1)
    y     = (L + vscroll) & (8 * H - 1)
    entry = word at base + 2 * ((y >> 3) * W + (x >> 3))
    row   = y & 7, or 7 - (y & 7) with bit 12;   column = x & 7, or 7 - (x & 7) with bit 11
    dot   = half byte "column" of the 4 bytes at 32 * (entry & $7FF) + 4 * row

In the 2-cell mode vscroll belongs to the pair `X >> 4`. That is safe while hscroll is a multiple of 16; else open
(18.8).

## 9. Window

9.1. The window takes the place of plane A in a part of the screen; there A is not shown at all. It does not scroll.
(O p.2, 59)

9.2. Register 17: `h = 16 * WHP` dots. RIGT = 0: window from the left edge to h. RIGT = 1: from h to the right edge.
WHP is 0-16 in H32, 0-20 in H40. (O p.56) Register 18: `v = 8 * WVP` lines. DOWN = 0: from the top to v. DOWN = 1:
from v to the bottom. WVP is 0-28 or 0-30. (O p.56)

9.3. So 0 in both registers is "no window". [calc]

9.4. With both registers set, the window is everything that at least one of the two covers. (O p.57, 58 [?]) That is how
the four drawings seem to be meant. They are not readable, and their captions alone do not say if "one of the two" or
"both": open (18.12).

9.5. Table: entries as in 8.3, patterns and priority as for plane A. (O p.59) Rows are 32 words in H32 and 64 words in
H40, where columns 40-63 are not shown. Entry for screen cell (column, row): `base + 2 * (row * 32 or 64 + column)`.
(O p.60)

9.6. A fault of the chip: with the window at the left and plane A scrolled sideways, the 2 cells of plane A right of
the border are wrong. Not with vertical scrolling only, and not with the window at the right. (O p.59) What is shown
there: open (18.12).

## 10. Sprites

10.1. The table holds 8 bytes for each sprite: 64 sprites in H32 (512 bytes), 80 in H40 (640 bytes). (S p.52, 55, 57,
79)

| Word | Bits | Meaning | Source |
|---|---|---|---|
| 0 | 9-0 | Y (bit 9 only counts in interlace mode 2) | S p.53, 55; S2 p.56 |
| 1 | 11, 10 | width in cells - 1 | S2 p.56, 57; place of the bits [?], from the order of the legend |
| 1 | 9, 8 | height in cells - 1 | the same [?] |
| 1 | 6-0 | link: number of the next sprite | S2 p.56 |
| 2 | 15 / 14, 13 / 12 / 11 / 10-0 | as 8.3: priority, palette, upside down, swapped, pattern | S2 p.56 |
| 3 | 8-0 | X | S2 p.56 |

The other bits are free for the program. (S2 p.56)

10.2. The screen begins at X = 128, Y = 128. Places where a sprite can be seen: X `$080`-`$17F` (H32) or `$080`-`$1BF`
(H40); Y `$080`-`$15F` (V28) or `$080`-`$16F` (V30). In interlace mode 2 Y `$100`-`$2BF` or `$100`-`$2DF`. (S p.53,
digits checked [calc])

10.3. Cells of a sprite are numbered down first, then to the right: cell (column, row) has pattern `number + column *
height + row`. (O p.64) How it is with a swapped sprite is a drawing that is not readable (S p.55): open (18.6).

10.4. Order: sprite 0 is first and lies in front; its link names the second, and so on. Link 0 ends the list. Sprites
that no link leads to are not shown. (S p.58; O p.63) [rule] A link of 64 (H32) or 80 (H40) and more, or a list
without 0 at the end, is not allowed. (S p.58)

10.5. Test case: links 0:2, 2:1, 1:10, 10:11, 11:13, 13:3, 3:4, 4:5, 5:15, 15:7, 7:0 show 11 sprites in this order. (O
p.63)

10.6. Limits of one line, whichever comes first. The list is taken in its order; what comes too late is not shown in
this line. (S p.57)

| | Sprites in the picture | In a line | Dots in a line |
|---|---|---|---|
| H32 | 64 | 16 | 256 |
| H40 | 80 | 20 | 320 |

10.7. The sprite at the limit of the dots is shown in part, from its left end: with sprites of 3 cells in H32 10 are
whole and the 11th has 16 dots. (S p.57; the manual writes H40 there, but only the 256 dots of H32 give this [calc])
With sprites of 4 cells 8 are shown in H32 and 10 in H40. (S p.57)

10.8. X = 0 is special: a sprite with X = 0 hides all sprites after it in the list, in the lines that it covers. (S
p.53, 54) In the drawing a sprite with other X comes before it in the list and stays visible. (S p.54) If it needs
such a sprite before it: open (18.5).

10.9. SOVR and C of the status: 5.1.

10.10. Between two sprites the first in the list wins, whatever their priority bits say. (S p.58: the link alone gives
the order) So the dot of the sprite layer is the first dot that is not code 0, and it brings its own priority bit.
[calc]

10.11. A dot of a sprite that is not swapped, from the facts above [calc]. w, h: size in cells; X, L: screen dot and
line; no interlace mode 2.

    dx      = X + 128 - sprite X,   dy = L + 128 - sprite Y
    visible = 0 <= dx < 8 * w  and  0 <= dy < 8 * h
    pattern = number + (dx >> 3) * h + (dy >> 3)
    dot     = half byte "dx & 7" of the 4 bytes at 32 * pattern + 4 * (dy & 7)

Swapped sprites: open (18.6). Whether a sprite near 511 comes back in at 0, and what the pattern number does after 2047:
not said, open (18.7).

## 11. Which dot wins, and colours

11.1. From front to back: sprite, A (or window), B with priority 1; then sprite, A, B with priority 0; then the
backdrop. A dot with colour code 0 lets the next one through. (O p.65, all eight cases checked; O p.66)

11.2. Backdrop: the colour that register 7 names, any of the 64. (O p.23)

11.3. DISP = 0: no picture. (O p.22) [sister] The whole screen has the backdrop colour. (G p.21) The memories are then
as fast as in vertical blanking. (O p.45)

11.4. Shadow and highlight, S/TE = 1. (O p.61, 67, 68; S p.62-65)

- Where neither A nor B has its priority bit set, everything is in shadow. The bit of the entry counts, so a
  transparent dot counts too. [calc]
- A sprite dot of palette 3 with code 15 is not shown. It puts what lies under it into shadow.
- A sprite dot of palette 3 with code 14 is not shown. It puts what lies under it into highlight.
- These two work on what has a lower place than the sprite dot (11.1).
- Every other sprite dot is an ordinary dot and shows its colour. (O p.67: palettes 0-2 with all codes, palette 3 with
  codes 0-13; the heading there says palettes 0-3, that must be a slip [calc]) Whether that colour is itself dark in an
  area of shadow is only in the drawings, which are not readable: open (18.6).

11.5. The brightness is a curve for each of the three: normal from least to most, shadow the darker part, highlight
the brighter part. The curves are not readable in the scans. (S p.68 [?]) Values: open (18.6).

## 12. Interlace

12.1. Mode 1: both fields show the same dots. Mode 2: the fields show different lines, so twice as many lines. The
number of cells stays the same. (O p.69)

12.2. In mode 2 a cell is 8 x 16 dots and a pattern has 64 bytes: 16 rows of 4 bytes. (O p.54) Sprites are twice as
many lines high for the same size. (S2 p.57)

12.3. In mode 2 the vertical scroll has 11 bits (8.7) and Y of sprites 10 bits, screen from 256 (10.2). Counter: 6.7.
Status bit ODD: 5.1.

## 13. Speed of access and the FIFO

13.1. The 68000 and the chip share the memories. In the picture the 68000 only gets a few places in each line. In
vertical blanking, and with DISP = 0, nearly all. (O p.34, 45)

| Accesses in one line | Picture | Blanking |
|---|---|---|
| H32 | 16 | 167 |
| H40 | 18 (only in the DMA table, 14.8) | 205 |

13.2. One access is a byte for VRAM, a word for CRAM and VSRAM. So a line of H32 takes 8 words to VRAM or 16 to CRAM.
(S p.24; O p.34 has 2 for the 8, see 17)

13.3. Writes go through a FIFO of 4 words. When it is full the 68000 is held until there is room. In blanking that
does not happen with writes of the 68000. (O p.34)

13.4. The longest wait: 5.96 us in H32, 4.77 us in H40. (O p.34) That is 32 dots in both (6.6), about 46 and 37 clocks
of the 68000. [calc]

13.5. Sega's comparison: in blanking a DMA is about twice as fast as the tightest loop of the 68000, in the picture both
are equally fast. (O p.36) That fits 14.9: 4.8 clocks a word against 10, for `move.l (a0)+,(a1)` has 20 clocks for two
words (U table 8-3). [calc]

## 14. DMA

14.1. Kinds, by register 23. (O p.26, 36, 37, 44)

| Bits 7, 6 | Kind | Length counts | Source |
|---|---|---|---|
| 0, SA23 | 68000 memory to VRAM, CRAM or VSRAM | words | bits SA23-SA1, a word address |
| 1, 0 | fill VRAM | bytes | the word written to the data port |
| 1, 1 | copy inside VRAM | bytes | VRAM address: register 21 is bits 7-0, register 22 bits 15-8, register 23 is `$C0` |

14.2. Before each: M1 = 1, register 15, length, source. The address command with code bit 5 comes last. [rule] M1 is 1
only during the DMA. (O p.37, 38, 42)

14.3. Memory to VRAM and the others: starts with the second half of the command. The chip takes the bus, moves the
data and gives the bus back. The source goes up by 2 for each word, the destination by register 15. (O p.37)

14.4. Meanwhile the 68000 stands still. (O p.36) It finishes the bus cycle that it is in before it gives the bus away.
(U 5.2.1) The Z80 goes on until it wants the memory of the 68000. (O p.36) [rule] So stop the Z80 before. (A4 part I)

14.5. Sources: `$000000`-`$3FFFFF` (cartridge) and `$FF0000`-`$FFFFFF` (RAM). (O p.36)

14.6. The words go to VRAM as in 3.2, two bytes each. (O p.36)

14.7. [rule] The last word of the command must be written as a word, not as half of a long, and must come out of RAM.
Otherwise the DMA fails now and then. O p.36 asks for it with a cartridge as the source, O p.82 and A4 part I with any
source. After a DMA out of RAM the first word of the data is to be written once more. (A4 part I, the ends of the lines
are cut off [?]) So the first word can be wrong on the real machine. A simple version can leave these failures out.

14.8. Bytes in one line; for CRAM and VSRAM the same numbers mean words. (O p.45; fill is one less than the first row,
copy is half of it [calc])

| | H32 picture | H32 blanking | H40 picture | H40 blanking |
|---|---|---|---|---|
| memory to VRAM | 16 | 167 | 18 | 205 |
| fill | 15 | 166 | 17 | 204 |
| copy | 8 | 83 | 9 | 102 |

14.9. For a whole vertical blanking Sega counts 36 lines (NTSC), 87 (PAL V28), 71 (PAL V30) (O p.45), less than there
are (6.2). So 36 * 205 = 7380 bytes in NTSC. (O p.3) In blanking one word takes 4.8 clocks of the 68000 (H40), in the
picture 54. [calc]

14.10. Fill: after the command (code 100001) the chip waits; the write to the data port starts it. (O p.38, 39) The
68000 runs on. (O p.38) It is for VRAM only and is meant to begin at an even address (O p.38), though the next page
gives the case of an odd one.

14.11. What a fill with a word writes, after the manual: (O p.40)
- address A even: the low byte to A, the high byte to A + 1;
- address A odd: the high byte to A - 1, the low byte to A;
- then register 15 is added again and again, and each step writes the high byte.

This is the other way round than a normal write (3.2), and the manual's own drawing for step 2 shows low and high
bytes in turn (O p.41, S p.31), against its text. **Do not trust it.** See 18.1.

14.12. A fill with a byte write puts that byte everywhere. (O p.41)

14.13. Copy: starts with the command (code 110000). It reads a byte and writes a byte, in turns. The source goes up by
1, the destination by register 15. (O p.42, 44) If the areas overlap, bytes that were just written are read again. (O
p.42)

14.14. While fill or copy run, the 68000 can only use the status, the counter and the PSG. (O p.38, 42) [rule] The end
is seen in status bit 1. (O p.38, 42)

## 15. The Z80 and this chip

15.1. The Z80 gets one interrupt: the frame interrupt, every 16 ms. The manual gives it a length of "64 ms", longer
than its period; it must be 64 microseconds, one line. (O p.90; [calc]) The line interrupt does not reach it. (O p.90)

15.2. The memory map of the Z80 shows no VDP, only the PSG at `$7F11`; from `$7F12` on access is forbidden. (O p.8, 90)

15.3. Its window `$8000`-`$FFFF` can show any 32 KB of the 68000's memory. (O p.89) With bank `$180` that is
`$C00000`-`$C07FFF`, so the ports would be at `$8000`-`$8008`, a byte at a time. [calc] If it works: open (18.14).

## 16. Power on and reset

16.1. The registers are 0 after power on. (A4 part II [?], damaged line) So the chip starts in mode 4, and registers
11-23 take nothing before bit 2 of register 1 is set (4.2). [calc]

16.2. A reset of the 68000 does not reset the VDP. A DMA that runs goes on, and what the program writes to the VDP
meanwhile has no effect. (B12)

## 17. Where the manuals are wrong or do not agree

| Where | Says | We take |
|---|---|---|
| O p.14, S p.8 | 98 and 82 blanking lines for PAL | 88 and 72 (6.2) |
| O p.45 | 36, 87, 71 lines of blanking for DMA | lines where the full speed is there; one or two less than all lines |
| O p.34 | 16 bytes are 2 words (maybe only a slip of the scan) | 8 (S p.24) |
| O p.79 | H scroll table of 980 bytes for V30 (maybe only a slip of the scan) | 960 (O p.47, S p.79, 240 * 4) |
| S p.51, O p.59 | base of the window table is in register 13 | register 3 (O p.22, 60) |
| O p.25 | one step of register 17 is one cell | two cells (O p.56) |
| O p.58 | register 17 = `$81`: window from the 4th cell on | from cell 2 on, as in 9.2 |
| O p.47, 60 | in tables 64 wide, the last row begins at `$1FC0` or `$0FC0` | `$1F80` and `$0F80`; the last entries `$1FFE` and `$0FFE` need it |
| S p.57 | 11 sprites of 3 cells in H40 | H32 (10.7) |
| O p.61 | the page for code 14 speaks of code 15 in its text | 14 is highlight, 15 is shadow (O p.68; S p.64, 65) |
| O p.90 | Z80 interrupt of 64 ms | 64 us |
| O p.16 | the frame interrupt comes just "after" the vertical retrace | after its start (drawings O p.14, 16; 14.7 us after line interrupt No. 224) |
| O p.36 | all three kinds of DMA can go to VRAM, CRAM and VSRAM | only the one from memory; fill is for VRAM (O p.38), copy inside VRAM (O p.42) |
| O p.81, S p.81 | H scroll table of 2 KB in the example for H40 | 1 KB (O p.79; the window begins 1 KB later) |
| O p.2 | pattern name of 10 bits | 11 (O p.52) |
| G p.24 / M p.18 | the first line interrupt comes after line N - 1 / after line N | after line N (7.4) |
| G p.24 / M p.17 | a larger horizontal scroll moves right / left | right (8.6) |
| O p.28, 32, 33 | byte access to the data port is fine | not to be used (B13) |
| O p.12 / p.33 | VSRAM has 10 / 11 bits | 11, of which 10 count without interlace mode 2 |
| O p.40, 41 | bytes of a fill | open (18.1) |

## 18. Open

Sorted by how much games depend on it, as far as we can tell. "Expected" is general knowledge without a document: each
one **needs a source** before it counts. What would answer them are measurements on a real machine that the community
wrote down. Take only descriptions and measurements from the places named: pages and forum threads there also show code
of emulators, and that must not be read for this core.

**18.1. What exactly does a fill write?** Many games clear the memory with it, some with a word whose halves differ.
Expected: the word that starts it is written like any other (3.2) and the address goes on; then, for each byte of the
length, the high byte goes to the address with bit 0 turned over, and register 15 is added. Also open: fill of CRAM
and VSRAM (O p.36 allows it, O p.38 does not), whether the two bytes of the first word count in the length, and what the
FIFO has to do with it.
Source: Plutiedev (DMA), SpritesMind (DMA fill tests).

**18.2. When are F and VB set and cleared?** Every game waits for one of the two.
Expected: F is set with the frame interrupt, also with IE0 = 0, and is cleared when the 68000 takes the interrupt, not
by reading. VB is 1 from the line after the picture to the line before the last one, and always 1 with DISP = 0.
Setting IE0 while F is 1 gives the interrupt at once ([sister] so in 5.2). The same question for the line interrupt:
7.9. If the rule of 7.7 also looks at sources that are switched off is open too. Source: SpritesMind (VDP timing),
Plutiedev.

**18.3. The place of all events in the line and in the frame.** Needed for raster effects and for all H-int games.
Expected: the line interrupt comes and V steps when H is `$85` (H32) or `$A5` (H40); the frame interrupt comes in line
224 at H about `$01`. For H32 this gives 14.5 to 14.7 us between them, and 7.5 has 14.7 [calc]. H counts `$00`-`$93`,
`$E9`-`$FF` in H32; `$00`-`$B6`, `$E4`-`$FF` in H40, whose line has 420 dots and a slower clock in the sync. But these
steps, two dots each, make 422 dots; 420 only comes out if the last step before the jump and the first one after it
have one dot each [calc]. So one of the numbers may be wrong. V in NTSC V28: `$00`-`$EA`, `$E5`-`$FF`; PAL has 313
lines (Sega prints 312, see 6.2), V28 `$00`-`$FF`, `$00`-`$02`, `$CA`-`$FF`; V30 `$00`-`$FF`, `$00`-`$0A`, `$D2`-`$FF`.
Edges of HB unknown.
Source: SpritesMind (H and V counter, by several people), Plutiedev; SMS Power for the older chip.

**18.4. The control port between the two words.** A frame interrupt between them is common.
Expected: the first half changes the low address bits and code bits 1, 0 at once; reading the status or using the data
port ends the waiting for the second half ([sister] so in 2.3); while it waits any word is taken as the second half,
also one that starts with `10`. Unknown codes, writing with a read code and reading with a write code; registers above
23: nothing known.
Source: SpritesMind, Plutiedev.

**18.5. The rules of the sprite with X = 0.** Used for masks at the edges of the picture.
Expected: it hides only if a sprite with other X came before it in this line, or if the line before ran out of dots.
Does it count in the two limits? Expected: yes. Source: SpritesMind (sprite masking test), Sonic Retro.

**18.6. Swapped sprites, size bits, shadow.** Three things which the drawings show and the scans do not.
Expected: a swapped sprite is mirrored as a whole, so the order of its cells turns too. Word 1: bits 11, 10 width,
bits 9, 8 height. A sprite with priority 0 in a shadow area is in shadow, one with priority 1 is not; code 14 of
palettes 0-2 is always normal; highlight on a shadow area gives normal. Brightness of a colour part c of 0-7: normal
c, shadow c / 2, highlight c / 2 + half of the most. Source: a better scan of S p.55, 62-65, 68; Plutiedev; Sonic
Retro.

**18.7. How sprites are found and counted.** Games with many sprites flicker in a way of their own.
Expected: sprites left or right outside the screen count in both limits; the walk stops after 64 or 80 sprites even
without link 0; a link of 80 and more ends it. Does running out of dots set SOVR? When does C come, and also outside
the screen? ([sister] They differ: T 2.3.2 yes, G p.16 only in the picture.) What do X, Y and the pattern number do at
their ends (10.11)? Expected: SOVR and C are cleared by reading the status. The chip works with an own copy of Y, size
and link, taken when VRAM is written, so that moving register 5 does not change those at once. Source: SpritesMind.

**18.8. When is each value read in a line?** Horizontal scroll, VSRAM, base addresses, DISP, H32 / H40, backdrop,
CRAM. The manual has only 7.6. [sister] The Game Gear takes the horizontal scroll once in each line, at the moment of
the line interrupt, and the vertical one once, just before the picture. (G p.24)
Expected: horizontal scroll once for each line; VSRAM for each pair of cells; backdrop and CRAM at once, with a wrong
dot at a write in the picture; H32 / H40 in the running line; V28 / V30 and interlace once a frame. In the 2-cell mode
with a scroll that is no multiple of 16: which value does the part of a cell pair at the left edge get? Source:
SpritesMind, Plutiedev (raster effects), Sonic Retro.

**18.9. DMA at its edges.**
Expected: length 0 is 65536; the source stays inside 128 KB, so SA17 and up never change; after a DMA the length is 0
and registers 21, 22 stand behind the last word; without M1 the command only sets the address; an odd destination
swaps the bytes as in 3.2. Destinations outside CRAM and VSRAM (`$80`, `$50` and up)? Sources that are neither
cartridge nor RAM? How long does the 68000 wait at the start?
Source: Plutiedev (DMA), SpritesMind.

**18.10. The line counter in all lines.** Section 7.4 is from the sister chips, and their manuals differ by one line.
Expected: counts at the end of lines 0-223 and once more in line 224; gets N in every line after that. So N = 0 gives
225 events, the last one after the frame interrupt. Source: SpritesMind (H-int tests).

**18.11. Where the places for access lie in a line,** and so how long the 68000 waits and when FULL and EMPT change;
whether reads wait until the FIFO is empty; how long a status poll takes. A simple version may spread the 16 or 18
places evenly (32 dots at most apart, 13.4, says that they are not quite even). Source: SpritesMind (VDP slots,
measured with a logic analyser).

**18.12. Forbidden and rare settings.** HSCR LSCR = 0 1 (expected: as every line, but only the lowest 3 bits of the
line count); the window with both registers set (expected: as in 9.4); size bits 1 0; planes of more than 8 KB; window
wider than the screen; what stands in the 2 wrong cells of 9.6; A11 and A9 set in H40 (expected: ignored); LSM 1 0; RS0
other than RS1; V30 on NTSC (expected: the picture rolls). Source: SpritesMind, Sonic Retro.

**18.13. Smaller things of the memories.** VSRAM above `$4F`; swapped bytes at odd addresses of CRAM and VSRAM
(expected: no swap); the unused bits of reads (expected: left over from the FIFO); bytes written to the data port
(expected: doubled, 1.6); bytes read: the high byte at even addresses, the H counter at `$C00009`; what a read of VRAM
gives if something was written after the address was set. Source: SpritesMind, Plutiedev.

**18.14. The Z80's way to the ports.** Sound programs reach the PSG at `$7F11`; a few read the V counter or status.
Expected: `$7F00`-`$7F1F` are `$C00000`-`$C0001F`; writes are doubled bytes; it works through the bank window too.
What happens when the Z80 wants the 68000's memory during a DMA (expected: it waits)? Source: SMS Power, Plutiedev,
SpritesMind.

**18.15. Interlace mode 2 in detail.** Few games (two-player modes).
Expected: the pattern number is taken times 64 without its top bit; the fields have 262 and 263 lines; ODD is 0
without interlace; the first field after switching? How the 10 or 11 bits lie on the V counter in blanking. Source:
Sonic Retro, SpritesMind.

**18.16. Bits of registers 0 and 1 that must be 0 or 1.** Expected: register 0 bit 2 = 0 leaves one bit for each
colour; bit 5 blanks the left 8 dots, as on the Mark III (M p.15); register 1 bit 7 is for 128 KB of VRAM. (Bit 2 is
known: 4.2.) Does M3 = 1 stop the counter at once (6.8)? The page after S p.87 has a table of the fixed bits, of which
the scan only keeps the title. Source: a better scan of that page; SpritesMind, SMS Power.

**18.17. The forbidden ports.** Expected: `$C0000A`-`$C0000F` give the counter too; `$C00013`, `15`, `17` are the PSG;
`$C00018` and `$C0001C` belong to a test register; reading the PSG stops the 68000 for good. Contents of the memories
after power on. Source: Plutiedev, SpritesMind.

## 19. How the numbers were checked

Bits and codes: the line spacing of the text of O keeps the columns of its tables, so empty cells can be counted. The
result was compared with S and S2 where they are readable, and with the worked examples of the manuals.

Calculated again with small scripts: base addresses, table ends, sprite limits, DMA sums, times, the long commands of
2.4, the word examples of 3.3, the list of 10.5, the eight cases of 11.1 and the sums in 18.3. The rule of 7.4 was run
as a program: with the extra line it gives the example of G p.24-25 (events after lines 10, 22, 23, 24, 25, 118, 119),
without it the one of M p.18, and only without it No. 224 of 7.5 falls on the end of line 223. That shows that the facts
fit each other. It does not show that the chip does it: nothing in here was tried on a real machine.

A second reader went through O, S, S2, the addenda and the cited pages of G, M, T and U again and compared each fact.

Not sure, and marked [?]: the drawing in 6.8, 7.6, 7.9, 8.8, 9.4, the places of the size bits in 10.1, 11.5, the last
part of 14.7, 16.1.
