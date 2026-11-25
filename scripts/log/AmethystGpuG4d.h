// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G4d (PLAN-gpu-G4d.md): mode 9, sheng-gpu-power=9. The GMU firmware load of ShengGmuLoadAndStartHfi (ShengGmu.c, gen8 branches) with EVERY
// device access behind the guard below, up to "HFI ready"; no HFI message and no doorbell. Pure functions, host-tested by check-gpu-g4d.c.
// Mode 9 = mode 8 (G2 stores, SMMU survey, pool, G3c context, G4a survey, G4b clocks, G4c reads: all unchanged) + the load. The ONLY device stores are
// the ones in the plan below, in this exact order (GMU window offsets are bytes from 0x3d37000; the GPU window is 0x3d00000):
//   0     FALNEXT_INTF 0x46fb4 = 1            1 FAL_INTF 0x46fb0 = 1
//   2..   TCM payload: ITCM (0x36000+) and DTCM (0x3df98+, 0x3dfdc+) words, each store equal to the sha-verified firmware word at that address (139 words
//         for this firmware; the list is built from the firmware's own block plan by ag4d_tcm_plan() and its count is checked)
//   then  FW_INIT_RESULT 0x47070 = 0, BOOT_CONFIG 0x47004 = 2, HFI_QTBL_ADDR 0x47614 = hfi iova, HFI_QTBL_INFO 0x47610 = 1, AHB_FENCE_RANGE_0 0x57c44 = 0x80c808c0,
//         CM3_CFG 0x470b4 = 0x4052, GENERAL_10 0x47728 = 0x08030000, GENERAL_8 0x47720 = log iova | 3
//   then  GPU window GBIF: 0xf00c, 0xf010, 0xf014, 0xf018 = 0x71e20; 0xf000 = 0x20023000 twice
//   then  MRC_GBIF_QOS_CTRL 0x4642c = 0x33, SYS_BUS_CONFIG 0x4603c = 1, ICACHE_CONFIG 0x46000 = 1, DCACHE_CONFIG 0x46004 = 1
//   then  CM3_SYSRESET 0x47000 = 1 (still held), GENERAL_9 0x47724 = 0
//   then  CM3_SYSRESET 0x47000 = 0   <- the ONE release of the GMU core (the plan entry; no other store of 0 there is ever allowed)
//   then  HFI_CTRL_INIT 0x47618 = 1
//   last  (owner decision 2026-11-25, the stage's own store after PASS) CM3_SYSRESET 0x47000 = 1 again, read back
// Besides the plan: at most TWO extra stores of SYSRESET = 1 (assert reset) in the GMU window, at any time: one is
// ShengGmu's reset_after_failure, the other the post-PASS reassert if it is not the last plan entry's turn. Asserting reset is the safe direction.
// Reads: only the GMU window and RSCC SEQ_BUSY_DRV0 (ShengGmu's one RSCC read); the GPU block is written (six GBIF stores) but never read; CX_MISC and PDC are
// neither read nor written (CX_MISC is not even mapped).
// Windows that exist for the guard: 0 = GMU (0x3d37000 + 0x68000), 1 = RSCC (0x3d50000 + 0x10000, read only), 3 = GPU block (0x3d00000 + 0x40000).
#ifndef AMETHYST_GPU_G4D_H
#define AMETHYST_GPU_G4D_H
#include <stddef.h>
#include <stdint.h>
#include "AdrenoFirmware.h"

#define AG4D_WIN_GMU 0u
#define AG4D_WIN_RSCC 1u
#define AG4D_WIN_GPU 3u
#define AG4D_TCM_MAX 192u
#define AG4D_HEAD 2u           // FALNEXT, FAL before the TCM words
#define AG4D_TAIL 22u          // plan entries after the TCM words (HFI_CTRL_INIT is the last of them)
#define AG4D_EXPECT_TCM 139u   // 123 ITCM + 10 + 6 DTCM words for the pinned firmware (6adcbf43...); anything else is refused
#define AG4D_PLAN_TOTAL (AG4D_HEAD + AG4D_EXPECT_TCM + AG4D_TAIL)   // 163 stores of ShengGmuLoadAndStartHfi
#define AG4D_MAX_STORES (AG4D_PLAN_TOTAL + 1u + 2u)                // + the post-PASS reassert + two recovery stores
#define AG4D_SYSRESET 0x47000u

