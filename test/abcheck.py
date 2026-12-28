#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""abcheck.py: offline validator for Frog2000 A/B save containers.

Implements lib/include/frog_ab.h (and the reader in
lib/src/frog_ab.c) independently, for checking save files pulled off
an SD card or a QEMU image:

  layout   half A at 0, half B at H = roundup(512 + cap, 4096); each half is
           a 512-byte header followed by the payload
  header   magic "FROGAB01", version 1, kind, system, core_abi, core[16],
           seq (u64), payload_len, payload_crc (CRC-32 IEEE), cap, rom_size,
           rom_crc, name[64], header_crc (CRC-32 of bytes 0..507) at 508
  valid    magic + version + header CRC, 0 < cap <= 1 GiB, len <= cap, the
           payload lies inside the file; B must sit at its own cap's H.  When
           A is valid B is looked for only at A's H; otherwise at size/2
           (rounded down to 4096), then at every other 4096-byte boundary
  load     the valid half with the highest seq (serial-number order, so a
           wrapped seq is still newer) whose identity matches and whose
           payload CRC matches; otherwise the other half; otherwise none
  identity compare only the fields that are non-zero in the expectation:
           kind, system, core_abi, core, rom_size, rom_crc
  results  OK, ENOENT (no file), EBADMSG (no valid half), ESTALE (a valid
           half exists but identity differs and no half loaded)
  ROM id   size + CRC-32 over the first 64 KiB and the last 64 KiB (no byte
           twice when they overlap)

CLI:
  abcheck.py FILE [--kind sram|state|ui|N] [--system gb|...|N] [--core ID]
             [--core-abi N] [--rom ROMFILE | --rom-size N --rom-crc 0xN]
             [--payload-out PATH] [--json] [--quiet]
  exit 0 OK, 2 EBADMSG, 3 ESTALE, 4 ENOENT, 64 usage
