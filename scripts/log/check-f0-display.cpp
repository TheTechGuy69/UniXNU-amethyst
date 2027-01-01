// SPDX-License-Identifier: BSD-2-Clause-Patent
// f0 host test (PLAN-min-boots.md): the display's real queue methods (fenceTick, kickSwapQueue, kickOnce, finishGpuSwap, finishTransfer, cut out
// of NativeLegacyDisplay.cpp by check-boot1.py into METHODS) with a model of the family's queue and of the presenter: one GPU copy at a time, a
// second offer is refused. The race: a late frame's timer ticks while the GPU copies the next frame.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "NativeLegacyRequest.h"
#include "NativeGOPPresent.h"
typedef int IOReturn;typedef unsigned long vm_size_t;
enum {kIOReturnSuccess=0,kIOReturnNotReady=1,kIOReturnBadArgument=2,kIOReturnNoMemory=3,kIOMapAnywhere=0,kIOMapReadOnly=0};
#define IOLog(...) ((void)0)
#define G8D_SKIPPED(r) ((void)0)
#define G8D_WHOLE() ((void)0)
#define G8D_NEXT(r) ((void)0)
#define OSSafeReleaseNULL(x) ((x)=nullptr)
struct OriginalLegacySwapRequest {unsigned char raw[3200];};
static uint32_t gSwitches;
static uint64_t gWide;   // g9a-nm-fix-1: bits 38 and 42
static bool gEarly;   // sp1: bit 33
static bool gEvict;   // kb13: bit 32 of the switch number, seen only by a 64-bit read
static bool PE_parse_boot_argn(const char *name,void *v,unsigned long n) {if(!strcmp(name,"amethyst-webkit-lc")) {if(n==8)*(uint64_t *)v=gSwitches|gWide|(gEvict?1ull<<32:0)|(gEarly?1ull<<33:0);else *(uint32_t *)v=gSwitches;return true;}return false;}
static unsigned legacyArg(const char *,unsigned preset,unsigned) {return preset;}
static uint64_t gNow=1000000;
static uint64_t mach_absolute_time() {return gNow;}
static void absolutetime_to_nanoseconds(uint64_t a,uint64_t *n) {*n=a;}
static void nanoseconds_to_absolutetime(uint64_t a,uint64_t *n) {*n=a;}
struct PE_Video {uint64_t v_baseAddr,v_width,v_height,v_depth,v_rotate,v_rowBytes;};
static int PE_current_console(PE_Video *v) {*v={4096,8,8,32,0,32};return 0;}
struct OSObject {int id=0,refs=0;virtual ~OSObject() {} virtual void *metaCast(const char *) {return this;} void retain() {++refs;} void release() {--refs;}};
struct IOMemoryMap : OSObject {unsigned char *p;uint64_t n;uint64_t getPhysicalAddress() {return 4096;}uint64_t getVirtualAddress() {return (uint64_t)p;}uint64_t getLength() {return n;}};
static unsigned char gScreen[256],gPixels[256];
struct IOMemoryDescriptor : OSObject {IOMemoryMap *map(int) {static IOMemoryMap m;m.p=gPixels;m.n=256;return &m;}uint64_t getLength() {return 256;}};
struct Timer {unsigned armed=0;void setTimeoutUS(uint64_t us) {armed=(unsigned)us;} void cancelTimeout() {armed=0;}};
static IOMemoryDescriptor gMemory;
static OSObject *gSource;static int gShown;   // kb13: the surface being read, the frame on the screen (0 black)
static IOMemoryDescriptor *native_legacy_surface_descriptor(OSObject *s) {gSource=s;return &gMemory;}
static uint64_t native_legacy_surface_width(OSObject *) {return 8;}
static uint64_t native_legacy_surface_height(OSObject *) {return 8;}
static uint64_t native_legacy_surface_stride(OSObject *) {return 32;}
static uint64_t native_legacy_surface_allocation(OSObject *) {return 256;}
static uint32_t native_legacy_surface_format(OSObject *) {return 0;}
static uint32_t native_legacy_surface_planes(OSObject *) {return 0;}
static bool nativeBgra(uint32_t,uint32_t) {return true;}
static bool native_legacy_prepare_scanout() {return true;}
static void native_legacy_transfer_observed(IOReturn,const void *,uint64_t) {}
static void native_legacy_frame_observed(int,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t) {}
static void native_legacy_frame_colors_observed(const uint32_t *,const uint64_t *,uint64_t) {}
static void native_legacy_copy_timing_observed(uint64_t,uint64_t) {}
static void native_legacy_retirement_observed(void *) {}
static void native_legacy_gpu_fallback_observed(int) {}
static void native_legacy_swap_stage(unsigned) {}
static uint32_t gSent,gEnded;static bool gKnown,gTakes=true;   // sp1: the GPU's jobs, and what the presenter answers when asked first
static bool native_adreno_fences(uint32_t *s,uint32_t *r) {if(gKnown){*s=gSent;*r=gEnded;}return gKnown;}
extern "C" {volatile uint64_t native_adreno_recent[16][3],native_adreno_drain[2];bool native_legacy_gpu_ready(void) {return gTakes;}}
extern "C" {volatile uint32_t native_gop_held,native_gop_copy_out;}   // g9a-nm-fix-1: the presenter's
static uint32_t native_legacy_copy_fence[14],native_legacy_frozen;static uint64_t native_legacy_frozen_counts[3];
static uint32_t amethyst_kb_probe_request,amethyst_kb_probe_done;
static void amethyst_kb_probe(uint32_t,IOMemoryDescriptor *,OSObject *,uint32_t,uint32_t,uint64_t,uint64_t,const PE_Video &) {}
static void *IOMallocAligned(vm_size_t,int) {return nullptr;}
static unsigned gCpuCopies,gAccepted,gRefused;static bool gCopying;
static bool (*gOffer)(int);   // kb13: the presenter's real state machine
static bool native_legacy_gpu_offer(void *,IOMemoryDescriptor *,uint64_t,uint32_t,uint32_t) {if(gOffer)return gOffer(gSource->id);if(gCopying) {++gRefused;return false;}gCopying=true;++gAccepted;return true;}
static bool testCopy(...) {++gCpuCopies;gShown=gSource->id;return true;}
static bool testFill(...) {gShown=0;return true;}
#define native_legacy_fill_pixels testFill
#define native_legacy_copy_pixels testCopy
struct IOMobileFramebufferLegacy {
    unsigned char family[8000]={};unsigned completed=0;
    virtual ~IOMobileFramebufferLegacy() {} virtual void kickSwapQueue() {}
    void completeCurrentSwap() {++completed;void *none=nullptr;memcpy(reinterpret_cast<unsigned char *>(this)+5472,&none,8);}
};
GLOBALS
struct Display : IOMobileFramebufferLegacy {
    IOMemoryMap boot;IOMemoryMap *bootMapping=&boot;Timer timer;Timer *fenceTimer=&timer;
    uint32_t scanBudget=0;void *shadow=nullptr;uint64_t shadowBytes=0;bool shadowValid=false,primary=true,logicalPM=true,transferred=false,presentOn=false;
    const OriginalLegacySwapRequest *gpuRequest=nullptr;uint64_t gpuLength=0;bool gpuBypass=false;uint32_t copiesDone=0;
    NgqState presentQueue={};struct {const void *surface;uint32_t target,copies_at,submitted_at;uint64_t since_us;} late={};struct {uint32_t target;const void *request;int captured;} fenceState={};
    int wrote=1;
    Display() {boot.p=gScreen;boot.n=256;const void *headField=reinterpret_cast<unsigned char *>(this)+5480;memcpy(reinterpret_cast<unsigned char *>(this)+5488,&headField,8);}
    bool isValidated(const OriginalLegacySwapRequest *) {return true;} void removeValidated(const OriginalLegacySwapRequest *) {}
    void getDisplayDimensions(uint32_t *w,uint32_t *h) {*w=8;*h=8;} void armVsync() {} void publishPresent() {} void dropLate(unsigned) {late={};}
    void lateTick() {} int gpuWrote(const void *r) {if(!wrote) {fenceState={gSent,r,1};timer.armed=200;}return wrote;}
    const OriginalLegacySwapRequest *pendingSwapRequest() {const OriginalLegacySwapRequest *h;memcpy(&h,reinterpret_cast<unsigned char *>(this)+5480,8);return h;}
    void queue(OriginalLegacySwapRequest *r,OSObject *s=nullptr,bool blank=false) {   // the family: a BSD TAILQ insert, then a kick
        memset(r,0,sizeof *r);static OSObject surface;if(!s && !blank)s=&surface;memcpy(r->raw+2624,&s,8);
        unsigned char *q=reinterpret_cast<unsigned char *>(this)+5472,*tail;memcpy(&tail,q+16,8);
        memcpy(r->raw+2968,&tail,8);memcpy(tail,&r,8);unsigned char *own=r->raw+2960;memcpy(q+16,&own,8);
        kickSwapQueue();
    }
METHODS
SHOWN
};
// CUT (check-boot1.py kb13: check-kb13.cpp follows here instead)
static int bad;
static void expect(const char *what,bool ok) {if(!ok) {printf("  FAULT: %s\n",what);++bad;}}
static void reset() {gCopying=false;gCpuCopies=gAccepted=gRefused=0;memset(native_legacy_copy_fence,0,sizeof native_legacy_copy_fence);CLEAR}
int main(int argc,char **argv) {
    gSwitches=argc>1?(uint32_t)strtoul(argv[1],nullptr,10):0;
    static OriginalLegacySwapRequest a,b,c;
    {   // the race: the timer ticks while the GPU copies A
        reset();Display d;d.queue(&a);
        expect("A goes to the GPU",gAccepted==1 && d.gpuRequest==&a);
        d.fenceTick();
        expect("the tick offers nothing again",gRefused==0);
        expect("the CPU does not copy a frame the GPU is copying",gCpuCopies==0);
        expect("A is not retired before the GPU finished it",d.completed==0);
        gCopying=false;d.finishGpuSwap(0);
        expect("exactly one retirement, none refused",d.completed==1 && native_legacy_copy_fence[9]==0);
        expect("nothing stays latched",!d.transferred && !d.gpuRequest);
        d.queue(&b);expect("the next frame goes to the GPU",gAccepted==2);
        gCopying=false;d.finishGpuSwap(0);expect("and is retired",d.completed==2);
    }
    {   // the tick comes, and the client queued B behind A
        reset();Display d;d.queue(&a);d.queue(&b);d.fenceTick();d.fenceTick();
        expect("two ticks with B waiting: no CPU copy, no second offer",gCpuCopies==0 && gRefused==0);
        gCopying=false;d.finishGpuSwap(0);
        expect("A's end starts B on the GPU",d.completed==1 && gAccepted==2 && d.gpuRequest==&b);
        gCopying=false;d.finishGpuSwap(0);expect("B retired once",d.completed==2 && native_legacy_copy_fence[9]==0 && !d.transferred);
    }
    {   // a GPU copy that failed: the CPU copy still happens, once
        reset();Display d;d.queue(&a);d.fenceTick();gCopying=false;d.finishGpuSwap(5);
        expect("a failed GPU copy falls back to exactly one CPU copy",gCpuCopies==1 && d.completed==1 && !d.transferred && !d.gpuRequest);
    }
    {   // no GPU copy running: the tick still lets the queue go on (what it is for)
        reset();Display d;d.wrote=0;d.queue(&a);expect("held while its GPU work runs",d.transferred && gAccepted==0);
        d.wrote=1;d.fenceTick();expect("the tick starts it",gAccepted==1);gCopying=false;d.finishGpuSwap(0);expect("retired",d.completed==1);
    }
    {   // the retirement fix: A disappeared from the queue while the GPU copied it, B is the head
        reset();Display d;d.queue(&a);
        unsigned char *q=reinterpret_cast<unsigned char *>(&d)+5472;const void *none=nullptr,*headField=q+8;memcpy(q+8,&none,8);memcpy(q+16,&headField,8);
        d.queue(&c);gCopying=false;d.finishGpuSwap(0);
        expect("RETIRE a refused retirement does not stop later frames",gAccepted==2 && d.gpuRequest==&c);
    }
    return bad;
}
