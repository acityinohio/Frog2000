#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 26 (docs/design.md §6.6): an automatic battery save never holds up a game,
whatever file is on the card and however slow the card is.

A card of 30 GB, full but for some 60 MB at its far end, whose FSInfo does not
say where the free space is, behind a card model that takes its time (QEMU
patch 0013: 2.5 MB/s reads, 0.9 MB/s writes, 3 ms + 2 ms programming a write).
The game (sramrom.py) writes its battery RAM once at the start and then every
512 frames (8.5 s).  Four starts, each with two or three automatic saves:

  new      no save file (the container of 520 KiB is created);
  import   a save of frog2k, /saves/<name>.srm (loaded, then as "new");
  valid    the container of a normal earlier game (in place);
  grow     a container too small for this save (8 KiB: replaced by a new one);
and four more with a card that hangs in a write:
  stall    900 ms inside the first automatic save, in place;
  stallnew 900 ms while the container is created;
  again    900 ms four times while it is created, and a game that writes its
           battery RAM every 128 frames (2.1 s): the next save falls due while
           the first is still being written;
  edges    as "again", and the battery falls to LOW and CRITICAL meanwhile: the
           save of that edge is the next one, as soon as the first is done.

Read from the card's log at the pause: the longest gap between two rounds of
the game loop's sound (gap_max), the longest work of a frame (R line, worst=),
the sound that is missing (gap_ms), and the save's own part of the S line,
sv=<async>/<of them created>/<sync>/<failed> sv_ms=<longest>@<how>
sv_gap=<longest frame during one>.  Checked: gap_max below LIMIT_MS, no sound
missing, every save done by the child (sv: none in the game loop, none
failed, a file made only where there was none that fits), and the save on the
card is the last one the player reported.

FROG2000_SAVE_REPORT=1 only reports (to measure an older player or kernel).
Needs a QEMU with patch 0013, the real launcher and frog2000-snes9x2005.
Artefacts: $OUT/test/s26-autosave/<start>/
"""
import os
import re
import shutil
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402
import sramrom  # noqa: E402

sys.path.insert(0, os.path.dirname(C.HERE_TEST))
import abcheck  # noqa: E402

SLOW = "rkb=2500,wkb=900,wus=3000,pus=2000"
SIZE = "30G"
FREE = 60 << 20
LIMIT_MS = 60          # three frames; the sound's queue holds 130 ms
REPORT = os.environ.get("FROG2000_SAVE_REPORT") == "1"
CASES = os.environ.get("FROG2000_SAVE_CASES", "new import valid grow stall stallnew again edges").split()


def fill_card(img, free):
    """Mark all but the last `free` bytes of the card as used by files of up
    to 3.9 GB (FAT chains and entries only: the image stays sparse), and make
    FSInfo's hint of the next free cluster unknown."""
    with open(img, "r+b") as f:
        f.seek(446 + 8)
        base = struct.unpack("<I", f.read(4))[0] * 512
        f.seek(base)
        b = f.read(512)
        bps, spc, rsv, nf = struct.unpack_from("<HBHB", b, 11)
        total, fatsz = struct.unpack_from("<II", b, 32)
        root, fsinfo = struct.unpack_from("<IH", b, 44)
        cl = bps * spc
        data = base + (rsv + nf * fatsz) * bps
        n = (total - rsv - nf * fatsz) // spc
        f.seek(base + rsv * bps)
        fat = bytearray(f.read(fatsz * bps))
        ent = memoryview(fat).cast("I")
        first = 2
        while ent[first] & 0x0FFFFFFF:
            first += 1
        if any(ent[first:n + 2]):
            raise C.Fail("the free space of the fresh card is not in one piece")
        end = n + 2 - free // cl
        per = (3900 << 20) // cl
        files = []
        c = first
        while c < end:
            m = min(per, end - c)
            for i in range(c, c + m - 1):
                ent[i] = i + 1
            ent[c + m - 1] = 0x0FFFFFFF
            files.append((c, m * cl))
            c += m
        for k in range(nf):
            f.seek(base + (rsv + k * fatsz) * bps)
            f.write(fat)
        f.seek(data + (root - 2) * cl)
        d = bytearray(f.read(cl))
        at = next(i for i in range(0, cl, 32) if d[i] == 0)
        for k, (c, size) in enumerate(files):
            e = struct.pack("<11sBBBHHHHHHHI", b"FILL%-4dBIN" % k, 0x20, 0, 0, 0, 0x5000, 0x5000,
                            c >> 16, 0, 0x5000, c & 0xFFFF, size)
            d[at + 32 * k:at + 32 * k + 32] = e
        f.seek(data + (root - 2) * cl)
        f.write(d)
        f.seek(base + fsinfo * bps + 488)
        f.write(struct.pack("<II", n + 2 - end, 0xFFFFFFFF))
    return n, n + 2 - end, cl


def srm(name):
    return "".join(ch if ch.isalnum() or ch in "-_" else "_" for ch in name)


def fields(line):
    return dict(w.split("=", 1) for w in line.split() if "=" in w)


