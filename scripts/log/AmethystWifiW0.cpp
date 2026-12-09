// SPDX-License-Identifier: BSD-2-Clause-Patent
// Wi-Fi W0a (PLAN-wifi.md sections 5, 10, 12, 19 N3a, 21): read-only detection survey of what the WCN6750 / WPSS path needs, logged as
// "AMETHYST WIFI: w0 ..." rows. Gate: amethyst-wifi=1 (absent or another value: nothing runs). It runs once, in its own thread, 60 s after
// the touch snapshot starts (the home screen is up by then), and exits.
//
// What it does, and the only stores it makes:
//  - Every MMIO window is mapped kIOMapReadOnly (a stray store faults instead of writing), except the SPMI observer, whose per-APID
//    command register is the read protocol (owner decision 12.1): one EXT_READL command store per register read, for exactly two
//    peripherals found by the read-only APID map: PMK8550 GPIO5 (ppid 0x0bc, the WCN sleep clock) and PMR735B GPIO1 (ppid 0x588, the S1J
//    enable), registers 0x08 0x40 0x41 0x42 0x44 0x46 (the read half of asteroids AsteroidsWifi.cpp pmicGpio, wifi-sleepclk=2). An
//    unknown or ambiguous APID is skipped and logged. No PMIC write command exists in this file (AmethystSpmiRead.h has none).
//  - No SMEM allocation, no TCSR mutex, no SMP2P write, no QMP send, no IPCC, no RPMh, no SCM/PAS, no TLMM write, no SMMU write.
// Sources (read halves only, ported): asteroids filipnavara/UniXNU-asteroids 699a7b7 package/QcomSmem.c (qcom_smem_partition,
// walk_uncached, qcom_smem_find) and QcomSmp2p.c (check_in, find_in, in_value), WpssProbe.cpp wlanEnable() decode (TLMM 44: config
// bit 9 output enable, in/out bit 1 level), AsteroidsWifi.cpp pmicGpio register list. BSD-2-Clause-Patent.
// Deferred to W0b (its own boot): the modem partition FAT listing, the wpss.mdt parse and the firmware SHA-256 pins (R6/R7; the owner's
// section 11 listing does not exist yet), and the host-side compile/layout checks.
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>
#include "AmethystSpmiRead.h"
#include "AmethystWifiW0.h"
#include "QcomRpmh.h"

namespace {
uint32_t gReads;        // MMIO and SPMI register reads
uint32_t gSpmiCmds;     // SPMI observer read commands (the only stores)

uint32_t ld(uintptr_t a) {uint32_t v; __asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(a) : "memory"); ++gReads; return v;}

struct RoMap {
    IOMemoryMap *map = nullptr; uintptr_t va = 0;
    bool open(uint64_t pa, uint64_t bytes) {
        IODeviceMemory *m = IODeviceMemory::withRange(pa, bytes);
        if (!m) return false;
        map = m->map(kIOMapAnywhere | kIOMapInhibitCache | kIOMapReadOnly);
        m->release();
        va = map ? map->getVirtualAddress() : 0;
        return va && map->getLength() >= bytes;
    }
    ~RoMap() {if (map) map->release();}
};

// ---- R1 SMEM (AmethystWifiW0.h aw0_smem_*: read halves of asteroids QcomSmem.c) on the read-only window
uint32_t smemRd(void *ctx, uint32_t at) {return ld(reinterpret_cast<uintptr_t>(ctx) + at);}
// A missing item is not retried; a corrupt one (a remote allocation in progress) 3 times, 10 ms apart.
int smemFindRetry(void *c, const AW0Part &p, uint16_t item, uint32_t *off, uint32_t *size) {
    int rc = aw0_smem_find(c, smemRd, &p, item, off, size);
    for (unsigned i = 0; rc == -4 && i < 3; ++i) {IOSleep(10); rc = aw0_smem_find(c, smemRd, &p, item, off, size);}
    return rc;
}

