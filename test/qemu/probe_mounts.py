#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Probe: the SD mount that frog2000-init makes (docs/design.md §3.2 step 3).

The boot image under test is copied with /usr/bin/frog2000-launcher replaced
by the placeholder launcher (test/placeholder, built into
$OUT/test/bin), which reports the /mnt/sd line of /proc/mounts and opens
/test/CaseFile.txt under three other spellings.  Everything else (kernel,
frog2000-init, device nodes, sf2000-screen) is the image's own, so this
checks the product's mount, not the placeholder.
PASS when /mnt/sd is vfat from /dev/mmcblk0p1 with noatime, lazytime,
dirsync, utf8 and shortname=mixed, and all three case variants open.

  probe_mounts.py [--name NAME]      (mutations.sh runs it on init mutants)
Artefacts: $OUT/test/<name>/ (default probe-mounts)
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402

MOUNTS = (r"frog2000: placeholder mounts dev=(\S+) type=(\S+) noatime=(\d) lazytime=(\d) "
          r"dirsync=(\d) utf8=(\d) shortname_mixed=(\d) opts=(\S+)")
CASE = r"frog2000: placeholder case result=(\d+)/3"


def placeholder_bin():
    """test/placeholder built by test/guest/build.sh."""
    C.need_guest_bins()
    return os.path.join(C.GUEST_BIN, "frog2000-placeholder")


def body(sc):
    C.need_frog2000_asd()
    asd = C.variant(sc.name + "-placeholder",
                    puts=[("/usr/bin/frog2000-launcher", placeholder_bin())])
    o = C.overlay(sc.name)
    C.put(o, "test/CaseFile.txt", data="frog2000-case lookup probe\n")   # placeholder checks this prefix
    img = C.image(sc.name, [C.sd_tree(), C.debug_overlay(), o])
    m = sc.machine(img, asd)
    m.start()
    C.wait_or_fail(m, C.M_INIT_LAUNCHER, C.BOOT_TIMEOUT)
    mm = C.wait_or_fail(m, MOUNTS, C.STEP_TIMEOUT, since=0)
    case = C.wait_or_fail(m, CASE, C.STEP_TIMEOUT, since=0)
    m.close()
    dev, typ, noatime, lazy, dirsync, utf8, mixed, opts = mm.groups()
    sc.log("mount: dev=%s type=%s opts=%s" % (dev, typ, opts))
    sc.check(typ == "vfat", "SD mounted as vfat (%s)" % typ)
    sc.check(dev == "/dev/mmcblk0p1", "from the first partition (%s)" % dev)
    for name, v in (("noatime", noatime), ("lazytime", lazy), ("dirsync", dirsync),
                    ("utf8", utf8), ("shortname=mixed", mixed)):
        sc.check(v == "1", "%s in /proc/mounts" % name)
    sc.check(case.group(1) == "3", "case-insensitive opens %s/3" % case.group(1))
    return "vfat %s %s; case-insensitive 3/3" % (dev, opts)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--name", default="probe-mounts")
    a = ap.parse_args()
    C.Scenario(a.name, "SD mount flags of the image under test").run(body)
