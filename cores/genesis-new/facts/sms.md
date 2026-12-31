# Facts: Master System (Mark III) and Game Gear as whole machines

For whoever writes the simple version in C. In our own words, MIT licence like the rest of this folder. The processor is
not described here, the inside of the sound chip in part 10 of `machine.md`; here is what is around them.

## 0. Sources and marks

| Short | Document |
|---|---|
| MK | Sega, Mark III manual, Rev. 1, 44 pages. Title page "Software Reference Manual", foot of the page "Hardware Reference Manual". We have two scans (`mk3-hw`, `mk3-sw`): **the same manual twice**, so they check each other's digits, not the facts |
| GG | Sega, Game Gear Hardware Reference Manual, Rev. 1, 42 pages |
| TMS | Texas Instruments, TMS9918A/9928A/9929A data manual, 1982 |
| GO | Sega, Genesis Technical Overview 1.00 |
| GS | Sega, Genesis Software Manual (two scans). "Add. 3, 4": addenda behind it, only in the first scan |
| CV | Charles MacDonald, "Sega Master System VDP documentation", 2002-11-12, at SMS Power (report `web-sms.txt`, 2) |
| CT | Charles MacDonald, "SMS/GG hardware notes", 2002-11-12 (`web-sms.txt`, 3, and `web-sms2.txt`) |
| JS | Jason Starr, technical notes at SMS Power, 2001; he calls them unverified himself (`web-sms2.txt`, 7) |
| SP | SMS Power, wiki pages "Port3E", "BIOSes", "InterruptVectors", "SN76489" (`web-sms.txt`, `web-sms2.txt`, `web-psg.txt`) |
| KA | Kabuto, "Mega Drive hardware notes" 1.5: measured on a Genesis, in its mode 4 too |
| EK | Eke, SpritesMind p=11687, 2010: his test program on a Genesis (`web-vdp-status.txt`) |
| NE | Nemesis, SpritesMind p=35660, 2019: counters of the Genesis, "confirmed through hardware testing" (`web-video-timing.txt`) |
| PR | Sik, Plutiedev, "VDP color ramp": voltages measured on consoles |

The files whose names begin with `web-` are reports: somebody read the page and wrote down what it says. Boards of
cartridges, files and save files are in `cartridges.md` now.

"GG 24" is page 24, "TMS 2.3.1" a section. No source of an emulator was read. A file `sn76489.txt` lay beside these
documents; it is the user manual of a software synthesizer that imitates the sound chip. Its first pages were opened
before that was clear. Nothing here is taken from it.

Marks: **[b]** behaviour, what the machine does. **[r]** rule for programmers: the manual says "always" or "never" and
does not say what happens otherwise. **[c]** calculated by us from facts beside it. **[?]** not sure, see 16 and 17.
For facts that do not come from a maker's manual: **[m]** measured or seen on a console, and the source says so.
**[w]** somebody who works with the hardware writes it, how he knows is not said: a belief, mostly a good one. Nothing
in this sheet was read from a photograph of a chip. No mark in a table: behaviour. "Fact 6.14" is number 14 of section
6 (the facts count on through its parts), "part 10.2" is a heading. Bits: 7 is the highest, also where TMS counts the
other way round. Numbers with `$` are hexadecimal. "Dot" is one pixel, "row" is 8 lines of characters, lines of the
picture count from 0.

## 1. The machines side by side

| | Master System, Mark III | Game Gear | Source |
|---|---|---|---|
| Processor | Z80A, 3.579545 MHz (MK writes 3.58) | Z80, 3.579545 MHz | MK 4, GG 3 |
| Work memory | 8 KB at $C000, seen again at $E000 | the same | MK 19, GG 3 |
| Memory of the picture chip | 16 KB, only through ports | the same | MK 6, GG 14 |
| Colours | 32 entries of 6 bits, 64 colours | 32 entries of 12 bits, 4096 colours | MK 6, GG 20, 30 |
| Picture | 256 x 192 | the same picture inside, 160 x 144 of it on the screen | MK 6, GG 15 |
| Sound | four channels, nothing about left and right | four channels, each left and right on or off | MK 27, GG 6 |
| Start ROM | 8 KB, looks for a card or cartridge | the manual names none | MK 19-20 |
| Button outside the pads | PAUSE gives an NMI, RESET is a bit in a port | START is a bit in a port | MK 4, GG 4 |
| Pictures per second | 60 or 50 | 60 | TMS 3.6.2, GG 15 |

## 2. Memory and cartridges

### 2.1 Map

| Processor sees | What | Source |
|---|---|---|
| $0000-$03FF | always the first 1 KB of the ROM | MK 40, GG 9 |
| $0400-$3FFF | ROM bank from register $FFFD | MK 39, GG 9 |
| $4000-$7FFF | ROM bank from register $FFFE | MK 39, GG 9 |
| $8000-$BFFF | ROM bank from register $FFFF, or memory of the cartridge | MK 39, GG 8-9 |
| $C000-$DFFF | work memory, 8 KB | MK 19 |
| $E000-$FFFF | the same 8 KB again; a write to $FFFC-$FFFF also sets a bank register | MK 19, 21 |

1. [b] A bank is 16 KB. Bank n starts at n x $4000 in the ROM (GG 8).
2. [b] The bank registers sit in the cartridge and cannot be read. The write also reaches the work memory, so a read
   of $FFFC-$FFFF gives back the byte last written there, from the work memory (MK 21). In C: do the RAM write, then
   the register; reads need nothing special.
3. [c] The same bytes can be read, and changed without moving a bank, at $DFFC-$DFFF. GG 3 warns off $DFF0-$DFFF for
   this reason. That a write to $DFFC-$DFFF leaves the banks alone is not said in so many words [?].
4. [r] Programs shall use $C000-$DFFF and not the copy at $E000 (MK 19, GG 3). The copy is there.
5. [r] Stack: from $DFF8 down (MK 19), from $DFF0 down (GG 3, 9). MK 19 keeps the 8 highest bytes free for registers of
   the cartridge; only four are described.

### 2.2 The registers

`$FFFC`, control of the cartridge:

| Bit | What | Source |
|---|---|---|
| 1-0 | shift of the bank numbers: 0, 1, 2, 3 add 0, 8, 16, 24 | GG 8; the drawing on MK 40 gives the same |
| 2 | number of the bank of cartridge memory, 0 or 1. [c] A bank is 16 KB, as large as the window | MK 39; GG 8 shows this bit only as 0 |
| 3 | 0: ROM at $8000-$BFFF. 1: cartridge memory there | MK 39, GG 8 |
| 4 | GG: 1 takes the work memory at $C000 out of reach, always write 0. MK: "RAM write protect?", with the question mark | GG 8, MK 39 [?] |
| 6-5 | 0 | MK 39, GG 8 |
| 7 | write protection of the memory boards of developers, 1 = read only; 0 in real cartridges | MK 39, GG 8 |

`$FFFD`, `$FFFE`, `$FFFF`: bits 4-0 are the bank of $0000, $4000 and $8000; bits 7-5 are written as 0 (MK 39, GG 9).

6. [b] Real bank = (number + 8 x shift) mod 32: past 31 it starts again at 0 (GG 8; MK 40 shows number $18 with shift
   1 at the start of the ROM). Largest ROM of this scheme: 32 banks, 512 KB = 4 Mbit [c].
7. [b] A new shift counts for a bank only when that bank's register is written the next time (GG 8). So keep the
   calculated bank, not the shift. This is said of bits 1-0 only: [c] bits 3 and 2 act at once, and $FFFF keeps its
   ROM bank while cartridge memory lies over it.
8. [b] In a cartridge of 128 KB only $FFFF exists; $0000-$7FFF is fixed to banks 0 and 1 (GG 8, MK 21). GG uses 3 bits
   of it. MK 21 lists banks 2 to 7 as the choice; GG 8 also shows bank 0 as allowed. A cartridge of 128 KB with a
   battery memory has all four registers (GG 8), and a file does not show which of the two it is. [c] So use one scheme
   with four registers for all sizes: a game for the small one has no reason to write to $FFFC-$FFFE.
9. [b] A cartridge or card of 32 KB is simply at $0000-$7FFF (MK 21). [c] With the start values of fact 10 it is so, and
   one of 48 KB (part 14 has a size code for it) then fills $0000-$BFFF. Writes to $0000-$7FFF, and to ROM at $8000, do
   nothing in this scheme.
10. Values after switching on: the start ROM of the Master System writes $FFFC-$FFFF = 0, 0, 1, 2 (MK 39). On the Game
    Gear nothing is set, the program has to do it, and does so from the first 1 KB (GG 9). [c] Starting with 0, 0, 1,
    2 serves both.
