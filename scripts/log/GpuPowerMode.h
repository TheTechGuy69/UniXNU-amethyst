// SPDX-License-Identifier: BSD-2-Clause-Patent
// G0 (2026-11-20): the sheng-gpu-power decision, kept free of kernel and NativeAdreno headers so the host can test it
// (check-gpu-mode.c). A missing arg means 0 = GPU untouched (asteroids' file defaulted to mode 19, and
// AmethystDisplayProbe.cpp calls sheng_gpu_power_probe() unconditionally). Values above max are refused.
#ifndef GPU_POWER_MODE_H
#define GPU_POWER_MODE_H
enum { GPB_MODE_OFF = 0, GPB_MODE_RUN = 1, GPB_MODE_REFUSED = 2 };
// present: PE_parse_boot_argn's result; value: the parsed number (ignored when !present). *mode is set to the mode to run, or 0.
static inline int gpb_boot_mode(int present, unsigned value, unsigned max, unsigned *mode) {
    *mode = 0;
    if (!present || value == 0) return GPB_MODE_OFF;
    if (value > max) return GPB_MODE_REFUSED;
    *mode = value;
    return GPB_MODE_RUN;
}
#endif
