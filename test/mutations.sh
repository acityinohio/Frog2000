#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/mutations.sh [NAME...]: each check must catch a deliberately
# broken component.  A mutation is CAUGHT when its check FAILs for the
# expected reason, MISSED when the check PASSes, MISSED-OTHER-FAILURE when
# it fails for another reason, and NOT-RUN when the check SKIPs (an input
# such as the Frog2000 image is not built yet).  NAME selects by prefix.
#
# Test stand-ins (the check, not the product, is broken or provoked):
#   m1 watchdog    s10_watchdog.py --mutant: the screen stand-in's helper
#                  re-arms WDT0 after the hand-off -> reset
#   m2 exitcodes   s09_exitcodes.py --mutant: launcher stand-in without the
#                  127 row -> "The emulator crashed" for a missing player
#   m3 battery     gate_qemu.py battery with the original QEMU binary (no
#                  battery-raw property): QEMU must refuse the property
#   m4..m6, m49 abcheck  abcheck_test.py against mutated copies of abcheck.py:
#                  plain seq comparison (no wrap), payload CRC ignored,
#                  header CRC ignored, a core's name that only begins as the
#                  expected one ("snes", "snes9x2005") taken for it
# Mutants of the screen code on the host (a sed copy of lib/src/frog_screen.c or
# lib/include/frog_screen.h):
#   m33 follow-stale  the search for the stream's edge keeps what it struck out
#                  before a second slip -> follow-host.sh slips: slips in a row
#   m37 follow-norow  no stream for the PC Engine's rate -> follow-host.sh rates
#   m38 follow-row   ... one with a line too many
#   m39 follow-near  the limit as it was before the PC Engine, 60 ppm: its core's
#                  rounded rate finds no stream
#   m40 follow-wide  a limit so wide that a game gets another machine's rate
# Product mutations (one component of the image under test changed, the
# rest byte-identical; made with tools/asdvariant.py):
#   m7 init-reapdisarm   frog2000-init without the WDT0 disarm after the
#                        screen's reap -> s10 termpet case: watchdog reset
#   m8 init-nodisarm     frog2000-init without its three stop_screen disarms
#                        -> s10 ignore case: watchdog reset
#   m9 init-nolazytime   frog2000-init mounts the SD without MS_LAZYTIME
#                        -> probe_mounts: lazytime missing
#   m10 dev-nofb         /dev/fb0 removed from the initramfs -> s01: the
#                        launcher cannot open the framebuffer
#   m11 init-wnohang     frog2000-init ignores the screen's early exit (the
#                        WNOHANG reap result is not acted on) -> os-noready:
#                        no screen-exit marker, launcher only at the 30 s
#                        deadline
#   m12 init-errbacklight  error screen drawn without backlight_on()
#                        -> os-exit5 (frog2k's screen, which leaves the
#                        backlight off at exit): backlight off
#   m13 init-sdflag      no /run/frog2000-sd-failed on a failed SD mount
#                        -> os-sdfail: the launcher sees sd=UNKNOWN
#   m16 init-sdgrace     frog2000-init waits 10 s, not 1 s, after the card's
#                        disk is listed -> os-sdfail: init gives up too late
#   m20 init-latecard    the 1 s grace runs even before any disk is listed
#                        (built with -DFROG2000_TEST_SD_HIDE_MS=3000u, a card
#                        attaching after 3 s) -> os-sdlate: init gives up
#                        (why=no-card) instead of mounting the late card
#   m21 init-sddeadline  the no-card deadline is 3 s, not 10 s (built with
#                        the card hidden for good) -> os-sdnocard: init
#                        gives up before the 10 s deadline
#   m17 screen-frog2k    frog2k's unpatched sf2000-screen (backlight on at
#                        start, magenta hand-off, kmsg console) -> os-splash:
#                        a console frame
#   m18 screen-litboot   Frog2000's screen with the backlight on from its
#                        start (os/screen/build.sh FROG2000_SCREEN_SED)
#                        -> os-splash: lit black before the splash
#   m22 launcher-nohold  the launcher presents its first frame without the
#                        boot splash hold (launcher/build.sh
#                        FROG2000_LAUNCHER_SED) -> os-splash: the splash is
#                        lit for less than 2000 ms
#   m23 launcher-holdalways  the launcher waits the full 2 s on every
#                        start without a lit splash (a relaunch too)
#                        -> os-relaunch: the relaunched launcher's first
#                        frame is late
#   m24 init-noerrhold   frog2000-init draws its launcher-failure screen
#                        without the splash hold -> os-exit5 --screen own:
#                        the error screen comes too soon after the splash
#   m25 launcher-nolitfallback  the launcher does not light and hold its own
#                        splash when sf2000-screen left no lit flag
#                        -> os-nolit: no lit_by=launcher splash, no 2 s hold
#   m26 init-nobootrecord  frog2000-init writes no /run/frog2000-boot, so the
#                        launcher does not know it is the boot's first start
#                        -> os-splash: no splash hold
#   m27 launcher-logalways  the launcher writes the boot log without
#                        /system/frog2000-debug -> os-bootlog: a log (and SD
#                        writes) on a card without the flag file
#   m28 launcher-logcreate  the launcher opens the boot log with O_CREAT
#                        (creates it when the card has none; vfat file
#                        creation is not power-cut safe) -> os-bootlog
#                        [nofile]: a file appears
#   m29 launcher-nohandoff  the launcher shows and holds its splash also
#                        when the screen never started the display -> os-nolit
#                        [noscreen]: a 2 s splash hold nobody can see
#   m30 launcher-noredraw  the launcher draws only the header after a game
#                        -> s17: the list is not as before the launch
#   m43 launcher-idwait  the launcher waits in its main loop until the identity
#                        cache is written -> s30: taps are lost
#   m45 launcher-openblind  the launcher reads no button while a list opens
#                        -> s30 open: taps are lost
#   m46 player-bigpiece  the player reads a state in pieces of 128 KiB ->
#                        s29 read: too long without a look at the pad
#   m50 player-nodoubt   A saves over a state also when a press before it may
#                        have been missed -> s29: a quick "Right, A" or
#                        "Down, A" saves over the state
# The Super NES and the Genesis player, linked with another order of the core's
# functions (no source changed, the pictures are the same):
#   m47 order-none       linked without the order file -> layout-gate.sh: the
#                        core does not begin at a multiple of 8 KiB
#   m48 order-moved      the last function with a name lies 32 bytes further
#                        on -> layout-gate.sh: one function elsewhere
#   m51 order-genesis    the same in the Genesis player, which does not link
#                        without its order
# Kernel mutants (os/build.sh --without-patch=NNNN --placeholder: the
# same sources minus one Frog2000 patch, in their own kernel directories, so
# the production kernels are never touched; ccache keeps them short):
#   m14 kernel-no0001    MMC card poll never stops -> os-idle (40 s,
#                        --expect-poll-stop yes): CMD13 about once a second
#   m15 kernel-pre0003   TLB exceptions as in frog2k -> os-kfault: the
#                        guest freezes at the first NULL access
#   m19 kernel-no0005    vfat rename writes the target entry before it
#                        removes the source (real launcher) -> s12_powercut
#                        midwrite: a cut leaves two entries sharing clusters
#   m44 kernel-no0015    breadcrumbs in the system call path, as in frog2k ->
#                        os-stray: 1 and 0 at 0x80401090 or 0x80401018
# Sound driver mutants (one kernel with two sed edits of the driver that
# os/patches/0007 makes, os/build.sh --extra-patch):
#   m41 snd-dacblip      0x84 goes to DAC byte 2 at every wake, 0 right after
#                        it -> s18 gm7: not the recorded writes
#   m42 snd-earlier      the test set-up "earlier" sets SND0+0x58 bit 16
#                        -> s19 equiv: not frog2k-linux's registers
# Player mutants (sed copies of player/, built with player/build.sh for gambatte
# and quicknes, m46 and m50 for snes, device links only; the image is the plain one):
#   m31 player-nomissing  a piece that shows the newest frame instead of its own
#                        is not counted -> s22 engine: no such point in strips2
#   m32 player-hasty     the drawing changes after 4 points, not 32 -> s22
#                        engine: too few missing pieces in strips2
#   m35 player-longwait  the library waits its 1 s for an engine that stopped at a
#                        submit -> s22 submit: a pause over 100 ms
#   m36 player-sendson   the player goes on sending to it before the reset
#                        -> s22 submit: a pause over 100 ms
# The init mutants are sed copies of init/frog2000-init.c built with
# init/build-init.sh; the unmodified source is rebuilt the same way
# and must equal the image's /init byte for byte (control), so each mutant
# differs from the shipped init by its sed line only.
# A run whose boot hits the kernel's eret livelock (frogqemu diagnose:
# "ERET LIVELOCK"; see qemu/probe_bootloop.py) is rerun once and marked.
# FROG2000_SKIP_KERNEL_MUTANTS=1 leaves m14/m15/m19/m44 and m41/m42 out (they need
# kernel builds); they then count as NOT-RUN, which fails the run.
# Results: $OUT/test/mutations.txt.  Exit 0 when every mutation that ran
# was caught, the control holds, and every required mutation ran.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
FROG2000=$(cd "$HERE/.." && pwd)
OUT=${FROG2000_OUT:-$FROG2000/build/out}
export FROG2000_OUT="$OUT"
QEMU=${FROG2000_QEMU:-$FROG2000/build/in/qemu-system/qemu-10.2.2/build/qemu-system-mipsel}
ASD=${FROG2000_ASD:-$OUT/os/dev/bisrv.asd}
[ -f "$ASD" ] || ASD=$OUT/os/bisrv.asd
SUMMARY=$OUT/test/mutations.txt
MUT=$OUT/test/mut
mkdir -p "$OUT/test" "$MUT"
: >"$SUMMARY"
caught=0 ran=0 notrun=0 required_notrun=0 control_bad=0
SEL="$*"

