// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// Keep accepted requests until explicit removal; never evict an in-flight one.
static inline int native_legacy_track_request(const void **entries, unsigned count,
    const void *request) {
    if (!request) return 0;
    for (unsigned i=0;i<count;++i) if (entries[i]==request) return 1;
    for (unsigned i=0;i<count;++i) if (!entries[i]) {entries[i]=request;return 1;}
    return 0;
}
// Validation must not enqueue work when the selected backend cannot present
// and retire it. GPU producer synchronization remains a separate contract.
static inline int native_legacy_pipeline_enabled(unsigned validate,
    unsigned transfer, unsigned cpuPresent, unsigned retire) {
    return validate == 1 && transfer == 1 && (cpuPresent == 1 || retire == 1);
}
// Original SwapSetLayer sets the update bit and clears the disable bit for
// a nonnull surface; a null surface sets both. SwapSetBackgroundColor sets
// bit 31 in both masks and writes opaque RGB. These are masks, not counts.
// This backend only copies one complete premultiplied BGRA layer over black.
// Other layers, unknown bits and nonblack backgrounds require composition.
static inline int native_legacy_single_layer_state(uint32_t updated,
    uint32_t disabled, uint32_t background) {
    const uint32_t known = 0x8000000fU;
    if (((updated | disabled) & ~known) || (disabled & ~updated) ||
        (updated & ~disabled) != 1U) return 0;
    if (updated & 0x80000000U)
        return (disabled & 0x80000000U) && background == 0xff000000U;
    return background == 0;
}

// A swap that disables every updated layer over the black background asks the
// display to show nothing. It carries no surface; presenting it is a solid fill,
// not composition. Bit 31 is the background pseudo-layer, as above.
static inline int native_legacy_blank_state(uint32_t updated,
    uint32_t disabled, uint32_t background) {
    const uint32_t known = 0x8000000fU;
    if (((updated | disabled) & ~known) || !updated || updated != disabled) return 0;
    if (updated & 0x80000000U) return background == 0xff000000U;
    return background == 0;
}

// IOSurface rows and allocation have independent alignment. Copy visible
// pixels only, after bounding every row in the real memory descriptor.
static inline int native_legacy_surface_bounds(uint32_t width,uint32_t height,
    uint64_t stride,uint64_t allocation,uint64_t descriptorBytes) {
    if (!width || !height || width>16384 || height>16384 ||
        stride<(uint64_t)width*4 || stride>UINT64_MAX/height) return 0;
    return allocation>=stride*height && descriptorBytes>=allocation;
}

