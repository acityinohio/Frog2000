---
name: Something does not work
about: A game, the menu, sound, picture, saves or the start
labels: bug
---

**What happens, and what did you expect?**


**Which game and system?** (the name is enough; never attach the game)


**How to make it happen**

1.
2.

Does it happen every time? Does it also happen after switching off and on again?

**About your card and console**

- Frog2000 release or commit:
- Micro SD card (maker, size):
- When and where you bought the console, if you know:
- Is it on the charger, or what does the battery icon show?

**For pictures and sound:** a short film with a phone helps a lot. Hold the phone the same way up as
the console.

**The log**

Open the pause menu once or quit the game before you switch off; the notes about that game are
written then. Then attach `/system/frog2000-log.txt` from the card.

> The log has technical counters and a checksum of every game you played (`rom=`). It has no file
> names, but a released game can be recognised by its checksum. It has nothing else about you. If you would
> rather not post all of it, copy only the lines of the game in question.

**If the console does not start:** what do you see, and after how many seconds? What is in the
folder `/bios` of the card? Create an empty file `/system/frog2000-debug`, start once
more, wait 15 seconds, and attach `/system/frog2000-boot.log`.
