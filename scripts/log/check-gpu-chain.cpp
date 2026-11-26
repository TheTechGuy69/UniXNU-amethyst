// SPDX-License-Identifier: BSD-2-Clause-Patent
// End-to-end host test of the GPU probe's stage chain. The REAL AmethystGpuCxProbe.cpp (its cxThread, its gates, its glue) runs with the real GMU
// context kit, ArmSmmu4K, the command DB parser, ShengGmu and every stage guard, against ONE simulated physical address space seeded with the values
// this phone's logs read (G1/G2, G4a, G4b, G4c2). Built and run by check-gpu-chain.py (which writes the IOKit stub headers). One process per run:
//   check-gpu-chain <sheng-gpu-power value | absent>
// For every accepted mode it asserts that every earlier stage started, produced its PASS rows and finished before the next one started, that no later
// stage started, that the verdict is 1, that the register stores are exactly the stages' counts (4 G2, 17 G3c, 29 G4b, 164 G4d) and that no register
// changed behind the hooks.
#include "chain_host.h"
#include "AmethystGpuCxProbe.cpp"   // the probe itself (the runner's copy, with the two "dsb sy" barriers as host fences)

#define CHECK(x) do {if (!(x)) {std::fprintf(stderr, "check-gpu-chain.cpp:%d: %s\n--- probe log ---\n%s", __LINE__, #x, gLog.c_str()); std::exit(1);}} while (0)

// ---- the physical address space ----
struct Region {uint64_t base, bytes; bool registers; uint8_t *mem, *shadow;};
static Region gRegions[] = {
    {0x00152000ull, 0x1000, true, nullptr, nullptr}, {0x00171000ull, 0x1000, true, nullptr, nullptr},
    {0x03d00000ull, 0xe0000, true, nullptr, nullptr},                      // GPU block, GMU, RSCC, GPUCC, GPU SMMU (the windows overlap, as in hardware)
    {0x81c60000ull, 0x20000, false, nullptr, nullptr}, {0xe6440000ull, 0x2000000, false, nullptr, nullptr},
};
static std::string gLog;
void *chain_phys(uint64_t physical, uint64_t bytes) {
    for (Region &r : gRegions) if (physical >= r.base && bytes <= r.bytes && physical - r.base <= r.bytes - bytes) return r.mem + (physical - r.base);
    std::fprintf(stderr, "unmodelled physical range %llx + %llx\n", (unsigned long long)physical, (unsigned long long)bytes);
    std::exit(1);
}
static uint64_t phys_of(const void *p) {
    for (Region &r : gRegions) if (p >= r.mem && p < r.mem + r.bytes) return r.base + (static_cast<const uint8_t *>(p) - r.mem);
    std::fprintf(stderr, "register access outside the modelled space\n");
    std::exit(1);
}
static uint32_t &reg(uint64_t physical) {return *static_cast<uint32_t *>(chain_phys(physical, 4));}
static void poke(uint64_t physical, uint32_t v) {   // the simulated hardware's own changes: keep the shadow equal
    reg(physical) = v;
    for (Region &r : gRegions) if (r.registers && physical >= r.base && physical < r.base + r.bytes) std::memcpy(r.shadow + (physical - r.base), &v, 4);
}
static constexpr uint64_t CC = 0x03d90000ull, SMMU = 0x03da0000ull, GMU = 0x03d37000ull, RSCC = 0x03d50000ull;
static constexpr uint64_t GCC = 0x00171000ull, VOTE = 0x00152000ull;
struct Store {uint64_t at; uint64_t value; unsigned bytes;};
static std::vector<Store> gStoresSeen;
static bool gCxOn, gReleased;
static unsigned gPllReads;
static uint32_t dtcm_version_offset() {return ag4d_core_offset(REG_GMU_CM3_DTCM_START + 0xff8);}

