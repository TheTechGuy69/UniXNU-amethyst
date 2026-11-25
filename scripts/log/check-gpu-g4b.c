// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for G4b (AmethystGpuG4b.h): the real gpb_gmu_clocks_on (GpuPowerBoard.h) against a software GPUCC/GCC with the register values the
// G4a log read on this phone (PLL0 mode 0x100 off, RCGs cmd 0 cfg 0x100000, critical branches 1,0,0,3,1,1,1, GPLL0 vote 0x0060257f, ahb 0), every
// store passing ag4b_allow exactly as in the probe. Proves:
//   1 the V39-state run is the 29 stores V40 did, in the planned order, 0 refused, the same sequence an unguarded run makes; all-critical-disabled = 34;
//   2 PLL0 already running skips the PLL block (12 stores), still in plan order;
//   3 timeouts (PLL lock, RCG root, RCG update) stop the sequence with no further store and no recovery store (the owner's "leave"), waits bounded
//     (lock <= 1500 polls, RCG <= 500 + 500), precondition refusals (CX off, RCG ROOT_OFF, snapshot missing) store nothing, a read error stops it;
//   4 the guard refuses everything outside the plan: GX_GDSCR, CX GDSCR, SMMU/other GPUCC and GCC offsets, other windows (SMMU, GPU, GMU, RSCC),
//     wrong values, RMW without a read, out of order, mandatory skips, repeats, over the cap, misaligned/out of range;
//   5 the verdict function.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG4b.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
struct sim {
    uint32_t reg[3][0x9800 / 4];
    struct ag4b_guard guard; int guarded;
    struct {unsigned w; uint32_t off, value;} log[64]; unsigned nlog;
    unsigned lock_after, lock_reads, update_after, update_reads;   // PLL lock after N MODE reads once RUN; UPDATE clears after N cmd reads
    int never_lock, never_update, root_off_after_snapshot, snapshot_done, fail_read_at, reads; uint32_t fail_read_off;
    unsigned delay_total, root_stuck_reads;
};
static uint32_t *R(struct sim *s, unsigned w, uint32_t off) {return &s->reg[w][off / 4];}
static void sim_reset(struct sim *s) {
    memset(s, 0, sizeof *s);
    *R(s, 1, 0) = 0x0060257fu;
    *R(s, 2, 0x0) = 0x100; *R(s, 2, 0x18) = 1;
    *R(s, 2, 0x9318) = 0; *R(s, 2, 0x931c) = 0x100000; *R(s, 2, 0x93ec) = 0; *R(s, 2, 0x93f0) = 0x100000; *R(s, 2, 0x942c) = 1;
    *R(s, 2, 0x9474) = 0; *R(s, 2, 0x9478) = 0x100505;
    const uint32_t br[6][2] = {{0x90d4, 0x2001}, {0x90e4, 1}, {0x90bc, 0}, {0x90e8, 1}, {0x93e8, 0}, {0x90f4, 0}};
    for (unsigned i = 0; i < 6; ++i) *R(s, 2, br[i][0]) = br[i][1];
    const uint32_t cr[7][2] = {{0x93a4, 1}, {0x9008, 0}, {0x9010, 0}, {0x9064, 0x80000001u}, {0x93a8, 1}, {0x9004, 1}, {0x90cc, 1}};
    for (unsigned i = 0; i < 7; ++i) *R(s, 2, cr[i][0]) = cr[i][1];
    *R(s, 0, 0x15c) = 0x00300003; *R(s, 0, 0x10) = 3;
    s->lock_after = 2; s->update_after = 1; s->fail_read_at = -1;
}
static int rd(void *c, unsigned w, uint32_t off, uint32_t *out) {
    struct sim *s = c;
    CHECK(w < 3 && !(off & 3) && off <= ag4b_window_bytes[w] - 4);
    if (s->fail_read_at >= 0 && (int)s->reads++ == s->fail_read_at) return -1;
    if (s->fail_read_off && s->snapshot_done && w == 2 && off == s->fail_read_off) return -1;
    uint32_t v = *R(s, w, off);
    if (w == 2 && off == 0x0 && (*R(s, 2, 0x4) & 1) && !s->never_lock) {   // PLL0 RUN: lock after N reads
        if (++s->lock_reads >= s->lock_after) v |= 0x80000000u;
    }
    if (w == 2 && (off == 0x93ec || off == 0x9318)) {
        if ((v & 1) && !s->never_update && ++s->update_reads >= s->update_after) {v &= ~1u; *R(s, 2, off) = v;}   // UPDATE self-clears
        if (s->root_off_after_snapshot && s->snapshot_done && (v & 2)) v |= 0x80000000u;                            // root never turns on
        if (s->root_off_after_snapshot && s->snapshot_done) v |= 0x80000000u;
    }
    if (s->guarded) ag4b_note_read(&s->guard, w, off, v);
    *out = v;
    return 0;
}
static int wr(void *c, unsigned w, uint32_t off, uint32_t v) {
    struct sim *s = c;
    if (s->guarded && !ag4b_allow(&s->guard, w, off, v)) return -1;
    CHECK(s->nlog < 64);
    s->log[s->nlog].w = w; s->log[s->nlog].off = off; s->log[s->nlog].value = v; ++s->nlog;
    *R(s, w, off) = v;
    if (w == 2 && (off == 0x93ec || off == 0x9318) && !(v & 1)) s->update_reads = 0;
    return 0;
}
static void delay(void *c, unsigned us) {((struct sim *)c)->delay_total += us;}
static void run(struct sim *s, int guarded, int cx_on, struct gpb_gmu_clock_on *o, struct gpb_gmu_clocks *k) {
    s->guarded = guarded;
    struct gpb_io io = {s, rd, wr, 0, delay};
    struct gpb_result r; memset(&r, 0, sizeof r); r.cc = GPB_DONE; r.cfg_ahb_after = 1; r.cx_gdscr = cx_on ? 0xf8228800u : 0; r.cx_hwctrl = cx_on ? 0x80000202u : 0;
    gpb_read_gmu_clocks(&io, &r, k);
    s->snapshot_done = 1;
    gpb_gmu_clocks_on(&io, &r, k, o);
}
static const struct {unsigned w; uint32_t off;} expect_v39[29] = {
    {1,0x0}, {2,0x9008}, {2,0x9010},
    {2,0x10},{2,0x14},{2,0x20},{2,0x24},{2,0x28},{2,0x18},{2,0x1c},{2,0x30},{2,0x34},{2,0x38},{2,0x0},{2,0x4},{2,0x0},
    {2,0x0},{2,0x4},{2,0x18},{2,0x0},
    {2,0x93ec},{2,0x93f0},{2,0x93ec},{2,0x93ec},
    {2,0x9318},{2,0x931c},{2,0x9318},{2,0x9318},
    {2,0x90bc}};
