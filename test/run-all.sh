#!/bin/bash
# SPDX-License-Identifier: MIT
#
# test/run-all.sh [-j N] [--all] [NAME...]
#
# Runs the Frog2000 tests and prints one line per item.  Without --all and
# without a NAME it runs the short list, about 25 minutes: what a change to
# the player, the library, the launcher or the card can break ($SHORT below:
# the unit tests, the cache layout, boot, every core with pause, save, load
# and quit, the bench, sound at the pause, no settings, page flips, Smooth,
# L+R, the fallback image's boot).  --all (or FROG2000_RUNALL_ALL=1) runs every
# item, about two hours: after a change to the kernel, the boot, the sound
# driver, the file writes or the memory use.  The items:
#   unit    abcheck_test.py (A/B container validator, incl. cross-check
#           against libfrog's frog_ab.c built for the host)
#   unit-topup  ../os/test/topup.py --mutants (the sound driver's faded
#           top-up and ramp-in on a host-built copy; docs/design.md §6.5)
#   unit-ratectl  ../player/test/ratectl.py (the player's audio rate
#           tracking under speed transitions, qemu-user; docs/design.md §6.5)
#   unit-sndtest  ../lib/test/sndtest.sh (libfrog's audio helpers
#           on the host: resampler, rate control, choice file, health
#           parsing, rate policy, picker clip, health log; docs/design.md §6.5)
#   self    qemu/selftest.py (harness on the stock frog2k image)
#   gates   qemu/gate_qemu.py identity, battery (QEMU battery-raw patch)
#   s01..s11  qemu/sNN_*.py (docs/design.md §9.4 scenarios; SKIP when the real
#           launcher / players / Frog2000 image are not built yet)
#   s17, s17-cost, s17-screen  qemu/s17_display.py, s17_cost.py,
#           s17_screen.py (scanout page flips and the screen modes, docs/design.md
#           §6.11; need the board model with qemu-sf2000/0003, 0005 and,
#           for s17-screen, 0009-display-mcu-panel; SKIP without it)
#   unit-display  display-host.sh (the screen code's host tests)
#   unit-follow  follow-host.sh (each refresh shows one game frame)
#   unit-tearcheck  tools/tearcheck_test.py (the tear check's picture as the
#           film tool knows it; "film": made-up films too, 6 minutes)
#   bundle  ../tools/bundlecheck.py on the card tree under test
#           ($FROG2000_SD_BASE, default $OUT/sd): Frog2000's own files only
#   unzip   tools/unziptest.py: the README's update lines on a full FAT32
#           card, by a real kernel (needs FROG2000_CARD_ZIP and FROG2000_X86_VM,
#           see the script; else SKIP)
#   gate-layout  layout-gate.sh (what decides how the caches are shared: the
#           stack frame of every player, the order of the Super NES core)
#   s18, s19  qemu/s18_sndmodel.py, s19_sndsurvive.py (the sound driver,
#           os/patches/0007, against the board model's SND0, docs/design.md
#           §6.5; need the exerciser $OUT/bench/device/audiotest, and for the
#           last part of each the sync image, a kernel with an old fault made
#           on purpose: os/build.sh --without-patch=0007
#           --extra-patch=test/qemu/snd_syncmode.patch --placeholder
#           --name=snd-sync; SKIP without them)
#   s16     qemu/s16_soundpick.py (there are no sound settings; a card
#           with an old choice file and picker loses them)
#   s20     qemu/s20_sndlog.py (the sound health log, its rotation
#           by frog2000-init, a damaged choice file)
#   s21     qemu/s21_recover.py (L+R held at power-on: this power-on's games
#           in Stock, the sound driver in safe=1; only on the first start)
#   s22     qemu/s22_follow.py (the same on the panel model; needs
#           qemu-sf2000/0011-panel-gscan-rest)
#   s23     qemu/s23_omni.py (Omni-Bench: live jobs, on the same panel model)
#   s24     qemu/s24_bigcard.py (a new card without folders; 1500 games)
#   s25     qemu/s25_menutick.py (the menu tick: launcher, launch, pause menu)
#   s26     qemu/s26_autosave.py (automatic battery saves never hold up a game:
#           a slow, full 30 GB card; needs qemu-sf2000/0013-slow-card)
#   s27     qemu/s27_savecut.py (power cuts while an automatic save makes a file)
#   s28     qemu/s28_statepic.py (power cuts while a state, its picture or slot 3 is written)
#   s29     qemu/s29_pausekeys.py (a quick Down, A in the pause menu never saves
#           over the state; on the panel model, normal and slow card)
#   s30     qemu/s30_menukeys.py (no tap is lost while the menu writes its cache
#           or opens a list on a slow, full 30 GB card; needs qemu-sf2000/0013-slow-card)
#   s09-driver  qemu/s09_exitcodes.py --driver (exit codes through the
#           launcher stand-in exitcode-driver under the image's frog2000-init
#           and kernel; runs even when the real launcher is in the image)
#   probe-mounts  qemu/probe_mounts.py (the image's SD mount: vfat
#           mmcblk0p1, noatime/lazytime/dirsync/utf8/shortname=mixed,
#           case-insensitive opens)
#   probe-fatnames  qemu/probe_fatnames.py (bios/ slots when the guest
#           Linux vfat writes bisrv.asd vs BISRV.ASD: checks mksd's model)
#   probe-signals  qemu/probe_signals.py (does the kernel deliver signals
#           to static-PIE processes? FAILs on kernels whose user_mode()
#           only accepts EPC in 0x84000000-0x87ffffff)
#   probe-crash  qemu/s09_exitcodes.py --crash (a player storing to
#           address 0 must die with SIGSEGV and the system must stay up;
#           on the stock frog2k kernel the whole guest hangs instead)
#   probe-bootloop  qemu/probe_bootloop.py -n 24 --screen
#           screen-standin-termpet (24 boots must all reach the launcher;
#           a hang is diagnosed, e.g. the eret livelock that kernel patch
#           0004 fixes)
#   os-boot, os-idle, os-noready, os-sdfail, os-exit5, os-kfault
#           qemu/os_gates.py CHECK: the image lane's OS checks (docs/design.md §3)
#           on the harness: placeholder boot (boot time, backlight, mount
#           flags, case lookups, MMC poll-stop message), 180 s idle (ctxt/s,
#           IRQ/s, no SD card poll, no reset), screen exiting without
#           ready, SD without a file system, 5 launcher exits (error
#           screen), user and kernel faults (kernel patch 0003)
#   os-splash  qemu/os_gates.py splash: the boot as the user sees it, the
#           panel sampled every 10 ms (Frog2000 splash, no console, no lit
#           black or magenta, the splash lit 2000-2150 ms: the launcher's
#           hold; first frame no later than with frog2k's screen + 5 ms)
#   os-nolit  qemu/os_gates.py nolit: no lit flag from the screen (flag
#           missing; splash unlit; no screen hand-off): the launcher
#           presents and lights the same splash itself and holds 2 s
#   os-stray  qemu/os_gates.py stray: a program that owns nearly all memory
#           finds every word as it left it after two seconds of system calls,
#           with interrupts between any two instructions (kernel patch 0015)
#   os-bootlog  qemu/os_gates.py bootlog: /system/frog2000-boot.log only
#           with /system/frog2000-debug, content equal to the markers,
#           rewritten in place (only its own sectors), fsck clean
#   os-relaunch  qemu/os_gates.py relaunch: the splash hold is once per
#           boot: a game quit is back on the list at once, and a launcher
#           frog2000-init restarts (killed by the stand-in player) does not
#           wait
#   os-exit5-ownscreen  qemu/os_gates.py exit5 --screen own: frog2000-init's
#           launcher-failure screen also waits for the splash hold
#   os-sdcorrupt-*  qemu/os_gates.py sdcorrupt --card bootsector|exfat|blank:
#           unusable cards with the image's own launcher: error within 1 s
#           of the disk's listing, splash (lit 2000-2150 ms), then "SD card
#           not readable"
#   os-sdlate, os-sdnocard  qemu/os_gates.py sdlate|sdnocard: frog2000-init's
#           test build (-DFROG2000_TEST_SD_HIDE_MS) with a card listed only
#           after 3 s (mounted, no error) or never (why=no-card after 10 s)
#   s12     qemu/s12_powercut.py: power cuts during boot and during the
#           launcher's file writes, fsck.vfat after each
#   os-idle-launcher  qemu/os_gates.py idle --launcher real: the same 180 s
#           idle with the image's own launcher on the systems screen (the
#           placeholder samples as a wrapper in front of it; SKIP when the
#           image carries the placeholder)
#   *-fallback  the same checks on the fallback image
#           (FROG2000_FALLBACK_ASD, default $OUT/os/fallback/bisrv.asd) for
#           s01, s10, probe-crash, probe-signals, probe-bootloop (12 boots),
#           os-boot, os-idle, os-kfault, os-splash, os-sdfail, os-sdlate,
#           os-sdnocard, os-relaunch, s12 (writes phase), os-idle-launcher,
#           os-nolit, os-bootlog, os-stray
# -j N runs up to N items at once (each scenario has its own directory,
# overlays, images and variant boot images; every wait and input is timed
# in guest time, so host load only makes a run slower).  Default 1.
# NAME selects items by prefix (e.g. "s09 s10"), =NAME that item alone
# (=s17 is s17 without s17-screen).  Results go to
# $FROG2000_RUNALL_LOGDIR/run-all.txt (default $OUT/test) (in the order above, whatever -j); logs to
# run-all-<item>.log next to it; artefacts to $OUT/test/<scenario>/.
# Inputs: see test/qemu/common.py (FROG2000_ASD, FROG2000_LAUNCHER,
# FROG2000_PLAYER_DIR, FROG2000_BENCH_DIR, FROG2000_QEMU, ...), and
# FROG2000_FALLBACK_ASD for the *-fallback items.
# --no-fallback-items leaves out the *-fallback items: for a full run on one
# image (e.g. FROG2000_ASD=$OUT/os/fallback/bisrv.asd FROG2000_NAME_SUFFIX=-fallback
# run-all.sh --no-fallback-items runs every scenario and gate on the
# fallback image).
# FROG2000_RUNALL_LOGDIR=DIR puts the summary, logs and .rc files there
# instead of $OUT/test (scenario artefacts stay in $OUT/test/<scenario>/).
# FROG2000_QEMU_LOCK=FILE runs every item under flock FILE (one QEMU system
# run at a time on a shared host, other users of FILE can interleave
# between items); probe-bootloop then boots one guest at a time
# (--parallel 1) so no item ever runs two qemu-system-mipsel at once.
# Exit status: 0 when nothing FAILed (SKIPs allowed), else 1.
# FROG2000_RUNALL_RESUME=1: an item that passed (or was skipped) in an earlier,
# interrupted run with this log directory, the same binaries and the same
# sources and scripts is not run again.  A scenario script counts for the
# items that run it.
# FROG2000_RUNALL_KEYS=1: print "label key" for the selected items and stop.
set -u
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/.." && pwd)}

