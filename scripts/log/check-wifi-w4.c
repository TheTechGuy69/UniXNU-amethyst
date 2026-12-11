// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of AmethystWifiW4.h: the judge (health, steps, supplicant, join, connect, hold, drops), the link edges, the address checks and
// the module's wlan_mac.bin text.
#include <stdio.h>
#include <stdlib.h>
#include "AmethystWifiW4.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static struct Aw4Progress base(void) {
    struct Aw4Progress p; memset(&p, 0, sizeof p);
    p.launch_at = 1000;
    return p;
}

int main(void) {
    // 1. the supplicant must connect within AW4_CLIENT_MS of the launch service
    struct Aw4Progress p = base();
    CHECK(aw4_judge(&p, 1000) == 0);
    CHECK(aw4_judge(&p, 1000 + AW4_CLIENT_MS - 1) == 0);
    CHECK(aw4_judge(&p, 1000 + AW4_CLIENT_MS) == AW4_E_NO_CLIENT);
    // 2. then the owner's join within AW4_JOIN_WAIT_MS
    p.client_at = 5000;
    CHECK(aw4_judge(&p, 5000 + AW4_JOIN_WAIT_MS - 1) == 0);
    CHECK(aw4_judge(&p, 5000 + AW4_JOIN_WAIT_MS) == AW4_E_NO_JOIN);
    // 3. a join must come up within AW4_CONNECT_MS; a new join restarts that timer
    aw4_join(&p, 100000);
    CHECK(p.joins == 1 && aw4_judge(&p, 100000 + AW4_CONNECT_MS - 1) == 0);
    CHECK(aw4_judge(&p, 100000 + AW4_CONNECT_MS) == AW4_E_CONNECT);
    aw4_join(&p, 150000);
    CHECK(p.joins == 2 && aw4_judge(&p, 100000 + AW4_CONNECT_MS) == 0);
    // 4. connected: the hold counts from the rise; 300 s held = pass, not one ms earlier
    aw4_link(&p, AW4_STA_UP, 160000);
    CHECK(p.up_since == 160000 && p.ups == 1);
    aw4_link(&p, AW4_STA_UP, 170000);
    CHECK(p.up_since == 160000 && p.ups == 1);   // staying up is not a new rise
    CHECK(aw4_judge(&p, 160000 + AW4_HOLD_MS - 1) == 0);
    CHECK(aw4_judge(&p, 160000 + AW4_HOLD_MS) == 1);
    // the connect timer no longer applies once connected
    CHECK(aw4_judge(&p, 150000 + AW4_CONNECT_MS + 1) == 0);
    // 5. states below up are not connected (auth, assoc, keys)
    struct Aw4Progress q = base(); q.client_at = 2000; aw4_join(&q, 3000);
    for (unsigned s = 0; s < AW4_STA_UP; ++s) {aw4_link(&q, s, 4000 + s); CHECK(q.up_since == 0 && q.ups == 0);}
    // 6. a fall after up is a drop and restarts the hold; more than AW4_DROPS_MAX drops stop
    aw4_link(&p, 3, 200000);
    CHECK(p.up_since == 0 && p.drops == 1 && p.join_at == 200000);   // the loss restarts the connect timer
    CHECK(aw4_judge(&p, 200000 + AW4_CONNECT_MS - 1) == 0 && aw4_judge(&p, 200000 + AW4_CONNECT_MS) == AW4_E_CONNECT);
    aw4_join(&p, 200000);
    aw4_link(&p, AW4_STA_UP, 210000);
    CHECK(p.up_since == 210000 && p.ups == 2 && aw4_judge(&p, 210000 + AW4_HOLD_MS - 1) == 0 && aw4_judge(&p, 210000 + AW4_HOLD_MS) == 1);
    for (unsigned i = 0; i < AW4_DROPS_MAX; ++i) {aw4_link(&p, 0, 300000 + 2 * i); aw4_link(&p, AW4_STA_UP, 300001 + 2 * i);}
    CHECK(p.drops == AW4_DROPS_MAX + 1 && aw4_judge(&p, 400000) == AW4_E_DROPS);
    struct Aw4Progress r = base(); r.client_at = 2000; aw4_join(&r, 3000);
    for (unsigned i = 0; i < AW4_DROPS_MAX; ++i) {aw4_link(&r, AW4_STA_UP, 4000 + 2 * i); aw4_link(&r, 0, 4001 + 2 * i);}
    CHECK(r.drops == AW4_DROPS_MAX && aw4_judge(&r, 5000) == 0);
    // a rise at t=0 still counts (no zero timestamp)
    struct Aw4Progress z = base(); aw4_link(&z, AW4_STA_UP, 0); CHECK(z.up_since == 1 && z.ups == 1);
    aw4_join(&z, 0); CHECK(z.join_at == 1);
    // 7. health and the steps come first, in this order
    struct Aw4Progress h = base(); h.client_at = 2000; aw4_link(&h, AW4_STA_UP, 3000);
    h.fatal = 1; CHECK(aw4_judge(&h, 3001) == -650);
    h.fatal = 0; h.gfsr = 2; CHECK(aw4_judge(&h, 3001) == -651);
    h.gfsr = 0; h.link_down = 1; CHECK(aw4_judge(&h, 3001) == -652);
    h.link_down = 0; h.net_rc = AW4_E_EN0; h.control_rc = AW4_E_CONTROL; CHECK(aw4_judge(&h, 3001) == AW4_E_EN0);
    h.net_rc = 0; CHECK(aw4_judge(&h, 3001) == AW4_E_CONTROL);
    h.control_rc = 0; h.launch_rc = AW4_E_LAUNCH; CHECK(aw4_judge(&h, 3001) == AW4_E_LAUNCH);
    h.launch_rc = 0; CHECK(aw4_judge(&h, 3001) == 0 && aw4_judge(&h, 3000 + AW4_HOLD_MS) == 1);
    // 8. the address
    const uint8_t good[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55}, multicast[6] = {0x03, 1, 2, 3, 4, 5}, universal[6] = {0x00, 1, 2, 3, 4, 5};
    const uint8_t univ_mc[6] = {0x01, 1, 2, 3, 4, 5}, other_la[6] = {0x06, 0, 0, 0, 0, 0}, zero[6] = {0};
    CHECK(aw4_mac_ok(good, 6) && aw4_mac_ok(other_la, 6));
    CHECK(!aw4_mac_ok(good, 5) && !aw4_mac_ok(good, 7) && !aw4_mac_ok(NULL, 6));
    CHECK(!aw4_mac_ok(multicast, 6) && !aw4_mac_ok(universal, 6) && !aw4_mac_ok(univ_mc, 6) && !aw4_mac_ok(zero, 6));
    // 9. wlan_mac.bin: what the module parses (the twelve hex digits after the last '=')
    char text[32];
    CHECK(aw4_mac_text(good, text, sizeof text) == 21 && !strcmp(text, "address=021122334455\n"));
    const uint8_t high[6] = {0xfe, 0xdc, 0xba, 0x98, 0x76, 0x5a};
    CHECK(aw4_mac_text(high, text, sizeof text) == 21 && !strcmp(text, "address=fedcba98765a\n"));
    CHECK(aw4_mac_text(good, text, 22) == 21 && aw4_mac_text(good, text, 21) == 0 && aw4_mac_text(good, NULL, 32) == 0);
    {   // the module's own parser (nw_wifi.c nw_board_mac), restated: hex digits after the last '=', twelve of them
        size_t n = aw4_mac_text(high, text, sizeof text), s = 0, k = 0; uint8_t m[6] = {0};
        for (size_t i = 0; i < n; i++) if (text[i] == '=') s = i + 1;
        for (size_t i = s; i < n && k < 12; i++) {
            const char c = text[i]; int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (v < 0) {if (k) break; continue;}
            m[k / 2] = (uint8_t)(k & 1 ? (m[k / 2] << 4) | v : v); k++;
        }
        CHECK(k == 12 && !memcmp(m, high, 6));
    }
    // the limits as planned, in literal times (PLAN-wifi.md 42): 120 s, 30 min, 60 s, 300 s, 3 drops
    struct Aw4Progress l = base();
    CHECK(aw4_judge(&l, 1000 + 119999) == 0 && aw4_judge(&l, 1000 + 120000) == AW4_E_NO_CLIENT);
    l.client_at = 1000;
    CHECK(aw4_judge(&l, 1000 + 1799999) == 0 && aw4_judge(&l, 1000 + 1800000) == AW4_E_NO_JOIN);
    aw4_join(&l, 5000);
    CHECK(aw4_judge(&l, 5000 + 59999) == 0 && aw4_judge(&l, 5000 + 60000) == AW4_E_CONNECT);
    aw4_link(&l, 6, 9000);
    CHECK(aw4_judge(&l, 9000 + 299999) == 0 && aw4_judge(&l, 9000 + 300000) == 1);
    CHECK(AW4_DROPS_MAX == 3 && AW4_MODE == 7 && AW4_STA_UP == 6);
    // 10. names
    CHECK(!strcmp(aw4_code_name(1), "connected") && !strcmp(aw4_code_name(AW4_E_NO_CLIENT), "no-supplicant") && !strcmp(aw4_code_name(12345), "?"));
    CHECK(!strcmp(AW4_LAUNCH_NAME, "AppleBCMWLANCoreFirmwareLoader") && !strcmp(AW4_CONTROL_NAME, "org.unixnu.wifi.control"));
    if (failures) {printf("FAIL check-wifi-w4: %d failures\n", failures); return 1;}
    printf("PASS check-wifi-w4: judge (supplicant 120 s, join 30 min, connect 60 s and its restart, 300 s hold from the rise, drops > %u, health and "
           "step order), link edges (only state up counts), address checks (locally administered unicast), wlan_mac.bin text = the module's parser\n",
           AW4_DROPS_MAX);
    return 0;
}
