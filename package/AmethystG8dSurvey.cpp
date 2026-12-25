// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8d-0 survey (PLAN-gpu-G8.md §13.27, owner 2026-12-19): READ ONLY. Linked only in the G8d display archive (AMETHYST_G8D=1,
// build-native-legacy-display.py, which checks this object's imports); called from the presenter's 60 s row (NativeGOPPresenter.cpp
// amethyst_gpu_g8_row). Every device pointer here is `const volatile`: nothing is stored to a register. Rows "AMETHYST G8: [g8z] ...":
//  - every 60 s: the GPU driver's fence waits (native_adreno_wait_outer: waits, total us, idle pauses, longest us) and its cache
//    maintenance bytes (native_adreno_maint: imported, imported skipped, write-combined, cached, acquired, publishes, largest, cached count).
//    Weak: 0 without NativeAdreno.
//  - at 120 s and 420 s: the CPU clock state of the three EPSS domains (CpuFreqProbe.cpp's layout: ENABLE 0x0, DOMAIN_STATE 0x20 = L value of
//    19.2 MHz, PERF_STATE 0x320, LUT 0x100) and the display engine (DPU 9.2 at 0xae01000, upstream's window): VIG 0/1 source address +0x14 and
//    stride +0x24 (upstream's direct scanout read these on this SoC), then per INTF 0..3 (0x34000 + 0x1000 i; mainline dpu_hw_intf.c offsets,
//    unproven here): TIMING_ENGINE_EN 0x0, FRAME_LINE_COUNT_EN 0xa8, FRAME_COUNT 0xac, LINE_COUNT 0xb0, TEAR_CHECK_EN 0x280,
//    TEAR_INT_COUNT_VAL 0x294, TEAR_LINE_COUNT 0x2a8. For an INTF whose engine or tear check reads on: 16 line-count samples 1 ms apart and the
//    frame count over 1 s, so the host can tell whether option A (a scanline-timed copy) has a usable counter.
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <pexpert/pexpert.h>
#include <stdint.h>

extern "C" {
extern volatile uint64_t native_adreno_wait_outer[4] __attribute__((weak));
extern volatile uint64_t native_adreno_maint[8] __attribute__((weak));
void amethyst_g8d_survey(unsigned t);
}

