#!/bin/sh
# SPDX-License-Identifier: MIT
#
# tools/mksd.sh: assemble the Frog2000 SD card (docs/design.md §2), validate it
# and zip it.
#
#   mksd.sh [--dev] [--partial] [--no-zip] [--no-bench] [--bios-name NAME]
#           [--allow-unsafe-bios-name] [--asd F] [--fallback F]
#           [--players DIR] [--bench-bin DIR] [--bench-jobs DIR]
#           [--sd DIR] [--zip FILE]
#
# Without --dev (or FROG2000_DEV=1): the release card, for players.  It has no
# bench folder, and its boot image never shows a Benchmark entry.  With --dev:
# the development card, with the benchmark, the boot images of os/build.sh --dev
# ($OUT/os/dev/bisrv.asd, $OUT/os/dev/fallback/bisrv.asd), the tree $OUT/sd-dev
# and the zip $OUT/Frog2000-dev-sdcard.zip.
#
# Components (flag, or environment variable of the same meaning):
#   required  main boot image  --asd       ASD_MAIN      $OUT/os/bisrv.asd
#             fallback image   --fallback  ASD_FALLBACK  $OUT/os/fallback/bisrv.asd
#             players          --players   PLAYER_DIR    $OUT/player
#                              frog2000-<core> for CORES (default: gambatte
#                              gpsp_multicore quicknes snes genesis pce_fast)
#             (the launcher lives inside the boot image)
#   --dev     benchmark        --bench-bin BENCH_BIN_DIR $OUT/bench/device
#                              frogbench-run and frogbench-<core>-frog2000 from there,
#                              and the extra builds BENCH_EXTRA (default
#                              none; e.g. frogbench-gpsp_multicore-nog8, the
#                              GBA core without G8, for a comparison job.
#                              G8 itself is in
#                              frogbench-gpsp_multicore-frog2000);
#                              baselines BENCH_BASELINES from BENCH_BASELINE_DIR
#                              (build/baseline);
#                              --bench-jobs BENCH_JOBS_DIR (bench):
#                              the job files BENCH_JOBS (Omni-Bench.fbench;
#                              the other *.fbench there are for our tests)
#                              and README-bench.txt.  Every headless
#                              binary a copied job file names must be on the
#                              card (bench/bin/): a missing one is a
#                              validation failure, except a baseline, which
#                              is a missing optional component (its jobs
#                              print SKIP).
#             README-Frog2000.txt  README   frog2000/README-Frog2000.txt
#             title databases  TITLES_DIR $OUT/artpack/titles/*.db -> system/titles/
#                              (tools/artpack/build.sh), with their
#                              CC-BY-SA 4.0 licence and attribution from
#                              ARTPACK_LIC ($OUT/artpack/licenses; required
#                              when databases are shipped)
#             licences         Frog2000's own MIT licence ($REPO/LICENSE), each
#                              shipped core's licence (cores/<core>/
#                              LICENSE*, $OUT/cores/<core>.license*, else the
#                              pinned source tree: $FROG2000_DEPS/<core>, the
#                              frontend's core sources for gpSP), QuickNES's
#                              LGPL text, the notices of parts inside the
#                              cores, libretro-common's MIT notice, the GCC
#                              runtime's licence,
#                              libfrog's third-party code, the kernel,
#                              uClibc-ng and frog2k notices.  A shipped player
#                              without a core licence is a missing required
#                              component.
# Missing optional components are reported.  Missing required components
# are fatal unless --partial (tests), which still builds and zips the tree
# and marks the manifest PARTIAL.
#
# Boot image name: BISRV.ASD by default (FAT is case-insensitive, so this is
# docs/design.md §2's /bios/bisrv.asd).  An all-upper-case 8.3 name is stored as a
# bare short entry by every writer (mtools, Windows, macOS and a Linux vfat
# mount with its default shortname=mixed), so bios/ holds 3 slots (., ..,
# BISRV.ASD) whoever copies the card.  A lower-case "bisrv.asd" copied by
# Linux gets an extra long-name slot: 4 slots, the bootloader's 4n lock-up.
# The same 8.3 short entry "BISRV   ASD" is what the stock bootloader reads
# for a Windows-written lower-case name (NT case bits only change how it is
# displayed).  The fallback image is shipped under the same name, so copying
# it over bios/ keeps the count.  --bios-name picks another spelling of
# that name: the stage-2 bootloader only boots bisrv.asd (any letter case),
# so mksd refuses every other name, and refuses a spelling that any
# modelled writer would make unsafe unless --allow-unsafe-bios-name.
#
# Nothing that is the player's own: the card already holds games, saves, art and
# settings, and Finder's "Replace" deletes what a folder held before.  So the
# tree has no rom, roms or save folder and no empty folder (the launcher, the
# players and the benchmark make what they need), and tools/bundlecheck.py
# refuses every path that is the player's or the art pack's.
#
# Validation: bios/ holds exactly the boot image; both ASDs pass the LCFG
# size/CRC check; the stage-2 size limit; every ELF passes audit.sh; the
# root holds only the docs/design.md §2 entries; a FAT32 image of the tree written
# with mtools gives a bios/ directory entry count that avoids the stock
# bootloader's 4n / 4n+1 lock-up (tools/fatprobe.py), and so does
# the model for Linux, Windows and macOS writers; the zip lists exactly the
# tree.
#
# Outputs: $OUT/sd (the tree; --sd or SD_DIR), $OUT/Frog2000-sdcard.zip (--zip
# or ZIP), and next to the zip <zip>.manifest.txt and <zip>.sha256; the log
# goes to $OUT/mksd.log (MKSD_LOG).  Inside the tree: system/MANIFEST.txt
# and system/SHA256SUMS.txt.  The zip holds files only, no folder entries.
set -eu
DEV=${FROG2000_DEV:-0}
for a in "$@"; do [ "$a" != --dev ] || DEV=1; done
HERE=$(cd "$(dirname "$0")" && pwd)
FROG2000=$(cd "$HERE/.." && pwd)
REPO=$FROG2000
OUT=${FROG2000_OUT:-$FROG2000/build/out}
WORK=${FROG2000_WORK:-$FROG2000/build/in}
KSRC=${KSRC:-$FROG2000/build/in/linux-7.1.4}
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
DEPS=${FROG2000_DEPS:-$WORK/deps}
if [ "$DEV" = 1 ]; then
	SD=${SD_DIR:-$OUT/sd-dev}; ZIP=${ZIP:-$OUT/Frog2000-dev-sdcard.zip}; ASDS=$OUT/os/dev