11. [b] Before that set-up the work memory of a Game Gear cannot always be used (GG 9); [c] bit 4 may be 1 by chance.
12. [r] Battery memory: do not use its first and last byte, they can change when switching on (GG 9). Nothing in the
    manual says how a cartridge shows that it has a battery.

### 2.3 Slots and start of the Master System

`$3E`, write only, 0 = on, 1 = off (MK 19, 31):

| Bit | 7 | 6 | 5 | 4 | 3 | 2 | 1-0 |
|---|---|---|---|---|---|---|---|
| | slot at the back | cartridge | card | work memory | start ROM | control pads | nothing |

13. Values in the drawings of MK 44: $E0 at power on, $C8 with a card, $A8 with a cartridge. [c] They fit the table
    bit by bit.
14. [b] Start: ROM set up the machine, copies a small program to $C700, switches all ROMs off and tries the card, the
    cartridge, then the back slot. The first one with a good header is switched on and started at $0000. None: a
    message on the screen (MK 20, 22). The game cannot see the start ROM afterwards (MK 20).
15. [b] The start ROM leaves the number of the slot at $C000 (GO 72 says it by naming what the Genesis does not do).
    In which form: fact 21.
16. [b] The start ROM turns the four sound channels off with $9F $BF $DF $FF (MK 29), writes $A5 to port $3F (MK 26),
    chooses interrupt mode 1 (MK 5), and sets the registers of the picture chip: R0-R10 = $36 $A0 $FF $FF $FF $FF $FB
    $00 $00 $00 $FF (MK 18).

17. [w] `$3E` on the later machines: bits 7 and 5 do nothing on a Master System 2, bits 7, 6 and 5 nothing on a Game
    Gear. With start ROM and cartridge both on, a Master System 2 gives the AND of the two (CT, SP).
18. [w] `$3E` bit 3 on a Game Gear: CT says that a start ROM of 1 KB lies at $0000-$03FF while the bit is 0, SP says
    the opposite. The value $A8 that such a machine leaves (fact 22) has the bit 1, so CT is right [c]. Not all have
    this ROM.
19. [w] `$3E` bit 2 on a Master System 2: 1 makes $C0-$FF read $FF. On the first one the reads give the last byte of the
    instruction (CT). On a Game Gear: $FF (CT), no effect (SP) [?]; nothing is taken as the safer one for a game that
    writes there without thinking.

### 2.4 State after the start ROM, for a machine that has none

20. [w] Some games rely on what the start ROM leaves in memory and in the registers of the Z80 (CT). The converter that
    plays Master System games on a Genesis sets SP and $C000 for some games; with which values is not said (SP).
21. [w] The start ROM keeps the last value of port $3E at $C000, and games read it there before they write to the port
    (CT, SP). This settles the form left open in fact 15.
22. [w] This value is $AB on a Master System with the snail maze and on a Master System 2 with Alex Kidd, $A8 on a Game
    Gear made by Majesco (CT). [c] $AB: only cartridge, work memory and pads are on. It is not the $A8 of fact 13; the
    difference is in the bits 1-0, which mean nothing.
23. The stack pointer that the start ROM leaves was in none of the documents. In C: $DFF0, where GG lets the stack begin
    (fact 5).

## 3. Ports

| Port | Read | Write | Machine | Source |
|---|---|---|---|---|
| $00-$06 | part 12.2 | part 12.2 | Game Gear | GG 4-6 |
| $30, $31 | loader for developers | the same | Game Gear, only development boards | GG 6-7 |
| $3E | - | slots, part 2.3 | Master System | MK 19 |
| $3F | - | direction and level of pad pins, part 10.2 | Master System | MK 24, 31 |
| $7E | line counter | - | both | MK 23, GG 10 |
| $7F | dot counter | sound chip | both | MK 23, GG 10 |
| $BE | data of the picture chip | the same | both | MK 12, GG 17 |
| $BF | status of the picture chip | commands | both | MK 12, GG 16 |
| $DC, $DD | pads | - | both | MK 23, GG 7 |

1. The manuals name only these addresses. GG 10 forbids "image" addresses [r], so there are copies: facts 3 to 5.
2. Only the lower 8 address lines count: all examples use `OUT (n),A` and `OTIR`, which put different values on the
   upper ones [c] (for instance MK 29, 33).

3. [w] Only the address bits 7, 6 and 0 are decoded (CV, CT):

| Port | Read, even | Read, odd | Write, even | Write, odd |
|---|---|---|---|---|
| $00-$3F | nothing | nothing | $3E | $3F |
| $40-$7F | line counter | dot counter | sound chip | sound chip |
| $80-$BF | data | status | data | commands |
| $C0-$FF | $DC | $DD | nothing | nothing |

   Games are known to use the copies $BD, $C0 and $C1 (CT).
4. [w] "Nothing" reads $FF on a Master System 2 and a Game Gear; on the first Master System it is the last byte of the
   instruction that reads (CT).
5. [w] A Game Gear differs: $00-$06 are its own (part 12.2), reads of $07-$3F give $FF, and of $C0-$FF only $C0, $C1,
   $DC and $DD answer, the others give $FF (CT).
6. [w] The FM unit (YM2413) of Japanese machines: $F0 register, $F1 value, $F2 bit 0 shows that it is there; to read it,
   bit 2 of $3E is set to 1 first (CT, SP). [c] A machine without it gives $FF there (facts 3, 4 and 2.19), whatever was
   written; that is how a game finds out.

## 4. Picture chip: getting at it

1. [b] A command is two bytes to $BF. A flip-flop knows which one is next (MK 12, GG 17):

| Bits 7-6 of the second byte | Meaning | First byte | Rest of the second byte |
|---|---|---|---|
| 00 | read video memory from here | address bits 7-0 | address bits 13-8 |
| 01 | write video memory from here | address bits 7-0 | address bits 13-8 |
| 10 | set a register | the value | bits 3-0 the register; bits 5-4 written as 0 (MK 30: do not matter) |
| 11 | write colours from here | address in the colour memory: 0-31, Game Gear 0-63 (part 4.1) | written as 0 |

2. [b] The flip-flop goes back to "first byte" after power-on, after reading the status, after a second byte, and
   after any read or write of $BE (GG 17). An interrupt routine that reads the status between two bytes therefore
   breaks the command (MK 12, GG 17).
3. [b] After each read or write of $BE the address goes up by 1 (MK 13, GG 18, TMS 2.1.3, 2.1.5). It has 14 bits (TMS
   2.1.3), so [c] $3FFF is followed by 0; in the colour memory 31 (63) is followed by 0 (CV agrees). On the TMS9918A
   writing a register spoils the address (TMS 2.1.2, note); fact 14.
4. [b] Reading is one step ahead: setting a read address makes the chip fetch a byte at once; reading $BE gives the
   byte fetched before and starts the next fetch (TMS 2.1.5). TMS says this of its own chip; the waits that GG 18 asks
   for before the first read fit it. In C: command 00 does `next = vram[a++]`; a read gives `next`, then the same again.
5. [b] After a write address, a read of $BE also moves the address on. Sega's own example sets the write address $3800
   and then writes $01 and reads in turn; that fills every second byte (GG 19). So the kind of access chosen in the
   command does not block the other one. GG 19 forbids other mixtures and this one for colours [r]; MK 13 says that the
   address only counts by itself if all accesses are of one kind, against Sega's own example.
6. [r] Registers 11 to 15 do not exist, do not touch them (GG 17). In C: ignore such a write.
7. [r] Time between two accesses of $BE, in processor cycles: at least 29 while a picture line is shown, 16 in the
   vertical blanking (MK 12); at least 28, and no wait at all with the display off or for 4.3 ms after the end of the
   picture (GG 18). TMS 2.1.5: 2 microseconds plus up to 6 for the next free slot; [c] 8 microseconds are 28.6 cycles,
   so the three agree while a line is shown, and 2 microseconds are 7.2 cycles, less than one `OUT` (11, GG 19). The
   colours have the same waits (MK 12, GG 20). For registers MK 12 asks for them too; GG 16 needs none, nor for the
   status. What happens to an access that comes too early is Open 13.
8. [b] Colours can be written at any time, but a write outside the vertical blanking shows as a flicker on the screen,
   also in the border and also with the display off (GG 20-21).

12. [w] The first byte of a command changes the address at once: its lower 8 bits. The second one sets bits 13-8 and the
    kind of access (CV). (The facts 9 to 11 are in part 4.1.)
13. [w] The byte that waits to be read (fact 4): each write to $BE puts the written byte there too, whatever the kind of
    access; each read refills it from the **video** memory, also after command 11. Only command 00 fetches one by itself
    (CV).
