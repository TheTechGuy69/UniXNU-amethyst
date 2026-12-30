// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G5e (PLAN-gpu-G5e.md): mode 18, sheng-gpu-power=18. Start the command processor (still in secure mode) and check it runs: CP_ME_INIT, a NOP
// and one CP_MEM_WRITE, each ending in a timestamp fence; NativeAdreno's ring and CP-init classes drive it from the probe. This header is the guard, the
// read list and the verdict. After G5d, while G4f's GX request is held; a CP failure still ends in the release and the power-down.
// 15 stores in order (the GPU block), repeats of a write pointer only while the GMU's AHB fence says it was dropped, and the aperture pair for the BR
// pipe's fault words. A write-pointer store needs the ring in RAM to be exactly the expected words, the rest of the ring and the power-up page zero, and
// the earlier fences seen. Host-tested by check-gpu-g5e.c and, with the real kit through the real probe against a software CP, check-gpu-chain.cpp.
#ifndef AMETHYST_GPU_G5E_H
#define AMETHYST_GPU_G5E_H
#include <stdint.h>

#define AG5F_STORES 15u
#define AG5F_WPTR 0x201cu
#define AG5F_APERTURE 0x2070u
#define AG5F_APERTURE_BR 0x1000u
#define AG5F_SQE_CNTL 0x2054u
#define AG5F_RING_BYTES 0x8000u
#define AG5F_PAGE 0x1000u
#define AG5F_RING_USED 37u
#define AG5F_SCRATCH_VALUE 0x05e9a810u
#define AG5F_MAX_RETRIES 200u
#define AG5F_FENCE_US 200000u
#define AG5F_IDLE_US 100000u
#define AG5F_FENCE_POLLS 10000u            // 20 us apart: the count bound beside the clock
#define AG5F_FSR_FAULTS 0x800001feu        // as G5b: 0x400 is the format field
#define AG5F_INT0_HANG (1u << 23)
#define AG5F_CX_BUSY_BIT (1u << 23)
static const uint32_t ag5f_store[AG5F_STORES][2] = {
    {0x2058, 0x00100000}, {0x205c, 0},                                        // SQE base
    {0x2000, 0x00200000}, {0x2004, 0}, {0x2008, 0x0000020c},                  // ring base, size
    {0x2010, 0x00300000}, {0x2014, 0}, {AG5F_WPTR, 0}, {0x20b0, 0},           // RPTR shadow, write pointer, fence scratch
    {0x2020, 0x00300008}, {0x2024, 0},                                        // BV RPTR shadow
    {AG5F_SQE_CNTL, 1},                                                       // the CP starts
    {AG5F_WPTR, 17}, {AG5F_WPTR, 26}, {AG5F_WPTR, 37},                        // CP_ME_INIT, NOP, CP_MEM_WRITE
};
#define AG5F_FENCE(n) 0x48082c01u, (n), 0x70460004u, 0x88000031u, 0x00300004u, 0x00000000u, (n)
static const uint32_t ag5f_ring[AG5F_RING_USED] = {
    0x70970001u, 0x08000000u,                                                                                   // CP_THREAD_CONTROL
    0x70c80007u, 0x0000014bu, 0x00000003u, 0x20000000u, 0x00000002u, 0x00301000u, 0x00000000u, 0x80000000u,     // CP_ME_INIT
    AG5F_FENCE(1u),
    0x70100001u, 0x00000000u, AG5F_FENCE(2u),                                                                   // CP_NOP
    0x703d8003u, 0x00302000u, 0x00000000u, AG5F_SCRATCH_VALUE, AG5F_FENCE(3u),                                  // CP_MEM_WRITE
};
struct ag5f_guard {
    unsigned enabled, next, refused;
    unsigned aperture;                      // 0 unused, 1 BR selected, 2 back to none
    unsigned dropped, retries;              // dropped: the last fence status read said the write was lost
    unsigned fences_seen;
    const volatile uint32_t *ring, *pwrup;  // CPU mappings, for the write-pointer rule
    uint32_t first_refused_offset, first_refused_value;
};
static inline int ag5f_refuse(struct ag5f_guard *g, uint32_t offset, uint32_t value) {
    if (!g->refused++) {g->first_refused_offset = offset; g->first_refused_value = value;}
    return 0;
}
// The ring holds exactly the expected words up to `used`, zero beyond; the power-up page is zero.
static inline int ag5f_ring_ok(const struct ag5f_guard *g, uint32_t used) {
    if (!g->ring || !g->pwrup || used > AG5F_RING_USED) return 0;
    for (uint32_t i = 0; i < AG5F_RING_BYTES / 4u; ++i) if (g->ring[i] != (i < used ? ag5f_ring[i] : 0u)) return 0;
    for (uint32_t i = 0; i < AG5F_PAGE / 4u; ++i) if (g->pwrup[i]) return 0;
    return 1;
}
// 1: a repeat of the last write pointer (dropped by the register fence), 2: the next store in order or an aperture store; 0: refused.
static inline int ag5f_write_allowed(struct ag5f_guard *g, uint32_t offset, uint32_t value) {
    if (!g->enabled || g->refused) return ag5f_refuse(g, offset, value);
    if (offset == AG5F_APERTURE) {
        if (g->aperture == 0 && value == AG5F_APERTURE_BR) {g->aperture = 1; return 2;}
        if (g->aperture == 1 && value == 0) {g->aperture = 2; return 2;}
        return ag5f_refuse(g, offset, value);
    }
    if (g->aperture) return ag5f_refuse(g, offset, value);          // nothing but the aperture pair once the fault read began
    if (offset == AG5F_WPTR && value && g->next && ag5f_store[g->next - 1][0] == AG5F_WPTR && ag5f_store[g->next - 1][1] == value && g->dropped) {
        if (g->retries >= AG5F_MAX_RETRIES || !ag5f_ring_ok(g, value)) return ag5f_refuse(g, offset, value);
        ++g->retries;
        return 1;
    }
    if (g->next >= AG5F_STORES || ag5f_store[g->next][0] != offset || ag5f_store[g->next][1] != value) return ag5f_refuse(g, offset, value);
    if (offset == AG5F_WPTR && value) {
        const unsigned before = value == 17u ? 0u : value == 26u ? 1u : 2u;
        if (g->fences_seen != before || !ag5f_ring_ok(g, value)) return ag5f_refuse(g, offset, value);
    }
    ++g->next;
    g->dropped = 0;
    return 2;
}
enum {AG5F_WIN_GPU, AG5F_WIN_GMU, AG5F_WIN_SMMU};
#define AG5F_FENCE_STATUS 0x57c4cu         // GMU: AHB fence status, bit 0
#define AG5F_CX_BUSY 0x57c30u              // GMU: GPU CX busy status
// G7f-1c-a (PLAN-gpu-G7f.md section 18): the registers NativeAdrenoRing::stallState and ::progressState read, as byte offsets in the GPU window:
// RBBM_STATUS..STATUS3, RBBM_INT_0_STATUS, CP_HW_FAULT, CP_STATUS_1, CP_PROTECT_STATUS, CP_RB_RPTR/WPTR, CP_IB1/IB2 base and remaining,
// CP_ROQ_AVAIL_IB1/IB2, the BV thread's IB and status registers. Status reads only (no read clears or advances anything); allowed only once the
// live hold forwards backboardd (gG7jDiagReads). Without them the snapshot is refused and, since G7f-1c-a, no longer poisons the ring.
static inline int ag7j_diag_read_listed(uint32_t offset) {
    static const uint32_t regs[] = {0x0210u, 0x0211u, 0x0212u, 0x0213u, 0x0201u, 0x0821u, 0x0825u, 0x0824u, 0x0806u, 0x0807u, 0x0928u, 0x0929u,
                                    0x092au, 0x092bu, 0x092cu, 0x092du, 0x0949u, 0x094au, 0x0a66u, 0x0a6du, 0x0a70u, 0x0a71u, 0x0a72u, 0x0a74u};
    for (unsigned i = 0; i < sizeof regs / 4; ++i) if (regs[i] * 4u == offset) return 1;
    return 0;
}
static inline int ag5f_read_listed(unsigned window, uint32_t offset) {
    static const uint32_t gpu[] = {0x2018u, 0x2058u, 0x205cu, 0x0048u, 0x01a8u, 0x22d4u, 0x22ccu, 0x22dcu, 0x3844u};   // 0x3844 = UCHE_CLIENT_PF (0xe11), gr2f-log: after a fault
    // G8b-1 (b0): 0x1400 = CBFRSYNRA(0) (GR1 = 0x1000, where G5 read CBAR back on hardware): the stream ID of bank 0's fault, read only after one.
    static const uint32_t smmu[] = {0x00048u, 0x20058u, 0x20060u, 0x20064u, 0x20068u, 0x01400u,
        0x2006cu, 0x20020u, 0x20024u, 0x20034u};   // gr2f-log: FSYNR1, TTBR0, CONTEXTIDR, read only after a fault
    if (window == AG5F_WIN_GMU) return offset == AG5F_FENCE_STATUS || offset == AG5F_CX_BUSY;
    if (window == AG5F_WIN_GPU) {for (unsigned i = 0; i < sizeof gpu / 4; ++i) if (gpu[i] == offset) return 1; return 0;}
    if (window == AG5F_WIN_SMMU) {for (unsigned i = 0; i < sizeof smmu / 4; ++i) if (smmu[i] == offset) return 1; return 0;}
    return 0;
}
struct ag5f_result {
    unsigned ran, precondition, stop;       // stop: why the gate refused further accesses (AG5E_*)
    unsigned attach_status, submit_status[3], fence_state[3], observed[3], fences_ok, wptr_dropped, idle, state_read, fault_read;
    uint32_t scratch, rptr, rbbm, int0, cp_global, br_hw, br_int, fsr, far_lo, far_hi, fsynr0, gfsr_before, gfsr, cx_busy, fence_status;
    unsigned flushes, flush_failed;
};
static inline int ag5f_faulted(const struct ag5f_result *r) {
    return r->cp_global || r->br_hw || r->br_int || (r->int0 & AG5F_INT0_HANG) || (r->fsr & AG5F_FSR_FAULTS) || r->gfsr != r->gfsr_before;
}
static inline int ag5f_idle_now(uint32_t rptr, uint32_t rbbm, uint32_t int0, uint32_t cx_busy) {
    return rptr == AG5F_RING_USED && !(rbbm & ~1u) && !(int0 & AG5F_INT0_HANG) && !(cx_busy & AG5F_CX_BUSY_BIT);
}
// ---- verdict, after the earlier stages' verdicts were 1 ----
// 1 PASS; -90 not run or incomplete; -91 guard refused; -92 CP_ME_INIT fence; -93 NOP fence; -94 memory-write fence or scratch; -95 write pointer
// dropped; -96 CP, SMMU or hang fault; -97 not idle; -98 a memory precondition failed (no register written); -99 access failed, GMU fault or GX off.
static inline int ag5f_verdict(const struct ag5f_guard *g, const struct ag5f_result *r) {
    if (!r->ran) return -90;
    if (r->precondition) return -98;
    if (g->refused) return -91;
    if (r->stop) return -99;
    if (r->wptr_dropped) return -95;
    if (ag5f_faulted(r)) return -96;
    if (r->fences_ok < 1) return -92;
    if (r->fences_ok < 2) return -93;
    if (r->fences_ok < 3 || r->scratch != AG5F_SCRATCH_VALUE) return -94;
    if (!r->idle) return -97;
    if (g->next != AG5F_STORES || g->aperture != 2u || !r->state_read || !r->fault_read) return -90;
    return 1;
}
#endif