void surveySmem(int &verdict) {
    RoMap m;
    if (!m.open(AW0_SMEM_BASE, AW0_SMEM_BYTES)) {IOLog("AMETHYST WIFI: w0 smem map failed\n"); verdict = -301; return;}
    void *s = reinterpret_cast<void *>(m.va);
    AW0Part wp{}, gp{};
    uint32_t tocCount = 0;
    const int rw = aw0_smem_partition(s, smemRd, AW0_SMEM_BYTES, AW0_HOST_APPS, AW0_HOST_WPSS, &wp, &tocCount);
    const int rg = aw0_smem_partition(s, smemRd, AW0_SMEM_BYTES, AW0_HOST_GLOBAL, AW0_HOST_GLOBAL, &gp, nullptr);
    if (rw == -1) {IOLog("AMETHYST WIFI: w0 smem toc invalid\n"); if (verdict == 1) verdict = -302; return;}
    char items[160]; size_t at = 0; items[0] = 0;
    const uint16_t list[] = {478, 479, 480, 616, 617};
    uint32_t off617 = 0, size617 = 0; int rc617 = -7;
    for (uint16_t item : list) {
        uint32_t off = 0, size = 0; int rc = -2;
        if (!rw) rc = smemFindRetry(s, wp, item, &off, &size);
        if (rc == -7 && !rg) rc = smemFindRetry(s, gp, item, &off, &size);   // a global item is a finding too
        if (item == 617) {rc617 = rc; off617 = off; size617 = size;}
        int n = rc == 0 ? snprintf(items + at, sizeof items - at, " %u=%u", item, size)
                        : snprintf(items + at, sizeof items - at, " %u=%s", item, rc == -7 ? "-" : rc == -4 ? "corrupt" : "nopart");
        if (n > 0 && (size_t)n < sizeof items - at) at += (size_t)n;
    }
    IOLog("AMETHYST WIFI: w0 smem toc=v1 n=%u part apps-wpss=%s global=%s items%s\n", tocCount,
          rw == 0 ? "ok" : rw == -2 ? "missing" : "bad", rg == 0 ? "ok" : rg == -2 ? "missing" : "bad", items);
    // SMP2P item 617 (WPSS -> APPS): what a previous boot or the bootloader left (asteroids QcomSmp2p.c check_in / find_in / in_value)
    if (rc617 || size617 < 20) {IOLog("AMETHYST WIFI: w0 smp2p617 absent (WPSS never brought up its outbound state this power cycle)\n"); return;}
    const uint32_t magic = smemRd(s, off617), ver = smemRd(s, off617 + 4), pids = smemRd(s, off617 + 8), counts = smemRd(s, off617 + 12);
    const unsigned valid = counts >> 16, total = counts & 0xffff;
    const bool ok = magic == AW0_SMP2P_MAGIC && (ver & 0xff) == 1 && total <= 16 && valid <= total && 20 + 20 * valid <= size617;
    IOLog("AMETHYST WIFI: w0 smp2p617 magic=%08x ver=%x pids=%08x entries=%u/%u%s\n", magic, ver, pids, valid, total, ok ? "" : " (invalid)");
    if (!ok) return;
    for (unsigned i = 0; i < valid; ++i) {
        char name[17]; uint32_t w[4];
        for (unsigned k = 0; k < 4; ++k) w[k] = smemRd(s, off617 + 20 + 20 * i + 4 * k);
        memcpy(name, w, 16); name[16] = 0;
        for (unsigned k = 0; k < 16; ++k) if (name[k] && (name[k] < 0x20 || name[k] > 0x7e)) name[k] = '?';
        const uint32_t value = smemRd(s, off617 + 20 + 20 * i + 16);
        IOLog("AMETHYST WIFI: w0 smp2p617 entry %u %s=%08x%s\n", i, name, value,
              !strcmp(name, "slave-kernel") ? aw0_slave_kernel_text(value) : "");
    }
}

// ---- R2 cmd-db: the rails and ARCs the WPSS/WCN need (copy, then qcom_cmd_db_find)
void surveyCmdDb(int &verdict) {
    RoMap m;
    if (!m.open(AW0_CMD_DB_BASE, AW0_CMD_DB_BYTES)) {IOLog("AMETHYST WIFI: w0 cmddb map failed\n"); if (verdict == 1) verdict = -301; return;}
    uint8_t *copy = static_cast<uint8_t *>(IOMallocData(AW0_CMD_DB_BYTES));
    if (!copy) {IOLog("AMETHYST WIFI: w0 cmddb no memory\n"); return;}
    for (uint32_t i = 0; i < AW0_CMD_DB_BYTES / 4; ++i) {uint32_t w = ld(m.va + 4 * i); memcpy(copy + 4 * i, &w, 4);}
    char line[240]; size_t at = 0; line[0] = 0;
    bool haveCx = false, haveMx = false;
    for (unsigned i = 0; i < AW0_RAIL_COUNT; ++i) {
        QcomRpmhResource r{};
        const int rc = qcom_cmd_db_find(copy, AW0_CMD_DB_BYTES, aw0_rails[i], &r);
        if (!rc && !strcmp(aw0_rails[i], "cx.lvl")) haveCx = true;
        if (!rc && !strcmp(aw0_rails[i], "mx.lvl")) haveMx = true;
        int n = rc ? snprintf(line + at, sizeof line - at, " %s=-", aw0_rails[i])
                   : snprintf(line + at, sizeof line - at, " %s=%x/%u", aw0_rails[i], r.address, r.level_count);
        if (n > 0 && (size_t)n < sizeof line - at) at += (size_t)n;
    }
    IOFreeData(copy, AW0_CMD_DB_BYTES);
    IOLog("AMETHYST WIFI: w0 cmddb%s\n", line);
    if ((!haveCx || !haveMx) && verdict == 1) verdict = -303;
}

