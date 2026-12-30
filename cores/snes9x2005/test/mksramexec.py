# SPDX-License-Identifier: MIT
"""mksramexec.py OUT.sfc

Verifier's save-state test ROM (128 KiB HiROM, 8 KiB SRAM, no copyrighted
content): the 65816 copies a small loop into HiROM SRAM ($30:6000) and runs
it from there for ever.  While the CPU executes from the $30-$3F:$6000-$7FFF
SRAM window, Snes9x keeps CPU.PCBase = Memory.SRAM - 0x6000, a pointer
*below* the SRAM buffer.  The loop counts in WRAM $0010-$0013 and shows the
count as the fixed colour (a grey backdrop), so a wrong PC after a load shows
up in the video and RAM hashes.
"""
import sys


def build():
    rom = bytearray(0x20000)
    loop = bytes([
        0xEE, 0x10, 0x00,        # L: INC $0010
        0xAD, 0x10, 0x00,        #    LDA $0010
        0x4D, 0x11, 0x00,        #    EOR $0011
        0x0A,                    #    ASL A
        0x6D, 0x12, 0x00,        #    ADC $0012
        0x8D, 0x11, 0x00,        #    STA $0011
        0xEE, 0x12, 0x00,        #    INC $0012
        0x09, 0xE0,              #    ORA #$E0
        0x8D, 0x32, 0x21,        #    STA $2132
    ]) + bytes([0xEA] * 6000) + bytes([  # NOP sled: most frame boundaries
        0x4C, 0x00, 0x60,        #    JMP $6000 (L)       and NMIs land in it
    ])
    loop = bytearray(loop)
    code = bytearray([
        0x78, 0x18, 0xFB,              # SEI ; CLC ; XCE
        0xC2, 0x38,                    # REP #$38
        0xA9, 0x00, 0x00, 0x5B,        # LDA #0 ; TCD
        0xA2, 0xFF, 0x1F, 0x9A,        # LDX #$1FFF ; TXS
        0xE2, 0x20,                    # SEP #$20 (8-bit A, 16-bit X/Y)
        0xA9, 0x8F, 0x8D, 0x00, 0x21,  # LDA #$8F ; STA $2100
        0x9C, 0x00, 0x42,              # STZ $4200
        0x9C, 0x05, 0x21, 0x9C, 0x2C, 0x21, 0x9C, 0x2D, 0x21, 0x9C, 0x30, 0x21,   # STZ $2105, $212C, $212D, $2130: no layer
        0x9C, 0x33, 0x21, 0x9C, 0x21, 0x21, 0x9C, 0x22, 0x21, 0x9C, 0x22, 0x21,   # STZ $2133, $2121, $2122 twice: colour 0 black
        0xA9, 0x20, 0x8D, 0x31, 0x21,  # LDA #$20 ; STA $2131: plus the fixed colour
        0xA2, 0x03, 0x00, 0x74, 0x10, 0xCA, 0x10, 0xFB,   # LDX #3 ; STZ $10,X ; DEX ; BPL
        0xA2, 0x00, 0x00,              # LDX #0
        # copy: LDA $C0:LOOP,X ; STA $30:6000,X ; INX ; CPX #len ; BNE copy
        0xBF, 0x00, 0x20, 0xC0,
        0x9F, 0x00, 0x60, 0x30,
        0xE8,
        0xE0, len(loop) & 0xff, len(loop) >> 8,
        0xD0, (-(4 + 4 + 1 + 3 + 2)) & 0xff,
        0xA9, 0x0F, 0x8D, 0x00, 0x21,  # LDA #$0F ; STA $2100 (screen on)
        0xA9, 0x80, 0x8D, 0x00, 0x42,  # LDA #$80 ; STA $4200 (NMI on)
        0x5C, 0x00, 0x60, 0x30,        # JML $30:6000
    ])
    rom[0xC000:0xC000 + len(code)] = code   # $00:C000 ($8000-$BFFF stay zero: BRK)
    rom[0x2000:0x2000 + len(loop)] = loop   # $C0:2000 ($00-$3F:$8000-$BFFF stay zero)
    h = 0xFFC0
    rom[h:h + 21] = b'VF SRAM EXEC'.ljust(21)
    rom[h + 0x15] = 0x21       # HiROM, SlowROM
    rom[h + 0x16] = 0x02       # ROM + RAM + battery
    rom[h + 0x17] = 0x07       # 128 KiB
    rom[h + 0x18] = 0x03       # 8 KiB SRAM
    rom[h + 0x19] = 0x01
    rom[h + 0x1A] = 0x33
    rom[h + 0x1B] = 0x00
    rom[0xFFFC], rom[0xFFFD] = 0x00, 0xC0   # reset -> $00:C000
    rom[0xC100] = 0x40                      # NMI handler: RTI
    rom[0xFFEA], rom[0xFFEB] = 0x00, 0xC1   # native NMI -> $00:C100
    rom[h + 0x1C:h + 0x20] = b'\xff\xff\x00\x00'
    s = sum(rom) & 0xffff
    rom[h + 0x1E], rom[h + 0x1F] = s & 0xff, s >> 8
    c = s ^ 0xffff
    rom[h + 0x1C], rom[h + 0x1D] = c & 0xff, c >> 8
    return bytes(rom)


if __name__ == '__main__':
    open(sys.argv[1], 'wb').write(build())