else
	SD=${SD_DIR:-$OUT/sd}; ZIP=${ZIP:-$OUT/Frog2000-sdcard.zip}; ASDS=$OUT/os
fi
ASD_MAIN=${ASD_MAIN:-$ASDS/bisrv.asd}
ASD_FALLBACK=${ASD_FALLBACK:-}
PLAYER_DIR=${PLAYER_DIR:-$OUT/player}
CORES=${CORES:-gambatte gpsp_multicore quicknes snes genesis pce_fast}
BENCH_BIN_DIR=${BENCH_BIN_DIR:-$OUT/bench/device}
BENCH_BASELINE_DIR=${BENCH_BASELINE_DIR:-$FROG2000/build/baseline}
BENCH_BASELINES=${BENCH_BASELINES-frogbench-snes9x2005-pic-O2 frogbench-gpsp-multicore-shipped frogbench-picodrive-pic-O3 frogbench-quicknes-pic-O2 frogbench-gambatte-pic-O2}
BENCH_EXTRA=${BENCH_EXTRA-}
BENCH_JOBS_DIR=${BENCH_JOBS_DIR:-$FROG2000/bench}
BENCH_JOBS=${BENCH_JOBS:-Omni-Bench.fbench}
README=${README:-$FROG2000/README-Frog2000.txt}
BIOS_NAME=${BIOS_NAME:-BISRV.ASD}
PARTIAL=0; DOZIP=1; DOBENCH=$DEV; ALLOW_UNSAFE_NAME=0
STAGE2_MAX=$((0xF00001))

while [ $# -gt 0 ]; do
	case $1 in
	--dev) shift ;;
	--partial) PARTIAL=1; shift ;;
	--no-zip) DOZIP=0; shift ;;
	--no-bench) DOBENCH=0; shift ;;
	--bios-name) BIOS_NAME=$2; shift 2 ;;
	--allow-unsafe-bios-name) ALLOW_UNSAFE_NAME=1; shift ;;
	--asd) ASD_MAIN=$2; shift 2 ;;
	--fallback) ASD_FALLBACK=$2; shift 2 ;;
	--players) PLAYER_DIR=$2; shift 2 ;;
	--bench-bin) BENCH_BIN_DIR=$2; shift 2 ;;
	--bench-jobs) BENCH_JOBS_DIR=$2; shift 2 ;;
	--sd) SD=$2; shift 2 ;;
	--zip) ZIP=$2; shift 2 ;;
	-h|--help) sed -n '3,/^set -eu/p' "$0" | sed '$d'; exit 0 ;;
	*) echo "mksd: unknown argument $1" >&2; exit 2 ;;
	esac
done
# The stage-2 bootloader loads /bios/bisrv.asd only (FAT lookups ignore
# letter case): any other name would give a card that does not boot.
case $(printf '%s' "$BIOS_NAME" | tr 'A-Z' 'a-z') in
bisrv.asd) ;;
*) echo "mksd: --bios-name $BIOS_NAME: the bootloader only loads bisrv.asd (any letter case)" >&2; exit 2 ;;
esac
if [ -z "$ASD_FALLBACK" ]; then
	ASD_FALLBACK=$ASDS/fallback/bisrv.asd
fi

T=$SD.tmp
rm -rf "$T"
mkdir -p "$T"
LOG=$T.log; : > "$LOG"
COMP=$T.components; : > "$COMP"   # status<TAB>component<TAB>detail
MISSING_REQ=0
say() { echo "mksd: $*" | tee -a "$LOG"; }
record() { printf '%s\t%s\t%s\n' "$1" "$2" "$3" >> "$COMP"; }
missing_required() {
	MISSING_REQ=$((MISSING_REQ + 1))
	record MISSING-REQUIRED "$1" "$2"
	say "MISSING (required) $1: $2"
}
missing_optional() { record missing-optional "$1" "$2"; say "missing (optional) $1: $2"; }
is_elf() { [ "$(head -c 4 "$1" 2>/dev/null | od -An -c | tr -d ' ')" = '177ELF' ]; }
AUDIT_FAIL=0
audit() { # file label
	if ! "$FROG2000/tools/audit.sh" "$1" >> "$LOG" 2>&1; then
		say "AUDIT FAILED $2 ($1)"; AUDIT_FAIL=1
	fi
}
asd_check() { # file label
	sz=$(stat -c %s "$1")
	if [ "$sz" -ge "$STAGE2_MAX" ]; then say "$2: $sz bytes, over the stage-2 limit"; return 1; fi
	python3 "$HERE/asdvariant.py" check "$1" >> "$LOG" 2>&1 || { say "$2: LCFG check failed"; return 1; }
	return 0
}

