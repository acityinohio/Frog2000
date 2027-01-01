# The picture chip of the NES (PPU 2C02, and how the PAL one differs): fact sheet

What somebody needs to write this part, in our own words, from descriptions of the hardware. No source of an emulator
was read for it.

**Sources.** The names in brackets behind a fact are pages of the NESdev wiki (nesdev.org/wiki/NAME), or Everynes.

| Short | Document |
|---|---|
| Registers, Scrolling, Rendering | wiki: PPU_registers, PPU_scrolling, PPU_rendering |
| Frame, NMI, Power | wiki: PPU_frame_timing, NMI, PPU_power_up_state |
| Map, Patterns, Nametables | wiki: PPU_memory_map, PPU_pattern_tables, PPU_nametables |
| Attributes, Mirroring | wiki: PPU_attribute_tables, Mirroring |
| Evaluation, OAM, Priority, Palettes | wiki: PPU_sprite_evaluation, PPU_OAM, PPU_sprite_priority, PPU_palettes |
| NTSC, PAL, Overscan | wiki: NTSC_video, PAL_video, Overscan |
| Chart, Bus, Errata | wiki: Cycle_reference_chart, Open_bus_behavior, Errata |
| Games | wiki: Tricky-to-emulate_games and Sprite_overflow_games |
| E | Everynes, Martin Korth (problemkaputt.de), his description of the machine. Older than the wiki in many places |

The wiki was read in copies of December 2026, and this sheet was made from notes about them. Its listings in C, C++
and Python were skipped (Scrolling: increments and addresses; NTSC: signal, pixels, decoder, a filter; Palettes:
tables for the 2C04). Not read: Sprite size, Colour emphasis, PPU glitches, Visual 2C02, DMA.

**Marks.** No mark: the page named says it. **[S]**: the page says it, but we have it only from a summary, so it is
less sure. **[calc]**: calculated or concluded here from other facts. **[from memory, to check]**: no document at hand
says it; somebody remembers it. **O7** and so on: the open question with that number (section 26). Where wiki and
Everynes disagree, section 25 has both and says which one counts.

