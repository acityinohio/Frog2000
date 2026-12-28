#!/bin/sh
# SPDX-License-Identifier: MIT
#
# tools/setup-pylib.sh: installs the optional Python module the test
# tools use into $FROG2000_PYLIB (default $OUT/test/pylib, scratch, not the
# repo and not the system Python):
#   zopfli   asdvariant.py falls back to it when GNU gzip -9 output of a
#            variant initramfs does not fit the kernel's slot (zopfli's
#            deflate is about 4% smaller; the kernel inflates it as usual)
# Idempotent.  Needs PyPI (package registries are reachable here).
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/.." && pwd)}
OUT=${FROG2000_OUT:-$FROG2000/build/out}
LIB=${FROG2000_PYLIB:-$OUT/test/pylib}
if PYTHONPATH=$LIB python3 -c 'import zopfli.gzip' 2>/dev/null; then
	echo "setup-pylib: zopfli already in $LIB"
	exit 0
fi
mkdir -p "$LIB"
python3 -m pip install --quiet --disable-pip-version-check --no-warn-script-location \
	--target "$LIB" 'zopfli==0.4.3'
PYTHONPATH=$LIB python3 -c 'import zopfli.gzip; print("setup-pylib: zopfli", zopfli.__version__, "in", "'"$LIB"'")'
