Frog2000 for the Data Frog SF2000
=================================

Frog2000 turns the SF2000 into one thing: a good way to play Game Boy, Game
Boy Color, Game Boy Advance, NES, Super NES, Genesis / Mega Drive, Master
System, Game Gear and PC Engine games. There are no settings. The volume
wheel works as before.

  Game Boy, Game Boy Color   Gambatte
  Game Boy Advance           gpSP
  NES                        QuickNES
  Super NES                  Frog2000's own
  Genesis / Mega Drive       Frog2000's own
  Master System, Game Gear   Frog2000's own
  PC Engine / TurboGrafx-16  Beetle PCE Fast (from Mednafen)

It is a separate project, begun as a fork of frog2k-linux. The authors of
frog2k-linux did not make it and do not support it. Please report problems
where you got Frog2000.

No games, no BIOS files and no stock firmware are included.


Installing (a card without Frog2000)
------------------------------------
1. Copy the whole card that came with the console to a folder on your
   computer. If you keep only one file, keep /bios/bisrv.asd: it is the stock
   firmware and your way back. Frog2000 cannot give it to you.
2. The card must be FAT32. The one that came with the console is. (Formatting
   a card deletes everything on it.)
3. Put everything from Frog2000-sdcard.zip on the top level of the card: the
   folders "bios" and "system" and this README. On a Mac use the lines under
   "Updating your card", not Finder. /bios must then hold only the one file
   BISRV.ASD: with more in it some consoles do not start. The other folders of
   the stock firmware can stay.
4. Make a folder "rom" on the card, in it a folder for each system you want
   (see "Where games go"), and put your own games there.
5. Eject the card, put it into the console and switch it on. The screen stays
   dark for a few seconds, then the start screen shows for 2 seconds, then
   the list of your systems.


Updating your card
------------------
This is for a card that already has Frog2000 (or FrogOS, its earlier name).
Your games, saves, save states, box art and the game names stay: the update
replaces Frog2000's own files and deletes nothing.

  WARNING, on a Mac: do not drag the folders onto the card in Finder. If you
  choose "Replace", Finder deletes the card's whole "system" folder first, and
  the box art is gone with it.

  Genesis, Master System and Game Gear have a new emulator, and so has the
  Super NES if you come from release 1.0 or older. They cannot load the save
  states that you made before. So save inside the games of these systems
  before you update: what a game saves by itself works as before. The menu
  shows an old state as an empty slot. Its file stays on the card until you
  use Save State in that slot.
  A few games that ran before do not start any more: see the end of "Where
  games go". Some very old copies of Super NES games, made by copiers with
  the halves of the file in another order, stay black: use a normal copy of
  the game.

  Nothing uses these files any more. You may delete them if they are there:
  /system/cores/frog2000-picodrive, /system/cores/frog2000-snes9x2005 and
  /system/frog2000-superfx-off.

On a Mac:

1. Look in your Downloads folder. If an older Frog2000-sdcard.zip or
   Frog2000-sdcard folder is there, put it in the Trash, and only then
   download the new one.
2. Put the SD card into the Mac. It usually shows up as "NO NAME". If yours
   has another name, write that name in place of NO NAME below.
3. Open the Terminal (press Command and the space bar, type Terminal, press
   Return). Copy this line, paste it there and press Return:

unzip -o ~/Downloads/Frog2000-sdcard.zip -d "/Volumes/NO NAME/"

   If Terminal asks to use the Downloads folder or the card, allow it. Many
   lines starting with "inflating:" run by.

   If it says "cannot find or open", your browser has already unpacked the
   zip. Then use this line instead:

cp -RX ~/Downloads/Frog2000-sdcard/. "/Volumes/NO NAME/"

4. Paste these two lines, one after the other. The first removes hidden files
   that a Mac may have put next to the system file (they can stop the
   console from starting; it is normal that it says nothing). The second
   ejects the card:

find "/Volumes/NO NAME/bios" -name "._*" -delete

diskutil eject "/Volumes/NO NAME"

Do you want to check it? Before you eject, paste this line. After some
seconds it says "The card is complete", or "Something is missing" (then do
step 3 again):

(cd "/Volumes/NO NAME" && shasum -a 256 -c system/SHA256SUMS.txt >/dev/null 2>&1) && echo "The card is complete" || echo "Something is missing"

On Windows: unzip the file, copy everything inside the folder onto the card
and choose "Replace the files in the destination". Windows merges folders and
deletes nothing.

On Linux: unzip -o Frog2000-sdcard.zip -d followed by the card's folder.
Keep the name BISRV.ASD in capitals.


Where games go
--------------
Put your games in the folder for their system under /rom (or /roms):

  folder          files                    also accepted folder names
  /rom/gb/        .gb                      gameboy
  /rom/gbc/       .gbc .gb .cgb            gameboycolor, gameboycolour
  /rom/gba/       .gba                     gameboyadvance
  /rom/nes/       .nes                     famicom, fc, nintendo
  /rom/snes/      .sfc .smc                supernintendo, sfc, superfamicom
  /rom/genesis/   .gen .md .bin .smd       segagenesis, md, megadrive
  /rom/sms/       .sms                     mastersystem, segamastersystem,
                                           markiii, segamarkiii
  /rom/gg/        .gg .sms                 gamegear, segagamegear
  /rom/pce/       .pce                     pcengine, tg16, turbografx16,
                                           turbografx

Capitals, spaces, "-" and "_" in folder names do not matter: "Gameboy
Advance" works. A .zip works everywhere; it should hold one game. .7z and .rar
do not work. One system can have up to 4096 games.

A few games need something that Frog2000 does not have. The menu then says
"Could not load this game":
- Super NES games with one of some rare chips in the cartridge, for example
  Dungeon Master, Top Gear 3000 and F1 ROC II,
