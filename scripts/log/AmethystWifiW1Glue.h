// SPDX-License-Identifier: BSD-2-Clause-Patent
// W1 (PLAN-wifi.md sections 29-30): what AmethystWifiW0.cpp hands the W1 bring-up (AmethystWifiW1.cpp). W0 owns the SPMI windows and
// the UFS/FAT reader, so it supplies the sleep-clock step and the firmware read; W1 owns everything else.
#ifndef AMETHYST_WIFI_W1_GLUE_H
#define AMETHYST_WIFI_W1_GLUE_H
#include <stdint.h>
extern "C" {
#include "QcomMdt.h"
}

#define AW1_MAX_PIECES 16u

// The firmware as read once from image/qca6750 and checked against its pins: piece i is wpss.bNN (size 0: no file for that header).
struct Aw1Fw {
    QcomMdtSplit split;
    uint8_t *piece[AW1_MAX_PIECES];
    uint32_t size[AW1_MAX_PIECES];
    unsigned count, files, hashed;
    uint64_t bytes;
};
struct Aw1Hooks {
    int (*sleepclk)(void);          // N3b's gate + 5 writes, kept (an3b_set_keep); 0 or a negative code
    int (*firmware)(Aw1Fw *fw);     // 0 when every piece and wpss.mdt are read and equal to their pins; negative otherwise
    void (*release)(Aw1Fw *fw);     // frees the pieces
};
// Runs the W1 sequence (AmethystWifiW1.h order) and prints "AMETHYST WIFI: w1 done ...". Returns the verdict.
int amethyst_wifi_w1_run(const Aw1Hooks *hooks, uint64_t t0);
#endif
