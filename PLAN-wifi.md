# PLAN-wifi: WCN6750 Wi-Fi on amethyst (iPadOS 17.7.11, xnu-10063.141.1). PLAN ONLY, nothing built (2026-12-02; owner decisions and W0 code plan 2026-12-03, sections 9-12; REWRITTEN 2026-12-03 around the working asteroids Wi-Fi path, sections 0, 5, 13-18)

This is a host-only study. No phone commands were run and no image was built. No vendor firmware is on this host or in git.

**What changed on 2026-12-03 (rewrite):** filipnavara/UniXNU-asteroids (Nothing Phone 3a, SM7635, the same WCN6750/WPSS) has Wi-Fi working: boot wifi91 (2026-11-13) joined WPA2 from Settings and loaded web pages. W0-W5 now port that path instead of building our own WLFW handshake with HakiOS as a reference. Sections 1 (HakiOS) and 6 are kept as history. Sections 9-12 (owner decisions, W0 code plan, owner commands) still hold, except where section 17 asks to change them.

Subagents:
- **2026-12-02:** 3 Sonnet agents (A HakiOS, B DTB, C XNU API), read-only.
- **2026-12-03 rewrite:** 1 Sonnet agent, read-only, in its own worktree (`.scratch/wifi2/wt-agent`). It covered the licence and provenance of each asteroids Wi-Fi file, the OS dependence (17 vs 27), the boot args, the userland interface and the bring-up timeline.
- I did the board comparison myself (asteroids code against amethyst's overlay, the UEFI map and Xiaomi's Volcano DT), and I read the key asteroids files myself.

Read-only source pins (all in `~/unixnu/.scratch/`, outside every repo):

| Source | Pin | Local path |
|---|---|---|
| **asteroids Wi-Fi (new base)** | **filipnavara/UniXNU-asteroids 73838fd (2026-12-02); wifi91 evidence at c6feecc (2026-11-13)** | `wifi2/fn-asteroids` (agent copy `wifi2/wt-agent`) |
| Ath12kWifi (upstream of drivers/Ath11kWifi) | UniXNU/Ath12kWifi 61c3fac (Ath11kWifi forked at 5f7f5a8) | `wifi-src/Ath12kWifi`, `wifi2/agent-clones/Ath12kWifi` |
| **Xiaomi Volcano DT** | **MiCode/kernel_devicetree 4a44b8da (`qcom/volcano.dtsi`, `volcano-pmic-overlay.dtsi`, `volcano-reserved-memory.dtsi`)** | `wifi2/micode-dt` (blobless, no checkout) |
| HakiOS (reference only) | oosexgang/hakios-xnu-kernel d07af09 (2026-12-01) | `wifi-src/hakios-xnu-kernel` |
| Downstream DT (Nothing) | NullDebris android_kernel_nothing_sm7635-devicetrees d02a4c84 | `wifi-wt/b-dtb/.scratch-b/nothing-dt` |
| Mainline Linux | 693c2e04 (milos.dtsi, ath11k) | `wifi-wt/b-dtb/.scratch-b/linux` |
| xnu-12377 | xnu-12377.121.6, sparse | `wifi-wt/c-api/.scratch-c/x12377` |
| asteroids (older, Qcom stack) | rootstockos/UniXNU-asteroids bbf26b0 | `asteroids-src` |

## 0. Summary (rewritten 2026-12-03)

1. **New base: the asteroids Wi-Fi path, ported whole.** It works on hardware with the same SoC, radio and WPSS firmware layout. The stack:
   - `WpssProbe.cpp`: PAS id 6, SMP2P, GLINK, QRTR;
   - `AsteroidsWifi.cpp`: the board glue (supplies, sleep clock, SMMU, DMA window, interrupts);
   - `drivers/Ath11kWifi`: Linux ath11k, mac80211 and cfg80211 on a LinuxKPI-style runtime;
   - sheng's `WifiNet.cpp`: en0 and the Apple80211 ioctls;
   - wpa_supplicant 2.12 with a `-Dsheng` backend;
   - a `/arm-io/wlan` node, and the MAC in `/chosen/mac-address-wifi0` and `/arm-io/wlan local-mac-address`.

   That is about 2,700 lines of board code plus the 271-file driver.
