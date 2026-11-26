// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G5b (PLAN-gpu-G5.md sections 4, 15, 16): mode 15, sheng-gpu-power=15. The GPU's own SMMU context: context bank 0, ASID 2, stream-match slot 0,
// SID 0, built by NativeAdreno's NativeAdrenoGpuContext (SQE, ring, memptrs, power-up list and scratch buffers mapped) while G4f's GX request is held,
// after G5a's survey; then the release and G5-0's power-down. The kit's 1536 MiB user-buffer pool is forced off.
// Device stores of this stage, all in the GPU SMMU (0x3da0000), 18 in all: ACTLR, the kit's 15-store programming and attach prefix, and the first
// map's TLBIASID + sync. Bank 1 / slot 2 (the GMU's, G3c) are never touched.
// The registers of an unused bank hold random reset content (G5b0 survey): the gate looks only at CBAR, CBA2R, FSR, the translation-enable bit,
// the global fault status and stream slot 0. Everything else is overwritten by the stores.
// Host-tested by check-gpu-g5b.c and, with the real kit through the real probe, check-gpu-chain.cpp.
#ifndef AMETHYST_GPU_G5B_H
#define AMETHYST_GPU_G5B_H
#include <stddef.h>
#include <stdint.h>

#define AG5C_BANK 0u
#define AG5C_ASID 2u
#define AG5C_SLOT 0u
#define AG5C_SID 0u
#define AG5C_CB 0x20000u
#define AG5C_CBAR 0x1000u
#define AG5C_CBA2R 0x1800u
#define AG5C_S2CR 0xc00u
#define AG5C_SMR 0x800u
#define AG5C_FAULT 0x00020000u               // S2CR type FAULT
#define AG5C_SMR_VALUE 0x80000000u           // valid, SID 0, mask 0
#define AG5C_ACTLR 0x32bu                    // the DT's qcom,actlr, written by upstream before the kit
#define AG5C_PREFIX 16u
#define AG5C_STORES 18u                      // the prefix, then the first map's TLBIASID and sync
#define AG5C_MAX_STORES 64u
#define AG5C_MAX_TLB 8u
// After the bring-up the probe reads the bank back itself (the kit's GPU context report does not carry these). Bank 1 showed two hardware read quirks:
// SCTLR.ASIDPNE reads 0 (0x1167 -> 0x167) and TCR2 reads its two TBI bits as 1.
#define AG5C_SCTLR_IGNORE 0x1000u
#define AG5C_SCTLR_WANT 0x167u
#define AG5C_CBAR_WANT 0x1f300u
#define AG5C_TCR2_WANT 0x38011u
#define AG5C_TCR2_IGNORE 0x60u
#define AG5C_TCR_WANT 0x80803510u
#define AG5C_FSR_FAULTS 0x800001feu          // FSR's fault bits; bits 10:9 are the format field

struct ag5c_store {unsigned bytes; uint32_t offset; uint64_t value; unsigned dynamic;};
static const struct ag5c_store ag5c_prefix[AG5C_PREFIX] = {
    {4, AG5C_CB + 0x004, AG5C_ACTLR, 0},
    {4, AG5C_CB + 0x000, 0x00000000u, 0},
    {4, AG5C_CBA2R, 0x00000001u, 0},
    {4, AG5C_CBAR, 0x0001f300u, 0},
    {4, AG5C_CB + 0x010, 0x00038011u, 0},
    {4, AG5C_CB + 0x030, 0x80803510u, 0},
    {8, AG5C_CB + 0x020, 0, 1},                    // TTBR0: ASID 2 and the kit's table root
    {8, AG5C_CB + 0x028, 0x0002000000000000ull, 0},
    {4, AG5C_CB + 0x038, 0x0000ff44u, 0},
    {4, AG5C_CB + 0x03c, 0x00000000u, 0},
    {4, AG5C_CB + 0x058, 0xffffffffu, 0},
    {4, AG5C_CB + 0x610, AG5C_ASID, 0},
    {4, AG5C_CB + 0x7f0, 0xffffffffu, 0},
    {4, AG5C_CB + 0x000, 0x00001167u, 0},
    {4, AG5C_S2CR, 0x00000000u, 0},                // translate with bank 0
    {4, AG5C_SMR, AG5C_SMR_VALUE, 0},
};

