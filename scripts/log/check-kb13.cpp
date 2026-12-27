// SPDX-License-Identifier: BSD-2-Clause-Patent
// kb13 (PLAN-min-boots.md 16): one late or lost frame must not block the later ones. The display's real queue methods (head of check-f0-display.cpp)
// and the presenter's real state machine (NativeGOPSwap.h) run together; the presenter's calls stand here in the order of NativeGOPPresenter.cpp.
// usage: t [evict 0|1] [random seeds]. Prints FAULT lines, and TRACE <hash> of what the display saw (switch off must equal the code before).
#include "NativeGOPSwap.h"
#ifndef NGS_FALL_SAY      // the code before kb13
#define OLD 1
enum {NGS_EV_UNSEEN=1,NGS_EV_NOMAP=2,NGS_EV_DEAD=3};
#define EV(k) 0ull
#else
#define OLD 0
#define EV(k) P.st.evicted[k]
#endif
static int bad;static const char *at="";static uint64_t trace=1469598103934665603ull;
static void expect(const char *what,bool ok) {if(!ok) {if(bad<12)printf("  FAULT: %s: %s\n",at,what);++bad;}}
static void note(uint64_t v) {trace=(trace^v)*1099511628211ull;}
struct Presenter {
    NgsState st;Display *d;uint64_t now,armed,armedSeq;int memRefs,mapRefs;int mem[1];int ids[4096];
    // the plugin and its GPU
    uint64_t holds;bool gpuReads;uint64_t pid;int falls,backs,lastWhy;
} P;
static void say() {
#if !OLD
    if(P.st.fall.say==1) {++P.falls;P.lastWhy=P.st.fall.why;} if(P.st.fall.say==2)++P.backs;
    P.st.fall.say=0;
#endif
}
static void act(const NgsAction &a) {
    if(a.release) {--P.memRefs;if(a.map)--P.mapRefs;}
    if(a.notify) {gCopying=false;P.d->finishGpuSwap(a.status);}
#if !OLD
    if(a.repaint)P.d->gpuStale();
#endif
}
static bool offer(int id) {
    const bool ok=ngs_offer(&P.st,P.d,P.mem,32,8,8,P.now);say();note(ok);
    if(ok) {++P.memRefs;P.ids[P.st.swap.sequence%4096]=id;P.armed=P.now+100;P.armedSeq=P.st.swap.sequence;}
    return ok;
}
static void timer() {   // expireThunk
    if(!P.armed || P.now<P.armed)return;
    P.armed=0;NgsAction a;const uint64_t seq=P.armedSeq;
    if(ngs_expire(&P.st,seq,P.now,&a)==NGS_OK) {
#if !OLD
        if(!a.evicted)
#endif
            P.armed=P.now+900;
    } else ngs_overdue(&P.st,seq,P.now,&a);
    act(a);
}
static void pass(uint64_t ms) {for(uint64_t end=P.now+ms;P.now<end;) {const uint64_t step=P.armed && P.armed<end && P.armed>P.now?P.armed-P.now:end-P.now;P.now+=step;timer();}}
// the plugin's WAIT: 1 a frame, mapped, its GPU copy starts. slow: the mapping takes that long; lost: it fails.
static bool wait(unsigned closing=0,uint64_t slow=0,bool lost=false) {
    NgsAction a;uint64_t seq;
#if !OLD
    if(ngs_client(&P.st,P.pid,closing,P.now,&a)==NGS_OK)act(a);
#endif
    (void)closing;
    if(!ngs_ready(&P.st) || ngs_deliver_at(&P.st,&seq,P.now)!=NGS_OK)return false;
    if(slow)pass(slow);
    static int map;++P.mapRefs;
    if(lost || ngs_attach_map(&P.st,seq,&map)!=NGS_OK) {
        --P.mapRefs;
#if !OLD
        if(ngs_unmapped(&P.st,seq,&a)==NGS_OK)act(a);
#endif
        return false;
    }
    P.holds=seq;P.gpuReads=true;return true;
}
static void gpuWrites() {if(P.gpuReads) {gShown=P.ids[P.holds%4096];P.gpuReads=false;}}   // the copy lands on the screen
static void complete(int status=0) {
    gpuWrites();if(!P.holds)return;
    const uint64_t seq=P.holds;P.holds=0;NgsAction a;if(ngs_complete_at(&P.st,seq,status,P.now,&a)==NGS_OK)act(a);
    say();
}
static OriginalLegacySwapRequest reqs[64];static OSObject surfaces[64];static int newest,nextReq;
static void frame(bool blank=false) {
    if(P.d->pendingSwapRequest() && P.d->pendingSwapRequest()==&reqs[nextReq%64])return;   // 64 unretired frames: the client would stop
    OSObject *s=&surfaces[nextReq%64];const int held=s->refs;(void)held;
    if(!blank) {s->id=++newest;} else newest=0;
    P.d->queue(&reqs[nextReq%64],blank?nullptr:s,blank);++nextReq;note(gShown);
}
static void fresh(Display *d,const char *what,uint64_t next) {
    at=what;memset(&P,0,sizeof P);P.d=d;P.st.gpu_mode=P.st.online=1;P.st.rule=1;P.st.warmup_swaps=NGS_WARMUP_SWAPS;P.st.next_sequence=next;P.now=1000;P.pid=52;gOffer=offer;gCopying=false;gCpuCopies=0;gShown=0;newest=0;nextReq=0;
    for(auto &s:surfaces) {s.refs=0;s.id=0;}
#if !OLD
    P.st.evict=gEvict;
#endif
    wait();
}
static bool serve() {frame();const bool took=wait();if(took) {pass(8);complete();wait();}return took;}   // one ordinary frame
static void minute(const char *what) {   // later frames reach the GPU again, in order
    const uint64_t before=P.st.completions;for(int i=0;i<60;++i) {serve();pass(16);expect("the newest frame is on the screen",gShown==newest);}
    char line[120];snprintf(line,sizeof line,"BLOCKED %s: later frames go to the GPU",what);expect(line,P.st.completions>=before+59);
#if !OLD
    if(gEvict) {static NgsShown n;memset(&n,0,sizeof n);ngs_shown(&n,P.now,before,native_legacy_cpu_shown);const uint32_t cpu=native_legacy_cpu_shown;serve();pass(16);P.st.swap.offered=1;P.st.swap.delivered=1;P.st.swap.owner=P.pid;P.st.swap.memory=P.mem;P.st.swap.expired=1;++P.memRefs;frame();
        ngs_shown(&n,P.now+60000,P.st.completions,native_legacy_cpu_shown);snprintf(line,sizeof line,"COUNT %s: GPU and CPU frames counted by who showed them",what);
        expect(line,n.d_gpu==P.st.completions-before && n.d_gpu>=60 && n.d_cpu==1 && native_legacy_cpu_shown==cpu+1);ngs_swap_clear(&P.st.swap);--P.memRefs;}
#endif
    expect("one frame at a time, all resources returned",P.memRefs==0 && P.mapRefs==0);
}
int main(int argc,char **argv) {
    gEvict=argc>1 && atoi(argv[1])==1;gSwitches=NATIVE_LEGACY_BIT_F0|NATIVE_LEGACY_BIT_RETIRE|NATIVE_LEGACY_BIT_PRESENT;const int seeds=argc>2?atoi(argv[2]):0;
    {   // control: gr2d's frame 2417, picked up, finished after 1001 ms with newer frames behind it
        Display d;fresh(&d,"late frame, living client",2415);serve();frame();wait();const uint64_t out=P.holds;
        pass(1001);frame();frame();wait();expect("a frame the living client holds stays",P.st.swap.offered && P.st.swap.sequence==out && P.mapRefs==1);
        const int fromCpu=gShown;expect("the newer frame is shown by the CPU",fromCpu==newest);
        gpuWrites();expect("(the late GPU copy lands on top)",gShown!=newest);complete();
        expect("ORDER the newest frame is shown again after the late copy",gShown==newest);
        expect("counted late once",P.st.overdue==1);wait();minute("2417");
#if !OLD
        if(gEvict)expect("nothing was let go",!EV(1) && !EV(2) && !EV(3));
#endif
    }
    {   // the same, but the screen went black meanwhile
        Display d;fresh(&d,"late frame, then black",100);serve();frame();wait();pass(150);frame(true);complete();expect("ORDER black stays black",gShown==0);wait();minute("black");
    }
    {   // gr2c's frame 12705: the plugin's thread was busy elsewhere, nobody picked it up
        Display d;fresh(&d,"gr2c 12705",12703);serve();frame();pass(100);const unsigned cpu=gCpuCopies;expect("the CPU shows it at the deadline",cpu==1 && gShown==newest);
        for(int i=0;i<20;++i) {frame();pass(50);expect("a busy client costs no frame the deadline",gShown==newest);}
        minute("12705");
#if !OLD
        if(gEvict) {expect("let go once, no failure",EV(NGS_EV_UNSEEN)==1 && !P.st.overdue && !P.st.failures);expect("the log says when, why and the end",P.falls==1 && P.backs==1 && P.lastWhy==NGS_WHY_CLIENT);}
#endif
    }
    {   // gr2d's frame 4296: picked up, then backboardd died; its connection tells the presenter nothing
        Display d;fresh(&d,"gr2d 4296",4294);serve();frame();wait();pass(1100);for(int i=0;i<30;++i) {frame();pass(100);}
        P.pid=419;wait(1);expect("while the driver still ends the dead process' work the frame stays",P.st.swap.offered && P.mapRefs==1);
        gpuWrites();P.holds=0;pass(500);wait(0);expect("ORDER the newest frame is on the screen",gShown==newest);minute("4296");
#if !OLD
        if(gEvict) {expect("let go once, counted once",EV(NGS_EV_DEAD)==1 && P.st.dead==1 && P.st.failures==1);expect("the log says when, why and the end",P.falls==1 && P.backs==1 && P.lastWhy==NGS_WHY_BUSY);}
#endif
    }
    {   // died with a frame still in time
        Display d;fresh(&d,"death in time",50);serve();frame();wait();P.gpuReads=false;P.holds=0;P.pid=60;pass(20);wait();if(gEvict)expect("the CPU shows it at once",gShown==newest);pass(1100);minute("death in time");
    }
    {   // the mapping took over 100 ms
        Display d;fresh(&d,"slow mapping",50);serve();frame();expect("no address for a late mapping",!wait(0,150));pass(1000);wait();minute("slow mapping");
    }
    {   // the mapping failed at once
        Display d;fresh(&d,"failed mapping",50);serve();frame();wait(0,0,true);if(gEvict)expect("the CPU shows it at once, one failure",gShown==newest && P.st.failures==1);pass(1100);wait();minute("failed mapping");
    }
    {   // a CPU frame, then a GPU frame that ends late with nothing newer: the CPU's older frame must not come back
        Display d;fresh(&d,"late, nothing newer",100);serve();frame();pass(100);frame();const int cpu=gShown;wait();frame();wait();pass(150);complete();
        if(gEvict)expect("ORDER an older frame never comes back",gShown==newest && gShown>cpu);wait();if(gEvict)minute("nothing newer");
    }
#if !OLD
    if(gEvict) {   // a frame still being drawn (late) beside the presenter: older than an accepted one, newer than a repainted one
        Display d;fresh(&d,"late frame beside",100);serve();d.late.surface=&surfaces[40];frame();expect("ORDER a delayed frame is dropped when a newer one goes to the GPU",!d.late.surface);
        wait();pass(150);frame();d.late.surface=&surfaces[40];const uint32_t copies=d.copiesDone;complete();
        expect("ORDER a repaint does not drop the newer delayed frame",gShown==newest && d.late.surface && d.copiesDone==copies);d.late.surface=nullptr;
    }
    if(gEvict) {   // the guard itself: only the frame that was picked up and not mapped
        Display d;fresh(&d,"not mapped",100);serve();frame();wait();NgsAction a;const uint64_t held=P.st.swap.sequence;
        expect("SAFE a mapped frame is not let go as unmapped",ngs_unmapped(&P.st,held,&a)==NGS_NONE && !a.release && P.st.swap.offered);
        P.st.swap.map=nullptr;expect("SAFE another frame's number lets nothing go",ngs_unmapped(&P.st,held-1,&a)==NGS_NONE && !a.release && P.st.swap.offered);
    }
#endif
    for(int seed=1;seed<=seeds;++seed) {   // random orders
        Display d;char name[40];snprintf(name,sizeof name,"random %d",seed);fresh(&d,name,10);uint32_t r=seed*2654435761u;auto pick=[&](unsigned n) {r^=r<<13;r^=r>>17;r^=r<<5;return r%n;};
        for(int i=0;i<300;++i) {
            const uint64_t held=P.holds;
            switch(pick(12)) {
            case 0:case 1:case 2:frame(pick(20)==0);break;
            case 3:case 4:if(!P.holds)wait(0,pick(8)?0:pick(200),!pick(12));break;
            case 5:case 6:if(P.holds)complete(pick(40)?0:5);break;
            case 7:gpuWrites();break;
            case 8:pass(pick(30));break;
            case 9:pass(pick(400));break;
            case 10:if(!pick(6))pass(1200);break;
            case 11:if(!pick(10)) {P.gpuReads=false;P.holds=0;++P.pid;}break;   // backboardd dies, its GPU work ends with it
            }
            say();note(gShown);note(P.st.offers);
            if(held && P.holds==held)expect("SAFE a frame the living client holds is never let go",P.st.swap.offered && P.st.swap.sequence==held && P.mapRefs==1);
            expect("SAFE resources returned exactly once",P.memRefs==(P.st.swap.offered?1:0) && P.mapRefs==(P.st.swap.map?1:0));
        }
        if(P.holds)complete();pass(1200);
        if(!P.st.disabled) {wait();minute("random");}
        else {frame();expect("switched off: the CPU shows every frame",gShown==newest);}
        P.d->dropLateShown();int refs=0;for(auto &s:surfaces)refs+=s.refs;expect("every surface returned",refs==0);
    }
    printf("TRACE %016llx\n",(unsigned long long)trace);
    return bad!=0;
}
