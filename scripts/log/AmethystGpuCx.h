// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G2 (PLAN-gpu-G2.md): the CX power-up (sheng-gpu-power=3, mode 3 only) as pure functions, host-tested by check-gpu-cx.c.
// Exactly four device stores exist in this file, all in the GPU clock controller (GPUCC), in this order and with these values
// (GpuPowerBoard.h's mode 3, applied to G1-2's pre-values; the host test recomputes them from GpuPowerBoard.h's own macros and
// compares the whole store sequence with gpb_run's):
//   1 CX_GDSCR      +0x9080 = 0x00228801   2 CX_GDSCR +0x9080 = 0x00228800   3 gpu_cc_ahb_clk +0x90bc = 0x00000001
//   4 gpu_cc_hlos1_vote_gpu_smmu_clk +0x7000 = 0x80000001
// No GCC write (mode 2 is skipped: an off interface clock stops the stage), no RPMh/SPMI/TLMM, no SMMU or GPU-core write.
// A store is performed only if it is the NEXT entry of agc_stores[] (index, window, offset and value all equal); anything else is
// refused before the callback. The probe's own write callback repeats the same check.
#ifndef AMETHYST_GPU_CX_H
#define AMETHYST_GPU_CX_H
#include <stdint.h>
#include "AmethystGpuRead.h"

enum {AGC_WIN_SMMU = AGR_WINDOWS};   // 3: the GPU SMMU global space 0, mapped by the probe only after a successful power-up
// The sheng-gpu-power modes of the amethyst GPU probe. EVERY per-mode gate (the boot-arg limit, the pool test, each stage of the chain) names these;
// a new stage adds its mode here, moves AGC_MODE_MAX, and check-gpu-chain.cpp refuses to compile until it has the new stage's expectations.
// (2026-11-26: the pool test's own "<= 8" stayed behind when mode 9 was added, so G4d-2 ran no stage past the SMMU survey.)
#define AGC_MODE_POWER 3u   // G2: the four GPUCC stores + the read-only SMMU survey (the lowest mode accepted)
#define AGC_MODE_POOL  4u   // G3b: + the GMU_Pool round trip
#define AGC_MODE_G3C   5u
#define AGC_MODE_G4A   6u
#define AGC_MODE_G4B   7u
#define AGC_MODE_G4C   8u
#define AGC_MODE_G4D   9u
#define AGC_MODE_G4E   10u  // one cold start that contains G4d's load: G4d's own stage runs only for mode AGC_MODE_G4D, never before G4e
#define AGC_MODE_G4F   11u  // G4e's cold start without the reset, then the first power vote and GX: G4e's own stage runs only for mode AGC_MODE_G4E
#define AGC_MODE_G5_0  12u  // G4f's sequence, then the clean GX power-down (slumber): G4f's own stage runs only for mode AGC_MODE_G4F
#define AGC_MODE_G5A   13u  // read-only survey with GX held, then the power-down: G5-0's own stage runs only for mode AGC_MODE_G5_0
#define AGC_MODE_G5B0  14u  // after G5a's stage: read-only survey of every GPU SMMU context bank
#define AGC_MODE_G5B   15u  // the GPU's own SMMU context, created while GX is held (G5a's stage with the context added): G5b0's survey runs only for mode 14
#define AGC_MODE_G5C   16u  // G5b's context plus the SQE microcode copy and read-back (RAM only): G5b's own stage runs only for mode AGC_MODE_G5B
#define AGC_MODE_G5D   17u  // G5c's stage plus a8xx hw_init (203 writes): G5c's own stage runs only for mode AGC_MODE_G5C
#define AGC_MODE_G5E   18u  // G5d's stage (lighter logging) plus the CP start, a NOP and a memory write: G5d's own stage runs only for mode AGC_MODE_G5D
#define AGC_MODE_G5F   19u  // G5e's stage plus the power-up list, the zap through TrustZone and the secure-mode exit: G5e's own stage runs only for mode AGC_MODE_G5E
#define AGC_MODE_G6A   20u  // G5f's stage plus a render target mapped through the GPU SMMU and three CP writes into it (G5f's stage contains it)
#define AGC_MODE_G6B   21u  // G6a's stage plus the first 2D-engine fill of its render target (G6a's stage contains it)
#define AGC_MODE_G6C   22u  // G6b's stage plus the first visible GPU frame in the console's rows (G6b's stage contains it)
#define AGC_MODE_MAX   AGC_MODE_G6C   // the highest mode accepted; every mode from AGC_MODE_POOL up to here runs the pool test
#define AGC_SMMU_PHYS 0x03da0000ull
#define AGC_SMMU_BYTES 0x1000u