struct ag5c_guard {
    unsigned enabled, next, stores, refused, recovering, tlbi, sync;
    uint64_t ttbr0;
    uint32_t first_refused_offset, first_refused_bytes;
    uint64_t first_refused_value;
};
static inline int ag5c_ttbr0_ok(uint64_t v) {
    const uint64_t pa = v & 0x0000ffffffffffffull;
    return (v >> 48) == AG5C_ASID && pa && !(pa & 0xfffull) && pa < (1ull << 36);
}
static inline int ag5c_refuse(struct ag5c_guard *g, unsigned bytes, size_t at, uint64_t value) {
    if (!g->refused++) {g->first_refused_offset = (uint32_t)at; g->first_refused_bytes = bytes; g->first_refused_value = value;}
    return 0;
}
// 1: the store may be performed; 0: refused, the bus is not touched.
static inline int ag5c_allow(struct ag5c_guard *g, unsigned bytes, size_t at, uint64_t value) {
    if (!g->enabled || g->stores >= AG5C_MAX_STORES) return ag5c_refuse(g, bytes, at, value);
    if (!g->recovering && g->next < AG5C_PREFIX) {
        const struct ag5c_store *e = &ag5c_prefix[g->next];
        if (e->bytes == bytes && e->offset == at && (e->dynamic ? ag5c_ttbr0_ok(value) : e->value == value)) {
            if (e->dynamic) g->ttbr0 = value;
            if (e->offset == AG5C_CB + 0x610) ++g->tlbi;
            if (e->offset == AG5C_CB + 0x7f0) ++g->sync;
            ++g->next; ++g->stores;
            return 1;
        }
    }
    // Outside the prefix: TLB maintenance of ASID 2, and the kit's quarantine / disable, all within bank 0 and slot 0.
    int ok = 0;
    if (bytes == 4) {
        if (at == AG5C_CB + 0x000) ok = value == 0;
        else if (at == AG5C_CB + 0x610) ok = value == AG5C_ASID && g->tlbi < AG5C_MAX_TLB;
        else if (at == AG5C_CB + 0x7f0) ok = value == 0xffffffffu && g->sync < AG5C_MAX_TLB;
        else if (at == AG5C_S2CR) ok = value == AG5C_FAULT;
        else if (at == AG5C_SMR) ok = value == AG5C_SMR_VALUE;
    }
    if (!ok) return ag5c_refuse(g, bytes, at, value);
    if (g->next < AG5C_PREFIX) g->recovering = 1;
    if (at == AG5C_CB + 0x610) ++g->tlbi;
    if (at == AG5C_CB + 0x7f0) ++g->sync;
    ++g->stores;
    return 1;
}

// What the gate reads, before anything is stored.
struct ag5c_before {uint32_t gfsr, cbar, cba2r, sctlr, fsr, s2cr, smr, ttbr0_lo, ttbr0_hi, tcr, mair0;};   // the last four are logged only
// 0 = go; else the first failed condition (nothing is written).
static inline unsigned ag5c_gate(const struct ag5c_before *b) {
    if (b->gfsr) return 1;
    if (b->cbar) return 2;
    if (b->cba2r) return 3;
    if (b->fsr & AG5C_FSR_FAULTS) return 4;
    if (b->fsr) return 4;                        // the owner's condition: FSR reads 0
    if (b->sctlr & 1u) return 5;                 // translation enabled: someone uses the bank
    if (b->s2cr != AG5C_FAULT) return 6;
    if (b->smr) return 7;
    return 0;
}
static const char *const ag5c_gate_text[] = {"ok", "global fault status", "cbar not 0", "cba2r not 0", "fsr not 0", "translation enabled", "slot 0 s2cr not fault",
                                            "slot 0 smr not free"};
// ---- verdict, after the power-down's own verdict was 1 ----
// 1 PASS; -70 gate (nothing written); -71 the kit's bring-up failed (its quarantine/disable ran); -72 a post-check differs; -73 the guard refused a store;
// -74 the kit reserved a buffer pool although it was forced off.
struct ag5c_result {
    unsigned ran, gate, status, step, routes, spans, oas, enabled, pool_bytes_mib, readback_failed;
    uint32_t gfsr_after, fsr_after, sctlr, cbar, s2cr, smr, tcr, tcr2, ttbr0_lo, ttbr0_hi;
    struct ag5c_before before;
};
static inline int ag5c_readback_ok(const struct ag5c_guard *g, const struct ag5c_result *r) {
    return !r->readback_failed && (r->sctlr & ~AG5C_SCTLR_IGNORE) == AG5C_SCTLR_WANT && r->cbar == AG5C_CBAR_WANT && r->s2cr == 0u && r->smr == AG5C_SMR_VALUE &&
           r->tcr == AG5C_TCR_WANT && (r->tcr2 & ~AG5C_TCR2_IGNORE) == (AG5C_TCR2_WANT & ~AG5C_TCR2_IGNORE) &&
           r->ttbr0_lo == (uint32_t)g->ttbr0 && r->ttbr0_hi == (uint32_t)(g->ttbr0 >> 32);
}
static inline int ag5c_verdict(const struct ag5c_guard *g, const struct ag5c_result *r) {
    if (!r->ran) return -72;
    if (r->gate) return -70;
    if (g->refused) return -73;
    if (r->pool_bytes_mib) return -74;
    if (r->status) return -71;
    if (r->step != 7u || r->routes != 1u || r->spans != 5u || !r->enabled || !ag5c_readback_ok(g, r) || r->gfsr_after || (r->fsr_after & AG5C_FSR_FAULTS) ||
        g->next != AG5C_PREFIX || g->recovering || g->stores != AG5C_STORES) return -72;
    return 1;
}
#endif
