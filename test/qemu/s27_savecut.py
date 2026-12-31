#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 27 (docs/design.md §6.6): the power switch at any moment of an automatic
save that makes a file: the first save of a game, and a save that replaces a
container that is too small.  Both are written by frog_ab's child while the
game runs, through the Frog2000 kernel's FAT.

QEMU logs every sector the card model writes, in order, with its data
(blklogwrites).  The game (sramrom.py) saves once; then the card as it was
before is rebuilt sector by sector from the log.  After every sector of the
file system's own (boot sector, FSInfo, FATs, directories: all of them) and at
the start, the middle and the end of every run of file data, the card is what
a power cut at that moment leaves, and is checked:

  fsck   fsck.vfat finds nothing but what s12_powercut.py allows (dirty flag,
         free count, FAT mirror lag, clusters without a file, half a new
         name) and, on the log alone, one cluster more than its size needs
         (frog_log_write() in frog_log.c: a line of the log is not made anew
         elsewhere, so a cut while the file grows leaves this);
  save   what frog_ab_read would load (abcheck.py: the container, else a whole
         "<name>.new") is, for a first save, nothing or the new save, and for
         a replacement the old save or the new one, never less; at the end it
         is the new one, with the CRC the player reported;
  log    the first card with such a log is started again and played on: the
         log grows, the kernel finds no fault, and fsck finds nothing.

