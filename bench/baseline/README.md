<!-- SPDX-License-Identifier: MIT -->
# Benchmark baselines (`bench/baseline`)

The Frog2000 benchmark (`bench`, `README-bench.txt`) runs every game
three ways. The first, the "baseline", is the old core as the pre-Frog2000
frogbench test build ran it on the device. These five static-PIE device
binaries go to `/bench/bin/` on the card unchanged:

| Baseline | Core build | Recipe |
|---|---|---|
| `frogbench-gambatte-pic-O2` | gambatte, frog2k patches, `-O2` | `buildcore.sh gambatte pic-O2` |
| `frogbench-quicknes-pic-O2` | QuickNES, frog2k patches, `-O2` | `buildcore.sh quicknes pic-O2` |
| `frogbench-picodrive-pic-O3` | PicoDrive, frog2k no-CHD patch and mufrog config header, `-O3` | `buildcore.sh picodrive pic-O3` |
| `frogbench-snes9x2005-pic-O2` | Snes9x 2005, frog2k patches, `-O2` | `buildcore.sh snes9x2005 pic-O2` with an earlier frogbench.c (below) |
| `frogbench-gpsp-multicore-shipped` | frog2k's shipped `gpsp-multicore.a`, unchanged | `buildcore.sh gambatte pic-Os` (for its `lrc.a`), then `linkshipped.sh gpsp-multicore` |

The ones for the Super NES and for Genesis, Master System and Game Gear are not the old state of the cores on
the card, which are our own (`cores/frog2000-snes`, `cores/frog2000-genesis`), but other emulators. They show where
the speed began. Their times can be compared with ours, their hashes cannot.

`bench/build.sh` and `tools/mksd.sh` copy them from
`BASELINE_DIR` / `BENCH_BASELINE_DIR` (default: `build/baseline/`). If one is missing,
`bench/build.sh` links `baseline/frogbench.c` on the core's
`<core>-base.a` instead (marked `.rebuilt`). That binary is equivalent but
not byte-identical, because it uses Frog2000's link line.

## Files

| File | What |
|---|---|
| `frogbench.c` | The pre-Frog2000 headless libretro host: fixed frames, scripted input, the "v2" video/audio hash, per-frame timing and `--profile`. `bench/frogbench.c` is the Frog2000 copy, with `--save`, `--frog2000` and `core_stats` added. The player test (`player/test/build-frogbench.sh`) and the `.rebuilt` fallback also compile this file. |
| `buildcore.sh CORE VARIANT` | Builds CORE with the flag set VARIANT (`pic-Os`, `pic-O2`, `pic-O3`, `nopic-*`) and links frogbench for qemu-user (`$B/out/`) and, for `pic-*`, the device (`$B/out/device/`). |
| `linkshipped.sh CORE` | Links frogbench against frog2k-linux-frontend's own SD-card archive `build/mufrog/raw/CORE.a`. |
| `frogbench-7db7760.patch` | Turns `frogbench.c` into an earlier revision. The Snes9x 2005 baseline was linked with that revision, which is the same program without the `stage()` progress markers. |

These are the repository-root `buildcore.sh`, `linkshipped.sh` and
`frogbench.c` of the harness before Frog2000, which was never public. Only their
paths changed, and `FROGBENCH_C` was added.

Environment: `BASELINE_ROOT` (`$B`, where `out/`, `trees/` and `wrap/` go;
default `build/baseline`; then `BASELINE_DIR` is `$B/out/device`), `FROG2000_WORK` (holds `frog2k-linux-frontend/`
and `deps/`; same default as `cores/common.sh`), `FROG2000_DEPS`,
`TC`, and `FROGBENCH_C` (the frogbench source).

## Reproducing the baselines byte for byte

All five device binaries came out byte for byte as the ones that were
benchmarked on the console:

```sh
B=/tmp/baseline-check            # any empty directory
BASELINE_ROOT=$B sh bench/baseline/buildcore.sh gambatte pic-Os   # lrc.a for linkshipped
BASELINE_ROOT=$B sh bench/baseline/buildcore.sh gambatte pic-O2
BASELINE_ROOT=$B sh bench/baseline/buildcore.sh quicknes pic-O2
BASELINE_ROOT=$B sh bench/baseline/buildcore.sh picodrive pic-O3
BASELINE_ROOT=$B sh bench/baseline/linkshipped.sh gpsp-multicore
# Snes9x 2005: the earlier frogbench.c.  The file must be named
# frogbench.c, because its name is in the binary's symbol table.
mkdir -p $B/fb7db
patch -o $B/fb7db/frogbench.c bench/baseline/frogbench.c bench/baseline/frogbench-7db7760.patch
BASELINE_ROOT=$B FROGBENCH_C=$B/fb7db/frogbench.c sh bench/baseline/buildcore.sh snes9x2005 pic-O2
for b in gambatte-pic-O2 quicknes-pic-O2 picodrive-pic-O3 snes9x2005-pic-O2 gpsp-multicore-shipped; do
	sha256sum $B/out/device/frogbench-$b
done
```

If you build `snes9x2005 pic-O2` with the current `frogbench.c` instead,
the core objects are identical and only `frogbench.o` differs.

Inputs: the pinned clones in `$FROG2000_WORK/deps` (libretro-common
`9e2af2c2`, snes9x2005 `b6035697`, gambatte `9b3b5e3c`, QuickNES `7848e1ac`,
picodrive `f0d4a011`; `clone` is a no-op when a checkout is already at its
pin), the frog2k-linux-frontend patches, and for gpSP the frontend's
`build/mufrog/raw/gpsp-multicore.a`.