want() { # name
	[ -z "$SEL" ] && return 0
	for s in $SEL; do
		case "$1" in "$s"*) return 0 ;; esac
	done
	return 1
}

mut() { # name required(0/1) reason-regex command...
	name=$1 req=$2 reason=$3; shift 3
	want "$name" || return 0
	log=$OUT/test/mutation-$name.log
	"$@" >"$log" 2>&1
	rc=$?
	note=
	if [ "$rc" -ne 0 ] && [ "$rc" -ne 77 ] && ! grep -Eq "$reason" "$log" &&
		grep -q 'ERET LIVELOCK' "$log"; then
		# The boot hit the kernel's eret livelock (a product bug that
		# probe-bootloop reports; it has nothing to do with the mutant):
		# one rerun, recorded in the summary.
		mv "$log" "$log.livelock"
		"$@" >"$log" 2>&1
		rc=$?
		note=" [rerun: first boot hit the eret livelock, $log.livelock]"
	fi
	line="$(grep -E '^SCENARIO |^(FAILED|OK)' "$log" | tail -n 1)$note"
	if [ "$rc" -eq 77 ]; then
		st=NOT-RUN; notrun=$((notrun + 1)); [ "$req" = 1 ] && required_notrun=$((required_notrun + 1))
	elif [ "$rc" -eq 0 ]; then
		st=MISSED; ran=$((ran + 1))
	elif grep -Eq "$reason" "$log"; then
		st=CAUGHT; ran=$((ran + 1)); caught=$((caught + 1))
	else
		st=MISSED-OTHER-FAILURE; ran=$((ran + 1))
	fi
	printf 'MUTATION %-18s %-8s %s\n' "$name" "$st" "$line" | tee -a "$SUMMARY"
}

