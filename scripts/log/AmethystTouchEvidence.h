// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <string.h>
#include "AmethystTouchRoute.h"

// touch stage 2a: read-only evidence around the first SMMU write (AmethystTouchLoopbackStage.cpp, check-touch-evidence.c).
// The UFS stream entry is the unique exact SMR 0x80000060; its S2CR names the context bank whose SCTLR/CBAR/CBA2R are recorded.
// The touch slot's SMR/S2CR and the global fault status/syndrome (sGFSR 0x48, sGFSYNR0 0x50) complete the record. Nothing is written.
struct AmethystSmmuEvidence {
    unsigned ufsSlot, bank;
    uint32_t ufsSmr, ufsS2cr, sctlr, cbar, cba2r, touchSmr, touchS2cr, gfsr, gfsynr0;
};
static inline int amethyst_smmu_evidence(AmethystSmmuRead read, void *context, unsigned touchSlot, unsigned aperture,
                                         struct AmethystSmmuEvidence *e) {
    memset(e, 0, sizeof *e);
    if (!read) return 0;
    const uint32_t id0 = read(context, 0x20), id1 = read(context, 0x24);
    const unsigned count = id0 & 255, banks = id1 & 255, pages = 1u << (((id1 >> 28) & 7) + 1);
    if (!count || count > 128 || !banks || banks > 128 || (pages + banks) * 4096u > aperture || touchSlot >= count) return 0;
    unsigned found = 0;
    for (unsigned i = 0; i < count; ++i)
        if (read(context, 0x800 + 4 * i) == 0x80000060u) { e->ufsSlot = i; ++found; }
    if (found != 1) return 0;
    e->ufsSmr = 0x80000060u;
    e->ufsS2cr = read(context, 0xc00 + 4 * e->ufsSlot);
    e->bank = e->ufsS2cr & 255;
    if (e->bank >= banks) return 0;
    e->sctlr = read(context, (pages + e->bank) * 4096u);
    e->cbar = read(context, 0x1000 + 4 * e->bank);
    e->cba2r = read(context, 0x1800 + 4 * e->bank);
    e->touchSmr = read(context, 0x800 + 4 * touchSlot);
    e->touchS2cr = read(context, 0xc00 + 4 * touchSlot);
    e->gfsr = read(context, 0x48);
    e->gfsynr0 = read(context, 0x50);
    return 1;
}
// The UFS route and its bank are bit-identical.
static inline int amethyst_smmu_same_ufs(const struct AmethystSmmuEvidence *a, const struct AmethystSmmuEvidence *b) {
    return a->ufsSlot == b->ufsSlot && a->ufsSmr == b->ufsSmr && a->ufsS2cr == b->ufsS2cr && a->bank == b->bank &&
           a->sctlr == b->sctlr && a->cbar == b->cbar && a->cba2r == b->cba2r;
}
// After a committed touch route: UFS unchanged, no new global fault, the touch slot holds the exact entry routed like UFS.
static inline int amethyst_smmu_commit_clean(const struct AmethystSmmuEvidence *before, const struct AmethystSmmuEvidence *after) {
    return amethyst_smmu_same_ufs(before, after) && after->gfsr == before->gfsr && after->touchSmr == 0x80000563u &&
           after->touchS2cr == before->ufsS2cr;
}
// Every byte of a retained DMA half past the first `used` must still hold its canary.
static inline int amethyst_canary_intact(const volatile uint8_t *half, unsigned used, unsigned size, uint8_t value) {
    for (unsigned i = used; i < size; ++i)
        if (half[i] != value) return 0;
    return 1;
}
