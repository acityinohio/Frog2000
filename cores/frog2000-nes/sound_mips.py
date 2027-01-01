#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# sound_mips.py: writes sound_mips.h anew, which sound_mips.S needs: the places in struct ears and in apu_t, and some
# numbers of C.  Run it when something there has changed; sound_fast.c does not build while the file is wrong.
#   CROSS=... python3 sound_mips.py
# CROSS: the beginning of the names of the compiler for the console, if it is not in build/in.  sound_fast.c names all
# that is wanted: SAME() and PLACE().
import os, re, subprocess, sys

here = os.path.dirname(os.path.abspath(__file__))
cross = os.environ.get("CROSS") or os.path.join(here, "../../build/in/toolchain/mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-")
text = subprocess.run([cross + "gcc", "-std=gnu11", "-EL", "-march=mips32", "-msoft-float", "-fno-toplevel-reorder", "-w",
	"-DSOUND_ASM", "-DPLACES", "-I" + here, "-S", "-o", "-", os.path.join(here, "sound_fast.c")],
	check=True, stdout=subprocess.PIPE, text=True).stdout
out = """/* SPDX-License-Identifier: MIT
 *
 * sound_mips.h: what sound_mips.S has to know of sound_fast.c: the places in struct ears (E_) and apu_t (A_), and some
 * numbers.  Made by sound_mips.py; sound_fast.c checks all of it.
 */
"""
found = re.findall(r"^([EA]_\w+):\n\s+\.(word|space)\s+(-?\d+)", text, re.M)
if not found:
	sys.exit("sound_mips.py: nothing was found")
for name, kind, n in found:
	line = "#define " + name
	out += line + "\t" * max(1, (39 - len(line)) // 8) + (n if kind == "word" else "0") + "\n"
open(os.path.join(here, "sound_mips.h"), "w").write(out)