"$HERE/guest/build.sh" >"$OUT/test/mutations-guest-build.log" 2>&1 || {
	echo "mutations: guest programs do not build" | tee -a "$SUMMARY"; exit 1; }

mut m1-watchdog 1 '\[mutant\] watchdog reset' \
	python3 "$HERE/qemu/s10_watchdog.py" --mutant
mut m2-exitcodes 1 "missing \\(status=127\\): toast 'The emulator crashed'" \
	python3 "$HERE/qemu/s09_exitcodes.py" --mutant
mut m3-battery 1 "Property '?sf2000-machine\\.battery-raw'? not found" \
	python3 "$HERE/qemu/gate_qemu.py" battery --qemu "$QEMU.orig" --name gate-qemu-battery-mutant

abmut() { # name sed-expression
	want "$1" || return 0
	d=$OUT/test/mut-abcheck/$1
	mkdir -p "$d"
	sed "$2" "$HERE/abcheck.py" >"$d/abcheck.py"
	if cmp -s "$HERE/abcheck.py" "$d/abcheck.py"; then
		echo "MUTATION $1 sed did not change abcheck.py" | tee -a "$SUMMARY"
		return
	fi
	mut "$1" 0 'FAILED' env FROG2000_ABCHECK_DIR="$d" python3 "$HERE/abcheck_test.py"
}
abmut m4-seqwrap 's/^    return d != 0 and d < (1 << 63)$/    return a > b/'
abmut m5-paycrc 's/^        x\["payload_crc_ok"\] = got == x\["crc"\]$/        x["payload_crc_ok"] = True/'
abmut m6-hdrcrc 's/^    if want != got:$/    if False:/'
abmut m49-corename 's/^        if _field(e\["core"\], 16) != _field(half\["core_raw"\], 16):$/        if not half["core_raw"].startswith(_field(e["core"], 16).rstrip(b"\\0")):/'

flmut() { # name sed-expression [part of the test, reason, header instead of frog_screen.c]
	f=${5:-lib/src/frog_screen.c}
	want "$1" || return 0
	d=$OUT/test/mut-follow/$1
	rm -rf "$d"
	mkdir -p "$d/test"
	cp -r "$FROG2000/lib" "$FROG2000/player" "$d/"
	cp "$HERE/follow-host.sh" "$d/test/"
	sed "$2" "$FROG2000/$f" >"$d/$f"
	if cmp -s "$FROG2000/$f" "$d/$f"; then
		echo "MUTATION $1 sed did not change ${f##*/}" | tee -a "$SUMMARY"
		notrun=$((notrun + 1)); required_notrun=$((required_notrun + 1))
		return 0
	fi
	mut "$1" 1 "^  FAIL: ${4:-slip}" env FROG2000="$d" FROG2000_OUT="$d/out" sh "$d/test/follow-host.sh" "${3:-slips}"
}
flmut m33-follow-stale 's/^\t\tmemset(fo_may, 1, sizeof(fo_may));$/\t\t(void)0; \/* MUTANT *\//'
flmut m37-follow-norow 's/^\t\t{ 490, 307 }, .*$/\t\t\/* MUTANT *\//' rates 'PCE 256x240: no total'
flmut m38-follow-row 's/^\t\t{ 490, 307 },/\t\t{ 490, 308 }, \/* MUTANT *\//' rates 'PCE 256x240: no total'
flmut m39-follow-near 's/^#define FROG_SCREEN_FOLLOW_PPM 150$/#define FROG_SCREEN_FOLLOW_PPM 60 \/* MUTANT *\//' \
	rates 'PCE 256x240: no total' lib/include/frog_screen.h
flmut m40-follow-wide 's/^#define FROG_SCREEN_FOLLOW_PPM 150$/#define FROG_SCREEN_FOLLOW_PPM 1500 \/* MUTANT *\//' \
	rates 'a rate of nobody matched' lib/include/frog_screen.h

# ---- product mutations -------------------------------------------------------
PRODUCT="m7-init-reapdisarm m8-init-nodisarm m9-init-nolazytime m10-dev-nofb m11-init-wnohang
m12-init-errbacklight m13-init-sdflag m16-init-sdgrace m17-screen-frog2k m18-screen-litboot
m20-init-latecard m21-init-sddeadline m22-launcher-nohold m23-launcher-holdalways m24-init-noerrhold
m25-launcher-nolitfallback m26-init-nobootrecord m27-launcher-logalways m28-launcher-logcreate
m29-launcher-nohandoff m30-launcher-noredraw m43-launcher-idwait m45-launcher-openblind"
any_product=0
for n in $PRODUCT; do want "$n" && any_product=1; done
if [ "$any_product" = 1 ] && [ ! -f "$ASD" ]; then
	for n in $PRODUCT; do
		want "$n" || continue
		printf 'MUTATION %-18s %-8s no Frog2000 image at %s\n' "$n" NOT-RUN "$ASD" | tee -a "$SUMMARY"
		notrun=$((notrun + 1)); required_notrun=$((required_notrun + 1))
	done
