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
#include <IOKit/IOLib.h>
#include <stdint.h>
#include "NativeAdrenoGpuContext.h"
#include "NativeAdrenoSubmit.h"
#include "NativeAdrenoRing.h"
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
}
}
