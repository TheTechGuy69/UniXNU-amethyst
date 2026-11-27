// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of G6a's guard, ring words, content check and verdict (AmethystGpuG6a.h). The packets are rebuilt here with AdrenoPM4. The flow with the
// real SMMU and ring kits is tested by check-gpu-chain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG6a.h"
#include "AdrenoPM4.h"
#define CHECK(x) do {if (!(x)) {fprintf(stderr, "check-gpu-g6a.c:%d: %s\n", __LINE__, #x); exit(1);}} while (0)

static uint32_t ring[AG5F_RING_BYTES / 4], buffer[AG6A_WORDS];
static unsigned at;
static void word(uint32_t w) {ring[at++] = w;}
static void type7(unsigned op, unsigned n) {uint32_t h = 0; CHECK(AdrenoPM4Type7(op, n, &h) == AdrenoPM4Success); word(h);}
static void fence(uint32_t seq) {
    uint32_t h = 0;
    CHECK(AdrenoPM4Type4(0x82c, 1, &h) == AdrenoPM4Success);
    word(h); word(seq); type7(0x46, 4); word(0x31u | 1u << 27 | 1u << 31); word(0x00300004u); word(0); word(seq);
}
static void build(void) {
    memset(ring, 0, sizeof ring);
    memcpy(ring, ag5f_ring, sizeof ag5f_ring);
    memcpy(ring + AG5F_RING_USED, ag5g_ring_tail, sizeof ag5g_ring_tail);
    at = AG5G_RING_USED;
    const uint32_t row = 256 * 4;
    const uint32_t where[3] = {0, 128 * row + 128 * 4, 255 * row + 255 * 4};
    for (unsigned i = 0; i < 3; ++i) {type7(0x3d, 3); word(0x00400000u + where[i]); word(0); word(0x06a00001u + i); CHECK(where[i] == ag6a_mark[i][0]);}
    fence(5);
}
static struct ag6a_guard fresh(void) {
    struct ag6a_guard g = {0};
    g.enabled = 1; g.mapped = 1; g.ring = ring;
    return g;
}
static struct ag6a_result good(void) {
    struct ag6a_result r = {0};
    r.ran = r.fence5 = r.state_read = r.idle = 1;
    r.rptr = AG6A_RING_USED; r.rbbm = 1; r.fsr = 0x400;
    return r;
}
int main(void) {
    build();
    CHECK(at == AG6A_RING_USED && AG6A_BYTES == 256 * 256 * 4);
    for (uint32_t i = 0; i < AG5F_RING_BYTES / 4; ++i) CHECK(ring[i] == ag6a_ring_word(i));
    unsigned refusals = 0;
    {struct ag6a_guard g = fresh(); CHECK(ag6a_wptr_allowed(&g, AG5F_WPTR, 69) == 2 && g.wptr_stored && !g.refused);
     CHECK(!ag6a_wptr_allowed(&g, AG5F_WPTR, 69));}                                                        // a repeat without a dropped write
    {struct ag6a_guard g = fresh(); CHECK(ag6a_wptr_allowed(&g, AG5F_WPTR, 69) == 2); g.dropped = 1;
     for (unsigned i = 0; i < AG5F_MAX_RETRIES; ++i) CHECK(ag6a_wptr_allowed(&g, AG5F_WPTR, 69) == 1);
     CHECK(!ag6a_wptr_allowed(&g, AG5F_WPTR, 69));}
    for (unsigned c = 0; c < 6; ++c) {
        struct ag6a_guard g = fresh();
        uint32_t off = AG5F_WPTR, value = 69;
        if (c == 0) g.enabled = 0; if (c == 1) g.mapped = 0; if (c == 2) off += 4; if (c == 3) value = 50; if (c == 4) value = 70; if (c == 5) g.ring = 0;
        CHECK(!ag6a_wptr_allowed(&g, off, value) && g.refused == 1 && !g.wptr_stored);
        ++refusals;
    }
    for (uint32_t i = 0; i < AG6A_RING_USED + 4; ++i) {   // every ring word altered
        struct ag6a_guard g = fresh();
        ring[i] ^= 1;
        CHECK(!ag6a_wptr_allowed(&g, AG5F_WPTR, 69));
        ring[i] ^= 1;
        ++refusals;
    }
    // contents
    for (uint32_t i = 0; i < AG6A_WORDS; ++i) buffer[i] = AG6A_POISON;
    struct ag6a_result r = good();
    ag6a_check(buffer, &r); CHECK(r.bad_words == 3 && r.first_bad == 0);                                   // nothing written
    for (unsigned m = 0; m < 3; ++m) buffer[ag6a_mark[m][0] / 4] = ag6a_mark[m][1];
    ag6a_check(buffer, &r); CHECK(!r.bad_words && r.got[0] == 0x06a00001u && r.got[2] == 0x06a00003u);
    buffer[100] = 0; ag6a_check(buffer, &r); CHECK(r.bad_words == 1 && r.first_bad == 100 && !r.first_bad_value);   // a stray write
    buffer[100] = AG6A_POISON; buffer[AG6A_WORDS - 1] = AG6A_POISON; ag6a_check(buffer, &r); CHECK(r.bad_words == 1 && r.first_bad == AG6A_WORDS - 1);
    // verdicts
    struct ag6a_guard g = fresh();
    CHECK(ag6a_wptr_allowed(&g, AG5F_WPTR, 69) == 2);
    r = good(); CHECK(ag6a_verdict(&g, &r) == 1);
#define V(field, value, want) do {struct ag6a_result x = good(); x.field = value; CHECK(ag6a_verdict(&g, &x) == want);} while (0)
    V(ran, 0, -120); V(stop, 1, -99); V(alloc_status, 1, -122); V(map_status, 1, -122); V(smmu_attempts, 1, -122); V(mapping_bad, 1, -122);
    V(poison_bad, 1, -122); V(precondition, 1, -122); V(submit_status, 1, -123); V(wptr_dropped, 1, -123); V(cp_global, 1, -125); V(fsr, 2, -125);
    V(gfsr, 1, -125); V(int0, AG5F_INT0_HANG, -125); V(fence5, 0, -123); V(bad_words, 1, -124); V(idle, 0, -125); V(state_read, 0, -120);
    {struct ag6a_guard x = g; x.refused = 1; r = good(); CHECK(ag6a_verdict(&x, &r) == -121);}
    {struct ag6a_guard x = g; x.wptr_stored = 0; r = good(); CHECK(ag6a_verdict(&x, &r) == -120);}
    CHECK(ag6a_idle_now(69, 1, 0, 0) && !ag6a_idle_now(50, 1, 0, 0) && !ag6a_idle_now(69, 3, 0, 0) && !ag6a_idle_now(69, 1, 0, AG5F_CX_BUSY_BIT));
    printf("PASS check-gpu-g6a: 19 ring words, %u refusals, contents, verdicts\n", refusals);
    return 0;
}