2. **The board is the same where it matters (section 14).** Xiaomi's Volcano tree has the same values as asteroids for:
   - the WPSS node (PAS, SPI 579, SMP2P, GLINK, IPCRTR intents);
   - the carveouts (wpss 0x9bb00000, MSA 0xa6400000, mpss 0x8ac00000);
   - the icnss2 supplies (S1B, S2B, S3B, and S1J = pm3001a switched by **PMR735B GPIO1**);
   - the **32 kHz sleep clock on PMK8550 GPIO5 func1**;
   - the SMMU SIDs 0x1400/1, the MSI doorbell and SPIs 0x300-0x31f.

   Two facts are still unconfirmed for amethyst: WL_EN = TLMM 44 (it is only on Nothing's BT node), and the bootloader's state for the WLAN SMR and the PMIC GPIOs. W0 reads all of them.
3. **It has only ever run on iOS/iPadOS 27, never on our 17.7.11 (section 13.2).** Most of the kernel side is OS-neutral C/C++ on old KPIs. Four things are 27-only and must be redone for 21H461:
   - WifiNet's ASSOCIATE parser accepts only 592/656 bytes, and 21H461 sends **856**;
   - the other 27 struct layouts (assoc event, scan result, link event) need measuring on 17;
   - the wpa_supplicant build (`ios27` only), its launchd job and the `/usr/libexec` overlay patch (xnu-12377 only);
   - the 17 board builder never links the module.
4. **Licence (section 15): mostly permissive, with one real issue.** The board files are BSD-2-Clause-Patent (sheng and asteroids), and wpa_supplicant is BSD-3-Clause. But the driver compiles **GPL-2.0 Linux mac80211, cfg80211, QMI and crypto code** (fetched at build time, never committed) into the kernelcache. `drivers/Ath11kWifi` itself has no licence header or file, and its upstream Ath12kWifi has none either. Decision N2.
5. **New hardware writes on amethyst (section 14.3).** These go beyond the old plan:
   - two PMIC GPIOs over SPMI **write** commands (the sleep clock, S1J);
   - TLMM 44;
   - RPMh VRM votes for S1B/S2B/S3B;
   - ARC CX/MX proxy votes, AOSS QMP and SMEM allocation;
   - re-pointing the bootloader's 0x1401 stream at the shared pass-through bank;
   - 16 GIC SPIs.

   Each one needs approval (N3, N4). asteroids calls PAS shutdown when the DSP is not ready; our port removes that (decision 7).
6. **Estimate (section 5.7):** about 60-95 h of work and 9-19 boots over W0-W5, after G7f-2 passes. asteroids needed about 2.5 days and about 90 boot iterations, dead ends included. We skip their dead ends but add the iPadOS 17 userland work.

## 1. HakiOS: what it is, what was seen, licence (history: design reference only since the 2026-12-03 rewrite)

### 1.1 Shape
In-kernel BSD code (bsd/dev/board), not a kext:

| File | Lines | Role |
|---|---|---|
| `drivers/board/wifi.c` | 4229 | 16 steps: SMEM, IPCC, RPMh (read only), rails/pins (read only), mdt load, PAS, SMP2P item 616, AOSS load_state, GLINK "IPCRTR", QRTR, then ath11k |
| `drivers/board/wlfw.c` | 646 | a stand-in WLFW exchange ("TO BE THROWN AWAY") |
| `drivers/board/qmi.c` | 1119 | QMI TLV |
| `drivers/board/lx.c` | 665 | lx_os_* services |
| `drivers/board/sta.c` | 577 | station thread, rejoin |
| `drivers/board/apple80211.c` | 1006 | ioctl handler |
| `drivers/board/net.c` | 439 | en0 as an Ethernet ifnet |
| `drivers/iokit/BoardWLAN.cpp` | 188 | registry stand-ins |
| `kernel/lx/src` | about 5.5k | LinuxKPI replacement, mac80211 replacement (one network), `lx_wpa.c` in-kernel WPA2 4-way |

- **ath11k:** Linux 7.0.14 ath11k is fetched unmodified at build time and pinned by sha256 (`kernel/lx/build.sh:23-70`; BSD-3-Clause-Clear, the build refuses any non-BSD file).
- **Firmware loading:** HakiOS does its own PAS (SCM 2/1, 2/2, 2/5, 2/6; id 6, wifi.c:1027) and its own mdt load (`wpss.mdt` + `b02..b07` from its RAM disk).
- **No power or pin control:** it never switches a rail or a pin; it only reads them and relies on the bootloader.
- **SMMU:** it needs the hypervisor to allow SMMU global-register writes (on redwood it got SMR 8 and context 7).
- **Data path:** MSIs are GIC SPI 768-799, written to the doorbell as 800+v. With `wifi_irq=0` the rings are polled every 1 ms.

### 1.2 Seen on a phone vs host-only
- **Phone: redwood only** (SC7280 family; comments dated 13 Oct 2026). Seen there:
  - WPSS boot: DSP ready 50-60 ms after auth_and_reset;
  - WLFW: capabilities, regdb in 4 pieces, BDF in 10, cold-boot calibration 6.7 s, mission mode (firmware WLAN.MSL.1.0.1-01277);
  - ath11k CE rings with no SMMU fault;
  - scan: 26 channels in 4.1 s;
  - WPA2-PSK CCMP join, keys 130 ms after association;
  - DHCP in 4-6 s, DNS and HTTPS, 15 Mbit/s on one core;
  - the userland README claims 55-90 Mbit/s and Settings join, but no log of that is in the tree.
- **Not done:** WPA3/SAE, PSK-SHA256 and 802.1X are refused (apple80211.c:186-196). Open join is in the code but never seen. Darwin 26/27 Wi-Fi has not been seen working.
- **Host only:** `workbench/wifi_driver_test.c`, `apple80211_test.c`, `lx_*_test.c`, the QMI and QRTR tests.
- **Hazards the author recorded:**
  - stopping the DSP without its cooperation reset the phone, twice out of two (wifi.c:89-113);
  - an SMMU stream left valid after a crash conflicts with the next kernel (wifi.c:3363-3367).
- **Missing from the snapshot:** `tools/mk-wlfw.sh` (it generates `wlfw_ath11k.h`; without it wlfw.c compiles to a stub) and the redwood board.dts.

### 1.3 Licence
- **No SPDX header, copyright or GPL text in any Wi-Fi file.** `LICENSES/` has only MIT and APSL-2.0.
- **NOTICE.md does not name `drivers/`, `include/board` or `kernel/lx`.** By inheritance into the xnu tree they are probably APSL-2.0, but that is inference: **ambiguous between APSL-2.0 and MIT.**
- **No GPL code found.** But `qmi.c` reimplements Linux's QMI API ("not copied", unverified), and the PAS/SMP2P/SMEM/GLINK order in wifi.c "follows Linux's order" (GPL sources named at wifi.c:150-156).
- **What this means for us:**
  - Use asteroids' BSD-2-Clause-Patent Qcom stack for the SoC half.
  - For the Wi-Fi half, either get an SPDX statement from the author or use HakiOS only as a design reference.
  - ath11k itself stays fetched at build time (BSD-3-Clause-Clear), never committed.

## 2. Board map: what Wi-Fi needs, where it is on amethyst

Key to the "Where" column:
- **OVL** = `live.dtb`, the Xiaomi overlay, decompiled; line numbers are in `live.dts`.
- **DS** = downstream volcano.
- **ML** = mainline milos.
- **UEFI** = `uefi-amethyst/.../amethystPkg/Library/MemoryMapLib/MemoryMapLib.c`.

"Live?" means the value must be confirmed from your live tree (decision 1).

| Need | amethyst value | Where | Live? |
|---|---|---|---|
| WPSS remoteproc | PAS id 6 (HakiOS wifi.c:1027; Linux q6v5_pas); `qcom,volcano-wpss-pas`; firmware `qca6750/wpss.mdt`; clock xo = RPMH_CXO | DS volcano.dtsi:1243-1301; OVL has only the phandle `wpss_pas` (OVL:10493) | yes |
| WPSS Q6 registers | 0x08a00000 (ML). DS writes `reg = 0x9bb00000`, which is just the memory base (a downstream convention) | ML milos.dtsi:2155 | yes |
| WPSS memory | `wpss_mem` 0x9bb00000 + 0x1900000, no-map. Inside UEFI PIL_Reserved 0x8AC00000 + 0x14700000, outside XNU's window (above 4 GiB) | DS reserved-memory:130; ML:925; UEFI:24 | yes |
| WPSS proxy power | RPMh CX and MX (ARC cx.lvl, mx.lvl, TURBO); AOSS QMP `load_state wpss on/off` | DS:1254-1262; ML:2174-2182 | |
| WPSS interrupts | wdog SPI 579; smp2p "slave-kernel" bits fatal 0, ready 1, handover 2, stop-ack 3, shutdown-ack 7; smem-state "stop" = master-kernel bit 0. HakiOS's comment says SPI 587 on redwood | DS:1264-1280; ML:2158-2181 | |
| SMP2P (WPSS) | smem items 617 (in) / 616 (out), local pid 0, remote pid 13; IPCC client 24 signal 2 | DS:1221-1240; ML:1083-1104 | |
| SMP2P wlan entries | `wlan` in/out, `wlan_soc_wake` in/out, `wlan_ep_power_save` out. Mainline ath11k uses only `wlan` out | OVL:10432-10465 | no |
| IPCC | 0x00405000 + 0x1000, SPI 229; WPSS client 24, signals GLINK_QMP 0 / SMP2P 2; AOP client 0. asteroids already uses 0x405000 | DS:910; ML:1146; asteroids AdspProbe.cpp:3 | |
| GLINK | edge "wpss", remote pid 13, SMEM transport, items 478/479/480, channel IPCRTR | DS:1283-1301; HakiOS wifi.c:1995-2001 | |
| SMEM | 0x81D00000 + 0x200000, TCSR mutex 3 | UEFI:20; asteroids AdspProbe.cpp:15 | |
| AOSS QMP | 0x0c300000 + 0x400 | DS:1053; ML:2648; asteroids | |
| RPMh / cmd-db | apps RSC DRV2 0x17a20000, TCS at +0xd00; cmd-db 0x81c60000 (asteroids). G4 already votes RPMh for the GPU | asteroids AdspProbe.cpp:17; our GPU code | |
| apps SMMU | 0x15000000; WLAN SIDs **0x1400 mask 1**; IOVA pool 0xb0000000 + 256 MiB; geometry to 0xc0010000; doorbell IOVA window 0xc0000000 + 64 KiB; fastmap, non-fatal faults, dma-coherent | OVL:10477-10495; DS msm-arm-smmu-volcano.dtsi:73 | SMR/S2CR state at handoff: yes |
| MSI | doorbell at physical 0x17110040 (GIC SETSPI); SPI 768..799 edge; vectors 0-9 CE (SPI 768-777), 10-27 DP (778-795); data = 800 + vector | OVL:10491-10495; ath11k pcic.c:100-109, ahb.c:890 | |
| WLAN MSA (firmware DDR) | `wlan_msa_mem` 0xa6400000 + 0xc00000, no-map. Sits in a gap the UEFI map does not list (0xA4D00000-0xA7000000), outside XNU's window | DS reserved-memory:170; ML:965; UEFI:26-29 | **yes** |
| Supplies | vdd-cx-mx S3B (pm7550 s3, 0.968-1.04 V); xo 1.8 V S1B; rfa 1.3 V S2B; ipa 2.2 V S1J (fixed, pmr735b gpio1) | OVL:10472-10476 + fixups 2040-2135; DS regulators | yes |
| Pins | none on icnss2. WL_EN gpio44, SW_CTRL gpio45, BT_EN gpio53 are on the downstream BT node; OVL has no BT node | DS bt dtsi:26-28 | read only |
| Radio register window | told by the firmware in the WLFW capability reply (0x61e00000 + 2 MiB on redwood); expect the same on SM7635 (to be confirmed by W2) | HakiOS wlfw.c:23-30 | from firmware |
| Firmware files | `/vendor/firmware_mnt/image/qca6750/wpss.mdt` + `.bNN` (modem partition, FAT); board data `bdwlan*` / `board-2.bin` and `regdb.bin` (names to list on the phone); `wlan_mac.bin` (MAC); `WCNSS_qcom_cfg.ini` is **not used** by HakiOS or ath11k | your file list; HakiOS wifi.c:3779 | yes |
| PCIe | **none**: WCN6750 is AHB/icnss; the MSI is a GIC doorbell, not PCIe | OVL, DS, ML, ath11k ahb.c | |

Not in any of these trees, so it comes from your live dump (decision 1):
- the base remoteproc node;
- the reserved-memory nodes;
- the PMIC/S1J details;
- the thermal consumers of icnss_cdev1/2;
- the SMMU's SMR/S2CR state for 0x1400 at handoff.

## 3. XNU 12377 (HakiOS) vs our xnu-10063.141.1, and what iPadOS 17 wifid wants

### 3.1 Kernel APIs
- **Same signature and layout in both trees** (only bounds annotations differ): ifnet_* (incl. `ifnet_init_eparams` v2), mbuf_*, bpf*, ether_*, kev_post_msg, lck_mtx_*, assert_wait / thread_block, kernel_thread_start, clock_*, kalloc_type / kalloc_data, kmem_alloc (5-arg) and kmem_alloc_contig, ml_io_map / _wcomb / _unmappable, PE_parse_boot_argn, os_atomic_*, and the IOService calls used by BoardWLAN.cpp.
- **Only port change for in-kernel code:** 10063 has no `vm/vm_kern_xnu.h`; its contents are in `vm/vm_kern.h:569-908`. Fix: a one-line shim.
- **Only matters for a kext build** (we build in-kernel, like the GPU and touch code):
  - `ifnet_allocate_extended` and `kalloc_*` are Private.exports;
  - `kmem_alloc_contig`, `ml_io_map_wcomb/unmappable`, `ml_io_unmap`, `kvtophys` and `ether_frameout_extended` are exported by neither tree;
  - `PE_parse_boot_arg_str` is not exported in 10063.
- **Our IOKit side:** HakiOS defines stand-in classes IONetworkController, IOEthernetController, IO80211Controller and IONetworkInterface. Open xnu has none of these, and nothing in our build output names Apple's network kexts, so no clash is expected. W0 checks this against the built kernel's class list.

### 3.2 iPadOS 17 (21H461) wifid
Verified from the root DMG via 7z and the dyld cache (agent C):
- **The real driver is a DriverKit dext.** iPadOS 17 Wi-Fi is `com.apple.DriverKit-AppleBCMWLAN` (Skywalk, IOUserNetworkWLAN).
- **No user client means ioctl mode.** IO80211.framework falls back to "compatibility mode" / the IOCTL path when no `IO80211APIUserClient` exists. That is the path HakiOS serves.
- **Ioctl words:** `SIOCSA80211 0x802869c8`, `SIOCGA80211 0xc02869c9`, with a 40-byte `apple80211req`. Identical to HakiOS.
- **IOC numbers:** 1-30, 94-107, 207 and 254 are verified identical; the 17 table ends at 480.
- **Request sizes:**

| Request | Size on 21H461 | Notes |
|---|---|---|
| ASSOCIATE (20) | **856** | layout up to the key at +72 = HakiOS's; HakiOS needs ≥ 0x88. Darwin 16 used 592, 24A446 656. WifiNet (sheng, used by asteroids) accepts exactly 592/656 (verified 2026-12-03, WifiNet.cpp:522) |
| SCAN_REQ (10) | **5520** | HakiOS needs ≥ 5456 |
| CHANNELS (27/254) | 4824 | identical |
| CHANNELS_INFO (207) | 10016 | identical |

- **Events:** a PF_SYSTEM socket filtered on {vendor 1, class 6, subclass 1}; event numbers 1, 2, 3, 4, 9, 10 and 39 are identical. When event 9 carries no data, the framework does `get 21`, which is the path HakiOS uses.
- **Registry:** IOPropertyMatch `IO80211InterfaceRole = Infrastructure`; IOInterfaceName / Prefix / Unit; a parent IO80211Controller with IOMACAddress; a service named `wlan`. BoardWLAN.cpp provides all of these.
- **MobileGestalt** reads `/chosen/mac-address-wifi0`; MobileWiFi reads the platform's `software-behavior` / `no-sdio-devices`.
- **launchd:** `com.apple.wifid.plist` has `_LimitLoadToDeviceTree = ["wlan","marconi-wifi"]`, so the ADT needs `/arm-io/wlan`, as Ath12k found on iPadOS 27. There is no airportd in 21H461; wifianalyticsd and wifip2pd have no device-tree key.
- **Still to measure on 17:** the LINK_CHANGED, LQM, SCAN_RESULT, CARD_CAPABILITIES and POWER payload sizes (tools in `wifi-wt/c-api/.scratch-c/tools`). Also, there is no 21H461 kernelcache on this host.

## 4. Can the WPSS firmware be loaded from our boot image? (TrustZone PAS)

**Yes, by the same route as the GPU zap (G5f, PAS 13), with more around it.**

SCM calls (SMC64 SiP, `GpuPowerBoard.h` helpers / asteroids `QcomScm.h`):
1. is_call_avail;
2. PAS is_supported(6);
3. init_image(6, metadata physical address);
4. mem_setup(6, 0x9bb00000, 0x1900000);
5. copy the segments into the region;
6. auth_and_reset(6).

Linux's order adds:
- **Before auth_and_reset:**
  - proxy votes CX and MX (RPMh ARC) and XO;
  - AOSS QMP `{class: image, res: load_state, name: wpss, val: on}`;
  - our SMP2P item 616 (master-kernel, wlan) in SMEM.
- **After auth_and_reset:**
  - wait for `slave-kernel` ready / handover via SMP2P (IPCC client 24 signal 2);
  - then drop the proxy votes.
- **Stop:**
  - set master-kernel bit 0;
  - wait for stop-ack;
  - PAS shutdown(6);
  - load_state off.

How the zap and WPSS compare:

| | GPU zap (G5f, done) | WPSS |
|---|---|---|
| Image | one mbn, 4 KiB load | split mdt + b00..bNN, up to 25 MiB |
| Metadata | 4 KiB | headers + hash segment, a few KiB, one page below 4 GiB, never freed |
| Region | 0x9ea9a000 + 8 KiB | 0x9bb00000 + 25 MiB (PIL_Reserved) |
| Power | GPU already powered | CX/MX proxy votes + AOSS load_state |
| Proof it started | CP fence | SMP2P ready bit, then GLINK doorbell (HakiOS: 6.5 ms, ready in 50-60 ms) |
| Clean failure | TZ status ≠ 0, then stop | same, plus never stop a DSP that did not ack (reset hazard) |

**Signature:** TZ checks the OEM signature, so the files must come from your phone's current ROM (xiaomi.eu OS3.0.306, flashed 11-18). It is the same rule as the zap (eb60fa4b).

### Where the files come from (decision 2)

**(a) Recommended: read in place from the modem partition** (FAT, `/image/qca6750/`) through our UFS driver, read-only. This is asteroids' `AdspFirmware.c` "modem:NAME" path, proven on SM7635: no file is installed and the image does not grow, so vendor firmware never enters an image, a milestone or git. It needs a new read path in ShengUfs:
- a partition lookup;
- FAT reads;
- no writes, and a host proof that no write path is reachable.

**(b) Alternative: embed in the boot image at build time** from `~/unixnu/wifi-fw/` (outside git, pinned by sha256, like `gpu-fw`). This needs no storage code, but every image then carries vendor firmware: images and milestones must stay local, as they already do. It costs a few MiB of image.

Either way, the kernel checks each file against a pinned sha256 before calling TZ.

## 5. Stages (rewritten 2026-12-03: port the asteroids path)

Rules that hold for every stage (unchanged):
- **Gate:** `amethyst-wifi=N` runs stage N and every stage before it. Absent or 0 means no code runs. asteroids' own `wifi=`/`wifi-*` args are kept *inside* the port, but are honoured only when `amethyst-wifi` is set. Each stage pins the asteroids defaults it needs (section 13.3).
- **Thread:** the probe starts late, after the home screen, in its own thread, as the GPU probes do.
- **Waits:** every wait has a fixed count and a clock bound.
- **Writes:** no storage writes. No rail, pin, clock or SMMU writes unless the stage lists them and you approved the list.
- **Log:** `[wifi]` rows through BootLog. asteroids' `native_wpss_stats` / `native_wlan_stats` arrays and its log ring are exported into those rows.
- **Build:** `unixnu_build.py` stages and `stages.toml` expect/forbid lines, as for G7. One logged image per stage (owner rule from W0).
- **Never force-stop the DSP (decision 7).** asteroids calls PAS shutdown in three places: WpssProbe.cpp:432 (no ready within 5 s, or the fatal bit set) and AdspProbe.cpp:723 and :727 (inside `pasBoot`, after a failed segment load or a refused auth_and_reset). Our port removes all three, and a host symbol proof shows that no PAS-shutdown SCM is reachable. This is the old plan's rule: TZ refuses, log, reboot.
- **Source rule:** port the files at the 73838fd pin with a provenance line ("from filipnavara/UniXNU-asteroids 73838fd <path>, changes: ..."). The driver is a pinned submodule, not a copy (N2). Diffs stay minimal so upstream fixes can be merged.

### W0: read-only survey and host port (no MMIO writes; SPMI read commands only, decision W0-1)
- **Kernel (section 10, with these changes):**
  - R1-R7 as planned. The sources are the same Qcom files, now taken from 73838fd, where `QcomSmem`, `QcomSmp2p`, `QcomMdt` and `FatVolume` match bbf26b0 or are newer.
  - **R5 adds** the TLMM 44 decode of asteroids' `wlanEnable()` (config bit 9, in/out bit 1), without the write.
  - **R8 gets two more targets** (needs your OK, N3a): PMK8550 GPIO5 (ppid 0x0bc) and PMR735B GPIO1 (ppid 0x588), registers 0x08/0x40/0x41/0x42/0x44/0x46. This is the read half of asteroids' `pmicGpio()`, which already reads and logs these six registers (its `wifi-sleepclk=2` mode).
  - **R4** already reads the SMR/S2CR of 0x1400/0x1401. W0 also records which bank the UFS/touch pass-through uses (touch 2a's `AmethystTouchRoute.h` plan) and whether 0x1401 sits in a bootloader bank (asteroids found bank 70).
  - **R6** also lists `image/qca6750/` for `bdwlan*`, `regdb*` and `board-2*` (asteroids' `listFirmware`).
- **Host, new in W0:**
  1. Compile asteroids' WpssProbe, AsteroidsWifi and WifiNet, plus the Ath11kWifi runtime and the fetched Linux sources, against **xnu-10063** headers. This is a compile-only check (no image): list every missing KPI or header.
  2. Measure the 21H461 Apple80211 layouts that WifiNet hard-codes for 27: assoc request (856; layout to +72 known), `assoc_event` (27: 540), `scan_result` (27: 1164), `link_event` (27: 32), `channels_list` (4824, already equal). Use the dyld-cache tools in `wifi-wt/c-api/.scratch-c/tools`.
  3. Run Ath11kWifi's own host tests (`tests/*.c`: supplicant, crypto, cfg80211 control, runtime, stack_sim) on this host.
- **PASS:** as section 10.7, plus the compile report and the layout table.
- **Estimate:** 10-14 h, 1 boot.

### W1: WPSS up and WLFW visible (asteroids `wifi=2`)
- **Port:** `WpssProbe.cpp`, plus a WPSS-only version of asteroids' remote thread.
  - asteroids runs the WPSS on its ADSP thread (`AsteroidsRemote.h`): IPCC, AOSS mailbox, RPMh TCS 1 and the SMEM mutex have one owner.
  - We do not start the ADSP, so W1 adds an `amethyst-remote` thread that owns those four, with the same `R::` interface (allocItem, qmp, voteRails, pasBoot, enableDoorbell, waitUntil, wakeWpss).
- **Order (asteroids, unchanged except the stop):**
  1. sleep clock (PMIC write, N3);
  2. WL_EN TLMM 44 high (N3);
  3. SMEM item 616 and the SMP2P entries master-kernel, wlan, wlan_soc_wake and wlan_ep_power_save;
  4. IPCC doorbells on client 24, signals 0 and 2;
  5. AOSS `load_state wpss on`;
  6. ARC cx.lvl and mx.lvl at 384 (TURBO);
  7. PAS from `modem:qca6750/wpss`, then `modem:wpss` (read in place, decision 2);
  8. ready within 5 s;
  9. GLINK items 478/479, channel IPCRTR, QRTR hello, service list.
- **Writes (listed with addresses in the stage report):**
  - 2 PMIC GPIOs (8 register writes over SPMI);
  - TLMM 44;
  - SMEM items 616/478/479 under the TCSR mutex (0x1f43000);
  - IPCC;
  - the AOSS message RAM;
  - RSC TCS 1 (ARC);
  - SCM PAS 6;
  - the PIL region.
- **PASS:**
  - all SCM results 0;
  - ready with its time (asteroids: about 50-60 ms);
  - IPCRTR up;
  - WLFW service 69 announced with its instance;
  - no fatal bit, SPI 579 quiet for 300 s;
  - home screen as in G7f-2.
- **STOP:** no ready → log `DSP STATE UNKNOWN`, leave everything, no shutdown.
- **TCS rule:** touch uses TCS 2 once at boot; W1 uses TCS 1. W2's VRM votes use TCS 2 only after touch power-up has finished (the W2 probe checks touch's done flag).
- **Estimate:** 10-14 h, 1-3 boots.

### W2: module up, firmware ready, kernel self-test scan (asteroids `wifi=5 wifi-net=0 wifi-irq=0`)
- **Port:** `AsteroidsWifi.cpp`, plus `drivers/Ath11kWifi` as a submodule at the pinned commit, with Linux v7.0.14 (458c6079), wpa_supplicant 2.12 (pinned sha256) and FreeBSD 15.1 headers fetched at build time by its `fetch-sources.py`.
- **Steps:**
  - **Supplies:** RPMh VRM smpb3 968 mV, smpb1 1856 mV, smpb2 1256 mV (mode 7, voltage, enable; TCS 2). S1J by PMR735B GPIO1 high (N3).
  - **DMA window:** 48 MiB at 0x8ac00000, inside `mpss_mem` (0x8ac00000 + 230 MiB, Xiaomi volcano-reserved-memory.dtsi:115). It is below 4 GiB because ath11k gives this chip a 32-bit mask. asteroids lost receive buffers with a window above 4 GiB. We never start the modem, and nothing of ours uses that range (the zap is at 0x9ea9a000).
  - **SMMU:** 0x1400 and 0x1401 to the shared pass-through bank (asteroids `SmmuBypass.h`, the same idea as touch 2a). If W0 shows 0x1401 in a bootloader bank, re-point that exact SMR's S2CR and clear its stale fault (N4).
  - **ath11k start:** QMI WLFW (ath11k's qmi.c), BDF `bdwlan.b<board id>` from `modem:image/qca6750/`, regdb, calibration, mission mode, then CE rings with 1 ms polling (decision 5). Then the board's self-test scan, with the networks written to the log.
- **This replaces decision 4** (own WLFW): ath11k's QMI is the code that worked on this chip (N1).
- **PASS:**
  - module start 0;
  - firmware version and board id logged;
  - BDF and regdb accepted;
  - at least 1 network in the self-test scan;
  - 0 SMMU faults;
  - no firmware assert for 300 s;
  - home screen.
- **Risk: medium.** This is the first stage where the WCN's RF front end runs. A missing sleep clock shows as scan asserts (asteroids wifi78), and a missing supply as `whal_wmac_transition_to_fw_ctrl`.
- **Estimate:** 14-22 h, 2-5 boots.

### W3: en0, wifid and Settings list networks (iPadOS 17 userland, part 1)
- **Port:** `WifiNet.cpp` (sheng's, unchanged where possible), with a 21H461 layout set added beside the 592/656 ones:
  - ASSOCIATE 856;
  - the event, scan-result and link-event sizes from W0's measurements.
- **Device tree:** the `/arm-io/wlan` node (`compatible "qcom,wcn6750"`, `unixnu,adt-name "wlan"`), so that launchd honours `com.apple.wifid.plist _LimitLoadToDeviceTree`.
- **MAC:** `/chosen/mac-address-wifi0` and `/arm-io/wlan local-mac-address`, set from the firmware-reported MAC. Decision 8 asked for `wlan_mac.bin`; asteroids derives the MAC from `/chosen/unique-chip-id` when the firmware gives none (N6).
- **Interrupts:** turn on here or in W5 (`wifi-irq=1`): 16 vectors as SPIs 0x300+v via `armcpu_spi_attach`, plus a 20 ms backstop poll. First count our ArmCpu SPI slots (asteroids: 24, of which Wi-Fi takes 16).
- **PASS:** wifid starts; Settings shows the Wi-Fi row and lists networks; no 102 answer to the requests the list needs; 0 SMMU faults.
- **Estimate:** 12-20 h, 2-4 boots.

### W4: join WPA2-PSK (iPadOS 17 userland, part 2)
- **Supplicant:** wpa_supplicant 2.12 with the `-Dsheng` backend (kernel control socket `org.unixnu.wifi.control`), built for **iOS 17 arm64e**. asteroids' `build-wifi-userspace.py` accepts `ios27` only, so a 17 target is added. It goes into the add-on's `wifi-bin/`.
- **Launchd:** its launchd job is merged into the 17 launchd cache.
- **Kernel patch:** a 10063 version of `xnu-12377/zzzzzzzzzc-board-wifi-supplicant-mount.patch` (`/private/var/ngpu/wifi-bin` over `/usr/libexec`).
- **Add-on:** the new executable needs a trust-cache entry, so the add-on is rebuilt (N5).
- **First join:** with `wifi-aj=1` and a `join.txt` from `UNIXNU_WIFI_JOIN` (never committed, never logged). Then from Settings.
- **Security scope:** WPA2-PSK only (decision 8).
- **PASS:** association; 4-way and group key done; link up; Settings shows the network joined; associated for 300 s.
- **Known from asteroids:** group frames needed the IV rebuilt from the descriptor's PN words (their ath11k patch 2a0c6f8, already in the driver).
- **Estimate:** 12-20 h, 2-4 boots.

### W5: DHCP, internet, interrupts on, soak
- **Data path:** iOS's own DHCP on en0 and traffic both ways (asteroids wifi87-89), with interrupts on if W3 left them off.
- **PASS:**
  - DHCP lease within 30 s;
  - Safari loads an HTTPS page;
  - network time sets the clock;
  - 600 s without a panic or SMMU fault;
  - temperature logged;
  - the remembered network rejoins after a reboot without `wifi-aj`.
- **Estimate:** 4-8 h, 1-2 boots.

### 5.7 Totals
| Stage | Work | Boots |
|---|---|---|
| W0 | 10-14 h | 1 |
| W1 | 10-14 h | 1-3 |
| W2 | 14-22 h | 2-5 |
| W3 | 12-20 h | 2-4 |
| W4 | 12-20 h | 2-4 |
| W5 | 4-8 h | 1-2 |
| **Total** | **62-98 h** | **9-19** |

This is shorter than writing our own WLFW, ath11k glue and supplicant: the kernel half exists and is proven on this SoC. The iPadOS 17 userland (W3-W4) is the new and least certain part. The build gate is unchanged: nothing is built until G7f-2 passes, and later G8 work is not stacked onto these images.

Later, outside this plan: cooperative stop (W1s), power save beyond IMPS, Bluetooth (asteroids has QcaBluetooth for the same chip; iOS 27 only there).

## 6. Decisions for you (answered 2026-12-03: section 9; decisions 3, 4, 6 and 8 revisited in section 17)

1. **Live base tree.** May I give you the commands (section 7) to pull `/sys/firmware/fdt` and `/proc/device-tree/reserved-memory` once? Without it, the WPSS node, the reserved memory (MSA at 0xa6400000) and the supplies rest on downstream and mainline only.
2. **Firmware source.** Recommended: (a) read in place from the modem partition, read-only, the asteroids way. The alternative is (b) embedding from `~/unixnu/wifi-fw` (outside git) in local images only. (a) adds a UFS read path (no writes, proof required).
3. **Code base.** Recommended: asteroids' BSD-2-Clause-Patent Qcom stack for W0-W2. HakiOS is the design reference for W2-W5, unless its author gives an SPDX statement (APSL-2.0 or MIT) for `drivers/board` and `kernel/lx`.
4. **WLFW code.** ath11k's own qmi.c on the shim (less code, as HakiOS ended up), or a small own WLFW first (easier to bound in W2)?
5. **Interrupts.** Start W3 with 1 ms polling (no GIC changes; HakiOS's `wifi_irq=0`) and route MSIs later, or route SPI 768-795 from the start?
6. **Power rails.** If W0 shows S1B/S2B/S3B/S1J off at handoff, may W1/W2 add PMIC writes (a new hardware write, its own approval)? HakiOS relies on the bootloader and never writes them.
7. **Stop policy.** W1 leaves the DSP running until reboot and never stops it on failure (recommended, because of the reset hazard). A cooperative stop comes later as W1s.
8. **Security scope.** WPA2-PSK only for W4 (WPA3/SAE later or never). And the MAC: from `wlan_mac.bin`, or derived like Ath12k (chip ID), or a boot arg like HakiOS?

## 7. Owner-run commands for W0 preparation (Android, root; review before running). SUPERSEDED by section 11

This plan runs none of these; they are listed only for decision 1 and the firmware list:

```
adb shell su -c 'cat /sys/firmware/fdt' > ~/unixnu/inspect/amethyst-live-fdt.dtb
adb shell su -c 'ls -lR /proc/device-tree/reserved-memory' > ~/unixnu/inspect/amethyst-reserved-memory.txt
adb shell su -c 'ls -l /vendor/firmware_mnt/image/qca6750/ /vendor/firmware/wlan/qca_cld/qca6750/' > ~/unixnu/inspect/amethyst-wifi-fw-list.txt
adb shell su -c 'sha256sum /vendor/firmware_mnt/image/qca6750/*' >> ~/unixnu/inspect/amethyst-wifi-fw-list.txt
```

These stay outside git. Only file names and hashes go into the plan's pins, never the files themselves.

## 8. What I did not do
- No image, no code, no build.
- No adb or fastboot.
- No firmware copied.
- Nothing pushed.
- The 21H461 kernelcache was not examined (not on this host).
- Ath12k's `package/WifiNet.cpp` was not read (not in the public checkout).
- The 17 payload sizes listed in 3.2 were not measured.

## 9. Owner decisions (2026-12-03)
| # | Decision | Effect on the plan |
|---|---|---|
| 1 | **Yes**: give the owner the live-DT commands | Section 11 has them, for review. The owner runs them, I run none |
| 2 | **Firmware read in place from the modem partition, read-only** | asteroids' `modem:NAME` path over our `native_ufs_part_find` / `native_ufs_part_read` (section 10). No vendor file in any image, milestone or git |
| 3 | **asteroids for W0-W2; HakiOS as reference only** | W0-W2 code is ported from asteroids bbf26b0 (BSD-2-Clause-Patent, provenance headers). No HakiOS code is copied |
| 4 | **Own small WLFW handshake first** | W2 writes its own bounded QMI/WLFW exchange; ath11k's qmi.c is not used in W2 |
| 5 | **Polling first** | W3 polls the CE rings at 1 ms; no GIC/MSI routing until a later stage |
| 6 | **No PMIC writes yet; decide after W0** | W0 reports rail state where it can (section 10.3, R8 option); no stage writes the PMIC without a new approval |
| 7 | **Never force-stop the DSP** | W1+ never calls PAS shutdown or sets the stop bit on failure or timeout; the DSP runs until reboot. A cooperative stop (W1s) needs its own plan |
| 8 | **WPA2-PSK only; MAC from `wlan_mac.bin`** | W4 refuses SAE/802.1X. The MAC file's location decides how W2/W4 read it (section 10.5) |

**Build gate:** W0 is not built until G7f-2 passes on hardware (owner, 2026-12-03).

## 10. W0 code-level plan: read-only survey (nothing built; sources now from filipnavara/UniXNU-asteroids 73838fd, additions in section 5 W0)
### 10.1 Shape
- **New objects** (touch archive, in-kernel, no kext):

| Object | Source | Content |
|---|---|---|
| `AmethystWifiW0.cpp` | new | the probe thread |
| `AmethystWifiFirmware.c` | asteroids `AdspFirmware.c` | the modem part only (lines 23-120, 123-126, 155-158, 175-182, about 110 lines); the `vn_rdwr` branch is dropped |
| `FatVolume.c/.h` | asteroids, 278 lines | unchanged |
| `QcomMdt.c/.h` | asteroids | `qcom_mdt_split`, `_split_read`, `_parse`, `_span` only; `qcom_mdt_metadata` stays out until W1 |
| `QcomSmemRead.c` | asteroids `QcomSmem.c` | `qcom_smem_partition`, `walk_uncached`, `qcom_smem_find` only; **no** `qcom_smem_alloc` / `qcom_smem_write32` |
| `QcomSmp2pRead.c` | asteroids `QcomSmp2p.c:70-90` | `check_in`, `find_in`, `in_value` |
| `QcomCmdDb.c` | asteroids `QcomRpmh.c:12-60` | `qcom_cmd_db_find` and `qcom_rpmh_level_index` |

- **Gate:** `amethyst-wifi=1` (+16 bytes). Absent or 0: the probe returns before anything else.
- **Start:** a weak `amethyst_wifi_probe` is called from the BootLog round hub (`AmethystTouchSnapshot.cpp`, as `sheng_gpu_power_probe` at :232), after the home screen.
  - It runs once, in its own thread (`kernel_thread_start`, named `amethyst-wifi-w0`), and exits.
- **Mapping:** every window is mapped through the touch snapshot's `mapReadOnly` (`kIOMapReadOnly`, AmethystTouchSnapshot.cpp:68-73), so a stray store faults instead of writing. No write helper is compiled into these objects.
- **Waits:**
  - UFS not ready: retry with pauses {1,2,4,8,16,30,30,30} s (asteroids AdspProbe.cpp:535-555), then -311.
  - SMEM reads that return `QcomSmemCorrupt` (a remote allocation in progress): retry 3 times, 10 ms apart, then log the item as corrupt (not fatal).
- **Concurrency:** `hostRead4k` takes `gHost.lock` (drivers/ShengUfs/RootCommands.h:269), so W0 reads interleave with root I/O. Each read holds the lock for one command of at most 128 KiB.

### 10.2 Reads (R = read only; every base is one the UEFI map or an earlier stage already maps)
| # | Block | Window | What is read |
|---|---|---|---|
| R1 | SMEM (DDR carveout) | 0x81D00000 + 0x200000 | TOC (`$TOC`, version, count); the APPS-WPSS private partition (host pair 0/13) and the global partition; items 478, 479, 480, 616, 617: present, size; SMP2P item 617 (WPSS → APPS): header, entry names, `slave-kernel` value (fatal/ready/handover/stop-ack bits, i.e. what a previous boot or the bootloader left). **No TCSR mutex access** (asteroids `lockSmem` is not linked) |
| R2 | cmd-db (DDR carveout) | 0x81C60000 + 0x20000 (word copy into a static buffer, as asteroids `readCmdDb`) | `cx.lvl`, `mx.lvl`, `xo.lvl` (and `lcx.lvl`, `lmx.lvl` as the control asteroids used): RPMh address and level tables; the supply names `smpb1`, `smpb2`, `smpb3`, `smpj1`: present or not and their addresses (names of 8 characters or fewer, the cmd-db id rule) |
| R3 | AOSS QMP message RAM | 0x0C300000 + 0x1000 | magic `LIAM`, version, the channel-up words at +0x0c/+0x14/+0x24/+0x2c (asteroids AdspProbe.cpp:226-229). The QMP send engine is not linked |
| R4 | apps SMMU | 0x15000000 + 0xd0000 (touch snapshot `surveySmmu`, :104-136) | ID0-2 geometry; every SMR matching stream 0x1400 / 0x1401 (mask 1) and its S2CR; that bank's SCTLR, CBAR, CBA2R, TTBR0 (a stale stream from the bootloader, the hazard in HakiOS wifi.c:3363); the number of free SMRs (for W3) |
| R5 | TLMM | 0x0F100000 + 0x1000 per GPIO | GPIO 44 (WL_EN), 45 (SW_CTRL), 53 (BT_EN): config word +0 and in/out +4 |
| R6 | modem partition (UFS, read only) | `native_ufs_part_find("modem_a")`, then `modem_b` | LUN, first LBA, blocks; FAT mount (FAT16/32; FAT12 → -305); a listing of `image/` names matching `wpss*`, `qca6750`, `bdwlan*`, `regdb*`, `board-2*`, `*wlan_mac*` (names and sizes only) |
| R7 | WPSS firmware (the files R6 found) | FAT reads into a 64 KiB header buffer plus a 128 KiB streaming buffer | `wpss.b00` (or `.mdt`): `qcom_mdt_split` + `qcom_mdt_parse`: class, phnum, per segment {offset, filesz, memsz, paddr, flags}, hash segment index, relocatable bit, `qcom_mdt_span`. Every `wpss.bNN` opened and its size checked against its program header. **SHA-256** of every file, streamed (no 25 MiB buffer), compared with the pins generated from the owner's list (section 11) |

Not read in W0 (each with its reason):
- **SPMI/PMIC regulator state.** Every read needs one observer-channel command store. Our buttons already do that read on every boot (`AmethystSpmiRead.h`, AmethystButtons.cpp:58), but it is still a store. Offered as option R8 (decision W0-1).
- **IPCC registers.** asteroids reads only RECV_ID, inside its interrupt handler. The client-block layout is not verified from a source on this host, and W0 does not need it.
- **GIC distributor.** Its base on this tree is not verified, and interrupts are not used until a later stage.
- **WPSS Q6 registers at 0x08A00000.** Its clock state is unknown, and an unclocked read can hang the CPU.
- **The RSC TCS block.** It is a write block.

### 10.3 Log (`[wifi]` rows through BootLog; one line each, written once at the end)
```
[wifi] w0 start mode=1 t=<s>
[wifi] smem toc=v1 n=<k> part apps-wpss=<ok|missing> global=<ok> items 478=<size|-> 479=.. 480=.. 616=.. 617=..
[wifi] smp2p617 entries=<n> slave-kernel=<hex> (fatal=<b> ready=<b> handover=<b> stopack=<b>)
[wifi] cmddb cx=<addr>/<levels> mx=<addr>/<levels> xo=<addr> lcx=.. lmx=.. smpb1=<addr|-> smpb2=.. smpb3=.. smpj1=..
[wifi] aoss magic=<hex> ver=<n> up=<hex4>
[wifi] smmu id0=<hex> smr0x1400=<slot|-> s2cr=<hex> cb=<n> sctlr=<hex> ttbr0=<hex> free_smr=<n>
[wifi] tlmm g44=<cfg>/<io> g45=.. g53=..
[wifi] modem part=modem_<a|b> lun=<n> first=<lba> blocks=<n> fat=<16|32> files=<n>
[wifi] fw <name> size=<n> sha=<8 hex> pin=<ok|MISMATCH|unpinned>     (one per file)
[wifi] mdt class=32 phnum=<n> hash=<idx> span=<hex> region=0x1900000 reloc=<b> lo=<hex> hi=<hex>
[wifi] w0 verdict=<code> reads=<n> stores=0 t=<ms>
```

### 10.4 Verdicts
| Code | Meaning |
|---|---|
| 1 | PASS |
| -301 | a window failed to map |
| -302 | SMEM TOC or partition invalid |
| -303 | cmd-db magic bad or `cx.lvl` / `mx.lvl` missing |
| -304 | no modem partition |
| -305 | FAT mount failed |
| -306 | `wpss.b00` (or `.mdt`) missing |
| -307 | mdt parse failed |
| -308 | a `bNN` file is shorter than its program header |
| -309 | SHA-256 mismatch against the pin |
| -310 | span larger than 0x1900000 |
| -311 | UFS not ready after the retries |

Rows R1-R5 are informational: their content (for example "item 616 missing") is a finding, not a failure.

### 10.5 What W0 decides for later stages
- **Supply state at handoff:** WL_EN, plus the rail state if R8 is allowed. This is decision 6's input.
- **The bootloader's SMMU state for 0x1400** (W3's write list), and whether SMEM item 616 already exists (W1 must not allocate it twice).
- **Where `wlan_mac.bin` and the board data live:**
  - If on the modem FAT, W2/W4 read them in place.
  - If on `/vendor` (erofs) or `/mnt/vendor/persist` (ext4), our FAT reader cannot reach them. W2 then needs either a read-only reader for that filesystem or a pinned copy (a decision for then, not now).

### 10.6 Host proofs (before any W0 image)
- `check-wifi-w0.c`:
  - `FatVolume` on synthetic FAT16/FAT32 images (long and 8.3 names, cluster-chain loops, out-of-range clusters);
  - `QcomMdt` on the real `wpss.b00` headers (once the owner's pull exists) and mutants (bad magic, phnum 65, wrong phentsize, filesz > memsz, no hash flag, short piece);
  - SMEM on a synthetic TOC/partition with a corrupt canary;
  - cmd-db on a synthetic table; the verdict mapping.
- Symbol proof:
  - the W0 objects import only `native_ufs_part_find` / `native_ufs_part_read` from the UFS driver (no `native_ufs_store_*`, `native_ufs_log_*`, `hostWrite4k`);
  - none of `lockSmem`, `qcom_smem_alloc`, `qcom_smem_write32`, the QMP send or any IPCC write.
- Disassembly proof:
  - every MMIO base comes from a `kIOMapReadOnly` mapping;
  - no store instruction uses a mapped window as its base (the verify-g3c strictdiff/skel tools).
- `stages.toml` expect/forbid lines for W0; a chain row for the `amethyst-wifi` gate.

### 10.7 W0 image and PASS
- **Image:** the G7f-2 PASS image plus `amethyst-wifi=1`, one logged image. The plan's "-1/-2 pair" is dropped for a read-only stage; the owner can ask for it.
- **Boot:** --offset; the 300 s diagnostic window (owner rule for diagnostic boots).
- **PASS:**
  - every row present;
  - verdict 1, `stores=0`;
  - the modem partition found and the mdt parsed with all pieces present;
  - every SHA-256 equal to the owner's list;
  - span within 0x1900000;
  - home screen as in G7f-2, the G7f-2 rows unchanged, 0 panics.
- **Estimate:**

| Work | Time |
|---|---|
| Ports | 4-6 h |
| Probe and rows | 3-4 h |
| Host tests and proofs | 3-4 h |
| Build | ~1 h |

  About 11-15 h of work, 1 boot, plus 1 likely retry if the partition or path differs from the listing.

### 10.8 W0 decisions for you (recommendation first)
1. **PMIC rail read (R8):** allow the SPMI observer read for S1B/S2B/S3B/S1J. It is one observer-channel command store per register, the same path the buttons use every boot, serialized with the buttons' channel. This gives decision 6 real data. Alt: keep W0 at zero stores and infer the rails from WL_EN and the DSP's later behaviour.
2. **Image base:** the G7f-2 PASS image plus `amethyst-wifi=1` only, not stacked on G8: the command line has room, and one change per boot. Alt: on top of the newest G8 image.
3. **One logged image** for W0. Alt: the -1 (no log) and -2 pair as in section 5's rule.

## 11. Live-DT and firmware commands for the owner (Android, root; review before running)
All of these only read. None mounts, remounts, writes a partition or changes a property. The outputs stay under `~/unixnu/inspect/wifi-w0/`, outside git.
- The device tree, `dmesg` and the MAC file can contain device identifiers (serial number, MAC address). They are kept local; only file names, sizes and hashes go into the plan.
- `wlan_mac.bin` is listed and hashed, never copied.

```
mkdir -p ~/unixnu/inspect/wifi-w0 && cd ~/unixnu/inspect/wifi-w0

# 1. Build and slot (for the record)
adb shell getprop ro.build.fingerprint            > build.txt
adb shell getprop ro.boot.slot_suffix            >> build.txt

# 2. Live device tree (decision 1) and the kernel's view of reserved memory
adb exec-out su -c 'cat /sys/firmware/fdt'        > amethyst-live-fdt.dtb
adb shell su -c 'ls -lR /proc/device-tree/reserved-memory' > reserved-memory.txt
adb shell su -c 'cat /proc/iomem'                 > iomem.txt

# 3. Where the firmware lives: partition link, mount, filesystem type
adb shell su -c 'ls -l /dev/block/by-name/ | grep -i -E "modem|persist|bluetooth"' > partitions.txt
adb shell su -c 'mount | grep -i -E "firmware_mnt|persist|/vendor "'               > mounts.txt

# 4. Wi-Fi firmware, board data, regdb, MAC file: names and sizes
adb shell su -c 'ls -lR /vendor/firmware_mnt/image | grep -i -E "wpss|qca6750|bdwlan|regdb|board-2|wlan_mac|^/"' > fw-list.txt
adb shell su -c 'find /vendor/firmware /vendor/firmware_mnt /mnt/vendor/persist -iname "*wlan_mac*" -o -iname "bdwlan*" -o -iname "regdb*" -o -iname "board-2*" 2>/dev/null' > fw-find.txt

# 5. Hashes (the pins W0 checks against)
adb shell su -c 'sha256sum /vendor/firmware_mnt/image/wpss.* /vendor/firmware_mnt/image/qca6750/* 2>/dev/null' > fw-sha256.txt
adb shell su -c 'for f in $(find /vendor/firmware /vendor/firmware_mnt /mnt/vendor/persist -iname "*wlan_mac*" -o -iname "bdwlan*" -o -iname "regdb*" 2>/dev/null); do sha256sum "$f"; done' >> fw-sha256.txt

# 6. How Android runs WPSS (state only)
adb shell su -c 'for r in /sys/class/remoteproc/*; do echo "$r $(cat $r/name) $(cat $r/state) $(cat $r/firmware 2>/dev/null)"; done' > remoteproc.txt
adb shell su -c 'grep -i -E "wpss|wlan|icnss|smp2p" /proc/interrupts' > interrupts.txt
adb shell su -c 'dmesg | grep -i -E "wpss|icnss|qca6750|wlfw|cnss|remoteproc"' > dmesg-wifi.txt

# Host only (no phone): decompile and check what came back
sha256sum amethyst-live-fdt.dtb > amethyst-live-fdt.sha256
dtc -I dtb -O dts -o amethyst-live-fdt.dts amethyst-live-fdt.dtb 2>dtc-warnings.txt
grep -n -i -E "wpss|icnss|qcom,smp2p|ipcc|wlan_msa|wpss_mem|aoss|smmu.*15000000" amethyst-live-fdt.dts | head -80
```
Notes:
- **`adb exec-out` for the DTB:** it keeps the binary intact, where `adb shell` can mangle line endings.
- **Firmware path:** if `fw-list.txt` shows the files under `image/qca6750/` instead of `image/`, W0's FAT path takes that directory. The listing decides; no guess goes into the code.
- **Copying files to the host:** none of these commands do it. If the mdt parser test should use the real `wpss.b00` headers, that is a separate, explicit owner step:
  - `adb exec-out su -c 'head -c 65536 /vendor/firmware_mnt/image/qca6750/wpss.b00' > wpss.b00.head`
  - The file stays outside git; only its hash is recorded.

## 12. W0 owner decisions (2026-12-03): all three as recommended
1. **R8 PMIC rail read allowed, read protocol only.**
   - Allowed: the SPMI observer EXT_READL command (one channel-command store per register, `AmethystSpmiRead.h`), serialized with the buttons' channel.
   - Never: a PMIC write command, a regulator-enable store or any other SPMI command.
   - Targets: S1B, S2B, S3B and S1J status/enable registers. Their APIDs are found by a read-only APID map scan, and an unknown APID is skipped and logged.
   - Host proof: the only store the W0 objects make is the observer read command, to an APID from that list.
   - W0's `stores=0` row becomes `mmio_stores=0 spmi_read_cmds=<n>`.
2. Image base: the G7f-2 PASS image + `amethyst-wifi=1` only (not stacked on G8).
3. One logged image (no -1/-2 pair).
Build gate: W0 is not built until G7f-2 passes on hardware.

## 13. The asteroids Wi-Fi code (filipnavara/UniXNU-asteroids 73838fd): what we reuse
### 13.1 Reuse map
| Part | Files (lines) | Reuse | Board-specific in it |
|---|---|---|---|
| WPSS start | `package/WpssProbe.cpp` (532) | as-is, except: the three PAS-shutdown calls removed; asteroids' ADSP thread replaced by our remote thread | none beyond SoC values (identical, section 14) |
| Remote-thread interface | `AsteroidsRemote.h` (43), the `R::` code inside `AdspProbe.cpp` | rewrite as a WPSS-only thread with the same interface (no audio) | IPCC 0x405000, AOSS 0xc300000, TCSR mutex 0x1f43000, RSC 0x17a20000 (SoC, identical) |
| Qcom stack | `QcomScm.h`, `QcomMdt`, `QcomSmem`, `QcomSmp2p`, `QcomQmp`, `QcomRpmh`, `QcomGlink`, `QcomQrtr`, `ShengQrtr.c`, `FatVolume` | as-is (already chosen in decision 3; our `scripts/log/QcomRpmh.c` is the same file) | none |
| Board glue | `AsteroidsWifi.cpp` (1047) | port; keep its structure and args | PMIC ppids 0x0bc/0x588 (same PMICs on amethyst), DMA window 0x8ac00000, SMMU 0x15000000 + SIDs, MSI SPIs 0x300 (all equal on amethyst), the join test |
| SMMU bypass | `SmmuBypass.h` (84, sheng) | as-is, checked against touch 2a's `AmethystTouchRoute.h` | none |
| WCN power votes, SMMU lock | `WcnPower.h`, `AppsSmmuLock.h` (sheng) | as-is | none |
| Firmware files | `AsteroidsWifiFiles.c` (Data-volume fallback), `modem:` reader in `AdspFirmware.c` | port; `modem:` is our decision 2 | the paths `/private/var/firmware/ath11k/WCN6750/hw1.0`, `image/qca6750/` |
| Network side | `WifiNet.cpp` (1015, sheng's, "unchanged") | port, and **add 21H461 layouts** (W3) | none; iOS-version layouts |
| Driver | `drivers/Ath11kWifi` (271 files; fork of UniXNU/Ath12kWifi 5f7f5a8) | pinned submodule (N2), not copied | none; the WCN6750 hw params are in ath11k |
| Build | `scripts/build-ath11k-wifi.py`, `build-wifi-userspace.py` (sheng), `build-native-legacy-display-27.py:587-600` | adapt to our `unixnu_build.py`; add an `ios17` target | the archive list |
| Device tree | `dts/asteroids.dts:15-24` `wlan` node | copy into our dts | none |
| Not taken | QcaBluetooth, the audio/ADSP probe, qcacld (removed upstream), the vendor-audit switches | — | — |

### 13.2 iPadOS 27 only vs what works on 17.7.11 21H461
Facts from the agent's read and mine:
- **Default profile:** asteroids' board default is 17.7.11 21H461, as ours is. But `wifi=5`, the Wi-Fi archive and the userland exist only under `os_overrides` for ios-27.0.1 and ipados-27.0.1 (board.toml:457, 496-502, 601, 632-638).
- **The 17 builder:** it links `WpssProbe.o` only (wifi=1..4 modes, no stated test) and a weak empty `asteroids_wifi_probe` (`LegacyDisplayStubs.c:167`).
- **wifi91:** the record names no OS, but the network area exists only for 27, so it was a 27 build. **Wi-Fi was never run on 17.7.11.**

| Piece | 17.7.11 status | Work for us |
|---|---|---|
| WpssProbe, Qcom stack, AsteroidsWifi, Ath11kWifi runtime | OS-neutral C/C++; KPIs (ifnet_*, mbuf_*, bpf_attach, kev_post_msg, kernel_thread_start, IOKit) have the same signatures in 10063 (section 3.1) | W0 compile check against 10063 headers |
| WifiNet Apple80211 | ASSOCIATE accepts 592/656 only (`copy_association`, WifiNet.cpp:522); 21H461 sends 856. assoc_event27 540, scan_result 1164 and link_event 32 are 27 layouts. SCAN_REQ has no size check (reads 0x80 bytes) | W0 measures, W3 adds a 21H461 layout set |
| WifiNet classes | defines its own IO80211Interface / IONetworkInterface / IONetworkStackUserClient; no user client (ioctl path), as iPadOS 17 wifid falls back to (section 3.2) | none expected |
| wpa_supplicant userland | `build-wifi-userspace.py` accepts `ios27` only; launchd-cache merge | W4: ios17 target, 17 launchd cache |
| `/usr/libexec` overlay | `patches/xnu-12377/zzzzzzzzzc` only, not in the 10063 series | W4: 10063 port of the patch |
| `/arm-io/wlan`, MAC in /chosen | OS-neutral; 17's wifid has the same `_LimitLoadToDeviceTree` (section 3.2) | W3 |

### 13.3 asteroids boot args the port keeps (defaults as in their source)
| Arg | Default | Our use |
|---|---|---|
| `wifi` | 0 | set from `amethyst-wifi` (W1 = 2, W2+ = 5) |
| `wifi-irq` | 1 | 0 until W3/W5 (decision 5) |
| `wifi-irq-poll` | 20 ms | kept |
| `wifi-sleepclk` | 1 (2 = read only) | W0 reads only; W1+ 1 |
| `wifi-wlen` | 1 | W1+ |
| `wifi-power` | supply mask | all, from W2 |
| `wifi-dma`, `wifi-dma-pa` | 48 MiB at 0x8ac00000 | kept |
| `wifi-pdc` | 1 (CPR voltage to the AOP WLAN PDC over QMP) | kept |
| `wifi-idle-ps` | 1 (IMPS) | kept |
| `wifi-scan` | 1 | kept (the W2 self-test) |
| `wifi-net` | 1 | 0 in W2, 1 from W3 |
| `wifi-aj` | 0 | 1 only in the W4 test image |
| `wifi-fw`, `wifi-bdf`, `wifi-debug`, `wifi-wmi-mem`, `wifi-awake`, `log-wifi` | — | defaults |

## 14. Board comparison: amethyst vs asteroids, every Wi-Fi resource
Key to the sources:
- **XM** = Xiaomi Volcano DT (MiCode 4a44b8da, the SoC tree amethyst's DTBO applies to);
- **OVL** = amethyst `live.dtb` (the DTBO; byte-identical in content to `uefi-amethyst/Resources/DTBs/amethyst.dtb`);
- **UEFI** = amethyst MemoryMapLib;
- **AST** = asteroids code at 73838fd.

### 14.1 Same on both
| Resource | asteroids (AST) | amethyst | Source for amethyst |
|---|---|---|---|
| WPSS PAS | id 6, `qcom,volcano-wpss-pas`, `qca6750/wpss.mdt`, xo RPMH_CXO | same node | XM volcano.dtsi:1228-1290 |
| WPSS carveout | 0x9bb00000 + 0x1900000 | same | XM volcano-reserved-memory.dtsi:130; UEFI PIL_Reserved 0x8AC00000 + 0x14700000 covers it |
| Proxy votes | cx.lvl, mx.lvl at 384 (TURBO); AOSS `load_state wpss` | `cx-uV-uA`/`mx-uV-uA` TURBO; `qcom,signal-aop` | XM :1236-1242 |
| WPSS interrupts | wdog SPI 579; smp2p in bits 0/1/2/3/7; out master-kernel bit 0 | same | XM :1244-1259 |
| GLINK | edge wpss, pid 13, IPCC client 24 signal 0, IPCRTR intents 0x800×5, 0x2000×3, 0x4400×2 | same | XM :1260-1290 |
| SMP2P WLAN entries | out wlan, wlan_soc_wake, wlan_ep_power_save; in wlan, wlan_soc_wake | same three out-states and two in-maps | OVL icnss2 (10432-10465) |
| WLAN MSA | 0xa6400000 + 0xc00000 (firmware side) | same | XM :175; OVL `qcom,wlan-msa-fixed-region` |
| DMA window home | mpss_mem 0x8ac00000 + 0xe600000 | same | XM :115; inside UEFI PIL_Reserved; DarwinBoot gives XNU only DRAM above 4 GiB on both |
| icnss2 supplies | S3B 968-1040 mV, S1B 1856-2040, S2B 1256-1408, S1J 2.2 V | same values (0xec540/0xfde80, 0x1c5200/0x1f20c0, 0x132a40/0x157c00, 0x2191c0) | OVL 10466-10476 |
| S1J switch | pm3001a S1J, regulator-fixed, `gpio = <&pmr735b_gpios 1 0>`, default output-low | same | XM volcano.dtsi:3006-3016, volcano-pmic-overlay.dtsi `s1j_enable_default` |
| **Sleep clock** | **PMK8550 GPIO5 func1**, output, input off, no pull, power source 0 (`alt_sleep_clk_default`); UEFI leaves it off | **same pinctrl in the base tree** (volcano.dtsi includes volcano-pmic-overlay.dtsi at :2896) | XM volcano-pmic-overlay.dtsi:66-79 |
| PMICs present | PMK8550 (SID 0), PMR735B (SID 5) | PMK8550 and PMR735B are in the base tree; amethyst adds PM7550BA (SID 7, OVL) and uses PMXR2230 GPIOs for keys | XM volcano-pmic-overlay.dtsi:7-10; OVL fixups |
| Apps SMMU | 0x15000000, SIDs 0x1400/0x1401 (mask 1), fastmap, non-fatal | same | OVL 10477-10495 |
| MSI | doorbell 0x17110040; SPI 0x300-0x31f rising | same | OVL |
| RPMh / cmd-db | RSC 0x17a20000 TCS +0xd00; cmd-db 0x81c60000 | same (touch already uses them) | `AmethystTouchPower.h` |
| SMEM, IPCC, AOSS | 0x81D00000, 0x405000, 0xc300000 | same | UEFI; section 2 |

### 14.2 Not confirmed for amethyst (W0 reads them)
- **WL_EN = TLMM 44** (also SW_CTRL 45, BT_EN 53). The pin is only on Nothing's BT node, and neither the Xiaomi overlay nor MiCode 4a44b8da has a WCN6750 BT node. asteroids found the firmware asserts with WL_EN low. W0 R5 reads the pin state; the owner's live DT (section 11) may name the pin.
- **The bootloader's state of PMK8550 GPIO5 and PMR735B GPIO1** (W0 R8, N3a).
- **The bootloader's SMR/S2CR for 0x1400/0x1401.** asteroids found 0x1401 in bootloader bank 70, where an SError followed a context-register write, so they re-pointed it instead (W0 R4).
- **The live mpss_mem and reserved-memory** (MiCode is the source tree, not the flashed build; section 11 pulls the live tree).
- **The firmware file names** on amethyst's modem partition (`wpss.*`, `bdwlan.*`, `regdb.bin`; W0 R6).
- **Gunyah behaviour:** asteroids found Gunyah answers SMMU accesses made with post-indexed loads with an SError. `SmmuBypass.h` uses plain LDR/STR only; our host proof checks the object code for that.

### 14.3 Hardware writes the port makes (every one listed with addresses in its stage report, approved before build)
| Write | Where | Stage | New for amethyst? |
|---|---|---|---|
| PMK8550 GPIO5: 0x40=1, 0x41=0, 0x42=5, 0x44=2, 0x46=0x80 | SPMI channel write, ppid 0x0bc | W1 | **yes**, first SPMI write command (N3) |
| PMR735B GPIO1: 0x40=1, 0x44=0x80, 0x46=0x80 | SPMI channel write, ppid 0x588 | W2 | **yes** (N3) |
| TLMM 44: io=2, then cfg=1<<9 | 0xf100000 + 44×0x1000 | W1 | new pin (touch writes TLMM 0-3, 87) |
| RPMh VRM smpb3/1/2 (mode, mV, enable) | RSC TCS 2 | W2 | same mechanism as touch's ldob13/23 |
| RPMh ARC cx.lvl/mx.lvl | RSC TCS 1 | W1 | new resources |
| AOSS QMP: load_state wpss on, WLAN PDC CPR voltage | 0xc300000 message RAM | W1/W2 | **yes** |
| SMEM items 616, 478, 479 | under TCSR mutex 3 (0x1f43000) | W1 | **yes** (first SMEM allocation) |
| IPCC send/clear client 24 | 0x405000 | W1 | **yes** |
| SCM PAS 6 init/mem_setup/auth_and_reset | SMC | W1 | same route as the zap (PAS 13) |
| Apps SMMU S2CR for 0x1400/0x1401 → pass-through bank (+ an existing SMR's S2CR if 0x1401 is in a bootloader bank, and its FSR write-1-to-clear) | 0x15000000 | W2 | touch 2a did the first kind; the re-point is **new** (N4) |
| GIC SPI 0x300+v, 16 vectors | `armcpu_spi_attach` | W3/W5 | same KPI as GPU G7 |

## 15. Licences
| Part | Licence | Notes |
|---|---|---|
| asteroids repo, `package/*` Wi-Fi files (WpssProbe, AsteroidsWifi, AsteroidsWifiFiles, Qcom*) | BSD-2-Clause-Patent (SPDX in each file; LICENSE "UniXNU contributors", "rootstockos contributors") | as ours |
| sheng files: WifiNet.cpp (ht94911/UniXNU-sheng 0215f34), SmmuBypass.h, WcnPower.h, AppsSmmuLock.h, QcomRpmh, WifiFirmware.* | BSD-2-Clause-Patent (SPDX) | |
| ShengPlatformPower.cpp | MIT | already in our package |
| `scripts/build-ath11k-wifi.py`, `build-wifi-userspace.py` | no SPDX; "sheng's ..., adapted"; covered by the repo LICENSE | |
| `drivers/Ath11kWifi` (fork of UniXNU/Ath12kWifi 5f7f5a8) | **no licence file or header** in `src/nw_*.c` and `shim/*`; upstream Ath12kWifi has none either. In asteroids it sits in-tree under the repo's BSD-2-Clause-Patent LICENSE (inference: covered by it). 4 files are tagged GPL-2.0/-only: `shim/include/linux/math.h`, `tools/prepare-cfg80211-native.py`, `tools/prepare-cfg80211-events.py`, `tools/pin-headers.sh`; the two prepare tools write GPL-2.0-only headers into generated C | N2 |
| Linux v7.0.14 (458c6079), fetched at build | ath11k: BSD-3-Clause-Clear. **mac80211 (36 files), cfg80211 (12), QMI (2), crypto (7), deps: GPL-2.0** | compiled and linked into the kernelcache (`sources.txt`); no licence gate in `fetch-sources.py` (pins and sha256 only) |
| wpa_supplicant 2.12 (sha256 08e23937...) | BSD-3-Clause | user space, in the add-on |
| FreeBSD 15.1 linuxkpi / net80211 headers (95719d8a) | BSD-2-Clause | |
| Their ath12k patches in `tools/patches/` | upstream Linux commits (GPL-2.0, as Linux) | applied to the fetched copies |

**What it means for us:**
- **Git:** never commit any Linux source, generated cfg80211 C or wpa_supplicant source; they stay fetched and pinned, as asteroids does.
- **Images:** they carry GPL-2.0 object code linked with XNU (APSL-2.0). They already stay local (milestones, trust bundle), and this makes that a hard rule for Wi-Fi images.
- **The driver:** referenced as a pinned submodule, not copied into our BSD repo, until its licence is stated (N2).

## 16. README credits to add (Credits section, when W2 or later lands)
- **filipnavara/UniXNU-asteroids** (Filip Navara and contributors): the WCN6750 Wi-Fi port (WpssProbe, AsteroidsWifi, `drivers/Ath11kWifi`, build scripts), the board findings we reuse (sleep clock, WL_EN, DMA window below 4 GiB, SMMU stream re-point, group-frame IV fix), and the Qcom SCM/MDT/SMEM/SMP2P/QMP/GLINK/QRTR stack (with rootstockos/UniXNU-asteroids).
- **sheng (ht94911/UniXNU-sheng):** WifiNet.cpp (en0, Apple80211), the WifiProbe model, SmmuBypass, WcnPower, QcomRpmh, the Wi-Fi build and userland scripts.
- **UniXNU/Ath12kWifi:** the runtime that Ath11kWifi forks.
- **Linux** ath11k, mac80211, cfg80211 and QMI (fetched at build: BSD-3-Clause-Clear and GPL-2.0); **wpa_supplicant/hostap** (Jouni Malinen and contributors, BSD-3-Clause); **FreeBSD** linuxkpi/net80211 headers.
- **Luca Weiss:** the WCN sleep-clock finding (Fairphone 6, same SoC), credited in asteroids' source.
- **Xiaomi (MiCode/kernel_devicetree):** the Volcano device tree used for the board map.
- HakiOS stays credited as a design reference only if any of its ideas end up in our code; nothing is copied (decision 3).

## 17. Decisions for you (2026-12-03 rewrite; recommendation first)
- **N1. Base.** Port the asteroids path whole: WpssProbe, AsteroidsWifi, Ath11kWifi with ath11k's own QMI WLFW, WifiNet, wpa_supplicant.
  - This **replaces decision 4** (own WLFW) and widens decision 3 (asteroids for all stages, not only W0-W2).
  - Alt: keep the old plan (own WLFW, HakiOS-style supplicant), which is far more new code.
- **N2. Licence handling.** Reference `drivers/Ath11kWifi` as a submodule pinned to filipnavara's commit (not copied). Fetch Linux, wpa_supplicant and FreeBSD at build time as they do, never in git. Keep Wi-Fi images local only. Ask filipnavara (issue or PR comment, by you) for an SPDX line for `drivers/Ath11kWifi`.
  - Alt: copy it now under their repo LICENSE.
  - Alt: drop the GPL mac80211/cfg80211 for HakiOS-style replacements (weeks of work).
- **N3. PMIC writes** (decision 6 asked for this approval after W0).
  - (a) Now: add PMK8550 GPIO5 and PMR735B GPIO1 to W0's R8 read list.
  - (b) After W0: allow the 8 SPMI register writes in section 14.3 (sleep clock in W1, S1J in W2), exactly the asteroids values, read back and logged.
  - Both are proven necessary on this SoC: without the sleep clock the firmware asserts in scans, and without S1J the first vdev fails.
- **N4. SMMU re-point.** If W0 shows 0x1401 in a bootloader bank, allow W2 to point that exact SMR's S2CR at the shared pass-through bank and clear the old bank's FSR (asteroids' fix). The write list is shown to you before the W2 build.
  - Alt: stop W2 there and plan separately.
- **N5. Userland for 17.** Build wpa_supplicant 2.12 (`-Dsheng`) for iOS 17 arm64e into the add-on's `wifi-bin/`, with a launchd-cache job and a 10063 port of the `/usr/libexec` overlay patch. This means an add-on rebuild with a new trust-cache entry.
  - Alt: an in-kernel WPA2 4-way (HakiOS design, no new executable), which is new code.
- **N6. MAC.** Use the firmware-reported MAC; if none, derive it from `/chosen/unique-chip-id` as asteroids does (stable per device). Read `wlan_mac.bin` only if W0 finds it on the modem FAT. This **amends decision 8**.
- **N7. Firmware fallback.** Keep decision 2 (read in place from `modem`). Allow asteroids' Data-volume fallback (`/private/var/firmware/ath11k/WCN6750/hw1.0`) only for files the modem partition lacks (for example `regdb.bin`), placed by you, never in git.
  - Alt: no fallback; W2 stops if a file is missing.

Unchanged: decisions 1, 2, 5, 7, W0-1..3, and the build gate (nothing is built until G7f-2 passes).

## 18. What I did not do (rewrite)
- No build, no chain run, no phone command, no image.
- Nothing pushed. The GPU/G7f and engine work trees were not touched; only `PLAN-wifi.md` is committed.
- No compile check of the asteroids code against 10063 (that is W0 host work).
- The 21H461 Apple80211 layouts are not measured.
- asteroids' `logs/wifi91` was not read (not in git).
- The amethyst live DT is still not pulled (section 11 commands, yours to run).

## 19. Owner decisions on N1-N7 (2026-12-03): all as recommended
| # | Decision | Effect |
|---|---|---|
| N1 | **Port the asteroids path whole** (WpssProbe, AsteroidsWifi, Ath11kWifi with ath11k's QMI WLFW, WifiNet, wpa_supplicant) | Replaces decision 4 (own WLFW); decision 3 widens to asteroids for every stage |
| N2 | **`drivers/Ath11kWifi` as a submodule pinned to filipnavara's commit, not copied**; Linux, wpa_supplicant and FreeBSD sources fetched at build time, never in git; Wi-Fi images local only | The owner asks filipnavara for an SPDX line for `drivers/Ath11kWifi` |
| N3a | **PMK8550 GPIO5 (ppid 0x0bc) and PMR735B GPIO1 (ppid 0x588) join W0's R8 read list** (read protocol only, registers 0x08/0x40/0x41/0x42/0x44/0x46) | Part of the W0 build |
| N3b | **The 8 SPMI register writes of section 14.3 are allowed only after W0 confirms both pins** (APID found, register state read and logged) | If W0 cannot read a pin, its writes stay forbidden and the plan returns to the owner |
| N4 | **W2 may re-point a bootloader-held 0x1401 SMR to the shared pass-through bank and clear the old bank's FSR**, only if W0 shows that state | The exact write list is shown to the owner before the W2 build |
| N5 | **wpa_supplicant 2.12 (`-Dsheng`) for iOS 17 arm64e in the add-on's `wifi-bin/`**, a launchd-cache job, a 10063 port of the `/usr/libexec` overlay patch | The add-on is rebuilt with a new trust-cache entry in W4 |
| N6 | **MAC from the firmware; fallback derived from `/chosen/unique-chip-id`**; `wlan_mac.bin` only if W0 finds it on the modem FAT | Amends decision 8 |
| N7 | **Firmware read in place from `modem` (decision 2); the Data-volume fallback only for files the modem lacks**, placed by the owner, never in git | |

**Build gate (unchanged):** nothing is built until G7f-2 passes on hardware.

## 20. Order and upstream refresh (owner, 2026-12-09)
- **Order:** after G7f-2 (icon fix if simple, then touch preset), alternate Wi-Fi and G8: **W0** → G8a → **W1** → G8b → **W2** → G8c → **W3** → G8d → **W4** → **W5** (sub-stages as needed).
- **Upstream refresh (2026-12-09, before W0):** ~/unixnu/.scratch/wifi2/fn-asteroids fast-forwarded 73838fd → 699a7b7 (25 commits; new branches audio-27, bluetooth-27 fetched, not used). Wi-Fi commits to fold into the port:
  - 7edcfb9: xnu patch that posts large Wi-Fi kernel events (board-wifi-large-kernel-events.patch, 22 lines).
  - 2a697e5: WCN6750 firmware crash investigation (wal_rx_fill_remote_pkt; nw_debug.c).
  - 474d82e, 9f08c3c, 210679e: WPSS restart after a firmware crash, with GLINK edge indices reset and the association dropped (not restored).
  - dc9a69a: passive scan leaves ssids NULL.
  - Touched: nw_wifi.c (+143), AsteroidsWifi.cpp (+177), WpssProbe.cpp (+297), new tools/prepare-ath11k.sh, build-wifi-userspace.py, wifi_entry_points.py.
  - W0's host port takes 699a7b7 as its base. The WPSS-restart path is W2+ material: our W1/W2 should keep upstream's restart hooks rather than write our own.

## 21. W0a built (2026-12-09): read-only detection, split from W0b
**Owner (2026-12-09):** start W0 from filipnavara 699a7b7. Detection only: no PMIC write, no firmware load, no WPSS boot. Confirm the WCN6750/icnss2 nodes, the WPSS remoteproc, and the pins/regulators N3b depends on; log what exists.

**Split:**
- **W0a** (this image): the hardware-state reads.
- **W0b** (later, its own boot): the modem-partition FAT listing, the wpss.mdt parse and the firmware SHA-256 pins (R6/R7). The owner's §11 listing does not exist yet, so there is nothing to pin against. W0b also takes the host-side work: compile asteroids against 10063, the Apple80211 layouts, and the Ath11k host tests.

**Host-side confirmation (no phone):** amethyst live.dtb (the DTBO) has the icnss2 node `qcom,wcn6750`:
- `qcom,rproc-handle` → `wpss_pas` (the WPSS remoteproc);
- `qcom,wlan-msa-fixed-region`;
- `qcom,icnss_cdev1/2`;
- `qcom,smp2p-wpss` with the `wlan` in/out entries (§14.1).

Our own ADT (hardware.dtb, 2.9 KB) has no Wi-Fi nodes, so the runtime probe reads the hardware instead.

**Image boot-m5-w0.img** = G7f-2t + `amethyst-wifi=1` (cmdline 871 B).
- scripts/log/AmethystWifiW0.cpp (+ AmethystWifiW0.h) runs in the touch archive (touch-build-w0), as one thread 60 s after the touch start. It reads:
  - **R1 SMEM** (0x81d00000 + 2 MiB, read-only map): TOC; the APPS/WPSS (0/13) and global partitions; items 478/479/480/616/617; the SMP2P 617 header and every entry. "slave-kernel" is decoded as fatal/ready/handover/stop-ack, i.e. whether WPSS ran this power cycle.
  - **R2 cmd-db:** cx.lvl, mx.lvl, xo.lvl, lcx.lvl, lmx.lvl, smpb1-3, smpj1 (the icnss2 rails), as address/levels.
  - **R3 AOSS QMP RAM:** magic, version, the up words.
  - **R4 apps SMMU:** every SMR matching 0x1400/0x1401, with its S2CR and bank (SCTLR, CBAR, TTBR0, FSR), plus the free SMRs.
  - **R5 TLMM** 44/45/53: config and in/out, decoded.
  - **R8 SPMI**, read protocol only: the APID map finds PMK8550 GPIO5 (ppid 0x0bc) and PMR735B GPIO1 (ppid 0x588); registers 08/40/41/42/44/46 are read and decoded (en/mode/func/level/pull/vin). That is 12 observer read commands, the only stores.
- **Proofs:**
  - check-wifi-w0.c under ASan: SMEM synthetic tables (uncached/cached, missing, corrupt canary, bad TOC/partition), SMR match, decoders. 6 mutants: 5 caught, 1 equivalent (the unreachable `at != end`).
  - W0 object: no UFS/SMEM-alloc/RPMh-send/IPCC/SCM imports, and exactly one `dsb sy` store site (the observer command).
  - Every other window is mapped kIOMapReadOnly.

**PASS:**
- check PASS: every `AMETHYST WIFI: w0` row present, both pins with an APID, `verdict=1`, `mmio_stores=0 spmi_read_cmds=12`, no SPMI rc -5/-110;
- the G7f-2t rows unchanged;
- home screen as in G7f-2t.
- N3b's writes stay forbidden until both pin rows are read and the owner reviews them.

**Icon re-check at W3 (owner, 2026-12-09):** G7f-2t showed lsd waiting for `IOServiceMatched IONetworkController` (PLAN-gpu-G7f.md §61). When W3 brings up en0, check the home-screen icons and lsd's `amethyst-mig-match` / mig-deny lines (keep amethyst-exc-log=15 in W3):
- icons present → no stub is needed;
- still absent with en0 up → plan the icon fix from what lsd then asks for.

## 22. W0a booted (2026-12-09): check code 1, 0 resprings, BB 11 / SW 14, phone as G7f-2t
Log: logs/m5-wifi-w0/untagged-3879edae. The survey ran at 109 s, took 8 ms, `verdict=1 reads=35259 mmio_stores=0 spmi_read_cmds=6`.

**The check failed on two expects.** The PMR735B row was skipped, so 6 commands ran instead of 12. The probe also gave `verdict=1` for a skipped pin; W0b scores a skipped pin as a negative verdict.

| Read | Result | Meaning |
|---|---|---|
| PMK8550 GPIO5 (ppid 0x0bc) | apid 22 (unique), rc 0: sts 80 mode 00 vin 00 pull 04 out 00 en 80 | Enabled, input with 10 µA pull-down, normal source: the sleep clock is **not driven** to the WCN yet. |
| PMR735B GPIO1 (ppid 0x588) | **two APID-map entries**: skipped, no read | Not a hardware fault. The arbiter keeps one APID per owner EE. asteroids picks by the ownership table (cnfg 0xc42d000 + 4×apid, bits 2:0 == apps EE 0), else the first; W0a refused instead. |
| SMEM | TOC v1, 15 entries; APPS-WPSS and global partitions ok; 478 = 32 B, 479 = 16 KiB present; 480, 616, 617 absent | 617 absent: **WPSS did not run** this power cycle. 478/479 already exist (bootloader or a warm boot), so W1 must look an item up before allocating it and must not assume it is absent. |
| cmd-db | cx.lvl 30000/12, mx.lvl 30010/15, xo.lvl 300d0/4, lcx 30030/7, lmx 30040/7, smpb1 40000, smpb2 40100, smpb3 40200; smpj1 absent | Every RPMh resource W1/W2 vote on exists. S1J is not an RPMh rail, which matches the GPIO switch. |
| AOSS | magic 4d41494c, ver 1, link words ffff | QMP message RAM is live. |
| SMMU | 0x1400 and 0x1401: no SMR (unrouted); 114 SMRs, 72 banks, 109 free | W2 needs a new SMR+S2CR. No bootloader bank to re-point, so the N4 case doesn't arise. |
| TLMM 44/45/53 | all GPIO function 0, input, pull-down, low | WL_EN is low: the WCN is held off, as expected before W1. |

**N3b (writes allowed only after W0 confirms both pins): NO-GO as a whole.**
- **PMK8550 GPIO5** (W1; 0x40=1, 0x41=0, 0x42=5, 0x44=2, 0x46=0x80): the data supports these writes.
  - The APID is unique and the read is clean.
  - 0x41 and 0x46 already hold their targets.
  - 0x40 (input → output), 0x42 (pull-down → none) and 0x44 (normal → source 2, the clock) are the real change.
- **PMR735B GPIO1** (W2; 0x40=1, 0x44=0x80, 0x46=0x80): unread, so forbidden. The two APIDs make the write target (which channel) unresolved.

**Next:** W0b, read-only, one boot.
- Log both 0x588 entries (raw map word, ownership-table owner). Pick as asteroids does (owner == EE 0, else first) and read the 6 registers through it.
- Score a skipped pin as a negative verdict.
- Then the firmware listing and hash pins: modem partition FAT, wpss.mdt parse, SHA-256 (R6/R7).
- N3b is decided again on W0b's 0x588 row. After W0b: G8a.

## 23. Firmware listing (owner's Android, 2026-12-09): the §11 input for W0b
- **Partition:** `/dev/block/sde6`, vfat, mounted read-only at /vendor/firmware_mnt. The Wi-Fi files are in `image/qca6750/`. Bluetooth is separate (sde7, not needed).
- **Pins:** configs/wifi-fw-pins.txt (68 files: sha256, size, name). Raw outputs: ~/unixnu/fw-listing-android.txt, ~/unixnu/fw-hashes-android.txt.
  - WPSS: wpss.mdt (4844 B), wpss.b00-b10 and b12 (no b11; b06 = 6.06 MB is the main segment), wpss.qdb.
  - regdb.bin and regdb_xiaomi.bin: same size (24278 B), different hashes.
  - 52 bdwlan.b* (3.07 MB in all). The board ID picks one at W1 (from the WCN over QMI), so W0b pins all of them.
- **W0b check:** read the FAT on the modem/firmware LUN read-only, list `image/qca6750`, hash every file and compare against the pins. Parse wpss.mdt: its program headers must match the b-files present (b11 expected non-loadable), and its hash segment is reported.

## 24. W0b built (2026-12-09): pins first, then the firmware FAT, read-only
**Owner (2026-12-09):**
- Separate pin_verdict and fw_verdict; a FAT failure must not touch pin_verdict, and N3b is decided on pin_verdict alone.
- FAT on sde6, read-only through the existing UFS read path, every read bounded; a corrupt FAT gives fw_verdict 0, never a hang.
- No UFS write. The only store site is still the SPMI read command.
- Pins run first.
- Host-test the FAT reader and the mdt parser under ASan.

**Image boot-m5-w0b.img** = G7f-2t + `amethyst-wifi=2` (cmdline 871 B; touch archive touch-build-w0b). One thread, 60 s after the touch start:
1. **Pins.** For ppid 0x0bc and 0x588, every APID-map candidate is logged with its ownership-table owner (cnfg 0xc42d000 + 4×apid, bits 2:0). The pick follows asteroids 699a7b7: owner == apps EE 0, else the first. Six registers per pin.
   - Row: `w0 pin_verdict=<0|1> pins=n/2 spmi_read_cmds=N`. 1 needs both pins rc 0 and 12 commands.
   - The overall verdict is now negative (-304) when a pin isn't read.
2. **The W0a reads** (SMEM, cmd-db, AOSS, SMMU, TLMM), unchanged.
3. **Firmware:**
   - The GPT of UFS LUN 4 gives entry 6 (sde6, name logged); its size must be ≤ 4 GiB. Then mount the FAT12/16/32 and open `image/qca6750`.
   - For each of the 68 pins: present, size equal (a larger file is never read), and SHA-256 equal (kernel SHA256_*).
   - wpss.mdt: ELF program headers vs wpss.bNN. Each segment's p_filesz must equal its file's size, an empty segment must have no file, and a hash segment must exist.
   - Rows: `w0b fw part ...`, up to 24 `w0b fw <name>: <what>` notes, then `w0b fw_verdict=<0|1> ... ufs_reads=N t=..`.
   - Finally `w0b done pin_verdict=.. fw_verdict=..`.
- **Bounds (AmethystWifiFat.h):**
  - a directory: ≤ 64 clusters, ≤ 16384 entries, ≤ 128 collected;
  - a file chain: exactly ceil(size/cluster) clusters, then end of chain;
  - every cluster in range and every offset inside the partition;
  - path depth ≤ 4;
  - the whole firmware part: ≤ 20000 UFS read commands and ≤ 90 s, otherwise fw_verdict 0.
- **UFS:** the new export `native_ufs_lun_read` (drivers/ShengUfs/NativeUfs.cpp) is READ(10) through `hostRead4k` only, ≤ 64 blocks per call, with no window and no write path.
- **Proofs:**
  - check-wifi-fat.c (ASan/UBSan) on mtools-made FAT16 (512 B sectors, 4 KiB clusters) and FAT32 (4 KiB sectors) images holding every pinned name and size. It covers:
    - the baseline (68/68, mdt 13 phdrs, hash segment b01, one extra file);
    - the real pins against dummy contents (68 hash mismatches, 0 size mismatches);
    - chain loop, out-of-range, truncated, free and over-long chains;
    - a size above the pin (never read);
    - a looping directory;
    - three boot-sector breaks, a partition shorter than the volume, a missing directory;
    - 150 random metadata damages per image (all end, verdict 0/1 only);
    - mdt and GPT unit cases.
  - Mutants: 6/8 caught at once; the size guard was caught after a direct unit case. The other 2 are redundant guards (the entry bound and the next-loop range check catch the same faults).
  - W0 object: UFS import = native_ufs_lun_read only, exactly one `dsb sy` store site. The builder checks native_ufs_lun_read's body calls only hostRead4k. The pins header is generated from configs/wifi-fw-pins.txt and checked current.
- **Check:** PASS needs pin_verdict=1 and the fw rows present; fw_verdict's value is reported, not required.

## 25. W0b booted (2026-12-09): Wi-Fi rows PASS; check FAIL only because the RTC restarted
Log: logs/m5-wifi-w0b/untagged-2cb382e3 (owner's app bundle unixnu-logs-20261209-152928). Booted with --offset; the probe ran at 99 s. 1 respring at about 289 s = KB-1 (DeviceLost).

- **Pins (pin_verdict=1, 12 SPMI read commands, mmio_stores=0):**
  - **PMK8550 GPIO5** (ppid 0x0bc): one candidate, apid 22 (map 0100bc00), owner 0. Registers sts/mode/vin/pull/out/en = `80 00 00 04 00 80`: enabled, input, 10 µA pull-down, normal function. Same as W0a.
  - **PMR735B GPIO1** (ppid 0x588): two candidates:
    - apid 56, map 01058800, owner 0 (apps). Picked, as asteroids picks.
    - apid 307, map 00058800, owner 4 (another EE).
    - Registers `80 01 01 04 00 80`: enabled, output, vin 1, pull 4, normal function, level 0. This is the devicetree's `s1j_enable_default` (output-low), so S1J is off.
- **W0a reads:** unchanged from §22 (SMEM 478/479 present, 616/617 absent; cmd-db rails; AOSS live; 0x1400/0x1401 unrouted; TLMM 44/45/53 low).
- **Firmware (fw_verdict=1):** sde6, `image/qca6750` holds 76 entries; 68/68 pins match (size and SHA-256); 8 extras (Data.msc, 6 bd_*.elf, qdss_trace_config.cfg); wpss.mdt ok, 13 phdrs, 12 files, hash segment 4376 B; 868 UFS reads in 141 ms.
- **Check FAIL:** only `(clock set)` and `(offset ...` are missing, and `below the learned floor` is present. "RTC: counter 3291 below the learned floor 344898: the RTC restarted". W0a, about an hour earlier, read 341592, so the PMIC RTC restarted from 0 in between, about 55 min before this boot. The guard refused the offset as designed. The empty `tag=` in header.txt is normal: boot_progress_tag() is a stand-in that returns "", and every log since touch1a is untagged.
- **N3b go/no-go:** both pins are read, and both APIDs have a unique apps-EE owner. **N3b is GO for a plan** (§26). No write was built.
- **Milestone w0b-wifi-detect:** HELD. The tool needs a PASS stamp; the expect lines are not weakened. To fix: one stamped boot of the same image, then `rtc-learn.py --save`, check, milestone (the G7f-2c-2 → G7f-2b precedent).

## 26. N3b plan: the first SPMI writes (not built; owner reviews)
**Scope:** PMK8550 GPIO5 only, the WCN sleep clock. S1J (PMR735B GPIO1) stays read-only until W2 (see 26.6). A new `amethyst-wifi=3` mode in the W0 thread (W0b image plus the writes): the W0b pins and reads run first, then this sequence, then the firmware part is skipped (already proven).

### 26.1 Target, from the W0b log and asteroids 699a7b7
- ppid 0x0bc (SID 0, peripheral 0xbc = GPIO5), **apid 22**, owner 0, the only map candidate.
- **Write channel** (new map, one 4 KiB page, nothing else): chnls 0xc500000 + 0x1000×22 = **0xc516000**.
  - Store WDATA0 (+0x10) = value, then CMD (+0x00) = `(0 << 27) | (reg << 4) | 0` (EXT_WRITEL, 1 byte).
  - Poll STATUS (+0x08) for DONE bit 0, with errors in bits 1-3.
  - This is exactly asteroids `br_write8` (BootResetCore.h:64) and mainline spmi-pmic-arb v7 (`0x1000*apid` RW channel, v2+ command format).
- **Read-back** through the existing observer path, which W0a/W0b proved: 0xc440000 + 0x20×apid, EE 0.

### 26.2 Writes (asteroids `sleepClock()`, AsteroidsWifi.cpp:449-454, values = devicetree `alt_sleep_clk_default`)
| # | Reg | Meaning | W0b value | Write | Changes? |
|---|---|---|---|---|---|
| 1 | 0x40 MODE_CTL | 0 input → 1 output | 00 | 01 | yes |
| 2 | 0x41 DIG_VIN_CTL | voltage source 0 | 00 | 00 | no (already) |
| 3 | 0x42 DIG_PULL_CTL | 4 (10 µA down) → 5 none | 04 | 05 | yes |
| 4 | 0x44 DIG_OUT_SOURCE_CTL | normal → func1 (the 32 kHz clock) | 00 | 02 | yes |
| 5 | 0x46 EN_CTL | bit 7 enable | 80 | 80 | no (already) |

- Order: 0x40, 0x41, 0x42, 0x44, 0x46, as asteroids.
- **Decision D1:** send all 5 writes as asteroids does (recommended: the exact sequence W1 will use; 2 are no-ops), or only the 3 changing ones.
- During #1→#4 the pin drives low for microseconds. That's harmless: the WCN is unpowered (TLMM 44 WL_EN low).

### 26.3 Order and gates
1. **Precondition:** the W0b read of apid 22 must equal `80 00 00 04 00 80` exactly, with one candidate and owner 0. Otherwise no write: verdict -310 and the reason logged.
2. Each write is followed by a read-back of the same register, then 0x08 status:
   - the read-back must equal the value written;
   - STATUS must be DONE with no error bits;
   - polls are bounded, 1000 × 1 µs.
   - Any failure stops the forward writes, gives verdict -311 (status error), -312 (timeout) or -313 (read-back mismatch), and goes straight to the revert.
3. After the last write: all 6 registers again, which must read `80 01 00 05 02 80`.
4. **Hold** 10 s. A 0x08 read at 1 s and at 10 s must still read 80. (**Decision D2:** hold time; recommended 10 s.)
5. **Revert:** writes in reverse order, back to W0b's values, each with a read-back: 0x44=00, 0x42=04, 0x40=00 (plus 0x41/0x46 rewritten to 00/80 if D1 = all 5).
6. **Final:** all 6 registers must equal the precondition `80 00 00 04 00 80`. Row: `n3b verdict=<1|neg> writes=N reverts=N read_cmds=N left=<as-found|SET>`.
- **Decision D3:** revert at the end (recommended: the PMIC keeps GPIO state across a warm reset, so the next boot finds the state W0b saw, and W1 redoes the writes before the WPSS starts as asteroids does), or leave it set.

### 26.4 Revert path and worst case
- **Failed revert:** the pin stays in the written state, which is the configuration Android's pinctrl applies at every boot (`alt_sleep_clk_default`). The phone's daily state, not a new one. Recovery: booting Android re-applies the same state, and a power-off/cold boot also resets the PMIC GPIO block. The row says `left=SET` and the verdict is negative. Nothing else is touched.
- **Never written:** S1J (PMR735B GPIO1), any other ppid or APID, any register outside 0x40-0x46, any apid with owner ≠ 0, apid 307.

### 26.5 Guard and proofs (before the image)
- **AmethystSpmiWrite.h:** one write function with a fixed allow-list of (ppid 0x0bc, apid 22, reg, value) entries: the forward set plus the revert set, at most 10. Any other tuple is refused before a store and counted (`refused=N`, must be 0).
- **Host test** (ASan) on a software arbiter model, as asteroids' BootResetCore host test does:
  - happy path;
  - DONE never set (timeout);
  - each error bit;
  - read-back mismatch at each step, which must revert exactly the writes made;
  - precondition mismatch, which makes 0 writes;
  - a second candidate with owner 0;
  - owner ≠ 0;
  - mutants (drop the read-back, drop the revert, widen the allow-list) must be caught.
- **Object check:** the W0 object has exactly two store sites, the observer command (existing) and the channel write (new, WDATA0 + CMD). The channel map is one page at 0xc516000. Store count ≤ 10 write commands. The chain gate `test --full --no-cache` must pass before boot-cmd.
- **Stage n3b in stages.toml:**
  - expect: the precondition row, 5 (or 3) `n3b write` rows with read-back ok, `n3b set 80 01 00 05 02 80`, `n3b reverted 80 00 00 04 00 80`, `n3b verdict=1 ... left=as-found refused=0`, plus the W0b pin rows;
  - forbid: `n3b verdict=-`, `left=SET`, `refused=` other than 0, plus the existing forbids.

### 26.6 Why S1J is not in N3b
- asteroids drives S1J high only after voting smpb3/smpb1/smpb2 (`voteVrms` then `enablePaSupply`, AsteroidsWifi.cpp:944), and icnss2 enables vdd-ipa-2p2 last.
- Turning on the 2.2 V PA supply before the core rails could back-power the WCN. The write itself would be a single change (0x44 00→80; mode and enable already set).
- §14.3 already places it in W2 with the VRM votes.
- **Decision D4:** keep S1J for W2 (recommended), or add a short pulse test to N3b.

### 26.7 Before boot
The w0b milestone (stamped boot) comes first, so N3b's log can carry the clock lines and pass the check.

## 27. N3b built (2026-12-09): owner decisions D1-D4 as recommended
**Owner (2026-12-09):**
- D1: all 5 writes, asteroids order.
- D2: 10 s hold.
- D3: revert at the end.
- D4: S1J stays in W2.
- Skip the stamped W0b re-boot: N3b is booted stamped and covers W0b (full W0/W0b survey before the first write).
- Wi-Fi stage timing: pass = the stage's done line + check PASS, with no 300 s GPU soak (G8 keeps it).

**Image:** boot-m5-n3b.img bdd258d8 = W0b + `amethyst-wifi=3` (cmdline 871 B; touch archive touch-build-n3b; GPU archive G7f-2k).
- **Code:**
  - scripts/log/AmethystSpmiWrite.h: the engine, pure C.
  - AmethystWifiW0.cpp mode 3: runN3b after `w0b done`; chnWrite is store site 2, on a single RW map of 0xc516000.
  - Final line: `AMETHYST WIFI: n3b done verdict=.. pin_verdict=.. fw_verdict=.. left=.. spmi_cmds=.. t=.. ms (safe to shut down)`.
- **Gates, as listed in §26:**
  - pre state exactly `80 00 00 04 00 80`, one candidate, owner 0, apid 22, pin_verdict 1;
  - read-back + 0x08 after every write;
  - stop + revert on mismatch, error or timeout (1000 polls);
  - allow-list of 8 tuples (ppid 0x0bc / apid 22 only), ≤ 10 write commands;
  - set-state read, 10 s hold, revert, final read.
- **Proofs (build-gpu-n3b.py):**
  - check-wifi-n3b.c: 17 scenarios on a model arbiter;
  - 13/13 mutants caught;
  - source proof (3 writable maps, chnWrite only via An3bIo, 2 str sites);
  - object proof (2 `dsb sy` sites, UFS import native_ufs_lun_read only);
  - W0b's tests.
- **Stage n3b:** boot stamped. The expects are the exact n3b lines (REPORT-boot-m5-n3b-2026-12-09.md), with no t=300 s lines. Forbids: n3b failure words, `left=SET`.
- **Stage w0b:** its t=300 s expects were dropped too (the Wi-Fi timing rule). Its log still fails only on the RTC lines.
- **Done line:** about 110 s of uptime (W0 thread at about 99 s, plus about 0.2 s, plus the 10 s hold). Safe to shut down 3 min after `fastboot boot` returns.

## 28. N3b booted (2026-12-09): PASS
Check PASS, 0 resprings. All 10 writes and 5 reverts read back exactly, the hold held, `left=as-found`, done at 121.9 s. RTC re-learned. The first SPMI write path (RW channel 0xc516000, EXT_WRITEL) works on this phone. Details: REPORT-boot-m5-n3b-2026-12-09.md. Next: W1 plan (§29).

## 29. W1 plan: WPSS up and WLFW visible (not built; owner reviews)
**Goal** (§5 W1, asteroids `wifi=2`, filipnavara 699a7b7 `WpssProbe.cpp` start()/startGlink() + AdspProbe.cpp's `asteroids_remote` helpers):
- authenticate and start the WPSS (PAS 6);
- see it ready;
- open GLINK IPCRTR and QRTR;
- log the service list, WLFW = service 69.
- **Not in W1:** no WCN supplies (W2), no S1J (D4), no SMMU route, no ath11k, no interrupt attach.

**Image:** N3b's survey path (`amethyst-wifi=4`): W0b survey, then the W1 sequence, then `AMETHYST WIFI: w1 done ...`. Boot --offset (RTC re-learned at N3b).

### 29.1 Order and every write (addresses from §14.1, W0a/W0b reads, asteroids 699a7b7)
| # | Step | Writes (where) | Pre-state gate (from the survey; else stop before the step) | Read-back / success |
|---|---|---|---|---|
| 1 | Sleep clock (N3b's 5 SPMI writes, **kept**, no revert) | SPMI RW channel 0xc516000 (apid 22): 0x40=01 0x41=00 0x42=05 0x44=02 0x46=80 | pin reads `80 00 00 04 00 80`, one apid, owner 0 (as N3b) | each read-back; set state `80 01 00 05 02 80` |
| 2 | WL_EN high (TLMM 44) | 0xf12c000: in/out +4 = 2 (level first), then cfg +0 = 0x200 (GPIO, output, 2 mA, no pull); 50 ms settle | g44 reads `00000001/00000000` (input, pull-down, low) | cfg 0x200, out bit 1 |
| 3 | SMEM items under TCSR mutex 3 | mutex 0x1f43000 (+0 = 1 lock, read back 1; 0 unlock; ≤ 1000 × 10 µs); allocate **616** (SMP2P out, apps→WPSS partition); 478/479 found existing at W0b and reused (`Exists` = 0, as asteroids) | APPS-WPSS partition ok; 617 absent (WPSS not running: asteroids refuses -114 if it runs) | qcom_smem_find returns the item |
| 4 | SMP2P out entries in 616 | master-kernel, wlan, wlan_soc_wake, wlan_ep_power_save (all 0) | item 616 empty/new | entries read back |
| 5 | IPCC client 24 | 0x405000: RECV_ENABLE (24,0) SMP2P and (24,2) GLINK; SEND (24,0) once | none | — |
| 6 | AOSS QMP | message RAM 0xc300000 link/channel handshake, then `{class: image, res: load_state, name: wpss, val: on}`; doorbell = IPCC SEND to the AOP client, signal GLINK_QMP | magic 4d41494c ver 1 (W0b) | AOP takes it within 1 s |
| 7 | ARC proxy votes | RSC 0x17a20000 TCS **1** (+0xd00): cx.lvl 0x30000 and mx.lvl 0x30010 at level 384 (TURBO) | cmd-db has both (W0b) | TCS idle within 100 ms |
| 8 | PAS 6 | SCM: init_image(6, metadata PA), mem_setup(6, 0x9bb00000, 0x1900000), auth_and_reset(6); the segments copied into the carveout 0x9bb00000 + 0x1900000 (the PIL region) between mem_setup and auth | every wpss.* file's SHA-256 equal to its W0b pin (configs/wifi-fw-pins.txt) **before** any SCM call; carveout below XNU's DRAM (DarwinBoot gives XNU only above 4 GiB; refused if the range is XNU-managed) | each SCM x0 = 0 |
| 9 | Ready | none (reads item 617 slave-kernel: ready bit 1, fatal bit 0) | — | ready ≤ 5 s, time logged (asteroids 50-60 ms) |
| 10 | GLINK + QRTR | items 478 (desc, 32 B) / 479 (TX FIFO); channel IPCRTR (intents 0x800×5…); QRTR hello; IPCC SEND (24,2) per kick | ready seen, no fatal | IPCRTR up; service list logged; WLFW 69 with instance |

### 29.2 Reused code
- **asteroids pure C, ported with provenance lines:** QcomSmem.c (alloc), QcomSmp2p.c, QcomQmp.c, QcomGlink.c, QcomQrtr.c, QcomMdt.c, QcomScm.h; our QcomRpmh.c (already in the touch archive).
- **Ours:**
  - the W0b FAT reader (native_ufs_lun_read, read-only) for wpss.mdt/bNN;
  - AmethystSpmiWrite.h, with a W1 allow-list = N3b's 5 forward tuples (no revert tuples);
  - the G5f SCM PAS guard style (AmethystGpuG5f.h: fixed call list, argument checks).
- **No `asteroids_remote` thread:** W1's own thread owns IPCC, AOSS, TCS 1 and the SMEM mutex. Nothing else of ours touches them; touch uses TCS 2 once at boot and is done 60 s earlier.

### 29.3 Stops and the no-shutdown rule (decision 7)
- Any gate failing stops before its step, with `w1 stop step=N reason=...`.
- Steps already done are **left**, as asteroids leaves them: no PAS shutdown, no un-vote, no `load_state off`.
- **PAS shutdown is not reachable:** the SCM allow-list holds only is_call_avail, init_image, mem_setup and auth_and_reset for PAS id 6. A symbol/constant proof checks that no PAS_SHUTDOWN (0x06) call site exists. asteroids' three shutdown calls are removed (WpssProbe.cpp:432's equivalent in start(), AdspProbe.cpp:723/727 in pasBoot).
- **No ready / fatal:**
  - read the crash reason (SMEM item 421 in the WPSS or global partition);
  - log `DSP STATE UNKNOWN`;
  - leave everything as it is, with no retry loop (asteroids retries the firmware open 7 times with pauses; W1 opens once).
- Every wait has a count and a clock bound. The W1 thread never blocks touch, GPU or the display.

### 29.4 Log and pass (Wi-Fi timing rule)
- **Rows:** one per step:
  - `w1 sleepclk ...`;
  - `w1 wlen cfg=.. io=.. -> ..`;
  - `w1 smem 616 rc=.. 478=.. 479=..`;
  - `w1 smp2p out entries=4`;
  - `w1 ipcc ...`;
  - `w1 qmp load_state wpss on rc=..`;
  - `w1 arc cx/mx 384 rc=..`;
  - `w1 pas init=x0 setup=x0 load=KiB auth=x0`;
  - `w1 ready ms=..`;
  - `w1 glink ...`;
  - `w1 qrtr services: ...`.
- **Watch:** 60 s after ready: fatal bit, item 617 state, and SPI 579 pending (GICD_ISPENDR read) once a second.
- Then `AMETHYST WIFI: w1 done verdict=.. ready_ms=.. wlfw=<instance|-> fatal=0 t=..`.
- **PASS:**
  - every SCM result 0;
  - ready;
  - IPCRTR up;
  - WLFW 69 announced;
  - no fatal and 579 quiet in the watch;
  - done line + check PASS.
- **Done line:** about 99 s (survey) + about 1-2 s (firmware read ~6.5 MB + hashes + PAS) + up to 5 s ready + 60 s watch ≈ **170 s of uptime**. Shut down from 5 min after boot.

### 29.5 Proofs before the image
- Host tests (ASan/UBSan):
  - SMEM alloc on a synthetic partition (new item, existing item reused, corrupt, full) under a model mutex;
  - SMP2P out entries;
  - QMP handshake state machine on a model AOP (ack, no ack → -60);
  - GLINK/QRTR against a scripted remote (hello, NEW_SERVER 69);
  - MDT parse against the real wpss.mdt **headers** (pins, sizes only);
  - the step engine with fault injection at every step (gate fail, timeout, SCM x0 ≠ 0), each proving that later steps never run and that no shutdown/undo is called.
- Mutants for each gate.
- Object proof: store sites listed (SPMI channel, TLMM 44 page, SMEM/mutex, IPCC, AOSS, RSC TCS 1, carveout copy, SCM). No PAS_SHUTDOWN constant at an SMC site. TLMM map = exactly pin 44's page.
- Chain gate --full --no-cache.

### 29.6 Risks
- **The WPSS asserts at start** (asteroids: whal_wmac_transition_to_fw_ctrl came with missing supplies/sleep clock at the first vdev, which is W2, not W1). W1 starts the WPSS only; WLFW comes up before any vdev.
- **TZ refuses auth_and_reset:** logged x0, nothing else. A reboot clears the state.
- **WL_EN high with the WCN unpowered** (supplies come in W2): asteroids runs exactly this order (wlanEnable at start(), rails later in AsteroidsWifi). The WCN's 1.8 V xo/CX rails may already be on from UEFI. W1 reads nothing that proves it either way; noted.
- **The carveout copy is the biggest new write** (about 9 MB into 0x9bb00000). The gate refuses an XNU-managed range.

### 29.7 Decisions for you (recommendation first)
- **W1-1:** sleep clock kept set for the boot (no revert), as W1 needs it (recommended). Alt: revert after the watch.
- **W1-2:** IPCC by polling (1 ms) instead of attaching SPI 229 (recommended: no interrupt plumbing, as CE polling, decision 5). Alt: attach SPI 229.
- **W1-3:** one firmware open, from `image/qca6750/` on sde6 (the pinned path), with no retries (recommended). Alt: asteroids' 7 retries.
- **W1-4:** 60 s post-ready watch before the done line (recommended). Alt: 300 s (longer boot), or done at ready.
- **W1-5:** proxy votes (cx/mx 384, load_state on) left on after ready, as asteroids until its handover message (recommended). Alt: drop them after ready (risk: the WPSS loses power mid-start).
- **Estimate:** 10-14 h of host work (port + tests), 1-3 boots.

## 30. W1 decisions and build (owner 2026-12-09)
**Decisions (all recommendations):**
- **W1-1:** sleep clock kept set for the boot (no revert): `an3b_set_keep`. The allow-list is narrowed to N3b's 5 forward tuples, cap 5.
- **W1-2:** doorbells polled every 1 ms; no interrupt attached.
- **W1-3:** one firmware read from `image/qca6750` on sde6, no retries.
- **W1-4:** 60 s watch after ready, then the done line.
- **W1-5:** proxy votes (cx/mx 384, load_state on) left on after ready.

**Build changes from §29:**
- **Read-only work first.** Step 0 reads `wpss.b00..b12` (12 files) and `wpss.mdt` once and checks each file's size and SHA-256 against its pin. Step 1 runs all the read-only gates before the first write:
  - carveout outside `gPhysBase..+gPhysSize`;
  - the windows mapped;
  - the APPS-WPSS partition;
  - 617 not showing a running WPSS;
  - cx.lvl/mx.lvl and level 384 in cmd-db;
  - AOSS magic;
  - mdt parsed, metadata copied into a contiguous page.

  Engine order: firmware, gates, sleepclk, wlen, smem, smp2p, ipcc, qmp, arc, pas-init, pas-setup, pas-load, pas-auth, ready, glink, wlfw, watch (17 steps, `AmethystWifiW1.h`).
- **GLINK items.** 478/479 are allocated (or reused) at the glink step, as asteroids does.
- **IPCC.** The receive enables (24,2) and (24,0) are followed by the SMP2P kick (24,2), as asteroids does: §29.1 row 5 said (24,0).
- **SPI 579 is not read in the watch.** The GIC distributor base is not verified on this tree (§14, `PLAN-wifi.md:441`). The watch uses the SMP2P fatal bit and the 617 state only.
- **SCM.**
  - x0 is taken only from `aw1_scm_fn` = {0x42000201, 0x42000202, 0x42000205}, after `aw1_scm_allowed(call, pas == 6)`.
  - is_call_avail is not used.
  - EBUSY: at most 20 tries, 30 ms apart; INTERRUPTED: resumed in its session (monitor protocol, not a firmware retry).
  - The metadata page is kept after auth.
- **Stop rule.** A failure stops the run; nothing is undone or shut down. From pas-init on, the run logs `DSP STATE UNKNOWN`. From pas-auth on, the crash reason (item 626) is read first.
- **After the done line** the W1 thread ends. The WPSS keeps running unserviced: no GLINK/SMP2P answers until a later stage takes over. The IPCC receive enables stay on.

**Files:**
- `AmethystWifiW1.h` (engine + pure gates);
- `AmethystWifiW1.cpp` (kernel glue);
- `AmethystWifiW1Glue.h`;
- W0 mode 4 hooks (`w1Sleepclk`, `w1Firmware`);
- `AmethystSpmiWrite.h` keep mode;
- the Qcom C files from asteroids 699a7b7, unchanged plus provenance lines;
- `check-wifi-w1.c`;
- `build-gpu-w1.py`;
- `configs/w1.overlay`, `~/unixnu/verify-w1/build-w1.sh`;
- stages.toml `[w1]` (boot offset, milestone `w1-wpss-wlfw`).

## 31. W1 result (2026-12-09)
- **W1 boot 1:** stopped at the read-only gates step (-12) and wrote nothing. The 2-page contiguous metadata block was refused by the zap's allocation recipe.
- **W1b (touch DMA recipe for the metadata block):** check **PASS**.
  - PAS 6: init/setup/auth x0=0, 24336 KiB loaded.
  - Ready in **30 ms** (slave-kernel 6 = ready + handover).
  - IPCRTR up, QRTR node 13.
  - Services 66:6f01 43:1902 15:8001 51:301 **69:301 (WLFW)**.
  - 60 s watch quiet; 0 resprings.
  - Milestone `w1-wpss-wlfw`.
- **Handover seen (bit 2):** the WPSS holds its own votes from here. Asteroids drops the proxy votes at handover; W1 left them on (W1-5).
- **Next: W2.** WCN supplies (S1J, VRMs), then the WLFW QMI handshake (ind_register, host_cap, BDF/caldata download, wlan_cfg/mode) through QRTR to 69:301. The WPSS must be serviced continuously from then on.

## 32. W2 plan: WCN supplies, permanent WPSS servicing, WLFW handshake to FW_READY (not built; owner reviews, 2026-12-09)

**Mode:** `amethyst-wifi=5`. W1's 16 steps run unchanged up to `wlfw` (WLFW 69:301 announced). The 60 s watch is replaced by W2's steps and a servicing loop that runs for the whole boot.
**Reference:** asteroids 699a7b7 `AsteroidsWifi.cpp` (supplies, S1J, CPR/PDC), and Linux v7.0.14 ath11k `qmi.c`/`core.c` (the pin asteroids builds; WCN6750 hw_params: `fixed_fw_mem`, no M3, `fixed_bdf_addr=false` so the BDF goes over QMI, `supports_regdb`, hybrid bus, instance 3 = 0x301).
**Stop point:** the firmware's FW_READY indication. Nothing after it: no wlan_cfg/wlan_mode, no register window mapped, no SMMU route, no DMA memory, no interrupts. Those are W3 (ath11k takes over).

### 32.1 Steps after `wlfw` (stop rule as W1: first failure stops, nothing undone, nothing retried, no shutdown; DSP STATE UNKNOWN from here on)
| # | Step | What | Pass |
|---|---|---|---|
| 16 | vrm | RPMh votes, as asteroids: smpb3 968 mV, smpb1 1872 mV, smpb2 1256 mV. Each rail gets mode 7 (HPM), then mV, then enable. cmd-db addresses 40200/40000/40100 (W0a), sent through W1's TCS 1 with polled completion | 9 commands, each completes |
| 17 | s1j | PMR735B GPIO1, APID 56 (owner 0; W0b found two map entries and logs both). Pre-state must be `80 01 01 04 00 80` (W1b). Writes 0x40=01, 0x44=80, 0x46=80, read back after each. Only 0x44 actually changes (output level high). Kept on, like the sleep clock | read-back equal |
| 18 | ind-register | QMI 0x20: client_id 0x4b4e454c; fw_ready, cal_done and fw_init_done enabled; request_mem not asked (`fixed_fw_mem`) | result 0 |
| 19 | host-cap | QMI 0x34: num_clients 1, mem_cfg_mode 0, bdf_support 1, cal_done 0, nm_modem = 0x10 (PME_D3COLD) only; no M3 | result 0 |
| 20 | cap | QMI 0x24: log chip_id, family, **board_id**, soc_id, fw_version, timestamp, build id, voltage_mv, eeprom_read_timeout | result 0, board_info valid |
| 21 | device-info | QMI 0x4C: log bar_addr/bar_size (expect size 0x200000). **Not mapped** | result 0, size 0x200000 |
| 22 | cpr | If voltage_mv is valid (600-1100): smpb3 at max(cpr, 968) through TCS 1, and AOP `{class: wlan_pdc, res: s3b.v, upval: max(cpr,950)}` over W1's QMP channel (asteroids/icnss2) | vote completes, QMP rc 0 |
| 23 | regdb | QMI 0x25, type 4: `image/qca6750/regdb.bin` (pinned, 24278 B). As in ath11k, a refused regdb is logged and the run continues | logged |
| 24 | bdf | QMI 0x25, type 0 (BIN): `image/qca6750/bdwlan.b%02x` (or `b%03x` from id 0x100), chosen by board_id (asteroids' name). 6144-byte segments with seg_id; `end` set on the last | each segment result 0 |
| 25 | caldata | If eeprom_read_timeout is valid: type 3 (EEPROM), 64 zero bytes, so the firmware reads its own OTP (ath11k). Otherwise stop: no caldata file is pinned | result 0 |
| 26 | fw-ready | Wait up to 10 s for indication 0x21; log 0x3E/0x38 (cal done / init done) if they arrive | 0x21 seen |

Done line: `AMETHYST WIFI: w2 done verdict=1 step=fw-ready board=0x.. bdf=bdwlan.b.. chip=.. fw=.. cpr=..mV bar=..+200000 ...`. Servicing then continues.

### 32.2 Servicing (the W1 thread no longer ends)
- **What it does:** drains doorbells and serves GLINK rx/tx, QRTR control (hello, new/del server, bye) and QMI replies and indications. It watches the SMP2P fatal bit and slave-kernel (SMEM 617).
- **Cadence:** 1 ms through the handshake, then (W2-6) for the rest of the boot.
- **Logging:** a heartbeat line every 60 s (doorbells, GLINK in/out, QRTR rx, fatal). Lines are rate-limited.
- **On fatal or 617 leaving 6:** log the crash reason (SMEM 626) and `DSP STATE UNKNOWN`. Keep only the fatal/617 watch, with no restart and no shutdown, and `w2 done verdict=-...` (if after the done line: a `w2 fault` line).
- **Pass also needs:** heartbeats at 60/120/180 s with fatal=0. The check reads to 300 s like the GPU rows.

### 32.3 Firmware (rule W1-3: read once, no retries, pins checked before any PAS call)
- Before PAS, also read `regdb.bin` and every `bdwlan.b*` in the pins (25 files: b01..b20, b101, bin; 58180 B each). That is about 1.5 MB, all hashed against configs/wifi-fw-pins.txt. The board file is picked from that set after `cap` (W2-3).
- A board id outside the pinned set, or 0xFF (not reported), stops at `bdf` (W2-4).

### 32.4 Writes new in W2 (the full list)
- **RSC TCS 1:** 9 VRM commands plus at most 1 CPR command, for smpb3/smpb1/smpb2 at the addresses above only. The store gate gets these addresses and values; W1's ARC entries stay.
- **SPMI:** APID 56, regs 0x40/0x44/0x46 with the asteroids values (keep mode, cap 3). The ppid is checked against the APID-map word 01058800.
- **QMP:** 1 message (wlan_pdc), on W1's channel.
- **QRTR/GLINK:** QMI messages to 69:301 only. The BDF is about 10 segments of 6 KB; regdb is 4.
- **Not in W2:** SMMU, the register window (bar), DMA memory, interrupts, any SCM call (the SCM table is unchanged, still 3 ids, still no shutdown).

### 32.5 Host test and proofs (as W1's)
- **check-wifi-w2.c**, built on a model WLFW server over the QRTR/GLINK loopback:
  - decodes each request against the TLV layout taken from ath11k's ei tables (constants with a provenance line);
  - answers with fixture replies, including board ids 0x01/0x101/0xFF/0x55, eeprom valid or not, and CPR absent, low or high;
  - faults at every step;
  - large-message GLINK tx (intent request).
- **Mutants:** cover the store gate (TCS addresses, SPMI tuples), the board-id-to-name mapping, the segment split and the `end` flag, and the servicing fatal path.
- **Source/object proofs:**
  - still 1 SMC site with the same 3 ids, and 0x42000206 absent;
  - store sites = W1's 4 plus none new (the VRM and S1J writes go through the existing rscStore/SPMI keep paths);
  - no `IODeviceMemory` window for the bar, the SMMU or the GICD.
- **Chain:** [w2] stage, `--full --no-cache`, then the boot command.

### 32.6 Expectations and risks
- **Timing:** ready at about 116 s (as W1b); handshake in under 2 s; FW_READY at about 118 s; done line before 2 min. Pull from 5 min.
- **Board file:** a wrong board file can make the firmware assert after `bdf`. The result is fatal=1 with the crash reason logged and DSP STATE UNKNOWN; reboot.
- **Supplies:** the VRMs are voted at asteroids' stock voltages and S1J drives only its enable pin. If the firmware asserts before FW_READY, the crash reason says where.
- **GLINK:** 6 KB messages need a remote intent of that size. The asteroids GLINK library requests one, the same path ath11k used there; the host test covers it.
- **CPU:** a permanent 1 ms poll wakes 1000 times a second (W2-6).

### 32.7 Decisions (recommendation first)
- **W2-1 QMI client.** Recommended: our own bounded client for these 8 messages (about 500 lines on the asteroids QRTR library). It needs no SMMU, DMA or register window, so W2 stays this small. ath11k's QMI replaces it in W3 (N1 holds from W3). Alt: bring the full Ath11kWifi module in W2 with a stop hook at FW_READY. That pulls in the SMMU route, the 48 MiB DMA arena, the Linux fetch and the shim now.
- **W2-2 TCS for the VRMs.** Recommended: TCS 1, with polled completion (proven by W1's ARC votes). Alt: TCS 2 with fixed waits as asteroids does (touch uses TCS 2 at boot).
- **W2-3 Board files.** Recommended: pre-read and hash all 25 `bdwlan.b*` plus regdb before PAS. Alt: read only the chosen one after `cap`, which is a read after PAS.
- **W2-4 Unknown board id.** Recommended: stop. Alt: fall back to `bdwlan.bin`. (`.bNN` BIN files as asteroids, not the `.eNN` ELF set.)
- **W2-5 CPR.** Recommended: apply it (smpb3 vote plus AOP wlan_pdc), as asteroids does. Alt: log it only and leave it to W3.
- **W2-6 Servicing cadence after FW_READY.** Recommended: 10 ms until W3, since nothing is expected before then. Alt: 1 ms throughout, as asteroids.

## 33. W2 decisions, owner gates and build (owner 2026-12-10)
**Decisions (all recommendations):** W2-1 our own bounded QMI client; W2-2 TCS 1 with polled completion; W2-3 every pinned board file and regdb.bin read and hashed before PAS; W2-4 an unknown board id or 0xFF stops (no `bdwlan.bin` fallback); W2-5 CPR applied; W2-6 servicing every 10 ms after FW_READY.

**Owner gates added:**
- **S1J pre-state:** exactly `80 01 01 04 00 80` on APID 56 owned by EE 0, with APID-map word `01058800` (read again, read-only, at the step). Anything else: no write.
- **Votes before S1J:** each of the 3 rail requests (mode 7, mV, enable; response requested, wait_for_cmpl) must show all its commands completed (CMD_STATUS bit 16) and the TCS idle. A refused store, a busy TCS, a missing completion or a timeout stops at `vrm`, and S1J is never reached (the S1J step also checks `acked == 3` itself).
- **CPR:** applied only when 850 ≤ voltage_mv ≤ 1050, else stop at `cpr` with nothing voted. Also, the vote is max(cpr, 968) and must stay ≤ 1040 mV, which is live.dtb's vdd-cx-mx maximum, so 1041-1050 also stops. A capability reply without voltage_mv votes nothing and continues (logged).
- **Regulator cross-check (done before building)** against live.dtb `qcom,wcn6750`:

| Rail | live.dtb config (µV) | Plan §32 | W2 |
|---|---|---|---|
| smpb3 vdd-cx-mx | 968000-1040000 | 968 mV | 968 mV |
| smpb1 vdd-1.8-xo | 1856000-2040000 | **1872 mV** (asteroids; the Xiaomi base tree's `qcom,init-voltage`) | **1856 mV** (owner's choice: icnss2's own request) |
| smpb2 vdd-1.3-rfa | 1256000-1408000 | 1256 mV | 1256 mV |
| S1J vdd-ipa-2p2 | 2200000 fixed (GPIO switch) | GPIO1 high | GPIO1 high |

**Build changes from §32:**
- **The RSC store gate** now checks every TCS 1 command slot against an (address, value) table: W1's ARC pairs, W2's 9 VRM pairs, and the CPR smpb3 value only after the CPR gate accepted it. The msgid must be write + response. A request loop stops at the first refused store, so the trigger never follows it. That applies to W1's ARC request too.
- **regdb:** a refusal (result failure) is logged and the run continues, as ath11k does. A transport failure (no response in 10 s, WPSS fatal, link down) stops.
- **cap** stops when board_info is absent (-61), before any CPR vote or file.
- **QMI wire:** ath11k v7.0.14 ei tables; header 7 bytes; optional TLVs in table order. bdf data TLV = u16 length + bytes. EEPROM caldata = type 3, no data TLV, total 64, end 1. Messages go to WLFW's announced node:port from our port 0x4001. A data packet for our port is taken before the router library. A confirm_rx is answered with RESUME_TX (Linux layout). A request with no answer in 10 s is dropped from the send slot, so it is never sent later.
- **Servicing:** after the done line, every 10 ms, with a heartbeat each 60 s. On fatal, ready bit lost, WLFW gone or GLINK broken: `w2 fault`, the crash reason, DSP STATE UNKNOWN, then only a 1 s slave-kernel watch. No restart, no shutdown. Nothing started (a stop before pas-init): the thread ends.

**Files:**
- `AmethystWifiW2.h` (engine, gates, S1J, CPR, board names, QMI client);
- W2 glue in `AmethystWifiW1.cpp` (`amethyst_wifi_w2_run`, VRM/CPR through `tcsRequest`, QMI transport, servicing);
- `AmethystWifiW1Glue.h` (board files, the s1j hook);
- `AmethystWifiW0.cpp` (mode 5, board files in the firmware read, `w2S1j` on page 0xc538000);
- `check-wifi-w2.c`, `build-gpu-w2.py`;
- `configs/w2.overlay`, `~/unixnu/verify-w2/build-w2.sh`;
- stages.toml `[w2]` (boot offset, milestone `w2-wlfw-fw-ready`).

**Proofs:**
- check-wifi-w2 under ASan/UBSan, with 53/53 mutants caught. It covers:
  - the engine (27 steps x 3 faults);
  - the command gate;
  - the rails = live.dtb;
  - S1J on a model arbiter;
  - CPR and board names;
  - QMI bytes;
  - the whole handshake against a model WLFW server on the real GLINK/QRTR libraries (13 fixtures, including small remote intents).
- W1: 23/23. N3b: 20/20, with source counts updated to 7 writable maps.
- W1 object: still 4 guarded store sites, 1 SMC, no 0x42000206.
- W0 object: 2 store sites.
- W2 source proof.

## 34. W2 boot 1 (2026-12-10): rails + S1J PASS, stopped at cap -61 (check FAIL, no milestone)
- **Before the stop, all pass:**
  - pins, firmware and board files (27 files hashed);
  - W1 to WLFW (node 13 port 8);
  - VRM smpb3/smpb1/smpb2: all 9 commands acknowledged, refused 0;
  - S1J: pre-state `80 01 01 04 00 80`, 3 writes read back, set to `80 01 01 04 80 80`;
  - ind_register and host_cap answered with rc=0.
- **Capability reply:**
  - chip 0x1, family 0xb, **board_info absent** (ath11k turns that into board_id 0xFF), soc 0x40140120;
  - fw 301d7fff, timestamp 2025-11-26 05:12, build WLAN.MSL.3.0.1-00093.3;
  - voltage_mv 961 (inside 850-1050);
  - **eeprom_read_timeout absent.**
- **Result:** the §33 gate "cap stops without board info" stopped the run (-520, rc -61) before any CPR vote or file. The crash-reason read returned the default SFR text ("SFR Init: wdog or kernel error suspected"); it is not a crash.
- **Afterwards:** the WPSS stayed healthy for 6 minutes of servicing (heartbeats to 360 s, fatal=0, slave-kernel=6, WLFW up). 0 resprings, no panic.
- **Reading:** this firmware never reports a board id, so W2-4 ("unknown/0xFF stops") cannot pass on this phone as written.
  - ath11k accepts board_id 0xFF.
  - The vendor icnss2 driver is believed to load `bdwlan.bin` for 0xFF (to be confirmed from its source). `bdwlan.bin` is pinned: 58180 B, sha 778b4caf.
  - Without eeprom_read_timeout, ath11k sends no EEPROM request. For a BIN board file it would look for `caldata.bin`, which is not pinned; for an ELF board file it sends no caldata at all.
- **W2b needs an owner decision.** (a) board info absent/0xFF uses pinned `bdwlan.bin`; (b) eeprom absent: send no calibration data and go straight to the FW_READY wait.

## 35. W2b (owner 2026-12-10): board id 0xFF/missing loads bdwlan.elf; no EEPROM timeout means no caldata
**Source check.** Vendor driver: wlan-platform `icnss2`, the WCN6750 driver (sonyxperiadev mirror, branch wlan-platform.lnx.1.0.r57-rel; qmi.c sha256 3e298958…).
- `icnss_wlfw_cap_send_sync` sets board_id = 0xFF when board_info is absent (qmi.c:799-802), as ath11k does.
- `icnss_get_bdf_file_name`:
  - ELF type: 0xFF loads `bdwlan.elf`; ids below 0xFF load `bdwlan.e%02x`.
  - BIN type: 0xFF loads `bdwlan.bin`; other ids load `bdwlan.b%02x` (from 0x100: `bdwlan.%03x`).
- The default type is `ICNSS_BDF_TYPE_DEFAULT = ICNSS_BDF_ELF` (main.c:86, 6233). BIN applies only to WCN3990 (Adrastea, main.c:6260).
- The sequence: regdb first (result ignored), then the board file (main.c:1427-1431). icnss2 never sends EEPROM or caldata.

**Changes:**
- **Board id 0xFF (or board_info missing):** the board file step loads pinned `bdwlan.elf` (59932 B, sha 96dcdebe…), which must start with `\x7fELF`, as type ELF in 10 segments. The cap step no longer stops on a missing board_info. An id above 0xfff still stops, and a named id that is not pinned still stops (W2-4 is unchanged for those).
- **No eeprom_read_timeout:** no caldata is sent; the run goes straight to the FW_READY wait (10 s, else stop with -60).
- **Board files read before PAS** now include `bdwlan.elf`: 28 files, 1596890 bytes.
- Everything else is unchanged.

**Proofs:**
- check-wifi-w2 (ASan/UBSan) adds these fixtures: 0xFF loads bdwlan.elf; board_info absent with no EEPROM timeout and CPR 961, as this phone reported, passes; bdwlan.elf that is not ELF stops; no EEPROM timeout with no FW_READY stops at -526.
- 56 mutants.

Stage `[w2b]`, image `boot-m5-w2b.img`, milestone `w2-wlfw-fw-ready` on PASS.

## 36. W2b boot (2026-12-10): handshake complete to FW_INIT_DONE; stopped at fw-ready -60 (waited for 0x21)
- **Every step passes up to the board data:**
  - 28 board files; rails 3/3; S1J set;
  - ind_register, host_cap, cap (board absent, CPR 961, no EEPROM timeout);
  - device-info: BAR 61e00000+200000, not mapped;
  - CPR: vote smpb3 968 mV, acked; wlan_pdc 961;
  - regdb: rc=0, 4 segments;
  - board file: bdwlan.elf, type ELF, 59932 B in 10 segments, rc=0;
  - caldata none (ELF).
- **Then:** FW_READY (0x21) did not come within 10 s, so the run stopped at -526 (rc -60). The firmware **did send FW_INIT_DONE (0x38)**: `ind=001`, `inds 1`.
- **Afterwards:** the WPSS stayed healthy for 8 min of servicing (heartbeats to 480 s, fatal=0, slave-kernel=6, WLFW up). 0 resprings, no panic. The crash-reason text is the default SFR string.
- **ath11k** (qmi.c `ath11k_qmi_driver_event_work`): FW_INIT_DONE is the event that runs `ath11k_core_qmi_firmware_ready`. FW_READY is handled the same way only on older targets. WCN6750's hw_params are coldboot_cal_mm = true and cbcal_restart_fw = false (core.c:622-624), so FW_INIT_DONE is this chip's ready signal. Its next host steps (calibration mode, wlan_cfg, wlan_mode ON) belong to W3.
- **Other notes:**
  - The time of the 0x38 arrival was not logged.
  - The msgbuf wrapped (msgbuf 97..630 s), so the early touch, GPU and RTC rows are lost and the clock line is absent. The owner calls that cosmetic and will re-learn the clock at the next boot.
- **W2c (owner decision):** the fw-ready step passes on FW_INIT_DONE (0x38) or FW_READY (0x21), logging which arrived and how many ms after the board data. Everything else is unchanged.

## 37. W2c (owner 2026-12-10): fw-ready on FW_INIT_DONE or FW_READY; 4 MiB msgbuf; WRAPPED verdict; stamped boot
- **fw-ready step:** passes on FW_INIT_DONE (0x38) or FW_READY (0x21), whichever comes first, and logs which one and how many ms after the board data ended (negative = before). Any other indication, e.g. COLD_BOOT_CAL_DONE 0x3E alone, stops with -74; none in 10 s stops with -60. The rest of the Wi-Fi path is unchanged.
- **msgbuf:**
  - `patches/xnu/amethyst-msgbuf-4m.patch`: MAX_MSG_BSIZE 1 → 4 MiB. Without a `msgbuf=` boot-arg the kernel allocates 4 MiB at OSLOG startup (copying the early static buffer). A boot-arg still sets the size, up to 4 MiB.
  - The stage scripts drop `msgbuf=1048576`; the milestone tool now anchors on `sheng-crash-export=` too.
- **Log window (BootLog.c):**
  - Message area 1024 blocks (4 MiB) at block 1, slots from 1025. The 32 MiB window is unchanged: (8192 − 1025) / 16 = 447 slots, about 15 min of 2 s rounds.
  - Each round writes only the blocks from the last written end. A failed write, a full (wrapping) kernel buffer or a shorter text rewrites the whole area.
  - `check-msg-write.py` runs the real function against a model medium.
  - BootLog.o is rebuilt by build-gpu-w2.py. Rebuilding the unchanged source first gave identical `__text`, so the old prebuilt object did match HEAD.
- **check:** when header.txt shows the message area full (wrapped), missing expect rows are listed as `LOST (msgbuf wrapped)` and the verdict is `WRAPPED`, exit 3. That is neither PASS nor FAIL, and no milestone. A forbidden row still fails. Tests are in test_unixnu_build.py.
- **Stage `[w2c]`:** booted stamped (RTC re-learn), image `boot-m5-w2c.img`, milestone `w2-wlfw-fw-ready` on PASS.

## 38. W3 plan (2026-12-10, proposed, not built): ath11k takes over after the WPSS is up
**Source:** the owner's fork TheTechGuy69/UniXNU-asteroids-wifi.
- Default branch `asteroids-wifi` = filipnavara's upstream at 2ad492b.
- Our work goes on a new local branch `amethyst-w3`, created from 2ad492b and not pushed.
- The module is `drivers/Ath11kWifi`: Linux ath11k + mac80211 + cfg80211 from linux-stable v7.0.14, fetched at build time and pinned by `tools/source-lock.json` with a sha256 per file. The board glue is `package/AsteroidsWifi.cpp` (1047 lines).

**Licences**
- Every file keeps its SPDX line. There is no relicensing.
- The repo and the board glue are BSD-2-Clause-Patent. The fetched Linux sources are GPL-2.0-only (cfg80211/mac80211) and BSD-3-Clause-Clear (ath11k). They stay as fetched, under `out/`, and are not committed.
- Files from the fork that have no SPDX line stay as they are; we don't add a licence to them.
- Our new files get `SPDX-License-Identifier: BSD-2-Clause-Patent`, the fork's own licence. Any file we derive from a GPL-2.0 file stays GPL-2.0.

**What W3 is.** The original plan's "ath11k start" stage (§5, old W2). W2 proved the steps before it on our phone with our own client:
- WPSS PAS 6, GLINK/QRTR, WLFW, rails, S1J and CPR;
- board id 0xFF, so bdwlan.elf is loaded; no caldata; FW_INIT_DONE.

W3 drops our W2 QMI client and lets ath11k's own qmi.c run the whole WLFW session, as on asteroids. After that come wlan_cfg/wlan_mode, the CE rings and WMI, then a self-test scan.

**Stop point and PASS**
- Module start returns 0.
- ath11k logs the firmware version and board id.
- regdb and BDF are accepted.
- FW_INIT_DONE, then mission mode and WMI ready.
- At least 1 network in the self-test scan, written to the log.
- 0 SMMU faults.
- No WPSS fatal for 300 s, unless the owner keeps "done line, no soak" (W3-6).
- Home screen with 0 resprings.
- Nothing after the scan: no en0, no WifiNet, no join. Those are W4/W5.

**Work**
1. **Fork, branch `amethyst-w3`.** Only what the iPadOS 17 / xnu-10063 build needs:
   - a `kernel_target` replacement: `build-ath11k-wifi.py` imports `kernel_target.TRIPLE`, which is not in the fork;
   - our clang instead of `xcrun`;
   - nothing in ath11k's logic.

   Expected diff: under 100 lines, in build scripts and the shim only. The module is platform-neutral C behind `lx_platform`/`nw_board`.
2. **Main repo: the pin and the build.**
   - The fork goes in as a pinned path, either a submodule `vendor/asteroids-wifi` or a checkout pinned by commit (W3-1).
   - A new `scripts/log/build-wifi-w3.py` compiles the module with the recorded kernel recipe's target and flags, and checks the source lock (network fetch from kernel.org only on a cache miss).
   - It links the objects into the touch/display archive, as `build-touch.py` does.
   - Gate: the module's host fixtures (`tools/test-*.py`: buffers, runtime, locks, threads, control) plus a link check that no symbol is left unresolved against our kernel.
3. **Board glue: `scripts/log/AmethystWifiW3.cpp`.** Ported from `AsteroidsWifi.cpp`, keeping its structure and its `wifi-*` args. Replaced with our proven parts:
   - QRTR send/receive comes from our QcomGlink/QcomQrtr (W1), not `asteroids_wpss_*`;
   - rails, S1J and the CPR vote come from AmethystWifiW2.h steps 16-21. For the CPR vote, ath11k's `cpr_voltage` callback calls our vote;
   - `pFwGet` reads from our W0 pre-read cache (pinned hashes). `board.bin` gives `bdwlan.elf`, the same lookup asteroids uses;
   - `rproc_up` and `smp2p_wlan` come from our W1 state.

   Same as asteroids, so no new hardware fact:
   - DMA window 48 MiB at 0x8ac00000 (mpss_mem, below 4 GiB because the chip has a 32-bit mask);
   - SMMU streams 0x1400/0x1401: W0 found no SMR, so a new SMR+S2CR goes to the pass-through bank, as touch 2a did;
   - MSI doorbell 0x17110040.
4. **Interrupts.** Decision 5 is kept: 1 ms polling (`wifi-irq=0`). No GIC/SPI work in W3.
5. **Order on the wifi thread.** W1 WPSS up → W2 steps 16-21 (rails, S1J, CPR) → DMA window + SMMU → `nw_wifi_start` (ath11k QMI from host-cap) → wait for `stage>=4` → ep power-save exit and SoC wake (asteroids' `wifi-awake`) → self-test scan → log networks → idle loop with fault and WPSS watch.
6. **Stage `[w3]`.**
   - Expect rows: module start, fw version, board id ff, regdb/bdf accepted, FW_INIT_DONE, WMI ready, scan ≥1, smmu faults 0, `w3 done verdict=1`. Touch, GPU and clock rows are kept.
   - Mutant-checked like W2 (host model of the board callbacks and the stop logic).
   - Milestone `w3-ath11k-scan` on PASS.

**Risks**
- The first time the WCN's RF front end runs:
  - a missing sleep clock shows as scan asserts (asteroids wifi78);
  - a missing PA supply shows as `whal_wmac_transition_to_fw_ctrl`. asteroids' `enablePaSupply` and `sleepClock` PMIC writes are W3-4.
- A 48 MiB DMA window in mpss_mem. The modem is not started on our boots; W0 found no other user.
- Code size and wired memory of mac80211/cfg80211 in the kernel archive.
- **Estimate:** 14-22 h, 2-4 boots.

**Decisions open**
- **W3-1 Pin.** Recommended: a submodule `vendor/asteroids-wifi` at the amethyst-w3 commit, like NativeAdreno. Alt: copy only `drivers/Ath11kWifi` into the repo (SPDX kept).
- **W3-2 QMI owner.** Recommended: ath11k runs the whole WLFW session and our W2 client is off (`amethyst-wifi=6`). Alt: keep our client to FW_INIT_DONE and hand over. ath11k does not support joining mid-session, so this alt means patching qmi.c.
- **W3-3 Rails/CPR source.** Recommended: our W2 steps (proven, mutant-checked); ath11k's `cpr_voltage` calls our vote. Alt: asteroids' `voteVrms`/`applyCpr`.
- **W3-4 PA supply + sleep clock.** These are asteroids' `enablePaSupply` (PMIC 0x40/0x44/0x46 writes) and `sleepClock`. Recommended: log-only reads first in W3a; write only if the scan asserts. Alt: write them as asteroids does from the start.
- **W3-5 Self-test scan.** Recommended: on (`wifi-scan=1`), networks logged with the SSID shown only as a length + hash (no plaintext SSIDs in pushed logs). Alt: plaintext SSIDs.
- **W3-6 Soak.** Recommended: 300 s with no WPSS fatal. Alt: the done line only, as in N3b/W2.

## 39. W3 decisions (owner 2026-12-10): all recommendations
- W3-1: submodule `vendor/asteroids-wifi`, the owner's fork, branch amethyst-w3. Every SPDX header is kept; no relicensing. A file derived from a GPL-2.0 file stays GPL-2.0. The Linux sources are fetched and hash-pinned, never committed.
- W3-2: ath11k runs the firmware session alone, with our W2 client off.
- W3-3: rails, S1J and CPR use our W2 steps.
- W3-4: PA supply and sleep clock are read and logged only; they are written only if the scan asserts.
- W3-5: SSIDs are logged as length + hash.
- W3-6: 300 s soak with no WPSS fatal.

The W3 image also takes two other changes:
- **Log diet:** the periodic G4-G7 (incl. G7f-1) timer rows go behind a debug switch (default off). Rows that a current check or milestone needs are kept.
- **Thermal guard:** at 70 °C, log a WARNING and drop the GPU to 510 MHz. Return to 763 MHz below 65 °C.

## 40. W4 plan (2026-12-11, proposed, not built): en0 for iOS, join a WPA2 network from Settings

Goal: Settings shows Wi-Fi, lists networks, and the Control Center toggle works. Joining the owner's WPA2 network from Settings shows
"connected". DHCP/DNS stay in W5. Icons are re-checked in the same boot.

### 40.1 What asteroids already proved (fork history, iPadOS 27)
- e5ed213: sheng's `WifiNet.cpp` (BSD-2-Clause-Patent) gives en0. It uses ifnet_allocate_extended + bpf and its own
  IONetworkStack/IONetworkInterface/IO80211Interface/IO80211Controller registry shells.
  - wifid's Apple80211 requests (SIOCSA80211/SIOCGA80211 on en0) are turned into module calls through nw_abi.h.
  - A request that isn't handled is refused and logged.
- 0a95279 / 3615d13: WPA2 runs in the module's `wpa_supplicant` 2.12 (-Dsheng backend).
  - It reaches the module over the kernel control socket `org.unixnu.wifi.control` (CTL_FLAG_PRIVILEGED).
  - It runs as a launchd job and needs `sheng-no-lc=1`: AMFI's launch constraint refuses a non-platform daemon.
- 485c39c: launchd starts wifid only if the device tree has a node named `wlan` (`_LimitLoadToDeviceTree`).
- wifi91: Settings needs the radio's address in /chosen/mac-address-wifi0 and /arm-io/wlan local-mac-address
  (MobileGestalt WifiAddress). Without them Settings had no Wi-Fi row.
- wifi87: group frames needed ath11k's IV rebuild, which is already in our pinned module.

### 40.2 What our side has (checked 2026-12-11)
- The kernel has every KPI WifiNet uses: ifnet_allocate_extended, ifnet_attach/input, ctl_register, ctl_enqueuedata,
  bpfattach, kev_msg_post, mbuf_allocpacket.
- The kernel defines no IONetwork*/IO80211* classes, so WifiNet's shells don't clash.
- patches/xnu/zzyc-owner-skip-launch-constraints.patch is applied to our kernel, which reads `sheng-no-lc`.
- dts/amethyst.dts has no `wlan` node.
- The firmware gives no MAC: W3 logged "a made-up one is used".
- In our 102-object build, nw_wifi_connect is nw_mainline's. A join posts a JOIN request on the control endpoint, which the
  supplicant consumes. The old in-kernel handshake (nw_sta.c) is excluded by the fork's check-mainline-link.py.

### 40.3 Supplicant: compared
| | A. wpa_supplicant over the control socket (asteroids/sheng) | B. in-kernel handshake (old nw_sta.c) | C. Apple's own (wifid + eapolclient over a full IO80211 family) |
|---|---|---|---|
| proven | wifi79-91 on the same chip/firmware | early asteroids only; removed from mainline | never on a port |
| module change | none (the path that is built) | revive excluded code; mainline cfg80211 bypassed | none, but IO80211Family emulation is very large |
| userspace | one signed binary + launchd job | none | none |
| needs | CI (macOS codesign + iOS SDK), trust entry, sheng-no-lc=1 | nothing extra | private IO80211 ABI of iOS 17 |
| passphrase path | wifid -> Apple80211 ioctl -> WifiNet -> control msg -> supplicant (memory only) | wifid -> ioctl -> kernel | wifid -> eapolclient |

**Recommendation: A.** It is the path the module was built and tested for. B is dead code, and C is months of work.

### 40.4 W4 pieces
1. **WifiNet in the touch archive.** A fork branch amethyst-w4 holds the amethyst changes:
   - SSID/BSSID only as length + hash in every log row. WifiNet's scan-result row prints the SSID today; it is patched.
   - The join-test path (wifi-aj, join.txt) is compiled out.
   - Apple80211 requests are logged as a count per type every 60 s, plus the first 64 individually (log diet), each with its
     result.
   - The CC toggle: the power get/set requests map to nw_wifi_power, with the request numbers taken from the log.
   - en0 is started on our W3 module thread once the interface is up. The module stays on its one executor; WifiNet calls into
     nw_abi under the module's boundary lock, as on asteroids.
2. **Device tree.** A `wlan` node under /arm-io (name only + local-mac-address) and /chosen/mac-address-wifi0. The address is
   needed before wifid starts (around 60 s), but the module comes up around 118 s. So the address cannot come from the module.
3. **MAC address** (decision W4-3): a stable locally-administered address derived from a device-unique value (UFS serial or
   SoC serial, by SHA-256), written into the DT at boot and set on the vif. It is logged only as a hash.
4. **Control transport.** The closed transport from W3 boot 1 is replaced by the real control socket
   `org.unixnu.wifi.control`: root only, one client, the protocol unchanged. The kernel side does not log message bodies.
   A source proof enforces this.
5. **Supplicant.** `build-wifi-userspace.py` is adapted for ios17:
   - built in CI (macOS) and shipped in the existing add-on (/private/var/ngpu) with its trust-cache entry;
   - a launchd job pointing at the add-on path directly, so no /usr/libexec overlay patch is needed (the asteroids overlay is
     for the iOS 27 kernel);
   - `-q -s`: no debug, warnings to syslog;
   - the config holds no networks and `update_config` is off, so the passphrase is never written to disk by us.
6. **Kernel args**: `amethyst-wifi=7` (W4 mode) and `sheng-no-lc=1`, about 30 bytes, so 856 -> about 886 of 1000.
7. **Icons in the same boot:**
   - G7f-2k2's matching-dictionary log (exc-log bits) for lsd's io_service_add_notification;
   - the IO80211Controller shell is re-parented under an `IONetworkController` shell class, so a class match on
     IONetworkController finds en0's controller.
   - Expect row: whether lsd still spins and iconservicesagent launches. Report only, not a pass condition.
8. **Join.** The owner types the passphrase in Settings on the phone. It is never logged or committed. The test checks
   the status, not the key.

### 40.5 Checks and gate
- Host: a WifiNet request-table test (fake module):
  - scan -> results -> join -> status ASSOC/UP; power on/off;
  - refused requests; buffer-length bounds;
  - SSID/BSSID never in log text (fuzzed with SSIDs that contain hex, ':' and format characters); a passphrase canary never
    in any log output.
- Control socket: one client only, refusals, lengths, a reconnect after the supplicant dies (KeepAlive).
- Mutants on both.
- Source proofs:
  - no format argument from the key buffer anywhere in WifiNet/W4 glue;
  - no `%s` on an SSID buffer;
  - the join test compiled out;
  - the control socket privileged.
- The chain gate for all stages; the full --no-cache gate before the boot-cmd.

### 40.6 Expected rows and pass
- en0 attached, wlan node present, wifid opens Apple80211 (request counts), the supplicant connects to the control socket.
- Settings scan results logged as hashes; the join request (ssid len + hash, key length only).
- `wifi: handshake complete` / status UP; the W4 done line `verdict=1 step=connected`.
- The owner sees "connected" in Settings. The Control Center toggle off/on is logged and the state follows it.
- Stop codes -700..-7xx (to be defined): en0 attach, DT node, control socket, supplicant absent (no client in 120 s), join
  refused, handshake timeout, key install.

### 40.7 Decisions (owner)
- W4-1: supplicant A (wpa_supplicant over the control socket). Recommended.
- W4-2: `sheng-no-lc=1`. It clears AMFI launch constraints for every process, not just the supplicant. The alternative, a
  narrower patch that skips only this one identifier, is more work and safer. Recommended: the narrow patch (CDHash or
  identifier org.unixnu.wifi.supplicant), if it fits in W4.
- W4-3: MAC = a stable derived locally-administered address (recommended) vs random per boot.
- W4-4: supplicant build in CI on macOS (the owner pushes and runs it) vs a Linux cross-build with ldid/rcodesign (unproven
  here). Recommended: CI.
- W4-5: interrupts stay polled (1 ms) in W4; SPIs later. Recommended.
- W4-6: pass = "connected" in Settings plus the done line plus 300 s connected with no WPSS fatal (no DHCP). Recommended.

## 41. W4 decisions (owner 2026-12-11): all recommendations
- W4-1: wpa_supplicant over the control socket `org.unixnu.wifi.control`.
- W4-2: a narrow launch-constraint exemption for the supplicant only. No `sheng-no-lc`.
- W4-3: a stable derived locally-administered MAC, logged only as a hash.
- W4-4: the supplicant is built in macOS CI. The owner pushes and runs it. The workflow holds no secrets.
- W4-5: interrupts stay polled (1 ms).
- W4-6: pass = "connected" in Settings + the done line + 300 s connected with no WPSS fatal. No DHCP.
- The passphrase is typed on the phone only, never logged and never committed. The gate includes the passphrase canary.

## 42. W4 build (2026-12-11)
**Changed from section 40 (owner to note):**
- How the supplicant starts. The iPadOS 17.7.11 launchd reads its jobs from the signed cache `/System/Library/xpc/launchd.plist`
  (561 jobs), so a LaunchDaemons overlay cannot add a job. W4 uses an existing job instead: `com.apple.wifiFirmwareLoader` (root,
  KeepAlive on crash, started by an IOKit match on the name `AppleBCMWLANCoreFirmwareLoader`). The add-on's `wifi-bin/` is union-mounted
  over `/usr/libexec` (sealed entries stay visible), so `/usr/libexec/wifiFirmwareLoader` is the supplicant. The board publishes the
  matching service once its control socket is up. Section 40 said "a launchd job pointing at the add-on path, no /usr/libexec
  overlay"; that is not possible here without changing the signed cache.
- The launch-constraint exemption (W4-2) is keyed on the CDHash: `amethyst-wifi-lc=<40 hex>` in the boot arguments. Only an image
  whose CDHash is exactly that passes; every other process is checked as before; `sheng-no-lc` stays unset (the image script refuses it).
  The same CDHash is the only entry of a new owner trust module.

**Pieces:**
- Kernel: `patches/xnu/amethyst-wifi-w4.patch` (the LC exemption in `mac_proc_check_launch_constraints`; the `wifi-bin` overlay in
  `native_gpu_addon_prepare` at scratch 0xa00, only with `amethyst-wifi=7`).
- Glue: `AmethystWifiW4.cpp/.h`. With mode 7, W3's thread runs to the self-test scan (W3's 300 s soak is replaced by W4's hold), then:
  WifiNet's classes in an OSMetaClass window, `sheng_wifi_net_start` (en0), the control socket (asteroids' callbacks; bodies never
  logged), the launch service, and the judge. The real transport is installed before the module starts. The socket registers after the scan.
- WifiNet (fork `amethyst-w4`, df46d1d + f6e60a4): `NW_LOG_HASHED`, `NW_NO_AUTOJOIN`, `NW_REQUEST_LOG_LIMIT=64`,
  `NW_NETWORK_CONTROLLER_SHELL`; its static initializer is staged out of `__mod_init_func` (build-touch.py, `AMETHYST_W4=1`).
- Address (W4-3): UniXNU `devicetree.py` with `UNIXNU_WLAN_NODE=1` adds `/arm-io/wlan` (compatible qcom,wcn6750, local-mac-address)
  and `/chosen/mac-address-wifi0`. The address is SHA-256 of a label + the unique chip ID, locally administered, unicast. It is the
  same each boot, written before any daemon, served to the module as `wlan_mac.bin`, and logged only as a hash.
- Supplicant: `.github/workflows/wifi-supplicant.yml` (macOS CI, the owner runs it, no secrets). Then
  `scripts/log/make-w4-addon.py <artifact dir> ~/unixnu/gpu-addon-w4`: the M1 add-on + `wifi-bin/wifiFirmwareLoader` (0755) +
  `etc/wifi/wpa_supplicant.conf` (0644, no network). The owner bundle is M1's + one module with the supplicant's CDHash.
  `check-owner-trust.py --w4` checks both, and `supplicant.cdhash` feeds `amethyst-wifi-lc`.

**Stop codes:** -700 address (DT) · -701 classes · -702 en0 · -703 control socket · -704 launch service · -705 no supplicant in 120 s ·
-706 no join from Settings in 30 min · -707 a join not up in 60 s (a new join or a drop restarts the 60 s) · -708 more than 3 drops ·
-650/-651/-652 WPSS fatal / SMMU fault / link down (W3's) · W3's own codes (-620..-653) before the scan.
Pass: `w4 done verdict=1 step=connected` = station state UP held 300 s, plus "connected" in Settings (owner).

**Gate:** `build-gpu-w4.py`:
- check-wifi-w4.c with 26 mutants;
- check-wifinet-w4.cpp: WifiNet's request table on a fake module, with the passphrase canary (raw, hex, the PMK hex form) and a
  40-network fuzzed scan, checked against every log line; 17 WifiNet mutants (leaks and refusals);
- the W4 source proofs;
- W3's whole gate into touch-build-w4;
- the object/link check.
The macOS half runs in the CI workflow: the module's control-endpoint, cfg80211-control and supplicant fixtures, with the supplicant
fixture's passphrases as a second canary over all their output. These fixtures need Darwin headers.

**Risks:**
- wifid on 17.7.11 may use an association or event layout WifiNet does not know (WifiNet was written against 24A446). It logs
  `unsupported association layout: N bytes` and refuses. That would cost a second boot.
- The seed disables `com.apple.iconservices.iconservicesagent`. That alone may explain the missing icons, apart from lsd's
  IONetworkController wait.

## 43. Order after W4 (owner 2026-12-11)
W4 is done (milestone w4-wpa2-connected). Order: **G8a → G8b → W5 → G8c → G8d** (PLAN-gpu-G8 §13.2).
- **W5 (DHCP/DNS, internet) comes after G8b, timeboxed to about 2 boots.**
- If W5 is not done after them, G8c and G8d go first (the Dec 25 GPU bar), then W5 resumes.
- Until then the G8 images keep W4 (amethyst-wifi=7): Wi-Fi up to the supplicant, the join optional.


### 44. W5 list additions (owner, G8a boot 2, 2026-12-12)
- **No Wi-Fi icon in the status bar.** In G8a boot 2 the owner did not join (w4 row: joins 0, ups 0), so no icon is expected there. In W4b (joined, WPA2 up) no DHCP ran and en0 got no address. Verify in W5: icon after DHCP (IPv4 address + router on en0, en0 primary in configd's State:/Network/Global/IPv4). If it is still missing with an address, check wifid's link/power state reports (Apple80211 requests 103/51 in the w4 row).
- **Settings scan very slow.** The self-test scan takes 3.8 s for all channels at 1 ms polling (W3 decision: interrupts not attached). Settings asked about 7 scans in 10 min and showed 2 networks. Study for W5: interrupts instead of polling (the WCN6750 CE IRQs through our GIC path), the channel list and dwell (active vs passive, DFS channels skipped), wifid's scan parameters (request 51/103 fields) and whether results reach wifid per channel or only at scan end.

## 45. W5 plan (2026-12-17, proposed, not built): internet in Safari, budget 2 boots
Owner: W5 = DHCP/DNS, data path, status-bar icon, faster scans; pass = Safari loads the owner's repo; 2 boots, then G8c (§43).

### 45.1 What W4b already shows (log m5-wifi-w4b/untagged-3bd2577b; corrects §44 "no DHCP ran")
- DHCP worked in about 1 s: Discover → Offer (a private address) → Request → ACK. Router = DNS server (the hotspot), mask /24, lease 3600 s.
- iOS then ran its ARP probe and announcement as normal. en0 kept the address.
- Traffic: 349 packets in, 340 out; ARP 287/294, IPv4 62/30, IPv6 0/15.
- No errors: 0 rx refused, 0 tx refused, 0 stalls, longest frame 1514.
- So link, rx, tx and the lease work. Not seen: whether DNS was answered, whether TCP/TLS connected, and why the icon is missing.
- The logs do not say whether Safari was tried in W4b.

### 45.2 W5 boot 1: try Safari + see each layer (WifiNet only; no supplicant change, so no CI)
Base: the G8b-5 image line (fifo, KB-1 fix, thread dump), amethyst-wifi=7. Fork branch amethyst-w5 from 6ae7cac.

- **a. Traffic by layer** (note_frame, both directions, counts in the 10 s traffic row):
  - DNS queries / answers / answers with no address (udp 53);
  - TCP SYN out, SYN-ACK in, RST in/out, by port (443, 80, other);
  - ICMP, including "unreachable" and "frag needed";
  - IPv4 fragments; largest TCP segment each way.
  - The first 16 DNS and TCP-connect rows each way print as port + result. Remote addresses and names are hashed (as W4's NW_LOG_HASHED); only the router/DNS server address is shown.
- **b. Gateway:** the router's ARP reply seen (yes/no, time); the DHCP renewal at T1 (1800 s) is out of a 600 s boot.
- **c. Icon inputs:**
  - the Apple80211 requests wifid makes after the lease (types 51, 103 and the link-state/power types), each with our reply status;
  - the link-on/off events we post.
  - The icon needs wifid to see power on + associated + link up; configd picks the primary service from that.
- **d. Scan timing:**
  - each scan: who asked (self-test / wifid), channels, active/passive, dwell, start → first result → done ms, results count;
  - whether results reach wifid per channel or only at the end.
- **Phone:**
  - Settings → join;
  - Safari → the repo URL;
  - one Settings scan (pull to refresh);
  - leave it 600 s.

### 45.3 W5 boot 2 (only if boot 1 does not pass)
One fix chosen from boot 1's first failing layer. Most likely candidates:
- **DNS answered but TCP never gets a SYN-ACK:** checksum or segment-size handling on tx; hardware assist flags; MSS/MTU.
- **SYN-ACK in but no data:** rx of large or aggregated frames (A-MSDU), reordering (asteroids' sequence-gap check).
- **No DNS answer:** the DNS server unreachable, or replies dropped on rx.
- **Icon only:** our reply to the link-state request.

If boot 2 does not pass: write the report, then go to G8c/G8d per §43, and resume W5 after them.

### 45.4 Pass and checks
- **Pass (owner):** Safari loads the repo page.
- **Log:**
  - w4 done verdict=1;
  - DNS answers > 0;
  - a TCP 443 connection established;
  - 300 s joined with no WPSS fatal or SMMU fault.
- **Reported only:**
  - status-bar icon;
  - scan time;
  - network time;
  - rejoin after reboot.
- **Stage w5 / milestone scope w5-wifi:** Wi-Fi rows only, like w4b-wifi. GPU codes are not judged; -807/-812 are known from G8b-5. milestone/w5-internet on PASS.
- **Gates:**
  - host test for the classifier (ASan), with mutants: a DNS answer counted as a query, the wrong port, the hash dropped;
  - the W4 gate;
  - chain --no-cache before the boot command.

### 45.5 Decisions (owner)
- **W5-1:** boot 1 = Safari attempt + layer rows (recommended), or rows plus guessed fixes up front.
- **W5-2:** pass = Safari loads the repo + the log rows above + 300 s (recommended), or the old §5 list (NTP, rejoin after reboot, 600 s).
- **W5-3:** icon: diagnose in W5, fix only if it is our reply to one request (recommended); otherwise it goes to the backlog.
- **W5-4:** scans: measure in W5 and change only parameters (dwell, passive-only channels, per-channel results), at most once; interrupts instead of 1 ms polling become a later stage after G8d (recommended, because GIC/MSI routing is a new hardware path). Or attempt interrupts in W5.
- **W5-5:** remote addresses and DNS names hashed in the log; only the LAN router/DNS address in clear (recommended).

## 46. W5 decisions (owner 2026-12-17): all recommendations
- W5-1: boot 1 = Safari attempt + layer rows. W5-2: pass = Safari loads the repo + the log rows + 300 s joined.
- W5-3: icon fixed only if it is one wrong reply of ours, else backlog. W5-4: scans measured + at most one parameter change; interrupts
  after G8d. W5-5: remote addresses and DNS names hashed; the local private router/DNS shown in clear (logs stay local, never pushed).
- Order: W5 → H1 (buttons + PSCI, 1 boot, real power-off/restart proof) → G8c → G8d → G8e.

## 47. W5 boot 1 built (2026-12-17)
- Fork amethyst-w5 b2d9a71 (local): WifiNet NW_LAYER_LOG. 10 s rows: "w5 dns", "w5 tcp connect", "w5 icmp", "w5 tcp payload / arp replies",
  "w5 requests" x2 (type:count/last result), "w5 link". First 16 DNS and TCP-connect rows each way. One-shot lines: "w5 internet: first DNS
  answer at .. first HTTPS answer (TCP or QUIC) at ..", "w5 joined 300 s without a break". Each wifid scan: radio/cache, ms, networks.
- Gates: WifiNet host test + 38/38 mutants, 4 W5 source proofs, builder gate, chain --no-cache PASS. Image boot-m5-w5.img 12b51794, stage w5
  (Wi-Fi scope, milestone w5-internet), screen W5. GPU line = G8b-5's.

## 48. W5 boot 1 result (2026-12-17) and W5 boot 2 plan (proposed, not built; the last W5 boot)
Log logs/m5-wifi-w5/untagged-4f0a53c1 (680 s). Check FAIL: no internet line, no 300 s (owner disconnected at 463 s on purpose).

### 48.1 Where it stops: not the network, Safari's own processes
- **The network works.** DHCP lease in 1.1 s. At 377 s: 4 DNS queries to the router, 3 answered (1 NXDOMAIN), then QUIC (UDP 443) with
  a public server: 14 out, 30 in, frames up to 1514 bytes. rx refused 0, no buffer 0, tx refused 0, no ICMP errors.
  The "w5 internet" line did not print because of a bug in our row: only TCP frames checked for it, and Safari used QUIC.
- **Safari's page processes never ran.** 12 x com.apple.WebKit.WebContent and 2 x com.apple.WebKit.Networking were killed at launch:
  "AMFI: Launch Constraint Violation (enforcing) ... (Constraint not matched)", with the failure on the process itself (its self
  constraint), launch type 1. 10 crash reports: EXC_CRASH SIGKILL - CODESIGNING at _dyld_start. Without them no page can load
  (the loading bar stays). The 3 binaries (WebContent, Networking, GPU) are in the system image (/System/Library/ExtensionKit/Extensions),
  LZBITMAP-compressed there, so their constraint blobs were not decoded offline.
- **Router 0.00 MB:** the phone sent about 170 packets in the whole joined time, mostly 42-60-byte ARP plus 4 DNS and 14 QUIC
  packets: a few tens of KB, which rounds to 0.00 MB.
- **Also seen, not blocking:** the phone ARPs the router about once a second in bursts. Every request is answered within 10 ms.
  Unicast to our MAC is correct (the DHCP replies' destination hash = our address's hash). Noted for later.

### 48.2 Join timing ("Unable to join", then connected)
- Join request 238.51 s → the supplicant starts authenticating at 258.96 s (20.4 s) → associated + keys 259.04 s (81 ms of radio
  work) → DHCP 1.1 s. W4b had the same 20.4 s gap (229.0 → 249.4), so it is a fixed wait, not radio or scanning luck.
- The 20 s is spent in the supplicant before its first authentication frame. The kernel log does not show what it waits for.
  wifid gives up before that and Settings says "Unable to join"; the link comes up 20 s later and wifid accepts it.
- No safe one-line fix is known yet. Boot 2 logs the supplicant's control commands (command numbers and times, no bodies) during a
  join, so the wait is named. The fix follows in a later Wi-Fi slot.

### 48.3 W5 boot 2 = one fix + logs
- **a. WebKit launch constraint (the fix):** extend W4's narrow launch-constraint pass, under a switch (amethyst-webkit-lc=1), to exactly
  3 images: /System/Library/ExtensionKit/Extensions/{WebContentExtension.appex/com.apple.WebKit.WebContent,
  NetworkingExtension.appex/com.apple.WebKit.Networking, GPUExtension.appex/com.apple.WebKit.GPU}. Each must be a platform binary
  validated by the static trust cache (Apple's own image at that path; anything else stays checked). Log the first 4 passes per binary.
- **b. Join trace (log only):** from the join request until connected or 60 s: each supplicant control command and module event, with
  its number and ms since the request.
- **c. Our row fix:** the "w5 internet" line is also checked on QUIC frames, with a host test case.
- **d. 123 geometry probe (kernel only, no CI):**
  - one row with the screen image size and stride, the panel size, how the display places the image (crop/scale/offset), and the touch
    range → HID range → points mapping;
  - at the first 3 presses that start in the keyboard's bottom row: a 128 x 12 luminance map of the screen's bottom 120 pt as drawn at
    that moment (key shapes only: no text field, no suggestion bar), plus that press's down point in panel pixels and in points;
  - amethyst-touch-pos=2 for the owner's calibration taps (first 64 presses only).
  - This shows where "123" is drawn against where its taps land in points. The hit-tested key is not readable from the kernel; it is
    inferred from the drawn layout. A simple scale/offset mismatch gets its fix in H1 (the next boot), because the data only exists
    after this boot. Otherwise it goes to G8d with the data.
- **Pass (unchanged, §46):** Safari loads the repo + w4 done verdict=1 + "w5 internet" + "w5 joined 300 s". Keep Wi-Fi on for 300 s
  after the join.

### 48.4 Decisions (owner)
- **W5b-1:** the WebKit pass keyed on exact path + platform binary from the static trust cache (recommended, no offline decoding), or
  pinned CDHashes (needs an LZBITMAP decoder first; at least one more step).
- **W5b-2:** join timing logged only in this boot, fixed later (recommended), or attempt a blind change (not recommended).
- **W5b-3:** 123 probe kernel-side (screen pixels + geometry, no CI; recommended), or an iOS-side probe (keyboard frame/key rects and
  hit-test from inside iOS: a CI-built add-on injected into the keyboard process, a new trust/launch path, likely more than one boot).
- **W5b-4:** if Safari then loads but a new WebKit failure appears (sandbox, GPU process), stop W5 there: report and move to H1.

## 49. W5 boot 2 built (2026-12-17)
Decisions W5b-1..4 all recommended (owner). Sources ac40c71 + cd6f03a + 4b7f2ef (fork amethyst-w5b 69a9e88, local). Gate PASS (build-gpu-w5b.py,
8 W5-boot-2 source proofs, probe mutants caught), chain --no-cache PASS (270 mutants, replay 0 failed), image ~/unixnu/boot-m5-w5b.img
sha 71f69b76, stage w5b, boot stamped. Command line ~990/1000: amethyst-color=1 and amethyst-exc-log=15 dropped, amethyst-webkit-lc=1 and
amethyst-touch-pos=2 added. Found while building: the display shows iOS's surface top-left 1:1 (no scaling) while touch maps the whole
1366 x 1024 pt range: the probe measures that (fix in H1 if it is the whole story).

## 50. W5 boot 2 result (2026-12-17) and backlog (W5 closed)
Report ~/unixnu/REPORT-boot-m5-w5b.md. Check PASS (Wi-Fi scope), 0 resprings, milestone w5-network.
- Wi-Fi done: connected 300 s, DNS/QUIC/TCP answered, "w5 internet" printed. W5 ends here (W5b-4); next H1, then G8c.
- **Safari (backlog S-WEB):** the launch-constraint pass works (all 3 WebKit processes pass). The new block is
  `Sandbox: com.apple.WebKit.GPU deny iokit-open-service AGXAccelerator` (45+ times): the content area goes black, "Can't Open Page".
  Smallest fixes, cheapest first (plan only):
  1. No build: in Safari, Settings > Apps > Safari > Advanced > Feature Flags, switch the GPU Process flags off (DOM rendering,
     canvas, WebGL, media) so WebContent draws in its own process. The owner can try it on any later boot; it tells whether the GPU
     process is the only block.
  2. Kernel: a narrow MAC pass for com.apple.WebKit.GPU (same rule as amethyst-webkit-lc: exact path + static trust cache) on the
     iokit-open-service check for our accelerator, plus WebKit.GPU in the GPU driver's client list (amethyst-gpu-clients). Needs a
     look at how the GPU driver's 8 clients reach Metal, since backboardd gets the same deny on AGXDeviceUserClient and still works.
- **Join timing (backlog J-20S):** the join's interface reopen (nw_cfg80211_begin_attempt: dev_close/dev_open) waits for ath11k's scan
  timeout (max_scan_time 20000 + 200 ms) on a firmware scan that never reports done. Then the first auth times out in 21 ms, followed
  by a 6.1 s rescan. Fix: cancel and wait out a running scan before the reopen (or no reopen per attempt), and authenticate on the
  scanned channel first. Target join about 1 s. One Wi-Fi slot, with the join trace kept.
- **123 (to G8d):** the surface = the panel (1220 x 2712, 1:1), touch is linear, and the keyboard rows line up vertically. iOS lays
  the keyboard out wider than the screen (left margin about 16-22 %, right end cut), and a tap inside the drawn 123 key (x 0.20)
  did nothing. Not a scale/offset: no H1 fix. G8d (iPad layout on a 20:9 panel) takes the probe data.

## 51. W5c A8 (2026-12-23): default-route rows + fallback, and the plan for the real fix (why en0 is never primary)

### 51.1 A8 (built, owner-approved): what went in
- Kernel (amethyst-w5c.patch, bsd/net/rtsock.c + one call in kern_event.c), own mask bits in amethyst-webkit-lc:
  65536 = `[w5r]` rows: one row per default route add/change/delete on the routing socket (pid, process, v4/v6, general or tied to
  one interface, gateway kind, error; never an address). 131072 = fallback: 20 s after our DHCP lease, if there is still no general
  default v4, the kernel adds one via en0 to the lease's router and logs that WE added it. Never over one iOS made; if a process adds
  its own general default, ours is deleted first; ours is removed on link down, NAK, lease end without renewal and a lease with
  another router; added again 20 s after the next lease.
- WifiNet (Wi-Fi pin df7bf1c): our own DHCP ACK (router, lease time) or NAK goes to the kernel through `sheng_wifi_dhcp_hook`.
- Image a8 = A7 + both bits = webkit-lc 260087.

### 51.2 Answers checked before the build
- (a) NECP (xnu-10063 necp.c): with no remote address the path check looks up 0.0.0.0 through `rtalloc1_scoped` with the client's
  bound interface (none for Safari) and takes the route's interface. A general default route satisfies it. Adding a general default
  also sets the kernel's primary interface (route.c `set_primary_ifscope`). PROVEN from source; not proven on the phone.
- (b) DNS: configd's DNS configuration takes its default resolver from the primary service. With no primary there are only scoped
  resolvers, so Safari will likely go from -1009 "not connected" to -1003 "server can't be found". GUESS (from configd design; the
  21H461 binary was not disassembled). No small safe kernel fix: DNS is configd's state, not the kernel's. The fix is the real one below.
- (c) configd/IPMonitor deletes only the routes it installed itself (it keeps its own list). It should leave ours alone. GUESS; A8
  logs any delete/change of ours with the process that did it.

### 51.3 Real fix: why en0 is never primary (plan only; 21H461 files read: configd, IPConfiguration, wifid, captiveagent)
Findings (strings and imports only, from the root image):
1. **wifid holds the rank.** wifid imports `SCNetworkInterfaceSetPrimaryRank` and logs: "no link on interface. Setting primary to
   never.", "setting interface rank %s for network %@", "setting interface rank %s : reason %s", "joining from UI. Setting interface
   rank kSCNetworkServicePrimaryRankDefault", plus `isInterfaceRankingInProgress`, `AdaptiveInterfaceRanking` and a symptoms "cellular
   outrank" path. configd (IPMonitorControl, built-in IPMonitor) logs `%s[%d] SetInterfaceRank(%s) = %s (%u)` and
   `rank = 0x%x (source=%s)`. LEADING SUSPECT (GUESS): wifid set en0 to Never (link state it reads from IO80211, or ranking in
   progress) and never set it back to Default. Rank Never = scoped routes only = exactly A7's picture.
2. **IPConfiguration checks the router by ARP** after the lease on Wi-Fi (`RouterARPVerified`/`RouterARPTimedOut`,
   `service_resolve_router ... started`, "ARP router %d.%d.%d.%d: no response"), using its own ARP session (BPF). If our en0's BPF
   does not see the ARP reply, it publishes `RouterARPFailure`, which IPMonitor handles (rank effect not read). SECOND SUSPECT (GUESS).
   Kernel ARP itself works (A7 QUIC through the router).
3. **captiveagent** is only the HTTP prober (captive.apple.com, WISPr), started on demand by Mach lookup. The policy lives in the
   CaptiveNetworkSupport configd plugin (bundle Enabled, Requires IPConfiguration + PreferencesMonitor; its code is in the dyld cache,
   not read, disk) and in wifid (`_kCNS...` properties, `CaptiveBypass`). captiveagent never starting = nobody asked for a probe,
   which fits "the evaluation never started" more than a launch constraint. Not a disabled job (A7: none of the 37 disabled jobs is
   a network job). GUESS.
4. **No `com.apple.captive.control` preference** appears in configd, wifid, captiveagent or IPConfiguration. It could be in the
   CaptiveNetworkSupport code in the dyld cache (not read). wifid has a per-network `CaptiveBypass` property instead. Unknown.

Next steps (one boot each, kernel-side and log-only first):
- R1 (log-only): `[w5p]` rows: BPF opens on en0 and ARP frames out/in on en0 with sender/target kind only (router / us / other), to
  prove or rule out suspect 2. Also the IO80211 link state wifid reads (our WifiNet link/power properties at each wifid query).
- R2: route wifid's and configd's os_log for "rank"/"SetInterfaceRank"/"ARP" to msgbuf (the exc-log style hook already used for
  launchd/MIG), to see the rank value and its source. Proves suspect 1.
- R3 (fix, after R1/R2): if wifid sets Never on "no link", make WifiNet report the link the way wifid expects; if router ARP fails,
  fix the BPF input tap on en0. Then drop A8's fallback (keep the rows).

## 52. W5c A8 result and A9 (2026-12-23)

A8 booted stamped (kernel built 17:36). Home Wi-Fi joined, router page loads, public address "not connected".
- [w5r]: WE added the general default via en0 at lease+20 s, error 0. Nobody deleted or changed it. configd later added only an
  en0-SCOPED default (about 62 s after the lease) and never tried a general one: en0 never became primary.
- [w5n]: MobileSafari and WebKit.Networking paths satisfied on en0. WebKit opened TCP to a public :80 (answered, about 0.3 s) and :443
  (TLS plus a short reply, held open). So answer (a) held: the route and the path are fine. mDNSResponder never queried for WebKit
  (guess: no primary service = no default resolver, so the redirect's host name fails as -1009).
- wifid rank (code read, 21H461): Never is set first and Default is restored by WiFiAIRAgent's callback, which finishes at once unless
  the network is multi-AP AND a realtime app is active. Probably not the cause. SoftAP op-mode bit 4 also sets Never (not our case).
- Cause (proven in code, effect on primary a guess): WifiNet calls bpf_attach on en0 but never bpf_tap_in/bpf_tap_out, so no BPF
  reader sees a frame. IPConfiguration's router ARP over BPF times out (60 s each round: A8 bpf0 held 273.1-333.3 s, then configd's
  scoped route at 333.28 s; A7 same 60 s cycles). Router ARP failure keeps the service off primary.
- A9 fix: bit 524288 = WifiNet taps every received frame (whole, before the header split) and every sent frame into BPF.
  amethyst-webkit-lc=784375 (A8 + 524288, same 6 digits). Proof rows already in A8: bpf0 attach/close times (short = ARP answered)
  and [w5r] rows (a configd general default = en0 primary). No CPU rows in A9; A9-cpu follows after Safari is tested.