elif [ "$any_product" = 1 ]; then
	"$FROG2000/tools/setup-pylib.sh" >"$MUT/setup-pylib.log" 2>&1 ||
		echo "mutations: zopfli not installed (asdvariant may not fit init mutants): $MUT/setup-pylib.log" | tee -a "$SUMMARY"
	rm -rf "$MUT/image"
	python3 "$FROG2000/tools/asdvariant.py" extract "$ASD" "$MUT/image" >/dev/null
	INIT_SRC=$FROG2000/init/frog2000-init.c
	OUT=$OUT "$FROG2000/init/build-init.sh" "$MUT/init-control" >"$MUT/init-control.log" 2>&1
	if cmp -s "$MUT/init-control" "$MUT/image/init"; then
		echo "MUTATION control            OK       init/frog2000-init.c rebuilds the image's /init byte for byte" | tee -a "$SUMMARY"
	else
		control_bad=1
		echo "MUTATION control            BAD      the rebuilt frog2000-init differs from the image's /init (image and init/frog2000-init.c are from different revisions)" | tee -a "$SUMMARY"
	fi

	# A required product mutant that cannot be made counts as not run
	# (exit status 1), never as silently skipped.
	notbuilt() { # name reason
		printf 'MUTATION %-18s %-8s %s\n' "$1" NOT-RUN "$2" | tee -a "$SUMMARY"
		notrun=$((notrun + 1)); required_notrun=$((required_notrun + 1))
	}
	initmut() { # name sed-expression [extra-cflags] -> $MUT/<name>.asd
		src=$MUT/$1.c
		sed "$2" "$INIT_SRC" >"$src"
		if cmp -s "$INIT_SRC" "$src"; then
			notbuilt "$1" "sed did not change frog2000-init.c"
			return 1
		fi
		diff "$INIT_SRC" "$src" >"$MUT/$1.diff"
		# shellcheck disable=SC2086
		SRC=$src OUT=$OUT "$FROG2000/init/build-init.sh" "$MUT/$1" ${3:-} >"$MUT/$1.build.log" 2>&1 || {
			notbuilt "$1" "does not build: $MUT/$1.build.log"; return 1; }
		python3 "$FROG2000/tools/asdvariant.py" variant "$ASD" "$MUT/$1.asd" --put "/init=$MUT/$1" \
			>"$MUT/$1.variant.log" 2>&1 || {
			notbuilt "$1" "variant failed: $(cat "$MUT/$1.variant.log")"; return 1; }
		return 0
	}
	if want m7-init-reapdisarm &&
		initmut m7-init-reapdisarm 's|^\twdt_disarm();  *\/\* after the reap \*\/$|\t/* MUTANT: no disarm after the reap */|'; then
		mut m7-init-reapdisarm 1 '\[termpet\] watchdog reset' env FROG2000_ASD="$MUT/m7-init-reapdisarm.asd" \
			python3 "$HERE/qemu/s10_watchdog.py" --case termpet --name mut-m7-s10-termpet
	fi
	if want m8-init-nodisarm &&
		initmut m8-init-nodisarm 's#^\twdt_disarm();  *\/\* \(before SIGTERM\|after SIGTERM\|after the reap\) \*\/$#\t/* MUTANT: no disarm (\1) */#'; then
		mut m8-init-nodisarm 1 '\[ignore\] watchdog reset' env FROG2000_ASD="$MUT/m8-init-nodisarm.asd" \
			python3 "$HERE/qemu/s10_watchdog.py" --case ignore --name mut-m8-s10-ignore
	fi
	if want m9-init-nolazytime &&
		initmut m9-init-nolazytime 's/^#define SD_MOUNT_FLAGS (MS_NOATIME | MS_LAZYTIME | MS_DIRSYNC)$/#define SD_MOUNT_FLAGS (MS_NOATIME | MS_DIRSYNC)/'; then
		mut m9-init-nolazytime 1 'FAIL lazytime in /proc/mounts' env FROG2000_ASD="$MUT/m9-init-nolazytime.asd" \
			python3 "$HERE/qemu/probe_mounts.py" --name mut-m9-probe-mounts
	fi
	if want m11-init-wnohang &&
		initmut m11-init-wnohang 's/^\t\t\tif (r == screen_pid) {$/\t\t\tif (0 \&\& r == screen_pid) { \/* MUTANT *\//'; then
		mut m11-init-wnohang 1 'FAIL frog2000-init saw the early exit' env FROG2000_ASD="$MUT/m11-init-wnohang.asd" \
			python3 "$HERE/qemu/os_gates.py" noready --name mut-m11-os-noready
	fi
	if want m12-init-errbacklight &&
		initmut m12-init-errbacklight 's|^\tbacklight_on();  *\/\* before drawing (review hw1) \*\/$|\tif (0) backlight_on(); /* MUTANT */|'; then
		mut m12-init-errbacklight 1 'FAIL backlight on \(GPIO_R_OUT' env FROG2000_ASD="$MUT/m12-init-errbacklight.asd" \
			python3 "$HERE/qemu/os_gates.py" exit5 --name mut-m12-os-exit5
	fi
	if want m13-init-sdflag &&
		initmut m13-init-sdflag 's|^\t\t\t\tpublish(SD_FAIL_FLAG, "failed\\n");$|\t\t\t\t/* MUTANT: no SD fail flag */|'; then
		mut m13-init-sdflag 1 'FAIL the placeholder starts with sd=UNKNOWN' env FROG2000_ASD="$MUT/m13-init-sdflag.asd" \
			python3 "$HERE/qemu/os_gates.py" sdfail --name mut-m13-os-sdfail
	fi
	if want m16-init-sdgrace &&
		initmut m16-init-sdgrace 's/^#define SD_LISTED_GRACE_MS   1000u$/#define SD_LISTED_GRACE_MS   10000u \/* MUTANT *\//'; then
		mut m16-init-sdgrace 1 'FAIL init gave up' env FROG2000_ASD="$MUT/m16-init-sdgrace.asd" \
			python3 "$HERE/qemu/os_gates.py" sdfail --name mut-m16-os-sdfail
	fi
	if want m20-init-latecard &&
		initmut m20-init-latecard 's/^\t\t\t} else if ((sd_disk_seen \&\&$/\t\t\t} else if ((1 \&\& \/* MUTANT *\//' \
			-DFROG2000_TEST_SD_HIDE_MS=3000u; then
		mut m20-init-latecard 1 'FAIL frog2000-init mounted the card' env FROG2000_ASD="$MUT/m20-init-latecard.asd" \
			python3 "$HERE/qemu/os_gates.py" sdlate --image-init --hide-ms 3000 --name mut-m20-os-sdlate
	fi
	if want m21-init-sddeadline &&
		initmut m21-init-sddeadline 's/^#define SD_DEADLINE_MS       10000u$/#define SD_DEADLINE_MS       3000u \/* MUTANT *\//' \
			-DFROG2000_TEST_SD_HIDE_MS=60000u; then
		mut m21-init-sddeadline 1 'FAIL init gave up' env FROG2000_ASD="$MUT/m21-init-sddeadline.asd" \
			python3 "$HERE/qemu/os_gates.py" sdnocard --image-init --name mut-m21-os-sdnocard
	fi
	scrmut() { # name screen-binary reason
		if python3 "$FROG2000/tools/asdvariant.py" variant "$ASD" "$MUT/$1.asd" \
			--put "/usr/sbin/sf2000-screen=$2" >"$MUT/$1.variant.log" 2>&1; then
			mut "$1" 1 "$3" env FROG2000_ASD="$MUT/$1.asd" \
				python3 "$HERE/qemu/os_gates.py" splash --name "mut-$1-os-splash"
		else
			notbuilt "$1" "variant failed: $(cat "$MUT/$1.variant.log")"
		fi
	}
	if want m17-screen-frog2k; then
		if [ -f "$OUT/os/screen/sf2000-screen.frog2k" ]; then
			scrmut m17-screen-frog2k "$OUT/os/screen/sf2000-screen.frog2k" 'FAIL no console frame'
		else
			notbuilt m17-screen-frog2k "no $OUT/os/screen/sf2000-screen.frog2k (os/screen/build.sh)"
		fi
	fi
	if want m18-screen-litboot; then
		if FROG2000_SCREEN_SED='s/^\tbacklight_set(frog2000_splash_mode ? 0 : 1);$/\tbacklight_set(1); \/* MUTANT *\//' \
			OUT=$OUT "$FROG2000/os/screen/build.sh" "$MUT/m18-screen-litboot" >"$MUT/m18-screen-litboot.build.log" 2>&1; then
			scrmut m18-screen-litboot "$MUT/m18-screen-litboot" 'FAIL exactly one backlight switch-on|FAIL the first lit picture'
		else
			notbuilt m18-screen-litboot "does not build: $MUT/m18-screen-litboot.build.log"
		fi
	fi
	if want m24-init-noerrhold &&
		initmut m24-init-noerrhold 's|^\tsplash_hold();$|\tif (0) splash_hold(); /* MUTANT */|'; then
		mut m24-init-noerrhold 1 "FAIL init's error screen" env FROG2000_ASD="$MUT/m24-init-noerrhold.asd" \
			python3 "$HERE/qemu/os_gates.py" exit5 --screen own --name mut-m24-os-exit5-ownscreen
	fi
	lmut() { # name sed-expression check-args... -> the check on a variant with the mutant launcher
		n=$1 expr=$2; shift 2
		if ! FROG2000_LAUNCHER_SED="$expr" OUT=$OUT "$FROG2000/launcher/build.sh" "$MUT/$n" \
			>"$MUT/$n.build.log" 2>&1; then
			notbuilt "$n" "does not build: $MUT/$n.build.log"
			return 1
		fi
		python3 "$FROG2000/tools/asdvariant.py" variant "$ASD" "$MUT/$n.asd" \
			--put "/usr/bin/frog2000-launcher=$MUT/$n" >"$MUT/$n.variant.log" 2>&1 || {
			notbuilt "$n" "variant failed: $(cat "$MUT/$n.variant.log")"; return 1; }
		return 0
	}
	if want m22-launcher-nohold &&
		lmut m22-launcher-nohold 's/^\tif (splash_hold()) {$/\tif (0 \&\& splash_hold()) { \/* MUTANT *\//'; then
		mut m22-launcher-nohold 1 'FAIL the splash is lit for at least 2000 ms' env FROG2000_ASD="$MUT/m22-launcher-nohold.asd" \
			python3 "$HERE/qemu/os_gates.py" splash --name mut-m22-os-splash
	fi
	if want m23-launcher-holdalways &&
		lmut m23-launcher-holdalways '/^static uint64_t splash_hold(void)$/,/^}$/s/^\t\treturn 0;$/\t\t{ sleep_until(now_us() + L_SPLASH_HOLD_US); return L_SPLASH_HOLD_US; } \/* MUTANT *\//'; then
		mut m23-launcher-holdalways 1 "FAIL the relaunched launcher's first frame" env FROG2000_ASD="$MUT/m23-launcher-holdalways.asd" \
			python3 "$HERE/qemu/os_gates.py" relaunch --name mut-m23-os-relaunch
	fi
	if want m25-launcher-nolitfallback &&
		lmut m25-launcher-nolitfallback '/^static void splash_show(void)$/,/^}$/s/^\tif (!B.lit_us) {$/\tif (0) { \/* MUTANT *\//'; then
		mut m25-launcher-nolitfallback 1 'FAIL \[noflag\]' env FROG2000_ASD="$MUT/m25-launcher-nolitfallback.asd" \
			python3 "$HERE/qemu/os_gates.py" nolit --name mut-m25-os-nolit
	fi
	if want m26-init-nobootrecord &&
		initmut m26-init-nobootrecord 's|^\t\t\twrite_boot_record(now_ms());$|\t\t\tif (0) write_boot_record(now_ms()); /* MUTANT */|'; then
		mut m26-init-nobootrecord 1 'FAIL the splash is lit for at least 2000 ms' env FROG2000_ASD="$MUT/m26-init-nobootrecord.asd" \
			python3 "$HERE/qemu/os_gates.py" splash --name mut-m26-os-splash
	fi
	if want m27-launcher-logalways &&
		lmut m27-launcher-logalways '/^static void boot_first_frame(void)$/,/^}$/s/^\tif (frog_debug_enabled())$/\tif (1) \/* MUTANT *\//; /^static void boot_log_write(void)$/,/^}$/s/^\tif (!frog_debug_enabled()) {$/\tif (0) { \/* MUTANT *\//'; then
		mut m27-launcher-logalways 1 'FAIL \[noflag\]' env FROG2000_ASD="$MUT/m27-launcher-logalways.asd" \
			python3 "$HERE/qemu/os_gates.py" bootlog --name mut-m27-os-bootlog
	fi
	if want m28-launcher-logcreate &&
		lmut m28-launcher-logcreate 's/^\tfd = open(L_BOOT_LOG, O_WRONLY | O_CLOEXEC);.*$/\tfd = open(L_BOOT_LOG, O_WRONLY | O_CREAT | O_CLOEXEC, 0644); \/* MUTANT *\//'; then
		mut m28-launcher-logcreate 1 'FAIL \[nofile\]' env FROG2000_ASD="$MUT/m28-launcher-logcreate.asd" \
			python3 "$HERE/qemu/os_gates.py" bootlog --name mut-m28-os-bootlog
	fi
	if want m29-launcher-nohandoff &&
		lmut m29-launcher-nohandoff 's/^\tB\.handoff = B\.lit_us .*;$/\tB.handoff = 1; \/* MUTANT *\//'; then
		mut m29-launcher-nohandoff 1 'FAIL \[noscreen\]' env FROG2000_ASD="$MUT/m29-launcher-nohandoff.asd" \
			python3 "$HERE/qemu/os_gates.py" nolit --name mut-m29-os-nolit
	fi
	if want m30-launcher-noredraw &&
		lmut m30-launcher-noredraw '/^static void after_child(/,/^}$/s/^\tL\.dirty = D_ALL;$/\tL.dirty = D_HEADER; \/* MUTANT *\//'; then
		mut m30-launcher-noredraw 1 'quit: the launcher list is on screen as before the launch' \
			env FROG2000_ASD="$MUT/m30-launcher-noredraw.asd" FROG2000_LAUNCHER="$MUT/m30-launcher-noredraw" \
			FROG2000_NAME_SUFFIX=-mut-m30 S17_SYSTEMS=gba S17_BENCH=0 S17_LEGACY=0 S17_STALL=0 python3 "$HERE/qemu/s17_display.py"
	fi
	if want m43-launcher-idwait &&
		lmut m43-launcher-idwait 's/^\tr = ident_flush(L\.list);.*$/\tr = ident_flush(L.list); (void)ident_write_wait(); \/* MUTANT *\//'; then
		mut m43-launcher-idwait 1 'none of [0-9]+ taps is lost \([1-9]' \
			env FROG2000_ASD="$MUT/m43-launcher-idwait.asd" FROG2000_LAUNCHER="$MUT/m43-launcher-idwait" \
			FROG2000_NAME_SUFFIX=-mut-m43 FROG2000_MENUKEYS_CASES=leave python3 "$HERE/qemu/s30_menukeys.py"
	fi
	if want m45-launcher-openblind &&
		lmut m45-launcher-openblind 's/^\tif (!O\.on)$/\tif (1) \/* MUTANT *\//'; then
		mut m45-launcher-openblind 1 'FAILED: open: [0-9] of [0-9] presses count' \
			env FROG2000_ASD="$MUT/m45-launcher-openblind.asd" FROG2000_LAUNCHER="$MUT/m45-launcher-openblind" \
			FROG2000_NAME_SUFFIX=-mut-m45 FROG2000_MENUKEYS_CASES=open python3 "$HERE/qemu/s30_menukeys.py"
	fi
	if want m10-dev-nofb; then
		if python3 "$FROG2000/tools/asdvariant.py" variant "$ASD" "$MUT/m10-dev-nofb.asd" --rm /dev/fb0 \
			>"$MUT/m10-dev-nofb.variant.log" 2>&1; then
			mut m10-dev-nofb 1 'frog2000: fb: open failed' env FROG2000_ASD="$MUT/m10-dev-nofb.asd" \
				python3 "$HERE/qemu/s01_boot.py" --name mut-m10-s01
		else
			notbuilt m10-dev-nofb "variant failed: $(cat "$MUT/m10-dev-nofb.variant.log")"
		fi
	fi
