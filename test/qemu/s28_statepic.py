#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 28 (docs/design.md §6.5 "Preview"): the power switch at any moment while a
save state and its picture are written.

As in s27 QEMU logs every sector the card model writes; the card is rebuilt
from the log and checked after every sector of the file system's own and at
the start, the middle and the end of every run of file data.

  save   the game saves its state twice: both files are created, then both are
         written in place;
  load   the same card without the picture: the state is loaded and its
         picture made from the game;
  damaged  the newest state's payload is damaged and the menu has found out,
         then the game saves its state twice: the second save must not touch
         the first;
  slots  the same card, whose states and pictures are slot 1's: the game saves
         to slot 3 twice; no byte of slot 1's files may change;
At every cut:
  fsck   nothing but what s27 allows;
  state  what Load State would load is the state before or the new one, never
         less than before, and never less for the picture's sake;
  shown  the picture the menu would show is the one of that very state or none;
         one that has been there for a state stays until the next state is on
         the card.
(A file that is made for the first time is there under its own name last; until
then a cut may leave the card without it, as in s27.)
Then cards cut inside the creation of the picture, inside its writing in place
and before its rename are started again: the state loads, the next Save State
and its picture work, the kernel finds no fault and fsck nothing.  The card of
"slots" is started again whole: the menu opens on slot 3, whose state loads.

