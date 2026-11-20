// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for AmethystGpuRead.h (G1). Build: cc -I. -I<NativeAdreno> check-gpu-read.c (GpuPowerBoard.h for the cross-check).
#include <stdio.h>
#include "AmethystGpuRead.h"
#include "GpuPowerBoard.h"
static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

struct sim {uint32_t cfg_ahb; unsigned calls, fail_at; unsigned seen_window[16]; uint32_t seen_offset[16];};
static int rd(void *c, unsigned w, uint32_t off, uint32_t *out) {
    struct sim *s = c;
    if (s->calls < 16) {s->seen_window[s->calls] = w; s->seen_offset[s->calls] = off;}
    if (++s->calls == s->fail_at) return -1;
    *out = (w == AGR_WIN_GCC_GPU && off == 0x004) ? s->cfg_ahb : 0x1000u + off;
    return 0;
}
int main(void) {
    // The table equals GpuPowerBoard.h (the source of every offset), window by window.
    CHECK(agr_window_phys[AGR_WIN_GCC_GPU] == GPB_GCC_GPU_PAGE && agr_window_phys[AGR_WIN_GCC_VOTE] == GPB_GCC_VOTE_PAGE);
    CHECK(agr_window_phys[AGR_WIN_GPUCC] == GPB_GPUCC_BASE && agr_window_bytes[AGR_WIN_GPUCC] == GPB_GPUCC_SIZE);
    const uint32_t expect[AGR_READS] = {GPB_GCC_GPU_CFG_AHB, GPB_GCC_GPU_MEMNOC_GFX, GPB_GCC_GPU_SNOC_DVM_GFX, GPB_GCC_DDRSS_GPU_AXI,
        GPB_GCC_PLL_VOTE, GPB_CC_CX_GDSCR, GPB_CC_CX_GDS_HW_CTRL, GPB_CC_GX_GDSCR, GPB_CC_AHB_CLK, GPB_CC_SMMU_VOTE_CLK, GPB_CC_CX_GMU_CLK};
    for (unsigned i = 0; i < AGR_READS; ++i) {
        CHECK(agr_regs[i].offset == expect[i]);
        CHECK(agr_regs[i].offset + 4 <= agr_window_bytes[agr_regs[i].window] && !(agr_regs[i].offset & 3));
        CHECK(agr_regs[i].window == (i < 4 ? AGR_WIN_GCC_GPU : i == 4 ? AGR_WIN_GCC_VOTE : AGR_WIN_GPUCC));
    }
    // No window is the GPU SMMU or the GPU core.
    for (unsigned w = 0; w < AGR_WINDOWS; ++w) CHECK(agr_window_phys[w] != GPB_SMMU_BASE && agr_window_phys[w] != GPB_GPU_BASE);
    struct agr_result r;
    // V31's value (enabled, running): all 11, in table order, verdict PASS.
    struct sim s = {.cfg_ahb = 0x00000001u};
    agr_run(rd, &s, 7, &r);
    CHECK(r.verdict == 1 && r.reads == 11 && s.calls == 11);
    for (unsigned i = 0; i < 11; ++i) CHECK(s.seen_window[i] == agr_regs[i].window && s.seen_offset[i] == agr_regs[i].offset);
    // Interface clock disabled, or enabled but CLK_OFF: only the 5 GCC reads, no GPUCC access.
    struct sim off = {.cfg_ahb = 0}; agr_run(rd, &off, 7, &r); CHECK(r.verdict == -3 && off.calls == 5);
    struct sim halted = {.cfg_ahb = 0x80000001u}; agr_run(rd, &halted, 7, &r); CHECK(r.verdict == -3 && halted.calls == 5);
    // A missing window: nothing read. A failed read stops the sequence there.
    struct sim none = {.cfg_ahb = 1}; agr_run(rd, &none, 3, &r); CHECK(r.verdict == -1 && none.calls == 0);
    struct sim gfail = {.cfg_ahb = 1, .fail_at = 2}; agr_run(rd, &gfail, 7, &r); CHECK(r.verdict == -2 && gfail.calls == 2);
    struct sim cfail = {.cfg_ahb = 1, .fail_at = 7}; agr_run(rd, &cfail, 7, &r); CHECK(r.verdict == -4 && cfail.calls == 7);
    if (!failures) printf("PASS: gpu read (11 offsets = GpuPowerBoard.h, GPUCC only after the interface clock, no SMMU/GPU window)\n");
    return failures != 0;
}
