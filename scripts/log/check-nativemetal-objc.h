// SPDX-License-Identifier: BSD-2-Clause-Patent
// Stand-ins for the few Apple classes that patch 0007's Objective-C++ touches, so that the compiler reads that code here (check-nativemetal.py). Declarations only.
#include <atomic>
#include <cstdint>
#include "native_metal/command_batch.h"
#include "NMV2IPadOS17.h"
#include "NMV2RefusalNote.h"
typedef unsigned long NSUInteger;
typedef signed char BOOL;
#define nil nullptr
__attribute__((objc_root_class)) @interface NSObject
+ (Class)class;
- (BOOL)isKindOfClass:(Class)c;
@end
@interface NSString : NSObject @end
@interface NSArray : NSObject @end
@interface NSError : NSObject @property(readonly) long code; @end
@interface NSData : NSObject @property(readonly) NSUInteger length; @end
typedef enum : NSUInteger {MTLPixelFormatInvalid} MTLPixelFormat;
typedef enum : NSUInteger {MTLVertexFormatInvalid} MTLVertexFormat;
typedef enum : NSUInteger {MTLPipelineOptionNone} MTLPipelineOption;
@protocol MTLFunction @end
@protocol MTLRenderPipelineState @end
@protocol MTLComputePipelineState @end
@interface Colour : NSObject @property MTLPixelFormat pixelFormat; @end
@interface Colours : NSObject - (Colour *)objectAtIndexedSubscript:(NSUInteger)i; @end
@interface Attribute : NSObject @property MTLVertexFormat format; @end
@interface Attributes : NSObject - (Attribute *)objectAtIndexedSubscript:(NSUInteger)i; @end
@interface MTLVertexDescriptor : NSObject @property(readonly) Attributes *attributes; @end
@interface MTLRenderPipelineDescriptor : NSObject
@property(readonly) Colours *colorAttachments; @property MTLVertexDescriptor *vertexDescriptor; @property NSUInteger rasterSampleCount; @property id<MTLFunction> vertexFunction, fragmentFunction;
@end
@interface MTLComputePipelineDescriptor : NSObject @property id<MTLFunction> computeFunction; @property id linkedFunctions; @property NSArray *preloadedLibraries; @property NSString *label; @end
@interface MTLComputePipelineReflection : NSObject @end
typedef MTLComputePipelineReflection *__autoreleasing MTLAutoreleasedComputePipelineReflection;
struct NmV2Device;
@interface NMV2DeviceState : NSObject {@public NmV2Device *_dev;} @end
@interface NMV2Function : NSObject {@public NSData *_ir3Bytecode;} @end
@interface NMV2ComputePipelineState : NSObject <MTLComputePipelineState> @property(readonly) MTLComputePipelineReflection *reflection; @end
extern "C" int32_t nm_v2_device_note_shader(NmV2Device *, const uint32_t *, uint32_t);
uint16_t nm_v2_map_mtl_pixel_format(uint64_t);
uint32_t nm_v2_map_vertex_format(MTLVertexFormat);
NSError *nm_make_error(int, NSString *);
NMV2DeviceState *nm_v2_state(id);
extern std::atomic<uint32_t> gNmV2WebSourceLibraries;
struct NMV2WebStep {NMV2WebStep(const char *, std::atomic<bool> &, bool); void done(bool);};
struct NMV2WebTotal {explicit NMV2WebTotal(const char *);};
constexpr int NM_V2_ERR_INVALID_ARG = -1;
@interface Device : NSObject
- (id<MTLComputePipelineState>)_newComputePipelineStateWithFunction:(id<MTLFunction>)f linkedFunctions:(id)l preloadedLibraries:(NSArray *)p label:(NSString *)n error:(NSError **)e;
- (id<MTLRenderPipelineState>)_nmV2RenderPipelineStateWithDescriptor:(MTLRenderPipelineDescriptor *)d error:(NSError **)e;
@end