Artefacts: $OUT/test/s28-statepic/<case>/ (cuts.txt).
"""
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402
import s12_powercut as P  # noqa: E402
import s27_savecut as S27  # noqa: E402

sys.path.insert(0, os.path.dirname(C.HERE_TEST))
import abcheck  # noqa: E402

GAME = "thwaite"
BASE = "/save/nes/" + GAME
M_PIC = r"frog2000: state picture write (ok|fail) err=(-?\d+) ms=(\d+)"
M_SLT = r"frog2000: state slot write ok"
MIN_CHECKS = {"save": 40, "load": 12, "damaged": 30, "slots": 45}
STA, PIC = {1: ".sta", 3: ".st3"}, {1: ".pic", 3: ".pi3"}


def halves(img, d, path, ident):
    """(the valid halves of a container on the card, newest first; 1 when it is
    a whole "<path>.new": the path has none, as frog_ab_read)."""
    for ext in ("", ".new"):
        p = os.path.join(d, "cut" + ext)
        if os.path.exists(p):
            os.unlink(p)
        try:
            fq.pull(img, path + ext, p)
        except Exception:
            continue
        if not os.path.exists(p):
            continue
        with open(p, "rb") as f:
            data = f.read()
        if ext and len(data) % 8192:
            continue
        good = []
        for h in abcheck.scan(data)[:2]:
            if h["valid"] and abcheck.id_matches(h, ident):
                p0 = h["off"] + abcheck.HEADER
                h["payload"] = data[p0:p0 + h["len"]]
                if abcheck.crc32(h["payload"]) == h["crc"]:
                    good.append(h)
        if good:
            return sorted(good, key=lambda h: -h["seq"]), bool(ext)
    return [], False


def shown(img, d, idents, slot=1):
    """(state's sequence number or None, it is under its own name, CRC of the
    picture shown or None, it is under its own name)."""
    st, new = halves(img, d, BASE + STA[slot], idents[0])
    if not st:
        return None, False, None, False
    s = st[0]
    pics, pnew = halves(img, d, BASE + PIC[slot], idents[1])
    for h in pics:
        p = h["payload"]
        if p[:4] == b"FPIC" and struct.unpack_from("<QII", p, 8) == (s["seq"], s["crc"], s["len"]):
            return s["seq"], not new, abcheck.crc32(p[32:]), not pnew
    return s["seq"], not new, None, False


def start(sc, spec, sub):
    m = sc.machine(spec, C.ASD, sub=sub)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    C.launch(sc, m, "nes", GAME)
    C.first_frame(sc, m, "nes-" + sub)
    m.gsleep(2.0)
    return m


def save_state(sc, m, name, slot=1):
    mark = m.mark()
    C.pause(sc, m)
    C.pause_slot(sc, m, slot, mark)
    mark = m.mark()
    sv = C.save_state(sc, m, back=False)
    pic = C.wait_or_fail(m, M_PIC, C.STEP_TIMEOUT, since=mark)
    if name == "first save" and slot != 1:
        C.wait_or_fail(m, M_SLT, C.STEP_TIMEOUT, since=mark)
    C.resume(sc, m)
    sc.check(sv.group(1).startswith("ok") and pic.group(1) == "ok" and pic.line.idx > sv.line.idx,
             "%s: %s, then its picture in %s ms" % (name, sv.text, pic.group(3)))
    m.gsleep(1.5)
    return int(sv.group(3))


def load_state(sc, m, name):
    C.pause(sc, m)
    m.gsleep(1.0)
    mark = C.pause_select(sc, m, 1)
    C.wait_or_fail(m, C.M_LOAD, C.STEP_TIMEOUT, since=mark)
    pic = C.wait_or_fail(m, M_PIC, C.STEP_TIMEOUT, since=mark)
    sc.check(pic.group(1) == "ok", "%s: a state loaded, its picture made and written (%s ms)" % (name, pic.group(3)))
    m.gsleep(1.5)


def logged(img, log):
    with open(log, "wb"):
        pass
    return ("json:" + json.dumps({"driver": "raw", "file": {
        "driver": "blklogwrites", "file": {"driver": "file", "filename": img},
        "log": {"driver": "file", "filename": log}}})).replace(",", ",,")


def damage(img, d, ident):
    """One byte of the newest state's payload."""
    st, _ = halves(img, d, BASE + ".sta", ident)
    p = os.path.join(d, "cut")
    with open(p, "r+b") as f:
        f.seek(st[0]["off"] + abcheck.HEADER + st[0]["len"] // 2)
        x = f.read(1)[0]
        f.seek(-1, 1)
        f.write(bytes([x ^ 0x55]))
    fq.mtools(["mcopy", "-o", "-i", fq.mspec(img), p, "::" + BASE + ".sta"])
    return st[0]["seq"]


def files(img, d, slot):
    """The bytes of a slot's files."""
    out = []
    for ext in (STA[slot], PIC[slot]):
        fq.pull(img, BASE + ext, os.path.join(d, "whole"))
        with open(os.path.join(d, "whole"), "rb") as f:
            out.append(f.read())
    return out


def replay(sc, name, work, log, d, idents, last, keep, slot=1):
    """Rebuild the card on `work` write by write; keep: {what: path} cards to
    set aside for the next start.  last: the states saved, in their order, to
    that slot; slot 1's files must stay as they are while another is saved to."""
    ents = S27.log_entries(log)
    os.unlink(log)
    part = fq.image_offset(work) // 512
    with open(work, "rb") as f:
        f.seek(part * 512)
        b = f.read(512)
    data0 = part + struct.unpack_from("<H", b, 14)[0] + b[16] * struct.unpack_from("<I", b, 36)[0]
    seq, sure, pic, psure = shown(work, d, idents, slot)
    first = files(work, d, 1) if slot != 1 else None
    states = last or [seq]
    follows = dict(zip([seq] + last, last))
    # the pictures seen; the state and the picture that must stay from here on
    pics, stay = {seq: pic}, pic if psure else None
    rows, checks, k, final = [], 0, 0, None
    with open(work, "r+b") as f:
        while k < len(ents):
            j = k + 1
            while j < len(ents) and ents[j][0] == ents[j - 1][0] + 1:
                j += 1
            fs = j - k <= 8 or ents[k][0] < data0
            at = set(range(k, j)) if fs else {k, (k + j) // 2, j - 1}
            for i in range(k, j):
                f.seek(ents[i][0] * 512)
                f.write(ents[i][1])
                if i not in at:
                    continue
                f.flush()
                checks += 1
                bad, _ = S27.findings(fq.fsck(work, d)[1], work)
                q, own, pic, pown = shown(work, d, idents, slot)
                names = fq.ls(work, "/save/nes") or []
                new = [x for x in names if x.endswith(PIC[slot] + ".new")]
                rows.append("%5d %-4s lba %-8d state %s%s picture %s%s%s%s" % (
                    i + 1, "fs" if fs else "data", ents[i][0] - part, q, "" if own else " (.new)" if q else "",
                    "%08x" % pic if pic else "none", " (.new)" if pic and not pown else "",
                    ", %s.new" % PIC[slot] if new else "", " FSCK %s" % bad if bad else ""))
                # the state: not lost once it has its name, nor when the
                # picture's file appears
                ok = not bad and (q == seq or q == follows.get(seq, -1) or (q is None and not sure))
                sure = sure or own or any(PIC[slot] in x for x in names)
                if q is not None and q != seq:
                    seq, stay = q, None
                # one picture for a state, and it stays while the state does
                ok = ok and (pic is None or pics.get(q) in (None, pic)) and (stay is None or pic == stay)
                pics[q] = pics.get(q) or pic
                stay = pic if pown else stay
                if first and files(work, d, 1) != first:
                    ok = False
                    rows[-1] += " SLOT 1 CHANGED"
                if not ok:
                    with open(os.path.join(d, "cuts.txt"), "w") as g:
                        g.write("\n".join(rows) + "\n")
                    sc.check(False, "%s: cut after sector %d of %d: %s" % (name, i + 1, len(ents), rows[-1]))
                if new and pic is None and not fs:
                    P.copy_card(work, keep["creating"])
                if new and pic is not None and os.path.exists(keep["creating"]) and "renaming" in keep and \
                        not os.path.exists(keep["renaming"]):
                    P.copy_card(work, keep["renaming"])
                if not new and pic is None and not fs and (q or 0) > 1 and "rewriting" in keep:
                    P.copy_card(work, keep["rewriting"])
                final = (q, pic)
            k = j
    with open(os.path.join(d, "cuts.txt"), "w") as f:
        f.write("\n".join(rows) + "\n")
    sc.check(checks >= MIN_CHECKS[name] and final[0] == states[-1] and final[1],
             "%s: %d cuts checked in %d sectors, the last one shows the picture of state %s" % (
                 name, checks, len(ents), final[0]))
    sc.check(all(pics.get(q) for q in states), "%s: every state got its picture (%d)" % (name, len(states)))
    return checks


def go_on(sc, img, what, d, idents):
    """A card cut while a picture was written, started again."""
    tag = "on-" + what.replace(" ", "")
    m = start(sc, img, tag)
    before = shown(img, d, idents)
    if before[2] is None:
        load_state(sc, m, what)
    n = save_state(sc, m, what)
    err = m.find(r"FAT-fs|Read-only|Kernel panic", since=0)
    P.cut(m)
    bad, _ = S27.findings(fq.fsck(img, d)[1], img)
    q, _, pic, _ = shown(img, d, idents)
    left = [x for x in (fq.ls(img, "/save/nes") or []) if x.endswith(".new")]
    sc.check(not err and not bad and q == n > before[0] and pic and not left,
             "cut while %s, started again: state %s -> %s with its picture, kernel %s, fsck %s, %s" % (
                 what, before[0], q, err.text if err else "quiet", bad or "clean", left or "no .new left"))


def body(sc):
    C.need_real_launcher()
    C.need_players(["quicknes"])
    rs, rc = abcheck.rom_identity_file(os.path.join(C.TEST_ROMS, C.ROM_FOR["nes"]))
    idents = [dict(kind=abcheck.KINDS[k], system=abcheck.SYSTEMS["nes"], core="quicknes",
                   rom_size=rs, rom_crc=rc) for k in ("state", "pic")]
    o = C.overlay("s28-player")
    C.put(o, "system/cores/frog2000-quicknes", src=C.player("quicknes"), mode=0o755)
    img = C.image("s28-statepic", [C.sd_tree(), C.debug_overlay(), C.rom_overlay(["nes"]), o])
    total = 0
    keep = {x: os.path.join(sc.dir, x.replace(" ", "") + ".img") for x in ("creating", "renaming", "rewriting")}
    for p in keep.values():
        if os.path.exists(p):
            os.unlink(p)
    for name in ("save", "load", "damaged", "slots"):
        d = os.path.join(sc.dir, name)
        os.makedirs(d, exist_ok=True)
        if name == "damaged":
            last = [damage(img, d, idents[0])]
        if name == "load":
            fq.mtools(["mdel", "-i", fq.mspec(img), "::" + BASE + ".pic"])
        work = P.copy_card(img, os.path.join(d, "work.img"))
        log = os.path.join(d, "writes.log")
        m = start(sc, logged(img, log), name)
        if name == "save":
            last = [save_state(sc, m, "first save"), save_state(sc, m, "second save")]
        elif name == "damaged":
            had = last[0]
            C.pause(sc, m)
            C.wait_or_fail(m, r"frog2000: state half damaged seq=%d" % had, C.STEP_TIMEOUT)
            C.resume(sc, m)
            m.gsleep(0.5)
            last = [save_state(sc, m, "first save"), save_state(sc, m, "second save")]
            sc.check(last == [had + 1, had + 2], "damaged: the saves get new numbers (%s after %d)" % (last, had))
        elif name == "slots":
            last = [save_state(sc, m, "first save", 3), save_state(sc, m, "second save", 3)]
            sc.check(last == [1, 2], "slots: slot 3's own numbers (%s)" % last)
        else:
            load_state(sc, m, "load")
            last = []
        P.cut(m)
        total += replay(sc, name, work, log, d, idents, last, keep if name == "save" else
                        {"creating": keep["creating"] if name != "slots" else os.path.join(d, "creating.img")},
                        3 if name == "slots" else 1)
        os.unlink(work)
    if os.path.exists(os.path.join(sc.dir, "slots", "creating.img")):
        os.unlink(os.path.join(sc.dir, "slots", "creating.img"))
    m = start(sc, img, "on-slots")
    mark = m.mark()
    C.pause(sc, m)
    sl = C.wait_or_fail(m, C.M_SLOT, C.STEP_TIMEOUT, since=mark)
    m.gsleep(1.0)
    m.screendump("slot3.png", freeze=True)
    mark = C.pause_select(sc, m, 1)
    ld = C.wait_or_fail(m, r"frog2000: state load (ok|fail).*", C.STEP_TIMEOUT, since=mark)
    sc.check(sl.group(1) == "3" and ld.text.endswith("seq=2"), "started again: the menu opens on slot %s: %s" % (
        sl.group(1), ld.text))
    P.cut(m)
    for what, p in keep.items():
        sc.check(os.path.exists(p), "a card cut while %s the picture" % what)
        go_on(sc, p, what, sc.dir, idents)
        os.unlink(p)
    os.unlink(img)
    return "%d cuts while states and their pictures are written" % total


if __name__ == "__main__":
    C.Scenario("s28-statepic", "power cuts while a state's picture is written").run(body)
