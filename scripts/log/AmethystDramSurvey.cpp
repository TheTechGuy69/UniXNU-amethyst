// SPDX-License-Identifier: BSD-2-Clause-Patent
// D0 survey (~/unixnu/PLAN-dram-map-D-2026-12-03.md sections 7-9): log only, gated by amethyst-dram-map=1; it changes nothing.
// Called from the live hold's 10 s dump (AmethystGpuLive.cpp amethyst_gpu_g7i_diag, which holds a weak empty default, so every other stage
// built from the same sources behaves as before). Once: the kernel's view of physical memory and the UEFI map DarwinBoot copied into
// /chosen/amethyst-uefi-memory-map (UefiMapRecord.h: 32-byte header, 24-byte records). At the first call and at t >= 60 and t >= 300 s of
// the hold: the page counters and the compressor's read-only counters (owner decision 3: counters only).
// check-dram-map.py reads these lines on the host.
#include <IOKit/IOLib.h>
#include <IOKit/IORegistryEntry.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSData.h>
#include <stdint.h>

// mem_size, mem_actual, max_mem and sane_size (arm_vm_init.c) are declared by the kernel headers (mach/vm_param.h).
extern "C" {
extern unsigned long gPhysBase, gPhysSize;           // osfmk/mach/arm/vm_param.h
extern uint64_t vm_first_phys, vm_last_phys;         // pmap_paddr_t, pmap.c
extern uint32_t vm_page_pages;                       // vm_resident.c: pages the VM manages
extern int vm_compressor_mode;                       // vm_compressor.c
extern uint32_t c_segment_count;
extern uint32_t c_segment_pages_compressed;
extern int64_t c_segment_compressed_bytes;
extern unsigned int vm_page_wire_count, vm_page_free_count, vm_page_active_count, vm_page_inactive_count, vm_page_speculative_count;
extern unsigned int memorystatus_available_pages;
void amethyst_dram_survey(unsigned t);
}

static unsigned d0MiB(unsigned pages) {return static_cast<unsigned>((static_cast<uint64_t>(pages) * page_size) >> 20);}
static uint64_t d0Get(const uint8_t *p, unsigned n) {
    uint64_t v = 0;
    for (unsigned i = 0; i < n; ++i) v |= static_cast<uint64_t>(p[i]) << (8 * i);
    return v;
}

static void d0Pages(unsigned t) {
    IOLog("AMETHYST D0: pages t=%u s (MiB): wired %u free %u active %u inactive %u speculative %u; available pages %u; compressor mode %d "
          "segments %u compressed pages %u bytes %llu\n", t, d0MiB(vm_page_wire_count), d0MiB(vm_page_free_count), d0MiB(vm_page_active_count),
          d0MiB(vm_page_inactive_count), d0MiB(vm_page_speculative_count), memorystatus_available_pages, vm_compressor_mode, c_segment_count,
          c_segment_pages_compressed, static_cast<unsigned long long>(c_segment_compressed_bytes));
}

static void d0Map() {
    IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
    if (!chosen) {IOLog("AMETHYST D0: uefi map: no /chosen\n"); return;}
    OSData *data = OSDynamicCast(OSData, chosen->getProperty("amethyst-uefi-memory-map"));
    const uint8_t *p = data ? static_cast<const uint8_t *>(data->getBytesNoCopy()) : nullptr;
    const unsigned length = data ? data->getLength() : 0;
    if (!p || length < 32) IOLog("AMETHYST D0: uefi map: absent\n");
    else if (p[0] != 'U' || p[1] != 'M' || p[2] != 'A' || p[3] != 'P') IOLog("AMETHYST D0: uefi map: placeholder not filled (%u bytes; loader without D0)\n", length);
    else {
        const unsigned version = static_cast<unsigned>(d0Get(p + 4, 4)), written = static_cast<unsigned>(d0Get(p + 8, 4)), total = static_cast<unsigned>(d0Get(p + 12, 4));
        const unsigned room = (length - 32) / 24, n = written < room ? written : room;
        IOLog("AMETHYST D0: uefi map: version %u records %u of %u window %llx bytes %llx\n", version, n, total,
              static_cast<unsigned long long>(d0Get(p + 16, 8)), static_cast<unsigned long long>(d0Get(p + 24, 8)));
        for (unsigned i = 0; i < n; ++i) {
            const uint8_t *r = p + 32 + 24 * i;
            IOLog("AMETHYST D0: uefi %u: type %u start %llx pages %llx\n", i, static_cast<unsigned>(d0Get(r, 4)),
                  static_cast<unsigned long long>(d0Get(r + 8, 8)), static_cast<unsigned long long>(d0Get(r + 16, 8)));
        }
    }
    chosen->release();
}

void amethyst_dram_survey(unsigned t) {
    static int enabled = -1;
    static unsigned stage;   // 0 nothing printed, 1 boot block, 2 after 60 s, 3 after 300 s
    if (enabled < 0) {unsigned v = 0; enabled = PE_parse_boot_argn("amethyst-dram-map", &v, sizeof v) && v == 1;}
    if (!enabled || stage >= 3) return;
    if (stage == 0) {
        IOLog("AMETHYST D0: kernel gPhysBase %lx gPhysSize %lx mem_size %lx mem_actual %llx max_mem %llx sane_size %llx vm_first_phys %llx "
              "vm_last_phys %llx vm_page_pages %u page %lu\n", gPhysBase, gPhysSize, mem_size, static_cast<unsigned long long>(mem_actual),
              static_cast<unsigned long long>(max_mem), static_cast<unsigned long long>(sane_size), static_cast<unsigned long long>(vm_first_phys),
              static_cast<unsigned long long>(vm_last_phys), vm_page_pages, page_size);
        d0Map();
        d0Pages(t);
        stage = 1;
    }
    if (stage == 1 && t >= 60) {d0Pages(t); stage = 2;}
    if (stage == 2 && t >= 300) {d0Pages(t); IOLog("AMETHYST D0: survey done\n"); stage = 3;}
}
