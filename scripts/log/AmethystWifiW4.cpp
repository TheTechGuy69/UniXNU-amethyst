// SPDX-License-Identifier: BSD-2-Clause-Patent
// W4 (PLAN-wifi.md sections 40-42, owner decisions W4-1..6): with amethyst-wifi=7, once W3's self-test scan is done on the module thread
// (AmethystWifiW3.cpp), this file
//  - registers WifiNet's classes late (its static initializer, staged out of __mod_init_func by build-touch.py, inside an OSMetaClass
//    window, as AmethystGpuMetal.cpp does for the accelerator) and starts en0 with the address the image's device tree carries
//    (/chosen mac-address-wifi0: derived at build time from the chip ID, W4-3; never printed, only its hash);
//  - registers the module's control socket org.unixnu.wifi.control (asteroids' AsteroidsWifi.cpp, BSD-2-Clause-Patent: root only, one
//    client at a time; message bodies are never logged: they carry the network key on a join);
//  - publishes a service named AppleBCMWLANCoreFirmwareLoader, the IOKit match of launchd's existing com.apple.wifiFirmwareLoader job
//    (root, restarted when it crashes), whose program /usr/libexec/wifiFirmwareLoader is the supplicant from the add-on's wifi-bin
//    (amethyst-wifi-w4.patch: the overlay, and the launch-constraint pass for its pinned CDHash only).
// It also gives WifiNet its board hooks: the log (MAC-shaped text hashed), the worker's wake-up, no files (the join test is compiled out).
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IORegistryEntry.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/OSKextLib.h>
#include <sys/kern_control.h>
#include <sys/kpi_mbuf.h>
#include <sys/errno.h>
#include <net/kpi_interface.h>
#include <stdarg.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include "nw_abi.h"
#include "nw_control_endpoint.h"
#include "AmethystWifiW3.h"
#include "AmethystWifiW4.h"

extern kmod_info_t g_kernel_kmod_info;
extern "C" void amethyst_wifinet_static_init(void) __asm__("__GLOBAL__sub_I_WifiNet.cpp");
extern "C" void sheng_wifi_net_start(const uint8_t mac[6]);
extern "C" unsigned sheng_wifi_request_counts(char *out, unsigned size);
extern "C" void amethyst_wifi_w3_wake(void);   // AmethystWifiW3.cpp: the module thread's wake-up

namespace {
void logf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void logf(const char *fmt, ...) {
    char line[224]; va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    aw3_redact(line);
    IOLog("AMETHYST WIFI: w4 %s\n", line);
}

// ---- the control socket (asteroids' controlStart and its callbacks)
struct ControlClient {uint64_t session; uint32_t unit;};
kern_ctl_ref gControlRef;
IOLock *gControlLock;
ControlClient *gControlClient;
volatile uint32_t gControlOpens, gControlCloses;
errno_t controlError(int status) {
    switch (status) {
        case NW_CONTROL_OK: return 0;
        case NW_CONTROL_INVALID: return EINVAL;
        case NW_CONTROL_BUSY: return EWOULDBLOCK;
        case NW_CONTROL_NOT_READY: return ENXIO;
        case NW_CONTROL_AUTH_FAILED: return EACCES;
        case NW_CONTROL_TIMED_OUT: return ETIMEDOUT;
        case NW_CONTROL_UNSUPPORTED: return EOPNOTSUPP;
        case NW_CONTROL_NO_MEMORY: return ENOBUFS;
        case NW_CONTROL_NOT_FOUND: return ENOENT;
        case NW_CONTROL_STALE: return ESTALE;
        default: return EIO;
    }
}
errno_t controlConnect(kern_ctl_ref, sockaddr_ctl *address, void **information) {
    auto *owner = static_cast<ControlClient *>(IOMalloc(sizeof(ControlClient)));
    if (!owner) return ENOMEM;
    const int status = nw_wifi_control_attach(&owner->session);
    if (status) {IOFree(owner, sizeof(*owner)); logf("control: a client was refused (%d)", status); return controlError(status);}
    owner->unit = address->sc_unit;
    IOLockLock(gControlLock); gControlClient = owner; IOLockUnlock(gControlLock);
    const uint32_t opens = __atomic_add_fetch(&gControlOpens, 1u, __ATOMIC_ACQ_REL);
    if (opens <= 8) logf("control: the supplicant connected (connection %u)", opens);
    *information = owner;
    amethyst_wifi_w3_wake();
    return 0;
}
errno_t controlDisconnect(kern_ctl_ref, uint32_t, void *information) {
    if (!information) return 0;   // XNU calls disconnect after a failed connect, with no client context
    auto *owner = static_cast<ControlClient *>(information);
    nw_wifi_control_detach(owner->session);
    IOLockLock(gControlLock); if (gControlClient == owner) gControlClient = nullptr; IOLockUnlock(gControlLock);
    IOFree(owner, sizeof(*owner));
    const uint32_t closes = __atomic_add_fetch(&gControlCloses, 1u, __ATOMIC_ACQ_REL);
    if (closes <= 8) logf("control: the supplicant disconnected (%u)", closes);
    return 0;
}
int controlReadMbuf(void *source, void *destination, size_t length) {return mbuf_copydata(static_cast<mbuf_t>(source), 0, length, destination);}
errno_t controlReceive(kern_ctl_ref, uint32_t, void *information, mbuf_t packet, int) {
    auto *owner = static_cast<ControlClient *>(information);
    const int status = nw_wifi_control_receive(owner->session, mbuf_pkthdr_len(packet), controlReadMbuf, packet);
    mbuf_freem(packet);
    amethyst_wifi_w3_wake();
    return controlError(status);
}
void controlReceived(kern_ctl_ref, uint32_t, void *information, int) {nw_wifi_control_writable(static_cast<ControlClient *>(information)->session);}
errno_t controlGetOption(kern_ctl_ref, uint32_t, void *information, int option, void *bytes, size_t *length) {
    if (option != NW_CONTROL_GET_SESSION) return ENOPROTOOPT;
    if (!length) return EINVAL;
    if (!bytes || *length < sizeof(uint64_t)) {*length = sizeof(uint64_t); return EMSGSIZE;}
    const uint64_t session = static_cast<ControlClient *>(information)->session;
    memcpy(bytes, &session, sizeof(session));
    *length = sizeof(session);
    return 0;
}
int controlSend(void *, uint64_t session, const void *bytes, size_t length) {
    if (!gControlLock) return NW_CONTROL_SEND_CLOSED;
    IOLockLock(gControlLock);
    const bool active = gControlClient && gControlClient->session == session;
    const uint32_t unit = active ? gControlClient->unit : 0;
    IOLockUnlock(gControlLock);
    if (!active) return NW_CONTROL_SEND_CLOSED;
    const errno_t result = ctl_enqueuedata(gControlRef, unit, const_cast<void *>(bytes), length, CTL_DATA_EOR);   // no lock held
    if (!result) return NW_CONTROL_SEND_OK;
    if (result == ENOBUFS || result == EWOULDBLOCK) return NW_CONTROL_SEND_AGAIN;
    return NW_CONTROL_SEND_CLOSED;
}
void controlWake(void *) {amethyst_wifi_w3_wake();}
const struct nw_control_transport kTransport = {nullptr, controlSend, controlWake};

IOService *gLaunch;
}  // namespace

