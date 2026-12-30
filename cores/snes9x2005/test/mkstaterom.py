# SPDX-License-Identifier: MIT
"""mkstaterom.py dsp1state|dsp1raster|gsustate|gsuslice|gsuprefix|gsustale|spckeyon OUT.sfc

Generates the save-state test ROMs of test/determinism.sh (128 KiB LoROM,
no copyrighted content).  All run a continuous main loop, so the frame
boundary (the save point) falls at an arbitrary place in it, and make their
RAM and the backdrop depend on all earlier results, so a lost piece of state
shows up in the RAM hash, the video hash or both.  The backdrop is colour 0
(black) plus the fixed colour of $2132, which may be written at any time;
picture memory may not be, while the picture is on.

All but dsp1raster and gsustale do only what the public descriptions allow
(test/strict/strict.sh checks it), so any core that follows them can run them.

dsp1state  ROM type 0x03 (DSP-1; LoROM <= 1 MiB without RAM: data register
           at $30:8000, status at $30:C000).  Waits for bit 7 of the status
           before every command and every word.  Sets attitude matrices A, B,
           C (commands 01/11/21) and the projection parameters (02) once at
           start and again every 64 / 128 iterations with new angles; every
           iteration runs objective -> subjective rotations through A, B and
           C (0D/1D/2D) and a projection (06), whose results depend on the
           matrices and the projection that the chip keeps between commands.
           The results are summed into WRAM $00-$05, stored in a WRAM ring
           at $7E:1000 and shown as the backdrop.
dsp1raster ONLY FOR THE CORE IN THIS DIRECTORY: dsp1state, and every iteration
           also asks for the matrices of eight lines of the picture with
           the raster command (0A).  Nothing that is public says how the
           lines follow each other, or what ends them; this core gives
           line after line until it has read a whole line of words.
gsustate   ROM type 0x13 (Super FX).  The 65816 starts one short job per
           iteration, from a routine in work RAM (go): while the chip has
           the cartridge's ROM and RAM the 65816 sees neither.  The chip
           sets its bank registers itself, and every job says how it plots
           (CMODE, COLOR).  The jobs, by the counter's lowest two bits:
             0, 2  eight dots at (R1, R2) with the colour R3 and the plot
                   options R5, which the 65816 changes every 64 and every
                   128 iterations only: they stay in the chip's registers;
             1     LDW (R4), then SBK: R0 goes back to where LDW read;
             3     from the code cache: a counter in GSU RAM.
           Every job ends with INC R9 ; SM ($0000),R9 (R9 counts jobs).
           Between two jobs the 65816 has the cartridge's RAM back, and
           waits a little in a loop that lies there ($00:7000).
           GSU RAM: $0000 R9, $0100 cache-job counter, $0200-$023F SBK
           targets, $1000 the loop of the 65816, $8000-$BFFF the screen (SCBR=$20, 4bpp, 128 high).  The
           backdrop is $0000 ^ $0100 ^ $0200; a ring at $7E:1000 keeps R9.
gsuslice   gsustate with the title DIRT RACER, which makes Snes9x run the GSU
           in 350-instruction slices (Settings.WinterGold), no pause between
           the jobs, and two long ones, about 3000 instructions each: a plot
           job of eight rows of 128 dots, every job in another colour, and
           an SBK job with a pause between LDW and SBK.  So nearly every
           frame ends in the middle of a job, and the state also has to
           carry the pipe (the next opcode), COLR, POR, the address for SBK
           and the loop state.  R9 takes up one dot of every row and the
           word that SBK wrote: what a state loses there stays to be seen.
gsuprefix  Super FX, DIRT RACER timing (350-instruction slices), for the
           state the GSU keeps *between two instructions*: a long job of
           FROM/TO/WITH-prefixed arithmetic (19 instructions per loop pass,
           11 of the 19 boundaries fall after a prefix), so a frame that
           ends inside a job usually ends between a prefix and its
           operation, and a lost Sreg/Dreg (or ALT flag) changes R1-R4,
           which accumulate across jobs and are stored to GSU RAM and shown
           as the backdrop.
gsustale   ONLY FOR THE CORE IN THIS DIRECTORY, not for another one: a real
           console would not run it.  What Snes9x keeps between two GSU jobs
           though nothing may depend on it, and what a state of this core
           has to carry all the same:
             - COLR (COLOR every 64 iterations) used by later PLOT jobs;
               CMODE runs every 128 iterations too, but Snes9x's STOP clears
               POR (and the pipe), so POR only matters inside a job;
             - vLastRamAdr: SBK (every 4th iteration) stores R0 at the RAM
               address of the last RAM access of an earlier job: LDW (R4)
               (every 32 iterations) or the cache job's SM ($0100);
             - the cache flag: CACHE runs once at start (CBR = $9100); every
               4th iteration starts the GSU at PBR=$60, R15=$9200, where the
               chip has no memory and which Snes9x only runs when the cache
               is active;
             - the program bank: Snes9x checks a new job's start address
               against the PBR of the previous one, so after the PBR=$60 job
               the next one must start in the cache ($9100, PBR 0);
             - the pipe: every job ends with STOP ; INC R10, and Snes9x runs
               the byte prefetched after STOP (INC R10) first when the GSU
               next starts; the SBK job stores R10 at $0300.
           The 65816 goes on in ROM while the chip has it, and writes the
           bank register $303C, which is the chip's own.  GSU RAM as above,
           and $0300 R10 (pipe count).
spckeyon   LoROM, no chip.  The 65816 uploads an SPC700 program through
           the IPL protocol and then shows the SPC700's loop counter
           (port 0) as the backdrop.  The SPC700 loops: KOFF=1, KON=1 (the
           key-on is deferred while KOFF is set: Snes9x keeps it in
           S9xSetAPUDSP's KeyOn mask), wait ~3.5 frames, write EVOL (folds
           KeyOn into KeyOnPrev), wait, KOFF=0 (KeyOnPrev keys voice 0 on:
           a looped square wave), wait, counter++.  Most save points fall in
           one of the waits, so a state that loses KeyOn or KeyOnPrev
           loses the next note (audio hash).
"""
import sys