# The whole script is one function, parsed before it runs: bash reads a
# script file incrementally, so editing run-all.sh during a run would
# otherwise make the running copy resume at a shifted offset.
main() {
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${FROG2000_OUT:-$FROG2000/build/out}
export FROG2000_OUT="$OUT"
D=''; [ ! -f "$OUT/os/dev/bisrv.asd" ] || D=/dev   # the development image if there is one (test/README.md)
FROG2000_ASD=${FROG2000_ASD:-$OUT/os$D/bisrv.asd}; export FROG2000_ASD
FALLBACK=${FROG2000_FALLBACK_ASD:-$OUT/os$D/fallback/bisrv.asd}
JOBS=1 NOFB=0 ALL=${FROG2000_RUNALL_ALL:-}
SHORT="unit unit-sndtest unit-ratectl unit-display unit-follow unit-tearcheck bundle unzip gate-layout
	s01 s03 s08 s09 s10 s15 s16 s17 s17-screen s21 s22 s23 s24 s25 s29 os-splash os-relaunch
	s01-fallback"
while [ $# -gt 0 ]; do
	case $1 in
	-j) JOBS=${2:-}; shift 2 ;;
	--no-fallback-items) NOFB=1; shift ;;
	--all) ALL=1; shift ;;
	-*) echo "run-all: unknown option $1" >&2; exit 2 ;;
	*) break ;;
	esac
