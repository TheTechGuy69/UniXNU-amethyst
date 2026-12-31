// SPDX-License-Identifier: BSD-2-Clause-Patent
// check-nativemetal-start.py: builds every pipeline of a list as NativeMetal does. The shader compiler and the VS/FS linker are NativeMetal's own; the format map is its
// Rust half (its answers for 0..1023, one table per variant); variants.inc is cut out of the patched NativeAdrenoMetalV2.mm by the script (what decides about formats, vertex
// data, blending and samples), once per variant: with patch 0007, without it, and with planted bugs. Each shader is compiled once, all variants judge the same pipelines.
// Not here: Metal's own classes, the memory for the shaders, the drawing.
//   start LIST METALLIB WORKERS TABLES...      LIST: P name start | F v|f function | C name type hex | A index format offset buffer | L index stride step rate | K index format mask blend
//   op_rgb op_alpha src_rgb dst_rgb src_alpha dst_alpha | E
#include "air_to_nir/air_module.hpp"
#include "air_to_nir/bitcode_reader.hpp"
#include "air_to_nir/air_to_nir_cabi.h"
#include "air_to_nir/mtlb_parser.hpp"
#include "native_metal/command_batch.h"
#include "native_metal/resource_contract.h"
#include "NativeMetalV2FFI.h"
#include "NMV2RefusalNote.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
using std::string; using std::vector;
typedef unsigned long NSUInteger; typedef bool BOOL;
#define YES true
#define NO false
static string gWhy;
template <class... A> static void say(const char *f, A... a) {char b[300]; snprintf(b, sizeof b, f, a...); gWhy = b;}
static void nothing(...) {}
#define nm_v2_oslog_err nothing
#define nm_v2_diag_logf nothing
// Metal's public numbers (MTLVertexDescriptor.h, MTLRenderPipeline.h).
#define V(n, v) constexpr NSUInteger MTLVertexFormat##n = v;
V(Invalid, 0) V(UChar2, 1) V(UChar3, 2) V(UChar4, 3) V(Char2, 4) V(Char3, 5) V(Char4, 6) V(UChar2Normalized, 7) V(UChar3Normalized, 8) V(UChar4Normalized, 9) V(Char2Normalized, 10) V(Char3Normalized, 11)
V(Char4Normalized, 12) V(UShort2, 13) V(UShort3, 14) V(UShort4, 15) V(Short2, 16) V(Short3, 17) V(Short4, 18) V(UShort2Normalized, 19) V(UShort3Normalized, 20) V(UShort4Normalized, 21) V(Short2Normalized, 22)
V(Short3Normalized, 23) V(Short4Normalized, 24) V(Half2, 25) V(Half3, 26) V(Half4, 27) V(Float, 28) V(Float2, 29) V(Float3, 30) V(Float4, 31) V(Int, 32) V(Int2, 33) V(Int3, 34) V(Int4, 35) V(UInt, 36)
V(UInt2, 37) V(UInt3, 38) V(UInt4, 39) V(Int1010102Normalized, 40) V(UInt1010102Normalized, 41) V(UChar4Normalized_BGRA, 42) V(UChar, 45) V(Char, 46) V(UCharNormalized, 47) V(CharNormalized, 48) V(UShort, 49)
V(Short, 50) V(UShortNormalized, 51) V(ShortNormalized, 52) V(Half, 53)
#undef V
enum : NSUInteger {MTLBlendFactorZero, MTLBlendFactorOne, MTLBlendFactorSourceColor, MTLBlendFactorOneMinusSourceColor, MTLBlendFactorSourceAlpha, MTLBlendFactorOneMinusSourceAlpha, MTLBlendFactorDestinationColor,
    MTLBlendFactorOneMinusDestinationColor, MTLBlendFactorDestinationAlpha, MTLBlendFactorOneMinusDestinationAlpha, MTLBlendFactorSourceAlphaSaturated, MTLBlendFactorBlendColor, MTLBlendFactorOneMinusBlendColor,
    MTLBlendFactorBlendAlpha, MTLBlendFactorOneMinusBlendAlpha, MTLBlendFactorSource1Color, MTLBlendFactorOneMinusSource1Color, MTLBlendFactorSource1Alpha, MTLBlendFactorOneMinusSource1Alpha};