class Asm:
    def __init__(self, org):
        self.org, self.b, self.lab, self.fix = org, bytearray(), {}, []

    def pc(self):
        return self.org + len(self.b)

    def L(self, name):
        self.lab[name] = self.pc()

    def __call__(self, *bs):
        for x in bs:
            if isinstance(x, str):          # label reference, filled later
                self.fix.append((len(self.b), x))
                self.b += b'\0\0'
            else:
                self.b.append(x & 0xff)

    def rel(self, op, name):                # 8-bit relative branch
        self.b.append(op)
        self.fix.append((len(self.b), 'rel:' + name))
        self.b.append(0)

    def done(self):
        for at, name in self.fix:
            if name.startswith('rel:'):
                d = self.lab[name[4:]] - (self.org + at + 1)
                assert -128 <= d < 128, name
                self.b[at] = d & 0xff
            else:
                a = self.lab[name]
                self.b[at], self.b[at + 1] = a & 0xff, (a >> 8) & 0xff
        return bytes(self.b)


def w16(v):
    return (v & 0xff, (v >> 8) & 0xff)


def header(rom, name, romtype):
    rom[0x7FC0:0x7FD5] = name.ljust(21)[:21].encode()
    rom[0x7FD5] = 0x20                      # LoROM, SlowROM
    rom[0x7FD6] = romtype
    rom[0x7FD7] = 0x07                      # 128 KiB
    rom[0x7FD8] = 0x00
    rom[0x7FD9] = 0x01
    rom[0x7FDA] = 0x33
    rom[0x7FDB] = 0x00
    rom[0x7FFC] = 0x00; rom[0x7FFD] = 0x80  # reset
    rom[0x7FEA] = 0x00; rom[0x7FEB] = 0x80  # native NMI (unused)
    rom[0x7FDC:0x7FE0] = b'\xff\xff\x00\x00'
    s = sum(rom) & 0xffff
    rom[0x7FDE], rom[0x7FDF] = s & 0xff, s >> 8
    c = s ^ 0xffff
    rom[0x7FDC], rom[0x7FDD] = c & 0xff, c >> 8


def prologue(a):
    a(0x78, 0x18, 0xFB)                     # SEI ; CLC ; XCE
    a(0xC2, 0x38)                           # REP #$38 (16-bit A/X/Y, binary)
    a(0xA9, 0, 0, 0x5B)                     # LDA #0 ; TCD
    a(0xA2, 0xFF, 0x1F, 0x9A)               # LDX #$1FFF ; TXS
    a(0xE2, 0x20)                           # SEP #$20 (8-bit A)
    a(0xA9, 0x8F, 0x8D, 0x00, 0x21)         # LDA #$8F ; STA $2100 (forced blank)
    a(0x9C, 0x00, 0x42)                     # STZ $4200
    # the picture: no layer, colour 0 (black) plus the fixed colour
    for reg in (0x05, 0x06, 0x21, 0x22, 0x22, 0x23, 0x24, 0x25, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x33):
        a(0x9C, reg, 0x21)                  # STZ $21xx
    a(0xA9, 0x20, 0x8D, 0x31, 0x21, 0xA9, 0xE0, 0x8D, 0x32, 0x21)   # LDA #$20 ; STA $2131 ; LDA #$E0 ; STA $2132


def show(a):
    a(0xA9, 0x0F, 0x8D, 0x00, 0x21)         # LDA #$0F ; STA $2100


def colour(a):
    """JSR colour with 16-bit A: A (15 bits) is the backdrop.  Returns with 8-bit A; uses $12-$13."""
    a.L('colour')
    a(0x85, 0x12, 0xE2, 0x20)                                       # STA $12 ; SEP #$20
    a(0x29, 0x1F, 0x09, 0x20, 0x8D, 0x32, 0x21)                     # red: AND #$1F ; ORA #$20 ; STA $2132
    a(0xC2, 0x20, 0xA5, 0x12, 0x0A, 0x0A, 0x0A, 0xE2, 0x20, 0xEB)   # green: REP #$20 ; LDA $12 ; ASL x 3 ; SEP #$20 ; XBA
    a(0x29, 0x1F, 0x09, 0x40, 0x8D, 0x32, 0x21)
    a(0xA5, 0x13, 0x4A, 0x4A, 0x29, 0x1F, 0x09, 0x80, 0x8D, 0x32, 0x21, 0x60)   # blue: LDA $13 ; LSR x 2 ; ...


def wram(a, name, code, at):
    """Copies code (from the ROM, 8-bit A) to work RAM."""
    a(0xA2, *w16(len(code) - 1))            # LDX #len-1
    a.L(name + '_cp'); a(0xBD, name, 0x9D, *w16(at), 0xCA); a.rel(0x10, name + '_cp')   # LDA name,X ; STA at,X ; DEX ; BPL