struct ag4d_tcm {uint32_t offset, value;};
struct ag4d_fixed {unsigned window; uint32_t offset, value;};

// The tail of the plan (after the TCM words). hfi and log iovas are filled in at init (entries 2 and 7).
static const struct ag4d_fixed ag4d_tail[AG4D_TAIL] = {
    {0, 0x47070u, 0u},            // 0 FW_INIT_RESULT
    {0, 0x47004u, 2u},            // 1 BOOT_CONFIG
    {0, 0x47614u, 0u},            // 2 HFI_QTBL_ADDR = hfi iova (init)
    {0, 0x47610u, 1u},            // 3 HFI_QTBL_INFO
    {0, 0x57c44u, 0x80c808c0u},   // 4 AHB_FENCE_RANGE_0
    {0, 0x470b4u, 0x4052u},       // 5 CM3_CFG
    {0, 0x47728u, 0x08030000u},   // 6 GENERAL_10
    {0, 0x47720u, 0u},            // 7 GENERAL_8 = log iova | 3 (init)
    {3, 0xf00cu, 0x71e20u},       // 8..13 GBIF (GPU window)
    {3, 0xf010u, 0x71e20u},
    {3, 0xf014u, 0x71e20u},
    {3, 0xf018u, 0x71e20u},
    {3, 0xf000u, 0x20023000u},
    {3, 0xf000u, 0x20023000u},
    {0, 0x4642cu, 0x33u},         // 14 MRC_GBIF_QOS_CTRL
    {0, 0x4603cu, 1u},            // 15 SYS_BUS_CONFIG
    {0, 0x46000u, 1u},            // 16 ICACHE_CONFIG
    {0, 0x46004u, 1u},            // 17 DCACHE_CONFIG
    {0, 0x47000u, 1u},            // 18 CM3_SYSRESET = 1 (still held)
    {0, 0x47724u, 0u},            // 19 GENERAL_9
    {0, 0x47000u, 0u},            // 20 CM3_SYSRESET = 0: THE RELEASE
    {0, 0x47618u, 1u},            // 21 HFI_CTRL_INIT
};
#define AG4D_T_HFI_ADDR 2u
#define AG4D_T_GENERAL_8 7u
#define AG4D_T_RESET_HELD 18u
#define AG4D_T_RELEASE 20u

struct ag4d_guard {
    struct ag4d_tcm tcm[AG4D_TCM_MAX];
    unsigned tcm_count;
    uint32_t hfi_iova, log_iova;
    unsigned next;              // plan entries stored so far (0..AG4D_PLAN_TOTAL)
    unsigned stores;            // every store that reached the bus (plan + post-PASS + recovery)
    unsigned refused;
    unsigned extra_reset;       // SYSRESET = 1 stores outside the plan (recovery / post-PASS)
    unsigned released;          // 1 once the release store went out
    unsigned post_pass;         // 1 once the post-PASS reassert was stored
    unsigned reads_refused;
    uint32_t first_refused_window, first_refused_offset, first_refused_value;
    unsigned ready;             // ag4d_init succeeded
};

// The word offset in the GMU window of a CM3 TCM word: ShengGmu.c's core_offset((reg)) = reg * 4 - 0x37000.
static inline uint32_t ag4d_core_offset(uint32_t word) {return (word << 2) - 0x37000u;}

