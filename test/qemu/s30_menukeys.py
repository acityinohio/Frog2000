#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 30 (docs/design.md §5.4): the menu misses no button while it writes
which file is which game (/system/cache/<system>.ids) or while it opens a list,
however slow the card is.

The card of s26: 30 GB, full but for some 60 MB at its far end, FSInfo without a
hint, behind the slow card model (QEMU patch 0013).  The first write to it looks
for free space from the start of the card, more than a second in the simulator.
An early version did that in the menu's own loop, and a tap in that time was
lost.  Made-up games that no database knows, so that all of them are identified:
60 NES with a picture each, which the menu reads from the card meanwhile, and 5
Game Boy.  Every press is 70 ms, a quick one; three starts, each with a new card:

  list   the NES list is opened; from the moment its first write begins until it
         ends Down is tapped every 170 ms: each tap moves the cursor one line,
         without a pause of more than LIMIT_MS between two of them;
  leave  the same, but Down, B, Up, A: the cursor moves, the menu goes back and
         to Game Boy while the file is being written.  That list opens when the
         card lets it (the first write also makes the folder, and meanwhile FAT
         looks up no name; then two title databases are read), and is written too;
  open   Down four times right after the A that opens the NES list, for the first
         time after a change of the card: its databases are read whole.  Then, as
         soon as the first write begins, B, Up, A and three times Down, while
         the Game Boy list waits for the folder and opens: all of them count, and
         the menu is never longer than LOOK_MS without a look at the buttons.

A second start of the card then finds every game in the files.

