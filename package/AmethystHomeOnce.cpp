// SPDX-License-Identifier: BSD-2-Clause-Patent
// display3: synthetic Home presses through UniXNU's ShengHidInput NativeHidInput (drivers/ShengHidInput, pinned 71a40e76), only with
// boot-arg amethyst-home-once=N (1..10). Pure software: no key is read, no MMIO, no SPMI, no physical memory. NativeHidInput's 1 s timer
// asks native_hid_input_requested(); a true answer sends report 2 with bit 0, Consumer page 0x0C usage 0x40 (Menu, the Home button),
// and the release 100 ms later.
// When (display6): amethyst-home-widget=<s> seconds (default 10) after the process WidgetRenderer_Default is first seen; the lock screen
// is ready about then in every run (see native_hid_input_requested). Presses 15 s apart. Fallbacks: 240 s after the first frame,
// 420 s of uptime. (display3-5 used gaps between frames instead.)
// Registration: IOHIDFamily and IOHIDEventDriver are loaded and the HID class is constructed inside the display probe's single
// preModLoad/postModLoad window at bsd_init (as for the display and AppleKeyStore classes), so no second registration and no
// OSKextRegisterBoardClasses patch. The device starts in the late display probe, on IOHIDResource, as AmethystButtonsHid.cpp did.
// The hardware button sink is a no-op here. Touch (sheng-touch-hid) hooks are in AmethystTouchHooks.cpp; inert without touch args.
#include <IOKit/IOService.h>
#include <libkern/c++/OSSymbol.h>
#include <kern/clock.h>
#include <sys/proc.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>
extern "C" kern_return_t OSKextLoadKextWithIdentifier(const char *);
extern "C" void native_hid_static_init(void) __asm__("__GLOBAL__sub_I_NativeHidInput.cpp");
extern "C" IOService *native_hid_input_allocate(void);
// H1c (PLAN-h1.md): ShengHidInput 0003 (AMETHYST_H1C builds only) adds the separate button device; weak, so other builds link as before.
extern "C" IOService *native_hid_buttons_allocate(void) __attribute__((weak_import));
extern "C" volatile uint32_t native_hid_buttons_last __attribute__((weak_import));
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
    // H1c: with amethyst-buttons=2 the hardware buttons get their own built-in Consumer Control device on the same resource.
    unsigned buttonMode = 0;
    if (&native_hid_buttons_allocate && PE_parse_boot_argn("amethyst-buttons", &buttonMode, sizeof buttonMode) && buttonMode == 2) {
        IOService *buttons = native_hid_buttons_allocate();
        bool binit = buttons && buttons->init();
        bool battached = binit && buttons->attach(resource);
        bool brunning = battached && buttons->start(resource);
        if (!brunning && buttons) { if (battached) buttons->detach(resource); buttons->release(); }
        printf("amethyst-home: buttons device init=%u attached=%u running=%u (Consumer Control, built-in)\n", binit, battached, brunning);
    }
    resource->release();
    amethyst_home_status = running ? kIOReturnSuccess : kIOReturnError;
    if (running) amethyst_home_stage = 5;
    printf("amethyst-home: HID device init=%u attached=%u running=%u, %u Home press(es) planned\n", initialized, attached, running,
        amethyst_home_wanted());
}
// NativeHidInput's imports.
// Weak (H1, PLAN-h1.md): the touch archive's AmethystButtons.cpp (AMETHYST_H1=1) supplies the real one; without it this no-op stays.
__attribute__((weak)) void native_buttons_set_sink(void (*)(void *, uint32_t), void *) {}   // no hardware button driver in this build
// native_touch_set_sink and native_hid_live_checkpoint: AmethystTouchHooks.cpp (touch stage 1a; no-op stubs here through display6).
void native_hid_input_observed(unsigned event, int result) {
    if (event < 8) { amethyst_hid_events[event] = amethyst_hid_events[event] + 1; amethyst_hid_results[event] = result; }
    if (event == 3) {
        static int previous = -1;
        if (previous != result) { previous = result; printf("amethyst-home: HID event driver attached=%d\n", result); }
        return;
    }
    if (event == 4 || event == 5) printf("amethyst-home: Home %s rc=0x%x\n", event == 4 ? "press" : "release", (unsigned)result);
    if (event == 7) {   // H1c: a report 4 of the button device (first 24)
        static unsigned rows;
        if (rows < 24) {
            ++rows;
            printf("amethyst-home: buttons report %u id/bits 0x%x rc=0x%x\n", rows, &native_hid_buttons_last ? (unsigned)native_hid_buttons_last : 0u,
                (unsigned)result);
        }
    }
}
// display6: the lock screen is ready about when WidgetRenderer_Default starts (frames resumed 1-2 s after its launch in every run:
// display1 247/248 s, display2 294/295, display3 292/294, display4 316/317, display5 135/135). The timer below looks for that process
// by name once a second (proc_iterate over allproc, read only) and presses amethyst-home-widget=<s> seconds (default 10, 0..120) after
// it is first seen. Fallbacks: 240 s after the first frame, and 420 s of uptime.
typedef int (*amethyst_proc_fn)(proc_t, void *);
void proc_iterate(unsigned int flags, amethyst_proc_fn callout, void *arg, amethyst_proc_fn filterfn, void *filterarg);
char *proc_best_name(proc_t);
int proc_pid(proc_t);
static int amethyst_widget_callout(proc_t p, void *arg) {
    const char *name = proc_best_name(p);
    if (name && !strncmp(name, "WidgetRenderer_Default", 22)) *static_cast<int *>(arg) = proc_pid(p);
    return 0;   // PROC_RETURNED
}
static unsigned amethyst_home_widget_delay(void) {
    static int cached = -1;
    if (cached < 0) {
        unsigned value = 10;
        if (!PE_parse_boot_argn("amethyst-home-widget", &value, sizeof(value)) || value > 120) value = 10;
        cached = (int)value;
    }
    return (unsigned)cached;
}
// Asked once a second by NativeHidInput's timer, only while its event driver is attached and no press is held.
extern volatile int amethyst_touch_2a_verdict __attribute__((weak_import));   // libAmethystTouch.a (AmethystTouchLoopbackStage.cpp)
extern volatile int amethyst_touch_2b_verdict __attribute__((weak_import));   // libAmethystTouch.a (AmethystTouchGoodixStage.cpp)
extern volatile int amethyst_gpu_read_verdict __attribute__((weak_import));   // libAmethystGpuRead.a (AmethystGpuReadProbe.cpp, G1)
// amethyst-home-touch-gate: 1 = the 2a loopback verdict must be PASS; 2 = the 2a and the 2b Goodix verdicts must both be PASS;
// 3 (G1) = as 2, and the GPU read-only survey's verdict must be PASS as well (no GPU archive linked = 0 = hold).
static unsigned amethyst_home_touch_gate(void) {
    static int cached = -1;
    if (cached < 0) {
        unsigned value = 0;
        bool found = PE_parse_boot_argn("amethyst-home-touch-gate", &value, sizeof(value));
        if (!found) {   // touch preset (scripts/log/AmethystTouchPreset.h, amethyst-touch=1): gate 3; an explicit gate wins
            unsigned preset = 0;
            if (PE_parse_boot_argn("amethyst-touch", &preset, sizeof(preset)) && preset == 1) {value = 3; found = true;}
        }
        cached = found && (value >= 1 && value <= 3) ? (int)value : 0;
    }
    return (unsigned)cached;
}
// W5c A4 (owner 2026-12-23; amethyst-webkit-lc bit 128): the presses stop once the owner has touched the screen. Only contacts that
// reach iOS after Home press 1 count (ShengHidInput's dispatch hook counts every contact it begins: native_touch_edge_stats[1]), so a
// touch before the lock screen is up never stops them and the boot still gets past the lock screen by itself; at most
// amethyst-home-once presses as before. "The lock screen is gone" has no kernel signal, so it is not used. Without the bit, or without
// the touch hook (the count stays 0), nothing changes.
extern volatile uint32_t native_touch_edge_stats[4] __attribute__((weak_import));
static bool amethyst_home_touch_stop_on(void) {
    static int cached = -1;
    if (cached < 0) {
        unsigned value = 0;
        cached = PE_parse_boot_argn("amethyst-webkit-lc", &value, sizeof(value)) && (value & 128) ? 1 : 0;
    }
    return cached == 1;
}
// pressed: called right after a press is counted (press 1 takes the baseline). Otherwise: true = a touch came after press 1, stop.
static bool amethyst_home_touched(bool pressed, unsigned presses, unsigned wanted) {
    static uint32_t baseline;
    static bool armed, stopped;
    if (!amethyst_home_touch_stop_on() || !&native_touch_edge_stats) return false;
    const uint32_t begun = native_touch_edge_stats[1];
    if (pressed) {
        if (presses == 1 && !armed) { armed = true; baseline = begun; printf("amethyst-home: [w5h] touch stop armed at Home press 1 (%u contacts before it)\n", begun); }
        return false;
    }
    if (stopped) return true;
    if (!armed || begun == baseline) return false;
    stopped = true;
    printf("amethyst-home: [w5h] touched after Home press %u (%u contacts since press 1): presses %u..%u skipped\n", presses, begun - baseline,
        presses + 1, wanted);
    return true;
}
bool native_hid_input_requested(void) {
    static uint64_t widgetMs, nextMs, firstFrameMs;
    const unsigned wanted = amethyst_home_wanted();
    amethyst_home_requests = amethyst_home_requests + 1;
    if (!wanted || amethyst_home_presses >= wanted) return false;
    const uint64_t now = amethyst_now_ms();
    if (!firstFrameMs && native_legacy_transfer_calls) firstFrameMs = now;
    if (!widgetMs) {
        int pid = 0;
        proc_iterate(1 /* PROC_ALLPROCLIST */, amethyst_widget_callout, &pid, nullptr, nullptr);
        if (pid) {
            widgetMs = now;
            printf("amethyst-home: WidgetRenderer_Default seen (pid %d, frame %u); first Home press in %u s\n", pid,
                native_legacy_transfer_calls, amethyst_home_widget_delay());
        }
    }
    if (!nextMs) {
        // touch3-4: the widget-keyed press also waits for the first frame (3-3: no frame by 101 s; a press into a UI that has not drawn
        // yet is never useful). It is pressed at the later of widget + delay and the first frame. The fallbacks below are unchanged.
        static bool waitReported;
        if (widgetMs && !firstFrameMs && !waitReported) { waitReported = true; printf("amethyst-home: widget press waits for the first frame\n"); }
        if (widgetMs && firstFrameMs) {
            nextMs = widgetMs + 1000ull * amethyst_home_widget_delay();
            if (nextMs < firstFrameMs) nextMs = firstFrameMs;
        }
        else if (firstFrameMs && now >= firstFrameMs + 240000) { nextMs = now; printf("amethyst-home: no WidgetRenderer_Default within 240 s of the first frame, pressing\n"); }
        else if (now >= 420000) { nextMs = now; printf("amethyst-home: no WidgetRenderer_Default by 420 s, pressing anyway\n"); }
        else return false;
    }
    if (now < nextMs) return false;
    if (amethyst_home_touched(false, amethyst_home_presses, wanted)) return false;   // W5c A4 (bit 128): the owner touched after press 1
    // touch stage 2a-1 (amethyst-home-touch-gate=1): the press is the boot's only visible verdict, since sheng-log=0 leaves no log. Home
    // is pressed only once the touch loopback stage published PASS (1); pending (0), a failure (<0) or no touch archive keeps the lock
    // screen. Reads one variable; software only.
    if (const unsigned gate = amethyst_home_touch_gate()) {
        const int loopback = &amethyst_touch_2a_verdict ? __atomic_load_n(&amethyst_touch_2a_verdict, __ATOMIC_ACQUIRE) : 0;
        const int goodix = &amethyst_touch_2b_verdict ? __atomic_load_n(&amethyst_touch_2b_verdict, __ATOMIC_ACQUIRE) : 0;
        const int gpu = &amethyst_gpu_read_verdict ? __atomic_load_n(&amethyst_gpu_read_verdict, __ATOMIC_ACQUIRE) : 0;
        // One number for the log: 1 PASS; otherwise the first stage that is not PASS (2a's value, 2b's value - 100, G1's value - 200).
        const int verdict = loopback != 1 ? loopback : (gate >= 2 && goodix != 1 ? goodix - 100 : (gate == 3 && gpu != 1 ? gpu - 200 : 1));
        static int reported = 2;
        if (verdict != reported) { reported = verdict; printf("amethyst-home: touch gate verdict=%d -> %s\n", verdict, verdict == 1 ? "press" : "hold"); }
        if (verdict != 1) return false;
    }
    amethyst_home_presses = amethyst_home_presses + 1;
    amethyst_home_touched(true, amethyst_home_presses, wanted);
    nextMs = now + 15000;
    printf("amethyst-home: Home press %u of %u requested\n", amethyst_home_presses, wanted);
    return true;
}
}
