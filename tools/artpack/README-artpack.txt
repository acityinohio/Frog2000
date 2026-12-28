Frog2000 art pack
===============

This zip adds box art to the Frog2000 game lists. It is optional: Frog2000
works the same without it, and the proper game names come from the main
card (Frog2000-sdcard.zip) either way.


What is in it
-------------
  system/art/<system>.pak   box art (or the title screen when there is no
                            box scan) for about 15,500 games, released
                            and homebrew: Game Boy, Game Boy Color, Game
                            Boy Advance, NES, Super NES, Genesis,
                            Master System, Game Gear and PC Engine.
                            About 170 MB.
  system/licenses/          where the pictures and the game names come
                            from (the same two notes as on the main card)
  README-artpack.txt        this file


Where the pictures come from
----------------------------
The pictures are not Frog2000's own work. They are cover scans and
title-screen captures collected by the libretro-thumbnails project
(https://github.com/libretro-thumbnails), shrunk to fit the 144x192 art
box. The copyrights and trademarks in them belong to the games'
publishers. This pack was put together for your own console, to show the
covers of the games you play on it; please do not sell it or pass it on as
part of a product. Sources and versions:
system/licenses/titles-and-art-ATTRIBUTION.txt.


Installing
----------
1. Install Frog2000 first (Frog2000-sdcard.zip, see README-Frog2000.txt).
2. Unzip Frog2000-artpack.zip on your computer.
3. Copy everything inside it to the root (top level) of the same SD card,
   so that its "system" folder is merged with the card's "system" folder.
   The card needs about 170 MB free.
   - Windows: drag the contents onto the card and answer "Replace the
     files" if asked (only the two licence notes are already there, and
     they are the same).
   - Mac: do NOT drag the "system" folder in Finder. Finder replaces the
     whole folder, which deletes Frog2000's emulators. Use the Terminal
     instead (NO NAME is the card's name):
       unzip -o ~/Downloads/Frog2000-artpack.zip -d "/Volumes/NO NAME/"
   - Linux: cp -r Frog2000-artpack/. /media/<you>/<card name>/
4. Eject the card safely and switch the console on. A game Frog2000
   recognises shows its art as soon as its list opens.


Which games get art
-------------------
Frog2000 recognises a game by its ROM checksum (or by a No-Intro file name),
the same way it finds the game's proper name. Released games get art, and
so do many homebrew games that No-Intro lists (more than a third of them:
the picture collection has none for the rest); hacks, translations and
unlisted homebrew have none and show their name in the art box instead.


Your own art
------------
A picture of your own always wins over the pack:
/rom/<system>/art/<ROM file name without extension>.png (or .jpg). See
"Box art" in README-Frog2000.txt.


Removing it
-----------
Delete the folder /system/art/ from the card. The game names stay.
