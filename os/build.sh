#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
#
# os/build.sh: builds a Frog2000 boot image (bisrv.asd), docs/design.md §3.
#
#   build.sh [--launcher=PATH | --placeholder] [--screen=PATH | --frog2k-screen] [--fallback]
#            [--dev] [--init=PATH] [--debug-initramfs] [--name=NAME | --out=FILE]
#            [--without-patch=NNNN] [--extra-patch=FILE] [--clean] [--kernel-only]
#
# Steps, each skipped when its inputs did not change:
#   1. kernel source: a copy of the shared tree (never written itself) with
#      the os/patches/*.patch whose "Frog2000-Images:" header names
#      the image: main -> $OUT/kernel-src (MMC poll patch, signal delivery,
#      TLB faults), fallback -> $OUT/kernel-src-fallback (signal delivery,
#      TLB faults; no MMC patch, so frog2k's driver behaviour).
#   2. kernel config: frog2k's build/linux-sf2000-full/.config, merged with
#      os/kernel.fragment (main) or kernel-fallback.fragment, plus
#      CONFIG_INITRAMFS_SOURCE; olddefconfig; every fragment line verified.
#   3. frog2000-init (init/build-init.sh), Frog2000's sf2000-screen
#      (os/screen/build.sh: frog2k's source plus the boot splash
#      patch, stripped) and the placeholder launcher
#      (test/placeholder/build.sh), all audited.
#   4. initramfs: os/initramfs.list rendered, gen_init_cpio -t 0,
#      gzip -9 -n, then INITRAMFS_PAD zero bytes (default 32768).  The
#      kernel takes the .cpio.gz as is; its unpacker skips the zeros, and
#      tools/asdvariant.py uses them as room for test variants
#      whose initramfs compresses larger than the original.
#   5. vmlinux (make O=$OUT/kernel-main or $OUT/kernel-fallback, -j$JOBS,
#      ccache).  Skipped when config, source and initramfs are unchanged.
#   6. ASD : strip --strip-all vmlinux, blobs .S
#      with .incbin (vmlinux, DTB), frog2k's built loader objects
#      (build/linux-loader-full-entry.o, linux-loader-full.o; compiled from
#      boot/ with frog2k's LOADER_CFLAGS only if they are missing) and
#      boot/linux-loader.ld, objcopy -O binary, asdpack, asdpack --check.
#
# Outputs:
#   main      $OUT/os/bisrv.asd           (production)
#   fallback  $OUT/os/fallback/bisrv.asd  (production)
#   --dev     $OUT/os/dev/bisrv.asd and $OUT/os/dev/fallback/bisrv.asd: the same
#             with /etc/frog2000-dev, the file that gives the launcher its
#             Benchmark entry (development card, tools/mksd.sh --dev)
#   test      $OUT/os/test/NAME/bisrv.asd or FILE (--name/--out)
# with manifest.txt next to each ASD.  The last line printed is
# "ASD=<path>".  A stand-in screen, a custom init or --debug-initramfs
# never writes a production path: they need --name or --out.
#
# --without-patch=NNNN (test images only, needs --name/--out) leaves out the
# patch whose file name starts with NNNN and builds in its own directories
# ($OUT/kernel-src-VARIANT-without-NNNN, $OUT/kernel-VARIANT-without-NNNN),
# so the production kernels are never touched.  The image gates use it for
# the kernel mutant (main image without 0003: the NULL-access freeze).
# --extra-patch=FILE (likewise) applies FILE, a fault made on purpose, after
# the others; the directories' names then end in -with-<FILE's name>.
#
# Launcher default: $OUT/launcher/frog2000-launcher if it exists, else the
# placeholder (test/placeholder); --placeholder forces the
# placeholder (the image gates need its diagnostics), --launcher=PATH takes
# any audited static PIE.  Screen default: $OUT/os/bin/sf2000-screen from
# os/screen/build.sh (Frog2000 boot splash); --frog2k-screen takes
# frog2k's unpatched build/rootfs-full/usr/sbin/sf2000-screen instead (test
# images only, e.g. the splash mutant), --screen=PATH any stand-in.
# Environment overrides: OUT, FROG2K, KSHARED, TC, X, JOBS, INITRAMFS_PAD.
set -euo pipefail