enum : NSUInteger {MTLBlendOperationAdd, MTLBlendOperationSubtract, MTLBlendOperationReverseSubtract, MTLBlendOperationMin, MTLBlendOperationMax};
enum : NSUInteger {MTLColorWriteMaskAlpha = 1, MTLColorWriteMaskBlue = 2, MTLColorWriteMaskGreen = 4, MTLColorWriteMaskRed = 8};
enum : NSUInteger {MTLVertexStepFunctionConstant, MTLVertexStepFunctionPerVertex, MTLVertexStepFunctionPerInstance};
constexpr NSUInteger MTLPixelFormatInvalid = 0;
typedef NSUInteger MTLVertexFormat, MTLBlendFactor, MTLBlendOperation, MTLColorWriteMask;
static unsigned long gStandIn;          // a number the maps answered with their default
struct Object {bool there = false; explicit operator bool() const {return there;}};
struct MTLVertexAttributeDescriptor : Object {NSUInteger format = 0, offset = 0, bufferIndex = 0;};
struct MTLVertexBufferLayoutDescriptor : Object {NSUInteger stride = 0, stepFunction = 1, stepRate = 1;};
struct MTLRenderPipelineColorAttachmentDescriptor : Object {NSUInteger pixelFormat = 0, writeMask = 15; bool isBlendingEnabled = false; NSUInteger rgbBlendOperation = 0, alphaBlendOperation = 0,
    sourceRGBBlendFactor = 1, destinationRGBBlendFactor = 0, sourceAlphaBlendFactor = 1, destinationAlphaBlendFactor = 0;};
struct MTLVertexDescriptor : Object {MTLVertexAttributeDescriptor attributes[31]; MTLVertexBufferLayoutDescriptor layouts[31];};
struct Descriptor {MTLVertexDescriptor vertexDescriptor; MTLRenderPipelineColorAttachmentDescriptor colorAttachments[8]; NSUInteger rasterSampleCount = 1;};
struct Name {const char *UTF8String = "";};
struct Function {                       // the fields of NMV2Function that the cut-out code reads, filled as nm_v2_compile_air_function_ex does
    bool _hasAirCompiled = true; NmAirCompiledShader _airCompiled{}; Name _name;
    uint32_t _fsMrtRegid[8], _fsMrtHalfMask, _psOutputRegid, _fsDepthRegid, _fsSmaskOutRegid, _shaderFlags = 0, _fsLinkFlags = 0;
    void fill() {
        const NmAirReflection &r = _airCompiled.reflection;
        for (int i = 0; i < 8; ++i) _fsMrtRegid[i] = r.fs_mrt_regid[i];
        _fsMrtHalfMask = r.fs_mrt_half_mask; _fsDepthRegid = r.fs_depth_regid; _fsSmaskOutRegid = r.fs_smask_out_regid;
        _psOutputRegid = r.fs_mrt_regid[0] != NM_AIR_INVALID_REGID ? r.fs_mrt_regid[0] & 0xFFu : NM_AIR_INVALID_REGID;
        if ((r.fs_mrt_half_mask & 1u) || (r.fs_mrt_regid[0] != NM_AIR_INVALID_REGID && (r.fs_mrt_regid[0] & 0x100u))) _shaderFlags |= 1u << 2;
        if (r.flags & NM_AIR_REFL_DUAL_SRC_BLEND) _fsLinkFlags |= NM_LINK_FLAG_DUAL_SRC_BLEND;
    }
};
#define NM_V2_HAS_AIR_COMPILER 1
static vector<vector<uint16_t>> gTables;
static uint16_t known(size_t table, uint64_t f) {return f < gTables[table].size() ? gTables[table][f] : 0;}
struct Variant {const char *name; bool (*refused)(const Descriptor &, Function *, Function *, NmV2RenderPipelineMrtExt *); uint16_t (*pixel)(uint64_t); uint32_t (*vertex)(MTLVertexFormat); bool changed;};
#include "variants.inc"
struct Constant {string name; uint32_t type; vector<uint8_t> data;};
struct Shader {string name; vector<Constant> with; string key() const {string k = name; for (auto &c : with) {k += '|' + c.name; k.append((const char *)c.data.data(), c.data.size());} return k;}};
struct Pipeline {string name; bool start = false; Shader v, f; Descriptor d;};