// ---- R3 AOSS QMP message RAM: magic, version, channel-up words (no send engine)
void surveyAoss(int &verdict) {
    RoMap m;
    if (!m.open(AW0_AOSS_BASE, 0x1000)) {IOLog("AMETHYST WIFI: w0 aoss map failed\n"); if (verdict == 1) verdict = -301; return;}
    IOLog("AMETHYST WIFI: w0 aoss magic=%08x ver=%08x up=%08x %08x %08x %08x\n", ld(m.va), ld(m.va + 4), ld(m.va + 0x0c), ld(m.va + 0x14),
          ld(m.va + 0x24), ld(m.va + 0x2c));
}

// ---- R4 apps SMMU: the SMRs that match WLAN streams 0x1400/0x1401, their S2CR and bank; free SMRs (plain LDR only: Gunyah)
void surveySmmu(int &verdict) {
    RoMap m;
    if (!m.open(AW0_SMMU_BASE, AW0_SMMU_BYTES)) {IOLog("AMETHYST WIFI: w0 smmu map failed\n"); if (verdict == 1) verdict = -301; return;}
    const uint32_t id0 = ld(m.va + 0x20), id1 = ld(m.va + 0x24);
    const unsigned count = id0 & 255, banks = id1 & 255, pages = 1u << (((id1 >> 28) & 7) + 1);
    if (!(id0 & (1u << 27)) || (id1 >> 31) || !count || count > 128 || !banks || banks > 128 || (pages + banks) * 4096u > AW0_SMMU_BYTES) {
        IOLog("AMETHYST WIFI: w0 smmu geometry unsupported id0=%08x id1=%08x\n", id0, id1); return;
    }
    unsigned freeSmr = 0;
    for (unsigned slot = 0; slot < count; ++slot) if (!(ld(m.va + 0x800 + 4 * slot) & 0x80000000u)) ++freeSmr;
    static const unsigned kStreams[2] = {0x1400u, 0x1401u};
    for (unsigned stream : kStreams) {
        unsigned matches = 0;
        for (unsigned slot = 0; slot < count; ++slot) {
            const uint32_t smr = ld(m.va + 0x800 + 4 * slot);
            if (!aw0_smr_matches(smr, stream)) continue;
            ++matches;
            const uint32_t s2cr = ld(m.va + 0xc00 + 4 * slot);
            const unsigned bank = s2cr & 255, type = (s2cr >> 16) & 3;
            if (type == 0 && bank < banks) {
                const uintptr_t cb = m.va + (pages + bank) * 4096u;
                IOLog("AMETHYST WIFI: w0 smmu sid=%x slot=%u smr=%08x s2cr=%08x bank=%u sctlr=%08x cbar=%08x ttbr0=%08x%08x fsr=%08x\n", stream,
                      slot, smr, s2cr, bank, ld(cb), ld(m.va + 0x1000 + 4 * bank), ld(cb + 0x24), ld(cb + 0x20), ld(cb + 0x58));
            } else {
                IOLog("AMETHYST WIFI: w0 smmu sid=%x slot=%u smr=%08x s2cr=%08x (%s)\n", stream, slot, smr, s2cr,
                      type == 1 ? "bypass" : type == 2 ? "fault" : "bank out of range");
            }
        }
        if (!matches) IOLog("AMETHYST WIFI: w0 smmu sid=%x no smr (unrouted)\n", stream);
    }
    IOLog("AMETHYST WIFI: w0 smmu id0=%08x smrs=%u banks=%u free_smr=%u\n", id0, count, banks, freeSmr);
}

// ---- R5 TLMM: WL_EN 44, SW_CTRL 45, BT_EN 53 (config +0, in/out +4)
void surveyTlmm(int &verdict) {
    char line[200]; size_t at = 0; line[0] = 0;
    static const unsigned kPins[3] = {44u, 45u, 53u};
    for (unsigned pin : kPins) {
        RoMap m;
        if (!m.open(AW0_TLMM_BASE + pin * 0x1000ull, 0x1000)) {IOLog("AMETHYST WIFI: w0 tlmm map failed pin %u\n", pin); if (verdict == 1) verdict = -301; return;}
        const uint32_t cfg = ld(m.va), io = ld(m.va + 4);
        int n = snprintf(line + at, sizeof line - at, " g%u=%08x/%08x(%s)", pin, cfg, io, aw0_tlmm_text(cfg, io));
        if (n > 0 && (size_t)n < sizeof line - at) at += (size_t)n;
    }
    IOLog("AMETHYST WIFI: w0 tlmm%s\n", line);
}

