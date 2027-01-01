#include "NativeLegacyRequest.h"
#include "NativeGOPPresent.h"   // G8b-3: the present policy (skip instead of wait, mailbox/fifo, pacing, expiry drop)
#if AMETHYST_G8C
#include "NativeGOPVsync.h"   // G8c: the vsync judge ([g8v], -821/-822/-823)
#endif
// SPDX-License-Identifier: BSD-2-Clause-Patent
// Reuse the unchanged original generic framebuffer implementation. Unknown
// backend leaves stop; this class is not yet a published system display.
#include "OriginalLegacyFramebufferABI.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <kern/clock.h>
#include <kern/thread.h>   // sp1
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/IOPMpowerState.h>
#include <libkern/c++/OSData.h>
#include <pexpert/pexpert.h>

// offline-legacy=1 (2026-11-28, PLAN-gpu-G7d.md section 11): one boot argument for the seven offline-legacy-* values every display image
// since display6 carries (phase 4, gop 1, pm 1, unit-scale 2, validate 1, transfer 1, cpu-present 1). An explicit offline-legacy-<name>
// still wins; without either, the site's own default stays. (The kernel's offline-mobile-graphics-load and offline-legacy-register stay
// explicit: XNU's bsd_init.c patch reads them.) The same table is in NativeLegacyDisplay.cpp and AmethystDisplayOnlyProbe.cpp;
// scripts/log/check-display-preset.py checks both against the images' arguments.
static unsigned legacyArg(const char *name, unsigned preset, unsigned fallback) {
    unsigned value = fallback;
    if (PE_parse_boot_argn(name, &value, sizeof(value))) return value;
    unsigned on = 0;
    return PE_parse_boot_argn("offline-legacy", &on, sizeof(on)) && on == 1 ? preset : fallback;
}
extern "C" __attribute__((noreturn)) void native_legacy_backend_guard(unsigned,void *,void *);
#if AMETHYST_G8D2
extern "C" void amethyst_panel_display(int on) __attribute__((weak_import));   // touch archive (AmethystPanel.cpp)
extern "C" {volatile uint32_t native_legacy_display_power_state=1,native_legacy_display_power_requests;}   // read by the GPU archive (weak)
// GR-1a2 (PLAN-gpu-GR.md): set by the GPU probe (weak) from the planned reset's start, and for good after it failed: the scanout keeps the last
// good frame; every surface frame is retired unpresented (never copied, never offered: the GPU may never have drawn it). [0] frames retired so,
// [1] late frames dropped, [2] GPU copies that failed while frozen. Cleared only by a reset that succeeded.
extern "C" {volatile uint32_t native_legacy_frozen;volatile uint64_t native_legacy_frozen_counts[3];}
#endif
extern "C" IOService *native_legacy_display_allocate(void);
extern "C" bool native_legacy_gop_mapping_observed(IOService *,IOMemoryMap *,uint32_t,uint32_t);
extern "C" void native_legacy_registration_observed(IOService *);
extern "C" void native_legacy_swap_stage(unsigned);
extern "C" void native_legacy_client_enter(task_t,uint32_t);
extern "C" void native_legacy_client_observed(IOReturn,IOUserClient *);
extern "C" void native_legacy_pm_observed(unsigned,IOReturn,unsigned long);
extern "C" IOMemoryDescriptor *native_legacy_surface_descriptor(OSObject *);
extern "C" uint64_t native_legacy_surface_width(OSObject *),native_legacy_surface_height(OSObject *);
extern "C" uint64_t native_legacy_surface_stride(OSObject *),native_legacy_surface_allocation(OSObject *);
extern "C" uint32_t native_legacy_surface_format(OSObject *),native_legacy_surface_planes(OSObject *);
// W5 boot 2 (PLAN-wifi.md 48): the touch code (AmethystTouchPos.h) stores a probe number here at a bottom-row press (at most 3 a boot,
// only with amethyst-touch-pos=2); the next frame logs the geometry and two brightness maps of what iOS drew (amethyst_kb_probe).
extern "C" { volatile uint32_t amethyst_kb_probe_request; }
static uint32_t amethyst_kb_probe_done;
static void amethyst_kb_probe(uint32_t n,IOMemoryDescriptor *memory,OSObject *surface,uint32_t width,uint32_t height,uint64_t stride,
                              uint64_t allocation,const PE_Video &video) {
    const uint64_t sw=native_legacy_surface_width(surface),sh=native_legacy_surface_height(surface);
    IOLog("AMETHYST KB: probe %u geometry: panel %ux%u (scanout row bytes %lu, rotate %u), surface %llux%llu stride %llu format %08x; "
          "shown = the surface's top-left %ux%u, 1:1, no scaling\n",n,width,height,(unsigned long)video.v_rowBytes,(unsigned)video.v_rotate,
          (unsigned long long)sw,(unsigned long long)sh,(unsigned long long)stride,(unsigned)native_legacy_surface_format(surface),width,height);
    if(sw>8192 || sh>8192)return;
    IOMemoryMap *map=memory->map(kIOMapAnywhere|kIOMapReadOnly);
    if(!map || !map->getVirtualAddress() || map->getLength()<allocation) {OSSafeReleaseNULL(map);IOLog("AMETHYST KB: probe %u: no map\n",n);return;}
    static char out[16*(48+1)];
    const void *base=reinterpret_cast<const void *>(map->getVirtualAddress());
    // the whole surface, 48 x 16 (cells of about 43 x 170 px on a 2048 x 2732 surface: layout only, no text)
    if(native_legacy_luma_map(base,map->getLength(),stride,(uint32_t)sw,(uint32_t)sh,0,(uint32_t)sh,48,16,out)) {
        for(unsigned i=0;i<16;++i)IOLog("AMETHYST KB: p%u whole %02u |%s|\n",n,i,out+i*49);
    }
    // the surface's bottom 120 of 1024 (the keyboard's bottom row in a portrait or landscape iPad layout), 128 x 12
    static char band[12*(128+1)];
    const uint32_t rows=(uint32_t)(sh*120/1024);
    if(native_legacy_luma_map(base,map->getLength(),stride,(uint32_t)sw,(uint32_t)sh,(uint32_t)sh-rows,rows,128,12,band)) {
        IOLog("AMETHYST KB: p%u bottom band = surface rows %u..%llu, 128 x 12\n",n,(uint32_t)sh-rows,(unsigned long long)sh-1);
        for(unsigned i=0;i<12;++i)IOLog("AMETHYST KB: p%u band %02u |%s|\n",n,i,band+i*129);
    }
    OSSafeReleaseNULL(map);
}
extern "C" void native_legacy_frame_observed(unsigned kind,uint64_t count,uint64_t minx,uint64_t miny,uint64_t maxx,uint64_t maxy);
extern "C" void native_legacy_frame_colors_observed(const uint32_t *colors,const uint64_t *counts,uint64_t other);
extern "C" void native_legacy_swap_validation_observed(bool,unsigned,const void *,const void *);
// The surface of a rejected swap, as the validator read it: width, height, format, planes, stride, allocation, descriptor length.
extern "C" void native_legacy_surface_rejected(uint64_t,uint64_t,uint32_t,uint32_t,uint64_t,uint64_t,uint64_t);
extern "C" bool native_legacy_prepare_scanout(void);
extern "C" void native_legacy_transfer_observed(IOReturn,const void *,uint64_t);
extern "C" void native_legacy_copy_timing_observed(uint64_t ticks,uint64_t bytes);
extern "C" void native_legacy_retirement_observed(IOService *);
// GPU hand-off (boot-arg sheng-fb-gpu=1): the frame is offered to the privileged GPU client instead of being copied; the swap retires when the
// client reports the GPU copy done (native_legacy_gpu_complete). A refused offer or a failed copy uses the CPU copy below and is counted.
extern "C" bool native_legacy_gpu_offer(void *display,IOMemoryDescriptor *,uint64_t stride,uint32_t width,uint32_t height);
#if AMETHYST_G8D
// G8d (PLAN-gpu-G8.md §13.27, NativeGOPPresenter.cpp): the changed area. A frame retired unshown leaves its change for the next one, a frame
// this driver copied itself is whole, and the request about to be offered names the offer's hint.
extern "C" void native_gop_damage_skipped(const void *request);
extern "C" void native_gop_damage_whole(void);
extern "C" void native_gop_damage_next(const void *request);
#define G8D_SKIPPED(r) native_gop_damage_skipped(r)
#define G8D_WHOLE() native_gop_damage_whole()
#define G8D_NEXT(r) native_gop_damage_next(r)
#else
#define G8D_SKIPPED(r) ((void)0)
#define G8D_WHOLE() ((void)0)
#define G8D_NEXT(r) ((void)0)
#endif
// G8b-3b: the display the render server's end resets (native_legacy_client_gone, from the presenter's client stop).
static void *native_legacy_gone_display;
extern "C" void native_legacy_gpu_fallback_observed(int status);
// Display refresh tick (boot-arg sheng-vsync=<Hz>, 0 or absent: off). The original family sends the compositor's vsync message (type 5)
// through native_legacy_vsync_notify, the unchanged original sender, but only a platform subclass calls it from the panel's vblank and
// that subclass is not part of this port: without it the render server never saw a vsync. The GOP scanout has no vblank interrupt, so a
// work-loop timer stands in for it while at least one client has vsync notifications enabled. Events: 0 armed, 1 sent, 2 idle (no client),
// 3 late (deadline passed, cadence restarted), 4 started, 5 refresh properties reported at that rate.
#if AMETHYST_G8C
// G8c (PLAN-gpu-G8.md §13.19): bound to the original sender 0xfffffff005796720 (the builder re-proves its bytes). Its one original caller
// (slot 346, 0x578a8b8..c4) passes this+256 (the vblank COUNT), this+264 (the vblank time, mach absolute) and this+272 (the interval in
// mach ticks); the tick passes the same three.
extern "C" void native_legacy_vsync_notify(void *display,uint64_t count,uint64_t timestamp,uint64_t interval);
// The judge's state, fed on the work loop by the tick; the presenter's 60 s row closes the window and logs it (NativeGOPPresenter.cpp).
extern "C" {NgvState native_legacy_vsync_judge;}
#else
extern "C" void native_legacy_vsync_notify(void *display,uint64_t timestamp,uint64_t continuousTime,uint64_t interval);
#endif
// The unchanged original setDisplayRefreshProperties: publishes IOMFBDisplayRefresh from slot 301 (getRefreshAttributes below).
extern "C" bool native_legacy_set_refresh_properties(void *display);
extern "C" void native_legacy_vsync_observed(unsigned event,unsigned hz);
extern "C" uint64_t mach_continuous_time(void);
extern "C" uint64_t sheng_cpu_idle_mach(int cpu) __attribute__((weak));   // sp1 (AmethystCpuIdle.c)
// G7f-1h (PLAN-gpu-G7f.md section 32): the GPU's fences (NativeAdrenoPublish.cpp; weak: an image without the GPU driver copies at once, as
// before). The CPU copy waits for the newest fence handed out when the swap reached it (native_legacy_fence_step), polling every 200 us on
// the work loop, at most sheng-fb-fence=<ms> (G7f-1i default 50, was 500; 0: off). native_legacy_copy_fence: [0] swaps decided, [1] of them
// waited at least one poll, [2] ready, [3] gave up at the bound, [4] no reading (copied at once), [5] stalled (copied at once after a
// give-up), [6] the longest wait in us, [7] all waits in ms; G7f-1i: [8] retired with the next swap already queued, [9] retirement refused
// (queue shape not as expected: the queue stays held, as every retirement refusal did before). G7f-2c (sections 41-42): [10] given-up swaps
// skipped (not copied; [3] still counts the give-up), [11] late frames presented, [12] late frames dropped (a newer frame or swap), [13] late
// frames lost (the same surface queued again, the 250 ms window passed, or the copy refused).
extern "C" bool native_adreno_fences(uint32_t *submitted,uint32_t *retired) __attribute__((weak));
extern "C" {volatile uint32_t native_legacy_copy_fence[14];}
// f0 (PLAN-min-boots.md): a frame the GPU is still copying must not be offered or copied again. The late-frame timer (fenceTick) clears
// `transferred` while gpuRequest is set, so kickOnce took the same request twice: the presenter refused the second offer, the CPU copied and
// retired the frame, and the GPU's completion was then refused ("retirement refused ... check 3"). Switches: amethyst-webkit-lc bits
// (NativeLegacyRequest.h). Counters, always kept: NATIVE_LEGACY_F0_*.
extern "C" {volatile uint32_t native_legacy_f0[NATIVE_LEGACY_F0_WORDS];}
static bool nativeLegacySwitch(uint32_t bit) {
    static uint32_t mask;static bool read;
    if(!read) {uint32_t v=0;mask=PE_parse_boot_argn("amethyst-webkit-lc",&v,sizeof(v))?v:0;read=true;}
    return (mask&bit)!=0;
}
static void nativeLegacyF0(unsigned i) {native_legacy_f0[i]=native_legacy_f0[i]+1;}
// kb13 (PLAN-min-boots.md 16): the presenter's switch, bit 32 (a 64-bit read), and how often the newest frame was shown again after a late GPU copy.
extern "C" {volatile uint32_t native_legacy_repaints;}
extern "C" {volatile uint32_t native_legacy_cpu_shown;}   // gr2e: frames the CPU put on the screen (not black, not a repaint)
static bool nativeLegacyEvict() {
    static int on=-1;
    if(on<0) {uint64_t wide=0;on=PE_parse_boot_argn("amethyst-webkit-lc",&wide,sizeof(wide)) && (wide&NATIVE_LEGACY_BIT_EVICT)?1:0;}
    return on==1;
}
// g9a-nm-fix-1, the flicker lock (PLAN-gpu-G9.md 21, bit 42): the screen only ever goes forward, and once the presenter is off it changes at most once more
// and then stands still until the restart. native_legacy_hold: 0 live, 1 the presenter is off and the last change is still allowed, 2 still.
// Counts: [0] frames kept while a given-up GPU copy could still land, [1] frames retired unseen while still, [2] what the last change was (HOLD_*).
extern "C" {volatile uint32_t native_legacy_hold,native_legacy_hold_counts[3];extern volatile uint32_t native_gop_held,native_gop_copy_out;
    void amethyst_hold_text(void) __attribute__((weak));}
