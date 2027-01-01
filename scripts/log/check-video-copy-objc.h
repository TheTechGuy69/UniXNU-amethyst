// SPDX-License-Identifier: BSD-2-Clause-Patent
// Stand-ins for what patch 0009's Objective-C++ touches, so that the compiler reads that code here as Objective-C++ with ARC (check-video-copy.py). Declarations only.
#include <atomic>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <mutex>
#include <unistd.h>
#include "native_metal/command_batch.h"
#include "native_metal/resource_contract.h"
#include "NativeMetalV2FFI.h"
#include "air_to_nir/air_to_nir_cabi.h"
#include "pm4_a740/descriptors_a740.h"
#include "NMV2Picture.h"
#include "NMV2VideoCopy.h"
typedef unsigned long NSUInteger; typedef signed char BOOL; typedef int IOReturn; typedef struct __IOSurface *IOSurfaceRef;
#define nil nullptr
#define NM_V2_HAS_AIR_COMPILER 1
#define NMV2_AIR_COMPILER_LOCK(st) if (std::lock_guard<std::mutex> nmv2Held((st)->_airCompilerLock); true)
constexpr BOOL YES = 1, NO = 0; constexpr IOReturn kIOReturnSuccess = 0; constexpr uint32_t kIOSurfaceLockReadOnly = 1;
uint32_t IOSurfaceGetPixelFormat(IOSurfaceRef); uint32_t IOSurfaceGetSeed(IOSurfaceRef); IOReturn IOSurfaceLock(IOSurfaceRef, uint32_t, uint32_t *); IOReturn IOSurfaceUnlock(IOSurfaceRef, uint32_t, uint32_t *); void *IOSurfaceGetBaseAddress(IOSurfaceRef); size_t IOSurfaceGetAllocSize(IOSurfaceRef);
enum MTLPixelFormat : NSUInteger {MTLPixelFormatBGRA8Unorm = 80}; enum MTLTextureUsage : NSUInteger {MTLTextureUsageShaderRead = 1, MTLTextureUsageShaderWrite = 2, MTLTextureUsageRenderTarget = 4};
__attribute__((objc_root_class)) @interface NSObject - (id)copy; @end
@interface NSCondition : NSObject - (void)lock; - (void)unlock; @end
@interface NSData : NSObject @property(readonly) NSUInteger length; @property(readonly) const void *bytes; + (NSData *)dataWithBytes:(const void *)b length:(NSUInteger)n; @end
@interface MTLTextureDescriptor : NSObject @property MTLPixelFormat pixelFormat; @property NSUInteger width, height; @property MTLTextureUsage usage; @end
@interface NMV2ShaderBinarySlab : NSObject @end
struct NMV2PhysRange {uint32_t iosurfaceId; uint64_t relOffset, byteExtent;};
@interface NMV2IoSurfaceRoot : NSObject {@public NmV2ResourceInfo _res;} @end
@interface NMV2IoSurfaceShadowRoot : NSObject {@public NmV2ResourceInfo _res; IOSurfaceRef _iosurface; NMV2PhysRange _physRange; size_t _origBpr, _planeHeight, _lastRowCopyBytes; uint32_t _shadowBpr; BOOL _shadowHasValidData; uint32_t _lastSyncedSeed;} @end
uint64_t nm_v2_uptime_ns(void); uint64_t nm_v2_fence_wait_timeout_ns(void); uint64_t nm_v2_air_compiler_idle_teardown_ns(void); void nm_v2_diag_logf(const char *, ...);
void nm_v2_tell_picture(NmV2Device *, const nm_v2_shader_note::Note &); extern nm_v2_picture::Teller gNmV2Pictures;
