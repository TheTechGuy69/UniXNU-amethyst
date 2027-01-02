#!/usr/bin/env python3
"""G7d-3: build scripts/log/gpu-g7d3-build/libAmethystGpuG7d3.a (with amethyst-gpu-guards=0: G7d-2's in-kernel client test, then
NativeAdreno published (native_adreno_publish) and the same rounds through the published service, behind the same offset fence and zero clock;
then the hold for amethyst-gpu-hold seconds; the service is closed before the power-down). Still mode 22. Absent = G7c. PLAN-gpu-G7d.md section 16.

The archive = G7d-2's objects + NativeAdrenoPublish (its __mod_init_func stripped and __GLOBAL__sub_I_NativeAdrenoPublish.cpp made global, so the
display probe constructs its classes in its own OSMetaClass window, owner decision 1) + AmethystGpuPublish (the rounds through the service).
Checks, all fatal:
  * check-gpu-chain.py: the real probe's whole stage chain on the host, for every sheng-gpu-power value, and its mutants (added 2026-11-26 after
    G4d-2 skipped the pool test and every later stage);
  * check-gpu-cx.c (G2, the pool test's mode range) and check-gpu-mode.c;
  * check-rtc.py (the real AmethystRtc.cpp against a model SPMI arbiter, and its mutants);
  * derive-g6-ring.py (G6b's ring words rebuilt from the pinned register database; no register in a CP protect range);
  * check-gpu-g6c.c (mode 22: guard, 16 blits draw exactly the picture inside the mapping, console check, verdicts);
  * check-gpu-g6b.c (mode 21: guard, ring framing, pixels, verdicts);
  * check-gpu-g6a.c (mode 20: the write-pointer guard, ring words, content check, verdicts);
  * check-gpu-g5f.c (mode 19: the SMC, region, secure-exit and list guards, verdicts);
  * check-gpu-g5e.c (mode 18: the CP start's guard, ring words, verdicts);
  * check-gpu-g5d.c (mode 17: hw_init's table, guard, failures, verdicts, the screen);
  * check-gpu-g5c.c (mode 16: the SQE copy and read-back);
  * check-gpu-g5b.c (mode 15: the 18-store guard, gate and verdict);
  * check-gpu-g5b0.c (mode 14: the bank survey, reads only);
  * check-gpu-g5a.c (mode 13: the 22 reads behind their gate, no store);
  * check-gpu-g5.c (mode 12: G4f's sequence + Linux's power-down, every wait and access failing, refusals);
  * check-gpu-g4f.c (mode 11: the real cold start and G4f sequence, 173 stores, the clean stop, refusals);
  * check-gpu-g4e.c (mode 10: the real cold start and HFI protocol, 168 stores, failures at each command, altered messages refused);
  * the host tests check-gpu-g3c.c (the real kit against a software GPU SMMU: pinned encoder values, 17-store flow, failure paths, guard) and
    check-gpu-g4a.c (mode 6 = 29 reads, 0 writes, V39 mask, verdicts) and
    check-gpu-g4b.c (mode 7: the 29/34 guarded GPUCC+vote stores, leave-on-timeout, bounded waits, guard refusals, verdicts) and
    check-gpu-g4c.c (mode 8: read only, the GMU clock gate keeps the windows untouched, verdicts) and
    check-gpu-g4d.c (mode 9: the REAL ShengGmu.c over simulated windows through the guard: 163-store plan, failures at every store, refusals) pass;
  * no static initializer in any object;
  * every undefined symbol is defined inside the archive or is on IMPORTS below (kernel / IOKit): nothing that maps or writes device memory other than
    IODeviceMemory::withRange + IOMemoryDescriptor::map (the probe's own GPUCC / SMMU windows and NativeAdrenoMemory's pool wrap);
  * every undefined symbol that is not defined here exists in the kernel the images are linked against (if the kernel file is present).
The store proof on the probe object (which addresses, which store instructions) is done separately (verify-g4a)."""
import hashlib, json, os, re, subprocess
from pathlib import Path