enum {HOLD_NONE=0,HOLD_COPIED=1,HOLD_LANDED=2,HOLD_AS_IT_WAS=3};
static bool nativeLegacyHoldOn() {
    static int on=-1;
    if(on<0) {uint64_t wide=0;on=PE_parse_boot_argn("amethyst-webkit-lc",&wide,sizeof(wide)) && (wide&NATIVE_LEGACY_HOLD_NEEDS)==NATIVE_LEGACY_HOLD_NEEDS?1:0;}
    return on==1;
}
// sp1 (NativeGOPPresent.h nge_*): the switch, bit 33; the driver's list of newest jobs; whether the presenter would take a frame now.
extern "C" {extern volatile uint64_t native_adreno_recent[16][3] __attribute__((weak)),native_adreno_drain[2] __attribute__((weak));}
// gr2f: the GPU driver's own counters of its frees (NativeAdrenoVm.cpp, NativeAdrenoUserClient.cpp).
extern "C" {extern volatile uint64_t native_adreno_vm_phase_us[2][8] __attribute__((weak)),native_adreno_vm_unmap_longest __attribute__((weak));
    extern volatile uint32_t native_adreno_vm_tree __attribute__((weak)),native_adreno_vm_tree_state[2] __attribute__((weak)),native_adreno_method_stats[20][4] __attribute__((weak));}