// ---- WifiNet's board hooks
extern "C" void native_wifi_logf(int level, const char *fmt, ...) {
    if (level >= 7) return;
    char line[192]; va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    aw3_redact(line);
    IOLog("AMETHYST WIFI: w4 n%d %s\n", level, line);
}
extern "C" int sheng_wifi_file(const char *, const uint8_t **, size_t *) {return -1;}   // no files: the join test is compiled out
extern "C" void sheng_wifi_wake(void) {amethyst_wifi_w3_wake();}
extern "C" int boot_kthread_report(const char *, char *out, unsigned size) {if (size) out[0] = 0; return 1;}   // asteroids diagnostics: absent
extern "C" unsigned boot_cpu_kick(char *out, unsigned size) {if (size) out[0] = 0; return 0;}

// The real transport, installed by the module thread before the module starts (cfg80211's start binds to it).
extern "C++" const struct nw_control_transport *amethyst_wifi_w4_transport(void) {
    if (!gControlLock) gControlLock = IOLockAlloc();
    return gControlLock ? &kTransport : nullptr;
}

// The address from the image's device tree; 0 = ok.
extern "C++" int amethyst_wifi_w4_mac(uint8_t m[6]) {
    IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
    OSData *d = chosen ? OSDynamicCast(OSData, chosen->getProperty("mac-address-wifi0")) : nullptr;
    const bool ok = d && aw4_mac_ok(static_cast<const uint8_t *>(d->getBytesNoCopy()), d->getLength());
    if (ok) memcpy(m, d->getBytesNoCopy(), 6);
    IORegistryEntry *wlan = IORegistryEntry::fromPath("/arm-io/wlan", gIODTPlane);
    OSData *w = wlan ? OSDynamicCast(OSData, wlan->getProperty("local-mac-address")) : nullptr;
    const bool same = ok && w && w->getLength() == 6 && !memcmp(w->getBytesNoCopy(), m, 6);
    logf("address: /chosen mac-address-wifi0 %s, /arm-io/wlan %s%s, h=%08x", ok ? "present (locally administered unicast)" : "ABSENT or not valid",
         wlan ? "present" : "ABSENT", same ? " (same address)" : " (address differs or missing)", ok ? aw3_hash(m, 6) : 0u);
    if (chosen) chosen->release();
    if (wlan) wlan->release();
    return ok && same ? 0 : AW4_E_MAC;
}

