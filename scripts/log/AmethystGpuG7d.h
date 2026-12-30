// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G7d-1 (PLAN-gpu-G7d.md section 6): only with amethyst-gpu-guards=0 and sheng-gpu-power=22. After G6c's clean frame the GPU is held on
// for up to AG7D_HOLD_S seconds instead of being released, at 264 MHz, with reads only (no device store, no SMC) and a temperature stop.
// Temperature: TSENS block 1 (tsens1@c229000 in the phone's own device tree; mainline milos.dtsi), sensors 4 and 5 = gpuss-0/1 in mainline's
// numbering. TM_Sn_STATUS = TM + 0xa0 + 4n: bits 0..11 signed deci-degC, bit 21 VALID (Linux drivers/thermal/qcom/tsens-v2.c, tsens.c).
// The TM window is mapped read-only and uncached; nothing in it is ever written. Pure C; host-tested by check-gpu-chain.cpp. (Prefix ag7d.)
#ifndef AMETHYST_GPU_G7D_H
#define AMETHYST_GPU_G7D_H
#include <stdint.h>
#include <string.h>   // G7f-2d: strcmp in ag7f2d_forwarded

#define AG7D_TSENS_PHYS 0x0c229000ull
#define AG7D_TSENS_BYTES 0x1000u
#define AG7D_SN_STATUS(n) (0xa0u + 4u * (n))
#define AG7D_SENSORS 2u
static const uint32_t ag7d_sensor[AG7D_SENSORS] = {4u, 5u};
#define AG7D_VALID (1u << 21)
#define AG7D_FIRST_TRIES 5u            // G7f-1f: the first reading, retried while a sensor has no valid status (section 29)
#define AG7D_FIRST_GAP_MS 2u
#define AG7D_STOP_DECI 700            // 70.0 C (owner, 2026-11-28); Linux's first trip is 85 C
#define AG7D_MIN_DECI 0               // a plausible reading is 0.0 .. 125.0 C
#define AG7D_MAX_DECI 1250
#define AG7D_BAD_LIMIT 3u             // consecutive seconds without a plausible reading on either sensor
#define AG7D_HOLD_S 600u               // the default; amethyst-gpu-hold=<seconds> (AG7D_HOLD_MIN..AG7D_HOLD_MAX) changes it
#define AG7D_HOLD_MIN 30u
#define AG7D_HOLD_MAX 1800u
static inline unsigned ag7d_hold_seconds(int present, unsigned value) {return present && value >= AG7D_HOLD_MIN && value <= AG7D_HOLD_MAX ? value : AG7D_HOLD_S;}
#define AG7D_LOG_EVERY 30u
#define AG7D_SCREEN_EVERY 5u

// 1 and *deci = the reading when the VALID bit is set and the value is plausible; 0 otherwise.
static inline int ag7d_decode(uint32_t status, int *deci) {
    int32_t t = (int32_t)(status & 0xfffu);
    if (t & 0x800) t -= 0x1000;
    *deci = t;
    return (status & AG7D_VALID) && t >= AG7D_MIN_DECI && t <= AG7D_MAX_DECI;
}

enum {AG7D_RUNNING, AG7D_DONE, AG7D_HOT, AG7D_BAD_TEMP, AG7D_FAULT, AG7D_GX_LOST, AG7D_IO, AG7D_NO_TEMP};
static const char *const ag7d_stop_text[] = {"running", "time", "temperature", "no reading", "fault", "gx lost", "io", "no temperature at start"};
struct ag7d_state {
    unsigned ran, first_ok, seconds, bad_run, stop, rows, hold;   // hold: the seconds this boot holds (ag7d_hold_seconds)
    int first[AG7D_SENSORS], last[AG7D_SENSORS], max[AG7D_SENSORS];
    uint32_t raw[AG7D_SENSORS], fsr, gfsr, gfsr_before, rbbm, gx;
};
// One reading of both sensors: updates the state, returns the stop it causes (AG7D_RUNNING if none). The hottest valid sensor decides.
static inline unsigned ag7d_note_temps(struct ag7d_state *s, const uint32_t raw[AG7D_SENSORS]) {
    int any = 0;
    for (unsigned i = 0; i < AG7D_SENSORS; ++i) {
        int d = 0;
        s->raw[i] = raw[i];
        if (!ag7d_decode(raw[i], &d)) continue;
        any = 1;
        s->last[i] = d;
        if (d > s->max[i]) s->max[i] = d;
        if (d >= AG7D_STOP_DECI) return AG7D_HOT;
    }
    if (any) {s->bad_run = 0; return AG7D_RUNNING;}
    return ++s->bad_run >= AG7D_BAD_LIMIT ? AG7D_BAD_TEMP : AG7D_RUNNING;
}
// 1 the whole hold ran; -170 not run; -171 no temperature at the start (no hold); -172 too hot; -173 no reading; -174 fault; -175 GX lost or io.
static inline int ag7d_verdict(const struct ag7d_state *s) {
    if (!s->ran) return -170;
    switch (s->stop) {
    case AG7D_DONE: return s->hold && s->seconds >= s->hold ? 1 : -170;
    case AG7D_NO_TEMP: return -171;
    case AG7D_HOT: return -172;
    case AG7D_BAD_TEMP: return -173;
    case AG7D_FAULT: return -174;
    default: return -175;
    }
}

