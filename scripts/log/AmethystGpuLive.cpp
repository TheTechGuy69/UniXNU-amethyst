// SPDX-License-Identifier: BSD-2-Clause-Patent
// G7f-1 (PLAN-gpu-G7f.md sections 8-9): the first user client. In the G7f-1 archive only; the probe calls every function here through a weak
// reference and only with amethyst-gpu-live=1 (absent = G7f-0 unchanged). check-gpu-chain.cpp stands in for this file on the host.
//  - amethyst_gpu_g7i_board: our G5b context becomes NativeAdrenoGpuContext.cpp's board context (decision 1). The file-static
//    board_gpu_context is made global in the pinned object by build-gpu-g7d3.py (llvm-objcopy --globalize-symbol, checked); the source is
//    unchanged. No device access: publish then turns table switching on (mode 1 here: no SCM aperture call, decision 2).
//  - amethyst_gpu_g7i_selftest: decision 3, the user CP_SMMU_TABLE_UPDATE check (see AmethystGpuG7d.h). Every device write it causes goes
//    through the context's io = the probe's fence: TTBR0 (process table, then the kernel's back), TLBIVAL/TLBIASID/TLBSYNC, the write pointer.
//  - amethyst_gpu_g7i_forward: lets AGXAccelerator forward backboardd's opens to native_adreno_new_user_client.
//  - amethyst_gpu_g7i_stats: the driver's counters for the live rows (memory reads only).
//  - amethyst_gpu_g7i_diag (G7f-1b, PLAN-gpu-G7f.md section 12): the driver's stall snapshot, ring log, the plugin's report and rows, the open
//    and client logs, printed when any of them changed since the last call (memory reads only).
#include <IOKit/IOLib.h>
#include <pexpert/pexpert.h>   // W5c A4: amethyst-webkit-lc bit 256
#include <stdint.h>
#include "NativeAdrenoGpuContext.h"
#include "NativeAdrenoSubmit.h"
#include "NativeAdrenoRing.h"
#include "NativeAdrenoDiag.h"
extern "C" {
#include "AdrenoPM4.h"
#include "AmethystGpuG7d.h"
#include "AmethystG8bWatch.h"   // G8b-2: the -816 rule and the plugin text lines
#include "AmethystSwitches.h"   // boot 1: the bits of amethyst-webkit-lc
// G8d boot 2 (PLAN-gpu-G8.md section 13.29 B0): iOS's display power request as the display archive's slot-229 override saw it (1 on,
// 0 off; absent before G8d2 = always on). While the display is off, no offer is expected: the -816 and silent rules rest and start over.
extern "C" volatile uint32_t native_legacy_display_power_state __attribute__((weak_import));
// W5c A4 (owner 2026-12-23; amethyst-webkit-lc bit 256): on the G8d2 base iOS's lock never reaches slot 229 (PLAN-gpu-G8 13.31), so the
// state above stays 1, and a lock followed by a tap on the dark screen gave a false -816 (A3: power at 397 s, powerstate0 at 397.5 s, -816
// for 398-419 s). iOS fades the brightness to the panel minimum (8) before every lock and raises it from there at the wake (A3 384.9 s and
// 394.1 s): with the bit that minimum counts as off too, for these judges only (the display and the panel are not touched).
extern "C" volatile int32_t native_panel_stats[16] __attribute__((weak_import));   // AmethystPanel.cpp: [11] the last level sent
static bool lockFadeOn() {
    static int cached = -1;
    if (cached < 0) {unsigned v = 0; cached = PE_parse_boot_argn("amethyst-webkit-lc", &v, sizeof v) && (v & 256) ? 1 : 0;}
    return cached == 1;
}
static uint32_t bootSwitches() {   // boot 1 (PLAN-min-boots.md)
    static uint32_t mask; static bool read;
    if (!read) {uint32_t v = 0; mask = PE_parse_boot_argn("amethyst-webkit-lc", &v, sizeof v) ? v : 0; read = true;}
    return mask;
}
extern "C" volatile uint64_t native_gop_gpu_completions __attribute__((weak_import));   // finished frames (NativeGOPPresenter.cpp)
static bool displayOff() {
    if (&native_legacy_display_power_state && !native_legacy_display_power_state) return true;
    return lockFadeOn() && &native_panel_stats && native_panel_stats[11] > 0 && native_panel_stats[11] <= 8;
}
}

