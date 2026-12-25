// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage GR-1a (UniXNU-amethyst PLAN-gpu-GR.md section 9, owner 2026-12-23): one PLANNED GPU reset with an idle, healthy GPU at 240 s of the
// live hold, behind amethyst-webkit-lc bits 1048576 (recovery) and 2097152 (the planned reset). No hang, no blame, no injection (GR-1b).
// The driver's own recover() (NativeAdreno native_adreno_planned_restart: idle under the lock, then the board's restart hook) calls the probe's
// restart, which runs, in this order, each step one [gr] row with its time and result:
//   1 idle      the driver's lock, every fence done (the driver waits up to 500 ms)        -850
//   2 release   withdraw the live GX request (OOB clear)                                  -851
//   3 slumber   G5's a6xx_gmu_shutdown (bus halt, PREPARE_SLUMBER, CM3 reset, RSC sleep)  -851
//   4 cx off    GPUCC CX_GDSCR collapse with RETAIN_FF off, wait for PWR_ON to drop        -852
//               GR-1a2: 1 us settle first, every poll traced, held off >= 500 us; PWR_ON back by itself in that time  -864
//   5 cx on     CX_GDSCR power-up request (the boot's second store), wait for PWR_ON      -853
//               GR-1a2: HFI_QTBL_ADDR and GENERAL_8 (CX flops the boot stored) must read 0, before any GMU store         -865
//   6 smmu      fresh (both slots reset: program both banks again) or retained (skip)     -854
//   7 gmu       GR-1a2: the RSC woken first, as Linux's a6xx_rpmh_start (a6xx_gmu.c:607-635)                            -866
//               G4f's cold start (firmware load, 4 HFI commands), the vote, GX on, kept   -855
//   8 gpu ctx   the GPU's bank 0 again (fresh only)                                       -856
//   9 hw_init   G5d's a8xx hw_init, the same 9 steps                                      -857
//  10 cp        SQE base, the ring again (NativeAdrenoRing::restart), CP_ME_INIT          -858
//  11 secure    CP_SET_SECURE_MODE 0 + the scratch write: the zap must have survived      -859
//  12 gmem      GMEM_PROTECT through the BR aperture                                      -858
//  13 table     the driver installs the kernel table (recover(), after the hook)          -860
//     alive     GR-1b: our own GPU job right after 13, before any client's job (fence AND result)  -867
//  14 frames    GR-1b: after "TAP THE SCREEN" an iOS frame that was SENT finishes within 2 s     -861; none in 60 s: not judged (-848)
//               the whole reset > 2 s: -862
//  15 after     GR-1b: 120 s after the last check: no new presenter failure, open                -863
// GR-1b (owner 2026-12-24, PLAN-gpu-GR.md section 10; bit 4194304): a hang in WebKit's own work, recovered by the same steps (agy_* below):
//     -840 another client got a real error while the hang was recovered        -841 the injected job did not hang (or could not be armed)
//     -842 the hung GPU's bus did not halt (nothing was powered off)           -843 a real hang came before the injection: recovered, injection skipped
//     -844 an innocent client lost its device, backboardd or SpringBoard exited -845 the presenter switched itself off
//     -846 WebKit had no GPU work in 120 s: nothing injected                   -847 the wrong process was blamed
//     -848 not judged: no iOS frame was sent                                   -849 a fourth hang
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
// BE6 (owner 2026-12-23, HANDOFF-next.md): a GR image (either GR bit) votes neither G8d's 300 s raise nor g8d2's 360 s climb.
#define AGZ_BIT_INJECT 4194304u              // GR-1b: the injected hang, only with both others
// Recovery alone (owner 2026-12-25, images hb1 and w6-fast) = watch: a real hang is recovered, nothing is planned and nothing injected. The
// planned reset needs recovery, the injection needs both. No recovery bit: all off.
static inline uint32_t agz_bits(uint32_t lc) {
    if (!(lc & AGZ_BIT_RECOVERY)) return 0u;
    return AGZ_BIT_RECOVERY | (lc & AGZ_BIT_PLANNED) | ((lc & AGZ_BIT_PLANNED) ? lc & AGZ_BIT_INJECT : 0u);
}
static inline int agz_be6_skip(uint32_t lc) {return (lc & (AGZ_BIT_RECOVERY | AGZ_BIT_PLANNED | AGZ_BIT_INJECT)) != 0u;}
#define AGZ_AT_S 240u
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

