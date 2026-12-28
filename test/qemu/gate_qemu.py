#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Gates for the QEMU battery-raw patch (docs/design.md §3.4).

  gate_qemu.py identity   default behaviour unchanged: the stock frog2k
                          home -> DOWN -> UP sequence (selftest.py) on the
                          original (.orig) and the patched binary gives
                          pixel-identical screendumps at the same points.
  gate_qemu.py battery    a guest program (test/guest/adcprobe, run
                          by frog2k's frogbench-run through the browser's
                          auto_launch hook) reads KSEG1 0xB8818400 dout
                          (bits 23:16): 200 with no property; with
                          -M sf2000,battery-raw=180 it reads 180 at boot and
                          175 after QMP qom-set /machine battery-raw 175.
                          Also records the ADC reg0 int_st/ack behaviour and
                          the Linux-vfat bios/ entry probe.
  gate_qemu.py battery --qemu BIN   (used by the mutation check with the
                          original binary: must FAIL)
Artefacts: $OUT/test/gate-qemu-identity/, $OUT/test/gate-qemu-battery/.
"""
import argparse
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402
import selftest  # noqa: E402

FROGBENCH_RUN_FRG2K = os.path.join(fq.WORK, "frogbench/out/device/frogbench-run")


def identity(sc, args):
    if not os.path.isfile(fq.STOCK_ASD):
        raise C.Skip("no stock frog2k ASD at %s" % fq.STOCK_ASD)
    if not os.path.isfile(fq.QEMU_ORIG):
        raise C.Fail("no original binary %s (run tools/qemu-sf2000/build.sh)" % fq.QEMU_ORIG)
    a = selftest.run_sequence(sc, fq.QEMU_ORIG, "orig")
    b = selftest.run_sequence(sc, args.qemu, "patched")
    rows = []
    for pa, pb, label in zip(a, b, ("home", "down", "up")):
        ha, hb = fq.pixel_hash(pa), fq.pixel_hash(pb)
        rows.append("%s orig=%s patched=%s" % (label, ha, hb))
        sc.log("%-5s orig=%s patched=%s %s" % (label, ha, hb, "identical" if ha == hb else "DIFFERENT"))
        sc.check(ha == hb, "%s screendump identical on both binaries" % label)
    sc.check(fq.pixel_hash(a[0]) != fq.pixel_hash(a[1]), "the sequence is not trivially static (home != down)")
    fq.contact_sheet(a + b, os.path.join(sc.dir, "sheet.png"), cols=3,
                     labels=["orig home", "orig down", "orig up", "patched home", "patched down", "patched up"])
    return "; ".join(rows)


def adc_tree(sc):
    C.need_guest_bins()
    if not os.path.isfile(FROGBENCH_RUN_FRG2K):
        raise C.Skip("no frog2k frogbench-run at %s" % FROGBENCH_RUN_FRG2K)
    o = C.overlay("adcprobe")
    C.put(o, "sf2000/bench/frogbench-run", src=FROGBENCH_RUN_FRG2K, mode=0o755)
    C.put(o, "sf2000/bench/adcprobe", src=os.path.join(C.GUEST_BIN, "adcprobe"), mode=0o755)
    C.put(o, "BENCH/adc.fbench", data="# battery-raw gate\nadcprobe none --secs=400 --biosprobe\n")
    C.put(o, "cores/config/browser_startup.cfg", data="auto_launch=/mnt/sd/BENCH/adc.fbench\n")
    return [selftest.stock_tree(), o]


ADC_BOOT = r"frog2000-test: adc boot reg0=0x([0-9a-f]+) dout=(\d+) int_st=(\d) int_en=(\d)"
ADC_ACK = r"frog2000-test: adc ack .*int_st_before=(\d) int_st_after=(\d) int_st_1ms=(\d) int_en_after=(\d)"


def battery(sc, args):
    trees = adc_tree(sc)
    res = []
    # 1. no property: the historic constant.
    img = C.image("battery-default", trees)
    m = sc.machine(img, fq.STOCK_ASD, qemu=args.qemu, sub="default")
    m.start()
    b = m.wait(ADC_BOOT, C.BOOT_TIMEOUT + 60)
    sc.log("default: %s" % b.text)
    sc.check(int(b.group(2)) == 200, "no property: guest reads dout=200")
    m.close()
    res.append("default dout=%s" % b.group(2))

    # 2. -M sf2000,battery-raw=180, then qom-set 175 at run time.
    img = C.image("battery-set", trees)
    m = sc.machine(img, fq.STOCK_ASD, qemu=args.qemu, sub="set", props={"battery-raw": 180})
    m.start()
    v0 = m.qom_get("battery-raw")
    sc.check(v0 == 180, "qom-get battery-raw = 180 after -M sf2000,battery-raw=180 (got %r)" % v0)
    b = m.wait(ADC_BOOT, C.BOOT_TIMEOUT + 60)
    sc.log("set: %s" % b.text)
    sc.check(int(b.group(2)) == 180, "guest reads dout=180 at boot")
    ack = m.wait(ADC_ACK, 10)
    sc.log("ack step: %s" % ack.text)
    m.wait(r"frog2000-test: adc start", 10)
    mark = m.mark()
    m.qom_set("battery-raw", 175)
    ch = m.wait(r"frog2000-test: adc change t_ms=(\d+) dout=(\d+)", 30, since=mark)
    sc.log("after qom-set: %s" % ch.text)
    sc.check(int(ch.group(2)) == 175, "guest reads dout=175 after qom-set /machine battery-raw 175")
    v1 = m.qom_get("battery-raw")
    sc.check(v1 == 175, "qom-get battery-raw = 175")
    try:
        m.qom_set("battery-raw", 300)
        bad = "accepted"
    except fq.QemuError as e:
        bad = "rejected (%s)" % str(e)[:80]
    sc.check(bad.startswith("rejected"), "out-of-range qom-set 300 is rejected: " + bad)
    sc.check(m.qom_get("battery-raw") == 175, "value unchanged after the rejected set")
    # The next 5 s tick is 5 s of *guest* time; under icount a busy guest on
    # a loaded host can run well below real time, so allow a long wall wait.
    tick = m.wait(r"frog2000-test: adc tick t_ms=\d+ dout=(\d+)", 180)
    sc.check(int(tick.group(1)) == 175, "guest still reads 175 at the next tick (%s)" % tick.text)
    if tick.guest is not None and ch.guest is not None and tick.wall > ch.wall:
        sc.log("guest/wall clock rate while the probe runs: %.2f"
               % ((tick.guest - ch.guest) / (tick.wall - ch.wall)))
    m.wait(r"frog2000-test: biosprobe wrote /mnt/sd/biosprobe2/BISRV.ASD", 30, since=0)
    m.gsleep(3.0)                 # guest time for the probe's sync to land
    m.close()
    res.append("boot dout=180, after qom-set dout=175")

    # int_st / ack behaviour for frog_batt's acked mode.
    st_before, st_after, st_1ms, en_after = (int(ack.group(i)) for i in range(1, 5))
    ackmsg = ("int_st reads %d before the ack, %d right after writing bit8, %d 1 ms later; int_en reads %d"
              % (st_before, st_after, st_1ms, en_after))
    sc.log("ADC ack behaviour: " + ackmsg)
    with open(os.path.join(sc.dir, "adc-ack.txt"), "w") as f:
        f.write(ack.text + "\n" + ackmsg + "\n")

    # Linux vfat writer probe of the bios/ quirk (names written by the guest).
    r = subprocess.run(["python3", os.path.join(fq.TOOLS, "fatprobe.py"), img,
                        "/biosprobe", "/biosprobe2"], capture_output=True, text=True)
    sc.log("Linux vfat bios/ probe:\n" + r.stdout.strip())
    with open(os.path.join(sc.dir, "biosprobe.txt"), "w") as f:
        f.write(r.stdout)
    return "; ".join(res) + "; " + ackmsg


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("what", choices=["identity", "battery"])
    ap.add_argument("--qemu", default=fq.QEMU)
    ap.add_argument("--name", default=None)
    a = ap.parse_args()
    name = a.name or "gate-qemu-" + a.what
    fn = identity if a.what == "identity" else battery
    C.Scenario(name, "QEMU battery-raw patch gate: " + a.what).run(lambda sc: fn(sc, a))
