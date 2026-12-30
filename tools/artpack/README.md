# tools/artpack: title databases and box-art packs

`build.sh` builds, into `$OUT/artpack/` (never into the repo):

| output | on the card | contents |
|---|---|---|
| `titles/<sys>.db` | `/system/titles/<sys>.db` (main card, `mksd.sh`) | ROM CRC-32 and file name -> No-Intro game name |
| `art/<sys>.pak` | `/system/art/<sys>.pak` (optional `Frog2000-artpack.zip`) | box art (else title screen) pre-scaled to the launcher's 144x192 art slot |
| `licenses/` | `/system/licenses/` | CC-BY-SA 4.0 text, attribution for both |

`<sys>` is `gb gbc gba nes snes genesis sms gg pce`.  The launcher works without any
of them (`launcher/ident.c`): no database = file-name titles, no
pack = user art only.

## Sources and licences

* Titles: No-Intro DATs from
  [libretro-database](https://github.com/libretro/libretro-database)
  `metadat/no-intro/`, pinned commit in `artpack.py` (`DB_REF`).
  CC-BY-SA 4.0; the `.db` files are an adaptation under the same licence,
  and the licence text and attribution ship next to them.
* Art: [libretro-thumbnails](https://github.com/libretro-thumbnails),
  one pinned commit per system (`SYSTEMS` in `artpack.py`).  The file
  listing comes from a blob-less shallow git clone; the images from
  raw.githubusercontent.com.  Lookup per DB game (`match_thumbs` in
  `artpack.py`), first hit wins:
  1. `Named_Boxarts/<n>.png` for `<n>` = the game name, then each ROM
     name stem (the DAT's ROM file name without its extension);
  2. the loose box match (below);
  3. `Named_Titles/<n>.png` the same way (also when the box picture does
     not decode), then the loose title match;
  4. the art of another release of the same game (same title without
     tags, region order USA, World, Europe, Japan), except for a
     multi-cart whose title is only a count ("4 in 1", "Super Game
     4-in-1"): its tags name the games, so a same-titled release is a
     different cartridge;
  5. for a homebrew game (every ROM of it tagged `(Aftermarket)` or
     `(Homebrew)` in the DAT) still without art: the box, else title
     picture of another version of the same homebrew game that the DAT
     does not list (`version_thumbs`): a thumbnail tagged `(Aftermarket)`
     or `(Homebrew)` with the same title without tags.  No-Intro and
     libretro-thumbnails often list different builds of a homebrew game:
     `Thwaite (World) (Proto 4)` vs `Thwaite (World) (v0.04) (Aftermarket)
     (Unl).png`, `Miniplanets (World) (v1.2)` vs `Miniplanets (World) (Rev
     3) (Aftermarket) (Unl).png`.  A release ranks before a demo or
     prototype, then the region order, then the later name (the higher
     version or date).  Count-titled multi-carts are left out here too.

  The ROM stems matter for homebrew and aftermarket releases, which
  libretro-thumbnails files under the ROM name: game `Miniplanets Remix
  (World)`, ROM `Miniplanets Remix (World) (Aftermarket) (Unl).md`,
  thumbnail `Miniplanets Remix (World) (Aftermarket) (Unl).png`.  The
  loose match compares with ASCII case folded (as the name hash does) and
  the tags `(Aftermarket)`, `(Unl)`, `(Homebrew)` dropped (`WWF
  WrestleMania (USA)` -> `WWF Wrestlemania (USA).png`, `Driar (World)` ->
  `Driar (World) (Aftermarket) (Unl).png`); it takes a thumbnail only when
  it is the only one in its folder with that key, no other DB name
  matches it exactly, and no other DB name has a candidate with that key
  (ambiguous keys are logged and not used).  No other near-match is used:
  a picture is never mapped by similarity.  Thumbnail file names replace
  `&*/:`<>?\|"` with `_` (game names and stems alike); symlinks are
  followed.  `stats.txt` counts the matches per rule (`by_name`,
  `by_stem`, `by_loose`, `ambiguous`, `borrowed`, `by_version`).

## Identification rules (shared with `frog_title.h`)

The CRC is the CRC-32 the No-Intro DAT lists for the ROM:

| system | rule |
|---|---|
| GB, GBC, GBA | whole file |
| NES | file size % 1024 == 16 (iNES header): CRC of the file without the first 16 bytes; the DAT also has the headered dump, so the whole-file CRC is looked up too |
| SNES | file size % 1024 == 512 (copier header): skip 512 bytes |
| Master System, Game Gear | file size % 16384 == 512 (copier header): skip 512 bytes |
| PC Engine | file size % 8192 == 512 (copier header): skip 512 bytes |
| Genesis | `.smd` with size % 16384 == 512: skip 512 and de-interleave 16 KiB blocks (odd bytes from the first half, even from the second) |

A file name equal (ASCII case-insensitive) to a No-Intro game name or ROM
name stem identifies the game without reading it.

## Name hash

FNV-1a 64 over the UTF-8 bytes with `A-Z` folded to `a-z`
(`frog_title_hash`): `"" -> 0xcbf29ce484222325`,
`"Tetris (World) (Rev 1)" -> 0xd587e4da839dac46`.

## FROGTDB1 (`titles/<sys>.db`), little-endian

Header, 64 bytes:

| off | field |
|---|---|
| 0 | magic `FROGTDB1` |
| 8 | version (1) |
| 12 | system (`frog_sys_t`: gb 0, gbc 1, gba 2, nes 3, snes 4, genesis 5, sms 6, gg 7, pce 8) |
| 16 | build id (CRC-32 of the source DAT) |
| 20 | n_names |
| 24 | n_crc |
| 28 | n_keys |
| 32 | off_crc (64) |
| 36 | off_keys |
| 40 | off_names |
| 44 | off_strs |
| 48 | strs_len |
| 52 | file size |
| 56 | CRC-32 of bytes 64..end |
| 60 | CRC-32 of bytes 0..59 |

Tables: `crc[n_crc] {u32 crc, u32 name}` sorted by crc (duplicates
allowed: the lowest name wins); `keys[n_keys] {u32 hash_lo, u32 hash_hi,
u32 name}` sorted by hash (game names and ROM name stems);
`names[n_names] u32` offsets into `strs`, NUL-terminated UTF-8 game names
sorted by lower-case name.  The launcher keeps the tables (not the
strings) in memory: 47-223 KiB per system, and the loose match's 8 bytes
per entry (18-39 KiB).

### Loose match

A file not named exactly as No-Intro does ("mortal_kombat_2 (U) [!].smc")
still says which game it most likely is.  `frog_tdb_by_loose` (C) and
`loose_title`/`loose_table` (`artpack.py`) reduce both names to a key;
`test_artpack.py --parity` checks that they agree on every DAT name.

* Key: `(...)`, `[...]` and a final " v1.1" out; lower case, accents off (C
  only: the DATs are ASCII); "the", "and", "&", "n" out, "a"/"an" at the
  start or after a comma, "Disney's" at the start; II..IX, XI..XV as
  digits (never a single I or X), "brothers" = "bros", "versus" = "vs";
  every other character but letters, digits and "+" out; all joined.
* The release: licensed before unlicensed, homebrew and pirate; a release
  before a prototype or demo; one with a picture in the pack; USA, World,
  Europe, Japan, others; the shortest name.  A region in the file name
  ("(E)", "(JU)", "(Europe)", "(JP)") goes first when it has a release.
* Not guessed, the ROM's CRC decides: different games of one name
  (`LOOSE_DIFFERENT`, found by comparing developer, publisher and
  picture), unlicensed games of one name with different pictures,
  count-titled multi-carts, and files tagged as a hack.
* "X" also finds the licensed game "X - Y" when no other starts that way,
  or when X ends in a number and the games were sold in different regions
  (one game, its subtitle translated: "Super Mario Land 2").  "X Version"
  is also found as "X" ("Pokemon Red").  "X - Y" cut off anywhere in Y
  finds it too.  An unknown subtitle finds nothing: it may be another game
  of the series.
* A list number ("012 ", "3. ", "07 - ") is dropped when the name with it
  is no title.

The table lies at the end of the string area (inside `strs_len`), where
older launchers ignore it: zero padding to 4, `n {u32 hash, u32 name}`
sorted by hash, and in the file's last 16 bytes `u32` offset of the table
in the string area, `u32 n`, `u32` 1, `FTDL`.  hash = FNV-1a 64 of the key,
or of key, byte 1 and a region letter, folded to 32 bits (high ^ low); the
"region" `-` marks titles several games start with.  The choice needs to
know which games have a picture: `--no-art` reads that from the pack of
the same build that is already there, and without one takes the choices
from `pictures.tsv`, which `artpack.py --write-choices` made from the packs.
So everybody builds the same databases.  **The packs do not change with it.**

### Codes of the Game Boy Advance

`gba.db` has the four letters at 0xAC of a cartridge's header in the same table, under the key `AXVE`, byte 1, `#`
(`frog_tdb_by_code`, `code_table`).  They are the serials of the DAT: about
2,700 of licensed, finished games.  A code that belongs to several titles is left out; of several releases the one
with the shortest name counts.  A title whose 32-bit hash is the same as that of a code goes first.

## FROGPAK1 (`art/<sys>.pak`), little-endian

Header, 64 bytes: magic `FROGPAK1`, u32 version 1, u32 system, u16 slot_w
(144), u16 slot_h (192), u32 n_img, u32 n_name, u32 n_crc, u32 off_img
(64), u32 off_name, u32 off_crc, u32 build id (same as the .db), zero
padding to 56, u32 CRC-32 of the index tables (off_img..first image),
u32 CRC-32 of bytes 0..59.

Index: `img[n_img] {u32 off, u32 len, u32 crc32}`; `name[n_name] {u32
hash_lo, u32 hash_hi, u32 img}` sorted by hash; `crc[n_crc] {u32 crc,
u32 img}` sorted by crc.  The launcher reads the index entries it needs
with `pread` (binary search on the card), never the whole index.

Image (codec 1, at most 64 KiB): `u16 w, u16 h, u16 ncol, u16 codec`,
`ncol` RGB565 palette entries, then raw deflate of `w*h` palette indexes.
The image is fitted to the slot keeping its aspect (area filter), alpha
composited over the launcher background, snapped to RGB565, quantised to
<= 256 colours (median-cut max-coverage + 3 k-means passes); the
launcher centres it in the slot.  Its CRC-32 is checked on every decode.

Why this codec: measured on 150 box arts at 144x192 against the RGB565
image the panel shows: pal8+deflate 12.5 KiB average at 34.3 dB PSNR;
baseline JPEG q85 4:4:4 13.4 KiB at 30.7 dB (4:2:0: 9.9 KiB, 26.3 dB);
RGB565+zlib 27.9 KiB lossless; raw 54 KiB.  Decoding is one inflate
(libfrog's stb inflate, already in the launcher) and a palette lookup.

## Tools

* `build.sh`: the build (`--no-art` for the databases only).
* `artpack.py`: the builder (`--systems`, `--limit N` for a small pack).
* `pictures.tsv`: what the pictures decide in the loose match, for builds
  without the pack.  After a change of the pins or of the loose match build
  the packs, then `build.sh --no-art --write-choices`.
* `sheet.py PAK OUT.png [N]`: contact sheet of a pack, decoded with the
  reference decoder (a visual check).
* `test_artpack.py`: the lookup rules on a synthetic listing (name, ROM
  stem, game name before ROM stem, box before title, loose match and its
  guards, multi-cart guard, homebrew other-version art and its guards),
  then, when `$OUT/artpack` holds a build, the built packs: no DB game
  whose thumbnail decodes is without pack art, and games only the stem /
  loose lookup finds have art.  `--mutants` runs the rule tests against
  mutated copies of `artpack.py` (stem fallback, loose match, its owner
  guard, multi-cart guard removed, stems tried before the game name,
  other-version art without its homebrew guard); each must fail.
* `build.sh` honours `ARTPACK_ZIP=FILE` (where `mkzip.sh` writes the zip;
  default `$OUT/Frog2000-artpack.zip`).
