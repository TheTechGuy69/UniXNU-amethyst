// G8a host test for NativeGOPSwap.h (PLAN-gpu-G8.md 4): offer, deliver, complete, abort (client death), expiry, the 3-failure switch-off,
// double offer refused, stale/duplicate completions, a late completion after expiry, refusals while off.
// Build: cc -Wall -Wextra -Werror -fsanitize=address,undefined -I.. check-gop-swap.c && ./a.out
#include <stdio.h>
#include <string.h>
#include "NativeGOPSwap.h"
#include "NativeGOPGate.h"
static int fails;
#define CHECK(c) do { if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++fails;} } while (0)
static int disp, mem1, mem2, map1;
static NgsState fresh(void) {NgsState s; memset(&s, 0, sizeof s); s.gpu_mode = 1; s.online = 1; return s;}
int main(void) {
    NgsAction a; uint64_t seq = 0;
    // offer needs a waiting client
    NgsState s = fresh();
    CHECK(!ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 0)); CHECK(s.refused == 1);
    CHECK(ngs_deliver(&s, &seq) == NGS_NONE); CHECK(s.gpu_client == 1);   // WAIT_SWAP marks the client waiting
    // happy path
    CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 10)); CHECK(s.offers == 1);
    CHECK(!ngs_offer(&s, &disp, &mem2, 4096, 1220, 2712, 11)); CHECK(s.refused == 2);              // double offer refused
    CHECK(ngs_deliver(&s, &seq) == NGS_OK); CHECK(seq == 1);
    CHECK(ngs_deliver(&s, &seq) == NGS_NONE);                                                      // delivered once
    CHECK(ngs_attach_map(&s, 1, &map1) == NGS_OK);
    CHECK(ngs_complete(&s, 2, 0, &a) == NGS_BAD); CHECK(s.stale == 1);                             // wrong sequence
    CHECK(ngs_complete(&s, 1, 0, &a) == NGS_OK); CHECK(a.release && a.memory == &mem1 && a.map == &map1);
    CHECK(a.notify && a.display == &disp && a.status == 0); CHECK(s.completions == 1 && s.failures == 0);
    CHECK(ngs_complete(&s, 1, 0, &a) == NGS_BAD); CHECK(!a.release && !a.notify);                  // duplicate completion
    // complete before delivery is refused
    CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 20)); CHECK(ngs_complete(&s, 2, 0, &a) == NGS_BAD);
    // failure 1: the GPU copy failed
    CHECK(ngs_deliver(&s, &seq) == NGS_OK && seq == 2);
    CHECK(ngs_complete(&s, 2, 5, &a) == NGS_OK); CHECK(a.notify && a.status == 5); CHECK(s.failures == 1 && !s.disabled && !a.switched_off);
    // failure 2: expiry, then the late completion only releases
    CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 100)); CHECK(ngs_deliver(&s, &seq) == NGS_OK && seq == 3);
    CHECK(ngs_expire(&s, 3, 150, &a) == NGS_NONE);                                                 // not yet due
    CHECK(ngs_expire(&s, 2, 300, &a) == NGS_NONE);                                                 // stale timer
    CHECK(ngs_expire(&s, 3, 200, &a) == NGS_OK); CHECK(a.notify && a.status == NGS_STATUS_TIMEOUT && !a.release);
    CHECK(s.failures == 2 && s.expired == 1);
    CHECK(ngs_expire(&s, 3, 400, &a) == NGS_NONE);                                                 // expires once
    CHECK(!ngs_offer(&s, &disp, &mem2, 4096, 1220, 2712, 210));                                    // held until released
    CHECK(ngs_attach_map(&s, 3, &map1) == NGS_BAD);                                                // a map after expiry is dropped
    CHECK(ngs_complete(&s, 3, 0, &a) == NGS_OK); CHECK(a.release && !a.notify); CHECK(s.completions == 1);
    // failure 3: client death with a live swap: Aborted, presenter switched off
    CHECK(ngs_deliver(&s, &seq) == NGS_NONE);   // client waiting again
    CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 300));
    CHECK(ngs_abandon(&s, &a) == NGS_OK); CHECK(a.notify && a.status == NGS_STATUS_ABORTED && a.release);
    CHECK(s.failures == 3 && s.disabled && a.switched_off && s.abandoned == 1 && !s.gpu_client);
    // off for the boot: every offer refused (counted apart), a waiting client changes nothing
    CHECK(ngs_deliver(&s, &seq) == NGS_NONE);
    for (int i = 0; i < 5; ++i) CHECK(!ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 400 + i));
    CHECK(s.refused_off == 5); CHECK(s.offers == 4);
    // abandon with an expired swap: release only, no second notification, no extra failure
    s = fresh(); ngs_ready(&s);
    CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 0)); CHECK(ngs_expire(&s, 1, 100, &a) == NGS_OK);
    CHECK(ngs_abandon(&s, &a) == NGS_OK); CHECK(a.release && !a.notify && s.failures == 1 && s.abandoned == 0);
    CHECK(ngs_abandon(&s, &a) == NGS_NONE);
    // not in GPU mode / offline: refused
    s = fresh(); s.gpu_mode = 0; ngs_ready(&s); CHECK(!ngs_offer(&s, &disp, &mem1, 1, 1, 1, 0));
    s = fresh(); s.online = 0; ngs_ready(&s); CHECK(!ngs_offer(&s, &disp, &mem1, 1, 1, 1, 0));
    CHECK(!ngs_offer(&s, 0, &mem1, 1, 1, 1, 0));
    // the switch-off happens exactly once
    s = fresh();
    int offs = 0;
    for (int i = 0; i < 6; ++i) {ngs_ready(&s); if (ngs_offer(&s, &disp, &mem1, 1, 1, 1, 0)) {ngs_deliver(&s, &seq); ngs_complete(&s, seq, 1, &a); offs += a.switched_off;}}
    CHECK(offs == 1 && s.failed == 3 && s.disabled);
    // hand-off gate: backboardd only, exact name
    CHECK(ngg_open_allowed("backboardd", 0x4148)); CHECK(ngg_call_allowed("backboardd"));
    CHECK(!ngg_open_allowed("SpringBoard", 0x4148)); CHECK(!ngg_call_allowed("SpringBoard"));
    CHECK(!ngg_open_allowed("backboardd2", 0x4148)); CHECK(!ngg_open_allowed("backboard", 0x4148)); CHECK(!ngg_open_allowed("", 0x4148));
    CHECK(!ngg_open_allowed(0, 0x4148)); CHECK(!ngg_call_allowed(0));
    CHECK(ngg_open_allowed("SpringBoard", 0x4147)); CHECK(ngg_open_allowed("Preferences", 0));   // other types unchanged
    if (fails) {printf("check-gop-swap: %d failures\n", fails); return 1;}
    printf("PASS check-gop-swap: offer/deliver/complete, double offer, stale+duplicate completion, GPU failure, expiry + late completion, "
           "client death, 3-failure switch-off (once), refusals while off; hand-off gate (backboardd only)\n");
    return 0;
}
