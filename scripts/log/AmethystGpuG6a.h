// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G6a (PLAN-gpu-G6.md section 4): mode 20, sheng-gpu-power=20. After a clean G5f, with GX held: a 256 x 256 render target is allocated, filled
// with a poison pattern and mapped into the GPU's SMMU context at iova 0x400000; the CP writes three words through that mapping (fence 5); every word of
// the buffer is then read back. No draw engine is used.
// Stores: the mapping writes page tables in RAM only (the G5b guard stays closed during it, so any SMMU register store is refused, counted and judged);
// the one device store is the ring's write pointer (69), behind ag6a_wptr_allowed. The BR pipe's fault words are not read (that would need the aperture).
// Host-tested by check-gpu-g6a.c and, with the real kit through the real probe against a software CP, check-gpu-chain.cpp. (Prefix ag6a.)
#ifndef AMETHYST_GPU_G6A_H
#define AMETHYST_GPU_G6A_H
#include <stdint.h>
#include "AmethystGpuG5f.h"

#define AG6A_IOVA 0x400000u
#define AG6A_BYTES 0x40000u                 // 256 x 256 x 4, pitch 1024
#define AG6A_WORDS (AG6A_BYTES / 4u)
#define AG6A_PERMISSIONS 3u                 // read | write
#define AG6A_WRITEBACK 0u                   // as the context's other buffers
#define AG6A_SHAREABILITY 2u                // outer
#define AG6A_POISON 0xa5a5a5a5u
#define AG6A_MARKS 3u
#define AG6A_RING_USED 69u
static const uint32_t ag6a_mark[AG6A_MARKS][2] = {{0x00000u, 0x06a00001u}, {0x20200u, 0x06a00002u}, {0x3fffcu, 0x06a00003u}};   // offset, value
// Three CP_MEM_WRITEs (the submit appends fence 5).
static const uint32_t ag6a_words[12] = {
    0x703d8003u, 0x00400000u, 0x00000000u, 0x06a00001u,
    0x703d8003u, 0x00420200u, 0x00000000u, 0x06a00002u,
    0x703d8003u, 0x0043fffcu, 0x00000000u, 0x06a00003u,
};
static const uint32_t ag6a_fence[7] = {AG5F_FENCE(5u)};

struct ag6a_guard {
    unsigned enabled, refused, mapped, wptr_stored, dropped, retries;
    const volatile uint32_t *ring;
    uint32_t first_refused_offset, first_refused_value;
};
// The word the ring must hold at index i: G5e's submissions, G5f's exit, then this stage's, zero beyond.
static inline uint32_t ag6a_ring_word(uint32_t i) {
    if (i < AG5F_RING_USED) return ag5f_ring[i];
    if (i < AG5G_RING_USED) return ag5g_ring_tail[i - AG5F_RING_USED];
    if (i < AG5G_RING_USED + 12u) return ag6a_words[i - AG5G_RING_USED];
    if (i < AG6A_RING_USED) return ag6a_fence[i - AG5G_RING_USED - 12u];
    return 0u;
}
static inline int ag6a_ring_ok(const struct ag6a_guard *g) {
    if (!g->ring) return 0;
    for (uint32_t i = 0; i < AG5F_RING_BYTES / 4u; ++i) if (g->ring[i] != ag6a_ring_word(i)) return 0;
    return 1;
}
// The write pointer 69: 2 the first store, 1 a repeat after the GMU's fence dropped it, 0 refused.
static inline int ag6a_wptr_allowed(struct ag6a_guard *g, uint32_t offset, uint32_t value) {
    if (!g->enabled || g->refused || !g->mapped || offset != AG5F_WPTR || value != AG6A_RING_USED || !ag6a_ring_ok(g)) goto refuse;
    if (!g->wptr_stored) {g->wptr_stored = 1; g->dropped = 0; return 2;}
    if (!g->dropped || g->retries >= AG5F_MAX_RETRIES) goto refuse;
    ++g->retries;
    return 1;
refuse:
    if (!g->refused++) {g->first_refused_offset = offset; g->first_refused_value = value;}
    return 0;
}
static inline uint32_t ag6a_expected(uint32_t word) {
    for (unsigned m = 0; m < AG6A_MARKS; ++m) if (ag6a_mark[m][0] / 4u == word) return ag6a_mark[m][1];
    return AG6A_POISON;
}

struct ag6a_result {
    unsigned ran, stop, alloc_status, map_status, smmu_attempts, mapping_bad, poison_bad, precondition;
    unsigned submit_status, wptr_dropped, fence_state, fence5, observed, bad_words, first_bad, state_read, idle, flushes, flush_failed, spans;
    uint32_t got[AG6A_MARKS], first_bad_value, rptr, rbbm, int0, cp_global, fsr, far_lo, far_hi, gfsr_before, gfsr, cx_busy;
    uint32_t smmu_offset;
    uint64_t physical, smmu_value;
};
// Every word of the buffer against what it must hold after the three writes.
static inline void ag6a_check(const volatile uint32_t *buffer, struct ag6a_result *r) {
    r->bad_words = 0; r->first_bad = 0; r->first_bad_value = 0;
    for (uint32_t i = 0; i < AG6A_WORDS; ++i) {
        const uint32_t v = buffer[i];
        if (v == ag6a_expected(i)) continue;
        if (!r->bad_words++) {r->first_bad = i; r->first_bad_value = v;}
    }
    for (unsigned m = 0; m < AG6A_MARKS; ++m) r->got[m] = buffer[ag6a_mark[m][0] / 4u];
}
static inline int ag6a_faulted(const struct ag6a_result *r) {
    return r->cp_global || (r->int0 & AG5F_INT0_HANG) || (r->fsr & AG5F_FSR_FAULTS) || r->gfsr != r->gfsr_before;
}
static inline int ag6a_idle_now(uint32_t rptr, uint32_t rbbm, uint32_t int0, uint32_t cx_busy) {
    return rptr == AG6A_RING_USED && !(rbbm & ~1u) && !(int0 & AG5F_INT0_HANG) && !(cx_busy & AG5F_CX_BUSY_BIT);
}
// 1 PASS; -120 not run or incomplete; -121 guard refused; -122 buffer or mapping (nothing submitted); -123 fence or write pointer; -124 contents;
// -125 fault or not idle; -99 access failed, GMU fault or GX off.
static inline int ag6a_verdict(const struct ag6a_guard *g, const struct ag6a_result *r) {
    if (!r->ran) return -120;
    if (r->stop) return -99;
    if (g->refused) return -121;
    if (r->alloc_status || r->map_status || r->smmu_attempts || r->mapping_bad || r->poison_bad || r->precondition) return -122;
    if (r->submit_status || r->wptr_dropped) return -123;
    if (ag6a_faulted(r)) return -125;
    if (!r->fence5) return -123;
    if (r->bad_words) return -124;
    if (!r->idle) return -125;
    if (!g->wptr_stored || !r->state_read) return -120;
    return 1;
}
#endif
