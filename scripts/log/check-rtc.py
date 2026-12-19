#!/usr/bin/env python3
"""Build and run check-rtc.cpp (the real AmethystRtc.cpp against a model SPMI arbiter), then each mutant must make it fail."""
import shutil, subprocess, tempfile
from pathlib import Path

KIT = Path(__file__).resolve().parent
CASES = ['ok', 'busy', 'absent', 'zero', 'two', 'map', 'old-arbiter', 'no-apid', 'two-apids', 'two-first-denied', 'two-both-denied', 'two-first-timeout', 'three-apids', 'denied', 'failed-time', 'timeout', 'disabled', 'carry-once', 'carry-always',
         'set', 'set-limit', 'epoch-zero', 'epoch-old', 'epoch-far', 'set-read-failed',
         'off', 'off-floor', 'off-low', 'off-far', 'off-wrap', 'off-stamped', 'off-read-failed', 'off-restarted', 'off-relearned',
         'off-relearned-restart', 'off-placeholder', 'off-implied', 'off-zero', 'off-malformed', 'off-long', 'off-short']
HOST = '''#pragma once
#include <cstdint>
#include <cstddef>
#include <cstdio>
using IOOptionBits = uint32_t;
constexpr unsigned kIOMapAnywhere = 1, kIOMapReadOnly = 0x1000, kIOMapInhibitCache = 0x100, kIOMapWriteCombineCache = 0x400;
struct IOMemoryMap {uint64_t va, bytes; uint64_t getVirtualAddress() {return va;} uint64_t getLength() {return bytes;} void release() {delete this;}};
struct IODeviceMemory {uint64_t base, bytes; static IODeviceMemory *withRange(uint64_t, uint64_t); IOMemoryMap *map(IOOptionBits); void release() {delete this;}};
struct PE_Video {unsigned long v_baseAddr, v_display, v_rowBytes, v_width, v_height, v_depth;};
int PE_current_console(PE_Video *);
using thread_t = void *;
using wait_result_t = int;
constexpr int KERN_SUCCESS = 0;
void IOLog(const char *format, ...);
void IODelay(unsigned);
int PE_parse_boot_argn(const char *, void *, int);
int PE_parse_boot_arg_str(const char *, char *, int);
int kernel_thread_start(void (*)(void *, wait_result_t), void *, thread_t *);
inline void thread_deallocate(thread_t) {}
using clock_sec_t = uint64_t;
using clock_usec_t = uint32_t;
inline uint64_t mach_absolute_time() {return 49000000;}
inline void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) {*ns = t * 1000;}
uint32_t art_host_read(uintptr_t);
void art_host_write(uintptr_t, uint32_t);
#define ART_MMIO_READ32(address) art_host_read((uintptr_t)(address))
#define ART_MMIO_WRITE32(address, value) art_host_write((uintptr_t)(address), (value))
'''
MUTANTS = [
    ('G8c boot 2: the offset does not imply the reader', 'AmethystRtc.cpp', ' && PE_parse_boot_arg_str("amethyst-rtc-offset", implied, sizeof implied)) value = 1;', ') value = 0;'),
    ('G8c boot 2: an explicit amethyst-rtc=0 overridden', 'AmethystRtc.cpp', 'if (!PE_parse_boot_argn("amethyst-rtc", &value, sizeof value) && PE_parse', 'if ((PE_parse_boot_argn("amethyst-rtc", &value, sizeof value), 1) && PE_parse'),
    ('G8c: the SPMI lock not taken', 'AmethystRtc.h', '    if (amethyst_spmi_lock(io->cookie, io->delay)) return ART_BUSY;\n', ''),
    ('G8c: the lock kept after a good read', 'AmethystRtc.h', '            amethyst_spmi_unlock();\n            *value', '            *value'),
    ('G8c: the lock kept after an SPMI error', 'AmethystRtc.h', 'if (r->status & ART_STATUS_ERRORS) {amethyst_spmi_unlock(); return ART_STATUS;}', 'if (r->status & ART_STATUS_ERRORS) return ART_STATUS;'),
    ('G8c: busy reported as success', 'AmethystRtc.h', '    case ART_BUSY: return -160;\n', ''),
    ('a write opcode sent', 'AmethystRtc.h', '#define ART_CMD_CONTROL 0x08000460u', '#define ART_CMD_CONTROL 0x00000460u'),
    ('the guard not asked', 'AmethystRtc.h', 'if (!ag_rtc_allow(r, channel, command)) {amethyst_spmi_unlock(); return ART_REFUSED;}', ''),   # G8c: re-anchored (now unlocks)
    ('another channel', 'AmethystRtc.h', 'io->obs_write(io->cookie, channel, command);', 'io->obs_write(io->cookie, channel + 0x20u, command);'),
    ('a third match accepted', 'AmethystRtc.h', 'if (!r->apid_matches || r->apid_matches > ART_MAX_APIDS) return ART_MAP;', 'if (!r->apid_matches) return ART_MAP;'),
    ('the second match never tried', 'AmethystRtc.h', 'if (e != ART_STATUS || k + 1u >= r->apid_matches) break;', 'break;'),
    ('the second match tried after a timeout', 'AmethystRtc.h', 'if (e != ART_STATUS || k + 1u >= r->apid_matches) break;', 'if (!e || k + 1u >= r->apid_matches) break;'),
    ('SPMI errors ignored', 'AmethystRtc.h', 'if (r->status & ART_STATUS_ERRORS) {amethyst_spmi_unlock(); return ART_STATUS;}', ''),   # G8c: re-anchored
    ('enable bit not checked', 'AmethystRtc.h', 'if (!(r->control & ART_ENABLE_BIT)) return ART_DISABLED;', ''),
    ('carry not checked', 'AmethystRtc.h', 'if (r->lsb >= (r->raw & 0xffu)) return ART_OK;', 'return ART_OK;'),
    ('other boot-arg values accepted', 'AmethystRtc.cpp', 'if (value != 1) {', 'if (value > 9) {'),
    ('epoch range not checked', 'AmethystRtc.h', 'if (epoch < ART_WALL_MIN || epoch >= ART_WALL_MAX) return -157;', 'if (!epoch) return -157;'),
    ('the clock gated on the RTC read', 'AmethystRtc.cpp', 'if (epoch) {                                                      // set first', 'if (epoch && verdict == 1) {                                      // set first'),
    ('a refused stamp sets the clock', 'AmethystRtc.cpp', 'if (!clock_status) {', '{'),
    ('a restarted counter accepted', 'AmethystRtc.h', 'if (counter < floor) return -158;', ''),
    ('the floor fixed at the old value', 'AmethystRtc.h', 'if (counter < floor) return -158;', 'if (counter < 80578u) return -158;'),
    ('a malformed offset accepted', 'AmethystRtc.h', 'if (i == 10) {if (c != \'-\') return 1; continue;}', 'if (i == 10) continue;'),
    ('a longer offset text accepted', 'AmethystRtc.h', 'if (s[ART_OFFSET_TEXT] || f > 0xffffffffull) return 1;', 'if (f > 0xffffffffull) return 1;'),
    ('the placeholder used as an offset', 'AmethystRtc.h', '    return o || f ? 0 : 2;', '    return 0;'),
    ('no learn line', 'AmethystRtc.cpp', '    if (clock_status == 1 && verdict == 1 && wall > r.raw)\n', '    if (0)\n'),
    ('a learn line after a failed read', 'AmethystRtc.cpp', '    if (clock_status == 1 && verdict == 1 && wall > r.raw)\n', '    if (clock_status == 1 && wall > r.raw)\n'),
    # (2026-11-28) 'a wrapping offset accepted' dropped: the offset text has 10 digits, so offset + counter cannot wrap; the range check covers it
    ('the offset used on a stamped image', 'AmethystRtc.cpp', 'const int learned = !epoch && PE_parse_boot_arg_str(', 'const int learned = PE_parse_boot_arg_str('),
    ('the offset used after a failed read', 'AmethystRtc.cpp', 'clock_status = verdict == 1 ? art_offset_wall(offset, floor, r.raw, &wall) : -159;', 'clock_status = art_offset_wall(offset, floor, r.raw, &wall);'),
    ('core mapped writable', 'AmethystRtc.cpp', 'kIOMapAnywhere | kIOMapReadOnly | kIOMapInhibitCache', 'kIOMapAnywhere | kIOMapInhibitCache'),
]


