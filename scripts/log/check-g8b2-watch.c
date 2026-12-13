// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8b-2: host test of AmethystG8bWatch.h (the -816 UI-frozen rule and the stable plugin text lines). Built by build-gpu-g8b2.py (and its mutants).
#include <stdio.h>
#include <string.h>
#include "AmethystG8bWatch.h"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)
static struct G8bFreeze f;
static unsigned idle, pressed;
static int step(unsigned t, uint64_t offers, uint32_t submitted, uint32_t presses) {idle = pressed = 0; return g8bf_step(&f, t, offers, submitted, presses, &idle, &pressed);}
int main(void) {
    // not armed before the first offer: a boot without offers never fires
    memset(&f, 0, sizeof f);
    for (unsigned t = 0; t < 60; ++t) CHECK(step(t, 0, 5, t) == 0);
    // armed; the G8b-1 shape: offers and submissions stop at t=100, presses at 110 and 115, fires at 120 (20 s), once
    memset(&f, 0, sizeof f);
    unsigned t = 0;
    for (; t <= 100; ++t) CHECK(step(t, t + 1, t * 2, 0) == 0);
    int fired = 0;
    for (; t < 200; ++t) {
        const uint32_t presses = t >= 115 ? 2 : t >= 110 ? 1 : 0;
        const int r = step(t, 101, 200, presses);
        if (r) {CHECK(t == 120 && idle == 20 && pressed == 2); ++fired;}
    }
    CHECK(fired == 1);
    // an idle UI nobody touches: no fire; one press is not enough
    memset(&f, 0, sizeof f);
    for (t = 0; t <= 10; ++t) step(t, t + 1, t, 0);
    for (; t < 300; ++t) CHECK(step(t, 11, 10, t >= 50 ? 1 : 0) == 0);
    // presses before the stop do not count
    memset(&f, 0, sizeof f);
    for (t = 0; t <= 10; ++t) step(t, t + 1, t, t >= 5 ? 3 : 0);
    for (; t < 100; ++t) CHECK(step(t, 11, 10, 3) == 0);
    // GPU submissions alone keep it from firing (the display offers nothing on a static screen while the GPU works), and so do offers alone
    memset(&f, 0, sizeof f);
    for (t = 0; t <= 10; ++t) step(t, t + 1, t, 0);
    for (; t < 100; ++t) CHECK(step(t, 11, t, t) == 0);
    memset(&f, 0, sizeof f);
    for (t = 0; t <= 10; ++t) step(t, t + 1, t, 0);
    for (; t < 100; ++t) CHECK(step(t, t + 1, 10, t) == 0);
    // 19 s is not enough; at 20 s with presses it fires; a later freeze does not fire again
    memset(&f, 0, sizeof f);
    for (t = 0; t <= 10; ++t) step(t, t + 1, t, 0);
    for (; t < 30; ++t) CHECK(step(t, 11, 10, t >= 12 ? 4 : 0) == 0);   // 10..29: 19 s idle
    CHECK(step(30, 11, 10, 4) == 1 && idle == 20 && pressed == 4);
    for (t = 31; t < 40; ++t) step(t, t, t, 4);
    for (; t < 100; ++t) CHECK(step(t, 40, 40, t) == 0);
    // many presses: the ring keeps the newest 16, all after the stop
    memset(&f, 0, sizeof f);
    for (t = 0; t <= 10; ++t) step(t, t + 1, t, 0);
    {int r = 0; for (; t <= 30 && !r; ++t) r = step(t, 11, 10, (t - 10) * 3); CHECK(r == 1 && pressed == G8BF_RING);}

    // a counter that goes backwards (reset) adds at most a ring's worth, at once
    memset(&f, 0, sizeof f);
    for (t = 0; t <= 10; ++t) step(t, t + 1, t, 100);
    CHECK(step(11, 11, 10, 5) == 0 && f.press_n == G8BF_RING);

    // text lines
    struct G8bText x; memset(&x, 0, sizeof x);
    CHECK(g8bt_step(&x, "PUB fmt") == 0);          // first read: not yet stable
    CHECK(g8bt_step(&x, "PUB fmt") == 1);          // stable: printed
    CHECK(g8bt_step(&x, "PUB fmt") == 0);          // unchanged: not again
    CHECK(g8bt_step(&x, "BT0 Q1") == 0);           // half-written
    CHECK(g8bt_step(&x, "BT0 Q12") == 0);
    CHECK(g8bt_step(&x, "BT0 Q12") == 1 && !strcmp(x.shown, "BT0 Q12"));
    CHECK(g8bt_step(&x, "") == 0 && g8bt_step(&x, "") == 0);   // an empty line never
    CHECK(g8bt_step(&x, "BT0 Q12") == 0);          // back to the shown line: not again
    char longer[100]; memset(longer, 'a', 99); longer[99] = 0;
    CHECK(g8bt_step(&x, longer) == 0 && g8bt_step(&x, longer) == 1 && strlen(x.shown) == 63);
    if (fails) {printf("check-g8b2-watch: %d FAIL\n", fails); return 1;}
    printf("PASS check-g8b2-watch: -816 after 20 s without offers or submissions with >= 2 presses since (armed by the first offer, once), "
           "idle/one press/presses before/GPU-only/offers-only never; text lines printed once stable, once each\n");
    return 0;
}
