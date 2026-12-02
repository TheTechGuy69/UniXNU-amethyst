// SPDX-License-Identifier: BSD-2-Clause-Patent
// G7f-0 (PLAN-gpu-G7f.md section 3): read only. Looks the add-on's two CDHashes and two controls up in the static trust cache with the
// kernel's own lookup (the one AMFI uses), and copies the kernel's add-on install and mount counters. No device access, no write anywhere.
// In the G7f-0 archive only; the probe calls it through a weak reference (absent = G7e-1b unchanged). check-gpu-chain.cpp stands in for it.
#include <stdint.h>
extern "C" {
#include "AmethystGpuG7d.h"
uint32_t pmap_lookup_in_static_trust_cache(const uint8_t cdhash[20]);
extern volatile int native_gpu_addon_files, native_gpu_addon_written, native_gpu_addon_same, native_gpu_addon_failed, native_gpu_addon_error;
extern volatile int native_gpu_addon_stage, native_gpu_addon_status, native_gpu_addon2_stage, native_gpu_addon2_status;
extern volatile int native_gpu_addon3_stage, native_gpu_addon3_status;

void amethyst_gpu_g7h_trust(struct ag7h_trust *t) {
    static const uint8_t vulkan[20] = AG7H_VULKAN, metal[20] = AG7H_METAL, apple[20] = AG7H_APPLE, absent[20] = AG7H_ABSENT;
    t->ran = 1;
    t->apple = pmap_lookup_in_static_trust_cache(apple);
    t->vulkan = pmap_lookup_in_static_trust_cache(vulkan);
    t->metal = pmap_lookup_in_static_trust_cache(metal);
    t->absent = pmap_lookup_in_static_trust_cache(absent);
    t->files = native_gpu_addon_files; t->written = native_gpu_addon_written; t->same = native_gpu_addon_same;
    t->failed = native_gpu_addon_failed; t->error = native_gpu_addon_error;
    t->stage = native_gpu_addon_stage; t->status = native_gpu_addon_status;
    t->stage2 = native_gpu_addon2_stage; t->status2 = native_gpu_addon2_status;
    t->stage3 = native_gpu_addon3_stage; t->status3 = native_gpu_addon3_status;
}
}
