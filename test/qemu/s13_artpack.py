#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 13: the card with and without the optional art pack
(Frog2000-artpack.zip: /system/art/<sys>.pak, docs/design.md §5.4).

/rom/<sys>/ holds one homebrew test ROM per system, stored under the
No-Intro file name of a released game ("Super Mario Bros. (World).nes"):
the launcher identifies it by its file name (no ROM I/O), so the real title
database and art pack are exercised without any commercial ROM.

Boot 1, the main card as shipped (title databases, no /system/art): every
list opens with the proper title (tags removed) and art=missing.
Boot 2, the same card plus the real art packs ($FROG2000_ARTPACK_DIR/art,
default $OUT/artpack/art): every list's first games marker is already
art=loaded (no pending frame, no name flash), the art slot holds a picture
(many colours), each system's picture differs; then the NES game is
launched and quit, and the list comes back with art=loaded at once.
Needs the real launcher and frog2000-quicknes.
Artefacts: $OUT/test/s13-artpack/{nopack-<sys>.png,pack-<sys>.png,sheet.png}
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

ARTPACK = os.environ.get("FROG2000_ARTPACK_DIR", os.path.join(C.OUT, "artpack"))
SLOT = (172, 26, 172 + 144, 26 + 192)
# system -> (No-Intro game name, file extension, title shown)
GAMES = {
    "gb": ("Tetris (World) (Rev 1)", ".gb", "Tetris"),
    "gbc": ("Shantae (USA)", ".gbc", "Shantae"),
    "gba": ("Golden Sun (USA, Europe)", ".gba", "Golden Sun"),
    "nes": ("Super Mario Bros. (World)", ".nes", "Super Mario Bros."),
    "snes": ("Super Metroid (Japan, USA) (En,Ja)", ".sfc", "Super Metroid"),
    "genesis": ("Sonic The Hedgehog 2 (World)", ".md", "Sonic The Hedgehog 2"),
    "sms": ("Alex Kidd in Miracle World (USA, Europe)", ".sms", "Alex Kidd in Miracle World"),
    "gg": ("Sonic Blast (World)", ".gg", "Sonic Blast"),
    "pce": ("Bonk's Adventure (USA)", ".pce", "Bonk's Adventure"),
}
M_GAMES_T = r'frog2000: screen=games sys=(\S+) sel=(\d+) key="([^"]*)" art=(\w+)(?: title="([^"]*)")?'


def name_hash(s):
    h = 0xcbf29ce484222325
    for b in s.encode():
        if 65 <= b <= 90:
            b += 32
        h = ((h ^ b) * 0x100000001b3) & 0xffffffffffffffff
    return h


def pack_has(sysid, game):
    p = os.path.join(ARTPACK, "art", sysid + ".pak")
    with open(p, "rb") as f:
        d = f.read()
    n_name, off_name = struct.unpack_from("<I", d, 24)[0], struct.unpack_from("<I", d, 36)[0]
    want = name_hash(game)
    return any(struct.unpack_from("<Q", d, off_name + 12 * i)[0] == want for i in range(n_name))


def roms():
    d = C.overlay("s13-roms")
    for s, (game, ext, _t) in GAMES.items():
        C.put(d, "rom/%s/%s%s" % (s, game, ext), src=C.rom_file(s))
    C.put(d, "system/cores/frog2000-quicknes", src=C.player("quicknes"), mode=0o755)
    return d


def pack_overlay():
    d = C.overlay("s13-artpack")
    for s in GAMES:
        C.put(d, "system/art/%s.pak" % s, src=os.path.join(ARTPACK, "art", s + ".pak"))
    return d


def visit(sc, m, tag, want_art):
    shots, slots = [], {}
    for s in C.SYSTEMS:
        game, _ext, title = GAMES[s]
        mark = m.mark()
        C.goto_system(sc, m, s)
        m.press("a")
        g = C.wait_or_fail(m, M_GAMES_T, C.STEP_TIMEOUT, since=mark)
        sc.check(g.group(1) == s and g.group(3) == game, "%s %s: list opens on %s (%s)" % (tag, s, game, g.text))
        sc.check(g.group(5) == title, "%s %s: proper title %r from the database (%s)" % (tag, s, title, g.group(5)))
        sc.check(g.group(4) == want_art, "%s %s: first games marker art=%s (%s)" % (tag, s, want_art, g.group(4)))
        p = m.screendump("%s-%s.png" % (tag, s), freeze=True)
        shots.append(p)
        slots[s] = fq.crop_hash(p, SLOT)
        if want_art == "loaded":
            from PIL import Image
            im = Image.open(p).convert("RGB").crop(SLOT)
            ncol = len(im.getcolors(1 << 24) or ())
            sc.check(ncol >= 40, "%s %s: the art slot holds a picture (%d colours)" % (tag, s, ncol))
        mark = m.mark()
        m.press("b")
        C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark)
    pend = [h.text for h in m.find_all(r'frog2000: screen=games .* art=pending', since=0)]
    sc.check(not pend, "%s: never art=pending (identified by file name, no flash): %s" % (tag, pend[:2]))
    return shots, slots


def body(sc):
    C.need_real_launcher()
    C.need_players(["quicknes"])
    base = C.sd_tree()
    if not os.path.isdir(os.path.join(base, "system/titles")):
        raise C.Skip("the base card %s has no /system/titles (mksd.sh without title databases)" % base)
    for s, (game, _e, _t) in GAMES.items():
        p = os.path.join(ARTPACK, "art", s + ".pak")
        if not os.path.isfile(p):
            raise C.Skip("no art pack %s (tools/artpack/build.sh)" % p)
        if not pack_has(s, game):
            raise C.Fail("%s.pak has no art for %r" % (s, game))
    r = roms()
    # boot 1: the main card as shipped, no art pack
    img = C.image("s13-nopack", [base, C.debug_overlay(), r])
    m = sc.machine(img, C.ASD)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    shots0, slots0 = visit(sc, m, "nopack", "missing")
    m.close()
    # boot 2: with the art pack
    img = C.image("s13-pack", [base, C.debug_overlay(), r, pack_overlay()], size="512M")
    m = sc.machine(img, C.ASD)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    shots1, slots1 = visit(sc, m, "pack", "loaded")
    sc.check(len(set(slots1.values())) == len(slots1), "each system shows its own picture")
    sc.check(not (set(slots1.values()) & set(slots0.values())), "pictures differ from the no-pack name panels")
    # play the NES game and come back: art at once
    ln = C.launch(sc, m, "nes", GAMES["nes"][0])
    sc.check(ln.group(2) == "quicknes", "nes launches quicknes (%s)" % ln.text)
    C.first_frame(sc, m, "pack-nes-game")
    m.gsleep(1.0)
    ex, back = C.quit_game(sc, m, load_enabled=False)
    sc.check(ex.group(1) == "0", "player exit status=0 (%s)" % ex.text)
    sc.check(re.search(r"art=loaded", back.text) is not None, "back on the list with its art at once (%s)" % back.text)
    m.close()
    fq.contact_sheet(shots0 + shots1, os.path.join(sc.dir, "sheet.png"), cols=6,
                     labels=["no pack " + s for s in C.SYSTEMS] + ["pack " + s for s in C.SYSTEMS])
    return "titles on both boots; art=missing without the pack, art=loaded at once with it (%d systems)" % len(C.SYSTEMS)


if __name__ == "__main__":
    C.Scenario("s13-artpack", "the card with and without the art pack").run(body)
