# qemu-hc15xx: a qemu-user CPU model of the SF2000's HC15xx

The SF2000's HiChip HC15xx is a MIPS32 R1 core with one R2 extension:

| Instruction | HC15xx | qemu `4Km` | qemu `24Kc` | qemu `hc15xx` |
|---|---|---|---|---|
| `ext`, `ins` | execute | SIGILL | execute | execute |
| the instruction right behind `ext`, `ins` | can get their result for another register | right | right | can too, inside a block |
| `seb`, `seh`, `wsbh` | trap | SIGILL | execute | SIGILL |
| `rdhwr` | trap (the kernel emulates some registers) | executes | executes | SIGILL |
| `synci` | trap | SIGILL | execute | SIGILL |
| `rotr`, `rotrv` | behave as `srl`, `srlv` | `srl`, `srlv` | rotate | `srl`, `srlv` |
| other R2-only encodings | trap | SIGILL | execute | SIGILL |

Neither stock model can validate code generated for the HC15xx: `4Km` rejects ext/ins, and `24Kc` silently accepts seb/wsbh/rotr. The `hc15xx` model uses the device's PRId (`0x00019655`, read on the device by UniFrog's probe: research §2.1) and otherwise the 4Km's CP0 values (fixed-mapping MMU, architecture revision R1). Its instruction set is MIPS32 R1 plus ext/ins (`INSN_HC15XX`).

`rdhwr` raises SIGILL in user mode on `hc15xx` only. Stock qemu-user lets every model execute it, because Linux emulates it. On the device that emulation costs a kernel trap per use, and our binaries contain no `rdhwr` (`audit.sh` counts the sites). A SIGILL is therefore a finding.

## Files

- `0001-mips-add-hc15xx-cpu.patch` changes three files, all in `target/mips`:
  - `mips-defs.h` adds the `INSN_HC15XX` flag.
  - `cpu-defs.c.inc` adds the `"hc15xx"` CPU definition.
  - `tcg/translate.c` lets EXT/INS through with `INSN_HC15XX`. On `hc15xx` it also turns user-mode `rdhwr` into Reserved Instruction.
  - Everything else follows from the R1 flags. ROTR and ROTRV are already decoded as SRL and SRLV on non-R2 CPUs.
- `0002-linux-user-fixed-realtime.patch` adds `-fixed-realtime N` (environment `QEMU_FIXED_REALTIME`) to linux-user. The guest's `time`, `gettimeofday` and `clock_gettime`/`clock_gettime64` for `CLOCK_REALTIME`, `_COARSE`, `_ALARM` and `CLOCK_TAI` then read N seconds; `CLOCK_MONOTONIC` and the CPU clocks keep running. Without the option nothing changes.
  - Why: gpSP's splash draws the date from `time()`. A qemu run with the host clock therefore hashes differently on every day. The SF2000 has no RTC and boots at 0, so pinning 0 reproduces the device.
- `0003-linux-user-step-clock.patch` adds `-step-clock NS` (environment `QEMU_STEP_CLOCK`). The guest's `CLOCK_MONOTONIC`, `_RAW`, `_COARSE`, `CLOCK_BOOTTIME` and the process/thread CPU-time clocks then form one counter that starts at 1 s and advances NS nanoseconds per read.
  - Why: frogbench times every frame with `CLOCK_MONOTONIC` and sorts the frame times. With host time, the sort and the soft-float statistics execute a different number of instructions on every run, which shows up as noise in instruction-count cost models (about 0.03% of the instructions per frame of a gpSP run).
  - Time still advances, so a guest that polls the clock until a deadline cannot hang. `times()`, `getrusage()` and multi-threaded guests are not made deterministic.
