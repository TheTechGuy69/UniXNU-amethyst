// SPDX-License-Identifier: BSD-2-Clause-Patent
// W4 (PLAN-wifi.md sections 40-42): en0 for iOS (sheng's WifiNet.cpp from vendor/asteroids-wifi amethyst-w4), the module's control
// socket for the supplicant (org.unixnu.wifi.control), the launch service that makes launchd start it (com.apple.wifiFirmwareLoader's
// IOKit match), and the judge: "connected" held for 300 s. Pure logic, host-tested by check-wifi-w4.c; the kernel side is AmethystWifiW4.cpp.
#ifndef AMETHYST_WIFI_W4_H
#define AMETHYST_WIFI_W4_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define AW4_MODE 7u                       // amethyst-wifi=7
#define AW4_CLIENT_MS 120000u             // launch service published -> the supplicant connected
#define AW4_JOIN_WAIT_MS 1800000u         // the supplicant connected -> the owner's join from Settings (30 min)
#define AW4_CONNECT_MS 60000u             // a join asked -> the link up
#define AW4_HOLD_MS 300000u               // W4-6: connected and held this long = pass
#define AW4_DROPS_MAX 3u                  // link losses after the first "connected" before the stop
#define AW4_CONTROL_NAME "org.unixnu.wifi.control"
#define AW4_LAUNCH_NAME "AppleBCMWLANCoreFirmwareLoader"   // com.apple.wifiFirmwareLoader's LaunchEvents IONameMatch

// stop codes (the W3 codes -620..-653 stay as they are)
#define AW4_E_MAC (-700)                  // /chosen mac-address-wifi0 absent or not a locally administered unicast address
#define AW4_E_CLASSES (-701)              // WifiNet's classes not registered (OSMetaClass window)
#define AW4_E_EN0 (-702)                  // en0 not attached
#define AW4_E_CONTROL (-703)              // control socket not registered / transport refused
#define AW4_E_LAUNCH (-704)               // launch service not published
#define AW4_E_NO_CLIENT (-705)            // no supplicant connected in AW4_CLIENT_MS
#define AW4_E_NO_JOIN (-706)              // no join from Settings in AW4_JOIN_WAIT_MS
#define AW4_E_CONNECT (-707)              // a join did not come up in AW4_CONNECT_MS (the last of up to AW4_DROPS_MAX + 1 tries)
#define AW4_E_DROPS (-708)                // connected, then lost more than AW4_DROPS_MAX times
#define AW4_E_LINK_BAD (-709)             // the module's link state left "up" after the hold (not used by the judge; reserved)

// The module's station states (nw_abi.h NW_STA_*): only "up" counts as connected.
#define AW4_STA_UP 6u

struct Aw4Progress {
    int net_rc, control_rc, launch_rc;    // 0 ok, else the stop code of that step
    uint64_t launch_at;                   // launch service published (ms)
    uint64_t client_at;                   // first supplicant connection (ms), 0 none
    uint64_t join_at;                     // the latest join request (ms), 0 none
    uint32_t joins;                       // join requests seen
    uint64_t up_since;                    // connected since (ms), 0 not connected
    uint32_t ups, drops;                  // times connected, times lost after connected
    int fatal; uint32_t gfsr; int link_down;   // the W3 health inputs
};

// 0 = still going; 1 = pass; else a stop code. Health first, then the steps in order.
static inline int aw4_judge(const struct Aw4Progress *p, uint64_t now) {
    if (p->fatal) return -650;
    if (p->gfsr) return -651;
    if (p->link_down) return -652;
    if (p->net_rc) return p->net_rc;
    if (p->control_rc) return p->control_rc;
    if (p->launch_rc) return p->launch_rc;
    if (!p->client_at) return now - p->launch_at >= AW4_CLIENT_MS ? AW4_E_NO_CLIENT : 0;
    if (p->drops > AW4_DROPS_MAX) return AW4_E_DROPS;
    if (p->up_since) return now - p->up_since >= AW4_HOLD_MS ? 1 : 0;
    if (!p->joins) return now - p->client_at >= AW4_JOIN_WAIT_MS ? AW4_E_NO_JOIN : 0;
    return now - p->join_at >= AW4_CONNECT_MS ? AW4_E_CONNECT : 0;
}

// The link state the board sees each round: a rise starts the hold, a fall after "connected" counts a drop and restarts the connect timer.
static inline void aw4_link(struct Aw4Progress *p, unsigned state, uint64_t now) {
    const int up = state == AW4_STA_UP;
    if (up && !p->up_since) {p->up_since = now ? now : 1; ++p->ups;}
    else if (!up && p->up_since) {p->up_since = 0; ++p->drops; p->join_at = now ? now : 1;}   // a loss gets AW4_CONNECT_MS to come back
}
// A join request seen (WifiNet's association request): restarts the connect timer, not the hold.
static inline void aw4_join(struct Aw4Progress *p, uint64_t now) {p->join_at = now ? now : 1; ++p->joins;}

// The address: 6 bytes, locally administered (bit 1 of the first byte), unicast (bit 0 clear), not all zero.
static inline int aw4_mac_ok(const uint8_t *m, size_t n) {
    if (!m || n != 6) return 0;
    if ((m[0] & 0x03) != 0x02) return 0;
    return (m[0] | m[1] | m[2] | m[3] | m[4] | m[5]) != 0;
}
// The module's wlan_mac.bin (nw_board_mac: twelve hex digits after the last '='). Returns the length, 0 when cap is too small.
static inline size_t aw4_mac_text(const uint8_t m[6], char *out, size_t cap) {
    static const char hex[] = "0123456789abcdef";
    static const char head[] = "address=";
    const size_t need = sizeof(head) - 1 + 12 + 1;
    if (!out || cap < need + 1) return 0;
    memcpy(out, head, sizeof(head) - 1);
    for (int i = 0; i < 6; ++i) {out[8 + 2 * i] = hex[m[i] >> 4]; out[9 + 2 * i] = hex[m[i] & 15];}
    out[20] = '\n'; out[21] = 0;
    return need;
}

static inline const char *aw4_code_name(int code) {
    switch (code) {
    case 1: return "connected";
    case AW4_E_MAC: return "mac";
    case AW4_E_CLASSES: return "classes";
    case AW4_E_EN0: return "en0";
    case AW4_E_CONTROL: return "control";
    case AW4_E_LAUNCH: return "launch";
    case AW4_E_NO_CLIENT: return "no-supplicant";
    case AW4_E_NO_JOIN: return "no-join";
    case AW4_E_CONNECT: return "connect";
    case AW4_E_DROPS: return "drops";
    case -650: return "fatal";
    case -651: return "smmu-fault";
    case -652: return "link";
    default: return "?";
    }
}
#endif