// ---- GR-1a2 (owner 2026-12-23, after GR-1a's -855). ----
// GR-1a read CX_GDS_HW_CTRL right after the collapse store and found PWR_ON clear at the first read, put the power-up request back 32 us later,
// and step 7's cold start then returned Busy. Linux's gdsc.c (torvalds master 2026-12-23, sha256 a5a73fcc890f658b): the status bit is not to be
// trusted for a few XO cycles after a request (176-187: udelay(1) before the poll), and a VOTABLE GDSC (gpucc-milos.c:456, RETAIN_FF_ENABLE |
// VOTABLE) enabled right after a disable may be in an unknown state (167-174: udelay(500)). So: settle, poll with a trace, hold it off 500 us,
// then prove the collapse by CX flops the boot stored (they must read 0) before the GMU is touched.
// Step 7's Busy: G5's slumber put the GPU RSC to sleep (a6xx_rpmh_stop, a6xx_gmu.c:637-660, PDC_SLEEP set at 660). The RSCC sits on always-on
// clocks (gpucc-milos.c: RSCC_HUB_AON, RSCC_XO_AON critical), so a CX collapse does not wake it; Linux wakes it before every firmware start
// (a6xx_gmu_fw_start -> a6xx_rpmh_start, a6xx_gmu.c:955): CONTROL_REQ = BIT(1), CONTROL_ACK bit 1 within 10 ms, RSCC_SEQ_BUSY_DRV0 == 0 within
// 10 ms, CONTROL_REQ = 0. The kit's phase 1 checks SEQ_BUSY == 0 at once (ShengGmu.c:136): Busy. CM3_SYSRESET needs nothing: the slumber
// stored 1 (P10) and Linux stores 1 and 0 itself (a6xx_gmu.c:307, 320); the kit's "must be 1" check (ShengGmu.c:129) stays and is logged.
#define AGZ_CX_SETTLE_US 1u                 // gdsc.c:176-187
#define AGZ_CX_MIN_OFF_US 500u              // gdsc.c:167-174
#define AGZ_CX_HOLD_POLL_US 10u
#define AGZ_TRACE 96u                       // every read up to AGZ_TRACE_ALL, then the changes
#define AGZ_TRACE_ALL 64u
#define AGZ_CODE_CX_BACK -864               // PWR_ON came back while the collapse was still requested (another voter)
#define AGZ_CODE_KEPT -865                  // a test register kept its value over the "collapse"
#define AGZ_CODE_RSC -866                   // the RSC did not wake
struct agz_cx_trace {
    uint32_t before, after_on, n, polls_off, polls_on, off_at_us, off_us, back_at_us, on_at_us;
    struct {uint32_t t_us, v;} e[AGZ_TRACE];
};
// Every read with its time up to AGZ_TRACE_ALL entries, then only changes, up to AGZ_TRACE.
static inline void agz_trace_note(struct agz_cx_trace *t, uint32_t t_us, uint32_t v, unsigned poll) {
    (void)poll;
    if (t->n >= AGZ_TRACE) return;
    if (t->n < AGZ_TRACE_ALL || t->e[t->n - 1u].v != v) {t->e[t->n].t_us = t_us; t->e[t->n].v = v; ++t->n;}
}
// GPUCC access for the cycle: read32/write32 take window AGR_WIN_GPUCC; the write is the GPUCC guard's (agz_cc_allowed).
// Returns 0, -852 (PWR_ON never dropped), -864 (it came back while held off) or -853 (no power-up). On -852/-864 the power-up request is back.
static inline int agz_cx_cycle(const struct ag4f_io *io, unsigned gpucc, uint32_t gdscr, uint32_t hwctrl, struct agz_cx_trace *t) {
    uint32_t v = 0;
    const uint64_t t0 = io->now_us(io->cookie);
#define AGZ_T() ((uint32_t)(io->now_us(io->cookie) - t0))
    if (io->read32(io->cookie, gpucc, hwctrl, &t->before)) return -852;
    agz_trace_note(t, 0, t->before, 0);
    if (io->write32(io->cookie, gpucc, gdscr, AGZ_CX_COLLAPSE)) return -852;
    io->delay_us(io->cookie, AGZ_CX_SETTLE_US);
    for (t->polls_off = 1;; ++t->polls_off) {
        if (io->read32(io->cookie, gpucc, hwctrl, &v)) goto back_on;
        agz_trace_note(t, AGZ_T(), v, t->polls_off);
        if (!(v & AGZ_PWR_ON)) break;
        if (t->polls_off >= AGZ_OFF_TRIES) goto back_on;
        io->delay_us(io->cookie, 1u);
    }
    t->off_at_us = AGZ_T();
    for (unsigned i = 1;; ++i) {   // held off: every 10 us, at least 500 us
        io->delay_us(io->cookie, AGZ_CX_HOLD_POLL_US);
        if (io->read32(io->cookie, gpucc, hwctrl, &v)) goto back_on;
        agz_trace_note(t, AGZ_T(), v, 4u);
        if (v & AGZ_PWR_ON) {t->back_at_us = AGZ_T(); (void)io->write32(io->cookie, gpucc, gdscr, AGZ_CX_ON); return AGZ_CODE_CX_BACK;}
        if (AGZ_T() - t->off_at_us >= AGZ_CX_MIN_OFF_US || i > 4u * AGZ_CX_MIN_OFF_US) break;
    }
    t->off_us = AGZ_T() - t->off_at_us;
    if (io->write32(io->cookie, gpucc, gdscr, AGZ_CX_ON)) return -853;
    io->delay_us(io->cookie, AGZ_CX_SETTLE_US);
    for (t->polls_on = 1;; ++t->polls_on) {
        if (io->read32(io->cookie, gpucc, hwctrl, &v)) return -853;
        agz_trace_note(t, AGZ_T(), v, t->polls_on < 4u ? 0u : 4u);
        if (v & AGZ_PWR_ON) break;
        if (t->polls_on >= AGZ_ON_TRIES) return -853;
        io->delay_us(io->cookie, 1u);
    }
    t->on_at_us = AGZ_T(); t->after_on = v;
    return 0;
back_on:
    (void)io->write32(io->cookie, gpucc, gdscr, AGZ_CX_ON);
    return -852;
#undef AGZ_T
}
// After CX is on again, before any GMU store: two CX flops G4d's boot stored (nonzero) must read their reset value 0; CM3_SYSRESET and
// RSCC_SEQ_BUSY_DRV0 are read for the log only (the kit checks them itself in phase 1).
#define AGZ_TEST_QTBL 0x47614u              // GMU_HFI_QTBL_ADDR (G4d store 2 = the HFI iova)
#define AGZ_TEST_GEN8 0x47720u              // GMU_GENERAL_8 (G4d store 7 = the log iova | 3)
#define AGZ_RSC_REQ AG5_RSCC_CONTROL_REQ    // 0x57c1c, GMU_RSCC_CONTROL_REQ (a6xx_gmu.xml 0x23b07)
#define AGZ_RSC_ACK 0x57c20u                // GMU_RSCC_CONTROL_ACK (0x23b08)
#define AGZ_RSC_BUSY 0x404u                 // RSCC window: RSCC_SEQ_BUSY_DRV0 (0x0101)
#define AGZ_RSC_POLL_US 100u                // as gmu_poll_timeout(..., 100, 10000)
#define AGZ_RSC_TRIES 100u                  // 10 ms
struct agz_regs {uint32_t qtbl, gen8, sysreset, seq_busy, ack, seq_busy_after, ack_polls, busy_polls; unsigned read_failed;};
static inline int agz_regs_read_allowed(unsigned window, uint32_t offset) {
    return (window == 0u && (offset == AGZ_TEST_QTBL || offset == AGZ_TEST_GEN8 || offset == AG4D_SYSRESET || offset == AGZ_RSC_ACK)) ||
           (window == 1u && offset == AGZ_RSC_BUSY);
}
// 0, or AGZ_CODE_KEPT (a test register not 0, or unreadable: nothing of the GMU touched).
static inline int agz_regs_check(const struct ag4f_io *io, struct agz_regs *k) {
    k->read_failed = io->read32(io->cookie, 0, AGZ_TEST_QTBL, &k->qtbl) | io->read32(io->cookie, 0, AGZ_TEST_GEN8, &k->gen8) |
                     io->read32(io->cookie, 0, AG4D_SYSRESET, &k->sysreset) | io->read32(io->cookie, 1, AGZ_RSC_BUSY, &k->seq_busy);
    return k->read_failed || k->qtbl || k->gen8 ? AGZ_CODE_KEPT : 0;
}
// The RSC wake's two stores, in order, once each: CONTROL_REQ = 2, then 0.
struct agz_rsc {unsigned next, refused;};
static inline int agz_rsc_allow(struct agz_rsc *g, unsigned window, uint32_t offset, uint32_t value) {
    if (!g->refused && window == 0u && offset == AGZ_RSC_REQ && ((g->next == 0u && value == 2u) || (g->next == 1u && value == 0u))) {++g->next; return 1;}
    ++g->refused; return 0;
}
// a6xx_rpmh_start. write32 must go through agz_rsc_allow. 0 or AGZ_CODE_RSC.
static inline int agz_rsc_wake(const struct ag4f_io *io, struct agz_regs *k) {
    if (io->write32(io->cookie, 0, AGZ_RSC_REQ, 2u) || io->barrier(io->cookie)) return AGZ_CODE_RSC;
    for (k->ack_polls = 1;; ++k->ack_polls) {
        if (io->read32(io->cookie, 0, AGZ_RSC_ACK, &k->ack)) return AGZ_CODE_RSC;
        if (k->ack & 2u) break;
        if (k->ack_polls >= AGZ_RSC_TRIES) return AGZ_CODE_RSC;
        io->delay_us(io->cookie, AGZ_RSC_POLL_US);
    }
    for (k->busy_polls = 1;; ++k->busy_polls) {
        if (io->read32(io->cookie, 1, AGZ_RSC_BUSY, &k->seq_busy_after)) return AGZ_CODE_RSC;
        if (!k->seq_busy_after) break;
        if (k->busy_polls >= AGZ_RSC_TRIES) return AGZ_CODE_RSC;
        io->delay_us(io->cookie, AGZ_RSC_POLL_US);
    }
    return io->write32(io->cookie, 0, AGZ_RSC_REQ, 0u) || io->barrier(io->cookie) ? AGZ_CODE_RSC : 0;
}
// ---- after a failed reset (owner 2026-12-23: fake-complete, ONLY after a failed reset) ----
// The driver answers every client call without the GPU (native_adreno_sink: fences complete at once, no ring write, no SMMU/TLB access, new
// BOs zeroed, CPU timestamps), the display keeps the last good frame (native_legacy_frozen: frames retired unpresented), the screen says
// "GPU STOPPED <code>, RESTARTING", the log is flushed, and 60 s later the H1 halt path restarts the phone. The service closes with its own
// reason (AG7I_CLOSED_RESET), the judge reports the stop code, and fake completions can never be a pass.
#define AGZ_RESTART_S 60u
struct agz_stop_plan {int code; unsigned sink, freeze, closed_reset, restart_at, show;};
// rc: the reset's stop code (any nonzero verdict, -850 included); step: the failed step; now: seconds of the hold. freeze is set from the
// reset's start (agz_freeze_at_start) and stays.
static inline struct agz_stop_plan agz_after_stop(int rc, unsigned now) {
    struct agz_stop_plan p = {0, 0, 0, 0, 0, 0};
    if (!rc) return p;
    p.code = rc; p.sink = 1; p.freeze = 1; p.closed_reset = 1; p.show = 1; p.restart_at = now + AGZ_RESTART_S;
    return p;
}
// The verdict a judge may give with fake completions counted: the stop code, else -809 (fakes without a stop), else the judge's own.
static inline int agz_judge_code(int gr_stop, uint64_t fakes, int judged) {
    if (gr_stop) return gr_stop;
    if (fakes) return -809;
    return judged;
}
// ---- GR-1b: the hung GPU's bus halt, before the GX request is withdrawn (Linux a8xx_recover: SQE_CNTL = 3; then a6xx_gmu_shutdown ->
// a8xx_bus_clear_pending_transactions(gx_off = true): RBBM_GBIF_HALT = 1, wait for its ACK). A8xx offsets (a6xx.xml: index 0x0a / 0x0b).
#define AGZ_RBBM_HALT 0x28u
#define AGZ_RBBM_HALT_ACK 0x2cu
#define AGZ_HALT_TRIES 100u                 // 100 us apart: 10 ms
#define AGZ_CODE_HALT -842
struct agz_halt {unsigned next, refused; uint32_t ack, polls;};
static inline int agz_halt_allow(struct agz_halt *g, unsigned window, uint32_t offset, uint32_t value) {
    if (!g->refused && window == AG4D_WIN_GPU && ((g->next == 0u && offset == AG5F_SQE_CNTL && value == 3u) || (g->next == 1u && offset == AGZ_RBBM_HALT && value == 1u)))
        {++g->next; return 1;}
    ++g->refused; return 0;
}
// write32 must go through agz_halt_allow. 0 or -842 (nothing was powered off).
static inline int agz_halt_bus(const struct ag4f_io *io, struct agz_halt *g) {
    if (io->write32(io->cookie, AG4D_WIN_GPU, AG5F_SQE_CNTL, 3u) || io->write32(io->cookie, AG4D_WIN_GPU, AGZ_RBBM_HALT, 1u) || io->barrier(io->cookie)) return AGZ_CODE_HALT;
    for (g->polls = 1;; ++g->polls) {
        if (io->read32(io->cookie, AG4D_WIN_GPU, AGZ_RBBM_HALT_ACK, &g->ack)) return AGZ_CODE_HALT;
        if (g->ack & 1u) return 0;
        if (g->polls >= AGZ_HALT_TRIES) return AGZ_CODE_HALT;
        io->delay_us(io->cookie, 100u);
    }
}

