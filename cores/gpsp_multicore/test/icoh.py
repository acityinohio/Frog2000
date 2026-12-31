# SPDX-License-Identifier: MIT
"""icoh.py BIN DRVLOG ICOHLOG: classes of the icoh plugin's report.

ICOHLOG is the plugin output (tools/qemu-hc15xx/plugins/icoh.c) of a
gbadrv run, DRVLOG that run's stdout ("tc rom= ram= watermark="), BIN the
gbadrv binary (static, so its symbols give the writers' functions; nm is
$NM).  Each violation (code executed after a write without a cacheflush) is
classed as WRITER>EXEC:
  WRITER  the C function holding the store, or, for a store made by
          generated code: jit-patcher (the memop patch handlers emit_phand
          puts first in the ROM cache: 10 handlers of 64 bytes, they rewrite
          the calling jal in place), jit-stub (the rest of the area below
          the ROM cache watermark), jit-rom / jit-ram (translated blocks)
  EXEC    where the stale word was executed: stub, rom, ram or other
Prints "CLASSES FORBIDDEN": CLASSES = "class:count;..." sorted ("none" when
there is no violation), FORBIDDEN = forbidden HC15xx opcodes, and ext or ins
behind which the HC15xx could mix up a register, found in cacheflushed ranges.  Prints "- -" when the report is missing.
The RAM cache's size is $RAM_TC_SIZE (default 0x60000, the base's 384 KiB;
test/hashes.sh sets 0x90000 for a build with -DFROGOS_SMC_BLOCKS, whose
cache is 192 KiB larger: gpsp_config.h FROGOS_RAM_TC_SIZE).
"""
import bisect
import os
import re
import subprocess
import sys


def main():
    binp, drvlog, icohlog = sys.argv[1:4]
    if not os.path.exists(icohlog) or not os.path.exists(drvlog):
        print('- -')
        return
    log = open(icohlog).read()
    m = re.search(r'^icoh .*violations=(\d+).*forbidden_flushed=(\d+)', log, re.M)
    t = re.search(r'^tc rom=([0-9a-f]+) ram=([0-9a-f]+) watermark=(\d+)',
                  open(drvlog).read(), re.M)
    if not m or not t:
        print('- -')
        return
    rom, ram, wm = int(t.group(1), 16), int(t.group(2), 16), int(t.group(3))
    ram_end = ram + int(os.environ.get('RAM_TC_SIZE', '0x60000'), 0)
    patcher_end = rom + 10 * 64     # emit_phand x 10 (mips_emit.h init_emitter)

    def region(a):
        if rom <= a < rom + wm:
            return 'stub'
        if rom + wm <= a < ram:
            return 'rom'
        if ram <= a < ram_end:
            return 'ram'
        return 'other'

    nm = os.environ.get('NM', 'nm')
    syms = []
    for line in subprocess.run([nm, '-n', '--defined-only', binp], capture_output=True,
                               text=True, check=True).stdout.splitlines():
        f = line.split()
        if len(f) == 3 and f[1] in 'tTwW':
            syms.append((int(f[0], 16), f[2]))
    addrs = [a for a, _ in syms]
    classes = {}
    for w in re.finditer(r'^icoh_writer pc=([0-9a-f]+) count=(\d+) exec=([0-9a-f]+)', log, re.M):
        pc, n, ex = int(w.group(1), 16), int(w.group(2)), int(w.group(3), 16)
        r = region(pc)
        if r == 'stub' and pc < patcher_end:
            who = 'jit-patcher'
        elif r != 'other':
            who = 'jit-' + r
        else:
            i = bisect.bisect_right(addrs, pc) - 1
            who = syms[i][1] if i >= 0 else 'unknown'
        k = '%s>%s' % (who, region(ex))
        classes[k] = classes.get(k, 0) + n
    cl = ';'.join('%s:%d' % (k, classes[k]) for k in sorted(classes)) or 'none'
    print(cl, m.group(2))


if __name__ == '__main__':
    main()
