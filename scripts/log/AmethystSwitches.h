// SPDX-License-Identifier: BSD-2-Clause-Patent
// Boot 1 (PLAN-min-boots.md): one bit of amethyst-webkit-lc per change, after the bits up to 4194304 that earlier images use. A bit that is not
// set = the old behaviour, so the same image without them is the control. gr2's six together add 528482304,
// gr2b's two 1610612736 more (1832951 + all = 2140927991), gr2c's one 2147483648 (4288411639: all 32 bits are taken, a further switch needs
// an argument of its own; PE_parse_boot_argn reads 64 bits and keeps the low 32, so every reader gets the same bits). The display driver has its own copy
// of the three display bits (NativeLegacyRequest.h: it is built without this folder); check-boot1.py compares them.
// kb13 is bit 32 (4294967296, NATIVE_LEGACY_BIT_EVICT, display driver only): a 64-bit read sees it, all the others stay as they are. 6435895287 =
// 2140927991 + kb13, 8583378935 = 4288411639 + kb13: still 10 digits, so the command line does not grow. Bit 33 would need an eleventh.
#ifndef AMETHYST_SWITCHES_H
#define AMETHYST_SWITCHES_H
#define AMS_F0 8388608u          // the display never takes a frame twice while the GPU still copies it
#define AMS_816 16777216u        // the -816 rule waits for the first finished frame
#define AMS_KILLED 33554432u     // a job killed by the hang recovery counts as ended
#define AMS_CAPTURE 67108864u    // gr2: the capture at a hang and the healthy sample (register reads; writes only to the two selectors)
#define AMS_RETIRE 134217728u    // a refused frame retirement lets the queue go on
#define AMS_SHADOW 268435456u    // gr2: the new hang rule beside the old one, log only
#define AMS_TILE8 536870912u     // gr2b: Turnip is told the GPU's real memory layout, 8 channels (off: 4, as until gr2)
#define AMS_PRESENT 1073741824u  // gr2b: a frame late behind another app's hang does not count; the presenter tries again after a calm time
#define AMS_RESET 2147483648u    // gr2c: the context reset before every GPU job, not only when another app's job comes
#define AMS_TREE (1ull << 36)    // gr2f: the driver's mappings as a tree, one entry per buffer (off: one array entry per 4 KiB page). Read with 64 bits, not in AMS_ALL
#define AMS_FAULT (1ull << 37)   // gr2f-log: the record of a GPU memory fault before the service closes, and -804 before the presenter's codes. Log and screen only. 64 bits, not in AMS_ALL
#define AMS_NATIVE (1ull << 38)  // g9a: backboardd and SpringBoard are told NativeMetal, the others get no GPU, automatic way back to Turnip (NativeAdrenoPluginChoice.h). 64 bits, not in AMS_ALL
// bit 39 is kept for mem1 (PLAN-min-boots.md 26)
#define AMS_SHADERS (1ull << 40) // g9a: the shaders NativeMetal compiles on the phone are logged (AmethystGpuShaderLog.h). Log only. 64 bits, not in AMS_ALL
#define AMS_LONGWAIT (1ull << 41) // g9a-nm-fix-1: a GPU wait lasts as long as its caller asked, not 50 ms (AmethystGpuLongWait.h). 64 bits, not in AMS_ALL
#define AMS_HOLD (1ull << 42)     // g9a-nm-fix-1: the flicker lock: a presenter that goes off leaves one still picture (NativeLegacyDisplay.cpp; needs bits 38 and 32). 64 bits, not in AMS_ALL
#define AMS_PICTURE_SHIFT 43      // g9a-nm-fix-2: bits 43 to 47, video colours in NativeMetal (AmethystGpuPicture.h): rows, fix A, fix B, proof C, C's numbers for 16 to 235. 64 bits, not in AMS_ALL
// bit 48 is kept for fix D, video in one texture (PLAN-gpu-G9.md 22.1)
#define AMS_MAKER (1ull << 49)    // g9a-nm-fix-2: which process made the pictures that backboardd shows (patches/xnu/amethyst-surface-maker.patch, AmethystSurfaceMaker.h). Log only. 64 bits, not in AMS_ALL
#define AMS_ALL (AMS_F0 | AMS_816 | AMS_KILLED | AMS_CAPTURE | AMS_RETIRE | AMS_SHADOW | AMS_TILE8 | AMS_PRESENT | AMS_RESET)
#endif
