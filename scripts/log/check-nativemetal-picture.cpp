// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of patch 0008 (NativeMetal, video colours). check-nativemetal.py cuts _videoDraw and what puts the bindings back out of the patched
// NativeAdrenoMetalV2.mm, turns the method heads into C++ (draw.inc) and builds them with the stand-ins below: the code that runs here is the plugin's own.
// The draw is then read the way the GPU would: 24 bytes at the address the descriptor gets, through a cache that still has old contents.
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <vector>
#include <sys/wait.h>
#include <unistd.h>
#include "NMV2Picture.h"
#include "NativeAdrenoShaderLog.h"
#include "native_metal/resource_contract.h"
#define nil nullptr
#define __unsafe_unretained
#define NMV2_LOCK(x)
typedef bool BOOL; constexpr BOOL YES = true, NO = false;
static int bad;
#define CHECK(x) do {if (!(x)) {printf("FAIL line %d: %s\n", __LINE__, #x); bad = 1;}} while (0)
// --- memory: one pool, seen by the CPU, and by the GPU through what it kept from the job before
static uint8_t gPool[1 << 16], gOld[1 << 16]; constexpr uint64_t GPU = 0x120000000ull; static uint64_t gFree = 32768; static bool gNoMemory;
struct NmV2ResourceInfo {uint64_t token_id, gpu_va, size_bytes; void *cpu_ptr;};
struct NMV2Buffer {NmV2ResourceInfo _res; uint64_t _length;};
struct NMV2TransientBO {NmV2ResourceInfo _res;};
struct Surface {uint32_t format; size_t planes, width = 0, height = 0; int matrix = -1;}; typedef Surface *IOSurfaceRef;
static uint32_t IOSurfaceGetPixelFormat(IOSurfaceRef s) {return s->format;}
static size_t IOSurfaceGetPlaneCount(IOSurfaceRef s) {return s->planes;}
static size_t IOSurfaceGetWidth(IOSurfaceRef s) {return s->width;}
static size_t IOSurfaceGetHeight(IOSurfaceRef s) {return s->height;}
struct Desc {uint64_t pixelFormat;};
struct NMV2Texture {NMV2Texture *_parentTexture; IOSurfaceRef _iosurface; uint64_t _iosurfacePlane; Desc _desc; uint16_t _nmPixelFormat, _ycbcrCscFmt = 0;};
constexpr uint32_t kSlots = 31;
struct NMV2RenderSlotTable {NMV2Buffer *fragmentBuffers[kSlots]; NMV2TransientBO *fragmentTransientBuffers[kSlots]; uint64_t fragmentOffsets[kSlots], fragmentSizes[kSlots]; NMV2Texture *fragmentTextures[128];};
struct NmV2Device {NativeAdrenoShaderLog *log;};
struct NMV2DeviceState {NmV2Device *_dev;};
struct NMV2CommandBuffer {NMV2DeviceState *state; std::vector<NMV2TransientBO *> kept;};
struct Pipeline {uint32_t _fsVideoMatrixBuffer; uint64_t _fsUsedTexSlotMaskLo;};
static NMV2DeviceState *nm_v2_cb_device_state(NMV2CommandBuffer *c) {return c->state;}
static uint64_t gNow = 5000000000ull; static uint64_t nm_v2_uptime_ns() {return gNow;}
static int nm_v2_device_note_shader(NmV2Device *d, const uint32_t *w, uint32_t n) {return nsl_note(d->log, "backboardd", w, n * 4) == NSL_OK ? 0 : -5;}
static std::vector<std::unique_ptr<NMV2TransientBO>> gAll; static unsigned gOwn, gSlices;
static NMV2TransientBO *memory(const void *bytes, size_t n, uint64_t at) {
    memcpy(gPool + at, bytes, n); gAll.push_back(std::make_unique<NMV2TransientBO>(NMV2TransientBO{{1, GPU + at, 4096, gPool + at}})); return gAll.back().get();}
static NMV2TransientBO *nm_v2_alloc_pooled_staging_bo_state(NMV2DeviceState *, const void *b, size_t n, size_t all, BOOL) {
    CHECK(n <= all); ++gOwn; if (gNoMemory) return nullptr; gFree = (gFree + 4095) & ~4095ull; auto *r = memory(b, n, gFree); gFree += 4096; return r;}
