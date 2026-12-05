// G7f-2e (PLAN-gpu-G7f.md sections 46-47): host test of the guard's level-1 re-vote rule (AmethystGpuG5.h ag5_allow / ag5_check_revote).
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
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
static uint32_t mem[3 * AG4E_QUEUE_WORDS];
static void packet(uint32_t write, uint32_t header, uint32_t a, uint32_t b, uint32_t c) {
    uint32_t *q = mem + AG4E_QUEUE_WORDS; const uint32_t w[4] = {header, a, b, c};
    for (unsigned i = 0; i < 4; ++i) q[(write - 4u + i) & (AG4E_QUEUE_WORDS - 1u)] = w[i];
    mem[6 + 11] = write;
}
int main(void) {
    struct ag4d_guard d; struct ag4e_guard e; struct ag4f_guard f; struct ag5_guard g;
    memset(&d, 0, sizeof d); memset(&e, 0, sizeof e);
    ag4f_init(&f, &e); e.load = &d; e.queue = mem; e.hfi_iova = 0x60000000u; ag5_init(&g, &f);
    mem[0] = 0; mem[1] = 168; mem[6] = 1; mem[7] = e.hfi_iova + 4096u; mem[9] = AG4E_QUEUE_WORDS;
    f.vote_rung = 1; d.ready = 1;   // after G4f's vote
    const uint32_t seq6 = 0x0060041eu;
    packet(220, seq6, 1, 1, 1);
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && d.refused == 1);   // not armed: G4f's guard refuses a second vote ring
    d.refused = 0;
    g.revote_armed = 1;
    CHECK(ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.revote_rung == 1 && !g.revote_armed && !d.refused);
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.revote_rung == 1);   // one ring per arming
    d.refused = 0;
    g.revote_armed = 1; packet(224, 0x0070041eu, 1, 3, 2);                           // level 3: refused
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 3 && !g.revote_armed && d.refused == 1);
    d.refused = 0;
    g.revote_armed = 1; packet(226, 0x00d0041eu, 1, 3, 1);                           // performance level 3, bandwidth 1
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 3); d.refused = 0;
    g.revote_armed = 1; packet(228, 0x0080041fu, 1, 1, 1);                           // another message id
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 3); d.refused = 0;
    g.revote_armed = 1; packet(232, 0x0090051eu, 1, 1, 1);                           // 5 words
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 3); d.refused = 0;
    g.revote_armed = 1; packet(236, 0x00a0041eu, 0, 1, 1);                           // no ack requested
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 3); d.refused = 0;
    g.revote_armed = 1; packet(240, 0x00b0041eu, 1, 1, 2);                           // bandwidth 2
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 3); d.refused = 0;
    g.revote_armed = 1; packet(2, 0x00c0041eu, 1, 1, 1);                             // wraps: words 1022, 1023, 0, 1
    CHECK(ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.revote_rung == 2);
    g.revote_armed = 1; mem[6 + 11] = AG4E_QUEUE_WORDS;                              // write index out of range
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 2); d.refused = 0;
    g.revote_armed = 1; packet(220, seq6, 1, 1, 1); mem[9] = 512;                    // queue header changed
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 1) && g.bad_revote == 1); d.refused = 0; mem[9] = AG4E_QUEUE_WORDS;
    g.revote_armed = 1;                                                              // armed: any other store is not the rule's
    CHECK(!ag5_allow(&g, AG4D_WIN_GMU, AG4E_DOORBELL, 2) && g.revote_armed == 1); d.refused = 0;
    CHECK(!ag5_allow(&g, AG4D_WIN_GPU, AG4E_DOORBELL, 1) && g.revote_armed == 1); d.refused = 0;
    printf("PASS check-gpu-g7f2e: the level-1 re-vote rule (armed once, packet id 30/4 words, ack 1, perf 1, bw 1, wrap-safe; 14 cases)\n");
    return 0;
}
