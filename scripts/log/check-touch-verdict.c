// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for the Goodix stage's verdict at its exits (AmethystTouchVerdict.h) and the Home gate's combination (AmethystHomeOnce.cpp,
// gate=2: verdict = 2a != 1 ? 2a : (2b != 1 ? 2b - 100 : 1)). Stage 3's bug: with the poller started the stage returned before PASS, so
// 2b stayed -8 and the gate held (3-2 log: "goodix 2b verdict=-8", "touch gate verdict=-108 -> hold").
#include <assert.h>
#include <stdio.h>
#include "AmethystTouchVerdict.h"
static int gate2(int loopback, int goodix) { return loopback != 1 ? loopback : (goodix != 1 ? goodix - 100 : 1); }
int main(void) {
    // stage 3: poller started after a full pass -> PASS, the gate presses
    assert(amethyst_goodix_exit_pass(8, 1, 0) == 1);
    assert(amethyst_goodix_exit_pass(8, 1, -5) == 1);            // released is not consulted: the poller keeps the buffers
    assert(gate2(1, amethyst_goodix_verdict_value(8, amethyst_goodix_exit_pass(8, 1, 0))) == 1);
    // the old behaviour, for the record: no PASS on that path gave -8 and gate -108
    assert(amethyst_goodix_verdict_value(8, 0) == -8 && gate2(1, -8) == -108);
    // any earlier step never passes, poller or not
    for (int step = 1; step < 8; step++) {
        assert(!amethyst_goodix_exit_pass(step, 1, 0) && !amethyst_goodix_exit_pass(step, 0, 0));
        assert(amethyst_goodix_verdict_value(step, 0) == -step && gate2(1, -step) == -step - 100);
    }
    // stage 2b (no poller): unchanged, PASS needs the buffers released
    assert(amethyst_goodix_exit_pass(8, 0, 0) == 1);
    assert(!amethyst_goodix_exit_pass(8, 0, 1) && !amethyst_goodix_exit_pass(8, 0, -1));
    // a failed 2a still wins
    assert(gate2(-17, 1) == -17 && gate2(0, 1) == 0);
    puts("PASS: goodix verdict exits (poller PASS at step 8, 2b unchanged), gate=2 combination");
    return 0;
}