# go: X = address, 8-bit A: the GSU gets the cartridge's ROM and RAM and
# starts; this waits for its end and takes both back.  Meanwhile the 65816
# sees neither, so it runs in work RAM (JSR GO).
GO, GSU_OFF = 0x0300, 0x01                  # SCMR without RON and RAN: 4bpp, 128 high
GO_CODE = bytes([
    0xA9, GSU_OFF | 0x18, 0x8D, 0x3A, 0x30, # LDA #SCMR+RON+RAN ; STA $303A
    0x8E, 0x1E, 0x30,                       # STX $301E (its second byte starts the GSU)
    0xAD, 0x30, 0x30, 0x29, 0x20, 0xD0, 0xF9,   # wt: LDA $3030 ; AND #$20 ; BNE wt
    0xA9, GSU_OFF, 0x8D, 0x3A, 0x30,        # LDA #SCMR ; STA $303A
    0x60])                                  # RTS


def gsu_on(a, ram):
    """PBR 0, SCBR $20 ($8000), CLSR 0, CFGR IRQ masked, SCMR 4bpp|128; go in work RAM; clears the GSU RAM areas."""
    a(0x9C, 0x34, 0x30, 0xA9, 0x20, 0x8D, 0x38, 0x30, 0x9C, 0x39, 0x30)
    a(0xA9, 0x80, 0x8D, 0x37, 0x30, 0xA9, GSU_OFF, 0x8D, 0x3A, 0x30)
    wram(a, 'go', GO_CODE, GO)
    a(0xC2, 0x20, 0xA9, 0, 0)
    for i, (at, n) in enumerate(ram):
        a(0xA2, *w16(n - 2))                # LDX #n-2 ; l: STA $70:at,X ; DEX ; DEX ; BPL l
        a.L('clr%d' % i); a(0x9F, *w16(at), 0x70, 0xCA, 0xCA); a.rel(0x10, 'clr%d' % i)
    a(0x64, 0x00, 0xE2, 0x20)               # cnt = 0


def dsp1state(raster=False):
    DR = (0x00, 0x80, 0x30)                 # $30:8000
    a = Asm(0x8000)
    prologue(a)
    a(0xC2, 0x20)                           # REP #$20
    for d in (0, 2, 4, 6):
        a(0x64, d)                          # STZ dp (16-bit)
    a(0xE2, 0x20)
    show(a)
    a(0x20, 'setmat', 0x20, 'setproj')
    a.L('loop')
    a(0xC2, 0x20, 0xE6, 0x00)               # REP #$20 ; INC $00 (iteration counter)
    a(0xA5, 0x00, 0x29, *w16(0x3F))         # LDA $00 ; AND #$3F
    a.rel(0xD0, 'nomat')
    a(0xE2, 0x20, 0x20, 'setmat', 0xC2, 0x20)
    a.L('nomat')
    a(0xA5, 0x00, 0x29, *w16(0x7F), 0xC9, *w16(0x20))   # (cnt & $7F) == $20
    a.rel(0xD0, 'noproj')
    a(0xE2, 0x20, 0x20, 'setproj', 0xC2, 0x20)
    a.L('noproj')
    a(0xE2, 0x20)
    for cmd in (0x0D, 0x1D, 0x2D):          # rotate through A, B, C
        a(0xA9, cmd, 0x20, 'cmd')
        a(0xC2, 0x20, 0xA5, 0x00, 0x09, 1, 0, 0x85, 0x10, 0xE2, 0x20, 0x20, 'send')   # X = cnt | 1
        a(0xC2, 0x20, 0xA5, 0x02, 0x85, 0x10, 0xE2, 0x20, 0x20, 'send')               # Y = sum
        a(0xC2, 0x20, 0xA5, 0x00, 0x0A, 0x0A, 0x85, 0x10, 0xE2, 0x20, 0x20, 'send')   # Z = cnt * 4
        a(0x20, 'recv', 0x20, 'recv', 0x20, 'recv')
    a(0xA9, 0x06, 0x20, 'cmd')              # project
    a(0xC2, 0x20, 0xA5, 0x04, 0x09, 1, 0, 0x85, 0x10, 0xE2, 0x20, 0x20, 'send')
    a(0xC2, 0x20, 0xA5, 0x00, 0x85, 0x10, 0xE2, 0x20, 0x20, 'send')
    a(0xC2, 0x20, 0xA9, 0x00, 0x04, 0x85, 0x10, 0xE2, 0x20, 0x20, 'send')
    a(0x20, 'recv', 0x20, 'recv', 0x20, 'recv')
    if raster:                              # the matrices of eight lines from line cnt & $3F on; four words end it
        a(0xA9, 0x0A, 0x20, 'cmd')
        a(0xC2, 0x20, 0xA5, 0x00, 0x29, *w16(0x3F), 0x85, 0x10, 0xE2, 0x20, 0x20, 'send')
        a(0xA0, 0x20, 0x00)                 # LDY #32
        a.L('words'); a(0x20, 'recv', 0x88); a.rel(0xD0, 'words')
        a(0xC2, 0x20, 0xA9, 0x80, 0x80, 0x85, 0x10, 0xE2, 0x20)
        a(*(0x20, 'send') * 4)
    # backdrop colour = sum; WRAM ring $1000 + (cnt & $FF) * 2 = sum
    a(0xC2, 0x20, 0xA5, 0x02, 0x20, 'colour')
    a(0xC2, 0x30, 0xA5, 0x00, 0x29, 0xFF, 0x00, 0x0A, 0xAA, 0xA5, 0x02, 0x9D, 0x00, 0x10, 0xE2, 0x20)
    a(0xA0, 0x40, 0x00)                     # LDY #$40 ; delay
    a.L('dly'); a(0x88); a.rel(0xD0, 'dly')
    a(0x4C, 'loop')
    colour(a)
    # cmd: A -> DR; send: word $10 -> DR (low, high); each waits until bit 7
    # of the status says that the chip has taken the last one or has the
    # next one ready
    a.L('cmd'); a(0x85, 0x10, 0x20, 'ready', 0xA5, 0x10, 0x8F, *DR, 0x60)
    a.L('ready'); a(0xAF, 0x00, 0xC0, 0x30); a.rel(0x10, 'ready'); a(0x60)   # LDA $30C000 ; BPL ready ; RTS
    a.L('send'); a(0x20, 'ready', 0xA5, 0x10, 0x8F, *DR, 0xA5, 0x11, 0x8F, *DR, 0x60)
    # recv: word from DR -> $10; sum += word; $04 = ($04 ^ word) rotated
    a.L('recv'); a(0x20, 'ready', 0xAF, *DR, 0x85, 0x10, 0xAF, *DR, 0x85, 0x11)
    a(0xC2, 0x20, 0xA5, 0x02, 0x18, 0x65, 0x10, 0x85, 0x02)
    a(0xA5, 0x04, 0x45, 0x10, 0x0A, 0x69, 0, 0, 0x85, 0x04, 0xE2, 0x20, 0x60)
    # setmat: matrices A, B, C from the counter (angles move every call)
    a.L('setmat')
    for cmd, k in ((0x01, 0x0100), (0x11, 0x0300), (0x21, 0x0700)):
        a(0xA9, cmd, 0x20, 'cmd')
        a(0xC2, 0x20, 0xA9, *w16(0x3FFF), 0x85, 0x10, 0xE2, 0x20, 0x20, 'send')                # m
        for sh in (0, 1, 2):                                                                  # Zr, Yr, Xr
            a(0xC2, 0x20, 0xA5, 0x00)
            a(*([0x0A] * (sh + 3)))
            a(0x69, *w16(k * (sh + 1)), 0x85, 0x10, 0xE2, 0x20, 0x20, 'send')
    a(0x60)
    # setproj: projection parameters FX FY FZ LFE LES AAS AZS
    a.L('setproj')
    a(0xA9, 0x02, 0x20, 'cmd')
    for v in (0x0101, 0x0040, -0x0100, 0x0100, 0x0080):
        a(0xC2, 0x20, 0xA9, *w16(v), 0x85, 0x10, 0xE2, 0x20, 0x20, 'send')
    for k in (0x0800, 0x0400):              # AAS, AZS from the counter
        a(0xC2, 0x20, 0xA5, 0x00, 0x0A, 0x0A, 0x0A, 0x0A, 0x69, *w16(k), 0x85, 0x10, 0xE2, 0x20, 0x20, 'send')
    a(0x20, 'recv', 0x20, 'recv', 0x20, 'recv', 0x20, 'recv', 0x60)
    code = a.done()
    rom = bytearray(0x20000)
    rom[0:len(code)] = code
    header(rom, 'FROG2000 DSP1 RASTER' if raster else 'FROG2000 DSP1 STATE', 0x03)
    return rom


