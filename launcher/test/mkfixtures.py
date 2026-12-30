#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mkfixtures.py OUTDIR STANDIN

Builds the SD-card fixture trees for the launcher host tests under
OUTDIR/<tree>/ (each a complete FROG_SD root).  No third-party data: ROMs
are fake bytes with made-up names, box art is generated here with PIL (PNG and JPEG of
several sizes and aspect ratios), zip ROMs are built with zipfile.  STANDIN
(the stand-in player) is installed as every system/cores/frog2000-<core> and
as bench/bin/frogbench-run, except where a tree tests a missing player.

Trees:
  mixed    19 games in SNES/, Gameboy Advance/, Sega Genesis/,
           NES/, Gameboy/, Gameboy Color/ plus odd cases (hidden and "._"
           files, a folder named like a ROM, foreign extensions, long and
           UTF-8 names, tagged names), box art for some games (portrait,
           landscape, square, tiny, huge, odd case, corrupt), a zip ROM,
           a bench folder with .fbench jobs
  one      one system (Game Boy) with one ROM
  all6     six systems (mixed alias folders, /roms too) and Benchmark
  allsys   all6 and the later systems: more rows than fit
  sega8    Master System and Game Gear ROMs for the titles: by name, with a
           512-byte header (plain and zipped), by CRC
  empty    rom/ exists, no ROMs
  nav      Game Boy Advance with 40 games, for navigation
  toast    Game Boy keys exit2.. kill9 .. segv ok0; Genesis without player
  art      Super NES with 60 games, each with generated art (LRU test)
  aliases  every alias spelling, /rom and /roms, unknown folders
  manynames  Game Boy with long, UTF-8 and tagged names (marquee/placeholder)
  ident    title databases and art packs built with tools/artpack/artpack.py
           from a made-up DAT (IDENT below), and ROMs identified each way:
           No-Intro file name, raw CRC (plain, iNES header, SNES copier
           header, SMD interleave), zip central-directory CRC, a zipped
           headered NES ROM, the Game Boy Color database from rom/gb, a
           duplicate title, unknown ROMs, a 2 MiB ROM, user art over the pack
