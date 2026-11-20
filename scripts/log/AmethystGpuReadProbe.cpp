// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G1 (PLAN-gpu-G1.md): sheng-gpu-power=1 only. Maps the three windows of AmethystGpuRead.h Inhibit-cache, runs the 11
// gated reads once on its own thread 10 s after the display probe's late window starts it, IOLogs them, and publishes a verdict for
// amethyst-home-touch-gate=3. It has no write path: the only accesses to the mapped windows are the 32-bit volatile loads in rd().
// Absent or 0: nothing (GpuPowerMode.h). Any value other than 1 is refused here; modes 2+ belong to later stages.
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
extern "C" {
#include "GpuPowerMode.h"
#include "AmethystGpuRead.h"
}

extern "C" {
volatile int amethyst_gpu_read_verdict;   // AmethystHomeOnce.cpp (gate 3): 0 pending, 1 PASS, <0 see AmethystGpuRead.h, -9 refused
struct agr_result amethyst_gpu_read_result;
void amethyst_gpu_read_start(void);
}

namespace {
uintptr_t gVa[AGR_WINDOWS];

int rd(void *, unsigned w, uint32_t off, uint32_t *out) {
    if (w >= AGR_WINDOWS || !gVa[w] || off > agr_window_bytes[w] - 4 || (off & 3)) return -1;
    *out = *reinterpret_cast<volatile const uint32_t *>(gVa[w] + off);
    return 0;
}

void readThread(void *, wait_result_t) {
    IOSleep(10000);
    IOMemoryMap *maps[AGR_WINDOWS] = {};
    unsigned have = 0;
    for (unsigned w = 0; w < AGR_WINDOWS; ++w) {
        IODeviceMemory *memory = IODeviceMemory::withRange(agr_window_phys[w], agr_window_bytes[w]);
        if (!memory) continue;
        maps[w] = memory->map(kIOMapAnywhere | kIOMapInhibitCache);
        memory->release();
        if (maps[w] && maps[w]->getVirtualAddress()) {gVa[w] = static_cast<uintptr_t>(maps[w]->getVirtualAddress()); have |= 1u << w;}
    }
    IOLog("AMETHYST GPU-READ: m1 windows %x; reading\n", have);
    agr_result &r = amethyst_gpu_read_result;
    agr_run(rd, nullptr, have, &r);
    const uint32_t *v = r.v;
    IOLog("AMETHYST GPU-READ: gcc ahb=%08x mem=%08x dvm=%08x axi=%08x vote=%08x\n", v[0], v[1], v[2], v[3], v[4]);
    IOLog("AMETHYST GPU-READ: cc cx=%08x hw=%08x gx=%08x ahb=%08x smmu=%08x gmu=%08x\n", v[5], v[6], v[7], v[8], v[9], v[10]);
    IOLog("AMETHYST GPU-READ: reads=%u verdict=%d (smmu and gpu core not mapped)\n", r.reads, r.verdict);
    for (unsigned w = 0; w < AGR_WINDOWS; ++w) {gVa[w] = 0; if (maps[w]) maps[w]->release();}
    __atomic_store_n(&amethyst_gpu_read_verdict, r.verdict, __ATOMIC_RELEASE);
}
}

void amethyst_gpu_read_start(void) {
    static bool started;
    if (started) return;
    started = true;
    unsigned value = 0, mode = 0;
    const int present = PE_parse_boot_argn("sheng-gpu-power", &value, sizeof value) ? 1 : 0;
    const int decision = gpb_boot_mode(present, value, 1u, &mode);   // max 1: this file runs mode 1 only
    if (decision == GPB_MODE_OFF) return;
    if (decision == GPB_MODE_REFUSED || mode != 1) {
        IOLog("AMETHYST GPU-READ: sheng-gpu-power=%u refused (G1 build: mode 1 only)\n", value);
        __atomic_store_n(&amethyst_gpu_read_verdict, -9, __ATOMIC_RELEASE);
        return;
    }
    thread_t thread = nullptr;
    if (kernel_thread_start(readThread, nullptr, &thread) == KERN_SUCCESS) thread_deallocate(thread);
    else __atomic_store_n(&amethyst_gpu_read_verdict, -8, __ATOMIC_RELEASE);
}