extern "C" bool native_legacy_gpu_ready(void);
static NgeCount native_legacy_early;
static bool nativeLegacyEarly() {
    static int on=-1;
    if(on<0) {uint64_t wide=0;on=PE_parse_boot_argn("amethyst-webkit-lc",&wide,sizeof(wide)) && (wide&NATIVE_LEGACY_BIT_EARLY)?1:0;}
    return on==1;
}
// G7f-2c-2 (sections 43-44): native_legacy_lat (NativeLegacyRequest.h) for the probe: [0..7] swap-to-retire latency buckets (ms <16 <33 <50
// <100 <200 <500 <1000 >=1000), [8] the longest (ms), [9..14] backlog at the first poll (0..4, 5+), [15] untracked (more than 8 open).
extern "C" {volatile uint32_t native_legacy_copy_lat[16];}
// G8a boot 4: the render backlog (submitted - retired) at the current swap's first fence poll, -1 unknown; the G8 presenter keeps it per
// offered frame for its [g8x] rows (NativeGOPPresenter.cpp). Log only.
extern "C" {volatile int32_t native_legacy_backlog=-1;}
// G8b-3 (NativeGOPPresent.h): the present policy's counters for the presenter's [g8p] row (a copy, written on the work loop; read for the log
// only), and whether amethyst-present is given (absent: the G8b-2 behaviour, every other stage built from this tree).
extern "C" {NgqState native_legacy_present;volatile int native_legacy_present_on;}
// 32-bit BGRA, plain ('BGRA') or in Apple's lossless-compressed spelling ('&BGA', one plane): the GPU that renders the surface here writes plain rows
// either way (no compression is implemented), so the bytes are the same.
static inline bool nativeBgra(uint32_t format,uint32_t planes) {
    return (format==0x42475241 && !planes) || (format==0x26424741 && planes<=1);
}
class NativeLegacyDisplay : public IOMobileFramebufferLegacy {
    OSDeclareDefaultStructors(NativeLegacyDisplay)
    IOMemoryMap *bootMapping=nullptr;
    uint32_t scanBudget=32;
    void *shadow=nullptr;uint64_t shadowBytes=0;bool shadowValid=false;
    bool primary=false;
    bool logicalPM=false;
    bool transferred=false;
    // Every request the validator accepted and the family has not retired yet. A client may submit swap N+1 while swap N is still on the GPU
    // (int-131: swap 3 was validated during swap 2's GPU copy and one remembered pointer lost swap 2, which then never retired and left
    // every wait on it busy), so more than one can be pending.
    const void *validated[8]={};
    bool isValidated(const OriginalLegacySwapRequest *request) const {
        if(!request)return false;
        for(auto entry: validated)if(entry==request)return true;
        return false;
    }
    void removeValidated(const OriginalLegacySwapRequest *request) {for(auto &entry: validated)if(entry==request)entry=nullptr;}
    bool addValidated(const OriginalLegacySwapRequest *request) {
        return native_legacy_track_request(validated,8,request);
    }
    const OriginalLegacySwapRequest *gpuRequest=nullptr;
    uint64_t gpuLength=0;
    bool gpuBypass=false;
    // The refresh tick runs on the family's work loop, the loop of the command gate that registers and removes the vsync clients, so the
    // client queue at +5592 never changes while the sender walks it.
    IOTimerEventSource *vsyncTimer=nullptr;
    uint64_t vsyncInterval=0,vsyncNext=0;
#if AMETHYST_G8C
    uint64_t vsyncCount=0;   // G8c: the vblank count the original sender's first argument carries
#endif
    unsigned vsyncHz=0;
    bool vsyncArmed=false;
    // G7f-1h: the copy's wait for the GPU (work loop only)
    IOTimerEventSource *fenceTimer=nullptr;
    native_legacy_fence_state fenceState={};
    uint64_t fenceBoundUs=0;
    void startFence() {
        unsigned ms=50;PE_parse_boot_argn("sheng-fb-fence",&ms,sizeof(ms));
        if(!ms || ms>5000 || !&native_adreno_fences || !primary || !bootMapping || fenceTimer)return;
        IOWorkLoop *loop=getWorkLoop();
        if(!loop)return;
        IOTimerEventSource *timer=IOTimerEventSource::timerEventSource(this,&NativeLegacyDisplay::fenceFired);
        if(!timer)return;
        if(loop->addEventSource(timer)!=kIOReturnSuccess){timer->release();return;}
        fenceBoundUs=uint64_t(ms)*1000;fenceTimer=timer;
        fenceState.hang_us=1000000;   // G7f-2c-2: a standing fence word is a hang after 1 s
        // G8b-3: amethyst-present=mailbox|fifo turns the present policy on (it needs this timer: the fence polls and the pacing hold).
        char mode[16]={};
        if(PE_parse_boot_arg_str("amethyst-present",mode,sizeof(mode))) {
            int valid=1;const int m=ngq_mode(mode,&valid);
            unsigned hz=0;PE_parse_boot_argn("sheng-vsync",&hz,sizeof(hz));if(hz>240)hz=0;
            ngq_init(&presentQueue,m,hz);presentOn=true;publishPresent();native_legacy_present_on=1;
            IOLog("AMETHYST G8: [g8p] present mode %s%s, pacing %llu us (%u Hz), skip instead of wait on, expiry drop on\n",m==NGQ_MAILBOX?"mailbox":"fifo",
                  valid?"":" (amethyst-present not mailbox|fifo: fifo)",(unsigned long long)presentQueue.min_interval_us,hz);
            thread_t thread=nullptr;   // sp1
            const bool rows=kernel_thread_start(timeThread,nullptr,&thread)==KERN_SUCCESS;
            if(rows)thread_deallocate(thread);
            IOLog("AMETHYST G8: [sp1] switch %s: a frame goes to the GPU copy before its drawing ended; time row %s\n",nativeLegacyEarly()?"on":"off",rows?"on":"NOT STARTED");
        }
    }
    NgqState presentQueue={};
    bool presentOn=false;
    void publishPresent() {native_legacy_present=presentQueue;}
    // G8b-3b (PLAN-gpu-G8.md §13.12): refused swaps are logged (the first 8 of the boot, 4 more after each render-server end) with why;
    // a full validated table is pruned; the render server's end resets the present policy and lets its leftover frame go.
    unsigned refusalsLeft=8,refusalsLogged=0,pruneRowsLeft=8,prunedTotal=0,goneCount=0;
    void logRefusal(const OriginalLegacySwapRequest *request,unsigned reason,OSObject *surface) {
        if(!refusalsLeft || !request)return;
        --refusalsLeft;++refusalsLogged;
        auto bytes=reinterpret_cast<const unsigned char *>(request);
        auto word=[&](unsigned offset){uint32_t value=0;memcpy(&value,bytes+offset,4);return value;};
        uint32_t rect[4]={};memcpy(rect,bytes+17,sizeof(rect));
        uint32_t width=0,height=0;getDisplayDimensions(&width,&height);
        const bool isSurface=surface && surface->metaCast("IOSurface");
        IOLog("AMETHYST G8: [g8r] swap refused %u: reason %u (%s); display %ux%u request %ux%u rect %u,%u %ux%u layers %x %x %x; surface %llux%llu "
              "format %08x planes %u; validated %u/8\n",refusalsLogged,reason,
              reason==1?"pipeline off":reason==2?"layers/surface slots":reason==3?"rect/size/options":reason==4?"surface format/size":reason==6?"validated table full":"?",
              width,height,word(816),word(820),rect[0],rect[1],rect[2],rect[3],word(792),word(796),word(800),
              isSurface?(unsigned long long)native_legacy_surface_width(surface):0ULL,isSurface?(unsigned long long)native_legacy_surface_height(surface):0ULL,
              isSurface?native_legacy_surface_format(surface):0u,isSurface?native_legacy_surface_planes(surface):0u,native_legacy_tracked(validated,8));
    }
public:   // G8b-3b: called from native_legacy_client_gone
    void clientGone() {
        ++goneCount;
        const OriginalLegacySwapRequest *head=pendingSwapRequest();
        const unsigned used=native_legacy_tracked(validated,8);
        const unsigned pruned=native_legacy_prune_requests(validated,8,reinterpret_cast<const unsigned char *>(this)+5472,2960,gpuRequest,nullptr);
        prunedTotal+=pruned;
        IOLog("AMETHYST G8: [g8r] render server gone %u: transferred %d gpu-request %d present ready %d held %d late %d fence-request %d head %d "
              "head-validated %d validated %u/8, %u stale dropped\n",goneCount,transferred?1:0,gpuRequest?1:0,presentQueue.ready?1:0,presentQueue.held?1:0,
              late.surface?1:0,fenceState.request?1:0,head?1:0,head && isValidated(head)?1:0,used,pruned);
        presentQueue.ready=nullptr;presentQueue.held=nullptr;publishPresent();
        dropLate(13);
        refusalsLeft=4;
        // A frame of the dead server held by the policy (wait/hold) or a fence wait: let the queue run again; a GPU copy still in flight is
        // ended by the presenter (abandon -> failure -> CPU copy), not here.
        if(transferred && !gpuRequest){transferred=false;kickSwapQueue();}
    }
protected:
    void stopFence() {
        if(!fenceTimer)return;
        fenceTimer->cancelTimeout();
        if(IOWorkLoop *loop=getWorkLoop())loop->removeEventSource(fenceTimer);
        OSSafeReleaseNULL(fenceTimer);fenceState={};dropLate(13);dropShown();
    }
    static void fenceFired(OSObject *owner,IOTimerEventSource *) {static_cast<NativeLegacyDisplay *>(owner)->fenceTick();}
    void fenceTick() {staleTick();lateTick();transferred=false;kickSwapQueue();}
    // 1: copy now. 0: the swap's GPU work is still running; polled again in 200 us (transferred holds the queue meanwhile). G7f-2c: 2 = the
    // bound passed (GAVE_UP): skip the copy. No reading or a stalled GPU still copies at once (owner decision 3).
    int gpuWrote(const OriginalLegacySwapRequest *request) {
        if(!fenceTimer)return 1;
        uint32_t submitted=0,retired=0;
        const bool known=native_adreno_fences(&submitted,&retired);
        uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
        uint64_t waited=0;
        const bool newSwap=fenceState.request!=request;
        if(newSwap)native_legacy_backlog=known?(int32_t)(submitted-retired):-1;
        const int step=native_legacy_fence_step(&fenceState,request,known,submitted,retired,ns/1000,fenceBoundUs,&waited);
        if(known) {
            if(newSwap && step!=NATIVE_LEGACY_FENCE_UNKNOWN && step!=NATIVE_LEGACY_FENCE_STALLED)
                native_legacy_lat_add(&latency,fenceState.target,submitted,retired,ns/1000);
            else native_legacy_lat_resolve(&latency,retired,ns/1000);
            publishLatency();
        }
        if(step==NATIVE_LEGACY_FENCE_POLL){fenceTimer->setTimeoutUS(200);return 0;}
        volatile uint32_t *c=native_legacy_copy_fence;
        c[0]=c[0]+1;
        if(waited)c[1]=c[1]+1;
        const unsigned at=step==NATIVE_LEGACY_FENCE_READY?2:step==NATIVE_LEGACY_FENCE_GAVE_UP?3:step==NATIVE_LEGACY_FENCE_UNKNOWN?4:5;
        c[at]=c[at]+1;
        if(waited>c[6])c[6]=uint32_t(waited>UINT32_MAX?UINT32_MAX:waited);
        c[7]=c[7]+uint32_t(waited/1000);
        native_legacy_early.wait_us+=waited;   // sp1
        return step==NATIVE_LEGACY_FENCE_GAVE_UP?2:1;
    }
    // sp1: this frame's drawing still runs, but its GPU copy can already be queued behind it. Everything else keeps the wait: the CPU copy, a frame
    // the pacing would hold or a newer one replaces, another app's unfinished job, a presenter that would not take it. Work loop only.
    bool gpuEarly=false;uint32_t gpuEarlyTarget=0;uint64_t gpuOfferedUs=0;
    static uint64_t nowUs() {uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);return ns/1000;}
    bool mayGoEarly(const OriginalLegacySwapRequest *request) {
        if(!nativeLegacyEarly() || native_legacy_early.broken || !presentOn || gpuBypass || !&native_adreno_recent || fenceState.request!=request || !fenceState.captured)return false;
        const void *newer=nullptr;memcpy(&newer,reinterpret_cast<const unsigned char *>(request)+2960,sizeof(newer));
        if(newer || !nge_paced(&presentQueue,nowUs()))return false;
        uint32_t submitted=0,retired=0;
        if(!native_adreno_fences(&submitted,&retired) || (int32_t)(fenceState.target-retired)<=0)return false;
        uint64_t job[16][2],tag=0;
        for(unsigned i=0;i<16;++i) {job[i][0]=native_adreno_recent[i][0];job[i][1]=native_adreno_recent[i][1];}
        memcpy(&tag,"backboar",8);   // the driver's tag: the first 8 characters of the process name
        return nge_own(job,16,submitted,retired,tag) && native_legacy_gpu_ready();
    }
    // gr2f's row, by the same thread: every 5 s in which the GPU driver freed something.
    static bool freeCount(NveCount *c) {
        if(!&native_adreno_vm_phase_us || !&native_adreno_vm_tree_state || !&native_adreno_method_stats)return false;
        const volatile uint64_t *p=native_adreno_vm_phase_us[1];
        *c={p[0],p[1]+p[2]+p[3]+p[4]+p[5],p[7]>>20,native_adreno_method_stats[4][0],native_adreno_method_stats[4][3],native_adreno_vm_tree_state[0],native_adreno_vm_tree_state[1]};
        return true;
    }
    static void freeRow(NveCount *last,uint64_t now,uint64_t from) {
        NveCount c={};char row[320];
        if(!freeCount(&c) || (c.frees==last->frees && c.bad==last->bad))return;
        const uint64_t longest=&native_adreno_vm_unmap_longest?__atomic_exchange_n(&native_adreno_vm_unmap_longest,0,__ATOMIC_RELAXED):0;
        if(nve_row(row,sizeof row,now/1000,(uint32_t)((now-from)/1000),&native_adreno_vm_tree && native_adreno_vm_tree,last,&c,longest)>0)IOLog("AMETHYST G8: %s\n",row);
        *last=c;
    }
    // sp1's row: a short look about 90 times a second (memory only, never waiting for the driver's lock), a row every 5 s in which a frame was shown.
    static void timeThread(void *,wait_result_t) {
        NgeCount last=native_legacy_early;uint64_t from=nowUs(),idle[8]={},cpuShown=native_legacy_cpu_shown;
        const bool cpus=&sheng_cpu_idle_mach!=nullptr;
        NveCount freed={};freeCount(&freed);   // gr2f
        for(unsigned c=0;cpus && c<8;++c)idle[c]=sheng_cpu_idle_mach((int)c);
        for(unsigned n=0;;++n) {
            IOSleep(9u+n*3u%5u);
            uint32_t submitted=0,retired=0;
            NgeCount &t=native_legacy_early;++t.looks;
            if(native_adreno_fences(&submitted,&retired)) {if(submitted!=retired)++t.busy;}
            else if(&native_adreno_drain && native_adreno_drain[0]) {++t.busy;++t.empty;}
            else ++t.unknown;
            const uint64_t now=nowUs();
            if(now-from<5000000)continue;
            uint64_t sum=0,most=0,span=0;nanoseconds_to_absolutetime((now-from)*1000,&span);
            for(unsigned c=0;cpus && c<8;++c) {
                const uint64_t i=sheng_cpu_idle_mach((int)c),was=i-idle[c],busy=was<span?span-was:0;
                idle[c]=i;sum+=busy;if(busy>most)most=busy;
            }
            const NgeCount b=t;const uint64_t shownNow=native_legacy_cpu_shown;char row[480];
            if((b.frames!=last.frames || shownNow!=cpuShown) &&
               nge_row(row,sizeof row,now/1000,(uint32_t)((now-from)/1000),nativeLegacyEarly(),&last,&b,shownNow-cpuShown,(unsigned)(sum*100/span),(unsigned)(most*100/span))>0)
                IOLog("AMETHYST G8: %s\n",row);
            freeRow(&freed,now,from);   // gr2f
            last=b;from=now;cpuShown=shownNow;
        }
    }
    // G7f-2c: the late frame (NativeLegacyRequest.h native_legacy_late_step); copiesDone counts frames that reached the scanout.
    native_legacy_late late={};
    native_legacy_lat latency={};
    void publishLatency() {
        volatile uint32_t *o=native_legacy_copy_lat;
        for(unsigned i=0;i<8;++i)o[i]=latency.hist[i];
        o[8]=latency.max_ms;
        for(unsigned i=0;i<6;++i)o[9+i]=latency.depth[i];
        o[15]=latency.overflow;
    }
    uint32_t copiesDone=0;
    void dropLate(unsigned counter) {
        if(!late.surface)return;
        if(counter<14)native_legacy_copy_fence[counter]=native_legacy_copy_fence[counter]+1;
        const_cast<OSObject *>(static_cast<const OSObject *>(late.surface))->release();late={};
    }
    // The CPU copy of a surface into the scanout, with kickOnce's checks; for the late frame (its swap is already retired, so no observers).
    bool lateCopy(OSObject *surface) {
        if(!surface || !surface->metaCast("IOSurface") || !bootMapping)return false;
        IOMemoryDescriptor *memory=native_legacy_surface_descriptor(surface);
        PE_Video video={};
        uint32_t width=0,height=0;getDisplayDimensions(&width,&height);
        const uint64_t sourceStride=native_legacy_surface_stride(surface),allocation=native_legacy_surface_allocation(surface);
        if(!memory || !memory->metaCast("IOMemoryDescriptor") || !native_legacy_surface_bounds(width,height,sourceStride,allocation,memory->getLength()) ||
           native_legacy_surface_width(surface)<width || native_legacy_surface_height(surface)<height ||
           !nativeBgra(native_legacy_surface_format(surface),native_legacy_surface_planes(surface)) ||
           PE_current_console(&video) || video.v_baseAddr!=bootMapping->getPhysicalAddress() ||
           video.v_width!=width || video.v_height!=height || video.v_depth!=32 || video.v_rotate ||
           !native_legacy_surface_bounds(width,height,video.v_rowBytes,bootMapping->getLength(),bootMapping->getLength()))return false;
        if(!native_legacy_prepare_scanout())return false;
        IOMemoryMap *source=memory->map(kIOMapAnywhere|kIOMapReadOnly);
        if(!source || !source->getVirtualAddress() || source->getLength()<allocation){OSSafeReleaseNULL(source);return false;}
        const bool ok=native_legacy_copy_pixels(reinterpret_cast<volatile void *>(bootMapping->getVirtualAddress()),bootMapping->getLength(),
            video.v_rowBytes,reinterpret_cast<const void *>(source->getVirtualAddress()),source->getLength(),sourceStride,width,height);
        __asm__ volatile("dsb sy" ::: "memory");
        OSSafeReleaseNULL(source);shadowValid=false;
        return ok;
    }
    // kb13: what the CPU put on the screen while the GPU still held an earlier frame. That GPU copy may land later, on top of it: when the
    // presenter hears its end, the newest frame is shown again. The surface is the one on the screen (no later swap was shown), so the client does
    // not draw into it. Work loop only.
    OSObject *shown=nullptr;bool shownBlank=false,shownNewer=false;
    void dropShown() {if(shown)shown->release();shown=nullptr;shownBlank=shownNewer=false;}
    void keepShown(OSObject *surface) {   // surface nullptr: black
        if(!nativeLegacyEvict())return;
        if(surface)surface->retain();
        dropShown();shown=surface;shownBlank=!surface;shownNewer=true;
    }
    // The flicker lock. Work loop only. outShown: the frame of a given-up GPU copy is on the screen (the CPU put it there), so its landing changes nothing.
    bool outShown=false,stalePending=false;
    unsigned holdPicture() {
        if(!nativeLegacyHoldOn())return 0;
        if(!native_legacy_hold && native_gop_held) {
            native_legacy_hold=1;
            IOLog("AMETHYST G8: [nmh] the presenter is off: the picture is held still until the restart, code -891; an old copy can still land: %u\n",native_gop_copy_out);
        }
        return native_legacy_hold;
    }
    bool copyOut() {return nativeLegacyHoldOn() && native_gop_copy_out;}
    void holdDone(unsigned how) {
        native_legacy_hold=2;native_legacy_hold_counts[2]=how;dropShown();
        if(how==HOLD_COPIED && amethyst_hold_text)amethyst_hold_text();   // in the same moment as the picture
        IOLog("AMETHYST G8: [nmh] the last change is made: %s; frames kept back before %u\n",how==HOLD_COPIED?"the newest finished picture":how==HOLD_LANDED?"the late copy landed":"none was needed",
              native_legacy_hold_counts[0]);
    }
    // A frame that must not be drawn now: kept as the newest (an old copy may still land), or not at all (still).
    bool holdsBack(OSObject *surface) {
        const unsigned h=holdPicture();
        if(h==2 || (h && !surface)) {native_legacy_hold_counts[1]=native_legacy_hold_counts[1]+1;return true;}   // black is no picture to hold
        if(!copyOut())return false;
        native_legacy_hold_counts[0]=native_legacy_hold_counts[0]+1;keepShown(surface);++copiesDone;return true;   // counted: a late frame that waits is older than this one
    }
    void staleTick() {if(stalePending)gpuStale();}
    // The late copy ended. True: nothing more to do here.
    bool holdStale() {
        if(!nativeLegacyHoldOn())return false;
        const unsigned h=holdPicture();
        stalePending=false;
        if(h==2)return true;
        if(native_legacy_frozen && !gpuRequest) {stalePending=true;if(fenceTimer)fenceTimer->setTimeoutUS(1000);return true;}   // the recovery's freeze: asked again after it
        if(h && !outShown) {holdDone(HOLD_LANDED);return true;}
        if(h && (!shownNewer || !shown)) {holdDone(HOLD_AS_IT_WAS);return true;}
        return false;
    }
