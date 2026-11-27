// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G6b (PLAN-gpu-G6.md section 5): mode 21, sheng-gpu-power=21. The first draw: after a clean G6a, with GX held, G6a's render target is
// poisoned again and the 2D engine solid-fills the inner square (64,64)-(191,191); every one of the 65536 words is read back.
// All register writes are made by the CP from the ring (PKT4); the one device store of this stage is the ring's write pointer (117), behind
// ag6b_wptr_allowed, which needs the whole ring in RAM to be the expected words. derive-g6-ring.py regenerates ag6b_words from the pinned Mesa
// register database. Minimal 2D register set (owner decision): Mesa's static register block is not sent. (Prefix ag6b.)
#ifndef AMETHYST_GPU_G6B_H
#define AMETHYST_GPU_G6B_H
#include <stdint.h>
#include "AmethystGpuG6a.h"

#define AG6B_PIXELS 256u                     // the target is 256 x 256
#define AG6B_FIRST 64u                       // the filled square, inclusive
#define AG6B_LAST 191u
#define AG6B_COLOR 0xffc08040u               // bytes 40 80 c0 ff
#define AG6B_RING_USED 117u
#define AG6B_WORDS 41u
static const uint32_t ag6b_words[AG6B_WORDS] = {
    0x70970001u, 0x00000001u,                                             // CP_THREAD_CONTROL BR
    0x70460001u, 0x00000019u, 0x70460001u, 0x00000033u,                   // CCU_INVALIDATE_COLOR, CACHE_INVALIDATE7
    0x70268000u,                                                          // CP_WAIT_FOR_IDLE
    0x4088e501u, 0x00200060u,                                             // RB_CCU_CACHE_CNTL
    0x488c3401u, 0x00000000u,                                             // RB_A2D_DEST_BUFFER_ARRAY_PITCH
    0x70e50001u, 0x0000000cu,                                             // CP_SET_MARKER BLIT2DSCALE
    0x488c0101u, 0x00000000u,                                             // RB_A2D_PIXEL_CNTL
    0x408c0001u, 0x00f03080u, 0x40850001u, 0x00f03080u,                   // RB / GRAS_A2D_BLT_CNTL: solid, RGBA8, mask f
    0x48b2d201u, 0x20000000u, 0x40a9bf01u, 0x0000f180u,                   // TPL1_A2D_BLT_CNTL, SP_A2D_OUTPUT_INFO
    0x488c2c04u, 0x00000040u, 0x00000080u, 0x000000c0u, 0x000000ffu,      // clear colour
    0x408c1704u, 0x00000030u, 0x00400000u, 0x00000000u, 0x00000010u,      // destination: info, base lo, base hi, pitch / 64
    0x40850502u, 0x00400040u, 0x00bf00bfu,                                // GRAS_A2D_DEST_TL, BR
    0x702c0001u, 0x00000003u,                                             // CP_BLIT BLIT_OP_SCALE
    0x70460001u, 0x00000021u, 0x70268000u,                                // CCU_CLEAN_COLOR, CP_WAIT_FOR_IDLE
};
static const uint32_t ag6b_fence[7] = {AG5F_FENCE(6u)};

typedef struct ag6a_guard ag6b_guard_t;      // the same fields; its own object
static inline uint32_t ag6b_ring_word(uint32_t i) {
    if (i < AG6A_RING_USED) return ag6a_ring_word(i);
    if (i < AG6A_RING_USED + AG6B_WORDS) return ag6b_words[i - AG6A_RING_USED];
    if (i < AG6B_RING_USED) return ag6b_fence[i - AG6A_RING_USED - AG6B_WORDS];
    return 0u;
}
static inline int ag6b_ring_ok(const struct ag6a_guard *g) {
    if (!g->ring) return 0;
    for (uint32_t i = 0; i < AG5F_RING_BYTES / 4u; ++i) if (g->ring[i] != ag6b_ring_word(i)) return 0;
    return 1;
}
static inline int ag6b_wptr_allowed(struct ag6a_guard *g, uint32_t offset, uint32_t value) {
    if (!g->enabled || g->refused || !g->mapped || offset != AG5F_WPTR || value != AG6B_RING_USED || !ag6b_ring_ok(g)) goto refuse;
    if (!g->wptr_stored) {g->wptr_stored = 1; g->dropped = 0; return 2;}
    if (!g->dropped || g->retries >= AG5F_MAX_RETRIES) goto refuse;
    ++g->retries;
    return 1;
refuse:
    if (!g->refused++) {g->first_refused_offset = offset; g->first_refused_value = value;}
    return 0;
}
static inline uint32_t ag6b_expected(uint32_t word) {
    const uint32_t x = word % AG6B_PIXELS, y = word / AG6B_PIXELS;
    return x >= AG6B_FIRST && x <= AG6B_LAST && y >= AG6B_FIRST && y <= AG6B_LAST ? AG6B_COLOR : AG6A_POISON;
}
struct ag6b_result {
    unsigned ran, stop, precondition, poison_bad, submit_status, wptr_dropped, fence_state, fence6, observed, state_read, idle, flushes, flush_failed;
    unsigned bad_words, inside_ok, outside_ok, first_bad;
    uint32_t first_bad_value, center, corner, rptr, rbbm, int0, cp_global, fsr, far_lo, far_hi, gfsr_before, gfsr, cx_busy;
};
static inline void ag6b_check(const volatile uint32_t *buffer, struct ag6b_result *r) {
    r->bad_words = r->inside_ok = r->outside_ok = r->first_bad = 0; r->first_bad_value = 0;
    for (uint32_t i = 0; i < AG6A_WORDS; ++i) {
        const uint32_t v = buffer[i], want = ag6b_expected(i);
        if (v == want) {if (want == AG6B_COLOR) ++r->inside_ok; else ++r->outside_ok; continue;}
        if (!r->bad_words++) {r->first_bad = i; r->first_bad_value = v;}
    }
    r->center = buffer[128u * AG6B_PIXELS + 128u];
    r->corner = buffer[0];
}
static inline int ag6b_faulted(const struct ag6b_result *r) {
    return r->cp_global || (r->int0 & AG5F_INT0_HANG) || (r->fsr & AG5F_FSR_FAULTS) || r->gfsr != r->gfsr_before;
}
static inline int ag6b_idle_now(uint32_t rptr, uint32_t rbbm, uint32_t int0, uint32_t cx_busy) {
    return rptr == AG6B_RING_USED && !(rbbm & ~1u) && !(int0 & AG5F_INT0_HANG) && !(cx_busy & AG5F_CX_BUSY_BIT);
}
// 1 PASS; -130 not run or incomplete; -131 guard refused; -132 buffer (nothing submitted); -133 fence or write pointer; -134 pixels; -135 fault or not
// idle; -99 access failed, GMU fault or GX off.
static inline int ag6b_verdict(const struct ag6a_guard *g, const struct ag6b_result *r) {
    if (!r->ran) return -130;
    if (r->stop) return -99;
    if (g->refused) return -131;
    if (r->precondition || r->poison_bad) return -132;
    if (r->submit_status || r->wptr_dropped) return -133;
    if (ag6b_faulted(r)) return -135;
    if (!r->fence6) return -133;
    if (r->bad_words) return -134;
    if (!r->idle) return -135;
    if (!g->wptr_stored || !r->state_read) return -130;
    return 1;
}
#endif
