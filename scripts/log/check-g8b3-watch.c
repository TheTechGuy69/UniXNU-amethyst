// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8b-3 (PLAN-gpu-G8.md §13.11): host test of AmethystG8bWatch.h's G8b-3 helpers: the "g8b far" fault-bit filter (G8b-2's latched FSR 0x400
// is no fault) and the lost-device line (-810). Built by build-gpu-g8b3.py.
#include <stdio.h>
#include "AmethystG8bWatch.h"
static int fails;
#define CHECK(c) do {if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++fails;}} while (0)
int main(void) {
    CHECK(!g8b_far_fault(0));
    CHECK(!g8b_far_fault(0x400));                 // the G8b-2 boot's latched value
    CHECK(!g8b_far_fault(0x1));                   // bit 0 is no fault bit
    CHECK(!g8b_far_fault(0x3ffffe00u & ~0x0u));   // bits 9-29: none
    for (unsigned bit = 1; bit <= 8; ++bit) CHECK(g8b_far_fault(1u << bit));   // TF AFF PF EF TLBMCF TLBLKF ASF UUT
    CHECK(g8b_far_fault(1u << 30) && g8b_far_fault(1u << 31));                // SS, MULTI
    CHECK(g8b_far_fault(0x402));                  // a translation fault beside the latched bit
    CHECK(g8b_text_lost("problem commandBuffer refu~ command buffer: DeviceLost"));
    CHECK(g8b_text_lost("VK_ERROR_DEVICE_LOST"));
    CHECK(g8b_text_lost("DeviceLost"));
    CHECK(!g8b_text_lost("no-device device: Vulkan(VkResultCode(-3))"));
    CHECK(!g8b_text_lost("DeviceLos"));
    CHECK(!g8b_text_lost("Device Lost"));
    CHECK(!g8b_text_lost(""));
    CHECK(g8b_has("abcabd", "abd") && !g8b_has("abcab", "abd") && g8b_has("x", ""));
#ifdef G8BS_SILENT_MS
    // G8b-5: a silent process (calls stopped 5 s while pressed) gets one dump per silence, 3 per boot
    {
        struct G8bSilent z = {0};
        CHECK(!g8bs_step(&z, 0, 0, 100000, 9));             // never called: nothing
        CHECK(!g8bs_step(&z, 10, 1000, 1000, 0));           // calls moved
        CHECK(!g8bs_step(&z, 10, 1000, 5999, 1));           // 4999 ms: not yet
        CHECK(!g8bs_step(&z, 10, 1000, 6000, 0));           // 5 s but no press since
        CHECK(g8bs_step(&z, 10, 1000, 6000, 1));            // 5 s and a press: dump
        CHECK(!g8bs_step(&z, 10, 1000, 9000, 2));           // once per silence
        CHECK(!g8bs_step(&z, 11, 9500, 9500, 2));           // it called again
        CHECK(g8bs_step(&z, 11, 9500, 14500, 3));
        CHECK(!g8bs_step(&z, 12, 15000, 15000, 3));
        CHECK(g8bs_step(&z, 12, 15000, 20000, 4));          // the third
        CHECK(!g8bs_step(&z, 13, 21000, 21000, 4));
        CHECK(!g8bs_step(&z, 13, 21000, 30000, 5));         // budget spent
        CHECK(z.dumps == 3);
    }
#endif
    if (fails) return 1;
    printf("PASS check-g8b3-watch\n");
    return 0;
}
