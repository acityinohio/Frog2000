#!/bin/sh
# SPDX-License-Identifier: MIT
#
# tools/qemu-sf2000/build.sh [build|revert|status]
#
# Rebuilds the SF2000 system emulator in place (docs/design.md §3.4) with
# 0001-battery-raw.patch: a writable "battery-raw" uint8 machine property
# (default 200) that the SAR ADC model returns in CTRL0[23:16], and
# 0002-battery-cold.patch: "battery-cold-raw" / "-reads" / "-ms", wrong
# conversions right after an ADC enable (off by default), and
# 0003-gma-vblank-latch.patch: "gma-vblank-latch" / "gma-refresh-hz" (GMA
# commits held to a frame tick) and "gma-oracle" with read-only counters of GE
# writes into the scanned or staged page, and "gma-home-page" (is the newest
# frame copied into the home page before it is scanned again?) (docs/design.md §6.11;
# all off by default), and
# 0004-audio-dma-amp-off.patch: "audio-dma-amp-off" (SND0 DMA keeps running,
# silent, while the amplifier GPIO is off, as on the board) and the read-only
# "audio-amp-off-frames" counter (docs/design.md §6.5; on by default, =off for the
# old model), and
# 0005-gma-refresh-timing.patch: "gma-refresh-mhz" (a fractional latch tick,
# e.g. 48897 for the device's 48.897 Hz), "gma-vou-clock-hz" (the tick from
# the VOU raster HD_TIMING2 at that pixel clock, so a run-time line-length
# change moves it) and the read-only "gma-ticks" (docs/design.md §6.11; off by
# default).
# 0006-audio-stock-profile.patch: SND0 accepts the stock firmware's
# 2-channel DMA word (0x0a11xxxx) and 48fs PLL words with bits 22:10 kept
# (kernel patch 0009); "audio-dma" reports channels=N.
# 0009-display-mcu-panel.patch: "panel-mcu" (off by default): the panel in
# 8080 MCU mode, the VOU latching its timing only through the full sequence,
# the glass in screendumps, and the screen-mode counters (docs/design.md §6.11
# "Screen modes"; test/qemu/s17_screen.py).  Adds hw/mips/sf2000-mcu.c.inc.
# Round 5 Locked model: the panel's own clock, GSCAN, PORCTRL/FRCTRL2,
# RAMRD, live frame length, GE rotation candidates, seam/hitch oracles
# ("panel-scan-log" and others).
# 0007-audio-stock-start.patch: SND0 also runs on the stock firmware's
# start (engines 1 and 2 armed, +0x04 bits 1, 2, 9, 10) without SND0+0x50
# bit 29 (kernel 0009 stock_test/stock_opt bit 13).
# 0008-audio-cursor-device.patch: SND0 as the device log of round 3 shows it
# (16-bit unit cursors, readout gating, the A/V-sync mode's reloads and
# freeze, DAC byte 0 write-once, the amplifier and T07 pins), hostile
# variants and a capture for the sound gates: "snd-variant", "snd-capture",
# "snd-legacy" (the older ideal model), read-only "snd-stats"/"snd-regs"
# (kernel patch 0010; test/qemu/s18_sndmodel.py, s19_sndsurvive.py).  Adds
# hw/mips/sf2000-snd.c.inc.
# 0010-audio-pins-ceiling.patch: SND0 for kernel patch 0011: T07 low
# silences the speaker, T15 as an input ("t15=" snd-variant word),
# "t07-ideal", and the pin counters in "snd-stats" (test/qemu/s18_sndmodel.py).
# 0011-panel-gscan-rest.patch: the scan-line counter answers 1 for about 25
# lines round the blanking, as the console's does; "panel-gscan-ideal=1"
# counts through (test/qemu/s22_follow.py).
# 0012-ge-fault.patch: "ge-fault", faults of the drawing engine for tests
# (theories; none was seen on the console), off by default, and lists with
# 0x81 records of more than one word (test/qemu/s22_follow.py "engine").
# 0013-slow-card.patch: SF2000_SDIO_SLOW, a card that takes its time (rates,
# delays, a long stop in a write), off by default (test/qemu/s26_autosave.py).
#
#   build   (default) save build/qemu-system-mipsel as qemu-system-mipsel.orig
#           if no .orig exists yet, apply the patches in order to
#           hw/mips/sf2000.c (each unless already applied), then rebuild
#           incrementally with ninja.
#   revert  reverse the patches and put the .orig binary back.
#   status  say which patches are applied and which binaries exist.
#
# Environment: QEMU_SRC (default build/in/qemu-system/qemu-10.2.2),
#              FROG2000_OUT (build log goes to $FROG2000_OUT/qemu-sys/build.log).
# The .orig binary is never overwritten once saved.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}
HERE=$(cd "$(dirname "$0")" && pwd)
QSRC=${QEMU_SRC:-$FROG2000/build/in/qemu-system/qemu-10.2.2}
OUT=${FROG2000_OUT:-$FROG2000/build/out}
B=$QSRC/build
BIN=$B/qemu-system-mipsel
P=$HERE/0001-battery-raw.patch
P2=$HERE/0002-battery-cold.patch
P3=$HERE/0003-gma-vblank-latch.patch
P4=$HERE/0004-audio-dma-amp-off.patch
P5=$HERE/0005-gma-refresh-timing.patch
P6=$HERE/0006-audio-stock-profile.patch
P7=$HERE/0007-audio-stock-start.patch
P8=$HERE/0008-audio-cursor-device.patch
P9=$HERE/0009-display-mcu-panel.patch
P10=$HERE/0010-audio-pins-ceiling.patch
P11=$HERE/0011-panel-gscan-rest.patch
P12=$HERE/0012-ge-fault.patch
P13=$HERE/0013-slow-card.patch
LOG=$OUT/qemu-sys/build.log
mkdir -p "$OUT/qemu-sys"