done
case $JOBS in ''|*[!0-9]*|0) echo "run-all: -j needs a positive number" >&2; exit 2 ;; esac
QLOCK=${FROG2000_QEMU_LOCK:-}
BOOTPAR=2
[ -z "$QLOCK" ] || BOOTPAR=1
SEL="$*"
LOGD=${FROG2000_RUNALL_LOGDIR:-$OUT/test}
mkdir -p "$OUT/test" "$LOGD"
SUMMARY=$LOGD/run-all.txt
: >"$SUMMARY"
pass=0 fail=0 skip=0

want() { # item
	if [ -z "$SEL" ]; then
		[ -z "$ALL" ] || return 0
		for s in $SHORT; do [ "$1" != "$s" ] || return 0; done
		return 1
	fi
	for s in $SEL; do
		case "$1" in "$s"*) return 0 ;; esac
		[ "=$1" != "$s" ] || return 0
	done
	return 1
}

"$HERE/../tools/setup-pylib.sh" >"$LOGD/run-all-pylib.log" 2>&1 ||
	echo "note: zopfli not installed (see $LOGD/run-all-pylib.log); large variants may not fit" | tee -a "$SUMMARY"
if ! "$HERE/guest/build.sh" >"$LOGD/run-all-guest-build.log" 2>&1; then
	echo "FAIL   guest-build  see $LOGD/run-all-guest-build.log" | tee -a "$SUMMARY"
	fail=$((fail + 1))