#define AGC_CX_GDSCR 0x9080u
#define AGC_CX_HWCTRL 0x9094u
#define AGC_GPUCC_AHB 0x90bcu
#define AGC_GPUCC_VOTE 0x7000u
// G1-2's (= V31's) pre-values. The stage runs only when the registers read exactly these, so the stored values are exact constants.
#define AGC_PRE_CX 0x0022f801u
#define AGC_PRE_AHB 0x00000000u
#define AGC_PRE_VOTE 0x80000000u
#define AGC_PWR_ON (1u << 31)
#define AGC_HW_CONTROL (1u << 1)
#define AGC_POLL_TRIES 1500u    // CX status polls, 1 us apart
#define AGC_VOTE_POLL_US 500u   // SMMU vote clock wait, polled every 10 us
#define AGC_HALT_DELAY_US 10u

struct agc_store {unsigned window; uint32_t offset, value;};
#define AGC_STORES 4u
static const struct agc_store agc_stores[AGC_STORES] = {
    {AGR_WIN_GPUCC, AGC_CX_GDSCR, 0x00228801u},
    {AGR_WIN_GPUCC, AGC_CX_GDSCR, 0x00228800u},
    {AGR_WIN_GPUCC, AGC_GPUCC_AHB, 0x00000001u},
    {AGR_WIN_GPUCC, AGC_GPUCC_VOTE, 0x80000001u},
};
static inline int agc_store_allowed(unsigned index, unsigned window, uint32_t offset, uint32_t value) {
    return index < AGC_STORES && agc_stores[index].window == window && agc_stores[index].offset == offset && agc_stores[index].value == value;
}

struct agc_io {
    void *cookie;
    agr_reader rd;                                                                  // 0 on success
    int (*wr)(void *cookie, unsigned window, uint32_t offset, uint32_t value);     // 0 on success
    void (*delay_us)(void *cookie, unsigned us);
    void (*stage)(void *cookie, unsigned stage);                                   // 1 store 1, 2 store 2 + poll, 3 store 3, 4 store 4 + poll, 5 SMMU reads
};

// verdict: 1 PASS; 0 powered, SMMU not yet read; -1 window missing; -2 GCC read failed; -3 interface clock off (no write); -4 GPUCC read
// failed; -5 CX under HW control (no write); -6 CX PWR_ON timeout; -7 SMMU vote clock timeout; -8 a read or write failed; -9 CX already on
// (no write); -10 SMMU check failed; -11 a pre-value or read-back differs from the expected one (stopped before the next store);
// G3b: -12 the pool round trip found a mismatch; -13 the pool could not be mapped. G3c (AmethystGpuG3c.h): -14 gate, -15 SMMU window map,
// -16 kit bring-up error, -17 post-check, -18 guard refusal. G4a (AmethystGpuG4a.h): -40 clock snapshot not read, -41 command DB map failed,
// -42 DB magic/parse failed, -43 startup table build failed. G4b (AmethystGpuG4b.h): -30 precondition refused, -36 PLL/RCG timeout, -37 I/O,
// -38 guard refusal, -39 post-check. G4c (AmethystGpuG4c.h): -61 a GMU clock reads off or 0 (windows untouched), -62 window map failed, -63 read error,
// -64 GMU/RSCC not in the clean cold-start state.
struct agc_result {
    uint32_t pre[AGR_READS];
    uint32_t cx_init, cx_after, hw_after, ahb_after, vote_after;
    uint32_t scr0, id0, id1, id2, gfsr;
    unsigned num_smr, smr_valid, smmu_reads;
    uint32_t smr[32], s2cr[32];
    unsigned writes, cx_tries, vote_polls, powered;
    int verdict;
};

// 0 stored; 1 refused (not the next allowed store, nothing written); -1 the callback failed.
static inline int agc_do_store(const struct agc_io *io, struct agc_result *r, unsigned window, uint32_t offset, uint32_t value) {
    if (!agc_store_allowed(r->writes, window, offset, value)) return 1;
    ++r->writes;
    return io->wr(io->cookie, window, offset, value) ? -1 : 0;
}

