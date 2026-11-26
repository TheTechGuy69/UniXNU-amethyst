// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for G5b0 (AmethystGpuG5b0.h): the read list (reads only, inside the SMMU window), the bank order, the stop on a failed read, the helpers.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG5b0.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
static unsigned reads, named, fail_at, seen_bank[40];
static int rd(void *c, uint32_t off, uint32_t *v) {(void)c; CHECK(off == 0x48 || ag5b_read_allowed(off)); if (fail_at && reads + 1 == fail_at) return 1; ++reads; *v = off == 0x48 ? 0 : off; return 0;}
static void nm(void *c, unsigned b) {(void)c; CHECK(named < 22); seen_bank[named++] = b;}
static const struct ag5b_io kIo = {0, rd, nm};
int main(void) {
    // 308 distinct aligned offsets, all inside the window; CBAR/CBA2R per bank in global space 1, the rest in the bank's own page
    unsigned n = 0;
    static uint8_t used[AG5B_WINDOW / 4];
    for (unsigned b = 0; b < AG5B_BANKS; ++b)
        for (unsigned r = 0; r < AG5B_REGS; ++r) {
            const uint32_t o = ag5b_offset(b, r);
            CHECK(!(o & 3) && o < AG5B_WINDOW && !used[o / 4]); used[o / 4] = 1; ++n;
            if (r >= 2) CHECK(o >= AG5B_CB + 0x1000u * b && o < AG5B_CB + 0x1000u * (b + 1));
        }
    CHECK(n == 308);
    // the offsets of bank 1 are G3c's own registers
    CHECK(ag5b_offset(1, 0) == 0x1004 && ag5b_offset(1, 1) == 0x1804 && ag5b_offset(1, 2) == 0x21000 && ag5b_offset(1, 5) == 0x21020 && ag5b_offset(0, 2) == 0x20000);
    CHECK(!ag5b_read_allowed(0) && !ag5b_read_allowed(0x800) && !ag5b_read_allowed(0x20008) && !ag5b_read_allowed(0x207f0) && !ag5b_read_allowed(AG5B_CB + 0x1000u * AG5B_BANKS));
    struct ag5b_survey v; memset(&v, 0, sizeof v); reads = named = fail_at = 0;
    CHECK(ag5b_run(&kIo, &v) == 0 && v.banks == 22 && reads == 310 && named == 22 && ag5b_verdict(0, &v) == 1);
    CHECK(seen_bank[0] == 0 && seen_bank[1] == 2 && seen_bank[20] == 21 && seen_bank[21] == 1);
    for (unsigned b = 0; b < 22; ++b) {unsigned c = 0; for (unsigned i = 0; i < 22; ++i) c += seen_bank[i] == b; CHECK(c == 1);}
    for (unsigned k = 1; k <= 310; k += 13) {memset(&v, 0, sizeof v); reads = named = 0; fail_at = k; CHECK(ag5b_run(&kIo, &v) == 1 && ag5b_verdict(1, &v) == -59);}
    memset(&v, 0, sizeof v); v.banks = 22; v.gfsr_after = 2; CHECK(ag5b_verdict(0, &v) == -59); v.gfsr_after = 0; v.banks = 21; CHECK(ag5b_verdict(0, &v) == -59);
    memset(&v, 0, sizeof v); v.value[0][2] = 5; v.value[7][2] = 5; v.value[1][2] = 5; CHECK(ag5b_same(&v, 0, 2) == 1 && ag5b_same(&v, 0, 3) == 20);
    printf("PASS check-gpu-g5b0: 308 read offsets (no store path), banks 0, 2..21, 1; stops on a failed read\n");
    return 0;
}
