#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tools/artpack/artpack.py: build the Frog2000 title databases and
box-art packs (tools/artpack/README.md has the formats).

  artpack.py --out DIR [--systems gb,gbc,...] [--jobs N] [--no-art]
             [--limit N] [--write-choices]

Sources (pinned below, overridable with --db-ref / ARTPACK_THUMB_REF_<SYS>):
  libretro-database (CC-BY-SA 4.0): metadat/no-intro/<System>.dat, fetched
      from raw.githubusercontent.com at DB_REF.
  libretro-thumbnails/<System> (box art and title screens): the file
      listing from a blob-less git clone at the pinned commit, the images
      from raw.githubusercontent.com at that commit.

Outputs in DIR:
  titles/<sys>.db       ROM CRC32 / name -> No-Intro name (FROGTDB1)
  art/<sys>.pak         pre-scaled art, one per system (FROGPAK1)
  licenses/             CC-BY-SA 4.0 text + ATTRIBUTION for both
  stats.txt             counts per system, sizes
  src/                  downloads (DATs, git listings); cache/<repo>/<blob>.blob
                        the encoded images (so a rebuild downloads nothing)
Nothing here is committed to the repo: DIR is under $OUT.

pictures.tsv, next to this script, is the exception: the file names whose
release depends on which games have a picture in the pack.  So the databases
are the same with --no-art on a computer that never built the packs.
--write-choices (after a build of the packs of all systems) writes it.
"""
import argparse
import concurrent.futures as cf
import hashlib
import io
import os
import re
import struct
import subprocess
import sys
import threading
import time
import urllib.parse
import urllib.request
import zlib

# ---- pins --------------------------------------------------------------------
DB_REPO = "libretro/libretro-database"
DB_REF = "78e7c2022fae3416dd02092ebe3c8b317f389998"
SYSTEMS = [
    # id, frog_sys_t, DAT name, thumbnail repo, pinned commit
    ("gb", 0, "Nintendo - Game Boy", "Nintendo_-_Game_Boy",
     "f033af49af2d9761d6821aff479bb0ba5feea5e3"),
    ("gbc", 1, "Nintendo - Game Boy Color", "Nintendo_-_Game_Boy_Color",
     "0931985ba8a3a9f38fb87f006611a13dc094260f"),
    ("gba", 2, "Nintendo - Game Boy Advance", "Nintendo_-_Game_Boy_Advance",
     "23b8665408e767fd3220bfb83fd5ad8dfe1a9aa1"),
    ("nes", 3, "Nintendo - Nintendo Entertainment System",
     "Nintendo_-_Nintendo_Entertainment_System", "29607117d7dd3a0d42273dc5599ad5982cf5eb91"),
    ("snes", 4, "Nintendo - Super Nintendo Entertainment System",
     "Nintendo_-_Super_Nintendo_Entertainment_System", "3298e21ecddfba90a589180f81ea242d2a90d7bb"),
    ("genesis", 5, "Sega - Mega Drive - Genesis", "Sega_-_Mega_Drive_-_Genesis",
     "cdae3026b7499b36c0162b394a1ec2ef28b82705"),
    ("sms", 6, "Sega - Master System - Mark III", "Sega_-_Master_System_-_Mark_III",
     "3c1988fa9803fc057b30afdeecada5b121fbd9a6"),
    ("gg", 7, "Sega - Game Gear", "Sega_-_Game_Gear",
     "3d5ad13c1b0b66d42fdd4a6d5be220023249c90b"),
    ("pce", 8, "NEC - PC Engine - TurboGrafx 16", "NEC_-_PC_Engine_-_TurboGrafx_16",
     "ba9cd5e2f4ef8da7eca6a026432222fbe30decf4"),
]

# The launcher's art slot (launcher.h L_ART_W x L_ART_H) and background
# (frog_draw.h FROG_C_BG), which transparent art is composited over.
SLOT_W, SLOT_H = 144, 192
BG = (0x10, 0x14, 0x1c)
CODEC_PAL8_DEFLATE = 1

# The region order used when a name without art borrows the art of another
# release of the same game (same title without tags).
REGION_PREF = ["USA", "World", "USA, Europe", "Europe", "Japan, USA", "Japan"]

TDB_MAGIC = b"FROGTDB1"
LOOSE_MAGIC = b"FTDL"
PAK_MAGIC = b"FROGPAK1"


def log(*a):
    print("artpack:", *a, flush=True)


# ---- hashing shared with libfrog (frog_title.c) --------------------------------
def name_hash(s):
    """FNV-1a 64 over the UTF-8 bytes with ASCII letters folded to lower
    case: frog_title_hash() in lib/src/frog_title.c."""
    h = 0xcbf29ce484222325
    for b in s.encode("utf-8"):
        if 65 <= b <= 90:
            b += 32
        h ^= b
        h = (h * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h


def crc32(b):
    return zlib.crc32(b) & 0xFFFFFFFF


# ---- download ------------------------------------------------------------------
_tls = threading.local()


def fetch(url, tries=4):
    last = None
    for i in range(tries):
        try:
            with urllib.request.urlopen(url, timeout=60) as r:
                return r.read()
        except urllib.error.HTTPError as e:
            if e.code == 404:
                return None
            last = e
        except Exception as e:  # network hiccup: retry
            last = e
        time.sleep(1 + 2 * i)
    raise RuntimeError(f"download failed: {url}: {last}")


def raw_url(repo, ref, path):
    return "https://raw.githubusercontent.com/%s/%s/%s" % (repo, ref, urllib.parse.quote(path))


def cached_fetch(url, dest):
    if os.path.exists(dest):
        with open(dest, "rb") as f:
            return f.read()
    data = fetch(url)
    if data is None:
        raise RuntimeError("404: " + url)
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    with open(dest + ".tmp", "wb") as f:
        f.write(data)
    os.replace(dest + ".tmp", dest)
    return data


# ---- DAT -----------------------------------------------------------------------
def parse_dat(text):
    """[(game name, rom file name, size, crc)] of a clrmamepro DAT."""
    out = []
    for g in re.finditer(r'^game \((.*?)^\)', text, re.M | re.S):
        body = g.group(1)
        m = re.search(r'^\s*name "((?:[^"\\]|\\.)*)"', body, re.M)
        if not m:
            continue
        gname = m.group(1)
        for r in re.finditer(r'rom \( name "((?:[^"\\]|\\.)*)" size (\d+) crc ([0-9A-Fa-f]{8})', body):
            out.append((gname, r.group(1), int(r.group(2)), int(r.group(3), 16)))
    return out


def parse_codes(text):
    """{serial: [game names]} of a clrmamepro DAT."""
    out = {}
    for g in re.finditer(r'^game \((.*?)^\)', text, re.M | re.S):
        m = re.search(r'^\s*name "((?:[^"\\]|\\.)*)"', g.group(1), re.M)
        for s in set(re.findall(r'\bserial "([^"]*)"', g.group(1))) if m else ():
            out.setdefault(s, []).append(m.group(1))
    return out


def strip_ext(n):
    i = n.rfind(".")
    return n[:i] if i > 0 else n


def base_title(n):
    return re.sub(r"\s*[\(\[][^\)\]]*[\)\]]", "", n).strip().lower()


# A multi-game cartridge whose title is only a count ("4 in 1 (Europe)
# (4B-002, Sachen)", "Super Game 4-in-1 (Asia) (En) (KG-410) (Pirate)"):
# the tags say which games are on it, so another release with the same
# title is a different cartridge and lends it no art.
MULTICART = re.compile(r"\b\d+\s*-?\s*in\s*-?\s*1$", re.I)


def region_of(n):
    m = re.search(r"\(([^)]*)\)", n)
    return m.group(1) if m else ""


# ---- the loose match (frog_title_loose() in lib/src/frog_title.c) ------
# A ROM file that is not named exactly like No-Intro's ("Mortal Kombat
# II.smc") gets a provisional title and picture from its name alone, before
# the ROM is read.  The key drops what file names do differently; it must be
# computed exactly as frog_title_loose() does (test_artpack.py --parity).
LOOSE_ROMAN = {"ii": "2", "iii": "3", "iv": "4", "v": "5", "vi": "6", "vii": "7", "viii": "8",
               "ix": "9", "xi": "11", "xii": "12", "xiii": "13", "xiv": "14", "xv": "15"}
LOOSE_WORDS = {"brothers": "bros", "versus": "vs"}
LOOSE_DROP = ("the", "and", "n")


def loose_title(name):
    """The loose key of a (ASCII) name without extension: "" when nothing is
    left.  (...) and [...] out; words in lower case, "the", "and", "&", "n"
    dropped, "a"/"an" dropped at the start and after a comma, "disneys"
    dropped at the start, II..XV as digits; everything joined."""
    s = re.sub(r"\([^)]*\)|\[[^\]]*\]", " ", name).lower()
    s = re.sub(r"\sv[0-9]+\.[0-9][0-9.]*[a-z]?\s*$", " ", s)
    toks, cur = [], ""
    n = len(s)

    def at(i):
        return s[i] if i < n else " "

    def word(c):
        return c.isalnum() or c == "+" or ord(c) >= 0x80
    for i in range(n + 1):
        c = at(i)
        if i < n and word(c):
            cur += c
            continue
        if c == "'" and not (at(i + 1) == "n" and not word(at(i + 2))) and cur != "n":
            continue
        if cur:
            toks.append(cur)
            cur = ""
        if c == ",":
            toks.append(",")
    out, prev = [], ""
    for k, t in enumerate(toks):
        if t == "," or t in LOOSE_DROP or (t in ("a", "an") and k + 1 < len(toks) and not out) or \
                (t in ("a", "an") and prev == ",") or (t == "disneys" and not out):
            prev = t
            continue
        prev = t
        out.append(LOOSE_ROMAN.get(t) or LOOSE_WORDS.get(t) or t)
    return "".join(out)


def loose_hash(key, region=""):
    """32-bit key of a table entry: FNV-1a 64 folded; region: "" or one of
    LOOSE_REGIONS' letters."""
    h = name_hash(key + ("\x01" + region if region else ""))
    return (h ^ h >> 32) & 0xFFFFFFFF