static inline void agc_power(const struct agc_io *io, unsigned have, struct agc_result *r) {
    for (unsigned i = 0; i < AGR_READS; ++i) r->pre[i] = 0;
    r->cx_init = r->cx_after = r->hw_after = r->ahb_after = r->vote_after = 0;
    r->scr0 = r->id0 = r->id1 = r->id2 = r->gfsr = 0;
    r->num_smr = r->smr_valid = r->smmu_reads = r->writes = r->cx_tries = r->vote_polls = r->powered = 0;
    r->verdict = 0;
    if ((have & 7u) != 7u) {r->verdict = -1; return;}
    // The same 11 reads as G1, in the same order, GPUCC only after the interface-clock check.
    for (unsigned i = 0; i < AGR_GCC_READS; ++i)
        if (io->rd(io->cookie, agr_regs[i].window, agr_regs[i].offset, &r->pre[i])) {r->verdict = -2; return;}
    if (!agr_cc_allowed(r->pre[0])) {r->verdict = -3; return;}
    for (unsigned i = AGR_GCC_READS; i < AGR_READS; ++i)
        if (io->rd(io->cookie, agr_regs[i].window, agr_regs[i].offset, &r->pre[i])) {r->verdict = -4; return;}
    const uint32_t cx = r->pre[5], hw = r->pre[6];
    if (((cx | hw) & AGC_PWR_ON) != 0) {r->verdict = -9; return;}
    if (cx & AGC_HW_CONTROL) {r->verdict = -5; return;}
    if (cx != AGC_PRE_CX || r->pre[8] != AGC_PRE_AHB || r->pre[9] != AGC_PRE_VOTE) {r->verdict = -11; return;}

    // Stores 1 and 2: probe-init, then the power-up request.
    if (io->stage) io->stage(io->cookie, 1);
    if (agc_do_store(io, r, AGR_WIN_GPUCC, AGC_CX_GDSCR, 0x00228801u)) {r->verdict = -8; return;}
    if (io->rd(io->cookie, AGR_WIN_GPUCC, AGC_CX_GDSCR, &r->cx_init)) {r->verdict = -8; return;}
    if (r->cx_init != 0x00228801u) {r->verdict = -11; return;}
    if (io->stage) io->stage(io->cookie, 2);
    if (agc_do_store(io, r, AGR_WIN_GPUCC, AGC_CX_GDSCR, 0x00228800u)) {r->verdict = -8; return;}
    if (io->delay_us) io->delay_us(io->cookie, 1);
    int on = 0;
    unsigned tries;
    for (tries = 1; tries <= AGC_POLL_TRIES; ++tries) {
        if (io->rd(io->cookie, AGR_WIN_GPUCC, AGC_CX_HWCTRL, &r->hw_after)) {r->verdict = -8; return;}
        if (r->hw_after & AGC_PWR_ON) {on = 1; break;}
        if (io->delay_us) io->delay_us(io->cookie, 1);
    }
    r->cx_tries = tries;
    if (!on) {r->verdict = -6; return;}   // no revert (owner decision): the domain stays requested-on
    if (io->delay_us) io->delay_us(io->cookie, 2);
    if (io->rd(io->cookie, AGR_WIN_GPUCC, AGC_CX_GDSCR, &r->cx_after)) {r->verdict = -8; return;}

    // Store 3: gpu_cc_ahb_clk. The value is (read | 1); anything but the expected 0x1 is refused by the allow-list.
    if (io->stage) io->stage(io->cookie, 3);
    uint32_t a = 0, c = 0;
    if (io->rd(io->cookie, AGR_WIN_GPUCC, AGC_GPUCC_AHB, &a)) {r->verdict = -8; return;}
    int rc = agc_do_store(io, r, AGR_WIN_GPUCC, AGC_GPUCC_AHB, a | AGR_CBCR_ENABLE);
    if (rc) {r->verdict = rc > 0 ? -11 : -8; return;}
    if (io->delay_us) io->delay_us(io->cookie, AGC_HALT_DELAY_US);
    // Store 4: the SMMU vote clock, then a bounded wait for CLK_OFF to clear.
    if (io->stage) io->stage(io->cookie, 4);
    if (io->rd(io->cookie, AGR_WIN_GPUCC, AGC_GPUCC_VOTE, &c)) {r->verdict = -8; return;}
    rc = agc_do_store(io, r, AGR_WIN_GPUCC, AGC_GPUCC_VOTE, c | AGR_CBCR_ENABLE);
    if (rc) {r->verdict = rc > 0 ? -11 : -8; return;}
    int vote_on = 0;
    for (unsigned waited = 0;; waited += 10) {
        if (io->rd(io->cookie, AGR_WIN_GPUCC, AGC_GPUCC_VOTE, &r->vote_after)) {r->verdict = -8; return;}
        if (!(r->vote_after & AGR_CBCR_CLK_OFF)) {vote_on = 1; break;}
        if (waited >= AGC_VOTE_POLL_US) break;
        if (io->delay_us) io->delay_us(io->cookie, 10);
        ++r->vote_polls;
    }
    if (io->rd(io->cookie, AGR_WIN_GPUCC, AGC_GPUCC_AHB, &r->ahb_after)) {r->verdict = -8; return;}
    if (!vote_on) {r->verdict = -7; return;}
    r->powered = 1;   // CX status showed PWR_ON and the vote clock is running: the only state in which agc_smmu reads anything
}

