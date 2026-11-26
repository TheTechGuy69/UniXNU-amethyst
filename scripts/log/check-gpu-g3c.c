// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for G3c (AmethystGpuG3c.h). No hardware: the real ArmSmmu4K kit (UniXNU components pin 83969cd, the C sources) runs against a software
// register file that holds the live GPU SMMU's ID values (G2-2/G3b-2 logs: ID0 4c017e18, ID1 40000016, ID2 00005511, sCR0 002a0406, 24 SMRs
// invalid, every S2CR FAULT). The flow is NativeAdrenoGmuContext::bringUp's, call for call: ArmSmmu4KLivePrepare (32-bit input, 36-bit output,
// 2 GiB aperture, 524288-leaf budget), ArmSmmu4KProgramDisabledContext (bank 1, ASID 1, budget 1000), ArmSmmu4KAttachStreams (slot 2, SID 5),
// the VM attach's reads, then the five payload maps through ArmSmmu4KLiveMapContextBatchExclusive at the planned IOVAs and permissions.
// Every device store goes through the guard (ag3_allow), exactly as in the probe. Proves:
//   1 the encoder, for the live IDs, gives the pinned CBAR/CBA2R/TCR/TCR2/MAIR/SCTLR/TTBR1 (the build refuses a mismatch);
//   2 the whole successful run performs the 15-store prefix in order, then only the first map's TLBIASID + sync: 17 stores, none refused,
//     nothing outside bank 1 / slot 2, no sCR0, no TLBIALL/TLBIVA;
//   3 injected failures (attach read-back wrong, program read-back wrong, TLB sync timeout) end in stores the guard allows (quarantine/disable);
//   4 the guard refuses every store outside the plan (other bank, other slot, sCR0, wrong value, wrong width, TLBIALL, TLBIVAL, over the cap);
//   5 the gate and the verdict function.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ArmSmmu4KLive.h"
#include "ArmSmmu4KStreams.h"
#include "AmethystGpuG3c.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
#define MMIO_BYTES 0x40000
#define POOL_PAGES 64
#define ROOT_PA UINT64_C(0x90f8cc000)    // V38's table root (a kernel page below 2^36); varies on hardware

static _Alignas(4096) uint64_t tables[POOL_PAGES * 512];
typedef struct {uint64_t *pool; uint64_t physical; size_t used;} Pages;
static Pages pages;
static int page_allocate(void *c, uint64_t *physical, volatile uint64_t **mapping) {
    Pages *p = c; if (p->used >= POOL_PAGES) return 1;
    memset(p->pool + p->used * 512, 0, 4096);
    *physical = p->physical + p->used * 4096; *mapping = p->pool + p->used * 512; ++p->used; return 0;
}
static volatile uint64_t *page_find(void *c, uint64_t physical) {
    Pages *p = c; if (physical < p->physical || (physical & 4095) || (physical - p->physical) / 4096 >= p->used) return 0;
    return p->pool + (physical - p->physical) / 8;
}
static int page_overlaps(void *c, uint64_t physical, uint64_t bytes) {Pages *p = c; return physical < p->physical + p->used * 4096 && p->physical < physical + bytes;}
static const ArmSmmu4KTablePages provider = {&pages, page_allocate, page_find, page_overlaps};

