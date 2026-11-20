// SPDX-License-Identifier: BSD-2-Clause-Patent
// Build: cc -I. check-gpu-mode.c && ./a.out   (host only; no NativeAdreno needed)
#include <stdio.h>
#include "GpuPowerMode.h"
static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)
int main(void) {
    unsigned m = 77;
    CHECK(gpb_boot_mode(0, 19, 19, &m) == GPB_MODE_OFF && m == 0);   // arg absent: GPU untouched, whatever the stale value
    CHECK(gpb_boot_mode(0, 0, 19, &m) == GPB_MODE_OFF && m == 0);
    CHECK(gpb_boot_mode(1, 0, 19, &m) == GPB_MODE_OFF && m == 0);    // explicit 0
    CHECK(gpb_boot_mode(1, 1, 19, &m) == GPB_MODE_RUN && m == 1);
    CHECK(gpb_boot_mode(1, 19, 19, &m) == GPB_MODE_RUN && m == 19);
    CHECK(gpb_boot_mode(1, 20, 19, &m) == GPB_MODE_REFUSED && m == 0);
    CHECK(gpb_boot_mode(1, 0xffffffffu, 19, &m) == GPB_MODE_REFUSED && m == 0);
    if (!failures) printf("PASS: gpu mode (absent=0, 0=off, 1..max run, >max refused)\n");
    return failures != 0;
}