14. [w] Command 10 sets the address like the others do ([c] its lower 8 bits are the value), and a write to $BE after it
    goes to the video memory (CV). [c] After command 00 a write goes to the address behind the given one, because the
    fetch has moved it.
15. [m] First Master System: a write to the colour memory while a line is shown can get lost. Not seen on a Game Gear or
    Genesis (CV). For the video memory see Open 13.

### 4.1 Colour memory

9. [b] Master System: one byte an entry, `00BBGGRR` (MK 10, 13). Address 0-15 the first palette, 16-31 the second (MK
   14).
10. [b] Game Gear: two bytes an entry, 64 addresses. Even address: green in bits 7-4, red in bits 3-0. Odd address:
    blue in bits 3-0 (GG 20, 30). The even byte is only kept; both are stored together when the odd byte is written,
    and an odd byte alone stores the even byte that was kept last (GG 20). CV says the same, with an example: $FF to an
    even address, then $0F to $21, gives $0FFF in entry 16.
11. The colour memory cannot be read (MK 10, GG 20). What comes instead: fact 13.

## 5. Picture chip: registers

Mode 4 needs R0 bit 2 = 1, R0 bit 1 = 1, R1 bits 4, 3, 2 = 0. The names M1 (R1 bit 4), M2 (R1 bit 3) and M3 (R0 bit 1)
are on MK 30 and the same as in TMS 2.2.1-2.2.2. R0 bit 2 is the bit that the TMS9918A has not; that it alone chooses
mode 4 is said by CV too (fact 7).

| Register | Bit | What | Source |
|---|---|---|---|
| R0 | 7 | 1: the 8 columns at the right do not scroll up and down (GG: MVS) | MK 7, 15, GG 21 |
| | 6 | 1: the 2 rows at the top do not scroll sideways. GG 21 shows it as fixed 0 | MK 7, 15 |
| | 5 | 1: the left 8 dots show the border colour. GG 21 shows it as fixed 0, but the example on GG 26 sets it | MK 9, 15 |
| | 4 | IE1: line interrupt on | MK 15, GG 21 |
| | 3 | 1: all sprites 8 dots further left | MK 8, 15, GG 21 |
| | 2 | always 1 [r] | MK 15, GG 21 |
| | 1 | always 1 [r] (M3) | MK 15, 30, GG 21 |
| | 0 | external sync, always 0 [r] | MK 15 |
| R1 | 7 | always 1 [r]; in the TMS9918A it says that 16 KB are fitted | MK 15, TMS 2.2.2 |
| | 6 | 1: display on. 0: the whole screen shows the border colour | MK 15, GG 21 |
| | 5 | IE: interrupt at the end of the picture | MK 15, GG 21 |
| | 4, 3, 2 | always 0 [r] (M1, M2, -) | MK 15, 30 |
| | 1 | sprites 0: 8 x 8, 1: 8 x 16 | MK 15, GG 21 |
| | 0 | sprites twice as large: fact 8.16. "Mag" on MK 30, "always 0" on MK 15 and GG 21 [r] | CV |
| R2 | 3-1 | address bits 13-11 of the name table. Bits 7-4 and 0 are 1 [r] | MK 16, 30, GG 22 |
| R3, R4 | | $FF [r] | MK 16, GG 22 |
| R5 | 6-1 | address bits 13-8 of the sprite table. Bits 7 and 0 are 1 [r] | MK 16, GG 22 |
| R6 | 2 | address bit 13 of the sprite patterns. The others are 1 [r] | MK 17, 30, GG 23 |
| R7 | 3-0 | border colour, an entry of the second palette. MK writes bits 7-4 as 1, GG as 0 | MK 17, GG 23 |
| R8 | | scroll sideways | MK 17, GG 24 |
| R9 | | scroll up | MK 17, GG 24 |
| R10 | | line interrupt | MK 18, GG 24 |

1. In C: name table = (R2 & $0E) << 10, sprite table = (R5 & $7E) << 7, sprite patterns = (R6 & 4) << 11. [c] These
   give each address in the lists of MK 16-17 and GG 22-23: $FF gives $3800, $3F00 and $2000; $FB in R6 gives 0.
2. Usual values: R2 $FF, R5 $FF, R6 $FB (MK 16-17) or $FF (GG 26).
3. After power on, without a start ROM (GG 21-24): R0 and R1 are 0 ([c] so the display is off and mode 4 is not
   chosen), R7, R8, R9 are 0, R2 to R6 are left to chance, R10 "is set to 1". [?] $01 or all bits 1; $FF would fit MK
   18, where the start ROM writes $FF.
4. [r] Sometimes the picture chip of the Game Gear is still in reset when the processor starts. Sega's cure: wait
   until the line counter reads $B0 (GG 3). So the line counter must really reach $B0.
5. [b] The display can be switched on and off at any time (GG 21). [c] Counters and interrupts go on while it is off.
   Hints: GG 21 names only the picture and the waits, and the start ROM has IE on with the display off (fact 2.16).

6. [w] 224 and 240 lines (CV): the table of names is 32 x 32, bits 3-2 of R2 choose it: $0700, $1700, $2700, $3700. In
   C: (R2 & $0C) << 10 | $700.
7. [w] Later chips only (Master System 2, Game Gear). With R0 bit 2 and bit 1 both 1: R1 bit 4 alone gives 224 lines, R1
   bit 3 alone 240, both or none 192 (CV). With R0 bit 1 = 0 the height is always 192; R1 bit 4 then gives an "invalid
   text mode" (CV). [c] Beware of names: CV calls R0 bit 1 M2 and R1 bit 3 M3, TMS and MK the other way round. 240 lines
   work only with 50 pictures a second; with 60 the picture has no border and rolls (CV). Games by Codemasters use 224
   (JS).
8. [w] The first chip takes some bits as masks of an address where later ones take no notice (CV): R2 bit 0 (fact
   7.14); R5 bit 0 = 0: x and character of the sprites come from the lower 128 bytes of the table; R6 bits 1-0 = 0
   clear bits of the number of a sprite's character ("8 and 6" in our report; [c] by the wiring of the TMS9918A they
   would be 7 and 6); R3 and R4 bits 2-0 shall be 1 as well.
9. [w] In a Game Gear R0 bits 5 and 0 do nothing, and bit 6 nothing as long as it is not playing a Master System game
   (CV). [c] Its screen shows neither dots 0-7 nor lines 0-15, so it cannot be seen.

## 6. Time, counters, interrupts, status

### 6.1 Clocks

1. [b] Crystal 10.738635 MHz; a dot is 2 of its cycles, a processor cycle is 3 (TMS 3.6). [c] 3 dots are 2 processor
   cycles.
2. [b] A line is 342 dots = 171 steps of the dot counter = 228 processor cycles (GG 33).

| Part of a line, dots | Mode 4, Graphics, Multicolor | Text |
|---|---|---|
| picture | 256 | 240 |
| right border | 15 | 25 |
| right blanking, sync, blanking, colour burst, blanking | 8, 26, 2, 14, 8 | 8, 26, 2, 14, 8 |
| left border | 13 | 19 |

(TMS 3.6.2, table 3-3. [c] Both sums are 342. It is the table of the TMS9918A; that mode 4 has the same borders is an
assumption. MK 18 fits it: about 10 microseconds without a picture between two lines; the 58 dots here are 10.8.)

| Lines | 60 Hz | 50 Hz |
|---|---|---|
| all | 262 (TMS 3.6.2) | 313 (TMS 3.6.2); GO 15 has 312 for the Genesis [?] |
| picture | 192 | 192 |
| lower border, blanking, sync, blanking, upper border | 24, 3, 3, 13, 27 (TMS, table 3-3; GG 15 has 24, 19, 27) | not in our documents |

3. [c] 60 Hz: 262 x 228 = 59736 processor cycles a picture, 59.92 pictures a second. After the picture 70 lines, 4.46
   ms; the manuals say 4.3 ms (GG 18, TMS 2.1.5).
4. PAL processor clock: 3.546893 MHz (SP) [w]. [c] With 313 lines: 71364 cycles, 49.70 pictures a second.

### 6.2 Counters

5. [b] Both counters are 9 bits wide. $7F gives the upper 8 bits of the dot counter, $7E the lower 8 bits of the line
   counter (GG 33).
6. [b] Dot counter: one step is 2 dots. It runs from $00 to $93, jumps to $E9, runs to $FF, and goes on at $00 (GG
   33). [c] 148 + 23 = 171 steps, as it should be.
7. [b] On the drawing of GG 33 the screen of the Game Gear is from $20 to $6F. [c] That is 80 steps = 160 dots, right.
   The screen starts at dot 48 of the picture, so dot 0 of the picture would be at $08 [?]. GO 36 has $00-$7F for the
   picture of a Genesis with 32 columns, and CV for the Master System: fact 23. Taken: $00.