public:   // called from native_legacy_gpu_stale
    void gpuStale() {
        if(holdStale())return;
        if(!shownNewer || gpuRequest || native_legacy_frozen)return;   // gpuRequest: a newer frame is already on its way to the GPU
        if(shown?lateCopy(shown):shownBlank && blackScreen()) {
            native_legacy_repaints=native_legacy_repaints+1;G8D_WHOLE();   // not copiesDone: no new frame, and a waiting late frame is newer than this one
            if(holdPicture())holdDone(HOLD_COPIED);
        }
    }
protected:
    bool blackScreen() {
        PE_Video v={};uint32_t w=0,h=0;getDisplayDimensions(&w,&h);
        if(!bootMapping || PE_current_console(&v) || v.v_baseAddr!=bootMapping->getPhysicalAddress() || v.v_width!=w || v.v_height!=h || v.v_depth!=32 || v.v_rotate ||
           !native_legacy_surface_bounds(w,h,v.v_rowBytes,bootMapping->getLength(),bootMapping->getLength()) || !native_legacy_prepare_scanout())return false;
        shadowValid=false;
        const bool ok=native_legacy_fill_pixels(reinterpret_cast<volatile void *>(bootMapping->getVirtualAddress()),bootMapping->getLength(),v.v_rowBytes,w,h,0xff000000U);
        __asm__ volatile("dsb sy" ::: "memory");
        return ok;
    }
    void lateTick() {
        if(!late.surface || !fenceTimer)return;
        uint32_t submitted=0,retired=0;
        const bool known=&native_adreno_fences && native_adreno_fences(&submitted,&retired);
        const OriginalLegacySwapRequest *pending=pendingSwapRequest();
        OSObject *pendingSurface=nullptr;
        if(pending)memcpy(&pendingSurface,reinterpret_cast<const unsigned char *>(pending)+2624,sizeof(pendingSurface));
        uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
        if(known){native_legacy_lat_resolve(&latency,retired,ns/1000);publishLatency();}
        const int step=native_legacy_late_step(&late,known,submitted,retired,copiesDone,pending!=nullptr,pendingSurface,ns/1000,250000);
        if(step==NATIVE_LEGACY_LATE_WAIT){fenceTimer->setTimeoutUS(1000);return;}
        if(native_legacy_frozen) {native_legacy_frozen_counts[1]=native_legacy_frozen_counts[1]+1;dropLate(12);return;}   // GR-1a2
        if(step==NATIVE_LEGACY_LATE_PRESENT && holdsBack(const_cast<OSObject *>(static_cast<const OSObject *>(late.surface)))) {G8D_WHOLE();dropLate(12);return;}
        if(step==NATIVE_LEGACY_LATE_PRESENT) {
            if(lateCopy(const_cast<OSObject *>(static_cast<const OSObject *>(late.surface)))){keepShown(const_cast<OSObject *>(static_cast<const OSObject *>(late.surface)));++copiesDone;G8D_WHOLE();native_legacy_cpu_shown=native_legacy_cpu_shown+1;dropLate(11);if(holdPicture())holdDone(HOLD_COPIED);}
            else dropLate(13);
            return;
        }
        dropLate(step==NATIVE_LEGACY_LATE_DROP?12:13);
    }
    bool vsyncWanted() const {
        const void *head=nullptr;memcpy(&head,reinterpret_cast<const unsigned char *>(this)+5592,sizeof(head));return head;
    }
    // Selector 72's registration of a vsync client ends in kickSwapQueue (slot 290), which arms the tick; the tick stops by itself once
    // the last client is removed.
    void armVsync() {
        if(!vsyncTimer || vsyncArmed || !vsyncWanted())return;
        vsyncArmed=true;vsyncNext=mach_absolute_time()+vsyncInterval;
        vsyncTimer->wakeAtTime(vsyncNext);native_legacy_vsync_observed(0,vsyncHz);
    }
    static void vsyncFired(OSObject *owner,IOTimerEventSource *) {static_cast<NativeLegacyDisplay *>(owner)->vsyncTick();}
    void vsyncTick() {
        vsyncArmed=false;
        if(!vsyncTimer)return;
        if(!vsyncWanted()){
#if AMETHYST_G8C
            ngv_idle(&native_legacy_vsync_judge);
#endif
            native_legacy_vsync_observed(2,vsyncHz);return;
        }
        const uint64_t now=mach_absolute_time();
#if AMETHYST_G8C
        ++vsyncCount;
        uint64_t nowNs=0,intervalNs=0;absolutetime_to_nanoseconds(now,&nowNs);absolutetime_to_nanoseconds(vsyncInterval,&intervalNs);
        const int head=vsyncWanted()?1:0;   // re-read right before the call (-822 when it went null under us)
        native_legacy_vsync_notify(this,vsyncCount,now,vsyncInterval);
        ngv_send(&native_legacy_vsync_judge,nowNs,intervalNs,vsyncCount,now,vsyncInterval,head,(unsigned)(nowNs/1000000000ull));
#else
        native_legacy_vsync_notify(this,now,mach_continuous_time(),vsyncInterval);
#endif
        native_legacy_vsync_observed(1,vsyncHz);
        vsyncNext+=vsyncInterval;
        if(vsyncNext<=now){
            vsyncNext=now+vsyncInterval;native_legacy_vsync_observed(3,vsyncHz);
#if AMETHYST_G8C
            ngv_late(&native_legacy_vsync_judge);
#endif
        }
        vsyncArmed=true;vsyncTimer->wakeAtTime(vsyncNext);
    }
    void startVsync() {
        unsigned hz=0;PE_parse_boot_argn("sheng-vsync",&hz,sizeof(hz));
        if(!hz || hz>240 || !primary || !bootMapping || vsyncTimer)return;
        IOWorkLoop *loop=getWorkLoop();
        if(!loop)return;
        IOTimerEventSource *timer=IOTimerEventSource::timerEventSource(this,&NativeLegacyDisplay::vsyncFired);
        if(!timer)return;
        if(loop->addEventSource(timer)!=kIOReturnSuccess){timer->release();return;}
        nanoseconds_to_absolutetime(1000000000ull/hz,&vsyncInterval);
        vsyncHz=hz;vsyncTimer=timer;native_legacy_vsync_observed(4,hz);
        // A client may already have registered: arm under the gate, like the registration does.
        loop->runAction([](OSObject *owner,void *,void *,void *,void *)->IOReturn {
            static_cast<NativeLegacyDisplay *>(owner)->armVsync();return kIOReturnSuccess;
        },this);
    }
    void stopVsync() {
        if(!vsyncTimer)return;
        vsyncTimer->cancelTimeout();
        if(IOWorkLoop *loop=getWorkLoop())loop->removeEventSource(vsyncTimer);
        OSSafeReleaseNULL(vsyncTimer);vsyncArmed=false;
    }