# The whole script is one function, parsed before it runs: bash reads a
# script file incrementally, so editing build.sh while a long kernel build
# runs would otherwise make the running copy resume at a shifted offset.
main() {
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
FROG2000=$(cd "$HERE/.." && pwd)
REPO=$FROG2000
OUT=${OUT:-$FROG2000/build/out}
FROG2K=${FROG2K:-$FROG2000/build/in/frog2k-linux}
KSHARED=${KSHARED:-$FROG2000/build/in/linux-7.1.4}
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=${X:-$TC/bin/mipsel-unknown-linux-uclibc-}
JOBS=${JOBS:-2}
INITRAMFS_PAD=${INITRAMFS_PAD:-32768}
export OUT TC X

die() { echo "build.sh: $*" >&2; exit 1; }
log() { echo "build.sh: $*" >&2; }

launcher= screen= init= fallback=0 name= outfile= debug_initramfs=0 clean=0 dev=0
kernel_only=0 without= extra_patch= placeholder=0 frog2k_screen=0
for a in "$@"; do
	case $a in
	--launcher=*) launcher=${a#*=} ;;
	--placeholder) placeholder=1 ;;
	--screen=*) screen=${a#*=} ;;
	--frog2k-screen) frog2k_screen=1 ;;
	--init=*) init=${a#*=} ;;
	--fallback) fallback=1 ;;
	--name=*) name=${a#*=} ;;
	--out=*) outfile=${a#*=} ;;
	--debug-initramfs) debug_initramfs=1 ;;
	--dev) dev=1 ;;
	--clean) clean=1 ;;
	--kernel-only) kernel_only=1 ;;
	--without-patch=*) without=${a#*=} ;;
	--extra-patch=*) extra_patch=${a#*=} ;;
	-h|--help) sed -n '3,/^set -euo/p' "$0" | sed '$d'; exit 0 ;;
	*) die "unknown option $a" ;;
	esac
done
[[ -z $name || $name =~ ^[A-Za-z0-9._-]+$ ]] || die "bad --name"
[[ -z $without || $without =~ ^[0-9]{4}$ ]] || die "bad --without-patch (want NNNN)"
[[ -z $extra_patch || -f $extra_patch ]] || die "--extra-patch: no file $extra_patch"
[[ $INITRAMFS_PAD =~ ^[0-9]+$ ]] || die "bad INITRAMFS_PAD (want a byte count)"
[[ -z $launcher ]] || ((placeholder == 0)) || die "--launcher and --placeholder exclude each other"
[[ -z $screen ]] || ((frog2k_screen == 0)) || die "--screen and --frog2k-screen exclude each other"

if ((fallback)); then
	variant=fallback
	KOUT=$OUT/kernel-fallback
	KSRC=$OUT/kernel-src-fallback
	FRAGMENT=$HERE/kernel-fallback.fragment
else
	variant=main
	KOUT=$OUT/kernel-main
	KSRC=$OUT/kernel-src
	FRAGMENT=$HERE/kernel.fragment