RAMB0 = [0xA0, 0x00, 0x3E, 0xDF]            # IBT R0,#0 ; RAMB: only the GSU can write its bank registers
END = [0x01, 0x01, 0x00, 0x01]              # NOP ; NOP ; STOP ; NOP (STOP not right after a RAM write)


PAUSE = [0xA0, 0x80, 0x00, 0x88, 0xD0, 0xFD, 0x60]     # LDY #$80 ; l: DEY ; BNE l ; RTS


def gsustate(slice_=False):
    a = Asm(0x8000)
    prologue(a)
    gsu_on(a, ((0x0000, 0x0400), (0x8000, 0x4000)))
    a(0x9C, 0x06, 0x30, 0x9C, 0x07, 0x30, 0x9C, 0x0A, 0x30, 0x9C, 0x0B, 0x30, 0x9C, 0x12, 0x30, 0x9C, 0x13, 0x30)   # R3 = R5 = R9 = 0
    a(0xA2, *w16(0x9000), 0x20, *w16(GO))   # the RAM bank
    a(0xA2, *w16(len(PAUSE) - 1))           # LDX #len-1 ; l: LDA dly,X ; STA $701000,X ; DEX ; BPL l
    a.L('dly_cp'); a(0xBD, 'dly', 0x9F, 0x00, 0x10, 0x70, 0xCA); a.rel(0x10, 'dly_cp')
    show(a)
    a.L('loop')
    a(0xC2, 0x20, 0xE6, 0x00)               # cnt++
    if slice_:                              # another colour for every plot job: R3 = (cnt >> 1) | 8
        a(0xA5, 0x00, 0x4A, 0x09, *w16(8), 0x8D, 0x06, 0x30)
    else:                                   # the colour every 64: R3 = cnt >> 6
        a(0xA5, 0x00, 0x29, *w16(0x3F), 0xC9, *w16(0x10)); a.rel(0xD0, 'n1')
        a(0xA5, 0x00, 0x4A, 0x4A, 0x4A, 0x4A, 0x4A, 0x4A, 0x8D, 0x06, 0x30)
        a.L('n1')
    # the plot options every 128: R5 = (cnt >> 7) & 3
    a(0xA5, 0x00, 0x29, *w16(0x7F), 0xC9, *w16(0x28)); a.rel(0xD0, 'n2')
    a(0xA5, 0x00, 0x4A, 0x4A, 0x4A, 0x4A, 0x4A, 0x4A, 0x4A, 0x29, *w16(3), 0x8D, 0x0A, 0x30)
    a.L('n2')
    # by cnt & 3: 0, 2 plot (R1 = cnt*8 & $7F, R2 = cnt >> 3 & $77); 1 SBK (R0 = cnt, R4 = $0200 + ((cnt >> 4) & $3E)); 3 cache job
    a(0xA5, 0x00, 0x29, *w16(1)); a.rel(0xF0, 'plot')
    a(0xA5, 0x00, 0x29, *w16(2)); a.rel(0xF0, 'sbk')
    a(0xA2, *w16(0x9100)); a.rel(0x80, 'run')
    a.L('sbk')
    a(0xA5, 0x00, 0x8D, 0x00, 0x30, 0x4A, 0x4A, 0x4A, 0x4A, 0x29, *w16(0x3E), 0x09, *w16(0x0200), 0x8D, 0x08, 0x30)
    a(0xA2, *w16(0x9080)); a.rel(0x80, 'run')
    a.L('plot')
    a(0xA5, 0x00, 0x0A, 0x0A, 0x0A, 0x29, *w16(0x7F), 0x8D, 0x02, 0x30)
    a(0xA5, 0x00, 0x4A, 0x4A, 0x4A, 0x29, *w16(0x77), 0x8D, 0x04, 0x30)
    a(0xA2, *w16(0x9020))
    a.L('run')
    a(0xE2, 0x20, 0x20, *w16(GO))
    # backdrop = GSU RAM $0000 (R9) ^ $0100 (cache jobs) ^ $0200 (SBK)
    a(0xC2, 0x20, 0xAF, 0x00, 0x00, 0x70, 0x4F, 0x00, 0x01, 0x70, 0x4F, 0x00, 0x02, 0x70, 0x20, 'colour')
    a(0xC2, 0x20, 0xA5, 0x00, 0x29, *w16(0xFF), 0xAA, 0xE2, 0x20)          # X = cnt & $FF
    a(0xAF, 0x00, 0x00, 0x70, 0x9D, 0x00, 0x10)                           # $1000,X = R9 copy
    if not slice_:
        a(0x20, 0x00, 0x70)                 # a pause, in the cartridge's RAM: JSR $7000
    a(0x4C, 'loop')
    colour(a)
    a.L('go'); a(*GO_CODE)
    a.L('dly'); a(*PAUSE)
    code = a.done()

    R9 = [0xD9, 0x3E, 0xF9, 0x00, 0x00]         # INC R9 ; SM ($0000),R9
    PLOT = [0xB5, 0x3D, 0x4E, 0xB3, 0x4E]       # FROM R5 ; CMODE ; FROM R3 ; COLOR
    gsu = {
        0x9000: RAMB0 + END,
        0x9020: PLOT + [0xFC, 0x08, 0x00, 0xFD, 0x2B, 0x90,          # IWT R12,#8 ; IWT R13,#$902B
                 0x4C, 0x3C, 0x01, 0x3D, 0x4C] + R9 + END,           # PLOT ; LOOP ; NOP ; RPIX
        0x9080: [0x16, 0x44, 0x90] + R9 + END,                       # TO R6 ; LDW (R4) ; SBK
        0x9100: [0x02, 0x3D, 0xF6, 0x00, 0x01, 0xD6, 0x3E, 0xF6, 0x00, 0x01] + R9 + END,   # CACHE ; LM R6,($0100) ; INC R6 ; SM ($0100),R6
    }
    if slice_:
        gsu[0x9020] = PLOT + [
            0xAB, 0x08, 0xFD, 0x2F, 0x90,                            # IBT R11,#8 ; IWT R13,#$902F
            0xA1, 0x00, 0xFC, 0x80, 0x00,                            # $902A: IBT R1,#0 ; IWT R12,#128
            0x4C, 0x3C, 0x01,                                        # $902F: PLOT ; LOOP ; NOP
            0xE1, 0x3D, 0x4C, 0x29, 0x50,                            # DEC R1 ; RPIX ; WITH R9 ; ADD R0
            0xD2, 0xEB, 0x08, 0xEF, 0x01] + R9 + END                 # INC R2 ; DEC R11 ; BNE $902A ; NOP
        gsu[0x9080] = [
            0x16, 0x44, 0xFC, 0xE8, 0x03, 0xFD, 0x88, 0x90,          # TO R6 ; LDW (R4) ; IWT R12,#1000 ; IWT R13,#$9088
            0x01, 0x3C, 0x01, 0x90,                                  # $9088: NOP ; LOOP ; NOP ; SBK
            0x01, 0x01, 0x16, 0x44, 0x29, 0x56] + R9 + END           # NOP ; NOP ; TO R6 ; LDW (R4) ; WITH R9 ; ADD R6
    rom = bytearray(0x20000)
    assert len(code) <= 0x1000
    rom[0:len(code)] = code
    for adr, c in gsu.items():              # GSU bank 0: $00:xxxx -> file xxxx - $8000
        rom[adr - 0x8000:adr - 0x8000 + len(c)] = bytes(c)
    # gsuslice: the title selects Snes9x's Winter Gold / Dirt Racer timing
    # (S9xSuperFXExec runs 350 GSU instructions per call instead of whole
    # jobs), so frames end in the middle of a GSU job
    name = 'DIRT RACER' if slice_ else 'FROG2000 GSU STATE'
    header(rom, name, 0x13)
    rom[0x7FBD] = 0x06                      # expansion RAM size: 64 KiB
    header(rom, name, 0x13)
    return rom


