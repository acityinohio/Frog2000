#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/statecheck.sh ARCHIVE
#   Static coverage audit of the save state (patch 0006, docs/design.md §7.1), the
#   complement of test/determinism.sh (which only sees state that its ROMs
#   use).  Reads $OUT/cores/ARCHIVE.a and its tree $TREES/ARCHIVE:
#   1. DSP: every writable variable of dsp1.o (the DSP-1/2/4 emulators) is
#      in dsp1.c's S9xDSPStateVars table, and every table entry exists;
#      DSP1 (globals.o) is in the table.
#   2. GSU: every field of FxRegs_s is either used by the 0006 GSU state
#      code in fxemu.c or is one of the configuration fields set at ROM load,
#      or is derived: not saved, and the load code must hold the statement that
#      invalidates it (bScreenValid, 0028: written as 0 together with bCacheActive).
#   3. Every writable variable of the whole core (nm types b B d D s S g G C)
#      is in the classification below; a new one fails the check until it is
#      classified.  Classes:
#        saved    in the state (directly or through a staging copy)
#        derived  rebuilt on load from saved state (S9xFixSoundAfterSnapshotLoad,
#                 S9xFixColourBrightness, S9xReschedule, ...), a constant
#                 table filled at init, or recomputed at every S9xMainLoop
#                 entry, i.e. every frame (0004's cpu_gen*.o dispatch state;
#                 with 0033 gen_asm_jt holds the waiting loop it recorded, which
#                 is compared with the registers and WRAM before every use)
#        temp     dead between frames (scratch of one call / one frame; fr_g,
#                 all of the FR_ENGINE compositor state of patch 0016 (r10):
#                 band scratch, caches revalidated before use (register keys,
#                 the slots' map entries and tile-cache flags, which every
#                 VRAM write and the PPU reset of a state load clear,
#                 IPPU.ColorsChanged) and a renderer-choice countdown, none
#                 of which changes output;
#                 sf_obj_key (0023): the inputs of the last S9xSetupOBJ run,
#                 compared with the current ones at every call; only that
#                 function writes the results they stand for;
#                 mix_wave (0021): the original's static wave[])
#        config   set at load/init from the ROM or settings, not game state
#        chip     state of a coprocessor 0006 does not cover (SA-1 beyond
#                 upstream's set, C4, OBC1, S-DD1, SETA, SPC7110, S-RTC)
#        unsaved  game state 0006 does not save (listed as open risks)
#   Prints the unsaved and chip lists; exit 1 on any failure.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
A=$1
LIB=$OUT/cores/$A.a; TREE=$TREES/$A
[ -f "$LIB" ] && [ -f "$TREE/source/dsp1.c" ] || { echo "need $LIB and $TREE" >&2; exit 1; }
SYMS=$(mktemp); trap 'rm -f "$SYMS"' EXIT
# archive:object:addr size type name -> object type name
${X}nm -S -A "$LIB" 2>/dev/null | awk 'NF==4 && $3 ~ /^[bBdDsSgGC]$/ {n=split($1,a,":"); print a[n-1], $3, $4}' > "$SYMS"

python3 -I - "$SYMS" "$TREE" <<'PY'
import sys, re
syms, tree = sys.argv[1], sys.argv[2]
rows = [l.split() for l in open(syms)]
bad = 0
def fail(msg):
    global bad
    bad += 1
    print('FAIL ' + msg)

# 1. DSP table
src = open(tree + '/source/dsp1.c').read()
j = src.find('S9xDSPStateVars[] =')
table = re.findall(r'DSP_STATE_VAR\((\w+)\)', src[j:src.find('};', j)]) if j >= 0 else []
names = set(table)
dsp_obj = {n for o, t, n in rows if o == 'dsp1.o'}
miss = sorted(dsp_obj - names - {'SetDSP', 'GetDSP', 'S9xDSPStateVars'})
extra = sorted(names - dsp_obj - {'DSP1'})
if 'DSP1' not in names: fail('DSP: DSP1 not in S9xDSPStateVars')
if miss: fail('DSP: not in S9xDSPStateVars: ' + ' '.join(miss))
if extra: fail('DSP: table entries with no dsp1.o variable: ' + ' '.join(extra))
print('dsp: %d table entries, %d dsp1.o variables, %d missing' % (len(table), len(dsp_obj), len(miss)))

# 2. GSU fields
h = open(tree + '/source/fxinst.h').read()
body = h[:h.index('} FxRegs_s;')]
body = body[body.rindex('typedef struct'):]
body = re.sub(r'/\*.*?\*/', '', body, flags=re.S)
fields = re.findall(r'(\w+)\s*(?:\[[^\]]*\])?\s*;', body)
fields += re.findall(r'\(\*\s*(\w+)\)', body)
fx = open(tree + '/source/fxemu.c').read()
i = fx.find('Frog2000 0006')
if i < 0:
    fail('GSU: no 0006 state code in fxemu.c'); fx = ''
fx = fx[i:]
config = {'pvRegisters', 'nRamBanks', 'pvRam', 'nRomBanks', 'pvRom', 'apvRamBank', 'apvRomBank'}
used = [f for f in fields if f not in config and re.search(r'GSU\.' + f + r'\b', fx)]
derived = {'bScreenValid': r'\bGSU\.bCacheActive_ScreenValid = \(uint8_t\) s\.bCacheActive;'}   # field: what the load must do
derived = {f for f in derived if f in fields and re.search(derived[f], fx)}
miss = [f for f in fields if f not in used and f not in config and f not in derived]
if miss: fail('GSU: FxRegs_s fields not saved: ' + ' '.join(miss))
print('gsu: %d FxRegs_s fields, %d saved, %d config, %d derived, %d missing' % (len(fields), len(used), len(config & set(fields)), len(derived), len(miss)))

