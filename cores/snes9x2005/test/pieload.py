#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/pieload.py IN OUT [BIAS]
Pre-relocates a mipsel o32 static PIE (the SF2000 device frogbench links:
rcrt1, --no-dynamic-linker, no self-relocation in uClibc) to load bias BIAS
(default 0x01230000) and rewrites it as ET_EXEC, so qemu-user can run the
device binary at a non-zero bias: local GOT entries += bias, global GOT
entries = symbol + bias, R_MIPS_REL32 applied the glibc ld.so way.  Used by
the verifier to execute the PIC asm 65816 core (cpu_gen_asm.c) as a PIE."""
import struct, sys

def main():
    src, dst = sys.argv[1], sys.argv[2]
    bias = int(sys.argv[3], 0) if len(sys.argv) > 3 else 0x01230000
    b = bytearray(open(src, 'rb').read())
    assert b[:4] == b'\x7fELF' and b[4] == 1 and b[5] == 1
    e_type, = struct.unpack_from('<H', b, 16)
    assert e_type == 3, 'not ET_DYN'
    e_entry, e_phoff = struct.unpack_from('<II', b, 24)
    e_phentsize, e_phnum = struct.unpack_from('<HH', b, 42)
    loads, dyn = [], None
    for i in range(e_phnum):
        o = e_phoff + i * e_phentsize
        p_type, p_off, p_va, p_pa, p_fs, p_ms, p_fl, p_al = struct.unpack_from('<8I', b, o)
        if p_type == 1:
            loads.append((o, p_off, p_va, p_fs))
        elif p_type == 2:
            dyn = (p_off, p_fs)
    def off(va):
        for _, po, pv, fs in loads:
            if pv <= va < pv + fs:
                return po + va - pv
        raise ValueError('va %#x not in file' % va)
    def rd(va):
        return struct.unpack_from('<I', b, off(va))[0]
    def wr(va, v):
        struct.pack_into('<I', b, off(va), v & 0xffffffff)
    d = {}
    for i in range(0, dyn[1], 8):
        tag, val = struct.unpack_from('<iI', b, dyn[0] + i)
        if tag == 0:
            break
        d[tag] = val
    REL, RELSZ, SYMTAB, PLTGOT = 17, 18, 6, 3
    LGOTNO, SYMTABNO, GOTSYM = 0x7000000a, 0x70000011, 0x70000013
    got, lgot, gotsym, nsym = d[PLTGOT], d[LGOTNO], d[GOTSYM], d[SYMTABNO]
    def sym(i):
        name, value, size, info, other, shndx = struct.unpack_from('<IIIBBH', b, off(d[SYMTAB] + 16 * i))
        return value, shndx
    # local GOT (GOT[0] lazy resolver, GOT[1] module pointer when its MSB is set)
    start = 2 if rd(got + 4) & 0x80000000 else 1
    for i in range(start, lgot):
        wr(got + 4 * i, rd(got + 4 * i) + bias)
    for i in range(gotsym, nsym):
        v, sh = sym(i)
        wr(got + 4 * (lgot + i - gotsym), (v + bias) if sh != 0 else 0)
    n = 0
    for o in range(d[REL], d[REL] + d.get(RELSZ, 0), 8):
        r_off, r_info = struct.unpack_from('<II', b, off(o))
        t, si = r_info & 0xff, r_info >> 8
        if t == 0:
            continue
        assert t == 3, 'reloc type %d' % t
        v = rd(r_off)
        if si == 0:
            v += bias
        elif si < gotsym:
            sv, sh = sym(si)
            v += sv + bias
        else:
            v += rd(got + 4 * (lgot + si - gotsym))
        wr(r_off, v)
        n += 1
    for o, po, pv, fs in loads:
        struct.pack_into('<II', b, o + 8, pv + bias, pv + bias)
    struct.pack_into('<H', b, 16, 2)
    struct.pack_into('<I', b, 24, e_entry + bias)
    open(dst, 'wb').write(b)
    print('%s: bias %#x, %d local GOT, %d global GOT, %d REL32' % (dst, bias, lgot - start, nsym - gotsym, n))

main()
