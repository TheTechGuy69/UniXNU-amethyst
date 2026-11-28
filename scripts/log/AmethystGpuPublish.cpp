// SPDX-License-Identifier: BSD-2-Clause-Patent
// G7d-3 (PLAN-gpu-G7d.md section 16): native_adreno_publish on our live VM, submit object, ring and timer, then upstream's rounds through the
// published service (GpuPowerProbe.cpp mode 17 steps 3-5: ucRound, ucBurst), as a kernel_task client. Kept apart from AmethystGpuCxProbe.cpp
// so check-gpu-chain.cpp can stand in for it on the host (NativeAdrenoPublish.cpp needs the real IOKit). Every device write still goes through
// the probe's offset fence (the ring and SMMU callbacks) and the driver's clock is the probe's zero clock.
// NativeAdrenoPublish.o is linked without its __mod_init_func (build-gpu-g7d3.py); its classes are constructed in the display probe's
// OSMetaClass window (AmethystDisplayOnlyProbe.cpp), which sets native_adreno_publish_classes.
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <stdint.h>
#include "NativeAdrenoUserClient.h"
#include "NativeAdrenoSubmit.h"
#include "NativeAdrenoRing.h"
#include "NativeAdrenoTimer.h"
#include "NativeAdrenoABI.h"
extern "C" {
#include "GpuPowerBoard.h"
#include "AdrenoPM4.h"
#include "AmethystGpuG7d.h"
IOReturn native_adreno_publish(NativeAdrenoVm *, NativeAdrenoSubmit *, NativeAdrenoRing *, const NativeAdrenoRingClock *, const NativeAdrenoTimer *,
                               const NativeAdrenoAbiDeviceInfo *, uint32_t, uint32_t);
IOService *native_adreno_published_service();
uint32_t native_adreno_publish_stats(uint32_t *);
extern volatile uint32_t native_adreno_table_switches[8];
extern volatile uint32_t native_adreno_publish_classes;   // AmethystDisplayOnlyProbe.cpp: 1 once NativeAdrenoPublish's classes were constructed
int amethyst_gpu_g7f_publish(NativeAdrenoVm *, NativeAdrenoSubmit *, NativeAdrenoRing *, const NativeAdrenoRingClock *, const NativeAdrenoTimer *,
                             const NativeAdrenoAbiDeviceInfo *, uint32_t, uint32_t, struct ag7f_result *);
void amethyst_gpu_g7f_rounds(struct ag7f_result *, int (*stopped)(void));

// What NativeAdrenoPublish.cpp imports that this board has no implementation of (as upstream's GpuPowerProbe.cpp, T51/T64): every call refused.
__attribute__((weak)) IOReturn native_gop_handoff_call(uint32_t, task_t, const void *, size_t, void *, size_t) {return kIOReturnUnsupported;}
__attribute__((weak)) IOMemoryDescriptor *native_gop_handoff_memory(void) {return nullptr;}
__attribute__((weak)) uint64_t native_ufs_import_blocks(void) {return 0;}
__attribute__((weak)) int native_ufs_import_read(uint64_t, uint32_t, void *) {return 0;}
}

