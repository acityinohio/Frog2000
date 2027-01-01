# Other people's work in Frog2000

Frog2000 is an opinionated fork of **frog2k-linux**. It is a separate project: the
authors of frog2k-linux did not make it and do not support it. Problems with
Frog2000 belong in this repository, not in theirs. Without their work - Linux on
this console, its drivers, the panel, the loader, the toolchain, the QEMU board
and the frontend our player began as - there would be nothing here. Thank you.

- https://github.com/axgdev/frog2k-linux
- https://github.com/axgdev/frog2k-linux-frontend
- https://github.com/axgdev/frog2k-qemu
- https://github.com/axgdev/frog-toolchain

Thanks also to the authors of the emulators below, to libretro, and to the
SF2000 community for what is known about the hardware.

## The short version

- Whoever passes on a built card must also pass on the complete source code
  of what is on it: the GPL asks for it (kernel, Gambatte, QuickNES, gpSP, Beetle PCE Fast).
  `tools/source-bundle.sh` makes that archive; put it next to the card in every release.
- **Do not sell an older card that has `frog2000-picodrive` or `frog2000-snes9x2005` in
  `/system/cores`, or a console with one in it.** Release 1.0 has both. PicoDrive and Snes9x may not
  be sold or used commercially. They are not on a card that is built from this state of the
  repository, and we know of no other part there whose licence forbids to sell it.
- Our own code, with the emulators for Super NES and for Genesis, Master System and Game Gear, is
  under the MIT licence ([LICENSE](LICENSE)). Files that change or extend somebody else's work have
  the licence of that work, see below.
- No games, no save states, no maker's firmware and no BIOS files of a maker are in
  this repository or on the card.

## What the card contains

The licence texts are on the card in `/system/licenses`.

| Part | Where from | Licence | Where on the card |
|---|---|---|---|
| Linux 7.1.4 | kernel.org, cut down and patched by frog2k-linux, patched by us (`os/patches`) | GPL-2.0-only with the system call note | `/bios/BISRV.ASD`, `/system/fallback` |
| Loader, device tree, panel service, key scan | frog2k-linux | MIT by the note in each file (1) | `BISRV.ASD`, launcher, players |
| GE library | frog2k-linux `ge/` | LGPL-2.1-or-later | launcher, players |
| Player | began as `src/main.c` of frog2k-linux-frontend | MIT | `/system/cores` |
| uClibc-ng 1.0.59 | frog-toolchain v1.3.2 | LGPL-2.1 | in every program |
| libgcc, libstdc++ (GCC 16.2.0) | frog-toolchain v1.3.2 | GPL-3.0-or-later with the GCC Runtime Library Exception | in every program |
| Super NES emulator, frog2000-snes | our own, `cores/frog2000-snes`, written from descriptions of the console | MIT | `frog2000-snes` |
| Emulator for Genesis, Master System and Game Gear, frog2000-genesis | our own, `cores/frog2000-genesis`, written from descriptions of the consoles | MIT | `frog2000-genesis` |
| Gambatte | libretro/gambatte-libretro, patched | GPL-2.0; the two resamplers inside it: MIT (blipper) and GPLv3 (cc_resampler) (5) | `frog2000-gambatte` |
| QuickNES | libretro/QuickNES_Core, patched | GPL-2.0; Nes_Emu and nes_ntsc inside it LGPL-2.1-or-later; an old emu2413 with a notice of its own | `frog2000-quicknes` |
| gpSP multicore | tzubertowski/gpsp_multicore, patched | GPL-2.0 | `frog2000-gpsp_multicore` |
| Beetle PCE Fast | libretro/beetle-pce-fast-libretro (from Mednafen), patched | GPL-2.0-or-later; parts inside it: see below | `frog2000-pce_fast` |
| Free GBA BIOS | inside gpSP (`bios/open_gba_bios.bin`) (3) | GPL-2.0-or-later | `frog2000-gpsp_multicore` |
| libretro-common, libretro.h | libretro/libretro-common | MIT | players |
| stb_image | nothings/stb, in `lib/third_party/stb` | MIT or public domain | launcher |
| Spleen 2.3.0 fonts | fcambus/spleen, in `lib/third_party/spleen` | BSD-2-Clause | launcher, players |
| Title databases | No-Intro names from libretro-database | CC BY-SA 4.0 | `/system/titles` |
| Art pack (separate file, not made for releases) | libretro-thumbnails | see (4) | `/system/art` |

(1) At the commit we build from, frog2k-linux has SPDX notes ("MIT",
"LGPL-2.1-or-later", "GPL-2.0...") in the files we use, but no licence file for
the project as a whole, and some files we do not use have no note. We rely on
the notes. The frontend has an MIT licence file.

(2) Snes9x 2005 is not on the card, only in the table at the end of this page. Its
licence file also names parts under the GPL (from the port "ndssfc") and from ZSNES, and
says that Snes9x is for personal, non-commercial use only. The two
do not fit together strictly. The file has been like that for years in the
upstream project; we cannot solve it.

