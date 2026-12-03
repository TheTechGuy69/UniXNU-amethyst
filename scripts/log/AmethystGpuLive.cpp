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
#include <stdint.h>
#include "NativeAdrenoGpuContext.h"
#include "NativeAdrenoSubmit.h"
#include "NativeAdrenoRing.h"
#include "NativeAdrenoDiag.h"
extern "C" {
#include "AdrenoPM4.h"
#include "AmethystGpuG7d.h"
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
extern unsigned int vm_page_wire_count, vm_page_free_count;   // the kernel's page counters (16 KiB pages)
extern char boot_progress_ext_wide[2][112];              // BootLog: copied into every 2 s slot round (survives a wrapped msgbuf)
extern volatile uint32_t native_adreno_stall[24];
extern volatile uint32_t native_adreno_stall_mem[59];
extern volatile uint32_t native_adreno_ring_log[4][116];
extern volatile uint32_t native_adreno_ring_log_count;
extern char native_adreno_metal_rows[48][96];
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
// G7f-1d item 1: two rows the boot log copies into every 2 s slot round, so the state survives a wrapped msgbuf. Memory reads only.
static unsigned g7kMiB(unsigned pages) {return static_cast<unsigned>((static_cast<uint64_t>(pages) * 16384u) >> 20);}
void amethyst_gpu_g7i_slot(const ag7i_live *l, unsigned t, int verdict, const volatile unsigned *sync) {
    uint32_t h[8];
    native_adreno_health(h);
    const volatile uint32_t *w = native_adreno_wptr_diag, *td = native_adreno_teardown, *bo = native_adreno_bo_alloc;
    uint32_t closed = 0;
    const uint32_t opened = native_adreno_publish_stats(&closed);
    snprintf(boot_progress_ext_wide[0], sizeof boot_progress_ext_wide[0],
             "[gpu] t%u v%d p%u%u f%u/%u o%u st%u s3%u hg%u sn%u/%u ek%u ok%u lost%u nr%u off%u s1%u ws%u/%u",
             t, verdict, h[0], h[1], h[2], h[3], h[4], l->stalls, l->stall3, l->hangs, native_adreno_snapshot[0], native_adreno_snapshot[1],
             w[0], w[1], w[2], w[3], w[8], w[9], sync ? sync[0] : 0, sync ? sync[1] : 0);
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
void amethyst_gpu_g7i_diag(unsigned t, unsigned why) {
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
    if (native_adreno_metal_rows_seq != last_rows) {   // the plugin's 48 streamed rows, only when it wrote again
        last_rows = native_adreno_metal_rows_seq;
        for (unsigned i = 0; i < 48; ++i)
            if (native_adreno_metal_rows[i][0]) IOLog("AMETHYST GPU-CX: g7f1b row %u: %.96s\n", i, native_adreno_metal_rows[i]);
    }
}
}
