// SPDX-License-Identifier: BSD-2-Clause-Patent
// End-to-end host test of the GPU probe's stage chain. The REAL AmethystGpuCxProbe.cpp (its cxThread, its gates, its glue) runs with the real GMU
// context kit, ArmSmmu4K, the command DB parser, ShengGmu and every stage guard, against ONE simulated physical address space seeded with the values
// this phone's logs read (G1/G2, G4a, G4b, G4c2). Built and run by check-gpu-chain.py (which writes the IOKit stub headers). One process per run:
//   check-gpu-chain <sheng-gpu-power value | absent>
// For every accepted mode it asserts that every earlier stage started, produced its PASS rows and finished before the next one started, that no later
// stage started, that the verdict is 1, that the register stores are exactly the stages' counts (4 G2, 17 G3c, 29 G4b, 164 G4d, 168 G4e, 173 G4f, 185 G5-0 and G5a; G5b adds 18; G5d adds hw_init's 203; G5e's CP start is checked against a software CP; G5f's calls against a TrustZone model) and that no register
// changed behind the hooks.
#include "chain_host.h"
#include "check-gpu-db-fixture.h"
#include "AmethystGpuCxProbe.cpp"   // the probe itself (the runner's copy, with the two "dsb sy" barriers as host fences)

#define CHECK(x) do {if (!(x)) {std::fprintf(stderr, "check-gpu-chain.cpp:%d: %s\n--- probe log ---\n%s", __LINE__, #x, gLog.c_str()); std::exit(1);}} while (0)