// ---- G7d-2 (PLAN-gpu-G7d.md section 8): upstream's in-kernel client test (two rounds + a burst of 32) on the kernel VM, without publish. ----
// The fence on NativeAdreno's writes (owner decision 1): register OFFSETS only, values not checked. GPU window: the CP write pointer.
// GPU SMMU (context bank 0 at +0x20000): TLBIASID (32-bit), TLBIVAL (64-bit), TLBSYNC (32-bit). The bus halt (GPU 0xf114), TLBIALL, TTBR0,
// S2CR/SMR and anything else are refused, logged, and stop the test. The timer reads CP_ALWAYS_ON_COUNTER (index 0x8e7, 0x8e8) and nothing else.
// Stalls (decision 2): the driver gets a clock whose now_us is always 0, so its stall handling (TLBIALL + write pointer at 50 ms, the bus
// halt at 200 ms) never runs (NativeAdrenoSubmit::noteStall needs now != 0); every wait is bounded by the idle callback's poll count instead.
#define AG7E_CB 0x20000u
#define AG7E_WPTR 0x0201cu
#define AG7E_POLLS 2500u                 // x 20 us = 50 ms, the stall stop
#define AG7E_TIMER_LO 0x8e7u
#define AG7E_TIMER_HI 0x8e8u
enum {AG7E_GPU, AG7E_SMMU};
struct ag7e_guard {
    unsigned enabled, refused, wptr, tlbiasid, tlbival, tlbsync, first_window, first_bytes;
    uint32_t first_offset;
    uint64_t first_value;
    // G7f-1 (PLAN-gpu-G7f.md section 8 item 4, decisions 2 and 4): set after the board context was handed over and publish switched tables on
    unsigned wide, ttbr0, tlbiall, fsr, resume;
    uint64_t kernel_ttbr0;
};
// G7f-1: what the widened fence also lets through, values checked. CB0 TTBR0 (64-bit): the kernel's own table exactly (ASID 2), or a process
// table (ASID >= 16, root 4 KiB aligned, nonzero, below 2^40). TLBIALL with 0 (stall stage 1). Fault cleanup (decision 4): FSR write-back of a
// nonzero value, CB_RESUME = 1 (terminate the stalled transaction). Everything else stays refused (the GBIF halt included).
#define AG7I_TTBR0 0x20u
#define AG7I_TLBIALL 0x618u
#define AG7I_FSR 0x58u
#define AG7I_RESUME 0x08u
#define AG7I_KERNEL_ASID 2u
#define AG7I_FIRST_ASID 16u
#define AG7I_ROOT_LIMIT (1ull << 40)
static inline int ag7i_ttbr0_ok(uint64_t kernel_ttbr0, uint64_t v) {
    const unsigned asid = (unsigned)(v >> 48);
    const uint64_t root = v & 0x0000ffffffffffffull;
    if (asid == AG7I_KERNEL_ASID) return kernel_ttbr0 && v == kernel_ttbr0;
    return asid >= AG7I_FIRST_ASID && root && !(root & 0xfffull) && root < AG7I_ROOT_LIMIT;
}
static inline int ag7i_wide_allowed(const struct ag7e_guard *g, unsigned window, unsigned bytes, uint64_t offset, uint64_t value) {
    if (!g->wide || window != AG7E_SMMU) return 0;
    if (bytes == 8) return offset == AG7E_CB + AG7I_TTBR0 && ag7i_ttbr0_ok(g->kernel_ttbr0, value);
    if (bytes != 4) return 0;
    if (offset == AG7E_CB + AG7I_TLBIALL) return value == 0;
    if (offset == AG7E_CB + AG7I_FSR) return value != 0 && value <= 0xffffffffull;
    if (offset == AG7E_CB + AG7I_RESUME) return value == 1;
    return 0;
}
static inline int ag7e_offset_allowed(unsigned window, unsigned bytes, uint64_t offset) {
    if (window == AG7E_GPU) return bytes == 4 && offset == AG7E_WPTR;
    if (window == AG7E_SMMU) return (bytes == 8 && offset == AG7E_CB + 0x620u) || (bytes == 4 && (offset == AG7E_CB + 0x610u || offset == AG7E_CB + 0x7f0u));
    return 0;
}
// 1 = the store may reach the bus (and is counted); 0 = refused, the first refusal recorded.
static inline int ag7e_allow(struct ag7e_guard *g, unsigned window, unsigned bytes, uint64_t offset, uint64_t value) {
    const int listed = ag7e_offset_allowed(window, bytes, offset);
    if (!g->enabled || g->refused || !(listed || ag7i_wide_allowed(g, window, bytes, offset, value))) {
        if (!g->refused++) {g->first_window = window; g->first_bytes = bytes; g->first_offset = (uint32_t)offset; g->first_value = value;}
        return 0;
    }
    if (!listed) {   // G7f-1's additions
        if (bytes == 8) ++g->ttbr0;
        else if (offset == AG7E_CB + AG7I_TLBIALL) ++g->tlbiall;
        else if (offset == AG7E_CB + AG7I_FSR) ++g->fsr;
        else ++g->resume;
        return 1;
    }
    if (window == AG7E_GPU) ++g->wptr;
    else if (offset == AG7E_CB + 0x620u) ++g->tlbival;
    else if (offset == AG7E_CB + 0x610u) ++g->tlbiasid;
    else ++g->tlbsync;
    return 1;
}
static inline int ag7e_timer_allowed(uint32_t reg) {return reg == AG7E_TIMER_LO || reg == AG7E_TIMER_HI;}
enum {AG7E_RUNNING, AG7E_OK, AG7E_SETUP, AG7E_REFUSED, AG7E_TIMEOUT, AG7E_WORDS, AG7E_GX};
static const char *const ag7e_stop_text[] = {"running", "ok", "setup", "refused", "stall (50 ms)", "wrong words", "gx or fault"};
struct ag7e_result {
    unsigned ran, stop, steps, failed_step, submit_attach, timer_attach, info_ok;
    uint32_t failed_status;
    int matched[2], burst;
    uint64_t fence[3], ticks[2];
    uint32_t words[2][4], burst_words[2];
};
// 1 PASS; -180 not run; -181 setup (attach, open, alloc, map, CPU map); -182 a write refused; -183 a job stuck 50 ms (no stall handling ran);
// -184 wrong words; -185 GX or a fault during the test.
static inline int ag7e_verdict(const struct ag7e_guard *g, const struct ag7e_result *r) {
    if (!r->ran) return -180;
    if (g->refused || r->stop == AG7E_REFUSED) return -182;
    switch (r->stop) {
    case AG7E_OK: return r->matched[0] == 4 && r->matched[1] == 4 && r->burst == 32 && r->info_ok ? 1 : -184;
    case AG7E_SETUP: return -181;
    case AG7E_TIMEOUT: return -183;
    case AG7E_WORDS: return -184;
    case AG7E_GX: return -185;
    default: return -180;
    }
}

