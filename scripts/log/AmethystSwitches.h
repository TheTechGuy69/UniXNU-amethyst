// SPDX-License-Identifier: BSD-2-Clause-Patent
// Boot 1 (PLAN-min-boots.md): one bit of amethyst-webkit-lc per change, after the bits up to 4194304 that earlier images use. A bit that is not
// set = the old behaviour, so the same image without them is the control. gr2's six together add 528482304,
// gr2b's two 1610612736 more (1832951 + all = 2140927991, still a positive 32-bit number). The display driver has its own copy
// of the three display bits (NativeLegacyRequest.h: it is built without this folder); check-boot1.py compares them.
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
#define AMS_ALL (AMS_F0 | AMS_816 | AMS_KILLED | AMS_CAPTURE | AMS_RETIRE | AMS_SHADOW | AMS_TILE8 | AMS_PRESENT)
#endif