// ---- the physical address space ----
struct Region {uint64_t base, bytes; bool registers; uint8_t *mem, *shadow;};
static Region gRegions[] = {
    {0x00152000ull, 0x1000, true, nullptr, nullptr}, {0x00171000ull, 0x1000, true, nullptr, nullptr},
    {0x03d00000ull, 0xe0000, true, nullptr, nullptr},                      // GPU block, GMU, RSCC, GPUCC, GPU SMMU (the windows overlap, as in hardware)
    {0x81c60000ull, 0x20000, false, nullptr, nullptr}, {0xe6440000ull, 0x2000000, false, nullptr, nullptr},
    {0xe3940000ull, 0xca0000, false, nullptr, nullptr},                    // the firmware framebuffer, 1220 x 2712
    {0x9ea9a000ull, 0x2000, false, nullptr, nullptr},                      // gpu_microcode_region
    {0x0c229000ull, 0x1000, true, nullptr, nullptr},                       // G7d-1: tsens1's TM window (read only)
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

// The GMU's side of the HFI queues (payload 4 at its pool address): on a doorbell, answer every new host command on the response queue.
static constexpr uint64_t HFI_PHYS = 0xe744b000ull;
static unsigned gDoorbells;
static unsigned gNoReply;      // fault runs: the command number (1..4) the GMU never answers
static bool gStuckReset;       // fault runs: CM3_SYSRESET reads 0 after the stage's reset assert
// G4f fault runs
static bool gVoteError, gNoAck, gGxStuckOff, gGxDrops, gFaultAfterOob;
static unsigned gOobSet, gOobClear, gRbbmReads;
// G5-0 fault runs
static bool gNotIdle, gNoHaltAck, gSlumberError, gCxBusy, gNoRscSleep, gGxStaysOn;
// G5a: the survey's GPU-block reads (allowed only with GX on and the request held)
static unsigned gSurveyGpuReads, gSurveyCxReads;
// G5b fault runs
static bool gCorruptSqe;                 // G5c fault run: a byte of the SQE buffer changes when it is cleaned to memory
static const void *gCleanedPtr;
static size_t gCleanedBytes;
static bool gGlobalFault, gBadTcr, gSlotTaken, gS2crTaken;   // the slot faults appear only after the earlier stages (which would refuse them)
static unsigned gBank0Stores, gBank0Outside;
static unsigned gMyMode;
// G5d: hw_init's stores, kept apart; before each one the log must name it, be flushed, and the screen must show it
static std::vector<std::pair<uint64_t, uint32_t>> gHwStores;
static size_t gFlushedBytes;                 // log length at the last successful flush
static unsigned gFlushCalls, gHwReads;
static bool gFlushFails, gFlushBusy, gNoLog, gNoScreen, gGxDropsMid, gGmuFaultMid;
static unsigned gIgnoreWrites;               // read-back fault runs: how many checked registers drop their write
static bool in_hwinit() {return gMyMode >= AGC_MODE_G5D && gCleanedPtr && gOobSet == 1 && !gOobClear && amethyst_gpu_g5d_guard.enabled;}
// G5e: a software command processor. It reads the ring and writes fences and scratch in "memory" (the arrays below), which the CPU's mappings reach
// only through cache maintenance: an uncleaned ring is invisible to it, an unread-invalidated page keeps the CPU's old value.
static std::vector<std::pair<uint64_t, uint32_t>> gCpStores;
struct Cached {uint32_t dram[0x2000], seen[0x2000];};
static Cached gRingMem, gMemptrsMem, gScratchMem;
static bool gNoCp, gNopHang, gMemLost, gMemHang, gCpFault, gSmmuFault, gHangBit, gNotIdle18, gDropOnce, gDropAlways, gGmuFaultCp;
static unsigned gDropStatus, gDrops, gCpPackets;
static constexpr uint64_t GPU0 = 0x03d00000ull;
// G5f: TrustZone's side, the power-up page and the metadata page as TrustZone sees them (memory, not the CPU's caches)
static Cached gPwrupMem, gMetaMem;
static std::vector<std::pair<uint32_t, uint32_t>> gZapStores;
static std::vector<uint64_t> gSmcSeen;
static unsigned gSecureExit, gSetup, gAuth, gZapReads;
static std::string gZapFault;
// G6a: the render target as the CP and DRAM see it, its fault run, the write-pointer stores, and the RTC start (its own test is check-rtc.py)
static uint32_t gRtDram[AG6A_WORDS], gRtSeen[AG6A_WORDS];
static std::string gG6Fault;
static std::vector<uint32_t> gG6Stores;
// G6b: the 2D engine's registers as the ring set them, what it drew but has not cleaned out of its cache, its fault run and the write-pointer stores
static std::string gG7Fault;
static std::vector<uint32_t> gG7Stores;
static std::vector<std::pair<uint32_t, uint32_t>> g2dRegs, g2dCcu;
static unsigned gBlits;
// G6c: its fault run, its write-pointer stores, and what the hold saw
static std::string gG8Fault;
static std::vector<uint32_t> gG8Stores;
static unsigned gHoldSleeps;
static size_t gLogAtDraw;
static constexpr uint64_t FB = 0xe3940000ull;
static bool gConsole, gQuietArg;              // a console that writes into the band; amethyst-gpu-quiet=1 (else =0, or absent)
static bool gQuietAbsent;                      // G7b: the default
static int gGuardsArg = -1;                    // G7d-1: amethyst-gpu-guards; -1 absent
static int gHoldArg = -1;                      // amethyst-gpu-hold; -1 absent
static int gLiveArg = -1;                      // G7f-1: amethyst-gpu-live; -1 absent
static int gWsyncArg = -1;                     // G7f-1d: amethyst-gpu-wptr-sync; -1 absent
static unsigned gG7kSlots, gG7kSlotsVerdict, gG7kSlotsSync, gG7iDiagLeak;   // G7f-1d: slot rows written, with the verdict in them, with the sync counters
static int gTwiceArg = -1;                     // G7f-1e: amethyst-gpu-wptr-twice; -1 absent
static unsigned gG7lMapChecked, gG7lFenceNow, gG7lFenceNoForward;   // G7f-1g: the map idle at 20 s (1 never stopped in 3000 polls, 2 stopped); the fence reader with the forward (1 read, 2 not) and without it (1 refused, 2 read, 3 no ring)
static unsigned gG7kSlotsTwice, gG7kTwiceSeen, gG7kPowerCalls;   // G7f-1e: slot rows with the twice counters; second WPTR stores; hook calls made
static std::string gG7iFault;                  // G7f-1: what the stand-ins of AmethystGpuLive.cpp report ("" = all well)
static unsigned gG7iBoards, gG7iSelfs, gG7iForwards, gG7iDiags, gG7iDiagStuck, gG7iDiagEnd, gG7iDiagDead;
static unsigned gHoldRevotes;   // W3: doorbell stores in the hold (each one a re-vote the guard passed)
static unsigned gG7iDiagZero;   // W3: calls at t = 0
static uint32_t gThermalVote[4];   // W3: the vote the GMU saw after the drop (t 101) and after the return (t 121)
static constexpr uint64_t G7I_PROCESS_TTBR0 = (16ull << 48) | 0x81234000ull;
static std::string gHoldFault;                 // G7d-1: what the simulated hardware does during the hold
// G7e-1: what the accelerator stand-in does ("kext", "parent", "window", "attach": that step fails; "open": an open is served; "hang": the
// driver counts a hang; "noticks": no hangcheck thread). gG7gReads etc.: the simulated readers and openers during the hold.
static std::string gG7gFault;
static unsigned gG7fPublished;                 // G7d-3: native_adreno_publish calls (stand-in below)
static unsigned gG7gLoads, gG7gRegistered, gG7gReads, gG7gNameReads, gG7gOpens, gG7gServed, gG7gHangChecks, gG7gReports;
static bool gG7gEndScreen;                      // the hold's last screen (G7D DONE/STOP) was on the framebuffer when G7e-1's end rows began
static uint32_t gG7gOpenType[2];
static unsigned gHoldSeconds;                  // IOSleep(1000) calls seen while holding
static int gVerdictInHold = 99;                // amethyst_gpu_read_verdict at the first hold second (the Home press gate)
static constexpr uint64_t TSENS = 0x0c229000ull;
static void tsens_set(unsigned sensor, uint32_t status) {poke(TSENS + 0xa0 + 4 * sensor, status);}
static unsigned gFirstReadSleeps;              // G7f-1f: IOSleep(2) calls between first temperature reads
static int gMhzArg = -1;                       // amethyst-gpu-level; -1 absent
static int gWifiArg = -1;                       // W4b: amethyst-wifi (-1 absent); =7 in the trust-w4 runs (the add-on carries the supplicant)
static int gLogDbgArg = 1;                     // W3 log diet: amethyst-gpu-logdbg (-1 absent); the cases from before W3 run with =1 (their periodic rows)
static bool gHoldNoReply;                      // W3 thermal: the GMU answers nothing inside the hold (live-thermal-noreply)
static uint32_t gHoldVote[2];                  // W3: the last re-vote inside the hold (level, bandwidth)
static uint32_t gVoteSeen[2];                  // the level and bandwidth index the GMU was asked for
static int gLogArg = 2;                       // amethyst-gpu-log; -1 absent. Earlier cases run at 2: every line and flush as before G7a
static bool gGxFlushSeen;                     // a log flush after the "before the first GX request" line
static uint64_t gHwHash = 1469598103934665603ull;   // every device write and SMC, in order: the same at every log level
static void hash_device(uint64_t a, uint64_t b) {for (uint64_t v : {a, b}) for (int i = 0; i < 8; ++i) gHwHash = (gHwHash ^ (v >> (8 * i) & 255)) * 1099511628211ull;}
static uint32_t reg2d(uint32_t r) {for (auto it = g2dRegs.rbegin(); it != g2dRegs.rend(); ++it) if (it->first == r) return it->second; return 0xdeadbeefu;}
static unsigned gRtcStarts;
extern "C" void amethyst_rtc_start(void) {++gRtcStarts;}
static void cp_run(uint32_t wptr);
// G7d-2: a GPU address of the client test's buffers to host memory, as the SMMU would: through the VM's mapping record (permissions: a write to
// the read-only IB would fault), the buffer's physical span, and a leaf in the VM's page tables for that page. Anything else is a CHECK.
static const volatile uint32_t *g7e_resolve(uint64_t iova, bool write) {
    for (const auto &b : gG7eBo) {
        if (!b.memory || iova < b.iova || iova + 4 > b.iova + b.memory->bytes()) continue;
        NativeAdrenoVm *vm = gGpuContext->vm();
        uint64_t base = 0, leaf = 0, physical = 0;
        size_t bytes = 0;
        unsigned permissions = 0;
        const uint64_t h = vm->handleAt(iova);
        CHECK(h && vm->describe(h, &base, &bytes, &permissions) == kIOReturnSuccess && base == b.iova && (permissions & 1u) && (!write || (permissions & 2u)));
        const size_t offset = static_cast<size_t>(iova - b.iova);
        for (size_t s = 0; s < b.memory->spanCount(); ++s) {
            const NativeAdrenoPhysicalSpan &sp = b.memory->spans()[s];
            if (offset >= sp.offset && offset < sp.offset + sp.bytes) physical = (sp.physical + offset - sp.offset) & ~0xfffull;
        }
        CHECK(physical && vm->leafPhysical(physical, &leaf));
        return reinterpret_cast<volatile uint32_t *>(static_cast<uint8_t *>(b.memory->descriptor()->raw) + offset);
    }
    CHECK(false);
    return nullptr;
}
static void check_screen(const char *l1, const char *l2);
static void check_announced(bool write, unsigned number, const char *where, uint32_t offset, uint32_t value);
static void hfi_answer() {
    CHECK(reg(GMU + ag4d_core_offset(REG_GMU_HFI_QTBL_ADDR)) == 0x60008000u && !(reg(GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) & 1));
    uint32_t *m = static_cast<uint32_t *>(chain_phys(HFI_PHYS, 0x4000));
    uint32_t *h2f = m + 6, *f2h = m + 18;
    while (h2f[10] != h2f[11]) {
        const uint32_t header = m[1024 + h2f[10]], count = (header >> 8) & 255;
        if (header == AG4F_VOTE_HEADER) {gVoteSeen[0] = m[1024 + h2f[10] + 2]; gVoteSeen[1] = m[1024 + h2f[10] + 3];}
        if (gG7dHolding && (header & 0xfffffu) == (AG4F_VOTE_HEADER & 0xfffffu)) {gHoldVote[0] = m[1024 + h2f[10] + 2]; gHoldVote[1] = m[1024 + h2f[10] + 3];}   // W3: a re-vote (its own sequence)
        h2f[10] = (h2f[10] + ((count + 3) & ~3u)) % 1024;
        if (gDoorbells == gNoReply || (gHoldNoReply && gG7dHolding)) continue;
        uint32_t *out = m + 2048 + f2h[11];
        out[0] = (3u << 8) | 0x7e; out[1] = header; out[2] = (gVoteError && gDoorbells == 5) || (gSlumberError && gDoorbells == 6) ? 5 : 0; out[3] = 0xfafafafa;
        f2h[11] = (f2h[11] + 4) % 1024;
        poke(GMU + AG4F_INTR_INFO, reg(GMU + AG4F_INTR_INFO) | 1u);   // MSGQ: a reply is queued
    }
}
extern "C" int proc_selfpid(void) {return 0;}
extern "C" volatile uint32_t native_adreno_unstick[15];   // NativeAdrenoSubmit.cpp: [0] stall stage 1 (TLBIALL + write pointer), [4] stage 3 (bus halt)   // the kernel task (G7d-2: the client core logs who asks)
static unsigned gTimerReads;
static std::string gG7eFault;                  // G7d-2: what the simulated CP does with the client's jobs
static unsigned gG7eSubmits, gG7eIbs;
static bool gG7fLate;           // G7e-1b: during the rounds through the service the CP starts a job one poll late
static uint32_t gG7fPending;     // the write pointer it has not run yet
static std::string gG7fFault;                  // G7d-3: "publish": native_adreno_publish fails; "stuck"/"wrong": what the CP does with the service's jobs
static uint32_t hw_read(uint64_t at) {
    if (at == GPU0 + 0x239c || at == GPU0 + 0x23a0) {++gTimerReads; return at == GPU0 + 0x239c ? 0x1000u + 19u * gTimerReads : 0u;}   // CP_ALWAYS_ON_COUNTER
    if (at == CC + 0x90bc || at == CC + 0x9008 || at == CC + 0x9010) return 0;                 // never retain the enable bit (G4b/G4c logs)
    if (at == CC + 0x0 && (reg(CC + 0x4) & 1) && ++gPllReads >= 2) return reg(at) | 0x80000000u; // PLL0 lock
    if ((at == CC + 0x93ec || at == CC + 0x9318) && (reg(at) & 1)) poke(at, reg(at) & ~1u);      // RCG UPDATE self-clears
    if (gReleased && at == GMU + ag4d_core_offset(REG_GMU_CM3_FW_INIT_RESULT))                  // ShengGmu.c's rule on the loaded version word
        return reg(GMU + dtcm_version_offset()) <= 0x20010004u ? 0xbabefaceu : 0x100u;
    if (gStuckReset && gDoorbells >= 4 && !gReleased && at == GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) return 0;
    if (at == GMU + AG5F_FENCE_STATUS) return gDropStatus;
    if (amethyst_gpu_g5f_guard.enabled && amethyst_gpu_g5f_guard.list_reads <= AG5G_LIST_READS && !gSmcSeen.size() && amethyst_gpu_g5f_guard.list_reads > gZapReads &&
        at == GPU0 + 4ull * ag5g_list_register(amethyst_gpu_g5f_guard.list_reads - 1)) {
        gZapReads = amethyst_gpu_g5f_guard.list_reads;
        char l1[AG5S_COLS + 1], l2[AG5S_COLS + 1];
        std::snprintf(l1, sizeof l1, "G5F LIST R %03u/%u", gZapReads, AG5G_LIST_READS);
        std::snprintf(l2, sizeof l2, "GPU %05X", static_cast<unsigned>(at - GPU0));
        check_screen(l1, l2);
        gPhysSize = 0x80000000ull;   // from here on the zap region is outside "kernel memory", as on the phone
        if (gZapFault == "gx-drops-list" && gZapReads == 50) poke(GMU + AG4F_PWR_CLK_STATUS, 3);
        return reg(at);
    }
    if (in_hwinit() && ((at < 0x03d40000ull && at >= 0x03d00000ull && ag5e_read_listed(GPB_WIN_GPU, static_cast<uint32_t>(at - 0x03d00000ull))) || at == GMU + AG5E_XOCLK0 ||
                        at == GMU + gpb_hw_check[7][1])) {
        const bool gpu = at < 0x03d40000ull;
        CHECK(!(reg(GMU + AG4F_PWR_CLK_STATUS) & 3u) || gGxDropsMid);
        check_announced(false, ++gHwReads, gpu ? "gpu" : "gmu", static_cast<uint32_t>(at - (gpu ? 0x03d00000ull : GMU)), 0);
        return reg(at);
    }
    if (gMyMode >= AGC_MODE_G5A) {
        for (unsigned i = 0; i < AG5A_READS; ++i)
            if (ag5a_regs[i].space == AG5A_GPU && at == 0x03d00000ull + ag5a_regs[i].offset && gOobSet == 1 && !gOobClear && gRbbmReads >= 4 && !gCleanedPtr) {
                CHECK(!(reg(GMU + AG4F_PWR_CLK_STATUS) & 3u));
                ++gSurveyGpuReads;
                return reg(at);
            }
        if (at == AG5A_CX_PHYS + 0x1000 || at == AG5A_CX_PHYS + 0x1014) {CHECK(gOobSet == 1 && !gOobClear && !(reg(GMU + AG4F_PWR_CLK_STATUS) & 3u)); ++gSurveyCxReads;}
    }
    for (unsigned i = 0; i < 4; ++i)
        if (at == 0x03d00000ull + ag4f_rbbm[i]) {
            CHECK(!(reg(GMU + AG4F_PWR_CLK_STATUS) & 3u));   // reading the GPU block with GX off can hang the bus
            if (++gRbbmReads == 4 && gGxDrops) poke(GMU + AG4F_PWR_CLK_STATUS, 3);
        }
    if (at == GMU + GPB_GMU_AO_COUNTER_L) poke(at, reg(at) + 420);
    return reg(at);
}
static void hw_write(uint64_t at, uint32_t v) {
    hash_device(at, v);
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
    if (at == GMU + ag4d_core_offset(REG_GMU_HFI_CTRL_INIT) && v == 1) poke(GMU + ag4d_core_offset(REG_GMU_HFI_CTRL_STATUS), 1);   // stays set after a reset (G4d log)
    if (at == 0x03d00000ull + AG5_GBIF_HALT) poke(0x03d00000ull + AG5_GBIF_HALT_ACK, gNoHaltAck ? 0 : v ? 3 : 0);
    if (at == GMU + AG5_RSCC_CONTROL_REQ && v == 1) {
        if (!gNoRscSleep) poke(RSCC + AG5_RSC_STATUS0, AG5_RSC_SLEEP_BIT);
        if (!gGxStaysOn) poke(GMU + AG4F_PWR_CLK_STATUS, 3);
    }
    if (at == GMU + AG4F_INTR_CLR) poke(GMU + AG4F_INTR_INFO, reg(GMU + AG4F_INTR_INFO) & ~v);
    if (at == GMU + AG4E_DOORBELL) {
        if (v == 1) {++gDoorbells; hfi_answer();}
        else if (v == AG4F_OOB_SET) {
            CHECK(gAgLog >= 2u || gNoLog || gGxFlushSeen);   // below level 2 the log is flushed before GX is requested
            ++gOobSet;
            if (!gNoAck) poke(GMU + AG4F_INTR_INFO, reg(GMU + AG4F_INTR_INFO) | AG4F_OOB_ACK);
            if (!gNoAck && !gGxStuckOff) poke(GMU + AG4F_PWR_CLK_STATUS, 0);
            if (gFaultAfterOob) poke(GMU + AG4F_AO_STATUS, 1);
        } else {CHECK(v == AG4F_OOB_CLEAR); ++gOobClear;}
    }
}
uint32_t chain_read32(uintptr_t address) {return hw_read(phys_of(reinterpret_cast<const void *>(address)));}
void chain_write32(uintptr_t address, uint32_t value) {
    const uint64_t at = phys_of(reinterpret_cast<const void *>(address));
    // G7d-1: no store during the hold, none ever into TSENS. W3 (and G7f-2e): the one exception is the GMU doorbell for a re-vote the guard
    // passed just now (ag5_allow counted it in revote_rung): exactly one store per passed re-vote.
    if (gG7dHolding && at == GMU + AG4E_DOORBELL && value == 1u && amethyst_gpu_g5_guard.revote_rung == gHoldRevotes + 1u) ++gHoldRevotes;
    else CHECK(!gG7dHolding && !(at >= TSENS && at < TSENS + 0x1000));
    if (amethyst_gpu_g5f_guard.enabled && at >= GPU0 && at < GPU0 + 0x40000) {
        const uint32_t offset = static_cast<uint32_t>(at - GPU0);
        CHECK(gOobSet == 1 && !gOobClear && !(reg(GMU + AG4F_PWR_CLK_STATUS) & 3u) && offset != AG5G_TRUST);
        const ag5g_guard &g = amethyst_gpu_g5f_guard;
        const bool repeat = offset == AG5F_WPTR && !gZapStores.empty() && gZapStores.back().first == offset;
        gZapStores.push_back({offset, value});
        if (!repeat) {
            char l1[AG5S_COLS + 1], l2[AG5S_COLS + 1];
            if (g.exit_stored) std::snprintf(l1, sizeof l1, "G5F %s", offset == AG5F_WPTR ? "SECURE EXIT" : "GMEM");
            else std::snprintf(l1, sizeof l1, "G5F LIST W %02u/%u", g.apertures, AG5G_APERTURES);
            std::snprintf(l2, sizeof l2, "GPU %05X = %08X", offset, value);
            check_screen(l1, l2);
            if (g.exit_stored && !gFlushFails && gAgLog) {   // logged and flushed before the store
                char line[64];
                std::snprintf(line, sizeof line, "g5f store gpu %05x = %08x\n", offset, value);
                const size_t pos = gLog.rfind(line);
                CHECK(pos != std::string::npos && gFlushedBytes >= pos + std::strlen(line));
            }
        }
        hw_write(at, value);
        if (offset == AG5F_WPTR) cp_run(value);
        return;
    }
    if (amethyst_gpu_g7e_guard.enabled && !gG7fClosed && at >= GPU0 && at < GPU0 + 0x40000) {   // G7d-2/3: only the write pointer gets here (g7eStore's fence);
        // once closed (G7d-3, after the hold) the probe's own power-down stores follow through their own guard
        CHECK(at == GPU0 + AG7E_WPTR && gOobSet == 1 && !gOobClear && !(reg(GMU + AG4F_PWR_CLK_STATUS) & 3u));
        static bool second; static uint32_t first;   // G7f-1e: amethyst-gpu-wptr-twice: the same value once more, right after; not a job
        if (second) {CHECK(gG7kWptrTwice && value == first && reg(at) == value); second = false; ++gG7kTwiceSeen; hw_write(at, value); return;}
        if (gG7kWptrTwice) {second = true; first = value;}
        ++gG7eSubmits;
        hw_write(at, value);
        if (gG7fLate) {gG7fPending = value; return;}   // G7e-1b: the service's jobs run while its first poll is already looking (as on the phone)
        cp_run(value);
        return;
    }
    if (amethyst_gpu_g6c_guard.enabled && at >= GPU0 && at < GPU0 + 0x40000) {
        const uint32_t offset = static_cast<uint32_t>(at - GPU0);
        CHECK(gOobSet == 1 && !gOobClear && !(reg(GMU + AG4F_PWR_CLK_STATUS) & 3u) && offset == AG5F_WPTR && value == AG6C_RING_USED && gG7Stores.size() == 1);
        if (gG8Stores.empty()) {
            const size_t pos = gLog.rfind("g6c store gpu 0201c = 0000014a\n");
            CHECK(!gAgLog || pos != std::string::npos);
            if (!gFlushFails && gAgLog) CHECK(gFlushedBytes >= pos);
            // the band was adopted before the store: black
            const uint32_t *fb = static_cast<const uint32_t *>(chain_phys(FB, 4));
            if (!(gConsole && !gQuietArg))   // a console left on writes here, as on the phone
                for (unsigned y = AG6C_FIRST_ROW; y <= AG6C_LAST_ROW; y += 37) for (unsigned x = 0; x < 1220; x += 53) CHECK(!fb[y * 1220 + x]);
        }
        gG8Stores.push_back(value);
        if (gG8Fault == "dropped-always" || (gG8Fault == "dropped-once" && gG8Stores.size() == 1)) {gDropStatus = 1; return;}
        gDropStatus = 0;
        gLogAtDraw = gLog.size();
        hw_write(at, value);
        cp_run(value);
        return;
    }
    if (amethyst_gpu_g6b_guard.enabled && at >= GPU0 && at < GPU0 + 0x40000) {
        const uint32_t offset = static_cast<uint32_t>(at - GPU0);
        CHECK(gOobSet == 1 && !gOobClear && !(reg(GMU + AG4F_PWR_CLK_STATUS) & 3u) && offset == AG5F_WPTR && value == AG6B_RING_USED && gG6Stores.size() == 1);
        if (gG7Stores.empty()) {
            const size_t pos = gLog.rfind("g6b store gpu 0201c = 00000075\n");
            CHECK(!gAgLog || pos != std::string::npos);
            if (!gFlushFails && gAgLog) CHECK(gFlushedBytes >= pos);
            check_screen("G6B 2D FILL", "WPTR 117 COLOR FFC08040");
        }
        gG7Stores.push_back(value);
        if (gG7Fault == "dropped-always" || (gG7Fault == "dropped-once" && gG7Stores.size() == 1)) {gDropStatus = 1; return;}
        gDropStatus = 0;
        hw_write(at, value);
        cp_run(value);
        return;
    }
    if (amethyst_gpu_g6a_guard.enabled && at >= GPU0 && at < GPU0 + 0x40000) {
        const uint32_t offset = static_cast<uint32_t>(at - GPU0);
        CHECK(gOobSet == 1 && !gOobClear && !(reg(GMU + AG4F_PWR_CLK_STATUS) & 3u) && offset == AG5F_WPTR && value == AG6A_RING_USED && gSecureExit == 1);
        if (gG6Stores.empty()) {   // announced, flushed and on the screen before the store
            const size_t pos = gLog.rfind("g6a store gpu 0201c = 00000045\n");
            CHECK(!gAgLog || pos != std::string::npos);
            if (!gFlushFails && gAgLog) CHECK(gFlushedBytes >= pos);
            check_screen("G6A THREE CP WRITES", "IOVA 00400000 WPTR 69");
        }
        gG6Stores.push_back(value);
        if (gG6Fault == "dropped-always" || (gG6Fault == "dropped-once" && gG6Stores.size() == 1)) {gDropStatus = 1; return;}
        gDropStatus = 0;
        hw_write(at, value);
        cp_run(value);
        return;
    }
    if (amethyst_gpu_g5e_guard.enabled && at >= GPU0 && at < GPU0 + 0x40000) {
        const uint32_t offset = static_cast<uint32_t>(at - GPU0);
        CHECK(gOobSet == 1 && !gOobClear && !(reg(GMU + AG4F_PWR_CLK_STATUS) & 3u));
        const bool repeat = offset == AG5F_WPTR && value && !gCpStores.empty() && gCpStores.back().first == at && gCpStores.back().second == value;
        gCpStores.push_back({at, value});
        if (!repeat) {   // the log names the store, was flushed, and the screen shows it
            const ag5f_guard &g = amethyst_gpu_g5e_guard;
            const unsigned number = g.aperture ? g.aperture : g.next, total = g.aperture ? 2u : AG5F_STORES;
            char line[96], l1[AG5S_COLS + 1], l2[AG5S_COLS + 1];
            std::snprintf(line, sizeof line, "g5e %s %02u/%u gpu %05x = %08x\n", g.aperture ? "aperture" : "store", number, total, offset, value);
            const size_t pos = gLog.rfind("AMETHYST GPU-CX: g5e ");
            if (gAgLog >= 2u) {
                CHECK(pos != std::string::npos && gLog.compare(pos + 17, std::strlen(line), line) == 0);
                if (!gFlushFails) CHECK(gFlushedBytes >= pos + 17 + std::strlen(line));
            }
            std::snprintf(l1, sizeof l1, "G5E %s %02u/%u", g.aperture ? "AP" : "W", number, total);
            std::snprintf(l2, sizeof l2, "GPU %05X = %08X", offset, value);
            check_screen(l1, l2);
        }
        if (offset == AG5F_WPTR && value) {
            CHECK(reg(GPU0 + AG5F_SQE_CNTL) == 1 && reg(GPU0 + 0x2058) == 0x100000 && reg(GPU0 + 0x2000) == 0x200000 && reg(GPU0 + 0x2008) == 0x20c &&
                  reg(GPU0 + 0x2010) == 0x300000);
            if (gDropAlways || (gDropOnce && !gDrops)) {gDropStatus = 1; ++gDrops; return;}   // the fence drops the write
            gDropStatus = 0;
            hw_write(at, value);
            cp_run(value);
            return;
        }
        hw_write(at, value);
        return;
    }
    if (in_hwinit() && at != GMU + AG4E_DOORBELL && at != GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) {
        const bool gpu = at < 0x03d40000ull;
        const uint32_t offset = static_cast<uint32_t>(at - (gpu ? 0x03d00000ull : GMU));
        CHECK(!(reg(GMU + AG4F_PWR_CLK_STATUS) & 3u));
        gHwStores.push_back({at, value});
        check_announced(true, static_cast<unsigned>(gHwStores.size()), gpu ? "gpu" : "gmu", offset, value);
        unsigned drop = 0;
        for (unsigned i = 0; i < gIgnoreWrites; ++i) {const unsigned c = i ? 6 : 3; drop |= gpu && offset == gpb_hw_check[c][1];}
        if (!drop) hw_write(at, value);
        if (gHwStores.size() == 100 && gGxDropsMid) poke(GMU + AG4F_PWR_CLK_STATUS, 3);
        if (gHwStores.size() == 50 && gGmuFaultMid) poke(GMU + AG4F_AO_STATUS, 1);
        return;
    }
    gStoresSeen.push_back({at, value, 4});
    hw_write(at, value);
}
// The kit's direct SMMU adapter (the probe wraps it with the G3c guard).
static int smmu_read32(void *, size_t at, uint32_t *v) {CHECK(at <= 0x40000 - 4 && !(at & 3)); *v = hw_read(SMMU + at); if (gBadTcr && at == 0x20030) *v ^= 0x100;
    if (gOobSet == 1 && !gOobClear && gSlotTaken && at == 0x800) *v = 0x80000007u;
    if (gOobSet == 1 && !gOobClear && gS2crTaken && at == 0xc00) *v = 0x00000003u;
    return 0;}
static int smmu_read64(void *, size_t at, uint64_t *v) {CHECK(at <= 0x40000 - 8 && !(at & 7)); *v = hw_read(SMMU + at) | (uint64_t)hw_read(SMMU + at + 4) << 32; return 0;}
static void note_bank0(size_t at) {
    if (at == 0xc00 || at == 0x800 || at == 0x1000 || at == 0x1800 || (at >= 0x20000 && at < 0x21000)) {
        ++gBank0Stores;
        if (!(gOobSet == 1 && !gOobClear)) ++gBank0Outside;
    }
}
static int smmu_write32(void *, size_t at, uint32_t v) {
    CHECK(at <= 0x40000 - 4 && !(at & 3));
    note_bank0(at);
    gStoresSeen.push_back({SMMU + at, v, 4});
    hw_write(SMMU + at, v);
    if (gGlobalFault && at == 0x800) poke(SMMU + 0x48, 2);
    return 0;
}
static int smmu_write64(void *, size_t at, uint64_t v) {
    CHECK(at <= 0x40000 - 8 && !(at & 7));
    note_bank0(at);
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
IOReturn NativeAdrenoMaintainOwnedPages(void *mapping, size_t bytes, NativeAdrenoCacheOperation op) {
    if (gGpuContext) {
        const struct {const void *at; Cached *c;} pages[] = {{gGpuContext->buffer(1).mapping(), &gRingMem}, {gGpuContext->buffer(2).mapping(), &gMemptrsMem},
                                                             {gGpuContext->buffer(3).mapping(), &gPwrupMem}, {gGpuContext->buffer(4).mapping(), &gScratchMem},
                                                             {gZapMetaVa, &gMetaMem}};
        for (const auto &p : pages) {
            if (!p.at || mapping != p.at) continue;
            uint32_t *cpu = static_cast<uint32_t *>(mapping);
            const size_t n = bytes / 4;
            CHECK(n <= 0x2000);
            if (op == NativeAdrenoClean || std::memcmp(cpu, p.c->seen, bytes)) std::memcpy(p.c->dram, cpu, bytes);   // clean, or dirty lines written back
            if (op == NativeAdrenoCleanInvalidate) std::memcpy(cpu, p.c->dram, bytes);
            std::memcpy(p.c->seen, cpu, bytes);
        }
    }
    if (gRt.mapping() && mapping >= gRt.mapping() && static_cast<uint8_t *>(mapping) < static_cast<uint8_t *>(gRt.mapping()) + AG6A_BYTES) {
        uint32_t *cpu = static_cast<uint32_t *>(mapping);
        const size_t first = static_cast<size_t>(cpu - static_cast<uint32_t *>(gRt.mapping())), n = bytes / 4;
        CHECK(first + n <= AG6A_WORDS);
        if (op == NativeAdrenoClean || std::memcmp(cpu, gRtSeen + first, bytes)) std::memcpy(gRtDram + first, cpu, bytes);
        if (op == NativeAdrenoCleanInvalidate) {
            std::memcpy(cpu, gRtDram + first, bytes);
            if (gG6Fault == "poison-bad" && gG6Stores.empty()) cpu[5] = 0;
            if (gG7Fault == "poison-bad" && amethyst_gpu_g6b_result.ran && gG7Stores.empty()) cpu[5] = 0;
        }
        std::memcpy(gRtSeen + first, cpu, bytes);
        return kIOReturnSuccess;
    }
    if (op == NativeAdrenoCleanInvalidate && bytes >= 0x20000) {
        gCleanedPtr = mapping; gCleanedBytes = bytes;
        if (gCorruptSqe) static_cast<uint8_t *>(mapping)[1000] ^= 0x40;
    }
    return kIOReturnSuccess;
}
// the rest of NativeAdrenoCpu.cpp (cache maintenance and page attributes): nothing to do on the host, as in the kit's test_gmuctx.cpp
IOReturn NativeAdrenoSetPagesCacheMode(const NativeAdrenoPhysicalSpan *spans, size_t count, bool) {return spans && count ? kIOReturnSuccess : kIOReturnBadArgument;}
IOReturn NativeAdrenoReassertWriteCombined(const NativeAdrenoPhysicalSpan *, size_t, uint32_t *reset) {if (reset) *reset = 0; return kIOReturnSuccess;}
IOReturn NativeAdrenoMaintainPhysicalPages(uint64_t, size_t, NativeAdrenoCacheOperation) {return kIOReturnSuccess;}
bool NativeAdrenoPagesUncached(const NativeAdrenoPhysicalSpan *, size_t) {return false;}
void NativeAdrenoNotePhase(unsigned, size_t) {}

// ---- kernel services ----
extern "C" int pmap_valid_address(uint64_t physical) {
    return gZapFault == "region-managed" && physical >= 0x9ea9a000ull && physical < 0x9ea9c000ull;
}
// TrustZone: only the five calls, in their order, with their arguments. It reads the metadata from memory, so an uncleaned page is wrong to it.
void chain_smc(uint64_t *r) {
    CHECK(!gG7dHolding);
    hash_device(r[0], r[1]);
    CHECK(gSmcSeen.size() < 2000);
    static unsigned pending;
    const uint8_t *region = static_cast<const uint8_t *>(chain_phys(0x9ea9a000ull, 0x2000));
    if (r[0] == 1) CHECK(r[6] == 0x5e55);
    else {
        static const uint64_t fn[5] = {0x42000601, 0x42000207, 0x42000201, 0x42000202, 0x42000205};
        pending = 0;
        while (pending < 5 && fn[pending] != r[0]) ++pending;
        CHECK(pending < 5);
        char line[64], l1[AG5S_COLS + 1], l2[AG5S_COLS + 1];
        std::snprintf(line, sizeof line, "g5f smc %u/5 %s fn=%08llx", pending + 1, ag5g_call_name[pending], static_cast<unsigned long long>(r[0]));
        const size_t pos = gLog.rfind("AMETHYST GPU-CX: g5f smc ");
        CHECK(pos != std::string::npos && gLog.compare(pos + 17, std::strlen(line), line) == 0);   // logged before it is made
        if (!gFlushFails) CHECK(gFlushedBytes >= pos + 17 + std::strlen(line));                    // and flushed
        std::snprintf(l1, sizeof l1, "G5F SMC %u/5 CALLING", pending + 1);
        std::snprintf(l2, sizeof l2, "FN %08X", static_cast<unsigned>(r[0]));
        check_screen(l1, l2);
    }
    gSmcSeen.push_back(r[0] == 1 ? 1 : r[0]);
    CHECK(gOobSet == 1 && !gOobClear && !(reg(GMU + AG4F_PWR_CLK_STATUS) & 3u));
    const unsigned n = pending + 1;
    if (n == 3 && (gZapFault == "interrupted-forever" || (gZapFault == "interrupted-once" && r[0] != 1))) {r[0] = 1; r[6] = 0x5e55; return;}
    uint64_t x0 = 0, x1 = n <= 2 ? 1 : 0;
    if (gZapFault == "status-" + std::to_string(n)) {x0 = ~21ull; x1 = n <= 2 ? 1 : 0;}   // -22, with the result word looking successful
    else if (gZapFault == "result-" + std::to_string(n)) x1 = 7;
    else if ((gZapFault == "unavailable" && n == 1) || (gZapFault == "unsupported" && n == 2)) x1 = 0;
    else if (n == 3) {
        CHECK(r[1] == 0x82 && r[2] == 13 && r[3] == amethyst_gpu_g5f_result.meta_pa && !(r[3] & 0xfff));
        const uint8_t *m = reinterpret_cast<const uint8_t *>(gMetaMem.dram);
        if (std::memcmp(m, sheng_zap_firmware, 148) || std::memcmp(m + 148, sheng_zap_firmware + 0x2000, 0xf38)) x0 = ~2ull;
    } else if (n == 4) {
        CHECK(r[1] == 0x03 && r[2] == 13 && r[3] == 0x9ea9a000ull && r[4] == 0x1000);
        for (unsigned i = 0; i < 0x2000; ++i) CHECK(!region[i]);   // nothing written into the region before this
        if (!x0) gSetup = 1;
    } else if (n == 5) {
        CHECK(r[1] == 0x01 && r[2] == 13 && gSetup);
        if (std::memcmp(region, sheng_zap_firmware + 0x1000, 0x378)) x0 = ~0ull;
        else gAuth = 1;
    }
    if (gZapFault == "meta-dirty" && n == 3) x0 = ~2ull;
    r[0] = x0; r[1] = x1; r[2] = 0x22; r[3] = 0x33;
}
extern "C" {int disableConsoleOutput;}       // the kernel's flag, as the probe declares it
static void console_scribble() {              // what XNU's video console did on the phone: white text at the band's first pixel
    if (gConsole && !disableConsoleOutput && amethyst_gpu_g6c_result.fb_base)
        *static_cast<uint32_t *>(chain_phys(FB + AG6C_FIRST_ROW * 4880, 4)) = 0x00ffffffu;
}
void chain_sleep(unsigned ms) {
    if (ms == AG7D_FIRST_GAP_MS && !amethyst_gpu_g7d.first_ok && !gG7dHolding) {   // G7f-1f: between two first reads; hold-notemp-once turns valid now
        ++gFirstReadSleeps;
        if (gHoldFault == "notemp-once") tsens_set(5, (1u << 21) | 524);
    }
    if (ms == 100) console_scribble();
    if (gQuietArg && amethyst_gpu_g6c_result.drawn && (ms == 100 || ms == 3000)) CHECK(disableConsoleOutput == 1);
    if (gG7dHolding && ms == 1000) {   // one second of the hold: GX on, console back, the Home gate already open; the scripted hardware events
        CHECK(gOobSet == 1 && !gOobClear && !(reg(GMU + AG4F_PWR_CLK_STATUS) & 3u) && disableConsoleOutput == 0);
        if (!gHoldSeconds++) gVerdictInHold = amethyst_gpu_read_verdict;
        const unsigned t = gHoldSeconds;
        if (t == 20 && !amethyst_gpu_g7i.forward) {   // G7f-1g: the display's fence reader refuses while backboardd's opens are not forwarded
            uint32_t a = 1, b = 1;
            gG7lFenceNoForward = !gRing ? 3u : amethyst_gpu_fence_now(&a, &b) == -1 && !a && !b ? 1u : 2u;
        }
        if (gHoldFault == "hot" && t == 100) tsens_set(5, (1u << 21) | 700);
        if (gHoldFault == "warm" && t == 100) tsens_set(5, (1u << 21) | 699);
        if (gG7iFault.rfind("thermal", 0) == 0) {   // W3 thermal guard: the owner's 69 / 70 / 66 / 64 C on sensor 5
            if (t == 90) tsens_set(5, (1u << 21) | 690);
            if (t == 100) tsens_set(5, (1u << 21) | 700);
            if (t == 101) {gThermalVote[0] = gHoldVote[0]; gThermalVote[1] = gHoldVote[1];}
            if (t == 110) tsens_set(5, (1u << 21) | 660);
            if (t == 120) tsens_set(5, (1u << 21) | 640);
            if (t == 121) {gThermalVote[2] = gHoldVote[0]; gThermalVote[3] = gHoldVote[1];}
            if (t == 130) tsens_set(5, (1u << 21) | 524);
        }
        if (gHoldFault == "bad" && t == 50) {tsens_set(4, 521); tsens_set(5, 524);}
        if (gHoldFault == "bad-two" && t == 50) {tsens_set(4, 521); tsens_set(5, 524);}
        if (gHoldFault == "bad-two" && t == 52) {tsens_set(4, (1u << 21) | 530); tsens_set(5, (1u << 21) | 531);}
        if (gHoldFault == "one-bad" && t == 50) tsens_set(5, (1u << 21) | 0xfff);   // -0.1 C: implausible; sensor 4 still good
        if (gHoldFault == "smmu" && t == 20) poke(SMMU + 0x20058, reg(SMMU + 0x20058) | 2u);
        if (gHoldFault == "gx" && t == 20) poke(GMU + AG4F_PWR_CLK_STATUS, 3);
        if (gG7iFault == "refused" && t == 120) CHECK(g7eStore(0x00e0, 1) == 1);   // RBBM_INT_CLEAR: refused (G7f-1c-a declines the GBIF halt instead)
        if ((gG7iFault == "hot" && t == 102) || (gG7iFault == "smmu" && t == 22))   // closed the second after: the driver's writes no longer reach the bus
            CHECK(gG7fClosed && amethyst_gpu_g7i.closed && g7eStore(AG7E_WPTR, 1) == 1 && g5bwWrite64(nullptr, AG7E_CB + AG7I_TTBR0, G7I_PROCESS_TTBR0) == 1);   // G7f-1: the driver's stall stage 3 (the GBIF halt): refused
        // G7e-1: the driver's hangcheck thread (NativeAdrenoPublish.cpp nativeAdrenoHangcheck: every 500 ms, hangCheck under its lock) runs from
        // native_adreno_publish on; the readers and openers of the accelerator come once it is registered
        if (gG7fPublished && gG7gFault != "noticks" && !gG7fClosed)
            for (unsigned i = 0; i < 2; ++i) {bool hung = true; CHECK(gSubmit7.hangCheck(&hung) == kIOReturnSuccess && !hung); ++gG7gHangChecks;}
        if (gG7gRegistered && t == 3) {gG7gReads += 7; gG7gNameReads += 3;}   // backboardd, SpringBoard, mediaserverd read it (V45)
        if (gG7gRegistered && t == 4) {
            const uint32_t types[2] = {1u, 0x4147u};   // the IOGPU library's type, the plugin's type
            for (unsigned i = 0; i < 2; ++i) {gG7gOpenType[gG7gOpens] = types[i]; ++gG7gOpens; gG7gServed += ag7g_open_answer(types[i]) == 0 || gG7gFault == "open";}
        }
    }
    if (amethyst_gpu_g6c_result.drawn && ms == 100 && !gG7dHold) {
        // after the GPU is powered down, and nothing of ours is logged or drawn between the draw and the end of the hold
        CHECK(gOobClear == 1 && (reg(GMU + AG4F_PWR_CLK_STATUS) & 3u) == 3u);
        CHECK(gLog.find("g6c pixels") == std::string::npos && gLog.find("g4f load ", gLogAtDraw) == std::string::npos);
        if (++gHoldSleeps == 50 && gG8Fault == "overdrawn") *static_cast<uint32_t *>(chain_phys(FB + 1000 * 4880 + 610 * 4, 4)) = 0x11111111u;
    }
}
int PE_current_console(PE_Video *v) {
    *v = PE_Video{0xe3940000ul, 0, 1220 * 4, 1220, 2712, gNoScreen ? 16ul : 32ul};
    if (gG8Fault == "other-console" && amethyst_gpu_g6b_result.ran) v->v_rowBytes = 4896;
    return 0;
}
extern "C" int amethyst_boot_log_flush(const char *why) {
    CHECK(!std::strcmp(why, "g5d"));
    ++gFlushCalls;
    if (gLog.find("g7a log flush before the first GX request") != std::string::npos) gGxFlushSeen = true;
    if (gNoLog) return -1;
    if (gFlushFails) return -3;
    if (gFlushBusy && gFlushCalls % 3) return -2;
    gFlushedBytes = gLog.size();
    return 0;
}
static void check_screen(const char *l1, const char *l2) {
    static std::vector<uint32_t> want(1220u * 2712u);
    ag5s_draw(want.data(), 1220 * 4, 1220, l1, l2);
    const uint32_t *fb = static_cast<const uint32_t *>(chain_phys(0xe3940000ull, 4));
    CHECK(!std::memcmp(fb + AG5S_Y * 1220, want.data() + AG5S_Y * 1220, AG5S_HEIGHT * 1220 * 4));
}
static void cp_run(uint32_t wptr) {
    if (gNoCp || (gNopHang && wptr == 26) || (gMemHang && wptr == 37) || (gZapFault == "no-fence4" && wptr == 50)) return;
    if (gGmuFaultCp) {poke(GMU + AG4F_AO_STATUS, 1); return;}
    if (gSmmuFault && wptr == 37) {poke(SMMU + 0x20058, reg(SMMU + 0x20058) | 2u); return;}
    if (wptr == AG6A_RING_USED) {
        if (gG6Fault == "no-fence5") return;
        if (gG6Fault == "gmu-fault") {poke(GMU + AG4F_AO_STATUS, 1); return;}
        if (gG6Fault == "smmu-fault") {poke(SMMU + 0x20058, reg(SMMU + 0x20058) | 2u); return;}
    }
    if (wptr == AG6B_RING_USED) {
        if (gG7Fault == "no-fence6") return;
        if (gG7Fault == "gmu-fault") {poke(GMU + AG4F_AO_STATUS, 1); return;}
        if (gG7Fault == "smmu-fault") {poke(SMMU + 0x20058, reg(SMMU + 0x20058) | 2u); return;}
    }
    if (wptr == AG6C_RING_USED) {
        if (gG8Fault == "no-fence7") return;
        if (gG8Fault == "gmu-fault") {poke(GMU + AG4F_AO_STATUS, 1); return;}
        if (gG8Fault == "smmu-fault") {poke(SMMU + 0x20058, reg(SMMU + 0x20058) | 2u); return;}
    }
    uint32_t at = reg(GPU0 + 0x2018);
    CHECK(wptr <= 0x2000 && at < wptr);
    while (at < wptr) {
        const uint32_t *w = gRingMem.dram + at, header = w[0];
        if ((header >> 28) == 4u) {
            for (uint32_t k = 0; k < (header & 0x7f); ++k) g2dRegs.push_back({((header >> 8) & 0x3ffff) + k, w[1 + k]});
            at += 1 + (header & 0x7f);
            continue;
        }
        if ((header >> 28) != 7u) return;                                            // not a packet (the ring never reached memory): the CP hangs
        const uint32_t op = (header >> 16) & 0x7f, count = header & 0x3fff;
        ++gCpPackets;
        if (op == 0x48) CHECK(count == 7 && w[1] == 0x14b && w[2] == 3 && w[3] == 0x20000000 && w[4] == 2 && w[5] == 0x301000 && !w[6] && w[7] == 0x80000000u);
        if (op == 0x66) {CHECK(count == 1 && !w[1]); if (!gAuth) return; ++gSecureExit;}   // secure mode is left only with the zap loaded
        if (op == 0x46 && count == 1) {   // an event without a write: only the colour clean matters to memory
            CHECK(w[1] == 0x19 || w[1] == 0x33 || w[1] == 0x21 || w[1] == 0x18 || w[1] == 0x26 || w[1] == 0x31 || w[1] == 0x32);
            if (w[1] == 0x21) {
                for (const auto &p : g2dCcu) {
                    if (p.first & 0x80000000u) *static_cast<uint32_t *>(chain_phys(FB + AG6C_MAP_OFFSET + (p.first & 0x7fffffffu) * 4ull, 4)) = p.second;
                    else gRtDram[p.first] = p.second;
                }
                g2dCcu.clear();
            }
            at += 2;
            continue;
        }
        if (op == 0x2c) {   // the 2D engine: draws only as these registers say, only out of secure mode, only inside the mapping; into its cache
            CHECK(count == 1 && w[1] == 3 && gSecureExit == 1 && gAuth);
            ++gBlits;
            const uint32_t cntl = reg2d(0x8c00), base = reg2d(0x8c18), pitch = reg2d(0x8c1a) << 6, tl = reg2d(0x8505), br = reg2d(0x8506);
            const bool set = reg2d(0x88e5) == 0x00200060 && cntl == 0x00f03080 && reg2d(0x8500) == cntl && reg2d(0xb2d2) == 0x20000000 &&
                             reg2d(0xa9bf) == 0xf180 && reg2d(0x8c17) == 0x30 && !reg2d(0x8c01) && !reg2d(0x8c19) && !reg2d(0x8c34);
            if (set && base >= AG6C_IOVA && base < AG6C_IOVA + AG6C_MAP_BYTES) {   // into the console's rows
                CHECK(gG8Stores.size() >= 1);
                uint32_t pixel = 0;
                for (unsigned c = 0; c < 4; ++c) pixel |= (reg2d(0x8c2c + c) & 0xff) << (8 * c);
                if (gG8Fault != "no-draw")
                    for (uint32_t y = tl >> 16; y <= br >> 16; ++y)
                        for (uint32_t x = tl & 0x3fff; x <= (br & 0x3fff); ++x) {
                            const uint64_t a = base + static_cast<uint64_t>(y) * pitch + x * 4ull;
                            CHECK(a >= AG6C_IOVA && a < AG6C_IOVA + AG6C_MAP_BYTES);   // outside would be an SMMU fault
                            g2dCcu.push_back({0x80000000u | static_cast<uint32_t>((a - AG6C_IOVA) / 4), pixel});
                        }
                if (gG8Fault == "wrong-pixel") g2dCcu.push_back({0x80000000u | ((1000 * AG6C_ROW_BYTES - AG6C_MAP_OFFSET) / 4 + 610), 0x12345678u});
                CHECK(gGpuContext->vm()->handleAt(base) && gGpuContext->vm()->handleAt(AG6C_IOVA + AG6C_MAP_BYTES - 4));
            } else if (set && gG7Fault != "no-draw") {
                uint32_t pixel = 0;
                for (unsigned c = 0; c < 4; ++c) pixel |= (reg2d(0x8c2c + c) & 0xff) << (8 * c);
                for (uint32_t y = tl >> 16; y <= br >> 16; ++y)
                    for (uint32_t x = tl & 0x3fff; x <= (br & 0x3fff); ++x) {
                        const uint64_t a = base + static_cast<uint64_t>(y) * pitch + x * 4ull;
                        CHECK(a >= AG6A_IOVA && a < AG6A_IOVA + AG6A_BYTES && gGpuContext->vm()->handleAt(a));   // outside would be an SMMU fault
                        g2dCcu.push_back({static_cast<uint32_t>((a - AG6A_IOVA) / 4), pixel});
                    }
                if (gG7Fault == "wrong-pixel") g2dCcu.push_back({0, pixel});
            }
            at += 2;
            continue;
        }
        if (op == 0x17 || op == 0x26 || op == 0x65 || op == 0x14 || op == 0x1f || op == 0x3c) {at += 1 + count; continue;}
        if (op == 0x3f) {   // G7d-2: CP_INDIRECT_BUFFER {iova lo, hi, dwords}: its CP_MEM_WRITEs, each address through the GPU's own mapping
            CHECK(count == 3 && amethyst_gpu_g7e.ran && (w[3] & 0xfffff) && (w[3] & 0xfffff) <= 64);
            ++gG7eIbs;
            const uint64_t ib = w[1] | static_cast<uint64_t>(w[2]) << 32;
            const unsigned n = w[3] & 0xfffff;
            if (gG7eFault == "stuck" && gG7eIbs >= 2) return;                       // the CP never finishes this job
            if (gG7fFault == "stuck" && gG7eIbs >= 36) return;                      // G7d-3: the service's round 2
            if (gG7eFault == "gx") {poke(GMU + AG4F_PWR_CLK_STATUS, 3); return;}  // GX drops while the job runs
            for (unsigned k = 0; k < n;) {
                const volatile uint32_t *p = g7e_resolve(ib + 4ull * k, false);
                CHECK(p[0] == 0x703d8003u && k + 4 <= n);                          // only CP_MEM_WRITE count 3 in the test's IBs
                volatile uint32_t *t = const_cast<volatile uint32_t *>(g7e_resolve(p[1] | static_cast<uint64_t>(p[2]) << 32, true));
                *t = (gG7eFault == "wrong" && gG7eIbs == 2 && k == 4) || (gG7fFault == "wrong" && gG7eIbs == 36 && k == 4) ? 0x12345678u : p[3];
                k += 4;
            }
            at += 4;
            continue;
        }
        if (op == 0x3d && w[1] >= AG6A_IOVA && w[1] < AG6A_IOVA + AG6A_BYTES) {   // into the render target, through the kit's own mapping
            CHECK(gSecureExit == 1 && !w[2] && count == 3);
            const uint32_t offset = w[1] - AG6A_IOVA;
            NativeAdrenoVm *vm = gGpuContext->vm();
            uint64_t iova = 0, leaf = 0, physical = 0;
            size_t bytes = 0;
            unsigned permissions = 0;
            CHECK(vm && vm->handleAt(w[1]) && vm->describe(vm->handleAt(w[1]), &iova, &bytes, &permissions) == kIOReturnSuccess && iova == AG6A_IOVA &&
                  bytes == AG6A_BYTES && (permissions & 2u));
            for (size_t s = 0; s < gRt.spanCount(); ++s)
                if (offset >= gRt.spans()[s].offset && offset < gRt.spans()[s].offset + gRt.spans()[s].bytes)
                    physical = (gRt.spans()[s].physical + offset - gRt.spans()[s].offset) & ~0xfffull;
            CHECK(physical && vm->leafPhysical(physical, &leaf));                       // a table walk finds a leaf for that page
            if (!(gG6Fault == "mark-lost" && w[3] == 0x06a00002u)) gRtDram[offset / 4] = w[3];
            if (gG6Fault == "stray-write") gRtDram[7] = 1;
            at += 1 + count;
            continue;
        }
        if (op == 0x3d && !gMemLost) {CHECK((w[1] == 0x302000 || w[1] == 0x302004) && !w[2]); gScratchMem.dram[(w[1] - 0x302000) / 4] = w[3];}
        if (op == 0x46 && w[2] == 0x30000c) {CHECK(!w[3] && amethyst_gpu_g7e.ran); gMemptrsMem.dram[3] = w[4];}   // G7d-2: the BV timestamp
        else if (op == 0x46) {CHECK(w[2] == 0x300004 && !w[3]); gMemptrsMem.dram[1] = w[4]; poke(GPU0 + 0x1a8, reg(GPU0 + 0x1a8) | (1u << 20));}
        at += 1 + count;
    }
    poke(GPU0 + 0x2018, wptr);
    gMemptrsMem.dram[0] = wptr;
    if (gCpFault && wptr == 17) poke(GPU0 + 0x22d4, 1);
    if (gHangBit && wptr == 17) poke(GPU0 + 0x1a8, reg(GPU0 + 0x1a8) | (1u << 23));
    if (gNotIdle18 && wptr == 37) poke(GPU0 + 0x048, 3);
    if (wptr == AG6C_RING_USED && gG8Fault == "cp-fault") poke(GPU0 + 0x22d4, 1);
    if (wptr == AG6C_RING_USED && gG8Fault == "not-idle") poke(GPU0 + 0x048, 3);
    if (wptr == AG6B_RING_USED && gG7Fault == "cp-fault") poke(GPU0 + 0x22d4, 1);
    if (wptr == AG6B_RING_USED && gG7Fault == "not-idle") poke(GPU0 + 0x048, 3);
    if (wptr == AG6A_RING_USED && gG6Fault == "cp-fault") poke(GPU0 + 0x22d4, 1);
    if (wptr == AG6A_RING_USED && gG6Fault == "not-idle") poke(GPU0 + 0x048, 3);
    if (wptr == 50 && gZapFault == "trust-nonzero") poke(GPU0 + AG5G_TRUST, 1);
    if (wptr == 50 && gZapFault == "fault-after-exit") poke(SMMU + 0x20058, reg(SMMU + 0x20058) | 2u);
}
static void check_announced(bool write, unsigned number, const char *where, uint32_t offset, uint32_t value) {
    char line[96], l1[AG5S_COLS + 1], l2[AG5S_COLS + 1];
    const unsigned total = write ? AG5E_WRITES : AG5E_READS, step = amethyst_gpu_g5d_result.hw.step;
    if (write) std::snprintf(line, sizeof line, "g5d write %03u/%u %s %05x = %08x step %u\n", number, total, where, offset, value, step);
    else std::snprintf(line, sizeof line, "g5d read %03u/%u %s %05x step %u\n", number, total, where, offset, step);
    if (gMyMode >= AGC_MODE_G5E) {   // per step: the step was logged and flushed; the screen still shows the access
        char begins[48];
        std::snprintf(begins, sizeof begins, "g5d step %u begins\n", step);
        const size_t at = gLog.rfind(begins);
        CHECK(!gAgLog || at != std::string::npos);
        if (!gFlushFails && gAgLog) CHECK(gFlushedBytes >= at + std::strlen(begins));
    } else {
        const size_t at = gLog.rfind("AMETHYST GPU-CX: g5d ");
        CHECK(at != std::string::npos && gLog.compare(at + 17, std::strlen(line), line) == 0);        // the last line names this access
        if (!gNoLog && !gFlushFails) CHECK(gFlushedBytes >= at + 17 + std::strlen(line));              // and it was flushed
    }
    std::snprintf(l1, sizeof l1, "G5D %s %03u/%u STEP %u", write ? "W" : "R", number, total, step);
    if (write) std::snprintf(l2, sizeof l2, "%s %05X = %08X", where, offset, value);
    else std::snprintf(l2, sizeof l2, "%s %05X", where, offset);
    check_screen(l1, l2);   // and the screen shows it
}
void IOLog(const char *format, ...) {
    console_scribble();
    char line[1024];
    va_list ap; va_start(ap, format); std::vsnprintf(line, sizeof line, format, ap); va_end(ap);
    gLog += line;
    // from here on buffers are scattered pages, as on the phone; the fault run gives the render target no usable address
    if (std::strstr(line, "g5f ok calls=5/5")) fixture.mode = gG6Fault == "alloc-fail" ? ZeroPhysical : ScatterUnlessContiguous;
    chain_clock_us += 8000;   // the G4d log: one line every 6 to 10 ms (text console + serial spam)
}
// G8a boot 2: amethyst-stage (the on-screen stage name) and the stage's status hook (the G8 presenter's on the phone)
static std::string gStageArg;
static unsigned gStageCalls;
extern "C" int PE_parse_boot_arg_str(const char *name, char *out, int bytes) {
    if (std::strcmp(name, "amethyst-stage") || gStageArg.empty() || bytes <= (int)gStageArg.size()) return 0;
    std::memcpy(out, gStageArg.c_str(), gStageArg.size() + 1); return 1;
}
extern "C" unsigned amethyst_stage_late(unsigned *ago) {*ago = 10; return 2;}   // gr2c: two lost frames, the last 10 s ago
extern "C" int amethyst_stage_status(int *on, int *verdict, uint64_t *cpu) {CHECK(gG7dHolding); ++gStageCalls; *on = 1; *verdict = 1; *cpu = 7; return 1;}
// G8b-3b: NativeAdrenoSubmit.cpp names the submitting process (backboardd never yields); the chain's submits are no render server.
extern "C" void proc_selfname(char *buf, int size) {if (size > 0) std::snprintf(buf, (size_t)size, "%s", "chain");}
static uint32_t gLcArg;                        // gr2b: amethyst-webkit-lc; 0 absent
static const char *gArg;
int PE_parse_boot_argn(const char *name, void *out, int bytes) {
    if (!std::strcmp(name, "amethyst-gpu-log")) {if (gLogArg < 0 || bytes != 4) return 0; std::memcpy(out, &gLogArg, 4); return 1;}
    if (!std::strcmp(name, "amethyst-webkit-lc")) {if (!gLcArg || bytes != 4) return 0; std::memcpy(out, &gLcArg, 4); return 1;}
    if (!std::strcmp(name, "amethyst-gpu-quiet")) {if (gQuietAbsent || bytes != 4) return 0; const uint32_t v = gQuietArg; std::memcpy(out, &v, 4); return 1;}
    if (!std::strcmp(name, "amethyst-gpu-hold")) {if (gHoldArg < 0 || bytes != 4) return 0; std::memcpy(out, &gHoldArg, 4); return 1;}
    if (!std::strcmp(name, "amethyst-gpu-live")) {if (gLiveArg < 0 || bytes != 4) return 0; std::memcpy(out, &gLiveArg, 4); return 1;}
    if (!std::strcmp(name, "amethyst-gpu-wptr-sync")) {if (gWsyncArg < 0 || bytes != 4) return 0; std::memcpy(out, &gWsyncArg, 4); return 1;}
    if (!std::strcmp(name, "amethyst-gpu-wptr-twice")) {if (gTwiceArg < 0 || bytes != 4) return 0; std::memcpy(out, &gTwiceArg, 4); return 1;}
    if (!std::strcmp(name, "amethyst-gpu-guards")) {if (gGuardsArg < 0 || bytes != 4) return 0; std::memcpy(out, &gGuardsArg, 4); return 1;}
    if (!std::strcmp(name, "amethyst-gpu-level")) {if (gMhzArg < 0 || bytes != 4) return 0; std::memcpy(out, &gMhzArg, 4); return 1;}
    if (!std::strcmp(name, "amethyst-wifi")) {if (gWifiArg < 0 || bytes != 4) return 0; std::memcpy(out, &gWifiArg, 4); return 1;}
    if (!std::strcmp(name, "amethyst-gpu-logdbg")) {if (gLogDbgArg < 0 || bytes != 4) return 0; std::memcpy(out, &gLogDbgArg, 4); return 1;}
    if (std::strcmp(name, "sheng-gpu-power") || !std::strcmp(gArg, "absent") || bytes != 4) return 0;
    const uint32_t v = static_cast<uint32_t>(std::strtoul(gArg, nullptr, 0));
    std::memcpy(out, &v, 4);
    return 1;
}
static unsigned gThreads, gSplitThreads;
int kernel_thread_start(void (*body)(void *, wait_result_t), void *argument, thread_t *thread) {
    *thread = reinterpret_cast<thread_t>(1);
    if (argument && argument == &gG2Split) {++gSplitThreads; return KERN_SUCCESS;}   // gr2b: the time split's endless thread is not run here
    ++gThreads;
    body(argument, 0);
    return KERN_SUCCESS;
}

// ---- seeds ----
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
    // unused banks: arbitrary reset content, translation off (G5b0 survey); different on every simulated boot is not needed, arbitrary is
    for (unsigned b = 0; b < 22; ++b) {
        if (b == 1) continue;
        const uint32_t junk = 0x9e3779b9u * (b + 7);
        static const uint32_t regs[] = {0x00, 0x10, 0x20, 0x24, 0x28, 0x2c, 0x30, 0x38, 0x3c, 0x68};
        for (uint32_t r : regs) poke(SMMU + 0x20000 + 0x1000 * b + r, junk ^ (r * 0x01010101u));
        poke(SMMU + 0x20000 + 0x1000 * b, (junk & ~1u));
        poke(SMMU + 0x20000 + 0x1000 * b + 0x4, 3);
    }
    poke(SMMU + 0x20000, 0x1ff9e506);   // bank 0 SCTLR as G5a read it (PLAN-gpu-G5 section 15)
    poke(SMMU + 0x00, 0x002a0406); poke(SMMU + 0x20, 0x4c017e18); poke(SMMU + 0x24, 0x40000016); poke(SMMU + 0x28, 0x00005511);
    for (unsigned i = 0; i < 24; ++i) poke(SMMU + 0xc00 + 4 * i, 0x00020000);
    poke(GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET), 1);
    poke(GMU + ag4d_core_offset(REG_GMU_CM3_CFG), 0x4052);
    poke(GMU + dtcm_version_offset(), 0x1a628811);   // leftover TCM bits, as G4c2 read; the load overwrites it
    poke(RSCC + GPB_RSCC_SEQ_BUSY_DRV0, 0);
    if (gNotIdle) poke(GMU + AG5_RPMH_POWER_STATE, 2);
    if (gCxBusy) poke(GMU + AG5_CX_BUSY, AG5_CX_BUSY_BIT);
    poke(GMU + AG4F_PWR_CLK_STATUS, 3);   // GX off (V41's read before the vote)
    poke(0x03d00000ull + 0x048, 1);       // RBBM_STATUS
    seed_command_db(static_cast<uint8_t *>(chain_phys(0x81c60000ull, 0x20000)));
}