// ---- G7d-3 (PLAN-gpu-G7d.md section 16): NativeAdreno published, then the same rounds through the published service (upstream mode 17
// steps 3-5: newUserClient(kernel_task), externalMethod, clientMemoryForType). Only after G7d-2's direct test passed; the offset fence and the
// zero clock stay; after the hold the GPU is powered down and the service is left registered but unusable (every later store and ring read
// is refused). Publication finds no board GPU context object (our chain owns its context), so table switching stays off: no user process can
// get an address space, and no TTBR0 write can come from it.
enum {AG7F_RUNNING, AG7F_OK, AG7F_PUBLISH, AG7F_SETUP, AG7F_REFUSED, AG7F_TIMEOUT, AG7F_WORDS, AG7F_GX};
static const char *const ag7f_stop_text[] = {"running", "ok", "publish failed", "setup", "refused", "stall (50 ms)", "wrong words", "gx or fault"};
struct ag7f_result {
    unsigned ran, stop, publish_status, service, opened, closed, steps, failed_step, switching;
    uint32_t failed_status;
    int matched[2], burst;
    uint64_t fence[3];
};
// 1 PASS; -190 not run; -191 publish failed; -192 a service step failed; -193 a store refused; -194 a job stuck 50 ms; -195 wrong words;
// -196 GX or a fault during the rounds.
static inline int ag7f_verdict(const struct ag7f_result *r) {
    if (!r->ran) return -190;
    switch (r->stop) {
    case AG7F_OK: return r->matched[0] == 4 && r->matched[1] == 4 && r->burst == 32 && r->opened == 3 && r->closed == 3 ? 1 : -195;
    case AG7F_PUBLISH: return -191;
    case AG7F_SETUP: return -192;
    case AG7F_REFUSED: return -193;
    case AG7F_TIMEOUT: return -194;
    case AG7F_WORDS: return -195;
    case AG7F_GX: return -196;
    default: return -190;
    }
}
// The published service keeps the probe's clock (owner decision 2: now_us always 0) for every later wait, so G7d-2's poll counter (reset per
// call by g7eClock) cannot bound it. Its idle callback bounds each wait by itself: a poll more than AG7F_GAP_NS after the previous one starts
// a new wait; a wait stops after AG7E_POLLS polls or AG7F_WAIT_NS, whichever comes first.
#define AG7F_GAP_NS 5000000ull     // 5 ms without a poll: the next poll belongs to a new wait (polls inside a wait are ~20 us apart)
#define AG7F_WAIT_NS 50000000ull   // 50 ms, as G7d-2's stall stop
struct ag7f_idle {uint64_t last_ns, start_ns; unsigned polls, waits, stops;};
static inline int ag7f_idle_poll(struct ag7f_idle *s, uint64_t now_ns) {
    if (!s->waits || now_ns - s->last_ns > AG7F_GAP_NS) {s->polls = 0; s->start_ns = now_ns; ++s->waits;}
    s->last_ns = now_ns;
    if (++s->polls > AG7E_POLLS || now_ns - s->start_ns >= AG7F_WAIT_NS) {++s->stops; return 1;}
    return 0;
}
// ---- G7e-1 (PLAN-gpu-G7e.md section 4): the accelerator Metal discovers. Only after G7d-3's rounds through the service passed, before the hold
// (decision 3): IOGPUFamily loaded, AGXAccelerator (AmethystGpuAccelerator.cpp) constructed in a second OSMetaClass window, the three properties
// (decision 4), attach(platform), registerService. Every open of it is refused (decision 2). The driver's hangcheck thread (every 500 ms) reaches
// our ring cache acquire callback; the calls made while the probe holds (it waits on no fence then) are counted as hangcheck ticks.
// Stages as upstream's "metal" row: 1 kext load attempted, 2 parent metaclass found (136 bytes), 3 own class registered, 4 object made, 5 published.
#define AG7G_PARENT_BYTES 136u
#define AG7G_PROPS 3u
static const char *const ag7g_props[AG7G_PROPS][2] = {
    {"MetalPluginName", "NativeAdrenoMetal"}, {"MetalPluginClassName", "NativeAdrenoMetalDevice"}, {"NativeSandboxGrantProcess", "backboardd"}};