fi

# ---- player mutations -------------------------------------------------------
pmut() { # name sed-expression phase reason: this phase of s22 (read, keys: of s29) on a mutant player
	want "$1" || return 0
	d=$MUT/$1
	rm -rf "$d"
	mkdir -p "$d"
	cp -r "$FROG2000/player" "$d/src"
	sed "$2" "$FROG2000/player/player.c" >"$d/src/player.c"
	why=
	if cmp -s "$FROG2000/player/player.c" "$d/src/player.c"; then
		why="sed did not change player.c"
	else
		cores="gambatte quicknes"
		case $3 in read | keys) cores=snes ;; esac
		for c in $cores; do
			PLAYER_SRC=$d/src PLAYER_OUT=$d/out PLAYER_DEVICE_ONLY=1 OUT=$OUT \
				sh "$FROG2000/player/build.sh" "$c" >"$d/build-$c.log" 2>&1 ||
				why="does not build: $d/build-$c.log"
		done
	fi
	if [ -n "$why" ]; then
		printf 'MUTATION %-18s %-8s %s\n' "$1" NOT-RUN "$why" | tee -a "$SUMMARY"
		notrun=$((notrun + 1)); required_notrun=$((required_notrun + 1))
		return 0
	fi
	case $3 in read | keys)
		only=; [ "$3" = keys ] || only=read
		mut "$1" 1 "$4" env FROG2000_PLAYER_DIR="$d/out" FROG2000_NAME_SUFFIX="-mut-${1%%-*}" \
			FROG2000_PAUSEKEYS_ONLY=$only FROG2000_PAUSEKEYS_CARDS=slow python3 "$HERE/qemu/s29_pausekeys.py"
		return 0 ;;
	esac
	mut "$1" 1 "$4" env FROG2000_PLAYER_DIR="$d/out" FROG2000_NAME_SUFFIX="-mut-${1%%-*}" \
		S22_PHASES=$3 python3 "$HERE/qemu/s22_follow.py"
}
pmut m31-player-nomissing 's/^\t\t\t\tseen\.pts\[v == o ? 3 : v == w ? 1 : 2\]++;$/\t\t\t\tif (v != w) seen.pts[v == o ? 3 : 2]++; \/* MUTANT *\//' \
	engine 'FAILED: engine: missing pieces are counted'
