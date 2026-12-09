// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8a (PLAN-gpu-G8.md 3.2): who may reach the GPU hand-off. The hand-off-only open (type 0x4148) and the hand-off calls (accelerator methods
// 0x7000-0x7003 -> native_gop_handoff_call) are for the display-grant process only: backboardd, exact name (proc_selfname, 16 characters).
// Every other opener keeps its G7f-2 behaviour for every other type, and is refused (counted) for these. Pure C: Test/check-gop-swap.c.
#ifndef NATIVE_GOP_GATE_H
#define NATIVE_GOP_GATE_H
#include <stdint.h>
#include <string.h>
#define NGG_HANDOFF_OPEN_TYPE 0x4148u
#define NGG_GRANT_PROCESS "backboardd"
static inline int ngg_is_grant(const char *name) {return name && !strncmp(name, NGG_GRANT_PROCESS, 17) && name[sizeof NGG_GRANT_PROCESS - 1] == 0;}
// 1: this open type may be forwarded for this opener (other types: unchanged, 1).
static inline int ngg_open_allowed(const char *name, uint32_t type) {return type != NGG_HANDOFF_OPEN_TYPE || ngg_is_grant(name);}
// 1: this caller may make hand-off calls (ops 0..3 of native_gop_handoff_call).
static inline int ngg_call_allowed(const char *name) {return ngg_is_grant(name);}
#endif
