#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 14 (docs/design.md §2 "Large ROMs and memory"): the largest realistic
ROM of every system loads, plain and zipped, in the bench (headless and
in-player) and in the player from the launcher, on the SF2000 board model
with the device's 128 MiB, from a fresh boot and late in a long session;
power-cut leftovers of zip extraction are removed; a ROM that cannot fit
ends with the "Not enough memory" toast instead of a crash.

ROMs: test/qemu/bigroms.py (homebrew ROMs grown to 4/8 MiB GBC,
32 MiB GBA, 1 MiB NES, 4/6 MiB SNES with and without a copier header,
4/5 MiB Genesis .bin and a 4 MiB .smd; each also zipped with Info-ZIP,
on the card as <name>-z.zip), cached in $OUT/test/bigroms.

Phases (--phase, default all but "old"):
  bench   one boot, one job file (frogbench-run from the launcher's Benchmark
          entry): the device's failing triple first (baseline, Frog2000
          headless, player on gbc/big4m-z.zip, fresh boot), then every ROM
          plain and zipped (headless + player, a /proc probe job before
          each pair), then the triple and the biggest zipped ROMs of every
          system again at the end of the session (some 300 MiB read, 150 MiB
          extracted to the card).  Pass: every job ok, every player hash ==
          its headless twin, the variants of one game (sizes, header,
          zip) hash alike, /bench/tmp empty afterwards; "# mem" lines give
          free memory and the largest free block before and after every job.
  superfx a Super FX game (generated, 2 MiB; FROG2000_S14_SFX_ROM: another
          ROM, only in the scratch card) headless and in-player on a fresh
          boot and again after the biggest ROMs: one hash each time, and no
          allocation of the core failed.  The translator of the chip asks
          for its tables when the game loads; without them the core goes on
          with the simple version of the chip, with the same hash but much
          slower, so the hash alone does not tell.
  old     the same job file with the shipped binaries of Frog2000-sdcard.zip
          (--old DIR: its unpacked bench/bin, system/cores, bios/BISRV.ASD):
          the reproduction.  Reports which jobs failed; never FAILs on them.
  ui      launcher -> player for the zipped big ROM of every system (first
          frame screenshot, pause menu, quit), then ten launcher <-> player
          cycles alternating the 32 MiB GBA and 8 MiB GBC zips, and the SD
          fallback of the path core, gpSP (the debug-only file
          /system/frog2000-test-rom-sd): extracted to /system/cache/rom,
          removed at exit.
  tap     a 60 ms tap on a button while the launcher inflates a zipped .smd
          for its checksum counts (up to card round 9 it was lost), and the
          game is identified afterwards with the same checksums.
  nomem   frog2000-gambatte behind player/test/memhog.c (takes every
          free block of order >= 10 first): big4m-z.zip and big2m.gbc must end
          with exit 5 and the toast "Not enough memory to load this game",
          the launcher back on the list (the C path and the C++ bad_alloc
          path).
          Then every other core behind the same wrapper (memhog leaves one
          free block of the order the real player's execve needs):
          Frog2000's Super NES core with a 2 MiB ROM (its own copy fails)
          and with a 4 MiB ROM (the player's ROM buffer fails), the Genesis
          core with the same two, gpSP (its JIT cache fails): exit 5
          and the toast, never "The emulator crashed"; the Super NES core
          with a 512 KiB ROM needs no block of 4 MiB and must run; QuickNES
          with a 1 MiB ROM runs or ends with exit 5, never crashes.
  exec    a background hog (memhog "bg") holds every free block of order
          >= 10 (4 MiB): the launcher does not start the Genesis player,
          whose image needs one (frog_mem_exec_prepare), and shows the
          toast instead of "The emulator crashed"; once the hog is gone the
          game starts.  The same in the bench: the player job and the
          headless Genesis job are status=nomem, a QuickNES job (1 MiB
          ROM) still runs.
  hold    memhog "hold12" leaves exactly one free 16 MiB block (and the
          smaller ones): the 8 MiB GBC ROM, plain and zipped, loads only if
          the player's ROM buffer leaves that block to Gambatte's own copy
          (frog_rombuf_alloc / frog_mem_hold_order).
  two12   memhog "two12" leaves two free 16 MiB blocks and no 8 MiB block:
          the 8 MiB GBC ROM's buffer splits one, Gambatte's copy needs the
          other, so reading the ROM (plain and zipped) must not leave its
          page cache there (frog_zip.h: the page cache takes the largest
          free block when the movable lists run dry; the ui cycles once
          failed so with "page allocation failure: order:12"). Whether
          the player starts with that layout depends on the pageblock types
          of this boot: it is recorded (REACHED / NOT REACHED).  Required:
          once the ROM is in memory the page cache did not grow (whether
          the second 16 MiB block is still whole is recorded: retro_init's
          and the ROM buffer's anonymous allocations may split it, which
          no Frog2000 code places); the game runs, or (two12 only) ends with
          exit 5 and the toast when those allocations or Gambatte's own
          small ones split that last block (kernel fallback, docs/design.md §2).
  cut     power cuts in the middle of the bench's extraction to /bench/tmp
          and of the player's SD fallback extraction; the next bench run
          and the next player start remove the leftover files.  fsck.vfat
          -n is recorded after each cut: a cut in the middle of a write can
          leave lost clusters (free space only fsck reclaims), which FAT
          allows and Frog2000 accepts (frog2000/README-Frog2000.md); no gate on it.
  headless (qemu-user, no board) the qemu build of the headless
          frogbench-gambatte-frog2000 with the guest address space cut by
          qemu-mipsel -R: the core's operator new failing (bad_alloc) and
          the ROM buffer failing both end with exit 5 (status=nomem in
          frogbench-run), not SIGABRT.  Super FX tables that do not fit are
          reported by frogbench, with the hash of a run that had them.
  late    (qemu-user, no board) the qemu player: one failed mapping recorded
          as the core starts (FROG_HOST_ALLOC_FAIL, a failure the core
          tolerates) and SIGSEGV after 60 frames: exit 139 and a crash
          report, not exit 5 "not enough memory" (content_alloc_watch_close
          at the first frame); the tolerated failure is marked.
The bench phase also checks that every headless zip job extracted to the
card (/mnt/sd/bench/tmp/) and that the player's ROM copy was released after
retro_load_game (free memory at "mem stage=loaded" vs "stage=rom").

Inputs as common.py (FROG2000_PLAYER_DIR, FROG2000_BENCH_DIR, FROG2000_LAUNCHER,
FROG2000_ASD); the boot image is FROG2000_ASD with /usr/bin/frog2000-launcher
replaced by FROG2000_LAUNCHER.  The baseline bench binary comes from
FROG2000_BENCH_DIR too (frogbench-gambatte-pic-O2), else from the card tree
(FROG2000_SD_BASE/bench/bin).
Artefacts: $OUT/test/s14-bigrom[-old]/ (results-*.txt, mem-*.tsv, shots).
"""
import argparse
import os
import re
import shutil
import signal
import subprocess
import sys
import time

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402
import bigroms  # noqa: E402

sys.path.insert(0, os.path.join(fq.FROG2000, "bench", "test"))
import check_results  # noqa: E402  (bench/test, read only)

ROM_CACHE = os.environ.get("FROG2000_BIGROMS", os.path.join(C.TEST_OUT, "bigroms"))
TC = os.environ.get("TC", FROG2000 + "/build/in/toolchain/mipsel-unknown-linux-uclibc")
FRAMES = "--warmup=10 --frames=60"
BENCH_TIMEOUT = float(os.environ.get("FROG2000_BIGROM_BENCH_TIMEOUT", "14400"))
# the variants of one game: same emulation, same hashes
GAME_OF = {"gbc/big4m": "ucity", "gbc/big8m": "ucity", "snes/big4m": "gothicvania",
           "snes/big6m": "gothicvania", "snes/big4mh": "gothicvania", "genesis/big4m": "miniplanets",
           "genesis/big5m": "miniplanets", "genesis/big4ms": "miniplanets"}
# the cores that take a copy of the ROM, and what each asks for beside it while a game loads, in KiB.  Frog2000's
# Super NES core: the block of the processor with the console's memory (1,060,864 bytes), the painter's (1,765,376)
# and what brings the ROM to a round address (28,672).  The Genesis core: 576 KiB behind the ROM for what a cartridge has
# beside it.  The others ask for next to nothing.
LOAD_KB = {"gambatte": 0, "quicknes": 0, "snes": 2788, "genesis": 576}


def card_name(rel):
    """Card path of a bigroms.py file: zips as <stem>-z.zip (unique keys)."""
    s, e = os.path.splitext(rel)
    return s + "-z.zip" if e == ".zip" else rel


def roms():
    os.makedirs(ROM_CACHE, exist_ok=True)
    return bigroms.make(ROM_CACHE)


def link_or_copy(src, dst):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    try:
        os.link(src, dst)
    except OSError:
        shutil.copyfile(src, dst)


def rom_tree(rels):
    have = roms()
    d = C.overlay("bigroms")
    for rel in rels:
        link_or_copy(have[rel], os.path.join(d, "rom", card_name(rel)))
    return d


def all_rels():
    out = []
    for rel in bigroms.NAMES:
        out += [rel, os.path.splitext(rel)[0] + ".zip"]
    return out


def core_of(rel):
    return C.CORES[rel.split("/")[0]]


def boot_asd(sc, launcher=None, base=None):
    if launcher is None:
        return base or C.ASD
    return C.variant("s14-launcher", [("/usr/bin/frog2000-launcher", launcher)], base=base or C.ASD)


def players_tree(pdir, cores, name="players"):
    d = C.overlay(name)
    for c in cores:
        src = os.path.join(pdir, "frog2000-" + c)
        if not os.path.isfile(src):
            raise C.Skip("player absent: %s" % src)
        C.put(d, "system/cores/frog2000-" + c, src=src, mode=0o755)
    return d


def build_memhog():
    """player/test/memhog.c as a static PIE (the guest recipe)."""
    out = os.path.join(C.TEST_OUT, "bin", "memhog")
    src = os.path.join(fq.FROG2000, "player", "test", "memhog.c")
    if os.path.isfile(out) and os.path.getmtime(out) >= os.path.getmtime(src):
        return out
    x = os.path.join(TC, "bin", "mipsel-unknown-linux-uclibc-")
    s = os.path.join(TC, "mipsel-unknown-linux-uclibc", "sysroot", "usr", "lib")
    lib = os.path.join(TC, "lib", "gcc", "mipsel-unknown-linux-uclibc", "16.2.0")
    if not os.path.isfile(x + "gcc"):
        raise C.Skip("no SF2000 toolchain at %s" % TC)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    o = out + ".o"
    cf = ("-Os -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -EL -march=mips32 -mtune=mips32 -mabi=32 "
          "-msoft-float -G0 -mabicalls -fPIC -ffunction-sections -fdata-sections").split()
    subprocess.run([x + "gcc"] + cf + ["-I", os.path.join(fq.FROG2000, "test", "guest"), "-c", src, "-o", o],
                   check=True)
    subprocess.run([x + "gcc", "-nostartfiles", "-static", "-Wl,-pie", "-Wl,--no-dynamic-linker",
                    "-Wl,-z,text", "-Wl,--gc-sections", "-o", out + ".tmp",
                    os.path.join(s, "rcrt1.o"), os.path.join(s, "crti.o"), os.path.join(lib, "crtbeginS.o"),
                    o, "-lc", os.path.join(lib, "crtendS.o"), os.path.join(s, "crtn.o")], check=True)
    subprocess.run([x + "strip", "--strip-all", out + ".tmp"], check=True)
    os.rename(out + ".tmp", out)
    return out


# ---- bench ------------------------------------------------------------------

def job(binary, rel, frog2000=False):
    return '%s "rom:%s"%s %s\n' % (binary, card_name(rel), " --frog2000" if frog2000 else "", FRAMES)


def probe(tag):
    return 'frogbench-memprobe-%s "rom:gbc/big4m.gbc"\n' % tag


def triple(rel):
    return [job("frogbench-gambatte-pic-O2", rel), job("frogbench-gambatte-frog2000", rel, True),
            job("player:gambatte", rel)]


def bench_jobs(quick=False):
    j = ["# Frog2000 QEMU scenario 14: large ROMs, plain and zipped\n", probe("fresh")]
    if os.environ.get("FROG2000_BIGROM_IOPROBE"):  # diagnosis: read() vs pread() on the card
        return j[:1] + ['frogbench-ioprobe-x "rom:%s"\n' % r for r in ("gba/big32m.gba", "gbc/big8m.gbc")]
    j += triple("gbc/big4m.zip")
    rels = all_rels()
    if quick:
        rels = ["gba/big32m.zip", "snes/big4mh.zip", "genesis/big4ms.zip"]
    for i, rel in enumerate(rels):
        c = core_of(rel)
        j.append(probe("p%02d" % i))
        j.append(job("frogbench-%s-frog2000" % c, rel, True))
        j.append(job("player:" + c, rel))
    # late in the session again
    j.append(probe("late"))
    j += triple("gbc/big4m.zip")
    late = ["gbc/big8m.zip", "gba/big32m.zip", "snes/big6m.zip", "genesis/big5m.zip", "nes/big1m.zip"]
    if quick:
        late = ["gbc/big8m.zip"]
    for rel in late:
        c = core_of(rel)
        j.append(job("frogbench-%s-frog2000" % c, rel, True))
        j.append(job("player:" + c, rel))
    j.append(probe("end"))
    return j


RESULT_RE = re.compile(r"^# result job=(\d+) status=(\S+) .* binary=(\S+) rom=(.*)$")
MEM_RE = re.compile(r"^# mem (before|after|drop_caches rc=-?\d+|stage=\S+) (.*)$")


def parse_results(text):
    """Jobs in order: {n, line, status, binary, rom, hash, mem: [(when, kv)], probe}."""
    r = check_results.parse(text)
    out = []
    for j in r["jobs"]:
        d = {"n": j["n"], "line": j["line"], "status": None, "hash": None, "mem": [], "probe": None,
             "body": j["body"]}
        for ln in j["body"]:
            m = RESULT_RE.match(ln)
            if m:
                d["status"] = m.group(2)
            m = check_results.HASH_RE.match(ln)
            if m:
                d["hash"] = m.groups()
            m = MEM_RE.match(ln)
            if m:
                kv = dict(x.split("=", 1) for x in m.group(2).split() if "=" in x)
                d["mem"].append((m.group(1), kv))
            m = re.match(r"^memprobe max_order=(-?\d+) o10=(\d+) o11=(\d+) o12=(\d+)", ln)
            if m:
                d["probe"] = tuple(int(x) for x in m.groups())
            m = re.match(r"^MemFree:\s+(\d+)", ln)
            if m:
                d["memfree"] = int(m.group(1))
        out.append(d)
    return r, out


def mem_table(jobs, path):
    with open(path, "w") as f:
        f.write("job\tstatus\twhen\tfree_kb\tavail_kb\tcached_kb\tmax_order\to10\to11\to12\tline\n")
        for j in jobs:
            rows = list(j["mem"])
            if j["probe"]:
                rows.append(("probe", {"free_kb": j.get("memfree", ""), "max_order": j["probe"][0],
                                       "o10": j["probe"][1], "o11": j["probe"][2], "o12": j["probe"][3]}))
            for when, kv in rows or [("-", {})]:
                f.write("%d\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n" % (
                    j["n"], j["status"], when, kv.get("free_kb", ""), kv.get("avail_kb", ""),
                    kv.get("cached_kb", ""), kv.get("max_order", ""), kv.get("o10", ""), kv.get("o11", ""),
                    kv.get("o12", ""), j["line"].strip()))


def run_bench(sc, tag, asd, players, bench_bin, jobs, extra_trees=(), timeout=BENCH_TIMEOUT):
    """Boot, run big.fbench from the Benchmark entry, pull the results."""
    b = C.overlay("bench-" + tag)
    C.put(b, "bench/bin/frogbench-run", src=os.path.join(bench_bin, "frogbench-run"), mode=0o755)
    needed = sorted({ln.split()[0] for ln in jobs if ln.startswith("frogbench-")})
    for n in needed:
        if re.match(r"frogbench-(?:mem|io|crc)probe-", n):
            C.put(b, "bench/bin/" + n, src=build_memhog(), mode=0o755)
            continue
        src = os.path.join(bench_bin, n)
        if not os.path.isfile(src):
            # the baselines are not built here: take the card tree's copy
            # (the bench folder may have only the Frog2000 binaries)
            alt = os.path.join(C.SD_BASE, "bench/bin", n)
            if os.path.isfile(alt):
                src = alt
        if not os.path.isfile(src):
            raise C.Skip("bench binary absent: %s" % src)
        C.put(b, "bench/bin/" + n, src=src, mode=0o755)
    os.makedirs(os.path.join(b, "bench/results"), exist_ok=True)
    C.put(b, "bench/big.fbench", data="".join(jobs))
    with open(os.path.join(sc.dir, "big-%s.fbench" % tag), "w") as f:
        f.write("".join(jobs))
    pt = players_tree(players, sorted(set(C.CORES.values())), "players-" + tag)
    img = C.image("s14-" + tag, [C.sd_tree(), C.debug_overlay(), rom_tree(all_rels()), pt, b] +
                  list(extra_trees), size="1G")
    m = sc.machine(img, asd, sub=tag)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 120)
    C.goto_system(sc, m, r"bench\w*")
    mark = m.mark()
    m.press("a")
    C.wait_or_fail(m, r"frog2000: screen=bench", C.STEP_TIMEOUT, since=mark)
    mark = m.mark()
    m.press("a")
    C.wait_or_fail(m, r"frog2000: launch bench", C.STEP_TIMEOUT, since=mark)
    t0 = time.monotonic()
    C.wait_or_fail(m, r"frog2000: screen=", timeout, since=mark + 1)
    sc.log("%s: bench took %.0f s host time" % (tag, time.monotonic() - t0))
    m.gsleep(1.0)
    m.screendump("%s-after-bench.png" % tag, freeze=True)
    m.close()
    names = fq.ls(img, "/bench/results") or []
    got = [n for n in names if n.lower().startswith("big-")]
    sc.check(got, "%s: results file written (%s)" % (tag, names))
    res = os.path.join(sc.dir, "results-%s.txt" % tag)
    fq.pull(img, "/bench/results/" + sorted(got)[-1], res)
    tmp_left = fq.ls(img, "/bench/tmp")
    return img, res, tmp_left


def check_bench(sc, tag, res, tmp_left, strict):
    with open(res, errors="replace") as f:
        text = f.read()
    r, jobs = parse_results(text)
    mem_table(jobs, os.path.join(sc.dir, "mem-%s.tsv" % tag))
    bad = [(j["n"], j["status"], j["line"].strip()) for j in jobs
           if not j["line"].startswith("frogbench-memprobe") and j["status"] != "ok"]
    probes = [(j["line"].split()[0][len("frogbench-memprobe-"):], j.get("memfree"), j["probe"]) for j in jobs
              if j["line"].startswith("frogbench-memprobe")]
    for p in probes:
        sc.log("%s: probe %s MemFree=%s kB (max_order, o10, o11, o12)=%s" % (tag, p[0], p[1], p[2]))
    if not strict:
        for b in bad:
            sc.log("%s: job %d %s: %s" % (tag, b[0], b[1], b[2]))
        return "%d of %d jobs failed with the shipped binaries: %s" % (
            len(bad), len(jobs) - len(probes), "; ".join("%d %s %s" % b for b in bad[:12]))
    sc.check(not bad, "%s: every job ok (%d jobs; failed: %s)" % (tag, len(jobs) - len(probes), bad[:6]))
    sc.check(r["summary"] is not None, "%s: summary line" % tag)
    # player == headless twin; probes are no hash jobs: check pairs by hand
    keys = {j["n"]: check_results.job_key(j["line"]) for j in jobs}
    pairs = 0
    for n, k in keys.items():
        if not k or k[0] != "player":
            continue
        twins = [m for m, kk in keys.items() if kk and kk[0] == "headless" and kk[1:] == k[1:]]
        sc.check(twins, "%s: player job %d has a headless twin" % (tag, n))
        for t in twins:
            a = [j for j in jobs if j["n"] == n][0]["hash"]
            b = [j for j in jobs if j["n"] == t][0]["hash"]
            if a is None or a != b:
                raise C.Fail("%s: player job %d hash %s != headless job %d hash %s" % (tag, n, a, t, b))
            pairs += 1
    sc.log("ok: %s: %d player/headless pairs hash alike" % (tag, pairs))
    # variants of one game hash alike; plain == zipped
    by_game = {}
    for j in jobs:
        k = keys[j["n"]]
        if not k or k[0] != "headless" or not j["hash"]:
            continue
        rom = k[2][4:] if k[2].startswith("rom:") else k[2]
        stem = re.sub(r"-z\.zip$", "", os.path.splitext(rom)[0]) if rom.endswith("-z.zip") else \
            os.path.splitext(rom)[0]
        g = GAME_OF.get(stem, stem)
        by_game.setdefault(g, set()).add(j["hash"])
    for g, hs in sorted(by_game.items()):
        sc.check(len(hs) == 1, "%s: every variant of %s hashes alike (%s)" % (tag, g, sorted(hs)))
    sc.check(not tmp_left, "%s: /bench/tmp empty after the run (%s)" % (tag, tmp_left))
    # every zip of a headless job went to the card, never to RAM (the device
    # bench extracted to /tmp/frogbench: Shantae.zip failed)
    zips = [(j["n"], ln) for j in jobs if not j["line"].startswith(("player:", "frogbench-memprobe"))
            and ".zip" in j["line"].split()[1] for ln in j["body"] if ln.startswith("# zip ")]
    zjobs = [j["n"] for j in jobs if not j["line"].startswith(("player:", "frogbench-memprobe"))
             and ".zip" in j["line"].split()[1]]
    sc.check(zjobs and len(zips) == len(zjobs) and
             all(" -> /mnt/sd/bench/tmp/" in ln for _, ln in zips),
             "%s: every headless zip job extracted to the card, /mnt/sd/bench/tmp/ (%d jobs; %s)" % (
                 tag, len(zjobs), [z for z in zips if " -> /mnt/sd/bench/tmp/" not in z[1]][:3]))
    # the player's ROM buffer goes once the core has its own copy (LOAD_KB):
    # free memory at stage=loaded is not lower than at stage=rom by half the
    # ROM or more, beside what the core is known to ask for (keeping the
    # buffer costs the whole ROM).  ROMs of 1 MiB and more: below that the
    # core's own load-time allocations (save RAM, tables) can outweigh half
    # the ROM.
    kept = []
    falls = {}
    nrel = 0
    for j in jobs:
        k = keys[j["n"]]
        if not k or k[0] != "player" or k[1] not in LOAD_KB:
            continue
        st = {w: kv for w, kv in j["mem"]}
        size = [int(m.group(1)) for ln in j["body"] for m in [re.match(r"^rom=\S+ size=(\d+) ", ln)] if m]
        if "stage=rom" not in st or "stage=loaded" not in st or not size:
            kept.append((j["n"], "no stage=rom/loaded or rom size line"))
            continue
        if size[0] < (1 << 20):
            continue
        drop = int(st["stage=rom"]["free_kb"]) - int(st["stage=loaded"]["free_kb"])
        nrel += 1
        falls.setdefault(k[1], []).append(drop)
        if (drop - LOAD_KB[k[1]]) * 1024 >= size[0] // 2:
            kept.append((j["n"], k[1], "free fell by %d kB at load, ROM %d kB" % (drop, size[0] // 1024)))
    for c, d in sorted(falls.items()):
        sc.log("%s: %s: free memory fell at load by %s kB (known: %d)" % (tag, c, d, LOAD_KB[c]))
    sc.check(nrel and not kept, "%s: the player released its ROM copy after load (%d jobs; %s)" % (
        tag, nrel, kept[:3]))
    # a number in LOAD_KB that is too high would hide a part of a ROM
    for c, d in sorted(falls.items()):
        sc.check(max(d) >= LOAD_KB[c] - 1024, "%s: %s asks for what LOAD_KB says (%d kB, fell by up to %d)" % (
            tag, c, LOAD_KB[c], max(d)))
    lows = []
    for j in jobs:
        for when, kv in j["mem"]:
            if when == "before" and kv.get("max_order", "").lstrip("-").isdigit():
                lows.append((int(kv["max_order"]), j["n"]))
    drops = sum(1 for j in jobs for when, _ in j["mem"] if when.startswith("drop_caches"))
    return "%d jobs ok, %d player==headless pairs, %d games; lowest max_order before a job %s; %d cache drops" % (
        len(jobs) - len(probes), pairs, len(by_game), min(lows) if lows else None, drops)


def phase_bench(sc, quick):
    asd = boot_asd(sc, C.LAUNCHER)
    img, res, tmp_left = run_bench(sc, "bench", asd, C.PLAYER_DIR, C.BENCH_DIR, bench_jobs(quick))
    return check_bench(sc, "bench", res, tmp_left, strict=True)


def superfx_rom(dst):
    """A generated Super FX game of 2 MiB."""
    gen = os.path.join(fq.FROG2000, "cores", "snes9x2005", "test", "gsujitrom.py")
    subprocess.run([sys.executable, "-B", gen, "alu", dst], check=True, stdout=subprocess.DEVNULL)
    with open(dst, "r+b") as f:
        f.truncate(max(2 << 20, os.path.getsize(dst)))


def phase_superfx(sc):
    """A Super FX game late in a long session: the tables of the translator
    are the last thing the core asks for.  When they cannot be had the game
    runs on, slower and with the same hash; the player and frogbench say so
    in one line ("allocations failed ... tolerated"), and there must be none."""
    d = C.overlay("superfx-rom")
    os.makedirs(os.path.join(d, "rom", "snes"), exist_ok=True)
    rom = os.environ.get("FROG2000_S14_SFX_ROM")     # a private ROM: only in this scratch card
    dst = os.path.join(d, "rom", "snes", "superfx.sfc")
    if rom:
        shutil.copyfile(rom, dst)
    else:
        superfx_rom(dst)
    core = C.CORES["snes"]
    pair = ['frogbench-%s-frog2000 "rom:snes/superfx.sfc" --frog2000 --warmup=60 --frames=300\n' % core,
            'player:%s "rom:snes/superfx.sfc" --warmup=60 --frames=300\n' % core]
    jobs = ["# Frog2000 QEMU scenario 14: Super FX, fresh and late\n", probe("fresh")] + pair
    for rel in ("gba/big32m.zip", "gbc/big8m.zip", "snes/big6m.zip", "genesis/big5m.zip", "nes/big1m.zip",
                "snes/big4mh.zip"):
        jobs += [job("frogbench-%s-frog2000" % core_of(rel), rel, True), job("player:" + core_of(rel), rel)]
    jobs += [probe("late")] + pair + [probe("end")]
    img, res, _left = run_bench(sc, "superfx", boot_asd(sc, C.LAUNCHER), C.PLAYER_DIR, C.BENCH_DIR, jobs, [d])
    with open(res, errors="replace") as f:
        _r, got = parse_results(f.read())
    mem_table(got, os.path.join(sc.dir, "mem-superfx.tsv"))
    if rom:
        os.unlink(img)
        shutil.rmtree(d)
    bad = [(j["n"], j["status"]) for j in got if not j["line"].startswith("frogbench-memprobe") and j["status"] != "ok"]
    sc.check(not bad, "superfx: every job ok, the 4 and 6 MiB SNES games too (%s)" % bad)
    fx = [j for j in got if "superfx.sfc" in j["line"]]
    sc.check(len(fx) == 4 and len({j["hash"] for j in fx}) == 1 and fx[0]["hash"],
             "superfx: headless and player, fresh and late: one hash (%s)" % sorted({str(j["hash"]) for j in fx}))
    al = [x for j in fx for x in j["body"] if "allocations failed" in x]
    sc.check(not al, "superfx: the translator had its memory every time (%s)" % al[:2])
    return "4 runs, one hash, no failed allocation"


def phase_old(sc, old, quick):
    asd = os.path.join(old, "bios", "BISRV.ASD")
    cores = os.path.join(old, "system", "cores")
    now = dict(C.CORES)
    # the players of older cards: Super NES up to release 1.0, Sega up to our own Genesis core
    for sys_id, before in (("snes", "snes9x2005"), ("genesis", "picodrive"), ("sms", "picodrive"),
                           ("gg", "picodrive")):
        if not os.path.isfile(os.path.join(cores, "frog2000-" + now[sys_id])):
            C.CORES[sys_id] = before
    try:
        img, res, tmp_left = run_bench(sc, "old", asd, cores, os.path.join(old, "bench", "bin"), bench_jobs(quick))
        return check_bench(sc, "old", res, tmp_left, strict=False)
    finally:
        C.CORES.update(now)


# ---- ui ---------------------------------------------------------------------

UI_ROMS = ["gbc/big4m.zip", "gbc/big8m.zip", "gba/big32m.zip", "nes/big1m.zip", "snes/big6m.zip",
           "snes/big4mh.zip", "genesis/big5m.zip", "genesis/big4ms.zip"]


def marks_since(m, pat, since):
    return [x.text for x in m.find_all(pat, since=since)]


def quit_game(sc, m):
    """Pause and Quit Game.  In the first game of a power-on buttons do not
    count until the screen check is over; the sound starts after it."""
    since = m.find_all(C.M_LAUNCH, since=0)[-1].line.idx
    C.wait_or_fail(m, r"frog2000: audio start ", 60, since=since)
    m.gsleep(1.0)
    return C.quit_game(sc, m, load_enabled=False)


def launch_and_quit(sc, m, rel, shot):
    sys_id = rel.split("/")[0]
    key = os.path.splitext(os.path.basename(card_name(rel)))[0]
    since = m.cursor
    C.launch(sc, m, sys_id, key)
    path = C.first_frame(sc, m, shot)
    ex, back = quit_game(sc, m)
    mem = marks_since(m, r"frog2000: mem stage=\S+ .*", since)
    ext = marks_since(m, r"frog2000: rom (?:extract|zip|tmp) .*", since)
    sc.check(ex.group(1) == "0", "%s: player exit 0 after Quit" % rel)
    # back to SYSTEMS for the next launch
    mark = m.mark()
    m.press("b")
    C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark)
    return path, mem, ext


def ui_card(sc, extra=()):
    pt = players_tree(C.PLAYER_DIR, sorted(set(C.CORES.values())), "players-ui")
    return C.image("s14-ui", [C.sd_tree(), C.debug_overlay(), rom_tree(UI_ROMS), pt] + list(extra), size="512M")


def phase_ui(sc):
    asd = boot_asd(sc, C.LAUNCHER)
    img = ui_card(sc)
    m = sc.machine(img, asd, sub="ui")
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 120)
    shots, notes = [], []
    for rel in UI_ROMS:
        p, mem, ext = launch_and_quit(sc, m, rel, "ui-" + rel.replace("/", "-"))
        shots.append(p)
        loaded = [x for x in mem if "stage=loaded" in x]
        sc.check(loaded, "%s: loaded (%s)" % (rel, loaded[-1:] if loaded else mem[-2:]))
        notes.append("%s: %s" % (rel, loaded[-1].split("stage=loaded ")[1] if loaded else "-"))
        for e in ext:
            sc.log("%s: %s" % (rel, e))
    for i in range(10):
        rel = "gba/big32m.zip" if i % 2 == 0 else "gbc/big8m.zip"
        p, mem, ext = launch_and_quit(sc, m, rel, "cycle%02d" % i)
        loaded = [x for x in mem if "stage=loaded" in x]
        sc.check(loaded, "cycle %d %s loaded: %s" % (i, rel, loaded[-1] if loaded else mem[-2:]))
        if i in (0, 9):
            shots.append(p)
    m.close()
    fq.contact_sheet(shots, os.path.join(sc.dir, "ui-sheet.png"), cols=4,
                     labels=[os.path.basename(s) for s in shots])
    with open(os.path.join(sc.dir, "ui-mem.txt"), "w") as f:
        f.write("\n".join(notes) + "\n")
        f.write("\n".join(x.text for x in m.find_all(r"frog2000: (?:mem|rom) .*", since=0)) + "\n")
    left = fq.ls(img, "/system/cache/rom") or []
    sc.check(not left, "no extracted ROM left on the card (%s)" % left)
    return "%d big zipped ROMs + 10 cycles loaded from the launcher" % len(UI_ROMS)


def phase_sdfallback(sc):
    """The path core (gpSP) with the SD fallback forced: extraction to
    /system/cache/rom, the game runs, the file is gone at exit."""
    asd = boot_asd(sc, C.LAUNCHER)
    t = C.overlay("sdflag")
    C.put(t, "system/frog2000-test-rom-sd", data="test: extract to the card\n")
    img = ui_card(sc, [t])
    m = sc.machine(img, asd, sub="sdfallback")
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 120)
    out = []
    for rel in ["gba/big32m.zip"]:
        p, mem, ext = launch_and_quit(sc, m, rel, "sd-" + rel.replace("/", "-"))
        sc.check(any("to=sd" in e for e in ext), "%s extracted to the card: %s" % (rel, ext))
        out.append(p)
    m.close()
    left = fq.ls(img, "/system/cache/rom") or []
    sc.check(not left, "SD fallback file removed at exit (%s)" % left)
    return "SD fallback: GBA 32 MiB extracted to the card, removed at exit"


def phase_tap(sc):
    """A tap on a button while a zipped ROM with a header is identified
    (inflated whole for its checksum) counts; the game is identified later
    all the same."""
    key = "big4ms-z"
    pat = r'frog2000: ident sys=genesis key="%s" (crc=\w+ full=\w+)' % key
    asd = boot_asd(sc, C.LAUNCHER)
    ref, late = None, []
    for i, wait in enumerate((None, 0.03, 0.08, 0.13)):
        m = sc.machine(ui_card(sc), asd, sub="tap%d" % i)
        C.boot_to_launcher(sc, m)
        C.wait_or_fail(m, C.M_SYSTEMS, 120)
        C.goto_system(sc, m, "genesis")
        m.press("a", hold_ms=40, gap_ms=0)
        g = C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT)
        sc.check(g.group(3) == key, "tap %d: the cursor is on %s" % (i, key))
        if wait is None:        # nobody touches a button
            ref = C.wait_or_fail(m, pat, C.STEP_TIMEOUT).group(1)
            m.close()
            continue
        mark = m.mark()
        m.gsleep(wait)
        m.press("down", hold_ms=60, gap_ms=0)
        busy = not m.find_all(pat, since=0)
        try:
            m.wait(r'screen=games sys=genesis sel=1 ', 10, since=mark)
            seen = True
        except fq.Timeout:
            seen = False
        late.append(busy)
        sc.check(seen, "tap %d: a 60 ms tap %d ms after the list opened counts (%s)"
                 % (i, wait * 1000, "identification still at work" if busy else "identification over"))
        again = C.wait_or_fail(m, pat, C.STEP_TIMEOUT, since=0).group(1)
        sc.check(again == ref, "tap %d: identified as without the tap (%s, %s)" % (i, again, ref))
        m.close()
    sc.check(any(late), "tap: at least one tap fell into the identification (%s)" % late)
    return "3 taps during the identification counted"


# ---- nomem ------------------------------------------------------------------

def phase_nomem(sc):
    asd = boot_asd(sc, C.LAUNCHER)
    hog = build_memhog()
    have = roms()
    d = C.overlay("nomem")
    C.put(d, "system/cores/frog2000-gambatte", src=hog, mode=0o755)
    C.put(d, "system/cores/frog2000-gambatte.real", src=os.path.join(C.PLAYER_DIR, "frog2000-gambatte"), mode=0o755)
    link_or_copy(have["gbc/big4m.zip"], os.path.join(d, "rom", "gbc", "big4m-z.zip"))
    # 2 MiB: the player's copy fits below order 10, Gambatte's own (2 MiB +
    # 0x10000) does not: its operator new throws (oom.cpp)
    with open(os.path.join(d, "rom", "gbc", "big2m.gbc"), "wb") as f:
        f.write(bigroms.gbc(2 << 20, 0x06))
    img = C.image("s14-nomem", [C.sd_tree(), C.debug_overlay(), d], size="256M")
    m = sc.machine(img, asd, sub="nomem")
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 120)
    table = C.toast_table()
    want = C.expected_toast(table, status=5)
    rows = []
    for key in ["big4m-z", "big2m"]:
        since = m.cursor
        C.launch(sc, m, "gbc", key)
        ex = C.wait_or_fail(m, C.M_EXIT, 120, since=since)
        t = C.wait_or_fail(m, C.M_TOAST, C.STEP_TIMEOUT, since=since)
        m.gsleep(0.3)
        shot = m.screendump("nomem-%s-toast.png" % key, freeze=True)
        hog = marks_since(m, r"frog2000-test: memhog .*", since)
        why = marks_since(m, r"frog2000: (?:player exit status=\d+ reason=\S+|player (?:bad_alloc|core allocations).*|bad_alloc in the core|mem (?:stage|rombuf|drop)[^\n]*)", since)
        for x in hog + why:
            sc.log("%s: %s" % (key, x))
        sc.check(ex.group(1) == "5", "%s: player exit 5 (got %s)" % (key, ex.group(1)))
        sc.check(t.group(1) == want and want == "Not enough memory to load this game",
                 "%s: toast %r" % (key, t.group(1)))
        sc.check(any("reason=nomem" in x for x in why), "%s: the player's reason=nomem marker" % key)
        back = C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=ex.line.idx)
        sc.check(back.group(1) == "gbc", "%s: back on the GBC list" % key)
        rows.append((key, shot, [x for x in why if "rombuf" in x or "load-nomem" in x or "rom-failed" in x or
                                 "bad_alloc" in x]))
        mark = m.mark()
        m.press("b")
        C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark)
    m.gsleep(2.5)
    m.close()
    sc.check(any("rom-failed" in " ".join(r[2]) for r in rows if r[0] == "big4m-z"),
             "big4m-z: ROM buffer failed (C path)")
    sc.check(any("bad_alloc" in " ".join(r[2]) for r in rows if r[0] == "big2m"),
             "big2m: the core's own allocation failed (bad_alloc, oom.cpp)")
    other = nomem_cores(sc, asd, build_memhog())
    return "exit 5 + toast for %s; %s" % (", ".join(r[0] for r in rows), other)


# the other cores behind the wrapper: (system, core, rom, how it ends, the
# mark of what failed).  The Super NES core asks for four blocks, all below
# 4 MiB while the ROM is: gothicvania.sfc (512 KiB, FROG2000_TEST_ROMS) runs;
# big2m.sfc: the player's buffer of 2 MiB fits, the core's copy (2 MiB +
# 28 KiB) needs a block of 4 MiB; big4m.sfc: the player's buffer fails.
# The Genesis core likewise (2 MiB + 576 KiB).  Both come before gpSP: after that one the free memory is so torn that
# pieces that memhog cannot hold join to a block of 4 MiB again while the next player starts.
CORE_FAILED = "player core allocations failed="
ROM_FAILED = "mem stage=rom-failed"
NOMEM_CORES = [("snes", "snes", "snes/gothicvania.sfc", "runs", None),
               ("snes", "snes", "snes/big2m.sfc", "exit 5", CORE_FAILED),
               ("snes", "snes", "snes/big4m.sfc", "exit 5", ROM_FAILED),
               ("genesis", "genesis", "genesis/big2m.bin", "exit 5", CORE_FAILED),
               ("genesis", "genesis", "genesis/big4m.bin", "exit 5", ROM_FAILED),
               ("gba", "gpsp_multicore", "gba/big32m.gba", "exit 5", CORE_FAILED),
               ("nes", "quicknes", "nes/big1m.nes", "either", None)]


def nomem_cores(sc, asd, hog):
    """Every C core behind memhog: a failed allocation of the core itself
    (content.c's mmap record) ends in exit 5 and the toast, not a crash."""
    have = dict(roms())
    have["snes/big2m.sfc"] = os.path.join(sc.dir, "big2m.sfc")
    with open(have["snes/big2m.sfc"], "wb") as f:
        f.write(bigroms.snes(4))
    have["genesis/big2m.bin"] = os.path.join(sc.dir, "big2m.bin")
    with open(have["genesis/big2m.bin"], "wb") as f:
        f.write(bigroms.genesis(4))
    d = C.overlay("nomem-cores")
    for sys_id, core, rel, _, _ in NOMEM_CORES:
        C.put(d, "system/cores/frog2000-" + core, src=hog, mode=0o755)
        C.put(d, "system/cores/frog2000-%s.real" % core, src=os.path.join(C.PLAYER_DIR, "frog2000-" + core),
              mode=0o755)
        link_or_copy(have.get(rel) or os.path.join(bigroms.TEST_ROMS, rel), os.path.join(d, "rom", rel))
    img = C.image("s14-nomem-cores", [C.sd_tree(), C.debug_overlay(), d], size="256M")
    m = sc.machine(img, asd, sub="nomem-cores")
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 120)
    want = C.expected_toast(C.toast_table(), status=5)
    out = []
    for sys_id, core, rel, end, failed in NOMEM_CORES:
        key = os.path.splitext(os.path.basename(rel))[0]
        since = m.cursor
        C.launch(sc, m, sys_id, key)
        i, mm = m.wait_any([C.M_EXIT, C.M_PLAYER_FIRST], 180, since=since)
        hogm = marks_since(m, r"frog2000-test: memhog (?:exec_order|ready|child).*", since)
        why = marks_since(m, r"frog2000: (?:player exit status=\d+ reason=\S+|player core allocations.*|"
                             r"bad_alloc in the core|mem stage=(?:rom|load-nomem|loaded)[^\n]*)", since)
        for x in hogm + why:
            sc.log("%s %s: %s" % (core, key, x))
        if i == 1:
            sc.check(end != "exit 5", "%s %s: the game ran despite memhog" % (core, key))
            out.append("%s %s ran" % (core, key))
            quit_game(sc, m)
        else:
            t = C.wait_or_fail(m, C.M_TOAST, C.STEP_TIMEOUT, since=since)
            m.gsleep(0.3)
            m.screendump("nomem-%s-%s-toast.png" % (core, key), freeze=True)
            sc.check(end != "runs", "%s %s: runs without a block of 4 MiB (exit %s; %s)" % (
                core, key, mm.group(1), why[-3:]))
            sc.check(mm.group(1) == "5", "%s %s: player exit 5, not a crash (got %s; %s)" % (
                core, key, mm.group(1), why[-3:]))
            sc.check(t.group(1) == want, "%s %s: toast %r" % (core, key, t.group(1)))
            sc.check(any("reason=nomem" in x for x in why), "%s %s: reason=nomem marker" % (core, key))
            fail = [x for x in why if (failed or CORE_FAILED) in x]
            sc.check(fail or not failed, "%s %s: \"%s\" recorded (%s)" % (core, key, failed, why[-3:]))
            out.append("%s %s exit 5 (%s)" % (core, key, fail[-1].split("frog2000: ")[-1] if fail else "-"))
        mark = m.mark()
        m.press("b")
        C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark)
    m.close()
    return "; ".join(out)


# ---- exec -------------------------------------------------------------------

def phase_exec(sc):
    """No free block for the player's image: no execve, the toast (launcher
    and bench), the game starts once memory is back."""
    asd = boot_asd(sc, C.LAUNCHER)
    hog = build_memhog()
    have = roms()
    d = C.overlay("exec")
    C.put(d, "system/memhog-mode", data="bg 25\n")
    C.put(d, "system/cores/frog2000-quicknes", src=hog, mode=0o755)
    C.put(d, "system/cores/frog2000-genesis", src=os.path.join(C.PLAYER_DIR, "frog2000-genesis"), mode=0o755)
    C.put(d, "system/cores/frog2000-gambatte", src=os.path.join(C.PLAYER_DIR, "frog2000-gambatte"), mode=0o755)
    for rel in ("nes/big1m.nes", "genesis/big4m.bin", "gbc/big4m.gbc"):
        link_or_copy(have[rel], os.path.join(d, "rom", rel))
    b = C.overlay("exec-bench")
    C.put(b, "bench/bin/frogbench-run", src=os.path.join(C.BENCH_DIR, "frogbench-run"), mode=0o755)
    C.put(b, "bench/bin/frogbench-memhogbg-x", src=hog, mode=0o755)
    for n in ("frogbench-genesis-frog2000", "frogbench-quicknes-frog2000"):
        C.put(b, "bench/bin/" + n, src=os.path.join(C.BENCH_DIR, n), mode=0o755)
    os.makedirs(os.path.join(b, "bench/results"), exist_ok=True)
    jobs = ['frogbench-memhogbg-x "rom:nes/big1m.nes"\n', job("player:genesis", "genesis/big4m.bin"),
            job("frogbench-genesis-frog2000", "genesis/big4m.bin", True),
            job("frogbench-quicknes-frog2000", "nes/big1m.nes", True)]
    C.put(b, "bench/exec.fbench", data="".join(jobs))
    img = C.image("s14-exec", [C.sd_tree(), C.debug_overlay(), d, b], size="256M")
    m = sc.machine(img, asd, sub="exec")
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 120)
    want = C.expected_toast(C.toast_table(), status=5)
    # 1. the hog, started through a "game"
    since = m.cursor
    C.launch(sc, m, "nes", "big1m")
    ex = C.wait_or_fail(m, C.M_EXIT, 120, since=since)
    sc.check(ex.group(1) == "0", "the background hog started (wrapper exit %s)" % ex.group(1))
    held = C.wait_or_fail(m, r"frog2000-test: memhog bg holding .*", 30, since=since)
    sc.log(held.text)
    mark = m.mark()
    m.press("b")
    C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark)
    # 2. the Genesis player cannot be exec'd: the toast, no player start
    since = m.cursor
    C.launch(sc, m, "genesis", "big4m")
    ex = C.wait_or_fail(m, C.M_EXIT, 120, since=since)
    t = C.wait_or_fail(m, C.M_TOAST, C.STEP_TIMEOUT, since=since)
    m.gsleep(0.3)
    m.screendump("exec-toast.png", freeze=True)
    skipped = marks_since(m, r"frog2000: player exec skipped.*", since)
    started = marks_since(m, r"frog2000: player start .*", since)
    sc.check(ex.group(1) == "5" and t.group(1) == want, "exec refused: exit %s toast %r" % (ex.group(1), t.group(1)))
    sc.check(skipped and not started, "no execve (%s; player start %s)" % (skipped, started))
    back = C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=ex.line.idx)
    sc.check(back.group(1) == "genesis", "back on the Genesis list")
    # 3. the hog ends: the game starts
    C.wait_or_fail(m, r"frog2000-test: memhog bg done", 120, since=since)
    mark = m.mark()
    m.press("b")
    C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark)
    C.launch(sc, m, "genesis", "big4m")
    C.first_frame(sc, m, "exec-after")
    quit_game(sc, m)
    mark = m.mark()
    m.press("b")
    C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark)
    # 4. the bench
    C.goto_system(sc, m, r"bench\w*")
    mark = m.mark()
    m.press("a")
    C.wait_or_fail(m, r"frog2000: screen=bench", C.STEP_TIMEOUT, since=mark)
    mark = m.mark()
    m.press("a")
    C.wait_or_fail(m, r"frog2000: launch bench", C.STEP_TIMEOUT, since=mark)
    C.wait_or_fail(m, r"frog2000: screen=", 1200, since=mark + 1)
    m.close()
    names = fq.ls(img, "/bench/results") or []
    got = sorted(n for n in names if n.lower().startswith("exec-"))
    sc.check(got, "exec bench results written (%s)" % names)
    res = os.path.join(sc.dir, "results-exec.txt")
    fq.pull(img, "/bench/results/" + got[-1], res)
    with open(res, errors="replace") as f:
        _, jl = parse_results(f.read())
    st = [(j["line"].split()[0], j["status"]) for j in jl]
    sc.log("exec bench: %s" % st)
    sc.check([x[1] for x in st[1:]] == ["nomem", "nomem", "ok"],
             "bench: genesis player and headless nomem, quicknes ok (%s)" % st)
    return "launcher: toast, no execve, starts after; bench: %s" % ", ".join("%s=%s" % x for x in st[1:])