8. [b] The line counter steps when the dot counter becomes $F4 (GG 33). So a "line" of the counter begins in the
   blanking before its picture part: 40 dots before dot 0 [c] if dot 0 is at $08 (24 dots if it is at $00).
9. [b] The line before the first picture line is number 511, which reads as $FF (GG 24, 34). So the line counter jumps
   somewhere after the picture. The jump is on the drawing of GG 34, which the scan lost. [c] If there is one jump, it
   leaves out 512 - 262 = 250 numbers (199 with 313 lines): with J the last value read before it, the next line reads
   (J - 5) and $FF, with 313 lines (J - 56) and $FF. So only J is missing: fact 21.
10. [b] The dot counter can be read usefully only after a special pulse (GG 33, an unclear sentence) [?]: the program
    does not see a running value but one that was caught. MK 25: the light gun catches the position. The line counter
    runs freely: GG 3 waits for a value in it. MK 25 says that the gun catches both. On the Genesis R0 bit 1 decides
    whether a signal from outside stops both counters (GO 36); it is the bit that MK 15 and GG 21 always want as 1.
    Fact 22, part 10.4 and Open 12.

### 6.3 Interrupts

11. [b] Two causes, one line to the Z80 (MK 5, GG 16): line = (F and IE) or (line request and IE1). It stays on until
    the status is read; a routine that does not read the status is called again at once (GG 16).
12. [b] F, bit 7 of the status, is set at the end of the picture, whether or not IE is on (GG 16, TMS 2.3.1). The
    moment: "generated by C0H (and F4H in the case of the H counter)" (GG 34). As the line counter steps at $F4, too,
    this is where line 191 ends (the counter becomes $C0) or where line 192 ends (it becomes $C1). For line 191: TMS
    2.3.1, "at the end of the last line"; GG 16, when the picture is complete; the prose of CV, "the line after"; and
    a Genesis in mode 4, where EK saw F at $C0 and dot counter $02 ("not sure"). For line 192: the table of CV, which
    names what the counter reads when F comes: $C1, $E1 and $F1 for 192, 224 and 240 lines [w]. Taken: $C1. It is the
    only one that names a counter value for this chip, and it is a reading of GG 34, too. Then F never comes together
    with the last line request, which comes at $C0 (fact 14); on the Genesis they are apart as well (GS Add. 3: 14.7
    microseconds). Not quite settled: Open 2.
13. [b] A line interrupt does not set F, that is how a routine tells the two apart (GG 16, MK 5).
14. [b] Line interrupt, R10 (GG 24). There is a down counter. At dot counter $F4 of each line:
    - at the end of line 511 and of the lines 0-191: if it is 0, a request comes and it is loaded from R10; otherwise
      it goes down by 1;
    - at the end of all other lines: it is loaded from R10, no request.

    In other words: it works at each $F4 after which the line counter stands at 0-192 [c]. So R10 = 0 gives a request on
    each line, 1 on every second line. A new R10 counts only after the next request (MK 18, GG 24-25). CV has the
    same rule in other words: down on lines 0-192, loaded on 193-261, a request when it goes below 0 [w].
15. [c] This rule, run as a program, gives the whole example of GG 24-25: with R10 = 11, 0, 92, 0 requests at the end
    of the lines 10, 22, 23, 24, 25, 118, 119. It also gives the note on MK 30 that $C1-$FF switch it off: $C0 = 192
    still comes once, at the end of line 191.
16. MK 18 counts otherwise: R10 = 94 comes at the end of the 95th line (line 94), and $C0-$FF give none. That is one
    line later than the rule above, and against MK 30. Its table does not fit its own text either: none of its four
    rows has the end of the 192nd line, where all four would have a request. We take GG, which has the worked example,
    and CV agrees with it.
17. [b] The Z80 jumps to $0038 (mode 1, the only one meant for these machines: MK 5, GG 3). Reading the status first,
    EI at the end.

### 6.4 Status, read at $BF

| Bit | What | Source |
|---|---|---|
| 7 F | end of the picture reached | GG 16, MK 5 |
| 6 | a ninth sprite on a line of the picture. Set only while F is 0 | GG 16 |
| 5 | two sprites touched | GG 16, MK 5 |
| 4-0 | without meaning. The chip does not drive them, they read as garbage (CV). In C: 1, as everything that nobody drives in a later machine (fact 3.4). Old modes: fact 9.9 | MK 5, GG 16 |

18. [b] Reading clears the three bits, takes back the interrupt of both kinds and resets the flip-flop of fact 4.2 (GG
    16-17, MK 5, 14). Without a read they stay set over many pictures (GG 16).
19. [b] In the TMS9918A a read at the very moment when F is set can lose it (TMS 2.3). Whether it is so here is Open 2.
20. [b] All three flags are taken over in the blanking at the end of a line (MK 31, first scan). So what the sprites do
    on line n can be read after line n [c]. In C: flags of line n at the $F4 that ends it, for line 191 before F is set.

21. [w] What the line counter reads, line by line (CV). [c] All but the third give 262 and 313 values and fit fact 9:

| Lines | 60 Hz | 50 Hz |
|---|---|---|
| 192 | $00-$DA, $D5-$FF | $00-$F2, $BA-$FF |
| 224 | $00-$EA, $E5-$FF | $00-$FF, $00-$02, $CA-$FF |
| 240 | $00-$FF, $00-$06: 263 values, one too many | $00-$FF, $00-$0A, $D2-$FF |

    The Genesis has the same for 224 and 240 lines (KA, NE: measured). With 240 lines at 60 Hz it counts all 512 numbers
    (KA), in our chip it is not clear. In C: 262 lines, thus to $05.
22. [w] Port $7F gives a dot counter that was caught: at the moment when the TH pin of a socket changes, by a gun or by
    port $3F. It stands still until the next change (CV). The line counter runs and can be read at any time (CV).
23. [w] Dot counter and picture (CV): picture $00-$7F, right border 15 dots from $80, blanking 8 dots to $8B, sync 26
    dots to $ED, blanking 2, colour burst 14, blanking 8 dots to $F9, left border 13 dots to $FF. The parts are those
    of fact 2. So the line counter steps 12 steps = 24 dots = 16 processor cycles before dot 0. (On a Genesis with 32
    columns the picture is $0C-$8B, NE: another chip.)
24. [w] Lines at 50 Hz: 313, and at 60 Hz 262 (CV). Below and above the picture:

| Lines | 60 Hz: lower border, blanking, sync, blanking, upper border | 50 Hz |
|---|---|---|
| 192 | 24, 3, 3, 13, 27 | 48, 3, 3, 13, 54 |
| 224 | 8, 3, 3, 13, 11 | 32, 3, 3, 13, 38 |
| 240 | none | 24, 3, 3, 13, 30 |

25. [w] The request of the line counter is noted whether IE1 is on or not, and stays until the status is read. The
    line to the Z80 is on as long as a request and its switch are both 1 (CV), so switching IE or IE1 on late gives
    the interrupt at once [c].
26. [w] A Genesis in mode 4 (EK, "not sure how accurate this description is"): the line counter runs, the dot counter
    gives a fixed value, a line request comes at line counter $C0 and dot counter $F6 whatever R10 is, F at $C0 and
    $02, reading the status takes F back. Not used here: our machine is not a Genesis.

27. [w] What the Z80 reads from the bus when it takes an interrupt: $FF on a Master System 2, a Game Gear and a Genesis,
    thus RST $38 in mode 0 too, and the table entry I, $FF in mode 2; anything on the first Master System (CT, SP).

## 7. Background in mode 4

1. [b] 32 x 28 characters of 8 x 8 dots, that is 256 x 224; 24 rows are visible (MK 7, GG 14, 27). The table has 2
   bytes for each, row by row: 1792 bytes (GG 27).

| Byte | Bit | What (GG 27, MK 7, 10) |
|---|---|---|
| first | 7-0 | character, bits 7-0 |
| second | 7-5 | free for the program |
| | 4 | 1: in front of the sprites, except its colour 0 |
| | 3 | palette |
| | 2 | upside down |
| | 1 | left and right swapped |
| | 0 | character, bit 8 |

2. [b] A character is 32 bytes at number x 32, always counted from address 0 (GG 28). Four bytes a line, top line
   first. Byte 0 gives bit 0 of the colour, byte 3 gives bit 3; bit 7 is the left dot (GG 28-29, MK 11).
3. [b] Colour 0 of the background is drawn, but always lies under the sprites (MK 10). It is colour 0 of the palette
   that the character has chosen, not the border colour (GG 30 gives no exception) [c].
