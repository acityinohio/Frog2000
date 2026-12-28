#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 23 omni (docs/design.md §8 "Live jobs"): the Benchmark entry Omni-Bench on
the panel model, with one press of A and nobody at the pad.

First boot: a game with battery memory that it writes in every frame is
played by hand: Save State, Quit, so that the card has its .sav and .sta.
Second boot: Omni-Bench is the first job of the list (another one sorts before
it).  Its jobs: that game live from the state with one scripted pause, a game
that is killed by its time limit in the middle of Smooth, a missing ROM,
three more games live, a bench-mode job.  A trim file is on the card.  Checked: the live games
ran in Smooth with Follow and sound for the time asked and ended by
themselves, with whole pages read back; the killed one did not stop the run; the figures and the log are in the results file; the
final screen stays until a button; and on the whole card only frog2000-log.txt,
the results file and the menu's own files differ: no save, no state.
Artefacts: $OUT/test/s23-omni/{results.txt,...}."""
import hashlib
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402
import s22_follow as S22  # noqa: E402

sys.path.insert(0, os.path.join(fq.FROG2000, "bench", "test"))
import check_results  # noqa: E402

ROMS = os.environ.get("FROG2000_ROMS", os.path.join(fq.FROG2000, "build", "roms"))
PROPS = {"panel-mcu": "on", "panel-oracle": "on", "panel-osc-hz": "10000000", "panel-osc-drift-ppm-s": "-17"}
TRIM = -6
LIST = """# scenario 23
live:gambatte rom:gb/saver.gb state:gb/saver.sta --pad=A:20:4 --seconds=12 --pause=5
#!timeout=6
live:quicknes rom:nes/shades.nes --seconds=30
#!timeout=120
live:gambatte rom:gb/missing.gb --seconds=9
live:quicknes rom:nes/shades.nes --seconds=8
live:snes9x2005 rom:snes/s.sfc --seconds=8
live:gpsp_multicore rom:gba/g.gba --seconds=8
player:gambatte rom:gb/saver.gb --warmup=10 --frames=60
"""
# files of the menu, not of a job
MENU = r"(system/ui/ui\.dat|system/.*idcache.*|system/frog2000-boot\.log)$"


def saver_rom():
    """s22's game with MBC1 battery RAM: a new byte in it in every frame."""
    r = bytearray(S22.gb_rom())
    r[0x134:0x13A] = b"SAVER\0"
    r[0x147], r[0x149] = 0x03, 0x02
    old = bytes(r[0x150:0x180])
    # ld a,0a / ld (0000),a / then the game
    at = old.index(bytes([0xE0, 0x47])) + 2
    code = bytes([0x3E, 0x0A, 0xEA, 0x00, 0x00]) + old[:at] + bytes([0x78, 0xEA, 0x10, 0xA0])
    # the wait loop for the end of line 144, and back to the first wait
    code += bytes([0xF0, 0x44, 0xFE, 144, 0x28, 0xFA])
    back = 6 - (len(code) + 2)
    code += bytes([0x18, back & 0xFF])
    r[0x150:0x150 + len(code)] = code
    x = 0
    for b in r[0x134:0x14D]:
        x = (x - b - 1) & 0xFF
    r[0x14D] = x
    return bytes(r)


def card(img, dest):
    fq.pull_tree(img, "/", dest)
    out = {}
    for root, _, files in os.walk(dest):
        for n in files:
            p = os.path.join(root, n)
            with open(p, "rb") as f:
                out[os.path.relpath(p, dest)] = hashlib.sha256(f.read()).hexdigest()
    return out


