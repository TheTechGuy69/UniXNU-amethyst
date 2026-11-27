// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for AmethystGpuCx.h (G2). Build: cc -I. -I<NativeAdreno> check-gpu-cx.c  (GpuPowerBoard.h is the cross-check).
#include <stdio.h>
#include <string.h>
#include "AmethystGpuCx.h"
#include "GpuPowerBoard.h"
static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

// A simulated phone at G1-2's state. Window numbers are shared with GpuPowerBoard.h (GCC_GPU 0, GCC_VOTE 1, GPUCC 2, SMMU 3).
struct sim {
    uint32_t gcc[0x400], vote[0x400], cc[0x9800 / 4], smmu[0x400];
    struct {unsigned window; uint32_t offset, value;} stores[32];
    unsigned nstores, calls, fail_read_at, fail_write_at, writes_seen, smmu_reads;
    unsigned hw_reads, pwr_on_after_reads, vote_reads, vote_on_after_reads;   // polls after the enable store; *_after_reads 0 = never
    unsigned drop_store_at;                                                    // 1-based store whose value the 'hardware' ignores
    int cx_enabled, vote_enabled, last_store_seen;
};
static void sim_reset(struct sim *s) {
    memset(s, 0, sizeof *s);
    s->gcc[0x004 / 4] = 0x00000001u; s->gcc[0x010 / 4] = 0x80000003u; s->gcc[0x018 / 4] = 0x82000001u; s->gcc[0x15c / 4] = 0x82300003u;
    s->vote[0] = 0x0060257fu;
    s->cc[0x9080 / 4] = 0x0022f801u; s->cc[0x9094 / 4] = 0x2800010au; s->cc[0x905c / 4] = 0; s->cc[0x90bc / 4] = 0;
    s->cc[0x7000 / 4] = 0x80000000u; s->cc[0x90d4 / 4] = 0x80002001u;
    s->smmu[0] = 0x00290406u; s->smmu[0x20 / 4] = 0x4c017e18u; s->smmu[0x24 / 4] = 0x40000016u; s->smmu[0x28 / 4] = 0x00005511u;
    for (unsigned i = 0; i < 24; ++i) {s->smmu[(0x800 + 4 * i) / 4] = 0; s->smmu[(0xc00 + 4 * i) / 4] = 0x00020000u;}
    s->pwr_on_after_reads = 1; s->vote_on_after_reads = 1;
}
static uint32_t *reg(struct sim *s, unsigned w, uint32_t off) {
    switch (w) {case 0: return &s->gcc[off / 4]; case 1: return &s->vote[off / 4]; case 2: return &s->cc[off / 4]; case 3: return &s->smmu[off / 4];}
    return 0;
}
static int rd(void *c, unsigned w, uint32_t off, uint32_t *out) {
    struct sim *s = c;
    if (++s->calls == s->fail_read_at) return -1;
    if (w == 3) ++s->smmu_reads;
    if (w == 2 && off == 0x9094 && s->cx_enabled) {   // CX status: PWR_ON after N polls once the enable store has happened
        ++s->hw_reads;
        if (s->pwr_on_after_reads && s->hw_reads >= s->pwr_on_after_reads) s->cc[0x9094 / 4] = 0x80000202u;
    }
    if (w == 2 && off == 0x7000 && s->vote_enabled) {
        ++s->vote_reads;
        if (s->vote_on_after_reads && s->vote_reads >= s->vote_on_after_reads) s->cc[0x7000 / 4] = 0x00000001u;
    }
    *out = *reg(s, w, off);
    return 0;
}
static int wr(void *c, unsigned w, uint32_t off, uint32_t v) {
    struct sim *s = c;
    if (s->writes_seen++ + 1 == s->fail_write_at) return -1;
    if (s->nstores < 32) {s->stores[s->nstores].window = w; s->stores[s->nstores].offset = off; s->stores[s->nstores].value = v; ++s->nstores;}
    if (s->drop_store_at && s->nstores == s->drop_store_at) return 0;   // recorded, but the register keeps its old value
    *reg(s, w, off) = v;
    if (w == 2 && off == 0x9080 && !(v & 1u)) s->cx_enabled = 1;
    if (w == 2 && off == 0x7000 && (v & 1u)) s->vote_enabled = 1;
    return 0;
}
static void delay(void *c, unsigned us) {(void)c; (void)us;}
static const struct agc_io IO(struct sim *s) {struct agc_io io = {s, rd, wr, delay, 0}; return io;}

