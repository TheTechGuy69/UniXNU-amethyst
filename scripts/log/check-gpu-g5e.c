// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of G5e's guard and verdict (AmethystGpuG5e.h). The ring words are checked against packets built here with AdrenoPM4; the guard passes the
// 15 stores in order with exactly those words in memory and refuses every alteration. The flow with the real ring kit is tested by check-gpu-chain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG5e.h"
#include "AdrenoPM4.h"
#define CHECK(x) do {if (!(x)) {fprintf(stderr, "check-gpu-g5e.c:%d: %s\n", __LINE__, #x); exit(1);}} while (0)

static uint32_t ring[AG5F_RING_BYTES / 4], pwrup[AG5F_PAGE / 4];
static unsigned at;
static void word(uint32_t w) {ring[at++] = w;}
static void type7(unsigned op, unsigned n) {uint32_t h = 0; CHECK(AdrenoPM4Type7(op, n, &h) == AdrenoPM4Success); word(h);}
static void fence(uint32_t seq) {
    uint32_t h = 0;
    CHECK(AdrenoPM4Type4(0x82c, 1, &h) == AdrenoPM4Success);
    word(h); word(seq); type7(0x46, 4); word(0x31u | 1u << 27 | 1u << 31); word(0x00300004u); word(0); word(seq);
}
// the three submissions, built independently of ag5f_ring
static void build(unsigned submissions) {
    memset(ring, 0, sizeof ring); at = 0;
    if (submissions >= 1) {type7(0x17, 1); word(1u << 27); type7(0x48, 7); word(0x14b); word(3); word(0x20000000u); word(2); word(0x00301000u); word(0); word(1u << 31); fence(1);}
    if (submissions >= 2) {type7(0x10, 1); word(0); fence(2);}
    if (submissions >= 3) {type7(0x3d, 3); word(0x00302000u); word(0); word(0x05e9a810u); fence(3);}
}
static struct ag5f_guard fresh(void) {
    struct ag5f_guard g = {0};
    g.enabled = 1; g.ring = ring; g.pwrup = pwrup;
    return g;
}
// the guard brought to the point before store i (0-based), with the memory that store needs
static struct ag5f_guard until(unsigned i) {
    struct ag5f_guard g = fresh();
    for (unsigned k = 0; k < i; ++k) {
        const uint32_t off = ag5f_store[k][0], v = ag5f_store[k][1];
        const unsigned sub = off == AG5F_WPTR && v ? (v == 17 ? 1 : v == 26 ? 2 : 3) : 0;
        if (sub) {build(sub); g.fences_seen = sub - 1;}
        CHECK(ag5f_write_allowed(&g, off, v) == 2);
    }
    if (i < AG5F_STORES && ag5f_store[i][0] == AG5F_WPTR && ag5f_store[i][1]) {
        const unsigned sub = ag5f_store[i][1] == 17 ? 1 : ag5f_store[i][1] == 26 ? 2 : 3;
        build(sub); g.fences_seen = sub - 1;
    }
    return g;
}
int main(void) {
    build(3);
    CHECK(at == AG5F_RING_USED && !memcmp(ring, ag5f_ring, sizeof ag5f_ring));
    {struct ag5f_guard g = until(AG5F_STORES); CHECK(g.next == AG5F_STORES && !g.refused);
     CHECK(ag5f_write_allowed(&g, AG5F_APERTURE, AG5F_APERTURE_BR) == 2 && ag5f_write_allowed(&g, AG5F_APERTURE, 0) == 2 && g.aperture == 2);
     CHECK(!ag5f_write_allowed(&g, AG5F_APERTURE, 0) && !ag5f_write_allowed(&g, AG5F_WPTR, 37));}
    unsigned refusals = 0;
    for (unsigned i = 0; i < AG5F_STORES; ++i) {
        const uint32_t off = ag5f_store[i][0], v = ag5f_store[i][1];
        struct ag5f_guard a = until(i), b = a, c = a;
        CHECK(!ag5f_write_allowed(&a, off, v + 1) && !ag5f_write_allowed(&b, off + 4, v) && !ag5f_write_allowed(&a, off, v) && a.next == i);
        CHECK(ag5f_write_allowed(&c, off, v) == 2);
        refusals += 3;
    }
    {struct ag5f_guard g = {0}; CHECK(!ag5f_write_allowed(&g, ag5f_store[0][0], ag5f_store[0][1]));}
    // the write-pointer rule: any altered word below it, any nonzero word beyond, a nonzero power-up page, a missing or extra fence
    for (unsigned i = 12; i < 15; ++i) {
        const uint32_t v = ag5f_store[i][1];
        for (uint32_t w = 0; w < v; ++w) {struct ag5f_guard g = until(i); ring[w] ^= 1u; CHECK(!ag5f_write_allowed(&g, AG5F_WPTR, v)); ++refusals;}
        {struct ag5f_guard g = until(i); ring[v] = 1; CHECK(!ag5f_write_allowed(&g, AG5F_WPTR, v));}
        {struct ag5f_guard g = until(i); ring[AG5F_RING_BYTES / 4 - 1] = 1; CHECK(!ag5f_write_allowed(&g, AG5F_WPTR, v));}
        {struct ag5f_guard g = until(i); pwrup[1023] = 1; CHECK(!ag5f_write_allowed(&g, AG5F_WPTR, v)); pwrup[1023] = 0;}
        {struct ag5f_guard g = until(i); g.fences_seen += 1; CHECK(!ag5f_write_allowed(&g, AG5F_WPTR, v));}
        if (i > 12) {struct ag5f_guard g = until(i); g.fences_seen -= 1; CHECK(!ag5f_write_allowed(&g, AG5F_WPTR, v));}
        refusals += 4;
        // a repeat only while the fence says dropped, at most 200, and only with the ring unchanged
        struct ag5f_guard g = until(i);
        CHECK(ag5f_write_allowed(&g, AG5F_WPTR, v) == 2);
        struct ag5f_guard no = g;
        CHECK(!ag5f_write_allowed(&no, AG5F_WPTR, v));
        for (unsigned k = 0; k < AG5F_MAX_RETRIES; ++k) {g.dropped = 1; CHECK(ag5f_write_allowed(&g, AG5F_WPTR, v) == 1 && g.next == i + 1);}
        g.dropped = 1;
        CHECK(!ag5f_write_allowed(&g, AG5F_WPTR, v));
        refusals += 2;
    }
    {struct ag5f_guard g = until(8); g.dropped = 1; CHECK(!ag5f_write_allowed(&g, AG5F_WPTR, 0));}      // the attach's write pointer is never repeated
    // the aperture pair is available after a failure, in order, and nothing else after it
    {struct ag5f_guard g = until(12); CHECK(!ag5f_write_allowed(&g, AG5F_APERTURE, 0));}
    {struct ag5f_guard g = until(12); CHECK(!ag5f_write_allowed(&g, AG5F_APERTURE, 0x2000));}
    {struct ag5f_guard g = until(13); CHECK(ag5f_write_allowed(&g, AG5F_APERTURE, AG5F_APERTURE_BR) == 2); build(2); g.fences_seen = 1; CHECK(!ag5f_write_allowed(&g, AG5F_WPTR, 26));}
    // reads
    CHECK(ag5f_read_listed(AG5F_WIN_GPU, 0x2018) && ag5f_read_listed(AG5F_WIN_GPU, 0x22dc) && ag5f_read_listed(AG5F_WIN_GMU, AG5F_FENCE_STATUS) &&
          ag5f_read_listed(AG5F_WIN_SMMU, 0x20058) && !ag5f_read_listed(AG5F_WIN_GPU, 0x2000) && !ag5f_read_listed(AG5F_WIN_SMMU, 0x20000) &&
          !ag5f_read_listed(AG5F_WIN_GMU, 0x1f840) && !ag5f_read_listed(3, 0x2018));
    // verdicts
    struct ag5f_guard g = fresh(); g.next = AG5F_STORES; g.aperture = 2;
    struct ag5f_result ok = {0};
    ok.ran = 1; ok.fences_ok = 3; ok.scratch = AG5F_SCRATCH_VALUE; ok.idle = 1; ok.state_read = 1; ok.fault_read = 1; ok.int0 = 1u << 20; ok.fsr = 0x400;
    CHECK(ag5f_verdict(&g, &ok) == 1);
#define VERDICT(code, ...) do {struct ag5f_result r = ok; struct ag5f_guard h = g; __VA_ARGS__; CHECK(ag5f_verdict(&h, &r) == (code));} while (0)
    VERDICT(-90, r.ran = 0); VERDICT(-98, r.precondition = 1); VERDICT(-91, h.refused = 1); VERDICT(-99, r.stop = 2); VERDICT(-95, r.wptr_dropped = 1);
    VERDICT(-96, r.cp_global = 1); VERDICT(-96, r.br_hw = 1); VERDICT(-96, r.br_int = 1); VERDICT(-96, r.int0 = AG5F_INT0_HANG); VERDICT(-96, r.fsr = 0x402);
    VERDICT(-96, r.gfsr = 1); VERDICT(-92, r.fences_ok = 0); VERDICT(-93, r.fences_ok = 1); VERDICT(-94, r.fences_ok = 2); VERDICT(-94, r.scratch = 0);
    VERDICT(-97, r.idle = 0); VERDICT(-90, h.next = 14); VERDICT(-90, h.aperture = 1); VERDICT(-90, r.fault_read = 0);
    CHECK(ag5f_idle_now(37, 1, 1u << 20, 0x30000000u) && !ag5f_idle_now(26, 1, 0, 0) && !ag5f_idle_now(37, 3, 0, 0) && !ag5f_idle_now(37, 0, AG5F_INT0_HANG, 0) &&
          !ag5f_idle_now(37, 1, 0, AG5F_CX_BUSY_BIT));
    printf("PASS check-gpu-g5e: ring = %u words as built by AdrenoPM4; 15 stores in order; %u refusals; write-pointer repeats <= 200; aperture; reads; verdicts\n",
           AG5F_RING_USED, refusals);
    return 0;
}