(3) An open source replacement by Normmatt and the VBA-M team, not Nintendo's.
Its source is in `bios/source` of the core.

(4) The pictures are scans of packages and pictures of title screens. The
collection is offered under a free licence, but the rights in the pictures
belong to the games' publishers. That is why `tools/artpack` lets everybody make the
pack for themselves, and why a release should not have one.

(5) Gambatte itself is under version 2 of the GPL only, and its libretro port
marks this one file "GPLv3". Strictly the two do not fit together. That is so in the
upstream project; we did not add it.

### Parts inside PicoDrive

PicoDrive is not on the card, only in the table at the end of this page. It is built with these
parts of its own source tree. A card with benchmark programs (`tools/build-card.sh --dev`) can have
frog2k's own build of it in `/bench/bin`; then the texts that have to go with a program
are there as `core-picodrive-*.txt` and in `core-parts-NOTICES.txt`.

| Part | Licence |
|---|---|
| Tremor (Ogg Vorbis decoder), Xiph.Org Foundation | BSD-3-Clause |
| emu2413 (YM2413), Mitsutaka Okazaki | MIT |
| dr_mp3 (from dr_libs), David Reid | public domain or MIT-0 |
| zlib 1.2.3, Jean-loup Gailly and Mark Adler | zlib |
| CZ80 (Z80), Stephane Dallongeville; FAME (68000), Oscar Orallo Pelaez | as parts of PicoDrive; the files name their authors and no licence |
| SH-2 interpreter, Juergen Buchmueller (MAME) | free for non-commercial use, with credit |
| YM2612 (MAME's fm.c), Jarek Burczynski and Tatsuyuki Satoh; SN76496 (MAME); uPD7759 speech, from a MAME driver | as parts of PicoDrive; from MAME, whose licence of that time was non-commercial |
| SVP (SSP160x), Grazvydas Ignotas | BSD-3-Clause |
| SPI EEPROM, Eke-Eke (Genesis Plus GX) | non-commercial, as PicoDrive |
| Resampler, irixxxx, with a filter from blipper, Hans-Kristian Arntzen | GPL-2.0-or-later or MAME; MIT |

### Parts inside Beetle PCE Fast

The parts for CD games are linked in too, although Frog2000 does not play those. Texts that have to go with a program are on the card as
`core-pce_fast-*.txt` and `core-parts-NOTICES.txt`.

| Part | Licence |
|---|---|
| Blip_Buffer 0.4.1, Shay Green | LGPL-2.1-or-later |
| Tremor (Ogg Vorbis decoder), Xiph.Org Foundation | BSD-3-Clause |
| Error correction of CDs: cdrdao (Andreas Mueller), dvdisaster (Carsten Gnoerlich) | GPL-2.0-or-later |
| CD unit, Ki | GPL-2.0-or-later |
| libretro-common | MIT |

## What is in this repository but not on a card

| Part | Licence |
|---|---|
| Patches to the kernel (`os/patches`) | GPL-2.0-only, as the kernel |
| Patches to the cores (`cores/*/patches`) and test patches | the licence of the core each belongs to |
| `cores/*/gen` generators | MIT; what they write into a core has parts of the core and so its licence |
| `cores/snes9x2005`: how to build and test Snes9x 2005 with our patches, the Super NES emulator up to release 1.0; `tools/fetch.sh` gets its source | its patches: Snes9x licence, non-commercial (2) |
| `cores/picodrive`: how to build and test PicoDrive with our patches, the emulator for Genesis, Master System and Game Gear before our own; `tools/fetch.sh` gets its source | its patches: PicoDrive licence, non-commercial, source of the whole program with every changed copy; parts inside it: see above |
| Patches to QEMU's board and its user mode (`tools/qemu-*/*.patch`) | GPL-2.0-or-later |
| `tools/plugins/allblocks.c`, `itrace.c` | GPL-2.0-or-later (from QEMU) |
| `tools/pr-cost.c`, `cores/frog2000-snes/layout/lines.c`, `cores/frog2000-snes/step1/cost-by-function.c`, `cores/frog2000-genesis/layout/trace.c`: our own programs for QEMU's plugin interface | GPL-2.0-or-later, as that interface |
| `bench/audiotest.c` | GPL-2.0 |
| `tools/artpack/pictures.tsv` (names of games, from No-Intro) | CC BY-SA 4.0 |

A file without a licence line is our own and under the MIT licence, except patches
and generated core code: they follow the project they change. Our own emulators
(`cores/frog2000-snes`, `cores/frog2000-genesis`) are written without looking into the source of another
emulator, so what their generators write is ours too.

`tools/fetch.sh` downloads everything else. The free test programs it can get
(`--tests`) have their own licences in their directories. The homebrew games that
the benchmark names are listed with authors and licences in
`bench/homebrew-roms/LICENSES.txt`.

## Names

Data Frog, SF2000, Nintendo, Super NES, Game Boy, Sega, Mega Drive, Genesis and
the names of games belong to their owners and are used to say what this
software runs on and with. The name Frog2000 is a friendly nod to an operating system
of the year 2000; there is no connection with its maker, and nothing of it is
used here.
