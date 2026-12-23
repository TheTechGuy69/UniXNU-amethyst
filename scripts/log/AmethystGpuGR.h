// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage GR-1a (UniXNU-amethyst PLAN-gpu-GR.md section 9, owner 2026-12-23): one PLANNED GPU reset with an idle, healthy GPU at 240 s of the
// live hold, behind amethyst-webkit-lc bits 1048576 (recovery) and 2097152 (the planned reset). No hang, no blame, no injection (GR-1b).
// The driver's own recover() (NativeAdreno native_adreno_planned_restart: idle under the lock, then the board's restart hook) calls the probe's
// restart, which runs, in this order, each step one [gr] row with its time and result:
//   1 idle      the driver's lock, every fence done (the driver waits up to 500 ms)        -850
//   2 release   withdraw the live GX request (OOB clear)                                  -851
//   3 slumber   G5's a6xx_gmu_shutdown (bus halt, PREPARE_SLUMBER, CM3 reset, RSC sleep)  -851
//   4 cx off    GPUCC CX_GDSCR collapse with RETAIN_FF off, wait for PWR_ON to drop        -852
//   5 cx on     CX_GDSCR power-up request (the boot's second store), wait for PWR_ON      -853
//   6 smmu      fresh (both slots reset: program both banks again) or retained (skip)     -854
//   7 gmu       G4f's cold start (firmware load, 4 HFI commands), the vote, GX on, kept   -855
//   8 gpu ctx   the GPU's bank 0 again (fresh only)                                       -856
//   9 hw_init   G5d's a8xx hw_init, the same 9 steps                                      -857
//  10 cp        SQE base, the ring again (NativeAdrenoRing::restart), CP_ME_INIT          -858
//  11 secure    CP_SET_SECURE_MODE 0 + the scratch write: the zap must have survived      -859
//  12 gmem      GMEM_PROTECT through the BR aperture                                      -858
//  13 table     the driver installs the kernel table (recover(), after the hook)          -860
//  14 frames    the presenter's first completed frame after the reset start, < 2 s        -861; the whole reset > 2 s: -862
//  15 after     300 s later: no new presenter failure, no lost device, no exit, open       -863
// Every device store goes through the guards below (or the boot's own guards, re-armed): nothing reaches the bus that the boot did not store,
// except the CX collapse value and the OOB release. While CX is off every GPU, GMU and SMMU access is refused before the bus (the probe's gGrDown).
// Host-tested by check-gpu-gr.c (with mutants).
#ifndef AMETHYST_GPU_GR_H
#define AMETHYST_GPU_GR_H
#include <stdint.h>
#include "AmethystGpuG5.h"
#include "AmethystGpuG5f.h"
#include "AmethystGpuG3c.h"
#include "AmethystGpuG5b.h"

#define AGZ_BIT_RECOVERY 1048576u
#define AGZ_BIT_PLANNED 2097152u
#define AGZ_AT_S 240u
#define AGZ_AFTER_S 300u
#define AGZ_IDLE_MS 500u
#define AGZ_BUDGET_US 2000000u
// GPUCC (window AGR_WIN_GPUCC): the collapse (SW_COLLAPSE 1, RETAIN_FF 0: the CX flops reset, the GMU's HFI ready bit with them) and the
// boot's power-up request.
#define AGZ_CX_COLLAPSE 0x00228001u
#define AGZ_CX_ON 0x00228800u
#define AGZ_PWR_ON 0x80000000u
#define AGZ_OFF_TRIES 5000u                 // 1 us apart: 5 ms
#define AGZ_ON_TRIES 1500u                  // as agc_power

enum {AGZ_IDLE = 1, AGZ_RELEASE, AGZ_SLUMBER, AGZ_CX_OFF, AGZ_CX_UP, AGZ_SMMU, AGZ_GMU, AGZ_GPU_CTX, AGZ_HWINIT, AGZ_CP, AGZ_SECURE, AGZ_GMEM, AGZ_TABLE,
      AGZ_FRAMES, AGZ_AFTER, AGZ_STEPS};
static const char *const agz_step_name[AGZ_STEPS] = {"-", "idle", "release", "slumber", "cx off", "cx on", "smmu", "gmu", "gpu ctx", "hw_init", "cp", "secure",
                                                     "gmem", "table", "frames", "after"};
static const int agz_step_code[AGZ_STEPS] = {0, -850, -851, -851, -852, -853, -854, -855, -856, -857, -858, -859, -858, -860, -861, -863};

