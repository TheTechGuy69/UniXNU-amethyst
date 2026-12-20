// SPDX-License-Identifier: BSD-2-Clause-Patent
// Amethyst: the AMOLED panel's brightness and power through DSI0's command path, ported from asteroids' package/PanelProbe.cpp (T37,
// the Nothing Phone (3a), the same SM7635 "volcano" display block). Boot argument amethyst-panel=<n>:
//   1  read-only: map DSI0 and record its registers (the [panel] row)
//   2  mode 1, then a visible brightness test: full, low, then amethyst-panel-level=<1..4095> (default 2048), 2 s apart
//   3  mode 1, then the iOS brightness service (AmethystBacklight.cpp): iOS sets the level; level 0 turns the panel off (display off,
//      sleep in) and the next level above 0 turns it on again (sleep out, display on, the level)
//   4  mode 1, then a panel off/on test: display off and sleep in for 3 s, then sleep out, display on and full brightness
// The panel is Xiaomi's o16u (AMOLED, DSC, video mode; dsi-panel-o16u-42-02-0a-dsc-vid.dtsi and its 36-0d-0b siblings) on DSI0 at
// 0x0ae94000 (volcano-sde-common.dtsi mdss_dsi0, qcom,dsi-ctrl-hw-v2.8), which the boot loader left scanning out. Its backlight is
// bl_ctrl_dcs: DCS 0x51 with two bytes, high byte first (qcom,mdss-dsi-bl-inverted-dbv), 8..4095 (amethyst-sde-display.dtsi); its off
// sequence is 28 then 10 (120 ms), its on sequence ends 11 (120 ms) then 29.
// A command goes out through the controller's TPG command FIFO, written word by word, with no DMA buffer and so no display SMMU
// mapping: the path the downstream driver (display-drivers msm/dsi, dsi_ctrl_hw_cmn_kickoff_fifo_command) uses when the display
// belongs to another VM. In video mode the transfer is scheduled for the first vertical front porch line (dsi_configure_command_scheduling:
// a trigger close to the active area can leave the engine waiting), the software trigger starts it, and INT_CTRL bit 0 (DMA done)
// ends it; then the FIFO and the trigger setup are reset as dsi_ctrl_hw_22_reset_trigger_controls does.
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOService.h>
#include <libkern/OSKextLib.h>
#include <mach/kmod.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <mach/mach_time.h>
#include <pexpert/pexpert.h>
#include <libkern/OSReturn.h>
#include <libkern/c++/OSMetaClass.h>
#include <kern/thread_call.h>
extern "C" OSReturn OSKextRegisterBoardClasses(const char *, void (*)(void)) __attribute__((weak_import));

// [0] stage (1 mapped, 2 test done, 3 service started, 4 service published, negative: the step that failed), [1] HW_VERSION, [2] DSI_CTRL,
// [3] COMMAND_MODE_DMA_CTRL, [4] TRIG_CTRL, [5] INT_CTRL, [6] VIDEO_MODE_ACTIVE_V, [7] CLK_CTRL, [8] commands sent, [9] commands that
// timed out, [10] last command's time (us), [11] last level written, [12] panel state (1 on, 0 off), [13] brightness requests from iOS,
// [14] last error, [15] the scheduled line
extern "C" {volatile int32_t native_panel_stats[16];}

