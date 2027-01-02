// SPDX-License-Identifier: BSD-2-Clause-Patent
// Transfer completed GPU pixels to actual firmware scanout. No CPU rendering,
// fabricated refresh event, Metal discovery or original display publication.
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/task.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
#include <kern/thread_call.h>
#include "NativeGOPWire.h"
#include "NativeGOPSwap.h"
#include "NativeGOPGate.h"
#include "NativeGOPRow.h"
#include "NativeGOPTiming.h"   // G8b-2: the plugin's per-frame timing ([g8t])
#include "NativeGOPPresent.h"   // G8b-3: the display's present policy ([g8p])
#include "NativeLegacyRequest.h"   // f0: its counters and verdicts
#if AMETHYST_G8D
#define G8D_WIRE 1
// G8d (PLAN-gpu-G8.md §13.27): each frame's changed area (NativeGOPDamage.h, host-tested by Test/check-gop-damage.c), under the gate.
// amethyst-damage=0 turns it off (every frame whole, no audits); on by default in the G8d archive.
#include "NativeGOPDamage.h"
static NgdState g8dDamage;
static const void *g8dRequest;        // the request the display is about to offer (its work loop; read by offer() right after)
static unsigned g8dRawRows;           // the first 16 hinted offers' raw request words (offset proof)
#define G8D_RAW_ROWS 16u
// [g8k]: the plugin's pipeline-cache row (AsteroidsMetalPlugin.mm, telemetry row 63 of NativeAdreno's table), printed with [g8y]. Weak: absent
// without NativeAdreno's 64-row table.
extern "C" char native_adreno_metal_rows[][96] __attribute__((weak));
extern "C" const unsigned native_adreno_metal_row_count __attribute__((weak));
#else
#define G8D_WIRE 0
#endif
#if AMETHYST_G8C
// G8c (PLAN-gpu-G8.md §13.19): the display's vsync judge (NativeLegacyDisplay.cpp) and the owner's volume-up mark (AmethystButtons.cpp;
// weak: 0 without it). The slow-swipe window is fed here, under the gate, from every offered frame.
#include "NativeGOPVsync.h"
extern "C" {extern NgvState native_legacy_vsync_judge;extern volatile uint32_t amethyst_g8c_mark __attribute__((weak));}
static NgwWindow g8cWindow;
static int g8cFinal;
#endif
extern "C" void proc_selfname(char *,int);
extern "C" {
volatile uint32_t native_gop_ready,native_gop_failures;
volatile uint64_t native_gop_transfers,native_gop_bytes,native_gop_physical,native_gop_virtual;
volatile uint64_t native_gop_gpu_offers,native_gop_gpu_completions,native_gop_gpu_failures,native_gop_gpu_abandoned;
// G8a (NativeGOPSwap.h): expired swaps (no completion within NGS_DEADLINE_MS), offers refused while the presenter is off, offers refused
// otherwise (no waiting client / one pending), stale completions; native_gop_gpu_off = 1 once 3 failures switched the presenter off.
volatile uint64_t native_gop_gpu_expired,native_gop_gpu_refused_off,native_gop_gpu_refused,native_gop_gpu_stale;
volatile uint32_t native_gop_gpu_off;
// g9a-nm-fix-1, for the display's flicker lock, written under gate before anybody is told: the presenter is off and the picture is to be held; a copy
// the display gave up at its deadline may still land on the screen.
volatile uint32_t native_gop_held,native_gop_copy_out;
volatile uint64_t native_gop_gpu_last_done,native_gop_gpu_counted_failures;   // GR-1b: the newest finished swap's number (late ones too); the failures the 3-failure limit counts
volatile uint64_t native_gop_handoff_refused;   // G8a: hand-off calls from a process other than backboardd
/* waitSwap: [0] calls, [1] timeouts, [2] the requested timeout of the last call (ms), [3] time the last timed-out call really waited (ns), [4] the shortest
 * and [5] the longest such wait (ns), [6] total ns waited in timed-out calls. A timed wait that returns long before its deadline shows here. */
volatile uint64_t native_gop_wait_stats[7];
IOService *native_gop_presenter_create(void);
bool native_gop_gpu_offer(IOService *,void *display,IOMemoryDescriptor *,uint64_t stride,uint32_t width,uint32_t height);
void native_gop_presenter_set_source(IOService *presenter,IOService *nub);
// Provided by the display driver: finishes (status 0) or fails the swap that was offered.
void native_legacy_gpu_complete(void *display,int status);
}
class NativeGOPClient;
class NativeGOPPresenter;
static NativeGOPPresenter *gHandoff;   // the presenter in GPU mode: the hand-off entry points below reach it without the registry
class NativeGOPPresenter : public IOService {
    OSDeclareDefaultStructors(NativeGOPPresenter)
    friend class NativeGOPClient;
    IOMemoryMap *mapping=nullptr;
    IOLock *gate=nullptr;
    IOService *owner=nullptr;
    NGPMode mode={};
    bool online=false;
    IOService *memorySource=nullptr;
    // GPU hand-off (sheng-fb-gpu=1): one offered frame at a time, from the display driver to the privileged client.
    // The swap itself is NativeGOPSwap.h's state machine (host-tested by Test/check-gop-swap.c), always under gate.
    bool gpuMode=false;
    NgsState st={};
    NgrCounters lat={};   // [g8] swap offer->done latency buckets (under gate)
    NgrInterval interval={};   // G8b-1: offer-to-offer per 60 s window ([g8i]), under gate
    NgtTiming timing={};   // G8b-2: the completions' timing words per 60 s window ([g8t]), under gate
    NgrJudge judge={};    // G8a boot 1 judge (NativeGOPRow.h), touched only from logRow (the GPU watcher's thread)
    NgrJudge rest={};     // gr2c: the same judge without the late frames, for the screen; written only from logRow
    int faultFirst=0;     // gr2f-log: bit 37, read once at the start
    NgrLate late={};      // gr2c: under the gate
    int smoothDone=0;     // G8b-3: the -812 line was given (logRow's thread)
    thread_call_t expiry=nullptr;
    static void expireThunk(thread_call_param_t self,thread_call_param_t sequence);
    void act(const NgsAction &);
    void sayFall(const NgsFall &);   // kb13
    void publish();
    IOReturn waitSwap(task_t,uint64_t timeoutMs,NGPSwap *,NGPSwap2 *wide=nullptr);
#if AMETHYST_G8D
    IOReturn completeSwap(uint64_t sequence,int status,uint32_t timing,const NGPComplete2 *report=nullptr);
#else
    IOReturn completeSwap(uint64_t sequence,int status,uint32_t timing);
#endif
    void abandonSwap();
public:
    void setMemorySource(IOService *source) {memorySource=source;}
    void logRow(unsigned seconds,uint32_t gpuFaults,uint32_t gpuStuck);
    int status(int *on,int *verdict,uint64_t *cpu);
    unsigned lateFrames(unsigned *ago);   // gr2c
    bool ready();   // sp1
    uint64_t framesSeen();   // G8b-2: frames the display brought (offered or refused), for the -816 rule
    static IOReturn handoffCall(uint32_t op,task_t task,const void *in,size_t inSize,void *out,size_t outSize);
    static IOMemoryDescriptor *handoffMemory();
    static void hangWindow(int open,int failed);   // GR-1b
    static const char *retryText();   // gr2b
    static IOLock *damageGate() {return gHandoff?gHandoff->gate:nullptr;}   // G8d: the display's changed-area calls
    bool offer(void *display,IOMemoryDescriptor *,uint64_t stride,uint32_t width,uint32_t height);
private:
    IOReturn transfer(task_t,const NGPPresent &,NGPTransfer *);
public:
    bool start(IOService *) override;
    void stop(IOService *) override;
    void free() override;
    bool handleOpen(IOService *client,IOOptionBits,void *) override {if(owner)return false;owner=client;return true;}
    void handleClose(IOService *client,IOOptionBits) override {if(owner==client)owner=nullptr;}
    bool handleIsOpen(const IOService *client) const override {return client?owner==client:owner!=nullptr;}
    IOReturn newUserClient(task_t,void *,UInt32,OSDictionary *,IOUserClient **) override;
};
class NativeGOPClient : public IOUserClient {
    OSDeclareDefaultStructors(NativeGOPClient)
    NativeGOPPresenter *controller=nullptr;
    task_t task=TASK_NULL;
    bool opened=false;
    static IOReturn modeAction(OSObject *,void *,IOExternalMethodArguments *);
    static IOReturn presentAction(OSObject *,void *,IOExternalMethodArguments *);
    static IOReturn waitAction(OSObject *,void *,IOExternalMethodArguments *);
    static IOReturn completeAction(OSObject *,void *,IOExternalMethodArguments *);
public:
    bool initWithTask(task_t,void *,UInt32,OSDictionary *) override;
    bool start(IOService *) override;
    void stop(IOService *) override;
    void free() override;
    IOReturn clientClose() override {terminate();return kIOReturnSuccess;}
    IOReturn externalMethod(uint32_t,IOExternalMethodArguments *,IOExternalMethodDispatch *,OSObject *,void *) override;
    IOReturn clientMemoryForType(UInt32,IOOptionBits *,IOMemoryDescriptor **) override;
};
OSDefineMetaClassAndStructors(NativeGOPPresenter,IOService)
OSDefineMetaClassAndStructors(NativeGOPClient,IOUserClient)
IOService *native_gop_presenter_create(void) {return new NativeGOPPresenter;}
#if AMETHYST_G8D
// G8d: the display driver's side of the changed area (its work loop). A frame retired without reaching the scanout leaves its change for the
// next; a frame the display copied itself (CPU copy, blank) is whole; the request about to be offered names the offer's hint.
extern "C" void native_gop_damage_skipped(const void *request) {
    IOLock *gate=NativeGOPPresenter::damageGate();if(!gate)return;
    IOLockLock(gate);
    NgdBand band={0,0};
    const int hint=ngd_hint(static_cast<const unsigned char *>(request),request?NGD_HINT_END:0,g8dDamage.width,g8dDamage.height,&band);
    ngd_skipped(&g8dDamage,hint,band);
    IOLockUnlock(gate);
}
extern "C" void native_gop_damage_whole(void) {
    IOLock *gate=NativeGOPPresenter::damageGate();if(!gate)return;
    IOLockLock(gate);ngd_whole(&g8dDamage);IOLockUnlock(gate);
}
extern "C" void native_gop_damage_next(const void *request) {
    IOLock *gate=NativeGOPPresenter::damageGate();if(!gate)return;
    IOLockLock(gate);g8dRequest=request;IOLockUnlock(gate);
}
#endif
bool NativeGOPPresenter::start(IOService *provider) {
    if(!IOService::start(provider))return false;
    PE_Video video={};
    if(PE_current_console(&video) || !video.v_baseAddr || !video.v_width || !video.v_height ||
       video.v_width>16384 || video.v_height>16384 || video.v_depth!=32 || video.v_rotate ||
       video.v_rowBytes<video.v_width*4 || video.v_rowBytes>UINT64_MAX/video.v_height)return false;
    // The hand-off presenter is attached away from the display subsystem's node (the original display code enumerates that node's children),
    // so the framebuffer memory comes from the node it names instead of its provider.
    mapping=(memorySource?memorySource:provider)->mapDeviceMemoryWithIndex(0,kIOMapInhibitCache);
    if(!mapping || !mapping->getVirtualAddress() || mapping->getPhysicalAddress()!=video.v_baseAddr ||
       mapping->getLength()!=video.v_rowBytes*video.v_height)return false;
    gate=IOLockAlloc();if(!gate)return false;
    {unsigned v=0;PE_parse_boot_argn("sheng-fb-gpu",&v,sizeof v);gpuMode=(v==1);}
    if(gpuMode) {expiry=thread_call_allocate(expireThunk,this);if(!expiry)return false;}
    mode={NGP_VERSION,NGP_BGRX8888,video.v_width,video.v_height,video.v_rowBytes,mapping->getLength()};
    native_gop_physical=mapping->getPhysicalAddress();native_gop_virtual=mapping->getVirtualAddress();
    IOLockLock(gate);st.gpu_mode=gpuMode;st.online=1;st.warmup_swaps=NGS_WARMUP_SWAPS;
    {uint32_t sw=0;st.rule=PE_parse_boot_argn("amethyst-webkit-lc",&sw,sizeof sw) && (sw&NATIVE_LEGACY_BIT_PRESENT);}   // gr2b
    {uint64_t wide=0;st.evict=PE_parse_boot_argn("amethyst-webkit-lc",&wide,sizeof wide) && (wide&NATIVE_LEGACY_BIT_EVICT);}   // kb13
    {uint64_t wide=0;st.hold=PE_parse_boot_argn("amethyst-webkit-lc",&wide,sizeof wide) && (wide&NATIVE_LEGACY_HOLD_NEEDS)==NATIVE_LEGACY_HOLD_NEEDS;}
    IOLog("AMETHYST G8: [nmh] switch: a presenter that goes off leaves one still picture %d\n",st.hold);   // g9a-nm-fix-1
    {uint64_t wide=0;faultFirst=PE_parse_boot_argn("amethyst-webkit-lc",&wide,sizeof wide) && (wide&NATIVE_LEGACY_BIT_FAULT);}   // gr2f-log
   
#if AMETHYST_G8D
    {unsigned on=1;PE_parse_boot_argn("amethyst-damage",&on,sizeof on);ngd_init(&g8dDamage,on==1,video.v_width,video.v_height);}
#endif
    IOLockUnlock(gate);
    online=true;native_gop_ready=1;if(gpuMode)gHandoff=this;registerService();return true;
}
void NativeGOPPresenter::stop(IOService *provider) {
    if(gHandoff==this)gHandoff=nullptr;
    if(gate)IOLockLock(gate);online=false;st.online=0;native_gop_ready=0;if(gate){IOLockWakeup(gate,&st,false);IOLockUnlock(gate);}
    abandonSwap();
    IOService::stop(provider);
}
void NativeGOPPresenter::free() {
    if(expiry){thread_call_cancel_wait(expiry);thread_call_free(expiry);expiry=nullptr;}
    OSSafeReleaseNULL(mapping);if(gate){IOLockFree(gate);gate=nullptr;}IOService::free();
}
IOReturn NativeGOPPresenter::transfer(task_t task,const NGPPresent &q,NGPTransfer *result) {
    if(gpuMode)return kIOReturnUnsupported;   // in GPU mode no CPU copy exists, not even on request
    if(!q.address || q.bytes!=mode.bytes || q.width!=mode.width || q.height!=mode.height ||
       q.stride!=mode.stride || q.format!=mode.format || q.address>UINT64_MAX-q.bytes)return kIOReturnBadArgument;
    IOMemoryDescriptor *input=IOMemoryDescriptor::withAddressRange(q.address,q.bytes,kIODirectionIn,task);
    if(!input)return kIOReturnNoMemory;
    IOReturn status=input->prepare(kIODirectionIn);
    if(status==kIOReturnSuccess) {
        IOLockLock(gate);
        if(!online)status=kIOReturnNotReady;
        else if(input->readBytes(0,reinterpret_cast<void *>(mapping->getVirtualAddress()),q.bytes)!=q.bytes)status=kIOReturnUnderrun;
        else {
            __asm__ volatile("dsb oshst" ::: "memory");
            native_gop_transfers=native_gop_transfers+1;result->sequence=native_gop_transfers;
            result->bytes=q.bytes;native_gop_bytes=native_gop_bytes+q.bytes;
        }
        IOLockUnlock(gate);
        IOReturn completion=input->complete(kIODirectionIn);if(status==kIOReturnSuccess)status=completion;
    }
    input->release();if(status!=kIOReturnSuccess)__atomic_fetch_add(&native_gop_failures,1,__ATOMIC_RELAXED);return status;
}
// G8a boot 4: the render backlog the display driver measured at the current frame's first fence poll (NativeLegacyDisplay.cpp; -1 unknown).
extern "C" {extern volatile int32_t native_legacy_backlog;}
// G8b-3b: the busy counters at an overdue swap (NativeAdrenoSubmit.cpp; weak: no row without the GPU archive) and the GPU's fences.
extern "C" {extern volatile uint64_t native_adreno_busy[16] __attribute__((weak));}
extern "C" {extern volatile uint32_t native_legacy_repaints,native_legacy_cpu_shown;}   // kb13 (NativeLegacyDisplay.cpp)
// G8b-4: the GPU's turns at that moment (NativeAdrenoSubmit.cpp: owner, drain, waiters; the jobs not done yet).
extern "C" int native_adreno_turn_snapshot(char *out,unsigned size,unsigned part) __attribute__((weak));
// G8b-4: overdue rows have their own budget (G8b-3b's shared the 32 late-swap rows, all spent by t=168 s: the -803 swap got none).
#define NGP_OVERDUE_ROWS 8u
static uint32_t ngpOverdueRows;
// G8b-5: overdue rows printed so far, for the GPU watcher's thread dump of the render server (AmethystGpuLive.cpp; one per new row).
extern "C" {volatile uint32_t native_gop_overdue_rows;}
extern "C" bool native_adreno_fences(uint32_t *submitted,uint32_t *retired) __attribute__((weak));
extern "C" void native_legacy_client_gone(void);   // G8b-3b: NativeLegacyDisplay.cpp
// kb13 (NativeGOPSwap.h ngs_client): the display shows its newest frame again; connections of dead processes the driver still holds ([4]).
extern "C" void native_legacy_gpu_stale(void *display);
extern "C" {extern volatile uint32_t native_adreno_teardown[8] __attribute__((weak));}
extern "C" int proc_selfpid(void);
static uint64_t ngsNowMs() {uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);return ns/1000000ull;}
static uint64_t ngsNowUs() {uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);return ns/1000ull;}
// Counters for the [g8] rows, copied from the state machine (under gate).
void NativeGOPPresenter::publish() {
    native_gop_gpu_offers=st.offers;native_gop_gpu_completions=st.completions;native_gop_gpu_abandoned=st.abandoned;
    native_gop_gpu_expired=st.expired;native_gop_gpu_refused_off=st.refused_off;native_gop_gpu_refused=st.refused;native_gop_gpu_stale=st.stale;
    native_gop_gpu_off=st.disabled?1:0;
    native_gop_copy_out=st.swap.offered && st.swap.expired?1:0;native_gop_held=st.hold && st.disabled?1:0;
    native_gop_gpu_last_done=st.last_done;native_gop_gpu_counted_failures=st.failures;
}
// gr2b: how long an off lasts (the switch-off row); racy reads of two words, a log text only.
const char *NativeGOPPresenter::retryText() {
    const NativeGOPPresenter *p=gHandoff;
    return p && p->st.hold?"never: the picture is held still, code -891":p && p->st.rule && !p->st.no_retry && p->st.retries<NGS_RETRIES?"a calm time has passed":"reboot";
}
// A transition's consequences, outside gate: release the frame's mapping and descriptor, tell the display (0 = retire the swap, else it takes
// the CPU copy), and log the switch-off once.
void NativeGOPPresenter::act(const NgsAction &a) {
    if(a.release) {
        IOMemoryMap *map=static_cast<IOMemoryMap *>(a.map);OSSafeReleaseNULL(map);
        if(a.memory)static_cast<IOMemoryDescriptor *>(a.memory)->release();
    }
    if(a.notify && a.status)__atomic_fetch_add(&native_gop_gpu_failures,1,__ATOMIC_RELAXED);
    if(a.x_row){char line[200];if(ngr_x_row(line,sizeof line,&a.x)>0)IOLog("AMETHYST G8: %s\n",line);}   // G8a boot 4
    if(a.switched_off)IOLog("AMETHYST G8: [g8o] uptime %llu ms presenter OFF\n",(unsigned long long)ngsNowMs());
    if(a.switched_off)IOLog("g8 presenter off: %u failures in this boot; %s until %s\n",NGS_FAILURE_LIMIT,native_gop_held?"no new frame":"every frame takes the CPU copy",NativeGOPPresenter::retryText());
    if(a.evicted)IOLog("AMETHYST G8: [g8e] uptime %llu ms frame %llu let go: %s\n",(unsigned long long)ngsNowMs(),(unsigned long long)a.evicted_frame,
                       a.evicted==NGS_EV_UNSEEN?"nobody picked it up in 100 ms":a.evicted==NGS_EV_NOMAP?"it could not be mapped in time":"the process that held it is gone");
    if(a.notify)native_legacy_gpu_complete(a.display,a.status);
    if(a.repaint)native_legacy_gpu_stale(a.display);   // last: after the CPU copy a notify may have caused
}
// kb13: when the GPU stopped taking frames (with the flicker lock they are kept back while a late copy is out, else the CPU copies them), why, and when the GPU was back (a copy taken under the gate, say = which row is due).
void NativeGOPPresenter::sayFall(const NgsFall &f) {
    if(f.say==1)IOLog("AMETHYST G8: [g8e] uptime %llu ms fallback starts: the GPU takes no frames since uptime %llu ms: %s (frame %llu)\n",(unsigned long long)ngsNowMs(),
        (unsigned long long)f.since_ms,f.why==NGS_WHY_BUSY?"an earlier frame is still out":f.why==NGS_WHY_OFF?"the presenter is off":"no client is waiting",(unsigned long long)f.frame);
    if(f.say==2)IOLog("AMETHYST G8: [g8e] uptime %llu ms the GPU is back after %llu ms, %llu frames it did not take (kept back or copied by the CPU; copies: row frames shown)\n",(unsigned long long)ngsNowMs(),
        (unsigned long long)f.last_ms,(unsigned long long)f.last_frames);
}
// sp1: offer() would take a frame now (the display asks before it sends one early; a refusal after all is handled there).
bool NativeGOPPresenter::ready() {
    if(!gpuMode || !gate)return false;
    IOLockLock(gate);
    const bool yes=st.gpu_mode && !st.disabled && st.online && st.gpu_client && !st.swap.offered;
    IOLockUnlock(gate);
    return yes;
}
extern "C" bool native_legacy_gpu_ready(void) {NativeGOPPresenter *p=gHandoff;return p && p->ready();}
// The display driver offers a finished frame. Accepted only while the privileged GPU client is alive and waiting, no swap is pending and
// the presenter is not off; otherwise the display driver keeps its own path (counted by it as a fallback). An accepted swap has a deadline.
bool NativeGOPPresenter::offer(void *display,IOMemoryDescriptor *memory,uint64_t stride,uint32_t width,uint32_t height) {
    if(!gpuMode || !memory || !display || !gate || !expiry)return false;
    IOLockLock(gate);
    ngi_offer(&interval,ngsNowUs());   // G8b-1: every offered frame, taken or not
#if AMETHYST_G8C
    ngw_offer(&g8cWindow,ngsNowUs(),&amethyst_g8c_mark?amethyst_g8c_mark:0u);   // G8c: the 60 s after the owner's volume-up press
#endif
    const uint64_t onsBefore=st.ons;
    const bool accepted=ngs_offer(&st,display,memory,stride,width,height,ngsNowMs());
    const unsigned retried=st.ons!=onsBefore?st.retries:0;   // gr2b
    const NgsFall fell=st.fall;st.fall.say=0;   // kb13
#if AMETHYST_G8D
    uint32_t raw[20]={};bool rawRow=false;unsigned rawIndex=0;
#if AMETHYST_G8D2
    // G8d boot 2 (PLAN-gpu-G8 13.29 B8): boot 1's +256..+335 words were zero in all 16 swaps. QuartzCore's swap_dirty_region stores the
    // rectangle in the framebuffer object (fb+0x2b0..0x2bc, flag fb+0x2e4; 13.27), so the display object's +0x2a0..+0x2ef is dumped too,
    // with the request's first 256 bytes (the part boot 1 did not show; +0..+335 is known readable).
    uint32_t rawLow[64]={},rawFb[20]={};
#endif
    if(accepted) {
        const unsigned char *request=static_cast<const unsigned char *>(g8dRequest);
        NgdBand band={0,0};
        const int hint=ngd_hint(request,request?NGD_HINT_END:0,g8dDamage.width,g8dDamage.height,&band);
        ngd_offer(&g8dDamage,hint,band);
        if(request && g8dRawRows<G8D_RAW_ROWS) {rawIndex=++g8dRawRows;rawRow=true;memcpy(raw,request+256,sizeof raw);
#if AMETHYST_G8D2
            memcpy(rawLow,request,sizeof rawLow);
            if(display)memcpy(rawFb,static_cast<const unsigned char *>(display)+0x2a0,sizeof rawFb);
#endif
        }
    }
    g8dRequest=nullptr;
#endif
    if(accepted) {
        st.swap.depth=native_legacy_backlog;   // G8a boot 4: the [g8x] row's backlog
        memory->retain();
        uint64_t deadline;clock_interval_to_deadline(NGS_DEADLINE_MS,kMillisecondScale,&deadline);
        thread_call_enter1_delayed(expiry,reinterpret_cast<thread_call_param_t>(st.swap.sequence),deadline);
        IOLockWakeup(gate,&st,false);
    }
    publish();
    IOLockUnlock(gate);
    sayFall(fell);
    if(retried)IOLog("AMETHYST G8: [g8o] uptime %llu ms presenter ON again after a calm time, try %u of %u\n",(unsigned long long)ngsNowMs(),retried,NGS_RETRIES);
#if AMETHYST_G8D
    if(rawRow)IOLog("AMETHYST G8: [g8y] hint %u +256: %08x %08x %08x %08x | %08x %08x %08x %08x | %08x %08x %08x %08x | %08x %08x %08x %08x | %08x %08x %08x %08x\n",
                    rawIndex,raw[0],raw[1],raw[2],raw[3],raw[4],raw[5],raw[6],raw[7],raw[8],raw[9],raw[10],raw[11],raw[12],raw[13],raw[14],raw[15],
                    raw[16],raw[17],raw[18],raw[19]);
#if AMETHYST_G8D2
    if(rawRow) {
        for(unsigned part=0;part<4;++part) {
            const uint32_t *w=rawLow+16*part;
            IOLog("AMETHYST G8: [g8y] hint %u +%u: %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x\n",rawIndex,64*part,
                  w[0],w[1],w[2],w[3],w[4],w[5],w[6],w[7],w[8],w[9],w[10],w[11],w[12],w[13],w[14],w[15]);
        }
        IOLog("AMETHYST G8: [g8y] hint %u fb+2a0: %08x %08x %08x %08x | %08x %08x %08x %08x | %08x %08x %08x %08x | %08x %08x %08x %08x | %08x %08x %08x %08x\n",
              rawIndex,rawFb[0],rawFb[1],rawFb[2],rawFb[3],rawFb[4],rawFb[5],rawFb[6],rawFb[7],rawFb[8],rawFb[9],rawFb[10],rawFb[11],rawFb[12],rawFb[13],
              rawFb[14],rawFb[15],rawFb[16],rawFb[17],rawFb[18],rawFb[19]);
    }
#endif
#endif
    return accepted;
}
void NativeGOPPresenter::expireThunk(thread_call_param_t self,thread_call_param_t sequence) {
    NativeGOPPresenter *p=static_cast<NativeGOPPresenter *>(self);
    NgsAction a={};
    bool overdue=false;
    IOLockLock(p->gate);
    // G8a boot 4: one timer, two checks. The deadline expires the swap and re-arms the timer for offer + NGS_OVERDUE_MS (under gate: no new
    // offer can re-arm it meanwhile, the expired swap blocks offers until it is released); the second firing marks it overdue.
    const uint64_t seq=reinterpret_cast<uint64_t>(sequence);
    if(ngs_expire(&p->st,seq,ngsNowMs(),&a)==NGS_OK) {
#if AMETHYST_G8D
        if(a.evicted)ngd_done(&g8dDamage,0,1,0,0,0,0,0);   // kb13: not copied: the next one is whole
#endif
        if(a.evicted) {}   // kb13: gone, no second look; the next offer arms the timer for itself
        else {uint64_t later;clock_interval_to_deadline(NGS_OVERDUE_MS-NGS_DEADLINE_MS,kMillisecondScale,&later);
        thread_call_enter1_delayed(p->expiry,sequence,later);}
    } else overdue=ngs_overdue(&p->st,seq,ngsNowMs(),&a)==NGS_OK && !ngs_warmup(&p->st,seq) && ngpOverdueRows<NGP_OVERDUE_ROWS;
    if(overdue)++ngpOverdueRows;
    p->publish();
    IOLockUnlock(p->gate);
    p->act(a);
    // G8b-3b: what the GPU's busy answers looked like when the swap went overdue (G8b-3 boot 2: swap 816, -803). G8b-4: + the turns and
    // the jobs ahead (whose work the GPU runs before backboardd's copy).
    if(overdue && &native_adreno_busy) {
        const volatile uint64_t *b=native_adreno_busy;   // G8b-5: the fences are in the turn row (its read waits out a held driver lock)
        IOLog("AMETHYST G8: [g8x] swap=%llu overdue busy: switch %llu ring %llu yield %llu turn-wait %llu display-first %llu quantum-kept %llu; streak %llu running; "
              "real errors hang %llu starved %llu\n",(unsigned long long)seq,(unsigned long long)b[0],(unsigned long long)b[1],
              (unsigned long long)b[2],(unsigned long long)b[12],(unsigned long long)b[13],(unsigned long long)b[14],(unsigned long long)b[11],
              (unsigned long long)b[3],(unsigned long long)b[4]);
    }
    if(overdue && &native_adreno_turn_snapshot) {
        char line[480];
        for(unsigned part=0;part<2;++part)if(native_adreno_turn_snapshot(line,sizeof line,part)>0)IOLog("AMETHYST G8: [g8x] swap=%llu overdue %s\n",(unsigned long long)seq,line);
    }
    if(overdue)native_gop_overdue_rows=native_gop_overdue_rows+1;
}
IOReturn NativeGOPPresenter::waitSwap(task_t task,uint64_t timeoutMs,NGPSwap *out,NGPSwap2 *wide) {
    if(!gpuMode)return kIOReturnUnsupported;
    if(timeoutMs>1000)timeoutMs=1000;
    uint64_t deadline;clock_interval_to_deadline((uint32_t)timeoutMs,kMillisecondScale,&deadline);
    const uint64_t began=mach_absolute_time();
    native_gop_wait_stats[0]=native_gop_wait_stats[0]+1;native_gop_wait_stats[2]=timeoutMs;
    const uint64_t self=(uint64_t)proc_selfpid();
    IOLockLock(gate);
    {   // kb13: a frame a dead backboardd picked up
        NgsAction gone;
        if(ngs_client(&st,self,&native_adreno_teardown?native_adreno_teardown[4]:0u,ngsNowMs(),&gone)==NGS_OK) {
#if AMETHYST_G8D
            ngd_done(&g8dDamage,0,1,0,0,0,0,0);
#endif
            publish();IOLockUnlock(gate);act(gone);IOLockLock(gate);
        }
    }
    while(online && !ngs_ready(&st)) {
        if(IOLockSleepDeadline(gate,&st,deadline,THREAD_ABORTSAFE)!=THREAD_AWAKENED) {
            IOLockUnlock(gate);
            uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time()-began,&ns);
            native_gop_wait_stats[1]=native_gop_wait_stats[1]+1;native_gop_wait_stats[3]=ns;
            if(!native_gop_wait_stats[4] || ns<native_gop_wait_stats[4])native_gop_wait_stats[4]=ns;
            if(ns>native_gop_wait_stats[5])native_gop_wait_stats[5]=ns;
            native_gop_wait_stats[6]=native_gop_wait_stats[6]+ns;
            return kIOReturnTimeout;
        }
    }
    uint64_t sequence=0;
    if(!online || ngs_deliver_at(&st,&sequence,ngsNowMs())!=NGS_OK) {IOLockUnlock(gate);return kIOReturnNotReady;}
    ngs_warm_delivered(&st,sequence,ngsNowMs());   // G8a boot 2: warm-up timing ([g8w])
    IOMemoryDescriptor *memory=static_cast<IOMemoryDescriptor *>(st.swap.memory);memory->retain();
    const uint64_t stride=st.swap.stride;const uint32_t width=st.swap.width,height=st.swap.height;
    IOLockUnlock(gate);
    // The frame's pages go into the client's task here, writable like any import (the GPU maps them for reading; the kernel pins and maintains them).
    IOMemoryMap *map=memory->createMappingInTask(task,0,kIOMapAnywhere);
    memory->release();
    IOLockLock(gate);
    if(!map || !map->getVirtualAddress() || ngs_attach_map(&st,sequence,map)!=NGS_OK) {
        NgsAction lost;const bool letGo=ngs_unmapped(&st,sequence,&lost)==NGS_OK;   // kb13
#if AMETHYST_G8D
        if(letGo)ngd_done(&g8dDamage,0,1,0,0,0,0,0);
#endif
        publish();IOLockUnlock(gate);OSSafeReleaseNULL(map);__atomic_fetch_add(&native_gop_gpu_failures,1,__ATOMIC_RELAXED);
        if(letGo)act(lost);
        return kIOReturnNoMemory;
    }
    out->sequence=sequence;out->address=map->getVirtualAddress();out->bytes=map->getLength();out->stride=stride;
    out->width=width;out->height=height;out->format=NGP_BGRX8888;out->reserved=0;
    if(wide) {
        memset(wide,0,sizeof *wide);wide->swap=*out;wide->damage=NGPD_FULL;wide->y1=height;
#if AMETHYST_G8D
        if(g8dDamage.pending){wide->damage=g8dDamage.last.mode;wide->y0=g8dDamage.last.y0;wide->y1=g8dDamage.last.y1;wide->audit_phase=g8dDamage.last.phase;}
#endif
    }
    IOLockUnlock(gate);return kIOReturnSuccess;
}
// G8b-2: timing = NGPComplete.reserved, the plugin's phases of this frame (NativeGOPWire.h ngp_timing; 0 from a plugin before G8b-2).
#if AMETHYST_G8D
IOReturn NativeGOPPresenter::completeSwap(uint64_t sequence,int status,uint32_t timing,const NGPComplete2 *report) {
#else
IOReturn NativeGOPPresenter::completeSwap(uint64_t sequence,int status,uint32_t timing) {
    const NGPComplete2 *report=nullptr;
#endif
    NgsAction a={};
    IOLockLock(gate);
    const int rc=ngs_complete_at(&st,sequence,status,ngsNowMs(),&a);
    if(rc==NGS_OK)ngt_add(&this->timing,timing);
#if AMETHYST_G8D
    // a.notify: completed in time (the display has not taken the CPU copy); without it the swap had expired (a late copy).
    if(rc==NGS_OK)ngd_done(&g8dDamage,!status,!a.notify,report!=nullptr,report?report->mode:0,report?report->bytes_kib:0,
                           report?report->audited:0,report?report->misses:0);
#else
    (void)report;
#endif
    const uint32_t xTiming=a.x_row?timing:0;   // a late frame's [g8x] row gets the plugin's phases beside it
    if(rc==NGS_OK && a.notify && !a.status)ngr_lat_add(&lat,ngsNowMs()-st.done_offered_ms);
    NgsWarmFrame warm={};
    const int warmRow=rc==NGS_OK && ngs_warm_completed(&st,sequence,status,ngsNowMs(),&warm);   // G8a boot 2: once per warm-up swap
    const NgsFall fell=st.fall;st.fall.say=0;   // kb13
    publish();
    IOLockUnlock(gate);
    sayFall(fell);
    if(warmRow){char line[128];if(ngr_warm_row(line,sizeof line,(unsigned)sequence,&warm)>0)IOLog("AMETHYST G8: %s\n",line);}
    if(rc!=NGS_OK)return kIOReturnBadArgument;
    act(a);
    if(xTiming)IOLog("AMETHYST G8: [g8x] swap=%llu plugin in-flight=%llu import=%llu encode=%llu gpu=%llu us\n",(unsigned long long)sequence,
                     (unsigned long long)ngp_time_us(xTiming),(unsigned long long)ngp_time_us(xTiming>>8),(unsigned long long)ngp_time_us(xTiming>>16),
                     (unsigned long long)ngp_time_us(xTiming>>24));
    return kIOReturnSuccess;
}
// The client went away with a frame outstanding: the display driver is told it failed (unless the deadline already told it), so it can use
// its own path instead of waiting forever.
void NativeGOPPresenter::abandonSwap() {
    if(!gate)return;
    NgsAction a={};
    IOLockLock(gate);
    ngs_abandon_at(&st,ngsNowMs(),&a);
#if AMETHYST_G8D
    ngd_done(&g8dDamage,0,1,0,0,0,0,0);   // the frame may or may not have been copied: the next one is whole
#endif
    publish();
    IOLockUnlock(gate);
    act(a);
}
// G8a (PLAN-gpu-G8.md 3.6): the [g8] row, every 60 s from the GPU watcher (AmethystGpuCxProbe.cpp calls the weak amethyst_gpu_g8_row).
// The accelerator's refusal count lives in the GPU archive: read through a weak reference (0 when that archive is not linked).
extern "C" {extern volatile uint32_t amethyst_accel_handoff_refused __attribute__((weak));}
// G8b-2: the GPU watcher's -816 second (AmethystGpuLive.cpp; weak: 0 without the GPU archive), and the offer count it watches.
extern "C" {extern volatile uint32_t amethyst_g8b_frozen __attribute__((weak));}
extern "C" {extern volatile uint32_t amethyst_gpu_fault_seen __attribute__((weak));}   // gr2f-log: the probe's, set the moment it sees a GPU fault
extern "C" {extern volatile uint32_t native_legacy_f0[NATIVE_LEGACY_F0_WORDS];}   // f0 (NativeLegacyDisplay.cpp)
// G8b-3: the GPU watcher's -810 second (weak: 0 without the GPU archive), and the display's present policy (NativeLegacyDisplay.cpp).
// GR-1b (NativeGOPSwap.h ngs_window): the GPU probe brackets a hang and its recovery.
void NativeGOPPresenter::hangWindow(int open,int failed) {
    NativeGOPPresenter *p=gHandoff;NgsAction a;
    if(!p || !p->gate)return;
    IOLockLock(p->gate);
    const uint64_t ons=p->st.ons,forgiven=p->st.forgiven;
    ngs_window(&p->st,open,failed,&a);
    const bool on=p->st.ons!=ons,held=p->st.held!=0;const uint64_t dropped=p->st.forgiven-forgiven;
    p->publish();
    IOLockUnlock(p->gate);
    if(p->st.rule && (on || held || dropped))IOLog("AMETHYST G8: [g8o] uptime %llu ms hang %s: %s%s, %llu late or failed frames not counted\n",(unsigned long long)ngsNowMs(),
        open?"called":"over",held?"the frame behind it is set aside":"decided",on?", presenter ON again":"",(unsigned long long)dropped);
    p->act(a);
}
extern "C" void native_gop_gpu_window(int open,int failed) {NativeGOPPresenter::hangWindow(open,failed);}
extern "C" {extern volatile uint32_t amethyst_g8b_devlost __attribute__((weak));}
extern "C" {extern NgqState native_legacy_present;extern volatile int native_legacy_present_on;}
extern "C" int amethyst_gr_stop_code(void) __attribute__((weak));   // GR-1a2 (AmethystGpuCxProbe.cpp): 0, or the failed reset's code
extern "C" int amethyst_gr_soft_code(void) __attribute__((weak));   // GR-1b: 0, or a code that only fails the test
extern "C" uint64_t amethyst_gr_fakes(void) __attribute__((weak));     // GR-1a2: the driver sink's fake submits + waits
void NativeGOPPresenter::logRow(unsigned seconds,uint32_t gpuFaults,uint32_t gpuStuck) {
    NgrCounters c;
    NgjGpu g={gpuFaults,gpuStuck,0};
    IOLockLock(gate);
    c=lat;
    const bool undecided=ngs_undecided(&st,ngsNowMs());   // gr2b
    if(st.swap.offered && !st.window && !undecided){const uint64_t now=ngsNowMs();g.pending_ms=now>st.swap.offered_at_ms?now-st.swap.offered_at_ms:0;}   // G8a boot 4: expired too
    c.offers=st.offers;c.completions=st.completions;c.failures=st.failed;c.abandoned=st.abandoned;c.expired=st.expired;
    c.refused=st.refused;c.refused_off=st.refused_off;c.stale=st.stale;c.warm=st.warm;c.off=st.disabled && !(undecided && st.swap.switched_off)?1:0;
    c.late=st.late;c.late_bad=st.late_bad;c.overdue=st.window?st.window_overdue:st.overdue-(undecided?1:0);c.dead=st.dead;c.presenter_failures=st.failures-(undecided && st.failures?1:0);
    ngr_late_note(&late,c.overdue,st.overdue_ms);const uint64_t lateAt=late.at_ms;   // gr2c
    const NgsFall fall=st.fall;const int evictOn=st.evict;uint64_t let[NGS_EV_KINDS];memcpy(let,st.evicted,sizeof let);const uint64_t rowMs=ngsNowMs();   // kb13
    char irow[200];
    const int iok=ngi_row(irow,sizeof irow,seconds,&interval,ngr_cpu(&c));   // G8b-1
    char trow[200];
    const int tok=ngt_row(trow,sizeof trow,seconds,&timing);   // G8b-2
    uint64_t periods=0;
    const int smooth=ngj_smooth(&smoothDone,seconds,&interval,&periods);   // G8b-3 (-812, its own line)
    const uint64_t skippedTotal=interval.total_skipped;
#if AMETHYST_G8D
    char yrow[400];const int yok=ngd_row(yrow,sizeof yrow,seconds,&g8dDamage);
#endif
#if AMETHYST_G8C
    char srow[220];int sok=0;
    if(ngw_close(&g8cWindow,ngsNowUs()))sok=ngw_row(srow,sizeof srow,&g8cWindow);
    const NgwWindow window=g8cWindow;
#endif
    IOLockUnlock(gate);
    c.handoff_refused=native_gop_handoff_refused;c.accel_refused=&amethyst_accel_handoff_refused?amethyst_accel_handoff_refused:0;
    c.waits=native_gop_wait_stats[0];c.wait_timeouts=native_gop_wait_stats[1];
    if(st.rule || st.offs)
        IOLog("AMETHYST G8: [g8o] t=%u s presenter %s: switched off %llu times, on again %llu, calm-time tries %u of %u%s, frames not counted %llu\n",seconds,c.off?"OFF":"on",
              (unsigned long long)st.offs,(unsigned long long)st.ons,st.retries,NGS_RETRIES,st.no_retry?" (no more: a recovery failed)":"",(unsigned long long)st.forgiven);
    IOLog("AMETHYST G8: [g8e] t=%u s switch=%s frames let go: not picked up %llu, not mapped %llu, dead process %llu; newest frame shown again %u times; fallbacks %llu, longest %llu ms; "
          "now %s for %llu ms, %llu frames\n",seconds,evictOn?"on":"off",(unsigned long long)let[NGS_EV_UNSEEN],(unsigned long long)let[NGS_EV_NOMAP],(unsigned long long)let[NGS_EV_DEAD],
          native_legacy_repaints,(unsigned long long)fall.count,(unsigned long long)fall.longest_ms,fall.on && fall.said?"the CPU copies":"the GPU presents",
          fall.on && fall.said?(unsigned long long)(rowMs-fall.since_ms):0ull,fall.on && fall.said?(unsigned long long)fall.frames:0ull);   // kb13
    {   // gr2e: who really put the frames on the screen (one caller, a row a minute)
        static NgsShown shown;ngs_shown(&shown,rowMs,c.completions,native_legacy_cpu_shown);
        IOLog("AMETHYST G8: [g8e] t=%u s frames shown in %llu ms: GPU +%llu CPU +%llu; since boot GPU %llu CPU %llu\n",seconds,(unsigned long long)shown.d_ms,
              (unsigned long long)shown.d_gpu,(unsigned long long)shown.d_cpu,(unsigned long long)shown.gpu,(unsigned long long)shown.cpu);
    }
    char row[448];
    if(ngr_row(row,sizeof row,seconds,&c)>0)IOLog("AMETHYST G8: %s\n",row);
    if(iok>0)IOLog("AMETHYST G8: %s\n",irow);
    if(tok>0)IOLog("AMETHYST G8: %s\n",trow);
#if AMETHYST_G8D
    if(yok>0)IOLog("AMETHYST G8: %s\n",yrow);
    if(&native_adreno_metal_rows && &native_adreno_metal_row_count && native_adreno_metal_row_count==64) {
        char krow[96];memcpy(krow,native_adreno_metal_rows[63],sizeof krow);krow[95]=0;   // racy copy of a text row: bounded, NUL-ended
        if(!strncmp(krow,"[g8k] ",6))IOLog("AMETHYST G8: %s t=%u s\n",krow,seconds);
    }
#endif
#if AMETHYST_G8C
    {
        NgvState *v=&native_legacy_vsync_judge;
        ngv_close(v,seconds);
        static uint32_t argsLogged;
        while(argsLogged<v->first_n && argsLogged<3u){
            IOLog("AMETHYST G8: [g8v] send %u args count=%llu time=%llu interval=%llu\n",argsLogged+1u,(unsigned long long)v->first_args[argsLogged][0],
                  (unsigned long long)v->first_args[argsLogged][1],(unsigned long long)v->first_args[argsLogged][2]);
            ++argsLogged;
        }
        char vrow[320];
        unsigned hz=0;PE_parse_boot_argn("sheng-vsync",&hz,sizeof hz);
        if(ngv_row(vrow,sizeof vrow,seconds,v,hz)>0)IOLog("AMETHYST G8: %s\n",vrow);
        if(sok>0)IOLog("AMETHYST G8: %s\n",srow);
        if(seconds>=NGJ_VERDICT_S && !g8cFinal){
            g8cFinal=1;
            const int vd=ngc_verdict(v,&window);
            IOLog("AMETHYST G8: g8c verdict=%d at %u s%s (vsync sends %llu registered %llu, window %s)\n",vd,seconds,
                  vd==1?"":vd==-821?": vsync rate outside 59-61 /s":vd==-822?": vsync sent with no client":vd==-823?": no vsync client registered (binding unused)":
                  vd==-824?": swipe window frames (p50 or skipped)":": no swipe window (no volume-up press, or too few frames)",
                  (unsigned long long)v->sends,(unsigned long long)v->registrations,window.state==2?"closed":window.state==1?"running":"not started");
        }
    }
#endif
    if(native_legacy_present_on) {   // G8b-3
        const NgqState q=native_legacy_present;
        char prow[220];
        if(ngq_row(prow,sizeof prow,seconds,&q)>0)IOLog("AMETHYST G8: %s\n",prow);
    }
    if(smooth)IOLog("AMETHYST G8: g8b3 smooth verdict=%d at %u s: skipped %llu of %llu 60 Hz periods since boot (%llu.%llu%%, limit %u%%)\n",smooth,seconds,
                    (unsigned long long)skippedTotal,(unsigned long long)periods,(unsigned long long)(skippedTotal*100u/(periods?periods:1)),
                    (unsigned long long)(skippedTotal*1000u/(periods?periods:1)%10u),NGJ_SKIP_PCT);
    else if(seconds>=NGJ_VERDICT_S && smoothDone==1 && periods<NGJ_SMOOTH_MIN) {smoothDone=2;IOLog("AMETHYST G8: g8b3 smooth not judged at %u s: %llu periods (< %u)\n",seconds,(unsigned long long)periods,NGJ_SMOOTH_MIN);}
    {   // f0 and the retirement fix: a row a minute, each with its own verdict (never the judge's)
        uint32_t sw=0;if(!PE_parse_boot_argn("amethyst-webkit-lc",&sw,sizeof sw))sw=0;
        uint32_t f[NATIVE_LEGACY_F0_WORDS];for(unsigned i=0;i<NATIVE_LEGACY_F0_WORDS;++i)f[i]=native_legacy_f0[i];
        const int f0=(sw&NATIVE_LEGACY_BIT_F0)!=0,rf=(sw&NATIVE_LEGACY_BIT_RETIRE)!=0;
        IOLog("AMETHYST G8: [f0] t=%u s switch=%s kicks-while-gpu-copies=%u same-frame-twice=%u verdict=%d%s\n",seconds,f0?"on":"off",f[0],f[1],
              native_legacy_f0_verdict(f0,f,c.completions),f0 && !f[0]?" (not judged: it never came up)":"");
        IOLog("AMETHYST G8: [f0r] t=%u s switch=%s retirements-refused=%u queue-let-go=%u verdict=%d%s\n",seconds,rf?"on":"off",f[2],f[3],
              native_legacy_retire_verdict(rf,f),rf && !f[2]?" (not judged: none refused)":"");
    }
    {   // gr2c: the same judge without the late frames, for the screen only (never logged as a verdict)
        const NgrCounters q=ngr_without_late(c);const NgjGpu still={gpuFaults,gpuStuck,0};
        const int gr=amethyst_gr_stop_code?amethyst_gr_stop_code():0;
        (void)ngj_step(&rest,seconds,&q,&still);
        (void)ngj_frozen(&rest,seconds,&amethyst_g8b_frozen?amethyst_g8b_frozen:0u);
        (void)ngj_devlost(&rest,seconds,&amethyst_g8b_devlost?amethyst_g8b_devlost:0u);
        (void)ngj_gr(&rest,seconds,gr,amethyst_gr_fakes?amethyst_gr_fakes():0);
        (void)ngj_gr_soft(&rest,seconds,amethyst_gr_soft_code?amethyst_gr_soft_code():0);
        if(c.overdue)IOLog("AMETHYST G8: [gr2c] t=%u s lost frames (-803) in this boot: %llu, the last at uptime %llu ms; without them the verdict is %d\n",seconds,(unsigned long long)c.overdue,
                           (unsigned long long)lateAt,rest.verdict?rest.verdict:1);
    }
    int failed=ngj_step(&judge,seconds,&c,&g);
    if(const int fault=ngj_fault(&judge,seconds,faultFirst,gpuFaults))failed=fault;   // gr2f-log
    if(!failed)failed=ngj_frozen(&judge,seconds,&amethyst_g8b_frozen?amethyst_g8b_frozen:0u);   // G8b-2: -816 (the GPU watcher's freeze rule)
    if(!failed)failed=ngj_devlost(&judge,seconds,&amethyst_g8b_devlost?amethyst_g8b_devlost:0u);   // G8b-3: -810 (a lost device)
    {   // GR-1a2: a failed planned reset's own code; fake completions never pass (the probe, weak)
        const int gr=ngj_gr(&judge,seconds,amethyst_gr_stop_code?amethyst_gr_stop_code():0,amethyst_gr_fakes?amethyst_gr_fakes():0);
        if(gr)failed=gr;
        else if(!failed)failed=ngj_gr_soft(&judge,seconds,amethyst_gr_soft_code?amethyst_gr_soft_code():0);
    }
    if(failed)IOLog("AMETHYST G8: g8a fail %d at %u s: %s (window p95 %u ms, pending %llu ms, gpu faults %u stuck %u)\n",failed,seconds,ngj_reason_all(failed),
                    judge.window_p95,(unsigned long long)g.pending_ms,gpuFaults,gpuStuck);
    if(seconds>=NGJ_VERDICT_S && !judge.final) {
        judge.final=1;
        IOLog("AMETHYST G8: g8a verdict=%d at %u s%s%s (offers %llu done %llu failed %llu abandoned %llu expired %llu late %llu failures %llu cpu %llu, p50<=%u p95<=%u max %u ms)\n",
              judge.verdict?judge.verdict:1,seconds,judge.verdict?": ":"",ngj_reason_all(judge.verdict),(unsigned long long)c.offers,(unsigned long long)c.completions,
              (unsigned long long)c.failures,(unsigned long long)c.abandoned,(unsigned long long)c.expired,(unsigned long long)c.late,
              (unsigned long long)c.presenter_failures,(unsigned long long)ngr_cpu(&c),ngr_pct(&c,50),ngr_pct(&c,95),c.lat_max);
    }
}
#if AMETHYST_G8D
extern "C" void amethyst_g8d_survey(unsigned t);   // G8d-0 (package/AmethystG8dSurvey.cpp): read only, after the row, outside the gate
#endif
extern "C" void amethyst_gpu_g8_row(unsigned seconds,uint32_t gpuFaults,uint32_t gpuStuck) {
    if(NativeGOPPresenter *p=gHandoff)p->logRow(seconds,gpuFaults,gpuStuck);
#if AMETHYST_G8D
    amethyst_g8d_survey(seconds);
#endif
}
uint64_t NativeGOPPresenter::framesSeen() {
    if(!gate)return 0;
    IOLockLock(gate);
    const uint64_t n=st.offers+st.refused+st.refused_off;
    IOLockUnlock(gate);
    return n;
}
// G8b-2: the GPU watcher's -816 rule reads it every second (AmethystGpuLive.cpp, weak). 0 without a GPU-mode presenter.
extern "C" uint64_t amethyst_g8_offers(void) {NativeGOPPresenter *p=gHandoff;return p?p->framesSeen():0;}
// G8a boot 2: the on-screen status (the GPU watcher's thread, as logRow): presenter on/off, the live verdict (the judge's first failure; the
// switch-off shows -802 at once, before the next row judges it), the CPU-fallback count. 0 without a GPU-mode presenter.
int NativeGOPPresenter::status(int *on,int *verdict,uint64_t *cpu) {
    NgrCounters c={};
    IOLockLock(gate);
    c.refused=st.refused;c.refused_off=st.refused_off;c.failures=st.failed;c.abandoned=st.abandoned;c.expired=st.expired;
    const int off=st.disabled;
    const uint64_t now=ngsNowMs();
    ngr_late_note(&late,st.window?st.window_overdue:st.overdue-(ngs_undecided(&st,now)?1:0),st.overdue_ms);   // gr2c
    const NgrLate seen=late;
    IOLockUnlock(gate);
    *on=!off;*verdict=ngr_fault_screen(ngr_screen_verdict(&seen,now,judge.verdict,rest.verdict,off),faultFirst,&amethyst_gpu_fault_seen?amethyst_gpu_fault_seen:0u,judge.stopped);*cpu=ngr_cpu(&c);
    return 1;
}
unsigned NativeGOPPresenter::lateFrames(unsigned *ago) {   // gr2c: for the screen's second line
    IOLockLock(gate);const NgrLate seen=late;IOLockUnlock(gate);
    *ago=(unsigned)((ngsNowMs()-seen.at_ms)/1000u);
    return seen.counted;
}
extern "C" unsigned amethyst_stage_late(unsigned *ago) {NativeGOPPresenter *p=gHandoff;return p&&ago?p->lateFrames(ago):0;}
extern "C" int amethyst_stage_status(int *on,int *verdict,uint64_t *cpu) {NativeGOPPresenter *p=gHandoff;return p&&on&&verdict&&cpu?p->status(on,verdict,cpu):0;}
extern "C" void native_gop_presenter_set_source(IOService *presenter,IOService *nub) {
    if(NativeGOPPresenter *p=OSDynamicCast(NativeGOPPresenter,presenter))p->setMemorySource(nub);
}
extern "C" bool native_gop_gpu_offer(IOService *presenter,void *display,IOMemoryDescriptor *memory,uint64_t stride,uint32_t width,uint32_t height) {
    NativeGOPPresenter *p=OSDynamicCast(NativeGOPPresenter,presenter);
    return p && p->offer(display,memory,stride,width,height);
}
// Entry points for the GPU client that reaches the hand-off through an already admitted connection (the Adreno accelerator's user client, which
// the original sandbox profiles allow where they do not allow this service): op 0 mode, 2 wait for a frame, 3 complete it (the NGP_METHOD_*
// numbers). Same checks as the service's own methods; sizes are the wire records'.
IOReturn NativeGOPPresenter::handoffCall(uint32_t op,task_t task,const void *in,size_t inSize,void *out,size_t outSize) {
    NativeGOPPresenter *p=gHandoff;
    if(!p || !p->gpuMode || !p->online)return kIOReturnNotReady;
    {char name[17]={};proc_selfname(name,sizeof name);
     if(!ngg_call_allowed(name)){__atomic_fetch_add(&native_gop_handoff_refused,1,__ATOMIC_RELAXED);return kIOReturnNotPermitted;}}
    switch(op) {
    case NGP_METHOD_MODE:
        if(inSize || !out || outSize!=sizeof(NGPMode))return kIOReturnBadArgument;
        memcpy(out,&p->mode,sizeof(NGPMode));return kIOReturnSuccess;
    case NGP_METHOD_WAIT_SWAP: {
        // G8d: the larger record carries the frame's changed area (NativeGOPWire.h NGPSwap2); only the G8d archive takes it (the plugin
        // falls back to NGPSwap on kIOReturnBadArgument).
        if(!in || inSize!=sizeof(NGPWait) || !out || (outSize!=sizeof(NGPSwap) && !(G8D_WIRE && outSize==sizeof(NGPSwap2))))return kIOReturnBadArgument;
        NGPWait q={};NGPSwap swap={};NGPSwap2 wide={};memcpy(&q,in,sizeof(q));
        const bool w=outSize==sizeof(NGPSwap2);
        IOReturn status=p->waitSwap(task,q.timeout_ms,&swap,w?&wide:nullptr);
        if(status==kIOReturnSuccess){if(w)memcpy(out,&wide,sizeof(wide));else memcpy(out,&swap,sizeof(swap));}
        return status;
    }
    case NGP_METHOD_COMPLETE_SWAP: {
        if(!in || (inSize!=sizeof(NGPComplete) && !(G8D_WIRE && inSize==sizeof(NGPComplete2))) || outSize)return kIOReturnBadArgument;
#if AMETHYST_G8D
        if(inSize==sizeof(NGPComplete2)) {
            NGPComplete2 q={};memcpy(&q,in,sizeof(q));
            return p->completeSwap(q.done.sequence,(int)q.done.status,q.done.reserved,&q);
        }
#endif
        NGPComplete q={};memcpy(&q,in,sizeof(q));
        return p->completeSwap(q.sequence,(int)q.status,q.reserved);
    }
    default:return kIOReturnUnsupported;
    }
}
// The scanout as a writable, retained descriptor (GPU mode only); the caller maps it into its task.
IOMemoryDescriptor *NativeGOPPresenter::handoffMemory() {
    NativeGOPPresenter *p=gHandoff;
    if(!p || !p->gpuMode || !p->online || !p->mapping)return nullptr;
    IOMemoryDescriptor *memory=p->mapping->getMemoryDescriptor();
    if(memory)memory->retain();
    return memory;
}
extern "C" IOReturn native_gop_handoff_call(uint32_t op,task_t task,const void *in,size_t inSize,void *out,size_t outSize) {
    return NativeGOPPresenter::handoffCall(op,task,in,inSize,out,outSize);
}
extern "C" IOMemoryDescriptor *native_gop_handoff_memory(void) {return NativeGOPPresenter::handoffMemory();}
IOReturn NativeGOPPresenter::newUserClient(task_t task,void *security,UInt32 type,OSDictionary *properties,IOUserClient **out) {
    if(!out || type)return kIOReturnBadArgument;
    *out=nullptr;NativeGOPClient *client=new NativeGOPClient;if(!client)return kIOReturnNoMemory;
    bool attached=false;
    if(!client->initWithTask(task,security,type,properties) || !(attached=client->attach(this)) || !client->start(this)) {
        if(attached)client->detach(this);client->release();return kIOReturnNotOpen;
    }
    *out=client;return kIOReturnSuccess;
}
bool NativeGOPClient::initWithTask(task_t ownerTask,void *security,UInt32 type,OSDictionary *properties) {
    if(!ownerTask || type || clientHasPrivilege(security,kIOClientPrivilegeAdministrator)!=kIOReturnSuccess ||
       !IOUserClient::initWithTask(ownerTask,security,type,properties))return false;
    task=ownerTask;task_reference(task);return true;
}
bool NativeGOPClient::start(IOService *provider) {
    controller=OSDynamicCast(NativeGOPPresenter,provider);
    if(!controller || !IOUserClient::start(provider))return false;
    opened=controller->open(this);return opened;
}
void NativeGOPClient::stop(IOService *provider) {
    // G8b-3b: the render server's end also resets the display (present policy, its leftover frame, stale validated entries).
    if(opened){if(controller)controller->abandonSwap();native_legacy_client_gone();controller->close(this);opened=false;}controller=nullptr;IOUserClient::stop(provider);
}
void NativeGOPClient::free() {if(task){task_deallocate(task);task=TASK_NULL;}IOUserClient::free();}
IOReturn NativeGOPClient::modeAction(OSObject *target,void *,IOExternalMethodArguments *a) {
    NativeGOPClient *client=OSDynamicCast(NativeGOPClient,target);
    if(!client || !client->opened || !client->controller)return kIOReturnNotOpen;
    if(a->structureOutputDescriptor || !a->structureOutput)return kIOReturnUnsupported;
    memcpy(a->structureOutput,&client->controller->mode,sizeof(NGPMode));return kIOReturnSuccess;
}
IOReturn NativeGOPClient::presentAction(OSObject *target,void *,IOExternalMethodArguments *a) {
    NativeGOPClient *client=OSDynamicCast(NativeGOPClient,target);
    if(!client || !client->opened || !client->controller)return kIOReturnNotOpen;
    if(a->structureInputDescriptor || a->structureOutputDescriptor || !a->structureInput || !a->structureOutput)return kIOReturnUnsupported;
    NGPPresent q={};NGPTransfer result={};memcpy(&q,a->structureInput,sizeof(q));
    IOReturn status=client->controller->transfer(client->task,q,&result);
    if(status==kIOReturnSuccess)memcpy(a->structureOutput,&result,sizeof(result));return status;
}
IOReturn NativeGOPClient::waitAction(OSObject *target,void *,IOExternalMethodArguments *a) {
    NativeGOPClient *client=OSDynamicCast(NativeGOPClient,target);
    if(!client || !client->opened || !client->controller)return kIOReturnNotOpen;
    if(a->structureInputDescriptor || a->structureOutputDescriptor || !a->structureInput || !a->structureOutput)return kIOReturnUnsupported;
    NGPWait q={};NGPSwap swap={};memcpy(&q,a->structureInput,sizeof(q));
    IOReturn status=client->controller->waitSwap(client->task,q.timeout_ms,&swap);
    if(status==kIOReturnSuccess)memcpy(a->structureOutput,&swap,sizeof(swap));return status;
}
IOReturn NativeGOPClient::completeAction(OSObject *target,void *,IOExternalMethodArguments *a) {
    NativeGOPClient *client=OSDynamicCast(NativeGOPClient,target);
    if(!client || !client->opened || !client->controller)return kIOReturnNotOpen;
    if(a->structureInputDescriptor || a->structureOutputDescriptor || !a->structureInput)return kIOReturnUnsupported;
    NGPComplete q={};memcpy(&q,a->structureInput,sizeof(q));
    return client->controller->completeSwap(q.sequence,(int)q.status,q.reserved);
}
IOReturn NativeGOPClient::externalMethod(uint32_t selector,IOExternalMethodArguments *a,IOExternalMethodDispatch *,OSObject *,void *) {
    static const IOExternalMethodDispatch methods[]={{modeAction,0,0,0,sizeof(NGPMode)},
                                                    {presentAction,0,sizeof(NGPPresent),0,sizeof(NGPTransfer)},
                                                    {waitAction,0,sizeof(NGPWait),0,sizeof(NGPSwap)},
                                                    {completeAction,0,sizeof(NGPComplete),0,0}};
    if(selector>=4)return kIOReturnUnsupported;
    return IOUserClient::externalMethod(selector,a,const_cast<IOExternalMethodDispatch *>(methods+selector),this,nullptr);
}
IOReturn NativeGOPClient::clientMemoryForType(UInt32 type,IOOptionBits *options,IOMemoryDescriptor **memory) {
    if(type>NGP_MEMORY_SCANOUT_RW || !options || !memory)return kIOReturnBadArgument;
    *memory=nullptr;if(!opened || !controller || !controller->online)return kIOReturnNotReady;
    // Type 1: the scanout itself, writable, for the GPU to write; only in GPU mode, where no CPU copy exists.
    if(type==NGP_MEMORY_SCANOUT_RW && !controller->gpuMode)return kIOReturnUnsupported;
    *memory=controller->mapping->getMemoryDescriptor();if(!*memory)return kIOReturnNoMemory;
    (*memory)->retain();if(type!=NGP_MEMORY_SCANOUT_RW)*options|=kIOMapReadOnly;return kIOReturnSuccess;
}
