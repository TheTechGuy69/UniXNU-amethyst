# PLAN-wifi: WCN6750 Wi-Fi on amethyst (iPadOS 17.7.11, xnu-10063.141.1). PLAN ONLY, nothing built (2026-12-02; owner decisions and W0 code plan 2026-12-03, sections 9-11)

This is a host-only study. No phone commands were run and no image was built. No vendor firmware is on this host or in git.

Subagents: 3 Sonnet agents, read-only research only, each in its own worktree under `~/unixnu/.scratch/wifi-wt/`:
- **A**: HakiOS code, docs and licence.
- **B**: the amethyst DTB mapped against downstream volcano and mainline milos.
- **C**: the XNU 12377 vs 10063 API diff and what iPadOS 17 wifid expects.

The agents could not write files, so their reports came back as text; the facts below are taken from them. I read the key sources myself: the HakiOS file layout and NOTICE, the UEFI memory map, PLAN-gpu-G5 PAS, and asteroids `AdspProbe.cpp` / `Qcom*`.

Read-only source pins (all in `~/unixnu/.scratch/`, outside every repo):

| Source | Pin | Local path |
|---|---|---|
| HakiOS | oosexgang/hakios-xnu-kernel d07af09 (2026-12-01) | `wifi-src/hakios-xnu-kernel` |
| Ath12kWifi | UniXNU/Ath12kWifi 61c3fac (2026-11-28) | `wifi-src/Ath12kWifi` |
| Downstream DT | NullDebris android_kernel_nothing_sm7635-devicetrees d02a4c84 | `wifi-wt/b-dtb/.scratch-b/nothing-dt` |
| Mainline Linux | 693c2e04 (milos.dtsi, ath11k) | `wifi-wt/b-dtb/.scratch-b/linux` |
| xnu-12377 | xnu-12377.121.6, sparse | `wifi-wt/c-api/.scratch-c/x12377` |
| asteroids | rootstockos/UniXNU-asteroids bbf26b0 | `asteroids-src` (already here from G0) |

## 0. Summary

1. **Best base: asteroids, not HakiOS.** asteroids targets the same SoC (SM7635, Nothing Phone 3a). It already starts a remote DSP (the ADSP) through TrustZone PAS, using its own SCM, MDT, SMEM, SMP2P, IPCC, GLINK, QRTR, AOSS-QMP and RPMh code. This ran on hardware: audio played, the mic recorded (porting.toml T38-T97). Its licence is BSD-2-Clause-Patent and it reads firmware in place from the modem partition (`AdspFirmware.c`, read only). WPSS is the same pattern with PAS id 6. Files: `package/Qcom*.{c,h}` (about 1450 lines), `AdspProbe.cpp` (698), `ShengQrtr.c`, `FatVolume.c`, `AdspFirmware.c`.
2. **HakiOS supplies the Wi-Fi half: the WLFW exchange, ath11k on a LinuxKPI shim, a WPA2 supplicant and apple80211 ioctls.** It was seen working on one phone only, redwood (POCO X5 Pro, an SC7280-family SoC), never on SM7635. Seen there: WPSS boot, WLFW, scan, WPA2-PSK join, DHCP and HTTPS at 15 Mbit/s. Its licence is **ambiguous** (section 1.3).
3. **Board resources (section 2).** The amethyst overlay's icnss2 node equals downstream volcano-qca6750.dtsi in every value checked:
   - WLAN stream IDs 0x1400/0x1401 on the apps SMMU (the one touch and UFS already use; not the GPU SMMU);
   - 32 MSI SPIs 768-799;
   - MSI doorbell at 0x17110040.
   The base SoC tree (remoteproc, IPCC, smp2p, reserved memory) is not on this host. It comes from downstream and mainline, and needs the owner's live `/sys/firmware/fdt` to confirm.
4. **XNU API (section 3).** For in-kernel code, 12377 and 10063 differ only by a missing header (`vm/vm_kern_xnu.h`, one-line shim). Every ifnet, mbuf, bpf, kern_event, lock, thread and IOService call has the same signature and layout.
   - iPadOS 17's wifid uses the same SIOCSA80211/SIOCGA80211 ioctl fallback that HakiOS serves.
   - wifid's launchd job needs `/arm-io/wlan` in the ADT (`_LimitLoadToDeviceTree = ["wlan","marconi-wifi"]`).
   - The 21H461 association request is **856 bytes**, the scan request **5520**. HakiOS's minimum-size checks accept both.
