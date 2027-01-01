// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of patch 0009 (NativeMetal, the RGB copy of a video surface). check-video-copy.py cuts the plugin's own functions out of the patched
// NativeAdrenoMetalV2.mm (copy.inc), turns the method calls into C++ and builds them with the stand-ins below. The descriptors are packed by the plugin's real
// code for the Adreno 810; "pool" prints them, and check-video-copy.py runs the compiled GPU program with them.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>
#include <unistd.h>
#include "NMV2VideoCopy.h"
#include "native_metal/command_batch.h"
#include "native_metal/resource_contract.h"
#include "NativeMetalV2FFI.h"
#include "pm4_a740/descriptors_a740.h"
#include "pm4_a740/pm4_chip_select.h"
#define nil nullptr
#define __unsafe_unretained
typedef bool BOOL; constexpr BOOL YES = true, NO = false; typedef unsigned long NSUInteger; typedef int IOReturn;
static int bad;
#define CHECK(x) do {if (!(x)) {printf("FAIL line %d: %s\n", __LINE__, #x); bad = 1;}} while (0)

enum {MTLPixelFormatBGRA8Unorm = 80}; enum {MTLTextureUsageShaderRead = 1, MTLTextureUsageShaderWrite = 2, MTLTextureUsageRenderTarget = 4};
struct MTLTextureDescriptor {uint64_t pixelFormat; uint32_t width, height; uint64_t usage; MTLTextureDescriptor *copy() {return new MTLTextureDescriptor(*this);}};
struct Surface {uint32_t fourcc; int matrix; uint32_t seed = 1; std::vector<uint8_t> bytes;}; typedef Surface *IOSurfaceRef;
constexpr int kIOReturnSuccess = 0, kIOSurfaceLockReadOnly = 1;
static int gLocks; static bool gNoLock;
static uint32_t IOSurfaceGetPixelFormat(IOSurfaceRef s) {return s->fourcc;}
static uint32_t IOSurfaceGetSeed(IOSurfaceRef s) {return s->seed;}
static int IOSurfaceLock(IOSurfaceRef, int, void *) {if (gNoLock) return 1; ++gLocks; return 0;}
static int IOSurfaceUnlock(IOSurfaceRef, int, void *) {--gLocks; return 0;}
static void *IOSurfaceGetBaseAddress(IOSurfaceRef s) {return s->bytes.data();}
static size_t IOSurfaceGetAllocSize(IOSurfaceRef s) {return s->bytes.size();}
static bool gNoMatrixCall; static int matrixOf(IOSurfaceRef s, uint32_t *m) {if (s->matrix < 0) return -1; *m = (uint32_t)s->matrix; return 0;}
#define RTLD_DEFAULT nullptr
static void *dlsym(void *, const char *name) {CHECK(!strcmp(name, "IOSurfaceGetYCbCrMatrix")); return gNoMatrixCall ? nullptr : (void *)matrixOf;}

