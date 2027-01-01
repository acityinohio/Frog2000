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

From people who tried it on consoles, read as text on 2026-12-31. They are cited by name; "SpritesMind" is the forum
gendev.spritesmind.net, p the number of a post.

| Name | Document |
|---|---|
| Kabuto | Kabuto of TiTAN, SEGA Mega Drive / Genesis hardware notes 1.5 (mirror on Plutiedev), with the chapter: what he measured in four years |
| Plutiedev | Sik, pages of plutiedev.com, with the title of the page |
| Eke, Nemesis, Mask of Destiny, TmEE (= Tiido), TascoDLX, Charles MacDonald, Orion_ | posts on SpritesMind |
| Jorge Nuno, Miquel, Matt Grum, byuu | posts on SpritesMind: an oscilloscope on the video signal; bytes of a fill; decoding of addresses |
| the timing tables of p=17697 | a post on SpritesMind, captures of a logic analyser of November 2012; the page does not show who wrote it |

**Marks.** No mark: the document says it of the chip. **measured**: the writer saw it on a console. **belief**: somebody
says it and not how he knows. **[rule]**: Sega tells programmers to do or avoid it; what the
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

1.7. What answers at the addresses that Sega forbids. The PSG is there when A4 of the address is 1; A8 to A15 do not
count. (byuu, SpritesMind p=36194) **belief** `$C00018` and `$C0001C` are the chip's test registers: bits 11-8 written
to the first choose one, the second is its value. (Plutiedev, VDP debug port) Kabuto **measured** what bits 5-14 of
number 0 do. Reading them gives the word that the 68000 has fetched last, sometimes `$FFFF`. (Kabuto, the VDP ports)
**measured** Nothing says what `$C0000A` - `$C0000F` give; expected: the counter, because A3 = 1 and A4 = 0 as at
`$C00008`.

1.8. Reading the PSG and writing to the counter stop the console for good. (byuu, SpritesMind p=36194) **belief**, not
tried.

## 2. Control port, address and code

2.1. A word whose top bits are `10` writes a register: (O p.20; column positions checked)

    15 14 13 | 12 .. 8     | 7 .. 0
     1  0  0 | register no | value

2.2. Any other first word is the first half of an address command. The second half follows as the next word. (O p.20,
27)

    first    15 14 = code bits 1, 0     13 .. 0 = address bits 13 .. 0
    second   7 6 5 4 = code bits 5, 4, 3, 2     1 0 = address bits 15, 14     the other bits are 0

As one long: `cmd = (code & 3) << 30 | (addr & $3FFF) << 16 | (code >> 2) << 4 | addr >> 14`. [calc]

2.3. So there is a state "first half seen" between the two words. Which events end it other than the second half,
see 2.11. [sister] On the Game Gear the next byte is a first one after power on, after the second byte, after a read of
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
32, 33) Whether higher bits are ignored there, and that the address goes on at 0 after `$FFFF`, is not said:
2.13.

2.9. The control port is the address register itself, without a latch in front: a first word changes its lower half at
once, the second one its upper half. A first word with `10` at the top is a register write and changes the lower half
too; the chip then takes number and value from there, 2 dots later. The next word is a first one again. (Kabuto, the
VDP ports) **measured** [calc] So it leaves address bits 13-0 as the lower 14 bits of the word, and `10` in code bits
1, 0.

2.10. "Setting a VDP register will unset the current address, so if you need to keep writing or reading video memory
then you'll need to set the address again." (Plutiedev, VDP command reference) It follows from 2.9: no code of 2.4
ends in `10`. [calc]

2.11. After a first half the next word is the second half, whatever it is, unless the data port is used before.
(Kabuto, the VDP ports) **measured** Reading the status does the same: "reading back from the control port cancels
whatever was going on"; programs do it first of all. (Plutiedev, setting up the VDP) Nothing says that an interrupt or
the counter does.

2.12. What the bits of the code mean by themselves. Bit 0: write; bits 3-1: which memory; bit 4: "done", set by the
chip; bit 5: DMA waits or runs; the control port changes it only while M1 is 1. (Nemesis, SpritesMind "VDP internals";
he calls parts of it theory) **belief** What codes other than those of 2.4 do is in no document.

2.13. The address goes on at once, also if the word still waits in the queue. (Kabuto, the VDP ports) **measured**
With 64 KB of VRAM bit 16 has no effect on where a word goes, so after `$FFFF` comes 0. (Kabuto, 128 KB mode) [calc]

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
writes to odd addresses have "side effects" and does not say which. (O p.32, 33) The bytes are not swapped
there: 3.13.

3.9. The unused bits of a word read from CRAM or VSRAM have no given value. (O p.32, 33)

3.10. Data that is read must not be followed too soon by a new address, or the read can go wrong. Between the last
read and the next address: more than 116 clocks of the 68000 in the picture, more than 12 in vertical blanking. Reads
after each other need no wait. (N2) [rule] A likely reason, but only a guess: after a read the chip already fetches the
next word. The numbers fit this and 3.15: the longest time over two places of the picture is 100 dots of H40, with
the slow ones of the sync 114 to 123 clocks; over one place it would be 68 at most. (13.6, 6.13) [calc]

3.11. All tables but the patterns can lie anywhere their base registers allow, and can overlap. Patterns of planes and
sprites always start at VRAM 0. (O p.79)

3.12. VSRAM has 40 words in most consoles, and 64 from model 2 VA4 on. (Plutiedev, hardware issues) **belief** Where
there are 40, a read from `$50` on gives what the picture side has just fetched there, not word 0. (Nemesis,
SpritesMind "VDP internals") **belief**; he says that he could confirm all but this.

3.13. CRAM and VSRAM do not look at bit 0 of the address, so nothing is swapped there. (Nemesis, "VDP internals")
**belief**

3.14. The unused bits of a word read from CRAM or VSRAM are those of the word that was written to the queue four words
ago: the place in the queue that comes next. (Nemesis, "VDP internals", from his test program) **belief**