5. **Firmware through TrustZone (section 4): yes in principle.** It works like the zap: PAS init_image / mem_setup / auth_and_reset, with id 6 and region 0x9bb00000 + 25 MiB. That region is inside UEFI's PIL_Reserved, outside XNU's window. The files must be the phone's own: TZ checks the OEM signature, as it did for the zap. Unlike the zap, a WPSS start needs CX/MX votes, an AOSS "load_state" message and an SMP2P handover. A forced stop can reset the phone (HakiOS wifi.c:89-113, 3067-3075).
6. **Stages W0-W5 (section 5).** Each stage sits behind a new boot arg `amethyst-wifi=<stage>` (absent = 0 = nothing runs). Each one waits for your approval. Section 6 lists 8 decisions for you.

## 1. HakiOS: what it is, what was seen, licence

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
| ASSOCIATE (20) | **856** | layout up to the key at +72 = HakiOS's; HakiOS needs ≥ 0x88. Darwin 16 used 592, 24A446 656. Ath12k WifiNet may check exactly 592/656 (unverified) |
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

## 5. Stages

Rules that hold for every stage:
- `amethyst-wifi=N` runs stage N and every stage before it; absent or 0 means no code runs.
- The probe starts late, after home screen, in its own thread, as the GPU probes do.
- Every wait has a fixed count and a clock bound.
- No storage writes; no rail, pin or clock writes unless the stage says so.
- Logs go to `[wifi]` rows through BootLog.
- Two images per stage: `-1` without log, `-2` logged.
- `unixnu_build.py` stages and `stages.toml` expect/forbid lines, as for G7.

### W0: read-only survey (no writes at all). Superseded in detail by section 10 (no IPCC, GIC or PMIC reads; PMIC = option R8)
- **Reads:**
  - SMEM header and partition table (items 478/479/480/616/617 present?), the SMP2P 617 item (WPSS state from a previous boot);
  - IPCC client 24 enable/status;
  - AOSS QMP header;
  - RPMh cmd-db entries cx.lvl, mx.lvl, xo.lvl;
  - apps SMMU SMRs, for any SMR matching 0x1400 and its S2CR;
  - TLMM gpio44/45/53 config and in/out;
  - PMIC S1B/S2B/S3B and S1J enable state over SPMI (read only, if that path exists; else skip);
  - GIC SPI 768-799 and 579 enable state.
- **Firmware:** the files in place (decision 2a: lookup and directory listing only), or the embedded copy. Check the sha256 and parse the mdt (segments, total size against 25 MiB, hash segment present).
- **Host:** `check-wifi-w0` covers the mdt parser with the real headers, the mutants and the reads list. Disassembly proves 0 stores to MMIO.
- **Owner first:** pulls the live base tree once (decision 1) and lists the firmware directory. Commands are in section 7; the owner runs them.
- **PASS:** every read returns, the mdt parses, all segments are found, the sha256 matches the pin, and the home screen comes up as before.
- **Risk:** low (reads of mapped regions). A read of an unclocked block can hang: the list holds only blocks the UEFI map already maps, and IPCC/AOSS are already read by asteroids on the same SoC.

### W1: DSP up (first writes: PAS and power)
- **Port:** asteroids `Qcom{Scm,Mdt,Smem,Smp2p,Qmp,Rpmh}` into a new `AmethystWpss` probe (`AdspProbe.cpp` shape, PAS id 6).
- **Order:**
  1. RPMh votes CX and MX (TURBO) and XO;
  2. AOSS load_state wpss on;
  3. SMEM: allocate item 616 (SMP2P out, entries master-kernel and wlan);
  4. init_image, then mem_setup, then copy the segments, then auth_and_reset;
  5. wait ≤ 5 s for slave-kernel ready (bit 1) and handover (bit 2) through the IPCC SMP2P doorbell (polled at 1 ms if the interrupt is not routed);
  6. drop the proxy votes after handover.
- **Leave it running:** no stop at the end. A cooperative stop is a separate, later sub-stage (W1s), never on a timeout.
- **Writes, all guarded and listed with addresses in the stage report:** RPMh TCS, AOSS message RAM, SMEM item 616 (allocated through the SMEM lock), IPCC send/clear, the PIL region (TZ-owned after mem_setup), the SCM calls.
- **PASS:**
  - all SCM results 0;
  - ready and handover seen, with times;
  - the WPSS watchdog SPI 579 stays quiet for 600 s;
  - no fatal bit, no SMMU fault;
  - home screen, and normal shutdown via the owner.
- **Stop rules:**
  - TZ refuses: log, no further call, no shutdown call, reboot.
  - No ready in 5 s: leave everything, log `w1 STOP: DSP STATE UNKNOWN`, reboot. **Never** PAS shutdown without stop-ack (the HakiOS reset hazard).
