// SPDX-License-Identifier: BSD-2-Clause-Patent
// W3 thermal guard host test (AmethystGpuThermal.h + AmethystGpuG5.h revote_level): a fake sensor at 69/70/66/64 C and the edges, the vote
// failures, the 75 C hand-over to G7f-2e's rule, boots at other levels, and the guard's armed ring for exactly the armed table level.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SHENG_GMU_HOST_TEST 1
#include "ShengGmu.h"
#include "ShengGmuSource.h"
#include "ShengGmuFirmware.h"
#include "ShengGmuCommandDb.h"
#include "ShengGmuCommandDbSource.h"
#include "ShengGmuVotes.h"
#include "AdrenoFirmware.h"
#include "AmethystGpuG4e.h"
#include "AmethystGpuG4f.h"
#include "AmethystGpuG5.h"
#include "AmethystGpuG7d.h"
#include "AmethystGpuThermal.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)

// ---- the fake sensor and the fake GMU
static uint32_t raw(int deci) {return AG7D_VALID | ((uint32_t)deci & 0xfffu);}
static unsigned gVotes, gLastLevel, gFailNext;
static int vote(void *ctx, unsigned level) {(void)ctx; ++gVotes; gLastLevel = level; if (gFailNext) {gFailNext = 0; return 0;} return 1;}
static int tick(struct agt_state *t, int a, int b, int *hot) {const uint32_t r[2] = {raw(a), raw(b)}; return agt_tick(t, r, 2, ag7d_decode, vote, NULL, hot);}

// ---- the guard's queue (as check-gpu-g7f2e.c)
static uint32_t mem[3 * AG4E_QUEUE_WORDS];
static void packet(uint32_t write, uint32_t header, uint32_t a, uint32_t b, uint32_t c) {
    uint32_t *q = mem + AG4E_QUEUE_WORDS; const uint32_t w[4] = {header, a, b, c};
    for (unsigned i = 0; i < 4; ++i) q[(write - 4u + i) & (AG4E_QUEUE_WORDS - 1u)] = w[i];
    mem[6 + 11] = write;
}