def gsustale():
    """Not by the descriptions, on purpose: see above."""
    a = Asm(0x8000)
    prologue(a)
    # GSU: PBR 0, RAMBR 0, SCBR $20 ($8000), CLSR 0, CFGR IRQ masked, SCMR RON|RAN|4bpp|128
    a(0x9C, 0x34, 0x30, 0x9C, 0x3C, 0x30, 0xA9, 0x20, 0x8D, 0x38, 0x30, 0x9C, 0x39, 0x30)
    a(0xA9, 0x80, 0x8D, 0x37, 0x30, 0xA9, 0x19, 0x8D, 0x3A, 0x30)
    a(0xC2, 0x20, 0x64, 0x00, 0xE2, 0x20)   # cnt = 0
    a(0xA2, *w16(0x9100), 0x20, 'go')       # CACHE once (CBR = $9100)
    show(a)
    a.L('loop')
    a(0xC2, 0x20, 0xE6, 0x00)               # cnt++
    # COLOR every 64 (R3 = cnt >> 6)
    a(0xA5, 0x00, 0x29, *w16(0x3F), 0xC9, *w16(0x10)); a.rel(0xD0, 'n1')
    a(0xA5, 0x00, 0x4A, 0x4A, 0x4A, 0x4A, 0x4A, 0x4A, 0x8D, 0x06, 0x30)
    a(0xA2, *w16(0x9000), 0xE2, 0x20, 0x20, 'go', 0xC2, 0x20)
    a.L('n1')
    # CMODE every 128 (R3 = (cnt >> 7) & 3)
    a(0xA5, 0x00, 0x29, *w16(0x7F), 0xC9, *w16(0x28)); a.rel(0xD0, 'n2')
    a(0xA5, 0x00, 0x4A, 0x4A, 0x4A, 0x4A, 0x4A, 0x4A, 0x4A, 0x29, *w16(3), 0x8D, 0x06, 0x30)
    a(0xA2, *w16(0x9010), 0xE2, 0x20, 0x20, 'go', 0xC2, 0x20)
    a.L('n2')
    # LDW (R4) every 32 (R4 = $0200 + ((cnt >> 4) & $3E))
    a(0xA5, 0x00, 0x29, *w16(0x1F), 0xC9, *w16(0x08)); a.rel(0xD0, 'n3')
    a(0xA5, 0x00, 0x4A, 0x4A, 0x4A, 0x4A, 0x29, *w16(0x3E), 0x09, *w16(0x0200), 0x8D, 0x08, 0x30)
    a(0xA2, *w16(0x9030), 0xE2, 0x20, 0x20, 'go', 0xC2, 0x20)
    a.L('n3')
    # by cnt & 3: 0, 2 PLOT (R1 = cnt*8 & $7F, R2 = cnt >> 3 & $7F); 1 SBK (R0 = cnt); 3 cache session
    a(0xA5, 0x00, 0x29, *w16(1)); a.rel(0xF0, 'plot')
    a(0xA5, 0x00, 0x29, *w16(2)); a.rel(0xF0, 'sbk')
    # cache session: PBR=$60, R15=$9200; then PBR 0 and a session that starts
    # in the cache ($9100), which passes Snes9x's start check with the stale
    # program bank and reloads it
    a(0xE2, 0x20, 0xA9, 0x60, 0x8D, 0x34, 0x30, 0xA2, *w16(0x9200), 0x20, 'go', 0x9C, 0x34, 0x30)
    a(0xA2, *w16(0x9100), 0x20, 'go')
    a.rel(0x80, 'post')
    a.L('sbk')
    a(0xA5, 0x00, 0x8D, 0x00, 0x30, 0xA2, *w16(0x9040), 0xE2, 0x20, 0x20, 'go')
    a.rel(0x80, 'post')
    a.L('plot')
    a(0xA5, 0x00, 0x0A, 0x0A, 0x0A, 0x29, *w16(0x7F), 0x8D, 0x02, 0x30)
    a(0xA5, 0x00, 0x4A, 0x4A, 0x4A, 0x29, *w16(0x7F), 0x8D, 0x04, 0x30)
    a(0xA2, *w16(0x9020), 0xE2, 0x20, 0x20, 'go')
    a.L('post')
    a(0xE2, 0x20)
    # backdrop = GSU RAM $0000 (R9) ^ $0100 (cache sessions) ^ $0200 (SBK) ^ $0300 (R10)
    a(0x9C, 0x21, 0x21, 0xAF, 0x00, 0x00, 0x70, 0x4F, 0x00, 0x01, 0x70, 0x4F, 0x00, 0x02, 0x70)
    a(0x4F, 0x00, 0x03, 0x70, 0x8D, 0x22, 0x21)
    a(0xAF, 0x01, 0x00, 0x70, 0x4F, 0x01, 0x01, 0x70, 0x4F, 0x01, 0x02, 0x70, 0x4F, 0x01, 0x03, 0x70)
    a(0x29, 0x7F, 0x8D, 0x22, 0x21)
    a(0xC2, 0x20, 0xA5, 0x00, 0x29, *w16(0xFF), 0xAA, 0xE2, 0x20)          # X = cnt & $FF
    a(0xAF, 0x00, 0x00, 0x70, 0x9D, 0x00, 0x10)                           # $1000,X = R9 copy
    a(0xA0, 0x80, 0x00); a.L('dly'); a(0x88); a.rel(0xD0, 'dly')
    a(0x4C, 'loop')
    # go: X = entry; write R15 low/high (the high write starts the GSU); wait for G = 0
    a.L('go'); a(0x86, 0x10, 0xA5, 0x10, 0x8D, 0x1E, 0x30, 0xA5, 0x11, 0x8D, 0x1F, 0x30)
    a.L('wt'); a(0xAD, 0x30, 0x30, 0x29, 0x20); a.rel(0xD0, 'wt'); a(0x60)
    code = a.done()

    STOP = [0x00, 0xDA]                         # STOP ; INC R10 (pipe: runs at the next start)
    R9 = [0xD9, 0x3E, 0xF9, 0x00, 0x00]         # INC R9 ; SM ($0000),R9
    gsu = {
        0x9000: [0xB3, 0x4E] + STOP,                                 # FROM R3 ; COLOR
        0x9010: [0xB3, 0x3D, 0x4E] + STOP,                           # FROM R3 ; CMODE
        0x9020: [0xFC, 0x08, 0x00, 0xFD, 0x26, 0x90,                 # IWT R12,#8 ; IWT R13,#$9026
                 0x4C, 0x3C, 0x01] + STOP,                           # PLOT ; LOOP ; NOP
        0x9030: [0x44] + STOP,                                       # LDW (R4)
        0x9040: [0x90] + R9 + [0x3E, 0xFA, 0x00, 0x03] + STOP,       # SBK ; R9 ; SM ($0300),R10
        0x9100: [0x02] + STOP,                                       # CACHE
    }
    rom = bytearray(0x20000)
    rom[0:len(code)] = code
    for adr, c in gsu.items():              # GSU bank 0: $00:xxxx -> file xxxx - $8000
        rom[adr - 0x8000:adr - 0x8000 + len(c)] = bytes(c)
    # bank $60 (linear: file offset = R15): R9 ; LM R6,($0100) ; INC R6 ; SM ($0100),R6
    c = R9 + [0x3D, 0xF6, 0x00, 0x01, 0xD6, 0x3E, 0xF6, 0x00, 0x01] + STOP
    rom[0x9200:0x9200 + len(c)] = bytes(c)
    header(rom, 'FROG2000 GSU STATE', 0x13)
    rom[0x7FBD] = 0x05                      # expansion RAM size (as the research GSU ROMs)
    header(rom, 'FROG2000 GSU STATE', 0x13)
    return rom