pmut m32-player-hasty 's/^#define SEEN_JUDGE 32u .*$/#define SEEN_JUDGE 4u \/* MUTANT *\//' \
	engine 'FAILED: engine: missing pieces are counted'

pmut m35-player-longwait 's/__real_ioctl(fd, request, 1ul) >= 0)$/__real_ioctl(fd, request, arg) >= 0) \/* MUTANT *\//' \
	submit 'FAILED: submit: three faults, no pause over 100 ms'
pmut m36-player-sendson 's/^\t\tge = GE_STOPPED;$/\t\tge = GE_OK; \/* MUTANT *\//' \
	submit 'FAILED: submit: three faults, no pause over 100 ms'
pmut m46-player-bigpiece 's/^#define PIC_CHECK_BYTES 32768u$/#define PIC_CHECK_BYTES 131072u \/* MUTANT *\//' \
	read 'FAILED: slow, [0-9]* bytes of slot [12] are read'
pmut m50-player-nodoubt 's/^\t\t\t\tfrog_pausepad_doubt(&watch, monotonic_us())) {$/\t\t\t\t0) { \/* MUTANT *\//' \
	keys 'FAILED: slow, .*saved'

omut() { # name core awk-program ("" for no order at all) reason: layout-gate.sh with the player of a core linked so
	want "$1" || return 0
	d=$MUT/$1
	rm -rf "$d"
	mkdir -p "$d/out"
	why= order=
	if [ -n "$3" ]; then
		order=$d/$2.order
		awk "$3" "$OUT/cores/$2.order" "$OUT/cores/$2.order" >"$order" || why="no order of the core to change"
		[ -n "$why" ] || ! cmp -s "$OUT/cores/$2.order" "$order" || why="awk did not change $2.order"
	fi
	[ -n "$why" ] || ORDER_FILE=$order PLAYER_OUT=$d/out PLAYER_DEVICE_ONLY=1 OUT=$OUT \
		sh "$FROG2000/player/build.sh" "$2" >"$d/build.log" 2>&1 || why="does not link: $d/build.log"
	for c in gambatte quicknes genesis snes gpsp_multicore pce_fast; do
		[ "$c" = "$2" ] || ln -s "$OUT/player/frog2000-$c.debug" "$d/out/"
	done
	if [ -n "$why" ]; then
		printf 'MUTATION %-18s %-8s %s\n' "$1" NOT-RUN "$why" | tee -a "$SUMMARY"
		notrun=$((notrun + 1)); required_notrun=$((required_notrun + 1))
		return 0
	fi
	mut "$1" 1 "$4" env -u FROG2000_PLAYER_DIR PLAYERS="$d/out" sh "$HERE/layout-gate.sh"
}
omut m47-order-none snes '' 'FAIL the code of the core does not begin at a multiple of 8 KiB'
omut m48-order-moved snes 'NR == FNR { if (/^  \. = frog_order \+ /) at = FNR
		else if (at == FNR - 1 && /\(\.text\.[A-Za-z0-9_]+\)$/) last = at
		next }
	FNR >= last && /^  \. = frog_order \+ / { $0 = "  . = frog_order + " ($5 + 32) ";" }
	{ print }' 'FAIL 1 of [0-9]+ functions lie elsewhere'