4. [b] R9, up: the picture shows line (line + R9) mod 224 of the table. 224 and more is as if 224 were taken off (GG
   24, MK 17).
5. [b] R9 is taken over once, just before line 0 (GG 24: the value at line 511; MK 17: in the vertical blanking).
   Changes during the picture count for the next one. In C: at the $F4 that ends line 511.
6. [b] R8, sideways: 1 moves the background one dot **to the right**, 255 one dot to the left, 256 dots around (GG
   24). MK 17 says "to the left" [?]. We take GG: it is later, and says both directions. So table column dot = (x -
   R8) and 255. CV agrees: the first column is 32 - R8 / 8.
7. [b] R8 is taken over for each line at dot counter $F4, just before the line (GG 24-25). The line interrupt comes at
   the same moment, too late to change the line that follows at once: a value written in the routine after line n
   shows from line n+2 (GG 25: routine after line 23 writes 5, line 25 has it).
8. [b] R0 bit 6: lines 0-15 are drawn as if R8 were 0 (MK 7).
9. [b] R0 bit 7: the 8 columns at the right (dots 192-255) are drawn as if R9 were 0 (MK 7). They still scroll
   sideways (GG 21). On the Game Gear screen these are its 2 last columns (GG 21), [c] columns 24 and 25 of the
   picture.
10. [b] R0 bit 5: dots 0-7 in the border colour, over background and sprites (MK 9, 15).
11. [b] The 256 bytes after the table are free, the sprite table usually lies there. [c] With the table at $3800 these
    are $3F00-$3FFF, characters $1F8-$1FF; MK 7 says $1F0-$1F7, which is wrong.

12. [w] If R8 is no multiple of 8, the left R8 mod 8 dots show no part of a character but the border colour, "and
    sometimes" dots of sprite 0, by a rule that CV did not find. The 32 columns begin to the right of them. With R8
    mod 8 = 7, one dot of the last column is left at the right edge (CV). In C: border colour, and sprites over it.
13. [w] Fact 9 speaks of the columns 24 to 31 as they are drawn, not as they stand in the table (CV: "columns 24-31").
    [c] With fact 12 they begin at dot 192 + R8 mod 8.
14. [w] First chip only: R2 bit 0 = 0 clears bit 4 of the row, so the lower 8 rows show rows of the upper 16 once more.
    Only the Japanese Y's needs it (CV). In C: for Japanese games of the Master System (Open 26), address and not
    $0400.
15. [w] With 224 and 240 lines the table has 32 rows, and R9 goes round at 256 instead of 224 (CV).
16. [w] A new R9 is kept, and taken over when the picture has ended; switching the display off (R1 bit 6) is no end
    (CV). [c] The same as fact 5 for everything that is seen.

## 8. Sprites in mode 4

1. [b] 64 sprites, 256 bytes (GG 31, MK 8-9). At offset n: vertical position of sprite n. At $80 + 2n: horizontal
   position. At $81 + 2n: character. $40-$7F is not used.
2. $40-$7F: MK 9 says that two characters may be stored there, GG 31 says not to [r]. In C: ordinary memory.
3. [b] A sprite with vertical position y starts on line y + 1. [c] From GG 32 (screen lines 24-167 are y = 23 to 166,
   and $FF is line 0); TMS 2.4.5 says the same.
4. [b] y = $D0 (208): this sprite and all after it are not drawn (MK 9, GG 31, TMS 2.4.5). To hide only one: y = $E0
   (GG 31).
5. [b] Large y come in from above: with $FF the sprite begins on line 0, with $F8 only the last of its 8 lines is seen
   [c]. In C, for all y but the end mark: row = (line - y - 1) and 255, the sprite is on the line if row is less than
   its height. With 192 lines nothing is open in this: $BF-$EF never reach the picture [c].
6. [b] Horizontal position x is the left dot. With 255 only the left dot is seen; nothing comes back at the other side
   (MK 9). With R0 bit 3 it is x - 8, so sprites can leave at the left (MK 8-9, GG 21).
7. [b] R1 bit 1: 8 x 16. Bit 0 of the character is ignored: the even one is the upper half, the odd one the lower (GG
   21, 32).
8. [b] The patterns are as in fact 7.2, at address 0 or $2000 plus character x 32 (R6 bit 2). [c] Sprite character n
   at $2000 is background character 256 + n (GG 26).
9. [b] Colours from the second palette; colour 0 is transparent (MK 8, GG 31).
10. [b] The lower number lies on top (GG 32-33, and TMS 2.4 for its chip). MK 9 says the higher one: two against one,
    we take the lower.
11. [b] 8 sprites a line. The 8 with the lowest numbers are drawn, the others not on this line; bit 6 of the status is
    set (GG 32-33). Sprites beside the screen of the Game Gear count too (GG 32). [c] So only y and the order count, not
    x and not the colours.
12. [b] Bit 5 of the status: two sprites both have a dot of colour other than 0 at the same place in the picture (GG
    16).
13. [b] Sprites and background: bit 4 of the character (fact 7.1). The background's dot wins only if its bit 4 is 1
    and its colour is not 0 (MK 10, GG 27). [c] First the sprites decide among themselves, then the winner meets the
    background.
14. Sprites do not scroll (MK 8, GG 24).

15. [w] The end mark y = $D0 counts only with 192 lines. With 224 and 240 it is an ordinary position (CV). CV writes
    once that a Game Gear does not know the end mark; [c] GG 31 has it, so this can only mean its 224 lines.
16. [w] R1 bit 0: sprites twice as wide and high, 16 x 16 or 16 x 32. On the first chip only the first four of a line
    get wider, the others only higher. Later chips do it for all eight; the Genesis takes no notice of the bit (CV).
17. [w] The sprites of a line are looked up while the line before is on its way, into a list of eight. The search ends
    after 64 sprites, at the end mark, or when the list is full; one more is "too many", with whatever x and dots
    (CV). KA found on a Genesis in mode 4 that the 64 y are read during the line and x and character around its end
    [m].
18. Display off (R1 bit 6 = 0): on a Genesis no sprite is looked at then (KA [m], mode 5). [c] So no flags; taken here.
19. [w] "Two sprites touched": any two of the eight with a dot of colour other than 0 at one place (CV). [c] So those
    that are not drawn because there are too many do not count, and the background does not matter. Whether places
    left and right of the picture count is not said; TMS says yes for its own chip (fact 9.10). In C: no in mode 4. A
    game would see a wrong touch between sprites that it has put away there, but can hardly need a right one.

## 9. The old modes of the TMS9918A

1. The Mark III manual calls its chip an enlarged TMS9918A (MK 6), names M1, M2, M3 (MK 30), and allows only mode 4.
   That the old modes work on the Master System and the Game Gear: facts 11 and 12. This is how they are on the
   TMS9918A; the marks [b] in this section speak of that chip.

| M1 (R1 bit 4) | M2 (R1 bit 3) | M3 (R0 bit 1) | Mode | Source |
|---|---|---|---|---|
| 0 | 0 | 0 | Graphics I | TMS 2.4.1 |
| 0 | 0 | 1 | Graphics II | TMS 2.4.2 |
| 0 | 1 | 0 | Multicolor | TMS 2.4.3 |
| 1 | 0 | 0 | Text | TMS 2.4.4 |

Addresses, put into formulas by us (TMS 2.2.3-2.2.7). `name` is the byte in the name table, `y` the line inside the
character:

| Mode | Name table, 1 byte each | Pattern | Colour |
|---|---|---|---|
| Graphics I, 32 x 24 | (R2 & $0F) << 10 | ((R4 & 7) << 11) + name x 8 + y | (R3 << 6) + name / 8 |
| Graphics II, 32 x 24 | the same | ((R4 & 4) << 11) + third x $800 + name x 8 + y | ((R3 & $80) << 6) + third x $800 + name x 8 + y |
| Multicolor, 32 x 24 | the same | ((R4 & 7) << 11) + name x 8 + (row & 3) x 2 + (y >> 2) | in the pattern byte |
| Text, 40 x 24 | the same | ((R4 & 7) << 11) + name x 8 + y | R7 for all |

2. [b] Pattern bit 1 takes the upper 4 bits of the colour byte, 0 the lower 4 (TMS 2.4.1). "third" is 0, 1, 2 for the
   rows 0-7, 8-15, 16-23 (TMS 2.4.2).
3. [r] Graphics II: the lower 2 bits of R4 and the lower 7 of R3 must be 1 (TMS 2.4.2).
4. [b] Multicolor: a byte is two squares of 4 x 4 dots, upper 4 bits left (TMS 2.4.3).
5. [b] Text: characters are 6 dots wide, the upper 6 bits; no sprites; 1 takes the upper 4 bits of R7, 0 the lower 4
   (TMS 2.4.4). [c] 240 dots, from dot 6 of the usual 256 (left border 19 instead of 13, table 3-3).
