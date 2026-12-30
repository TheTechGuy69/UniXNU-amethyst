// SPDX-License-Identifier: BSD-2-Clause-Patent
// gr2f-log, check-fault.py part slot: the probe's own fault functions and BootLog.c's own slot function (both cut out of the sources, slot-*.inc) over a
// made-up window, driver and registers. argv: window file, what goes wrong, a number.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#define IOLog(...) printf(__VA_ARGS__)
static unsigned slept;
static void IOSleep(unsigned ms) {slept += ms;}
#include "AmethystGpuFault.h"
enum {AG5F_WIN_SMMU = 1, AG5F_WIN_GPU = 2};
#define AG5F_FSR_FAULTS 0x40000402u
#define AMS_CAPTURE 1u
static uint32_t gG2Lc = 1;
static uint8_t window_[8192][4096];
static const char *file, *how; static int number, writes, reads, lock_calls;
static bool is(const char *s) {return !strcmp(how, s);}
[[noreturn]] static void stop() {FILE *f = fopen(file, "wb"); fwrite(window_, 1, sizeof window_, f); fclose(f); fflush(stdout); _Exit(0);}
extern "C" int native_ufs_log_try_write(uint64_t rel, const void *src) {
    if (rel < 8177 || rel > 8191 || (uintptr_t)src % 4096) {printf("BAD WRITE at %llu\n", (unsigned long long)rel); _Exit(9);}
    if (is("busy") && ++lock_calls <= number) return -1;
    if (is("always-busy")) return -1;
    ++writes;
    if (is("write-fails") && writes == number) return 0;
    if (is("torn") && writes == number) {memcpy(window_[rel], src, 1536); stop();}   // power gone in the middle of a block
    memcpy(window_[rel], src, 4096);
    if (is("cut") && writes == number) stop();
    return 1;
}
static uint64_t log_ticks() {return 1234;}
enum {LogSlotFirst = 1025, LogSlotBlocks = 16};
static uint64_t startup_blocks = 8192, startup_boot_id = 0x1122334455667788ull;
#include "slot-bootlog.inc"
static int g5eRead(unsigned w, uint32_t off, uint32_t *v) {
    ++reads;
    if (is("no-register") && off == (uint32_t)number) return 1;
    *v = w == AG5F_WIN_GPU ? 0x81 : off == 0x20058 ? (is("quiet") ? 0 : 0x80000402) : off == 0x20060 ? 0x0f44e180 : off == 0x20064 ? (is("whole") ? 1 : 0) : off == 0x20068 ? 0x00150002 : off == 0x2006c ? 3
       : off == 0x20020 ? 0x1000 : off == 0x20024 ? 9 : off == 0x01400 ? 0xabc00005 : 0;
    return 0;
}
static void grFlushRow() {printf("FLUSH after %d writes\n", writes);}
static void g2Before(const char *, uint32_t, unsigned) {printf("BEFORE after %d writes\n", writes);}
static void g2After(const char *, bool, uint32_t, unsigned) {}
static void g2CaptureRows(unsigned) {printf("CAPTURE ROWS\n");}
static NacCapture gG2Capture;
extern "C" int native_adreno_fault_part(const NafRegs *r, NafRecord *o, uint32_t part, uint32_t) {
    printf("PART %u after %d writes\n", part, writes);
    if (is("driver-refuses") && part == (uint32_t)number) return 2;
    if (part == NAF_WHO) {
        memset(o, 0, sizeof *o); o->regs = *r; o->job = 1; o->fence = 664; o->done = 663; o->last = 665; o->waiting = 2; o->pid = 60; o->same_table = 1; strcpy(o->name, "backboardd");
        for (int i = 0; i < NAF_HALVES; ++i) o->look[i].at = naf_far(r) + ((uint64_t)i << 32);
        o->look[1].live = 1; o->look[1].base = 0x10f440000ull; o->look[1].bytes = 0x10000; o->look[1].handle = 42;
    } else if (part == NAF_JOB) {
        o->segs = 2; o->words = is("short") ? 2000 : 12000;
        o->seg[0] = {0x10f000000ull, 11000, 0, 11000, NAF_IB, 0, 0}; o->seg[1] = {0x10f100000ull, 1000, 11000, 1000, NAF_GROUP, 0, 0};
        for (uint32_t i = 0; i < 12000; ++i) o->cmd[i] = 0xc0000000u + i;
        o->zeros = 30; for (int i = 0; i < NAF_HITS; ++i) o->zero[i] = {0x10f100008ull + 16u * i, NAF_GROUP, 1, 5u << 17, 1, 8, 3, {1, 2, 0x77, 0x0f440080, 5u << 17, 6, 7, 8}};
        naf_stall_fault(o, o->stall_fault); o->stall_fault[16] = 0x0f440080;
    } else {o->buffers = 300; o->searched = 1 << 20; o->us = 90000;}
    return 0;
}
extern "C" int native_adreno_fault_regs(NacCapture *, uint32_t) {printf("SELECTORS after %d writes\n", writes); return 0;}
extern "C" {volatile uint32_t amethyst_gpu_fault_seen;}
static bool gG2Fault;
#include "slot-probe.inc"
int main(int, char **v) {
    file = v[1]; how = v[2]; number = atoi(v[3]);
    if (FILE *f = fopen(file, "rb")) {if (fread(window_, 1, sizeof window_, f)) {} fclose(f);}
    if (is("log-off")) startup_blocks = 0;
    gG2Fault = !is("switch-off");
    const bool seen = g2FaultSeen(77);
    printf("SEEN %d reads %d writes %d screen %u\n", seen, reads, writes, amethyst_gpu_fault_seen);
    if (seen || is("late")) {g2Fault(77); g2FaultRows(77);}
    if (is("switch-off")) {g2Fault(77); g2FaultRows(77);}
    if (seen) {uint32_t x = 1; const int again = amethyst_boot_log_fault(0, &x, 4); printf("RESEAL %d\n", again);}
    printf("SLEPT %u screen %u\n", slept, amethyst_gpu_fault_seen);
    stop();
}
