# Facts: cartridges and files

What is in a game's file, and what a cartridge does on the bus: program, bank registers, battery memory, serial memory;
for the Genesis, the Master System and the Game Gear. In our own words, for writing `cart.c` from. No source of an
emulator was read for it.

It answers O5, O13, O18, O23 of `machine.md` and Open 10 and 11 of `sms.md`, as far as our documents do. Sega's own
papers about the head (8), battery memory (9) and the registers FFFC-FFFF (2) stay in those two sheets; here is what
came later, and what follows from all of it together.

## 0. Marks and sources

| Mark | Meaning |
|---|---|
| S | Sega's manual says it |
| M | somebody measured or saw it on a console or a real cartridge, and the source says so |
| W | somebody who works with the hardware writes it; how he knows is not said. A belief, mostly a good one |
| G | general knowledge, none of our documents has it: **needs a source** |
| C | computed or concluded here, from the facts named |
| D | our decision for the simple version; not a fact about a console |
| O | our own look into the file of a game: its head, or what its program does. True for that game |
| B | how the present core (`cores/picodrive`) behaves, seen from outside with cartridges of our own (`test/present_cart.py`). No proof for a console; it matters where both have to understand the same files |

Nothing in this sheet was read from a photograph of a chip.

| Short | Document |
|---|---|
| MF n | `machine.md`, fact n. SF n: `sms.md`, fact n; "SF part 14" is a heading there |
| PS | Sik, Plutiedev, "Saving progress with SRAM" (`pl-saving-sram.txt`) |
| PB | Sik, Plutiedev, "Going beyond 4MB" (`pl-beyond-4mb.txt`) |
| PH | Sik, Plutiedev, "ROM header reference" (`pl-rom-header.txt`), partly by Iwis |
| PL | Sik, Plutiedev, "Sonic & Knuckles Lock-on" (`pl-lockon.txt`) |
| PA | Sik, Plutiedev, "$A130xx area usage" (`pl-a130xx-usage.txt`) |
| PC | Sik, Plutiedev, "Cartridge slot" (`pl-cartridge-slot.txt`) |
| PP | Sik, Plutiedev, "Padding the ROM", and "Unpadded ROMs" in "Hardware issues" (`pl-rom-padding.txt`, `pl-hardware-issues.txt`) |
| EE | Eke, SpritesMind p=2447 and p=2369, "EEPROM games...", 2007: the table of games with their chips and wires (report `web-pad-eeprom.txt`). Eke is also the author of an emulator; this is his post about the cartridges, no program was read |
| 8B | 8bitwizard, the same thread: the three protocols, his own list of games |
| SK | Sik, SpritesMind p=34997, "EEPROM mapping for homebrew" (same report) |
| HW | HardWareMan, SpritesMind p=13670 (same report) |
| T28 | Sega, Genesis Technical Bulletin 28, January 31, 1994, in `gen-software.txt` |
| SMM | SMS Power, "Mappers" (reports `web-sms.txt`, `web-sms2.txt`) |
| SMC | SMS Power, "SMSPagingChips" (`web-sms2.txt`) |
| SMH | SMS Power, "ROMHeader" (`web-sms2.txt`) |
| CM | Charles MacDonald, SMS/GG hardware notes, 2002 (`web-sms.txt`) |

Addresses are hexadecimal. "Lane": the upper (even addresses) or the lower half (odd addresses) of the 16 data lines.

---

## 1. Files