# ---- skeleton (docs/design.md §2) ----------------------------------------------------
for d in bios system/cores system/fallback system/licenses; do
	mkdir -p "$T/$d"
done
# the boot log, pre-allocated (8192 bytes): with /system/frog2000-debug the
# launcher only rewrites it in place, never creates it (os/README.md
# "Boot log": creating a file on the device is not power-cut safe)
cp "$HERE/../os/frog2000-boot.log" "$T/system/frog2000-boot.log"

# ---- boot images -------------------------------------------------------------
if [ -f "$ASD_MAIN" ]; then
	if asd_check "$ASD_MAIN" "main ASD"; then
		cp "$ASD_MAIN" "$T/bios/$BIOS_NAME"
		record ok "boot image" "$ASD_MAIN -> bios/$BIOS_NAME"
	else
		missing_required "boot image" "$ASD_MAIN fails the LCFG/size check"
	fi
else
	missing_required "boot image" "$ASD_MAIN"
fi
if [ -f "$ASD_FALLBACK" ]; then
	if asd_check "$ASD_FALLBACK" "fallback ASD"; then
		cp "$ASD_FALLBACK" "$T/system/fallback/$BIOS_NAME"
		record ok "fallback image" "$ASD_FALLBACK -> system/fallback/$BIOS_NAME"
	else
		missing_required "fallback image" "$ASD_FALLBACK fails the LCFG/size check"
	fi
else
	missing_required "fallback image" "$ASD_FALLBACK"
fi

# ---- players -----------------------------------------------------------------
for core in $CORES; do
	p=$PLAYER_DIR/frog2000-$core
	if [ -f "$p" ] && is_elf "$p"; then
		cp "$p" "$T/system/cores/frog2000-$core"
		chmod 0755 "$T/system/cores/frog2000-$core"
		audit "$T/system/cores/frog2000-$core" "player $core"
		record ok "player $core" "$p"
	else
		missing_required "player $core" "$p"
	fi
done

# ---- benchmark (optional) ----------------------------------------------------
if [ "$DOBENCH" = 1 ]; then
	if [ -f "$BENCH_BIN_DIR/frogbench-run" ]; then
		mkdir -p "$T/bench/bin"
		cp "$BENCH_BIN_DIR/frogbench-run" "$T/bench/bin/"
		record ok "bench frogbench-run" "$BENCH_BIN_DIR/frogbench-run"
		# by name: an older build can have left the program of another core there
		for core in $CORES; do
			f=$BENCH_BIN_DIR/frogbench-$core-frog2000
			[ -f "$f" ] || continue
			cp "$f" "$T/bench/bin/"
			record ok "bench $(basename "$f")" "$f"
		done
		# round 5: no Sound picker on the card (bench/dev/; the launcher
		# deletes an older card's bench/bin/soundpick, frog_snd_retire)
		for b in $BENCH_EXTRA; do
			if [ -f "$BENCH_BIN_DIR/$b" ]; then
				cp "$BENCH_BIN_DIR/$b" "$T/bench/bin/"
				record ok "bench $b" "$BENCH_BIN_DIR/$b"
			else
				missing_optional "bench $b" "$BENCH_BIN_DIR/$b"
			fi
		done
		for b in $BENCH_BASELINES; do
			if [ -f "$BENCH_BASELINE_DIR/$b" ]; then
				cp "$BENCH_BASELINE_DIR/$b" "$T/bench/bin/"
				record ok "bench baseline $b" "$BENCH_BASELINE_DIR/$b"
			else
				missing_optional "bench baseline $b" "$BENCH_BASELINE_DIR/$b"
			fi
		done
		for f in "$T/bench/bin"/*; do
			chmod 0755 "$f"
			audit "$f" "bench $(basename "$f")"
		done
		n=0
		for j in $BENCH_JOBS; do
			j=$BENCH_JOBS_DIR/$j
			[ -f "$j" ] || { missing_optional "bench job" "$j"; continue; }
			cp "$j" "$T/bench/"; n=$((n + 1))
			record ok "bench job $(basename "$j")" "$j"
		done
		[ "$n" -gt 0 ] || missing_optional "bench jobs" "$BENCH_JOBS_DIR/*.fbench (no Benchmark row without them)"
		if [ -f "$BENCH_JOBS_DIR/README-bench.txt" ]; then
			cp "$BENCH_JOBS_DIR/README-bench.txt" "$T/bench/"
		else
			missing_optional "bench README" "$BENCH_JOBS_DIR/README-bench.txt"
		fi
	else
		missing_optional "benchmark suite" "$BENCH_BIN_DIR/frogbench-run (no /bench on the card)"
	fi
fi

# ---- README ------------------------------------------------------------------
if [ -f "$README" ]; then
	cp "$README" "$T/README-Frog2000.txt"
	record ok "README" "$README"
else
	missing_optional "README" "$README"
fi

# ---- title databases (tools/artpack/build.sh) ---------------------------
# Optional: without them the launcher titles games by file name; with any,
# all of them are required.  The art packs are not on the main card
# (Frog2000-artpack.zip from tools/artpack/mkzip.sh, unzipped over it by the
# user), and neither is a /system/cache (the launcher makes it).
TITLES_DIR=${TITLES_DIR:-$OUT/artpack/titles}
ARTPACK_LIC=${ARTPACK_LIC:-$OUT/artpack/licenses}
nt=0
for f in "$TITLES_DIR"/*.db; do
	[ -f "$f" ] || continue
	mkdir -p "$T/system/titles"
	cp "$f" "$T/system/titles/"; nt=$((nt + 1))
done
if [ "$nt" -gt 0 ]; then
	for sys in gb gbc gba nes snes genesis sms gg pce; do
		[ -f "$T/system/titles/$sys.db" ] ||
			missing_required "title database $sys" "$TITLES_DIR/$sys.db (the others are there)"
	done
	record ok "title databases" "$nt from $TITLES_DIR"
else
	missing_optional "title databases" "$TITLES_DIR/*.db (games titled by file name)"
fi

# ---- licences ----------------------------------------------------------------
LIC=$T/system/licenses
lic() { # source dest-name component
	if [ -f "$1" ]; then
		cp "$1" "$LIC/$2"
		printf '%-34s %s\n' "$2" "$3" >> "$LIC.index"
		record ok "licence $2" "$1"
		return 0
	fi
	return 1
}
: > "$LIC.index"
for d in "$FROG2000"/lib/third_party/*/; do
	n=$(basename "$d")
	for f in "$d"LICENSE* "$d"COPYING*; do
		[ -f "$f" ] && lic "$f" "$n-$(basename "$f").txt" "$n (libfrog third-party code)"
	done