static uint32_t hw_read(uint64_t at) {
    if (at == CC + 0x90bc || at == CC + 0x9008 || at == CC + 0x9010) return 0;                 // never retain the enable bit (G4b/G4c logs)
    if (at == CC + 0x0 && (reg(CC + 0x4) & 1) && ++gPllReads >= 2) return reg(at) | 0x80000000u; // PLL0 lock
    if ((at == CC + 0x93ec || at == CC + 0x9318) && (reg(at) & 1)) poke(at, reg(at) & ~1u);      // RCG UPDATE self-clears
    if (gReleased && at == GMU + ag4d_core_offset(REG_GMU_CM3_FW_INIT_RESULT))                  // ShengGmu.c's rule on the loaded version word
        return reg(GMU + dtcm_version_offset()) <= 0x20010004u ? 0xbabefaceu : 0x100u;
    if (at == GMU + GPB_GMU_AO_COUNTER_L) poke(at, reg(at) + 420);
    return reg(at);
}
static void hw_write(uint64_t at, uint32_t v) {
    if (at >= SMMU + 0x20000 && (at & 0xfff) == 0x58) {poke(at, reg(at) & ~v); return;}         // context FSR: write one to clear
    if (at >= SMMU + 0x20000 && (at & 0xfff) == 0x10) v |= 0x60;                                // TCR2.TBI reads 1
    if (at >= SMMU + 0x20000 && (at & 0xfff) == 0x000) v &= ~0x1000u;                           // SCTLR.ASIDPNE reads 0
    if (at == CC + 0x9080) {
        if (!(v & 1)) {gCxOn = true; poke(at, 0xf8228800u); poke(CC + 0x9094, 0x80000202u); poke(CC + 0x90d4, 0x00002001u);
                       poke(GCC + 0x10, 0x00000003u); poke(GCC + 0x15c, 0x00300003u); return;}
    }
    if (at == CC + 0x7000 && (v & 1)) {poke(at, 0x00000001u); return;}
    if (at == CC + 0x90bc || at == CC + 0x9008 || at == CC + 0x9010) return;
    poke(at, v);
    if (at == GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) gReleased = v == 0;
    if (at == GMU + ag4d_core_offset(REG_GMU_HFI_CTRL_INIT) && v == 1) poke(GMU + ag4d_core_offset(REG_GMU_HFI_CTRL_STATUS), 1);
}
uint32_t chain_read32(uintptr_t address) {return hw_read(phys_of(reinterpret_cast<const void *>(address)));}
void chain_write32(uintptr_t address, uint32_t value) {
    const uint64_t at = phys_of(reinterpret_cast<const void *>(address));
    gStoresSeen.push_back({at, value, 4});
    hw_write(at, value);
}
// The kit's direct SMMU adapter (the probe wraps it with the G3c guard).
static int smmu_read32(void *, size_t at, uint32_t *v) {CHECK(at <= 0x40000 - 4 && !(at & 3)); *v = hw_read(SMMU + at); return 0;}
static int smmu_read64(void *, size_t at, uint64_t *v) {CHECK(at <= 0x40000 - 8 && !(at & 7)); *v = hw_read(SMMU + at) | (uint64_t)hw_read(SMMU + at + 4) << 32; return 0;}
static int smmu_write32(void *, size_t at, uint32_t v) {CHECK(at <= 0x40000 - 4 && !(at & 3)); gStoresSeen.push_back({SMMU + at, v, 4}); hw_write(SMMU + at, v); return 0;}
static int smmu_write64(void *, size_t at, uint64_t v) {
    CHECK(at <= 0x40000 - 8 && !(at & 7));
    gStoresSeen.push_back({SMMU + at, v, 8});
    poke(SMMU + at, (uint32_t)v); poke(SMMU + at + 4, (uint32_t)(v >> 32));
    return 0;
}
static int smmu_barrier(void *) {return 0;}
extern "C" ArmSmmu4KStatus ArmSmmu4KBindMmio(ArmSmmu4KMmio *mmio, ArmSmmu4KIo *io) {
    CHECK(mmio && io && mmio->bytes == 0x40000 && phys_of(const_cast<unsigned char *>(mmio->mapping)) == SMMU);
    *io = ArmSmmu4KIo{nullptr, 0x40000, smmu_read32, smmu_read64, smmu_write32, smmu_write64, smmu_barrier};
    return ArmSmmu4KSuccess;
}
IOReturn NativeAdrenoQueryCpu4K(NativeAdrenoCpuState *state) {*state = {}; return kIOReturnSuccess;}
IOReturn NativeAdrenoMaintainOwnedPages(void *, size_t, NativeAdrenoCacheOperation) {return kIOReturnSuccess;}
// the rest of NativeAdrenoCpu.cpp (cache maintenance and page attributes): nothing to do on the host, as in the kit's test_gmuctx.cpp
IOReturn NativeAdrenoSetPagesCacheMode(const NativeAdrenoPhysicalSpan *spans, size_t count, bool) {return spans && count ? kIOReturnSuccess : kIOReturnBadArgument;}
IOReturn NativeAdrenoReassertWriteCombined(const NativeAdrenoPhysicalSpan *, size_t, uint32_t *reset) {if (reset) *reset = 0; return kIOReturnSuccess;}
IOReturn NativeAdrenoMaintainPhysicalPages(uint64_t, size_t, NativeAdrenoCacheOperation) {return kIOReturnSuccess;}
bool NativeAdrenoPagesUncached(const NativeAdrenoPhysicalSpan *, size_t) {return false;}
void NativeAdrenoNotePhase(unsigned, size_t) {}

