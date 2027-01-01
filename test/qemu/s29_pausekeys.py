#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 29 (docs/design.md §6.5 "Buttons while the menu opens"): a quick "Down, A"
in the pause menu, meant as Load State, never saves over the state.

The menu opens in steps: the screen's mode is left (about 0.4 s in one piece,
on the panel model), it is drawn, then the battery save and the log's lines go
to the card.  In an early version a Down in that time was lost and the A alone
replaced the state.

A made-up game (sramrom.py) writes its battery RAM every 8.5 s, so that some
pauses have a battery save to write.  One state is saved; then the state must
stay the one it is, on two card models:

  menu   Down for 80 ms at 0 to 180 ms after the menu was drawn, A 180 ms
         after it: the state is loaded;
  chord  Down and A at 250 to 800 ms after Start+Select went down, so that
         they fall before the menu is on the screen, into its first moments,
         or after them: loaded, or nothing happens;
  burst  Down, Down, Up, A, each 90 ms down and 90 ms up, from 200 to 450 ms
         after the chord: loaded or nothing, also when the first Down is lost;
  slip   the A alone, so early that it may be the end of such a "Down, A":
         at 0 ms after the menu was drawn nothing happens or it saves; from
         500 ms on, and always while there is no state yet, it saves;
  slot   Right, A as above, meant as a save to the next slot: it goes there or
         nowhere, and the slot before keeps its state, also when the Right is
         lost because the battery save is being written;
  read   the console is switched off and on, so that the menu has to read the
         state from the card before it shows its picture: it looks at the pad at
         least every LOOK_MS meanwhile, also for the other slot.

