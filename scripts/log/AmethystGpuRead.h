// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G1 (PLAN-gpu-G1.md): the read-only register survey as a pure function, host-tested by check-gpu-read.c.
// Exactly 11 reads, in this order. Values and sources are GpuPowerBoard.h's (asteroids e12eb61, re-checked against volcano.dtsi);
// check-gpu-read.c asserts they equal GpuPowerBoard.h's macros. Only three windows exist here: the GPU SMMU (0x3da0000) and the GPU
// core (0x3d00000) are not in the table, so this code cannot map or read them. There is no write callback.
#ifndef AMETHYST_GPU_READ_H
#define AMETHYST_GPU_READ_H
#include <stdint.h>

enum {AGR_WIN_GCC_GPU = 0, AGR_WIN_GCC_VOTE = 1, AGR_WIN_GPUCC = 2, AGR_WINDOWS = 3};
static const uint64_t agr_window_phys[AGR_WINDOWS] = {0x00171000ull, 0x00152000ull, 0x03d90000ull};
static const uint32_t agr_window_bytes[AGR_WINDOWS] = {0x1000u, 0x1000u, 0x9800u};

struct agr_reg {unsigned window; uint32_t offset;};
#define AGR_GCC_READS 5u
#define AGR_CC_READS 6u
#define AGR_READS (AGR_GCC_READS + AGR_CC_READS)
// 1-5: GCC (always clocked; ShengUfs and touch 1b/1c read GCC every boot).
// 6-11: GPUCC, only after read 1 shows gcc_gpu_cfg_ahb_clk enabled and running (the GPUCC register interface clock).
static const struct agr_reg agr_regs[AGR_READS] = {
    {AGR_WIN_GCC_GPU, 0x004},   // gcc_gpu_cfg_ahb_clk
    {AGR_WIN_GCC_GPU, 0x010},   // gcc_gpu_memnoc_gfx_clk
    {AGR_WIN_GCC_GPU, 0x018},   // gcc_gpu_snoc_dvm_gfx_clk
    {AGR_WIN_GCC_GPU, 0x15c},   // gcc_ddrss_gpu_axi_clk
    {AGR_WIN_GCC_VOTE, 0x000},  // GPLL0 vote
    {AGR_WIN_GPUCC, 0x9080},    // CX GDSCR
    {AGR_WIN_GPUCC, 0x9094},    // CX GDS hw-ctrl status
    {AGR_WIN_GPUCC, 0x905c},    // GX GDSCR
    {AGR_WIN_GPUCC, 0x90bc},    // gpu_cc_ahb_clk
    {AGR_WIN_GPUCC, 0x7000},    // gpu_cc_hlos1_vote_gpu_smmu_clk
    {AGR_WIN_GPUCC, 0x90d4},    // gpu_cc_cx_gmu_clk
};
#define AGR_CBCR_ENABLE (1u << 0)
#define AGR_CBCR_CLK_OFF (1u << 31)
// GPUCC is read only when gcc_gpu_cfg_ahb_clk is enabled AND not reporting CLK_OFF (stricter than GpuPowerBoard.h's enable-only test).
static inline int agr_cc_allowed(uint32_t cfg_ahb) {return (cfg_ahb & AGR_CBCR_ENABLE) && !(cfg_ahb & AGR_CBCR_CLK_OFF);}

// verdict: 1 PASS (all 11 read); 0 not run; -1 a window is not mapped; -2 a GCC read failed; -3 the interface clock is off (GPUCC
// skipped, nothing more read); -4 a GPUCC read failed.
struct agr_result {uint32_t v[AGR_READS]; unsigned reads; int verdict;};
typedef int (*agr_reader)(void *ctx, unsigned window, uint32_t offset, uint32_t *out);   // 0 on success

static inline void agr_run(agr_reader rd, void *ctx, unsigned have, struct agr_result *r) {
    for (unsigned i = 0; i < AGR_READS; ++i) r->v[i] = 0;
    r->reads = 0; r->verdict = 0;
    if ((have & 7u) != 7u) {r->verdict = -1; return;}
    for (unsigned i = 0; i < AGR_GCC_READS; ++i) {
        if (rd(ctx, agr_regs[i].window, agr_regs[i].offset, &r->v[i])) {r->verdict = -2; return;}
        ++r->reads;
    }
    if (!agr_cc_allowed(r->v[0])) {r->verdict = -3; return;}
    for (unsigned i = AGR_GCC_READS; i < AGR_READS; ++i) {
        if (rd(ctx, agr_regs[i].window, agr_regs[i].offset, &r->v[i])) {r->verdict = -4; return;}
        ++r->reads;
    }
    r->verdict = 1;
}
#endif
