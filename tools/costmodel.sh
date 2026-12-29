# SPDX-License-Identifier: MIT
#
# tools/costmodel.sh: what a program costs on the console, in one place for
# every script that asks QEMU's cache plugin (contrib/plugins/libcache.so).
# Source it (POSIX sh) after FROG2000 is known:
#
#   . "$FROG2000/tools/costmodel.sh"
#   qemu-mipsel -plugin "$PLUG,$COST_CACHE,limit=0" ...
#   cycles = COST_I x instructions + COST_D x data misses + COST_M x instruction misses
#
# The caches are those of the console: 16 KiB for instructions and 16 KiB for
# data, 2-way, lines of 16 bytes, and it runs at 918 MHz.  The three costs were
# fitted to 18 benchmark rows of a console, 2.8 % rms error (docs/hardware.md,
# "What code costs"; cores/snes9x2005/README.md, "Device cost model").  They
# belong to these caches: do not use them with misses of others.
#
# The names are exported: awk reads ENVIRON["COST_I"], python os.environ.
COST_CACHE=dcachesize=16384,dassoc=2,dblksize=16,icachesize=16384,iassoc=2,iblksize=16,evict=lru
COST_I=2.00 COST_D=53.36 COST_M=158.51 COST_MHZ=918
COST_TEXT="cycles = $COST_I*insns + $COST_D*Dmiss + $COST_M*Imiss, caches of 16 KiB, 2-way, 16-byte lines"
export COST_CACHE COST_I COST_D COST_M COST_MHZ COST_TEXT