static string gTimes; static bool gStart; static NmAirCompiler *gCompiler; static vector<uint8_t> gLib; static nm::air::MtlbArchive gArchive; static std::map<string, std::pair<bool, Function>> gDone;
static bool airType(uint32_t t, uint32_t *type) {   // MTLDataType: the ones QuartzCore uses; another one is a failure
    if (t >= 53 && t <= 56) *type = NM_AIR_FC_MAKE_TYPE(NM_AIR_FC_BOOL, t - 52); else if (t >= 49 && t <= 52) *type = NM_AIR_FC_MAKE_TYPE(NM_AIR_FC_UINT8, t - 48);
    else if (t >= 29 && t <= 32) *type = NM_AIR_FC_MAKE_TYPE(NM_AIR_FC_INT32, t - 28); else if (t >= 33 && t <= 36) *type = NM_AIR_FC_MAKE_TYPE(NM_AIR_FC_UINT32, t - 32);
    else if (t >= 3 && t <= 6) *type = NM_AIR_FC_MAKE_TYPE(NM_AIR_FC_FLOAT, t - 2); else return false;
    return true;
}
static Function *compile(const Shader &s, bool fragment) {
    auto had = gDone.find(s.key()); if (had != gDone.end()) return had->second.first ? &had->second.second : nullptr;
    auto &place = gDone[s.key()]; place.first = false;
    const nm::air::MtlbFunctionEntry *e = nullptr; for (auto &f : gArchive.functions) if (f.name == s.name) e = &f;
    if (!e) {gWhy = "no function " + s.name + " in the library"; return nullptr;}
    nm::air::AirModule m; string err; if (!nm::air::parse_air_bitcode(e->bitcode_ptr, e->bitcode_size, m, err) || !nm::air::parse_air_metadata(m, err)) {gWhy = s.name + ": " + err; return nullptr;}
    vector<NmAirFuncConstValue> v;
    for (auto &c : s.with) for (auto &w : m.func_constants) if (w.user_name == c.name) {
        NmAirFuncConstValue x{}; x.index = w.index; if (!airType(c.type, &x.type) || c.data.size() > sizeof x.data) {gWhy = s.name + ": constant type " + std::to_string(c.type); return nullptr;}
        x.size = c.data.size(); memcpy(x.data, c.data.data(), c.data.size()); v.push_back(x);
    }
    NmAirCompileRequest q{}; q.metallib_bytes = gLib.data(); q.metallib_size = gLib.size(); q.function_name = s.name.c_str(); q.func_constants = v.data(); q.func_constant_count = v.size();
    q.flags = NM_AIR_FLAG_ALLOW_FP16 | NM_AIR_FLAG_BINDLESS | NM_AIR_FLAG_TIER2_ARGBUF | NM_AIR_FLAG_SINGLE_SAMPLE | (fragment ? NM_AIR_FLAG_FS_DESC_SET_1 : 0);
    timespec t0, t1; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t0); Function &fn = place.second; const NmAirStatus st = nm_air_compile(gCompiler, &q, &fn._airCompiled); clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t1);
    gTimes += "TIME " + std::to_string((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000) + (gStart ? " start " : " later ") + s.name + " " + std::to_string(fn._airCompiled.ir3_byte_count) + "\n";
    if (st != NM_AIR_OK || !fn._airCompiled.ir3_byte_count) {gWhy = s.name + ": shader compiler says " + std::to_string((int)st) + " " + (fn._airCompiled.error_detail_utf8 ? fn._airCompiled.error_detail_utf8 : ""); return nullptr;}
    fn._name.UTF8String = strdup(s.name.c_str()); fn.fill(); place.first = true; return &fn;
}
static nm_v2_refusal::Refusal row(const Variant &x, const Pipeline &p, bool v, bool f) {   // what the phone's log would say
    nm_v2_refusal::Pipeline a{}; a.samples = p.d.rasterSampleCount; a.shader[0] = v; a.shader[1] = f; a.error = -5;
    for (int i = 0; i < 8; ++i) {a.colour[i] = p.d.colorAttachments[i].pixelFormat; a.colourKnown[i] = x.pixel(a.colour[i]) != NM_FMT_NONE;}
    for (int i = 0; i < 31; ++i) {a.vertex[i] = p.d.vertexDescriptor.attributes[i].format; a.vertexKnown[i] = x.vertex(a.vertex[i]) != NM_VTX_FMT_NONE;}
    return nm_v2_refusal::why(a);
}
static string build(const Variant &x, const Pipeline &p) {
    gWhy.clear(); gStandIn = 0; gStart = p.start; Function *v = compile(p.v, false), *f = v ? compile(p.f, true) : nullptr; NmV2RenderPipelineMrtExt made{};
    if (!v || !f || x.refused(p.d, v, f, &made)) {const auto r = row(x, p, v, f); return "refused: " + (gWhy.empty() ? "a shader that failed before" : gWhy) + " | row: why " + std::to_string(r.why) + " value " + std::to_string(r.value) + " where " + std::to_string(r.where);}
    if (gStandIn) return "a blend number that is not known: " + std::to_string(gStandIn - 1);
    NmAirVsFsLinkage link{}; const NmAirStatus st = nm_air_link_vs_fs(&v->_airCompiled.reflection, &f->_airCompiled.reflection, &link);
    if (st != NM_AIR_OK) return "refused: the shaders do not link, " + std::to_string((int)st);
    for (uint32_t i = 0; i < made.mrt_count; ++i) if (p.d.colorAttachments[i].pixelFormat && !made.mrts[i].pixel_format) return "a colour attachment got lost";
    return "";
}
int main(int argc, char **argv) {
    if (argc < 5) return 2;
    for (int i = 4; i < argc; ++i) {std::ifstream f(argv[i]); gTables.emplace_back(); for (unsigned n; f >> n;) gTables.back().push_back(n); if (gTables.back().size() != 1024) return 2;}
    std::ifstream list(argv[1]), lib(argv[2], std::ios::binary); const int workers = atoi(argv[3]); string line, err; vector<Pipeline> all; Shader *s = nullptr;
    gLib.assign(std::istreambuf_iterator<char>(lib), {}); if (!nm::air::parse_mtlb(gLib.data(), gLib.size(), false, gArchive, err)) {printf("FAIL library: %s\n", err.c_str()); return 1;}
    while (std::getline(list, line)) {
        std::istringstream in(line); string k; in >> k;
        if (k == "P") {all.emplace_back(); in >> all.back().name >> all.back().start; continue;}
        if (all.empty()) return 2;
        Pipeline &p = all.back(); size_t i = 0;
        if (k == "F") {string w; in >> w; s = w == "v" ? &p.v : &p.f; in >> s->name;}
        else if (k == "C") {Constant c; string h; in >> c.name >> c.type >> h; for (size_t j = 0; j + 1 < h.size(); j += 2) c.data.push_back(strtoul(h.substr(j, 2).c_str(), nullptr, 16)); s->with.push_back(c);}
        else if (k == "A") {in >> i; if (i >= 31) return 2; auto &a = p.d.vertexDescriptor.attributes[i]; p.d.vertexDescriptor.there = a.there = true; in >> a.format >> a.offset >> a.bufferIndex;}
        else if (k == "L") {in >> i; if (i >= 31) return 2; auto &a = p.d.vertexDescriptor.layouts[i]; p.d.vertexDescriptor.there = a.there = true; in >> a.stride >> a.stepFunction >> a.stepRate;}
        else if (k == "K") {in >> i; if (i >= 8) return 2; auto &a = p.d.colorAttachments[i]; a.there = true; in >> a.pixelFormat >> a.writeMask >> a.isBlendingEnabled >> a.rgbBlendOperation >> a.alphaBlendOperation
                >> a.sourceRGBBlendFactor >> a.destinationRGBBlendFactor >> a.sourceAlphaBlendFactor >> a.destinationAlphaBlendFactor;}
        else if (k != "E") return 2;
        if (!in) {printf("FAIL list line: %s\n", line.c_str()); return 2;}
    }
    vector<pid_t> kids; fflush(stdout);
    for (int w = 0; w < workers; ++w) {
        const pid_t pid = fork(); if (pid) {kids.push_back(pid); continue;}
        if (nm_air_compiler_create(NM_AIR_CHIP_ADRENO_810, &gCompiler) != NM_AIR_OK) _exit(3);
        string out; std::map<string, size_t> turn;                                     // the pipelines of one fragment shader stay together, so it is compiled once
        for (size_t i = 0; i < all.size(); ++i) {
            if (turn.emplace(all[i].f.key(), turn.size()).first->second % workers != (size_t)w) continue;
            for (auto &x : kVariants) {
                Pipeline p = all[i]; if (x.changed && !i) p.d.colorAttachments[0].pixelFormat = 549;
                const string bad = build(x, p); out += string(bad.empty() ? "OK " : "BAD ") + x.name + (p.start ? " start " : " later ") + p.name + " " + bad + "\n";
            }
        }
        out += gTimes; fputs(out.c_str(), stdout); fflush(stdout); _exit(0);
    }
    bool ok = true; for (pid_t p : kids) {int st; waitpid(p, &st, 0); if (st) {printf("FAIL a worker ended with %d\n", st); ok = false;}}
    printf("DONE %zu\n", all.size()); return !ok;
}
