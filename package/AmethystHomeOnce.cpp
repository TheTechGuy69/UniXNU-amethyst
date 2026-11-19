// SPDX-License-Identifier: BSD-2-Clause-Patent
// display3: synthetic Home presses through UniXNU's ShengHidInput NativeHidInput (drivers/ShengHidInput, pinned 71a40e76), only with
// boot-arg amethyst-home-once=N (1..10). Pure software: no key is read, no MMIO, no SPMI, no physical memory. NativeHidInput's 1 s timer
// asks native_hid_input_requested(); a true answer sends report 2 with bit 0, Consumer page 0x0C usage 0x40 (Menu, the Home button),
// and the release 100 ms later.
// When: the lock screen's frames stall for a long time while the system boots (WidgetRenderer_Default starts late; display1 120 s,
// display2 158 s). The first press comes 5 s after the first frame that follows a gap of at least 30 s between two real frames, the
// next ones 15 s apart. If no such gap is seen, the first press comes 420 s after boot (after the usual resume at ~294 s).
// Registration: IOHIDFamily and IOHIDEventDriver are loaded and the HID class is constructed inside the display probe's single
// preModLoad/postModLoad window at bsd_init (as for the display and AppleKeyStore classes), so no second registration and no
// OSKextRegisterBoardClasses patch. The device starts in the late display probe, on IOHIDResource, as AmethystButtonsHid.cpp did.
// Touch (sheng-touch-hid) and the hardware button sink are not used: the button sink is a no-op here.
#include <IOKit/IOService.h>
#include <libkern/c++/OSSymbol.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
extern "C" kern_return_t OSKextLoadKextWithIdentifier(const char *);
extern "C" void native_hid_static_init(void) __asm__("__GLOBAL__sub_I_NativeHidInput.cpp");
extern "C" IOService *native_hid_input_allocate(void);
extern "C" volatile uint32_t native_legacy_transfer_calls;   // AmethystDisplayOnlyProbe.cpp: one per frame copied to the GOP framebuffer
extern "C" {
volatile uint32_t amethyst_home_stage, amethyst_home_presses, amethyst_home_requests;
volatile int amethyst_home_status = -1;
volatile uint32_t amethyst_hid_events[8];
volatile int amethyst_hid_results[8];
// NativeHidInput's digitizer path reads these; touch stays off (no sheng-touch-hid), so they stay zero.
volatile uint32_t native_touch_seq, native_touch_count, native_touch_hid_reports;
volatile int native_touch_xs[12], native_touch_ys[12], native_touch_ids[12];

static unsigned amethyst_home_wanted(void) {
    static int cached = -1;
    if (cached < 0) {
        unsigned value = 0;
        if (!PE_parse_boot_argn("amethyst-home-once", &value, sizeof(value)) || value > 10) value = 0;
        cached = (int)value;
    }
    return (unsigned)cached;
}
static uint64_t amethyst_now_ms(void) {
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000000;
}
// Early, at bsd_init, before the display probe's preModLoad: the HID family must be loaded before its subclass is constructed.
static bool amethyst_hid_family_ready;
void amethyst_hid_prepare(void) {
    if (!amethyst_home_wanted() || amethyst_home_stage) return;
    amethyst_home_stage = 1;
    kern_return_t rc = OSKextLoadKextWithIdentifier("com.apple.iokit.IOHIDFamily");
    if (!rc) rc = OSKextLoadKextWithIdentifier("com.apple.iokit.IOHIDEventDriver");
    amethyst_home_status = rc;
    if (rc) { printf("amethyst-home: HID family load failed 0x%x\n", rc); return; }
    const OSSymbol *name = OSSymbol::withCString("IOHIDDevice");
    const OSMetaClass *meta = name ? OSMetaClass::getMetaClassWithName(name) : nullptr;
    OSSafeReleaseNULL(name);
    if (!meta || meta->getClassSize() != 208) {
        amethyst_home_status = kIOReturnUnsupported;
        printf("amethyst-home: IOHIDDevice ABI mismatch (size %u)\n", meta ? meta->getClassSize() : 0);
        return;
    }
    amethyst_hid_family_ready = true;
    amethyst_home_stage = 2;
}
// Inside the display probe's preModLoad/postModLoad window.
void amethyst_hid_static_init(void) {
    if (!amethyst_hid_family_ready || amethyst_home_stage != 2) return;
    native_hid_static_init();
    amethyst_home_stage = 3;
}
// Late display probe, after IOBSD.
void amethyst_hid_publish(void) {
    if (amethyst_home_stage != 3) return;
    amethyst_home_stage = 4;
    OSDictionary *match = IOService::serviceMatching("IOHIDResource");
    IOService *resource = match ? IOService::waitForMatchingService(match, 5000000000ULL) : nullptr;
    OSSafeReleaseNULL(match);
    if (!resource) { amethyst_home_status = kIOReturnNotFound; printf("amethyst-home: no IOHIDResource\n"); return; }
    IOService *device = native_hid_input_allocate();
    bool initialized = device && device->init();
    bool attached = initialized && device->attach(resource);
    bool running = attached && device->start(resource);
    if (!running && device) { if (attached) device->detach(resource); device->release(); }
    resource->release();
    amethyst_home_status = running ? kIOReturnSuccess : kIOReturnError;
    if (running) amethyst_home_stage = 5;
    printf("amethyst-home: HID device init=%u attached=%u running=%u, %u Home press(es) planned\n", initialized, attached, running,
        amethyst_home_wanted());
}
// NativeHidInput's imports.
void native_buttons_set_sink(void (*)(void *, uint32_t), void *) {}   // no hardware button driver in this build
void native_touch_set_sink(void (*)(void *), void *) {}               // no touch in this build
void native_hid_live_checkpoint(IOService *) {}
void native_hid_input_observed(unsigned event, int result) {
    if (event < 8) { amethyst_hid_events[event] = amethyst_hid_events[event] + 1; amethyst_hid_results[event] = result; }
    if (event == 3) {
        static int previous = -1;
        if (previous != result) { previous = result; printf("amethyst-home: HID event driver attached=%d\n", result); }
        return;
    }
    if (event == 4 || event == 5) printf("amethyst-home: Home %s rc=0x%x\n", event == 4 ? "press" : "release", (unsigned)result);
}
// Asked once a second by NativeHidInput's timer, only while its event driver is attached and no press is held.
bool native_hid_input_requested(void) {
    static uint32_t lastFrames;
    static uint64_t lastFrameMs, resumedMs, nextMs, firstFrameMs;
    const unsigned wanted = amethyst_home_wanted();
    amethyst_home_requests = amethyst_home_requests + 1;
    if (!wanted || amethyst_home_presses >= wanted) return false;
    const uint64_t now = amethyst_now_ms();
    const uint32_t frames = native_legacy_transfer_calls;
    // A gap is measured only between two real frames: display3 counted the wait for the first frame as a gap and pressed during
    // the lock screen's first frames, before the stall.
    if (frames != lastFrames) {
        if (lastFrames && lastFrameMs && !resumedMs && now - lastFrameMs >= 30000) {
            resumedMs = now;
            printf("amethyst-home: frames resumed after a %llu s gap (frame %u)\n", (now - lastFrameMs) / 1000, frames);
        }
        if (!firstFrameMs) firstFrameMs = now;
        lastFrames = frames;
        lastFrameMs = now;
    }
    if (!nextMs) {
        if (resumedMs) nextMs = resumedMs + 5000;
        // display5 (SMP, no frame scans) may shorten the stall below the 30 s gap: then press 240 s after the first frame (the lock
        // screen is up by then in every run so far), and in any case by 420 s of uptime.
        else if (firstFrameMs && now >= firstFrameMs + 240000) { nextMs = now; printf("amethyst-home: no frame gap within 240 s of the first frame, pressing\n"); }
        else if (now >= 420000) { nextMs = now; printf("amethyst-home: no frame gap seen by 420 s, pressing anyway\n"); }
        else return false;
    }
    if (now < nextMs) return false;
    amethyst_home_presses = amethyst_home_presses + 1;
    nextMs = now + 15000;
    printf("amethyst-home: Home press %u of %u requested\n", amethyst_home_presses, wanted);
    return true;
}
}
