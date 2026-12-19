// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of the RTC read: the REAL AmethystRtc.cpp (boot argument, thread, maps, store site) against a model of the SPMI arbiter that rejects every
// opcode except EXT_READL and every channel except the RTC's. Includes mutants' targets: see check-rtc.py.
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "chain_rtc_host.h"
#include "AmethystRtc.cpp"
#define CHECK(x) do {if (!(x)) {std::fprintf(stderr, "check-rtc.cpp:%d: %s\n%s", __LINE__, #x, gLog.c_str()); std::exit(1);}} while (0)

static std::string gLog;
static uint32_t mCore[ART_CORE_BYTES / 4], gObsMem[ART_OBS_BYTES / 4];
static std::vector<uint32_t> mFb(1220u * 2712u);
static std::vector<std::pair<uintptr_t, uint32_t>> gStores;
static std::string gFault;
static unsigned gArgPresent, gArg, gThreads, gMaps, gReleases;
static uint32_t gTime = 0x2c;                            // 44: a counter that started at power-on
static uint64_t gEpoch, gCalendar = 12345;
static unsigned gEpochPresent, gSets;
static std::string gOffsetText;
static unsigned gOffsetPresent;
void clock_set_calendar_microtime(clock_sec_t s, clock_usec_t u);
void clock_get_calendar_microtime(clock_sec_t *s, clock_usec_t *u);
static const unsigned kApid = 37, kApid2 = 50;
static bool gTwo;