// ---- kernel services ----
void IOLog(const char *format, ...) {
    char line[1024];
    va_list ap; va_start(ap, format); std::vsnprintf(line, sizeof line, format, ap); va_end(ap);
    gLog += line;
}
static const char *gArg;
int PE_parse_boot_argn(const char *name, void *out, int bytes) {
    if (std::strcmp(name, "sheng-gpu-power") || !std::strcmp(gArg, "absent") || bytes != 4) return 0;
    const uint32_t v = static_cast<uint32_t>(std::strtoul(gArg, nullptr, 0));
    std::memcpy(out, &v, 4);
    return 1;
}
static unsigned gThreads;
int kernel_thread_start(void (*body)(void *, wait_result_t), void *argument, thread_t *thread) {
    *thread = reinterpret_cast<thread_t>(1); ++gThreads;
    body(argument, 0);
    return KERN_SUCCESS;
}

// ---- seeds ----
// The AOP command DB, in the format of upstream's ShengGmuGen8HostTests.c fixture, with 16-entry rails, so that the parser and the startup builder
// give the facts V39 / the G4a log recorded (checked through the probe's own V39 mask: 1fff).
static void seed_command_db() {
    uint8_t *db = static_cast<uint8_t *>(chain_phys(0x81c60000ull, 0x20000));
    std::memset(db, 0, 0x20000);
    auto put16 = [&](unsigned at, uint32_t v) {db[at] = (uint8_t)v; db[at + 1] = (uint8_t)(v >> 8);};
    auto put32 = [&](unsigned at, uint32_t v) {put16(at, v & 0xffff); put16(at + 2, v >> 16);};
    put32(0, 1); put32(4, 0x0c0330db);
    put16(8, 3); put16(10, 0); put16(12, 0x100); put16(14, 3);        // ARC: entries at 144, aux at 400
    put16(24, 5); put16(26, 72); put16(28, 0x200); put16(30, 4);      // BCM: entries at 216, aux at 656
    static const char *const names[7] = {"gfx.lvl", "mx.lvl", "cx.lvl", "SH0", "MC0", "ACV", "CN0"};
    static const uint32_t addresses[7] = {0x30000, 0x30010, 0x30020, 0x50000, 0x50004, 0x50008, 0x50030};
    static const uint16_t rails[3][16] = {{0, 56, 64, 128, 192, 224, 256, 320, 384, 416, 432},
                                          {0, 48, 56, 64, 128, 192, 224, 256, 288, 320, 352, 384, 400, 416, 432},
                                          {0, 48, 64, 128, 192}};
    for (unsigned i = 0; i < 7; ++i) {
        const unsigned entry = i < 3 ? 144 + 24 * i : 216 + 24 * (i - 3);
        std::memcpy(db + entry, names[i], std::strlen(names[i])); put32(entry + 16, addresses[i]);
        if (i < 3) {put16(entry + 20, 32); put16(entry + 22, 32 * i); for (unsigned j = 0; j < 16; ++j) put16(400 + 32 * i + 2 * j, rails[i][j]);}
        else if (i < 6) {put16(entry + 20, 8); put16(entry + 22, 8 * (i - 3));
                         put32(656 + 8 * (i - 3), 1000); put16(656 + 8 * (i - 3) + 4, 1); db[656 + 8 * (i - 3) + 6] = (uint8_t)(i - 3);}
        else {put16(entry + 20, 0); put16(entry + 22, 24);}
    }
}
static void seed() {
    for (Region &r : gRegions) {
        r.mem = static_cast<uint8_t *>(std::aligned_alloc(4096, r.bytes));
        std::memset(r.mem, r.base == 0xe6440000ull ? 0xa5 : 0, r.bytes);
        if (r.registers) {r.shadow = static_cast<uint8_t *>(std::malloc(r.bytes)); std::memset(r.shadow, 0, r.bytes);}
    }
    poke(GCC + 0x4, 1); poke(GCC + 0x10, 0x80000003u); poke(GCC + 0x18, 0x82000001u); poke(GCC + 0x15c, 0x82300003u); poke(VOTE, 0x0060257fu);
    static const uint32_t cc[][2] = {{0x9080, 0x0022f801}, {0x9094, 0x2800010a}, {0x7000, 0x80000000}, {0x90d4, 0x80002001}, {0x0, 0x100}, {0x18, 1},
        {0x931c, 0x100000}, {0x93f0, 0x100000}, {0x942c, 1}, {0x9478, 0x100505}, {0x90e4, 1}, {0x90e8, 1}, {0x93a4, 1}, {0x9064, 0x80000001},
        {0x93a8, 1}, {0x9004, 1}, {0x90cc, 1}, {0x900c, 0x80000000}, {0x9060, 0x80000000}, {0x9068, 0x80000000}, {0x90c0, 0x80000000}};
    for (const auto &e : cc) poke(CC + e[0], e[1]);
    poke(SMMU + 0x00, 0x002a0406); poke(SMMU + 0x20, 0x4c017e18); poke(SMMU + 0x24, 0x40000016); poke(SMMU + 0x28, 0x00005511);
    for (unsigned i = 0; i < 24; ++i) poke(SMMU + 0xc00 + 4 * i, 0x00020000);
    poke(GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET), 1);
    poke(GMU + ag4d_core_offset(REG_GMU_CM3_CFG), 0x4052);
    poke(GMU + dtcm_version_offset(), 0x1a628811);   // leftover TCM bits, as G4c2 read; the load overwrites it
    poke(RSCC + GPB_RSCC_SEQ_BUSY_DRV0, 0);
    seed_command_db();
}

