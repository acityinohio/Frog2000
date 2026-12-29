#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""OS checks of a Frog2000 boot image (docs/design.md §3), in the harness.

These are the gates of a boot image on
the harness library: instead of building a test image per check, each check
copies the image under test (FROG2000_ASD) with tools/asdvariant.py and
replaces only what the check needs; the kernel, frog2000-init, the device
nodes and (except where noted) sf2000-screen stay the image's own.  Run a
check on the fallback image with FROG2000_ASD=$OUT/os/fallback/bisrv.asd and
FROG2000_NAME_SUFFIX=-fallback (run-all.sh does).

  os_gates.py boot     placeholder launcher: boot time to its first frame,
                       backlight on (GPIO-R05 low), screen not blank,
                       /proc/mounts flags (vfat mmcblk0p1 noatime lazytime
                       dirsync utf8 shortname=mixed), 3/3 case-insensitive
                       opens, hc15_mmc "card poll stopped" message present
                       exactly when the image carries kernel patch 0001
                       (manifest.txt next to FROG2000_ASD), no init error
  os_gates.py idle [--idle-s 180]
                       placeholder launcher with rate samples every 10 s
                       (/proc/stat ctxt and intr, /proc/interrupts per
                       line) for idle-s of guest time after its first
                       frame; QEMU logs every SD command
                       (SF2000_TRACE_SDIO=1): with patch 0001 no CMD13
                       (card poll) after the first two samples, without it
                       about 1 per second; no watchdog reset
  os_gates.py idle --launcher real [--idle-s 180]
                       the same with the image's own launcher: the
                       placeholder goes in front of it as a wrapper
                       (/usr/bin/frog2000-launcher.real; wrapper mode runs it
                       with vfork+execve and samples while it runs), the
                       card carries ROMs so it idles on the systems screen;
                       the clock starts at "frog2000: launcher first-frame";
                       SKIP when the image carries the placeholder
  os_gates.py noready  sf2000-screen replaced by screen-noready (arms WDT0,
                       exits after 1 s without ready): frog2000-init sees the
                       early exit, disarms WDT0 and starts the launcher
                       within 5 s; no reset in the next 30 s of guest time
  os_gates.py sdfail   SD with no partition table and no file system:
                       frog2000-init's error line (why=unreadable, given up
                       1000..1150 ms after the disk appeared in
                       /proc/partitions, at t_ms <= 3000), /run/frog2000-sd-
                       failed, and the placeholder starts with sd=FAILED
                       (/etc/frog2000-debug in the initramfs turns markers on,
                       since the card cannot)
  os_gates.py sdcorrupt [--card bootsector|exfat|blank]
                       the image's own screen and launcher on an unusable
                       card (a Frog2000 card whose partition boot sector is
                       zeroed; an exFAT boot sector in the partition; no
                       partition table), the panel sampled every 10 ms: the
                       same init timing as sdfail, the splash lit while init
                       waits, then the launcher's "SD card not readable"
                       screen lit by --sd-screen-by-ms (4500) of guest
                       time, after the splash was lit for at least 2000 ms
                       (the launcher's hold) and at most --hold-max-ms, one
                       backlight switch-on, never off
  os_gates.py splash   the boot as the user sees it: the image's own screen
                       and launcher on a card with ROMs, the panel sampled
                       every 10 ms of guest time (frame, backlight, guest
                       clock; test/qemu/bootshots.py): never a
                       console frame; the backlight switches on once and
                       never off; lit, the panel shows exactly the Frog2000
                       splash (os/screen/mksplash.py, compared byte
                       for byte) and then the launcher's picture, never
                       black, magenta or an error; the splash is lit for at
                       least 2000 ms (the launcher's hold: its splash-hold
                       marker, lit_by=screen, and first frame >= lit +
                       2000 ms, sampled >= 2000 - one period) and at most
                       --hold-max-ms (2150), and the first frame comes no
                       later than lit + 2000 + --present-slack-ms (the hold
                       only waits for what start-up did not already cover);
                       the same image with frog2k's unpatched sf2000-screen
                       ($OUT/os/screen/sf2000-screen.frog2k) as the
                       reference must show its lit console (the check is
                       not blind), then the launcher's own splash lit for
                       >= 2000 ms (its fallback); the first frame may be at
                       most --slack-ms (5) later than with it (both hold)
  os_gates.py nolit    the launcher's fallback when the screen leaves no lit
                       flag (/run/frog2000-splash-lit), three runs: noflag
                       (screen rebuilt with the flag path renamed; it still
                       lights the splash), unlit (also without switching
                       the backlight on: the splash is on the scanout,
                       dark) and noscreen (screen-noready stand-in: no
                       hand-off at all; markers and boot log only, QEMU
                       shows no picture without the hand-off).  Each: the
                       launcher presents the same splash itself, lights the
                       backlight, marks lit_by=launcher and holds 2000 ms
                       from its own present (sampled splash lit >= 2000 -
                       one period, at most --nolit-max-ms (2400)); never a
                       dark hold; the boot log names the fallback
  os_gates.py bootlog  the boot log (/system/frog2000-boot.log): a card
                       without /system/frog2000-debug gets no log and exactly
                       one SD write (the dirty flag); with the flag file the
                       log appears 10 s after the first frame, 8192 bytes,
                       its values equal to the markers (init stages, lit
                       flag, sd, screen, hold start/end = lit + 2000, first
                       frame, battery, journal, CP0 clock); a second boot
                       writes only the log's own sectors, in place, and the
                       card stays fsck-clean
  os_gates.py relaunch the image's own launcher with the stand-in player
                       (launcher/test/standin.c) as frog2000-gambatte:
                       the boot waits for the 2 s splash hold once; quitting a
                       game (ok0) is back on the list within
                       --return-max-ms (250) of the player's exit, with no
                       second hold; a player that kills the launcher
                       (crashlauncher) makes frog2000-init start a new one,
                       whose first frame comes within --relaunch-max-ms
                       (300) of its start, with no hold
  os_gates.py sdlate [--hide-ms 3000] [--image-init]
                       a slow card: frog2000-init rebuilt from
                       init/frog2000-init.c with
                       -DFROG2000_TEST_SD_HIDE_MS (the card is not listed in
                       /proc/partitions for hide-ms; the same source without
                       it must equal the image's /init byte for byte):
                       init mounts /dev/mmcblk0p1 hide..hide+150 ms after
                       its start, no SD error, placeholder sd=OK
  os_gates.py sdnocard [--hide-ms 60000]
                       a card that never attaches (same test build): init
                       gives up 10000..10150 ms after its start with
                       why=no-card disk_listed_ms=-1, placeholder sd=FAILED
  os_gates.py exit5    placeholder exits with status 1 before its first
                       frame on every run: after 5 exits in 10 s frog2000-init
                       stops relaunching, turns the backlight on and draws
                       its red error screen; still 5 launches 3 s later.
                       The screen is frog2k's unpatched one, which leaves
                       the backlight off at exit (Frog2000's leaves it lit),
                       so only init can have lit the error screen.
                       --screen own: the image's own screen instead; init's
                       error screen then comes no earlier than 2000 ms after
                       the splash was lit (init's splash hold)
  os_gates.py kfault   launcher replaced by kfault (kernel patch 0003): NULL,
                       kuseg, KSEG2 and KSEG3 accesses and a NULL call kill
                       the program with SIGSEGV, a handler sees SEGV_MAPERR,
                       uaccess into NULL returns EFAULT, the kernel's
                       strlen(NULL) oopses (epc inside strlen, address from
                       the System.map next to FROG2000_ASD) and kills only its
                       caller; the system stays up (no freeze, panic or
                       reset).  A freeze is diagnosed (CPU state).
  os_gates.py stray    launcher replaced by stray (kernel patch 0015): it fills
                       nearly all free memory, makes system calls for 2 s of
                       guest time while QEMU runs one instruction at a time,
                       so that an interrupt can come between any two, and
                       finds every word as it left it

Common options: --name NAME (artefacts in $OUT/test/NAME, default os-<check>);
boot and idle: --expect-poll-stop yes|no|auto (auto, the default: yes when
the manifest lists patch 0001; mutations.sh says "yes" for a kernel built
without it, which must then fail).
Sidecar files: os/build.sh writes manifest.txt and System.map next to each
bisrv.asd.  An image without them (e.g. BISRV.ASD copied from an SD tree)
gives SKIP with a "precondition: no manifest.txt next to FROG2000_ASD=..."
line for boot and idle with --expect-poll-stop auto, and the same for
System.map in kfault, instead of a FAIL.
Artefacts: qemu.log, timeline.txt, screenshots, result.txt, and for idle
rates.json; splash, nolit and sdcorrupt: frames/ (each distinct frame,
named by class), frames.txt (the timeline), <run>-frames.png (contact
sheet), splash.txt; bootlog: boot1/frog2000-boot.log, boot2/frog2000-boot.log.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bootshots as B  # noqa: E402
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

PH_FRAME = r"frog2000: placeholder first-frame t_ms=(\d+) run=(\d+) sd=(\S+)"
LAUNCHER_FRAME = r"frog2000: launcher first-frame t_ms=(\d+)"
WRAP_START = r"frog2000: placeholder wrap start t_ms=(\d+)"
WRAP_EXIT = r"frog2000: placeholder wrap exit status=(\S+)"
PH_START = r"frog2000: placeholder start t_ms=(\d+) run=(\d+)"
PH_EXIT = r"frog2000: placeholder exit code=(\d+) run=(\d+) early=(\d) t_ms=(\d+)"
PH_MOUNTS = (r"frog2000: placeholder mounts dev=(\S+) type=(\S+) noatime=(\d) lazytime=(\d) "
             r"dirsync=(\d) utf8=(\d) shortname_mixed=(\d) opts=(\S+)")
PH_CASE = r"frog2000: placeholder case result=(\d+)/3"
PH_MMC = r'frog2000: placeholder mmc log="([^"]*)"'
PH_MMC_N = r"frog2000: placeholder mmc card-poll-messages=(\d+)"
PH_DIAG_ON = r"frog2000: placeholder diag on"
PH_SAMPLE = (r"frog2000: placeholder diag sample=(\d+) t_ms=(\d+) dt_ms=(\d+) ctxt=(\d+) "
             r"ctxt_per_s=(\S+) intr=(\d+) intr_per_s=(\S+)")
PH_IRQ = r'frog2000: placeholder diag irq=(\S+) delta=(\d+) per_s=(\S+) line="([^"]*)"'
INIT_MARK = r"frog2000: init (\S+) t_ms=(\d+)(.*)$"
RESET = r"sf2000: watchdog timeout reset"
SPLASH_LIT = r"sf2000-screen: frog2000 splash lit"
SPLASH_HOLD = r"frog2000: launcher splash-hold lit_t_ms=(\d+) waited_ms=(\d+)(?: lit_by=(\S+))?"
LAUNCHER_SPLASH = r"frog2000: launcher splash t_ms=(\d+) lit_by=(\S+)"
LAUNCHER_START = r"frog2000: launcher start t_ms=(\d+)"
BOOTLOG = r"frog2000: bootlog: written bytes=(\d+) text=(\d+)"
BOOTLOG_PATH = "/system/frog2000-boot.log"
BOOTLOG_ANY = r"frog2000: bootlog: (written|write failed|skipped|deferred)(.*)$"
# the card's pre-allocated boot log (tools/mksd.sh ships it; the launcher
# only rewrites it in place)
BOOTLOG_PLACEHOLDER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "os",
                                   "frog2000-boot.log")
BOOTLOG_BYTES = 8192   # launcher.h L_BOOT_LOG_BYTES
BOOTLOG_DELAY_S = 10.0  # launcher.h L_BOOT_LOG_DELAY_US
HOLD_MS = 2000         # launcher.h L_SPLASH_HOLD_US, frog2000-init SPLASH_HOLD_MS
SAMPLE_JITTER_MS = 2   # check_hold_span: sample timestamps under host load
SDIO_TRACE = {"SF2000_TRACE_SDIO": "1"}
SD_WRITE = r"^sf2000: sdio-cmd cmd=(24|25) arg=0x([0-9a-f]+)"
# The screen without its lit flag (the path renamed; it still lights the
# splash): os/screen/build.sh FROG2000_SCREEN_SED.
SCREEN_BUILD = os.path.join(os.path.dirname(fq.TOOLS), "os", "screen", "build.sh")
NOFLAG_SED = 's|"/run/frog2000-splash-lit"|"/run/frog2000-splash-lit-test-disabled"|'
# ... and also without switching the backlight on over the splash (the lit
# detection never fires; the splash is on the scanout, unlit)
UNLIT_SED = (r'/frog2000 splash lit\\n";$/,/log_line_record(lit, /{s/^\t\tbacklight_set(1);$/\t\t(void)0;/;'
             r's|"/run/frog2000-splash-lit"|"/run/frog2000-splash-lit-test-disabled"|}')
SD_FAILED = (r"frog2000: init error sd mount failed flag=(\S+) p1_errno=(\d+) disk_errno=(\d+)"
             r"(?: why=(\S+) disk_listed_ms=(-?\d+))? t_ms=(\d+)")
# frog2k's unpatched sf2000-screen, rebuilt byte for byte by
# os/screen/build.sh: the splash check's timing reference.
FROG2K_SCREEN = os.environ.get("FROG2000_FROG2K_SCREEN",
                               os.path.join(C.OUT, "os/screen/sf2000-screen.frog2k"))
CMD13 = r"^sf2000: sdio-cmd cmd=13 "
GPIO_R_OUT = 0x188000F4
R05 = 1 << 5


# ---- helpers ------------------------------------------------------------------

def manifest():
    """manifest.txt next to the image under test (os/build.sh), as a dict
    of its "key: value" lines; {} when there is none."""
    p = os.path.join(os.path.dirname(os.path.abspath(C.ASD)), "manifest.txt")
    out = {}
    if os.path.isfile(p):
        for line in open(p):
            k, sep, v = line.partition(": ")
            if sep:
                out[k.strip()] = v.strip()
    return out


# Files os/build.sh writes next to each bisrv.asd it builds.  A boot image
# copied out on its own (e.g. BISRV.ASD from an SD card tree) has neither.
SIDECARS = ("manifest.txt", "System.map")


def sidecar(name, why):
    """Path of the sidecar file NAME next to the image under test; a SKIP
    (precondition, not a failure of the image) naming the missing file(s)
    when it is absent."""
    C.need_frog2000_asd()
    d = os.path.dirname(os.path.abspath(C.ASD))
    p = os.path.join(d, name)
    if not os.path.isfile(p):
        miss = [n for n in SIDECARS if not os.path.isfile(os.path.join(d, n))]
        raise C.Skip("precondition: no %s next to FROG2000_ASD=%s (missing there: %s; os/build.sh "
                     "writes %s next to each bisrv.asd it builds: $OUT/os/, $OUT/os/fallback/); %s"
                     % (name, C.ASD, ", ".join(miss), " and ".join(SIDECARS), why))
    return p


def has_patch(num):
    return ("%s-" % num) in manifest().get("patches", "")


def expect_poll_stop(a):
    if a.expect_poll_stop == "auto":
        # auto reads the kernel patch list from manifest.txt: without it,
        # "patch 0001 not in" would be a guess, not a finding
        sidecar("manifest.txt", "it lists the kernel patches (0001: MMC poll stop); "
                "or give --expect-poll-stop yes|no")
        return has_patch("0001")
    return a.expect_poll_stop == "yes"


def backlight(m):
    """(on, GPIO_R_OUT): the panel backlight is GPIO-R05, active low."""
    r = m.hmp("xp /1wx 0x%x" % GPIO_R_OUT)
    mm = re.search(r":\s*(0x[0-9a-fA-F]+)", r or "")
    v = int(mm.group(1), 16) if mm else None
    return (v is not None and not (v & R05)), v


def colours(path):
    """(distinct colours, dominant colour (r, g, b), its share)."""
    im = fq.load_rgb(path)
    cs = im.getcolors(1 << 20) or []
    n = im.size[0] * im.size[1]
    top = max(cs) if cs else (0, (0, 0, 0))
    return len(cs), top[1], top[0] / float(n)


def placeholder_variant(sc, puts=()):
    C.need_frog2000_asd()
    C.need_guest_bins()
    return C.variant(sc.name, puts=[("/usr/bin/frog2000-launcher",
                                     os.path.join(C.GUEST_BIN, "frog2000-placeholder"))] + list(puts))


def wrapped_launcher_variant(sc):
    """The image's own launcher moved to /usr/bin/frog2000-launcher.real,
    with the placeholder (wrapper mode) as /usr/bin/frog2000-launcher."""
    base = C.need_frog2000_asd()
    C.need_guest_bins()
    ex = os.path.join(sc.dir, "initramfs")
    shutil.rmtree(ex, ignore_errors=True)
    r = subprocess.run(["python3", os.path.join(fq.TOOLS, "asdvariant.py"), "extract", base, ex],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
    if r.returncode != 0:
        raise C.Fail("asdvariant extract failed: %s" % r.stdout.strip())
    real = os.path.join(ex, "usr/bin/frog2000-launcher")
    if not os.path.isfile(real):
        raise C.Fail("the image has no /usr/bin/frog2000-launcher")
    with open(real, "rb") as f:
        if b"frog2000: placeholder" in f.read():
            raise C.Skip("the image under test carries the placeholder, not the real launcher")
    return C.variant(sc.name, puts=[
        ("/usr/bin/frog2000-launcher", os.path.join(C.GUEST_BIN, "frog2000-placeholder")),
        ("/usr/bin/frog2000-launcher.real", real)])


def test_overlay(files):
    """/test/<name> files on the card ({name: text})."""
    o = C.overlay("test")
    for k, v in files.items():
        C.put(o, "test/" + k, data=v)
    return o


def init_markers(m):
    return [x.text for x in m.find_all(r"frog2000: init ", since=0)]


def no_failures(sc, m, extra=()):
    for p in C.FAIL_PATTERNS + list(extra):
        bad = m.find(p, since=0)
        sc.check(bad is None, "no %r in the log%s" % (p, "" if bad is None else ": " + bad.text))


def kernel_desc():
    mf = manifest()
    return "%s; %s" % (mf.get("variant", "?"), mf.get("kernel config", "?"))


# ---- boot ---------------------------------------------------------------------

def check_boot(sc, a):
    poll_patch = expect_poll_stop(a)
    asd = placeholder_variant(sc)
    sc.log("image %s (%s), placeholder launcher; kernel patch 0001 (MMC poll stop): %s"
           % (C.ASD, kernel_desc(), "yes" if poll_patch else "no"))
    img = C.image(sc.name, [C.sd_tree(), C.debug_overlay(),
                            test_overlay({"CaseFile.txt": "frog2000-case-ok\n", "diag": "1\n"})])
    m = sc.machine(img, asd)
    m.start()
    init = C.wait_or_fail(m, C.M_INIT_LAUNCHER, C.BOOT_TIMEOUT)
    ff = C.wait_or_fail(m, PH_FRAME, C.STEP_TIMEOUT, since=0)
    C.wait_or_fail(m, PH_DIAG_ON, C.STEP_TIMEOUT, since=0)
    t_ff = int(ff.group(1))
    sc.log("placeholder first frame t_ms=%d (printk %.3f s), launcher started t_ms=%s"
           % (t_ff, ff.guest or -1, init.group(1)))
    m.gsleep(0.5)
    shot = m.screendump("first-frame.png", freeze=True)
    on, gpio = backlight(m)
    ncol, top, share = colours(shot)
    mm = m.find(PH_MOUNTS, since=0)
    case = m.find(PH_CASE, since=0)
    msgs = [x.group(1) for x in m.find_all(PH_MMC, since=0)]
    nmsg = m.find(PH_MMC_N, since=0)
    marks = init_markers(m)
    m.gsleep(2.0)
    alive = m.alive()
    blk = len(m.find_all(r"Can't open blockdev", since=0))
    m.close()
    with open(os.path.join(sc.dir, "boot.txt"), "w") as f:
        f.write("first_frame_t_ms=%d\nfirst_frame_printk_s=%.3f\n" % (t_ff, ff.guest or -1))
        f.write("gpio_r_out=0x%08x\nscreen_colours=%d\n" % (gpio or 0, ncol))
        f.write("mounts=%s\ncase=%s\nmmc=%r\n" % (mm.text if mm else None,
                                                 case.group(1) if case else None, msgs))
        f.write("".join("init: %s\n" % x for x in marks))
    sc.check(ff.group(3) == "OK", "the placeholder sees the SD mounted (sd=%s)" % ff.group(3))
    sc.check(on, "backlight on after the first frame (GPIO_R_OUT=0x%08x, R05 low)" % (gpio or 0))
    sc.check(ncol >= 4, "the first frame is the placeholder's colour bars (%d colours)" % ncol)
    sc.check(mm is not None, "the placeholder reported the /mnt/sd mount")
    dev, typ, noatime, lazy, dirsync, utf8, mixed, opts = mm.groups()
    sc.check(typ == "vfat" and dev == "/dev/mmcblk0p1", "vfat from /dev/mmcblk0p1 (%s %s)" % (typ, dev))
    for name, v in (("noatime", noatime), ("lazytime", lazy), ("dirsync", dirsync),
                    ("utf8", utf8), ("shortname=mixed", mixed)):
        sc.check(v == "1", "%s in /proc/mounts" % name)
    sc.check(case is not None and case.group(1) == "3",
             "case-insensitive opens %s/3" % (case.group(1) if case else "?"))
    stopped = any("card poll stopped" in x for x in msgs)
    sc.check(nmsg is not None, "the placeholder read the kernel log for hc15_mmc messages")
    sc.check(stopped == poll_patch, "hc15_mmc 'card poll stopped' message %s (patch 0001 %s): %r"
             % ("present" if stopped else "absent", "in" if poll_patch else "not in", msgs))
    sc.check(alive, "QEMU still running 2 s of guest time after the checks")
    sc.check(blk == 0, "no mount of a device before the MMC probe listed it (%d 'Can't open "
             "blockdev' lines)" % blk)
    no_failures(sc, m, [r"frog2000: init launcher-exit", RESET])
    return ("first frame t_ms=%d (printk %.3f s), backlight on, %s, case 3/3, poll-stop message %s"
            % (t_ff, ff.guest or -1, opts, "yes" if stopped else "no"))


# ---- splash -------------------------------------------------------------------

FIRST_FRAME_ANY = r"frog2000: (?:launcher|placeholder) first-frame t_ms=(\d+)"


def own_launcher_kind():
    """'placeholder' or 'launcher' for the image under test's own
    /usr/bin/frog2000-launcher (its first-frame marker differs)."""
    import tempfile
    base = C.need_frog2000_asd()
    with tempfile.TemporaryDirectory(dir=C.TEST_OUT) as t:
        r = subprocess.run(["python3", os.path.join(fq.TOOLS, "asdvariant.py"), "extract", base, t],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
        p = os.path.join(t, "usr/bin/frog2000-launcher")
        if r.returncode != 0 or not os.path.isfile(p):
            raise C.Fail("cannot read the image's /usr/bin/frog2000-launcher: %s" % r.stdout.strip())
        with open(p, "rb") as f:
            return "placeholder" if b"frog2000: placeholder" in f.read() else "launcher"


def sampled_boot(sc, asd, img, sub, until, after_ms=400.0, period_ms=10.0):
    """Boot with the panel sampled every period_ms of guest time
    (bootshots.BootSampler) until the pattern `until` appears (None: until
    the panel is lit with a picture other than the splash), then after_ms
    more.  Returns (machine, sampler, match of `until` or the guest ms of
    that picture)."""
    m = sc.machine(img, asd, sub=sub)
    m.start()
    s = B.BootSampler(m, os.path.join(sc.dir, sub), period_ms=period_ms)
    hit = s.run(s.lit_other if until is None else (lambda: m.find(until, since=0)),
                after_ms=after_ms)
    s.write(os.path.join(sc.dir, sub, "frames.txt"))
    mm = (hit - s.t0) / 1000.0 if until is None and hit is not None else \
        m.find(until, since=0) if until is not None else None
    if hit is None or mm is None:
        tail = m.find_all(r"frog2000: |Kernel panic|" + RESET, since=0)[-5:]
        m.close()
        raise C.Fail("[%s] no %s while sampling (last: %s)"
                     % (sub, repr(until) if until else "lit picture after the splash",
                        [x.text for x in tail]))
    return m, s, mm


def lit_story(s):
    """The classes the panel showed while lit, in order, runs collapsed,
    and the backlight transitions [(ms, 0->1 or 1->0)]."""
    lit, trans, prev = [], [], None
    for ms, bl, cls, idx in s.timeline():
        if prev is not None and bl != prev:
            trans.append((ms, "%s->%s" % (prev, bl)))
        prev = bl
        if bl == 1 and (not lit or lit[-1] != cls):
            lit.append(cls)
    return lit, trans


def frames_sheet(sc, s, sub):
    """Contact sheet of the distinct frames, in order of first sight, each
    labelled with its first sample time and backlight."""
    first = {}
    for ms, bl, cls, idx in s.timeline():
        first.setdefault(idx, (ms, bl, cls))
    paths = {i: p for (i, c, p) in s.frames.values()}
    order = sorted(first, key=lambda i: first[i][0])
    out = os.path.join(sc.dir, "%s-frames.png" % sub)
    fq.contact_sheet([paths[i] for i in order], out, cols=4,
                     labels=["%03d %s %.0f ms bl=%s" % (i, first[i][2], first[i][0], first[i][1])
                             for i in order])
    return out


def splash_lit_span(s):
    """(first lit splash sample, first lit sample of the next picture), guest
    ms, or None: how long the user saw the splash, to one sample period."""
    t_lit = t_next = None
    for ms, bl, cls, idx in s.timeline():
        if t_lit is None:
            if bl == 1 and cls == "splash":
                t_lit = ms
        elif bl == 1 and cls != "splash":
            t_next = ms
            break
    return (t_lit, t_next) if t_lit is not None and t_next is not None else None


def check_hold_span(sc, a, s, what):
    """The splash was seen for HOLD_MS (to one sample period) and no longer
    than --hold-max-ms.  Returns the sampled span (ms) or None."""
    span = splash_lit_span(s)
    lit_ms = span[1] - span[0] if span else None
    # one sample period, plus SAMPLE_JITTER_MS: under host load a sample's
    # guest timestamp can be off by about a millisecond (two sdcorrupt runs
    # of the same image: the error screen at guest 4180.1 / 4180.8 ms, the
    # backlight first seen at 2180.7 / 2191.3 ms, i.e. 1989.5 ms sampled)
    sc.check(lit_ms is not None and lit_ms >= HOLD_MS - s.period_us / 1000.0 - SAMPLE_JITTER_MS,
             "the splash is lit for at least %d ms before the %s replaces it (sampled %s ms, "
             "one sample is %.0f ms, +-%d ms jitter)"
             % (HOLD_MS, what, "%.1f" % lit_ms if lit_ms is not None else None,
                s.period_us / 1000.0, SAMPLE_JITTER_MS))
    sc.check(lit_ms is not None and lit_ms <= a.hold_max_ms,
             "the splash is lit for at most %d ms (sampled %s ms)"
             % (a.hold_max_ms, "%.1f" % lit_ms if lit_ms is not None else None))
    return lit_ms


def check_splash(sc, a):
    """The boot as the user sees it, sampled every 10 ms of guest time: the
    image under test (its own screen and launcher), then the same image with
    frog2k's unpatched sf2000-screen for the timing reference."""
    base = C.need_frog2000_asd()
    kind = own_launcher_kind()
    if not os.path.isfile(FROG2K_SCREEN):
        raise C.Skip("precondition: no frog2k reference screen at %s (os/screen/build.sh "
                     "builds it)" % FROG2K_SCREEN)
    sc.log("image %s (%s), launcher: %s" % (base, kernel_desc(), kind))
    trees = [C.sd_tree(), C.debug_overlay(), C.rom_overlay()]
    m, s, ff = sampled_boot(sc, base, C.image(sc.name, trees), "image", FIRST_FRAME_ANY)
    lit_ln = m.find(SPLASH_LIT, since=0)
    hold = m.find(SPLASH_HOLD, since=0)
    start = m.find(LAUNCHER_START, since=0)
    own = m.find(LAUNCHER_SPLASH, since=0)
    alive = m.alive()
    m.close()
    lit, trans = lit_story(s)
    segs = s.segments()
    sheet = frames_sheet(sc, s, "image")
    classes = set(c for _, _, c, _ in s.timeline())
    splash_lit = [x for x in segs if x[2] == 1 and x[3] == "splash"]
    t_ff = int(ff.group(1))
    sc.log("lit sequence %s, backlight %s, frames %s" % (lit, trans, sheet))

    # Reference: frog2k's screen, everything else equal (a fresh card too:
    # the first boot writes the FAT dirty flag, so both runs see the same).
    ref = C.variant(sc.name + "-frog2k-screen", puts=[("/usr/sbin/sf2000-screen", FROG2K_SCREEN)])
    rm, rs, rff = sampled_boot(sc, ref, C.image(sc.name + "-ref", trees), "frog2k-screen",
                               FIRST_FRAME_ANY)
    rm.close()
    rlit, rtrans = lit_story(rs)
    rsheet = frames_sheet(sc, rs, "frog2k-screen")
    t_ref = int(rff.group(1))
    sc.log("reference (frog2k screen): lit sequence %s, backlight %s, first frame t_ms=%d, %s"
           % (rlit, rtrans, t_ref, rsheet))
    with open(os.path.join(sc.dir, "splash.txt"), "w") as f:
        f.write("first_frame_t_ms=%d\nreference_first_frame_t_ms=%d\ndelta_ms=%d\n"
                % (t_ff, t_ref, t_ff - t_ref))
        f.write("lit=%s\nbacklight=%s\nreference_lit=%s\nreference_backlight=%s\n"
                % (lit, trans, rlit, rtrans))
        f.write("splash_lit_ms=%s\n" % ["%.1f-%.1f" % (x[0], x[1]) for x in splash_lit])
        span = splash_lit_span(s)
        f.write("splash_seen_ms=%s\n" % ("%.1f" % (span[1] - span[0]) if span else None))
        f.write("hold=%s\nlauncher_start=%s\n" % (hold.text if hold else None,
                                                   start.text if start else None))

    sc.check(alive, "QEMU still running after the first frame")
    sc.check("console" not in classes, "no console frame in any sample (%s)" % sorted(classes))
    sc.check(lit_ln is not None, "sf2000-screen logged 'frog2000 splash lit'")
    sc.check([x for x in trans if x[1] == "1->0"] == [],
             "the backlight never goes off once lit (%s)" % trans)
    sc.check(len(trans) == 1 and trans[0][1] == "0->1",
             "exactly one backlight switch-on (%s)" % trans)
    sc.check(lit[:1] == ["splash"],
             "the first lit picture is exactly the Frog2000 splash (lit sequence %s)" % lit)
    sc.check(lit == ["splash", "picture"],
             "lit: the splash, then the %s's picture; never black, magenta, console or an "
             "error (%s)" % (kind, lit))
    sc.check(len(splash_lit) == 1,
             "the splash is lit in one piece, no flicker (%s ms)"
             % ["%.1f-%.1f" % (x[0], x[1]) for x in splash_lit])
    # The classifier is not blind: frog2k's screen shows its console lit.
    sc.check("console" in rlit, "check self-test: with frog2k's screen the sampler sees the lit "
             "console (%s)" % rlit)
    seen = None
    if kind == "launcher":
        seen = check_hold_span(sc, a, s, "launcher's first frame")
        sc.check(hold is not None, "the launcher held its first frame for the splash (%s)"
                 % (hold.text if hold else "no splash-hold marker"))
        lit_t = int(hold.group(1)) if hold else None
        sc.check(lit_t is not None and t_ff >= lit_t + HOLD_MS,
                 "first frame t_ms=%d >= splash lit t_ms=%s + %d" % (t_ff, lit_t, HOLD_MS))
        sc.check(lit_t is not None and t_ff <= lit_t + HOLD_MS + a.present_slack_ms,
                 "first frame t_ms=%d no later than lit + %d + %d ms (the hold waits only for "
                 "what start-up did not cover)" % (t_ff, HOLD_MS, a.present_slack_ms))
        sc.check(len(m.find_all(SPLASH_HOLD, since=0)) == 1, "one splash hold per boot")
        sc.check(own is not None and own.group(2) == "screen" and
                 hold is not None and hold.group(3) == "screen",
                 "the launcher presented the splash itself as its first frame and held to the "
                 "screen's lit time (%s; %s)" % (own.text if own else "no launcher splash marker",
                                                  hold.text if hold else None))
        # frog2k's screen writes no lit flag: the launcher's fallback lights
        # the splash itself and holds it from then (checked after the
        # image's own hold, so a missing hold reports as that)
        rspan = splash_lit_span(rs)
        sc.check(rlit[-2:] == ["splash", "picture"] and rspan is not None and
                 rspan[1] - rspan[0] >= HOLD_MS - rs.period_us / 1000.0 - SAMPLE_JITTER_MS,
                 "with frog2k's screen (no lit flag) the launcher lights the splash itself for "
                 "%d ms (%s, seen %s ms)" % (HOLD_MS, rlit, "%.0f" % (rspan[1] - rspan[0])
                                              if rspan else None))
        # both hold 2 s: this image from the screen's lit time, the
        # reference from the launcher's own (later) present
        allowed = a.slack_ms
    else:
        allowed = a.slack_ms
    sc.check(t_ff <= t_ref + allowed,
             "%s first frame t_ms=%d vs %d with frog2k's screen (%+d ms, allowed +%d)"
             % (kind, t_ff, t_ref, t_ff - t_ref, allowed))
    return ("splash lit %.0f-%.0f ms (seen %s ms), then the %s; first frame t_ms=%d (%+d ms vs "
            "frog2k's screen); %s; %s" % (splash_lit[0][0], splash_lit[0][1],
                                          "%.0f" % seen if seen is not None else "?", kind, t_ff,
                                          t_ff - t_ref, hold.text if hold else "no hold", sheet))


# ---- idle ---------------------------------------------------------------------

def rates(m, skip=1):
    """Rates from the placeholder's samples: sum(delta) / sum(dt) over the
    samples after the first `skip` (boot settling)."""
    samples, lines, timer = [], {}, []
    for x in m.find_all(r"frog2000: placeholder diag (sample|irq)=", since=0):
        s = re.search(PH_SAMPLE, x.text)
        if s:
            samples.append({"sample": int(s.group(1)), "t_ms": int(s.group(2)),
                            "dt_ms": int(s.group(3)), "ctxt": int(s.group(4)),
                            "ctxt_per_s": float(s.group(5)), "intr": int(s.group(6)),
                            "intr_per_s": float(s.group(7)), "idx": x.line.idx})
            continue
        q = re.search(PH_IRQ, x.text)
        if q and samples:
            name = " ".join(q.group(4).split()[2:]) or q.group(1)
            lines.setdefault(name, []).append((samples[-1]["sample"], int(q.group(2))))
            if q.group(4).rstrip().endswith("timer"):
                timer.append((samples[-1]["sample"], int(q.group(2)), float(q.group(3))))
    use = [x for x in samples if x["sample"] > skip]
    dt = sum(x["dt_ms"] for x in use) / 1000.0

    def rate(n):
        return round(n / dt, 2) if dt else None
    tim = [t for t in timer if t[0] > skip]
    return {"samples": len(samples), "window_s": round(dt, 1),
            "ctxt_per_s": rate(sum(x["ctxt"] for x in use)),
            "ctxt_per_s_max": max([x["ctxt_per_s"] for x in use], default=None),
            "intr_per_s": rate(sum(x["intr"] for x in use)),
            "timer_irq_per_s": rate(sum(t[1] for t in tim)),
            "timer_irq_per_s_max": max([t[2] for t in tim], default=None),
            "irq_lines_per_s": {k: rate(sum(d for smp, d in v if smp > skip))
                                for k, v in sorted(lines.items())},
            "raw": samples}


def check_idle(sc, a):
    real = a.launcher == "real"
    poll_patch = expect_poll_stop(a)
    asd = wrapped_launcher_variant(sc) if real else placeholder_variant(sc)
    sc.log("image %s (%s), %s launcher, %d s idle; patch 0001: %s"
           % (C.ASD, kernel_desc(), a.launcher, a.idle_s, "yes" if poll_patch else "no"))
    layers = [C.sd_tree(), C.debug_overlay(),
              test_overlay({"CaseFile.txt": "frog2000-case-ok\n", "diag": "1\n"})]
    if real:
        layers.append(C.rom_overlay())
    img = C.image(sc.name, layers)
    m = sc.machine(img, asd, env={"SF2000_TRACE_SDIO": "1"})
    m.start()
    C.wait_or_fail(m, C.M_INIT_LAUNCHER, C.BOOT_TIMEOUT)
    if real:
        C.wait_or_fail(m, WRAP_START, C.STEP_TIMEOUT, since=0)
        ff = C.wait_or_fail(m, LAUNCHER_FRAME, C.STEP_TIMEOUT, since=0)
    else:
        ff = C.wait_or_fail(m, PH_FRAME, C.STEP_TIMEOUT, since=0)
    t_ff = int(ff.group(1))
    want = t_ff + a.idle_s * 1000
    cap = max(900.0, a.idle_s * 15.0)        # host seconds; guest runs 0.1-1.2x wall
    end = time.monotonic() + cap
    last = None
    while True:
        i, x = m.wait_any([PH_SAMPLE, RESET, r"Kernel panic"], max(1.0, end - time.monotonic()))
        if i == 1:
            raise C.Fail("watchdog reset during the idle run: %s" % x.text)
        if i == 2:
            raise C.Fail("kernel panic: %s" % x.text)
        last = x
        if int(x.group(2)) >= want:
            break
    observed = (int(last.group(2)) - t_ff) / 1000.0
    rt = rates(m)
    diag = [x for x in rt["raw"] if x["sample"] >= 2]
    n13 = len([x for x in m.find_all(CMD13, since=diag[0]["idx"]) if x.line.idx <= diag[-1]["idx"]]) \
        if len(diag) >= 2 else None
    span = (diag[-1]["t_ms"] - diag[0]["t_ms"]) / 1000.0 if len(diag) >= 2 else 0
    n13_total = len(m.find_all(CMD13, since=0))
    alive = m.alive()
    wrap_exit = m.find(WRAP_EXIT, since=0) if real else None
    if real:
        m.screendump(os.path.join(sc.dir, "idle-end.png"))
    m.close()
    res = {k: v for k, v in rt.items() if k != "raw"}
    res.update(idle_s_observed=observed, first_frame_t_ms=t_ff,
               cmd13_window={"from_t_ms": diag[0]["t_ms"] if diag else None,
                             "to_t_ms": diag[-1]["t_ms"] if diag else None,
                             "count": n13, "per_s": round(n13 / span, 3) if span else None},
               cmd13_total=n13_total, patch_0001=poll_patch, image=C.ASD,
               launcher=a.launcher,
               samples=[{k: v for k, v in x.items() if k != "idx"} for x in rt["raw"]])
    with open(os.path.join(sc.dir, "rates.json"), "w") as f:
        json.dump(res, f, indent=1)
    sc.log("rates over %.1f s: ctxt/s %s (max %s), timer IRQ/s %s (max %s), intr/s %s, lines %s"
           % (rt["window_s"], rt["ctxt_per_s"], rt["ctxt_per_s_max"], rt["timer_irq_per_s"],
              rt["timer_irq_per_s_max"], rt["intr_per_s"], rt["irq_lines_per_s"]))
    sc.log("CMD13 %s in %.1f s after the second sample (%d in the whole run)" % (n13, span, n13_total))
    sc.check(observed >= a.idle_s, "%.1f s of guest time idle after the first frame" % observed)
    sc.check(alive, "QEMU still running (no watchdog reset with -no-reboot)")
    sc.check(m.find(RESET, since=0) is None, "no watchdog reset in the log")
    sc.check(n13 is not None and span > 0, "at least two rate samples after boot settled")
    if real:
        sc.check(wrap_exit is None, "the real launcher ran for the whole idle time (%s)"
                 % (wrap_exit.text if wrap_exit else "no wrap exit"))
    if poll_patch:
        sc.check(n13 == 0, "no SD card poll (CMD13) once the card attached (%d)" % n13)
    else:
        sc.check(n13 / span >= 0.5, "the MMC core's 1 Hz card poll is there without patch 0001 "
                 "(%.3f CMD13/s)" % (n13 / span))
    sc.check(rt["ctxt_per_s"] is not None and rt["timer_irq_per_s"] is not None,
             "context switch and timer interrupt rates measured")
    no_failures(sc, m)
    return ("%s launcher, %.0f s idle: %s ctxt/s, %s timer IRQ/s, %s intr/s; CMD13 %d in %.0f s (%.3f/s)"
            % (a.launcher, observed, rt["ctxt_per_s"], rt["timer_irq_per_s"], rt["intr_per_s"], n13, span,
               n13 / span))


# ---- noready --------------------------------------------------------------------

def check_noready(sc, a):
    asd = placeholder_variant(sc, puts=[("/usr/sbin/sf2000-screen",
                                         os.path.join(C.GUEST_BIN, "screen-noready"))])
    img = C.image(sc.name, [C.sd_tree(), C.debug_overlay(),
                            test_overlay({"CaseFile.txt": "frog2000-case-ok\n"})])
    m = sc.machine(img, asd)
    m.start()
    ex = C.wait_or_fail(m, r"frog2000: standin noready exiting .*t_ms=(\d+)", C.BOOT_TIMEOUT, since=0)
    i, ff = m.wait_any([PH_FRAME, r"Kernel panic", RESET], 600, since=0)
    sc.check(i == 0, "the launcher started (%s)" % ff.text)
    se = m.find(r"frog2000: init screen-exit t_ms=(\d+)(.*)", since=0)
    to = m.find(r"frog2000: init screen-timeout", since=0)
    t_x, t_l = int(ex.group(1)), int(ff.group(1))
    sc.log("stand-in exited at t_ms=%d (%s); placeholder first frame t_ms=%d" % (t_x, ex.text, t_l))
    sc.check(se is not None and "wdt=disarmed" in se.text,
             "frog2000-init saw the early exit and disarmed WDT0 (%s)" % (se.text if se else None))
    sc.check(to is None, "no 30 s screen timeout was needed")
    sc.check(t_l - t_x < 5000, "launcher first frame %d ms after the screen's exit (< 5000)" % (t_l - t_x))
    waited = m.gsleep(30.0, wall_cap=1800)
    sc.check(m.alive() and m.find(RESET, since=0) is None,
             "no watchdog reset in %.1f s of guest time after the first frame" % waited)
    m.close()
    no_failures(sc, m)
    return ("screen exited at t_ms=%d with WDT0 armed; launcher %d ms later; no reset in %.0f s"
            % (t_x, t_l - t_x, waited))


# ---- sdfail ---------------------------------------------------------------------

def sd_fail_line(sc, m, timeout):
    """frog2000-init's SD error line: (match, t_ms, why, ms from the disk's
    listing to the error)."""
    i, err = m.wait_any([SD_FAILED, r"Kernel panic", RESET, FIRST_FRAME_ANY], timeout)
    sc.check(i == 0, "frog2000-init reported the failed SD mount (%s)" % err.text)
    start = m.find(r"frog2000: init start t_ms=(\d+)", since=0)
    t_err, why, listed = int(err.group(6)), err.group(4), err.group(5)
    after = None
    if start is not None and listed is not None and int(listed) >= 0:
        # disk_listed_ms counts from frog2000-init's t_start, taken right
        # after its "start" marker (same millisecond or the next)
        after = t_err - int(start.group(1)) - int(listed)
    return err, t_err, why, after


def check_sd_timing(sc, a, t_err, why, after):
    """A card whose disk is listed but holds no mountable FAT: init gives
    up SD_LISTED_GRACE_MS (1 s) after the listing, long before the 10 s
    no-card deadline."""
    sc.check(why == "unreadable", "the error says why=unreadable (the disk was listed): %s" % why)
    sc.check(after is not None and 1000 <= after <= 1000 + a.grace_slack_ms,
             "init gave up %s ms after the disk appeared in /proc/partitions (1000..%d)"
             % (after, 1000 + a.grace_slack_ms))
    sc.check(t_err <= a.sd_error_by_ms, "init error at t_ms=%d (<= %d; the 10 s deadline is for "
             "a card that never appears)" % (t_err, a.sd_error_by_ms))


def check_sdfail(sc, a):
    flag = os.path.join(sc.dir, "frog2000-debug")
    with open(flag, "w") as f:
        f.write("frog2000 test image: markers on from boot\n")
    asd = placeholder_variant(sc, puts=[("/etc/frog2000-debug", flag)])
    img = C.scratch("img", "blank.img")
    os.makedirs(os.path.dirname(img), exist_ok=True)
    with open(img, "wb") as f:
        f.truncate(64 << 20)           # no partition table, no file system
    m = sc.machine(img, asd)
    m.start()
    err, t_err, why, after = sd_fail_line(sc, m, C.BOOT_TIMEOUT)
    # (wait_or_fail would stop at the init error line, which is expected here)
    i, ff = m.wait_any([PH_FRAME, r"Kernel panic", RESET], C.STEP_TIMEOUT, since=0)
    sc.check(i == 0, "the placeholder started (%s)" % ff.text)
    sc.check(ff.group(3) == "FAILED", "the placeholder starts with sd=%s (/run/frog2000-sd-failed)"
             % ff.group(3))
    m.gsleep(0.5)
    shot = m.screendump("sd-failed.png", freeze=True)
    on, gpio = backlight(m)
    sc.check(on, "backlight on (GPIO_R_OUT=0x%08x)" % (gpio or 0))
    blk = len(m.find_all(r"Can't open blockdev", since=0))
    m.close()
    sc.log("'Can't open blockdev' lines: %d; %s" % (blk, err.text))
    sc.check(blk == 0, "frog2000-init never mounts a device /proc/partitions does not list (%d "
             "'Can't open blockdev' lines)" % blk)
    check_sd_timing(sc, a, t_err, why, after)
    return ("init error at t_ms=%d (%s ms after the disk was listed, why=%s), placeholder "
            "sd=FAILED at t_ms=%s; %s" % (t_err, after, why, ff.group(1), shot))


# ---- sdcorrupt ------------------------------------------------------------------

def corrupt_card(path, how):
    """A card the user might really insert: an MBR with one FAT32 partition
    (type 0x0c) whose volume is unusable.
      bootsector  a Frog2000 card whose partition boot sector was overwritten
                  (zeros: no BPB), the FATs and files still there
      exfat       the partition holds an exFAT boot sector ("EXFAT   "), as
                  a card formatted on a PC above 32 GB would
      blank       no partition table and no file system at all"""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if how == "blank":
        with open(path, "wb") as f:
            f.truncate(64 << 20)
        return path
    src = C.image(os.path.splitext(os.path.basename(path))[0] + "-src",
                  [C.sd_tree(), C.debug_overlay(), C.rom_overlay()])
    if os.path.exists(path):
        os.unlink(path)
    os.rename(src, path)          # (mkimg's image is sparse: keep it so)
    off = fq.image_offset(path)
    if not off:
        raise C.Fail("mkimg made no MBR partition (%s)" % path)
    with open(path, "r+b") as f:
        f.seek(off)
        if how == "bootsector":
            f.write(b"\0" * 512)
        else:
            bs = bytearray(512)
            bs[0:3] = b"\xeb\x76\x90"
            bs[3:11] = b"EXFAT   "
            bs[510:512] = b"\x55\xaa"
            f.write(bytes(bs))
    return path


def check_sdcorrupt(sc, a):
    """The image's own screen and launcher on an unusable card, sampled: the
    splash while frog2000-init waits, then the launcher's "SD card not
    readable" screen, at the time the systems screen would have come."""
    base = C.need_frog2000_asd()
    kind = own_launcher_kind()
    flag = os.path.join(sc.dir, "frog2000-debug")
    os.makedirs(sc.dir, exist_ok=True)
    with open(flag, "w") as f:
        f.write("frog2000 test image: markers on from boot\n")
    # markers on without the card (it cannot be read); nothing else changes
    asd = C.variant(sc.name, puts=[("/etc/frog2000-debug", flag)])
    img = corrupt_card(C.scratch("img", "%s-%s.img" % (sc.name, a.card)), a.card)
    sc.log("image %s (%s), launcher: %s, card: %s" % (base, kernel_desc(), kind, a.card))
    # (the real launcher prints no markers without the card's frog2000-debug)
    m, s, t_pic = sampled_boot(sc, asd, img, a.card, None, after_ms=600)
    launched = m.find(C.M_INIT_LAUNCHER, since=0)
    err = m.find(SD_FAILED, since=0)
    start = m.find(r"frog2000: init start t_ms=(\d+)", since=0)
    on, gpio = backlight(m)
    shot = m.screendump("sd-error.png", freeze=True)
    alive = m.alive()
    m.close()
    lit, trans = lit_story(s)
    sheet = frames_sheet(sc, s, a.card)
    sc.log("lit sequence %s, backlight %s, frames %s" % (lit, trans, sheet))
    sc.check(err is not None, "frog2000-init reported the failed SD mount (%s)"
             % (err.text if err else None))
    t_err, why, listed = int(err.group(6)), err.group(4), err.group(5)
    after = (t_err - int(start.group(1)) - int(listed)
             if start is not None and listed is not None and int(listed) >= 0 else None)
    sc.log("%s; %s; first lit picture after the splash at %.1f ms of guest time"
           % (err.text, launched.text if launched else "no launcher marker", t_pic))
    sc.check(alive, "QEMU still running")
    check_sd_timing(sc, a, t_err, why, after)
    sc.check(on, "backlight on (GPIO_R_OUT=0x%08x)" % (gpio or 0))
    sc.check(not [x for x in trans if x[1] == "1->0"] and len(trans) == 1,
             "one backlight switch-on, never off (%s)" % trans)
    sc.check(lit == ["splash", "picture"],
             "lit: the splash, then the %s's error screen; no dark or console wait (%s)"
             % (kind, lit))
    seen = check_hold_span(sc, a, s, "%s's error screen" % kind) if kind == "launcher" else None
    sc.check(t_pic <= a.sd_screen_by_ms, "the %s's error screen lit at %.0f ms of guest time "
             "(<= %d)" % (kind, t_pic, a.sd_screen_by_ms))
    return ("card %s: init error t_ms=%d (%s ms after the listing, why=%s), splash lit %s ms, %s "
            "error screen at %.0f ms; %s %s" % (a.card, t_err, after, why,
                                                "%.0f" % seen if seen is not None else "?", kind,
                                                t_pic, shot, sheet))


# ---- sdlate, sdnocard ----------------------------------------------------------

SD_MOUNTED = r"frog2000: init sd-mounted t_ms=(\d+) dev=(\S+) after_ms=(\d+)"
INIT_BUILD = os.path.join(os.path.dirname(fq.TOOLS), "init", "build-init.sh")
INIT_SRC = os.path.join(os.path.dirname(fq.TOOLS), "init", "frog2000-init.c")


def image_file(path):
    """Bytes of an initramfs file of the image under test."""
    import tempfile
    base = C.need_frog2000_asd()
    with tempfile.TemporaryDirectory(dir=C.TEST_OUT) as t:
        r = subprocess.run(["python3", os.path.join(fq.TOOLS, "asdvariant.py"), "extract", base, t],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
        p = os.path.join(t, path.lstrip("/"))
        if r.returncode != 0 or not os.path.isfile(p):
            raise C.Fail("cannot read the image's %s: %s" % (path, r.stdout.strip()))
        with open(p, "rb") as f:
            return f.read()


def build_init(sc, name, *cflags):
    out = os.path.join(sc.dir, name)
    r = subprocess.run([INIT_BUILD, out] + list(cflags), env=dict(os.environ, OUT=C.OUT),
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
    if r.returncode != 0:
        raise C.Fail("init/build-init.sh %s failed: %s" % (" ".join(cflags), r.stdout[-2000:]))
    return out


def late_card_init(sc, a, hide_ms):
    """The image's frog2000-init rebuilt with FROG2000_TEST_SD_HIDE_MS (the card
    is not listed for hide_ms): first the same source without it must give
    the image's /init byte for byte, so the test build is the shipped init
    plus only the hook.  --image-init: the image's /init is already such a
    build (mutations.sh)."""
    os.makedirs(sc.dir, exist_ok=True)
    if a.image_init:
        sc.log("the image's own /init (--image-init: built with FROG2000_TEST_SD_HIDE_MS)")
        return []
    ctl = build_init(sc, "frog2000-init-control")
    with open(ctl, "rb") as f:
        same = f.read() == image_file("/init")
    sc.check(same, "init/frog2000-init.c rebuilds the image's /init byte for byte (else the "
             "image and the source are from different revisions)")
    if not same:
        raise C.Fail("the image's /init is not init/frog2000-init.c")
    hide = build_init(sc, "frog2000-init-sdhide", "-DFROG2000_TEST_SD_HIDE_MS=%du" % hide_ms)
    sc.log("frog2000-init with FROG2000_TEST_SD_HIDE_MS=%d: %s" % (hide_ms, hide))
    return [("/init", hide)]


def late_card_boot(sc, a, hide_ms):
    flag = os.path.join(sc.dir, "frog2000-debug")
    puts = late_card_init(sc, a, hide_ms)
    with open(flag, "w") as f:
        f.write("frog2000 test image: markers on from boot\n")
    asd = placeholder_variant(sc, puts=puts + [("/etc/frog2000-debug", flag)])
    img = C.image(sc.name, [C.sd_tree(), C.debug_overlay(),
                            test_overlay({"CaseFile.txt": "frog2000-case-ok\n"})])
    m = sc.machine(img, asd)
    m.start()
    i, r = m.wait_any([SD_MOUNTED, SD_FAILED, r"Kernel panic", RESET],
                      C.BOOT_TIMEOUT + 2 * hide_ms / 1000.0, since=0)
    j, ff = m.wait_any([PH_FRAME, r"Kernel panic", RESET], C.STEP_TIMEOUT, since=0)
    start = m.find(r"frog2000: init start t_ms=(\d+)", since=0)
    return m, i, r, j, ff, start


def check_sdlate(sc, a):
    """A card that the MMC core attaches only a.hide_ms after init's first
    SD attempt (a slow card, simulated in frog2000-init's test build since
    QEMU's card always attaches at once): init keeps waiting and mounts it,
    without the 1 s "listed but unreadable" grace cutting in early."""
    hide = a.hide_ms
    m, i, r, j, ff, start = late_card_boot(sc, a, hide)
    alive = m.alive()
    m.close()
    sc.check(i == 0, "frog2000-init mounted the card (%s)" % (r.text if r else None))
    dev, after = r.group(2), int(r.group(3))
    sc.check(dev == "/dev/mmcblk0p1", "from /dev/mmcblk0p1 (%s)" % dev)
    sc.check(hide <= after <= hide + a.grace_slack_ms,
             "init mounted it %d ms after its start (%d..%d: as soon as the card was listed)"
             % (after, hide, hide + a.grace_slack_ms))
    sc.check(m.find(SD_FAILED, since=0) is None, "no 'sd mount failed' line")
    sc.check(j == 0 and ff.group(3) == "OK", "the placeholder started with sd=%s"
             % (ff.group(3) if j == 0 else ff.text))
    sc.check(alive, "QEMU still running")
    no_failures(sc, m, [RESET])
    return "card listed after %d ms: mounted at after_ms=%d, placeholder sd=OK" % (hide, after)


def check_sdnocard(sc, a):
    """A card the MMC core never attaches: init waits the full 10 s
    (SD_DEADLINE_MS, for slow card init), then reports why=no-card and the
    launcher starts with sd=FAILED."""
    m, i, r, j, ff, start = late_card_boot(sc, a, a.hide_ms)
    on, gpio = backlight(m)
    alive = m.alive()
    m.close()
    sc.check(i == 1, "frog2000-init reported the failed SD mount (%s)" % (r.text if r else None))
    t_err, why, listed = int(r.group(6)), r.group(4), r.group(5)
    gave_up = t_err - int(start.group(1)) if start else None
    sc.check(why == "no-card" and listed == "-1",
             "why=no-card, disk_listed_ms=-1 (%s, %s)" % (why, listed))
    sc.check(gave_up is not None and 10000 <= gave_up <= 10000 + a.grace_slack_ms,
             "init gave up %s ms after its start (10000..%d: the no-card deadline)"
             % (gave_up, 10000 + a.grace_slack_ms))
    sc.check(j == 0 and ff.group(3) == "FAILED", "the placeholder started with sd=%s"
             % (ff.group(3) if j == 0 else ff.text))
    sc.check(on, "backlight on (GPIO_R_OUT=0x%08x)" % (gpio or 0))
    sc.check(alive, "QEMU still running")
    return "no card listed: init gave up %s ms after its start, why=%s; placeholder sd=FAILED" % (
        gave_up, why)


# ---- exit5 ----------------------------------------------------------------------

def check_exit5(sc, a):
    # frog2k's unpatched screen switches the backlight off when it exits
    # (backlight_set(0)); Frog2000's own leaves it lit after the splash, which
    # would hide an error screen drawn without init's backlight_on().  With
    # this screen the backlight is off when the launcher fails, as after a
    # panel hand-off that never lit the splash on the device, so only
    # frog2000-init can have turned it on (mutations.sh m12).
    own = a.screen == "own"
    if not own and not os.path.isfile(FROG2K_SCREEN):
        raise C.Skip("precondition: no frog2k reference screen at %s (os/screen/build.sh "
                     "builds it; it leaves the backlight off at exit)" % FROG2K_SCREEN)
    asd = placeholder_variant(sc, puts=[] if own else
                              [("/usr/sbin/sf2000-screen", FROG2K_SCREEN)])
    img = C.image(sc.name, [C.sd_tree(), C.debug_overlay(),
                            test_overlay({"CaseFile.txt": "frog2000-case-ok\n", "exitcode": "1\n",
                                          "exitearly": "1\n"})])
    m = sc.machine(img, asd)
    m.start()
    i, es = m.wait_any([r"frog2000: init error-screen t_ms=(\d+)", r"Kernel panic", RESET],
                       C.BOOT_TIMEOUT + 60)
    sc.check(i == 0, "frog2000-init drew its error screen (%s)" % es.text)
    m.gsleep(3.0)
    shot = m.screendump("error-screen.png", freeze=True)
    on, gpio = backlight(m)
    launches = m.find_all(r"frog2000: init launcher t_ms=", since=0)
    exits = m.find_all(PH_EXIT, since=0)
    stopped = m.find(r"frog2000: init error launcher stopped .*", since=0)
    lit_ln = m.find(SPLASH_LIT, since=0)
    ncol, top, share = colours(shot)
    alive = m.alive()
    m.close()
    span = int(exits[-1].group(4)) - int(exits[0].group(4)) if exits else None
    sc.log("launches %d, placeholder exits %d over %s ms; %s" % (len(launches), len(exits), span,
                                                                 stopped.text if stopped else None))
    sc.check(len(launches) == 5 and len(exits) == 5,
             "5 launches, 5 exits, then no relaunch (%d, %d; 3 s later)" % (len(launches), len(exits)))
    sc.check(stopped is not None and "backlight=on" in stopped.text,
             "frog2000-init's 'launcher stopped' error line")
    sc.check(on, "backlight on (GPIO_R_OUT=0x%08x, R05 low)" % (gpio or 0))
    red = top[0] > 100 and top[1] < 40 and top[2] < 40
    sc.check(red and share > 0.5 and ncol >= 2,
             "red error screen with text (dominant #%02x%02x%02x %.0f%%, %d colours)"
             % (top + (100 * share, ncol)))
    sc.check(alive, "QEMU still running")
    held = ""
    if own:
        # printk times of the screen's lit line and init's error line
        d = (stopped.guest - lit_ln.guest) * 1000.0 \
            if stopped is not None and lit_ln is not None and stopped.guest and lit_ln.guest \
            else None
        sc.check(d is not None and d >= HOLD_MS,
                 "init's error screen %s ms after the splash was lit (>= %d: init's splash hold)"
                 % ("%.0f" % d if d is not None else None, HOLD_MS))
        held = ", %s ms after the splash was lit" % ("%.0f" % d if d is not None else "?")
    return "5 exits in %s ms -> error screen%s, backlight on, no relaunch; %s" % (span, held, shot)


# ---- relaunch -------------------------------------------------------------------

STANDIN = os.path.join(C.OUT, "launcher", "guest", "standin")


def check_relaunch(sc, a):
    """The splash hold is once per boot: not on a return from a game, not
    when frog2000-init starts a new launcher after the old one died."""
    base = C.need_frog2000_asd()
    if own_launcher_kind() != "launcher":
        raise C.Skip("the image under test carries the placeholder, not the real launcher")
    if not os.path.isfile(STANDIN):
        raise C.Skip("precondition: no stand-in player at %s (launcher/build.sh)" % STANDIN)
    o = C.overlay("relaunch")
    C.put(o, "system/cores/frog2000-gambatte", src=STANDIN, mode=0o755)
    for key in ("ok0", "crashlauncher"):
        C.put(o, "rom/gb/%s.gb" % key, data=("Frog2000 test ROM %s\n" % key) * 64)
    img = C.image(sc.name, [C.sd_tree(), C.debug_overlay(), o])
    m = sc.machine(img, base)
    m.start()
    ff = C.wait_or_fail(m, LAUNCHER_FRAME, C.BOOT_TIMEOUT, since=0)
    C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=0)
    hold = m.find(SPLASH_HOLD, since=0)
    st0 = m.find(LAUNCHER_START, since=0)
    t_ff = int(ff.group(1))
    sc.check(hold is not None and t_ff >= int(hold.group(1)) + HOLD_MS,
             "boot: the first frame (t_ms=%d) waited for the splash hold (%s)"
             % (t_ff, hold.text if hold else "no splash-hold marker"))
    start_ff = t_ff - int(st0.group(1)) if st0 else None
    sc.log("boot: launcher start %s, first frame t_ms=%d (%s ms after its start), %s"
           % (st0.text if st0 else None, t_ff, start_ff, hold.text if hold else None))

    # a game and back: no hold
    C.launch(sc, m, "gb", "ok0")
    ex = C.wait_or_fail(m, r"frog2000: player exit status=(\d+)", C.STEP_TIMEOUT)
    back = C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=ex.line.idx)
    ret_ms = (back.guest - ex.guest) * 1000.0 if back.guest and ex.guest else None
    sc.log("game quit: %s -> %s, %s ms" % (ex.text, back.text, ret_ms))
    sc.check(ex.group(1) == "0", "the stand-in game exited with status 0 (%s)" % ex.text)
    sc.check(back.group(3) == "ok0", "back on the same game (%s)" % back.text)
    sc.check(ret_ms is not None and ret_ms <= a.return_max_ms,
             "back on the list %s ms after the game quit (<= %d: not delayed)"
             % ("%.0f" % ret_ms if ret_ms is not None else None, a.return_max_ms))
    sc.check(len(m.find_all(SPLASH_HOLD, since=0)) == 1, "no splash hold on the return")
    m.gsleep(0.3)
    m.screendump("back-on-list.png", freeze=True)

    # a player that kills the launcher: frog2000-init starts a new one
    mk = m.mark()
    m.press("down")
    C.wait_or_fail(m, r'frog2000: screen=games sys=gb sel=\d+ key="crashlauncher"', C.STEP_TIMEOUT,
                   since=mk)
    mk = m.mark()
    m.press("a")
    C.wait_or_fail(m, C.M_LAUNCH, C.STEP_TIMEOUT, since=mk)
    i, lx = m.wait_any([r"frog2000: init launcher-exit t_ms=(\d+) run=1 signal=9",
                        r"frog2000: init launcher-exit .*"] + C.FAIL_PATTERNS, C.STEP_TIMEOUT, since=mk)
    sc.check(i == 0, "the launcher was killed, frog2000-init saw it (%s)" % lx.text)
    run2 = C.wait_or_fail(m, r"frog2000: init launcher t_ms=(\d+) pid=\d+ run=2", C.STEP_TIMEOUT,
                          since=mk)
    # (the vfork child runs first: the new launcher's start marker can come
    # before frog2000-init's "launcher ... run=2" line, so look from the exit)
    st = C.wait_or_fail(m, LAUNCHER_START, C.STEP_TIMEOUT, since=lx.line.idx)
    ff2 = C.wait_or_fail(m, LAUNCHER_FRAME, C.STEP_TIMEOUT, since=st.line.idx)
    C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=ff2.line.idx)
    m.gsleep(0.3)
    shot = m.screendump("relaunched.png", freeze=True)
    on, gpio = backlight(m)
    holds = m.find_all(SPLASH_HOLD, since=0)
    alive = m.alive()
    m.close()
    re_ms = int(ff2.group(1)) - int(st.group(1))
    sc.log("relaunch: %s, %s -> %s: %d ms" % (run2.text, st.text, ff2.text, re_ms))
    with open(os.path.join(sc.dir, "relaunch.txt"), "w") as f:
        f.write("boot_first_frame_t_ms=%d\nboot_start_to_first_frame_ms=%s\nboot_hold=%s\n"
                % (t_ff, start_ff, hold.text if hold else None))
        f.write("game_quit_to_list_ms=%s\nrelaunch_start_to_first_frame_ms=%d\nholds=%d\n"
                % ("%.1f" % ret_ms if ret_ms is not None else None, re_ms, len(holds)))
    sc.check(re_ms <= a.relaunch_max_ms,
             "the relaunched launcher's first frame %d ms after its start (<= %d: no splash hold)"
             % (re_ms, a.relaunch_max_ms))
    sc.check(len(holds) == 1, "one splash hold in the whole run (%d)" % len(holds))
    sc.check(on, "backlight on after the relaunch (GPIO_R_OUT=0x%08x)" % (gpio or 0))
    sc.check(alive, "QEMU still running")
    no_failures(sc, m, [RESET])
    return ("boot first frame t_ms=%d (hold %s); game quit -> list in %s ms; relaunch start -> "
            "first frame %d ms, no hold; %s" % (t_ff, hold.group(2) + " ms" if hold else "?",
                                                "%.0f" % ret_ms if ret_ms is not None else "?",
                                                re_ms, shot))


# ---- nolit: the splash without the screen's lit flag ---------------------------

def build_screen_mutant(sc, name, sed):
    """Frog2000's sf2000-screen with one sed change (os/screen/build.sh
    FROG2000_SCREEN_SED), in the scenario directory."""
    out = os.path.join(sc.dir, name)
    os.makedirs(sc.dir, exist_ok=True)
    r = subprocess.run([SCREEN_BUILD, out], env=dict(os.environ, OUT=C.OUT, FROG2000_SCREEN_SED=sed),
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
    if r.returncode != 0 or not os.path.isfile(out):
        raise C.Fail("os/screen/build.sh (FROG2000_SCREEN_SED=%s) failed: %s"
                     % (sed, r.stdout[-2000:]))
    return out


def pull_bootlog(sc, img, sub):
    dest = os.path.join(sc.dir, sub, "frog2000-boot.log")
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    if os.path.exists(dest):
        os.unlink(dest)
    if not fq.exists(img, BOOTLOG_PATH):
        return None, dest
    fq.pull(img, BOOTLOG_PATH, dest)
    with open(dest, "rb") as f:
        return f.read(), dest


def check_nolit(sc, a):
    """The hold does not depend on the screen's lit flag: (noflag) Frog2000's
    screen built to write its flag elsewhere (it still lights the splash);
    (unlit) the same without switching the backlight on (the splash is on
    the scanout, dark: the lit detection never fired); (noscreen) a screen
    that exits after 1 s without ever starting the display (screen-noready):
    markers and boot log only, QEMU shows nothing without the screen's
    display hand-off (nor would a panel).  Every time the launcher presents
    the splash itself, lights it, holds it 2 s from then and says so in the
    boot log -- except with no hand-off at all (noscreen: no lit flag and
    frog2000-init's record says the screen never became ready), where nothing
    the launcher presents reaches the panel: no splash, no hold, the menu at
    once, and the boot log says so."""
    base = C.need_frog2000_asd()
    if own_launcher_kind() != "launcher":
        raise C.Skip("the image under test carries the placeholder, not the real launcher")
    C.need_guest_bins()
    runs = [("noflag", build_screen_mutant(sc, "screen-noflag", NOFLAG_SED),
             "the screen lit the splash but wrote no lit flag"),
            ("unlit", build_screen_mutant(sc, "screen-unlit", UNLIT_SED),
             "the screen put the splash on the scanout but neither lit it nor wrote the flag"),
            ("noscreen", os.path.join(C.GUEST_BIN, "screen-noready"),
             "the screen never started the display (exits after 1 s without ready)")]
    out = []
    for sub, scr, what in runs:
        asd = C.variant(sc.name + "-" + sub, puts=[("/usr/sbin/sf2000-screen", scr)])
        img = C.image(sc.name + "-" + sub, [C.sd_tree(), C.debug_overlay(), bootlog_overlay(),
                                                    C.rom_overlay()])
        sc.log("[%s] %s" % (sub, what))
        m, s, ff = sampled_boot(sc, asd, img, sub, LAUNCHER_FRAME)
        own = m.find(LAUNCHER_SPLASH, since=0)
        hold = m.find(SPLASH_HOLD, since=0)
        lit_ln = m.find(SPLASH_LIT, since=0)
        none_ln = m.find(r"frog2000: launcher splash none: the screen did not start the display", since=0)
        lst = m.find(LAUNCHER_START, since=0)
        bl = C.wait_or_fail(m, BOOTLOG, C.STEP_TIMEOUT + 30, since=0)
        alive = m.alive()
        m.close()
        lit, trans = lit_story(s)
        sheet = frames_sheet(sc, s, sub)
        span = splash_lit_span(s)
        seen = span[1] - span[0] if span else None
        segs = [x for x in s.segments() if x[2] == 1 and x[3] == "splash"]
        t_ff = int(ff.group(1))
        t_own = int(own.group(1)) if own else None
        log, logp = pull_bootlog(sc, img, sub)
        text = log.decode("utf-8", "replace") if log else ""
        sc.log("[%s] lit %s, backlight %s, splash seen %s ms, %s; %s; first frame t_ms=%d; %s"
               % (sub, lit, trans, "%.0f" % seen if seen is not None else None,
                  own.text if own else None, hold.text if hold else None, t_ff, sheet))
        sc.check(alive, "[%s] QEMU still running" % sub)
        # (the unlit mutant still logs the line; only the stand-in never does)
        sc.check((lit_ln is not None) == (sub != "noscreen"),
                 "[%s] the screen logged 'frog2000 splash lit': %s" % (sub, lit_ln is not None))
        sc.check(len(trans) == 1 and trans[0][1] == "0->1",
                 "[%s] exactly one backlight switch-on, never off (%s)" % (sub, trans))
        if sub == "noscreen":
            t_ls = int(lst.group(1)) if lst else None
            sc.check(own is None and hold is None and none_ln is not None,
                     "[noscreen] no hand-off: no launcher splash, no hold, marker 'splash none' "
                     "(%s; %s; %s)" % (own.text if own else None, hold.text if hold else None,
                                       none_ln.text if none_ln else None))
            sc.check(t_ls is not None and t_ff - t_ls <= a.relaunch_max_ms,
                     "[noscreen] the menu at once: first frame t_ms=%d, %s ms after the launcher "
                     "start (at most %d)" % (t_ff, t_ff - t_ls if t_ls else None, a.relaunch_max_ms))
            sc.check("fallback=no splash, no hold: the screen did not start the display" in text and
                     "lit_us_at_screen_stop=missing" in text and "\nscreen=ready" not in text,
                     "[noscreen] the boot log says why there was no splash (%s)" % logp)
            out.append("noscreen: no splash, no hold, first frame t_ms=%d" % t_ff)
            continue
        sc.check(own is not None and own.group(2) == "launcher" and
                 hold is not None and hold.group(3) == "launcher",
                 "[%s] the launcher lit the splash itself and held to its own time (%s; %s)"
                 % (sub, own.text if own else None, hold.text if hold else None))
        if sub == "unlit":
            # The sampler's timestamps and the guest's CLOCK_MONOTONIC differ
            # by an offset that varies by about 40 ms between runs (the
            # integration verifier: 'picture frame 002' at
            # 2020..2077 ms), so the backlight time is not compared with the
            # launcher's t_ms directly: the sampled backlight-to-menu time
            # must equal the guest's splash-to-first-frame time (each in its
            # own clock), to 15 ms.  A backlight switched on by anything
            # earlier than the launcher's splash makes the sampled span
            # longer by that much.
            ok = bool(trans and t_own and span)
            if ok:
                bl_span = span[1] - trans[0][0]
                guest_span = t_ff - (t_own - 1)
                ok = abs(bl_span - guest_span) <= 15
            sc.check(ok, "[unlit] the backlight came on with the launcher's splash (%s, menu "
                     "lit at %s; splash t_ms=%s, first frame t_ms=%s: sampled %s ms vs guest %s ms, "
                     "+-15)" % (trans, span[1] if span else None, t_own, t_ff,
                                "%.1f" % (span[1] - trans[0][0]) if trans and span else None,
                                t_ff - (t_own - 1) if t_own else None))
        sc.check(lit == ["splash", "picture"],
                 "[%s] lit: the splash, then the launcher's picture; no dark hold (%s)"
                 % (sub, lit))
        sc.check(len(segs) == 1, "[%s] the splash is lit in one piece (%s)"
                 % (sub, ["%.1f-%.1f" % (x[0], x[1]) for x in segs]))
        sc.check(seen is not None and HOLD_MS - s.period_us / 1000.0 - SAMPLE_JITTER_MS <= seen <= a.nolit_max_ms,
                 "[%s] the splash is seen %d..%d ms (sampled %s ms)"
                 % (sub, HOLD_MS, a.nolit_max_ms, "%.0f" % seen if seen is not None else None))
        sc.check(t_own is not None and t_own + HOLD_MS <= t_ff <= t_own + HOLD_MS + a.present_slack_ms,
                 "[%s] first frame t_ms=%d = the launcher's splash t_ms=%s + %d .. + %d"
                 % (sub, t_ff, t_own, HOLD_MS, HOLD_MS + a.present_slack_ms))
        sc.check("lit_by=launcher (fallback" in text and
                 "fallback=launcher drew and lit the splash" in text and
                 "lit_us_at_screen_stop=missing" in text,
                 "[%s] the boot log names the fallback (%s)" % (sub, logp))
        sc.check("\nscreen=ready" in text,
                 "[%s] the boot log has frog2000-init's view of the screen (%s)"
                 % (sub, [ln for ln in text.splitlines() if ln.startswith("screen=")]))
        out.append("%s: splash seen %s ms, first frame t_ms=%d" % (sub, "%.0f" % seen if seen else "?",
                                                                    t_ff))
    return "; ".join(out)


# ---- bootlog: /system/frog2000-boot.log on debug cards ---------------------------

def kv(text):
    """key=value pairs of the boot log (every space-separated token)."""
    d = {}
    for ln in text.splitlines():
        for tok in ln.split():
            if "=" in tok:
                k, v = tok.split("=", 1)
                d.setdefault(k, v)
    return d


def file_sectors(img, path):
    """Absolute sectors (512 B) of a file's clusters on the card image
    (FAT32 BPB + mshowfat)."""
    off = fq.image_offset(img)
    with open(img, "rb") as f:
        f.seek(off)
        bs = f.read(512)
    bps = int.from_bytes(bs[11:13], "little")
    spc = bs[13]
    rsv = int.from_bytes(bs[14:16], "little")
    nfat = bs[16]
    fatsz = int.from_bytes(bs[22:24], "little") or int.from_bytes(bs[36:40], "little")
    rootents = int.from_bytes(bs[17:19], "little")
    data = rsv + nfat * fatsz + (rootents * 32 + bps - 1) // bps
    r = fq.mtools(["mshowfat", "-i", fq.mspec(img), "::" + path])
    secs = set()
    for lo, hi in re.findall(r"<(\d+)-(\d+)>", r.stdout):
        for c in range(int(lo), int(hi) + 1):
            first = off // 512 + data + (c - 2) * spc
            secs.update(range(first, first + spc))
    return secs


def sectors_differ(a, b):
    """Sectors (512 B) that differ between two images of the same size."""
    out = []
    with open(a, "rb") as fa, open(b, "rb") as fb:
        sec = 0
        while True:
            x, y = fa.read(1 << 20), fb.read(1 << 20)
            if not x and not y:
                break
            if x != y:
                for i in range(0, max(len(x), len(y)), 512):
                    if x[i:i + 512] != y[i:i + 512]:
                        out.append(sec + i // 512)
            sec += (1 << 20) // 512
    return out


def sd_writes(m, img):
    size = os.path.getsize(img)
    return [a if a < size // 512 else a // 512
            for a in (int(x.group(2), 16) for x in m.find_all(SD_WRITE, since=0))]


def bootlog_overlay():
    d = C.overlay("bootlog-placeholder")
    C.put(d, "system/frog2000-boot.log", src=BOOTLOG_PLACEHOLDER)
    return d


def bootlog_card(sc, name, flag=True, placeholder=True):
    """A card like the release card (base tree, the pre-allocated log, ROMs),
    with or without /system/frog2000-debug; placeholder=False: the log
    removed (a card from before it was shipped, or deleted since)."""
    trees = [C.sd_tree()] + ([C.debug_overlay()] if flag else []) + \
        ([bootlog_overlay()] if placeholder else []) + [C.rom_overlay()]
    img = C.image(sc.name + "-" + name, trees)
    if not placeholder and fq.exists(img, BOOTLOG_PATH):
        fq.mtools(["mdel", "-i", fq.mspec(img), "::" + BOOTLOG_PATH])
    return img


def check_bootlog(sc, a):
    """The boot log: the card ships it pre-allocated (8192 bytes) and the
    launcher only ever rewrites it in place.  Never written without
    /system/frog2000-debug (the file unchanged, the boot's only write the FAT
    dirty flag); never created (flag, no file: no file, one write); with
    both, written once 10 s after the first menu frame with the boot's
    stage times (equal to the markers), the battery and the screen's
    journal, every write in the log's own data sectors; a second boot
    likewise; a power cut after any block write of the log leaves a card
    that fsck finds clean and the next boot writes the log again (cut
    sweep, the blkdebug method of s12 midwrite)."""
    import s12_powercut as P
    base = C.need_frog2000_asd()
    if own_launcher_kind() != "launcher":
        raise C.Skip("the image under test carries the placeholder, not the real launcher")
    with open(BOOTLOG_PLACEHOLDER, "rb") as f:
        placeholder = f.read()
    sc.check(len(placeholder) == BOOTLOG_BYTES and placeholder.rstrip().endswith(b"--- end ---")
             and placeholder.endswith(b" \n") and placeholder.count(b"\n") < 40,
             "os/frog2000-boot.log (the shipped placeholder) is %d bytes of text (%d)"
             % (BOOTLOG_BYTES, len(placeholder)))
    wait_s = 5.0 + HOLD_MS / 1000.0 + BOOTLOG_DELAY_S + 3.0

    # 1. no flag (a release card): the placeholder stays as it is
    img0 = bootlog_card(sc, "noflag", flag=False)
    m = sc.machine(img0, base, sub="noflag", env=SDIO_TRACE)
    m.start()
    waited = m.gsleep(wait_s, wall_cap=900)
    w0 = sd_writes(m, img0)
    alive = m.alive()
    m.close()
    log0, _ = pull_bootlog(sc, img0, "noflag")
    sc.check(alive, "[noflag] QEMU alive after %.0f s of guest time" % waited)
    sc.check(log0 == placeholder, "[noflag] %s unchanged without /system/frog2000-debug" % BOOTLOG_PATH)
    sc.check(len(w0) == 1, "[noflag] %.0f s: one SD write (the FAT dirty flag), nothing else (%s)"
             % (waited, w0))

    # 1b. flag, no pre-allocated file: the launcher does not create it
    imgn = bootlog_card(sc, "nofile", placeholder=False)
    m = sc.machine(imgn, base, sub="nofile", env=SDIO_TRACE)
    m.start()
    C.wait_or_fail(m, LAUNCHER_FRAME, C.BOOT_TIMEOUT, since=0)
    sk = C.wait_or_fail(m, BOOTLOG_ANY, C.STEP_TIMEOUT + 30, since=0)
    m.gsleep(1.0)
    wn = sd_writes(m, imgn)
    m.close()
    sc.check("skipped (no pre-allocated file" in sk.text and not fq.exists(imgn, BOOTLOG_PATH),
             "[nofile] flag but no file: not created (%s)" % sk.text)
    sc.check(len(wn) == 1, "[nofile] one SD write (the FAT dirty flag), nothing else (%s)" % wn)
    os.unlink(imgn)

    # 2. flag, boot 1: the log's content
    img = bootlog_card(sc, "flag")
    secs = file_sectors(img, BOOTLOG_PATH)
    m = sc.machine(img, base, sub="boot1", env=SDIO_TRACE)
    m.start()
    ff = C.wait_or_fail(m, LAUNCHER_FRAME, C.BOOT_TIMEOUT, since=0)
    bl = C.wait_or_fail(m, BOOTLOG, C.STEP_TIMEOUT + 30, since=0)
    marks = {k: m.find(p, since=0) for k, p in (
        ("start", r"frog2000: init start t_ms=(\d+)"),
        ("sd", r"frog2000: init sd-mounted t_ms=(\d+) dev=(\S+)"),
        ("ready", r"frog2000: init screen-ready t_ms=(\d+)"),
        ("launcher", r"frog2000: init launcher t_ms=(\d+) pid=\d+ run=1"),
        ("lstart", LAUNCHER_START), ("own", LAUNCHER_SPLASH), ("hold", SPLASH_HOLD))}
    m.gsleep(0.5)
    w1 = sd_writes(m, img)
    m.close()
    log, logp = pull_bootlog(sc, img, "boot1")
    text = log.decode("utf-8", "replace") if log else ""
    d = kv(text)
    sc.log("[boot1] %s; boot log %s (%d bytes)" % (bl.text, logp, len(log or b"")))

    def num(k):
        try:
            return int(d.get(k))
        except (TypeError, ValueError):
            return None

    def mt(k, g=1):
        x = marks.get(k)
        return int(x.group(g)) if x else None

    sc.check(log is not None and len(log) == BOOTLOG_BYTES and log != placeholder,
             "[boot1] the log was written, %d bytes (%s)" % (BOOTLOG_BYTES, len(log) if log else None))
    sc.check(file_sectors(img, BOOTLOG_PATH) == secs and len([x for x in w1 if x not in secs]) == 1,
             "[boot1] same clusters as shipped; every SD write but the dirty flag's in the log's "
             "data sectors (%s)" % w1)
    sc.check("--- end ---" in text and text.rstrip().endswith("--- end ---") and text.endswith(" \n")
             and text.count("\n") < 200,
             "[boot1] complete text, then space padding and one final newline")
    dt = (bl.guest - ff.guest) if bl.guest and ff.guest else None
    sc.check(dt is not None and BOOTLOG_DELAY_S - 0.05 <= dt <= BOOTLOG_DELAY_S + 0.5,
             "[boot1] written %s s after the first menu frame (%.0f s)"
             % ("%.2f" % dt if dt is not None else None, BOOTLOG_DELAY_S))
    exp = [("init_start_ms", mt("start")), ("sd_ms", mt("sd")), ("screen_ms", mt("ready")),
           ("launcher_spawn_ms", mt("launcher")), ("launcher_start_ms", mt("lstart")),
           ("splash_lit_ms", mt("hold")), ("splash_present_ms", mt("own")),
           ("first_frame_ms", int(ff.group(1)))]
    # (init writes its record just before it spawns the launcher; its
    # marker follows the vfork: up to 20 ms later)
    bad = [(k, num(k), v) for k, v in exp if v is None or num(k) is None or
           not (-20 if k == "launcher_spawn_ms" else -1) <= num(k) - v <= 1]
    sc.check(not bad, "[boot1] stage times equal the markers (+-1 ms) %s%s"
             % ([k for k, _ in exp], ": %s" % bad if bad else ""))
    lit_us = d.get("lit_us_at_screen_stop", "")
    sc.check(lit_us.isdigit() and abs(int(lit_us) // 1000 - (mt("hold") or -9)) <= 1,
             "[boot1] the screen's lit flag as init saw it (%s us)" % lit_us)
    sc.check(d.get("sd") == marks["sd"].group(2) if marks["sd"] else False,
             "[boot1] sd=%s" % d.get("sd"))
    sc.check(d.get("screen") == "ready" and d.get("lit_by") == "sf2000-screen" and
             d.get("fallback") == "none",
             "[boot1] screen=ready, lit_by=sf2000-screen, fallback=none (%s, %s, %s)"
             % (d.get("screen"), d.get("lit_by"), d.get("fallback")))
    he, ls_ = num("hold_end_ms"), num("splash_lit_ms")
    sc.check(he is not None and ls_ is not None and abs(he - ls_ - HOLD_MS) <= 1 and
             num("splash_seen_ms") is not None and num("splash_seen_ms") >= HOLD_MS,
             "[boot1] hold_end = lit + %d, splash_seen_ms=%s" % (HOLD_MS, d.get("splash_seen_ms")))
    seed = [ln for ln in text.splitlines() if ln.startswith("seed raw=")]
    now = [ln for ln in text.splitlines() if " now raw=" in ln or ln.startswith("now raw=")]
    sc.check(seed and now and "valid=1" in now[0],
             "[boot1] battery: seed and current state (%s | %s)" % (seed[:1], now[:1]))
    sc.check(re.search(r"^screen-panel-init-us=\d+$", text, re.M) is not None and
             re.search(r"^screen-rgb-ready-us=\d+$", text, re.M) is not None,
             "[boot1] the screen's journal marks (panel init, RGB ready)")
    sc.check(re.search(r"^cp0_count=\d+ mono_us=\d+ cp0_hz=\d+ count_at_linux_start=-?\d+ "
                       r"pre_linux_ms_lower_bound=-?\d+$", text, re.M)
             is not None, "[boot1] the CP0 Count line")

    # 3. boot 2 on the same card: only the log's data sectors change
    after1 = os.path.join(sc.dir, "after-boot1.img")
    shutil.copyfile(img, after1)
    m = sc.machine(img, base, sub="boot2", env=SDIO_TRACE)
    m.start()
    C.wait_or_fail(m, LAUNCHER_FRAME, C.BOOT_TIMEOUT, since=0)
    C.wait_or_fail(m, BOOTLOG, C.STEP_TIMEOUT + 30, since=0)
    m.gsleep(0.5)
    w2 = sd_writes(m, img)
    m.close()
    diff = sectors_differ(after1, img)
    os.unlink(after1)
    log2, _ = pull_bootlog(sc, img, "boot2")
    sc.log("[boot2] SD writes at %s; sectors changed %s; log clusters' sectors %d"
           % (w2, diff[:16], len(secs)))
    sc.check(w2 and all(x in secs for x in w2),
             "[boot2] every SD write starts inside the log's own data sectors (%s)" % w2)
    sc.check(diff and all(x in secs for x in diff),
             "[boot2] the card changed only in the log's data sectors (%d sectors)" % len(diff))
    sc.check(log2 is not None and len(log2) == BOOTLOG_BYTES and log2 != log,
             "[boot2] the log was rewritten in place (same size, new content)")
    rc, fout = fq.fsck(img, sc.dir)
    bad = [ln for ln in fout.splitlines() if re.search(r"lost|Reclaimed|differ but|frog2000-boot", ln)
           and "differences between boot sector" not in ln]
    sc.check(not bad, "[boot2] fsck.vfat -n: nothing about the log, no lost clusters (%s)" % bad)

    # 4. power cut after the k-th block-layer write (k = 0, 1, ...) of the
    # log's boot (the card after boot 2: dirty flag already set, so every
    # write of the next boot is the log's), until a run in which no write
    # was dropped.  blkdebug drops every write after the k-th without
    # telling the guest: a cut as the card sees it.  The board model
    # traces each DMA write with its block-layer result (sdio-dma-write
    # ... blk=-5: dropped).  It hands the log's 16-sector write to the
    # block layer as one request, so a tear inside it is not modelled;
    # on a real card it could only mix two boots' text in the log's own
    # sectors.
    DMA = r"sf2000: sdio-dma-write lba=(\d+) sectors=(\d+) .* blk=(-?\d+)"
    d = os.path.join(sc.dir, "cut")
    os.makedirs(d, exist_ok=True)
    cutbase = P.copy_card(img, os.path.join(d, "base.img"))
    os.unlink(img)
    rows, k, done = [], -1, False
    while not done and k < 40:
        k += 1
        ki = P.copy_card(cutbase, os.path.join(d, "k%02d.img" % k))
        rules = P.blkdebug_rules(os.path.join(d, "k%02d.blkdebug" % k), k)
        m = sc.machine("blkdebug:%s:%s" % (rules, ki), base, sub="cut-k%02d" % k, env=SDIO_TRACE)
        m.start()
        C.wait_or_fail(m, LAUNCHER_FRAME, C.BOOT_TIMEOUT, since=0)
        b1 = C.wait_or_fail(m, BOOTLOG_ANY, C.STEP_TIMEOUT + 30, since=0)
        m.gsleep(0.5)
        dma = [(int(x.group(1)), int(x.group(2)), int(x.group(3))) for x in m.find_all(DMA, since=0)]
        P.cut(m)
        dropped = [x for x in dma if x[2] != 0]
        done = bool(dma) and not dropped
        lc, _ = pull_bootlog(sc, ki, "cut-k%02d-cut" % k)
        ltxt = lc.decode("utf-8", "replace") if lc else ""
        state = ("unchanged" if lc == log2 else
                 "new" if lc is not None and len(lc) == BOOTLOG_BYTES and
                 ltxt.rstrip().endswith("--- end ---") else "damaged")
        P.fsck_clean(sc, ki, d, "k%02d" % k)
        m = sc.machine(ki, base, sub="cut-k%02d-reboot" % k, env=SDIO_TRACE)
        m.start()
        C.wait_or_fail(m, LAUNCHER_FRAME, C.BOOT_TIMEOUT, since=0)
        b2 = C.wait_or_fail(m, BOOTLOG_ANY, C.STEP_TIMEOUT + 30, since=0)
        m.gsleep(0.5)
        err = m.find(r"frog2000: init error|Kernel panic|FAT-fs|Filesystem has been set read-only", since=0)
        P.cut(m)
        P.fsck_clean(sc, ki, d, "k%02d-after" % k)
        lg, _ = pull_bootlog(sc, ki, "cut-k%02d" % k)
        rows.append("k=%2d cut run: %s; writes %s; log on the card: %s; reboot: %s%s; log %s bytes"
                    % (k, b1.text, ["lba %d x%d blk=%d" % x for x in dma], state, b2.text,
                       " ERR %s" % err.text if err else "", len(lg) if lg else None))
        sc.log(rows[-1])
        sc.check(state == ("new" if done else "unchanged") if len(dma) == 1 else state != "damaged",
                 "[cut k=%d] the log on the card is the old or the new one, whole (%s)" % (k, state))
        sc.check(err is None and "written" in b2.text and lg is not None and len(lg) == BOOTLOG_BYTES
                 and "--- end ---" in lg.decode("utf-8", "replace"),
                 "[cut k=%d] fsck clean; the next boot mounts read-write and rewrites the log" % k)
        os.unlink(ki)
    os.unlink(cutbase)
    with open(os.path.join(d, "cuts.txt"), "w") as f:
        f.write("\n".join(rows) + "\n")
    sc.check(done and k >= 1, "[cut] %d cut point(s), then a run with no write dropped" % k)
    return ("no flag: placeholder unchanged, 1 write; flag, no file: not created; flag: %d-byte log "
            "%.1f s after the first frame, times = markers; boot 2: %d write(s), all in the log's "
            "sectors; %d cut point(s), all fsck clean and rewritten on the next boot; %s"
            % (BOOTLOG_BYTES, dt or -1, len(w2), k, logp))


# ---- kfault ---------------------------------------------------------------------

KF_CASES = ("store0", "load0", "call0", "kseg2", "kseg3", "handler", "uaccess", "koops")
KF = r"frog2000: kfault (.*)$"


def strlen_addr():
    p = sidecar("System.map", "the kernel oops check needs the address of strlen")
    for line in open(p):
        x = line.split()
        if len(x) >= 3 and x[2] == "strlen":
            return x[0]
    raise C.Fail("no strlen in %s" % p)


def check_kfault(sc, a):
    C.need_frog2000_asd()
    C.need_guest_bins()
    addr = strlen_addr()
    asd = C.variant(sc.name, puts=[("/usr/bin/frog2000-launcher", os.path.join(C.GUEST_BIN, "kfault"))])
    img = C.image(sc.name, [C.sd_tree(), C.debug_overlay(), test_overlay({"kfault-strlen": addr + "\n"})])
    sc.log("image %s (%s), kfault as the launcher, strlen at 0x%s" % (C.ASD, kernel_desc(), addr))
    m = sc.machine(img, asd)
    m.start()
    C.wait_or_fail(m, r"frog2000: kfault start", C.BOOT_TIMEOUT, since=0)
    seen, t_last, done = 0, time.monotonic(), None
    while True:
        ls = m.find_all(KF, since=0)
        done = next((x for x in ls if x.group(1).startswith("done ")), None)
        if done or not m.alive():
            break
        if len(ls) != seen:
            seen, t_last = len(ls), time.monotonic()
        elif time.monotonic() - t_last > a.stall_s:
            raise C.Fail("no kfault progress for %.0f s of host time after: %s (a freeze?)"
                         % (a.stall_s, ls[-1].text if ls else "start"))
        time.sleep(1)
    sc.check(done is not None, "kfault finished (%s)" % (done.text if done else "QEMU exited"))
    m.gsleep(3.0)
    ls = m.find_all(KF, since=0)
    cases = {}
    for x in ls:
        c = re.match(r"case=(\w+) (.*)$", x.group(1))
        if c:
            cases[c.group(1)] = c.group(2)
    for c in KF_CASES:
        sc.check(c in cases and " ok=1 " in cases[c] + " ", "case %s: %s" % (c, cases.get(c)))
    kv = dict(re.findall(r"(\w+)=(\S+)", done.group(1)))
    sc.check(kv.get("pass") == str(len(KF_CASES)) and kv.get("fail") == "0"
             and kv.get("oops_ok") == "1" and kv.get("alive") == "1", "summary %s" % done.text)
    epc = next((x.text for x in ls if x.group(1).startswith("koops-epc ")), None)
    sc.log("oops: %s" % epc)
    launches = len(m.find_all(r"frog2000: init launcher t_ms=", since=0))
    sc.check(launches == 1, "kfault ran once: frog2000-init never relaunched it (%d)" % launches)
    sc.check(m.find(r"Kernel panic", since=0) is None, "no kernel panic")
    sc.check(m.alive() and m.find(RESET, since=0) is None, "QEMU still running, no watchdog reset")
    m.close()
    return "%d/%d cases; %s" % (len(KF_CASES), len(KF_CASES), epc)


# ---- stray ----------------------------------------------------------------------
def check_stray(sc, a):
    C.need_frog2000_asd()
    C.need_guest_bins()
    asd = C.variant(sc.name, puts=[("/usr/bin/frog2000-launcher", os.path.join(C.GUEST_BIN, "stray"))])
    img = C.image(sc.name, [C.sd_tree(), C.debug_overlay()])
    sc.log("image %s (%s), stray as the launcher" % (C.ASD, kernel_desc()))
    m = sc.machine(img, asd)
    m.start()
    ready = C.wait_or_fail(m, r"frog2000-test: stray ready mb=(\d+) aim=(\d)", C.BOOT_TIMEOUT, since=0)
    sc.check(ready.group(2) == "1", "the page 0x00401000 belongs to the test (%s)" % ready.text)
    # QEMU takes interrupts between two blocks of code only, the console between any two instructions
    m.hmp("one-insn-per-tb on")
    C.wait_or_fail(m, r"frog2000-test: stray worked", 300, since=0)
    m.hmp("one-insn-per-tb off")
    done = C.wait_or_fail(m, r"frog2000-test: stray done mb=(\d+) aim=1 calls=(\d+) wrong=(\d+)", 120, since=0)
    for x in m.find_all(r"frog2000-test: stray at=.*$", since=0):
        sc.log(x.text)
    sc.check(int(done.group(1)) >= 80 and int(done.group(2)) >= 10000, "enough memory and calls (%s)" % done.text)
    sc.check(done.group(3) == "0", "no word changed by somebody else (wrong=%s)" % done.group(3))
    m.close()
    return done.text


CHECKS = {"boot": check_boot, "idle": check_idle, "noready": check_noready,
          "sdfail": check_sdfail, "exit5": check_exit5, "kfault": check_kfault,
          "splash": check_splash, "sdcorrupt": check_sdcorrupt, "sdlate": check_sdlate,
          "sdnocard": check_sdnocard, "relaunch": check_relaunch, "nolit": check_nolit,
          "bootlog": check_bootlog, "stray": check_stray}

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("check", choices=sorted(CHECKS))
    ap.add_argument("--name", default=None)
    ap.add_argument("--idle-s", type=int, default=180)
    ap.add_argument("--stall-s", type=float, default=240.0)
    ap.add_argument("--expect-poll-stop", choices=["auto", "yes", "no"], default="auto")
    ap.add_argument("--launcher", choices=["placeholder", "real"], default="placeholder")
    # splash: the first frame may come at most this much later than with
    # frog2k's unpatched screen
    ap.add_argument("--slack-ms", type=int, default=5)
    # splash, sdcorrupt: the splash hold (2000 ms) as seen, at most this long;
    # splash: the first frame at most this long after lit + 2000 ms
    ap.add_argument("--hold-max-ms", type=int, default=2150)
    # nolit: the splash lit by the launcher (it holds from its own present,
    # after the screen lit it): seen at most this long
    ap.add_argument("--nolit-max-ms", type=int, default=2400)
    ap.add_argument("--present-slack-ms", type=int, default=40)
    # relaunch: no hold when returning from a game or on a relaunch
    ap.add_argument("--return-max-ms", type=int, default=250)
    ap.add_argument("--relaunch-max-ms", type=int, default=300)
    # exit5: frog2k's screen (backlight off at exit) or the image's own
    ap.add_argument("--screen", choices=["frog2k", "own"], default="frog2k")
    # sdfail, sdcorrupt
    ap.add_argument("--card", choices=["bootsector", "exfat", "blank"], default="bootsector")
    ap.add_argument("--grace-slack-ms", type=int, default=150)
    ap.add_argument("--sd-error-by-ms", type=int, default=3000)
    ap.add_argument("--sd-screen-by-ms", type=int, default=4500)
    # sdlate, sdnocard: how long frog2000-init's test build hides the card
    # (sdnocard: longer than the 10 s deadline); --image-init: the image's
    # /init already is such a build (mutations.sh)
    ap.add_argument("--hide-ms", type=int, default=None)
    ap.add_argument("--image-init", action="store_true")
    a = ap.parse_args()
    if a.hide_ms is None:
        a.hide_ms = 60000 if a.check == "sdnocard" else 3000
    if a.name is None:
        a.name = "os-" + a.check + ("-" + a.card if a.check == "sdcorrupt" else "")
    C.Scenario(a.name, "OS check: " + a.check).run(
        lambda sc: CHECKS[a.check](sc, a))