"""
import argparse
import json
import struct
import sys
import zlib

MAGIC = b"FROGAB01"
VERSION = 1
HEADER = 512
ALIGN = 4096
ROM_ID_SPAN = 65536
KINDS = {"sram": 1, "state": 2, "ui": 3, "ids": 4, "pic": 5, "slot": 6}
SYSTEMS = {"gb": 0, "gbc": 1, "gba": 2, "nes": 3, "snes": 4, "genesis": 5, "sms": 6, "gg": 7, "pce": 8}
EXIT = {"OK": 0, "EBADMSG": 2, "ESTALE": 3, "ENOENT": 4}


def crc32(data, crc=0):
    """frog_crc32(crc, data, len): CRC-32/IEEE (zlib's)."""
    return zlib.crc32(data, crc) & 0xFFFFFFFF


def half_size(cap):
    return (HEADER + cap + ALIGN - 1) // ALIGN * ALIGN


def seq_newer(a, b):
    """(int64_t)(a - b) > 0 on u64 values."""
    d = (a - b) & 0xFFFFFFFFFFFFFFFF
    return d != 0 and d < (1 << 63)


def rom_identity(rom):
    size = len(rom)
    head = min(size, ROM_ID_SPAN)
    tail = size - ROM_ID_SPAN if size > ROM_ID_SPAN else 0
    if tail < head:
        tail = head
    crc = crc32(rom[:head])
    crc = crc32(rom[tail:], crc)
    return size & 0xFFFFFFFF, crc


def rom_identity_file(path):
    with open(path, "rb") as f:
        return rom_identity(f.read())


def _cstr(b):
    return b.split(b"\0", 1)[0].decode("latin-1")


def _field(s, n):
    """copy_field(): bytes of s up to n or the first NUL, zero padded."""
    b = s.encode("latin-1") if isinstance(s, str) else bytes(s)
    b = b.split(b"\0", 1)[0][:n]
    return b + b"\0" * (n - len(b))


def build_header(kind=0, system=0, core_abi=0, core="", seq=0, payload=b"", cap=None,
                 rom_size=0, rom_crc=0, name="", payload_len=None, payload_crc=None,
                 version=VERSION, magic=MAGIC):
    """A 512-byte header as frog_ab.c build_header() writes it (the extra
    keyword arguments exist to build bad headers in tests)."""
    if cap is None:
        cap = len(payload)
    h = bytearray(HEADER)
    h[0:8] = magic
    struct.pack_into("<IIII", h, 8, version, kind, system, core_abi)
    h[24:40] = _field(core, 16)
    struct.pack_into("<QIIIII", h, 40, seq & 0xFFFFFFFFFFFFFFFF,
                     len(payload) if payload_len is None else payload_len,
                     crc32(payload) if payload_crc is None else payload_crc,
                     cap, rom_size, rom_crc)
    h[68:132] = _field(name, 64)
    struct.pack_into("<I", h, 508, crc32(bytes(h[:508])))
    return bytes(h)


def build_container(cap, a=None, b=None, ident=None):
    """A whole file of size 2H.  a / b: None (zero half, as on creation) or
    (seq, payload).  ident: dict of header identity fields."""
    ident = dict(ident or {})
    h = half_size(cap)
    out = bytearray(2 * h)
    for off, half in ((0, a), (h, b)):
        if half is None:
            continue
        seq, payload = half
        out[off:off + HEADER] = build_header(seq=seq, payload=payload, cap=cap, **ident)
        out[off + HEADER:off + HEADER + len(payload)] = payload
    return bytes(out)


def parse_header(h, off=0):
    """Returns a dict; d["valid"] per frog_ab.c parse_header(), with the
    reason in d["why"] when not valid."""
    d = {"off": off, "valid": False, "why": ""}
    if len(h) < HEADER:
        d["why"] = "short header"
        return d
    if h[0:8] != MAGIC:
        d["why"] = "bad magic" if any(h[:HEADER]) else "empty (all zero)"
        return d
    ver = struct.unpack_from("<I", h, 8)[0]
    if ver != VERSION:
        d["why"] = "version %d" % ver
        return d
    want = struct.unpack_from("<I", h, 508)[0]
    got = crc32(bytes(h[:508]))
    if want != got:
        d["why"] = "header crc 0x%08x != 0x%08x" % (want, got)
        return d
    kind, system, core_abi = struct.unpack_from("<III", h, 12)
    seq, plen, pcrc, cap, rsize, rcrc = struct.unpack_from("<QIIIII", h, 40)
    d.update(kind=kind, system=system, core_abi=core_abi, core=_cstr(h[24:40]),
             core_raw=bytes(h[24:40]), seq=seq, len=plen, crc=pcrc, cap=cap,
             rom_size=rsize, rom_crc=rcrc, name=_cstr(h[68:132]))
    if cap == 0 or cap > 0x40000000 or plen > cap:
        d["why"] = "cap %d / len %d out of range" % (cap, plen)
        return d
    d["valid"] = True
    return d


def _empty(off):
    return {"off": off, "valid": False, "why": "absent"}


def scan(data):
    """frog_ab.c scan_file(): returns (halfA, halfB, H)."""
    size = len(data)
    a = _empty(0)
    h = 0
    b = _empty(0)
    if size >= HEADER:
        a = parse_header(data[:HEADER], 0)
        if a["valid"] and HEADER + a["len"] > size:
            a["valid"] = False
            a["why"] = "payload past end of file (truncated)"

    def try_b(off):
        if not off or off + HEADER > size:
            return None
        x = parse_header(data[off:off + HEADER], off)
        if not x["valid"]:
            return None
        if half_size(x["cap"]) != off:
            return None
        if off + HEADER + x["len"] > size:
            return None
        return x

    if a["valid"]:
        want = half_size(a["cap"])
        x = try_b(want)
        if x:
            b = x
        else:
            b = parse_header(data[want:want + HEADER], want) if want + HEADER <= size \
                else {"off": want, "valid": False, "why": "past end of file (truncated)"}
            if b["valid"]:  # header fine, but placement or payload is not
                b["valid"] = False
                b["why"] = ("cap %d puts B at 0x%x" % (b["cap"], half_size(b["cap"]))
                            if half_size(b["cap"]) != want else "payload past end of file (truncated)")
        h = want
    else:
        mid = size // 2 // ALIGN * ALIGN
        x = try_b(mid)
        if x is None:
            off = ALIGN
            while off + HEADER <= size:
                if off != mid:
                    x = try_b(off)
                    if x:
                        break
                off += ALIGN
        if x:
            b = x
            h = x["off"]
        else:
            b = {"off": 0, "valid": False, "why": "no valid B header found"}
    a["off"] = 0
    b["off"] = h
    return a, b, h


def id_matches(half, e):
    if not e:
        return True
    if e.get("kind") and e["kind"] != half["kind"]:
        return False
    if e.get("system") and e["system"] != half["system"]:
        return False
    if e.get("core_abi") and e["core_abi"] != half["core_abi"]:
        return False
    if e.get("core"):
        if _field(e["core"], 16) != _field(half["core_raw"], 16):
            return False
    if e.get("rom_size") and e["rom_size"] != half["rom_size"]:
        return False
    if e.get("rom_crc") and e["rom_crc"] != half["rom_crc"]:
        return False
    return True


def check_bytes(data, expect=None):
    """Returns a result dict: status, half ('A'/'B'/None), seq, payload,
    halves (per-half details), notes."""
    a, b, h = scan(data)
    halves = [a, b]
    order = [1, 0] if (a["valid"] and b["valid"] and seq_newer(b["seq"], a["seq"])) else [0, 1]
    stale = False
    notes = []
    for i in order:
        x = halves[i]
        label = "AB"[i]
        if not x["valid"]:
            continue
        if not id_matches(x, expect):
            stale = True
            x["identity"] = "mismatch"
            notes.append("%s: identity differs from the expectation" % label)
            continue
        x["identity"] = "ok"
        p0 = x["off"] + HEADER
        payload = data[p0:p0 + x["len"]]
        got = crc32(payload)
        x["payload_crc_ok"] = got == x["crc"]
        if x["payload_crc_ok"]:
            return {"status": "OK", "half": label, "seq": x["seq"], "payload": payload,
                    "halves": halves, "H": h, "size": len(data), "notes": notes}
        notes.append("%s: payload crc 0x%08x != header 0x%08x" % (label, got, x["crc"]))
    return {"status": "ESTALE" if stale else "EBADMSG", "half": None, "seq": None,
            "payload": None, "halves": halves, "H": h, "size": len(data), "notes": notes}


def check_file(path, expect=None):
    try:
        with open(path, "rb") as f:
            data = f.read()
    except FileNotFoundError:
        return {"status": "ENOENT", "half": None, "seq": None, "payload": None,
                "halves": [], "H": 0, "size": 0, "notes": ["no such file"]}
    return check_bytes(data, expect)


def has_valid(data, expect=None):
    """frog_ab_has_valid() (headers only, no payload CRC)."""
    a, b, _ = scan(data)
    return any(x["valid"] and id_matches(x, expect) for x in (a, b))


def _num(s, table=None):
    if table and s.lower() in table:
        return table[s.lower()]
    return int(s, 0)


def describe(r):
    out = ["result=%s size=%d H=%d%s" % (r["status"], r["size"], r["H"],
                                         " loaded=%s seq=%d len=%d" % (r["half"], r["seq"], len(r["payload"]))
                                         if r["status"] == "OK" else "")]
    for label, x in zip("AB", r["halves"]):
        if x.get("valid"):
            out.append("  %s @0x%x valid kind=%d system=%d core=%s abi=%d seq=%d len=%d cap=%d "
                       "rom=%d/0x%08x name=%r%s%s" % (
                           label, x["off"], x["kind"], x["system"], x["core"], x["core_abi"], x["seq"],
                           x["len"], x["cap"], x["rom_size"], x["rom_crc"], x["name"],
                           "" if "payload_crc_ok" not in x else
                           (" payload=ok" if x["payload_crc_ok"] else " payload=BAD"),
                           " identity=" + x["identity"] if "identity" in x else ""))
        else:
            out.append("  %s @0x%x invalid: %s" % (label, x.get("off", 0), x.get("why", "")))
    out += ["  note: " + n for n in r["notes"]]
    return "\n".join(out)


def main(argv=None):
    ap = argparse.ArgumentParser(description="Validate a Frog2000 A/B save container (frog_ab.h).")
    ap.add_argument("file")
    ap.add_argument("--kind")
    ap.add_argument("--system")
    ap.add_argument("--core")
    ap.add_argument("--core-abi")
    ap.add_argument("--rom", help="ROM file: expect its identity")
    ap.add_argument("--rom-size")
    ap.add_argument("--rom-crc")
    ap.add_argument("--payload-out")
    ap.add_argument("--json", action="store_true")
    ap.add_argument("--quiet", action="store_true")
    try:
        a = ap.parse_args(argv)
        e = {}
        if a.kind:
            e["kind"] = _num(a.kind, KINDS)
        if a.system:
            e["system"] = _num(a.system, SYSTEMS)
        if a.core:
            e["core"] = a.core
        if a.core_abi:
            e["core_abi"] = _num(a.core_abi)
        if a.rom:
            e["rom_size"], e["rom_crc"] = rom_identity_file(a.rom)
        if a.rom_size:
            e["rom_size"] = _num(a.rom_size)
        if a.rom_crc:
            e["rom_crc"] = _num(a.rom_crc)
    except SystemExit as ex:
        return 64 if ex.code else 0
    except (ValueError, OSError) as ex:
        print("abcheck: %s" % ex, file=sys.stderr)
        return 64
    r = check_file(a.file, e or None)
    if a.payload_out and r["status"] == "OK":
        with open(a.payload_out, "wb") as f:
            f.write(r["payload"])
    if a.json:
        j = {k: v for k, v in r.items() if k != "payload"}
        j["halves"] = [{k: v for k, v in x.items() if k != "core_raw"} for x in r["halves"]]
        j["payload_len"] = len(r["payload"]) if r["payload"] is not None else None
        j["file"] = a.file
        print(json.dumps(j, sort_keys=True))
    elif not a.quiet:
        print("%s: %s" % (a.file, describe(r)))
    return EXIT[r["status"]]


if __name__ == "__main__":
    sys.exit(main())