// ---- what each stage must show ----
struct Stage {unsigned mode; const char *name, *start; const char *pass[4];};
static const Stage kStages[] = {
    {AGC_MODE_POWER, "G2", "GPU-CX: pre gcc", {"writes=4 powered=1 verdict=0", "gfsr=00000000 smr n=24 valid=0 reads=53"}},
    {AGC_MODE_POOL, "pool", "GPU-CX: stage 6 (pool", {"pool words=4194304 pattern_bad=0 zero_bad=0"}},
    {AGC_MODE_G3C, "G3c", "GPU-CX: g3c bank", {"g3c s7 ready st=0", "g3c guard stores=17 prefix=15/15 refused=0 recovering=0 tlbi=2 sync=2"}},
    {AGC_MODE_G4A, "G4a", "GPU-CX: g4a read-only", {"g4a v39 match=1fff of 1fff"}},
    {AGC_MODE_G4B, "G4b", "GPU-CX: g4b gmu clocks on", {"g4b clk on step=8 ok writes=29", "g4b guard stores=29 next=34/34 refused=0"}},
    {AGC_MODE_G4C, "G4c2", "GPU-CX: g4c read-only", {"offmask=0", "g4c gmu gate=ok reset=00000001 hfi=00000000"}},
    {AGC_MODE_G4D, "G4d", "GPU-CX: g4d firmware load", {"g4d load ok phase=7 hash=1 reset_ok=0 fw_ready=1 hfi_ready=1 init=00000100 hfi=00000001",
        "g4d reassert CM3 reset: readback=00000001 verified=1",
        "g4d guard stores=164 next=163/163 refused=0 extra_reset=0 released=1 post_pass=1 reads_refused=0"}},
};
static_assert(sizeof kStages / sizeof *kStages == AGC_MODE_MAX - AGC_MODE_POWER + 1, "a mode was added: give its stage a row (start line and PASS rows) here");