// ---- 2, 3: the power-down guard. The live GX request is withdrawn first, then exactly G5's twelve slumber stores in order. G5's own guard
// cannot be used: it needs PREPARE_SLUMBER at the fixed queue slot 216, and the live hold's re-votes moved the queue. Here the slumber packet
// must be the one just published, wherever it ends (as ag5_check_revote); everything else as ag5_allow. Asserting CM3 reset stays possible.
struct agz_down {
    struct ag4f_guard *f;
    unsigned enabled, released, next, refused, bad_message, recovery_reset;
    uint32_t first_refused_window, first_refused_offset, first_refused_value;
};
static inline void agz_down_init(struct agz_down *g, struct ag4f_guard *f) {*g = (struct agz_down){0}; g->f = f;}
static inline unsigned agz_check_slumber(const struct ag4e_guard *e) {
    const volatile uint32_t *m = e->queue;
    if (!m || m[0] != 0u || m[1] != 168u || m[6] != 1u || m[7] != e->hfi_iova + 4096u || m[9] != AG4E_QUEUE_WORDS) return 1;
    const uint32_t write = m[6 + 11];
    if (write >= AG4E_QUEUE_WORDS || (write & 3u)) return 2;
    const volatile uint32_t *q = m + AG4E_QUEUE_WORDS;
    const uint32_t at = (write - 4u) & (AG4E_QUEUE_WORDS - 1u);
    if ((q[at] & 0xfffffu) != (AG5_SLUMBER_HEADER & 0xfffffu) || q[at + 1u] != 0u || q[at + 2u] != 0u || q[at + 3u] != AG4E_PAD) return 3;
    return 0;
}
static inline int agz_down_refuse(struct agz_down *g, unsigned window, uint32_t offset, uint32_t value) {
    if (!g->refused++) {g->first_refused_window = window; g->first_refused_offset = offset; g->first_refused_value = value;}
    if (g->f) (void)ag4f_refuse(g->f, window, offset, value);   // ag5_slumber tells a refusal from an I/O error by this count
    return 0;
}
// 1 = the store may reach the bus.
static inline int agz_down_allow(struct agz_down *g, unsigned window, uint32_t offset, uint32_t value) {
    if (!g->enabled || !g->f) return agz_down_refuse(g, window, offset, value);
    if (!g->released) {
        if (window == AG4D_WIN_GMU && offset == AG4E_DOORBELL && value == AG4F_OOB_CLEAR && g->f->oob_requested && !g->f->released) {
            g->released = 1;
            g->f->released = 1;   // from here every GX-gated access of the probe and the driver is refused (g5dGate: GX off)
            return 1;
        }
    } else if (!g->refused && !g->recovery_reset && g->next < AG5_ENTRIES) {
        const struct ag5_entry *e = &ag5_plan[g->next];
        if (window == e->window && offset == e->offset && value == e->value) {
            if (g->next == AG5_E_DOORBELL) {
                g->bad_message = agz_check_slumber(g->f->e);
                if (g->bad_message) return agz_down_refuse(g, window, offset, value);
            }
            ++g->next;
            return 1;
        }
    }
    // Anything else: asserting the CM3 reset stays possible (the clean stop), and nothing of the plan after it; everything else is refused.
    if (window == AG4D_WIN_GMU && offset == AG4D_SYSRESET && value == 1u) {g->recovery_reset = 1; return 1;}
    return agz_down_refuse(g, window, offset, value);
}
// Reads while the guard is on: as G4f, plus GBIF_HALT_ACK and RSC_STATUS0 after the reset entry (as ag5_read_allowed).
static inline int agz_down_read_allowed(struct agz_down *g, unsigned window, uint32_t offset) {
    if (window == AG4D_WIN_GPU && offset == AG5_GBIF_HALT_ACK) return 1;
    if (window == AG4D_WIN_RSCC && offset == AG5_RSC_STATUS0 && g->next > AG5_E_RESET) return 1;
    return ag4f_read_allowed(g->f, window, offset);
}

// ---- 4, 5: the GPUCC guard: the collapse, then the boot's power-up request, each once, in this order.
static inline int agz_cc_allowed(unsigned *n, uint32_t offset, uint32_t value) {
    if (offset != AGC_CX_GDSCR) return 0;
    if (*n == 0u && value == AGZ_CX_COLLAPSE) {*n = 1u; return 1;}
    if (*n == 1u && value == AGZ_CX_ON) {*n = 2u; return 1;}
    return 0;
}

