#!/bin/sh
# SPDX-License-Identifier: MIT
#
# tools/mkimg.sh: FAT32 SD-card image for the SF2000 QEMU board model.
#
#   mkimg.sh -o IMG [-s SIZE] [--layout mbr|superfloppy] [-n LABEL] TREE [OVERLAY...]
#
# Merges TREE and then each OVERLAY directory in order (a later file
# replaces an earlier one with the same path; empty directories are kept)
# and writes the result into a fresh sparse FAT32 image with mtools.
#   --layout mbr          (default) MBR + one FAT32 LBA partition at 1 MiB, as
#                         on a real card: the guest sees /dev/mmcblk0p1.
#   --layout superfloppy  FAT32 on the whole device (frog2k's test images):
#                         the guest mounts /dev/mmcblk0.
#   -s SIZE               image size for truncate (default 256M; the model
#                         reports a fixed 58 GiB card, the FS must fit SIZE).
# The FAT is created with mkfs.fat --invariant, so the same inputs give the
# same image layout.  After writing, the image is checked with fsck.fat -n
# and the mtools offset is printed as "offset=<bytes>" (use IMG@@<bytes>
# with mtools, or test/qemu/frogqemu.py, which finds it itself).
# File names are written as UTF-8 long names (LC_ALL=C.UTF-8 for mtools).
set -eu
IMG=; SIZE=256M; LAYOUT=mbr; LABEL=FROG2000
while [ $# -gt 0 ]; do
	case $1 in
	-o) IMG=$2; shift 2 ;;
	-s) SIZE=$2; shift 2 ;;
	-n) LABEL=$2; shift 2 ;;
	--layout) LAYOUT=$2; shift 2 ;;
	--layout=*) LAYOUT=${1#--layout=}; shift ;;
	-h|--help) sed -n '3,20p' "$0"; exit 0 ;;
	-*) echo "mkimg: unknown option $1" >&2; exit 2 ;;
	*) break ;;
	esac
done
[ -n "$IMG" ] && [ $# -ge 1 ] || { echo "usage: mkimg.sh -o IMG [-s SIZE] [--layout mbr|superfloppy] TREE [OVERLAY...]" >&2; exit 2; }
for d in "$@"; do [ -d "$d" ] || { echo "mkimg: $d is not a directory" >&2; exit 1; }; done

STAGE=$(mktemp -d "${IMG}.stage.XXXXXX")
trap 'rm -rf "$STAGE"' EXIT INT TERM
for d in "$@"; do
	# -L: copy what symlinks point to (FAT has no links).
	cp -R -L --remove-destination "$d/." "$STAGE/"
done
# Never let host metadata reach the card.
find "$STAGE" \( -name '.DS_Store' -o -name '._*' -o -name '.gitkeep' \) -exec rm -f {} +

rm -f "$IMG"
truncate -s "$SIZE" "$IMG"
BYTES=$(stat -c %s "$IMG")
case $LAYOUT in
mbr)
	OFF=1048576
	python3 - "$IMG" "$BYTES" <<'PY'
import struct, sys
img, size = sys.argv[1], int(sys.argv[2])
start = 2048
count = size // 512 - start
mbr = bytearray(512)
struct.pack_into("<I", mbr, 440, 0x46524f47)          # disk signature "FROG"
entry = struct.pack("<B3sB3sII", 0x00, b"\xfe\xff\xff", 0x0C, b"\xfe\xff\xff", start, count)
mbr[446:462] = entry
mbr[510:512] = b"\x55\xaa"
with open(img, "r+b") as f:
    f.write(mbr)
PY
	BLOCKS=$(( (BYTES - OFF) / 1024 ))
	mkfs.vfat -F 32 -n "$LABEL" --invariant --offset=2048 -h 2048 "$IMG" "$BLOCKS" >/dev/null
	;;
superfloppy)
	OFF=0
	mkfs.vfat -F 32 -n "$LABEL" --invariant "$IMG" >/dev/null
	;;
*) echo "mkimg: --layout mbr|superfloppy" >&2; exit 2 ;;
esac

M="$IMG@@$OFF"
# mtools converts long names through the locale's charset: under the C/POSIX
# locale a UTF-8 name ("Pokémon Grün") would be stored byte by byte as
# Latin-1 mojibake.  Always write UTF-8, whatever the caller's locale.
export LC_ALL=C.UTF-8
export MTOOLS_SKIP_CHECK=1 MTOOLS_NO_VFAT=0
if [ -n "$(ls -A "$STAGE")" ]; then
	# One recursive copy: mtools creates the directories (empty ones too).
	( cd "$STAGE" && mcopy -s -Q -i "$M" -- * ::/ )
fi

# Check the filesystem (fsck.fat cannot take an offset: check a copy of the
# partition for the MBR layout).
if [ "$OFF" -eq 0 ]; then
	fsck.vfat -n "$IMG" > "$STAGE/fsck.txt" 2>&1 || { cat "$STAGE/fsck.txt" >&2; echo "mkimg: fsck failed" >&2; exit 1; }
else
	dd if="$IMG" of="$STAGE/part.img" bs=1M skip=1 conv=sparse status=none
	fsck.vfat -n "$STAGE/part.img" > "$STAGE/fsck.txt" 2>&1 || { cat "$STAGE/fsck.txt" >&2; echo "mkimg: fsck failed" >&2; exit 1; }
	rm -f "$STAGE/part.img"
fi
files=$(find "$STAGE" -type f ! -name fsck.txt | wc -l)
echo "mkimg: $IMG layout=$LAYOUT size=$BYTES offset=$OFF files=$files ($(tail -1 "$STAGE/fsck.txt"))"
echo "offset=$OFF"