done
for comp in launcher player bench lib init os; do
	for f in "$FROG2000/$comp"/LICENSE* "$FROG2000/$comp"/COPYING*; do
		[ -f "$f" ] && lic "$f" "frog2000-$comp-$(basename "$f").txt" "Frog2000 $comp"
	done
done
# Frog2000 itself (launcher, players' host code, libfrog, init, bench): MIT.
lic "$REPO/LICENSE" "frog2000-LICENSE.txt" "Frog2000 (MIT): launcher, players, libfrog, frog2000-init, frogbench-run, the emulators of Super NES and Genesis" ||
	missing_required "Frog2000 licence" "$REPO/LICENSE"
# The title databases are CC-BY-SA 4.0 (No-Intro data via libretro-database).
if [ -d "$T/system/titles" ]; then
	lic "$ARTPACK_LIC/CC-BY-SA-4.0.txt" "CC-BY-SA-4.0.txt" "title databases (system/titles): CC-BY-SA 4.0" ||
		missing_required "title database licence" "$ARTPACK_LIC/CC-BY-SA-4.0.txt"
	lic "$ARTPACK_LIC/titles-and-art-ATTRIBUTION.txt" "titles-and-art-ATTRIBUTION.txt" "sources and attribution of the title databases and art packs" ||
		missing_required "title database attribution" "$ARTPACK_LIC/titles-and-art-ATTRIBUTION.txt"
fi
lic "$DEPS/gpsp_multicore/bios/README.md" "core-gpsp_multicore-bios.txt" "free GBA BIOS inside frog2000-gpsp_multicore (GPL-2.0-or-later)" ||
	missing_required "free GBA BIOS licence" "$DEPS/gpsp_multicore/bios/README.md"
# The cores' licences come from the pinned source trees the archives are
# built from (cores/<core>/build.sh: $DEPS/<core>).  First existing candidate wins.
core_licence() { # core -> "file|dest|description" lines
	case $1 in
	gambatte) echo "$DEPS/gambatte/COPYING|core-gambatte-COPYING.txt|Gambatte (GPL-2.0), frog2000-gambatte" ;;
	quicknes) echo "$DEPS/quicknes/LICENSE|core-quicknes-LICENSE.txt|QuickNES_Core (GPL-2.0 for the libretro port; blargg's Nes_Emu files LGPL-2.1-or-later, core-quicknes-LGPL-2.1.txt), frog2000-quicknes" ;;
	snes) echo "$REPO/LICENSE|core-snes-LICENSE.txt|frog2000-snes, Frog2000's own Super NES emulator (MIT)" ;;
	genesis) echo "$REPO/LICENSE|core-genesis-LICENSE.txt|frog2000-genesis, Frog2000's own emulator of Genesis, Master System and Game Gear (MIT)" ;;
	gpsp_multicore) echo "$DEPS/gpsp_multicore/COPYING|core-gpsp_multicore-COPYING.txt|gpSP multicore (GPL-2.0), frog2000-gpsp_multicore" ;;
	pce_fast) echo "$DEPS/pce_fast/COPYING|core-pce_fast-COPYING.txt|Beetle PCE Fast, from Mednafen (GPL-2.0-or-later), frog2000-pce_fast" ;;
	esac
}
for core in $CORES; do
	found=0
	for f in "$FROG2000/cores/$core"/LICENSE* "$FROG2000/cores/$core"/COPYING* \
		"$OUT/cores/$core".license* "$OUT/cores/licenses/$core"[.-]*; do
		[ -f "$f" ] && lic "$f" "core-$core-$(basename "$f" | sed 's/\.txt$//').txt" "$core core (frog2000-$core)" && found=1
	done
	if [ "$found" = 0 ]; then
		while IFS='|' read -r src dst desc; do
			[ -n "$src" ] || continue
			lic "$src" "$dst" "$desc" && { found=1; break; }
		done <<EOT