// ---- 6: what the collapse did to the SMMU, from the two slots and banks (read once CX is on again).
enum {AGZ_SMMU_FRESH = 1, AGZ_SMMU_RETAINED, AGZ_SMMU_MIXED};
// scr0: sCR0 now; boot_scr0: sCR0 read before the reset. The global control is never written here: it must be the boot's, with client bypass
// (CLIENTPD, bit 0) off, or the banks programmed again would not be used (the GPU would reach memory untranslated): mixed, the reset stops.
#define AGZ_SCR0_CLIENTPD 1u
struct agz_smmu_view {uint32_t scr0, boot_scr0, gfsr, gmu_smr, gmu_s2cr, gmu_sctlr, gpu_smr, gpu_s2cr, gpu_sctlr;};
static inline unsigned agz_smmu_class(const struct agz_smmu_view *v) {
    if (v->scr0 != v->boot_scr0 || (v->scr0 & AGZ_SCR0_CLIENTPD) || v->gfsr) return AGZ_SMMU_MIXED;
    if (!(v->gmu_smr & 0x80000000u) && !(v->gpu_smr & 0x80000000u) && v->gmu_s2cr == AG3_FAULT && v->gpu_s2cr == AG5C_FAULT &&
        !(v->gmu_sctlr & 1u) && !(v->gpu_sctlr & 1u)) return AGZ_SMMU_FRESH;
    if (v->gmu_smr == AG3_SMR_VALUE && v->gmu_s2cr == 0x00000001u && v->gpu_smr == AG5C_SMR_VALUE && v->gpu_s2cr == 0u &&
        (v->gmu_sctlr & 1u) && (v->gpu_sctlr & 1u)) return AGZ_SMMU_RETAINED;
    return AGZ_SMMU_MIXED;
}
// A bank programmed again: the whole prefix in order, nothing refused or recovered, and the same table root as at boot.
static inline int agz_g3c_again_ok(const struct ag3_guard *g, uint64_t boot_ttbr0) {
    return !g->refused && !g->recovering && g->next == AG3_PREFIX && g->ttbr0 == boot_ttbr0;
}
static inline int agz_g5b_again_ok(const struct ag5c_guard *g, uint64_t boot_ttbr0) {
    return !g->refused && !g->recovering && g->next == AG5C_PREFIX && g->ttbr0 == boot_ttbr0;
}