# ---- hold -------------------------------------------------------------------

def phase_hold(sc, mode="hold12", want=" o12=1"):
    """hold12: one free 16 MiB block: the 8 MiB GBC ROM's buffer must leave
    it to Gambatte's copy (plain: content_read, zipped: content_unzip).
    two12: two free 16 MiB blocks and no 8 MiB block: the buffer splits one,
    and reading the ROM must not leave page cache in the other."""
    asd = boot_asd(sc, C.LAUNCHER)
    hog = build_memhog()
    have = roms()
    d = C.overlay(mode)
    C.put(d, "system/memhog-mode", data=mode + "\n")
    C.put(d, "system/cores/frog2000-gambatte", src=hog, mode=0o755)
    C.put(d, "system/cores/frog2000-gambatte.real", src=os.path.join(C.PLAYER_DIR, "frog2000-gambatte"), mode=0o755)
    for rel in ("gbc/big8m.gbc", "gbc/big8m.zip"):
        link_or_copy(have[rel], os.path.join(d, "rom", card_name(rel)))
    if mode == "two12":
        # page cache for memhog to fill the movable free lists with
        link_or_copy(have["gba/big32m.gba"], os.path.join(d, "system", "memhog-fill"))
    img = C.image("s14-" + mode, [C.sd_tree(), C.debug_overlay(), d], size="256M")
    out = []
    two12_reached = []
    # a fresh boot for each: the free lists memhog arranges depend on it
    for key in ("big8m", "big8m-z"):
        m = sc.machine(img, asd, sub=mode + "-" + key)
        C.boot_to_launcher(sc, m)
        C.wait_or_fail(m, C.M_SYSTEMS, 120)
        since = m.cursor
        C.launch(sc, m, "gbc", key)
        i, mm = m.wait_any([C.M_EXIT, C.M_PLAYER_FIRST], 240, since=since)
        notes = marks_since(m, r"frog2000-test: memhog (?:start|hold12|two12|child).*|frog2000: (?:mem (?:stage|rombuf|"
                               r"drop)[^\n]*|player exit status=\d+ reason=\S+|bad_alloc in the core)", since)
        for x in notes:
            sc.log("%s %s: %s" % (mode, key, x))
        ready = [x for x in notes if "%s ready free_kb" % mode in x]
        sc.check(ready and want in ready[-1], "%s %s: memhog left%s (%s)" % (mode, key, want, ready))
        nomem = i != 1 and [x for x in notes if "reason=nomem" in x]
        if mode == "two12" and nomem:
            # Gambatte's own small allocations (its 128 KiB cartridge RAM)
            # come before its 8.2 MiB copy; with no small unmovable block
            # free the kernel serves them from the largest free block of
            # another type, which can be the last 16 MiB block (seen on
            # an unzipped card, plain big8m).  The player
            # cannot steer that (docs/design.md §2); what it must do then is end
            # with exit 5 and the toast, not crash.  Recorded, allowed.
            sc.log("%s %s: the game did not fit (exit 5, not enough memory): the core's own "
                   "allocations split the last 16 MiB block (%s)" % (mode, key, notes[-3:]))
        else:
            sc.check(i == 1, "%s %s: the game runs (got %s; %s)" % (mode, key, mm.group(0), notes[-3:]))
        if mode == "two12":
            # the rule this phase guards: reading the ROM (plain: content_read
            # through frog_read_nocache, zipped: inflated from 16 KiB reads)
            # leaves no page cache behind: cached_kb at stage=rom is not above
            # its value at stage=start (an 8 MiB ROM left in the cache would
            # add 8192 kB).  Whether the second 16 MiB block is still whole
            # at stage=rom is recorded, not required: between the two marks
            # come retro_init (Gambatte's ~4.5 MB of buffers) and the ROM
            # buffer, anonymous allocations whose placement is the kernel's
            # (the integration verifier saw o12 2 -> 0 with
            # cached_kb unchanged in 3 of 5 runs, 2 -> 1 in the others; the
            # game ended with exit 5 and the toast either way).  The page
            # cache is the part a Frog2000 change can break, and t_zip's
            # mincore checks and the zip mutations guard it too.
            st0 = [x for x in notes if "stage=start " in x]
            rm0 = [x for x in notes if "stage=rom " in x]

            def kb(x, f):
                g = re.search(r" %s=(\d+)" % f, x)
                return int(g.group(1)) if g else -1
            sc.check(bool(st0 and rm0) and 0 <= kb(rm0[-1], "cached_kb") <= kb(st0[-1], "cached_kb"),
                     "%s %s: the ROM read left no page cache (cached_kb %s -> %s)"
                     % (mode, key, kb(st0[-1], "cached_kb") if st0 else None,
                        kb(rm0[-1], "cached_kb") if rm0 else None))
            if st0 and rm0 and " o12=2" in st0[-1]:
                second = " o12=1" in rm0[-1]
                sc.log("%s %s: second 16 MiB block at stage=rom: %s (%s -> %s)"
                       % (mode, key, "still free" if second else
                          "split by the core's or the ROM buffer's anonymous allocations "
                          "(no page cache: recorded, allowed)", st0[-1], rm0[-1]))
            # the case of the s14 ui failure: two 16 MiB blocks and no 8 MiB
            # block when the player starts (frog_mem_rom_fits: no drop).
            # Whether the player's own start-up (its execve, first
            # mappings) leaves that layout depends on the pageblock types
            # memhog's blocks got on this boot, which memhog cannot choose:
            # the integration and the memory verifier saw it
            # missed on the full card (a 16 MiB block split before
            # stage=start, then a drop).  So the precondition is recorded,
            # not required; the game must run either way.  The rule it
            # guards (a ROM read leaves no page cache) is also covered by
            # lib t_zip's mincore checks and the zip mutations.
            st = [x for x in notes if "stage=start " in x]
            reached = bool(st and " o11=0 " in st[-1] and " o12=2" in st[-1] and
                           not [x for x in notes if "drop_caches" in x])
            sc.log("%s %s: precondition (player start with o11=0 o12=2, no page-cache drop) %s (%s)"
                   % (mode, key, "REACHED" if reached else "NOT REACHED: this run does not exercise the "
                      "two-16-MiB case", st))
            two12_reached.append("%s=%s" % (key, "yes" if reached else "no"))
        rom = [x for x in notes if "stage=rom " in x]
        out.append("%s: %s" % (key, rom[-1].split("stage=rom ")[1] if rom else "-"))
        if i == 1:
            quit_game(sc, m)
        else:
            sc.check(m.wait(r"frog2000: toast text=\"Not enough memory to load this game\"", 30, since=since)
                     is not None, "%s %s: the toast \"Not enough memory\"" % (mode, key))
        m.close()
    if two12_reached:
        out.append("two-16-MiB layout at player start: " + ", ".join(two12_reached))
    return "8 MiB GBC with%s: " % want + "; ".join(out)