namespace {
constexpr uint64_t kDsi0 = 0x0ae94000, kDsiBytes = 0x1000;
constexpr uint32_t kHwVersion = 0x000, kCtrl = 0x004, kActiveV = 0x028, kDmaCtrl = 0x03c, kDmaLength = 0x04c, kTrigCtrl = 0x084,
                   kSwTrigger = 0x090, kScheduleCtrl = 0x100, kScheduleCtrl2 = 0x104, kIntCtrl = 0x110, kClkCtrl = 0x11c,
                   kTpgCtrl = 0x15c, kTpgInit = 0x17c, kTpgFifoReset = 0x1ec;
constexpr uint32_t kMaxLevel = 4095, kMinLevel = 8, kTimeoutUs = 50000;

IOMemoryMap *gMap;
volatile uint32_t *gDsi;
IOLock *gLock;

uint32_t rd(uint32_t reg) {return gDsi[reg / 4];}
void wr(uint32_t reg, uint32_t value) {gDsi[reg / 4] = value; __asm__ volatile("dsb sy" ::: "memory");}
void fail(int step, int error) {native_panel_stats[14] = error; native_panel_stats[0] = -step;}

void snapshot() {
    native_panel_stats[1] = (int32_t)rd(kHwVersion);
    native_panel_stats[2] = (int32_t)rd(kCtrl);
    native_panel_stats[3] = (int32_t)rd(kDmaCtrl);
    native_panel_stats[4] = (int32_t)rd(kTrigCtrl);
    native_panel_stats[5] = (int32_t)rd(kIntCtrl);
    native_panel_stats[6] = (int32_t)rd(kActiveV);
    native_panel_stats[7] = (int32_t)rd(kClkCtrl);
}

// One packet through the TPG FIFO: words is the header word (data0, data1, data type, flags) and the payload words; bytes is what the
// controller sends (header plus the payload padded to a word). High speed unless lp. Returns 0, or -1 when DMA done never came.
int sendPacket(const uint32_t *words, unsigned count, bool lp) {
    const uint64_t began = mach_absolute_time();
    // Software trigger for the command DMA (DMA_TRG_MUX 0, DMA_TRIGGER_SEL 4).
    wr(kTrigCtrl, (rd(kTrigCtrl) & ~((1u << 16) | 0xfu)) | 0x4u);
    // The first line of the vertical front porch: VIDEO_MODE_ACTIVE_V holds the active area's end line in its upper half.
    const uint32_t line = ((rd(kActiveV) >> 16) & 0xffffu) + 1;
    native_panel_stats[15] = (int32_t)line;
    wr(kScheduleCtrl, (1u << 28) | line);
    wr(kCtrl, rd(kCtrl) | (1u << 2));                 // the command engine, beside the video engine
    wr(kIntCtrl, (rd(kIntCtrl) & ~((1u << 24) | (1u << 28))) | 1u);   // clear a stale DMA done (bit 0 is write-1-to-clear)
    wr(kTpgCtrl, (1u << 1) | (1u << 2) | (3u << 16));
    for (unsigned i = 0; i < count; ++i) wr(kTpgInit, words[i]);
    if (count & 1) wr(kTpgInit, 0);
    uint32_t dma = rd(kDmaCtrl) & ~((1u << 31) | (1u << 30));
    dma = lp ? (dma | (1u << 26)) : (dma & ~(1u << 26));
    wr(kDmaCtrl, dma | (1u << 28));
    wr(kDmaLength, count * 4);
    wr(kSwTrigger, 1);
    int rc = -1;
    for (uint32_t waited = 0; waited < kTimeoutUs; waited += 20) {
        if (rd(kIntCtrl) & 1u) {rc = 0; break;}
        IODelay(20);
    }
    wr(kIntCtrl, (rd(kIntCtrl) & ~((1u << 24) | (1u << 28))) | 1u);
    wr(kTpgCtrl, 0);
    wr(kTpgFifoReset, 1);
    IODelay(1);
    wr(kTpgFifoReset, 0);
    wr(kTrigCtrl, (rd(kTrigCtrl) & ~((1u << 16) | 0xfu)) | 0x4u);
    wr(kScheduleCtrl2, 0);
    wr(kScheduleCtrl, 0);
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time() - began, &ns);
    native_panel_stats[10] = (int32_t)(ns / 1000);
    native_panel_stats[8] = native_panel_stats[8] + 1;
    if (rc) native_panel_stats[9] = native_panel_stats[9] + 1;
    return rc;
}

// DCS short write without a parameter (data type 0x05): header data0 = the command, last-command flag (bit 7).
int dcsShort(uint8_t command) {
    const uint32_t word = 0x80000000u | (0x05u << 16) | command;
    return sendPacket(&word, 1, false);
}
}  // namespace

// The panel's brightness, 0..4095 (values 1..7 become the panel's minimum 8): DCS long write (0x39) 51 hi lo, high speed.
// G8d boot 2 (PLAN-gpu-G8 13.29 B1/B2, owner D1): the level iOS last asked for (written again after a wake) and whether the panel is
// awake: while it is off (iOS locked the display) a level is only remembered, never sent to a sleeping panel.
static volatile uint32_t gWantedLevel = 2048, gAwake = 1, gLevelLogs;
extern "C" int amethyst_panel_level(uint32_t level) {
    if (!gDsi) return -1;
    if (level > kMaxLevel) level = kMaxLevel;
    if (level && level < kMinLevel) level = kMinLevel;
    gWantedLevel = level;
    if (!gAwake) return 0;
    const uint32_t words[2] = {0xc0000000u | (0x39u << 16) | 3u, 0x51u | ((level >> 8) & 0xffu) << 8 | (level & 0xffu) << 16 | 0xffu << 24};
    IOLockLock(gLock);
    const int rc = sendPacket(words, 2, false);
    IOLockUnlock(gLock);
    if (!rc) native_panel_stats[11] = (int32_t)level;
    // G8d boot 2: the first 16 levels and then every 64th, and every failure (a fade sends one per 16 ms)
    const uint32_t n = ++gLevelLogs;
    if (rc || n <= 16 || !(n % 64)) IOLog("AMETHYST G8: [g8l] level %u rc=%d us=%d (n=%u)\n", level, rc, native_panel_stats[10], n);
    return rc;
}

