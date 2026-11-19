// SPDX-License-Identifier: BSD-2-Clause-Patent
// touch stage 1a: NativeHidInput's touch imports, real (they were no-op stubs in AmethystHomeOnce.cpp through display6). Copied from
// scripts/log/AmethystButtonsHid.cpp (V30/V60), the touch sink and the Built-In checkpoint only; that file itself is not linked (it
// starts its own HID device and duplicates symbols). Pure software: registry properties and a function pointer, no IO.
// Without touch boot args nothing here does anything: NativeHidInput registers the sink only with sheng-touch-hid=1 (or a touch-only
// device), so touchSink stays null, and native_hid_live_checkpoint returns at the Built-In test, which NativeHidInput sets only with
// touch on. The hardware producer (scripts/log/build-touch.py, libAmethystTouch.a) calls native_touch_published after each finger set.
#include <IOKit/IOService.h>
#include <libkern/c++/OSIterator.h>
extern "C" {
// NativeHidInput registers its touchNotify here; the touch producer calls native_touch_published after each seqlocked finger set.
static void (*volatile touchSink)(void *);
static void *volatile touchSinkContext;
void native_touch_set_sink(void (*sink)(void *), void *context) {
    touchSink = nullptr;
    __asm__ volatile("dmb ish" ::: "memory");
    touchSinkContext = context;
    __asm__ volatile("dmb ish" ::: "memory");
    touchSink = sink;
}
void native_touch_published(void) {
    void (*sink)(void *) = touchSink;
    __asm__ volatile("dmb ish" ::: "memory");
    if (sink) sink(touchSinkContext);
}
volatile uint32_t amethyst_hid_published_flags;   // bit 0: Built-In/PrimaryUsage set on the event driver
}
// backboardd drops digitizer events unless the sending event service has PrimaryUsagePage 0x0D / PrimaryUsage 4 and Built-In; the
// combined device lists its keyboard collection first, so the services would publish (1,6).
static IORegistryEntry *findEventDriver(IORegistryEntry *parent, unsigned depth) {
    if (!depth) return nullptr;
    OSIterator *it = parent->getChildIterator(gIOServicePlane);
    if (!it) return nullptr;
    IORegistryEntry *found = nullptr;
    while (OSObject *child = it->getNextObject()) {
        IORegistryEntry *entry = OSDynamicCast(IORegistryEntry, child);
        if (!entry) continue;
        if (entry->metaCast("IOHIDEventDriver")) { found = entry; break; }
        if ((found = findEventDriver(entry, depth - 1))) break;
    }
    it->release();
    return found;
}
extern "C" void native_hid_live_checkpoint(IOService *device) {
    static IORegistryEntry *publishedFor;
    if (!device || !device->getProperty("Built-In")) return;      // set by NativeHidInput only with touch on
    IORegistryEntry *driver = findEventDriver(device, 4);
    if (!driver || publishedFor == driver) return;                // once: each setProperty notifies clients
    publishedFor = driver;
    driver->setProperty("Built-In", kOSBooleanTrue); driver->setProperty("DisplayIntegrated", kOSBooleanTrue);
    driver->setProperty("PrimaryUsagePage", (unsigned long long)0x0d, 32); driver->setProperty("PrimaryUsage", (unsigned long long)4, 32);
    if (IORegistryEntry *interface = driver->getParentEntry(gIOServicePlane)) {
        interface->setProperty("Built-In", kOSBooleanTrue); interface->setProperty("DisplayIntegrated", kOSBooleanTrue);
        interface->setProperty("PrimaryUsagePage", (unsigned long long)0x0d, 32); interface->setProperty("PrimaryUsage", (unsigned long long)4, 32);
    }
    amethyst_hid_published_flags = amethyst_hid_published_flags | 1;
}
