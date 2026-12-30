// SPDX-License-Identifier: MIT
// G7e-1 (PLAN-gpu-G7e.md section 4, decision 2): the registry-visible accelerator for the original Metal discovery
// (IOServiceMatching("IOAcceleratorES") -> MetalPluginName -> /System/Library/Extensions/<name>.bundle). NativeAdreno 26c1da7's
// NativeAdrenoAccelerator.cpp (MIT) with one change: newUserClient forwards nothing. It records the opener's name and type and answers
// ag7g_open_answer (kIOReturnUnsupported for every type, the plugin's 0x4147 included); G7f puts the forward to native_adreno_new_user_client
// back. copyProperty counts readers as the driver does (native_adreno_note_property_read, NativeAdrenoPublish.cpp).
// The base is the original IOAcceleratorES of IOGPUFamily (UniXNU drivers/AdrenoMetal/OriginalAcceleratorABI.h); its constructor, destructor
// and metaclass are bound to the audited addresses of this kernel (build-gpu-g7e1.py). The static initializer is staged out of
// __mod_init_func and run by AmethystGpuMetal.cpp after IOGPUFamily has loaded, inside its own OSMetaClass window.
#include "OriginalAcceleratorABI.h"
#include <IOKit/IOUserClient.h>
#include <string.h>
#include "../../drivers/NativeMobileDisplay/NativeGOPGate.h"   // G8a: the hand-off open (0x4148) is backboardd's only
extern "C" {
#include "AmethystGpuG7d.h"
}

extern "C" void native_adreno_note_property_read(const char *);
#if __has_include("NativeAdrenoPluginChoice.h")   // g9a (absent in the driver trees of earlier stages): this process's own plugin name (retained), or nullptr
extern "C" OSObject *native_adreno_plugin_property(const char *);
#define OWN_ANSWER(key) if (OSObject *own = native_adreno_plugin_property(key)) return own;
#else
#define OWN_ANSWER(key)
#endif
extern "C" IOReturn native_adreno_new_user_client(IOService *, task_t, void *, UInt32, OSDictionary *, IOUserClient **, unsigned);
extern "C" void proc_selfname(char *, int);
extern "C" int proc_selfpid(void);
extern "C" {
// Opens seen: [0] how many, [1] answered with success (stays 0: decision 2); the first AG7G_OPENS openers and types.
volatile uint32_t amethyst_accel_opens[2];
// G7f-1 (PLAN-gpu-G7f.md section 8 item 3): set by the probe (amethyst_gpu_g7i_forward) only after the handover and the self-test passed. Then
// backboardd's opens (exact name) go to native_adreno_new_user_client, as upstream's NativeAdrenoAccelerator does; everyone else stays refused.
// amethyst_accel_forwarded: [0] forwarded calls, [1] of them the driver refused (the plugin's progress markers are such refusals).
volatile uint32_t amethyst_accel_forward;
volatile uint32_t amethyst_accel_clients = 1;   // G7f-2d: 1 backboardd, 2 + SpringBoard (AmethystGpuMetal.cpp sets it from amethyst-gpu-clients)
volatile uint32_t amethyst_accel_forwarded[2];
char amethyst_accel_opener[AG7G_OPENS][17];
struct ag7f2h_refused amethyst_accel_refused;   // G7f-2h: refused openers by name (AmethystGpuG7d.h ag7f2h_note)
volatile uint8_t amethyst_accel_refused_lock;
struct ag7f2j_watch amethyst_accel_watch;   // G7f-2j: backboardd's and SpringBoard's pids (under amethyst_accel_refused_lock)
struct ag7f2i_openers amethyst_accel_openers;   // G7f-2i: forwarded openers by name (under amethyst_accel_refused_lock)
uint32_t amethyst_accel_open_type[AG7G_OPENS];
volatile uint32_t amethyst_accel_handoff_refused;   // G8a: hand-off opens (type 0x4148) refused for a forwarded client that is not backboardd
}