// Read-only SMMU global space 0 survey. Does nothing unless agc_power left r->powered == 1.
static inline void agc_smmu(const struct agc_io *io, struct agc_result *r) {
    if (!r->powered) return;
    if (io->stage) io->stage(io->cookie, 5);
    r->verdict = -8;
    if (io->rd(io->cookie, AGC_WIN_SMMU, 0x00, &r->scr0)) return;
    if (io->rd(io->cookie, AGC_WIN_SMMU, 0x20, &r->id0)) return;
    if (io->rd(io->cookie, AGC_WIN_SMMU, 0x24, &r->id1)) return;
    if (io->rd(io->cookie, AGC_WIN_SMMU, 0x28, &r->id2)) return;
    if (io->rd(io->cookie, AGC_WIN_SMMU, 0x48, &r->gfsr)) return;
    r->smmu_reads = 5;
    r->num_smr = r->id0 & 0xffu;
    if (r->num_smr > 32u) r->num_smr = 32u;
    for (unsigned i = 0; i < r->num_smr; ++i) {   // SMRn 0x800 + 4n, S2CRn 0xc00 + 4n: at most 0xc7c, inside the 0x1000 window
        if (io->rd(io->cookie, AGC_WIN_SMMU, 0x800u + 4u * i, &r->smr[i])) return;
        if (io->rd(io->cookie, AGC_WIN_SMMU, 0xc00u + 4u * i, &r->s2cr[i])) return;
        r->smmu_reads += 2;
        if (r->smr[i] & (1u << 31)) ++r->smr_valid;
    }
    // sCR0 is logged only (owner decision 2026-11-20): it read 0x00290406 in T4/T5/V33 and G2-1 but 0x002a0406 in G2-2.
    int ok = r->id0 == 0x4c017e18u && r->id1 == 0x40000016u && r->id2 == 0x00005511u && r->gfsr == 0 && r->smr_valid == 0;
    for (unsigned i = 0; i < r->num_smr; ++i) if (r->s2cr[i] != 0x00020000u) ok = 0;
    r->verdict = ok ? 1 : -10;
}

// ---- G3b (PLAN-gpu-G3.md section 2): the GMU_Pool round trip, mode 4 (sheng-gpu-power=4). RAM only: no register store. ----
// The same test as GpuPowerBoard.h's gpb_pool_test (the host test compares them): fill the pool with an address-derived 64-bit pattern using
// plain volatile 8-byte stores (never memset/bzero: uke's first pool mapping took an alignment abort in bzero's DC ZVA), read it back, zero it
// the same way, read that back. Fixed loop counts, no waits. It runs only after the G2 sequence and the SMMU survey gave verdict 1.
#define AGC_POOL_PHYS 0xE6440000ull           // the GMU_Pool the G3a firmware reserves (uncached map, write-combined here)
#define AGC_POOL_BYTES 0x02000000u
#define AGC_POOL_WORDS ((uint64_t)AGC_POOL_BYTES / 8u)
struct agc_pool {uint64_t words, pattern_bad, zero_bad, first_bad;};
static inline int agc_pool_allowed(int verdict, unsigned mode) {return mode >= AGC_MODE_POOL && mode <= AGC_MODE_MAX && verdict == 1;}   // every later stage repeats it first
static inline uint64_t agc_pool_pattern(uint64_t index) {return (index * 0x9e3779b97f4a7c15ULL) ^ 0xa5a5a5a55a5a5a5aULL;}
static inline void agc_pool_fill(volatile uint64_t *pool, uint64_t words) {for (uint64_t i = 0; i < words; ++i) pool[i] = agc_pool_pattern(i);}
static inline void agc_pool_verify(volatile const uint64_t *pool, uint64_t words, struct agc_pool *r) {
    for (uint64_t i = 0; i < words; ++i) if (pool[i] != agc_pool_pattern(i)) {if (!r->pattern_bad++) r->first_bad = i;}
}
static inline void agc_pool_zero(volatile uint64_t *pool, uint64_t words) {for (uint64_t i = 0; i < words; ++i) pool[i] = 0;}
static inline void agc_pool_verify_zero(volatile const uint64_t *pool, uint64_t words, struct agc_pool *r) {
    for (uint64_t i = 0; i < words; ++i) if (pool[i]) {if (!r->zero_bad++ && r->first_bad == ~0ULL) r->first_bad = i;}
}
static inline void agc_pool_test(volatile uint64_t *pool, uint64_t bytes, struct agc_pool *r) {
    r->words = bytes / 8; r->pattern_bad = r->zero_bad = 0; r->first_bad = ~0ULL;
    agc_pool_fill(pool, r->words); agc_pool_verify(pool, r->words, r);
    agc_pool_zero(pool, r->words); agc_pool_verify_zero(pool, r->words, r);
}
// Verdict of the whole stage: 1 PASS, -12 the round trip found a mismatch or covered the wrong word count.
static inline int agc_pool_verdict(const struct agc_pool *r) {return r->words == AGC_POOL_WORDS && !r->pattern_bad && !r->zero_bad ? 1 : -12;}
#endif
