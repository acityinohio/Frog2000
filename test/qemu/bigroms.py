#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Synthetic large test ROMs for the memory scenario (s14_bigrom.py).

Every ROM is a homebrew test ROM from FROG2000_TEST_ROMS grown to the size of
the largest realistic cartridge of its system, with valid header bytes, so
the cores take the same paths a big commercial ROM takes (no commercial ROM
is used or needed):

  gbc/big4m.gbc      ucity.gbc, header ROM size 0x07 (4 MiB), filler
  gbc/big8m.gbc      ucity.gbc, header ROM size 0x08 (8 MiB, MBC5 maximum)
  gba/big32m.gba     tigermoth, filler to 32 MiB (GBA maximum)
  nes/big1m.nes      super_tilt_bro, made a UxROM cartridge of 64 banks
  snes/big4m.sfc     gothicvania x8 (4 MiB LoROM image)
  snes/big6m.sfc     gothicvania x12 (6 MiB)
  snes/big4mh.smc    big4m.sfc behind a 512-byte copier header
  genesis/big4m.bin  miniplanets x8 (4 MiB)
  genesis/big5m.bin  miniplanets x10 (5 MiB)
  genesis/big4ms.smd big4m.bin in SMD format (512-byte header, 16 KiB
                     interleaved blocks)

Filler is deterministic pseudo-random bytes (incompressible), so the zipped
ROM is as large as the ROM itself: the worst case for any "compressed copy
plus output" scheme.  Duplicated images compress like the original (the
copies are further apart than deflate's 32 KiB window).  Every ROM also has
a zipped twin <name>.zip made with Info-ZIP's zip (default deflate level).

  bigroms.py DIR        write the set to DIR (skips files already there)
"""
import os
import random
import shutil
import subprocess
import sys

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
TEST_ROMS = os.environ.get("FROG2000_TEST_ROMS",
                           FROG2000 + "/build/roms")
MiB = 1 << 20


def _src(rel):
    p = os.path.join(TEST_ROMS, rel)
    with open(p, "rb") as f:
        return f.read()


def _filler(n, seed):
    return random.Random(seed).randbytes(n)


def gbc(size, code):
    rom = bytearray(_src("gbc/ucity.gbc"))
    rom += _filler(size - len(rom), 0x6bc0 + code)
    rom[0x148] = code
    x = 0
    for i in range(0x134, 0x14d):
        x = (x - rom[i] - 1) & 0xff
    rom[0x14d] = x
    return bytes(rom)


def gba():
    rom = _src("gba/tigermoth-20210617-jamedition.gba")
    return rom + _filler(32 * MiB - len(rom), 0x6ba)


def nes():
    # 32 KiB of program without a mapper.  32 copies on a UxROM board (mapper 2) run the same: the switchable half
    # begins as bank 0, the fixed half is the last bank, and the game never writes to a bank register.
    rom = _src("nes/super_tilt_bro.nes")
    hdr, prg, chars = bytearray(rom[:16]), rom[16:16 + 2 * 16384], rom[16 + 2 * 16384:]
    assert hdr[:4] == b"NES\x1a" and hdr[4:8] == b"\x02\x01\x00\x00" and len(chars) == 8192, "unexpected NES source"
    hdr[4], hdr[6] = 64, 0x20
    return bytes(hdr) + prg * 32 + chars


def snes(copies, copier=False):
    rom = _src("snes/gothicvania.sfc") * copies
    return (bytes(512) + rom) if copier else rom


def genesis(copies):
    return _src("genesis/miniplanets_remix_rev04.bin") * copies


def smd(binrom):
    assert len(binrom) % 16384 == 0
    hdr = bytearray(512)
    hdr[0] = (len(binrom) // 16384) & 0xff
    hdr[1] = 3
    hdr[8], hdr[9], hdr[10] = 0xAA, 0xBB, 0x06
    out = bytearray(hdr)
    for b in range(0, len(binrom), 16384):
        blk = binrom[b:b + 16384]
        out += blk[1::2] + blk[0::2]          # odd bytes, then even bytes
    return bytes(out)


def table():
    g4 = genesis(8)
    return [
        ("gbc/big4m.gbc", lambda: gbc(4 * MiB, 0x07)),
        ("gbc/big8m.gbc", lambda: gbc(8 * MiB, 0x08)),
        ("gba/big32m.gba", gba),
        ("nes/big1m.nes", nes),
        ("snes/big4m.sfc", lambda: snes(8)),
        ("snes/big6m.sfc", lambda: snes(12)),
        ("snes/big4mh.smc", lambda: snes(8, copier=True)),
        ("genesis/big4m.bin", lambda: g4),
        ("genesis/big5m.bin", lambda: genesis(10)),
        ("genesis/big4ms.smd", lambda: smd(g4)),
    ]


NAMES = [n for n, _ in table()]


def make(d):
    """Write every ROM and its .zip below d; returns {rel: path}."""
    if not shutil.which("zip"):
        raise RuntimeError("Info-ZIP zip not found")
    out = {}
    for rel, fn in table():
        p = os.path.join(d, rel)
        z = os.path.splitext(p)[0] + ".zip"
        os.makedirs(os.path.dirname(p), exist_ok=True)
        if not os.path.isfile(p):
            with open(p + ".tmp", "wb") as f:
                f.write(fn())
            os.rename(p + ".tmp", p)
        if not os.path.isfile(z):
            subprocess.run(["zip", "-q", "-X", "-j", z + ".tmp.zip", p], check=True)
            os.rename(z + ".tmp.zip", z)
        out[rel] = p
        out[os.path.splitext(rel)[0] + ".zip"] = z
    return out


if __name__ == "__main__":
    for k, v in sorted(make(sys.argv[1]).items()):
        print("%-22s %9d %s" % (k, os.path.getsize(v), v))