"""
import io
import os
import shutil
import struct
import sys
import zipfile
import zlib

from PIL import Image, ImageDraw, ImageFont

CORES = ["gambatte", "quicknes", "snes9x2005", "gpsp_multicore", "picodrive", "pce_fast"]

# mygames-setup.sh SELECTION (folder, file)
MIXED = [
    ("SNES", "Super Meteors.smc"),
    ("SNES", "Donkey Zap Country 2 - Daisy_s Trek Quest.smc"),
    ("SNES", "Super Mango Kart.smc"),
    ("SNES", "Star Fog.smc"),
    ("SNES", "Super Mango World 2 - Yucca_s Island.smc"),
    ("SNES", "Super Mango RPG - Legend of the Seven Ferns.smc"),
    ("Gameboy Advance", "Golden Sea.gba"),
    ("Gameboy Advance", "Mango Kart - Super Circuit.gba"),
    ("Gameboy Advance", "Castlemania - Aria of Sunset.gba"),
    ("Gameboy Advance", "Tony Duck's Pro Skater 2.gba"),
    ("Sega Genesis", "Sunny the Squirrel 2.gen"),
    ("Sega Genesis", "Vectorcat.gen"),
    ("Sega Genesis", "Grapes _N Gravel.gen"),
    ("NES", "Super Mango Bros 3.nes"),
    ("NES", "Battlefrogs.nes"),
    ("NES", "Kitty_s Adventure.nes"),
    ("Gameboy", "Poketan Red.zip"),
    ("Gameboy Color", "Legend of Zebra - Lynx's Awakening DX.zip"),
    ("Gameboy Color", "Shandra.zip"),
]


def rom_bytes(name, size=4096):
    seed = sum(name.encode()) & 0xff
    return bytes((seed + i * 7) & 0xff for i in range(size))


def put(root, rel, data=b"", mode=0o644):
    p = os.path.join(root, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "wb") as f:
        f.write(data if isinstance(data, bytes) else data.encode())
    os.chmod(p, mode)
    return p


def zip_rom(inner, extra_junk=True):
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w", zipfile.ZIP_DEFLATED) as z:
        if extra_junk:
            z.writestr("__MACOSX/._" + inner, b"mac fork")
        z.writestr(inner, rom_bytes(inner, 32768))
    return b.getvalue()


def art(w, h, label, fmt="PNG", seed=0, alpha=False):
    """A recognisable test card: a two-colour gradient picked by seed, a
    white/black frame, a yellow diagonal, the label and the source size in
    a font scaled to the image (PIL's built-in font).  Alpha: a
    checkerboard of 16 px squares at alpha 96."""
    hues = [(200, 40, 40), (40, 160, 60), (50, 90, 200), (210, 150, 30), (150, 50, 180),
            (30, 160, 170), (220, 90, 140), (120, 120, 40), (90, 60, 30), (60, 60, 60)]
    c0 = hues[seed % len(hues)]
    c1 = hues[(seed * 3 + 1) % len(hues)]
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        t = y / max(1, h - 1)
        row = tuple(int(c0[k] * (1 - t) + c1[k] * t) for k in range(3))
        for x in range(w):
            px[x, y] = row
    if alpha:
        a = Image.new("L", (w, h), 255)
        ad = ImageDraw.Draw(a)
        for y in range(0, h, 16):
            for x in range(0, w, 16):
                if (x // 16 + y // 16) % 2:
                    ad.rectangle([x, y, x + 15, y + 15], fill=96)
        im.putalpha(a)
    d = ImageDraw.Draw(im)
    d.rectangle([0, 0, w - 1, h - 1], outline=(255, 255, 255))
    d.rectangle([1, 1, w - 2, h - 2], outline=(0, 0, 0))
    d.line([0, 0, w - 1, h - 1], fill=(255, 255, 0), width=max(1, w // 100))
    size = max(8, min(w, h) // 8)
    font = ImageFont.load_default(size=size)
    tx = max(3, w // 12)
    d.text((tx, h // 3), label, fill=(255, 255, 255), font=font)
    d.text((tx, h // 3 + size + 2), "%dx%d %s" % (w, h, fmt), fill=(255, 255, 255), font=font)
    b = io.BytesIO()
    if fmt == "JPEG":
        im.convert("RGB").save(b, "JPEG", quality=85)
    elif fmt == "PJPEG":
        im.convert("RGB").save(b, "JPEG", quality=85, progressive=True)
    else:
        im.save(b, "PNG")
    return b.getvalue()


def install_players(root, standin, skip=()):
    for c in CORES:
        if c in skip:
            continue
        p = os.path.join(root, "system/cores/frog2000-" + c)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        shutil.copy(standin, p)
        os.chmod(p, 0o755)
    p = os.path.join(root, "bench/bin/frogbench-run")
    os.makedirs(os.path.dirname(p), exist_ok=True)
    shutil.copy(standin, p)
    os.chmod(p, 0o755)


def base(root, standin, skip=(), bench=False):
    if os.path.isdir(root):
        shutil.rmtree(root)
    os.makedirs(os.path.join(root, "bios"))
    put(root, "bios/bisrv.asd", b"fake boot image")
    os.makedirs(os.path.join(root, "save"))
    install_players(root, standin, skip)
    if not bench:
        # frogbench-run present but no job file: no Benchmark row
        pass


def t_mixed(root, standin):
    base(root, standin)
    for folder, f in MIXED:
        if f.endswith(".zip"):
            inner = os.path.splitext(f)[0] + (".gb" if folder == "Gameboy" else ".gbc")
            put(root, "rom/%s/%s" % (folder, f), zip_rom(inner))
        else:
            put(root, "rom/%s/%s" % (folder, f), rom_bytes(f))
    # odd cases
    put(root, "rom/SNES/.hidden.smc", rom_bytes("h"))
    put(root, "rom/SNES/._Super Meteors.smc", b"mac fork")
    put(root, "rom/SNES/notes.txt", "not a rom")
    put(root, "rom/SNES/Super Mango World (USA) (Rev 1) [!].sfc", rom_bytes("smw"))
    put(root, "rom/SNES/Legend of Zebra, The - A Lynx to the Past (USA).sfc", rom_bytes("z3"))
    os.makedirs(os.path.join(root, "rom/SNES/Folder.smc"))
    put(root, "rom/Gameboy Advance/._Golden Sea.gba", b"mac fork")
    put(root, "rom/Gameboy Advance/Pokétan Émeraude (France).gba", rom_bytes("pe"))
    put(root, "rom/Gameboy Advance/Mango & Lilac - Superstar Saga + Extra Long Subtitle Edition (USA).gba",
        rom_bytes("ml"))
    put(root, "rom/Gameboy Advance/readme.md", "x")
    put(root, "rom/NES/Battlefrogs.NES.bak", "x")
    put(root, "rom/Gameboy/Tetrap.gbc", rom_bytes("t"))  # .gbc is not a Game Boy (gb) extension
    put(root, "rom/Gameboy/Tetrap.gb", rom_bytes("t2"))
    # box art: portrait, landscape, square, tiny, huge, odd case, corrupt, JPEG/PNG
    put(root, "rom/SNES/art/Super Meteors.png", art(300, 420, "Super Meteors", seed=1))
    put(root, "rom/SNES/art/Super Mango Kart.jpg", art(640, 360, "Super Mango Kart", "JPEG", seed=2))
    put(root, "rom/SNES/art/Star Fog.png", art(256, 256, "Star Fog", seed=3))
    put(root, "rom/SNES/art/Super Mango RPG - Legend of the Seven Ferns.png",
        art(64, 48, "RPG", seed=4))
    put(root, "rom/SNES/art/SUPER MANGO WORLD 2 - YUCCA_S ISLAND.JPEG",
        art(144, 192, "Yucca", "PJPEG", seed=5))
    put(root, "rom/SNES/art/Donkey Zap Country 2 - Daisy_s Trek Quest.png", b"\x89PNG\r\n\x1a\nbroken")
    put(root, "rom/SNES/art/Super Mango World (USA) (Rev 1) [!].png", art(1000, 1000, "SMW huge", seed=6))
    put(root, "rom/Gameboy Advance/Art/Golden Sea.png", art(240, 160, "Golden Sea", seed=7, alpha=True))
    put(root, "rom/Gameboy Advance/Art/Castlemania - Aria of Sunset.jpg",
        art(200, 300, "Aria of Sunset", "JPEG", seed=8))
    put(root, "rom/Gameboy Color/art/Shandra.png", art(160, 144, "Shandra", seed=9))
    put(root, "rom/Gameboy Color/art/Legend of Zebra - Lynx's Awakening DX.jpg",
        art(1200, 1600, "LADX scan", "JPEG", seed=2))
    put(root, "rom/Gameboy Advance/Art/Tony Duck's Pro Skater 2.png", art(1500, 1500, "too big", seed=3))
    # bench
    put(root, "bench/mixed.fbench", "# test job file\nfrogbench-snes9x2005-frog2000 rom:snes/Super Meteors.smc\n")
    put(root, "bench/homebrew.fbench", "# homebrew\n")
    put(root, "bench/A very long benchmark job file name that needs the marquee.fbench", "#\n")
    put(root, "bench/._mixed.fbench", "mac fork")
    put(root, "bench/notes.txt", "x")
    os.makedirs(os.path.join(root, "bench/results"))


def t_one(root, standin):
    base(root, standin)
    put(root, "rom/gb/Tobu Tobu Girl.gb", rom_bytes("tobu"))
    os.makedirs(os.path.join(root, "rom/sms"))          # folders without games: no row
    put(root, "rom/gg/readme.txt", "no game")
    put(root, "rom/nes/art/Somebody.png", b"no game either")


def t_all6(root, standin):
    base(root, standin)
    put(root, "rom/Gameboy/libbet.gb", rom_bytes("libbet"))
    put(root, "rom/Gameboy/tobu.gb", rom_bytes("tobu"))
    put(root, "rom/Gameboy Color/ucity.gbc", rom_bytes("ucity"))
    put(root, "rom/Gameboy Color/tobudx.gb", rom_bytes("tobudx"))
    put(root, "rom/GBA/tigermoth.gba", rom_bytes("tiger"))
    put(root, "roms/Gameboy Advance/voxelburg_jam.gba", rom_bytes("vox"))
    put(root, "rom/NES/thwaite.nes", rom_bytes("thwaite"))
    put(root, "rom/NES/super_tilt_bro_E.nes", rom_bytes("stb"))
    put(root, "rom/SNES/gothicvania.sfc", rom_bytes("gv"))
    put(root, "rom/SNES/kannagi_mode7.smc", rom_bytes("k7"))
    put(root, "rom/SNES/moonbase_m7test.smc", rom_bytes("mb"))
    put(root, "rom/Sega Genesis/dragons_castle_witch.bin", rom_bytes("dcw"))
    put(root, "rom/Sega Genesis/miniplanets_remix_rev04.bin", rom_bytes("mp"))
    put(root, "rom/Sega Genesis/sgdk_cube3d.bin", rom_bytes("c3d"))
    put(root, "bench/homebrew.fbench", "# homebrew\n")
    put(root, "bench/mixed.fbench", "# mixed\n")


def t_allsys(root, standin):
    t_all6(root, standin)
    put(root, "rom/Master System/anguna.sms", rom_bytes("anguna"))
    put(root, "rom/Master System/lander.sms", rom_bytes("lander"))
    put(root, "rom/sms/waimanu.sms", rom_bytes("waimanu"))
    put(root, "rom/sms/pocket.gg", rom_bytes("pocket"))      # not a Master System extension
    put(root, "rom/Game Gear/pocket.gg", rom_bytes("pocket"))
    put(root, "rom/GG/swab.gg", rom_bytes("swab"))
    put(root, "rom/GG/zebra.sms", rom_bytes("zebra"))        # a Master System game made for it
    put(root, "rom/PC Engine/reflectron.pce", rom_bytes("reflectron"))
    put(root, "rom/TurboGrafx-16/santatlantean.pce", rom_bytes("santatlantean"))
    put(root, "rom/pce/disc.cue", "no card")                 # no CD games


def t_empty(root, standin):
    base(root, standin)
    os.makedirs(os.path.join(root, "rom/SNES"))
    put(root, "rom/SNES/._Super Meteors.smc", "mac fork")
    put(root, "rom/SNES/readme.txt", "no roms here")


def t_nav(root, standin):
    base(root, standin)
    for i in range(1, 41):
        put(root, "rom/Gameboy Advance/Game %d.gba" % i, rom_bytes("g%d" % i, 512))


def t_toast(root, standin):
    base(root, standin, skip=("picodrive",))
    for k in ["exit1", "exit2", "exit3", "exit4", "exit5", "exit127", "exit129", "exit139",
              "kill9", "kill11", "kill15", "ok0", "segv"]:
        put(root, "rom/gb/%s.gb" % k, rom_bytes(k, 256))
    put(root, "rom/genesis/missing.bin", rom_bytes("missing", 256))
    # a player file that cannot be executed (not ELF, no #!)
    put(root, "rom/nes/noexec.nes", rom_bytes("noexec", 256))
    put(root, "system/cores/frog2000-quicknes", "not a program\n", mode=0o755)


def t_art(root, standin):
    base(root, standin)
    sizes = [(300, 420), (640, 360), (256, 256), (144, 192), (500, 700), (96, 96), (800, 600)]
    for i in range(1, 61):
        w, h = sizes[i % len(sizes)]
        fmt = "JPEG" if i % 3 == 0 else "PNG"
        ext = ".jpg" if fmt == "JPEG" else ".png"
        put(root, "rom/SNES/Game %02d.sfc" % i, rom_bytes("s%d" % i, 512))
        put(root, "rom/SNES/art/Game %02d%s" % (i, ext), art(w, h, "Game %02d" % i, fmt, seed=i))


def t_aliases(root, standin):
    base(root, standin)
    put(root, "rom/SNES/a-snes.smc", rom_bytes("1"))
    put(root, "rom/snes/b-snes.sfc", rom_bytes("2"))
    put(root, "roms/Super_Nintendo/c-snes.smc", rom_bytes("3"))
    put(root, "rom/Gameboy Advance/a-gba.gba", rom_bytes("4"))
    put(root, "ROMS/gameboy-advance/b-gba.gba", rom_bytes("5"))
    put(root, "rom/Sega Genesis/a-md.gen", rom_bytes("6"))
    put(root, "rom/Mega Drive/b-md.md", rom_bytes("7"))
    put(root, "rom/MD/c-md.smd", rom_bytes("8"))
    put(root, "rom/NES/a-nes.nes", rom_bytes("9"))
    put(root, "rom/FC/b-nes.nes", rom_bytes("10"))
    put(root, "rom/Famicom/c-nes.nes", rom_bytes("11"))
    put(root, "rom/Gameboy/a-gb.gb", rom_bytes("12"))
    put(root, "roms/GB/b-gb.gb", rom_bytes("13"))
    put(root, "rom/Gameboy/c-gb.gbc", rom_bytes("14"))       # not a gb extension
    put(root, "rom/Gameboy Color/a-gbc.gbc", rom_bytes("15"))
    put(root, "rom/Gameboy Color/b-gbc.gb", rom_bytes("16"))
    put(root, "rom/Game Boy Colour/c-gbc.cgb", rom_bytes("17"))
    put(root, "rom/Gameboy Color/d-gbc.zip", zip_rom("d-gbc.gbc"))
    put(root, "rom/N64/mango64.z64", rom_bytes("18"))
    put(root, "rom/arcade/pacman.zip", zip_rom("pacman.rom"))
    put(root, "rom/.hiddenfolder/x.gb", rom_bytes("19"))
    put(root, "rom/Gameboy/.secret.gb", rom_bytes("20"))
    put(root, "rom/Gameboy/._a-gb.gb", "mac fork")


def t_manynames(root, standin):
    base(root, standin)
    names = [
        "Legend of Zebra, The - Lynx's Awakening DX (USA, Europe) (Rev 2) (SGB Enhanced).gb",
        "Pokétan Pinball (Europe) (En,Fr,De,Es,It) (Rumble Version).gb",
        "A.gb",
        "Super Mango Land 2 - 6 Golden Coins (USA, Europe) (Rev 2).gb",
        "Kitty's Dream Land 2 (USA, Europe) (SGB Enhanced).gb",
        "Mega Man - Dr. Wily's Revenge (Europe).gb",
        "Supercalifragilisticexpialidocious Adventures of the Very Long Word.gb",
        "Game 2.gb",
        "Game 10.gb",
        "game 1.gb",
        "日本語のゲーム.gb",
    ]
    for n in names:
        put(root, "rom/Gameboy/" + n, rom_bytes(n))


# ---- ident: databases and packs from a made-up DAT ----
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "artpack"))
import artpack  # noqa: E402

SYSNO = {"gb": 0, "gbc": 1, "gba": 2, "nes": 3, "snes": 4, "genesis": 5, "sms": 6, "gg": 7, "pce": 8}


def body(tag, size):
    """deterministic pseudo-random ROM bytes"""
    out = bytearray()
    x = zlib.crc32(tag.encode()) or 1
    while len(out) < size:
        x = (x * 1103515245 + 12345) & 0x7fffffff
        out += struct.pack("<I", x ^ (x >> 11))
    return bytes(out[:size])


INES = b"NES\x1a" + bytes([2, 1, 0, 0]) + bytes(8)
COPIER = bytes(512)


def smd(plain):
    """SMD file: 512-byte header, 16 KiB blocks, odd bytes in the first half"""
    out = bytearray(512)
    for o in range(0, len(plain), 16384):
        b = plain[o:o + 16384]
        out += b[1::2] + b[0::2]
    return bytes(out)


def ident_roms():
    """[(sys, folder, file, bytes)], and the DAT entries per system
    {sys: [(game, romfile, size, crc)]}"""
    kitty, zebra, meteors = body("kitty", 40960), body("zebra", 24576), body("meteors", 24576)
    t1, t2 = body("tetrap-u", 8192), body("tetrap-e", 8192)
    sm, fz = body("super-meteors", 65536), body("f-zero", 32768)
    sunny, sunny2 = body("sunny", 32768), body("sunny2", 16384)
    dx, tet = body("ladx", 32768), body("tetrap-gb", 32768)
    zipped = lambda inner, data: zip_bytes(inner, data)  # noqa: E731
    roms = [
        ("nes", "NES", "Super Mango Bros. (World).nes", INES + body("smb-not-in-dat", 24576)),
        ("nes", "NES", "kitty.nes", INES + kitty),
        ("nes", "NES", "zebra.zip", zipped("zebra.nes", INES + zebra)),
        ("nes", "NES", "meteors.zip", zipped("Meteors (USA).nes", INES + meteors)),
        ("nes", "NES", "t1.nes", INES + t1),
        ("nes", "NES", "t2.nes", INES + t2),
        ("nes", "NES", "my_homebrew_game.nes", INES + body("homebrew", 8192)),
        ("nes", "NES", "big.nes", INES + body("big", 2 << 20)),
        ("snes", "SNES", "sm.smc", COPIER + sm),
        ("snes", "SNES", "fzero.sfc", fz),
        ("genesis", "Sega Genesis", "sunny.smd", smd(sunny)),
        ("genesis", "Sega Genesis", "sunny2.bin", sunny2),
        # the same dumps again: as a zip (another file type) and as a copy
        # (the same file type): the titles must still tell them apart
        ("genesis", "Sega Genesis", "sunny.zip", zip_bytes("sunny.smd", smd(sunny))),
        ("genesis", "Sega Genesis", "sunny2 copy.bin", sunny2),
        ("gb", "Gameboy", "dx.gb", dx),
        ("gb", "Gameboy", "Tetrap (World) (Rev 1).gb", body("tetrap-not-in-dat", 4096)),
        ("gb", "Gameboy", "Puzzle_Bobble.gb", tet),
    ]
    c = zlib.crc32
    dat = {
        "nes": [("Super Mango Bros. (World)", "Super Mango Bros. (World).nes", 24592, 0x11111111),
                ("Kitty's Adventure (USA)", "Kitty's Adventure (USA).nes", 40960, c(kitty)),
                ("Legend of Zebra, The (USA)", "Legend of Zebra, The (USA).nes", 24576, c(zebra)),
                # a headered NES ROM is listed with its whole-file CRC too
                ("Meteors (USA)", "Meteors (USA).nes", 24592, c(INES + meteors)),
                ("Meteors (USA)", "Meteors (USA).unh", 24576, c(meteors)),
                ("Tetrap (USA)", "Tetrap (USA).nes", 8192, c(t1)),
                ("Tetrap (Europe)", "Tetrap (Europe).nes", 8192, c(t2))],
        "snes": [("Super Meteors (Japan, USA) (En,Ja)", "Super Meteors (Japan, USA) (En,Ja).sfc", 65536, c(sm)),
                 ("F-Zero (USA)", "F-Zero (USA).sfc", 32768, c(fz))],
        "genesis": [("Sunny The Squirrel (USA, Europe)", "Sunny The Squirrel (USA, Europe).md", 32768, c(sunny)),
                    ("Sunny The Squirrel 2 (World)", "Sunny The Squirrel 2 (World).md", 16384, c(sunny2))],
        "gb": [("Tetrap (World) (Rev 1)", "Tetrap (World) (Rev 1).gb", 32768, 0x22222222),
               ("Puzzle Bobble (Japan)", "Puzzle Bobble (Japan).gb", 32768, c(tet))],
        "gbc": [("Legend of Zebra, The - Lynx's Awakening DX (USA, Europe) (Rev 2) (SGB Enhanced)",
                 "Legend of Zebra, The - Lynx's Awakening DX (USA, Europe) (Rev 2) (SGB Enhanced).gbc",
                 32768, c(dx))],
    }
    return roms, dat


def zip_bytes(inner, data):
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr(inner, data)
    return b.getvalue()


# pack art per system: game -> (test-card seed, w, h); Tetrap (Europe) and
# Puzzle Bobble have none; no Genesis pack at all.  F-Zero's image is in the
# pack's CRC index only (no name key): the launcher's CRC lookup finds it.
IDENT_ART_CRC_ONLY = {"F-Zero (USA)"}
IDENT_ART = {
    "nes": {"Super Mango Bros. (World)": (1, 300, 420), "Kitty's Adventure (USA)": (2, 256, 256),
            "Legend of Zebra, The (USA)": (3, 640, 360), "Meteors (USA)": (4, 200, 300),
            "Tetrap (USA)": (5, 120, 160)},
    "snes": {"Super Meteors (Japan, USA) (En,Ja)": (6, 300, 420), "F-Zero (USA)": (7, 300, 420)},
    "gb": {"Tetrap (World) (Rev 1)": (8, 160, 144)},
    "gbc": {"Legend of Zebra, The - Lynx's Awakening DX (USA, Europe) (Rev 2) (SGB Enhanced)": (9, 300, 300)},
}


def ident_dbs(root):
    _roms, dat = ident_roms()
    for sid, entries in dat.items():
        build_id = zlib.crc32(sid.encode())
        db, _names = artpack.build_tdb(SYSNO[sid], entries, build_id)
        put(root, "system/titles/%s.db" % sid, db)
        if sid not in IDENT_ART:
            continue
        images, name_map, crc_map = [], {}, {}
        for g, (seed, w, h) in sorted(IDENT_ART[sid].items()):
            images.append(artpack.encode_image(art(w, h, "PACK " + g.split(" (")[0][:10], seed=seed)))
            if g not in IDENT_ART_CRC_ONLY:
                name_map[artpack.name_hash(g)] = len(images) - 1
            for eg, _rom, _sz, crc in entries:
                if eg == g:
                    crc_map[crc] = len(images) - 1
        put(root, "system/art/%s.pak" % sid,
            b"".join(artpack.build_pak(SYSNO[sid], build_id, images, name_map, crc_map)))


def t_ident(root, standin):
    base(root, standin)
    roms, _dat = ident_roms()
    for _sid, folder, f, data in roms:
        put(root, "rom/%s/%s" % (folder, f), data)
    ident_dbs(root)
    # user art beats the pack (kitty has pack art too)
    put(root, "rom/NES/art/kitty.png", art(144, 192, "USER kitty", seed=0))


def t_sega8(root, standin):
    """anguna: named like No-Intro's; lander: a header in front; wai: the same
    in a zip; swab: a plain Game Gear ROM"""
    base(root, standin)
    roms = {k: body("sega8 " + k, n) for k, n in (("lander", 32768), ("wai", 49152), ("swab", 32768))}
    put(root, "rom/sms/Angular Quest (World).sms", rom_bytes("angular"))
    put(root, "rom/sms/lander.sms", COPIER + roms["lander"])
    put(root, "rom/sms/wai.zip", zip_bytes("wai.sms", COPIER + roms["wai"]))
    put(root, "rom/gg/swab.gg", roms["swab"])
    c = zlib.crc32
    for sid, ents in (
            ("sms", [("Angular Quest (World)", 32768, 0x33333333), ("Moon Lander (Europe)", 32768, c(roms["lander"])),
                     ("Penguin Way (Brazil)", 49152, c(roms["wai"]))]),
            ("gg", [("Cotton Swab, The (USA)", 32768, c(roms["swab"]))])):
        put(root, "system/titles/%s.db" % sid,
            artpack.build_tdb(SYSNO[sid], [(g, g + "." + sid, n, x) for g, n, x in ents], 8)[0])


def t_pce(root, standin):
    """jade: named like No-Intro's; ninja: a header in front; boat: the same in
    a zip; drill: a plain ROM of 384 KiB"""
    base(root, standin)
    roms = {k: body("pce " + k, n) for k, n in (("ninja", 262144), ("boat", 131072), ("drill", 393216))}
    put(root, "rom/pce/Jade Hopper (USA).pce", rom_bytes("jade"))
    put(root, "rom/pce/ninja.pce", COPIER + roms["ninja"])
    put(root, "rom/pce/boat.zip", zip_bytes("boat.pce", COPIER + roms["boat"]))
    put(root, "rom/pce/drill.pce", roms["drill"])
    c = zlib.crc32
    ents = [("Jade Hopper (USA)", 262144, 0x33333333), ("Quiet Ninja, The (Japan)", 262144, c(roms["ninja"])),
            ("Boat Rally (Japan)", 131072, c(roms["boat"])), ("Drill Star (USA)", 393216, c(roms["drill"]))]
    put(root, "system/titles/pce.db", artpack.build_tdb(SYSNO["pce"], [(g, g + ".pce", n, x) for g, n, x in ents], 8)[0])


# the loose match: files that are not named like No-Intro's.  The "unlicensed"
# Twins are two games of one name; big and zz_alpha say nothing by their names.
LOOSE_DB = ["Mortal Kombat II (USA)", "Mortal Kombat II (Europe)", "Guess, The (USA)", "Guess, The (Europe)",
            "Twin (Asia) (Unl)", "Twin (Taiwan) (Unl)", "Zebra - Lynx to the Past (USA)", "Aardvark (USA)"]
LOOSE_FILES = {"MORTAL_KOMBAT_2 [!].nes": "Mortal Kombat II (USA)", "012 guess (U).nes": "Guess, The (Europe)",
               "Twin.nes": "Twin (Taiwan) (Unl)", "Zebra- Lynx to the Past [T+Fre].nes": None,
               "zz_alpha.nes": "Aardvark (USA)", "big.nes": None}


def loose_rom(f):
    """the ROM of LOOSE_FILES' file f, without its header"""
    return body("loose " + (LOOSE_FILES[f] or f), (4 << 20) if f == "big.nes" else 8192)


def loose_tree(files=None, table=True):
    def build(root, standin):
        base(root, standin)
        for f in files or LOOSE_FILES:
            put(root, "rom/NES/" + f, INES + loose_rom(f))
        ents = [(g, g + ".nes", 8192, zlib.crc32(body("loose " + g, 8192))) for g in LOOSE_DB]
        pics = {g: i for i, g in enumerate(LOOSE_DB)}
        loose = artpack.loose_table("nes", ents, pics.get)[0] if table else None
        put(root, "system/titles/nes.db", artpack.build_tdb(SYSNO["nes"], ents, 5, loose)[0])
        put(root, "system/art/nes.pak", b"".join(artpack.build_pak(
            SYSNO["nes"], 5, [artpack.encode_image(art(200, 300, "P%d" % i, seed=i + 1)) for i in pics.values()],
            {artpack.name_hash(g): i for g, i in pics.items()}, {e[3]: pics[e[0]] for e in ents})))
    return build


# Game Boy Advance games whose file names say nothing.  file: (code in the
# header, game of that ROM or None: no database knows it)
CODE_DB = {"AAAE": "Alpha Racer (USA)", "ABBP": "Beta Quest (Europe)", "ACCE": "Gamma Golf (USA)"}
CODE_DB.update({"C%02dE" % i: "Delta %02d (USA)" % i for i in range(40)})
CODE_FILES = {"one.gba": ("AAAE", "Alpha Racer (USA)"), "two.gba": ("ABBP", None),
              "three.gba": ("0000", "Gamma Golf (USA)"), "four.gba": ("ACCE", "Beta Quest (Europe)"),
              "Gamma Golf.gba": ("AAAE", None)}


def code_rom(f, code, game, n=8192):
    d = bytearray(body("code " + (game or f), n))
    d[0xac:0xb0] = code.encode()
    return bytes(d)


def code_tree(more):
    """more: 40 other games instead"""
    def build(root, standin):
        base(root, standin)
        files = dict(CODE_FILES)
        if more:
            files = {"zz%02d.gba" % i: ("C%02dE" % i, "Delta %02d (USA)" % i) for i in range(40)}
        crcs = {g: 0x40000000 + i for i, g in enumerate(CODE_DB.values())}
        for f, (code, game) in files.items():
            rom = code_rom(f, code, game)
            put(root, "rom/gba/" + f, rom)
            if game:
                crcs[game] = zlib.crc32(rom)
        ents = [(g, g + ".gba", 8192, c) for g, c in crcs.items()]
        loose = {**artpack.code_table({c: [g] for c, g in CODE_DB.items()}), **artpack.loose_table("gba", ents)[0]}
        put(root, "system/titles/gba.db", artpack.build_tdb(SYSNO["gba"], ents, 6, loose)[0])
        pics = {g: i for i, g in enumerate(crcs)}
        put(root, "system/art/gba.pak", b"".join(artpack.build_pak(
            SYSNO["gba"], 6, [artpack.encode_image(art(150, 150, "C%d" % i, seed=i + 1)) for i in pics.values()],
            {artpack.name_hash(g): i for g, i in pics.items()}, {e[3]: pics[e[0]] for e in ents})))
    return build


TREES = {
    "code": code_tree(False), "codemany": code_tree(True),
    "loose": loose_tree(), "looseold": loose_tree(table=False),
    "looseone": loose_tree(["MORTAL_KOMBAT_2 [!].nes"]),
    "mixed": t_mixed, "one": t_one, "all6": t_all6, "allsys": t_allsys, "sega8": t_sega8, "pce": t_pce, "empty": t_empty, "nav": t_nav,
    "toast": t_toast, "art": t_art, "aliases": t_aliases, "manynames": t_manynames,
    "ident": t_ident,
}


def main():
    out, standin = sys.argv[1], sys.argv[2]
    want = sys.argv[3:] or list(TREES)
    os.makedirs(out, exist_ok=True)
    for name in want:
        TREES[name](os.path.join(out, name), standin)
        print("fixture %s" % name)


if __name__ == "__main__":
    main()