// ---- 7: GX on and KEPT (ag4f_run's steps 1 to 6, the same stores; no held callback, no release: the live state the hold runs in).
// On a failure: ag4f_run's clean stop (withdraw the request, CM3 reset). r->step 8 = done (as ag4f_run's "done").
#define AGZ_TRY(x) do {const unsigned agz_e = (x); if (agz_e) {r->failed = agz_e; goto stop;}} while (0)
static inline void agz_gx_on(const struct ag4f_io *io, struct ag4f_guard *g, AdrenoHfi *hfi, struct ag4f_result *r) {
    *r = (struct ag4f_result){0};
    r->step = 1;
    AGZ_TRY(ag4f_health(io, &r->ao_before, &r->info_before));
    AGZ_TRY(ag4f_store(io, g, AG4F_INTR_CLR, 0xffffffffu));
    AGZ_TRY(ag4f_store(io, g, AG4F_INTR_MASK, AG4F_MASK_VALUE));
    r->step = 2;
    AGZ_TRY(ag4f_read(io, AG4F_PWR_CLK_STATUS, &r->gx_before) ? AG4F_IO : 0);
    r->step = 3;
    {
        const uint32_t vote[3] = {AG4F_VOTE_ACK_TYPE, g->level->perf, g->level->bw};
        const unsigned refused = g->e->load->refused;
        const uint64_t begin = io->now_us(io->cookie);
        r->vote_status = (uint32_t)AdrenoHfiSend(hfi, AG4F_VOTE_ID, vote, 3, &r->wire_header);
        if (r->vote_status != AdrenoHfiSuccess) {r->failed = g->e->load->refused != refused ? AG4F_REFUSED : AG4F_VOTE_TRANSPORT; goto stop;}
        for (;;) {
            uint32_t out[16];
            size_t words = 0;
            AGZ_TRY(ag4f_health(io, 0, 0));
            ++r->vote_polls;
            r->vote_status = (uint32_t)AdrenoHfiPoll(hfi, out, 16, &words, &r->fw_error);
            r->vote_us = (uint32_t)(io->now_us(io->cookie) - begin);
            if (r->vote_status == AdrenoHfiSuccess) {
                if (r->vote_us >= AG4F_VOTE_TIMEOUT_US) {r->failed = AG4F_VOTE_TIMEOUT; goto stop;}
                break;
            }
            if (r->vote_status == AdrenoHfiFirmwareError) {r->failed = AG4F_VOTE_ERROR; goto stop;}
            if (r->vote_status != AdrenoHfiEmpty) {r->failed = AG4F_VOTE_TRANSPORT; goto stop;}
            if (r->vote_polls >= AG4F_VOTE_POLLS || r->vote_us >= AG4F_VOTE_TIMEOUT_US) {r->failed = AG4F_VOTE_TIMEOUT; goto stop;}
            io->delay_us(io->cookie, 100);
        }
    }
    r->step = 4;
    AGZ_TRY(ag4f_store(io, g, AG4E_DOORBELL, AG4F_OOB_SET));
    for (r->oob_polls = 1;; ++r->oob_polls) {
        AGZ_TRY(ag4f_health(io, 0, &r->info_ack));
        if (r->info_ack & AG4F_OOB_ACK) break;
        if (r->oob_polls >= AG4F_OOB_TRIES) {r->failed = AG4F_NO_ACK; goto stop;}
        io->delay_us(io->cookie, 100);
    }
    AGZ_TRY(ag4f_store(io, g, AG4F_INTR_CLR, AG4F_OOB_ACK));
    r->step = 5;
    AGZ_TRY(ag4f_read(io, AG4F_PWR_CLK_STATUS, &r->gx_after) ? AG4F_IO : 0);
    if (r->gx_after & AG4F_GX_OFF_BITS) {r->failed = AG4F_GX_NOT_ON; goto stop;}
    r->step = 6;
    for (unsigned i = 0; i < 4; ++i) {
        AGZ_TRY(io->read32(io->cookie, AG4D_WIN_GPU, ag4f_rbbm[i], &r->rbbm[i]) ? AG4F_IO : 0);
        ++r->rbbm_read;
    }
    io->delay_us(io->cookie, AG4F_SETTLE_US);   // as ag4f_run: GX must still read on 100 ms later
    AGZ_TRY(ag4f_health(io, 0, 0));
    AGZ_TRY(ag4f_read(io, AG4F_PWR_CLK_STATUS, &r->gx_later) ? AG4F_IO : 0);
    if (r->gx_later & AG4F_GX_OFF_BITS) {r->failed = AG4F_GX_NOT_ON; goto stop;}
    r->step = 8;
    return;
stop:
    if (g->oob_requested && !g->released && ag4f_store(io, g, AG4E_DOORBELL, AG4F_OOB_CLEAR)) r->release_failed = 1;
    r->reset_asserted = !ag4f_write(io, AG4D_SYSRESET, 1);
    if (!ag4f_read(io, AG4D_SYSRESET, &r->reset_readback)) r->reset_verified = r->reset_asserted && r->reset_readback == 1u;
}
#undef AGZ_TRY
// The kept state, as g5dGate wants it: GX on seen, the request out and acked, not released.
static inline int agz_gx_kept(const struct ag4f_guard *g, const struct ag4f_result *r) {
    return r->step == 8u && !r->failed && g->gx_on_seen && g->oob_requested && g->ack_seen && g->ack_cleared && !g->released && g->vote_rung &&
           r->wire_header == AG4F_VOTE_HEADER && !r->fw_error && r->rbbm_read == 4u;
}