KIT = Path(__file__).resolve().parent
PROJECT = KIT.parents[2]
spec = __import__('importlib.util').util.spec_from_file_location('compile_gpu', KIT / 'compile-gpu.py')
cg = __import__('importlib.util').util.module_from_spec(spec); spec.loader.exec_module(cg)
ct = cg.ct
# G7e-0: AMETHYST_GPU_STAGE=g7e0 (set by build-gpu-g7e0.py together with AMETHYST_ADRENO_SRC) = the same objects and checks into
# gpu-g7e0-build/libAmethystGpuG7e0.a; absent = G7d-3.
STAGE = __import__('os').environ.get('AMETHYST_GPU_STAGE', 'g7d3')
# G7e-1: AMETHYST_GPU_STAGE=g7e1 (build-gpu-g7e1.py) adds AmethystGpuMetal.o, AmethystGpuAccelerator.late.o and the IOAcceleratorES bindings
# object (PLAN-gpu-G7e.md section 4); every G7d-3 check stays.
# G7e-1b: AMETHYST_GPU_STAGE=g7e1b (build-gpu-g7e1b.py) = G7e-1's objects and checks from the G7e-1b sources (the hold judged by what it adds; the
# timeouts before it checked against the service's pauses) into gpu-g7e1b-build/libAmethystGpuG7e1b.a, so G7e-1's archive stays as it was booted.
# G7f-0: AMETHYST_GPU_STAGE=g7f0 (build-gpu-g7f0.py) = G7e-1b + AmethystGpuTrust.o (the static trust cache lookups and the add-on counters,
# read only) into gpu-g7f0-build/libAmethystGpuG7f0.a.
# G7f-1: AMETHYST_GPU_STAGE=g7f1 (build-gpu-g7f1.py) = G7f-0 + AmethystGpuLive.o + NativeAdrenoGpuContext.o with its file-static board_gpu_context
# made global (llvm-objcopy; only that symbol's binding changes, checked) + the accelerator's backboardd forward, into gpu-g7f1-build.
# G7f-1b: AMETHYST_GPU_STAGE=g7f1b (build-gpu-g7f1b.py) = G7f-1's objects and checks from the G7f-1b sources (the diagnostics dump, the stuck-job
# verdict) into gpu-g7f1b-build/libAmethystGpuG7f1b.a, so G7f-1's archive stays as it was booted.
# G7f-1c-a: AMETHYST_GPU_STAGE=g7f1ca (build-gpu-g7f1ca.py, with AMETHYST_ADRENO_SRC = the NativeAdreno pin that no longer poisons the ring on a
# refused snapshot read and counts a hang after 2 s) = G7f-1b's objects and checks from the G7f-1c-a sources into gpu-g7f1ca-build/libAmethystGpuG7f1ca.a.
# G7f-1d: AMETHYST_GPU_STAGE=g7f1d (build-gpu-g7f1d.py): the early WPTR kick, teardown retries, slot rows, amethyst-gpu-wptr-sync (PLAN-gpu-G7f.md section 22).
# G7f-1e: AMETHYST_GPU_STAGE=g7f1e (build-gpu-g7f1e.py): live BO accounting, power readings at the driver's hook, [pwr]/[mem] rows, amethyst-gpu-wptr-twice (sections 24-26).
# G7f-1f: AMETHYST_GPU_STAGE=g7f1f (build-gpu-g7f1f.py): the map wait kicks the CP (1 ms slices), map-wait counters (sections 27-28).
# g7f1et: AMETHYST_GPU_STAGE=g7f1et (build-gpu-g7f1et.py): G7f-1f + the first temperature read retried 5 times (section 30); wptr-twice on its command line.
# G7f-1g: AMETHYST_GPU_STAGE=g7f1g (build-gpu-g7f1g.py): the map idle hook, refused wait lengths, the display's fence reader (section 31).
# G7f-1h: AMETHYST_GPU_STAGE=g7f1h (build-gpu-g7f1h.py): NativeAdreno's native_adreno_fences for the display's CPU copy (section 32).
# D0: AMETHYST_GPU_STAGE=d0 (build-gpu-d0.py): G7f-1h + AmethystDramSurvey.o (log only, amethyst-dram-map=1; PLAN-dram-map-D-2026-12-03.md 7-9).
if STAGE not in ('g7d3', 'g7e0', 'g7e1', 'g7e1b', 'g7f0', 'g7f1', 'g7f1b', 'g7f1ca', 'g7f1d', 'g7f1e', 'g7f1f', 'g7f1et', 'g7f1g', 'g7f1h', 'd0', 'g7f2a', 'g7f2b', 'g7f2e', 'g7f2f', 'g7f2d', 'g7f2h', 'g7f2i', 'g7f2j', 'g7f2k', 'w3'): raise SystemExit(f'unknown AMETHYST_GPU_STAGE {STAGE}')
G7E1 = STAGE in ('g7e1', 'g7e1b', 'g7f0', 'g7f1', 'g7f1b', 'g7f1ca', 'g7f1d', 'g7f1e', 'g7f1f', 'g7f1et', 'g7f1g', 'g7f1h', 'd0', 'g7f2a', 'g7f2b', 'g7f2e', 'g7f2f', 'g7f2d', 'g7f2h', 'g7f2i', 'g7f2j', 'g7f2k', 'w3')
G7F0 = STAGE in ('g7f0', 'g7f1', 'g7f1b', 'g7f1ca', 'g7f1d', 'g7f1e', 'g7f1f', 'g7f1et', 'g7f1g', 'g7f1h', 'd0', 'g7f2a', 'g7f2b', 'g7f2e', 'g7f2f', 'g7f2d', 'g7f2h', 'g7f2i', 'g7f2j', 'g7f2k', 'w3')
G7F1 = STAGE in ('g7f1', 'g7f1b', 'g7f1ca', 'g7f1d', 'g7f1e', 'g7f1f', 'g7f1et', 'g7f1g', 'g7f1h', 'd0', 'g7f2a', 'g7f2b', 'g7f2e', 'g7f2f', 'g7f2d', 'g7f2h', 'g7f2i', 'g7f2j', 'g7f2k', 'w3')
G7F1D = STAGE in ('g7f1d', 'g7f1e', 'g7f1f', 'g7f1et', 'g7f1g', 'g7f1h', 'd0', 'g7f2a', 'g7f2b', 'g7f2e', 'g7f2f', 'g7f2d', 'g7f2h', 'g7f2i', 'g7f2j', 'g7f2k', 'w3')
G7F1E = STAGE in ('g7f1e', 'g7f1f', 'g7f1et', 'g7f1g', 'g7f1h', 'd0', 'g7f2a', 'g7f2b', 'g7f2e', 'g7f2f', 'g7f2d', 'g7f2h', 'g7f2i', 'g7f2j', 'g7f2k', 'w3')
G7F1H = STAGE in ('g7f1h', 'd0', 'g7f2a', 'g7f2b', 'g7f2e', 'g7f2f', 'g7f2d', 'g7f2h', 'g7f2i', 'g7f2j', 'g7f2k', 'w3')
D0 = STAGE in ('d0', 'g7f2a', 'g7f2b', 'g7f2e', 'g7f2f', 'g7f2d', 'g7f2h', 'g7f2i', 'g7f2j', 'g7f2k', 'w3')   # G7f-2a keeps D0's objects (survey gated off)
BOARD_CONTEXT = '__ZL17board_gpu_context'
ACCEL_INIT = '__GLOBAL__sub_I_AmethystGpuAccelerator.cpp'
ACCEL_ABI = PROJECT / 'UniXNU/scripts/data/ioaccelerator-base-abi.json'   # the audited original base (UniXNU audit-target-accelerator-base.py)
ACCEL_HEADER = PROJECT / 'UniXNU/drivers/AdrenoMetal'                      # OriginalAcceleratorABI.h
CANDIDATE = PROJECT / 'UniXNU/out/amethyst/ipados-17.7.11-21H461/amethyst/tree/build/xnu-prelink/native-owner-mobile-graphics-candidate.macho'
OUT = KIT / f'gpu-{STAGE}-build'
OBJ = OUT / 'obj'
ARCHIVE = OUT / f'libAmethystGpu{STAGE.capitalize()}.a'
PUBLISH_INIT = '__GLOBAL__sub_I_NativeAdrenoPublish.cpp'
PROBE = KIT / 'AmethystGpuCxProbe.cpp'
ADRENO_OBJS = ['NativeAdrenoSha256', 'NativeAdrenoMemory', 'NativeAdrenoSmmuMemory', 'NativeAdrenoVm', 'NativeAdrenoGmuMemory', 'NativeAdrenoSmmuContext',
               'NativeAdrenoGmuContext', 'NativeAdrenoCpu', 'NativeAdrenoGpuContext', 'NativeAdrenoRing', 'NativeAdrenoCpInit', 'NativeAdrenoPwrup',
               'NativeAdrenoSubmit', 'NativeAdrenoTimer', 'NativeAdrenoUserClient', 'NativeAdrenoProfile']   # G7d-2: the client core; never NativeAdrenoPublish
KIT_OBJS = ['ArmSmmu4K', 'ArmSmmu4KContext', 'ArmSmmu4KLive', 'ArmSmmu4KMmio', 'ArmSmmu4KProgram', 'ArmSmmu4KStreams', 'ArmSmmu4KTableMemory',
            'ArmSmmu4KAudit']
