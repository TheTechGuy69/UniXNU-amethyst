// SPDX-License-Identifier: BSD-2-Clause-Patent
// touch stage 2b/3: the Goodix stage's PASS decision at its two successful exits (host test check-touch-verdict.c).
// step 8 = rails voted, boot-option echo matched, identity and IC_INFO parsed, engine idle.
//  - events poller started (stage 3): the poller keeps the engine and buffers on purpose, so step 8 alone is PASS;
//  - no poller (stage 2b): PASS needs step 8 and the buffers released back to the prepared state (released == 0).
#pragma once
static inline int amethyst_goodix_exit_pass(int step, int pollerStarted, int released) {
    if (step != 8) return 0;
    return pollerStarted ? 1 : released == 0;
}
// What the stage publishes: 1 for PASS, else -step (0 never: step starts at 1).
static inline int amethyst_goodix_verdict_value(int step, int pass) {
    return pass ? 1 : -step;
}
