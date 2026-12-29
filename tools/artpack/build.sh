#!/bin/sh
# SPDX-License-Identifier: MIT
#
# tools/artpack/build.sh: build the Frog2000 title databases and the
# optional box-art pack (README.md in this directory has the formats).
#
#   build.sh [--no-art] [--systems gb,gbc,...] [--jobs N]
#   build.sh --write-choices   after a new art pack: write pictures.tsv, the
#       choices a build without the pack needs to give the same names
#
# Outputs (nothing is committed to the repo):
#   $OUT/artpack/titles/<sys>.db       ROM CRC32 / file name -> No-Intro name;
#                                      mksd.sh copies them to /system/titles/
#                                      on the main card
#   $OUT/artpack/art/<sys>.pak         box art pre-scaled to 144x192
#   $OUT/artpack/licenses/             CC-BY-SA 4.0 text + attribution
#   $OUT/artpack/stats.txt             counts and sizes per system
#   $OUT/Frog2000-artpack.zip            the optional art pack (mkzip.sh;
#                                      ARTPACK_ZIP=FILE writes it there):
#                                      README-artpack.txt, system/art/*.pak
#                                      + system/licenses/, unzipped over the
#                                      card root (with its .manifest.txt and
#                                      .sha256)
# Downloads and encoded images are cached in $OUT/artpack/src and
# $OUT/artpack/cache, so a rebuild downloads nothing.  Needs python3 with
# Pillow, git, network access to raw.githubusercontent.com and the GitHub
# git endpoint (blob-less clones for the thumbnail listings).
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}

HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
A=$OUT/artpack
NOART=0
for a in "$@"; do [ "$a" = --no-art ] && NOART=1; done

mkdir -p "$A"
# the archive of tools/source-bundle.sh has the DAT files
T=${FROG2000_WORK:-$FROG2000/build/in}/titles
[ ! -d "$T" ] || { mkdir -p "$A/src/dat"; cp -R "$T/." "$A/src/dat/"; }
# -I: the script reads downloaded data; run it isolated from the cwd
(cd / && python3 -I "$HERE/artpack.py" --out "$A" --jobs "${JOBS:-16}" "$@")

[ "$NOART" = 1 ] && exit 0
# ---- the art-pack zip (checked first) -----------------------------------------
OUT=$OUT sh "$HERE/mkzip.sh" --zip "${ARTPACK_ZIP:-$OUT/Frog2000-artpack.zip}"
cat "$A/stats.txt"