die() { echo "qemu-sf2000: $*" >&2; exit 1; }
applied() { patch -d "$QSRC" -p1 -R -f -s --dry-run < "${1:-$P}" >/dev/null 2>&1; }
# Each patch applies on top of the previous ones: applied3 means all three.
applied2() { applied "$P2"; }
applied3() { applied "$P3"; }
applied4() { applied "$P4"; }
applied5() { applied "$P5"; }
applied6() { applied "$P6"; }
applied7() { applied "$P7"; }
applied8() { applied "$P8"; }
applied9() { applied "$P9"; }
applied10() { applied "$P10"; }
applied11() { applied "$P11"; }
applied12() { applied "$P12"; }
applied13() { applied "$P13"; }
# apply_one FILE NAME: apply unless already applied.
apply_one() {
	if applied "$1"; then
		echo "$2 already applied"
	else
		patch -d "$QSRC" -p1 -f -s --dry-run < "$1" >/dev/null ||
			die "$2 does not apply to $QSRC"
		patch -d "$QSRC" -p1 -f -s --no-backup-if-mismatch < "$1"
		echo "applied $2"
	fi
}

# patch_n N: the file of patch N (1..13).
patch_n() {
	case $1 in
	1) echo "$P" ;; 2) echo "$P2" ;; 3) echo "$P3" ;; 4) echo "$P4" ;; 5) echo "$P5" ;;
	6) echo "$P6" ;; 7) echo "$P7" ;; 8) echo "$P8" ;; 9) echo "$P9" ;; 10) echo "$P10" ;;
	11) echo "$P11" ;; 12) echo "$P12" ;; 13) echo "$P13" ;;
	esac
}
# applied_top: the highest patch that reverse-applies (0: none).
applied_top() {
	n=13
	while [ "$n" -ge 1 ]; do
		applied "$(patch_n "$n")" && { echo "$n"; return; }
		n=$((n - 1))
	done
	echo 0
}
# check_stack N: patches N..1 reverse one after the other on a copy of
# hw/mips/sf2000*.
check_stack() {
	[ "$1" -ge 1 ] || return 0
	t=$(mktemp -d)
	mkdir -p "$t/hw/mips"
	cp -p "$QSRC"/hw/mips/sf2000* "$t/hw/mips/"
	n=$1
	while [ "$n" -ge 1 ]; do
		patch -d "$t" -p1 -R -f -s --no-backup-if-mismatch < "$(patch_n "$n")" >/dev/null 2>&1 ||
			{ rm -rf "$t"; return 1; }
		n=$((n - 1))
	done
	left=$(ls "$t/hw/mips")
	rm -rf "$t"
	[ "$left" = sf2000.c ]
}

