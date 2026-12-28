#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 6 (docs/design.md §9.4): durability across power cuts.

The SF2000 is switched off by its power switch: no warning, no shutdown.
Every phase ends with QMP quit at an awkward moment (no settle time: the
guest writes nothing more; what the SD model has accepted stays), then the
card image is checked offline: the container with test/abcheck.py
against the expected identity, the file system with fsck.vfat -n (only the
dirty bit and the free count may be off).

  A. Save State, cut as soon as "frog2000: state save ok bytes=<n> seq=<s>"
     appears: /save/nes/thwaite.sta must load with seq <s> and <n> bytes.
  B. In-game SRAM change (the gba-tests sram.gba ROM writes its battery RAM
     at boot): cut 1.6 s of guest time after the player reports
     "frog2000: sram dirty" (the change is seen), without waiting for the
     flush.  The autosave flushes a quiet SRAM 1.0-1.25 s after the game's
     last write (player/saves.h), so /save/gba/sram.sav must exist, load
     with seq 1, and hold the bytes the flush reported (payload CRC).  The
     old policy (2 s of quiet) fails this.
  C. Cut during an asynchronous in-place SRAM write: relaunch sram.gba (it
     rewrites its RAM, so the player writes the other half of the existing
     container) and cut the moment "frog2000: sram flush async" appears;
     twice.  The container must still load, with the old or the new seq.
  D. Cut during a Save State write: A on Save State, then the cut 30 ms or
     80 ms of guest time later.  thwaite.sta must still load, with the old
     or the new seq.