fi

LABELS=()
declare -A CMD
item() { # label command...
	want "$1" || return 0
	case $1 in *-fallback) [ "$NOFB" = 0 ] || return 0 ;; esac
	# a label used twice would run the last command twice and the first never
	if [ -n "${CMD[$1]:-}" ]; then
		echo "run-all: label $1 is used twice" >&2
		exit 2
	fi
	LABELS+=("$1")
	local l=$1; shift
	CMD[$l]=$(printf '%q ' "$@")
}
item unit python3 "$HERE/abcheck_test.py"
item unit-topup python3 "$HERE/../os/test/topup.py" --mutants
item unit-ratectl python3 "$HERE/../player/test/ratectl.py"
item unit-sndtest sh "$HERE/../lib/test/sndtest.sh"
item unit-display sh "$HERE/display-host.sh"
item unit-follow sh "$HERE/follow-host.sh"
item unit-tearcheck python3 "$HERE/tools/tearcheck_test.py"
CARD=${FROG2000_SD_BASE:-$OUT/sd}
if [ -d "$CARD" ]; then
	item bundle python3 "$HERE/../tools/bundlecheck.py" "$CARD"
else
	item bundle sh -c 'echo "SKIP bundlecheck: no card tree (tools/build-card.sh ... card)"; exit 77'
fi
item unzip python3 "$HERE/tools/unziptest.py" --zip "${FROG2000_CARD_ZIP:-}" --vm "${FROG2000_X86_VM:-}"
item gate-layout sh "$HERE/layout-gate.sh"
item self python3 "$HERE/qemu/selftest.py"
item gate-identity python3 "$HERE/qemu/gate_qemu.py" identity
item gate-battery python3 "$HERE/qemu/gate_qemu.py" battery
for s in "$HERE"/qemu/s[01][0-9]_*.py; do
	n=$(basename "$s" .py)
	l=${n%%_*}
	# several scripts of one scenario number: s17_cost -> s17-cost
	case $n in s17_cost|s17_screen) l=${n/_/-} ;; esac
	item "$l" python3 "$s"
