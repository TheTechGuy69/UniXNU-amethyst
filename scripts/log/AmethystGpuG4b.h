// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G4b (PLAN-gpu-G4.md): mode 7, sheng-gpu-power=7: the GMU clock bring-up of GpuPowerBoard.h (gpb_gmu_clocks_on, V40's code) with every
// store behind the guard below. Pure functions, host-tested by check-gpu-g4b.c.
// Mode 7 = mode 6 (unchanged, read only) + at most 34 stores, all 32-bit, only in the GCC GPLL0 vote word and GPUCC, in this order (each entry
// optional only where marked; skipping is allowed, reordering or any other store is not):
//   0   GCC vote word (window 1, offset 0, 0x152000): read | 0x18000 (gpu gpll0 and gpll0_div votes; V39 0x0060257f -> 0x0061a57f)
//   1-7 seven critical GPUCC branches 0x93a4 0x9008 0x9010 0x9064 0x93a8 0x9004 0x90cc: read | 1, only those that read disabled (V39: two of seven)
//   8-17 PLL0 configuration (GPUCC +0x10 0x44440024, +0x14 0x7555, +0x20 0x20485699, +0x24 0x00182261, +0x28 0x82aa299c, +0x18 0x400, +0x1c 0x5,
//        +0x30 0x3, +0x34 0x9000, +0x38 0x34), 18-20 MODE &= ~1, OPMODE = 0, MODE |= 4, 21-24 MODE |= 4, OPMODE = 1, USER_CTL |= 7, MODE |= 1
//        (the whole PLL block is skipped when PLL0 already runs; V39: PLL0 off, so it runs)
//   25-28 HUB RCG: 0x93ec |= 2, 0x93f0 = (read & ~0x103f1f) | 0x505, 0x93ec |= 1, 0x93ec &= ~2
//   29-32 GMU RCG: 0x9318 |= 2, 0x931c = (read & ~0x103f1f) | 0x201, 0x9318 |= 1, 0x9318 &= ~2
//   33  gpu_cc_ahb_clk 0x90bc |= 1
// A read-modify-write entry's value must equal the guard's last read of that register (the sequence reads it immediately before). Nothing else:
// no GX_GDSCR (0x905c), CX GDSCR, no other GPUCC or GCC offset, no GMU, RSCC, PDC, RPMh, SMMU or GPU-block window (windows 0-2 only). There is no
// recovery store: on a timeout the sequence stops and leaves the state as it is (owner decision, as for G2).
#ifndef AMETHYST_GPU_G4B_H
#define AMETHYST_GPU_G4B_H
#include <stdint.h>
#include "GpuPowerBoard.h"

#define AG4B_MAX_STORES 34u
#define AG4B_ENTRIES 34u
#define AG4B_READS 64u
enum {AG4B_CONST = 0, AG4B_RMW = 1};
struct ag4b_entry {uint8_t window, kind, optional; uint32_t offset, a, b;};   // CONST: value == a. RMW: value == ((last_read & ~a) | b)
#define AG4B_RCG_MASK 0x103f1fu   // GPB_RCG_CFG_MASK
#define E_(w, o, k, opt, a, b) {w, k, opt, o, a, b}
static const struct ag4b_entry ag4b_plan[AG4B_ENTRIES] = {
    E_(1, 0x0, AG4B_RMW, 0, 0, 0x18000u),
    E_(2, 0x93a4, AG4B_RMW, 1, 0, 1), E_(2, 0x9008, AG4B_RMW, 1, 0, 1), E_(2, 0x9010, AG4B_RMW, 1, 0, 1), E_(2, 0x9064, AG4B_RMW, 1, 0, 1),
    E_(2, 0x93a8, AG4B_RMW, 1, 0, 1), E_(2, 0x9004, AG4B_RMW, 1, 0, 1), E_(2, 0x90cc, AG4B_RMW, 1, 0, 1),
    E_(2, 0x10, AG4B_CONST, 1, 0x44440024u, 0), E_(2, 0x14, AG4B_CONST, 1, 0x7555u, 0), E_(2, 0x20, AG4B_CONST, 1, 0x20485699u, 0),
    E_(2, 0x24, AG4B_CONST, 1, 0x00182261u, 0), E_(2, 0x28, AG4B_CONST, 1, 0x82aa299cu, 0), E_(2, 0x18, AG4B_CONST, 1, 0x400u, 0),
    E_(2, 0x1c, AG4B_CONST, 1, 0x5u, 0), E_(2, 0x30, AG4B_CONST, 1, 0x3u, 0), E_(2, 0x34, AG4B_CONST, 1, 0x9000u, 0), E_(2, 0x38, AG4B_CONST, 1, 0x34u, 0),
    E_(2, 0x0, AG4B_RMW, 1, 1, 0), E_(2, 0x4, AG4B_CONST, 1, 0, 0), E_(2, 0x0, AG4B_RMW, 1, 0, 4),
    E_(2, 0x0, AG4B_RMW, 1, 0, 4), E_(2, 0x4, AG4B_CONST, 1, 1, 0), E_(2, 0x18, AG4B_RMW, 1, 0, 7), E_(2, 0x0, AG4B_RMW, 1, 0, 1),
    E_(2, 0x93ec, AG4B_RMW, 0, 0, 2), E_(2, 0x93f0, AG4B_RMW, 0, AG4B_RCG_MASK, 0x505), E_(2, 0x93ec, AG4B_RMW, 0, 0, 1), E_(2, 0x93ec, AG4B_RMW, 0, 2, 0),
    E_(2, 0x9318, AG4B_RMW, 0, 0, 2), E_(2, 0x931c, AG4B_RMW, 0, AG4B_RCG_MASK, 0x201), E_(2, 0x9318, AG4B_RMW, 0, 0, 1), E_(2, 0x9318, AG4B_RMW, 0, 2, 0),
    E_(2, 0x90bc, AG4B_RMW, 0, 0, 1),
};
#undef E_
static const uint32_t ag4b_window_bytes[3] = {0x1000u, 0x1000u, 0x9800u};   // GCC GPU page, GCC vote page, GPUCC (as the probe maps them)