def gsuprefix():
    a = Asm(0x8000)
    prologue(a)
    gsu_on(a, ((0x0000, 0x0010),))
    a(0xA2, *w16(0x9100), 0x20, *w16(GO))   # the RAM bank; seeds R1-R4
    show(a)
    a.L('loop')
    a(0xC2, 0x20, 0xE6, 0x00, 0xE2, 0x20)   # cnt++
    a(0xA2, *w16(0x9000), 0x20, *w16(GO))   # the long job
    # backdrop = R1 ^ R2 ^ R3 ^ R4 (stored at GSU RAM $0000-$0007)
    a(0xC2, 0x20, 0xAF, 0x00, 0x00, 0x70, 0x4F, 0x02, 0x00, 0x70, 0x4F, 0x04, 0x00, 0x70, 0x4F, 0x06, 0x00, 0x70, 0x20, 'colour')
    a(0xC2, 0x30, 0xA5, 0x00, 0x29, *w16(0xFF), 0x0A, 0xAA)                # X = (cnt & $FF) * 2
    a(0xAF, 0x00, 0x00, 0x70, 0x9D, 0x00, 0x10, 0xE2, 0x10, 0xE2, 0x20)    # $1000,X = R1
    a(0xC2, 0x10)
    a(0x4C, 'loop')
    colour(a)
    a.L('go'); a(*GO_CODE)
    code = a.done()
    body = [0xB1, 0x12, 0x53,                   # FROM R1 ; TO R2 ; ADD R3   R2 = R1 + R3
            0xB2, 0x13, 0x54,                   # FROM R2 ; TO R3 ; ADD R4   R3 = R2 + R4
            0xB3, 0x14, 0x51,                   # FROM R3 ; TO R4 ; ADD R1   R4 = R3 + R1
            0xB4, 0x11, 0x52,                   # FROM R4 ; TO R1 ; ADD R2   R1 = R4 + R2
            0x21, 0x04,                         # WITH R1 ; ROL
            0x23, 0x96,                         # WITH R3 ; ASR
            0xD6, 0x3C, 0xD5]                   # INC R6 ; LOOP ; INC R5 (delay slot)
    assert len(body) == 19
    loop = 0x9006
    gsu = {
        0x9000: [0xFC, *w16(200), 0xFD, *w16(loop)] + body +
                [0x3E, 0xF1, 0x00, 0x00, 0x3E, 0xF2, 0x02, 0x00,   # SM ($0000),R1 ; SM ($0002),R2
                 0x3E, 0xF3, 0x04, 0x00, 0x3E, 0xF4, 0x06, 0x00,   # SM ($0004),R3 ; SM ($0006),R4
                 *END],
        0x9100: RAMB0 + [0xF1, *w16(0x1234), 0xF2, *w16(0x5678), 0xF3, *w16(0x9ABC),
                 0xF4, *w16(0xDEF0), 0xA5, 0, 0xA6, 0] + END,      # IWT R1-R4 ; IBT R5,#0 ; IBT R6,#0
    }
    rom = bytearray(0x20000)
    rom[0:len(code)] = code
    for adr, c in gsu.items():
        assert adr - 0x8000 >= len(code)
        rom[adr - 0x8000:adr - 0x8000 + len(c)] = bytes(c)
    header(rom, 'DIRT RACER', 0x13)
    rom[0x7FBD] = 0x05
    header(rom, 'DIRT RACER', 0x13)
    return rom