void IOLog(const char *f, ...) {char b[512]; va_list a; va_start(a, f); std::vsnprintf(b, sizeof b, f, a); va_end(a); gLog += b;}
void IODelay(unsigned) {}
int PE_current_console(PE_Video *v) {*v = PE_Video{0xe3940000ul, 0, 1220 * 4, 1220, 2712, 32}; return 0;}
void clock_set_calendar_microtime(clock_sec_t s, clock_usec_t u) {CHECK(!u); ++gSets; gCalendar = s;}
void clock_get_calendar_microtime(clock_sec_t *s, clock_usec_t *u) {*s = gCalendar; *u = 0;}
int PE_parse_boot_argn(const char *name, void *out, int bytes) {
    if (!std::strcmp(name, "amethyst-epoch")) {
        if (!gEpochPresent || bytes != 8) return 0;
        std::memcpy(out, &gEpoch, 8); return 1;
    }
    if (std::strcmp(name, "amethyst-rtc") || !gArgPresent || bytes != 4) return 0;
    std::memcpy(out, &gArg, 4); return 1;
}
int PE_parse_boot_arg_str(const char *name, char *out, int bytes) {
    if (std::strcmp(name, "amethyst-rtc-offset") || !gOffsetPresent) return 0;
    std::snprintf(out, bytes, "%s", gOffsetText.c_str()); return 1;
}
int kernel_thread_start(void (*body)(void *, wait_result_t), void *arg, thread_t *t) {++gThreads; *t = reinterpret_cast<thread_t>(1); body(arg, 0); return KERN_SUCCESS;}
IODeviceMemory *IODeviceMemory::withRange(uint64_t base, uint64_t bytes) {
    CHECK((base == ART_CORE_PHYS && bytes == ART_CORE_BYTES) || (base == ART_OBS_PHYS && bytes == ART_OBS_BYTES) || (base == 0xe3940000ull && bytes == 1220ull * 4 * 2712));
    return new IODeviceMemory{base, bytes};
}
IOMemoryMap *IODeviceMemory::map(IOOptionBits options) {
    if (base == ART_CORE_PHYS) CHECK(options & kIOMapReadOnly);
    if (gFault == "map" && base == ART_OBS_PHYS) return nullptr;
    ++gMaps;
    void *p = base == ART_CORE_PHYS ? static_cast<void *>(mCore) : base == ART_OBS_PHYS ? static_cast<void *>(gObsMem) : static_cast<void *>(mFb.data());
    return new IOMemoryMap{reinterpret_cast<uint64_t>(p), bytes};
}
uint32_t art_host_read(uintptr_t at) {
    const uint32_t *p = reinterpret_cast<const uint32_t *>(at);
    CHECK((p >= mCore && p < mCore + ART_CORE_BYTES / 4) || (p >= gObsMem && p < gObsMem + ART_OBS_BYTES / 4));
    return *p;
}
void art_host_write(uintptr_t at, uint32_t command) {
    const bool second = reinterpret_cast<uint32_t *>(at) == gObsMem + kApid2 * 8;
    CHECK(reinterpret_cast<uint32_t *>(at) == gObsMem + kApid * 8 || (second && gTwo));   // only the RTC's own observer channels
    const unsigned used = second ? kApid2 : kApid;
    CHECK((command >> 27) == 1u);                                                // only EXT_READL: no write, reset, sleep or shutdown opcode
    gStores.push_back({at, command});
    const unsigned reg = (command >> 4) & 0xff, length = (command & 7) + 1;
    CHECK((reg == 0x46 && length == 1) || (reg == 0x48 && (length == 4 || length == 1)));
    uint32_t status = 1, data = 0;
    if (reg == 0x46) data = gFault == "disabled" ? 0x00 : 0x80;
    else if (length == 4) data = gTime;
    else data = gTime & 0xff;
    if (gFault == "denied" || gFault == "set-read-failed" || gFault == "off-read-failed") status = 1 | 4;
    if (gFault == "timeout") status = 0;
    if (gFault == "failed-time" && length == 4) status = 1 | 2;
    if ((gFault == "carry-once" && gStores.size() == 3) || (gFault == "carry-always" && reg == 0x48 && length == 1)) data = 0;
    if (gFault == "two-first-denied" && !second) status = 1 | 4;
    if (gFault == "two-both-denied") status = 1 | 4;
    if (gFault == "two-first-timeout" && !second) status = 0;
    gObsMem[used * 8 + 2] = status;
    gObsMem[used * 8 + 6] = data;
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    gFault = argv[1];
    mCore[0] = gFault == "old-arbiter" ? 0x50000000u : 0x70000000u;
    mCore[1] = 64;
    for (unsigned i = 0; i < 64; ++i) mCore[0x800 + i] = (0x100u + i) << 8;
    if (gFault != "no-apid") mCore[0x800 + kApid] = ART_PPID << 8;
    gTwo = gFault.rfind("two-first", 0) == 0 || gFault == "two-apids" || gFault == "two-both-denied" || gFault == "three-apids";
    if (gTwo) mCore[0x800 + kApid2] = ART_PPID << 8;
    if (gFault == "three-apids") mCore[0x800 + 60] = ART_PPID << 8;
    gArgPresent = gFault != "absent" && gFault != "off-implied";   // off-implied: no amethyst-rtc, the offset turns the reader on
    gArg = gFault == "zero" || gFault == "off-zero" ? 0 : gFault == "two" ? 2 : 1;
    const bool stamped = gFault.rfind("set", 0) == 0 || gFault == "epoch-old" || gFault == "epoch-far" || gFault == "epoch-zero";
    gEpochPresent = stamped;
    gEpoch = gFault == "epoch-old" ? 1700000000ull : gFault == "epoch-far" ? 2100000000ull : gFault == "epoch-zero" ? 0 : 1795785567ull;
    if (gFault == "set") gTime = 80732;                 // the counter plays no part in the time
    if (gFault == "busy") amethyst_spmi_busy = 1;      // G8c: another SPMI user holds the lock for the whole bounded wait
    // G7a: the offset cases: an unstamped image (epoch 0) unless the name says stamped
    const bool offsets = gFault.rfind("off", 0) == 0;
    uint64_t gOffset = 0;
    uint32_t gFloor = 0;
    if (offsets) {   // the offset learned on 2026-11-28 before the restart, and a re-learned one after it (counter 7366)
        gOffsetPresent = 1;
        gOffset = gFault == "off-far" ? 2082758400ull - 100 : gFault == "off-wrap" ? 9999999999ull : gFault.rfind("off-relearned", 0) == 0 ? 1795840000ull : 1795704989ull;
        gFloor = gFault.rfind("off-relearned", 0) == 0 ? 7366 : 80578;
        gTime = gFault == "off-low" ? 80577 : gFault == "off-floor" ? 80578 : gFault == "off-restarted" ? 7366 : gFault == "off-relearned" ? 7400 :
                gFault == "off-relearned-restart" ? 7000 : gFault == "off-wrap" ? 1800000000u : 129338;
        char text[32];
        std::snprintf(text, sizeof text, "%010llu-%010u", static_cast<unsigned long long>(gOffset), gFloor);
        gOffsetText = gFault == "off-placeholder" || gFault == "off-implied" || gFault == "off-zero" ? "0000000000-0000000000" : gFault == "off-malformed" ? "1795704989+0000080578" : gFault == "off-short" ? "1795704989" : gFault == "off-long" ? std::string(text) + "0" : text;
        gEpochPresent = 1;
        gEpoch = gFault == "off-stamped" ? 1795785567ull : 0;
    }
    amethyst_rtc_start();
    amethyst_rtc_start();                                                        // a second call does nothing
    const art_result &r = amethyst_rtc_result;
    if (gFault == "absent" || gFault == "zero" || gFault == "two" || gFault == "off-zero") {   // off-zero: amethyst-rtc=0 wins over the offset
        CHECK(!gThreads && !gMaps && gStores.empty() && !amethyst_rtc_verdict);
        std::printf("rtc %s: no thread, no map, no store\n", argv[1]);
        return 0;
    }
    int want = 1;
    size_t stores = 3;
    if (gFault == "map" || gFault == "old-arbiter" || gFault == "no-apid" || gFault == "three-apids") {want = -152; stores = 0;}
    else if (gFault == "two-apids") stores = 3;
    else if (gFault == "two-first-denied") stores = 4;
    else if (gFault == "two-both-denied") {want = -153; stores = 2;}
    else if (gFault == "two-first-timeout") {want = -154; stores = 1;}
    else if (gFault == "denied") {want = -153; stores = 1;}
    else if (gFault == "failed-time") {want = -153; stores = 2;}
    else if (gFault == "timeout") {want = -154; stores = 1;}
    else if (gFault == "disabled") {want = -155; stores = 1;}
    else if (gFault == "busy") {want = -160; stores = 0;}
    else if (gFault == "carry-once") stores = 5;
    else if (gFault == "carry-always") {want = -156; stores = 5;}
    else if (gFault == "set-read-failed" || gFault == "off-read-failed") {want = -153; stores = 1;}
    else if (offsets) {}
    else CHECK(gFault == "ok" || gFault == "set" || gFault == "set-limit" || gFault == "epoch-zero" || gFault == "epoch-old" || gFault == "epoch-far");
    const bool sets = gFault == "set" || gFault == "set-limit" || gFault == "set-read-failed";   // a failed read does not gate the clock
    if (offsets) {
        const bool by = gFault == "off" || gFault == "off-floor" || gFault == "off-relearned";
        const uint64_t expect = gFault == "off-stamped" ? 1795785567ull : by ? gOffset + gTime : 0;
        CHECK(gSets == (expect ? 1u : 0u) && amethyst_rtc_wall == expect && gCalendar == (expect ? expect : 12345u));
        CHECK(gLog.find(expect ? "(clock set)" : "(clock not set)") != std::string::npos);
        char line[96];
        std::snprintf(line, sizeof line, "(offset %llu + counter %u, floor %u)", static_cast<unsigned long long>(gOffset), gTime, gFloor);
        CHECK((gLog.find(line) != std::string::npos) == by && (gLog.find("clock=2 ") != std::string::npos) == by);
        if (gFault == "off-low" || gFault == "off-restarted" || gFault == "off-relearned-restart")
            CHECK(gLog.find("clock=-158") != std::string::npos && gLog.find("below the learned floor") != std::string::npos);
        if (gFault == "off-placeholder" || gFault == "off-implied") CHECK(gLog.find("no offset learned yet") != std::string::npos && gLog.find("clock=0 ") != std::string::npos);
        if (gFault == "off-malformed" || gFault == "off-long" || gFault == "off-short") CHECK(gLog.find("clock=-160") != std::string::npos);
        CHECK((gLog.find("AMETHYST RTC: learn ") != std::string::npos) == (gFault == "off-stamped"));
        if (gFault == "off-stamped") CHECK(gLog.find("learn amethyst-rtc-offset=1795656229-0000129338\n") != std::string::npos);
        if (gFault == "off-far" || gFault == "off-wrap") CHECK(gLog.find("clock=-157") != std::string::npos);
        if (gFault == "off-read-failed") CHECK(gLog.find("clock=-159") != std::string::npos);
        CHECK(amethyst_rtc_verdict == want && gStores.size() == stores);
        std::printf("rtc %s: verdict %d, %zu read commands, clock %s\n", argv[1], want, stores, expect ? by ? "by offset" : "by stamp" : "not set");
        return 0;
    }
    CHECK(gSets == (sets ? 1u : 0u) && amethyst_rtc_wall == (sets ? gEpoch : 0u) && gCalendar == (sets ? gEpoch : 12345u));
    CHECK((gLog.find("AMETHYST RTC: learn ") != std::string::npos) == (sets && want == 1));   // only a stamped boot with a good read teaches
    if (gFault == "epoch-old" || gFault == "epoch-far") CHECK(gLog.find("clock=-157") != std::string::npos);
    if (gFault == "two-apids") CHECK(r.apid == kApid && !r.channel_index);
    if (gFault == "two-first-denied") CHECK(r.apid == kApid2 && r.channel_index == 1 && r.first_status == 5 && r.raw == gTime);
    CHECK(gLog.find(sets ? "(clock set)" : "(clock not set)") != std::string::npos);
    CHECK(gThreads == 1 && amethyst_rtc_verdict == want && gStores.size() == stores && r.stores == stores && !r.refused);
    CHECK(amethyst_spmi_busy == (gFault == "busy" ? 1u : 0u));   // G8c: released on every exit; another holder's lock left alone
    static const uint32_t order[5] = {ART_CMD_CONTROL, ART_CMD_TIME, ART_CMD_LSB, ART_CMD_TIME, ART_CMD_LSB};
    for (size_t i = 0; i < gStores.size(); ++i) {
        const size_t probes = gFault == "two-first-denied" || gFault == "two-both-denied" ? 1 : 0;   // one extra control read
        CHECK(gStores[i].second == (i < probes ? order[0] : order[i - probes]));
    }
    if (want == 1) CHECK(r.raw == gTime && gLog.find("raw=") != std::string::npos);
    if (gFault == "ok") CHECK(gLog.find("raw=44 (0000002c)") != std::string::npos);
    uint64_t w = 1;
    CHECK(art_wall(1795785567ull, &w) == 0 && w == 1795785567ull && art_wall(0, &w) == -157 && !w && art_wall(ART_WALL_MAX, &w) == -157);
    // the guard itself: wrong channel, wrong value, a sixth store, no unique APID
    art_result g = {};
    g.apids[0] = kApid; g.apid_matches = 1;
    CHECK(!ag_rtc_allow(&g, kApid * 0x20 + 4, ART_CMD_CONTROL)); g.refused = 0;
    CHECK(!ag_rtc_allow(&g, kApid * 0x20, ART_CMD_CONTROL & 0x07ffffffu)); g.refused = 0;   // opcode 0 = EXT_WRITEL
    CHECK(!ag_rtc_allow(&g, kApid * 0x20, ART_CMD_TIME)); g.refused = 0;                    // out of order
    g.stores = ART_MAX_STORES; CHECK(!ag_rtc_allow(&g, kApid * 0x20, ART_CMD_CONTROL)); g.refused = 0;
    g.stores = 0; g.apid_matches = 3; CHECK(!ag_rtc_allow(&g, kApid * 0x20, ART_CMD_CONTROL)); g.refused = 0;
    g.apid_matches = 1; g.channel_index = 1; CHECK(!ag_rtc_allow(&g, 0, ART_CMD_CONTROL));
    std::printf("rtc %s: verdict %d, %zu read commands\n", argv[1], want, stores);
    return 0;
}
