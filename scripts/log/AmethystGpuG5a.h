// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G5a (PLAN-gpu-G5.md section 3): mode 13, sheng-gpu-power=13. READ ONLY. G4f's sequence with a survey run while the OOB GPU_SET request is
// held (after GX has read ON twice, before the release), then G5-0's power-down. NO store beyond G5-0's 185.
// The reads: CX_MISC's two software-fuse words (first reads of CX_MISC), 15 GPU-block registers (upstream's gpb_gpu_survey list and
// RBBM_SECVID_TRUST_CNTL), and 5 words of the GPU SMMU (what G5b needs). Each read is named in the log before it is made: a hang or abort names it.
// Gates: a GPU-block read needs the last PWR_CLK_STATUS read to show GX on and the request held; nothing outside the lists is readable.
// Host-tested by check-gpu-g5a.c and, through the real probe, check-gpu-chain.cpp.
#ifndef AMETHYST_GPU_G5A_H
#define AMETHYST_GPU_G5A_H
#include <stdint.h>
#include "AmethystGpuG5.h"

enum {AG5A_CX, AG5A_GPU, AG5A_SMMU};
#define AG5A_CX_PHYS 0x03d9e000ull
#define AG5A_CX_BYTES 0x2000u
struct ag5a_reg {unsigned space; uint32_t offset; const char *name;};
#define AG5A_READS 22u
static const struct ag5a_reg ag5a_regs[AG5A_READS] = {
    {AG5A_CX, 0x1000u, "cx_misc sw_fuse_value"}, {AG5A_CX, 0x1014u, "cx_misc sw_fuse_freq_limit"},
    {AG5A_GPU, 0x00048u, "rbbm_status"}, {AG5A_GPU, 0x001a8u, "rbbm_int_0_status"}, {AG5A_GPU, 0x001c4u, "rbbm_sw_fuse_int_status"},
    {AG5A_GPU, 0x00028u, "rbbm_gbif_halt"}, {AG5A_GPU, 0x0f114u, "gbif_halt"}, {AG5A_GPU, 0x3e00cu, "secvid_tsb_cntl"},
    {AG5A_GPU, 0x02054u, "cp_sqe_cntl"}, {AG5A_GPU, 0x02058u, "cp_sqe_base_lo"}, {AG5A_GPU, 0x0205cu, "cp_sqe_base_hi"}, {AG5A_GPU, 0x02000u, "cp_rb_base"},
    {AG5A_GPU, 0x02018u, "cp_rb_rptr"}, {AG5A_GPU, 0x0201cu, "cp_rb_wptr"}, {AG5A_GPU, 0x02070u, "cp_aperture"}, {AG5A_GPU, 0x022d4u, "cp_int_status_global"},
    {AG5A_GPU, 0x3d000u, "secvid_trust_cntl"},
    {AG5A_SMMU, 0x00048u, "smmu_gfsr"}, {AG5A_SMMU, 0x00800u, "smmu_smr0"}, {AG5A_SMMU, 0x00c00u, "smmu_s2cr0"}, {AG5A_SMMU, 0x20000u, "smmu_cb0_sctlr"},
    {AG5A_SMMU, 0x20058u, "smmu_cb0_fsr"},
};
#define AG5A_I_FUSE 0u
#define AG5A_I_RBBM 2u
#define AG5A_I_SQE_CNTL 8u
#define AG5A_I_CP_FIRST 8u     // cp_sqe_cntl .. cp_rb_wptr: at reset values (0)
#define AG5A_I_CP_LAST 13u

struct ag5a_survey {
    unsigned enabled;                 // set by the probe for mode 13
    unsigned done;                    // reads made
    uint32_t value[AG5A_READS];
    unsigned refused;
};
// May entry i be read now? GX must read on with our request held (the guard's own evidence), for every space: the survey is taken with GX on.
static inline int ag5a_read_allowed(struct ag5a_survey *v, const struct ag4f_guard *g, unsigned space, uint32_t offset) {
    if (v->enabled && g->gx_on_seen && g->oob_requested && g->ack_seen && !g->released)
        for (unsigned i = 0; i < AG5A_READS; ++i) if (ag5a_regs[i].space == space && ag5a_regs[i].offset == offset) return 1;
    ++v->refused;
    return 0;
}
struct ag5a_io {
    void *cookie;
    int (*read32)(void *, unsigned space, uint32_t offset, uint32_t *out);   // 0 on success; asks ag5a_read_allowed
    void (*name)(void *, unsigned index);                                    // before each read
    const struct ag4f_io *gmu;                                               // for the health checks
};
// 0, or AG4F_IO / AG4F_FAULT: a failed access or a fault bit stops the survey (and G4f's sequence takes its clean stop).
static inline unsigned ag5a_run(const struct ag5a_io *io, struct ag5a_survey *v) {
    unsigned e = ag4f_health(io->gmu, 0, 0);
    if (e) return e;
    for (unsigned i = 0; i < AG5A_READS; ++i) {
        if (io->name) io->name(io->cookie, i);
        if (io->read32(io->cookie, ag5a_regs[i].space, ag5a_regs[i].offset, &v->value[i])) return AG4F_IO;
        ++v->done;
    }
    return ag4f_health(io->gmu, 0, 0);
}
// Which expectations fail (bit mask): 1 not all read, 2 SW fuse not 0, 4 RBBM_STATUS not 1, 8 a CP register not at its reset value.
// The other values are reported, not judged.
static inline unsigned ag5a_check(const struct ag5a_survey *v) {
    unsigned bad = 0;
    if (v->done != AG5A_READS) return 1;
    if (v->value[AG5A_I_FUSE]) bad |= 2;
    if (v->value[AG5A_I_RBBM] != 1u) bad |= 4;
    for (unsigned i = AG5A_I_CP_FIRST; i <= AG5A_I_CP_LAST; ++i) if (v->value[i]) bad |= 8;
    return bad;
}
// ---- verdict, after the power-down's own verdict was 1: 1 PASS, -58 a checked value differs from the expectation (the power-down did run) ----
static inline int ag5a_verdict(const struct ag5a_survey *v) {return ag5a_check(v) ? -58 : 1;}
#endif