| No. | | Fact | Source |
|---|---|---|---|
| 1.1 | C | `.bin`, `.gen`, `.md`: the bytes as the 68000 sees them from 000000 on. The three free games are so: stack, start address, `SEGA` at 100 | MF 8, files |
| 1.2 | G | Some old files have 512 bytes from a copier in front; the size is then a multiple of 1024 and 512 more | |
| 1.3 | G, O | `.smd`: 512 bytes in front, then blocks of 16 KB; in each block first the 8 KB of the odd addresses, then the 8 KB of the even ones. In the 512 bytes: byte 0 the number of blocks, byte 8 is AA, byte 9 BB. (O: a file of Sonic 3 is so, with 80, 3, AA, BB, 6 at 0, 1, 8, 9, 10; put in this order its checksum is the one in its head) | PP names the format, not its order |
| 1.4 | D | (B: the present core knows interleaved files, but not 512 bytes in front of a plain one.) How `cart.c` tells: with `SEGA` at 100 (or 101, some heads begin with a space: G) the file is as it is, whatever its size. Otherwise the same is looked for behind 512 bytes, plain and interleaved. If it is nowhere: a size as in 1.2 means a copier, with AA BB an interleaved one, all others are as they are | |
| 1.5 | W | Files that are not padded to a round size are mistaken for `.smd` by some programs, because their size fits 1.2 by chance. (C: so 1.4 looks at the head first) | PP |
| 1.6 | C | A start address that is odd, or not in 000000-3FFFFF, stops the 68000 at once: such a file is refused | MF 11.1 |
| 1.7 | D | Refused, too: less than 512 bytes (there is no head), more than 16 MB (Genesis) or 4 MB (the small machines) | |
| 1.8 | O, D | **Files with a part missing.** Some are shorter than their head says and show a black picture, without a word. That the head names more than there is proves nothing: some new games have a head that was never filled in, and run. So a file is refused as cut only if the program itself looks for things in the missing part: the head's last address (1A4) is behind the file, and LEA or MOVEA.L # names an address between the end of the file and that one at least 16 times. Of some 40 files that were tried this is so for one: Road Rash, 512 KB, the head says 768 KB, more than 40 such places, all of them behind 512 KB (two new games with a wrong head have none). Addresses from 200000 on do not count: they may mean battery memory | |
| 1.9 | O | What the head cannot tell: a cut file whose head was corrected to its length. The Ninja Gaiden that was tried has 256 KB and says so; its checksum is wrong, but that is true for good files, too (Earthworm Jim 2), and only 5 places name something behind the end. It is loaded and shows nothing, as in the present core | |

## 2. The program on the bus

| No. | | Fact | Source |
|---|---|---|---|
| 2.1 | W | The cartridge is chosen (CE_0) for 000000-3FFFFF and by /TIME for A13000-A130FF. 400000-7FFFFF is the other slot (Mega CD). In 800000-9FFFFF nobody answers and the 68000 stops for good. (D: from 400000 on a read gives what was last on the bus) | PC |
| 2.2 | W | A program smaller than the space repeats: Sonic 2 (1 MB) is seen again at 200000, and so are its head and that of every game up to 2 MB | PL |
| 2.3 | C | It repeats because the upper address lines are not connected, so a chip of 2^n bytes repeats every 2^n. A size that is no power of two needs several chips; the simplest circuit gives the largest one the address line above it and the rest what is left. 3 MB: 300000 shows 200000 again. 1.5 MB: 180000 shows 100000, and 200000 shows 0. How these cartridges are really wired is not described. (B: there is 0 behind the end; no game was seen that cares) | 2.2 |
| 2.4 | S | Free places in a ROM are FF. (D: a file that is no multiple of 64 KB is filled up to one with FF; for the small machines 8 KB) | MF 8.1 |
| 2.5 | W | Bank registers ("Sega mapper"), bytes at odd addresses: A130F3 for 080000-0FFFFF, F5 for 100000, F7 180000, F9 200000, FB 280000, FD 300000, FF 380000. The value is the number of a piece of 512 KB in the ROM. 000000-07FFFF always shows piece 0 | PB, PA |
| 2.6 | D | At the start piece n lies in place n. PB lets a game write 1 to 7 itself "when the game starts", so the source does not say what is there before | PB |
| 2.7 | W | Only one game that was sold has them (Super Street Fighter II, 5 MB). New ones say `SEGA SSF` at 100. (D: so they are there if the ROM is larger than 4 MB or the head says that. More pieces than the ROM has: 2.3) | PB, PH |

## 3. The head

The table of its fields is in `machine.md` 8. New:

