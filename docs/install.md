# Installing Frog2000

What you need: a Data Frog SF2000, a micro SD card, a card reader and
`Frog2000-sdcard.zip` from the [releases](../../../releases) (or your own build,
[AGENTS.md](../AGENTS.md)). The same facts for players are on the card in
`README-Frog2000.txt`.

- [Before you start](#before-you-start)
- [First installation](#first-installation)
- [Your games](#your-games)
- [Updating](#updating)
- [Coming from FrogOS](#coming-from-frogos)
- [Coming from frog2k-linux](#coming-from-frog2k-linux)
- [Box art](#box-art)
- [Going back to the stock firmware](#going-back-to-the-stock-firmware)
- [If it does not start](#if-it-does-not-start)

## Before you start

**Make a copy of the card that came with the console.** Copy all of it to your computer. The file
`/bios/bisrv.asd` is the stock firmware, and only that copy brings it back. We cannot give
it to you.

The best way is to leave that card alone and to use a second one for Frog2000. A card of a known
maker is worth it: the cheap ones that come with consoles fail early.

Frog2000 is only on the card. It changes nothing inside the console, so nothing you do here can
break it for good.

About charging: the community reports that fast chargers can destroy the console's charging part
when the console is switched on. Use a plain 5 V charger.

## First installation

The card needs one partition with the file system FAT32 (not exFAT, not NTFS). The card that came with
the console has it. Formatting deletes everything on a card.

After the installation the top level of the card looks like this:

```
bios/BISRV.ASD          the system: the only file in this folder
system/                 emulators, title lists, licences
README-Frog2000.txt
rom/                    you make this one, see "Your games"
```

**`/bios` must hold exactly one file.** With certain numbers of files in it, many consoles stop at a dark
screen. No backup copy, no BIOS files, no hidden files of the computer.

Folders of the stock firmware can stay on the card. Frog2000 does not look at them.

### Windows

1. Cards up to 32 GB: right-click the card in the Explorer, "Format", file system FAT32. Windows does
   not offer FAT32 for larger cards; use a tool that does, or a smaller card.
2. Right-click `Frog2000-sdcard.zip`, "Extract all".
3. Open the extracted folder, select everything in it and copy it to the card. If Windows asks,
   choose "Replace the files in the destination".
4. Look into `bios` on the card: one file, `BISRV.ASD`.
5. Eject the card before you take it out.

### Mac

To format a card: Disk Utility, choose the card itself (View, Show All Devices), "Erase",
format "MS-DOS (FAT)", scheme "Master Boot Record".

**Do not drag the folders onto the card in Finder.** Finder replaces a folder as a whole, so everything
that was in it is gone. It also puts hidden files next to `BISRV.ASD`. Use the Terminal
(Command + space bar, type "Terminal"). If your card is not called `NO NAME`, put its name there.

```sh
unzip -o ~/Downloads/Frog2000-sdcard.zip -d "/Volumes/NO NAME/"
find "/Volumes/NO NAME/bios" -name "._*" -delete
diskutil eject "/Volumes/NO NAME"
```

If the browser has already unpacked the zip, use this in place of the first line:

```sh
cp -RX ~/Downloads/Frog2000-sdcard/. "/Volumes/NO NAME/"
```

### Linux

To format: `sudo mkfs.vfat -F 32 /dev/sdX1`. Be sure of the device name: everything on it is
deleted.

```sh
unzip -o Frog2000-sdcard.zip -d /media/$USER/CARD/
sync
```

Leave the name `BISRV.ASD` in capitals. Linux stores a name in small letters with an extra
entry in the folder, and that alone can stop the console from starting.

### Is everything there?

The card carries a list of checksums. In the card's top level run `sha256sum -c system/SHA256SUMS.txt`
(Linux) or `shasum -a 256 -c system/SHA256SUMS.txt` (Mac). Every line must end in `OK`.

## Your games

Make a folder `rom` and in it one for each system you want:

| Folder | Files |
|---|---|
| `rom/gb` | `.gb` |
| `rom/gbc` | `.gbc` `.gb` `.cgb` |
| `rom/gba` | `.gba` |
| `rom/nes` | `.nes` |
| `rom/snes` | `.sfc` `.smc` |
| `rom/genesis` | `.gen` `.md` `.bin` `.smd` |
| `rom/sms` (Master System) | `.sms` |
| `rom/gg` (Game Gear) | `.gg` `.sms` |
| `rom/pce` (PC Engine, TurboGrafx-16) | `.pce` |

A `.zip` with one game in it works everywhere, `.7z` and `.rar` do not. Longer folder names such as
`Super Nintendo` or `Game Boy Advance` work too, and so does `roms` in place of `rom`.
Only systems with games are shown. A system can have up to 4096 games.

A few Super NES games have a chip in the cartridge that Frog2000 does not know (DSP-2, DSP-3, DSP-4, ST010,
ST011, ST018): Dungeon Master, SD Gundam GX, Top Gear 3000, F1 ROC II and two games of shogi. They do not
start; the menu says "Could not load this game". The same happens with Virtua Racing for the Genesis, which has a processor
of its own in the cartridge, and with games for the 32X, an add-on for the Genesis.

You can use games you own and free games made by fans. There are many good ones;
[bench/homebrew-roms/LICENSES.txt](../bench/homebrew-roms/LICENSES.txt) names a few with their addresses.

## Updating

Install the new version over the old one with the same steps as above; do not format the card. Your
games, saves, states, art and the title cache stay, because the package holds none of these files.
On a Mac the line with `unzip -o` is the safe way.

**Save states of Genesis, Master System and Game Gear games that an older card made do not load any more,** because these
systems have a new emulator. From release 1.0 or older the same is true for the Super NES. Save inside your games before
you update: what a game saves by itself works as before. The
menu shows an old state as an empty slot, and its file stays on the card until you save a state there.
The states of all other systems still load.

A few games that ran before do not start any more: Virtua Racing and games for the 32X, and Super NES games with one of the
rare chips named under "Your games". Some very old copies of Super NES games, made by copiers with the halves of the file in another order,
stay black. Use a normal copy of the game.

These files of older cards are not used any more, and you may delete them if they are there:

- `/system/cores/frog2000-picodrive` and `/system/cores/frog2000-snes9x2005`
- `/system/licenses/core-picodrive-COPYING.txt`, `core-picodrive-emu2413-LICENSE.txt`, `core-picodrive-tremor-COPYING.txt`
  and `core-snes9x2005-copyright.txt` in the same folder
- `/system/frog2000-superfx-off`
- `/bench/bin/frogbench-picodrive-frog2000` and `/bench/bin/frogbench-snes9x2005-frog2000`, on a development card

An older version can be put back in the same way. Saves work in both directions. So do states, but not where the
emulator is another one: an older card loads only its own there, and newer versions only theirs. A
version without save slots shows only slot 1; the other three stay on the card.

## Coming from FrogOS

FrogOS is the name this project had before. Update as above. Saves, save states, their pictures, box art
and the title cache go on as they are: folders and file formats are the same. Only save states of Super NES,
Genesis, Master System and Game Gear games do not load any more, see [Updating](#updating).

What changes is the names of the project's own files. You may delete the old ones, they are not used any more:

- everything in `/system/cores` that begins with `frogos-`
- `/system/frogos-log.txt`, `/system/frogos-log.old.txt`, `/system/frogos-boot.log`
- `README-FrogOS.txt`
- `/bench`, if you use the normal card: it has no benchmark. Your results are in `/bench/results`.

If you had made a switch file in `/system`, for example `frogos-tear-off`, it no longer works. Give it the new
name, `frog2000-tear-off`, if you still need it.

## Coming from frog2k-linux

Use a fresh card, or put Frog2000 over the old one: `/bios/BISRV.ASD` is replaced, and that is the switch
from one system to the other. Keep a copy of your old `/bios` file if you want to go back.

- **Games:** move them into the folders above if they are somewhere else.
- **Saves made in a game:** Frog2000 reads the files in `/saves` once, when you start a game that has no
  Frog2000 save yet. The old files are not changed. The game's file name must be the same.
- **Save states are not taken over.** Save in the game itself before you switch.
- **Settings** have no counterpart.

Please do not ask the authors of frog2k-linux about Frog2000. It is a separate project.

## Box art

Optional. There are two ways, and they work together; your own picture wins.

**Single pictures:** put `NAME.png` or `NAME.jpg` into `/rom/<system>/art/`, where `NAME` is the game's file name
without its ending. They are shown in a box of 144 x 192 pixels. Limits: 4 MiB, about 2 million
pixels.

**For all known games:** `tools/artpack` makes a pack of about 165 MB from the libretro-thumbnails
collection. We do not publish one, because the rights in the pictures are not ours. On Linux, in this repository:

```sh
tools/artpack/build.sh          # downloads the pictures and makes build/out/Frog2000-artpack.zip
```

Unzip it over the card like an update. [tools/artpack/README.md](../tools/artpack/README.md) has the details.

## Going back to the stock firmware

Copy `bisrv.asd` from your backup to `/bios` on the card, in place of `BISRV.ASD`, as the only file there. On Linux
name it `BISRV.ASD`. That is all.

If you replaced other files, copy the whole backup back. Keep `/save` somewhere if you want to return.

## If it does not start

| What you see | What to do |
|---|---|
| Nothing, dark screen | Look into `/bios`: exactly one file, `BISRV.ASD`. Delete the folder and install again. Charge the console: with an empty battery it stays dark too |
| Still dark | Copy `/system/fallback/BISRV.ASD` over `/bios/BISRV.ASD`. It is the same system with a more cautious kernel; games then use a simpler screen mode |
| "SD card not readable" | Check the card on a computer. It must be FAT32 |
| "No games yet." | The folders for games are missing or empty, see "Your games" |
| A picture you cannot read, or bad sound | Switch off, hold L and R, switch on and keep holding for 15 seconds. Until you switch off, games use the simplest set-up |

If none of that helps, open an [issue](../../../issues). Create an empty file `/system/frog2000-debug` first, start
the console, wait 15 seconds, and attach `/system/frog2000-boot.log`.