$(core_licence "$core")
EOT
	fi
	if [ "$found" = 0 ] && [ -f "$T/system/cores/frog2000-$core" ]; then
		missing_required "licence for core $core" "no licence text found (cores/$core/LICENSE*, \$OUT/cores/$core.license*, or the pinned source tree)"
	fi
done
# frog2k's own benchmark programs for the Super NES and the Genesis have other emulators than the card.
compared() { ls "$T"/bench/bin/frogbench-"$1"-* > /dev/null 2>&1; }
if compared snes9x2005; then
	lic "$DEPS/snes9x2005/copyright" "core-snes9x2005-copyright.txt" "Snes9x 2005 (Snes9x licence: personal non-commercial use; libretro port notices), bench/bin/frogbench-snes9x2005-*" ||
		missing_required "Snes9x licence" "$DEPS/snes9x2005/copyright"
fi
if [ -f "$T/system/cores/frog2000-quicknes" ]; then
	lic "$TC/share/licenses/uClibc-ng/COPYING.LIB" "core-quicknes-LGPL-2.1.txt" "QuickNES: LGPL-2.1 text for blargg's Nes_Emu sources" ||
		missing_required "QuickNES LGPL text" "$TC/share/licenses/uClibc-ng/COPYING.LIB"
fi
# Parts of the cores with notices of their own, which the cores' licence
# files do not have.  comments N FILE: the first N comments of a source file.
comments() {
	awk -v n="$1" '!on && /\/\*/ { on = 1 } on { print } on && /\*\// { on = 0; if (++k == n) exit }' "$2" |
		LC_ALL=C tr -d '\r' | iconv -c -t ASCII//TRANSLIT 2>/dev/null
}
P=$DEPS/picodrive Q=$DEPS/quicknes/nes_emu G=$DEPS/gambatte/libgambatte/libretro M=$DEPS/pce_fast/mednafen
if compared picodrive; then
	lic "$P/COPYING" "core-picodrive-COPYING.txt" "PicoDrive (non-commercial licence: may not be sold or used commercially), bench/bin/frogbench-picodrive-*" ||
		missing_required "PicoDrive licence" "$P/COPYING"
	lic "$P/platform/common/tremor/COPYING" "core-picodrive-tremor-COPYING.txt" "Tremor (Xiph.Org, BSD), inside bench/bin/frogbench-picodrive-*" ||
		missing_required "Tremor licence" "$P/platform/common/tremor/COPYING"
	lic "$P/pico/sound/emu2413/LICENSE" "core-picodrive-emu2413-LICENSE.txt" "emu2413 (Mitsutaka Okazaki, MIT), inside bench/bin/frogbench-picodrive-*" ||
		missing_required "emu2413 licence" "$P/pico/sound/emu2413/LICENSE"
fi
if [ -f "$T/system/cores/frog2000-pce_fast" ]; then
	lic "$M/tremor/COPYING" "core-pce_fast-tremor-COPYING.txt" "Tremor (Xiph.Org, BSD), inside frog2000-pce_fast" ||
		missing_required "Tremor licence" "$M/tremor/COPYING"
	lic "$TC/share/licenses/uClibc-ng/COPYING.LIB" "core-pce_fast-LGPL-2.1.txt" "Beetle PCE Fast: LGPL-2.1 text for blargg's Blip_Buffer" ||
		missing_required "Blip_Buffer LGPL text" "$TC/share/licenses/uClibc-ng/COPYING.LIB"
fi
{
	echo "Notices of parts inside the emulator cores, from their source files"
	for x in "picodrive 2 $P/pico/sound/resampler.c" "picodrive 1 $P/pico/carthw/svp/ssp16.c" \
		"picodrive 1 $P/pico/carthw/eeprom_spi.c" "picodrive 1 $P/pico/pico/xpcm.c" \
		"picodrive 1 $P/cpu/sh2/mame/sh2.c" "picodrive 1 $P/cpu/cz80/cz80.c" \
		"picodrive 1 $P/zlib/zlib.h" "picodrive 2 $P/pico/sound/ym2612.c" \
		"gambatte 1 $G/blipper.c" "gambatte 1 $G/cc_resampler.h" "quicknes 2 $Q/emu2413.cpp" "quicknes 2 $Q/nes_ntsc.cpp" \
		"pce_fast 1 $M/sound/Blip_Buffer.c" "pce_fast 1 $M/pce_fast/pcecd.c" "pce_fast 1 $M/cdrom/lec.c" \
		"pce_fast 1 $M/cdrom/l-ec.c" "pce_fast 1 $M/cdrom/CDUtility.c"; do
		set -- $x
		[ -f "$T/system/cores/frog2000-$1" ] || { [ "$1" = picodrive ] && compared "$1"; } || continue
		if [ -f "$3" ]; then
			printf '\n==== %s: %s\n\n' "$1" "${3#"$DEPS"/}"
			comments "$2" "$3"
		else
			missing_required "notice of a part of $1" "$3" >&2
		fi
	done
} > "$LIC/core-parts-NOTICES.txt"
printf '%-34s %s\n' "core-parts-NOTICES.txt" "parts inside the cores with a notice of their own" >> "$LIC.index"
# The GCC runtime (libgcc, libstdc++) in every program.
for f in COPYING3 COPYING.RUNTIME; do
	lic "$TC/share/licenses/gcc/$f" "gcc-$f.txt" "GCC runtime (libgcc, libstdc++), GPL-3.0-or-later with the GCC Runtime Library Exception" ||
		missing_required "GCC runtime licence" "$TC/share/licenses/gcc/$f"
