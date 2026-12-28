#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 12: the power switch at any moment of a boot, and during the
file-system writes the launcher makes on its own.

The SF2000 has no shutdown: the user turns it off with the power switch,
also while it boots.  This scenario cuts the power (QMP quit with the VM
stopped: QEMU's SD model keeps exactly the commands it completed) and checks
the card offline with fsck.vfat -n, accepting only what every cut leaves by
design: the FAT dirty flag (Linux sets bit 0 of boot-sector byte 0x41 when it
mounts read-write and clears it only at a clean unmount, which Frog2000 never
does), so "65:01/00" against the backup boot sector, and a stale FSInfo free
count.  Anything else (lost chains, bad entries, a wrong file size, other
boot-sector bytes) fails.  QEMU logs every SD command (SF2000_TRACE_SDIO=1);
CMD24/CMD25 are the writes.

  A. writes   a fresh card, boot 1 until the launcher's first frame + 3 s:
              exactly one SD write, the partition's boot sector, which differs
              from the card as made only in byte 0x41 (the dirty flag); cut.
              /system/frog2000-debug is then removed from the card (mtools),
              as on a release card: with it, the launcher writes the boot
              log 10 s after its first frame (os_gates.py bootlog tests
              that).  Boot 2 on the same card, then --idle-s (default 40)
              of guest time on the systems screen (past the kernel's 30 s
              dirty expiry and 5 s writeback period; no markers without the
              flag: the screen must show a lit picture): no SD write at
              all, and the card image after the cut is byte-identical to
              the one before.
  B. boot     one fresh card, power cut at increasing guest times from
              power-on (--cuts, default 23 points from 60 ms to 4.4 s:
              before, at and after the dirty-flag write, during the panel
              init, the hand-off, the launcher start, the 2 s splash hold
              and the first frame); fsck after every cut,
              and the card may differ from the card as made only in that
              byte.  Then a full boot: the systems screen and a game list
              must come up with no frog2000-init error.
  C. midwrite the launcher's own writes: with title databases on the card,
              opening a system list identifies its ROMs and writes the
              identity cache (/system/cache/<sys>.ids: create, write, fsync,
              rename; frog_ab).  For k = 1, 2, ... a copy of the booted card
              gets only its first k block writes (QEMU blkdebug fails every
              later write before it reaches the image: the state a power cut
              after write k leaves, whatever the guest does next), is
              fsck'd and booted again without fault injection: the list must
              open with no error and the cache folder be there.  The loop
              ends at the first k whose card
              equals the uncut run's (all writes done).

  s12_powercut.py [--phase writes|boot|midwrite|all] [--idle-s 40]
Needs the image under test with its own launcher; the midwrite phase needs
title databases ($FROG2000_TITLES, default $OUT/artpack/titles) and SKIPs
without them.
Artefacts: $OUT/test/s12-powercut/<phase>/ (QEMU logs, fsck-*.txt,
writes-*.txt, cuts.txt).
"""
import argparse
import os
import re
import shutil
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

TRACE = {"SF2000_TRACE_SDIO": "1"}
WRITE = r"^sf2000: sdio-cmd cmd=(24|25) arg=0x([0-9a-f]+)"
FIRST_FRAME = r"frog2000: launcher first-frame t_ms=(\d+)"
TITLES = os.environ.get("FROG2000_TITLES", os.path.join(C.OUT, "artpack/titles"))
# Guest ms from power-on.  In the board model the kernel starts about
# 110 ms after power-on and mounts the card (the dirty-flag write) at about
# 265 ms: 240-290 ms brackets that write in 5 ms steps.
CUTS_MS = [60, 150, 240, 245, 250, 255, 260, 265, 270, 275, 280, 290, 400, 900, 1500, 2100,
           2200, 2260, 2300, 2600, 3500, 4180, 4400]
# Boot 2 of the writes phase has no markers: the first frame comes about
# 4.2 s after power-on (the 2 s splash hold); the idle time starts then.
BOOT2_FRAME_S = 5.0

# The only fsck.vfat -n findings a power cut may leave (see the docstring).
ALLOWED = re.compile(r"^(fsck\.fat \S+ \(.*\)|"
                     r"Checking we can access the last sector of the filesystem|"
                     r"There are differences between boot sector and its backup\.|"
                     r"This is mostly harmless\. Differences: \(offset:original/backup\)|"
                     r"  65:01/00|"
                     r"  Not automatically fixing this\.|"
                     r"Dirty bit is set\. Fs was not properly unmounted and some data may be corrupt\.|"
                     r" Automatically removing dirty bit\.|"
                     r"Free cluster summary wrong \(\d+ vs\. really \d+\)|"
                     r"  Auto-correcting\.|"
                     r"Leaving filesystem unchanged\.|"
                     r"\S+: \d+ files, \d+/\d+ clusters|"
                     r")$")


# A cut inside a file system update can also leave, by FAT's design (no
# journal): the two FAT copies differing (Linux writes FAT 1, then its
# mirror; it reads only FAT 1, and the next write of that FAT sector
# rewrites both) and clusters marked used that no file owns (allocated
# before the directory entry was written): space that a PC's check gives
# back.  Neither loses or changes the content of any file.  Reported, not
# failed.
LEAK = re.compile(r"^(FATs differ but appear to be intact\.|  Using first FAT\.|"
                  r"Reclaimed \d+ unused clusters? \(\d+ bytes\)\.)$")


# The third such state: a name of a new file or folder takes two directory
# slots or more, one long part for every 13 letters and the short entry, and
# Linux writes them in this order.  When they lie in two sectors a cut can fall
# between the two writes.  What stays are slots that every system skips (the
# next new name takes the slots behind them).  Only that: long parts that end
# anywhere but in the last slot of a sector are a fault.
ORPHAN = re.compile(r'^Orphaned long file name part "([^"]+)"$')


def split_name(img, name):
    """Every row of NAME's long parts in the image without a short entry right
    behind it ends in the last slot of its sector, and there is one."""
    c = name.encode("utf-16le")
    if len(c) % 26:
        c += b"\0\0"
    c = c.ljust((len(c) + 25) // 26 * 26, b"\xff")
    n = len(c) // 26
    pat = b""
    for k in range(n, 0, -1):       # the last part comes first
        p = c[26 * (k - 1):26 * k]
        pat += (re.escape(bytes([k | (0x40 if k == n else 0)]) + p[:10]) + b"\x0f\0."
                + re.escape(p[10:22]) + b"\0\0" + re.escape(p[22:]))
    with open(img, "rb") as f:
        raw = f.read()
    at = [m.end() for m in re.finditer(pat, raw, re.S)]
    alone = [i for i in at if i % 512 and (raw[i] in (0, 0xe5) or raw[i + 11] == 0x0f)]
    return not alone and any(i % 512 == 0 for i in at)


def without_split(bad, img):
    """(fsck's findings without a name the cut fell into, the names)"""
    half = [m.group(1) for m in map(ORPHAN.match, bad) if m]
    if not half or not all(split_name(img, n) for n in half):
        return bad, []
    return [ln for ln in bad if not ORPHAN.match(ln) and ln != "  Auto-deleting."], half


def fsck_clean(sc, img, d, tag, leaks_ok=False):
    rc, out = fq.fsck(img, d)
    with open(os.path.join(d, "fsck-%s.txt" % tag), "w") as f:
        f.write(out)
    leak = [ln for ln in out.splitlines() if LEAK.match(ln)]
    bad = [ln for ln in out.splitlines() if not ALLOWED.match(ln) and not LEAK.match(ln)]
    if leaks_ok:
        bad, half = without_split(bad, img)
        if half:
            sc.log("%s: %s: the cut fell between the two sectors of a new name" % (tag, half))
    if not leaks_ok:
        bad += leak
    sc.check(not bad, "%s: fsck.vfat -n finds nothing but the dirty flag / free count%s (rc=%d)%s"
             % (tag, " / FAT mirror lag / leaked clusters / half a new name" if leaks_ok else "", rc,
                "" if not bad else ": %s" % bad))
    return out


def card(sc, name, titles=False):
    trees = [C.sd_tree(), C.debug_overlay(), C.rom_overlay()]
    if titles:
        if not os.path.isdir(TITLES) or not os.listdir(TITLES):
            raise C.Skip("precondition: no title databases at %s (tools/artpack)" % TITLES)
        t = C.overlay("titles")
        for f in sorted(os.listdir(TITLES)):
            C.put(t, "system/titles/" + f, src=os.path.join(TITLES, f))
        trees.append(t)
    return C.image(sc.name + "-" + name, trees)


def copy_card(src, dst):
    if os.path.exists(dst):
        os.unlink(dst)
    r = os.system("cp --sparse=always '%s' '%s'" % (src, dst))
    if r != 0:
        raise C.Fail("cannot copy %s" % src)
    return dst


def sector_diff(a, b, size=None):
    """[(byte offset, a byte, b byte)] between two images (sparse-aware: in
    1 MiB blocks)."""
    out = []
    with open(a, "rb") as fa, open(b, "rb") as fb:
        off = 0
        while True:
            x, y = fa.read(1 << 20), fb.read(1 << 20)
            if not x and not y:
                break
            if x != y:
                for i in range(max(len(x), len(y))):
                    p = x[i] if i < len(x) else None
                    q = y[i] if i < len(y) else None
                    if p != q:
                        out.append((off + i, p, q))
                        if len(out) > 64:
                            return out
            off += len(x)
    return out


def writes(m, since=0):
    return [(int(x.group(1)), int(x.group(2), 16)) for x in m.find_all(WRITE, since=since)]


def lba_of(arg, part_lba, img_size):
    """SD command argument -> sector.  The board model's card takes block
    addresses (the trace shows the boot-sector write of a 256 MiB image as
    arg == the partition's first sector); a byte address (a standard-
    capacity card) is a multiple of 512 beyond the card's sector count."""
    return arg if arg < img_size // 512 else arg // 512


def own_launcher():
    """Skip unless the image under test carries the real launcher (the
    scenario drives its systems screen and lists)."""
    import subprocess
    import tempfile
    base = C.need_frog2000_asd()
    with tempfile.TemporaryDirectory(dir=C.TEST_OUT) as t:
        subprocess.run(["python3", os.path.join(fq.TOOLS, "asdvariant.py"), "extract", base, t],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        p = os.path.join(t, "usr/bin/frog2000-launcher")
        if not os.path.isfile(p):
            raise C.Fail("cannot read the image's /usr/bin/frog2000-launcher")
        with open(p, "rb") as f:
            if b"frog2000: placeholder" in f.read():
                raise C.Skip("the image under test carries the placeholder, not the real launcher")
    return base


def boot_until_frame(sc, img, asd, sub):
    m = sc.machine(img, asd, sub=sub, env=TRACE)
    m.start()
    ff = C.wait_or_fail(m, FIRST_FRAME, C.BOOT_TIMEOUT, since=0)
    C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=0)
    return m, ff


def cut(m):
    """Power cut: stop the VM where it is, then quit (no guest sync)."""
    try:
        m.qmp("stop")
    except Exception:
        pass
    m.close()


def phase_writes(sc, a, asd):
    d = os.path.join(sc.dir, "writes")
    os.makedirs(d, exist_ok=True)
    img0 = card(sc, "writes")
    pristine = copy_card(img0, os.path.join(d, "pristine.img"))
    part = fq.image_offset(img0) // 512
    size = os.path.getsize(img0)

    m, ff = boot_until_frame(sc, img0, asd, "writes/boot1")
    m.gsleep(3.0)
    w1 = writes(m)
    cut(m)
    lbas = [lba_of(arg, part, size) for _, arg in w1]
    with open(os.path.join(d, "writes-boot1.txt"), "w") as f:
        f.write("".join("cmd%d lba %d (partition sector %d)\n" % (c, l, l - part)
                        for (c, _), l in zip(w1, lbas)))
    sc.log("boot 1: %d SD write(s): %s" % (len(w1), ["cmd%d@%d" % (c, l - part)
                                                     for (c, _), l in zip(w1, lbas)]))
    diff = sector_diff(pristine, img0)
    sc.check(len(w1) == 1 and w1[0][0] == 24 and lbas[0] == part,
             "boot 1 writes one sector, the partition's boot sector (%s)" % lbas)
    sc.check([(o - part * 512, p, q) for o, p, q in diff] == [(0x41, 0x00, 0x01)],
             "the card differs from the card as made only in boot-sector byte 0x41, 00 -> 01 "
             "(the dirty flag): %s" % [(hex(o - part * 512), p, q) for o, p, q in diff][:8])
    fsck_clean(sc, img0, d, "boot1")

    # a release card: no debug flag, so no markers and no boot log
    fq.mtools(["mdel", "-i", fq.mspec(img0), "::/system/frog2000-debug"])
    after1 = copy_card(img0, os.path.join(d, "after-boot1.img"))
    m = sc.machine(img0, asd, sub="writes/boot2", env=TRACE)
    m.start()
    waited = m.gsleep(BOOT2_FRAME_S + a.idle_s, wall_cap=max(600, 30 * a.idle_s))
    shot = m.screendump("idle.png", freeze=True)
    lit = fq.nonblack_fraction(shot)
    w2 = writes(m)
    alive = m.alive()
    cut(m)
    sc.log("boot 2 (no debug flag): %.1f s of guest time from power-on; %d SD write(s); %s"
           % (waited, len(w2), shot))
    sc.check(alive, "boot 2: QEMU alive through the idle time")
    sc.check(lit > 0.05, "boot 2: the launcher's screen is up (%.0f%% non-black)" % (100 * lit))
    sc.check(w2 == [], "boot 2 + %.0f s idle: no SD write at all (%s)" % (waited, w2[:8]))
    diff = sector_diff(after1, img0)
    sc.check(diff == [], "the card image is byte-identical before and after boot 2 (%d bytes "
             "differ)" % len(diff))
    fsck_clean(sc, img0, d, "boot2")
    for p in (pristine, after1):
        os.unlink(p)
    return "boot 1: 1 write (dirty flag); boot 2 + %.0f s from power-on: 0 writes" % waited


def cut_at(m, ms):
    """Run until the guest clock (SoC TIMER7, 0 at power-on) reads `ms`,
    then cut.  Returns the guest ms of the cut."""
    t0 = 0
    want = int(ms * 1000)
    end = time.monotonic() + 300
    while time.monotonic() < end and m.alive():
        g = m.guest_us()
        if g >= want - 2000:
            # the last 2 ms in VM-stopped steps of real time: precise enough
            break
        time.sleep(max(0.001, min(0.02, (want - g) / 1e6 / 3)))
    while m.alive():
        g = m.guest_us()
        if g >= want:
            break
        time.sleep(0.0005)
    try:
        m.qmp("stop")
        g = m.guest_us()
    except Exception:
        g = None
    m.close()
    return None if g is None else (g - t0) / 1000.0


def phase_boot(sc, a, asd):
    d = os.path.join(sc.dir, "boot")
    os.makedirs(d, exist_ok=True)
    img = card(sc, "boot")
    pristine = copy_card(img, os.path.join(d, "pristine.img"))
    part = fq.image_offset(img) // 512
    rows = []
    for i, ms in enumerate(a.cuts):
        m = sc.machine(img, asd, sub="boot/cut%02d-%dms" % (i, ms), env=TRACE)
        m.start()
        g = cut_at(m, ms)
        w = writes(m)
        marks = [x.text for x in m.find_all(r"frog2000: init \S+ t_ms|frog2000: launcher first-frame|"
                                            r"sf2000-screen: frog2000 splash lit", since=0)]
        diff = [(hex(o - part * 512), p, q) for o, p, q in sector_diff(pristine, img)]
        out = fsck_clean(sc, img, d, "cut%02d" % i)
        dirty = "Dirty bit is set" in out
        rows.append("cut %2d at %7.1f ms (asked %d): %d write(s), dirty=%d, last marker: %s; diff %s"
                    % (i, g or -1, ms, len(w), dirty, marks[-1] if marks else "-", diff))
        sc.log(rows[-1])
        sc.check(diff in ([], [("0x41", 0, 1)]),
                 "cut %d: the card differs from the card as made at most in the dirty flag (%s)"
                 % (i, diff))
    with open(os.path.join(d, "cuts.txt"), "w") as f:
        f.write("\n".join(rows) + "\n")
    # the card still works
    m = sc.machine(img, asd, sub="boot/final", env=TRACE)
    m.start()
    C.wait_or_fail(m, FIRST_FRAME, C.BOOT_TIMEOUT, since=0)
    C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=0)
    g = C.open_system(sc, m, "nes")
    m.gsleep(0.5)
    shot = m.screendump("nes-list.png", freeze=True)
    cut(m)
    C_errors = m.find(r"frog2000: init error|Kernel panic|" + C.FAIL_PATTERNS[1], since=0)
    sc.check(C_errors is None, "final boot: no init error, panic or reset (%s)"
             % (C_errors.text if C_errors else None))
    sc.check(g.group(2) == "0", "final boot: the NES list opened (%s)" % g.text)
    fsck_clean(sc, img, d, "final")
    os.unlink(pristine)
    return "%d cuts from %d to %d ms, fsck clean after each, final boot OK (%s)" % (
        len(a.cuts), a.cuts[0], a.cuts[-1], shot)


def blkdebug_rules(path, k):
    """QEMU blkdebug rules: the first k block writes reach the image, every
    later one fails (and never reaches it).  The raw format driver fires
    write_aio before each write; the set-state chain counts them, and from
    state k+1 on the inject-error rule is active for writes.  The image then
    holds exactly what a power cut after the k-th write leaves (QEMU's card
    model writes each block of a multi-block command separately, so k can
    fall inside a CMD25)."""
    with open(path, "w") as f:
        for i in range(1, k + 1):
            f.write('[set-state]\nevent = "write_aio"\nstate = "%d"\nnew_state = "%d"\n\n'
                    % (i, i + 1))
        f.write('[inject-error]\nevent = "write_aio"\nstate = "%d"\niotype = "write"\n'
                'errno = "5"\nimmediately = "on"\n' % (k + 1))
    return path


def open_list(sc, img, asd, sub, settle_s=3.0):
    """Boot to the systems screen, open the NES list, wait settle_s of guest
    time, cut.  Returns (SD write commands after the open, machine)."""
    m = sc.machine(img, asd, sub=sub, env=TRACE)
    m.start()
    C.wait_or_fail(m, FIRST_FRAME, C.BOOT_TIMEOUT, since=0)
    C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=0)
    C.goto_system(sc, m, "nes")
    mark = m.mark()
    m.press("a")
    g = C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=mark)
    m.gsleep(settle_s)
    w = writes(m, since=mark)
    cut(m)
    return w, m, g


