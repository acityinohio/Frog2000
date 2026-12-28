#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 21 (README-Frog2000 "If the screen or sound goes wrong"): the
blind recovery.

L and R held while the console starts: every game of this power-on in Stock
and the sound driver in its safe behaviour (`safe=1`: the round-4 driver at
play time, no limiter in the player).  The user needs neither the screen nor
the sound for it, and nothing is kept for the next power-on.  The files of
earlier cards (sound and screen choice, screen state) are deleted at every
boot, held or not (frog_snd_retire).  Checks:

  held     a card with those files, L+R held from power-on until the
           launcher's first frame: "launcher safe power-on"; the game is in
           Stock ("reason=safe") and opens its stream with safe=1, its S
           lines say safe=1 and the driver's H lines safe=1 soft=0;
  not held the same card without the buttons: no safe line, the files are
           gone;
  relaunch with L+R held only after the first start (while the launcher
           runs and through a game's quit): not safe; the game plays with
           safe=0.

Needs the real launcher and a player for quicknes.
Artefacts: $OUT/test/s21-recover/.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

FILES = {
    "frogos-sound-choice": "sound=speakerb level=5 rev=1\n",
    "frogos-sound-choice.tmp": "sound=classic level=2 rev=1\n",
    "frogos-screen-choice": "mode=smooth rev=1 why=test\n",
    "frogos-screen-choice.tmp": "mode=straight rev=1 why=test\n",
    "frogos-screen-state": "rev=5 cap=smooth sdead=0 sban=0/0\n",
}
M_RESET = r"frog2000: launcher safe power-on held=\S+"
M_FIRST = r"frog2000: launcher first-frame"


def game_safe(sc, m, check, tag, want):
    """Start the NES game, pause, quit: the player's open line, S lines and
    the driver's H lines say safe=`want`."""
    mk = m.mark()
    C.launch(sc, m, "nes", os.path.splitext(os.path.basename(C.ROM_FOR["nes"]))[0])
    C.first_frame(sc, m, "nes-" + tag)
    m.gsleep(2.0)
    op = m.find(r"frog2000: audio open sound=(\S+) .*safe=(\d)", since=mk)
    check(op is not None and op.groups() == ("speakerb", want),
          "%s: the game opens the fixed set-up with safe=%s (%s)" % (tag, want, op.text if op else "-"))
    return op


def log_safe(sc, img, check, tag, want):
    lg = fq.pull(img, "/system/frog2000-log.txt", os.path.join(sc.dir, "frog2000-log-%s.txt" % tag))
    lines = open(lg).read().splitlines() if lg and os.path.exists(lg) else []
    ss = [x for x in lines if x.startswith("S ")]
    hs = [x for x in lines if x.startswith("H ")]
    soft = "0" if want == "1" else "1"
    check(ss and all(x.endswith(" safe=" + want) for x in ss) and hs and
          all((" safe=%s " % want) in x and (" soft=" + soft) in x for x in hs),
          "%s: S lines safe=%s, the driver's H lines safe=%s soft=%s" % (tag, want, want, soft))


def body(sc):
    fails = []

    def check(cond, msg):
        sc.log(("ok: " if cond else "FAILED: ") + msg)
        if not cond:
            fails.append(msg)

    C.need_real_launcher()

    def card(name, player=False):
        o = C.overlay("s21-" + name)
        for f, t in FILES.items():
            C.put(o, "system/" + f, data=t)
        trees = [C.sd_tree(), C.debug_overlay(), o]
        if player:
            C.need_players(["quicknes"])
            C.put(o, "system/cores/frog2000-quicknes", src=C.player("quicknes"), mode=0o755)
            trees.insert(2, C.rom_overlay(["nes"]))
        return C.image("s21-" + name, trees)

    def left(img):
        names = fq.ls(img, "/system") or []
        return sorted(f for f in FILES if f in names)

    # 1. held from power-on
    img = card("held", player=True)
    m = sc.machine(img, C.ASD, sub="held")
    m.start()
    m.hold(["l", "r"])
    C.wait_or_fail(m, M_RESET, C.BOOT_TIMEOUT + 60)
    C.wait_or_fail(m, M_FIRST, 60)
    m.release(["l", "r"])
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    m.gsleep(1.0)
    game_safe(sc, m, check, "held", "1")
    check(m.find(r"frog2000: player screen stock reason=safe") is not None, "held: the game is in Stock")
    C.pause(sc, m)
    m.gsleep(0.5)
    C.resume(sc, m)
    C.quit_game(sc, m, load_enabled=False)
    m.quit(settle=1.0)
    check(left(img) == [], "held: no old file is left on the card (%s)" % left(img))
    log_safe(sc, img, check, "held", "1")

    # 2. not held
    img = card("notheld")
    m = sc.machine(img, C.ASD, sub="notheld")
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    m.gsleep(1.0)
    check(m.find(M_RESET) is None, "not held: not safe")
    m.quit(settle=1.0)
    check(left(img) == [], "not held: the old files are gone too (%s)" % left(img))

    # 3. held only after the first start: through a game and its quit
    img = card("relaunch", player=True)
    m = sc.machine(img, C.ASD, sub="relaunch")
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    game_safe(sc, m, check, "relaunch", "0")
    C.pause(sc, m)
    m.gsleep(0.5)
    # L+R held from the pause menu's Quit through the launcher's restart
    m.hold(["l", "r"])
    mark = C.pause_select(sc, m, 1)
    C.wait_or_fail(m, C.M_QUIT, C.STEP_TIMEOUT, since=mark)
    ex = C.wait_or_fail(m, C.M_EXIT, C.STEP_TIMEOUT, since=mark)
    C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=ex.line.idx)
    m.gsleep(2.0)
    m.release(["l", "r"])
    check(m.find(M_RESET) is None, "relaunch: L+R held over a quit changes nothing")
    m.quit(settle=1.0)
    log_safe(sc, img, check, "relaunch", "0")

    if fails:
        raise C.Fail("%d check(s) failed, first: %s" % (len(fails), fails[0]))
    return "held: Stock, safe=1; not held and relaunch: normal, safe=0"


if __name__ == "__main__":
    C.Scenario("s21-recover", "blind recovery: L+R at power-on: Stock and the safe sound").run(body)