6. [b] Colour 0 is transparent: the border colour (R7 bits 3-0) shows. Is that 0 too, it is black (TMS 2.4).
7. [b] Sprites (TMS 2.4.5): 32, table at (R5 & $7F) << 7, 4 bytes each: y, x, name, and bits 3-0 colour with bit 7 "32
   dots further left". Pattern at ((R6 & 7) << 11) + name x 8. One colour a sprite. y as in facts 8.3 and 8.4, so $D0
   is the end mark here too. Large y: $E1-$FF come in from above. [c] By the formula of fact 8.5 a sprite of 32 lines
   (fact 8) would show its last line with $E0 too.
8. [b] R1 bit 1: 16 x 16, 32 bytes: upper left 8 lines, lower left, upper right, lower right (TMS figure 2-21). Only
   the upper 6 bits of the name count (TMS table 3-2): pattern at ((R6 & 7) << 11) + (name & $FC) x 8. R1 bit 0: each
   dot twice as wide and high (TMS 2.4.5).
9. [b] 4 sprites a line. Status bit 6 is set by a fifth one while F is 0, and bits 4-0 have its number (TMS 2.3.3).
10. [b] Status bit 5 also counts transparent sprites (colour 0) and parts outside the screen, but not what is after
    the end mark, and only sprites that are active on the line (TMS 2.3.2, 2.4).

The 15 colours. TMS table 2-3 gives brightness and colour difference; [c] with R = Y + (R-Y) - 0.47, B = Y + (B-Y) -
0.47, G = (Y - 0.30 R - 0.11 B) / 0.59, all three calculated first, then held between 0 and 1 and times 255 (the order
matters for colour 9 only). 0.30, 0.59, 0.11 are the usual shares of brightness in television, not from TMS:

| | | | | |
|---|---|---|---|---|
| 1 black 0,0,0 | 2 green 33,200,66 | 3 light green 94,219,120 | 4 dark blue 84,86,237 | 5 light blue 125,118,252 |
| 6 dark red 212,81,77 | 7 cyan 66,236,245 | 8 red 252,85,84 | 9 light red 255,121,120 | 10 dark yellow 212,192,84 |
| 11 light yellow 230,205,128 | 12 dark green 33,175,59 | 13 magenta 201,92,186 | 14 gray 204,204,204 | 15 white 255,255,255 |

11. [w] The old modes work on a Master System; it takes a fixed palette for them, not the colour memory (CV of the
    Master System 2). Which colours is not said: Open 9. In C: those above, in steps of 1/15. Only one game is known
    to use such a mode, F16 Fighter (JS).
12. [w] A Game Gear takes entries 16-31 of its colour memory in the old modes (CV).
13. [w] R0 bit 3 moves the sprites 8 dots to the left in the old modes, too (CV).
14. [w] R0 bit 2 = 1 is mode 4, whatever the TMS bits are (CV); JS found by a test that it is no bit of the TMS modes
    [m].

## 10. Pads, light gun, pause, reset, country

### 10.1 Pads: read, 0 = pressed

| Bit | $DC | $DD on the Master System | $DD on the Game Gear |
|---|---|---|---|
| 7 | pad 2 down | light of gun 2 (TH of socket 2) | TH of the EXT socket, the same as PC6 |
| 6 | pad 2 up | light of gun 1 (TH of socket 1) | - |
| 5 | pad 1 button 2 | nothing | - |
| 4 | pad 1 button 1, trigger of gun 1 | RESET button | - |
| 3 | pad 1 right | pad 2 button 2 | EXT button 2 |
| 2 | pad 1 left | pad 2 button 1, trigger of gun 2 | EXT button 1 |
| 1 | pad 1 down | pad 2 right | EXT right |
| 0 | pad 1 up | pad 2 left | EXT left |

(MK 24, 31; GG 7. On the Game Gear $DC has its own buttons as pad 1 and EXT as pad 2.) MK 24 calls bit 3 of $DD
"P1-SW2" in both scans: a misprint, MK 31 has it right.

1. [b] Not connected or not pressed reads 1 (GG 7; the program of MK 36 turns the bits round for the same reason).
2. [b] RESET does not reset the processor, it is only this bit, 0 while pressed (MK 4, 24, 31).
3. [b] PAUSE pulls the NMI: jump to $0066. It works on the edge, so once for each press, and cannot be switched off
   (MK 4). The tables of the ports do not have it. The Game Gear has no such button (GG 4); its NMI comes from the EXT
   socket (part 12.2).

### 10.2 Port $3F, write only

| Bit | 7 | 6 | 5 | 4 | 3 | 2 | 1 | 0 |
|---|---|---|---|---|---|---|---|---|
| Socket | 2 | 2 | 1 | 1 | 2 | 2 | 1 | 1 |
| Pin | TH | button | TH | button | TH | button | TH | button |
| | level | level | level | level | direction | direction | direction | direction |

4. [b] Direction 1 = input, 0 = output; the level counts only for an output (MK 31).
5. The table is [c] from three places that agree: gun (MK 24: bit 1 and bit 3), track ball (MK 26: bits 1, 3 direction
   and 5, 7 level) and its program (MK 37-38). The drawing on MK 31 has "TRIG" and "TH" the other way round; that
   would break Sega's own program. Which button pin it is (1 or 2) is not said. MK 31 writes "TRG" at button 1 in $DC
   and $DD, which would make it button 1 [?]. Fact 13.
6. Usual value $FF; the start ROM writes $A5 (MK 24, 26).

### 10.3 Country

7. [b] Game Gear: port $00 bit 6, 0 = Japan, 1 = other countries. Bit 5, 0 = NTSC, 1 = PAL (GG 4).
8. Master System: no register is documented. The only tool is port $3F with bits 6 and 7 of $DD: fact 14.

### 10.4 Light gun (MK 25, program MK 32-36)

9. [b] While the gun sees the beam, bit 6 (gun 1) or 7 (gun 2) of $DD goes to 0 for about 20 to 30 microseconds. Its
   direction bit in $3F must be 1. The position is caught at that moment and read at $7F and $7E.
10. [b] It sees a round spot, so the pulse comes on several lines one after the other, and only from bright places:
    games make the whole screen white first.
11. The program of MK 33 takes the dot counter, drops values from $A0, subtracts $16, doubles, stretches the result a
    little, and subtracts 1 from the line. [c] With dot 0 at $08 that is 28 dots of delay between beam and answer, a
    hint of what games expect. Open 12.

### 10.5 Track ball "Sports Pad" (MK 26, 37-38)

12. [b] TH is an output here, its level the strobe. After each change of the strobe the four direction bits of the pad
    (up, down, left, right = bits 0-3) show 4 bits: low: X bits 7-4, high: X 3-0, low: Y 7-4, high: Y 3-0. Waits: 80
    microseconds before the first, 40 before the others. X grows to the right, Y grows upwards, 8 bits, going round.
    The buttons are where they are on a pad. The program negates the values, so what they count from is not clear. How
    the ball knows which step is the first is Open 20.

### 10.6 From Charles MacDonald

13. [w] The other pin of $3F is TR, and TR is **button 2** (bit 5 of $DC, bit 3 of $DD); button 1 is TL (CT). So bits 0
    and 4 of $3F belong to button 2 of pad 1, bits 2 and 6 to that of pad 2.
14. How a game finds out the country: both TH pins as outputs, levels by bits 7 and 5, and a look at bits 7 and 6 of
    $DD. If they show what was written, the machine is one for export, otherwise Japanese [w]. [m] On a Genesis with a
    switch for the country, TH and TR as outputs always read 0 when it stands on Japan (CT). In C: so on every
    Japanese machine. (A Mark III cannot make TH an output at all: Sik, Plutiedev "Hardware issues" [w].)
15. [w] Bit 5 of $DD reads 1, on the Genesis 0. Bit 4 (RESET) reads 1 on the Game Gear and the Genesis, which have no
    such button (CT).
16. [w] 3-D glasses, only for the card slot of the first Master System: one register at $FFF8, seen again to $FFFB;
    bit 0 says which eye is dark. It can be read (CT). [c] As with fact 2.2 the work memory has the value anyway;
    nothing to do in C.
17. [w] Light gun: games make the screen white, wait for the bit of $DD, read $7E and $7F two or three times and drop
    places outside of 256 x 192 (JS). JS has the bit in $DC; MK and CT have it in $DD.

## 11. Sound chip: ports only

1. [b] Write to $7F. No waiting needed (GG 35). Clock 3.579545 MHz (GG 35), the processor's.