int main(void) {
    struct sim s; struct gpb_gmu_clock_on o; struct gpb_gmu_clocks k;
    // 1: V39 state, guarded and unguarded
    sim_reset(&s); run(&s, 1, 1, &o, &k);
    CHECK(o.step == 8 && !o.failed && o.writes == 29 && s.guard.stores == 29 && s.guard.refused == 0 && s.nlog == 29 && !o.pll_was_running);
    for (unsigned i = 0; i < 29; ++i) CHECK(s.log[i].w == expect_v39[i].w && s.log[i].off == expect_v39[i].off);
    CHECK(s.log[0].value == 0x0061a57fu && s.log[1].value == 1 && s.log[2].value == 1);
    static const uint32_t cfgv[10][2] = {{0x10,0x44440024u},{0x14,0x7555},{0x20,0x20485699u},{0x24,0x00182261u},{0x28,0x82aa299cu},{0x18,0x400},{0x1c,5},{0x30,3},{0x34,0x9000},{0x38,0x34}};
    for (unsigned i = 0; i < 10; ++i) CHECK(s.log[3 + i].off == cfgv[i][0] && s.log[3 + i].value == cfgv[i][1]);
    CHECK(s.log[14].value == 0 && s.log[17].value == 1);                          // OPMODE standby then run
    CHECK((s.log[21].value & AG4B_RCG_MASK) == 0x505 && (s.log[25].value & AG4B_RCG_MASK) == 0x201 && s.log[28].value == 1);
    CHECK(o.lock_polls == 1 && o.hub_root_polls == 0 && o.gmu_root_polls == 0);
    CHECK(ag4b_verdict(&s.guard, &o) == 1);
    struct sim u; sim_reset(&u); struct gpb_gmu_clock_on ou; struct gpb_gmu_clocks ku; run(&u, 0, 1, &ou, &ku);
    CHECK(u.nlog == s.nlog && ou.writes == 29);
    for (unsigned i = 0; i < u.nlog; ++i) CHECK(u.log[i].w == s.log[i].w && u.log[i].off == s.log[i].off && u.log[i].value == s.log[i].value);
    // all seven critical branches disabled: 34 stores
    sim_reset(&s); for (unsigned i = 0; i < 7; ++i) *R(&s, 2, ag4b_plan[1 + i].offset) = 0;
    run(&s, 1, 1, &o, &k); CHECK(o.writes == 34 && s.guard.stores == 34 && s.guard.refused == 0 && ag4b_verdict(&s.guard, &o) == 1);
    // 2: PLL0 already running (MODE OUTCTRL, OPMODE RUN) skips the PLL block
    sim_reset(&s); *R(&s, 2, 0x0) = 0x80000105u; *R(&s, 2, 0x4) = 1;
    run(&s, 1, 1, &o, &k); CHECK(o.pll_was_running && o.writes == 1 + 2 + 4 + 4 + 1 && s.guard.refused == 0 && o.step == 8 && !o.failed);
    // 3: timeouts leave the state, no recovery store
    sim_reset(&s); s.never_lock = 1; run(&s, 1, 1, &o, &k);
    CHECK(o.failed == 2 && o.lock_polls == 1500 && s.guard.stores == 18 && s.guard.refused == 0 && s.nlog == 18 && s.log[17].off == 0x4 && s.log[17].value == 1);
    CHECK(s.delay_total <= 1500 + 20 && ag4b_verdict(&s.guard, &o) == -36);
    sim_reset(&s); s.root_off_after_snapshot = 1; run(&s, 1, 1, &o, &k);
    CHECK(o.failed == 2 && o.hub_root_polls == 500 && s.guard.refused == 0 && s.log[s.nlog - 1].off == 0x93ec && ag4b_verdict(&s.guard, &o) == -36);
    CHECK(s.delay_total <= 500 + 20);
    sim_reset(&s); s.never_update = 1; run(&s, 1, 1, &o, &k);
    CHECK(o.failed == 2 && o.hub_polls == 500 && s.guard.refused == 0 && s.log[s.nlog - 1].off == 0x93ec && (s.log[s.nlog - 1].value & 1) && (s.log[s.nlog - 1].value & 2));
    CHECK(s.delay_total <= 500 + 20);   // ROOT_EN stays set (as Linux leaves it); no store clears it
    sim_reset(&s); run(&s, 1, 0, &o, &k); CHECK(o.failed == 1 && s.nlog == 0 && ag4b_verdict(&s.guard, &o) == -30);   // CX off
    sim_reset(&s); *R(&s, 2, 0x93ec) = 0x80000000u; run(&s, 1, 1, &o, &k); CHECK(o.failed == 1 && s.nlog == 0);       // hub RCG ROOT_OFF at snapshot
    sim_reset(&s); *R(&s, 2, 0x9318) = 0x80000000u; run(&s, 1, 1, &o, &k); CHECK(o.failed == 1 && s.nlog == 0);
    sim_reset(&s); *R(&s, 2, 0x18) = 1u << 25; run(&s, 1, 1, &o, &k); CHECK(o.failed == 1 && s.guard.stores <= 3 && s.guard.refused == 0);   // FSM-voted PLL: refused before any PLL write
    sim_reset(&s); s.fail_read_off = 0x93f0; run(&s, 1, 1, &o, &k);                                                  // a read error in the hub RCG sequence
    CHECK(o.failed == 3 && s.guard.refused == 0 && s.log[s.nlog - 1].off == 0x93ec && ag4b_verdict(&s.guard, &o) == -37);
    // 4: guard refusals
    {
        struct ag4b_guard g;
        const struct {unsigned w; uint32_t off, v;} bad[] = {
            {2, 0x905c, 0x1}, {2, 0x905c, 0x0}, {2, 0x9080, 0x228800}, {2, 0x9094, 0}, {2, 0x7000, 0x80000001u}, {2, 0x90d4, 1}, {2, 0x942c, 3}, {2, 0x9474, 0},
            {2, 0x9478, 0}, {2, 0x90f4, 1}, {2, 0x90e8, 1}, {2, 0x93e8, 1},        // GX GDSCR, CX GDSCR/hwctrl, smmu vote, other branches and dividers
            {0, 0x4, 1}, {0, 0x15c, 1}, {1, 0x4, 1}, {1, 0x8, 0x18000},            // GCC GPU page, other vote offsets
            {3, 0x0, 0}, {3, 0x1004, 1}, {4, 0x0, 0}, {5, 0x47000, 0}, {6, 0x404, 0}, {7, 0, 0},   // SMMU, GPU, GMU, RSCC, CX_MISC and beyond
            {2, 0x9800, 0}, {2, 0x9802, 0}, {2, 0xfffc, 0},                        // outside / misaligned
            {2, 0x10, 0x44440025u}, {2, 0x93a4, 1}};                               // first entry is mandatory: nothing but the vote word may go first
        for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {memset(&g, 0, sizeof g); CHECK(!ag4b_allow(&g, bad[i].w, bad[i].off, bad[i].v) && g.refused == 1 && g.stores == 0);}
        // vote word: only read|0x18000
        memset(&g, 0, sizeof g);
        CHECK(!ag4b_allow(&g, 1, 0, 0x0061a57fu));                         // no prior read: refused
        ag4b_note_read(&g, 1, 0, 0x0060257fu);
        CHECK(!ag4b_allow(&g, 1, 0, 0x0060257fu | 0x8000u) && !ag4b_allow(&g, 1, 0, 0xffffffffu) && !ag4b_allow(&g, 1, 0, 0x0));
        CHECK(ag4b_allow(&g, 1, 0, 0x0061a57fu) && g.stores == 1 && g.next == 1);
        CHECK(!ag4b_allow(&g, 1, 0, 0x0061a57fu));                         // no repeat
        // order and mandatory skips
        ag4b_note_read(&g, 2, 0x93f0, 0x100000); ag4b_note_read(&g, 2, 0x93ec, 0); ag4b_note_read(&g, 2, 0x9318, 0); ag4b_note_read(&g, 2, 0x931c, 0x100000);
        CHECK(!ag4b_allow(&g, 2, 0x93f0, 0x100505));                       // before 0x93ec |= 2
        CHECK(!ag4b_allow(&g, 2, 0x9318, 2));                              // GMU RCG before the hub RCG
        CHECK(ag4b_allow(&g, 2, 0x93ec, 2));                               // optional entries before it (critical branches, PLL block) are skippable
        CHECK(!ag4b_allow(&g, 2, 0x93f0, 0x100505) && ag4b_allow(&g, 2, 0x93f0, 0x505));   // (0x100000 & ~mask) | 0x505, the cfg bits outside the mask are cleared
        // constants
        memset(&g, 0, sizeof g); ag4b_note_read(&g, 1, 0, 0x0060257fu); CHECK(ag4b_allow(&g, 1, 0, 0x0061a57fu));
        CHECK(!ag4b_allow(&g, 2, 0x10, 0x44440024u + 1) && ag4b_allow(&g, 2, 0x10, 0x44440024u) && !ag4b_allow(&g, 2, 0x10, 0x44440024u));
        // cap
        memset(&g, 0, sizeof g); g.stores = AG4B_MAX_STORES; CHECK(!ag4b_allow(&g, 1, 0, 0x0061a57fu));
        printf("guard: %zu out-of-plan stores refused; vote word, order, mandatory skips, repeats, constants, cap hold\n", sizeof bad / sizeof *bad);
    }
    // 5: verdict
    {
        struct ag4b_guard g; memset(&g, 0, sizeof g); struct gpb_gmu_clock_on v; memset(&v, 0, sizeof v);
        v.step = 8; v.vote = 0x0061a57fu; v.pll0_mode = 0xe0000005u; v.pll0_opmode = 1; v.hub_cfg = 0x505; v.gmu_cfg = 0x201; v.writes = g.stores = 29;
        CHECK(ag4b_verdict(&g, &v) == 1);
        struct gpb_gmu_clock_on w;
        w = v; w.failed = 1; CHECK(ag4b_verdict(&g, &w) == -30);
        w = v; w.failed = 2; CHECK(ag4b_verdict(&g, &w) == -36);
        w = v; w.failed = 3; CHECK(ag4b_verdict(&g, &w) == -37);
        w = v; w.step = 5; CHECK(ag4b_verdict(&g, &w) == -39);
        w = v; w.vote = 0x00608000u; CHECK(ag4b_verdict(&g, &w) == -39);
        w = v; w.pll0_mode = 0x00000105u; CHECK(ag4b_verdict(&g, &w) == -39);
        w = v; w.hub_cfg = 0x100505u | 0x1; CHECK(ag4b_verdict(&g, &w) == -39);
        w = v; w.gmu_cfg = 0x202; CHECK(ag4b_verdict(&g, &w) == -39);
        w = v; w.hub_cmd = 2; CHECK(ag4b_verdict(&g, &w) == -39);
        w = v; w.writes = 28; CHECK(ag4b_verdict(&g, &w) == -39);
        g.refused = 1; CHECK(ag4b_verdict(&g, &v) == -38);
    }
    printf("g4b: V39-state run = the 29 stores V40 did (34 with all critical branches off), identical with and without the guard; leave-on-timeout, bounded waits, guard refusals, verdict\n");
    printf("PASS check-gpu-g4b\n");
    return 0;
}