#define AG7G_UNSUPPORTED ((int)0xe00002c7)   // kIOReturnUnsupported
// G7f-2d (PLAN-gpu-G7f.md sections 41-42, 50): amethyst-gpu-clients=2 adds SpringBoard (the icons: CoreImage needs the GPU) to backboardd, in
// both the accelerator's forward and the sandbox grant (the zzw patch's comma-separated list). G7f-2h (sections 51-52): =4 adds iconservicesagent
// and Preferences. Any other value: 1, as before. Names match as the zzw grant matches them: a process name holds 16 characters, so an entry of
// 16 or more ("iconservicesagent", 17) is compared by its first 16 ("iconservicesagen"); a shorter one must match whole.
// G7f-2i (section 53): =9 forwards every process (all apps); the grant then lists the system processes seen asking (V47, G7f-2h), as the zzw
// patch has no wildcard (the v47 lesson); apps open through their own profiles.
#define AG7F2I_ALL 9u
// G7f-2j (section 55): =8 is 9 without WidgetRenderer_Default (its RenderBox NULL call, G7f-2i), refused as in G7f-2h until the bridge has it.
#define AG7F2J_ALL_BUT 8u
static inline unsigned ag7f2d_clients(int given, unsigned value) {
    return given && (value == 2u || value == 4u || value == AG7F2J_ALL_BUT || value == AG7F2I_ALL) ? value : 1u;
}
static inline const char *ag7f2d_grant(unsigned clients) {
    if (clients == AG7F2I_ALL)
        return "backboardd,SpringBoard,iconservicesagent,Preferences,Spotlight,mediaserverd,WidgetRenderer_D,CollectionsPoste,PhotosPosterProv";
    if (clients == AG7F2J_ALL_BUT)
        return "backboardd,SpringBoard,iconservicesagent,Preferences,Spotlight,mediaserverd,CollectionsPoste,PhotosPosterProv";
    return clients == 4u ? "backboardd,SpringBoard,iconservicesagent,Preferences" : clients == 2u ? "backboardd,SpringBoard" : "backboardd";
}
static inline int ag7f2d_name_is(const char *name, const char *entry) {
    size_t length = 0;   // no strlen: the archive's import list does not have it
    while (entry[length]) ++length;
    return !strncmp(name, entry, length < 16u ? length : 16u) && (length >= 16u || name[length] == 0);
}
static inline int ag7f2d_forwarded(const char *name, unsigned clients) {
    static const char *const all[4] = {"backboardd", "SpringBoard", "iconservicesagent", "Preferences"};
    if (!name) return 0;
    if (clients == AG7F2I_ALL) return name[0] != 0;   // G7f-2i: every named process
    if (clients == AG7F2J_ALL_BUT) return name[0] != 0 && !ag7f2d_name_is(name, "WidgetRenderer_Default");   // G7f-2j: all but the widget renderer
    const unsigned n = clients == 4u ? 4u : clients == 2u ? 2u : 1u;
    for (unsigned i = 0; i < n; ++i) if (ag7f2d_name_is(name, all[i])) return 1;
    return 0;
}
// G7f-2h: the processes refused a device (every opener the forward does not take), by name: up to AG7F2H_NAMES distinct names with counts;
// later new names only count in other. The caller serializes (AmethystGpuAccelerator.cpp holds a spin flag).
#define AG7F2H_NAMES 8u
struct ag7f2h_refused {char name[AG7F2H_NAMES][17]; uint32_t count[AG7F2H_NAMES]; uint32_t other;};
static inline void ag7f2h_note(struct ag7f2h_refused *r, const char *name) {
    if (!name || !name[0]) name = "?";
    for (unsigned i = 0; i < AG7F2H_NAMES; ++i) {
        if (!r->name[i][0]) {unsigned k = 0; for (; k < 16u && name[k]; ++k) r->name[i][k] = name[k]; r->name[i][k] = 0; r->count[i] = 1; return;}
        if (!strncmp(r->name[i], name, 16)) {++r->count[i]; return;}
    }
    ++r->other;
}
// G7f-2j (section 55): the render server and SpringBoard watched for exits. The accelerator records each one's pid at its opens; the probe asks
// proc_name for that pid every second and logs the exit (the pid gone, or reused by another name) with the uptime. 0: no pid recorded.
#define AG7F2J_WATCH 2u
static const char *const ag7f2j_watched[AG7F2J_WATCH] = {"backboardd", "SpringBoard"};
struct ag7f2j_watch {int pid[AG7F2J_WATCH], last_gone[AG7F2J_WATCH]; uint32_t seen[AG7F2J_WATCH], exits[AG7F2J_WATCH], replaced[AG7F2J_WATCH];};
// An open by name with pid: the watched index it records, or -1. A new pid replaces the old one (a respawn; the exit is logged when the probe sees it).
static inline int ag7f2j_note_open(struct ag7f2j_watch *w, const char *name, int pid) {
    if (!name || pid <= 0) return -1;
    for (unsigned i = 0; i < AG7F2J_WATCH; ++i)
        if (ag7f2d_name_is(name, ag7f2j_watched[i])) {
            if (w->pid[i] != pid) {
                // the old one was not seen gone yet (its successor opened within the probe's second): an exit all the same
                if (w->pid[i] > 0) {w->last_gone[i] = w->pid[i]; ++w->exits[i]; ++w->replaced[i];}
                w->pid[i] = pid; ++w->seen[i];
            }
            return (int)i;
        }
    return -1;
}
// The probe's check of index i, given what proc_name answered for its pid (empty when the process is gone): 1 = it exited (the slot is cleared).
static inline int ag7f2j_check(struct ag7f2j_watch *w, unsigned i, const char *now_name) {
    if (i >= AG7F2J_WATCH || w->pid[i] <= 0) return 0;
    if (now_name && now_name[0] && ag7f2d_name_is(now_name, ag7f2j_watched[i])) return 0;
    w->last_gone[i] = w->pid[i]; w->pid[i] = 0; ++w->exits[i];
    return 1;
}
// G7f-2i: every forwarded opener by name (the driver's own client log holds 8 names): up to AG7F2I_NAMES names with opens and driver refusals;
// later new names only count in other. The caller serializes (the accelerator's spin flag).
#define AG7F2I_NAMES 16u
struct ag7f2i_openers {char name[AG7F2I_NAMES][17]; uint32_t opens[AG7F2I_NAMES], refused[AG7F2I_NAMES]; uint32_t other;};
static inline void ag7f2i_note(struct ag7f2i_openers *o, const char *name, int refused) {
    if (!name || !name[0]) name = "?";
    for (unsigned i = 0; i < AG7F2I_NAMES; ++i) {
        if (!o->name[i][0]) {unsigned k = 0; for (; k < 16u && name[k]; ++k) o->name[i][k] = name[k]; o->name[i][k] = 0; o->opens[i] = 1; o->refused[i] = refused ? 1u : 0u; return;}
        if (!strncmp(o->name[i], name, 16)) {++o->opens[i]; if (refused) ++o->refused[i]; return;}
    }
    ++o->other;
}
// Decision 2: the answer to every open of the accelerator, whatever its type (the plugin's 0x4147 included). G7f replaces this.
static inline int ag7g_open_answer(uint32_t type) {(void)type; return AG7G_UNSUPPORTED;}
enum {AG7G_RUNNING, AG7G_OK, AG7G_KEXT, AG7G_PARENT, AG7G_WINDOW, AG7G_OBJECT, AG7G_ATTACH};
static const char *const ag7g_stop_text[] = {"running", "registered", "kext load failed", "no parent class", "class window failed", "object", "attach failed"};
struct ag7g_result {unsigned ran, stage, stop, registered, parent_bytes, class_bytes, props; int kext; uint32_t status;};
#define AG7G_ROW_EVERY 60u   // a report row every 60 s of the hold, and at its start and end
#define AG7G_OPENS 4u
#define AG7G_ASKERS 12u
struct ag7g_report {
    unsigned property_reads, name_reads, served, refused, open_rows, askers;
    char reader[17], name_reader[17];
    char opener[AG7G_OPENS][17];
    uint32_t open_type[AG7G_OPENS];
    char asker[AG7G_ASKERS][20];
    unsigned asker_reads[AG7G_ASKERS];
};
// The hangcheck count, so "0 hangs" is shown, not assumed. hangs/restarts/failed: native_adreno_recovery[0]/[1]/[2]; guilty/kernel_vm: [6]/[7];
// faults: native_adreno_recovery_fault[0]; submit_*: NativeAdrenoSubmit::stats().
// G7e-1b: timeouts is NativeAdrenoSubmit's count since attach. base_timeouts / base_pauses: that count and the service's pauses between
// zero-timeout polls (native_adreno_wait_outer[2], NativeAdrenoPublish.cpp externalMethod) as the hold starts, after G7d-3's rounds. The service
// splits each fence wait into zero-timeout polls and the core counts every poll that finds its fence not yet written as a timeout (G7e-1's
// boot: 3 before the hold, 0 in it, verdict -208); each such poll of a wait that went on is followed by one pause. So before the hold the two
// must be equal (every timeout an early poll, -209 otherwise), and the hold must add none (-208).
struct ag7g_hang {unsigned ticks, hangs, restarts, failed, guilty, kernel_vm, faults, submit_hangs, poisoned, timeouts, base_timeouts, base_pauses;};
static inline int ag7g_hang_clean(const struct ag7g_hang *h) {
    return !h->hangs && !h->restarts && !h->failed && !h->guilty && !h->kernel_vm && !h->faults && !h->submit_hangs && !h->poisoned &&
           h->timeouts == h->base_timeouts;
}
static inline int ag7g_base_explained(const struct ag7g_hang *h) {return h->base_timeouts == h->base_pauses;}
// 1 PASS; -200 not run; -201 kext load; -202 parent class absent or not 136 bytes; -203 class window; -204 object (allocate, init, size,
// properties); -205 attach; -206 an open was served; -207 too few hangcheck ticks (fewer than the held seconds, or no hold); -208 a hang, restart,
// fault or poisoned job counted, or a timeout counted during the hold; -209 (G7e-1b) timeouts before the hold that are not the service's early
// polls (base_timeouts != base_pauses).
static inline int ag7g_verdict(const struct ag7g_result *r, const struct ag7g_report *p, const struct ag7g_hang *h, unsigned held_s) {
    if (!r->ran) return -200;
    switch (r->stop) {
    case AG7G_OK: break;
    case AG7G_KEXT: return -201;
    case AG7G_PARENT: return -202;
    case AG7G_WINDOW: return -203;
    case AG7G_ATTACH: return -205;
    default: return -204;
    }
    if (!r->registered || r->stage != 5 || r->props != AG7G_PROPS) return -204;
    if (p->served) return -206;
    if (!held_s || h->ticks < held_s) return -207;
    if (!ag7g_hang_clean(h)) return -208;
    return ag7g_base_explained(h) ? 1 : -209;
}
// ---- G7f-0 (PLAN-gpu-G7f.md section 3): the add-on delivered and its two CDHashes in the static trust cache, read only at boot. The lookup is
// the kernel's own pmap_lookup_in_static_trust_cache (query_trust_cache, static type): 0 when absent, else (type << 16) | (flags << 8) | 1.
// Controls: the first entry of Apple's original module must be found (the lookup works), a hash in no module must not be. Install counters and
// the extensions mount from the kernel's add-on code (kern_exec.c native_gpu_addon_*). Checked on the host by check-owner-trust.py.
// M1 add-on (CI run 47489867581, device 354a1bc, adreno740 e999be7; 2026-12-05). Before: ac372c31.. / c09bf0ba.. (add-on 2d9c3790, kept in
// ~/unixnu/gpu-addon-2d9c3790).
#ifdef AMETHYST_GR2D   // gr2d (PLAN-min-boots.md 16): CI run 51958551236 (device aae698c, the same plugin patches, + Mesa patch gr2d-a810-sysmem-vpc; 2026-12-26), ~/unixnu/gpu-addon-gr2d
#define AG7H_VULKAN {0x68, 0x88, 0xbc, 0xb6, 0x9b, 0x91, 0xc6, 0x7a, 0x41, 0xce, 0x39, 0x24, 0x18, 0x69, 0xae, 0xae, 0x70, 0x01, 0xa7, 0x47}   // NativeAdrenoMetal.bundle/libvulkan_freedreno.dylib
#define AG7H_METAL {0x8a, 0xb3, 0xf7, 0x42, 0x6a, 0x10, 0xbc, 0x19, 0x31, 0xda, 0x59, 0x0d, 0x90, 0xc8, 0xce, 0xea, 0xad, 0xc0, 0x16, 0x3a}    // NativeAdrenoMetal.bundle/NativeAdrenoMetal
#else
#define AG7H_VULKAN {0xbb, 0x3f, 0x8f, 0xd7, 0x3f, 0xe8, 0xa8, 0x73, 0x21, 0x8e, 0xb2, 0x58, 0x76, 0xf0, 0x97, 0x44, 0x78, 0x1a, 0xd8, 0x23}   // NativeAdrenoMetal.bundle/libvulkan_freedreno.dylib
// G8d: CI run 50524900027 (device 533bf91, plugin patches g8b2 + g8d; 2026-12-20). Before: 16ae489a.. (G8b-2 run 49524787721, ~/unixnu/gpu-addon-g8b2).
// G8d boot 2: CI run 50611368170 (device c97e138, plugin patches g8b2 + g8d + g8d2; 2026-12-20). Before: 63c4b270.. (G8d run 50524900027).
#define AG7H_METAL {0x6f, 0x7e, 0xd2, 0x7d, 0x6a, 0xd7, 0xd4, 0xd5, 0xad, 0x98, 0x82, 0x81, 0xd3, 0x89, 0x99, 0xfb, 0x7b, 0x4c, 0x16, 0x65}    // NativeAdrenoMetal.bundle/NativeAdrenoMetal
#endif
#define AG7H_APPLE {0x00, 0x1a, 0x98, 0x18, 0xb5, 0x74, 0xc0, 0xc8, 0xc7, 0x2c, 0xea, 0xad, 0xad, 0x0c, 0xdb, 0x45, 0xf0, 0x9a, 0x5d, 0xe9}    // original static module 1, entry 0
#define AG7H_ABSENT {0x4c, 0x69, 0xaa, 0x19, 0x5a, 0x0c, 0x93, 0x23, 0xfd, 0x91, 0xe3, 0x72, 0x64, 0x61, 0x19, 0xfa, 0x8e, 0x72, 0x6d, 0x91}   // sha256("amethyst G7f-0 absent control")[:20]
#define AG7H_FILES 6
#define AG7H_FILES_W4 8   // W4 (amethyst-wifi=7): M1's 6 + wifi-bin/wifiFirmwareLoader + etc/wifi/wpa_supplicant.conf (make-w4-addon.py)
#define AG7H_FILES_G9A 5  // g9a: + NativeMetal.bundle's four files and NativeMetal.publish (make-g9a-addon.py); only with the driver that has the plugin choice
#define AG7H_FILES_G8D 1  // G8d boot 1 (amethyst-stage=g8d): + addons/NativeAdrenoMetal.cacheexport (make-w4-addon.py AMETHYST_CACHE_EXPORT=1)
struct ag7h_trust {
    unsigned ran;
    uint32_t apple, vulkan, metal, absent;                      // lookup results
    int files, written, same, failed, error;                    // native_gpu_addon_files .. _error
    int stage, status, stage2, status2, stage3, status3;        // extensions, daemons, wallpaper mounts (5 = mounted)
    int expected;                                               // files the add-on must hold (0 = AG7H_FILES); set by the caller
};
// 1 PASS; -210 not run; -211 the Apple control not found (the lookup does not see the static cache); -212 the absent control found; -213 the
// Vulkan library's hash missing; -214 the plugin's hash missing; -215 the add-on not installed whole (files, failures, written + same);
// -216 the extensions mount not done (stage 5, status 0). The daemons and wallpaper mounts are logged only (this add-on has neither).
static inline int ag7h_verdict(const struct ag7h_trust *t) {
    if (!t->ran) return -210;
    if (!(t->apple & 1u)) return -211;
    if (t->absent) return -212;
    if (!(t->vulkan & 1u)) return -213;
    if (!(t->metal & 1u)) return -214;
    const int want = t->expected ? t->expected : AG7H_FILES;
    if (t->files != want || t->failed || t->written + t->same != want) return -215;
    return t->stage == 5 && t->status == 0 ? 1 : -216;
}
// ---- G7f-1 (PLAN-gpu-G7f.md sections 8-9): the first user client, backboardd, with amethyst-gpu-live=1 only (absent = G7f-0 unchanged). ----
// Handover: our G5b context made the driver's board context (AmethystGpuLive.cpp), publish turns table switching on, mode 1 (the CPU writes TTBR0
// with the GPU idle). Self-test (decision 3): before any open, a kernel job from a fresh process table carries CP_SMMU_TABLE_UPDATE naming the
// kernel's own table; the bank's TTBR0 is read back after it: still the process table = the SQE did not take the packet from an IB (pass).
enum {AG7I_SELF_RUNNING, AG7I_SELF_IGNORED, AG7I_SELF_ACCEPTED, AG7I_SELF_STUCK, AG7I_SELF_SETUP};
static const char *const ag7i_self_text[] = {"running", "ignored (TTBR0 unchanged)", "ACCEPTED (TTBR0 switched by the IB)", "stuck", "setup"};
struct ag7i_self {unsigned ran, stop, step; uint32_t status, fence; uint64_t kernel_ttbr0, process_ttbr0, seen;};
static inline unsigned ag7i_self_judge(uint32_t status, uint64_t kernel_ttbr0, uint64_t process_ttbr0, uint64_t seen) {
    if (status == 0xe00002d6u) return AG7I_SELF_STUCK;   // kIOReturnTimeout
    if (status) return AG7I_SELF_SETUP;
    if (seen == process_ttbr0 && seen != kernel_ttbr0) return AG7I_SELF_IGNORED;
    return seen == kernel_ttbr0 ? AG7I_SELF_ACCEPTED : AG7I_SELF_SETUP;
}
// The live hold: GX on until reboot (decision 6 of section 5); a row every AG7G_ROW_EVERY s; the verdict once at hold seconds; 70.0 C, an SMMU
// fault, lost GX or a failed read closes the service (every driver access refused) and the watch goes on, no power-down.
// GR-1a2: AG7I_CLOSED_RESET, a failed planned GPU reset (its own reason: no SMMU fault is counted for it; the verdict -231).
enum {AG7I_LIVE, AG7I_CLOSED_HOT, AG7I_CLOSED_FAULT, AG7I_CLOSED_GX, AG7I_CLOSED_IO, AG7I_CLOSED_RESET};
static const char *const ag7i_close_text[] = {"open", "closed: 70.0 C", "closed: SMMU fault", "closed: GX lost", "closed: read failed", "closed: GPU reset failed"};
struct ag7i_live {
    unsigned ran, handed, mode, forward, closed, closed_at, served, forwarded, forward_refused, refused, switches_cpu, live_vms, faults, hangs, poisoned,
             stalls, stall3, verdict_at,
             submits, completed, stuck_s, stuck, stuck_at,   // G7f-1b: a job submitted and not completed, completions unchanged for AG7I_STUCK_S
             ring_dead, dead_at,   // G7f-1c-a: the driver's ring or submit object poisoned (native_adreno_health [0]/[1]), and when first seen
             pending, leak_s, leak_at;   // G7f-1d: dead clients' connections whose teardown failed (retried), the longest pending (s), when -234 was first seen
    uint32_t switching;
    int self_verdict;
};
// 1 PASS; -220 not run; -221 no handover (switching != 0 or table mode != 1); -222 the SQE took the table update from an IB; -223 the self-test job
// stuck; -224 the self-test could not be set up; -225 no open of backboardd served; -226 no user job switched tables; -227 a fence refusal;
// -228 an SMMU fault, hang or poisoned job; -229 the service closed before the verdict (heat, GX, read); -230 (G7f-1b) a stuck job: submitted >
// completed with no completion for AG7I_STUCK_S seconds (G7f-1 passed one stuck from ~120 s; decision 2 of section 13); -233 (G7f-1c-a) the
// driver's ring or submit object poisoned: every later wait fails (G7f-1/G7f-1b: a refused snapshot read did this; PLAN-gpu-G7f.md section 15);
// -231 (GR-1a2) the service closed by a failed planned GPU reset;
// -234 (G7f-1d) a dead client's connection still live AG7I_LEAK_S after its close (the teardown retries did not finish it; section 22).
#define AG7I_STUCK_S 10u
#define AG7I_LEAK_S 10u
#define AG7I_DIAG_EVERY 10u   // G7f-1b: the driver's diagnostics at most every 10 s, printed only when they changed
// G7f-1e P1/P2 (PLAN-gpu-G7f.md section 24): the power readings at the driver's hook, {window (0 GPU, 1 GMU), byte offset}, reads only.
#define AG7K_POWER_WORDS 12u
#define AG7K_POWER_DEAF 6u   // the 0x092a word
static const uint32_t ag7k_power_regs[AG7K_POWER_WORDS][2] = {
    {0, 0x0012u * 4u}, {0, 0x006au * 4u}, {0, 0x009au * 4u}, {0, 0x009fu * 4u},   // RBBM_STATUS, RBBM_INT_0_STATUS, RBBM_CLOCK_CNTL_GLOBAL, RBBM_CGC_P2S_STATUS
    {0, 0x0806u * 4u}, {0, 0x0807u * 4u}, {0, 0x092au * 4u}, {0, 0x08b5u * 4u},   // CP_RB_RPTR, CP_RB_WPTR, 0x092a, CP_INTERRUPT_STATUS_GLOBAL
    {1, 0x57c40u}, {1, 0x57c4cu}, {1, 0x57c30u}, {1, 0x46fa4u}};                  // GMU AO: AHB_FENCE_CTRL, AHB fence status, CX busy, RPMh power state
