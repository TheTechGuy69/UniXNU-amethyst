#!/usr/bin/env python3
"""Build and run check-gpu-chain.cpp: the real GPU probe's whole stage chain on the host, for every sheng-gpu-power value.

IOKit / kernel headers are host doubles: the NativeAdreno kit's own tests/XnuMemoryFixture.h, changed only so that IODeviceMemory ranges are views of
one simulated physical address space, plus the few services the probe uses. Everything runs under AddressSanitizer and UBSan.
Then each MUTANT (a known way of breaking the chain) is applied to a scratch copy and must make the test fail.
Compiled objects, binaries and case results are reused by content (chaincache.py; ~/.cache/unixnu-chain, 3 GB). The run that counts for a stage's PASS
uses --no-cache. Cases and mutants run in parallel at nice 19 and idle I/O priority, -j N (default 8; JOBS), at most RAM_JOBS once used RAM passes
RAM_LIMIT. The output is in list order whatever finishes first; only the lines starting TIMING differ between a cold, a warm and a --no-cache run.
The mutants are run by chain_engine.py (mutant schemata: one compile for the mutants inside a function, a compile each for the rest; each stops at the case
that kills it); post_checks() below is what the real program's output must satisfy. One heavy run at a time: chainlock.py (a lock file; with --no-cache the
run is refused, exit 3, while other heavy processes run, unless --wait-idle).
Usage: check-gpu-chain.py [-j N] [--no-cache] [--clear-cache] [--wait-idle] [--tier full|fast] [--engine new|old]
       check-gpu-chain.py <mode> [fault]   (prints that run's whole probe log)
--tier full (default) runs every case and mutant: required before boot-cmd / milestone. --tier fast: what testselect.py picks for the changed files (it prints why).
--engine old: one compile per mutant and every case (today's loop, for timing comparisons)."""
import argparse, importlib.util, os, re, shutil, subprocess, sys, tempfile, threading, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