public:
    // Called by the GPU client's completion (any thread): the swap is finished on the framebuffer's work loop.
    void gpuComplete(int status) {
        struct Args {NativeLegacyDisplay *display;int status;} args={this,status};
        IOWorkLoop *loop=getWorkLoop();
        auto action=[](OSObject *,void *a0,void *,void *,void *)->IOReturn {
            Args *a=static_cast<Args *>(a0);a->display->finishGpuSwap(a->status);return kIOReturnSuccess;
        };
        if(loop)loop->runAction(action,this,&args);else finishGpuSwap(status);
    }
    void free() override {if(native_legacy_gone_display==this)native_legacy_gone_display=nullptr;stopFence();stopVsync();if(logicalPM){PMstop();logicalPM=false;}primary=false;OSSafeReleaseNULL(bootMapping);IOMobileFramebufferLegacy::free();}
    void stop(IOService *provider) override {
        if(native_legacy_gone_display==this)native_legacy_gone_display=nullptr;
        stopFence();stopVsync();
        transferred=false;for(auto &entry: validated)entry=nullptr;gpuRequest=nullptr;
        if(logicalPM){PMstop();logicalPM=false;}
        primary=false;IOMobileFramebufferLegacy::stop(provider);OSSafeReleaseNULL(bootMapping);
    }
    // The panel is already lit by the firmware's GOP framebuffer, which is the one thing the original code's power-state word (display+5840,
    // the "powered" half of the state pair next to +5836) is meant to say; the platform subclass that normally writes it is not part of this
    // port, so without it the user client's wait (selector 6) answers kIOReturnBusy forever and the compositor never presents. This is the
    // original state setter (virtual 354, the one the original code calls with this same request shape) with only the powered word named.
    void announcePoweredByFirmware() {
        struct StateRequest {uint32_t skipRequested,requested,skipPowered,powered;uint8_t changed;uint8_t pad[11];} request={1,0,0,1,1,{}};
        typedef int (*Setter)(void *,StateRequest *,bool);
        Setter setter=reinterpret_cast<Setter *>(*reinterpret_cast<void **>(this))[354];
        setter(this,&request,false);
    }
    bool start(IOService *provider) override {
        if(!startDisplay(provider))return false;
        startVsync();startFence();native_legacy_gone_display=this;return true;
    }
    bool startDisplay(IOService *provider) {
        if(!IOMobileFramebufferLegacy::start(provider))return false;
        if(primary && bootMapping)announcePoweredByFirmware();
        unsigned enabled=0;enabled=legacyArg("offline-legacy-pm",1,enabled);
        if(!enabled)return true;
        unsigned phase=0;phase=legacyArg("offline-legacy-phase",4,phase);
        if(enabled!=1 || phase!=4 || !provider || !bootMapping || !primary) {
            native_legacy_pm_observed(1,kIOReturnNotReady,0);IOMobileFramebufferLegacy::stop(provider);return false;
        }
        // Actual IOKit PM lifecycle for logical scanout scheduling only. GOP
        // provides no panel power switch: neither state advertises physical
        // power output, power control or a hardware power transition.
        static IOPMPowerState states[2]={};
        states[0].version=states[1].version=1;
        states[1].capabilityFlags=kIOPMDeviceUsable;
        PMinit();logicalPM=initialized;
        if(!logicalPM){native_legacy_pm_observed(1,kIOReturnNotReady,0);IOMobileFramebufferLegacy::stop(provider);return false;}
        provider->joinPMtree(this);
        IOReturn status=registerPowerDriver(this,states,2);native_legacy_pm_observed(1,status,0);
        if(status==kIOReturnSuccess){status=changePowerStateToPriv(1);native_legacy_pm_observed(2,status,1);}
        if(status!=kIOReturnSuccess){PMstop();logicalPM=false;IOMobileFramebufferLegacy::stop(provider);return false;}
        return true;
    }
    IOReturn setPowerState(unsigned long ordinal,IOService *device) override {
        if(!logicalPM)return IOMobileFramebufferLegacy::setPowerState(ordinal,device);
        if(ordinal>1 || !bootMapping){native_legacy_pm_observed(3,kIOReturnUnsupported,ordinal);return kIOReturnUnsupported;}
        native_legacy_pm_observed(3,kIOReturnSuccess,ordinal);
        IOReturn status=IOMobileFramebufferLegacy::setPowerState(ordinal,device);
        native_legacy_pm_observed(4,status,ordinal);return status;
    }
#if AMETHYST_G8D2
    // G8d boot 2 (PLAN-gpu-G8.md section 13.29 B1, owner D1): iOS's display power request. Locking calls the power controller's
    // request_power_change, which calls this slot with the state (0 off, 1 on; boot 1 logged powerstate0/1 at each lock and wake).
    // The panel is asked first (AmethystPanel.cpp: DCS 28/10 off, 11/29 on, checked, retried once, on its own thread call, so this
    // returns at once), then the original slot 229 runs as before (it records the state through the command gate).
    IOReturn requestPowerChange(uint64_t state,void *argument) override {
        native_legacy_display_power_requests=native_legacy_display_power_requests+1;
        native_legacy_display_power_state=state?1:0;
        if(amethyst_panel_display)amethyst_panel_display(state?1:0);
        const IOReturn status=IOMobileFramebufferLegacy::requestPowerChange(state,argument);
        IOLog("AMETHYST G8: [g8l] display power request %llu (%u): original slot 229 %#x\n",state,native_legacy_display_power_requests,status);
        return status;
    }
