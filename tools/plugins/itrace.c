/*
 * itrace: QEMU TCG plugin that writes the sequence of executed translation
 * blocks as (guest pc, size in bytes) pairs of little-endian uint32 to a
 * file, for offline instruction-cache layout studies (see layoutsim.c).
 *
 *   -plugin libitrace.so,out=PATH[,skip=N][,max=M]
 * skip=N   do not write the first N block executions (warm-up); the count
 *          of all executions is printed at exit, so a run with the warm-up
 *          only gives N for the real run (emulation is deterministic).
 * max=M    stop writing after M records.
 *
 * License: GNU GPL, version 2 or later (QEMU plugin API).
 */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include <qemu-plugin.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

static FILE *out;
static uint64_t seen, skip, written, max = UINT64_MAX;
static uint32_t buf[2 * 65536];
static size_t nbuf;

static void flush(void)
{
    if (out && nbuf) fwrite(buf, sizeof(uint32_t), nbuf, out);
    nbuf = 0;
}

static void tb_exec(unsigned int cpu, void *udata)
{
    uintptr_t v = (uintptr_t) udata;
    if (seen++ < skip || written >= max) return;
    written++;
    buf[nbuf++] = (uint32_t) (v >> 16);           /* pc >> 0 stored below */
    buf[nbuf++] = (uint32_t) (v & 0xffff);
    if (nbuf == sizeof(buf) / sizeof(buf[0])) flush();
}

static void tb_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
    uint64_t pc = qemu_plugin_tb_vaddr(tb);
    size_t n = qemu_plugin_tb_n_insns(tb);
    uint64_t bytes = 0;
    for (size_t i = 0; i < n; i++)
        bytes += qemu_plugin_insn_size(qemu_plugin_tb_get_insn(tb, i));
    uintptr_t v = ((uintptr_t) (uint32_t) pc << 16) | (bytes & 0xffff);
    qemu_plugin_register_vcpu_tb_exec_cb(tb, tb_exec, QEMU_PLUGIN_CB_NO_REGS,
                                         (void *) v);
}

static void at_exit(qemu_plugin_id_t id, void *p)
{
    char msg[128];
    flush();
    if (out) fclose(out);
    snprintf(msg, sizeof msg, "itrace: executions=%" PRIu64 " written=%" PRIu64 "\n",
             seen, written);
    qemu_plugin_outs(msg);
}

QEMU_PLUGIN_EXPORT
int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info,
                        int argc, char **argv)
{
    if (sizeof(uintptr_t) < 8) { fprintf(stderr, "itrace: 64-bit host needed\n"); return -1; }
    for (int i = 0; i < argc; i++) {
        if (!strncmp(argv[i], "out=", 4)) out = fopen(argv[i] + 4, "wb");
        else if (!strncmp(argv[i], "skip=", 5)) skip = strtoull(argv[i] + 5, NULL, 0);
        else if (!strncmp(argv[i], "max=", 4)) max = strtoull(argv[i] + 4, NULL, 0);
        else { fprintf(stderr, "itrace: bad option %s\n", argv[i]); return -1; }
    }
    qemu_plugin_register_vcpu_tb_trans_cb(id, tb_trans);
    qemu_plugin_register_atexit_cb(id, at_exit, NULL);
    return 0;
}