# ---- cut --------------------------------------------------------------------

def cut(m):
    try:
        m.qmp("stop")
    except Exception:
        pass
    m.close()


def phase_cut(sc):
    asd = boot_asd(sc, C.LAUNCHER)
    notes = []
    # 1. bench: cut while job 2 extracts the 32 MiB GBA zip to /bench/tmp
    b = C.overlay("cut-bench")
    C.put(b, "bench/bin/frogbench-run", src=os.path.join(C.BENCH_DIR, "frogbench-run"), mode=0o755)
    for n in ["frogbench-gambatte-frog2000", "frogbench-gpsp_multicore-frog2000"]:
        C.put(b, "bench/bin/" + n, src=os.path.join(C.BENCH_DIR, n), mode=0o755)
    os.makedirs(os.path.join(b, "bench/results"), exist_ok=True)
    C.put(b, "bench/a.fbench", data=job("frogbench-gambatte-frog2000", "gbc/big4m.gbc", True) +
          job("frogbench-gpsp_multicore-frog2000", "gba/big32m.zip", True))
    pt = players_tree(C.PLAYER_DIR, ["gambatte", "gpsp_multicore"], "players-cut")
    img = C.image("s14-cut", [C.sd_tree(), C.debug_overlay(), rom_tree(["gbc/big4m.gbc", "gba/big32m.zip"]),
                              pt, b], size="512M")
    m = sc.machine(img, asd, sub="cut-bench")
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 120)
    C.goto_system(sc, m, r"bench\w*")
    mark = m.mark()
    m.press("a")
    C.wait_or_fail(m, r"frog2000: screen=bench", C.STEP_TIMEOUT, since=mark)
    mark = m.mark()
    m.press("a")
    C.wait_or_fail(m, r"bench job end n=1 ", 600, since=mark)
    m.gsleep(0.5)
    cut(m)
    left = fq.ls(img, "/bench/tmp") or []
    rc, out = fq.fsck(img, sc.dir)
    with open(os.path.join(sc.dir, "fsck-cut-bench.txt"), "w") as f:
        f.write(out)
    notes.append("bench cut: /bench/tmp %s, fsck rc=%d" % (left, rc))
    sc.log(notes[-1])
    # plant a leftover too, so the cleanup is tested whatever the cut left
    t = os.path.join(sc.dir, "leftover.bin")
    with open(t, "wb") as f:
        f.write(b"\0" * 65536)
    fq.mtools(["mcopy", "-o", "-i", fq.mspec(img), t, "::/bench/tmp/planted.gba"], check=False)
    fq.mtools(["mmd", "-i", fq.mspec(img), "::/system/cache"], check=False)
    fq.mtools(["mmd", "-i", fq.mspec(img), "::/system/cache/rom"], check=False)
    fq.mtools(["mcopy", "-o", "-i", fq.mspec(img), t, "::/system/cache/rom/rom.gba"], check=True)
    sc.check("planted.gba" in (fq.ls(img, "/bench/tmp") or []), "leftover planted in /bench/tmp")
    # 2. boot again: a short bench run (job 1 only via b.fbench) cleans /bench/tmp
    tb = os.path.join(sc.dir, "b.fbench")
    with open(tb, "w") as f:
        f.write(job("frogbench-gambatte-frog2000", "gbc/big4m.gbc", True))
    fq.mtools(["mdel", "-i", fq.mspec(img), "::/bench/a.fbench"], check=True)
    fq.mtools(["mcopy", "-o", "-i", fq.mspec(img), tb, "::/bench/b.fbench"], check=True)
    m = sc.machine(img, asd, sub="cut-bench-2")
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 120)
    C.goto_system(sc, m, r"bench\w*")
    mark = m.mark()
    m.press("a")
    C.wait_or_fail(m, r"frog2000: screen=bench", C.STEP_TIMEOUT, since=mark)
    mark = m.mark()
    m.press("a")
    C.wait_or_fail(m, r"frog2000: launch bench", C.STEP_TIMEOUT, since=mark)
    C.wait_or_fail(m, r"frog2000: screen=", 1200, since=mark + 1)
    # 3. the player start removes the SD fallback's leftover
    since = m.cursor
    mark = m.mark()
    m.press("b")
    C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark)
    C.launch(sc, m, "gbc", "big4m")
    C.first_frame(sc, m, "cut-player")
    rm = marks_since(m, r"frog2000: rom tmp removed leftover .*", since)
    quit_game(sc, m)
    m.close()
    left2 = fq.ls(img, "/bench/tmp") or []
    left3 = fq.ls(img, "/system/cache/rom") or []
    sc.check(not left2, "next bench run removed /bench/tmp leftovers (%s)" % left2)
    sc.check(rm and not left3, "next player start removed /system/cache/rom leftovers (%s, %s)" % (rm, left3))
    # 4. cut during the player's SD extraction (forced), then the next start
    t2 = C.overlay("cut-sdflag")
    C.put(t2, "system/frog2000-test-rom-sd", data="test\n")
    img2 = C.image("s14-cut2", [C.sd_tree(), C.debug_overlay(), rom_tree(["gba/big32m.zip", "gbc/big4m.gbc"]),
                                pt, t2], size="512M")
    m = sc.machine(img2, asd, sub="cut-player")
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 120)
    C.open_system(sc, m, "gba")
    C.goto_game(sc, m, "big32m-z")
    mark = m.mark()
    m.press("a")
    C.wait_or_fail(m, r"frog2000: rom extract bytes=\d+ to=sd", 120, since=mark)
    m.gsleep(1.0)
    cut(m)
    part = fq.ls(img2, "/system/cache/rom") or []
    rc, out = fq.fsck(img2, sc.dir)
    with open(os.path.join(sc.dir, "fsck-cut-player.txt"), "w") as f:
        f.write(out)
    notes.append("player cut: /system/cache/rom %s, fsck rc=%d" % (part, rc))
    sc.log(notes[-1])
    m = sc.machine(img2, asd, sub="cut-player-2")
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 120)
    since = m.cursor
    C.launch(sc, m, "gbc", "big4m")
    C.first_frame(sc, m, "cut-player-2")
    rm = marks_since(m, r"frog2000: rom tmp removed leftover .*", since)
    quit_game(sc, m)
    m.close()
    left4 = fq.ls(img2, "/system/cache/rom") or []
    sc.check(not left4, "after the player cut: leftover removed by the next start (%s; %s)" % (rm, left4))
    if part:
        sc.check(rm, "the cut left a partial file and the next start removed it (%s)" % rm)
    return "; ".join(notes)


