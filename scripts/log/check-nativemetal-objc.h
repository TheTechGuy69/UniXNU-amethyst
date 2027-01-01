// SPDX-License-Identifier: BSD-2-Clause-Patent
// Stand-ins for the few Apple classes that patch 0007's Objective-C++ touches, so that the compiler reads that code here (check-nativemetal.py). Declarations only.
#include <atomic>
#include <cstdint>
#include "native_metal/command_batch.h"
#include "NativeMetalV2FFI.h"
#include "air_to_nir/air_to_nir_cabi.h"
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
@interface NMV2DeviceState : NSObject {@public NmV2Device *_dev; NmV2DeviceInfo _devInfo; NmAirCompiler *_airCompiler; uint64_t _airCompilerLastUseNs;} @end
@interface NMV2Function : NSObject {@public NSData *_ir3Bytecode;} @end
@interface NMV2ComputePipelineState : NSObject <MTLComputePipelineState> @property(readonly) MTLComputePipelineReflection *reflection; @end
uint16_t nm_v2_map_mtl_pixel_format(uint64_t);
uint32_t nm_v2_map_vertex_format(MTLVertexFormat);
NSError *nm_make_error(int, NSString *);
NMV2DeviceState *nm_v2_state(id);
extern std::atomic<uint32_t> gNmV2WebSourceLibraries;
struct NMV2WebStep {NMV2WebStep(const char *, std::atomic<bool> &, bool); void done(bool);};
struct NMV2WebTotal {explicit NMV2WebTotal(const char *);};
// 0008, video colours
#include <dlfcn.h>
#include <cstring>
#include "NMV2Picture.h"
#include "NMV2VideoCopy.h"
extern nm_v2_video_copy::Budget gNmV2VideoCopies;   // 0009
#include "native_metal/resource_contract.h"
typedef struct __IOSurface *IOSurfaceRef;
uint32_t IOSurfaceGetPixelFormat(IOSurfaceRef); size_t IOSurfaceGetPlaneCount(IOSurfaceRef); size_t IOSurfaceGetWidth(IOSurfaceRef); size_t IOSurfaceGetHeight(IOSurfaceRef);
uint64_t nm_v2_uptime_ns(void);
#define NMV2_LOCK(x)
#define NMV2_AIR_COMPILER_LOCK(x)
constexpr BOOL YES = 1, NO = 0;
@interface NSMutableArray : NSArray - (void)addObject:(id)o; @end
@interface MTLTextureDescriptor : NSObject @property MTLPixelFormat pixelFormat; @end
@interface NMV2Buffer : NSObject {@public NmV2ResourceInfo _res;} @end
@interface NMV2TransientBO : NSObject {@public NmV2ResourceInfo _res;} @end
@interface NMV2Texture : NSObject {@public NMV2Texture *_parentTexture; IOSurfaceRef _iosurface; NSUInteger _iosurfacePlane; MTLTextureDescriptor *_desc; uint16_t _nmPixelFormat, _ycbcrCscFmt;} @end
@interface NMV2CommandBuffer : NSObject {@public NSMutableArray *_retainedObjects;} @end
@interface NMV2RenderPipelineState : NSObject {@public uint32_t _fsVideoMatrixBuffer; uint64_t _fsUsedTexSlotMaskLo;} @end
struct NMV2RenderSlotTable {__unsafe_unretained NMV2Buffer *fragmentBuffers[31]; __unsafe_unretained NMV2TransientBO *fragmentTransientBuffers[31]; uint64_t fragmentOffsets[31], fragmentSizes[31]; __unsafe_unretained NMV2Texture *fragmentTextures[128];};
struct NMV2PictureUndo;
@interface NMV2RenderCommandEncoder : NSObject {@public NMV2RenderSlotTable *_slots; NMV2CommandBuffer *_cmdBuf; NMV2RenderPipelineState *_pipeline; uint64_t _fsTexMaskLo; uint32_t _fsDirtyBufMask;} @end
NMV2DeviceState *nm_v2_cb_device_state(NMV2CommandBuffer *);
NMV2TransientBO *nm_v2_alloc_pooled_staging_bo_state(NMV2DeviceState *, const void *, size_t, size_t, BOOL);
BOOL nm_v2_cb_data_arena_slice_fast(__unsafe_unretained NMV2CommandBuffer *, const void *, size_t, size_t, __unsafe_unretained NMV2TransientBO **, uint64_t *);
@interface Device : NSObject
- (id<MTLComputePipelineState>)_newComputePipelineStateWithFunction:(id<MTLFunction>)f linkedFunctions:(id)l preloadedLibraries:(NSArray *)p label:(NSString *)n error:(NSError **)e;
- (id<MTLRenderPipelineState>)_nmV2RenderPipelineStateWithDescriptor:(MTLRenderPipelineDescriptor *)d error:(NSError **)e;
@end
