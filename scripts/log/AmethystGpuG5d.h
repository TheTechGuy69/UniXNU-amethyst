// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G5d (PLAN-gpu-G5.md section 6): mode 17, sheng-gpu-power=17. a8xx hw_init: upstream's own gpb_hw_init (GpuPowerBoard.h, unchanged), from the
// aperture clear to the interrupt masks, while G4f's GX request is held, after G5c's SQE copy; then the release and G5-0's power-down.
// 203 device stores, each the next entry of AmethystGpuG5dTable.h (window, offset, value); 14 allowed reads. Before every access (store or read) the
// health and GX-on state are checked, and the probe announces it (log line, log flush, framebuffer text) so that a hang, panic or reset names it.
// The 8 read-back registers are all reported. Upstream saw 1 mismatch (which one is not recorded): up to 1 passes.
// Host-tested by check-gpu-g5d.c and, through the real probe, check-gpu-chain.cpp.
#ifndef AMETHYST_GPU_G5D_H
#define AMETHYST_GPU_G5D_H
#include <stdint.h>
#include "GpuPowerBoard.h"
#include "AmethystGpuG5dTable.h"

#define AG5E_XOCLK0 GPB_GMU_REG(A810_GMU_CX_GMU_POWER_COUNTER_SELECT_XOCLK_0)
#define AG5E_READS 14u
#define AG5E_MAX_MISMATCHES 1u
static const char *const ag5e_check_name[GPB_HW_CHECKS] = {"perfctr_busy_masked", "uche_trap_base_lo", "uche_trap_base_hi", "bicubic_weight_1", "uche_client_pf",
                                                           "cp_protect_global_0", "rbbm_int_0_mask", "gmu_cx_busy_mask"};