// ---- the software SMMU ----
typedef struct {
    uint32_t reg[MMIO_BYTES / 4];
    struct {unsigned bytes; uint32_t at; uint64_t value;} log[256];
    unsigned logged;
    unsigned quirk;          // 1: reads like the live MMU-500: SCTLR.ASIDPNE reads 0, TCR2.TBI reads 1 (V38 mask 0x108)
    unsigned bad_tcr_readback, bad_s2cr_readback, sync_timeout;
    struct ag3_guard guard;
} Dev;
static Dev d;
static uint32_t get32(uint32_t at) {return d.reg[at / 4];}
static uint64_t get64(uint32_t at) {return d.reg[at / 4] | ((uint64_t)d.reg[at / 4 + 1] << 32);}
static int rd32(void *c, size_t at, uint32_t *v) {
    (void)c; CHECK(!(at & 3) && at <= MMIO_BYTES - 4);
    uint32_t x = d.reg[at / 4];
    if (at == AG3_CB + 0x7f4) x = d.sync_timeout ? 1 : 0;
    if (d.quirk && at == AG3_CB + 0x000) x &= ~0x1000u;
    if (d.quirk && at == AG3_CB + 0x010) x |= 0x60;
    if (d.bad_tcr_readback && at == AG3_CB + 0x030) x ^= 0x100;
    if (d.bad_s2cr_readback && at == AG3_S2CR && x == 1) x = 0x20000;
    *v = x; return 0;
}
static int rd64(void *c, size_t at, uint64_t *v) {(void)c; CHECK(!(at & 7) && at <= MMIO_BYTES - 8); *v = get64((uint32_t)at); return 0;}
static int store(unsigned bytes, size_t at, uint64_t value) {
    CHECK(d.logged < 256); d.log[d.logged].bytes = bytes; d.log[d.logged].at = (uint32_t)at; d.log[d.logged].value = value; ++d.logged;
    if (bytes == 4) {if (at == AG3_CB + 0x058) d.reg[at / 4] &= ~(uint32_t)value; else d.reg[at / 4] = (uint32_t)value;}
    else {d.reg[at / 4] = (uint32_t)value; d.reg[at / 4 + 1] = (uint32_t)(value >> 32);}
    return 0;
}
// The guarded Io, as the probe builds it: the guard first, the bus only if allowed.
static int gw32(void *c, size_t at, uint32_t v) {(void)c; if (!ag3_allow(&d.guard, 4, at, v)) return 1; return store(4, at, v);}
static int gw64(void *c, size_t at, uint64_t v) {(void)c; if (!ag3_allow(&d.guard, 8, at, v)) return 1; return store(8, at, v);}
static int bar(void *c) {(void)c; return 0;}
static ArmSmmu4KIo io = {0, MMIO_BYTES, rd32, rd64, gw32, gw64, bar};

static void device_reset(unsigned quirk) {
    memset(&d, 0, sizeof d); d.quirk = quirk;
    d.reg[0x00 / 4] = 0x002a0406; d.reg[0x20 / 4] = 0x4c017e18; d.reg[0x24 / 4] = AG3_ID1; d.reg[0x28 / 4] = 0x00005511;
    for (unsigned i = 0; i < 24; ++i) d.reg[(0xc00 + 4 * i) / 4] = AG3_FAULT;
}
static void visibility_reset(void) {memset(tables, 0xa5, sizeof tables); pages = (Pages){tables, ROOT_PA, 0};}
static int publish(void *c, volatile uint64_t *page, size_t bytes) {(void)c; (void)page; return bytes != 4096;}