case ${1:-build} in
build)
	[ -f "$QSRC/hw/mips/sf2000.c" ] || die "no $QSRC/hw/mips/sf2000.c"
	[ -f "$B/build.ninja" ] || die "no configured build in $B"
	if [ ! -f "$BIN.orig" ]; then
		[ -x "$BIN" ] || die "no $BIN to save"
		[ "$(applied_top)" -eq 0 ] || die "patch already applied but no .orig saved; refusing"
		cp -p "$BIN" "$BIN.orig.tmp"
		mv -f "$BIN.orig.tmp" "$BIN.orig"
		echo "saved original binary: $BIN.orig"
	fi
	sha256sum "$BIN.orig" > "$OUT/qemu-sys/orig.sha256"
	# The patches are layered: only the top applied one reverse-applies on
	# the tree as it is.  Find it, check that the whole stack below it
	# reverses cleanly on a copy (a stale or half-applied file stops the
	# build instead of compiling it), then apply the ones above it.
	top=$(applied_top)
	check_stack "$top" || die "the applied stack 0001..000$top does not reverse cleanly; fix $QSRC/hw/mips by hand"
	echo "applied: 0001..000$top"
	i=$((top + 1))
	while [ "$i" -le 13 ]; do
		f=$(patch_n "$i")
		apply_one "$f" "$(basename "$f")"
		i=$((i + 1))
	done
	echo "ninja -C $B qemu-system-mipsel (log: $LOG)"
	ninja -C "$B" qemu-system-mipsel > "$LOG" 2>&1 || { tail -40 "$LOG" >&2; die "build failed"; }
	for prop in battery-raw battery-cold-raw gma-vblank-latch gma-oracle gma-home-page audio-dma-amp-off gma-refresh-mhz gma-vou-clock-hz gma-vou-hsync-wo ge-wedge ge-fault panel-mcu panel-scan-log panel-gscan-ideal snd-variant snd-capture; do
		"$BIN" -M sf2000,help 2>&1 | grep -q "$prop=" ||
			die "built binary has no $prop property"
	done
	"$BIN" -M sf2000,help 2>&1 | grep -E 'battery-|gma-|audio-'
	ls -l "$BIN" "$BIN.orig"
	;;
revert)
	if applied13; then
		patch -d "$QSRC" -p1 -R -f -s --no-backup-if-mismatch < "$P13"
		echo "reversed 0013-slow-card.patch"
	fi
	if applied12; then
		patch -d "$QSRC" -p1 -R -f -s --no-backup-if-mismatch < "$P12"
		echo "reversed 0012-ge-fault.patch"
	fi
	if applied11; then
		patch -d "$QSRC" -p1 -R -f -s --no-backup-if-mismatch < "$P11"
		echo "reversed 0011-panel-gscan-rest.patch"
	fi
	if applied10; then
		patch -d "$QSRC" -p1 -R -f -s --no-backup-if-mismatch < "$P10"
		echo "reversed 0010-audio-pins-ceiling.patch"
	fi
	if applied9; then
		patch -d "$QSRC" -p1 -R -f -s --no-backup-if-mismatch < "$P9"
		echo "reversed 0009-display-mcu-panel.patch"
	fi
	if applied8; then
		patch -d "$QSRC" -p1 -R -f -s --no-backup-if-mismatch < "$P8"
		echo "reversed 0008-audio-cursor-device.patch"
	fi
	if applied7; then
		patch -d "$QSRC" -p1 -R -f -s --no-backup-if-mismatch < "$P7"
		echo "reversed 0007-audio-stock-start.patch"
	fi
	if applied6; then
		patch -d "$QSRC" -p1 -R -f -s --no-backup-if-mismatch < "$P6"
		echo "reversed 0006-audio-stock-profile.patch"
	fi
	if applied5; then
		patch -d "$QSRC" -p1 -R -f -s --no-backup-if-mismatch < "$P5"
		echo "reversed 0005-gma-refresh-timing.patch"
	fi
	if applied4; then
		patch -d "$QSRC" -p1 -R -f -s --no-backup-if-mismatch < "$P4"
		echo "reversed 0004-audio-dma-amp-off.patch"
	fi
	if applied3; then
		patch -d "$QSRC" -p1 -R -f -s --no-backup-if-mismatch < "$P3"
		echo "reversed 0003-gma-vblank-latch.patch"
	fi
	if applied2; then
		patch -d "$QSRC" -p1 -R -f -s --no-backup-if-mismatch < "$P2"
		echo "reversed 0002-battery-cold.patch"
	fi
	if applied; then
		patch -d "$QSRC" -p1 -R -f -s --no-backup-if-mismatch < "$P"
		echo "reversed 0001-battery-raw.patch"
	fi
	[ -f "$BIN.orig" ] || die "no $BIN.orig"
	cp -p "$BIN.orig" "$BIN.tmp" && mv -f "$BIN.tmp" "$BIN"
	echo "restored $BIN from .orig"
	;;
status)
	top=$(applied_top)
	if [ "$top" -eq 0 ]; then echo "source: original"
	elif check_stack "$top"; then echo "source: patched (0001..000$top)"
	else echo "source: INCONSISTENT (top 000$top, the stack below does not reverse)"; fi
	ls -l "$BIN" "$BIN.orig" 2>/dev/null || true
	for prop in battery-raw gma-oracle audio-dma-amp-off gma-refresh-mhz; do
		if "$BIN" -M sf2000,help 2>&1 | grep -q "$prop="; then
			echo "binary: has $prop"
		else
			echo "binary: no $prop"
		fi
	done
	;;
*) die "usage: build.sh [build|revert|status]" ;;
esac
