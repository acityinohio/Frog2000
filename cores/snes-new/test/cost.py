#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/cost.py [--at F] [--frames N] [--script FILE] [--functions] GAME...: what a picture costs in the simple and in the fast core.

Milliseconds a picture on the console, from the model in docs/hardware.md (instructions, misses of both caches, lines
written back), not measured on one.  N/2 pictures after picture F count.  The parts:

  processor   the 65816, the time, DMA and HDMA, registers (machine.c, cpu.h, cpu_mips); of it, the assembly alone
  picture     ppu.c or painter.c
  sound       the SPC700 and the sound chip (apu.c and dsp.c, or sound.c)
  chip        chips/*, if there are any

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
OUT = os.environ.get("OUT", TOP + "/build/snes-new") + "/cost"
QEMU = os.environ.get("QEMU_PREFIX", TOP + "/build/in/qemu-pr/inst")
CROSS = TOP + "/build/in/toolchain/mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-"
FLAGS = "-O2 -EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC -fomit-frame-pointer -ffast-math -fno-strict-aliasing".split()
PARTS = {"machine": "processor", "cart": "processor", "round": "processor", "apu": "sound", "dsp": "sound", "sound": "sound", "ppu": "picture", "painter": "picture",
         "ppu_ports": "processor", "libretro": "picture"}
CHIPS = sorted(glob.glob(SRC + "/chips/*.c"))
PARTS.update({os.path.basename(n)[:-2]: "chip" for n in CHIPS})
SOUND = r"_?_?(sig)?(long|set)jmp|__sigsetjmp.*|__sigjmp_save|__udivdi3|__umoddi3"  # of the C library, asked for by apu.c


def run(*cmd):
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode:
        raise SystemExit(p.stderr)
    return p.stdout


def build(cpu):
    d = f"{OUT}/{cpu}"
    os.makedirs(d, exist_ok=True)
    more, objects, part = ["-DCPU_ASM", "-DPAINTER", "-DPAINTER_ASM", "-DFAST_SOUND"] if cpu == "asm" else [], [], {}
    if cpu == "asm":
        with open(d + "/cpu_mips.S", "w") as f:
            f.write(run("python3", SRC + "/cpu_mips.py", d + "/cpu_mips_regs.h", SRC + "/layout/places.txt"))
        run(CROSS + "gcc", *FLAGS, "-c", d + "/cpu_mips.S", "-o", d + "/cpu_mips.o")
        run(CROSS + "gcc", *FLAGS, "-c", SRC + "/painter_mips.S", "-o", d + "/painter_mips.o")
        objects += [d + "/cpu_mips.o", d + "/painter_mips.o"]
    inc = ["-I" + SRC, "-I" + d, f"-I{TOP}/build/in/deps/libretro-common/include", f"-I{TOP}/lib/include"]
    if cpu == "asm":
        for m in re.finditer(r"^\w+ [tT] (\S+)$", run(CROSS + "nm", d + "/painter_mips.o"), re.M):
            part[m[1]] = "picture"
    for n in glob.glob(SRC + "/chips/*.S"):
        objects.append(f"{d}/{os.path.basename(n)[:-2]}_S.o")
        run(CROSS + "gcc", *FLAGS, "-c", n, "-o", objects[-1])
        for m in re.finditer(r"^\w+ [tT] (\S+)$", run(CROSS + "nm", objects[-1]), re.M):
            part[m[1]] = "chip"
    for n in CHIPS + [f"{SRC}/{p}.c" for p in PARTS if PARTS[p] != "chip" and p not in (("ppu", "apu", "dsp") if cpu == "asm" else ("painter", "sound", "round"))] + [TOP + "/tools/pr-run.c", TOP + "/lib/src/frog_coreopts.c"]:
        name = os.path.basename(n)[:-2]
        objects.append(f"{d}/{name}.o")
        flags = [*FLAGS, *more, "-w", '-DPR_CORE="snes-new"', *inc]
        if cpu == "asm" and name in PARTS:          # as build.sh, for the order of the functions
            run("env", "X=" + CROSS, "sh", SRC + "/layout/cc.sh", objects[-1], n, *flags)
        else:
            run(CROSS + "gcc", *flags, "-c", n, "-o", objects[-1])
        for m in re.finditer(r"^\w+ [tT] (\S+)$", run(CROSS + "nm", objects[-1]), re.M):
            part[m[1]] = PARTS.get(name, "other")
    wrap = "-Wl,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime"
    if cpu == "asm":
        with open(d + "/order", "w") as f:
            f.write(run("python3", SRC + "/layout/order.py", SRC + "/layout/places.txt", CROSS + "readelf", *objects))
        wrap = [wrap, f"-Wl,--section-ordering-file={d}/order"]
    else:
        wrap = [wrap]
    run(CROSS + "gcc", *FLAGS, "-static", "-no-pie", *wrap, "-o", d + "/run", *objects, "-lm")
    syms = run(CROSS + "nm", "-n", d + "/run")
    with open(d + "/syms", "w") as f:  # the assembly is copied to behind the program
        # not the labels within functions: several files have one of the same name
        syms = re.sub(r"^(\w+) [bB] (\w+_made_code)$", r"\1 t \2", syms, flags=re.M)  # and what a chip translates lies there
        f.write(re.sub(r"^( .*|\w+ \w [$.]L.*)\n", "", syms, flags=re.M) + re.search(r"^(\w+) \w _end$", syms, re.M)[1] + " t in_assembly\n")
    for m in re.finditer(r"^\w+ t (\w+_made_code)$", syms, re.M):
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
                    s["sound" if re.fullmatch(SOUND, m[1]) else part.get(m[1], "other")] += c
            out.append(s)
        os.remove(state)
        return out

    print("%-32s %9s %9s %9s %9s %9s %9s %9s %9s" % ("ms a picture, from the model", "processor", "fast", "assembly", "picture", "fast", "sound", "fast", "chip"))
    total = [0] * 8
    for game, r in zip(a.game, pool.map(one, a.game)):
        if not r:
            print("%-32s does not run" % os.path.basename(game)[:32])
            continue
        v = r[0]["processor"], r[1]["processor"], r[1]["assembly"], r[0]["picture"], r[1]["picture"], r[0]["sound"], r[1]["sound"], r[1]["chip"]
        total = [x + y for x, y in zip(total, v)]
        print("%-32s" % os.path.basename(game)[:32], *("%9.2f" % x for x in v))
    print("%-32s" % "sum", *("%9.2f" % x for x in total))


main()