def spckeyon():
    def dsp(reg, val):                      # MOV $F2,#reg ; MOV $F3,#val
        return [0x8F, reg, 0xF2, 0x8F, val, 0xF3]

    def wait(n):                            # about n * 1.5k SPC700 cycles
        return [0xCD, n, 0x8D, 0xFF, 0xFE, 0xFE, 0x1D, 0xD0, 0xF9]   # MOV X,#n ; d: MOV Y,#$FF ; DBNZ Y,* ; DEC X ; BNE d
    spc = [0x20]                            # CLRP
    for reg, val in ((0x6C, 0x20), (0x0C, 0x7F), (0x1C, 0x7F), (0x2C, 0), (0x3C, 0),
                     (0x5D, 0x03), (0x00, 0x7F), (0x01, 0x7F), (0x02, 0x00), (0x03, 0x10),
                     (0x04, 0x00), (0x05, 0x8F), (0x06, 0xE0), (0x07, 0x00),
                     (0x3D, 0), (0x4D, 0), (0x2D, 0), (0x5C, 0)):
        spc += dsp(reg, val)
    loop = 0x0200 + len(spc)
    spc += dsp(0x5C, 0x01)                  # KOFF = 1
    spc += dsp(0x4C, 0x01)                  # KON = 1: deferred (KeyOn)
    spc += wait(60)
    spc += dsp(0x2C, 0x00)                  # EVOL: KeyOnPrev |= KeyOn
    spc += wait(60)
    spc += dsp(0x5C, 0x00)                  # KOFF = 0: KeyOnPrev keys voice 0 on
    spc += wait(60)
    spc += [0xAB, 0x10, 0xE4, 0x10, 0xC4, 0xF4]   # INC $10 ; MOV A,$10 ; MOV $F4,A
    spc += [0x5F, loop & 0xFF, loop >> 8]   # JMP loop
    assert 0x0200 + len(spc) <= 0x0300
    spc += [0] * (0x0300 - 0x0200 - len(spc))
    spc += [0x00, 0x04, 0x00, 0x04]         # $0300: directory entry 0: start, loop = $0400
    spc += [0] * (0x0400 - 0x0200 - len(spc))
    spc += [0xC3, 0x77, 0x77, 0x77, 0x77, 0x99, 0x99, 0x99, 0x99]   # $0400: BRR block, loop + end
    a = Asm(0x8000)
    prologue(a)
    a.L('w0'); a(0xAD, 0x40, 0x21, 0xC9, 0xAA); a.rel(0xD0, 'w0')        # wait for $AA/$BB
    a(0xAD, 0x41, 0x21, 0xC9, 0xBB); a.rel(0xD0, 'w0')
    a(0xC2, 0x20, 0xA9, 0x00, 0x02, 0x8D, 0x42, 0x21, 0xE2, 0x20)       # address $0200
    a(0xA9, 0x01, 0x8D, 0x41, 0x21, 0xA9, 0xCC, 0x8D, 0x40, 0x21)       # transfer ; kick $CC
    a.L('w1'); a(0xCD, 0x40, 0x21); a.rel(0xD0, 'w1')
    a(0xA2, *w16(0))
    a.L('up'); a(0xBF, 'spc', 0x00, 0x8D, 0x41, 0x21, 0x8A, 0x8D, 0x40, 0x21)   # LDA spc,X ; STA $2141 ; TXA ; STA $2140
    a.L('w2'); a(0xCD, 0x40, 0x21); a.rel(0xD0, 'w2')
    a(0xE8, 0xE0, *w16(len(spc))); a.rel(0xD0, 'up')
    a(0xC2, 0x20, 0xA9, 0x00, 0x02, 0x8D, 0x42, 0x21, 0xE2, 0x20)       # entry $0200
    a(0x9C, 0x41, 0x21, 0x8A, 0x1A, 0x1A, 0x8D, 0x40, 0x21)             # STZ $2141 ; TXA ; INC ; INC ; STA $2140
    a.L('w3'); a(0xCD, 0x40, 0x21); a.rel(0xD0, 'w3')
    show(a)
    a.L('loop')
    a(0xAD, 0x40, 0x21, 0x85, 0x00, 0x85, 0x01, 0xC2, 0x20, 0xA5, 0x00, 0x20, 'colour')
    a(0x4C, 'loop')
    colour(a)
    a.L('spc'); a(*spc)
    code = a.done()
    rom = bytearray(0x20000)
    rom[0:len(code)] = code
    header(rom, 'FROG2000 SPC KEYON', 0x00)
    return rom


if __name__ == '__main__':
    kind, out = sys.argv[1], sys.argv[2]
    rom = {'dsp1state': dsp1state, 'dsp1raster': lambda: dsp1state(True), 'gsustate': gsustate,
           'gsuslice': lambda: gsustate(True), 'gsuprefix': gsuprefix, 'gsustale': gsustale, 'spckeyon': spckeyon}[kind]()
    open(out, 'wb').write(rom)
    print('%s: %d bytes' % (out, len(rom)))