# the region hints a file name can carry (frog_title_loose's letters)
LOOSE_REGIONS = {"USA": "u", "Europe": "e", "Japan": "j", "World": "w", "France": "f",
                 "Germany": "g", "Spain": "s", "Italy": "i", "Korea": "k", "Brazil": "b",
                 "Australia": "a", "China": "c", "Taiwan": "t"}
LOOSE_UNL = re.compile(r"\([^)]*\b(?:Pirate|Unl|Aftermarket|Homebrew|Hack)\b[^)]*\)", re.I)
LOOSE_PRE = re.compile(r"\([^)]*\b(?:demo|proto|beta|alpha|sample|debug|program|kiosk)\b", re.I)
# Different games with one name (checked by developer, publisher and
# picture): only a region in the file name may decide, else the ROM's hash.
# Also series whose bare name would find the one sequel of the form "X - Y".
LOOSE_DIFFERENT = {
    "gb": ("klax", "soccer"),
    "gba": ("4gamesononegamepak", "catinhat", "harrypotter", "kimpossible"),
    "nes": ("airwolf", "baseball", "castlequest", "cube", "goal", "mahjong", "othello", "rockball",
            "starwars", "superman", "tetris", "volleyball"),
    "snes": ("casper", "finalfantasy", "worldsoccer"),
    "genesis": ("klax", "phantasystar", "tetris"),
    "sms": ("greatbaseball", "greatgolf"),
}

# other names people have for a title the database shortens: key -> key
LOOSE_ALIAS = {"snes": {"streetfighter2turbohyperfighting": "streetfighter2turbo"}}