# the last function of the core with a name and a place of its own, one line of the cache further on
omut m51-order-genesis genesis 'NR == FNR { if (/^  \. = frog_order \+ /) at = FNR
		else if (at == FNR - 1 && /\(\.text\.[A-Za-z0-9_]+\)$/) last = at
		next }
	FNR >= last && /^  \. = frog_order \+ / { $0 = "  . = frog_order + " ($5 + 32) ";" }
	{ print }' 'FAIL .*frog2000-genesis.debug: 1 of [0-9]+ names lie elsewhere'

# ---- kernel mutations -------------------------------------------------------
kmut() { # name patch-number reason check-args...
	name=$1 num=$2 reason=$3; shift 3
	want "$name" || return 0
	if [ -n "${FROG2000_SKIP_KERNEL_MUTANTS:-}" ]; then
		printf 'MUTATION %-18s %-8s %s\n' "$name" NOT-RUN "FROG2000_SKIP_KERNEL_MUTANTS set" | tee -a "$SUMMARY"
		notrun=$((notrun + 1)); required_notrun=$((required_notrun + 1))
		return 0
	fi
	if ! OUT=$OUT "$FROG2000/os/build.sh" --name="mut-$name" --without-patch="$num" --placeholder \
		>"$MUT/$name.build.log" 2>&1; then
		printf 'MUTATION %-18s %-8s %s\n' "$name" NOT-RUN "kernel mutant does not build: $MUT/$name.build.log" | tee -a "$SUMMARY"
		notrun=$((notrun + 1)); required_notrun=$((required_notrun + 1))
		return 0
	fi
	mut "$name" 1 "$reason" env FROG2000_ASD="$OUT/os/test/mut-$name/bisrv.asd" \
		python3 "$HERE/qemu/os_gates.py" "$@" --name "mut-$name"
}
mkdir -p "$MUT"
kmut m14-kernel-no0001 0001 'FAIL no SD card poll \(CMD13\)' idle --idle-s 40 --expect-poll-stop yes
kmut m15-kernel-pre0003 0003 'FAIL no kfault progress' kfault --stall-s 150
kmut m44-kernel-no0015 0015 'FAIL no word changed by somebody else' stray
# m19 needs the real launcher (its identity-cache writes): no --placeholder.
if want m19-kernel-no0005; then
	if [ -n "${FROG2000_SKIP_KERNEL_MUTANTS:-}" ]; then
		printf 'MUTATION %-18s %-8s %s\n' m19-kernel-no0005 NOT-RUN "FROG2000_SKIP_KERNEL_MUTANTS set" | tee -a "$SUMMARY"
		notrun=$((notrun + 1)); required_notrun=$((required_notrun + 1))
	elif OUT=$OUT "$FROG2000/os/build.sh" --name=mut-m19-kernel-no0005 --without-patch=0005 \
		>"$MUT/m19-kernel-no0005.build.log" 2>&1; then
		mut m19-kernel-no0005 1 'share clusters' env FROG2000_ASD="$OUT/os/test/mut-m19-kernel-no0005/bisrv.asd" \
			python3 "$HERE/qemu/s12_powercut.py" --phase midwrite --name mut-m19-s12-midwrite
	else
		printf 'MUTATION %-18s %-8s %s\n' m19-kernel-no0005 NOT-RUN "kernel mutant does not build: $MUT/m19-kernel-no0005.build.log" | tee -a "$SUMMARY"
		notrun=$((notrun + 1)); required_notrun=$((required_notrun + 1))
	fi