KIT_C_EXTRA = [(KIT / 'ShengGmuVotes.c', 'ShengGmuVotes'), (cg.SOC / 'ShengGmuCommandDb.c', 'ShengGmuCommandDb'), (cg.HFI / 'AdrenoHfiVotes.c', 'AdrenoHfiVotes'),
               (cg.HFI / 'AdrenoHfiStartup.c', 'AdrenoHfiStartup'), (cg.HFI / 'AdrenoHfi.c', 'AdrenoHfi'), (cg.SOC / 'ShengGmu.c', 'ShengGmu'), (cg.HFI / 'AdrenoFirmware.c', 'AdrenoFirmware'), (cg.PM4 / 'AdrenoPM4.c', 'AdrenoPM4'), (KIT / 'AmethystSmc.c', 'AmethystSmc')]
PUBLISH_IMPORTS = {l.strip() for l in (KIT / 'gpu-g7d3-imports.txt').read_text().splitlines() if l.strip() and not l.startswith('#')}   # reviewed list, one symbol a line (G7d-3)
if G7E1: PUBLISH_IMPORTS |= {l.strip() for l in (KIT / 'gpu-g7e1-imports.txt').read_text().splitlines() if l.strip() and not l.startswith('#')}   # G7e-1's additions
if G7F0: PUBLISH_IMPORTS |= {l.strip() for l in (KIT / 'gpu-g7f0-imports.txt').read_text().splitlines() if l.strip() and not l.startswith('#')}   # G7f-0's additions
if G7F1: PUBLISH_IMPORTS |= {l.strip() for l in (KIT / 'gpu-g7f1-imports.txt').read_text().splitlines() if l.strip() and not l.startswith('#')}   # G7f-1's additions
if G7F1D: PUBLISH_IMPORTS |= {l.strip() for l in (KIT / 'gpu-g7f1d-imports.txt').read_text().splitlines() if l.strip() and not l.startswith('#')}   # G7f-1d's additions
if G7F1E: PUBLISH_IMPORTS |= {l.strip() for l in (KIT / 'gpu-g7f1e-imports.txt').read_text().splitlines() if l.strip() and not l.startswith('#')}   # G7f-1e's additions
if G7F1H: PUBLISH_IMPORTS |= {l.strip() for l in (KIT / 'gpu-g7f1h-imports.txt').read_text().splitlines() if l.strip() and not l.startswith('#')}   # G7f-1h's addition
if D0: PUBLISH_IMPORTS |= {l.strip() for l in (KIT / 'gpu-d0-imports.txt').read_text().splitlines() if l.strip() and not l.startswith('#')}   # D0's survey
KERNEL = PROJECT / 'UniXNU/out/amethyst/ipados-17.7.11-21H461/amethyst/kernel/kernel.macho'
# Imports from the kernel / IOKit / compiler runtime (the closure of the objects above minus what they define, checked 2026-11-25).
IMPORTS = {
    '_IOFreeData', '_IOMalloc_internal', '_KHEAP_DATA_BUFFERS', '_KHEAP_DEFAULT', '_PAGE_SHIFT_CONST', '__ZN14IODeviceMemory9withRangeEyy',
    '__ZN18IOMemoryDescriptor16withAddressRangeEyyjP4task', '__ZN24IOBufferMemoryDescriptor17inTaskWithOptionsEP4taskjmm',
    '__ZN24IOBufferMemoryDescriptor22inTaskWithPhysicalMaskEP4taskjyy', '__Znwm', '___stack_chk_fail', '___stack_chk_guard',
    '___ubsan_handle_negate_overflow_minimal', '___ubsan_handle_add_overflow_minimal', '__disable_preemption', '__enable_preemption', '_bzero', '_gPhysBase', '_gPhysSize', '_kernel_map',
    '_kernel_task', '_mach_absolute_time', '_memmove', '_page_size', '_phystokv', '_pmap_cache_attributes', '_pmap_set_cache_attributes',
    '_vm_map_page_size',
    # the probe itself
    '__ZN18IOMemoryDescriptor3mapEj', '__ZN11IOMemoryMap17getVirtualAddressEv', '__ZN11IOMemoryMap9getLengthEv', '__ZNK11IOMemoryMap9getLengthEv',
    '__ZNK8OSObject7releaseEv', '__ZNK15OSMetaClassBase7releaseEv', '_IOLog', '_IOSleep', '_IODelay', '_PE_parse_boot_argn', '_PE_parse_boot_arg_str', '_proc_selfpid', '_kernel_thread_start',
    '_thread_deallocate', '_memcpy', '_absolutetime_to_nanoseconds', '_memcmp',   # G4e: queued payload against the logged one
    '_PE_current_console', '_amethyst_boot_log_flush', '_snprintf',   # G5d: the framebuffer, the log flush before each access, its two lines
    '_pmap_valid_address',   # G5f: the zap region check
    '_clock_set_calendar_microtime', '_clock_get_calendar_microtime',   # RTC step 2
    '_disableConsoleOutput',   # G6d: the video console off while the frame is on the screen (amethyst-gpu-quiet=1)
    '__ZdlPvm',   # G5b: operator delete in NativeAdrenoGpuContext (process VMs; not reached by bring-up)
    '_proc_name',   # G7f-2j: the exit watch (backboardd/SpringBoard pids)
    '_PE_parse_boot_arg_str',   # G8a boot 2: amethyst-stage (the on-screen stage name)
} | PUBLISH_IMPORTS
# Defined by this image's display archive (package/AmethystDisplayOnlyProbe.cpp), not by the kernel file checked below.
# G8a: amethyst_gpu_g8_row is a weak reference of the probe (the [g8] row); the G8 display archive (XNU_G8_PRESENTER=1, NativeGOPPresenter.cpp)
# defines it; without that archive it resolves to 0 and the watcher skips the call.
IMAGE_DEFINED = {'_native_adreno_publish_classes', '_amethyst_gpu_g8_row', '_amethyst_stage_status'}   # G8a boot 2: the stage's screen status (weak)
# G8b-2: the -816 rule's inputs, weak: the presenter's frames seen (display archive) and the touch press count (touch archive).
IMAGE_DEFINED |= {'_amethyst_g8_offers', '_amethyst_touch_presses'}
# G8b-5: weak too: the thread dump (this image's XNU, patches/xnu/amethyst-thread-dump.patch) and the presenter's overdue rows (display archive).
IMAGE_DEFINED |= {'_amethyst_threads_dump', '_native_gop_overdue_rows'}
# G8d boot 2 (PLAN-gpu-G8.md 13.29), weak: the display power state (display archive, slot 229), the panel start and the keyboard lookup
# watch (touch archive with AMETHYST_G8D2=1).
IMAGE_DEFINED |= {'_native_legacy_display_power_state', '_amethyst_panel_start_mode', '_amethyst_lookup_watch_on', '_amethyst_lookup_watch_stats'}
# W5c A4 (owner 2026-12-23), weak: the panel's last brightness level (touch archive, AmethystPanel.cpp native_panel_stats[11]) for the
# -816/silent rest at the lock fade (amethyst-webkit-lc bit 256).
IMAGE_DEFINED |= {'_native_panel_stats'}
# W5c A6 (owner 2026-12-23), weak: Volume Up held with digit keys on (touch archive, ShengHidInput patch 0006) for the digit guide
# (amethyst-webkit-lc bit 4096); never which digit was tapped.
IMAGE_DEFINED |= {'_native_hid_digit_guide'}
# GR-1a (PLAN-gpu-GR.md, AMETHYST_GR1A=1): the presenter's counters the planned reset judges by (NativeGOPPresenter.cpp, weak here).
if os.environ.get('AMETHYST_GR1A') == '1':
    IMAGE_DEFINED |= {'_native_gop_gpu_offers', '_native_gop_gpu_completions', '_native_gop_gpu_failures', '_native_gop_gpu_off'}
