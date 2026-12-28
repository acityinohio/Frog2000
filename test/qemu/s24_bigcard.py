#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 24 bigcard: a new card without any game folder, and a card with
about 1500 games.

new:  the card exactly as the zip makes it ($FROG2000_SD_BASE).  The first
      screen says in plain words where games go.  Then a game is copied on
      (into a folder made by hand) and played: Save State makes /save/gb.
big:  made-up games: 500 Super NES (long, accented and Japanese names, two
      folders, some zipped), 300 GBA, 300 GB zips, 200 NES, 200 Genesis, of
      them one that runs.  Start, opening the list, holding Down, a page
      jump and the first naming run are timed in guest time (the model's card
      is faster than a real one); every game must get its entry in the
      name cache; a second start finds them all there; the last game of the list
      is started, and the list is back at it afterwards.
Artefacts: $OUT/test/s24-bigcard/*.png."""
import io
import os
import random
import sys
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

ROMS = os.environ.get("FROG2000_ROMS", os.path.join(fq.FROG2000, "build", "roms"))
WORDS = "Super Dragon Légende Étoile Ninja Über Straße Mañana Quest Racer World ポケット 伝説 Kingdom Championship".split()


def zipped(name, data):
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr(name, data)
    return b.getvalue()


def games(d):
    r, n = random.Random(24), {}
    for folder, sys_id, ext, k in (("roms/SNES", "snes", "smc", 300), ("rom/Super Nintendo", "snes", "sfc", 200),
                                   ("roms/Gameboy Advance", "gba", "gba", 300), ("roms/gb", "gb", "gb", 300),
                                   ("roms/NES", "nes", "nes", 200), ("rom/Sega Genesis", "genesis", "md", 200)):
        for i in range(k):
            name = " ".join(r.choice(WORDS) for _ in range(r.randint(1, 9))) + " %d (USA) [!]" % i
            data = r.randbytes(r.randint(8, 64) * 1024)
            z = ext == "gb" or (ext == "sfc" and i % 3 == 0)
            C.put(d, "%s/%s.%s" % (folder, name, "zip" if z else ext), data=zipped("rom." + ext, data) if z else data)
        n[sys_id] = n.get(sys_id, 0) + k
    # the last of its list, and it runs
    C.put(d, "roms/SNES/\uff5e last (USA).sfc", src=os.path.join(ROMS, "snes/gothicvania.sfc"))
    n["snes"] += 1
    return n


def new_card(sc):
    base = C.sd_tree(full=True)
    sc.check(sorted(set(os.listdir(base)) - {"bench"}) == ["README-Frog2000.txt", "bios", "system"], "the card as the zip makes it: %s"
             % sorted(os.listdir(base)))
    img = C.image("s24-new", [base, C.debug_overlay()])
    m = sc.machine(img, C.ASD, sub="new")
    C.boot_to_launcher(sc, m)
    s = C.wait_or_fail(m, C.M_SYSTEMS, 60)
    sc.check(s.group(1) == ("bench" if C.dev_image() else "none"),
             "a new card has no system yet, and Benchmark only in the development image (%s)" % s.text)
    m.gsleep(0.5)
    m.screendump("new-card.png", freeze=True)
    m.close()
    g = C.overlay("s24-one")
    C.put(g, "rom/gb/libbet.gb", src=os.path.join(ROMS, "gb/libbet.gb"))
    img = C.image("s24-one", [base, C.debug_overlay(), g])
    m = sc.machine(img, C.ASD, sub="one")
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    C.launch(sc, m, "gb", "libbet")
    C.first_frame(sc, m, "libbet")
    C.pause(sc, m)
    C.save_state(sc, m)
    m.gsleep(2.0)
    C.quit_game(sc, m)
    m.gsleep(1.0)
    m.close()
    d = os.path.join(sc.dir, "one-after")
    fq.pull_tree(img, "/", d)
    sc.check(os.path.getsize(os.path.join(d, "save/gb/libbet.sta")) > 1000 and os.path.isdir(os.path.join(d, "system/ui")) and
             os.path.isdir(os.path.join(d, "system/cache")),
             "the folders for saves, the menu and the names were made when needed")


def big_card(sc):
    d = C.overlay("s24-games")
    want = games(d)
    total = sum(want.values())
    img = C.image("s24-big", [C.sd_tree(full=True), C.debug_overlay(), d], size="512M")
    for turn in ("first", "second"):
        m = sc.machine(img, C.ASD, sub=turn)
        C.boot_to_launcher(sc, m)
        f = C.wait_or_fail(m, r"frog2000: launcher first-frame t_ms=(\d+)", 60)
        sc.log("%s start: list of systems at %s ms, %d games" % (turn, f.group(1), total))
        m.gsleep(1.0)
        m.screendump(turn + "-systems.png", freeze=True)
        C.goto_system(sc, m, "snes")
        mark, t = m.mark(), m.guest_us() / 1e3
        m.press("a")
        g = C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=mark)
        opened, took = g.guest, m.guest_us() / 1e3 - t
        sc.log("%s: the list of %d games is there %.0f ms after the press, the press included" % (turn, want["snes"], took))
        sc.check(took < 2500, "%s: opening the list takes no longer than 2.5 s" % turn)
        if turn == "first":
            m.gsleep(0.3)
            m.screendump("first-list.png", freeze=True)
            # scrolling while the names are being looked up
            mark = m.mark()
            m.hold(["down"])
            m.gsleep(4.0)
            m.release(["down"])
            m.gsleep(0.3)
            rows = [int(x.group(2)) for x in m.find_all(C.M_GAMES, since=mark)]
            x = m.find_all(C.M_GAMES, since=mark)
            gap = max((b.guest - a.guest for a, b in zip(x[1:], x[2:])), default=9)
            sc.log("4 s of Down: %d rows, longest wait %.0f ms" % (len(rows), gap * 1000))
            sc.check(len(rows) > 25 and gap < 0.25, "the list scrolls while the first naming run goes on")
            e = C.wait_or_fail(m, r"frog2000: idcache write end sys=snes n=%d r=0" % want["snes"], 900, since=0)
            sc.log("first naming run: %d games in %.1f s" % (want["snes"], e.guest - opened))
            known = len(m.find_all(r"frog2000: ident sys=snes ", since=0))
            sc.check(known == want["snes"], "every game was looked at once (%d)" % known)
            m.gsleep(0.5)
        else:
            sc.check(m.find(r"frog2000: idcache load sys=snes n=%d" % want["snes"], since=0) is not None,
                     "the second start has all names from the cache")
            m.gsleep(4.0)
            sc.check(not m.find_all(r"frog2000: ident sys=snes ", since=0), "... and reads no game again")
        # Up from the first line goes to the last one
        cur = C.last(m, C.M_GAMES)
        while int(cur.group(2)) > 0:
            mark = m.mark()
            m.press("l")
            cur = C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=mark)
        mark = m.mark()
        m.press("up")
        cur = C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=mark)
        sc.check(int(cur.group(2)) == want["snes"] - 1 and cur.group(3).endswith(" last (USA)"),
                 "%s: the list holds all %d games, sorted: %s" % (turn, want["snes"], cur.text))
        m.gsleep(0.3)
        m.screendump(turn + "-end.png", freeze=True)
        if turn == "second":
            m.list_shot = m.screendump("list.png", freeze=True)
            mark = m.mark()
            m.press("a")
            C.wait_or_fail(m, C.M_LAUNCH, C.STEP_TIMEOUT, since=mark)
            C.first_frame(sc, m, "last")
            _, back = C.quit_game(sc, m, load_enabled=False)
            sc.check(back.group(3) == cur.group(3), "back from the game at the same line")
            for s in ("gba", "gb", "nes", "genesis"):
                m.press("b")
                m.gsleep(0.5)
                C.open_system(sc, m, s)
                mark = m.mark()
                m.press("up")
                cur = C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=mark)
                sc.check(int(cur.group(2)) == want[s] - 1, "%s: all %d games are listed" % (s, want[s]))
        sc.check(not m.find_all(C.M_TOAST, since=0), "%s: no \"Too many games\"" % turn)
        m.gsleep(1.0)
        m.close()


def body(sc):
    C.need_real_launcher()
    C.need_players(["gambatte", "snes9x2005"])
    new_card(sc)
    big_card(sc)
    return "a new card and 1500 games"


if __name__ == "__main__":
    C.Scenario("s24-bigcard", "a new card without folders; a card with about 1500 games").run(body)