// --- the GPU memory: what exists, what was freed, what a job reads and writes
struct Mem {uint64_t bytes; std::vector<uint8_t> cpu; uint16_t format; uint32_t width, height, stride; bool live;};
struct NmV2Device {std::map<uint64_t, Mem> mem; uint64_t next = 100; int fail = 0;};   // fail: which step does not work
enum Fail {kFine, kAlloc, kPool, kCreate, kUse, kBind, kBundle, kBarrier, kCommit, kFence, kCompile};
struct Lock {void lock() {m.lock();} void unlock() {m.unlock();} std::mutex m;};
struct NMV2PhysRange {uint32_t iosurfaceId; uint64_t relOffset, byteExtent;};
struct NMV2IoSurfaceShadowRoot {NmV2ResourceInfo _res; IOSurfaceRef _iosurface; NMV2PhysRange _physRange; size_t _origBpr, _planeHeight, _lastRowCopyBytes; uint32_t _shadowBpr; BOOL _shadowHasValidData; uint32_t _lastSyncedSeed; int refs = 1;};
struct NMV2IoSurfaceRoot {NmV2ResourceInfo _res;};
struct NSData {NSUInteger length; const void *bytes;};
struct NMV2YCbCrCscPipeline {NmV2ResourceInfo shaderRes; uint32_t constlenVec4s, fullRegs, halfRegs, branchstack, instrlenBlocks, threadsizeMode, reflectFlags, localIdRegid, wgidConstid; int32_t constsUboIdx; uint32_t constDataOffset, constDataSize, immConstOffsetVec4; NSData immWords;};
struct NMV2DeviceState {
    NmV2Device *_dev; Lock *_shadowCond; std::mutex _ycbcrCscDispatchMu; std::atomic<uint64_t> _diagShadowUploadCount{0}; uint32_t askedMatrix = 99; BOOL askedFull = NO, askedTen = NO;
    BOOL pipeline(uint8_t m, BOOL full, BOOL ten, NMV2YCbCrCscPipeline *p) {
        if (_dev->fail == kCompile) return NO;
        askedMatrix = m; askedFull = full; askedTen = ten; static const uint32_t words[8] = {}; *p = {}; p->shaderRes.token_id = 7; p->constsUboIdx = -1; p->immConstOffsetVec4 = 8; p->immWords = {32, words}; return YES;}
    void _releaseShadowRoot(NMV2IoSurfaceShadowRoot *r) {--r->refs;}
};
struct NMV2Texture {
    NMV2Texture *_parentTexture = nullptr; NmV2ResourceInfo _res{}, _plane1Res{}; NMV2IoSurfaceRoot *_iosurfaceRoot = nullptr; NMV2IoSurfaceShadowRoot *_iosurfaceShadowRoot = nullptr, *_plane1ShadowRoot = nullptr;
    BOOL _ownsShadowRootRef = NO; NMV2PhysRange _physRange{}, _plane1PhysRange{}; MTLTextureDescriptor *_desc = nullptr; IOSurfaceRef _iosurface = nullptr; NSUInteger _bytesPerRow = 0, _plane1BytesPerRow = 0, _bytesPerImage = 0, _bufferOffset = 0;
    uint16_t _nmPixelFormat = 0, _layout = 0; BOOL _gpuReadOnly = NO, _isImmutableGpuRo = NO; uint8_t _swizzle[4] = {};
    NmV2ResourceInfo _ycbcrCscSrcPlane0{}, _ycbcrCscSrcPlane1{}; NMV2IoSurfaceShadowRoot *_ycbcrCscP0ShadowRoot = nullptr, *_ycbcrCscP1ShadowRoot = nullptr; uint16_t _ycbcrCscFmt = 0; uint8_t _ycbcrCscMatrix = 0, _ycbcrCscFullRange = 0;
    uint32_t _ycbcrCscPlane0Stride = 0, _ycbcrCscPlane1Stride = 0, _ycbcrCscLastSeed = 0; BOOL _ycbcrCscValid = NO; uint64_t _ycbcrCscBytes = 0;
    void dealloc(NMV2DeviceState *st);
};
static uint64_t gClock = 1000; static uint64_t nm_v2_uptime_ns() {return gClock += 1000;}
static uint64_t nm_v2_fence_wait_timeout_ns() {return 5;}
static void nm_v2_diag_logf(const char *, ...) {}
static std::vector<uint8_t> gPool; static int gJobs, gWaited, gIdle; static uint64_t gReads[2], gWrites; static NmV2ComputeBundle gBundle; static uint32_t gSeeds;
static bool gDone;       // the last job has finished
extern "C" {
static int give(NmV2Device *d, uint64_t size, uint16_t f, uint32_t w, uint32_t h, uint32_t s, NmV2ResourceInfo *out) {
    const uint64_t t = d->next++; Mem &m = d->mem[t]; m = {size, {}, f, w, h, s, true}; if (f == 0 && size != 1 << 20) m.cpu.resize(size);
    *out = {}; out->token_id = t; out->gpu_va = t << 32; out->cpu_ptr = m.cpu.empty() ? nullptr : m.cpu.data(); return NM_V2_OK;}
int32_t nm_v2_resource_alloc_with_layout(NmV2Device *d, uint16_t k, uint64_t size, uint32_t, uint16_t f, uint16_t layout, uint32_t w, uint32_t h, uint32_t s, uint64_t host, NmV2ResourceInfo *out) {
    CHECK(k == NM_RES_TEXTURE_2D && layout == NM_LAYOUT_LINEAR && host == 0); return d->fail == kAlloc ? -12 : give(d, size, f, w, h, s, out);}
int32_t nm_v2_resource_alloc(NmV2Device *d, uint16_t, uint64_t size, uint32_t, uint16_t f, uint32_t w, uint32_t h, uint32_t s, uint64_t, NmV2ResourceInfo *out) {return d->fail == kPool ? -12 : give(d, size, f, w, h, s, out);}
int32_t nm_v2_resource_destroy(NmV2Device *d, uint64_t t, uint32_t, uint16_t, uint16_t) {CHECK(d->mem.count(t) && d->mem[t].live); d->mem[t].live = false; return NM_V2_OK;}
int32_t nm_v2_resource_mark_cpu_written(NmV2Device *d, uint64_t t, uint32_t, uint16_t, uint16_t) {CHECK(d->mem[t].live); return NM_V2_OK;}
int32_t nm_v2_batch_create(NmV2Device *d, NmV2CommandBatch **b) {if (d->fail == kCreate) return -12; *b = (NmV2CommandBatch *)d; gReads[0] = gReads[1] = gWrites = 0; return NM_V2_OK;}
void nm_v2_batch_destroy(NmV2CommandBatch *) {}
int32_t nm_v2_batch_use_resource(NmV2CommandBatch *b, uint64_t t, uint32_t, uint16_t, uint16_t, uint32_t w) {
    auto *d = (NmV2Device *)b; CHECK(t == 7 || (d->mem.count(t) && d->mem[t].live)); if (w) gWrites = t; else if (t != 7) (gReads[0] ? gReads[1] : gReads[0]) = gReads[1] ? gReads[1] : t; return d->fail == kUse ? -22 : NM_V2_OK;}
int32_t nm_v2_batch_bind_compute_pipeline_ex2(NmV2CommandBatch *b, uint64_t s, uint32_t, uint16_t, uint16_t, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint64_t, uint32_t, uint16_t, uint16_t, uint32_t, uint32_t, uint32_t, uint32_t) {
    CHECK(s == 7); return ((NmV2Device *)b)->fail == kBind ? -22 : NM_V2_OK;}
int32_t nm_v2_batch_commit_compute_bundle(NmV2CommandBatch *b, const NmV2ComputeBundle *c) {
    auto *d = (NmV2Device *)b; gBundle = *c; gPool = d->mem[c->bl_pool_id].cpu; CHECK(c->flags & NM_V2_COMPUTE_BUNDLE_IMM_CONSTS); return d->fail == kBundle ? -22 : NM_V2_OK;}
int32_t nm_v2_batch_barrier(NmV2CommandBatch *b, uint32_t flush, uint32_t) {CHECK(flush == 1); return ((NmV2Device *)b)->fail == kBarrier ? -22 : NM_V2_OK;}
int32_t nm_v2_batch_commit(NmV2Device *d, NmV2CommandBatch *, uint64_t *fence) {if (d->fail == kCommit) return -5; ++gJobs; gDone = false; *fence = 50 + gJobs; return NM_V2_OK;}
int32_t nm_v2_batch_commit_with_seeds(NmV2Device *d, NmV2CommandBatch *b, const NmV2ImportSeed *, uint32_t n, uint64_t *fence) {gSeeds += n; return nm_v2_batch_commit(d, b, fence);}
int32_t nm_v2_wait_fence(NmV2Device *d, uint64_t f, uint64_t) {CHECK(f == 50u + gJobs); ++gWaited; if (d->fail == kFence) return -110; gDone = true; return NM_V2_OK;}
int32_t nm_v2_resource_wait_idle(NmV2Device *, uint64_t, uint32_t, uint16_t, uint16_t, uint64_t) {++gIdle; return NM_V2_OK;}
}
static nm_v2_video_copy::Budget gNmV2VideoCopies;
struct Told {uint32_t result, matrix; bool full, known; uint32_t attribute;}; static std::vector<Told> gTold;
static void nm_v2_tell_video_copy(NmV2Device *, uint32_t r, uint32_t m, bool full, bool known, uint32_t a, uint64_t) {gTold.push_back({r, m, full, known, a});}
#include "copy.inc"