// Builds the TCM store list from the firmware's own block plan (AdrenoFirmwarePlanGmu with ShengGmu's three regions): blocks in plan order, region 1 (ITCM,
// address 0, 0x4000 B) and region 3 (DTCM, address 0x10004000, 0x4000 B) only; region 2 (icache) is RAM. Returns the number of words, 0 on any inconsistency.
static inline unsigned ag4d_tcm_plan(struct ag4d_guard *g, const uint8_t *fw, size_t fw_bytes, const AdrenoFirmwareBlock *blocks, size_t count) {
    unsigned n = 0;
    for (size_t i = 0; i < count; ++i) {
        const AdrenoFirmwareBlock *b = blocks + i;
        if (!b->bytes || (b->region_identifier != 1 && b->region_identifier != 3)) continue;
        if ((b->bytes & 3) || b->payload_offset > fw_bytes || b->bytes > fw_bytes - b->payload_offset) return 0;
        for (uint32_t at = 0; at < b->bytes; at += 4) {
            if (n >= AG4D_TCM_MAX) return 0;
            uint32_t reg, word;
            if (b->region_identifier == 1) {
                if (b->address >= 0x4000u || b->address + at >= 0x4000u) return 0;
                reg = 0x1b400u + b->address / 4;
            } else {
                if (b->address < 0x10004000u || b->address - 0x10004000u + at >= 0x4000u) return 0;
                reg = 0x1c400u + (b->address - 0x10004000u) / 4;
            }
            reg += at / 4;
            const uint8_t *p = fw + b->payload_offset + at;
            word = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
            g->tcm[n].offset = ag4d_core_offset(reg);
            g->tcm[n].value = word;
            ++n;
        }
    }
    return n;
}
// Initialises the guard. Refuses (returns 0, nothing allowed) unless the TCM list has exactly AG4D_EXPECT_TCM words.
static inline int ag4d_init(struct ag4d_guard *g, const uint8_t *fw, size_t fw_bytes, const AdrenoFirmwareBlock *blocks, size_t count, uint32_t hfi_iova,
                            uint32_t log_iova) {
    *g = (struct ag4d_guard){0};
    g->tcm_count = ag4d_tcm_plan(g, fw, fw_bytes, blocks, count);
    g->hfi_iova = hfi_iova;
    g->log_iova = log_iova;
    if (g->tcm_count != AG4D_EXPECT_TCM) return 0;
    g->ready = 1;
    return 1;
}
// The plan entry i: window, offset, value. i < AG4D_PLAN_TOTAL.
static inline void ag4d_entry(const struct ag4d_guard *g, unsigned i, unsigned *window, uint32_t *offset, uint32_t *value) {
    if (i < AG4D_HEAD) {   // FALNEXT_INTF 0x1f7ed then FAL_INTF 0x1f7ec (ShengGmu.c order)
        *window = 0; *offset = i == 0 ? 0x46fb4u : 0x46fb0u; *value = 1; return;
    }
    i -= AG4D_HEAD;
    if (i < g->tcm_count) {*window = 0; *offset = g->tcm[i].offset; *value = g->tcm[i].value; return;}
    i -= g->tcm_count;
    *window = ag4d_tail[i].window; *offset = ag4d_tail[i].offset; *value = ag4d_tail[i].value;
    if (i == AG4D_T_HFI_ADDR) *value = g->hfi_iova;
    if (i == AG4D_T_GENERAL_8) *value = g->log_iova | 3u;
}
static inline unsigned ag4d_is_tcm_entry(const struct ag4d_guard *g, unsigned i) {return i >= AG4D_HEAD && i < AG4D_HEAD + g->tcm_count;}
static inline unsigned ag4d_is_release(const struct ag4d_guard *g, unsigned i) {return i == AG4D_HEAD + g->tcm_count + AG4D_T_RELEASE;}
// Asked before EVERY device store. Returns 1 = the store may reach the bus (and is counted); 0 = refused (recorded, the bus is not touched).
static inline int ag4d_allow(struct ag4d_guard *g, unsigned window, uint32_t offset, uint32_t value) {
    if (!g->ready) goto refuse;
    if (g->next < AG4D_PLAN_TOTAL) {
        unsigned w; uint32_t o, v;
        ag4d_entry(g, g->next, &w, &o, &v);
        if (window == w && offset == o && value == v) {
            if (ag4d_is_release(g, g->next)) g->released = 1;
            ++g->next; ++g->stores;
            return 1;
        }
    } else if (!g->post_pass && g->next == AG4D_PLAN_TOTAL && window == AG4D_WIN_GMU && offset == AG4D_SYSRESET && value == 1u) {
        g->post_pass = 1; ++g->stores;   // the post-PASS reassert, only after every plan entry
        return 1;
    }
    // Not the next plan entry: only asserting reset (SYSRESET = 1) is allowed, twice at most (the safe direction, at any time).
    if (window == AG4D_WIN_GMU && offset == AG4D_SYSRESET && value == 1u && g->extra_reset < 2u) {
        ++g->extra_reset; ++g->stores;
        return 1;
    }
refuse:
    if (!g->refused) {g->first_refused_window = window; g->first_refused_offset = offset; g->first_refused_value = value;}
    ++g->refused;
    return 0;
}
// Reads: the GMU window; RSCC only SEQ_BUSY_DRV0 (0x404); the GPU block, CX_MISC (window 4) and PDC (window 2) never (gen8 ShengGmu reads none of them).
static inline int ag4d_read_allowed(struct ag4d_guard *g, unsigned window, uint32_t offset) {
    if (window == AG4D_WIN_GMU) return 1;
    if (window == AG4D_WIN_RSCC && offset == 0x404u) return 1;
    ++g->reads_refused;
    return 0;
}
// The expected number of plan stores after a successful load (everything but the post-PASS reassert).
static inline int ag4d_plan_complete(const struct ag4d_guard *g) {return g->next == AG4D_PLAN_TOTAL;}