class AGXAccelerator : public IOAcceleratorES {
    OSDeclareDefaultStructors(AGXAccelerator)
public:
    IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type, OSDictionary *properties, IOUserClient **handler) APPLE_KEXT_OVERRIDE;
    OSObject *copyProperty(const OSSymbol *key) const APPLE_KEXT_OVERRIDE;
    OSObject *copyProperty(const OSString *key) const APPLE_KEXT_OVERRIDE;
    OSObject *copyProperty(const char *key) const APPLE_KEXT_OVERRIDE;
};
OSDefineMetaClassAndStructors(AGXAccelerator, IOAcceleratorES)

IOReturn AGXAccelerator::newUserClient(task_t owningTask, void *securityID, UInt32 type, OSDictionary *properties, IOUserClient **handler)
{
    if (handler) *handler = nullptr;
    // Unlocked: a lost count is harmless; a row is claimed by its index.
    const uint32_t n = __atomic_fetch_add(&amethyst_accel_opens[0], 1u, __ATOMIC_RELAXED);
    if (n < AG7G_OPENS) {proc_selfname(amethyst_accel_opener[n], 17); amethyst_accel_open_type[n] = type;}
    char name[17] = {};
    proc_selfname(name, sizeof name);
    while (__atomic_test_and_set(&amethyst_accel_refused_lock, __ATOMIC_ACQUIRE)) {}   // G7f-2j: the exit watch
    ag7f2j_note_open(&amethyst_accel_watch, name, proc_selfpid());
    __atomic_clear(&amethyst_accel_refused_lock, __ATOMIC_RELEASE);
    if (__atomic_load_n(&amethyst_accel_forward, __ATOMIC_ACQUIRE) && ag7f2d_forwarded(name, __atomic_load_n(&amethyst_accel_clients, __ATOMIC_RELAXED))) {   // G7f-1, G7f-2d
        if (!ngg_open_allowed(name, type)) {__atomic_fetch_add(&amethyst_accel_handoff_refused, 1u, __ATOMIC_RELAXED); return kIOReturnNotPermitted;}
        __atomic_fetch_add(&amethyst_accel_forwarded[0], 1u, __ATOMIC_RELAXED);
        const IOReturn forwarded = native_adreno_new_user_client(this, owningTask, securityID, type, properties, handler, 0);
        if (forwarded == kIOReturnSuccess) __atomic_fetch_add(&amethyst_accel_opens[1], 1u, __ATOMIC_RELAXED);
        else __atomic_fetch_add(&amethyst_accel_forwarded[1], 1u, __ATOMIC_RELAXED);
        while (__atomic_test_and_set(&amethyst_accel_refused_lock, __ATOMIC_ACQUIRE)) {}   // G7f-2i
        ag7f2i_note(&amethyst_accel_openers, name, forwarded != kIOReturnSuccess);
        __atomic_clear(&amethyst_accel_refused_lock, __ATOMIC_RELEASE);
        return forwarded;
    }
    while (__atomic_test_and_set(&amethyst_accel_refused_lock, __ATOMIC_ACQUIRE)) {}   // G7f-2h
    ag7f2h_note(&amethyst_accel_refused, name);
    __atomic_clear(&amethyst_accel_refused_lock, __ATOMIC_RELEASE);
    const IOReturn answer = static_cast<IOReturn>(ag7g_open_answer(type));
    if (answer == kIOReturnSuccess) __atomic_fetch_add(&amethyst_accel_opens[1], 1u, __ATOMIC_RELAXED);
    return answer;
}
OSObject *AGXAccelerator::copyProperty(const OSSymbol *key) const
{
    native_adreno_note_property_read(key ? key->getCStringNoCopy() : nullptr);
    OWN_ANSWER(key ? key->getCStringNoCopy() : nullptr)
    return IORegistryEntry::copyProperty(key);
}
OSObject *AGXAccelerator::copyProperty(const OSString *key) const
{
    native_adreno_note_property_read(key ? key->getCStringNoCopy() : nullptr);
    OWN_ANSWER(key ? key->getCStringNoCopy() : nullptr)
    return IORegistryEntry::copyProperty(key);
}
OSObject *AGXAccelerator::copyProperty(const char *key) const
{
    native_adreno_note_property_read(key);
    OWN_ANSWER(key)
    return IORegistryEntry::copyProperty(key);
}
extern "C" IOService *amethyst_accel_allocate(void) {return new AGXAccelerator;}
extern "C" unsigned amethyst_accel_instance_size(void) {return sizeof(AGXAccelerator);}