// en0, the control socket and the launch service, in that order; each step's code in p (0 ok).
extern "C++" void amethyst_wifi_w4_start(struct Aw4Progress *p, const uint8_t mac[6], uint64_t now) {
    // WifiNet's classes in their own OSMetaClass window (its static initializer was staged out of __mod_init_func)
    void *window = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!window) {p->net_rc = AW4_E_CLASSES; logf("classes: no OSMetaClass window"); return;}
    amethyst_wifinet_static_init();
    const OSReturn classes = OSMetaClass::postModLoad(window);
    logf("classes: WifiNet's registered (postModLoad %d)", classes);
    if (classes) {p->net_rc = AW4_E_CLASSES; return;}
    sheng_wifi_net_start(mac);
    ifnet_t en0 = nullptr;
    const errno_t found = ifnet_find_by_name("en0", &en0);
    logf("en0 %s (%d)", en0 ? "attached" : "NOT attached", found);
    if (en0) ifnet_release(en0); else {p->net_rc = AW4_E_EN0; return;}
    // the control socket: privileged (root), extended registration, sizes as asteroids
    kern_ctl_reg registration{};
    strlcpy(registration.ctl_name, AW4_CONTROL_NAME, sizeof(registration.ctl_name));
    registration.ctl_flags = CTL_FLAG_PRIVILEGED | CTL_FLAG_REG_EXTENDED;
    registration.ctl_sendsize = 256 * 1024; registration.ctl_recvsize = 512 * 1024;
    registration.ctl_connect = controlConnect; registration.ctl_disconnect = controlDisconnect;
    registration.ctl_send = controlReceive; registration.ctl_getopt = controlGetOption; registration.ctl_rcvd = controlReceived;
    const errno_t registered = gControlLock ? ctl_register(&registration, &gControlRef) : ENOMEM;
    logf("control socket %s registered: %d (root only, one client)", AW4_CONTROL_NAME, registered);
    if (registered) {p->control_rc = AW4_E_CONTROL; return;}
    // the launch service: launchd's com.apple.wifiFirmwareLoader job matches this name and starts the supplicant
    IOService *platform = IOService::getPlatform();
    gLaunch = OSTypeAlloc(IOService);
    bool published = false;
    if (gLaunch && platform && gLaunch->init()) {
        gLaunch->setName(AW4_LAUNCH_NAME);
        gLaunch->setProperty("IOName", AW4_LAUNCH_NAME);
        if (gLaunch->attach(platform)) {
            if (gLaunch->start(platform)) {gLaunch->registerService(); published = true;}
            else gLaunch->detach(platform);
        }
    }
    logf("launch service %s %s: launchd's com.apple.wifiFirmwareLoader job starts /usr/libexec/wifiFirmwareLoader (the supplicant)",
         AW4_LAUNCH_NAME, published ? "published" : "NOT published");
    if (!published) {p->launch_rc = AW4_E_LAUNCH; return;}
    p->launch_at = now ? now : 1;
}

// One round on the module thread: the supplicant's connection, the station's state, and every 60 s the request counts.
extern "C++" void amethyst_wifi_w4_round(struct Aw4Progress *p, uint64_t now, uint64_t *nextRow) {
    if (!p->client_at && __atomic_load_n(&gControlOpens, __ATOMIC_ACQUIRE)) {p->client_at = now ? now : 1; logf("supplicant connected %llu ms after the launch service", now - p->launch_at);}
    struct nw_wifi_status st; nw_wifi_status_get(&st);
    static unsigned last = 0xffffffffu;
    if (st.state != last) {
        if (last != 0xffffffffu && last < 3u && st.state >= 3u && st.state < AW4_STA_UP) {
            aw4_join(p, now);
            logf("join %u: ssid len=%u h=%08x, state %u", p->joins, st.ssid_len, aw3_hash(st.ssid, st.ssid_len < 32 ? st.ssid_len : 32), st.state);
        }
        const unsigned ups = p->ups, drops = p->drops;
        aw4_link(p, st.state, now);
        if (p->ups != ups) logf("connected: ssid len=%u h=%08x bssid h=%08x %u MHz %d dBm (hold %u s starts)", st.ssid_len,
                                aw3_hash(st.ssid, st.ssid_len < 32 ? st.ssid_len : 32), aw3_hash(st.bssid, 6), st.freq_mhz, st.signal_dbm, AW4_HOLD_MS / 1000);
        if (p->drops != drops) logf("link lost after connected (drop %u, state %u)", p->drops, st.state);
        logf("station state %u -> %u (result %d)", last == 0xffffffffu ? 0u : last, st.state, st.result);
        last = st.state;
    }
    if (now >= *nextRow) {
        *nextRow = now + 60000;
        char counts[160]; const unsigned types = sheng_wifi_request_counts(counts, sizeof counts);
        logf("row: state %u opens %u closes %u joins %u ups %u drops %u; Apple80211 request types %u: %s", st.state, gControlOpens, gControlCloses,
             p->joins, p->ups, p->drops, types, types ? counts : "none");
    }
}