// ---- what each stage must show ----
struct Stage {unsigned mode, last; const char *name, *start; const char *pass[12];};   // runs for mode <= sheng-gpu-power <= last
static const Stage kStages[] = {
    {AGC_MODE_POWER, AGC_MODE_MAX, "G2", "GPU-CX: pre gcc", {"writes=4 powered=1 verdict=0", "gfsr=00000000 smr n=24 valid=0 reads=53"}},
    {AGC_MODE_POOL, AGC_MODE_MAX, "pool", "GPU-CX: stage 6 (pool", {"pool words=4194304 pattern_bad=0 zero_bad=0"}},
    {AGC_MODE_G3C, AGC_MODE_MAX, "G3c", "GPU-CX: g3c bank", {"g3c s7 ready st=0", "g3c guard stores=17 prefix=15/15 refused=0 recovering=0 tlbi=2 sync=2"}},
    {AGC_MODE_G4A, AGC_MODE_MAX, "G4a", "GPU-CX: g4a read-only", {"g4a v39 match=1fff of 1fff"}},
    {AGC_MODE_G4B, AGC_MODE_MAX, "G4b", "GPU-CX: g4b gmu clocks on", {"g4b clk on step=8 ok writes=29", "g4b guard stores=29 next=34/34 refused=0"}},
    {AGC_MODE_G4C, AGC_MODE_MAX, "G4c2", "GPU-CX: g4c read-only", {"offmask=0", "g4c gmu gate=ok reset=00000001 hfi=00000000"}},
    {AGC_MODE_G4D, AGC_MODE_G4D, "G4d", "GPU-CX: g4d firmware load", {"g4d load ok phase=7 hash=1 reset_ok=0 fw_ready=1 hfi_ready=1 init=00000100 hfi=00000001",
        "g4d reassert CM3 reset: readback=00000001 verified=1",
        "g4d guard stores=164 next=163/163 refused=0 extra_reset=0 released=1 post_pass=1 reads_refused=0"}},
    {AGC_MODE_G4E, AGC_MODE_G4E, "G4e", "GPU-CX: g4e cold start", {"g4e load ok phase=7 hash=1 reset_ok=0 fw_ready=1 hfi_ready=1 init=00000100 hfi=00000001",
        "g4e hfi startup=0 stage=8 acked=000000c6 sent=4", "g4e queues h2f read=212 write=212",
        "g4e reassert CM3 reset: readback=00000001 verified=1", "g4e queued messages matching the logged tables: 4 of 4",
        "g4e guard stores=168 next=163/163 rings=4 refused=0 queue_refused=0 extra_reset=0 released=1 post_pass=1 reads_refused=0", "g4e verdict=1"}},
    {AGC_MODE_G4F, AGC_MODE_G4F, "G4f", "GPU-CX: g4f first power vote", {"g4f hfi startup=0 stage=8 acked=000000c6 sent=4",
        "g4f gx ok step=8", "gx 00000003>00000000 later=00000000", "g4f vote perf=1 bw=1 header=0050041e status=0 fw=00000000", "g4f rbbm status=00000001",
        "g4f guard stores=173 rings=4 vote_rung=1 oob=1 released=1 refused=0 queue_refused=0 extra_reset=0 reads_refused=0", "g4f verdict=1"}},
    {AGC_MODE_G5_0, AGC_MODE_G5_0, "G5-0", "GPU-CX: g5 power-down stage", {"g4f gx ok step=8", "g5 slumber ok step=9 state=00000000 halt ack=00000003/00000003 header=00600321 fw=00000000",
        "g5 slumber reset=00000001 verified=1 rsc=00010000 gx after=00000003", "stores=12/12", "g5 slumber done", "g5 verdict=1"}},
    {AGC_MODE_G5A, AGC_MODE_G5B0, "G5a", "GPU-CX: g5a checks stage", {"g5a reading 0 cx_misc sw_fuse_value", "g5a reading 21 smmu_cb0_fsr", "g5 slumber ok step=9",
        "g5a read 22/22 refused=0", "g5a checks ok (mask 0", "stores=12/12", "g5a verdict=1"}},
    {AGC_MODE_G5B0, AGC_MODE_G5B0, "G5b0", "GPU-CX: g5b0 bank survey", {"g5b0 reading bank 0", "g5b0 reading bank 21", "g5b0 reading bank 1\n",
        "g5b0 bank 0 cbar=00000000 cba2r=00000000 sctlr=1ff9e506 actlr=00000003", "g5b0 bank 1 cbar=0001f300 cba2r=00000001 sctlr=00000167", "g5b0 read 22/22 banks, gfsr 00000000 -> 00000000",
        "g5b0 verdict=1"}},
    {AGC_MODE_G5B, AGC_MODE_G5B, "G5b", "GPU-CX: g5b context stage", {"g5a read 22/22 refused=0", "gate=0 ok", "g5b context s7 ready st=0 spans=5 routes=1 oas=36",
        "enabled=1 pool=0 MiB", "sctlr=00000167 cbar=0001f300 smr=80000000 s2cr=00000000", "match=1", "g5b guard stores=18 prefix=16/16 refused=0 recovering=0 tlbi=2 sync=2", "g5 slumber done", "stores=12/12", "g5b verdict=1"}},
    {AGC_MODE_G5C, AGC_MODE_G5C, "G5c", "GPU-CX: g5c microcode stage", {"g5a read 22/22 refused=0", "gate=0 ok", "g5b context s7 ready st=0", "match=1",
        "g5b guard stores=18 prefix=16/16 refused=0", "g5c sqe: 85840 bytes into buffer 0", "g5c sqe hash=1 copied=85840 differ=0 tail=0 clean_failed=0",
        "g5 slumber done", "g5c verdict=1"}},
    {AGC_MODE_G5D, AGC_MODE_G5D, "G5d", "GPU-CX: g5d hw_init stage", {"g5c sqe hash=1 copied=85840 differ=0", "g5d hw_init: 203 writes, 14 reads",
        "g5d write 001/203 gpu 02070 = 00000000 step 1", "g5d write 203/203", "g5d hw_init ok step=9 writes=203/203 reads=14/14", "g5d check 8 gmu_cx_busy_mask",
        "g5 slumber done", "g5d verdict=1"}},
    {AGC_MODE_G5E, AGC_MODE_G5E, "G5e", "GPU-CX: g5e cp stage", {"g5d hw_init ok step=9 writes=203/203", "g5e cp start", "g5e fence 1 cp_me_init done seen=1",
        "g5e fence 2 nop done seen=2", "g5e fence 3 mem_write done seen=3", "scratch=05e9a810", "g5e cp ok stores=15/15 aperture=2 refused=0 retries=0 dropped=0",
        "g5 slumber done", "g5e verdict=1"}},
    {AGC_MODE_G5F, AGC_MODE_MAX, "G5f", "GPU-CX: g5f zap stage", {"g5e cp ok stores=15/15", "g5f list status=0 bytes=1480 counts=002c2d48 reads=161 apertures=46 check=0",
        "g5f smc 1/5 is_call_avail -> ok", "g5f smc 3/5 init_image -> ok", "g5f region read-back: 0 bytes differ", "g5f smc 5/5 auth_and_reset -> ok",
        "g5f exit fence done seen=4", "g5f ok calls=5/5 region=888 refused=0 exit=1 retries=0 gmem=3"}},
    {AGC_MODE_G6A, AGC_MODE_MAX, "G6a", "GPU-CX: g6a buffer 40000 bytes", {"g6a map st=0 smmu_stores_tried=0 check=0", "g6a store gpu 0201c = 00000045",
        "g6a words 06a00001 06a00002 06a00003 bad=0", "g6a state fence done seen=5", "g6a ok map=0 smmu_tried=0 stores=1 refused=0 retries=0"}},
    {AGC_MODE_G6B, AGC_MODE_MAX, "G6b", "GPU-CX: g6b 2d fill", {"g6b store gpu 0201c = 00000075", "g6b pixels inside=16384 outside=49152 bad=0 center=ffc08040 corner=a5a5a5a5",
        "g6b state fence done seen=6", "g6b ok stores=1 refused=0 retries=0" }},
    {AGC_MODE_G6C, AGC_MODE_MAX, "G6c", "GPU-CX: g6c adopting console rows 856-1879", {"g6c map adopt=0 st=0 smmu_stores_tried=0 check=0", "g6c store gpu 0201c = 0000014a",
        "g6c pixels bad=0", "samples ffffffff ffff0000 ff00ff00 ff0000ff", "g6c state fence done seen=7", "g6c held=10000 ms, pixels differing afterwards=0",
        "g6c ok map=0 smmu_tried=0 stores=1 refused=0 retries=0", "g5 slumber done", "g5f verdict=1", "g6a verdict=1", "g6b verdict=1", "g6c verdict=1"}},
};
static_assert(sizeof kStages / sizeof *kStages == AGC_MODE_MAX - AGC_MODE_POWER + 1, "a mode was added: give its stage a row (start line and PASS rows) here");