// ---- 10-12: the CP replay guard. Exactly the boot's G5e stores up to SQE_CNTL, then two write pointers over the boot's words (CP_ME_INIT
// unfenced: 10 words; then G5f's secure exit + scratch write: 6 more), then G5f's aperture triple for GMEM_PROTECT. A write pointer needs the
// whole ring to be exactly those words and zero beyond, and the power-up page to be the boot's list. A repeat of the last write pointer only
// when the GMU's AHB fence said it was dropped, at most AG5F_MAX_RETRIES times.
#define AGZ_CP_PREFIX 12u
#define AGZ_CP_INIT_WORDS 10u
#define AGZ_CP_EXIT_WORDS 6u
#define AGZ_CP_STORES (AGZ_CP_PREFIX + 2u + 3u)
struct agz_cp {
    unsigned enabled, next, refused, retries, dropped;
    const volatile uint32_t *ring, *pwrup;
    const uint32_t *list;   // the power-up list as G5f built it (ag5g_guard.list_copy)
    uint32_t first_refused_offset, first_refused_value;
};
static inline void agz_cp_store_at(unsigned i, uint32_t *offset, uint32_t *value) {
    if (i < AGZ_CP_PREFIX) {*offset = ag5f_store[i][0]; *value = ag5f_store[i][1]; return;}
    static const uint32_t tail[5][2] = {{AG5F_WPTR, AGZ_CP_INIT_WORDS}, {AG5F_WPTR, AGZ_CP_INIT_WORDS + AGZ_CP_EXIT_WORDS},
                                        {AG5F_APERTURE, AG5F_APERTURE_BR}, {AG5G_GMEM_OFFSET, AG5G_GMEM_VALUE}, {AG5F_APERTURE, 0u}};
    *offset = tail[i - AGZ_CP_PREFIX][0]; *value = tail[i - AGZ_CP_PREFIX][1];
}
static inline int agz_cp_ring_ok(const struct agz_cp *g, uint32_t used) {
    if (!g->ring || !g->pwrup || !g->list || used > AGZ_CP_INIT_WORDS + AGZ_CP_EXIT_WORDS) return 0;
    for (uint32_t i = 0; i < AG5F_RING_BYTES / 4u; ++i) {
        const uint32_t want = i >= used ? 0u : i < AGZ_CP_INIT_WORDS ? ag5f_ring[i] : ag5g_ring_tail[i - AGZ_CP_INIT_WORDS];
        if (g->ring[i] != want) return 0;
    }
    for (uint32_t i = 0; i < AG5G_LIST_WORDS; ++i) if (g->pwrup[i] != g->list[i]) return 0;
    return 1;
}
static inline int agz_cp_refuse(struct agz_cp *g, uint32_t offset, uint32_t value) {
    if (!g->refused++) {g->first_refused_offset = offset; g->first_refused_value = value;}
    return 0;
}
// 1: a repeat of a dropped write pointer; 2: the next store; 0: refused.
static inline int agz_cp_allow(struct agz_cp *g, uint32_t offset, uint32_t value) {
    if (!g->enabled || g->refused) return agz_cp_refuse(g, offset, value);
    if (offset == AG5F_WPTR && value && g->next > AGZ_CP_PREFIX && g->dropped) {
        uint32_t o = 0, v = 0;
        agz_cp_store_at(g->next - 1u, &o, &v);
        if (o == AG5F_WPTR && v == value) {
            if (g->retries >= AG5F_MAX_RETRIES || !agz_cp_ring_ok(g, value)) return agz_cp_refuse(g, offset, value);
            ++g->retries;
            return 1;
        }
    }
    if (g->next >= AGZ_CP_STORES) return agz_cp_refuse(g, offset, value);
    uint32_t o = 0, v = 0;
    agz_cp_store_at(g->next, &o, &v);
    if (o != offset || v != value) return agz_cp_refuse(g, offset, value);
    if (offset == AG5F_WPTR && value && !agz_cp_ring_ok(g, value)) return agz_cp_refuse(g, offset, value);
    ++g->next;
    g->dropped = 0;
    return 2;
}

// ---- 14, 15: the verdict. reset_rc: the restart's own code (0 = every step passed). Times in us from the reset's start (the driver call).
struct agz_judge {
    int reset_rc;
    uint64_t total_us;        // the driver call's return
    uint64_t frame_us;        // the first presenter completion after the start, 0 = none within the budget
    uint64_t offers;          // offers within the budget (0: nothing was drawn: say so)
    unsigned presenter_off;   // the presenter switched itself off (3 failures)
};
static inline int agz_verdict_reset(const struct agz_judge *j) {
    if (j->reset_rc) return j->reset_rc;
    if (j->presenter_off || !j->frame_us || j->frame_us >= AGZ_BUDGET_US) return -861;
    if (j->total_us >= AGZ_BUDGET_US) return -862;
    return 0;
}
// 300 s after: counts since the reset's end.
struct agz_after {uint64_t failures, devlost, exits; unsigned closed, presenter_off;};
static inline int agz_verdict_after(const struct agz_after *a) {
    return a->failures || a->devlost || a->exits || a->closed || a->presenter_off ? -863 : 1;
}
#endif
