// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G3c (PLAN-gpu-G3.md section 3): the GMU's SMMU context, sheng-gpu-power=5, as pure functions host-tested by check-gpu-g3c.c.
// Mode 5 = mode 4 (the G2 stores, the SMMU survey, the pool round trip: AmethystGpuCx.h, unchanged) + the first stores to the GPU SMMU
// (kgsl-smmu@3da0000, NOT the apps SMMU), made by the ArmSmmu4K kit through NativeAdrenoGmuContext::bringUp, but only through the guard below.
//
// THE GUARD. Every device store of the kit goes through struct ArmSmmu4KIo's write32/write64 callbacks, and the probe hands the kit an Io
// whose two write callbacks call ag3_allow() first; a store that is not allowed never reaches the bus (the kit sees an I/O error and runs its
// own quarantine/disable path, whose stores are in the allow-list too). The allow-list is the plan's, with the kit's encoder values pinned
// (the host test re-derives them from the kit's own encoder for the live ID registers and compares):
//   bank 1 (context bank page 0x21000 = (32 pages + 1) * 0x1000, from ID1 0x40000016), ASID 1, stream-match slot 2, stream ID 5.
//   prefix, in this exact order (15 stores), TTBR0 being the only value not a constant (ASID 1 << 48 | the page-table root, a kernel page):
//     1 SCTLR 0x21000=0   2 CBA2R[1] 0x1804=1   3 CBAR[1] 0x1004=0x1f300   4 TCR2 0x21010=0x38011   5 TCR 0x21030=0x80803520
//     6 TTBR0 0x21020 (64-bit)   7 TTBR1 0x21028=1<<48 (64-bit)   8 MAIR0 0x21038=0xff44   9 MAIR1 0x2103c=0   10 FSR 0x21058=0xffffffff (w1c)
//     11 TLBIASID 0x21610=1   12 TLBSYNC 0x217f0=0xffffffff   13 SCTLR 0x21000=0x1167 (only after the read-back of 2-9 validated, M still 0)
//     14 S2CR[2] 0xc08=1   15 SMR[2] 0x808=0x80000005
//   after the prefix, or on any failure before it completes (the kit's own recovery): SCTLR 0x21000=0, TLBIASID 0x21610=1, TLBSYNC 0x217f0,
//   S2CR[2]=0x20000 (FAULT), SMR[2]=0x80000005. Nothing else: not sCR0, not another bank, not another slot, not TLBIALL/TLBIVA, not GR0 other than
//   slot 2's S2CR/SMR. 64 stores in all at most.
#ifndef AMETHYST_GPU_G3C_H
#define AMETHYST_GPU_G3C_H
#include <stddef.h>
#include <stdint.h>
#include "AmethystGpuCx.h"

#define AG3_BANK 1u
#define AG3_ASID 1u
#define AG3_SLOT 2u
#define AG3_SID 5u
#define AG3_WINDOW 0x40000u                 // the whole kgsl-smmu@3da0000 reg: ID1 0x40000016 = 2 x 32 pages of 4 KiB
#define AG3_ID1 0x40000016u
#define AG3_CB 0x21000u                     // bank 1's context bank page
#define AG3_S2CR (0xc00u + 4u * AG3_SLOT)   // 0xc08
#define AG3_SMR (0x800u + 4u * AG3_SLOT)    // 0x808
#define AG3_FAULT 0x00020000u               // S2CR type FAULT, the value every slot reads before the stage
#define AG3_SMR_VALUE (0x80000000u | AG3_SID)
#define AG3_MAX_STORES 64u
#define AG3_MAX_TLB 8u
#define AG3_MISMATCH_OK 0x108u              // V38's raw read-back mask: TCR2 (TBI reads 1) and SCTLR (ASIDPNE reads 0), tolerated by the kit

struct ag3_store {unsigned bytes; uint32_t offset; uint64_t value; unsigned dynamic;};
#define AG3_PREFIX 15u
static const struct ag3_store ag3_prefix[AG3_PREFIX] = {
    {4, AG3_CB + 0x000, 0x00000000u, 0},
    {4, 0x1000u + 0x800u + 4u * AG3_BANK, 0x00000001u, 0},
    {4, 0x1000u + 4u * AG3_BANK, 0x0001f300u, 0},
    {4, AG3_CB + 0x010, 0x00038011u, 0},
    {4, AG3_CB + 0x030, 0x80803520u, 0},
    {8, AG3_CB + 0x020, 0, 1},
    {8, AG3_CB + 0x028, 0x0001000000000000ull, 0},
    {4, AG3_CB + 0x038, 0x0000ff44u, 0},
    {4, AG3_CB + 0x03c, 0x00000000u, 0},
    {4, AG3_CB + 0x058, 0xffffffffu, 0},
    {4, AG3_CB + 0x610, AG3_ASID, 0},
    {4, AG3_CB + 0x7f0, 0xffffffffu, 0},
    {4, AG3_CB + 0x000, 0x00001167u, 0},
    {4, AG3_S2CR, 0x00000001u, 0},
    {4, AG3_SMR, AG3_SMR_VALUE, 0},
};