// Display off (28) and sleep in (10, then 120 ms), or sleep out (11, then 120 ms) and display on (29, then 10 ms). The waits
// sleep the calling thread, so this runs on a thread or work loop, never in an interrupt.
extern "C" int amethyst_panel_power(bool on) {
    if (!gDsi) return -1;
    IOLockLock(gLock);
    int rc = dcsShort(on ? 0x11 : 0x28);
    if (on) IOSleep(120);
    rc |= dcsShort(on ? 0x29 : 0x10);
    IOSleep(on ? 10 : 120);
    IOLockUnlock(gLock);
    if (!rc) native_panel_stats[12] = on ? 1 : 0;
    return rc;
}

// G8d boot 2 (owner D1): iOS's display power request (the framebuffer's slot 229, NativeLegacyDisplay.cpp) turns the panel off with 28
// then 10 and on with 11, 120 ms, 29, each send checked (DMA done). Off: if 28 fails nothing more is sent and the panel stays on (the
// screen is only black). On: a failed sequence is retried once after 50 ms; if that fails too the panel is left as it is and the UI
// keeps running (logged, never a loop). Runs on a thread call: the request is answered at once, the newest request wins.
namespace {
thread_call_t gDisplayCall;
volatile uint32_t gDisplayWanted = 1, gDisplayChanges;
uint64_t usSince(uint64_t began) {uint64_t ns = 0; absolutetime_to_nanoseconds(mach_absolute_time() - began, &ns); return ns / 1000;}
int wakeOnce() {
    const uint64_t began = mach_absolute_time();
    const int rc11 = dcsShort(0x11);
    IOSleep(120);
    const int rc29 = dcsShort(0x29);
    IOSleep(10);
    IOLog("AMETHYST G8: [g8l] on: 11 rc=%d, 29 rc=%d in %llu us\n", rc11, rc29, usSince(began));
    return rc11 | rc29;
}
void displayWork(thread_call_param_t, thread_call_param_t) {
    for (uint32_t want; (want = gDisplayWanted) != gAwake;) {
        IOLockLock(gLock);
        if (!want) {
            const uint64_t began = mach_absolute_time();
            const int rc28 = dcsShort(0x28);
            int rc10 = -2;
            if (!rc28) {rc10 = dcsShort(0x10); IOSleep(120);}
            if (!rc28) gAwake = 0;   // display off took: no levels until the wake
            IOLog("AMETHYST G8: [g8l] off: 28 rc=%d, 10 rc=%d in %llu us%s\n", rc28, rc10, usSince(began),
                  rc28 ? " -> FAILED, panel left on (black screen only)" : "");
            if (rc28) {IOLockUnlock(gLock); break;}
        } else {
            int rc = wakeOnce();
            if (rc) {IOSleep(50); rc = wakeOnce();}
            gAwake = 1;   // even after two failures: never stop sending levels (the panel may be up), never retry in a loop
            if (rc) IOLog("AMETHYST G8: [g8l] on: FAILED twice -> fallback: the UI keeps running, panel state unknown\n");
            else {
                const uint32_t level = gWantedLevel ? gWantedLevel : kMinLevel;
                const uint32_t words[2] = {0xc0000000u | (0x39u << 16) | 3u, 0x51u | ((level >> 8) & 0xffu) << 8 | (level & 0xffu) << 16 | 0xffu << 24};
                const int rcl = sendPacket(words, 2, false);
                IOLog("AMETHYST G8: [g8l] on: level %u again rc=%d\n", level, rcl);
            }
        }
        native_panel_stats[12] = (int32_t)gAwake;
        IOLockUnlock(gLock);
    }
}
}  // namespace
extern "C" volatile uint32_t amethyst_panel_awake;   // read by the GPU archive's judges and screen line (weak); 1 = lit
volatile uint32_t amethyst_panel_awake = 1;
extern "C" void amethyst_panel_display(int on) {
    gDisplayWanted = on ? 1 : 0;
    amethyst_panel_awake = on ? 1 : 0;
    const uint32_t n = ++gDisplayChanges;
    IOLog("AMETHYST G8: [g8l] display power %s (request %u)%s\n", on ? "on" : "off", n, gDsi && gDisplayCall ? "" : ": no panel service, nothing sent");
    if (gDsi && gDisplayCall) thread_call_enter(gDisplayCall);
}

extern kmod_info_t g_kernel_kmod_info;
extern "C" void amethyst_backlight_static_init(void) __asm__("__GLOBAL__sub_I_AmethystBacklight.cpp");
extern "C" bool amethyst_backlight_start(void);

