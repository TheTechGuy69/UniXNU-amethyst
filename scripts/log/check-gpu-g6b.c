// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of G6b's guard, ring words, pixel check and verdict (AmethystGpuG6b.h). The words themselves are derived from the register database by
// derive-g6-ring.py; here their packet framing is checked with AdrenoPM4, and the guard refuses every alteration. Flow: check-gpu-chain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG6b.h"
#include "AdrenoPM4.h"
#define CHECK(x) do {if (!(x)) {fprintf(stderr, "check-gpu-g6b.c:%d: %s\n", __LINE__, #x); exit(1);}} while (0)
static uint32_t ring[AG5F_RING_BYTES / 4], buffer[AG6A_WORDS];
static void build(void) {
    memset(ring, 0, sizeof ring);
    for (uint32_t i = 0; i < AG6B_RING_USED; ++i) ring[i] = ag6b_ring_word(i);
}
static struct ag6a_guard fresh(void) {
    struct ag6a_guard g = {0};
    g.enabled = 1; g.mapped = 1; g.ring = ring;
    return g;
}
static struct ag6b_result good(void) {
    struct ag6b_result r = {0};
    r.ran = r.fence6 = r.state_read = r.idle = 1;
    r.fsr = 0x400;
    return r;
}
int main(void) {
    build();
    CHECK(AG6A_RING_USED + AG6B_WORDS + 7 == AG6B_RING_USED);
    for (uint32_t i = 0; i < AG6A_RING_USED; ++i) CHECK(ring[i] == ag6a_ring_word(i));           // the earlier stages' words are unchanged
    // framing: every header is a valid packet and the packets end exactly at the fence
    unsigned at = AG6A_RING_USED, blits = 0, writes = 0;
    while (at < AG6A_RING_USED + AG6B_WORDS) {
        const uint32_t h = ring[at];
        uint32_t built = 0;
        if (h >> 28 == 7) {
            const unsigned op = (h >> 16) & 0x7f, n = h & 0x3fff;
            if (n) CHECK(AdrenoPM4Type7(op, n, &built) == AdrenoPM4Success && built == h);
            blits += op == 0x2c;
            at += 1 + n;
        } else {
            const unsigned reg = (h >> 8) & 0x3ffff, n = h & 0x7f;
            CHECK(h >> 28 == 4 && AdrenoPM4Type4(reg, n, &built) == AdrenoPM4Success && built == h);
            writes += n;
            at += 1 + n;
        }
    }
    CHECK(at == AG6A_RING_USED + AG6B_WORDS && blits == 1 && writes == 17);
    {uint32_t h = 0; CHECK(AdrenoPM4Type4(0x82c, 1, &h) == AdrenoPM4Success && ring[at] == h && ring[at + 1] == 6 && ring[AG6B_RING_USED - 1] == 6);}
    unsigned refusals = 0;
    {struct ag6a_guard g = fresh(); CHECK(ag6b_wptr_allowed(&g, AG5F_WPTR, 117) == 2 && !ag6b_wptr_allowed(&g, AG5F_WPTR, 117));}
    {struct ag6a_guard g = fresh(); CHECK(ag6b_wptr_allowed(&g, AG5F_WPTR, 117) == 2); g.dropped = 1;
     for (unsigned i = 0; i < AG5F_MAX_RETRIES; ++i) CHECK(ag6b_wptr_allowed(&g, AG5F_WPTR, 117) == 1);
     CHECK(!ag6b_wptr_allowed(&g, AG5F_WPTR, 117));}
    for (unsigned c = 0; c < 6; ++c) {
        struct ag6a_guard g = fresh();
        uint32_t off = AG5F_WPTR, value = 117;
        if (c == 0) g.enabled = 0; if (c == 1) g.mapped = 0; if (c == 2) off += 4; if (c == 3) value = 69; if (c == 4) value = 118; if (c == 5) g.ring = 0;
        CHECK(!ag6b_wptr_allowed(&g, off, value) && g.refused == 1 && !g.wptr_stored);
        ++refusals;
    }
    for (uint32_t i = 0; i < AG6B_RING_USED + 4; ++i) {
        struct ag6a_guard g = fresh();
        ring[i] ^= 1;
        CHECK(!ag6b_wptr_allowed(&g, AG5F_WPTR, 117));
        ring[i] ^= 1;
        ++refusals;
    }
    // pixels
    unsigned inside = 0;
    for (uint32_t i = 0; i < AG6A_WORDS; ++i) {buffer[i] = ag6b_expected(i); inside += buffer[i] == AG6B_COLOR;}
    CHECK(inside == 128u * 128u);
    CHECK(buffer[64 * 256 + 64] == AG6B_COLOR && buffer[191 * 256 + 191] == AG6B_COLOR && buffer[63 * 256 + 64] == AG6A_POISON &&
          buffer[64 * 256 + 192] == AG6A_POISON && buffer[192 * 256 + 191] == AG6A_POISON && buffer[64 * 256 + 63] == AG6A_POISON);
    struct ag6b_result r = good();
    ag6b_check(buffer, &r); CHECK(!r.bad_words && r.inside_ok == 16384 && r.outside_ok == 49152 && r.center == AG6B_COLOR && r.corner == AG6A_POISON);
    buffer[64 * 256 + 64] = AG6A_POISON; ag6b_check(buffer, &r); CHECK(r.bad_words == 1 && r.first_bad == 64 * 256 + 64);
    buffer[64 * 256 + 64] = AG6B_COLOR; buffer[0] = AG6B_COLOR; ag6b_check(buffer, &r); CHECK(r.bad_words == 1 && !r.first_bad);
    // verdicts
    struct ag6a_guard g = fresh();
    CHECK(ag6b_wptr_allowed(&g, AG5F_WPTR, 117) == 2);
    r = good(); CHECK(ag6b_verdict(&g, &r) == 1);
#define V(field, value, want) do {struct ag6b_result x = good(); x.field = value; CHECK(ag6b_verdict(&g, &x) == want);} while (0)
    V(ran, 0, -130); V(stop, 1, -99); V(precondition, 1, -132); V(poison_bad, 1, -132); V(submit_status, 1, -133); V(wptr_dropped, 1, -133);
    V(cp_global, 1, -135); V(fsr, 2, -135); V(gfsr, 1, -135); V(int0, AG5F_INT0_HANG, -135); V(fence6, 0, -133); V(bad_words, 1, -134); V(idle, 0, -135);
    V(state_read, 0, -130);
    {struct ag6a_guard x = g; x.refused = 1; r = good(); CHECK(ag6b_verdict(&x, &r) == -131);}
    CHECK(ag6b_idle_now(117, 1, 0, 0) && !ag6b_idle_now(69, 1, 0, 0) && !ag6b_idle_now(117, 3, 0, 0));
    printf("PASS check-gpu-g6b: 48 ring words (framing, 1 blit, 17 register writes, fence 6), %u refusals, pixels, verdicts\n", refusals);
    return 0;
}