QEMU_USER = os.environ.get("FROG2000_QEMU_USER",
                           FROG2000 + "/build/in/qemu-user/inst/bin/qemu-mipsel")


def phase_headless(sc):
    """Headless frogbench out of memory: exit 5 (FROG_EXIT_NOMEM), not
    SIGABRT.  qemu-mipsel -R caps the guest address space: 36 MiB leaves
    room for the 8 MiB ROM buffer but not for Gambatte's own copy (bad_alloc
    in the core, player/oom.cpp); 24 MiB is too small for the ROM buffer.
    And what the superfx phase looks for: with ever less room there is a
    place where only the tables of the chip's translator do not fit; the game
    runs with the same hash, and frogbench says that something failed."""
    if not os.access(QEMU_USER, os.X_OK):
        raise C.Skip("qemu-mipsel absent: " + QEMU_USER)
    qdir = os.environ.get("FROG2000_BENCH_QEMU_DIR", os.path.join(C.OUT, "bench", "qemu"))
    fb = os.path.join(qdir, "frogbench-gambatte-frog2000")
    snes = os.path.join(qdir, "frogbench-%s-frog2000" % C.CORES["snes"])
    for x in (fb, snes):
        if not os.path.isfile(x):
            raise C.Skip("qemu frogbench absent: " + x)
    rom = roms()["gbc/big8m.gbc"]
    out = []
    for cap, want in (("0x2400000", "the core's operator new"), ("0x1800000", "no memory for the ROM buffer")):
        d = os.path.join(sc.dir, "headless-" + cap)
        shutil.rmtree(d, ignore_errors=True)
        for x in ("bios", "save"):
            os.makedirs(os.path.join(d, x))
        p = subprocess.run([QEMU_USER, "-cpu", "24Kc", "-R", cap, fb, rom, "--frog2000", "--warmup=1", "--frames=2",
                            "--system=" + d + "/bios", "--save=" + d + "/save"], cwd=d,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=600)
        text = p.stdout.decode(errors="replace")
        with open(d + ".log", "w") as f:
            f.write(text)
        last = text.strip().splitlines()[-2:]
        sc.check(p.returncode == 5, "headless -R %s (%s): exit 5, not SIGABRT (got %d; %s)" %
                 (cap, want, p.returncode, last))
        sc.check("frogbench: not enough memory to load this game" in text, "headless -R %s: message" % cap)
        if "ROM buffer" in want:
            sc.check(want in text, "headless -R %s: the ROM buffer failed (%s)" % (cap, last))
        else:
            sc.check("cannot read" not in text, "headless -R %s: the ROM buffer fitted" % cap)
        out.append("-R %s exit %d" % (cap, p.returncode))
    d = os.path.join(sc.dir, "headless-superfx")
    shutil.rmtree(d, ignore_errors=True)
    for x in ("bios", "save"):
        os.makedirs(os.path.join(d, x))
    superfx_rom(d + "/superfx.sfc")
    full, seen = None, []
    for cap in [0] + list(range(0x1400000, 0xe00000, -0x80000)):
        p = subprocess.run([QEMU_USER, "-cpu", "24Kc"] + (["-R", hex(cap)] if cap else []) +
                           [snes, d + "/superfx.sfc", "--frog2000", "--warmup=60", "--frames=300",
                            "--system=" + d + "/bios", "--save=" + d + "/save"], cwd=d,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=600)
        text = p.stdout.decode(errors="replace")
        hsh = next((ln for ln in text.splitlines() if ln.startswith("hash=v2 ")), None)
        failed = "allocations failed" in text
        if not cap:
            full = hsh
            sc.check(p.returncode == 0 and hsh and not failed,
                     "headless superfx: no failure with all the room (%s)" % hsh)
            continue
        if p.returncode:
            break
        sc.check(hsh == full, "headless superfx -R %#x: the same hash (%s)" % (cap, hsh))
        if failed:
            seen.append("%#x" % cap)
    sc.check(seen, "headless superfx: tables that do not fit are reported, the hash stays (-R %s)" % " ".join(seen))
    out.append("superfx without its tables at -R %s" % " ".join(seen))
    return "; ".join(out)


