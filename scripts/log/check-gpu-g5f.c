// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of G5f's guards and verdict (AmethystGpuG5f.h): the list's reads and aperture writes in order; the five SMC calls with exactly their
// arguments, each once, nothing after a failure; the region only after mem_setup and only the file's bytes; the secure-exit write pointer only with
// every call succeeded and memory as expected; GMEM_PROTECT; verdicts. The flow with a TrustZone model is tested by check-gpu-chain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG5f.h"
#define CHECK(x) do {if (!(x)) {fprintf(stderr, "check-gpu-g5f.c:%d: %s\n", __LINE__, #x); exit(1);}} while (0)

static uint32_t ring[AG5F_RING_BYTES / 4], pwrup[AG5F_PAGE / 4];
static uint8_t zap[AG5G_ZAP_BYTES];
static const uint64_t META = 0x974c01000ull;
static struct ag5g_guard fresh(void) {
    struct ag5g_guard g;
    memset(&g, 0, sizeof g);
    g.enabled = 1; g.ring = ring; g.pwrup = pwrup; g.meta_pa = META; g.zap = zap;
    return g;
}
static struct ag5g_guard listed(void) {
    struct ag5g_guard g = fresh();
    CHECK(ag5g_list_aperture_allowed(&g, 0));
    for (unsigned i = 0; i < AG5G_IFPC + AG5G_PREEMPT; ++i) CHECK(ag5g_list_read_allowed(&g, ag5g_list_register(i) * 4u));
    for (unsigned n = 0; n < AG5G_DYNAMIC; ++n) CHECK(ag5g_list_aperture_allowed(&g, ag5g_aperture_value(n + 1)) && ag5g_list_read_allowed(&g, ag5g_list_register(AG5G_IFPC + AG5G_PREEMPT + n) * 4u));
    CHECK(ag5g_list_aperture_allowed(&g, 0) && g.list_reads == AG5G_LIST_READS && g.apertures == AG5G_APERTURES);
    return g;
}
static void args(uint64_t r[8], unsigned n) {
    memset(r, 0, 64);
    for (unsigned i = 0; i < 5; ++i) r[i] = ag5g_call[n][i];
    if (n == AG5G_INIT_IMAGE) r[3] = META;
}
static void write_region(struct ag5g_guard *g) {for (unsigned i = 0; i < AG5G_LOAD_BYTES; ++i) CHECK(ag5g_region_allowed(g, i, zap[AG5G_LOAD_OFFSET + i]));}
// the guard with the first n calls succeeded
static struct ag5g_guard called(unsigned n) {
    struct ag5g_guard g = listed();
    for (unsigned k = 0; k < n; ++k) {
        uint64_t r[8]; args(r, k);
        if (k == AG5G_AUTH) write_region(&g);
        CHECK(ag5g_smc_allowed(&g, r) && ag5g_smc_answered(&g, 1, 0, k < AG5G_INIT_IMAGE ? 1 : 0));
    }
    return g;
}
static void build_memory(struct ag5g_guard *g) {
    memset(ring, 0, sizeof ring);
    memcpy(ring, ag5f_ring, sizeof ag5f_ring);
    memcpy(ring + AG5F_RING_USED, ag5g_ring_tail, sizeof ag5g_ring_tail);
    memset(pwrup, 0, sizeof pwrup);
    pwrup[3] = AG5G_IFPC | AG5G_PREEMPT << 8 | AG5G_DYNAMIC << 16;
    unsigned w = 4;
    for (unsigned i = 0; i < AG5G_IFPC + AG5G_PREEMPT; ++i) {pwrup[w++] = ag5g_list_register(i); pwrup[w++] = 0x11110000u + i;}
    for (unsigned n = 0; n < AG5G_DYNAMIC; ++n) {uint32_t p = 0, reg = 0; CHECK(ag5g_dynamic(n, &p, &reg)); pwrup[w++] = p << 12; pwrup[w++] = reg; pwrup[w++] = 0x22220000u + n;}
    CHECK(w == AG5G_LIST_WORDS);
    memcpy(g->list_copy, pwrup, sizeof g->list_copy);
}
int main(void) {
    for (unsigned i = 0; i < AG5G_ZAP_BYTES; ++i) zap[i] = (uint8_t)(i * 7 + 3);
    CHECK(AG5G_IFPC == 72 && AG5G_PREEMPT == 45 && AG5G_LIST_BYTES == 16 + (72 + 45) * 8 + 44 * 12);
    uint32_t p = 0, reg = 0;
    CHECK(ag5g_dynamic(43, &p, &reg) && !ag5g_dynamic(44, &p, &reg));
    unsigned refusals = 0;
    // A: out of turn, another register, another aperture value
    {struct ag5g_guard g = fresh(); CHECK(!ag5g_list_read_allowed(&g, ag5g_list_register(1) * 4u)); ++refusals;}
    {struct ag5g_guard g = fresh(); CHECK(!ag5g_list_aperture_allowed(&g, 0x1000)); ++refusals;}
    {struct ag5g_guard g = listed(), h = g; CHECK(!ag5g_list_aperture_allowed(&g, 0) && !ag5g_list_read_allowed(&h, ag5g_list_register(0) * 4u)); refusals += 2;}
    {struct ag5g_guard g = fresh(); CHECK(ag5g_list_aperture_allowed(&g, 0)); uint64_t r[8]; args(r, 0); CHECK(!ag5g_smc_allowed(&g, r)); ++refusals;}   // no call before the whole list
    // the list's shape
    {struct ag5g_guard g = fresh(); build_memory(&g); CHECK(!ag5g_list_check(pwrup));
     for (unsigned w = 0; w < AG5G_LIST_WORDS; ++w) {
         const unsigned value = w >= 4 && w < 4 + 117 * 2 ? (w - 4) % 2 == 1 : w >= 238 ? (w - 238) % 3 == 2 : 0;
         pwrup[w] ^= 4u; CHECK((ag5g_list_check(pwrup) == 0) == (value != 0)); pwrup[w] ^= 4u;
     }
     pwrup[AG5G_LIST_WORDS] = 1; CHECK(ag5g_list_check(pwrup));}
    // B: every argument of every call altered; the wrong call; a second time; after a failure; a continuation without an interrupted call
    for (unsigned n = 0; n < AG5G_CALLS; ++n) {
        for (unsigned i = 0; i < 8; ++i) {
            struct ag5g_guard g = called(n);
            if (n == AG5G_AUTH) write_region(&g);
            uint64_t r[8]; args(r, n); r[i] ^= 0x10;
            CHECK(!ag5g_smc_allowed(&g, r)); ++refusals;
        }
        for (unsigned other = 0; other < AG5G_CALLS; ++other) {
            if (other == n) continue;
            struct ag5g_guard g = called(n);
            if (n == AG5G_AUTH) write_region(&g);
            uint64_t r[8]; args(r, other);
            CHECK(!ag5g_smc_allowed(&g, r)); ++refusals;
        }
        struct ag5g_guard g = called(n);
        if (n == AG5G_AUTH) write_region(&g);
        uint64_t r[8]; args(r, n);
        CHECK(ag5g_smc_allowed(&g, r));
        struct ag5g_guard twice = g; CHECK(!ag5g_smc_allowed(&twice, r)); ++refusals;      // issued and unanswered: not again
        struct ag5g_guard failed = g;
        CHECK(!ag5g_smc_answered(&failed, 1, ~0ull, 0) && failed.failed && !ag5g_smc_allowed(&failed, r)); ++refusals;   // no retry
        struct ag5g_guard unfinished = g; CHECK(!ag5g_smc_answered(&unfinished, 0, 1, 0) && unfinished.failed);
        struct ag5g_guard wrong = g; CHECK(!ag5g_smc_answered(&wrong, 1, 0, n < AG5G_INIT_IMAGE ? 0 : 1));
        // continuations: x0 = 1, same arguments, at most 1000
        uint64_t c[8]; memcpy(c, r, 64); c[0] = AG5G_INTERRUPTED; c[6] = 0x1234;
        struct ag5g_guard more = g;
        for (unsigned k = 0; k < AG5G_MAX_AGAIN; ++k) CHECK(ag5g_smc_allowed(&more, c));
        CHECK(!ag5g_smc_allowed(&more, c)); ++refusals;
        struct ag5g_guard idle = called(n); if (n == AG5G_AUTH) write_region(&idle); CHECK(!ag5g_smc_allowed(&idle, c)); ++refusals;
    }
    {struct ag5g_guard g = called(AG5G_AUTH); uint64_t r[8]; args(r, AG5G_AUTH); CHECK(!ag5g_smc_allowed(&g, r)); ++refusals;}   // auth without the region written
    // the region: only after mem_setup, in order, the file's bytes
    for (unsigned n = 0; n <= AG5G_CALLS; ++n) {
        if (n == AG5G_AUTH) continue;
        struct ag5g_guard g = called(n);
        CHECK(!ag5g_region_allowed(&g, 0, zap[AG5G_LOAD_OFFSET])); ++refusals;
    }
    {struct ag5g_guard g = called(AG5G_AUTH), h = g, k = g;
     CHECK(!ag5g_region_allowed(&g, 0, (uint8_t)(zap[AG5G_LOAD_OFFSET] ^ 1)) && !ag5g_region_allowed(&h, 1, zap[AG5G_LOAD_OFFSET + 1]));
     write_region(&k); CHECK(!ag5g_region_allowed(&k, AG5G_LOAD_BYTES, zap[AG5G_LOAD_OFFSET + AG5G_LOAD_BYTES])); refusals += 3;}
    // C: the write pointer 50 only with all five calls and memory as expected
    for (unsigned n = 0; n < AG5G_CALLS; ++n) {struct ag5g_guard g = called(n); build_memory(&g); CHECK(!ag5g_wptr_allowed(&g, AG5F_WPTR, 50)); ++refusals;}
    {struct ag5g_guard g = called(AG5G_CALLS); build_memory(&g); CHECK(ag5g_wptr_allowed(&g, AG5F_WPTR, 50) == 2);
     CHECK(!ag5g_wptr_allowed(&g, AG5F_WPTR, 50));}
    {struct ag5g_guard g = called(AG5G_CALLS); build_memory(&g); CHECK(ag5g_wptr_allowed(&g, AG5F_WPTR, 50) == 2);
     for (unsigned k = 0; k < AG5F_MAX_RETRIES; ++k) {g.dropped = 1; CHECK(ag5g_wptr_allowed(&g, AG5F_WPTR, 50) == 1);}
     g.dropped = 1; CHECK(!ag5g_wptr_allowed(&g, AG5F_WPTR, 50));}
    for (unsigned i = 0; i < AG5G_RING_USED + 1; ++i) {
        struct ag5g_guard g = called(AG5G_CALLS); build_memory(&g); ring[i] ^= 1;
        CHECK(!ag5g_wptr_allowed(&g, AG5F_WPTR, 50)); ++refusals;
    }
    {struct ag5g_guard g = called(AG5G_CALLS); build_memory(&g); pwrup[5] ^= 1; CHECK(!ag5g_wptr_allowed(&g, AG5F_WPTR, 50)); ++refusals;}   // list changed since built
    {struct ag5g_guard g = called(AG5G_CALLS); build_memory(&g); CHECK(!ag5g_wptr_allowed(&g, AG5F_WPTR, 49) && !ag5g_wptr_allowed(&g, 0x3d000, 0)); refusals += 2;}
    // GMEM_PROTECT: only after fence 4, the three stores in order; nothing writes trust_cntl
    {struct ag5g_guard g = fresh(); CHECK(!ag5g_gmem_allowed(&g, AG5F_APERTURE, 0x1000)); ++refusals;}
    {struct ag5g_guard g = fresh(); g.fence4_seen = 1;
     CHECK(ag5g_gmem_allowed(&g, AG5F_APERTURE, 0x1000) == 2 && ag5g_gmem_allowed(&g, AG5G_GMEM_OFFSET, AG5G_GMEM_VALUE) == 2 && ag5g_gmem_allowed(&g, AG5F_APERTURE, 0) == 2);
     CHECK(!ag5g_gmem_allowed(&g, AG5F_APERTURE, 0));}
    {struct ag5g_guard g = fresh(); g.fence4_seen = 1; CHECK(!ag5g_gmem_allowed(&g, AG5G_TRUST, 0)); ++refusals;}
    // verdicts
    struct ag5g_guard g = fresh(); g.done = AG5G_CALLS; g.gmem = 3; g.exit_stored = 1;
    struct ag5g_result ok;
    memset(&ok, 0, sizeof ok);
    ok.ran = 1; ok.list_bytes = AG5G_LIST_BYTES; ok.fence4 = 1; ok.scratch = AG5G_SCRATCH_VALUE; ok.idle = 1; ok.state_read = 1; ok.int0 = 1u << 20; ok.fsr = 0x400;
    for (unsigned i = 0; i < AG5G_CALLS; ++i) {ok.call[i].issued = 1; ok.call[i].finished = 1; ok.call[i].ok = 1;}
    CHECK(ag5g_verdict(&g, &ok) == 1);
#define VERDICT(code, ...) do {struct ag5g_result r = ok; struct ag5g_guard h = g; __VA_ARGS__; CHECK(ag5g_verdict(&h, &r) == (code));} while (0)
    VERDICT(-100, r.ran = 0); VERDICT(-99, r.stop = 1); VERDICT(-101, h.refused = 1); VERDICT(-102, r.list_status = 1); VERDICT(-102, r.list_bad = 1);
    VERDICT(-102, r.list_bytes = 0); VERDICT(-103, r.precondition = 3); VERDICT(-104, r.call[0].ok = 0); VERDICT(-104, r.call[1].ok = 0);
    VERDICT(-105, r.call[2].ok = 0); VERDICT(-106, r.call[3].ok = 0); VERDICT(-107, r.call[4].ok = 0); VERDICT(-107, r.region_bad = 1);
    VERDICT(-108, r.call[2].finished = 0; r.call[2].ok = 0); VERDICT(-109, r.fence4 = 0); VERDICT(-109, r.scratch = 0); VERDICT(-109, r.wptr_dropped = 1);
    VERDICT(-110, r.cp_global = 1); VERDICT(-110, r.fsr = 0x402); VERDICT(-110, r.gfsr = 1); VERDICT(-110, r.int0 = AG5F_INT0_HANG);
    VERDICT(-110, r.idle = 0); VERDICT(-110, r.trust_after = 1); VERDICT(-100, h.gmem = 2); VERDICT(-100, r.call[4].issued = 0);
    printf("PASS check-gpu-g5f: list %u reads + %u apertures in order, 5 SMC calls exact and once, region, secure-exit and GMEM guards, %u refusals, verdicts\n",
           AG5G_LIST_READS, AG5G_APERTURES, refusals);
    return 0;
}