// ---- G7d-3: the host's stand-in for AmethystGpuPublish.cpp (which needs the real IOKit: NativeAdrenoPublish.cpp's service and user client). The
// stand-in checks what the probe hands to native_adreno_publish and runs the same rounds through the client core's dispatch() with the clock the
// service keeps (externalMethod's path), CPU views as clientMemoryForType gives them, and releaseAll with that clock as clientClose does. ----
static NativeAdrenoRingClock gG7fClock;        // the clock the service keeps (native_adreno_publish copies it)
// G7e-1b: NativeAdrenoPublish.cpp's externalMethod splits every fence wait into zero-timeout polls with a pause (the clock's idle) between them,
// and the core counts each poll that finds the fence unwritten as a timeout (G7e-1 on the phone: 3 before the hold). The stand-in does the same,
// with the service's statistics (NativeAdrenoPublish.cpp is not built here), and the CP runs the service's jobs only once a poll has missed.
extern "C" {volatile uint64_t native_adreno_wait_outer[4];}
extern "C" int amethyst_gpu_g7f_publish(NativeAdrenoVm *vm, NativeAdrenoSubmit *submit, NativeAdrenoRing *ring, const NativeAdrenoRingClock *clock,
                                        const NativeAdrenoTimer *timer, const NativeAdrenoAbiDeviceInfo *info, uint32_t in, uint32_t out, ag7f_result *r) {
    r->ran = 1;
    CHECK(vm == gGpuContext->vm() && submit == &gSubmit7 && ring == gRing && timer == &gTimer7 && info == &gInfo7 && in == gGpuContext->inputBits() &&
          out == amethyst_gpu_g5b_result.oas && info->va_size);
    const bool live = gG7iBoards && gG7iFault != "handover";   // G7f-1: our context handed over -> the real clock (decision 5)
    if (live) CHECK(clock == &gClock7i && clock->now_us(clock->cookie) != 0 && clock->idle == g7fIdle);
    else CHECK(clock && clock->now_us && clock->now_us(clock->cookie) == 0 && clock->idle == g7fIdle);   // decision 2: the zero clock, own wait bound
    CHECK(amethyst_gpu_g7e_guard.enabled && !amethyst_gpu_g7e_guard.refused && !gG7fClosed && amethyst_gpu_g7e.stop == AG7E_OK);   // decision 5
    ++gG7fPublished;
    if (gG7fFault == "publish") {r->stop = AG7F_PUBLISH; r->publish_status = kIOReturnNoMemory; return -1;}
    gG7fClock = *clock;
    r->service = 1; r->switching = live && gG7iFault != "switching" ? kIOReturnSuccess : kIOReturnNotReady;   // without a board context: off
    return 0;
}
static int g7fRound(ag7f_result *r, int (*stopped)(void), unsigned which, bool burst) {
    auto step = [&](IOReturn status) {
        ++r->steps;
        if (status == kIOReturnSuccess && !stopped()) return true;
        if (!r->stop) r->stop = stopped() ? (amethyst_gpu_g7f.stop == AG7F_GX ? AG7F_GX : AG7F_REFUSED) : status == kIOReturnTimeout ? AG7F_TIMEOUT : AG7F_SETUP;
        if (!r->failed_step) {r->failed_step = r->steps; r->failed_status = static_cast<uint32_t>(status);}
        return false;
    };
    auto call = [&](NativeAdrenoUserClient *uc, uint32_t method, const void *in, void *outp) {
        const size_t is = NativeAdrenoUserClient::inputSize(method), os = NativeAdrenoUserClient::outputSize(method);
        if (method != NativeAdrenoMethodWaitFence || !in || !gG7fClock.now_us) return uc->dispatch(method, is ? in : nullptr, is, os ? outp : nullptr, os, &gG7fClock);
        NativeAdrenoAbiWaitFence poll{};   // NativeAdrenoPublish.cpp (26c1da7) externalMethod, method 6
        std::memcpy(&poll, in, sizeof poll);
        const uint64_t timeout_us = poll.timeout_ns / 1000, began = gG7fClock.now_us(gG7fClock.cookie);
        poll.timeout_ns = 0;
        uint64_t waited = 0;
        IOReturn status;
        for (;;) {
            status = uc->dispatch(method, &poll, sizeof poll, os ? outp : nullptr, os, &gG7fClock);
            waited = gG7fClock.now_us(gG7fClock.cookie) - began;
            if (status != kIOReturnTimeout || waited >= timeout_us) break;
            native_adreno_wait_outer[2] = native_adreno_wait_outer[2] + 1;
            if (!gG7fClock.idle || gG7fClock.idle(gG7fClock.cookie)) break;
            if (gG7fPending) {const uint32_t w = gG7fPending; gG7fPending = 0; cp_run(w);}   // the GPU ran meanwhile
        }
        native_adreno_wait_outer[0] = native_adreno_wait_outer[0] + 1; native_adreno_wait_outer[1] = native_adreno_wait_outer[1] + waited;
        if (waited > native_adreno_wait_outer[3]) native_adreno_wait_outer[3] = waited;
        return status;
    };
    NativeAdrenoUserClient *uc = new NativeAdrenoUserClient;   // newUserClient: the service opens the core on its VM, submit object, ring and timer
    if (!step(uc->open(NativeAdrenoAbiVersion, gGpuContext->vm(), &gSubmit7, gRing, gGpuContext->inputBits(), amethyst_gpu_g5b_result.oas)) ||
        !step(uc->attachTimer(&gTimer7)) || !step(uc->attachDeviceInfo(&gInfo7)) || !step(uc->setScope(0, 0, 0))) return -1;
    const uint64_t ib = burst ? 0x20040000ull : 0x20030000ull + 0x4000ull * which, tgt = ib + 0x1000;
    const NativeAdrenoAbiBoAlloc alloc{0x1000, 12, 0};
    uint64_t handle[2] = {};
    IOMemoryMap *map[2] = {};
    bool ok = true;
    for (unsigned i = 0; i < 2 && ok; ++i) {
        NativeAdrenoAbiBoAllocReply a{};
        ok = step(call(uc, NativeAdrenoMethodBoAlloc, &alloc, &a));
        handle[i] = a.handle;
        const NativeAdrenoAbiBoMap m{a.handle, i ? tgt : ib, i ? 3u : 1u, 0, 2, 0};
        NativeAdrenoAbiBoMapReply mr{};
        if (ok) ok = step(call(uc, NativeAdrenoMethodBoMap, &m, &mr));
        const NativeAdrenoAbiBoCpuMap cm{a.handle};
        NativeAdrenoAbiBoCpuMapReply cr{};
        if (ok) ok = step(call(uc, NativeAdrenoMethodBoCpuMap, &cm, &cr));
        NativeAdrenoMemory *memory = ok ? uc->memoryOf(a.handle) : nullptr;
        if (ok) ok = step(memory && memory->descriptor() ? kIOReturnSuccess : kIOReturnNotReady);
        if (ok) {map[i] = memory->descriptor()->map(kIOMapAnywhere); ok = step(map[i] ? kIOReturnSuccess : kIOReturnNoMemory);}
        if (ok) {gG7eBo[i] = {a.handle, i ? tgt : ib, memory, map[i], reinterpret_cast<volatile uint32_t *>(map[i]->getVirtualAddress())};}
    }
    int matched = -1;
    if (ok) {
        volatile uint32_t *iw = gG7eBo[0].cpu, *tw = gG7eBo[1].cpu;
        for (unsigned i = 0; i < 1024; ++i) tw[i] = 0xdeadbeefu;
        uint64_t fence = 0;
        for (unsigned j = 0; j < (burst ? 32u : 1u) && ok; ++j) {
            const uint32_t one = 0xb0000000u | j, three[3] = {0x0badc0deu, 0xfeed0000u | (0x10u + which), 0x600d0a81u};
            const unsigned dwords = burst ? g7eWrites(iw + 4 * j, tgt, j, &one, 1) : g7eWrites(iw, tgt, 0, three, 3);
            NativeAdrenoAbiSubmit sb{};
            sb.buffer_count = 1;
            sb.buffers[0] = {handle[0], ib + (burst ? 16ull * j : 0), static_cast<uint64_t>(dwords) * 4};
            NativeAdrenoAbiSubmitReply sr{};
            ok = step(dwords ? kIOReturnSuccess : kIOReturnInternalError) && step(call(uc, NativeAdrenoMethodSubmit, &sb, &sr));
            fence = sr.fence;
        }
        r->fence[burst ? 2 : which - 1] = fence;
        const NativeAdrenoAbiWaitFence wait{fence, 50000000ull};
        if (ok && step(call(uc, NativeAdrenoMethodWaitFence, &wait, nullptr))) {
            if (burst) {matched = 0; for (unsigned i = 0; i < 32; ++i) matched += tw[i] == (0xb0000000u | i);}
            else matched = (tw[0] == 0x0badc0deu) + (tw[1] == (0xfeed0000u | (0x10u + which))) + (tw[2] == 0x600d0a81u) + (tw[3] == 0xdeadbeefu);
        } else ok = false;
    }
    for (auto &b : gG7eBo) if (b.map) {b.map->release(); b.map = nullptr; b.cpu = nullptr;}
    if (ok) {step(uc->releaseAll(&gG7fClock, 50000)); delete uc;}   // clientClose; a stuck job: the connection is left, no further wait
    return ok ? matched : -1;
}
extern "C" void amethyst_gpu_g7f_rounds(ag7f_result *r, int (*stopped)(void)) {
    CHECK(stopped == g7fStopped && gG7fPublished == 1);
    r->matched[0] = r->matched[1] = r->burst = -1;
    gG7fLate = true;
    r->matched[0] = g7fRound(r, stopped, 1, false);
    if (r->matched[0] >= 0) r->matched[1] = g7fRound(r, stopped, 2, false);
    if (r->matched[1] >= 0) r->burst = g7fRound(r, stopped, 3, true);
    gG7fLate = false;
    if (gG7fPending) {const uint32_t w = gG7fPending; gG7fPending = 0; cp_run(w);}   // a job no wait looked at (the CP runs it as before)
    r->opened = 1u + (r->matched[0] >= 0) + (r->matched[1] >= 0);                      // the service's counters: connections opened, closed
    r->closed = static_cast<unsigned>((r->matched[0] >= 0) + (r->matched[1] >= 0) + (r->burst >= 0));
    if (!r->stop) r->stop = r->matched[0] == 4 && r->matched[1] == 4 && r->burst == 32 ? AG7F_OK : AG7F_WORDS;
    if (r->stop == AG7F_OK) {   // the closed switch alone, while GX is still on (the gate would pass): nothing reaches the bus or is counted
        const ag7e_guard &g = amethyst_gpu_g7e_guard;
        const unsigned before = g.wptr + g.tlbival + g.tlbiasid + g.tlbsync;
        const uint64_t hash = gHwHash;
        uint32_t v = 0;
        CHECK(!g5dGate(nullptr) && g5eRingRead(nullptr, 0x0048 / 4, &v) == 0);   // open: a listed read passes
        gG7fClosed = true;
        CHECK(g5eRingRead(nullptr, 0x0048 / 4, &v) == 1 && g7eStore(AG7E_WPTR, 1) == 1 && g5bwWrite32(nullptr, 0x207f0, 0) == 1 && g7eTimerRead(nullptr, AG7E_TIMER_LO, &v) == 1);
        gG7fClosed = false;
        CHECK(g.wptr + g.tlbival + g.tlbiasid + g.tlbsync == before && gHwHash == hash && !g.refused);
    }
}

// ---- G7e-1: the host's stand-in for AmethystGpuMetal.cpp (IOGPUFamily's load, the class window and registration need the real IOKit). It checks
// when the probe calls it (after the rounds through the service passed, before the hold, with the fence on), the property table and the open
// answer for every type; the probe's own code (order, rows, ticks, verdict, screen) runs as on the phone. ----
extern "C" int amethyst_gpu_g7g_load(void) {
    CHECK(amethyst_gpu_g7f.stop == AG7F_OK && ag7f_verdict(&amethyst_gpu_g7f) == 1 && !gG7dHolding && !amethyst_gpu_g7d.seconds && !gG7fClosed);
    CHECK(gGuardsArg == 0 && amethyst_gpu_g7e_guard.enabled && !amethyst_gpu_g7e_guard.refused && gG7fPublished == 1 && !gG7gLoads);
    CHECK(gLog.find("g7e1 loading com.apple.iokit.IOGPUFamily next") != std::string::npos && gLog.find("g7d hold: GX stays on") == std::string::npos);
    ++gG7gLoads;
    return gG7gFault == "kext" ? static_cast<int>(0xdc008016u) : 0;   // kOSKextReturnNotFound
}
extern "C" void amethyst_gpu_g7g_register(ag7g_result *r) {
    CHECK(gG7gLoads == 1 && r->ran && r->stage == 1 && !r->kext && !r->registered);
    static const char *const want[AG7G_PROPS][2] = {
        {"MetalPluginName", "NativeAdrenoMetal"}, {"MetalPluginClassName", "NativeAdrenoMetalDevice"}, {"NativeSandboxGrantProcess", "backboardd"}};
    for (unsigned i = 0; i < AG7G_PROPS; ++i) CHECK(!std::strcmp(ag7g_props[i][0], want[i][0]) && !std::strcmp(ag7g_props[i][1], want[i][1]));
    for (uint32_t type = 0; type <= 0x10000u; ++type) CHECK(ag7g_open_answer(type) == AG7G_UNSUPPORTED);   // decision 2: every open refused
    r->stage = 2;
    r->parent_bytes = gG7gFault == "parent" ? 144u : AG7G_PARENT_BYTES;
    if (r->parent_bytes != AG7G_PARENT_BYTES) {r->stop = AG7G_PARENT; r->status = kIOReturnNotFound; return;}
    if (gG7gFault == "window") {r->stop = AG7G_WINDOW; r->status = kIOReturnNoResources; return;}
    r->stage = 3; r->class_bytes = AG7G_PARENT_BYTES; r->props = AG7G_PROPS; r->stage = 4;
    if (gG7gFault == "attach") {r->stop = AG7G_ATTACH; r->status = 0xe00002d9u; return;}   // kIOReturnNotAttached
    r->registered = 1; r->stage = 5; r->stop = AG7G_OK;
    ++gG7gRegistered;
}
extern "C" void amethyst_gpu_g7g_report(ag7g_report *p) {
    ++gG7gReports;
    if (!gG7dHolding && amethyst_gpu_g7d.stop && !gG7gEndScreen) {   // g7gEnd's first call: the hold's last screen is still up
        const ag7d_state &s = amethyst_gpu_g7d;
        const int v7 = ag7d_verdict(&s);
        char l1[AG5S_COLS + 1], l2[AG5S_COLS + 1];
        std::snprintf(l1, sizeof l1, "G7D %s CODE %d", v7 == 1 ? "DONE" : "STOP", v7);
        std::snprintf(l2, sizeof l2, "MAX %d.%d C %d.%d C", s.max[0] / 10, s.max[0] % 10, s.max[1] / 10, s.max[1] % 10);
        check_screen(l1, l2);
        gG7gEndScreen = true;
    }
    p->property_reads = gG7gReads; p->name_reads = gG7gNameReads;
    std::snprintf(p->reader, sizeof p->reader, "%s", gG7gReads ? "mediaserverd" : "");
    std::snprintf(p->name_reader, sizeof p->name_reader, "%s", gG7gNameReads ? "mediaserverd" : "");
    p->refused = gG7gOpens - gG7gServed; p->served = gG7gServed; p->open_rows = gG7gOpens;
    for (unsigned i = 0; i < gG7gOpens; ++i) {std::snprintf(p->opener[i], sizeof p->opener[i], "backboardd"); p->open_type[i] = gG7gOpenType[i];}
    p->askers = gG7gNameReads ? 3 : 0;
    const char *names[3] = {"backboardd", "SpringBoard", "mediaserverd"};
    for (unsigned i = 0; i < p->askers; ++i) {std::snprintf(p->asker[i], sizeof p->asker[i], "%s", names[i]); p->asker_reads[i] = 1;}
}
extern "C" void amethyst_gpu_g7g_hang(ag7g_hang *h) {
    h->hangs = gG7gFault == "hang" ? 1u : 0u;   // native_adreno_recovery[0]
}
// ---- G7f-0: the host's stand-in for AmethystGpuTrust.cpp (the kernel's trust cache lookup and add-on counters). Called once, by the probe,
// after the rounds and before IOGPUFamily's load; gG7hFault selects what the kernel reports. ----
static std::string gG7hFault;
#if __has_include("NativeAdrenoPluginChoice.h")   // g9a's driver: the add-on also holds NativeMetal
static const int kG9aFiles = AG7H_FILES_G9A;
extern "C" void native_adreno_health(uint32_t *) {CHECK(!"the plugin choice ran without its switch");}
extern "C" void proc_signal(int, int) {CHECK(!"a process ended without the switch");}
extern "C" {int current_thread_aborted(void) {return 0;} int get_system_inshutdown(void) {return 0;}}   // g9a-nm-fix-1: check-long-wait.py tests them
#else
static const int kG9aFiles = 0;
#endif
static unsigned gG7hCalls;
extern "C" void amethyst_gpu_g7h_trust(ag7h_trust *t) {
    CHECK(amethyst_gpu_g7f.stop == AG7F_OK && !gG7dHolding && !gG7gLoads && !gG7hCalls && t->ran == 0);
    CHECK(gLog.find("g7e1 before the hold: submit timeouts") != std::string::npos);
    ++gG7hCalls;
    t->ran = 1;
    t->apple = gG7hFault == "apple" ? 0u : 0x20001u;
    t->vulkan = gG7hFault == "vulkan" ? 0u : 0x20001u;
    t->metal = gG7hFault == "metal" ? 0u : 0x20001u;
    t->absent = gG7hFault == "absent" ? 0x20001u : 0u;
    // "files": one file neither written nor equal (the sum rule); "failed": a write failure counted (the failure rule)
    // W4b: "w4" = the W4 add-on (8 files) with amethyst-wifi=7; "w4-short" = only M1's 6 with =7; "w4-unset" = 8 files without =7
    const int n = (gG7hFault == "w4" || gG7hFault == "w4-unset" ? AG7H_FILES_W4 : AG7H_FILES) + kG9aFiles;
    t->files = n; t->written = gG7hFault == "files" ? n - 1 : n; t->same = 0; t->failed = gG7hFault == "failed" ? 1 : 0;
    t->error = gG7hFault == "failed" ? 28 : 0;
    t->stage = gG7hFault == "mount" ? 3 : 5; t->status = gG7hFault == "mount" ? 1 : 0;
    t->stage2 = 1; t->status2 = 2; t->stage3 = 1; t->status3 = 2;   // no daemons or wallpaper in this add-on
}