typedef struct {
    ArmSmmu4KLiveArena arena; ArmSmmu4KLiveState state; ArmSmmu4KContextConfig config; ArmSmmu4KProgramResult program;
    ArmSmmu4KStreamState streams; ArmSmmu4KStreamResult route; ArmSmmu4KLiveVisibility vis;
    ArmSmmu4KStatus program_status, attach_status, map_status; unsigned mapped;
} Run;
// NativeAdrenoGmuContext::bringUp's kit calls (smmu_.prepare, program, attach, vm attach reads, gmu_.mapInto).
static void bring_up(Run *r) {
    memset(r, 0, sizeof *r); visibility_reset();
    uint64_t root; volatile uint64_t *mapping; CHECK(!page_allocate(&pages, &root, &mapping) && root == ROOT_PA);
    r->arena = (ArmSmmu4KLiveArena){{32, 36, root, 0x80000000u / 4096}, 0, 0x80000000u, 0, &provider, 0, 0};
    CHECK(ArmSmmu4KLivePrepare(&r->arena, &r->state) == ArmSmmu4KSuccess);
    ArmSmmu4KLiveResult audit; CHECK(ArmSmmu4KLiveAudit(&r->arena, &r->state, 0, 0, &audit) == ArmSmmu4KSuccess);
    r->config = (ArmSmmu4KContextConfig){.lower = &r->arena.config, .upper = 0, .lower_tables = &r->state.tables, .upper_tables = 0, .id0 = 0, .id2 = 0,
                                         .asid = AG3_ASID, .coherent_walk = 1, .stall_on_fault = 0, .continue_after_fault = 1};
    r->vis = (ArmSmmu4KLiveVisibility){0, publish};
    r->program_status = ArmSmmu4KProgramDisabledContext(&io, AG3_BANK, &r->config, 1000, &r->program);
    if (r->program_status) return;
    const ArmSmmu4KStream route = {AG3_SLOT, AG3_SID};
    r->attach_status = ArmSmmu4KAttachStreams(&io, &r->streams, &route, 1, AG3_BANK, &r->config, &r->route);
    if (r->attach_status) return;
    // NativeAdrenoVm::attach: ArmSmmu4KObserveStreams + the live audit (reads only)
    ArmSmmu4KStreamResult obs; CHECK(ArmSmmu4KObserveStreams(&io, &r->streams, &r->config, &obs) == ArmSmmu4KSuccess);
    // gmu_.mapInto: the five payloads at their IOVAs; the pool layout is the allocator's (adopt order), the icache executable
    static const uint64_t bytes[5] = {0xffc000, 0x4000, 0x7000, 0x4000, 0x4000};
    static const uint64_t iova[5] = {0x4000, 0x60000000, 0x60400000, 0x60004000 + 0x0, 0x60008000};
    static ArmSmmu4KRange sorted[5];   // NativeAdrenoVm keeps its ranges sorted by IOVA; 'before' of each map is that list
    uint64_t phys = 0xE6440000ull;
    for (unsigned i = 0; i < 5; ++i) {
        const ArmSmmu4KRange add = {iova[i], phys, bytes[i], i ? 3u : 15u, 0, 2}; phys += bytes[i];
        ArmSmmu4KLiveRegion lower = {&r->arena, &r->state, sorted, i};
        ArmSmmu4KLiveResult upd;
        r->map_status = ArmSmmu4KLiveMapContextBatchExclusive(&io, AG3_BANK, &r->config, &lower, 0, 0, &r->vis, &add, 1, 4000, &upd);
        if (r->map_status) return;
        unsigned at = 0; while (at < i && sorted[at].iova < add.iova) ++at;
        memmove(&sorted[at + 1], &sorted[at], (i - at) * sizeof sorted[0]); sorted[at] = add;
        ++r->mapped;
    }
}
// Every performed store is in the log; nothing but the planned registers.
static void check_only_planned(void) {
    for (unsigned i = 0; i < d.logged; ++i) {
        const uint32_t at = d.log[i].at;
        CHECK(at != 0x00);                                   // never sCR0
        CHECK(!(at >= 0x20000 && at < AG3_CB) && !(at >= AG3_CB + 0x1000 && at < MMIO_BYTES));   // never another bank
        CHECK(!(at >= 0x800 && at < 0xc00 && at != AG3_SMR) && !(at >= 0xc00 && at < 0x1000 && at != AG3_S2CR));   // never another slot
        CHECK(at != AG3_CB + 0x618 && at != AG3_CB + 0x620);   // never TLBIALL / TLBIVAL
    }
}