// The GOP destination is device memory: use aligned scalar pixel stores,
// never a general memcpy that may issue unaligned or wider device accesses.
// The source is normal mapped IOSurface memory and may have padded rows.
static inline int native_legacy_copy_layout(volatile void *destination,
    uint64_t destinationBytes, uint64_t destinationStride, const void *source,
    uint64_t sourceBytes, uint64_t sourceStride, uint32_t width, uint32_t height) {
    uintptr_t dst=(uintptr_t)destination, src=(uintptr_t)source;
    if (!dst || !src || (dst&3) || (destinationStride&3) ||
        !native_legacy_surface_bounds(width,height,destinationStride,destinationBytes,destinationBytes) ||
        !native_legacy_surface_bounds(width,height,sourceStride,sourceBytes,sourceBytes) ||
        destinationBytes>UINTPTR_MAX || sourceBytes>UINTPTR_MAX ||
        dst>UINTPTR_MAX-destinationBytes || src>UINTPTR_MAX-sourceBytes) return 0;
    return 1;
}
static inline int native_legacy_fill_pixels(volatile void *destination,
    uint64_t destinationBytes, uint64_t destinationStride,
    uint32_t width, uint32_t height, uint32_t value) {
    uintptr_t dst=(uintptr_t)destination;
    if (!dst || (dst&3) || (destinationStride&3) ||
        !native_legacy_surface_bounds(width,height,destinationStride,destinationBytes,destinationBytes) ||
        destinationBytes>UINTPTR_MAX || dst>UINTPTR_MAX-destinationBytes) return 0;
    for (uint32_t row=0;row<height;++row) {
        volatile uint32_t *out=(volatile uint32_t *)(dst+row*destinationStride);
        for (uint32_t column=0;column<width;++column)out[column]=value;
    }
    return 1;
}
// Observation only: count pixels whose color channels are not all zero and their bounding box, so
// hardware photographs can tell an empty compositor frame from a display-path loss. out = count, minx,
// miny, maxx, maxy (min fields are UINT64_MAX and max fields 0 when every pixel is black).
static inline int native_legacy_frame_scan(const void *source, uint64_t sourceBytes,
    uint64_t sourceStride, uint32_t width, uint32_t height, uint64_t out[5]) {
    out[0]=0;out[1]=UINT64_MAX;out[2]=UINT64_MAX;out[3]=0;out[4]=0;
    uintptr_t src=(uintptr_t)source;
    if (!src || !native_legacy_surface_bounds(width,height,sourceStride,sourceBytes,sourceBytes) ||
        sourceBytes>UINTPTR_MAX || src>UINTPTR_MAX-sourceBytes) return 0;
    for (uint32_t row=0;row<height;++row) {
        const unsigned char *in=(const unsigned char *)(src+row*sourceStride);
        for (uint32_t column=0;column<width;++column) {
            const unsigned char *pixel=in+(uint64_t)column*4;
            if (pixel[0]|pixel[1]|pixel[2]) {
                ++out[0];
                if (column<out[1]) out[1]=column;
                if (row<out[2]) out[2]=row;
                if (column>out[3]) out[3]=column;
                if (row>out[4]) out[4]=row;
            }
        }
    }
    return 1;
}
// Observation only: first-fit table of the first four distinct pixel values (with alpha) and their
// counts; every further distinct value is counted in *other.
static inline int native_legacy_frame_colors(const void *source, uint64_t sourceBytes,
    uint64_t sourceStride, uint32_t width, uint32_t height,
    uint32_t colors[4], uint64_t counts[4], uint64_t *other) {
    for (unsigned i=0;i<4;++i){colors[i]=0;counts[i]=0;}
    *other=0;
    uintptr_t src=(uintptr_t)source;
    if (!src || !native_legacy_surface_bounds(width,height,sourceStride,sourceBytes,sourceBytes) ||
        sourceBytes>UINTPTR_MAX || src>UINTPTR_MAX-sourceBytes) return 0;
    unsigned used=0;
    for (uint32_t row=0;row<height;++row) {
        const unsigned char *in=(const unsigned char *)(src+row*sourceStride);
        for (uint32_t column=0;column<width;++column) {
            const unsigned char *pixel=in+(uint64_t)column*4;
            uint32_t value=(uint32_t)pixel[0] | ((uint32_t)pixel[1]<<8) | ((uint32_t)pixel[2]<<16) | ((uint32_t)pixel[3]<<24);
            unsigned i=0;
            while (i<used && colors[i]!=value) ++i;
            if (i<used) ++counts[i];
            else if (used<4) {colors[used]=value;counts[used]=1;++used;}
            else ++*other;
        }
    }
    return 1;
}
// M0 (PLAN-gpu-G7f.md section 37), observation only: the average colour of each cell of a 3x3 grid over the frame, from every step-th
// pixel of every step-th row (BGRA8888 little-endian). rgb[cell] = 0xRRGGBB, cells row-major from the top left. 0 if the frame or step is invalid.
static inline int native_legacy_frame_grid(const void *source, uint64_t sourceBytes,
    uint64_t sourceStride, uint32_t width, uint32_t height, uint32_t step, uint32_t rgb[9]) {
    for (unsigned i=0;i<9;++i) rgb[i]=0;
    uintptr_t src=(uintptr_t)source;
    if (!src || !step || width<3 || height<3 || !native_legacy_surface_bounds(width,height,sourceStride,sourceBytes,sourceBytes) ||
        sourceBytes>UINTPTR_MAX || src>UINTPTR_MAX-sourceBytes) return 0;
    uint64_t sum[9][3]={{0}},count[9]={0};
    for (uint32_t row=0;row<height;row+=step) {
        const unsigned char *in=(const unsigned char *)(src+row*sourceStride);
        const unsigned band=(unsigned)((uint64_t)row*3/height);
        for (uint32_t column=0;column<width;column+=step) {
            const unsigned char *pixel=in+(uint64_t)column*4;
            const unsigned cell=band*3+(unsigned)((uint64_t)column*3/width);
            sum[cell][0]+=pixel[2];sum[cell][1]+=pixel[1];sum[cell][2]+=pixel[0];++count[cell];
        }
    }
    for (unsigned i=0;i<9;++i) {
        if (!count[i]) continue;
        rgb[i]=(uint32_t)(sum[i][0]/count[i])<<16 | (uint32_t)(sum[i][1]/count[i])<<8 | (uint32_t)(sum[i][2]/count[i]);
    }
    return 1;
}
// W5 boot 2 (PLAN-wifi.md 48, the "123" probe), observation only: a coarse brightness map of rows [top, top + rows) of a BGRA8888 frame,
// full width, as `lines` text lines of `cols` characters (out holds lines * (cols + 1) bytes, each line NUL-terminated). A cell's
// character is its mean luma ((2R + 5G + B) / 8, every 4th pixel of every 4th row) on the ramp " .:-=+*#%@" (dark to bright).
static inline int native_legacy_luma_map(const void *source, uint64_t sourceBytes, uint64_t sourceStride, uint32_t width, uint32_t height,
    uint32_t top, uint32_t rows, uint32_t cols, uint32_t lines, char *out) {
    static const char ramp[]=" .:-=+*#%@";
    uintptr_t src=(uintptr_t)source;
    if (!src || !out || !cols || !lines || cols>256 || lines>64 || width<cols || !rows || top>height || rows>height-top || rows<lines ||
        !native_legacy_surface_bounds(width,height,sourceStride,sourceBytes,sourceBytes) || src>UINTPTR_MAX-sourceBytes) return 0;
    for (uint32_t line=0;line<lines;++line) {
        const uint32_t r0=top+(uint32_t)((uint64_t)rows*line/lines), r1=top+(uint32_t)((uint64_t)rows*(line+1)/lines);
        for (uint32_t col=0;col<cols;++col) {
            const uint32_t c0=(uint32_t)((uint64_t)width*col/cols), c1=(uint32_t)((uint64_t)width*(col+1)/cols);
            uint64_t sum=0,count=0;
            for (uint32_t row=r0;row<r1;row+=4) {
                const unsigned char *in=(const unsigned char *)(src+row*sourceStride);
                for (uint32_t column=c0;column<c1;column+=4) {
                    const unsigned char *pixel=in+(uint64_t)column*4;
                    sum+=(2u*pixel[2]+5u*pixel[1]+pixel[0])/8u;++count;
                }
            }
            out[line*(cols+1)+col]=ramp[count?(unsigned)(sum/count)*10u/256u:0];
        }
        out[line*(cols+1)+cols]=0;
    }
    return 1;
}
static inline int native_legacy_copy_pixels(volatile void *destination,
    uint64_t destinationBytes, uint64_t destinationStride, const void *source,
    uint64_t sourceBytes, uint64_t sourceStride, uint32_t width, uint32_t height) {
    if (!native_legacy_copy_layout(destination,destinationBytes,destinationStride,
        source,sourceBytes,sourceStride,width,height)) return 0;
    uintptr_t dst=(uintptr_t)destination, src=(uintptr_t)source;
    // Source and destination are both BGRA8888 little-endian words, so the pixels move unchanged. Use aligned 64-bit
    // device stores (four per iteration) instead of byte-wise pixel assembly: the stores into device memory dominate.
    // The destination base and stride are 8-byte aligned in practice (checked here); otherwise 32-bit stores remain.
    int wide=!(dst&7) && !(destinationStride&7);
    for (uint32_t row=0;row<height;++row) {
        volatile uint32_t *out=(volatile uint32_t *)(dst+row*destinationStride);
        const unsigned char *in=(const unsigned char *)(src+row*sourceStride);
        uint32_t column=0;
        if (wide) {
            volatile uint64_t *out64=(volatile uint64_t *)out;
            for (;column+8<=width;column+=8) {
                uint64_t a,b,c,d;
                __builtin_memcpy(&a,in+(uint64_t)column*4,8);__builtin_memcpy(&b,in+(uint64_t)column*4+8,8);
                __builtin_memcpy(&c,in+(uint64_t)column*4+16,8);__builtin_memcpy(&d,in+(uint64_t)column*4+24,8);
                out64[column/2]=a;out64[column/2+1]=b;out64[column/2+2]=c;out64[column/2+3]=d;
            }
        }
        for (;column<width;++column) {
            uint32_t value;
            __builtin_memcpy(&value,in+(uint64_t)column*4,4);
            out[column]=value;
        }
    }
    return 1;
}