int main(int argc, char **argv) {
    CHECK(argc == 2);
    gArg = argv[1];
    seed();
    amethyst_gpu_read_start();
    const bool absent = !std::strcmp(gArg, "absent");
    const unsigned mode = absent ? 0 : static_cast<unsigned>(std::strtoul(gArg, nullptr, 0));
    if (mode < AGC_MODE_POWER || mode > AGC_MODE_MAX) {   // absent/0: nothing; anything else: refused. No thread, no store.
        CHECK(!gThreads && gStoresSeen.empty());
        if (mode == 0) CHECK(amethyst_gpu_read_verdict == 0 && gLog.empty());
        else CHECK(amethyst_gpu_read_verdict == -20 && gLog.find("refused (this build: modes 3 to") != std::string::npos);
        std::printf("mode %s: %s, no thread, no store\n", gArg, mode ? "refused" : "off");
        return 0;
    }
    size_t done = 0;   // log position after the previous stage's last PASS row
    for (const Stage &s : kStages) {
        CHECK(s.mode == AGC_MODE_POWER + static_cast<unsigned>(&s - kStages));
        const size_t start = gLog.find(s.start);
        if (s.mode > mode) {
            if (start != std::string::npos) {std::fprintf(stderr, "mode %u ran the later stage %s\n", mode, s.name); CHECK(false);}
            continue;
        }
        if (start == std::string::npos || start < done) {std::fprintf(stderr, "mode %u: stage %s did not run, or ran out of order\n", mode, s.name); CHECK(false);}
        done = start;
        for (const char *row : s.pass) {
            if (!row) continue;
            const size_t at = gLog.find(row, start);
            if (at == std::string::npos) {std::fprintf(stderr, "mode %u: stage %s did not pass: no \"%s\"\n", mode, s.name, row); CHECK(false);}
            if (at + std::strlen(row) > done) done = at + std::strlen(row);
        }
    }
    CHECK(gThreads == 1 && amethyst_gpu_read_verdict == 1);
    char last[96];
    std::snprintf(last, sizeof last, "writes=4 smmu_stores=%u verdict=1 ", mode >= AGC_MODE_G3C ? 17u : 0u);
    CHECK(gLog.find(last, done) != std::string::npos);
    CHECK(gLog.find("REFUSED") == std::string::npos);
    // stores that reached the simulated bus, in stage order
    const size_t want_g2 = 4, want_g3c = mode >= AGC_MODE_G3C ? 17 : 0, want_g4b = mode >= AGC_MODE_G4B ? 29 : 0, want_g4d = mode >= AGC_MODE_G4D ? 164 : 0;
    CHECK(gStoresSeen.size() == want_g2 + want_g3c + want_g4b + want_g4d);
    size_t i = 0;
    for (size_t n = 0; n < want_g2; ++n, ++i) CHECK(gStoresSeen[i].at == CC + agc_stores[n].offset && gStoresSeen[i].value == agc_stores[n].value);
    for (size_t n = 0; n < want_g3c; ++n, ++i) CHECK(gStoresSeen[i].at >= SMMU && gStoresSeen[i].at < SMMU + 0x40000);
    for (size_t n = 0; n < want_g4b; ++n, ++i) CHECK(gStoresSeen[i].at == VOTE || (gStoresSeen[i].at >= CC && gStoresSeen[i].at < CC + 0x9800));
    for (size_t n = 0; n < want_g4d; ++n, ++i) CHECK((gStoresSeen[i].at >= GMU && gStoresSeen[i].at < GMU + 0x68000) || (gStoresSeen[i].at >= 0x03d00000 && gStoresSeen[i].at < 0x03d10000));
    if (want_g4d) CHECK(gStoresSeen.back().at == GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET) && gStoresSeen.back().value == 1);
    for (Region &r : gRegions) if (r.registers) CHECK(!std::memcmp(r.mem, r.shadow, r.bytes));   // nothing was stored behind the hooks
    if (std::getenv("CHAIN_LOG")) std::fputs(gLog.c_str(), stdout);
    std::printf("mode %u: stages", mode);
    for (const Stage &s : kStages) if (s.mode <= mode) std::printf(" %s", s.name);
    std::printf(" ran in order and passed; stores G2=%zu G3c=%zu G4b=%zu G4d=%zu; verdict 1\n", want_g2, want_g3c, want_g4b, want_g4d);
    return 0;
}