#endif
    // The explicit offline system-client experiment publishes only the real
    // GOP mode. Unknown backend calls retain their stop-with-caller guards.
    void registerService(IOOptionBits options=0) override {
        unsigned enabled=0;PE_parse_boot_argn("offline-legacy-register",&enabled,sizeof(enabled));
        if(enabled!=1)native_legacy_backend_guard(84,this,__builtin_return_address(0));
        // Nothing in the family publishes IOMFBDisplayRefresh (its platform subclass does), and without it the render server keeps its own
        // 1/60 s heartbeat (int-210: refresh=0). Publish it before any client can find the display, only when sheng-vsync asks for more.
        unsigned hz=0;PE_parse_boot_argn("sheng-vsync",&hz,sizeof(hz));
#if AMETHYST_G8C
        // G8c: published at 60 Hz too (the original publishes IOMFBDisplayRefresh whatever the rate), so the render server can see one.
        if(primary && hz>=60 && hz<=240){const bool ok=native_legacy_set_refresh_properties(this);native_legacy_vsync_observed(5,hz);
            IOLog("AMETHYST G8: [g8v] refresh properties published at %u Hz: %s\n",hz,ok?"ok":"FAILED");}
#else
        if(primary && hz>60 && hz<=240)native_legacy_set_refresh_properties(this);
#endif
        IOService::registerService(options);native_legacy_registration_observed(this);
    }
    bool isMainDisplay() override {return primary;}
    // The render server paces its display timer by the minimum refresh interval in IOMFBDisplayRefresh (int-209: no vsync client ever
    // registered, frames came every 16.7 ms), and the generic slot 301 fixes it at 1/60 s. With sheng-vsync=<Hz> it reports the panel's
    // own rate instead; the maximum interval and the step keep the original values. Words in 32.32 seconds, then their mach times.
    bool getRefreshAttributes(uint64_t *words,bool fixed) override {
        if(!IOMobileFramebufferLegacy::getRefreshAttributes(words,fixed) || !words)return false;
        unsigned hz=0;PE_parse_boot_argn("sheng-vsync",&hz,sizeof(hz));
        if(hz<=60 || hz>240)return true;
        const uint64_t interval=(1ull<<32)/hz;
        uint64_t machTime=0;nanoseconds_to_absolutetime(interval*1000000000ull>>32,&machTime);
        words[0]=interval;words[1]=machTime;
        if(fixed){words[2]=interval;words[3]=machTime;}
        native_legacy_vsync_observed(5,hz);
        return true;
    }
    // A swap the client submitted while the previous one was still on its way (transferred) is not kicked by the family again: without the
    // re-kick after each retirement it waited for the next submission (int-143: every offer came one frame late, a still screen showed the
    // previous frame until the user touched it again). A retirement inside a kick only asks the running kick to loop.
    bool kicking=false,rekick=false;
    void kickSwapQueue() override {
        armVsync();
        if(kicking){rekick=true;return;}
        kicking=true;
        do {
            rekick=false;
            kickOnce();
            gpuBypass=false;
        } while(rekick && !transferred);
        kicking=false;
    }
    void kickOnce() {
        unsigned enabled=0;enabled=legacyArg("offline-legacy-transfer",1,enabled);
        if(enabled!=1 || transferred || !logicalPM || !bootMapping || !primary)return;
        if(gpuRequest) {   // f0: the GPU still copies a frame; its completion (or its 100 ms limit) ends in finishGpuSwap, which kicks again
            nativeLegacyF0(NATIVE_LEGACY_F0_KICKS);
            if(nativeLegacySwitch(NATIVE_LEGACY_BIT_F0)) {transferred=true;return;}
        }
        const OriginalLegacySwapRequest *request=pendingSwapRequest();
        if(!request || !isValidated(request))return;
        // This bounded first-frame transfer preserves the original queue's
        // resource ownership. Separately gated retirement follows the copy;
        // neither path signals a hardware fence, announces a vblank or
        // claims general producer synchronization.
        // The owned GPU instrument completes its work before submission.
        // The separate original software-renderer experiment uses completed
        // synchronous CPU surfaces, with no GPU or display fence fabricated.
        OSObject *surface=nullptr;
        memcpy(&surface,reinterpret_cast<const unsigned char *>(request)+2624,sizeof(surface));
        if(!surface && holdsBack(nullptr)) {G8D_WHOLE();transferred=true;finishTransfer(request);return;}
        if(!surface) {
            // Validated blank swap (all layers disabled over black): solid-fill the actual GOP.
            PE_Video blank={};
            uint32_t bw=0,bh=0;getDisplayDimensions(&bw,&bh);
            uint64_t blankLength=(uint64_t)bw*bh*4;
            if(PE_current_console(&blank) || blank.v_baseAddr!=bootMapping->getPhysicalAddress() ||
               blank.v_width!=bw || blank.v_height!=bh || blank.v_depth!=32 || blank.v_rotate ||
               !native_legacy_surface_bounds(bw,bh,blank.v_rowBytes,bootMapping->getLength(),bootMapping->getLength())) {
                native_legacy_transfer_observed(kIOReturnNotReady,request,0);return;
            }
            if(!native_legacy_prepare_scanout()) {native_legacy_transfer_observed(kIOReturnNotReady,request,0);return;}
            if(!native_legacy_fill_pixels(reinterpret_cast<volatile void *>(bootMapping->getVirtualAddress()),
                bootMapping->getLength(),blank.v_rowBytes,bw,bh,0xff000000U)) {
                native_legacy_transfer_observed(kIOReturnBadArgument,request,0);return;
            }
            __asm__ volatile("dsb sy" ::: "memory");
            shadowValid=false;
            transferred=true;
            native_legacy_frame_observed(1,0,0,0,0,0);
            {const uint32_t colors[4]={0xff000000U,0,0,0};const uint64_t counts[4]={(uint64_t)bw*bh,0,0,0};native_legacy_frame_colors_observed(colors,counts,0);}
            native_legacy_transfer_observed(kIOReturnSuccess,request,blankLength);
            ++copiesDone;G8D_WHOLE();keepShown(nullptr);
            finishTransfer(request);
            return;
        }
        if(!surface->metaCast("IOSurface"))return;
        if(holdPicture()==2) {native_legacy_hold_counts[1]=native_legacy_hold_counts[1]+1;transferred=true;finishTransfer(request);return;}
        if(native_legacy_frozen) {   // GR-1a2: keep the last good frame
            native_legacy_frozen_counts[0]=native_legacy_frozen_counts[0]+1;
            transferred=true;finishTransfer(request);return;
        }
        // G7f-1h: the copy reads what the GPU writes: wait for the swap's fence before anything else, so a poll costs one fence read (no
        // validation, no scanout claim). The amethyst display-only build has no GPU offer, so every surface frame takes the CPU copy.
        // G8b-3 (NativeGOPPresent.h): with amethyst-present, the policy decides first (not for the CPU copy after a failed GPU copy).
        int wrote=presentOn && !gpuBypass && presentQueue.ready==request?1:gpuWrote(request);
        const bool early=wrote==0 && mayGoEarly(request);   // sp1
        const NgqState before=presentQueue;
        if(early)wrote=1;
        if(presentOn && !gpuBypass) {
            const void *newer=nullptr;memcpy(&newer,reinterpret_cast<const unsigned char *>(request)+2960,sizeof(newer));
            uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
            uint64_t hold=0;
            const int d=ngq_decide(&presentQueue,request,wrote==0?NGQ_RUNNING:wrote==2?NGQ_GAVE_UP:NGQ_READY,newer!=nullptr,ns/1000,&hold);
            publishPresent();
            if(d==NGQ_WAIT) {transferred=true;return;}   // gpuWrote armed the 200 us poll
            if(d==NGQ_HOLD) {fenceTimer->setTimeoutUS(hold?hold:1);transferred=true;return;}
            if(d==NGQ_SKIP)G8D_SKIPPED(request);   // G8d: its change carries into the next offer
            if(d==NGQ_SKIP) {dropLate(12);transferred=true;finishTransfer(request);return;}   // retired without presenting
            wrote=d==NGQ_LATE?2:1;   // LATE: G7f-2c's late frame below; PRESENT: on
        }
        if(!wrote) {transferred=true;return;}
        if(wrote==2) {
            // G7f-2c: the GPU missed the bound. Copying now put half-drawn frames on screen (the app-opening flicker): the scanout keeps the
            // last completed frame instead and the swap is retired as before. Its surface becomes the late frame unless a newer swap is
            // already queued behind it (that one is presented instead).
            const void *next=nullptr;memcpy(&next,reinterpret_cast<const unsigned char *>(request)+2960,sizeof(next));
            native_legacy_copy_fence[10]=native_legacy_copy_fence[10]+1;
            G8D_SKIPPED(request);
            dropLate(12);
            if(next)native_legacy_copy_fence[12]=native_legacy_copy_fence[12]+1;
            else {
                surface->retain();
                uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
                uint32_t submittedNow=fenceState.target,retiredNow=0;
                if(&native_adreno_fences)native_adreno_fences(&submittedNow,&retiredNow);
                late={surface,fenceState.target,copiesDone,submittedNow,ns/1000};
                if(fenceTimer)fenceTimer->setTimeoutUS(1000);
            }
            transferred=true;
            finishTransfer(request);
            return;
        }
        IOMemoryDescriptor *memory=native_legacy_surface_descriptor(surface);
        PE_Video video={};
        uint32_t width=0,height=0;getDisplayDimensions(&width,&height);
        uint64_t length=(uint64_t)width*height*4;
        uint64_t sourceStride=native_legacy_surface_stride(surface);
        uint64_t allocation=native_legacy_surface_allocation(surface);
        if(!memory || !memory->metaCast("IOMemoryDescriptor") || !native_legacy_surface_bounds(width,height,sourceStride,allocation,memory->getLength()) ||
           native_legacy_surface_width(surface)<width || native_legacy_surface_height(surface)<height ||
           !nativeBgra(native_legacy_surface_format(surface),native_legacy_surface_planes(surface)) ||
           PE_current_console(&video) || video.v_baseAddr!=bootMapping->getPhysicalAddress() ||
           video.v_width!=width || video.v_height!=height || video.v_depth!=32 || video.v_rotate ||
           !native_legacy_surface_bounds(width,height,video.v_rowBytes,bootMapping->getLength(),bootMapping->getLength())) {
            native_legacy_transfer_observed(kIOReturnNotReady,request,0);return;
        }
        {const uint32_t want=amethyst_kb_probe_request;if(want!=amethyst_kb_probe_done) {amethyst_kb_probe_done=want;amethyst_kb_probe(want,memory,surface,width,height,sourceStride,allocation,video);}}
        // The diagnostic renderer repaints the page over the scanout until it is told the system owns the display; the GPU path needs that as much
        // as the CPU copy (int-093: accepted swaps were GPU-copied under a page that kept drawing).
        if(!gpuBypass) {
            if(!native_legacy_prepare_scanout()) {native_legacy_transfer_observed(kIOReturnNotReady,request,0);return;}
        }
        if(gpuRequest && gpuRequest==request)nativeLegacyF0(NATIVE_LEGACY_F0_TWICE);   // f0: only possible without the switch (-877 with it)
        if(!gpuBypass)G8D_NEXT(request);
        if(!gpuBypass && native_legacy_gpu_offer(this,memory,sourceStride,width,height)) {
            // The GPU writes the scanout memory behind the CPU's back: the differential copy's picture of it is stale from now on.
            native_legacy_swap_stage(1);
            shadowValid=false;gpuRequest=request;gpuLength=length;transferred=true;dropShown();if(nativeLegacyEvict())dropLate(12);
            gpuEarly=early;gpuOfferedUs=nowUs();
            if(early) {++native_legacy_early.early;gpuEarlyTarget=fenceState.target;fenceState.request=nullptr;fenceTimer->cancelTimeout();}   // a CPU copy later waits anew
            return;
        }
        if(early) {   // refused after all: never the CPU copy of an unfinished frame, wait as before (gpuWrote's 200 us poll is armed)
            ++native_legacy_early.refused;presentQueue=before;publishPresent();transferred=true;return;
        }
        if(!gpuBypass && holdsBack(surface)) {G8D_WHOLE();transferred=true;finishTransfer(request);return;}
        IOMemoryMap *source=memory->map(kIOMapAnywhere|kIOMapReadOnly);
        if(!source || !source->getVirtualAddress() || source->getLength()<allocation) {
            OSSafeReleaseNULL(source);native_legacy_transfer_observed(kIOReturnNoMemory,request,0);return;
        }
        if(!native_legacy_copy_layout(reinterpret_cast<volatile void *>(bootMapping->getVirtualAddress()),
            bootMapping->getLength(),video.v_rowBytes,reinterpret_cast<const void *>(source->getVirtualAddress()),
            source->getLength(),sourceStride,width,height)) {
            OSSafeReleaseNULL(source);native_legacy_transfer_observed(kIOReturnBadArgument,request,0);return;
        }
        // M0 (PLAN-gpu-G7f.md section 37): with amethyst-color=1, the average colour of a 3x3 grid over the frame, at most every 2 s, to tell
        // a channel swap from a washed-out (XR10) blur material. Every 8th pixel of every 8th row (about 52k reads); observation only.
        {
            static int colorProbe=-1;static uint64_t colorNext;
            if(colorProbe<0){unsigned v=0;colorProbe=PE_parse_boot_argn("amethyst-color",&v,sizeof(v)) && v==1;}
            const uint64_t now=mach_absolute_time();
            if(colorProbe==1 && now>=colorNext) {
                uint64_t interval=0;nanoseconds_to_absolutetime(2000000000ULL,&interval);colorNext=now+interval;
                uint32_t rgb[9];
                if(native_legacy_frame_grid(reinterpret_cast<const void *>(source->getVirtualAddress()),source->getLength(),sourceStride,width,height,8,rgb)) {
                    uint64_t ns=0;absolutetime_to_nanoseconds(now,&ns);
                    IOLog("AMETHYST M0: color t=%llu ms grid %06x %06x %06x | %06x %06x %06x | %06x %06x %06x\n",(unsigned long long)(ns/1000000ULL),
                          rgb[0],rgb[1],rgb[2],rgb[3],rgb[4],rgb[5],rgb[6],rgb[7],rgb[8]);
                }
            }
        }
        // The two content scans read every pixel again; they only describe the first frames (the probe keeps 32).
        if(scanBudget) {
            --scanBudget;
            uint64_t scan[5];
            if(native_legacy_frame_scan(reinterpret_cast<const void *>(source->getVirtualAddress()),source->getLength(),sourceStride,width,height,scan))
                native_legacy_frame_observed(0,scan[0],scan[1],scan[2],scan[3],scan[4]);
            uint32_t colors[4];uint64_t counts[4],other=0;
            if(native_legacy_frame_colors(reinterpret_cast<const void *>(source->getVirtualAddress()),source->getLength(),sourceStride,width,height,colors,counts,&other))
                native_legacy_frame_colors_observed(colors,counts,other);
        }
        if(!native_legacy_prepare_scanout()) {
            OSSafeReleaseNULL(source);native_legacy_transfer_observed(kIOReturnNotReady,request,0);return;
        }
        uint64_t copyStart;__asm__ volatile("isb\n\tmrs %0, cntpct_el0":"=r"(copyStart));
        uint64_t stored=UINT64_MAX;
        {
            // Store only what changed since the previous frame (the scanout memory is slow device memory).
            uint64_t need=(uint64_t)width*height*4;
            // Differential copy is opt-in (sheng-fb-diff=1): on hardware it reads the whole source every frame and was not faster
            // than the plain copy (143-285 ms per swap either way), and the first boots with it were followed by an unresponsive
            // lock screen that disappeared with the plain copy (int-005).
            static int diffOff=-1;
            if(diffOff<0){unsigned v=0;PE_parse_boot_argn("sheng-fb-diff",&v,sizeof v);diffOff=(v!=1);}
            if(!diffOff && !shadow && need<=(64ull<<20)){shadow=IOMallocAligned((vm_size_t)need,16384);if(shadow){shadowBytes=need;shadowValid=false;}}
            if(!diffOff && shadow && shadowBytes>=need)
                stored=native_legacy_copy_diff(reinterpret_cast<volatile void *>(bootMapping->getVirtualAddress()),
                    bootMapping->getLength(),video.v_rowBytes,reinterpret_cast<const void *>(source->getVirtualAddress()),
                    source->getLength(),sourceStride,width,height,shadow,shadowValid);
            if(stored!=UINT64_MAX)shadowValid=true;
        }
        if(stored==UINT64_MAX) {
            shadowValid=false;
            if(!native_legacy_copy_pixels(reinterpret_cast<volatile void *>(bootMapping->getVirtualAddress()),
                bootMapping->getLength(),video.v_rowBytes,reinterpret_cast<const void *>(source->getVirtualAddress()),
                source->getLength(),sourceStride,width,height)) {
                OSSafeReleaseNULL(source);native_legacy_transfer_observed(kIOReturnBadArgument,request,0);return;
            }
            stored=length;
        }
        __asm__ volatile("dsb sy" ::: "memory");
        {uint64_t copyEnd;__asm__ volatile("isb\n\tmrs %0, cntpct_el0":"=r"(copyEnd));native_legacy_copy_timing_observed(copyEnd-copyStart,stored);}
        OSSafeReleaseNULL(source);transferred=true;
        native_legacy_transfer_observed(kIOReturnSuccess,request,length);
        ++copiesDone;G8D_WHOLE();native_legacy_cpu_shown=native_legacy_cpu_shown+1;
        if(!gpuBypass)keepShown(surface);   // kb13: not the CPU copy of the late frame itself
        if(gpuBypass)outShown=true;
        if(holdPicture())holdDone(HOLD_COPIED);
        finishTransfer(request);
    }
    // The GPU client reported its copy (status 0) or lost it. Success retires the swap like a finished copy; anything else uses the CPU copy.
    void finishGpuSwap(int status) {
        const OriginalLegacySwapRequest *request=gpuRequest;
        if(!request)return;
        gpuRequest=nullptr;
        if(status==0) {
            ++native_legacy_early.frames;native_legacy_early.copy_us+=nowUs()-gpuOfferedUs;   // sp1
            uint32_t submitted=0,retired=0;
            if(gpuEarly && native_adreno_fences(&submitted,&retired) && (int32_t)(retired-gpuEarlyTarget)<0 && !native_legacy_early.broken++)
                IOLog("AMETHYST G8: [sp1] a copy ended before its drawing (job %u, finished %u): code -881, no frame goes early any more\n",gpuEarlyTarget,retired);
            native_legacy_transfer_observed(kIOReturnSuccess,request,gpuLength);
            if(holdPicture()==1)holdDone(HOLD_LANDED);   // it was on its way when the presenter went off: the last change
            finishTransfer(request,true);return;
        }
        if(gpuEarly)++native_legacy_early.unfinished;   // sp1
        outShown=false;
        if(holdPicture()==2) {finishTransfer(request,true);return;}
        // G8b-3: a copy that only missed the deadline while a newer swap waits is dropped (no CPU copy of an old frame).
        if(presentOn) {
            const void *newer=nullptr;memcpy(&newer,reinterpret_cast<const unsigned char *>(request)+2960,sizeof(newer));
            if(ngq_expired(&presentQueue,status,newer!=nullptr)) {publishPresent();finishTransfer(request,true);return;}
        }
        if(native_legacy_frozen) {native_legacy_frozen_counts[2]=native_legacy_frozen_counts[2]+1;finishTransfer(request,true);return;}   // GR-1a2: no CPU copy
        native_legacy_gpu_fallback_observed(status);
        transferred=false;gpuBypass=true;kickSwapQueue();
    }
    // Separately gated retirement after a real scanout store, shared by copied and blank frames.
    void finishTransfer(const OriginalLegacySwapRequest *request,bool force=false) {
        unsigned retire=0,cpuPresent=0;
        PE_parse_boot_argn("offline-legacy-retire",&retire,sizeof(retire));
        cpuPresent=legacyArg("offline-legacy-cpu-present",1,cpuPresent);
        if(retire==1 || cpuPresent==1 || force) {
            // Only after the real copy and store barrier: select the actual
            // pending head and let the unchanged family release it and wake
            // waiters. This reports memory scanout completion, not a panel
            // vblank or hardware fence. Producer completion must precede
            // submission; this does not implement asynchronous GPU sync.
            // G7f-1i: also when the client queued the next swap during this one's fence wait (native_legacy_take_head).
            int why=0;
            const int taken=native_legacy_take_head_why(reinterpret_cast<unsigned char *>(this)+5472,request,2960,&why);
            if(!taken) {
                native_legacy_copy_fence[9]=native_legacy_copy_fence[9]+1;
                // G8b-1: the queue's shape at the first 8 refusals (the check that refused; whether this came from the GPU path), log only.
                if(native_legacy_copy_fence[9]<=8)IOLog("AMETHYST G8: [g8q] retirement refused %u: check %d (%s), %s path, gpu swap %s\n",native_legacy_copy_fence[9],why,
                    why==1?"no request":why==2?"a current request still set":why==3?"head is another request or none":why==4?"previous is not the head field":
                    why==5?"alone but tail elsewhere":why==6?"follower's previous elsewhere":why==7?"follower but tail still here":"?",force?"GPU":"CPU",gpuRequest?"pending":"none");
                nativeLegacyF0(NATIVE_LEGACY_F0_REFUSED);
                if(!nativeLegacySwitch(NATIVE_LEGACY_BIT_RETIRE))return;
                // The request was already moved or cancelled. Keeping transferred set would hold back every later frame, so let the queue go
                // on. Fix by UniXNU/GopFramebuffer 33e1ccb, backport idea and test by bluekyeet (IOS4Amethyst/UniXNU-amethyst 04fbf2f).
                nativeLegacyF0(NATIVE_LEGACY_F0_RELEASED);
                removeValidated(request);
                transferred=false;
                const OriginalLegacySwapRequest *head=pendingSwapRequest();
                if(head && head!=request)kickSwapQueue();
                return;
            }
            if(taken==2)native_legacy_copy_fence[8]=native_legacy_copy_fence[8]+1;
            removeValidated(request);
            IOMobileFramebufferLegacy::completeCurrentSwap();
            native_legacy_retirement_observed(this);
            // The unchanged family has retired this generation and released
            // its current reference. Permit the next independently validated
            // single pending frame. Keep the latch set while completion can
            // reenter this method, and whenever retirement remains disabled.
            transferred=false;
            kickSwapQueue();
        }
    }
    IOReturn collectCompletionReports(uint32_t,void *,uint32_t *count,uint32_t) override {
        // The original completion helper passes null optional outputs and
        // ignores this IOReturn. GOP exposes no hardware completion telemetry.
        if(count)*count=0;
        return kIOReturnUnsupported;
    }
    bool validateSwap(const OriginalLegacySwapRequest *request) override {
        // Qualified original request fields are packed; use memcpy for each
        // access. Accept only one full-frame, untransformed, nonplanar BGRA
        // surface with real original backing memory. No generic capability
        // or success is supplied for other layer/format/geometry contracts.
        auto bytes=reinterpret_cast<const unsigned char *>(request);
        auto word=[&](unsigned offset){uint32_t value=0;memcpy(&value,bytes+offset,4);return value;};
        OSObject *surface=nullptr;unsigned reason=1;bool accepted=false;
        unsigned enabled=0;enabled=legacyArg("offline-legacy-validate",1,enabled);
        unsigned transfer=0,cpuPresent=0,retire=0;
        transfer=legacyArg("offline-legacy-transfer",1,transfer);
        cpuPresent=legacyArg("offline-legacy-cpu-present",1,cpuPresent);
        PE_parse_boot_argn("offline-legacy-retire",&retire,sizeof(retire));
        // Fail closed before accepting a swap that would remain pending forever.
        if(!native_legacy_pipeline_enabled(enabled,transfer,cpuPresent,retire))enabled=0;
        if(enabled==1 && logicalPM && primary && bootMapping && request) {
            reason=2;OSObject *surfaces[4]={};memcpy(surfaces,bytes+2624,sizeof(surfaces));surface=surfaces[0];
            uint32_t width=0,height=0;getDisplayDimensions(&width,&height);
            if(surface && surface->metaCast("IOSurface") && !surfaces[1] && !surfaces[2] && !surfaces[3] &&
               native_legacy_single_layer_state(word(792),word(796),word(800))) {
                reason=3;bool rectangles=true;
                const unsigned rectOffsets[]={17,81};
                for(unsigned offset: rectOffsets) {
                    uint32_t rect[4]={};memcpy(rect,bytes+offset,sizeof(rect));
                    rectangles=rectangles && rect[0]==0 && rect[1]==0 && rect[2]==width && rect[3]==height;
                }
                bool options=true;for(unsigned offset=804;offset<=812;offset+=4)options=options && word(offset)==0;
                if(width && height && rectangles && options && word(816)==width && word(820)==height) {
                    reason=4;
                    IOMemoryDescriptor *memory=native_legacy_surface_descriptor(surface);
                    // A surface larger than the display (rows or lines padded to the GPU's alignment) is accepted: only the visible rectangle,
                    // which the request's rectangles already name as the whole display, is copied.
                    if(native_legacy_surface_width(surface)>=width && native_legacy_surface_height(surface)>=height &&
                       nativeBgra(native_legacy_surface_format(surface),native_legacy_surface_planes(surface)) &&
                       memory && memory->metaCast("IOMemoryDescriptor") &&
                       native_legacy_surface_bounds(width,height,native_legacy_surface_stride(surface),
                           native_legacy_surface_allocation(surface),memory->getLength())) {
                        reason=0;accepted=true;
                    } else {
                        native_legacy_surface_rejected(native_legacy_surface_width(surface),native_legacy_surface_height(surface),
                            native_legacy_surface_format(surface),native_legacy_surface_planes(surface),native_legacy_surface_stride(surface),
                            native_legacy_surface_allocation(surface),memory?memory->getLength():0);
                    }
                }
            }
        }
        if(!accepted && reason==2 && !surface && enabled==1) {
            // No surface in any slot and every updated layer disabled over black: present a blank screen.
            OSObject *none[4]={};memcpy(none,bytes+2624,sizeof(none));
            uint32_t width=0,height=0;getDisplayDimensions(&width,&height);
            bool options=true;for(unsigned offset=804;offset<=812;offset+=4)options=options && word(offset)==0;
            if(!none[0] && !none[1] && !none[2] && !none[3] && width && height && options &&
               word(816)==width && word(820)==height && native_legacy_blank_state(word(792),word(796),word(800))) {
                reason=5;accepted=true;
            }
        }
        if(accepted && !addValidated(request)) {
            // G8b-3b: the table is full: drop entries of swaps the family no longer holds (never retired), then try once more.
            const unsigned pruned=native_legacy_prune_requests(validated,8,reinterpret_cast<const unsigned char *>(this)+5472,2960,gpuRequest,request);
            prunedTotal+=pruned;
            if(pruned && pruneRowsLeft){--pruneRowsLeft;IOLog("AMETHYST G8: [g8r] validated table full: %u stale entries dropped (%u this boot)\n",pruned,prunedTotal);}
            if(!pruned || !addValidated(request)){accepted=false;reason=6;}
        }
        if(!accepted)removeValidated(request);
        if(!accepted)logRefusal(request,reason,surface);   // G8b-3b
        native_legacy_swap_validation_observed(accepted,reason,request,surface);return accepted;
    }
    // The original slot-188 caller passes a uint32_t output and consumes an
    // IOReturn. Its implementation assumes an AppleARMIODevice provider.
    // Query our actual generic provider instead; GOP supplies no dot pitch.
    IOReturn getDotPitch(uint32_t *pitch) override {
        if(!pitch)return kIOReturnBadArgument;
        *pitch=0;IOService *provider=getProvider();if(!provider)return kIOReturnNotReady;
        OSObject *property=provider->getProperty("dot-pitch");
        if(!property)return kIOReturnNotFound;
        OSData *data=OSDynamicCast(OSData,property);
        if(!data || data->getLength()!=sizeof(*pitch))return kIOReturnBadArgument;
        memcpy(pitch,data->getBytesNoCopy(),sizeof(*pitch));return kIOReturnSuccess;
    }
    // Selector 74 enumerates optional frame-info trace keys, not display
    // modes. This backend implements no trace-key subscription contract.
    IOReturn supportedFrameInfo(uint32_t,uint32_t *count,char *key,uint32_t *mask) override {
        if(!count || !key || !mask)return kIOReturnBadArgument;
        *count=0;*mask=0;bzero(key,64);return kIOReturnUnsupported;
    }
    IOReturn newUserClient(task_t task,void *security,UInt32 type,IOUserClient **client) override {
        native_legacy_client_enter(task,type);
        IOReturn status=IOMobileFramebufferLegacy::newUserClient(task,security,type,client);
        native_legacy_client_observed(status,status==kIOReturnSuccess && client?*client:nullptr);return status;
    }
    bool startHardware() override {
        unsigned enabled=0;
        enabled=legacyArg("offline-legacy-gop",1,enabled);
        if(enabled!=1)return false;
        PE_Video video={};IOService *provider=getProvider();
        if(!provider || PE_current_console(&video) || !video.v_baseAddr ||
           !video.v_width || !video.v_height || video.v_depth!=32 || video.v_rotate ||
           video.v_width>16384 || video.v_height>16384 || video.v_rowBytes<video.v_width*4 ||
           video.v_rowBytes>UINT64_MAX/video.v_height)return false;
        // sheng-fb-scan=<n> (0..32, default 32): how many first frames get the two diagnostic content scans; each reads the whole
        // source again, and on this device they cost ~1.6-2.2 s per frame (display1/3: frame 32 ~2 s, frame 33 135-175 ms).
        {unsigned scans=32;if(PE_parse_boot_argn("sheng-fb-scan",&scans,sizeof(scans)) && scans<=32)scanBudget=scans;}
        // sheng-fb-wc=1: map the GOP framebuffer write-combined (Normal non-cacheable) instead of Device-nGnRnE, which it gets as an
        // address outside the ADT DRAM range. A CPU page-table attribute of this mapping only, no device register; every copy already
        // ends with dsb sy. Off unless the argument is exactly 1.
        unsigned wc=0;PE_parse_boot_argn("sheng-fb-wc",&wc,sizeof(wc));
        IOMemoryMap *mapping=provider->mapDeviceMemoryWithIndex(0,wc==1?kIOMapWriteCombineCache:kIOMapInhibitCache);
        if(!mapping)return false;
        bool valid=mapping->getVirtualAddress() && mapping->getPhysicalAddress()==video.v_baseAddr &&
                   mapping->getLength()==video.v_rowBytes*video.v_height;
        if(valid) {
            installBootDimensions((uint32_t)video.v_width,(uint32_t)video.v_height);
            uint32_t width=0,height=0;getDisplayDimensions(&width,&height);
            valid=width==video.v_width && height==video.v_height;
            if(valid) {
                OSSafeReleaseNULL(bootMapping);bootMapping=mapping;mapping=nullptr;primary=video.v_display==1;
                valid=native_legacy_gop_mapping_observed(this,bootMapping,width,height);
            }
        }
        OSSafeReleaseNULL(mapping);return valid;
    }