- `0004-mips-hc15xx-fault-behind-ext-ins.patch` gives `hc15xx` the device's fault behind `ext` and `ins` (issue 128). With the target T and M = bits 11 to 15, the next instruction gets T's value in place of register X = (M & 30) | (T & 1), if it takes X as a value and does not read T, and X was written by one of the two instructions before or by a load that nothing has waited for.
  - Why: code that depends on it is right on every other processor, so no comparison of pictures found it. Now it can give another result on `hc15xx` than on `24Kc`, and a gate that compares the two can see it.
  - It is made while a block is translated: the number of the register in the next instruction is changed. So it costs nothing while the program runs. It looks at one block only (see Limits), and there it goes wrong always, where the device does it only when the instructions run right behind each other and a load is still on its way.
  - Compared with the 25,920 combinations of issue 128, 1,136 of them wrong on the device: all 551 of these without a jump are wrong here, and 111 more; none of the 585 with a jump is.
- `plugins/icoh.c` is a TCG plugin that checks JIT code against the HC15xx cache rules. qemu-user is coherent for self-modifying code and its `cacheflush` does nothing; the device has separate write-back L1 caches.
  - Every store marks its words written; `cacheflush` (syscall 4147) clears the 32-byte lines it covers.
  - Translating a still-marked word is a violation, attributed to the pc of the last store to it.
  - It decodes every flushed range and counts words the HC15xx cannot execute (`forbidden_flushed`), and each `ext` and `ins` behind which it could mix up a register (kind `mixup`; it does not ask when that one was written; it leaves out the program's own code, which `tools/extins.py` reads, and it does not see made code that nobody flushes).
  - `count=NAME:ADDR` (repeatable) counts executions of an address, for example a flush function's entry point.
  - See the file's header for arguments and output.
- `plugins/mixup.c` is a TCG plugin that applies the rule of the fault behind `ext` and `ins` to the instructions one after the other as they run, over jumps and calls, also in code that the program has made. It names each place that could go wrong, once. It runs on `24Kc` too.
- `build.sh` builds the model.
  1. It copies `$WORK/qemu-user/qemu-10.2.2` (without its `build/`) to `$OUT/qemu-hc15xx/src` and applies `0*.patch` in name order. The original tree is never modified.
  2. It configures the copy like `$WORK`'s build: `--target-list=mipsel-linux-user --enable-plugins --disable-docs --disable-werror`.
  3. It builds `qemu-mipsel` with ninja and installs it as `$OUT/qemu-hc15xx/inst/bin/qemu-mipsel`.
  4. It writes `$OUT/qemu-hc15xx/inst/bin/qemu-mipsel-gate`, a wrapper that runs `env -i qemu-mipsel -fixed-realtime 0 -step-clock 1000 -seed 1 ...`. The empty guest environment, the pinned and stepped clocks and the fixed `AT_RANDOM` keep the guest stack layout, the output and the instruction count of a single-threaded guest the same on any host and day.
  5. It builds the plugins `$OUT/qemu-hc15xx/inst/lib/libicoh.so` and `libmixup.so` with `-Wall -Wextra -Werror`.
  - The script is idempotent. If a patch changes (sha256 stamp), the next run starts from a fresh copy.
  - The first build takes about 5 minutes on 4 cores.
  - Plugins built in `$WORK` load into this binary, because both are configured with plugins on and built from the same qemu version. One example is `contrib/plugins/libcache.so`.
- `probe/run.sh` (also run by `build.sh test`) is the validation:
  1. `probe/probe.c` with `probe/insns.S` runs each instruction under a SIGILL handler and checks trap or result on `hc15xx`, `24Kc` and `4Km`.
  2. `tools/qemu-hc15xx/probe/rotr_t.S` must print `00123456` on hc15xx (rotr acts as srl) and `78123456` on 24Kc.
  3. `tools/qemu-hc15xx/probe/seqs_test.c` with `seqs_asm.S` runs the HC15xx idioms (ext/ins sequences that replace wsbh/rotr/seb). It must report 0 mismatches on hc15xx and trap on 4Km.
  4. `probe/mixup.c`: an instruction behind `ext` or `ins`, in 38 ways. `hc15xx` goes wrong in the 15 in which it should (`+`), `24Kc` in none. `libmixup.so` names these, the 5 with a jump (`*`), which the model does not make, and 4 that nobody has measured (`?`), each with its register and how long before it was written; no other.
  5. `probe/clock.c`: `-fixed-realtime 0` and `QEMU_FIXED_REALTIME` pin the realtime clocks and leave `CLOCK_MONOTONIC` running; `-step-clock` and `QEMU_STEP_CLOCK` make a 2 ms wait take exactly 2 ms / NS reads; without them the host clocks are seen; `qemu-mipsel-gate` pins 0 and steps 1000 ns.
  6. `probe/jit.c` under icoh: flushed JIT code gives no violation; unflushed or patched-in-place code gives violations attributed to the writing store; a flushed, never executed `seb` counts as `forbidden_flushed=1`, and so does an `ext` with an instruction behind it that could get a wrong register, also if that one is made and flushed later; `count=` counts calls exactly.

## Use

```
tools/qemu-hc15xx/build.sh test
Q=$OUT/qemu-hc15xx/inst/bin/qemu-mipsel      # $OUT as in cores/common.sh
$Q -cpu hc15xx ./frogbench-... ROM --warmup=600 --frames=1800
$OUT/qemu-hc15xx/inst/bin/qemu-mipsel-gate -cpu hc15xx ./frogbench-... ROM ...   # deterministic
$Q -cpu hc15xx -plugin $OUT/qemu-hc15xx/inst/lib/libicoh.so,count=f:0x400123 \
   -d plugin -D icoh.log ./prog ...                                            # cache rules
$Q -cpu 24Kc -plugin $OUT/qemu-hc15xx/inst/lib/libmixup.so -d plugin -D mixup.log ./prog ...  # fault behind ext, ins
QEMU=$Q QEMU_CPU=hc15xx tools/qbench.sh ./frogbench-... ROM      # cache model
```

The stock models remain available in the same binary: `-cpu 24Kc` and `-cpu 4Km`. The GBA gates (`cores/gpsp_multicore/test/hashes.sh`, `gate.sh`, `qcost.sh`, `compare-splash.sh`) run everything through `qemu-mipsel-gate`, and `hashes.sh` runs icoh on hc15xx.

## Limits

- Only the instruction set and the fault behind `ext` and `ins` are modelled. Apart from PRId, the CP0 values are the 4Km's. Timing and the HC15xx's real `rdhwr` emulation path are not modelled. Caches are only checked by rule (icoh): a missing or short `cacheflush` is reported, but stale code is not actually executed, so the effect on the guest is not reproduced.
- The fault behind `ext` and `ins` is only made inside a translation block. What was written or loaded before the jump into the block does not count, and an `ext` or `ins` that is the last of its block (in a delay slot, at the end of a page) does no harm. So a comparison of `hc15xx` with `24Kc` does not show that a program is safe. `tools/extins.py` (finished programs, over jumps and calls too), `libmixup.so` (what runs) and `libicoh.so` (made code) look for all such places; what each of them does not see is in its header.
- In one case the model makes the fault and the console does not: behind an `ins` that stands right behind an instruction that writes its target, if the other register was written two instructions before the `ins`, and not by a load (`docs/hardware.md`, "Processor"). The searches count it, too.
- `movz`, `movn`, `lwl` and `lwr` keep or mix in what stood in the register that they write. And behind a system call the kernel has just loaded all registers again. Whether these can go wrong was not measured: the model does them right, the searches count them as wrong.
- icoh attributes each violation to the last store before the translation. qemu translates a block once and may keep it, so a second rewrite of the same code without a flush is seen only if qemu retranslates it (it does after any write to the page).
- Behaviour that only appears in kernel mode is not covered, because this is qemu-user.
- The table's HC15xx column comes from the Frog2000 design (docs/design.md §7.2 G3), but for the instruction right behind `ext` and `ins`, which was measured on a console (issue 128). The "rotr acts as srl" row follows from R1 decoding. The model reproduces that behaviour, but it was not re-measured on a device here.
