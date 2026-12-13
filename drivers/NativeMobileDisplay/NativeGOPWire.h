// SPDX-License-Identifier: BSD-2-Clause-Patent
// Actual firmware scanout transfer, not a compositor or hardware vblank ABI.
#pragma once
#include <stdint.h>
enum { NGP_BGRX8888=1,NGP_VERSION=1 };
struct NGPMode {uint32_t version,format;uint64_t width,height,stride,bytes;};
struct NGPPresent {uint64_t address,bytes;uint32_t width,height,stride,format;};
struct NGPTransfer {uint64_t sequence,bytes;};
// GPU hand-off (boot-arg sheng-fb-gpu=1): the display driver offers a finished frame instead of copying it. A privileged client waits for it
// (selector 2: the frame's pages are mapped read/write into the caller, at address), lets the GPU copy it into the scanout mapping (client
// memory type 1, writable) and then completes it (selector 3), which retires the swap. Nothing here copies pixels.
enum { NGP_METHOD_MODE=0,NGP_METHOD_PRESENT=1,NGP_METHOD_WAIT_SWAP=2,NGP_METHOD_COMPLETE_SWAP=3,NGP_MEMORY_SCANOUT_RW=1 };
struct NGPWait {uint64_t timeout_ms;};
struct NGPSwap {uint64_t sequence,address,bytes,stride;uint32_t width,height,format,reserved;};
struct NGPComplete {uint64_t sequence;uint32_t status,reserved;};
static_assert(sizeof(NGPWait)==8 && sizeof(NGPSwap)==48 && sizeof(NGPComplete)==16,"GOP hand-off ABI");
static_assert(sizeof(NGPMode)==40 && sizeof(NGPPresent)==32 && sizeof(NGPTransfer)==16,"GOP transfer ABI");
// G8b-2 (UniXNU-amethyst PLAN-gpu-G8.md §13.8): NGPComplete.reserved carries the client's timing of the frame, four 8-bit codes (0: not
// measured): bits 0-7 the wait for the frame's own rendering (in flight), 8-15 the import of its pages, 16-23 encode + commit, 24-31 the
// GPU's copy (waitUntilCompleted). Code c: 1..128 = (c-1)*100 us, 129..254 = 12.8 ms + (c-129) ms, 255 = 138.8 ms or more.
// A completion answered NGP_STALE (kIOReturnNotFound) is a frame the presenter no longer holds (dropped or replaced): the client keeps serving.
#define NGP_STALE 0xe00002f0u
static inline uint32_t ngp_time_code(uint64_t us) {
    if (us < 12800u) return 1u + (uint32_t)(us / 100u);
    if (us < 138800u) return 129u + (uint32_t)((us - 12800u) / 1000u);
    return 255u;
}
static inline uint64_t ngp_time_us(uint32_t code) {
    code &= 255u;
    if (!code) return 0;
    if (code <= 128u) return (uint64_t)(code - 1u) * 100u;
    return 12800u + (uint64_t)(code - 129u) * 1000u;
}
static inline uint32_t ngp_timing(uint64_t inflight_us, uint64_t import_us, uint64_t encode_us, uint64_t gpu_us) {
    return ngp_time_code(inflight_us) | ngp_time_code(import_us) << 8 | ngp_time_code(encode_us) << 16 | ngp_time_code(gpu_us) << 24;
}