// ---- G7f-1: the host's stand-ins for AmethystGpuLive.cpp (the driver's board context, the CP and the accelerator's clients need the phone).
// gG7iFault: "handover" (the board context refused), "switching" (publish leaves switching off), "accepted" / "stuck" (the self-test's CP),
// "noserve" (backboardd never opens), "noswitch" (opens, but no job switches tables), "refused" (a driver write outside the guard at 120 s; was the GBIF halt until G7f-1c-a). ----
extern "C" int amethyst_gpu_g7i_board(NativeAdrenoGpuContext *c) {
    CHECK(gLiveArg == 1 && c == gGpuContext && !gG7fPublished && !gG7iBoards && amethyst_gpu_g7e.stop == AG7E_OK && amethyst_gpu_g7i.ran && !amethyst_gpu_g7i.handed);
    ++gG7iBoards;
    return gG7iFault == "handover" ? -1 : 0;
}
extern "C" unsigned amethyst_gpu_g7i_mode(void) {
    CHECK(gG7fPublished == 1);
    return gG7iFault == "handover" || gG7iFault == "switching" ? 0u : 1u;   // NativeAdrenoSubmit::tableMode(): 0 when switching never started
}
extern "C" void amethyst_gpu_g7i_selftest(NativeAdrenoGpuContext *c, NativeAdrenoSubmit *submit, const NativeAdrenoRingClock *clock, ag7i_self *r) {
    const ag7e_guard &g = amethyst_gpu_g7e_guard;
    CHECK(c == gGpuContext && submit == &gSubmit7 && clock == &gClock7i && g.wide && g.kernel_ttbr0 == gGpuContext->vm()->ttbr0() &&
          (g.kernel_ttbr0 >> 48) == AG7I_KERNEL_ASID && !g.refused && !g.ttbr0);
    CHECK(amethyst_gpu_g7f.stop == AG7F_OK && !gG7gLoads && !gG7hCalls && !gG7dHolding && !gG7iSelfs && !gG7fClosed);
    CHECK(gLog.find("g7d3 rounds 4 4 burst 32") != std::string::npos);   // after the rounds through the service
    ++gG7iSelfs;
    r->ran = 1; r->kernel_ttbr0 = g.kernel_ttbr0; r->process_ttbr0 = G7I_PROCESS_TTBR0; r->fence = 75; r->step = 7;
    CHECK(g5bwWrite64(nullptr, AG7E_CB + AG7I_TTBR0, r->process_ttbr0) == 0 && g.ttbr0 == 1);   // mode 1: the CPU installs the process table
    if (gG7iFault == "stuck") {r->step = 6; r->status = 0xe00002d6u;   // the kernel's kIOReturnTimeout
        r->stop = ag7i_self_judge(r->status, r->kernel_ttbr0, r->process_ttbr0, 0); return;}
    r->seen = gG7iFault == "accepted" ? r->kernel_ttbr0 : r->process_ttbr0;
    r->stop = ag7i_self_judge(0, r->kernel_ttbr0, r->process_ttbr0, r->seen);
    CHECK(g5bwWrite64(nullptr, AG7E_CB + AG7I_TTBR0, r->kernel_ttbr0) == 0);                     // forgetVm: the kernel table back
    CHECK(g5bwWrite32(nullptr, AG7E_CB + 0x610, 16) == 0 && g5bwWrite32(nullptr, AG7E_CB + 0x7f0, ~0u) == 0);   // destroyVm: TLBIASID + TLBSYNC
    CHECK(g.ttbr0 == 2 && !g.refused);
}
extern "C" void amethyst_gpu_g7i_forward(unsigned on) {
    CHECK(on == 1 && gG7gRegistered == 1 && amethyst_gpu_g7i.self_verdict == 1 && gG7iSelfs == 1 && !gG7dHolding && !gG7iForwards);
    {const unsigned refused = gG7kPowerRefused; g7kPower(0); CHECK(gG7kPowerRefused == refused + 1 && !gG7kPowerN[0] && !gG7fClosed);}   // G7f-1e: none before the forward
    ++gG7iForwards;
}
extern "C" void amethyst_gpu_g7i_stats(ag7i_live *l) {
    CHECK(gG7iForwards == 1 || !gG7dHolding);
    const unsigned t = gG7dHolding ? gHoldSeconds : 0;
    const bool open = t >= 5 && gG7iFault != "noserve";   // backboardd opens a few seconds into the hold
    l->served = open ? 2 : 0; l->forwarded = open ? 6 : 0; l->forward_refused = open ? 4 : 0; l->refused = 1;
    l->switches_cpu = open && gG7iFault != "noswitch" ? 3 * t : 0; l->live_vms = open ? 1 : 0;
    l->faults = 0; l->hangs = 0; l->stalls = open ? 2 : 0; l->stall3 = gG7iFault == "refused" && t >= 120 ? 1 : 0;
    if (gG7dHolding && open) {   // G7f-1b: backboardd's jobs; "stuckjob": one never completes from 30 s on; "poisoned" (G7f-1c-a): the ring dies at 30 s
        l->submits = 69 + 2 * t;
        l->completed = (gG7iFault == "stuckjob" || gG7iFault == "poisoned") && t >= 30 ? 69 + 2 * 30 - 1 : l->submits;
    }
    l->ring_dead = gG7dHolding && gG7iFault == "poisoned" && t >= 30 ? 1u : 0u;
    // G7f-1d "leak": a dead backboardd's teardown fails from 50 s on and the retries never finish it (pending 1, longest 0 s at 50, 10 s at 60)
    const bool leak = gG7dHolding && gG7iFault == "leak" && t >= 50;
    l->pending = leak ? 1u : 0u; l->leak_s = leak ? t - 50 : 0u;
    // G7f-1e: the driver's power hook as the submit path calls it (the host's live hold runs no jobs): at 20 s once for each why, with 0x092a
    // reading 0xdeafbead for the three stall readings only, and the RPMh power state word marked
    if (gG7dHolding && t == 20 && open && &native_adreno_power_probe && native_adreno_power_probe) {
        poke(GPU0 + 0x092au * 4u, 0); poke(GMU + 0x46fa4u, 0x5a5a0001u);
        native_adreno_power_probe(0);
        poke(GPU0 + 0x092au * 4u, 0xdeafbeadu);
        for (unsigned why = 1; why <= 4; ++why) native_adreno_power_probe(why);   // 4: not a reason, ignored
        poke(GPU0 + 0x092au * 4u, 0); poke(GMU + 0x46fa4u, 0);
        ++gG7kPowerCalls;
    }
    // G7f-1g: the map idle as the driver's 500 ms of 1 ms slices call it, back to back (3000 polls = 60 ms > g7fIdle's 50 ms bound): it never
    // stops while the service is open and GX held; the display's fence reader reads the ring's newest fence while backboardd's opens are forwarded
    if (gG7dHolding && t == 20 && open && &native_adreno_map_idle && native_adreno_map_idle) {
        unsigned stops = 0;
        for (unsigned i = 0; i < 3000; ++i) stops += native_adreno_map_idle(nullptr) ? 1u : 0u;
        gG7lMapChecked = stops ? 2u : 1u;
        uint32_t sub = 0, ret = 0;
        gG7lFenceNow = amethyst_gpu_fence_now(&sub, &ret) == 0 && gRing && sub == gRing->lastSubmitted() && int32_t(sub - ret) >= 0 ? 1u : 2u;
    }
}
extern "C" void amethyst_gpu_g7i_slot(const ag7i_live *l, unsigned t, int verdict, const volatile unsigned *sync, const volatile unsigned *twice) {   // G7f-1d: the rows need the phone
    CHECK(l == &amethyst_gpu_g7i && gG7dHolding && t == gHoldSeconds && verdict == gG7iVerdict && (verdict == 0) == !l->verdict_at);
    CHECK((sync != nullptr) == (gWsyncArg == 1));
    CHECK((twice != nullptr) == (gTwiceArg == 1 && gWsyncArg != 1));   // G7f-1e: never both
    if (twice && twice[0]) ++gG7kSlotsTwice;
    ++gG7kSlots;
    if (verdict) ++gG7kSlotsVerdict;
    if (sync && sync[0]) ++gG7kSlotsSync;
}
extern "C" void amethyst_gpu_g7i_diag(unsigned t, unsigned why) {   // G7f-1b: the driver's records need the phone; when and why it is called
    CHECK(gG7iForwards == 1 && gG7dHolding && why <= 4 && (why == 1 || why >= 3 || t % AG7I_DIAG_EVERY == 0));
    if (why == 4) {CHECK(t == 60 && gG7iFault == "leak" && !gG7iDiagLeak); ++gG7iDiagLeak;}
    ++gG7iDiags;
    if (why == 0 && t == 0) ++gG7iDiagZero;   // W3 diet: the first dump
    if (why == 1) {CHECK(t == 40 && (gG7iFault == "stuckjob" || gG7iFault == "poisoned") && !gG7iDiagStuck); ++gG7iDiagStuck;}
    if (why == 3) {CHECK(t == 30 && gG7iFault == "poisoned" && !gG7iDiagDead); ++gG7iDiagDead;}
    if (why == 2) {CHECK(t == amethyst_gpu_g7d.hold && !gG7iDiagEnd); ++gG7iDiagEnd;}
}
// G8a: the [g8] row hook (NativeGOPPresenter.cpp in the G8 display archive; weak in the probe): called every 60 s of the live hold, nowhere else
static std::vector<unsigned> gG8Rows;
static std::vector<std::pair<uint32_t, uint32_t>> gG8Flags;   // G8a judge inputs per row: the watcher's GPU fault and stuck-job flags
extern "C" void amethyst_gpu_g8_row(unsigned t, uint32_t faults, uint32_t stuck) {CHECK(gG7dHolding); gG8Rows.push_back(t); gG8Flags.push_back({faults, stuck});}
static int g7iHostEnd(void) {
    CHECK(gG7iForwards == 1);
    if (gHoldSeconds < 660) return 0;   // the phone's hold has no end
    std::vector<unsigned> want;
    for (unsigned t = 60; t <= 660; t += 60) want.push_back(t);
    CHECK(gG8Rows == want);             // every 60 s, closed service or not (the row is the presenter's)
    // G8a boot 2: with amethyst-stage the screen asks the stage for its status every 5 s of the hold (not at the verdict second); without, never
    if (gG7iFault == "ok") CHECK(gStageCalls >= 120 && gLog.find("screen: stage G8A (its own status; g7f1 in the log only)") != std::string::npos);
    else CHECK(!gStageCalls && gLog.find("screen: stage") == std::string::npos);
    // G8a judge inputs: an SMMU fault (closed at 20 s) reaches every row as faults >= 1 (-804); a stuck job (40 s) as stuck 1 (-805); clean runs 0/0
    for (const auto &f : gG8Flags) {
        if (gG7iFault == "smmu") CHECK(f.first >= 1 && !f.second);
        else if (gG7iFault == "stuckjob") CHECK(!f.first && f.second == 1);
        else if (gG7iFault == "ok" || gG7iFault == "ok300") CHECK(!f.first && !f.second);
    }
    return 1;
}

