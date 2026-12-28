#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Differential test of frog_zip.c's streaming inflater (zipstream_check.c).

  zipstream_check.py TOOL WORKDIR [--quick] [--runner "qemu-mipsel -cpu 24Kc"]

Writes archives into WORKDIR and runs TOOL on each:
  - payloads: empty, 1 byte, window edges (32767/32768/32769, 65535/65536),
    random, compressible text-like, long runs, a ROM-like mix, 1 MiB, 4 MiB;
  - encoders: Python's zlib at levels 0-9; raw deflate streams with every
    strategy (filtered, huffman-only, RLE, fixed), window bits 9-15, memLevel
    1 and 9, and full/sync flushes every 7 KiB (empty stored blocks); Info-ZIP
    `zip -0..-9` when installed; stored entries;
  - damage: 300 archives with flipped bytes in the compressed data, cut
    compressed sizes, wrong CRCs and wrong sizes: every path must agree and
    nothing may be left behind (the tool checks), and a "success" must be
    the original bytes.
Exits 0 when every case passes; prints one line per failure and a summary.
"""
import os
import random
import shlex
import shutil
import struct
import subprocess
import sys
import zipfile
import zlib


def payloads(quick):
    r = random.Random(1234)
    out = {
        "empty": b"",
        "one": b"\x42",
        "w32767": bytes(r.randrange(256) for _ in range(32767)),
        "w32768": bytes((i * 7) % 251 for i in range(32768)),
        "w32769": bytes(r.randrange(4) for _ in range(32769)),
        "w65535": b"A" * 65535,
        "w65536": bytes(r.randrange(256) for _ in range(65536)),
        "text": (b"The quick brown frog jumps over the lazy dog. " * 3000)[:131072],
    }
    mix = bytearray()
    while len(mix) < 300000:
        k = r.randrange(4)
        n = r.randrange(1, 5000)
        if k == 0:
            mix += bytes(r.randrange(256) for _ in range(n))
        elif k == 1:
            mix += bytes([r.randrange(256)]) * n
        elif k == 2 and len(mix) > 100:
            s = r.randrange(len(mix) - 50)
            mix += mix[s:s + n]
        else:
            mix += bytes((i & 0x3f) for i in range(n))
    out["mix"] = bytes(mix[:300000])
    if not quick:
        big = bytearray(os.urandom(0)) + bytes(mix) * 4
        rr = random.Random(7)
        big += bytes(rr.randrange(256) for _ in range(1 << 20))
        out["1m"] = bytes(big[:1 << 20])
        rom = bytearray(4 << 20)
        for i in range(0, len(rom), 4096):
            if (i >> 12) % 3 == 0:
                rom[i:i + 4096] = bytes(rr.randrange(256) for _ in range(4096))
            elif (i >> 12) % 3 == 1:
                rom[i:i + 4096] = bytes(((i >> 12) + j) & 0xff for j in range(4096))
        out["4m"] = bytes(rom)
    return out


def zip_raw(path, name, data, comp, method):
    """A one-entry zip around an already compressed stream."""
    crc = zlib.crc32(data) & 0xffffffff
    nb = name.encode()
    lh = struct.pack("<IHHHHHIIIHH", 0x04034b50, 20, 0, method, 0, 0, crc, len(comp), len(data),
                     len(nb), 0) + nb
    cd = struct.pack("<IHHHHHHIIIHHHHHII", 0x02014b50, 20, 20, 0, method, 0, 0, crc, len(comp),
                     len(data), len(nb), 0, 0, 0, 0, 0, 0) + nb
    eocd = struct.pack("<IHHHHIIH", 0x06054b50, 0, 0, 1, 1, len(cd), len(lh) + len(comp), 0)
    with open(path, "wb") as f:
        f.write(lh + comp + cd + eocd)


def deflate_raw(data, level, wbits, mem, strategy, flush_every=0):
    c = zlib.compressobj(level, zlib.DEFLATED, -wbits, mem, strategy)
    if not flush_every:
        return c.compress(data) + c.flush()
    out = b""
    for i in range(0, len(data), flush_every):
        out += c.compress(data[i:i + flush_every])
        out += c.flush(zlib.Z_FULL_FLUSH if (i // flush_every) % 2 else zlib.Z_SYNC_FLUSH)
    return out + c.flush()


def main():
    tool, work = sys.argv[1], sys.argv[2]
    quick = "--quick" in sys.argv
    runner = []
    if "--runner" in sys.argv:
        runner = shlex.split(sys.argv[sys.argv.index("--runner") + 1])
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    fails, n = [], 0

    def check(zpath, want):
        nonlocal n
        n += 1
        exp = "-"
        if want is not None:
            exp = zpath + ".want"
            with open(exp, "wb") as f:
                f.write(want)
        p = subprocess.run(runner + [tool, zpath, ".gb", exp, zpath + ".out"],
                           capture_output=True, text=True)
        if p.returncode != 0 or "ERROR: AddressSanitizer" in p.stderr or "runtime error" in p.stderr:
            fails.append("%s: rc=%d %s %s" % (os.path.basename(zpath), p.returncode,
                                              p.stdout.strip(), p.stderr.strip()[-400:]))
        return p.stdout

    pl = payloads(quick)
    has_zip = shutil.which("zip") is not None
    for pname, data in pl.items():
        src = os.path.join(work, pname + ".gb")
        with open(src, "wb") as f:
            f.write(data)
        levels = range(10) if not quick or len(data) < 200000 else (0, 6, 9)
        for lv in levels:
            z = os.path.join(work, "%s-py%d.zip" % (pname, lv))
            with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED, compresslevel=lv) as zf:
                zf.write(src, "rom.gb")
            check(z, data)
        z = os.path.join(work, "%s-stored.zip" % pname)
        with zipfile.ZipFile(z, "w", zipfile.ZIP_STORED) as zf:
            zf.write(src, "rom.gb")
        check(z, data)
        if len(data) <= 300000 or not quick:
            for strat, sname in ((zlib.Z_FILTERED, "filt"), (zlib.Z_HUFFMAN_ONLY, "huff"),
                                 (zlib.Z_RLE, "rle"), (zlib.Z_FIXED, "fixed")):
                for wb, mem in ((15, 9), (9, 1), (12, 8)):
                    z = os.path.join(work, "%s-%s-w%d-m%d.zip" % (pname, sname, wb, mem))
                    zip_raw(z, "rom.gb", data, deflate_raw(data, 9, wb, mem, strat), 8)
                    check(z, data)
            z = os.path.join(work, "%s-flush.zip" % pname)
            zip_raw(z, "rom.gb", data, deflate_raw(data, 6, 15, 8, zlib.Z_DEFAULT_STRATEGY, 7000), 8)
            check(z, data)
        if has_zip:
            for lv in ((0, 1, 6, 9) if quick else range(10)):
                z = os.path.join(work, "%s-infozip%d.zip" % (pname, lv))
                subprocess.run(["zip", "-q", "-X", "-j", "-%d" % lv, z, src], check=True)
                p = check(z, data)
    # damage
    r = random.Random(99)
    base = pl["mix"]
    good = deflate_raw(base, 6, 15, 8, zlib.Z_DEFAULT_STRATEGY)
    for i in range(60 if quick else 300):
        comp = bytearray(good)
        kind = i % 5
        usize, crc_ok = len(base), True
        if kind in (0, 1):
            for _ in range(1 + r.randrange(4)):
                comp[r.randrange(len(comp))] ^= 1 << r.randrange(8)
        elif kind == 2:
            comp = comp[:r.randrange(1, len(comp))]
        elif kind == 3:
            crc_ok = False
        else:
            usize = len(base) + r.choice((-1, 1, -1000, 4096))
        z = os.path.join(work, "damaged-%03d.zip" % i)
        data = base if usize == len(base) else (base + b"\0" * 5000)[:usize]
        zip_raw(z, "rom.gb", data if crc_ok else data[:-1] + bytes([data[-1] ^ 1]), bytes(comp), 8)
        out = check(z, None)
        if "rc=0 " in out and kind != 0:
            # a success must be the original bytes (crc equal)
            if ("crc=%08x" % (zlib.crc32(base) & 0xffffffff)) not in out:
                fails.append("damaged-%03d: success with other bytes: %s" % (i, out.strip()))
        elif "rc=0 " in out and kind == 0:
            if ("crc=%08x" % (zlib.crc32(base) & 0xffffffff)) not in out:
                fails.append("damaged-%03d: success with other bytes: %s" % (i, out.strip()))
    for f in fails:
        print("FAIL " + f)
    print("zipstream_check: %d archives, %d failures" % (n, len(fails)))
    if not fails:
        shutil.rmtree(work, ignore_errors=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