// Differential copy for the slow scanout memory: only 64-byte blocks that differ from the previous frame (kept in an ordinary
// cached shadow buffer, rows packed at width*4) are stored to the device mapping. The shadow must start from a full copy
// (valid=0 copies everything). Returns the number of bytes stored, or UINT64_MAX when the geometry needs the plain copy.
static inline uint64_t native_legacy_copy_diff(volatile void *destination,
    uint64_t destinationBytes, uint64_t destinationStride, const void *source,
    uint64_t sourceBytes, uint64_t sourceStride, uint32_t width, uint32_t height,
    void *shadow, int valid) {
    if (!native_legacy_copy_layout(destination,destinationBytes,destinationStride,
        source,sourceBytes,sourceStride,width,height)) return UINT64_MAX;
    uintptr_t dst=(uintptr_t)destination, src=(uintptr_t)source;
    if (!shadow || ((uintptr_t)shadow&7) || (dst&7) || (destinationStride&7) || (width&1)) return UINT64_MAX;
    uint64_t stored=0;
    const uint32_t words=width/2;
    for (uint32_t row=0;row<height;++row) {
        volatile uint64_t *out=(volatile uint64_t *)(dst+row*destinationStride);
        const unsigned char *in=(const unsigned char *)(src+row*sourceStride);
        uint64_t *old=(uint64_t *)((unsigned char *)shadow+(uint64_t)row*width*4);
        uint32_t w=0;
        for (;w+8<=words;w+=8) {
            uint64_t v[8];
            __builtin_memcpy(v,in+(uint64_t)w*8,64);
            if (valid && !((v[0]^old[w])|(v[1]^old[w+1])|(v[2]^old[w+2])|(v[3]^old[w+3])|
                           (v[4]^old[w+4])|(v[5]^old[w+5])|(v[6]^old[w+6])|(v[7]^old[w+7]))) continue;
            for (unsigned i=0;i<8;++i){out[w+i]=v[i];old[w+i]=v[i];}
            stored+=64;
        }
        for (;w<words;++w) {
            uint64_t v;
            __builtin_memcpy(&v,in+(uint64_t)w*8,8);
            if (valid && v==old[w]) continue;
            out[w]=v;old[w]=v;stored+=8;
        }
    }
    return stored;
}
// G7f-1h (PLAN-gpu-G7f.md section 32): the CPU copy waits for the swap's GPU fence. The compositor submits a swap when its command buffer
// is scheduled, not when the GPU finished it (G7f-1g: 1164 of 1168 copies began with work still on the GPU, 1070 still there when the copy
// ended). At the first poll of a swap the newest fence handed out is its target; the copy starts once the CP's fence word reaches it.
// One step per poll; the caller polls again (200 us timer) on NATIVE_LEGACY_FENCE_POLL and copies on every other result:
//   READY    the target retired (or nothing was outstanding);
//   UNKNOWN  no reading at the first poll (no GPU driver, not published, poisoned): the CPU-only behaviour, copy at once;
//   GAVE_UP  bound_us passed without the target retiring: copy anyway, and remember the fence word;
//   STALLED  the word has not moved since the last give-up (a hung GPU): copy at once instead of waiting the bound for every frame.
// A reading that turns unknown after the first poll keeps polling up to the bound (a busy lock is not completion).
// G7f-2c-2 (sections 43-44): hang_us > 0 returns STALLED only once the word has not moved for hang_us since the give-up that first saw it
// standing (a slow GPU with a deep backlog otherwise looked hung after every give-up: 243 half-drawn copies in G7f-2c); before that the
// swap waits the bound like any other. hang_us 0: STALLED at once (G7f-1h).
enum {NATIVE_LEGACY_FENCE_READY=0,NATIVE_LEGACY_FENCE_UNKNOWN=1,NATIVE_LEGACY_FENCE_GAVE_UP=2,NATIVE_LEGACY_FENCE_STALLED=3,NATIVE_LEGACY_FENCE_POLL=4};
struct native_legacy_fence_state {
    const void *request;   // the swap being waited for; null between swaps
    uint64_t since_us;     // its first poll
    uint32_t target,last_retired,stalled_at;
    uint8_t captured,stalled,seen;
    uint64_t hang_us;      // G7f-2c-2: see above (0: G7f-1h behaviour)
    uint64_t stalled_since_us;
};
static inline int native_legacy_fence_step(struct native_legacy_fence_state *s, const void *request, int known,
    uint32_t submitted, uint32_t retired, uint64_t now_us, uint64_t bound_us, uint64_t *waited_us) {
    if (s->request != request) {s->request=request;s->captured=0;s->since_us=now_us;}
    *waited_us=now_us-s->since_us;
    if (known) {s->last_retired=retired;s->seen=1;}
    if (!s->captured) {
        if (!known) {s->request=0;return NATIVE_LEGACY_FENCE_UNKNOWN;}
        if (s->stalled && retired == s->stalled_at && now_us - s->stalled_since_us >= s->hang_us) {s->request=0;return NATIVE_LEGACY_FENCE_STALLED;}
        if (s->stalled && retired == s->stalled_at) {s->target=submitted;s->captured=1;goto captured;}   // standing, not yet a hang: keep stalled
        s->stalled=0;s->target=submitted;s->captured=1;
    }
captured:
    if (known && (int32_t)(retired-s->target) >= 0) {s->request=0;return NATIVE_LEGACY_FENCE_READY;}
    if (*waited_us >= bound_us) {
        if (!(s->stalled && s->stalled_at == s->last_retired)) s->stalled_since_us=now_us;
        s->request=0;s->stalled=s->seen;s->stalled_at=s->last_retired;
        return NATIVE_LEGACY_FENCE_GAVE_UP;
    }
    return NATIVE_LEGACY_FENCE_POLL;
}
// G7f-2c (PLAN-gpu-G7f.md sections 41-42): a swap whose GPU work missed the bound is not copied (the scanout keeps the last completed
// frame) but is retired as before, so the client never blocks. If no newer swap was queued behind it, its surface and fence target are kept as
// the late frame, and each fence tick decides what happens to it:
//   PRESENT  its fence passed, no frame reached the screen since, and no swap is pending: copy it now (an animation's last frame is not lost);
//   DROP     a newer frame reached the screen, a newer swap is pending (that one is presented instead), or the GPU took new work since the
//            give-up (after retirement the client may be drawing into this very surface; the newer work's swap follows);
//   LOST     the client queued the same surface again (it may be drawing into it), or window_us passed (it may be reused unseen);
//   WAIT     poll again.
enum {NATIVE_LEGACY_LATE_WAIT=0,NATIVE_LEGACY_LATE_PRESENT=1,NATIVE_LEGACY_LATE_DROP=2,NATIVE_LEGACY_LATE_LOST=3};
struct native_legacy_late {
    const void *surface;   // null: no late frame
    uint32_t target;       // the swap's fence target (native_legacy_fence_state.target at the give-up)
    uint32_t copies_at;    // frames on screen when it was skipped
    uint32_t submitted_at; // the newest fence handed out at the give-up
    uint64_t since_us;     // the give-up
};
static inline int native_legacy_late_step(const struct native_legacy_late *l, int known, uint32_t submitted, uint32_t retired, uint32_t copies_now,
    int pending, const void *pending_surface, uint64_t now_us, uint64_t window_us) {
    if (!l->surface) return NATIVE_LEGACY_LATE_LOST;
    if (copies_now != l->copies_at) return NATIVE_LEGACY_LATE_DROP;
    if (pending && pending_surface == l->surface) return NATIVE_LEGACY_LATE_LOST;
    if (pending) return NATIVE_LEGACY_LATE_DROP;
    if (known && submitted != l->submitted_at) return NATIVE_LEGACY_LATE_DROP;
    if (known && (int32_t)(retired - l->target) >= 0) return NATIVE_LEGACY_LATE_PRESENT;
    if (now_us - l->since_us >= window_us) return NATIVE_LEGACY_LATE_LOST;
    return NATIVE_LEGACY_LATE_WAIT;
}
// G7f-2c-2 (sections 43-44): where the frame time goes. Each swap's fence target is tracked from its first poll until the fence word passes
// it (seen at the next poll or late tick, so a value is an upper bound by at most one poll); the latency lands in hist (ms: <16 <33 <50
// <100 <200 <500 <1000 >=1000) and the backlog at the first poll (submitted - retired) in depth (0 1 2 3 4 5+).
struct native_legacy_lat {
    uint32_t target[8]; uint64_t since_us[8]; uint32_t n;
    uint32_t hist[8], max_ms, depth[6], overflow;
};
static inline void native_legacy_lat_resolve(struct native_legacy_lat *l, uint32_t retired, uint64_t now_us) {
    static const uint32_t edge[7]={16,33,50,100,200,500,1000};
    uint32_t k=0;
    for (uint32_t i=0;i<l->n;++i) {
        if ((int32_t)(retired-l->target[i]) >= 0) {
            const uint64_t ms=(now_us-l->since_us[i])/1000; uint32_t b=0;
            while (b<7 && ms>=edge[b]) ++b;
            l->hist[b]++; if (ms>l->max_ms) l->max_ms=(uint32_t)(ms>0xffffffffu?0xffffffffu:ms);
        } else {l->target[k]=l->target[i];l->since_us[k]=l->since_us[i];++k;}
    }
    l->n=k;
}
static inline void native_legacy_lat_add(struct native_legacy_lat *l, uint32_t target, uint32_t submitted, uint32_t retired, uint64_t now_us) {
    const uint32_t d=submitted-retired; l->depth[d>5?5:d]++;
    for (uint32_t i=0;i<l->n;++i) if (l->target[i]==target) return;   // the same GPU work (no new submission): tracked once
    if (l->n>=8) {l->overflow++;return;}
    l->target[l->n]=target;l->since_us[l->n]=now_us;l->n++;
    native_legacy_lat_resolve(l,retired,now_us);
}
// G7f-1i (PLAN-gpu-G7f.md section 33): retire the pending head even when the client already queued the next swap behind it. G7f-1h boot 1:
// W55 was queued while W54 sat in the copy's fence wait; the single-entry check refused W54's retirement, transferred stayed set, nothing
// kicked the queue again, and every later swap waited forever (no frame after t=95 s, touch delivered but never drawn).
// queue = the family's object at +5472: [0] current, [8] head, [16] tail (address of the last entry's next field). Each request links at
// +link: next, then +8 the address of the field that points to it (BSD TAILQ). The retired request is left in the shape the single-entry
// path gave it (next null, previous = the head field), which is what the original completion body has run with on hardware.
// Returns 1: taken, the queue is empty; 2: taken, the follower is the new head; 0: refused (nothing written).
// G8b-1 (G8a boot 4: one refusal at ~385 s, frames continued): *why gets the refused check (0 taken): 1 no request, 2 a current request is
// still set, 3 the head is another request (or none), 4 the request's previous is not the head field, 5 alone but the tail is not its next
// field, 6 the follower's previous is not the request's next field, 7 a follower but the tail is still the request's next field. Nothing is
// written on a refusal. native_legacy_take_head is unchanged for its callers.
static inline int native_legacy_take_head_why(unsigned char *queue, const void *request, unsigned long link, int *why) {
    const void *current=0,*head=0,*tail=0,*next=0,*previous=0,*empty=0;
    *why=0;
    __builtin_memcpy(&current,queue,8);__builtin_memcpy(&head,queue+8,8);__builtin_memcpy(&tail,queue+16,8);
    if (!request) {*why=1;return 0;}
    if (current) {*why=2;return 0;}
    if (head!=request) {*why=3;return 0;}
    unsigned char *r=(unsigned char *)request;
    __builtin_memcpy(&next,r+link,8);__builtin_memcpy(&previous,r+link+8,8);
    const void *headField=queue+8,*ownNext=r+link;
    if (previous!=headField) {*why=4;return 0;}
    if (!next) {
        if (tail!=ownNext) {*why=5;return 0;}
        __builtin_memcpy(queue,&request,8);__builtin_memcpy(queue+8,&empty,8);__builtin_memcpy(queue+16,&headField,8);
        return 1;
    }
    unsigned char *n=(unsigned char *)next;
    const void *followerPrevious=0;__builtin_memcpy(&followerPrevious,n+link+8,8);
    if (followerPrevious!=ownNext) {*why=6;return 0;}
    if (tail==ownNext) {*why=7;return 0;}
    __builtin_memcpy(n+link+8,&headField,8);
    __builtin_memcpy(queue+8,&next,8);
    __builtin_memcpy(r+link,&empty,8);
    __builtin_memcpy(queue,&request,8);
    return 2;
}
// G8b-3b (PLAN-gpu-G8.md §13.12): the validated table (8 entries) is only emptied when a swap retires. G8b-3 boot 2: after the render
// server restarted, every new swap was refused ("verify_swap failed", 2456 times, screen frozen); suspected: entries of swaps that never
// retired (the dead server's, refused retirements) filled the table (reason 6). native_legacy_queue_holds: 1 when the family still holds
// request, as its current request or linked from its head (BSD TAILQ at queue: [0] current, [8] head; next at +link; at most 64 steps).
// Only the queue's own entries are read; a tracked pointer is compared, never dereferenced.
static inline int native_legacy_queue_holds(const unsigned char *queue, const void *request, unsigned long link) {
    const void *current=0,*entry=0;
    if (!request) return 0;
    __builtin_memcpy(&current,queue,8);
    if (current==request) return 1;
    __builtin_memcpy(&entry,queue+8,8);
    for (unsigned i=0;entry && i<64u;++i) {
        if (entry==request) return 1;
        __builtin_memcpy(&entry,(const unsigned char *)entry+link,8);
    }
    return 0;
}
// Drops the tracked entries the family no longer holds, except keep (the GPU copy's request) and incoming (the swap being validated now,
// not queued yet). Returns how many were dropped.
static inline unsigned native_legacy_prune_requests(const void **entries, unsigned count, const unsigned char *queue, unsigned long link,
    const void *keep, const void *incoming) {
    unsigned dropped=0;
    for (unsigned i=0;i<count;++i) {
        const void *e=entries[i];
        if (!e || e==keep || e==incoming || native_legacy_queue_holds(queue,e,link)) continue;
        entries[i]=0;++dropped;
    }
    return dropped;
}
static inline unsigned native_legacy_tracked(const void *const *entries, unsigned count) {
    unsigned used=0;
    for (unsigned i=0;i<count;++i) if (entries[i]) ++used;
    return used;
}
static inline int native_legacy_take_head(unsigned char *queue, const void *request, unsigned long link) {
    int why=0;
    return native_legacy_take_head_why(queue,request,link,&why);
}
// f0 and the retirement fix (PLAN-min-boots.md, boot 1): bits of amethyst-webkit-lc (the same numbers are in scripts/log/AmethystSwitches.h;
// scripts/log/check-boot1.py compares them). A bit that is not set = the old behaviour.
#define NATIVE_LEGACY_BIT_F0 8388608u
#define NATIVE_LEGACY_BIT_RETIRE 134217728u
#define NATIVE_LEGACY_BIT_PRESENT 1073741824u   // gr2b: NativeGOPSwap.h rule
// kb13: bit 32, above the 32 the other readers see: only a 64-bit read finds it (PE_parse_boot_argn reads 64 bits). 4294967296 more, still 10 digits.
#define NATIVE_LEGACY_BIT_EVICT (1ull<<32)
// sp1: bit 33, 8589934592 more = the first number with 11 digits (17173313527 = gr2e-on's 8583378935 + it). Read with 64 bits, display only.
#define NATIVE_LEGACY_BIT_EARLY (1ull<<33)
// gr2f: bit 36 (34 and 35 are log1's and sp2-ask's) is the GPU driver's tree of mappings; the probe sets it, the display only names it in the [vmf] row.
// gr2f-log: bit 37, a GPU fault's -804 before the presenter's own codes. 64 bits, display only (the probe has its own copy, AMS_FAULT).
#define NATIVE_LEGACY_BIT_FAULT (1ull<<37)
// g9a-nm-fix-1: bit 42 (41 is the long wait, the GPU driver's), the flicker lock. Only together with NativeMetal (38) and kb13 (32).
#define NATIVE_LEGACY_BIT_HOLD (1ull<<42)
#define NATIVE_LEGACY_HOLD_NEEDS (NATIVE_LEGACY_BIT_HOLD|(1ull<<38)|NATIVE_LEGACY_BIT_EVICT)
// native_legacy_f0: queue kicks that came while the GPU still copied a frame, frames taken a second time (offer or CPU copy) while the GPU
// still copied them, refused retirements, refused retirements after which the queue was let go on.
enum {NATIVE_LEGACY_F0_KICKS=0,NATIVE_LEGACY_F0_TWICE=1,NATIVE_LEGACY_F0_REFUSED=2,NATIVE_LEGACY_F0_RELEASED=3,NATIVE_LEGACY_F0_WORDS=4};
// f0's verdict: -877 a frame was taken twice with the switch on; 0 not judged (switch off, no finished GPU frame, or the race never came
// up); 1 the race came up and every time the frame was left to the GPU.
static inline int native_legacy_f0_verdict(int on, const uint32_t *f, uint64_t finished) {
    if (!on) return 0;
    if (f[NATIVE_LEGACY_F0_TWICE]) return -877;
    return finished && f[NATIVE_LEGACY_F0_KICKS] ? 1 : 0;
}
// The retirement fix's: 1 every refused retirement let the queue go on, 0 none came up (or the switch is off).
static inline int native_legacy_retire_verdict(int on, const uint32_t *f) {
    return on && f[NATIVE_LEGACY_F0_REFUSED] && f[NATIVE_LEGACY_F0_RELEASED] == f[NATIVE_LEGACY_F0_REFUSED] ? 1 : 0;
}
