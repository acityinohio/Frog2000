#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Kernel probe: are signals delivered to static-PIE processes?

The frog2k NOMMU kernel treats a return as "to userspace" (and handles
pending signals) only when EPC lies in 0x84000000-0x87ffffff
(arch/mips/include/asm/ptrace.h user_mode(), arch/mips/kernel/entry.S);
static-PIE programs are loaded wherever vm_mmap puts them
(fs/binfmt_elf_nommu.c).  This boots a copy of the image with
/usr/bin/frog2000-launcher replaced by test/guest/sigprobe, which
reports its own text address and whether alarm(1)'s SIGALRM handler ran,
then starts children that ignore SIGTERM and checks whether SIGKILL ends
them.  It informs scenario 10 (frog2000-init's SIGKILL fallback) and the
player's alarm()-based hang watchdog and fault handler.

  probe_signals.py [--asd BOOT_IMAGE]   (default: the Frog2000 image)
Prints PASS when every process got its signals, FAIL otherwise, with the
addresses.  Artefacts: $OUT/test/probe-signals/
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402


def body(sc, asd):
    base = asd or C.need_frog2000_asd()
    C.need_guest_bins()
    v = C.variant("probe-signals", puts=[("/usr/bin/frog2000-launcher", os.path.join(C.GUEST_BIN, "sigprobe"))],
                  base=base)
    sc.log("base %s -> %s" % (base, v))
    img = C.image("probe-signals", [C.sd_tree(), C.debug_overlay()])
    m = sc.machine(img, v)
    m.start()
    s = C.wait_or_fail(m, r"frog2000-test: sigprobe self pid=(\d+) text=(\S+) window=(\d) alarm=(\d) eintr=(\d+)",
                       C.BOOT_TIMEOUT + 60)
    sc.log(s.text)
    m.wait(r"frog2000-test: sigprobe done", 120)
    kids = m.find_all(r"frog2000-test: sigprobe child pid=(\d+) text=(\S+) window=(\d)", since=0)
    res = m.find_all(r"frog2000-test: sigprobe child=(\d+) pid=(\d+) sigterm_ignored killed_by_sigkill=(\d)", since=0)
    # Guest markers reach the UART twice (console and kmsg): one per pid.
    kids = list({k.group(1): k for k in reversed(kids)}.values())[::-1]
    res = list({r.group(2): r for r in reversed(res)}.values())[::-1]
    for k in kids:
        sc.log(k.text)
    for r in res:
        sc.log(r.text)
    m.close()
    rows = ["self text=%s window=%s alarm=%s" % (s.group(2), s.group(3), s.group(4))]
    rows += ["child pid=%s text=%s window=%s killed=%s" % (k.group(1), k.group(2), k.group(3),
                                                         next((r.group(3) for r in res if r.group(2) == k.group(1)), "?"))
             for k in kids]
    summary = "; ".join(rows)
    with open(os.path.join(sc.dir, "signals.txt"), "w") as f:
        f.write("\n".join(rows) + "\n")
    ok = s.group(4) == "1" and res and all(r.group(3) == "1" for r in res)
    if not ok:
        raise C.Fail("signals not delivered: " + summary)
    return summary


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--asd")
    ap.add_argument("--name", default="probe-signals")
    a = ap.parse_args()
    C.Scenario(a.name, "kernel signal delivery vs load address").run(lambda sc: body(sc, a.asd))
