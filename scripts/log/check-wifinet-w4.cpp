// SPDX-License-Identifier: BSD-2-Clause-Patent
// W4 host test (PLAN-wifi.md 40.5): sheng's WifiNet.cpp request table (vendor/asteroids-wifi amethyst-w4, compiled with the W4 macros) on the
// host, against a fake module, through if_ioctl as wifid's requests arrive. Every log line goes through the board's hook as on the phone
// (AmethystWifiW4.cpp native_wifi_logf: aw3_redact) into one buffer, and that buffer is searched for:
//  - the passphrase canary (as typed, as hex, as the 64-digit PMK form) and the 32-byte PMK canary: never present, while the fake module
//    must have received the key exactly (the canary must reach the radio and nothing else);
//  - every SSID of a fuzzed scan (hex digits, ':', '%' format characters, bytes 0x00..0xff, lengths 1..32) and every BSSID: never present;
// and the request table itself: scan -> results -> join -> status AUTH/ASSOC/UP -> results; power on/off; refused requests (layouts,
// versions, key lengths and ciphers, SSID lengths, radio off); buffer-length bounds (short buffers truncated, never overrun).
// The slice of WifiNet.cpp (from its board hooks to the end of its first anonymous namespace) is written by build-gpu-w4.py into
// WifiNet.slice.inc next to this file's build, from the pinned source (or a mutant of it).
#include "check-wifinet-w4-prelude.h"
#include <string>
#include <vector>
#include "AmethystWifiW3.h"

static std::string gLogText;
static unsigned gLogLines;
static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

[[noreturn]] void host_unreachable(const char *what) {printf("FAIL: the receive path was entered (%s)\n", what); exit(2);}
struct host_thread_call {int unused;};
static host_thread_call gCall;
thread_call_t thread_call_allocate(void (*)(thread_call_param_t, thread_call_param_t), thread_call_param_t) {return &gCall;}
bool thread_call_enter_delayed(thread_call_t, uint64_t) {return true;}
static uint16_t gIfFlags;
errno_t ifnet_set_flags(ifnet_t, uint16_t value, uint16_t mask) {gIfFlags = (uint16_t)((gIfFlags & ~mask) | (value & mask)); return 0;}

// ---- the board hooks, as AmethystWifiW4.cpp gives them
extern "C" void native_wifi_logf(int level, const char *fmt, ...) {
    if (level >= 7) return;
    char line[192]; va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    aw3_redact(line);
    gLogText += line; gLogText += '\n'; ++gLogLines;
}
extern "C" int sheng_wifi_file(const char *, const uint8_t **, size_t *) {return -1;}
static unsigned gWakes;
extern "C" void sheng_wifi_wake(void) {++gWakes;}
extern "C" int boot_kthread_report(const char *, char *out, unsigned size) {if (size) out[0] = 0; return 1;}
extern "C" unsigned boot_cpu_kick(char *out, unsigned size) {if (size) out[0] = 0; return 0;}
static std::vector<uint32_t> gKev;
extern "C" int host_kev_post(struct kev_msg *m) __asm__("_kev_post_msg");
static int gAssocEventBytes = -1;   // the payload length of the last association-done event (9)
extern "C" int host_kev_post(struct kev_msg *m) {
    gKev.push_back(m->kev_class == 6 ? m->event_code : 1000 + m->event_code);
    if (m->kev_class == 6 && m->event_code == 9) gAssocEventBytes = (int)m->dv[1].data_length;
    return 0;
}

// ---- the fake module
static nw_bss_info gBss[48];
static int gBssCount;
static nw_wifi_status gStatus;
static int gPowered = 1, gScans, gConnects, gDisconnects;
static std::string gGotPass; static bool gGotPassNull; static std::string gGotSsid; static bool gGotBssid;
extern "C" {
void nw_wifi_status_get(struct nw_wifi_status *st) {*st = gStatus;}
int nw_wifi_bss_count(void) {return gBssCount;}
int nw_wifi_bss_get(int i, struct nw_bss_info *out) {if (i < 0 || i >= gBssCount) return -1; *out = gBss[i]; return 0;}
int nw_wifi_scan(const uint8_t *, size_t) {++gScans; return gPowered ? 0 : -1;}
int nw_wifi_connect(const uint8_t *ssid, size_t len, const uint8_t *bssid, const char *pass, size_t plen) {
    ++gConnects; gGotSsid.assign(reinterpret_cast<const char *>(ssid), len); gGotBssid = bssid != nullptr;
    gGotPassNull = pass == nullptr; gGotPass = pass ? std::string(pass, plen) : std::string();
    gStatus.state = NW_STA_AUTH; gStatus.ssid_len = (uint8_t)len; memcpy(gStatus.ssid, ssid, len);
#ifdef NW_WIFI_A7_TKIP_GROUP
    nw_wifi_join_assoc_ms = 0; nw_wifi_join_assoc_status = 0; nw_wifi_join_start_ms = nw_wifi_join_now_ms(); nw_wifi_join_seq++;
#endif
    return 0;
}
void nw_wifi_disconnect(void) {++gDisconnects; gStatus.state = NW_STA_IDLE;}
#ifdef NW_WIFI_A7_TKIP_GROUP
// W5c A7 (nw_abi.h): the mode flags and the join-row clock and marks the module keeps; the fake connect starts a join like nw_mainline.c
volatile unsigned nw_wifi_a7, nw_wifi_join_seq, nw_wifi_join_start_ms, nw_wifi_join_assoc_ms, nw_wifi_join_assoc_status;
static unsigned gFakeMs = 1000;
unsigned nw_wifi_join_now_ms(void) {return gFakeMs | 1u;}
#endif
void nw_wifi_power(int enabled) {gPowered = enabled; gStatus.state = enabled ? NW_STA_IDLE : NW_STA_OFF;}
int nw_wifi_tx_packet(void *, size_t, nw_packet_reader, void (*)(void *)) {host_unreachable("nw_wifi_tx_packet");}
void nw_wifi_tx_reasons(char *text, int size) {if (size) text[0] = 0;}
}