def loose_table(sid, entries, has_art=None):
    """{hash: game name} of the loose match, and counters.

    has_art: name -> its image number in the art pack, or None.
    Per key one release: a licensed one before unlicensed, homebrew and
    pirate ones, a release before a prototype or demo, one with a picture
    first, then USA, World, Europe, Japan, others, then the
    shortest name (the plain release).  A region letter gets its own entry
    where it leads to another release.  Left out, so that the ROM's hash
    decides: LOOSE_DIFFERENT, count-titled multi-carts, and unlicensed
    games of one name whose pictures differ.
    The title of a licensed game of the form "X - Y" is also found as "X"
    when no other licensed game starts or is called that way, or when X
    ends in a number and its games were sold in different regions (one game
    whose subtitle was translated: "Super Mario Land 2").  "X Version" is
    also found as "X" ("Pokemon Red").  A title
    several games start with has an entry of the "region" "-": a file name
    "X - Z" with a cut-off Z must not be taken for one of them then
    (frog_tdb_by_loose).  "Legend of Zelda" is also found as "Zelda", and
    LOOSE_ALIAS under its other names."""
    stems = {}
    for g, rom, _s, _c in entries:
        stems.setdefault(g, []).append(strip_ext(rom))
    groups, heads, plain, starts = {}, {}, set(), {}

    def unl(n):
        return bool(LOOSE_UNL.search(n)) or all(LOOSE_UNL.search(s) for s in stems[n])
    for n in stems:
        k = loose_title(n)
        if not k:
            continue
        groups.setdefault(k, []).append(n)
        t = re.sub(r"\s*[\(\[][^\)\]]*[\)\]]", "", n)
        starts.setdefault(k, set()).add(k)
        for i in range(1, t.count(" - ") + 1):
            starts.setdefault(loose_title(" - ".join(t.split(" - ")[:i])), set()).add(k)
        if unl(n) or LOOSE_PRE.search(n):
            continue
        plain.add(k)
        if " - " in t:
            heads.setdefault(loose_title(t.split(" - ")[0]), set()).add(k)
            v = t.rpartition(" Version - ")[0]
            if v:
                heads.setdefault(loose_title(v + " Version"), set()).add(k)

    def regions(n):
        for t in re.findall(r"\(([^)]*)\)", n):
            r = t.split(", ")
            if any(x in LOOSE_REGIONS for x in r):
                return r
        return []

    def sold(k):
        return {r for n in groups[k] if not unl(n) and not LOOSE_PRE.search(n)
                for r in regions(n) if r in LOOSE_REGIONS}

    def rank(n, want=()):
        r = regions(n)
        order = [i for i, x in enumerate(want or ("USA", "World", "Europe", "Japan")) if x in r]
        return (unl(n), bool(LOOSE_PRE.search(n)), bool(has_art) and has_art(n) is None,
                order[0] if order else 9, len(n), n)
    table, count = {}, {"keys": 0, "region": 0, "head": 0, "wait": 0, "starts": 0, "version": 0}
    clash = set()

    def put(k, r, n):
        h = loose_hash(k, r)
        if h in table and table[h] != n:
            clash.add(h)
        table[h] = n

    for k in sorted(groups):
        g = groups[k]
        wait = k in LOOSE_DIFFERENT.get(sid, ()) or bool(re.search(r"[0-9]in1$", k))
        if not wait and len(g) > 1 and all(unl(n) for n in g) and has_art and \
                len({has_art(n) for n in g}) > 1:
            wait = True
        if wait and len(g) == 1:
            wait = False
        best = None if wait else min(g, key=rank)
        if best:
            put(k, "", best)
            count["keys"] += 1
        else:
            count["wait"] += 1
        for word, letter in LOOSE_REGIONS.items():
            c = [n for n in g if word in regions(n) and (not wait or not unl(n))]
            if not c or (wait and k.endswith("in1")):
                continue
            b = min(c, key=lambda n: rank(n, (word,)))
            # an unlicensed copy never displaces a licensed default
            if b == best or (best and unl(b) and not unl(best)):
                continue
            put(k, letter, b)
            count["region"] += 1
    def also(a, ks):
        """The licensed keys ks are found under a as well (in place of an
        unlicensed or unfinished game of that name)."""
        of = [table[loose_hash(k)] for k in ks if loose_hash(k) in table]
        if len(of) < len(ks):
            return 0
        best = min(of, key=rank)
        for r in ["", *LOOSE_REGIONS.values()]:
            table.pop(loose_hash(a, r), None)
        put(a, "", best)
        for word, r in LOOSE_REGIONS.items():
            c = [table[loose_hash(k, r)] for k in ks if loose_hash(k, r) in table] + \
                [n for n in of if word in regions(n)]
            b = min(c, key=lambda n: rank(n, (word,))) if c else best
            if b != best:
                put(a, r, b)
        return 1

    for h in sorted(heads):
        ks = sorted(heads[h])
        if h in plain or len(h) < 3 or h.isdigit() or h in LOOSE_DIFFERENT.get(sid, ()) or \
                re.search(r"[0-9]in1$", h):
            continue
        if len(ks) > 1:  # one game with a subtitle for each region?
            s = [sold(k) for k in ks]
            if not h[-1].isdigit() or not all(s) or sum(map(len, s)) != len(set().union(*s)):
                continue
        count["head"] += also(h, ks)
    for k in sorted(plain | set(heads)):
        a = k[:-7]
        if k.endswith("version") and len(a) >= 3 and a not in plain and a not in heads:
            count["version"] += also(a, [k])
    for h in sorted(starts):
        got = [table[loose_hash(h, r)] for r in ["", *LOOSE_REGIONS.values()] if loose_hash(h, r) in table]
        if len(starts[h]) > 1 and got:
            put(h, "-", got[0])
            count["starts"] += 1
    alias = {k[8:]: k for k in groups if k.startswith("legendofzelda")}
    alias.update(LOOSE_ALIAS.get(sid, {}))
    for a in sorted(alias):
        for r in ["", "-", *LOOSE_REGIONS.values()] if a not in groups else ():
            if loose_hash(alias[a], r) in table and loose_hash(a, r) not in table:
                put(a, r, table[loose_hash(alias[a], r)])
    for h in clash:  # two keys, one 32-bit hash: neither
        del table[h]
    return table, count