# GR-1a2 (AMETHYST_GR1A2=1), weak: the display's freeze (NativeLegacyDisplay.cpp, display archive) and XNU's reboot_kernel (kern_shutdown.c,
# the H1 halt path) for the restart 60 s after a failed reset. The image script checks all of them in the final kernel.
if os.environ.get('AMETHYST_GR1A2') == '1':
    IMAGE_DEFINED |= {'_native_legacy_frozen', '_native_legacy_frozen_counts'}
    IMPORTS |= {'_reboot_kernel'}
# GR-1b (AMETHYST_GR1B=1), weak: the presenter's finished frames, counted failures and hang window (NativeGOPPresenter.cpp, display archive).
if os.environ.get('AMETHYST_GR1B') == '1':
    IMAGE_DEFINED |= {'_native_gop_gpu_last_done', '_native_gop_gpu_counted_failures', '_native_gop_gpu_window', '_native_gop_gpu_refused'}
    IMPORTS |= {'_strlen'}   # NativeAdrenoHang.h compares process names
# gr2c (AMETHYST_GR2C=1), weak: the lost frames' count and age for the screen (display archive, NativeGOPPresenter.cpp).
if os.environ.get('AMETHYST_GR2C') == '1': IMAGE_DEFINED |= {'_amethyst_stage_late'}
if os.environ.get('AMETHYST_GR2F') == '1': IMAGE_DEFINED |= {'_amethyst_boot_log_fault'}   # gr2f-log: BootLog.c, the fault record's own blocks (weak)
if os.environ.get('AMETHYST_G9A') == '1': IMAGE_DEFINED |= {'_native_gop_wait_stats', '_native_legacy_cpu_shown', '_native_legacy_hold'}   # g9a-nm-fix-1: the held picture; g9a-wait: the row "last step" (display archive, weak)
if os.environ.get('AMETHYST_G9A') == '1': IMAGE_DEFINED |= {'_amethyst_surface_maker_counts'}   # g9a-nm-fix-2: who made the pictures (the kernel, patches/xnu/amethyst-surface-maker.patch, weak)
if os.environ.get('AMETHYST_G9A') == '1': IMPORTS |= {'_thread_tid', '_current_thread_aborted', '_get_system_inshutdown', '_proc_signal', '__ZN12IOUserClient17mapClientMemory64EjP4taskjy', '__ZN8OSString11withCStringEPKc'}   # g9a: ends a process that still runs NativeMetal after the way back; call 0x4d41 maps inside the driver; the plugin's names. All of them are in 21H461's kernel; _thread_tid (g9a-nm-fix-6): whose GPU job an RGB copy was
# gr2b (AMETHYST_GR2B=1), weak: the touch worker's counters (touch archive) and the CPU copy's time (display archive) for the [gr2b] rows; the image script
# checks all of them in the final kernel. ml_phys_read_word: XNU's own reader of RAM, for the buffers of a hung job.
if os.environ.get('AMETHYST_GR2B') == '1':
    IMAGE_DEFINED |= {'_amethyst_touch_3_state', '_amethyst_touch_polls', '_amethyst_touch_frames', '_amethyst_touch_hid_published', '_native_legacy_copy_n', '_native_legacy_copy_sum'}
    IMPORTS |= {'_ml_phys_read_word'}


def run(cmd):
    return subprocess.run([str(c) for c in cmd], check=True, capture_output=True, text=True).stdout


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def symbols(obj):
    defined, undefined = set(), set()
    for line in run(['llvm-nm', '-g', obj]).splitlines():
        p = line.split()
        if len(p) == 3 and p[1] in 'TDSBtdsbWA': defined.add(p[2])   # A: the G7e-1 bindings (absolute)
        elif len(p) == 3 and p[1] in 'wW': defined.add(p[2])
        elif len(p) == 2 and p[0] == 'U': undefined.add(p[1])
    return defined, undefined


def g7e1_objects():
    """G7e-1: the glue, the accelerator without its __mod_init_func, and the bindings of its three original IOAcceleratorES imports to the
    audited addresses, each re-checked in this kernel's candidate collection (the 32 bytes at each entry, IOGPUFamily's whole text)."""
    import sys
    sys.path.insert(0, str(PROJECT / 'UniXNU/kits/XnuPrelink'))
    from native_prelink import macho, backed_offset
    abi = json.loads(ACCEL_ABI.read_text())
    if abi['operational_overrides'] or abi['instance_bytes'] != 136 or abi['virtual_entries'] != 168: raise SystemExit('unexpected IOAcceleratorES ABI record')
    raw = CANDIDATE.read_bytes(); im = macho(raw)
    def read(va, n):
        at = backed_offset(im['segments'], va, n, len(raw)); return raw[at:at + n]
    for va, want in abi['original_entry_sha256'].items():
        if hashlib.sha256(read(int(va, 16), 32)).hexdigest() != want: raise SystemExit(f'{CANDIDATE.name}: entry {va} differs from the audited base')
    plan = json.loads(CANDIDATE.with_suffix('.json').read_text())
    ext = [e for e in plan['extents'] if e['module'] == 'com.apple.iokit.IOGPUFamily']
    text = next(e for e in ext if e['segment'] == '__TEXT_EXEC')
    if hashlib.sha256(read(text['va'], text['size'])).hexdigest() != abi['original_iogpu_text_sha256']: raise SystemExit('IOGPUFamily text differs from the audited one')
    meta = int(abi['metaclass'], 16)
    if not any(e['segment'] == '__DATA' and e['va'] <= meta < e['va'] + e['size'] for e in ext): raise SystemExit('metaclass outside IOGPUFamily __DATA')
    bindings = {'__ZN15IOAcceleratorESC2EPK11OSMetaClass': int(abi['protected_compatible_constructor_aliases'][0], 16),
                '__ZN15IOAcceleratorESD2Ev': int(abi['nondeleting_destructor'], 16), '__ZN15IOAcceleratorES10gMetaClassE': meta}
    print(f'PASS bindings: 3 IOAcceleratorES addresses and IOGPUFamily text equal the audited base in {CANDIDATE.name}', flush=True)
    asm = OUT / 'accel-bindings.S'
    asm.write_text(''.join(f'.globl {n}\n.set {n}, {va:#x}\n' for n, va in sorted(bindings.items())))
    bind = OBJ / 'AmethystAccelBindings.o'
    run(['xcrun', 'clang', '-target', 'arm64-apple-ios17.0', '-c', asm, '-o', bind]); asm.unlink()
    got = {l.split()[2]: (l.split()[1], int(l.split()[0], 16)) for l in run(['llvm-nm', '-g', bind]).splitlines() if len(l.split()) == 3}
    if got != {n: ('A', va) for n, va in bindings.items()}: raise SystemExit(f'bindings object: {got}')
    saved = list(cg.FLAGS)
    cg.FLAGS += ['-I', str(ACCEL_HEADER), '-Wno-overloaded-virtual']
    full = OUT / 'AmethystGpuAccelerator.full.o'; cg.compile_with(ct.RECIPE_CPP, KIT / 'AmethystGpuAccelerator.cpp', full)
    metal = OBJ / 'AmethystGpuMetal.o'; cg.compile_with(ct.RECIPE_CPP, KIT / 'AmethystGpuMetal.cpp', metal)
    cg.FLAGS[:] = saved
    if '__mod_init_func' not in run(['llvm-objdump', '-h', full]): raise SystemExit('AmethystGpuAccelerator.o: expected a __mod_init_func')
    imports = {u for u in symbols(full)[1] if 'IOAcceleratorES' in u}
    if not imports or imports - set(bindings): raise SystemExit(f'accelerator imports of the original base beyond the three bound: {sorted(imports)}')
    late = OBJ / 'AmethystGpuAccelerator.late.o'
    run(['llvm-objcopy', '--remove-section=__DATA,__mod_init_func', f'--globalize-symbol={ACCEL_INIT}', full, late])
    dis = lambda o: [l for l in run(['llvm-objdump', '-d', '--no-show-raw-insn', o]).splitlines()[2:]]
    if dis(full) != dis(late): raise SystemExit('the accelerator code changed beyond its initializer registration')
    full.unlink()
    return [metal, late, bind]


