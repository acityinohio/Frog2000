#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Unit tests for abcheck.py.

Part 1 builds containers in Python (good, garbled, truncated, seq choice and
wrap, identity) and checks abcheck's verdicts.  Part 2 cross-checks abcheck
against libfrog's own frog_ab.c (built for the host with -DFROG_HOST into
$OUT/test/abhost) on containers written by the real writer, including files
torn by its crash simulation; skipped when the library sources or a host
compiler are missing.

  python3 test/abcheck_test.py [-v]
"""
import os
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
# FROG2000_ABCHECK_DIR: test another abcheck.py (mutations.sh uses it).
sys.path.insert(0, os.environ.get("FROG2000_ABCHECK_DIR", HERE))
import abcheck as A  # noqa: E402

FROG2000 = os.path.dirname(HERE)
LIB = os.path.join(FROG2000, "lib")
OUT = os.environ.get("FROG2000_OUT", FROG2000 + "/build/out")
ABHOST_DIR = os.path.join(OUT, "test", "abhost")
ID = {"kind": 1, "system": 4, "core_abi": 0, "core": "snes9x2005", "rom_size": 1048576,
      "rom_crc": 0x1234ABCD, "name": "Gothicvania"}
EXPECT = {k: v for k, v in ID.items() if k != "name"}


def payload(n, seed):
    r = random.Random(seed)
    return bytes(r.getrandbits(8) for _ in range(n))


def flip(data, off):
    b = bytearray(data)
    b[off] ^= 0x40
    return bytes(b)


class Geometry(unittest.TestCase):
    def test_half_size(self):
        self.assertEqual(A.half_size(0x2000), 0x3000)       # 512 + 8 KiB -> 12 KiB
        self.assertEqual(A.half_size(4096 - 512), 4096)     # exactly one page
        self.assertEqual(A.half_size(4096 - 511), 8192)
        self.assertEqual(A.half_size(1), 4096)

    def test_header_layout(self):
        h = A.build_header(seq=7, payload=b"abc", cap=64, **ID)
        self.assertEqual(len(h), 512)
        self.assertEqual(h[:8], b"FROGAB01")
        self.assertEqual(struct.unpack_from("<IIII", h, 8), (1, 1, 4, 0))
        self.assertEqual(h[24:34], b"snes9x2005")
        self.assertEqual(struct.unpack_from("<QIIIII", h, 40),
                         (7, 3, zlib.crc32(b"abc"), 64, 1048576, 0x1234ABCD))
        self.assertEqual(h[68:79], b"Gothicvania")
        self.assertEqual(struct.unpack_from("<I", h, 508)[0], zlib.crc32(h[:508]))
        self.assertTrue(A.parse_header(h)["valid"])

    def test_seq_serial_order(self):
        self.assertTrue(A.seq_newer(2, 1))
        self.assertFalse(A.seq_newer(1, 2))
        self.assertFalse(A.seq_newer(5, 5))
        self.assertTrue(A.seq_newer(0, 0xFFFFFFFFFFFFFFFF))   # wrapped
        self.assertFalse(A.seq_newer(0xFFFFFFFFFFFFFFFF, 0))

    def test_rom_identity(self):
        for n in (0, 1, 1000, 65536, 65537, 100000, 131072, 300001):
            rom = payload(n, n)
            size, crc = A.rom_identity(rom)
            if n <= 131072:
                want = zlib.crc32(rom)     # head and tail cover it, no byte twice
            else:
                want = zlib.crc32(rom[-65536:], zlib.crc32(rom[:65536]))
            self.assertEqual((size, crc), (n, want & 0xFFFFFFFF), n)


class Containers(unittest.TestCase):
    CAP = 8192

    def mk(self, a=None, b=None, ident=ID, cap=None):
        return A.build_container(cap or self.CAP, a, b, ident)

    def test_good_fresh_only_a(self):
        p = payload(3000, 1)
        r = A.check_bytes(self.mk(a=(1, p)), EXPECT)
        self.assertEqual((r["status"], r["half"], r["seq"]), ("OK", "A", 1))
        self.assertEqual(r["payload"], p)
        self.assertEqual(r["H"], A.half_size(self.CAP))

    def test_good_b_newer(self):
        pa, pb = payload(3000, 1), payload(4000, 2)
        r = A.check_bytes(self.mk(a=(5, pa), b=(6, pb)), EXPECT)
        self.assertEqual((r["status"], r["half"], r["seq"], r["payload"]), ("OK", "B", 6, pb))

    def test_good_a_newer(self):
        pa, pb = payload(3000, 1), payload(4000, 2)
        r = A.check_bytes(self.mk(a=(9, pa), b=(8, pb)), EXPECT)
        self.assertEqual((r["half"], r["seq"]), ("A", 9))

    def test_seq_wrap(self):
        pa, pb = payload(100, 1), payload(100, 2)
        r = A.check_bytes(self.mk(a=(0xFFFFFFFFFFFFFFFF, pa), b=(0, pb)))
        self.assertEqual((r["half"], r["seq"]), ("B", 0))

    def test_empty_payload(self):
        r = A.check_bytes(self.mk(a=(1, b"")))
        self.assertEqual((r["status"], r["payload"]), ("OK", b""))

    def test_garbled_header_newest_falls_back(self):
        pa, pb = payload(3000, 1), payload(4000, 2)
        d = self.mk(a=(5, pa), b=(6, pb))
        h = A.half_size(self.CAP)
        for off in (h + 0, h + 9, h + 30, h + 44, h + 100, h + 508):   # magic, version, core, seq, name, crc
            r = A.check_bytes(flip(d, off), EXPECT)
            self.assertEqual((r["status"], r["half"], r["seq"]), ("OK", "A", 5), hex(off))
            self.assertFalse(r["halves"][1]["valid"])

    def test_garbled_header_a_finds_b(self):
        pa, pb = payload(3000, 1), payload(4000, 2)
        d = flip(self.mk(a=(7, pa), b=(6, pb)), 3)
        r = A.check_bytes(d, EXPECT)
        self.assertEqual((r["status"], r["half"], r["seq"]), ("OK", "B", 6))

    def test_garbled_payload_newest_falls_back(self):
        pa, pb = payload(3000, 1), payload(4000, 2)
        d = self.mk(a=(5, pa), b=(6, pb))
        r = A.check_bytes(flip(d, A.half_size(self.CAP) + 512 + 1234), EXPECT)
        self.assertEqual((r["status"], r["half"], r["seq"]), ("OK", "A", 5))
        self.assertTrue(any("payload crc" in n for n in r["notes"]))

    def test_both_garbled(self):
        pa, pb = payload(3000, 1), payload(4000, 2)
        d = self.mk(a=(5, pa), b=(6, pb))
        d = flip(flip(d, 512 + 10), A.half_size(self.CAP) + 512 + 10)
        self.assertEqual(A.check_bytes(d)["status"], "EBADMSG")
        d = flip(flip(self.mk(a=(5, pa), b=(6, pb)), 20), A.half_size(self.CAP) + 20)
        self.assertEqual(A.check_bytes(d)["status"], "EBADMSG")

    def test_all_zero_and_garbage(self):
        self.assertEqual(A.check_bytes(bytes(2 * A.half_size(self.CAP)))["status"], "EBADMSG")
        self.assertEqual(A.check_bytes(payload(20000, 9))["status"], "EBADMSG")
        self.assertEqual(A.check_bytes(b"")["status"], "EBADMSG")

    def test_truncated(self):
        pa, pb = payload(3000, 1), payload(4000, 2)
        d = self.mk(a=(5, pa), b=(6, pb))
        h = A.half_size(self.CAP)
        # B's payload cut: B invalid, A (older) loads.
        r = A.check_bytes(d[:h + 512 + 3999])
        self.assertEqual((r["status"], r["half"]), ("OK", "A"))
        # B's header cut.
        self.assertEqual(A.check_bytes(d[:h + 100])["half"], "A")
        # Only B complete is fine even though the file is short of 2H.
        self.assertEqual(A.check_bytes(d[:h + 512 + 4000])["half"], "B")
        # A's payload cut and no B: nothing.
        self.assertEqual(A.check_bytes(d[:512 + 2999])["status"], "EBADMSG")
        self.assertEqual(A.check_bytes(d[:511])["status"], "EBADMSG")

    def test_b_misplaced(self):
        # B's own cap does not put it at A's H: invalid.
        pa, pb = payload(100, 1), payload(100, 2)
        d = bytearray(self.mk(a=(5, pa)))
        h = A.half_size(self.CAP)
        d[h:h + 512] = A.build_header(seq=9, payload=pb, cap=self.CAP * 4, **ID)
        d[h + 512:h + 612] = pb
        r = A.check_bytes(bytes(d))
        self.assertEqual((r["half"], r["seq"]), ("A", 5))

    def test_b_scan_when_a_invalid(self):
        # A garbled and the file longer than 2H: B is found at size/2 first,
        # else at another 4 KiB boundary.
        pa, pb = payload(100, 1), payload(100, 2)
        d = flip(self.mk(a=(5, pa), b=(6, pb)), 0)
        r = A.check_bytes(d + bytes(4096 * 3))
        self.assertEqual((r["half"], r["seq"]), ("B", 6))

    def test_bad_fields(self):
        p = payload(100, 1)
        h = A.half_size(self.CAP)
        cases = {
            "version": dict(version=2),
            "cap0": dict(cap=0),
            "len>cap": dict(payload_len=self.CAP + 1),
            "magic": dict(magic=b"FROGAB02"),
            "cap>1G": dict(cap=0x40000001),
        }
        for what, kw in cases.items():
            d = bytearray(2 * h)
            kw2 = dict(ID)
            kw2.update(kw)
            cap = kw2.pop("cap", self.CAP)
            d[0:512] = A.build_header(seq=1, payload=p, cap=cap, **kw2)
            d[512:612] = p
            self.assertEqual(A.check_bytes(bytes(d))["status"], "EBADMSG", what)

    def test_identity(self):
        pa, pb = payload(100, 1), payload(100, 2)
        d = self.mk(a=(5, pa), b=(6, pb))
        self.assertEqual(A.check_bytes(d, {})["status"], "OK")
        self.assertEqual(A.check_bytes(d, None)["status"], "OK")
        for k, v in (("kind", 2), ("system", 3), ("core", "snes"), ("core", "snes9x"), ("core", "snes9x2005x"),
                     ("core_abi", 7), ("rom_size", 99), ("rom_crc", 1)):
            e = dict(EXPECT)
            e[k] = v
            self.assertEqual(A.check_bytes(d, e)["status"], "ESTALE", (k, v))
        # Zero fields in the expectation are not compared.
        e = {"kind": 0, "system": 0, "core": "", "core_abi": 0, "rom_size": 0, "rom_crc": 0}
        self.assertEqual(A.check_bytes(d, e)["status"], "OK")
        # A stale newest half and a corrupt older one: ESTALE.
        ident_b = dict(ID, rom_crc=0xDEAD)
        db = bytearray(self.mk(a=(5, pa)))
        h = A.half_size(self.CAP)
        db[h:h + 512] = A.build_header(seq=6, payload=pb, cap=self.CAP, **ident_b)
        db[h + 512:h + 612] = pb
        r = A.check_bytes(bytes(db), EXPECT)
        self.assertEqual((r["status"], r["half"]), ("OK", "A"))   # A matches
        r = A.check_bytes(flip(bytes(db), 512 + 5), EXPECT)
        self.assertEqual(r["status"], "ESTALE")
        # The same file with no expectation loads B.
        self.assertEqual(A.check_bytes(bytes(db))["half"], "B")

    def test_has_valid_ignores_payload(self):
        pa = payload(100, 1)
        d = flip(self.mk(a=(5, pa)), 600)
        self.assertTrue(A.has_valid(d, EXPECT))
        self.assertEqual(A.check_bytes(d, EXPECT)["status"], "EBADMSG")


class Cli(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.mkdtemp()

    def tearDown(self):
        shutil.rmtree(self.d)

    def run_cli(self, *args):
        return subprocess.run([sys.executable, A.__file__] + list(args),
                              capture_output=True, text=True)

    def test_exit_codes(self):
        good = os.path.join(self.d, "good.sav")
        rom = os.path.join(self.d, "game.sfc")
        romdata = payload(200000, 5)
        with open(rom, "wb") as f:
            f.write(romdata)
        rs, rc = A.rom_identity(romdata)
        ident = dict(ID, rom_size=rs, rom_crc=rc)
        p = payload(500, 3)
        with open(good, "wb") as f:
            f.write(A.build_container(2048, (3, p), None, ident))
        r = self.run_cli(good, "--kind", "sram", "--system", "snes", "--core", "snes9x2005",
                         "--rom", rom, "--payload-out", os.path.join(self.d, "p.bin"))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("result=OK", r.stdout)
        with open(os.path.join(self.d, "p.bin"), "rb") as f:
            self.assertEqual(f.read(), p)
        self.assertEqual(self.run_cli(good, "--system", "nes").returncode, 3)
        self.assertEqual(self.run_cli(good, "--rom-crc", "0x1").returncode, 3)
        bad = os.path.join(self.d, "bad.sav")
        with open(bad, "wb") as f:
            f.write(flip(A.build_container(2048, (3, p), None, ident), 520))
        self.assertEqual(self.run_cli(bad).returncode, 2)
        trunc = os.path.join(self.d, "trunc.sav")
        with open(trunc, "wb") as f:
            f.write(A.build_container(2048, (3, p), None, ident)[:700])
        self.assertEqual(self.run_cli(trunc).returncode, 2)
        self.assertEqual(self.run_cli(os.path.join(self.d, "nope.sav")).returncode, 4)
        self.assertEqual(self.run_cli(good, "--kind", "bogus").returncode, 64)
        r = self.run_cli(good, "--json")
        self.assertIn('"status": "OK"', r.stdout)


def build_abhost():
    srcs = [os.path.join(LIB, "src", f) for f in ("frog_ab.c", "frog_hw.c", "frog_sys.c")]
    drv = os.path.join(HERE, "abhost.c")
    if not all(os.path.isfile(s) for s in srcs + [drv]) or not shutil.which("gcc"):
        return None
    os.makedirs(ABHOST_DIR, exist_ok=True)
    exe = os.path.join(ABHOST_DIR, "abhost")
    if os.path.isfile(exe) and all(os.path.getmtime(exe) >= os.path.getmtime(s) for s in srcs + [drv]):
        return exe
    r = subprocess.run(["gcc", "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror", "-DFROG_HOST",
                        "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                        "-I" + os.path.join(LIB, "include"), "-I" + os.path.join(LIB, "src")]
                       + srcs + [drv, "-o", exe], capture_output=True, text=True)
    if r.returncode:
        sys.stderr.write("abhost build failed:\n" + r.stderr[-2000:])
        return None
    return exe


ABHOST = build_abhost()
ERRNO = {0: "OK", -74: "EBADMSG", -116: "ESTALE", -2: "ENOENT"}


@unittest.skipIf(ABHOST is None, "libfrog frog_ab.c host build unavailable")
class CrossCheck(unittest.TestCase):
    """abcheck.py against the real frog_ab.c on files the real writer made."""

    def setUp(self):
        self.d = tempfile.mkdtemp()

    def tearDown(self):
        shutil.rmtree(self.d)

    def host(self, *args):
        r = subprocess.run([ABHOST] + [str(a) for a in args], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        return dict(kv.split("=", 1) for kv in r.stdout.split()[1:])

    def write(self, path, data, cap, crash=None, ident=ID):
        pf = os.path.join(self.d, "payload.bin")
        with open(pf, "wb") as f:
            f.write(data)
        args = ["write", path, cap, pf, ident["kind"], ident["system"], ident["core"] or "-",
                ident["core_abi"], ident["rom_size"], ident["rom_crc"], ident["name"]]
        if crash:
            args += list(crash)
        return self.host(*args)

    def compare(self, path, expect=None):
        args = ["read", path]
        if expect is not None:
            args += [expect.get("kind", 0), expect.get("system", 0), expect.get("core") or "-",
                     expect.get("core_abi", 0), expect.get("rom_size", 0), expect.get("rom_crc", 0)]
        c = self.host(*args)
        p = A.check_file(path, expect)
        cstat = ERRNO.get(int(c["r"]), "errno%s" % c["r"])
        self.assertEqual(p["status"], cstat, "%s: abcheck %s, frog_ab_read %s\n%s"
                         % (path, p["status"], c["r"], A.describe(p)))
        if cstat == "OK":
            self.assertEqual(p["seq"], int(c["seq"]))
            self.assertEqual(len(p["payload"]), int(c["len"]))
            self.assertEqual("%08x" % A.crc32(p["payload"]), c["crc"])
        if os.path.exists(path):
            with open(path, "rb") as f:
                data = f.read()
            hv = self.host("hasvalid", *args[1:])
            self.assertEqual(int(hv["valid"]), int(A.has_valid(data, expect)), path)
        return p

    def test_romid(self):
        for n in (0, 777, 65536, 100000, 131073, 400000):
            f = os.path.join(self.d, "rom%d" % n)
            with open(f, "wb") as fh:
                fh.write(payload(n, n + 1))
            c = self.host("romid", f)
            self.assertEqual((int(c["size"]), c["crc"]),
                             (A.rom_identity_file(f)[0], "%08x" % A.rom_identity_file(f)[1]))

    def test_writer_sequence(self):
        path = os.path.join(self.d, "game.srm")
        rng = random.Random(1)
        last = None
        for i in range(12):
            n = rng.choice([0, 1, 100, 2000, 8192, 9000, 20000])
            data = payload(n, i)
            r = self.write(path, data, cap=8192)
            self.assertEqual(r["r"], "0")
            p = self.compare(path, EXPECT)
            self.assertEqual(p["status"], "OK")
            self.assertEqual(p["payload"], data)
            if last is not None:
                self.assertTrue(A.seq_newer(p["seq"], last))
            last = p["seq"]
            self.compare(path, dict(EXPECT, rom_crc=7))   # ESTALE both sides

    def test_torn_writes(self):
        """Every crash point and mode of the real writer: abcheck agrees with
        frog_ab_read, and the result is the old or the new payload."""
        rng = random.Random(7)
        cases = 0
        seen = {"old": 0, "new": 0, "halfB": 0, "halfA": 0}
        for trial in range(6):
            path = os.path.join(self.d, "t%d.sav" % trial)
            cap = rng.choice([512, 3584, 8192])
            old = payload(rng.randrange(1, cap), trial)
            for k in range(rng.randrange(1, 4)):
                self.write(path, old, cap)
            new_len = rng.choice([rng.randrange(1, cap), cap + 5000])   # in place or grow
            new = payload(new_len, 100 + trial)
            # Count the steps of an uninterrupted write on a copy.
            probe = path + ".probe"
            shutil.copyfile(path, probe)
            steps = int(self.write(probe, new, cap)["steps"])
            self.assertGreater(steps, 0)
            for at in range(steps):
                for mode in (0, 1, 2, 3):
                    t = os.path.join(self.d, "c.sav")
                    shutil.copyfile(path, t)
                    for leftover in (t + ".new",):
                        if os.path.exists(leftover):
                            os.unlink(leftover)
                    self.write(t, new, cap, crash=(at, mode, 1 + at * 4 + mode))
                    p = self.compare(t, EXPECT)
                    self.assertEqual(p["status"], "OK", "trial %d step %d mode %d" % (trial, at, mode))
                    self.assertIn(p["payload"], (old, new))
                    seen["old" if p["payload"] == old and old != new else "new"] += 1
                    seen["half" + p["half"]] += 1
                    cases += 1
        sys.stderr.write("\n  torn-write cases=%d %s\n" % (cases, seen))
        self.assertGreater(cases, 50)
        self.assertTrue(all(seen.values()), seen)   # both outcomes, both halves exercised

    def test_garbled_and_truncated_real_files(self):
        path = os.path.join(self.d, "g.sav")
        data1, data2 = payload(3000, 1), payload(3500, 2)
        self.write(path, data1, 4096)
        self.write(path, data2, 4096)
        with open(path, "rb") as f:
            good = f.read()
        rng = random.Random(3)
        for i in range(120):
            b = bytearray(good)
            for _ in range(rng.randrange(1, 4)):
                b[rng.randrange(len(b))] ^= 1 << rng.randrange(8)
            if i % 3 == 0:
                b = b[:rng.randrange(len(b))]
            t = os.path.join(self.d, "m.sav")
            with open(t, "wb") as f:
                f.write(bytes(b))
            p = self.compare(t, EXPECT if i % 2 else None)
            if p["status"] == "OK":
                self.assertIn(p["payload"], (data1, data2))
        self.compare(os.path.join(self.d, "missing.sav"))


if __name__ == "__main__":
    unittest.main()