**How we count.** `$` is hexadecimal, bit 0 the lowest. Lines count from 0, the first line of the picture; dots from 0
to 340. One dot is one clock of the chip and one pixel. "Rendering" is on when bit 3 or bit 4 of $2001 is set; "off"
means both are 0. "Clock" is a clock of the processor. The **pre-render line** is 261 (PAL, Dendy: 311). An event "at
dot d" has happened when dot d is over. An access "at dot d" comes after the event of dot d and before that of d + 1.
Sprite memory is OAM (256 bytes); the small one for the next line is OAM2 (32 bytes, the wiki's "secondary OAM").

## 1. The chip and its memory
- 1.1. The chip has an address space of its own, 14 bits, $0000-$3FFF. The processor reaches it only through $2006 and
  $2007. (Map)

| Address | What | Where it is |
|---|---|---|
| $0000-$0FFF | patterns, table 0 | cartridge |
| $1000-$1FFF | patterns, table 1 | cartridge |
| $2000, $2400, $2800, $2C00 | maps 0 to 3 ("nametables"), $400 bytes each (1.4) | the cartridge decides |
| $3000-$3EFF | usually the same as $2000-$2EFF; never used for drawing | the cartridge decides |
| $3F00-$3FFF | colours: 32 bytes, again every 32 bytes | in the chip |
- 1.2. The console has 2 KiB for maps (CIRAM), two of them, A and B. The cartridge makes its address bit 10 and its
  select line. (Map, Mirroring) CIRAM A10 on the chip's A11, called horizontal mirroring: the maps are A A B B, for
  games that scroll up and down (Kid Icarus). On A10, vertical mirroring: A B A B, for games that scroll left and
  right (Super Mario Bros.). One screen: all four are the same, and the cartridge chooses which. Four screens: two
  more lie in the cartridge (Gauntlet).
- 1.3. A tile has 16 bytes: 8 rows of plane 0 (bit 0 of each pixel), then 8 rows of plane 1 (bit 1). Bit 7 is the left
  pixel. Value 0 is transparent. (Patterns)
- 1.4. A map has 960 bytes, 30 rows of 32 tile numbers, then, from $3C0 on, 64 bytes of attributes: 8 rows of 8, each
  for 32 x 32 pixels. Bits 1-0 of an attribute byte: upper left 16 x 16 pixels; 3-2 upper right; 5-4 lower left; 7-6
  lower right. (Nametables, Attributes)
- 1.5. OAM, 256 bytes, is in the chip and in no address space. (Map) It holds 64 sprites of 4 bytes: 10.2.
- 1.6. Address bits 7-0 and the data share eight pins. Each access to memory takes two dots: in the first the whole
  address is out and a latch on the board keeps the low 8 bits (signal ALE); in the second the chip drives only bits
  13-8 and the byte goes over the low pins. Example: reading $2001 with $AB in it shows $2001, then $20AB. (Rendering)
  So for a cartridge that looks at A13 to A8, among them A12, the address is there in both dots [calc].
- 1.7. While rendering the bus has the addresses of drawing. In the vertical blank and with rendering off it has the
  current v. (Rendering) So a write to $2006 or an access to $2007 then moves A12 without any fetch [calc].
- 1.8. If no memory answers, a read mostly gives the low byte of the address, which is still on the pins. (Bus)
- 1.9. Revisions and relatives that matter (Registers, Evaluation, Errata, Palettes):

| | 2C02 up to E | 2C02G, 2C02H | 2C07 (PAL) | 2C03, 2C04, 2C05 (RGB) |
|---|---|---|---|---|
| $2004 can be read | no | yes | yes | yes |
| colours can be read through $2007 | no, like other memory | yes | yes | no: they look like $2Fxx (E) |
| a write to $2003 damages OAM | not known | yes (said of the G) | no | no |
| 8 bytes copied when OAM address is not 0 (14.9) | C, E: yes (Errata) | yes | no | no |
- 1.10. This sheet describes the 2C02G. What a page says without naming a revision is taken to hold for it.

## 2. Registers
- 2.1. Eight addresses, $2000-$2007, again every 8 bytes up to $3FFF. A write to $3456 is a write to $2006.
  (Registers) $4014 belongs to the processor chip.
- 2.2. What each access does to the chip. (Registers, Scrolling) For v, t, x, w see section 3, for the latch
  section 4. "Value" is the byte that is written, "bits" without a name are bits of it.

| Access | Result of a read | Effect |
|---|---|---|
| write $2000 | | t bits 11-10 = bits 1-0. The rest: 2.3. Bit 7 can cause an NMI (6.6) |
| write $2001 | | 2.4 |
| read $2002 | bits 7-5: flags; 4-0: latch | then flag bit 7 = 0 and w = 0 |
| write $2002 | | only the latch |
| write $2003 | | OAM address = value; can damage OAM (14.8) |
| write $2004 | | OAM[address] = value, address + 1; while rendering see 14.5 |
| read $2004 | OAM[address] | none, the address stays; while rendering see 14.6 |
| write $2005, w = 0 | | t bits 4-0 = bits 7-3; x = bits 2-0, at once; w = 1 |
| write $2005, w = 1 | | t bits 14-12 = bits 2-0; t bits 9-5 = bits 7-3; w = 0 |
| write $2006, w = 0 | | t bits 13-8 = bits 5-0; t bit 14 = 0; w = 1. Bits 7-6 are dropped |
| write $2006, w = 1 | | t bits 7-0 = value; then v = t (3.5); w = 0 |
| read $2007 | the read buffer, or a colour (15.2) | buffer loaded; v moves on (15.1) |
| write $2007 | | memory[v] = value; v moves on |
| read $2000, $2001, $2003, $2005, $2006 | the latch | nothing |
- 2.3. **$2000**, write only. (Registers) The EXT pins lie at ground in every console, so the backdrop's number is 0.
  Setting bit 6 does not change the picture; it can harm the chip.

| Bit | Meaning |
|---|---|
| 7 | NMI at the vertical blank: 1 on |
| 6 | 0: the backdrop's number comes in from the four EXT pins; 1: the low 4 bits of each number go out there |
| 5 | sprites: 0 8 x 8, 1 8 x 16 |
| 4 | patterns of the background: 0 $0000, 1 $1000 |
| 3 | patterns of 8 x 8 sprites: 0 $0000, 1 $1000. Not used with 8 x 16 |
| 2 | step of v after an access to $2007: 0 +1, 1 +32 |
| 1-0 | which map: go into t bits 11-10 |
- 2.4. **$2001**, write only. (Registers)

| Bit | Meaning |
|---|---|
| 0 | 1: grey (16.5) |
| 1, 2 | in the leftmost 8 pixels: 1 shows the background (bit 1), the sprites (bit 2); 0 hides them there |
| 3, 4 | 1: background on (bit 3), sprites on (bit 4) |
| 5, 6, 7 | emphasise red (bit 5), green (bit 6), blue (bit 7). On 2C07 and Dendy bit 5 is green and bit 6 red |
- 2.5. A change of bits 3 and 4 works about 3 to 4 dots after the write. (Registers) For the other bits nothing is
  said: see O3.
- 2.6. Bits 3-5 of $2000 are used when they are needed: nothing is said of a copy made once in a line. So a write
  changes the next fetch and the next comparison of the sprite search. [calc]
- 2.7. **$2002**, read only. Bit 7: vertical blank (section 6). Bit 6: sprite 0 hit (section 13). Bit 5: more than 8
  sprites, with a fault (10.10). Bits 4-0: the latch. All three flags go to 0 at dot 1 of the pre-render line.
  (Registers)
- 2.8. **$2005** takes X first, then Y; **$2006** the high byte first, then the low one. They share w, so an extra
  write to one of them turns the order round for both; a read of $2002 puts it right. (Registers, Scrolling)
- 2.9. Because $2006 and $2005 write into the same t, a program sets $2005 and $2000 after its last write to $2006.
  (Registers) A chip that keeps them apart shows wrong scrolling [calc].
- 2.10. For about one picture after power on and reset the chip ignores writes to $2000, $2001, $2005 and $2006
  (18.3).
- 2.11. Writes that fall on dot 257 to $2000, $2005 or $2006 can make the next line wrong, because for a moment t has
  what was on the data bus before the value (Errata): then the copy at dot 257 (8.1) takes that. With $2000 it picks
  the left map for one line. It shows only if left and right map differ. The write has to begin in dot 257 and go on
  in 258. (Registers) See O9.
- 2.12. In the same way the first write to $2005 gives x for a moment what was on the bus: one wrong pixel, in one of
  the alignments of 5.6. (Scrolling, Errata)

## 3. v, t, x, w
- 3.1. Four registers that no program sees (Scrolling):

| Name | Bits | What |
|---|---|---|
| v | 15 | address for $2007 and, while rendering, the place in the map |
| t | 15 | where v is loaded from: the tile at the upper left of the screen |
| x | 3 | how many pixels the background is shifted to the left inside a tile |
| w | 1 | 0: the next write to $2005 or $2006 is the first one |
- 3.2. Parts of v and t while rendering (Scrolling):

      bit  14 13 12 | 11 | 10 | 9 8 7 6 5 | 4 3 2 1 0
            y  y  y |  N |  n | Y Y Y Y Y | X X X X X
      yyy: row in the tile (fine Y)   N: lower map   n: right map   YYYYY: row of tiles   XXXXX: column of tiles
- 3.3. For $2007 v is a plain address of 14 bits; bit 14 is not used. (Scrolling) The step is made on all 15 bits;
  after $3FFF comes $0000 on the bus [calc].
- 3.4. x changes only by the first write to $2005, never by drawing. (Scrolling)
- 3.5. After the second write to $2006, v takes t about 1 to 1.5 dots after the write is over (Scrolling), or about 3
  dots after it began (Errata). The two agree if the write lasts a bit less than 2 dots, the part of a processor clock
  in which the chip is selected [calc; that length from memory, to check]. So with the count of this sheet: write at
  dot d, the new v is there for dot d + 2 at the latest [calc], O2.
- 3.6. If this copy meets a step of v (those of 8.1 and those by $2007), the bits that step become the AND of both
  values, in v and in t. Safe are dots 257-327. (Errata) Registers says the same: a second write in the middle of the
  picture can spoil one direction.
- 3.7. A write in the middle of the picture shows 1 to 2 tiles later, because the tiles read before are still waiting.
  (Scrolling)
- 3.8. Two ways to change the scrolling in the picture (Scrolling); a chip built from 2.2 and section 8 does both by
  itself. X only: $2005 X, then $2005 anything; x changes at once, column and map at dot 257. X and Y: $2006 (number
  of the map x 4), $2005 Y, $2005 X, $2006 (bits 7-5: Y bits 5-3; bits 4-0: X bits 7-3); it works with the last write,
  which belongs near dots 256-320.

## 4. The latch: what bits give that nobody drives
- 4.1. Between the chip and the processor lies a latch of 8 bits. Every write to $2000-$2007, also to $2002, fills it.
  A read fills the bits that the chip drives. What the chip does not drive comes out of the latch, and is not
  refreshed by that. (Registers, Bus; E the same)

| Read | Bits from the chip, which also refresh the latch | Bits from the latch |
|---|---|---|
| $2002 | 7-5 | 4-0 |
| $2004 | 7-0 (bits 4-2 of each third byte are 0: 14.2) | none |
| $2007, memory | 7-0 | none |
| $2007, colours | 5-0 | 7-6 |
| $2000, $2001, $2003, $2005, $2006 | none | 7-0 |
- 4.2. A bit loses its value after a time and is then 0. Registers: at least one bit does so after 3 to 30 ms, faster
  when the chip is warm. A test program of the community expects that a 1 fades to 0 after about 600 ms (readme.txt of
  ppu_open_bus). Each bit has its own time, begun by the last refresh [calc]. See O1. The memory side has no such latch:
  1.8.

## 5. The picture: lines and dots
- 5.1. Clocks. (Chart, NTSC, PAL)

| | NTSC 2C02 | PAL 2C07 | Dendy UA6538 |
|---|---|---|---|
| master clock | 21.477272 MHz | 26.601712 MHz | 26.601712 MHz |
| master clocks in a dot | 4 | 5 | 5 |
| master clocks in a clock of the processor | 12 | 16 | 15 |
| dots in a clock | 3 | 3.2 (16 dots in 5 clocks) | 3 |
| dots in a line | 341 | 341 | 341 |
| clocks in a line | 113 2/3 | 106.5625 | 113 2/3 |
| lines | 262 | 312 | 312 |
| dots in a picture | 89342; each second one 89341 (5.4) | 106392 | 106392 |
| clocks in a picture | 29780 2/3; 29780 1/3 | 33247.5 | 35464 |
| pictures in a second | 60.0988 (rendering on) | 50.0070 | 50.0070 |
- 5.2. Lines. (Rendering, Chart, PAL)

| | NTSC | PAL | Dendy |
|---|---|---|---|
| picture | 0-239 | 0-239 | 0-239 |
| idle after the picture ("post-render") | 240 | 240 | 240-290 |
| vertical blank, flag up | 241-260 | 241-310 | 291-310 |
| pre-render | 261 | 311 | 311 |
- 5.3. The pre-render line makes the same accesses as a line of the picture, puts out no pixels, and sets v for the
  picture (8.1). In all other lines outside the picture there is no access by the chip itself. (Rendering)
- 5.4. **The dot that is left out.** NTSC only: if the picture is an odd one and rendering is on, the pre-render line
  ends with dot 339, and dot 0 of line 0 follows at once. The second half of its last access is then done in that
  dot 0. (Rendering) With rendering off in the pre-render line the picture has all 89342 dots. (NTSC) The flag "odd"
  turns over in every picture, rendering or not. (Frame) After power on and reset the first picture is an even one.
  (Power) At which dot exactly $2001 is looked at is not said: O4.
- 5.5. 2C07, UA6538 and the RGB chips never leave out a dot. (PAL; Chart gives 89342 for RGB; Dendy [calc] from 35464)
- 5.6. How the clocks of processor and chip lie to each other is left to chance at power on. Frame counts three
  alignments (which of the three dots of a clock an access meets), Registers and Errata speak of four (the phase of
  the 12 master clocks against the 4 of a dot). Both can be true: the first is seen in dots, the second decides only
  the races inside a dot [calc]. Each picture shifts the first kind: 89342 dots are 29780 clocks and 2 dots, 89341 are
  29780 clocks and 1 dot [calc]. O19
- 5.7. On PAL the accesses move on by 3, 3, 3, 3 and 4 dots, in turn, or another order of that [calc from 3.2].

## 6. The flag of the vertical blank, and the NMI
- 6.1. The flag ($2002 bit 7) goes up at dot 1 of line 241 (Dendy: 291), whether rendering is on or not. It goes down
  at dot 1 of the pre-render line, 6820 dots later (PAL: 70 lines, 23870 dots [calc]), or when $2002 is read. (Frame,
  NMI, Registers)
- 6.2. The chip pulls its wire /NMI low exactly while the flag **and** bit 7 of $2000 are 1. (NMI; E calls it the NAND
  of both) The processor notices only the step from high to low, and looks at the wire in every clock. (NMI, Frame)
- 6.3. Reading $2002 gives the old flag in bit 7 and then clears it. A second read in the same vertical blank gives 0.
  (NMI)
- 6.4. Reads around the moment when it goes up. (Frame) Page NMI says it more roughly: read and rise "at the same
  time" give 0 and no NMI; that is the row of dot 0 [calc].

| Read in line 241 (Dendy: 291) | Bit 7 read | Flag after it | NMI in this picture |
|---|---|---|---|
| before dot 0 | 0 | goes up at dot 1 | yes |
| dot 0 | 0 | **stays 0 for the whole vertical blank** | no |
| dot 1 | 1 | 0 | no |
| dot 2 | 1 | 0 | no |
| dot 3 and later | 1 | 0 | yes, it is already noticed |
- 6.5. Around the end: a read at dot 0 of the pre-render line still gives the 1, at dot 1 and later 0. [calc from 6.1]
- 6.6. Writes to $2000 while the flag is 1 (NMI, Registers). Bit 7 from 0 to 1: the wire falls, an NMI at once, also
  late in the vertical blank. From 1 to 1: nothing, the wire stays low. From 1 to 0: the wire rises; an NMI already
  noticed is not taken back [calc]. So 1, 0, 1 without a read of $2002 gives another NMI each time.
- 6.7. Bit 7 off in the two dots after the rise: most likely no NMI, for the reason of 6.4: the wire was low too
  shortly. Bit 7 on at dot 0 of the pre-render line: the wire is low for one dot. Nothing is said about either: O5.
- 6.8. One rule gives the table of 6.4: an edge counts if the wire went down at least two dots before the dot of the
  access that lifts it again. [calc] How the processor goes on from there is in facts/cpu.md.
- 6.9. On PAL the flag and the NMI come at the same line and dot. (Frame, Errata) On NTSC and PAL the flag cannot be
  missed twice in a row; on a Dendy a loop whose length divides 35464 can miss it every time. (Registers, Errata)

## 7. The fetches of a line, dot by dot
- 7.1. 170 accesses of two dots and one idle dot, 0. (Rendering; E counts the same 170 and puts the idle dot at the
  end)
- 7.2. The addresses in bits. v as in 3.2, B: bit 4 of $2000, T: tile number, p: plane, 0 for the low byte, 1 for the
  high. (Scrolling, Patterns, OAM)

      bit                     13 12 11 10 9 8 7 6 5 4 3 2 1 0
      map (M)                  1  0  N  n Y Y Y Y Y X X X X X
      attributes (A)           1  0  N  n 1 1 1 1 Y Y Y X X X     the upper 3 bits of YYYYY and of XXXXX
      background pattern       0  B  T  T T T T T T T p y y y     yyy of v
      sprite 8 x 8             0  S  T  T T T T T T T p r r r     S: bit 3 of $2000
      sprite 8 x 16            0  t  T  T T T T T T R p r r r     t: bit 0 of T; then bits 7-1; R: bit 3 of the row
- 7.3. The line. "Column" counts from the column in t; it runs on into the map at the right (8.2). k = 0 to 31, s = 0
  to 7. (Rendering, Nametables; the columns [calc] from 8.2; E gives the same for 337-340)

| Dots | Byte | Address | Comes from |
|---|---|---|---|
| 0 | none | the address of dots 5-6 (Rendering); A12 shows it (O8) | tile number of 339-340 |
| 8k+1, 8k+2 | tile number | M | v, column k + 2 |
| 8k+3, 8k+4 | attributes | A | v, column k + 2 |
| 8k+5, 8k+6 | pattern low | background, p = 0 | tile number just read |
| 8k+7, 8k+8 | pattern high | background, p = 1 | |
| 257, 258 | thrown away | M: bits 7-0 from before the copy of dot 257, bits 13-8 from after it | 7.5 |
| 8s+257, 8s+258 (s > 0) | thrown away | M | v |
| 8s+259, 8s+260 | thrown away | M | v |
| 8s+261, 8s+262 | pattern low | sprite, p = 0 | sprite s in OAM2 |
| 8s+263, 8s+264 | pattern high | sprite, p = 1 | |
| 321-328 | first tile of the next line | M, A, low, high as above | v, column 0, row of the next line |
| 329-336 | second tile of the next line | M, A, low, high | v, column 1 |
| 337, 338 | thrown away | M | v, column 2 |
| 339, 340 | thrown away | M | v, column 2 |
| 1, 2 of the next line | tile number | M: the same address a third time | v, column 2 |
- 7.4. So each line reads 34 tiles. Of the 33rd (dots 241-248) a part is seen if x is not 0. The 34th (249-256) is
  never seen, but it is on the bus and cartridges may count on it. (Nametables)
- 7.5. In dot 257 the address is put out while the column is being copied from t: its lower 8 bits are still from the
  old v (after the steps of dot 256), its upper 6 bits from the new one. (Evaluation) Bits 11 and 10 are upper bits,
  so the map is already the new one [calc].
- 7.6. Pre-render line: the same table. v is what the last accesses and steps left there, until dot 257 and dots
  280-304 copy t; so the addresses of the thrown away bytes change in 280-304. The eight sprites are those that OAM2
  still has, from the search in line 239. (Rendering) Their row counts from line 261, see 11.5.
- 7.7. **Empty places** in OAM2 are read like sprites. What they have: 10.8. They ask for tile $FF. (Rendering) The
  addresses are [calc]; the row in them: 11.4.

| Sprites | Address in an empty place | A12 |
|---|---|---|
| 8 x 8 | tile $FF of the table that bit 3 of $2000 chooses: $0FF0-$0FFF or $1FF0-$1FFF | bit 3 |
| 8 x 16 | bit 0 of $FF is 1: $1FE0-$1FFF | always 1 |
- 7.8. The fetches for sprites are made when only the background is on, and those for the background when only sprites
  are on. (Evaluation; Games: with sprites off the line counter of the MMC3 still counts, G.I. Joe)
- 7.9. A12 in a line [calc from 7.3; M and A have A12 = 0]. "Sprites at 1" means 8 x 8 with bit 3 = 1, or for each
  place of 8 x 16 a tile number with bit 0 = 1, or an empty place with 8 x 16. Between two patterns at $1000 A12 is 0
  for 4 dots. Descriptions of the MMC3 name dots 260 and 324 for the rise, one less than here [from memory, to check]:
  O8.

| Background | Sprites | A12 is 1 in dots | Rises at dots | Longest time at 0 |
|---|---|---|---|---|
| 0 | all at 0 | never | never | always |
| 0 | all at 1 | 8s+261 to 8s+264 | 261, 269, ..., 317 | 321 to 260 of the next line, 281 dots |
| 1 | all at 0 | 0, 8k+5 to 8k+8, 325-328, 333-336 | 325, 333, 0, 5, ..., 253 | 257 to 324, 68 dots |
| 1 | all at 1 | both of them | every 8 dots from 5 to 333, and 0 | 337 to 340, 4 dots |
| 0 | 8 x 16, mixed | 8s+261 to 8s+264 where sprite s is at 1 | at each such s after a 0 | |
- 7.10. In the lines without accesses (240 to the last before pre-render) the bus has v. With v in $1000-$1FFF or
  $3000-$3FFF A12 is 1. [calc from 1.7] So a game that loads a colour address into v lifts A12.
- 7.11. The MMC5 finds the lines by the three equal map addresses at 337, 339 and 1. (Rendering names the two at
  337-340.)

## 8. Scrolling: what moves v, and when
Only while rendering is on, in lines 0-239 and the pre-render line. (Scrolling)

- 8.1. All of it:

| Dot | Lines | Step |
|---|---|---|
| 8, 16, 24, ..., 248, 256 | 0-239, pre-render | one column on (8.2) |
| 256 | 0-239, pre-render | also one row on (8.3) |
| 257 | 0-239, pre-render | bits 10 and 4-0 of v = those of t |
| 280 to 304, each dot | pre-render | bits 14-11 and 9-5 of v = those of t |
| 328, 336 | 0-239, pre-render | one column on |
- 8.2. **One column on.** XXXXX + 1. After 31 comes 0 and bit 10 turns over. No other bit changes.
- 8.3. **One row on.** yyy + 1. After 7 it is 0, and YYYYY goes on: after 29 comes 0 and bit 11 turns over; after 31
  comes 0 and bit 11 stays; else + 1. Then, in the next dot, the copy of bits 10 and 4-0.
- 8.4. Rows 30 and 31 can only come from a program (Y 240-255, or $2006). Then the attribute bytes are read as tile
  numbers. (Scrolling) Nothing else is different: the attributes of rows 30 and 31 come from the 8th row of the
  attribute bytes [calc from 7.2].
- 8.5. In the pre-render line the row is stepped at 256 and then replaced in 280-304. If rendering is switched on only
  after dot 304, the row is not loaded for this picture, and v goes on from where it was. [calc]
- 8.6. At the start of line L of the picture, v has: row of line L, column 2 after that of t. At dot 256 of line L it
  turns to the row of L + 1. [calc] So a program that writes v between 257 and 320 sets the row that the next line
  shows.
- 8.7. A change of the vertical scrolling by $2005 in the picture works only from the next picture on, because only
  the pre-render line loads the row. (Registers) Through $2006 it works at once (3.8).

## 9. The background: from the bytes to the pixel
- 9.1. Four bytes of a tile are kept in latches. At dots 9, 17, 25, ..., 257 they go to the shift registers: the
  patterns to the later half of two registers of 16 bits, two bits of the attributes to two latches of 1 bit that feed
  two registers of 8 bits. (Rendering) The same happens at 329 and 337 [calc: the first two tiles need it].
- 9.2. Which two bits: bit 1 of the row YYYYY and bit 1 of the column XXXXX choose the quarter of 1.4. (Scrolling)

      row bit 1, column bit 1:   0 0: bits 1-0    0 1: bits 3-2    1 0: bits 5-4    1 1: bits 7-6
- 9.3. In each dot the value of x picks one of the 8 foremost bits of each register, x = 0 the foremost; then all
  shift by one. (Rendering) They shift in dots 2-257 and 322-337 [from memory, to check]; this fits 9.1: two tiles are
  in at dot 337 and nothing moves until the line begins [calc]. O21
- 9.4. So pixel X of the screen (0-255) is chosen at dot X + 1, and it is bit (X + x) of the row of tiles that begins
  with column 0. [calc] E says the same in other words: from the fetch of a tile number at dot 1 it takes 16 - x dots
  to its first pixel; that is pixel 16 - x at dot 17 - x.
- 9.5. The first pixel leaves the chip in dot 4, as the pipeline goes on for some dots. (Rendering) A program notices
  that in two ways only: when the hit flag comes (13.5), and from which pixel on a change of $2001 or of a colour
  shows (O3).
- 9.6. When rendering is off for long, the contents of these registers fade to 0 within about 2 pictures. (Rendering)

## 10. The search for sprites
- 10.1. In each line 0-239 with rendering on (either of the two bits), the chip looks for the sprites of the next
  line. Not in the pre-render line. So no sprite is ever in line 0. (Evaluation, OAM)
- 10.2. The four bytes of a sprite. (OAM)

| Byte | Meaning |
|---|---|
| 0 | Y: the sprite begins one line below this. $EF-$FF: not to be seen |
| 1 | tile. 8 x 16: bit 0 is the table ($0000, $1000), bits 7-1 the upper tile; the lower one is the next |
| 2 | 1-0: palette; 4-2 do not exist; 5: 1 behind the background; 6: 1 turned left-right; 7: 1 upside down |
| 3 | X of the left edge. From $F9 on a part is cut off at the right |
- 10.3. **Dots 1-64:** OAM2 is filled with $FF, one byte in two dots: the chip reads OAM in the odd dot with a signal
  that makes the value $FF, and writes OAM2 in the even one. $2004 gives $FF. (Evaluation) Byte i is written at dot
  2i + 2 [calc].
- 10.4. **Dots 65-256:** in odd dots OAM is read, in even dots OAM2 is written, or read once it is full. (Evaluation)
  n is the number of the sprite, m the byte in it; both begin at 0, or as 14.7 says. f is the number of sprites found.
  The step from "over" to "done" in the table is [calc]: the page says only that the fault no longer works then. It
  can be seen only in $2004.

| State | Odd dot | Even dot | Then |
|---|---|---|---|
| looking, f < 8 | OAM[n, 0] | to OAM2[4f], and compared | in range: "copying". Else n + 1 |
| copying, m = 1, 2, 3 | OAM[n, m] | to OAM2[4f + m] | after m = 3: f + 1, n + 1; "looking", or "full" if f = 8 |
| full, m from 0 | OAM[n, m] | OAM2 is read; OAM[n, m] compared | in range: bit 5 = 1, "over". Else n + 1 and m + 1 |
| over | the next 3 bytes, m + 1 each time, with a carry into n | OAM2 is read | then "done" |
| done (also when n went from 63 to 0) | OAM[n, 0] | writes nothing | n + 1, until dot 256 |
- 10.5. **In range** [calc from 10.1, 10.2; the page with the comparison was not read]: with L the line in which the
  search runs and h = 8 or 16. L - Y does not wrap round: with Y = $FF and L = 0 there is no sprite, as $EF-$FF hide
  it (OAM).

      in range if 0 <= L - Y < h;   row of the sprite = L - Y;   it is seen in line L + 1
- 10.6. When, in dots [calc from 10.4]. A sprite out of range takes 2 dots, one in range 8. So the search is over
  after dot 192 if no sprite is in range and after dot 240 if 8 are. Both numbers are on the wiki: as the dots after
  which rendering can be switched off without harm (Evaluation), and 240 as the end (Priority). Y of sprite n is read
  at

      dot 65 + 2n + 6f      f: how many sprites in front of it were in range (at most 8)
- 10.7. The order in OAM2 is that of OAM. (OAM) The ninth sprite and later ones are not shown.
- 10.8. Places that stay empty have $FF, $FF, $FF, $FF, but the first empty one has the Y of sprite 63 and then three
  $FF. (Evaluation) The reason [calc]: each Y is written before it is known to be in range, and the last one is that
  of 63.
- 10.9. Bit 5 of $2002 is set at most once in a picture, and stays until dot 1 of the pre-render line. (Registers) At
  which dot of "full" it can be read is not said; most likely from the even dot on, so at the earliest dot 130:
  sprites 0-8 in range, Y of sprite 8 read at 129. [calc] O6
- 10.10. **The fault.** After the eighth sprite m goes up together with n, without a carry into n. So the first byte
  looked at is a real Y, the next one the tile of the next sprite, then the attributes of the one after, then an X,
  then a Y again, and so on to sprite 63. (Evaluation) So the flag can come without a ninth sprite, and can stay away
  with one. It is sure if the ninth follows the eighth directly. (Errata, Games)
- 10.11. The attribute byte is compared as it is stored, so with bits 4-2 as 0 (14.2). [calc]

## 11. The sprites of the next line: dots 257-320
- 11.1. Place s has the dots 8s + 257 to 8s + 264. In the first four OAM2 gives Y, tile, attributes, X, one in each
  dot (Evaluation). The attributes are taken with the first thrown away byte, X with the second. (Rendering) In the
  other four OAM2 gives X again each time [from memory, to check]. All this can be seen in $2004 (14.6).
- 11.2. The row r is L - Y, L being the line under way. (10.5) Only its lowest 3 or 4 bits go into the address [calc].
  An upside down 8 x 16 sprite has its second tile on top. (OAM)

| | Row used | Tile | Table |
|---|---|---|---|
| 8 x 8 | r; upside down: 7 - r | T | bit 3 of $2000 |
| 8 x 16 | r; upside down: 15 - r | bits 7-1 of T, and bit 3 of the row as bit 0 | bit 0 of T |
- 11.3. The eight pixels: bit 7 first; turned left-right: bit 0 first. The box does not move. (OAM)
- 11.4. An empty place gives nothing to see. (Rendering) Its address: 7.7. Its row [calc]: Y = $FF gives L + 1,
  attributes $FF have bit 7 set, so the row is turned: 7 or 15 minus the lowest bits of L + 1. In the first empty
  place Y is that of sprite 63.
- 11.5. In the pre-render line (L = 261) OAM2 still has the sprites that line 239 found for "line 240". Their patterns
  are fetched, with r from 261 - Y. (Rendering; the row [calc]) Nothing of it is seen in line 0. (OAM) Why not: O7.

## 12. Which pixel is shown
- 12.1. Each of the eight places has an output unit that begins at pixel X of the line and gives 8 pixels. The place
  with the lowest number whose pixel is not transparent wins. (OAM, Priority) What goes beyond 255 is lost.
- 12.2. Then, and only then, bit 5 of this one sprite decides against the background. (Priority, Rendering)

| Background pixel | Sprite pixel | Bit 5 | Shown |
|---|---|---|---|
| 0 | 0 | | backdrop, colour $3F00 |
| 0 | 1-3 | any | sprite |
| 1-3 | 0 | | background |
| 1-3 | 1-3 | 0 | sprite |
| 1-3 | 1-3 | 1 | background |
- 12.3. So a sprite behind the background also hides the sprites with higher numbers at this pixel, even those in
  front of the background. Super Mario Bros. 3 uses that. (Priority, Games)
- 12.4. The number of the colour, 5 bits: bit 4 is 1 for a sprite; bits 3-2 the palette; bits 1-0 the pixel.
  (Palettes) A transparent pixel always gives number 0, never 4, 8 or 12. (Rendering)
- 12.5. **The left 8 pixels** (0-7): with bit 1 of $2001 = 0 the background counts there as transparent, with bit 2 =
  0 the sprites do. Both: backdrop. The same for the hit. (Registers, OAM) A tile that is half out of the strip is
  cut, not moved [calc].
- 12.6. A layer that is off counts as transparent. (Palettes) Both off: 16.6.

## 13. Sprite 0 hit
- 13.1. Bit 6 of $2002 goes up at the first pixel where sprite 0 and the background are both not transparent. (OAM)
  Which colours they have does not matter, black on black counts. Bit 5 of the sprite does not matter either.
- 13.2. It stays until dot 1 of the pre-render line, so there is one hit in a picture. (OAM)
- 13.3. **No hit** (OAM, Registers, Errata): with the background or the sprites off; in pixels 0-7 if bit 1 **or** bit
  2 of $2001 is 0; in pixel 255, always; where one of the two pixels is transparent; if sprite 0 is not among those
  found (13.4); in line 0, as it has no sprites; and if bit 6 is already 1.
- 13.4. It is not decided in the search. The chip keeps a mark "sprite 0 is the first in OAM2" for the next line and
  copies it for the line that is drawn; the first output unit with this mark makes the hit. (OAM, Evaluation) If a
  search begins at another sprite (14.7), that one counts as sprite 0. (Registers)
- 13.5. **When.** The hit works as if the picture began in dot 2. (Rendering) So a hit at pixel X can be read from dot
  X + 2 on [calc]: dot 2 for pixel 0, dot 256 for pixel 254. O6
- 13.6. The black edges of a PAL picture (22.3) do not stop it: a hit at pixel 0, 1 or 254 is a hit. (OAM)
- 13.7. Sprite 0 is always in the first place, so no other sprite can cover it. [calc]

## 14. Sprite memory and its registers: $2003, $2004, $4014
- 14.1. The OAM address is 8 bits. In dots 257-320 of each line 0-239 and pre-render with rendering on it is set to 0,
  in every one of these dots. So after a normal picture it is 0. (Registers)
- 14.2. Bits 4-2 of the third byte of each sprite do not exist: they read 0. Storing byte AND $E3 is the same as that.
  (OAM)
- 14.3. In the vertical blank, or with rendering off: a write to $2004 stores and adds 1 to the address (after $FF
  comes $00 [calc]); a read gives the byte and leaves the address. (Registers)
- 14.4. **$4014** (write): the processor stops, and 256 bytes from address value x $100 on go to $2004, one after the
  other, beginning at the OAM address as it is. 513 clocks, or 514 if it begins in an odd clock: one or two idle ones,
  then 256 times read and write. (OAM; the order of clocks: facts/cpu.md) With address 0 everything lands in its
  place.
- 14.5. A write to $2004 while rendering (lines 0-239 and pre-render, either layer on) stores nothing. The address
  goes up by 4: only its upper six bits count on, and the lower two become 0 (AccuracyCoin, error A of "Address
  $2004 behavior"). That is also true for the writes of $4014. (Registers) The page advises emulators to forget even
  the step; we make it, as the chip does.
- 14.6. Reads of $2004 while rendering show what the chip does inside. (Registers, Evaluation) Micro Machines needs
  it. (Games) For dots 1-256 of the pre-render line nothing is said: O10.

| Dots | $2004 gives |
|---|---|
| 1-64 | $FF |
| 65-256, odd | the byte of OAM just read (10.4) |
| 65-256, even | the same byte; when OAM2 is full, the byte read from OAM2 [calc] |
| 257-320 | place s: Y, tile, attributes, X, then X four times more [the last four from memory, to check] |
| 321-340, and 0 | the first byte of OAM2 (for dot 0 [calc]) |
- 14.7. In the search the OAM address is the counter [calc]: it begins at dot 65 with what is in it, which is 0 after
  14.1. If rendering is switched on in the picture and the address is not 0, the search begins there. The sprite at
  this address counts as sprite 0. If the address is not a multiple of 4, other bytes are taken as Y. The search ends
  at the end of OAM, so the sprites in front of the address are not seen. (Registers)
- 14.8. A write to $2003 on a 2C02G damages OAM: mostly the 8 bytes of sprites 8 and 9 ($20-$27) go over the 8 bytes
  of the new address. Where they come from may depend on what was on the bus. (Registers) More generally: if the
  address moves to another row of 8 while the chip uses OAM, the new row gets the contents of the old one. (Errata)
  Programs write only 0 there, just before $4014. O11
- 14.9. If the OAM address is 8 or more when rendering begins, the 8 bytes at address AND $F8 are copied to the first
  8 bytes of OAM. (Registers) Evaluation says: when the search begins with an address that is not 0. It is so on the
  2C02G and H (Errata names C and E as well), not on the 2C03, 2C04, 2C05 and 2C07; a Dendy needs it too, for programs
  of the 2C02. O11
- 14.10. OAM is made of cells that lose their charge. Rendering refreshes all of them in each line. With rendering off
  only the row of 8 bytes at the OAM address stays alive; the others hold at least as long as an NTSC vertical blank,
  about 1.3 ms, and not much longer; it depends on chance and warmth. A faded bit reads 0. (OAM, Errata) No page names
  a game that needs the fading. PAL: 23.3. O20
- 14.11. If rendering is switched off in the middle of a search, the OAM address stays where the search was [calc],
  and the next $4014 begins there if the program does not write $2003. (Evaluation: sprites can get lost.)

## 15. $2007
- 15.1. After each access v goes up by 1 or 32 (bit 2 of $2000). That is outside of rendering. (Registers) At which
  dot after the access memory is used and v moves is not said: O2.
- 15.2. Reads and the **read buffer**, one byte (Registers; colours [S]; E the same). With the usual wiring the memory
  at $3Fxx is that at $2Fxx (Map, E).

| v AND $3FFF | The processor gets | The buffer gets |
|---|---|---|
| $0000-$3EFF | the old buffer | the byte at v |
| $3F00-$3FFF | the colour at once; bits 7-6 from the latch | the byte that the cartridge gives for this address |
- 15.3. Only reads of $2007 change the buffer: no write, no drawing. (Registers) Reset clears it. (Power)
- 15.4. With grey on (bit 0 of $2001) a colour is read AND $30. ([S]; E the same) Memory is not changed by it, and a
  write stores all six bits. (Registers)
- 15.5. Writes: below $3F00 to the cartridge or the maps; from $3F00 on to the colours. The address $3Fxx is on the
  bus in both cases, the write signal is not given for colours, and the read signal is given when colours are read.
  (E)
- 15.6. **While rendering** (either layer on, lines 0-239 and pre-render) an access does not add 1 or 32: it makes one
  column on (8.2) and one row on (8.3) at the same time. (Scrolling) Young Indiana Jones Chronicles and Burai Fighter
  use that.
- 15.7. What is read or written then is not said, only that writes spoil memory (Registers) and that the bus has the
  addresses of drawing (Rendering). O12
- 15.8. If this step meets one of 8.1, or the copy of 3.5: see 3.6. Two steps of the same kind in one dot: O12.
- 15.9. Accesses in neighbouring clocks (instructions that read, write back and write) can lose a step or give garbage
  in each second read. (Errata) An instruction that reads first from a wrong page also reads $2007 if the address is
  one of its copies. O13
- 15.10. While the sample channel takes a byte, the processor can read $2007 several times: each time v moves on and a
  byte is lost. In the same way $2002 can lose its bit 7. NTSC only. ([S], Errata) Details: facts/cpu.md and
  facts/apu.md.
- 15.11. Reading colours gives wrong values on some consoles in one of four alignments (5.6). ([S], Errata; E saw it
  on a PAL console) We leave it out.

## 16. Colours: memory, grey, emphasis
- 16.1. 32 bytes of 6 bits. Address bits 4-0 count, of $3F00-$3FFF. (Palettes, Map)

| Address | What |
|---|---|
| $3F00 | the backdrop |
| $3F01-03, $3F05-07, $3F09-0B, $3F0D-0F | background, palettes 0 to 3, pixels 1 to 3 |
| $3F11-13, $3F15-17, $3F19-1B, $3F1D-1F | sprites, palettes 0 to 3, pixels 1 to 3 |
| $3F04, $3F08, $3F0C | kept, but never drawn (but see 16.6) |
| $3F10, $3F14, $3F18, $3F1C | the same cells as $3F00, $3F04, $3F08, $3F0C, for reading and writing |
- 16.2. A colour is 6 bits: bits 5-4 brightness, bits 3-0 hue. $x0 grey, $x1-$xC colours, $xD dark grey, $xE and $xF
  black. $20 and $30 are the same. (Palettes, NTSC)
- 16.3. $0F is the black to use. $0D is darker than black, and some television sets lose the picture with it.
  (Palettes, Errata)
- 16.4. **Emphasis** (bits 5-7 of $2001) darkens the other two of red, green and blue; all three bits darken
  everything. It does not change $xE and $xF. How: 20.3. On RGB chips it is different: 24.3. (Registers, NTSC)
- 16.5. **Grey** (bit 0): the colour is taken AND $30, when drawn and when read. (Registers, E) So black becomes grey.
  It works together with emphasis. NTSC says it differently: see 25.6.
- 16.6. With rendering off the picture shows the backdrop. But if v (14 bits) is in $3F00-$3FFF, it shows the colour
  at this address, also in the border, with grey and emphasis. (Rendering, Palettes) That is how programs show all
  colours, and the only way to see $3F04, $3F08 and $3F0C. Writing colours in the picture then shows as short stripes,
  as v runs through them.
- 16.7. With rendering on, 16.6 holds from line 240 on: colours flash in the lower border if v points to them at the
  end of the picture. (Rendering) In the 240 lines nothing of it is seen [calc].
- 16.8. Colours can be damaged when rendering goes off or on in the picture while v is in $3C00-$3FFF, or when the low
  4 bits of the address change while the chip reads a colour. Early revisions have more cases. (Registers, Errata) O14

## 17. Rendering switched on or off in the middle
- 17.1. All of this begins 3 to 4 dots after the write to $2001 (2.5). What counts is "either layer on". Switching
  only one of two layers changes nothing but 12.6 and 13.3. (Registers, Evaluation)
- 17.2. **Off**, in lines 0-239 or pre-render. (Rendering, Registers, Evaluation, Errata) The sprites suffer no harm
  after dot 192 in lines without sprites and after dot 240 in lines with sprites. (Evaluation) Errata advises dots
  320-340.

| | |
|---|---|
| fetches | stop; the bus shows v from then on |
| v | stays where it is; steps and copies of 8.1 stop; $2007 steps by 1 or 32 again |
| picture | backdrop, or the colour at v (16.6), from then on |
| sprites | search and fetches stop where they are; the flags of $2002 stay |
| OAM address | no longer set to 0; it stays where the search was [calc] |
| $2003, $2004, $4014 | work as in the vertical blank |
| OAM | begins to fade (14.10); one row may be damaged, and the sprites of this line and the next can be wrong |
| colours | may be damaged if v is in $3C00-$3FFF |
| the dot of 5.4 | is not left out if rendering is off in the pre-render line |
- 17.3. **On**, in lines 0-239 or pre-render. (The same pages) Errata advises to leave the sprites off for one whole
  line after it.

| | |
|---|---|
| fetches | begin at the dot under way: what 7.3 has for this dot, with v as it is [calc] |
| v | steps and copies of 8.1 from then on. After dot 304 of pre-render it is too late for the row [calc] |
| background | the shift registers have what was left; a new tile after 8 to 16 dots [calc] |
| sprites | the line under way and the next can have wrong ones, as search and fetches were not complete |
| search | begins at dot 65 only; what it does when switched on later is open: O15 |
| OAM address | if it is not 0 at dot 65: 14.7; if it is 8 or more: 14.9 |
- 17.4. In line 240 and in the vertical blank switching has no effect but on what the border shows. [calc]
- 17.5. What the output units of the sprites do with what they have when rendering goes off in the line, and whether
  it comes out later when it goes on again, is not said. O15
- 17.6. Battletoads keeps rendering off in the pre-render line and some lines after it, and then waits for the hit;
  StarTropics changes colours in the picture. (Games, NTSC)

## 18. Power on and reset
- 18.1. What is in the chip. (Power) "?": unknown.

| | Power on | Reset |
|---|---|---|
| $2000, $2001 | 0 | 0 |
| $2002 bit 7 | by chance, often 1 | as before |
| $2002 bit 6, bit 5 | 0; often 1 | ? |
| OAM address | 0 | as before; better expect anything |
| w, x, t | 0 | 0 |
| v | 0 | as before |
| read buffer | 0 | 0 |
| odd picture | no | no |
| OAM | anything | anything |
| colours, maps, pattern memory | anything | as before |
- 18.2. The chip begins at the top of the picture: line 0, dot 0. (Power) The program begins about 30 dots later, that
  is 9 to 10 clocks [calc from the numbers below; Power has the same difference].

| Event | Clocks after the start of the program, NTSC | PAL |
|---|---|---|
| flag goes up the first time | 27384 | about 241 x 341 / 3.2 = 25682, guessed |
| end of 18.3 | 29658 | 33132 |
| flag goes up the second time | 57165 | |
- 18.3. Until the pre-render line of the first picture a signal in the chip holds $2000, $2001, $2005, $2006, w, t, x
  and the read buffer at 0: writes there do nothing, and w does not turn over. $2002, $2003, $2004, $2007 and $4014
  work. (Power) The end comes with the signal that clears the three flags, so at dot 1 [calc]. E adds that reads of
  $2007 give $00 in this time; that fits a buffer held at 0.
- 18.4. On the NES with the flap (NES-001) the button resets processor and chip. On the top loader (NES-101) and the
  Famicom it resets only the processor: the chip runs on, and 18.3 does not happen. At power on of a Famicom the chip
  begins about one picture earlier than the processor, by chance. (Power)
- 18.5. Switched on again within about 20 seconds: $2002 = $80, OAM address $2F or $01, v $0001. (Power)
- 18.6. While warming up the chip shows one colour, that of $3F00. (Power) On an NES the picture is off while the
  button is held. (E)
- 18.7. Every program waits for the flag twice before it does anything; that is enough for 18.3. (Power)

## 19. The signal of the 2C02 (NTSC)
- 19.1. A line in dots. The sum is 341. (NTSC; lines in the count of the chip)

| Part | First dot | Dots | |
|---|---|---|---|
| pulse: backdrop, always grey | 326 | 1 | belongs to the next line, as does the left border |
| left border: backdrop | 327 | 15 | 14 in the line after the dot left out (5.4) |
| picture | 1 | 256 | |
| right border: backdrop | 257 | 11 | |
| blank | 268 | 9 | |
| sync | 277 | 25 | |
| blank | 302 | 4 | |
| colour burst | 306 | 15 | |
| blank | 321 | 5 | |
- 19.2. Lines 0-239: picture. 240-241: the border goes on for the whole width (dots 327 to 267). 242-244 blank.
  245-247 vertical sync: sync level from dot 277 for 318 dots, then blank for 23 (25.8). 248-261 blank. (NTSC)
- 19.3. Levels, measured at 75 ohms, in millivolts, with an error of about 10. (NTSC) Sync 48. Burst: low 148,
  high 524. 1 IRE is 7.14 mV; black ($0F) is at 0 IRE, $20 at 110. On average the attenuator multiplies the voltage by
  0.816328.

| Low level | mV | with attenuator | High level | mV | with attenuator |
|---|---|---|---|---|---|
| $0D | 228 | 192 | $00 | 616 | 500 |
| $1D, blank, $xE, $xF | 312 | 256 (not $xE, $xF) | $10 | 840 | 676 |
| $2D | 552 | 448 | $20 | 1100 | 896 |
| $3D | 880 | 712 | $30 | 1100 | 896 |
- 19.4. The chip has no sine. A colour $x1-$xC switches between the low and the high level of its brightness with the
  frequency of the colour carrier, 3.579545 MHz. One period has 12 steps of half a master clock. One dot has 8 steps.
  (NTSC)
- 19.5. Hue h is high in 6 of the 12 steps, each hue one step earlier than the one before. $x0 is always high, $xD
  always low. The burst has the wave of hue 8. (NTSC) With p the step, 0 to 11:

      high if (p + h - 1) mod 12 < 6          [calc: read from the page's table of the 12 waves]

      h = 1  111111------     h = 4  111------111     h = 7  ------111111     h = A  ---111111---
      h = 2  11111------1     h = 5  11------1111     h = 8  -----111111-     h = B  --111111----
      h = 3  1111------11     h = 6  1------11111     h = 9  ----111111--     h = C  -111111-----
- 19.6. Step p of a place in the picture: p = (8 x (341 x line + dot) + i + start) mod 12, i = 0 to 7 in the dot,
  start by chance at power on. [calc] So each line shifts by 4 steps and after 3 lines it is the same again. A picture
  of 89342 dots shifts by 4, one of 89341 by 8: with rendering on the pattern repeats every 2 pictures, with rendering
  off every 3. (NTSC)
- 19.7. A period is 1.5 dots, so a television mixes the colours of neighbouring pixels. (NTSC) The picture of one
  pixel alone is therefore not fixed; section 20 is for a large area of one colour.
- 19.8. The chroma turns with the brightness: about -2.5 degrees for each of the four rows of colours on the 2C02E, -5
  on the 2C02G. (NTSC) O18

## 20. From the number of a colour to red, green and blue
Everything here is [calc] from section 19 and from how a television decodes (NTSC: the matrix and the black and white
points).

- 20.1. For colour c and the three bits of emphasis take the 12 levels s(p), p = 0 to 11. lo and hi are the levels of
  row c / 16 in 19.3. Hue 0: s(p) = hi. Hue 1 to 12: hi if (p + hue - 1) mod 12 < 6, else lo. Hue 13: lo. Hue 14 and
  15: 312, always.
- 20.2. With grey on, take c AND $30 first.
- 20.3. Each bit of emphasis has the wave of one hue: bit 5 (red) hue 12, bit 6 (green) hue 4, bit 7 (blue) hue 8.
  Where the wave of a bit that is set is high, the value from the column "with attenuator" is used, but never for hue
  14 and 15. One bit works in 6 of the 12 steps, two bits in 10, three in all. What is left over is the opposite hue:
  6 red, 10 green, 2 blue. (NTSC)
- 20.4. Brightness and the two parts of the colour; T turns the hue, D is the turn for each row (19.8):

      Y = sum of s(p) / 12
      a(p) = 45 - 30 p + T + D x row     degrees
      U = sum of s(p) cos a(p) / 6       V = sum of s(p) sin a(p) / 6

For hues 1 to 12 without emphasis this is: Y = (lo + hi) / 2, size of the colour 0.644 x (hi - lo), direction 180 + 30
x (hue - 8) + T + D x row degrees: hue 2 at 0 (blue), 6 at 120 (red), 8 at 180 (the burst), 10 at 240 (green).

- 20.5. With black = 312 and white = 1100, and S for how strong the colour is. In the end cut each to 0 to 1, multiply
  by 255, round.

      y = (Y - black) / (white - black)     u = S U / (white - black)     v = S V / (white - black)
      red   = y + 1.139883 v
      green = y - 0.394642 u - 0.580622 v
      blue  = y + 2.032062 u
- 20.6. What a television adds: nobody can say "the" colours of the NES. (Palettes) Free to choose are black, white
  (100 IRE above black is 1026 mV; $20 is 1100), S, T and D. S = 1 takes the signal as it is. The burst is 67 IRE high
  (first harmonic) where the norm says 40, so a set that levels the colour by the burst uses S = 0.6.
- 20.7. To check a program: S = 1, T = 0, D = 0, black 312, white 1100, no emphasis, as red-green-blue in hexadecimal.

      $0 626262 001FB2 2404C8 5200B2 730076 800024 730B00 522800 244400 005700 005C00 005324 003C76 000000 000000 000000
      $1 ABABAB 1750FF 552AFF 9410FF C208C5 D31655 C23400 945B00 558100 179B00 00A200 009555 0077C5 000000 000000 000000
      $2 FFFFFF 65A0FF A679FF E75EFF FF56FF FF64A6 FF8332 E7AC00 A6D300 65EF00 36F632 24E9A6 36C9FF 4E4E4E 000000 000000
      $3 FFFFFF C1D9FF DBC9FF F6BEFF FFBBFF FFC1DB FFCDAD F6DE8B DBED7E C1F88B AEFCAD A7F6DB AEE9FF B8B8B8 000000 000000
- 20.8. The same with emphasis, some colours:

| Bits 7, 6, 5 | $00 | $10 | $20 | $12 | $16 | $1A |
|---|---|---|---|---|---|---|
| 0 0 1 (red) | 674837 | B2866E | FFD1B3 | 5713F2 | C52700 | 007F00 |
| 0 1 0 (green) | 386137 | 6FA86E | B4FCB3 | 2A2AF2 | 8C3300 | 00A200 |
| 0 1 1 | 43482B | 7F855C | C8D09D | 3515DB | 912700 | 007F00 |
| 1 0 0 (blue) | 504681 | 9083D6 | DECDFF | 4C1CFF | A2190B | 007D0B |
| 1 0 1 | 4F3B4F | 907390 | DDB9DE | 4C0CFE | A21400 | 006E00 |
| 1 1 0 | 37474F | 6E8490 | B3CEDE | 2A1DFE | 851C00 | 007D00 |
| 1 1 1 | 3D3D3D | 767676 | BDBDBD | 320FE4 | 881700 | 006F00 |

## 21. The signal of the 2C07 (PAL)
- 21.1. Carrier 4.43361875 MHz, a sixth of the master clock; again 12 steps in a period, but 10 steps in a dot. A line
  has 284 1/6 periods, so it shifts by 2 steps; a picture has 88660 periods exactly, and the pattern stands still.
  (PAL, E)
- 21.2. The V part changes its sign in every second line, and the television takes the mean of two lines. So errors of
  the hue cancel each other, 19.8 among them. (PAL)
- 21.3. The burst is at hue 7, in place of 8. The television sees it as 135 degrees, and all hues are turned by about
  -15 degrees against NTSC. (Palettes, PAL) In the formula of 20.4: T = -15 [calc].
- 21.4. Bits 5 and 6 of $2001 change places: in 20.3 bit 5 has the wave of 4 and bit 6 that of 12. (Registers, PAL)
  Dendy the same.
- 21.5. Levels of the 2C07: nothing measured in the pages read. With those of 19.3 and T = -15:

      $0 626262 002E98 0C11C2 3B00C2 650098 7D004E 7D0000 651900 3B3600 0C4F00 005B00 005900 00494E 000000 000000 000000
      $1 ABABAB 0064F4 353CFF 761BFF AE0AF4 CF0C8F CF231C AE4700 766F00 359000 00A100 009E1C 00888F 000000 000000 000000
      $2 FFFFFF 4AB5FF 858CFF C86AFF FF58FF FF5BE2 FF726A FF9702 C8C100 85E300 4AF502 29F26A 29DBE2 4E4E4E 000000 000000
      $3 FFFFFF B6E1FF CED1FF E9C3FF FFBCFF FFBDF4 FFC6C3 FFD59A E9E681 CEF481 B6FB9A A9FAC3 A9F0F4 B8B8B8 000000 000000
- 21.6. Lines: blank 240-269, vertical sync 270-272, blank 273-311. (PAL) The sync pulse is 25 dots from dot 277 and
  the burst 15 from 306, as on NTSC.

## 22. Border and overscan
- 22.1. NTSC: around the 256 x 240 pixels lies a border in the colour of the backdrop: 16 left (with the pulse of
  19.1), 11 right, 2 lines below, together 283 x 242. Grey and emphasis work in it. Its first pixel is always grey.
  (Rendering)
- 22.2. A television shows less than 240 lines. About 224 are usual, so 8 lines less at top and bottom; measured sets
  hide 6 to 15 lines on each side. Nintendo told its programmers to keep titles in 224 x 192. (Overscan) Many games
  show wrong colours in the outermost 8 pixels of one side, as attributes are 16 wide and the strip of 12.5 is 8.
  (Attributes)
- 22.3. PAL: the border is black and covers a part of the picture: line 0, and the left 2 and right 2 pixels of every
  line. Grey and emphasis do not touch it. What is hidden works all the same, also for the hit. (Rendering, PAL, OAM)
- 22.4. A pixel on a 4:3 television is 8/7 as wide as high on NTSC, 1.386 on PAL. (Overscan)
- 22.5. Dendy: nothing is said about its border. O16

## 23. PAL and Dendy: all differences
- 23.1. Where the three differ. (Registers, Chart, PAL, Errata)

| | NTSC 2C02 | PAL 2C07 | Dendy UA6538 |
|---|---|---|---|
| dots in a clock | 3 | 3.2 | 3 |
| lines | 262 | 312 | 312 |
| flag up, NMI | line 241, dot 1 | line 241, dot 1 | line 291, dot 1 |
| flag down | line 261, dot 1 | line 311, dot 1 | line 311, dot 1 |
| vertical blank in clocks | 2273 | 7459 | 2273 |
| dot left out in odd pictures | yes | no | no |
| bits 5, 6 of $2001 | red, green | green, red | green, red |
| a write of grey shows from (O3) | pixel N - 3 | pixel N - 1 | not said |
| border | backdrop | black, covers line 0 and 2 + 2 pixels | not said |
| OAM in the vertical blank | fades | refreshed from line 265 on (23.3) | not said |
| 14.8, 14.9 | yes | no | 14.9 is needed by programs for the 2C02 (Registers) |
| reads of $2007 during samples | spoiled | not spoiled | not said |
| writes ignored after reset | 29658 clocks | 33132 clocks | [calc] about 35341 |
- 23.2. Everything in a line, sections 7 to 13, is the same. (Rendering)
- 23.3. **The 2C07 works on OAM in the vertical blank.** From 24 lines after the NMI on, in lines 265 to 310, it
  refreshes OAM, even with rendering off. OAM then fades only with rendering off, in lines 311 and 0 to 264. The OAM
  address goes up by 1 every 2 dots, but not at dot 0. So OAM can be written only in the first 24 lines after the NMI,
  about 2557 clocks. (OAM, Registers, Chart) What a write to $2004 does later is not said; most likely the same as
  while rendering (14.5) [calc]. Where the address is after line 310: O17.
- 23.4. Dendy: after the picture come 51 idle lines, then the flag and 20 lines as on NTSC. So programs for NTSC find
  the same time in the vertical blank and the same 3 dots in a clock. (Chart)

## 24. RGB chips (Vs. System, PlayChoice-10, Famicom Titler)
- 24.1. They are not in an NES or Famicom; this is for somebody who wants the arcade games. They give red, green and
  blue with 3 bits each, out of a table of 64 entries. Value = 255 x digit / 7. (Palettes) No dot is left out (Chart).
  $2007 cannot read colours (E).
- 24.2. Grey works on the number, AND $30, so with the 2C04 it gives other colours, not greys. (Palettes)
- 24.3. Emphasis sets its colour to full strength, for the whole picture; all three bits make it white. (Registers,
  Errata)
- 24.4. The 2C05 has $2000 and $2001 exchanged (E), and bits of $2002 give a number: 2C05-02 (AND $3F) $3D, 2C05-03
  (AND $1F) $1C, 2C05-04 (AND $1F) $1B. (Registers, E) The 2C05-99 does not.
- 24.5. The tables. Three digits 0-7 for each colour: red, green, blue. 16 colours, a gap, 16 colours: first line
  $00-$1F, second $20-$3F. Palettes and E have the same digits.

      2C03, 2C05 $00  333014006326403503510420320120031040022000000000 555036027407507704700630430140040053044000000000
                 $20  777357447637707737740750660360070276077000000000 777567657757747755764772773572473276467000000000
      2C04-0001  $00  755637700447044120222704777333750503403660320777 357653310360467657764027760276000200666444707014
                 $20  003567757070077022053507000420747510407006740000 000140555031572326770630020036040111773737430473
      2C04-0002  $00  000750430572473737044567700407773747777637467040 020357510666053360200447222707003276657320000326
                 $20  403764740757036310555006507760333120027000660777 653111070630022014704140000077420770755503031444
      2C04-0003  $00  507737473555040777567120014000764320704666653467 447044503027140430630053333326000006700510747755
                 $20  637020003770111750740777360403357707036444000310 077200572757420070660222031000657773407276760022
      2C04-0004  $00  430326044660000755014630555310070003764770040572 737200027747000222510740653053447140403000473357
                 $20  503031420006407507333704022666036020111773444707 757777320700760276777467000750637567360657077120

## 25. Where the documents disagree, and what counts for us
| No. | One says | The other says | Counts |
|---|---|---|---|
| 25.1 | E: Y = $FF puts a sprite into line 0 | OAM: never a sprite in line 0, $EF-$FF hide | OAM |
| 25.2 | E: $4014 takes 512 clocks | OAM: 513 or 514 | OAM |
| 25.3 | E: bit 5 emphasises green, bit 6 brown | Registers: red, green; on PAL green, red | Registers; E fits PAL |
| 25.4 | E: the border is always black | Rendering: backdrop on NTSC, black on PAL | Rendering |
| 25.5 | E: rows and columns loaded at dot 256 of pre-render, "presumably" | Scrolling: 257, and 280-304 | Scrolling |
| 25.6 | NTSC: grey takes $x1-$xD as $x0 | Registers, E: AND $30, so $xE and $xF too | AND $30 |
| 25.7 | E: PAL shows 239 lines, 1 line before them | PAL: 240 lines, line 0 under the border | PAL |
| 25.8 | NTSC: the gap in the vertical sync lasts 32 dots (so our copy) | 254 + 23 = 277 | 23 [calc] |
| 25.9 | NTSC, PAL: first blank after the sync at 303 in some lines | 277 + 25 = 302 | 302 [calc] |
| 25.10 | Chart: 1069/16 and 1132/3 clocks in a line | 1705/16 and 341/3 from its own numbers | the latter [calc] |
| 25.11 | Evaluation: search in dots 65-256 | Priority: 65-240 | both: 10.6 |
| 25.12 | Registers: 8 bytes of OAM copied when rendering begins | Evaluation: when the search begins | O11 |
| 25.13 | Registers: a latch bit fades in 3-30 ms | a test expects 600 ms (ppu_open_bus) | O1 |
| 25.14 | NTSC: the picture begins in dot 1, one dot late | Rendering: the first pixel leaves in dot 4 | O3 |

E counts lines from the NMI on: its line 0 is our 241, its 20 the pre-render line, its 21-260 our 0-239, its 261
our 240. [calc] Its 60.0991 pictures in a second are wrong, 60.0988 follows from the clocks. The lengths of the blank
parts of a PAL line do not add up in our copy of page PAL; as all are blank, it does not matter.

## 26. Open questions, and what we do until somebody knows
"Test" names programs in `build/ext/nes-test-roms` that can settle it by running. **Settled** means: a program that was
made and checked on real consoles passes only if it is done as written here. AC is AccuracyCoin (github.com/100thCoin,
MIT); its source and its texts were read for `ppu.c`, but only for this section. "N" is the dot that comes next when
an access begins; a write works before it, what is read is taken behind it (head of `ppu.c`).

- O1. How fast do the bits of the latch fade? (4.2) We do: a bit is 0 when no access has refreshed it for about
  0.6 s, 36 pictures (PAL 30): the readme.txt of ppu_open_bus says about 600 ms, some sooner. The test itself wants
  it there after 10 ms and gone after a second.
- O2. **Settled** (AC; scanline, mmc3_test_2 4). v takes t in N + 2 after $2006. $2007 is slow: the address in N + 2,
  the byte behind N + 4, then v moves. So two accesses in neighbouring clocks overlap.
- O3. From which pixel on does a write to $2001 or a new colour show? (2.5, 9.5) Bits 3 and 4 in N + 2, **settled** by
  AC (with 3 dots two of its tests fail). Grey, bit 0, from pixel N - 3 on, two pixels before the one that is chosen in
  dot N; on PAL from pixel N - 1 on. **Settled** by the pictures of nmi_sync (demo_ntsc, demo_pal), whose line begins
  only then where the readme.txt shows it. That fits 9.5 (a pixel leaves 3 dots after it was chosen) and the two dots
  more that a latch of the 2C07 takes (PAL). Not known: emphasis (we: with grey), Dendy (we: as NTSC), bits 1 and 2
  (we: with the choice), and from which pixel on a new colour or a new v shows with rendering off (16.6; we: N + 1).
- O4. **Settled** (ppu_vbl_nmi 10, AC). What counts is rendering as it works at the beginning of dot 340 of pre-render:
  a write with N + 2 = 340 or less.
- O5. **Settled** (ppu_vbl_nmi 07 and 08, vbl_nmi_timing 6 and 7): the rule of 6.8, for $2000 as for $2002.
- O6. **Settled** (AC). Bit 6 can be read with N = X + 2 or later. Bit 5 one dot after the even dot of the comparison.
- O7. **Settled** (AC). The comparison has only 8 bits of the line, and 261 AND 255 is 5: what OAM2 has with a Y from 0
  to 5 is fetched in the pre-render line and seen in line 0. After a usual picture the sprites in it have Y from 224
  to 239, so nothing is seen. On PAL 311 AND 255 is 55 [calc].
- O8. **Settled** (mmc3_test_2 4). A12 rises in dots 261 and 325, if the flag of $2002 goes up in dot 1 and the
  processor looks at /IRQ behind the first dot of a clock. Dot 0 shows the address of a pattern: without it lines are
  counted twice when the background is at $1000. If dot 340 is left out, dot 0 still has the address of the map [calc
  from 5.4]; that fits M4.10 in facts/cartridges.md.
- O9. Writes at dot 257 (2.11), and the wrong x for one pixel (2.12). We leave them out; t and x have only the old or
  the new value. Test: none.
- O10. $2004 in dots 1-256 of the pre-render line. (14.6) We give OAM at the OAM address. The other lines are
  **settled** by AC dot by dot: 14.6 is right, and when the search is over an even dot also gives a byte of OAM2.
- O11. Damage to OAM. By the start of rendering (14.9) it is **settled** by AC: the row of 8 bytes that the OAM address
  names goes over the row whose number is the address in OAM2 at that moment, and one byte of OAM2 with it. At the
  usual start that is row 0. By $2003 (14.8): left out. Not on PAL. Huge Insect needs some of it.
- O12. **Settled** in part (AC). While rendering a read of $2007 takes what the chip has on the bus, the address is
  that of the chip; the two steps are made behind N + 4, and if the chip makes one of them in this dot, it is made
  once. A write stores nothing here; what it spoils on a console differs from one to the next.
- O13. $2007 in neighbouring clocks. (15.9) Each access counts by itself. AC and dmc_dma_during_read4 pass.
- O14. Damage to colours. (16.8) Left out. Test: none.
- O15. **Settled** (AC). While rendering is off the shift registers and the search stand still; the counters of the
  output units of the sprites go on to their X, but give no pixel. A unit counts anew only if rendering was on at dot
  339. The search goes on where it was; one that did not begin at dot 65 finds nothing.
- O16. The border of the Dendy (22.5), and its OAM in the vertical blank. A border like NTSC, no refresh. Test: none.
- O17. PAL: the OAM address after the refresh, and writes during it. (23.3) The address runs as said, writes are as in
  14.5. Test: none.
- O18. Which colours are right (20.6), and which way do the degrees of 19.8 turn in our count? We do: 20.7 with S = 0.8
  and T = -12 degrees (PAL 21.5: -15), D = 0; see `colours.c`. Test: by eye, next to a console.
- O19. The alignment at power on. (5.6, 18.2) Always the same: the program begins 30 dots after line 0, dot 0, and each
  access begins with the first dot of its clock. ppu_vbl_nmi 02 and 05 and AC pass with it.
- O20. Fading of OAM. (14.10) Left out. Test: none.
- O21. **Settled** (AC, sprite_hit_tests 02 and 11): the shift registers move at the end of dots 1-256 and 321-336, and
  the bytes of a tile come in at the end of its 8th dot. Behind the low plane comes a 0, behind the high one a 1.

## 27. Games that show a fault (Games; Scrolling for 15.6)
- 27.1. Super Mario Bros.: $3F10 is $3F00 (or the sky is black), sprite 0 hit, read buffer. Super Mario Bros. 3: 12.3.
- 27.2. Battletoads: rendering off for some lines, then a hit; each clock counts. Bee 52: bit 5 of $2002 at line 165,
  then a hit at line 207. Micro Machines: $2004 while rendering, and 16.6. Huge Insect: damage to OAM.
- 27.3. G.I. Joe, Mickey in Letterland: fetches for sprites while the sprites are off. Daydreamin' Davey, Rollerblade
  Racer: sprites shown while the background is off.
- 27.4. Wizards and Warriors 3 changes patterns after the sprites were drawn, so each line needs the memory of its own
  time. StarTropics, Crystalis, Fire Hawk, Super Off Road and others change colours in the picture.
- 27.5. Young Indiana Jones Chronicles, Burai Fighter: 15.6. Balloon Fight, Mario Bros.: reads of the map through
  $2007.
- 27.6. Castlevania II, Felix the Cat, Gimmick!, Gremlins 2, Ninja Gaiden 1-3, The Legend of Zelda hide sprites on
  purpose with the limit of 8.
