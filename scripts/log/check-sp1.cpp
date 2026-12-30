// SPDX-License-Identifier: BSD-2-Clause-Patent
// sp1 (PLAN-min-boots.md 20): the display's real queue methods (head of check-f0-display.cpp) with a frame whose drawing still runs.
// usage: t [switch 0|1]
static int bad;static const char *at="";
static void expect(const char *what,bool ok) {if(!ok) {printf("  FAULT: %s: %s\n",at,what);++bad;}}
static uint64_t tagOf(const char *s) {uint64_t t=0;memcpy(&t,s,8);return t;}
static void job(const char *who) {++gSent;native_adreno_recent[gSent&15][0]=gSent;native_adreno_recent[gSent&15][1]=tagOf(who);}
static OriginalLegacySwapRequest a,b;
static void fresh(Display &d,const char *what,const char *who="backboardd") {
    at=what;gCopying=false;gCpuCopies=gAccepted=gRefused=0;gKnown=gTakes=true;gNow+=1000000000;gEnded=gSent;native_legacy_early={};
    d.presentOn=true;ngq_init(&d.presentQueue,NGQ_FIFO,60);d.wrote=0;job(who);
}
int main(int argc,char **argv) {
    gEarly=argc>1 && atoi(argv[1])==1;gEvict=true;gSwitches=NATIVE_LEGACY_BIT_F0|NATIVE_LEGACY_BIT_RETIRE;
    const unsigned on=gEarly;
    {   Display d;fresh(d,"own drawing runs");job("backboardd");d.queue(&a);
        expect("offered at once with the switch, held without",gAccepted==on && !!d.gpuRequest==!!on && d.transferred && !gCpuCopies && !d.completed);
        expect("the poll stops only when it went",d.timer.armed==(on?0u:200u));
        d.fenceTick();expect("a tick changes nothing",gAccepted==on && !gCpuCopies);
        gEnded=gSent;d.wrote=1;if(!on)d.fenceTick();
        gNow+=5000000;gCopying=false;d.finishGpuSwap(0);
        expect("shown and retired once",d.completed==1 && gAccepted==1 && !gCpuCopies && native_legacy_early.frames==1 && native_legacy_early.copy_us==5000);
        expect("counted",native_legacy_early.early==on && !native_legacy_early.broken && nge_verdict(on,&native_legacy_early)==(int)on);
        d.wrote=0;gEnded=gSent;job("backboardd");d.queue(&b);expect("the pacing keeps the wait",gAccepted==1 && d.transferred && d.timer.armed==200);
    }
    {   Display d;fresh(d,"another app's job runs","com.apple.WebKit.GPU");d.queue(&a);expect("held",!gAccepted && d.transferred && !gCpuCopies);}
    {   Display d;fresh(d,"another app's job behind ours");job("com.apple.WebKit.GPU");d.queue(&a);expect("held",!gAccepted && !gCpuCopies);}
    {   Display d;fresh(d,"nine jobs");for(int i=0;i<8;++i)job("backboardd");d.queue(&a);expect("held",!gAccepted);}
    {   Display d;fresh(d,"no reading");gKnown=false;d.queue(&a);expect("held",!gAccepted && !gCpuCopies);}
    {   Display d;fresh(d,"the presenter would not take it");gTakes=false;d.queue(&a);expect("not even offered",!gAccepted && !gRefused && !gCpuCopies && d.transferred);}
    {   Display d;fresh(d,"refused after all");gCopying=true;const uint64_t shown=d.presentQueue.last_present_us;d.queue(&a);
        expect("no CPU copy, held, nothing counted as shown",!gCpuCopies && !d.completed && d.transferred && d.presentQueue.last_present_us==shown && !d.presentQueue.presented && gRefused==on && native_legacy_early.refused==on);
        gCopying=false;d.wrote=1;gEnded=gSent;d.fenceTick();expect("goes when drawn",gAccepted==1 && !gCpuCopies);
    }
    {   Display d;fresh(d,"a newer frame waits");d.transferred=true;d.queue(&a);d.queue(&b);d.transferred=false;d.kickSwapQueue();
        expect("the older one is skipped as before",d.presentQueue.skipped_running==1 && d.completed==1);expect("the newer one goes",gAccepted==on && (!on || d.gpuRequest==&b));
    }
    if(on) {   Display d;fresh(d,"the copy is lost");d.queue(&a);gCopying=false;gTakes=false;d.finishGpuSwap(5);
        expect("the CPU waits for the drawing",!gCpuCopies && !d.completed && native_legacy_early.unfinished==1);
        d.wrote=1;gEnded=gSent;gCopying=true;gNow+=20000000;d.fenceTick();expect("then copies it once",gCpuCopies==1 && d.completed==1);
    }
    if(on) {   Display d;fresh(d,"broken order");d.queue(&a);gCopying=false;d.finishGpuSwap(0);
        expect("seen, coded",native_legacy_early.broken==1 && nge_verdict(1,&native_legacy_early)==-881);
        gNow+=20000000;d.queue(&b);expect("no frame goes early any more",gAccepted==1 && d.transferred);
        d.wrote=1;d.fenceTick();gCopying=false;d.finishGpuSwap(0);expect("a waited frame is not called early",gAccepted==2 && native_legacy_early.broken==1);
    }
    {   uint64_t j[2][2]={{5,9},{6,9}};at="no unfinished job";expect("not early",!nge_own(j,2,6,6,9) && nge_own(j,2,6,4,9) && !nge_own(j,2,7,4,9));
        const NgeCount z={};NgeCount m;memset(&m,0xff,sizeof m);m.looks/=200;m.busy=m.empty=m.unknown=m.looks;m.early=m.refused=m.unfinished=m.wait_us=m.copy_us=1ull<<40;m.frames=1000000;char r[480];
        at="the row";expect("fits",nge_row(r,sizeof r,~0ull,~0u,1,&z,&m,1000000,800,100)>0);
        NgeCount y={};y.frames=250;y.wait_us=250000;y.copy_us=1500000;y.looks=400;y.busy=100;y.empty=20;y.unknown=40;y.early=200;
        nge_row(r,sizeof r,60000,5000,1,&z,&y,0,150,60);if(on)puts(r);
        expect("numbers",strstr(r,"shown 250 frames (GPU 250 CPU 0), 50.0/s; a frame: every 20000 us, waited for drawing 1000 us, present 6000 us; GPU busy 25% (emptying for a switch 5%), not known 10%; CPU 150% of a core, busiest 60%; early on +200")!=nullptr==true || !on);
    }
    return bad;
}