| No. | | Fact | Source |
|---|---|---|---|
| 3.1 | W | Kinds of system at 100: `SEGA MEGA DRIVE`, `SEGA GENESIS`; `SEGA 32X`; `SEGA PICO`; `SEGA SSF`, `SEGA EVERDRIVE`, `SEGA MEGAWIFI` for flash cartridges; `SEGA TERA68K`, `SEGA TERA286`. Machines with TMSS look for `SEGA` and for nothing else in the head | PH |
| 3.2 | W | Product number at 180: two letters, a space, 8 places for the number, `-`, 2 places for the revision. (C: T-81406 can stand as `T-081406` or `T-81406 `, so compare the number, not the text) | PH, EE |
| 3.3 | W | Devices at 190, one letter each, settles O24: J 3 buttons, 6 six buttons, 0 Master System pad, A analog stick, 4 multitap, G light gun, L Activator, M mouse, B track ball, T tablet, V paddle, K keyboard, R RS-232, P printer, C CD, F floppy, D download (?) | PH |
| 3.4 | W | Countries: 3 places at 1F0, not 16. In a few games the spaces are in front or between: look at all three | PH |
| 3.5 | W | New style, one hexadecimal digit: as MF 8.6. Bit 0 Japan 60 Hz, 1 Japan 50 Hz (no such machine), 2 overseas 60 Hz, 3 overseas 50 Hz | PH |
| 3.6 | W | `E` alone means Europe. As a digit it would name the machine that does not exist, so nobody uses it | Iwis in PH |
| 3.7 | D | The machine for a game: America if it may run there, else Japan, else Europe (50 Hz). No sign that we know, or no head: America. Never a machine that the head does not name, even if that one would be faster or speak English: Golden Axe III (Japan) looks at A10001 and stops with a message on an American machine (O) | |
| 3.8 | S, C | Sega defined the letter 6 on January 31, 1994, so games before that cannot have it, though the pad was there in 1993 (G) and games for it too. (O: but Street Fighter II' Special Champion Edition, head of August 1993, has it: the bulletin wrote down what was done already.) (D: a pad with six buttons if the letter is there or the year at 118 is 1993 or later. Older games cannot use the buttons, and a few read the pad so often that they break with it, as PP "Backwards compatibility" says) | T28, PP |

**3.7 in full**: what `countries()` makes of the three places. 60 means 60 pictures a second. Beside it the present core
(B), where it differs.

| Head | Machine | A10001, upper two bits | There |
|---|---|---|---|
| `U`, `JU`, `UE`, `JUE`, in any order, with spaces, or small letters | America, 60 | 10 | |
| `J` | Japan, 60 | 00 | |
| `E` | Europe, 50 | 11 | |
| `JE`, `EJ`, `J E`; `JAPAN` | Japan, 60 | 00 | Europe, 50. (D: a game for both was mostly made in Japan, for 60) |
| `EUROPE`: E, U, R; `USA` | America, 60 | 10 | |
| a digit alone: 4 to 7, C, D, F | America, 60 | 10 | |
| 1, 3 | Japan, 60 | 00 | |
| 9, B | Japan, 60 | 00 | Europe, 50 |
| 8, A | Europe, 50 | 11 | |
| 2: the machine that does not exist | Japan, 50 | 01 | |
| a digit beside a letter, `4E`: only the letter counts | Europe, 50 | 11 | America |
| nothing, FF, other signs; no `SEGA` at 100 | America, 60 | 10 | |

## 4. Battery memory of the Genesis

| No. | | Fact | Source |
|---|---|---|---|
| 4.1 | S, W | The entry at 1B0: `RA`, kind, 20, first and last address. Both documents agree | MF 8.2, PH |
| 4.2 | S, W | Kinds: E0 both lanes, F0 even, F8 odd addresses, all with a battery; A0, B0, B8 the same without. (D: for the save file that makes no difference, 10.3) | MF 8.3, PH |
| 4.3 | C | A memory on one lane has (last - first) / 2 + 1 bytes; it does not matter if the first address is given one too low (200000 with F8, as the SGDK sample has it) | MF 9.4 |
| 4.4 | W | An EEPROM has kind E8, then 40, and the addresses where it is reached. Known heads have 200001-200001 or 200000-200001. (D: an entry that covers a single word is an EEPROM, whatever its kind) | PH, EE |
| 4.5 | D | Entries that cannot be right. Addresses outside 200000-3FFFFF, or the first behind the last: 200000-20FFFF is taken, the range that PS gives as usual. A kind that is none of 4.2: odd bytes if the first address is odd, else both, with a battery. More than 64 KB: the first 64 KB (no game is known; 10.5) | |
| 4.6 | D, O | No entry at all. The program is searched for the address of the switch, A130F1 (or F0), as a long word; and in ROMs up to 2 MB, where 200000-20FFFF belongs to nobody else, for instructions that go there: LEA or MOVEA.L # once, or MOVE.B from or to it three times. If they are found, there are 64 KB at 200000-20FFFF, both lanes. The numbers come from games: eight with an entry were tried without it, each has at least 4 LEA or MOVEA; four that have no memory (After Burner II, Battletoads, Golden Axe II, Road Rash 3) have MOVE.B once or twice, by chance, in pictures and sound, and no LEA. (B: the present core gives 16 KB at 200000-203FFF to every game without an entry.) Why at loading and not at the first write: whoever keeps the save files asks for the size once, before the first instruction | PS |
| 4.7 | W, S | The switch A130F1: bit 0 = 1 shows the memory, 0 the program in the same place. It covers "the upper 2 MB of the cartridge". Bit 1 protects against writing: that is Sega's development board (MF 9.6), for games that were sold nobody says it. The address is the odd one: "byte accesses" to A130F1. (B: in the present core it does not protect. A game that was sold and sets it is not known.) (D: the memory lies over the program only within the addresses of the entry; beside them the program stays. At the start it is off. Bit 1 protects) | PS, PL, MF 9.6 |
| 4.8 | W | Games up to 2 MB do not need the switch. (D: so where the program does not reach, the memory is always there and the register does nothing. This is right for cartridges that have no register, and for games that switch before each use. B: the present core hides the memory of small games, too, when they write 0) | PS |
| 4.9 | S | A new one holds mostly FF. (D: all FF. It is filled when the first power on follows a loading, not at the reset button: later it holds the player's save) | MF 9.2 |
| 4.10 | D | The lane without a chip gives what was last on the bus, `md.open_bus`. No source; a program that reads bytes cannot tell | |
| 4.11 | W | First and last byte of the memory are lost most easily, as Sega says, too | PS, MF 9.3 |

## 5. EEPROM

Small serial memories with two wires, clock (SCL) and data (SDA). All games that were sold use chips of the 24Cxx kind;
93Cxx is only in new games (8B).

| No. | | Fact | Source |
|---|---|---|---|
| 5.1 | W | Three protocols. Mode 1 (X24C01): one byte with 7 bits of address and the direction, no device. Mode 2 (24C01 to 24C16): a byte with the device and the direction, then 8 bits of address. Mode 3 (24C32 and up): the same, then 16 bits of address | 8B; HW for the X24C01 |
| 5.2 | G | The wires (the usual rules of this bus, from the data sheets of such chips; none is among our documents). SDA may move while SCL is low. If SDA falls while SCL is high, that is a start, also in the middle of something; if it rises, a stop. A bit counts when SCL goes up, the highest bit comes first. With the ninth clock whoever listened pulls SDA down: acknowledged. A reading program that does not acknowledge gets no more bytes. (D: if one write of the program moves both lines, the clock counts, and it is no start or stop) | |
| 5.3 | W, G | Mode 1: address in bits 7-1, bit 0 = 1 for reading; the data follow at once | 8B; the direction bit: G |
| 5.4 | G | Modes 2 and 3: the upper four bits of the first byte are 1010, then three bits, then the direction. To read from an address: write it, then a new start and the first byte again with bit 0 = 1. Who calls another device gets no acknowledge | |
| 5.5 | W | Mode 2: the three bits are address bits 10-8 in chips with more than 256 bytes. (D: small chips ignore them) | 8B |
| 5.6 | G | Writing: bytes follow one after the other; the address counts only inside a page and goes round there. Reading: it counts through the whole memory and begins again at 0. The counter stays where it was for a read without an address | |
| 5.7 | W | Chips: X24C01 128 bytes, page 4; 24C02 256, 4; 24C08 1024, 16; 24C16 2048, 8 or 16; 24C64 8192, 8 in the table, 32 in Eke's text; 8B names the 24C65 for the same games, 64 in Eke's text. 8B: the page hardly matters in practice. (D: where the numbers differ the larger one, 16 and 64: a program that writes less at once cannot tell, one that writes more would be spoilt by the smaller one) | EE, 8B |
| 5.8 | W | Wires, table below | EE, SK for the one of Sega |
| 5.9 | W | Games, table below | EE |
| 5.10 | D | A head with an EEPROM (4.4) that is not in the table: first address odd: Sega's wires and X24C01; even: Acclaim's and 24C02. By this rule Sega's own games and Megaman need no list. Of Acclaim's games with a head it is right for NFL Quarterback Club only: hence the list | |
| 5.11 | D | If the program lies in the same place (NBA Jam TE has 3 MB: G), A130F1 bit 0 switches between them as in 4.7, provided that the program names that register; otherwise the EEPROM hides its one word of the program. Writes go to the EEPROM in any case. No source | |
| 5.12 | W | Micro Machines 2 wants to find the text `PETETEST01234567`, over and over, in a new EEPROM; without it the memory is not set up correctly | EE |
| 5.13 | G | After a stop a chip writes for some milliseconds and does not answer meanwhile. (D: here it is never busy, and each byte is kept at once) | |

| Wires | Program writes SDA | SCL | reads SDA |
|---|---|---|---|
| Sega, Capcom | 200001 bit 0 | 200001 bit 1 | 200001 bit 0 |
| Acclaim | 200001 bit 0 | 200000 bit 0 | 200001 bit 0 |
| NBA Jam | 200000 bit 0 | 200000 bit 1 | 200000 bit 1 |
| Electronic Arts | 200000 bit 7 | 200000 bit 6 | 200000 bit 7 |
| Codemasters | 300000 bit 0 | 300000 bit 1 | 380001 bit 7 |

- **Words.** A bit n of the even address is bit 8 + n of the word; EE says so for Electronic Arts (15 and 14).
- **NBA Jam.** SCL and the reading of SDA are both bit 1. The report calls it "possibly a transcription error". It is none
  (C): SCL is only written, and that SDA only read, so they never meet. And 8B gives the same three lines from his own
  work: "SDA read on D1, SDA write on D0, SCL write on D1" (he names Accolade; no serial game of Accolade is listed, so
  Acclaim must be meant).
- **NBA Jam, which half?** The table says 200000, the head of the game 200001-200001. A 68000 that writes a byte puts it
  on both halves of the bus (MF 2.5), so a board that does not look at the lane hears both. (D: for NBA Jam and
  Codemasters a byte counts at the even and at the odd address, and of a word the lower half; for NBA Jam SDA is read
  in both halves. This works for each way the game may do it.)
- **What a program reads** (D): while the chip gives a bit, the chip alone; otherwise both have to be high, as two that
  can only pull down share a wire.

| Game | Number or checksum | Head | Chip | Wires |
|---|---|---|---|---|
| NBA Jam; the same in Japan | T-081326; T-81033 | 200001-200001 | 24C02 | NBA Jam |
| NBA Jam Tournament Edition; Blockbuster World Video Game Championship II | T-81406 | none | 24C02 | Acclaim |
| NFL Quarterback Club | T-081276 | 200000-200001 | 24C02 | Acclaim |
| NFL Quarterback Club 96 | T-081586 | 200000-200001 | 24C16 | Acclaim |
| College Slam | T-81576 | 200001-200001 | 24C64/65 | Acclaim |
| Frank Thomas Big Hurt Baseball | T-81476 | 200000-200001 | 24C64/65 | Acclaim |
| Megaman - The Wily Wars; one version of Rockman Mega World | T-12046; T-12053, checksum EA80 | 200001-200001 | X24C01 | Sega |
| Evander Holyfield's Boxing | MK-1215 | 200001-200001 | X24C01 | Sega |
| Greatest Heavyweights of the Ring | MK-1228, G-5538, PR-1993 | 200001-200001 | X24C01 | Sega |
| Wonder Boy in Monster World, Wonder Boy V | G-4060 | 200001-200001 | X24C01 | Sega |
| NHLPA Hockey 93 | T-50396 | none | X24C01 | Electronic Arts |
| Rings of Power | T-50176 | none | X24C01 | Electronic Arts |
| Micro Machines 2 | T-120096 | none | 24C08 | Codemasters |
| Micro Machines Military | checksum 168B or CEE0 | none | 24C08 | Codemasters |
| Micro Machines Turbo Tournament 96 | checksum 165E or 2C41 | none | 24C16 | Codemasters |

"None" is "header KO" in EE: missing or wrong. The other Rockman Mega World has battery memory at 200000-203FFF. Revision
00 of NBA Jam TE has a fault in its own program and cannot save, 01 can (more below). The checksums are taken to be the ones in the
head, at 18E (C). An entry for real battery memory goes before this table (D).

**What the program of NBA Jam TE does** (O, revision 00, read and run): data at 200001 bit 0, clock at 200000 bit 0, first
byte A0 or A1, 8 bits of address, 4 bytes at once, and after each write it asks up to 80 times until the chip answers. So
the wires of Acclaim, a chip of mode 2 with pages of 4 and the device 1010 are right for it. It never names A130F1. Before
all this it looks 256 times whether the line goes down and up, and stops for good if not: against copies. With a new
memory it writes all of it, and here is the fault: it divides a number of 32 bits whose upper half it has not set, so
its last write goes on for 27,200 bytes, round and round, some 4 seconds of black picture. Then the game goes on. On a
console it must be the same (C). In the present core these wires do not work (B), and it never comes to that.

## 6. Odd cartridges of the Genesis

| No. | | Fact | Source |
|---|---|---|---|
| 6.1 | W | Who uses A130xx: 00-0F Pier Solar's own board; C0-CF Mega Wifi; D0-E7 Mega Everdrive; EC-EF the 32X shows its name; F0-FF Sega's registers | PA |
| 6.2 | W, D | J-Cart (Codemasters): two more sockets for pads in the cartridge. EE shows that 380001 is read there. (D: a ROM up to 2 MB is one if it has the wires of Codemasters, or if an instruction as in 4.6 goes to 380000-38FFFF, where such a ROM has nothing of its own. 380000-3FFFFF reads "nothing pressed", bits 6-0 and 14-8 as 1. How TH is written and which half is which pad: open) | EE |
| 6.3 | W | Sonic & Knuckles: 2 MB at 000000. At 200000-3FFFFF the upper 2 MB of the cartridge on top show up. The game looks for a head there to see if there is one. (C: alone it must not repeat, 2.2, or it would find its own head; nothing answers) | PL |
| 6.4 | W | A130F1 goes to the cartridge on top as well. So Sonic 3 shows its memory with bit 0 = 1. (C: what kind of memory stands in the head of the upper game, at 2001B0 of a file with both. Sonic & Knuckles itself has none) | PL |
| 6.5 | W | For Sonic 2 there is a second ROM of 256 KB in Sonic & Knuckles. Bit 0 = 1 shows it at 300000-3FFFFF, four times; bit 0 = 0 shows the cartridge on top there. (C: a file with all three has 2 MB, 1 MB, 256 KB: 340000 bytes) | PL |
| 6.6 | W, G | Virtua Racing has a processor of its own (SVP) with registers in A15000-A15FFF. (D: refused; found by its name in the head, G) | PC |
| 6.7 | W | 32X and Pico are other machines; the head names them (3.1). (D: refused) | PH |

(D: Sonic & Knuckles is found by its name at 120 or 150: G.)

## 7. Files of Master System and Game Gear

| No. | | Fact | Source |
|---|---|---|---|
| 7.1 | G | Some old files have 512 bytes of a copier in front. (D: taken off if the size is a multiple of 8 KB and 512 more) | |
| 7.2 | W | Head of 16 bytes at 7FF0; also looked for at 3FF0 and 1FF0, but no known game uses these. 0-7 `TMR SEGA`; 8-9 nothing; 10-11 checksum, lower byte first; 12-13 and upper half of 14 product number; lower half of 14 version; 15 below | SMH |
| 7.3 | W | Upper half of byte 15: 3 Master System Japan, 4 Master System export, 5 Game Gear Japan, 6 Game Gear export, 7 Game Gear international | SMH |
| 7.4 | W | The start programs of the export Master System and of the Game Gear refuse a game without `TMR SEGA`; the export Master System also one with another digit than 4. (C: a Master System game without a head was never sold outside Japan and Korea: Japan. D: Game Gear without a head: overseas, because its first machines have no start program: G. D: only a file of more than 64 KB, or one whose head says Japan, gets the first picture chip: `sms.md` 7.14, Open 26) | SMH |
| 7.5 | W | Lower half of byte 15: size, A 8 KB, B 16, C 32, D 48, E 64, F 128, 0 256, 1 512, 2 1024. Often wrong, mostly too small. The checksum goes over 0000-7FEF and from 8000 on, not over the head. Many Japanese and Game Gear games have a wrong one. (D: both are not looked at) | SMH |
| 7.6 | D | Nothing in the head says 50 Hz: always 60 | SMH |
| 7.7 | W | Neither the head nor anything else in the file names the board | SMM |

## 8. Boards of Master System and Game Gear

| No. | | Fact | Source |
|---|---|---|---|
| 8.1 | W | Small games (32 KB) have no registers. (D: up to 48 KB, they fill 0000-BFFF. Such a program uses FFFC-FFFF as ordinary memory; but see 9.1. B: the present core has registers and memory for these, too) | SMM, SF 2.9 |
| 8.2 | S, W | Sega: 0000-03FF is always the start of the ROM, 0400-3FFF the rest of the chosen bank | SF 2, SMM |
| 8.3 | S, W | FFFD, FFFE, FFFF choose the bank of 16 KB at 0000, 4000, 8000. At the start 0, 1, 2 for one of Sega's chips (315-5235); undefined for others, whose games set them. Bits for which the ROM has no address line do nothing. Writing the same memory at DFFC-DFFF does not reach the registers (settles SF 2.3) | SMM, SMC |
| 8.4 | S | FFFC bits 1-0 add 0, 8, 16, 24 to a bank when it is written the next time (SF 2.6, 2.7). SMM has +18, +10, +8 (hexadecimal) for 1, 2, 3, seen on one chip of 512 KB; for 2 that is the same, for 1 and 3 the other way round. No known game uses it. (D: Sega's manuals, two against one, one of them with a drawing. B: the present core ignores these bits) | SF, SMM |
| 8.5 | S, W | FFFC bit 3 shows memory of the cartridge at 8000-BFFF, over the ROM; bit 2 chooses one of two banks of 16 KB. Most games with memory have 8 KB, seen four times in the two. (D: 32 KB, each address has its own byte: a program that fits in 8 KB cannot tell) | SMM |
| 8.6 | D | Which games have memory, and which of them a battery, is in no document. So all have 32 KB whose program contains the address FFFC somewhere (bytes FC FF); a game that never writes there leaves no save file | |
| 8.7 | W | Codemasters: a write to 0000-3FFF, 4000-7FFF, 8000-BFFF chooses the bank there. Start 0, 1, 0. No fixed first KB, and nothing at FFFC-FFFF. CM knows only the last of the three; SMM is newer and says more: taken. (B: the present core begins with bank 2 at 8000, and only writes to 0000, 4000 and 8000 themselves count) | SMM, CM |
| 8.8 | W | Ernie Els Golf has 8 KB of memory: bit 7 of a write to 4000 shows it at A000-BFFF. (D: each game on this board has it. While it is shown, writes there go to it and not to the register. Whether it has a battery is not said) | SMM |
| 8.9 | W | "Korean": banks 0 and 1 fixed; a write to A000 chooses the bank at 8000. Run! Dodgeball King. (D: that address alone; bank 2 at the start) | SMM |
| 8.10 | W | "MSX": banks of 8 KB. Write to 0000: at 8000; 0001: at A000; 0002: at 4000; 0003: at 6000. 0000-3FFF is fixed: the first 16 KB, but in Nemesis the last 8 KB of the ROM at 0000 and the 8 KB before them at 2000. (D: at the start bank n of 8 KB at n x 2000) | SMM |
| 8.11 | W | Janggun-ui Adeul: 16 KB fixed at 0000. Writes to 4000, 6000, 8000, A000 choose 8 KB there; FFFE and FFFF choose 16 KB at 4000 and 8000. (D: start as in 8.10; only these addresses) | SMM |
| 8.12 | W | The same board: bit 6 of what is written to FFFE or FFFF makes the ROM read with its bits in reverse order: C0 reads as 03. (D: for the 16 KB of that register, until it is written again; a write to 4000 to A000 leaves it) | SMM |
| 8.13 | W | FFF8-FFFB: 3-D glasses, no matter of the cartridge | SMM, CM |
| 8.14 | W | Sega's chips have 3, 5 or 6 bits for a bank (128 KB, 512 KB, 1 MB) | SMM, SMC |
| 8.15 | S | FFFC bit 4 shows the memory at C000 as well; bit 7 is for developers. No known game uses them. (D: ignored) | SF 2, SMM |

## 9. Which board is it?

The file does not say it (7.7), so `cart.c` looks at the program (all D). The instruction `LD (nn),A` is the byte 32 and
the address, lower half first (Zilog, Z80 CPU User Manual). Counted is how often each address occurs in one; FFFC to
FFFF together are "Sega's".

| No. | Rule, the first one that fits |
|---|---|
| 9.1 | 48 KB or less: no registers, unless the program writes to FFFC in this way: then Sega's, because nothing else switches battery memory on. The cartridges of `tools/pr-carts.py` are made so |
| 9.2 | The words at 7FE6 and 7FE8 (lower byte first) give 10000 together: Codemasters. Their games have a head of their own there, the sum of the ROM and what is missing to 10000 (G) |
| 9.4 | 4000, 6000, 8000 and A000 all occur: Janggun |
| 9.5 | 0001, 0002 and 0003 all occur, together more often than Sega's: MSX. The ROM begins with `AB`, as MSX cartridges do (G), and its last 8 KB do not: the variant of Nemesis |
| 9.6 | A000 more often than Sega's, and not less often than 8000: Korean |
| 9.7 | 8000 more often than Sega's: Codemasters |
| 9.8 | Everything else: Sega. About 99 % of all games (SMM) |

9.3: a game with battery memory writes to 8000-BFFF, too, but each time it switches the memory on and off at FFFC, which
counts for Sega.

## 10. Save files

**The format of the files.** A save file is the memory of the cartridge as `retro_get_memory_data(RETRO_MEMORY_SAVE_RAM)`
gives it, byte after byte, without a head. (The player puts it into a container of its own, `docs/design.md` 6.6.) People
have files that the present core has written, so its layout is taken wherever it is only a question of packing.
`test/present_cart.py` sends files from one core through the other and back; `test/cart.c` looks at each byte.

| No. | | Fact |
|---|---|---|
| 10.1 | B, D | **Genesis: one byte for every address**, from the first address of the entry, made even, to the last one, made odd. So 200001-203FFF with F8 gives 16,384 bytes, not 8,192: byte n is address 200000 + n. On the lane without a chip the bytes mean nothing; they stay as they were in the file (new: FF here, 00 there) and nobody should compare them |
| 10.2 | B, D | **Lengths**, table below. They do not change while a game runs. (B: the present core says 0 after the first picture until the game has written something) |
| 10.3 | D | All memory counts as if it had a battery, also with the kinds A0, B0, B8 (4.2): a needless file is better than a lost save (`docs/design.md` 6.6), heads are often wrong, and the present core does the same. The file is only written if the game has changed something. `cart.battery` is 0 only if there is no memory |
| 10.4 | B, D | **EEPROM: the bytes of the chip**, byte n is its address n. With the wires of Sega (X24C01) the first 128 bytes are the same in both. The other wires of 5.8 do not work in the present core: its files for these games hold nothing, or what the program sent to the two lines |
| 10.5 | O | **A file of another length** is no harm: the player (`player/saves.c`) copies as many bytes as both have and leaves the rest new. But its container takes at most 64 KB for the Genesis (32 KB for the small machines), or what the core offers if that is more: a file of more than 64 KB, which the present core writes for a head that names more, would not be read here. No game with such a head is known |

| Cartridge | Here | Present core |
|---|---|---|
| Genesis, entry in the head | as the entry says, at most 65,536 | as the entry says |
| Genesis, no entry, the program speaks of memory (4.6); an entry that cannot be right (4.5) | 65,536, from 200000 | 16,384, from 200000 |
| Genesis, no entry, nothing speaks of memory | none | 16,384 that nobody writes |
| EEPROM (5.7) | 128, 256, 1,024, 2,048 or 8,192 | 8,192 if the head has E8 40; 2 if it has another kind for the one word; without an entry 16,384 |
| Sonic & Knuckles with a cartridge on top | the entry of that one (6.4): Sonic 3 1,024 | 16,384, from 200000: the first 1,024 are the same |
| Master System, Game Gear, more than 48 KB | 32,768: bank 0 of FFFC bit 2, then bank 1; byte n of a bank is 8000 + n | the same |
| the same, up to 48 KB | none (8.1); the same if the program writes to FFFC (9.1) | 32,768 |
| Codemasters (8.8) | 8,192: A000 + n | 32,768 that nobody writes |

---

## 11. Open

Sorted by how many games need it. Kind of source as in `machine.md`.

1. **The save file**: settled, 10. Left: files of games for which the present core has other memory than the cartridge
   (EEPROM of Acclaim, Electronic Arts, Codemasters); they hold no save in it, so nothing is lost.
2. **Wrong and missing heads** (4.5, 4.6). Our documents name no game except those with EEPROM; the
   rule of 4.6 was tried with eight games. Also the contrary: games
   that look whether there is memory where the original has none, against copiers; with 4.6 they would find some. Answer:
   a list on SpritesMind or Sonic Retro.
3. **EEPROM behind the program** (5.11): what makes College Slam switch (NBA Jam TE does not: it never names A130F1, and
   in 3000 pictures it read nothing but 200000 between that and 2000FF, O). Write protection and the time a
   chip is busy. Data sheets of 24C01-24C65 for 5.2 to 5.6.
4. **Other games with an EEPROM.** 8B lists Pete Sampras Tennis (24C02; EE saw no access in it) and boards of Accolade
   with parallel EEPROM 28C16 (Barkley Shut Up and Jam 2, Unnecessary Roughness 95), whose address nobody says; if their
   heads have an ordinary entry, they work as battery memory.
5. **Which Master System and Game Gear games have memory**, how much, which have a battery (8.6); is there one in Ernie Els
   Golf (8.8).
6. **93C46 in Game Gear games** (baseball). The documents name the chip and not its wires, so these games run without a
   save. Expected (G): at 8000, switched by FFFC. Wanted: SMS Power, 93c46doc.zip and the page about these games.
7. **J-Cart** (6.2): where TH is written, which half is which pad, which other games have it.
8. **The bank registers at the start** (2.6), and whether the reset button changes them. A game that starts sets them.
9. **Chips of a size that is no power of two** (2.3) and what lies behind them. No game is known to depend on it.
10. **The head of Codemasters** (9.2): general knowledge, easy to check with one file.
11. **The other half of an 8-bit memory** (4.10) and the other bits beside an EEPROM.
12. **The start banks of the Korean boards** (8.9 to 8.11), other Korean boards, cartridges with several games.
13. **50 Hz for the small machines** (7.6): European games that run too fast at 60 Hz can only be known by a list.
14. **Cartridges without a licence** (from general knowledge, needs a source): some Genesis games of small makers have a
    board of their own, with registers for the program or a value that the program asks for to see that it is no copy.
    No document here names one of them. They get the plain board and stop, or show their warning. Wanted: a list of
    these boards with their addresses, written from the cartridges.
