// SPDX-License-Identifier: BSD-2-Clause-Patent
// AppleKeyStore stand-in for the display archive (display2), only with boot-arg sheng-aks-nopasscode=1. Publishes UniXNU's
// AppleKeyStoreState service (drivers/AppleKeyStoreState/NativeKeyStoreEvents.cpp, compiled late into the same archive) so the
// unchanged libaks/MobileKeyBag see no keybag, no passcode and a device unlocked since boot:
//   selector 7 (lock state)     -> 4, bit 2 = unlocked since boot (fixed in NativeKeyStoreEvents.cpp)
//   selectors 17/35 (state DER) -> sls = 3, MobileKeyBag "no passcode" (sheng-aks-sls=<0..7> overrides; 0 is V47's proven value)
// It provides no key, keybag, passcode or data-protection operation and protects nothing; it touches no hardware and no storage.
// Reduced from scripts/log/KeyStoreProbe.cpp (asteroids): the class is registered inside the display probe's own
// OSMetaClass::preModLoad/postModLoad window (no OSKextRegisterBoardClasses, whose patch is not in this series), there is no
// original AppleSEPKeyStore load path (offline-keystore) and no boot_progress_ext rows. Counters are plain globals; the first answer
// to each selector is printed once to the msgbuf.
#include <IOKit/IOService.h>
#include <libkern/c++/OSSymbol.h>
#include <pexpert/pexpert.h>
extern "C" void native_keyevents_static_init(void) __asm__("__GLOBAL__sub_I_NativeKeyStoreEvents.cpp");
extern "C" IOService *native_keyevents_allocate(void);
extern "C" {
volatile uint32_t amethyst_aks_stage, amethyst_aks_opens, amethyst_aks_calls, amethyst_aks_refused_opens;
volatile int amethyst_aks_status = -1;
volatile uint64_t amethyst_aks_service;
static volatile uint32_t amethyst_aks_count[128];

bool amethyst_aks_nopasscode(void) {
    static int cached = -1;
    if (cached < 0) {
        unsigned value = 0;
        PE_parse_boot_argn("sheng-aks-nopasscode", &value, sizeof(value));
        cached = value == 1;
    }
    return cached == 1;
}
// Runs the stand-in's class constructors; the caller holds the display probe's preModLoad handle.
void amethyst_aks_static_init(void) {
    if (!amethyst_aks_nopasscode() || amethyst_aks_stage) return;
    native_keyevents_static_init();
    amethyst_aks_stage = 1;
}
// NativeKeyStoreEvents.cpp's imports.
bool native_aks_state_enabled(void) { return amethyst_aks_nopasscode(); }
uint32_t native_aks_lock_state(void) {
    static int cached = -1;
    if (cached < 0) {
        unsigned value = 3;
        if (!PE_parse_boot_argn("sheng-aks-sls", &value, sizeof(value)) || value > 7) value = 3;
        cached = (int)value;
    }
    return (uint32_t)cached;
}
void native_keyevents_open_refused(void) { amethyst_aks_refused_opens = amethyst_aks_refused_opens + 1; }
void native_aks_opened(void) {
    if (amethyst_aks_opens == 0) printf("amethyst-aks: first AppleKeyStore open\n");
    amethyst_aks_opens = amethyst_aks_opens + 1;
}
void native_aks_call(uint32_t selector, int32_t result) {
    amethyst_aks_calls = amethyst_aks_calls + 1;
    if (selector >= 128) return;
    uint32_t seen = amethyst_aks_count[selector];
    amethyst_aks_count[selector] = seen + 1;
    if (seen == 0)
        printf("amethyst-aks: selector %u first answer 0x%x (sls=%u)\n", selector, (unsigned)result, native_aks_lock_state());
}
// Publishes the service on IOResources, after IOBSD (called from the display probe's late stage).
void amethyst_aks_publish(void) {
    if (!amethyst_aks_nopasscode() || amethyst_aks_stage != 1) return;
    amethyst_aks_stage = 2;
    amethyst_aks_status = kIOReturnNotPermitted;
    const OSSymbol *name = OSSymbol::withCString("AppleKeyStore");
    const OSMetaClass *meta = name ? OSMetaClass::getMetaClassWithName(name) : nullptr;
    OSSafeReleaseNULL(name);
    IOService *provider = IOService::getResourceService();
    IOService *service = (meta && provider) ? native_keyevents_allocate() : nullptr;
    bool initialized = service && service->init();
    bool attached = initialized && service->attach(provider);
    bool started = attached && service->start(provider);
    if (!started) {
        if (attached) service->detach(provider);
        OSSafeReleaseNULL(service);
        amethyst_aks_status = kIOReturnError;
        printf("amethyst-aks: AppleKeyStore stand-in not published (meta=%d)\n", meta != nullptr);
        return;
    }
    amethyst_aks_service = (uintptr_t)service;
    amethyst_aks_status = kIOReturnSuccess;
    amethyst_aks_stage = 3;
    printf("amethyst-aks: AppleKeyStore stand-in published (no passcode, unlocked since boot, sls=%u)\n", native_aks_lock_state());
}
}