| First byte | What |
|---|---|
| `1 cc 0 dddd` | tone cc = 0, 1, 2: bits 3-0 of its 10 bit number |
| `1 11 0 x f nn` | noise: f 0 = periodic, 1 = white; nn = speed 0, 1, 2, or 3 = from tone 2 |
| `1 cc 1 aaaa` | volume of channel cc (3 = noise): 2 dB down a step, 15 = off |
| `0 x dddddd` | second byte: bits 9-4 of the tone number |

(MK 27-29, GG 35-39. Tones are counted from 0 here, from 1 in the manuals.)

2. [b] Frequency = clock / (32 x number) (GG 35-36). [c] 254 gives 440.4 Hz, as GG 36 says.
3. Speed of the noise: GG 37: clock / 512, / 1024, / 2048. MK 28: "clock" / 2, / 4, / 8 without saying which clock;
   [c] the steps are the same.
4. [b] Each write to the noise register clears the shift register (GG 37: each time the register "changes"; whether a
   write of the same value counts is not said, `machine.md` 10.9 takes every write). Periodic noise is one step in 16,
   that is frequency / 16 (GG 38).
5. [b] After power-on the Game Gear is silent (GG 35); Sega's chips in all three machines start with volume off (SP)
   [w]. The rest of the chip is in part 10 of `machine.md`.

## 12. What the Game Gear has more

### 12.1 Screen

1. [b] The screen shows columns 6-25 and rows 3-20 of the picture (GG 15): [c] dots 48-207, lines 24-167. GG 25
   confirms the lines 24 and 167.
2. [b] The chip still makes the whole 256 x 192 picture; waits, sprite limit and flags count for all of it (GG 15-16,
   32). On a television adapter the rest shows the border colour.
3. [b] 262 lines, 60 pictures a second: 27 upper border, 192, 24 lower border, 19 blanking (GG 15).

### 12.2 Ports $00-$06 (GG 4-6, 11-13)

| Port | Bits | What | After power on |
|---|---|---|---|
| $00 read | 7 | START, 0 = pressed | |
| | 6, 5 | country, part 10.3 | |
| | 4-0 | without meaning | |
| $01 | 6-0 | data of the pins PC6-PC0 of the EXT socket | chance |
| $02 | 6-0 | direction of these pins, 1 = input | 1 |
| | 7 | 0: an NMI when PC6, as input, falls. 1: none | 1 |
| $03 | 7-0 | byte to send | not said |
| $04 read | 7-0 | byte received | not said |
| $05 | 7-6 | speed: 0, 1, 2, 3 = 4800, 2400, 1200, 300 bits a second | not said |
| | 5 | receive; PC5 becomes an input | 0 |
| | 4 | send; PC4 becomes an output | 0 |
| | 3 | NMI when a byte has come | 0 |
| | 2 read | frame error | 0 |
| | 1 read | a byte has come | 0 |
| | 0 read | sending is not ready for the next byte | 0 |
| $06 write | 7-4 | left on: noise, tone 2, tone 1, tone 0 | 1 |
| | 3-0 | right on: the same | 1 |

4. [b] NMI from PC6: a flip-flop. After an NMI the program must write bit 7 of $02 to 1 and then to 0, or no other
   comes; the new NMI is possible one instruction after the write of 0 (GG 11).
5. [b] NMI from a received byte: reading $04 makes the next one possible (GG 11). The two causes have a flip-flop each,
   and either of them pulls the NMI (GG 13). [r] With this NMI in use bit 7 of $02 is to be 1, and $04 is to be read
   once before the start (GG 11).
6. [b] Cable: PC0-PC2, PC1-PC3, PC4-PC5, PC6-PC6, crossed (GG 12).
7. [b] $06 works only for headphones. The loudspeaker is mono and plays all channels, also those that $06 has switched
   off (GG 11).

8. [w] Ports $00 to $06 read $C0 $7F $FF $00 $FF $00 $FF after power on (CT). [c] That is START not pressed, not
   Japan, 60 Hz; all pins inputs and 1; nothing to send; $FF received; no serial port at work.
9. What the ports of the cable give with nothing plugged in is not said. In C, so that a game goes on as if it were
   alone: an input pin is 1 (as in fact 8), an output pin has what was written, a byte is sent at once, none comes.
10. [w] $06: a bit that is 1 lets the channel through, $FF all, $00 none (SP, GG 6; CT says once "1 = disabled", and
    in the next sentence the same as SP).
11. [w] With a Master System game the Game Gear shows the middle 240 dots of a line pressed into 160 (CV). With its own
    games it is 160 x 144 with the lines 24-167. [c] With 224 lines, by the borders of fact 6.24, the same lines of the
    screen are 40-183 of the picture. It is a machine with 262 lines; 240 lines do not work (CV).

## 13. The Genesis in this mode

1. [b] Its picture chip knows mode IV and mode V (GO 12, GS "VDP 315-5313"); the four old modes are not named. R1 bit 2
   tells them apart: 1 is mode V (GS Add. 4). MK 15 has it always 0. While it is 0 the registers 11 to 23 cannot be
   written, so that a game of the Mark III does no harm there; 0 to 10 are the ones it uses (GS Add. 4).
2. [b] No start ROM: no logo, the slot number is not written to $C000, the work memory is not cleared at power on (GO
   72). So the original clears it [c].
3. [b] Whether cartridge or card is used is decided by the wiring, as in the Mark III (GO 72). Port $3E is thus not
   needed for it [c].
4. [b] The sound chip is the same kind, "TI 76489" (GO 13). No FM sound of the old kind ("OPLL", the YM2413 [c]). The
   Japanese Master System has it built in; for the Mark III, and it says also for the Master System, it is an extra (GO
   72).
5. Country: a Japanese Genesis is like a Mark III with the pad port of the Japanese Master System; the others are like
   a Master System without its ROM (GO 72).
6. [b] Development boards with DRAM do not work, those with SRAM do: nothing refreshes them (GO 72). No game depends
   on it.
7. [b] After power on the registers of the picture chip are 0 (GS Add. 4; the scan is broken here, but no other digit
   fits). [c] So the display is off, IE and IE1 are 0, R10 is 0, and mode 4 is not yet chosen (part 5): unlike after a
   start ROM (fact 2.16).
8. The manuals do not have more about it than one page and this paragraph.
9. [m] KA in mode 4 on a Genesis: one background, no DMA as far as tried, registers above 10 keep their values. The
   colours have two bits: `bb gg rr` lie where mode 5 has the upper two of its three.
10. [m] Brightness of the four steps, 0 to 255 (PR): first Master System 0, 90, 173, 255, later ones 0, 89, 174, 255,
    Genesis 0, 99, 162, 255. In C 0, 85, 170, 255.
11. [w] The Genesis takes no notice of R1 bit 0 and of the old modes (CV). Its bit 5 of $DD is 0. The rest: Open 17.

## 14. What kind of file is it

1. [b] Header, 16 bytes at $7FF0; in a ROM of 16 KB at $3FF0, in 8 KB at $1FF0 (MK 22). The start ROM starts a game
   only if it is right (MK 22).

| Offset | What |
|---|---|
| 0-9 | `TMR SEGA` and two spaces |
| 10-11 | sum of the ROM, 16 bits, low byte first, without these two bytes |
| 12-13 | product number by Sega |
| 14 | version |
| 15 | size: $4A 8 KB, $4B 16, $4C 32, $4D 48, $4E 64, $4F 128, $40 256 |

2. The manual of the Game Gear has no page about a header.
3. A Genesis file has `SEGA` at $100 (GO 84, GS "ROM Cartridge Data").
4. What games really have there, sizes, sums, files without a header: `cartridges.md`, part 7.

## 15. One line in the simple version

Our summary of the facts above, the order in which the C version can do things. [c]

1. Dot counter becomes $F4: line counter steps. The line n that begins now is 511, 0, 1, ...
2. The line that just ended was 511 or 0-191: work the down counter (fact 6.14). Any other line: load it.
3. The line that just ended was 0-191: put the flags of its sprites into the status, bit 6 only if F is 0 (fact 6.20).
   Then, if n is 193: set F (fact 6.12; with 224 and 240 lines 225 and 241). n is 0: take over R9 and the height.
4. Take over R8 for line n.
5. Interrupt line of the Z80 = (F and IE) or (request and IE1), also after each write of R0, R1 and each read of the
   status.
6. 12 steps of the counter later (240 master clocks) line n is drawn, if it is 0-191, with the registers, colours
   and memory of this moment: border colour if the display is off; otherwise background, sprites, the left column.
7. 228 processor cycles after step 1 it starts again.

## 16. Where the documents disagree or are wrong

