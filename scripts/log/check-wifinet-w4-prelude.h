// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host stand-ins for the kernel types and calls the request-table slice of WifiNet.cpp uses (check-wifinet-w4.cpp): just enough to compile
// the Apple80211 request handling unchanged and run it against a fake module. The receive path is compiled but never driven here.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <assert.h>

typedef int errno_t;
typedef struct host_ifnet *ifnet_t;
typedef struct host_mbuf *mbuf_t;
typedef struct host_ifaddr *ifaddr_t;
typedef struct host_lck_grp lck_grp_t;
typedef struct host_lck_mtx lck_mtx_t;
typedef struct host_thread_call *thread_call_t;
typedef void *thread_call_param_t;
typedef uint64_t user_addr_t;
typedef int wait_result_t;
typedef uint32_t protocol_family_t;
#define APPLE_KEXT_OVERRIDE override
#define kMillisecondScale 1000000u
#define KEV_VENDOR_APPLE 1
#define KEV_NETWORK_CLASS 1
#define KEV_DL_SUBCLASS 2
#define KEV_DL_LINK_OFF 12
#define KEV_DL_LINK_ON 13
#define IFNET_FAMILY_ETHERNET 2
#define IFF_RUNNING 0x40
#define IFM_IEEE80211 0x80
#define IFM_AUTO 0
#define IFM_AVALID 0x1
#define IFM_ACTIVE 0x2
#define SIOCGIFMEDIA 0xc02c6938UL
#define SIOCSIFFLAGS 0x80206910UL
#define SIOCSIFMTU 0x80206934UL
#define SIOCADDMULTI 0x80206931UL
#define SIOCDELMULTI 0x80206932UL
#define SIOCSIFADDR 0x8020690cUL
#define SIOCSIFMEDIA 0xc0206937UL
#define AF_INET 2
#define MBUF_DONTWAIT 1
#define MBUF_TYPE_DATA 1
#define MBUF_WAITOK 0

struct kev_d_vectors { uint32_t data_length; void *data_ptr; };
struct kev_msg { uint32_t vendor_code, kev_class, kev_subclass, event_code; struct kev_d_vectors dv[5]; };
struct net_event_data { uint32_t if_family, if_unit; char if_name[16]; };
struct ifmediareq { char ifm_name[16]; int ifm_current, ifm_mask, ifm_status, ifm_active, ifm_count; int *ifm_ulist; };
struct in_addr { uint32_t s_addr; };
struct sockaddr { uint8_t sa_len, sa_family; char sa_data[14]; };
struct sockaddr_in { uint8_t sin_len, sin_family; uint16_t sin_port; struct in_addr sin_addr; char sin_zero[8]; };
struct ifnet_stat_increment_param { uint32_t packets_in, bytes_in, errors_in, packets_out, bytes_out, errors_out, collisions, dropped; };
struct ifnet_stats_param { uint64_t packets_in, bytes_in, multicasts_in, errors_in, packets_out, bytes_out, multicasts_out, errors_out, collisions, dropped, no_protocol; };

// copyin/copyout: the harness passes user buffers as host pointers
static inline int copyin(user_addr_t from, void *to, size_t n) {memcpy(to, reinterpret_cast<const void *>(from), n); return 0;}
static inline int copyout(const void *from, user_addr_t to, size_t n) {memcpy(reinterpret_cast<void *>(to), from, n); return 0;}
static inline void *IOMallocData(size_t n) {return malloc(n);}
static inline void IOFreeData(void *p, size_t) {free(p);}
static inline void IOSleep(unsigned) {}
static inline uint64_t mach_absolute_time(void) {return 0;}
static inline void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) {*ns = t;}
static inline void clock_interval_to_deadline(uint32_t, uint32_t, uint64_t *at) {*at = 0;}
thread_call_t thread_call_allocate(void (*)(thread_call_param_t, thread_call_param_t), thread_call_param_t);
bool thread_call_enter_delayed(thread_call_t, uint64_t);
// the receive and traffic paths (compiled, not driven): any call is a harness failure
[[noreturn]] void host_unreachable(const char *what);
#define HOST_NEVER(ret, name, ...) static inline ret name(__VA_ARGS__) {host_unreachable(#name);}
HOST_NEVER(errno_t, mbuf_allocpacket, int, size_t, unsigned int *, mbuf_t *)
HOST_NEVER(errno_t, mbuf_allocpacket_list, unsigned int, int, size_t, unsigned int *, mbuf_t *)
HOST_NEVER(void *, mbuf_data, mbuf_t)
HOST_NEVER(void *, mbuf_datastart, mbuf_t)
HOST_NEVER(errno_t, mbuf_setdata, mbuf_t, void *, size_t)
HOST_NEVER(size_t, mbuf_len, mbuf_t)
HOST_NEVER(size_t, mbuf_maxlen, mbuf_t)
HOST_NEVER(void, mbuf_setlen, mbuf_t, size_t)
HOST_NEVER(size_t, mbuf_pkthdr_len, mbuf_t)
HOST_NEVER(void, mbuf_pkthdr_setlen, mbuf_t, size_t)
HOST_NEVER(errno_t, mbuf_pkthdr_setrcvif, mbuf_t, ifnet_t)
HOST_NEVER(void, mbuf_pkthdr_setheader, mbuf_t, void *)
HOST_NEVER(mbuf_t, mbuf_next, mbuf_t)
HOST_NEVER(mbuf_t, mbuf_nextpkt, mbuf_t)
HOST_NEVER(void, mbuf_setnextpkt, mbuf_t, mbuf_t)
HOST_NEVER(size_t, mbuf_leadingspace, mbuf_t)
HOST_NEVER(void, mbuf_adj, mbuf_t, int)
HOST_NEVER(errno_t, mbuf_copydata, mbuf_t, size_t, size_t, void *)
HOST_NEVER(void, mbuf_freem, mbuf_t)
HOST_NEVER(errno_t, ifnet_input, ifnet_t, mbuf_t, const struct ifnet_stat_increment_param *)
#ifndef DLT_EN10MB
#define DLT_EN10MB 1
#endif
HOST_NEVER(void, bpf_tap_in, ifnet_t, uint32_t, mbuf_t, void *, size_t)
HOST_NEVER(void, bpf_tap_out, ifnet_t, uint32_t, mbuf_t, void *, size_t)
HOST_NEVER(errno_t, ifnet_stat_increment_out, ifnet_t, uint32_t, uint32_t, uint32_t)
// ifnet_set_flags is called by post_link: recorded
errno_t ifnet_set_flags(ifnet_t, uint16_t, uint16_t);

#include "nw_abi.h"
#include "nw_control_endpoint.h"