fi

# m41, m42: one image; each edit is seen by one test only.
if want m41-snd-dacblip || want m42-snd-earlier; then
	d=$MUT/snd; rm -rf "$d"; mkdir -p "$d/a/sound/drivers" "$d/b/sound/drivers"
	f=sound/drivers/sf2000-pcm.c why="the driver's source is not there, or the sed lines do not fit it"
	if [ -n "${FROG2000_SKIP_KERNEL_MUTANTS:-}" ]; then
		why="FROG2000_SKIP_KERNEL_MUTANTS set"
	elif cp "$OUT/kernel-src/$f" "$d/a/$f" &&
		sed -e 's/^\tif (b2 & ~0x84)$/\tif (1) \/* MUTANT *\//' \
			-e 's/^\t\tchip->base_ctl58);$/\t\tchip->base_ctl58 | BIT(16)); \/* MUTANT *\//' "$d/a/$f" >"$d/b/$f" &&
		[ "$(grep -c MUTANT "$d/b/$f")" = 2 ]; then
		(cd "$d" && diff -u "a/$f" "b/$f") >"$d/snd-mutant.patch"
		if OUT=$OUT "$FROG2000/os/build.sh" --name=mut-snd --extra-patch="$d/snd-mutant.patch" --placeholder \
			>"$MUT/snd.build.log" 2>&1; then
			why=
		else
			why="kernel mutant does not build: $MUT/snd.build.log"
		fi
	fi
	if [ -z "$why" ]; then
		mut m41-snd-dacblip 1 'FAILED: gm7: writes and register words' env \
			FROG2000_SND_ASD="$OUT/os/test/mut-snd/bisrv.asd" \
			python3 "$HERE/qemu/s18_sndmodel.py" --only gm7 --name mut-m41-s18
		mut m42-snd-earlier 1 'BAD equiv earlier at o: c58=' env \
			FROG2000_SND_ASD="$OUT/os/test/mut-snd/bisrv.asd" \
			python3 "$HERE/qemu/s19_sndsurvive.py" --only equiv --name mut-m42-s19
	else
		for m in m41-snd-dacblip m42-snd-earlier; do
			want "$m" || continue
			printf 'MUTATION %-18s %-8s %s\n' "$m" NOT-RUN "$why" | tee -a "$SUMMARY"
			notrun=$((notrun + 1)); required_notrun=$((required_notrun + 1))
		done
	fi
fi

echo "mutations: caught $caught of $ran run; not run $notrun (required not run $required_notrun); control $([ $control_bad = 0 ] && echo ok || echo BAD)" | tee -a "$SUMMARY"
[ "$caught" -eq "$ran" ] && [ "$required_notrun" -eq 0 ] && [ "$control_bad" -eq 0 ]
