// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8d boot 2 (PLAN-gpu-G8.md sections 13.28 K1/K3 and 13.29 B4): why the 123 key's number plane never appears. namei()
// (patches/xnu/amethyst-lookup-watch.patch) calls amethyst_lookup_failed() for every lookup that ends in ENOENT, EACCES or EPERM; this
// file logs one row per (process, path) when the path names keyboard material (Keyboard, TextInput, KB, InputUI, .car), stamped with the
// ms since the newest touch press (AmethystTouchEvents.cpp). Off until the GPU archive sets amethyst_lookup_watch_on (amethyst-stage=g8d2:
// no boot argument). The first 96 distinct rows, then only counts. Logs only: the lookup's result is unchanged.
//
// Called inside namei with whatever locks the caller holds: it never sleeps, never allocates, never takes a lock (a try-flag guards
// the table; a busy flag skips the row and counts it).
#include <stdint.h>
#include <string.h>
#include <kern/clock.h>
// Built with osfmk's C recipe (build-touch.py), where the BSD headers clash: the three errors and two functions it needs, declared here.
#define ALW_EPERM 1
#define ALW_ENOENT 2
#define ALW_EACCES 13
extern void proc_selfname(char *buf, int size);
extern void IOLog(const char *format, ...) __attribute__((format(printf, 1, 2)));

volatile uint32_t amethyst_lookup_watch_on;
extern volatile uint64_t amethyst_touch_last_press_abs;   // AmethystTouchEvents.cpp (same archive)

#define ALW_ROWS 96u
#define ALW_KEY 64u
static struct {uint32_t hash; uint32_t count;} alw_seen[ALW_ROWS];
static uint32_t alw_used, alw_busy_flag;
volatile uint32_t amethyst_lookup_watch_stats[4];   // matched, logged, over the 96 (counted only), skipped (table busy)

static int alw_has(const char *path, const char *needle) {
    const size_t n = strlen(needle);
    for (const char *p = path; *p; ++p)
        if (!strncmp(p, needle, n)) return 1;
    return 0;
}
static uint32_t alw_hash(const char *a, const char *b) {
    uint32_t h = 2166136261u;
    for (; *a; ++a) h = (h ^ (uint8_t)*a) * 16777619u;
    h = (h ^ 0xffu) * 16777619u;
    for (; *b; ++b) h = (h ^ (uint8_t)*b) * 16777619u;
    return h;
}

void amethyst_lookup_failed(const char *path, int error);
void amethyst_lookup_failed(const char *path, int error) {
    if (!amethyst_lookup_watch_on || !path) return;
    if (error != ALW_ENOENT && error != ALW_EACCES && error != ALW_EPERM) return;
    if (!alw_has(path, "Keyboard") && !alw_has(path, "TextInput") && !alw_has(path, "KB") && !alw_has(path, "InputUI") && !alw_has(path, ".car"))
        return;
    __atomic_add_fetch(&amethyst_lookup_watch_stats[0], 1u, __ATOMIC_RELAXED);
    char name[20] = {};
    proc_selfname(name, sizeof name);
    const uint32_t h = alw_hash(name, path);
    if (__atomic_exchange_n(&alw_busy_flag, 1u, __ATOMIC_ACQUIRE)) {__atomic_add_fetch(&amethyst_lookup_watch_stats[3], 1u, __ATOMIC_RELAXED); return;}
    int fresh = 1;
    uint32_t index = 0;
    for (uint32_t i = 0; i < alw_used; ++i)
        if (alw_seen[i].hash == h) {fresh = 0; index = ++alw_seen[i].count; break;}
    if (fresh && alw_used < ALW_ROWS) {alw_seen[alw_used].hash = h; alw_seen[alw_used].count = 1; index = 1; ++alw_used;}
    else if (fresh) index = 0;
    __atomic_store_n(&alw_busy_flag, 0u, __ATOMIC_RELEASE);
    if (fresh && !index) {__atomic_add_fetch(&amethyst_lookup_watch_stats[2], 1u, __ATOMIC_RELAXED); return;}
    if (index != 1) return;   // seen before: counted in the table only
    __atomic_add_fetch(&amethyst_lookup_watch_stats[1], 1u, __ATOMIC_RELAXED);
    const uint64_t press = amethyst_touch_last_press_abs;
    uint64_t ns = 0;
    if (press) absolutetime_to_nanoseconds(mach_absolute_time() - press, &ns);
    // the path's last 120 bytes are enough to name the resource
    const size_t len = strlen(path);
    IOLog("AMETHYST G8: [g8n] lookup %s err %d %s+%llu ms since press: %s%s\n", name, error, press ? "" : "(no press yet) ",
          (unsigned long long)(ns / 1000000ull), len > 120 ? "..." : "", len > 120 ? path + len - 120 : path);
}

// The GPU archive's 60 s row (AmethystGpuCxProbe.cpp): the counts.
void amethyst_lookup_watch_counts(uint32_t out[4]);
void amethyst_lookup_watch_counts(uint32_t out[4]) {
    for (unsigned i = 0; i < 4; ++i) out[i] = amethyst_lookup_watch_stats[i];
}