def play(sc, img, name, key, env, saves, edges=False):
    """One start of the game; returns (S fields, R fields, marks)."""
    e = dict(env)
    m = sc.machine(img, C.ASD, sub=name, env=e, props={"battery-raw": 195} if edges else None)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    C.launch(sc, m, "snes", key)
    seen = 0
    since = m.mark()
    for _ in range(saves):
        fl = C.wait_or_fail(m, r"frog2000: sram flush (async|held) bytes=(\d+) why=(\w+)( frame=(\d+))? "
                               r"crc=([0-9a-f]{8})", 90, since=since)
        since = fl.line.idx + 1
        seen += 1
        sc.log("%s: %s at %.2f s" % (name, fl.text, fl.guest))
        if edges and seen == 1:
            # the filter (1/64 a sample, 10 a second) falls to 180: below
            # CRITICAL (183), above CUTOFF (172)
            m.qom_set("battery-raw", 100)
            m.gsleep(1.1)
            m.qom_set("battery-raw", 178)
        if edges and seen == 2:
            sc.check(fl.group(3) in ("low", "critical"), "%s: the battery's save follows the one under way "
                     "(why=%s)" % (name, fl.group(3)))
    m.gsleep(3.0)
    C.pause(sc, m)
    m.gsleep(1.0)
    C.pause_select(sc, m, 1)
    C.wait_or_fail(m, C.M_EXIT, C.STEP_TIMEOUT)
    m.gsleep(1.0)
    m.close()
    log = os.path.join(m.outdir, "frog2000-log.txt")
    fq.pull(img, "/system/frog2000-log.txt", log)
    with open(log) as f:
        lines = f.read().splitlines()
    g = max(i for i, x in enumerate(lines) if x.startswith("G v=1"))
    s = next(fields(x) for x in lines[g:] if x.startswith("S v=1 ev=pause"))
    r = next((fields(x) for x in lines[g:] if x.startswith("R v=1 ev=pause")), {})
    crcs = [x.group(1) for x in m.find_all(r"frog2000: sram flush \w+ bytes=.* crc=([0-9a-f]{8})", since=0)]
    return s, r, crcs[-1]


def body(sc):
    C.need_real_launcher()
    C.need_players(["snes9x2005"])
    o = C.overlay("s26-player")
    C.put(o, "system/cores/frog2000-snes9x2005", src=C.player("snes9x2005"), mode=0o755)
    roms = {}
    for c in ("new", "import", "valid", "grow", "stall", "stallnew", "again", "edges"):
        roms[c] = sramrom.rom(128 if c in ("again", "edges") else 512)[:-1] + bytes([len(c)])
        C.put(o, "rom/snes/save-%s.smc" % c, data=roms[c])
    pay = bytes(range(256)) * 128
    C.put(o, "saves/save-import.srm", data=pay)
    # The card has no title databases: without them the launcher writes no
    # identity cache.  With them its first write looks for free space on this
    # card (about 2 s in which a tap in the launcher is lost), and the game's
    # save, which is what this scenario measures, no longer has to.
    base = C.overlay("s26-base")
    shutil.copytree(C.sd_tree(), base, dirs_exist_ok=True,
                    ignore=lambda d, names: ["titles"] if os.path.basename(d) == "system" else [])
    img = C.image("s26-autosave", [base, C.debug_overlay(), o], size=SIZE)
    n, free, cl = fill_card(img, FREE)
    sc.log("card: %d clusters of %d KiB, %d free" % (n, cl // 1024, free))
    fails = []

    def check(cond, msg):
        sc.log(("ok: " if cond else "FAILED: ") + msg)
        if not cond:
            fails.append(msg)

    for c in CASES:
        key = "save-" + c
        guest = "/save/snes/%s.sav" % key
        rs, rc = abcheck.rom_identity(roms[c])
        ident = dict(kind=abcheck.KINDS["sram"], system=abcheck.SYSTEMS["snes"],
                     core="snes9x2005", rom_size=rs, rom_crc=rc)
        if c in ("valid", "grow", "stall"):
            p = pay[:4096] if c == "grow" else pay
            cap = 8192 if c == "grow" else 256 << 10
            blob = abcheck.build_container(cap, a=(1, p), ident=ident)
            path = os.path.join(sc.dir, c + ".sav")
            with open(path, "wb") as f:
                f.write(blob)
            fq.mtools(["mmd", "-D", "s", "-i", fq.mspec(img), "::/save/snes"], check=False)
            fq.mtools(["mcopy", "-o", "-i", fq.mspec(img), path, "::" + guest])
        env = {"SF2000_SDIO_SLOW": SLOW}
        if c.startswith("stall"):
            env["SF2000_SDIO_SLOW"] += ",stall=900@24"
        elif c in ("again", "edges"):
            env["SF2000_SDIO_SLOW"] += ",stall=900@24" * 4
        s, r, crc = play(sc, img, c, key, env, 3 if c in ("again", "edges") else 2, c == "edges")
        res = "%s: gap_max=%s ms (%s) gaps50=%s missing=%s ms dry=%s worst=%s sv=%s sv_ms=%s sv_gap=%s" % (
            c, s["gap_max"], s["gap_why"], s["gaps50"], s["gap_ms"], s["dry"], r.get("worst"),
            s.get("sv"), s.get("sv_ms"), s.get("sv_gap"))
        sc.log("RESULT " + res)
        if REPORT:
            continue
        check(int(s["gap_max"]) <= LIMIT_MS and int(s["gap_ms"]) == 0, res)
        n, made, held, failed = [int(x) for x in s.get("sv", "0/0/9/9").split("/")]
        check(n >= 2 and made == (0 if c in ("valid", "stall") else 1) and held == failed == 0,
              "%s: every save written by the child (sv=%s)" % (c, s.get("sv")))
        path = os.path.join(sc.dir, c + "-after.sav")
        fq.pull(img, guest, path)
        a = abcheck.check_file(path, ident)
        check(a["status"] == "OK" and "%08x" % abcheck.crc32(a["payload"]) == crc,
              "%s: the card has the last save (%s, crc=%s)" % (c, a["status"], crc))
    if fails:
        raise C.Fail("; ".join(fails))
    return "%d starts" % len(CASES)


if __name__ == "__main__":
    C.Scenario("s26-autosave", "automatic battery saves on a slow, nearly full card").run(body)