#define LEAF(n) __attribute__((noreturn,noinline)) void opaque##n() override { native_legacy_backend_guard(n,this,__builtin_return_address(0)); }
    LEAF(211)
    LEAF(245)
    LEAF(246)
    LEAF(306)
    LEAF(307)
    LEAF(338)
    LEAF(345)
#undef LEAF
};
OSDefineMetaClassAndStructors(NativeLegacyDisplay,IOMobileFramebufferLegacy)
IOService *native_legacy_display_allocate(void) {return new NativeLegacyDisplay;}
// kb13 (NativeGOPPresenter.cpp act): a late GPU copy ended, on the work loop.
extern "C" void native_legacy_gpu_stale(void *object) {
    NativeLegacyDisplay *display=static_cast<NativeLegacyDisplay *>(object);
    if(!display)return;
    auto action=[](OSObject *owner,void *,void *,void *,void *)->IOReturn {static_cast<NativeLegacyDisplay *>(owner)->gpuStale();return kIOReturnSuccess;};
    if(IOWorkLoop *loop=display->getWorkLoop())loop->runAction(action,display);else display->gpuStale();
}
extern "C" void native_legacy_gpu_complete(void *display,int status) {if(display)static_cast<NativeLegacyDisplay *>(display)->gpuComplete(status);}
// G8b-3b: the render server's presenter client ended (NativeGOPPresenter.cpp, after its abandoned swap was reported): reset on the work loop.
extern "C" void native_legacy_client_gone(void) {
    NativeLegacyDisplay *display=static_cast<NativeLegacyDisplay *>(native_legacy_gone_display);
    if(!display)return;
    auto action=[](OSObject *owner,void *,void *,void *,void *)->IOReturn {static_cast<NativeLegacyDisplay *>(owner)->clientGone();return kIOReturnSuccess;};
    if(IOWorkLoop *loop=display->getWorkLoop())loop->runAction(action,display);else display->clientGone();
}
