// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G4c (PLAN-gpu-G4.md): mode 8, sheng-gpu-power=8, READ ONLY. Pure helpers host-tested by check-gpu-g4c.c.
// Mode 8 = mode 7 (G2 stores, SMMU survey, pool, G3c context, G4a survey, G4b clock bring-up: all unchanged) + reads only:
//   1 diagnostics in the already-mapped GPUCC window: raw words around the critical branches and the three registers that read 0 after their
//     enable-bit store (0x9008, 0x9010, 0x90bc), re-read after 1 ms and 10 ms;
//   2 THE CLOCK GATE: the GMU's clocks are re-read in THIS boot: gpu_cc_cx_gmu_clk 0x90d4, gpu_cc_cxo_clk 0x90e4, gpu_cc_hub_cx_int_clk 0x90e8 and the GCC
//     memnoc and DDRSS-GPU-AXI branches must read ENABLED (bit 0) with CLK_OFF (bit 31) clear; gpu_cc_ahb_clk 0x90bc (the GMU AHB interface) must read
//     with CLK_OFF clear (G4c2: the first G4c showed it reads exactly 0 and ignores the enable bit). A clock that fails stops the stage with a verdict and
//     the GMU and RSCC windows are NOT mapped and NOT touched;
//   3 only if the gate passed: map the GMU (0x3d37000 + 0x68000) and RSCC (0x3d50000 + 0x10000) windows uncached and read 16 GMU words and RSCC
//     SEQ_BUSY_DRV0 (gpb_read_gmu_state, V40's code), through an Io whose write callback refuses everything.
#ifndef AMETHYST_GPU_G4C_H
#define AMETHYST_GPU_G4C_H
#include <stdint.h>
#include "GpuPowerBoard.h"

#define AG4C_CLOCKS 6u
struct ag4c_clk {const char *name; unsigned window; uint32_t offset; unsigned off_only;};   // off_only: ON = CLK_OFF (bit 31) clear (owner decision, G4c2)
static const struct ag4c_clk ag4c_clocks[AG4C_CLOCKS] = {
    {"gmu", GPB_WIN_GPUCC, 0x90d4, 0}, {"ahb", GPB_WIN_GPUCC, 0x90bc, 1}, {"cxo", GPB_WIN_GPUCC, 0x90e4, 0}, {"hubcx", GPB_WIN_GPUCC, 0x90e8, 0},
    {"gcc-memnoc", GPB_WIN_GCC_GPU, 0x010, 0}, {"gcc-axi", GPB_WIN_GCC_GPU, 0x15c, 0},
};
// diagnostics (GPUCC, read only): the branches around 0x9008/0x9010, the GX AHB FF and sleep clocks, ahb and its neighbours, the cb and rscc-hub branches
#define AG4C_DIAG 17u
static const uint32_t ag4c_diag[AG4C_DIAG] = {0x9000, 0x9004, 0x9008, 0x900c, 0x9010, 0x9014, 0x9060, 0x9064, 0x9068, 0x90b8, 0x90bc, 0x90c0, 0x90cc,
                                              0x93a4, 0x93a8, 0x942c, 0x9474};
#define AG4C_WATCH 3u
static const uint32_t ag4c_watch[AG4C_WATCH] = {0x9008, 0x9010, 0x90bc};   // re-read after 1 ms and 10 ms
static inline int ag4c_clock_on(uint32_t cbcr) {return (cbcr & 1u) && !(cbcr & 0x80000000u);}
// The gate's test for clock i. gpu_cc_ahb_clk (0x90bc, BRANCH_HALT_DELAY, enable bit not retained on this phone: G4c log, reads 0 while truly gated
// branches of that page read 0x80000000) is ON when CLK_OFF is clear; the other five need the enable bit as well.
static inline int ag4c_clock_ok(unsigned i, uint32_t cbcr) {return ag4c_clocks[i].off_only ? !(cbcr & 0x80000000u) : ag4c_clock_on(cbcr);}
// Reads the six clocks. Returns -1 on a read error, else the mask of clocks that are not ON (0 = all on). v[] gets the raw words.
static inline int ag4c_gate(const struct gpb_io *io, uint32_t v[AG4C_CLOCKS]) {
    int off = 0;
    for (unsigned i = 0; i < AG4C_CLOCKS; ++i) {
        v[i] = 0;
        if (io->read32(io->cookie, ag4c_clocks[i].window, ag4c_clocks[i].offset, &v[i])) return -1;
        if (!ag4c_clock_ok(i, v[i])) off |= 1 << i;
    }
    return off;
}
// Verdict (Home gate): 1 PASS = the clock gate passed, both windows mapped, the 17 reads done, the GMU's preconditions hold (CM3 in reset, RSCC idle,
// no stale HFI ready, no fatal bits). -61 a GMU clock reads off or 0 (windows untouched); -62 a window could not be mapped; -63 a read error;
// -64 the GMU/RSCC state is read but not the clean cold-start state (gpb_gmu_state_text names it).
static inline int ag4c_verdict(int clock_offmask, int mapped, const struct gpb_gmu_state *g) {
    if (clock_offmask < 0) return -63;
    if (clock_offmask) return -61;
    if (!mapped) return -62;
    if (!g->done || g->io_error) return -63;
    if (g->gate) return -64;
    return 1;
}
#endif