namespace {
constexpr uint64_t kEpss[3] = {0x17d91000, 0x17d92000, 0x17d93000};
constexpr uint64_t kMdp = 0xae01000, kMdpSize = 0x8f000;
constexpr uint32_t kVig[2] = {0x4000, 0x6000};
constexpr uint32_t kIntf0 = 0x34000;
constexpr uint32_t kXoKHz = 19200, kGpllHalfKHz = 300000;

struct Window {IOMemoryMap *map; const volatile uint32_t *regs;};
Window mapRead(uint64_t base, uint64_t size) {
    IODeviceMemory *memory = IODeviceMemory::withRange(base, size);
    IOMemoryMap *map = memory ? memory->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (memory) memory->release();
    return {map, map ? reinterpret_cast<const volatile uint32_t *>(map->getVirtualAddress()) : nullptr};
}
void unmap(Window &w) {if (w.map) w.map->release(); w.map = nullptr; w.regs = nullptr;}
uint32_t rd(const volatile uint32_t *regs, uint32_t offset) {return regs[offset / 4];}
uint32_t lutKHz(uint32_t row) {return (row >> 30) ? kXoKHz * (row & 0xff) : kGpllHalfKHz;}
unsigned mib(uint64_t bytes) {return static_cast<unsigned>(bytes >> 20);}

void counters(unsigned t) {
    if (&native_adreno_wait_outer)
        IOLog("AMETHYST G8: [g8z] t=%u s fence waits %llu total %llu ms pauses %llu longest %llu us\n", t,
              static_cast<unsigned long long>(native_adreno_wait_outer[0]), static_cast<unsigned long long>(native_adreno_wait_outer[1] / 1000),
              static_cast<unsigned long long>(native_adreno_wait_outer[2]), static_cast<unsigned long long>(native_adreno_wait_outer[3]));
    if (&native_adreno_maint)
        IOLog("AMETHYST G8: [g8z] t=%u s cache maint MiB imported %u skipped %u wc %u cached %u acquired %u | publishes %llu largest %u KiB cached-n %llu\n",
              t, mib(native_adreno_maint[0]), mib(native_adreno_maint[1]), mib(native_adreno_maint[2]), mib(native_adreno_maint[3]),
              mib(native_adreno_maint[4]), static_cast<unsigned long long>(native_adreno_maint[5]), static_cast<unsigned>(native_adreno_maint[6] >> 10),
              static_cast<unsigned long long>(native_adreno_maint[7]));
}

void cpu(unsigned t) {
    for (unsigned d = 0; d < 3; ++d) {
        Window w = mapRead(kEpss[d], 0x1000);
        if (!w.regs) {IOLog("AMETHYST G8: [g8z] t=%u s cpu d%u: no map\n", t, d); continue;}
        const uint32_t enable = rd(w.regs, 0x0) & 1, state = rd(w.regs, 0x20) & 0xff, perf = rd(w.regs, 0x320);
        uint32_t top = 0, prev = 0, rows = 0, perfKHz = 0;
        for (uint32_t i = 0; i < 40; ++i) {
            const uint32_t khz = lutKHz(rd(w.regs, 0x100 + 4 * i));
            if (i && khz == prev) break;
            prev = khz; rows = i + 1;
            if (khz > top) top = khz;
            if (i == perf) perfKHz = khz;
        }
        IOLog("AMETHYST G8: [g8z] t=%u s cpu d%u enable %u runs %u MHz perf-state %u (%u MHz) top %u MHz lut %u rows\n", t, d, enable,
              state * kXoKHz / 1000, perf, perfKHz / 1000, top / 1000, rows);
        unmap(w);
    }
}

void display(unsigned t) {
    Window w = mapRead(kMdp, kMdpSize);
    if (!w.regs) {IOLog("AMETHYST G8: [g8z] t=%u s dpu: no map\n", t); return;}
    PE_Video video = {};
    const uint64_t console = PE_current_console(&video) ? 0 : static_cast<uint64_t>(video.v_baseAddr);
    for (unsigned v = 0; v < 2; ++v)
        IOLog("AMETHYST G8: [g8z] t=%u s dpu vig%u src %08x stride %u (console %llx)\n", t, v, rd(w.regs, kVig[v] + 0x14), rd(w.regs, kVig[v] + 0x24) & 0xffff,
              static_cast<unsigned long long>(console));
    for (unsigned i = 0; i < 4; ++i) {   // F1 (gr2c, for f2-flip): the four control paths; Linux dpu_10_2_milos.h (0x15000 + 0x1000 i) and dpu_hw_ctl.c
        const uint32_t c = 0x15000 + 0x1000 * i;
        IOLog("AMETHYST G8: [g8z] t=%u s dpu ctl%u layer0 %08x top %08x flush %08x intf-active %08x pipes %08x intf-flush %08x\n", t, i, rd(w.regs, c), rd(w.regs, c + 0x14), rd(w.regs, c + 0x18),
              rd(w.regs, c + 0xf4), rd(w.regs, c + 0xfc), rd(w.regs, c + 0x110));
    }
    for (unsigned i = 0; i < 4; ++i) {
        const uint32_t at = kIntf0 + 0x1000 * i;
        const uint32_t engine = rd(w.regs, at), counting = rd(w.regs, at + 0xa8), tear = rd(w.regs, at + 0x280);
        IOLog("AMETHYST G8: [g8z] t=%u s dpu intf%u engine %x count-en %x frames %u line %u | tear-en %x tear-count %x tear-line %u\n", t, i, engine,
              counting, rd(w.regs, at + 0xac), rd(w.regs, at + 0xb0), tear, rd(w.regs, at + 0x294), rd(w.regs, at + 0x2a8));
        if (!(engine & 1) && !(tear & 1)) continue;
        uint32_t lines[16], tears[16];
        for (unsigned k = 0; k < 16; ++k) {lines[k] = rd(w.regs, at + 0xb0); tears[k] = rd(w.regs, at + 0x2a8); IODelay(1000);}
        const uint32_t frames0 = rd(w.regs, at + 0xac), tear0 = rd(w.regs, at + 0x294);
        IOSleep(1000);
        const uint32_t frames1 = rd(w.regs, at + 0xac), tear1 = rd(w.regs, at + 0x294);
        IOLog("AMETHYST G8: [g8z] t=%u s dpu intf%u 1 s: frames +%u tear-count +%u | lines %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u | tear-lines %u %u %u %u "
              "%u %u %u %u\n", t, i, frames1 - frames0, tear1 - tear0, lines[0], lines[1], lines[2], lines[3], lines[4], lines[5], lines[6], lines[7], lines[8],
              lines[9], lines[10], lines[11], lines[12], lines[13], lines[14], lines[15], tears[0], tears[2], tears[4], tears[6], tears[8], tears[10], tears[12],
              tears[14]);
    }
    unmap(w);
}
}   // namespace

void amethyst_g8d_survey(unsigned t) {
    counters(t);
    if (t == 120 || t == 420) {cpu(t); display(t);}
}