KIT = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('compile_gpu', KIT / 'compile-gpu.py')
cg = importlib.util.module_from_spec(spec); spec.loader.exec_module(cg)
sys.path.insert(0, str(KIT))
import chain_engine, chaincache, chaingate, chainlock
POOL = ['-DSHENG_GMU_POOL_BASE=UINT64_C(0xE6440000)', '-DSHENG_GMU_POOL_BYTES=0x02000000u', '-DSHENG_GMU_HOST_TEST=1']
SAN = ['-g', '-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
FAULTS = [('10', f) for f in ('stuck-reset', 'no-reply-1', 'no-reply-2', 'no-reply-3', 'no-reply-4')] + \
         [('11', f) for f in ('no-vote-reply', 'vote-error', 'no-oob-ack', 'gx-stays-off', 'gx-drops', 'fault-after-oob', 'stuck-reset', 'no-reply-2')] + \
         [('12', f) for f in ('not-idle', 'no-halt-ack', 'slumber-error', 'no-slumber-reply', 'cx-busy', 'no-rsc-sleep', 'gx-stays-on', 'stuck-reset', 'no-oob-ack')] + \
         [('13', f) for f in ('sw-fuse', 'rbbm-differs', 'cp-not-reset', 'cx-busy', 'gx-stays-off')] + \
         [('15', f) for f in ('slot-taken', 's2cr-translating', 'cbar-set', 'translation-on', 'fsr-set', 'tcr-readback', 'global-fault', 'sw-fuse')] + \
         [('16', f) for f in ('sqe-corrupt', 'slot-taken')] + \
         [('17', f) for f in ('sqe-corrupt', 'readback-one', 'readback-two', 'gx-drops', 'gmu-fault', 'flush-fails', 'flush-busy', 'no-log', 'no-screen')] + \
         [('18', f) for f in ('no-cp', 'nop-hang', 'memwrite-lost', 'memwrite-hang', 'cp-fault', 'smmu-fault', 'hang-bit', 'not-idle', 'dropped-once', 'dropped-always',
                              'gmu-fault', 'hw-init-stops', 'flush-fails')] + \
         [('19', f) for f in ('status-1', 'status-2', 'status-3', 'status-4', 'status-5', 'result-3', 'result-4', 'result-5', 'unavailable', 'unsupported',
                              'interrupted-once', 'interrupted-forever', 'region-managed', 'meta-dirty', 'no-fence4', 'trust-nonzero', 'fault-after-exit',
                              'gx-drops-list', 'cp-fails', 'flush-fails')] + \
         [('20', f) for f in ('alloc-fail', 'poison-bad', 'no-fence5', 'mark-lost', 'stray-write', 'cp-fault', 'smmu-fault', 'not-idle', 'gmu-fault',
                              'dropped-once', 'dropped-always', 'zap-refused', 'flush-fails')] + \
         [('21', f) for f in ('poison-bad', 'no-fence6', 'no-draw', 'wrong-pixel', 'cp-fault', 'smmu-fault', 'not-idle', 'gmu-fault', 'dropped-once',
                              'dropped-always', 'target-failed', 'flush-fails')] + \
         [('22', f) for f in ('no-fence7', 'no-draw', 'wrong-pixel', 'cp-fault', 'smmu-fault', 'not-idle', 'gmu-fault', 'dropped-once', 'dropped-always',
                              'other-console', 'fill-failed', 'flush-fails', 'overdrawn', 'console',
                              'quiet-console', 'quiet-already-off', 'quiet-wrong-pixel', 'quiet-gmu-fault', 'quiet-no-fence7', 'quiet-other-console',
                              'quiet-fill-failed', 'log0-quiet-console', 'log1-quiet-console', 'logabsent-quiet-console', 'logbad-quiet-console',
                              'log0-quiet-wrong-pixel', 'log0-quiet-gmu-fault', 'log1-quiet-flush-fails',
                              'default-console', 'default-gmu-fault', 'mhz1-quiet-console', 'mhz3-quiet-console', 'mhz3-default-wrong-pixel',
                              'mhz0-quiet-console', 'mhz6-quiet-console', 'mhz9-quiet-console',
                              'mhz7-quiet-console', 'mhz6-default-wrong-pixel', 'mhz6-default-gmu-fault',
                              'hold-ok', 'hold-hot', 'hold-warm', 'hold-bad', 'hold-bad-two', 'hold-one-bad', 'hold-smmu', 'hold-gx', 'hold-notemp', 'hold-notemp-once',
                              'hold-level3', 'hold-level6', 'guards1', 'guards-absent', 'client-stuck', 'client-wrong', 'client-gx', 'hold-short', 'hold-too-short', 'service-publish', 'service-stuck', 'service-wrong',
                              'accel-kext', 'accel-parent', 'accel-window', 'accel-attach', 'accel-open', 'accel-hang', 'accel-noticks',
                              'trust-apple', 'trust-absent', 'trust-vulkan', 'trust-metal', 'trust-files', 'trust-failed', 'trust-mount', 'trust-w4', 'trust-w4-short', 'trust-w4-unset',
                              'live-ok', 'live-off', 'live-handover', 'live-switching', 'live-accepted', 'live-stuck', 'live-noserve', 'live-noswitch',
                              'live-refused', 'live-hot', 'live-smmu', 'live-stuckjob', 'live-ok300', 'live-poisoned', 'live-leak', 'live-wsync', 'live-twice', 'live-twicesync',
                              'live-diet', 'live-quiet', 'live-thermal', 'live-thermal-noreply', 'hold-diet', 'live-gr2b', 'live-gr2b4', 'live-gr2c')]
MODES = ['absent', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', '10', '11', '12', '13', '14', '15', '16', '17', '18', '19', '20', '21', '22', '23']

# (name, file, old, new): each must be found exactly once and must make some mode fail.
MUTANTS = [
    ('gr2c: the reset switch never reaches the driver', 'AmethystGpuCxProbe.cpp', 'native_adreno_reset_every = lc & AMS_RESET ? 1u : 0u;', ';'),
    ('gr2c: the reset on with another switch', 'AmethystGpuCxProbe.cpp', 'native_adreno_reset_every = lc & AMS_RESET ? 1u : 0u;', 'native_adreno_reset_every = lc ? 1u : 0u;'),
    ('gr2b: the buffer reader never installed (gr2 on the phone)', 'AmethystGpuCxProbe.cpp', '        if (lc & AMS_CAPTURE) native_adreno_dram_read32 = g2DramRead32;\n', ''),
    ('gr2b: the reader takes any address', 'AmethystGpuCxProbe.cpp', '(physical & 3u) || physical < gPhysBase || physical - gPhysBase >= gPhysSize) return 1;', '(physical & 3u)) return 1;'),
    ('gr2b: Turnip still told 4 channels', 'AmethystGpuCxProbe.cpp', '(lc & AMS_TILE8) ? GPB_UBWC_MACROTILE : 0;', '(lc & AMS_TILE8) ? 0 : 0;'),
    ('gr2b: 8 channels without the switch', 'AmethystGpuCxProbe.cpp', '(lc & AMS_TILE8) ? GPB_UBWC_MACROTILE : 0;', 'lc ? GPB_UBWC_MACROTILE : 0;'),
    ('the G4d-2 bug again: pool test stops one mode short', 'AmethystGpuCx.h', 'mode <= AGC_MODE_MAX && verdict == 1', 'mode <= 15 && verdict == 1'),
    ('payloads from the kit board entry (never built here)', 'AmethystGpuCxProbe.cpp', 'if (g3cPayloads(payloads) != kIOReturnSuccess)',
     'if (NativeAdrenoGmuContextPayloads(payloads) != kIOReturnSuccess)'),
    ('G3c skipped in mode 5', 'AmethystGpuCxProbe.cpp', 'gMode >= AGC_MODE_G3C &&', 'gMode >= AGC_MODE_G3C + 1 &&'),
    ('G4a skipped in mode 6', 'AmethystGpuCxProbe.cpp', 'gMode >= AGC_MODE_G4A &&', 'gMode >= AGC_MODE_G4A + 1 &&'),
    ('G4b skipped in mode 7', 'AmethystGpuCxProbe.cpp', 'gMode >= AGC_MODE_G4B &&', 'gMode >= AGC_MODE_G4B + 1 &&'),
    ('G4c2 skipped in mode 8', 'AmethystGpuCxProbe.cpp', 'gMode >= AGC_MODE_G4C &&', 'gMode >= AGC_MODE_G4C + 1 &&'),
    ('G4d skipped in mode 9', 'AmethystGpuCxProbe.cpp', 'gMode == AGC_MODE_G4D &&', 'gMode == AGC_MODE_G4D + 100 &&'),
    ('G4e skipped in mode 10', 'AmethystGpuCxProbe.cpp', 'gMode == AGC_MODE_G4E &&', 'gMode == AGC_MODE_G4E + 100 &&'),
    ('G4f skipped in mode 11', 'AmethystGpuCxProbe.cpp', 'gMode == AGC_MODE_G4F &&', 'gMode == AGC_MODE_G4F + 100 &&'),
    ('G5-0 skipped in mode 12', 'AmethystGpuCxProbe.cpp', 'gMode == AGC_MODE_G5_0 &&', 'gMode == AGC_MODE_G5_0 + 100 &&'),
    ('G5a skipped in mode 13', 'AmethystGpuCxProbe.cpp', '(gMode == AGC_MODE_G5A ||', '(gMode == AGC_MODE_G5A + 100 ||'),
    ('G5b0 skipped in mode 14', 'AmethystGpuCxProbe.cpp', 'gMode == AGC_MODE_G5B0 && r.verdict', 'gMode == AGC_MODE_G5B0 + 100 && r.verdict'),
    ('G5b skipped in mode 15', 'AmethystGpuCxProbe.cpp', 'gMode == AGC_MODE_G5B &&', 'gMode == AGC_MODE_G5B + 100 &&'),
    ('G5c skipped in mode 16', 'AmethystGpuCxProbe.cpp', 'gMode == AGC_MODE_G5C && r.verdict', 'gMode == AGC_MODE_G5C + 100 && r.verdict'),
    ('G5d skipped in mode 17', 'AmethystGpuCxProbe.cpp', 'gMode == AGC_MODE_G5D && r.verdict', 'gMode == AGC_MODE_G5D + 100 && r.verdict'),
    ('hw_init not run while GX is held', 'AmethystGpuCxProbe.cpp', 'if (c || !gWithHwInit) return c;', 'if (c || gWithHwInit) return c;'),
    ('a hw_init value altered', 'GpuPowerBoard.h', '#define GPB_UBWC_TPL1 0x84u', '#define GPB_UBWC_TPL1 0x85u'),
    ('write not announced before the store', 'AmethystGpuCxProbe.cpp', '    g5dAnnounce(true, amethyst_gpu_g5d_guard.next, window, offset, value);\n    AG_MMIO_WRITE32(va, value);',
     '    AG_MMIO_WRITE32(va, value);\n    g5dAnnounce(true, amethyst_gpu_g5d_guard.next, window, offset, value);'),
    ('log not flushed before the access', 'AmethystGpuCxProbe.cpp', '        g5dFlush();\n    }\n    g5dShow', '    }\n    g5dShow'),
    ('access not shown on screen', 'AmethystGpuCxProbe.cpp', '    g5dShow(line1, line2);   // last', '    // last'),
    ('GX not checked before each access', 'AmethystGpuCxProbe.cpp', '? AG5E_OK : AG5E_GX_OFF;', '? AG5E_OK : AG5E_OK;'),
    ('read-back mismatches not judged', 'AmethystGpuG5d.h', 'if (r->hw.mismatches > AG5E_MAX_MISMATCHES) return -84;', ''),
    ('hw_init without a screen', 'AmethystGpuCxProbe.cpp', '    if (!g5dMapScreen()) {', '    if (!g5dMapScreen() && 0) {'),
    ('SQE copied with its first dword', 'AmethystGpuG5c.h', 'buffer[i] = fw[AG5D_SKIP + i];\n    r->copied', 'buffer[i] = fw[i];\n    r->copied'),
    ('SQE not cleaned to memory', 'AmethystGpuG5c.h', 'if (io->clean_invalidate(io->cookie, (void *)buffer, (capacity + 4095u) & ~(size_t)4095u)) {r->clean_failed = 1; return;}', ''),
    ('SQE read-back not compared', 'AmethystGpuG5c.h', 'r->differ += buffer[i] != fw[AG5D_SKIP + i];', ';'),
    ('the 1536 MiB pool left on', 'AmethystGpuCxProbe.cpp', '    native_adreno_pool_mib = 0;   //', '    //'),
    ('gate ignores the stream match register', 'AmethystGpuG5b.h', 'if (b->smr) return 7;', ''),
    ('context not built while GX is held', 'AmethystGpuCxProbe.cpp', 'const unsigned c = g5bContext();', 'const unsigned c = 0;'),
    ('bank survey leaves a bank out', 'AmethystGpuG5b0.h', 'i < AG5B_BANKS - 1u ? i + 1u : 1u', 'i < AG5B_BANKS - 1u ? i + 1u : 2u'),
    ('mode 13 runs G5-0 first, then starts again', 'AmethystGpuCxProbe.cpp', 'gMode == AGC_MODE_G5_0 &&', 'gMode >= AGC_MODE_G5_0 &&'),
    ('survey not run while GX is held', 'AmethystGpuG4f.h', '    if (io->held) AG4F_TRY(io->held(io->cookie));\n    // 7:', '    // 7:'),
    ('survey values not judged', 'AmethystGpuCxProbe.cpp', 'if (survey && verdict == 1) verdict = ag5a_verdict(&z);', ''),
    ('mode 12 runs G4f first, then starts again', 'AmethystGpuCxProbe.cpp', 'gMode == AGC_MODE_G4F &&', 'gMode >= AGC_MODE_G4F &&'),
    ('slumber without the AHB fence write', 'AmethystGpuG5.h', '    AG5_TRY(ag5_store(io, g, AG4D_WIN_GMU, AG5_AHB_FENCE_CTRL, 0u));\n', ''),
    ('slumber without the bus halt', 'AmethystGpuG5.h', '    AG5_TRY(ag5_store(io, g, AG4D_WIN_GPU, AG5_GBIF_HALT, 1u));\n', ''),
    ('RSC sleep request left set', 'AmethystGpuG5.h', 'const unsigned off = ag5_store(io, g, AG4D_WIN_GMU, AG5_RSCC_CONTROL_REQ, 0u);', 'const unsigned off = 0;'),
    ('GX state after the slumber not judged', 'AmethystGpuG5.h', '{r->failed = AG5_GX_ON; return;}', '{}'),
    ('mode 11 runs G4e first, then starts again', 'AmethystGpuCxProbe.cpp', 'gMode == AGC_MODE_G4E &&', 'gMode >= AGC_MODE_G4E &&'),
    ('reset after a pass', 'AmethystGpuG4f.h', '    r->step = 8;\n    return;\n', '    r->step = 8;\n    (void)ag4f_write(io, AG4D_SYSRESET, 1);\n    return;\n'),
    ('no release on the failure path', 'AmethystGpuG4f.h', 'if (g->oob_requested && !g->released && ag4f_store', 'if (0 && ag4f_store'),
    ('a bandwidth word altered', 'AmethystGpuG4fBwTable.h', '0x60fe43f9u', '0x60fe43f8u'),
    ('logging inside the vote wait', 'AmethystGpuCxProbe.cpp', 'if (gStores4f < AG5_STORES + 4) gStoreLog4f',
     'if (off == AG4E_DOORBELL && gStores4f > 167) for (int i = 0; i < 20; ++i) IOLog("x\\n");\n    if (gStores4f < AG5_STORES + 4) gStoreLog4f'),
    ('mode 10 runs G4d first, then starts again', 'AmethystGpuCxProbe.cpp', 'gMode == AGC_MODE_G4D &&', 'gMode >= AGC_MODE_G4D &&'),
    ('an expected performance-table word altered', 'AmethystGpuG4e.h', '0x00380201u, 0x00400302u, 0x00800403u, 0x00c00504u', '0x00380202u, 0x00400302u, 0x00800403u, 0x00c00504u'),
    ('table logged from inside the doorbell write', 'AmethystGpuCxProbe.cpp', 'if (gStores4e < AG4E_STORES + 4) gStoreLog4e',
     'if (off == AG4E_DOORBELL) for (int i = 0; i < 20; ++i) IOLog("x\\n");\n    if (gStores4e < AG4E_STORES + 4) gStoreLog4e'),
    ('boot-arg limit stays at 18', 'AmethystGpuCxProbe.cpp', 'value, AGC_MODE_MAX, &mode)', 'value, 18u, &mode)'),
    ('G5f skipped in mode 19', 'AmethystGpuCxProbe.cpp', 'gMode >= AGC_MODE_G5F &&', 'gMode >= AGC_MODE_G5F + 1 &&'),
    ('zap not run after the CP start', 'AmethystGpuCxProbe.cpp', 'const unsigned z = !p && gWithZap ? g5fZap() : p;', 'const unsigned z = p;'),
    ('G6a not run after the zap', 'AmethystGpuCxProbe.cpp', 'const unsigned a = !z && gWithRt ? g6aRenderTarget() : z;', 'const unsigned a = z;'),
    ('G6b not run after the render target', 'AmethystGpuCxProbe.cpp', 'const unsigned b = !a && gWithFill ? g6bFill() : a;', 'const unsigned b = a;'),
    ('G6c not run after the fill', 'AmethystGpuCxProbe.cpp', '    if (!gG7dHold) return g6cFrame();\n', '    if (!gG7dHold) return 0;\n'),
    ('the log level ignored', 'AmethystGpuCxProbe.cpp', '    gAgLog = level;\n', '    gAgLog = 2;\n'),
    ('an unknown log value logs nothing', 'AmethystGpuCxProbe.cpp', 'level > 2u) level = 2u;', 'level > 2u) level = 0u;'),
    ('verdicts hidden at level 0', 'AmethystGpuCxProbe.cpp', '#define AGV(...) (IOLog)(__VA_ARGS__)', '#define AGV(...) do {if (gAgLog) (IOLog)(__VA_ARGS__);} while (0)'),
    ('per-store lines at level 1', 'AmethystGpuCxProbe.cpp', 'if (gAgLog >= 2u) (IOLog)(__VA_ARGS__);} while (0)       // level 2', 'if (gAgLog >= 1u) (IOLog)(__VA_ARGS__);} while (0)       // level 2'),
    ('no flush before the first GX request', 'AmethystGpuCxProbe.cpp', '            g5Flush(gAgGxFlushes, gAgGxFlushFailed);\n', ''),
    ('the console not quieted', 'AmethystGpuCxProbe.cpp', '    __atomic_store_n(&disableConsoleOutput, 1, __ATOMIC_SEQ_CST);', ''),
    ('quiet only after the band is mapped', 'AmethystGpuCxProbe.cpp', '    g6dQuiet();\n    r.adopt_status = static_cast<unsigned>(gBand.adopt(r.fb_base + AG6C_MAP_OFFSET, AG6C_MAP_BYTES, amethyst_gpu_g5b_result.oas, AG6C_MAP_BYTES));',
     '    r.adopt_status = static_cast<unsigned>(gBand.adopt(r.fb_base + AG6C_MAP_OFFSET, AG6C_MAP_BYTES, amethyst_gpu_g5b_result.oas, AG6C_MAP_BYTES));\n    g6dQuiet();'),
    ('amethyst-gpu-quiet=0 ignored', 'AmethystGpuCxProbe.cpp', 'sizeof value) && value == 0) return;\n    AGV("AMETHYST GPU-CX: g6d', 'sizeof value) && value == 99) return;\n    AGV("AMETHYST GPU-CX: g6d'),
    ('the console not quiet by default', 'AmethystGpuCxProbe.cpp', '    unsigned value = 1;\n    if (PE_parse_boot_argn("amethyst-gpu-quiet"', '    unsigned value = 0;\n    if (!PE_parse_boot_argn("amethyst-gpu-quiet"'),
    ('the GPU level ignored', 'AmethystGpuCxProbe.cpp', '    g.level = gAgLevel;\n', ''),
    ('an unknown GPU level accepted', 'AmethystGpuCxProbe.cpp', 'sizeof perf) && !ag4f_level_for(perf)) {', 'sizeof perf) && !ag4f_level_for(perf) && 0) {'),
    ('the vote payload stays at level 1', 'AmethystGpuG4f.h', '{AG4F_VOTE_ACK_TYPE, g->level->perf, g->level->bw};', '{AG4F_VOTE_ACK_TYPE, 1u, 1u};'),
    ('the temperature stop ignored', 'AmethystGpuG7d.h', '        if (d >= AG7D_STOP_DECI) return AG7D_HOT;\n', ''),
    ('a stop value above 70 C', 'AmethystGpuG7d.h', '#define AG7D_STOP_DECI 700', '#define AG7D_STOP_DECI 701'),
    ('missing readings tolerated', 'AmethystGpuG7d.h', 'return ++s->bad_run >= AG7D_BAD_LIMIT ? AG7D_BAD_TEMP : AG7D_RUNNING;', 'return AG7D_RUNNING;'),
    ('the valid bit ignored', 'AmethystGpuG7d.h', 'return (status & AG7D_VALID) && t', 'return t'),
    ('a hold without amethyst-gpu-guards=0', 'AmethystGpuCxProbe.cpp', 'sizeof guards) && guards == 0) {', 'sizeof guards) || guards == 0) {'),
    ('G7f-2e: the hold refused at level 3 again', 'AmethystGpuCxProbe.cpp', 'gMode == AGC_MODE_G6C && (gAgLevel->perf == 1 || gAgLevel->perf == 3 || gAgLevel->perf == 6)) {gG7dHold', 'gMode == AGC_MODE_G6C && (gAgLevel->perf == 1 || gAgLevel->perf == 6)) {gG7dHold'),
    ('G7f-2f: the hold refused at level 6 again', 'AmethystGpuCxProbe.cpp', 'gMode == AGC_MODE_G6C && (gAgLevel->perf == 1 || gAgLevel->perf == 3 || gAgLevel->perf == 6)) {gG7dHold', 'gMode == AGC_MODE_G6C && (gAgLevel->perf == 1 || gAgLevel->perf == 3)) {gG7dHold'),
    ('a hold without a first temperature', 'AmethystGpuCxProbe.cpp', 's.ran = 1; s.stop = AG7D_NO_TEMP; gG7dHold = false;', 's.ran = 1;'),
    ('the bus halt allowed', 'AmethystGpuG7d.h', 'if (window == AG7E_GPU) return bytes == 4 && offset == AG7E_WPTR;', 'if (window == AG7E_GPU) return bytes == 4 && (offset == AG7E_WPTR || offset == 0xf114u);'),
    ('TLBIALL allowed', 'AmethystGpuG7d.h', '(offset == AG7E_CB + 0x610u || offset == AG7E_CB + 0x7f0u)', '(offset == AG7E_CB + 0x610u || offset == AG7E_CB + 0x618u || offset == AG7E_CB + 0x7f0u)'),
    ('the driver given a real clock', 'AmethystGpuCxProbe.cpp', 'const NativeAdrenoRingClock gClock7 = {nullptr, g7eZero, g7eIdle};', 'const NativeAdrenoRingClock gClock7 = {nullptr, g5eNow, g7eIdle};'),
    ('no 50 ms bound', 'AmethystGpuCxProbe.cpp', '    if (++gG7ePolls > AG7E_POLLS) return 1;', '    if (++gG7ePolls > 100u * AG7E_POLLS) return 1;'),
    ('a stuck job waited for again', 'AmethystGpuCxProbe.cpp', '    if (!g7eStep(core->waitFence(&wait, g7eClock()))) return -1;', '    if (!g7eStep(core->waitFence(&wait, g7eClock()))) {(void)core->releaseAll(g7eClock(), 50000); return -1;}'),
    ('the SMMU writes not fenced', 'AmethystGpuCxProbe.cpp', '    if (amethyst_gpu_g7e_guard.enabled)   // G7d-2: the driver', '    if (0)   // G7d-2: the driver'),
    ('the ring writes not fenced', 'AmethystGpuCxProbe.cpp', '    if (amethyst_gpu_g7e_guard.enabled) return g7eStore(offset, value);', '    if (0) return g7eStore(offset, value);'),
    ('wrong words accepted', 'AmethystGpuCxProbe.cpp', 'r.burst == 32 ? AG7E_OK : AG7E_WORDS;', 'r.burst == 32 ? AG7E_OK : AG7E_OK;'),
    ('GX loss ignored in the client', 'AmethystGpuCxProbe.cpp', '    if (g5dGate(nullptr)) {if (!amethyst_gpu_g7e.stop) amethyst_gpu_g7e.stop = AG7E_GX; return 1;}', ''),
    ('the frame drawn with the client', 'AmethystGpuCxProbe.cpp', '    if (!gG7dHold) return g6cFrame();\n', '    if (!gG7dHold || 1) (void)g6cFrame();\n'),
    ('the Home gate kept shut during the hold', 'AmethystGpuCxProbe.cpp', '    __atomic_store_n(&amethyst_gpu_read_verdict, 1, __ATOMIC_RELEASE);   // the bring-up', '    // the bring-up'),
    ('an SMMU fault ignored in the hold', 'AmethystGpuCxProbe.cpp', 'if ((s.fsr & AG5F_FSR_FAULTS) || s.gfsr != s.gfsr_before) {s.stop = AG7D_FAULT; break;}', ''),
    ('GX lost ignored in the hold', 'AmethystGpuCxProbe.cpp', '        if (e) {s.stop = e == AG5E_GX_OFF', '        if (0) {s.stop = e == AG5E_GX_OFF'),
    ('a fault ends with the power-down', 'AmethystGpuCxProbe.cpp', 'return s.stop == AG7D_FAULT ? static_cast<unsigned>(AG4F_FAULT) :', 'return s.stop == AG7D_FAULT ? 0u :'),
    ('a shorter hold', 'AmethystGpuG7d.h', '#define AG7D_HOLD_S 600u ', '#define AG7D_HOLD_S 60u '),
    ('amethyst-gpu-hold ignored', 'AmethystGpuG7d.h', 'value >= AG7D_HOLD_MIN && value <= AG7D_HOLD_MAX ? value : AG7D_HOLD_S;', 'value >= AG7D_HOLD_MIN && value <= AG7D_HOLD_MAX ? AG7D_HOLD_S : AG7D_HOLD_S;'),
    ('a hold below 30 s accepted', 'AmethystGpuG7d.h', 'value >= AG7D_HOLD_MIN && value', 'value >= 1u && value'),
    ('the service left open after the hold', 'AmethystGpuCxProbe.cpp', '    gG7fClosed = amethyst_gpu_g7f_publish != nullptr;\n    return hold;', '    return hold;'),
    ('the service left open after a failed client test', 'AmethystGpuCxProbe.cpp', '{gG7fClosed = amethyst_gpu_g7f_publish != nullptr; return t;}', '{return t;}'),
    ('a closed ring read reaches the bus', 'AmethystGpuCxProbe.cpp', 'return gG7fClosed ? 1 : g5eRead(AG5F_WIN_GPU, reg * 4u, value);', 'return g5eRead(AG5F_WIN_GPU, reg * 4u, value);'),
    ('a closed SMMU 32-bit write reaches the bus', 'AmethystGpuCxProbe.cpp', '    if (gG7fClosed) return 1;\n    if (amethyst_gpu_g7e_guard.enabled)   // G7d-2', '    if (amethyst_gpu_g7e_guard.enabled)   // G7d-2'),
    ('a closed write pointer reaches the bus', 'AmethystGpuCxProbe.cpp', 'if (gG7fClosed || !gG4dVa[AG4D_WIN_GPU] || (offset & 3u)', 'if (!gG4dVa[AG4D_WIN_GPU] || (offset & 3u)'),
    ('the fence dropped after the direct test', 'AmethystGpuCxProbe.cpp', 'if (!amethyst_gpu_g7f_publish) amethyst_gpu_g7e_guard.enabled = 0;', 'amethyst_gpu_g7e_guard.enabled = 0;'),
    ('the service given a real clock', 'AmethystGpuCxProbe.cpp', 'gClock7f = {nullptr, g7eZero, g7fIdle};', 'gClock7f = {nullptr, g4fNow, g7fIdle};'),
    ("the service given the direct test's idle", 'AmethystGpuCxProbe.cpp', 'gClock7f = {nullptr, g7eZero, g7fIdle};', 'gClock7f = {nullptr, g7eZero, g7eIdle};'),
    ('the service verdict not reported', 'AmethystGpuCxProbe.cpp', 'if (verdict == 1 || amethyst_gpu_g7f.stop != AG7F_OK) verdict = ag7f_verdict(&amethyst_gpu_g7f);', 'if (0) verdict = ag7f_verdict(&amethyst_gpu_g7f);'),
    # G7e-1 (PLAN-gpu-G7e.md section 4)
    ('G7e-1: hangcheck ticks never counted', 'AmethystGpuCxProbe.cpp', '    if (gG7dHolding) __atomic_fetch_add(&gG7gTicks, 1u, __ATOMIC_RELAXED);', ''),
    ('G7e-1: a hang not reported', 'AmethystGpuG7d.h', 'return !h->hangs && !h->restarts', 'return !h->restarts'),
    ('G7e-1: too few ticks accepted', 'AmethystGpuG7d.h', '    if (!held_s || h->ticks < held_s) return -207;\n', ''),
    ('G7e-1: a served open accepted', 'AmethystGpuG7d.h', '    if (p->served) return -206;\n', ''),
    ("G7e-1: the plugin's open answered", 'AmethystGpuG7d.h', '{(void)type; return AG7G_UNSUPPORTED;}', '{return type == 0x4147u ? 0 : AG7G_UNSUPPORTED;}'),
    ('G7e-1: MetalPluginName misspelt', 'AmethystGpuG7d.h', '{"MetalPluginName", "NativeAdrenoMetal"}', '{"MetalPluginName", "NativeAdrenoMetal.bundle"}'),
    ('G7e-1: MetalPluginClassName missing', 'AmethystGpuG7d.h', '{"MetalPluginClassName", "NativeAdrenoMetalDevice"}', '{"MetalPluginClass", "NativeAdrenoMetalDevice"}'),
    ('G7e-1: the grant as a wildcard (the v47 lesson)', 'AmethystGpuG7d.h', '{"NativeSandboxGrantProcess", "backboardd"}', '{"NativeSandboxGrantProcess", "*"}'),
    ('G7e-1: the accelerator registered after the hold', 'AmethystGpuCxProbe.cpp',
     'g7gAccel();   // G7e-1\n        if (amethyst_gpu_g7i.ran) g7iForward();\n    }\n    if (amethyst_gpu_g7i.forward) {const unsigned live = g7iHold(); gG7fClosed = true; return live;}   // G7f-1: returns only on the host\n    const unsigned hold = g7dHold();\n', ';\n        if (amethyst_gpu_g7i.ran) g7iForward();\n    }\n    if (amethyst_gpu_g7i.forward) {const unsigned live = g7iHold(); gG7fClosed = true; return live;}   // G7f-1: returns only on the host\n    const unsigned hold = g7dHold();\n    g7gAccel();\n'),
    ('G7e-1: no row at the hold start', 'AmethystGpuCxProbe.cpp', '    if (amethyst_gpu_g7g.registered) g7gRows(0);', ''),
    ('G7e-1: verdict not logged after a failed registration', 'AmethystGpuCxProbe.cpp', '    if (amethyst_gpu_g7g.ran) g7gEnd();', '    if (amethyst_gpu_g7g.registered) g7gEnd();'),
    # G7e-1b: the timeouts before the hold (the service's early polls) apart from those in it
    ('G7e-1b: a timeout in the hold accepted', 'AmethystGpuG7d.h', '           h->timeouts == h->base_timeouts;', '           1;'),
    ('G7e-1b: unexplained timeouts before the hold accepted', 'AmethystGpuG7d.h', 'return ag7g_base_explained(h) ? 1 : -209;', 'return 1;'),
    ('G7e-1b: every timeout counted as in the hold (G7e-1)', 'AmethystGpuG7d.h', '           h->timeouts == h->base_timeouts;', '           !h->timeouts;'),
    ('G7e-1b: no base taken', 'AmethystGpuCxProbe.cpp', '    g7gBase();\n', ''),
    ('G7e-1b: the service pauses not read', 'AmethystGpuCxProbe.cpp', 'gG7gBasePauses = static_cast<unsigned>(native_adreno_wait_outer[2]);', 'gG7gBasePauses = 0;'),
    ('G7e-1b: the base not handed to the verdict', 'AmethystGpuCxProbe.cpp', '    h.base_timeouts = gG7gBaseTimeouts; h.base_pauses = gG7gBasePauses;\n', ''),
    # G7f-1: the live path (PLAN-gpu-G7f.md sections 8-9)
    ('G7f-1: the board context never handed over', 'AmethystGpuCxProbe.cpp', '        const int handed = amethyst_gpu_g7i_board(gGpuContext);\n', '        const int handed = -1;\n'),
    ('G7f-1: the zero clock kept after the handover', 'AmethystGpuCxProbe.cpp', '        if (l.handed) clock = &gClock7i;\n', ''),
    ('G7f-1: the fence widened without switching', 'AmethystGpuCxProbe.cpp', 'if (l.handed && !l.switching && l.mode == 1) {', 'if (l.handed) {'),
    ('G7f-1: the fence widened after the rounds', 'AmethystGpuCxProbe.cpp', '    if (l.ran && !published) {', '    if (!published) amethyst_gpu_g7f_rounds(&r, g7fStopped);\n    if (l.ran && !published) {'),
    ('G7f-1: the kernel table not recorded', 'AmethystGpuCxProbe.cpp', '            g.kernel_ttbr0 = gGpuContext->vm()->ttbr0();\n', ''),
    ('G7f-1: any TTBR0 value passes', 'AmethystGpuG7d.h', '    if (bytes == 8) return offset == AG7E_CB + AG7I_TTBR0 && ag7i_ttbr0_ok(g->kernel_ttbr0, value);', '    if (bytes == 8) return offset == AG7E_CB + AG7I_TTBR0;'),
    ('G7f-1: another kernel table passes', 'AmethystGpuG7d.h', '    if (asid == AG7I_KERNEL_ASID) return kernel_ttbr0 && v == kernel_ttbr0;', '    if (asid == AG7I_KERNEL_ASID) return 1;'),
    ('G7f-1: process roots above 2^40 pass', 'AmethystGpuG7d.h', ' && root < AG7I_ROOT_LIMIT;', ';'),
    ('G7f-1: low ASIDs pass', 'AmethystGpuG7d.h', 'return asid >= AG7I_FIRST_ASID && root', 'return root'),
    ('G7f-1: TLBIALL with any value', 'AmethystGpuG7d.h', '    if (offset == AG7E_CB + AG7I_TLBIALL) return value == 0;', '    if (offset == AG7E_CB + AG7I_TLBIALL) return 1;'),
    ('G7f-1: CB_RESUME with any value', 'AmethystGpuG7d.h', '    if (offset == AG7E_CB + AG7I_RESUME) return value == 1;', '    if (offset == AG7E_CB + AG7I_RESUME) return 1;'),
    ('G7f-1: the widened fence without wide', 'AmethystGpuG7d.h', '    if (!g->wide || window != AG7E_SMMU) return 0;', '    if (window != AG7E_SMMU) return 0;'),
    ('G7f-1: the self-test skipped', 'AmethystGpuCxProbe.cpp', '        if (amethyst_gpu_g7i.ran) {const unsigned i = g7iSelf(); if (i) {gG7fClosed = true; return i;}}   // G7f-1\n', ''),
    ('G7f-1: an accepted table update judged ignored', 'AmethystGpuG7d.h', '    if (seen == process_ttbr0 && seen != kernel_ttbr0) return AG7I_SELF_IGNORED;', '    if (!status) return AG7I_SELF_IGNORED;'),
    ('G7f-1: a stuck self-test goes on', 'AmethystGpuCxProbe.cpp', '    return t.stop == AG7I_SELF_STUCK || g.refused ? static_cast<unsigned>(AG4F_FAULT) : 0u;', '    return 0u;'),
    ('G7f-1: forwarding after a failed self-test', 'AmethystGpuCxProbe.cpp', '    if (l.self_verdict == 1 && amethyst_gpu_g7g.registered && amethyst_gpu_g7i_forward) {', '    if (amethyst_gpu_g7g.registered && amethyst_gpu_g7i_forward) {'),
    ('G7f-1: the live hold ends at the verdict', 'AmethystGpuCxProbe.cpp', '        if (s.seconds == s.hold) g7iVerdict();\n', '        if (s.seconds == s.hold) {g7iVerdict(); break;}\n'),
    ('G7f-1: heat does not close the service', 'AmethystGpuCxProbe.cpp', '        } else if (heat == AG7D_HOT) g7iClose(AG7I_CLOSED_HOT);\n', '        } else if (0) g7iClose(AG7I_CLOSED_HOT);\n'),   # G7f-2e: at level 1 (else of the re-vote)
    # G8b-1: the fault branch logs the fault record (g8b fault row) before it counts and closes; the mutant drops the count and the close
    ('G7f-1: an SMMU fault ignored in the live hold', 'AmethystGpuCxProbe.cpp', '                ++l.faults; g7iClose(AG7I_CLOSED_FAULT);\n', ''),
    ('G7f-1: closing leaves the driver open', 'AmethystGpuCxProbe.cpp', '    gG7fClosed = true;   // every driver access refused from here on; clients get errors\n', ''),
    ('G7f-1: a fence refusal passes', 'AmethystGpuG7d.h', '    if (refused) return -227;\n', ''),
    ('G7f-1: no served open passes', 'AmethystGpuG7d.h', '    if (!l->served) return -225;\n', ''),
    ('G7f-1: no table switch passes', 'AmethystGpuG7d.h', '    return l->switches_cpu ? 1 : -226;', '    return 1;'),
    ('G7f-1: a closed service passes', 'AmethystGpuG7d.h', '    if (l->closed) return l->closed == AG7I_CLOSED_FAULT ? -228 : l->closed == AG7I_CLOSED_RESET ? -231 : -229;\n', ''),   # GR-1a2: -231 added
    ('G7f-1: live with any value', 'AmethystGpuCxProbe.cpp', 'gG7iLive = live == 1 && gG7dHold && amethyst_gpu_g7i_board;', 'gG7iLive = gG7dHold && amethyst_gpu_g7i_board;'),
    # G7f-1b: the stuck job and the diagnostics (PLAN-gpu-G7f.md sections 12-13)
    ('G7f-1b: a stuck job passes', 'AmethystGpuG7d.h', '    if (l->stuck) return -230;\n', ''),
    # G7f-1d: the dead-client verdict, the slot rows and the write pointer read-back (PLAN-gpu-G7f.md section 22)
    ('G7f-1d: a leaked connection passes', 'AmethystGpuG7d.h', '    if (l->leak_s >= AG7I_LEAK_S) return -234;\n', ''),
    ('G7f-1d: the leak logged every second', 'AmethystGpuCxProbe.cpp', '    if (l.leak_s >= AG7I_LEAK_S && !l.leak_at) {', '    if (l.leak_s >= AG7I_LEAK_S) {'),
    ('G7f-1d: no slot rows', 'AmethystGpuCxProbe.cpp', '    if (amethyst_gpu_g7i_slot) amethyst_gpu_g7i_slot(', '    if (false) amethyst_gpu_g7i_slot('),
    ('G7f-1d: the slot rows without the verdict', 'AmethystGpuCxProbe.cpp', 'amethyst_gpu_g7d.seconds, gG7iVerdict, gG7kWptrSync', 'amethyst_gpu_g7d.seconds, 0, gG7kWptrSync'),
    ('G7f-1d: the read-back always on', 'AmethystGpuCxProbe.cpp', '            gG7kWptrSync = wsync == 1 && gG7iLive;', '            gG7kWptrSync = true;'),
    ('G7f-1d: the read-back without the forward', 'AmethystGpuCxProbe.cpp', '            gG7kWptrSync = wsync == 1 && gG7iLive;', '            gG7kWptrSync = wsync == 1;'),
    ('G7f-1d: the read-back never counted', 'AmethystGpuCxProbe.cpp', '        ++gG7kSync[0];\n', ''),
    # G7f-1e: the second WPTR store and the power readings (PLAN-gpu-G7f.md sections 24-26)
    ('G7f-1e: the second store always on', 'AmethystGpuCxProbe.cpp', '            gG7kWptrTwice = twice == 1 && gG7iLive && !gG7kWptrSync;', '            gG7kWptrTwice = true;'),
    ('G7f-1e: the second store with wptr-sync', 'AmethystGpuCxProbe.cpp', '            gG7kWptrTwice = twice == 1 && gG7iLive && !gG7kWptrSync;', '            gG7kWptrTwice = twice == 1 && gG7iLive;'),
    ('G7f-1e: the second store without the forward', 'AmethystGpuCxProbe.cpp', '            gG7kWptrTwice = twice == 1 && gG7iLive && !gG7kWptrSync;', '            gG7kWptrTwice = twice == 1 && !gG7kWptrSync;'),
    ('G7f-1e: the second store never made', 'AmethystGpuCxProbe.cpp', '        if (back != value) ++gG7kTwice[1];\n        AG_MMIO_WRITE32(gG4dVa[AG4D_WIN_GPU] + offset, value);\n', '        if (back != value) ++gG7kTwice[1];\n'),
    ('G7f-1e: the slot rows without the twice counters', 'AmethystGpuCxProbe.cpp', 'gG7kWptrTwice ? gG7kTwice : nullptr', 'nullptr'),
    ('G7f-1f: the first temperature read not retried', 'AmethystGpuCxProbe.cpp', '    while (tries < AG7D_FIRST_TRIES) {\n', '    while (tries < 1) {\n'),
    ('G7f-1f: a retry keeps the stale reading count', 'AmethystGpuCxProbe.cpp', '        valid = 0;\n        for (unsigned i = 0; i < AG7D_SENSORS; ++i) {\n', '        for (unsigned i = 0; i < AG7D_SENSORS; ++i) {\n'),
    ('G7f-1f: retries without the pause', 'AmethystGpuCxProbe.cpp', '        if (tries) IOSleep(AG7D_FIRST_GAP_MS);\n', ''),
    ('G8a: [g8] row every 30 s', 'AmethystGpuCxProbe.cpp', 'if (amethyst_gpu_g8_row && !(s.seconds % 60u))', 'if (amethyst_gpu_g8_row && !(s.seconds % 30u))'),
    ('G8a: [g8] row never called', 'AmethystGpuCxProbe.cpp', 'if (amethyst_gpu_g8_row && !(s.seconds % 60u))', 'if (false)'),
    ('G8a judge: GPU faults not passed', 'AmethystGpuCxProbe.cpp', 'l.faults + (l.closed == AG7I_CLOSED_FAULT ? 1u : 0u), l.stuck);', '0u, l.stuck);'),
    ('G8a boot 2: stage screen never used', 'AmethystGpuCxProbe.cpp', '            if (gAgStage[0]) {   // G8a boot 2', '            if (false) {   // G8a boot 2'),
    ('G8a boot 2: amethyst-stage ignored', 'AmethystGpuCxProbe.cpp', 'if (PE_parse_boot_arg_str("amethyst-stage", stage, sizeof stage) && !ags_name(stage, gAgStage))', 'if (false)'),
    ('G8a boot 2: quiet bring-up never ends', 'AmethystGpuCxProbe.cpp', '    if (gAgQuietBringup) gAgLog = gAgLogLevel;   // quiet bring-up ends', '    if (false) gAgLog = gAgLogLevel;   // quiet bring-up ends'),
    ('G8a judge: stuck job not passed', 'AmethystGpuCxProbe.cpp', 'l.faults + (l.closed == AG7I_CLOSED_FAULT ? 1u : 0u), l.stuck);', 'l.faults + (l.closed == AG7I_CLOSED_FAULT ? 1u : 0u), 0u);'),
    ('G7f-1g map: the map idle never installed', 'AmethystGpuCxProbe.cpp', '        if (&native_adreno_map_idle) native_adreno_map_idle = g7lMapIdle;      // G7f-1g\n', ''),
    ('G7f-1g map: the map idle keeps the 50 ms merge', 'AmethystGpuCxProbe.cpp', '    ++gG7lMapPolls;\n    if (gG7fClosed)', '    ++gG7lMapPolls;\n    if (g7fIdle(nullptr)) return 1;\n    if (gG7fClosed)'),
    ('G7f-1g map: the map idle not removed at the close', 'AmethystGpuCxProbe.cpp', '    if (&native_adreno_map_idle) native_adreno_map_idle = nullptr;           // G7f-1g: back to the service\'s idle\n', ''),
    ('G7f-1g present: fences read after the close', 'AmethystGpuCxProbe.cpp', '    if (!gRing || !amethyst_gpu_g7i.forward || gG7fClosed || gRing->poisoned()) return -1;', '    if (!gRing || !amethyst_gpu_g7i.forward || gRing->poisoned()) return -1;'),
    ('G7f-1g present: fences read without the forward', 'AmethystGpuCxProbe.cpp', '    if (!gRing || !amethyst_gpu_g7i.forward || gG7fClosed || gRing->poisoned()) return -1;', '    if (!gRing || gG7fClosed || gRing->poisoned()) return -1;'),
    ('G7f-1e power: the power hook never installed', 'AmethystGpuCxProbe.cpp', '        if (&native_adreno_power_probe) native_adreno_power_probe = g7kPower;   // G7f-1e P1/P2\n', ''),
    ('G7f-1e: power reads without the forward', 'AmethystGpuCxProbe.cpp', '    if (gG7fClosed || !gG7jDiagReads || !gG4dVa[AG4D_WIN_GPU]', '    if (gG7fClosed || !gG4dVa[AG4D_WIN_GPU]'),
    ('G7f-1e power: the 0x092a word not counted', 'AmethystGpuCxProbe.cpp', '    if (gG7kPower[why][AG7K_POWER_DEAF] == 0xdeafbeadu) ++gG7kPowerDeaf[why];\n', ''),
    ('G7f-1e power: a power register moved', 'AmethystGpuG7d.h', '{0, 0x092au * 4u}', '{0, 0x092bu * 4u}'),
    ('G7f-1e power: a GMU power register read from the GPU window', 'AmethystGpuG7d.h', '{1, 0x46fa4u}', '{0, 0x36fa4u}'),
    ('G7f-1e power: any reason accepted', 'AmethystGpuCxProbe.cpp', '    if (why > 3) return;\n    if (gG7fClosed', '    if (why > 4) return;\n    if (gG7fClosed'),
    # G7f-1c-a: a dead ring, the diagnostic reads and the declined drain (PLAN-gpu-G7f.md section 18)
    ('G7f-1c-a: a dead ring passes', 'AmethystGpuG7d.h', '    if (l->ring_dead) return -233;\n', ''),
    ('G7f-1c-a: no dump when the ring dies', 'AmethystGpuCxProbe.cpp', '        if (amethyst_gpu_g7i_diag) amethyst_gpu_g7i_diag(l.dead_at, 3);\n', ''),
    ('G7f-1c-a: diagnostic reads never allowed', 'AmethystGpuCxProbe.cpp', '        gG7jDiagReads = true;\n', ''),
    ('G7f-1c-a: diagnostic reads without the forward', 'AmethystGpuCxProbe.cpp', '!(gG7jDiagReads && window == AG5F_WIN_GPU', '!(window == AG5F_WIN_GPU'),
    ('G7f-1c-a: diagnostic reads in every window', 'AmethystGpuCxProbe.cpp', '!(gG7jDiagReads && window == AG5F_WIN_GPU && ag7j', '!(gG7jDiagReads && ag7j'),
    ('G7f-1c-a: the GBIF halt reaches the guard', 'AmethystGpuCxProbe.cpp', '    if (offset == 0x3c45u * 4u) {++gG7jDrainsDeclined; return 1;}', ''),
    ('G7f-1c-a: the ring death logged every second', 'AmethystGpuCxProbe.cpp', '    if (l.ring_dead && !l.dead_at) {', '    if (l.ring_dead) {'),
    ('G7f-1b: the stuck count never resets', 'AmethystGpuCxProbe.cpp', 'l.submits > l.completed && l.completed == gG7iLastCompleted ? l.stuck_s + 1 : 0;', 'l.submits > l.completed ? l.stuck_s + 1 : 0;'),
    ('G7f-1b: outstanding work ignored', 'AmethystGpuCxProbe.cpp', 'l.submits > l.completed && l.completed == gG7iLastCompleted ? l.stuck_s + 1 : 0;', 'l.completed == gG7iLastCompleted ? l.stuck_s + 1 : 0;'),
    ('G7f-1b: no dump at a stuck job', 'AmethystGpuCxProbe.cpp', '        if (amethyst_gpu_g7i_diag) amethyst_gpu_g7i_diag(l.stuck_at, 1);\n', ''),
    ('G7f-1b: no periodic dumps', 'AmethystGpuCxProbe.cpp', '(dbg ? !(s.seconds % AG7I_DIAG_EVERY) :', '(dbg ? !(s.seconds % (AG7I_DIAG_EVERY * 100)) :'),
    # W3 log diet and thermal guard (PLAN-wifi.md 39)
    ('W3 diet: periodic dumps without logdbg', 'AmethystGpuCxProbe.cpp', ': s.seconds == s.hold)) amethyst_gpu_g7i_diag(', ': !(s.seconds % AG7I_DIAG_EVERY))) amethyst_gpu_g7i_diag('),
    ('W3 diet: logdbg on with any value', 'AmethystGpuCxProbe.cpp', '&& dbg == 1) amethyst_gpu_log_debug = 1;', ') amethyst_gpu_log_debug = 1;'),
    ('W3 diet: no window-end level row', 'AmethystGpuCxProbe.cpp', 'if (dbg ? !(s.seconds % 10u) : s.seconds == s.hold) {', 'if (dbg ? !(s.seconds % 10u) : false) {'),
    ('W3 diet: 30 s temperature rows kept', 'AmethystGpuCxProbe.cpp', '        if (dbg && !(s.seconds % AG7D_LOG_EVERY)) {   // W3 diet', '        if (!(s.seconds % AG7D_LOG_EVERY)) {   // W3 diet'),
    ('W3 diet: G7d hold rows kept', 'AmethystGpuCxProbe.cpp', 'if ((amethyst_gpu_log_debug && !(s.seconds % AG7D_LOG_EVERY)) || s.stop) {', 'if (!(s.seconds % AG7D_LOG_EVERY) || s.stop) {'),
    ('W3 thermal: the guard never acts', 'AmethystGpuCxProbe.cpp', 'if (!l.closed && heat != AG7D_BAD_TEMP && thermal.on && !thermal.limited) {', 'if (false) {'),
    ('W3 thermal: G7f-2e rule also at 70 C', 'AmethystGpuCxProbe.cpp', '        if (!agt_old_rule(&thermal) && heat == AG7D_HOT) {\n', '        if (false) {\n'),
    ('W3 thermal: revote level not armed', 'AmethystGpuCxProbe.cpp', '    g5.revote_level = level;\n', ''),
    ('W3 thermal: guard checks level 1 only', 'AmethystGpuG5.h', 'const struct ag4f_level *lv = &ag4f_levels[g->revote_level];', 'const struct ag4f_level *lv = &ag4f_levels[0];'),
    ('W3 thermal: failed drop keeps serving', 'AmethystGpuCxProbe.cpp', '"%u, fw %x): the service closes\\n", s.seconds, up / 1000000ull, a, b, hottest / 10, hottest % 10, from, AGT_LOW_KHZ,\n                      amethyst_gpu_g7e_drop[2], amethyst_gpu_g7e_drop[6], amethyst_gpu_g7e_drop[5]);\n                g7iClose(AG7I_CLOSED_HOT);', '"%u, fw %x): the service closes\\n", s.seconds, up / 1000000ull, a, b, hottest / 10, hottest % 10, from, AGT_LOW_KHZ,\n                      amethyst_gpu_g7e_drop[2], amethyst_gpu_g7e_drop[6], amethyst_gpu_g7e_drop[5]);'),
    ('G7f-1b: the window end not marked', 'AmethystGpuCxProbe.cpp', 's.seconds == s.hold ? 2u : 0u', '0u'),
    ('G7f-1b: the hold argument ignored by the live hold', 'AmethystGpuCxProbe.cpp', '        if (s.seconds == s.hold) g7iVerdict();\n', '        if (s.seconds == 600) g7iVerdict();\n'),
    # G7f-0: the trust and add-on rules (PLAN-gpu-G7f.md section 3)
    ('G7f-0: the trust read never made', 'AmethystGpuCxProbe.cpp', '    if (amethyst_gpu_g7h_trust) g7hTrust();\n', ''),
    ('G7f-0: the Apple control not required', 'AmethystGpuG7d.h', '    if (!(t->apple & 1u)) return -211;\n', ''),
    ('G7f-0: the absent control not checked', 'AmethystGpuG7d.h', '    if (t->absent) return -212;\n', ''),
    ("G7f-0: the Vulkan library's hash not required", 'AmethystGpuG7d.h', '    if (!(t->vulkan & 1u)) return -213;\n', ''),
    ("G7f-0: the plugin's hash not required", 'AmethystGpuG7d.h', '    if (!(t->metal & 1u)) return -214;\n', ''),
    ('G7f-0: a failed file write accepted', 'AmethystGpuG7d.h', 't->files != want || t->failed ||', 't->files != want ||'),
    ('G7f-0: a missing file accepted', 'AmethystGpuG7d.h', ' || t->written + t->same != want) return -215;', ') return -215;'),
    ('W4b: the add-on count ignores the Wi-Fi mode', 'AmethystGpuCxProbe.cpp', 't.expected = wifiMode == 7 ? AG7H_FILES_W4 : AG7H_FILES;', 't.expected = AG7H_FILES;'),
    ('W4b: any Wi-Fi mode expects the W4 add-on', 'AmethystGpuCxProbe.cpp', 't.expected = wifiMode == 7 ? AG7H_FILES_W4 : AG7H_FILES;', 't.expected = AG7H_FILES_W4;'),
    ('W4b: the expected count not used', 'AmethystGpuG7d.h', 'const int want = t->expected ? t->expected : AG7H_FILES;', 'const int want = AG7H_FILES;'),
    ('G7f-0: the mount not required', 'AmethystGpuG7d.h', 'return t->stage == 5 && t->status == 0 ? 1 : -216;', 'return 1;'),
    ('G7f-0: the trust verdict left off the end screen', 'AmethystGpuCxProbe.cpp', 'v == 1 && gG7hVerdict == 1 ? "OK" : "FAIL"', 'v == 1 ? "OK" : "FAIL"'),
    ('the hold after a failed service test', 'AmethystGpuCxProbe.cpp', 'if (f || ag7f_verdict(&amethyst_gpu_g7f) != 1) {gG7fClosed = true; return f;}', 'if (f) {gG7fClosed = true; return f;}'),
    ('a stuck service job powers down', 'AmethystGpuCxProbe.cpp', 'return r.stop == AG7F_TIMEOUT || r.stop == AG7F_REFUSED', 'return r.stop == AG7F_REFUSED'),
    ('the service wait gap ignored', 'AmethystGpuG7d.h', 'now_ns - s->last_ns > AG7F_GAP_NS', '0'),
    ('the service wait time bound dropped', 'AmethystGpuG7d.h', ' || now_ns - s->start_ns >= AG7F_WAIT_NS', ''),
    ('a 500 ms service wait', 'AmethystGpuG7d.h', '#define AG7F_WAIT_NS 50000000ull', '#define AG7F_WAIT_NS 500000000ull'),
    ('the wrong sensors', 'AmethystGpuG7d.h', 'ag7d_sensor[AG7D_SENSORS] = {4u, 5u};', 'ag7d_sensor[AG7D_SENSORS] = {3u, 4u};'),
    ('a level 6 table word altered', 'AmethystGpuG4f.h', '0x01000706u, 0x0fffc7ffu', '0x01000706u, 0x0fffc6ffu'),
    ('level 6 not found in the table', 'AmethystGpuG4f.h', 'for (unsigned i = 0; i < AG4F_LEVELS; ++i) if (ag4f_levels[i].perf == perf)', 'for (unsigned i = 0; i < 2u; ++i) if (ag4f_levels[i].perf == perf)'),
    ('a level 3 table word altered', 'AmethystGpuG4f.h', '0x00800403u, 0x0fffc4ffu', '0x00800403u, 0x0fffc3ffu'),
    ('console restored before the hold', 'AmethystGpuCxProbe.cpp', '    if (r.drawn) {\n        for (r.held_steps', '    g6dRestore();\n    if (r.drawn) {\n        for (r.held_steps'),
    ('console never restored', 'AmethystGpuCxProbe.cpp', '    __atomic_store_n(&disableConsoleOutput, gQuietSaved, __ATOMIC_SEQ_CST);', ''),
    ('console restored to on, not to what it was', 'AmethystGpuCxProbe.cpp', '&disableConsoleOutput, gQuietSaved,', '&disableConsoleOutput, 0,'),
    ('G6c after a failed fill', 'AmethystGpuCxProbe.cpp', 'if (ag6b_verdict(&amethyst_gpu_g6b_guard, &amethyst_gpu_g6b_result) != 1) {', 'if (0) {'),
    ('the console not checked', 'AmethystGpuCxProbe.cpp', '    if (r.console_bad) {', '    if (0) {'),
    ('no hold', 'AmethystGpuG6c.h', '#define AG6C_HOLD_STEPS 100u', '#define AG6C_HOLD_STEPS 0u'),
    ('a result logged before the hold', 'AmethystGpuCxProbe.cpp', '    r.drawn = !ag6c_faulted(&r);', '    r.drawn = !ag6c_faulted(&r);\n    IOLog("AMETHYST GPU-CX: g6c pixels early\\n");'),
    ('the frame not judged', 'AmethystGpuG6c.h', 'if (r->bad_pixels) return -144;', ''),
    ('the frame not flushed before the store', 'AmethystGpuCxProbe.cpp', '        g5Flush(r.flushes, r.flush_failed);\n        g5dShow("G6C DRAWING', '        g5dShow("G6C DRAWING'),
    ('a faulted run held', 'AmethystGpuCxProbe.cpp', 'r.drawn = !ag6c_faulted(&r);', 'r.drawn = 1;'),
    ('a G6c fault ignored', 'AmethystGpuCxProbe.cpp', 'return r.state_read && ag6c_faulted(&r) ? static_cast<unsigned>(AG4F_FAULT) : 0u;', 'return 0u;'),
    ('dropped G6c write pointer not noticed', 'AmethystGpuCxProbe.cpp', 'amethyst_gpu_g6c_guard.dropped = *status & 1u;', ''),
    ('G6b after a failed render target', 'AmethystGpuCxProbe.cpp', 'if (ag6a_verdict(&amethyst_gpu_g6a_guard, &amethyst_gpu_g6a_result) != 1) {', 'if (0) {'),
    ('target not poisoned again', 'AmethystGpuCxProbe.cpp', '    for (uint32_t i = 0; i < AG6A_WORDS; ++i) buffer[i] = AG6A_POISON;\n    if (g5ePublish(nullptr, buffer, AG6A_BYTES) || g5eAcquire', '    if (g5ePublish(nullptr, buffer, AG6A_BYTES) || g5eAcquire'),
    ('drawn pixels read without invalidating', 'AmethystGpuCxProbe.cpp', '    if (r.stop || g5eAcquire(nullptr, buffer, AG6A_BYTES)) return;\n    ag6b_check', '    if (r.stop) return;\n    ag6b_check'),
    ('drawn pixels not judged', 'AmethystGpuG6b.h', 'if (r->bad_words) return -134;', ''),
    ('the colour cache not cleaned', 'AmethystGpuG6b.h', '0x70460001u, 0x00000021u, 0x70268000u,', '0x70460001u, 0x00000019u, 0x70268000u,'),
    ('a wrong pitch', 'AmethystGpuG6b.h', '0x00000000u, 0x00000010u,', '0x00000000u, 0x00000011u,'),
    ('the G6b store not flushed', 'AmethystGpuCxProbe.cpp', '        g5Flush(r.flushes, r.flush_failed);\n        g6bShow("G6B 2D FILL");', '        g6bShow("G6B 2D FILL");'),
    ('a G6b fault ignored', 'AmethystGpuCxProbe.cpp', 'return r.state_read && ag6b_faulted(&r) ? static_cast<unsigned>(AG4F_FAULT) : 0u;', 'return 0u;'),
    ('dropped G6b write pointer not noticed', 'AmethystGpuCxProbe.cpp', 'amethyst_gpu_g6b_guard.dropped = *status & 1u;', ''),
    ('G6a after a failed zap stage', 'AmethystGpuCxProbe.cpp', 'if (ag5g_verdict(&amethyst_gpu_g5f_guard, &amethyst_gpu_g5f_result) != 1) {', 'if (0) {'),
    ('render target poison not checked', 'AmethystGpuCxProbe.cpp', '    if (g5eAcquire(nullptr, buffer, AG6A_BYTES)) {r.precondition = 1; return;}\n    for (uint32_t i = 0; i < AG6A_WORDS; ++i) r.poison_bad += buffer[i] != AG6A_POISON;', '    if (g5eAcquire(nullptr, buffer, AG6A_BYTES)) {r.precondition = 1; return;}'),
    ('render target read without invalidating', 'AmethystGpuCxProbe.cpp', 'if (r.stop || g5eAcquire(nullptr, buffer, AG6A_BYTES)) return;\n    ag6a_check', 'if (r.stop) return;\n    ag6a_check'),
    ('render target contents not judged', 'AmethystGpuG6a.h', 'if (r->bad_words) return -124;', ''),
    ('the G6a store not flushed', 'AmethystGpuCxProbe.cpp', '        g6aLogged();\n        g6aShow("G6A THREE CP WRITES");', '        g6aShow("G6A THREE CP WRITES");'),
    ('a G6a fault ignored', 'AmethystGpuCxProbe.cpp', 'return r.state_read && ag6a_faulted(&r) ? static_cast<unsigned>(AG4F_FAULT) : 0u;', 'return 0u;'),
    ('dropped G6a write pointer not noticed', 'AmethystGpuCxProbe.cpp', 'amethyst_gpu_g6a_guard.dropped = *status & 1u;', ''),
    ('the RTC read not started', 'AmethystGpuCxProbe.cpp', '    amethyst_rtc_start();   // before', '    // before'),
    ('a refused call is retried', 'AmethystGpuCxProbe.cpp', '                if (ok) ok = g5fCall(n);', '                if (ok) ok = g5fCall(n) || g5fCall(n);'),
    ('secure exit despite a refusal', 'AmethystGpuCxProbe.cpp', '            if (ok) g5fExit();', '            if (ok || 1) g5fExit();'),
    ('the TrustZone result not checked', 'AmethystGpuG5f.h', 'return !x0 && (call < AG5G_INIT_IMAGE ? x1 != 0 : x1 == 0);', 'return !x0 || x0 == x1;'),
    ('the status word not checked', 'AmethystGpuG5f.h', 'return !x0 && (call < AG5G_INIT_IMAGE ? x1 != 0 : x1 == 0);', 'return (call < AG5G_INIT_IMAGE ? x1 != 0 : x1 == 0) || x0;'),
    ('region written before mem_setup', 'AmethystGpuCxProbe.cpp', '                if (n == AG5G_AUTH) ok = g5fRegion();', '                if (n == AG5G_MEM_SETUP) ok = g5fRegion();'),
    ('metadata not cleaned to memory', 'AmethystGpuCxProbe.cpp', 'if (NativeAdrenoMaintainOwnedPages(gZapMetaVa, AG5F_PAGE, NativeAdrenoCleanInvalidate) != kIOReturnSuccess) return 4;', ''),
    ('region not checked against kernel memory', 'AmethystGpuCxProbe.cpp', '        return 3;\n    gZapMeta', '        ;\n    gZapMeta'),
    ('power-up list not cleaned', 'AmethystGpuCxProbe.cpp', 'if (!r.list_status && g5ePublish(nullptr, pwrup, AG5F_PAGE)) r.list_status = 1;', ''),
    ('the zap call not announced', 'AmethystGpuCxProbe.cpp', 'static_cast<unsigned long long>(r[4]));\n    g5fLogged();\n    g5fShow(line1, line2);', 'static_cast<unsigned long long>(r[4]));\n    g5fShow(line1, line2);'),
    ('GMEM_PROTECT left out', 'AmethystGpuCxProbe.cpp', 'if (!g5fStore(AG5F_APERTURE, AG5F_APERTURE_BR) && !g5fStore(AG5G_GMEM_OFFSET, AG5G_GMEM_VALUE)) (void)g5fStore(AG5F_APERTURE, 0);', ''),

    ('G5e skipped in mode 18', 'AmethystGpuCxProbe.cpp', 'gMode == AGC_MODE_G5E && r.verdict', 'gMode == AGC_MODE_G5E + 100 && r.verdict'),
    ('CP not started after hw_init', 'AmethystGpuCxProbe.cpp', 'if (h || !gWithCp) return h;', 'if (h || gWithCp) return h;'),
    ('hw_init step not flushed', 'AmethystGpuCxProbe.cpp', '            g5dFlush();\n        }\n    } else {', '        }\n    } else {'),
    ('G5e store not flushed', 'AmethystGpuCxProbe.cpp', '            g5Flush(r.flushes, r.flush_failed);\n        }\n        g5dShow(line1, line2);', '        }\n        g5dShow(line1, line2);'),
    ('ring not cleaned to memory', 'AmethystGpuCxProbe.cpp', 'if (NativeAdrenoMaintainOwnedPages(const_cast<uint32_t *>(words), bytes, NativeAdrenoClean)',
     'if (bytes != AG5F_RING_BYTES && NativeAdrenoMaintainOwnedPages(const_cast<uint32_t *>(words), bytes, NativeAdrenoClean)'),
    ('fence read without invalidating', 'AmethystGpuCxProbe.cpp', 'if (NativeAdrenoMaintainOwnedPages(const_cast<uint32_t *>(words), bytes, NativeAdrenoCleanInvalidate) != kIOReturnSuccess) return 1;', ''),
    ('dropped write pointer not noticed', 'AmethystGpuCxProbe.cpp', 'amethyst_gpu_g5e_guard.dropped = *status & 1u;', ''),
    ('a CP fault ignored', 'AmethystGpuG5e.h', 'return r->cp_global || ', 'return '),
    ('scratch value not judged', 'AmethystGpuG5e.h', '|| r->scratch != AG5F_SCRATCH_VALUE) return -94;', ') return -94;'),
    ('idle not judged', 'AmethystGpuG5e.h', 'if (!r->idle) return -97;', ''),
    ('a CP failure skips the power-down', 'AmethystGpuCxProbe.cpp', 'return as_g4f[r.stop];\n}\n\n// ---- G5f', 'return ag5f_verdict(&g, &r) == 1 ? 0u : static_cast<unsigned>(AG4F_FAULT);\n}\n\n// ---- G5f'),
    ('a TrustZone refusal skips the power-down', 'AmethystGpuCxProbe.cpp', 'return as_g4f[r.stop];\n}\n\n// ---- G6a', 'return v == 1 ? 0u : static_cast<unsigned>(AG4F_FAULT);\n}\n\n// ---- G6a'),
    ('a CP failure not reported', 'AmethystGpuCxProbe.cpp', 'if (cp && (verdict == 1 ||', 'if (cp && (verdict == 100 ||'),

]
# G7f-1e: the power mutants need a NativeAdreno tree with the driver's hook (9ec8910 on): an older tree has none, nothing is read there, and they
# cannot fail any case.
if 'native_adreno_power_probe' not in (cg.ADRENO / 'NativeAdrenoSubmit.cpp').read_text():
    MUTANTS = [m for m in MUTANTS if not m[0].startswith('G7f-1e power:')]
# G7f-1g: the map idle mutants need the driver's hook (4cc9104 on)
if 'native_adreno_map_idle' not in (cg.ADRENO / 'NativeAdrenoUserClient.cpp').read_text():
    MUTANTS = [m for m in MUTANTS if not m[0].startswith('G7f-1g map:')]


JOBS, RAM_JOBS, NICE = 8, 6, 19
RAM_LIMIT = 14 * 10**9      # bytes of used RAM (MemTotal - MemAvailable)


def ram_used():
    info = dict(line.split(':', 1) for line in Path('/proc/meminfo').read_text().splitlines())
    return (int(info['MemTotal'].split()[0]) - int(info['MemAvailable'].split()[0])) * 1024


class Gate:
    """At most `limit` tasks at once; the limit drops to RAM_JOBS, once and for the rest of the run, when used RAM passes RAM_LIMIT (sampled each second)."""
    def __init__(self, limit):
        self.limit, self.active, self.peak = limit, 0, 0
        self.free = threading.Condition()
        threading.Thread(target=self.watch, daemon=True).start()

    def watch(self):
        while True:
            self.sample()
            time.sleep(1)

    def sample(self):
        used = ram_used()
        self.peak = max(self.peak, used)
        if used > RAM_LIMIT and self.limit > RAM_JOBS:
            self.limit = RAM_JOBS
            print(f'check-gpu-chain: {used / 1e9:.1f} GB of RAM used, continuing with -j {RAM_JOBS}', file=sys.stderr, flush=True)

    def __enter__(self):
        with self.free:
            self.sample()
            while self.active >= self.limit:
                self.free.wait()
            self.active += 1

    def __exit__(self, *exc):
        with self.free:
            self.active -= 1
            self.free.notify_all()


def run(cmd, **kw):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, **kw)
    if r.returncode:
        raise SystemExit(f'FAILED: {" ".join(map(str, cmd))}\n{r.stdout[-4000:]}{r.stderr[-6000:]}')
    return r.stdout


def must_replace(text, old, new, what):
    if text.count(old) != 1:
        raise SystemExit(f'{what}: expected one "{old}", found {text.count(old)}')
    return text.replace(old, new)


def headers(inc):
    (inc / 'IOKit').mkdir(parents=True); (inc / 'kern').mkdir(); (inc / 'pexpert').mkdir()
    f = (cg.ADRENO / 'tests/XnuMemoryFixture.h').read_text()
    f = must_replace(f, 'static IOMemoryDescriptor *withRange(uint64_t physical,uint64_t bytes) {', 'static class IODeviceMemory *withRange(uint64_t physical,uint64_t bytes) {', 'fixture')
    f = must_replace(f, 'if(posix_memalign(&d->device_raw,4096,bytes))std::abort();\n        std::memset(d->device_raw,0xa5,bytes);', 'd->device_raw=chain_phys(physical,bytes);', 'fixture')
    f = must_replace(f, 'std::free(device_raw);} else', '} else', 'fixture')
    f = must_replace(f, 'void *va=nullptr;unsigned options=0;', 'void *va=nullptr;unsigned options=0;uint64_t bytes=0;\n    uint64_t getLength() {return bytes;}', 'fixture')
    f = must_replace(f, 'm->va=device_raw;m->options=map_options;', 'm->va=device_raw;m->options=map_options;m->bytes=bytes;', 'fixture')
    # G7d-2: a kernel view of a system buffer (IOBufferMemoryDescriptor inherits IOMemoryDescriptor::map in XNU): its own pages
    f = must_replace(f, '    void retain() {++retains;}\n', '    void retain() {++retains;}\n    class IOMemoryMap *map(unsigned options);\n', 'fixture')
    f = must_replace(f, '/* withRange over an existing physical range', 'inline IOMemoryMap *IOBufferMemoryDescriptor::map(unsigned o) {\n    auto *m=new IOMemoryMap;m->va=raw;m->options=o;m->bytes=bytes;++fixture.maps_live;return m;\n}\n/* withRange over an existing physical range', 'fixture')
    f = must_replace(f, 'using IOReturn=int;', 'void *chain_phys(uint64_t physical,uint64_t bytes);\nusing IOReturn=int;', 'fixture')
    f = must_replace(f, 'inline uint64_t mach_absolute_time() {static uint64_t now;return ++now;}', 'inline uint64_t chain_clock_us;\ninline uint64_t mach_absolute_time() {return ++chain_clock_us;}', 'fixture')
    f = must_replace(f, 'inline void IODelay(unsigned) {}', 'inline void IODelay(unsigned us) {chain_clock_us+=us;}', 'fixture')
    (inc / 'XnuMemoryFixture.h').write_text(f)
    (inc / 'chain_host.h').write_text('''#ifndef CHAIN_HOST_H
#define CHAIN_HOST_H
#include <cstdarg>
#include <cstdio>
#include <string>
#include "XnuMemoryFixture.h"
constexpr unsigned kIOMapInhibitCache = 0x100, kIOMapReadOnly = 0x1000;
struct PE_Video {unsigned long v_baseAddr, v_display, v_rowBytes, v_width, v_height, v_depth;};
int PE_current_console(PE_Video *video);
using thread_t = void *;
using wait_result_t = int;
constexpr int KERN_SUCCESS = 0;
using vm_offset_t = uintptr_t;
constexpr IOReturn kIOReturnAborted = 0x2eb;   // GR-1b: the driver fixture has none (a value of its own)
void IOLog(const char *format, ...) __attribute__((format(printf, 1, 2)));
int PE_parse_boot_argn(const char *name, void *out, int bytes);
int kernel_thread_start(void (*body)(void *, wait_result_t), void *argument, thread_t *thread);
inline void thread_deallocate(thread_t) {}
void chain_sleep(unsigned ms);
inline void IOSleep(unsigned ms) {chain_sleep(ms);}
inline void *IOMalloc(size_t bytes) {return calloc(1, bytes);}   // W5c A6: the digit guide band (never reached here: no bit 4096)
inline void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) {*ns = t * 1000;}   // the host clock counts microseconds
uint32_t chain_read32(uintptr_t address);
void chain_write32(uintptr_t address, uint32_t value);
#define AG_MMIO_READ32(address) chain_read32((uintptr_t)(address))
#define AG_MMIO_WRITE32(address, value) chain_write32((uintptr_t)(address), (value))
void chain_smc(uint64_t *r);
#define AG_SMC(r) chain_smc(r)
#endif
''')
    for n in ('IOKit/IOTypes.h', 'IOKit/IOReturn.h', 'IOKit/IOBufferMemoryDescriptor.h', 'IOKit/IODeviceMemory.h', 'IOKit/IOMemoryDescriptor.h',
              'IOKit/IOLib.h', 'kern/task.h', 'kern/thread.h', 'kern/clock.h', 'pexpert/pexpert.h'):
        (inc / n).write_text('#include "chain_host.h"\n')


def post_checks(out):
    """What the real program's output (one stripped stdout per case, MODES then FAULTS) must satisfy besides each case passing."""
    # G7a: the same run at every log level makes the same device writes and SMCs
    levels = [l for l in out if re.match(r'mode 22 fault (log[a-z0-9]+-)?quiet-console:', l)]
    if len(levels) != 5 or len({l.split('device hash ')[1] for l in levels}) != 1:
        raise SystemExit('FAIL check-gpu-chain: the log level changes the device accesses\n' + '\n'.join(levels))
    print(f'PASS log levels: 5 runs, one device hash {levels[0].split("device hash ")[1]}')
    # G7b, G7c: 264, 510 and 763 MHz differ in the vote payload (RAM) only
    clocks = [l for l in out if re.match(r'mode 22 fault (mhz[136]-)?quiet-console:', l)]
    if len(clocks) != 4 or len({l.split('device hash ')[1] for l in clocks}) != 1:
        raise SystemExit('FAIL check-gpu-chain: the GPU level changes the device accesses\n' + '\n'.join(clocks))
    # G7d-1: the hold writes nothing: a held run that ends by time or temperature makes exactly G7c's device writes and SMCs
    # G7d-2: the hold writes nothing (held runs ending by time, heat or missing readings: one hash); without guards=0 the boot is G7c's
    # G7f-2e/2f: levels 3 and 6 hold too, so hold-level3 and hold-level6 join the held runs (same device accesses: the vote payload is RAM)
    g7c = [l for l in out if re.match(r'mode 22 (fault default-console|hold (hold-notemp|guards1|guards-absent)):', l)]
    held = [l for l in out if re.match(r'mode 22 hold (hold-ok|hold-hot|hold-bad|hold-warm|hold-one-bad|hold-level3|hold-level6|hold-diet):', l)]   # W3: the diet writes nothing either
    if len(g7c) != 4 or len({l.split('device hash ')[1] for l in g7c}) != 1 or len(held) != 8 or len({l.split('device hash ')[1] for l in held}) != 1:
        raise SystemExit('FAIL check-gpu-chain: device accesses differ\n' + '\n'.join(g7c + held))
    print(f'PASS G7d-2: 3 runs equal to G7c ({g7c[0].split("device hash ")[1]}), 8 held runs equal ({held[0].split("device hash ")[1]})')
    print(f'PASS GPU levels: 4 runs, one device hash {clocks[0].split("device hash ")[1]}')
    # W3: the log diet changes no device access; G8a boot 2: nor does the quiet bring-up (live-quiet = the phone's level 1, no logdbg)
    diet = [l for l in out if re.match(r'mode 22 live (live-ok300|live-diet|live-quiet):', l)]
    if len(diet) != 3 or len({l.split('device hash ')[1] for l in diet}) != 1:
        raise SystemExit('FAIL check-gpu-chain: the log diet or the quiet bring-up changed device accesses\n' + '\n'.join(diet))
    print(f'PASS W3 diet + quiet bring-up: live-ok300, live-diet and live-quiet make the same device accesses ({diet[0].split("device hash ")[1]})')


def main():
    ap = argparse.ArgumentParser(add_help=True)
    ap.add_argument('-j', type=int, default=JOBS)
    ap.add_argument('--no-cache', action='store_true', help='read and write nothing in the cache; every compile and case really runs')
    ap.add_argument('--clear-cache', action='store_true', help='remove ~/.cache/unixnu-chain first')
    ap.add_argument('--wait-idle', action='store_true', help='with --no-cache: wait (polling every 30 s) while other heavy processes run, instead of exiting 3')
    ap.add_argument('--tier', choices=('full', 'fast'), default='full', help='fast: only what testselect.py picks for the changed files')
    ap.add_argument('--engine', choices=('new', 'old'), default='new', help='old: one compile per mutant and every case (timing comparisons)')
    ap.add_argument('case', nargs='*', help='<mode> [fault]: print that run\'s whole probe log')
    opt = ap.parse_args()
    jobs, args = opt.j, opt.case
    if jobs < 1:
        raise SystemExit('check-gpu-chain: -j needs a positive number')
    os.nice(max(0, NICE - os.nice(0)))                                   # inherited by every compiler and test process
    subprocess.run(['ionice', '-c3', '-p', str(os.getpid())], check=False)   # idle I/O class, inherited too
    if not args:
        chainlock.admit(opt.no_cache, opt.wait_idle, 'check-gpu-chain')       # one heavy run at a time; --no-cache only on an idle host
    cache = chaincache.Cache(not opt.no_cache)
    if opt.clear_cache:
        cache.clear()
    began = time.monotonic()
    with tempfile.TemporaryDirectory() as t:
        work = Path(t); inc = work / 'inc'; headers(inc); gen = work / 'gen'; gen.mkdir()
        smmu, adreno = cg.SMMU4K, cg.ADRENO
        # Paths inside the scratch directory are given relative, and the debug info records no directory: the bytes do not depend on where it is.
        flags = [*SAN, *POOL, '-ffile-compilation-dir=.']
        # The repository's own files are copied in and named relatively, so identical sources in any checkout or folder share their entries.
        kit = work / 'kit'; kit.mkdir()
        for p in [*KIT.glob('*.h'), *KIT.glob('*.c')]:
            shutil.copyfile(p, kit / p.name)
        incs = [str(x) for x in ('-I', adreno, '-I', smmu, '-I', cg.SOC, '-I', cg.GEN, '-I', cg.HFI, '-I', cg.PM4)]
        fence = lambda s: re.sub(r'__asm__ volatile\("d[ms]b [a-z]*" ?::: ?"memory"\)', '__atomic_thread_fence(__ATOMIC_SEQ_CST)', s)
        # objects that no mutant changes
        objs = []

        def obj(compiler, src, *extra):
            o = f'{Path(src).stem}.o'
            _, key = cache.object(compiler, str(src), [*extra, *flags, '-I', 'inc', *incs, '-I', 'kit'], work, work / o)
            objs.append((f'../{o}', key))
        for n in ('ArmSmmu4K', 'ArmSmmu4KContext', 'ArmSmmu4KProgram', 'ArmSmmu4KLive', 'ArmSmmu4KStreams', 'ArmSmmu4KAudit'):
            obj('clang', smmu / f'{n}.c', '-std=c11')
        obj('clang', cg.PM4 / 'AdrenoPM4.c', '-std=c11')
        hfi = (cg.HFI / 'AdrenoHfi.c').read_text().replace('#if !defined(__aarch64__) || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__', '#if 0')
        (gen / 'AdrenoHfiHost.c').write_text(fence(hfi))
        for src in ('gen/AdrenoHfiHost.c', 'kit/ShengGmuVotes.c', cg.SOC / 'ShengGmuCommandDb.c', cg.HFI / 'AdrenoHfiVotes.c',
                    cg.HFI / 'AdrenoHfiStartup.c', cg.SOC / 'ShengGmu.c', cg.HFI / 'AdrenoFirmware.c'):
            obj('clang', src, '-std=c11')
        for n in ('NativeAdrenoMemory', 'NativeAdrenoSha256', 'NativeAdrenoSmmuMemory', 'NativeAdrenoVm', 'NativeAdrenoGmuMemory', 'NativeAdrenoSmmuContext',
                  'NativeAdrenoGmuContext', 'NativeAdrenoGpuContext', 'NativeAdrenoRing', 'NativeAdrenoCpInit', 'NativeAdrenoPwrup',
                  'NativeAdrenoSubmit', 'NativeAdrenoTimer', 'NativeAdrenoUserClient', 'NativeAdrenoProfile'):   # G7d-2: the in-kernel client
            (gen / f'{n}.cpp').write_text(fence((adreno / f'{n}.cpp').read_text()))
            obj('clang++', f'gen/{n}.cpp', '-std=c++23', '-include', 'chain_host.h')

        def build(tag, mutant=None):   # (binary, the sha256 of its bytes)
            d = work / tag; d.mkdir()
            for p in [*KIT.glob('Amethyst*.h'), KIT / 'GpuPowerBoard.h', KIT / 'GpuPowerMode.h', KIT / 'check-gpu-db-fixture.h', KIT / 'check-gpu-chain.cpp', KIT / 'AmethystGpuCxProbe.cpp']:
                text = p.read_text()
                if p.name == 'AmethystGpuCxProbe.cpp':
                    text = fence(text)
                if mutant and mutant[1] == p.name:
                    text = must_replace(text, mutant[2], mutant[3], mutant[0])
                (d / p.name).write_text(text)
            compiled = cache.object('clang++', 'check-gpu-chain.cpp', ['-std=c++23', '-Wno-format', *flags, '-I', '.', '-I', '../inc', *incs, '-I', '../kit'], d, d / 'chain.o')
            return cache.binary('clang++', [('chain.o', compiled[1]), *objs], SAN, d, d / 'chain')

        env = {'ASAN_OPTIONS': 'detect_leaks=0', 'PATH': '/usr/bin'}

        def modes(built, pool=None, faults=None):   # every case of one build; with a pool they run in parallel, the results stay in list order
            exe, sha = built
            out, failed = [], []
            cases = [(m,) for m in MODES] + (FAULTS if faults is None else faults)

            def one(case):
                status, stdout, stderr = cache.result(exe, sha, case, env)
                return status, stdout, stderr[:8000]      # a failing case prints its whole log; the verdict lines come first
            for (m, *fault), (status, stdout, stderr) in zip(cases, pool.map(one, cases) if pool else map(one, cases)):
                if status:
                    failed.append((' '.join([m, *fault]), stderr))
                else:
                    out.append(stdout.strip())
            return out, failed

        gate = Gate(jobs)
        built = build('real')
        if args:   # check-gpu-chain.py <mode> [fault]: print that run's probe log
            r = subprocess.run([str(built[0]), *args], capture_output=True, text=True, env={'ASAN_OPTIONS': 'detect_leaks=0', 'CHAIN_LOG': '1'})
            print(r.stdout + r.stderr)   # the whole log, also when a check failed
            return

        selection = None
        if opt.tier == 'fast':   # testselect.py: the FAULT cases and mutants the changed files call for (it prints what and why)
            import testselect
            selection = testselect.select(sys.modules[__name__])
            print('\n'.join(selection.report), flush=True)
        with ThreadPoolExecutor(max_workers=jobs) as pool:
            out, failed = modes(built, pool, selection.faults if selection else None)
            print('\n'.join(out))
            if failed:
                raise SystemExit(f'FAIL check-gpu-chain: mode {failed[0][0]}\n{failed[0][1][:6000]}')
            post_checks(out) if len(out) == len(MODES) + len(FAULTS) else print(f'SKIP post-checks: the {opt.tier} tier ran {len(out)} of {len(MODES) + len(FAULTS)} cases')
            sys.stdout.flush()
            # the mutants: chain_engine.new_phase (schemata) or old_phase (one compile each); the real program's outputs are the equivalence guard's reference
            ctx = chain_engine.SimpleNamespace(work=work, cache=cache, gate=gate, jobs=jobs, pool=pool, build=build, modes=modes, flags=flags, incs=incs, fence=fence,
                                               objs=objs, env=env, faults=selection.faults if selection else None, select=selection.mutants if selection else None,
                                               plain_out=out)
            this = chain_engine.SimpleNamespace(**globals())
            uncaught, ran, stats = (chain_engine.old_phase if opt.engine == 'old' else chain_engine.new_phase)(this, ctx)
            if uncaught:
                raise SystemExit(f'FAIL check-gpu-chain: mutant not caught: {uncaught[0]}' + (f' (and {len(uncaught) - 1} more)' if len(uncaught) > 1 else ''))
    cache.evict()
    print(f'PASS check-gpu-chain: {len(MODES)} boot-arg values, {len(FAULTS) if not selection else len(selection.faults)} fault runs, {ran} mutants caught')
    print(f'TIMING check-gpu-chain: -j {jobs}{f" then {gate.limit}" if gate.limit < jobs else ""}, {time.monotonic() - began:.0f} s, peak RAM {gate.peak / 1e9:.1f} GB, '
          f'directory {cache.size() / 1e6:.0f} MB')
    print(f'TIMING check-gpu-chain: mutants: engine {opt.engine}, tier {opt.tier}, {stats["seconds"]:.0f} s' +
          (f' (schema {stats["schema_s"]:.0f} s, equivalence guard {stats["guard_s"]:.0f} s)' if 'schema_s' in stats else ''))
    print(f'TIMING check-gpu-chain: {cache.summary()}')
    if opt.tier == 'full':   # the gate's stamp (chaingate.py): only a full tier, written after a PASS
        th = chaingate.treehash(cg.ADRENO)
        f = chaingate.write_stamp(th, 'PASS', cache='on' if cache.enabled else 'off', engine=opt.engine, jobs=jobs, seconds=round(time.monotonic() - began),
                                  modes=len(MODES), fault_runs=len(FAULTS), mutants=ran, mutant_stats={k: v for k, v in stats.items() if k != 'killers'},
                                  killer_cases=stats.get('killers', {}), adreno=Path(cg.ADRENO).name)
        print(f'STAMP check-gpu-chain: {f}')


main()
