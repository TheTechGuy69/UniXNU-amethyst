// SPDX-License-Identifier: BSD-2-Clause-Patent
// Kernel side of AmethystRtc.h: amethyst-rtc=1 reads the PMIC RTC once and logs the raw counter; amethyst-epoch sets the wall clock
// (clock_set_calendar_microtime) whether or not that read worked. Both are shown on the firmware framebuffer. No RTC register is ever written: the
// platform expert has no RTC driver, so setting the calendar stays in the kernel. Started by amethyst_gpu_read_start() before the GPU's boot-arg
// decision, on its own thread.
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
extern "C" {
#include "AmethystRtc.h"
#include "AmethystGpuG5dScreen.h"
}

#define ART_SCREEN_DOWN 200u   // rows below the GPU stages' text band (y = 320), so the two never overwrite each other

extern "C" {
volatile int amethyst_rtc_verdict;   // 0 off or pending; AmethystRtc.h's code. Nothing else reads it: it gates nothing.
struct art_result amethyst_rtc_result;
void amethyst_rtc_start(void);
uint64_t amethyst_rtc_wall;                                       // what the clock was set to; 0 not set
void clock_set_calendar_microtime(clock_sec_t secs, clock_usec_t microsecs);      // XNU (kern/clock.h)
void clock_get_calendar_microtime(clock_sec_t *secs, clock_usec_t *microsecs);
}

#ifndef ART_MMIO_READ32
#define ART_MMIO_READ32(address) (*reinterpret_cast<volatile const uint32_t *>(address))
#define ART_MMIO_WRITE32(address, value) (*reinterpret_cast<volatile uint32_t *>(address) = (value))
#endif