// NativeAdrenoGpuContext.cpp's `static NativeAdrenoGpuContext *board_gpu_context`, globalized at archive time under its own (mangled) name.
extern NativeAdrenoGpuContext *amethyst_board_gpu_context __asm__("__ZL17board_gpu_context");
extern "C" {
extern volatile uint32_t amethyst_accel_forward;         // AmethystGpuAccelerator.cpp
extern volatile uint32_t amethyst_accel_opens[2];
extern volatile uint32_t amethyst_accel_forwarded[2];    // [0] forwarded calls, [1] of them refused by the driver
extern volatile uint32_t native_adreno_cp_aperture[4];   // NativeAdrenoPublish.cpp: [3] the table mode in use
extern volatile uint32_t native_adreno_table_switches[8];
extern volatile uint32_t native_adreno_recovery[8];
extern volatile uint32_t native_adreno_recovery_fault[5];
extern volatile uint32_t native_adreno_unstick[15];
extern volatile uint32_t native_adreno_snapshot[4];      // G7f-1c-a: [0] snapshots taken, [1] refused, [2] the refused register, [3] drains declined
extern volatile uint32_t native_adreno_mount_fail[4];    // NativeAdrenoPublish.cpp: [0] 1 no process VM (or the kernel open), 2 the core open with a VM, 3 the queue scope; [1] status; [3] count
void native_adreno_health(uint32_t out[8]);               // G7f-1c-a, NativeAdrenoPublish.cpp
extern volatile uint32_t native_adreno_wptr_diag[10];    // G7f-1d (NativeAdrenoSubmit.cpp): the early re-kick and what WPTR held
extern volatile uint32_t native_adreno_teardown[8];      // G7f-1d (NativeAdrenoPublish.cpp): failed teardowns and their retries
extern volatile uint32_t native_adreno_bo_alloc[7];      // G7f-1d (NativeAdrenoUserClient.cpp): BO allocations
extern volatile uint32_t native_adreno_deferred_frees[6];
extern unsigned int vm_page_wire_count, vm_page_free_count;   // the kernel's page counters, in its own page size (page_size: 4 KiB on this kernel)
// G7f-1e (PLAN-gpu-G7f.md section 24): the rest of the kernel's page counters, the compressor and the zone map, memory reads only, plus the two
// functions the jetsam snapshot uses for its zone fields (zalloc.c; JetsamEvent "largestZone", "zoneMapSize").
extern unsigned int vm_page_throttled_count, vm_page_anonymous_count, vm_page_internal_count, vm_page_active_count, vm_page_inactive_count,
    vm_page_speculative_count, vm_page_purgeable_count, memorystatus_available_pages;
extern uint32_t c_segment_pages_compressed;
extern int64_t c_segment_compressed_bytes;
void get_zone_map_size(uint64_t *current_size, uint64_t *capacity);
void get_largest_zone_info(char *zone_name, size_t zone_name_len, uint64_t *zone_size);
extern volatile uint32_t native_adreno_bo_live[5][8];   // G7f-1e (NativeAdrenoUserClient.cpp): live BO KiB by client slot
extern volatile uint32_t native_adreno_bo_size[2][8];   // G7f-1e: own BOs by size
extern volatile uint32_t native_adreno_map_wait[4] __attribute__((weak));   // G7f-1f: waits, timeouts, longest ms, timed-out 1 ms slices
extern volatile uint32_t native_adreno_map_refused_ms[8] __attribute__((weak));   // G7f-1g: each refused wait's length, the newest 8
extern volatile uint32_t native_adreno_map_outer[3] __attribute__((weak));       // G7f-2a: map waits outside the lock: waited, slow passes, longest ms
extern volatile uint32_t native_adreno_map_slow_ms[8] __attribute__((weak));    // G7f-2a: waits that passed after more than 500 ms, newest 8
extern char boot_progress_ext_wide[2][112];              // BootLog: copied into every 2 s slot round (survives a wrapped msgbuf)
extern volatile uint32_t native_adreno_stall[24];
extern volatile uint32_t native_adreno_stall_mem[59];
extern volatile uint32_t native_adreno_ring_log[4][116];
extern volatile uint32_t native_adreno_ring_log_count;
extern char native_adreno_metal_rows[][96];   // 48 rows, 64 from G7f-2b (native_adreno_metal_row_count)
extern const uint32_t native_adreno_metal_row_count __attribute__((weak));
extern volatile uint32_t native_adreno_metal_rows_seq;
uint32_t native_adreno_publish_stats(uint32_t *);

int amethyst_gpu_g7i_board(NativeAdrenoGpuContext *context) {
    if (!context || !context->ready() || amethyst_board_gpu_context) return -1;
    amethyst_board_gpu_context = context;
    return NativeAdrenoGpuContextObject() == context ? 0 : -2;
}
unsigned amethyst_gpu_g7i_mode(void) {return native_adreno_cp_aperture[3];}

void amethyst_gpu_g7i_selftest(NativeAdrenoGpuContext *context, NativeAdrenoSubmit *submit, const NativeAdrenoRingClock *clock, ag7i_self *r) {
    r->ran = 1;
    r->kernel_ttbr0 = context->vm()->ttbr0();
    NativeAdrenoProcessVm *space = nullptr;
    r->step = 1;
    IOReturn status = context->createVm(&space);
    if (!status) {r->step = 2; r->process_ttbr0 = space->vm()->ttbr0();}
    NativeAdrenoSubmitBuffer ib{};
    if (!status) {r->step = 3; status = context->probeBuffer(space, &ib.handle, &ib.iova, &ib.bytes);}   // scratch + 0xF00 in this table
    if (!status) {
        r->step = 4;
        volatile uint32_t *scratch = static_cast<volatile uint32_t *>(context->buffer(4).mapping());
        uint32_t header = 0;
        if (!scratch || AdrenoPM4Type7(0x53, 4, &header) != AdrenoPM4Success) status = kIOReturnInternalError;   // CP_SMMU_TABLE_UPDATE
        else {   // the ring's own layout (NativeAdrenoRing.cpp): TTBR0 low, TTBR0 high (ASID in bits 16..31), CONTEXTIDR 0, CONTEXTBANK 0
            scratch[0xF00 / 4] = header;
            scratch[0xF00 / 4 + 1] = static_cast<uint32_t>(r->kernel_ttbr0);
            scratch[0xF00 / 4 + 2] = static_cast<uint32_t>(r->kernel_ttbr0 >> 32);
            scratch[0xF00 / 4 + 3] = 0;
            scratch[0xF00 / 4 + 4] = 0;
            __asm__ volatile("dsb sy" ::: "memory");
            ib.bytes = 5 * 4;
        }
    }
    if (!status) {r->step = 5; status = submit->submit(space->vm(), &ib, 1, 0, &r->fence, clock);}   // mode 1: the CPU installs the process table
    if (!status) {r->step = 6; status = submit->waitAll(clock, 2000000);}
    if (!status) {r->step = 7; status = context->readTtbr0(&r->seen);}
    r->status = static_cast<uint32_t>(status);
    r->stop = ag7i_self_judge(r->status, r->kernel_ttbr0, r->process_ttbr0, r->seen);
    if (space && r->stop != AG7I_SELF_STUCK) {   // a stuck job keeps its table: no further wait
        IOReturn freed = submit->forgetVm(space->vm(), clock, 2000000);   // the kernel table back (TTBR0, ASID 2)
        if (!freed) freed = context->destroyVm(space);
        if (freed && r->stop == AG7I_SELF_IGNORED) {r->stop = AG7I_SELF_SETUP; r->status = static_cast<uint32_t>(freed); r->step = 8;}
    }
}
void amethyst_gpu_g7i_forward(unsigned on) {__atomic_store_n(&amethyst_accel_forward, on ? 1u : 0u, __ATOMIC_RELEASE);}
void amethyst_gpu_g7i_stats(ag7i_live *l) {
    l->served = amethyst_accel_opens[1];
    l->forwarded = amethyst_accel_forwarded[0];
    l->forward_refused = amethyst_accel_forwarded[1];
    l->refused = amethyst_accel_opens[0] - amethyst_accel_opens[1];
    l->switches_cpu = native_adreno_table_switches[1];
    l->live_vms = native_adreno_table_switches[4];
    l->faults = native_adreno_recovery_fault[0];
    l->hangs = native_adreno_recovery[0];
    l->stalls = native_adreno_unstick[0];
    l->stall3 = native_adreno_unstick[4];
    uint32_t h[8];
    native_adreno_health(h);
    l->ring_dead = h[0] || h[1];
    l->pending = native_adreno_teardown[4];
    l->leak_s = native_adreno_teardown[7];   // G7f-1d: the longest any dead client's connection stayed live
}
// G7f-1e (probe, AmethystGpuCxProbe.cpp): the power readings at the driver's hook
extern volatile uint32_t gG7kPower[4][AG7K_POWER_WORDS];
extern volatile unsigned gG7kPowerN[4], gG7kPowerDeaf[4], gG7kPowerRefused;
extern volatile unsigned gG7lMapPolls, gG7lMapStops;   // G7f-1g: the map idle (probe)
// G7f-1d item 1: two rows the boot log copies into every 2 s slot round, so the state survives a wrapped msgbuf. Memory reads only.
// G7f-1e: the kernel's page size (G7f-1d assumed 16 KiB, so its wired/free MiB were 4x the real ones on this 4 KiB kernel).
static unsigned g7kMiB(unsigned pages) {return static_cast<unsigned>((static_cast<uint64_t>(pages) * page_size) >> 20);}
extern "C" unsigned amethyst_free_mib(void) {return g7kMiB(vm_page_free_count);}   // gr2: the capture's board row (AmethystGpuCxProbe.cpp, weak there)
static unsigned g7kKiBtoMiB(uint64_t kib) {return static_cast<unsigned>(kib >> 10);}
struct g7kMem {unsigned pool, sys, imp, peak, made, freed, imports, imports_freed; uint64_t zone, zone_map, zone_cap; char zname[40];};
static void g7kMemRead(g7kMem *m) {   // the five slots summed (the peak: the highest of any slot), the zone figures
    *m = {};
    for (unsigned i = 0; i < 5; ++i) {
        const volatile uint32_t *b = native_adreno_bo_live[i];
        m->pool += b[0]; m->sys += b[1]; m->imp += b[2]; if (b[3] > m->peak) m->peak = b[3];
        m->made += b[4]; m->freed += b[5]; m->imports += b[6]; m->imports_freed += b[7];
    }
    get_zone_map_size(&m->zone_map, &m->zone_cap);
    get_largest_zone_info(m->zname, sizeof m->zname, &m->zone);
}
// G7f-2i (PLAN-gpu-G7f.md section 53): GPU memory by client at 30/120/300 s: each stats slot (0 the render server, 1..3 the next live
// connections, named from the driver's client log) and the shared overflow row 4 (every connection past the third), pool + system + imported
// MiB live and the slot's peak; the total; and the board's client records past the 8th are not named (the opener lines are).
extern "C" void amethyst_gpu_g7f2i_memory(unsigned t) {
    char line[5 * 44 + 1] = {};
    size_t used = 0;
    uint64_t total = 0;
    for (unsigned i = 0; i < 5; ++i) {
        const volatile uint32_t *b = native_adreno_bo_live[i];
        const uint64_t kib = static_cast<uint64_t>(b[0]) + b[1] + b[2];
        total += kib;
        const char *who = i == 4 ? "overflow" : "-";
        for (const NativeAdrenoClientRecord &c : native_adreno_client_log) if (i < 4 && c.name[0] && c.slot == i) who = c.name;
        const int n = snprintf(line + used, sizeof line - used, " %u:%.16s %u/%u", i, who, g7kKiBtoMiB(kib), g7kKiBtoMiB(b[3]));
        if (n < 0 || static_cast<size_t>(n) >= sizeof line - used) break;
        used += static_cast<size_t>(n);
    }
    IOLog("AMETHYST GPU-CX: g7f2i t=%u s gpu memory MiB (live/peak):%s; total %u\n", t, line, g7kKiBtoMiB(total));
}
// G7f-2k (PLAN-gpu-G7f.md section 57): are a finished client's GPU buffers freed? Once a second: each named client record's row while it is
// live (the driver sets the row to 0xff when the close finishes, so it is remembered here). When its close count grows, the row's live KiB and
// made/freed counts are logged at once and 5 s later; a row another live client took meanwhile, or the shared row 4, is marked so. At 300 s a
// summary: closes seen, rows that drained to 0, and the KiB the rest kept. Memory reads only.
static uint32_t g7f2kRowLive(unsigned row) {
    const volatile uint32_t *b = native_adreno_bo_live[row < 4 ? row : 4];
    return b[0] + b[1] + b[2];
}
static const char *g7f2kRowOwner(unsigned row, unsigned except) {
    for (unsigned i = 0; i < 8; ++i) if (i != except && native_adreno_client_log[i].name[0] && native_adreno_client_log[i].slot == row) return native_adreno_client_log[i].name;
    return nullptr;
}
extern "C" void amethyst_gpu_g7f2k_closes(unsigned t) {
    static ag7f2k_rec rec[8];
    static uint32_t atClose[8];
    static bool ready;
    static unsigned seen, drained, kept, keptKiB;
    if (!ready) {for (ag7f2k_rec &r : rec) ag7f2k_init(&r); ready = true;}
    for (unsigned i = 0; i < 8; ++i) {
        const NativeAdrenoClientRecord &c = native_adreno_client_log[i];
        if (!c.name[0]) continue;
        uint32_t r = AG7F2K_UNSEEN;
        if (ag7f2k_close(&rec[i], c.slot, c.closes, t, &r)) {
            ++seen;
            if (r <= 4u) {
                const volatile uint32_t *b = native_adreno_bo_live[r];
                atClose[i] = g7f2kRowLive(r);
                const char *other = r < 4u ? g7f2kRowOwner(r, i) : nullptr;
                IOLog("AMETHYST GPU-CX: g7f2k close: %.16s row %u at t=%u s: live %u KiB (pool %u system %u imported %u); made %u freed %u, imports %u freed %u%s%.16s\n",
                      c.name, r, t, atClose[i], b[0], b[1], b[2], b[4], b[5], b[6], b[7], r == 4u ? "; shared row" : other ? "; row taken by " : "", other ? other : "");
            } else {
                IOLog("AMETHYST GPU-CX: g7f2k close: %.16s at t=%u s, row not seen while live\n", c.name, t);
            }
        }
        if (ag7f2k_due(&rec[i], t, &r)) {
            const uint32_t live = g7f2kRowLive(r);
            const char *other = r < 4u ? g7f2kRowOwner(r, 0xffu) : nullptr;
            const volatile uint32_t *b = native_adreno_bo_live[r];
            IOLog("AMETHYST GPU-CX: g7f2k close +5 s: %.16s row %u live %u KiB (was %u); made %u freed %u%s%.16s\n", c.name, r, live, atClose[i], b[4], b[5],
                  r == 4u ? "; shared row" : other ? "; owner now " : "; row unowned", other ? other : "");
            if (r < 4u && !other) {if (live == 0) ++drained; else {++kept; keptKiB += live;}}
        }
    }
    if (t == 300u) IOLog("AMETHYST GPU-CX: g7f2k closes t=300 s: %u seen; unowned rows drained to 0: %u; kept: %u rows %u KiB\n", seen, drained, kept, keptKiB);
}
void amethyst_gpu_g7i_slot(const ag7i_live *l, unsigned t, int verdict, const volatile unsigned *sync, const volatile unsigned *twice) {
    uint32_t h[8];
    native_adreno_health(h);
    const volatile uint32_t *w = native_adreno_wptr_diag, *td = native_adreno_teardown, *bo = native_adreno_bo_alloc;
    uint32_t closed = 0;
    const uint32_t opened = native_adreno_publish_stats(&closed);
    // G7f-1e: every other 2 s the rows carry the power readings ([pwr]) and the memory picture ([mem]) instead; the boot log copies a round every
    // 2 s, so each kind reaches the slots every 4 s.
    if ((t >> 1) & 1u) {
        snprintf(boot_progress_ext_wide[0], sizeof boot_progress_ext_wide[0], "[pwr] t%u n%u/%u/%u/%u d%u/%u r%u h%08x/%08x/%08x s%08x/%08x/%08x",
                 t, gG7kPowerN[0], gG7kPowerN[1], gG7kPowerN[2], gG7kPowerN[3], gG7kPowerDeaf[0], gG7kPowerDeaf[1], gG7kPowerRefused,
                 gG7kPower[0][0], gG7kPower[0][2], gG7kPower[0][AG7K_POWER_DEAF], gG7kPower[1][0], gG7kPower[1][2], gG7kPower[1][AG7K_POWER_DEAF]);
        g7kMem m;
        g7kMemRead(&m);
        // G7f-1f: mw<waits>/<timed out> l<longest ms> (the map waits for a zombie's fence; a timeout is a refused map). The zone name loses its
        // "kalloc.type." prefix to make room.
        const char *zn = m.zname;
        {static const char pre[] = "kalloc.type."; unsigned i = 0; while (i < 12 && zn[i] == pre[i]) ++i; if (i == 12) zn += 12;}
        const volatile uint32_t *mw = &native_adreno_map_wait ? native_adreno_map_wait : nullptr;
        snprintf(boot_progress_ext_wide[1], sizeof boot_progress_ext_wide[1], "[mem] t%u L%u/%u/%u pk%u fr%u/%u Z%.12s %u/%u th%u cp%u/%u mw%u/%u l%u",
                 t, g7kKiBtoMiB(m.pool), g7kKiBtoMiB(m.sys), g7kKiBtoMiB(m.imp), g7kKiBtoMiB(m.peak), m.freed, m.imports_freed, zn,
                 static_cast<unsigned>(m.zone >> 20), static_cast<unsigned>(m.zone_map >> 20), g7kMiB(vm_page_throttled_count),
                 g7kMiB(c_segment_pages_compressed), static_cast<unsigned>(c_segment_compressed_bytes >> 20), mw ? mw[0] : 0u, mw ? mw[1] : 0u, mw ? mw[2] : 0u);
        return;
    }
    snprintf(boot_progress_ext_wide[0], sizeof boot_progress_ext_wide[0],
             "[gpu] t%u v%d p%u%u f%u/%u o%u st%u s3%u hg%u sn%u/%u ek%u ok%u lost%u nr%u off%u s1%u %s%u/%u",
             t, verdict, h[0], h[1], h[2], h[3], h[4], l->stalls, l->stall3, l->hangs, native_adreno_snapshot[0], native_adreno_snapshot[1],
             w[0], w[1], w[2], w[3], w[8], w[9], twice ? "tw" : "ws", twice ? twice[0] : sync ? sync[0] : 0, twice ? twice[1] : sync ? sync[1] : 0);
    snprintf(boot_progress_ext_wide[1], sizeof boot_progress_ext_wide[1],
             "[gpu] t%u v%d c%u/%u pd%u old%u max%u tf%u/%x/%u bo%u/%u %uM fl%x %uK df%u wired%uM free%uM",
             t, verdict, opened, closed, td[4], td[6], td[7], td[0], td[1], td[2], bo[0], bo[1], bo[6], bo[2], bo[3],
             native_adreno_deferred_frees[3], g7kMiB(vm_page_wire_count), g7kMiB(vm_page_free_count));
}

// G7f-1b: one dump when anything changed. why: 0 periodic (every 10 s), 1 a stuck job, 2 the end of the verdict window, 3 (G7f-1c-a) the ring dead.
static uint64_t g7iMix(uint64_t h, uint32_t v) {return (h ^ v) * 1099511628211ull;}
static void g7iWords(const char *what, const volatile uint32_t *w, unsigned n) {
    for (unsigned i = 0; i < n; i += 12) {
        char line[12 * 9 + 1] = "";
        unsigned at = 0;
        for (unsigned j = i; j < n && j < i + 12; ++j) at += static_cast<unsigned>(snprintf(line + at, sizeof line - at, " %08x", w[j]));
        IOLog("AMETHYST GPU-CX: g7f1b %s[%u]:%s\n", what, i, line);
    }
}
// G8b-1 (PLAN-gpu-G8.md §13.7, KB-1 probe): the driver's per-connection status rows (NativeAdrenoStatusLog.h), from the watcher every second
// (AmethystGpuCxProbe.cpp); not tied to the g7f1b dump, which the W3 diet runs only at 0 and 300 s. A row is printed when its error count
// changed (checked every 5 s) and, for timeouts only, at most once a minute. Times: the driver's clock in ms (uptime, the same base as the
// presenter's [g8x] t= and the touch phase rows' t=).
extern "C" bool native_adreno_fences(uint32_t *, uint32_t *) __attribute__((weak));
// G8b-2: the display presenter's offer count and the touch driver's press count (other archives; weak: 0 without them), and the frozen
// second the judge reads (NativeGOPPresenter.cpp logRow: -816).
extern "C" uint64_t amethyst_g8_offers(void) __attribute__((weak));
extern "C" {extern volatile uint32_t amethyst_touch_presses __attribute__((weak));}
extern "C" {volatile uint32_t amethyst_g8b_frozen;}
extern "C" int native_adreno_turn_snapshot(char *out, unsigned size, unsigned part);   // G8b-4: NativeAdrenoSubmit.cpp
// G8b-5: the XNU thread dump (patches/xnu/amethyst-thread-dump.patch; weak: host harnesses have none) and the presenter's overdue rows.
extern "C" void amethyst_threads_dump(const char *name, const char *why) __attribute__((weak));
extern "C" {extern volatile uint32_t native_gop_overdue_rows __attribute__((weak));}
extern "C" uint64_t (*native_adreno_vm_now_us)(void);   // NativeAdrenoVm.cpp: the driver clock the status rows use
#define G8B_DUMPS_MAX 10u   // every thread dump of the boot (each about 30-80 lines)
static unsigned g8bDumps;
static void g8bDump(const char *name, const char *why) {
    if (!&amethyst_threads_dump || g8bDumps >= G8B_DUMPS_MAX) return;
    ++g8bDumps;
    amethyst_threads_dump(name, why);
}
// G8b-5: the busy answers of a row by method ("sel:count@ms").
static void g8bBusyMethods(const NativeAdrenoStatusRow &r, char *out, size_t size) {
    size_t n = 0;
    out[0] = 0;
    for (unsigned k = 0; k < NASL_BUSY_METHODS && n < size; ++k) {
        if (!r.busy_count[k]) continue;
        const int w = snprintf(out + n, size - n, " %u:%u@%u", r.busy_selector[k], r.busy_count[k], r.busy_ms[k]);
        if (w <= 0) break;
        n += static_cast<size_t>(w);
    }
    if (!n) snprintf(out, size, " none");
}
extern "C" {extern struct NativeAdrenoTurnCost native_adreno_turn_costs[NAT_COSTS];}
// G8b-3: the second a printed text line first reported a lost device (-810, the judge reads it; 0 none).
extern "C" {volatile uint32_t amethyst_g8b_devlost;}
extern "C" int amethyst_gr_lost_expected(const char *) __attribute__((weak));   // AmethystGpuCxProbe.cpp
static void g8bLost(unsigned t, const char *who, const char *line) {
    if (amethyst_g8b_devlost || !g8b_text_lost(line)) return;
    if (amethyst_gr_lost_expected && amethyst_gr_lost_expected(who)) {   // GR-1b: the process whose hung job cost it its device: that is what a ban does
        IOLog("AMETHYST G8: g8b expected lost device at %u s: %s (banned after its hang)\n", t, who);
        return;
    }
    amethyst_g8b_devlost = t ? t : 1u;
    IOLog("AMETHYST G8: g8b fail -810 at %u s: %s reports a lost device: %s\n", t, who, line);
}
extern "C" void amethyst_g8b_status(unsigned t) {
    // b0, every second: the driver's stall snapshot looked up the faulting address (NativeAdrenoSubmit.cpp native_adreno_far_buffer). G8b-2:
    // only a snapshot that met an SMMU fault (FSR non-zero) is printed; G8b-1 printed fault-free stall snapshots (FAR 0), which say nothing.
    // G8b-3: only an FSR with a fault bit (AmethystG8bWatch.h g8b_far_fault; G8b-2's latched 0x400 is none).
    static uint32_t farShown, farQuiet;
    if (native_adreno_far_buffer[0] != farShown) {
        farShown = native_adreno_far_buffer[0];
        const volatile uint32_t *f = native_adreno_far_buffer;
        if (g8b_far_fault(f[11])) {
            const void *vm = reinterpret_cast<const void *>(static_cast<uintptr_t>(static_cast<uint64_t>(f[10]) << 32 | f[9]));
            IOLog("AMETHYST GPU-CX: g8b far t=%u s: snapshot %u fsr %08x far %08x%08x, job's address space %s: %s handle %u base %08x%08x %u KiB "
                  "owner context %u; vm next handle %u\n", t, f[0], f[11], f[13], f[12], native_adreno_vm_owner(vm),
                  f[1] ? "buffer" : "no live buffer covers the address (never mapped or freed)", f[2], f[5], f[4], f[6], f[7], f[8]);
        } else ++farQuiet;
    }
    // The plugin's text lines, each once it reads the same on two consecutive seconds (AmethystG8bWatch.h): the render server's stream
    // (GPU8: status, formats, its render threads' stacks "BT<n>", G8b-2's freeze rows "FZ"/"FW"/"FB<n>"), the scanout client's line (GPU7)
    // at most every 10 s (it changes every fifth frame), and each other process's last line (its first problem: KB-1's refusal reason).
    {
        static G8bText report2, report, clients[8];
        static unsigned reportAt;
        if (g8bt_step(&report2, native_adreno_metal_diag.report2)) {
            IOLog("AMETHYST GPU-CX: g8b text t=%u s backboardd: %s\n", t, report2.shown);
            g8bLost(t, "backboardd", report2.shown);
        }
        if (t - reportAt >= 10u && g8bt_step(&report, native_adreno_metal_diag.report)) {
            reportAt = t;
            IOLog("AMETHYST GPU-CX: g8b text t=%u s scanout: %s\n", t, report.shown);
            g8bLost(t, "scanout", report.shown);
        }
        for (unsigned i = 0; i < 8; ++i) {
            const NativeAdrenoClientText &c = native_adreno_client_text[i];
            if (c.name[0] && g8bt_step(&clients[i], c.text)) {
                IOLog("AMETHYST GPU-CX: g8b text t=%u s %.19s: %s\n", t, c.name, clients[i].shown);
                char who[20] = {};
                for (unsigned k = 0; k + 1 < sizeof who && c.name[k]; ++k) who[k] = c.name[k];
                g8bLost(t, who, clients[i].shown);
            }
        }
    }
    const NativeAdrenoStatusLog &l = native_adreno_status_log;
    const uint32_t used = l.used < NASL_ROWS ? l.used : NASL_ROWS;
    // G8b-2 (-816): no new offer and no new GPU submission for 20 s while the owner pressed the screen (AmethystG8bWatch.h); once, then every
    // connection's row: what each process called last and when.
    {
        static G8bFreezePair freeze;
        const int newRule = (bootSwitches() & AMS_816) != 0;
        const uint64_t finished = &native_gop_gpu_completions ? native_gop_gpu_completions : 0;
        uint32_t submitted = 0, retired = 0;
        if (&native_adreno_fences) (void)native_adreno_fences(&submitted, &retired);
        const uint64_t offers = &amethyst_g8_offers ? amethyst_g8_offers() : 0;
        const uint32_t presses = &amethyst_touch_presses ? amethyst_touch_presses : 0;
        unsigned idle = 0, pressed = 0;
        const int fired = displayOff() ? (g8bf_pair_rest(&freeze), 0)   // G8d boot 2: rests while iOS has the display off, re-arms after the wake
                                       : g8bf_pair(&freeze, newRule, t, finished, offers, submitted, presses, &idle, &pressed);
        if (fired || t == 180u || (t && !(t % 300u)))   // f0-816: both rules' answers and the counting one's verdict
            IOLog("AMETHYST G8: [f816] t=%u s switch=%s frames finished %llu brought %llu; old rule %s (fired at %u s), new rule %s (fired at %u s); verdict=%d by the %s rule\n",
                  t, newRule ? "on" : "off", static_cast<unsigned long long>(finished), static_cast<unsigned long long>(offers), freeze.old_rule.armed ? "armed" : "waits",
                  freeze.old_at, freeze.new_rule.armed ? "armed" : "waits", freeze.new_at,
                  (newRule ? freeze.new_at : freeze.old_at) ? -816 : (newRule ? freeze.new_rule.armed : freeze.old_rule.armed) ? 1 : 0, newRule ? "new" : "old");
        if (fired == 1) {
            amethyst_g8b_frozen = t;
            IOLog("AMETHYST G8: g8b fail -816 at %u s: UI frozen: no display offer and no GPU submission for %u s while the screen was pressed %u times "
                  "(offers %llu, last fence submitted %u retired %u)\n", t, idle, pressed, static_cast<unsigned long long>(offers), submitted, retired);
            for (uint32_t i = 0; i < used; ++i) {
                const NativeAdrenoStatusRow &r = l.rows[i];
                char methods[96];
                g8bBusyMethods(r, methods, sizeof methods);
                IOLog("AMETHYST G8: g8b frozen conn %u %.19s: last call at %u ms (sel %u), calls %u; timeouts %u (last sel %u at %u ms); errors %u (last sel %u status %x at %u ms); busy %u by method%s\n",
                      i, r.name, r.last_call_ms, r.last_call_selector, r.calls, r.timeouts, r.last_timeout_selector, r.last_timeout_ms, r.errors, r.last_selector, r.last_status, r.last_ms,
                      r.busy, methods);
            }
            // G8b-4: the GPU's turns at the freeze (NativeAdrenoSubmit.cpp): owner, drain, waiters, the jobs not done yet.
            char turn[480];
            for (unsigned part = 0; part < 2; ++part)
                if (native_adreno_turn_snapshot(turn, sizeof turn, part) > 0) IOLog("AMETHYST G8: g8b frozen %s\n", turn);
            g8bDump("backboardd", "-816");   // G8b-5: where the render server's and SpringBoard's threads are
            g8bDump("SpringBoard", "-816");
        }
    }
    // G8b-5: the render server's threads at each new overdue swap row (the dump budget bounds them), and a process that went silent.
    {
        static uint32_t overdueSeen;
        const uint32_t overdue = &native_gop_overdue_rows ? native_gop_overdue_rows : 0;
        if (overdue != overdueSeen) {overdueSeen = overdue; g8bDump("backboardd", "overdue swap");}
        static G8bSilent silent[2];
        static const char *const who[2] = {"backboardd", "SpringBoard"};
        const uint32_t presses = &amethyst_touch_presses ? amethyst_touch_presses : 0;
        const uint32_t now_ms = native_adreno_vm_now_us ? static_cast<uint32_t>(native_adreno_vm_now_us() / 1000u) : 0u;   // the status log's clock
        for (unsigned k = 0; k < 2; ++k) {
            uint32_t calls = 0, last = 0;
            for (uint32_t i = 0; i < used; ++i) {
                const NativeAdrenoStatusRow &r = l.rows[i];
                if (strncmp(r.name, who[k], sizeof r.name)) continue;
                calls += r.calls;
                if (r.last_call_ms > last) last = r.last_call_ms;
            }
            if (displayOff()) {const uint32_t d = silent[k].dumps; silent[k] = G8bSilent{}; silent[k].dumps = d; continue;}   // G8d boot 2: as -816 (dump budget kept)
            if (calls && now_ms && g8bs_step(&silent[k], calls, last, now_ms, presses)) {
                IOLog("AMETHYST G8: g8b silent t=%u s: %s made no GPU driver call for %u ms while the screen was pressed (last call at %u ms)\n", t, who[k], now_ms - last, last);
                g8bDump(who[k], "silent 5 s");
            }
        }
    }
    // G8b-3 (NativeAdrenoBusy.h): a submit that got a real error instead of busy, at once (every second).
    {
        static uint64_t realShown;
        const volatile uint64_t *b = native_adreno_busy;
        const uint64_t real = b[3] + b[4];
        if (real != realShown) {
            realShown = real;
            IOLog("AMETHYST G8: g8b busy error t=%u s: %s; a real error answered at %llu ms (completed fence %llu, last submitted %llu); hangs %llu starved %llu\n", t, b[10] == 4 ? "a switch waited 5000 ms in total (starved)" : "no GPU progress for 2000 ms (hang)",
                  static_cast<unsigned long long>(b[7]), static_cast<unsigned long long>(b[8]), static_cast<unsigned long long>(b[9]),
                  static_cast<unsigned long long>(b[3]), static_cast<unsigned long long>(b[4]));
        }
    }
    // KB-1: a row at its first error at once, after that at most every 30 s while its errors grow; timeouts alone once a minute.
    // G8b-3: busy answers like timeouts (once a minute).
    static uint32_t errorsShown[NASL_ROWS], timeoutsShown[NASL_ROWS], busyShown[NASL_ROWS], shownAt[NASL_ROWS], overflowShown;
    if (t % 5u) return;
    for (uint32_t i = 0; i < used; ++i) {
        const NativeAdrenoStatusRow &r = l.rows[i];
        const bool first = r.errors && !errorsShown[i];
        const bool errors = r.errors != errorsShown[i] && (first || t - shownAt[i] >= 30u);
        const bool timeouts = (r.timeouts != timeoutsShown[i] || r.busy != busyShown[i]) && t - shownAt[i] >= 60u;
        if (!errors && !timeouts) continue;
        errorsShown[i] = r.errors;
        timeoutsShown[i] = r.timeouts;
        busyShown[i] = r.busy;
        shownAt[i] = t;
        char methods[96];   // G8b-5: busy by method, the latest call's method
        g8bBusyMethods(r, methods, sizeof methods);
        IOLog("AMETHYST GPU-CX: g8b status t=%u s conn %u %.19s: first sel %u status %x at %u ms; last sel %u status %x at %u ms; errors %u "
              "timeouts %u (last sel %u at %u ms) busy %u (last at %u ms; by method%s) calls %u (last at %u ms, sel %u)\n", t, i, r.name, r.first_selector, r.first_status, r.first_ms,
              r.last_selector, r.last_status, r.last_ms, r.errors, r.timeouts, r.last_timeout_selector, r.last_timeout_ms, r.busy, r.last_busy_ms, methods, r.calls,
              r.last_call_ms, r.last_call_selector);
    }
    // G8b-3: the busy totals once a minute when there were any (NativeAdrenoSubmit.cpp native_adreno_busy).
    if (!(t % 60u)) {
        const volatile uint64_t *b = native_adreno_busy;
        // G8b-4 (NativeAdrenoTurn.h): + waits for a turn, the display chosen first, the owner's quantum used while others waited, no slot
        if (b[0] || b[1] || b[2] || b[3] || b[4] || b[12] || b[13] || b[14] || b[15])
            IOLog("AMETHYST G8: g8b busy t=%u s: switch %llu ring %llu yield %llu turn-wait %llu display-first %llu quantum-kept %llu no-slot %llu; real errors: hang %llu starved %llu; streaks %llu longest %llu ms; running %llu\n", t, static_cast<unsigned long long>(b[0]), static_cast<unsigned long long>(b[1]), static_cast<unsigned long long>(b[2]),
                  static_cast<unsigned long long>(b[12]), static_cast<unsigned long long>(b[13]), static_cast<unsigned long long>(b[14]), static_cast<unsigned long long>(b[15]),
                  static_cast<unsigned long long>(b[3]), static_cast<unsigned long long>(b[4]), static_cast<unsigned long long>(b[5]),
                  static_cast<unsigned long long>(b[6] / 1000u), static_cast<unsigned long long>(b[11]));
        // G8b-4: the switch cost of the last 60 s per process: switches, the GPU-idle wait each switch took in total (all its tries;
        // log2 buckets: p50/p95 = the bucket's upper bound), the window's longest, submits and submits per switch.
        static uint64_t switchesShown[NAT_COSTS], submitsShown[NAT_COSTS];
        static uint32_t histShown[NAT_COSTS][NAT_BUCKETS];
        for (unsigned i = 0; i < NAT_COSTS; ++i) {
            NativeAdrenoTurnCost &c = native_adreno_turn_costs[i];
            if (!c.tag) continue;
            const uint64_t switches = c.switches - switchesShown[i], submits = c.submits - submitsShown[i];
            uint32_t hist[NAT_BUCKETS];
            for (unsigned k = 0; k < NAT_BUCKETS; ++k) {hist[k] = c.hist[k] - histShown[i][k]; histShown[i][k] = c.hist[k];}
            switchesShown[i] = c.switches; submitsShown[i] = c.submits;
            const uint64_t max = c.max_us; c.max_us = 0;
            if (!switches && !submits) continue;
            char name[9] = {}; memcpy(name, &c.tag, 8);
            const uint64_t p50 = nat_percentile(hist, 50), p95 = nat_percentile(hist, 95);
            IOLog("AMETHYST G8: g8b switch cost t=%u s %s: switches %llu, GPU-idle wait p50<=%llu.%llu p95<=%llu.%llu max %llu.%llu ms; submits %llu (%llu per switch)\n",
                  t, name, static_cast<unsigned long long>(switches), static_cast<unsigned long long>(p50 / 1000u), static_cast<unsigned long long>(p50 % 1000u / 100u),
                  static_cast<unsigned long long>(p95 / 1000u), static_cast<unsigned long long>(p95 % 1000u / 100u), static_cast<unsigned long long>(max / 1000u),
                  static_cast<unsigned long long>(max % 1000u / 100u), static_cast<unsigned long long>(submits),
                  static_cast<unsigned long long>(switches ? submits / switches : submits));
        }
    }
    if (!(t % 60u) && (l.overflow != overflowShown || farQuiet)) {
        overflowShown = l.overflow;
        IOLog("AMETHYST GPU-CX: g8b status t=%u s: %u calls beyond the %u rows (not recorded); %u fault-free stall snapshots so far\n", t, l.overflow,
              NASL_ROWS, farQuiet);
    }
}
// D0 survey (AmethystDramSurvey.cpp, stage d0 only): this weak empty default keeps every other stage's archive behaving as before.
extern "C" __attribute__((weak)) void amethyst_dram_survey(unsigned) {}
void amethyst_gpu_g7i_diag(unsigned t, unsigned why) {
    amethyst_dram_survey(t);
    static uint64_t last;
    static uint32_t last_rows = 0xffffffffu;
    const NativeAdrenoMetalDiag &d = native_adreno_metal_diag;
    uint32_t closed = 0;
    const uint32_t opened = native_adreno_publish_stats(&closed);
    uint64_t h = 1469598103934665603ull;
    for (unsigned i = 0; i < 15; ++i) h = g7iMix(h, native_adreno_unstick[i]);
    for (unsigned i = 0; i < 59; ++i) h = g7iMix(h, native_adreno_stall_mem[i]);
    const uint32_t counters[] = {native_adreno_ring_log_count, native_adreno_open_log_count, native_adreno_metal_rows_seq, d.opens, d.busy, d.bad, d.closes,
                                 d.reports, d.calls, d.last_status, d.inflight, d.marks_total, d.grants, opened, closed};
    for (uint32_t v : counters) h = g7iMix(h, v);
    uint32_t health[8];
    native_adreno_health(health);
    for (uint32_t v : health) h = g7iMix(h, v);
    for (unsigned i = 0; i < 4; ++i) h = g7iMix(g7iMix(h, native_adreno_snapshot[i]), native_adreno_mount_fail[i]);
    for (unsigned i = 0; i < 8; ++i) h = g7iMix(g7iMix(h, native_adreno_wptr_diag[i]), native_adreno_teardown[i]);
    for (unsigned i = 0; i < 7; ++i) h = g7iMix(h, native_adreno_bo_alloc[i]);
    for (unsigned i = 0; i < 5; ++i) for (unsigned j = 0; j < 8; ++j) h = g7iMix(h, native_adreno_bo_live[i][j]);   // G7f-1e
    for (unsigned i = 0; i < 4; ++i) h = g7iMix(g7iMix(h, gG7kPowerN[i]), gG7kPowerDeaf[i]);
    if (&native_adreno_map_wait) for (unsigned i = 0; i < 4; ++i) h = g7iMix(h, native_adreno_map_wait[i]);
    for (unsigned i = 0; i < sizeof d.report; ++i) h = g7iMix(h, static_cast<uint8_t>(d.report[i]) | static_cast<uint8_t>(d.report2[i]) << 8);
    if (h == last && why == 0) return;
    last = h;
    IOLog("AMETHYST GPU-CX: g7f1b dump t=%u s (%s): connections opened %u closed %u; diag opens %u busy %u bad %u closes %u reports %u calls %u last selector %u "
          "status %x inflight %u marks %u grants %u foreign %u (type %x) attach %u macf %x res %x type %x\n", t, why == 1 ? "stuck job" : why == 2 ? "window end" : why == 3 ? "ring dead" : why == 4 ? "client leak" : "changed",
          opened, closed, d.opens, d.busy, d.bad, d.closes, d.reports, d.calls, d.last_selector, d.last_status, d.inflight, d.marks_total, d.grants,
          d.foreign_opens, d.foreign_type, d.attach_status, d.chk_macf, d.chk_res, d.chk_type);
    IOLog("AMETHYST GPU-CX: g7f1b openers %.17s %.17s %.17s; starters %.17s %.17s %.17s; report \"%.64s\"; report2 \"%.64s\"\n", d.opener[0], d.opener[1],
          d.opener[2], d.starter[0], d.starter[1], d.starter[2], d.report, d.report2);
    IOLog("AMETHYST GPU-CX: g7f1c health: ring poisoned %u submit poisoned %u; fences last %u completed %u outstanding %u; hangcheck still %u hangs %u "
          "restart hook %u; snapshots %u refused %u (reg %03x) drains declined %u; mount fail %u status %x count %u\n", health[0], health[1], health[2],
          health[3], health[4], health[5], health[6], health[7], native_adreno_snapshot[0], native_adreno_snapshot[1], native_adreno_snapshot[2],
          native_adreno_snapshot[3], native_adreno_mount_fail[0], native_adreno_mount_fail[1], native_adreno_mount_fail[3]);
    IOLog("AMETHYST GPU-CX: g7f1d wptr: early kicks %u landed %u lost %u unreadable %u clock off %u cleared before 50 ms %u stage1 after kick %u; "
          "last wptr %x driver %x fence status %x\n", native_adreno_wptr_diag[0], native_adreno_wptr_diag[1], native_adreno_wptr_diag[2],
          native_adreno_wptr_diag[3], native_adreno_wptr_diag[8], native_adreno_wptr_diag[4], native_adreno_wptr_diag[9], native_adreno_wptr_diag[5],
          native_adreno_wptr_diag[6], native_adreno_wptr_diag[7]);
    IOLog("AMETHYST GPU-CX: g7f1d clients: teardown failed %u (last %x step %u) finished by retry %u pending %u retries %u oldest %u s longest %u s; "
          "bo made %u failed %u (last %x %u KiB) pool full %u system failed %u made %u MiB; deferred frees %u; wired %u MiB free %u MiB\n",
          native_adreno_teardown[0], native_adreno_teardown[1], native_adreno_teardown[2], native_adreno_teardown[3], native_adreno_teardown[4],
          native_adreno_teardown[5], native_adreno_teardown[6], native_adreno_teardown[7], native_adreno_bo_alloc[0], native_adreno_bo_alloc[1],
          native_adreno_bo_alloc[2], native_adreno_bo_alloc[3], native_adreno_bo_alloc[4], native_adreno_bo_alloc[5], native_adreno_bo_alloc[6],
          native_adreno_deferred_frees[3], g7kMiB(vm_page_wire_count), g7kMiB(vm_page_free_count));
    // G7f-1e (M2, M3, P1/P2): live BO memory by client slot (the slot of each client is in the "client" lines below), BO sizes, the kernel's
    // pages, compressor and zones, and the power readings at the driver's hook.
    for (unsigned i = 0; i < 5; ++i) {
        const volatile uint32_t *b = native_adreno_bo_live[i];
        if (b[4] || b[6]) IOLog("AMETHYST GPU-CX: g7f1e bo live slot %u: pool %u KiB system %u KiB imported %u KiB peak %u KiB; made %u freed %u; imports %u freed %u\n",
                                i, b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
    }
    IOLog("AMETHYST GPU-CX: g7f1e bo sizes (count/MiB) <=16K %u/%u <=64K %u/%u <=256K %u/%u <=1M %u/%u <=4M %u/%u <=16M %u/%u <=64M %u/%u >64M %u/%u\n",
          native_adreno_bo_size[0][0], native_adreno_bo_size[1][0], native_adreno_bo_size[0][1], native_adreno_bo_size[1][1], native_adreno_bo_size[0][2],
          native_adreno_bo_size[1][2], native_adreno_bo_size[0][3], native_adreno_bo_size[1][3], native_adreno_bo_size[0][4], native_adreno_bo_size[1][4],
          native_adreno_bo_size[0][5], native_adreno_bo_size[1][5], native_adreno_bo_size[0][6], native_adreno_bo_size[1][6], native_adreno_bo_size[0][7],
          native_adreno_bo_size[1][7]);
    {
        g7kMem m;
        g7kMemRead(&m);
        IOLog("AMETHYST GPU-CX: g7f1e vm (MiB): free %u wired %u active %u inactive %u speculative %u throttled %u anonymous %u internal %u purgeable %u; "
              "compressed pages %u in %u; available pages %u; page %u B; zone map %u of %u; largest zone %s %u\n",
              g7kMiB(vm_page_free_count), g7kMiB(vm_page_wire_count), g7kMiB(vm_page_active_count), g7kMiB(vm_page_inactive_count),
              g7kMiB(vm_page_speculative_count), g7kMiB(vm_page_throttled_count), g7kMiB(vm_page_anonymous_count), g7kMiB(vm_page_internal_count),
              g7kMiB(vm_page_purgeable_count), g7kMiB(c_segment_pages_compressed), static_cast<unsigned>(c_segment_compressed_bytes >> 20),
              memorystatus_available_pages, static_cast<unsigned>(page_size), static_cast<unsigned>(m.zone_map >> 20), static_cast<unsigned>(m.zone_cap >> 20),
              m.zname, static_cast<unsigned>(m.zone >> 20));
    }
    for (unsigned i = 0; i < 4; ++i) {
        static const char *const why_text[] = {"healthy", "early kick", "cleared", "stage 1"};
        const volatile uint32_t *p = gG7kPower[i];
        if (gG7kPowerN[i]) IOLog("AMETHYST GPU-CX: g7f1e power %s n %u deaf %u: rbbm %08x int0 %08x clk %08x p2s %08x rptr %08x wptr %08x 092a %08x cpint %08x | "
                                 "fence ctrl %08x status %08x cx busy %08x rpmh %08x\n", why_text[i], gG7kPowerN[i], gG7kPowerDeaf[i], p[0], p[1], p[2], p[3],
                                 p[4], p[5], p[6], p[7], p[8], p[9], p[10], p[11]);
    }
    if (gG7kPowerRefused) IOLog("AMETHYST GPU-CX: g7f1e power readings refused %u\n", gG7kPowerRefused);
    if (&native_adreno_map_wait)   // G7f-1f
        IOLog("AMETHYST GPU-CX: g7f1f map waits %u timed out %u longest %u ms; 1 ms slices timed out %u (each ran the stall handling)\n",
              native_adreno_map_wait[0], native_adreno_map_wait[1], native_adreno_map_wait[2], native_adreno_map_wait[3]);
    if (&native_adreno_map_refused_ms) {   // G7f-1g: the refused waits' lengths, oldest first, and the map idle's polls and stops
        const uint32_t n = native_adreno_map_wait[1], k = n < 8 ? n : 8;
        char ms[80]; unsigned at = 0; ms[0] = 0;
        for (uint32_t i = n - k; i < n && at + 8 < sizeof ms; ++i) at += snprintf(ms + at, sizeof ms - at, " %u", native_adreno_map_refused_ms[i % 8]);
        IOLog("AMETHYST GPU-CX: g7f1g refused map waits (ms, newest %u of %u):%s; map idle polls %u stops %u\n", k, n, k ? ms : " none", gG7lMapPolls,
              gG7lMapStops);
    }
    if (&native_adreno_map_outer && &native_adreno_map_slow_ms) {   // G7f-2a: the wait runs outside the lock; a refusal only after 2 s
        const uint32_t n = native_adreno_map_outer[1], k = n < 8 ? n : 8;
        char ms[80]; unsigned at = 0; ms[0] = 0;
        for (uint32_t i = n - k; i < n && at + 8 < sizeof ms; ++i) at += snprintf(ms + at, sizeof ms - at, " %u", native_adreno_map_slow_ms[i % 8]);
        IOLog("AMETHYST GPU-CX: g7f2a map waits outside the lock %u, longest %u ms; passed after >500 ms (refused before G7f-2a, newest %u of %u):%s\n",
              native_adreno_map_outer[0], native_adreno_map_outer[2], k, n, k ? ms : " none");
    }
    g7iWords("unstick", native_adreno_unstick, 15);
    g7iWords("stall", native_adreno_stall, 24);
    g7iWords("stall_mem", native_adreno_stall_mem, 59);
    const uint32_t n = native_adreno_ring_log_count;
    for (uint32_t k = n > 4 ? n - 4 : 0; k < n; ++k) {   // the last four submissions, oldest first: fence, start, end, words, then up to 36 ring words
        const volatile uint32_t *r = native_adreno_ring_log[k & 3];
        IOLog("AMETHYST GPU-CX: g7f1b ring fence %u start %u end %u words %u\n", r[0], r[1], r[2], r[3]);
        g7iWords("ring", r + 4, r[3] < 36 ? r[3] : 36);
    }
    const uint32_t opens = native_adreno_open_log_count;
    for (uint32_t k = opens > 8 ? opens - 8 : 0; k < opens; ++k) {
        const NativeAdrenoOpenRecord &o = native_adreno_open_log[k & 7];
        IOLog("AMETHYST GPU-CX: g7f1b open %u: %.20s type %x macf %x res %x attach %u foreign %u\n", k + 1, o.name, o.type, o.macf, o.res, o.attach, o.foreign);
    }
    for (const NativeAdrenoClientRecord &c : native_adreno_client_log)
        if (c.name[0]) IOLog("AMETHYST GPU-CX: g7f1b client %.20s opens %u refused %u closes %u slot %u peak %u MiB last refusal %x\n", c.name, c.opens,
                             c.refused, c.closes, c.slot, c.peak_mib, c.last_refusal);
    for (const NativeAdrenoClientText &c : native_adreno_client_text)
        if (c.name[0]) IOLog("AMETHYST GPU-CX: g7f1b text %.20s: \"%.64s\"\n", c.name, c.text);
    if (native_adreno_metal_rows_seq != last_rows) {   // the plugin's streamed rows (48; 64 from G7f-2b), only when it wrote again
        last_rows = native_adreno_metal_rows_seq;
        const unsigned row_count = &native_adreno_metal_row_count && native_adreno_metal_row_count == 64 ? 64 : 48;
        for (unsigned i = 0; i < row_count; ++i)
            if (native_adreno_metal_rows[i][0]) IOLog("AMETHYST GPU-CX: g7f1b row %u: %.96s\n", i, native_adreno_metal_rows[i]);
    }
}
}