struct World {
    NmV2Device d; Lock cond; NMV2DeviceState st; Surface s; NMV2IoSurfaceRoot root; NMV2IoSurfaceShadowRoot shadow[2]; MTLTextureDescriptor asked; NMV2Texture t;
    World(uint32_t w, uint32_t h, uint32_t fourcc, int matrix, bool direct, uint32_t bpr) : s{fourcc, matrix, 1, {}}, asked{500, w, h, MTLTextureUsageShaderRead} {
        st._dev = &d; st._shadowCond = &cond; const uint16_t f = fourcc == 0x34323066u ? NM_FMT_YCBCR_420F : fourcc == 0x34323076u ? NM_FMT_YCBCR_420V : NM_FMT_YCBCR_P010;
        t._desc = &asked; t._iosurface = &s; t._nmPixelFormat = f; t._layout = NM_LAYOUT_LINEAR; t._bufferOffset = 64; t._bytesPerImage = (uint64_t)bpr * h;
        const uint32_t line = (bpr + 63) & ~63u; t._bytesPerRow = t._plane1BytesPerRow = line; give(&d, 1 << 20, f, w, h, line, &t._res); give(&d, 1 << 20, 0, w / 2, h / 2, line, &t._plane1Res);
        t._physRange = {5, 0, 100}; t._plane1PhysRange = {5, 100, 50};
        if (direct) {give(&d, 1 << 20, 0, 0, 0, 0, &root._res); t._iosurfaceRoot = &root; return;}
        s.bytes.resize((size_t)bpr * h * 2); for (size_t i = 0; i < s.bytes.size(); ++i) s.bytes[i] = (uint8_t)(i * 7 + 1);
        for (int p = 0; p < 2; ++p) {auto &r = shadow[p]; const uint32_t rows = p ? h / 2 : h; r = {}; r._iosurface = &s; r._origBpr = bpr; r._planeHeight = rows; r._lastRowCopyBytes = w; r._shadowBpr = line; r.refs = 1;
            r._physRange = {5, p ? (uint64_t)bpr * h : 0u, (uint64_t)bpr * (rows - 1) + w}; give(&d, (uint64_t)line * rows, 0, 0, 0, 0, &r._res); CHECK(r._res.cpu_ptr);}
        t._iosurfaceShadowRoot = &shadow[0]; t._plane1ShadowRoot = &shadow[1]; t._ownsShadowRootRef = YES;
    }
    void make(uint64_t usage = MTLTextureUsageShaderRead) {gTold.clear(); nm_v2_make_video_copy(&st, &t, t._nmPixelFormat, usage);}
    unsigned live() {unsigned n = 0; for (auto &m : d.mem) n += m.second.live; return n;}
};
constexpr uint32_t F = 0x34323066u, V = 0x34323076u, X = 0x78343230u, XF = 0x78663230u;