Needs a QEMU with qemu-sf2000 patches 0009, 0011 and 0013.  FROG2000_PAUSEKEYS_REPORT=1 only
reports (to look at an older player), FROG2000_PAUSEKEYS_ONLY=read does the last case alone.  Artefacts: $OUT/test/s29-pausekeys/.
"""
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import sramrom  # noqa: E402

REPORT = os.environ.get("FROG2000_PAUSEKEYS_REPORT") == "1"
PANEL = {"panel-mcu": "on", "panel-oracle": "on"}
CARDS = {"normal": {}, "slow": {"SF2000_SDIO_SLOW": "rkb=2500,wkb=900,wus=3000,pus=2000"}}
ASKED = os.environ.get("FROG2000_PAUSEKEYS_CARDS", "normal slow").split()
ONLY_READ = os.environ.get("FROG2000_PAUSEKEYS_ONLY") == "read"
LOOK_MS = 40           # shorter than a quick press
READ = r"frog2000: state read slot=(\d) bytes=(\d+) pad_longest_ms=(\d+)"
DOUBT = r"frog2000: pause save not taken"


def outcome(m, mark):
    """What the keys did: saved, loaded or nothing (the menu closes for loaded alone)."""
    m.gsleep(2.0)
    if m.find(C.M_SAVE, since=mark):
        return "saved"
    if m.find(C.M_LOAD, since=mark):
        return "loaded"
    return "nothing"


def body(sc):
    C.need_real_launcher()
    C.need_players(["snes"])
    fails = []
    # no title databases, as in s26: the launcher's first identity cache must
    # not swallow the A that starts the game on the slow card
    base = C.overlay("s29-base")
    shutil.copytree(C.sd_tree(), base, dirs_exist_ok=True,
                    ignore=lambda d, names: ["titles"] if os.path.basename(d) == "system" else [])

    def check(cond, msg):
        sc.log(("ok: " if cond else "FAILED: ") + msg)
        if not cond:
            fails.append(msg)

    for card in ASKED:
        o = C.overlay("s29-" + card)
        C.put(o, "system/cores/frog2000-snes", src=C.player("snes"), mode=0o755)
        C.put(o, "rom/snes/keys.smc", data=sramrom.rom(512))
        img = C.image("s29-" + card, [base, C.debug_overlay(), o])

        def start(again=""):
            x = sc.machine(img, C.ASD, sub=card + again, props=PANEL, env=CARDS[card])
            C.boot_to_launcher(sc, x)
            C.wait_or_fail(x, C.M_SYSTEMS, 60)
            x.gsleep(2.0)
            C.launch(sc, x, "snes", "keys")
            C.first_frame(sc, x, "keys-" + card + again)
            x.gsleep(3.0)
            C.wait_or_fail(x, r"player screen enter mode=smooth r=0", 10, since=0)
            return x

        m = start()

        def leave(mark, r):
            if r == "loaded":
                C.wait_or_fail(m, C.M_PAUSE_RESUME, C.STEP_TIMEOUT, since=mark)
            else:
                C.resume(sc, m)
            # not always the same time after the game's last save
            m.gsleep(2.3)

        def menu(down, a, name, allowed, key="down"):
            """a, down: ms after the menu was drawn (None: no Down)"""
            mark = m.mark()
            m.chord(["start", "select"], hold_ms=100, gap_ms=1)
            C.wait_or_fail(m, C.M_PAUSE_DRAWN, C.STEP_TIMEOUT, since=mark)
            keys(m.guest_us(), down, a, key)
            r = outcome(m, mark)
            check(r in allowed, "%s, %s: %s" % (card, name, r))
            leave(mark, r)
            return r

        def keys(t0, down, a, key="down"):
            def at(ms):
                d = ms / 1e3 - (m.guest_us() - t0) / 1e6
                if d > 0:
                    m.gsleep(d)
            if down is not None:
                at(down)
                m.press(key, 80, 1)
            at(a)
            m.press("a", 80, 1)

        def read():
            """States in slots 1 and 2, then the first pause after a new start."""
            mark = m.mark()
            C.pause(sc, m)
            for slot in (1, 2):
                C.pause_slot(sc, m, slot, mark)
                m.gsleep(0.5)  # over a state, an A at once is not taken
                C.save_state(sc, m, back=False)
                m.gsleep(1.0)
            C.resume(sc, m)
            m.gsleep(1.0)
            m.quit(settle=0.5)
            n = start("-again")
            mark = n.mark()
            C.pause(sc, n)
            for k in (1, 2):
                x = C.wait_or_fail(n, READ, C.STEP_TIMEOUT, since=mark)
                check(int(x.group(3)) <= LOOK_MS, "%s, %s bytes of slot %s are read, a look at the pad every %s ms"
                      % (card, x.group(2), x.group(1), x.group(3)))
                if k == 1:
                    n.gsleep(0.5)
                    mark = n.mark()
                    n.press("left")
            C.resume(sc, n)
            n.quit(settle=0.5)

        if ONLY_READ:
            read()
            os.unlink(img)
            continue
        menu(None, 0, "no state yet, A at once", ("saved",))
        seen = []
        for d in (0, 30, 60, 90, 120, 150, 180):
            seen.append(menu(d, d + 180, "Down %d ms after the menu, A at %d" % (d, d + 180), ("loaded",)))
        for d, a in ((250, 450), (300, 500), (350, 550), (400, 600), (450, 650), (500, 700), (600, 800),
                     (300, 600), (400, 700)):
            mark = m.mark()
            t0 = m.guest_us()
            m.chord(["start", "select"], hold_ms=100, gap_ms=1)
            keys(t0, d, a)
            r = outcome(m, mark)
            op = m.find(C.M_PAUSE_OPEN, since=mark)
            dr = m.find(C.M_PAUSE_DRAWN, since=mark)
            check(r in ("loaded", "nothing"), "%s, Down %d ms after the chord, A at %d (menu drawn %d ms after it was "
                  "asked for): %s" % (card, d, a, (dr.guest - op.guest) * 1000, r))
            seen.append(r)
            leave(mark, r)
        for d in (200, 250, 300, 350, 400, 450):
            mark = m.mark()
            t0 = m.guest_us()
            m.chord(["start", "select"], hold_ms=100, gap_ms=1)
            m.gsleep(max(0, d / 1e3 - (m.guest_us() - t0) / 1e6))
            for k in ("down", "down", "up", "a"):
                m.press(k, 90, 90)
            r = outcome(m, mark)
            check(r in ("loaded", "nothing"), "%s, Down, Down, Up, A from %d ms after the chord: %s" % (card, d, r))
            leave(mark, r)
        for a in (0, 250):
            mark = m.mark()
            r = menu(None, a, "a state, A %d ms after the menu" % a, ("saved", "nothing"))
            sc.log("%s: %s" % (card, "noted: " + DOUBT if m.find(DOUBT, since=mark) else "not in doubt"))
        for a in (500, 900):
            menu(None, a, "a state, A %d ms after the menu" % a, ("saved",))
        for d in (0, 60, 120, 250, 0, 60):
            mark = m.mark()
            r = menu(d, d + 180, "Right %d ms after the menu, A at %d" % (d, d + 180), ("saved", "nothing"), "right")
            n = [int(x.group(1)) for x in m.find_all(C.M_SLOT, since=mark)]
            p = [int(x.group(1)) for x in m.find_all(r"state picture write seq=\d+ slot=(\d)", since=mark)]
            # The menu writes the battery save in one piece; a short press that falls into it is lost.  Then the player
            # must know that it may have missed one, and save nothing.
            lost = (len(n) == 1 and r == "nothing" and m.find(r"sram flush sync bytes=\d+ why=pause", since=mark) and
                    m.find(DOUBT, since=mark))
            check(p == [] if lost else len(n) == 2 and n[1] == n[0] % 4 + 1 and p == (n[1:] if r == "saved" else []),
                  "%s, Right, A: slot %s, saved to %s%s" % (card, n, p, " (Right fell into the battery save)" if lost else ""))
        sc.log("RESULT %s: %s" % (card, " ".join("%s=%d" % (k, seen.count(k)) for k in ("loaded", "nothing", "saved"))))
        read()
        os.unlink(img)
    if fails and not REPORT:
        raise C.Fail("; ".join(fails))
    return "%d cards" % len(ASKED)


if __name__ == "__main__":
    C.Scenario("s29-pausekeys", "a quick Down, A in the pause menu").run(body)