done
item s20 python3 "$HERE/qemu/s20_sndlog.py"
item s21 python3 "$HERE/qemu/s21_recover.py"
item s22 python3 "$HERE/qemu/s22_follow.py"
item s23 python3 "$HERE/qemu/s23_omni.py"
item s24 python3 "$HERE/qemu/s24_bigcard.py"
item s25 python3 "$HERE/qemu/s25_menutick.py"
item s26 python3 "$HERE/qemu/s26_autosave.py"
item s27 python3 "$HERE/qemu/s27_savecut.py"
item s28 python3 "$HERE/qemu/s28_statepic.py"
item s29 python3 "$HERE/qemu/s29_pausekeys.py"
item s30 python3 "$HERE/qemu/s30_menukeys.py"
item s09-driver python3 "$HERE/qemu/s09_exitcodes.py" --driver
item probe-mounts python3 "$HERE/qemu/probe_mounts.py"
item probe-fatnames python3 "$HERE/qemu/probe_fatnames.py"
item probe-signals python3 "$HERE/qemu/probe_signals.py"
item probe-crash python3 "$HERE/qemu/s09_exitcodes.py" --crash
item probe-bootloop python3 "$HERE/qemu/probe_bootloop.py" -n 24 --parallel "$BOOTPAR" --timeout 120 \
	--screen screen-standin-termpet
for c in boot idle noready sdfail exit5 kfault splash sdlate sdnocard relaunch nolit bootlog stray; do
	item "os-$c" python3 "$HERE/qemu/os_gates.py" "$c"
done
item os-exit5-ownscreen python3 "$HERE/qemu/os_gates.py" exit5 --screen own --name os-exit5-ownscreen
for c in bootsector exfat blank; do
	item "os-sdcorrupt-$c" python3 "$HERE/qemu/os_gates.py" sdcorrupt --card "$c"
done
item os-idle-launcher python3 "$HERE/qemu/os_gates.py" idle --launcher real --name os-idle-launcher
# The fallback image (HZ 250, no hrtimers, no MMC poll patch): same
# userspace, so the checks whose outcome depends on the kernel.
FB="env FROG2000_ASD=$FALLBACK FROG2000_NAME_SUFFIX=-fallback"
item s01-fallback $FB python3 "$HERE/qemu/s01_boot.py"
item s10-fallback $FB python3 "$HERE/qemu/s10_watchdog.py"
item probe-crash-fallback $FB python3 "$HERE/qemu/s09_exitcodes.py" --crash
item probe-signals-fallback $FB python3 "$HERE/qemu/probe_signals.py"
item probe-bootloop-fallback $FB python3 "$HERE/qemu/probe_bootloop.py" -n 12 --parallel "$BOOTPAR" \
	--timeout 120 --screen screen-standin-termpet
for c in boot idle kfault splash sdfail sdlate sdnocard relaunch nolit bootlog stray; do
	item "os-$c-fallback" $FB python3 "$HERE/qemu/os_gates.py" "$c"
done
item s12-fallback $FB python3 "$HERE/qemu/s12_powercut.py" --phase writes
item os-idle-launcher-fallback $FB python3 "$HERE/qemu/os_gates.py" idle --launcher real \
	--name os-idle-launcher