Needs the real launcher, frog2000-quicknes and frog2000-gpsp_multicore, and
the gba-tests ROM ($FROG2000_GBA_TESTS/save/sram.gba).
Artefacts: $OUT/test/s06-durability/<phase>/ (QEMU log and timeline, the
pulled container, abcheck.txt, fsck.txt).
"""
import os
import re
import sys

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

sys.path.insert(0, os.path.dirname(C.HERE_TEST))
import abcheck  # noqa: E402

GBAT = os.environ.get("FROG2000_GBA_TESTS",
                      FROG2000 + "/build/ext/gba-tests")
GBA_ROM = os.path.join(GBAT, "save/sram.gba")
M_DIRTY = r"frog2000: sram dirty frame=(\d+)"
M_FLUSH = r"frog2000: sram flush async bytes=(\d+) why=(\w+) frame=(\d+) crc=([0-9a-f]{8})"
WINDOW_S = 1.6   # quiet 1.0 s + hash granularity 0.25 s + the write, with margin

# A power cut leaves the volume dirty and FSInfo's free count stale:
# expected.  Linux keeps its dirty flag in byte 65 (0x41, BS_Reserved1
# bit 0) of the primary boot sector only, so "65:01/00" against the
# backup sector is that same flag; any other boot-sector difference, lost
# chains or bad entries is a failure.
BENIGN = re.compile(r"^(fsck\.fat|Checking|Performing|Dirty bit|Free cluster summary|"
                    r" ?Automatically removing dirty bit|Leaving filesystem unchanged|"
                    r"\S+: \d+ files, \d+/\d+ clusters|There are differences between boot sector and its backup\.|"
                    r"This is mostly harmless\. Differences: \(offset:original/backup\)|"
                    r"\s+65:01/00|\s+Not automatically fixing this\.|"
                    r"\s*(Auto-correcting|Update|Correct|wrong)|\s*$)", re.I)


def fsck_ok(sc, img, d, tag):
    rc, out = fq.fsck(img, d)
    with open(os.path.join(d, "fsck.txt"), "w") as f:
        f.write(out)
    bad = [ln for ln in out.splitlines() if not BENIGN.match(ln)]
    sc.log("%s: fsck.vfat -n rc=%d%s" % (tag, rc, "" if not bad else "; unexpected: %s" % bad))
    sc.check(not bad, "%s: fsck.vfat -n finds nothing but the dirty bit / free count" % tag)


def check_container(sc, img, d, guest, expect, tag):
    path = os.path.join(d, os.path.basename(guest))
    if os.path.exists(path):
        os.unlink(path)
    if fq.exists(img, guest):
        fq.pull(img, guest, path)
    r = abcheck.check_file(path, expect)
    with open(os.path.join(d, "abcheck.txt"), "w") as f:
        f.write(abcheck.describe(r) + "\n")
    sc.log("%s: %s" % (tag, abcheck.describe(r).replace("\n", " |")))
    return r


def halves_note(r):
    out = []
    for label, x in zip("AB", r["halves"]):
        if x.get("valid"):
            out.append("%s seq %d%s" % (label, x["seq"], "" if x.get("payload_crc_ok", True)
                                        else " payload BAD"))
        else:
            out.append("%s invalid (%s)" % (label, x.get("why", "")))
    return ", ".join(out)


def boot(sc, img, sub):
    m = sc.machine(img, C.ASD, sub=sub)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    return m


def nes_expect():
    rom = os.path.join(C.TEST_ROMS, C.ROM_FOR["nes"])
    rs, rc = abcheck.rom_identity_file(rom)
    return {"kind": abcheck.KINDS["state"], "system": abcheck.SYSTEMS["nes"], "core": "quicknes",
            "rom_size": rs, "rom_crc": rc}


def gba_expect():
    return {"kind": abcheck.KINDS["sram"], "system": abcheck.SYSTEMS["gba"],
            "core": "gpsp_multicore"}


def phase_a(sc, img):
    """Save State, then the cut right after the marker."""
    m = boot(sc, img, "a-state")
    C.launch(sc, m, "nes", "thwaite")
    C.first_frame(sc, m, "nes")
    m.gsleep(3.0)
    C.pause(sc, m)
    mark = C.pause_select(sc, m, 0)
    sv = C.wait_or_fail(m, C.M_SAVE, C.STEP_TIMEOUT, since=mark)
    m.quit_nosync()                 # right after the marker
    sc.check(sv.group(1).startswith("ok"), "A: save reported ok (%s)" % sv.text)
    nbytes, seq = int(sv.group(2)), int(sv.group(3))
    r = check_container(sc, img, m.outdir, "/save/nes/thwaite.sta", nes_expect(), "A")
    sc.check(r["status"] == "OK", "A: the state container validates offline")
    sc.check(r["seq"] == seq and len(r["payload"]) == nbytes,
             "A: it holds the save just reported (seq %d, %d bytes)" % (seq, nbytes))
    fsck_ok(sc, img, m.outdir, "A")
    return seq


def phase_b(sc, img):
    """In-game SRAM change; the cut WINDOW_S after it was seen."""
    m = boot(sc, img, "b-sram-window")
    C.launch(sc, m, "gba", "sram")
    dirty = C.wait_or_fail(m, M_DIRTY, C.STEP_TIMEOUT * 5)
    waited = m.gsleep(WINDOW_S)
    fl = m.find(M_FLUSH, since=dirty.line.idx)
    m.quit_nosync()
    sc.log("B: %s; cut %.3f s of guest time later; flush seen before the cut: %s" % (
        dirty.text, waited, fl.text if fl else "no"))
    if fl and fl.guest is not None and dirty.guest is not None:
        sc.log("B: the flush started %.3f s (kernel clock) after the change was seen"
               % (fl.guest - dirty.guest))
    r = check_container(sc, img, m.outdir, "/save/gba/sram.sav", gba_expect(), "B")
    sc.check(r["status"] == "OK" and r["seq"] == 1,
             "B: the battery save made %.1f s before the cut is on the card (seq 1)" % WINDOW_S)
    if fl:
        got = "%08x" % abcheck.crc32(r["payload"])
        sc.check(got == fl.group(4) and len(r["payload"]) == int(fl.group(1)),
                 "B: it holds the bytes the flush reported (crc %s, %s bytes)"
                 % (fl.group(4), fl.group(1)))
    sc.check(any(b not in (0, 0xff) for b in r["payload"]), "B: the payload is the game's data")
    fsck_ok(sc, img, m.outdir, "B")


def phase_c(sc, img, n):
    """Cut the moment an in-place async SRAM write starts."""
    m = boot(sc, img, "c%d-sram-inplace" % n)
    C.launch(sc, m, "gba", "sram")
    ld = C.wait_or_fail(m, r"frog2000: sram load ok bytes=\d+ seq=(\d+)", C.STEP_TIMEOUT * 5)
    prev = int(ld.group(1))
    fl = C.wait_or_fail(m, M_FLUSH, C.STEP_TIMEOUT * 5, since=ld.line.idx)
    m.quit_nosync()
    sc.log("C%d: loaded seq %d; cut at: %s" % (n, prev, fl.text))
    r = check_container(sc, img, m.outdir, "/save/gba/sram.sav", gba_expect(), "C%d" % n)
    sc.check(r["status"] == "OK" and r["seq"] in (prev, prev + 1),
             "C%d: the container still loads after a cut during its in-place write (seq %s: %s; "
             "halves: %s)" % (n, r["seq"], "the new write completed" if r["seq"] == prev + 1
                              else "the old half kept", halves_note(r)))
    fsck_ok(sc, img, m.outdir, "C%d" % n)


def phase_d(sc, img, n, delay, prev):
    """A on Save State, then the cut `delay` s of guest time later."""
    m = boot(sc, img, "d%d-state-cut" % n)
    C.launch(sc, m, "nes", "thwaite")
    C.first_frame(sc, m, "nes-d%d" % n)
    m.gsleep(1.0)
    C.pause(sc, m)
    mark = m.mark()
    m.hold(["a"])                   # the cursor is on Save State
    m.gsleep(delay)
    m.quit_nosync()
    sv = m.find(C.M_SAVE, since=mark)
    sc.log("D%d: cut %.0f ms after A; save marker before the cut: %s" % (
        n, delay * 1000, sv.text if sv else "none"))
    r = check_container(sc, img, m.outdir, "/save/nes/thwaite.sta", nes_expect(), "D%d" % n)
    sc.check(r["status"] == "OK" and r["seq"] in (prev, prev + 1),
             "D%d: thwaite.sta still loads after a cut %.0f ms into Save State (seq %s: %s; "
             "halves: %s)" % (n, delay * 1000, r["seq"], "the new state completed"
                              if r["seq"] == prev + 1 else "the old state kept", halves_note(r)))
    fsck_ok(sc, img, m.outdir, "D%d" % n)
    return r["seq"]


def body(sc):
    C.need_real_launcher()
    C.need_players(["quicknes", "gpsp_multicore"])
    if not os.path.isfile(GBA_ROM):
        raise C.Skip("gba-tests ROM missing: %s" % GBA_ROM)
    o = C.overlay("s06-players")
    C.put(o, "system/cores/frog2000-quicknes", src=C.player("quicknes"), mode=0o755)
    C.put(o, "system/cores/frog2000-gpsp_multicore", src=C.player("gpsp_multicore"), mode=0o755)
    roms = C.rom_overlay(["nes"])
    C.put(roms, "rom/gba/sram.gba", src=GBA_ROM)
    img = C.image("s06-durability", [C.sd_tree(), C.debug_overlay(), roms, o])
    seq = phase_a(sc, img)
    phase_b(sc, img)
    for n in (1, 2):
        phase_c(sc, img, n)
    for n, delay in ((1, 0.03), (2, 0.08)):
        seq = phase_d(sc, img, n, delay, seq)
    left = [x for d in ("/save/nes", "/save/gba") for x in (fq.ls(img, d) or [])
            if x.endswith(".new")]
    sc.log("stray .new files after all cuts: %s" % (left or "none"))
    return ("state save, SRAM window %.1f s, 2 cuts in an in-place SRAM write, 2 cuts in a "
            "state save: every container loads, fsck clean" % WINDOW_S)


if __name__ == "__main__":
    C.Scenario("s06-durability", "power cuts: state save, SRAM window, cuts mid-write").run(body)
