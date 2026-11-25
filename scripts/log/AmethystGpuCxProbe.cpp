// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stages G2/G3b (PLAN-gpu-G2.md, PLAN-gpu-G3.md): sheng-gpu-power=3 or 4. Runs AmethystGpuCx.h once on its own thread 10 s after the display
// probe's late window starts it: the 11 gated reads of G1, then the four GPUCC stores of the CX power-up (exact values and order in agc_stores[]),
// then, only if the power-up succeeded, the read-only GPU SMMU global-space survey, and, for mode 4 only and only if all of that gave verdict 1,
// the 32 MiB GMU_Pool round trip (RAM only, no register store). It publishes a verdict for amethyst-home-touch-gate=3.
// This archive REPLACES libAmethystGpuRead.a in the image (same exported symbols; never link both).
// Absent or 0: nothing. Any value other than 3 or 4 is refused (1 is G1's, 2 is skipped by the plan).
// The only store to a mapped window is in wr(), which repeats AmethystGpuCx.h's allow-list (next entry of agc_stores[], exact tuple).
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
extern "C" {
#include "GpuPowerMode.h"
#include "AmethystGpuCx.h"
}

extern "C" {
volatile int amethyst_gpu_read_verdict;   // AmethystHomeOnce.cpp (gate 3): 0 pending, 1 PASS, <0 see AmethystGpuCx.h, -20 refused, -21 no thread
struct agc_result amethyst_gpu_cx_result;
struct agc_pool amethyst_gpu_cx_pool;
void amethyst_gpu_read_start(void);
}

namespace {
const uint64_t kPhys[AGC_WIN_SMMU + 1] = {0x00171000ull, 0x00152000ull, 0x03d90000ull, AGC_SMMU_PHYS};
const uint32_t kBytes[AGC_WIN_SMMU + 1] = {0x1000u, 0x1000u, 0x9800u, AGC_SMMU_BYTES};
uintptr_t gVa[AGC_WIN_SMMU + 1];
IOMemoryMap *gMap[AGC_WIN_SMMU + 1];
unsigned gStores;   // stores performed through wr()
unsigned gMode;     // 3 or 4

int rd(void *, unsigned w, uint32_t off, uint32_t *out) {
    if (w > AGC_WIN_SMMU || !gVa[w] || off > kBytes[w] - 4 || (off & 3)) return -1;
    *out = *reinterpret_cast<volatile const uint32_t *>(gVa[w] + off);
    return 0;
}
int wr(void *, unsigned w, uint32_t off, uint32_t value) {
    // The one device store of this file: GPUCC only, and only the next entry of the allow-list (the core checks first; this repeats it).
    if (w != AGR_WIN_GPUCC || !gVa[AGR_WIN_GPUCC] || !agc_store_allowed(gStores, w, off, value)) return -1;
    ++gStores;
    *reinterpret_cast<volatile uint32_t *>(gVa[AGR_WIN_GPUCC] + off) = value;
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

void cxThread(void *, wait_result_t) {
    IOSleep(10000);
    unsigned have = 0;
    for (unsigned w = 0; w < AGC_WIN_SMMU; ++w) if (mapWindow(w)) have |= 1u << w;   // the SMMU window is mapped only after the power-up
    IOLog("AMETHYST GPU-CX: m%u windows %x; running\n", gMode, have);
    agc_result &r = amethyst_gpu_cx_result;
    agc_io io = {nullptr, rd, wr, delayUs, stage};
    agc_power(&io, have, &r);
    const uint32_t *v = r.pre;
    IOLog("AMETHYST GPU-CX: pre gcc ahb=%08x mem=%08x dvm=%08x axi=%08x vote=%08x\n", v[0], v[1], v[2], v[3], v[4]);
    IOLog("AMETHYST GPU-CX: pre cc cx=%08x hw=%08x gx=%08x ahb=%08x smmu=%08x gmu=%08x\n", v[5], v[6], v[7], v[8], v[9], v[10]);
    IOLog("AMETHYST GPU-CX: cx init=%08x after=%08x hw=%08x tries=%u | ahb=%08x vote=%08x polls=%u | writes=%u powered=%u verdict=%d\n",
          r.cx_init, r.cx_after, r.hw_after, r.cx_tries, r.ahb_after, r.vote_after, r.vote_polls, r.writes, r.powered, r.verdict);
    if (r.powered && mapWindow(AGC_WIN_SMMU)) {
        agc_smmu(&io, &r);
        IOLog("AMETHYST GPU-CX: smmu %08x %08x %08x %08x gfsr=%08x smr n=%u valid=%u reads=%u\n", r.scr0, r.id0, r.id1, r.id2, r.gfsr,
              r.num_smr, r.smr_valid, r.smmu_reads);
        for (unsigned i = 0; i < r.num_smr; i += 3)
            IOLog("AMETHYST GPU-CX: smr%u %08x/%08x %08x/%08x %08x/%08x\n", i, r.smr[i], r.s2cr[i], i + 1 < r.num_smr ? r.smr[i + 1] : 0,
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
            IOLog("AMETHYST GPU-CX: pool map failed\n");
            r.verdict = -13;
        } else {
            agc_pool &pr = amethyst_gpu_cx_pool;
            agc_pool_test(reinterpret_cast<volatile uint64_t *>(pool->getVirtualAddress()), AGC_POOL_BYTES, &pr);
            IOLog("AMETHYST GPU-CX: pool words=%llu pattern_bad=%llu zero_bad=%llu first_bad=%llx\n", pr.words, pr.pattern_bad, pr.zero_bad, pr.first_bad);
            r.verdict = agc_pool_verdict(&pr);
        }
        if (pool) pool->release();
    }
    IOLog("AMETHYST GPU-CX: writes=%u verdict=%d (gpu core not mapped; no gcc, smmu or core store exists in this file)\n", r.writes, r.verdict);
    for (unsigned w = 0; w <= AGC_WIN_SMMU; ++w) {gVa[w] = 0; if (gMap[w]) {gMap[w]->release(); gMap[w] = nullptr;}}
    __atomic_store_n(&amethyst_gpu_read_verdict, r.verdict, __ATOMIC_RELEASE);
}
}

void amethyst_gpu_read_start(void) {
    static bool started;
    if (started) return;
    started = true;
    unsigned value = 0, mode = 0;
    const int present = PE_parse_boot_argn("sheng-gpu-power", &value, sizeof value) ? 1 : 0;
    const int decision = gpb_boot_mode(present, value, 4u, &mode);
    if (decision == GPB_MODE_OFF) return;
    if (decision == GPB_MODE_REFUSED || (mode != 3 && mode != 4)) {
        IOLog("AMETHYST GPU-CX: sheng-gpu-power=%u refused (this build: modes 3 and 4 only)\n", value);
        __atomic_store_n(&amethyst_gpu_read_verdict, -20, __ATOMIC_RELEASE);
        return;
    }
    gMode = mode;
    thread_t thread = nullptr;
    if (kernel_thread_start(cxThread, nullptr, &thread) == KERN_SUCCESS) thread_deallocate(thread);
    else __atomic_store_n(&amethyst_gpu_read_verdict, -21, __ATOMIC_RELEASE);
}