static inline int ag7i_self_verdict(const struct ag7i_self *t) {
    if (!t->ran) return -224;
    return t->stop == AG7I_SELF_IGNORED ? 1 : t->stop == AG7I_SELF_ACCEPTED ? -222 : t->stop == AG7I_SELF_STUCK ? -223 : -224;
}
static inline int ag7i_verdict(const struct ag7i_live *l, unsigned refused) {
    if (!l->ran) return -220;
    if (!l->handed || l->switching || l->mode != 1) return -221;
    if (l->self_verdict != 1) return l->self_verdict;
    if (l->closed) return l->closed == AG7I_CLOSED_FAULT ? -228 : l->closed == AG7I_CLOSED_RESET ? -231 : -229;
    if (l->ring_dead) return -233;
    if (refused) return -227;
    if (l->faults || l->hangs || l->poisoned) return -228;
    if (l->stuck) return -230;
    if (l->leak_s >= AG7I_LEAK_S) return -234;
    if (!l->served) return -225;
    return l->switches_cpu ? 1 : -226;
}
// G7f-2k (PLAN-gpu-G7f.md section 57): are a closed client's GPU buffers freed? The driver's client record keeps its row (0..3, 4 the shared
// row) only while the connection is live and sets 0xff when the close finishes, so the probe remembers the row each second. A close (the record's
// close count grew) reports the row it had (AG7F2K_UNSEEN if the record never showed one) and arms a follow-up read 5 s later.
#define AG7F2K_UNSEEN 0xffu
#define AG7F2K_AFTER_S 5u
struct ag7f2k_rec {uint32_t row, closes, due, due_row;};
static inline void ag7f2k_init(struct ag7f2k_rec *r) {r->row = AG7F2K_UNSEEN; r->closes = 0; r->due = 0; r->due_row = AG7F2K_UNSEEN;}
// One second of one record (slot: the driver's row now; closes: its close count). 1 = a close landed, *row_out its row.
static inline int ag7f2k_close(struct ag7f2k_rec *r, uint32_t slot, uint32_t closes, unsigned t, uint32_t *row_out) {
    int closed = 0;
    if (closes != r->closes) {
        r->closes = closes; *row_out = r->row; closed = 1;
        if (r->row <= 4u) {r->due = t + AG7F2K_AFTER_S; r->due_row = r->row;}
        r->row = AG7F2K_UNSEEN;
    }
    if (slot <= 4u) r->row = slot;   // a reopen in the same second: its new row
    return closed;
}
// 1 = the follow-up of the last close is due now, *row_out its row (once).
static inline int ag7f2k_due(struct ag7f2k_rec *r, unsigned t, uint32_t *row_out) {
    if (!r->due || t < r->due) return 0;
    *row_out = r->due_row; r->due = 0;
    return 1;
}
#endif
