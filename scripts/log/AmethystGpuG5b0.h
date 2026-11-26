// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G5b0: mode 14, sheng-gpu-power=14. READ ONLY survey of every context bank of the GPU SMMU, to choose the bank for the GPU's own context
// (G5b) on evidence: G5a found bank 0's SCTLR = 0x1ff9e506 (translation off, but not 0). Runs after G5a's whole stage (GX already powered down; the
// SMMU is in the CX domain, which stays on). NO store of any kind.
// For each of the 22 banks (ID1 0x40000016): CBAR and CBA2R (global space 1) and 12 words of the bank's own page. Bank 1 is the GMU's, programmed
// by G3c earlier in the same boot: the control that shows what a configured bank looks like.
// Order: bank 0, then 2..21, then 1. Each bank is named in the log before it is read: a bus abort names it.
// Host-tested by check-gpu-g5b0.c and, through the real probe, check-gpu-chain.cpp.
#ifndef AMETHYST_GPU_G5B0_H
#define AMETHYST_GPU_G5B0_H
#include <stdint.h>

#define AG5B_BANKS 22u
#define AG5B_REGS 14u
#define AG5B_WINDOW 0x40000u
#define AG5B_CB 0x20000u                      // bank n's page: AG5B_CB + n * 0x1000
static const char *const ag5b_name[AG5B_REGS] = {"cbar", "cba2r", "sctlr", "actlr", "tcr2", "ttbr0_lo", "ttbr0_hi", "ttbr1_lo", "ttbr1_hi", "tcr", "mair0", "mair1",
                                                 "fsr", "fsynr0"};
static const uint32_t ag5b_cb_off[AG5B_REGS - 2] = {0x00u, 0x04u, 0x10u, 0x20u, 0x24u, 0x28u, 0x2cu, 0x30u, 0x38u, 0x3cu, 0x58u, 0x68u};
// The SMMU window offset of register r of bank n.
static inline uint32_t ag5b_offset(unsigned bank, unsigned r) {
    if (r == 0) return 0x1000u + 4u * bank;
    if (r == 1) return 0x1800u + 4u * bank;
    return AG5B_CB + 0x1000u * bank + ag5b_cb_off[r - 2];
}
// The i-th bank read: 0, 2..21, 1.
static inline unsigned ag5b_order(unsigned i) {return i == 0 ? 0u : i < AG5B_BANKS - 1u ? i + 1u : 1u;}
static inline int ag5b_read_allowed(uint32_t offset) {
    for (unsigned b = 0; b < AG5B_BANKS; ++b) for (unsigned r = 0; r < AG5B_REGS; ++r) if (ag5b_offset(b, r) == offset) return 1;
    return 0;
}
struct ag5b_survey {
    unsigned banks;                            // banks read completely
    uint32_t value[AG5B_BANKS][AG5B_REGS];     // by bank number
    uint32_t gfsr_before, gfsr_after;
};
struct ag5b_io {
    void *cookie;
    int (*read32)(void *, uint32_t offset, uint32_t *out);   // 0 on success
    void (*name)(void *, unsigned bank);                     // before each bank
};
// 0, or 1 on a failed read.
static inline int ag5b_run(const struct ag5b_io *io, struct ag5b_survey *v) {
    if (io->read32(io->cookie, 0x48u, &v->gfsr_before)) return 1;
    for (unsigned i = 0; i < AG5B_BANKS; ++i) {
        const unsigned b = ag5b_order(i);
        if (io->name) io->name(io->cookie, b);
        for (unsigned r = 0; r < AG5B_REGS; ++r) if (io->read32(io->cookie, ag5b_offset(b, r), &v->value[b][r])) return 1;
        ++v->banks;
    }
    return io->read32(io->cookie, 0x48u, &v->gfsr_after) ? 1 : 0;
}
// For register r: how many of the banks other than 'bank' and 1 (the GMU's) read the same value as 'bank'. 20 = identical everywhere else.
static inline unsigned ag5b_same(const struct ag5b_survey *v, unsigned bank, unsigned r) {
    unsigned n = 0;
    for (unsigned b = 0; b < AG5B_BANKS; ++b) if (b != bank && b != 1u && v->value[b][r] == v->value[bank][r]) ++n;
    return n;
}
// Verdict: 1 all 22 banks read, no global fault appeared, 0 otherwise -> -59. The values are the result, they are not judged.
static inline int ag5b_verdict(int io_error, const struct ag5b_survey *v) {return !io_error && v->banks == AG5B_BANKS && v->gfsr_after == v->gfsr_before ? 1 : -59;}
#endif
