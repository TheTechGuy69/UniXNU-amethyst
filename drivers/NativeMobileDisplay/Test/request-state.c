// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../NativeLegacyRequest.h"
#include <assert.h>
#include <string.h>
int main(void) {
    {
        int requests[9]={0};const void *entries[8]={0};
        assert(!native_legacy_track_request(entries,8,0));
        for(unsigned i=0;i<8;++i)assert(native_legacy_track_request(entries,8,&requests[i]));
        assert(native_legacy_track_request(entries,8,&requests[0]));
        assert(!native_legacy_track_request(entries,8,&requests[8]));
        for(unsigned i=0;i<8;++i)assert(entries[i]==&requests[i]);
        entries[3]=0;
        assert(native_legacy_track_request(entries,8,&requests[8]));
        assert(entries[3]==&requests[8]);
    }
    for(unsigned v=0;v<3;++v)for(unsigned t=0;t<3;++t)
        for(unsigned c=0;c<3;++c)for(unsigned r=0;r<3;++r)
            assert(native_legacy_pipeline_enabled(v,t,c,r)==
                (v==1 && t==1 && (c==1 || r==1)));
    assert(!native_legacy_pipeline_enabled(1,0,0,0));
    assert(native_legacy_single_layer_state(1,0,0));
    assert(native_legacy_single_layer_state(0x80000007U,0x80000006U,0xff000000U));
    // Exhaust the four-layer masks: exactly layer zero may remain active.
    for(uint32_t updated=0;updated<16;updated++)
        for(uint32_t disabled=0;disabled<16;disabled++) {
            int expected=!(disabled & ~updated) && (updated & ~disabled)==1;
            assert(native_legacy_single_layer_state(updated,disabled,0)==expected);
            assert(native_legacy_single_layer_state(updated|0x80000000U,
                disabled|0x80000000U,0xff000000U)==expected);
        }
    assert(!native_legacy_single_layer_state(0x80000001U,0,0xff000000U));
    assert(!native_legacy_single_layer_state(0x80000001U,0x80000000U,0xffff0000U));
    assert(!native_legacy_single_layer_state(1,0,0xff000000U));
    assert(!native_legacy_single_layer_state(0x101,0x100,0));
    assert(!native_legacy_single_layer_state(0x80000001U,0x80000000U,0));
    // Blank swaps: every updated layer disabled over black, nothing enabled.
    assert(native_legacy_blank_state(0x80000007U,0x80000007U,0xff000000U));
    assert(native_legacy_blank_state(0x80000000U,0x80000000U,0xff000000U));
    assert(native_legacy_blank_state(3,3,0));
    assert(!native_legacy_blank_state(0,0,0));
    assert(!native_legacy_blank_state(0x80000007U,0x80000006U,0xff000000U));
    assert(!native_legacy_blank_state(0x80000007U,0x80000007U,0));
    assert(!native_legacy_blank_state(3,3,0xff000000U));
    assert(!native_legacy_blank_state(0x80000007U,0x80000007U,0xffff0000U));
    assert(!native_legacy_blank_state(0x100,0x100,0));
    for(uint32_t updated=0;updated<16;updated++)
        for(uint32_t disabled=0;disabled<16;disabled++)
            assert(!native_legacy_blank_state(updated,disabled,0) || (updated && updated==disabled));
    {
        uint32_t frame[24];memset(frame,0xcc,sizeof(frame));
        assert(native_legacy_fill_pixels(frame,64,16,3,4,0xff000000U));
        for(unsigned row=0;row<4;++row) {
            for(unsigned column=0;column<3;++column)assert(frame[row*4+column]==0xff000000U);
            assert(frame[row*4+3]==0xcccccccc);
        }
        for(unsigned i=16;i<24;++i)assert(frame[i]==0xcccccccc);
        uint32_t before[24];memcpy(before,frame,sizeof(frame));
        assert(!native_legacy_fill_pixels((unsigned char *)frame+1,64,16,3,4,0));
        assert(!native_legacy_fill_pixels(frame,63,16,3,4,0));
        assert(!native_legacy_fill_pixels(frame,64,14,3,4,0));
        assert(!native_legacy_fill_pixels(frame,64,16,0,4,0));
        assert(!memcmp(before,frame,sizeof(frame)));
    }
    {
        unsigned char image[4*4*4];memset(image,0,sizeof(image));uint64_t scan[5];
        assert(native_legacy_frame_scan(image,sizeof(image),16,4,4,scan)&&!scan[0]&&scan[1]==UINT64_MAX&&scan[2]==UINT64_MAX&&!scan[3]&&!scan[4]);
        image[3]=0xff;image[3*16+2*4+3]=0xff; /* alpha alone is black */
        assert(native_legacy_frame_scan(image,sizeof(image),16,4,4,scan)&&!scan[0]);
        image[1*16+2*4+1]=1;image[3*16+0*4]=7;image[2*16+3*4+2]=9;
        assert(native_legacy_frame_scan(image,sizeof(image),16,4,4,scan)&&scan[0]==3&&scan[1]==0&&scan[2]==1&&scan[3]==3&&scan[4]==3);
        assert(!native_legacy_frame_scan(image,sizeof(image)-1,16,4,4,scan)&&!scan[0]);
        assert(!native_legacy_frame_scan(NULL,sizeof(image),16,4,4,scan));
    }
    {
        unsigned char image[4*4*4];uint32_t colors[4];uint64_t counts[4],other=99;
        for(unsigned i=0;i<4*4;++i){image[i*4]=1;image[i*4+1]=2;image[i*4+2]=3;image[i*4+3]=0xff;}
        assert(native_legacy_frame_colors(image,sizeof(image),16,4,4,colors,counts,&other)&&colors[0]==0xff030201U&&counts[0]==16&&!counts[1]&&!other);
        for(unsigned i=0;i<6;++i)image[i*4]=(unsigned char)(10+i); /* 6 distinct values + 10 original */
        assert(native_legacy_frame_colors(image,sizeof(image),16,4,4,colors,counts,&other));
        assert(counts[0]+counts[1]+counts[2]+counts[3]+other==16&&counts[0]==1&&counts[3]==1&&other==2+10);
        assert(!native_legacy_frame_colors(image,sizeof(image)-1,16,4,4,colors,counts,&other)&&!counts[0]&&!other);
        {   // G7f-2c late frame
            int A=1,B=2; struct native_legacy_late l={&A,100,7,100,1000};
            assert(native_legacy_late_step(&l,1,100,99,7,0,0,2000,250000)==NATIVE_LEGACY_LATE_WAIT);        // fence not yet
            assert(native_legacy_late_step(&l,1,100,100,7,0,0,2000,250000)==NATIVE_LEGACY_LATE_PRESENT);    // fence passed
            {struct native_legacy_late w={&A,5,7,5,1000},v={&A,0xfffffffeu,7,0xfffffffeu,1000};   // fence numbers wrap
             assert(native_legacy_late_step(&w,1,5,0xffffffffu,7,0,0,2000,250000)==NATIVE_LEGACY_LATE_WAIT);
             assert(native_legacy_late_step(&v,1,0xfffffffeu,1,7,0,0,2000,250000)==NATIVE_LEGACY_LATE_PRESENT);}
            assert(native_legacy_late_step(&l,0,100,100,7,0,0,2000,250000)==NATIVE_LEGACY_LATE_WAIT);       // no reading: never presented on faith
            assert(native_legacy_late_step(&l,1,100,100,8,0,0,2000,250000)==NATIVE_LEGACY_LATE_DROP);       // a newer frame reached the screen
            assert(native_legacy_late_step(&l,1,100,100,7,1,&B,2000,250000)==NATIVE_LEGACY_LATE_DROP);      // a newer swap is pending
            assert(native_legacy_late_step(&l,1,100,100,7,1,&A,2000,250000)==NATIVE_LEGACY_LATE_LOST);      // the same surface queued again
            assert(native_legacy_late_step(&l,1,100,99,7,0,0,251000,250000)==NATIVE_LEGACY_LATE_LOST);      // window passed
            assert(native_legacy_late_step(&l,1,100,100,7,0,0,251000,250000)==NATIVE_LEGACY_LATE_PRESENT);  // passed fence wins over the window
            assert(native_legacy_late_step(&l,1,101,100,7,0,0,2000,250000)==NATIVE_LEGACY_LATE_DROP);    // new GPU work since the give-up
            assert(native_legacy_late_step(&l,0,101,99,7,0,0,2000,250000)==NATIVE_LEGACY_LATE_WAIT);     // no reading: no verdict on new work
            struct native_legacy_late none={0,0,0,0,0};
            assert(native_legacy_late_step(&none,1,100,100,7,0,0,2000,250000)==NATIVE_LEGACY_LATE_LOST);
        }
        {   // M0 grid: a 6x6 BGRA frame, left third blue (B=0xc0), middle green (G=0x80), right red (R=0x40); bottom band brighter by 0x10
            unsigned char frame[6*6*4];uint32_t rgb[9];
            for(unsigned y=0;y<6;++y)for(unsigned x=0;x<6;++x){unsigned char *p=frame+(y*6+x)*4;unsigned char k=y>=4?0x10:0;
                p[0]=(unsigned char)((x<2?0xc0:0)+k);p[1]=(unsigned char)((x>=2&&x<4?0x80:0)+k);p[2]=(unsigned char)((x>=4?0x40:0)+k);p[3]=0xff;}
            assert(native_legacy_frame_grid(frame,sizeof frame,24,6,6,1,rgb));
            assert(rgb[0]==0x0000c0U&&rgb[1]==0x008000U&&rgb[2]==0x400000U);          // channel order: R from byte 2, B from byte 0
            assert(rgb[6]==0x1010d0U&&rgb[7]==0x109010U&&rgb[8]==0x501010U);          // bottom band: cells by row
            assert(native_legacy_frame_grid(frame,sizeof frame,24,6,6,2,rgb)&&rgb[0]==0x0000c0U&&rgb[8]==0x501010U);   // sampled
            assert(!native_legacy_frame_grid(frame,sizeof frame-1,24,6,6,1,rgb)&&!rgb[0]);   // bounds
            assert(!native_legacy_frame_grid(frame,sizeof frame,24,6,6,0,rgb));               // step 0
        }
    }
    assert(native_legacy_surface_bounds(800,600,3328,1998848,1998848));
    assert(native_legacy_surface_bounds(800,600,3200,1920000,1920000));
    assert(!native_legacy_surface_bounds(800,600,3199,1920000,1920000));
    assert(!native_legacy_surface_bounds(800,600,3328,1996799,1998848));
    assert(!native_legacy_surface_bounds(800,600,3328,1998848,1998847));
    assert(!native_legacy_surface_bounds(800,600,UINT64_MAX,UINT64_MAX,UINT64_MAX));
    assert(!native_legacy_surface_bounds(0,600,3328,1998848,1998848));
    for(unsigned offset=0;offset<8;++offset) {
        unsigned char storage[80]; uint32_t target[20];
        for(unsigned i=0;i<sizeof(storage);++i)storage[i]=(unsigned char)(i+1);
        memset(target,0xcc,sizeof(target));
        assert(native_legacy_copy_pixels(target,60,20,storage+offset,51,17,3,3));
        const unsigned char *result=(const unsigned char *)target;
        for(unsigned row=0;row<3;++row) {
            assert(!memcmp(result+row*20,storage+offset+row*17,12));
            for(unsigned i=12;i<20;++i)assert(result[row*20+i]==0xcc);
        }
        for(unsigned i=60;i<sizeof(target);++i)assert(result[i]==0xcc);
        uint32_t before[20];memcpy(before,target,sizeof(target));
        assert(!native_legacy_copy_pixels((unsigned char *)target+1,60,20,storage,51,17,3,3));
        assert(!native_legacy_copy_pixels(target,63,21,storage,51,17,3,3));
        assert(!native_legacy_copy_pixels(target,60,20,storage,50,17,3,3));
        assert(!native_legacy_copy_pixels(target,59,20,storage,51,17,3,3));
        assert(!native_legacy_copy_pixels(target,60,20,(const void *)(UINTPTR_MAX-16),51,17,3,3));
        assert(!memcmp(before,target,sizeof(target)));
    }
    {   // G7f-1h: the CPU copy waits for the swap's GPU fence
        struct native_legacy_fence_state s;memset(&s,0,sizeof s);
        int a=0,b=0,c=0;uint64_t w=0;
        // no reading at the first poll: copy at once, nothing kept
        assert(native_legacy_fence_step(&s,&a,0,0,0,100,500000,&w)==NATIVE_LEGACY_FENCE_UNKNOWN && !s.request && w==0);
        // nothing outstanding: ready at the first poll
        assert(native_legacy_fence_step(&s,&a,1,7,7,100,500000,&w)==NATIVE_LEGACY_FENCE_READY && !s.request && w==0);
        // outstanding: poll until the target (the newest fence at the first poll) retires; later submissions are not waited for
        assert(native_legacy_fence_step(&s,&a,1,10,8,1000,500000,&w)==NATIVE_LEGACY_FENCE_POLL && s.target==10);
        assert(native_legacy_fence_step(&s,&a,1,12,9,1200,500000,&w)==NATIVE_LEGACY_FENCE_POLL && s.target==10 && w==200);
        assert(native_legacy_fence_step(&s,&a,0,0,0,1400,500000,&w)==NATIVE_LEGACY_FENCE_POLL);   // a busy lock is not completion
        assert(native_legacy_fence_step(&s,&a,1,12,10,1600,500000,&w)==NATIVE_LEGACY_FENCE_READY && w==600 && !s.request);
        // wrap-around of the 32-bit fence numbers
        assert(native_legacy_fence_step(&s,&b,1,2,0xfffffffeU,0,500000,&w)==NATIVE_LEGACY_FENCE_POLL);
        assert(native_legacy_fence_step(&s,&b,1,3,2,10,500000,&w)==NATIVE_LEGACY_FENCE_READY);
        // a hung GPU: give up at the bound, then copy at once while the word stays put; waiting resumes once it moves
        assert(native_legacy_fence_step(&s,&c,1,20,15,0,500000,&w)==NATIVE_LEGACY_FENCE_POLL);
        assert(native_legacy_fence_step(&s,&c,1,20,15,499999,500000,&w)==NATIVE_LEGACY_FENCE_POLL);
        assert(native_legacy_fence_step(&s,&c,1,20,15,500000,500000,&w)==NATIVE_LEGACY_FENCE_GAVE_UP && s.stalled && s.stalled_at==15 && !s.request);
        assert(native_legacy_fence_step(&s,&a,1,21,15,600000,500000,&w)==NATIVE_LEGACY_FENCE_STALLED && !s.request);
        assert(native_legacy_fence_step(&s,&b,1,21,15,700000,500000,&w)==NATIVE_LEGACY_FENCE_STALLED);
        assert(native_legacy_fence_step(&s,&a,1,22,16,800000,500000,&w)==NATIVE_LEGACY_FENCE_POLL && !s.stalled && s.target==22);
        assert(native_legacy_fence_step(&s,&a,1,22,22,800300,500000,&w)==NATIVE_LEGACY_FENCE_READY && w==300);
        // unknown at the bound after a known first poll: still a give-up, remembering the last known word
        assert(native_legacy_fence_step(&s,&b,1,30,25,0,1000,&w)==NATIVE_LEGACY_FENCE_POLL);
        assert(native_legacy_fence_step(&s,&b,0,0,0,1000,1000,&w)==NATIVE_LEGACY_FENCE_GAVE_UP && s.stalled_at==25);
        // a new request replaces an abandoned one (the family cancelled it)
        assert(native_legacy_fence_step(&s,&a,1,40,39,5000,1000,&w)==NATIVE_LEGACY_FENCE_POLL && !s.stalled);
        assert(native_legacy_fence_step(&s,&b,1,41,40,5100,1000,&w)==NATIVE_LEGACY_FENCE_POLL && s.target==41 && w==0);
    }
    {   // G7f-2c-2: a standing word is a hang only after hang_us
        struct native_legacy_fence_state s;memset(&s,0,sizeof s);s.hang_us=1000000;
        int a,b;uint64_t w;
        assert(native_legacy_fence_step(&s,&a,1,20,15,0,50000,&w)==NATIVE_LEGACY_FENCE_POLL);
        assert(native_legacy_fence_step(&s,&a,1,20,15,50000,50000,&w)==NATIVE_LEGACY_FENCE_GAVE_UP && s.stalled && s.stalled_since_us==50000);
        // word still 15: not yet a hang, waits the bound again (skip), the standing time is kept
        assert(native_legacy_fence_step(&s,&b,1,21,15,60000,50000,&w)==NATIVE_LEGACY_FENCE_POLL && s.target==21 && s.stalled);
        assert(native_legacy_fence_step(&s,&b,1,21,15,110000,50000,&w)==NATIVE_LEGACY_FENCE_GAVE_UP && s.stalled_since_us==50000);
        // 1 s after the first standing give-up: a hang, copy at once
        assert(native_legacy_fence_step(&s,&a,1,22,15,1050000,50000,&w)==NATIVE_LEGACY_FENCE_STALLED);
        // the word moves: normal again, and a later standing give-up restarts the clock
        assert(native_legacy_fence_step(&s,&b,1,23,16,1060000,50000,&w)==NATIVE_LEGACY_FENCE_POLL && !s.stalled);
        assert(native_legacy_fence_step(&s,&b,1,23,16,1110000,50000,&w)==NATIVE_LEGACY_FENCE_GAVE_UP && s.stalled_since_us==1110000);
        assert(native_legacy_fence_step(&s,&a,1,24,16,1200000,50000,&w)==NATIVE_LEGACY_FENCE_POLL);
        // a target that retires while standing-but-not-hung is READY
        assert(native_legacy_fence_step(&s,&a,1,24,24,1200500,50000,&w)==NATIVE_LEGACY_FENCE_READY);
    }
    {   // G7f-2c-2 latency histogram
        struct native_legacy_lat l;memset(&l,0,sizeof l);
        native_legacy_lat_add(&l,10,10,7,0);          // depth 3
        native_legacy_lat_add(&l,10,10,7,5000);       // same work: depth counted, tracked once
        native_legacy_lat_add(&l,11,11,8,10000);
        assert(l.n==2 && l.depth[3]==3);
        native_legacy_lat_resolve(&l,9,20000); assert(l.n==2);
        native_legacy_lat_resolve(&l,10,40000); assert(l.n==1 && l.hist[2]==1 && l.max_ms==40);   // 40 ms: <50
        native_legacy_lat_resolve(&l,11,1510000); assert(l.n==0 && l.hist[7]==1 && l.max_ms==1500);
        native_legacy_lat_add(&l,12,12,12,2000000); assert(l.n==0 && l.hist[0]==1 && l.depth[0]==1);  // already done: 0 ms
        native_legacy_lat_add(&l,0xffffffffu,0xffffffffu,0xfffffff0u,0); assert(l.depth[5]==1);
        native_legacy_lat_resolve(&l,2,16000); assert(l.n==0 && l.hist[1]==1);   // wrap; 16 ms: <33
        for (uint32_t i=0;i<9;++i) native_legacy_lat_add(&l,100+i,100+i,0,0);
        assert(l.n==8 && l.overflow==1);
        uint32_t e[8]={0,1,1,0,0,0,0,1}; e[0]=1; for(int i=0;i<8;++i) assert(l.hist[i]==e[i]);
    }
    {   // G7f-1i: retire the pending head, alone or with the next swap queued behind it (BSD TAILQ at +link)
        enum {L=2960};
        static unsigned char q[24],a[L+16],b[L+16],c[L+16];
        #define PUT(p,v) do{const void *x_=(v);memcpy((p),&x_,8);}while(0)
        #define GET(p) ({const void *x_;memcpy(&x_,(p),8);x_;})
        // one entry: as the original single-entry path
        memset(q,0,24);memset(a,0,sizeof a);
        PUT(q+8,a);PUT(q+16,a+L);PUT(a+L,0);PUT(a+L+8,q+8);
        assert(native_legacy_take_head(q,a,L)==1);
        assert(GET(q)==a && GET(q+8)==0 && GET(q+16)==q+8 && GET(a+L)==0 && GET(a+L+8)==q+8);
        // busy (current set): refused, nothing written
        unsigned char before[24];memcpy(before,q,24);
        assert(native_legacy_take_head(q,a,L)==0 && !memcmp(before,q,24));
        // two entries (G7f-1h boot 1: W55 queued during W54's wait): the follower becomes the head
        memset(q,0,24);memset(a,0,sizeof a);memset(b,0,sizeof b);
        PUT(q+8,a);PUT(a+L,b);PUT(a+L+8,q+8);PUT(b+L,0);PUT(b+L+8,a+L);PUT(q+16,b+L);
        assert(native_legacy_take_head(q,a,L)==2);
        assert(GET(q)==a && GET(q+8)==b && GET(q+16)==b+L && GET(b+L+8)==q+8 && GET(b+L)==0);
        assert(GET(a+L)==0 && GET(a+L+8)==q+8);
        // after completion (current cleared) the follower retires alone
        PUT(q,0);
        assert(native_legacy_take_head(q,b,L)==1 && GET(q)==b && GET(q+8)==0 && GET(q+16)==q+8);
        // three entries: the tail stays on the last one
        memset(q,0,24);memset(a,0,sizeof a);memset(b,0,sizeof b);memset(c,0,sizeof c);
        PUT(q+8,a);PUT(a+L,b);PUT(a+L+8,q+8);PUT(b+L,c);PUT(b+L+8,a+L);PUT(c+L,0);PUT(c+L+8,b+L);PUT(q+16,c+L);
        assert(native_legacy_take_head(q,a,L)==2 && GET(q+8)==b && GET(b+L+8)==q+8 && GET(q+16)==c+L && GET(b+L)==c);
        // refusals leave everything untouched: not the head, a follower whose back link is wrong, a tail on the head with a follower,
        // a head whose back link is not the head field, a lone head whose tail is elsewhere, no request
        unsigned char sa[L+16],sb[L+16];
        memset(q,0,24);memset(a,0,sizeof a);memset(b,0,sizeof b);
        PUT(q+8,a);PUT(a+L,b);PUT(a+L+8,q+8);PUT(b+L,0);PUT(b+L+8,a+L);PUT(q+16,b+L);
        memcpy(before,q,24);memcpy(sa,a,sizeof a);memcpy(sb,b,sizeof b);
        assert(native_legacy_take_head(q,b,L)==0);
        PUT(b+L+8,q+8);memcpy(sb,b,sizeof b);
        assert(native_legacy_take_head(q,a,L)==0);
        PUT(b+L+8,a+L);PUT(q+16,a+L);memcpy(before,q,24);memcpy(sb,b,sizeof b);
        assert(native_legacy_take_head(q,a,L)==0);
        assert(!memcmp(before,q,24) && !memcmp(sa,a,sizeof a) && !memcmp(sb,b,sizeof b));
        PUT(q+16,b+L);PUT(a+L+8,b);memcpy(before,q,24);memcpy(sa,a,sizeof a);
        assert(native_legacy_take_head(q,a,L)==0 && !memcmp(before,q,24) && !memcmp(sa,a,sizeof a));
        memset(q,0,24);memset(a,0,sizeof a);
        PUT(q+8,a);PUT(q+16,b+L);PUT(a+L,0);PUT(a+L+8,q+8);memcpy(before,q,24);
        assert(native_legacy_take_head(q,a,L)==0 && !memcmp(before,q,24));
        assert(native_legacy_take_head(q,0,L)==0 && !memcmp(before,q,24));
        {   // G8b-1: which check refused (native_legacy_take_head_why), each case once; 0 when taken
            int why=-1;
            assert(native_legacy_take_head_why(q,0,L,&why)==0 && why==1);                                      // no request
            assert(native_legacy_take_head_why(q,a,L,&why)==0 && why==5);                                      // alone, tail elsewhere
            memset(q,0,24);memset(a,0,sizeof a);memset(b,0,sizeof b);
            PUT(q+8,a);PUT(a+L,b);PUT(a+L+8,q+8);PUT(b+L,0);PUT(b+L+8,a+L);PUT(q+16,b+L);
            assert(native_legacy_take_head_why(q,b,L,&why)==0 && why==3);                                      // not the head
            PUT(b+L+8,q+8);
            assert(native_legacy_take_head_why(q,a,L,&why)==0 && why==6);                                      // follower's back link
            PUT(b+L+8,a+L);PUT(q+16,a+L);
            assert(native_legacy_take_head_why(q,a,L,&why)==0 && why==7);                                      // tail still on the head
            PUT(q+16,b+L);PUT(a+L+8,b);
            assert(native_legacy_take_head_why(q,a,L,&why)==0 && why==4);                                      // head's back link
            PUT(a+L+8,q+8);
            assert(native_legacy_take_head_why(q,a,L,&why)==2 && why==0);                                      // taken (follower promoted)
            assert(native_legacy_take_head_why(q,b,L,&why)==0 && why==2);                                      // a current request is set
        }
        #undef PUT
        #undef GET
    }
    return 0;
}