done
# libretro-common (lrc.a, linked into every player): MIT, notice in its headers.
if [ -f "$DEPS/libretro-common/include/libretro.h" ]; then
	sed -n '/^ \* Copyright (C)/,/^ \*\//p' "$DEPS/libretro-common/include/libretro.h" |
		sed 's/^ \*\/\{0,1\} \{0,1\}//' > "$LIC/libretro-common-LICENSE.txt"
	if grep -q 'Permission is hereby granted' "$LIC/libretro-common-LICENSE.txt"; then
		printf '%-34s %s\n' "libretro-common-LICENSE.txt" "libretro-common and libretro.h (MIT), linked into every player" >> "$LIC.index"
	else
		rm -f "$LIC/libretro-common-LICENSE.txt"
		missing_optional "libretro-common licence" "no MIT notice in $DEPS/libretro-common/include/libretro.h"
	fi
else
	missing_optional "libretro-common licence" "$DEPS/libretro-common/include/libretro.h"
fi
for f in "$OUT"/player/licenses/* "$OUT"/os/licenses/* "$OUT"/bench/licenses/*; do
	[ -f "$f" ] && lic "$f" "$(basename "$f" | sed 's/\.txt$//').txt" "supplied by $(basename "$(dirname "$(dirname "$f")")")"
done
# Notices for what every image contains (kernel, libc, frog2k userspace).
lic "$KSRC/COPYING" "linux-COPYING.txt" "Linux kernel 7.1.4 (GPL-2.0 WITH Linux-syscall-note)" ||
	missing_optional "kernel licence" "$KSRC/COPYING"
lic "$KSRC/LICENSES/preferred/GPL-2.0" "linux-GPL-2.0.txt" "Linux kernel: GPL-2.0 text" || true
lic "$KSRC/LICENSES/exceptions/Linux-syscall-note" "linux-syscall-note.txt" "Linux kernel: syscall note" || true
lic "$TC/share/licenses/uClibc-ng/COPYING.LIB" "uClibc-ng-COPYING.LIB.txt" "uClibc-ng (LGPL-2.1), statically linked into every program; also the LGPL text for the frog2k GE library" ||
	missing_optional "uClibc-ng licence" "$TC/share/licenses/uClibc-ng/COPYING.LIB"
lic "$WORK/frog2k-linux-frontend/LICENSE" "frog2k-linux-frontend-LICENSE.txt" "frog2k-linux-frontend (MIT): the players are forked from its core host" ||
	missing_optional "frontend licence" "$WORK/frog2k-linux-frontend/LICENSE"
cat > "$LIC/frog2k-linux-NOTICE.txt" <<'EOF'
frog2k-linux, by its contributors

The boot image (bios/bisrv.asd, system/fallback/bisrv.asd) contains the
frog2k-linux boot loader and sf2000-screen, both marked
"SPDX-License-Identifier: MIT" in their sources, and the frog2k GE library
(hcge_linux.c, hcge_node.c; LGPL-2.1-or-later, text in
uClibc-ng-COPYING.LIB.txt), linked into the launcher and the players.
The Linux kernel in the boot image is GPL-2.0 (linux-COPYING.txt).
EOF
printf '%-34s %s\n' "frog2k-linux-NOTICE.txt" "frog2k-linux loader, sf2000-screen, GE library" >> "$LIC.index"
{
	echo "Frog2000 licences"
	echo "================="
	echo
	sort "$LIC.index"
	echo
	echo "The boot image's userspace is frog2000-init, sf2000-screen and"
	echo "frog2000-launcher only: no BusyBox or other GNU userland is included."
} > "$LIC/README.txt"
rm -f "$LIC.index"

# ---- validation --------------------------------------------------------------
FAIL=0
bad() { say "INVALID: $*"; FAIL=1; }
# 1. bios/ holds exactly the boot image (a placeholder is used for the probe
#    only when the boot image is missing in --partial mode).
nb=$(ls -A "$T/bios" | wc -l)
if [ -f "$T/bios/$BIOS_NAME" ]; then
	[ "$nb" -eq 1 ] || bad "bios/ holds $nb entries, expected only $BIOS_NAME"
else
	[ "$nb" -eq 0 ] || bad "bios/ holds files but not $BIOS_NAME"
fi
# 2. root entries.
for e in $(ls -A "$T"); do
	case $e in bios|system|bench|README-Frog2000.txt) ;; *) bad "unexpected root entry $e" ;; esac
done
# 3. no host metadata.
if find "$T" -name '._*' -o -name '.DS_Store' | grep -q .; then bad "host metadata files in the tree"; fi
# 4. every ELF on the card passes the audit.
find "$T" -type f | while read -r f; do
	if is_elf "$f"; then
		case $f in "$T"/system/cores/*|"$T"/bench/bin/*) ;; *) echo "$f" ;; esac
	fi
done > "$T.stray-elf"
[ -s "$T.stray-elf" ] && bad "ELF files outside system/cores and bench/bin: $(cat "$T.stray-elf")"
rm -f "$T.stray-elf"
[ "$AUDIT_FAIL" = 0 ] || bad "audit.sh failures (see $LOG)"
# 4b. every headless binary a job file on the card names is in bench/bin
#    (for a "tool:<name>" job: <name>)
#    (frogbench-run would print "SKIP missing bin=" for its jobs); a
#    missing baseline is already reported as a missing optional component.
if [ -d "$T/bench" ]; then
	for j in "$T"/bench/*.fbench; do
		[ -f "$j" ] || continue
		for b in $(sed 's/\r$//' "$j" | awk '!/^[[:space:]]*(#|$)/ { print $1 }' | sort -u); do
			case $b in player:*|live:*) continue ;; tool:*) b=${b#tool:} ;; esac
			case " $BENCH_BASELINES " in *" $b "*) [ -f "$T/bench/bin/$b" ] || continue ;; esac
			case $b in
			*/*|\"*) bad "bench/$(basename "$j") names a binary outside bench/bin: $b" ;;
			*) [ -f "$T/bench/bin/$b" ] || bad "bench/$(basename "$j") runs $b, which is not in bench/bin (BENCH_BIN_DIR $BENCH_BIN_DIR)" ;;
			esac
		done
	done