// ---- GR-1b: what happens when (the hold polls it every 100 ms; host-tested whole by check-gpu-gr1b.c). ----
// WAIT -240 s-> reset -> FRAME -> GAP 60 s -> ARMED (at most 120 s) -> HUNG -> recovery -> FRAME -> AFTER 120 s -> DONE.
// The owner's rules (2026-12-24): our own job decides "GPU alive" (inside the reset: -867); an iOS frame that was sent and does not finish in
// 2 s is a real -861; no frame in 60 s is "not judged", never a stop, never a full pass, and no injection; the injection needs both.
// A hang nobody injected is recovered the same way at any time; it takes the injection's place.
#define AGY_FRAME_MS 60000u
#define AGY_FRAME_DONE_MS 2000u
#define AGY_GAP_MS 60000u
#define AGY_ARM_MS 120000u
#define AGY_DETECT_MS 10000u
#define AGY_AFTER_MS 120000u
#define AGY_RETRY_MS 5000u
#define AGY_RESET_TRIES 3u
#define AGY_HANGS_MAX 3u
enum {AGY_WAIT, AGY_FRAME, AGY_GAP, AGY_ARMED, AGY_HUNG, AGY_AFTER, AGY_DONE, AGY_STOPPED};
static const char *const agy_state_name[] = {"wait", "frame", "gap", "armed", "hung", "after", "done", "STOPPED"};
enum {AGY_NONE, AGY_DO_RESET, AGY_DO_ARM, AGY_DO_DISARM, AGY_DO_RELEASE, AGY_DO_RECOVER, AGY_DO_STOP, AGY_DO_VERDICT};
enum {AGY_SKIP_NO, AGY_SKIP_OFF, AGY_SKIP_FRAME, AGY_SKIP_BUSY, AGY_SKIP_HANG, AGY_SKIP_WEBKIT, AGY_SKIP_ARM};
static const char *const agy_skip_text[] = {"not skipped", "its bit is off", "no iOS frame after the reset (not judged)", "the planned reset never found the GPU idle",
                                            "a real hang came first", "WebKit had no GPU work for 120 s", "the driver refused to arm it"};
