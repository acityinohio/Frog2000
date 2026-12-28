#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Probe: bios/ slot counts when Linux writes the boot image name.

tools/mksd.sh models how many FAT directory slots each writer puts
in bios/ (the stock bootloader locks up on 4n or 4n+1, docs/design.md §2).  This
checks the Linux row of that model with a real Linux vfat driver: the
image's kernel, SD mounted by frog2000-init with shortname=mixed (the Linux
default).  The launcher is replaced by test/guest/fatnames, which
writes /probe-lower/bisrv.asd and /probe-upper/BISRV.ASD; after QMP quit
tools/fatprobe.py counts the raw slots offline.
PASS when the upper-case name gives 3 slots (safe) and the lower-case one
4 (the unsafe case mksd refuses), as modelled.
Artefacts: $OUT/test/probe-fatnames/
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402


def body(sc):
    C.need_frog2000_asd()
    C.need_guest_bins()
    asd = C.variant("probe-fatnames", puts=[("/usr/bin/frog2000-launcher",
                                             os.path.join(C.GUEST_BIN, "fatnames"))])
    img = C.image("probe-fatnames", [C.sd_tree(), C.debug_overlay()])
    m = sc.machine(img, asd)
    m.start()
    d = C.wait_or_fail(m, r"frog2000-test: fatnames done lower=(-?\d+) upper=(-?\d+)", C.BOOT_TIMEOUT)
    sc.check(d.group(1) == "0" and d.group(2) == "0", "guest wrote both files (%s)" % d.text)
    m.gsleep(1.0)
    m.close()
    r = subprocess.run(["python3", os.path.join(fq.TOOLS, "fatprobe.py"), img,
                        "/probe-lower", "/probe-upper"], capture_output=True, text=True)
    with open(os.path.join(sc.dir, "fatprobe.txt"), "w") as f:
        f.write(r.stdout + r.stderr)
    lines = {ln.split()[0]: ln for ln in r.stdout.splitlines() if ln.startswith("/")}
    for ln in lines.values():
        sc.log(ln)
    low, up = lines.get("/probe-lower", ""), lines.get("/probe-upper", "")
    sc.check("slots=3 " in up and "safe=yes" in up, "Linux vfat writes BISRV.ASD as 3 slots (%s)" % up)
    sc.check("slots=4 " in low and "safe=NO" in low,
             "Linux vfat writes bisrv.asd as 4 slots, the 4n case mksd refuses (%s)" % low)
    return "Linux vfat: BISRV.ASD 3 slots (safe), bisrv.asd 4 slots (unsafe), as mksd models"


if __name__ == "__main__":
    C.Scenario("probe-fatnames", "bios/ slots written by Linux vfat").run(body)