def main():
    OUT.mkdir(exist_ok=True); OBJ.mkdir(exist_ok=True)
    # 0. the chain test (real probe, every mode, mutants) and the G2 / boot-arg tests
    chain = run(['python3', KIT / 'check-gpu-chain.py', '--no-cache']).strip()   # the PASS that counts: a full run, nothing reused
    print(chain)
    print(run(['python3', KIT / 'check-rtc.py']).strip())
    print(run(['python3', KIT / 'derive-g6-ring.py']).strip())
    for name in ('check-gpu-cx', 'check-gpu-mode'):
        exe = OUT / name
        run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-parameter', '-I', KIT, '-I', cg.ADRENO, '-I', cg.GEN, KIT / f'{name}.c', '-o', exe])
        print(run([exe]).strip()); exe.unlink()
    # 1. host test: the real kit against the software SMMU
    host = OUT / 'check-gpu-g3c'
    smmu = cg.SMMU4K
    run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-I', KIT, '-I', smmu, '-I', cg.ADRENO, '-I', cg.GEN, KIT / 'check-gpu-g3c.c',
         *[smmu / f'{n}.c' for n in ('ArmSmmu4KProgram', 'ArmSmmu4KStreams', 'ArmSmmu4KContext', 'ArmSmmu4KLive', 'ArmSmmu4KAudit', 'ArmSmmu4K')], '-o', host])
    print(run([host]).strip()); host.unlink()
    host4d = OUT / 'check-gpu-g4d'
    hfi_host = OUT / 'AdrenoHfi.host.c'   # the host copy of AdrenoHfi.c: only the AArch64 guard and the three barrier bodies differ (checked below)
    src = (cg.HFI / 'AdrenoHfi.c').read_text()
    host_src = re.sub(r'__asm__ volatile\("d[ms]b [a-z]*":::"memory"\)', '__atomic_thread_fence(__ATOMIC_SEQ_CST)', src.replace('#if !defined(__aarch64__) || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__', '#if 0'))
    if host_src.count('__atomic_thread_fence') != 3 or '#if 0' not in host_src: raise SystemExit('AdrenoHfi.c host copy: unexpected source')
    hfi_host.write_text(host_src)
    sha_shim = OUT / 'check-gpu-g4d-sha.o'; sha_impl = OUT / 'NativeAdrenoSha256.host.o'
    run(['c++', '-c', '-I', cg.ADRENO, KIT / 'check-gpu-g4d-sha.cpp', '-o', sha_shim]); run(['c++', '-c', '-I', cg.ADRENO, cg.ADRENO / 'NativeAdrenoSha256.cpp', '-o', sha_impl])
    run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-unused-variable', '-Wno-sign-compare', '-DSHENG_GMU_HOST_TEST=1', '-I', KIT, '-I', cg.SOC, '-I', cg.GEN,
         '-I', cg.HFI, KIT / 'check-gpu-g4d.c', cg.SOC / 'ShengGmu.c', cg.HFI / 'AdrenoFirmware.c', hfi_host, cg.HFI / 'AdrenoHfiStartup.c', sha_shim, sha_impl, '-lstdc++', '-o', host4d])
    print(run([host4d]).strip()); host4d.unlink()
    host4e = OUT / 'check-gpu-g4e'
    run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-unused-variable', '-Wno-sign-compare', '-DSHENG_GMU_HOST_TEST=1', '-I', KIT, '-I', cg.SOC, '-I', cg.GEN,
         '-I', cg.HFI, KIT / 'check-gpu-g4e.c', cg.SOC / 'ShengGmu.c', cg.HFI / 'AdrenoFirmware.c', hfi_host, cg.HFI / 'AdrenoHfiStartup.c', cg.HFI / 'AdrenoHfiVotes.c',
         KIT / 'ShengGmuVotes.c', cg.SOC / 'ShengGmuCommandDb.c', sha_shim, sha_impl, '-lstdc++', '-o', host4e])
    print(run([host4e]).strip()); host4e.unlink()
    host4f = OUT / 'check-gpu-g4f'
    run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-unused-variable', '-Wno-sign-compare', '-DSHENG_GMU_HOST_TEST=1', '-I', KIT, '-I', cg.SOC, '-I', cg.GEN,
         '-I', cg.HFI, KIT / 'check-gpu-g4f.c', cg.SOC / 'ShengGmu.c', cg.HFI / 'AdrenoFirmware.c', hfi_host, cg.HFI / 'AdrenoHfiStartup.c', cg.HFI / 'AdrenoHfiVotes.c',
         KIT / 'ShengGmuVotes.c', cg.SOC / 'ShengGmuCommandDb.c', sha_shim, sha_impl, '-lstdc++', '-o', host4f])
    print(run([host4f]).strip()); host4f.unlink()
    host5 = OUT / 'check-gpu-g5'
    run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-unused-variable', '-Wno-sign-compare', '-DSHENG_GMU_HOST_TEST=1', '-I', KIT, '-I', cg.SOC, '-I', cg.GEN,
         '-I', cg.HFI, KIT / 'check-gpu-g5.c', cg.SOC / 'ShengGmu.c', cg.HFI / 'AdrenoFirmware.c', hfi_host, cg.HFI / 'AdrenoHfiStartup.c', cg.HFI / 'AdrenoHfiVotes.c',
         KIT / 'ShengGmuVotes.c', cg.SOC / 'ShengGmuCommandDb.c', sha_shim, sha_impl, '-lstdc++', '-o', host5])
    print(run([host5]).strip()); host5.unlink()
    host5a = OUT / 'check-gpu-g5a'
    run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-unused-variable', '-I', KIT, '-I', cg.HFI, '-I', cg.ADRENO, KIT / 'check-gpu-g5a.c', hfi_host, '-o', host5a])
    print(run([host5a]).strip()); host5a.unlink(); hfi_host.unlink()
    host5b = OUT / 'check-gpu-g5b0'
    run(['cc', '-Wall', '-Wextra', '-I', KIT, KIT / 'check-gpu-g5b0.c', '-o', host5b])
    print(run([host5b]).strip()); host5b.unlink()
    host5c = OUT / 'check-gpu-g5b'
    run(['cc', '-Wall', '-Wextra', '-I', KIT, KIT / 'check-gpu-g5b.c', '-o', host5c])
    print(run([host5c]).strip()); host5c.unlink()
    host5d = OUT / 'check-gpu-g5c'
    shim, impl = OUT / 'sha-shim.o', OUT / 'sha-impl.o'
    run(['c++', '-c', '-I', cg.ADRENO, KIT / 'check-gpu-g4d-sha.cpp', '-o', shim]); run(['c++', '-c', '-I', cg.ADRENO, cg.ADRENO / 'NativeAdrenoSha256.cpp', '-o', impl])
    run(['cc', '-Wall', '-Wextra', '-Wno-unused-variable', '-I', KIT, '-I', cg.GEN, KIT / 'check-gpu-g5c.c', shim, impl, '-lstdc++', '-o', host5d])
    print(run([host5d]).strip()); host5d.unlink(); shim.unlink(); impl.unlink(); sha_shim.unlink(); sha_impl.unlink()
    host5e = OUT / 'check-gpu-g5d'
    run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-variable', '-Wno-unused-parameter', '-I', KIT, '-I', cg.ADRENO, '-I', cg.GEN, KIT / 'check-gpu-g5d.c', '-o', host5e])
    print(run([host5e]).strip()); host5e.unlink()
    host5f = OUT / 'check-gpu-g5e'
    run(['cc', '-Wall', '-Wextra', '-I', KIT, '-I', cg.PM4, KIT / 'check-gpu-g5e.c', cg.PM4 / 'AdrenoPM4.c', '-o', host5f])
    print(run([host5f]).strip()); host5f.unlink()
    host5g = OUT / 'check-gpu-g5f'
    run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-variable', '-I', KIT, '-I', cg.ADRENO, KIT / 'check-gpu-g5f.c', '-o', host5g])
    print(run([host5g]).strip()); host5g.unlink()
    host6a = OUT / 'check-gpu-g6a'
    run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-variable', '-Wno-misleading-indentation', '-I', KIT, '-I', cg.ADRENO, '-I', cg.PM4,
         KIT / 'check-gpu-g6a.c', cg.PM4 / 'AdrenoPM4.c', '-o', host6a])
    print(run([host6a]).strip()); host6a.unlink()
    host6b = OUT / 'check-gpu-g6b'
    run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-variable', '-Wno-misleading-indentation', '-I', KIT, '-I', cg.ADRENO, '-I', cg.PM4,
         KIT / 'check-gpu-g6b.c', cg.PM4 / 'AdrenoPM4.c', '-o', host6b])
    print(run([host6b]).strip()); host6b.unlink()
    host6c = OUT / 'check-gpu-g6c'
    run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-variable', '-Wno-misleading-indentation', '-I', KIT, '-I', cg.ADRENO, '-I', cg.PM4,
         KIT / 'check-gpu-g6c.c', cg.PM4 / 'AdrenoPM4.c', '-o', host6c])
    print(run([host6c]).strip()); host6c.unlink()
    host4c = OUT / 'check-gpu-g4c'
    run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-parameter', '-I', KIT, '-I', cg.ADRENO, '-I', cg.GEN, KIT / 'check-gpu-g4c.c', '-o', host4c])
    print(run([host4c]).strip()); host4c.unlink()
    host4b = OUT / 'check-gpu-g4b'
    run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-parameter', '-I', KIT, '-I', cg.ADRENO, '-I', cg.GEN, KIT / 'check-gpu-g4b.c', '-o', host4b])
    print(run([host4b]).strip()); host4b.unlink()
    host4 = OUT / 'check-gpu-g4a'
    run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-parameter', '-I', KIT, '-I', cg.ADRENO, '-I', cg.GEN, KIT / 'check-gpu-g4a.c', '-o', host4])
    print(run([host4]).strip()); host4.unlink()
    # 2. compile
    objs = []
    for name in ADRENO_OBJS:
        o = OBJ / (name + '.o'); cg.compile_with(ct.RECIPE_CPP, cg.ADRENO / (name + '.cpp'), o); objs.append(o)
        if G7F1 and name == 'NativeAdrenoGpuContext':   # decision 1: the board context handed over by name, the source unchanged
            local = OUT / 'NativeAdrenoGpuContext.local.o'; o.replace(local)
            before = run(['llvm-nm', local]).splitlines()
            if sum(1 for l in before if l.split()[-1] == BOARD_CONTEXT and l.split()[-2] == 'b') != 1: raise SystemExit(f'{BOARD_CONTEXT}: not one local bss symbol')
            run(['llvm-objcopy', f'--globalize-symbol={BOARD_CONTEXT}', local, o])
            after = run(['llvm-nm', o]).splitlines()
            changed = sorted(set(before) ^ set(after))
            if changed != sorted([l for l in before if l.split()[-1] == BOARD_CONTEXT] + [l for l in after if l.split()[-1] == BOARD_CONTEXT]) or len(changed) != 2 or \
                    BOARD_CONTEXT not in symbols(o)[0]:
                raise SystemExit(f'objcopy changed more than {BOARD_CONTEXT}: {changed}')
            def contents(obj):   # every section's bytes and relocations (the names stay out: only the binding may differ)
                out = run(['llvm-objdump', '-s', '-r', obj])
                return out[out.index('\n', out.index(':')):]
            if contents(local) != contents(o): raise SystemExit('NativeAdrenoGpuContext.o: section contents or relocations changed by objcopy')
            local.unlink()
            print(f'PASS handover: {BOARD_CONTEXT} global in NativeAdrenoGpuContext.o, nothing else changed', flush=True)
    for name in KIT_OBJS:
        o = OBJ / (name + '.o'); cg.compile_with(ct.RECIPE_C, smmu / (name + '.c'), o); objs.append(o)
    for src, name in KIT_C_EXTRA:
        o = OBJ / (name + '.o'); cg.compile_with(ct.RECIPE_C, src, o); objs.append(o)
    probe = OBJ / 'AmethystGpuCxProbe.o'; cg.compile_with(ct.RECIPE_CPP, PROBE, probe); objs.insert(0, probe)
    # G7d-3: the publish object without its static initializer (owner decision 1: the repo's pattern, as the display, HID and keystore objects)
    pub_full = OUT / 'NativeAdrenoPublish.full.o'; cg.compile_with(ct.RECIPE_CPP, cg.ADRENO / 'NativeAdrenoPublish.cpp', pub_full)
    sections = run(['llvm-objdump', '-h', pub_full])
    if '__mod_init_func' not in sections or '__mod_term_func' in sections: raise SystemExit('NativeAdrenoPublish.o: expected exactly a __mod_init_func')
    if PUBLISH_INIT not in run(['llvm-nm', pub_full]): raise SystemExit(f'NativeAdrenoPublish.o: no {PUBLISH_INIT}')
    pub = OBJ / 'NativeAdrenoPublish.o'
    run(['llvm-objcopy', '--remove-section=__DATA,__mod_init_func', f'--globalize-symbol={PUBLISH_INIT}', pub_full, pub]); pub_full.unlink()
    if PUBLISH_INIT not in symbols(pub)[0]: raise SystemExit(f'{PUBLISH_INIT} not global after objcopy')
    objs.append(pub)
    glue = OBJ / 'AmethystGpuPublish.o'; cg.compile_with(ct.RECIPE_CPP, KIT / 'AmethystGpuPublish.cpp', glue); objs.append(glue)
    rtc = OBJ / 'AmethystRtc.o'; cg.compile_with(ct.RECIPE_CPP, KIT / 'AmethystRtc.cpp', rtc); objs.insert(1, rtc)
    if G7E1: objs += g7e1_objects()
    if G7F0:
        saved = list(cg.FLAGS)
        if os.environ.get('AMETHYST_GR2D') == '1': cg.FLAGS += ['-DAMETHYST_GR2D=1']   # gr2d: the hashes of its add-on; this file alone reads them
        trust = OBJ / 'AmethystGpuTrust.o'; cg.compile_with(ct.RECIPE_CPP, KIT / 'AmethystGpuTrust.cpp', trust); objs.append(trust)
        cg.FLAGS[:] = saved
        if '_amethyst_gpu_g7h_trust' not in symbols(trust)[0]: raise SystemExit('AmethystGpuTrust.o: no amethyst_gpu_g7h_trust')
        if set(symbols(trust)[1]) - {l.strip() for l in (KIT / 'gpu-g7f0-imports.txt').read_text().splitlines() if l.strip() and not l.startswith('#')}:
            raise SystemExit(f'AmethystGpuTrust.o imports beyond gpu-g7f0-imports.txt: {sorted(set(symbols(trust)[1]))}')
    if G7F1:
        live = OBJ / 'AmethystGpuLive.o'; cg.compile_with(ct.RECIPE_CPP, KIT / 'AmethystGpuLive.cpp', live); objs.append(live)
        for f in ('_amethyst_gpu_g7i_board', '_amethyst_gpu_g7i_mode', '_amethyst_gpu_g7i_selftest', '_amethyst_gpu_g7i_forward', '_amethyst_gpu_g7i_stats', '_amethyst_gpu_g7i_diag'):
            if f not in symbols(live)[0] or f not in symbols(probe)[1]: raise SystemExit(f'G7f-1 entry point {f} missing')
        if BOARD_CONTEXT not in symbols(live)[1]: raise SystemExit('AmethystGpuLive.o does not hand the board context over')
        if any('g7i_end' in x or 'g7iHostEnd' in x for o2 in objs for x in symbols(o2)[0] | symbols(o2)[1]): raise SystemExit('the live hold end is the host test\'s only')
        if '_amethyst_dram_survey' not in symbols(live)[0]: raise SystemExit('AmethystGpuLive.o: no weak amethyst_dram_survey default')
    if D0:
        survey = OBJ / 'AmethystDramSurvey.o'; cg.compile_with(ct.RECIPE_CPP, KIT / 'AmethystDramSurvey.cpp', survey); objs.append(survey)
        if '_amethyst_dram_survey' not in symbols(survey)[0]: raise SystemExit('AmethystDramSurvey.o: no amethyst_dram_survey')
        if 'amethyst-dram-map' not in run(['llvm-strings', survey]): raise SystemExit('AmethystDramSurvey.o: not gated by amethyst-dram-map')
    # 3. checks
    defined, undefined = set(), set()
    for o in objs:
        sections = run(['llvm-objdump', '-h', o])
        if '__mod_init_func' in sections or '__mod_term_func' in sections:
            raise SystemExit(f'static initializer in {o.name}')
        d, u = symbols(o); defined |= d; undefined |= u
    external = undefined - defined
    # G4d: ShengGmu.c's own MMIO adapter (the only device store and dsb of that object) is reachable only through ShengGmuBindMmio; nothing calls it
    for o in objs:
        if o.name != 'ShengGmu.o' and '_ShengGmuBindMmio' in symbols(o)[1]: raise SystemExit(f'{o.name} references ShengGmuBindMmio')
    # G7d-3: nothing here brings up NativeAdreno's own board context, so publication finds none and table switching stays off (no TTBR0 path)
    for o in objs:
        if o.name != 'NativeAdrenoGpuContext.o' and '_NativeAdrenoGpuContextBringup' in symbols(o)[1]: raise SystemExit(f'{o.name} references NativeAdrenoGpuContextBringup')
    if '_native_adreno_publish' not in symbols(probe)[1] and '_native_adreno_publish' not in symbols(glue)[1]: raise SystemExit('nothing calls native_adreno_publish')
    if '_amethyst_gpu_g7f_publish' not in symbols(glue)[0] or '_amethyst_gpu_g7f_rounds' not in symbols(glue)[0]: raise SystemExit('G7d-3 entry points missing')
    if G7E1:
        accel = next(o for o in objs if o.name == 'AmethystGpuAccelerator.late.o'); metal = next(o for o in objs if o.name == 'AmethystGpuMetal.o')
        if ACCEL_INIT not in symbols(accel)[0] or ACCEL_INIT not in symbols(metal)[1]: raise SystemExit('the accelerator initializer is not handed to the glue')
        for f in ('_amethyst_gpu_g7g_load', '_amethyst_gpu_g7g_register', '_amethyst_gpu_g7g_report', '_amethyst_gpu_g7g_hang'):
            if f not in symbols(metal)[0] or f not in symbols(probe)[1]: raise SystemExit(f'G7e-1 entry point {f} missing')
        forwards = '_native_adreno_new_user_client' in symbols(accel)[1]
        if forwards != G7F1: raise SystemExit('the accelerator forwards opens only in G7f-1 (G7e-1 decision 2: every open refused)')
        text = run(['llvm-strings', metal])
        for key, value in (('MetalPluginName', 'NativeAdrenoMetal'), ('MetalPluginClassName', 'NativeAdrenoMetalDevice'), ('NativeSandboxGrantProcess', 'backboardd'),
                           ('com.apple.iokit.IOGPUFamily', 'IOAcceleratorES')):
            if key not in text.split('\n') or value not in text.split('\n'): raise SystemExit(f'AmethystGpuMetal.o: string {key} / {value} missing')
    if '_ShengGmuLoadAndStartHfi' not in defined or '_ShengGmuColdStart' not in defined: raise SystemExit('ShengGmu entry points missing')
    bad = sorted(external - IMPORTS - IMAGE_DEFINED)
    if bad:
        raise SystemExit(f'unexpected imports: {bad}')
    if KERNEL.exists():
        ksyms = set()
        for line in run(['llvm-nm', '-m', KERNEL]).splitlines():
            m = re.match(r'^[0-9a-f]+ \(.*?\) (?:weak )?(?:external|non-external \(was a private external\)) (\S+)', line)
            if m: ksyms.add(m.group(1))
        missing = sorted(s for s in external if s not in ksyms and s not in defined and s not in IMAGE_DEFINED)
        # symbols the probe defines weakly itself (native_pmap_user_mappings) are in `defined`
        if missing:
            raise SystemExit(f'imports absent from the kernel: {missing}')
        print(f'PASS: {len(external)} imports all present in the kernel')
    ARCHIVE.unlink(missing_ok=True)
    run(['llvm-ar', 'rcs', ARCHIVE, *objs])
    exported = sorted(l.split()[-1] for l in run(['llvm-nm', '-g', '--defined-only', ARCHIVE]).splitlines() if len(l.split()) == 3)
    (OUT / 'build-report.json').write_text(json.dumps(dict(
        source_sha256={p.name: sha(p) for p in (PROBE, KIT / 'AmethystGpuPublish.cpp', cg.ADRENO / 'NativeAdrenoPublish.cpp', KIT / 'gpu-g7d3-imports.txt', KIT / 'AmethystGpuCx.h', KIT / 'AmethystGpuG3c.h', KIT / 'AmethystGpuG4a.h', KIT / 'AmethystGpuG4b.h', KIT / 'AmethystGpuG4c.h', KIT / 'AmethystGpuG4d.h', KIT / 'AmethystGpuG4e.h', KIT / 'AmethystGpuG4f.h', KIT / 'AmethystGpuG4fBwTable.h', KIT / 'AmethystGpuG5.h', KIT / 'AmethystGpuG5a.h', KIT / 'AmethystGpuG5b0.h', KIT / 'AmethystGpuG5b.h', KIT / 'AmethystGpuG5c.h', KIT / 'AmethystGpuG5d.h', KIT / 'AmethystGpuG5e.h', KIT / 'AmethystGpuG5f.h', KIT / 'check-gpu-g5f.c', KIT / 'AmethystGpuG6a.h', KIT / 'check-gpu-g6a.c', KIT / 'AmethystRtc.h', KIT / 'AmethystRtc.cpp', KIT / 'check-rtc.cpp', KIT / 'check-rtc.py', KIT / 'AmethystGpuG6b.h', KIT / 'check-gpu-g6b.c', KIT / 'AmethystGpuG6c.h', KIT / 'AmethystGpuG7d.h', KIT / 'AmethystGpuMetal.cpp', KIT / 'AmethystGpuAccelerator.cpp', KIT / 'gpu-g7e1-imports.txt', KIT / 'AmethystGpuTrust.cpp', KIT / 'gpu-g7f0-imports.txt', KIT / 'check-owner-trust.py', KIT / 'AmethystGpuLive.cpp', KIT / 'gpu-g7f1d-imports.txt', KIT / 'gpu-g7f1e-imports.txt', KIT / 'gpu-g7f1h-imports.txt', ACCEL_ABI, ACCEL_HEADER / 'OriginalAcceleratorABI.h', KIT / 'check-gpu-g6c.c', KIT / 'derive-g6-ring.py', KIT / 'chaincache.py', KIT / 'AmethystSmc.c', cg.GEN / 'ShengZapFirmware.h', cg.ADRENO / 'NativeAdrenoPwrup.cpp', KIT / 'check-gpu-g5e.c', cg.ADRENO / 'NativeAdrenoRing.cpp', cg.ADRENO / 'NativeAdrenoCpInit.cpp', KIT / 'AmethystGpuG5dTable.h', KIT / 'AmethystGpuG5dScreen.h', KIT / 'check-gpu-g5d.c', KIT / 'GpuPowerBoard.h', cg.ADRENO / 'NativeAdrenoA810HwInit.h', KIT / 'check-gpu-g5c.c', cg.GEN / 'ShengSqeFirmware.h', KIT / 'check-gpu-g5b.c', KIT / 'check-gpu-g5b0.c', KIT / 'check-gpu-g5a.c', KIT / 'check-gpu-g5.c', KIT / 'check-gpu-g4f.c', KIT / 'check-gpu-g4e.c', KIT / 'check-gpu-db-fixture.h', KIT / 'AmethystGpuRead.h', KIT / 'GpuPowerMode.h',
                                                KIT / 'check-gpu-g3c.c', KIT / 'check-gpu-g4a.c', KIT / 'check-gpu-g4b.c', KIT / 'check-gpu-g4c.c', KIT / 'check-gpu-g4d.c', KIT / 'check-gpu-g4d-sha.cpp', KIT / 'check-gpu-cx.c', KIT / 'check-gpu-mode.c', KIT / 'check-gpu-chain.cpp', KIT / 'check-gpu-chain.py', cg.SOC / 'ShengGmu.c', cg.GEN / 'ShengGmuSource.h', cg.GEN / 'ShengGmuFirmware.h', Path(__file__))},
        chain=[l for l in chain.splitlines() if l.startswith(('PASS', 'TIMING'))],
        adreno_src=str(cg.ADRENO), adreno_sha256={f.name: sha(f) for f in sorted(cg.ADRENO.glob('*.[ch]*')) if f.is_file()},
        object_sha256={o.name: sha(o) for o in objs}, archive_sha256=sha(ARCHIVE), imports=sorted(external), globals=exported), indent=2) + '\n')
    print(f'PASS build-gpu-{STAGE} ({cg.ADRENO.name}): {ARCHIVE} {sha(ARCHIVE)[:16]}, {len(objs)} objects, {len(external)} imports')


main()