def phase_late(sc):
    """A crash after the first frame is a crash, even when one of the core's
    mappings failed at startup and the core went on without it (gpSP with
    fewer gamepak buffers on a fragmented device): exit 128 + 11, not 5.
    The qemu (FROG_HOST) player under qemu-mipsel; FROG_HOST_ALLOC_FAIL
    makes content.c record one failed mapping as the core starts (a malloc
    in the qemu build is no mmap of the player's, so a real one is not
    seen there); SIGSEGV is sent once 60 frames have run."""
    if not os.access(QEMU_USER, os.X_OK):
        raise C.Skip("qemu-mipsel absent: " + QEMU_USER)
    qp = os.path.join(os.environ.get("FROG2000_PLAYER_QEMU_DIR", os.path.join(C.PLAYER_DIR, "qemu")),
                      "frog2000-gambatte")
    if not os.path.isfile(qp):
        raise C.Skip("qemu player absent: " + qp)
    rom = roms()["gbc/big4m.gbc"]
    out = []
    for tag, env in (("tolerated", {"FROG_HOST_ALLOC_FAIL": "1048576"}), ("control", {})):
        d = os.path.join(sc.dir, "late-" + tag)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(os.path.join(d, "fb"))
        e = dict(os.environ, FROG_HOST_DEBUG="1", FROG_HOST_MARK_FILE=d + "/log",
                 FROG_HOST_FRAME_LOG=d + "/log", FROG_HOST_KMSG=d + "/kmsg", FROG_HOST_FB_DIR=d + "/fb",
                 FROG_HOST_HANG_S="60", FROG_HOST_STOP_FRAME="100000", **env)
        with open(d + "/out", "w") as fo:
            p = subprocess.Popen([QEMU_USER, "-cpu", "24Kc", qp, "--system=gbc", "--rom=" + rom,
                                  "--key=big4m", "--name=big4m"], cwd=d, env=e, stdout=fo,
                                 stderr=subprocess.STDOUT)
            t0, n = time.monotonic(), 0
            while p.poll() is None and time.monotonic() - t0 < 300:
                try:
                    with open(d + "/log") as f:
                        n = sum(1 for ln in f if ln.startswith("f="))
                except OSError:
                    n = 0
                if n >= 60:
                    p.send_signal(signal.SIGSEGV)
                    break
                time.sleep(0.2)
            try:
                rc = p.wait(timeout=60)
            except subprocess.TimeoutExpired:
                p.kill()
                rc = p.wait()
        with open(d + "/log", errors="replace") as f:
            marks = [ln.strip() for ln in f if ln.startswith("frog2000: ")]
        kmsg = open(d + "/kmsg", errors="replace").read() if os.path.isfile(d + "/kmsg") else ""
        sc.check(n >= 60, "late %s: the game ran 60 frames before the crash (%d)" % (tag, n))
        sc.check(rc == 128 + 11, "late %s: a crash after the first frame exits 139, not 5 (got %s; %s)" % (
            tag, rc, marks[-2:]))
        sc.check("fatal signal=11" in kmsg and "not enough memory" not in kmsg,
                 "late %s: reported as a crash, not as out of memory" % tag)
        tol = [m for m in marks if "player core allocations failed=1 first_bytes=1048576 tolerated" in m]
        sc.check(bool(tol) == bool(env), "late %s: the tolerated failure is marked at the first frame (%s)" % (
            tag, tol))
        out.append("%s exit %s" % (tag, rc))
    return "; ".join(out)