int main(int argc, char **argv) {
    CHECK(nm_pm4_select_chip(0x44010000) == 0);
    if (argc > 4 && !strcmp(argv[1], "pool")) {          // the descriptors for a small picture: fourcc matrix direct
        World w(16, 8, (uint32_t)strtoul(argv[2], nullptr, 16), atoi(argv[3]), atoi(argv[4]) != 0, 20); const uint64_t p0 = w.t._res.gpu_va, p1 = w.t._plane1Res.gpu_va; w.make(); if (w.t._ycbcrCscFmt == 0) return 1;
        printf("planes %llx %llx copy %llx pool %llx groups %u %u matrix %u full %d ten %d stride %u line %u\n", (unsigned long long)p0, (unsigned long long)p1, (unsigned long long)w.t._res.gpu_va, (unsigned long long)gBundle.bl_pool_id << 32, gBundle.gx, gBundle.gy, w.st.askedMatrix, w.st.askedFull, w.st.askedTen, (unsigned)w.t._bytesPerRow, w.t._ycbcrCscPlane0Stride);
        for (int i = 0; i < 72; ++i) {uint32_t v; memcpy(&v, gPool.data() + 4 * i, 4); printf("%08x ", v);} printf("\n"); return bad;
    }
    using namespace nm_v2_video_copy;
    if (argc > 1 && !strcmp(argv[1], "nocall")) {gNoMatrixCall = true; World w(64, 64, F, 1, true, 64); w.make(); CHECK(gTold[0].result == kCopied && !gTold[0].known && w.st.askedMatrix == kBt601); return bad;}   // an iPadOS without that call
    for (uint64_t f = 0; f < 700; ++f) CHECK(wanted(f) == (f == 500 || f == 501 || f == 502 || f == 503 || f == 504 || f == 505)); CHECK(!wanted(540) && !wanted(80) && !wanted(0));
    for (uint32_t a = 0; a < 300; ++a) CHECK(matrix(true, a) == (a == 1 ? 1u : a == 7 ? 3u : a == 9 ? 2u : 0u)); CHECK(matrix(true, 6) == kBt601 && matrix(false, 1) == kBt601 && matrix(false, 9) == kBt601);
    CHECK(fullRange(F) && fullRange(XF) && !fullRange(V) && !fullRange(X));

    for (bool direct : {true, false}) {                  // the wallpaper's size
        World w(3416, 3416, F, 6, direct, 3416); const NMV2Texture was = w.t; const unsigned had = w.live(); gJobs = gWaited = gSeeds = 0; w.make(); const auto &t = w.t;
        CHECK(gTold.size() == 1 && gTold[0].result == kCopied && gTold[0].matrix == kBt601 && gTold[0].full && gTold[0].known && gTold[0].attribute == 6);
        CHECK(gJobs == 1 && gWaited == 1 && gDone && gLocks == 0);                                          // finished before anybody has the texture
        CHECK(w.st.askedMatrix == 0 && w.st.askedFull && !w.st.askedTen && gSeeds == (direct ? 1u : 0u));
        CHECK(gReads[0] == was._res.token_id && gReads[1] == was._plane1Res.token_id && gWrites == t._res.token_id && t._res.token_id != was._res.token_id);
        CHECK(t._nmPixelFormat == NM_FMT_BGRA8_UNORM && t._desc->pixelFormat == 80 && t._desc->usage == MTLTextureUsageShaderRead && w.asked.pixelFormat == 500 && t._desc->width == 3416 && t._desc->height == 3416);
        CHECK(t._bytesPerRow == 13696 && t._plane1BytesPerRow == 0 && t._bufferOffset == 0 && t._plane1Res.token_id == 0 && t._gpuReadOnly && t._isImmutableGpuRo && t._physRange.byteExtent == 0 && t._plane1PhysRange.byteExtent == 0 && !t._iosurfaceShadowRoot && !t._plane1ShadowRoot);
        const Mem &m = w.d.mem[t._res.token_id]; CHECK(m.format == NM_FMT_BGRA8_UNORM && m.stride == 13696 && m.bytes >= 13696ull * 3416 && m.bytes < 47ull << 20 && gBundle.gx == 427 && gBundle.gy == 427);
        CHECK(gNmV2VideoCopies.nowMiB() == 45 && w.live() == had + 1);                                      // 46.8 million bytes; the descriptors are freed
        if (!direct) for (int p = 0; p < 2; ++p) {
            const auto &r = w.shadow[p]; const uint8_t *to = (const uint8_t *)r._res.cpu_ptr, *from = w.s.bytes.data() + r._physRange.relOffset;
            for (size_t y = 0; to && y < r._planeHeight; y += 97) CHECK(!memcmp(to + y * r._shadowBpr, from + y * r._origBpr, 3416) && to[y * r._shadowBpr + 3416] == 0);
        }
        CHECK(nm_v2_dispatch_ycbcr_csc_if_needed(&w.st, &w.t, NO) && gJobs == 1 && gWaited == 1);           // the same surface: no second job
        ++w.s.seed; CHECK(nm_v2_dispatch_ycbcr_csc_if_needed(&w.st, &w.t, NO) && gJobs == 2 && gWaited == 1);  // a new picture in it: a job before the draw
        ++w.s.seed; w.d.fail = kCommit; CHECK(!nm_v2_dispatch_ycbcr_csc_if_needed(&w.st, &w.t, NO)); w.d.fail = kFine; CHECK(nm_v2_dispatch_ycbcr_csc_if_needed(&w.st, &w.t, NO) && gJobs == 3);   // tried again
        gIdle = 0; CHECK(nm_v2_dispatch_ycbcr_csc_if_needed(&w.st, &w.t, YES) && gJobs == 3 && gIdle == 1);          // the CPU reads it: waits for what still runs
        CHECK(w.st._diagShadowUploadCount == (direct ? 0u : 6u));                                          // two planes, three pictures: none copied twice
        const uint64_t mine[3] = {was._res.token_id, was._plane1Res.token_id, t._res.token_id}; w.t.dealloc(&w.st); for (uint64_t x : mine) CHECK(!w.d.mem[x].live);                         // gone with the texture
        CHECK(gNmV2VideoCopies.nowMiB() == 0 && w.live() == had - 2); if (!direct) CHECK(w.shadow[0].refs == 0 && w.shadow[1].refs == 0);
    }
    for (int fail = kAlloc; fail <= kCompile; ++fail) for (bool direct : {true, false}) {       // nothing of it stays, and the texture is the raw one
        World w(1920, 1080, V, 1, direct, 1924); w.d.fail = fail; const NMV2Texture was = w.t; const unsigned had = w.live(); w.make(); const auto &t = w.t;
        CHECK(gTold.size() == 1 && gTold[0].result == (fail == kAlloc ? kNoMemory : fail == kCompile ? kNoShader : kGpu) && gTold[0].matrix == kBt709 && !gTold[0].full);
        CHECK(t._res.token_id == was._res.token_id && t._plane1Res.token_id == was._plane1Res.token_id && t._desc == &w.asked && t._iosurfaceShadowRoot == was._iosurfaceShadowRoot && t._plane1ShadowRoot == was._plane1ShadowRoot);
        CHECK(t._bytesPerRow == was._bytesPerRow && t._plane1BytesPerRow == was._plane1BytesPerRow && t._bytesPerImage == was._bytesPerImage && t._bufferOffset == 64 && t._nmPixelFormat == NM_FMT_YCBCR_420V && t._layout == was._layout && !t._gpuReadOnly && !t._isImmutableGpuRo);
        CHECK(t._physRange.byteExtent == 100 && t._plane1PhysRange.byteExtent == 50 && t._ycbcrCscFmt == 0 && t._ycbcrCscBytes == 0 && !t._ycbcrCscValid && t._ycbcrCscSrcPlane0.token_id == 0 && t._ycbcrCscSrcPlane1.token_id == 0 && !t._ycbcrCscP0ShadowRoot && !t._ycbcrCscP1ShadowRoot);
        CHECK(w.live() == had && gNmV2VideoCopies.nowMiB() == 0 && gLocks == 0);
        w.t.dealloc(&w.st); if (!direct) CHECK(w.shadow[0].refs == 0 && w.shadow[1].refs == 0);
    }
    {World w(64, 64, F, 6, false, 68); gNoLock = true; w.make(); gNoLock = false; CHECK(gTold[0].result == kGpu && w.t._ycbcrCscFmt == 0);}           // the surface cannot be read
    for (uint64_t usage : {(uint64_t)MTLTextureUsageRenderTarget, (uint64_t)MTLTextureUsageShaderWrite | 1}) {World w(64, 64, F, 6, true, 64); w.make(usage); CHECK(gTold[0].result == kNotReadOnly && w.t._ycbcrCscFmt == 0);}
    {   // the limit: two wallpapers at once, never three
        World a(3416, 3416, F, 6, true, 3416), b(3416, 3416, F, -1, true, 3416), c(3416, 3416, F, 6, true, 3416); a.make(); b.make(); CHECK(gTold[0].result == kCopied && !gTold[0].known && gTold[0].matrix == kBt601); c.make(); CHECK(gTold[0].result == kOverLimit && c.t._ycbcrCscFmt == 0);
        a.t.dealloc(&a.st); c.make(); CHECK(gTold[0].result == kCopied && gNmV2VideoCopies.nowMiB() == 90 && gNmV2VideoCopies.peakMiB() == 90); b.t.dealloc(&b.st); c.t.dealloc(&c.st); CHECK(gNmV2VideoCopies.nowMiB() == 0 && gNmV2VideoCopies.peakMiB() == 90);
    }
    {World w(64, 64, X, 9, true, 128); w.make(); CHECK(w.st.askedTen && w.st.askedMatrix == kBt2020 && !w.st.askedFull); w.t.dealloc(&w.st);}
    if (!bad) printf("the copy: all good\n");
    return bad;
}