# 3. classification of every writable variable
CLASS = '''
saved   globals.o: CPU ICPU PPU DMA APU IAPU SoundData SA1 DSP1 Memory Echo Loop Z so OpenBus IPPU HDMAMemPointers HDMABasePointers
saved   fxemu.o: GSU
saved   fxinst.o: fx_apfOpcodeTable
saved   libretro.o: audio_samples_accumulator st_hdr st_cpu st_icpu st_iapu st_sound st_ippu st_misc st_sa1 st_gsu st_dsp
config  libretro.o: audio_batch_cb environ_cb input_cb log_cb poll_cb video_cb perf_cb audio_low_pass_enabled audio_low_pass_range audio_out_buffer audio_samples_per_frame frameskip_threshold frameskip_type libretro_supports_bitmasks libretro_supports_option_categories one_c slow_one_c two_c overclock_cycles reduce_sprite_flicker option_cats_us option_defs_us options_intl options_us retro_audio_buff_active retro_audio_buff_occupancy retro_audio_buff_underrun retro_audio_latency update_audio_latency retro_base_name retro_save_directory
derived globals.o: FilterTaps DirectColourMaps
derived soundux.o: FilterTapDefinitionBitfield KeyOffERate DecayERate AttackERate DecreaseERateExp IncreaseERate SustainERate DecayRate AttackRate DecreaseRateExp IncreaseRate
derived globals.o: even_high even_low odd_high odd_low BGSizes M1SNES M2SNES Model SignExtend HeadMask TailMask BitShifts Depths FilterValues HDMA_ModeByteCounts PaletteMasks PaletteShifts TileShifts APUROM NoiseFreq S9xAPUCycleLengths S9xAPUCycles
derived data.o: mul_brightness
derived cpuops.o: S9xOpcodesE1 S9xOpcodesM0X0 S9xOpcodesM0X1 S9xOpcodesM1X0 S9xOpcodesM1X1
derived sa1cpu.o: S9xSA1OpcodesE1 S9xSA1OpcodesM0X0 S9xSA1OpcodesM0X1 S9xSA1OpcodesM1X0 S9xSA1OpcodesM1X1
derived spc700.o: S9xApuOpcodes
derived fxinst.o: fx_apfPlotTable
derived ppu.o: S9xColsBright
derived cpu_gen.o: gen_dl gen_evdl gen_jt gen_jt_ready gen_sa1
derived cpu_gen_asm.o: gen_asm gen_asm_jt gen_asm_room gen_asm_ready gen_sa1 gen_sfx
temp    globals.o: finishedFrame Mode7Depths DrawClippedTilePtr DrawHiResClippedTilePtr DrawHiResTilePtr DrawLargePixelPtr DrawTilePtr OpAddress BG LineMatrixData LineData EchoBuffer MixBuffer GFX String
temp    spc700.o: Int8 W1 W2 Work8 Int16 Work16 Int32 Work32
temp    soundux.o: wave.1 mix_wave
temp    gfx.o: sf_strip_buf S9xFlushDefer S9xFixedFrom S9xFixedLine S9xFlushSegs S9xJrn
temp    gfx.o: fr_g sf_obj_key
temp    dma.o: sdd1_decode_buffer
temp    memmap.o: bytes0x2000 retry_count safe.1 safe_len.0
temp    spc_catchup.o: spc_ring spc_rb spc_seg spc_nseg spc_open spc_defer
config  globals.o: Settings SuperFX Cheat
derived frogos_gsujit.o: gsu_jit_ctx gsu_jit_stat
config  dsp1.o: SetDSP GetDSP S9xDSPStateVars
saved   apu.o: KeyOn KeyOnPrev
saved   soundux.o: MixOutputPrev
saved   libretro.o: frameskip_counter
saved   ppu.o: in_bit last_p1 justifiers
chip    c4.o: *
chip    c4emu.o: *
chip    obc1.o: *
chip    sdd1emu.o: *
chip    seta.o: *
chip    seta010.o: *
chip    seta011.o: *
chip    seta018.o: *
chip    spc7110.o: *
chip    spc7110dec.o: *
chip    srtc.o: *
'''
cls = {}
for line in CLASS.strip().split('\n'):
    c, rest = line.split(None, 1)
    obj, names_ = rest.split(':', 1)
    for n in names_.split():
        cls[(obj.strip(), n)] = c
seen = {}
for o, t, n in rows:
    if o == 'dsp1.o' and n in names:
        c = 'saved'
    else:
        c = cls.get((o, n)) or cls.get((o, '*'))
    if c is None:
        fail('unclassified writable variable %s:%s (%s)' % (o, n, t))
        continue
    seen.setdefault(c, []).append(o + ':' + n)
for c in ('saved', 'derived', 'temp', 'config', 'chip', 'unsaved'):
    v = seen.get(c, [])
    print('%-8s %3d%s' % (c, len(v), ('  ' + ' '.join(sorted(v))) if c == 'unsaved' else ''))
print('statecheck: %s' % ('FAIL (%d)' % bad if bad else 'ok'))
sys.exit(1 if bad else 0)
PY