#include "WifiNet.slice.inc"

// ---- requests as wifid sends them (kernel buffers: req_kernel = 1 through the kernel-request interface)
static int request(bool set, int type, void *data, uint32_t len, int32_t val = 0, apple80211req *back = nullptr) {
    apple80211req rq; memset(&rq, 0, sizeof rq);
    strcpy(rq.req_if_name, "en0"); rq.req_type = type; rq.req_val = val; rq.req_len = len; rq.req_kernel = 1;
    rq.req_data = reinterpret_cast<user_addr_t>(data);
    const int e = if_ioctl(kKernelRequest, set ? SIOCSA80211 : SIOCGA80211, &rq);
    if (back) *back = rq;
    return e;
}
static bool logHas(const void *needle, size_t n) {
    if (!n) return false;
    return gLogText.find(std::string(static_cast<const char *>(needle), n)) != std::string::npos;
}
static std::string hexOf(const uint8_t *d, size_t n, bool upper) {
    static const char lo[] = "0123456789abcdef", up[] = "0123456789ABCDEF";
    std::string s; for (size_t i = 0; i < n; ++i) {s += (upper ? up : lo)[d[i] >> 4]; s += (upper ? up : lo)[d[i] & 15];}
    return s;
}
// an address-shaped SSID, built at run time (no address-shaped literal in the source: the push scan)
static char gAddressLike[18];
static void makeAddressLike() {strcpy(gAddressLike, "aa~bb~cc~dd~ee~ff"); for (char *c = gAddressLike; *c; ++c) if (*c == '~') *c = ':';}
static uint64_t gRng = 0x9e3779b97f4a7c15ull;
static uint8_t rnd() {gRng ^= gRng << 13; gRng ^= gRng >> 7; gRng ^= gRng << 17; return (uint8_t)(gRng >> 24);}

// layout: 0 legacy (592), 1 24A446 (656), 2 iPadOS 17 (856)
static void join(const char *ssid, const uint8_t *key, uint32_t keyLen, uint32_t cipher, int layout, int expect, const char *what, uint32_t version = 1) {
    union { assoc_request legacy; assoc_request27 current; assoc_request17 ios17; } w; memset(&w, 0, sizeof w);
    assoc_parameters &a = layout == 1 ? w.current.network : layout == 2 ? w.ios17.network : w.legacy.network;
    if (layout == 1) {w.current.version = version; w.current.auth_lower = 1; w.current.auth_upper = 8;}
    else if (layout == 2) {w.ios17.version = version; w.ios17.auth_lower = 1; w.ios17.auth_upper = 8; memset(w.ios17.rest, 0x5a, sizeof w.ios17.rest);}
    else {w.legacy.version = version; w.legacy.auth_lower = 1; w.legacy.auth_upper = 8;}
    a.ssid_length = (uint32_t)strlen(ssid); memcpy(a.ssid, ssid, a.ssid_length);
    a.key_length = keyLen; a.key_cipher = cipher; if (keyLen && keyLen <= 64) memcpy(a.key, key, keyLen);
    const int e = request(true, kAssociate, &w, layout == 1 ? sizeof(assoc_request27) : layout == 2 ? sizeof(assoc_request17) : sizeof(assoc_request));
    if (e != expect) {printf("FAIL join %s: %d, expected %d\n", what, e, expect); ++failures;}
}

