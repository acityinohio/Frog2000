#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""launcher/test/qemu_ident.py: ROM identification and the identity
cache on the device launcher under the QEMU sf2000 board, with power cuts
during the cache write (the SF2000 is switched off by its power switch).

The card: mkfixtures.py's made-up NES database and art pack
(/system/titles/nes.db, /system/art/nes.pak), its NES ROMs, a 4 MiB
unknown ROM and 120 small unknown ROMs (a cache of 128 entries).  The boot
image is the one of qemu_launcher.py (this tree's launcher).

Phases (each boot opens the NES list; a cut is QMP quit without settle):
  A  first boot: identification on the device (titles, art=loaded on the
     first frame for the No-Intro-named file), cut the moment
     "idcache write begin" appears (the container's creation);
  B  boot: the cache is used or rebuilt; let the write finish;
  C  a new ROM added offline: boot, cut at "idcache write begin" of the
     in-place write (the other half of the existing container);
  D  another new ROM: cut 0.5 ms of guest time after "idcache write begin"
     (either cut may land before, inside or after the ~1 ms in-place write);
  E  final boot: the cache loads, nothing is reported damaged, the
     launcher identifies only what is new and writes the cache.
  F  a second card with 1000 more ROMs (a 64 KiB container): cuts swept
     across the creation, 0-4 ms of guest time after "idcache write
     begin", each next boot recreating the cache over the unfinished
     "<path>.new"; then a boot that completes it.  No FAT-fs error on any
     boot (QEMU_IDENT_ONLY=sweep runs F alone).
  G  deterministic cuts (QEMU_IDENT_ONLY=kcut runs G alone): the phase A
     card, its list opened with QEMU blkdebug letting only the first k
     block writes reach the image (the state a power cut after write k
     leaves, s12_powercut.py's method), for k = 1, 2, ... until the card
     equals the uncut run's; after each: fsck, the state of the cache, then
     a boot without fault injection that must open the list with no FAT-fs
     error and end with a usable cache.  Unlike the timed cuts of A-F this
     visits every write boundary of the creation on every run, so it fails
     the same way each time on a launcher that writes a file's directory
     entry before its FAT chain (frog_ab without sync_parent_dir: fsck
     "Contains a free cluster", then "deleting FAT entry beyond EOF").
After every cut: /system/cache/nes.ids is a valid A/B container of kind 4
(test/abcheck.py), or it is absent or empty (Frog2000 kernel patch
0005: a cut inside the creation's rename leaves the target's new, empty
entry) and then either nes.ids.new is a whole valid container, which
frog_ab_read uses instead (state "new": the next boot must load it), or
there is no cache at all (state "none": rebuilt); and fsck.vfat -n finds
nothing but the dirty bit / free count, a lagging mirror FAT or unowned
clusters (never a file whose chain is short).

Output: "qemu_ident: PASS|FAIL checks=<n> failures=<n>"; artefacts in
$OUT/launcher/qemu-ident/.
"""
import os
import re
import shutil
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
FROG2000 = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(FROG2000, "test", "qemu"))
sys.path.insert(0, os.path.join(FROG2000, "test"))
sys.path.insert(0, HERE)
import frogqemu as fq  # noqa: E402
import abcheck  # noqa: E402
import mkfixtures as mk  # noqa: E402

OUT = fq.OUT
D = os.environ.get("QEMU_IDENT_DIR") or os.path.join(OUT, "launcher", "qemu-ident")
# QEMU_IDENT_LAUNCHER: another launcher binary (a mutant, for the sweep's
# self-check); QEMU_IDENT_ONLY=sweep runs phase F alone
LAUNCHER = os.environ.get("QEMU_IDENT_LAUNCHER") or os.path.join(OUT, "launcher", "frog2000-launcher")
ONLY = os.environ.get("QEMU_IDENT_ONLY", "")
# phase F: guest milliseconds between "idcache write begin" and the cut
SWEEP_MS = tuple(float(x) for x in os.environ.get("QEMU_IDENT_SWEEP_MS", "0 0.25 0.5 0.75 1 1.25 1.5 2 3 4").split())
SWEEP_EXTRA = 1000
KCUT_MAX = int(os.environ.get("QEMU_IDENT_KCUT_MAX", "64"))
ICOUNT = os.environ.get("FROG2000_ICOUNT", "shift=1,sleep=on,align=off")
CACHE = "/system/cache/nes.ids"
# fsck.vfat lines a power cut may leave (s06_durability.py): the dirty bit
# and FSInfo's free count
BENIGN = re.compile(r"^(fsck\.fat|Checking|Performing|Dirty bit|Free cluster summary|"
                    r" ?Automatically removing dirty bit|Leaving filesystem unchanged|"
                    r"\S+: \d+ files, \d+/\d+ clusters|There are differences between boot sector and its backup\.|"
                    r"This is mostly harmless\. Differences: \(offset:original/backup\)|"
                    r"\s+65:01/00|\s+Not automatically fixing this\.|"
                    r"\s*(Auto-correcting|Update|Correct|wrong)|\s*$|"
                    # a cut while the FAT buffers are being flushed: the mirror FAT lags
                    # the first one, or clusters are allocated but owned by no entry yet
                    # (frog_ab commits the chain before the entry; see sync_parent_dir)
                    r"FATs differ but appear to be intact\.|\s+Using first FAT\.|"
                    r"Reclaimed \d+ unused clusters? \(\d+ bytes\)( in \d+ chains?)?\.)", re.I)
LEAK = re.compile(r"^(FATs differ|\s+Using first FAT|Reclaimed )")

checks = 0
fails = []


def ok(cond, msg):
    global checks
    checks += 1
    print(("  ok   " if cond else "  FAIL ") + msg, flush=True)
    if not cond:
        fails.append(msg)
    return cond


def sd_tree(root, extra=0):
    if os.path.isdir(root):
        shutil.rmtree(root)
    for d in ("bios", "save", "system/cores", "system/bios", "system/ui", "system/fallback",
              "system/licenses"):
        os.makedirs(os.path.join(root, d))
    mk.put(root, "system/frog2000-debug", "frog2000: markers on\n")
    roms, _dat = mk.ident_roms()
    for sid, _folder, f, data in roms:
        if sid == "nes" and f != "big.nes":
            mk.put(root, "rom/NES/" + f, data)
    mk.put(root, "rom/NES/zz big unknown.nes", mk.INES + mk.body("qemu-big", 4 << 20))
    for i in range(120):
        mk.put(root, "rom/NES/homebrew %03d.nes" % i, mk.INES + mk.body("hb%d" % i, 1024))
    for i in range(extra):
        mk.put(root, "rom/NES/sweep %04d.nes" % i, mk.INES + mk.body("sw%d" % i, 512))
    mk.ident_dbs(root)
    for p in ("system/titles", "system/art"):
        for f in os.listdir(os.path.join(root, p)):
            if not f.startswith("nes."):
                os.unlink(os.path.join(root, p, f))


def boot_image():
    base = fq.FROG2000_ASD
    tmp = os.path.join(D, "asd-extract")
    if os.path.isdir(tmp):
        shutil.rmtree(tmp)
    import subprocess
    subprocess.run(["python3", os.path.join(fq.TOOLS, "asdvariant.py"), "extract", base, tmp],
                   capture_output=True)
    p = os.path.join(tmp, "usr/bin/frog2000-launcher")
    same = os.path.isfile(p) and open(p, "rb").read() == open(LAUNCHER, "rb").read()
    shutil.rmtree(tmp, ignore_errors=True)
    if same:
        return base
    out = os.path.join(D, "launcher.asd")
    fq.asd_variant(base, out, puts=[("/usr/bin/frog2000-launcher", LAUNCHER)])
    return out


def after_cut(img, tag, creating=False, new_ok=False, leaks_ok=True):
    """fsck and the state of the cache after a cut: a dict with state
    "ids" (nes.ids valid), "new" (nes.ids absent or empty, nes.ids.new a
    whole valid container: frog_ab_read's fallback), "zero" (the all-zero
    file an older frog_ab created) or "none"; r = abcheck of the file in
    use; seq."""
    d = os.path.join(D, tag)
    os.makedirs(d, exist_ok=True)
    rc, out = fq.fsck(img, d)
    open(os.path.join(d, "fsck.txt"), "w").write(out)
    bad = [ln for ln in out.splitlines() if not BENIGN.match(ln) or (not leaks_ok and LEAK.match(ln))]
    ok(not bad, "%s: fsck.vfat -n rc=%d, nothing but the dirty bit / free count%s"
       % (tag, rc, "" if not bad else " (unexpected: %s)" % bad[:3]))
    names = fq.ls(img, "/system/cache") or []
    # a cut during the creation may leave the "<path>.new" (unfinished: the
    # next creation truncates and reuses it; or whole: read instead)
    allowed = ("nes.ids", "nes.ids.new") if creating or new_ok else ("nes.ids",)
    ok(all(n in allowed for n in names),
       "%s: /system/cache holds only %s %s" % (tag, " or ".join(allowed), names))
    res = {"state": "none", "r": None, "seq": None, "names": names}
    rn = None
    if "nes.ids.new" in names:
        pn = os.path.join(d, "nes.ids.new")
        if os.path.exists(pn):
            os.unlink(pn)
        try:
            fq.pull(img, CACHE + ".new", pn)
        except fq.QemuError as ex:   # a broken cluster chain (mtools refuses it)
            ok(False, "%s: nes.ids.new is readable offline (%s)" % (tag, str(ex).splitlines()[-1]))
            open(pn, "wb").close()
        rn = abcheck.check_file(pn, {"kind": 4, "system": 3})
        rn["whole"] = rn["status"] == "OK" and rn["size"] == 2 * rn["H"]
        open(os.path.join(d, "abcheck-new.txt"), "w").write(abcheck.describe(rn) + "\n")
    if "nes.ids" in names:
        path = os.path.join(d, "nes.ids")
        if os.path.exists(path):
            os.unlink(path)
        try:
            fq.pull(img, CACHE, path)
        except fq.QemuError as ex:
            ok(False, "%s: nes.ids is readable offline (%s)" % (tag, str(ex).splitlines()[-1]))
            open(path, "wb").close()
        r = abcheck.check_file(path, {"kind": 4, "system": 3})
        open(os.path.join(d, "abcheck.txt"), "w").write(abcheck.describe(r) + "\n")
        if r["status"] == "OK":
            ok(True, "%s: the cache is a valid A/B container of kind 4 (seq %s)" % (tag, r["seq"]))
            res.update(state="ids", r=r, seq=r["seq"])
            return res
        if creating and zero_file(path):
            # older frog_ab: an all-zero file renamed into place, saved in place
            ok(True, "%s: the cache is the zero file of an interrupted creation (no header yet)" % tag)
            res.update(state="zero")
            return res
        if not ok(os.path.getsize(path) == 0 and (creating or new_ok),
                  "%s: nes.ids is a valid A/B container of kind 4, or the empty entry a cut inside the "
                  "creation's rename leaves (patch 0005) (%s, %d bytes)" % (tag, r["status"], os.path.getsize(path))):
            shutil.copyfile(img, os.path.join(d, "card.img"))     # for a post-mortem
            return res
    if rn is not None and rn["whole"]:
        ok(True, "%s: nes.ids %s, nes.ids.new whole and valid (seq %s): frog_ab_read uses it"
           % (tag, "empty" if "nes.ids" in names else "absent", rn["seq"]))
        res.update(state="new", r=rn, seq=rn["seq"])
    else:
        ok(creating or new_ok, "%s: no usable cache (%s): rebuilt on the next boot" % (tag, names))
    return res


def zero_file(path):
    """Both 512-byte A/B header slots zero, the size two equal halves."""
    data = open(path, "rb").read()
    h = len(data) // 2
    return len(data) % 2 == 0 and h >= 512 and not any(data[:512]) and not any(data[h:h + 512])


def boot(img, asd, tag):
    m = fq.Machine(os.path.join(D, "run-" + tag), img, asd, icount=ICOUNT)
    m.start()
    m.wait(r"frog2000: screen=systems sel=nes", 180)
    time.sleep(0.3)
    m.press("a", 120)
    return m


def add_rom(img, name, data):
    p = os.path.join(D, "add.bin")
    open(p, "wb").write(data)
    fq.mtools(["mcopy", "-o", "-i", fq.mspec(img), p, "::/rom/NES/" + name])


def close_log(m, tag):
    with open(os.path.join(D, "timeline-%s.txt" % tag), "w") as f:
        for ln in m.lines:
            if not ln.text.startswith("sf2000: storage-progress"):
                f.write("%r\n" % ln)


def sweep(asd):
    """F: cuts across the creation of a larger cache (1128 entries, a 64 KiB
    container written in a few ms of guest time) at SWEEP_MS after "idcache
    write begin".  Each boot starts without nes.ids but keeps whatever
    nes.ids.new the previous cut left, so the next creation truncates it:
    the FAT chain of an unfinished "<path>.new" must be whole (frog_ab
    commits the chain before the directory entry), or the kernel reports
    "deleting FAT entry beyond EOF" and remounts the card read-only."""
    sd = os.path.join(D, "sd-f")
    sd_tree(sd, extra=SWEEP_EXTRA)
    img = fq.mkimg(os.path.join(D, "sd-f.img"), [sd], size="64M")
    shutil.rmtree(sd)
    n_all = 127 + SWEEP_EXTRA
    outcomes = []
    prev = None
    for i, ms in enumerate(SWEEP_MS + (None,)):
        tag = "f%d" % i
        # every boot must create the cache: remove a usable one (nes.ids, or
        # a whole nes.ids.new that frog_ab_read would use); an unfinished
        # nes.ids.new stays, for the creation to truncate
        if prev is not None and prev["state"] != "zero" and fq.exists(img, CACHE):
            fq.mtools(["mdel", "-i", fq.mspec(img), "::" + CACHE])
        if prev is not None and prev["state"] == "new":
            fq.mtools(["mdel", "-i", fq.mspec(img), "::" + CACHE + ".new"])
        m = boot(img, asd, tag)
        try:
            b = m.wait(r"frog2000: idcache write begin sys=nes n=(\d+)", 600)
            if ms is None:
                w = m.wait(r"frog2000: idcache write end sys=nes n=(\d+) r=(-?\d+)", 120)
                ok(w.group(1) == str(n_all) and w.group(2) == "0",
                   "F: after the cuts the cache is created whole (%s)" % w.text)
                m.gsleep(0.5)
            else:
                if ms:
                    m.gsleep(ms / 1000.0)
                m.quit_nosync()
                b2 = m.find(r"frog2000: idcache write end", since=0)
                print("  %s: cut %g ms after write begin%s" % (tag.upper(), ms, " (after write end)" if b2 else ""),
                      flush=True)
            fat = m.find(r"FAT-fs|read-only|Remounting", since=0)
            ok(fat is None, "%s: no FAT error on the boot%s" % (tag.upper(), "" if fat is None
                                                                else " (%s)" % fat.text))
            ok(int(b.group(1)) == n_all, "%s: %d ROMs in the cache" % (tag.upper(), n_all))
        finally:
            close_log(m, tag)
            m.close(settle=1.0 if ms is None else 0.0)
        prev = after_cut(img, tag + ("-end" if ms is None else "-cut"), creating=ms is not None)
        if ms is None:
            ok(prev["state"] == "ids", "F: the completed cache is nes.ids itself (%s)" % prev["state"])
        st = prev["state"]
        if st == "none" and "nes.ids.new" in prev["names"]:
            st = "new-unfinished"
        if st in ("none", "new-unfinished", "new") and "nes.ids" in prev["names"]:
            st += "+empty-ids"
        outcomes.append("%s:%s" % ("end" if ms is None else "%gms" % ms, st))
    print("  sweep outcomes (cut delay: what the card held): " + " ".join(outcomes), flush=True)
    open(os.path.join(D, "sweep.txt"), "w").write(" ".join(outcomes) + "\n")


def blkdebug_rules(path, k):
    """QEMU blkdebug: the first k block writes reach the image, every later
    one fails before it does (test/qemu/s12_powercut.py)."""
    with open(path, "w") as f:
        for i in range(1, k + 1):
            f.write('[set-state]\nevent = "write_aio"\nstate = "%d"\nnew_state = "%d"\n\n' % (i, i + 1))
        f.write('[inject-error]\nevent = "write_aio"\nstate = "%d"\niotype = "write"\n'
                'errno = "5"\nimmediately = "on"\n' % (k + 1))
    return path


def same_image(a, b):
    with open(a, "rb") as fa, open(b, "rb") as fb:
        while True:
            x, y = fa.read(1 << 20), fb.read(1 << 20)
            if x != y:
                return False
            if not x:
                return True


def copy_img(src, dst):
    if os.path.exists(dst):
        os.unlink(dst)
    import subprocess
    subprocess.run(["cp", "--sparse=always", src, dst], check=True)
    return dst


def open_and_cut(img, asd, tag, settle=1.0):
    """Boot, open the NES list, wait for the cache write to end (or 60 s of
    wall time), settle, power cut.  Returns the machine's log lines."""
    m = boot(img, asd, tag)
    try:
        m.wait_any([r"frog2000: idcache write end sys=nes", r"frog2000: idcache load sys=nes n=127"], 300)
        m.gsleep(settle)
        m.quit_nosync()
        fat = m.find(r"FAT-fs|read-only|Remounting", since=0)
        idc = [x.text for x in m.find_all(r"frog2000: idcache .*sys=nes.*", since=0)]
    finally:
        close_log(m, tag)
        m.close()
    return fat, idc


def kcut(asd):
    """G: the creation of the cache cut after each of its block writes."""
    d = os.path.join(D, "kcut")
    os.makedirs(d, exist_ok=True)
    sd = os.path.join(D, "sd-g")
    sd_tree(sd)
    base = fq.mkimg(os.path.join(d, "base.img"), [sd], size="64M")
    shutil.rmtree(sd)
    # one boot to the systems screen first (the dirty flag, as on any card)
    m = fq.Machine(os.path.join(D, "run-g-prep"), base, asd, icount=ICOUNT)
    m.start()
    m.wait(r"frog2000: screen=systems sel=nes", 180)
    m.gsleep(1.0)
    m.quit_nosync()
    m.close()
    full = copy_img(base, os.path.join(d, "full.img"))
    fat, idc = open_and_cut(full, asd, "g-full")
    ok(fat is None and any("write end sys=nes n=127 r=0" in x for x in idc),
       "G: the uncut run creates the cache (%s)" % idc)
    rows = []
    k = 0
    states = {}
    while True:
        k += 1
        if k > KCUT_MAX:
            ok(False, "G: the card still differs from the uncut run after %d block writes" % KCUT_MAX)
            break
        tag = "g-k%02d" % k
        img = copy_img(base, os.path.join(d, "k.img"))
        rules = blkdebug_rules(os.path.join(d, "k%02d.blkdebug" % k), k)
        fat, idc = open_and_cut("blkdebug:%s:%s" % (rules, img), asd, tag)
        same = same_image(full, img)
        st = after_cut(img, tag + "-cut", creating=True)
        states[st["state"]] = states.get(st["state"], 0) + 1
        # power back on, no fault injection
        m = boot(img, asd, tag + "-reboot")
        try:
            _, ld = m.wait_any([r"frog2000: idcache load sys=nes n=(\d+)",
                                r"frog2000: idcache write end sys=nes n=(\d+) r=(-?\d+)"], 300)
            if "load" in ld.text and st["state"] == "none":
                ok(False, "%s: a cache loaded after a cut that left none (%s)" % (tag, ld.text))
            if "load" not in ld.text:
                ok(ld.group(2) == "0", "%s: the cache is rebuilt and written (%s)" % (tag, ld.text))
            else:
                ok(ld.group(1) == "127", "%s: the cache the cut left loads whole (%s)" % (tag, ld.text))
            m.gsleep(1.0)
            m.quit_nosync()
            fat2 = m.find(r"FAT-fs|read-only|Remounting", since=0)
        finally:
            close_log(m, tag + "-reboot")
            m.close()
        ok(fat2 is None, "%s: no FAT error when the list opens after the cut%s"
           % (tag, "" if fat2 is None else " (%s)" % fat2.text))
        st2 = after_cut(img, tag + "-reboot", new_ok=st["state"] == "new")
        ok(st2["state"] in ("ids", "new"), "%s: a usable cache after the reboot (%s)" % (tag, st2["state"]))
        rows.append("k=%2d: %s; cut: %s %s; reboot: %s; after: %s"
                    % (k, "same as the uncut run" if same else "a prefix of the writes", st["state"],
                       st["names"], ld.text.split("frog2000: ")[-1], st2["state"]))
        print("  " + rows[-1], flush=True)
        os.unlink(img)
        if same:
            break
    open(os.path.join(d, "cuts.txt"), "w").write("\n".join(rows) + "\n")
    os.unlink(full)
    os.unlink(base)
    print("  kcut: %d cuts, cache states after the cut: %s" % (k, states), flush=True)
    ok(k >= 3, "G: the creation takes several block writes (%d)" % k)


def main():
    os.makedirs(D, exist_ok=True)
    if not os.path.isfile(LAUNCHER):
        sys.exit("qemu_ident: build the launcher first (launcher/build.sh)")
    if not os.path.isfile(fq.FROG2000_ASD):
        print("qemu_ident: SKIP no Frog2000 boot image %s" % fq.FROG2000_ASD)
        sys.exit(77)
    sd = os.path.join(D, "sd")
    sd_tree(sd)
    asd = boot_image()
    if ONLY in ("sweep", "kcut"):
        try:
            (sweep if ONLY == "sweep" else kcut)(asd)
        except fq.QemuError as ex:
            ok(False, "harness: %s: %s" % (type(ex).__name__, ex))
        finish()
    img = fq.mkimg(os.path.join(D, "sd.img"), [sd], size="64M")
    seqs = []
    try:
        # A: identification on the device, cut at the creation of the cache
        m = boot(img, asd, "a")
        try:
            e = m.wait(r'frog2000: screen=games sys=nes sel=(\d+) key="([^"]*)" art=(\w+)', 30)
            ok(e is not None, "A: NES list open: %s" % e.text)
            k = m.wait(r'frog2000: ident sys=nes key="kirby" crc=([0-9a-f]{8}) full=[0-9a-f]{8} id=known', 120, since=0)
            ok(k is not None, "A: iNES ROM identified by CRC on the device (%s)" % k.text)
            z = m.wait(r'frog2000: ident sys=nes key="zelda" crc=[0-9a-f]{8} full=[0-9a-f]{8} id=known', 120, since=0)
            ok(z is not None, "A: zipped headered NES ROM identified on the device")
            b = m.wait(r"frog2000: idcache write begin sys=nes n=(\d+)", 300, since=0)
            m.quit_nosync()
            first = m.find(r'frog2000: ident sys=nes ', since=0)
            n_id = len(m.find_all(r'frog2000: ident sys=nes ', since=0))
            ok(first is not None and n_id == 127, "A: 127 ROMs identified on the device")
            ok(int(b.group(1)) == 127, "A: cache of 127 hashed ROMs written once the queue drained (n=%s)"
               % b.group(1))
        finally:
            close_log(m, "a")
            m.close()
        a = after_cut(img, "a-cut", creating=True)
        # B: next boot uses (or rebuilds) the cache; the write completes
        fresh = a["state"] in ("none", "zero")
        m = boot(img, asd, "b")
        try:
            if a["state"] == "none":
                ok(True, "A: cut before the creation's rename (or inside it): no cache (rebuilt in B)")
            _, ld = m.wait_any([r"frog2000: idcache load sys=nes n=(\d+)", r"frog2000: idcache read sys=nes err",
                                r"frog2000: ident sys=nes "], 120)
            ok(fresh or re.search(r"idcache load sys=nes n=127", ld.text) is not None,
               "B: a valid cache from A (%s) is loaded whole (%s)" % (a["state"], ld.text))
            w = m.wait(r"frog2000: idcache write end sys=nes n=(\d+) r=(-?\d+)", 300) if fresh else None
            if w is not None:
                ok(w.group(2) == "0", "B: cache rebuilt and written (%s)" % w.text)
            e = m.wait(r'frog2000: screen=games sys=nes sel=0 ', 30, since=0)
            time.sleep(0.3)
            mk_ = m.mark()
            for _ in range(5):        # wrap up to Super Mario Bros. (World), identified by its name
                m.press("up", 120)
                time.sleep(0.12)
            s = m.wait(r'frog2000: screen=games sys=nes sel=\d+ key="Super Mario Bros\. \(World\)" art=(\w+) '
                       r'title="Super Mario Bros\."', 20, since=mk_)
            ok(s.group(1) == "loaded", "B: the No-Intro-named ROM is titled and its pack art shown on the "
               "first frame on it (art=%s)" % s.group(1))
            time.sleep(1.0)
            m.press("b", 120)
            time.sleep(1.0)
            ok(fresh or m.find(r"frog2000: idcache read sys=nes err") is None,
               "B: no damaged-cache report")
        finally:
            close_log(m, "b")
            m.close(settle=1.0)
        # a cache read from nes.ids.new (A's cut inside the rename) is not
        # written again in B (nothing new): it stays until C's write
        b = after_cut(img, "b-end", new_ok=a["state"] == "new")
        ok(b["state"] in ("ids", "new"), "B: a usable cache (%s)" % b["state"])
        prev = b
        seqs.append(b["seq"])
        # C, D: in-place writes (about 1 ms of guest time) cut at once / 0.5 ms later
        for tag, delay, name in (("c", 0.0, "new rom c.nes"), ("d", 0.0005, "new rom d.nes")):
            add_rom(img, name, mk.INES + mk.body(name, 2048))
            m = boot(img, asd, tag)
            try:
                b = m.wait(r"frog2000: idcache write begin sys=nes n=(\d+)", 300)
                if delay:
                    m.gsleep(delay)
                m.quit_nosync()
                ok(True, "%s: cut %.1f ms after '%s'" % (tag.upper(), delay * 1000, b.text))
            finally:
                close_log(m, tag)
                m.close()
            r = after_cut(img, tag + "-cut", new_ok=prev["state"] == "new")
            if prev["state"] == "new" and r["state"] == "none":
                # the one window frog_ab cannot close (t_ab_crash's double
                # cut): this cut fell inside the rename that recovers the
                # nes.ids.new the earlier cut left; the cache is rebuilt
                ok(True, "%s: cut inside the rename recovering nes.ids.new: no cache (rebuilt)" % tag.upper())
            else:
                ok(r["state"] in ("ids", "new") and
                   r["seq"] in (seqs[-1], seqs[-1] + 1 if seqs[-1] is not None else None),
                   "%s: the container still loads, with the old seq %s or the new one (got %s, %s)"
                   % (tag.upper(), seqs[-1], r["seq"], r["state"]))
            prev = r
            seqs.append(r["seq"])
        # E: final boot
        m = boot(img, asd, "e")
        try:
            _, ld = m.wait_any([r"frog2000: idcache load sys=nes n=(\d+)", r"frog2000: idcache read sys=nes err",
                                r"frog2000: ident sys=nes "], 120)
            ok("idcache load" in ld.text or prev["state"] == "none",
               "E: cache loads after the cuts (%s)" % ld.text)
            if prev["state"] == "none":
                w = m.wait(r"frog2000: idcache write end sys=nes n=(\d+) r=(-?\d+)", 300)
                ok(w.group(1) == "129" and w.group(2) == "0", "E: cache rebuilt, 129 (%s)" % w.text)
            elif ld.group(1) == "129":
                # D's in-place write finished before its cut: nothing is new
                m.gsleep(3.0)
                ok(m.find(r"frog2000: idcache write begin") is None,
                   "E: the cache from D already holds both new ROMs: no write")
            else:
                w = m.wait(r"frog2000: idcache write end sys=nes n=(\d+) r=(-?\d+)", 300)
                ok(w.group(1) == "129" and w.group(2) == "0",
                   "E: both new ROMs identified, cache of 129 written (%s)" % w.text)
            rehashed = [x.group(1) for x in m.find_all(r'frog2000: ident sys=nes key="([^"]*)"')]
            ok(prev["state"] == "none" or (set(rehashed) <= {"new rom c", "new rom d"} and
                                           (ld.group(1) == "129" or "new rom d" in rehashed)),
               "E: only ROMs missing from the cache are read again (%s)" % rehashed)
            ok(m.find(r"Kernel panic|Oops|frog2000: init launcher-exit", since=0) is None,
               "no kernel panic, no oops, the launcher never exited")
        finally:
            close_log(m, "e")
            m.close(settle=1.0)
        e = after_cut(img, "e-end")
        ok(e["state"] == "ids", "E: the cache is nes.ids itself after a completed write (%s)" % e["state"])
        sweep(asd)
        kcut(asd)
    except fq.QemuError as ex:
        ok(False, "harness: %s: %s" % (type(ex).__name__, ex))
    finish()


def finish():
    print("qemu_ident: %s checks=%d failures=%d" % ("PASS" if not fails else "FAIL", checks, len(fails)))
    for f in fails:
        print("  failed: " + f)
    sys.exit(0 if not fails else 1)


if __name__ == "__main__":
    main()