3.15. A read of VRAM takes the lower byte first, then the upper one, in two accesses. (Nemesis, "VDP internals")
**belief** With an odd address the word is said to be there after the first of them, so that the upper byte is still
that of the read before; he calls it a fault of the chip. **belief** 3.4 says nothing of it.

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

5.2. What clears F, SOVR and C is not in Sega's papers: 5.4, 10.23. [sister] On the TMS9918A and the Mark
III, reading the status clears the frame flag, the sprite flags and the interrupt. (T 2.3; G p.16; M p.5, 14) F also
comes when its interrupt is switched off; the interrupt is there as long as F and the switch are both 1. (T 2.3.1; G
p.16) The flag for too many sprites is only set while F is 0. (T 2.3.3; G p.16)

5.3. A program may wait for blanking with the VB bit instead of the interrupt. (A3 part 4)

5.4. F is set by the frame interrupt, whether it is switched on or not, and goes only when the 68000 takes that
interrupt. Reading the status, switching the interrupt off, or a new picture do not clear it. (Eke, SpritesMind
p=11687) **measured**, his test program for a cartridge that he ran on a console. In the interrupt program it reads 0
already. (Nemesis, p=8202) **measured** The first post of p=11081 says that a read clears it; its writer only
describes how he understands it.

5.5. VB is set when V goes from `$DF` to `$E0` (V30: `$EF` to `$F0`) and cleared when it goes from `$1FE` to `$1FF`,
so in the last line it is 0. HB: 6.12. (Kabuto, H/V counter values, from SpritesMind t=768; the tables of p=17697)
**measured** HB goes on in vertical blanking. (Eke, p=37032, with a flash cartridge) **measured**

5.6. With DISP = 0 VB is always 1. (Eke, p=37032) **belief** The counters go on. (the same) **belief**

5.7. Bits 15-10 are not driven: they keep what was on the bus, mostly the upper bits of the next instruction,
sometimes 1. (Kabuto, the VDP ports) **measured**

5.8. EMPT is not changed by setting up a read or by the data of a read. (Nemesis, "VDP internals") **belief** FULL: 4
words wait. (p=11081) **belief**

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
It is 313 (6.14).

6.3. 68000 clock: NTSC 7.67 MHz, PAL 7.60 MHz. (O p.72)

6.4. One line takes 63.7 microseconds in an NTSC machine. (A3 part 2)

6.5. [sister] H32 line of the Game Gear: 342 dots, which are 228 clocks of 3.579545 MHz. (G p.3, 33) That is 63.695
us, the 63.7 of 6.4, and 488.5 clocks of the 68000; a frame of 262 lines is then 59.92 Hz. [calc] If all clocks come
from one crystal, the 68000 has 228 * 15 / 7 = 488.57 clocks in a line. [calc, the 15 / 7 is a guess that fits 7.67]
With the same number a PAL line at 7.60 MHz takes 64.3 us, a frame of 312 lines has 49.9 Hz. [calc]

6.6. Dot clock [calc]: H32 5.369 MHz (from 6.5). H40 6.71 MHz, 5/4 of it, from the waiting times of 13.4 if both stand
for 32 dots. How many dots an H40 line has: 420 (6.11).

6.7. The counter word at `$C00008`. High byte: V counter. Low byte: H counter without its lowest bit, so one step is
two dots. (O p.21, 35)

| | High byte | Low byte |
|---|---|---|
| no interlace | V7-V0 | H8-H1 |
| interlace | V7-V1, then V8 in bit 0 | H8-H1 |

In the picture V goes `$00`-`$DF` (V28) or `$00`-`$EF` (V30), H `$00`-`$7F` (H32) or `$00`-`$9F` (H40). (O p.35) The
row "interlace" is printed without saying if it is mode 1, mode 2 or both: 6.15.

6.8. M3 = 1 makes the counter keep its value when the input HL (light gun, modem) goes high; the same signal can raise
the level 2 interrupt. (O p.17, 35) With M3 = 0 HL does not stop it. (O p.35) The register list says shorter that M3 =
1 stops the counter. (O p.22) It already stands before HL comes: 6.16. HL comes from the pin TH of a
control port and is let through by bit 7 of the port's control register. (O p.75; O p.73 drawing [?]; more in
`machine.md`)

6.9. [rule] The V counter is not to be trusted in vertical blanking. (O p.35) Its values there: 6.14.

6.10. [sister] Game Gear: H counts `$00`-`$93`, then `$E9`-`$FF` (171 steps); both counters have 9 bits inside; V
steps and the line interrupt comes when H is `$F4`. (G p.33) The number of steps may be used as a hint for H32. The
place `$F4` must not: see 7.5.

6.11. The H counter has 9 bits inside and goes up by 1 with each dot; the port shows bits 8-1. (Nemesis, SpritesMind
p=35660) **measured** In H40 the last step of the port before the jump and the first one after it have one dot each.

| | Counts | Dots | On the port |
|---|---|---|---|
| H32 | `$000`-`$127`, `$1D2`-`$1FF` | 342 | `$00`-`$93`, `$E9`-`$FF` |
| H40 | `$000`-`$16C`, `$1C9`-`$1FF` | 420 | `$00`-`$B6`, `$E4`-`$FF` |