#ifdef NW_LAYER_LOG
// ---- W5 (PLAN-wifi.md 45): the layer counters and rows, from frames built here (each in a buffer of its exact size: ASan sees any
// read past a frame's end). Addresses are built from bytes at run time; the public one is in the documentation range.
static std::vector<uint8_t> ip4(const uint8_t src[4], const uint8_t dst[4], unsigned proto, const std::vector<uint8_t> &l4, unsigned total = 0, unsigned frag = 0) {
    std::vector<uint8_t> f(14 + 20); f[12] = 8; f[13] = 0;
    uint8_t *ip = f.data() + 14; ip[0] = 0x45; const unsigned len = total ? total : 20 + (unsigned)l4.size();
    ip[2] = (uint8_t)(len >> 8); ip[3] = (uint8_t)len; ip[6] = (uint8_t)(frag >> 8); ip[7] = (uint8_t)frag; ip[8] = 64; ip[9] = (uint8_t)proto;
    memcpy(ip + 12, src, 4); memcpy(ip + 16, dst, 4); f.insert(f.end(), l4.begin(), l4.end()); return f;
}
static std::vector<uint8_t> udp(unsigned sp, unsigned dp, const std::vector<uint8_t> &body) {
    std::vector<uint8_t> u = {(uint8_t)(sp >> 8), (uint8_t)sp, (uint8_t)(dp >> 8), (uint8_t)dp, 0, (uint8_t)(8 + body.size()), 0, 0};
    u.insert(u.end(), body.begin(), body.end()); return u;
}
static std::vector<uint8_t> dnsHeader(unsigned id, bool answer, unsigned rcode, unsigned answers) {
    return {(uint8_t)(id >> 8), (uint8_t)id, (uint8_t)(answer ? 0x81 : 0x01), (uint8_t)(answer ? 0x80 | rcode : 0), 0, 1, (uint8_t)(answers >> 8), (uint8_t)answers, 0, 0, 0, 0};
}
static std::vector<uint8_t> tcp(unsigned sp, unsigned dp, unsigned flags) {
    std::vector<uint8_t> t(20); t[0] = (uint8_t)(sp >> 8); t[1] = (uint8_t)sp; t[2] = (uint8_t)(dp >> 8); t[3] = (uint8_t)dp; t[12] = 0x50; t[13] = (uint8_t)flags; return t;
}
static void frame(const std::vector<uint8_t> &f, bool out, size_t cut = 0) {
    const size_t n = cut ? cut : f.size(); uint8_t *copy = (uint8_t *)malloc(n); memcpy(copy, f.data(), n); note_frame(copy, n, out); free(copy);
}
static size_t countOf(const char *needle) {size_t c = 0; for (size_t at = gLogText.find(needle); at != std::string::npos; at = gLogText.find(needle, at + 1)) ++c; return c;}
static std::string dotted(const uint8_t a[4]) {char t[20]; snprintf(t, sizeof t, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]); return t;}
static void layerTest() {
    static const uint8_t me[4] = {10, 20, 30, 40}, router[4] = {10, 20, 30, 1}, pub[4] = {203, 0, 113, 7}, p172[4] = {172, 16, 5, 5},
                         p172out[4] = {172, 32, 5, 5}, p192[4] = {192, 168, 1, 1}, p11[4] = {11, 20, 30, 1};
    const Layers &L = gLayers;
    // DNS: 20 queries (16 rows), answers with records, without, with an error; the server shown, it is private
    for (unsigned i = 0; i < 20; ++i) frame(ip4(me, router, 17, udp(50000 + i, 53, dnsHeader(0x1000 + i, false, 0, 0))), true);
    CHECK(L.dnsQuery == 20 && countOf("wifi-net: w5 dns out query") == 16);
    CHECK(gLogText.find("w5 dns out query id 1000 to " + dotted(router)) != std::string::npos);
    CHECK(L.firstDnsMs == 0);
    // an HTTPS answer before any DNS answer: no internet line yet
    frame(ip4(pub, me, 6, tcp(443, 50999, 0x12)), false);
    CHECK(L.synAck[0] == 1 && L.firstHttpsMs != 0 && !L.internetSaid);
    frame(ip4(router, me, 17, udp(53, 50000, dnsHeader(0x1000, true, 0, 2))), false);
    frame(ip4(router, me, 17, udp(53, 50001, dnsHeader(0x1001, true, 0, 0))), false);
    frame(ip4(router, me, 17, udp(53, 50002, dnsHeader(0x1002, true, 3, 0))), false);
    frame(ip4(router, me, 17, udp(53, 50003, dnsHeader(0x1003, false, 0, 0))), false);   // not an answer (QR clear): not counted
    frame(ip4(router, me, 17, udp(53, 50004, dnsHeader(0x1004, true, 0, 1))), false, 14 + 20 + 8 + 11);   // cut inside the header: not read
    CHECK(L.dnsAnswer == 1 && L.dnsEmpty == 1 && L.dnsFail == 1 && L.firstDnsMs != 0);
    CHECK(gLogText.find("w5 dns in answer id 1000 from " + dotted(router) + " rcode 0 answers 2") != std::string::npos);
    CHECK(L.internetSaid && countOf("wifi-net: w5 internet: first DNS answer") == 1);   // the DNS answer completes it
    // TCP: a connect to a public address on 443 and 80, the answers, a reset; the public address only as a hash
    frame(ip4(me, pub, 6, tcp(51000, 443, 0x02)), true);
    CHECK(countOf("wifi-net: w5 internet: first DNS answer") == 1);
    frame(ip4(me, pub, 6, tcp(51001, 80, 0x02)), true);
    frame(ip4(me, pub, 6, tcp(51002, 8443, 0x02)), true);
    frame(ip4(me, pub, 6, tcp(51000, 443, 0x10)), true);   // a plain acknowledgement: not a connect
    CHECK(L.syn[0] == 1 && L.syn[1] == 1 && L.syn[2] == 1);
    frame(ip4(pub, me, 6, tcp(80, 51001, 0x12)), false);
    CHECK(L.synAck[1] == 1);
    frame(ip4(pub, me, 6, tcp(443, 51000, 0x12)), false);
    frame(ip4(pub, me, 6, tcp(443, 51000, 0x12)), false);
    CHECK(L.synAck[0] == 3 && countOf("wifi-net: w5 internet:") == 1);
    frame(ip4(pub, me, 6, tcp(443, 51000, 0x14)), false);
    frame(ip4(me, pub, 6, tcp(51002, 8443, 0x04)), true);
    CHECK(L.rstIn == 1 && L.rstOut == 1);
    char hashed[16]; snprintf(hashed, sizeof hashed, "ip#%08x", name_hash(pub, 4));
    CHECK(gLogText.find(std::string("w5 tcp out connect ") + hashed + " port 443") != std::string::npos);
    CHECK(gLogText.find(std::string("w5 tcp in accepted ") + hashed + " port 443") != std::string::npos);
    CHECK(gLogText.find(dotted(pub)) == std::string::npos);
    // private ranges: 172.16/12 and 192.168/16 shown, 172.32 and 11/8 hashed
    frame(ip4(me, p172, 6, tcp(52000, 22, 0x02)), true); frame(ip4(me, p192, 6, tcp(52001, 22, 0x02)), true);
    frame(ip4(me, p172out, 6, tcp(52002, 22, 0x02)), true); frame(ip4(me, p11, 6, tcp(52003, 22, 0x02)), true);
    CHECK(gLogText.find(dotted(p172)) != std::string::npos && gLogText.find(dotted(p192)) != std::string::npos);
    CHECK(gLogText.find(dotted(p172out)) == std::string::npos && gLogText.find(dotted(p11)) == std::string::npos);
    // the transmit path's 64-byte look at a full-size segment: the payload size comes from the IP header
    frame(ip4(me, pub, 6, tcp(51000, 443, 0x18), 1500), true);
    CHECK(L.segMaxOut == 1460);
    // QUIC
    frame(ip4(me, pub, 17, udp(53000, 443, std::vector<uint8_t>(30, 0xc3))), true);
    frame(ip4(pub, me, 17, udp(443, 53000, std::vector<uint8_t>(30, 0xc3))), false);
    CHECK(L.quicOut == 1 && L.quicIn == 1);
    // ICMP: an unreachable with frag-needed and its MTU; an echo; one sent
    std::vector<uint8_t> icmp(8 + 28, 0); icmp[0] = 3; icmp[1] = 4; icmp[6] = 0x05; icmp[7] = 0x78;
    frame(ip4(router, me, 1, icmp), false);
    icmp[1] = 1; frame(ip4(router, me, 1, icmp), false);   // host unreachable: not frag-needed
    std::vector<uint8_t> echo(8, 0); echo[0] = 0; frame(ip4(router, me, 1, echo), false); frame(ip4(me, router, 1, echo), true);
    CHECK(L.icmpIn == 3 && L.icmpOut == 1 && L.unreachIn == 2 && L.fragNeededIn == 1 && gLogText.find("code 4 from " + dotted(router) + " mtu 1400") != std::string::npos);
    // fragments: a first piece is still read, a later piece is not
    frame(ip4(pub, me, 6, tcp(443, 51000, 0x12), 0, 0x2000), false);
    CHECK(L.fragIn == 1 && L.synAck[0] == 4);
    frame(ip4(pub, me, 6, tcp(443, 51000, 0x12), 0, 0x00b9), false);
    CHECK(L.fragIn == 2 && L.synAck[0] == 4);
    // ARP: a reply in counts, a request does not
    std::vector<uint8_t> arp(42, 0); arp[12] = 8; arp[13] = 6; arp[21] = 2; frame(arp, false); arp[21] = 1; frame(arp, false);
    CHECK(L.arpReplyIn == 1 && L.arpReplyFirstMs != 0);
    // the rows
    log_layers();
    CHECK(gLogText.find("wifi-net: w5 dns queries 20 answers 1 empty 1 failed 1 | quic out 1 in 1") != std::string::npos);
    CHECK(gLogText.find("wifi-net: w5 tcp connect 443:1 80:1 other:5 accepted 443:4 80:1 other:0 reset in 1 out 1") != std::string::npos);
    CHECK(gLogText.find("wifi-net: w5 icmp in 3 out 1 unreachable 2 frag-needed 1 | fragments in 2 out 0") != std::string::npos);
    CHECK(gLogText.find("wifi-net: w5 tcp payload max in 0 out 1460 | arp replies 1") != std::string::npos);
    CHECK(gLogText.find("wifi-net: w5 requests (type:count/last result) 1:") != std::string::npos && gLogText.find(" 103:") != std::string::npos
          && gLogText.find(" 13:") != std::string::npos);
    CHECK(gLogText.find("wifi-net: w5 link on ") != std::string::npos);
    // each scan the daemon asked for: radio or cache, its time (the host clock is 0) and the networks seen
    CHECK(L.scans > 0 && gLogText.find("wifi-net: w5 scan 1: radio, done after ") != std::string::npos && gLogText.find(" networks") != std::string::npos);
    CHECK(gLogText.find(dotted(pub)) == std::string::npos);
    // QUIC only (W5 boot 1: Safari used QUIC, no TCP): a DNS answer then a QUIC answer gives the line, with no TCP frame at all
    gLayers = Layers{};
    frame(ip4(router, me, 17, udp(53, 50010, dnsHeader(0x2000, true, 0, 1))), false);
    CHECK(!L.internetSaid);
    frame(ip4(pub, me, 17, udp(443, 53001, std::vector<uint8_t>(30, 0xc3))), false);
    CHECK(L.internetSaid && countOf("wifi-net: w5 internet: first DNS answer") == 2);
    // and the other order: QUIC first, then the DNS answer
    gLayers = Layers{};
    frame(ip4(pub, me, 17, udp(443, 53002, std::vector<uint8_t>(30, 0xc3))), false);
    CHECK(!L.internetSaid);
    frame(ip4(router, me, 17, udp(53, 50011, dnsHeader(0x2001, true, 0, 1))), false);
    CHECK(L.internetSaid && countOf("wifi-net: w5 internet: first DNS answer") == 3);
    printf("PASS check-wifinet-w5 layers: DNS (16-row budget, answer/empty/error, cut header), TCP connects by port + accepted + resets, the "
           "internet line once, QUIC, ICMP frag-needed MTU, fragments, ARP replies, the 64-byte transmit look, private shown / public hashed\n");
}
#endif

