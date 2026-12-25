// SPDX-License-Identifier: BSD-2-Clause-Patent
// f0-816 host test (PLAN-min-boots.md): both -816 rules on the same readings (AmethystG8bWatch.h g8bf_pair). The cases are the shapes the old logs
// had: frames brought, frames finished, the last GPU submission, presses, per second.
#include <stdio.h>
#include <string.h>
#include "AmethystG8bWatch.h"
static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s, line %d: %s\n", what, __LINE__, #c); ++fails; } } while (0)
static struct G8bFreezePair p;
static unsigned idle, pressed;
static int step(int on, unsigned t, uint64_t finished, uint64_t offers, uint32_t submitted, uint32_t presses) {
    idle = pressed = 0; return g8bf_pair(&p, on, t, finished, offers, submitted, presses, &idle, &pressed);
}
int main(void) {
    unsigned t;
    // start-up (g8d2 t=51, gr1b t=52): 5 refused frames by 31 s, none finished, 3 presses, then a normal boot
    memset(&p, 0, sizeof p); int counted = 0, other = 0;
    for (t = 0; t < 70; ++t) {const int r = step(1, t, 0, t < 31 ? t / 6 : 5, 40, t > 40 ? 3 : 0); counted += r == 1; other += r == 2;}
    CHECK(counted == 0 && p.new_at == 0, "start-up");
    CHECK(other == 1 && p.old_at >= 50 && p.old_at <= 52, "start-up: the old rule is still logged");
    for (; t < 200; ++t) CHECK(step(1, t, t, t, t, 3 + t) == 0, "start-up: normal after it");
    // ... and a real freeze after it: the new rule fires 20 s later (the old one was spent on the false alarm)
    counted = 0; for (; t < 260; ++t) if (step(1, t, 200, 200, 200, 300 + t) == 1) {++counted; CHECK(idle == 20 && pressed >= 2, "freeze after a false alarm");}
    CHECK(counted == 1 && p.new_at == 220, "freeze after a false alarm");
    // the same start-up with the switch off: as before
    memset(&p, 0, sizeof p); counted = 0;
    for (t = 0; t < 70; ++t) counted += step(0, t, 0, t < 31 ? t / 6 : 5, 40, t > 40 ? 3 : 0) == 1;
    CHECK(counted == 1, "switch off = the old rule");
    // a freeze after thousands of finished frames (a2 t=656, a3 t=350): both rules at the same second, with the switch on and off
    for (int on = 0; on < 2; ++on) {
        memset(&p, 0, sizeof p); counted = 0;
        for (t = 0; t < 400; ++t) {const unsigned v = t < 300 ? t * 10 : 3000; counted += step(on, t, v, v, v, t) == 1;}
        CHECK(counted == 1 && p.old_at == p.new_at && p.new_at == 320, "freeze: both alike");
    }
    // f0 lowers the refused frames only: a freeze is found at the same second whatever they are
    for (unsigned refused = 0; refused < 3; ++refused) {
        memset(&p, 0, sizeof p);
        for (t = 0; t < 100; ++t) {const unsigned v = t < 50 ? t : 50; (void)step(1, t, v, v + v * refused / 4, v, t);}
        CHECK(p.new_at == 70, "refused frames do not move the new rule");
    }
    // an idle screen nobody touches, and the display off: nothing; after the wake both arm again
    memset(&p, 0, sizeof p);
    for (t = 0; t < 200; ++t) CHECK(step(1, t, t < 20 ? t : 20, t < 20 ? t : 20, 20, 0) == 0, "idle");
    g8bf_pair_rest(&p); CHECK(!p.old_rule.armed && !p.new_rule.armed, "rest");
    for (; t < 300; ++t) (void)step(1, t, 20, 20, 20, t);
    CHECK(p.new_at == 220 && p.old_at == 220, "after the rest"); g8bf_pair_rest(&p); CHECK(p.new_at == 220 && p.old_at == 220, "rest keeps what fired");
    if (fails) return 1;
    printf("PASS f0-816: no alarm before the first finished frame, a later real freeze still found, both rules alike once armed, refused frames make no difference\n");
    return 0;
}