- Virtua Racing for the Genesis, for the same reason,
- games for the 32X, an add-on for the Genesis.

Names: Frog2000 recognises a game by its content and shows its proper title,
whatever the file is called. That works for released games. Others keep
their file name. After you add games it reads them, a little at a time while a
list is on the screen. With many large games that takes some minutes; you can
play in the meantime.

Game Boy Advance BIOS (optional): your own dump can go to
/system/bios/gba_bios.bin. Most games do not need it. Never put BIOS files
into /bios.


Box art
-------
Your own pictures: /rom/<system>/art/<file name of the game>.png (or .jpg).
For example /rom/snes/art/My Game.png for /rom/snes/My Game.sfc. They are
shown 144 x 192 large; bigger ones are made smaller. At most 4 MB and about
2 million pixels.

Art for all known games at once: the project's source code has a tool that
makes an art pack from the libretro-thumbnails collection. It goes to
/system/art. An update leaves it on the card.


Controls
--------
The bottom line of every menu says which buttons work there.

Systems           Up/Down choose, A opens the list of games.
Games             Up/Down move (hold to scroll), L/R jump a page, A plays,
                  B goes back.
In a game         Start and Select together open the menu.
Genesis           Y, B and A are A, B and C. In games that know the pad with
                  six buttons, L, X and R are X, Y and Z. So in Street Fighter
                  II the punches are on L, X and R and the kicks on Y, B and A.
Master System,    B is button 1, A is button 2, Start is Pause (Master
Game Gear         System) or Start (Game Gear).
PC Engine         A is I, B is II, Start is Run. In Street Fighter II, Y, X, L
                  and R are III, IV, V and VI. Only games on cards (HuCards)
                  work, not those on CD.
Menu              Save State, Load State, Quit Game. A chooses, B goes back to
                  the game. Quit Game quits at once.

Every game has four save slots. On Save State and Load State, Left and Right
change the slot shown at the top right. The picture under it is the state
in that slot: the one that Load State loads and Save State replaces. After
Save State the menu says "State saved" and stays open; press B to go on. Load
State goes back to the game by itself. The menu opens on the slot you used
last. In its first half second A does not replace a state: if nothing
happens, press it again.


Saves
-----
  /save/<system>/<game>.sav   what the game saves by itself. Written about a
                              second after the game saves, and when you open
                              the menu or quit
  /save/<system>/<game>.sta   save state of slot 1
           .st2 .st3 .st4     slots 2, 3 and 4
           .pic .pi2 .pi3 .pi4  the small pictures of the four states
           .slt               which slot you used last

The pictures and the .slt file may be deleted. If the card is full, Frog2000
deletes pictures to make room for a save, never a save or a state. A state
without a picture shows "No preview" until you have loaded it once.

Back up the folder /save to keep your progress. Saves from frog2k-linux (in
/saves) and .srm files in /save/<system>/ are taken over when you start a
game that has no Frog2000 save yet.


Switching off
-------------
Use the power switch, at any moment. The system's own files are never written,
and every save keeps its older copy until the new one is complete on the card.
Wait two seconds after a game says that it has saved, or quit the game first.
When the menu says "State saved", the state is on the card.


Battery
-------
The level is at the top right of the menus. In a game a blinking "LOW
BATTERY" appears at 10 % or less: save soon. When the battery is nearly
empty, Frog2000 saves the game one last time and then writes nothing more,
so that a sudden end cannot hurt your saves.


Screen and sound
----------------
There is nothing to set. Games for 60 Hz televisions get one picture on the
screen for every frame. European games that run at 50 Hz use a simpler mode
with 49 pictures a second, in which you may see a slanted line when the
picture moves fast.

A slight hum under quiet music follows the volume wheel. After three seconds of
silence the speaker is switched off until the next sound.


If the screen or the sound goes wrong
-------------------------------------
1. Switch the console off.
2. Hold L and R, switch it on, and keep holding both for about 15 seconds.
3. Let go. Until you switch off, games use the simplest screen and sound
   set-up.

If that helps, please report it. For good: an empty file in /system with one
of these names switches something off from the next game on. Delete it to
switch it on again.

  frog2000-screen-off     no smooth screen mode at all
  frog2000-tear-off       smooth, without the cure for the slanted line
  frog2000-noflip         the plainest way to draw

For a report, open the menu once or quit the game before you switch off. Then
send /system/frog2000-log.txt. It has technical notes and a checksum of every
game you played, no names.


If Frog2000 does not start
--------------------------
- "SD card not readable": check the card on a computer. It must be FAT32.
- The console stays dark: look into the folder "bios". It must hold BISRV.ASD
  and nothing else. Delete the folder and install again. Charge the console.
- Still dark: copy /system/fallback/BISRV.ASD over /bios/BISRV.ASD. It is the
  same system with a more cautious kernel. Games then always use the simple
  screen mode.
- For a report: make an empty file /system/frog2000-debug, start the console,
  wait 15 seconds, and send /system/frog2000-boot.log.


Going back to the stock firmware
--------------------------------
Copy the bisrv.asd from your backup to /bios on the card, in place of
BISRV.ASD. Keep it the only file there. (On Linux name it BISRV.ASD.) Frog2000
changes no other file of the stock firmware and nothing inside the console.
Keep /save if you want to come back.


Licences
--------
Frog2000's own code has the MIT licence, and so have its emulators for Super
NES, Genesis, Master System and Game Gear. Linux, the other emulators and the
libraries have their own; the texts are in /system/licenses. Whoever passes
this card on must also offer its complete source code. It is offered in the
same place as this card.

Data Frog, SF2000 and the names of consoles and games belong to their owners.
