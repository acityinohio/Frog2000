#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/speedhack.py OUT.sfc

Integration verifier's targeted ROM, gen/speedhack in genroms.sh (so the
generated-ROM hash and lockstep gates run it): the SNESAdvance speed-hack
opcodes Snes9x 2005 patches into Super Mario World, Yoshi's Island and Super Mario
All-Stars + World (memmap.c): $42 xx (ForceShutdown, then BPL/BMI/BVC/BVS/
BCC/BCS/BNE/BEQ backwards, or nothing for the other high nibbles) and
$DB xx (ForceShutdown, then BNE/BEQ -64..+63).  No gate ROM idles in them
(fuzzrom.py/cputorture.py never emit them; only PeterLemon's CPUMSC runs a
$DB once).  32 KiB LoROM, no copyrighted content.

Each test case is an idle loop "body ; $42/$DB xx" that waits until the NMI
handler changes the polled byte after a few frames, in 8- and 16-bit A,
with and without a V-timer IRQ (CLI), with the polled byte read through
$2140 (an APU port: SPC700 sync point) or WRAM.  Forward $DB branches and
the no-branch $42 forms run between the loops.  The NMI handler writes a
checksum of the interrupted PCs/registers to CGRAM colour 0 (the only
colour shown) and the frame counter to $2140, so the frame hash sees the
exact interrupted instruction and the SPC700 is woken every frame.