- **Risk: medium-high.**
  - A hung SMC hangs one CPU (Power + Volume Down).
  - A wrong vote leaves rails off (the DSP then never reports ready).
  - A wrong SMEM write can disturb other subsystems' items: allocate only through the SMEM lock, item 616 only.

### W2: firmware handshake (GLINK, QRTR, WLFW)
- **Transport:** GLINK over SMEM (items 478-480, IPCC client 24 signal 0), channel IPCRTR, then QRTR (asteroids `QcomGlink`, `QcomQrtr`, `ShengQrtr.c`), then QMI WLFW service 0x45 (instance 0x03).
- **WLFW exchange** (ath11k qmi.c order):
  - host capability, indication register;
  - firmware capability: chip id, board id, firmware version, radio register window;
  - BDF download (board data from the phone);
  - regdb download;
  - wlan_cfg (CE/SVC pipe tables) with the shadow registers;
  - wlan_mode mission.
  - No M3 on WCN6750.
- **The MSA region:** ath11k WCN6750 uses the fixed 12 MiB at 0xa6400000 (TZ/firmware side, `use_tz`); our kernel only has to keep it unmapped.
- **Choice of WLFW code (decision 4):** the ath11k qmi.c path (fetched, BSD) or a small own WLFW. HakiOS shows both.
- **PASS:**
  - the capability reply logged (chip id family 0xb on redwood; ours to be recorded);
  - BDF and regdb accepted;
  - calibration done;
  - "ready" indication;
  - mission mode accepted;
  - no SMMU fault, the DSP alive for 600 s.
- **Risk: medium.** Protocol only, but cold-boot calibration drives the RF front end (supplies must be right: W0 shows whether the bootloader left S1B/S2B/S3B/S1J on).

### W3: scan
- **apps SMMU context for SIDs 0x1400/0x1401:**
  - a free SMR + S2CR + context bank, as touch 2a did for its SE;
  - a page table over the IOVA pool 0xb0000000 + 256 MiB;
  - the doorbell window 0xc0000000 mapped to 0x17110040.
- **Driver:** ath11k (core, hal, ce, htc, wmi, dp) on the LinuxKPI shim; CE rings; MSI on SPI 768-795 (or 1 ms polling first, decision 5).
- **Scan path:** WMI start-scan, results into the log. Then the apple80211 ioctl handler with GET 11 / SET 10, the ADT `/arm-io/wlan` node, `/chosen/mac-address-wifi0`, and BoardWLAN registry objects, so Settings lists networks.
- **PASS:**
  - kernel scan sees ≥ 1 access point with SSID, BSSID, channel and RSSI;
  - wifid starts (launchd honours `_LimitLoadToDeviceTree`);
  - Settings shows the Wi-Fi switch on and lists networks;
  - 0 SMMU faults;
  - no panic.
- **Risk: medium.** The new SMMU context is a new hardware write: you approve its write list before the build, as for touch 2a and G3c. A wrong SID or a stale stream can fault or corrupt memory (wifi.c:3363).

### W4: connect (WPA2-PSK)
- **Join:** SET 20 ASSOCIATE (856 bytes on 21H461), then the in-kernel supplicant (4-way, group key; HakiOS `lx_wpa.c` design), keys to the firmware, link up (event 4), ASSOCIATE_RESULT (21).
- **PASS:** joins your WPA2 network from Settings; link up; RSSI and bars (LQM 39); stays associated 600 s; rejoins after Wi-Fi off/on.
- **Known gaps:**
  - WPA3/SAE is not supported (use WPA2 or a WPA2/WPA3 mixed AP);
  - the password may not be stored (Ath12k saw keychain error -25291);
  - HakiOS saw empty wifid scans after a Control Center off/on.

### W5: DHCP and internet
- **What it adds:** en0 data path, ifnet input/output with chained receive; configd DHCP.
- **PASS:**
  - DHCP lease within 30 s of join;
  - DNS and Safari load an HTTPS page;
  - a speed test logged;
  - 600 s without a panic;
  - no SMMU fault;
  - temperature recorded.
- **Later (not in this plan):**
  - throughput (Ath12k: receive chains, no extra copy);
  - power save;
  - 40/80 MHz;
  - cooperative stop and restart (W1s);
  - Bluetooth (same chip, the BT node is missing from the overlay).

## 6. Decisions for you (answered 2026-12-03: section 9)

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

## 10. W0 code-level plan: read-only survey (nothing built)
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