fi
# 4c. nothing that is the player's own, no empty folder (also checked in the zip below)
find "$T" -type d -empty -delete
BC=; [ "$DOBENCH" = 0 ] || BC=--dev
python3 "$HERE/bundlecheck.py" $BC "$T" >> "$LOG" 2>&1 || bad "bundlecheck: $(python3 "$HERE/bundlecheck.py" $BC "$T" 2>&1 | head -5)"

# 5. bios/ directory-entry probe on a FAT32 image written with mtools.
P=$T.probe; rm -rf "$P"; mkdir -p "$P/tree/bios"
if [ -f "$T/bios/$BIOS_NAME" ]; then
	cp "$T/bios/$BIOS_NAME" "$P/tree/bios/"
	probe_note="the boot image"
else
	echo "placeholder" > "$P/tree/bios/$BIOS_NAME"
	probe_note="a same-name placeholder (boot image missing)"
fi
"$HERE/mkimg.sh" -o "$P/bios.img" -s 64M "$P/tree" >> "$LOG" 2>&1 || bad "probe image failed"
PROBE=$(python3 "$HERE/fatprobe.py" "$P/bios.img" /bios) || bad "bios/ probe unsafe: $PROBE"
say "bios probe (mtools, $probe_note): $PROBE"
# The whole tree as the QEMU harness writes it.
"$HERE/mkimg.sh" -o "$P/full.img" -s 512M "$T" >> "$LOG" 2>&1 || bad "full-tree image failed"
if [ -d "$T/bios" ]; then
	PROBE_FULL=$(python3 "$HERE/fatprobe.py" "$P/full.img" /bios) || bad "bios/ probe unsafe on the full tree: $PROBE_FULL"
	say "bios probe (mtools, full tree): $PROBE_FULL"
fi
# Modelled for other writers (names only; see the report): a Linux vfat
# mount (shortname=mixed) adds one LFN slot for a name that is not a valid
# all-upper-case 8.3 name; Windows and macOS store lower-case 8.3 names with
# the NT case bits (no LFN); macOS also adds "._NAME" AppleDouble files
# (1 LFN + 1 short slot each) when the file carries extended attributes.
# The model's exit status counts the copy paths mksd can control (the name);
# a macOS AppleDouble file is the user's to avoid (README) and is reported
# only.
if python3 - "$BIOS_NAME" >> "$LOG" <<'PY'
import re, sys
name = sys.argv[1]
c83 = r"[A-Z0-9_~!#$%&'()@^`{}-]"
upper83 = re.fullmatch(r"%s{1,8}(\.%s{1,3})?" % (c83, c83), name) is not None
def verdict(n): return "%d slots %s" % (n, "safe" if n % 4 not in (0, 1) else "UNSAFE (4n/4n+1)")
# A name that is not 8.3 at all gets LFN slots from every writer.
if not re.fullmatch(r"%s{1,8}(\.%s{1,3})?" % (c83, c83), name.upper()):
    lfn = (len(name) + 12) // 13
    win = linux = 3 + lfn
else:
    # NT case bits cover a base and an extension that are each all lower
    # or all upper case; any other mix needs a long name.
    win = 3 if all(p in (p.lower(), p.upper()) for p in name.split(".")) else 4
    linux = 3 if upper83 else 4   # shortname=mixed: LFN unless all upper
print("bios probe model for %s:" % name)
print("  mtools / Windows / macOS:           " + verdict(win))
print("  Linux vfat (shortname=mixed):       " + verdict(linux))
print("  macOS adding a ._ AppleDouble file: " + verdict(win + 2) + " (README: do not copy with Finder metadata)")
sys.exit(0 if win % 4 not in (0, 1) and linux % 4 not in (0, 1) else 1)
PY
then
	:
elif [ "$ALLOW_UNSAFE_NAME" = 1 ]; then
	say "WARNING: bios/$BIOS_NAME is unsafe for some writers (--allow-unsafe-bios-name)"
else
	bad "bios/$BIOS_NAME gives a 4n/4n+1 bios/ directory for some writers (model below); use the default BISRV.ASD"
fi
grep -A3 '^bios probe model' "$LOG" | sed 's/^/mksd: /'
rm -rf "$P"

