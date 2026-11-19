// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for AmethystTouchEvidence.h (touch stage 2a): a synthetic apps-SMMU register file with amethyst's observed geometry
// (ID0 4c017e72: 128 SMRs, ID1 60000048: 72 banks after 128 pages; UFS SMR[113]=80000060, S2CR[113]=47, CB71 SCTLR 0/CBAR 10000/
// CBA2R 1). No MMIO.
#include "AmethystTouchEvidence.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define APERTURE 0xd0000u
static uint32_t *regs;
static uint32_t rd(void *context, unsigned offset) {
    (void)context;
    assert(offset % 4 == 0 && offset < APERTURE);
    return regs[offset / 4];
}
static void wr(void *context, unsigned offset, uint32_t value) {
    (void)context;
    assert(offset % 4 == 0 && offset < APERTURE);
    regs[offset / 4] = value;
}
static void reset(void) {
    memset(regs, 0, APERTURE);
    regs[0x20 / 4] = 0x4c017e72u; regs[0x24 / 4] = 0x60000048u; regs[0x28 / 4] = 0x5111u;
    regs[(0x800 + 4 * 113) / 4] = 0x80000060u; regs[(0xc00 + 4 * 113) / 4] = 0x47u;
    regs[(0x1000 + 4 * 71) / 4] = 0x10000u; regs[(0x1800 + 4 * 71) / 4] = 1u;   // SCTLR of bank 71 at (128+71)*4096 stays 0
    for (unsigned i = 0; i < 3; ++i) {   // slots 0-2 hold other masters' streams on the phone (the planner picked slot 3 in 1d)
        regs[(0x800 + 4 * i) / 4] = 0x80000100u + 0x100u * i; regs[(0xc00 + 4 * i) / 4] = 10u + i;
    }
}
int main(void) {
    regs = calloc(1, APERTURE);
    assert(regs);
    struct AmethystSmmuEvidence before, after;
    // The observed state: UFS entry found, touch slot 3 free.
    reset();
    assert(amethyst_smmu_evidence(rd, 0, 3, APERTURE, &before));
    assert(before.ufsSlot == 113 && before.bank == 71 && before.ufsS2cr == 0x47 && before.sctlr == 0 && before.cbar == 0x10000 &&
           before.cba2r == 1 && before.touchSmr == 0 && before.gfsr == 0);
    // The real planner and commit on the same file: slot 3, bank 71; only S2CR[3] and SMR[3] change; the evidence calls it clean.
    struct AmethystTouchRoute plan = amethyst_touch_route(rd, 0, 0x8ccf0c000ull, 8192);
    assert(plan.valid && plan.slot == 3 && plan.bank == 71 && !plan.reuse);
    uint32_t *copy = malloc(APERTURE);
    assert(copy);
    memcpy(copy, regs, APERTURE);
    assert(amethyst_touch_route_commit(rd, wr, 0, &plan, 0x8ccf0c000ull, 8192) == 0);
    unsigned changed = 0;
    for (unsigned i = 0; i < APERTURE / 4; ++i)
        if (copy[i] != regs[i]) { ++changed; assert(i * 4 == 0x80c || i * 4 == 0xc0c); }
    assert(changed == 2 && regs[0x80c / 4] == 0x80000563u && regs[0xc0c / 4] == 0x47u);
    assert(amethyst_smmu_evidence(rd, 0, 3, APERTURE, &after) && amethyst_smmu_commit_clean(&before, &after));
    // Any change to the UFS entry, its bank or the global fault status is caught.
    const unsigned guarded[] = {0x800 + 4 * 113, 0xc00 + 4 * 113, (128 + 71) * 4096, 0x1000 + 4 * 71, 0x1800 + 4 * 71, 0x48};
    for (unsigned k = 0; k < sizeof guarded / sizeof guarded[0]; ++k) {
        regs[guarded[k] / 4] ^= 0x1000u;
        struct AmethystSmmuEvidence bad;
        if (amethyst_smmu_evidence(rd, 0, 3, APERTURE, &bad)) assert(!amethyst_smmu_commit_clean(&before, &bad));
        regs[guarded[k] / 4] ^= 0x1000u;
    }
    // A touch entry that is not the exact one, or not routed like UFS, is not clean.
    regs[0x80c / 4] = 0x80010563u; assert(amethyst_smmu_evidence(rd, 0, 3, APERTURE, &after) && !amethyst_smmu_commit_clean(&before, &after));
    regs[0x80c / 4] = 0x80000563u; regs[0xc0c / 4] = 0x46u;
    assert(amethyst_smmu_evidence(rd, 0, 3, APERTURE, &after) && !amethyst_smmu_commit_clean(&before, &after));
    // Two exact UFS entries, or none, make the evidence unreadable.
    reset(); regs[(0x800 + 4 * 5) / 4] = 0x80000060u; assert(!amethyst_smmu_evidence(rd, 0, 3, APERTURE, &before));
    reset(); regs[(0x800 + 4 * 113) / 4] = 0; assert(!amethyst_smmu_evidence(rd, 0, 3, APERTURE, &before));
    // Geometry outside the aperture or a touch slot past the table is refused.
    reset(); assert(!amethyst_smmu_evidence(rd, 0, 128, APERTURE, &before));
    reset(); assert(!amethyst_smmu_evidence(rd, 0, 3, 0xc0000u, &before));
    // Canaries.
    uint8_t half[4096];
    memset(half, 0xa5, sizeof half); memcpy(half, "0123456789abcdef", 16);
    assert(amethyst_canary_intact(half, 16, sizeof half, 0xa5));
    half[4095] = 0; assert(!amethyst_canary_intact(half, 16, sizeof half, 0xa5));
    half[4095] = 0xa5; half[16] = 0x5a; assert(!amethyst_canary_intact(half, 16, sizeof half, 0xa5));
    free(copy); free(regs);
    puts("PASS: SMMU evidence (UFS entry, bank, touch slot, GFSR), commit touches only S2CR[3]/SMR[3], canaries");
    return 0;
}