fi
# the test kernels' directories
odd=${without:+-without-$without}
[[ -z $extra_patch ]] || { odd+=-with-${extra_patch##*/}; odd=${odd%.patch}; }
if [[ -n $odd ]]; then
	KOUT=$OUT/kernel-$variant$odd
	KSRC=$OUT/kernel-src-$variant$odd
fi
# Initramfs staging, one per kernel directory (serialised by its lock).
IR=$OUT/initramfs-$variant$odd
# Patches for this image, in file name order: each patch names the images
# it belongs to in a "Frog2000-Images: main fallback" header line.
patches=() excluded=
shopt -s nullglob
for p in "$HERE"/patches/*.patch; do
	imgs=$(sed -n 's/^Frog2000-Images:[[:space:]]*//p;/^---$/q' "$p")
	[[ -n $imgs ]] || die "$p has no Frog2000-Images: header"
	for i in $imgs; do
		[[ $i == main || $i == fallback ]] || die "$p: unknown image '$i'"
		[[ $i == "$variant" ]] || continue
		if [[ -n $without && ${p##*/} == "$without"-* ]]; then
			excluded=${p##*/}
			continue
		fi
		patches+=("$p")
	done
done
shopt -u nullglob
[[ -z $without || -n $excluded ]] || die "--without-patch=$without: no such patch for the $variant image"
[[ -z $extra_patch ]] || patches+=("$extra_patch")
BASECONFIG=$FROG2K/build/linux-sf2000-full/.config
DTB=$FROG2K/build/sf2000.dtb
LOADER_SRC=$FROG2K/boot
TOOLS=$OUT/os/tools
export CCACHE_DIR=${CCACHE_DIR:-$OUT/kernel-ccache}
export CCACHE_BASEDIR=$OUT
export KBUILD_BUILD_TIMESTAMP="Thu Jan  1 00:00:00 UTC 1970"
export KBUILD_BUILD_USER=frog2000 KBUILD_BUILD_HOST=frog2000 KBUILD_BUILD_VERSION=1

LOADER_ENTRY_OBJ=$FROG2K/build/linux-loader-full-entry.o
LOADER_OBJ=$FROG2K/build/linux-loader-full.o
for f in "$BASECONFIG" "$DTB" "$LOADER_SRC/linux-loader.c" \
	"$LOADER_SRC/linux-loader-entry.S" "$LOADER_SRC/linux-loader.ld" \
	"$FROG2K/tools/asdpack.c" "$KSHARED/Makefile" "${X}gcc"; do
	[[ -e $f ]] || die "missing input $f"
done

hash_files() { cat "$@" | sha256sum | cut -c1-16; }
hash_str() { printf '%s' "$*" | sha256sum | cut -c1-16; }

# Kernel work dirs are shared by every image of a variant: serialize.
mkdir -p "$OUT/os" "$KOUT"
exec 9>"$KOUT.lock"
flock 9

if ((clean)); then
	log "clean: $KOUT"
	rm -rf "$KOUT" "$OUT/initramfs-$variant"
	mkdir -p "$KOUT"
	rm -rf "$KSRC"
fi

# ---- 1. kernel source -------------------------------------------------------
# The shared tree's identity: every file's path, size and mtime (about 0.5 s).
shared_id=$(cd "$KSHARED" && find . -path ./.git -prune -o -type f -printf '%P %s %T@\n' |
	LC_ALL=C sort | sha256sum | cut -c1-16)
[[ ! -e $KSHARED/.config ]] || die "$KSHARED has a .config; O= builds need a clean tree"
src_id=$(hash_str "$shared_id" "${patches[*]##*/}" "$( ((${#patches[@]})) && hash_files "${patches[@]}")")
if [[ ! -f $KSRC/.frog2000-src || $(cat "$KSRC/.frog2000-src") != "$src_id" ]]; then
	log "copying $KSHARED to $KSRC and applying ${#patches[@]} patch(es): ${patches[*]##*/}"
	rm -rf "$KSRC.tmp"
	cp -a "$KSHARED" "$KSRC.tmp"
	for p in "${patches[@]}"; do
		patch -d "$KSRC.tmp" -p1 --forward --batch --no-backup-if-mismatch -s <"$p" ||
			die "patch $p does not apply"
	done
	echo "$src_id" >"$KSRC.tmp/.frog2000-src"
	rm -rf "$KSRC"
	mv "$KSRC.tmp" "$KSRC"
	# A new source tree invalidates every object built from the old one
	# (kbuild's .cmd dependencies name absolute source paths); ccache keeps
	# the rebuild short.
	log "new $variant source: cleaning $KOUT"
	rm -rf "$KOUT"
	mkdir -p "$KOUT"
fi

# ---- 2. kernel config -------------------------------------------------------
INITRAMFS_GZ=$KOUT/frog2000-initramfs.cpio.gz
cfg_id=$(hash_str "$src_id" "$(hash_files "$BASECONFIG" "$FRAGMENT")" "$INITRAMFS_GZ" v1)
kmake() {
	env -u MAKEFLAGS -u MFLAGS make -C "$KSRC" O="$KOUT" ARCH=mips \
		CROSS_COMPILE="$X" CC="ccache ${X}gcc" "$@"
}
if [[ ! -f $KOUT/.frog2000-config || $(cat "$KOUT/.frog2000-config") != "$cfg_id" ]]; then
	log "configuring $variant kernel in $KOUT"
	rm -f "$KOUT/.frog2000-config" "$KOUT/.frog2000-build"
	extra=$KOUT/frog2000-initramfs.fragment
	printf 'CONFIG_BLK_DEV_INITRD=y\nCONFIG_INITRAMFS_SOURCE="%s"\n' "$INITRAMFS_GZ" >"$extra"
	# merge_config.sh writes $KOUT/.config from the three inputs.
	(cd "$KOUT" && KCONFIG_CONFIG=.config "$KSRC/scripts/kconfig/merge_config.sh" \
		-m -O "$KOUT" "$BASECONFIG" "$FRAGMENT" "$extra" >"$KOUT/merge_config.log" 2>&1) ||
		{ cat "$KOUT/merge_config.log" >&2; die "merge_config failed"; }
	kmake olddefconfig >"$KOUT/olddefconfig.log" 2>&1 ||
		{ cat "$KOUT/olddefconfig.log" >&2; die "olddefconfig failed"; }
	# Every fragment line must survive olddefconfig.
	bad=0
	while IFS= read -r line; do
		case $line in
		CONFIG_*=*) grep -qxF -- "$line" "$KOUT/.config" || { log "config mismatch: want '$line', have '$(grep -E "^(# )?${line%%=*}[= ]" "$KOUT/.config" || echo unset)'"; bad=1; } ;;
		"# CONFIG_"*" is not set") sym=${line#\# }; sym=${sym%% *}
			! grep -qE "^${sym}=" "$KOUT/.config" || { log "config mismatch: want '$line'"; bad=1; } ;;
		esac
	done < <(cat "$FRAGMENT" "$extra")
	((bad == 0)) || die "kernel config does not match $FRAGMENT"
	echo "$cfg_id" >"$KOUT/.frog2000-config"
fi

# ---- 3. userspace inputs ----------------------------------------------------
if [[ -z $init ]]; then
	"$FROG2000/init/build-init.sh" "$OUT/os/bin/frog2000-init" >&2
	init=$OUT/os/bin/frog2000-init
	init_desc=frog2000-init
else
	init_desc="custom $init"
fi
if ((frog2k_screen)); then
	screen=$FROG2K/build/rootfs-full/usr/sbin/sf2000-screen
	screen_desc="frog2k sf2000-screen (unpatched)"
elif [[ -z $screen ]]; then
	"$HERE/screen/build.sh" "$OUT/os/bin/sf2000-screen" >&2
	screen=$OUT/os/bin/sf2000-screen
	screen_desc="frog2000 sf2000-screen"
else
	screen_desc="custom $screen"
fi
if [[ -z $launcher ]]; then
	if ((placeholder == 0)) && [[ -x $OUT/launcher/frog2000-launcher ]]; then
		launcher=$OUT/launcher/frog2000-launcher
		launcher_desc="frog2000-launcher"
	else
		"$FROG2000/test/placeholder/build.sh" "$OUT/os/bin/frog2000-placeholder" >&2
		launcher=$OUT/os/bin/frog2000-placeholder
		launcher_desc="placeholder"
	fi
else
	launcher_desc="custom $launcher"
fi
# Snapshot the three programs before auditing them: the launcher belongs
# to another stream and may be rebuilt while this script runs, so the
# audited bytes must be the bytes that go into the image.
mkdir -p "$IR/stage"
cp -f "$init" "$IR/stage/init"
cp -f "$screen" "$IR/stage/sf2000-screen"
cp -f "$launcher" "$IR/stage/frog2000-launcher"
init_src=$init screen_src=$screen launcher_src=$launcher
init=$IR/stage/init screen=$IR/stage/sf2000-screen launcher=$IR/stage/frog2000-launcher
for f in "$init" "$screen" "$launcher"; do
	"$FROG2000/tools/audit.sh" "$f" >/dev/null || { "$FROG2000/tools/audit.sh" "$f" >&2; die "audit failed: $f"; }
done

# Output path.
production=1
if [[ $init_desc != frog2000-init || $screen_desc != "frog2000 sf2000-screen" ]] ||
	((debug_initramfs)) || [[ -n $odd ]]; then
	production=0
fi
if [[ -n $outfile ]]; then
	ASD=$outfile
elif [[ -n $name ]]; then
	ASD=$OUT/os/test/$name/bisrv.asd
elif ((production)); then
	ASD=$OUT/os
	((dev == 0)) || ASD+=/dev
	((fallback == 0)) || ASD+=/fallback
	ASD+=/bisrv.asd
else
	die "a custom --init/--screen, --frog2k-screen, --debug-initramfs, --without-patch or --extra-patch needs --name=NAME or --out=FILE"
fi
mkdir -p "$(dirname "$ASD")"

# ---- host tools -------------------------------------------------------------
mkdir -p "$TOOLS"
if [[ ! -x $TOOLS/gen_init_cpio || $KSHARED/usr/gen_init_cpio.c -nt $TOOLS/gen_init_cpio ]]; then
	cc -O2 -o "$TOOLS/gen_init_cpio" "$KSHARED/usr/gen_init_cpio.c"
fi
if [[ ! -x $TOOLS/asdpack || $FROG2K/tools/asdpack.c -nt $TOOLS/asdpack ]]; then
	cc -O2 -Wall -Wextra -o "$TOOLS/asdpack" "$FROG2K/tools/asdpack.c"
fi

# ---- 4. initramfs -----------------------------------------------------------
list=$IR/initramfs.list
sed -e "s|@INIT@|$init|" -e "s|@SCREEN@|$screen|" -e "s|@LAUNCHER@|$launcher|" \
	"$HERE/initramfs.list" >"$list.tmp"
((debug_initramfs == 0 && dev == 0)) || printf 'dir /etc 0755 0 0\n' >>"$list.tmp"
if ((dev)); then
	printf 'frog2000 development image: the launcher shows Benchmark\n' >"$IR/frog2000-dev"
	printf 'file /etc/frog2000-dev %s 0644 0 0\n' "$IR/frog2000-dev" >>"$list.tmp"
fi
if ((debug_initramfs)); then
	printf 'frog2000 test image: markers on from boot\n' >"$IR/frog2000-debug"
	printf 'file /etc/frog2000-debug %s 0644 0 0\n' "$IR/frog2000-debug" >>"$list.tmp"
fi
mv "$list.tmp" "$list"
"$TOOLS/gen_init_cpio" -t 0 "$list" >"$IR/initramfs.cpio"
gzip -9 -n -c "$IR/initramfs.cpio" >"$IR/initramfs.cpio.gz"
gz_size=$(stat -c %s "$IR/initramfs.cpio.gz")
head -c "$INITRAMFS_PAD" /dev/zero >>"$IR/initramfs.cpio.gz"
if ! cmp -s "$IR/initramfs.cpio.gz" "$INITRAMFS_GZ"; then
	cp "$IR/initramfs.cpio.gz" "$INITRAMFS_GZ"
fi

# ---- 5. vmlinux -------------------------------------------------------------
build_id=$(hash_str "$cfg_id" "$(hash_files "$INITRAMFS_GZ")")
if [[ -f $KOUT/vmlinux && -f $KOUT/.frog2000-build && $(cat "$KOUT/.frog2000-build") == "$build_id" ]]; then
	log "$variant kernel up to date"
else
	log "building $variant vmlinux (make -j$JOBS, log $KOUT/build.log)"
	rm -f "$KOUT/.frog2000-build"
	t0=$(date +%s)
	kmake -j"$JOBS" vmlinux >"$KOUT/build.log" 2>&1 ||
		{ tail -40 "$KOUT/build.log" >&2; die "kernel build failed"; }
	echo "$build_id" >"$KOUT/.frog2000-build"
	log "vmlinux built in $(( $(date +%s) - t0 )) s"
fi
((kernel_only)) && { echo "VMLINUX=$KOUT/vmlinux"; exit 0; }

# ---- 6. ASD -----------------------------------------------------------------
W=$(mktemp -d "$OUT/os/.asd.XXXXXX")
trap 'rm -rf "$W"' EXIT
LOADER_CFLAGS="-Os -ffreestanding -fno-builtin -nostdlib -march=mips32 -mabi=32 -msoft-float -mno-abicalls -fno-pic -mno-gpopt -G 0 -Wall -Wextra"
"${X}strip" --strip-all -o "$W/vmlinux" "$KOUT/vmlinux"
{
	printf '.section .payload, "a"\n.balign 16\n'
	printf '.globl linux_vmlinux_start\nlinux_vmlinux_start:\n.incbin "%s"\n.balign 16\n' "$W/vmlinux"
	printf '.globl linux_vmlinux_end\nlinux_vmlinux_end:\n'
	printf '.globl linux_dtb_start\nlinux_dtb_start:\n.incbin "%s"\n.balign 16\n' "$DTB"
	printf '.globl linux_dtb_end\nlinux_dtb_end:\n'
} >"$W/blobs.S"
# frog2k's loader objects as its Makefile built them (Makefile:2261-2268);
# compiled here with the same LOADER_CFLAGS (Makefile:606) only when the
# frog2k build directory lacks them.  The loader is independent of the
# kernel: it finds the embedded ELF and DTB through the blob symbols.
if [[ -f $LOADER_ENTRY_OBJ && -f $LOADER_OBJ ]]; then
	cp "$LOADER_ENTRY_OBJ" "$W/entry.o"
	cp "$LOADER_OBJ" "$W/loader.o"
	loader_desc="frog2k build objects"
else
	# shellcheck disable=SC2086
	"${X}gcc" $LOADER_CFLAGS -c -o "$W/entry.o" "$LOADER_SRC/linux-loader-entry.S"
	# shellcheck disable=SC2086
	"${X}gcc" $LOADER_CFLAGS -c -o "$W/loader.o" "$LOADER_SRC/linux-loader.c"
	loader_desc="compiled from $LOADER_SRC"
fi
# shellcheck disable=SC2086
"${X}gcc" $LOADER_CFLAGS -c -o "$W/blobs.o" "$W/blobs.S"
"${X}ld" -EL -T "$LOADER_SRC/linux-loader.ld" -o "$W/loader.elf" \
	"$W/entry.o" "$W/loader.o" "$W/blobs.o"
"${X}objcopy" -O binary "$W/loader.elf" "$W/loader.bin"
"$TOOLS/asdpack" "$W/loader.bin" "$W/bisrv.asd" >"$W/asdpack.log"
"$TOOLS/asdpack" --check "$W/bisrv.asd" >"$W/check.log" ||
	{ cat "$W/asdpack.log" "$W/check.log" >&2; die "asdpack --check failed"; }
size=$(stat -c %s "$W/bisrv.asd")
((size < 0xF00001)) || die "ASD is $size bytes, limit 0xF00000"
mv -f "$W/bisrv.asd" "$ASD"
"$TOOLS/asdpack" --check "$ASD" >"$W/check.log" || die "asdpack --check $ASD failed"
# The kernel's symbols, for debugging and for the kfault gate (strlen).
cp "$KOUT/System.map" "$(dirname "$ASD")/System.map"

kcfg() { grep -E "^(# )?CONFIG_$1[= ]" "$KOUT/.config" | head -1; }
{
	echo "frog2000 image: $ASD"
	echo "variant: $variant$( ((dev)) && echo ' dev') ($( ((production)) && echo production || echo test))"
	echo "size: $size"
	echo "sha256: $(sha256sum "$ASD" | cut -c1-64)"
	echo "asdpack --check: $(tr '\n' ' ' <"$W/check.log")"
	echo "kernel: $KOUT/vmlinux src=$KSRC config=$cfg_id"
	echo "patches: ${#patches[@]} ${patches[*]##*/}${excluded:+ (left out: $excluded)}"
	echo "kernel config: $(kcfg HZ) $(kcfg HIGH_RES_TIMERS) $(kcfg EXFAT_FS)"
	echo "cmdline: $(kcfg CMDLINE)"
	echo "loader: $loader_desc ($(sha256sum "$W/entry.o" "$W/loader.o" | cut -c1-16 | tr '\n' ' '))"
	echo "vmlinux stripped: $(stat -c %s "$W/vmlinux") (unstripped $(stat -c %s "$KOUT/vmlinux"))"
	echo "initramfs: $gz_size bytes gz + $INITRAMFS_PAD zero padding (slot $(stat -c %s "$INITRAMFS_GZ")), cpio $(stat -c %s "$IR/initramfs.cpio"), debug=$debug_initramfs"
	echo "initramfs files: $(grep -E '^(file|nod|dir|slink) ' "$list" | awk '{print $2}' | tr '\n' ' ')"
	echo "init: $init_desc $(sha256sum "$init" | cut -c1-16) $(stat -c %s "$init") ($init_src)"
	echo "screen: $screen_desc $(sha256sum "$screen" | cut -c1-16) $(stat -c %s "$screen") ($screen_src)"
	echo "launcher: $launcher_desc $(sha256sum "$launcher" | cut -c1-16) $(stat -c %s "$launcher") ($launcher_src)"
} >"$(dirname "$ASD")/manifest.txt"
log "$(head -c 400 "$(dirname "$ASD")/manifest.txt" | sed -n 2,3p | tr '\n' ' ')"
echo "ASD=$ASD"
}

main "$@"; exit