int main(void) {
    // 1. pinned encoder values for the live ID registers
    {
        Run r; device_reset(0); bring_up(&r);
        CHECK(r.program_status == ArmSmmu4KSuccess);
        ArmSmmu4KContextConfig live = r.config; live.id0 = 0x4c017e18; live.id2 = 0x00005511;
        ArmSmmu4KContextImage want; CHECK(ArmSmmu4KEncodeContext(&live, &want) == ArmSmmu4KSuccess);
        CHECK(want.cbar == 0x1f300 && want.cba2r == 1 && want.tcr == 0x80803520 && want.tcr2 == 0x38011 && want.mair0 == 0xff44 && want.mair1 == 0);
        CHECK(want.sctlr == 0x1167 && want.ttbr1 == 0x0001000000000000ull && want.ttbr0 == ((uint64_t)AG3_ASID << 48 | ROOT_PA));
        CHECK(ag3_ttbr0_ok(want.ttbr0));
        printf("encoder (live IDs): cbar %x cba2r %x tcr %x tcr2 %x mair %x/%x sctlr %x ttbr0 %llx ttbr1 %llx\n", want.cbar, want.cba2r, want.tcr, want.tcr2,
               want.mair0, want.mair1, want.sctlr, (unsigned long long)want.ttbr0, (unsigned long long)want.ttbr1);
    }
    // 2. the successful run, with the live MMU-500's read quirks and without them
    for (unsigned quirk = 0; quirk < 2; ++quirk) {
        Run r; device_reset(quirk); bring_up(&r);
        CHECK(r.program_status == 0 && r.attach_status == 0 && r.map_status == 0 && r.mapped == 5);
        CHECK(d.guard.refused == 0 && d.guard.next == AG3_PREFIX && !d.guard.recovering);
        CHECK(d.logged == 17 && d.guard.stores == 17);            // 15 prefix + the first map's TLBIASID and sync
        for (unsigned i = 0; i < AG3_PREFIX; ++i) {
            CHECK(d.log[i].bytes == ag3_prefix[i].bytes && d.log[i].at == ag3_prefix[i].offset);
            if (!ag3_prefix[i].dynamic) CHECK(d.log[i].value == ag3_prefix[i].value);
        }
        CHECK(d.log[15].at == AG3_CB + 0x610 && d.log[15].value == 1 && d.log[16].at == AG3_CB + 0x7f0 && d.log[16].value == 0xffffffffu);
        CHECK(d.guard.tlbi == 2 && d.guard.sync == 2);
        check_only_planned();
        CHECK(get32(AG3_S2CR) == 1 && get32(AG3_SMR) == AG3_SMR_VALUE && get32(0x00) == 0x002a0406);
        for (unsigned i = 0; i < 24; ++i) if (i != AG3_SLOT) CHECK(get32(0xc00 + 4 * i) == AG3_FAULT && get32(0x800 + 4 * i) == 0);
        CHECK(r.state.tables.leaf_pages == 0xffc + 4 + 7 + 4 + 4);   // 4092 + 19 leaves: the five payloads
        // the numbers the probe logs on the "g3c s7 ready" line (p<phase>w<writes>r<readback valid>e<enabled> r<phase>w<writes>v<verified>)
        CHECK(r.program.phase == 5 && r.program.writes == 13 && r.program.readback_valid == 1 && r.program.enabled == 1);
        CHECK(r.route.phase == 4 && r.route.writes == 2 && r.route.streams_verified == 1);
        printf("table pages used: %zu (root + %zu)\n", pages.used, pages.used - 1);
        printf("expected log: p%uw%ur%ue%u r%uw%uv%u spans=5\n", r.program.phase, r.program.writes, r.program.readback_valid, r.program.enabled,
               r.route.phase, r.route.writes, r.route.streams_verified);
        {   // NativeAdrenoGmuContext's raw read-back mask against the freshly encoded image: V38's 0x108 with the live MMU-500's two quirks
            ArmSmmu4KContextConfig a = r.config; a.id0 = r.program.id0; a.id2 = r.program.id2;
            ArmSmmu4KContextImage want; CHECK(ArmSmmu4KEncodeContext(&a, &want) == ArmSmmu4KSuccess);
            const ArmSmmu4KContextImage *got = &r.program.readback;
            const uint32_t mask = (got->cbar != want.cbar) | (got->cba2r != want.cba2r) << 1 | (got->tcr != want.tcr) << 2 | (got->tcr2 != want.tcr2) << 3 |
                (got->mair0 != want.mair0) << 4 | (got->mair1 != want.mair1) << 5 | (got->ttbr0 != want.ttbr0) << 6 | (got->ttbr1 != want.ttbr1) << 7 |
                (got->sctlr != want.sctlr) << 8;
            CHECK(mask == (quirk ? 0x108u : 0u));
            printf("run quirk=%u: %u stores (15 prefix + first map's tlbiasid/sync), mismatch mask %03x, ttbr0 %llx\n", quirk, d.logged, mask,
                   (unsigned long long)d.guard.ttbr0);
        }
    }
    // 3. injected failures: whatever the kit writes in recovery is allowed; nothing is refused
    {
        Run r; device_reset(0); d.bad_tcr_readback = 1; bring_up(&r);                 // program read-back wrong: disable_sync
        CHECK(r.program_status != 0 && d.guard.refused == 0);
        CHECK(get32(AG3_CB) == 0 && get32(AG3_S2CR) == AG3_FAULT && get32(AG3_SMR) == 0);   // bank disabled, slot untouched
        check_only_planned();
        printf("fail program: %u stores, refused %u, recovering %u\n", d.logged, d.guard.refused, d.guard.recovering);
        device_reset(0); d.bad_s2cr_readback = 1; bring_up(&r);                        // attach read-back wrong: quarantine
        CHECK(r.attach_status != 0 && d.guard.refused == 0);
        CHECK(get32(AG3_S2CR) == AG3_FAULT && get32(AG3_SMR) == AG3_SMR_VALUE);        // slot quarantined: FAULT, SMR holds the owned SID
        check_only_planned();
        printf("fail attach: %u stores, refused %u, S2CR[2] %x SMR[2] %x\n", d.logged, d.guard.refused, get32(AG3_S2CR), get32(AG3_SMR));
        device_reset(0); d.sync_timeout = 1; bring_up(&r);                             // TLB sync never completes
        CHECK(r.program_status != 0 && d.guard.refused == 0);
        check_only_planned();
        printf("fail tlb sync: %u stores, refused %u\n", d.logged, d.guard.refused);
    }
    // 4. the guard refuses anything outside the plan
    {
        struct ag3_guard g;
        const struct {unsigned bytes; uint32_t at; uint64_t v;} bad[] = {
            {4, 0x00, 0x002a0406},                 // sCR0
            {4, 0x20000, 0},                       // bank 0's SCTLR
            {4, AG3_CB + 0x1000, 0},               // bank 2's SCTLR
            {4, 0x80c, AG3_SMR_VALUE},             // SMR[3]
            {4, 0xc0c, 1}, {4, 0xc04, 1},          // S2CR[3], S2CR[1]
            {4, AG3_S2CR, 2}, {4, AG3_SMR, 0x80000006u}, {4, AG3_SMR, 0},   // slot 2 with a wrong value
            {4, AG3_CB, 0x1167}, {4, AG3_CB, 1},   // SCTLR outside the prefix position
            {8, AG3_CB + 0x620, 0x0001000000004000ull}, {4, AG3_CB + 0x618, 0},   // TLBIVAL, TLBIALL
            {4, AG3_CB + 0x610, 2},                // TLBIASID for another ASID
            {8, AG3_CB + 0x020, 0x0000000090f8cc000ull},   // TTBR0 without the ASID
            {4, 0x1804 + 4, 1}, {4, 0x1004 + 4, 0x1f300},   // CBA2R[2], CBAR[2]
            {4, 0x68, 0}, {4, 0x6c, 0},            // TLBIALLNSNH, TLBIALLH (GR0)
            {8, 0x808, AG3_SMR_VALUE},             // slot 2 SMR with the wrong width
        };
        for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
            memset(&g, 0, sizeof g);
            CHECK(!ag3_allow(&g, bad[i].bytes, bad[i].at, bad[i].v) && g.refused == 1 && g.stores == 0);
        }
        // a wrong value at a prefix position is refused; the right one then still goes through in order
        memset(&g, 0, sizeof g);
        CHECK(ag3_allow(&g, 4, AG3_CB, 0));                      // 1
        CHECK(!ag3_allow(&g, 4, 0x1804, 2) && g.next == 1);      // wrong CBA2R
        CHECK(!ag3_allow(&g, 4, AG3_CB + 0x030, 0x80803520u));   // out of order (TCR before CBA2R/CBAR/TCR2)
        CHECK(ag3_allow(&g, 4, 0x1804, 1) && ag3_allow(&g, 4, 0x1004, 0x1f300) && g.next == 3 && g.refused == 2);
        // the cap
        memset(&g, 0, sizeof g); g.recovering = 1;
        for (unsigned i = 0; i < AG3_MAX_STORES; ++i) CHECK(ag3_allow(&g, 4, AG3_CB, 0));
        CHECK(!ag3_allow(&g, 4, AG3_CB, 0));
        // TTBR0 root rules
        CHECK(!ag3_ttbr0_ok((uint64_t)1 << 48) && !ag3_ttbr0_ok(((uint64_t)1 << 48) | 0x90f8cc800ull) && !ag3_ttbr0_ok(((uint64_t)1 << 48) | (1ull << 36)) &&
              !ag3_ttbr0_ok(((uint64_t)2 << 48) | ROOT_PA) && ag3_ttbr0_ok(((uint64_t)1 << 48) | ROOT_PA));
        printf("guard: %zu out-of-plan stores refused, order/cap/ttbr0 rules hold\n", sizeof bad / sizeof *bad);
    }
    // 5. gate and verdict
    {
        struct agc_result r; memset(&r, 0, sizeof r);
        struct agc_pool p = {AGC_POOL_WORDS, 0, 0, ~0ULL};
        r.verdict = 1; r.smmu_reads = 53; r.powered = 1; r.num_smr = 24; r.id1 = AG3_ID1;
        for (unsigned i = 0; i < 24; ++i) r.s2cr[i] = AG3_FAULT;
        CHECK(ag3_gate(&r, &p) == 0);
        r.verdict = -10; CHECK(ag3_gate(&r, &p) == 1); r.verdict = 1;
        r.powered = 0; CHECK(ag3_gate(&r, &p) == 2); r.powered = 1;
        r.smr_valid = 1; CHECK(ag3_gate(&r, &p) == 3); r.smr_valid = 0;
        r.smr[2] = 0x80000005u; CHECK(ag3_gate(&r, &p) == 4); r.smr[2] = 0;
        r.s2cr[2] = 1; CHECK(ag3_gate(&r, &p) == 4); r.s2cr[2] = AG3_FAULT;
        r.id1 = 0x40000010u; CHECK(ag3_gate(&r, &p) == 5); r.id1 = AG3_ID1;
        p.words = 1; CHECK(ag3_gate(&r, &p) == 6); p.words = AGC_POOL_WORDS;
        p.pattern_bad = 1; CHECK(ag3_gate(&r, &p) == 7); p.pattern_bad = 0;
        CHECK(ag3_gate(&r, 0) == 6);
        struct ag3_guard g; memset(&g, 0, sizeof g); g.next = AG3_PREFIX;
        CHECK(ag3_verdict(&g, 0, 7, 1, 0x108, 0) == 1 && ag3_verdict(&g, 0, 7, 1, 0, 0) == 1);
        CHECK(ag3_verdict(&g, 0, 7, 1, 0x109, 0) == -17 && ag3_verdict(&g, 0, 7, 1, 0x108, 4) == -17 && ag3_verdict(&g, 0, 6, 1, 0, 0) == -17 &&
              ag3_verdict(&g, 0, 7, 0, 0, 0) == -17);
        CHECK(ag3_verdict(&g, 5, 4, 0, 0, 0) == -16);
        g.recovering = 1; CHECK(ag3_verdict(&g, 0, 7, 1, 0, 0) == -17); g.recovering = 0;
        g.next = 14; CHECK(ag3_verdict(&g, 0, 7, 1, 0, 0) == -17); g.next = AG3_PREFIX;
        g.refused = 1; CHECK(ag3_verdict(&g, 0, 7, 1, 0, 0) == -18 && ag3_verdict(&g, 3, 4, 0, 0, 0) == -18);
        // G2's four GPUCC stores are unchanged by this stage (AmethystGpuCx.h is only extended): pinned again here
        CHECK(AGC_STORES == 4 && agc_stores[0].offset == 0x9080 && agc_stores[0].value == 0x00228801 && agc_stores[1].offset == 0x9080 &&
              agc_stores[1].value == 0x00228800 && agc_stores[2].offset == 0x90bc && agc_stores[2].value == 1 && agc_stores[3].offset == 0x7000 &&
              agc_stores[3].value == 0x80000001u);
        CHECK(agc_pool_allowed(1, 4) && agc_pool_allowed(1, 5) && !agc_pool_allowed(1, 3) && !agc_pool_allowed(-10, 5) && agc_pool_allowed(1, 8) && agc_pool_allowed(1, AGC_MODE_MAX) && !agc_pool_allowed(1, AGC_MODE_MAX + 1));
        printf("gate and verdict: ok\n");
    }
    printf("PASS check-gpu-g3c\n");
    return 0;
}