namespace {
unsigned gMode;
uint32_t gLevel = 2048;

void panelThread(void *, wait_result_t) {
    thread_set_thread_name(current_thread(), "amethyst-panel");
    if (gMode == 2) {
        amethyst_panel_level(kMaxLevel);
        IOSleep(2000);
        amethyst_panel_level(200);
        IOSleep(2000);
        amethyst_panel_level(gLevel);
        native_panel_stats[0] = 2;
    } else if (gMode == 4) {
        amethyst_panel_power(false);
        IOSleep(3000);
        amethyst_panel_power(true);
        amethyst_panel_level(kMaxLevel);
        native_panel_stats[0] = 2;
    } else if (gMode == 3) {
        // The service class registers with the kernel's module here (its static initializer is out of __mod_init_func), as sheng's
        // BacklightProbe.cpp does.
        if (OSKextRegisterBoardClasses) {
            const OSReturn status = OSKextRegisterBoardClasses(g_kernel_kmod_info.name, amethyst_backlight_static_init);
            if (status) {fail(5, status == kOSKextReturnNoMemory ? -12 : status); return;}
        } else {
            // Route A (G8d boot 2): no OSKextRegisterBoardClasses in this kernel; the class registers in its own OSMetaClass window, as
            // AmethystWifiW4.cpp does for WifiNet (the static initializer is staged out of __mod_init_func by build-touch.py).
            void *window = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
            if (!window) {fail(5, -78); return;}
            amethyst_backlight_static_init();
            const OSReturn status = OSMetaClass::postModLoad(window);
            if (status) {fail(5, status); IOLog("AMETHYST G8: [g8l] backlight class registration FAILED %d\n", status); return;}
        }
        if (!amethyst_backlight_start()) {fail(6, -19); IOLog("AMETHYST G8: [g8l] backlight service did not start\n"); return;}
        gDisplayCall = thread_call_allocate(displayWork, nullptr);
        native_panel_stats[0] = 3;
        IOLog("AMETHYST G8: [g8l] brightness service up (stage %d), display power %s\n", native_panel_stats[0], gDisplayCall ? "armed" : "NOT armed");
    }
}
}  // namespace

static void panelStart(unsigned mode);
extern "C" void amethyst_panel_probe(void) {
    unsigned mode = 0;
    if (!PE_parse_boot_argn("amethyst-panel", &mode, sizeof mode) || !mode || mode > 4 || native_panel_stats[0]) return;
    panelStart(mode);
}
// G8d boot 2: started by the stage (amethyst-stage=g8d2, AmethystGpuCxProbe.cpp) in mode 3, no boot argument (the command line is full).
extern "C" void amethyst_panel_start_mode(unsigned mode) {
    if (!mode || mode > 4 || native_panel_stats[0]) return;
    panelStart(mode);
}
static void panelStart(unsigned mode) {
    PE_parse_boot_argn("amethyst-panel-level", &gLevel, sizeof gLevel);
    if (gLevel > kMaxLevel) gLevel = kMaxLevel;
    gLock = IOLockAlloc();
    IODeviceMemory *memory = IODeviceMemory::withRange(kDsi0, kDsiBytes);
    gMap = memory ? memory->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (memory) memory->release();
    gDsi = gMap ? reinterpret_cast<volatile uint32_t *>(gMap->getVirtualAddress()) : nullptr;
    if (!gLock || !gDsi) {gDsi = nullptr; fail(1, -12); return;}
    snapshot();
    native_panel_stats[12] = 1;
    native_panel_stats[0] = 1;
    // G8d boot 2 (owner D1, first run on amethyst): no write unless DSI0 is what the boot loader leaves scanning: a version read back,
    // the controller enabled (DSI_CTRL bit 0) in video mode (bit 1), an active area (VIDEO_MODE_ACTIVE_V end > start). Else read only.
    const uint32_t hw = (uint32_t)native_panel_stats[1], ctrl = (uint32_t)native_panel_stats[2], av = (uint32_t)native_panel_stats[6];
    const bool sane = hw && hw != 0xffffffffu && (ctrl & 3u) == 3u && (av >> 16) > (av & 0xffffu);
    IOLog("AMETHYST G8: [g8l] dsi0 hw %08x ctrl %08x dma %08x trig %08x int %08x active-v %08x clk %08x: %s (mode %u)\n", hw, ctrl,
          (uint32_t)native_panel_stats[3], (uint32_t)native_panel_stats[4], (uint32_t)native_panel_stats[5], av, (uint32_t)native_panel_stats[7],
          sane ? "as expected" : "NOT as expected, read only", mode);
    if (!sane) {fail(2, -95); return;}
    if (mode == 1) return;
    gMode = mode;
    thread_t thread = nullptr;
    if (kernel_thread_start(panelThread, nullptr, &thread) == KERN_SUCCESS) thread_deallocate(thread);
    else fail(4, -12);
}