// ---- verdict (Home gate: 1 = PASS) ----
// -30 precondition (payloads/firmware/guard/maps; nothing written)  -33 ShengGmu refused before any store (argument/busy/firmware/poisoned)
// -36 timeout (FW_INIT or HFI)  -37 I/O  -38 the guard refused a store  -39 post-check (state mismatch: TCM readback or configuration readback, before release)
// -40 fault bits  -41 clock service  -42 STOP: a failure after stores and the reset could not be verified  -43 PASS reached but the post-PASS reassert not verified
// -44 PASS reached but result fields/store count do not match the plan.
// ShengGmuStatus values: 0 ok, 1 argument, 2 firmware, 3 busy, 4 io, 5 state, 6 timeout, 7 clock, 8 poisoned, 9 fault, 10 protocol.
struct ag4d_result_view {unsigned status, phase, hash, reset_verified, fw_ready, hfi_ready; uint32_t init_result, hfi_status;};
static inline int ag4d_verdict(const struct ag4d_guard *g, const struct ag4d_result_view *r, unsigned reassert_verified) {
    if (!g->ready) return -30;
    if (g->refused) return -38;
    if (r->status != 0) {
        if (g->stores > 0 && !r->reset_verified) return -42;
        switch (r->status) {
        case 1: case 2: case 3: case 8: return -33;
        case 4: return -37;
        case 5: return -39;
        case 6: return -36;
        case 7: return -41;
        case 9: return -40;
        default: return -33;
        }
    }
    if (!reassert_verified) return -43;
    if (!ag4d_plan_complete(g) || !g->released || !g->post_pass || g->stores != AG4D_PLAN_TOTAL + 1u || g->extra_reset != 0u) return -44;
    if (r->phase != 7 || !r->hash || !r->fw_ready || !r->hfi_ready) return -44;
    if (r->init_result != 0xbabefaceu && r->init_result != 0x100u) return -44;   // owner decision: both values are accepted, logged either way
    return 1;
}
#endif