def body(sc):
    C.need_real_launcher()
    C.need_dev_image()
    cores = ["gambatte", "quicknes", "snes9x2005", "gpsp_multicore"]
    C.need_players(cores)
    b = C.bench_overlay({"Omni-Bench.fbench": LIST, "Another.fbench": "# none\n"})
    for c in cores:
        C.put(b, "system/cores/frog2000-" + c, src=C.player(c), mode=0o755)
    C.put(b, "rom/gb/saver.gb", data=saver_rom())
    C.put(b, "rom/nes/shades.nes", data=S22.nes_rom())
    C.put(b, "rom/snes/s.sfc", src=os.path.join(ROMS, "snes/gothicvania.sfc"))
    C.put(b, "rom/gba/g.gba", src=os.path.join(ROMS, "gba/voxelburg_jam.gba"))
    C.put(b, "system/frog2000-tear-trim", data="%d\n" % TRIM)
    img = C.image("s23", [C.sd_tree(), C.debug_overlay(), b])

    m = sc.machine(img, C.ASD, props=PROPS, sub="play")
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    C.launch(sc, m, "gb", "saver")
    C.first_frame(sc, m, "saver")
    m.gsleep(2.0)
    C.pause(sc, m)
    C.save_state(sc, m)
    m.gsleep(3.0)
    C.quit_game(sc, m)
    m.gsleep(1.0)
    m.close()
    before = card(img, os.path.join(sc.dir, "before"))
    sc.check(not any(k.startswith("bench/results/") for k in before), "no bench/results on the card (control)")
    sc.check("save/gb/saver.sta" in before and "save/gb/saver.sav" in before,
             "played by hand: the card has a state and a battery save (control)")

    m = sc.machine(img, C.ASD, props=PROPS, sub="omni")
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    C.goto_system(sc, m, r"bench\w*")
    mark = m.mark()
    m.press("a")
    r = C.wait_or_fail(m, r'frog2000: screen=bench sel=(\d+) key="([^"]*)"', C.STEP_TIMEOUT, since=mark)
    sc.check((r.group(1), r.group(2)) == ("0", "Omni-Bench"), "the list opens on Omni-Bench (%s)" % r.text)
    m.gsleep(0.3)
    m.screendump("bench-list.png", freeze=True)
    mark = m.mark()
    m.press("a")
    C.wait_or_fail(m, r"frog2000: launch bench", C.STEP_TIMEOUT, since=mark)
    C.wait_or_fail(m, r"frog2000: bench caption n=1 ", 60, since=mark)
    m.gsleep(0.5)
    m.screendump("caption-live.png", freeze=True)
    e = C.wait_or_fail(m, r"frog2000: player screen enter mode=smooth r=(-?\d+)", 120, since=mark)
    sc.check(e.group(1) == "0", "the live game runs in Smooth")
    m.gsleep(6.0)
    m.screendump("live.png", freeze=True)
    f = C.wait_or_fail(m, r'frog2000: bench screen final title="([^"]*)" counts="([^"]*)"', 1800, since=mark)
    sc.check((f.group(1), f.group(2)) == ("Finished: 6 of 7 run", "5 ok, 1 failed, 1 skipped"),
             "nothing pressed: %s" % f.text)
    m.gsleep(9.0)
    m.screendump("final.png", freeze=True)
    sc.check(m.find(r"frog2000: screen=bench", since=f.line.idx) is None, "the final screen stays")
    m.press("a")
    C.wait_or_fail(m, r"frog2000: screen=bench", C.STEP_TIMEOUT, since=f.line.idx)
    m.gsleep(1.0)
    m.close()

    after = card(img, os.path.join(sc.dir, "after"))
    diff = sorted(k for k in set(before) | set(after) if before.get(k) != after.get(k))
    left = [k for k in diff if not re.match(MENU, k)]
    sc.check(left == ["bench/results/Omni-Bench-001.txt", "system/frog2000-log.txt"],
             "on the whole card only the results and the log changed (and the menu's %s): %s"
             % ([k for k in diff if k not in left], left))
    with open(os.path.join(sc.dir, "after/bench/results/Omni-Bench-001.txt"), errors="replace") as fh:
        text = fh.read()
    with open(os.path.join(sc.dir, "results.txt"), "w") as fh:
        fh.write(text)
    st = re.findall(r"^# result job=\d+ status=(\S+)", text, re.M)
    sc.check(st == ["ok", "timeout", "SKIP", "ok", "ok", "ok", "ok"], "job statuses %s" % st)
    rep = {x[0]: x for x in check_results.live_report(text)}
    for n, secs in ((1, 12), (4, 8), (5, 8), (6, 8)):
        _, _, v, lv, dp = rep[n]
        sc.log("job %d: %s | %s | %s" % (n, v, lv, {k: dp.get(k) for k in "ran follow ge gap_us frames way strips base chk fin_us latch".split()}))
        sc.check(dp.get("ran") == "smooth" and dp.get("follow") == "-", "job %d: Smooth, Follow on to the end" % n)
        sc.check(v == "live ok" and dp.get("trim") == str(TRIM), "job %d: %s, trim %s" % (n, v, dp.get("trim")))
        sc.check(lv["snd"] == "ok" and secs * 1000 <= int(lv["play_ms"]) < secs * 1000 + 200 and
                 int(lv["frames"]) >= 0.97 * int(lv["expected"]), "job %d: %d s of play with sound" % (n, secs))
        held = [int(x) for x in dp["strips"].split("/")]
        sc.check(held[0] > 0 and held[1:3] == [0, 0] and dp["latch"].split("/")[1] == "0",
                 "job %d: the pages read back hold their pieces and are the ones scanned" % n)
        # QEMU on a busy host may show a short gap; faults never
        sc.check(dp["ge"] == "0/0", "job %d: no engine fault" % n)
    sc.check(int(rep[1][3]["paused_ms"]) > 1500, "job 1 paused and went on (%s ms)" % rep[1][3]["paused_ms"])
    sc.check(rep[2][2] == "live ended=timeout", "job 2: %s" % rep[2][2])
    log = text.split("## frog2000-log.txt: ", 1)[-1]
    sc.check(re.findall(r"^display req=(\w+) ", log, re.M) == ["pause"] + ["auto"] * 4 and "ev=live" in log and "ev=pause" in log and
             "## frog2000-boot.log" in log and text.rstrip().endswith("# frogbench-run done jobs=7"),
             "the log lines of this run and the boot log end the results file")
    # the play and quit of the first boot are not this run's
    # (the render line says pause or quit, also for a live game: one, the Super NES job's)
    snes = re.findall(r"^S v=1 ev=live .*core=snes9x2005 rom=(\w+)", log, re.M)
    sc.check(not re.search(r"^(?!R )\S+ .*ev=quit", log, re.M) and len(snes) == 1 and
             re.findall(r"^R v=1 ev=(\w+) .*?rom=(\w+)", log, re.M) == [("quit", snes[0])],
             "nothing older than the run in it, and the Super NES game's render line")
    return "5 live games and a bench job, no button"


if __name__ == "__main__":
    C.Scenario("s23-omni", "Omni-Bench: live jobs, one press, one file, nothing of the user's written").run(body)