# ---- manifest, checksums -----------------------------------------------------
STATUS=complete
[ "$MISSING_REQ" -eq 0 ] || STATUS=PARTIAL
REV=$(git -C "$REPO" rev-parse --short HEAD 2>/dev/null || echo unknown)
git -C "$REPO" diff --quiet HEAD 2>/dev/null || REV="$REV and the changes made since"
# The manifest goes to the card: no paths of the machine that built it.  A
# source below a known directory is named from there on ("OUT/player/..",
# "frog2000/..", "linux-7.1.4/COPYING"); of any other only the file name stays.
short_paths() {
	A="$OUT|OUT/
$DEPS|deps/
$WORK|work/
$KSRC|kernel/
$TC|toolchain/
$REPO|" awk 'BEGIN { n = split(ENVIRON["A"], a, "\n") }
	{
		for (i = 1; i <= n; i++) {
			c = index(a[i], "|"); from = substr(a[i], 1, c - 1) "/"; to = substr(a[i], c + 1)
			while (from != "/" && (k = index($0, from)))
				$0 = substr($0, 1, k - 1) to substr($0, k + length(from))
		}
		while (match($0, /(^|[ \t])\/([^ \t\/]+\/)*/))
			$0 = substr($0, 1, RSTART - 1) (substr($0, RSTART, 1) == "/" ? "" : substr($0, RSTART, 1)) substr($0, RSTART + RLENGTH)
		print
	}'
}
{
	[ "$DEV" = 1 ] && echo "Frog2000 development SD card manifest" || echo "Frog2000 SD card manifest"
	echo "status: $STATUS"
	echo "built: $(date -u +%Y-%m-%dT%H:%M:%SZ) from repo $REV"
	echo "boot image name: bios/$BIOS_NAME"
	echo
	echo "components:"
	awk -F'\t' '{ printf "  %-17s %-36s %s\n", $1, $2, $3 }' "$COMP" | short_paths
	echo
	echo "files:"
	(cd "$T" && find . -type f | sort | while read -r f; do
		printf '  %10d  %s\n' "$(stat -c %s "$f")" "${f#./}"
	done)
} > "$T/system/MANIFEST.txt"
(cd "$T" && find . -type f ! -path ./system/SHA256SUMS.txt | sort | sed 's|^\./||' |
	while read -r f; do sha256sum "$f"; done) > "$T.sums"
mv "$T.sums" "$T/system/SHA256SUMS.txt"

if grep -nE '(^|[[:space:]"])/[A-Za-z0-9._-]+/' "$T/system/MANIFEST.txt"; then
	bad "system/MANIFEST.txt names a path of the build machine"
fi
if [ "$FAIL" -ne 0 ]; then
	say "validation FAILED; tree left in $T"
	exit 1
fi
if [ "$MISSING_REQ" -gt 0 ] && [ "$PARTIAL" -eq 0 ]; then
	say "$MISSING_REQ required component(s) missing; use --partial for a test card. Tree left in $T"
	exit 1
fi
rm -rf "$SD"
mv "$T" "$SD"
mv "$LOG" "${MKSD_LOG:-$OUT/mksd.log}"
rm -f "$COMP"
say "tree: $SD ($(find "$SD" -type f | wc -l) files, $(du -sk "$SD" | cut -f1) KiB) status=$STATUS"

# ---- zip ---------------------------------------------------------------------
if [ "$DOZIP" = 1 ]; then
	python3 - "$SD" "$ZIP" <<'PY'
import os, sys, time, zipfile
root, out = sys.argv[1], sys.argv[2]
epoch = int(os.environ.get("SOURCE_DATE_EPOCH", "1767225600"))  # 2026-01-01
dt = time.gmtime(epoch)[:6]
entries = []
for d, dirs, files in os.walk(root):
    dirs.sort()
    for f in sorted(files):
        p = os.path.join(d, f)
        entries.append((os.path.relpath(p, root).replace(os.sep, "/"), p))
entries.sort(key=lambda e: e[0])
tmp = out + ".tmp"
with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for name, path in entries:
        zi = zipfile.ZipInfo(name, dt)
        zi.create_system = 3
        mode = 0o755 if os.access(path, os.X_OK) else 0o644
        zi.external_attr = (0o100000 | mode) << 16
        zi.compress_type = zipfile.ZIP_DEFLATED
        with open(path, "rb") as f:
            z.writestr(zi, f.read(), compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
with zipfile.ZipFile(tmp) as z:
    bad = z.testzip()
    if bad:
        sys.exit("zip test failed at " + bad)
    names = set(z.namelist())
want = set(e[0] for e in entries)
if names != want:
    sys.exit("zip listing differs from the tree")
os.replace(tmp, out)
print("mksd: zip %s: %d entries, %d bytes" % (out, len(entries), os.path.getsize(out)))
PY
	base=${ZIP%.zip}
	cp "$SD/system/MANIFEST.txt" "$base.manifest.txt"
	{
		(cd "$(dirname "$ZIP")" && sha256sum "$(basename "$ZIP")")
		echo "# card contents:"
		cat "$SD/system/SHA256SUMS.txt"
	} > "$base.sha256"
	say "manifest: $base.manifest.txt  checksums: $base.sha256"
fi
[ "$STATUS" = complete ] || say "PARTIAL card: $MISSING_REQ required component(s) missing (see manifest)"
exit 0