def main():
    with tempfile.TemporaryDirectory() as t:
        inc = Path(t) / 'inc'
        for sub in ('IOKit', 'kern', 'pexpert'):
            (inc / sub).mkdir(parents=True)
        (inc / 'chain_rtc_host.h').write_text(HOST)
        for n in ('IOKit/IODeviceMemory.h', 'IOKit/IOLib.h', 'kern/clock.h', 'kern/thread.h', 'pexpert/pexpert.h'):
            (inc / n).write_text('#include "chain_rtc_host.h"\n')

        def build(tag, mutant=None):
            d = Path(t) / tag
            d.mkdir()
            for name in ('AmethystRtc.h', 'AmethystRtc.cpp', 'AmethystGpuG5dScreen.h', 'AmethystSpmiRead.h', 'check-rtc.cpp'):   # G8c: + the SPMI lock
                text = (KIT / name).read_text()
                if name == 'AmethystRtc.cpp':
                    text = text.replace('__asm__ volatile("dsb sy" ::: "memory")', '__atomic_thread_fence(__ATOMIC_SEQ_CST)')
                if mutant and mutant[1] == name:
                    if text.count(mutant[2]) != 1:
                        raise SystemExit(f'{mutant[0]}: expected one "{mutant[2]}"')
                    text = text.replace(mutant[2], mutant[3])
                (d / name).write_text(text)
            exe = d / 'rtc'
            r = subprocess.run(['clang++', '-std=c++23', '-Wall', '-Wno-unused-function', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                                '-I', str(d), '-I', str(inc), str(d / 'check-rtc.cpp'), '-o', str(exe)], capture_output=True, text=True)
            if r.returncode:
                raise SystemExit(r.stderr[-4000:])
            return exe

        def run(exe):
            out, failed = [], []
            for case in CASES:
                r = subprocess.run([str(exe), case], capture_output=True, text=True, env={'ASAN_OPTIONS': 'detect_leaks=0', 'PATH': '/usr/bin'})
                (failed if r.returncode else out).append((case, r.stderr) if r.returncode else r.stdout.strip())
            return out, failed

        out, failed = run(build('real'))
        print('\n'.join(out))
        if failed:
            raise SystemExit(f'FAIL check-rtc: {failed[0][0]}\n{failed[0][1][:3000]}')
        for i, mutant in enumerate(MUTANTS):
            bad = run(build(f'mutant{i}', mutant))[1]
            if not bad:
                raise SystemExit(f'FAIL check-rtc: mutant not caught: {mutant[0]}')
            print(f'mutant caught ({mutant[0]}): {",".join(c for c, _ in bad)}')
    print(f'PASS check-rtc: {len(CASES)} cases, {len(MUTANTS)} mutants caught')


main()