def phase_midwrite(sc, a, asd):
    d = os.path.join(sc.dir, "midwrite")
    os.makedirs(d, exist_ok=True)
    base = card(sc, "midwrite", titles=True)
    # boot once (dirty flag set, like any card after its first boot)
    m, ff = boot_until_frame(sc, base, asd, "midwrite/prep")
    m.gsleep(1.0)
    cut(m)
    full = copy_card(base, os.path.join(d, "full.img"))
    wref, m, g = open_list(sc, full, asd, "midwrite/full")
    idc = [x.text for x in m.find_all(r"frog2000: idcache write", since=0)]
    sc.log("reference: opening the NES list makes %d SD write command(s); %s" % (len(wref), idc))
    sc.check(len(wref) >= 3, "the reference run writes the identity cache (%d write commands; %s)"
             % (len(wref), idc))
    fsck_clean(sc, full, d, "full")
    rows = []
    k = 0
    while True:
        k += 1
        if k > a.max_k:
            raise C.Fail("the card still differs from the uncut run after %d block writes"
                         % a.max_k)
        img = copy_card(base, os.path.join(d, "k%02d.img" % k))
        rules = blkdebug_rules(os.path.join(d, "k%02d.blkdebug" % k), k)
        w, m, g = open_list(sc, "blkdebug:%s:%s" % (rules, img), asd, "midwrite/k%02d" % k)
        ioerr = [x.text for x in m.find_all(r"I/O error|FAT-fs|Remounting|sd_blk_write", since=0)]
        out = fsck_clean(sc, img, d, "k%02d" % k, leaks_ok=True)
        leaks = [ln.strip() for ln in out.splitlines() if LEAK.match(ln)]
        same = not sector_diff(full, img)
        # power back on (no fault injection): the list opens again
        m2 = sc.machine(img, asd, sub="midwrite/k%02d-reboot" % k, env=TRACE)
        m2.start()
        C.wait_or_fail(m2, FIRST_FRAME, C.BOOT_TIMEOUT, since=0)
        C.wait_or_fail(m2, C.M_SYSTEMS, C.STEP_TIMEOUT, since=0)
        g2 = C.open_system(sc, m2, "nes")
        m2.gsleep(2.0)
        ident = [x.text for x in m2.find_all(r"frog2000: (idcache \w+ \w+|ident open) sys=nes.*", since=0)]
        errs = m2.find(r"frog2000: init error|Kernel panic|FAT-fs", since=0)
        cut(m2)
        fsck_clean(sc, img, d, "k%02d-after-reboot" % k, leaks_ok=True)
        rows.append("k=%2d: %s; fsck extra: %s; kernel: %s; reboot: %s; %s"
                    % (k, "same as the uncut run" if same else "a prefix of the writes",
                       leaks or "-", ioerr[:3] or "-", g2.text, ident))
        sc.log(rows[-1])
        sc.check(g2.group(1) == "nes" and errs is None,
                 "k=%d: the NES list opens after the cut, no error (%s)"
                 % (k, errs.text if errs else g2.text))
        # frog_ab: a cut between the write and the rename leaves a whole .new, which is read
        ids = [n for n in fq.ls(img, "/system/cache") or [] if n.rstrip("/").split("/")[-1].lower()
               in ("nes.ids", "nes.ids.new")]
        sc.check(ids and any(x in i for i in ident for x in ("cache=1", "write end sys=nes n=1 r=0")),
                 "k=%d: the cache is on the card after the restart (%s)" % (k, ids))
        os.unlink(img)
        if same:
            break
    with open(os.path.join(d, "cuts.txt"), "w") as f:
        f.write("\n".join(rows) + "\n")
    os.unlink(full)
    return ("cut after each of the %d block writes of the identity-cache update (%d commands): "
            "fsck clean, the list opens after each" % (k, len(wref)))


def run(sc, a):
    asd = own_launcher()
    out = []
    phases = ["writes", "boot", "midwrite"] if a.phase == "all" else [a.phase]
    for p in phases:
        out.append("%s: %s" % (p, {"writes": phase_writes, "boot": phase_boot,
                                   "midwrite": phase_midwrite}[p](sc, a, asd)))
    return "; ".join(out)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--phase", choices=["writes", "boot", "midwrite", "all"], default="all")
    ap.add_argument("--idle-s", type=float, default=40.0)
    ap.add_argument("--cuts", type=lambda s: [int(x) for x in s.split(",")], default=CUTS_MS)
    ap.add_argument("--max-k", type=int, default=64)
    ap.add_argument("--name", default="s12-powercut")
    a = ap.parse_args()
    C.Scenario(a.name, "power cuts at boot and mid-write").run(lambda sc: run(sc, a))
