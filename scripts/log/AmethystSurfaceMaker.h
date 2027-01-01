// SPDX-License-Identifier: BSD-2-Clause-Patent
// g9a-nm-fix-2 (PLAN-gpu-G9.md 22.2): the switch row and the verdict at T=120 of the kernel's rows "[nms] backboardd shows ... made by ...", which
// patches/xnu/amethyst-surface-maker.patch writes itself (amethyst-webkit-lc bit 49). Log only. check-surface-maker.py runs this file.
#ifndef AMETHYST_SURFACE_MAKER_ROW_H
#define AMETHYST_SURFACE_MAKER_ROW_H
#include "AmethystSwitches.h"
#define NMS_VERDICT_S 120u
extern "C" void amethyst_surface_maker_counts(uint32_t out[5]) __attribute__((weak));
static bool gNmsWant;
static inline void nms_setup() {
    uint64_t wide = 0;
    gNmsWant = PE_parse_boot_argn("amethyst-webkit-lc", &wide, sizeof wide) && (wide & AMS_MAKER);
    IOLog("AMETHYST GPU-GR: [nms] switch: who made the pictures that backboardd shows %d%s\n", gNmsWant && amethyst_surface_maker_counts, gNmsWant && !amethyst_surface_maker_counts ? " (WANTED, BUT NOT IN THIS KERNEL)" : "");
}
static inline void nms_second(unsigned t) {
    if (!gNmsWant || t != NMS_VERDICT_S) return;
    uint32_t n[5] = {};
    if (amethyst_surface_maker_counts) amethyst_surface_maker_counts(n);
    IOLog("AMETHYST GPU-GR: [nms] t=%u s large or video pictures made %u, taken by backboardd %u (maker not seen %u), kinds told %u, not told %u, verdict %d\n", t, n[0], n[1], n[2], n[3], n[4], n[1] > n[2] ? 1 : -897);
}
#endif