# what every result depends on: binaries, card tree, QEMU, sources and tests.
# The scenario scripts (qemu/sNN_*.py) are left out here: each counts for the
# items that run it only (item_key), so that a corrected scenario does not
# repeat the others.  player/test/superfx* belong to no item.
KEY=$( {
	sha256sum "${FROG2000_ASD:-$OUT/os/bisrv.asd}" "$FALLBACK" "${FROG2000_LAUNCHER:-$OUT/launcher/frog2000-launcher}" \
		"${FROG2000_QEMU:-$FROG2000/build/in/qemu-system/qemu-10.2.2/build/qemu-system-mipsel}"
	find "${FROG2000_PLAYER_DIR:-$OUT/player}" "${FROG2000_BENCH_DIR:-$OUT/bench/device}" -maxdepth 1 -type f \
		-exec sha256sum {} + | sort
	find "$HERE" "$HERE/../lib" "$HERE/../player" "$HERE/../os" "$HERE/../init" "$HERE/../launcher" \
		"$HERE/../bench" "$HERE/../tools" -type f ! -name '*.md' ! -name '*.txt' ! -name '*.pyc' \
		! -path '*/qemu/s[0-9][0-9]_*.py' ! -path '*/player/test/superfx*' ! -path "$HERE/run-all.sh" \
		-exec sha256sum {} + | sort
} 2>/dev/null | sha256sum | cut -c1-32)
item_key() { # label: KEY, the item's command and the scenario scripts it reads
	local s=
	case $1 in
	os-*) s=$HERE/qemu/s12_powercut.py ;;
	*) s=$(tr ' ' '\n' <<<"${CMD[$1]}" | grep "/qemu/s[0-9][0-9]_") ;;
	esac
	# shellcheck disable=SC2086
	{ echo "$KEY ${CMD[$1]}"; [ -z "$s" ] || sha256sum $s; } | sha256sum | cut -c1-32
}

run_one() { # label
	local l=$1 log=$LOGD/run-all-$1.log t0=$SECONDS k
	k=$(item_key "$l")
	if [ -n "$QLOCK" ]; then
		eval "FROG2000_QEMU_LOCK_HELD=1 flock $(printf '%q' "$QLOCK") ${CMD[$l]}" >"$log" 2>&1
	else
		eval "${CMD[$l]}" >"$log" 2>&1
	fi
	echo "$? $((SECONDS - t0)) $k" >"$LOGD/run-all-$l.rc"
}
have() { # label: a finished, clean result with the same key
	local rc secs key
	[ -n "${FROG2000_RUNALL_RESUME:-}" ] && [ -f "$LOGD/run-all-$1.rc" ] && [ -f "$LOGD/run-all-$1.log" ] || return 1
	read -r rc secs key <"$LOGD/run-all-$1.rc" || return 1
	[ "$key" = "$(item_key "$1")" ] && { [ "$rc" = 0 ] || [ "$rc" = 77 ]; }
}
if [ -n "${FROG2000_RUNALL_KEYS:-}" ]; then
	for l in "${LABELS[@]}"; do echo "$l $(item_key "$l")"; done
	exit 0
fi
for l in "${LABELS[@]}"; do have "$l" || rm -f "$LOGD/run-all-$l.rc"; done
running=0
for l in "${LABELS[@]}"; do
	[ ! -f "$LOGD/run-all-$l.rc" ] || continue
	if [ "$JOBS" -le 1 ]; then
		run_one "$l"
	else
		while [ "$running" -ge "$JOBS" ]; do wait -n; running=$((running - 1)); done
		run_one "$l" &
		running=$((running + 1))
	fi
done
wait

for l in "${LABELS[@]}"; do
	log=$LOGD/run-all-$l.log
	read -r rc secs _ <"$LOGD/run-all-$l.rc" || { rc=1; secs=?; }
	line=$(grep -E '^SCENARIO ' "$log" | tail -n 1)
	case $rc in
	0) st=PASS; pass=$((pass + 1)) ;;
	77) st=SKIP; skip=$((skip + 1)) ;;
	*) st=FAIL; fail=$((fail + 1)) ;;
	esac
	[ -n "$line" ] || line="$l: $(tail -n 1 "$log")"
	printf '%-6s %-24s %5ss %s\n' "$st" "$l" "$secs" "$line" | tee -a "$SUMMARY"
done
echo "run-all: pass=$pass fail=$fail skip=$skip jobs=$JOBS image=${FROG2000_ASD:-$OUT/os/bisrv.asd}${QLOCK:+ lock=$QLOCK} (summary $SUMMARY)" | tee -a "$SUMMARY"
[ "$fail" -eq 0 ]
}
main "$@"
