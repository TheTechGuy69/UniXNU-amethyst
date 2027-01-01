// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stages G2/G3b/G3c/G4a/G4b/G4c/G4d (PLAN-gpu-G2.md, PLAN-gpu-G3.md, PLAN-gpu-G4.md, PLAN-gpu-G4d.md): sheng-gpu-power=3 to 9. Runs AmethystGpuCx.h once on its own thread 10 s after the display
// probe's late window starts it: the 11 gated reads of G1, then the four GPUCC stores of the CX power-up (exact values and order in agc_stores[]),
// then, only if the power-up succeeded, the read-only GPU SMMU global-space survey, and, for mode 4 only and only if all of that gave verdict 1,
// the 32 MiB GMU_Pool round trip (RAM only, no register store), and for mode 5 only, and only if all of that gave verdict 1 and the G3c gate passes
// (AmethystGpuG3c.h), the GMU's SMMU context: NativeAdrenoGmuContext::bringUp over the GPU SMMU window, bank 1 / ASID 1 / slot 2 / SID 5, with the
// kit's Io wrapped by the G3c guard (the only device stores of mode 5, all in the SMMU window, are the guard's 15-store prefix plus recovery).
// For mode 6 (G4a, READ ONLY) it then reads GpuPowerBoard.h's GMU clock-tree snapshot through an Io whose write callback refuses everything, copies
// the AOP command DB from a read-only map and builds the HFI startup table from it (no store of any kind; AmethystGpuG4a.h).
// For mode 7 (G4b) it then runs GpuPowerBoard.h's gpb_gmu_clocks_on (V40's code) with every store behind the G4b guard: at most 34 stores, only the GCC
// GPLL0 vote word and GPUCC, in plan order (AmethystGpuG4b.h); no GMU/RSCC/PDC/RPMh/SMMU/GPU window is reachable from it.
// For mode 8 (G4c, READ ONLY) it then logs GPUCC diagnostics, re-reads the GMU's clocks (gate, AmethystGpuG4c.h) and, only if every one reads ON, maps the
// GMU and RSCC windows and reads the cold start's preconditions (gpb_read_gmu_state) through an Io whose write callback refuses everything.
// For mode 9 (G4d) it then runs ShengGmuLoadAndStartHfi (the pinned firmware, sha256-checked first) over the GMU, RSCC (read only) and GPU windows with EVERY
// device access behind the G4d guard (AmethystGpuG4d.h: the exact 163 stores of the plan, one release of the CM3, no doorbell, no HFI message), then re-asserts
// the CM3 reset itself and reads it back (owner decision 2026-11-25). The only device store of this stage is in g4dWrite().
// For mode 10 (G4e) it runs, instead of mode 9's stage, ShengGmuColdStart: the same load, then four HFI commands, each doorbell allowed only over the
// expected message in RAM (AmethystGpuG4e.h), then the reset reassert. The only device store of that stage is in g4eWrite().
// For mode 11 (G4f) it runs G4e's cold start without the reset, then one power vote at level 1, OOB GPU_SET (GX on), status reads and the release
// (AmethystGpuG4f.h); the GMU is left running after a pass. The only device store of that stage is in g4fWrite().
// For mode 12 (G5-0) it runs mode 11's sequence and then, only if that passed, the GX power-down of AmethystGpuG5.h (GBIF halt, PREPARE_SLUMBER, the CM3
// held in reset, RSC sleep), through the same store site.
// For mode 13 (G5a) it additionally reads, while GX is held, the CX_MISC fuse words, 15 GPU-block registers and 5 SMMU words (AmethystGpuG5a.h; reads
// only, through g5aRead behind its gate), then powers GX down as mode 12.
// For mode 14 (G5b0) it then reads every context bank of the GPU SMMU (AmethystGpuG5b0.h; reads only).
// For mode 15 (G5b) it runs mode 13's stage and, still with GX held, builds the GPU's SMMU context (bank 0 / ASID 2 / slot 0 / SID 0) through
// g5bwWrite32/64 behind ag5c_allow (AmethystGpuG5b.h; 18 stores), then powers GX down. Mode 14's bank survey does not run.
// For mode 22 (G6c) it runs mode 21's stage, then draws the first visible frame into the console's rows (AmethystGpuG6c.h; one device store, g6cStore),
// powers GX down and holds the picture 10 s.
// For mode 21 (G6b) it runs mode 20's stage and then the 2D engine's first fill of that render target (AmethystGpuG6b.h; one device store, g6bStore).
// For mode 20 (G6a) it runs mode 19's stage and then, still with GX held, maps a render target into the context and has the CP write three words into
// it (AmethystGpuG6a.h; one device store, g6aStore). amethyst-rtc=1 (AmethystRtc.cpp) is started from here too and shares nothing with these stages.
// For mode 16 (G5c) it runs mode 15's stage and then, still with GX held, copies the SQE microcode into the context's SQE buffer and reads it back
// (AmethystGpuG5c.h; RAM only).
// It publishes a verdict for amethyst-home-touch-gate=3.
// This archive REPLACES libAmethystGpuRead.a in the image (same exported symbols; never link both).
// Absent or 0: nothing. Any value other than AGC_MODE_POWER (3) to AGC_MODE_MAX (AmethystGpuCx.h) is refused (1 is G1's, 2 is skipped by the plan).
// The only store to a GPUCC window is in wr(), which repeats AmethystGpuCx.h's allow-list (next entry of agc_stores[], exact tuple); the only
// stores to the SMMU window are g3cWrite32/g3cWrite64 behind ag3_allow().
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
extern "C" {
#include "GpuPowerMode.h"
#include "AmethystGpuCx.h"
#include "AmethystGpuG3c.h"
#include "AmethystGpuG4a.h"
#include "AmethystGpuG4b.h"
#include "AmethystGpuG4c.h"
#include "AmethystGpuG4d.h"
#include "AmethystGpuG4e.h"
#include "AmethystGpuG4f.h"
#include "AmethystGpuG5.h"
#include "AmethystGpuThermal.h"
#include "AmethystGpuG5a.h"
#include "AmethystGpuG5b0.h"
#include "AmethystGpuG5b.h"
#include "AmethystGpuG5c.h"
#include "AmethystGpuG5d.h"
#include "AmethystGpuG5dScreen.h"
#include "AmethystGpuG5e.h"
#include "AmethystGpuG5f.h"
#include "AmethystGpuG6a.h"
#include "AmethystGpuG6b.h"
#include "AmethystGpuG6c.h"
#include "AmethystGpuG7d.h"
extern "C" {extern volatile uint32_t native_adreno_vm_tree __attribute__((weak));}   // gr2f (NativeAdrenoVm.cpp)
#include "AmethystGpuGR.h"   // GR-1a: the planned reset (amethyst-webkit-lc bits 1048576 + 2097152)
#include "ArmSmmu4KMmio.h"
#include "ShengGmuCommandDb.h"
#include "ShengGmuCommandDbSource.h"
#include "AdrenoHfiStartup.h"
#include "AdrenoFirmware.h"
#include "ShengGmu.h"
}
#include "ShengGmuSource.h"     // generated registers, windows, the pinned firmware sha256
#include "ShengGmuFirmware.h"   // the pinned gen80300_gmu.bin as an array
#include "ShengSqeFirmware.h"   // the pinned gen80300_sqe.fw as an array
#include "ShengZapFirmware.h"   // the phone's own gen80300_zap.mbn as an array
#include "NativeAdrenoGmuContext.h"
#include "NativeAdrenoGpuContext.h"
#include "NativeAdrenoRing.h"
#include "NativeAdrenoSubmit.h"        // G7d-2: the in-kernel client (no NativeAdrenoPublish.cpp in this archive)
#include "NativeAdrenoTimer.h"
#include "NativeAdrenoUserClient.h"
#include "NativeAdrenoRegisters.h"
extern "C" {
#include "AdrenoPM4.h"
}
#include "NativeAdrenoCpInit.h"
#include "NativeAdrenoPwrup.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include "NativeAdrenoMemory.h"
#include "NativeAdrenoSha256.h"
#if __has_include("NativeAdrenoCapture.h")   // gr2: absent in the driver trees of earlier stages
#include "AmethystGpuCapture.h"
#include "AmethystGpuSplit.h"   // gr2b
#define AMETHYST_HAVE_GR2 1
#if __has_include("NativeAdrenoFault.h")   // gr2f-log
#include "AmethystGpuFault.h"
#define AMETHYST_HAVE_FLT 1
#endif
#endif
#if __has_include("NativeAdrenoPluginChoice.h")   // g9a: absent in the driver trees of earlier stages
#include "AmethystGpuPlugin.h"
#define AMETHYST_HAVE_NPC 1
#endif
#if __has_include("NativeAdrenoShaderLog.h")   // g9a: the same
#include "AmethystGpuShaderLog.h"
#define AMETHYST_HAVE_NSL 1
#endif
#if __has_include("NativeAdrenoLongWait.h")   // g9a-nm-fix-1: the same; its board half needs this file's own functions and comes further down
#include "NativeAdrenoLongWait.h"
#define AMETHYST_HAVE_NAW 1
#endif
#include "AmethystStageScreen.h"
#include "AmethystSwitches.h"
#include "AmethystDigitGuide.h"   // W5c A6 bit 4096

// G7a: amethyst-gpu-log. 2 = every line and flush as the earlier stages did; 1 (default) = a line per step, no per-store dumps or flushes; 0 = verdicts,
// failures and the line before each TrustZone call. The level changes what is logged and flushed, never a device access. The screen text is unchanged.
unsigned gAgLog = 1;
// G8a boot 2 (owner 2026-12-11): quiet bring-up. In a live-hold boot at level 1 without amethyst-gpu-logdbg=1, G3c..G5f run at level 0
// (verdicts, failures, the line before each TrustZone call: AGV) and level 1 comes back before G6a. Kept at every level: the G5b SMMU readback
// (bank 0's stream match, the evidence that names a GPU fault's stream, PLAN-gpu-G8 section 13 G8b b0). gAgLogLevel is the level the boot asked for.
unsigned gAgLogLevel = 1;
bool gAgQuietBringup;
// W3 log diet (owner 2026-12-10): amethyst-gpu-logdbg=1 brings back the periodic G4-G7 timer rows (the 10 s driver dump, the 10 s level row, the
// 30 s temperature row, the 60 s report rows, the 120 s openers). Default 0: the rows a current check or milestone needs are kept (the dumps at
// 0 s and at the window end, every event dump, the 300 s level row, the 30/300 s openers, the verdict). AmethystGpuLive.cpp reads it too.
extern "C" {volatile unsigned amethyst_gpu_log_debug;}
extern "C" {volatile uint32_t amethyst_gpu_fault_seen;}   // gr2f-log: a GPU fault was seen; the presenter shows -804 from then on (NativeGOPPresenter.cpp)
unsigned gAgGxFlushes, gAgGxFlushFailed;
#define AGV(...) (IOLog)(__VA_ARGS__)                                        // every level
#define AGD(...) do {if (gAgLog >= 2u) (IOLog)(__VA_ARGS__);} while (0)       // level 2
#define IOLog(...) do {if (gAgLog >= 1u) (IOLog)(__VA_ARGS__);} while (0)     // level 1 and 2
extern "C" int disableConsoleOutput;   // XNU, serial_console.c (G6d)

extern "C" {
volatile int amethyst_gpu_read_verdict;   // AmethystHomeOnce.cpp (gate 3): 0 pending, 1 PASS, <0 see AmethystGpuCx.h, -20 refused, -21 no thread
struct agc_result amethyst_gpu_cx_result;
struct agc_pool amethyst_gpu_cx_pool;
struct ag3_guard amethyst_gpu_g3c_guard;
struct gpb_gmu_clocks amethyst_gpu_g4a_clocks;
struct ag4a_db amethyst_gpu_g4a_db;
unsigned amethyst_gpu_g4a_mask;
struct ag4b_guard amethyst_gpu_g4b_guard;
struct gpb_gmu_clock_on amethyst_gpu_g4b_on;
struct ag4d_guard amethyst_gpu_g4d_guard;
ShengGmuResult amethyst_gpu_g4d_result;
struct ag4e_guard amethyst_gpu_g4e_guard;
ShengGmuStartupResult amethyst_gpu_g4e_result;
struct ag4f_guard amethyst_gpu_g4f_guard;
struct ag4f_result amethyst_gpu_g4f_result;
struct ag5_guard amethyst_gpu_g5_guard;
struct ag5_result amethyst_gpu_g5_result;
struct ag5a_survey amethyst_gpu_g5a_survey;
struct ag5b_survey amethyst_gpu_g5b0_survey;
struct ag5c_guard amethyst_gpu_g5b_guard;
struct ag5c_result amethyst_gpu_g5b_result;
struct ag5d_result amethyst_gpu_g5c_result;
struct ag5e_guard amethyst_gpu_g5d_guard;
struct ag5e_result amethyst_gpu_g5d_result;
struct ag5f_guard amethyst_gpu_g5e_guard;
struct ag5f_result amethyst_gpu_g5e_result;
struct ag5g_guard amethyst_gpu_g5f_guard;
struct ag5g_result amethyst_gpu_g5f_result;
struct ag6a_guard amethyst_gpu_g6a_guard;
struct ag6a_result amethyst_gpu_g6a_result;
struct ag6a_guard amethyst_gpu_g6b_guard;
struct ag6b_result amethyst_gpu_g6b_result;
struct ag6a_guard amethyst_gpu_g6c_guard;
struct ag6c_result amethyst_gpu_g6c_result;
void sheng_smc_call(uint64_t r[8]);                 // AmethystSmc.c: smc #0 with x0-x7 in and out (the one such instruction of this archive)
int pmap_valid_address(uint64_t physical);          // XNU: is this page managed memory
extern uint64_t gPhysBase, gPhysSize;
int amethyst_boot_log_flush(const char *why);   // BootLog.c (in every image): the message buffer to the log window now; -1 no log, -2 writer busy
extern volatile uint32_t native_adreno_pool_mib;   // NativeAdrenoMemory.cpp: default 1536 MiB, forced to 0 here before the GPU context
// NativeAdrenoGpuContext.cpp refers to these; their owners (UserClient, Ring) are not in this image. The paths that read them are not taken without a pool.
__attribute__((weak)) volatile uint32_t native_adreno_table_switches[8];   // (G7d-2: wc_enabled/owned_coherent come from NativeAdrenoUserClient.cpp)
void amethyst_gpu_read_start(void);
void amethyst_rtc_start(void);                      // AmethystRtc.cpp: amethyst-rtc=1, independent of every GPU stage
// NativeAdrenoMemory.cpp reads this weakly; GpuPowerProbe.cpp (not in this image) defines the same zero stand-in.
__attribute__((weak)) unsigned int native_pmap_user_mappings(ppnum_t, void **, uint64_t *, char *) {return 0;}
}

// Every register access of this file goes through these two. check-gpu-chain.cpp defines them to reach its simulated address space; in the kernel
// they are the plain volatile accesses below.
#ifndef AG_SMC
#define AG_SMC(r) sheng_smc_call(r)
#endif
#ifndef AG_MMIO_READ32
#define AG_MMIO_READ32(address) (*reinterpret_cast<volatile const uint32_t *>(address))
#define AG_MMIO_WRITE32(address, value) (*reinterpret_cast<volatile uint32_t *>(address) = (value))
#endif

namespace {
const uint64_t kPhys[AGC_WIN_SMMU + 1] = {0x00171000ull, 0x00152000ull, 0x03d90000ull, AGC_SMMU_PHYS};
const uint32_t kBytes[AGC_WIN_SMMU + 1] = {0x1000u, 0x1000u, 0x9800u, AGC_SMMU_BYTES};
uintptr_t gVa[AGC_WIN_SMMU + 1];
IOMemoryMap *gMap[AGC_WIN_SMMU + 1];
unsigned gStores;   // stores performed through wr()
unsigned gMode;     // AGC_MODE_POWER to AGC_MODE_MAX
const ag4f_level *gAgLevel = &ag4f_levels[0];   // G7b: amethyst-gpu-level
bool gG7dHold;          // G7d-1: amethyst-gpu-guards=0 at mode 22, level 1, and a valid first temperature
bool gG7dHolding;       // inside the hold (no device store or SMC may happen; the host test checks it)
bool gG6cReported;      // G6c's results were reported before the hold
ag7d_state amethyst_gpu_g7d;
ag7e_guard amethyst_gpu_g7e_guard;     // G7d-2: the offset fence on NativeAdreno's writes (AmethystGpuG7d.h)
ag7e_result amethyst_gpu_g7e;
int g7eStore(uint32_t offset, uint32_t value);
// G7d-3 (PLAN-gpu-G7d.md section 16): AmethystGpuPublish.cpp, in the G7d-3 archive only (weak: absent = G7d-2). gG7fClosed: set once the
// GPU is done (after the hold, or at a clean stop); from then on every driver access (ring, fence, timer, SMMU) is refused without touching
// the bus, for the service that stays registered.
extern "C" int amethyst_gpu_g7f_publish(NativeAdrenoVm *, NativeAdrenoSubmit *, NativeAdrenoRing *, const NativeAdrenoRingClock *, const NativeAdrenoTimer *,
                                        const NativeAdrenoAbiDeviceInfo *, uint32_t, uint32_t, ag7f_result *) __attribute__((weak));
extern "C" void amethyst_gpu_g7f_rounds(ag7f_result *, int (*)(void)) __attribute__((weak));
ag7f_result amethyst_gpu_g7f;
ag7f_idle gG7fIdle;
volatile bool gG7fClosed;
// G7e-1 (PLAN-gpu-G7e.md section 4): AmethystGpuMetal.cpp, in the G7e-1 archive only (weak: absent = G7d-3 unchanged). gG7gTicks: ring cache
// acquires made while the probe holds (the probe waits on no fence then): the driver's hangcheck thread, every 500 ms.
extern "C" int amethyst_gpu_g7g_load(void) __attribute__((weak));
extern "C" void amethyst_gpu_g7g_register(ag7g_result *) __attribute__((weak));
extern "C" void amethyst_gpu_g7g_report(ag7g_report *) __attribute__((weak));
extern "C" void amethyst_gpu_g7g_hang(ag7g_hang *) __attribute__((weak));
ag7g_result amethyst_gpu_g7g;
ag7g_report amethyst_gpu_g7g_rep;
ag7g_hang amethyst_gpu_g7g_hc;
volatile unsigned gG7gTicks;
// G7e-1b: the driver's fence-wait counters (NativeAdrenoSubmit.cpp: [0] calls, [1] timeouts, [2] fence of the last timed-out wait, [3] the fence
// the GPU had written then, [4] newest handed out, [5] newest completed) and the service's (NativeAdrenoPublish.cpp: [0] waits, [1] us waited,
// [2] pauses between zero-timeout polls, [3] longest wait in us), and the submit counters as the hold starts (ag7g_hang base_*).
extern "C" volatile uint32_t native_adreno_fence_wait[8];
extern "C" volatile uint64_t native_adreno_wait_outer[4];
unsigned gG7gBaseTimeouts, gG7gBasePauses;
// G7f-0 (PLAN-gpu-G7f.md section 3): AmethystGpuTrust.cpp, in the G7f-0 archive only (weak: absent = G7e-1b unchanged). Read only.
extern "C" void amethyst_gpu_g7h_trust(ag7h_trust *) __attribute__((weak));
ag7h_trust amethyst_gpu_g7h;
int gG7hVerdict;
// G7f-1 (PLAN-gpu-G7f.md sections 8-9): AmethystGpuLive.cpp, in the G7f-1 archive only (weak: absent = G7f-0 unchanged), and used only with
// amethyst-gpu-live=1 (gG7iLive). gG7iEnd is set only on the host (the live hold has no end on the phone: GX stays on until reboot).
extern "C" int amethyst_gpu_g7i_board(NativeAdrenoGpuContext *) __attribute__((weak));
extern "C" unsigned amethyst_gpu_g7i_mode(void) __attribute__((weak));
extern "C" void amethyst_gpu_g7i_selftest(NativeAdrenoGpuContext *, NativeAdrenoSubmit *, const NativeAdrenoRingClock *, ag7i_self *) __attribute__((weak));
extern "C" void amethyst_gpu_g7i_forward(unsigned) __attribute__((weak));
extern "C" void amethyst_gpu_g7i_stats(ag7i_live *) __attribute__((weak));
extern "C" void amethyst_gpu_g7i_slot(const ag7i_live *, unsigned, int, const volatile unsigned *, const volatile unsigned *) __attribute__((weak));   // G7f-1d, G7f-1e
// G7f-1e: the driver's power hook (NativeAdrenoSubmit.cpp, NativeAdreno trees from G7f-1e on; weak: an older tree has none and nothing is read)
extern "C" void (*volatile native_adreno_power_probe)(unsigned) __attribute__((weak));
extern "C" int (*volatile native_adreno_map_idle)(void *) __attribute__((weak));   // G7f-1g: the map wait's own idle (NativeAdreno 4cc9104 on)
extern "C" bool native_adreno_fences(uint32_t *, uint32_t *) __attribute__((weak));   // G7f-1h: the display's CPU copy waits on it (NativeAdreno 790834d on)
extern "C" void amethyst_gpu_g7i_diag(unsigned, unsigned) __attribute__((weak));   // G7f-1b
int (*gG7iEnd)(void);   // null on the phone; only the host test sets it
bool gG7iLive;
ag7i_live amethyst_gpu_g7i;
ag7i_self amethyst_gpu_g7i_self;
int gG7iVerdict;
IOMemoryMap *gTsensMap;
uintptr_t gTsens;
// GR-1a (AmethystGpuGR.h). gGrDown: CX is collapsed, or its state is unknown after a failed reset: every GPU, GMU and SMMU access is refused
// before the bus (GPUCC stays reachable). gGrActive: the reset runs (quiet hw_init; the CP replay guard decides the GPU stores). gGrSmmu: the
// GPU bank is programmed again (G5b's guard, re-armed, decides its stores, not the driver's).
volatile bool gGrDown, gGrActive, gGrSmmu;
struct agz_down gGrDownGuard;
struct agz_cp gGrCp;
unsigned gGrCc;

int rd(void *, unsigned w, uint32_t off, uint32_t *out) {
    if ((gGrDown && w != AGR_WIN_GPUCC) || w > AGC_WIN_SMMU || !gVa[w] || off > kBytes[w] - 4 || (off & 3)) return -1;
    *out = AG_MMIO_READ32(gVa[w] + off);
    return 0;
}
int wr(void *, unsigned w, uint32_t off, uint32_t value) {
    // The one device store of this file: GPUCC only, and only the next entry of the allow-list (the core checks first; this repeats it).
    if (w != AGR_WIN_GPUCC || !gVa[AGR_WIN_GPUCC] || !agc_store_allowed(gStores, w, off, value)) return -1;
    ++gStores;
    AG_MMIO_WRITE32(gVa[AGR_WIN_GPUCC] + off, value);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
void delayUs(void *, unsigned us) {IODelay(us);}
void stage(void *, unsigned s) {IOLog("AMETHYST GPU-CX: stage %u\n", s);}   // names the step before it runs: a hang leaves its name last

bool mapWindow(unsigned w) {
    IODeviceMemory *memory = IODeviceMemory::withRange(kPhys[w], kBytes[w]);
    if (!memory) return false;
    gMap[w] = memory->map(kIOMapAnywhere | kIOMapInhibitCache);
    memory->release();
    if (!gMap[w] || !gMap[w]->getVirtualAddress()) return false;
    gVa[w] = static_cast<uintptr_t>(gMap[w]->getVirtualAddress());
    return true;
}

// ---- G3c: the guarded Io the kit gets (AmethystGpuG3c.h explains the allow-list). Reads pass through; a write reaches the bus only if allowed. ----
ArmSmmu4KMmio gMmio;
ArmSmmu4KIo gBaseIo;     // the kit's direct volatile adapter over the owned SMMU mapping
ArmSmmu4KIo gGuardIo;    // what the kit is given
struct {unsigned bytes; uint32_t offset; uint64_t value;} gStoreLog[AG3_MAX_STORES];
int g3cRead32(void *, size_t at, uint32_t *v) {return gGrDown ? 1 : gBaseIo.read32(gBaseIo.cookie, at, v);}
int g3cRead64(void *, size_t at, uint64_t *v) {return gGrDown ? 1 : gBaseIo.read64(gBaseIo.cookie, at, v);}
int g3cBarrier(void *) {return gBaseIo.barrier(gBaseIo.cookie);}
int g3cWrite32(void *, size_t at, uint32_t v) {
    struct ag3_guard &g = amethyst_gpu_g3c_guard;
    const unsigned n = g.stores;
    if (gGrDown || !ag3_allow(&g, 4, at, v)) return 1;               // never reaches the bus
    gStoreLog[n] = {4, static_cast<uint32_t>(at), v};
    return gBaseIo.write32(gBaseIo.cookie, at, v);
}
int g3cWrite64(void *, size_t at, uint64_t v) {
    struct ag3_guard &g = amethyst_gpu_g3c_guard;
    const unsigned n = g.stores;
    if (gGrDown || !ag3_allow(&g, 8, at, v)) return 1;
    gStoreLog[n] = {8, static_cast<uint32_t>(at), v};
    return gBaseIo.write64(gBaseIo.cookie, at, v);
}
IOMemoryMap *gSmmuFull;   // the whole SMMU window; kept for the rest of the boot once the context exists (the context bank points at kernel tables)
constexpr const char *kStep[] = {"-", "allocate", "prepare", "program", "attach", "vm attach", "map", "ready"};
void g3cProgress(uint32_t step) {IOLog("AMETHYST GPU-CX: g3c step %u %s\n", step, step < 8 ? kStep[step] : "?");}   // before each step: a hang names it

NativeAdrenoGmuContext *gContext;   // the context g3cContext built; lives for the rest of the boot
// The five payloads of OUR context, by the rule of the kit's NativeAdrenoGmuContextPayloads. That function only knows a context built by the kit's own
// board entry, which binds its own adapter (no G3c guard) and which this probe therefore never calls: it would always answer "not ready" here.
IOReturn g3cPayloads(NativeAdrenoGmuPayload out[5]) {
    for (unsigned i = 0; i < 5; ++i) out[i] = {};
    if (!gContext || !gContext->ready()) return kIOReturnNotReady;
    NativeAdrenoGmuAllocator &gmu = gContext->allocator();
    const NativeAdrenoGmuMemoryLayout &layout = gmu.layout();
    const NativeAdrenoMemory *objects[5] = {&gmu.icache(), &gmu.dummy(), &gmu.debug(), &gmu.log(), &gmu.hfi()};
    const uint64_t iovas[5] = {layout.icache_iova, layout.dummy_iova, layout.debug_iova, layout.log_iova, layout.hfi_iova};
    for (unsigned i = 0; i < 5; ++i) {
        const NativeAdrenoMemory *m = objects[i];
        if (m->spanCount() != 1 || m->spans()[0].bytes != m->bytes()) return kIOReturnUnsupported;
        out[i] = {m->spans()[0].physical, m->bytes(), iovas[i]};
    }
    return kIOReturnSuccess;
}

// Returns the verdict. Called only when the survey and the pool test gave verdict 1.
int g3cContext(const agc_result &r, const agc_pool &pool) {
    const unsigned gate = ag3_gate(&r, &pool);
    if (gate) {AGV("AMETHYST GPU-CX: g3c skipped: %s (%u), nothing written\n", ag3_gate_text(gate), gate); return -14;}
    IOLog("AMETHYST GPU-CX: g3c bank %u asid %u slot %u sid %u, mapping the SMMU 0x%llx + 0x%x\n", AG3_BANK, AG3_ASID, AG3_SLOT, AG3_SID,
          static_cast<unsigned long long>(AGC_SMMU_PHYS), AG3_WINDOW);
    IODeviceMemory *memory = IODeviceMemory::withRange(AGC_SMMU_PHYS, AG3_WINDOW);
    if (memory) {gSmmuFull = memory->map(kIOMapAnywhere | kIOMapInhibitCache); memory->release();}
    if (!gSmmuFull || !gSmmuFull->getVirtualAddress() || gSmmuFull->getLength() < AG3_WINDOW) {
        AGV("AMETHYST GPU-CX: g3c SMMU map failed\n");
        if (gSmmuFull) {gSmmuFull->release(); gSmmuFull = nullptr;}
        return -15;
    }
    volatile uint8_t *va = reinterpret_cast<volatile uint8_t *>(gSmmuFull->getVirtualAddress());
    gMmio = {reinterpret_cast<volatile unsigned char *>(va), AG3_WINDOW};
    if (ArmSmmu4KBindMmio(&gMmio, &gBaseIo) != ArmSmmu4KSuccess) {AGV("AMETHYST GPU-CX: g3c bind failed\n"); return -15;}
    gGuardIo = gBaseIo;
    gGuardIo.cookie = nullptr;
    gGuardIo.read32 = g3cRead32; gGuardIo.read64 = g3cRead64; gGuardIo.write32 = g3cWrite32; gGuardIo.write64 = g3cWrite64; gGuardIo.barrier = g3cBarrier;
    amethyst_gpu_g3c_guard = {};
    // Reads only: the global and the bank's fault status before anything is stored.
    IOLog("AMETHYST GPU-CX: g3c before gfsr=%08x fsr=%08x\n", AG_MMIO_READ32(va + 0x48),
          AG_MMIO_READ32(va + AG3_CB + 0x58));
    NativeAdrenoGmuContextReport g;
    NativeAdrenoGmuContext *context = new NativeAdrenoGmuContext;   // lives for the rest of the boot, as upstream's board_context
    if (!context) {IOLog("AMETHYST GPU-CX: g3c no memory\n"); return -16;}
    gContext = context;
    const IOReturn status = context->bringUp(&gGuardIo, AG3_BANK, AG3_ASID, AG3_SLOT, AG3_SID, g3cProgress, &g);
    IOLog("AMETHYST GPU-CX: g3c s%u %s st=%x k%u/%u id2=%x oas=%u p%uw%ur%ue%u r%uw%uv%u spans=%u mismatch=%03x\n", g.step, g.step < 8 ? kStep[g.step] : "?",
          static_cast<unsigned>(status), g.program_status, g.route_status, g.id2, g.output_bits, g.program_phase, g.program_writes,
          g.program_readback_valid, g.program_enabled, g.route_phase, g.route_writes, g.routes_verified, g.spans, g.mismatch);
    IOLog("AMETHYST GPU-CX: g3c ttbr0=%016llx sctlr=%08x cbar=%08x smr=%08x s2cr=%08x\n", static_cast<unsigned long long>(g.ttbr0), g.sctlr, g.cbar, g.smr, g.s2cr);
    if (g.mismatch) {
        const ArmSmmu4KContextImage &v = g.image;
        IOLog("AMETHYST GPU-CX: g3c readback cbar=%08x cba2r=%08x tcr=%08x tcr2=%08x mair=%08x/%08x ttbr1=%016llx sctlr=%08x\n", v.cbar, v.cba2r, v.tcr, v.tcr2,
              v.mair0, v.mair1, static_cast<unsigned long long>(v.ttbr1), v.sctlr);
    }
    const uint32_t gfsr = AG_MMIO_READ32(va + 0x48);
    const uint32_t fsr = AG_MMIO_READ32(va + AG3_CB + 0x58);
    IOLog("AMETHYST GPU-CX: g3c after gfsr=%08x fsr=%08x\n", gfsr, fsr);   // fsr is logged, not judged (V38 read 0x400 here)
    const ag3_guard &gd = amethyst_gpu_g3c_guard;
    AGV("AMETHYST GPU-CX: g3c guard stores=%u prefix=%u/%u refused=%u recovering=%u tlbi=%u sync=%u ttbr0=%016llx\n", gd.stores, gd.next, AG3_PREFIX, gd.refused,
          gd.recovering, gd.tlbi, gd.sync, static_cast<unsigned long long>(gd.ttbr0));
    if (gd.refused)
        AGV("AMETHYST GPU-CX: g3c REFUSED first: %u-bit store at %05x value %016llx\n", gd.first_refused_bytes * 8, gd.first_refused_offset,
              static_cast<unsigned long long>(gd.first_refused_value));
    for (unsigned i = 0; i < gd.stores; ++i)   // every store that reached the bus, in order
        AGD("AMETHYST GPU-CX: g3c store %u: %u-bit %05x = %016llx\n", i + 1, gStoreLog[i].bytes * 8, gStoreLog[i].offset, static_cast<unsigned long long>(gStoreLog[i].value));
    if (status == kIOReturnSuccess) {
        NativeAdrenoGmuAllocator &a = context->allocator();
        const NativeAdrenoGmuMemoryLayout &l = a.layout();
        const NativeAdrenoMemory *objects[5] = {&a.icache(), &a.dummy(), &a.debug(), &a.log(), &a.hfi()};
        const uint64_t iovas[5] = {l.icache_iova, l.dummy_iova, l.debug_iova, l.log_iova, l.hfi_iova};
        for (unsigned i = 0; i < 5; ++i)
            AGD("AMETHYST GPU-CX: g3c payload %u iova %llx phys %llx bytes %llx spans %u\n", i, static_cast<unsigned long long>(iovas[i]),
                  objects[i]->spanCount() ? static_cast<unsigned long long>(objects[i]->spans()[0].physical) : 0ULL,
                  static_cast<unsigned long long>(objects[i]->bytes()), static_cast<unsigned>(objects[i]->spanCount()));
    }
    return ag3_verdict(&gd, static_cast<int>(status), g.step, g.routes_verified, g.mismatch, gfsr);
}

// ---- G4a: READ ONLY. The clock snapshot of GpuPowerBoard.h (gpb_read_gmu_clocks, asteroids' gmuPrerequisites) and the AOP command DB. ----
void g4aLogClocks(const char *tag, const gpb_gmu_clocks &k, int io_error) {
    IOLog("AMETHYST GPU-CX: %s pll0 mode=%08x op=%x st=%08x l=%08x a=%08x user=%08x io=%d\n", tag, k.pll0_mode, k.pll0_opmode, k.pll0_status, k.pll0_l,
          k.pll0_alpha, k.pll0_user, io_error);
    IOLog("AMETHYST GPU-CX: %s rcg gmu=%08x/%08x hub=%08x/%08x div=%08x ff=%08x/%08x\n", tag, k.gmu_cmd, k.gmu_cfg, k.hub_cmd, k.hub_cfg, k.hub_div, k.ff_cmd,
          k.ff_cfg);
    IOLog("AMETHYST GPU-CX: %s br gmu=%08x cxo=%08x ahb=%08x hubcx=%08x hubaon=%08x memnoc=%08x\n", tag, k.branch[0], k.branch[1], k.branch[2], k.branch[3],
          k.branch[4], k.branch[5]);
    IOLog("AMETHYST GPU-CX: %s aon %u%u%u%u%u%u%u gcc axi=%08x mem=%08x vote=%08x\n", tag, gpb_branch_digit(k.critical[0]), gpb_branch_digit(k.critical[1]),
          gpb_branch_digit(k.critical[2]), gpb_branch_digit(k.critical[3]), gpb_branch_digit(k.critical[4]), gpb_branch_digit(k.critical[5]),
          gpb_branch_digit(k.critical[6]), k.axi, k.memnoc, k.gpll0_vote);
}
alignas(8) uint8_t gCmdDb[SHENG_GMU_COMMAND_DB_BYTES];
ShengGmuVoteInputs gVoteInputs;
AdrenoHfiStartupConfig gStartup;
constexpr const char *kDbStatus[] = {"ok", "argument", "version", "corrupt", "duplicate", "missing"};
int g4aSurvey(const agc_result &r) {
    IOLog("AMETHYST GPU-CX: g4a read-only survey (no store): GMU clock tree, then the AOP command DB 0x%llx + 0x%x\n",
          static_cast<unsigned long long>(SHENG_GMU_COMMAND_DB_BASE), SHENG_GMU_COMMAND_DB_BYTES);
    // The snapshot's Io: reads go to the three mapped windows (GCC GPU page, GCC vote page, GPUCC: the same window numbers as GpuPowerBoard.h);
    // the write callback refuses everything.
    gpb_io io{nullptr, rd, ag4a_refuse_write, nullptr, nullptr};
    gpb_result scratch;
    __builtin_memset(&scratch, 0, sizeof scratch);
    scratch.cc = GPB_DONE;                       // G2/G3 already read GPUCC with the interface clock on
    scratch.cfg_ahb_after = r.pre[0];            // gcc_gpu_cfg_ahb_clk, as read at the top of this stage
    gpb_gmu_clocks &k = amethyst_gpu_g4a_clocks;
    gpb_read_gmu_clocks(&io, &scratch, &k);
    if (k.done) g4aLogClocks("g4a clk", k, scratch.io_error);
    else AGV("AMETHYST GPU-CX: g4a clk skipped (GPUCC not read) io=%d\n", scratch.io_error);
    ag4a_db &d = amethyst_gpu_g4a_db;
    d = {};
    int mapped = 0;
    IODeviceMemory *memory = IODeviceMemory::withRange(SHENG_GMU_COMMAND_DB_BASE, SHENG_GMU_COMMAND_DB_BYTES);
    IOMemoryMap *map = nullptr;
    if (memory) {map = memory->map(kIOMapAnywhere | kIOMapInhibitCache | kIOMapReadOnly); memory->release();}
    if (map && map->getVirtualAddress() && map->getLength() >= SHENG_GMU_COMMAND_DB_BYTES) {
        const volatile uint32_t *db = reinterpret_cast<const volatile uint32_t *>(map->getVirtualAddress());
        for (uint32_t i = 0; i < SHENG_GMU_COMMAND_DB_BYTES / 4; ++i) {const uint32_t w = db[i]; __builtin_memcpy(gCmdDb + 4 * i, &w, 4);}
        mapped = 1;
    }
    if (map) map->release();
    if (!mapped) {
        AGV("AMETHYST GPU-CX: g4a cmddb map failed\n");
        return ag4a_verdict(&k, scratch.io_error, 0, &d);
    }
    __builtin_memcpy(&d.version, gCmdDb, 4);
    __builtin_memcpy(&d.magic, gCmdDb + 4, 4);
    gVoteInputs = {};
    gVoteInputs.chip_id = 0x44010000u;           // A810; sku_present 0: the bin listing 0 (KGSL's rule)
    d.parse = ShengGmuCommandDbInputs(gCmdDb, SHENG_GMU_COMMAND_DB_BYTES, d.version, &gVoteInputs);
    d.build = ~0u;
    if (d.parse == ShengGmuDbSuccess) d.build = ShengGmuBuildStartup(&gVoteInputs, &gStartup);
    d.gfx = unsigned(gVoteInputs.gfx.bytes); d.cx = unsigned(gVoteInputs.cx.bytes); d.mx = unsigned(gVoteInputs.mx.bytes);
    d.sh0 = unsigned(gVoteInputs.sh0.aux.bytes); d.mc0 = unsigned(gVoteInputs.mc0.aux.bytes); d.acv = unsigned(gVoteInputs.acv.aux.bytes);
    d.cn0 = gVoteInputs.cn0_address;
    IOLog("AMETHYST GPU-CX: g4a cmddb v=%x magic=%08x parse=%u %s build=%d gmxc=%u aux gfx=%u cx=%u mx=%u sh0=%u mc0=%u acv=%u cn0=%x\n", d.version, d.magic,
          d.parse, d.parse < 6 ? kDbStatus[d.parse] : "?", static_cast<int>(d.build), gVoteInputs.gmxc_present, d.gfx, d.cx, d.mx, d.sh0, d.mc0, d.acv, d.cn0);
    if (d.parse != ShengGmuDbSuccess) {
        for (unsigned i = 0; i < 8; ++i) {   // the slave table (cmd_db_header.header[i], 16 bytes from offset 8: le16 slv_id, ..., le16 cnt at +6)
            uint16_t id, cnt;
            __builtin_memcpy(&id, gCmdDb + 8 + 16 * i, 2);
            __builtin_memcpy(&cnt, gCmdDb + 8 + 16 * i + 6, 2);
            if (!id) break;
            AGD("AMETHYST GPU-CX: g4a cmddb slave %u id=%x cnt=%u\n", i, id, cnt);
        }
    } else if (!d.build) {
        const AdrenoHfiStartupConfig &c = gStartup;
        d.gpu_count = c.gpu_count; d.gmu_count = c.gmu_count; d.bw_count = c.bandwidth_count;
        for (unsigned i = 0; i < c.gpu_count && i < 16; ++i) {d.gpu_hz[i] = c.gpu[i].hz; d.gpu_vote[i] = c.gpu[i].vote;}
        for (unsigned i = 0; i < c.gmu_count && i < 4; ++i) {d.gmu_hz[i] = c.gmu[i].hz; d.gmu_vote[i] = c.gmu[i].vote;}
        IOLog("AMETHYST GPU-CX: g4a hfi table=%u gpu=%u gmu=%u bw=%u cnoc=%u ddr=%u ifpc=%u\n", c.table_format, c.gpu_count, c.gmu_count, c.bandwidth_count,
              c.cnoc_count, c.ddr_count, c.enable_ifpc);
        for (unsigned i = 0; i < c.gpu_count && i < 16; ++i)
            AGD("AMETHYST GPU-CX: g4a hfi gpu%u %lluk vote=%08x dep=%08x\n", i, static_cast<unsigned long long>(c.gpu[i].hz / 1000), c.gpu[i].vote,
                  c.gpu_dependency[i]);
        for (unsigned i = 0; i < c.gmu_count && i < 4; ++i)
            AGD("AMETHYST GPU-CX: g4a hfi gmu%u %lluk vote=%08x\n", i, static_cast<unsigned long long>(c.gmu[i].hz / 1000), c.gmu[i].vote);
    }
    const unsigned mask = ag4a_v39_mask(&k, &d);
    amethyst_gpu_g4a_mask = mask;
    IOLog("AMETHYST GPU-CX: g4a v39 match=%04x of %04x (missing:", mask, AG4A_M_ALL);
    for (unsigned b = 0; b < 13; ++b) if (!(mask & (1u << b))) IOLog(" %s", ag4a_mask_names[b]);
    IOLog(")\n");
    return ag4a_verdict(&k, scratch.io_error, mapped, &d);
}

// ---- G4b: the GMU clock bring-up (gpb_gmu_clocks_on), every store behind ag4b_allow. The two callbacks are noinline: exactly one device store site. ----
struct {unsigned window; uint32_t offset, value;} gStoreLog4b[AG4B_MAX_STORES];
__attribute__((noinline)) int g4bRead(void *, unsigned w, uint32_t off, uint32_t *out) {
    if (w > 2 || !gVa[w] || (off & 3) || off > kBytes[w] - 4) return -1;
    const uint32_t v = AG_MMIO_READ32(gVa[w] + off);
    ag4b_note_read(&amethyst_gpu_g4b_guard, w, off, v);
    *out = v;
    return 0;
}
__attribute__((noinline)) int g4bWrite(void *, unsigned w, uint32_t off, uint32_t value) {
    ag4b_guard &g = amethyst_gpu_g4b_guard;
    const unsigned n = g.stores;
    if (w > 2 || !gVa[w] || !ag4b_allow(&g, w, off, value)) return -1;   // never reaches the register
    gStoreLog4b[n] = {w, off, value};
    AG_MMIO_WRITE32(gVa[w] + off, value);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
int g4bClocks(const agc_result &r) {
    IOLog("AMETHYST GPU-CX: g4b gmu clocks on: GPLL0 vote, critical branches, PLL0 700 MHz, hub 200 MHz, gmu 350 MHz, gpu_cc_ahb (GCC vote word + GPUCC stores only, behind the guard)\n");
    amethyst_gpu_g4b_guard = {};
    gpb_io io{nullptr, g4bRead, g4bWrite, nullptr, delayUs};
    gpb_result scratch;
    __builtin_memset(&scratch, 0, sizeof scratch);
    scratch.cc = GPB_DONE;
    scratch.cfg_ahb_after = r.pre[0];
    scratch.cx_gdscr = r.cx_after;               // G2's read-backs: CX power on (f8228800) and the hw-ctrl status (80000202)
    scratch.cx_hwctrl = r.hw_after;
    gpb_gmu_clock_on &o = amethyst_gpu_g4b_on;
    gpb_gmu_clocks_on(&io, &scratch, &amethyst_gpu_g4a_clocks, &o);
    static const char *const kFail[] = {"ok", "refused", "timeout", "io"};
    const ag4b_guard &g = amethyst_gpu_g4b_guard;
    IOLog("AMETHYST GPU-CX: g4b clk on step=%u %s writes=%u running=%u lock=%u hub=%u/%u gmu=%u/%u\n", o.step, o.failed < 4 ? kFail[o.failed] : "?", o.writes,
          o.pll_was_running, o.lock_polls, o.hub_root_polls, o.hub_polls, o.gmu_root_polls, o.gmu_polls);
    IOLog("AMETHYST GPU-CX: g4b clk on vote=%08x pll0=%08x/%x/%08x hub=%08x/%08x gmu=%08x/%08x ahb=%08x\n", o.vote, o.pll0_mode, o.pll0_opmode, o.pll0_user,
          o.hub_cmd, o.hub_cfg, o.gmu_cmd, o.gmu_cfg, o.ahb);
    AGV("AMETHYST GPU-CX: g4b guard stores=%u next=%u/%u refused=%u\n", g.stores, g.next, AG4B_ENTRIES, g.refused);
    if (g.refused)
        AGV("AMETHYST GPU-CX: g4b REFUSED first: window %u offset %05x value %08x\n", g.first_refused_window, g.first_refused_offset, g.first_refused_value);
    for (unsigned i = 0; i < g.stores; ++i)
        AGD("AMETHYST GPU-CX: g4b store %u: %s %04x = %08x\n", i + 1, gStoreLog4b[i].window == 1 ? "gcc-vote" : "gpucc", gStoreLog4b[i].offset, gStoreLog4b[i].value);
    gpb_gmu_clocks after;
    gpb_read_gmu_clocks(&io, &scratch, &after);
    if (after.done) g4aLogClocks("g4b clk after", after, scratch.io_error);
    return ag4b_verdict(&g, &o);
}

// ---- G4c: READ ONLY. GPUCC diagnostics, the GMU clock gate, then (only if the gate passes) the GMU and RSCC windows. No store: the Io's write callback refuses. ----
uintptr_t gVaGmu, gVaRscc;
int g4cRead(void *, unsigned w, uint32_t off, uint32_t *out) {
    if (w == GPB_WIN_GMU) {
        if (!gVaGmu || (off & 3) || off > GPB_GMU_SIZE - 4) return -1;
        *out = AG_MMIO_READ32(gVaGmu + off);
        return 0;
    }
    if (w == GPB_WIN_RSCC) {
        if (!gVaRscc || (off & 3) || off > GPB_RSCC_SIZE - 4) return -1;
        *out = AG_MMIO_READ32(gVaRscc + off);
        return 0;
    }
    return rd(nullptr, w, off, out);
}
void g4cStage(void *, unsigned w) {   // before each window's first read: a hang names it
    IOLog("AMETHYST GPU-CX: g4c reading %s (0x%llx)\n", w == GPB_WIN_GMU ? "GMU" : "RSCC", static_cast<unsigned long long>(w == GPB_WIN_GMU ? GPB_GMU_BASE : GPB_RSCC_BASE));
}
void g4cDiag() {
    uint32_t v[AG4C_DIAG];
    for (unsigned i = 0; i < AG4C_DIAG; ++i) if (rd(nullptr, 2, ag4c_diag[i], &v[i])) v[i] = 0xdeadbeefu;
    for (unsigned i = 0; i < AG4C_DIAG; i += 4)
        AGD("AMETHYST GPU-CX: g4c diag %04x=%08x %04x=%08x %04x=%08x %04x=%08x\n", ag4c_diag[i], v[i], i + 1 < AG4C_DIAG ? ag4c_diag[i + 1] : 0, i + 1 < AG4C_DIAG ? v[i + 1] : 0,
              i + 2 < AG4C_DIAG ? ag4c_diag[i + 2] : 0, i + 2 < AG4C_DIAG ? v[i + 2] : 0, i + 3 < AG4C_DIAG ? ag4c_diag[i + 3] : 0, i + 3 < AG4C_DIAG ? v[i + 3] : 0);
    static const unsigned us[3] = {0, 1000, 10000};
    unsigned done = 0;
    for (unsigned t = 0; t < 3; ++t) {
        IODelay(us[t] - done); done = us[t];
        uint32_t a = 0, b = 0, c = 0;
        rd(nullptr, 2, ag4c_watch[0], &a); rd(nullptr, 2, ag4c_watch[1], &b); rd(nullptr, 2, ag4c_watch[2], &c);
        AGD("AMETHYST GPU-CX: g4c diag watch +%uus 9008=%08x 9010=%08x 90bc=%08x\n", us[t], a, b, c);
    }
}
int g4cState(const agc_result &) {
    IOLog("AMETHYST GPU-CX: g4c read-only: GPUCC diagnostics, the GMU clock gate, then (only if every GMU clock reads ON) the GMU and RSCC windows\n");
    g4cDiag();
    gpb_io io{nullptr, g4cRead, ag4a_refuse_write, g4cStage, delayUs};
    uint32_t v[AG4C_CLOCKS];
    const int offmask = ag4c_gate(&io, v);
    IOLog("AMETHYST GPU-CX: g4c gate rule: gmu/cxo/hubcx/gcc-memnoc/gcc-axi need enable + CLK_OFF clear; ahb needs CLK_OFF clear only\n");
    IOLog("AMETHYST GPU-CX: g4c gate gmu=%08x ahb=%08x cxo=%08x hubcx=%08x gcc-memnoc=%08x gcc-axi=%08x offmask=%d\n", v[0], v[1], v[2], v[3], v[4], v[5], offmask);
    gpb_gmu_state gs;
    __builtin_memset(&gs, 0, sizeof gs);
    if (offmask) {
        AGV("AMETHYST GPU-CX: g4c %s: the GMU and RSCC windows are NOT mapped and NOT touched\n",
              offmask < 0 ? "a clock read failed" : "a GMU clock fails the gate (ahb: CLK_OFF set; the others: off or 0) (mask bits: 0 gmu, 1 ahb, 2 cxo, 3 hubcx, 4 gcc-memnoc, 5 gcc-axi)");
        return ag4c_verdict(offmask, 0, &gs);
    }
    IOMemoryMap *map[2] = {nullptr, nullptr};
    const uint64_t phys[2] = {GPB_GMU_BASE, GPB_RSCC_BASE};
    const uint64_t bytes[2] = {GPB_GMU_SIZE, GPB_RSCC_SIZE};
    int mapped = 1;
    for (unsigned i = 0; i < 2; ++i) {
        IODeviceMemory *memory = IODeviceMemory::withRange(phys[i], bytes[i]);
        if (memory) {map[i] = memory->map(kIOMapAnywhere | kIOMapInhibitCache); memory->release();}
        if (!map[i] || !map[i]->getVirtualAddress() || map[i]->getLength() < bytes[i]) mapped = 0;
    }
    if (mapped) {
        gVaGmu = static_cast<uintptr_t>(map[0]->getVirtualAddress());
        gVaRscc = static_cast<uintptr_t>(map[1]->getVirtualAddress());
        gpb_result scratch;
        __builtin_memset(&scratch, 0, sizeof scratch);
        gpb_read_gmu_state(&io, &scratch, 1, &gs);
        if (scratch.io_error) gs.io_error = 1;
        const uint32_t *w = gs.v;
        IOLog("AMETHYST GPU-CX: g4c gmu gate=%s reset=%08x hfi=%08x ao=%08x cm3=%08x rscc=%08x io=%d\n", gpb_gmu_state_text(gs.gate), w[0], w[1], w[2], w[3], gs.rscc_busy, gs.io_error);
        IOLog("AMETHYST GPU-CX: g4c gmu init=%08x boot=%08x cfg=%08x gen8=%08x gen9=%08x gen10=%08x fence=%08x\n", w[4], w[5], w[6], w[7], w[8], w[9], w[10]);
        IOLog("AMETHYST GPU-CX: g4c gmu itcm0=%08x dtcm_ver=%08x ao=%08x:%08x then %08x (+%u)\n", w[11], w[12], w[14], w[13], w[15], w[15] - w[13]);
    } else {
        AGV("AMETHYST GPU-CX: g4c gmu/rscc map failed gmu=%d rscc=%d\n", map[0] != nullptr, map[1] != nullptr);
    }
    gVaGmu = gVaRscc = 0;
    for (unsigned i = 0; i < 2; ++i) if (map[i]) map[i]->release();
    return ag4c_verdict(0, mapped, &gs);
}

// ---- G4d: ShengGmuLoadAndStartHfi behind ag4d_allow. The three callbacks are noinline: exactly one device store site (g4dWrite). ----
uintptr_t gG4dVa[4];   // window 0 GMU, 1 RSCC (read only), 3 GPU block; 2 (PDC) and 4 (CX_MISC) are never mapped
const uint32_t kG4dBytes[4] = {0x68000u, 0x10000u, 0u, 0x40000u};
const uint64_t kG4dPhys[4] = {0x3d37000ull, 0x3d50000ull, 0ull, 0x3d00000ull};
struct {unsigned window; uint32_t offset, value;} gStoreLog4d[AG4D_MAX_STORES];
__attribute__((noinline)) int g4dRead(void *, unsigned w, size_t off, uint32_t *out) {
    if (gGrDown || w > 3 || w == 2 || !gG4dVa[w] || (off & 3) || off > kG4dBytes[w] - 4u || !ag4d_read_allowed(&amethyst_gpu_g4d_guard, w, static_cast<uint32_t>(off))) return 1;
    *out = AG_MMIO_READ32(gG4dVa[w] + off);
    return 0;
}
__attribute__((noinline)) int g4dWrite(void *, unsigned w, size_t off, uint32_t value) {
    ag4d_guard &g = amethyst_gpu_g4d_guard;
    const unsigned n = g.stores;
    if (gGrDown || w > 3 || w == 2 || !gG4dVa[w] || (off & 3) || off > kG4dBytes[w] - 4u || !ag4d_allow(&g, w, static_cast<uint32_t>(off), value)) return 1;   // never reaches the bus
    gStoreLog4d[n] = {w, static_cast<uint32_t>(off), value};
    if (n == 0) IOLog("AMETHYST GPU-CX: g4d first store (FALNEXT_INTF)\n");
    if (n == AG4D_HEAD) IOLog("AMETHYST GPU-CX: g4d TCM payload: %u words\n", g.tcm_count);
    if (n == AG4D_HEAD + g.tcm_count) IOLog("AMETHYST GPU-CX: g4d TCM payload stored, configuration next\n");
    if (w == 0 && off == AG4D_SYSRESET && value == 0) IOLog("AMETHYST GPU-CX: g4d RELEASING the GMU core (CM3_SYSRESET = 0) now\n");   // a hang after this names the release
    AG_MMIO_WRITE32(gG4dVa[w] + off, value);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
__attribute__((noinline)) int g4dBarrier(void *) {__asm__ volatile("dsb sy" ::: "memory"); return 0;}
int g4dSha(void *, const void *bytes, size_t length, uint8_t digest[32]) {NativeAdrenoSha256::hash(static_cast<const uint8_t *>(bytes), length, digest); return 0;}
int g4dNow(void *, uint64_t *out) {uint64_t ns = 0; absolutetime_to_nanoseconds(mach_absolute_time(), &ns); *out = ns / 1000; return 0;}
int g4dWait(void *, unsigned us) {IODelay(us); return 0;}
constexpr const char *kShengStatus[] = {"ok", "argument", "firmware", "busy", "io", "state-mismatch", "timeout", "clock", "poisoned", "fault", "protocol"};
IOMemoryMap *gG4dMap[4];       // kept for the rest of the boot (the GMU context and the payloads keep being used by the hardware)
IOMemoryMap *gG4dPayload[5];
ShengGmuDevice gG4dDevice;
ShengGmuConfig gG4dConfig;
AdrenoFirmwareBlock gG4dBlocks[32];

// Payloads, the G4d guard, the windows, the payload maps and the ShengGmu config and device, for modes 9 and 10. 0, or the verdict (nothing written).
int g4Prepare(const char *tag, int (*write32)(void *, unsigned, size_t, uint32_t)) {
    NativeAdrenoGmuPayload payloads[5];
    if (g3cPayloads(payloads) != kIOReturnSuccess) {AGV("AMETHYST GPU-CX: %s payloads not ready (GMU context), nothing written\n", tag); return -30;}
    const AdrenoFirmwareRegion regions[] = {{0, 0x4000, 1}, {0x4000, 0xffc000, 2}, {0x10004000, 0x4000, 3}};
    size_t count = 0;
    if (AdrenoFirmwarePlanGmu(sheng_gmu_firmware, sizeof sheng_gmu_firmware, regions, 3, gG4dBlocks, 32, &count) != AdrenoFirmwareSuccess || count != SHENG_GMU_FIRMWARE_BLOCKS) {
        AGV("AMETHYST GPU-CX: %s firmware block plan refused, nothing written\n", tag);
        return -30;
    }
    ag4d_guard &g = amethyst_gpu_g4d_guard;
    const int ok = ag4d_init(&g, sheng_gmu_firmware, sizeof sheng_gmu_firmware, gG4dBlocks, count, static_cast<uint32_t>(payloads[4].iova), static_cast<uint32_t>(payloads[3].iova));
    IOLog("AMETHYST GPU-CX: %s guard init=%d tcm=%u hfi iova=%x log iova=%x plan=%u\n", tag, ok, g.tcm_count, g.hfi_iova, g.log_iova, AG4D_PLAN_TOTAL);
    if (!ok) return -30;
    // Windows: GMU, RSCC (read only) and the GPU block, uncached device maps (mapping is not an access); CX_MISC and PDC are never mapped.
    for (unsigned w = 0; w < 4; ++w) {
        if (w == 2) continue;
        IODeviceMemory *memory = IODeviceMemory::withRange(kG4dPhys[w], kG4dBytes[w]);
        if (memory) {gG4dMap[w] = memory->map(kIOMapAnywhere | kIOMapInhibitCache); memory->release();}
        if (!gG4dMap[w] || !gG4dMap[w]->getVirtualAddress() || gG4dMap[w]->getLength() < kG4dBytes[w]) {AGV("AMETHYST GPU-CX: %s map of window %u failed, nothing written\n", tag, w); return -31;}
        gG4dVa[w] = static_cast<uintptr_t>(gG4dMap[w]->getVirtualAddress());
    }
    // The payloads, Normal non-cacheable (write-combined like the pool test's map).
    ShengGmuMemory *memory[5] = {&gG4dConfig.icache, &gG4dConfig.dummy, &gG4dConfig.debug, &gG4dConfig.log, &gG4dConfig.hfi};
    for (unsigned i = 0; i < 5; ++i) {
        IODeviceMemory *range = IODeviceMemory::withRange(payloads[i].physical, payloads[i].bytes);
        if (range) {gG4dPayload[i] = range->map(kIOMapAnywhere | kIOMapWriteCombineCache); range->release();}
        if (!gG4dPayload[i] || !gG4dPayload[i]->getVirtualAddress() || gG4dPayload[i]->getLength() < payloads[i].bytes) {AGV("AMETHYST GPU-CX: %s payload %u map failed, nothing written\n", tag, i); return -31;}
        *memory[i] = {reinterpret_cast<volatile uint32_t *>(gG4dPayload[i]->getVirtualAddress()), static_cast<size_t>(payloads[i].bytes), payloads[i].iova};
    }
    gG4dConfig.chip_id = SHENG_GMU_CHIP_ID;
    gG4dConfig.firmware = sheng_gmu_firmware;
    gG4dConfig.firmware_bytes = sizeof sheng_gmu_firmware;
    gG4dConfig.poll_budget = 100;   // ShengGmu's poll: 100 us apart and at most 10 ms in all
    ShengGmuDevice &d = gG4dDevice;
    d = {};
    d.io.cookie = nullptr; d.io.read32 = g4dRead; d.io.write32 = write32; d.io.barrier = g4dBarrier;
    for (unsigned w = 0; w < ShengGmuWindows; ++w) d.io.bytes[w] = sheng_gmu_window_bytes[w];
    d.services = {nullptr, g4dSha, g4dNow, g4dWait};
    return 0;
}
int g4dLoad(const agc_result &) {
    IOLog("AMETHYST GPU-CX: g4d firmware load to HFI ready: ShengGmuLoadAndStartHfi behind the guard (%u plan stores, one CM3 release, no doorbell)\n", AG4D_PLAN_TOTAL);
    const int prepared = g4Prepare("g4d", g4dWrite);
    if (prepared) return prepared;
    ag4d_guard &g = amethyst_gpu_g4d_guard;
    ShengGmuDevice &d = gG4dDevice;
    IOLog("AMETHYST GPU-CX: g4d loading %u bytes of firmware, hfi@%llx log@%llx\n", static_cast<unsigned>(sizeof sheng_gmu_firmware), static_cast<unsigned long long>(gG4dConfig.hfi.iova),
          static_cast<unsigned long long>(gG4dConfig.log.iova));
    ShengGmuResult &l = amethyst_gpu_g4d_result;
    const ShengGmuStatus status = ShengGmuLoadAndStartHfi(&d, &gG4dConfig, &l);
    IOLog("AMETHYST GPU-CX: g4d load %s phase=%u hash=%u reset_ok=%u fw_ready=%u hfi_ready=%u init=%08x hfi=%08x\n", status < 11 ? kShengStatus[status] : "?", l.phase,
          l.complete_hash_verified, l.reset_verified, l.firmware_ready_observed, l.hfi_ready_observed, l.firmware_init_result, l.hfi_status);
    IOLog("AMETHYST GPU-CX: g4d load writes=%u reads=%u polls=%u ao=%08x cm3=%08x\n", l.write_attempts, l.read_attempts, l.poll_reads, l.ao_fault_status, l.cm3_fault_status);
    // The stage's own last store (owner decision): assert CM3 reset again after a PASS, read it back.
    unsigned reassert = 0;
    uint32_t after[5] = {};
    if (status == ShengGmuSuccess) {
        uint32_t rb = 0;
        if (!g4dWrite(nullptr, 0, AG4D_SYSRESET, 1) && !g4dBarrier(nullptr) && !g4dRead(nullptr, 0, AG4D_SYSRESET, &rb) && rb == 1) reassert = 1;
        IOLog("AMETHYST GPU-CX: g4d reassert CM3 reset: readback=%08x verified=%u\n", rb, reassert);
    }
    // The GMU's view afterwards (reads): reset, FW_INIT_RESULT, HFI status, AO fault status, the AO counter twice.
    static const uint32_t regs[5] = {GPB_GMU_CM3_SYSRESET, GPB_GMU_CM3_FW_INIT_RESULT, GPB_GMU_HFI_CTRL_STATUS, GPB_GMU_AO_HOST_INTERRUPT_STATUS, GPB_GMU_AO_COUNTER_L};
    for (unsigned i = 0; i < 5; ++i) if (g4dRead(nullptr, 0, regs[i], &after[i])) after[i] = 0xdeadbeefu;
    IOLog("AMETHYST GPU-CX: g4d after reset=%08x init=%08x hfi=%08x ao=%08x cnt=%08x log %08x %08x %08x %08x\n", after[0], after[1], after[2], after[3], after[4],
          gG4dConfig.log.cpu ? gG4dConfig.log.cpu[0] : 0u, gG4dConfig.log.cpu ? gG4dConfig.log.cpu[1] : 0u, gG4dConfig.log.cpu ? gG4dConfig.log.cpu[2] : 0u,
          gG4dConfig.log.cpu ? gG4dConfig.log.cpu[3] : 0u);
    AGV("AMETHYST GPU-CX: g4d guard stores=%u next=%u/%u refused=%u extra_reset=%u released=%u post_pass=%u reads_refused=%u\n", g.stores, g.next, AG4D_PLAN_TOTAL, g.refused, g.extra_reset,
          g.released, g.post_pass, g.reads_refused);
    if (g.refused)
        AGV("AMETHYST GPU-CX: g4d REFUSED first: window %u offset %05x value %08x\n", g.first_refused_window, g.first_refused_offset, g.first_refused_value);
    unsigned itcm = 0, dtcm = 0, sum = 0, first = 0, last = 0;
    for (unsigned i = 0; i < g.stores; ++i) {   // every store that reached the bus, in order; the TCM words are summarised
        const bool tcm = gStoreLog4d[i].window == 0 && gStoreLog4d[i].offset >= 0x36000u && gStoreLog4d[i].offset < 0x3e000u;
        if (tcm) {
            if (!itcm && !dtcm) first = gStoreLog4d[i].offset;
            last = gStoreLog4d[i].offset;
            if (gStoreLog4d[i].offset < 0x3a000u) ++itcm; else ++dtcm;
            sum += gStoreLog4d[i].value;
        } else {
            AGD("AMETHYST GPU-CX: g4d store %u: %s %05x = %08x\n", i + 1, gStoreLog4d[i].window == 3 ? "gpu" : "gmu", gStoreLog4d[i].offset, gStoreLog4d[i].value);
        }
    }
    IOLog("AMETHYST GPU-CX: g4d tcm stores itcm=%u dtcm=%u first=%05x last=%05x sum=%08x\n", itcm, dtcm, first, last, sum);
    const ag4d_result_view rv = {static_cast<unsigned>(status), l.phase, l.complete_hash_verified, l.reset_verified, l.firmware_ready_observed, l.hfi_ready_observed,
                                 l.firmware_init_result, l.hfi_status};
    return ag4d_verdict(&g, &rv, reassert);
}

// ---- G4e: ShengGmuColdStart (G4d's load + the four HFI commands) behind ag4e_allow. g4eWrite is its only device store. ----
struct {unsigned window; uint32_t offset, value;} gStoreLog4e[AG4E_STORES + 4];
unsigned gStores4e;
__attribute__((noinline)) int g4eWrite(void *, unsigned w, size_t off, uint32_t value) {
    ag4e_guard &g = amethyst_gpu_g4e_guard;
    if (w > 3 || w == 2 || !gG4dVa[w] || (off & 3) || off > kG4dBytes[w] - 4u || !ag4e_allow(&g, w, static_cast<uint32_t>(off), value)) return 1;   // never reaches the bus
    if (gStores4e < AG4E_STORES + 4) gStoreLog4e[gStores4e] = {w, static_cast<uint32_t>(off), value};
    // No log line once the release is out: a line costs milliseconds and every HFI command has 100 ms.
    if (gStores4e == 0) IOLog("AMETHYST GPU-CX: g4e first store (FALNEXT_INTF)\n");
    if (w == 0 && off == AG4D_SYSRESET && value == 0) IOLog("AMETHYST GPU-CX: g4e RELEASING the GMU core (CM3_SYSRESET = 0) now, then 4 HFI commands\n");
    ++gStores4e;
    AG_MMIO_WRITE32(gG4dVa[w] + off, value);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
void g4eLogWords(const char *tag, unsigned message, const uint32_t *p, unsigned n) {
    for (unsigned i = 0; i < n; i += 8)
        AGD("AMETHYST GPU-CX: %s %u %s w%03u: %08x %08x %08x %08x %08x %08x %08x %08x\n", tag, message + 1, ag4e_name[message], i, p[i], i + 1 < n ? p[i + 1] : 0,
              i + 2 < n ? p[i + 2] : 0, i + 3 < n ? p[i + 3] : 0, i + 4 < n ? p[i + 4] : 0, i + 5 < n ? p[i + 5] : 0, i + 6 < n ? p[i + 6] : 0, i + 7 < n ? p[i + 7] : 0);
}
uint32_t gEncoded[AG4E_RINGS][AG4E_MAX_WORDS];
int g4eColdStart(const agc_result &) {
    IOLog("AMETHYST GPU-CX: g4e cold start: ShengGmuColdStart behind the guard (%u plan stores, one CM3 release, %u doorbells, then the reset reassert)\n",
          AG4D_PLAN_TOTAL, AG4E_RINGS);
    // The four messages, encoded and checked BEFORE anything is written; their words are logged here, ahead of any hang.
    static const AdrenoHfiStartupStage kStage[AG4E_RINGS] = {AdrenoHfiStagePerformance, AdrenoHfiStageBandwidth, AdrenoHfiStageCoreStart, AdrenoHfiStageStart};
    for (unsigned n = 0; n < AG4E_RINGS; ++n) {
        uint32_t id = 0;
        size_t words = 0;
        const AdrenoHfiStartupStatus st = AdrenoHfiStartupEncode(&gStartup, kStage[n], &id, gEncoded[n], AG4E_MAX_WORDS, &words);
        const unsigned rule = st == AdrenoHfiStartupSuccess && id == ag4e_id[n] && words == ag4e_words[n] ? ag4e_check_message(n, gEncoded[n]) : 9999u;
        IOLog("AMETHYST GPU-CX: g4e message %u %s id=%u words=%u header=%08x check=%u\n", n + 1, ag4e_name[n], id, static_cast<unsigned>(words), ag4e_header(n), rule);
        if (st == AdrenoHfiStartupSuccess) g4eLogWords("g4e table", n, gEncoded[n], static_cast<unsigned>(words));
        if (rule) {AGV("AMETHYST GPU-CX: g4e message %u refused by the structure check, nothing written\n", n + 1); return -30;}
    }
    const int prepared = g4Prepare("g4e", g4eWrite);
    if (prepared) return prepared;
    ag4d_guard &load = amethyst_gpu_g4d_guard;
    ag4e_guard &g = amethyst_gpu_g4e_guard;
    ShengGmuDevice &d = gG4dDevice;
    ag4e_init(&g, &load, gG4dConfig.hfi.cpu, static_cast<uint32_t>(gG4dConfig.hfi.iova));
    const ShengGmuStartupLimits limits = {1000, 100, 100000, 1000000};   // 1000 polls 100 us apart and 100 ms per command, 1 s in all
    ShengGmuStartupResult &s = amethyst_gpu_g4e_result;
    const ShengGmuStatus status = ShengGmuColdStart(&d, &gG4dConfig, &gStartup, &limits, &s);
    const ShengGmuResult &l = s.load;
    const AdrenoHfiStartupResult &p = s.protocol;
    // First the reset (only after success: on failure ShengGmu has already asserted it), then every log line.
    unsigned reassert = 0;
    uint32_t rb = 0;
    if (status == ShengGmuSuccess) {
        if (!g4eWrite(nullptr, 0, AG4D_SYSRESET, 1) && !g4dBarrier(nullptr) && !g4dRead(nullptr, 0, AG4D_SYSRESET, &rb) && rb == 1) reassert = 1;
    } else if (l.write_attempts) {
        if (g4dRead(nullptr, 0, AG4D_SYSRESET, &rb)) rb = 0xdeadbeefu;   // for the log: what reset reads after ShengGmu's own assert
    }
    IOLog("AMETHYST GPU-CX: g4e load %s phase=%u hash=%u reset_ok=%u fw_ready=%u hfi_ready=%u init=%08x hfi=%08x\n", status < 11 ? kShengStatus[status] : "?", l.phase,
          l.complete_hash_verified, l.reset_verified, l.firmware_ready_observed, l.hfi_ready_observed, l.firmware_init_result, l.hfi_status);
    IOLog("AMETHYST GPU-CX: g4e load writes=%u reads=%u polls=%u ao=%08x cm3=%08x\n", l.write_attempts, l.read_attempts, l.poll_reads, l.ao_fault_status, l.cm3_fault_status);
    IOLog("AMETHYST GPU-CX: g4e hfi startup=%u stage=%u acked=%08x sent=%u polls=%u fw_err=%08x hdr=%08x t=%lluus health=%u\n", s.protocol_status, p.stage,
          p.acknowledged_stages, p.published_commands, p.poll_reads, p.firmware_error, p.wire_header, static_cast<unsigned long long>(p.elapsed_us), s.health_status);
    AGV("AMETHYST GPU-CX: g4e hfi transport=%u skipped=%u first=%08x ret=%08x code=%08x\n", p.transport_status, d.hfi.skipped, d.hfi.skipped_header, d.hfi.skipped_ret,
          d.hfi.skipped_code);
    const volatile uint32_t *q = gG4dConfig.hfi.cpu;
    if (l.phase >= 3) IOLog("AMETHYST GPU-CX: g4e queues h2f read=%u write=%u f2h read=%u write=%u\n", q[6 + 10], q[6 + 11], q[18 + 10], q[18 + 11]);
    if (status == ShengGmuSuccess) IOLog("AMETHYST GPU-CX: g4e reassert CM3 reset: readback=%08x verified=%u\n", rb, reassert);
    if (status == ShengGmuSuccess ? !reassert : l.write_attempts && !l.reset_verified)
        AGV("AMETHYST GPU-CX: g4e STOP: RESET NOT VERIFIED (readback=%08x): the GMU core may still be running; reboot the phone\n", rb);
    // What each ring announced, against what was encoded and logged before the start.
    unsigned same = 0;
    for (unsigned n = 0; n < g.rings; ++n) {
        const int eq = !__builtin_memcmp(g.packet[n] + 1, gEncoded[n], 4 * ag4e_words[n]);
        same += eq;
        AGD("AMETHYST GPU-CX: g4e ring %u: header=%08x payload as logged=%d\n", n + 1, g.packet[n][0], eq);
        if (!eq) g4eLogWords("g4e queued", n, g.packet[n] + 1, ag4e_words[n]);
    }
    IOLog("AMETHYST GPU-CX: g4e queued messages matching the logged tables: %u of %u\n", same, g.rings);
    uint32_t after[5] = {};
    static const uint32_t regs[5] = {GPB_GMU_CM3_SYSRESET, GPB_GMU_CM3_FW_INIT_RESULT, GPB_GMU_HFI_CTRL_STATUS, GPB_GMU_AO_HOST_INTERRUPT_STATUS, GPB_GMU_AO_COUNTER_L};
    for (unsigned i = 0; i < 5; ++i) if (g4dRead(nullptr, 0, regs[i], &after[i])) after[i] = 0xdeadbeefu;
    IOLog("AMETHYST GPU-CX: g4e after reset=%08x init=%08x hfi=%08x ao=%08x cnt=%08x log %08x %08x %08x %08x\n", after[0], after[1], after[2], after[3], after[4],
          gG4dConfig.log.cpu ? gG4dConfig.log.cpu[0] : 0u, gG4dConfig.log.cpu ? gG4dConfig.log.cpu[1] : 0u, gG4dConfig.log.cpu ? gG4dConfig.log.cpu[2] : 0u,
          gG4dConfig.log.cpu ? gG4dConfig.log.cpu[3] : 0u);
    IOLog("AMETHYST GPU-CX: g4e guard stores=%u next=%u/%u rings=%u refused=%u queue_refused=%u extra_reset=%u released=%u post_pass=%u reads_refused=%u\n",
          ag4e_stores(&g), load.next, AG4D_PLAN_TOTAL, g.rings, load.refused, g.queue_refused, load.extra_reset, load.released, load.post_pass, load.reads_refused);
    if (load.refused)
        AGV("AMETHYST GPU-CX: g4e REFUSED first: window %u offset %05x value %08x ring %u rule %u\n", load.first_refused_window, load.first_refused_offset,
              load.first_refused_value, g.bad_ring, g.bad_word);
    unsigned tcm_words = 0, sum = 0;
    for (unsigned i = 0; i < gStores4e && i < AG4E_STORES + 4; ++i) {
        if (gStoreLog4e[i].window == 0 && gStoreLog4e[i].offset >= 0x36000u && gStoreLog4e[i].offset < 0x3e000u) {++tcm_words; sum += gStoreLog4e[i].value;}
        else AGD("AMETHYST GPU-CX: g4e store %u: %s %05x = %08x\n", i + 1, gStoreLog4e[i].window == 3 ? "gpu" : "gmu", gStoreLog4e[i].offset, gStoreLog4e[i].value);
    }
    IOLog("AMETHYST GPU-CX: g4e tcm stores %u sum=%08x\n", tcm_words, sum);
    const ag4e_result_view rv = {{static_cast<unsigned>(status), l.phase, l.complete_hash_verified, l.reset_verified, l.firmware_ready_observed, l.hfi_ready_observed,
                                  l.firmware_init_result, l.hfi_status},
                                 static_cast<unsigned>(s.protocol_status), s.protocol_status != AdrenoHfiStartupInvalid, static_cast<unsigned>(p.transport_status),
                                 static_cast<unsigned>(p.stage), p.acknowledged_stages, p.published_commands, static_cast<unsigned>(s.health_status)};
    const int verdict = ag4e_verdict(&g, &rv, reassert);
    AGV("AMETHYST GPU-CX: g4e verdict=%d\n", verdict);
    return verdict;
}

// ---- G4f: G4e's cold start (no reset), then the level-1 power vote, OOB GPU_SET, status reads and the release (AmethystGpuG4f.h). ----
// g4fWrite is the stage's only device store.
struct {unsigned window; uint32_t offset, value;} gStoreLog4f[AG5_STORES + 4];
unsigned gStores4f;
__attribute__((noinline)) int g4fWrite(void *, unsigned w, size_t off, uint32_t value) {
    if (gGrDown || w > 3 || w == 2 || !gG4dVa[w] || (off & 3) || off > kG4dBytes[w] - 4u) return 1;
    if (gGrDownGuard.enabled ? !agz_down_allow(&gGrDownGuard, w, static_cast<uint32_t>(off), value)   // GR-1a: the power-down's own guard
                             : !ag5_allow(&amethyst_gpu_g5_guard, w, static_cast<uint32_t>(off), value)) return 1;   // never reaches the bus
    if (gStores4f < AG5_STORES + 4) gStoreLog4f[gStores4f] = {w, static_cast<uint32_t>(off), value};
    // No log line once the release of the CM3 is out: HFI commands and the OOB wait are time-bounded.
    if (gStores4f == 0) IOLog("AMETHYST GPU-CX: g4f first store (FALNEXT_INTF)\n");
    if (w == 0 && off == AG4D_SYSRESET && value == 0 && !gGrActive) IOLog("AMETHYST GPU-CX: g4f RELEASING the GMU core (CM3_SYSRESET = 0) now: 4 commands, the vote, GX\n");
    ++gStores4f;
    AG_MMIO_WRITE32(gG4dVa[w] + off, value);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
__attribute__((noinline)) int g4fRead(void *, unsigned w, size_t off, uint32_t *out) {
    ag4f_guard &g = amethyst_gpu_g4f_guard;
    if (gGrDown || w > 3 || w == 2 || !gG4dVa[w] || (off & 3) || off > kG4dBytes[w] - 4u) return 1;
    if (gGrDownGuard.enabled ? !agz_down_read_allowed(&gGrDownGuard, w, static_cast<uint32_t>(off))
                             : !ag5_read_allowed(&amethyst_gpu_g5_guard, w, static_cast<uint32_t>(off))) return 1;
    const uint32_t v = AG_MMIO_READ32(gG4dVa[w] + off);
    ag4f_note_read(&g, w, static_cast<uint32_t>(off), v);
    *out = v;
    return 0;
}
int g4fSeqRead(void *, unsigned w, uint32_t off, uint32_t *out) {return g4fRead(nullptr, w, off, out);}
int g4fSeqWrite(void *, unsigned w, uint32_t off, uint32_t value) {return g4fWrite(nullptr, w, off, value);}
uint64_t g4fNow(void *) {uint64_t us = 0; g4dNow(nullptr, &us); return us;}
// ---- G5a: the read-only survey, run from ag4f_run while GX is held. CX_MISC is mapped only for it; the SMMU map is G3c's. ----
uintptr_t gVaCxMisc;
IOMemoryMap *gCxMiscMap;
__attribute__((noinline)) int g5aRead(void *, unsigned space, uint32_t off, uint32_t *out) {
    if (gGrDown || !ag5a_read_allowed(&amethyst_gpu_g5a_survey, &amethyst_gpu_g4f_guard, space, off)) return 1;
    uintptr_t va = 0;
    if (space == AG5A_CX) va = gVaCxMisc;
    else if (space == AG5A_GPU) va = gG4dVa[AG4D_WIN_GPU];
    else if (space == AG5A_SMMU && gSmmuFull) va = static_cast<uintptr_t>(gSmmuFull->getVirtualAddress());
    if (!va) return 1;
    *out = AG_MMIO_READ32(va + off);
    return 0;
}
void g5aName(void *, unsigned i) {
    AGD("AMETHYST GPU-CX: g5a reading %u %s (%s %05x)\n", i, ag5a_regs[i].name, ag5a_regs[i].space == AG5A_CX ? "cx_misc" : ag5a_regs[i].space == AG5A_GPU ? "gpu" : "smmu",
          ag5a_regs[i].offset);
}
int g4fSeqRead(void *, unsigned w, uint32_t off, uint32_t *out);
int g4fSeqWrite(void *, unsigned w, uint32_t off, uint32_t value);
uint64_t g4fNow(void *);
// ---- G5b: the GPU's SMMU context (bank 0, ASID 2, slot 0, SID 0), every store behind ag5c_allow. Run from ag4f_run while GX is held. ----
ArmSmmu4KMmio gMmio5b;
ArmSmmu4KIo gBaseIo5b, gGuardIo5b;
struct {unsigned bytes; uint32_t offset; uint64_t value;} gStoreLog5b[AG5C_MAX_STORES];
int g5bwRead32(void *, size_t at, uint32_t *v) {return gG7fClosed || gGrDown ? 1 : gBaseIo5b.read32(gBaseIo5b.cookie, at, v);}
int g5bwRead64(void *, size_t at, uint64_t *v) {return gG7fClosed || gGrDown ? 1 : gBaseIo5b.read64(gBaseIo5b.cookie, at, v);}
int g5bwBarrier(void *) {return gBaseIo5b.barrier(gBaseIo5b.cookie);}
int g5bwWrite32(void *, size_t at, uint32_t v) {
    if (gGrDown) return 1;   // GR-1a: nothing while the domain is down
    if (gG7fClosed) return 1;
    if (amethyst_gpu_g7e_guard.enabled)   // G7d-2: the driver's SMMU writes, offsets from the closed list only
        if (!gGrSmmu) return ag7e_allow(&amethyst_gpu_g7e_guard, AG7E_SMMU, 4, at, v) ? gBaseIo5b.write32(gBaseIo5b.cookie, at, v) : 1;
    ag5c_guard &g = amethyst_gpu_g5b_guard;
    const unsigned n = g.stores;
    if (!ag5c_allow(&g, 4, at, v)) return 1;               // never reaches the bus
    gStoreLog5b[n] = {4, static_cast<uint32_t>(at), v};
    return gBaseIo5b.write32(gBaseIo5b.cookie, at, v);
}
int g5bwWrite64(void *, size_t at, uint64_t v) {
    if (gG7fClosed || gGrDown) return 1;
    if (amethyst_gpu_g7e_guard.enabled && !gGrSmmu) return ag7e_allow(&amethyst_gpu_g7e_guard, AG7E_SMMU, 8, at, v) ? gBaseIo5b.write64(gBaseIo5b.cookie, at, v) : 1;
    ag5c_guard &g = amethyst_gpu_g5b_guard;
    const unsigned n = g.stores;
    if (!ag5c_allow(&g, 8, at, v)) return 1;
    gStoreLog5b[n] = {8, static_cast<uint32_t>(at), v};
    return gBaseIo5b.write64(gBaseIo5b.cookie, at, v);
}
NativeAdrenoGpuContext *gGpuContext;   // G5b's; lives for the rest of the boot
void g5bProgress(uint32_t step) {IOLog("AMETHYST GPU-CX: g5b context step %u %s\n", step, step < 8 ? kStep[step] : "?");}
// 0, or AG4F_FAULT when a global or bank fault appeared (G4f's sequence then takes its clean stop).
unsigned g5bContext() {
    ag5c_result &r = amethyst_gpu_g5b_result;
    r.ran = 1;
    if (ag5a_check(&amethyst_gpu_g5a_survey)) {AGV("AMETHYST GPU-CX: g5b skipped: the survey differs, nothing written\n"); r.gate = 8; return 0;}
    if (!gSmmuFull) {r.status = kIOReturnNotReady; return 0;}
    gMmio5b = {reinterpret_cast<volatile unsigned char *>(gSmmuFull->getVirtualAddress()), AG3_WINDOW};
    if (ArmSmmu4KBindMmio(&gMmio5b, &gBaseIo5b) != ArmSmmu4KSuccess) {r.status = kIOReturnBadArgument; return 0;}
    ag5c_before &b = r.before;
    const struct {uint32_t off; uint32_t *to;} reads[] = {{0x48, &b.gfsr}, {AG5C_CBAR, &b.cbar}, {AG5C_CBA2R, &b.cba2r}, {AG5C_CB + 0x000, &b.sctlr},
        {AG5C_CB + 0x058, &b.fsr}, {AG5C_S2CR, &b.s2cr}, {AG5C_SMR, &b.smr}, {AG5C_CB + 0x020, &b.ttbr0_lo}, {AG5C_CB + 0x024, &b.ttbr0_hi},
        {AG5C_CB + 0x030, &b.tcr}, {AG5C_CB + 0x038, &b.mair0}};
    for (const auto &x : reads) if (gBaseIo5b.read32(gBaseIo5b.cookie, x.off, x.to)) {r.status = kIOReturnIOError; return 0;}
    r.gate = ag5c_gate(&b);
    IOLog("AMETHYST GPU-CX: g5b before gfsr=%08x cbar=%08x cba2r=%08x sctlr=%08x fsr=%08x s2cr=%08x smr=%08x (ignored: ttbr0=%08x%08x tcr=%08x mair0=%08x) gate=%u %s\n",
          b.gfsr, b.cbar, b.cba2r, b.sctlr, b.fsr, b.s2cr, b.smr, b.ttbr0_hi, b.ttbr0_lo, b.tcr, b.mair0, r.gate, ag5c_gate_text[r.gate]);
    if (r.gate) {AGV("AMETHYST GPU-CX: g5b skipped: nothing written\n"); return 0;}
    native_adreno_pool_mib = 0;   // the kit would otherwise reserve 1536 MiB of kernel memory for user buffers
    gGuardIo5b = gBaseIo5b;
    gGuardIo5b.cookie = nullptr;
    gGuardIo5b.read32 = g5bwRead32; gGuardIo5b.read64 = g5bwRead64; gGuardIo5b.write32 = g5bwWrite32; gGuardIo5b.write64 = g5bwWrite64; gGuardIo5b.barrier = g5bwBarrier;
    ag5c_guard &g = amethyst_gpu_g5b_guard;
    g = {};
    g.enabled = 1;
    IOLog("AMETHYST GPU-CX: g5b bank %u asid %u slot %u sid %u: ACTLR, then the kit's context (pool forced off)\n", AG5C_BANK, AG5C_ASID, AG5C_SLOT, AG5C_SID);
    NativeAdrenoGpuContext *context = nullptr;
    NativeAdrenoGmuContextReport q = {};
    if (g5bwWrite32(nullptr, AG5C_CB + 0x004, AG5C_ACTLR) || g5bwBarrier(nullptr)) r.status = kIOReturnIOError;
    else {
        {   // gr2f: before the first GPU address space exists; each keeps what it started with
            uint64_t wide = 0;
            const bool on = PE_parse_boot_argn("amethyst-webkit-lc", &wide, sizeof wide) && (wide & AMS_TREE);
            if (&native_adreno_vm_tree) native_adreno_vm_tree = on;
            IOLog("AMETHYST GPU-GR: [vmf] switch: the driver's mappings are a tree %d%s\n", on, &native_adreno_vm_tree ? "" : " (NOT IN THIS DRIVER)");
        }
#ifdef AMETHYST_HAVE_NPC
        agn_setup();   // g9a: before the accelerator is published
#endif
#ifdef AMETHYST_HAVE_NSL
        asl_setup();
#endif
        context = new NativeAdrenoGpuContext;   // lives for the rest of the boot: the bank points at its tables
        gGpuContext = context;
        const unsigned slots[2] = {AG5C_SLOT, 0};
        const uint16_t sids[2] = {AG5C_SID, GpuNoStream};
        if (!context) r.status = kIOReturnNoMemory;
        else r.status = static_cast<unsigned>(context->bringUp(&gGuardIo5b, AG5C_BANK, AG5C_ASID, slots, sids, g5bProgress, &q));
    }
    r.step = q.step; r.routes = q.routes_verified; r.spans = q.spans; r.oas = q.output_bits; r.enabled = q.program_enabled;
    {   // the bank as it reads now
        const struct {uint32_t off; uint32_t *to;} back[] = {{AG5C_CB + 0x000, &r.sctlr}, {AG5C_CBAR, &r.cbar}, {AG5C_S2CR, &r.s2cr}, {AG5C_SMR, &r.smr},
            {AG5C_CB + 0x030, &r.tcr}, {AG5C_CB + 0x010, &r.tcr2}, {AG5C_CB + 0x020, &r.ttbr0_lo}, {AG5C_CB + 0x024, &r.ttbr0_hi}};
        for (const auto &x : back) if (gBaseIo5b.read32(gBaseIo5b.cookie, x.off, x.to)) r.readback_failed = 1;
    }
    r.pool_bytes_mib = static_cast<unsigned>(NativeAdrenoMemory::poolBytes() >> 20);
    uint32_t v = 0;
    if (!gBaseIo5b.read32(gBaseIo5b.cookie, 0x48, &v)) r.gfsr_after = v;
    if (!gBaseIo5b.read32(gBaseIo5b.cookie, AG5C_CB + 0x058, &v)) r.fsr_after = v;
    IOLog("AMETHYST GPU-CX: g5b context s%u %s st=%x spans=%u routes=%u oas=%u enabled=%u pool=%u MiB\n", r.step, r.step < 8 ? kStep[r.step] : "?", r.status, r.spans,
          r.routes, r.oas, r.enabled, r.pool_bytes_mib);
    AGV("AMETHYST GPU-CX: g5b readback ttbr0=%08x%08x sctlr=%08x cbar=%08x smr=%08x s2cr=%08x tcr=%08x tcr2=%08x gfsr=%08x fsr=%08x match=%d\n", r.ttbr0_hi, r.ttbr0_lo,
          r.sctlr, r.cbar, r.smr, r.s2cr, r.tcr, r.tcr2, r.gfsr_after, r.fsr_after, ag5c_readback_ok(&g, &r));
    AGV("AMETHYST GPU-CX: g5b guard stores=%u prefix=%u/%u refused=%u recovering=%u tlbi=%u sync=%u\n", g.stores, g.next, AG5C_PREFIX, g.refused, g.recovering, g.tlbi, g.sync);
    if (g.refused) AGV("AMETHYST GPU-CX: g5b REFUSED first: %u-bit store at %05x value %016llx\n", g.first_refused_bytes * 8, g.first_refused_offset,
                         static_cast<unsigned long long>(g.first_refused_value));
    for (unsigned i = 0; i < g.stores; ++i)
        AGD("AMETHYST GPU-CX: g5b store %u: %u-bit %05x = %016llx\n", i + 1, gStoreLog5b[i].bytes * 8, gStoreLog5b[i].offset, static_cast<unsigned long long>(gStoreLog5b[i].value));
    if (!r.status && context && context->ready()) {   // OUR context (the kit's board accessors only know a context its own board entry built)
        static const uint64_t iovas[GpuBufferCount] = {GpuSqeIova, GpuRingIova, GpuMemptrsIova, GpuPwrupIova, GpuScratchIova};
        for (unsigned i = 0; i < GpuBufferCount; ++i) {
            const NativeAdrenoMemory &m = context->buffer(i);
            AGD("AMETHYST GPU-CX: g5b buffer %u iova %llx phys %llx bytes %llx spans %u\n", i, static_cast<unsigned long long>(iovas[i]),
                  m.spanCount() ? static_cast<unsigned long long>(m.spans()[0].physical) : 0ULL, static_cast<unsigned long long>(m.bytes()), static_cast<unsigned>(m.spanCount()));
        }
    }
    g.enabled = 0;   // nothing more may be stored to bank 0 in this boot
    return r.gfsr_after || (r.fsr_after & AG5C_FSR_FAULTS) ? AG4F_FAULT : 0;
}

// ---- G5c: the SQE microcode into the context's SQE buffer and back (AmethystGpuG5c.h). RAM only. ----
void g5cSha(void *, const uint8_t *bytes, size_t length, uint8_t digest[32]) {NativeAdrenoSha256::hash(bytes, length, digest);}
int g5cClean(void *, void *mapping, size_t bytes) {return NativeAdrenoMaintainOwnedPages(mapping, bytes, NativeAdrenoCleanInvalidate) == kIOReturnSuccess ? 0 : 1;}
void g5cLoad() {
    ag5d_result &r = amethyst_gpu_g5c_result;
    if (ag5c_verdict(&amethyst_gpu_g5b_guard, &amethyst_gpu_g5b_result) != 1 || !gGpuContext || !gGpuContext->ready()) {
        AGV("AMETHYST GPU-CX: g5c skipped: the context is not clean\n");
        return;
    }
    const NativeAdrenoMemory &m = gGpuContext->buffer(0);
    IOLog("AMETHYST GPU-CX: g5c sqe: %u bytes into buffer 0 (iova %llx, phys %llx, %llx bytes), RAM only\n", AG5D_BYTES, static_cast<unsigned long long>(GpuSqeIova),
          m.spanCount() ? static_cast<unsigned long long>(m.spans()[0].physical) : 0ULL, static_cast<unsigned long long>(m.bytes()));
    const ag5d_io io = {nullptr, g5cSha, g5cClean};
    ag5d_load(&io, static_cast<volatile uint8_t *>(m.mapping()), m.bytes(), sheng_sqe_firmware, sizeof sheng_sqe_firmware, &r);
    __asm__ volatile("dsb sy" ::: "memory");
    IOLog("AMETHYST GPU-CX: g5c sqe hash=%u copied=%u differ=%u tail=%u clean_failed=%u file_word0=%08x words %08x %08x %08x\n", r.hash_ok, r.copied, r.differ, r.tail_nonzero,
          r.clean_failed, r.file_word0, r.word[0], r.word[1], r.word[2]);
}

// ---- G5d: a8xx hw_init (AmethystGpuG5d.h). Every access is announced first: a log line, the log flushed to storage, two lines on the framebuffer. ----
volatile uint32_t *gFb;
IOMemoryMap *gFbMap;
uint64_t gFbRowBytes;
uint32_t gFbWidth;
uint32_t gFbHeight;   // W5c A6: the digit guide checks its band fits
extern "C" volatile uint32_t native_legacy_hold __attribute__((weak));   // g9a-nm-fix-1 (NativeLegacyDisplay.cpp): 1, 2 = the picture is held still
bool holdOn() {   // the flicker lock's switch, as the display reads it
    static int on = -1;
    if (on < 0) {uint64_t wide = 0; on = PE_parse_boot_argn("amethyst-webkit-lc", &wide, sizeof wide) && (wide & (AMS_HOLD | AMS_NATIVE)) == (AMS_HOLD | AMS_NATIVE) && (wide >> 32 & 1u);}
    return on == 1;
}
bool pictureHeld() {return &native_legacy_hold && native_legacy_hold;}
void g5dShow(const char *line1, const char *line2) {
    if (!gFb || pictureHeld()) return;
    if (holdOn()) ag5s_draw_steady(gFb, gFbRowBytes, gFbWidth, line1, line2);
    else ag5s_draw(gFb, gFbRowBytes, gFbWidth, line1, line2);
    __asm__ volatile("dsb sy" ::: "memory");
}
// Called by the display right after the held picture's copy, once a boot: the one text the held picture carries.
extern "C" void amethyst_hold_text(void) {
    if (!gFb) return;
    ag5s_draw_steady(gFb, gFbRowBytes, gFbWidth, "PICTURE HELD CODE -891", "HOLD POWER TO RESTART");
    __asm__ volatile("dsb sy" ::: "memory");
}
void g5Flush(unsigned &ok, unsigned &failed) {
    int rc = amethyst_boot_log_flush("g5d");
    for (unsigned i = 0; rc == -2 && i < 40; ++i) {IOSleep(5); rc = amethyst_boot_log_flush("g5d");}
    if (!rc) ++ok;
    else if (rc != -1) ++failed;
}
void g5dFlush() {g5Flush(amethyst_gpu_g5d_result.flushes, amethyst_gpu_g5d_result.flush_failed);}
bool gLightHwInit;      // mode 18: hw_init passed on hardware (G5d), so it is logged and flushed once per step; the screen still shows every access
unsigned gLightStep;
void g5dAnnounce(bool write, unsigned number, unsigned window, uint32_t offset, uint32_t value) {
    if (gGrActive) return;   // GR-1a: hw_init again inside a 2 s budget: no log flush, no screen
    const char *where = window == GPB_WIN_GPU ? "gpu" : "gmu";
    const unsigned total = write ? AG5E_WRITES : AG5E_READS, step = amethyst_gpu_g5d_result.hw.step;
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G5D %s %03u/%u STEP %u", write ? "W" : "R", number, total, step);
    if (write) snprintf(line2, sizeof line2, "%s %05X = %08X", where, offset, value);
    else snprintf(line2, sizeof line2, "%s %05X", where, offset);
    if (gLightHwInit || gAgLog < 2u) {
        if (step != gLightStep) {
            gLightStep = step;
            IOLog("AMETHYST GPU-CX: g5d step %u begins\n", step);
            g5dFlush();
        }
    } else {
        if (write) IOLog("AMETHYST GPU-CX: g5d write %03u/%u %s %05x = %08x step %u\n", number, total, where, offset, value, step);
        else IOLog("AMETHYST GPU-CX: g5d read %03u/%u %s %05x step %u\n", number, total, where, offset, step);
        g5dFlush();
    }
    g5dShow(line1, line2);   // last, so that nothing printed meanwhile covers it
}
uintptr_t g5dAddress(unsigned window, uint32_t offset) {
    const unsigned w = window == GPB_WIN_GPU ? AG4D_WIN_GPU : window == GPB_WIN_GMU ? AG4D_WIN_GMU : 2u;
    return w != 2u && gG4dVa[w] && !(offset & 3u) && offset <= kG4dBytes[w] - 4u ? gG4dVa[w] + offset : 0;
}
__attribute__((noinline)) int g5dRead(void *, unsigned window, uint32_t offset, uint32_t *out) {
    const uintptr_t va = g5dAddress(window, offset);
    if (gGrDown || !va || !ag5e_read_allowed(&amethyst_gpu_g5d_guard, window, offset)) return 1;
    g5dAnnounce(false, amethyst_gpu_g5d_guard.reads, window, offset, 0);
    *out = AG_MMIO_READ32(va);
    return 0;
}
__attribute__((noinline)) int g5dWrite(void *, unsigned window, uint32_t offset, uint32_t value) {
    const uintptr_t va = g5dAddress(window, offset);
    if (gGrDown || !va || !ag5e_write_allowed(&amethyst_gpu_g5d_guard, window, offset, value)) return 1;   // never reaches the bus
    g5dAnnounce(true, amethyst_gpu_g5d_guard.next, window, offset, value);
    AG_MMIO_WRITE32(va, value);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
unsigned g5dGate(void *) {
    static const ag4f_io gmu = {nullptr, g4fSeqRead, g4fSeqWrite, g4dBarrier, delayUs, g4fNow, nullptr};
    const unsigned e = ag4f_health(&gmu, 0, 0);
    if (e) return e == AG4F_IO ? AG5E_IO : AG5E_FAULT;
    uint32_t power = 0;
    if (g4fSeqRead(nullptr, AG4D_WIN_GMU, AG4F_PWR_CLK_STATUS, &power)) return AG5E_IO;
    const ag4f_guard &g = amethyst_gpu_g4f_guard;
    return g.gx_on_seen && g.oob_requested && g.ack_seen && !g.released ? AG5E_OK : AG5E_GX_OFF;
}
bool g5dMapScreen() {
    PE_Video v = {};
    if (PE_current_console(&v) || !v.v_baseAddr || v.v_depth != 32 || v.v_width > 16384 || v.v_height > 16384 || v.v_rowBytes > 0x40000) return false;
    const uint64_t bytes = static_cast<uint64_t>(v.v_rowBytes) * v.v_height;
    if (!ag5s_fits(static_cast<uint32_t>(v.v_width), static_cast<uint32_t>(v.v_height), v.v_rowBytes, bytes)) return false;
    IODeviceMemory *memory = IODeviceMemory::withRange(v.v_baseAddr, bytes);
    if (!memory) return false;
    gFbMap = memory->map(kIOMapAnywhere | kIOMapWriteCombineCache);   // the console's own attribute for this memory
    memory->release();
    if (!gFbMap || !gFbMap->getVirtualAddress() || gFbMap->getLength() < bytes) return false;
    gFbRowBytes = v.v_rowBytes;
    gFbWidth = static_cast<uint32_t>(v.v_width);
    gFbHeight = static_cast<uint32_t>(v.v_height);
    gFb = reinterpret_cast<volatile uint32_t *>(gFbMap->getVirtualAddress());
    IOLog("AMETHYST GPU-CX: g5d screen %ux%u row %llx at %llx\n", gFbWidth, static_cast<unsigned>(v.v_height), static_cast<unsigned long long>(gFbRowBytes),
          static_cast<unsigned long long>(v.v_baseAddr));
    return true;
}
// 0, or the AG4F_ failure that makes G4f's sequence take its clean stop.
unsigned g5dHwInit() {
    ag5e_result &r = amethyst_gpu_g5d_result;
    ag5e_guard &g = amethyst_gpu_g5d_guard;
    if (ag5d_verdict(&amethyst_gpu_g5c_result) != 1) {AGV("AMETHYST GPU-CX: g5d skipped: the microcode stage is not clean, nothing written\n"); return 0;}
    if (!g5dMapScreen()) {
        r.no_screen = 1;
        AGV("AMETHYST GPU-CX: g5d skipped: no 32-bit framebuffer to show the accesses on, nothing written\n");
        return 0;
    }
    g = {};
    g.enabled = 1;
    gLightStep = 0;
    IOLog("AMETHYST GPU-CX: g5d hw_init: %u writes, %u reads, %s\n", AG5E_WRITES, AG5E_READS,
          gLightHwInit ? "each shown, logged and flushed per step" : "each logged, flushed and shown before it is made");
    const ag5e_io io = {nullptr, g5dGate, g5dRead, g5dWrite};
    ag5e_run(&io, &g, &r);
    g.enabled = 0;
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G5D %s W %03u/%u", r.hw.step == 9 ? "DONE" : "STOP", g.next, AG5E_WRITES);
    snprintf(line2, sizeof line2, "MISMATCH %u STOP %u", r.hw.mismatches, r.stop);
    const gpb_hw &h = r.hw;
    AGV("AMETHYST GPU-CX: g5d hw_init %s step=%u writes=%u/%u reads=%u/%u aperture=%u protect=%u nonctxt=%u mismatches=%u refused=%u/%u flushed=%u flush_failed=%u\n",
          ag5e_stop_text[r.stop], h.step, g.next, AG5E_WRITES, g.reads, AG5E_READS, h.aperture_writes, h.protect_writes, h.nonctxt_writes, h.mismatches, g.refused,
          g.reads_refused, r.flushes, r.flush_failed);
    if (g.refused) AGV("AMETHYST GPU-CX: g5d REFUSED first: window %u offset %05x value %08x after %u writes\n", g.first_refused_window, g.first_refused_offset,
                         g.first_refused_value, g.next);
    if (h.step == 9) {
        for (unsigned i = 0; i < GPB_HW_CHECKS; ++i)
            IOLog("AMETHYST GPU-CX: g5d check %u %s %s %05x read=%08x wrote=%08x %s\n", i + 1, ag5e_check_name[i], gpb_hw_check[i][0] == GPB_WIN_GPU ? "gpu" : "gmu",
                  gpb_hw_check[i][1], h.check[i], gpb_hw_check[i][2], h.check[i] == gpb_hw_check[i][2] ? "ok" : "DIFF");
        IOLog("AMETHYST GPU-CX: g5d status rbbm=%08x int=%08x cp_global=%08x gbif_halt=%08x rbbm_gbif_halt=%08x xoclk0_before=%08x\n", h.rbbm, h.int_status, h.cp_global,
              h.gbif_halt, h.rbbm_gbif_halt, h.xoclk0);
    } else AGV("AMETHYST GPU-CX: g5d STOP after write %u, read %u: the read-back checks were not reached\n", g.next, g.reads);
    g5dShow(line1, line2);
    static const unsigned as_g4f[] = {0, AG4F_IO, AG4F_FAULT, AG4F_GX_NOT_ON, AG4F_REFUSED};
    return as_g4f[r.stop];
}

// ---- G5e: the command processor (AmethystGpuG5e.h), with NativeAdreno's ring and CP-init classes. ----
NativeAdrenoRing *gRing;           // live for the rest of the boot
NativeAdrenoCpInit *gCpInit;
unsigned gFencePolls;
bool g5eGate() {
    const unsigned e = g5dGate(nullptr);
    if (e && !amethyst_gpu_g5e_result.stop) amethyst_gpu_g5e_result.stop = e;
    return !amethyst_gpu_g5e_result.stop;
}
volatile bool gG7jDiagReads;   // G7f-1c-a: the driver's snapshot and hangcheck registers readable (set as the live hold forwards backboardd)
__attribute__((noinline)) int g5eRead(unsigned window, uint32_t offset, uint32_t *out) {
    if (gGrDown) return 1;
    if (!ag5f_read_listed(window, offset) && !(gG7jDiagReads && window == AG5F_WIN_GPU && ag7j_diag_read_listed(offset))) return 1;
    uintptr_t va = 0;
    if (window == AG5F_WIN_GPU) va = gG4dVa[AG4D_WIN_GPU];
    else if (window == AG5F_WIN_GMU) va = gG4dVa[AG4D_WIN_GMU];
    else if (gSmmuFull) va = static_cast<uintptr_t>(gSmmuFull->getVirtualAddress());
    if (!va) return 1;
    *out = AG_MMIO_READ32(va + offset);
    return 0;
}
int g5fStore(uint32_t offset, uint32_t value);
int g6aStore(uint32_t offset, uint32_t value);
int g6bStore(uint32_t offset, uint32_t value);
int g6cStore(uint32_t offset, uint32_t value);
int grCpStore(uint32_t offset, uint32_t value);
__attribute__((noinline)) int g5eStore(uint32_t offset, uint32_t value) {
    if (gGrDown) return 1;
    if (gGrCp.enabled) return grCpStore(offset, value);   // GR-1a: the CP replay, before the driver's guard
    if (amethyst_gpu_g7e_guard.enabled) return g7eStore(offset, value);   // G7d-2: the driver's ring writes
    if (amethyst_gpu_g6c_guard.enabled) return g6cStore(offset, value);
    if (amethyst_gpu_g6b_guard.enabled) return g6bStore(offset, value);
    if (amethyst_gpu_g6a_guard.enabled) return g6aStore(offset, value);   // G6a uses the same ring object: its own guard decides
    if (amethyst_gpu_g5f_guard.enabled) return g5fStore(offset, value);   // G5f uses the same ring object: its own guard decides
    ag5f_guard &g = amethyst_gpu_g5e_guard;
    ag5f_result &r = amethyst_gpu_g5e_result;
    if (!gG4dVa[AG4D_WIN_GPU] || (offset & 3u) || offset > kG4dBytes[AG4D_WIN_GPU] - 4u || !g5eGate()) return 1;
    const int allowed = ag5f_write_allowed(&g, offset, value);   // never reaches the bus when refused
    if (!allowed) return 1;
    if (allowed == 2) {   // a repeated write pointer is not announced again
        char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
        const unsigned number = g.aperture ? g.aperture : g.next, total = g.aperture ? 2u : AG5F_STORES;
        snprintf(line1, sizeof line1, "G5E %s %02u/%u", g.aperture ? "AP" : "W", number, total);
        snprintf(line2, sizeof line2, "GPU %05X = %08X", offset, value);
        if (gAgLog >= 2u || (number == 1u && !g.aperture) || offset == AG5F_WPTR) {   // G7a: below 2, the first store and each submission
            IOLog("AMETHYST GPU-CX: g5e %s %02u/%u gpu %05x = %08x\n", g.aperture ? "aperture" : "store", number, total, offset, value);
            g5Flush(r.flushes, r.flush_failed);
        }
        g5dShow(line1, line2);
    }
    AG_MMIO_WRITE32(gG4dVa[AG4D_WIN_GPU] + offset, value);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
int g5eRingWrite(void *, uint32_t reg, uint32_t value) {return g5eStore(reg * 4u, value);}
int g5eRingRead(void *, uint32_t reg, uint32_t *value) {return gG7fClosed ? 1 : g5eRead(AG5F_WIN_GPU, reg * 4u, value);}
int g5eBarrier(void *) {__asm__ volatile("dsb sy" ::: "memory"); return 0;}
// The GMU's AHB register fence: bit 0 = the last fenced write (the write pointer) was dropped; the kit then writes it again.
int g5eFenceStatus(void *, int clear, uint32_t *status) {
    if (gG7fClosed) return 1;
    if (clear) {IODelay(10); return 0;}   // nothing to clear (a6xx_fenced_write only writes again)
    if (g5eRead(AG5F_WIN_GMU, AG5F_FENCE_STATUS, status)) return 1;
    amethyst_gpu_g5e_result.fence_status = *status;
    amethyst_gpu_g5e_guard.dropped = *status & 1u;
    amethyst_gpu_g5f_guard.dropped = *status & 1u;
    amethyst_gpu_g6a_guard.dropped = *status & 1u;
    amethyst_gpu_g6b_guard.dropped = *status & 1u;
    amethyst_gpu_g6c_guard.dropped = *status & 1u;
    gGrCp.dropped = *status & 1u;
    return 0;
}
// The context's buffers keep their cacheable kernel mapping (as G5c): the ring is cleaned to memory before the write pointer moves, a page the CP
// writes is cleaned+invalidated before every CPU read. After the CP starts the CPU writes neither memptrs nor scratch.
int g5ePublish(void *, const volatile uint32_t *words, size_t bytes) {
    if (NativeAdrenoMaintainOwnedPages(const_cast<uint32_t *>(words), bytes, NativeAdrenoClean) != kIOReturnSuccess) return 1;
    return g5eBarrier(nullptr);
}
int g5eAcquire(void *, volatile uint32_t *words, size_t bytes) {
    if (gG7dHolding) __atomic_fetch_add(&gG7gTicks, 1u, __ATOMIC_RELAXED);   // G7e-1: a hangcheck tick (the hold itself waits on no fence)
    if (NativeAdrenoMaintainOwnedPages(const_cast<uint32_t *>(words), bytes, NativeAdrenoCleanInvalidate) != kIOReturnSuccess) return 1;
    return g5eBarrier(nullptr);
}
uint64_t g5eNow(void *) {return g4fNow(nullptr);}
int g5eIdle(void *) {   // between two looks at the fence: no log line here
    static const ag4f_io gmu = {nullptr, g4fSeqRead, g4fSeqWrite, g4dBarrier, delayUs, g4fNow, nullptr};
    IODelay(20);
    if (++gFencePolls > AG5F_FENCE_POLLS) return 1;
    const unsigned e = ag4f_health(&gmu, 0, 0);
    if (e) {amethyst_gpu_g5e_result.stop = e == AG4F_IO ? AG5E_IO : AG5E_FAULT; return 1;}
    return 0;
}
bool g5eState() {   // the non-aperture status words
    ag5f_result &r = amethyst_gpu_g5e_result;
    if (!g5eGate()) return false;
    if (g5eRead(AG5F_WIN_GPU, 0x2018, &r.rptr) || g5eRead(AG5F_WIN_GPU, 0x0048, &r.rbbm) || g5eRead(AG5F_WIN_GPU, 0x01a8, &r.int0) ||
        g5eRead(AG5F_WIN_GPU, 0x22d4, &r.cp_global) || g5eRead(AG5F_WIN_SMMU, 0x20058, &r.fsr) || g5eRead(AG5F_WIN_SMMU, 0x20060, &r.far_lo) ||
        g5eRead(AG5F_WIN_SMMU, 0x20064, &r.far_hi) || g5eRead(AG5F_WIN_SMMU, 0x20068, &r.fsynr0) || g5eRead(AG5F_WIN_SMMU, 0x00048, &r.gfsr) ||
        g5eRead(AG5F_WIN_GMU, AG5F_CX_BUSY, &r.cx_busy)) {r.stop = AG5E_IO; return false;}
    r.state_read = 1;
    return true;
}
// One submission's fence: wait, then log. true: seen.
bool g5eWait(unsigned n, uint32_t fence, const char *what) {
    ag5f_result &r = amethyst_gpu_g5e_result;
    ag5f_guard &g = amethyst_gpu_g5e_guard;
    if (g.dropped) r.wptr_dropped = 1;   // the kit gives up quietly after 200 repeats
    if (r.submit_status[n] || r.wptr_dropped || g.refused || r.stop) {
        AGV("AMETHYST GPU-CX: g5e %s not waited for: submit=%x dropped=%u refused=%u stop=%u\n", what, r.submit_status[n], r.wptr_dropped, g.refused, r.stop);
        return false;
    }
    const NativeAdrenoRingClock clock = {nullptr, g5eNow, g5eIdle};
    gFencePolls = 0;
    uint32_t observed = 0;
    r.fence_state[n] = static_cast<unsigned>(gRing->wait(fence, &clock, AG5F_FENCE_US, &observed));
    r.observed[n] = observed;
    const bool seen = !r.fence_state[n] && !r.stop && fence == n + 1u;
    if (seen) {r.fences_ok = n + 1u; g.fences_seen = n + 1u;}
    g5eState();
    IOLog("AMETHYST GPU-CX: g5e fence %u %s %s seen=%u polls=%u rptr=%u rbbm=%08x int=%08x cp_int=%08x fsr=%08x\n", n + 1u, what, seen ? "done" : "MISSING", observed,
          gFencePolls, r.rptr, r.rbbm, r.int0, r.cp_global, r.fsr);
    return seen && !ag5f_faulted(&r);
}
void g5eSequence() {
    ag5f_result &r = amethyst_gpu_g5e_result;
    ag5f_guard &g = amethyst_gpu_g5e_guard;
    for (unsigned i = 0; i < 2; ++i) if (g5eRingWrite(nullptr, ag5f_store[i][0] / 4u, ag5f_store[i][1])) return;   // SQE base
    const NativeAdrenoRegisters *gen8 = NativeAdrenoRegisterTable::gen8();
    if (gRing->setRegisters(gen8) || gCpInit->setRegisters(gen8)) {r.precondition = 2; return;}
    const NativeAdrenoRingIo rio = {nullptr, g5eRingWrite, g5eRingRead, g5eBarrier, nullptr, g5eFenceStatus};
    const NativeAdrenoRingCache cache = {nullptr, g5ePublish, g5eAcquire};
    void *ring = gGpuContext->buffer(1).mapping(), *memptrs = gGpuContext->buffer(2).mapping();
    r.attach_status = static_cast<unsigned>(gRing->attach(&rio, &cache, ring, AG5F_RING_BYTES, GpuRingIova, memptrs, AG5F_PAGE, GpuMemptrsIova));
    if (r.attach_status || g5ePublish(nullptr, static_cast<uint32_t *>(memptrs), AG5F_PAGE)) return;   // attach zeroed memptrs: to memory, now
    if (g5eStore(0x2020, 0x00300008u) || g5eStore(0x2024, 0) || g5eStore(AG5F_SQE_CNTL, 1)) return;
    const NativeAdrenoCpInitConfig config = {GpuSqeIova, GpuPwrupIova, 1};   // 1: the SQE base is already programmed (read back and compared)
    uint32_t fence = 0;
    r.submit_status[0] = static_cast<unsigned>(gCpInit->run(&rio, gRing, &config, &fence));
    if (!g5eWait(0, fence, "cp_me_init")) return;
    const uint32_t nop[2] = {0x70100001u, 0u};
    r.submit_status[1] = static_cast<unsigned>(gRing->submit(nop, 2, &fence));
    if (!g5eWait(1, fence, "nop")) return;
    const uint32_t write[4] = {0x703d8003u, static_cast<uint32_t>(GpuScratchIova), 0u, AG5F_SCRATCH_VALUE};
    r.submit_status[2] = static_cast<unsigned>(gRing->submit(write, 4, &fence));
    if (!g5eWait(2, fence, "mem_write")) return;
    volatile uint32_t *scratch = static_cast<volatile uint32_t *>(gGpuContext->buffer(4).mapping());
    if (!g5eAcquire(nullptr, scratch, AG5F_PAGE)) r.scratch = scratch[0];
    const uint64_t begin = g4fNow(nullptr);
    for (unsigned i = 0; i < 5000; ++i) {   // idle: <= 100 ms
        if (!g5eState()) return;
        if (ag5f_idle_now(r.rptr, r.rbbm, r.int0, r.cx_busy)) {r.idle = 1; break;}
        if (g4fNow(nullptr) - begin > AG5F_IDLE_US) break;
        IODelay(20);
    }
}
// 0, or the AG4F_ failure for G4f's clean stop (only a GMU fault, lost GX or a failed access: a CP failure goes on to the release and power-down).
unsigned g5eCpStart() {
    ag5f_result &r = amethyst_gpu_g5e_result;
    ag5f_guard &g = amethyst_gpu_g5e_guard;
    if (ag5e_verdict(&amethyst_gpu_g5d_guard, &amethyst_gpu_g5d_result) != 1) {AGV("AMETHYST GPU-CX: g5e skipped: hw_init is not clean\n"); return 0;}
    r.ran = 1;
    // memory first, nothing written to a register unless it is as expected
    uint8_t *sqe = static_cast<uint8_t *>(gGpuContext->buffer(0).mapping());
    uint32_t *ring = static_cast<uint32_t *>(gGpuContext->buffer(1).mapping()), *memptrs = static_cast<uint32_t *>(gGpuContext->buffer(2).mapping()),
             *pwrup = static_cast<uint32_t *>(gGpuContext->buffer(3).mapping()), *scratch = static_cast<uint32_t *>(gGpuContext->buffer(4).mapping());
    g = {};
    g.ring = ring; g.pwrup = pwrup;
    if (!sqe || !ring || !memptrs || !pwrup || !scratch || __builtin_memcmp(sqe, sheng_sqe_firmware + AG5D_SKIP, AG5D_BYTES) || !ag5f_ring_ok(&g, 0)) r.precondition = 1;
    if (!r.precondition) {
        scratch[0] = 0;
        if (g5ePublish(nullptr, scratch, AG5F_PAGE) || g5ePublish(nullptr, pwrup, AG5F_PAGE) || g5ePublish(nullptr, ring, AG5F_RING_BYTES)) r.precondition = 1;
        gRing = new NativeAdrenoRing;
        gCpInit = new NativeAdrenoCpInit;
        if (!gRing || !gCpInit) r.precondition = 1;
    }
    if (!r.precondition && g5eGate() && g5eRead(AG5F_WIN_SMMU, 0x00048, &r.gfsr_before)) r.stop = AG5E_IO;
    if (r.precondition || r.stop) {
        AGV("AMETHYST GPU-CX: g5e not started: precondition=%u stop=%u, no register written\n", r.precondition, r.stop);
    } else {
        g.enabled = 1;
        IOLog("AMETHYST GPU-CX: g5e cp start: SQE base, ring, SQE_CNTL, then CP_ME_INIT, a NOP and a memory write\n");
        g5eSequence();
        if (g.next >= 12 && !g.refused && !r.stop) {   // the CP was started: the BR pipe's fault words, through the aperture
            g5eState();
            if (!g5eStore(AG5F_APERTURE, AG5F_APERTURE_BR)) {
                if (!g5eRead(AG5F_WIN_GPU, 0x22cc, &r.br_hw) && !g5eRead(AG5F_WIN_GPU, 0x22dc, &r.br_int)) r.fault_read = 1;
                (void)g5eStore(AG5F_APERTURE, 0);
            }
        }
        g.enabled = 0;
    }
    IOLog("AMETHYST GPU-CX: g5e state rptr=%u rbbm=%08x int=%08x cp_int=%08x br_fault=%08x br_int=%08x cx_busy=%08x\n", r.rptr, r.rbbm, r.int0, r.cp_global, r.br_hw,
          r.br_int, r.cx_busy);
    IOLog("AMETHYST GPU-CX: g5e smmu fsr=%08x far=%08x%08x fsynr0=%08x gfsr %08x>%08x scratch=%08x\n", r.fsr, r.far_hi, r.far_lo, r.fsynr0, r.gfsr_before, r.gfsr,
          r.scratch);
    AGV("AMETHYST GPU-CX: g5e cp %s stores=%u/%u aperture=%u refused=%u retries=%u dropped=%u fences=%u idle=%u attach=%x fence_status=%08x flushed=%u flush_failed=%u\n",
          ag5f_verdict(&g, &r) == 1 ? "ok" : "FAILED", g.next, AG5F_STORES, g.aperture, g.refused, g.retries, r.wptr_dropped, r.fences_ok, r.idle, r.attach_status,
          r.fence_status, r.flushes, r.flush_failed);
    if (g.refused) AGV("AMETHYST GPU-CX: g5e REFUSED first: store %05x = %08x after %u\n", g.first_refused_offset, g.first_refused_value, g.next);
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G5E %s FENCES %u/3", ag5f_verdict(&g, &r) == 1 ? "OK" : "FAIL", r.fences_ok);
    snprintf(line2, sizeof line2, "SCRATCH %08X", r.scratch);
    g5dShow(line1, line2);
    static const unsigned as_g4f[] = {0, AG4F_IO, AG4F_FAULT, AG4F_GX_NOT_ON, AG4F_REFUSED};
    return as_g4f[r.stop];
}

// ---- G5f: the power-up list, the zap through TrustZone, the secure-mode exit (AmethystGpuG5f.h). ----
IOBufferMemoryDescriptor *gZapMeta;   // never freed: TrustZone may keep reading it
IOMemoryMap *gZapRegion;
uint8_t *gZapMetaVa;
void g5fShow(const char *line1, const char *line2) {g5dShow(line1, line2);}
void g5fLogged() {g5Flush(amethyst_gpu_g5f_result.flushes, amethyst_gpu_g5f_result.flush_failed);}
bool g5fGate() {
    const unsigned e = g5dGate(nullptr);
    if (e && !amethyst_gpu_g5f_result.stop) amethyst_gpu_g5f_result.stop = e;
    return !amethyst_gpu_g5f_result.stop;
}
// A: the list's own reads and aperture writes, as NativeAdrenoPwrupList makes them.
__attribute__((noinline)) int g5fListRead(void *, uint32_t reg, uint32_t *value) {
    if (gGrDown) return 1;   // GR-1a: CX off
    ag5g_guard &g = amethyst_gpu_g5f_guard;
    const uint32_t offset = reg * 4u;
    if (!gG4dVa[AG4D_WIN_GPU] || offset > kG4dBytes[AG4D_WIN_GPU] - 4u || !g5fGate()) return 1;
    const unsigned n = g.list_reads;
    if (!ag5g_list_read_allowed(&g, offset)) return 1;
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G5F LIST R %03u/%u", n + 1, AG5G_LIST_READS);
    snprintf(line2, sizeof line2, "GPU %05X", offset);
    if (n == 0 || (gAgLog >= 2u && (n == AG5G_IFPC || n == AG5G_IFPC + AG5G_PREEMPT))) {
        IOLog("AMETHYST GPU-CX: g5f list part from read %u, register %05x\n", n + 1, offset);
        g5fLogged();
    }
    g5fShow(line1, line2);
    *value = AG_MMIO_READ32(gG4dVa[AG4D_WIN_GPU] + offset);
    return 0;
}
__attribute__((noinline)) int g5fListWrite(void *, uint32_t reg, uint32_t value) {
    if (gGrDown) return 1;   // GR-1a: CX off
    ag5g_guard &g = amethyst_gpu_g5f_guard;
    if (reg * 4u != AG5F_APERTURE || !gG4dVa[AG4D_WIN_GPU] || !g5fGate() || !ag5g_list_aperture_allowed(&g, value)) return 1;
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G5F LIST W %02u/%u", g.apertures, AG5G_APERTURES);
    snprintf(line2, sizeof line2, "GPU %05X = %08X", AG5F_APERTURE, value);
    g5fShow(line1, line2);
    AG_MMIO_WRITE32(gG4dVa[AG4D_WIN_GPU] + AG5F_APERTURE, value);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
// C: the secure-exit write pointer (through the ring) and GMEM_PROTECT.
__attribute__((noinline)) int g5fStore(uint32_t offset, uint32_t value) {
    if (gGrDown) return 1;   // GR-1a: CX off
    ag5g_guard &g = amethyst_gpu_g5f_guard;
    if (!gG4dVa[AG4D_WIN_GPU] || (offset & 3u) || offset > kG4dBytes[AG4D_WIN_GPU] - 4u || !g5fGate()) return 1;
    const int allowed = offset == AG5F_WPTR ? ag5g_wptr_allowed(&g, offset, value) : ag5g_gmem_allowed(&g, offset, value);
    if (!allowed) return 1;
    if (allowed == 2) {
        char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
        snprintf(line1, sizeof line1, "G5F %s", offset == AG5F_WPTR ? "SECURE EXIT" : "GMEM");
        snprintf(line2, sizeof line2, "GPU %05X = %08X", offset, value);
        IOLog("AMETHYST GPU-CX: g5f store gpu %05x = %08x\n", offset, value);
        g5fLogged();
        g5fShow(line1, line2);
    }
    AG_MMIO_WRITE32(gG4dVa[AG4D_WIN_GPU] + offset, value);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
// B: one call. Raw replies are logged; nothing is retried. "Interrupted" is the convention's continuation: x0 = 1 with the returned x6, bounded.
bool g5fCall(unsigned n) {
    ag5g_guard &g = amethyst_gpu_g5f_guard;
    ag5g_reply &c = amethyst_gpu_g5f_result.call[n];
    uint64_t r[8] = {ag5g_call[n][0], ag5g_call[n][1], ag5g_call[n][2], n == AG5G_INIT_IMAGE ? g.meta_pa : ag5g_call[n][3], ag5g_call[n][4], 0, 0, 0};
    if (!g5fGate() || !ag5g_smc_allowed(&g, r)) return false;
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G5F SMC %u/%u CALLING", n + 1, AG5G_CALLS);
    snprintf(line2, sizeof line2, "FN %08X", static_cast<unsigned>(r[0]));
    AGV("AMETHYST GPU-CX: g5f smc %u/%u %s fn=%08llx x1=%llx x2=%llx x3=%llx x4=%llx\n", n + 1, AG5G_CALLS, ag5g_call_name[n], static_cast<unsigned long long>(r[0]),
          static_cast<unsigned long long>(r[1]), static_cast<unsigned long long>(r[2]), static_cast<unsigned long long>(r[3]), static_cast<unsigned long long>(r[4]));
    g5fLogged();
    g5fShow(line1, line2);
    c.issued = 1;
    const uint64_t begin = g4fNow(nullptr);
    uint64_t x[8];
    for (;;) {
        for (unsigned i = 0; i < 8; ++i) x[i] = r[i];
        __asm__ volatile("dsb sy" ::: "memory");
        AG_SMC(x);
        c.us = g4fNow(nullptr) - begin;
        if (x[0] != AG5G_INTERRUPTED) {c.finished = 1; break;}
        if (c.again >= AG5G_MAX_AGAIN || c.us > AG5G_CALL_US) break;
        r[0] = AG5G_INTERRUPTED; r[6] = x[6];
        if (!ag5g_smc_allowed(&g, r)) break;
        ++c.again;
    }
    for (unsigned i = 0; i < 4; ++i) c.x[i] = x[i];
    c.ok = ag5g_smc_answered(&g, c.finished, x[0], x[1]);
    AGV("AMETHYST GPU-CX: g5f smc %u/%u %s -> %s x0=%016llx x1=%016llx x2=%016llx x3=%016llx again=%u us=%llu\n", n + 1, AG5G_CALLS, ag5g_call_name[n],
          c.ok ? "ok" : c.finished ? "REFUSED" : "UNFINISHED", static_cast<unsigned long long>(x[0]), static_cast<unsigned long long>(x[1]),
          static_cast<unsigned long long>(x[2]), static_cast<unsigned long long>(x[3]), c.again, static_cast<unsigned long long>(c.us));
    g5fLogged();
    snprintf(line1, sizeof line1, "G5F SMC %u/%u %s", n + 1, AG5G_CALLS, c.ok ? "OK" : "NO");
    snprintf(line2, sizeof line2, "X0=%08X X1=%08X", static_cast<unsigned>(x[0]), static_cast<unsigned>(x[1]));
    g5fShow(line1, line2);
    return c.ok;
}
// Everything B needs, checked before the first call; 0, or what failed (nothing has been sent).
unsigned g5fZapPrepare(struct gpb_mdt *m) {
    ag5g_guard &g = amethyst_gpu_g5f_guard;
    uint8_t digest[32];
    if (sizeof sheng_zap_firmware != AG5G_ZAP_BYTES) return 1;
    NativeAdrenoSha256::hash(sheng_zap_firmware, sizeof sheng_zap_firmware, digest);
    if (__builtin_memcmp(digest, ag5g_zap_sha256, 32)) return 1;
    if (gpb_mdt_parse(sheng_zap_firmware, sizeof sheng_zap_firmware, AG5G_REGION_BYTES, m) || m->meta_bytes != AG5G_META_BYTES || m->loads != 1 ||
        m->max_addr - m->min_addr != AG5G_SPAN || m->offset[0] != AG5G_LOAD_OFFSET || m->file_bytes[0] != AG5G_LOAD_BYTES || m->mem_bytes[0] != AG5G_LOAD_BYTES ||
        m->addr[0] != m->min_addr)
        return 2;
    // the region must not be memory XNU uses
    IOLog("AMETHYST GPU-CX: g5f region %llx+%x, XNU memory %llx+%llx\n", static_cast<unsigned long long>(AG5G_REGION), AG5G_REGION_BYTES,
          static_cast<unsigned long long>(gPhysBase), static_cast<unsigned long long>(gPhysSize));
    if ((AG5G_REGION < gPhysBase + gPhysSize && AG5G_REGION + AG5G_REGION_BYTES > gPhysBase) || pmap_valid_address(AG5G_REGION) ||
        pmap_valid_address(AG5G_REGION + AG5G_SPAN))
        return 3;
    gZapMeta = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
        static_cast<IOOptionBits>(kIODirectionInOut) | static_cast<IOOptionBits>(kIOMemoryMapperNone) | static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous),
        AG5F_PAGE, 0xfffff000ull);   // upstream's request; this kernel does not enforce the 32-bit limit
    if (!gZapMeta || gZapMeta->prepare() != kIOReturnSuccess) return 4;
    gZapMetaVa = static_cast<uint8_t *>(gZapMeta->getBytesNoCopy());
    IOByteCount length = 0;
    const uint64_t pa = gZapMeta->getPhysicalSegment(0, &length, kIOMemoryMapperNone);
    if (!gZapMetaVa || !pa || (pa & 0xfffu) || length < AG5F_PAGE) return 4;
    __builtin_memset(gZapMetaVa, 0, AG5F_PAGE);
    gpb_mdt_metadata(sheng_zap_firmware, m, gZapMetaVa);
    if (NativeAdrenoMaintainOwnedPages(gZapMetaVa, AG5F_PAGE, NativeAdrenoCleanInvalidate) != kIOReturnSuccess) return 4;   // to memory
    __asm__ volatile("dsb sy" ::: "memory");
    if (__builtin_memcmp(gZapMetaVa, sheng_zap_firmware, m->header_bytes) ||
        __builtin_memcmp(gZapMetaVa + m->header_bytes, sheng_zap_firmware + m->hash_offset, m->hash_bytes))
        return 4;
    IODeviceMemory *region = IODeviceMemory::withRange(AG5G_REGION, AG5G_REGION_BYTES);
    if (region) {gZapRegion = region->map(kIOMapAnywhere | kIOMapWriteCombineCache); region->release();}
    if (!gZapRegion || !gZapRegion->getVirtualAddress() || gZapRegion->getLength() < AG5G_REGION_BYTES) return 5;
    g.meta_pa = pa;
    g.zap = sheng_zap_firmware;
    amethyst_gpu_g5f_result.meta_pa = pa;
    IOLog("AMETHYST GPU-CX: g5f zap ok to send: %u bytes, metadata %x at physical %llx, load %x bytes\n", AG5G_ZAP_BYTES, m->meta_bytes,
          static_cast<unsigned long long>(pa), AG5G_LOAD_BYTES);
    return 0;
}
// The load segment into the region (after mem_setup, before auth_and_reset), then read back.
bool g5fRegion() {
    ag5g_guard &g = amethyst_gpu_g5f_guard;
    ag5g_result &r = amethyst_gpu_g5f_result;
    volatile uint8_t *to = reinterpret_cast<volatile uint8_t *>(gZapRegion->getVirtualAddress());
    IOLog("AMETHYST GPU-CX: g5f writing %x bytes into the region\n", AG5G_LOAD_BYTES);
    g5fLogged();
    g5fShow("G5F REGION WRITE", "9EA9A000 BYTES 378");
    for (uint32_t i = 0; i < AG5G_LOAD_BYTES; ++i) {
        if (!ag5g_region_allowed(&g, i, sheng_zap_firmware[AG5G_LOAD_OFFSET + i])) return false;
        to[i] = sheng_zap_firmware[AG5G_LOAD_OFFSET + i];
    }
    __asm__ volatile("dsb sy" ::: "memory");
    for (uint32_t i = 0; i < AG5G_LOAD_BYTES; ++i) r.region_bad += to[i] != sheng_zap_firmware[AG5G_LOAD_OFFSET + i];
    IOLog("AMETHYST GPU-CX: g5f region read-back: %u bytes differ\n", r.region_bad);
    return !r.region_bad;
}
int g5fIdle(void *) {   // between two looks at the fence: no log line here
    static const ag4f_io gmu = {nullptr, g4fSeqRead, g4fSeqWrite, g4dBarrier, delayUs, g4fNow, nullptr};
    IODelay(20);
    if (++gFencePolls > AG5F_FENCE_POLLS) return 1;
    const unsigned e = ag4f_health(&gmu, 0, 0);
    if (e) {amethyst_gpu_g5f_result.stop = e == AG4F_IO ? AG5E_IO : AG5E_FAULT; return 1;}
    return 0;
}
bool g5fState() {
    ag5g_result &r = amethyst_gpu_g5f_result;
    if (!g5fGate()) return false;
    if (g5eRead(AG5F_WIN_GPU, 0x2018, &r.rptr) || g5eRead(AG5F_WIN_GPU, 0x0048, &r.rbbm) || g5eRead(AG5F_WIN_GPU, 0x01a8, &r.int0) ||
        g5eRead(AG5F_WIN_GPU, 0x22d4, &r.cp_global) || g5eRead(AG5F_WIN_SMMU, 0x20058, &r.fsr) || g5eRead(AG5F_WIN_SMMU, 0x00048, &r.gfsr) ||
        g5eRead(AG5F_WIN_GMU, AG5F_CX_BUSY, &r.cx_busy)) {r.stop = AG5E_IO; return false;}
    r.state_read = 1;
    return true;
}
uint32_t g5fTrust() {return AG_MMIO_READ32(gG4dVa[AG4D_WIN_GPU] + AG5G_TRUST);}   // read only
void g5fExit() {
    ag5g_guard &g = amethyst_gpu_g5f_guard;
    ag5g_result &r = amethyst_gpu_g5f_result;
    volatile uint32_t *scratch = static_cast<volatile uint32_t *>(gGpuContext->buffer(4).mapping());
    if (!g5fGate() || g5eRead(AG5F_WIN_SMMU, 0x00048, &r.gfsr_before)) return;
    r.trust_before = g5fTrust();
    uint32_t words[6], fence = 0, observed = 0;
    for (unsigned i = 0; i < 6; ++i) words[i] = ag5g_ring_tail[i];
    r.submit_status = static_cast<unsigned>(gRing->submit(words, 6, &fence));
    if (g.dropped) r.wptr_dropped = 1;
    if (r.submit_status || r.wptr_dropped || g.refused || r.stop) return;
    const NativeAdrenoRingClock clock = {nullptr, g5eNow, g5fIdle};
    gFencePolls = 0;
    r.fence_state = static_cast<unsigned>(gRing->wait(fence, &clock, AG5F_FENCE_US, &observed));
    r.observed = observed;
    r.fence4 = !r.fence_state && !r.stop && fence == 4u;
    if (!r.stop && !g5eAcquire(nullptr, scratch, AG5F_PAGE)) r.scratch = scratch[1];
    const uint64_t begin = g4fNow(nullptr);
    for (unsigned i = 0; i < 5000; ++i) {   // idle: <= 100 ms
        if (!g5fState()) return;
        if (ag5g_idle_now(r.rptr, r.rbbm, r.int0, r.cx_busy)) {r.idle = 1; break;}
        if (!r.fence4 || ag5g_faulted(&r) || g4fNow(nullptr) - begin > AG5F_IDLE_US) break;
        IODelay(20);
    }
    if (!g5fGate()) return;
    r.trust_after = g5fTrust();
    IOLog("AMETHYST GPU-CX: g5f exit fence %s seen=%u polls=%u scratch=%08x rptr=%u rbbm=%08x int=%08x cp_int=%08x fsr=%08x gfsr %08x>%08x cx_busy=%08x trust_cntl %08x>%08x\n",
          r.fence4 ? "done" : "MISSING", observed, gFencePolls, r.scratch, r.rptr, r.rbbm, r.int0, r.cp_global, r.fsr, r.gfsr_before, r.gfsr, r.cx_busy, r.trust_before,
          r.trust_after);
    if (!r.fence4 || r.scratch != AG5G_SCRATCH_VALUE || ag5g_faulted(&r) || !r.idle || r.trust_after) return;
    g.fence4_seen = 1;
    // a8xx_hw_init: GMEM_PROTECT after the secure-mode exit, through the BR aperture
    if (!g5fStore(AG5F_APERTURE, AG5F_APERTURE_BR) && !g5fStore(AG5G_GMEM_OFFSET, AG5G_GMEM_VALUE)) (void)g5fStore(AG5F_APERTURE, 0);
    (void)g5fState();
}
// 0, or the AG4F_ failure for G4f's clean stop (GMU fault, lost GX or a failed access). A refusal by TrustZone goes on to the release and power-down.
unsigned g5fZap() {
    ag5g_guard &g = amethyst_gpu_g5f_guard;
    ag5g_result &r = amethyst_gpu_g5f_result;
    if (ag5f_verdict(&amethyst_gpu_g5e_guard, &amethyst_gpu_g5e_result) != 1) {AGV("AMETHYST GPU-CX: g5f skipped: the CP start is not clean\n"); return 0;}
    r.ran = 1;
    uint32_t *pwrup = static_cast<uint32_t *>(gGpuContext->buffer(3).mapping());
    g.enabled = 1;
    g.ring = static_cast<uint32_t *>(gGpuContext->buffer(1).mapping());
    g.pwrup = pwrup;
    IOLog("AMETHYST GPU-CX: g5f list: %u reads, %u aperture writes\n", AG5G_LIST_READS, AG5G_APERTURES);
    size_t written = 0;
    r.list_status = static_cast<unsigned>(NativeAdrenoPwrupList::buildA810(g5fListRead, g5fListWrite, nullptr, reinterpret_cast<uint8_t *>(pwrup), AG5F_PAGE, &written));
    r.list_bytes = static_cast<unsigned>(written);
    r.list_bad = r.list_status ? 0 : ag5g_list_check(pwrup);
    if (!r.list_status && g5ePublish(nullptr, pwrup, AG5F_PAGE)) r.list_status = 1;
    for (uint32_t i = 0; i < AG5G_LIST_WORDS; ++i) g.list_copy[i] = pwrup[i];
    IOLog("AMETHYST GPU-CX: g5f list status=%x bytes=%u counts=%08x reads=%u apertures=%u check=%u\n", r.list_status, r.list_bytes, pwrup[3], g.list_reads, g.apertures,
          r.list_bad);
    const bool list_ok = !r.stop && !g.refused && !r.list_status && !r.list_bad && r.list_bytes == AG5G_LIST_BYTES;
    if (list_ok) {
        gpb_mdt m;
        r.precondition = g5fZapPrepare(&m);
        if (r.precondition) AGV("AMETHYST GPU-CX: g5f zap not sent: precondition %u\n", r.precondition);
        else {
            bool ok = true;
            for (unsigned n = 0; ok && n < AG5G_CALLS; ++n) {
                if (n == AG5G_AUTH) ok = g5fRegion();
                if (ok) ok = g5fCall(n);
            }
            if (ok) g5fExit();
            else AGV("AMETHYST GPU-CX: g5f stopped: no further call, no secure-mode exit; the CP stays in secure mode\n");
        }
    }
    g.enabled = 0;
    const int v = ag5g_verdict(&g, &r);
    AGV("AMETHYST GPU-CX: g5f %s calls=%u/%u region=%u refused=%u exit=%u retries=%u gmem=%u flushed=%u flush_failed=%u code=%d\n", v == 1 ? "ok" : "FAILED", g.done,
          AG5G_CALLS, g.region_next, g.refused, g.exit_stored, g.retries, g.gmem, r.flushes, r.flush_failed, v);
    if (g.refused) AGV("AMETHYST GPU-CX: g5f REFUSED first: %05x value %016llx\n", g.first_refused_offset, static_cast<unsigned long long>(g.first_refused_value));
    if (gZapRegion) {gZapRegion->release(); gZapRegion = nullptr;}   // the mapping only: the region and the metadata page stay
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G5F %s CODE %d", v == 1 ? "OK" : "FAIL", v);
    snprintf(line2, sizeof line2, "CALLS %u/%u SCR %08X", g.done, AG5G_CALLS, r.scratch);
    g5fShow(line1, line2);
    static const unsigned as_g4f[] = {0, AG4F_IO, AG4F_FAULT, AG4F_GX_NOT_ON, AG4F_REFUSED};
    return as_g4f[r.stop];
}

// ---- G6a: a render target mapped through the GPU's SMMU context, three CP writes into it (AmethystGpuG6a.h). ----
NativeAdrenoMemory gRt;   // never released: it stays mapped for the rest of the boot
void g6aShow(const char *line1) {
    char line2[AG5S_COLS + 1];
    snprintf(line2, sizeof line2, "IOVA %08X WPTR %u", AG6A_IOVA, AG6A_RING_USED);
    g5dShow(line1, line2);
}
void g6aLogged() {g5Flush(amethyst_gpu_g6a_result.flushes, amethyst_gpu_g6a_result.flush_failed);}
bool g6aGate() {
    const unsigned e = g5dGate(nullptr);
    if (e && !amethyst_gpu_g6a_result.stop) amethyst_gpu_g6a_result.stop = e;
    return !amethyst_gpu_g6a_result.stop;
}
__attribute__((noinline)) int g6aStore(uint32_t offset, uint32_t value) {
    if (gGrDown) return 1;   // GR-1a: CX off
    ag6a_guard &g = amethyst_gpu_g6a_guard;
    if (!gG4dVa[AG4D_WIN_GPU] || (offset & 3u) || offset > kG4dBytes[AG4D_WIN_GPU] - 4u || !g6aGate()) return 1;
    const int allowed = ag6a_wptr_allowed(&g, offset, value);   // never reaches the bus when refused
    if (!allowed) return 1;
    if (allowed == 2) {
        IOLog("AMETHYST GPU-CX: g6a store gpu %05x = %08x\n", offset, value);
        g6aLogged();
        g6aShow("G6A THREE CP WRITES");
    }
    AG_MMIO_WRITE32(gG4dVa[AG4D_WIN_GPU] + offset, value);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
int g6aIdle(void *) {   // between two looks at the fence: no log line here
    static const ag4f_io gmu = {nullptr, g4fSeqRead, g4fSeqWrite, g4dBarrier, delayUs, g4fNow, nullptr};
    IODelay(20);
    if (++gFencePolls > AG5F_FENCE_POLLS) return 1;
    const unsigned e = ag4f_health(&gmu, 0, 0);
    if (e) {amethyst_gpu_g6a_result.stop = e == AG4F_IO ? AG5E_IO : AG5E_FAULT; return 1;}
    return 0;
}
bool g6aState() {
    ag6a_result &r = amethyst_gpu_g6a_result;
    if (!g6aGate()) return false;
    if (g5eRead(AG5F_WIN_GPU, 0x2018, &r.rptr) || g5eRead(AG5F_WIN_GPU, 0x0048, &r.rbbm) || g5eRead(AG5F_WIN_GPU, 0x01a8, &r.int0) ||
        g5eRead(AG5F_WIN_GPU, 0x22d4, &r.cp_global) || g5eRead(AG5F_WIN_SMMU, 0x20058, &r.fsr) || g5eRead(AG5F_WIN_SMMU, 0x20060, &r.far_lo) ||
        g5eRead(AG5F_WIN_SMMU, 0x20064, &r.far_hi) || g5eRead(AG5F_WIN_SMMU, 0x00048, &r.gfsr) || g5eRead(AG5F_WIN_GMU, AG5F_CX_BUSY, &r.cx_busy)) {
        r.stop = AG5E_IO;
        return false;
    }
    r.state_read = 1;
    return true;
}
// Allocate, poison, map. The G5b guard stays closed: a store the map tried on the SMMU never reaches the bus, is counted here and fails the stage.
bool g6aMap(NativeAdrenoVm *vm) {
    ag6a_result &r = amethyst_gpu_g6a_result;
    const unsigned bits = amethyst_gpu_g5b_result.oas;
    r.alloc_status = static_cast<unsigned>(gRt.allocate(AG6A_BYTES, bits, false, AG6A_BYTES));
    uint32_t *buffer = static_cast<uint32_t *>(gRt.mapping());
    if (r.alloc_status || !buffer || !gRt.spanCount()) {if (!r.alloc_status) r.alloc_status = 1; return false;}
    r.spans = static_cast<unsigned>(gRt.spanCount());
    r.physical = gRt.spans()[0].physical;
    for (uint32_t i = 0; i < AG6A_WORDS; ++i) buffer[i] = AG6A_POISON;
    if (g5ePublish(nullptr, buffer, AG6A_BYTES)) {r.alloc_status = 1; return false;}
    IOLog("AMETHYST GPU-CX: g6a buffer %x bytes in %u spans, first at physical %llx; mapping at iova %x\n", AG6A_BYTES, r.spans,
          static_cast<unsigned long long>(r.physical), AG6A_IOVA);
    g6aLogged();
    g6aShow("G6A MAP RT");
    const ag5c_guard closed = amethyst_gpu_g5b_guard;
    uint64_t handle = 0;
    r.map_status = static_cast<unsigned>(vm->map(&gRt, 0, AG6A_IOVA, AG6A_PERMISSIONS, AG6A_WRITEBACK, AG6A_SHAREABILITY, &handle));
    r.smmu_attempts = amethyst_gpu_g5b_guard.refused - closed.refused;
    if (r.smmu_attempts) {r.smmu_offset = amethyst_gpu_g5b_guard.first_refused_offset; r.smmu_value = amethyst_gpu_g5b_guard.first_refused_value;}
    amethyst_gpu_g5b_guard = closed;   // G5b's own verdict is not changed by this stage
    uint64_t iova = 0;
    size_t bytes = 0;
    unsigned permissions = 0;
    r.mapping_bad = r.map_status || !handle || vm->describe(handle, &iova, &bytes, &permissions) != kIOReturnSuccess || iova != AG6A_IOVA || bytes != AG6A_BYTES ||
                    permissions != AG6A_PERMISSIONS;
    IOLog("AMETHYST GPU-CX: g6a map st=%x smmu_stores_tried=%u check=%u\n", r.map_status, r.smmu_attempts, r.mapping_bad);
    if (r.smmu_attempts) AGV("AMETHYST GPU-CX: g6a REFUSED smmu store %05x = %016llx\n", r.smmu_offset, static_cast<unsigned long long>(r.smmu_value));
    return !r.map_status && !r.smmu_attempts && !r.mapping_bad;
}
void g6aWrites() {
    ag6a_guard &g = amethyst_gpu_g6a_guard;
    ag6a_result &r = amethyst_gpu_g6a_result;
    uint32_t *buffer = static_cast<uint32_t *>(gRt.mapping());
    if (g5eAcquire(nullptr, buffer, AG6A_BYTES)) {r.precondition = 1; return;}
    for (uint32_t i = 0; i < AG6A_WORDS; ++i) r.poison_bad += buffer[i] != AG6A_POISON;
    if (r.poison_bad || !g6aGate() || g5eRead(AG5F_WIN_SMMU, 0x00048, &r.gfsr_before)) {r.precondition = 1; return;}
    g.ring = static_cast<uint32_t *>(gGpuContext->buffer(1).mapping());
    g.mapped = 1;
    g.enabled = 1;
    uint32_t words[12], fence = 0, observed = 0;
    for (unsigned i = 0; i < 12; ++i) words[i] = ag6a_words[i];
    r.submit_status = static_cast<unsigned>(gRing->submit(words, 12, &fence));
    if (g.dropped) r.wptr_dropped = 1;
    if (r.submit_status || r.wptr_dropped || g.refused || r.stop) return;
    const NativeAdrenoRingClock clock = {nullptr, g5eNow, g6aIdle};
    gFencePolls = 0;
    r.fence_state = static_cast<unsigned>(gRing->wait(fence, &clock, AG5F_FENCE_US, &observed));
    r.observed = observed;
    r.fence5 = !r.fence_state && !r.stop && fence == 5u;
    const uint64_t begin = g4fNow(nullptr);
    for (unsigned i = 0; i < 5000; ++i) {   // idle: <= 100 ms
        if (!g6aState()) return;
        if (ag6a_idle_now(r.rptr, r.rbbm, r.int0, r.cx_busy)) {r.idle = 1; break;}
        if (!r.fence5 || ag6a_faulted(&r) || g4fNow(nullptr) - begin > AG5F_IDLE_US) break;
        IODelay(20);
    }
    if (r.stop || g5eAcquire(nullptr, buffer, AG6A_BYTES)) return;
    ag6a_check(buffer, &r);
}
// 0, or the AG4F_ failure for G4f's clean stop: a GMU, CP or SMMU fault, lost GX or a failed access. Anything else goes on to the release and power-down.
unsigned g6aRenderTarget() {
    ag6a_guard &g = amethyst_gpu_g6a_guard;
    ag6a_result &r = amethyst_gpu_g6a_result;
    if (ag5g_verdict(&amethyst_gpu_g5f_guard, &amethyst_gpu_g5f_result) != 1) {AGV("AMETHYST GPU-CX: g6a skipped: the zap stage is not clean\n"); return 0;}
    r.ran = 1;
    NativeAdrenoVm *vm = gGpuContext->vm();
    if (!vm || !gRing) r.precondition = 1;
    else if (g6aGate() && g6aMap(vm)) g6aWrites();
    g.enabled = 0;
    const int v = ag6a_verdict(&g, &r);
    IOLog("AMETHYST GPU-CX: g6a words %08x %08x %08x bad=%u first_bad=%x value=%08x\n", r.got[0], r.got[1], r.got[2], r.bad_words, r.first_bad, r.first_bad_value);
    IOLog("AMETHYST GPU-CX: g6a state fence %s seen=%u polls=%u rptr=%u rbbm=%08x int=%08x cp_int=%08x fsr=%08x far=%08x%08x gfsr %08x>%08x cx_busy=%08x\n",
          r.fence5 ? "done" : "MISSING", r.observed, gFencePolls, r.rptr, r.rbbm, r.int0, r.cp_global, r.fsr, r.far_hi, r.far_lo, r.gfsr_before, r.gfsr, r.cx_busy);
    AGV("AMETHYST GPU-CX: g6a %s map=%x smmu_tried=%u stores=%u refused=%u retries=%u flushed=%u flush_failed=%u code=%d\n", v == 1 ? "ok" : "FAILED", r.map_status,
          r.smmu_attempts, g.wptr_stored, g.refused, g.retries, r.flushes, r.flush_failed, v);
    if (g.refused) AGV("AMETHYST GPU-CX: g6a REFUSED first: %05x = %08x\n", g.first_refused_offset, g.first_refused_value);
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G6A %s CODE %d", v == 1 ? "OK" : "FAIL", v);
    snprintf(line2, sizeof line2, "BAD %u W0 %08X", r.bad_words, r.got[0]);
    g5dShow(line1, line2);
    if (r.stop) {
        static const unsigned as_g4f[] = {0, AG4F_IO, AG4F_FAULT, AG4F_GX_NOT_ON, AG4F_REFUSED};
        return as_g4f[r.stop];
    }
    return r.state_read && ag6a_faulted(&r) ? static_cast<unsigned>(AG4F_FAULT) : 0u;
}

// ---- G6b: the first draw. The 2D engine solid-fills a square of G6a's render target; every word is read back (AmethystGpuG6b.h). ----
void g6bShow(const char *line1) {
    char line2[AG5S_COLS + 1];
    snprintf(line2, sizeof line2, "WPTR %u COLOR %08X", AG6B_RING_USED, AG6B_COLOR);
    g5dShow(line1, line2);
}
bool g6bGate() {
    const unsigned e = g5dGate(nullptr);
    if (e && !amethyst_gpu_g6b_result.stop) amethyst_gpu_g6b_result.stop = e;
    return !amethyst_gpu_g6b_result.stop;
}
__attribute__((noinline)) int g6bStore(uint32_t offset, uint32_t value) {
    if (gGrDown) return 1;   // GR-1a: CX off
    ag6a_guard &g = amethyst_gpu_g6b_guard;
    ag6b_result &r = amethyst_gpu_g6b_result;
    if (!gG4dVa[AG4D_WIN_GPU] || (offset & 3u) || offset > kG4dBytes[AG4D_WIN_GPU] - 4u || !g6bGate()) return 1;
    const int allowed = ag6b_wptr_allowed(&g, offset, value);   // never reaches the bus when refused
    if (!allowed) return 1;
    if (allowed == 2) {
        IOLog("AMETHYST GPU-CX: g6b store gpu %05x = %08x\n", offset, value);
        g5Flush(r.flushes, r.flush_failed);
        g6bShow("G6B 2D FILL");
    }
    AG_MMIO_WRITE32(gG4dVa[AG4D_WIN_GPU] + offset, value);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
int g6bIdle(void *) {   // between two looks at the fence: no log line here
    static const ag4f_io gmu = {nullptr, g4fSeqRead, g4fSeqWrite, g4dBarrier, delayUs, g4fNow, nullptr};
    IODelay(20);
    if (++gFencePolls > AG5F_FENCE_POLLS) return 1;
    const unsigned e = ag4f_health(&gmu, 0, 0);
    if (e) {amethyst_gpu_g6b_result.stop = e == AG4F_IO ? AG5E_IO : AG5E_FAULT; return 1;}
    return 0;
}
bool g6bState() {
    ag6b_result &r = amethyst_gpu_g6b_result;
    if (!g6bGate()) return false;
    if (g5eRead(AG5F_WIN_GPU, 0x2018, &r.rptr) || g5eRead(AG5F_WIN_GPU, 0x0048, &r.rbbm) || g5eRead(AG5F_WIN_GPU, 0x01a8, &r.int0) ||
        g5eRead(AG5F_WIN_GPU, 0x22d4, &r.cp_global) || g5eRead(AG5F_WIN_SMMU, 0x20058, &r.fsr) || g5eRead(AG5F_WIN_SMMU, 0x20060, &r.far_lo) ||
        g5eRead(AG5F_WIN_SMMU, 0x20064, &r.far_hi) || g5eRead(AG5F_WIN_SMMU, 0x00048, &r.gfsr) || g5eRead(AG5F_WIN_GMU, AG5F_CX_BUSY, &r.cx_busy)) {
        r.stop = AG5E_IO;
        return false;
    }
    r.state_read = 1;
    return true;
}
void g6bDraw() {
    ag6a_guard &g = amethyst_gpu_g6b_guard;
    ag6b_result &r = amethyst_gpu_g6b_result;
    uint32_t *buffer = static_cast<uint32_t *>(gRt.mapping());
    // poison again and push it to memory; G6a left its three words
    for (uint32_t i = 0; i < AG6A_WORDS; ++i) buffer[i] = AG6A_POISON;
    if (g5ePublish(nullptr, buffer, AG6A_BYTES) || g5eAcquire(nullptr, buffer, AG6A_BYTES)) {r.precondition = 1; return;}
    for (uint32_t i = 0; i < AG6A_WORDS; ++i) r.poison_bad += buffer[i] != AG6A_POISON;
    if (r.poison_bad || !g6bGate() || g5eRead(AG5F_WIN_SMMU, 0x00048, &r.gfsr_before)) {r.precondition = 1; return;}
    g.ring = static_cast<uint32_t *>(gGpuContext->buffer(1).mapping());
    g.mapped = 1;
    g.enabled = 1;
    uint32_t words[AG6B_WORDS], fence = 0, observed = 0;
    for (unsigned i = 0; i < AG6B_WORDS; ++i) words[i] = ag6b_words[i];
    r.submit_status = static_cast<unsigned>(gRing->submit(words, AG6B_WORDS, &fence));
    if (g.dropped) r.wptr_dropped = 1;
    if (r.submit_status || r.wptr_dropped || g.refused || r.stop) return;
    const NativeAdrenoRingClock clock = {nullptr, g5eNow, g6bIdle};
    gFencePolls = 0;
    r.fence_state = static_cast<unsigned>(gRing->wait(fence, &clock, AG5F_FENCE_US, &observed));
    r.observed = observed;
    r.fence6 = !r.fence_state && !r.stop && fence == 6u;
    const uint64_t begin = g4fNow(nullptr);
    for (unsigned i = 0; i < 5000; ++i) {   // idle: <= 100 ms
        if (!g6bState()) return;
        if (ag6b_idle_now(r.rptr, r.rbbm, r.int0, r.cx_busy)) {r.idle = 1; break;}
        if (!r.fence6 || ag6b_faulted(&r) || g4fNow(nullptr) - begin > AG5F_IDLE_US) break;
        IODelay(20);
    }
    if (r.stop || g5eAcquire(nullptr, buffer, AG6A_BYTES)) return;
    ag6b_check(buffer, &r);
}
// 0, or the AG4F_ failure for G4f's clean stop, as G6a.
unsigned g6bFill() {
    ag6a_guard &g = amethyst_gpu_g6b_guard;
    ag6b_result &r = amethyst_gpu_g6b_result;
    if (ag6a_verdict(&amethyst_gpu_g6a_guard, &amethyst_gpu_g6a_result) != 1) {AGV("AMETHYST GPU-CX: g6b skipped: the render target stage is not clean\n"); return 0;}
    r.ran = 1;
    IOLog("AMETHYST GPU-CX: g6b 2d fill: square %u,%u-%u,%u colour %08x, %u ring words\n", AG6B_FIRST, AG6B_FIRST, AG6B_LAST, AG6B_LAST, AG6B_COLOR, AG6B_WORDS);
    g5Flush(r.flushes, r.flush_failed);
    g6bDraw();
    g.enabled = 0;
    const int v = ag6b_verdict(&g, &r);
    IOLog("AMETHYST GPU-CX: g6b pixels inside=%u outside=%u bad=%u center=%08x corner=%08x first_bad=%x value=%08x\n", r.inside_ok, r.outside_ok, r.bad_words, r.center,
          r.corner, r.first_bad, r.first_bad_value);
    IOLog("AMETHYST GPU-CX: g6b state fence %s seen=%u polls=%u rptr=%u rbbm=%08x int=%08x cp_int=%08x fsr=%08x far=%08x%08x gfsr %08x>%08x cx_busy=%08x\n",
          r.fence6 ? "done" : "MISSING", r.observed, gFencePolls, r.rptr, r.rbbm, r.int0, r.cp_global, r.fsr, r.far_hi, r.far_lo, r.gfsr_before, r.gfsr, r.cx_busy);
    AGV("AMETHYST GPU-CX: g6b %s stores=%u refused=%u retries=%u flushed=%u flush_failed=%u code=%d\n", v == 1 ? "ok" : "FAILED", g.wptr_stored, g.refused,
          g.retries, r.flushes, r.flush_failed, v);
    if (g.refused) AGV("AMETHYST GPU-CX: g6b REFUSED first: %05x = %08x\n", g.first_refused_offset, g.first_refused_value);
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G6B %s CODE %d", v == 1 ? "OK" : "FAIL", v);
    snprintf(line2, sizeof line2, "BAD %u MID %08X", r.bad_words, r.center);
    g5dShow(line1, line2);
    if (r.stop) {
        static const unsigned as_g4f[] = {0, AG4F_IO, AG4F_FAULT, AG4F_GX_NOT_ON, AG4F_REFUSED};
        return as_g4f[r.stop];
    }
    return r.state_read && ag6b_faulted(&r) ? static_cast<unsigned>(AG4F_FAULT) : 0u;
}

// ---- G6c: the first visible GPU frame. The console's pages are adopted (black), mapped, and the 2D engine fills them (AmethystGpuG6c.h). ----
// From the write-pointer store to the end of the hold nothing is logged or drawn by this file: the results are reported after the hold.
NativeAdrenoMemory gBand;   // never released
// G6d, the default since G7b (amethyst-gpu-quiet=0 turns it off): XNU's video console writes into the band too (G6c: 21858 bad pixels, the first 00ffffff). Its writers all test
// disableConsoleOutput (serial_console.c); the message log does not. Set before the band is zeroed, put back to what it was after the hold. The screen
// text of this file is drawn directly and is not affected; a panic in between might not show on the screen.
bool gQuiet;
int gQuietSaved;
void g6dQuiet() {
    unsigned value = 1;
    if (PE_parse_boot_argn("amethyst-gpu-quiet", &value, sizeof value) && value == 0) return;
    AGV("AMETHYST GPU-CX: g6d console off the screen until the end of the hold\n");
    gQuietSaved = __atomic_load_n(&disableConsoleOutput, __ATOMIC_SEQ_CST);
    __atomic_store_n(&disableConsoleOutput, 1, __ATOMIC_SEQ_CST);
    gQuiet = true;
    IOSleep(200);   // a writer already inside the console finishes before the band is zeroed
}
void g6dRestore() {
    if (!gQuiet) return;
    __atomic_store_n(&disableConsoleOutput, gQuietSaved, __ATOMIC_SEQ_CST);
    gQuiet = false;
    AGV("AMETHYST GPU-CX: g6d console restored (%d)\n", gQuietSaved);
}
bool g6cGate() {
    const unsigned e = g5dGate(nullptr);
    if (e && !amethyst_gpu_g6c_result.stop) amethyst_gpu_g6c_result.stop = e;
    return !amethyst_gpu_g6c_result.stop;
}
__attribute__((noinline)) int g6cStore(uint32_t offset, uint32_t value) {
    if (gGrDown) return 1;   // GR-1a: CX off
    ag6a_guard &g = amethyst_gpu_g6c_guard;
    ag6c_result &r = amethyst_gpu_g6c_result;
    if (!gG4dVa[AG4D_WIN_GPU] || (offset & 3u) || offset > kG4dBytes[AG4D_WIN_GPU] - 4u || !g6cGate()) return 1;
    const int allowed = ag6c_wptr_allowed(&g, offset, value);   // never reaches the bus when refused
    if (!allowed) return 1;
    if (allowed == 2) {
        IOLog("AMETHYST GPU-CX: g6c store gpu %05x = %08x\n", offset, value);
        g5Flush(r.flushes, r.flush_failed);
        g5dShow("G6C DRAWING THE FRAME", "HOLD 10 S AFTER");
    }
    AG_MMIO_WRITE32(gG4dVa[AG4D_WIN_GPU] + offset, value);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
int g6cIdle(void *) {
    static const ag4f_io gmu = {nullptr, g4fSeqRead, g4fSeqWrite, g4dBarrier, delayUs, g4fNow, nullptr};
    IODelay(20);
    if (++gFencePolls > AG5F_FENCE_POLLS) return 1;
    const unsigned e = ag4f_health(&gmu, 0, 0);
    if (e) {amethyst_gpu_g6c_result.stop = e == AG4F_IO ? AG5E_IO : AG5E_FAULT; return 1;}
    return 0;
}
bool g6cState() {
    ag6c_result &r = amethyst_gpu_g6c_result;
    if (!g6cGate()) return false;
    if (g5eRead(AG5F_WIN_GPU, 0x2018, &r.rptr) || g5eRead(AG5F_WIN_GPU, 0x0048, &r.rbbm) || g5eRead(AG5F_WIN_GPU, 0x01a8, &r.int0) ||
        g5eRead(AG5F_WIN_GPU, 0x22d4, &r.cp_global) || g5eRead(AG5F_WIN_SMMU, 0x20058, &r.fsr) || g5eRead(AG5F_WIN_SMMU, 0x20060, &r.far_lo) ||
        g5eRead(AG5F_WIN_SMMU, 0x20064, &r.far_hi) || g5eRead(AG5F_WIN_SMMU, 0x00048, &r.gfsr) || g5eRead(AG5F_WIN_GMU, AG5F_CX_BUSY, &r.cx_busy)) {
        r.stop = AG5E_IO;
        return false;
    }
    r.state_read = 1;
    return true;
}
bool g6cMap(NativeAdrenoVm *vm) {
    ag6c_result &r = amethyst_gpu_g6c_result;
    PE_Video v = {};
    r.console_bad = PE_current_console(&v) || !ag6c_console_ok(v.v_baseAddr, static_cast<uint32_t>(v.v_width), static_cast<uint32_t>(v.v_height),
                                                             static_cast<uint32_t>(v.v_rowBytes), static_cast<uint32_t>(v.v_depth));
    if (r.console_bad) {
        AGV("AMETHYST GPU-CX: g6c console %lx %lux%lu row %lu depth %lu is not the one the words were made for: nothing mapped\n", v.v_baseAddr, v.v_width,
              v.v_height, v.v_rowBytes, v.v_depth);
        return false;
    }
    r.fb_base = v.v_baseAddr;
    IOLog("AMETHYST GPU-CX: g6c adopting console rows %u-%u: physical %llx + %x at iova %x (the band goes black)\n", AG6C_FIRST_ROW, AG6C_LAST_ROW,
          static_cast<unsigned long long>(r.fb_base + AG6C_MAP_OFFSET), AG6C_MAP_BYTES, AG6C_IOVA);
    g5Flush(r.flushes, r.flush_failed);
    g5dShow("G6C MAP THE SCREEN", "ROWS 856-1879");
    g6dQuiet();
    r.adopt_status = static_cast<unsigned>(gBand.adopt(r.fb_base + AG6C_MAP_OFFSET, AG6C_MAP_BYTES, amethyst_gpu_g5b_result.oas, AG6C_MAP_BYTES));
    if (r.adopt_status || !gBand.mapping()) {if (!r.adopt_status) r.adopt_status = 1; return false;}
    const ag5c_guard closed = amethyst_gpu_g5b_guard;
    uint64_t handle = 0;
    r.map_status = static_cast<unsigned>(vm->map(&gBand, 0, AG6C_IOVA, AG6A_PERMISSIONS, AG6A_WRITEBACK, AG6A_SHAREABILITY, &handle));
    r.smmu_attempts = amethyst_gpu_g5b_guard.refused - closed.refused;
    if (r.smmu_attempts) {r.smmu_offset = amethyst_gpu_g5b_guard.first_refused_offset; r.smmu_value = amethyst_gpu_g5b_guard.first_refused_value;}
    amethyst_gpu_g5b_guard = closed;
    uint64_t iova = 0;
    size_t bytes = 0;
    unsigned permissions = 0;
    r.mapping_bad = r.map_status || !handle || vm->describe(handle, &iova, &bytes, &permissions) != kIOReturnSuccess || iova != AG6C_IOVA ||
                    bytes != AG6C_MAP_BYTES || permissions != AG6A_PERMISSIONS;
    IOLog("AMETHYST GPU-CX: g6c map adopt=%x st=%x smmu_stores_tried=%u check=%u\n", r.adopt_status, r.map_status, r.smmu_attempts, r.mapping_bad);
    return !r.map_status && !r.smmu_attempts && !r.mapping_bad;
}
void g6cDraw() {
    ag6a_guard &g = amethyst_gpu_g6c_guard;
    ag6c_result &r = amethyst_gpu_g6c_result;
    if (!g6cGate() || g5eRead(AG5F_WIN_SMMU, 0x00048, &r.gfsr_before)) {r.precondition = 1; return;}
    static uint32_t words[AG6C_WORDS];
    for (unsigned i = 0; i < AG6C_WORDS; ++i) words[i] = ag6c_words[i];
    g.ring = static_cast<uint32_t *>(gGpuContext->buffer(1).mapping());
    g.mapped = 1;
    g.enabled = 1;
    uint32_t fence = 0, observed = 0;
    r.submit_status = static_cast<unsigned>(gRing->submit(words, AG6C_WORDS, &fence));
    if (g.dropped) r.wptr_dropped = 1;
    if (r.submit_status || r.wptr_dropped || g.refused || r.stop) return;
    const NativeAdrenoRingClock clock = {nullptr, g5eNow, g6cIdle};
    gFencePolls = 0;
    r.fence_state = static_cast<unsigned>(gRing->wait(fence, &clock, AG5F_FENCE_US, &observed));
    r.observed = observed;
    r.fence7 = !r.fence_state && !r.stop && fence == 7u;
    const uint64_t begin = g4fNow(nullptr);
    for (unsigned i = 0; i < 5000; ++i) {   // idle: <= 100 ms
        if (!g6cState()) return;
        if (ag6c_idle_now(r.rptr, r.rbbm, r.int0, r.cx_busy)) {r.idle = 1; break;}
        if (!r.fence7 || ag6c_faulted(&r) || g4fNow(nullptr) - begin > AG5F_IDLE_US) break;
        IODelay(20);
    }
    if (r.stop || !r.fence7) return;
    const volatile uint32_t *band = static_cast<const volatile uint32_t *>(gBand.mapping());
    __asm__ volatile("dsb sy" ::: "memory");
    r.bad_pixels = ag6c_check(band, &r, 1);
    ag6c_samples(band, &r);
    r.drawn = !ag6c_faulted(&r);   // a faulted run takes the clean stop (GX is not powered down): no hold
}
// 0, or the AG4F_ failure for G4f's clean stop, as G6a.
unsigned g6cFrame() {
    ag6c_result &r = amethyst_gpu_g6c_result;
    if (ag6b_verdict(&amethyst_gpu_g6b_guard, &amethyst_gpu_g6b_result) != 1) {AGV("AMETHYST GPU-CX: g6c skipped: the first fill is not clean\n"); return 0;}
    r.ran = 1;
    NativeAdrenoVm *vm = gGpuContext->vm();
    if (!vm || !gRing) r.precondition = 1;
    else if (g6cGate() && g6cMap(vm)) g6cDraw();
    amethyst_gpu_g6c_guard.enabled = 0;
    if (r.stop) {
        static const unsigned as_g4f[] = {0, AG4F_IO, AG4F_FAULT, AG4F_GX_NOT_ON, AG4F_REFUSED};
        return as_g4f[r.stop];
    }
    return r.state_read && ag6c_faulted(&r) ? static_cast<unsigned>(AG4F_FAULT) : 0u;
}
// After the power-down: leave the frame alone for 10 s, look at it again, then report.
void g6cHoldAndReport() {
    ag6a_guard &g = amethyst_gpu_g6c_guard;
    ag6c_result &r = amethyst_gpu_g6c_result;
    if (r.drawn) {
        for (r.held_steps = 0; r.held_steps < AG6C_HOLD_STEPS; ++r.held_steps) IOSleep(100);
        r.changed_after_hold = ag6c_check(static_cast<const volatile uint32_t *>(gBand.mapping()), &r, 0);
    }
    const int v = ag6c_verdict(&g, &r);
    if (gQuiet) {   // the verdict on the screen for 3 s, above the band, while nothing scrolls it
        char line1[AG5S_COLS + 1];
        snprintf(line1, sizeof line1, "G6D %s CODE %d", v == 1 ? "OK" : "FAIL", v);
        char line2[AG5S_COLS + 1];
        snprintf(line2, sizeof line2, "GPU %u MHZ QUIET", gAgLevel->khz / 1000u);
        g5dShow(line1, line2);
        IOSleep(3000);
        g6dRestore();
    }
    AGV("AMETHYST GPU-CX: g6c pixels bad=%u first=%u,%u value=%08x samples %08x %08x %08x %08x\n", r.bad_pixels, r.first_bad_x, r.first_bad_y, r.first_bad_value,
          r.sample[0], r.sample[1], r.sample[2], r.sample[3]);
    IOLog("AMETHYST GPU-CX: g6c state fence %s seen=%u polls=%u rptr=%u rbbm=%08x int=%08x cp_int=%08x fsr=%08x far=%08x%08x gfsr %08x>%08x cx_busy=%08x\n",
          r.fence7 ? "done" : "MISSING", r.observed, gFencePolls, r.rptr, r.rbbm, r.int0, r.cp_global, r.fsr, r.far_hi, r.far_lo, r.gfsr_before, r.gfsr, r.cx_busy);
    AGV("AMETHYST GPU-CX: g6c held=%u00 ms, pixels differing afterwards=%u\n", r.held_steps, r.changed_after_hold);
    AGV("AMETHYST GPU-CX: g6c %s map=%x smmu_tried=%u stores=%u refused=%u retries=%u flushed=%u flush_failed=%u code=%d\n", v == 1 ? "ok" : "FAILED", r.map_status,
          r.smmu_attempts, g.wptr_stored, g.refused, g.retries, r.flushes, r.flush_failed, v);
    if (g.refused) AGV("AMETHYST GPU-CX: g6c REFUSED first: %05x = %08x\n", g.first_refused_offset, g.first_refused_value);
}

// ---- G7d-1: hold GX on after the frame, reads only, with a temperature stop (AmethystGpuG7d.h). ----
// 0, or 1 when the TM window could not be read. Reads both GPU sensors' status words; nothing in the window is written.
int g7dTemps(uint32_t raw[AG7D_SENSORS]) {
    if (!gTsens) return 1;
    for (unsigned i = 0; i < AG7D_SENSORS; ++i) raw[i] = AG_MMIO_READ32(gTsens + AG7D_SN_STATUS(ag7d_sensor[i]));
    return 0;
}
void g7dDeci(char *out, unsigned n, uint32_t raw) {   // "52.1" or "--.-"
    int d = 0;
    if (ag7d_decode(raw, &d)) snprintf(out, n, "%d.%d", d / 10, d % 10);
    else snprintf(out, n, "--.-");
}
// Before any GPU work: map tsens1's TM window read-only and read the two GPU sensors once. An invalid first reading cancels the hold.
void g7dFirstRead() {
    ag7d_state &s = amethyst_gpu_g7d;
    AGV("AMETHYST GPU-CX: g7d reading tsens1 %llx sensors %u and %u next (read only)\n", AG7D_TSENS_PHYS, ag7d_sensor[0], ag7d_sensor[1]);
    unsigned ok = 0, failed = 0;
    g5Flush(ok, failed);
    IODeviceMemory *memory = IODeviceMemory::withRange(AG7D_TSENS_PHYS, AG7D_TSENS_BYTES);
    if (memory) {gTsensMap = memory->map(kIOMapAnywhere | kIOMapInhibitCache | kIOMapReadOnly); memory->release();}
    if (gTsensMap && gTsensMap->getVirtualAddress() && gTsensMap->getLength() >= AG7D_TSENS_BYTES) gTsens = static_cast<uintptr_t>(gTsensMap->getVirtualAddress());
    // G7f-1f boot 1 (PLAN-gpu-G7f.md section 29): one read with sensor4's valid bit clear (raw 010001ba, a plausible 44.2 C) cancelled the hold. Up
    // to AG7D_FIRST_TRIES reads AG7D_FIRST_GAP_MS apart; the hold is cancelled only when the last read still has a sensor without a valid reading.
    uint32_t raw[AG7D_SENSORS] = {};
    unsigned valid = 0, tries = 0;
    int io = 1;
    while (tries < AG7D_FIRST_TRIES) {
        if (tries) IOSleep(AG7D_FIRST_GAP_MS);
        ++tries;
        io = g7dTemps(raw);
        valid = 0;
        for (unsigned i = 0; i < AG7D_SENSORS; ++i) {
            int d = 0;
            if (!io && ag7d_decode(raw[i], &d)) {++valid; s.first[i] = s.last[i] = s.max[i] = d;}
        }
        if (io || valid == AG7D_SENSORS) break;   // no window: no point in retrying
    }
    char a[8], b[8];
    g7dDeci(a, sizeof a, raw[0]); g7dDeci(b, sizeof b, raw[1]);
    AGV("AMETHYST GPU-CX: g7d temp start sensor%u=%s C sensor%u=%s C raw %08x %08x mapped=%u tries %u\n", ag7d_sensor[0], a, ag7d_sensor[1], b, raw[0],
        raw[1], gTsens != 0, tries);
    s.first_ok = valid == AG7D_SENSORS;
    if (!s.first_ok) {
        s.ran = 1; s.stop = AG7D_NO_TEMP; gG7dHold = false;
        AGV("AMETHYST GPU-CX: g7d NO TEMPERATURE: no hold, this boot runs as G7c\n");
        g5dShow("G7D NO TEMPERATURE", "NO HOLD");
    }
}
void g7gRows(unsigned t);   // G7e-1, below (needs gSubmit7)
unsigned g7dHold() {   // G7d-2: after the client test passed (the frame is not drawn from G7d-2 on, owner decision 3)
    ag7d_state &s = amethyst_gpu_g7d;
    __atomic_store_n(&amethyst_gpu_read_verdict, 1, __ATOMIC_RELEASE);   // the bring-up passed: the Home press need not wait for the hold
    AGV("AMETHYST GPU-CX: g7d hold: GX stays on at %u kHz, reads only, up to %u s, stop at %d.%d C\n", gAgLevel->khz, s.hold, AG7D_STOP_DECI / 10,
        AG7D_STOP_DECI % 10);
    unsigned ok = 0, failed = 0;
    g5Flush(ok, failed);
    s.ran = 1;
    if (g5eRead(AG5F_WIN_SMMU, 0x00048, &s.gfsr_before)) {s.stop = AG7D_IO; return AG4F_IO;}
    gG7dHolding = true;
    if (amethyst_gpu_g7g.registered) g7gRows(0);   // G7e-1: the accelerator's readers during the hold
    while (!s.stop) {
        IOSleep(1000);
        ++s.seconds;
        const unsigned e = g5dGate(nullptr);
        if (e) {s.stop = e == AG5E_GX_OFF ? AG7D_GX_LOST : e == AG5E_IO ? AG7D_IO : AG7D_FAULT; break;}
        if (g5eRead(AG5F_WIN_SMMU, 0x20058, &s.fsr) || g5eRead(AG5F_WIN_SMMU, 0x00048, &s.gfsr) || g5eRead(AG5F_WIN_GPU, 0x0048, &s.rbbm) ||
            g4fSeqRead(nullptr, AG4D_WIN_GMU, AG4F_PWR_CLK_STATUS, &s.gx)) {s.stop = AG7D_IO; break;}
        if ((s.fsr & AG5F_FSR_FAULTS) || s.gfsr != s.gfsr_before) {s.stop = AG7D_FAULT; break;}
        uint32_t raw[AG7D_SENSORS] = {};
        if (g7dTemps(raw)) {s.stop = AG7D_IO; break;}
        s.stop = ag7d_note_temps(&s, raw);
        char a[8], b[8];
        g7dDeci(a, sizeof a, raw[0]); g7dDeci(b, sizeof b, raw[1]);
        if ((amethyst_gpu_log_debug && !(s.seconds % AG7D_LOG_EVERY)) || s.stop) {   // W3 diet: the stop row always, the 30 s rows with logdbg
            ++s.rows;
            IOLog("AMETHYST GPU-CX: g7d t=%u s temps %s C %s C raw %08x %08x gx=%08x rbbm=%08x fsr=%08x gfsr=%08x\n", s.seconds, a, b, raw[0], raw[1], s.gx,
                  s.rbbm, s.fsr, s.gfsr);
        }
        if (amethyst_gpu_log_debug && amethyst_gpu_g7g.registered && !s.stop && s.seconds < s.hold && !(s.seconds % AG7G_ROW_EVERY)) g7gRows(s.seconds);
        if (!(s.seconds % AG7D_SCREEN_EVERY)) {
            char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
            snprintf(line1, sizeof line1, "G7D HOLD T+%u S", s.seconds);
            snprintf(line2, sizeof line2, "GPU %s C %s C", a, b);
            g5dShow(line1, line2);
        }
        if (!s.stop && s.seconds >= s.hold) s.stop = AG7D_DONE;
    }
    gG7dHolding = false;
    const int v = ag7d_verdict(&s);
    AGV("AMETHYST GPU-CX: g7d stop: %s after %u s, max %d.%d C %d.%d C, first %d.%d C %d.%d C\n", ag7d_stop_text[s.stop], s.seconds, s.max[0] / 10, s.max[0] % 10,
        s.max[1] / 10, s.max[1] % 10, s.first[0] / 10, s.first[0] % 10, s.first[1] / 10, s.first[1] % 10);
    AGV("AMETHYST GPU-CX: g7d verdict=%d\n", v);
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G7D %s CODE %d", v == 1 ? "DONE" : "STOP", v);
    snprintf(line2, sizeof line2, "MAX %d.%d C %d.%d C", s.max[0] / 10, s.max[0] % 10, s.max[1] / 10, s.max[1] % 10);
    g5dShow(line1, line2);
    // a fault takes G4f's clean stop (no slumber), GX lost or io likewise; time, heat and missing readings take the proven release + power-down
    return s.stop == AG7D_FAULT ? static_cast<unsigned>(AG4F_FAULT) : s.stop == AG7D_GX_LOST ? static_cast<unsigned>(AG4F_GX_NOT_ON) :
           s.stop == AG7D_IO ? static_cast<unsigned>(AG4F_IO) : 0u;
}

// ---- G7d-2: upstream's in-kernel client test (GpuPowerProbe.cpp mode 17 steps 2, 4, 5) straight on the client core, no publish. ----
NativeAdrenoSubmit gSubmit7;
NativeAdrenoTimer gTimer7;
NativeAdrenoAbiDeviceInfo gInfo7 = {GPB_A810_CHIP_ID, GPB_A810_GMEM_BYTES, GPB_GMEM_RANGE_MIN, GPB_UCHE_TRAP_BASE, GpuClientVaStart, 0, GPB_UBWC_HBB,
                                    GPB_UBWC_SWIZZLE, 0, GPB_UBWC_VERSION, NativeAdrenoDeviceClientIova, 0};
struct g7eBuffer {uint64_t handle, iova; NativeAdrenoMemory *memory; IOMemoryMap *map; volatile uint32_t *cpu;};
g7eBuffer gG7eBo[2];          // the round's IB and target (the host test's CP model reads them through these records too)
unsigned gG7ePolls;
uint64_t g7eZero(void *) {return 0;}   // the driver's clock: always 0, so NativeAdrenoSubmit::noteStall never runs its stall handling
int g7eIdle(void *) {
    IODelay(20);
    if (++gG7ePolls > AG7E_POLLS) return 1;                          // 50 ms: the stall stop
    if (g5dGate(nullptr)) {if (!amethyst_gpu_g7e.stop) amethyst_gpu_g7e.stop = AG7E_GX; return 1;}
    return 0;
}
const NativeAdrenoRingClock gClock7 = {nullptr, g7eZero, g7eIdle};
const NativeAdrenoRingClock *g7eClock() {gG7ePolls = 0; return &gClock7;}
int g7eTimerRead(void *, uint32_t reg, uint32_t *value) {
    if (gGrDown || gG7fClosed || !ag7e_timer_allowed(reg) || !gG4dVa[AG4D_WIN_GPU] || g5dGate(nullptr)) return 1;
    *value = AG_MMIO_READ32(gG4dVa[AG4D_WIN_GPU] + reg * 4u);
    return 0;
}
const NativeAdrenoTimeIo gTimerIo7 = {nullptr, g7eTimerRead};
volatile unsigned gG7jDrainsDeclined;   // G7f-1c-a: the stall handler's GBIF halt (stage 3), declined before the guard: never on the bus, not a refusal
// G7f-1d (PLAN-gpu-G7f.md section 22): amethyst-gpu-wptr-sync=1. The ring is cleaned and a dsb sy precedes every write pointer store already
// (g5ePublish, the kit's barrier), and the register windows are mapped Device (kIOMapInhibitCache), so ordering is not the gap; a Device-nGnRE
// write may be acknowledged early by the interconnect, so this mode adds a dsb before the store and reads WPTR back after it (the read cannot
// complete before the write reached the register block); a read-back that differs gives the value once more. Off: G7f-1c-a behaviour.
volatile bool gG7kWptrSync;
volatile unsigned gG7kSync[4];   // [0] synced writes, [1] read-backs that differed, [2] second writes, [3] the last read-back
// G7f-1e P3 (PLAN-gpu-G7f.md section 24, owner 2026-12-04): amethyst-gpu-wptr-twice=1 writes WPTR a second time right after the first, with a
// read-back between them: the same register and the same value, so the guard's decision is unchanged. It asks whether an immediate rewrite does
// what the 4 ms early kick does (G7f-1d: 2593 of 2593 writes landed, the CP still waited for the next one). Not with wptr-sync (one mode a boot).
volatile bool gG7kWptrTwice;
volatile unsigned gG7kTwice[4];   // [0] doubled stores, [1] read-backs between the two that differed, [2] the last read-back
__attribute__((noinline)) int g7eStore(uint32_t offset, uint32_t value) {   // the driver's ring writes: the write pointer only
    if (offset == 0x3c45u * 4u) {++gG7jDrainsDeclined; return 1;}   // GBIF_HALT, first: the driver counts a declined drain (native_adreno_snapshot[3])
    if (gGrDown) return 1;   // GR-1a
    if (gG7fClosed || !gG4dVa[AG4D_WIN_GPU] || (offset & 3u) || offset > kG4dBytes[AG4D_WIN_GPU] - 4u || g5dGate(nullptr)) return 1;
    if (!ag7e_allow(&amethyst_gpu_g7e_guard, AG7E_GPU, 4, offset, value)) return 1;   // never reaches the bus when refused
    const bool sync = gG7kWptrSync && offset == AG5F_WPTR;   // ag7e_allow passes only WPTR in the GPU window; kept as a second fence
    if (sync) __asm__ volatile("dsb sy" ::: "memory");
    AG_MMIO_WRITE32(gG4dVa[AG4D_WIN_GPU] + offset, value);
    __asm__ volatile("dsb sy" ::: "memory");
    if (sync) {
        ++gG7kSync[0];
        const uint32_t back = AG_MMIO_READ32(gG4dVa[AG4D_WIN_GPU] + offset);
        gG7kSync[3] = back;
        if (back != value) {
            ++gG7kSync[1]; ++gG7kSync[2];
            AG_MMIO_WRITE32(gG4dVa[AG4D_WIN_GPU] + offset, value);
            __asm__ volatile("dsb sy" ::: "memory");
            (void)AG_MMIO_READ32(gG4dVa[AG4D_WIN_GPU] + offset);
        }
    }
    if (gG7kWptrTwice && offset == AG5F_WPTR) {   // G7f-1e P3
        const uint32_t back = AG_MMIO_READ32(gG4dVa[AG4D_WIN_GPU] + offset);
        ++gG7kTwice[0];
        gG7kTwice[2] = back;
        if (back != value) ++gG7kTwice[1];
        AG_MMIO_WRITE32(gG4dVa[AG4D_WIN_GPU] + offset, value);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    return 0;
}
bool g7eStep(IOReturn status) {   // false stops the test at the first failure
    ag7e_result &r = amethyst_gpu_g7e;
    ++r.steps;
    if (status == kIOReturnSuccess && !amethyst_gpu_g7e_guard.refused && !r.stop) return true;
    if (!r.stop) r.stop = amethyst_gpu_g7e_guard.refused ? AG7E_REFUSED : status == kIOReturnTimeout ? AG7E_TIMEOUT : AG7E_SETUP;
    if (!r.failed_step) {r.failed_step = r.steps; r.failed_status = static_cast<uint32_t>(status);}
    return false;
}
// The two buffers of a round: allocated, mapped (IB read-only, target read-write), and given a kernel CPU view as clientMemoryForType does.
bool g7eBuffers(NativeAdrenoUserClient *core, uint64_t ib, uint64_t tgt) {
    const NativeAdrenoAbiBoAlloc alloc{0x1000, 12, 0};
    for (unsigned i = 0; i < 2; ++i) {
        gG7eBo[i] = {};
        NativeAdrenoAbiBoAllocReply a{};
        if (!g7eStep(core->allocBo(&alloc, &a))) return false;
        gG7eBo[i].handle = a.handle;
        gG7eBo[i].iova = i ? tgt : ib;
        const NativeAdrenoAbiBoMap map{a.handle, gG7eBo[i].iova, i ? 3u : 1u, 0, 2, 0};
        NativeAdrenoAbiBoMapReply m{};
        if (!g7eStep(core->mapBo(&map, &m))) return false;
        NativeAdrenoMemory *memory = core->memoryOf(a.handle);
        if (!g7eStep(memory && memory->descriptor() ? kIOReturnSuccess : kIOReturnNotReady)) return false;
        gG7eBo[i].memory = memory;
        gG7eBo[i].map = memory->descriptor()->map(kIOMapAnywhere);
        if (!g7eStep(gG7eBo[i].map && gG7eBo[i].map->getVirtualAddress() ? kIOReturnSuccess : kIOReturnNoMemory)) return false;
        gG7eBo[i].cpu = reinterpret_cast<volatile uint32_t *>(gG7eBo[i].map->getVirtualAddress());
    }
    return true;
}
unsigned g7eWrites(volatile uint32_t *w, uint64_t tgt, unsigned first, const uint32_t *values, unsigned count) {   // upstream's ucWrites
    unsigned k = 0;
    for (unsigned i = 0; i < count; ++i) {
        uint32_t header = 0;
        if (AdrenoPM4Type7(GPB_CP_MEM_WRITE, 3, &header) != AdrenoPM4Success) return 0;
        const uint64_t at = tgt + 4ull * (first + i);
        w[k++] = header; w[k++] = static_cast<uint32_t>(at); w[k++] = static_cast<uint32_t>(at >> 32); w[k++] = values[i];
    }
    return k;
}
// One client: open, round (burst=false) or burst, check, then close. -1 when the test stopped (a stuck job is left as it is: no further wait).
int g7eClient(unsigned round, bool burst) {
    ag7e_result &r = amethyst_gpu_g7e;
    NativeAdrenoUserClient *core = new NativeAdrenoUserClient;
    if (!g7eStep(core ? kIOReturnSuccess : kIOReturnNoMemory)) return -1;
    if (!g7eStep(core->open(NativeAdrenoAbiVersion, gGpuContext->vm(), &gSubmit7, gRing, gGpuContext->inputBits(), amethyst_gpu_g5b_result.oas)) ||
        !g7eStep(core->attachTimer(&gTimer7)) || !g7eStep(core->attachDeviceInfo(&gInfo7)) || !g7eStep(core->setScope(0, 0, 0))) return -1;
    NativeAdrenoAbiParams params{};
    NativeAdrenoAbiDeviceInfo info{};
    if (!g7eStep(core->query(&params)) || !g7eStep(core->deviceInfo(&info))) return -1;
    if (!burst && round == 1) r.info_ok = info.chip_id == GPB_A810_CHIP_ID && info.gmem_bytes == GPB_A810_GMEM_BYTES;
    const uint64_t ib = burst ? 0x20010000ull : 0x20004000ull, tgt = ib + 0x1000;
    if (!g7eBuffers(core, ib, tgt)) return -1;
    volatile uint32_t *iw = gG7eBo[0].cpu, *tw = gG7eBo[1].cpu;
    for (unsigned i = 0; i < 1024; ++i) tw[i] = 0xdeadbeefu;
    uint64_t fence = 0;
    const unsigned jobs = burst ? 32u : 1u;
    for (unsigned j = 0; j < jobs; ++j) {
        const uint32_t one = 0xb0000000u | j, three[3] = {0x0badc0deu, 0xfeed0000u | round, 0x600d0a81u};
        const unsigned dwords = burst ? g7eWrites(iw + 4 * j, tgt, j, &one, 1) : g7eWrites(iw, tgt, 0, three, 3);
        __asm__ volatile("dsb sy" ::: "memory");
        NativeAdrenoAbiSubmit submit{};
        submit.buffer_count = 1;
        submit.buffers[0] = {gG7eBo[0].handle, ib + (burst ? 16ull * j : 0), static_cast<uint64_t>(dwords) * 4};
        NativeAdrenoAbiSubmitReply reply{};
        if (!g7eStep(dwords ? kIOReturnSuccess : kIOReturnInternalError) || !g7eStep(core->submit(&submit, &reply, g7eClock()))) return -1;
        fence = reply.fence;
    }
    r.fence[burst ? 2 : round - 1] = fence;
    const NativeAdrenoAbiWaitFence wait{fence, 50000000ull};
    if (!g7eStep(core->waitFence(&wait, g7eClock()))) return -1;   // 50 ms (the poll bound): a stuck job stops the test here
    __asm__ volatile("dsb sy" ::: "memory");
    int matched = 0;
    if (burst) {
        for (unsigned i = 0; i < 32; ++i) matched += tw[i] == (0xb0000000u | i);
        r.burst_words[0] = tw[31]; r.burst_words[1] = tw[32];
    } else {
        matched = (tw[0] == 0x0badc0deu) + (tw[1] == (0xfeed0000u | round)) + (tw[2] == 0x600d0a81u) + (tw[3] == 0xdeadbeefu);
        for (unsigned i = 0; i < 4; ++i) r.words[round - 1][i] = tw[i];
        NativeAdrenoAbiTimestamp ts{};
        if (g7eStep(core->timestamp(&ts))) r.ticks[round - 1] = ts.ticks;
    }
    for (auto &b : gG7eBo) if (b.map) {b.map->release(); b.map = nullptr; b.cpu = nullptr;}
    if (!g7eStep(core->releaseAll(g7eClock(), 50000))) return -1;   // waits for the client's jobs (done), unmaps (TLBIVAL + TLBSYNC), frees, closes
    delete core;
    return matched;
}
// 0, or the AG4F_ failure for G4f's clean stop (a stuck job, a refused write or a fault: no power-down, as the plan's clean stop).
unsigned g7eTest() {
    ag7e_result &r = amethyst_gpu_g7e;
    r = {};
    r.ran = 1;
    r.matched[0] = r.matched[1] = r.burst = -1;
    AGV("AMETHYST GPU-CX: g7d2 in-kernel client: submit object, timer, two rounds and a burst of 32 on the kernel VM (no publish)\n");
    unsigned ok = 0, failed = 0;
    g5Flush(ok, failed);
    if (!gGpuContext || !gGpuContext->vm() || !gRing) {r.stop = AG7E_SETUP; return 0;}
    r.submit_attach = static_cast<unsigned>(gSubmit7.attach(gGpuContext->vm(), gRing));
    if (!r.submit_attach) r.timer_attach = static_cast<unsigned>(NativeAdrenoTimer::setRegisters(NativeAdrenoRegisterTable::gen8()));
    if (!r.submit_attach && !r.timer_attach) r.timer_attach = static_cast<unsigned>(gTimer7.attach(&gTimerIo7, NativeAdrenoTimeCp));
    AGV("AMETHYST GPU-CX: g7d2 submit attach %x timer attach %x; bits in %u out %u; poisoned vm %u submit %u ring %u\n", r.submit_attach, r.timer_attach,
        gGpuContext->inputBits(), amethyst_gpu_g5b_result.oas, gGpuContext->vm()->poisoned(), gSubmit7.poisoned(), gRing->poisoned());
    if (r.submit_attach || r.timer_attach) {r.stop = AG7E_SETUP; return 0;}
    {   // as upstream before publication: the clients' GPU space ends at 2^ias
        const unsigned ias = gGpuContext->inputBits();
        gInfo7.va_size = ias > 32 ? (1ull << ias) - GpuClientVaStart : 0;
        uint32_t lc = 0;   // gr2b: before the first client asks
        gInfo7.macrotile_mode = PE_parse_boot_argn("amethyst-webkit-lc", &lc, sizeof lc) && (lc & AMS_TILE8) ? GPB_UBWC_MACROTILE : 0;
        IOLog("AMETHYST GPU-GR: [gr2b] memory layout: the GPU runs with 8 channels, Turnip is told %u (bank bit %u, swizzle %u)\n", gInfo7.macrotile_mode ? 8u : 4u, gInfo7.highest_bank_bit,
              gInfo7.ubwc_swizzle);
    }
    amethyst_gpu_g7e_guard = {};
    amethyst_gpu_g7e_guard.enabled = 1;
    r.matched[0] = g7eClient(1, false);
    IOLog("AMETHYST GPU-CX: g7d2 round 1: fence %llu, words %08x %08x %08x %08x, ticks %llu, matched %d of 4\n", static_cast<unsigned long long>(r.fence[0]),
          r.words[0][0], r.words[0][1], r.words[0][2], r.words[0][3], static_cast<unsigned long long>(r.ticks[0]), r.matched[0]);
    if (r.matched[0] >= 0) r.matched[1] = g7eClient(2, false);
    IOLog("AMETHYST GPU-CX: g7d2 round 2: fence %llu, words %08x %08x %08x %08x, ticks %llu, matched %d of 4\n", static_cast<unsigned long long>(r.fence[1]),
          r.words[1][0], r.words[1][1], r.words[1][2], r.words[1][3], static_cast<unsigned long long>(r.ticks[1]), r.matched[1]);
    if (r.matched[1] >= 0) r.burst = g7eClient(3, true);
    IOLog("AMETHYST GPU-CX: g7d2 burst: last fence %llu, matched %d of 32, word 31 %08x, word 32 %08x\n", static_cast<unsigned long long>(r.fence[2]), r.burst,
          r.burst_words[0], r.burst_words[1]);
    if (!amethyst_gpu_g7f_publish) amethyst_gpu_g7e_guard.enabled = 0;   // G7d-3: the fence stays for the rest of the boot (owner decision 5)
    if (!r.stop) r.stop = r.matched[0] == 4 && r.matched[1] == 4 && r.burst == 32 ? AG7E_OK : AG7E_WORDS;
    const ag7e_guard &g = amethyst_gpu_g7e_guard;
    const int v = ag7e_verdict(&g, &r);
    AGV("AMETHYST GPU-CX: g7d2 %s steps=%u failed_step=%u status=%x writes: wptr=%u tlbival=%u tlbiasid=%u tlbsync=%u refused=%u info=%u code=%d\n",
        ag7e_stop_text[r.stop], r.steps, r.failed_step, r.failed_status, g.wptr, g.tlbival, g.tlbiasid, g.tlbsync, g.refused, r.info_ok, v);
    if (g.refused) AGV("AMETHYST GPU-CX: g7d2 REFUSED first: %s %u-bit %05x = %016llx\n", g.first_window == AG7E_GPU ? "gpu" : "smmu", g.first_bytes * 8,
                       g.first_offset, static_cast<unsigned long long>(g.first_value));
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G7D2 %s CODE %d", v == 1 ? "OK" : "FAIL", v);
    snprintf(line2, sizeof line2, "R %d %d BURST %d", r.matched[0], r.matched[1], r.burst);
    g5dShow(line1, line2);
    return r.stop == AG7E_OK || r.stop == AG7E_WORDS || r.stop == AG7E_SETUP ? 0u : static_cast<unsigned>(AG4F_FAULT);
}

// ---- G7d-3: publish, then the rounds through the published service (AmethystGpuPublish.cpp). ----
int g7fIdle(void *) {
    IODelay(20);
    if (gG7fClosed || ag7f_idle_poll(&gG7fIdle, g4fNow(nullptr) * 1000ull)) return 1;   // each wait: 2500 polls or 50 ms
    if (g5dGate(nullptr)) {if (!amethyst_gpu_g7f.stop) amethyst_gpu_g7f.stop = AG7F_GX; return 1;}
    return 0;
}
const NativeAdrenoRingClock gClock7f = {nullptr, g7eZero, g7fIdle};   // decision 2: the zero clock, kept by the service for the boot
uint64_t g7iNow(void *) {return g4fNow(nullptr);}   // G7f-1 (decision 5 of section 5): a real clock (us since boot), so stalls are handled
const NativeAdrenoRingClock gClock7i = {nullptr, g7iNow, g7fIdle};
// G7f-1g (PLAN-gpu-G7f.md section 31): the idle of a map's wait for a zombie's fence. g7fIdle's per-wait bound (ag7f_idle_poll: polls under 5 ms
// apart are one wait, 50 ms) merged the driver's back-to-back 1 ms slices into one 50 ms wait (G7f-1f boot 2: refused waits ended at 19 ms), so
// this one keeps g7fIdle's pause and stops (the service closed, GX lost) without that bound: the driver's 500 ms of slices bound the wait.
extern "C" {volatile unsigned gG7lMapPolls, gG7lMapStops;}   // AmethystGpuLive.cpp prints them
int g7lMapIdle(void *) {
    IODelay(20);
    ++gG7lMapPolls;
    if (gG7fClosed) {++gG7lMapStops; return 1;}
    if (g5dGate(nullptr)) {if (!amethyst_gpu_g7f.stop) amethyst_gpu_g7f.stop = AG7F_GX; ++gG7lMapStops; return 1;}
    return 0;
}
#ifdef AMETHYST_HAVE_NAW
#include "AmethystGpuLongWait.h"
#endif
int g7fStopped() {return amethyst_gpu_g7e_guard.refused || amethyst_gpu_g7f.stop == AG7F_GX;}
// 0, or the AG4F_ failure for G4f's clean stop (as g7eTest).
unsigned g7fTest() {
    ag7f_result &r = amethyst_gpu_g7f;
    r = {};
    r.matched[0] = r.matched[1] = r.burst = -1;
    AGV("AMETHYST GPU-CX: g7d3 publish NativeAdrenoGpu, then two rounds and a burst of 32 through the service\n");
    unsigned ok = 0, failed = 0;
    g5Flush(ok, failed);
    const unsigned ias = gGpuContext->inputBits();
    const NativeAdrenoRingClock *clock = &gClock7f;
    ag7i_live &l = amethyst_gpu_g7i;
    if (gG7iLive && amethyst_gpu_g7i_board && amethyst_gpu_g7i_mode) {   // G7f-1: our context becomes the driver's board context, then publish
        l = {};
        l.ran = 1;
        const int handed = amethyst_gpu_g7i_board(gGpuContext);
        l.handed = handed == 0;
        if (l.handed) clock = &gClock7i;
        AGV("AMETHYST GPU-CX: g7f1 board context handed over: %d; clock %s\n", handed, l.handed ? "real" : "zero");
    }
    const int published = amethyst_gpu_g7f_publish(gGpuContext->vm(), &gSubmit7, gRing, clock, &gTimer7, &gInfo7, ias, amethyst_gpu_g5b_result.oas, &r);
    if (l.ran && !published) {   // G7f-1: the fence widened right after publish (decision 4), before anything can switch tables or stall
        l.switching = r.switching; l.mode = amethyst_gpu_g7i_mode();
        if (l.handed && !l.switching && l.mode == 1) {
            ag7e_guard &g = amethyst_gpu_g7e_guard;
            g.kernel_ttbr0 = gGpuContext->vm()->ttbr0();
            g.wide = 1;
            AGV("AMETHYST GPU-CX: g7f1 table mode 1, switching 0; fence widened: TTBR0 (kernel %016llx or ASID >= 16), TLBIALL, FSR, CB_RESUME\n",
                static_cast<unsigned long long>(g.kernel_ttbr0));
        }
    }
    if (!published) amethyst_gpu_g7f_rounds(&r, g7fStopped);
    const int v = ag7f_verdict(&r);
    const ag7e_guard &g = amethyst_gpu_g7e_guard;
    AGV("AMETHYST GPU-CX: g7d3 publish status %x service %u switching %x; %s steps=%u failed_step=%u status=%x opened=%u closed=%u\n", r.publish_status,
        r.service, r.switching, ag7f_stop_text[r.stop], r.steps, r.failed_step, r.failed_status, r.opened, r.closed);
    IOLog("AMETHYST GPU-CX: g7d3 rounds %d %d burst %d fences %llu %llu %llu; waits %u stopped %u; writes wptr=%u tlbival=%u tlbiasid=%u tlbsync=%u refused=%u code=%d\n",
          r.matched[0], r.matched[1], r.burst, static_cast<unsigned long long>(r.fence[0]), static_cast<unsigned long long>(r.fence[1]),
          static_cast<unsigned long long>(r.fence[2]), gG7fIdle.waits, gG7fIdle.stops, g.wptr, g.tlbival, g.tlbiasid, g.tlbsync, g.refused, v);
    if (g.refused) AGV("AMETHYST GPU-CX: g7d3 REFUSED first: %s %u-bit %05x = %016llx\n", g.first_window == AG7E_GPU ? "gpu" : "smmu", g.first_bytes * 8,
                       g.first_offset, static_cast<unsigned long long>(g.first_value));
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G7D3 %s CODE %d", v == 1 ? "OK" : "FAIL", v);
    snprintf(line2, sizeof line2, "SVC R %d %d B %d", r.matched[0], r.matched[1], r.burst);
    g5dShow(line1, line2);
    return r.stop == AG7F_TIMEOUT || r.stop == AG7F_REFUSED || r.stop == AG7F_GX || g.refused ? static_cast<unsigned>(AG4F_FAULT) : 0u;
}

// ---- G7e-1: the accelerator's report rows (memory only: no device access, allowed inside the hold). ----
void g7gRows(unsigned t) {
    ag7g_report &p = amethyst_gpu_g7g_rep;
    ag7g_hang &h = amethyst_gpu_g7g_hc;
    p = {};
    amethyst_gpu_g7g_report(&p);
    h = {};
    amethyst_gpu_g7g_hang(&h);
    h.ticks = __atomic_load_n(&gG7gTicks, __ATOMIC_RELAXED);
    const NativeAdrenoSubmitStats st = gSubmit7.stats();
    h.submit_hangs = st.hangs; h.poisoned = st.poisoned_jobs; h.timeouts = st.timeouts;
    h.base_timeouts = gG7gBaseTimeouts; h.base_pauses = gG7gBasePauses;
    IOLog("AMETHYST GPU-CX: g7e accel t=%u s: property reads %u (last %.16s) MetalPluginName reads %u (%.16s); opens refused %u served %u\n", t,
          p.property_reads, p.reader, p.name_reads, p.name_reader, p.refused, p.served);
    for (unsigned i = 0; i < p.open_rows; ++i) IOLog("AMETHYST GPU-CX: g7e open %u: %.16s type %x refused\n", i + 1, p.opener[i], p.open_type[i]);
    char askers[AG7G_ASKERS * 24 + 1] = "";
    size_t at = 0;
    for (unsigned i = 0; i < p.askers && at < sizeof askers; ++i) {
        const int n = snprintf(askers + at, sizeof askers - at, " %.19s:%u", p.asker[i], p.asker_reads[i]);
        if (n < 0) break;
        at += static_cast<size_t>(n);
    }
    IOLog("AMETHYST GPU-CX: g7e askers %u:%s\n", p.askers, p.askers ? askers : " none");
    IOLog("AMETHYST GPU-CX: g7e hangcheck ticks=%u hangs=%u restarts=%u faults=%u submit_hangs=%u poisoned=%u (failed %u guilty %u kernel_vm %u) "
          "timeouts %u in the hold (before it %u, service pauses %u)\n", h.ticks, h.hangs, h.restarts, h.faults, h.submit_hangs, h.poisoned, h.failed,
          h.guilty, h.kernel_vm, h.timeouts - h.base_timeouts, h.base_timeouts, h.base_pauses);
}
// ---- G7e-1: IOGPUFamily, then the accelerator (AmethystGpuMetal.cpp), after the rounds through the service and before the hold (decision 3).
// A failure is logged and shown; the boot then goes on exactly as G7d-3 (the hold, the power-down; the stage verdict stays G7d-3's).
// G7e-1b: the counters after G7d-3's rounds, before the accelerator and the hold (nothing submits in between: every open is refused).
void g7gBase() {
    const NativeAdrenoSubmitStats st = gSubmit7.stats();
    gG7gBaseTimeouts = st.timeouts;
    gG7gBasePauses = static_cast<unsigned>(native_adreno_wait_outer[2]);
    IOLog("AMETHYST GPU-CX: g7e1 before the hold: submit timeouts %u; fence waits %u timed out %u (last fence %u, written %u; newest %u, completed %u); "
          "service waits %llu pauses %llu waited %llu us longest %llu us\n", st.timeouts, native_adreno_fence_wait[0], native_adreno_fence_wait[1],
          native_adreno_fence_wait[2], native_adreno_fence_wait[3], native_adreno_fence_wait[4], native_adreno_fence_wait[5],
          static_cast<unsigned long long>(native_adreno_wait_outer[0]), static_cast<unsigned long long>(native_adreno_wait_outer[2]),
          static_cast<unsigned long long>(native_adreno_wait_outer[1]), static_cast<unsigned long long>(native_adreno_wait_outer[3]));
}
extern char gAgStage[];   // amethyst-stage=<name> (defined below)
// G8d boot 2 (PLAN-gpu-G8.md section 13.29): the display archive's record of iOS's display power request (weak: 1 on, 0 off), and the
// touch archive's panel service (AmethystPanel.cpp), started on amethyst-stage=g8d2 (no amethyst-panel boot argument: no room).
extern "C" volatile uint32_t native_legacy_display_power_state __attribute__((weak_import));
// W5c A6 (owner overnight 2026-12-23, amethyst-webkit-lc bit 4096): the digit guide (AmethystDigitGuide.h). The HID archive (patch 0006) sets
// native_hid_digit_guide to 1 while digit keys are on (bit 512) and volume up is held, 0 otherwise; nothing about taps. A thread of its own
// draws the band every 16 ms while it is 1 and the display is lit (iOS's frames go to the same memory), and puts back the pixels that were
// under it when it goes to 0. One row when it starts; no row per press (presses are when a password may be typed).
extern "C" volatile uint32_t native_hid_digit_guide __attribute__((weak_import));
uint32_t *gGuideKeep;
void guideThread(void *, wait_result_t) {
    bool shown = false;
    for (;;) {
        IOSleep(shown ? 16 : 30);
        const bool lit = !&native_legacy_display_power_state || native_legacy_display_power_state;
        if (native_hid_digit_guide && lit && !pictureHeld()) {
            if (!shown) {adg_save(gFb, gFbRowBytes, gFbWidth, gGuideKeep); shown = true;}
            adg_draw(gFb, gFbRowBytes, gFbWidth);
            __asm__ volatile("dsb sy" ::: "memory");
        } else if (shown) {
            if (!pictureHeld()) adg_restore(gFb, gFbRowBytes, gFbWidth, gGuideKeep);
            __asm__ volatile("dsb sy" ::: "memory");
            shown = false;
        }
    }
}
void guideStart() {
    uint32_t lc = 0;
    if (!&native_hid_digit_guide || !gFb || !PE_parse_boot_argn("amethyst-webkit-lc", &lc, sizeof lc) || !(lc & 4096u)) return;
    if (!adg_fits(gFbWidth, gFbHeight, gFbRowBytes)) {IOLog("AMETHYST GPU-CX: [w5g] off: the guide band does not fit %ux%u\n", gFbWidth, gFbHeight); return;}
    gGuideKeep = static_cast<uint32_t *>(IOMalloc(adg_band_words(gFbWidth) * 4u));
    thread_t thread = nullptr;
    if (!gGuideKeep || kernel_thread_start(guideThread, nullptr, &thread) != KERN_SUCCESS) {IOLog("AMETHYST GPU-CX: [w5g] off: no memory or thread\n"); return;}
    thread_deallocate(thread);
    IOLog("AMETHYST GPU-CX: [w5g] on: digit guide 1-0 over 10 columns while volume up is held (panel rows %u-%u), never the digit tapped\n", ADG_Y,
          ADG_Y + ADG_HEIGHT - 1u);
}
extern "C" void amethyst_panel_start_mode(unsigned mode) __attribute__((weak_import));
// G8d boot 2 (13.28 K1): the touch archive's lookup watch (AmethystLookupWatch.c), switched on by the stage; its counts in the 60 s row.
extern "C" volatile uint32_t amethyst_lookup_watch_on __attribute__((weak_import));
extern "C" volatile uint32_t amethyst_lookup_watch_stats[4] __attribute__((weak_import));
// G7f-0: the add-on and its trust, logged once before the accelerator (the kernel installed and mounted the add-on before launchd's first exec).
void g7hTrust() {
    ag7h_trust &t = amethyst_gpu_g7h;
    t = {};
    amethyst_gpu_g7h_trust(&t);
    uint32_t wifiMode = 0;
    if (!PE_parse_boot_argn("amethyst-wifi", &wifiMode, sizeof wifiMode)) wifiMode = 0;
    t.expected = wifiMode == 7 ? AG7H_FILES_W4 : AG7H_FILES;   // W4's add-on also carries the supplicant and its config
#ifdef AGN_BUNDLE
    t.expected += AG7H_FILES_G9A;   // g9a: with the switch off too, the image's add-on is the same
#endif
    if (ags_stage_is(gAgStage, "g8d")) t.expected += AG7H_FILES_G8D;   // G8d boot 1: + addons/NativeAdrenoMetal.cacheexport (the export at 540 s)
    gG7hVerdict = ag7h_verdict(&t);
    IOLog("AMETHYST GPU-CX: g7f0 trust: apple %x vulkan %x metal %x absent %x; addon files %d (expected %d) written %d same %d failed %d error %d; "
          "mounts extensions %d/%d daemons %d/%d wallpaper %d/%d\n", t.apple, t.vulkan, t.metal, t.absent, t.files, t.expected, t.written, t.same, t.failed,
          t.error, t.stage, t.status, t.stage2, t.status2, t.stage3, t.status3);
    AGV("AMETHYST GPU-CX: g7f0 verdict=%d\n", gG7hVerdict);
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G7F0 %s CODE %d", gG7hVerdict == 1 ? "TRUST OK" : "FAIL", gG7hVerdict);
    snprintf(line2, sizeof line2, "ADDON %d W %d S %d", t.files, t.written, t.same);
    g5dShow(line1, line2);
}
void g7gAccel() {
    ag7g_result &r = amethyst_gpu_g7g;
    r = {};
    r.ran = 1; r.stage = 1;
    g7gBase();
    if (amethyst_gpu_g7h_trust) g7hTrust();
    unsigned ok = 0, failed = 0;
    AGV("AMETHYST GPU-CX: g7e1 loading com.apple.iokit.IOGPUFamily next\n");
    g5Flush(ok, failed);   // a hang inside the load names itself
    r.kext = amethyst_gpu_g7g_load();
    AGV("AMETHYST GPU-CX: g7e1 IOGPUFamily load returned %x\n", static_cast<unsigned>(r.kext));
    g5Flush(ok, failed);
    if (r.kext) {r.stop = AG7G_KEXT; r.status = static_cast<uint32_t>(r.kext);}
    else amethyst_gpu_g7g_register(&r);
    AGV("AMETHYST GPU-CX: g7e1 metal: stage %u status %x kext %x registered %u; %s; parent %u bytes, class %u bytes, properties %u\n", r.stage, r.status,
        static_cast<unsigned>(r.kext), r.registered, ag7g_stop_text[r.stop], r.parent_bytes, r.class_bytes, r.props);
    g5Flush(ok, failed);
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G7E1 %s STAGE %u", r.registered ? "ACCEL" : "FAIL", r.stage);
    snprintf(line2, sizeof line2, "STATUS %X", r.status);
    g5dShow(line1, line2);
}
void g7gEnd() {   // after the hold: the last rows and G7e-1's own verdict
    g7gRows(amethyst_gpu_g7d.seconds);
    const ag7g_report &p = amethyst_gpu_g7g_rep;
    const ag7g_hang &h = amethyst_gpu_g7g_hc;
    const int v = ag7g_verdict(&amethyst_gpu_g7g, &p, &h, amethyst_gpu_g7d.seconds);
    AGV("AMETHYST GPU-CX: g7e1 verdict=%d (held %u s, ticks %u)\n", v, amethyst_gpu_g7d.seconds, h.ticks);
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    if (amethyst_gpu_g7h.ran) snprintf(line1, sizeof line1, "G7E %s CODE %d T %d", v == 1 && gG7hVerdict == 1 ? "OK" : "FAIL", v, gG7hVerdict);   // G7f-0
    else snprintf(line1, sizeof line1, "G7E %s CODE %d", v == 1 ? "OK" : "FAIL", v);
    snprintf(line2, sizeof line2, "ACCEL R %u HC %u", p.property_reads, h.ticks);
    g5dShow(line1, line2);
}

// ---- G7f-1: the self-test, the forward and the live hold (PLAN-gpu-G7f.md section 8). ----
// 0, or AG4F_FAULT when the self-test's job stuck or the fence refused a write (G4f's clean stop, as a stuck service job).
unsigned g7iSelf() {
    ag7i_live &l = amethyst_gpu_g7i;
    ag7i_self &t = amethyst_gpu_g7i_self;
    ag7e_guard &g = amethyst_gpu_g7e_guard;
    t = {};
    if (!g.wide || !amethyst_gpu_g7i_selftest) {
        l.self_verdict = -221;
        AGV("AMETHYST GPU-CX: g7f1 no table switching: handed %u switching %x mode %u; opens stay refused (G7f-0 behaviour)\n", l.handed, l.switching, l.mode);
        return 0;
    }
    AGV("AMETHYST GPU-CX: g7f1 self-test next: CP_SMMU_TABLE_UPDATE to the kernel table from a process table's IB\n");
    unsigned ok = 0, failed = 0;
    g5Flush(ok, failed);   // a stuck CP names itself
    amethyst_gpu_g7i_selftest(gGpuContext, &gSubmit7, &gClock7i, &t);
    l.self_verdict = ag7i_self_verdict(&t);
    AGV("AMETHYST GPU-CX: g7f1 self-test: %s; step %u status %x fence %u; ttbr0 kernel %016llx process %016llx seen %016llx; fence ttbr0 %u refused %u; "
        "verdict=%d\n", ag7i_self_text[t.stop], t.step, t.status, t.fence, static_cast<unsigned long long>(t.kernel_ttbr0),
        static_cast<unsigned long long>(t.process_ttbr0), static_cast<unsigned long long>(t.seen), g.ttbr0, g.refused, l.self_verdict);
    if (g.refused) AGV("AMETHYST GPU-CX: g7f1 REFUSED first: %s %u-bit %05x = %016llx\n", g.first_window == AG7E_GPU ? "gpu" : "smmu", g.first_bytes * 8,
                       g.first_offset, static_cast<unsigned long long>(g.first_value));
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G7F1 SELF %s CODE %d", l.self_verdict == 1 ? "OK" : "FAIL", l.self_verdict);
    snprintf(line2, sizeof line2, "TTBR0 %s", t.stop == AG7I_SELF_IGNORED ? "KEPT" : t.stop == AG7I_SELF_ACCEPTED ? "SWITCHED" : "?");
    g5dShow(line1, line2);
    return t.stop == AG7I_SELF_STUCK || g.refused ? static_cast<unsigned>(AG4F_FAULT) : 0u;
}
// G7f-1e P1/P2 (PLAN-gpu-G7f.md section 24): the CP's power and clock state at the driver's hook, reads only, only while the live forward runs
// (gG7jDiagReads) and GX is held (g5dGate). why: 0 healthy (every 64th submission), 1 the early kick, 2 a stall cleared after it, 3 stage 1.
// A810 GPU registers: RBBM_STATUS, RBBM_INT_0_STATUS, RBBM_CLOCK_CNTL_GLOBAL, RBBM_CGC_P2S_STATUS, CP_RB_RPTR, CP_RB_WPTR,
// CP_INTERRUPT_STATUS_GLOBAL, and 0x092a, G7f-1d's "CP clock off" word (the A7xx CP_IB1_REM_SIZE offset: on A810 maybe no register at all, which
// a healthy reading of 0xdeafbead would show). GMU AO: AHB_FENCE_CTRL, the AHB fence status, the GPU CX busy status, the RPMh power state.
extern "C" {   // AmethystGpuLive.cpp prints them
volatile uint32_t gG7kPower[4][AG7K_POWER_WORDS];   // the latest reading for each why
volatile unsigned gG7kPowerN[4], gG7kPowerDeaf[4], gG7kPowerRefused;   // readings; those where 0x092a read 0xdeafbead; calls refused
}
void g7kPower(unsigned why) {
    if (gGrDown) {++gG7kPowerRefused; return;}   // GR-1a
    if (why > 3) return;
    if (gG7fClosed || !gG7jDiagReads || !gG4dVa[AG4D_WIN_GPU] || !gG4dVa[AG4D_WIN_GMU] || g5dGate(nullptr)) {++gG7kPowerRefused; return;}
    for (unsigned i = 0; i < AG7K_POWER_WORDS; ++i) {
        const unsigned w = ag7k_power_regs[i][0] ? AG4D_WIN_GMU : AG4D_WIN_GPU;
        const uint32_t off = ag7k_power_regs[i][1];
        gG7kPower[why][i] = off <= kG4dBytes[w] - 4u ? AG_MMIO_READ32(gG4dVa[w] + off) : 0xffffffffu;
    }
    ++gG7kPowerN[why];
    if (gG7kPower[why][AG7K_POWER_DEAF] == 0xdeafbeadu) ++gG7kPowerDeaf[why];
}
void g7iForward() {
    ag7i_live &l = amethyst_gpu_g7i;
    if (l.self_verdict == 1 && amethyst_gpu_g7g.registered && amethyst_gpu_g7i_forward) {
        amethyst_gpu_g7i_forward(1);
        l.forward = 1;
        gG7jDiagReads = true;
        if (&native_adreno_power_probe) native_adreno_power_probe = g7kPower;   // G7f-1e P1/P2
        if (&native_adreno_map_idle) native_adreno_map_idle = g7lMapIdle;      // G7f-1g
#ifdef AMETHYST_HAVE_NAW
        alw_setup();   // g9a-nm-fix-1: only the real clock gets here (g7fTest); never taken back: a closed service ends the waits itself
#endif
        AGV("AMETHYST GPU-CX: g7f1 forwarding backboardd's opens to the driver; every other opener refused\n");
        AGV("AMETHYST GPU-CX: g7f1e power readings: %s\n", &native_adreno_power_probe ? "at the driver's hook (healthy 1/64, early kick, cleared, stage 1)" : "none (no hook in this driver)");
        AGV("AMETHYST GPU-CX: g7f1g map waits: %s\n", &native_adreno_map_idle ? "own idle (no 50 ms merge; 500 ms of 1 ms slices)" : "the service's idle (no hook in this driver)");
        AGV("AMETHYST GPU-CX: g7f1h display copy: %s\n", &native_adreno_fences ? "waits for the swap's fence (native_adreno_fences)" : "copies at once (no fence export in this driver)");
    } else AGV("AMETHYST GPU-CX: g7f1 not forwarding (self-test %d, accelerator %u): the hold runs as G7f-0\n", l.self_verdict, amethyst_gpu_g7g.registered);
}
// G7f-1g (PLAN-gpu-G7f.md section 31): the GPU's fences for the display's swap timeline (package/AmethystDisplayOnlyProbe.cpp): the ring's newest
// fence number and the fence word the CP writes, read once without waiting (observeFence with no clock). Only while backboardd's opens are forwarded
// and the service is open; 0, or -1 when there is nothing to read. Called on the display's work loop.
extern "C" int amethyst_gpu_fence_now(uint32_t *submitted, uint32_t *retired) {
    *submitted = *retired = 0;
    if (!gRing || !amethyst_gpu_g7i.forward || gG7fClosed || gRing->poisoned()) return -1;
    const uint32_t newest = gRing->lastSubmitted();
    if (!newest) return -1;
    uint32_t seen = 0;
    const NativeAdrenoRingFence r = gRing->observeFence(newest, nullptr, 0, &seen);
    if (r != NativeAdrenoRingFenceComplete && r != NativeAdrenoRingFenceTimeout) return -1;
    *submitted = newest; *retired = r == NativeAdrenoRingFenceComplete && seen < newest ? newest : seen;
    return 0;
}
void g7iRow(unsigned t) {   // memory reads only
    ag7i_live &l = amethyst_gpu_g7i;
    const ag7e_guard &g = amethyst_gpu_g7e_guard;
    if (amethyst_gpu_g7i_stats) amethyst_gpu_g7i_stats(&l);
    const NativeAdrenoSubmitStats st = gSubmit7.stats();
    l.hangs += st.hangs; l.poisoned = st.poisoned_jobs;
    IOLog("AMETHYST GPU-CX: g7f1 t=%u s: %s; opens served %u forwarded %u (driver refused %u) refused %u; submits %u completed %u timeouts %u; "
          "switches cpu %u live vms %u; stalls %u stage3 %u hangs %u faults %u poisoned %u; fence wptr %u ttbr0 %u tlbiall %u fsr %u resume %u refused %u\n",
          t, ag7i_close_text[l.closed], l.served, l.forwarded, l.forward_refused, l.refused, st.submissions, st.completed, st.timeouts, l.switches_cpu,
          l.live_vms, l.stalls, l.stall3, l.hangs, l.faults, l.poisoned, g.wptr, g.ttbr0, g.tlbiall, g.fsr, g.resume, g.refused);
    if (g.refused) IOLog("AMETHYST GPU-CX: g7f1 REFUSED first: %s %u-bit %05x = %016llx\n", g.first_window == AG7E_GPU ? "gpu" : "smmu", g.first_bytes * 8,
                         g.first_offset, static_cast<unsigned long long>(g.first_value));
}
uint32_t gG2Lc;   // boot 1 (AmethystSwitches.h): amethyst-webkit-lc, read as the hold starts; 0 before
uint32_t g2Ended(const NativeAdrenoSubmitStats &st) {   // AMS_KILLED: a job the recovery dropped is over too (else "stuck" for the rest of the boot)
#ifdef AMETHYST_HAVE_GR2
    return agc2_ended(gG2Lc, st.completed, st.killed);
#else
    return st.completed;
#endif
}
// G7f-1b: once a second in the live hold (memory reads only): completions that stop while work is outstanding.
uint32_t gG7iLastCompleted;
void g7iTrack() {
    ag7i_live &l = amethyst_gpu_g7i;
    const NativeAdrenoSubmitStats st = gSubmit7.stats();
    l.submits = st.submissions; l.completed = g2Ended(st);
    if (amethyst_gpu_g7i_stats) amethyst_gpu_g7i_stats(&l);
    l.stuck_s = l.submits > l.completed && l.completed == gG7iLastCompleted ? l.stuck_s + 1 : 0;
    gG7iLastCompleted = l.completed;
    if (l.stuck_s >= AG7I_STUCK_S && !l.stuck) {
        l.stuck = 1; l.stuck_at = amethyst_gpu_g7d.seconds;
        IOLog("AMETHYST GPU-CX: g7f1 stuck job at %u s: submitted %u completed %u, no completion for %u s\n", l.stuck_at, l.submits, l.completed, l.stuck_s);
        if (amethyst_gpu_g7i_diag) amethyst_gpu_g7i_diag(l.stuck_at, 1);
    }
    if (l.ring_dead && !l.dead_at) {   // G7f-1c-a: once, with the driver's state at that moment
        l.dead_at = amethyst_gpu_g7d.seconds;
        IOLog("AMETHYST GPU-CX: g7f1c ring dead at %u s: submitted %u completed %u; every later wait fails\n", l.dead_at, l.submits, l.completed);
        if (amethyst_gpu_g7i_diag) amethyst_gpu_g7i_diag(l.dead_at, 3);
    }
    if (l.leak_s >= AG7I_LEAK_S && !l.leak_at) {   // G7f-1d: once
        l.leak_at = amethyst_gpu_g7d.seconds;
        IOLog("AMETHYST GPU-CX: g7f1d dead client leak at %u s: a connection still live %u s after its close (%u pending)\n", l.leak_at, l.leak_s, l.pending);
        if (amethyst_gpu_g7i_diag) amethyst_gpu_g7i_diag(l.leak_at, 4);
    }
    if (amethyst_gpu_g7i_slot) amethyst_gpu_g7i_slot(&l, amethyst_gpu_g7d.seconds, gG7iVerdict, gG7kWptrSync ? gG7kSync : nullptr,
                                                     gG7kWptrTwice ? gG7kTwice : nullptr);   // G7f-1d item 1, G7f-1e P3
}
void g7iClose(unsigned why) {
    ag7i_live &l = amethyst_gpu_g7i;
    if (l.closed) return;
    gG7fClosed = true;   // every driver access refused from here on; clients get errors
    if (&native_adreno_power_probe) native_adreno_power_probe = nullptr;   // G7f-1e: no more readings
    if (&native_adreno_map_idle) native_adreno_map_idle = nullptr;           // G7f-1g: back to the service's idle
    l.closed = why; l.closed_at = amethyst_gpu_g7d.seconds;
    const ag7d_state &s = amethyst_gpu_g7d;
    IOLog("AMETHYST GPU-CX: g7f1 service %s at %u s (fsr %08x gfsr %08x gx %08x, temps %d.%d C %d.%d C); GX stays on, no power-down (decision 6)\n",
          ag7i_close_text[why], l.closed_at, s.fsr, s.gfsr, s.gx, s.last[0] / 10, s.last[0] % 10, s.last[1] / 10, s.last[1] % 10);
}
void g7iVerdict() {
    ag7i_live &l = amethyst_gpu_g7i;
    const ag7d_state &s = amethyst_gpu_g7d;
    g7iRow(s.seconds);
    gG7iVerdict = ag7i_verdict(&l, amethyst_gpu_g7e_guard.refused);
    l.verdict_at = s.seconds;
    AGV("AMETHYST GPU-CX: g7f1 verdict=%d at %u s (served %u, switches %u, max %d.%d C %d.%d C); the watch goes on until reboot\n", gG7iVerdict, s.seconds,
        l.served, l.switches_cpu, s.max[0] / 10, s.max[0] % 10, s.max[1] / 10, s.max[1] % 10);
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "G7F1 %s CODE %d", gG7iVerdict == 1 ? "OK" : "FAIL", gG7iVerdict);
    snprintf(line2, sizeof line2, "BB %u SW %u", l.served, l.switches_cpu);
    g5dShow(line1, line2);
}
// G7f-2e (PLAN-gpu-G7f.md sections 46-47): at 70 C with a level above 1, the level-1 vote (264 MHz) once, through G4f's HFI transport (the GMU's
// only HFI user after the hand-over: NativeAdreno talks HFI only in its own cold start, which this path does not take). The guard allows exactly
// the one armed doorbell, for exactly this packet (AmethystGpuG5.h ag5_check_revote). Bounded as G4f's vote: 1000 polls 100 us apart, 100 ms.
// [0] tried, [1] passed, [2] status (0 ok, else AdrenoHfi status or 0xffff timeout), [3] polls, [4] us, [5] firmware error, [6] guard refusal
extern "C" {volatile uint32_t amethyst_gpu_g7e_drop[7];}
// G7f-2h (PLAN-gpu-G7f.md sections 51-52): the accelerator's refused openers by name (AmethystGpuAccelerator.cpp), logged at 30 s and 300 s.
// Weak: the accelerator lives in another object (absent from the host chain harness: then the line says "absent").
extern "C" struct ag7f2h_refused amethyst_accel_refused __attribute__((weak));
extern "C" volatile uint8_t amethyst_accel_refused_lock __attribute__((weak));
extern "C" struct ag7f2i_openers amethyst_accel_openers __attribute__((weak));   // G7f-2i
extern "C" struct ag7f2j_watch amethyst_accel_watch __attribute__((weak));   // G7f-2j
extern "C" void proc_name(int pid, char *buf, int size) __attribute__((weak));
// G7f-2j: once a second, the watched processes' pids (recorded at their accelerator opens): an exit is logged with the hold time and the uptime. The
// signal is not known here (no kernel hook): an exception or exit-reason line just before it names a crash or a reasoned exit; none = a plain kill
// (jetsam, a watchdog or launchd).
static void g7f2jWatch(unsigned seconds) {
    static uint32_t logged[AG7F2J_WATCH];
    if (!&amethyst_accel_watch || !&amethyst_accel_refused_lock || !proc_name) return;
    for (unsigned i = 0; i < AG7F2J_WATCH; ++i) {
        while (__atomic_test_and_set(&amethyst_accel_refused_lock, __ATOMIC_ACQUIRE)) {}
        const int pid = amethyst_accel_watch.pid[i];
        __atomic_clear(&amethyst_accel_refused_lock, __ATOMIC_RELEASE);
        char now[17] = {};
        if (pid > 0) proc_name(pid, now, sizeof now);   // outside the spin flag: it takes the proc list lock
        while (__atomic_test_and_set(&amethyst_accel_refused_lock, __ATOMIC_ACQUIRE)) {}
        if (pid > 0 && amethyst_accel_watch.pid[i] == pid) ag7f2j_check(&amethyst_accel_watch, i, now);
        const uint32_t exits = amethyst_accel_watch.exits[i], replaced = amethyst_accel_watch.replaced[i];
        const int gonePid = amethyst_accel_watch.last_gone[i], nextPid = amethyst_accel_watch.pid[i];
        __atomic_clear(&amethyst_accel_refused_lock, __ATOMIC_RELEASE);
        if (exits == logged[i]) continue;
        logged[i] = exits;
        uint64_t ns = 0;
        absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
        IOLog("AMETHYST GPU-CX: g7f2j exit: %s pid %d gone by t=%u s (uptime %llu.%03llu s, exit %u, %u seen only by the next open); now pid %d\n",
              ag7f2j_watched[i], gonePid, seconds, static_cast<unsigned long long>(ns / 1000000000ull), static_cast<unsigned long long>((ns / 1000000ull) % 1000ull),
              exits, replaced, nextPid);
    }
}
extern "C" void amethyst_gpu_g7f2i_memory(unsigned) __attribute__((weak));   // G7f-2i (AmethystGpuLive.cpp)
extern "C" void amethyst_gpu_g7f2k_closes(unsigned) __attribute__((weak));   // G7f-2k (AmethystGpuLive.cpp)
extern "C" void amethyst_gpu_g8_row(unsigned, uint32_t, uint32_t) __attribute__((weak));        // G8a: the [g8] row (NativeGOPPresenter.cpp, G8 display archive)
extern "C" void amethyst_g8b_status(unsigned) __attribute__((weak));                              // G8b-1: the driver's per-connection status rows (AmethystGpuLive.cpp)
// G8a boot 2: the current stage's on-screen status (NativeGOPPresenter.cpp in the G8 display archive; weak: absent -> "<STAGE> LIVE").
extern "C" int amethyst_stage_status(int *on, int *verdict, uint64_t *cpu) __attribute__((weak));
extern "C" unsigned amethyst_stage_late(unsigned *ago_s) __attribute__((weak));   // gr2c: counted lost frames (-803), seconds since the last
extern "C" int PE_parse_boot_arg_str(const char *, char *, int);   // pexpert (boolean_t = int on arm64); the chain test fakes it
char gAgStage[AGS_NAME_MAX + 1];   // amethyst-stage=<name>; empty = the G7f-1 screen lines
static void g7f2hRefused(unsigned seconds) {
    if (!&amethyst_accel_refused || !&amethyst_accel_refused_lock) {IOLog("AMETHYST GPU-CX: g7f2h t=%u s refused openers: absent\n", seconds); return;}
    struct ag7f2h_refused r;
    while (__atomic_test_and_set(&amethyst_accel_refused_lock, __ATOMIC_ACQUIRE)) {}
    memcpy(&r, const_cast<const struct ag7f2h_refused *>(&amethyst_accel_refused), sizeof r);
    __atomic_clear(&amethyst_accel_refused_lock, __ATOMIC_RELEASE);
    char line[AG7F2H_NAMES * 30 + 1] = {};
    size_t at = 0;
    for (unsigned i = 0; i < AG7F2H_NAMES && r.name[i][0]; ++i) {
        const int n = snprintf(line + at, sizeof line - at, " %s x%u", r.name[i], r.count[i]);
        if (n < 0 || static_cast<size_t>(n) >= sizeof line - at) break;
        at += static_cast<size_t>(n);
    }
    IOLog("AMETHYST GPU-CX: g7f2h t=%u s refused openers:%s; other %u\n", seconds, at ? line : " none", r.other);
    if (&amethyst_accel_openers) {   // G7f-2i: the forwarded openers (refused = the driver's answers, the plugin's marker opens included)
        struct ag7f2i_openers o;
        while (__atomic_test_and_set(&amethyst_accel_refused_lock, __ATOMIC_ACQUIRE)) {}
        memcpy(&o, const_cast<const struct ag7f2i_openers *>(&amethyst_accel_openers), sizeof o);
        __atomic_clear(&amethyst_accel_refused_lock, __ATOMIC_RELEASE);
        for (unsigned half = 0; half < 2; ++half) {   // two lines of 8 names: each stays well under IOLog's line
            char row[8 * 36 + 1] = {};
            size_t used = 0;
            for (unsigned i = half * 8; i < half * 8 + 8 && o.name[i][0]; ++i) {
                const int n = snprintf(row + used, sizeof row - used, " %s %u/%u", o.name[i], o.opens[i], o.refused[i]);
                if (n < 0 || static_cast<size_t>(n) >= sizeof row - used) break;
                used += static_cast<size_t>(n);
            }
            if (half == 0 || used) IOLog("AMETHYST GPU-CX: g7f2i t=%u s openers %u (opens/refused):%s\n", seconds, half + 1, used ? row : " none");
        }
        if (o.other) IOLog("AMETHYST GPU-CX: g7f2i t=%u s openers: %u more opens by names past 16\n", seconds, o.other);
    }
    if (amethyst_gpu_g7f2i_memory) amethyst_gpu_g7f2i_memory(seconds);
}
// W3 thermal guard: the same vote for any table level (index into ag4f_levels); the guard's armed ring passes exactly that level's packet.
static bool g7eVote(unsigned level) {
    volatile uint32_t *r = amethyst_gpu_g7e_drop;
    ag5_guard &g5 = amethyst_gpu_g5_guard;
    const ag4f_level *lv = ag4f_vote_level(level);   // G8d: AG4F_RAISED too
    if (!lv) {r[2] = 0xfffeu; return false;}
    const uint32_t vote[3] = {AG4F_VOTE_ACK_TYPE, lv->perf, lv->bw};
    uint32_t header = 0;
    r[0] = r[0] + 1;
    g5.revote_level = level;
    g5.revote_armed = 1;
    AdrenoHfiStatus st = AdrenoHfiSend(&gG4dDevice.hfi, AG4F_VOTE_ID, vote, 3, &header);
    g5.revote_armed = 0;
    r[6] = g5.bad_revote;
    if (st != AdrenoHfiSuccess) {r[2] = static_cast<uint32_t>(st); return false;}
    const uint64_t begin = g4fNow(nullptr);
    for (uint32_t polls = 1;; ++polls) {
        uint32_t out[16], fw = 0;
        size_t words = 0;
        st = AdrenoHfiPoll(&gG4dDevice.hfi, out, 16, &words, &fw);
        const uint64_t us = g4fNow(nullptr) - begin;
        r[3] = polls; r[4] = static_cast<uint32_t>(us);
        if (st == AdrenoHfiSuccess) {
            if (us >= AG4F_VOTE_TIMEOUT_US) {r[2] = 0xffffu; return false;}   // a late reply does not count (as G4f)
            r[2] = 0; r[1] = r[1] + 1; return true;
        }
        if (st != AdrenoHfiEmpty) {r[2] = static_cast<uint32_t>(st); r[5] = fw; return false;}
        if (polls >= AG4F_VOTE_POLLS || us >= AG4F_VOTE_TIMEOUT_US) {r[2] = 0xffffu; return false;}
        IODelay(100);
    }
}
static bool g7eDrop() {return g7eVote(0);}   // G7f-2e: level 1 (264 MHz)
static void g7eDeci(char *out, size_t size, int d) {snprintf(out, size, "%s%d.%d", d < 0 ? "-" : "", (d < 0 ? -d : d) / 10, (d < 0 ? -d : d) % 10);}

// G8d (PLAN-gpu-G8.md section 13.27, owner decision 1): at 300 s of an amethyst-stage=g8d boot, still at 763 MHz, not throttled, the service open and
// the temperatures good, one vote for bandwidth row 7 (AG4F_RAISED). The guard passes exactly that packet; the reply must come in 100 ms. Without
// it the hold re-votes row 5 (the G7c level) and stays there. Once raised, the W3 guard's return from 510 MHz goes back to the raised entry.
#define AG8D_RAISE_AT 300u
static bool gG8dRaised;
static unsigned gG8dRaise;   // 0 not tried, 1 raised, 2 refused and back at row 5, 3 refused and the re-vote failed too, 4 not tried (state)
static bool g8dStage() {return ags_stage_is(gAgStage, "g8d");}   // g8d (boot 1) and g8d2 (boot 2)
static void g8dRaise(unsigned t, bool eligible, const char *a, const char *b) {
    if (!eligible) {gG8dRaise = 4; IOLog("AMETHYST G8: [g8y] bw t=%u s not raised: %u kHz bw %u (needs 763000 kHz bw 5, not throttled, open, temps good)\n", t,
                                         gAgLevel->khz, gAgLevel->bw); return;}
    if (g7eVote(AG4F_RAISED)) {
        gG8dRaised = true; gG8dRaise = 1; gAgLevel = &ag4f_raised;
        IOLog("AMETHYST G8: [g8y] bw t=%u s raised: bw 5 -> 7 at 763000 kHz, guard %u (packet = row 7), acked in %u us (%u polls), temps %s C %s C\n", t,
              amethyst_gpu_g7e_drop[6], amethyst_gpu_g7e_drop[4], amethyst_gpu_g7e_drop[3], a, b);
        return;
    }
    const uint32_t why = amethyst_gpu_g7e_drop[2], guard = amethyst_gpu_g7e_drop[6], fw = amethyst_gpu_g7e_drop[5];
    const bool back = g7eVote(AGT_TOP_LEVEL);
    gG8dRaise = back ? 2 : 3;
    IOLog("AMETHYST G8: [g8y] bw t=%u s REFUSED: row 7 vote status %x guard %u fw %x; re-vote row 5 %s (status %x)\n", t, why, guard, fw,
          back ? "acked" : "FAILED", amethyst_gpu_g7e_drop[2]);
}

// G8d boot 2 (PLAN-gpu-G8.md section 13.29 B5): at 360 s of an amethyst-stage=g8d2 boot, once the 300 s raise was acked and the GPU is
// still at the raised entry (not throttled, open, temps good), one vote for 895 MHz (AG4F_CLIMB, bw row 7). Refused: one re-vote of the
// raised entry (763 MHz, bw 7), logged. The thermal guard drops from 895 to 510 MHz and returns to 763 (never 895 again).
#define AG8D2_CLIMB_AT 360u
static unsigned gG8d2Climb;   // 0 not yet, 1 at 895, 2 refused + back at 763, 3 refused + re-vote failed, 4 not eligible
static void g8d2Climb(unsigned t, bool eligible, const char *a, const char *b) {
    if (!eligible) {gG8d2Climb = 4; IOLog("AMETHYST G8: [g8y] climb t=%u s not voted: %u kHz bw %u raise %u (needs the acked raise, not throttled, open, temps good)\n", t,
                                          gAgLevel->khz, gAgLevel->bw, gG8dRaise); return;}
    if (g7eVote(AG4F_CLIMB)) {
        gG8d2Climb = 1; gAgLevel = &ag4f_climb;
        IOLog("AMETHYST G8: [g8y] climb t=%u s voted: 763000 -> 895000 kHz at bw 7, guard %u, acked in %u us (%u polls), temps %s C %s C\n", t,
              amethyst_gpu_g7e_drop[6], amethyst_gpu_g7e_drop[4], amethyst_gpu_g7e_drop[3], a, b);
        return;
    }
    const uint32_t why = amethyst_gpu_g7e_drop[2], guard = amethyst_gpu_g7e_drop[6], fw = amethyst_gpu_g7e_drop[5];
    const bool back = g7eVote(AG4F_RAISED);
    gG8d2Climb = back ? 2 : 3;
    IOLog("AMETHYST G8: [g8y] climb t=%u s REFUSED: 895 MHz vote status %x guard %u fw %x; re-vote 763 MHz bw 7 %s (status %x)\n", t, why, guard, fw,
          back ? "acked" : "FAILED", amethyst_gpu_g7e_drop[2]);
}

// ---- GR-1a (PLAN-gpu-GR.md section 9, AmethystGpuGR.h): one planned GPU reset with the GPU idle and healthy, at 240 s of the hold. ----
// The driver calls grRestart from native_adreno_planned_restart under its lock, after every fence completed; recover() then installs the kernel
// table. One [gr] row per step after the reset (no log line inside it: the budget is 2 s). Any failure: the driver poisons the ring, the presenter
// copies with the CPU, the service closes; after a failure once the power-down began every GPU, GMU and SMMU access stays refused (gGrDown).
extern "C" IOReturn native_adreno_planned_restart(NativeAdrenoRestart, void *, uint32_t, uint32_t[4]) __attribute__((weak));
extern "C" {
extern volatile uint64_t native_gop_gpu_offers __attribute__((weak));
extern volatile uint64_t native_gop_gpu_completions __attribute__((weak));
extern volatile uint64_t native_gop_gpu_failures __attribute__((weak));
extern volatile uint32_t native_gop_gpu_off __attribute__((weak));
extern volatile uint64_t native_gop_gpu_refused __attribute__((weak));
extern volatile uint32_t amethyst_g8b_devlost __attribute__((weak));
// GR-1a2: after a failed reset the driver's sink (NativeAdrenoSink.h), the display's freeze (NativeLegacyDisplay.cpp), the halt path (H1)
extern volatile uint32_t native_adreno_sink __attribute__((weak));
extern volatile uint64_t native_adreno_sink_counts[8] __attribute__((weak));
extern volatile uint32_t native_legacy_frozen __attribute__((weak));
extern volatile uint64_t native_legacy_frozen_counts[3] __attribute__((weak));
int reboot_kernel(int, char *) __attribute__((weak));
// GR-1b: the driver's hang recovery (NativeAdrenoPublish.cpp, NativeAdrenoHang.h), the presenter's finished frames and hang window
IOReturn native_adreno_hang_restart(NativeAdrenoRestart, void *, uint32_t[4], char *) __attribute__((weak));
int native_adreno_injection(unsigned, uint32_t *) __attribute__((weak));
extern volatile uint32_t native_adreno_recovery_on __attribute__((weak));
extern volatile uint32_t native_adreno_recovery[8] __attribute__((weak));
extern volatile uint32_t native_adreno_alive[7] __attribute__((weak));
extern volatile uint32_t native_adreno_bans[3] __attribute__((weak));
extern volatile uint64_t native_adreno_busy[16] __attribute__((weak));
extern volatile uint64_t native_gop_gpu_last_done __attribute__((weak));
extern volatile uint64_t native_gop_gpu_counted_failures __attribute__((weak));
void native_gop_gpu_window(int, int) __attribute__((weak));
}
int gGrStop;                      // the failed reset's code (the presenter's judge reads it: amethyst_gr_stop_code)
unsigned gGrRestartAt, gGrRestarted;
extern "C" int amethyst_gr_stop_code(void) {return gGrStop;}
int gGrSoft;                      // GR-1b: a code that only fails the test
char gGrBanned[20];               // GR-1b: the process whose hung job lost it its device
bool gGrHung;                     // GR-1b: grRestart resets a hung GPU (its bus halted first)
extern "C" int amethyst_gr_soft_code(void) {return gGrSoft;}
extern "C" int amethyst_gr_lost_expected(const char *who) {return agz_lost_expected(gGrBanned, who);}   // AmethystGpuLive.cpp: no -810 for it
extern "C" uint64_t amethyst_gr_fakes(void) {
    const volatile uint64_t *c = native_adreno_sink_counts;
    return c ? c[0] + c[1] : 0;   // fake submits + fake waits
}
struct gr_row {uint32_t at_us; int rc;};
struct gr_state {
    unsigned ran, failed_step, smmu_class, cc_stores;
    int rc;
    uint64_t t0;
    gr_row row[AGZ_STEPS];
    uint32_t boot_scr0, hfi_iova, log_iova, cx_off_tries, cx_on_tries, hw_off, hw_on, scratch, completed;
    uint64_t g3_ttbr0, g5_ttbr0;
    agz_smmu_view view;
    ag5_result y;
    ShengGmuStartupResult cold;
    unsigned cold_status, cold_ok;
    ag4f_result x;
    ag5e_result hw;
    unsigned cp_status[6];
    agz_cx_trace tr;   // GR-1a2: the CX cycle, the test registers, the RSC wake
    agz_regs k;
    int cx_rc, regs_rc, rsc_rc, halt_rc;
    agz_halt halt;   // GR-1b
    uint64_t total_us;
    uint32_t out[4];
};
gr_state gGr;
uint32_t gGrBits;
int gGrImage;   // BE6: either GR bit (agz_be6_skip): no raise, no climb
uint64_t grNow() {return g4fNow(nullptr);}
void grRow(unsigned step, int rc) {gGr.row[step] = {static_cast<uint32_t>(grNow() - gGr.t0), rc};}
int grCcWrite(uint32_t value) {   // GR-1a's two GPUCC stores (the probe's other GPUCC writer, wr(), allows only agc_stores)
    if (!gVa[AGR_WIN_GPUCC] || !agz_cc_allowed(&gGrCc, AGC_CX_GDSCR, value)) return 1;
    AG_MMIO_WRITE32(gVa[AGR_WIN_GPUCC] + AGC_CX_GDSCR, value);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
int grCpStore(uint32_t offset, uint32_t value) {
    if (gGrDown || !gG4dVa[AG4D_WIN_GPU] || (offset & 3u) || offset > kG4dBytes[AG4D_WIN_GPU] - 4u || g5dGate(nullptr)) return 1;
    if (!agz_cp_allow(&gGrCp, offset, value)) return 1;   // never reaches the bus when refused
    AG_MMIO_WRITE32(gG4dVa[AG4D_WIN_GPU] + offset, value);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
uint32_t grSmmu(uint32_t off) {return AG_MMIO_READ32(static_cast<uintptr_t>(gSmmuFull->getVirtualAddress()) + off);}
// GR-1a2: GPUCC for agz_cx_cycle (the status read; the two GDSCR stores through grCcWrite's guard), and the test registers / RSC wake
// (reads agz_regs_read_allowed only, the two RSC stores agz_rsc_allow only)
int grCcRead(void *, unsigned w, uint32_t off, uint32_t *v) {return w == AGR_WIN_GPUCC && off == AGC_CX_HWCTRL ? rd(nullptr, w, off, v) : 1;}
int grCcStore(void *, unsigned w, uint32_t off, uint32_t v) {return w == AGR_WIN_GPUCC && off == AGC_CX_GDSCR ? grCcWrite(v) : 1;}
uint64_t grNowIo(void *) {return grNow();}
agz_rsc gGrRsc;
int grRegRead(void *, unsigned w, uint32_t off, uint32_t *v) {
    if (gGrDown || w > 1u || !gG4dVa[w] || (off & 3u) || off > kG4dBytes[w] - 4u || !agz_regs_read_allowed(w, off)) return 1;
    *v = AG_MMIO_READ32(gG4dVa[w] + off);
    return 0;
}
int grRscWrite(void *, unsigned w, uint32_t off, uint32_t v) {
    if (gGrDown || w != 0u || !gG4dVa[0] || (off & 3u) || off > kG4dBytes[0] - 4u || !agz_rsc_allow(&gGrRsc, w, off, v)) return 1;   // never reaches the bus
    AG_MMIO_WRITE32(gG4dVa[0] + off, v);
    return 0;
}
// GR-1b: the hung GPU's bus halt, two stores through agz_halt_allow only, while GX is still requested
agz_halt gGrHalt;
int grHaltRead(void *, unsigned w, uint32_t off, uint32_t *v) {
    if (gGrDown || w != AG4D_WIN_GPU || off != AGZ_RBBM_HALT_ACK || !gG4dVa[w] || g5dGate(nullptr)) return 1;
    *v = AG_MMIO_READ32(gG4dVa[w] + off);
    return 0;
}
int grHaltWrite(void *, unsigned w, uint32_t off, uint32_t v) {
    if (gGrDown || w != AG4D_WIN_GPU || !gG4dVa[w] || g5dGate(nullptr) || !agz_halt_allow(&gGrHalt, w, off, v)) return 1;   // never reaches the bus
    AG_MMIO_WRITE32(gG4dVa[w] + off, v);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
// The hook. completed: the driver's last completed fence (= the last submitted one).
IOReturn grRestart(void *, NativeAdrenoRing *ring, uint32_t completed) {
    gr_state &r = gGr;
    static const ag4f_io gmu = {nullptr, g4fSeqRead, g4fSeqWrite, g4dBarrier, delayUs, g4fNow, nullptr};
    r.completed = completed;
#define GR_FAIL(step) do {r.failed_step = (step); r.rc = agz_step_code[step]; grRow(step, r.rc); goto failed;} while (0)
#define GR_FAIL_CODE(step, code) do {r.failed_step = (step); r.rc = (code); grRow(step, r.rc); goto failed;} while (0)
    grRow(AGZ_IDLE, 0);
    if (!ring || ring != gRing || !gSmmuFull || !gContext || !gGpuContext || !gVa[AGR_WIN_GPUCC]) GR_FAIL(AGZ_IDLE);
    gGrActive = true;
    r.boot_scr0 = grSmmu(0x0);
    r.g3_ttbr0 = amethyst_gpu_g3c_guard.ttbr0;
    r.g5_ttbr0 = amethyst_gpu_g5b_guard.ttbr0;
    r.hfi_iova = amethyst_gpu_g4d_guard.hfi_iova;
    r.log_iova = amethyst_gpu_g4d_guard.log_iova;
    if (gGrHung) {   // GR-1b, a8xx_recover: stop the SQE, halt the bus (RBBM_GBIF_HALT); no ACK: stop here, nothing is powered off
        static const ag4f_io halt = {nullptr, grHaltRead, grHaltWrite, g4dBarrier, delayUs, grNowIo, nullptr};
        gGrHalt = {};
        r.halt_rc = agz_halt_bus(&halt, &gGrHalt);
        r.halt = gGrHalt;
        if (r.halt_rc) GR_FAIL_CODE(AGZ_RELEASE, r.halt_rc);
    }
    // 2, 3: the GX request withdrawn, then G5's power-down (bus halt, PREPARE_SLUMBER, CM3 reset, RSC sleep), through the GR down guard only
    agz_down_init(&gGrDownGuard, &amethyst_gpu_g4f_guard);
    gGrDownGuard.enabled = 1;
    if (ag4f_store(&gmu, &amethyst_gpu_g4f_guard, AG4E_DOORBELL, AG4F_OOB_CLEAR)) {gGrDownGuard.enabled = 0; GR_FAIL(AGZ_RELEASE);}
    grRow(AGZ_RELEASE, 0);
    {
        ag5_guard down;
        ag5_init(&down, &amethyst_gpu_g4f_guard);
        down.hung = gGrHung;
        ag5_slumber(&gmu, &down, &gG4dDevice.hfi, &r.y);
    }
    gGrDownGuard.enabled = 0;
    if (r.y.step != 9 || r.y.failed || gGrDownGuard.refused || gGrDownGuard.next != AG5_ENTRIES) GR_FAIL(AGZ_SLUMBER);
    grRow(AGZ_SLUMBER, 0);
    // 4, 5 (GR-1a2): the status before, the collapse (RETAIN_FF off), 1 us settle, polls traced, held off >= 500 us, the power-up request
    // (gdsc.c:167-189). From the collapse store on nothing but GPUCC is reachable.
    gGrDown = true;
    gGrCc = 0;
    {
        static const ag4f_io cc = {nullptr, grCcRead, grCcStore, g4dBarrier, delayUs, grNowIo, nullptr};
        r.cx_rc = agz_cx_cycle(&cc, AGR_WIN_GPUCC, AGC_CX_GDSCR, AGC_CX_HWCTRL, &r.tr);
        r.cx_off_tries = r.tr.polls_off; r.cx_on_tries = r.tr.polls_on; r.hw_off = r.tr.before; r.hw_on = r.tr.after_on;
        r.cc_stores = gGrCc;
        if (r.cx_rc == -853) GR_FAIL(AGZ_CX_UP);
        if (r.cx_rc) GR_FAIL_CODE(AGZ_CX_OFF, r.cx_rc);   // -852 never off, -864 back on by itself: the power-up request is back, stop
    }
    grRow(AGZ_CX_OFF, 0);
    gGrDown = false;
    // the collapse proven by two CX flops the boot stored (they must read 0); CM3_SYSRESET and RSCC_SEQ_BUSY_DRV0 for the log. Not cleared:
    // stop here, before any GMU store.
    {
        static const ag4f_io regs = {nullptr, grRegRead, grRscWrite, g4dBarrier, delayUs, grNowIo, nullptr};
        r.regs_rc = agz_regs_check(&regs, &r.k);
        if (r.regs_rc) {gGrDown = true; GR_FAIL_CODE(AGZ_CX_UP, r.regs_rc);}
    }
    grRow(AGZ_CX_UP, 0);
    // 6: the SMMU as it is now; fresh: the GMU's bank again through G3c's guard (re-armed), the same table root
    r.view = {grSmmu(0x0), r.boot_scr0, grSmmu(0x48), grSmmu(AG3_SMR), grSmmu(AG3_S2CR), grSmmu(AG3_CB), grSmmu(AG5C_SMR), grSmmu(AG5C_S2CR), grSmmu(AG5C_CB)};
    r.smmu_class = agz_smmu_class(&r.view);
    if (r.smmu_class == AGZ_SMMU_MIXED) {gGrDown = true; GR_FAIL(AGZ_SMMU);}
    if (r.smmu_class == AGZ_SMMU_FRESH) {
        amethyst_gpu_g3c_guard = {};
        const IOReturn st = gContext->reprogram(&gGuardIo);
        if (st || !agz_g3c_again_ok(&amethyst_gpu_g3c_guard, r.g3_ttbr0) || grSmmu(0x48)) {gGrDown = true; GR_FAIL(AGZ_SMMU);}
    }
    grRow(AGZ_SMMU, 0);
    // 7 (GR-1a2): the RSC woken first, as a6xx_gmu_fw_start -> a6xx_rpmh_start (a6xx_gmu.c:955, 607-635): G5's slumber put it to sleep
    {
        static const ag4f_io regs = {nullptr, grRegRead, grRscWrite, g4dBarrier, delayUs, grNowIo, nullptr};
        gGrRsc = {};
        r.rsc_rc = agz_rsc_wake(&regs, &r.k);
        if (r.rsc_rc) {gGrDown = true; GR_FAIL_CODE(AGZ_GMU, r.rsc_rc);}
    }
    // 7: the GMU again: G4f's cold start (firmware, 4 HFI commands) behind fresh G4d/G4e/G4f guards, then GX requested and kept
    {
        ag4d_guard &load = amethyst_gpu_g4d_guard;
        ag4e_guard &e = amethyst_gpu_g4e_guard;
        ag4f_guard &g = amethyst_gpu_g4f_guard;
        ShengGmuDevice &d = gG4dDevice;
        if (!ag4d_init(&load, sheng_gmu_firmware, sizeof sheng_gmu_firmware, gG4dBlocks, SHENG_GMU_FIRMWARE_BLOCKS, r.hfi_iova, r.log_iova)) {gGrDown = true; GR_FAIL(AGZ_GMU);}
        ag4e_init(&e, &load, gG4dConfig.hfi.cpu, static_cast<uint32_t>(gG4dConfig.hfi.iova));
        ag4f_init(&g, &e);
        amethyst_gpu_g4f_guard.level = gAgLevel;   // the boot's level (as g4fStage)
        ag5_init(&amethyst_gpu_g5_guard, &g);
        d.boot_attempted = 0;
        d.startup = {};
        const ShengGmuStartupLimits limits = {1000, 100, 100000, 1000000};
        const ShengGmuStatus status = ShengGmuColdStart(&d, &gG4dConfig, &gStartup, &limits, &r.cold);
        const ShengGmuResult &l = r.cold.load;
        const AdrenoHfiStartupResult &p = r.cold.protocol;
        const ag4e_result_view rv = {{static_cast<unsigned>(status), l.phase, l.complete_hash_verified, l.reset_verified, l.firmware_ready_observed, l.hfi_ready_observed,
                                      l.firmware_init_result, l.hfi_status},
                                     static_cast<unsigned>(r.cold.protocol_status), r.cold.protocol_status != AdrenoHfiStartupInvalid,
                                     static_cast<unsigned>(p.transport_status), static_cast<unsigned>(p.stage), p.acknowledged_stages, p.published_commands,
                                     static_cast<unsigned>(r.cold.health_status)};
        r.cold_status = static_cast<unsigned>(status);
        r.cold_ok = status == ShengGmuSuccess && ag4f_cold_ok(&e, &rv);
        if (!r.cold_ok) {
            if (status == ShengGmuSuccess) {(void)g4fWrite(nullptr, 0, AG4D_SYSRESET, 1); (void)g4dBarrier(nullptr);}   // started but a field differs: stop it
            gGrDown = true; GR_FAIL(AGZ_GMU);
        }
        agz_gx_on(&gmu, &g, &d.hfi, &r.x);
        if (!agz_gx_kept(&g, &r.x)) {gGrDown = true; GR_FAIL(AGZ_GMU);}
    }
    grRow(AGZ_GMU, 0);
    // 8: fresh: the GPU's bank again through G5b's guard (re-armed): ACTLR, then the kit's program and routes, the same table root
    if (r.smmu_class == AGZ_SMMU_FRESH) {
        ag5c_guard &g = amethyst_gpu_g5b_guard;
        g = {};
        g.enabled = 1;
        gGrSmmu = true;
        IOReturn st = g5bwWrite32(nullptr, AG5C_CB + 0x004, AG5C_ACTLR) || g5bwBarrier(nullptr) ? kIOReturnIOError : kIOReturnSuccess;
        if (!st) st = gGpuContext->reprogram(&gGuardIo5b);
        gGrSmmu = false;
        g.enabled = 0;
        if (st || !agz_g5b_again_ok(&g, r.g5_ttbr0) || grSmmu(0x48)) {gGrDown = true; GR_FAIL(AGZ_GPU_CTX);}
    }
    grRow(AGZ_GPU_CTX, 0);
    // 9: a8xx hw_init, G5d's guard re-armed (quiet: no flush, no screen)
    {
        ag5e_guard &g = amethyst_gpu_g5d_guard;
        g = {};
        g.enabled = 1;
        gLightStep = 0;
        r.hw = {};
        const ag5e_io io = {nullptr, g5dGate, g5dRead, g5dWrite};
        ag5e_run(&io, &g, &r.hw);
        g.enabled = 0;
        if (r.hw.hw.step != 9 || r.hw.stop || ag5e_verdict(&g, &r.hw) != 1) {gGrDown = true; GR_FAIL(AGZ_HWINIT);}
    }
    grRow(AGZ_HWINIT, 0);
    // 10: the CP: SQE base, the ring programmed again (NativeAdrenoRing::restart: empty, the completed fence kept), BV shadow, SQE_CNTL, CP_ME_INIT
    {
        // GR-1b: a fresh object each reset: its run() is one-shot, so a boot's second reset failed here (-858)
        NativeAdrenoCpInit cp;
        gGrCp = {};
        gGrCp.ring = static_cast<const volatile uint32_t *>(gGpuContext->buffer(1).mapping());
        gGrCp.pwrup = static_cast<const volatile uint32_t *>(gGpuContext->buffer(3).mapping());
        gGrCp.list = amethyst_gpu_g5f_guard.list_copy;
        gGrCp.enabled = 1;
        const NativeAdrenoRingIo rio = {nullptr, g5eRingWrite, g5eRingRead, g5eBarrier, nullptr, g5eFenceStatus};
        const NativeAdrenoRingClock clock = {nullptr, g5eNow, g5eIdle};
        if (cp.setRegisters(NativeAdrenoRegisterTable::gen8()) || g5eStore(ag5f_store[0][0], ag5f_store[0][1]) || g5eStore(ag5f_store[1][0], ag5f_store[1][1]))
            {gGrCp.enabled = 0; gGrDown = true; GR_FAIL(AGZ_CP);}
        r.cp_status[0] = static_cast<unsigned>(ring->restart(completed));
        if (r.cp_status[0] || g5eStore(0x2020, 0x00300008u) || g5eStore(0x2024, 0) || g5eStore(AG5F_SQE_CNTL, 1)) {gGrCp.enabled = 0; gGrDown = true; GR_FAIL(AGZ_CP);}
        const NativeAdrenoCpInitConfig config = {GpuSqeIova, GpuPwrupIova, 1};   // the SQE base read back and compared
        uint32_t fence = 0;
        r.cp_status[1] = static_cast<unsigned>(cp.run(&rio, ring, &config, &fence, false));
        if (!r.cp_status[1]) r.cp_status[2] = static_cast<unsigned>(ring->idle(&clock, AG5F_IDLE_US));
        if (r.cp_status[1] || r.cp_status[2] || gGrCp.refused) {gGrCp.enabled = 0; gGrDown = true; GR_FAIL(AGZ_CP);}
        grRow(AGZ_CP, 0);
        // 11: the secure-mode exit and a scratch write behind it: the zap survived the collapse only if the word arrives
        volatile uint32_t *scratch = static_cast<volatile uint32_t *>(gGpuContext->buffer(4).mapping());
        scratch[1] = 0;
        if (g5ePublish(nullptr, scratch, AG5F_PAGE)) {gGrCp.enabled = 0; gGrDown = true; GR_FAIL(AGZ_SECURE);}
        r.cp_status[3] = static_cast<unsigned>(ring->submitUnfenced(ag5g_ring_tail, AGZ_CP_EXIT_WORDS));
        if (!r.cp_status[3]) r.cp_status[4] = static_cast<unsigned>(ring->idle(&clock, AG5F_IDLE_US));
        if (!g5eAcquire(nullptr, scratch, AG5F_PAGE)) r.scratch = scratch[1];
        if (r.cp_status[3] || r.cp_status[4] || gGrCp.refused || r.scratch != AG5G_SCRATCH_VALUE) {gGrCp.enabled = 0; gGrDown = true; GR_FAIL(AGZ_SECURE);}
        grRow(AGZ_SECURE, 0);
        // 12: GMEM_PROTECT through the BR aperture
        if (g5eStore(AG5F_APERTURE, AG5F_APERTURE_BR) || g5eStore(AG5G_GMEM_OFFSET, AG5G_GMEM_VALUE) || g5eStore(AG5F_APERTURE, 0) || gGrCp.next != AGZ_CP_STORES || gGrCp.refused)
            {gGrCp.enabled = 0; gGrDown = true; GR_FAIL(AGZ_GMEM);}
        gGrCp.enabled = 0;
        grRow(AGZ_GMEM, 0);
    }
    gGrActive = false;
    return kIOReturnSuccess;
failed:
    gGrActive = false;
    gGrDownGuard.enabled = 0;
    gGrSmmu = false;
    gGrDown = true;   // GR-1a2: whatever step failed, nothing of the GPU is touched again
    if (&native_adreno_sink) native_adreno_sink = 1;   // still under the driver's lock: no client call gets past it to the GPU
    return kIOReturnIOError;
#undef GR_FAIL
#undef GR_FAIL_CODE
}
uint64_t grExits() {
    uint64_t n = 0;
    if (&amethyst_accel_watch) for (unsigned i = 0; i < AG7F2J_WATCH; ++i) n += amethyst_accel_watch.exits[i];
    return n;
}
void grPrintRows() {
    const gr_state &r = gGr;
    for (unsigned i = AGZ_IDLE; i <= AGZ_TABLE; ++i) {
        const bool reached = r.row[i].at_us || r.row[i].rc || (r.failed_step && i == r.failed_step);
        if (!reached && !(i == AGZ_TABLE && !r.failed_step && !r.rc)) continue;
        IOLog("AMETHYST GPU-GR: [gr] step %2u %-8s rc %d at %u.%03u ms\n", i, agz_step_name[i], r.row[i].rc, r.row[i].at_us / 1000u, r.row[i].at_us % 1000u);
    }
}
// GR-1b: the stop screen, drawn again every second (iOS's last frame stays under it)
void grCountdown(unsigned seconds) {
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "GPU STOPPED %d", gGrStop);
    snprintf(line2, sizeof line2, "RESTARTING IN %u", agz_countdown(seconds, gGrRestartAt));
    g5dShow(line1, line2);
}
// GR-1a2: any failed verdict (agz_after_stop): the sink, the last good frame kept, the service closed with its own reason, the screen,
// the log flushed, and the halt path 60 s later (the hold's thread: the buttons' thread is not touched).
void grStop(unsigned seconds, int code) {
    const agz_stop_plan p = agz_after_stop(code, seconds);
    if (!p.code) return;
    gGrStop = p.code;
    gGrDown = true;
    if (&native_adreno_sink) native_adreno_sink = p.sink;
    if (&native_legacy_frozen) native_legacy_frozen = p.freeze;
    if (p.closed_reset) g7iClose(AG7I_CLOSED_RESET);
    gGrRestartAt = p.restart_at;
    IOLog("AMETHYST GPU-GR: [gr] STOP code %d at %u s: GPU stopped (driver sink %s, last good frame kept %s, service closed: GPU reset failed); "
          "restart through the halt path at %u s\n", p.code, seconds, &native_adreno_sink ? "on" : "ABSENT", &native_legacy_frozen ? "on" : "ABSENT", p.restart_at);
    grCountdown(seconds);
    g5Flush(amethyst_gpu_g5d_result.flushes, amethyst_gpu_g5d_result.flush_failed);
}
void grSinkRow(unsigned seconds) {
    const volatile uint64_t *c = native_adreno_sink_counts;
    const volatile uint64_t *f = native_legacy_frozen_counts;
    IOLog("AMETHYST GPU-GR: [gr] sink t=%u s stop %d fake submits %llu waits %llu maps %llu allocs %llu frees %llu kept %llu timestamps %llu queues %llu; "
          "frozen frames %llu late %llu gpu-failed %llu\n", seconds, gGrStop,
          c ? (unsigned long long)c[0] : 0ull, c ? (unsigned long long)c[1] : 0ull, c ? (unsigned long long)c[2] : 0ull, c ? (unsigned long long)c[5] : 0ull,
          c ? (unsigned long long)c[3] : 0ull, c ? (unsigned long long)c[4] : 0ull, c ? (unsigned long long)c[6] : 0ull, c ? (unsigned long long)c[7] : 0ull,
          f ? (unsigned long long)f[0] : 0ull, f ? (unsigned long long)f[1] : 0ull, f ? (unsigned long long)f[2] : 0ull);
}
// GR-1b (owner 2026-12-24): one row, flushed, before each step of the restart (XNU's halt path writes and flushes its own before each of its
// steps: patches/xnu/amethyst-halt-trail.patch), and a hard limit: not down 20 s after the clean restart began, the log is flushed and the
// phone reset directly. Two threads, so that a flush that never returns cannot stop the reset (at 22 s then).
volatile uint32_t gGrWatchFlushed;
uint64_t gGrWatchFrom;
void grStep(const char *what) {
    IOLog("AMETHYST GPU-GR: [gr] restart: %s\n", what);
    g5Flush(amethyst_gpu_g5d_result.flushes, amethyst_gpu_g5d_result.flush_failed);
}
[[noreturn]] void grDirectReset() {   // PSCI SYSTEM_RESET, the call ArmDTPlatform::haltRestart makes at the end of the clean path
#if SHENG_GMU_HOST_TEST   // the host test never takes the phone down
    __builtin_trap();
#else
    __asm__ volatile("dsb sy" ::: "memory");
    for (;;) {
        register uint64_t x0 __asm__("x0") = 0x84000009u;
        register uint64_t x1 __asm__("x1") = 0;
        register uint64_t x2 __asm__("x2") = 0;
        register uint64_t x3 __asm__("x3") = 0;
        __asm__ volatile("smc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3) : : "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory");
        delayUs(nullptr, 1000);
    }
#endif
}
void grWatchFlush(void *, wait_result_t) {
    while (agz_watch((grNow() - gGrWatchFrom) / 1000u, 0) == AGZ_WATCH_WAIT) IOSleep(100);
    grStep("not down after 20 s: the direct reset is next");
    __atomic_store_n(&gGrWatchFlushed, 1u, __ATOMIC_RELEASE);
    for (;;) IOSleep(1000);
}
void grWatchReset(void *, wait_result_t) {
    while (agz_watch((grNow() - gGrWatchFrom) / 1000u, static_cast<int>(__atomic_load_n(&gGrWatchFlushed, __ATOMIC_ACQUIRE))) != AGZ_WATCH_RESET) IOSleep(100);
    grDirectReset();
}
void grRestartPhone(unsigned seconds) {
    gGrRestarted = 1;
    grSinkRow(seconds);
    IOLog("AMETHYST GPU-GR: [gr] restart at %u s after stop code %d\n", seconds, gGrStop);
    grStep("1 of 3: start the 20 s limit (then the log is flushed and the phone reset directly)");
    gGrWatchFrom = grNow();
    thread_t a = nullptr, b = nullptr;
    const bool reset = kernel_thread_start(grWatchReset, nullptr, &a) == KERN_SUCCESS, flush = kernel_thread_start(grWatchFlush, nullptr, &b) == KERN_SUCCESS;
    if (reset) thread_deallocate(a);
    if (flush) thread_deallocate(b);
    grStep(reset && flush ? "2 of 3: the 20 s limit runs" : reset ? "2 of 3: the 20 s limit runs WITHOUT its flush thread" : "2 of 3: NO 20 s limit (no thread)");
    if (reboot_kernel) {
        grStep("3 of 3: reboot_kernel(RB_AUTOBOOT), the clean halt path; its own rows follow");
        const int rc = reboot_kernel(0, const_cast<char *>("amethyst GR stop"));
        IOLog("AMETHYST GPU-GR: [gr] restart: reboot_kernel came back with %d\n", rc);
        grStep("direct reset now");
    } else grStep("3 of 3: no reboot_kernel in this image: direct reset now");
    grDirectReset();
}
// ---- GR-1b: the boot's plan (AmethystGpuGR.h agy_*), polled every 100 ms by the hold's own thread: nothing else of the probe runs meanwhile. ----
agy gGrPlan;
agy_in gGrIn;
uint64_t gGrHoldFrom;
unsigned gGrPromptAt;   // the second the prompt was drawn last, +1
uint32_t gGrInjectedFence;
agy_in grSample() {
    agy_in in = {};
    in.ms = (grNow() - gGrHoldFrom) / 1000u;
    in.offers = native_gop_gpu_offers;
    in.done = native_gop_gpu_last_done;
    in.failures = native_gop_gpu_counted_failures;
    in.errors = &native_adreno_busy ? native_adreno_busy[3] + native_adreno_busy[4] : 0;
    in.exits = grExits();
    in.hangs = native_adreno_recovery[0];
    in.injected = (gGrPlan.state == AGY_ARMED || gGrPlan.state == AGY_HUNG) && native_adreno_injection(3, &gGrInjectedFence) == NAH_INJECTED;   // takes the driver's lock
    in.devlost = &amethyst_g8b_devlost ? amethyst_g8b_devlost : 0;
    in.presenter_off = &native_gop_gpu_off ? native_gop_gpu_off : 0;
    in.closed = amethyst_gpu_g7i.closed;
    return in;
}
void grFreeze(bool on) {if (&native_legacy_frozen) native_legacy_frozen = on ? 1u : 0u;}
void grFlushRow() {g5Flush(amethyst_gpu_g5d_result.flushes, amethyst_gpu_g5d_result.flush_failed);}
void grDetailRows() {
    const gr_state &r = gGr;
    grPrintRows();
    IOLog("AMETHYST GPU-GR: [gr] detail scr0 %08x>%08x gfsr %08x gmu smr %08x s2cr %08x sctlr %08x gpu smr %08x s2cr %08x sctlr %08x hw %08x>%08x smmu %s cx tries off %u on %u gdscr-stores %u\n",
          r.boot_scr0, r.view.scr0, r.view.gfsr, r.view.gmu_smr, r.view.gmu_s2cr, r.view.gmu_sctlr, r.view.gpu_smr, r.view.gpu_s2cr, r.view.gpu_sctlr, r.hw_off, r.hw_on,
          r.smmu_class == AGZ_SMMU_FRESH ? "fresh" : r.smmu_class == AGZ_SMMU_RETAINED ? "retained" : r.smmu_class ? "MIXED" : "-", r.cx_off_tries, r.cx_on_tries,
          r.cc_stores ? r.cc_stores : gGrCc);
    if (gGrHung) IOLog("AMETHYST GPU-GR: [gr] detail bus halt rc %d stores %u refused %u ack %08x (%u polls); cx busy %08x%s\n", r.halt_rc, r.halt.next, r.halt.refused, r.halt.ack, r.halt.polls,
                       r.y.cx_busy, r.y.cx_busy & AG5_CX_BUSY_BIT ? " (still busy: noted, as Linux)" : "");
    IOLog("AMETHYST GPU-GR: [gr] detail slumber step %u failed %u down next %u refused %u (first %u %05x=%08x) cold %u/%u load phase %u fw %08x gx step %u failed %u gx %08x\n",
          r.y.step, r.y.failed, gGrDownGuard.next, gGrDownGuard.refused, gGrDownGuard.first_refused_window, gGrDownGuard.first_refused_offset,
          gGrDownGuard.first_refused_value, r.cold_status, r.cold_ok, r.cold.load.phase, r.cold.load.firmware_init_result, r.x.step, r.x.failed, r.x.gx_later);
    IOLog("AMETHYST GPU-GR: [gr] cx rc %d before %08x off at %u us (%u polls) held off %u us back %u us on at %u us (%u polls) after %08x trace %u\n",
          r.cx_rc, r.tr.before, r.tr.off_at_us, r.tr.polls_off, r.tr.off_us, r.tr.back_at_us, r.tr.on_at_us, r.tr.polls_on, r.tr.after_on, r.tr.n);
    for (unsigned i = 0; i < r.tr.n; i += 8) {
        char row[160]; unsigned at = 0;
        for (unsigned j = i; j < r.tr.n && j < i + 8 && at < sizeof row; ++j) {
            const int w = snprintf(row + at, sizeof row - at, " %u:%08x", r.tr.e[j].t_us, r.tr.e[j].v);
            if (w < 0) break;
            at += static_cast<unsigned>(w);
        }
        IOLog("AMETHYST GPU-GR: [gr] cx poll us:status%s\n", row);
    }
    IOLog("AMETHYST GPU-GR: [gr] regs rc %d qtbl %08x gen8 %08x (must be 0) cm3_sysreset %08x rscc_seq_busy_drv0 %08x read-failed %u; "
          "rsc wake rc %d ack %08x (%u polls) seq_busy %08x (%u polls) stores %u refused %u\n",
          r.regs_rc, r.k.qtbl, r.k.gen8, r.k.sysreset, r.k.seq_busy, r.k.read_failed, r.rsc_rc, r.k.ack, r.k.ack_polls, r.k.seq_busy_after, r.k.busy_polls,
          gGrRsc.next, gGrRsc.refused);
    IOLog("AMETHYST GPU-GR: [gr] detail hw_init step %u stop %u cp %x %x %x %x %x stores %u/%u refused %u (first %05x=%08x) retries %u scratch %08x zap %s\n",
          r.hw.hw.step, r.hw.stop, r.cp_status[0], r.cp_status[1], r.cp_status[2], r.cp_status[3], r.cp_status[4], gGrCp.next, AGZ_CP_STORES, gGrCp.refused,
          gGrCp.first_refused_offset, gGrCp.first_refused_value, gGrCp.retries, r.scratch,
          r.failed_step && r.failed_step < AGZ_SECURE ? "not reached" : r.scratch == AG5G_SCRATCH_VALUE ? "survived" : "LOST");
}
// ---- gr2 (boot 1): the driver's capture, the healthy sample, the slow jobs and the killed count: hooks, rows, verdicts (AmethystGpuCapture.h) ----
#ifdef AMETHYST_HAVE_GR2
extern "C" bool native_adreno_hang_capture(NacCapture *) __attribute__((weak));
extern "C" bool native_adreno_slow_look(void) __attribute__((weak));
#ifdef AMETHYST_HAVE_FLT
extern "C" int native_adreno_fault_part(const NafRegs *, NafRecord *, uint32_t, uint32_t) __attribute__((weak));
extern "C" int native_adreno_fault_regs(NacCapture *, uint32_t) __attribute__((weak));
extern "C" int amethyst_boot_log_fault(uint32_t, const void *, uint32_t) __attribute__((weak));
#endif
extern "C" volatile uint32_t native_adreno_hang_fence __attribute__((weak));
extern "C" bool native_adreno_healthy_look(uint32_t) __attribute__((weak));
extern "C" bool native_adreno_job_counts(uint32_t[4]) __attribute__((weak));
extern "C" bool native_adreno_process_jobs(uint32_t, char[20], uint32_t *, uint32_t *) __attribute__((weak));
extern "C" unsigned amethyst_free_mib(void) __attribute__((weak));   // AmethystGpuLive.cpp
extern "C" {extern volatile uint32_t native_adreno_reset_every __attribute__((weak)), native_adreno_resets[3] __attribute__((weak));}   // gr2c
NacCapture gG2Capture;   // 17 KB: not on a stack
uint32_t gG2Hangs, gG2Captures, gG2Unread, gG2ApertureBad, gG2SlowShown, gG2SampleShown;
agc2_guard gG2Guard;     // selector writes only between g2Before and g2After
uint64_t gG2LookMs;
uint32_t gG2LookFrom, gG2SampleTries;
bool gG2Open;            // the power gate's last answer; a batch that began while it was closed reads nothing
bool g2Va(uint32_t reg, uintptr_t *va) {
    if (!gG4dVa[AG4D_WIN_GPU] || reg * 4u > kG4dBytes[AG4D_WIN_GPU] - 4u) return false;
    *va = gG4dVa[AG4D_WIN_GPU] + reg * 4u;
    return true;
}
bool g2Gate(bool write, uint32_t reg, uint32_t value) {
    if (gGrDown || gG7fClosed || !gG7jDiagReads) return gG2Open = false;
    if (agc2_gate_at(write, reg, value)) gG2Open = !g5dGate(nullptr);
    return gG2Open;
}
int g2Read(uint32_t reg, uint32_t *value) {
    uintptr_t va = 0;
    if (!agc2_read_ok(reg) || !g2Va(reg, &va) || !g2Gate(false, reg, 0)) return 1;
    *value = AG_MMIO_READ32(va);
    agc2_note_read(&gG2Guard, reg, *value);
    return 0;
}
int g2Write(uint32_t reg, uint32_t value) {
    uintptr_t va = 0;
    if (!agc2_write_ok(&gG2Guard, reg, value) || !g2Va(reg, &va) || !g2Gate(true, reg, value)) return 1;
    ++gG2Guard.writes;
    AG_MMIO_WRITE32(va, value);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
// gr2b: how the driver reads a buffer the kernel has no mapping of (its command words, a wait's value in RAM). Only XNU's own RAM: on this phone
// 8bf87c000 + 200000000. Until gr2 only the other board's start-up set the driver's hook (GpuPowerProbe.cpp ucStart, never run here).
extern "C" unsigned int ml_phys_read_word(vm_offset_t);
int g2DramRead32(uint64_t physical, uint32_t *value) {
    if (!value || (physical & 3u) || physical < gPhysBase || physical - gPhysBase >= gPhysSize) return 1;
    *value = ml_phys_read_word(static_cast<vm_offset_t>(physical));
    return 0;
}
// ---- gr2b: the time split and the GPU's last seconds (AmethystGpuSplit.h): about 90 looks a second, memory only, never waiting for the driver's lock ----
extern "C" volatile uint64_t native_adreno_recent[16][3];
extern "C" volatile uint32_t native_adreno_recent_count;
extern "C" struct NativeAdrenoTurn native_adreno_turn;
extern "C" {extern volatile uint32_t native_adreno_close_ms[4] __attribute__((weak));
extern volatile uint32_t native_gop_overdue_rows __attribute__((weak));
extern volatile uint64_t native_legacy_copy_n __attribute__((weak)), native_legacy_copy_sum __attribute__((weak));
extern volatile uint64_t native_gop_gpu_completions __attribute__((weak));
extern volatile int amethyst_touch_3_state __attribute__((weak));
extern volatile uint32_t amethyst_touch_polls __attribute__((weak)), amethyst_touch_frames __attribute__((weak)), amethyst_touch_presses __attribute__((weak)), amethyst_touch_hid_published __attribute__((weak));}
agw_split gG2Split;
uint32_t gG2LateSeen;
void g2SplitTick() {
    if (gGrDown || !&native_adreno_fences) return;
    agw_look k = {};
    k.known = native_adreno_fences(&k.submitted, &k.retired);
    const uint32_t count = native_adreno_recent_count;
    for (uint32_t i = count < 16u ? 0u : count - 16u; i < count; ++i) {k.job[k.n].fence = static_cast<uint32_t>(native_adreno_recent[i & 15u][0]); k.job[k.n++].tag = native_adreno_recent[i & 15u][1];}
    const uint64_t now = grNow() / 1000u;
    for (unsigned i = 0; i < NAT_WAITERS; ++i) {
        const NativeAdrenoWaiter &w = native_adreno_turn.w[i];
        if (w.vm && now - w.seen_us / 1000u < NAT_LAPSE_US / 1000u) k.waiter[k.waiters++] = w.tag;
    }
    agw_add(&gG2Split, &k, nat_tag("com.apple.WebKit"), now);
}
void g2LateRow() {   // from the same thread, so nothing changes the list meanwhile
    const uint32_t late = &native_gop_overdue_rows ? native_gop_overdue_rows : 0;
    if (late == gG2LateSeen) return;
    gG2LateSeen = late;
    char runs[360]; unsigned cut = 0;
    const uint64_t now = grNow() / 1000u;
    (void)agw_history(&gG2Split, now, runs, sizeof runs, &cut);
    IOLog("AMETHYST GPU-GR: [gr2b] late frame %u at uptime %llu ms, who had the GPU in the last %u ms, ms(jobs ended):%s%s\n", late, static_cast<unsigned long long>(now), AGW_BACK_MS, runs, cut ? " (cut)" : "");
    if (&native_adreno_close_ms && native_adreno_close_ms[0])
        IOLog("AMETHYST GPU-GR: [gr2b] late frame %u: the last closing app held the driver %u ms, until uptime %u ms\n", late, native_adreno_close_ms[1], native_adreno_close_ms[2]);
}
void g2SplitThread(void *, wait_result_t) {
    for (unsigned n = 0;; ++n) {
        IOSleep(9u + n * 3u % 5u);   // 9-13 ms: never in step with a 60 Hz screen
        g2SplitTick();
        g2LateRow();
    }
}
void g2SplitRow(unsigned t) {   // every 10 s in which WebKit used or wanted the GPU; read while the other thread counts: off by a look at most
    static uint64_t copies, ticks, shown;
    const uint64_t n = &native_legacy_copy_n ? native_legacy_copy_n : 0, sum = &native_legacy_copy_sum ? native_legacy_copy_sum : 0, done = &native_gop_gpu_completions ? native_gop_gpu_completions : 0;
    const agw_split s = gG2Split;
    if (s.part[AGW_GPU] + s.part[AGW_WAIT]) {
        uint64_t ns = 0;
        absolutetime_to_nanoseconds(sum - ticks, &ns);
        IOLog("AMETHYST GPU-GR: [gr2b] t=%u s WebKit's time: GPU %u%%, waiting %u%%, its CPU side or idle %u%%, not known %u%% (%u looks); GPU: other apps %u%%, nobody %u%%; screen copies: "
              "by CPU %llu in %llu ms, by GPU %llu\n", t, agw_pct(s.part[AGW_GPU], s.samples), agw_pct(s.part[AGW_WAIT], s.samples), agw_pct(s.part[AGW_CPU], s.samples),
              agw_pct(s.part[AGW_UNKNOWN], s.samples), s.samples, agw_pct(s.others, s.samples), agw_pct(s.idle, s.samples), static_cast<unsigned long long>(n - copies),
              static_cast<unsigned long long>(ns / 1000000u), static_cast<unsigned long long>(done - shown));
    }
    copies = n; ticks = sum; shown = done;
    agw_window(&gG2Split);
}
void g2TouchRow(unsigned t) {   // once a minute: is the touch worker alive
    static uint32_t last[4];
    if (!&amethyst_touch_polls) {IOLog("AMETHYST GPU-GR: [gr2b] t=%u s touch: no counters in this image\n", t); return;}
    const uint32_t now[4] = {amethyst_touch_polls, &amethyst_touch_frames ? amethyst_touch_frames : 0, &amethyst_touch_presses ? amethyst_touch_presses : 0,
                             &amethyst_touch_hid_published ? amethyst_touch_hid_published : 0};
    IOLog("AMETHYST GPU-GR: [gr2b] t=%u s touch %s: state %d, looks +%u, frames +%u, presses +%u, reports to iOS +%u\n", t, now[0] != last[0] ? "ALIVE" : "NOT RUNNING",
          &amethyst_touch_3_state ? amethyst_touch_3_state : 0, now[0] - last[0], now[1] - last[1], now[2] - last[2], now[3] - last[3]);
    for (unsigned i = 0; i < 4; ++i) last[i] = now[i];
}
bool gG2Fault;   // gr2f-log: bit 37
void g2Arm() {   // as the hold starts, on or off
    uint32_t lc = 0;
    if (!PE_parse_boot_argn("amethyst-webkit-lc", &lc, sizeof lc)) lc = 0;
    gG2Lc = lc & AMS_ALL;
    gG7iLastCompleted = g2Ended(gSubmit7.stats());
    if (agc2_watch(lc)) {
        native_adreno_capture_io = {g2Read, g2Write};
        if (lc & AMS_CAPTURE) native_adreno_dram_read32 = g2DramRead32;
        __atomic_store_n(&native_adreno_watch, agc2_watch(lc), __ATOMIC_RELEASE);
    }
    IOLog("AMETHYST GPU-GR: [boot1] switches: f0 %d, f0-816 %d, killed count %d, capture %d, retirement %d, new hang rule (log only) %d\n", !!(lc & AMS_F0), !!(lc & AMS_816),
          !!(lc & AMS_KILLED), !!(lc & AMS_CAPTURE), !!(lc & AMS_RETIRE), !!(lc & AMS_SHADOW));
    if (&native_adreno_reset_every) native_adreno_reset_every = lc & AMS_RESET ? 1u : 0u;   // gr2c: from the first job of the hold on
    IOLog("AMETHYST GPU-GR: [gr2c] switches: reset before every job %d%s\n", !!(lc & AMS_RESET), &native_adreno_reset_every ? "" : " (NOT IN THIS DRIVER)");
    IOLog("AMETHYST GPU-GR: [gr2b] switches: 8 channels %d, presenter rule %d; buffer reader %s\n", !!(lc & AMS_TILE8), !!(lc & AMS_PRESENT), native_adreno_dram_read32 ? "set" : "NOT SET");
#ifdef AMETHYST_HAVE_FLT
    {   // gr2f-log
        uint64_t wide = 0;
        gG2Fault = PE_parse_boot_argn("amethyst-webkit-lc", &wide, sizeof wide) && (wide & AMS_FAULT);
        IOLog("AMETHYST GPU-GR: [flt] switch: record of a GPU memory fault %d%s\n", gG2Fault, native_adreno_fault_part ? "" : " (NOT IN THIS DRIVER)");
    }
#endif
    if (lc & AMS_CAPTURE) {
        thread_t thread = nullptr;
        if (kernel_thread_start(g2SplitThread, &gG2Split, &thread) == KERN_SUCCESS) thread_deallocate(thread);
        else IOLog("AMETHYST GPU-GR: [gr2b] no thread: no time split, no late-frame rows\n");
    }
}
// Every look: a row on storage BEFORE the first selector write, and one after the last. A phone that dies between them died in our look.
void g2Before(const char *what, uint32_t fence, unsigned t) {
    IOLog("AMETHYST GPU-GR: [gr2w] t=%u s BEFORE selector writes (81c, 8f8): %s, fence %u\n", t, what, fence);
    grFlushRow();
    gG2Guard = {};
    gG2Guard.open = 1;
    gG2LookFrom = static_cast<uint32_t>(grNow());
}
void g2After(const char *what, bool looked, uint32_t left, unsigned t) {
    const uint32_t us = static_cast<uint32_t>(grNow()) - gG2LookFrom;
    gG2Guard.open = 0;
    IOLog("AMETHYST GPU-GR: [gr2w] t=%u s AFTER: %s, %s, %u writes, old value %08x %s, %u us\n", t, what, looked ? "looked" : "not needed any more", gG2Guard.writes, gG2Guard.aperture_old,
          !gG2Guard.writes ? "untouched" : left ? "NOT PUT BACK, code -876" : "put back", us);
    grFlushRow();
}
#ifdef AMETHYST_HAVE_FLT
// gr2f-log (bit 37): once, at a GPU memory fault, before the service closes. In normal running it costs one register read more per 100 ms, no lock.
// The first record (raw registers) goes to its own block of the log before anything else: no allocation, no lock waited for. Then the details in
// steps, each in its own block before the next begins.
bool gG2FaultHave;
NafRegs gG2FaultRegs;
NafRecord gG2FaultRecord;   // 230 KB: not on a stack
uint32_t gG2FaultCaptured, gG2FaultWords[AGF_ROOM];
int gG2FaultRc, gG2FaultStore[AGF_S_END + 1];
void g2FaultSave(uint32_t step, uint32_t words) {   // a busy storage: tried again for 0.1 s, then with the next step; the block stays in memory
    if (!words || !amethyst_boot_log_fault) return;
    int rc = amethyst_boot_log_fault(step, gG2FaultWords, 4u * words);
    for (unsigned i = 0; rc == -2 && i < 100; ++i) {IOSleep(1); rc = amethyst_boot_log_fault(step, nullptr, 0);}
    gG2FaultStore[step] = rc;
}
void g2FaultFirst(unsigned t) {
    if (!gG2Fault || gG2FaultHave) return;
    gG2FaultHave = true;
    NafRegs &r = gG2FaultRegs;
    uint32_t again[2] = {};
    const struct {unsigned window; uint32_t off, *to;} all[] = {{AG5F_WIN_SMMU, 0x20058, &r.fsr}, {AG5F_WIN_SMMU, 0x20060, &r.far_lo}, {AG5F_WIN_SMMU, 0x20064, &r.far_hi},
        {AG5F_WIN_SMMU, 0x20068, &r.fsynr0}, {AG5F_WIN_SMMU, 0x2006c, &r.fsynr1}, {AG5F_WIN_SMMU, 0x20020, &r.ttbr_lo}, {AG5F_WIN_SMMU, 0x20024, &r.ttbr_hi},
        {AG5F_WIN_SMMU, 0x20034, &r.contextidr}, {AG5F_WIN_SMMU, 0x01400, &r.sid}, {AG5F_WIN_GPU, 0x0e11u * 4u, &r.client}, {AG5F_WIN_SMMU, 0x20060, &again[0]}, {AG5F_WIN_SMMU, 0x20064, &again[1]}};
    for (unsigned i = 0; i < 12; ++i) if (g5eRead(all[i].window, all[i].off, all[i].to)) r.bad |= 1u << i;
    r.sid &= 0xffffu;
    g2FaultSave(AGF_S_REGS, agf_step_regs(&r, again, t, gG2FaultWords));
    __atomic_store_n(&amethyst_gpu_fault_seen, 1u, __ATOMIC_RELEASE);   // the screen shows -804 from now on
}
bool g2FaultSeen(unsigned t) {
    uint32_t fsr = 0;
    if (!gG2Fault || g5eRead(AG5F_WIN_SMMU, 0x20058, &fsr) || !(fsr & AG5F_FSR_FAULTS)) return false;
    g2FaultFirst(t);
    return true;
}
void g2Fault(unsigned t) {
    if (!gG2Fault) return;
    g2FaultFirst(t);   // when the once-a-second check saw it first
    agf_regs_row(&gG2FaultRegs, t);
    IOLog("AMETHYST GPU-GR: [flt] t=%u s: first record in its own block: %d (0 = on storage)\n", t, amethyst_boot_log_fault ? gG2FaultStore[AGF_S_REGS] : -1);
    grFlushRow();
    NafRecord &o = gG2FaultRecord;
    for (uint32_t part = NAF_WHO; part < NAF_PARTS && !gG2FaultRc; ++part) {
        gG2FaultRc = native_adreno_fault_part ? native_adreno_fault_part(&gG2FaultRegs, &o, part, 1000) : 1;
        if (gG2FaultRc) break;
        if (part == NAF_WHO) g2FaultSave(AGF_S_WHO, agf_step(&o, AGF_S_WHO, 0, gG2FaultWords));
        else if (part == NAF_JOB) for (uint32_t s = AGF_S_HITS; s < AGF_S_BUFFERS; ++s) g2FaultSave(s, agf_step(&o, s, 0, gG2FaultWords));
        else g2FaultSave(AGF_S_BUFFERS, agf_step(&o, AGF_S_BUFFERS, 0, gG2FaultWords));
    }
    g2FaultSave(AGF_S_END, agf_step(&o, AGF_S_END, gG2FaultRc, gG2FaultWords));
    int bad = 0;
    for (int rc : gG2FaultStore) if (rc) bad = rc;
    if (!gG2FaultRc) agf_rows(&o);
    agf_end_row(&o, t, gG2FaultRc);
    IOLog("AMETHYST GPU-GR: [flt] t=%u s: steps in their own blocks: %s (%d)\n", t, bad ? "NOT ALL" : "all", bad);
    grFlushRow();
    if (!(gG2Lc & AMS_CAPTURE) || !native_adreno_fault_regs) return;   // last: it sets selectors
    g2Before("GPU memory fault", 0, t);
    gG2FaultCaptured = !native_adreno_fault_regs(&gG2Capture, 1000);
    g2After("GPU memory fault", gG2FaultCaptured, gG2FaultCaptured && (gG2Capture.regs[0].left || gG2Capture.regs[1].left), t);
    grFlushRow();
}
#else
bool g2FaultSeen(unsigned) {return false;}
void g2FaultFirst(unsigned) {}
void g2Fault(unsigned) {}
void g2FaultRows(unsigned) {}
#endif
bool g2Capture(unsigned t) {   // no log inside the driver's call: its lock
    if (!(gG2Lc & AMS_CAPTURE) || !native_adreno_hang_capture) return false;
    g2Before("hang capture", &native_adreno_hang_fence ? native_adreno_hang_fence + 1u : 0u, t);
    const bool ok = native_adreno_hang_capture(&gG2Capture);
    g2After("hang capture", ok, ok && (gG2Capture.regs[0].left || gG2Capture.regs[1].left), t);
    return ok;
}
void g2Poll(unsigned t) {   // the hold's thread, every 100 ms, right after the recovery's own poll
    if (!gG2Lc || gGrDown) return;
    NacWatch &w = native_adreno_watched;
    const uint64_t ms = grNow() / 1000u;
    if (native_adreno_slow_look && agc2_look_due(gG2Lc, agc2_sample_over(gG2Lc, t, gG2SampleTries, w.sample.done), w.look_fence, ms, gG2LookMs, w.looks)) {
        const uint32_t left = w.left;
        g2Before("slow job", w.look_fence, t);
        const bool looked = native_adreno_slow_look();
        g2After("slow job", looked, w.left != left, t);
        if (w.left != left) ++gG2ApertureBad;
        gG2LookMs = grNow() / 1000u;
    } else if (native_adreno_healthy_look && agc2_sample_due(gG2Lc, t, gG2SampleTries, w.sample.done)) {
        if (!gG2SampleTries) g2Before("the one healthy sample, at the next job that begins", 0, t);
        ++gG2SampleTries;
        gG2Guard = {};   // a slow job's look may have come between
        gG2Guard.open = 1;
        gG2LookFrom = static_cast<uint32_t>(grNow());
        const bool looked = native_adreno_healthy_look(50);
        gG2Guard.open = 0;
        if (looked || gG2SampleTries >= AGC2_SAMPLE_TRIES) g2After("the one healthy sample", looked, w.sample.left, t);
    }
}
void g2CaptureRows(unsigned t) {
    const ag7d_state &s = amethyst_gpu_g7d;
    const agc2_board b = {t, gAgLevel->khz, {s.last[0], s.last[1]}, amethyst_free_mib ? amethyst_free_mib() : 0u};
    agc2_capture_rows(&gG2Capture, &b, gG2Capture.vm, gG2Capture.sent_ms);
    gG2ApertureBad += gG2Capture.regs[0].left + gG2Capture.regs[1].left;
    gG2Unread += agc2_unread(&gG2Capture);
}
#ifdef AMETHYST_HAVE_FLT
void g2FaultRows(unsigned t) {   // after the close, from memory: the long part
    if (!gG2Fault) return;
    if (gG2FaultCaptured) g2CaptureRows(t);
    grFlushRow();
    if (gG2FaultRc) return;
    for (uint32_t at = 0; agf_word_rows(&gG2FaultRecord, &at, 64);) grFlushRow();
    grFlushRow();
}
#endif
void g2Rows(unsigned t) {   // once a second: memory reads only; the counts take the driver's lock, once a minute
    if (!gG2Lc) return;
    const NacWatch &w = native_adreno_watched;
    agc2_slow_rows(&w, &gG2SlowShown);
    if (w.sample.done && !gG2SampleShown) {gG2SampleShown = 1; agc2_sample_row(&w.sample, t);}
    if ((gG2Lc & AMS_CAPTURE) && !(t % AGW_ROW_S)) g2SplitRow(t);
    if (t % 60u) return;
    if (&native_adreno_resets) {   // gr2c: one minute's jobs; "added" = only because of the switch
        static uint32_t last[3];
        const uint32_t n[3] = {native_adreno_resets[0], native_adreno_resets[1], native_adreno_resets[2]};
        IOLog("AMETHYST GPU-GR: [gr2c] t=%u s reset before every job %s: jobs +%u, begun with a reset +%u, added by the switch +%u\n", t, native_adreno_reset_every ? "on" : "off", n[0] - last[0],
              n[1] - last[1], n[2] - last[2]);
        for (unsigned i = 0; i < 3; ++i) last[i] = n[i];
    }
    if (gG2Lc & AMS_CAPTURE) {
        g2TouchRow(t);
        if (!w.sample.done && t > AGC2_SAMPLE_AT) agc2_sample_row(&w.sample, t);
        IOLog("AMETHYST GPU-GR: [gr2] t=%u s hangs recovered %u captured %u; buffer events %u; verdict %d\n", t, gG2Hangs, gG2Captures, native_adreno_life.count,
              agc2_capture_verdict(gG2Lc, gG2Hangs, gG2Captures, gG2ApertureBad, gG2Unread, &w.sample));
    }
    if (gG2Lc & AMS_SHADOW)
        IOLog("AMETHYST GPU-GR: [gr2s] t=%u s slow jobs %u, called hung by the new rule but finished %u; verdict %d\n", t, w.slow_count, w.wrong, agc2_shadow_verdict(gG2Lc, &w));
    uint32_t c[4] = {};
    if ((gG2Lc & AMS_KILLED) && !gGrDown && native_adreno_job_counts && native_adreno_job_counts(c))
        IOLog("AMETHYST GPU-GR: [gr2k] t=%u s jobs sent %u = finished %u + killed %u + running %u: verdict %d\n", t, c[0], c[1], c[2], c[3], agc2_killed_verdict(gG2Lc, c));
    if (!(t % 300u) && native_adreno_process_jobs) {
        char name[20]; uint32_t pid = 0, jobs = 0;
        for (uint32_t i = 0; i < 128 && native_adreno_process_jobs(i, name, &pid, &jobs); ++i)
            if (jobs) IOLog("AMETHYST GPU-GR: [gr2] t=%u s jobs of %s (pid %u): %u\n", t, name, pid, jobs);
    }
}
#else
void g2Arm() {IOLog("AMETHYST GPU-GR: [boot1] this driver has no gr2 parts\n");}
void g2Rows(unsigned) {}
void g2Poll(unsigned) {}
bool g2FaultSeen(unsigned) {return false;}
void g2FaultFirst(unsigned) {}
void g2Fault(unsigned) {}
void g2FaultRows(unsigned) {}
#endif
// One reset: planned (the GPU idle) or of a hung GPU. Returns 0, -850 (planned: not idle within 500 ms, nothing touched), 1 (hung: the job
// finished by itself, nothing touched) or the failed step's code. The driver holds its lock from the idle check to the end of our own job.
bool gGrOther;   // gr2b: the last recovery worked and the stuck job was not the display's own
int grReset(bool hung, unsigned t) {
    gr_state &r = gGr;
    r = {};
    r.ran = 1;
    gGrHung = hung;
    const uint32_t runs = native_adreno_alive[0], passes = native_adreno_alive[1], bans = native_adreno_bans[0], spared = native_adreno_bans[1];
    char owner[20] = {};
    gGrOther = false;
    IOLog("AMETHYST GPU-GR: [gr] t=%u s %s: %srelease, slumber, CX off/on, SMMU, GMU, GPU bank, hw_init, CP, secure exit, GMEM, table, our own job\n", t,
          hung ? "hang recovery" : "planned reset", hung ? "bus halt, " : "idle wait, ");
    grFlushRow();   // what is known so far, before the reset
    grFreeze(true);
#ifdef AMETHYST_HAVE_GR2
    const bool captured = hung && g2Capture(t);   // before the recovery touches the job or the fault record
    if (captured) {++gG2Captures; g2CaptureRows(t); grFlushRow();}
#endif
    r.t0 = grNow();
    const IOReturn st = hung ? native_adreno_hang_restart(grRestart, nullptr, r.out, owner) : native_adreno_planned_restart(grRestart, nullptr, AGZ_IDLE_MS, r.out);
    r.total_us = grNow() - r.t0;
    gGrActive = false;
    const bool alive_ran = native_adreno_alive[0] != runs, alive = native_adreno_alive[1] != passes;
    int rc = r.rc;
    if (!rc && st) rc = !hung && st == kIOReturnBusy ? -850 : hung && st == kIOReturnAborted ? 1 : alive_ran && !alive ? -867 : -860;
    if (!rc && !alive) rc = -867;
    if (rc < 0 && rc != -850) {gGrDown = true; if (&native_adreno_sink) native_adreno_sink = 1;}
    else grFreeze(false);   // the GPU is back (or was never touched): frames are presented again
    if (rc == -850) {IOLog("AMETHYST GPU-GR: [gr] the GPU was not idle for %u ms (completed fence %u): nothing touched, rc -850\n", r.out[0], r.out[1]); return rc;}
    if (rc == 1) {IOLog("AMETHYST GPU-GR: [gr] the stuck job finished by itself: nothing touched\n"); return rc;}
#ifdef AMETHYST_HAVE_GR2
    if (hung && (gG2Lc & AMS_CAPTURE)) {
        ++gG2Hangs;
        if (!captured) IOLog("AMETHYST GPU-GR: [gr2] NO CAPTURE of this hang, code -874\n");
    }
#endif
    if (!r.rc) grRow(AGZ_TABLE, rc == -860 ? rc : 0);
    if (rc == -860) r.failed_step = AGZ_TABLE;
    grDetailRows();
    if (alive_ran) {
        const volatile uint32_t *a = native_adreno_alive;
        IOLog("AMETHYST GPU-GR: [gr] our own job rc %d: value %08x wrote %08x copied %08x fence %08x in %u us\n", alive ? 0 : -867, a[2], a[3], a[4], a[5], a[6]);
    }
    IOLog("AMETHYST GPU-GR: [gr] reset %s rc %d total %llu.%03llu ms (budget 2000 ms)\n", rc ? "FAILED" : "done", rc, r.total_us / 1000ull, r.total_us % 1000ull);
    if (hung) {
        const bool banned = native_adreno_bans[0] != bans;
        gGrOther = !rc && owner[0] && strncmp(owner, "backboardd", 10);
        if (banned) strlcpy(gGrBanned, owner, sizeof gGrBanned);
        IOLog("AMETHYST GPU-GR: [gr] blamed %.19s for fence %u (%s), %s; jobs of others run again %u; fsr %08x\n", owner[0] ? owner : "nobody", r.out[0],
              r.out[3] ? "the injected one" : "not injected", banned ? "its device is lost" : native_adreno_bans[1] != spared ? "NOT banned (system process or unknown)" : "nobody banned", r.out[1], r.out[2]);
    }
    if (!rc) (void)g5eRead(AG5F_WIN_SMMU, 0x00048, &amethyst_gpu_g7d.gfsr_before);   // the watcher's baseline after the bank was programmed again
    grFlushRow();
    return rc;
}
void grVerdictRow(unsigned t) {
    const agy &m = gGrPlan;
    const int v = agy_verdict(&m);
    if (v != 1) gGrSoft = v;
    IOLog("AMETHYST GPU-GR: [gr] GR-1b verdict %d at t=%u s: resets %u, hangs recovered %u, iOS frames ok %u not judged %u; injected hang %s; "
          "failures +%llu errors +%llu exits +%llu lost %u busy-instead-of-error %u\n", v, t, m.resets, m.recoveries, m.frames_ok, m.frames_none,
          m.injected_done ? "recovered" : agy_skip_text[m.skip], (unsigned long long)(gGrIn.failures - m.base.failures), (unsigned long long)(gGrIn.errors - m.base.errors),
          (unsigned long long)(gGrIn.exits - m.base.exits), gGrIn.devlost, native_adreno_bans[2]);
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    snprintf(line1, sizeof line1, "GR1B %s", v == 1 ? "PASS" : v == -848 ? "NOT JUDGED" : "FAIL");
    snprintf(line2, sizeof line2, "CODE %d", v);
    g5dShow(line1, line2);
    grFlushRow();
}
void grArm() {   // at the start of the hold, all three weak parts present
    if (!native_adreno_planned_restart || !native_adreno_hang_restart || !native_adreno_injection || !&native_adreno_recovery_on || !&native_adreno_recovery ||
        !&native_adreno_alive || !&native_adreno_bans || !&native_gop_gpu_offers || !&native_gop_gpu_last_done || !&native_gop_gpu_counted_failures || !native_gop_gpu_window) {
        gGrBits = 0;
        IOLog("AMETHYST GPU-GR: [gr] off: the driver's recovery or the presenter's counters are absent\n");
        return;
    }
    native_adreno_recovery_on = 1;
    gGrHoldFrom = grNow();
    gGrIn = grSample();
    agy_init(&gGrPlan, (gGrBits & AGZ_BIT_INJECT) != 0, &gGrIn);
    gGrPlan.watch = (gGrBits & AGZ_BIT_PLANNED) == 0u;
    if (gGrPlan.watch) {
        IOLog("AMETHYST GPU-GR: [gr] armed: hang recovery on, watch only: no planned reset, no injected hang\n");
        return;
    }
    IOLog("AMETHYST GPU-GR: [gr] armed: hang recovery on; a planned reset at t=%u s of the hold, an iOS frame within %u s, the injected hang %s\n", AGZ_AT_S, AGY_FRAME_MS / 1000u,
          gGrBits & AGZ_BIT_INJECT ? "60 s after that frame, in WebKit's next GPU work" : "OFF");
}
void grPoll() {
    static bool window;
    agy &m = gGrPlan;
    const agy_in in = gGrIn = grSample();
    const unsigned t = static_cast<unsigned>(in.ms / 1000u), state = m.state, none = m.frames_none;
    const int act = agy_step(&m, &in);
    if (state == AGY_FRAME && m.state != AGY_FRAME && m.state != AGY_STOPPED)
        IOLog("AMETHYST GPU-GR: [gr] step 14 frames   %s at t=%u s (frames sent since %llu, refused in the boot %llu)\n", m.frames_none != none ? "NOT JUDGED: no iOS frame in 60 s" : "rc 0: a new iOS frame finished", t,
              (unsigned long long)(in.offers - m.offers0), (unsigned long long)(&native_gop_gpu_refused ? native_gop_gpu_refused : 0));
    if (state == AGY_FRAME && m.state != AGY_FRAME && m.frames_none != none && m.skip == AGY_SKIP_FRAME && !m.recoveries)
        IOLog("AMETHYST GPU-GR: [gr] injected hang skipped: %s\n", agy_skip_text[m.skip]);
    if (state == AGY_ARMED && m.state == AGY_HUNG) {   // the picture stays, the presenter's trouble from here is the hang's
        grFreeze(true); native_gop_gpu_window(1, 0); window = true;
        IOLog("AMETHYST GPU-GR: [gr] t=%u s hang injected into WebKit's GPU work, fence %u\n", t, gGrInjectedFence);
    }
    switch (act) {
    case AGY_DO_RESET: {
        const int rc = grReset(false, t);
        gGrIn = grSample();
        (void)agy_reset_result(&m, &gGrIn, rc, gGr.total_us);
        if (m.skip && !m.recoveries) IOLog("AMETHYST GPU-GR: [gr] injected hang skipped: %s\n", agy_skip_text[m.skip]);
        break;
    }
    case AGY_DO_ARM: {
        const int s = native_adreno_injection(1, nullptr);
        IOLog("AMETHYST GPU-GR: [gr] t=%u s injection %s: WebKit's next GPU work within %u s\n", t, s == NAH_ARMED ? "armed" : "REFUSED", AGY_ARM_MS / 1000u);
        agy_armed(&m, &in, s == NAH_ARMED);
        grFlushRow();
        break;
    }
    case AGY_DO_DISARM: {
        const int s = native_adreno_injection(0, &gGrInjectedFence);
        agy_disarmed(&m, &in, s == NAH_INJECTED);
        if (s == NAH_INJECTED) {grFreeze(true); native_gop_gpu_window(1, 0); window = true;}
        else IOLog("AMETHYST GPU-GR: [gr] injected hang skipped: %s, code -846\n", agy_skip_text[m.skip]);
        break;
    }
    case AGY_DO_RELEASE:
        IOLog("AMETHYST GPU-GR: [gr] t=%u s the hang was not detected in %u s: the CPU ended it (rc %d), code -841\n", t, AGY_DETECT_MS / 1000u, native_adreno_injection(2, nullptr));
        grFreeze(false);
        break;
    case AGY_DO_RECOVER: {
        if (!in.injected) (void)native_adreno_injection(0, nullptr);   // a real hang: nothing is injected any more
        if (!window) {native_gop_gpu_window(1, 0); window = true;}
        IOLog("AMETHYST GPU-GR: [gr] t=%u s hang detected (%s), hang %u of the boot\n", t, in.injected ? "the injected one" : "a real one", in.hangs);
        const int rc = grReset(true, t);
        native_gop_gpu_window(0, rc < 0 ? 1 : gGrOther ? 2 : 0); window = false;   // gr2b: 2 = recovered, another app's job (NGS_WINDOW_OTHER)
        gGrIn = grSample();
        (void)agy_recovered(&m, &gGrIn, rc < 0 ? rc : 0, rc == 1, gGr.out[3] && nah_target(gGrBanned), gGr.total_us);
        if (!m.injected_done && m.skip == AGY_SKIP_HANG) IOLog("AMETHYST GPU-GR: [gr] injected hang skipped: %s\n", agy_skip_text[m.skip]);
        break;
    }
    case AGY_DO_VERDICT:
        (void)native_adreno_injection(0, nullptr); (void)native_adreno_injection(2, nullptr);   // nothing armed or waiting stays behind (the service closed early)
        if (window) grFreeze(false);
        grVerdictRow(t);
        break;
    default: break;
    }
    if (window && m.state != AGY_HUNG) {native_gop_gpu_window(0, m.stop != 0); window = false;}
    if (m.stop && !gGrStop) {
        if (m.stop == -861) IOLog("AMETHYST GPU-GR: [gr] step 14 frames   rc -861: a new iOS frame was sent and not finished in %u ms\n", AGY_FRAME_DONE_MS);
        grStop(amethyst_gpu_g7d.seconds, m.stop);
    }
    if (m.state == AGY_FRAME && gGrPromptAt != t + 1u) {
        if (state != AGY_FRAME) IOLog("AMETHYST GPU-GR: [gr] t=%u s RESET DONE, TAP THE SCREEN (up to %u s)\n", t, AGY_FRAME_MS / 1000u);
        gGrPromptAt = t + 1u;
        g5dShow("RESET DONE", "TAP THE SCREEN");
    }
}

// The live hold (decision 6 of section 5): no end on the phone. Reads only from the probe; the driver keeps serving backboardd meanwhile.
unsigned g7iHold() {
    ag7d_state &s = amethyst_gpu_g7d;
    ag7i_live &l = amethyst_gpu_g7i;
    __atomic_store_n(&amethyst_gpu_read_verdict, 1, __ATOMIC_RELEASE);   // the Home press need not wait
    AGV("AMETHYST GPU-CX: g7f1 live hold: GX stays on at %u kHz until reboot, verdict at %u s, the service closes at %d.%d C\n", gAgLevel->khz, s.hold,
        AG7D_STOP_DECI / 10, AG7D_STOP_DECI % 10);
    unsigned ok = 0, failed = 0;
    g5Flush(ok, failed);
    s.ran = 1;
    if (g5eRead(AG5F_WIN_SMMU, 0x00048, &s.gfsr_before)) g7iClose(AG7I_CLOSED_IO);
    gG7dHolding = true;
    if (gAgLevel->perf != 1)
        IOLog("AMETHYST GPU-CX: g7f2e level %u kHz: at %d.%d C the hold votes 264000 kHz once and keeps serving (closes only if hot again at 264000 kHz)\n",
              gAgLevel->khz, AG7D_STOP_DECI / 10, AG7D_STOP_DECI % 10);
    bool dropped = false;
    agt_state thermal;   // W3 thermal guard (AmethystGpuThermal.h): owns the 70 C rule on a 763 MHz boot
    agt_init(&thermal, gAgLevel->khz);
    if (thermal.on) IOLog("AMETHYST GPU-CX: thermal guard on: at %d.%d C a WARNING and %u kHz, back to %u kHz below %d.%d C; at %d.%d C G7f-2e's rule (264000 kHz once)\n",
                          AGT_HOT_DECI / 10, AGT_HOT_DECI % 10, AGT_LOW_KHZ, AGT_TOP_KHZ, AGT_COOL_DECI / 10, AGT_COOL_DECI % 10, AGT_LIMIT_DECI / 10, AGT_LIMIT_DECI % 10);
    const bool dbg = amethyst_gpu_log_debug != 0;
    if (amethyst_gpu_g7g.registered) {g7gRows(0);}
    g7iRow(0);
    if (amethyst_gpu_g7i_diag) amethyst_gpu_g7i_diag(0, 0);
    gG7iLastCompleted = gSubmit7.stats().completed;
    g2Arm();
    guideStart();   // W5c A6: the digit guide's own thread (bit 4096 only)
    {   // GR-1a: read once (all off: A9); agz_bits says which parts are on
        uint32_t lc = 0;
        if (!PE_parse_boot_argn("amethyst-webkit-lc", &lc, sizeof lc)) lc = 0;
        gGrBits = agz_bits(lc);
        gGrImage = agz_be6_skip(lc);
        if (gGrBits) grArm();
    }
    for (;;) {
        if (gGrBits && !gGrStop) for (unsigned i = 0; i < 10 && !gGrStop; ++i) {IOSleep(100); if (!l.closed || gGrPlan.state > AGY_WAIT) grPoll(); if (!l.closed) {g2Poll(s.seconds); if (g2FaultSeen(s.seconds)) break;}}   // GR-1b; gr2; gr2f-log: a fault is handled now, not up to 1 s later
        else IOSleep(1000);
        ++s.seconds;
#ifdef AMETHYST_HAVE_NPC
        agn_second(s.seconds, l.faults);   // g9a: also after the service closed
#endif
#ifdef AMETHYST_HAVE_NSL
        asl_second(s.seconds);
#endif
#ifdef AMETHYST_HAVE_NAW
        alw_second(s.seconds);
#endif
        if (gGrStop && !gGrRestarted) grCountdown(s.seconds);
        if (gGrStop && !(s.seconds % 10u) && !gGrRestarted) grSinkRow(s.seconds);              // GR-1a2: what the sink answered
        if (gGrRestartAt && !gGrRestarted && s.seconds >= gGrRestartAt) grRestartPhone(s.seconds);
        if (!l.closed) {
            const unsigned e = g5dGate(nullptr);
            if (e) g7iClose(e == AG5E_GX_OFF ? AG7I_CLOSED_GX : e == AG5E_IO ? AG7I_CLOSED_IO : AG7I_CLOSED_FAULT);
            else if (g5eRead(AG5F_WIN_SMMU, 0x20058, &s.fsr) || g5eRead(AG5F_WIN_SMMU, 0x00048, &s.gfsr) || g5eRead(AG5F_WIN_GPU, 0x0048, &s.rbbm) ||
                     g4fSeqRead(nullptr, AG4D_WIN_GMU, AG4F_PWR_CLK_STATUS, &s.gx)) g7iClose(AG7I_CLOSED_IO);
            else if ((s.fsr & AG5F_FSR_FAULTS) || s.gfsr != s.gfsr_before) {
                g2FaultFirst(s.seconds);   // gr2f-log: raw, on storage, before any row
                // G8b-1 (b0): the fault's own record before the service closes: FAR, FSYNR0 and CBFRSYNRA (bits 15:0 = the faulting stream ID).
                uint32_t far_lo = 0, far_hi = 0, fsynr0 = 0, frsynra = 0;
                const int bad = g5eRead(AG5F_WIN_SMMU, 0x20060, &far_lo) | g5eRead(AG5F_WIN_SMMU, 0x20064, &far_hi) | g5eRead(AG5F_WIN_SMMU, 0x20068, &fsynr0) |
                                g5eRead(AG5F_WIN_SMMU, 0x01400, &frsynra);
                IOLog("AMETHYST GPU-CX: g8b fault t=%u s: fsr %08x far %08x%08x fsynr0 %08x cbfrsynra %08x (sid %u)%s\n", s.seconds, s.fsr, far_hi, far_lo,
                      fsynr0, frsynra, frsynra & 0xffffu, bad ? " (a read failed)" : "");
                __atomic_store_n(&amethyst_gpu_fault_seen, 1u, __ATOMIC_RELEASE);   // the screen shows -804 from now on
                g2Fault(s.seconds);
                ++l.faults; g7iClose(AG7I_CLOSED_FAULT);
                g2FaultRows(s.seconds);
            }
        }
        uint32_t raw[AG7D_SENSORS] = {};
        const unsigned heat = g7dTemps(raw) ? static_cast<unsigned>(AG7D_BAD_TEMP) : ag7d_note_temps(&s, raw);
        char a[8], b[8];
        g7dDeci(a, sizeof a, raw[0]); g7dDeci(b, sizeof b, raw[1]);
        {   // gr2c: the 65.0 C row, also after the service closed
            static agt_warn warn;
            int hottest = 0;
            const int w = agt_hottest(raw, AG7D_SENSORS, ag7d_decode, &hottest) ? agt_warn_step(&warn, hottest, s.seconds) : 0;
            if (w == 1) IOLog("AMETHYST GPU-CX: thermal NOTE t=%u s: %d.%d C, 65.0 C reached (time %u in this boot) at %u kHz; the clock drops at %d.%d C\n", s.seconds, hottest / 10, hottest % 10,
                              warn.count, gAgLevel->khz, AGT_HOT_DECI / 10, AGT_HOT_DECI % 10);
            else if (w == 2) IOLog("AMETHYST GPU-CX: thermal NOTE t=%u s: below 63.0 C again after %u s, highest %d.%d C\n", s.seconds, warn.lasted, warn.highest / 10, warn.highest % 10);
        }
        if (!l.closed && heat != AG7D_BAD_TEMP && thermal.on && !thermal.limited) {   // W3 thermal guard
            const unsigned from = gAgLevel->khz;
            int hottest = 0;
            // G8d: once raised, the return from 510 MHz votes the raised entry (763 MHz, bw 7)
            const int act = agt_tick(&thermal, raw, AG7D_SENSORS, ag7d_decode,
                                     [](void *, unsigned level) {return g7eVote(level == AGT_TOP_LEVEL && gG8dRaised ? AG4F_RAISED : level) ? 1 : 0;}, nullptr, &hottest);
            uint64_t up = 0;
            absolutetime_to_nanoseconds(mach_absolute_time(), &up);
            if (act == AGT_DROP) {
                gAgLevel = &ag4f_levels[AGT_LOW_LEVEL];
                IOLog("AMETHYST GPU-CX: thermal WARNING t=%u s uptime %llu ms: %s C %s C (hottest %d.%d C >= %d.%d C) at %u kHz: voted %u kHz, reply in %u us "
                      "(%u polls); back to %u kHz below %d.%d C\n", s.seconds, up / 1000000ull, a, b, hottest / 10, hottest % 10, AGT_HOT_DECI / 10,
                      AGT_HOT_DECI % 10, from, AGT_LOW_KHZ, amethyst_gpu_g7e_drop[4], amethyst_gpu_g7e_drop[3], AGT_TOP_KHZ, AGT_COOL_DECI / 10, AGT_COOL_DECI % 10);
            } else if (act == AGT_RETURN) {
                gAgLevel = gG8dRaised ? &ag4f_raised : &ag4f_levels[AGT_TOP_LEVEL];
                IOLog("AMETHYST GPU-CX: thermal cooled t=%u s uptime %llu ms: %s C %s C (hottest %d.%d C < %d.%d C): voted %u kHz again, reply in %u us; drops %u "
                      "returns %u\n", s.seconds, up / 1000000ull, a, b, hottest / 10, hottest % 10, AGT_COOL_DECI / 10, AGT_COOL_DECI % 10, AGT_TOP_KHZ,
                      amethyst_gpu_g7e_drop[4], thermal.drops, thermal.returns);
            } else if (act == AGT_LIMIT) {
                IOLog("AMETHYST GPU-CX: thermal WARNING t=%u s uptime %llu ms: %s C %s C (hottest %d.%d C >= %d.%d C) at %u kHz: G7f-2e's rule from now on "
                      "(264000 kHz once, the service closes if hot again)\n", s.seconds, up / 1000000ull, a, b, hottest / 10, hottest % 10, AGT_LIMIT_DECI / 10,
                      AGT_LIMIT_DECI % 10, from);
            } else if (act == -AGT_DROP) {
                IOLog("AMETHYST GPU-CX: thermal WARNING t=%u s uptime %llu ms: %s C %s C (hottest %d.%d C) at %u kHz: the %u kHz vote FAILED (status %x, guard "
                      "%u, fw %x): the service closes\n", s.seconds, up / 1000000ull, a, b, hottest / 10, hottest % 10, from, AGT_LOW_KHZ,
                      amethyst_gpu_g7e_drop[2], amethyst_gpu_g7e_drop[6], amethyst_gpu_g7e_drop[5]);
                g7iClose(AG7I_CLOSED_HOT);
            } else if (act == -AGT_RETURN) {
                IOLog("AMETHYST GPU-CX: thermal t=%u s uptime %llu ms: the %u kHz vote FAILED (status %x, guard %u, fw %x): stays at %u kHz for the boot\n",
                      s.seconds, up / 1000000ull, AGT_TOP_KHZ, amethyst_gpu_g7e_drop[2], amethyst_gpu_g7e_drop[6], amethyst_gpu_g7e_drop[5], gAgLevel->khz);
            }
        }
        if (g8dStage() && s.seconds == AG8D_RAISE_AT && gGrImage)   // BE6: never the raise in a GR image
            IOLog("AMETHYST GPU-GR: [gr] t=%u s the g8d raise not voted: GR image (BE6)\n", s.seconds);
        else if (g8dStage() && s.seconds == AG8D_RAISE_AT)   // G8d
            g8dRaise(s.seconds, !l.closed && heat == AG7D_RUNNING && !s.bad_run && thermal.on && !thermal.throttled && !thermal.limited && gAgLevel == &ag4f_levels[AGT_TOP_LEVEL], a, b);
        if (ags_stage_is(gAgStage, "g8d2") && s.seconds == AG8D2_CLIMB_AT && gGrImage)   // BE6: never the climb in a GR image
            IOLog("AMETHYST GPU-GR: [gr] t=%u s the g8d2 climb not voted: GR image (BE6)\n", s.seconds);
        else if (ags_stage_is(gAgStage, "g8d2") && s.seconds == AG8D2_CLIMB_AT)   // G8d boot 2
            g8d2Climb(s.seconds, gG8dRaise == 1 && !l.closed && heat == AG7D_RUNNING && !s.bad_run && thermal.on && !thermal.throttled && !thermal.limited &&
                                 gAgLevel == &ag4f_raised, a, b);
        if (g8dStage() && !(s.seconds % 60u)) {
            char m0[12], m1[12];
            g7eDeci(m0, sizeof m0, s.max[0]); g7eDeci(m1, sizeof m1, s.max[1]);
            IOLog("AMETHYST G8: [g8y] bw t=%u s level %u kHz bw %u raise %u climb %u temps %s C %s C max %s C %s C drops %u returns %u\n", s.seconds, gAgLevel->khz,
                  gAgLevel->bw, gG8dRaise, gG8d2Climb, a, b, m0, m1, thermal.drops, thermal.returns);
            if (&amethyst_lookup_watch_stats && &amethyst_lookup_watch_on && amethyst_lookup_watch_on)
                IOLog("AMETHYST G8: [g8n] t=%u s lookups matched %u logged %u over %u busy %u\n", s.seconds, amethyst_lookup_watch_stats[0],
                      amethyst_lookup_watch_stats[1], amethyst_lookup_watch_stats[2], amethyst_lookup_watch_stats[3]);
        }
        if (!agt_old_rule(&thermal) && heat == AG7D_HOT) {
            // the guard owns 70 C (below its 75 C hand-over): no G7f-2e drop, no close
        } else if (heat == AG7D_HOT && !l.closed && gAgLevel->perf != 1 && !dropped) {   // G7f-2e: down to 264 MHz, keep serving
            dropped = true;
            const unsigned from = gAgLevel->khz;
            if (g7eDrop()) {
                gAgLevel = &ag4f_levels[0];
                IOLog("AMETHYST GPU-CX: g7f2e t=%u s %s C %s C at %u kHz: voted 264000 kHz, reply in %u us (%u polls); the service keeps serving\n",
                      s.seconds, a, b, from, amethyst_gpu_g7e_drop[4], amethyst_gpu_g7e_drop[3]);
            } else {
                IOLog("AMETHYST GPU-CX: g7f2e t=%u s %s C %s C at %u kHz: the 264000 kHz vote failed (status %x, guard %u, fw %x): the service closes\n",
                      s.seconds, a, b, from, amethyst_gpu_g7e_drop[2], amethyst_gpu_g7e_drop[6], amethyst_gpu_g7e_drop[5]);
                g7iClose(AG7I_CLOSED_HOT);
            }
        } else if (heat == AG7D_HOT) g7iClose(AG7I_CLOSED_HOT);
        else if (heat == AG7D_BAD_TEMP) g7iClose(AG7I_CLOSED_IO);
        if (dbg ? !(s.seconds % 10u) : s.seconds == s.hold) {   // G7f-2e: the level and the temperatures under load (W3 diet: at the window end only)
            char m0[12], m1[12];
            g7eDeci(m0, sizeof m0, s.max[0]); g7eDeci(m1, sizeof m1, s.max[1]);
            IOLog("AMETHYST GPU-CX: g7f2e t=%u s level %u kHz temps %s C %s C max %s C %s C\n", s.seconds, gAgLevel->khz, a, b, m0, m1);
        }
        g7f2jWatch(s.seconds);   // G7f-2j: render server / SpringBoard exits
        if (amethyst_gpu_g7f2k_closes) amethyst_gpu_g7f2k_closes(s.seconds);   // G7f-2k: are a closed client's buffers freed
        if (amethyst_gpu_g8_row && !(s.seconds % 60u))   // G8a: every 60 s, only when the presenter is linked; the judge gets the watcher's fault/stuck flags
            amethyst_gpu_g8_row(s.seconds, l.faults + (l.closed == AG7I_CLOSED_FAULT ? 1u : 0u), l.stuck);
        if (amethyst_g8b_status) amethyst_g8b_status(s.seconds);   // G8b-1: checks every 5 s itself
        if (s.seconds == 30u || (dbg && s.seconds == 120u) || s.seconds == 300u) g7f2hRefused(s.seconds);   // W3 diet: 120 s only with logdbg   // G7f-2h: refused openers; G7f-2i: openers, memory
        if (dbg && !(s.seconds % AG7D_LOG_EVERY)) {   // W3 diet: logdbg only
            ++s.rows;
            IOLog("AMETHYST GPU-CX: g7d t=%u s temps %s C %s C raw %08x %08x gx=%08x rbbm=%08x fsr=%08x gfsr=%08x\n", s.seconds, a, b, raw[0], raw[1], s.gx,
                  s.rbbm, s.fsr, s.gfsr);
        }
        g7iTrack();
        g2Rows(s.seconds);
        if (amethyst_gpu_g7i_diag && (dbg ? !(s.seconds % AG7I_DIAG_EVERY) : s.seconds == s.hold)) amethyst_gpu_g7i_diag(s.seconds, s.seconds == s.hold ? 2u : 0u);
        if (s.seconds == s.hold) g7iVerdict();
        else if (dbg && !(s.seconds % AG7G_ROW_EVERY)) {if (amethyst_gpu_g7g.registered) g7gRows(s.seconds); g7iRow(s.seconds);}   // W3 diet: logdbg only
        // G8d boot 2 (section 13.29 B0): no status lines while iOS has the display off (boot 1: the timer stayed on the black screen)
        const bool displayLit = !&native_legacy_display_power_state || native_legacy_display_power_state;
        if (!(s.seconds % AG7D_SCREEN_EVERY) && s.seconds != s.hold && displayLit && !gGrStop && !(gGrBits && gGrPlan.state == AGY_FRAME)) {
            char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
            if (gAgStage[0]) {   // G8a boot 2: the stage's own status (g7f1's code stays in the log)
                int on = 0, verdict = 0; uint64_t cpu = 0;
                const int have = amethyst_stage_status && amethyst_stage_status(&on, &verdict, &cpu);
#ifdef AMETHYST_HAVE_NPC
                const char *const shown = ags_shown(gAgStage, gAgnOn);
#else
                const char *const shown = gAgStage;
#endif
                ags_lines(line1, sizeof line1, line2, sizeof line2, shown, have, on, verdict, cpu, s.seconds, a, b, thermal.throttled);
                unsigned ago = 0;
                const unsigned late = amethyst_stage_late ? amethyst_stage_late(&ago) : 0;
                const bool lateNow = late && s.seconds / AG7D_SCREEN_EVERY % 2u;
                if (lateNow) ags_late_line(line2, sizeof line2, late, s.seconds > ago ? s.seconds - ago : 0u);
#ifdef AMETHYST_HAVE_NPC
                char driver[8];   // g9a: NM or TP, and why it went back
                if (agn_screen(driver)) ags_driver_line(line2, sizeof line2, driver, have, cpu, a, b, thermal.throttled, lateNow ? late : 0u, s.seconds > ago ? s.seconds - ago : 0u);
#endif
            } else {
                if (l.verdict_at) snprintf(line1, sizeof line1, "G7F1 %s CODE %d T+%u", gG7iVerdict == 1 ? "OK" : "FAIL", gG7iVerdict, s.seconds);
                else snprintf(line1, sizeof line1, "G7F1 LIVE T+%u S", s.seconds);
                snprintf(line2, sizeof line2, thermal.throttled ? "GPU %s C %s C HOT" : "GPU %s C %s C", a, b);   // W3: HOT = held at 510 MHz
            }
            g5dShow(line1, line2);
        }
        if (gG7iEnd && gG7iEnd()) break;   // the host test's end; never on the phone
    }
    gG7dHolding = false;
    s.stop = AG7D_DONE;
    return 0;
}

bool gWithContext;   // modes 15 to 19
bool gWithSqe;       // modes 16 to 19
bool gWithHwInit;    // modes 17 to 19
bool gWithCp;        // modes 18, 19
bool gWithZap;       // modes 19 to 21
bool gWithRt;        // modes 20, 21
bool gWithFill;      // modes 21, 22
bool gWithFrame;     // mode 22
unsigned g5aHeld(void *) {
    static const ag4f_io gmu = {nullptr, g4fSeqRead, g4fSeqWrite, g4dBarrier, delayUs, g4fNow, nullptr};
    const ag5a_io io = {nullptr, g5aRead, g5aName, &gmu};
    const unsigned e = ag5a_run(&io, &amethyst_gpu_g5a_survey);
    if (e || !gWithContext) return e;
    const unsigned c = g5bContext();
    if (!c && gWithSqe) g5cLoad();
    if (c || !gWithHwInit) return c;
    const unsigned h = g5dHwInit();
    if (h || !gWithCp) return h;
    const unsigned p = g5eCpStart();
    const unsigned z = !p && gWithZap ? g5fZap() : p;
    if (gAgQuietBringup) gAgLog = gAgLogLevel;   // quiet bring-up ends: G6a onwards at the asked level
    const unsigned a = !z && gWithRt ? g6aRenderTarget() : z;
    const unsigned b = !a && gWithFill ? g6bFill() : a;
    if (b || !gWithFrame) return b;
    if (!gG7dHold) return g6cFrame();
    const unsigned t = g7eTest();   // G7d-2: the client test instead of the visible frame, then the hold
    if (t || ag7e_verdict(&amethyst_gpu_g7e_guard, &amethyst_gpu_g7e) != 1) {gG7fClosed = amethyst_gpu_g7f_publish != nullptr; return t;}
    if (amethyst_gpu_g7f_publish) {   // G7d-3: publish + the rounds through the service, then the hold; the service is closed before power-down
        const unsigned f = g7fTest();
        if (f || ag7f_verdict(&amethyst_gpu_g7f) != 1) {gG7fClosed = true; return f;}
        if (amethyst_gpu_g7i.ran) {const unsigned i = g7iSelf(); if (i) {gG7fClosed = true; return i;}}   // G7f-1
        if (amethyst_gpu_g7g_load && amethyst_gpu_g7g_register && amethyst_gpu_g7g_report && amethyst_gpu_g7g_hang) g7gAccel();   // G7e-1
        if (amethyst_gpu_g7i.ran) g7iForward();
    }
    if (amethyst_gpu_g7i.forward) {const unsigned live = g7iHold(); gG7fClosed = true; return live;}   // G7f-1: returns only on the host
    const unsigned hold = g7dHold();
    if (amethyst_gpu_g7g.ran) g7gEnd();
    gG7fClosed = amethyst_gpu_g7f_publish != nullptr;
    return hold;
}
uint32_t gxGdscr() {uint32_t v = 0xdeadbeefu; if (rd(nullptr, 2, GPB_CC_GX_GDSCR, &v)) v = 0xdeadbeefu; return v;}
int g4fStage(const agc_result &, bool powerDown, bool survey, bool context, bool sqe, bool hwinit, bool cp, bool zap,
             bool rt, bool fill, bool frame) {   // powerDown: 12-20; survey: 13-20; context: 15-20; sqe: 16-20; hwinit: 17-20; cp: 18-20; zap: 19, 20; rt: 20 (G6a)
    gWithContext = context;
    gWithSqe = sqe;
    gWithHwInit = hwinit;
    gWithCp = cp;
    gWithZap = zap;
    gWithRt = rt;
    gWithFill = fill;
    gWithFrame = frame;
    __builtin_memset(&amethyst_gpu_g6c_result, 0, sizeof amethyst_gpu_g6c_result);
    __builtin_memset(&amethyst_gpu_g6c_guard, 0, sizeof amethyst_gpu_g6c_guard);
    __builtin_memset(&amethyst_gpu_g6b_result, 0, sizeof amethyst_gpu_g6b_result);
    __builtin_memset(&amethyst_gpu_g6b_guard, 0, sizeof amethyst_gpu_g6b_guard);
    __builtin_memset(&amethyst_gpu_g6a_result, 0, sizeof amethyst_gpu_g6a_result);
    __builtin_memset(&amethyst_gpu_g6a_guard, 0, sizeof amethyst_gpu_g6a_guard);
    __builtin_memset(&amethyst_gpu_g5f_result, 0, sizeof amethyst_gpu_g5f_result);
    __builtin_memset(&amethyst_gpu_g5f_guard, 0, sizeof amethyst_gpu_g5f_guard);
    gLightHwInit = cp;
    __builtin_memset(&amethyst_gpu_g5e_result, 0, sizeof amethyst_gpu_g5e_result);
    __builtin_memset(&amethyst_gpu_g5e_guard, 0, sizeof amethyst_gpu_g5e_guard);
    __builtin_memset(&amethyst_gpu_g5d_result, 0, sizeof amethyst_gpu_g5d_result);
    __builtin_memset(&amethyst_gpu_g5d_guard, 0, sizeof amethyst_gpu_g5d_guard);
    __builtin_memset(&amethyst_gpu_g5c_result, 0, sizeof amethyst_gpu_g5c_result);
    __builtin_memset(&amethyst_gpu_g5b_result, 0, sizeof amethyst_gpu_g5b_result);
    if (rt) IOLog("AMETHYST GPU-CX: g6a render target stage: G5f's stage, then a mapped render target and three CP writes, with GX held; then the power-down\n");
    if (fill) IOLog("AMETHYST GPU-CX: g6b fill stage: G6a's stage, then the first 2D draw, with GX held; then the power-down\n");
    if (frame) IOLog("AMETHYST GPU-CX: g6c frame stage: G6b's stage, then the first visible GPU frame, with GX held; the power-down, then a 10 s hold\n");
    if (zap) IOLog("AMETHYST GPU-CX: g5f zap stage: G5e's stage, then the power-up list, the zap and the secure-mode exit, with GX held; then the power-down\n");
    else if (cp) IOLog("AMETHYST GPU-CX: g5e cp stage: G5d's stage, then the command processor, with GX held; then the power-down\n");
    else if (hwinit) IOLog("AMETHYST GPU-CX: g5d hw_init stage: G5c's stage, then a8xx hw_init, with GX held; then the power-down\n");
    else if (sqe) IOLog("AMETHYST GPU-CX: g5c microcode stage: survey, the GPU's SMMU context, the SQE copy, with GX held; then the power-down\n");
    else if (context) IOLog("AMETHYST GPU-CX: g5b context stage: survey, then the GPU's SMMU context, with GX held; then the power-down\n");
    else if (survey) IOLog("AMETHYST GPU-CX: g5a checks stage: read-only survey with GX held (%u reads), then the power-down\n", AG5A_READS);
    else if (powerDown) IOLog("AMETHYST GPU-CX: g5 power-down stage: G4f's sequence, then the GX slumber (%u stores in all)\n", AG5_STORES);
    else IOLog("AMETHYST GPU-CX: g4f first power vote: G4e's cold start (no reset), vote perf %u bw %u (%u kHz), OOB GPU_SET, release; %u stores behind the guard\n",
          gAgLevel->perf, gAgLevel->bw, gAgLevel->khz, AG4F_STORES);
    // The startup messages and the vote, checked and logged BEFORE anything is written.
    static const AdrenoHfiStartupStage kStage[AG4E_RINGS] = {AdrenoHfiStagePerformance, AdrenoHfiStageBandwidth, AdrenoHfiStageCoreStart, AdrenoHfiStageStart};
    for (unsigned n = 0; n < AG4E_RINGS; ++n) {
        uint32_t id = 0;
        size_t words = 0;
        const AdrenoHfiStartupStatus st = AdrenoHfiStartupEncode(&gStartup, kStage[n], &id, gEncoded[n], AG4E_MAX_WORDS, &words);
        unsigned rule = st == AdrenoHfiStartupSuccess && id == ag4e_id[n] && words == ag4e_words[n] ? ag4e_check_message(n, gEncoded[n]) : 9999u;
        if (!rule && n == 1) rule = ag4f_check_bandwidth(gEncoded[n]) ? 200u : 0u;
        IOLog("AMETHYST GPU-CX: g4f message %u %s id=%u words=%u check=%u\n", n + 1, ag4e_name[n], id, static_cast<unsigned>(words), rule);
        if (rule) {
            if (st == AdrenoHfiStartupSuccess) g4eLogWords("g4f table", n, gEncoded[n], static_cast<unsigned>(words));
            AGV("AMETHYST GPU-CX: g4f message %u refused by the exact check, nothing written\n", n + 1);
            return -30;
        }
    }
    const ag4f_level &lv = *gAgLevel;
    const uint32_t *row = ag4f_bandwidth_table + 39u + 8u * (lv.bw - 1u);
    const uint32_t level_khz = static_cast<uint32_t>(gStartup.gpu[lv.perf].hz / 1000);
    IOLog("AMETHYST GPU-CX: g4f level %u: %u kHz vote=%08x dep=%08x; bandwidth row %u: %08x %08x %08x\n", lv.perf, level_khz, gStartup.gpu[lv.perf].vote,
          gStartup.gpu_dependency[lv.perf], lv.bw, row[0], row[1], row[2]);
    if (level_khz != lv.khz || gStartup.gpu[lv.perf].vote != lv.vote || gStartup.gpu_dependency[lv.perf] != lv.dep || row[0] != lv.row[0] || row[1] != lv.row[1] ||
        row[2] != lv.row[2]) {AGV("AMETHYST GPU-CX: g4f level %u is not the expected one, nothing written\n", lv.perf); return -30;}
    const uint32_t gdscr_before = gxGdscr();
    ag5a_survey &z = amethyst_gpu_g5a_survey;
    __builtin_memset(&z, 0, sizeof z);
    if (survey) {   // mapping is not an access
        IODeviceMemory *memory = IODeviceMemory::withRange(AG5A_CX_PHYS, AG5A_CX_BYTES);
        if (memory) {gCxMiscMap = memory->map(kIOMapAnywhere | kIOMapInhibitCache); memory->release();}
        if (!gCxMiscMap || !gCxMiscMap->getVirtualAddress() || gCxMiscMap->getLength() < AG5A_CX_BYTES || !gSmmuFull) {
            AGV("AMETHYST GPU-CX: g5a map failed, nothing written\n");
            return -31;
        }
        gVaCxMisc = static_cast<uintptr_t>(gCxMiscMap->getVirtualAddress());
        z.enabled = 1;
    }
    const int prepared = g4Prepare("g4f", g4fWrite);
    if (prepared) return prepared;
    ag4d_guard &load = amethyst_gpu_g4d_guard;
    ag4e_guard &e = amethyst_gpu_g4e_guard;
    ag4f_guard &g = amethyst_gpu_g4f_guard;
    ShengGmuDevice &d = gG4dDevice;
    ag4e_init(&e, &load, gG4dConfig.hfi.cpu, static_cast<uint32_t>(gG4dConfig.hfi.iova));
    ag4f_init(&g, &e);
    g.level = gAgLevel;
    ag5_init(&amethyst_gpu_g5_guard, &g);
    ag5_result &y = amethyst_gpu_g5_result;
    __builtin_memset(&y, 0, sizeof y);
    d.io.read32 = g4fRead;
    const ShengGmuStartupLimits limits = {1000, 100, 100000, 1000000};
    ShengGmuStartupResult &s = amethyst_gpu_g4e_result;
    const ShengGmuStatus status = ShengGmuColdStart(&d, &gG4dConfig, &gStartup, &limits, &s);
    const ShengGmuResult &l = s.load;
    const AdrenoHfiStartupResult &p = s.protocol;
    const ag4e_result_view rv = {{static_cast<unsigned>(status), l.phase, l.complete_hash_verified, l.reset_verified, l.firmware_ready_observed, l.hfi_ready_observed,
                                  l.firmware_init_result, l.hfi_status},
                                 static_cast<unsigned>(s.protocol_status), s.protocol_status != AdrenoHfiStartupInvalid, static_cast<unsigned>(p.transport_status),
                                 static_cast<unsigned>(p.stage), p.acknowledged_stages, p.published_commands, static_cast<unsigned>(s.health_status)};
    const int cold = status == ShengGmuSuccess && ag4f_cold_ok(&e, &rv);
    ag4f_result &x = amethyst_gpu_g4f_result;
    __builtin_memset(&x, 0, sizeof x);
    if (cold) {
        const ag4f_io io = {nullptr, g4fSeqRead, g4fSeqWrite, g4dBarrier, delayUs, g4fNow, survey ? g5aHeld : nullptr};
        if (gAgLog < 2u) {   // the sequence below requests GX and logs nothing inside its waits: what is known so far goes to storage first
            AGV("AMETHYST GPU-CX: g7a log flush before the first GX request\n");
            g5Flush(gAgGxFlushes, gAgGxFlushFailed);
        }
        ag4f_run(&io, &g, &d.hfi, &x);   // no log line inside a bounded wait (the survey's lines are between them)
    } else if (status == ShengGmuSuccess) {   // the start answered "ok" but a field differs: stop it
        uint32_t back = 0;
        if (!g4fWrite(nullptr, 0, AG4D_SYSRESET, 1) && !g4dBarrier(nullptr) && !g4fRead(nullptr, 0, AG4D_SYSRESET, &back)) x.reset_verified = back == 1;
        x.reset_readback = back;
    }
    const int g4fVerdictNow = cold ? ag4f_verdict(&g, cold, &x) : 0;
    const bool slumbered = powerDown && g4fVerdictNow == 1;
    if (slumbered) {   // before any log line, right after G4f's release
        const ag4f_io io = {nullptr, g4fSeqRead, g4fSeqWrite, g4dBarrier, delayUs, g4fNow, nullptr};
        amethyst_gpu_g5_guard.enabled = 1;
        ag5_slumber(&io, &amethyst_gpu_g5_guard, &d.hfi, &y);   // no log line inside
    }
    if (amethyst_gpu_g6c_result.ran && !gG6cReported) g6cHoldAndReport();   // before the sequence's own rows: the console would scroll the frame
    IOLog("AMETHYST GPU-CX: g4f load %s phase=%u fw_ready=%u hfi_ready=%u init=%08x reset_ok=%u\n", status < 11 ? kShengStatus[status] : "?", l.phase,
          l.firmware_ready_observed, l.hfi_ready_observed, l.firmware_init_result, l.reset_verified);
    IOLog("AMETHYST GPU-CX: g4f hfi startup=%u stage=%u acked=%08x sent=%u fw_err=%08x t=%lluus health=%u cold_ok=%d\n", s.protocol_status, p.stage, p.acknowledged_stages,
          p.published_commands, p.firmware_error, static_cast<unsigned long long>(p.elapsed_us), s.health_status, cold);
    if (cold) {
        IOLog("AMETHYST GPU-CX: g4f gx %s step=%u msgq/info before=%08x ao=%08x gx %08x>%08x later=%08x released=%08x gdscr %08x>%08x\n",
              x.failed < 9 ? ag4f_fail_text[x.failed] : "?", x.step, x.info_before, x.ao_before, x.gx_before, x.gx_after, x.gx_later, x.gx_released, gdscr_before, gxGdscr());
        IOLog("AMETHYST GPU-CX: g4f vote perf=%u bw=%u header=%08x status=%u fw=%08x polls=%u t=%uus | oob polls=%u info=%08x | end info=%08x ao=%08x\n", g.level->perf,
              g.level->bw, x.wire_header, x.vote_status, x.fw_error, x.vote_polls, x.vote_us, x.oob_polls, x.info_ack, x.info_end, x.ao_end);
        if (x.rbbm_read == 4) IOLog("AMETHYST GPU-CX: g4f rbbm status=%08x gfx=%08x br=%08x gbif_halt=%08x\n", x.rbbm[0], x.rbbm[1], x.rbbm[2], x.rbbm[3]);
        else AGV("AMETHYST GPU-CX: g4f rbbm skipped (%u of 4 read): GX did not read ON or the stage stopped before it\n", x.rbbm_read);
        if (x.failed) AGV("AMETHYST GPU-CX: g4f clean stop: oob_requested=%u released=%u release_failed=%u reset readback=%08x verified=%u (reboot after a failed run)\n",
                            g.oob_requested, g.released, x.release_failed, x.reset_readback, x.reset_verified);
        else if (!powerDown) IOLog("AMETHYST GPU-CX: g4f PASS path: request released, the GMU is left running\n");
    }
    const bool stopped_by_sheng = status != ShengGmuSuccess && l.write_attempts;
    if (stopped_by_sheng ? !l.reset_verified : (cold ? x.failed && !x.reset_verified : status == ShengGmuSuccess && !x.reset_verified))
        AGV("AMETHYST GPU-CX: g4f STOP: RESET NOT VERIFIED: the GMU core may still be running; reboot the phone\n");
    IOLog("AMETHYST GPU-CX: g4f queues h2f read=%u write=%u f2h read=%u write=%u\n", gG4dConfig.hfi.cpu[6 + 10], gG4dConfig.hfi.cpu[6 + 11], gG4dConfig.hfi.cpu[18 + 10],
          gG4dConfig.hfi.cpu[18 + 11]);
    IOLog("AMETHYST GPU-CX: g4f guard stores=%u rings=%u vote_rung=%u oob=%u released=%u refused=%u queue_refused=%u extra_reset=%u reads_refused=%u\n",
          ag4f_total_stores(&g), e.rings, g.vote_rung, g.oob_requested, g.released, load.refused, e.queue_refused, load.extra_reset, load.reads_refused);
    if (load.refused)
        AGV("AMETHYST GPU-CX: g4f REFUSED first: window %u offset %05x value %08x ring %u rule %u vote %u\n", load.first_refused_window, load.first_refused_offset,
              load.first_refused_value, e.bad_ring, e.bad_word, g.bad_vote);
    unsigned tcm_words = 0, sum = 0;
    for (unsigned i = 0; i < gStores4f && i < AG5_STORES + 4; ++i) {
        if (gStoreLog4f[i].window == 0 && gStoreLog4f[i].offset >= 0x36000u && gStoreLog4f[i].offset < 0x3e000u) {++tcm_words; sum += gStoreLog4f[i].value;}
        else AGD("AMETHYST GPU-CX: g4f store %u: %s %05x = %08x\n", i + 1, gStoreLog4f[i].window == 3 ? "gpu" : "gmu", gStoreLog4f[i].offset, gStoreLog4f[i].value);
    }
    IOLog("AMETHYST GPU-CX: g4f tcm stores %u sum=%08x\n", tcm_words, sum);
    if (powerDown) {
        if (!slumbered) IOLog("AMETHYST GPU-CX: g5 slumber not run: G4f's part did not pass (verdict %d)\n", g4fVerdictNow);
        else {
            IOLog("AMETHYST GPU-CX: g5 slumber %s step=%u state=%08x halt ack=%08x/%08x header=%08x fw=%08x polls=%u t=%uus cx_busy=%08x\n", y.failed < 12 ? ag5_fail_text[y.failed] : "?",
                  y.step, y.power_state, y.ack1, y.ack2, y.wire_header, y.fw_error, y.reply_polls, y.reply_us, y.cx_busy);
            IOLog("AMETHYST GPU-CX: g5 slumber reset=%08x verified=%u rsc=%08x gx after=%08x gdscr=%08x end info=%08x ao=%08x stores=%u/%u\n", y.reset_readback, y.reset_verified,
                  y.rsc_status, y.gx_after, gxGdscr(), y.info_end, y.ao_end, amethyst_gpu_g5_guard.next, AG5_ENTRIES);
            if (y.failed) AGV("AMETHYST GPU-CX: g5 STOP: GX MAY BE ON (%s%s): reboot the phone\n", ag5_fail_text[y.failed], y.reset_verified ? "" : ", reset NOT verified");
            else AGV("AMETHYST GPU-CX: g5 slumber done: GX powered down, the GMU held in reset\n");
            if (amethyst_gpu_g5_guard.bad_message) AGV("AMETHYST GPU-CX: g5 slumber ring refused: rule %u\n", amethyst_gpu_g5_guard.bad_message);
        }
    }
    if (survey) {
        for (unsigned i = 0; i < z.done; i += 2)
            AGD("AMETHYST GPU-CX: g5a value %s=%08x %s=%08x\n", ag5a_regs[i].name, z.value[i], i + 1 < z.done ? ag5a_regs[i + 1].name : "-", i + 1 < z.done ? z.value[i + 1] : 0u);
        AGV("AMETHYST GPU-CX: g5a read %u/%u refused=%u\n", z.done, AG5A_READS, z.refused);
        IOLog("AMETHYST GPU-CX: g5a checks %s (mask %x: 1 incomplete, 2 sw fuse, 4 rbbm status, 8 cp not at reset)\n", ag5a_check(&z) ? "DIFFER" : "ok", ag5a_check(&z));
    }
    if (gCxMiscMap) {gVaCxMisc = 0; gCxMiscMap->release(); gCxMiscMap = nullptr;}
    if (gFbMap) {gFb = nullptr; gFbMap->release(); gFbMap = nullptr;}
    int verdict;
    if (slumbered) verdict = ag5_verdict(&amethyst_gpu_g5_guard, &y);
    else if (cold) verdict = g4fVerdictNow;
    else if (status == ShengGmuSuccess) verdict = x.reset_verified ? -44 : -42;
    else verdict = ag4e_verdict(&e, &rv, 0);
    if (survey && verdict == 1) verdict = ag5a_verdict(&z);
    if (context && verdict == 1) verdict = ag5c_verdict(&amethyst_gpu_g5b_guard, &amethyst_gpu_g5b_result);
    if (sqe && verdict == 1) verdict = ag5d_verdict(&amethyst_gpu_g5c_result);
    // G5d stopped the sequence itself and the clean stop worked: its own code says why
    if (hwinit && (verdict == 1 || (amethyst_gpu_g5d_result.stop && x.reset_verified))) verdict = ag5e_verdict(&amethyst_gpu_g5d_guard, &amethyst_gpu_g5d_result);
    // G5e: a CP failure leaves the sequence to finish; its code is reported once the power-down passed (or when G5e itself stopped it)
    if (cp && (verdict == 1 || (amethyst_gpu_g5e_result.stop && x.reset_verified))) verdict = ag5f_verdict(&amethyst_gpu_g5e_guard, &amethyst_gpu_g5e_result);
    if (zap && (verdict == 1 || (amethyst_gpu_g5f_result.stop && x.reset_verified))) verdict = ag5g_verdict(&amethyst_gpu_g5f_guard, &amethyst_gpu_g5f_result);
    if (rt) {   // G5f's own verdict keeps its line; G6a's replaces the stage verdict only when G5f's sequence ended well or G6a stopped it
        AGV("AMETHYST GPU-CX: g5f verdict=%d\n", verdict);
        if (verdict == 1 || (amethyst_gpu_g6a_result.ran && x.reset_verified)) verdict = ag6a_verdict(&amethyst_gpu_g6a_guard, &amethyst_gpu_g6a_result);
    }
    if (fill) {
        AGV("AMETHYST GPU-CX: g6a verdict=%d\n", verdict);
        if (verdict == 1 || (amethyst_gpu_g6b_result.ran && x.reset_verified)) verdict = ag6b_verdict(&amethyst_gpu_g6b_guard, &amethyst_gpu_g6b_result);
    }
    if (frame) {
        AGV("AMETHYST GPU-CX: g6b verdict=%d\n", verdict);
        if (!amethyst_gpu_g7e.ran && (verdict == 1 || (amethyst_gpu_g6c_result.ran && x.reset_verified)))
            verdict = ag6c_verdict(&amethyst_gpu_g6c_guard, &amethyst_gpu_g6c_result);
    }
    const bool client = frame && amethyst_gpu_g7e.ran;   // G7d-2: the client test replaced the frame; then the hold
    const bool held = client && amethyst_gpu_g7d.ran && amethyst_gpu_g7d.stop != AG7D_NO_TEMP;
    if (client) {
        if (verdict == 1 || amethyst_gpu_g7e.stop != AG7E_OK) verdict = ag7e_verdict(&amethyst_gpu_g7e_guard, &amethyst_gpu_g7e);
        AGV("AMETHYST GPU-CX: g7d2 verdict=%d\n", verdict);
    }
    const bool service = client && amethyst_gpu_g7f.ran;   // G7d-3: the published service's rounds, between the client test and the hold
    if (service) {
        if (verdict == 1 || amethyst_gpu_g7f.stop != AG7F_OK) verdict = ag7f_verdict(&amethyst_gpu_g7f);
        AGV("AMETHYST GPU-CX: g7d3 verdict=%d\n", verdict);
    }
    if (held && (verdict == 1 || ag7d_verdict(&amethyst_gpu_g7d) < -173)) verdict = ag7d_verdict(&amethyst_gpu_g7d);   // the hold's result last
    AGV("AMETHYST GPU-CX: %s verdict=%d\n", held ? "g7d" : service ? "g7d3" : client ? "g7d2" : frame ? "g6c" : fill ? "g6b" : rt ? "g6a" : zap ? "g5f" : cp ? "g5e" : hwinit ? "g5d" : sqe ? "g5c" : context ? "g5b" : survey ? "g5a" : powerDown ? "g5" : "g4f", verdict);
    return verdict;
}

// ---- G5b0: read every context bank of the GPU SMMU (reads only, through G3c's retained map). ----
__attribute__((noinline)) int g5bRead(void *, uint32_t off, uint32_t *out) {
    if (gGrDown) return 1;   // GR-1a: CX off
    if ((off != 0x48u && !ag5b_read_allowed(off)) || !gSmmuFull) return 1;
    *out = AG_MMIO_READ32(static_cast<uintptr_t>(gSmmuFull->getVirtualAddress()) + off);
    return 0;
}
void g5bName(void *, unsigned bank) {AGD("AMETHYST GPU-CX: g5b0 reading bank %u\n", bank);}
int g5bSurveyStage() {
    IOLog("AMETHYST GPU-CX: g5b0 bank survey (read only, no store): %u context banks, %u registers each\n", AG5B_BANKS, AG5B_REGS);
    ag5b_survey &v = amethyst_gpu_g5b0_survey;
    __builtin_memset(&v, 0, sizeof v);
    const ag5b_io io = {nullptr, g5bRead, g5bName};
    const int error = ag5b_run(&io, &v);
    for (unsigned i = 0; i < v.banks; ++i) {
        const unsigned b = ag5b_order(i);
        const uint32_t *x = v.value[b];
        AGD("AMETHYST GPU-CX: g5b0 bank %u cbar=%08x cba2r=%08x sctlr=%08x actlr=%08x tcr2=%08x ttbr0=%08x%08x\n", b, x[0], x[1], x[2], x[3], x[4], x[6], x[5]);
        AGD("AMETHYST GPU-CX: g5b0 bank %u ttbr1=%08x%08x tcr=%08x mair=%08x/%08x fsr=%08x fsynr0=%08x\n", b, x[8], x[7], x[9], x[10], x[11], x[12], x[13]);
    }
    if (v.banks == AG5B_BANKS)
        for (unsigned r = 0; r < AG5B_REGS; ++r)
            IOLog("AMETHYST GPU-CX: g5b0 bank0 %s=%08x same in %u of the 20 other non-GMU banks\n", ag5b_name[r], v.value[0][r], ag5b_same(&v, 0, r));
    IOLog("AMETHYST GPU-CX: g5b0 read %u/%u banks, gfsr %08x -> %08x\n", v.banks, AG5B_BANKS, v.gfsr_before, v.gfsr_after);
    const int verdict = ag5b_verdict(error, &v);
    AGV("AMETHYST GPU-CX: g5b0 verdict=%d\n", verdict);
    return verdict;
}

void cxThread(void *, wait_result_t) {
    IOSleep(10000);
    if (gG7dHold) g7dFirstRead();
    unsigned have = 0;
    for (unsigned w = 0; w < AGC_WIN_SMMU; ++w) if (mapWindow(w)) have |= 1u << w;   // the SMMU window is mapped only after the power-up
    IOLog("AMETHYST GPU-CX: m%u windows %x; running\n", gMode, have);
    agc_result &r = amethyst_gpu_cx_result;
    agc_io io = {nullptr, rd, wr, delayUs, stage};
    agc_power(&io, have, &r);
    const uint32_t *v = r.pre;
    IOLog("AMETHYST GPU-CX: pre gcc ahb=%08x mem=%08x dvm=%08x axi=%08x vote=%08x\n", v[0], v[1], v[2], v[3], v[4]);
    IOLog("AMETHYST GPU-CX: pre cc cx=%08x hw=%08x gx=%08x ahb=%08x smmu=%08x gmu=%08x\n", v[5], v[6], v[7], v[8], v[9], v[10]);
    AGV("AMETHYST GPU-CX: cx init=%08x after=%08x hw=%08x tries=%u | ahb=%08x vote=%08x polls=%u | writes=%u powered=%u verdict=%d\n",
          r.cx_init, r.cx_after, r.hw_after, r.cx_tries, r.ahb_after, r.vote_after, r.vote_polls, r.writes, r.powered, r.verdict);
    if (r.powered && mapWindow(AGC_WIN_SMMU)) {
        agc_smmu(&io, &r);
        IOLog("AMETHYST GPU-CX: smmu %08x %08x %08x %08x gfsr=%08x smr n=%u valid=%u reads=%u\n", r.scr0, r.id0, r.id1, r.id2, r.gfsr,
              r.num_smr, r.smr_valid, r.smmu_reads);
        for (unsigned i = 0; i < r.num_smr; i += 3)
            AGD("AMETHYST GPU-CX: smr%u %08x/%08x %08x/%08x %08x/%08x\n", i, r.smr[i], r.s2cr[i], i + 1 < r.num_smr ? r.smr[i + 1] : 0,
                  i + 1 < r.num_smr ? r.s2cr[i + 1] : 0, i + 2 < r.num_smr ? r.smr[i + 2] : 0, i + 2 < r.num_smr ? r.s2cr[i + 2] : 0);
    } else if (r.powered) {
        r.verdict = -8;   // the SMMU window could not be mapped
    }
    if (agc_pool_allowed(r.verdict, gMode)) {
        // G3b: the GMU_Pool the G3a firmware reserves, mapped write-combined (uke's fix for the DC ZVA abort on the default map), filled and
        // checked with plain 8-byte stores by agc_pool_test, then left zeroed. No register is written.
        IOLog("AMETHYST GPU-CX: stage 6 (pool 0x%llx + 0x%x)\n", AGC_POOL_PHYS, AGC_POOL_BYTES);
        IOMemoryMap *pool = nullptr;
        IODeviceMemory *memory = IODeviceMemory::withRange(AGC_POOL_PHYS, AGC_POOL_BYTES);
        if (memory) {pool = memory->map(kIOMapAnywhere | kIOMapWriteCombineCache); memory->release();}
        if (!pool || !pool->getVirtualAddress() || pool->getLength() < AGC_POOL_BYTES) {
            AGV("AMETHYST GPU-CX: pool map failed\n");
            r.verdict = -13;
        } else {
            agc_pool &pr = amethyst_gpu_cx_pool;
            agc_pool_test(reinterpret_cast<volatile uint64_t *>(pool->getVirtualAddress()), AGC_POOL_BYTES, &pr);
            IOLog("AMETHYST GPU-CX: pool words=%llu pattern_bad=%llu zero_bad=%llu first_bad=%llx\n", pr.words, pr.pattern_bad, pr.zero_bad, pr.first_bad);
            r.verdict = agc_pool_verdict(&pr);
        }
        if (pool) pool->release();
    }
    if (gAgQuietBringup) {AGV("AMETHYST GPU-CX: bring-up rows G3c-G5f quiet (level 0 until G6a: verdicts, failures, TrustZone calls; amethyst-gpu-logdbg=1 for them)\n"); gAgLog = 0;}   // quiet bring-up: G3c..G5f at level 0 (restored before G6a, and below if the sequence ends earlier)
    if (gMode >= AGC_MODE_G3C && r.verdict == 1) r.verdict = g3cContext(r, amethyst_gpu_cx_pool);
    if (gMode >= AGC_MODE_G4A && r.verdict == 1) r.verdict = g4aSurvey(r);
    if (gMode >= AGC_MODE_G4B && r.verdict == 1) r.verdict = g4bClocks(r);
    if (gMode >= AGC_MODE_G4C && r.verdict == 1) r.verdict = g4cState(r);
    if (gMode == AGC_MODE_G4D && r.verdict == 1) r.verdict = g4dLoad(r);   // mode 9 only: G4e contains this load and cannot follow it
    if (gMode == AGC_MODE_G4E && r.verdict == 1) r.verdict = g4eColdStart(r);   // mode 10 only: G4f contains this cold start and cannot follow it
    if (gMode == AGC_MODE_G4F && r.verdict == 1) r.verdict = g4fStage(r, false, false, false, false, false, false, false, false, false, false);   // mode 11 only: mode 12 contains it
    if (gMode == AGC_MODE_G5_0 && r.verdict == 1) r.verdict = g4fStage(r, true, false, false, false, false, false, false, false, false, false);   // mode 12 only: mode 13 contains it
    if ((gMode == AGC_MODE_G5A || gMode == AGC_MODE_G5B0) && r.verdict == 1) r.verdict = g4fStage(r, true, true, false, false, false, false, false, false, false, false);   // modes 15-17 contain it
    if (gMode == AGC_MODE_G5B0 && r.verdict == 1) r.verdict = g5bSurveyStage();   // mode 14 only
    if (gMode == AGC_MODE_G5B && r.verdict == 1) r.verdict = g4fStage(r, true, true, true, false, false, false, false, false, false, false);   // mode 15 only: mode 16 contains it
    if (gMode == AGC_MODE_G5C && r.verdict == 1) r.verdict = g4fStage(r, true, true, true, true, false, false, false, false, false, false);   // mode 16 only: mode 17 contains it
    if (gMode == AGC_MODE_G5D && r.verdict == 1) r.verdict = g4fStage(r, true, true, true, true, true, false, false, false, false, false);   // mode 17 only: mode 18 contains it
    if (gMode == AGC_MODE_G5E && r.verdict == 1) r.verdict = g4fStage(r, true, true, true, true, true, true, false, false, false, false);   // mode 18 only: mode 19 contains it
    if (gMode >= AGC_MODE_G5F && r.verdict == 1) r.verdict = g4fStage(r, true, true, true, true, true, true, true, gMode >= AGC_MODE_G6A, gMode >= AGC_MODE_G6B, gMode >= AGC_MODE_G6C);
    gAgLog = gAgLogLevel;
    AGV("AMETHYST GPU-CX: writes=%u smmu_stores=%u verdict=%d (gpu core not mapped; gpucc stores = the four of agc_stores[]; smmu stores only through the g3c guard)\n",
          r.writes, amethyst_gpu_g3c_guard.stores, r.verdict);
    for (unsigned w = 0; w <= AGC_WIN_SMMU; ++w) {gVa[w] = 0; if (gMap[w]) {gMap[w]->release(); gMap[w] = nullptr;}}
    __atomic_store_n(&amethyst_gpu_read_verdict, r.verdict, __ATOMIC_RELEASE);
}
}

void amethyst_gpu_read_start(void) {
    static bool started;
    if (started) return;
    started = true;
    amethyst_rtc_start();   // before the GPU's own boot argument: neither gates the other
    unsigned value = 0, mode = 0;
    const int present = PE_parse_boot_argn("sheng-gpu-power", &value, sizeof value) ? 1 : 0;
    const int decision = gpb_boot_mode(present, value, AGC_MODE_MAX, &mode);
    if (decision == GPB_MODE_OFF) return;
    if (decision == GPB_MODE_REFUSED || mode < AGC_MODE_POWER) {
        AGV("AMETHYST GPU-CX: sheng-gpu-power=%u refused (this build: modes %u to %u only)\n", value, AGC_MODE_POWER, AGC_MODE_MAX);
        __atomic_store_n(&amethyst_gpu_read_verdict, -20, __ATOMIC_RELEASE);
        return;
    }
    gMode = mode;
    unsigned level = 1;
    if (PE_parse_boot_argn("amethyst-gpu-log", &level, sizeof level) && level > 2u) level = 2u;   // an unknown value logs the most
    gAgLog = level;
    gAgLogLevel = level;
    {char stage[32] = {}; if (PE_parse_boot_arg_str("amethyst-stage", stage, sizeof stage) && !ags_name(stage, gAgStage))
        AGV("AMETHYST GPU-CX: amethyst-stage refused (1-%u letters, digits or -): the screen keeps the G7f-1 lines\n", AGS_NAME_MAX);}
    if (gAgStage[0]) AGV("AMETHYST GPU-CX: screen: stage %s (its own status; g7f1 in the log only)\n", gAgStage);
    if (ags_stage_is(gAgStage, "g8d2")) {   // G8d boot 2: the brightness service and the display power path (mode 3)
        if (&amethyst_panel_start_mode) amethyst_panel_start_mode(3);
        IOLog("AMETHYST G8: [g8l] panel service %s\n", &amethyst_panel_start_mode ? "asked to start (mode 3)" : "NOT LINKED");
        if (&amethyst_lookup_watch_on) amethyst_lookup_watch_on = 1;
        IOLog("AMETHYST G8: [g8n] keyboard lookup watch %s\n", &amethyst_lookup_watch_on ? "on" : "NOT LINKED");
    }
    unsigned dbg = 0;   // W3 log diet: only amethyst-gpu-logdbg=1 brings the periodic rows back
    if (PE_parse_boot_argn("amethyst-gpu-logdbg", &dbg, sizeof dbg) && dbg == 1) amethyst_gpu_log_debug = 1;
    AGV("AMETHYST GPU-CX: log level %u; periodic rows %s\n", level, amethyst_gpu_log_debug ? "on (amethyst-gpu-logdbg=1)" : "off (W3 diet; amethyst-gpu-logdbg=1 for them)");
    unsigned perf = 1;
    if (PE_parse_boot_argn("amethyst-gpu-level", &perf, sizeof perf) && !ag4f_level_for(perf)) {
        AGV("AMETHYST GPU-CX: amethyst-gpu-level=%u refused (this build: 1, 3 or 6): the GPU stages do not run\n", perf);
        __atomic_store_n(&amethyst_gpu_read_verdict, -20, __ATOMIC_RELEASE);
        return;
    }
    gAgLevel = ag4f_level_for(perf);
    unsigned guards = 1;   // G7d-1: only amethyst-gpu-guards=0 holds GX on after the frame; absent or any other value = G7c
    if (PE_parse_boot_argn("amethyst-gpu-guards", &guards, sizeof guards) && guards == 0) {
        // G7f-2e (PLAN-gpu-G7f.md sections 46-47): the live hold also at level 3 (510 MHz), G7f-2f (49-50) at level 6 (763 MHz); at 70 C it votes level 1 once (g7eDrop)
        if (gMode == AGC_MODE_G6C && (gAgLevel->perf == 1 || gAgLevel->perf == 3 || gAgLevel->perf == 6)) {gG7dHold = true; gAgQuietBringup = gAgLogLevel == 1u && !amethyst_gpu_log_debug; AGV("AMETHYST GPU-CX: amethyst-gpu-guards=0: G7d-2, the in-kernel client test, then GX held\n");}
        unsigned hold = 0;
        const int given = PE_parse_boot_argn("amethyst-gpu-hold", &hold, sizeof hold);
        amethyst_gpu_g7d.hold = ag7d_hold_seconds(given, hold);
        if (given && amethyst_gpu_g7d.hold != hold) AGV("AMETHYST GPU-CX: amethyst-gpu-hold=%u refused (%u..%u s): %u s\n", hold, AG7D_HOLD_MIN, AG7D_HOLD_MAX, AG7D_HOLD_S);
        else AGV("AMETHYST GPU-CX: amethyst-gpu-guards=0 ignored (needs sheng-gpu-power=22 at level 1, 3 or 6): G7c behaviour\n");
        unsigned live = 0;   // G7f-1: only amethyst-gpu-live=1, and only in an archive with AmethystGpuLive.cpp
        if (PE_parse_boot_argn("amethyst-gpu-live", &live, sizeof live)) {
            gG7iLive = live == 1 && gG7dHold && amethyst_gpu_g7i_board;
            AGV("AMETHYST GPU-CX: amethyst-gpu-live=%u: %s\n", live, gG7iLive ? "G7f-1, backboardd's opens served after the self-test" : "refused (G7f-0 behaviour)");
        }
        unsigned wsync = 0;   // G7f-1d: only with the live forward, and only =1
        if (PE_parse_boot_argn("amethyst-gpu-wptr-sync", &wsync, sizeof wsync)) {
            gG7kWptrSync = wsync == 1 && gG7iLive;
            AGV("AMETHYST GPU-CX: amethyst-gpu-wptr-sync=%u: %s\n", wsync, gG7kWptrSync ? "write pointer stores read back" : "refused (plain stores)");
        }
        unsigned twice = 0;   // G7f-1e P3: only with the live forward, only =1, never with wptr-sync
        if (PE_parse_boot_argn("amethyst-gpu-wptr-twice", &twice, sizeof twice)) {
            gG7kWptrTwice = twice == 1 && gG7iLive && !gG7kWptrSync;
            AGV("AMETHYST GPU-CX: amethyst-gpu-wptr-twice=%u: %s\n", twice,
                gG7kWptrTwice ? "every write pointer store written twice" : gG7kWptrSync ? "refused (wptr-sync is on)" : "refused (one store)");
        }
    }
    thread_t thread = nullptr;
    if (kernel_thread_start(cxThread, nullptr, &thread) == KERN_SUCCESS) thread_deallocate(thread);
    else __atomic_store_n(&amethyst_gpu_read_verdict, -21, __ATOMIC_RELEASE);
}
#undef IOLog
#undef AGD
#undef AGV