struct agy_in {
    uint64_t ms;                              // of the hold
    uint64_t offers, done, failures, errors, exits;   // offers = the last sent frame's number; done = the last finished one's; counts since boot
    unsigned hangs, injected, devlost, presenter_off, closed;
};
struct agy {
    unsigned watch;                           // recovery only: never the planned reset, so it waits for real hangs until reboot
    unsigned state, next, inject, skip, tries, resets, recoveries, hangs_seen, frames_ok, frames_none, injected_done, was_injected;
    int stop, soft;                           // the stop's code; the first code that only fails the verdict
    uint64_t since, sent_at, reset_at, offers0;
    struct agy_in base;
};
static inline void agy_init(struct agy *m, int inject, const struct agy_in *in) {
    *m = (struct agy){0};
    m->inject = inject ? 1u : 0u; m->reset_at = AGZ_AT_S * 1000u; m->hangs_seen = in->hangs; m->base = *in;
}
static inline void agy_soft(struct agy *m, int code) {if (!m->soft) m->soft = code;}
static inline int agy_stop(struct agy *m, int code) {m->stop = code; m->state = AGY_STOPPED; return AGY_DO_STOP;}
static inline void agy_go(struct agy *m, const struct agy_in *in, unsigned state) {m->state = state; m->since = in->ms;}
static inline void agy_frame(struct agy *m, const struct agy_in *in, unsigned next) {m->next = next; m->offers0 = in->offers; m->sent_at = 0; agy_go(m, in, AGY_FRAME);}
static inline int agy_step(struct agy *m, const struct agy_in *in) {
    if (m->state == AGY_STOPPED) return AGY_NONE;
    if (in->presenter_off && !m->base.presenter_off && m->state != AGY_DONE) agy_soft(m, -845);
    if (in->closed && m->state < AGY_AFTER) {   // the service closed (heat, a fault): nothing more is tried on this GPU, as on A9
        agy_soft(m, -863); m->state = AGY_DONE;
        return AGY_DO_VERDICT;
    }
    if (in->hangs != m->hangs_seen && !in->closed) {
        m->hangs_seen = in->hangs;
        if (m->recoveries >= AGY_HANGS_MAX) return agy_stop(m, -849);
        m->was_injected = in->injected;
        return AGY_DO_RECOVER;
    }
    switch (m->state) {
    case AGY_WAIT:
        return !m->watch && in->ms >= m->reset_at ? AGY_DO_RESET : AGY_NONE;
    case AGY_FRAME:
        if (in->done > m->offers0) {++m->frames_ok; agy_go(m, in, m->next); return AGY_NONE;}
        if (in->offers > m->offers0 && !m->sent_at) m->sent_at = in->ms;
        if (m->sent_at) return in->ms - m->sent_at >= AGY_FRAME_DONE_MS ? agy_stop(m, -861) : AGY_NONE;
        if (in->ms - m->since >= AGY_FRAME_MS) {
            ++m->frames_none;
            if (m->next == AGY_GAP) {m->next = AGY_AFTER; m->skip = AGY_SKIP_FRAME;}
            agy_go(m, in, m->next);
        }
        return AGY_NONE;
    case AGY_GAP:
        return in->ms - m->since >= AGY_GAP_MS ? AGY_DO_ARM : AGY_NONE;
    case AGY_ARMED:
        if (in->injected) {agy_go(m, in, AGY_HUNG); return AGY_NONE;}
        return in->ms - m->since >= AGY_ARM_MS ? AGY_DO_DISARM : AGY_NONE;
    case AGY_HUNG:
        if (in->ms - m->since < AGY_DETECT_MS) return AGY_NONE;
        agy_soft(m, -841);
        agy_go(m, in, AGY_AFTER);
        return AGY_DO_RELEASE;
    case AGY_AFTER:
        if (in->ms - m->since < AGY_AFTER_MS) return AGY_NONE;
        if (in->devlost != m->base.devlost || in->exits != m->base.exits) agy_soft(m, -844);
        if (in->errors != m->base.errors) agy_soft(m, -840);
        if (in->failures != m->base.failures || in->closed) agy_soft(m, -863);
        m->state = AGY_DONE;
        return AGY_DO_VERDICT;
    default: return AGY_NONE;
    }
}
// The results of the actions. rc 0 = done; AGZ -850 = the GPU was not idle, nothing was touched; any other code = a failed step.
static inline int agy_reset_result(struct agy *m, const struct agy_in *in, int rc, uint64_t total_us) {
    if (rc == -850) {
        if (++m->tries < AGY_RESET_TRIES) {m->reset_at = in->ms + AGY_RETRY_MS; return AGY_NONE;}
        agy_soft(m, -850); m->skip = AGY_SKIP_BUSY; agy_go(m, in, AGY_AFTER);
        return AGY_NONE;
    }
    if (rc) return agy_stop(m, rc);
    ++m->resets;
    if (total_us >= AGZ_BUDGET_US) agy_soft(m, -862);
    if (!m->skip && !m->inject) m->skip = AGY_SKIP_OFF;
    agy_frame(m, in, m->skip ? AGY_AFTER : AGY_GAP);
    return AGY_NONE;
}
static inline void agy_armed(struct agy *m, const struct agy_in *in, int ok) {
    if (ok) {agy_go(m, in, AGY_ARMED); return;}
    m->skip = AGY_SKIP_ARM; agy_soft(m, -841); agy_go(m, in, AGY_AFTER);
}
// injected: WebKit submitted just before the disarm.
static inline void agy_disarmed(struct agy *m, const struct agy_in *in, int injected) {
    if (injected) {agy_go(m, in, AGY_HUNG); return;}
    m->skip = AGY_SKIP_WEBKIT; agy_soft(m, -846); agy_go(m, in, AGY_AFTER);
}
// aborted: the job finished by itself before anything was touched (then the state goes on as it was). blamed: the right process was.
static inline int agy_recovered(struct agy *m, const struct agy_in *in, int rc, int aborted, int blamed, uint64_t total_us) {
    if (aborted) return AGY_NONE;
    if (rc) return agy_stop(m, rc);
    ++m->recoveries;
    if (total_us >= AGZ_BUDGET_US) agy_soft(m, -862);
    if (m->was_injected) {m->injected_done = 1; if (!blamed) agy_soft(m, -847); agy_frame(m, in, AGY_AFTER); return AGY_NONE;}
    if (!m->injected_done && !m->skip) m->skip = AGY_SKIP_HANG;
    agy_frame(m, in, m->state == AGY_DONE ? (unsigned)AGY_DONE : m->resets || m->tries >= AGY_RESET_TRIES ? AGY_AFTER : AGY_WAIT);
    return AGY_NONE;
}
// 1 = everything the owner asked for was seen: planned reset, a frame, WebKit's hang, its recovery, a frame, 120 s without trouble.
static inline int agy_verdict(const struct agy *m) {
    if (m->stop) return m->stop;
    if (m->soft) return m->soft;
    if (m->frames_none) return -848;
    if (m->skip == AGY_SKIP_HANG) return -843;
    return m->resets && m->frames_ok && (m->injected_done || m->skip == AGY_SKIP_OFF) ? 1 : -848;
}
// The lost device of the banned process is what a ban means; any other process's is -810 (its text line: the first 15 characters compared).
static inline int agz_lost_expected(const char *banned, const char *who) {
    if (!banned || !banned[0] || !who) return 0;
    for (unsigned i = 0; i < 15u; ++i) {if (banned[i] != who[i]) return 0; if (!banned[i]) return 1;}
    return 1;
}
// ---- GR-1b: the restart's way out. ms since the clean restart began; flushed: the log flush at 20 s returned. ----
#define AGZ_WATCH_MS 20000u
#define AGZ_WATCH_FLUSH_MS 2000u
enum {AGZ_WATCH_WAIT, AGZ_WATCH_FLUSH, AGZ_WATCH_RESET};
static inline int agz_watch(uint64_t ms, int flushed) {
    if (ms < AGZ_WATCH_MS) return AGZ_WATCH_WAIT;
    return flushed || ms >= AGZ_WATCH_MS + AGZ_WATCH_FLUSH_MS ? AGZ_WATCH_RESET : AGZ_WATCH_FLUSH;
}
// Seconds left on the stop screen.
static inline unsigned agz_countdown(unsigned now, unsigned restart_at) {return now >= restart_at ? 0u : restart_at - now;}
#endif