namespace {
uintptr_t gCore, gObs;
uint32_t artCoreRead(void *, unsigned offset) {return offset <= ART_CORE_BYTES - 4u ? ART_MMIO_READ32(gCore + offset) : 0u;}
uint32_t artObsRead(void *, unsigned offset) {return offset <= ART_OBS_BYTES - 4u ? ART_MMIO_READ32(gObs + offset) : 0u;}
__attribute__((noinline)) void artObsWrite(void *, unsigned offset, uint32_t value) {   // the one store site; art_command asked the guard first
    if (offset > ART_OBS_BYTES - 4u) return;
    ART_MMIO_WRITE32(gObs + offset, value);
    __asm__ volatile("dsb sy" ::: "memory");
}
void artDelay(void *) {IODelay(1);}
IOMemoryMap *artMap(uint64_t physical, uint32_t bytes, IOOptionBits options) {
    IODeviceMemory *memory = IODeviceMemory::withRange(physical, bytes);
    if (!memory) return nullptr;
    IOMemoryMap *map = memory->map(options);
    memory->release();
    return map;
}
void artShow(const char *line1, const char *line2) {
    PE_Video v = {};
    if (PE_current_console(&v) || !v.v_baseAddr || v.v_depth != 32 || v.v_width > 16384 || v.v_height > 16384 || v.v_rowBytes > 0x40000) return;
    const uint64_t bytes = static_cast<uint64_t>(v.v_rowBytes) * v.v_height;
    if (!ag5s_fits(static_cast<uint32_t>(v.v_width), static_cast<uint32_t>(v.v_height), v.v_rowBytes, bytes) ||
        v.v_height < AG5S_Y + ART_SCREEN_DOWN + AG5S_HEIGHT)
        return;
    IOMemoryMap *map = artMap(v.v_baseAddr, static_cast<uint32_t>(bytes), kIOMapAnywhere | kIOMapWriteCombineCache);
    if (map && map->getVirtualAddress() && map->getLength() >= bytes) {
        volatile uint32_t *fb = reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress() + static_cast<uint64_t>(ART_SCREEN_DOWN) * v.v_rowBytes);
        ag5s_draw(fb, v.v_rowBytes, static_cast<uint32_t>(v.v_width), line1, line2);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    if (map) map->release();
}
void artThread(void *, wait_result_t) {
    art_result &r = amethyst_rtc_result;
    IOMemoryMap *core = artMap(ART_CORE_PHYS, ART_CORE_BYTES, kIOMapAnywhere | kIOMapReadOnly | kIOMapInhibitCache);
    IOMemoryMap *obs = artMap(ART_OBS_PHYS, ART_OBS_BYTES, kIOMapAnywhere | kIOMapInhibitCache);
    if (core && core->getVirtualAddress() && obs && obs->getVirtualAddress()) {
        gCore = static_cast<uintptr_t>(core->getVirtualAddress());
        gObs = static_cast<uintptr_t>(obs->getVirtualAddress());
        const art_io io = {nullptr, artCoreRead, artObsRead, artObsWrite, artDelay};
        art_run(&io, &r);
    } else {
        r.ran = 1;
        r.failed = ART_MAP;
    }
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    const int verdict = art_verdict(&r);
    uint64_t epoch = 0, wall = 0;
    if (!PE_parse_boot_argn("amethyst-epoch", &epoch, sizeof epoch)) epoch = 0;
    int clock_status = 0;                                             // 0 nothing, 1 set by the stamp, 2 by the offset; -157..-160 refused
    if (epoch) {                                                      // set first: nothing about the RTC read gates it
        clock_status = art_wall(epoch, &wall);
        if (!clock_status) {
            clock_sec_t before = 0, after = 0;
            clock_usec_t micro = 0;
            clock_get_calendar_microtime(&before, &micro);
            clock_set_calendar_microtime(static_cast<clock_sec_t>(wall), 0);
            clock_get_calendar_microtime(&after, &micro);
            amethyst_rtc_wall = wall;
            clock_status = 1;
            IOLog("AMETHYST RTC: calendar %llu -> %llu (stamp %llu)\n", static_cast<unsigned long long>(before), static_cast<unsigned long long>(after),
                  static_cast<unsigned long long>(epoch));
        }
    }
    uint64_t offset = 0;
    uint32_t floor = 0;
    char text[ART_OFFSET_TEXT + 2] = {};
    const int learned = !epoch && PE_parse_boot_arg_str("amethyst-rtc-offset", text, sizeof text) ? art_parse_offset(text, &offset, &floor) : -1;
    if (learned == 1) {clock_status = -160; IOLog("AMETHYST RTC: amethyst-rtc-offset=%s is not OOOOOOOOOO-FFFFFFFFFF: clock not set\n", text);}
    if (learned == 2) IOLog("AMETHYST RTC: no offset learned yet (placeholder): clock not set; boot once with boot-stamped.py, then rtc-learn.py\n");
    if (learned == 0) {   // unstamped: after the read, the counter is the time
        clock_status = verdict == 1 ? art_offset_wall(offset, floor, r.raw, &wall) : -159;
        if (clock_status == 0) {
            clock_sec_t before = 0, after = 0;
            clock_usec_t micro = 0;
            clock_get_calendar_microtime(&before, &micro);
            clock_set_calendar_microtime(static_cast<clock_sec_t>(wall), 0);
            clock_get_calendar_microtime(&after, &micro);
            amethyst_rtc_wall = wall;
            clock_status = 2;
            IOLog("AMETHYST RTC: calendar %llu -> %llu (offset %llu + counter %u, floor %u)\n", static_cast<unsigned long long>(before),
                  static_cast<unsigned long long>(after), static_cast<unsigned long long>(offset), r.raw, floor);
        } else if (clock_status == -158) IOLog("AMETHYST RTC: counter %u below the learned floor %u: the RTC restarted; boot once stamped to learn again\n", r.raw, floor);
    }
    // A stamped boot whose read passed is where an offset is learned: stamp - counter, with this counter as the floor (rtc-learn.py reads this line).
    if (clock_status == 1 && verdict == 1 && wall > r.raw)
        IOLog("AMETHYST RTC: learn amethyst-rtc-offset=%010llu-%010u\n", static_cast<unsigned long long>(wall - r.raw), r.raw);
    IOLog("AMETHYST RTC: spmi version=%08x apids=%u matches=%u apid=%u,%u used=%u status=%x first_status=%x polls=%u retried=%u\n", r.version, r.count,
          r.apid_matches, r.apids[0], r.apids[1], r.channel_index, r.status, r.first_status, r.polls, r.retried);
    IOLog("AMETHYST RTC: control=%02x raw=%u (%08x) lsb=%02x uptime_ms=%llu stores=%u refused=%u read=%d\n", r.control, r.raw, r.raw, r.lsb,
          static_cast<unsigned long long>(ns / 1000000u), r.stores, r.refused, verdict);
    IOLog("AMETHYST RTC: epoch=%llu wall=%llu clock=%d (%s) counter=%u uptime_ms=%llu\n", static_cast<unsigned long long>(epoch),
          static_cast<unsigned long long>(wall), clock_status, wall ? "clock set" : "clock not set", r.raw, static_cast<unsigned long long>(ns / 1000000u));
    char line1[AG5S_COLS + 1], line2[AG5S_COLS + 1];
    if (verdict == 1) snprintf(line1, sizeof line1, "RTC COUNTER %u", r.raw);
    else snprintf(line1, sizeof line1, "RTC READ FAIL %d", verdict);
    const unsigned day = static_cast<unsigned>(wall % 86400u);
    if (wall) snprintf(line2, sizeof line2, "UTC %02u-%02u-%02u %s", day / 3600u, day / 60u % 60u, day % 60u, clock_status == 2 ? "BY OFFSET" : "SET");
    else snprintf(line2, sizeof line2, "CLOCK NOT SET %d", clock_status);
    artShow(line1, line2);
    gCore = gObs = 0;
    if (core) core->release();
    if (obs) obs->release();
    __atomic_store_n(&amethyst_rtc_verdict, verdict, __ATOMIC_RELEASE);
}
}

void amethyst_rtc_start(void) {
    static bool started;
    if (started) return;
    started = true;
    unsigned value = 0;
    // G8c boot 2 (command line at its limit): without amethyst-rtc, an image that carries amethyst-rtc-offset= (every stamped one) runs the
    // reader as amethyst-rtc=1 would; an explicit amethyst-rtc=0 still turns it off.
    char implied[48];
    if (!PE_parse_boot_argn("amethyst-rtc", &value, sizeof value) && PE_parse_boot_arg_str("amethyst-rtc-offset", implied, sizeof implied)) value = 1;
    if (!value) return;
    if (value != 1) {IOLog("AMETHYST RTC: amethyst-rtc=%u refused (this build: 1)\n", value); return;}
    thread_t thread = nullptr;
    if (kernel_thread_start(artThread, nullptr, &thread) == KERN_SUCCESS) thread_deallocate(thread);
    else IOLog("AMETHYST RTC: no thread\n");
}