#if defined(NW_WIFI_A7_TKIP_GROUP) && defined(NW_LAYER_LOG)
// ---- W5c A7: one row per join step (iOS request, association, handshake, DHCP), times and results only, and none with the A7 bits off
static std::vector<uint8_t> dhcpFrame(unsigned type, bool out) {
    static const uint8_t zero[4] = {0, 0, 0, 0}, all[4] = {255, 255, 255, 255}, server[4] = {10, 20, 30, 1};
    std::vector<uint8_t> body(240 + 4); body[0] = out ? 1 : 2; body[236] = 99; body[237] = 130; body[238] = 83; body[239] = 99;
    body[240] = 53; body[241] = 1; body[242] = (uint8_t)type; body[243] = 255;
    return ip4(out ? zero : server, all, 17, udp(out ? 68 : 67, out ? 67 : 68, body));
}
// ---- W5c A8: the DHCP hand-over to the kernel's [w5r] fallback hook: our own ACK (router in network order + lease time), our NAK,
// nothing for another client's ACK, nothing without the hook, and no log row of its own
static struct { unsigned calls, msg; uint32_t router, lease; } gHook;
static void fakeHook(unsigned msg, uint32_t router, uint32_t lease) { gHook.calls++; gHook.msg = msg; gHook.router = router; gHook.lease = lease; }
static std::vector<uint8_t> dhcpLease(unsigned type, const uint8_t chaddr[6], bool withRouter) {
    static const uint8_t all[4] = {255, 255, 255, 255}, server[4] = {10, 20, 30, 1};
    std::vector<uint8_t> body(240); body[0] = 2; memcpy(&body[28], chaddr, 6);
    body[236] = 99; body[237] = 130; body[238] = 83; body[239] = 99;
    const uint8_t opts[] = {53, 1, (uint8_t)type, 0, 1, 4, 255, 255, 255, 0, 3, 8, 10, 20, 30, 1, 10, 20, 30, 2, 51, 4, 0, 1, 81, 128, 6, 4, 10, 20, 30, 1, 255};
    const uint8_t noRouter[] = {53, 1, (uint8_t)type, 51, 4, 0, 0, 14, 16, 255};
    if (withRouter) body.insert(body.end(), opts, opts + sizeof opts); else body.insert(body.end(), noRouter, noRouter + sizeof noRouter);
    return ip4(server, all, 17, udp(67, 68, body));
}
static void a8LeaseHookTest() {
    const size_t logBefore = gLogText.size();
    uint8_t other[6]; memcpy(other, gMac, 6); other[5] ^= 0x5a;
    sheng_wifi_dhcp_hook = nullptr; gHook = {};
    frame(dhcpLease(5, gMac, true), false); CHECK(gHook.calls == 0);                 // no hook installed: nothing
    sheng_wifi_dhcp_hook = fakeHook;
    frame(dhcpLease(5, other, true), false); CHECK(gHook.calls == 0);                // another client's lease: nothing
    frame(dhcpLease(2, gMac, true), false); CHECK(gHook.calls == 0);                 // an offer is not a lease
    frame(dhcpLease(5, gMac, true), true); CHECK(gHook.calls == 0);                  // our own outgoing frame: nothing
    frame(dhcpLease(5, gMac, true), false);
    const uint8_t want[4] = {10, 20, 30, 1}; uint32_t wantBe; memcpy(&wantBe, want, 4);
    CHECK(gHook.calls == 1 && gHook.msg == 5 && gHook.router == wantBe && gHook.lease == 86400);   // the FIRST router, network order
    frame(dhcpLease(5, gMac, false), false); CHECK(gHook.calls == 2 && gHook.router == 0 && gHook.lease == 3600);
    frame(dhcpLease(6, gMac, true), false); CHECK(gHook.calls == 3 && gHook.msg == 6 && gHook.router == 0 && gHook.lease == 0);   // a NAK: type only
    frame(dhcpLease(6, other, false), false); CHECK(gHook.calls == 3);               // another client's NAK: nothing
    std::vector<uint8_t> cut = dhcpLease(5, gMac, true); frame(cut, false, cut.size() - 20); CHECK(gHook.calls == 4 && gHook.router == 0);   // cut options: no router
    sheng_wifi_dhcp_hook = nullptr;
    CHECK(gLogText.find("[w5r]") == std::string::npos && gLogText.find("hook", logBefore) == std::string::npos);
    printf("PASS check-wifinet A8 lease hook: own ACK (first router, network order, lease), own NAK; nothing for another client, an offer, "
           "an outgoing frame or no hook; a cut frame gives no router; no row of its own\n");
}
static void a7JoinTest(const uint8_t *key, uint32_t keyLen) {
    CHECK(gLogText.find("[w7j]") == std::string::npos);   // the A6 path (bits off): no join rows from the joins above
    frame(dhcpFrame(1, true), true); frame(dhcpFrame(5, false), false);
    CHECK(gLogText.find("[w7j]") == std::string::npos);
    nw_wifi_a7 = NW_WIFI_A7_FULL_IES | NW_WIFI_A7_TKIP_GROUP;
    // 1. accepted, keys, lease
    gStatus.state = NW_STA_IDLE; gFakeMs = 50001;   // odd: the module clock is never 0 (| 1)
    join("Mixed Router 24", key, keyLen, 10, 2, 0, "A7 mixed router");
    const unsigned seq = nw_wifi_join_seq; char want[120];
    snprintf(want, sizeof want, "wifi-net: [w7j] join %u: iOS request: keyed, handed to the supplicant", seq); CHECK(gLogText.find(want) != std::string::npos);
    gFakeMs += 40; nw_wifi_join_assoc_ms = nw_wifi_join_now_ms(); nw_wifi_join_assoc_status = 0;
    join_row_association(); join_row_association();   // the 1 s tick: once
    snprintf(want, sizeof want, "wifi-net: [w7j] join %u: association at +40 ms: status 0 (accepted)", seq); CHECK(countOf(want) == 1);
    gFakeMs += 300; gStatus.state = NW_STA_UP; on_connect_done(NW_RES_OK);
    snprintf(want, sizeof want, "wifi-net: [w7j] join %u: handshake at +340 ms: finished, port open (module result 0)", seq); CHECK(gLogText.find(want) != std::string::npos);
    gFakeMs += 500; frame(dhcpFrame(1, true), true); frame(dhcpFrame(3, true), true);
    gFakeMs += 20; frame(dhcpFrame(5, false), false); frame(dhcpFrame(5, false), false);
    snprintf(want, sizeof want, "wifi-net: [w7j] join %u: dhcp first request at +840 ms (type 1)", seq); CHECK(countOf(want) == 1);
    snprintf(want, sizeof want, "wifi-net: [w7j] join %u: dhcp lease at +860 ms", seq); CHECK(countOf(want) == 1);
    snprintf(want, sizeof want, "wifi-net: [w7j] join %u: association", seq); CHECK(countOf(want) == 1);
    // 2. the access point refuses the association (status 17)
    gStatus.state = NW_STA_IDLE; join("Mixed Router 24", key, keyLen, 10, 2, 0, "A7 refused");
    gFakeMs += 24; nw_wifi_join_assoc_ms = nw_wifi_join_now_ms(); nw_wifi_join_assoc_status = 17; on_connect_done(NW_RES_REJECTED);
    snprintf(want, sizeof want, "wifi-net: [w7j] join %u: association at +24 ms: status 17 (refused)", seq + 1); CHECK(gLogText.find(want) != std::string::npos);
    snprintf(want, sizeof want, "wifi-net: [w7j] join %u: handshake at +24 ms: failed (module result %d)", seq + 1, NW_RES_REJECTED); CHECK(gLogText.find(want) != std::string::npos);
    // 3. no answer at all, then a timeout; and a wrong key after an accepted association
    gStatus.state = NW_STA_IDLE; join("Mixed Router 24", key, keyLen, 10, 2, 0, "A7 silent");
    gFakeMs += 30000; on_connect_done(NW_RES_TIMEOUT);
    snprintf(want, sizeof want, "wifi-net: [w7j] join %u: association: no answer", seq + 2); CHECK(gLogText.find(want) != std::string::npos);
    snprintf(want, sizeof want, "wifi-net: [w7j] join %u: handshake at +30000 ms: failed: timeout", seq + 2); CHECK(gLogText.find(want) != std::string::npos);
    gStatus.state = NW_STA_IDLE; join("Mixed Router 24", key, keyLen, 10, 2, 0, "A7 wrong key");
    nw_wifi_join_assoc_ms = nw_wifi_join_now_ms(); on_connect_done(NW_RES_BAD_KEY);
    snprintf(want, sizeof want, "wifi-net: [w7j] join %u: handshake at +0 ms: failed: key refused", seq + 3); CHECK(gLogText.find(want) != std::string::npos);
    // 4. an open network
    gStatus.state = NW_STA_IDLE; join("Free Open", nullptr, 0, 0, 2, 0, "A7 open");
    snprintf(want, sizeof want, "wifi-net: [w7j] join %u: iOS request: open, handed to the supplicant", seq + 4); CHECK(gLogText.find(want) != std::string::npos);
    nw_wifi_a7 = 0; gStatus.state = NW_STA_IDLE;
    CHECK(!logHas("Mixed Router", 12) && !logHas("Free Open", 9));
}
#endif
int main() {
    makeAddressLike();
    static int fakeIf; gIf = reinterpret_cast<ifnet_t>(&fakeIf);   // en0 exists (post_link sets its flags; nothing else dereferences it here)
    // ---- 1. power and the plain getters
    uint32_t power[6] = {1, 1, 1, 0, 0, 0};
    CHECK(request(true, kPower, power, sizeof power) == 0 && gPowered == 1);
    uint32_t got[16]; memset(got, 0xee, sizeof got);
    CHECK(request(false, kPower, got, 24) == 0 && got[2] == 1);
    apple80211req back;
    CHECK(request(false, kState, nullptr, 0, 0, &back) == 0 && back.req_val == 0);   // idle
    CHECK(request(false, kOpMode, nullptr, 0, 0, &back) == 0 && back.req_val == 1);
    // short buffers: truncated to req_len, nothing written past it
    uint8_t small[8]; memset(small, 0xa5, sizeof small);
    CHECK(request(false, kPower, small, 4) == 0 && small[4] == 0xa5 && small[7] == 0xa5);
    uint8_t caps[16]; memset(caps, 0xa5, sizeof caps);
    CHECK(request(false, kCardCaps, caps, 3, 0, &back) == 0 && back.req_len == 12 && caps[3] == 0xa5);   // answer_bytes reports the full size
    CHECK(request(false, kScanResult, nullptr, 0) == EIO);   // no results yet
    CHECK(request(false, kSsid, small, sizeof small) == ENOENT && request(false, kBssid, small, sizeof small) == ENOENT);
    CHECK(request(false, 250, got, sizeof got) == EOPNOTSUPP && request(true, 250, got, sizeof got) == EOPNOTSUPP);

    // ---- 2. a fuzzed scan: SSIDs with hex digits, ':', '%' format characters, any byte; BSSIDs any value
    gBssCount = 40;
    for (int i = 0; i < gBssCount; ++i) {
        nw_bss_info &b = gBss[i]; memset(&b, 0, sizeof b);
        for (int k = 0; k < 6; ++k) b.bssid[k] = rnd();
        b.ssid_len = (uint8_t)(1 + rnd() % 32);
        static const char tricky[] = "0123456789abcdefABCDEF:%sn%x%%-";
        for (int k = 0; k < b.ssid_len; ++k) b.ssid[k] = i % 3 == 0 ? (uint8_t)rnd() : (uint8_t)tricky[rnd() % (sizeof tricky - 1)];
        if (i == 0) {b.ssid_len = 17; memcpy(b.ssid, gAddressLike, 17);}   // an SSID that looks like an address
        if (i == 1) {b.ssid_len = 8; memcpy(b.ssid, "%s%s%n%x", 8);}
        b.freq_mhz = i % 2 ? 5180 + 20 * (i % 4) : 2412 + 5 * (i % 11); b.signal_dbm = (int8_t)(-40 - i); b.beacon_int = 100; b.caps = 0x431;
        b.ie_len = 3; b.ie[0] = 0; b.ie[1] = 1; b.ie[2] = 'x';
    }
    uint8_t scanReq[0x80]; memset(scanReq, 0, sizeof scanReq);
    CHECK(request(true, kScanReq, scanReq, sizeof scanReq) == 0 && gScans == 1 && gWakes >= 1);
    on_scan_done();
    CHECK(!gKev.empty() && gKev.back() == kEvScanDone);
    scan_result *res = static_cast<scan_result *>(malloc(sizeof(scan_result)));
    for (int i = 0; i < gBssCount; ++i) {
        memset(res, 0, sizeof *res);
        CHECK(request(false, kScanResult, res, sizeof *res) == 0);
        CHECK(res->ssid_length == gBss[i].ssid_len && !memcmp(res->ssid, gBss[i].ssid, gBss[i].ssid_len) && !memcmp(res->bssid, gBss[i].bssid, 6));
    }
    CHECK(request(false, kScanResult, res, sizeof *res) == EIO);   // after the last record
    // a short scan buffer: no overrun
    on_scan_done();
    uint8_t *shortRes = static_cast<uint8_t *>(malloc(64 + 16)); memset(shortRes, 0xa5, 80);
    CHECK(request(false, kScanResult, shortRes, 64) == 0 && shortRes[64] == 0xa5 && shortRes[79] == 0xa5);
    free(shortRes);

    // ---- 3. joins: the canaries reach the fake module exactly and nowhere else
    static const char canary[] = "Canary-Pass:7f3a 9c%s%n";   // 23 bytes: ':' and format characters too
    const uint32_t cl = (uint32_t)strlen(canary);
    uint8_t padded[80]; memset(padded, 'z', sizeof padded); memcpy(padded, canary, cl);   // refusals read up to 65 bytes
    const uint8_t *cb = padded;
    join("HomeNetwork-5G", cb, cl, 10, true, 0, "WPA2 passphrase, 24A446 layout");
    CHECK(gConnects == 1 && gGotPass == canary && gGotSsid == "HomeNetwork-5G" && !gGotBssid);
    CHECK(gStatus.state == NW_STA_AUTH);
    CHECK(request(false, kState, nullptr, 0, 0, &back) == 0 && back.req_val == 2);
    gStatus.state = NW_STA_ASSOC;
    CHECK(request(false, kState, nullptr, 0, 0, &back) == 0 && back.req_val == 3);
    uint8_t ssidOut[40]; memset(ssidOut, 0, sizeof ssidOut);
    CHECK(request(false, kSsid, ssidOut, sizeof ssidOut, 0, &back) == 0 && back.req_len == 14 && !memcmp(ssidOut, "HomeNetwork-5G", 14));
    gStatus.state = NW_STA_UP; gStatus.signal_dbm = -50; memcpy(gStatus.bssid, gBss[2].bssid, 6);
    on_connect_done(NW_RES_OK);
    CHECK(request(false, kState, nullptr, 0, 0, &back) == 0 && back.req_val == 4);
    CHECK(request(false, kAssociateResult, nullptr, 0, 0, &back) == 0 && back.req_val == kAssocOk);
    CHECK((gIfFlags & IFF_RUNNING) != 0);
    uint32_t auth[4]; CHECK(request(false, kAuthType, auth, sizeof auth) == 0 && auth[2] == 0x10);
    CHECK(request(false, kCurrentNetwork, res, sizeof *res) == 0 && !memcmp(res->bssid, gBss[2].bssid, 6));
    // switching networks: the old link drains first, then the legacy layout with a 32-byte PMK (cipher 6): the module gets 64 hex digits
    uint8_t pmk[32]; for (int k = 0; k < 32; ++k) pmk[k] = (uint8_t)(0xc0 + k * 7);
    join("Office", pmk, 32, 6, false, 0, "PMK, legacy layout");
    CHECK(gDisconnects >= 1 && gConnects == 2 && gGotPass == hexOf(pmk, 32, false) && gGotSsid == "Office");
    // an open network
    gStatus.state = NW_STA_IDLE;
    join("Cafe Open", nullptr, 0, 0, true, 0, "open network");
    CHECK(gConnects == 3 && gGotPassNull);
    // the iPadOS 17 layout (856 bytes, W4 boot 2026-12-11): a WPA2 passphrase reaches the module exactly; the result as on the legacy path
    gStatus.state = NW_STA_IDLE;
    join("Phone Hotspot", cb, cl, 10, 2, 0, "WPA2 passphrase, iPadOS 17 layout");
    CHECK(gConnects == 4 && gGotPass == canary && gGotSsid == "Phone Hotspot" && !gGotBssid);
    gStatus.state = NW_STA_UP; gAssocEventBytes = -1; on_connect_done(NW_RES_OK);
    CHECK(gAssocEventBytes == 0);   // iPadOS 17: an empty association event, then the framework's get of the result (PLAN-wifi.md 3.2)
    CHECK(request(false, kAssociateResult, nullptr, 0, 0, &back) == 0 && back.req_val == kAssocOk);
    {   // the field positions from raw bytes, not from the struct: version at 0, the SSID length at 0x0c, the SSID at 0x10, the key length at
        // 0x3c, the cipher at 0x40, the key at +72 (0x48)
        uint8_t raw[856]; memset(raw, 0, sizeof raw);
        const uint32_t one = 1, sl = 4, kl = 9, ci = 10;
        memcpy(raw, &one, 4); memcpy(raw + 0x0c, &sl, 4); memcpy(raw + 0x10, "Lab5", 4);
        memcpy(raw + 0x3c, &kl, 4); memcpy(raw + 0x40, &ci, 4); memcpy(raw + 72, "rawpass-9", 9);
        gStatus.state = NW_STA_IDLE;
        CHECK(request(true, kAssociate, raw, sizeof raw) == 0 && gConnects == 5 && gGotSsid == "Lab5" && gGotPass == "rawpass-9");
        CHECK(request(true, kAssociate, raw, 855) == EINVAL && request(true, kAssociate, raw, 857) == EINVAL && gConnects == 5);
    }
    gStatus.state = NW_STA_IDLE;
    {
        const int c17 = gConnects;
        join("x", cb, cl, 10, 2, EINVAL, "iPadOS 17 layout, version 2", 2);
        join("x", cb, 7, 10, 2, EINVAL, "iPadOS 17 layout, passphrase of 7");
        join("x", cb, 64, 10, 2, EINVAL, "iPadOS 17 layout, passphrase of 64");
        join("x", pmk, 31, 6, 2, EINVAL, "iPadOS 17 layout, PMK of 31");
        join("x", cb, cl, 4, 2, EINVAL, "iPadOS 17 layout, unknown cipher");
        join("", cb, cl, 10, 2, EINVAL, "iPadOS 17 layout, empty SSID");
        join("0123456789abcdef0123456789abcdefX", cb, cl, 10, 2, EINVAL, "iPadOS 17 layout, SSID of 33");
        CHECK(gConnects == c17);
    }
    // refusals: nothing reaches the module
    gStatus.state = NW_STA_IDLE;
    const int before = gConnects;
    join("x", cb, cl, 10, true, 0, "control");   // a good one first
    gStatus.state = NW_STA_IDLE;
    join("x", cb, 7, 10, true, EINVAL, "passphrase of 7");
    join("x", cb, 64, 10, true, EINVAL, "passphrase of 64 (63 is the maximum)");
    join("x", pmk, 31, 6, true, EINVAL, "PMK of 31");
    join("x", cb, cl, 4, true, EINVAL, "unknown cipher");
    join("x", cb, 65, 10, true, EINVAL, "key longer than the field");
    join("", cb, cl, 10, true, EINVAL, "empty SSID");
    {   // wrong layout length and wrong version
        assoc_request27 raw27; memset(&raw27, 0, sizeof raw27);   // a well-formed legacy request, sent with a length of neither layout
        assoc_request *legacy = reinterpret_cast<assoc_request *>(&raw27);
        legacy->version = 1; legacy->network.ssid_length = 1; legacy->network.ssid[0] = 'x';
        CHECK(request(true, kAssociate, &raw27, 600) == EINVAL && request(true, kAssociate, &raw27, 591) == EINVAL);
        assoc_request27 v2; memset(&v2, 0, sizeof v2); v2.version = 2; v2.network.ssid_length = 1; v2.network.ssid[0] = 'x';
        CHECK(request(true, kAssociate, &v2, sizeof v2) == EINVAL);
        assoc_request27 big; memset(&big, 0, sizeof big); big.version = 1; big.network.ssid_length = 33;
        CHECK(request(true, kAssociate, &big, sizeof big) == EINVAL);
    }
    CHECK(gConnects == before + 1);
    // radio off: joins and scans refused, the state reads off
    CHECK(request(true, kDisassociate, nullptr, 0) == 0);
    uint32_t off[6] = {1, 1, 0, 0, 0, 0};
    CHECK(request(true, kPower, off, sizeof off) == 0 && gPowered == 0);
    CHECK(request(false, kPower, got, 24) == 0 && got[2] == 0);
    CHECK(request(false, kState, nullptr, 0, 0, &back) == 0 && back.req_val == 0);
    join("HomeNetwork-5G", cb, cl, 10, true, ENETDOWN, "radio off");
    CHECK(request(true, kScanReq, scanReq, sizeof scanReq) == ENETDOWN);
    CHECK(request(true, kPower, power, sizeof power) == 0 && gPowered == 1);
    // the counts
    CHECK(gRequestCount[kAssociate] >= 10 && gRequestCount[kScanResult] >= 40);

#if defined(NW_WIFI_A7_TKIP_GROUP) && defined(NW_LAYER_LOG)
    a7JoinTest(cb, cl);   // before the log search: the join rows go through it too
    a8LeaseHookTest();
#endif
    // ---- 4. the log: no canary in any form, no SSID, no BSSID
    const std::string canaryHex = hexOf(cb, cl, false), canaryHexUp = hexOf(cb, cl, true), pmkHex = hexOf(pmk, 32, false);
    CHECK(!logHas(canary, cl));
    CHECK(!logHas("Canary-Pass", 11) && !logHas("7f3a 9c", 7));
    CHECK(!logHas(canaryHex.data(), canaryHex.size()) && !logHas(canaryHexUp.data(), canaryHexUp.size()));
    CHECK(!logHas(pmkHex.data(), pmkHex.size()) && !logHas(pmkHex.data(), 16) && !logHas(pmk, 32) && !logHas(pmk, 8));
    CHECK(!logHas("HomeNetwork", 11) && !logHas("Office", 6) && !logHas("Cafe Open", 9) && !logHas("Phone Hotspot", 13) && !logHas("Lab5", 4));
    CHECK(!logHas("rawpass", 7));
    unsigned leaks = 0;
    for (int i = 0; i < gBssCount; ++i) {
        const nw_bss_info &b = gBss[i];
        if (b.ssid_len >= 6 && logHas(b.ssid, b.ssid_len)) {printf("FAIL: SSID %d (%u bytes) in the log\n", i, b.ssid_len); ++leaks;}
        char colon[18]; snprintf(colon, sizeof colon, "%02x:%02x:%02x:%02x:%02x:%02x", b.bssid[0], b.bssid[1], b.bssid[2], b.bssid[3], b.bssid[4], b.bssid[5]);
        const std::string plain = hexOf(b.bssid, 6, false);
        if (logHas(colon, 17) || logHas(plain.data(), 12) || logHas(b.bssid, 6)) {printf("FAIL: BSSID %d in the log\n", i); ++leaks;}
    }
    CHECK(leaks == 0);
    CHECK(gLogText.find(gAddressLike) == std::string::npos);
    // the rows that should be there
    CHECK(gLogText.find("wifi-net: join: layout 656, ssid length 14, bssid given 0, key length 23 cipher 10") != std::string::npos);
    CHECK(gLogText.find("wifi-net: join: layout 856, ssid length 13, bssid given 0, key length 23 cipher 10") != std::string::npos);
    CHECK(gLogText.find("wifi-net: scan result 1: ") != std::string::npos && gLogText.find(" h=") != std::string::npos);
    CHECK(gLogText.find("wifi-net: request ") != std::string::npos);
    free(res);
#ifdef NW_LAYER_LOG
    layerTest();
#endif
    if (failures) {printf("FAIL check-wifinet-w4: %d failures (%u log lines)\n", failures, gLogLines); return 1;}
    printf("PASS check-wifinet-w4: WifiNet request table on a fake module through if_ioctl (power, getters, short buffers, a %d-network fuzzed "
           "scan, joins: iPadOS 17 (856, raw field offsets) + 24A446 + legacy layouts, passphrase, PMK, open, 7 + 9 refusals, radio off); %u log lines hold no passphrase canary (raw, hex, "
           "PMK hex), no SSID and no BSSID, while the module received each key exactly\n", gBssCount, gLogLines);
    return 0;
}