namespace {
struct Steps {
    ag7f_result *r;
    int (*stopped)(void);
    bool operator()(IOReturn status) {
        ++r->steps;
        if (status == kIOReturnSuccess && !stopped()) return true;
        if (!r->stop) r->stop = stopped() ? AG7F_REFUSED : status == kIOReturnTimeout ? AG7F_TIMEOUT : AG7F_SETUP;
        if (!r->failed_step) {r->failed_step = r->steps; r->failed_status = static_cast<uint32_t>(status);}
        return false;
    }
};
IOReturn call(IOUserClient *uc, uint32_t method, const void *in, void *out) {   // upstream's ucCall
    IOExternalMethodArguments a{};
    a.version = kIOExternalMethodArgumentsCurrentVersion;
    a.selector = method;
    const size_t is = NativeAdrenoUserClient::inputSize(method), os = NativeAdrenoUserClient::outputSize(method);
    a.structureInput = is ? in : nullptr;
    a.structureInputSize = static_cast<uint32_t>(is);
    a.structureOutput = os ? out : nullptr;
    a.structureOutputSize = static_cast<uint32_t>(os);
    return uc->externalMethod(method, &a, nullptr, nullptr, nullptr);
}
unsigned writes(volatile uint32_t *w, uint64_t tgt, unsigned first, const uint32_t *values, unsigned count) {
    unsigned k = 0;
    for (unsigned i = 0; i < count; ++i) {
        uint32_t header = 0;
        if (AdrenoPM4Type7(GPB_CP_MEM_WRITE, 3, &header) != AdrenoPM4Success) return 0;
        const uint64_t at = tgt + 4ull * (first + i);
        w[k++] = header; w[k++] = static_cast<uint32_t>(at); w[k++] = static_cast<uint32_t>(at >> 32); w[k++] = values[i];
    }
    return k;
}
// One connection: two BOs (IB read-only, target read-write), CPU views through clientMemoryForType, then one round of three CP_MEM_WRITEs or the
// burst of 32; the connection is closed (drain, unmap, free). The matched words, or -1 when the test stopped (a stuck job stays as it is).
int round(ag7f_result *r, Steps &step, unsigned which, bool burst) {
    IOService *svc = native_adreno_published_service();
    IOUserClient *uc = nullptr;
    if (!step(svc ? svc->newUserClient(kernel_task, nullptr, GPB_UC_OPEN_TYPE, nullptr, &uc) : kIOReturnNotReady) || !uc) return -1;
    const uint64_t ib = burst ? 0x20040000ull : 0x20030000ull + 0x4000ull * which, tgt = ib + 0x1000;
    const NativeAdrenoAbiBoAlloc alloc{0x1000, 12, 0};
    uint64_t handle[2] = {};
    IOMemoryDescriptor *desc[2] = {};
    IOMemoryMap *map[2] = {};
    int matched = -1;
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
        IOOptionBits options = 0;
        if (ok) ok = step(uc->clientMemoryForType(cr.token, &options, &desc[i])) && desc[i];
        if (ok) {map[i] = desc[i]->createMappingInTask(kernel_task, 0, options); ok = step(map[i] ? kIOReturnSuccess : kIOReturnNoMemory);}
    }
    if (ok) {
        volatile uint32_t *iw = reinterpret_cast<volatile uint32_t *>(map[0]->getVirtualAddress());
        volatile uint32_t *tw = reinterpret_cast<volatile uint32_t *>(map[1]->getVirtualAddress());
        for (unsigned i = 0; i < 1024; ++i) tw[i] = 0xdeadbeefu;
        uint64_t fence = 0;
        for (unsigned j = 0; j < (burst ? 32u : 1u) && ok; ++j) {
            const uint32_t one = 0xb0000000u | j, three[3] = {0x0badc0deu, 0xfeed0000u | (0x10u + which), 0x600d0a81u};
            const unsigned dwords = burst ? writes(iw + 4 * j, tgt, j, &one, 1) : writes(iw, tgt, 0, three, 3);
            __asm__ volatile("dsb sy" ::: "memory");
            NativeAdrenoAbiSubmit s{};
            s.buffer_count = 1;
            s.buffers[0] = {handle[0], ib + (burst ? 16ull * j : 0), static_cast<uint64_t>(dwords) * 4};
            NativeAdrenoAbiSubmitReply sr{};
            ok = step(dwords ? kIOReturnSuccess : kIOReturnInternalError) && step(call(uc, NativeAdrenoMethodSubmit, &s, &sr));
            fence = sr.fence;
        }
        r->fence[burst ? 2 : which - 1] = fence;
        const NativeAdrenoAbiWaitFence wait{fence, 50000000ull};
        if (ok && step(call(uc, NativeAdrenoMethodWaitFence, &wait, nullptr))) {
            __asm__ volatile("dsb sy" ::: "memory");
            if (burst) {matched = 0; for (unsigned i = 0; i < 32; ++i) matched += tw[i] == (0xb0000000u | i);}
            else matched = (tw[0] == 0x0badc0deu) + (tw[1] == (0xfeed0000u | (0x10u + which))) + (tw[2] == 0x600d0a81u) + (tw[3] == 0xdeadbeefu);
        } else ok = false;
    }
    for (auto *m : map) if (m) m->release();
    for (auto *d : desc) if (d) d->release();
    if (ok) step(uc->clientClose());   // drains this client's jobs, unmaps (TLBIVAL + TLBSYNC through the fence) and frees its BOs
    uc->release();                     // a stuck job: no close, no further wait (decision 2); the connection object is dropped
    return ok ? matched : -1;
}
}   // namespace

int amethyst_gpu_g7f_publish(NativeAdrenoVm *vm, NativeAdrenoSubmit *submit, NativeAdrenoRing *ring, const NativeAdrenoRingClock *clock,
                             const NativeAdrenoTimer *timer, const NativeAdrenoAbiDeviceInfo *info, uint32_t in, uint32_t out, ag7f_result *r) {
    r->ran = 1;
    if (!native_adreno_publish_classes) {r->stop = AG7F_PUBLISH; r->publish_status = kIOReturnNotReady; return -1;}   // classes never constructed
    r->publish_status = static_cast<uint32_t>(native_adreno_publish(vm, submit, ring, clock, timer, info, in, out));
    r->switching = native_adreno_table_switches[6];
    r->service = native_adreno_published_service() != nullptr;
    if (r->publish_status || !r->service) {r->stop = AG7F_PUBLISH; return -1;}
    return 0;
}
void amethyst_gpu_g7f_rounds(ag7f_result *r, int (*stopped)(void)) {
    Steps step{r, stopped};
    r->matched[0] = r->matched[1] = r->burst = -1;
    r->matched[0] = round(r, step, 1, false);
    if (r->matched[0] >= 0) r->matched[1] = round(r, step, 2, false);
    if (r->matched[1] >= 0) r->burst = round(r, step, 3, true);
    uint32_t closed = 0;
    r->opened = native_adreno_publish_stats(&closed);
    r->closed = closed;
    if (!r->stop) r->stop = r->matched[0] == 4 && r->matched[1] == 4 && r->burst == 32 ? AG7F_OK : AG7F_WORDS;
}
