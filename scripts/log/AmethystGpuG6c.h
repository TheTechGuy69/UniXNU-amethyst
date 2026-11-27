// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G6c (PLAN-gpu-G6.md sections 6, 14): mode 22, sheng-gpu-power=22. The first visible GPU frame: after a clean G6b, with GX held, the pages of
// console rows 856..1879 are adopted (that zeroes them: the band goes black), mapped at iova 0x800000, and the 2D engine fills a white panel with red,
// green and blue squares straight into them; every pixel of the band is read back; then the power-down and a 10 s hold with nothing of ours drawn or
// logged, and the pixels are looked at once more (informative: another writer would show there).
// The console rows are 4880 bytes, not a multiple of 64, so each rectangle is four blits of every fourth row (pitch 19520). The geometry below holds
// only for the 1220 x 2712 console with a page-aligned base; anything else is refused before the mapping.
// Device store: the ring's write pointer (330) only. The words are compiled in; derive-g6-ring.py rebuilds them. (Prefix ag6c.)
#ifndef AMETHYST_GPU_G6C_H
#define AMETHYST_GPU_G6C_H
#include <stdint.h>
#include "AmethystGpuG6b.h"

#define AG6C_WIDTH 1220u
#define AG6C_HEIGHT 2712u
#define AG6C_ROW_BYTES 4880u
#define AG6C_FIRST_ROW 856u
#define AG6C_LAST_ROW 1879u
#define AG6C_MAP_OFFSET 0x3fb000u           // from the framebuffer's base
#define AG6C_MAP_BYTES 0x4c5000u
#define AG6C_IOVA 0x800000u
#define AG6C_RING_USED 330u
#define AG6C_HOLD_STEPS 100u                // x 100 ms
struct ag6c_rect {uint32_t color, x, y, width, height;};
#define AG6C_RECTS 4u
static const struct ag6c_rect ag6c_rects[AG6C_RECTS] = {    // painted in order; B,G,R,x console words
    {0xffffffffu, 98u, 856u, 1024u, 1024u},
    {0xffff0000u, 162u, 1240u, 256u, 256u},
    {0xff00ff00u, 482u, 1240u, 256u, 256u},
    {0xff0000ffu, 802u, 1240u, 256u, 256u},
};
static const uint32_t ag6c_words[] = {
    0x70970001u, 0x00000001u, 0x70460001u, 0x00000019u, 0x70460001u, 0x00000033u, 0x70268000u, 0x4088e501u,
    0x00200060u, 0x488c3401u, 0x00000000u, 0x70e50001u, 0x0000000cu, 0x488c0101u, 0x00000000u, 0x408c0001u,
    0x00f03080u, 0x40850001u, 0x00f03080u, 0x48b2d201u, 0x20000000u, 0x40a9bf01u, 0x0000f180u, 0x488c2c04u,
    0x000000ffu, 0x000000ffu, 0x000000ffu, 0x000000ffu, 0x408c1704u, 0x00000030u, 0x00800d80u, 0x00000000u,
    0x00000131u, 0x40850502u, 0x00000062u, 0x00ff0461u, 0x702c0001u, 0x00000003u, 0x408c1704u, 0x00000030u,
    0x00802080u, 0x00000000u, 0x00000131u, 0x40850502u, 0x00000066u, 0x00ff0465u, 0x702c0001u, 0x00000003u,
    0x408c1704u, 0x00000030u, 0x00803380u, 0x00000000u, 0x00000131u, 0x40850502u, 0x0000006au, 0x00ff0469u,
    0x702c0001u, 0x00000003u, 0x408c1704u, 0x00000030u, 0x00804680u, 0x00000000u, 0x00000131u, 0x40850502u,
    0x0000006eu, 0x00ff046du, 0x702c0001u, 0x00000003u, 0x488c2c04u, 0x00000000u, 0x00000000u, 0x000000ffu,
    0x000000ffu, 0x408c1704u, 0x00000030u, 0x009ca580u, 0x00000000u, 0x00000131u, 0x40850502u, 0x000000a2u,
    0x003f01a1u, 0x702c0001u, 0x00000003u, 0x408c1704u, 0x00000030u, 0x009cb880u, 0x00000000u, 0x00000131u,
    0x40850502u, 0x000000a6u, 0x003f01a5u, 0x702c0001u, 0x00000003u, 0x408c1704u, 0x00000030u, 0x009ccb80u,
    0x00000000u, 0x00000131u, 0x40850502u, 0x000000aau, 0x003f01a9u, 0x702c0001u, 0x00000003u, 0x408c1704u,
    0x00000030u, 0x009cde80u, 0x00000000u, 0x00000131u, 0x40850502u, 0x000000aeu, 0x003f01adu, 0x702c0001u,
    0x00000003u, 0x488c2c04u, 0x00000000u, 0x000000ffu, 0x00000000u, 0x000000ffu, 0x408c1704u, 0x00000030u,
    0x009ca580u, 0x00000000u, 0x00000131u, 0x40850502u, 0x000001e2u, 0x003f02e1u, 0x702c0001u, 0x00000003u,
    0x408c1704u, 0x00000030u, 0x009cb880u, 0x00000000u, 0x00000131u, 0x40850502u, 0x000001e6u, 0x003f02e5u,
    0x702c0001u, 0x00000003u, 0x408c1704u, 0x00000030u, 0x009ccb80u, 0x00000000u, 0x00000131u, 0x40850502u,
    0x000001eau, 0x003f02e9u, 0x702c0001u, 0x00000003u, 0x408c1704u, 0x00000030u, 0x009cde80u, 0x00000000u,
    0x00000131u, 0x40850502u, 0x000001eeu, 0x003f02edu, 0x702c0001u, 0x00000003u, 0x488c2c04u, 0x000000ffu,
    0x00000000u, 0x00000000u, 0x000000ffu, 0x408c1704u, 0x00000030u, 0x009ca580u, 0x00000000u, 0x00000131u,
    0x40850502u, 0x00000322u, 0x003f0421u, 0x702c0001u, 0x00000003u, 0x408c1704u, 0x00000030u, 0x009cb880u,
    0x00000000u, 0x00000131u, 0x40850502u, 0x00000326u, 0x003f0425u, 0x702c0001u, 0x00000003u, 0x408c1704u,
    0x00000030u, 0x009ccb80u, 0x00000000u, 0x00000131u, 0x40850502u, 0x0000032au, 0x003f0429u, 0x702c0001u,
    0x00000003u, 0x408c1704u, 0x00000030u, 0x009cde80u, 0x00000000u, 0x00000131u, 0x40850502u, 0x0000032eu,
    0x003f042du, 0x702c0001u, 0x00000003u, 0x70460001u, 0x00000021u, 0x70268000u,
};
static const uint32_t ag6c_fence[7] = {AG5F_FENCE(7u)};
#define AG6C_WORDS (sizeof ag6c_words / sizeof ag6c_words[0])