def code_table(codes):
    """{hash: game name} of the four letters in a Game Boy Advance header, from
    parse_codes().  They lie in the loose match's table under the "region" "#".
    Licensed, finished games only: other people's programs took any code.  A
    code of several titles is left out.  Of the releases of one title, the
    shortest name (the plain release)."""
    out, clash = {}, set()
    for c in sorted(codes):
        g = [n for n in codes[c] if not LOOSE_UNL.search(n) and not LOOSE_PRE.search(n)]
        if not re.fullmatch(r"[A-Z0-9]{4}", c) or len({loose_title(n) for n in g}) != 1:
            continue
        h = loose_hash(c, "#")
        if h in out:
            clash.add(h)
        out[h] = min(g, key=lambda n: (len(n), n))
    for h in clash:
        del out[h]
    return out


# ---- thumbnails listing -----------------------------------------------------------
def thumb_listing(srcdir, repo, ref):
    """{path: (mode, blob sha)} of libretro-thumbnails/<repo> at ref, from a
    blob-less shallow clone (only trees are downloaded)."""
    d = os.path.join(srcdir, "thumbs", repo)
    if not os.path.isdir(os.path.join(d, ".git")):
        os.makedirs(d, exist_ok=True)
        subprocess.run(["git", "init", "-q", d], check=True)
        subprocess.run(["git", "-C", d, "remote", "add", "origin",
                        "https://github.com/libretro-thumbnails/%s" % repo], check=True)
        subprocess.run(["git", "-C", d, "config", "remote.origin.promisor", "true"], check=True)
        subprocess.run(["git", "-C", d, "config", "remote.origin.partialclonefilter", "blob:none"],
                       check=True)
    have = subprocess.run(["git", "-C", d, "cat-file", "-e", ref + "^{commit}"],
                          capture_output=True).returncode == 0
    if not have:
        subprocess.run(["git", "-C", d, "fetch", "-q", "--depth", "1", "--filter=blob:none",
                        "origin", ref], check=True)
    ls = subprocess.run(["git", "-C", d, "ls-tree", "-r", "-z", ref], check=True,
                        capture_output=True).stdout
    files = {}
    for ent in ls.split(b"\0"):
        if not ent:
            continue
        meta, path = ent.split(b"\t", 1)
        mode, _typ, sha = meta.decode().split()
        files[path.decode("utf-8", "surrogateescape")] = (mode, sha)
    return files


BLOB_MAX = 64 * 1024  # = PAK_MAX_BLOB in lib/src/frog_title.c


def thumb_name(n):
    """libretro thumbnail file name rule: &*/:`<>?\\| become '_'."""
    return re.sub(r'[&*/:`<>?\\|"]', "_", n) + ".png"


THUMB_FOLDERS = (("box", "Named_Boxarts"), ("title", "Named_Titles"))
# Tags that only say how a ROM was released, not which game or release it
# is; the thumbnail repos are inconsistent about carrying them.
LOOSE_TAGS = re.compile(r"\s*\((?:Aftermarket|Unl|Homebrew)\)", re.I)


def thumb_candidates(game, stems=()):
    """The thumbnail file names a DB game is looked up under, in order: its
    game name, then the stems of its ROM file names (libretro-thumbnails
    files homebrew and aftermarket releases under the ROM name, e.g. game
    "Miniplanets Remix (World)", ROM "Miniplanets Remix (World)
    (Aftermarket) (Unl).md"), each through thumb_name, deduplicated."""
    out = []
    for n in (game,) + tuple(stems):
        t = thumb_name(n)
        if t not in out:
            out.append(t)
    return out


def loose_key(fname):
    """Key for the loose match: ASCII case folded (as name_hash does) and
    the LOOSE_TAGS dropped."""
    return re.sub(r"\s+", " ", LOOSE_TAGS.sub("", fname)).strip().lower()


def match_thumbs(names, stems_of, files):
    """Thumbnail paths per DB game name: {name: [(path, kind, how)]} with
    at most one entry per kind, box before title, and the ambiguous loose
    keys [(name, kind, [paths])].

    how = "name": Named_<kind>/thumb_name(game name) exists;
          "stem": else thumb_name(a ROM name stem) exists;
          "loose": else exactly one thumbnail in that folder has the same
                   loose_key as one of those names, it is not the exact
                   match of any other DB name, and no other DB name has a
                   candidate with that loose key.
    files: the listing ({path: ...}, symlinks included)."""
    cands = {n: thumb_candidates(n, stems_of.get(n, ())) for n in names}
    exact = {}
    claimed = set()
    for n in names:
        for kind, folder in THUMB_FOLDERS:
            for i, t in enumerate(cands[n]):
                p = folder + "/" + t
                if p in files:
                    exact[n, kind] = (p, "name" if i == 0 else "stem")
                    claimed.add(p)
                    break
    # loose index: unclaimed thumbnails per folder and key; DB names per key
    idx = {}
    for p in files:
        folder, _, f = p.partition("/")
        if f.endswith(".png") and p not in claimed and "/" not in f:
            idx.setdefault((folder, loose_key(f)), []).append(p)
    owners = {}
    for n in names:
        for k in {loose_key(t) for t in cands[n]}:
            owners.setdefault(k, set()).add(n)
    out, ambiguous = {}, []
    for n in names:
        for kind, folder in THUMB_FOLDERS:
            hit = exact.get((n, kind))
            if hit:
                out.setdefault(n, []).append((hit[0], kind, hit[1]))
                continue
            found = []
            for k in dict.fromkeys(loose_key(t) for t in cands[n]):
                if len(owners.get(k, ())) != 1:
                    continue
                for p in idx.get((folder, k), ()):
                    if p not in found:
                        found.append(p)
            if len(found) == 1:
                out.setdefault(n, []).append((found[0], kind, "loose"))
            elif found:
                ambiguous.append((n, kind, sorted(found)))
    return out, ambiguous