struct ag4b_guard {
    unsigned next;                                  // first plan entry still allowed
    unsigned stores, refused;
    unsigned nreads, rr;                            // last-read table
    struct {uint8_t window; uint32_t offset, value;} read[AG4B_READS];
    uint8_t first_refused_window; uint32_t first_refused_offset, first_refused_value;
};
static inline void ag4b_note_read(struct ag4b_guard *g, unsigned window, uint32_t offset, uint32_t value) {
    for (unsigned i = 0; i < g->nreads; ++i)
        if (g->read[i].window == window && g->read[i].offset == offset) {g->read[i].value = value; return;}
    unsigned at = g->nreads < AG4B_READS ? g->nreads++ : (g->rr++ % AG4B_READS);
    g->read[at].window = (uint8_t)window; g->read[at].offset = offset; g->read[at].value = value;
}
static inline int ag4b_refuse(struct ag4b_guard *g, unsigned window, uint32_t offset, uint32_t value) {
    if (!g->refused++) {g->first_refused_window = (uint8_t)window; g->first_refused_offset = offset; g->first_refused_value = value;}
    return 0;
}
// 1: the store may be performed (state advanced); 0: refused, the caller must not touch the register.
static inline int ag4b_allow(struct ag4b_guard *g, unsigned window, uint32_t offset, uint32_t value) {
    if (window > 2 || (offset & 3) || offset > ag4b_window_bytes[window] - 4 || g->stores >= AG4B_MAX_STORES) return ag4b_refuse(g, window, offset, value);
    for (unsigned i = g->next; i < AG4B_ENTRIES; ++i) {
        const struct ag4b_entry *e = &ag4b_plan[i];
        int ok = 0;
        if (e->window == window && e->offset == offset) {
            if (e->kind == AG4B_CONST) ok = value == e->a;
            else {
                for (unsigned j = 0; j < g->nreads; ++j)
                    if (g->read[j].window == window && g->read[j].offset == offset) {ok = value == ((g->read[j].value & ~e->a) | e->b); break;}
            }
        }
        if (ok) {g->next = i + 1; ++g->stores; return 1;}
        if (!e->optional) break;   // a mandatory entry may not be skipped
    }
    return ag4b_refuse(g, window, offset, value);
}
// Verdict (the Home gate): 1 PASS. -30 a precondition refused the stage (nothing written); -36 a PLL lock or RCG wait timed out (state left as is);
// -37 an I/O error; -38 the guard refused a store (never performed); -39 the sequence finished but a read-back differs: GPLL0 votes not both set, PLL0
// not locked/enabled/running, hub or gmu RCG config not 0x505 / 0x201 (masked), or the performed stores differ from the sequence's own count.
static inline int ag4b_verdict(const struct ag4b_guard *g, const struct gpb_gmu_clock_on *o) {
    if (g->refused) return -38;
    if (o->failed == 1) return -30;
    if (o->failed == 2) return -36;
    if (o->failed) return -37;
    if (o->step != 8) return -39;
    if ((o->vote & 0x18000u) != 0x18000u) return -39;
    if (!(o->pll0_mode & GPB_PLL_LOCK_DET) || (o->pll0_mode & 5u) != 5u || !(o->pll0_opmode & 1u)) return -39;
    if ((o->hub_cfg & AG4B_RCG_MASK) != 0x505u || (o->gmu_cfg & AG4B_RCG_MASK) != 0x201u) return -39;
    if ((o->hub_cmd & 3u) || (o->gmu_cmd & 3u)) return -39;   // UPDATE done and ROOT_EN dropped
    if (g->stores != o->writes) return -39;
    return 1;
}
#endif
