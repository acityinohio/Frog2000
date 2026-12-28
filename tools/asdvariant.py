#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""asdvariant.py: inspect an SF2000 boot image (bisrv.asd) and make test
variants of it with files swapped in its built-in initramfs.

An ASD is an LCFG header (0x200 bytes; payload size at 0x184 and a
CRC-32/MPEG-2 of everything after the header at 0x18c), the frog2k loader at
0x1000, and the loader's payload: the vmlinux ELF (.incbin) and the DTB.  The
kernel carries its initramfs as one gzip stream (newc cpio) inside .init.data.
The loader copies the ELF's PT_LOAD segments and checks nothing but the copy,
so a variant only has to:
  1. find the vmlinux ELF and the gzip stream whose payload is a newc cpio,
     and the slot the kernel gave it: usr/initramfs_data.S puts
     __initramfs_size (the size of the embedded .cpio.gz, padding included)
     at the next 8-byte boundary after the data, so the slot is found
     exactly and any zero padding the build reserved is usable;
  2. rebuild the cpio with the requested changes (entries in their original
     order, padded to 512 bytes like gen_init_cpio) and compress it:
       a. GNU gzip -9 -n, exactly as os/build.sh and the kernel's
          usr/Makefile do, so a no-op variant is byte-identical to the base
          image (asdvariant.py selftest proves it);
       b. if that does not fit the slot: zopfli (about 4% smaller deflate,
          still plain gzip for the kernel's inflate), from the Python
          "zopfli" module on sys.path or in $FROG2000_PYLIB (default
          $OUT/test/pylib; tools/setup-pylib.sh installs it);
  3. write it over the old stream (it must not be longer than the slot) and
     zero the rest of the slot: the kernel's unpacker skips zero padding;
  4. recompute the LCFG CRC.
No compiler, linker or kernel build is involved, so test variants of any
image (frog2k stock or Frog2000) take a few seconds.

Usage:
  asdvariant.py info ASD                     header, CRC, initramfs listing
  asdvariant.py check ASD                    exit 0 if LCFG magic, size and CRC are good
  asdvariant.py extract ASD DIR              unpack the initramfs (regular files,
                                             dirs, symlinks; nodes listed in DIR/.nodes)
  asdvariant.py variant BASE OUT [--put GUESTPATH=HOSTFILE]... [--rm GUESTPATH]...
                                             (--put creates missing parent dirs)
  asdvariant.py selftest ASD                 a no-op variant must reproduce ASD byte for byte
"""
import io
import os
import struct
import subprocess
import sys
import zlib

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
LCFG_HEADER = 0x200
SIZE_OFF = 0x184
CRC_OFF = 0x18C


_REV = bytes(int("{:08b}".format(i)[::-1], 2) for i in range(256))


def crc32_mpeg2(data):
    """CRC-32/MPEG-2 (poly 0x04C11DB7, init 0xFFFFFFFF, not reflected, no
    final xor), as asdpack.c.  Computed with zlib's reflected CRC-32 on
    bit-reversed bytes: same register, mirrored."""
    reg = zlib.crc32(bytes(data).translate(_REV)) ^ 0xFFFFFFFF
    return int("{:032b}".format(reg)[::-1], 2)


class Asd:
    def __init__(self, raw):
        self.raw = bytearray(raw)
        if self.raw[:4] != b"LCFG":
            raise ValueError("no LCFG magic")
        self.size_field = struct.unpack_from("<I", self.raw, SIZE_OFF)[0]
        self.crc_field = struct.unpack_from("<I", self.raw, CRC_OFF)[0]

    def payload_ok(self):
        if self.size_field != len(self.raw) - LCFG_HEADER:
            return False, "size field %d != file size - 0x200 (%d)" % (
                self.size_field, len(self.raw) - LCFG_HEADER)
        crc = crc32_mpeg2(self.raw[LCFG_HEADER:])
        if crc != self.crc_field:
            return False, "crc 0x%08x != header 0x%08x" % (crc, self.crc_field)
        return True, "crc 0x%08x ok, payload %d bytes" % (crc, self.size_field)

    def fix_crc(self):
        struct.pack_into("<I", self.raw, SIZE_OFF, len(self.raw) - LCFG_HEADER)
        struct.pack_into("<I", self.raw, CRC_OFF, crc32_mpeg2(self.raw[LCFG_HEADER:]))

    def find_vmlinux(self):
        """Offset and length of the embedded MIPS32 LE ELF."""
        pos = 0x1000
        while True:
            pos = self.raw.find(b"\x7fELF\x01\x01\x01", pos)
            if pos < 0:
                raise ValueError("no embedded ELF")
            e_machine = struct.unpack_from("<H", self.raw, pos + 18)[0]
            shoff, = struct.unpack_from("<I", self.raw, pos + 32)
            shentsize, shnum = struct.unpack_from("<HH", self.raw, pos + 46)
            end = pos + shoff + shentsize * shnum
            if e_machine == 8 and end <= len(self.raw):
                return pos, end - pos
            pos += 4

    def initramfs_slot(self, off, clen):
        """Bytes the kernel reserved for the initramfs starting at `off`:
        the __initramfs_size word sits at the next 8-byte boundary after the
        embedded data (usr/initramfs_data.S) and equals its size.  Walks
        over zero padding after the gzip stream.  Returns (slot, how)."""
        limit = min(len(self.raw), off + clen + (1 << 20))
        v = clen
        while off + v + 4 <= limit:
            if v > clen and self.raw[off + v - 1] != 0:
                break
            q = (off + v + 7) & ~7
            if q + 4 <= len(self.raw) and not any(self.raw[off + v:q]) and \
                    struct.unpack_from("<I", self.raw, q)[0] == v:
                return v, "__initramfs_size at file 0x%x" % q
            v += 1
        return clen, "stream length (no __initramfs_size word found)"

    def find_initramfs(self):
        """(offset, compressed length, cpio bytes) of the built-in initramfs."""
        elf_off, elf_len = self.find_vmlinux()
        pos = elf_off
        lim = elf_off + elf_len
        while True:
            pos = self.raw.find(b"\x1f\x8b\x08", pos, lim)
            if pos < 0:
                raise ValueError("no gzip initramfs found in the vmlinux")
            d = zlib.decompressobj(16 + zlib.MAX_WBITS)
            try:
                head = d.decompress(bytes(self.raw[pos:pos + 4096]), 64)
            except zlib.error:
                head = b""
            if head.startswith(b"070701"):
                d = zlib.decompressobj(16 + zlib.MAX_WBITS)
                out = d.decompress(bytes(self.raw[pos:lim]))
                if not d.eof:
                    raise ValueError("truncated initramfs gzip stream")
                clen = (lim - pos) - len(d.unused_data)
                return pos, clen, out
            pos += 1


# ---- newc cpio --------------------------------------------------------------

FIELDS = ("ino", "mode", "uid", "gid", "nlink", "mtime", "filesize",
          "devmajor", "devminor", "rdevmajor", "rdevminor", "namesize", "check")


def cpio_parse(data):
    entries = []
    pos = 0
    while True:
        if data[pos:pos + 6] != b"070701":
            raise ValueError("bad cpio magic at %d" % pos)
        vals = [int(data[pos + 6 + 8 * i: pos + 14 + 8 * i], 16) for i in range(13)]
        h = dict(zip(FIELDS, vals))
        nstart = pos + 110
        name = data[nstart:nstart + h["namesize"] - 1].decode()
        dpos = (nstart + h["namesize"] + 3) & ~3
        body = bytes(data[dpos:dpos + h["filesize"]])
        pos = (dpos + h["filesize"] + 3) & ~3
        if name == "TRAILER!!!":
            break
        h["name"] = name
        h["data"] = body
        entries.append(h)
    return entries


def cpio_build(entries, pad=512):
    """newc archive of entries + TRAILER!!!, padded to `pad` bytes with zeros
    (gen_init_cpio pads to 512, so an unchanged list rebuilds byte for
    byte)."""
    out = io.BytesIO()

    def emit(h, name, body):
        nb = name.encode() + b"\0"
        vals = [h.get(k, 0) for k in FIELDS]
        vals[FIELDS.index("namesize")] = len(nb)
        vals[FIELDS.index("filesize")] = len(body)
        out.write(b"070701" + b"".join(b"%08X" % v for v in vals))
        out.write(nb)
        out.write(b"\0" * ((4 - (110 + len(nb)) % 4) % 4))
        out.write(body)
        out.write(b"\0" * ((4 - len(body) % 4) % 4))

    for h in entries:
        emit(h, h["name"], h["data"])
    emit({"nlink": 1}, "TRAILER!!!", b"")
    if pad and out.tell() % pad:
        out.write(b"\0" * (pad - out.tell() % pad))
    return out.getvalue()


def gzip_gnu(data):
    """GNU gzip -9 -n: the compressor of os/build.sh and of the
    kernel's usr/Makefile (cmd_gzip)."""
    r = subprocess.run(["gzip", "-9", "-n", "-c"], input=data, capture_output=True)
    if r.returncode != 0:
        raise ValueError("gzip failed: " + r.stderr.decode(errors="replace"))
    return r.stdout


def _zopfli():
    try:
        import zopfli.gzip as zg
        return zg
    except ImportError:
        pass
    out = os.environ.get("FROG2000_OUT", FROG2000 + "/build/out")
    lib = os.environ.get("FROG2000_PYLIB", os.path.join(out, "test/pylib"))
    if os.path.isdir(lib) and lib not in sys.path:
        sys.path.insert(0, lib)
        try:
            import zopfli.gzip as zg
            return zg
        except ImportError:
            pass
    return None


def compress_to_fit(data, slot):
    """(gzip bytes, encoder name) for the smallest-effort encoder whose output
    fits `slot` bytes; ValueError naming every size tried otherwise."""
    tried = []
    gz = gzip_gnu(data)
    if len(gz) <= slot:
        return gz, "gzip -9 -n"
    tried.append("gzip -9 -n %d" % len(gz))
    zg = _zopfli()
    if zg is None:
        tried.append("zopfli not installed (tools/setup-pylib.sh)")
    else:
        zo = zg.compress(data, numiterations=15)
        if len(zo) <= slot:
            return zo, "zopfli"
        tried.append("zopfli %d" % len(zo))
    raise ValueError("variant initramfs does not fit the %d-byte slot (%s)" % (slot, "; ".join(tried)))


def norm(p):
    return p.strip("/")


def kind(mode):
    t = mode & 0o170000
    return {0o100000: "file", 0o040000: "dir", 0o120000: "link", 0o020000: "chr",
            0o060000: "blk", 0o010000: "fifo", 0o140000: "sock"}.get(t, "?")


def make_variant(base_raw, puts, rms):
    """Returns (image bytes, (compressed size, slot, encoder, slot source))."""
    asd = Asd(base_raw)
    ok, msg = asd.payload_ok()
    if not ok:
        raise ValueError("base image: " + msg)
    off, clen, cpio = asd.find_initramfs()
    slot, slot_how = asd.initramfs_slot(off, clen)
    entries = cpio_parse(cpio)
    by_name = {norm(e["name"]): e for e in entries}
    for g in rms:
        g = norm(g)
        if g not in by_name:
            raise ValueError("--rm %s: not in the initramfs" % g)
        entries = [e for e in entries if norm(e["name"]) != g]
        del by_name[g]
    next_ino = max([e["ino"] for e in entries] + [0]) + 1
    for g, host in puts:
        g = norm(g)
        body = open(host, "rb").read()
        if g in by_name:
            e = by_name[g]
            if kind(e["mode"]) != "file":
                raise ValueError("--put %s: existing entry is a %s" % (g, kind(e["mode"])))
            e["data"] = body
        else:
            # Missing parent directories are created (0755), outermost
            # first, so the archive lists each before its contents.
            missing, parent = [], os.path.dirname(g)
            while parent and parent not in by_name:
                missing.append(parent)
                parent = os.path.dirname(parent)
            for d in reversed(missing):
                if d in by_name:
                    continue
                de = {"ino": next_ino, "mode": 0o040755, "uid": 0, "gid": 0, "nlink": 2,
                      "mtime": 0, "name": d, "data": b""}
                next_ino += 1
                entries.append(de)
                by_name[d] = de
            e = {"ino": next_ino, "mode": 0o100755, "uid": 0, "gid": 0, "nlink": 1,
                 "mtime": 0, "name": g, "data": body}
            next_ino += 1
            entries.append(e)
            by_name[g] = e
    new_cpio = cpio_build(entries)
    new_gz, enc = compress_to_fit(new_cpio, slot)
    asd.raw[off:off + slot] = new_gz + b"\0" * (slot - len(new_gz))
    asd.fix_crc()
    # Self-check: the new image parses back to the same entries, in the
    # same slot.
    check = Asd(bytes(asd.raw))
    o2, c2, cp2 = check.find_initramfs()
    if o2 != off or cp2 != new_cpio or check.initramfs_slot(o2, c2)[0] != slot:
        raise ValueError("self-check failed")
    return bytes(asd.raw), (len(new_gz), slot, enc, slot_how)


def cmd_info(path):
    asd = Asd(open(path, "rb").read())
    ok, msg = asd.payload_ok()
    print("%s: %d bytes, LCFG %s" % (path, len(asd.raw), msg))
    eo, el = asd.find_vmlinux()
    print("vmlinux ELF at 0x%x, %d bytes" % (eo, el))
    off, clen, cpio = asd.find_initramfs()
    slot, how = asd.initramfs_slot(off, clen)
    ents = cpio_parse(cpio)
    print("initramfs gzip at 0x%x (file), %d bytes compressed, %d bytes cpio, %d entries"
          % (off, clen, len(cpio), len(ents)))
    print("initramfs slot %d bytes (%s), %d bytes free" % (slot, how, slot - clen))
    for e in ents:
        k = kind(e["mode"])
        extra = ""
        if k in ("chr", "blk"):
            extra = " %d,%d" % (e["rdevmajor"], e["rdevminor"])
        elif k == "link":
            extra = " -> " + e["data"].decode(errors="replace")
        print("  %-5s %04o %9d /%s%s" % (k, e["mode"] & 0o7777, len(e["data"]), norm(e["name"]), extra))
    return 0 if ok else 1


def cmd_extract(path, dest):
    asd = Asd(open(path, "rb").read())
    _, _, cpio = asd.find_initramfs()
    os.makedirs(dest, exist_ok=True)
    nodes = []
    for e in cpio_parse(cpio):
        g = norm(e["name"])
        if not g or g == ".":
            continue
        p = os.path.join(dest, g)
        k = kind(e["mode"])
        if k == "dir":
            os.makedirs(p, exist_ok=True)
        elif k == "file":
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                f.write(e["data"])
            os.chmod(p, e["mode"] & 0o777)
        elif k == "link":
            os.makedirs(os.path.dirname(p), exist_ok=True)
            if os.path.lexists(p):
                os.unlink(p)
            os.symlink(e["data"].decode(), p)
        else:
            nodes.append("%s /%s %04o %d %d" % (k, g, e["mode"] & 0o7777, e["rdevmajor"], e["rdevminor"]))
    with open(os.path.join(dest, ".nodes"), "w") as f:
        f.write("\n".join(nodes) + "\n")
    return 0


def main(argv):
    if len(argv) >= 3 and argv[1] == "info":
        return cmd_info(argv[2])
    if len(argv) >= 3 and argv[1] == "check":
        ok, msg = Asd(open(argv[2], "rb").read()).payload_ok()
        print(("ok   " if ok else "FAIL ") + argv[2] + ": " + msg)
        return 0 if ok else 1
    if len(argv) >= 4 and argv[1] == "extract":
        return cmd_extract(argv[2], argv[3])
    if len(argv) >= 3 and argv[1] == "selftest":
        base = open(argv[2], "rb").read()
        try:
            raw, (used, slot, enc, how) = make_variant(base, [], [])
        except ValueError as e:
            print("FAIL %s: no-op variant: %s" % (argv[2], e))
            return 1
        same = raw == base
        print("%s %s: no-op variant %s the base (initramfs %d/%d bytes, %s; slot from %s)"
              % ("ok  " if same else "FAIL", argv[2], "reproduces" if same else "DIFFERS from",
                 used, slot, enc, how))
        return 0 if same else 1
    if len(argv) >= 4 and argv[1] == "variant":
        puts, rms = [], []
        a = argv[4:]
        i = 0
        while i < len(a):
            if a[i] == "--put" and i + 1 < len(a) and "=" in a[i + 1]:
                g, h = a[i + 1].split("=", 1)
                puts.append((g, h))
                i += 2
            elif a[i] == "--rm" and i + 1 < len(a):
                rms.append(a[i + 1])
                i += 2
            else:
                print("bad argument %r" % a[i], file=sys.stderr)
                return 2
        try:
            raw, (used, slot, enc, how) = make_variant(open(argv[2], "rb").read(), puts, rms)
        except (ValueError, OSError) as e:
            print("asdvariant: " + str(e), file=sys.stderr)
            return 1
        tmp = argv[3] + ".tmp"
        with open(tmp, "wb") as f:
            f.write(raw)
        os.replace(tmp, argv[3])
        print("%s: initramfs %d/%d bytes (%s, %d free), %d puts, %d removals"
              % (argv[3], used, slot, enc, slot - used, len(puts), len(rms)))
        return 0
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv))
    except (OSError, ValueError) as e:
        print("asdvariant: %s" % e, file=sys.stderr)
        sys.exit(1)