Only for the core in this directory: on a console $DB stops the processor
(test/strict/strict.txt).
"""
import sys

ROM = bytearray(b'\xff' * 0x8000)
code = bytearray()
labels, fix = {}, []


def here():
    return 0x8000 + len(code)


def emit(*bs):
    for b in bs:
        if isinstance(b, (list, bytes, bytearray)):
            code.extend(b)
        else:
            code.append(b & 0xff)


def lab(n):
    labels[n] = here()


def rel8(op, n):
    emit(op, 0); fix.append((len(code) - 1, n, 'r8'))


def abs16(op, n):
    emit(op, 0, 0); fix.append((len(code) - 2, n, 'a16'))


def w16(v):
    return [v & 0xff, (v >> 8) & 0xff]


POLL, FRM, CHK, TGT, IRQC, PASS, TMP = 0x10, 0x12, 0x14, 0x16, 0x18, 0x1A, 0x1C
EXITV = 0x1E   # value NMI stores into POLL when FRM reaches TGT

# ---------------------------------------------------------------- reset
lab('reset')
emit(0x78, 0x18, 0xFB)                    # SEI CLC XCE
emit(0xC2, 0x38)                          # REP #$38 (16-bit, binary)
emit(0xA2, w16(0x1FFF), 0x9A)             # LDX #$1FFF TXS
emit(0xA9, w16(0), 0x5B)                  # LDA #0 TCD
emit(0xA2, w16(0x00FE))                   # LDX #$FE
lab('clr'); emit(0x74, 0x00, 0xCA, 0xCA); rel8(0x10, 'clr')   # STZ 0,X DEX DEX BPL
emit(0xE2, 0x20)                          # SEP #$20
emit(0xA9, 0x00, 0x48, 0xAB)              # LDA #0 PHA PLB
emit(0xA9, 0x80, 0x8D, w16(0x2100))       # forced blank
emit(0x9C, w16(0x2121), 0x9C, w16(0x2122), 0x9C, w16(0x2122))
emit(0xA9, 0x0F, 0x8D, w16(0x2100))       # display on (backdrop only)
emit(0xA9, 0x81, 0x8D, w16(0x4200))       # NMI + auto-joypad
lab('pass')
emit(0xE6, PASS)                          # INC PASS

CASES = []


def case(name, body, br, init, exitv, m16=False, irq=False, frames=2):
    CASES.append((name, body, br, init, exitv, m16, irq, frames))


# body bytes, branch opcode bytes (offset nibble filled in), initial POLL, exit POLL
for irq in (False, True):
    for m16 in (False, True):
        for port in (False, True):
            rd = [0xAD, 0x40, 0x21] if port else [0xA5, POLL]   # LDA $2140 / LDA POLL
            # with the port the value is the SPC700's: it does not change, so
            # those loops only use exits the IPL's port byte satisfies quickly
            # (BNE/BEQ variants exit through the POLL test after the loop).
            if not port:
                case('bpl', rd, ('42', 0x10), 0x00, 0x80, m16, irq)
                case('bmi', rd, ('42', 0x30), 0x80, 0x00, m16, irq)
                case('bne42', rd, ('42', 0xD0), 0x55, 0x00, m16, irq)
                case('beq42', rd, ('42', 0xF0), 0x00, 0x01, m16, irq)
                case('bvc', [0x24, POLL], ('42', 0x50), 0x00, 0x40, m16, irq)
                case('bvs', [0x24, POLL], ('42', 0x70), 0x40, 0x00, m16, irq)
                case('bcc', rd + [0x4A], ('42', 0x90), 0x00, 0x01, m16, irq)
                case('bcs', rd + [0x4A], ('42', 0xB0), 0x01, 0x00, m16, irq)
                case('dbbne', rd, ('DB', 0x00), 0x33, 0x00, m16, irq, 3)
                case('dbbeq', rd, ('DB', 0x80), 0x00, 0x02, m16, irq, 3)
                # longer body: work + poll (WRAM counter, then the test)
                case('work', [0xE6, TMP, 0xA5, TMP, 0x45, POLL, 0xA5, POLL], ('42', 0xF0), 0x00, 0x04, m16, irq)
            else:
                # port read, then the real test on POLL: "LDA $2140 ; LDA POLL ; $42/$DB"
                case('pbeq', rd + [0xA5, POLL], ('42', 0xF0), 0x00, 0x08, m16, irq)
                case('pdb', rd + [0xA5, POLL], ('DB', 0x80), 0x00, 0x10, m16, irq)

for i, (name, body, (kind, hi), init, exitv, m16, irq, frames) in enumerate(CASES):
    emit(0xE2, 0x20)                                  # SEP #$20
    emit(0xA9, init, 0x85, POLL, 0x85, POLL + 1)      # POLL = POLL+1 = init (same flags in 16-bit A)
    emit(0xA9, exitv, 0x85, EXITV)
    emit(0xA5, FRM, 0x18, 0x69, frames, 0x85, TGT)    # TGT = FRM + frames
    if irq:
        emit(0xA9, 40 + 13 * (i % 9), 0x8D, w16(0x4209), 0x9C, w16(0x420A))   # VTIME
        emit(0xA9, 0xA1, 0x8D, w16(0x4200), 0x58)     # NMI + V-IRQ + joypad, CLI
    if m16:
        emit(0xC2, 0x20)
    # the no-branch $42 forms and forward $DB branches first
    emit(0x42, 0x00, 0x42, 0x20 | (i & 0xF), 0x42, 0x40, 0x42, 0x60, 0x42, 0xA0, 0x42, 0xC0, 0x42, 0xE0)
    emit(0xA5, POLL, 0xDB, 0x02, 0xEA, 0xEA)          # LDA POLL ; DB BNE +2 ; NOP NOP
    emit(0xA5, POLL, 0xDB, 0x82, 0xEA, 0xEA)          # LDA POLL ; DB BEQ +2 ; NOP NOP
    start = here()
    emit(body)
    off = -(len(body) + 2)
    if kind == '42':
        assert -16 <= off < 0
        emit(0x42, hi | (off & 0xF))
    else:
        assert -64 <= off < 0
        emit(0xDB, hi | (off & 0x7F))
    # loop exits: fold A and P into the checksum
    emit(0x08, 0xE2, 0x20, 0x68, 0x45, CHK, 0x85, CHK)     # PHP SEP #$20 PLA EOR CHK STA CHK
    emit(0xE2, 0x30, 0x78)                                 # SEP #$30 SEI
    emit(0xA9, 0x81, 0x8D, w16(0x4200))                    # IRQ off
    emit(0xC2, 0x10)                                       # REP #$10

emit(0x4C); fix.append((len(code), 'pass', 'a16')); emit(0, 0)   # JMP pass

# ---------------------------------------------------------------- NMI (native)
lab('nmi')
emit(0xC2, 0x30, 0x48, 0xDA, 0x5A, 0x0B)                 # REP #$30 PHA PHX PHY PHD
emit(0xA9, w16(0), 0x5B)                                 # D = 0
emit(0xE2, 0x20, 0xAD, w16(0x4210))                      # SEP #$20 ; LDA $4210
emit(0xE6, FRM, 0xA5, FRM, 0x29, 0x7F, 0x8D, w16(0x2140))  # INC FRM ; port 0 = FRM & $7F
emit(0xC5, TGT); rel8(0xD0, 'nmi_nt')                    # CMP TGT ; BNE
emit(0xA5, EXITV, 0x85, POLL, 0x85, POLL + 1)            # POLL = POLL+1 = EXITV
lab('nmi_nt')
emit(0xC2, 0x20)
emit(0xA3, 10, 0x45, CHK, 0x0A, 0x63, 8, 0x85, CHK)      # LDA 10,S (PC) EOR CHK ASL ADC 8,S (P|PCl) STA CHK
emit(0xA3, 7, 0x45, CHK, 0x85, CHK)                      # mix A/X area
emit(0xE2, 0x20, 0x9C, w16(0x2121), 0xA5, CHK, 0x8D, w16(0x2122), 0xA5, CHK + 1, 0x29, 0x7F, 0x8D, w16(0x2122))
emit(0xC2, 0x30, 0x2B, 0x7A, 0xFA, 0x68, 0x40)           # PLD PLY PLX PLA RTI

# ---------------------------------------------------------------- IRQ (native)
lab('irq')
emit(0xC2, 0x30, 0x48, 0x0B, 0xA9, w16(0), 0x5B)         # REP #$30 PHA PHD ; D = 0
emit(0xE2, 0x20, 0xAD, w16(0x4211), 0xE6, IRQC)          # ack ; INC IRQC
emit(0xC2, 0x20, 0xA3, 6, 0x45, CHK, 0x18, 0x65, IRQC, 0x85, CHK)   # mix interrupted PC
emit(0xC2, 0x30, 0x2B, 0x68, 0x40)                       # PLD PLA RTI
lab('rti')
emit(0x40)

for off, n, kind in fix:
    t = labels[n]
    if kind == 'r8':
        d = t - (0x8000 + off + 1)
        assert -128 <= d < 128, (n, d)
        code[off] = d & 0xff
    else:
        code[off:off + 2] = bytes(w16(t))
assert len(code) < 0x7FB0, len(code)
ROM[:len(code)] = code
h = 0x7FC0
ROM[h:h + 21] = b'FROGVFY SPEEDHACK    '
ROM[h + 0x15] = 0x20; ROM[h + 0x16] = 0; ROM[h + 0x17] = 0x05; ROM[h + 0x18] = 0
ROM[h + 0x19] = 1; ROM[h + 0x1A] = 0; ROM[h + 0x1B] = 0
vec = {0xFFE4: labels['rti'], 0xFFE6: labels['rti'], 0xFFE8: labels['rti'], 0xFFEA: labels['nmi'],
       0xFFEE: labels['irq'], 0xFFF4: labels['rti'], 0xFFF8: labels['rti'], 0xFFFA: labels['rti'],
       0xFFFC: labels['reset'], 0xFFFE: labels['rti']}
for a, v in vec.items():
    ROM[a - 0x8000:a - 0x8000 + 2] = bytes(w16(v))
ROM[h + 0x1C:h + 0x20] = b'\x00\x00\xff\xff'
s = sum(ROM) & 0xffff
ROM[h + 0x1C:h + 0x20] = bytes(w16(s ^ 0xffff) + w16(s))
open(sys.argv[1], 'wb').write(ROM)
print('%s: %d cases, %d bytes of code' % (sys.argv[1], len(CASES), len(code)))