// ---- R8 SPMI: the two N3b pins (read protocol only)
uint32_t obsRead(void *ctx, unsigned off) {return ld(reinterpret_cast<uintptr_t>(ctx) + off);}
void obsWrite(void *ctx, unsigned off, uint32_t value) {
    // The only store in this file: the observer channel's EXT_READL command (AmethystSpmiRead.h), checked there to be a read opcode.
    ++gSpmiCmds;
    __asm__ volatile("str %w0, [%1]\n\tdsb sy" :: "r"(value), "r"(reinterpret_cast<uintptr_t>(ctx) + off) : "memory");
}
void obsDelay(void *) {IODelay(1);}
void surveyPmic(int &verdict) {
    RoMap core;
    if (!core.open(AW0_SPMI_CORE, 0x3000)) {IOLog("AMETHYST WIFI: w0 pmic core map failed\n"); if (verdict == 1) verdict = -301; return;}
    const uint32_t version = ld(core.va), features = ld(core.va + 4);
    const unsigned count = features & 0x7ff;
    if (version < 0x70000000u || version >= 0x80000000u || !count || count > 1024) {
        IOLog("AMETHYST WIFI: w0 pmic arbiter unsupported version=%08x features=%08x: no commands\n", version, features); return;
    }
    IODeviceMemory *mem = IODeviceMemory::withRange(AW0_SPMI_OBSERVER, 0x8000);
    IOMemoryMap *obs = mem ? mem->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (mem) mem->release();
    if (!obs || !obs->getVirtualAddress()) {IOLog("AMETHYST WIFI: w0 pmic observer map failed\n"); if (obs) obs->release(); if (verdict == 1) verdict = -301; return;}
    for (unsigned k = 0; k < AW0_PIN_COUNT; ++k) {
        const AW0Pin &pin = aw0_pins[k];
        unsigned found = 0, apid = 0;
        for (unsigned i = 0; i < count; ++i) {
            const uint32_t e = ld(core.va + 0x2000 + 4 * i);
            if (e && ((e >> 8) & 0xfff) == pin.ppid) {apid = i; ++found;}
        }
        if (found != 1 || apid * 0x20u + 0x20u > 0x8000u) {
            IOLog("AMETHYST WIFI: w0 pmic %s ppid=%03x %s: skipped, no commands\n", pin.name, pin.ppid, found ? "ambiguous apid" : "no apid"); continue;
        }
        uint8_t v[6] = {}; uint32_t sts = 0; int rc = 0;
        for (unsigned r = 0; r < 6 && !rc; ++r)
            rc = amethyst_spmi_read8(reinterpret_cast<void *>(obs->getVirtualAddress()), obsRead, obsWrite, obsDelay, apid, aw0_pin_regs[r], &v[r], &sts);
        char text[96];
        aw0_pin_text(v, text, sizeof text);
        IOLog("AMETHYST WIFI: w0 pmic %s ppid=%03x apid=%u rc=%d sts/mode/vin/pull/out/en=%02x %02x %02x %02x %02x %02x (%s)\n", pin.name, pin.ppid,
              apid, rc, v[0], v[1], v[2], v[3], v[4], v[5], rc ? "read failed" : text);
    }
    obs->release();
}

void worker(void *, wait_result_t) {
    IOSleep(AW0_DELAY_MS);
    const uint64_t t0 = mach_absolute_time();
    IOLog("AMETHYST WIFI: w0 start mode=1 (read-only detection; no PMIC write, no firmware load, no WPSS boot)\n");
    int verdict = 1;
    surveySmem(verdict);
    surveyCmdDb(verdict);
    surveyAoss(verdict);
    surveySmmu(verdict);
    surveyTlmm(verdict);
    surveyPmic(verdict);
    uint64_t ns = 0; absolutetime_to_nanoseconds(mach_absolute_time() - t0, &ns);
    IOLog("AMETHYST WIFI: w0 verdict=%d reads=%u mmio_stores=0 spmi_read_cmds=%u t=%llu ms\n", verdict, gReads, gSpmiCmds, ns / 1000000ull);
    thread_terminate(current_thread());
}
}  // namespace

extern "C" void amethyst_wifi_w0_start(void) {
    unsigned mode = 0;
    if (!PE_parse_boot_argn("amethyst-wifi", &mode, sizeof mode) || mode != 1) return;
    static bool started = false;
    if (__atomic_exchange_n(&started, true, __ATOMIC_ACQ_REL)) return;
    thread_t thread = nullptr;
    if (kernel_thread_start(worker, nullptr, &thread) == KERN_SUCCESS) {thread_set_thread_name(thread, "amethyst-wifi-w0"); thread_deallocate(thread);}
    else IOLog("AMETHYST WIFI: w0 thread start failed\n");
}