# Homebrew and aftermarket releases (the DAT tags their ROMs, the thumbnail
# repos their pictures); a pre-release tag (Demo, Proto, Beta, alpha) in a
# thumbnail name ranks it after a release of the same game.
HOMEBREW = re.compile(r"\((?:Aftermarket|Homebrew)\)", re.I)
PRERELEASE = re.compile(r"\([^)]*\b(?:demo|proto|beta|alpha|sample)", re.I)


def version_thumbs(names, stems_of, files):
    """Other-version art for homebrew games: {name: [(path, kind)]} ranked.

    For a DB name all of whose ROMs are homebrew/aftermarket (HOMEBREW in
    every ROM name stem) and that is no count-titled multi-cart: the
    thumbnails, in Named_Boxarts then Named_Titles, whose name is tagged
    HOMEBREW too and has the same title without tags (base_title).  These
    are other versions, demos or prototypes of the same homebrew game that
    No-Intro lists under another name ("Thwaite (World) (Proto 4)" vs the
    thumbnails "Thwaite (World) (v0.04) (Aftermarket) (Unl)").  Within a
    folder: a release before a pre-release (PRERELEASE), then by region
    (REGION_PREF), then the later name (the higher version or date) first.
    Used only for a name that has no art after the exact, stem, loose and
    same-title DB borrowing steps."""
    pool = {}
    for p in files:
        folder, _, f = p.partition("/")
        if "/" in f or not f.endswith(".png") or not HOMEBREW.search(f):
            continue
        for k, (_kind, fo) in enumerate(THUMB_FOLDERS):
            if folder == fo:
                pool.setdefault(base_title(f[:-4]), []).append((k, p))
    out = {}
    for n in names:
        st = stems_of.get(n) or [n]
        bt = base_title(n)
        if not bt or MULTICART.search(bt) or not all(HOMEBREW.search(s) for s in st):
            continue
        cl = pool.get(bt)
        if not cl:
            continue

        def rank(e):
            f = e[1].partition("/")[2][:-4]
            r = region_of(f)
            return (e[0], bool(PRERELEASE.search(f)), REGION_PREF.index(r) if r in REGION_PREF else 99)
        cl = sorted(sorted(cl, key=lambda e: e[1], reverse=True), key=rank)
        out[n] = [(p, THUMB_FOLDERS[k][0]) for k, p in cl]
    return out


