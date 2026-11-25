// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G4a (PLAN-gpu-G4.md): mode 6, sheng-gpu-power=6, READ ONLY. Pure helpers host-tested by check-gpu-g4a.c.
// Mode 6 = mode 5 (G2 stores, survey, pool, G3c context: all unchanged) + the clock-tree snapshot GpuPowerBoard.h's gpb_read_gmu_clocks reads
// (29 reads: GPUCC PLL0 x6, GMU/HUB/FF RCGs x7, six GMU branches, seven critical branches, three GCC words) + a read-only copy of the AOP
// command DB (0x81c60000 + 0x20000) parsed into the HFI startup table. There is no store in this stage: the snapshot is given an Io whose
// write callback refuses everything, the command DB map is read-only, and the parser/builder are pure functions over a RAM copy.
// The V39 comparison (WORKING-BOOT.md, V39 on hardware) is logged as a bit mask; it does not decide the Home verdict, the owner reads it
// before G4b is built.
#ifndef AMETHYST_GPU_G4A_H
#define AMETHYST_GPU_G4A_H
#include <stdint.h>
#include "GpuPowerBoard.h"

#define AG4A_CLOCK_READS 29u   // 6 PLL0 + 7 RCG + 6 GMU branches + 7 critical branches + 3 GCC
// The write callback handed to gpb_read_gmu_clocks: nothing is ever stored.
static inline int ag4a_refuse_write(void *cookie, unsigned window, uint32_t offset, uint32_t value) {
    (void)cookie; (void)window; (void)offset; (void)value;
    return -1;
}
// The command DB / HFI table facts V39 recorded, as the probe fills them from ShengGmuVoteInputs / AdrenoHfiStartupConfig.
struct ag4a_db {
    uint32_t version, magic;
    unsigned parse, build;                      // ShengGmuDbStatus, AdrenoHfiStartupStatus (0 = success)
    unsigned gfx, cx, mx, sh0, mc0, acv;        // aux byte counts
    uint32_t cn0;
    unsigned gpu_count, gmu_count, bw_count;
    uint64_t gpu_hz[16], gmu_hz[4];
    uint32_t gpu_vote[16], gmu_vote[4];
};
#define AG4A_MAGIC 0x0c0330dbu
// V39 on hardware (2026-11-19, this phone): cmd-db v1 magic 0c0330db parse 0 build 0, aux gfx/cx/mx 32 bytes, sh0/mc0/acv 8, CN0 0x50030;
// HFI startup: 10 GPU levels (264-1050 MHz, votes 00380201..01a00d09), 3 GMU levels (350/650 MHz), 8 bandwidths; GMU clocks before mode 7:
// PLL0 mode 0x100 (off), GMU/HUB RCGs off (root not off: mode 7 refuses on ROOT_OFF), GMU branch on, CXO on.
enum {
    AG4A_M_DB = 1u << 0, AG4A_M_AUX = 1u << 1, AG4A_M_BCM = 1u << 2, AG4A_M_CN0 = 1u << 3, AG4A_M_GPU_N = 1u << 4, AG4A_M_GMU_N = 1u << 5,
    AG4A_M_BW_N = 1u << 6, AG4A_M_GPU_HZ = 1u << 7, AG4A_M_GPU_VOTE = 1u << 8, AG4A_M_GMU_HZ = 1u << 9, AG4A_M_PLL0 = 1u << 10,
    AG4A_M_BRANCH = 1u << 11, AG4A_M_RCG = 1u << 12, AG4A_M_ALL = (1u << 13) - 1u
};
static inline unsigned ag4a_v39_mask(const struct gpb_gmu_clocks *k, const struct ag4a_db *d) {
    unsigned m = 0;
    if (d->version == 1 && d->magic == AG4A_MAGIC && !d->parse && !d->build) m |= AG4A_M_DB;
    if (d->gfx == 32 && d->cx == 32 && d->mx == 32) m |= AG4A_M_AUX;
    if (d->sh0 == 8 && d->mc0 == 8 && d->acv == 8) m |= AG4A_M_BCM;
    if (d->cn0 == 0x50030u) m |= AG4A_M_CN0;
    if (d->gpu_count == 10) m |= AG4A_M_GPU_N;
    if (d->gmu_count == 3) m |= AG4A_M_GMU_N;
    if (d->bw_count == 8) m |= AG4A_M_BW_N;
    if (d->gpu_count >= 2 && d->gpu_hz[1] == 264000000ull && d->gpu_hz[d->gpu_count - 1] == 1050000000ull) m |= AG4A_M_GPU_HZ;
    if (d->gpu_count >= 2 && (d->gpu_vote[0] == 0x00380201u || d->gpu_vote[1] == 0x00380201u) && d->gpu_vote[d->gpu_count - 1] == 0x01a00d09u)
        m |= AG4A_M_GPU_VOTE;
    if (d->gmu_count >= 3 && d->gmu_hz[1] == 350000000ull && d->gmu_hz[2] == 650000000ull) m |= AG4A_M_GMU_HZ;
    if (k->done && k->pll0_mode == 0x100u) m |= AG4A_M_PLL0;
    if (k->done && gpb_branch_digit(k->branch[0]) == 1 && gpb_branch_digit(k->branch[1]) == 1) m |= AG4A_M_BRANCH;
    if (k->done && !(k->gmu_cmd & GPB_RCG_ROOT_OFF) && !(k->hub_cmd & GPB_RCG_ROOT_OFF)) m |= AG4A_M_RCG;
    return m;
}
// Verdict (the Home gate): 1 PASS = the clock snapshot was read without an I/O error, the command DB mapped and copied, parsed (magic ok,
// status 0) and built into a valid startup table. -40 snapshot not read, -41 command DB could not be mapped, -42 DB magic or parse failed,
// -43 the startup table could not be built.
static inline int ag4a_verdict(const struct gpb_gmu_clocks *k, int io_error, int db_mapped, const struct ag4a_db *d) {
    if (!k->done || io_error) return -40;
    if (!db_mapped) return -41;
    if (d->magic != AG4A_MAGIC || d->parse) return -42;
    if (d->build) return -43;
    return 1;
}
static const char *const ag4a_mask_names[13] = {"db", "aux", "bcm", "cn0", "gpu-n", "gmu-n", "bw-n", "gpu-hz", "gpu-vote", "gmu-hz", "pll0", "branch", "rcg"};
#endif