FROG2000_MENUKEYS_REPORT=1 only reports (to look at an older launcher).
Artefacts: $OUT/test/s30-menukeys/<start>/
"""
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402
from s26_autosave import FREE, SIZE, SLOW, fill_card  # noqa: E402

REPORT = os.environ.get("FROG2000_MENUKEYS_REPORT") == "1"
CASES = os.environ.get("FROG2000_MENUKEYS_CASES", "list leave open").split()
NES, GB = 60, 5
HOLD_MS, GAP_MS = 70, 100
LIMIT_MS = 270         # from one move of the cursor to the next
LOOK_MS = 50           # shorter than a quick press
OPEN_MS = 250          # a list that opens faster would not show a press lost in it
LONG_S = 0.7           # a shorter first write would not show a loop that waits
BEGIN = r"frog2000: idcache write begin sys=%s n=(\d+)"
END = r"frog2000: idcache write end sys=%s n=(\d+) r=(-?\d+)"


def games():
    o, r = C.overlay("s30-games"), random.Random(30)
    for i in range(NES):
        C.put(o, "rom/nes/made up %02d.nes" % i, data=b"NES\x1a\x02\x01" + bytes(10) + r.randbytes(40 << 10))
        C.make_art(os.path.join(o, "rom/nes/art/made up %02d.png" % i), "made up %02d" % i, i)
    for i in range(GB):
        C.put(o, "rom/gb/made up %02d.gb" % i, data=r.randbytes(32 << 10))
    return o


def body(sc):
    C.need_real_launcher()
    if not os.path.isfile(os.path.join(C.sd_tree(), "system/titles/nes.db")):
        raise C.Skip("no title databases on the card tree: the launcher identifies nothing")
    trees = [C.sd_tree(), C.debug_overlay(), games()]
    fails = []

    def check(cond, msg):
        sc.log(("ok: " if cond else "FAILED: ") + msg)
        if not cond:
            fails.append(msg)

    def tap(m, key, pattern, wait=0.1):
        """One quick press: its marker, None when it was lost."""
        mark = m.mark()
        m.press(key, HOLD_MS, GAP_MS)
        x = m.find(pattern, since=mark)
        for _ in range(10):
            if x is None:                  # the log may lag behind the guest
                m.gsleep(wait / 10)
                x = m.find(pattern, since=mark)
        sc.log("%s: %s" % (key, "LOST" if x is None else "%.3f %s" % (x.guest, x.text)))
        return x

    def opened(m, sysid, downs, since):
        """Down so many times while the list opens: the cursor's line in the end."""
        for _ in range(downs):
            m.press("down", HOLD_MS, GAP_MS)
        x = m.find(r"frog2000: list open sys=%s ms=(\d+) longest_ms=(\d+) kept=(\d+)" % sysid, since=since)
        for _ in range(100):
            if x is None:
                m.gsleep(0.1)
                x = m.find(r"frog2000: list open sys=%s ms=(\d+) longest_ms=(\d+) kept=(\d+)" % sysid, since=since)
            if x or m.find(r"frog2000: screen=games sys=%s " % sysid, since=since):
                break
        m.gsleep(1.0)
        g = C.last(m, C.M_GAMES)
        at = int(g.group(2)) if g and g.group(1) == sysid else -1
        sc.log("RESULT open %s: %d times Down, the cursor on line %d; %s" % (sysid, downs, at, x.text if x else "no time"))
        check(at == downs, "open: %d of %d presses count while the %s list opens" % (at, downs, sysid))
        check(x is not None and int(x.group(1)) >= OPEN_MS, "open: it opens slowly enough to see it")
        check(x is not None and int(x.group(2)) <= LOOK_MS, "open: a look at the buttons every %d ms" % LOOK_MS)

    def opening(m):
        C.boot_to_launcher(sc, m)
        C.wait_or_fail(m, C.M_SYSTEMS, 60)
        m.gsleep(1.0)
        m.press("down", HOLD_MS, GAP_MS)
        C.wait_or_fail(m, r"frog2000: screen=systems sel=nes$", 10, since=0)
        m.gsleep(0.5)
        mark = m.mark()
        m.press("a", HOLD_MS, GAP_MS)
        opened(m, "nes", 4, mark)
        C.wait_or_fail(m, BEGIN % "nes", 120, since=0)
        mark = m.mark()
        for key in ("b", "up", "a"):
            m.press(key, HOLD_MS, GAP_MS)
        opened(m, "gb", 3, mark)
        for s, k in (("nes", NES), ("gb", GB)):
            e = C.wait_or_fail(m, END % s, 120, since=0)
            check(e.group(1) == str(k) and e.group(2) == "0", "open: the file of %s is written (%s)" % (s, e.text))

    for c in CASES:
        img = C.image("s30-" + c, trees, size=SIZE)
        n, free, cl = fill_card(img, FREE)
        sc.log("%s: card of %d clusters of %d KiB, %d free" % (c, n, cl // 1024, free))
        m = sc.machine(img, C.ASD, sub=c, env={"SF2000_SDIO_SLOW": SLOW})
        if c == "open":
            opening(m)
            m.gsleep(1.0)
            m.quit(settle=0.5)
            os.unlink(img)
            continue
        C.boot_to_launcher(sc, m)
        C.wait_or_fail(m, C.M_SYSTEMS, 60)
        m.gsleep(1.0)
        C.open_system(sc, m, "nes")
        b = C.wait_or_fail(m, BEGIN % "nes", 120, since=0)
        taps = []
        if c == "list":
            sel = int(C.last(m, C.M_GAMES).group(2))
            while not m.find(END % "nes", since=0) and len(taps) < 100:
                x = tap(m, "down", C.M_GAMES)
                taps.append(x if x and int(x.group(2)) == sel + 1 else None)
                sel = int(C.last(m, C.M_GAMES).group(2))
        else:
            for key, pat in (("down", C.M_GAMES), ("b", C.M_SYSTEMS), ("up", r"frog2000: screen=systems sel=gb$"),
                             ("a", r"frog2000: ident open sys=gb ")):
                taps.append(tap(m, key, pat, 5.0 if key == "a" else 0.1))
        e = C.wait_or_fail(m, END % "nes", 120, since=0)
        took = e.guest - b.guest
        check(e.group(1) == str(NES) and e.group(2) == "0", "%s: the file is written (%s)" % (c, e.text))
        check(took >= LONG_S, "%s: the first write takes long enough to see a loop that waits (%.2f s)" % (c, took))
        lost = sum(x is None for x in taps)
        # not the A: opening a list waits for the card
        seen = [x.guest for x in taps[:None if c == "list" else 3] if x and x.guest <= e.guest]
        gap = max([(b - a) * 1000 for a, b in zip(seen, seen[1:])], default=0)
        sc.log("RESULT %s: the write took %.2f s, %d taps, %d lost, longest pause between two moves %.0f ms"
               % (c, took, len(taps), lost, gap))
        check(len(taps) >= 4 and not lost, "%s: none of %d taps is lost (%d are)" % (c, len(taps), lost))
        check(len(seen) >= 3, "%s: %d of them were answered before the write was done" % (c, len(seen)))
        check(gap <= LIMIT_MS, "%s: no pause over %d ms between them (%.0f)" % (c, LIMIT_MS, gap))
        if c == "leave" and not lost:
            e = C.wait_or_fail(m, END % "gb", 120, since=0)
            check(e.group(1) == str(GB) and e.group(2) == "0", "leave: then the other list is written too (%s)" % e.text)
        m.gsleep(1.0)
        m.quit(settle=0.5)
        # the next start
        m = sc.machine(img, C.ASD, sub=c + "-again")
        C.boot_to_launcher(sc, m)
        C.wait_or_fail(m, C.M_SYSTEMS, 60)
        for s, k in (("nes", NES), ("gb", GB))[:1 if c == "list" or lost else 2]:
            C.open_system(sc, m, s)
            m.gsleep(1.0)
            check(m.find(r"frog2000: idcache load sys=%s n=%d$" % (s, k), since=0) is not None and
                  not m.find(r"frog2000: ident sys=%s " % s, since=0), "%s: the next start has all of %s from the file" % (c, s))
            m.press("b")
            m.gsleep(0.3)
        m.quit(settle=0.5)
        os.unlink(img)
    if fails and not REPORT:
        raise C.Fail("; ".join(fails))
    return "%d starts" % len(CASES)


if __name__ == "__main__":
    C.Scenario("s30-menukeys", "buttons while the menu writes its cache on a slow, full card").run(body)