# ---- image encoding ---------------------------------------------------------------
def encode_image(png):
    """PNG/JPEG bytes -> FROGPAK blob (pal8 + raw deflate) fitted to the slot."""
    from PIL import Image
    im = Image.open(io.BytesIO(png))
    im.load()
    if im.mode in ("RGBA", "LA") or (im.mode == "P" and "transparency" in im.info):
        im = im.convert("RGBA")
        bg = Image.new("RGBA", im.size, BG + (255,))
        bg.alpha_composite(im)
        im = bg.convert("RGB")
    else:
        im = im.convert("RGB")
    w, h = im.size
    s = min(SLOT_W / w, SLOT_H / h)
    dw, dh = max(1, min(SLOT_W, round(w * s))), max(1, min(SLOT_H, round(h * s)))
    # area filter for the (almost always) downscale; nearest for an upscale
    filt = Image.Resampling.BOX if dw <= w else Image.Resampling.NEAREST
    im = im.resize((dw, dh), filt)
    # snap to RGB565 first so the palette is exactly what the panel shows
    lut = bytes((v >> 3) << 3 | v >> 5 for v in range(256)) * 1
    lut6 = bytes((v >> 2) << 2 | v >> 6 for v in range(256))
    im = im.point(list(lut) + list(lut6) + list(lut))
    for colours in (256, 128, 64, 32):
        q = im.quantize(colours, method=Image.Quantize.MAXCOVERAGE, kmeans=3)
        pal = q.getpalette()[:768]
        idx = q.tobytes()
        ncol = max(idx) + 1 if idx else 1
        pal565 = bytearray()
        for i in range(ncol):
            r, g, b = pal[3 * i], pal[3 * i + 1], pal[3 * i + 2]
            pal565 += struct.pack("<H", ((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3))
        co = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
        comp = co.compress(idx) + co.flush()
        blob = struct.pack("<HHHH", dw, dh, ncol, CODEC_PAL8_DEFLATE) + bytes(pal565) + comp
        # the launcher's decoder reads at most BLOB_MAX bytes (frog_title.c)
        if len(blob) <= BLOB_MAX:
            return blob
    raise ValueError("image does not fit in %d bytes" % BLOB_MAX)


def decode_blob(blob):
    """Reference decoder (tests, contact sheet): -> (w, h, RGB565 list)."""
    w, h, ncol, codec = struct.unpack_from("<HHHH", blob, 0)
    assert codec == CODEC_PAL8_DEFLATE
    pal = struct.unpack_from("<%dH" % ncol, blob, 8)
    idx = zlib.decompress(blob[8 + 2 * ncol:], -15)
    assert len(idx) == w * h
    return w, h, [pal[i] for i in idx]


# ---- file writers -------------------------------------------------------------------
def write_atomic(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".tmp", "wb") as f:
        f.write(data)
    os.replace(path + ".tmp", path)


def build_tdb(sysno, entries, build_id, loose=None):
    """entries: [(game, romfile, size, crc)] -> FROGTDB1 bytes, names list.
    loose: loose_table()'s {hash: game}, stored behind the last name inside
    the string area, so that launchers without the loose match read the file
    as before."""
    names = sorted({e[0] for e in entries}, key=lambda s: (s.lower(), s))
    nidx = {n: i for i, n in enumerate(names)}
    crcs = sorted({(e[3], nidx[e[0]]) for e in entries})
    keys = {}
    for g, rom, _s, _c in entries:
        for k in (g, strip_ext(rom)):
            h = name_hash(k)
            prev = keys.get(h)
            if prev is not None and prev[0] != nidx[g] and prev[1].lower() != k.lower():
                raise SystemExit("artpack: name hash collision %r / %r" % (prev[1], k))
            if prev is None or k == g:
                keys[h] = (nidx[g], k)
    keyl = sorted((h, v[0]) for h, v in keys.items())
    strs = bytearray()
    offs = []
    for n in names:
        offs.append(len(strs))
        strs += n.encode("utf-8") + b"\0"
    if loose is not None:
        strs += b"\0" * (-len(strs) % 4)
        pos = len(strs)
        for h in sorted(loose):
            strs += struct.pack("<II", h, nidx[loose[h]])
        strs += struct.pack("<III", pos, len(loose), 1) + LOOSE_MAGIC
    off_crc = 64
    off_keys = off_crc + 8 * len(crcs)
    off_names = off_keys + 12 * len(keyl)
    off_strs = off_names + 4 * len(names)
    size = off_strs + len(strs)
    body = bytearray()
    for c, i in crcs:
        body += struct.pack("<II", c, i)
    for h, i in keyl:
        body += struct.pack("<III", h & 0xFFFFFFFF, h >> 32, i)
    for o in offs:
        body += struct.pack("<I", o)
    body += strs
    hdr = bytearray(TDB_MAGIC + struct.pack("<IIIIIIIIIIIII", 1, sysno, build_id, len(names),
                                                    len(crcs), len(keyl), off_crc, off_keys,
                                                    off_names, off_strs, len(strs), size,
                                                    crc32(bytes(body))))
    hdr += struct.pack("<I", crc32(bytes(hdr)))
    assert len(hdr) == 64
    return bytes(hdr) + bytes(body), names


def build_pak(sysno, build_id, images, name_map, crc_map):
    """images: [blob]; name_map {hash: img}; crc_map {crc: img}."""
    n = len(images)
    off_img = 64
    off_name = off_img + 12 * n
    off_crc = off_name + 12 * len(name_map)
    off_blobs = off_crc + 8 * len(crc_map)
    idx = bytearray()
    pos = off_blobs
    for b in images:
        idx += struct.pack("<III", pos, len(b), crc32(b))
        pos += len(b)
    for h in sorted(name_map):
        idx += struct.pack("<III", h & 0xFFFFFFFF, h >> 32, name_map[h])
    for c in sorted(crc_map):
        idx += struct.pack("<II", c, crc_map[c])
    hdr = bytearray(PAK_MAGIC + struct.pack("<IIHHIIIIIII", 1, sysno, SLOT_W, SLOT_H, n,
                                                    len(name_map), len(crc_map), off_img,
                                                    off_name, off_crc, build_id))
    hdr += b"\0" * (56 - len(hdr))
    hdr += struct.pack("<I", crc32(bytes(idx)))
    hdr += struct.pack("<I", crc32(bytes(hdr)))
    assert len(hdr) == 64
    return [bytes(hdr), bytes(idx)] + images


def pak_names(path, build_id):
    """{name hash: image} of a pack built from the same DAT, or None."""
    try:
        with open(path, "rb") as f:
            h = f.read(64)
            if h[:8] != PAK_MAGIC or struct.unpack_from("<I", h, 44)[0] != build_id:
                return None
            n, off = struct.unpack_from("<I", h, 24)[0], struct.unpack_from("<I", h, 36)[0]
            f.seek(off)
            t = f.read(12 * n)
    except OSError:
        return None
    return {lo | hi << 32: im for lo, hi, im in struct.iter_unpack("<III", t)}


# ---- what the pictures decide (pictures.tsv) ----
CHOICES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "pictures.tsv")


CHOICES_HEAD = """# Written by artpack.py --write-choices: do not edit.  Game names: No-Intro, CC BY-SA 4.0 (see the README).
# File names whose release depends on which games have a picture in the art pack, for builds without it.
# "@" system, checksum of the DAT; system, hash of the loose key, release ("-": the ROM's checksum decides)
"""


def choices_of(with_art, without):
    """{hash: name, or None for no entry}: where the two loose tables differ."""
    return {h: with_art.get(h) for h in with_art.keys() | without.keys() if with_art.get(h) != without.get(h)}


def choices_text(sid, build_id, ch):
    return "@\t%s\t%08x\n" % (sid, build_id) + "".join(
        "%s\t%08x\t%s\n" % (sid, h, ch[h] or "-") for h in sorted(ch))


def choices_read(text, sid, build_id):
    """choices_of() from the text of pictures.tsv; None: not made from this DAT."""
    rows = [ln.split("\t") for ln in text.splitlines() if ln and not ln.startswith("#")]
    if ["@", sid, "%08x" % build_id] not in rows:
        return None
    return {int(h, 16): None if n == "-" else n for s, h, n in rows if s == sid}


def choices_apply(table, ch):
    """The loose table made without pictures becomes the one made with them."""
    out = {h: n for h, n in table.items() if h not in ch}
    out.update({h: n for h, n in ch.items() if n})
    return out


def encode_all(args, repo, tref, cache, pool, ppool, sid, todo):
    """{sha: path} -> ({sha: blob}, {failed sha}); blobs cached by sha."""
    blobs, fails = {}, set()

    def work(item):
        sha, path = item
        bp = os.path.join(cache, sha + ".blob")
        if os.path.exists(bp):
            with open(bp, "rb") as f:
                return sha, f.read()
        data = fetch(raw_url("libretro-thumbnails/" + repo, tref, path))
        if data is None:
            return sha, None
        try:
            b = ppool.submit(encode_image, data).result()
        except Exception as e:  # a broken image: no art from it
            log("bad image", repo, path, e)
            return sha, None
        tmp = "%s.%d.tmp" % (bp, threading.get_ident())
        with open(tmp, "wb") as f:
            f.write(b)
        os.replace(tmp, bp)
        return sha, b

    t0 = time.time()
    done = 0
    for sha, b in pool.map(work, sorted(todo.items())):
        done += 1
        if b is None:
            fails.add(sha)
        else:
            blobs[sha] = b
        if done % 500 == 0:
            log("%s: %d/%d images (%.0f s)" % (sid, done, len(todo), time.time() - t0))
    return blobs, fails