| What | One says | The other says | Taken |
|---|---|---|---|
| R8 = 1 | MK 17: left | GG 24, CV: right | right |
| sprite on top | MK 9: higher number | GG 32-33, TMS 2.4: lower | lower |
| line interrupt with R10 = n | MK 18: end of the (n+1)th line; $C0-$FF none | GG 24-25, MK 30: and CV: one line earlier; $C1-$FF none | GG |
| `$FFFC` bit 4 | MK 39: write protection "?" | GG 8: work memory off; SMS Power: cartridge memory at $C000 | nothing: no game uses it (`cartridges.md` 8.15) |
| 64 bytes in the sprite table | MK 9: use them | GG 31: do not | memory |
| waits when writing registers | MK 12: as for memory | GG 16: none | none; early accesses are Open 13 |
| address counts up by itself with reads and writes mixed | MK 13: no | GG 19: yes, with example | yes |
| what the light gun catches | MK 25: both counters | GG 3, CV: the line counter runs | dot counter only |
| lines at 50 Hz | TMS, CV, KA: 313 | GO 15: 312 (Genesis) | 313 |
| dot 0 of the picture | GG 33: $08 [c] | CV: $00; GO 36: $00 (Genesis) | $00 |
| end of the picture (F) | CV, table: line counter becomes $C1 | TMS 2.3.1, CV, prose: one line earlier | $C1 (fact 6.12, Open 2) |
| bit of "two sprites touched" | MK, GG, TMS, CV: bit 5 | CV, part on sprites: bit 6 | 5 |
| `$3E` bit 3 of a Game Gear | CT: 0 shows the start ROM | SP: 1 shows it | CT (fact 2.18) |
| `$3E` bit 2 of a Game Gear | CT: pads off | SP: no effect | no effect (fact 2.19) |

Mistakes in one document that the same document or a calculation puts right:

- MK 12, second scan: "$BF is the data port". The first scan has $BE; $BE is right everywhere else.
- MK 7: free characters $1F0-$1F7. By calculation $1F8-$1FF.
- MK 24: bit 3 of $DD as pad 1. MK 31: pad 2.
- MK 31: TRIG and TH swapped in port $3F, see part 10.2. Only one of the two scans still has this drawing.
- GG 8: "2 MBytes or more". The sum of the banks makes it 2 Mbit.
- GG 14: "sixteen sprites on a screen", "64 colours out of 4096". GG 31: 64 sprites; GG 20: 32 entries.
- GG 25, step 4: scroll value 2. The steps before and after and its list make it 3.
- GG 32: sprites beyond $30-$CF are said to be in the "effective area". That means: still in the picture, but not on
  the screen.
- GG has no part "Writing to VRAM", though it points to it. MK 12-13 has it.
- GG 26: colours of the second palette from $10. GG 23, 27, 30: from $20.
- MK 18: the table of line interrupts ends one request too early, see fact 6.16.
- TMS 3.6.2: 262 lines for "9918A/9929A" and in the next sentence 313 for the 9929A. TMS 3.2 has 9918A/9928A and 9929A.
- GO 15, PAL with 28 rows: 98 lines of blanking. 312 - 224 is 88.
- MK 19: cartridges of 256 KB and more are only planned: the manual is older than most games.
- TMS table 3-2: sprite patterns from register 4. Section 2.2.7 and all the rest: register 6.

## 17. Digits that could not be made sure

- GG 23-24, R10 after power on: "1", see fact 5.3.
- GG 34, drawing of the line counter: lost in the scan. Only $C0, $F4 and "$FF is line 511" are in the text. The numbers
  are in fact 6.21 now.
- CV, example for R8 in our report: "$1D gives column 2". 32 - $1D is 3; one digit is wrong, the rule is clear.
- MK 41-43: drawings, only single words left. Nothing in them seems to go beyond the text.
- TMS table 2-3: ".4" for the red difference of colour 4 read as .40, ",30" for colour 6 as .30, brightness of colour
  12 (.46 for one chip, .47 for the other) as .47.
- Checked by a small program or by adding up: the 64 values of R5 on GG 23 and the 8 of R2 on GG 22 against fact 5.1,
  the example of GG 29 against fact 7.2, GG 24-25 against fact 6.14, the port values of MK 44 against part 2.3, and
  the sums in section 6. The cycles of fact 4.7 are the same in both scans of MK. The 84 notes on GG 40 and 42 fit the
  facts 11.1, 11.2 and 11.4, bytes and frequencies.
- GS Add. 4, "Compatibility with the MKIII Mode": in one scan only. That registers 11 to 23 depend on R1 bit 2 is
  clear, "0 on power up" is read as "to 0" out of "10 0".

## 18. Open

The numbers are the old ones. Those that are missing were answered: 1 by fact 6.21, 3 by 7.6, 4 by 10.13 and 10.14, 6
by 4.12 to 4.14, 7 by 3.3 to 3.5, 10 and 11 by `cartridges.md`, 15 by 6.4 and 6.24, 23 by 6.27, 24 by 13.10. "In C" says
what the simple version does until somebody knows better. "Expected" is general knowledge, not from these documents.

**Most games**

2. **Moment of F**: at the end of line 191 or 192 (fact 6.12), and what a read of the status in the same cycle does.
   In C: 192, and the read sees it. A test program on a console could tell: wait for F with the interrupts off, then
   read $7E.
5. **Stack pointer after the start ROM** (fact 2.23), and what it leaves in work memory and the other registers. In C:
   $DFF0, zeros. $C000 is answered (fact 2.21). A game that reads work memory before it writes there would notice: other
   numbers of chance, or a table of the best that is not empty.
8. **Sprites**: places beside the picture and the touch flag (fact 8.19); flags with the display off on this chip
   (8.18). A game notices a touch that is not there, or misses one.
9. **Colours of the old modes** on a Master System (fact 9.11). Expected: colours with 2 bits each, near those of the
   TMS9918A. Seen in one game, F16 Fighter.

**Some games**

12. **Light gun**: how far the caught place is off (fact 10.11). What R0 bit 1 = 0 changes (GO 36, for the Genesis). The
    gun is not there in C.
13. **Accesses that come too early** (fact 4.7): lost, late, or put at another address? Only for colours on the first
    chip something is known (fact 4.15). In C all of them work.
14. **Dots of sprite 0 in the strip at the left** (fact 7.12): when? R5 bit 0 and R6 bits 1-0 on the first chip (fact
    5.8): which bits, and does a game need it? In C they do nothing.
16. **Changes in the middle of a line**: from which dot do R0, R1, R2, R7 and the colours count? In C: from the next
    line. What happens when the height changes in the middle of the picture? In C: at the next top.
17. **Genesis in this mode**: clock of the Z80 (expected 3.58 MHz as in the Master System); borders; what R1 bit 7,
    always 1 for these games, does there; is the YM2612 in reach; volume of its sound chip. Not needed for the core,
    which is a Master System 2 for these games.
18. **FM unit of the Japanese machines**: can it sound together with the other chip, values of $F2 (fact 3.6)? The
    chip itself is in the Yamaha manual of the YM2413. Not there in C.
19. **Game Gear with Master System games**: how the machine chooses (expected: a pin of the cartridge), ports $00-$06 in
    that state, which files need it. In C the name of the file decides.

**Few games**

20. Track ball: time after which it starts with the first nibble again; the paddle of the Japanese machines (only BMX
    Trial cannot do without, JS). Not there in C.
21. Port $3E: what $C000 reads with bit 4 = 1; the Game Gear and bit 2 (fact 2.19). In C neither does anything.
22. Game Gear ports with nothing connected (fact 12.9). A single player needs only $00 and "nothing there".
25. The line counter with 240 lines at 60 Hz (fact 6.21), one value more than lines.
26. **First chip or later one?** A few things differ (facts 5.8, 7.14, 8.16), and the file does not say which machine it
    was made for. In C the later one, but with the mask of fact 7.14 for games whose head says Japan, and for files of
    more than 64 KB without a head. Expected: in Japan only machines with the first chip were sold, so none of its games
    can need the later behaviour. Smaller files without a head can be programs that somebody wrote later and never tried
    on a machine: there is one (64 KB, unfinished) that writes an even number to R2 with 192 lines and loses its status
    bar with the mask. Whether the Japanese Y's has a head, no document says; it is larger than 64 KB (general knowledge).
27. **Graphics II with other bits in R3 and R4** than those that fact 9.3 asks for. Expected: they are masks of the
    address, 0 there shows the first third of the characters or colours again. In C they do nothing. Games of the MSX
    on Korean cartridges could notice.
28. **Game Gear, the even byte of a colour** (fact 4.10): has it a place of its own, or is it the byte that waits to be
    read (fact 4.13)? In C a place of its own. Only a program that writes an odd byte alone after another access to the
    data port can tell.