6.12. The events of a line. The counts are those at which each begins. (Nemesis, p=35660, "confirmed through hardware
testing"; the tables of p=17697; Kabuto, H/V counter values) **measured** The clocks are counted from the step of V.
[calc]

| | H32 | Dot | Clock | H40 | Dot | Clock |
|---|---|---|---|---|---|---|
| V steps, line interrupt | `$10A` | 0 | 0 | `$14A` | 0 | 0 |
| right edge of the picture | `$118` | 14 | 140 | `$15A` | 16 | 128 |
| HB set | `$126` | 28 | 280 | `$166` | 28 | 224 |
| sync begins | `$1D9` | 37 | 370 | `$1CD` | 39 | 312 |
| sync ends | `$1F3` | 63 | 630 | `$1ED` | 71 | 626 |
| frame interrupt, in line 224 (240) | `$001` | 77 | 770 | `$001` | 91 | 788 |
| HB cleared | `$00A` | 86 | 860 | `$00B` | 101 | 868 |
| left edge of the picture | `$018` | 100 | 1000 | `$01A` | 116 | 988 |

So it is 788 clocks, 14.68 us, from the last line interrupt to the frame interrupt in H40: the 14.7 us of Sega (7.5).
[calc] Not all agree by a dot or two: Eke (p=11687) has the line interrupt one step of the port after V and the frame
interrupt at `$02`; Kabuto F at `$002` and the end of HB in H40 at `$00C`; the tables have half dots for HB in H40.

6.13. A line has 3420 clocks of the crystal in both widths, a dot 10 of them in H32 and 8 in H40. In the sync of H40
the clock is slower: a half dot takes 5 instead of 4, but not all: from count `$1CD` on it is four times 15 slow
halves and 2 fast ones. That makes 332 clocks for 34 dots; all others are fast. (Nemesis, p=35660, his table of the
sync, there with 314 clocks for the 32 dots of the sync and 10 for the first dot after it) **measured** Kabuto: about
32 dots slower, from 10 dots after the last one of the picture's border. Jorge Nuno (p=7843) with an oscilloscope:
about 313 clocks.

6.14. Lines and the V counter, 9 bits inside. (Nemesis, p=35660; Kabuto, H/V counter values) **measured**

| | Lines | Counts | V on the port jumps |
|---|---|---|---|
| NTSC, V28 | 262 | `$000`-`$0EA`, `$1E5`-`$1FF` | `$EA` to `$E5` |
| PAL, V28 | 313 | `$000`-`$102`, `$1CA`-`$1FF` | `$02` to `$CA` |
| PAL, V30 | 313 | `$000`-`$10A`, `$1D2`-`$1FF` | `$0A` to `$D2` |
| NTSC, V30 | 512 | `$000`-`$1FF`, no sync: the picture rolls | - |

So Sega's 312 is wrong. The last line is `$1FF`: the chip works through it like one of the picture, but does not show it
(10.22). The lines from the end of the picture to the one before it are 37, 88 or 72. [calc; Eke has the same]

6.15. With interlace the port shows V differently: mode 1 has V8 in bit 0 and V7-V1 above it, mode 2 has V7 in bit 0
and V6-V0 in bits 7-1. (Nemesis, p=35660) **measured** So the row "interlace" of 6.7 is mode 1.

6.16. M3 = 1: the port gives one value, that of the moment at which M3 was set. If HL falls meanwhile, it takes the
value of that moment. (Eke, p=11687, his test 1; the beginning of Sunset Riders needs it) **measured** So 6.8 is
answered: it stands at once.

6.17. A read of the counter can catch it while it changes: about one in 100 mixes old and new bits. (Nemesis, p=35660,
the number from memory) **measured**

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
The first one of a picture comes at the end of the line before N, so that a routine can change the picture from line N
or N + 1 on (7.6), then N + 1 lines later and so on: 7.4, 7.12.

7.4. How the counter works. [sister] (G p.24, 25) In blanking it is loaded with N in each line and gives no interrupt.
In the picture, and in the line before it, it goes down by 1 in each line; if it is 0, the event comes instead and it
gets N again. So a new N is used only after the next event, unless it is written in blanking. (also M p.18) As a
program, when the V counter steps to line L: [calc from 7.12]

    L = 0-224 (V30: 0-240):   if cnt == 0:  line interrupt, cnt = r10;   else:  cnt = cnt - 1
    every other L:            cnt = r10

**The two sister manuals differ by one line.** The Game Gear has it as it is here: the first event with N = 11 is at the
end of line 10 (G p.24). The Mark III manual has it at the end of line N: value 94 means after the 95th line (M p.18).
For the Genesis 7.12 settles it, and games agree: Altered Beast, After Burner II, Ghouls'n Ghosts and Mortal Kombat II
write a multiple of 8 for a change between two rows of cells, and with the count of the Mark III Burning Force shows
stray lines. [calc, from running them here]

7.5. With N = 0 the line interrupts are 63.7 us apart, and No. 224 of a V28 picture comes 14.7 us before the frame
interrupt. (A3 part 2) So No. 224 is the one at the step of V to 224, the end of line 223. [calc] By 7.12 there is one
at the step to 0 too: Sega's numbers are those of the lines, or do not count it. 14.7 us are about 113 clocks of the
68000, 79 dots in H32 or 99 dots in H40. [calc] On the Game Gear both come at the same H position (G p.33, 34), so its
`$F4` is not true here. A "No. 225" is named too, but there it is No. 224 taken a second time (7.8). A true event after
the frame interrupt is not named, and there is none (7.12).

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

7.11. When the 68000 takes an interrupt, the chip clears the flag of the level that it asks for at this moment, and
then asks for the other one if that still waits. (Eke, p=11687; also with both waiting) **measured** It asks only for
sources that are switched on, so this is 7.7 without those that are off. [calc]

7.12. V steps when H on the port is `$A5` in H40, and the line counter goes down one step later, "from line 0 through
$E0" (V30: `$F0`); it is loaded from register 10 when it runs out and in the other lines. (Eke, p=11687) **measured**
So the line is the one that V shows after its step, and the first count is at the end of line `$1FF`. [calc] With N = 0
there are 225 events, the last one 14.7 us before the frame interrupt, as 7.5 has it. [calc] [sister] The Game Gear
does the same (G p.24), and with 193 lines the Master System: Charles MacDonald (`sms.md`).

7.13. The interrupt line of the Z80 goes down together with F, and up again a line later, whatever the Z80 does. (Eke,
p=11687, "needs to be confirmed") **belief** It fits 15.1.

7.14. Both flags are set whether their interrupt is switched on or not, and stay until they are taken. A flag that
waits gives the interrupt as soon as it is switched on. (Eke, p=11687, tests 4 to 8) **measured** DISP changes nothing
about it. (the same) **measured**

7.15. The 68000 notices an interrupt that waits one instruction after the one that has switched it on. [calc] The chip
takes the value of a register 2 dots after the write (2.9), and the 68000 looks at its interrupt inputs in the last bus
cycle of an instruction (U figure 5-11; the scan does not show the clock). `move.w` to the control port has just one
bus cycle after its write, 4 clocks long, and the inputs have to stand still for a while before they count: it comes too
late. How long the way is, was measured by nobody whom we have read.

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

In the 2-cell mode vscroll belongs to the pair `X >> 4` while hscroll is a multiple of 16; for other values see 8.13.

8.11. HSCR LSCR = 0 1: the first eight pairs of the table again and again, so the pair lies at `4 * (L & 7)`.
(Plutiedev, VDP registers: "scroll eight lines, then repeat") **belief**

8.12. Only the lowest 8 bits of the line number count for the table of 8.5. (Kabuto, V28/V30 tricks) **measured**

8.13. How a line is fetched. First one access for the horizontal scroll of both planes. Then, 21 times in H40 and 17
times in H32, one access for two entries of A, two for their dots, and the same for B. The first of these pairs of
cells is column -1: it lies left of the picture. (Kabuto, memory access pattern and border; the 34 reads of entries in
a line of H32 also Mask of Destiny, SpritesMind p=17583, with a logic analyser) **measured** With `f = hscroll & 15`
pair n is shown at the dots `16n + f` to `16n + f + 15`, n from -1 on; of pair -1 the last f dots are seen. [calc] So
in the 2-cell mode the words `2n` and `2n + 1` of VSRAM belong to these dots, and not to `X >> 4`. [calc]

8.14. The value for column -1 in the 2-cell mode: in H40 word 38 AND word 39 of VSRAM (`$4C`, `$4E`), the same for A
and B; in H32 0, so there it cannot be scrolled. The horizontal mode does not matter. (Eke, SpritesMind p=11741)
**measured** on a Mega Drive 2 with the chip 315-5660 only. Plutiedev (hardware issues) says that it is "garbage in
earlier hardware and a copy of column 0" from model 2 VA4 on, whose VSRAM has 64 words. **belief** So consoles differ
here.

8.15. The horizontal scroll is read once in each line, before the picture. With DISP = 0 at that moment the value of the
line before stays. (Kabuto, disable display) **measured** VSRAM is read for each pair of cells as it is fetched, for
40 cells also in H32, and in every line, also with DISP = 0. (Nemesis, SpritesMind "VDP internals"; he does not say
how he knows) **belief**

The horizontal scroll is the first access of a line, 47 dots before its left edge (13.6, 13.7): dot 69 after the step
of V in H40, clock 606, and dot 53 in H32, clock 530. That is 86 or 75 clocks of the 68000, and the interrupt itself
takes about 44 of them (general knowledge: U table 8-14 cannot be read). A word for VRAM needs two places, and when
the routine of a line interrupt begins there is one at most until then. So what it writes to the table shows one line
later, as Sega says it of all that is loaded for a line (7.6). [calc]

8.16. Plane sizes that are not in 8.1 "will not work as expected". (Plutiedev, VDP registers) What they give: open
(18.12).

## 9. Window

9.1. The window takes the place of plane A in a part of the screen; there A is not shown at all. It does not scroll.
(O p.2, 59)

9.2. Register 17: `h = 16 * WHP` dots. RIGT = 0: window from the left edge to h. RIGT = 1: from h to the right edge.
WHP is 0-16 in H32, 0-20 in H40. (O p.56) Register 18: `v = 8 * WVP` lines. DOWN = 0: from the top to v. DOWN = 1:
from v to the bottom. WVP is 0-28 or 0-30. (O p.56)

9.3. So 0 in both registers is "no window". [calc]

9.4. With both registers set, the window is everything that at least one of the two covers. (O p.57, 58 [?]) That is how
the four drawings seem to be meant. They are not readable, and their captions alone do not say if "one of the two" or
"both"; but 9.7 says the same.

9.5. Table: entries as in 8.3, patterns and priority as for plane A. (O p.59) Rows are 32 words in H32 and 64 words in
H40, where columns 40-63 are not shown. Entry for screen cell (column, row): `base + 2 * (row * 32 or 64 + column)`.
(O p.60)

9.6. A fault of the chip: with the window at the left and plane A scrolled sideways, the 2 cells of plane A right of
the border are wrong. Not with vertical scrolling only, and not with the window at the right. (O p.59) What is shown
there: open (18.12).

9.7. The two dividing lines cut the screen into four parts; plane A is shown in one of them and the window in the other
three. (Plutiedev, FAQ) **belief** This is the "at least one of the two" of 9.4.

9.8. In its area the window stands for plane A also where its dots are transparent: B or the backdrop is seen there,
never A. (Plutiedev, FAQ; O p.59) **belief** For shadow its priority bit counts as that of A. (Kabuto calls both one
plane.)

9.9. Why 9.6 happens. The window has no access of its own in a line; it uses those of plane A (8.13). The pair of A that
reaches f dots over the border would have been fetched in the last place of the window. So the wrong part should be f =
`hscroll & 15` dots wide, at most 15. [calc]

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
height + row`. (O p.64) A swapped sprite: 10.12.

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
p.53, 54) In the drawing a sprite with other X comes before it in the list and stays visible. (S p.54) It needs such a
sprite before it: 10.19.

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

Swapped sprites: 10.12. The ends of X, Y and the pattern number: 10.13.

10.12. Bit 11 and bit 12 turn the whole sprite and not each cell; X and Y stay the upper left corner. (Plutiedev,
sprite table) **belief** The rows of cells of a sprite that is upside down: 1 0 with two of them, 2 1 0 with three, 3
2 1 0 with four. (Tiido, in Kabuto, phase 2; Kabuto did not try it) **belief** So in 10.11 take `8 * w - 1 - dx` and
`8 * h - 1 - dy`. [calc] Plutiedev has the size bits as in 10.1: bits 3-2 of the upper byte are the width, bits 1-0
the height.

10.13. X and Y have 9 bits and wrap after 511 (Plutiedev, sprite table); X = 512 is as 0, 513 is not (Orion_,
SpritesMind p=30887, saw it; which console he does not say). A sprite of 32 dots at X = 511 ends at 542, which is 30
and still left of the picture: so no sprite comes in at the other side. [calc] The chip keeps the place of a row of
dots as 14 bits (Kabuto, phase 2), a row has 4 bytes, so the pattern number goes on at 0 after 2047. [calc]

10.14. The chip has an own copy of the first two words of each sprite (Y, size, link). It changes only when something is
written to VRAM where the table lies by the present register 5; register 5 alone changes nothing. X and the pattern
always come from VRAM, from the table where it is now. (Kabuto, precise details of sprite rendering) **measured**
Castlevania Bloodlines and Dragon's Castle need this. (Plutiedev, sprites; Nemesis, SpritesMind "VDP internals") In
H40 A9 of the table is ignored, in H32 it counts. (Kabuto, sprites beyond 80) **measured**

10.15. First step, about two lines before: the chip follows the links through its own copy, from sprite 0, at most 80
steps (H32: 64), one a dot, and notes the first 20 (H32: 16) whose lines fit. Link 0 ends it. A list that goes in a
circle is simply walked on. (Kabuto, phase 1) **measured** in H40. The end after 64 and 80 also: Nemesis, his test 9
(SpritesMind, Mickey Mania thread).

10.16. Second step, during the line before: X and pattern of these sprites are read. (Kabuto, phase 2) **measured** In
H32 there are 16 such reads in a line (Mask of Destiny, p=17583) **measured**, in H40 20 (Kabuto, memory access
pattern) **measured**.

10.17. Third step, in the blanking right before the line: the dots of 40 cells (H32: 32) are fetched and put into a
buffer of one line. That is the limit of 320 (256) dots: it counts cells, so a sprite is cut between two cells. It
does not matter where X lies: cells beside the picture and those of a sprite with X = 0 count too. (Kabuto, phase 3
and memory access pattern **measured**; Nemesis, tests 2 and 3; TascoDLX, p=12328, saw sprites with X = 0 use up 160
dots) Which cells of a swapped sprite are left when it is cut is not said; S p.57 says "from its left end" (10.7).

10.18. In the buffer only a dot with code 0 is written over, so the first sprite of the list wins (10.10). A dot has 7
bits: code, palette, priority. The buffer is emptied as it is shown. (Kabuto, phases 3 and 4) **measured**

10.19. X = 0. The chip looks at the sprites in the order of the third step. If one has X = 0 and the one looked at
before it had another X, no dot of a sprite is written any more in this line; the cells are fetched and counted all
the same. "Before it" goes on from line to line. If the cells of a line are not all used up, the chip looks at empty
places that act as X = 0. So: (Kabuto, phase 3) **measured** in H40, he did not try H32
- a sprite with X = 0 behind one with another X hides itself and all that follow;
- one with X = 0 at the start of the list of a line hides nothing, but if in the line before all 40 cells were used and
  the last one belonged to a sprite with another X, it does. Two with X = 0 in a row do not hide on their own.

The same in other words: TmEE (SpritesMind p=30887), and tests 5 and 6 of Nemesis' program, which speak of too many
dots in the line before. By Kabuto exactly 320 dots are enough. Test 3: sprites with X = 0 count in the dots.

10.20. Links that lead out of the table (from 80, H32: from 64). Nemesis' test 9: the list ends there. Kabuto: from 80
on the chip takes what is left of the sprite before, with bits falling off, and jumps back to others "more or less
randomly" **measured**. Tiido, in Kabuto: in H32 the old copies 64-79 from H40 are still walked, with X and pattern of
0-15. They do not agree, and only the first can be used as a rule.

10.21. With DISP = 0 no sprites are looked for (first step) and no cells fetched (third step); the buffer is neither
shown nor emptied. (Kabuto, disable display) **measured** So after DISP goes on, the first line has no sprites:
Charles MacDonald (SpritesMind p=37032) says it of Power Instinct and Sonic 2. **belief** With DISP = 0 only for a part
of the blanking, each access `s` of 13.6 that falls into it is lost and the line has so many cells less, and a lost `S`
ends the sprites of the line. (Kabuto, disable display) **measured** Mickey Mania sends its colours that way in its 3D
level and needs what follows: 120 to 128 dots of sprites a line instead of 320, so that its sprites with X = 0 use up
all cells and hide the others (TascoDLX, SpritesMind p=8452, 8502, 12328, from trying, he does not say on which
machine). **belief** Not done here: 18.18.

10.22. The line before the first one is worked through like a line of the picture, but not shown, so that line 0 has its
sprites. In the blanking before it the cells of line 224 are fetched, only 36 of them. (Kabuto, topmost raster line)
**measured**

10.23. SOVR and C stay until the status is read. (SpritesMind p=11081, first post) **belief**, and so on the sister
chips (5.2). When SOVR and C are set, and whether too many dots set SOVR: open (18.7).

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
  area of shadow is only in the drawings, which are not readable; answered in 11.6.

11.5. The brightness is a curve for each of the three: normal from least to most, shadow the darker part, highlight
the brighter part. The curves are not readable in the scans. (S p.68 [?]) Values: 11.7.

11.6. Shadow and highlight, all cases. (Kabuto, S/H) **measured** The first two rules also Plutiedev (shadow/highlight).
"On top" is a sprite dot that is not code 0 and wins by 11.1.

| Sprite dot on top | A and B both with priority 0 | A or B with priority 1 |
|---|---|---|
| none | shadow | normal |
| palette 3, code 15: not shown, for what is under it | shadow (not darker still) | shadow |
| palette 3, code 14: not shown, for what is under it | normal | highlight |
| code 14 of palettes 0-2 | normal | normal |
| any other, priority 1 | normal | normal |
| any other, priority 0 | shadow | normal |

"Under it" is A, B or the backdrop. The priority bits of A (or the window) and B count also where their dots are
transparent, that of a transparent sprite dot does not. A sprite dot that hides behind a plane does nothing.

11.7. Fifteen steps of brightness on a scale of 255, about: 0, 29, 52, 70, 87, 101, 116, 130, 144, 158, 172, 187, 206,
228, 255. For a part c of 0-7, normal is step 2c, shadow step c, highlight step c + 7. (Plutiedev, VDP color ramp)
**measured** as voltages, "approximate". So shadow is half of the way and highlight half of the way to the top, not of
the brightness. The steps are not even: they lie closer together in the middle. The cause seems to be in the converter
on the chip, whose taps are evenly spaced on the photograph of the chip. The parts can differ from each other and
between versions of the chip.

11.8. With DISP = 0, and in the border, planes and sprites are switched off together with shadow and highlight, so the
backdrop there has its normal brightness. (Kabuto, "assumed technical background" of the debug register; he
concludes it from what he saw) [calc]

11.9. Register 0, bit 5: "1 to blank the leftmost column (8px wide)". (Plutiedev, VDP registers) **belief** With what
is not said. [sister] The Mark III shows the border colour there. (M p.15)

## 12. Interlace

12.1. Mode 1: both fields show the same dots. Mode 2: the fields show different lines, so twice as many lines. The
number of cells stays the same. (O p.69)

12.2. In mode 2 a cell is 8 x 16 dots and a pattern has 64 bytes: 16 rows of 4 bytes. (O p.54) Sprites are twice as
many lines high for the same size. (S2 p.57)

12.3. In mode 2 the vertical scroll has 11 bits (8.7) and Y of sprites 10 bits, screen from 256 (10.2). Counter: 6.7.
Status bit ODD: 5.1.

12.4. In mode 2 a field shows every second line: with ODD = 0 the even ones, with ODD = 1 the odd ones. (Plutiedev,
screen resolution) **belief** So in line L of a field the line of the picture is `2 * L + ODD`. [calc]

12.5. A cell of 8 x 16 dots is two patterns of 8 x 8 after each other. (Plutiedev, screen resolution) **belief** So it
lies at `64 * number`; of the number 10 bits count, because the place of a row has 14 bits (10.13). [calc]

12.6. What goes by lines stays with the lines of a field: line interrupts and raster effects. (Plutiedev, screen
resolution) **belief** So also the horizontal scroll and the lines of register 18. [calc]

12.7. The interlace bits, and V28 or V30, are taken over once a picture, when VB is set. (Nemesis, SpritesMind "VDP
internals"; he tried it by switching, on what he does not say) **belief** Kabuto (V28/V30 tricks) says that V28 / V30 is
looked at all the time: what counts are the lines in which it changes the border. **measured**

12.8. ODD changes in the first line of blanking, at the frame interrupt or one dot later. (the tables of p=17697)
**measured** It is 1 only with interlace. (p=11081) **belief** How many lines each field has is in none of these
documents.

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

13.6. The accesses of a line, 210 in H40 and 171 in H32, one every 2 dots, 4 bytes each for the picture and 1 byte (or
a word of CRAM or VSRAM) for the 68000. `~` is for the 68000, `r` refreshes the memory, H is the horizontal scroll, A
B a b planes, S s sprites. (Kabuto, memory access pattern) **measured**; Mask of Destiny counted the same kinds in H32
with a logic analyser (p=17583) **measured**

    H40: Hssss AsaaBsbb ((A~aaBSbb)*3 AraaBSbb)*5 ~~ s*23 ~ s*11
    H32: Hssss AsaaBsbb ((A~aaBSbb)*3 AraaBSbb)*4 ~~ s*13 ~ s*13 ~

That gives 18 and 16 for the 68000, as Sega has it. With DISP = 0 all but `r` are free: 205 and 167. (Kabuto, the same)
**measured** TmEE's 198 and 161 do not fit and come without a reason.

13.7. Where this lies in the line: in H40 the second `~` in the columns is at dot -3 of the picture, two others next
to each other on its right side are seen, that in the sprites and the first in the columns are not. (Kabuto, access
timing) **measured** So access i is at dot `-47 + 2 * i`: `~~` at 299 and 301, the step of V (304) right behind them.
[calc] H32: the same distance from the left edge is assumed, since the dots go the same way through the chip; `~~` are
then at 235 and 237, the step at 242. [calc] In vertical blanking the free places begin about 17 accesses before the
sync, 13 or so after the step of V to 224, and end at the same place of line `$1FF`. (Mask of Destiny, p=17583)
**measured** Those are the 4 cells of 10.22.

13.8. The way of a word. The 68000 waits only while 4 words are in the queue. Each entry has its own address and code.
A word of VRAM takes two places, one of CRAM or VSRAM one. (Mask of Destiny and Nemesis, "VDP internals",
"Understanding VDP") **belief** From the bus to the memory it takes 2 to 3 accesses, also with DISP = 0. (Mask of
Destiny, p=26253, "my own measurement", from memory) **measured** The control port does not wait for the queue.
(Nemesis) **belief**

13.9. Reads. As soon as a read command is complete, the chip fetches the first word in the next free places, but only
when the queue is empty; after each read of the data port it fetches the next one. The address goes on after each
fetch. The 68000 waits until the word is there. (Kabuto, the VDP ports **measured**; Mask of Destiny, p=26253;
Nemesis) If the 68000 writes a command before that, both are mixed. (Kabuto) **measured** It is the reason for 3.10.

13.10. Reading the data port after a write command stops the 68000 until a reset. (Mask of Destiny, p=26253; Nemesis)
**belief** `clr` on the data port reads first; Plutiedev warns of it (setting up the VDP).

13.11. The longest wait of 13.4 is 32 dots, over a refresh in the columns. [calc from 13.6] Between `~~` and the next
places it can be 52 dots in H40. [calc]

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

14.15. The registers. With each step the length goes down and the source up by one; at length 0 code bit 5 is cleared.
The source only counts in registers 21 and 22, so it goes round in its 128 KB. Without M1 a command does not change
bit 5, so nothing starts. (Nemesis, "VDP internals") **belief** The 128 KB and that length 0 means 65536 also
Plutiedev (hardware issues). Kabuto: a DMA to CRAM goes on over such an end, and does not stop there. **measured**

14.16. How long the 68000 stands still for n words, in its clocks, in blanking: to CRAM and VSRAM `2.4 n + 5.6`, to
VRAM the larger of that and `4.7 n - 6`. (Kabuto, DMA speed) **measured** His reasons: the chip fetches a word every
access, but leaves out two for each refresh, 10 in a line; the last words are still in the queue when it ends. [calc]
200 words in a line of H40 are 2.44 clocks for one, 205 places for two bytes 4.77. And with a start of about 6 clocks,
2 accesses on the way and two places, the 4 words at the end give the -6: it all fits 13.6 and 13.8.

14.17. The bit DMA is set with the command, not only when the data for the fill come. (Eke, "VDP internals", with a
question mark) **belief** A fill waits until the queue is empty. (Nemesis) **belief** Fill 1 and copy 2 places for
each byte. [calc from 14.8]

14.18. **What a fill writes.** The word that starts it is written like any other (3.2), and the address goes on. Then
for each byte of the length: the upper byte of the word goes to the address with bit 0 turned over, and the address
goes on. (Mask of Destiny, p=31853 and 31857; his own program does it, and with it passes Nemesis' tests of the chip)
It fits all that was seen on consoles: address `$E800`, length `$800`, step 1 writes up to `$F001` (Miquel, p=31850)
**measured**; step 2 from an even address gives FF FF 00 FF 00 FF (Matt Grum, p=38244); step 8 gives two bytes and
then one in eight (Graz, 2007). The word does not count in the length. [calc from Miquel's numbers] So Sega's text
(14.11) is wrong about the first word. Which half: Nemesis, Eke and Mask of Destiny say the upper one, as Sega's text;
Charles MacDonald "always the LSB".

14.19. Fill to CRAM or VSRAM: works, a word each step, but not with the word that starts it: with the one that lies in
the queue four words back (3.14). Who writes the value four times before is safe. (Nemesis, "VDP internals")
**belief**

14.20. Copy: the bytes go "in opposite order": the chip has bit 0 turned over inside. (Kabuto, address mapping)
**measured** So source and destination both have it turned over. (Eke, "VDP internals") **belief** It makes a
difference only if one of the two is odd, or for the last byte. [calc] Only VRAM. Without code bit 4 the chip hangs.
(Nemesis) **belief**

14.21. A word that the 68000 writes during a fill is written like any other, and the fill goes on with its upper byte.
(Mask of Destiny, p=31853) **belief**

## 15. The Z80 and this chip

15.1. The Z80 gets one interrupt: the frame interrupt, every 16 ms. The manual gives it a length of "64 ms", longer
than its period; it must be 64 microseconds, one line. (O p.90; [calc]) The line interrupt does not reach it. (O p.90)

15.2. The memory map of the Z80 shows no VDP, only the PSG at `$7F11`; from `$7F12` on access is forbidden. (O p.8, 90)

15.3. Its window `$8000`-`$FFFF` can show any 32 KB of the 68000's memory. (O p.89) With bank `$180` that is
`$C00000`-`$C07FFF`, so the ports would be at `$8000`-`$8008`, a byte at a time. [calc] If it works: open (18.14).

15.4. If the Z80 wants the bus of the 68000 during a DMA from its memory, or while the 68000 waits for the picture
chip, it waits until that is over. (Kabuto, the bus system) **measured** If both begin together, the DMA can bring
garbage. (Plutiedev, hardware issues) A simple version leaves that out.

## 16. Power on and reset

16.1. The registers are 0 after power on. (A4 part II [?], damaged line) So the chip starts in mode 4, and registers
11-23 take nothing before bit 2 of register 1 is set (4.2). [calc]

16.2. A reset of the 68000 does not reset the VDP. A DMA that runs goes on, and what the program writes to the VDP
meanwhile has no effect. (B12)

16.3. After power on the memories hold garbage. (Plutiedev, setting up the VDP)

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
| G p.24 / M p.18 | the first line interrupt comes after line N - 1 / after line N | after line N - 1 (7.4, 7.12) |
| G p.24 / M p.17 | a larger horizontal scroll moves right / left | right (8.6) |
| O p.28, 32, 33 | byte access to the data port is fine | not to be used (B13) |
| O p.12 / p.33 | VSRAM has 10 / 11 bits | 11, of which 10 count without interlace mode 2 |
| O p.40, 41 | the bytes of a fill begin with the low half | the word as always, then the upper byte (14.18) |
| O p.14, S p.8 | 312 lines for PAL | 313 (6.14) |
| O p.45 | fill has one place less in a line than words | the same (14.17) |

## 18. Open

Sorted by how much games depend on it, as far as we can tell. "Expected" is general knowledge without a document: each
one **needs a source** before it counts. What would answer them are measurements on a real machine that the community
wrote down. Take only descriptions and measurements from the places named: pages and forum threads there also show code
of emulators, and that must not be read for this core.

**18.1. What exactly does a fill write?** Answered: 14.18, 14.19. Still open: upper or lower byte (three against one,
14.18); how CRAM and VSRAM are filled, which only Nemesis describes. Source: a program on a console that reads VRAM
back.

**18.2. When are F and VB set and cleared?** Answered: 5.4 to 5.6, 7.11, 7.14. VB with DISP = 0 rests on one sentence
of Eke.

**18.3. The place of all events in the line and in the frame.** Answered: 6.11 to 6.14. Still open: a dot or two, on
which the writers do not agree (6.12), and all of H32 by a second hand.

**18.4. The control port between the two words.** Answered: 2.9 to 2.12. Still open: unknown codes; registers above
23; whether the address after a register write (2.9) is really the one that is calculated there. (The core lets words
written after that go nowhere.)

**18.5. The rules of the sprite with X = 0.** Answered: 10.19. Still open: whether H32 is the same (Kabuto only tried
H40; expected: yes, with 32 cells).

**18.6. Swapped sprites, size bits, shadow.** Answered: 10.12, 11.6, 11.7. Still open: which cells of a swapped sprite
are left when the limit of dots cuts it (expected: the left ones on the screen, 10.7).

**18.7. How sprites are found and counted.** Mostly answered: 10.13 to 10.20, 10.23. Still open: does running out of
dots set SOVR (the manual only names the 17th and 21st sprite, 5.1)? When in the line are SOVR and C set? Does C come
for dots that meet outside the screen? ([sister] They differ: T 2.3.2 yes, G p.16 only in the picture. By 10.17 and
10.18 the buffer in which they meet only has the dots of the picture [calc].) And for sprites that 10.19 hides?

**18.8. When is each value read in a line?** Partly answered: horizontal scroll 8.15, VSRAM 8.13 to 8.15, sprites
10.15 to 10.17, interlace and V28 / V30 12.7. Colours are looked up as the dots go out, after everything else, and a
write in the picture shows as a wrong dot; H32 / H40 is switched at once in the middle of a line, with broken
pictures. (Kabuto, access timing, picture size, timing tricks) **measured** Still open: base addresses, DISP, S/TE,
window and backdrop. (Expected: at once, seen from the next cell that is fetched.)

**18.9. DMA at its edges.** Answered: 14.15, 14.16. Still open: destinations from `$80` in CRAM (the core goes round);
sources that are neither cartridge nor RAM; whether registers 21 and 22 are read again by a DMA for which only the
length was written (14.15 says so, a belief). (At the end of a DMA from memory the core lets the last four words wait
at least until the last one is fetched: so they are in the queue together when the 68000 goes on.)

**18.10. The line counter in all lines.** Answered: 7.12. Still open: how long an interrupt that waits needs from its
switch to the 68000 (7.15), and what happens if it is switched on and off again before the 68000 has looked.

**18.11. Where the places for access lie in a line.** Answered: 13.6 to 13.9. Still open: the place of the row in H32
(13.7 assumes that of H40); how long the way into the memory is to an access (13.8). A read of the status takes as
long as any other.

**18.12. Forbidden and rare settings.** Answered: HSCR LSCR = 0 1 (8.11), the window with both registers set (9.7), A9
in H40 (10.14). RS1 (register 12 bit 0) alone chooses 32 or 40 cells, RS0 (bit 7) only the clock of the dots. (Kabuto,
timing tricks) **measured** Still open: size bits 1 0; planes of more than 8 KB; window wider than the screen
(expected: all of the screen); what stands in the wrong cells of 9.6, by 9.9 at most 15 dots; A11 of the window in H40
(expected: ignored, like A9 of the sprites); LSM 1 0. V30 on NTSC is in section 6. Source: SpritesMind, Sonic Retro.

**18.13. Smaller things of the memories.** Answered: 3.12 to 3.15, 2.13. Still open: bytes written to the data port
(expected: doubled, 1.6: no page tried it); a read of VRAM with an odd address (3.15 against 3.4).

**18.14. The Z80's way to the ports.** Answered in `machine.md` (3.16 to 3.19), and here 15.4, 1.7. Still open:
whether a Z80 can really use the data and control port, a byte at a time.

**18.15. Interlace mode 2 in detail.** Few games (two-player modes). Partly answered: fields 12.4, cells 12.5, lines
12.6. Still open: whether the top bit of the pattern number has no effect, as 12.5 calculates; the lines of the two
fields (expected: 262 and 263); is ODD 0 without interlace; the first field after switching. How the bits of the 9 bit
line counter lie on the V counter: with interlace bit 0 is V8 and bits 7-1 are V7-V1; with mode 2 bit 0 is V7 and bits
7-1 are V6-V0. (Nemesis, SpritesMind p=35660) **measured** Source: Sonic Retro, SpritesMind.

**18.16. Bits of registers 0 and 1 that must be 0 or 1.** Answered: M3 (6.16), register 0 bit 5 (11.9), register 1 bit
7: 128 KB of VRAM, of which only half is there, so that words are stored by halves (Kabuto, 128 KB mode abuse,
**measured**; only Overdrive 2 uses it). Still open: register 0 bit 2 = 0 (expected: one bit for each colour part).
Source: a better scan of the page after S p.87; SMS Power.

**18.17. The forbidden ports.** Answered as far as it is needed: 1.7, 1.8, 16.3. Still open: `$C0000A` - `$C0000F`.

**18.18. What is known and not done.** The display off for a part of the blanking (10.21): the core looks at DISP when
the line is drawn, so no cells are lost. In the 3D level of Mickey Mania sprites would show that the console hides;
other games that send colours in the blanking with the display off may show more sprites than the console in full
lines. It could be done by counting the accesses `s` between two writes to register 1. Colours and registers that
change in the middle of a line (18.8) count from the next line on. The border opened with V28 and V30 (Kabuto,
V28/V30 tricks), 128 KB of VRAM (18.16) and the test registers are for demonstrations only.

## 19. How the numbers were checked

Bits and codes: the line spacing of the text of O keeps the columns of its tables, so empty cells can be counted. The
result was compared with S and S2 where they are readable, and with the worked examples of the manuals.

Calculated again with small scripts: base addresses, table ends, sprite limits, DMA sums, times, the long commands of
2.4, the word examples of 3.3, the list of 10.5, the eight cases of 11.1 and the sums in 18.3. The rule of 7.4 was run
as a program: it gives the example of G p.24-25 (events after lines 10, 22, 23, 24, 25, 118, 119); without the line
before the picture it gives the one of M p.18. That shows that the facts fit each other. It does not show that the
chip does it: nothing in here was tried on a real machine by us. What others tried is marked **measured**.

A second reader went through O, S, S2, the addenda and the cited pages of G, M, T and U again and compared each fact.

Not sure, and marked [?]: the drawing in 6.8, 7.6, 7.9, 8.8, 9.4 (but see 9.7), the places of the size bits in 10.1 (but
see 10.12), 11.5 (but see 11.7), the last part of 14.7, 16.1.
