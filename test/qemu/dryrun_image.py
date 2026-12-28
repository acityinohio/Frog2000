#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build a dry-run boot image: Frog2000 userspace on the stock frog2k kernel.

Until the image lane's $OUT/os/bisrv.asd exists, the scenarios that need
only frog2000-init and a launcher (1, 9, 10) can be exercised on a copy of
the stock frog2k ASD whose initramfs gets
    /init                     = $OUT/os/bin/frog2000-init
    /usr/bin/frog2000-launcher  = $OUT/os/bin/frog2000-placeholder
(sf2000-js2300 and sf2000-frontend are dropped to make room; the stock
sf2000-screen and kernel stay).  This checks the harness and frog2000-init's
user-space logic, not the Frog2000 kernel.

  dryrun_image.py [OUT.asd]     default $OUT/test/asd/dryrun-frog2000-on-stock.asd
  FROG2000_ASD=$(dryrun_image.py) python3 s01_boot.py
Prints the image path.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(C.TEST_OUT, "asd", "dryrun-frog2000-on-stock.asd")
    init = os.path.join(C.OUT, "os/bin/frog2000-init")
    ph = os.path.join(C.OUT, "os/bin/frog2000-placeholder")
    for p in (fq.STOCK_ASD, init, ph):
        if not os.path.isfile(p):
            sys.exit("dryrun_image: missing %s" % p)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    fq.asd_variant(fq.STOCK_ASD, out, puts=[("/init", init), ("/usr/bin/frog2000-launcher", ph)],
                   rms=["/usr/bin/sf2000-js2300", "/usr/bin/sf2000-frontend"])
    print(out)


if __name__ == "__main__":
    main()
