#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/cost.py [--at F] [--frames N] [--script FILE] [--functions] GAME...: what a picture costs in the simple and in the fast core.

Milliseconds a picture on the console, from the model in docs/hardware.md (instructions, misses of both caches, lines
written back), not measured on one.  N/2 pictures after picture F count.  The parts:

  processor   the 65816, the time, DMA and HDMA, registers (machine.c, cpu.h, cpu_mips); of it, the assembly alone
  picture     ppu.c or painter.c
  sound       the SPC700 and the sound chip (apu.c and dsp.c, or sound.c)
  chip        chips/*, if there are any
  other       memset and memcpy of the C library, and the program around the core

With --functions the list of the fast core, too: file:function, in several lines where layout/ has cut a function.

Needs the toolchain and qemu with plugins (tools/fetch.sh, tools/pr-qemu.sh), and libretro.h (build.sh).
"""
import argparse
import glob
import os
import re
import struct
import subprocess
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
SRC, TOP = os.path.dirname(HERE), os.path.abspath(HERE + "/../../..")
OUT = os.environ.get("OUT", TOP + "/build/frog2000-snes") + "/cost"
QEMU = os.environ.get("QEMU_PREFIX", TOP + "/build/in/qemu-pr/inst")
CROSS = TOP + "/build/in/toolchain/mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-"
FLAGS = "-O2 -EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC -fomit-frame-pointer -ffast-math -fno-strict-aliasing".split()
PARTS = {"machine": "processor", "cart": "processor", "round": "processor", "apu": "sound", "dsp": "sound", "sound": "sound", "ppu": "picture", "painter": "picture",
         "ppu_ports": "processor", "libretro": "picture", "painter_mips": "picture", "sound_mips": "sound", "spc_mips": "sound"}
ASM = ("painter_mips", "sound_mips", "spc_mips")
CHIPS = sorted(glob.glob(SRC + "/chips/*.c"))
SOUND = r"_?_?(sig)?(long|set)jmp|__sigsetjmp.*|__sigjmp_save|__udivdi3|__umoddi3"  # of the C library, asked for by apu.c


def run(*cmd):
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode:
        raise SystemExit(p.stderr)
    return p.stdout


def names(d):
    """Of the program in d: address -> file:function.  The same name can be in several files, and layout/ cuts functions
    in pieces, so the list of the linker says which file it is."""
    at = {int(m[1], 16): m[2] for m in re.finditer(r"^(\w+) (?:[tTwW](?= [^$.])|[bB](?= \w+_made_code$)) (\S+)$", run(CROSS + "nm", d + "/run"), re.M)}
    text = re.sub(r"^ (\.text\S*)\n +", r" \1 ", open(d + "/map").read(), flags=re.M)
    for m in re.finditer(r"^ \.text(\S*) +0x(\w+) +0x(\w+) (\S+)\.o$", text, re.M):
        first, size = int(m[2], 16), int(m[3], 16)
        if size and m[4].startswith(d + "/"):
            at.setdefault(first, re.sub(r"\.\d+$", "", m[1][1:]) or "text")
            for a in [a for a in at if first <= a < first + size]:
                at[a] = os.path.basename(m[4]) + ":" + at[a]
    return at


def build(cpu):
    d = f"{OUT}/{cpu}"
    os.makedirs(d, exist_ok=True)
    more, objects, part = ["-DCPU_ASM", "-DPAINTER", "-DPAINTER_ASM", "-DFAST_SOUND", "-DSOUND_ASM"] if cpu == "asm" else [], [], dict(PARTS)
    inc = ["-I" + SRC, "-I" + d, f"-I{TOP}/build/in/deps/libretro-common/include", f"-I{TOP}/lib/include"]
    if cpu == "asm":
        with open(d + "/cpu_mips.S", "w") as f:
            f.write(run("python3", SRC + "/cpu_mips.py", d + "/cpu_mips_regs.h", SRC + "/layout/places.txt"))
        run(CROSS + "gcc", *FLAGS, "-c", d + "/cpu_mips.S", "-o", d + "/cpu_mips.o")
        objects.append(d + "/cpu_mips.o")
        for n in ASM:
            objects.append(f"{d}/{n}.o")
            run(CROSS + "gcc", *FLAGS, "-c", f"{SRC}/{n}.S", "-o", objects[-1])
    for n in CHIPS + sorted(glob.glob(SRC + "/chips/*.S")):
        name = os.path.basename(n)[:-2] + ("_S" if n.endswith(".S") else "")
        part[name] = "chip"
        if name.endswith("_S"):
            objects.append(f"{d}/{name}.o")
            run(CROSS + "gcc", *FLAGS, *inc, "-c", n, "-o", objects[-1])
    for n in CHIPS + [f"{SRC}/{p}.c" for p in PARTS if p not in ASM + (("ppu", "apu", "dsp") if cpu == "asm" else ("painter", "sound", "round"))] + [TOP + "/tools/pr-run.c", TOP + "/lib/src/frog_coreopts.c"]:
        name = os.path.basename(n)[:-2]
        objects.append(f"{d}/{name}.o")
        flags = [*FLAGS, *more, "-w", '-DPR_CORE="snes"', *inc]
        if cpu == "asm" and name in part:          # as build.sh, for the order of the functions
            run("env", "X=" + CROSS, "sh", SRC + "/layout/cc.sh", objects[-1], n, *flags)
        else:
            run(CROSS + "gcc", *flags, "-c", n, "-o", objects[-1])
    wrap = ["-Wl,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime", f"-Wl,-Map={d}/map"]
    if cpu == "asm":
        with open(d + "/order", "w") as f:
            f.write(run("python3", SRC + "/layout/order.py", SRC + "/layout/places.txt", CROSS + "readelf", *objects))
        wrap.append(f"-Wl,--section-ordering-file={d}/order")
    run(CROSS + "gcc", *FLAGS, "-static", "-no-pie", *wrap, "-o", d + "/run", *objects, "-lm")
    syms = run(CROSS + "nm", "-n", d + "/run")
    with open(d + "/syms", "w") as f:  # the assembly is copied to behind the program
        f.write("".join("%08x t %s\n" % i for i in sorted(names(d).items())) + re.search(r"^(\w+) \w _end$", syms, re.M)[1] + " t in_assembly\n")
    for m in re.finditer(r"^\w+ [bB] (\w+_made_code)$", syms, re.M):      # what a chip translates lies there
        part[m[1]] = "chip"
    return cpu, part, re.search(r"^(\w+) \w pr_frame$", syms, re.M)[1]


def ms(c):
    return (1.65 * c[0] + 171 * c[1] + 108 * c[2] + 41 * c[3] + 141 * c[4]) / 918000


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--at", type=int, default=400)
    a.add_argument("--frames", type=int, default=20)
    a.add_argument("--script")
    a.add_argument("--functions", action="store_true")
    a.add_argument("game", nargs="+")
    a = a.parse_args()
    os.makedirs(OUT, exist_ok=True)
    glib = run("pkg-config", "--cflags", "--libs", "glib-2.0").split()
    run("gcc", "-O2", "-shared", "-fPIC", f"-I{QEMU}/include", SRC + "/step1/cost-by-function.c", "-o", OUT + "/cost.so", *glib)
    pool = ThreadPoolExecutor(os.cpu_count())
    sides = list(pool.map(build, ("c", "asm")))
    qemu = ["setarch", "-R", QEMU + "/bin/qemu-mipsel", "-cpu", "24Kc"]

    def one(game):
        state = f"{OUT}/{os.path.basename(game)}.state"
        p = subprocess.run([*qemu, OUT + "/asm/run", game, "--frames=%d" % (a.at + 1), "--save=%d" % a.at,
                            *(["--script=" + a.script] if a.script else [])], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout
        i = 0
        while i + 16 <= len(p):
            _, kind, _, n = struct.unpack_from("<4I", p, i)
            if kind == ord("S"):
                with open(state, "wb") as f:
                    f.write(p[i + 16 : i + 16 + n])
            i += 16 + n
        if not os.path.exists(state):
            return None
        out = []
        for cpu, part, at in sides:
            t = subprocess.run([*qemu, "-plugin", f"{OUT}/cost.so,frame={at},syms={OUT}/{cpu}/syms", "-d", "plugin", f"{OUT}/{cpu}/run", game,
                                "--quiet", f"--frames={a.frames}", "--load=" + state], capture_output=True, text=True).stderr
            s = {"processor": 0, "sound": 0, "picture": 0, "other": 0, "assembly": 0, "chip": 0}
            if a.functions and cpu == "asm":
                print(t)
            rows = list(re.finditer(r"^P (\S+) +[\d.]+ ms +(\d+) insns +(\d+) code +(\d+) load +(\d+) store +(\d+) back$", t, re.M))
            if not rows:
                raise SystemExit("cost-by-function.c counted nothing, or writes its lines in another way\n" + t[-500:])
            for m in rows:
                c = ms([int(x) for x in m.groups()[1:]])
                if m[1] == "in_assembly":
                    s["assembly"] += c
                    s["processor"] += c
                else:
                    s["sound" if re.fullmatch(SOUND, m[1]) else part.get(m[1].split(":")[0], "other")] += c
            out.append(s)
        os.remove(state)
        return out

    print("%-32s %9s %9s %9s %9s %9s %9s %9s %9s %9s" % ("ms a picture, from the model", "processor", "fast", "assembly", "picture", "fast", "sound", "fast", "chip", "other"))
    total = [0] * 9
    for game, r in zip(a.game, pool.map(one, a.game)):
        if not r:
            print("%-32s does not run" % os.path.basename(game)[:32])
            continue
        v = r[0]["processor"], r[1]["processor"], r[1]["assembly"], r[0]["picture"], r[1]["picture"], r[0]["sound"], r[1]["sound"], r[1]["chip"], r[1]["other"]
        total = [x + y for x, y in zip(total, v)]
        print("%-32s" % os.path.basename(game)[:32], *("%9.2f" % x for x in v))
    print("%-32s" % "sum", *("%9.2f" % x for x in total))


main()