# ---- per system ----------------------------------------------------------------------
def do_system(args, sysdef, pool, ppool):
    sid, sysno, datname, repo, tref = sysdef
    tref = os.environ.get("ARTPACK_THUMB_REF_" + sid.upper(), tref)
    src = os.path.join(args.out, "src")
    datbytes = cached_fetch(raw_url(DB_REPO, args.db_ref, "metadat/no-intro/%s.dat" % datname),
                            os.path.join(src, "dat", args.db_ref[:12], datname + ".dat"))
    entries = parse_dat(datbytes.decode("utf-8"))
    build_id = crc32(datbytes)
    codes = code_table(parse_codes(datbytes.decode("utf-8"))) if sid == "gba" else {}
    names = sorted({e[0] for e in entries}, key=lambda s: (s.lower(), s))
    st = {"sys": sid, "dat_roms": len(entries), "names": len(names)}
    pak = os.path.join(args.out, "art", sid + ".pak")

    def write_db():
        """The database, once the pack is there: the loose match prefers
        releases with a picture (--no-art: those of an existing pack, else
        what pictures.tsv says about them)."""
        img = pak_names(pak, build_id)
        loose, n = loose_table(sid, entries, img and (lambda g: img.get(name_hash(g))))
        if img is None:
            with open(CHOICES, encoding="utf-8") as f:
                ch = choices_read(f.read(), sid, build_id)
            if ch is None:
                log("%s: no art pack of this DAT and pictures.tsv is of another: "
                    "the loose match does not know the pictures" % sid)
            else:
                loose = choices_apply(loose, ch)
        elif args.write_choices:
            args.choices[sid] = choices_text(sid, build_id, choices_of(loose, loose_table(sid, entries)[0]))
        n_loose = len(loose)
        loose = {**codes, **loose}  # a title goes before a code of the same hash
        db, _names = build_tdb(sysno, entries, build_id, loose)
        write_atomic(os.path.join(args.out, "titles", sid + ".db"), db)
        st.update({"db_bytes": len(db), "loose": n_loose, "codes": len(codes), "loose_keys": n["keys"],
                   "loose_region": n["region"], "loose_head": n["head"], "loose_wait": n["wait"],
                   "loose_starts": n["starts"], "loose_version": n["version"]})
    if args.no_art:
        write_db()
        return st
    files = thumb_listing(src, repo, tref)
    cache = os.path.join(args.out, "cache", repo)
    os.makedirs(cache, exist_ok=True)

    def resolve(path, depth=0):
        """(sha, path) of the image a thumbnail path ends at, or None."""
        ent = files.get(path)
        if not ent:
            return None
        mode, sha = ent
        if mode != "120000":
            return sha, path
        if depth > 4:
            return None
        lp = os.path.join(cache, sha + ".link")
        if os.path.exists(lp):
            target = open(lp, encoding="utf-8").read()
        else:
            data = fetch(raw_url("libretro-thumbnails/" + repo, tref, path))
            if data is None:
                return None
            target = data.decode("utf-8").strip()
            with open(lp, "w", encoding="utf-8") as f:
                f.write(target)
        tp = os.path.normpath(os.path.join(os.path.dirname(path), target)).replace(os.sep, "/")
        return resolve(tp, depth + 1)

    # thumbnails per name, in preference order: box art, else title screen,
    # each under the game name, else a ROM name stem, else the loose match
    stems_of = {}
    for g, rom, _s, _c in entries:
        stem = strip_ext(rom)
        if stem not in stems_of.setdefault(g, []):
            stems_of[g].append(stem)
    matched, ambiguous = match_thumbs(names, stems_of, files)
    for n, kind, paths in ambiguous:
        log("%s: ambiguous loose %s match for %r: %s (not used)" % (sid, kind, n, paths))
    cands = {}
    how = {"name": 0, "stem": 0, "loose": 0}
    for n in names:
        for path, kind, h in matched.get(n, ()):
            r = resolve(path)
            if r:
                cands.setdefault(n, []).append((r[0], r[1], kind, h))
    if args.limit:
        cands = {n: cands[n] for n in sorted(cands)[:args.limit]}
    cache = os.path.join(args.out, "cache", repo)
    blobs, fails = encode_all(args, repo, tref, cache, pool, ppool, sid,
                              {c[0]: c[1] for cl in cands.values() for c in cl[:1]})
    # a box picture that does not decode: the title screen instead
    second = {c[0]: c[1] for cl in cands.values() if cl[0][0] in fails
              for c in cl[1:2] if c[0] not in blobs and c[0] not in fails}
    if second:
        b2, f2 = encode_all(args, repo, tref, cache, pool, ppool, sid, second)
        blobs.update(b2)
        fails |= f2
    choice = {}
    kinds = {"box": 0, "title": 0}
    for n, cl in cands.items():
        for c in cl:
            if c[0] in blobs:
                choice[n] = c[:3]
                kinds[c[2]] += 1
                how[c[3]] += 1
                break
    # a name without art borrows a sibling release's (same title, other
    # region/revision), by region preference
    by_base = {}
    for n in choice:
        by_base.setdefault(base_title(n), []).append(n)
    borrowed = 0
    for n in names:
        if n in choice or MULTICART.search(base_title(n)):
            continue
        sib = by_base.get(base_title(n))
        if not sib:
            continue

        def rank(m):
            r = region_of(m)
            return (REGION_PREF.index(r) if r in REGION_PREF else 99, len(m), m)
        best = sorted(sib, key=rank)[0]
        choice[n] = choice[best][:2] + ("borrowed",)
        borrowed += 1
    # a homebrew name still without art: another version of the same
    # homebrew game that the DAT does not list (version_thumbs); the first
    # picture that decodes, and only the chosen ones go into the pack
    vt = version_thumbs([n for n in names if n not in choice], stems_of, files)
    if args.limit:
        vt = {n: vt[n] for n in sorted(vt)[:args.limit]}
    vres = {n: [r + (kind,) for p, kind in cl for r in [resolve(p)] if r] for n, cl in vt.items()}
    vtodo = {r[0]: r[1] for rl in vres.values() for r in rl if r[0] not in blobs and r[0] not in fails}
    vblobs, vfails = encode_all(args, repo, tref, cache, pool, ppool, sid, vtodo) if vtodo else ({}, set())
    versions = 0
    for n in sorted(vres):
        for sha, path, kind in vres[n]:
            b = blobs.get(sha) or vblobs.get(sha)
            if b:
                blobs[sha] = b
                choice[n] = (sha, path, "version")
                versions += 1
                break
    order = sorted(blobs)
    img_of = {sha: i for i, sha in enumerate(order)}
    name_map = {}
    for n, c in choice.items():
        if c[0] in img_of:
            name_map[name_hash(n)] = img_of[c[0]]
    crc_map = {}
    for g, _rom, _s, c in entries:
        if g in choice and choice[g][0] in img_of:
            crc_map[c] = img_of[choice[g][0]]
    parts = build_pak(sysno, build_id, [blobs[s] for s in order], name_map, crc_map)
    os.makedirs(os.path.dirname(pak), exist_ok=True)
    with open(pak + ".tmp", "wb") as f:
        for p in parts:
            f.write(p)
    os.replace(pak + ".tmp", pak)
    write_db()
    st.update({"with_art": len(name_map), "box": kinds["box"], "title": kinds["title"],
               "by_name": how["name"], "by_stem": how["stem"], "by_loose": how["loose"],
               "ambiguous": len(ambiguous), "borrowed": borrowed, "by_version": versions,
               "images": len(order), "failed": len(fails),
               "pak_bytes": os.path.getsize(pak),
               "avg_blob": (sum(len(blobs[s]) for s in order) // max(1, len(order)))})
    return st


ATTRIBUTION = """Frog2000 title database and box-art packs
========================================

/system/titles/<system>.db
  Built by tools/artpack from the No-Intro DAT files of the
  libretro-database project (https://github.com/libretro/libretro-database,
  commit {db_ref}, metadat/no-intro/), which are licensed under the
  Creative Commons Attribution-ShareAlike 4.0 International licence
  (CC-BY-SA 4.0, text in CC-BY-SA-4.0.txt).  The .db files are an
  adaptation (the game names and ROM CRC-32 checksums, re-encoded in a
  binary index) and are distributed under the same licence, CC-BY-SA 4.0.
  The data originates from No-Intro (https://no-intro.org) via
  libretro-database.

/system/art/<system>.pak (optional art pack)
  Box art and title screens from the libretro-thumbnails project
  (https://github.com/libretro-thumbnails), scaled to 144x192 and
  re-encoded with a 256-colour palette.  Repositories and commits:
{thumbs}
  The pictures are the cover art and title screens of the respective
  games, collected by the libretro-thumbnails contributors; the
  trademarks and copyrights in them belong to their owners.  They are not
  on the Frog2000 card and not part of it: whoever wants them makes the pack
  with tools/artpack, to see the covers of their own games in the list.
  Delete /system/art/ to remove them; Frog2000 works without it.
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--systems", default=",".join(s[0] for s in SYSTEMS))
    ap.add_argument("--jobs", type=int, default=8)
    ap.add_argument("--no-art", action="store_true")
    ap.add_argument("--write-choices", action="store_true",
                    help="write pictures.tsv from the packs in --out (with --no-art: the packs that are there)")
    ap.add_argument("--limit", type=int, default=0, help="art for the first N names only (tests)")
    ap.add_argument("--db-ref", default=os.environ.get("ARTPACK_DB_REF", DB_REF))
    args = ap.parse_args()
    args.choices = {}
    want = args.systems.split(",")
    stats = []
    with cf.ThreadPoolExecutor(args.jobs) as pool, \
            cf.ProcessPoolExecutor(os.cpu_count() or 2) as ppool:
        for s in SYSTEMS:
            if s[0] in want:
                stats.append(do_system(args, s, pool, ppool))
                log(stats[-1])
    if args.write_choices:
        if set(args.choices) != {s[0] for s in SYSTEMS}:
            sys.exit("artpack: --write-choices needs the packs of all systems")
        write_atomic(CHOICES, (CHOICES_HEAD + "".join(args.choices[s[0]] for s in SYSTEMS)).encode())
    lic = cached_fetch(raw_url(DB_REPO, args.db_ref, "LICENSE"),
                       os.path.join(args.out, "src", "dat", args.db_ref[:12], "LICENSE"))
    ld = os.path.join(args.out, "licenses")
    write_atomic(os.path.join(ld, "CC-BY-SA-4.0.txt"), lic)
    thumbs = "\n".join("    libretro-thumbnails/%s %s" % (s[3], os.environ.get(
        "ARTPACK_THUMB_REF_" + s[0].upper(), s[4])) for s in SYSTEMS if s[0] in want)
    write_atomic(os.path.join(ld, "titles-and-art-ATTRIBUTION.txt"),
                 ATTRIBUTION.format(db_ref=args.db_ref, thumbs=thumbs).encode())
    lines = []
    tot_db = tot_pak = 0
    for s in stats:
        lines.append(" ".join("%s=%s" % kv for kv in s.items()))
        tot_db += s["db_bytes"]
        tot_pak += s.get("pak_bytes", 0)
    lines.append("total db_bytes=%d pak_bytes=%d (%.1f MB)" % (tot_db, tot_pak, tot_pak / 1e6))
    write_atomic(os.path.join(args.out, "stats.txt"), ("\n".join(lines) + "\n").encode())
    print("\n".join(lines))


if __name__ == "__main__":
    main()
