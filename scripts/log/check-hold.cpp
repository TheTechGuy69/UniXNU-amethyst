// SPDX-License-Identifier: BSD-2-Clause-Patent
// g9a-nm-fix-1, the flicker lock (check-hold.py). Real: the display's queue, copy, late-frame and hold methods (cut out into the head of check-f0-display.cpp)
// and the presenter's state machine (NativeGOPSwap.h). Played: iOS bringing frames, the plugin, its GPU copy, time. Every write to the screen is seen, one by one.
// usage: t <lock 0|1> <random seeds>. Prints FAULT lines, a summary, and TRACE (lock off: must equal the code before).
#include "NativeGOPSwap.h"
static int bad;static std::string at;static uint64_t trace=1469598103934665603ull;
static void note(uint64_t v) {trace=(trace^v)*1099511628211ull;}
static void expect(const char *what,bool ok) {if(!ok) {if(bad<14)printf("  FAULT: %s: %s\n",at.c_str(),what);++bad;}}
static bool gLock;
static struct {NgsState st;Display *d;uint64_t now,armed,armedSeq;int memRefs,mapRefs,mem[1],ids[4096];uint64_t holds;bool gpuReads;uint64_t pid;} P;
static unsigned writes,afterOff,backwards,blackAfterOff,texts;static int most;static bool wasBlack;
static bool off() {return P.st.disabled;}
void screenWrite(int from,int to) {   // called for every write of the screen (struct Screen, check-hold.py)
    note(to);++writes;
    if(from==to)return;
    if(off()) {++afterOff;if(!to)++blackAfterOff;}
    if(to && (to<most || (wasBlack && to==most)))++backwards;
    if(to>most)most=to;
    wasBlack=!to;
}
extern "C" void amethyst_hold_text(void) {++texts;expect("the text comes with the held picture, once",native_legacy_hold==2 && texts==1);}
static void publish() {PUBLISH}
static void act(const NgsAction &a) {
    if(a.release) {--P.memRefs;if(a.map)--P.mapRefs;}
    if(a.notify)P.d->finishGpuSwap(a.status);
    if(a.repaint)P.d->gpuStale();
}
static bool offer(int id) {
    const bool ok=ngs_offer(&P.st,P.d,P.mem,32,8,8,P.now);publish();note(ok);
    if(ok) {++P.memRefs;P.ids[P.st.swap.sequence%4096]=id;P.armed=P.now+100;P.armedSeq=P.st.swap.sequence;}
    return ok;
}
static void ticks() {   // the presenter's timer and the display's
    if(P.armed && P.now>=P.armed) {
        P.armed=0;NgsAction a;const uint64_t seq=P.armedSeq;
        if(ngs_expire(&P.st,seq,P.now,&a)==NGS_OK) {if(!a.evicted)P.armed=P.now+900;} else ngs_overdue(&P.st,seq,P.now,&a);
        publish();act(a);
    }
    if(P.d->timer.armed) {P.d->timer.armed=0;P.d->fenceTick();}
}
static void pass(uint64_t ms) {while(ms--) {++P.now;gNow+=1000000;ticks();}}
static bool wait(unsigned closing=0,bool lost=false) {
    NgsAction a;uint64_t seq;
    if(ngs_client(&P.st,P.pid,closing,P.now,&a)==NGS_OK) {publish();act(a);}
    const bool have=ngs_ready(&P.st) && ngs_deliver_at(&P.st,&seq,P.now)==NGS_OK;publish();
    if(!have)return false;
    static int map;++P.mapRefs;
    if(lost || ngs_attach_map(&P.st,seq,&map)!=NGS_OK) {--P.mapRefs;const bool did=ngs_unmapped(&P.st,seq,&a)==NGS_OK;publish();if(did)act(a);return false;}
    P.holds=seq;P.gpuReads=true;return true;
}
static void lands() {if(P.gpuReads) {gShown=P.ids[P.holds%4096];P.gpuReads=false;}}
static void complete(int status=0,bool written=true) {
    if(written)lands();P.gpuReads=false;if(!P.holds)return;
    const uint64_t seq=P.holds;P.holds=0;NgsAction a;const bool did=ngs_complete_at(&P.st,seq,status,P.now,&a)==NGS_OK;publish();if(did)act(a);
}
static void window(int open,int failed) {NgsAction a;ngs_window(&P.st,open,failed,&a);publish();act(a);}
static OriginalLegacySwapRequest reqs[256];static OSObject surfaces[256];static int newest;static unsigned queued;
static void frame(bool blank=false) {
    OSObject *s=&surfaces[queued%256];if(!blank)s->id=++newest;
    P.d->queue(&reqs[queued%256],blank?nullptr:s,blank);++queued;
}
static void fresh(Display *d,const std::string &what) {
    at=what;memset(&P,0,sizeof P);P.d=d;P.st.gpu_mode=P.st.online=P.st.rule=P.st.evict=1;P.st.hold=gLock;P.st.warmup_swaps=NGS_WARMUP_SWAPS;P.now=1000;P.pid=52;
    gOffer=offer;gCopying=false;gShown.v=0;newest=0;queued=0;most=0;wasBlack=false;writes=afterOff=backwards=blackAfterOff=texts=0;native_legacy_frozen=0;gKnown=true;gSent=gEnded=0;
    HOLDCLEAR
    for(auto &s:surfaces) {s.refs=0;s.id=0;} publish();wait();
}
static void serve() {frame();if(wait()) {pass(8);complete();wait();}}   // one ordinary frame
static void begin() {for(int i=0;i<7;++i) {serve();pass(8);}}
static void failed() {frame();if(wait()) {pass(60);complete(5,false);wait();}}   // NativeMetal reports an error in time, nothing was written
static void still() {   // ten minutes after the off: frames, black, a new backboardd, the display off and on, the recovery, a late frame, the calm time's tries
    const unsigned before=afterOff;const int held=gShown.v;
    for(int i=0;i<600;++i) {
        frame(i%50==49);if(i%40==0)wait();
        if(i==100)++P.pid;
        if(i==200)window(1,0);
        if(i==203)window(0,0);
        if(i==300)native_legacy_frozen=1;
        if(i==310)native_legacy_frozen=0;
        if(i%90==10) {P.d->wrote=2;gSent++;frame();P.d->wrote=1;pass(3);gEnded=gSent;}
        pass(i%100?4:61000);
    }
    expect("STILL nothing moves for ten minutes",afterOff==before && gShown.v==held);expect("STILL no frame goes to the GPU any more",off());
    NgsState t=P.st;t.window=0;t.online=t.gpu_client=1;t.swap.offered=0;t.no_retry=0;t.off_seen_ms=1;expect("STILL the presenter itself never tries again",!ngs_retry(&t,100000000) && t.disabled);
}
static void settled(unsigned changes) {
    expect("ONE at most one change after the presenter went off",afterOff<=1);expect("ONE the change expected here",afterOff==changes);
    expect("no black after it",!blackAfterOff);expect("FORWARD never an older picture",!backwards);
    expect("QUEUE iOS goes on: every frame is retired",P.d->completed==queued && !P.d->transferred);expect("resources returned",P.memRefs==(P.st.swap.offered?1:0) && P.mapRefs==(P.st.swap.map?1:0));
    int refs=0;for(auto &s:surfaces)refs+=s.refs;expect("no surface kept",refs==0);expect("held",native_legacy_hold==2);
}
int main(int argc,char **argv) {
    gLock=argc>1 && atoi(argv[1]);const int seeds=argc>2?atoi(argv[2]):0;gEvict=true;gWide=(1ull<<38)|(gLock?1ull<<42:0);gSwitches=NATIVE_LEGACY_BIT_F0|NATIVE_LEGACY_BIT_RETIRE|NATIVE_LEGACY_BIT_PRESENT;
    unsigned total=0;
    {   // g9a-wait's own order: seven good frames, three reported as failed, 69 more frames, a try after 63 s
        Display d;fresh(&d,"g9a-wait");begin();failed();failed();failed();expect("off after three",off());const int last=newest;
        for(int i=0;i<69;++i) {frame();pass(700);}
        pass(15000);failed();for(int i=0;i<20;++i) {frame();pass(40);}
        total=afterOff;if(gLock) {expect("the newest finished picture is held",gShown.v==last && texts==1);settled(1);still();settled(1);}
    }
    if(gLock) {
        {   // the third failure is a frame that never ended: overdue, its copy still out, the CPU had shown it
            Display d;fresh(&d,"overdue, shown by the CPU");begin();failed();failed();frame();wait();pass(150);const int n=newest;expect("shown at the deadline",gShown.v==n);frame();frame();pass(900);
            expect("off",off());expect("newer frames wait while the old copy can land",gShown.v==n && afterOff==0);complete(0);expect("then the newest is shown",gShown.v==newest && texts==1);settled(1);still();settled(1);
        }
        {   // the same, and the copy never ends
            Display d;fresh(&d,"overdue for ever");begin();failed();failed();frame();wait();pass(150);frame();pass(900);expect("off",off());const int held=gShown.v;for(int i=0;i<300;++i) {frame(i%30==7);pass(16);}
            expect("nothing moves",afterOff==0 && gShown.v==held && !backwards);expect("iOS goes on",d.completed==queued);gShown=P.ids[P.holds%4096];expect("even if it lands then",afterOff==0);d.dropLateShown();
        }
        {   // the display had skipped the late frame (a newer one waited): the landing itself is the one change
            Display d;fresh(&d,"overdue, not shown");d.presentOn=true;ngq_init(&d.presentQueue,NGQ_MAILBOX,0);begin();failed();failed();frame();wait();frame();pass(150);const int before=gShown.v;expect("skipped",before<newest-1);pass(900);expect("off",off());
            complete(0);expect("the late copy is the last change",gShown.v==newest-1 && !texts);settled(1);still();settled(1);
        }
        {   // late, and then an error
            Display d;fresh(&d,"late and bad");begin();failed();failed();frame();wait();pass(150);frame();pass(20);complete(5,false);expect("off",off());expect("the newest",gShown.v==newest);settled(1);still();settled(1);
        }
        {   // late and bad, nothing newer: nothing has to change
            Display d;fresh(&d,"late and bad, nothing newer");begin();failed();failed();frame();wait();pass(150);complete(5,false);expect("off",off());expect("the newest",gShown.v==newest);settled(0);still();settled(0);
        }
        {   // backboardd dies three times with a frame in its hands (the way back to Turnip ends it too): the lock wins
            Display d;fresh(&d,"dead three times");begin();for(int i=0;i<3;++i) {frame();wait();P.gpuReads=false;P.holds=0;++P.pid;pass(30);wait();}
            expect("off",off());expect("the newest",gShown.v==newest);settled(1);still();settled(1);
        }
        {   // three frames that could not be mapped
            Display d;fresh(&d,"not mapped");begin();for(int i=0;i<3;++i) {frame();wait(0,true);}expect("off",off());settled(1);still();settled(1);
        }
        {   // the recovery's end counts what failed in its window; a frame is at the GPU then
            Display d;fresh(&d,"failed recovery");begin();window(1,0);failed();failed();failed();frame();wait();window(0,1);expect("off",off());pass(5);complete(5,false);settled(1);still();settled(1);
        }
        {   // the same, but that frame's copy works: its landing is the last change
            Display d;fresh(&d,"failed recovery, good copy");begin();window(1,0);failed();failed();failed();frame();wait();window(0,1);expect("off",off());frame();pass(5);complete(0);expect("it landed",gShown.v==newest-1);settled(1);still();settled(1);
        }
        {   // it goes off with nothing on its way, and black comes first
            Display d;fresh(&d,"failed recovery, black first");begin();window(1,0);failed();failed();failed();window(0,1);expect("off",off());const int before=gShown.v;frame(true);expect("no black",gShown.v==before);frame();expect("the next picture is the last",gShown.v==newest);settled(1);still();settled(1);
        }
        {   // another app's hang switched it off and would have taken it back: off stays off
            Display d;fresh(&d,"window takes back");begin();failed();failed();frame();wait();pass(1100);expect("off",off());window(1,0);window(0,NGS_WINDOW_OTHER);expect("still off",off());complete(0);settled(0);still();settled(0);
        }
        {   // black is the newest when it goes off: the picture before it is held, no change to black
            Display d;fresh(&d,"black waits");begin();failed();failed();frame();wait();pass(150);frame(true);pass(900);complete(0);expect("off",off());settled(0);still();settled(0);
        }
        {   // before the off: a late copy, newer frames wait for it, then only the newest; the recovery's freeze in between
            Display d;fresh(&d,"late but well");begin();frame();wait();pass(150);const int n=newest;frame();pass(20);frame();pass(20);expect("they wait",gShown.v==n);native_legacy_frozen=1;complete(0);expect("frozen",gShown.v==n);native_legacy_frozen=0;pass(3);
            expect("the newest after it",gShown.v==newest && !off());wait();begin();expect("and it goes on",gShown.v==newest && !backwards);
        }
        {   // a delayed frame (its drawing took too long) is older than one that waits
            Display d;fresh(&d,"delayed and waiting");begin();frame();wait();pass(150);d.wrote=2;++gSent;frame();d.wrote=1;frame();gEnded=gSent;pass(5);complete(0);expect("the newest wins",gShown.v==newest && !backwards);
        }
    }
    unsigned offs=0;
    for(int seed=1;seed<=seeds;++seed) {
        Display d;fresh(&d,"random "+std::to_string(seed));uint32_t r=seed*2654435761u;auto pick=[&](unsigned n) {r^=r<<13;r^=r>>17;r^=r<<5;return r%n;};
        if(pick(2)) {d.presentOn=true;ngq_init(&d.presentQueue,pick(2)?NGQ_MAILBOX:NGQ_FIFO,0);}
        bool win=false;
        for(int i=0;i<260;++i) {
            switch(pick(14)) {
            case 0:case 1:case 2:frame(pick(20)==0);break;
            case 3:case 4:if(!P.holds)wait(0,!pick(12));break;
            case 5:case 6:if(P.holds)complete(pick(6)?0:5,pick(2));break;
            case 7:lands();break;
            case 8:pass(pick(30));break;
            case 9:pass(pick(200));break;
            case 10:if(!pick(6))pass(1100);break;
            case 11:if(!pick(10)) {P.gpuReads=false;P.holds=0;++P.pid;}break;
            case 12:if(!pick(8)) {win=!win;window(win,pick(3));}break;
            case 13:if(!pick(6)) {native_legacy_frozen=1;pass(5);native_legacy_frozen=0;}else if(!pick(3)) {++gSent;d.wrote=2;frame();d.wrote=1;pass(pick(5));gEnded=gSent;}break;
            }
            note(gShown.v);note(P.st.offers);note(d.completed);
        }
        offs+=off();
        if(gLock) {
            if(P.holds)complete();if(win)window(0,0);pass(3);
            expect("RANDOM at most one change after the off",afterOff<=1);expect("RANDOM never an older picture",!backwards);expect("RANDOM never black after it",!blackAfterOff);expect("RANDOM the text at most once",texts<=1);
            if(!off()) {wait();frame();for(int i=0;i<300 && (P.holds || d.pendingSwapRequest());++i) {if(P.holds || wait()) {pass(5);complete();}pass(3);}pass(30);expect("RANDOM live: the newest is shown",off() || gShown.v==newest);}
        }
        d.dropLateShown();int refs=0;for(auto &s:surfaces)refs+=s.refs;expect("RANDOM every surface returned",refs==0);
    }
    if(gLock)expect("the random orders reached the off often",!seeds || offs>unsigned(seeds)/4);
    printf("changes after the off in g9a-wait's order: %u; random orders %d, %u of them went off\nTRACE %016llx\n",total,seeds,offs,(unsigned long long)trace);
    return bad!=0;
}
