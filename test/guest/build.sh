#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/guest/build.sh: builds the guest-side test programs as static
# PIE for the SF2000 (same recipe as the frogbench device link) into
# $OUT/test/bin and audits each with tools/audit.sh.
#   adcprobe              battery-raw gate (reads the SAR ADC)
#   screen-standin        scenario 10: ignores SIGTERM, arms WDT0
#   screen-standin-termpet scenario 10, second case: re-arms WDT0 every
#                         50 ms from SIGTERM until killed
#   screen-standin-mutant scenario 10 mutation: re-arms WDT0 after the stop
#   player-standin        scenario 9: exits by ROM key
#   killplayer            s17_screen "kill": runs the real player and SIGKILLs it
#   exitcode-driver       scenario 9 launcher stand-in (placeholder mode)
#   exitcode-driver-mutant  mutation: no 127 row in the toast table
#   sigprobe              kernel probe: signal delivery vs load address
#   fatnames              writes bisrv.asd / BISRV.ASD through the guest vfat
# and, from the image tests' sources, for the OS checks (qemu/os_gates.py):
#   frog2000-placeholder    the placeholder launcher (test/placeholder):
#                         first frame, mounts, case lookups, MMC log, idle
#                         rate samples, exit codes on request
#   screen-sigterm        test/image/screen-standins.c: ignores SIGTERM,
#                         keeps WDT0 armed until SIGKILL
#   screen-noready        exits after 1 s without ready, WDT0 left armed
#   kfault                test/image/kfault.c: launcher stand-in that
#                         makes user and kernel faults (kernel patch 0003)
#   stray                 test/image/stray.c: launcher stand-in that owns nearly
#                         all memory and looks for words it did not write (0015)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
FROG2000=$(cd "$HERE/../.." && pwd)
REPO=$FROG2000
OUT=${FROG2000_OUT:-$FROG2000/build/out}
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
S=$TC/mipsel-unknown-linux-uclibc/sysroot/usr/lib
L=$TC/lib/gcc/mipsel-unknown-linux-uclibc/16.2.0
B=$OUT/test/bin
O=$OUT/test/obj
mkdir -p "$B" "$O"
# One build at a time (run-all.sh and mutations.sh may start together):
# the second waits for the first and then rebuilds the same bytes.
if [ -z "${FROG2000_GUEST_BUILD_LOCKED:-}" ]; then
	FROG2000_GUEST_BUILD_LOCKED=1 exec flock "$B/.build.lock" sh "$HERE/build.sh" "$@"
fi
CFLAGS="-Os -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC -ffunction-sections -fdata-sections"
LDFLAGS="-nostartfiles -static -Wl,-pie -Wl,--no-dynamic-linker -Wl,-z,text -Wl,--gc-sections"

build() { # name source (relative to this directory) [cflags...]
	name=$1; src=$2; shift 2
	"${X}gcc" $CFLAGS "$@" -c "$HERE/$src" -o "$O/$name.o"
	"${X}gcc" $LDFLAGS -o "$B/$name.tmp" "$S/rcrt1.o" "$S/crti.o" "$L/crtbeginS.o" \
		"$O/$name.o" -lc "$L/crtendS.o" "$S/crtn.o"
	"${X}strip" --strip-all "$B/$name.tmp"
	mv -f "$B/$name.tmp" "$B/$name"
}
build adcprobe adcprobe.c
build screen-standin screen-standin.c
build screen-standin-termpet screen-standin.c -DSTANDIN_TERM_PET
build screen-standin-mutant screen-standin.c -DSTANDIN_REARM -DSTANDIN_EXIT_ON_STOP
build player-standin player-standin.c
build killplayer killplayer.c
build exitcode-driver exitcode-driver.c
build exitcode-driver-mutant exitcode-driver.c -DMUTANT_TABLE
build sigprobe sigprobe.c
build fatnames fatnames.c
build frog2000-placeholder ../placeholder/placeholder.c -I"$FROG2000/init"
build screen-sigterm ../image/screen-standins.c -DSTANDIN_SIGTERM
build screen-noready ../image/screen-standins.c -DSTANDIN_NOREADY
build kfault ../image/kfault.c -DKFAULT
build stray ../image/stray.c
"$FROG2000/tools/audit.sh" "$B"/adcprobe "$B"/screen-standin "$B"/screen-standin-termpet "$B"/screen-standin-mutant \
	"$B"/player-standin "$B"/killplayer "$B"/exitcode-driver "$B"/exitcode-driver-mutant "$B"/sigprobe "$B"/fatnames \
	"$B"/frog2000-placeholder "$B"/screen-sigterm "$B"/screen-noready "$B"/kfault "$B"/stray
ls -l "$B"