Artefacts: $OUT/test/s27-savecut/<case>/ (cuts.txt).
"""
import json
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402
import s12_powercut as P  # noqa: E402
import sramrom  # noqa: E402

sys.path.insert(0, os.path.dirname(C.HERE_TEST))
import abcheck  # noqa: E402

GAME = "save-cut"
SAV = "/save/snes/%s.sav" % GAME
MIN_CHECKS = 25   # the FATs, the directory and the renames alone are more


def log_entries(path):
    """[(sector, data)] of a dm-log-writes file (QEMU blklogwrites)."""
    out = []
    with open(path, "rb") as f:
        magic, ver, n, ss = struct.unpack("<QQQI", f.read(28))
        if magic != 0x6A736677736872 or ver != 1:
            raise C.Fail("%s: not a write log (%x, %d)" % (path, magic, ver))
        at = ss
        for _ in range(n):
            f.seek(at)
            sec, cnt, flags, _len = struct.unpack("<QQQQ", f.read(32))
            at += ss
            if flags & (4 | 8) or not cnt:     # discard, mark; flush only
                continue
            f.seek(at)
            data = f.read(cnt * ss)
            at += len(data)
            for i in range(cnt):
                out.append((sec * (ss // 512) + i, data[i * ss:(i + 1) * ss]))
    if ss != 512:
        raise C.Fail("the log's sectors are %d bytes" % ss)
    return out


def load(img, d, ident):
    """What frog_ab_read finds on the card: (payload or None, from .new)."""
    for ext in ("", ".new"):
        p = os.path.join(d, "cut.sav" + ext)
        if os.path.exists(p):
            os.unlink(p)
        try:
            fq.pull(img, SAV + ext, p)
        except Exception:
            continue
        if not os.path.exists(p):
            continue
        r = abcheck.check_file(p, ident)
        if r["status"] == "OK":
            size = os.path.getsize(p)
            if ext and size % 8192:
                continue    # not whole: frog_ab does not take it
            return r["payload"], bool(ext)
        if r["status"] == "ESTALE":
            raise C.Fail("the save belongs to another game")
    return None, False


LOG_LONG = re.compile(r"/system/frog2000-log\.txt\n  File size is (\d+) bytes, cluster chain length is > (\d+) bytes\.\n"
                      r"  Truncating file to \1 bytes\.\n", re.I)


def findings(out, img):
    """(what no cut may leave, whether the log has clusters left over)"""
    rest = LOG_LONG.sub("", out + "\n")
    bad = [ln for ln in rest.splitlines() if not P.ALLOWED.match(ln) and not P.LEAK.match(ln)]
    return P.without_split(bad, img)[0], rest != out + "\n"


def play_on(sc, name, img, d):
    """A card whose log has a cluster left over, started again."""
    fq.pull(img, "/system/frog2000-log.txt", os.path.join(d, "log-cut.txt"))
    m = sc.machine(img, C.ASD, sub=name + "-on")
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    C.launch(sc, m, "snes", GAME)
    m.gsleep(4.0)
    err = m.find(r"FAT-fs|Read-only|Kernel panic", since=0)
    P.cut(m)
    out = fq.fsck(img, d)[1]
    bad, more = findings(out, img)
    fq.pull(img, "/system/frog2000-log.txt", os.path.join(d, "log-on.txt"))
    a, b = (open(os.path.join(d, x), "rb").read() for x in ("log-cut.txt", "log-on.txt"))
    sc.check(not err and not bad and not more and b.startswith(a) and len(b) > len(a) and b"\nG v=1 " in b[len(a) - 1:],
             "%s: a card cut while the log grew goes on: the log from %d to %d bytes, kernel %s, fsck %s"
             % (name, len(a), len(b), err.text if err else "quiet", bad or ("left over" if more else "clean")))


def case(sc, name, rom, old):
    d = os.path.join(sc.dir, name)
    os.makedirs(d, exist_ok=True)
    o = C.overlay("s27-" + name)
    C.put(o, "system/cores/frog2000-snes", src=C.player("snes"), mode=0o755)
    C.put(o, "rom/snes/%s.smc" % GAME, data=rom)
    rs, rc = abcheck.rom_identity(rom)
    # the name in the saves of the Super NES on every card: that of its first core (frog_sys.h save_core)
    ident = dict(kind=abcheck.KINDS["sram"], system=abcheck.SYSTEMS["snes"],
                 core="snes9x2005", rom_size=rs, rom_crc=rc)
    if old:
        C.put(o, SAV[1:], data=abcheck.build_container(8192, a=(1, old), ident=ident))
    img = C.image("s27-" + name, [C.sd_tree(), C.debug_overlay(), o])
    work = P.copy_card(img, os.path.join(d, "work.img"))
    log = os.path.join(d, "writes.log")
    with open(log, "wb"):
        pass
    spec = "json:" + json.dumps({"driver": "raw", "file": {
        "driver": "blklogwrites", "file": {"driver": "file", "filename": img},
        "log": {"driver": "file", "filename": log}}})
    m = sc.machine(spec.replace(",", ",,"), C.ASD, sub=name)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    C.launch(sc, m, "snes", GAME)
    fl = C.wait_or_fail(m, r"frog2000: sram flush (\w+) bytes=(\d+) why=\w+ frame=\d+ crc=([0-9a-f]{8})",
                        90)
    sc.log("%s: %s" % (name, fl.text))
    m.gsleep(4.0)
    P.cut(m)
    sc.check(fl.group(1) == "async", "%s: the save is written by the child, not in the game loop" % name)

    ents = log_entries(log)
    os.unlink(log)
    part = fq.image_offset(work) // 512
    with open(work, "rb") as f:
        f.seek(part * 512)
        b = f.read(512)
    rsv, nf = struct.unpack_from("<H", b, 14)[0], b[16]
    data0 = part + rsv + nf * struct.unpack_from("<I", b, 36)[0]
    sc.log("%s: %d sectors written, %d of them before the file data area"
           % (name, len(ents), sum(s < data0 for s, _ in ents)))
    with open(work, "r+b") as f:
        # in the data area a run of more than 8 sectors is file data (or the
        # zeros of a new directory)
        rows, seen = [], {"none": 0, "old": 0, "new": 0}
        runs, i = [], 0
        while i < len(ents):
            j = i + 1
            while j < len(ents) and ents[j][0] == ents[j - 1][0] + 1:
                j += 1
            runs.append((i, j))
            i = j
        checks = 0
        got_new = long_log = False
        for i, j in runs:
            small = j - i <= 8 or ents[i][0] < data0
            at = set(range(i, j)) if small else {i, (i + j) // 2, j - 1}
            for k in range(i, j):
                f.seek(ents[k][0] * 512)
                f.write(ents[k][1])
                if k not in at:
                    continue
                f.flush()
                checks += 1
                rc2, out = fq.fsck(work, d)
                bad, more = findings(out, work)
                if more and not long_log:
                    long_log = True
                    P.copy_card(work, os.path.join(d, "longlog.img"))
                pay, from_new = load(work, d, ident)
                what = ("none" if pay is None else "old" if pay == old else
                        "new" if "%08x" % abcheck.crc32(pay) == fl.group(3) else "wrong")
                seen[what] = seen.get(what, 0) + 1
                rows.append("%5d %-9s lba %-8d %s%s%s" % (
                    k + 1, "data" if not small else "fs", ents[k][0] - part, what,
                    " (from .new)" if from_new else "", " FSCK %s" % bad if bad else ""))
                ok = what == "new" or (what == "old" if old else what == "none")
                if bad or not ok:
                    sc.check(False, "%s: cut after sector %d of %d: %s" % (name, k + 1, len(ents), rows[-1]))
                got_new = what == "new"
    with open(os.path.join(d, "cuts.txt"), "w") as f:
        f.write("\n".join(rows) + "\n")
    sc.check(checks >= MIN_CHECKS and got_new,
             "%s: %d cuts checked (%s), the last one holds the new save"
             % (name, checks, ", ".join("%s %d" % x for x in sorted(seen.items()))))
    os.unlink(work)
    if name == "new":
        sc.check(long_log, "new: some cuts fell while the log grew")
        play_on(sc, name, os.path.join(d, "longlog.img"), d)
    if long_log:
        os.unlink(os.path.join(d, "longlog.img"))
    return checks


def body(sc):
    C.need_real_launcher()
    C.need_players(["snes"])
    rom = sramrom.rom(32768)
    old = bytes(range(256)) * 16
    n = case(sc, "new", rom, None)
    n += case(sc, "grow", rom, old)
    return "%d cuts in the creation and the replacement of a container" % n


if __name__ == "__main__":
    C.Scenario("s27-savecut", "power cuts while an automatic save makes a file").run(body)
