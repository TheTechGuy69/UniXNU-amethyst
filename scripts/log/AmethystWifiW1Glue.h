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

// W2 (PLAN-wifi.md 32-33, W2-3): every pinned bdwlan.b* and regdb.bin, read in the firmware step (before any PAS call), size + SHA-256 = pin.
#define AW2_MAX_FILES 32u
struct Aw2File {char name[16]; uint8_t *data; uint32_t size;};
struct Aw2Files {Aw2File file[AW2_MAX_FILES]; unsigned count, hashed; uint64_t bytes;};
// The firmware as read once from image/qca6750 and checked against its pins: piece i is wpss.bNN (size 0: no file for that header).
struct Aw1Fw {
    QcomMdtSplit split;
    uint8_t *piece[AW1_MAX_PIECES];
    uint32_t size[AW1_MAX_PIECES];
    unsigned count, files, hashed;
    uint64_t bytes;
    Aw2Files *extra;                // W2: the board files to read too (null in W1); kept across the hook's reset
};
struct Aw1Hooks {
    int (*sleepclk)(void);          // N3b's gate + 5 writes, kept (an3b_set_keep); 0 or a negative code
    int (*firmware)(Aw1Fw *fw);     // 0 when every piece and wpss.mdt (and, W2, every board file) are read and equal to their pins
    void (*release)(Aw1Fw *fw);     // frees the pieces (and the board files)
    int (*s1j)(unsigned acked);     // W2: PMR735B GPIO1 high (AmethystWifiW2.h aw2_s1j_run) once acked == 3 rails; 0 or negative
};
// Runs the W1 sequence (AmethystWifiW1.h order) and prints "AMETHYST WIFI: w1 done ...". Returns the verdict.
int amethyst_wifi_w1_run(const Aw1Hooks *hooks, uint64_t t0);
// W2: W1's steps to WLFW, the supplies, the WLFW handshake to FW_READY, "AMETHYST WIFI: w2 done ...", then the WPSS is serviced for the
// rest of the boot (returns only when nothing was started).
void amethyst_wifi_w2_run(const Aw1Hooks *hooks, uint64_t t0);
// W3 (amethyst-wifi=6, PLAN-wifi.md 38-39): what the W0 thread (the GLINK owner) offers the module thread (AmethystWifiW3.cpp). Every
// call is safe from the module thread: packets and SMP2P updates are queued and done on the W0 thread; the CPR voltage is voted there
// (W2's CPR step, W3-3); the board files are read-only once the firmware step is done.
struct Aw3Link {
    int (*send)(const void *packet, uint32_t length);          // one QRTR packet for the WPSS: 0 queued, -11 full, -22 bad, -12 no memory
    int (*up)(void);                                            // the IPCRTR channel is up and GLINK not broken
    int (*fatal)(void);                                         // the WPSS's slave-kernel fatal bit
    int (*smp2p)(int entry, uint32_t mask, uint32_t value);     // queue an outbound SMP2P update: entry 1 wlan, 2 wlan_soc_wake, 3 wlan_ep_power_save
    int32_t (*smp2p_in)(const char *name);                      // an inbound entry's value, -1 when absent
    void (*cpr)(uint32_t millivolts);                           // the firmware's CX open-loop voltage (QMI capability reply)
    int (*file)(const char *name, const uint8_t **data, uint32_t *size);   // a pinned board file, 0 or -1
    // From now on the W0 thread hands every channel packet to rx (the backlog first) and link changes to state, both on the W0 thread
    // (copy before returning).
    void (*attach)(void (*rx)(const uint8_t *data, uint32_t length), void (*state)(int up));
};
// W3: W1's steps to the GLINK channel (no router of ours), W2's rails and S1J, then the module thread; the W0 thread then services GLINK
// for the boot and prints "AMETHYST WIFI: w3 heartbeat ..." every 60 s. Returns only when nothing was started.
void amethyst_wifi_w3_run(const Aw1Hooks *hooks, uint64_t t0);
// AmethystWifiW3.cpp: starts the module thread (0, or negative when no thread). It prints "AMETHYST WIFI: w3 done ..." itself.
int amethyst_wifi_w3_module_start(const Aw3Link *link, uint64_t t0);
#endif