int main(void) {
    struct agt_state t; int hot = 0;
    // the table indexes the guard names
    CHECK(ag4f_levels[AGT_LOW_LEVEL].khz == AGT_LOW_KHZ && ag4f_levels[AGT_TOP_LEVEL].khz == AGT_TOP_KHZ);
    // 1. the owner's sequence at 763 MHz: 69 nothing, 70 drop (WARNING), 66 hold (hysteresis), 64 back to 763
    agt_init(&t, 763000u);
    CHECK(t.on && !t.throttled);
    CHECK(tick(&t, 690, 600, &hot) == 0 && hot == 690 && gVotes == 0);
    CHECK(tick(&t, 600, 700, &hot) == AGT_DROP && hot == 700 && gVotes == 1 && gLastLevel == AGT_LOW_LEVEL && t.throttled && t.drops == 1);
    CHECK(tick(&t, 660, 640, &hot) == 0 && t.throttled && gVotes == 1);
    CHECK(tick(&t, 640, 630, &hot) == AGT_RETURN && gVotes == 2 && gLastLevel == AGT_TOP_LEVEL && !t.throttled && t.returns == 1);
    CHECK(tick(&t, 690, 690, &hot) == 0 && gVotes == 2);
    CHECK(tick(&t, 705, 100, &hot) == AGT_DROP && t.drops == 2 && gVotes == 3);   // again, as often as it gets hot
    // 2. the edges: 69.9 nothing, 65.0 stays, 64.9 returns, 74.9 stays, 75.0 hands over
    agt_init(&t, 763000u); gVotes = 0;
    CHECK(tick(&t, 699, 0, &hot) == 0 && gVotes == 0);
    CHECK(tick(&t, 700, 0, &hot) == AGT_DROP);
    CHECK(tick(&t, 650, 0, &hot) == 0 && t.throttled);
    CHECK(tick(&t, 749, 0, &hot) == 0 && t.throttled);
    CHECK(tick(&t, 649, 0, &hot) == AGT_RETURN && !t.throttled);
    CHECK(tick(&t, 700, 0, &hot) == AGT_DROP);
    CHECK(tick(&t, 0, 750, &hot) == AGT_LIMIT && t.limited && gVotes == 3);   // no vote of its own: G7f-2e's rule votes 264
    CHECK(agt_old_rule(&t));
    CHECK(tick(&t, 600, 0, &hot) == 0 && tick(&t, 800, 0, &hot) == 0 && gVotes == 3);   // done for the boot
    // 3. a failed drop closes the service and hands over; a failed return stays at 510 (no retry) but the 75 C backstop still works
    agt_init(&t, 763000u); gFailNext = 1;
    CHECK(tick(&t, 700, 0, &hot) == -AGT_DROP && t.limited && !t.throttled && t.failed_drops == 1 && agt_old_rule(&t));
    agt_init(&t, 763000u);
    CHECK(tick(&t, 710, 0, &hot) == AGT_DROP);
    gFailNext = 1;
    CHECK(tick(&t, 600, 0, &hot) == -AGT_RETURN && t.stuck && t.throttled && t.failed_returns == 1);
    const unsigned before = gVotes;
    CHECK(tick(&t, 500, 0, &hot) == 0 && gVotes == before && !agt_old_rule(&t));
    CHECK(tick(&t, 760, 0, &hot) == AGT_LIMIT && agt_old_rule(&t));
    // 4. boots at 510 and 264 MHz: the guard does nothing; G7f-2e's rule owns 70 C
    agt_init(&t, 510000u);
    CHECK(!t.on && agt_old_rule(&t) && tick(&t, 900, 900, &hot) == 0);
    agt_init(&t, 264000u);
    CHECK(!t.on && tick(&t, 700, 0, &hot) == 0);
    // 5. no valid reading: nothing (the bad-reading rule of G7d decides); one valid sensor decides alone
    agt_init(&t, 763000u);
    {const uint32_t r[2] = {700u, raw(900) & ~AG7D_VALID}; CHECK(agt_tick(&t, r, 2, ag7d_decode, vote, NULL, &hot) == 0 && hot == 0);}
    {const uint32_t r[2] = {raw(710), 0u}; CHECK(agt_tick(&t, r, 2, ag7d_decode, vote, NULL, &hot) == AGT_DROP && hot == 710);}
    {const uint32_t r[2] = {0u, raw(600)}; CHECK(agt_tick(&t, r, 2, ag7d_decode, vote, NULL, &hot) == AGT_RETURN && hot == 600);}
    {const uint32_t r[2] = {raw(0xfff), raw(300)}; CHECK(agt_tick(&t, r, 2, ag7d_decode, vote, NULL, &hot) == 0 && hot == 300);}   // -0.1 C: not plausible
    // 6. the guard: one armed ring, for exactly the armed level
    struct ag4d_guard d; struct ag4e_guard e; struct ag4f_guard f; struct ag5_guard g;
    memset(&d, 0, sizeof d); memset(&e, 0, sizeof e);
    ag4f_init(&f, &e); e.load = &d; e.queue = mem; e.hfi_iova = 0x60000000u; ag5_init(&g, &f);
    mem[0] = 0; mem[1] = 168; mem[6] = 1; mem[7] = e.hfi_iova + 4096u; mem[9] = AG4E_QUEUE_WORDS;
    f.vote_rung = 1; d.ready = 1;
    CHECK(g.revote_level == 0);                                                              // G7f-2e's default: level 1
    g.revote_armed = 1; g.revote_level = AGT_LOW_LEVEL; packet(220, 0x0060041eu, 1, 3, 2);   // 510 MHz armed and sent
    CHECK(ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.revote_rung == 1 && !d.refused);
    g.revote_armed = 1; g.revote_level = AGT_TOP_LEVEL; packet(224, 0x0070041eu, 1, 6, 5);   // 763 MHz armed and sent
    CHECK(ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.revote_rung == 2 && !d.refused);
    g.revote_armed = 1; g.revote_level = AGT_LOW_LEVEL; packet(228, 0x0080041eu, 1, 6, 5);   // 510 armed, 763 sent
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 3 && d.refused == 1); d.refused = 0;
    g.revote_armed = 1; g.revote_level = AGT_TOP_LEVEL; packet(232, 0x0090041eu, 1, 3, 2);   // 763 armed, 510 sent
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 3); d.refused = 0;
    g.revote_armed = 1; g.revote_level = AGT_LOW_LEVEL; packet(236, 0x00a0041eu, 1, 3, 5);   // 510's perf, 763's bandwidth
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 3); d.refused = 0;
    g.revote_armed = 1; g.revote_level = AG4F_LEVELS; packet(240, 0x00b0041eu, 1, 6, 5);     // no such level
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 4); d.refused = 0;
    // G8d: the raised entry (763 MHz, bw 7) passes only its own packet; row 5's packet and 510's are refused under it, and its index is no table level
    g.revote_armed = 1; g.revote_level = AG4F_RAISED; packet(244, 0x00c0041eu, 1, 6, 7);
    CHECK(ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.revote_rung == 3 && !d.refused);
    g.revote_armed = 1; g.revote_level = AG4F_RAISED; packet(248, 0x00d0041eu, 1, 6, 5);     // raised armed, row 5 sent
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 3 && d.refused == 1); d.refused = 0;
    g.revote_armed = 1; g.revote_level = AGT_TOP_LEVEL; packet(252, 0x00e0041eu, 1, 6, 7);   // row 5 armed, row 7 sent
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 3); d.refused = 0;
    g.revote_armed = 1; g.revote_level = AG4F_RAISED; packet(256, 0x00f0041eu, 1, 7, 7);     // perf 7 under the raised entry
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 3); d.refused = 0;
    g.revote_armed = 1; g.revote_level = AG4F_CLIMB + 1; packet(260, 0x0000041eu, 1, 6, 7);  // past the climb: no such level
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 4); d.refused = 0;
    CHECK(ag4f_vote_level(AG4F_RAISED) == &ag4f_raised && !ag4f_vote_level(AG4F_LEVELS) && ag4f_vote_level(AG4F_RAISED + 1) == &ag4f_climb && !ag4f_vote_level(AG4F_CLIMB + 1) &&
          ag4f_vote_level(AGT_TOP_LEVEL) == &ag4f_levels[AGT_TOP_LEVEL] && ag4f_raised.khz == AGT_TOP_KHZ);
    g.revote_armed = 1; g.revote_level = 0; packet(264, 0x0010041eu, 1, 1, 1);               // G7f-2e's vote still passes
    CHECK(ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.revote_rung == 4);
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.revote_rung == 4);             // one ring per arming
    // G8d boot 2: the 895 MHz climb passes only perf 7 + bw 7; the raised packet (perf 6) and perf 7 + bw 5 are refused under it
    d.refused = 0; g.revote_armed = 1; g.revote_level = AG4F_CLIMB; packet(268, 0x0020041eu, 1, 7, 7);
    CHECK(ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.revote_rung == 5 && !d.refused);
    g.revote_armed = 1; g.revote_level = AG4F_CLIMB; packet(272, 0x0030041eu, 1, 6, 7);
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 3); d.refused = 0;
    g.revote_armed = 1; g.revote_level = AG4F_CLIMB; packet(276, 0x0040041eu, 1, 7, 5);
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 3); d.refused = 0;
    CHECK(ag4f_climb.perf == 7u && ag4f_climb.bw == 7u && ag4f_climb.khz == 895000u && ag4f_climb.vote == 0x01400907u && ag4f_climb.dep == 0x0fffc9ffu);
    printf("PASS check-gpu-thermal: 763 MHz boot 69/70/66/64 C -> none/510/hold/763, edges 69.9/65.0/64.9/74.9/75.0, failed drop closes, failed "
           "return stays at 510, 75 C hands over to G7f-2e, 510/264 boots untouched, sensor validity, guard ring = the armed level only, G8d raised bw 7 entry (8 cases)\n");
    return 0;
}