static inline uint32_t ag6c_ring_word(uint32_t i) {
    if (i < AG6B_RING_USED) return ag6b_ring_word(i);
    if (i < AG6B_RING_USED + AG6C_WORDS) return ag6c_words[i - AG6B_RING_USED];
    if (i < AG6C_RING_USED) return ag6c_fence[i - AG6B_RING_USED - AG6C_WORDS];
    return 0u;
}
static inline int ag6c_ring_ok(const struct ag6a_guard *g) {
    if (!g->ring) return 0;
    for (uint32_t i = 0; i < AG5F_RING_BYTES / 4u; ++i) if (g->ring[i] != ag6c_ring_word(i)) return 0;
    return 1;
}
static inline int ag6c_wptr_allowed(struct ag6a_guard *g, uint32_t offset, uint32_t value) {
    if (!g->enabled || g->refused || !g->mapped || offset != AG5F_WPTR || value != AG6C_RING_USED || !ag6c_ring_ok(g)) goto refuse;
    if (!g->wptr_stored) {g->wptr_stored = 1; g->dropped = 0; return 2;}
    if (!g->dropped || g->retries >= AG5F_MAX_RETRIES) goto refuse;
    ++g->retries;
    return 1;
refuse:
    if (!g->refused++) {g->first_refused_offset = offset; g->first_refused_value = value;}
    return 0;
}
// 1 if the console is the one the compiled words were made for.
static inline int ag6c_console_ok(uint64_t base, uint32_t width, uint32_t height, uint32_t row_bytes, uint32_t depth) {
    return base && !(base & 0xfffu) && width == AG6C_WIDTH && height == AG6C_HEIGHT && row_bytes == AG6C_ROW_BYTES && depth == 32;
}
// What pixel (x, y) of the screen must hold, for rows AG6C_FIRST_ROW..AG6C_LAST_ROW.
static inline uint32_t ag6c_expected(uint32_t x, uint32_t y) {
    for (unsigned n = AG6C_RECTS; n-- > 0;) {
        const struct ag6c_rect *q = &ag6c_rects[n];
        if (x >= q->x && x < q->x + q->width && y >= q->y && y < q->y + q->height) return q->color;
    }
    return 0u;
}
struct ag6c_result {
    unsigned ran, stop, console_bad, adopt_status, map_status, smmu_attempts, mapping_bad, precondition, drawn;
    unsigned submit_status, wptr_dropped, fence_state, fence7, observed, state_read, idle, flushes, flush_failed;
    unsigned bad_pixels, first_bad_x, first_bad_y, changed_after_hold, held_steps;
    uint32_t first_bad_value, sample[4], rptr, rbbm, int0, cp_global, fsr, far_lo, far_hi, gfsr_before, gfsr, cx_busy, smmu_offset;
    uint64_t fb_base, smmu_value;
};
// `band` is the mapping of the adopted pages (framebuffer + AG6C_MAP_OFFSET). Returns the number of pixels that differ; the first is recorded.
static inline unsigned ag6c_check(const volatile uint32_t *band, struct ag6c_result *r, int record) {
    unsigned bad = 0;
    for (uint32_t y = AG6C_FIRST_ROW; y <= AG6C_LAST_ROW; ++y) {
        const volatile uint32_t *row = band + (y * AG6C_ROW_BYTES - AG6C_MAP_OFFSET) / 4u;
        for (uint32_t x = 0; x < AG6C_WIDTH; ++x) {
            const uint32_t v = row[x];
            if (v == ag6c_expected(x, y)) continue;
            if (!bad++ && record) {r->first_bad_x = x; r->first_bad_y = y; r->first_bad_value = v;}
        }
    }
    return bad;
}
static inline void ag6c_samples(const volatile uint32_t *band, struct ag6c_result *r) {
    static const uint32_t at[4][2] = {{610, 1000}, {290, 1368}, {610, 1368}, {930, 1368}};     // white, red, green, blue
    for (unsigned i = 0; i < 4; ++i) r->sample[i] = band[(at[i][1] * AG6C_ROW_BYTES - AG6C_MAP_OFFSET) / 4u + at[i][0]];
}
static inline int ag6c_faulted(const struct ag6c_result *r) {
    return r->cp_global || (r->int0 & AG5F_INT0_HANG) || (r->fsr & AG5F_FSR_FAULTS) || r->gfsr != r->gfsr_before;
}
static inline int ag6c_idle_now(uint32_t rptr, uint32_t rbbm, uint32_t int0, uint32_t cx_busy) {
    return rptr == AG6C_RING_USED && !(rbbm & ~1u) && !(int0 & AG5F_INT0_HANG) && !(cx_busy & AG5F_CX_BUSY_BIT);
}
// 1 PASS; -140 not run or incomplete; -141 guard refused; -142 console, adopt or mapping (nothing submitted); -143 fence or write pointer; -144 pixels;
// -145 fault or not idle; -99 access failed, GMU fault or GX off. What changed during the hold is not judged: the owner's eyes are the check there.
static inline int ag6c_verdict(const struct ag6a_guard *g, const struct ag6c_result *r) {
    if (!r->ran) return -140;
    if (r->stop) return -99;
    if (g->refused) return -141;
    if (r->console_bad || r->adopt_status || r->map_status || r->smmu_attempts || r->mapping_bad || r->precondition) return -142;
    if (r->submit_status || r->wptr_dropped) return -143;
    if (ag6c_faulted(r)) return -145;
    if (!r->fence7) return -143;
    if (r->bad_pixels) return -144;
    if (!r->idle) return -145;
    if (!g->wptr_stored || !r->state_read || !r->drawn) return -140;
    return 1;
}
#endif
