#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tools/artpack/test_artpack.py [--built DIR] [--mutants]

Tests of the art-pack thumbnail lookup (artpack.py match_thumbs and the
borrowing guard), offline on a synthetic listing:

  * a DB game is looked up under its game name, then under its ROM name
    stems (homebrew / aftermarket thumbnails are filed under the ROM name:
    game "Miniplanets Remix (World)", ROM "Miniplanets Remix (World)
    (Aftermarket) (Unl).md"), box before title;
  * the loose match (ASCII case, (Aftermarket)/(Unl)/(Homebrew) tags) takes
    only a thumbnail no other DB name matches exactly, only when its key
    belongs to one DB name, and only when it is unique (else reported);
  * a count-titled multi-cart ("4 in 1 (Europe) (4B-009, Sachen)") never
    borrows another cartridge's art;
  * a homebrew game (all ROMs tagged (Aftermarket)/(Homebrew)) with no other
    art takes a homebrew-tagged thumbnail of the same title, i.e. another
    version or demo of it (version_thumbs: "Thwaite (World) (Proto 4)" ->
    "Thwaite (World) (v0.04) (Aftermarket) (Unl)"), box first, a release
    before a pre-release, the latest name first.

--built DIR (default $OUT/artpack when it holds a build): also checks the
built packs: no DB game with a thumbnail (game name, ROM stem or loose) is
without a pack image unless its picture failed to decode; games whose art
only the ROM-stem or loose lookup finds (Tobu Tobu Girl, Miniplanets
Remix, ...) have art.

--parity: also builds lib/src/frog_title.c for the host and checks
that it computes the loose match's keys exactly as artpack.py does, for
every name of the DATs and for random ones.

--mutants: runs the offline tests against mutated copies of artpack.py
(stem fallback removed, loose match removed, loose match without the
owner guard, multi-cart guard removed, stems tried before the game name,
other-version art without its homebrew guards or ranking); each must FAIL.  The real file is
never modified.  Exit 0 only when every test passes (and every mutant is
caught).
"""
import ctypes
import glob
import importlib.util
import os
import random
import shutil
import struct
import subprocess
import sys
import tempfile

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
HERE = os.path.dirname(os.path.abspath(__file__))
AP = os.environ.get("ARTPACK_PY", os.path.join(HERE, "artpack.py"))
OUT = os.environ.get("OUT") or os.environ.get("FROG2000_OUT") or \
    FROG2000 + "/build/out"

FAILS = []
CHECKS = [0]


def ok(cond, msg):
    CHECKS[0] += 1
    if not cond:
        FAILS.append(msg)
        print("  FAIL:", msg)
    return cond


def load(path):
    spec = importlib.util.spec_from_file_location("artpack_under_test", path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


# ---- offline unit tests ----------------------------------------------------------
def t_lookup(ap):
    """game name, then ROM stems; box before title; sanitising."""
    files = {p: ("100644", "sha-" + p) for p in [
        "Named_Boxarts/Miniplanets Remix (World) (Aftermarket) (Unl).png",
        "Named_Titles/Miniplanets Remix (World) (Aftermarket) (Unl).png",
        "Named_Boxarts/Tetris (World) (Rev 1).png",
        "Named_Titles/Tetris (World) (Rev 1).png",
        "Named_Titles/Thwaite (World) (Proto 2).png",
        "Named_Boxarts/Thwaite (World) (Proto 2) (Aftermarket) (Unl).png",
        "Named_Titles/Bill _ Ted (USA) (Unl).png",
        "Named_Boxarts/Nothing Here (USA).png",
        "Named_Boxarts/Order (World).png",
        "Named_Boxarts/Order (World) (Aftermarket) (Unl).png",
    ]}
    names = ["Miniplanets Remix (World)", "Tetris (World) (Rev 1)", "Thwaite (World) (Proto 2)",
             "Bill & Ted (USA)", "No Art (Japan)", "Order (World)"]
    stems = {"Miniplanets Remix (World)": ["Miniplanets Remix (World) (Aftermarket) (Unl)"],
             "Tetris (World) (Rev 1)": ["Tetris (World) (Rev 1)"],
             "Thwaite (World) (Proto 2)": ["Thwaite (World) (Proto 2) (Aftermarket) (Unl)"],
             "Bill & Ted (USA)": ["Bill & Ted (USA) (Unl)"],
             "No Art (Japan)": ["No Art (Japan)"],
             "Order (World)": ["Order (World) (Aftermarket) (Unl)"]}
    ok(ap.thumb_candidates("Bill & Ted (USA)", ["Bill & Ted (USA) (Unl)", "Bill & Ted (USA)"]) ==
       ["Bill _ Ted (USA).png", "Bill _ Ted (USA) (Unl).png"],
       "thumb_candidates: game name first, then ROM stems, sanitised, deduplicated")
    m, amb = ap.match_thumbs(names, stems, files)
    ok(m.get("Miniplanets Remix (World)") == [
        ("Named_Boxarts/Miniplanets Remix (World) (Aftermarket) (Unl).png", "box", "stem"),
        ("Named_Titles/Miniplanets Remix (World) (Aftermarket) (Unl).png", "title", "stem")],
       "homebrew game finds its box and title under the ROM name stem: %r"
       % m.get("Miniplanets Remix (World)"))
    ok(m.get("Tetris (World) (Rev 1)") == [
        ("Named_Boxarts/Tetris (World) (Rev 1).png", "box", "name"),
        ("Named_Titles/Tetris (World) (Rev 1).png", "title", "name")],
       "game-name lookup unchanged: %r" % m.get("Tetris (World) (Rev 1)"))
    ok((m.get("Thwaite (World) (Proto 2)") or [None])[0] ==
       ("Named_Boxarts/Thwaite (World) (Proto 2) (Aftermarket) (Unl).png", "box", "stem"),
       "box under the stem beats the title under the game name: %r"
       % m.get("Thwaite (World) (Proto 2)"))
    ok(m.get("Bill & Ted (USA)") == [("Named_Titles/Bill _ Ted (USA) (Unl).png", "title", "stem")],
       "stems go through thumb_name (& -> _): %r" % m.get("Bill & Ted (USA)"))
    ok("No Art (Japan)" not in m, "a game without a thumbnail gets none")
    ok("Named_Boxarts/Nothing Here (USA).png" not in {p for cl in m.values() for p, _k, _h in cl},
       "a thumbnail of no DB game is never used")
    ok(m.get("Order (World)") == [("Named_Boxarts/Order (World).png", "box", "name")],
       "the game name beats a ROM stem when both have a thumbnail: %r" % m.get("Order (World)"))
    ok(amb == [], "no ambiguity in the plain case: %r" % amb)


def t_loose(ap):
    """case / release-tag loose match, with its guards."""
    files = {p: ("100644", "sha-" + p) for p in [
        "Named_Boxarts/WWF Wrestlemania (USA).png",              # case only
        "Named_Titles/Driar (World) (Aftermarket) (Unl).png",    # tags only
        "Named_Boxarts/Puzzli (World) (v1.1) (Aftermarket) (Homebrew).png",
        "Named_Boxarts/Twin (World).png",                        # two DB owners
        "Named_Boxarts/Dup (USA) (Unl).png",                     # two thumbnails
        "Named_Boxarts/DUP (USA).png",
        "Named_Boxarts/Taken (Europe) (Unl).png",                # exact match of another name
        "Named_Boxarts/Pirate (Asia) (Unl).png",                 # (Pirate) is not loose
    ]}
    names = ["WWF WrestleMania (USA)", "Driar (World)", "Puzzli (World) (v1.1)",
             "Twin (World) (Unl)", "TWIN (World) (Aftermarket)", "Dup (USA)",
             "Taken (Europe)", "Taken (Europe) (Unl)", "Pirate (Asia) (Pirate)"]
    stems = {n: [n] for n in names}
    m, amb = ap.match_thumbs(names, stems, files)
    ok(m.get("WWF WrestleMania (USA)") == [("Named_Boxarts/WWF Wrestlemania (USA).png", "box", "loose")],
       "case-only difference matches loosely: %r" % m.get("WWF WrestleMania (USA)"))
    ok(m.get("Driar (World)") == [("Named_Titles/Driar (World) (Aftermarket) (Unl).png", "title", "loose")],
       "(Aftermarket) (Unl) tags ignored by the loose match: %r" % m.get("Driar (World)"))
    ok(bool(m.get("Puzzli (World) (v1.1)")), "(Homebrew) tag ignored by the loose match")
    ok("Twin (World) (Unl)" not in m and "TWIN (World) (Aftermarket)" not in m,
       "a loose key two DB names share matches neither")
    ok("Dup (USA)" not in m and any(a[0] == "Dup (USA)" for a in amb),
       "two thumbnails with one loose key: no match, reported as ambiguous (%r)" % amb)
    ok(m.get("Taken (Europe) (Unl)") == [("Named_Boxarts/Taken (Europe) (Unl).png", "box", "name")] and
       "Taken (Europe)" not in m,
       "a thumbnail another DB name matches exactly is not taken loosely: %r / %r"
       % (m.get("Taken (Europe) (Unl)"), m.get("Taken (Europe)")))
    ok("Pirate (Asia) (Pirate)" not in m, "(Pirate) is a different release: no loose match")


def t_names(ap):
    """the loose match table: which release a file name stands for, and which names wait for the hash."""
    ents = [(g, r, 1, i + 1) for i, (g, r) in enumerate([
        ("Plain (USA)", "Plain (USA).nes"), ("Plain (Japan)", "Plain (Japan).nes"),
        ("Plain (Europe) (Rev 1)", "Plain (Europe) (Rev 1).nes"), ("Plain (Europe)", "Plain (Europe).nes"),
        ("Pictured (USA)", "Pictured (USA).nes"), ("Pictured (Europe)", "Pictured (Europe).nes"),
        ("Copied (Japan)", "Copied (Japan).nes"), ("Copied (USA) (Pirate)", "Copied (USA) (Pirate).nes"),
        ("Early (USA) (Proto)", "Early (USA) (Proto).nes"), ("Early (Europe)", "Early (Europe).nes"),
        ("Tetris (USA)", "Tetris (USA).nes"), ("Tetris (USA) (Unl)", "Tetris (USA) (Unl).nes"),
        ("Twice (Asia) (Unl)", "Twice (Asia) (Unl).nes"), ("Twice (Taiwan) (Unl)", "Twice (Taiwan) (Unl).nes"),
        ("4 in 1 (Asia) (Unl)", "4 in 1 (Asia) (Unl).nes"), ("4-in-1 (Taiwan) (Unl)", "4-in-1 (Taiwan) (Unl).nes"),
        ("Head - One (USA)", "Head - One (USA).nes"), ("Head - One (Europe)", "Head - One (Europe).nes"),
        ("Many - One (USA)", "Many - One (USA).nes"), ("Many - Two (USA)", "Many - Two (USA).nes"),
        ("Taken - Sequel (USA)", "Taken - Sequel (USA).nes"), ("Taken (USA)", "Taken (USA).nes"),
        ("Legend of Zelda, The - Third (USA)", "Legend of Zelda, The - Third (USA).nes"),
        ("Told 2 - Coins (USA)", "Told 2 - Coins (USA).nes"), ("Told 2 - Kinka (Japan)", "Told 2 - Kinka (Japan).nes"),
        ("Sold 2 - One (USA, Japan)", "Sold 2 - One (USA, Japan).nes"),
        ("Sold 2 - Two (Japan)", "Sold 2 - Two (Japan).nes"),
        ("Tale - Coins (USA)", "Tale - Coins (USA).nes"), ("Tale - Kinka (Japan)", "Tale - Kinka (Japan).nes"),
        ("Pets - Red Version (USA)", "Pets - Red Version (USA).nes"),
        ("Pets Red (Asia) (Pirate)", "Pets Red (Asia) (Pirate).nes"),
        ("Pets - Yellow Version - Special (USA)", "Pets - Yellow Version - Special (USA).nes")])]
    pics = {n: i for i, n in enumerate(sorted({g for g, _r, _s, _c in ents} - {"Pictured (USA)"}))}
    tab, n = ap.loose_table("nes", ents, pics.get)

    def get(name, reg=""):
        k = ap.loose_title(name)
        return (tab.get(ap.loose_hash(k, reg)) if reg else None) or tab.get(ap.loose_hash(k))
    for name, reg, want, why in [
            ("plain", "", "Plain (USA)", "USA first"), ("plain", "e", "Plain (Europe)", "the region, plain release"),
            ("plain", "j", "Plain (Japan)", "the region"), ("plain", "k", "Plain (USA)", "a region without a release"),
            ("pictured", "", "Pictured (Europe)", "the release with a picture"),
            ("copied", "", "Copied (Japan)", "licensed before pirate"),
            ("copied", "u", "Copied (Japan)", "a pirate copy never displaces it"),
            ("early", "", "Early (Europe)", "a release before a prototype"),
            ("tetris", "", None, "different games of one name wait"),
            ("tetris", "u", "Tetris (USA)", "a region decides between them"),
            ("twice", "", None, "unlicensed games with different pictures wait"),
            ("4 in 1", "", None, "multi-carts wait"),
            ("head", "", "Head - One (USA)", "a unique title without its subtitle"),
            ("head", "e", "Head - One (Europe)", "and its region"),
            ("many", "", None, "a shared start names no game"),
            ("taken", "", "Taken (USA)", "the game of that name, not the sequel"),
            ("Zelda - Third", "", "Legend of Zelda, The - Third (USA)", "the short name people use"),
            ("told 2", "", "Told 2 - Coins (USA)", "one numbered game, a subtitle for each region"),
            ("told 2", "j", "Told 2 - Kinka (Japan)", "and the one of the region"),
            ("sold 2", "", None, "two numbered games of one region"),
            ("tale", "", None, "no number: may be two games of a series"),
            ("pets red", "", "Pets - Red Version (USA)", "without its Version, before a pirate game of that name"),
            ("pets yellow", "", "Pets - Yellow Version - Special (USA)", "and with a subtitle behind it"),
            ("nothing", "", None, "no such title")]:
        ok(get(name, reg) == want, "%s [%s] -> %r, wanted %r (%s)" % (name, reg, get(name, reg), want, why))
    ok({x for x in ("plain", "head", "many", "taken", "tetris", "told2") if ap.loose_hash(x, "-") in tab} ==
       {"taken", "told2"},
       "only a title several games start with is marked as such")
    # pictures.tsv: a build without the pack gets the same table
    bare = ap.loose_table("nes", ents)[0]
    ch = ap.choices_of(tab, bare)
    text = ap.CHOICES_HEAD + ap.choices_text("nes", 7, ch) + ap.choices_text("gb", 8, {1: "Other"})
    ok(bare != tab and None in ch.values() and any(ch.values()) and
       ap.choices_apply(bare, ap.choices_read(text, "nes", 7)) == tab, "the pictures' choices, written and read, give the same table")
    ok(ap.choices_read(text, "nes", 8) is None and ap.choices_read(text, "gba", 7) is None,
       "choices made from another DAT are not used")
    # the file: readers without the loose match see the same database
    old, _ = ap.build_tdb(3, ents, 7)
    new, _ = ap.build_tdb(3, ents, 7, tab)
    so, sl = struct.unpack_from("<II", new, 44)
    osl = struct.unpack_from("<I", old, 48)[0]
    ok(new[64:so] == old[64:so] and new[so:so + osl] == old[so:so + osl] and so + sl == len(new),
       "the tables and names are unchanged, the loose table lies behind them in the string area")
    pos, cnt, ver, magic = struct.unpack("<III4s", new[-16:])
    tabs = [struct.unpack_from("<II", new, so + pos + 8 * i) for i in range(cnt)]
    ok(magic == b"FTDL" and ver == 1 and cnt == len(tab) and pos % 4 == 0 and tabs == sorted(tabs),
       "footer and sorted table")


def t_codes(ap):
    """the code of a Game Boy Advance header: which game it names"""
    def game(name, *serials):
        return 'game (\n\tname "%s"\n%s\trom ( name "%s.gba" size 4 crc 00000001%s )\n)\n' % (
            name, "".join('\tserial "%s"\n' % s for s in serials), name, "".join(' serial "%s"' % s for s in serials))
    codes = ap.parse_codes("clrmamepro (\n)\n\n" + "\n".join([
        game("One (USA) (Rev 1)", "AONE"), game("One (USA)", "AONE"), game("One (USA) (Virtual Console)", "AONE"),
        game("Two (Europe)", "ATWP"), game("Two (Europe) (Proto)", "ATWP"), game("Other (USA) (Proto)", "ATWP"),
        game("Mine (World) (Aftermarket) (Unl)", "AMIE"), game("Left (USA)", "ASAE"), game("Right (USA)", "ASAE"),
        game("Long (USA)", "AGB-ALNE"), game("Bare (USA)")]))
    ok(codes.get("AONE") == ["One (USA) (Rev 1)", "One (USA)", "One (USA) (Virtual Console)"] and "ASAE" in codes and
       len(codes) == 5, "serials of the DAT, each game once: %r" % codes)
    tab = ap.code_table(codes)
    ok(tab == {ap.loose_hash("AONE", "#"): "One (USA)", ap.loose_hash("ATWP", "#"): "Two (Europe)"},
       "the plain release; no homebrew, prototypes, codes of two games, or serials that are no code: %r" % tab)


def t_parity(ap, dats):
    """the loose key: frog_title_loose() (C, built here) against loose_title() on every DAT name and on noise."""
    lib = os.path.join(HERE, "..", "..", "lib")
    tmp = tempfile.mkdtemp(prefix="artpack-parity-")
    try:
        so = os.path.join(tmp, "title.so")
        subprocess.run([os.environ.get("HOSTCC", "gcc"), "-shared", "-fPIC", "-O1", "-std=c11", "-DFROG_HOST",
                        "-I" + lib + "/include", "-I" + lib + "/src", "-I" + lib + "/third_party/stb", "-o", so] +
                       [os.path.join(lib, "src", f) for f in
                        ("frog_title.c", "frog_ab.c", "frog_sys.c", "frog_stb.c", "frog_hw.c")] +
                       ["-Wl,--unresolved-symbols=ignore-all"], check=True)
        fn = ctypes.CDLL(so, mode=os.RTLD_LAZY).frog_title_loose
        fn.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t]
        names = set()
        for d in dats:
            for g, rom, _s, _c in ap.parse_dat(open(d, encoding="utf-8").read()):
                names |= {g, ap.strip_ext(rom)}
        n_dat = len(names)
        rnd = random.Random(1)
        parts = ["the", "a", "an", " ", ",", "'", "n", "x", "ii", "v", "1.1", " v1.0b", "(", ")", "[", "]", "-",
                 "_", "The ", "Disney's ", "&", "+", ".", "9", "Brothers"]
        names |= {"".join(rnd.choice(parts) for _ in range(rnd.randint(1, 9))) for _ in range(50000)}
        buf, bad = ctypes.create_string_buffer(300), []
        for x in sorted(names):
            if x.isascii():
                fn(x.encode(), buf, 300, None, 0)
                if buf.value.decode() != ap.loose_title(x):
                    bad.append((x, buf.value, ap.loose_title(x)))
        ok(not bad, "%d of %d keys differ: %r" % (len(bad), len(names), bad[:3]))
        print("  %d DAT names, %d in all" % (n_dat, len(names)))
    finally:
        shutil.rmtree(tmp)


def t_multicart(ap):
    """count-titled multi-carts never borrow; other titles still do."""
    ok(bool(ap.MULTICART.search(ap.base_title("4 in 1 (Europe) (4B-009, Sachen)"))),
       "'4 in 1 (...)' is a count-titled multi-cart")
    ok(bool(ap.MULTICART.search(ap.base_title("Super Game 4-in-1 (Asia) (En) (KG-410) (Pirate)"))),
       "'Super Game 4-in-1' is a count-titled multi-cart")
    ok(not ap.MULTICART.search(ap.base_title("2 in 1 - V-Rally 3 + Stuntman (Europe)")),
       "a multi-cart titled by its games may borrow")
    ok(not ap.MULTICART.search(ap.base_title("Tetris (World) (Rev 1)")), "Tetris is no multi-cart")


def t_version(ap):
    """homebrew other-version art: guards and ranking."""
    files = {p: ("100644", "sha-" + p) for p in [
        "Named_Titles/Thwaite (World) (v0.01) (Aftermarket) (Unl).png",
        "Named_Titles/Thwaite (World) (v0.04) (Aftermarket) (Unl).png",
        "Named_Titles/Thwaite (World) (v0.03) (Aftermarket) (Unl).png",
        "Named_Boxarts/Shera (World) (Demo) (Aftermarket) (Unl).png",
        "Named_Boxarts/Shera (USA, Europe) (Aftermarket) (Unl).png",
        "Named_Titles/Shera (USA, Europe) (Aftermarket) (Unl).png",
        "Named_Boxarts/Puzzle (USA).png",                       # not homebrew-tagged
        "Named_Boxarts/Retail (World) (Aftermarket) (Unl).png",
        "Named_Boxarts/4 in 1 (World) (Aftermarket) (Unl).png",
        "Named_Boxarts/Thwaite Deluxe (World) (Aftermarket) (Unl).png",  # other title
    ]}
    names = ["Thwaite (World) (Proto 4)", "Shera (World) (Demo 1)", "Puzzle (World) (Aftermarket)",
             "Retail (Europe)", "4 in 1 (World) (Proto)", "Half (World) (Proto)"]
    stems = {"Thwaite (World) (Proto 4)": ["Thwaite (World) (Proto 4) (Aftermarket) (Unl)"],
             "Shera (World) (Demo 1)": ["Shera (World) (Demo 1) (Aftermarket) (Unl)"],
             "Puzzle (World) (Aftermarket)": ["Puzzle (World) (Aftermarket) (Unl)"],
             "Retail (Europe)": ["Retail (Europe)"],
             "4 in 1 (World) (Proto)": ["4 in 1 (World) (Proto) (Aftermarket) (Unl)"],
             "Half (World) (Proto)": ["Half (World) (Proto) (Aftermarket) (Unl)", "Half (World) (Proto)"]}
    v = ap.version_thumbs(names, stems, files)
    ok((v.get("Thwaite (World) (Proto 4)") or [None])[0] ==
       ("Named_Titles/Thwaite (World) (v0.04) (Aftermarket) (Unl).png", "title"),
       "Thwaite proto takes the latest version's title screen: %r" % v.get("Thwaite (World) (Proto 4)"))
    ok(len(v.get("Thwaite (World) (Proto 4)", ())) == 3 and
       all("Deluxe" not in p for p, _k in v.get("Thwaite (World) (Proto 4)", ())),
       "only the same title (not 'Thwaite Deluxe'): %r" % v.get("Thwaite (World) (Proto 4)"))
    ok(v.get("Shera (World) (Demo 1)", [])[:3] == [
        ("Named_Boxarts/Shera (USA, Europe) (Aftermarket) (Unl).png", "box"),
        ("Named_Boxarts/Shera (World) (Demo) (Aftermarket) (Unl).png", "box"),
        ("Named_Titles/Shera (USA, Europe) (Aftermarket) (Unl).png", "title")],
       "box before title, a release before a demo: %r" % v.get("Shera (World) (Demo 1)"))
    ok("Puzzle (World) (Aftermarket)" not in v, "a thumbnail without a homebrew tag is never used")
    ok("Retail (Europe)" not in v, "a DB game whose ROM is not homebrew-tagged takes no other version")
    ok("4 in 1 (World) (Proto)" not in v, "a count-titled multi-cart takes no other version")
    ok("Half (World) (Proto)" not in v, "every ROM of the DB game must be homebrew-tagged")


# ---- built packs -------------------------------------------------------------------
def pak_index(path):
    with open(path, "rb") as f:
        h = f.read(64)
        n_img, n_name, n_crc, off_img, off_name, off_crc = struct.unpack_from("<6I", h, 20)
        f.seek(off_name)
        t = f.read(12 * n_name)
    return {struct.unpack_from("<I", t, 12 * i)[0] | struct.unpack_from("<I", t, 12 * i + 4)[0] << 32
            for i in range(n_name)}, n_img


def t_built(ap, A):
    """every DB game with a thumbnail has pack art (or a picture that failed)."""
    dats = [os.path.join(A, "src", "dat", d) for d in sorted(os.listdir(os.path.join(A, "src", "dat")))]
    # art that only the ROM-stem lookup, the loose match or the homebrew
    # other-version rule finds (Thwaite: "(Proto N)" in No-Intro, "(v0.0N)"
    # thumbnails); Tobu Tobu Girl Deluxe (gbc) has no thumbnail at the
    # pinned commit
    want = {"gb": ["Tobu Tobu Girl (World)", "Alphamax (World)"],
            "gbc": ["Karate Joe (Europe)",
                    "Austin Powers - Welcome to My Underground Lair! (USA)"],
            "gba": ["GameShark GBA (USA)", "SEGA Rally Championship (Europe)"],
            "nes": ["Mogura Mines (World)", "WWF WrestleMania (USA)", "Thwaite (World) (Proto 4)",
                    "Thwaite (World) (Proto 1) (NESDev 2011)"],
            "snes": ["Super 8 (USA)"],
            "genesis": ["Miniplanets Remix (World)", "WWF RAW (World)", "Miniplanets (World) (v1.2)"]}
    tot = 0
    for sid, _no, datname, repo, ref in ap.SYSTEMS:
        dat = [os.path.join(d, datname + ".dat") for d in dats if os.path.isfile(os.path.join(d, datname + ".dat"))]
        if not ok(dat, "%s: no DAT under %s/src/dat" % (sid, A)):
            continue
        entries = ap.parse_dat(open(dat[0], encoding="utf-8").read())
        names = sorted({e[0] for e in entries})
        stems = {}
        for g, rom, _s, _c in entries:
            stems.setdefault(g, []).append(ap.strip_ext(rom))
        ls = subprocess.run(["git", "-C", os.path.join(A, "src", "thumbs", repo), "ls-tree", "-r", ref],
                            capture_output=True, text=True, check=True).stdout
        files = {}
        for line in ls.splitlines():
            meta, path = line.split("\t", 1)
            mode, _t, sha = meta.split()
            files[path] = (mode, sha)
        cache = os.path.join(A, "cache", repo)

        def decoded(path, depth=0):
            ent = files.get(path)
            if not ent or depth > 4:
                return False
            if ent[0] == "120000":
                lp = os.path.join(cache, ent[1] + ".link")
                if not os.path.exists(lp):
                    return False
                tgt = os.path.normpath(os.path.join(os.path.dirname(path), open(lp).read()))
                return decoded(tgt, depth + 1)
            return os.path.exists(os.path.join(cache, ent[1] + ".blob"))
        m, _amb = ap.match_thumbs(names, stems, files)
        have, n_img = pak_index(os.path.join(A, "art", sid + ".pak"))
        gap = [n for n, cl in m.items() if ap.name_hash(n) not in have and any(decoded(p) for p, _k, _h in cl)]
        undecodable = [n for n, cl in m.items() if ap.name_hash(n) not in have and n not in gap]
        tot += len(gap)
        print("  %-8s %5d images, %5d names with a thumbnail, gap %d, undecodable %d %s"
              % (sid, n_img, len(m), len(gap), len(undecodable), undecodable[:3]))
        ok(not gap, "%s: %d DB games have a decodable thumbnail but no pack art: %r" % (sid, len(gap), gap[:5]))
        # homebrew names whose only art is another version's
        left = [n for n in names if n not in m]
        vt = ap.version_thumbs(left, stems, files)
        vgap = [n for n, cl in vt.items() if ap.name_hash(n) not in have and any(decoded(p) for p, _k in cl)]
        print("  %-8s %5d homebrew names without a thumbnail of their own but with another version's, gap %d" % (sid, len(vt), len(vgap)))
        ok(not vgap, "%s: %d homebrew games have a decodable other-version thumbnail but no pack art: %r"
           % (sid, len(vgap), vgap[:5]))
        for n in want.get(sid, []):
            ok(ap.name_hash(n) in have, "%s: %r has pack art" % (sid, n))
    return tot


# ---- mutants -------------------------------------------------------------------------
MUTANTS = [
    ("no_stem_fallback", "    for n in (game,) + tuple(stems):\n", "    for n in (game,):\n"),
    ("no_loose_match", "            if len(found) == 1:\n", "            if False:\n"),
    ("loose_no_owner_guard", "                if len(owners.get(k, ())) != 1:\n                    continue\n", ""),
    ("no_multicart_guard", 'MULTICART = re.compile(r"\\b\\d+\\s*-?\\s*in\\s*-?\\s*1$", re.I)',
     'MULTICART = re.compile(r"(?!x)x")'),
    ("stems_before_name", "            for i, t in enumerate(cands[n]):\n",
     "            for i, t in reversed(list(enumerate(cands[n]))):\n"),
    ("version_no_db_homebrew_guard", " or not all(HOMEBREW.search(s) for s in st):", ":"),
    ("version_no_thumb_homebrew_guard", 'if "/" in f or not f.endswith(".png") or not HOMEBREW.search(f):',
     'if "/" in f or not f.endswith(".png"):'),
    ("codes_of_two_games", 'or len({loose_title(n) for n in g}) != 1:', 'or not g:'),
    ("codes_of_homebrew", "        g = [n for n in codes[c] if not LOOSE_UNL.search(n) and not LOOSE_PRE.search(n)]\n",
     "        g = codes[c]\n"),
    ("codes_any_release", "        out[h] = min(g, key=lambda n: (len(n), n))\n", "        out[h] = g[0]\n"),
    ("codes_any_serial", 'if not re.fullmatch(r"[A-Z0-9]{4}", c) or', "if"),
    ("loose_no_region", '            put(k, letter, b)\n', '            pass\n'),
    ("loose_no_wait", '        best = None if wait else min(g, key=rank)', '        best = min(g, key=rank)'),
    ("loose_no_picture", 'bool(has_art) and has_art(n) is None,', 'False,'),
    ("loose_pirate_first", '        return (unl(n), bool(', '        return (False, bool('),
    ("loose_starts_unmarked", '            put(h, "-", got[0])\n', ''),
    ("loose_shared_head", "if not h[-1].isdigit() or not all(s)", "if not all(s)"),
    ("loose_two_of_a_region", " or sum(map(len, s)) != len(set().union(*s))", ""),
    ("loose_no_version", 'k.endswith("version")', 'k.endswith("no such word")'),
    ("loose_pirate_name_kept", "            table.pop(loose_hash(a, r), None)\n", "            pass\n"),
    ("choices_kept", " if h not in ch}\n    out.update", "}\n    out.update"),
    ("choices_not_added", "    out.update({h: n for h, n in ch.items() if n})\n", ""),
    ("choices_any_dat", '    if ["@", sid, "%08x" % build_id] not in rows:', "    if not rows:"),
    ("version_no_ranking", "        cl = sorted(sorted(cl, key=lambda e: e[1], reverse=True), key=rank)\n", ""),
]


def run_mutants():
    src = open(AP, encoding="utf-8").read()
    caught = 0
    tmp = tempfile.mkdtemp(prefix="artpack-mut-")
    try:
        for name, old, new in MUTANTS:
            if src.count(old) != 1:
                print("mutant %s: BROKEN (pattern found %d times)" % (name, src.count(old)))
                continue
            p = os.path.join(tmp, name + ".py")
            with open(p, "w", encoding="utf-8") as f:
                f.write(src.replace(old, new))
            r = subprocess.run([sys.executable, "-I", os.path.abspath(__file__), "--offline"],
                               env=dict(os.environ, ARTPACK_PY=p), capture_output=True, text=True)
            verdict = "CAUGHT" if r.returncode != 0 else "SURVIVED"
            caught += r.returncode != 0
            fl = [ln.strip() for ln in r.stdout.splitlines() if "FAIL:" in ln][:2]
            print("mutant %s: %s %s" % (name, verdict, fl))
    finally:
        shutil.rmtree(tmp)
    print("mutants: %d/%d caught" % (caught, len(MUTANTS)))
    return caught == len(MUTANTS)


def main():
    args = sys.argv[1:]
    if "--mutants" in args:
        sys.exit(0 if run_mutants() else 1)
    ap = load(AP)
    for fn in (t_lookup, t_loose, t_codes, t_names, t_multicart, t_version):
        print("test", fn.__name__, "-", fn.__doc__.strip())
        fn(ap)
    if "--parity" in args:
        dats = sorted(glob.glob(os.path.join(OUT, "artpack", "src", "dat", "*", "*.dat")))
        print("test t_parity -", t_parity.__doc__.strip())
        t_parity(ap, dats)
    if "--offline" not in args:
        A = args[args.index("--built") + 1] if "--built" in args else os.path.join(OUT, "artpack")
        if os.path.isdir(os.path.join(A, "art")) and os.path.isdir(os.path.join(A, "src", "thumbs")):
            print("test t_built -", t_built.__doc__.strip(), "(%s)" % A)
            t_built(ap, A)
        else:
            print("note: no built packs in %s, built-pack checks skipped" % A)
    print("test_artpack: %s (%d checks, %d failures)" % ("PASS" if not FAILS else "FAIL", CHECKS[0], len(FAILS)))
    sys.exit(1 if FAILS else 0)


if __name__ == "__main__":
    main()