def body(sc, a):
    C.need_dev_image()
    out = []
    phases = a.phase.split(",")
    if "old" in phases:
        if not a.old:
            raise C.Skip("--phase=old needs --old DIR")
        out.append("old: " + phase_old(sc, a.old, a.quick))
    if "bench" in phases:
        out.append("bench: " + phase_bench(sc, a.quick))
    if "superfx" in phases:
        out.append("superfx: " + phase_superfx(sc))
    if "ui" in phases:
        out.append("ui: " + phase_ui(sc))
        out.append("sd: " + phase_sdfallback(sc))
    if "tap" in phases:
        out.append("tap: " + phase_tap(sc))
    if "nomem" in phases:
        out.append("nomem: " + phase_nomem(sc))
    if "exec" in phases:
        out.append("exec: " + phase_exec(sc))
    if "hold" in phases:
        out.append("hold: " + phase_hold(sc))
    if "two12" in phases:
        out.append("two12: " + phase_hold(sc, "two12", " o11=0 o12=2"))
    if "cut" in phases:
        out.append("cut: " + phase_cut(sc))
    if "headless" in phases:
        out.append("headless: " + phase_headless(sc))
    if "late" in phases:
        out.append("late: " + phase_late(sc))
    return " | ".join(out)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--phase", default="bench,superfx,ui,tap,nomem,exec,hold,two12,cut,headless,late")
    ap.add_argument("--old", help="unpacked shipped card (bench/bin, system/cores, bios/BISRV.ASD)")
    ap.add_argument("--quick", action="store_true", help="fewer bench jobs")
    ap.add_argument("--name", default=None)
    a = ap.parse_args()
    name = a.name or ("s14-bigrom" + ("-old" if a.phase == "old" else "") + ("-quick" if a.quick else ""))
    C.Scenario(name, "large ROMs plain and zipped").run(lambda sc: body(sc, a))