struct ag5e_guard {
    unsigned enabled, next;                 // next: stores allowed so far
    unsigned refused, reads, reads_refused;
    unsigned xoclk0_seen;
    uint32_t xoclk0;
    unsigned first_refused_window;
    uint32_t first_refused_offset, first_refused_value;
};
static inline int ag5e_refuse(struct ag5e_guard *g, unsigned window, uint32_t offset, uint32_t value) {
    if (!g->refused++) {g->first_refused_window = window; g->first_refused_offset = offset; g->first_refused_value = value;}
    return 0;
}
// 1: the store may reach the bus.
static inline int ag5e_write_allowed(struct ag5e_guard *g, unsigned window, uint32_t offset, uint32_t value) {
    if (!g->enabled || g->refused || g->next >= AG5E_WRITES) return ag5e_refuse(g, window, offset, value);
    const uint32_t *e = ag5e_table[g->next];
    if (window != e[0] || offset != e[1]) return ag5e_refuse(g, window, offset, value);
    if (window == GPB_WIN_GMU && offset == AG5E_XOCLK0) {
        if (!g->xoclk0_seen || value != ((g->xoclk0 & ~0xffu) | (e[2] & 0xffu))) return ag5e_refuse(g, window, offset, value);
    } else if (value != e[2]) return ag5e_refuse(g, window, offset, value);
    ++g->next;
    return 1;
}
static inline int ag5e_read_listed(unsigned window, uint32_t offset) {
    if (window == GPB_WIN_GPU && (offset == GPB_GPU_REG(A810_GBIF_HALT) || offset == GPB_GPU_REG(A810_RBBM_GBIF_HALT) || offset == GPB_GPU_REG(A810_RBBM_STATUS) ||
                                  offset == GPB_GPU_REG(A810_RBBM_INT_0_STATUS) || offset == GPB_GPU_REG(A810_CP_INTERRUPT_STATUS_GLOBAL)))
        return 1;
    if (window == GPB_WIN_GMU && offset == AG5E_XOCLK0) return 1;
    for (unsigned i = 0; i < GPB_HW_CHECKS; ++i) if (window == gpb_hw_check[i][0] && offset == gpb_hw_check[i][1]) return 1;
    return 0;
}
static inline int ag5e_read_allowed(struct ag5e_guard *g, unsigned window, uint32_t offset) {
    if (g->enabled && !g->refused && g->reads < AG5E_READS && ag5e_read_listed(window, offset)) {++g->reads; return 1;}
    ++g->reads_refused;
    return 0;
}
enum {AG5E_OK, AG5E_IO, AG5E_FAULT, AG5E_GX_OFF, AG5E_REFUSED};
static const char *const ag5e_stop_text[] = {"ok", "io", "fault", "gx-off", "refused"};
struct ag5e_result {
    unsigned ran, stop;
    struct gpb_hw hw;
    unsigned flushes, flush_failed, no_screen;   // filled by the probe's announce
};
struct ag5e_io {
    void *cookie;
    unsigned (*gate)(void *);                                                     // AG5E_OK, or why no access may be made now
    int (*read32)(void *, unsigned window, uint32_t offset, uint32_t *out);       // 0 on success; asks ag5e_read_allowed, announces first
    int (*write32)(void *, unsigned window, uint32_t offset, uint32_t value);     // 0 on success; asks ag5e_write_allowed, announces first
};
struct ag5e_run_state {const struct ag5e_io *io; struct ag5e_guard *g; struct ag5e_result *r;};
static inline int ag5e_read_step(void *cookie, unsigned window, uint32_t offset, uint32_t *out) {
    struct ag5e_run_state *s = (struct ag5e_run_state *)cookie;
    if ((s->r->stop = s->io->gate(s->io->cookie))) return 1;
    const unsigned refused = s->g->reads_refused;
    if (s->io->read32(s->io->cookie, window, offset, out)) {s->r->stop = s->g->reads_refused != refused ? AG5E_REFUSED : AG5E_IO; return 1;}
    if (window == GPB_WIN_GMU && offset == AG5E_XOCLK0) {s->g->xoclk0 = *out; s->g->xoclk0_seen = 1;}
    return 0;
}
static inline int ag5e_write_step(void *cookie, unsigned window, uint32_t offset, uint32_t value) {
    struct ag5e_run_state *s = (struct ag5e_run_state *)cookie;
    if ((s->r->stop = s->io->gate(s->io->cookie))) return 1;
    const unsigned refused = s->g->refused;
    if (s->io->write32(s->io->cookie, window, offset, value)) {s->r->stop = s->g->refused != refused ? AG5E_REFUSED : AG5E_IO; return 1;}
    return 0;
}
static inline void ag5e_run(const struct ag5e_io *io, struct ag5e_guard *g, struct ag5e_result *r) {
    struct ag5e_run_state s = {io, g, r};
    const struct gpb_gx_io hw = {&s, ag5e_read_step, ag5e_write_step, 0, 0};
    r->ran = 1;
    gpb_hw_init(&hw, &r->hw);
}
// ---- verdict, after the earlier stages' verdicts were 1 ----
// 1 PASS; -80 not run; -81 the guard refused an access; -82 a failed access or a GMU fault; -83 GX read off; -84 more than 1 read-back mismatch;
// -85 the sequence did not complete; -86 no framebuffer to show the accesses on (nothing written).
static inline int ag5e_verdict(const struct ag5e_guard *g, const struct ag5e_result *r) {
    if (r->no_screen) return -86;
    if (!r->ran) return -80;
    if (r->stop == AG5E_REFUSED || g->refused || g->reads_refused) return -81;
    if (r->stop == AG5E_IO || r->stop == AG5E_FAULT) return -82;
    if (r->stop == AG5E_GX_OFF) return -83;
    if (r->hw.step != 9u || r->hw.failed || r->hw.writes != AG5E_WRITES || g->next != AG5E_WRITES || g->reads != AG5E_READS) return -85;
    if (r->hw.mismatches > AG5E_MAX_MISMATCHES) return -84;
    return 1;
}
#endif