static int stores_are_prefix(const struct sim *s) {   // whatever was stored is a prefix of the four allowed stores, in order
    for (unsigned i = 0; i < s->nstores; ++i)
        if (!agc_store_allowed(i, s->stores[i].window, s->stores[i].offset, s->stores[i].value)) return 0;
    return s->nstores <= 4;
}

int main(void) {
    // 1. The table equals GpuPowerBoard.h's mode 3 arithmetic.
    CHECK(AGC_CX_GDSCR == GPB_CC_CX_GDSCR && AGC_CX_HWCTRL == GPB_CC_CX_GDS_HW_CTRL && AGC_GPUCC_AHB == GPB_CC_AHB_CLK && AGC_GPUCC_VOTE == GPB_CC_SMMU_VOTE_CLK);
    const uint32_t w1 = (AGC_PRE_CX & ~(GPB_GDSC_HW_CONTROL | GPB_GDSC_SW_OVERRIDE | GPB_GDSC_CLK_DIS_WAIT_MASK)) | GPB_GDSC_CLK_DIS_WAIT_VAL;
    CHECK(agc_stores[0].value == w1 && agc_stores[1].value == (w1 & ~GPB_GDSC_SW_COLLAPSE));
    CHECK(agc_stores[2].value == (AGC_PRE_AHB | GPB_CBCR_ENABLE) && agc_stores[3].value == (AGC_PRE_VOTE | GPB_CBCR_ENABLE));
    CHECK(AGC_POLL_TRIES == GPB_GDSC_POLL_TRIES && AGC_VOTE_POLL_US == GPB_VOTE_POLL_US && AGC_HALT_DELAY_US == GPB_BRANCH_HALT_DELAY_US);
    CHECK(AGC_PWR_ON == GPB_GDSC_PWR_ON && AGC_HW_CONTROL == GPB_GDSC_HW_CONTROL);
    CHECK(AGC_SMMU_PHYS == GPB_SMMU_BASE && AGC_WIN_SMMU == GPB_WIN_SMMU && AGR_WIN_GPUCC == GPB_WIN_GPUCC);
    for (unsigned i = 0; i < AGC_STORES; ++i) CHECK(agc_stores[i].window == AGR_WIN_GPUCC);   // never GCC, SMMU or the GPU core

    struct sim s; struct agc_result r; struct agc_io io;
    // 2. Normal path: exactly the four stores in order, then the SMMU survey only after them, PASS.
    sim_reset(&s); io = IO(&s); agc_power(&io, 7, &r);
    CHECK(r.verdict == 0 && r.powered == 1 && r.writes == 4 && s.nstores == 4 && stores_are_prefix(&s));
    CHECK(r.cx_init == 0x00228801u && r.hw_after == 0x80000202u && r.vote_after == 0x00000001u && r.cx_tries == 1);
    CHECK(s.smmu_reads == 0);                       // nothing read from the SMMU before agc_smmu
    agc_smmu(&io, &r);
    CHECK(r.verdict == 1 && r.num_smr == 24 && r.smr_valid == 0 && r.smmu_reads == 5 + 2 * 24 && s.smmu_reads == r.smmu_reads && s.nstores == 4);
    // 3. Same register file through upstream's gpb_run(mode 3): the identical store sequence (the cross-check).
    {
        struct sim u; sim_reset(&u);
        struct gpb_io gio = {&u, rd, wr, 0, delay}; struct gpb_result gr;
        gpb_run(&gio, 3, 0x1f, &gr);
        CHECK(u.nstores == s.nstores);
        for (unsigned i = 0; i < s.nstores && i < u.nstores; ++i)
            CHECK(u.stores[i].window == s.stores[i].window && u.stores[i].offset == s.stores[i].offset && u.stores[i].value == s.stores[i].value);
    }
    // 4. Refusals that write nothing: interface clock off or CLK_OFF (only the 5 GCC reads), HW control, already on, pre-value mismatch.
    sim_reset(&s); s.gcc[1] = 0; io = IO(&s); agc_power(&io, 7, &r); CHECK(r.verdict == -3 && s.nstores == 0 && s.calls == 5);
    sim_reset(&s); s.gcc[1] = 0x80000001u; io = IO(&s); agc_power(&io, 7, &r); CHECK(r.verdict == -3 && s.nstores == 0 && s.calls == 5);
    sim_reset(&s); s.cc[0x9080 / 4] = 0x0022f803u; io = IO(&s); agc_power(&io, 7, &r); CHECK(r.verdict == -5 && s.nstores == 0);
    sim_reset(&s); s.cc[0x9094 / 4] = 0xa800010au; io = IO(&s); agc_power(&io, 7, &r); CHECK(r.verdict == -9 && s.nstores == 0);
    sim_reset(&s); s.cc[0x9080 / 4] = 0xa022f801u; io = IO(&s); agc_power(&io, 7, &r); CHECK(r.verdict == -9 && s.nstores == 0);
    sim_reset(&s); s.cc[0x9080 / 4] = 0x0022f881u; io = IO(&s); agc_power(&io, 7, &r); CHECK(r.verdict == -11 && s.nstores == 0);
    sim_reset(&s); s.cc[0x90bc / 4] = 0x00000001u; io = IO(&s); agc_power(&io, 7, &r); CHECK(r.verdict == -11 && s.nstores == 0);
    sim_reset(&s); s.cc[0x7000 / 4] = 0x00000001u; io = IO(&s); agc_power(&io, 7, &r); CHECK(r.verdict == -11 && s.nstores == 0);
    sim_reset(&s); io = IO(&s); agc_power(&io, 3, &r); CHECK(r.verdict == -1 && s.nstores == 0 && s.calls == 0);   // a window not mapped
    // 5. PWR_ON never comes: stops after exactly 1500 polls with 2 stores, no revert, and the SMMU is never read.
    sim_reset(&s); s.pwr_on_after_reads = 0; io = IO(&s); agc_power(&io, 7, &r);
    CHECK(r.verdict == -6 && r.writes == 2 && s.nstores == 2 && s.hw_reads == 1500 && r.powered == 0);
    agc_smmu(&io, &r); CHECK(s.smmu_reads == 0 && r.verdict == -6 && s.nstores == 2);
    // 6. The vote clock never comes: 51 polls (0..500 us step 10), 4 stores, the SMMU is never read.
    sim_reset(&s); s.vote_on_after_reads = 0; io = IO(&s); agc_power(&io, 7, &r);
    CHECK(r.verdict == -7 && r.writes == 4 && s.nstores == 4 && s.vote_reads == 51 && r.powered == 0);
    agc_smmu(&io, &r); CHECK(s.smmu_reads == 0 && r.verdict == -7);
    // 7. Slow but successful power-up (PWR_ON on the last allowed poll; vote on the last allowed read).
    sim_reset(&s); s.pwr_on_after_reads = 1500; s.vote_on_after_reads = 51; io = IO(&s); agc_power(&io, 7, &r);
    CHECK(r.verdict == 0 && r.powered == 1 && r.cx_tries == 1500 && s.nstores == 4);
    sim_reset(&s); s.pwr_on_after_reads = 1501; io = IO(&s); agc_power(&io, 7, &r); CHECK(r.verdict == -6 && s.nstores == 2);
    // 8. A read error at any point (and at every point) never causes a store outside the allowed prefix, and the SMMU stays unread.
    for (unsigned k = 1; k <= 80; ++k) {
        sim_reset(&s); s.fail_read_at = k; io = IO(&s); agc_power(&io, 7, &r);
        CHECK(stores_are_prefix(&s));
        if (r.verdict != 0) {agc_smmu(&io, &r); CHECK(s.smmu_reads == 0 && r.powered == 0);}
    }
    // 9. A failed store stops the sequence there (verdict -8) with no further stores.
    for (unsigned k = 1; k <= 4; ++k) {
        sim_reset(&s); s.fail_write_at = k; io = IO(&s); agc_power(&io, 7, &r);
        CHECK(r.verdict == -8 && s.writes_seen == k && s.nstores == k - 1 && r.powered == 0);
    }
    // 10. Read-back after store 1 differs: stop with 1 store.
    sim_reset(&s); s.drop_store_at = 1; io = IO(&s); agc_power(&io, 7, &r);   // the init store is ignored by the register
    CHECK(r.verdict == -11 && r.writes == 1 && s.nstores == 1 && r.powered == 0 && r.cx_init == 0x0022f801u);
    CHECK(!agc_store_allowed(1, AGR_WIN_GPUCC, AGC_CX_GDSCR, 0x00228802u));   // a different value is never stored as store 2
    // 11. SMMU checks: any ID, gfsr, valid SMR or non-FAULT S2CR mismatch gives -10 (no store, reads only).
    // sCR0 alone never changes the verdict (G2-2 read 0x002a0406): informational only.
    sim_reset(&s); io = IO(&s); agc_power(&io, 7, &r); s.smmu[0] = 0x002a0406u; agc_smmu(&io, &r); CHECK(r.verdict == 1 && r.scr0 == 0x002a0406u);
    sim_reset(&s); io = IO(&s); agc_power(&io, 7, &r); s.smmu[0] = 0; agc_smmu(&io, &r); CHECK(r.verdict == 1 && s.nstores == 4);
    unsigned off_id[] = {0x20, 0x24, 0x28, 0x48, 0x800, 0xc00};
    for (unsigned i = 0; i < sizeof off_id / sizeof off_id[0]; ++i) {
        sim_reset(&s); io = IO(&s); agc_power(&io, 7, &r);
        s.smmu[off_id[i] / 4] = off_id[i] == 0x800 ? 0x80000563u : s.smmu[off_id[i] / 4] ^ 0x10u;
        if (off_id[i] == 0x20) s.smmu[0x20 / 4] = 0x4c017e18u ^ 0x10u;   // keep the entry count sane to still reach the compare
        agc_smmu(&io, &r); CHECK(r.verdict == -10 && s.nstores == 4);
    }
    // 12. A store that is not the next allowed one is refused before the callback: wrong value, wrong register, repeat.
    CHECK(!agc_store_allowed(0, AGR_WIN_GPUCC, AGC_CX_GDSCR, 0x00228800u) && !agc_store_allowed(0, AGR_WIN_GCC_GPU, 0x004, 1));
    CHECK(!agc_store_allowed(4, AGR_WIN_GPUCC, AGC_GPUCC_VOTE, 0x80000001u) && !agc_store_allowed(3, AGC_WIN_SMMU, 0x00, 0));

    // 13. G3b: the pool round trip. The constants, the pattern and the whole test equal GpuPowerBoard.h's gpb_pool_test; faults are detected.
    CHECK(AGC_POOL_PHYS == GPB_GMU_POOL_BASE && AGC_POOL_BYTES == GPB_GMU_POOL_BYTES && AGC_POOL_WORDS == 4194304u);
    for (uint64_t i = 0; i < 4096; ++i) CHECK(agc_pool_pattern(i) == gpb_pool_pattern(i));
    CHECK(agc_pool_pattern(0xfffff) == gpb_pool_pattern(0xfffff) && agc_pool_pattern(AGC_POOL_WORDS - 1) == gpb_pool_pattern(AGC_POOL_WORDS - 1));
    {
        enum {BYTES = 1u << 20};
        static uint64_t a[BYTES / 8], b[BYTES / 8];
        memset(a, 0x5a, sizeof a); memset(b, 0x5a, sizeof b);
        struct agc_pool mine; struct gpb_pool_result up;
        agc_pool_test(a, BYTES, &mine); gpb_pool_test(b, BYTES, &up);
        CHECK(mine.words == up.words && mine.pattern_bad == up.pattern_bad && mine.zero_bad == up.zero_bad && mine.first_bad == up.first_bad);
        CHECK(mine.pattern_bad == 0 && mine.zero_bad == 0 && mine.first_bad == ~0ULL && memcmp(a, b, sizeof a) == 0);
        for (unsigned i = 0; i < BYTES / 8; ++i) if (a[i]) {CHECK(0); break;}   // the pool is left zeroed
        CHECK(agc_pool_verdict(&mine) == -12);                                   // 1 MiB is not the whole pool: wrong word count
        mine.words = AGC_POOL_WORDS; CHECK(agc_pool_verdict(&mine) == 1);
        mine.pattern_bad = 1; CHECK(agc_pool_verdict(&mine) == -12); mine.pattern_bad = 0; mine.zero_bad = 1; CHECK(agc_pool_verdict(&mine) == -12);
        // Fault injection between the phases: one corrupted word, then one non-zero word.
        struct agc_pool f = {BYTES / 8, 0, 0, ~0ULL};
        agc_pool_fill(a, f.words); a[777] ^= 1; agc_pool_verify(a, f.words, &f); CHECK(f.pattern_bad == 1 && f.first_bad == 777);
        agc_pool_zero(a, f.words); a[4000] = 1; agc_pool_verify_zero(a, f.words, &f); CHECK(f.zero_bad == 1 && f.first_bad == 777);
        struct agc_pool g = {BYTES / 8, 0, 0, ~0ULL};
        agc_pool_zero(a, g.words); a[5] = 3; agc_pool_verify_zero(a, g.words, &g); CHECK(g.zero_bad == 1 && g.first_bad == 5);
    }
    // The pool test runs only for mode 4 and only after the G2 sequence passed (verdict 1).
    CHECK(agc_pool_allowed(1, 4) && !agc_pool_allowed(1, 3) && !agc_pool_allowed(0, 4) && !agc_pool_allowed(-10, 4) && !agc_pool_allowed(-6, 4) && agc_pool_allowed(1, 5) && agc_pool_allowed(1, 8) && agc_pool_allowed(1, AGC_MODE_MAX) && !agc_pool_allowed(1, AGC_MODE_MAX + 1) && !agc_pool_allowed(-10, 5));
    CHECK(AGC_MODE_G4D == 9u && AGC_MODE_G4E == 10u && AGC_MODE_G4F == 11u && AGC_MODE_G5_0 == 12u && AGC_MODE_G5A == 13u && AGC_MODE_G5B0 == 14u && AGC_MODE_G5B == 15u && AGC_MODE_G5C == 16u && AGC_MODE_G5D == 17u && AGC_MODE_G5E == 18u && AGC_MODE_G5F == 19u && AGC_MODE_G6A == 20u && AGC_MODE_G6B == 21u && AGC_MODE_G6C == 22u && AGC_MODE_MAX == AGC_MODE_G6C);
    for (unsigned m = 0; m < 32; ++m) CHECK(agc_pool_allowed(1, m) == (m >= AGC_MODE_POOL && m <= AGC_MODE_MAX));
    if (!failures) printf("PASS: gpu cx (4 GPUCC stores in order with exact values = gpb_run mode 3; bounded polls; SMMU read only after power-up; refusals write nothing; pool test = gpb_pool_test, faults detected, runs only after a passed power-up)\n");
    return failures != 0;
}