static BOOL nm_v2_cb_data_arena_slice_fast(NMV2CommandBuffer *, const void *b, size_t n, size_t all, NMV2TransientBO **out, uint64_t *off) {
    CHECK(n <= all && all % 64 == 0); ++gSlices; *out = nullptr; if (gNoMemory) return NO; gFree = (gFree + 63) & ~63ull; const uint64_t block = gFree & ~4095ull; *off = gFree - block;
    memcpy(gPool + gFree, b, n); gAll.push_back(std::make_unique<NMV2TransientBO>(NMV2TransientBO{{1, GPU + block, 4096, gPool + block}})); *out = gAll.back().get(); gFree += all; return YES;}
static nm_v2_picture::Teller *gTeller, *gLarge;
#define gNmV2Pictures (*gTeller)
#define gNmV2LargePictures (*gLarge)
static void nm_v2_tell_picture(NmV2Device *dev, const nm_v2_shader_note::Note &note) {(void)nm_v2_device_note_shader(dev, &note.kind, 6);}
// what QuartzCore's texture from a surface tells: nm_v2_tell_video_surface, the plugin's own code too
static uint32_t gSwitches; static uint32_t nm_v2_picture_switches(NmV2Device *) {return gSwitches;}
static bool gCannotAsk; static int matrixOf(IOSurfaceRef s, uint32_t *m) {if (s->matrix < 0) return -1; *m = (uint32_t)s->matrix; return 0;}
#define RTLD_DEFAULT nullptr
#define dlsym(a, name) (!strcmp(name, "IOSurfaceGetYCbCrMatrix") && !gCannotAsk ? (void *)matrixOf : nullptr)
#include "tell.inc"
static void surfaces() {
    using namespace nm_v2_picture; static NativeAdrenoShaderLog log; nsl_pictures(&log, 1); NmV2Device dev = {&log}; NativeAdrenoShaderRow r[128]; NativeAdrenoShaderTotals t; nsl_read(&log, r, 0, &t);
    Teller a, b(30000); gTeller = &a; gLarge = &b; gSwitches = 1;
    const auto tell = [&](Surface s, uint64_t format, uint64_t plane) {nm_v2_tell_video_surface(&dev, &s, format, plane, s.planes); nsl_read(&log, r, 0, &t); return nsl_read(&log, r, 128, &t);};
    const auto is = [&](unsigned n, uint32_t number, uint32_t cc, uint32_t shape, uint32_t attribute, uint32_t size, uint32_t range) {
        return n == 2 && (r[0].status & 0xffffffu) == (number << 8 | kSurface) && r[0].hash == cc && r[0].us == shape && r[0].bytes == attribute && (r[1].status & 0xffffffu) == (number << 8 | kSize) && r[1].hash == size && r[1].us == range && r[1].bytes == 1;};
    const uint32_t v420 = 0x34323076, f420 = 0x34323066, bgra = 0x42475241;
    if (gCannotAsk) {CHECK(tell({f420, 2, 640, 480, 1}, 10, 0) == 2 && r[0].bytes == 2); return;}
    for (const uint32_t off : {0u, 2u, 4u, 8u, 30u}) {gSwitches = off; CHECK(!tell({v420, 2, 1920, 1080, 1}, 500, 0) && !tell({bgra, 0, 1220, 2712, -1}, 80, 0));} gSwitches = 1;   // off: no row
    CHECK(is(tell({v420, 2, 1920, 1080, 1}, 500, 0), 0, v420, 2u << 24 | 500, 1 | 1 << 8, 1080u << 16 | 1920, 1));      // format 500: format, size, range, matrix
    CHECK(!tell({v420, 2, 1920, 1080, 1}, 500, 0));                                                                     // the same one: not again at once
    CHECK(is(tell({v420, 2, 1280, 720, 1}, 500, 0), 1, v420, 2u << 24 | 500, 1 | 1 << 8, 720u << 16 | 1280, 1));        // another size is another surface
    CHECK(is(tell({f420, 2, 64, 32, 0}, 30, 1), 2, f420, 2u << 24 | 1u << 16 | 30, 1, 32u << 16 | 64, 2));              // two planes, small
    CHECK(is(tell({bgra, 0, 64, 32, -1}, 500, 0), 3, bgra, 500, 0, 32u << 16 | 64, 0) && is(tell({bgra, 1, 8, 8, -1}, 549, 0), 4, bgra, 1u << 24 | 549, 0, 8u << 16 | 8, 0));   // asked as video, whatever the letters say
    CHECK(is(tell({0x79343230, 3, 64, 32, -1}, 10, 2), 5, 0x79343230, 3u << 24 | 2u << 16 | 10, 0, 32u << 16 | 64, 0));
    CHECK(is(tell({bgra, 0, 1220, 2712, -1}, 80, 0), 30000, bgra, 80, 0, 2712u << 16 | 1220, 0));                       // a large picture without a video format
    CHECK(tell({bgra, 0, 1000, 1000, -1}, 550, 0) == 2 && !tell({bgra, 0, 1000, 999, -1}, 80, 0) && !tell({bgra, 0, 1001, 999, -1}, 80, 0) && !tell({bgra, 0, 999, 1000, -1}, 499, 0) && !tell({bgra, 0, 5000000, 0, -1}, 80, 0) && !tell({bgra, 1, 64, 64, -1}, 550, 0));
    for (uint32_t i = 0; i < 60; ++i) tell({bgra, 0, 2000 + i, 2000, -1}, 80, 0);
    CHECK(!tell({bgra, 0, 1999, 2000, -1}, 80, 0) && tell({v420, 2, 640, 480, 1}, 500, 0) == 2);                        // many large pictures: the next video still has its rows
    const auto says = [](const char *c) {return range((uint32_t)(uint8_t)c[0] << 24 | (uint32_t)(uint8_t)c[1] << 16 | (uint32_t)(uint8_t)c[2] << 8 | (uint8_t)c[3]);};
    for (const char *c : {"420v", "422v", "444v", "x420", "x422", "x444", "&8v0", "-8v0", "|8v0", "&xv0", "-xv2"}) CHECK(says(c) == kSixteen);
    for (const char *c : {"420f", "422f", "444f", "xf20", "xf22", "xf44", "&8f0", "-8f0", "|8f0", "&xf0"}) CHECK(says(c) == kFull);
    for (const char *c : {"BGRA", "&BGA", "b3a8", "w30r", "4444", "&b38", "430v"}) CHECK(says(c) == kNotSaid);
}
struct Encoder {
    NMV2RenderSlotTable *_slots; NMV2CommandBuffer *_cmdBuf; Pipeline *_pipeline; uint64_t _fsTexMaskLo; uint32_t _fsDirtyBufMask;
#include "draw.inc"
};
// --- one draw: the descriptor is packed again only when the slot is marked, as prepareStageBindless does
struct Seen {std::array<uint16_t, 12> numbers; uint64_t address; bool packed;};
static uint64_t gDescriptor;
static Seen gpu(Encoder &e, uint32_t on, bool stale) {
    Encoder::NMV2PictureUndo undo; if (on) e._videoDraw(on, &undo);
    const bool packed = e._fsDirtyBufMask >> 3 & 1; const auto &s = *e._slots;
    if (packed) {const auto &r = s.fragmentBuffers[3] ? s.fragmentBuffers[3]->_res : s.fragmentTransientBuffers[3]->_res; gDescriptor = r.gpu_va + s.fragmentOffsets[3]; e._fsDirtyBufMask &= ~8u;}
    Seen r; r.address = gDescriptor; r.packed = packed; const uint8_t *m = stale && gDescriptor < GPU + 32768 ? gOld : gPool; memcpy(r.numbers.data(), m + (gDescriptor - GPU), 24); return r;
}
int main() {
    using namespace nm_v2_picture;
    // the plugin looks Apple's function up once per process: a process without it, then this one
    if (const pid_t child = fork(); !child) {gCannotAsk = true; surfaces(); fflush(stdout); _exit(bad);} else {int how = 1; CHECK(child > 0 && waitpid(child, &how, 0) == child && how == 0);}
    surfaces();
    CHECK(kAsk == NSL_ASK && kTell == NSL_TOLD && sizeof(Note) == sizeof(NativeAdrenoAbiShaderNote));
    for (uint32_t w = 0; w < 64; ++w) {
        static NativeAdrenoShaderLog l; l = {}; nsl_pictures(&l, w); unsigned asks = 0;
        const uint32_t got = answers([&](const Note &n) {++asks; return nsl_note(&l, "x", &n, sizeof n) == NSL_OK ? 0 : -5;});
        CHECK(got == ((w & 63) & ((w & 6) == 6 ? ~4u : ~0u)) && asks == 6);
    }
    CHECK(answers([](const Note &) {return -5;}) == 0 && answers([](const Note &) {return 1;}) == 0);
    {   Teller t; uint32_t n = 99, c = 99; const uint64_t s = 1000000000ull; CHECK(t.due(1, 50 * s, &n, &c) && n == 0 && c == 1); CHECK(!t.due(1, 59 * s, &n, &c) && t.due(2, 59 * s, &n, &c) && n == 1 && c == 1);
        CHECK(t.due(1, 60 * s, &n, &c) && n == 2 && c == 3 && !t.due(1, 69 * s, &n, &c)); unsigned more = 0; for (uint64_t k = 10; k < 90; ++k) more += t.due(k, s, &n, &c); CHECK(more == 24 - 2);
        Teller early; CHECK(early.due(7, 1, &n, &c));}
    const std::array<uint16_t, 12> none = {0x3c00, 0, 0, 0, 0x3c00, 0, 0, 0, 0x3c00, 0, 0, 0}, right = {0x3c00, 0x3c00, 0x3c00, 0, 0xb1fe, 0x3f6c, 0x3e4c, 0xb77e, 0, 0xba53, 0x3543, 0xbb74};
    Surface video = {0x34323066, 2}, plain = {0x42475241, 1};
    for (uint32_t on = 0; on < 32; ++on) for (uint64_t start = 0; start < 64; start += 8) for (const bool stale : {false, true}) {
        if ((on & 6) == 6) continue;
        static NativeAdrenoShaderLog log; log = {}; nsl_pictures(&log, on); std::unique_ptr<Teller> teller; const auto again = [&] {teller = std::make_unique<Teller>(); gTeller = teller.get();}; again(); gOwn = gSlices = 0; gFree = 32768; gAll.clear(); gNoMemory = false;
        NmV2Device dev = {&log}; NMV2DeviceState st = {&dev}; NMV2CommandBuffer cb = {&st, {}}; NMV2RenderSlotTable slots = {}; Pipeline p = {4, 6};
        NMV2Texture y = {nullptr, &video, 0, {10}, 1}, c = {nullptr, &video, 1, {30}, 2}, view = {&c, nullptr, 0, {30}, 2}, other = {nullptr, &plain, 0, {80}, 3};
        slots.fragmentTextures[0] = &other; slots.fragmentTextures[1] = &y; slots.fragmentTextures[2] = &view;
        NMV2Buffer pool = {{9, GPU, 32768, gPool}, 32768}; const uint64_t a = 1024 + start, b = a + 48;
        memset(gPool, 0, sizeof gPool); memset(gOld, 0, sizeof gOld); memcpy(gPool + a, none.data(), 24); memcpy(gPool + b, right.data(), 24); memcpy(gOld + a, none.data(), 24); memcpy(gOld + b, none.data(), 24);
        slots.fragmentBuffers[3] = &pool; slots.fragmentOffsets[3] = a; slots.fragmentSizes[3] = 32768 - a;
        Encoder e = {&slots, &cb, &p, 7, 8}; const auto first = gpu(e, on, stale); CHECK(first.numbers == none && first.packed);
        const auto set = [&](uint64_t o) {slots.fragmentOffsets[3] = o; slots.fragmentSizes[3] = 32768 - o; e._fsDirtyBufMask |= 8;};   // setFragmentBufferOffset:
        CHECK(slots.fragmentBuffers[3] == &pool && !slots.fragmentTransientBuffers[3] && slots.fragmentOffsets[3] == a && slots.fragmentSizes[3] == 32768 - a);
        set(b); const auto second = gpu(e, on, stale); const bool copy = on & 6;
        CHECK(second.numbers == (stale && !copy ? none : right) && second.packed && (copy || second.address == GPU + b));       // old contents reach the picture only without a copy
        if (on & 2) CHECK(second.address % 64 == 0 && second.address != first.address && gSlices == 2 && !gOwn && cb.kept.empty());
        if (on & 4) CHECK(second.address % 64 == b % 64 && second.address / 4096 != first.address / 4096 && gOwn == 2 && !gSlices && cb.kept.size() == 2);
        if (!copy) CHECK(!gOwn && !gSlices);
        const auto third = gpu(e, on, stale); CHECK(third.numbers == second.numbers && third.packed == copy);                     // nothing changed: without a copy nothing is packed
        p._fsVideoMatrixBuffer = 0; const auto last = gpu(e, 0, false); CHECK(last.address == GPU + b); p._fsVideoMatrixBuffer = 4;   // another pipeline: the app's own buffer again
        NativeAdrenoShaderRow r[64]; NativeAdrenoShaderTotals t; nsl_read(&log, r, 0, &t); const unsigned rows = nsl_read(&log, r, 64, &t);
        if (!(on & 1)) {CHECK(!rows); continue;}
        const unsigned each = copy ? 5 : 4; CHECK(rows == 2 * each && t.refused + t.misses == 0);
        for (unsigned i = 0; i < rows; ++i) CHECK(nsl_picture(r[i]) && (r[i].status >> 8 & 0xffff) == i / each);
        const auto *s = r + each; uint32_t w[6]; memcpy(w, right.data(), 24);
        CHECK((s[0].status & 255) == kDraw && s[0].hash == (kPlanesMatrix | on << 8 | 4u << 16) && s[0].us == (30u << 16 | 10) && s[0].bytes == 1);
        CHECK((s[1].status & 255) == kWhere && s[1].hash == (uint32_t)(GPU + b) && s[1].us == 1 && s[1].bytes == b);
        CHECK((s[2].status & 255) == kFirst && s[2].hash == w[0] && s[2].us == w[1] && s[2].bytes == w[2] && (s[3].status & 255) == kSecond && s[3].hash == w[3] && s[3].us == w[4] && s[3].bytes == w[5]);
        if (copy) CHECK((s[4].status & 255) == kCopy && ((uint64_t)s[4].us << 32 | s[4].hash) == second.address && s[4].bytes == video.format);
        if (!copy || stale || start) continue;
        gNoMemory = true; again(); set(a); CHECK(gpu(e, on, false).address == GPU + a && gDescriptor == GPU + a);               // no memory: drawn as before, and said
        nsl_read(&log, r, 0, &t); CHECK(nsl_read(&log, r, 64, &t) == 5 && !r[4].hash && !r[4].us); gNoMemory = false;
        e._fsDirtyBufMask = 0; CHECK(gpu(e, on, false).address >= GPU + 32768);                                                     // and the next draw has its copy, although the app changed nothing
        again(); pool._res.cpu_ptr = nullptr; set(b); CHECK(gpu(e, on, false).address == GPU + b); pool._res.cpu_ptr = gPool;      // not readable here: left alone
        again(); set(32768 - 16); gpu(e, on, false); CHECK(gDescriptor == GPU + 32768 - 16);                                    // fewer than 24 bytes left: left alone
        slots.fragmentBuffers[3] = nullptr; gpu(e, on, false);                                                                       // nothing bound
    }
    {   // the other ways, and a draw that is none of ours
        static NativeAdrenoShaderLog log; nsl_pictures(&log, 63); std::unique_ptr<Teller> teller; const auto again = [&] {teller = std::make_unique<Teller>(); gTeller = teller.get();}; again(); NmV2Device dev = {&log}; NMV2DeviceState st = {&dev}; NMV2CommandBuffer cb = {&st, {}}; NMV2RenderSlotTable slots = {}; Pipeline p = {0, 7};
        NMV2Texture one = {nullptr, &video, 0, {500}, NM_FMT_YCBCR_420F}, y = {nullptr, &video, 0, {10}, 1}, other = {nullptr, &plain, 0, {80}, 3}; Encoder e = {&slots, &cb, &p, 7, 0};
        NativeAdrenoShaderRow r[8]; NativeAdrenoShaderTotals t; const auto way = [&](NMV2Texture *x) {slots.fragmentTextures[0] = x; {Encoder::NMV2PictureUndo u; e._videoDraw(1, &u);} nsl_read(&log, r, 0, &t); return nsl_read(&log, r, 8, &t) ? r[0].hash & 255 : 99u;};
        CHECK(way(&other) == 99 && way(nullptr) == 99 && way(&one) == kOneTexture && way(&y) == kPlanesPlain && !e._fsDirtyBufMask);
        NMV2Texture rgb = {nullptr, &video, 0, {80}, 3, NM_FMT_YCBCR_420F}; again(); CHECK(way(&rgb) == kOneTexture);   // 0009: its RGB copy is still told as one texture
        e._fsTexMaskLo = 0; again(); CHECK(way(&one) == 99);   // not bound by the app: an old entry of the table is not followed
        CHECK(route(true, true, false) == kOneTextureMatrix && route(true, false, false) == kMatrixOnly && route(false, false, false) == kNone);
    }
    puts(bad ? "bad" : "ok");
    return bad;
}
