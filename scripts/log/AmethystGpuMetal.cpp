// SPDX-License-Identifier: BSD-2-Clause-Patent
// G7e-1 (PLAN-gpu-G7e.md section 4): IOGPUFamily loaded, AGXAccelerator's classes constructed in a second OSMetaClass window (the display
// probe's first window runs before IOGPUFamily exists), the accelerator registered with the three properties; then the probe's report rows
// and the driver's hang counters. After upstream's publishMetal (GpuPowerProbe.cpp, mode 19), with OSKextRegisterBoardClasses (not in this
// kernel) replaced by preModLoad / static init / postModLoad, as AmethystDisplayOnlyProbe.cpp does. Kept apart from AmethystGpuCxProbe.cpp so
// check-gpu-chain.cpp can stand in for it on the host. No device access here.
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOPlatformExpert.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/c++/OSSymbol.h>
#include <mach/kmod.h>
#include <string.h>
#include <stdint.h>
#include "NativeAdrenoDiag.h"
extern "C" {
#include "AmethystGpuG7d.h"
extern "C" volatile uint32_t amethyst_accel_clients;   // AmethystGpuAccelerator.cpp
#include <pexpert/pexpert.h>
kern_return_t OSKextLoadKextWithIdentifier(const char *);
extern kmod_info_t g_kernel_kmod_info;
void amethyst_accel_static_init(void) __asm__("__GLOBAL__sub_I_AmethystGpuAccelerator.cpp");
IOService *amethyst_accel_allocate(void);
unsigned amethyst_accel_instance_size(void);
extern volatile uint32_t amethyst_accel_opens[2];
extern char amethyst_accel_opener[AG7G_OPENS][17];
extern uint32_t amethyst_accel_open_type[AG7G_OPENS];
// NativeAdrenoPublish.cpp (26c1da7): the MetalPluginName askers table (its struct is file-local there; same layout) and the recovery counters.
struct AmethystAskerRecord {char name[20]; uint32_t reads;};
extern struct AmethystAskerRecord native_adreno_metal_askers[12];
extern volatile uint32_t native_adreno_recovery[8];
extern volatile uint32_t native_adreno_recovery_fault[5];
int amethyst_gpu_g7g_load(void);
void amethyst_gpu_g7g_register(struct ag7g_result *);
void amethyst_gpu_g7g_report(struct ag7g_report *);
void amethyst_gpu_g7g_hang(struct ag7g_hang *);
}
static_assert(AG7G_ASKERS == 12, "the driver keeps twelve askers");

int amethyst_gpu_g7g_load(void) {return OSKextLoadKextWithIdentifier("com.apple.iokit.IOGPUFamily");}

void amethyst_gpu_g7g_register(ag7g_result *r) {
    r->stage = 2;
    const OSSymbol *name = OSSymbol::withCString("IOAcceleratorES");
    const OSMetaClass *parent = name ? OSMetaClass::getMetaClassWithName(name) : nullptr;
    if (name) name->release();
    r->parent_bytes = parent ? parent->getClassSize() : 0;
    if (!parent || r->parent_bytes != AG7G_PARENT_BYTES) {r->stop = AG7G_PARENT; r->status = kIOReturnNotFound; return;}
    void *window = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!window) {r->stop = AG7G_WINDOW; r->status = kIOReturnNoResources; return;}
    amethyst_accel_static_init();
    r->status = static_cast<uint32_t>(OSMetaClass::postModLoad(window));
    if (r->status) {r->stop = AG7G_WINDOW; return;}
    r->stage = 3;
    r->class_bytes = amethyst_accel_instance_size();
    if (r->class_bytes != AG7G_PARENT_BYTES) {r->stop = AG7G_OBJECT; r->status = kIOReturnInvalid; return;}
    IOService *accelerator = amethyst_accel_allocate();
    if (!accelerator) {r->stop = AG7G_OBJECT; r->status = kIOReturnNoMemory; return;}
    if (!accelerator->init()) {accelerator->release(); r->stop = AG7G_OBJECT; r->status = kIOReturnError; return;}
    // G7f-2d: the client list (amethyst-gpu-clients=2: + SpringBoard) for the forward and the sandbox grant
    unsigned clientsArg = 0;
    const unsigned clients = ag7f2d_clients(PE_parse_boot_argn("amethyst-gpu-clients", &clientsArg, sizeof clientsArg), clientsArg);
    __atomic_store_n(&amethyst_accel_clients, clients, __ATOMIC_RELEASE);
    for (unsigned i = 0; i < AG7G_PROPS; ++i)
        r->props += accelerator->setProperty(ag7g_props[i][0], i == 2 ? ag7f2d_grant(clients) : ag7g_props[i][1]) ? 1u : 0u;
    if (clients == 2u) IOLog("AMETHYST GPU-CX: g7f2d clients: %s forwarded to the driver and granted by the sandbox\n", ag7f2d_grant(clients));
    if (r->props != AG7G_PROPS) {accelerator->release(); r->stop = AG7G_OBJECT; r->status = kIOReturnNoMemory; return;}
    r->stage = 4;
    if (!accelerator->attach(IOService::getPlatform())) {accelerator->release(); r->stop = AG7G_ATTACH; r->status = kIOReturnNotAttached; return;}
    accelerator->registerService();
    r->registered = 1;
    r->stage = 5;
    r->stop = AG7G_OK;
}

void amethyst_gpu_g7g_report(ag7g_report *p) {
    const NativeAdrenoMetalDiag &d = native_adreno_metal_diag;
    p->property_reads = d.property_reads;
    p->name_reads = d.name_reads;
    memcpy(p->reader, d.reader[0], sizeof p->reader); p->reader[16] = 0;
    memcpy(p->name_reader, d.name_reader, sizeof p->name_reader); p->name_reader[16] = 0;
    p->refused = amethyst_accel_opens[0] - amethyst_accel_opens[1];
    p->served = amethyst_accel_opens[1];
    p->open_rows = amethyst_accel_opens[0] < AG7G_OPENS ? amethyst_accel_opens[0] : AG7G_OPENS;
    for (unsigned i = 0; i < p->open_rows; ++i) {
        memcpy(p->opener[i], amethyst_accel_opener[i], 17); p->opener[i][16] = 0;
        p->open_type[i] = amethyst_accel_open_type[i];
    }
    p->askers = 0;
    for (unsigned i = 0; i < AG7G_ASKERS && native_adreno_metal_askers[i].name[0]; ++i) {
        memcpy(p->asker[i], native_adreno_metal_askers[i].name, 20); p->asker[i][19] = 0;
        p->asker_reads[i] = native_adreno_metal_askers[i].reads;
        p->askers = i + 1;
    }
}

void amethyst_gpu_g7g_hang(ag7g_hang *h) {
    h->hangs = native_adreno_recovery[0];
    h->restarts = native_adreno_recovery[1];
    h->failed = native_adreno_recovery[2];
    h->guilty = native_adreno_recovery[6];
    h->kernel_vm = native_adreno_recovery[7];
    h->faults = native_adreno_recovery_fault[0];
}
