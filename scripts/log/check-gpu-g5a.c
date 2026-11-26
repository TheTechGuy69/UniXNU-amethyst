// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for G5a (AmethystGpuG5a.h): the read gate, the survey order, its stop on a failed read or a fault, and the judgement.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG5a.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
static uint32_t gmu[0x68000 / 4];
static unsigned reads, names, fail_at;
static int g_read(void *c, unsigned w, uint32_t off, uint32_t *v) {(void)c; CHECK(w == 0); *v = gmu[off / 4]; return 0;}
static int g_write(void *c, unsigned w, uint32_t off, uint32_t v) {(void)c; (void)w; (void)off; (void)v; CHECK(!"the survey stores nothing"); return 1;}
static int g_bar(void *c) {(void)c; return 0;}
static void g_delay(void *c, unsigned us) {(void)c; (void)us;}
static uint64_t g_now(void *c) {(void)c; return 0;}
static const struct ag4f_io kGmu = {0, g_read, g_write, g_bar, g_delay, g_now, 0};
static int s_read(void *c, unsigned space, uint32_t off, uint32_t *v) {
    (void)c; CHECK(reads < AG5A_READS && ag5a_regs[reads].space == space && ag5a_regs[reads].offset == off && names == reads + 1);
    if (fail_at && reads + 1 == fail_at) return 1;
    *v = reads == AG5A_I_RBBM ? 1 : 0; ++reads; return 0;
}
static void s_name(void *c, unsigned i) {(void)c; CHECK(i == names); ++names;}
static const struct ag5a_io kIo = {0, s_read, s_name, &kGmu};
static void reset(struct ag5a_survey *v) {memset(v, 0, sizeof *v); v->enabled = 1; reads = names = fail_at = 0; memset(gmu, 0, sizeof gmu); gmu[0x47600 / 4] = 1;}
int main(void) {
    // the list: 2 CX_MISC, 15 GPU, 5 SMMU, every offset aligned and inside its window, none twice
    unsigned n[3] = {0, 0, 0};
    for (unsigned i = 0; i < AG5A_READS; ++i) {
        const struct ag5a_reg *r = &ag5a_regs[i];
        ++n[r->space];
        CHECK(!(r->offset & 3) && r->offset + 4 <= (r->space == AG5A_CX ? AG5A_CX_BYTES : 0x40000u));
        for (unsigned j = 0; j < i; ++j) CHECK(ag5a_regs[j].space != r->space || ag5a_regs[j].offset != r->offset);
    }
    CHECK(n[AG5A_CX] == 2 && n[AG5A_GPU] == 15 && n[AG5A_SMMU] == 5 && AG5A_CX_PHYS == 0x03d9e000ull);
    // the gate: enabled, request out and acked, GX last read on, not yet released
    struct ag5a_survey v; struct ag4f_guard f; reset(&v);
    for (unsigned bits = 0; bits < 32; ++bits) {
        memset(&f, 0, sizeof f);
        v.enabled = bits & 1; f.gx_on_seen = (bits >> 1) & 1; f.oob_requested = (bits >> 2) & 1; f.ack_seen = (bits >> 3) & 1; f.released = (bits >> 4) & 1;
        for (unsigned i = 0; i < AG5A_READS; ++i) CHECK(ag5a_read_allowed(&v, &f, ag5a_regs[i].space, ag5a_regs[i].offset) == (bits == 15));
    }
    memset(&f, 0, sizeof f); f.gx_on_seen = f.oob_requested = f.ack_seen = 1; v.enabled = 1;
    static const struct {unsigned s; uint32_t off;} bad[] = {{AG5A_CX, 0}, {AG5A_CX, 0x1004}, {AG5A_CX, 0x1018}, {AG5A_GPU, 0x4c}, {AG5A_GPU, 0x1000}, {AG5A_GPU, 0xf118},
        {AG5A_GPU, 0x3d004}, {AG5A_SMMU, 0}, {AG5A_SMMU, 0x21000}, {AG5A_SMMU, 0x804}, {3, 0x48}};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) CHECK(!ag5a_read_allowed(&v, &f, bad[i].s, bad[i].off));
    // the run: all 22 in order, each named first
    reset(&v); CHECK(ag5a_run(&kIo, &v) == 0 && v.done == AG5A_READS && reads == 22 && names == 22 && ag5a_check(&v) == 0 && ag5a_verdict(&v) == 1);
    // every read failing stops there
    for (unsigned k = 1; k <= AG5A_READS; ++k) {reset(&v); fail_at = k; CHECK(ag5a_run(&kIo, &v) == AG4F_IO && v.done == k - 1 && names == k && ag5a_check(&v) == 1 && ag5a_verdict(&v) == -58);}
    // a fault bit before the survey: nothing is read
    reset(&v); gmu[AG4F_AO_STATUS / 4] = 1; CHECK(ag5a_run(&kIo, &v) == AG4F_FAULT && reads == 0);
    // the judgement
    reset(&v); CHECK(ag5a_run(&kIo, &v) == 0);
    for (unsigned i = 0; i < AG5A_READS; ++i) {
        struct ag5a_survey w = v; w.value[i] ^= 2;
        const unsigned want = i == 0 ? 2 : i == AG5A_I_RBBM ? 4 : (i >= AG5A_I_CP_FIRST && i <= AG5A_I_CP_LAST) ? 8 : 0;
        CHECK(ag5a_check(&w) == want && ag5a_verdict(&w) == (want ? -58 : 1));
    }
    CHECK(!strcmp(ag5a_regs[AG5A_I_SQE_CNTL].name, "cp_sqe_cntl") && !strcmp(ag5a_regs[AG5A_I_CP_LAST].name, "cp_rb_wptr") && !strcmp(ag5a_regs[AG5A_I_RBBM].name, "rbbm_status"));
    printf("PASS check-gpu-g5a: 22 reads (2 CX_MISC, 15 GPU, 5 SMMU) only with GX on and the request held; no store; stops on a failed read or fault; judgement\n");
    return 0;
}