// gr2b: what OUR start-up code left in the driver, nothing set by this test: the buffer reader (until gr2 only the other board's start-up set it,
// so every capture said "no buffer") and the 8 channels, in the numbers Turnip gets and in the registers hw_init wrote.
static unsigned gPhysReads;
extern "C" unsigned int ml_phys_read_word(vm_offset_t physical) {   // RAM as the hardware reads it: the simulated buffers' pages
    ++gPhysReads;
    for (IOBufferMemoryDescriptor *d : fixture.live) for (size_t at = 0; at < d->bytes; at += 4096) {
        size_t length = 0;
        const uint64_t p = d->getPhysicalSegment(at, &length, kIOMemoryMapperNone);
        if (physical >= p && physical < p + 4096) return *reinterpret_cast<uint32_t *>(static_cast<char *>(d->raw) + at + (physical - p));
    }
    std::fprintf(stderr, "read outside every buffer: %llx\n", (unsigned long long)physical); std::exit(1);
}
static void gr2bCheck() {
    const bool on = gLcArg != 0;
    CHECK(native_adreno_reset_every == ((gLcArg & AMS_RESET) ? 1u : 0u));                              // gr2c: only its own bit
    CHECK(gLog.find((gLcArg & AMS_RESET) ? "[gr2c] switches: reset before every job 1\n" : "[gr2c] switches: reset before every job 0\n") != std::string::npos);
    CHECK((gLog.find((gLcArg & AMS_RESET) ? "[gr2c] t=600 s reset before every job on: jobs +" : "[gr2c] t=600 s reset before every job off: jobs +") != std::string::npos) == on);
    unsigned nc = 0;
    for (const auto &s : gHwStores) if (s.first == GPU0 + 4u * 0x440u || s.first == GPU0 + 4u * 0x5ecu) {++nc; CHECK(s.second == 1);}
    CHECK(nc == 2);                                                                                    // the GPU: 8 channels, always
    CHECK(gInfo7.macrotile_mode == ((gLcArg & AMS_TILE8) ? 1u : 0u) && gInfo7.ubwc_version == 4 && gInfo7.highest_bank_bit == GPB_UBWC_HBB);
    CHECK(!on == !native_adreno_dram_read32 && gSplitThreads == (on ? 1u : 0u));                      // set by g2Arm, by nobody else
    CHECK((gLog.find("[gr2b] switches: 8 channels ") != std::string::npos) && (gLog.find("buffer reader set") != std::string::npos) == on);
    CHECK((gLog.find("Turnip is told 8 (") != std::string::npos) == !!(gLcArg & AMS_TILE8) && (gLog.find("[gr2b] t=600 s touch: no counters") != std::string::npos) == on);
    NativeAdrenoVm *vm = gGpuContext->vm();
    static NativeAdrenoMemory memory; uint64_t handle = 0; uint32_t word[4] = {};
    CHECK(!memory.allocateSystem(8192, amethyst_gpu_g5b_result.oas, 8192, false) && !memory.mapping());   // an app's buffer: the kernel has no mapping of it
    uint32_t *raw = static_cast<uint32_t *>(fixture.live.back()->raw);
    for (unsigned i = 0; i < 2048; ++i) raw[i] = 0x70000000u + i;
    CHECK(!vm->map(&memory, 0, 0x7f000000ull, 3, 1, 2, &handle));
    gPhysReads = 0;
    const IOReturn status = vm->peekWordsUncached(0x7f000000ull + 4092, word, 4);                         // across two pages that do not lie together
    if (!on) {CHECK(status && !gPhysReads); return;}                                                      // gr2's fault, seen here
    CHECK(!status && gPhysReads == 4 && word[0] == 0x700003ffu && word[1] == 0x70000400u && word[3] == 0x70000402u);
    // only XNU's own RAM, whole words
    const uint64_t base = gPhysBase, size = gPhysSize; uint32_t v = 0; gPhysReads = 0;
    gPhysBase = 0x8bf87c000ull; gPhysSize = 0x200000000ull;                                               // this phone's
    for (const uint64_t bad : {0x8bf87bffcull, 0xabf87c000ull, 0x8f2bab002ull, 0ull, ~0ull - 3}) CHECK(native_adreno_dram_read32(bad, &v));
    CHECK(native_adreno_dram_read32(0x8f2bab000ull, nullptr) && !gPhysReads);
    gPhysBase = base; gPhysSize = size;
}
int main(int argc, char **argv) {
    CHECK(argc == 2 || argc == 3);
    gArg = argv[1];
    gMyMode = static_cast<unsigned>(std::strtoul(gArg, nullptr, 0));
    seed();
    if (argc == 3 && !std::strcmp(gArg, "22") && !std::strncmp(argv[2], "live", 4)) {
        // G7f-1: amethyst-gpu-guards=0 with amethyst-gpu-live=1 (live-off: =0, refused). The board context handover, the real clock, the widened
        // fence, the self-test, the forward, then the live hold (no end on the phone; the host ends it at 660 s).
        const std::string n = argv[2];
        gQuietArg = true; gQuietAbsent = true; gGuardsArg = 0;
        gLiveArg = n == "live-off" ? 0 : 1;
        if (n == "live-ok300") gHoldArg = 300;   // the diagnostic window (amethyst-gpu-hold=300)
        // W3: live-diet = live-ok300 with amethyst-gpu-logdbg=0 (the diet); the thermal runs at 763 MHz (level 6), logdbg absent, window 300 s
        if (n == "live-diet") {gHoldArg = 300; gLogDbgArg = 0;}
        if (n == "live-quiet") {gHoldArg = 300; gLogDbgArg = -1; gLogArg = -1;}   // G8a boot 2: as the phone (no amethyst-gpu-log = level 1, no logdbg)
        if (n.rfind("live-thermal", 0) == 0) {gHoldArg = 300; gLogDbgArg = -1; gMhzArg = 6; gHoldNoReply = n == "live-thermal-noreply";}
        if (n == "live-wsync" || n == "live-ok300" || n == "live-off" || n == "live-twicesync") gWsyncArg = n == "live-ok300" ? 0 : 1;
        if (n == "live-twice" || n == "live-twicesync" || n == "live-off") gTwiceArg = 1;   // G7f-1e: =1 writes WPTR twice; refused with wptr-sync / without the forward
        if (n == "live-ok300") gTwiceArg = 0;   // live-off: =1 refused without the forward   // G7f-1d: =1 reads WPTR back; =0 refused (plain stores)
        if (n == "live-gr2b") gLcArg = 2140927991u;    // the image's own number; gr2c's fallback (only the reset off)
        if (n == "live-gr2c") gLcArg = 4288411639u;    // gr2c: with the reset before every job
        if (n == "live-gr2b4") gLcArg = 1604057079u;   // the fallback's: only the 8 channels off
        CHECK(!native_adreno_dram_read32);
        gG7iEnd = g7iHostEnd;
        gG7iFault = n.rfind("live-", 0) == 0 ? n.substr(5) : "";
        if (gG7iFault == "ok") gStageArg = "g8a";   // G8a boot 2: the stage's own screen in the clean live run
        if (gG7iFault == "hot") gHoldFault = "hot";
        if (gG7iFault == "smmu") gHoldFault = "smmu";
        tsens_set(4, (1u << 21) | 521); tsens_set(5, (1u << 21) | 524);
        {   // the widened fence alone: exactly these offsets and values, and only once wide is set
            ag7e_guard w{};
            w.enabled = 1; w.kernel_ttbr0 = (2ull << 48) | 0x80000000ull;
            for (uint64_t off = 0; off < 0x40000; off += 4) {
                CHECK(!ag7i_wide_allowed(&w, AG7E_SMMU, 4, off, 0) && !ag7i_wide_allowed(&w, AG7E_SMMU, 8, off, G7I_PROCESS_TTBR0));
            }
            w.wide = 1;
            for (uint64_t off = 0; off < 0x40000; off += 4) {
                CHECK(ag7i_wide_allowed(&w, AG7E_SMMU, 4, off, 0) == (off == 0x20618));
                CHECK(ag7i_wide_allowed(&w, AG7E_SMMU, 4, off, 1) == (off == 0x20058 || off == 0x20008));
                CHECK(ag7i_wide_allowed(&w, AG7E_SMMU, 8, off, G7I_PROCESS_TTBR0) == (off == 0x20020));
                CHECK(!ag7i_wide_allowed(&w, AG7E_GPU, 4, off, 0) && !ag7i_wide_allowed(&w, AG7E_GPU, 4, off, 1));
            }
            CHECK(!ag7i_wide_allowed(&w, AG7E_SMMU, 4, 0x20618, 1) && !ag7i_wide_allowed(&w, AG7E_SMMU, 4, 0x20008, 2) && !ag7i_wide_allowed(&w, AG7E_SMMU, 4, 0x20058, 0));
            CHECK(ag7i_ttbr0_ok(w.kernel_ttbr0, w.kernel_ttbr0) && !ag7i_ttbr0_ok(w.kernel_ttbr0, w.kernel_ttbr0 + 0x1000) && !ag7i_ttbr0_ok(0, 2ull << 48));
            CHECK(!ag7i_ttbr0_ok(w.kernel_ttbr0, (15ull << 48) | 0x81234000ull) && !ag7i_ttbr0_ok(w.kernel_ttbr0, (16ull << 48) | 0x81234800ull));
            CHECK(!ag7i_ttbr0_ok(w.kernel_ttbr0, (16ull << 48) | (1ull << 40)) && !ag7i_ttbr0_ok(w.kernel_ttbr0, 16ull << 48) && !ag7i_ttbr0_ok(w.kernel_ttbr0, 0x81234000ull));
            CHECK(ag7i_ttbr0_ok(w.kernel_ttbr0, (65535ull << 48) | ((1ull << 40) - 0x1000)));
            for (const uint64_t bad : std::initializer_list<uint64_t>{(15ull << 48) | 0x81234000ull, (16ull << 48) | 0x81234800ull, (16ull << 48) | (1ull << 40), 16ull << 48,
                                       w.kernel_ttbr0 + 0x1000, (2ull << 48) | 0x81234000ull})   // through the widened fence itself
                CHECK(!ag7i_wide_allowed(&w, AG7E_SMMU, 8, 0x20020, bad));
            CHECK(ag7i_wide_allowed(&w, AG7E_SMMU, 8, 0x20020, w.kernel_ttbr0));
            const unsigned before = w.wptr;
            CHECK(ag7e_allow(&w, AG7E_SMMU, 8, 0x20020, G7I_PROCESS_TTBR0) && w.ttbr0 == 1 && ag7e_allow(&w, AG7E_SMMU, 4, 0x20618, 0) && w.tlbiall == 1);
            CHECK(ag7e_allow(&w, AG7E_SMMU, 4, 0x20058, 2) && w.fsr == 1 && ag7e_allow(&w, AG7E_SMMU, 4, 0x20008, 1) && w.resume == 1 && w.wptr == before);
            CHECK(!ag7e_allow(&w, AG7E_GPU, 4, 0xf114, 1) && w.refused == 1 && w.first_offset == 0xf114);
            CHECK(!ag7e_allow(&w, AG7E_SMMU, 8, 0x20020, G7I_PROCESS_TTBR0) && w.ttbr0 == 1);   // after a refusal nothing passes
            CHECK(ag7i_self_judge(0, 1, 2, 2) == AG7I_SELF_IGNORED && ag7i_self_judge(0, 1, 2, 1) == AG7I_SELF_ACCEPTED && ag7i_self_judge(0, 1, 2, 3) == AG7I_SELF_SETUP);
            CHECK(ag7i_self_judge(0xe00002d6u, 1, 2, 2) == AG7I_SELF_STUCK && ag7i_self_judge(0xe00002bcu, 1, 2, 2) == AG7I_SELF_SETUP);
        }
        amethyst_gpu_read_start();
        const ag7i_live &l = amethyst_gpu_g7i;
        const ag7e_guard &g = amethyst_gpu_g7e_guard;
        const bool on = gLiveArg == 1;
        const bool handed = on && gG7iFault != "handover", switching = handed && gG7iFault != "switching";
        const int self = !switching ? -221 : gG7iFault == "accepted" ? -222 : gG7iFault == "stuck" ? -223 : 1;
        const bool forward = self == 1, stuck = self == -223;
        char line[300];
        CHECK(gLog.find(on ? "amethyst-gpu-live=1: G7f-1" : "amethyst-gpu-live=0: refused (G7f-0 behaviour)") != std::string::npos);
        CHECK(gG7iBoards == (on ? 1u : 0u) && l.ran == (on ? 1u : 0u) && gG7fPublished == 1 && gG7iSelfs == (switching ? 1u : 0u) && gG7iForwards == (forward ? 1u : 0u));
        CHECK(g.wide == (switching ? 1u : 0u) && (gLog.find("fence widened") != std::string::npos) == switching && !gG7fClosed == false);
        if (on) {
            std::snprintf(line, sizeof line, "g7f1 board context handed over: %d; clock %s\n", handed ? 0 : -1, handed ? "real" : "zero");
            CHECK(gLog.find(line) != std::string::npos && l.handed == handed && l.switching == (switching ? 0u : uint32_t(kIOReturnNotReady)) && l.mode == (switching ? 1u : 0u));
            CHECK(l.self_verdict == self && gLog.find("g7f1 board context handed over") < gLog.find("g7d3 publish status"));
        }
        if (switching) {
            std::snprintf(line, sizeof line, "g7f1 self-test: %s; step %u status %x fence 75;", ag7i_self_text[stuck ? AG7I_SELF_STUCK : self == 1 ? AG7I_SELF_IGNORED : AG7I_SELF_ACCEPTED],
                          stuck ? 6u : 7u, stuck ? 0xe00002d6u : 0u);
            CHECK(gLog.find(line) != std::string::npos && gLog.find("fence widened") < gLog.find("g7d3 rounds 4 4 burst 32") &&
                  gLog.find("g7d3 rounds 4 4 burst 32") < gLog.find("g7f1 self-test next") && (stuck || gLog.find("g7f1 self-test:") < gLog.find("g7e1 loading")));
            std::snprintf(line, sizeof line, "verdict=%d\n", self);
            CHECK(gLog.find(line, gLog.find("g7f1 self-test:")) != std::string::npos && g.ttbr0 == (stuck ? 1u : 2u) && !g.refused == (gG7iFault != "refused"));
        } else if (on) CHECK(gLog.find("g7f1 no table switching") != std::string::npos);
        if (stuck) {   // G4f's clean stop before the accelerator and the hold: the service closed, nothing forwarded
            CHECK(!gHoldSeconds && !gG7gLoads && gG7fClosed && gLog.find("g7d hold") == std::string::npos && gLog.find("g7f1 live hold") == std::string::npos);
        } else if (!forward) {   // G7f-0 exactly: opens refused, the 600 s hold, its verdicts, the power-down
            {uint32_t v = 0; CHECK(!gG7jDiagReads && g5eRead(AG5F_WIN_GPU, 0x0210u * 4u, &v) == 1);}   // G7f-1c-a: no diagnostic reads without the forward
            if (!on) CHECK(!gG7kWptrSync && !gG7kSync[0] && gLog.find("amethyst-gpu-wptr-sync=1: refused (plain stores)") != std::string::npos);   // G7f-1d
            if (!on) CHECK(!gG7kWptrTwice && !gG7kTwice[0] && !gG7kTwiceSeen && gLog.find("amethyst-gpu-wptr-twice=1: refused (one store)") != std::string::npos);   // G7f-1e
            {const unsigned refused = gG7kPowerRefused; g7kPower(0); CHECK(gG7kPowerRefused == refused + 1 && !gG7kPowerN[0]);}   // G7f-1e: no readings without the forward
            CHECK(!(&native_adreno_power_probe) || !native_adreno_power_probe);
            CHECK((!(&native_adreno_map_idle) || !native_adreno_map_idle) && !gG7lMapChecked);   // G7f-1g: no map idle without the forward
            CHECK(gG7lFenceNoForward == 1);   // nor fences for the display while the service is open
            {uint32_t a = 1, b = 1; CHECK(amethyst_gpu_fence_now(&a, &b) == -1 && !a && !b);}   // and no fences for the display
            CHECK(gHoldSeconds == 600 && gLog.find("g7f1 not forwarding") != std::string::npos == on && gLog.find("g7f1 live hold") == std::string::npos);
            CHECK(gLog.find("g7e1 verdict=1 (held 600 s") != std::string::npos && gLog.find("g7d verdict=1") != std::string::npos && gLog.find("g7f0 verdict=1") != std::string::npos);
        } else {
            const bool diet = gLogDbgArg != 1, thermal = gG7iFault.rfind("thermal", 0) == 0, noreply = gG7iFault == "thermal-noreply";
            // G8a boot 2: quiet bring-up in a live boot at level 1 without logdbg: G3c..G5f at level 0 (no "g4a clk" rows), the TrustZone-call lines
            // and verdicts kept, the G5b readback kept, level 1 back from G6a ("g6a map st=")
            {const bool quiet = diet && gAgLog == 1u; const bool said = gLog.find("bring-up rows G3c-G5f quiet (level 0 until G6a") != std::string::npos;
             CHECK(said == quiet && gLog.find("g5b readback ttbr0=") != std::string::npos && gLog.find("g5f smc 5/5 auth_and_reset fn=") != std::string::npos);
             if (quiet) CHECK(gLog.find("AMETHYST GPU-CX: g4a clk ") == std::string::npos && gLog.find("g5d step 1 begins") == std::string::npos &&
                              gLog.find("g6a map st=") != std::string::npos && gLog.find("g5f verdict=1") != std::string::npos);
             else if (gAgLog >= 1u) CHECK(gLog.find("AMETHYST GPU-CX: g4a clk ") != std::string::npos);}
            const int v = gG7iFault == "noserve" ? -225 : gG7iFault == "noswitch" ? -226 : gG7iFault == "refused" ? -227 : gG7iFault == "smmu" ? -228 :
                          gG7iFault == "hot" || noreply ? -229 : gG7iFault == "stuckjob" ? -230 : gG7iFault == "poisoned" ? -233 : gG7iFault == "leak" ? -234 : 1;
            const unsigned window = gG7iFault == "ok300" || diet ? 300u : 600u;
            const bool stuckjob = gG7iFault == "stuckjob" || gG7iFault == "poisoned", dead = gG7iFault == "poisoned";
            const bool leak = gG7iFault == "leak", wsync = gG7iFault == "wsync" || gG7iFault == "twicesync";
            CHECK(gG7iDiags == (diet ? 2u : 660 / AG7I_DIAG_EVERY + 1) + (stuckjob ? 1u : 0u) + (dead ? 1u : 0u) + (leak ? 1u : 0u) && gG7iDiagEnd == 1 && gG7iDiagStuck == (stuckjob ? 1u : 0u));
            CHECK(gG7iDiagLeak == (leak ? 1u : 0u) && (gLog.find("g7f1d dead client leak at 60 s: a connection still live 10 s after its close (1 pending)") != std::string::npos) == leak);
            CHECK(gLog.find("g7f1d dead client leak") == gLog.rfind("g7f1d dead client leak"));
            // G7f-1d item 1: the slot rows every second of the hold, the verdict in them from the verdict on
            CHECK(gG7kSlots == 660 && gG7kSlotsVerdict == 660 - window);
            // G7f-1d (a): the write pointer read back only with amethyst-gpu-wptr-sync=1 (the host's register reads back what was written)
            CHECK(gG7kWptrSync == wsync && (gG7kSync[0] > 0) == wsync && !gG7kSync[1] && (gG7kSlotsSync > 0) == wsync);
            if (gG7iFault == "ok300") CHECK(gLog.find("amethyst-gpu-wptr-sync=0: refused (plain stores)") != std::string::npos);
            if (wsync) CHECK(gLog.find("amethyst-gpu-wptr-sync=1: write pointer stores read back") != std::string::npos);
            // G7f-1e P3: the second store of every WPTR write only with amethyst-gpu-wptr-twice=1 (and never with wptr-sync)
            const bool twice = gG7iFault == "twice", twicesync = gG7iFault == "twicesync";
            CHECK(gG7kWptrTwice == twice && (gG7kTwice[0] > 0) == twice && gG7kTwiceSeen == gG7kTwice[0] && !gG7kTwice[1] && (gG7kSlotsTwice > 0) == twice);
            if (twice) CHECK(gLog.find("amethyst-gpu-wptr-twice=1: every write pointer store written twice") != std::string::npos && gG7kTwice[2] == reg(GPU0 + AG7E_WPTR));
            if (twicesync) CHECK(gG7kWptrSync && gLog.find("amethyst-gpu-wptr-twice=1: refused (wptr-sync is on)") != std::string::npos);
            if (gG7iFault == "ok300") CHECK(gLog.find("amethyst-gpu-wptr-twice=0: refused (one store)") != std::string::npos);
            // G7f-1e P1/P2: with the G7f-1e driver the hook is installed at the forward and reads the list once for each call
            if (&native_adreno_power_probe && l.closed && l.closed_at <= 20) CHECK(!gG7kPowerCalls && !native_adreno_power_probe && !gG7kPowerN[1]);   // closed first: the hook is gone
            else if (&native_adreno_power_probe && gG7iFault != "noserve") {
                CHECK(gG7kPowerCalls == 1 && gLog.find("g7f1e power readings: at the driver's hook") != std::string::npos);
                for (unsigned why = 0; why < 4; ++why) CHECK(gG7kPowerN[why] == 1 && gG7kPowerDeaf[why] == (why ? 1u : 0u) && gG7kPower[why][11] == 0x5a5a0001u);
                CHECK(gG7kPower[1][AG7K_POWER_DEAF] == 0xdeafbeadu && gG7kPowerRefused == 1);   // the one before the forward
            } else if (!(&native_adreno_power_probe)) CHECK(gLog.find("g7f1e power readings: none (no hook in this driver)") != std::string::npos && !gG7kPowerN[0]);
            // G7f-1g: the map idle installed at the forward (none when the service closed before 20 s), removed at the close with the fence reader
            if (&native_adreno_map_idle && l.closed && l.closed_at <= 20) CHECK(!gG7lMapChecked && !native_adreno_map_idle);
            else if (&native_adreno_map_idle && gG7iFault != "noserve")
                CHECK(gG7lMapChecked == 1 && gG7lFenceNow == 1 && gLog.find("g7f1g map waits: own idle (no 50 ms merge") != std::string::npos);
            else if (!(&native_adreno_map_idle)) CHECK(gLog.find("g7f1g map waits: the service's idle (no hook in this driver)") != std::string::npos);
            // G7f-1h: the chain links no NativeAdrenoPublish.cpp (native_adreno_publish is the stand-in above), so the export is absent here
            if (gLog.find("g7f1 forwarding backboardd's opens") != std::string::npos)
                CHECK(!(&native_adreno_fences) && gLog.find("g7f1h display copy: copies at once (no fence export in this driver)") != std::string::npos);
            if (l.closed) {uint32_t a = 1, b = 1; CHECK((!(&native_adreno_map_idle) || !native_adreno_map_idle) && amethyst_gpu_fence_now(&a, &b) == -1);}
            CHECK(gG7iDiagDead == (dead ? 1u : 0u) && (gLog.find("g7f1c ring dead at 30 s: submitted ") != std::string::npos) == dead);
            CHECK((gLog.find("g7f1 stuck job at 40 s: submitted ") != std::string::npos) == stuckjob && amethyst_gpu_g7i.stuck == (stuckjob ? 1u : 0u));
            CHECK(gHoldSeconds == 660 && gVerdictInHold == 1 && gLog.find("g7f1 forwarding backboardd's opens") != std::string::npos);
            CHECK(gLog.find("g7f1 live hold: GX stays on") != std::string::npos && gLog.find("g7d hold: GX stays on") == std::string::npos);
            CHECK(gLog.find("g7f0 verdict=1") < gLog.find("g7f1 forwarding") && gLog.find("g7e1 metal: stage 5") < gLog.find("g7f1 forwarding"));
            std::snprintf(line, sizeof line, "g7f1 verdict=%d at %u s (served %u, switches %u, max ", v, window, gG7iFault == "noserve" ? 0u : 2u,
                          gG7iFault == "noserve" || gG7iFault == "noswitch" ? 0u : 3 * window);
            CHECK(gLog.find(line) != std::string::npos && gG7iVerdict == v && l.verdict_at == window);
            if (!diet) {
                CHECK(gLog.find("g7f1 t=60 s: open; opens served 2 forwarded 6 (driver refused 4) refused 1;") != std::string::npos || gG7iFault == "noserve" ||
                      gG7iFault == "smmu");
                CHECK(gLog.find("g7f1 t=660 s:") != std::string::npos && gLog.find("g7e1 verdict=") == std::string::npos);   // the hold went on past the verdict
                CHECK(gLog.find("periodic rows on (amethyst-gpu-logdbg=1)") != std::string::npos && gLog.find("g7f2e t=10 s level ") != std::string::npos &&
                      gLog.find("g7d t=30 s temps ") != std::string::npos);
            } else {   // W3 log diet: the dumps at 0 s and at the window end only, no 10/30/60 s rows; the 300 s level row and the verdict kept
                CHECK(gLog.find("periodic rows off (W3 diet; amethyst-gpu-logdbg=1 for them)") != std::string::npos && gLog.find("g7e1 verdict=") == std::string::npos);
                CHECK(gLog.find("g7f1 t=60 s:") == std::string::npos && gLog.find("g7f1 t=660 s:") == std::string::npos && gLog.find("g7d t=") == std::string::npos);
                CHECK(gLog.find("g7f2e t=10 s level ") == std::string::npos && gLog.find("g7f2e t=300 s level ") != std::string::npos);
                CHECK(gG7iDiagZero == 1 && gG7iDiagEnd == 1);   // the dumps (AmethystGpuLive.cpp, phone only): t = 0 and the window end, plus events
                CHECK(gLog.find("g7f2h t=120 s") == std::string::npos && gLog.find("g7f2i t=120 s") == std::string::npos);
            }
            if (thermal) {   // W3 thermal guard at 763 MHz: 69 nothing, 70 the WARNING and 510 MHz, 66 held, 64 back to 763 MHz
                CHECK(gLog.find("thermal guard on: at 70.0 C a WARNING and 510000 kHz, back to 763000 kHz below 65.0 C; at 75.0 C G7f-2e's rule") != std::string::npos);
                CHECK(gLog.find("thermal WARNING t=90 s") == std::string::npos && gLog.find("g7f2e t=") < gLog.size());
                if (!noreply) {
                    CHECK(gLog.find("thermal WARNING t=100 s uptime ") != std::string::npos &&
                          gLog.find(" 52.1 C 70.0 C (hottest 70.0 C >= 70.0 C) at 763000 kHz: voted 510000 kHz, reply in ") != std::string::npos);
                    CHECK(gThermalVote[0] == 3 && gThermalVote[1] == 2 && gThermalVote[2] == 6 && gThermalVote[3] == 5);
                    CHECK(gLog.find("thermal cooled t=120 s uptime ") != std::string::npos && gLog.find("(hottest 64.0 C < 65.0 C): voted 763000 kHz again") != std::string::npos);
                    CHECK(gLog.find("thermal cooled t=110 s") == std::string::npos && gLog.find("voted 264000 kHz") == std::string::npos && !l.closed);
                    CHECK(amethyst_gpu_g5_guard.revote_rung == 2 && !amethyst_gpu_g5_guard.bad_revote && gLog.find("g7f2e t=300 s level 763000 kHz") != std::string::npos);
                } else {   // the GMU never answers the 510 vote: the clock did not come down, the service closes
                    CHECK(gLog.find("thermal WARNING t=100 s uptime ") != std::string::npos && gLog.find(": the 510000 kHz vote FAILED (status ffff") != std::string::npos);
                    CHECK(l.closed == AG7I_CLOSED_HOT && l.closed_at == 100 && gG7fClosed && gLog.find("voted 264000 kHz") == std::string::npos);
                    CHECK(amethyst_gpu_g5_guard.revote_rung == 1 && gHoldRevotes == 1 && gLog.find("264000 kHz vote failed") == std::string::npos);   // closed at once: no 264 try
                }
            }
            if (gG7iFault == "ok" || gG7iFault == "ok300") {   // G7f-1c-a: the driver's diagnostic reads in the live hold only; the GBIF halt declined, not refused
                uint32_t v = 0;
                CHECK(gG7jDiagReads && g5eRead(AG5F_WIN_GPU, 0x0210u * 4u, &v) == 0 && g5eRead(AG5F_WIN_GPU, 0x094au * 4u, &v) == 0 && g5eRead(AG5F_WIN_GPU, 0x0a74u * 4u, &v) == 0);
                CHECK(g5eRead(AG5F_WIN_GPU, 0x0214u * 4u, &v) == 1 && g5eRead(AG5F_WIN_GMU, 0x0210u * 4u, &v) == 1);
                const unsigned refused = amethyst_gpu_g7e_guard.refused, declined = gG7jDrainsDeclined;
                CHECK(g7eStore(0x3c45u * 4u, 1) == 1 && amethyst_gpu_g7e_guard.refused == refused && gG7jDrainsDeclined == declined + 1);
            }
            if (gG7iFault == "hot") CHECK(gLog.find("g7f1 service closed: 70.0 C at 100 s") != std::string::npos && l.closed == AG7I_CLOSED_HOT && gG7fClosed);
            if (gG7iFault == "smmu") CHECK(gLog.find("g7f1 service closed: SMMU fault at 20 s") != std::string::npos && l.closed == AG7I_CLOSED_FAULT);
            if (gG7iFault == "refused") CHECK(g.refused == 1 && g.first_offset == 0x00e0 && gLog.find("g7f1 REFUSED first: gpu 32-bit 000e0") != std::string::npos);
            if (gG7iFault != "hot" && gG7iFault != "smmu" && !noreply) CHECK(!l.closed && gLog.find("g7f1 service closed") == std::string::npos);
            CHECK(gLog.find("g6c pixels") == std::string::npos);
        }
        if (gLcArg || gG7iFault == "ok") gr2bCheck();
        std::printf("mode 22 live %s: self %d, forward %u, held %u s, verdict %d; device hash %016llx\n", argv[2], self, l.forward, gHoldSeconds, gG7iVerdict,
                    static_cast<unsigned long long>(gHwHash));
        if (std::getenv("CHAIN_LOG")) std::fputs(gLog.c_str(), stdout);   // check-gpu-chain.py 22 live-<fault>: the whole log
        return 0;
    }
    if (argc == 3 && !std::strcmp(gArg, "22") && (!std::strncmp(argv[2], "hold", 4) || !std::strncmp(argv[2], "guards", 6) || !std::strncmp(argv[2], "client", 6) || !std::strncmp(argv[2], "service", 7) || !std::strncmp(argv[2], "accel", 5) || !std::strncmp(argv[2], "trust", 5))) {
        // G7d-2: with amethyst-gpu-guards=0 the client test replaces the frame, then the hold; anything else is G7c (the frame, the power-down)
        const std::string n = argv[2];
        gQuietArg = true; gQuietAbsent = true;                  // the image's defaults: quiet console, level 1
        gGuardsArg = n == "guards1" ? 1 : n == "guards-absent" ? -1 : 0;
        if (n == "hold-level3") gMhzArg = 3;
        if (n == "hold-level6") gMhzArg = 6;   // G7f-2f
        gHoldFault = n.rfind("hold-", 0) == 0 ? n.substr(5) : "";
        if (gHoldFault == "diet") {gHoldFault = ""; gLogDbgArg = -1;}   // W3: the G7d hold without amethyst-gpu-logdbg: no 30 s rows, no 60 s report rows
        if (gHoldFault == "short") gHoldArg = 60;                         // amethyst-gpu-hold=60
        if (gHoldFault == "too-short") gHoldArg = 5;                      // refused: the default 600 s
        gG7eFault = n.rfind("client-", 0) == 0 ? n.substr(7) : "";
        gG7fFault = n.rfind("service-", 0) == 0 ? n.substr(8) : "";   // G7d-3
        gG7gFault = n.rfind("accel-", 0) == 0 ? n.substr(6) : "";     // G7e-1
        gG7hFault = n.rfind("trust-", 0) == 0 ? n.substr(6) : "";     // G7f-0
        if (gG7hFault == "w4" || gG7hFault == "w4-short") gWifiArg = 7;
        tsens_set(4, (1u << 21) | 521); tsens_set(5, (1u << 21) | 524);   // 52.1 C and 52.4 C, as Android read
        if (n == "hold-notemp" || n == "hold-notemp-once") tsens_set(5, 524);   // one sensor's reading is not valid (-once: valid from the 2nd try)
        gFirstReadSleeps = 0;
        // the fence itself: exactly these offsets
        for (uint64_t off = 0; off < 0x40000; off += 4) {
            CHECK(ag7e_offset_allowed(AG7E_GPU, 4, off) == (off == 0x201c));
            CHECK(ag7e_offset_allowed(AG7E_SMMU, 4, off) == (off == 0x20610 || off == 0x207f0));
            CHECK(ag7e_offset_allowed(AG7E_SMMU, 8, off) == (off == 0x20620));
        }
        // G7f-2e (PLAN-gpu-G7f.md 46-47): level 3 holds too (it was refused before); hold-level3 now runs the same path as "hold"
        const bool asked = n != "guards1" && n != "guards-absent";
        const bool client = asked && n != "hold-notemp";
        const int v8 = !client ? 0 : gG7eFault == "stuck" ? -183 : gG7eFault == "wrong" ? -184 : gG7eFault == "gx" ? -185 : 1;
        const int v9 = !client || v8 != 1 ? 0 : gG7fFault == "publish" ? -191 : gG7fFault == "stuck" ? -194 : gG7fFault == "wrong" ? -195 : 1;
        const bool held = client && v8 == 1 && v9 == 1;
        {   // G7d-3: the service's own wait bound (ag7f_idle_poll): 50 ms at ~21 us a poll, a 6 ms pause starts a new wait, 2500 polls without time
            ag7f_idle st{};
            uint64_t now = 1000;
            unsigned polls = 0;
            while (!ag7f_idle_poll(&st, now)) {now += 21000; ++polls; CHECK(polls < 3000);}
            CHECK(polls >= 2300 && polls <= 2400 && st.waits == 1 && st.stops == 1);
            now += 6000000;
            CHECK(!ag7f_idle_poll(&st, now) && st.waits == 2 && st.polls == 1);
            ag7f_idle q{};
            for (unsigned i = 0; i <= AG7E_POLLS; ++i) CHECK(ag7f_idle_poll(&q, 1000) == (i == AG7E_POLLS ? 1 : 0));
        }
        amethyst_gpu_read_start();
        const ag7d_state &s = amethyst_gpu_g7d;
        const ag7e_result &c = amethyst_gpu_g7e;
        const ag7e_guard &g = amethyst_gpu_g7e_guard;
        const char *stop = gHoldFault == "hot" ? "temperature" : gHoldFault == "bad" ? "no reading" : gHoldFault == "smmu" ? "fault" : gHoldFault == "gx" ? "gx lost" : "time";
        const unsigned seconds = gHoldFault == "hot" ? 100 : gHoldFault == "bad" ? 52 : gHoldFault == "smmu" || gHoldFault == "gx" ? 20 : gHoldFault == "short" ? 60 : 600;
        CHECK(s.hold == (gGuardsArg != 0 ? 0u : gHoldFault == "short" ? 60u : 600u) &&   // read only on the amethyst-gpu-guards=0 path
               (gLog.find("amethyst-gpu-hold=5 refused") != std::string::npos) == (gHoldFault == "too-short"));
        if (held) CHECK(gLog.find(gHoldFault == "short" ? "reads only, up to 60 s," : "reads only, up to 600 s,") != std::string::npos);
        const int v7 = !held ? 0 : gHoldFault == "hot" ? -172 : gHoldFault == "bad" ? -173 : gHoldFault == "smmu" ? -174 : gHoldFault == "gx" ? -175 : 1;
        const bool clean = (!client || (gG7eFault != "stuck" && gG7eFault != "gx" && gG7fFault != "stuck")) && (!held || (gHoldFault != "smmu" && gHoldFault != "gx"));
        const int want = !client ? 1 : held ? v7 : v8 != 1 ? v8 : v9;
        CHECK(amethyst_gpu_read_verdict == want && c.ran == (client ? 1u : 0u) && (gLog.find("g7d temp start") != std::string::npos) == asked);
        CHECK(!gG7dHolding && g.enabled == (client ? 1u : 0u) && !g.refused);   // G7d-3: the fence stays for the boot (decision 5)
        CHECK(gG7fClosed == client && gG7fPublished == (client && v8 == 1 ? 1u : 0u) && amethyst_gpu_g7f.ran == gG7fPublished);
        if (client) {   // closed: every driver access is refused without touching the bus, and is not counted
            const unsigned before = g.tlbiasid + g.tlbival + g.tlbsync + g.wptr;
            const uint64_t hash = gHwHash;
            uint32_t v = 0;
            uint64_t v64 = 0;
            CHECK(g5eRingRead(nullptr, 0x0928, &v) == 1 && g5bwRead32(nullptr, 0x20058, &v) == 1 && g5bwRead64(nullptr, 0x20020, &v64) == 1);
            CHECK(g5bwWrite32(nullptr, 0x20610, 2) == 1 && g5bwWrite64(nullptr, 0x20620, 0) == 1 && g7eStore(AG7E_WPTR, 1) == 1 && g5eRingWrite(nullptr, 0x807, 1) == 1);
            CHECK(g7eTimerRead(nullptr, AG7E_TIMER_LO, &v) == 1 && g5eFenceStatus(nullptr, 0, &v) == 1 && g7fIdle(nullptr) == 1);
            CHECK(g.tlbiasid + g.tlbival + g.tlbsync + g.wptr == before && gHwHash == hash && !g.refused);
        }
        if (!client) CHECK(gLog.find("g6c pixels bad=0") != std::string::npos && !gTimerReads);   // G7c: the frame, no client
        else CHECK(gLog.find("g6c pixels") == std::string::npos && gLog.find("g6c adopting") == std::string::npos);   // the frame is not drawn
        if (client) {
            char line[200];
            CHECK(ag7e_verdict(&g, &c) == v8);
            std::snprintf(line, sizeof line, "g7d2 verdict=%d\n", v8);
            CHECK(gLog.find(line) != std::string::npos);
            // the driver never ran its stall handling: no TLBIALL, write pointer again or bus halt (the clock it was given reads 0)
            CHECK(!native_adreno_unstick[0] && !native_adreno_unstick[4] && gG7ePolls <= AG7E_POLLS + 1);
            CHECK(gClock7.now_us(nullptr) == 0 && gClock7.now_us(nullptr) == 0);   // the clock the driver was given reads 0, so its stall handling cannot arm
            if (v8 == 1) {
                CHECK(gLog.find("round 1: fence 7, words 0badc0de feed0001 600d0a81 deadbeef") != std::string::npos);
                CHECK(gLog.find("round 2: fence 8, words 0badc0de feed0002 600d0a81 deadbeef") != std::string::npos);
                CHECK(gLog.find("burst: last fence 40, matched 32 of 32, word 31 b000001f, word 32 deadbeef") != std::string::npos);
                CHECK(gLog.find("g7d2 ok steps=") != std::string::npos && gLog.find("refused=0 info=1 code=1") != std::string::npos);
                char l9[200];
                std::snprintf(l9, sizeof l9, "g7d3 verdict=%d\n", v9);
                CHECK(gLog.find(l9) != std::string::npos && ag7f_verdict(&amethyst_gpu_g7f) == v9 && gG7fIdle.stops == (gG7fFault == "stuck" ? 1u : 0u));
                const ag7f_result &f = amethyst_gpu_g7f;
                if (v9 == 1) {   // 34 jobs direct, 34 through the service; fences go on from 40
                    CHECK(g.wptr == 68 && g.tlbival == 12 && g.tlbsync == 12 && !g.tlbiasid && gG7eSubmits == 68 && gG7eIbs == 68 && gTimerReads >= 6);
                    CHECK(gLog.find("g7d3 rounds 4 4 burst 32 fences 41 42 74;") != std::string::npos && f.opened == 3 && f.closed == 3);
                    CHECK(gLog.find("g7d2 ok steps=") < gLog.find("g7d3 publish NativeAdrenoGpu") && gLog.find("g7d3 publish status 0 service 1 switching") < gLog.find("g7d hold: GX stays on") && gLog.find("; ok steps=116 failed_step=0") != std::string::npos);
                    CHECK(!gG7fIdle.stops && !native_adreno_unstick[0] && !native_adreno_unstick[4]);
                } else {
                    char l1[AG5S_COLS + 1], l2[AG5S_COLS + 1];
                    std::snprintf(l1, sizeof l1, "G7D3 FAIL CODE %d", v9);
                    std::snprintf(l2, sizeof l2, "SVC R %d %d B %d", f.matched[0], f.matched[1], f.burst);
                    check_screen(l1, l2);
                    CHECK(!gHoldSeconds && !s.seconds);
                    if (gG7fFault == "publish") CHECK(f.stop == AG7F_PUBLISH && f.matched[0] == -1 && g.wptr == 34);
                    if (gG7fFault == "stuck") CHECK(f.stop == AG7F_TIMEOUT && f.matched[0] == 4 && f.matched[1] == -1 && g.wptr == 36 && f.opened == 2 && f.closed == 1 &&
                                                    // G7e-1b: every poll of the stuck wait (and round 1's early one) is a timeout and a pause, as on the phone
                                                    gSubmit7.stats().timeouts == native_adreno_wait_outer[2] && native_adreno_wait_outer[2] == gG7fIdle.polls &&
                                                    gG7fIdle.polls > 1000u);
                    if (gG7fFault == "wrong") CHECK(f.stop == AG7F_WORDS && f.matched[1] == 3 && f.burst == 32 && f.closed == 3);
                }
            }
            if (gG7eFault == "stuck") CHECK(c.stop == AG7E_TIMEOUT && c.matched[0] == 4 && c.matched[1] == -1 && g.tlbival == 2 && g.wptr == 2 && gSubmit7.stats().timeouts == 1);   // round 2 left as it is
            if (gG7eFault == "wrong") CHECK(c.stop == AG7E_WORDS && c.matched[1] == 3 && c.burst == 32);
            if (gG7eFault == "gx") CHECK(c.stop == AG7E_GX && c.matched[0] == -1);
            if (v8 != 1) {
                char l1[AG5S_COLS + 1];
                std::snprintf(l1, sizeof l1, "G7D2 FAIL CODE %d", v8);
                std::snprintf(line, sizeof line, "R %d %d BURST %d", c.matched[0], c.matched[1], c.burst);
                check_screen(l1, line);
                CHECK(!gHoldSeconds && !s.seconds);
            }
        }
        if (held) {
            char line[160];
            const bool dbg = gLogDbgArg == 1;   // W3 diet: only the stop row (a clean end has none)
            CHECK(gHoldSeconds == seconds && s.seconds == seconds && gVerdictInHold == 1 && s.rows == (dbg ? seconds / 30 : 0u) + (seconds % 30 && clean ? 1 : 0));   // a fault ends the hold before that second's row
            std::snprintf(line, sizeof line, "g7d stop: %s after %u s", stop, seconds);
            CHECK(gLog.find(line) != std::string::npos);
            std::snprintf(line, sizeof line, "g7d verdict=%d\n", v7);
            CHECK(gLog.find(line) != std::string::npos && ag7d_verdict(&s) == v7);
            if (seconds >= 30) CHECK((gLog.find("g7d t=30 s temps 52.1 C 52.4 C raw 00200209 0020020c") != std::string::npos) == dbg);
            char l1[AG5S_COLS + 1], l2[AG5S_COLS + 1];
            const int v10 = gG7gFault == "kext" ? -201 : gG7gFault == "parent" ? -202 : gG7gFault == "window" ? -203 : gG7gFault == "attach" ? -205 :
                            gG7gFault == "open" ? -206 : gG7gFault == "noticks" ? -207 : gG7gFault == "hang" ? -208 : 1;
            const bool registered = v10 == 1 || v10 <= -206;
            CHECK(gG7gEndScreen && gG7gLoads == 1 && gG7gRegistered == (registered ? 1u : 0u) && amethyst_gpu_g7g.ran && amethyst_gpu_g7g.registered == gG7gRegistered);
            std::snprintf(line, sizeof line, "g7e1 verdict=%d (held %u s, ticks %u)\n", v10, seconds, gG7gFault == "noticks" ? 0u : 2u * seconds);
            CHECK(gLog.find(line) != std::string::npos && gG7gHangChecks == (gG7gFault == "noticks" ? 0u : 2u * seconds) && gG7gTicks == gG7gHangChecks);
            // order: the rounds, the load, the registration, the hold; the stage verdict stays G7d-3's (amethyst_gpu_read_verdict == want above)
            CHECK(gLog.find("g7d3 rounds 4 4 burst 32") < gLog.find("g7e1 loading com.apple.iokit.IOGPUFamily next") &&
                  gLog.find("g7e1 IOGPUFamily load returned") < gLog.find("g7e1 metal: stage") && gLog.find("g7e1 metal: stage") < gLog.find("g7d hold: GX stays on"));
            std::snprintf(line, sizeof line, "g7e1 metal: stage %u ", registered ? 5u : gG7gFault == "kext" ? 1u : gG7gFault == "attach" ? 4u : 2u);
            CHECK(gLog.find(line) != std::string::npos);
            if (registered) {   // rows at the hold's start, every 60 s and at the end; two refused opens; the askers by name
                const size_t rows = 2u + (dbg ? (seconds - 1u) / AG7G_ROW_EVERY : 0u);   // the start, each full minute inside the hold (logdbg), the end
                size_t found = 0;
                for (size_t at = gLog.find("g7e accel t="); at != std::string::npos; at = gLog.find("g7e accel t=", at + 1)) ++found;
                CHECK(found == rows && gG7gReports == rows);
                CHECK(gLog.find("g7e accel t=0 s: property reads 0 (last ) MetalPluginName reads 0 (); opens refused 0 served 0") != std::string::npos);
                std::snprintf(line, sizeof line, "g7e accel t=%u s: property reads 7 (last mediaserverd) MetalPluginName reads 3 (mediaserverd); opens refused %u served %u",
                              seconds, gG7gFault == "open" ? 0u : 2u, gG7gFault == "open" ? 2u : 0u);
                CHECK(gLog.find(line) != std::string::npos);
                CHECK(gLog.find("g7e open 1: backboardd type 1 refused") != std::string::npos && gLog.find("g7e open 2: backboardd type 4147 refused") != std::string::npos);
                CHECK(gLog.find("g7e askers 3: backboardd:1 SpringBoard:1 mediaserverd:1") != std::string::npos);
                std::snprintf(line, sizeof line, "g7e hangcheck ticks=%u hangs=%u restarts=0 faults=0 submit_hangs=0 poisoned=0", gG7gTicks, gG7gFault == "hang" ? 1u : 0u);
                CHECK(gLog.find(line) != std::string::npos);
                // G7e-1b: the service's three waits each miss once (the CP runs the job after the first poll), so 3 timeouts before the hold, as the
                // phone's G7e-1 boot showed, all early polls; none in the hold
                CHECK(gLog.find("g7e1 before the hold: submit timeouts 3; fence waits ") < gLog.find("g7e1 loading com.apple.iokit.IOGPUFamily next"));
                CHECK(gLog.find("service waits 3 pauses 3 waited 0 us longest 0 us\n") != std::string::npos);
                CHECK(gLog.find("kernel_vm 0) timeouts 0 in the hold (before it 3, service pauses 3)\n") != std::string::npos);
                CHECK(gLog.find("timeouts 0 in the hold") != std::string::npos && gLog.find(") timeouts ") == gLog.find(") timeouts 0 in the hold"));
                const ag7g_hang &hc = amethyst_gpu_g7g_hc;
                CHECK(hc.base_timeouts == 3 && hc.base_pauses == 3 && hc.timeouts == 3);
                if (v10 == 1) {   // the rules themselves: a timeout in the hold, an unexplained one before it, and none at all
                    const ag7g_report &rp = amethyst_gpu_g7g_rep;
                    ag7g_hang t = hc; t.timeouts = t.base_timeouts + 1;
                    CHECK(ag7g_verdict(&amethyst_gpu_g7g, &rp, &t, seconds) == -208);
                    t = hc; t.base_pauses = t.base_timeouts - 1;
                    CHECK(ag7g_verdict(&amethyst_gpu_g7g, &rp, &t, seconds) == -209);
                    t = hc; t.base_timeouts = t.base_pauses = 4; t.timeouts = 4;
                    CHECK(ag7g_verdict(&amethyst_gpu_g7g, &rp, &t, seconds) == 1);
                    t = hc; t.timeouts = t.base_timeouts = t.base_pauses = 0;
                    CHECK(ag7g_verdict(&amethyst_gpu_g7g, &rp, &t, seconds) == 1);
                }
            } else CHECK(gLog.find("g7e accel t=0 s") == std::string::npos && !gG7gReads && !gG7gOpens);

            // G7f-0: the trust line once, after the base and before the load, with its verdict on the end screen
            const int v11 = gG7hFault == "apple" ? -211 : gG7hFault == "absent" ? -212 : gG7hFault == "vulkan" ? -213 : gG7hFault == "metal" ? -214 :
                            gG7hFault == "files" || gG7hFault == "failed" || gG7hFault == "w4-short" || gG7hFault == "w4-unset" ? -215 :
                            gG7hFault == "mount" ? -216 : 1;
            CHECK(gG7hCalls == 1 && amethyst_gpu_g7h.ran && ag7h_verdict(&amethyst_gpu_g7h) == v11);
            std::snprintf(line, sizeof line, "g7f0 verdict=%d\n", v11);
            CHECK(gLog.find(line) != std::string::npos);
            CHECK(gLog.find("g7e1 before the hold: submit timeouts") < gLog.find("g7f0 trust: apple ") &&
                  gLog.find("g7f0 trust: apple ") < gLog.find("g7e1 loading com.apple.iokit.IOGPUFamily next"));
            const int addonFiles = (gG7hFault == "w4" ? 8 : 6) + kG9aFiles;
            char trustRow[256];
            std::snprintf(trustRow, sizeof trustRow, "g7f0 trust: apple 20001 vulkan 20001 metal 20001 absent 0; addon files %d (expected %d) written %d same 0 failed 0 error 0; "
                          "mounts extensions 5/0 daemons 1/2 wallpaper 1/2\n", addonFiles, addonFiles, addonFiles);
            if (v11 == 1) CHECK(gLog.find(trustRow) != std::string::npos);
            std::snprintf(l1, sizeof l1, "G7E %s CODE %d T %d", v10 == 1 && v11 == 1 ? "OK" : "FAIL", v10, v11);
            std::snprintf(l2, sizeof l2, "ACCEL R %u HC %u", registered ? 7u : 0u, gG7gTicks);
            check_screen(l1, l2);
            if (gHoldFault == "hot") CHECK(s.max[1] == 700);
            if (gHoldFault == "warm") CHECK(s.max[1] == 699);
            if (gHoldFault == "one-bad") CHECK(s.max[0] == 521 && s.last[1] == 524);
            if (gHoldFault == "notemp-once") CHECK(gFirstReadSleeps == 1 && gLog.find("sensor5=52.4 C raw 00200209 0020020c mapped=1 tries 2\n") != std::string::npos);
            else CHECK(gFirstReadSleeps == 0 && gLog.find(" mapped=1 tries 1\n") != std::string::npos);
        } else CHECK(!gHoldSeconds && (n != "hold-notemp" || (gLog.find("g7d NO TEMPERATURE") != std::string::npos && gFirstReadSleeps == AG7D_FIRST_TRIES - 1 &&
                                                                gLog.find(" tries 5\n") != std::string::npos)) && !gG7gLoads && !amethyst_gpu_g7g.ran &&
                     gLog.find("g7e1") == std::string::npos);   // G7e-1 only after the rounds through the service passed
        // the proven ends: release + power-down (12 slumber stores), or G4f's clean stop after a stuck job, GX loss or a fault
        CHECK(gOobClear == 1 && amethyst_gpu_g5_guard.next == (clean ? 12u : 0u));
        CHECK(disableConsoleOutput == 0);
        std::printf("mode 22 hold %s: verdict %d, client %d, hold %d, held %u s, %s; device hash %016llx\n", argv[2], want, v8, v7, gHoldSeconds,
                    clean ? "powered down" : "clean stop", static_cast<unsigned long long>(gHwHash));
        if (std::getenv("CHAIN_LOG")) std::fputs(gLog.c_str(), stdout);
        return 0;
    }
    if (argc == 3 && !std::strcmp(gArg, "22")) {   // a fault run of mode 22
        std::string n = argv[2];
        for (const auto &[prefix, value] : {std::pair<const char *, int>{"log0-", 0}, {"log1-", 1}, {"logabsent-", -1}, {"logbad-", 9}})
            if (n.rfind(prefix, 0) == 0) {gLogArg = value; n = n.substr(std::strlen(prefix)); break;}
        if (n.rfind("mhz", 0) == 0 && n.size() > 5) {gMhzArg = n[3] - '0'; n = n.substr(5);}
        if (n.rfind("quiet-", 0) == 0) {gQuietArg = true; n = n.substr(6);}
        if (n.rfind("default-", 0) == 0) {gQuietArg = true; gQuietAbsent = true; n = n.substr(8);}
        gConsole = n == "console" || n == "already-off";
        if (n == "already-off") disableConsoleOutput = 1;
        const int flag = disableConsoleOutput;
        gG8Fault = n;
        int want = 1;
        size_t stores = 1;
        if (n == "no-fence7") want = -143;
        else if (n == "no-draw" || n == "wrong-pixel") want = -144;
        else if (n == "cp-fault" || n == "smmu-fault" || n == "not-idle") want = -145;
        else if (n == "gmu-fault") want = -99;
        else if (n == "dropped-once") stores = 2;
        else if (n == "dropped-always") {want = -143; stores = 1 + AG5F_MAX_RETRIES;}
        else if (n == "other-console") {want = -142; stores = 0;}
        else if (n == "fill-failed") {gG7Fault = "wrong-pixel"; want = -134; stores = 0;}
        else if (n == "flush-fails") gFlushFails = true;
        else if (n == "overdrawn" || n == "already-off") {}
        else if (n == "console") {if (!gQuietArg) want = -144;}
        else CHECK(false);
        const uint64_t untouched = gHwHash;
        amethyst_gpu_read_start();
        if (gMhzArg >= 0 && gMhzArg != 1 && gMhzArg != 3 && gMhzArg != 6) {   // a level this build does not know: nothing runs
            CHECK(amethyst_gpu_read_verdict == -20 && !gThreads && gHwHash == untouched && gLog.find("refused (this build: 1, 3 or 6)") != std::string::npos);
            CHECK(gG8Stores.empty() && !amethyst_gpu_g6c_result.ran && !gVoteSeen[0]);
            std::printf("mode 22 fault %s: refused, no device access\n", argv[2]);
            return 0;
        }
        char line[64];
        std::snprintf(line, sizeof line, "verdict=%d ", want);
        CHECK(amethyst_gpu_read_verdict == want && gLog.find(line) != std::string::npos);
        const bool stopped = n == "cp-fault" || n == "smmu-fault" || n == "gmu-fault";
        CHECK(gG8Stores.size() == stores && gG7Stores.size() == 1);
        CHECK(amethyst_gpu_g5_guard.next == (stopped ? 0u : 12u) && gOobClear == 1 && reg(GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) == 1);
        CHECK(gBank0Stores == 18u && !amethyst_gpu_g6c_guard.refused && amethyst_gpu_g6c_result.ran == (n == "fill-failed" ? 0u : 1u));
        // held only when something was drawn and read back; the GPU never touched the screen otherwise
        const bool held = amethyst_gpu_g6c_result.drawn;
        CHECK(gHoldSleeps == (held ? AG6C_HOLD_STEPS : 0u));
        const uint32_t *fb = static_cast<const uint32_t *>(chain_phys(FB, 4));
        if (n == "other-console" || n == "fill-failed") CHECK(!amethyst_gpu_g6c_result.fb_base);
        if (n == "overdrawn") CHECK(amethyst_gpu_g6c_result.changed_after_hold == 1);
        (void)fb;
        // G6d: the flag is back as it was; quiet only with the arg and only once the console passed its check
        CHECK(disableConsoleOutput == flag);
        const bool quieted = gQuietArg && amethyst_gpu_g6c_result.fb_base;
        CHECK((gLog.find("g6d console off") != std::string::npos) == quieted && (gLog.find("g6d console restored") != std::string::npos) == quieted);
        if (n == "console" && !gQuietArg) CHECK(amethyst_gpu_g6c_result.bad_pixels == 1 && amethyst_gpu_g6c_result.first_bad_value == 0x00ffffffu);
        if ((n == "console" && gQuietArg) || n == "already-off") CHECK(!amethyst_gpu_g6c_result.bad_pixels && !amethyst_gpu_g6c_result.changed_after_hold);
        if (quieted && amethyst_gpu_g6c_result.drawn) {
            char l1[AG5S_COLS + 1];
            std::snprintf(l1, sizeof l1, "G6D %s CODE %d", want == 1 ? "OK" : "FAIL", want);
            check_screen(l1, gMhzArg == 6 ? "GPU 763 MHZ QUIET" : gMhzArg == 3 ? "GPU 510 MHZ QUIET" : "GPU 264 MHZ QUIET");
        }
        // G7b, G7c: the level the GMU was asked for
        const unsigned asked = gMhzArg == 3 ? 1u : gMhzArg == 6 ? 2u : 0u;
        static const unsigned vote[3][2] = {{1, 1}, {3, 2}, {6, 5}};
        static const char *const row[3] = {"g4f level 1: 264000 kHz vote=00380201 dep=0fffc2ff; bandwidth row 1: 60fe43f9 629b8a6e 60000004",
                                           "g4f level 3: 510000 kHz vote=00800403 dep=0fffc4ff; bandwidth row 2: 61d8c763 64d95365 60000004",
                                           "g4f level 6: 763000 kHz vote=01000706 dep=0fffc7ff; bandwidth row 5: 631a4c69 6824e093 60000004"};
        CHECK(gVoteSeen[0] == vote[asked][0] && gVoteSeen[1] == vote[asked][1]);
        char voted[64];
        std::snprintf(voted, sizeof voted, "g4f vote perf=%u bw=%u header=0050041e status=0", vote[asked][0], vote[asked][1]);
        if (gAgLog) CHECK(gLog.find(row[asked]) != std::string::npos && gLog.find(voted) != std::string::npos);
        // G7a: what each log level prints and flushes
        const auto has = [](const char *t) {return gLog.find(t) != std::string::npos;};
        CHECK(gAgLog == (gLogArg < 0 ? 1u : gLogArg > 2 ? 2u : static_cast<unsigned>(gLogArg)));
        size_t lines = 0;
        for (size_t at = gLog.find("AMETHYST GPU-CX:"); at != std::string::npos; at = gLog.find("AMETHYST GPU-CX:", at + 1)) ++lines;
        if (gAgLog >= 2u) CHECK(has("g5b store 1: ") && has("g4f store ") && has("g5a reading") && !has("g7a log flush"));
        else CHECK(!has(" store 1: ") && !has("g5a reading") && !has("g5a value") && !has("g4f store 1") && has("g7a log flush") && gGxFlushSeen);
        if (gAgLog) CHECK(has("GPU-CX: stage ") && (!stores || has("g6c store gpu 0201c")));
        else CHECK(!has("GPU-CX: stage ") && !has("g6c store gpu") && !has("g6c state fence") && lines < 60);
        CHECK(has("g6c verdict=") && has("g5f smc 5/5") && (!amethyst_gpu_g6c_result.ran || has("g6c pixels bad=")));
        std::printf("mode 22 fault %s: verdict %d, %zu write-pointer stores, %s, hold %u x 100 ms; log %u: %zu lines, %u flushes, device hash %016llx\n", argv[2], want,
                    gG8Stores.size(), stopped ? "clean stop" : "powered down", gHoldSleeps, gAgLog, lines, gFlushCalls, static_cast<unsigned long long>(gHwHash));
        return 0;
    }
    if (argc == 3 && !std::strcmp(gArg, "21")) {   // a fault run of mode 21
        const std::string n = argv[2];
        gG7Fault = n;
        int want = 1;
        size_t stores = 1;
        if (n == "poison-bad") {want = -132; stores = 0;}
        else if (n == "no-fence6") want = -133;
        else if (n == "no-draw" || n == "wrong-pixel") want = -134;
        else if (n == "cp-fault" || n == "smmu-fault" || n == "not-idle") want = -135;
        else if (n == "gmu-fault") want = -99;
        else if (n == "dropped-once") stores = 2;
        else if (n == "dropped-always") {want = -133; stores = 1 + AG5F_MAX_RETRIES;}
        else if (n == "target-failed") {gG6Fault = "mark-lost"; want = -124; stores = 0;}
        else if (n == "flush-fails") gFlushFails = true;
        else CHECK(false);
        amethyst_gpu_read_start();
        char line[64];
        std::snprintf(line, sizeof line, "verdict=%d ", want);
        CHECK(amethyst_gpu_read_verdict == want && gLog.find(line) != std::string::npos);
        const bool stopped = n == "cp-fault" || n == "smmu-fault" || n == "gmu-fault";
        CHECK(gG7Stores.size() == stores && gG6Stores.size() == 1);
        CHECK(amethyst_gpu_g5_guard.next == (stopped ? 0u : 12u) && gOobClear == 1 && reg(GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) == 1);
        CHECK(gBank0Stores == 18u && !amethyst_gpu_g6b_guard.refused && amethyst_gpu_g6b_result.ran == (n == "target-failed" ? 0u : 1u));
        std::printf("mode 21 fault %s: verdict %d, %zu write-pointer stores, %s\n", argv[2], want, gG7Stores.size(), stopped ? "clean stop" : "powered down");
        return 0;
    }
    if (argc == 3 && !std::strcmp(gArg, "20")) {   // a fault run of mode 20
        const std::string n = argv[2];
        gG6Fault = n;
        int want = 1;
        size_t stores = 1;
        if (n == "alloc-fail" || n == "poison-bad") {want = -122; stores = 0;}
        else if (n == "no-fence5") want = -123;
        else if (n == "mark-lost" || n == "stray-write") want = -124;
        else if (n == "cp-fault" || n == "smmu-fault" || n == "not-idle") want = -125;
        else if (n == "gmu-fault") want = -99;
        else if (n == "dropped-once") stores = 2;
        else if (n == "dropped-always") {want = -123; stores = 1 + AG5F_MAX_RETRIES;}
        else if (n == "zap-refused") {gZapFault = "status-3"; want = -105; stores = 0;}
        else if (n == "flush-fails") gFlushFails = true;
        else CHECK(false);
        amethyst_gpu_read_start();
        char line[64];
        std::snprintf(line, sizeof line, "verdict=%d ", want);
        CHECK(amethyst_gpu_read_verdict == want && gLog.find(line) != std::string::npos);
        const bool stopped = n == "cp-fault" || n == "smmu-fault" || n == "gmu-fault";
        CHECK(gG6Stores.size() == stores);
        CHECK(amethyst_gpu_g5_guard.next == (stopped ? 0u : 12u) && gOobClear == 1);   // a fault takes the clean stop, everything else powers down
        CHECK(reg(GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) == 1);
        CHECK(gBank0Stores == 18u && !amethyst_gpu_g5b_guard.refused && !amethyst_gpu_g6a_guard.refused);   // the mapping stored nothing in the SMMU
        CHECK(amethyst_gpu_g6a_result.ran == (n == "zap-refused" ? 0u : 1u) && gRtcStarts == 1);
        std::printf("mode 20 fault %s: verdict %d, %zu write-pointer stores, %s\n", argv[2], want, gG6Stores.size(), stopped ? "clean stop" : "powered down");
        return 0;
    }
    if (argc == 3 && !std::strcmp(gArg, "19")) {   // a fault run of mode 19
        const std::string n = argv[2];
        gZapFault = n;
        int want = 1;
        unsigned calls = 5, smcs = 5;
        if (n == "status-1" || n == "unavailable") {want = -104; calls = 0; smcs = 1;}
        else if (n == "status-2" || n == "unsupported") {want = -104; calls = 1; smcs = 2;}
        else if (n == "status-3" || n == "result-3" || n == "meta-dirty") {want = -105; calls = 2; smcs = 3;}
        else if (n == "status-4" || n == "result-4") {want = -106; calls = 3; smcs = 4;}
        else if (n == "status-5" || n == "result-5") {want = -107; calls = 4;}
        else if (n == "interrupted-once") smcs = 6;
        else if (n == "interrupted-forever") {want = -108; calls = 2; smcs = 3 + 1000;}
        else if (n == "region-managed") {want = -103; calls = 0; smcs = 0;}
        else if (n == "no-fence4") want = -109;
        else if (n == "trust-nonzero" || n == "fault-after-exit") want = -110;
        else if (n == "gx-drops-list") {want = -99; calls = 0; smcs = 0;}
        else if (n == "cp-fails") {gCpFault = true; want = -96; calls = 0; smcs = 0;}
        else if (n == "flush-fails") gFlushFails = true;
        else CHECK(false);
        amethyst_gpu_read_start();
        char line[64];
        std::snprintf(line, sizeof line, "verdict=%d ", want);
        CHECK(amethyst_gpu_read_verdict == want && gLog.find(line) != std::string::npos);
        const ag5g_guard &g = amethyst_gpu_g5f_guard;
        CHECK(!g.refused && g.done == calls && gSmcSeen.size() == smcs);          // nothing is sent after the call that failed
        const bool exited = want == 1 || n == "trust-nonzero" || n == "fault-after-exit";
        CHECK(gSecureExit == (exited ? 1u : 0u));                                 // no secure-mode exit after a refusal
        const uint8_t *region = static_cast<const uint8_t *>(chain_phys(0x9ea9a000ull, 0x2000));
        bool written = false;
        for (unsigned i = 0; i < 0x2000; ++i) written |= region[i] != 0;
        CHECK(written == (calls >= 4));
        CHECK(g.gmem == (want == 1 ? 3u : 0u));
        CHECK(amethyst_gpu_g5_guard.next == (n == "gx-drops-list" ? 0u : 12u) && gOobClear == 1);
        CHECK(reg(GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) == 1);
        if (n == "cp-fails") CHECK(!amethyst_gpu_g5f_result.ran && gZapStores.empty());
        if (n == "status-3") CHECK(gLog.find("init_image -> REFUSED x0=ffffffffffffffea x1=0000000000000000 x2=0000000000000022") != std::string::npos);
        std::printf("mode 19 fault %s: verdict %d, %u of 5 calls succeeded, %zu SMC, %s\n", argv[2], want, g.done, gSmcSeen.size(),
                    n == "gx-drops-list" ? "clean stop" : "powered down");
        return 0;
    }
    if (argc == 3 && !std::strcmp(gArg, "18")) {   // a fault run of mode 18
        const std::string n = argv[2];
        int want = 1;
        if (n == "no-cp") {gNoCp = true; want = -92;}
        else if (n == "nop-hang") {gNopHang = true; want = -93;}
        else if (n == "memwrite-lost") {gMemLost = true; want = -94;}
        else if (n == "memwrite-hang") {gMemHang = true; want = -94;}
        else if (n == "cp-fault") {gCpFault = true; want = -96;}
        else if (n == "smmu-fault") {gSmmuFault = true; want = -96;}
        else if (n == "hang-bit") {gHangBit = true; want = -96;}
        else if (n == "not-idle") {gNotIdle18 = true; want = -97;}
        else if (n == "dropped-once") gDropOnce = true;
        else if (n == "dropped-always") {gDropAlways = true; want = -95;}
        else if (n == "gmu-fault") {gGmuFaultCp = true; want = -99;}
        else if (n == "hw-init-stops") {gGxDropsMid = true; want = -83;}
        else if (n == "flush-fails") gFlushFails = true;
        else CHECK(false);
        amethyst_gpu_read_start();
        char line[64];
        std::snprintf(line, sizeof line, "verdict=%d ", want);
        CHECK(amethyst_gpu_read_verdict == want && gLog.find(line) != std::string::npos);
        const bool stopped = n == "gmu-fault" || n == "hw-init-stops";
        CHECK(amethyst_gpu_g5_guard.next == (stopped ? 0u : 12u) && gOobClear == 1);   // a CP failure still ends in the power-down
        CHECK(reg(GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) == 1);
        const ag5f_guard &g = amethyst_gpu_g5e_guard;
        const ag5f_result &r = amethyst_gpu_g5e_result;
        CHECK(!g.refused);
        if (n == "hw-init-stops") CHECK(!r.ran && gCpStores.empty());
        if (n == "gmu-fault") CHECK(g.aperture == 0);
        if (n == "dropped-once") CHECK(g.retries == 1 && g.next == 15 && gCpStores.size() == 18);
        if (n == "dropped-always") CHECK(g.retries == 200 && g.next == 13 && gCpStores.size() == 15 + 200 && r.wptr_dropped);
        std::printf("mode 18 fault %s: verdict %d, %u of 15 stores, %u fences, %s\n", argv[2], want, g.next, r.fences_ok, stopped ? "clean stop" : "powered down");
        return 0;
    }
    if (argc == 3 && !std::strcmp(gArg, "17")) {   // a fault run of mode 17
        const std::string n = argv[2];
        int want = 1;
        size_t stores = 203;
        if (n == "sqe-corrupt") {gCorruptSqe = true; want = -78; stores = 0;}
        else if (n == "readback-one") gIgnoreWrites = 1;
        else if (n == "readback-two") {gIgnoreWrites = 2; want = -84;}
        else if (n == "gx-drops") {gGxDropsMid = true; want = -83; stores = 100;}
        else if (n == "gmu-fault") {gGmuFaultMid = true; want = -82; stores = 50;}
        else if (n == "flush-fails") gFlushFails = true;
        else if (n == "flush-busy") gFlushBusy = true;
        else if (n == "no-log") gNoLog = true;
        else if (n == "no-screen") {gNoScreen = true; want = -86; stores = 0;}
        else CHECK(false);
        amethyst_gpu_read_start();
        char line[64];
        std::snprintf(line, sizeof line, "verdict=%d ", want);
        CHECK(amethyst_gpu_read_verdict == want && gLog.find(line) != std::string::npos);
        const bool stopped = n == "gx-drops" || n == "gmu-fault";
        CHECK(gHwStores.size() == stores && amethyst_gpu_g5d_guard.next == stores);
        CHECK(amethyst_gpu_g5_guard.next == (stopped ? 0u : 12u) && gOobClear == 1);   // a stopped hw_init takes G4f's clean stop: release, CM3 in reset
        CHECK(reg(GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) == 1);
        const ag5e_result &h = amethyst_gpu_g5d_result;
        if (n == "flush-fails") CHECK(h.flushes == 0 && h.flush_failed == 217);
        if (n == "flush-busy" || n == "readback-one") CHECK(h.flushes == 217 && !h.flush_failed);
        if (n == "no-log") CHECK(!h.flushes && !h.flush_failed);
        if (n == "readback-two") CHECK(h.hw.mismatches == 2 && gLog.find("DIFF") != std::string::npos);
        std::printf("mode 17 fault %s: verdict %d, %zu of 203 writes, mismatches %u, GMU %s\n", argv[2], want, gHwStores.size(), h.hw.mismatches,
                    stopped ? "held in reset by the clean stop" : "powered down");
        return 0;
    }
    if (argc == 3 && !std::strcmp(gArg, "16")) {   // a fault run of mode 16
        const std::string n = argv[2];
        int want = -78;
        if (n == "sqe-corrupt") gCorruptSqe = true;
        else if (n == "slot-taken") {gSlotTaken = true; want = -70;}
        else CHECK(false);
        amethyst_gpu_read_start();
        char line[64];
        std::snprintf(line, sizeof line, "verdict=%d ", want);
        CHECK(amethyst_gpu_read_verdict == want && gLog.find(line) != std::string::npos);
        CHECK(amethyst_gpu_g5_guard.next == 12 && reg(GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) == 1);
        CHECK(amethyst_gpu_g5c_result.ran == (n == "sqe-corrupt" ? 1u : 0u));
        std::printf("mode 16 fault %s: verdict %d, GX powered down\n", argv[2], want);
        return 0;
    }
    if (argc == 3 && !std::strcmp(gArg, "15")) {   // a fault run of mode 15
        const std::string n = argv[2];
        int want = -70;
        unsigned slumber = 12;
        if (n == "slot-taken") gSlotTaken = true;
        else if (n == "s2cr-translating") gS2crTaken = true;
        else if (n == "cbar-set") poke(SMMU + 0x1000, 0x0001f300u);
        else if (n == "translation-on") poke(SMMU + 0x20000, 0x1ff9e507u);
        else if (n == "fsr-set") poke(SMMU + 0x20058, 0x2u);
        else if (n == "tcr-readback") {gBadTcr = true; want = -71;}
        else if (n == "global-fault") {gGlobalFault = true; want = -47; slumber = 0;}
        else if (n == "sw-fuse") {poke(AG5A_CX_PHYS + 0x1000, 1); want = -58;}
        else CHECK(false);
        amethyst_gpu_read_start();
        char line[64];
        std::snprintf(line, sizeof line, "verdict=%d ", want);
        CHECK(amethyst_gpu_read_verdict == want && gLog.find(line) != std::string::npos);
        if (want == -70 || want == -58) CHECK(!gBank0Stores);                       // a refused gate writes nothing
        CHECK(!gBank0Outside && amethyst_gpu_g5_guard.next == slumber && gOobClear == 1);
        CHECK(reg(GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) == 1);
        std::printf("mode 15 fault %s: verdict %d, %u bank-0 stores, %u of 12 slumber stores\n", argv[2], want, gBank0Stores, slumber);
        return 0;
    }
    if (argc == 3 && !std::strcmp(gArg, "13")) {   // a fault run of mode 13: a value that differs still ends in the power-down
        const std::string n = argv[2];
        int want = -58;
        if (n == "sw-fuse") poke(AG5A_CX_PHYS + 0x1000, 1);
        else if (n == "rbbm-differs") poke(0x03d00000ull + 0x048, 3);
        else if (n == "cp-not-reset") poke(0x03d00000ull + 0x2054, 1);
        else if (n == "cx-busy") {gCxBusy = true; poke(GMU + AG5_CX_BUSY, AG5_CX_BUSY_BIT); want = -55;}
        else if (n == "gx-stays-off") {gGxStuckOff = true; want = -50;}
        else CHECK(false);
        amethyst_gpu_read_start();
        char line[64];
        std::snprintf(line, sizeof line, "writes=4 smmu_stores=17 verdict=%d ", want);
        CHECK(amethyst_gpu_read_verdict == want && gLog.find(line) != std::string::npos);
        const bool surveyed = n != "gx-stays-off";
        CHECK(gSurveyGpuReads == (surveyed ? 15u : 0u) && gSurveyCxReads == (surveyed ? 2u : 0u));
        CHECK(amethyst_gpu_g5_guard.next == (want == -58 ? 12u : want == -55 ? 7u : 0u));
        CHECK(reg(GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) == 1 && gOobSet == 1 && gOobClear == 1);
        std::printf("mode 13 fault %s: verdict %d, survey %s, %u of 12 slumber stores\n", argv[2], want, surveyed ? "taken" : "not taken", amethyst_gpu_g5_guard.next);
        return 0;
    }
    if (argc == 3 && !std::strcmp(gArg, "12")) {   // a fault run of mode 12: the slumber stops, the CM3 is held in reset
        struct Fault {const char *name; int verdict; unsigned stores;};
        static const Fault faults[] = {{"not-idle", -51, 0}, {"no-halt-ack", -52, 1}, {"slumber-error", -54, 5}, {"no-slumber-reply", -53, 5}, {"cx-busy", -55, 7},
                                       {"no-rsc-sleep", -56, 12}, {"gx-stays-on", -57, 12}, {"stuck-reset", -42, 10}, {"no-oob-ack", -49, 0}};
        const Fault *f = nullptr;
        for (const Fault &x : faults) if (!std::strcmp(x.name, argv[2])) f = &x;
        CHECK(f);
        const std::string n = f->name;
        gNotIdle = n == "not-idle"; gNoHaltAck = n == "no-halt-ack"; gSlumberError = n == "slumber-error"; gCxBusy = n == "cx-busy"; gNoRscSleep = n == "no-rsc-sleep";
        gGxStaysOn = n == "gx-stays-on"; gNoReply = n == "no-slumber-reply" ? 6 : 0; gStuckReset = n == "stuck-reset"; gNoAck = n == "no-oob-ack";
        if (gNotIdle) poke(GMU + AG5_RPMH_POWER_STATE, 2);
        if (gCxBusy) poke(GMU + AG5_CX_BUSY, AG5_CX_BUSY_BIT);
        amethyst_gpu_read_start();
        char line[64];
        std::snprintf(line, sizeof line, "writes=4 smmu_stores=17 verdict=%d ", f->verdict);
        CHECK(amethyst_gpu_read_verdict == f->verdict && gLog.find(line) != std::string::npos);
        CHECK(amethyst_gpu_g5_guard.next == f->stores);
        CHECK(reg(GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) == 1 || gStuckReset);        // every failure ends with the CM3 held in reset
        CHECK((gLog.find("g5 STOP: GX MAY BE ON") != std::string::npos) == (n != "no-oob-ack"));
        CHECK(gOobSet == 1 && gOobClear == 1);
        std::printf("mode 12 fault %s: verdict %d, %u of 12 slumber stores\n", f->name, f->verdict, f->stores);
        return 0;
    }
    if (argc == 3 && !std::strcmp(gArg, "11")) {   // a fault run of mode 11: the clean stop of PLAN-gpu-G4f.md section 7
        struct Fault {const char *name; int verdict; bool oob;};
        static const Fault faults[] = {{"no-vote-reply", -36, false}, {"vote-error", -46, false}, {"no-oob-ack", -49, true}, {"gx-stays-off", -50, true},
                                       {"gx-drops", -50, true}, {"fault-after-oob", -47, true}, {"stuck-reset", -42, true}, {"no-reply-2", -36, false}};
        const Fault *f = nullptr;
        for (const Fault &x : faults) if (!std::strcmp(x.name, argv[2])) f = &x;
        CHECK(f);
        const std::string n = f->name;
        gNoReply = n == "no-vote-reply" ? 5 : n == "no-reply-2" ? 2 : 0;
        gVoteError = n == "vote-error"; gNoAck = n == "no-oob-ack" || n == "stuck-reset"; gGxStuckOff = n == "gx-stays-off"; gGxDrops = n == "gx-drops";
        gFaultAfterOob = n == "fault-after-oob"; gStuckReset = n == "stuck-reset";
        amethyst_gpu_read_start();
        char line[64];
        std::snprintf(line, sizeof line, "writes=4 smmu_stores=17 verdict=%d ", f->verdict);
        CHECK(amethyst_gpu_read_verdict == f->verdict && gLog.find(line) != std::string::npos);
        CHECK(gOobSet == (f->oob ? 1u : 0u) && gOobClear == gOobSet);                       // the request is withdrawn iff it was made
        CHECK(gStoresSeen.back().at == GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET) && gStoresSeen.back().value == 1);
        if (f->oob) CHECK(gStoresSeen[gStoresSeen.size() - 2].at == GMU + AG4E_DOORBELL && gStoresSeen[gStoresSeen.size() - 2].value == AG4F_OOB_CLEAR);
        CHECK((gLog.find("g4f STOP: RESET NOT VERIFIED") != std::string::npos) == gStuckReset);
        CHECK((gRbbmReads != 0) == gGxDrops);                                               // the GPU block is read only with GX on
        std::printf("mode 11 fault %s: verdict %d, OOB %s, last store = reset assert%s\n", f->name, f->verdict, f->oob ? "set and cleared" : "never set",
                    gStuckReset ? ", STOP line logged" : "");
        return 0;
    }
    if (argc == 3) {   // a fault run of mode 10: the stage must end with a clear verdict, no further ring, and the thread must finish (no panic)
        const std::string fault = argv[2];
        gStuckReset = fault == "stuck-reset";
        gNoReply = fault.rfind("no-reply-", 0) == 0 ? fault.back() - '0' : 0;
        CHECK(gStuckReset || gNoReply);
        amethyst_gpu_read_start();
        const int want = gStuckReset ? -43 : -36;
        char line[64];
        std::snprintf(line, sizeof line, "writes=4 smmu_stores=17 verdict=%d ", want);
        CHECK(amethyst_gpu_read_verdict == want && gLog.find(line) != std::string::npos);
        CHECK(gDoorbells == (gStuckReset ? 4u : gNoReply));
        CHECK((gLog.find("g4e STOP: RESET NOT VERIFIED") != std::string::npos) == gStuckReset);
        CHECK(gStoresSeen.back().at == GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET) && gStoresSeen.back().value == 1);
        std::printf("mode %s fault %s: verdict %d, %u rings, last store = reset assert%s\n", gArg, argv[2], want, gDoorbells, gStuckReset ? ", STOP line logged" : "");
        return 0;
    }
    amethyst_gpu_read_start();
    const bool absent = !std::strcmp(gArg, "absent");
    const unsigned mode = absent ? 0 : static_cast<unsigned>(std::strtoul(gArg, nullptr, 0));
    CHECK(gRtcStarts == 1);   // started whatever sheng-gpu-power says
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
        if (s.mode > mode || mode > s.last) {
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
    // the GPU context's stores are interleaved with the held part of the sequence: counted above, set aside here
    for (size_t k = gStoresSeen.size(); k-- > 0;) {
        const uint64_t o = gStoresSeen[k].at - SMMU;
        if (gStoresSeen[k].at >= SMMU && mode >= AGC_MODE_G5B && (o == 0xc00 || o == 0x800 || o == 0x1000 || o == 0x1800 || (o >= 0x20000 && o < 0x21000)))
            gStoresSeen.erase(gStoresSeen.begin() + k);
    }
    // stores that reached the simulated bus, in stage order
    const size_t want_g2 = 4, want_g3c = mode >= AGC_MODE_G3C ? 17 : 0, want_g4b = mode >= AGC_MODE_G4B ? 29 : 0,
                 want_g4d = mode == AGC_MODE_G4D ? 164 : mode == AGC_MODE_G4E ? 168 : mode == AGC_MODE_G4F ? 173 : mode >= AGC_MODE_G5_0 ? 185 : 0;
    if (mode >= AGC_MODE_G5C) {   // the buffer holds the firmware without its first dword, zero after it, and was cleaned and invalidated to memory
        const ag5d_result &s = amethyst_gpu_g5c_result;
        CHECK(s.cpu && gCleanedPtr == s.cpu && gCleanedBytes == 0x20000);
        CHECK(!std::memcmp(s.cpu, sheng_sqe_firmware + 4, 85840));
        for (size_t k = 85840; k < 0x20000; ++k) CHECK(!static_cast<const uint8_t *>(s.cpu)[k]);
    } else CHECK(!amethyst_gpu_g5c_result.ran);
    if (mode >= AGC_MODE_G5D) {   // hw_init: the table's 203 stores in order, each announced (checked as they happened)
        CHECK(gHwStores.size() == AG5E_WRITES && gHwReads == AG5E_READS && amethyst_gpu_g5d_result.flushes == (mode >= AGC_MODE_G5E ? 8u : 217u) &&
              !amethyst_gpu_g5d_result.hw.mismatches);
        for (size_t k = 0; k < AG5E_WRITES; ++k)
            CHECK(gHwStores[k].first == (ag5e_table[k][0] == GPB_WIN_GPU ? 0x03d00000ull : GMU) + ag5e_table[k][1] && gHwStores[k].second == ag5e_table[k][2]);
    } else CHECK(gHwStores.empty() && !gHwReads && !gFlushCalls && !amethyst_gpu_g5d_result.ran);
    if (mode >= AGC_MODE_G5E) {   // the CP: the 15 stores in order, then the aperture pair; it ran all three submissions
        CHECK(gCpStores.size() == AG5F_STORES + 2 && amethyst_gpu_g5e_result.flushes == AG5F_STORES + 2 && gCpPackets == (mode >= AGC_MODE_G6C ? 47u : mode >= AGC_MODE_G6B ? 23u : mode >= AGC_MODE_G6A ? 14u : mode >= AGC_MODE_G5F ? 10u : 7u));
        for (size_t k = 0; k < AG5F_STORES; ++k) CHECK(gCpStores[k].first == GPU0 + ag5f_store[k][0] && gCpStores[k].second == ag5f_store[k][1]);
        CHECK(gCpStores[15].first == GPU0 + AG5F_APERTURE && gCpStores[15].second == AG5F_APERTURE_BR && gCpStores[16].first == GPU0 + AG5F_APERTURE &&
              !gCpStores[16].second);
        CHECK(!std::memcmp(gRingMem.dram, ag5f_ring, sizeof ag5f_ring) && gScratchMem.dram[0] == AG5F_SCRATCH_VALUE && gMemptrsMem.dram[1] == (mode >= AGC_MODE_G6C ? 7u : mode >= AGC_MODE_G6B ? 6u : mode >= AGC_MODE_G6A ? 5u : mode >= AGC_MODE_G5F ? 4u : 3u));
    } else CHECK(gCpStores.empty() && !amethyst_gpu_g5e_result.ran);
    if (mode >= AGC_MODE_G5F) {   // the list in memory, five calls, the secure exit, GMEM_PROTECT; 46 + 1 + 3 stores
        CHECK(!ag5g_list_check(gPwrupMem.dram) && gZapReads == AG5G_LIST_READS && gSmcSeen.size() == 5 && gAuth && gSecureExit == 1);
        CHECK(!std::memcmp(gRingMem.dram + AG5F_RING_USED, ag5g_ring_tail, sizeof ag5g_ring_tail) && gScratchMem.dram[1] == AG5G_SCRATCH_VALUE);
        CHECK(gZapStores.size() == AG5G_APERTURES + 4);
        for (unsigned k = 0; k < AG5G_APERTURES; ++k) CHECK(gZapStores[k].first == AG5F_APERTURE && gZapStores[k].second == ag5g_aperture_value(k));
        const std::pair<uint32_t, uint32_t> tail[4] = {{AG5F_WPTR, 50}, {AG5F_APERTURE, 0x1000}, {0x23824, 0x00900000}, {AG5F_APERTURE, 0}};
        for (unsigned k = 0; k < 4; ++k) CHECK(gZapStores[AG5G_APERTURES + k] == tail[k]);
    } else CHECK(gSmcSeen.empty() && gZapStores.empty() && !amethyst_gpu_g5f_result.ran);
    if (mode >= AGC_MODE_G5F) CHECK(gLog.find("g5 slumber done") != std::string::npos && gLog.find("g5f verdict=1") != std::string::npos);
    if (mode >= AGC_MODE_G6A) CHECK(gLog.find("g6a verdict=1") != std::string::npos);
    if (mode >= AGC_MODE_G6B) CHECK(gLog.find("g6b verdict=1") != std::string::npos);
    if (mode >= AGC_MODE_G6B) {   // one blit; the square and only the square in memory
        ag6b_result check = {};
        ag6b_check(gRtDram, &check);
        CHECK(!check.bad_words && gG6Stores.size() == 1 && gG7Stores.size() == 1 && g2dCcu.empty());
        CHECK(gBlits == (mode >= AGC_MODE_G6C ? 17u : 1u) && gG8Stores.size() == (mode >= AGC_MODE_G6C ? 1u : 0u));
        for (unsigned i = 0; i < AG5F_RING_BYTES / 4u; ++i) CHECK(gRingMem.dram[i] == (mode >= AGC_MODE_G6C ? ag6c_ring_word(i) : ag6b_ring_word(i)));
        if (mode >= AGC_MODE_G6C) {   // the picture on the screen, held 10 s, and the screen outside the band untouched by the GPU
            const uint32_t *fb = static_cast<const uint32_t *>(chain_phys(FB, 4));
            for (uint32_t y = AG6C_FIRST_ROW; y <= AG6C_LAST_ROW; ++y) for (uint32_t x = 0; x < 1220; ++x) CHECK(fb[y * 1220 + x] == ag6c_expected(x, y));
            CHECK(gHoldSleeps == AG6C_HOLD_STEPS && amethyst_gpu_g6c_result.drawn);
        } else CHECK(!amethyst_gpu_g6c_result.ran && !gHoldSleeps);
    } else if (mode >= AGC_MODE_G6A) {   // three words through the mapping, every other word untouched, one store
        ag6a_result check = {};
        ag6a_check(gRtDram, &check);
        CHECK(!check.bad_words && gG6Stores.size() == 1 && gRt.spanCount() > 1 && gG7Stores.empty() && !gBlits && !amethyst_gpu_g6b_result.ran);
        for (unsigned i = 0; i < AG5F_RING_BYTES / 4u; ++i) CHECK(gRingMem.dram[i] == ag6a_ring_word(i));
    } else CHECK(gG6Stores.empty() && !amethyst_gpu_g6a_result.ran && !gRt.mapping());
    CHECK(gSurveyCxReads == (mode >= AGC_MODE_G5A ? 2u : 0u) && gSurveyGpuReads == (mode >= AGC_MODE_G5A ? 15u : 0u));
    CHECK(gBank0Stores == (mode >= AGC_MODE_G5B ? 18u : 0u) && !gBank0Outside);   // the GPU context: 18 stores, only while GX is held
    CHECK(native_adreno_pool_mib == (mode >= AGC_MODE_G5B ? 0u : 1536u) && !NativeAdrenoMemory::poolBytes());
    CHECK(gDoorbells == (mode >= AGC_MODE_G5_0 ? 6u : mode == AGC_MODE_G4F ? 5u : mode == AGC_MODE_G4E ? 4u : 0u));
    CHECK(gOobSet == (mode >= AGC_MODE_G4F ? 1u : 0u) && gOobClear == gOobSet);
    CHECK(gStoresSeen.size() == want_g2 + want_g3c + want_g4b + want_g4d);
    size_t i = 0;
    for (size_t n = 0; n < want_g2; ++n, ++i) CHECK(gStoresSeen[i].at == CC + agc_stores[n].offset && gStoresSeen[i].value == agc_stores[n].value);
    for (size_t n = 0; n < want_g3c; ++n, ++i) CHECK(gStoresSeen[i].at >= SMMU && gStoresSeen[i].at < SMMU + 0x40000);
    for (size_t n = 0; n < want_g4b; ++n, ++i) CHECK(gStoresSeen[i].at == VOTE || (gStoresSeen[i].at >= CC && gStoresSeen[i].at < CC + 0x9800));
    for (size_t n = 0; n < want_g4d; ++n, ++i) CHECK((gStoresSeen[i].at >= GMU && gStoresSeen[i].at < GMU + 0x68000) || (gStoresSeen[i].at >= 0x03d00000 && gStoresSeen[i].at < 0x03d10000));
    if (mode >= AGC_MODE_G5_0)  // powered down: the last store withdraws the RSC sleep request; the GMU is held in reset; GX reads off
        CHECK(gStoresSeen.back().at == GMU + AG5_RSCC_CONTROL_REQ && gStoresSeen.back().value == 0 && reg(GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) == 1 &&
              (reg(GMU + AG4F_PWR_CLK_STATUS) & 3u) == 3u);
    else if (mode == AGC_MODE_G4F)   // after a pass the last store is the release; no reset: the GMU is left running
        CHECK(gStoresSeen.back().at == GMU + AG4E_DOORBELL && gStoresSeen.back().value == AG4F_OOB_CLEAR && !(reg(GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET)) & 1));
    else if (want_g4d) CHECK(gStoresSeen.back().at == GMU + ag4d_core_offset(REG_GMU_CM3_SYSRESET) && gStoresSeen.back().value == 1);
    for (Region &r : gRegions) if (r.registers) CHECK(!std::memcmp(r.mem, r.shadow, r.bytes));   // nothing was stored behind the hooks
    if (std::getenv("CHAIN_LOG")) std::fputs(gLog.c_str(), stdout);
    std::printf("mode %u: stages", mode);
    for (const Stage &s : kStages) if (s.mode <= mode && mode <= s.last) std::printf(" %s", s.name);
    std::printf(" ran in order and passed; stores G2=%zu G3c=%zu G4b=%zu GMU load/HFI=%zu; verdict 1\n", want_g2, want_g3c, want_g4b, want_g4d);
    return 0;
}