struct ag3_guard {
    unsigned next;        // prefix entries matched so far
    unsigned stores;      // stores allowed (= performed)
    unsigned refused;     // stores refused (never performed)
    unsigned recovering;  // a recovery store came before the prefix completed
    unsigned tlbi, sync;  // TLBIASID / TLBSYNC stores
    uint64_t ttbr0;       // the TTBR0 value stored
    uint32_t first_refused_offset, first_refused_bytes;
    uint64_t first_refused_value;
};

// TTBR0: ASID 1 in 63:48, a page-aligned nonzero root below 2^36 (ID2.OAS = 36 bits) in the rest.
static inline int ag3_ttbr0_ok(uint64_t v) {
    const uint64_t pa = v & 0x0000ffffffffffffull;
    return (v >> 48) == AG3_ASID && pa && !(pa & 0xfffull) && pa < (1ull << 36);
}
static inline int ag3_refuse(struct ag3_guard *g, unsigned bytes, size_t at, uint64_t value) {
    if (!g->refused++) {g->first_refused_offset = (uint32_t)at; g->first_refused_bytes = bytes; g->first_refused_value = value;}
    return 0;
}
// 1: the store may be performed (state advanced); 0: refused, the caller must not touch the bus.
static inline int ag3_allow(struct ag3_guard *g, unsigned bytes, size_t at, uint64_t value) {
    if (g->stores >= AG3_MAX_STORES) return ag3_refuse(g, bytes, at, value);
    if (!g->recovering && g->next < AG3_PREFIX) {
        const struct ag3_store *e = &ag3_prefix[g->next];
        if (e->bytes == bytes && e->offset == at && (e->dynamic ? ag3_ttbr0_ok(value) : e->value == value)) {
            if (e->dynamic) g->ttbr0 = value;
            if (e->offset == AG3_CB + 0x610) ++g->tlbi;
            if (e->offset == AG3_CB + 0x7f0) ++g->sync;
            ++g->next; ++g->stores;
            return 1;
        }
    }
    int ok = 0;
    if (bytes == 4) {
        if (at == AG3_CB + 0x000) ok = value == 0;
        else if (at == AG3_CB + 0x610) ok = value == AG3_ASID && g->tlbi < AG3_MAX_TLB;
        else if (at == AG3_CB + 0x7f0) ok = value == 0xffffffffu && g->sync < AG3_MAX_TLB;
        else if (at == AG3_S2CR) ok = value == AG3_FAULT;
        else if (at == AG3_SMR) ok = value == AG3_SMR_VALUE;
    }
    if (!ok) return ag3_refuse(g, bytes, at, value);
    if (g->next < AG3_PREFIX) g->recovering = 1;
    if (at == AG3_CB + 0x610) ++g->tlbi;
    if (at == AG3_CB + 0x7f0) ++g->sync;
    ++g->stores;
    return 1;
}

// Gate (the plan's gpb_gmu_context_gate, with ID1 pinned): 0 = go, else the first failed condition, and nothing is written.
// r is the G2/G3b result after the pool test (verdict 1 means the SMMU survey passed: ID0-2 exact, gfsr 0, no valid SMR, every S2CR FAULT).
static inline unsigned ag3_gate(const struct agc_result *r, const struct agc_pool *p) {
    if (r->verdict != 1 || r->smmu_reads == 0) return 1;
    if (!r->powered) return 2;
    if (r->smr_valid) return 3;
    if (r->num_smr <= AG3_SLOT || r->smr[AG3_SLOT] != 0 || r->s2cr[AG3_SLOT] != AG3_FAULT) return 4;
    if (r->id1 != AG3_ID1 || (r->id1 & 0xffu) <= AG3_BANK || AG3_CB + 0x1000u > AG3_WINDOW) return 5;
    if (!p || p->words != AGC_POOL_WORDS) return 6;
    if (p->pattern_bad || p->zero_bad) return 7;
    return 0;
}
static inline const char *ag3_gate_text(unsigned gate) {
    static const char *const text[] = {"ok", "survey not passed", "cx or vote clock off", "an smr is valid", "slot 2 not free",
                                       "id1 or bank 1 outside the window", "pool not tested", "pool round trip failed"};
    return gate < sizeof text / sizeof *text ? text[gate] : "?";
}

// Verdict: 1 PASS. -14 gate failed (nothing written); -15 the SMMU window could not be mapped; -16 the kit's bring-up reported an error (its own
// quarantine/disable ran); -17 bring-up reported success but a check differs (step not Ready, route not verified, GFSR not 0, a read-back mismatch
// beyond V38's two known bits, or the prefix not completed in order); -18 the guard refused a store (it never reached the bus).
// kit_status: the IOReturn of bringUp; step: its last step (7 = Ready); routes: streams verified; mismatch: the program step's raw mask.
static inline int ag3_verdict(const struct ag3_guard *g, int kit_status, unsigned step, unsigned routes, uint32_t mismatch, uint32_t gfsr) {
    if (g->refused) return -18;
    if (kit_status) return -16;
    if (step != 7 || routes != 1 || gfsr != 0 || (mismatch & ~AG3_MISMATCH_OK) || g->next != AG3_PREFIX || g->recovering) return -17;
    return 1;
}
#endif
