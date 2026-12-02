# PLAN-wifi: WCN6750 Wi-Fi on amethyst (iPadOS 17.7.11, xnu-10063.141.1). PLAN ONLY, nothing built (2026-12-02)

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

### W0: read-only survey (no writes at all)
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

## 6. Decisions for you

1. **Live base tree.** May I give you the commands (section 7) to pull `/sys/firmware/fdt` and `/proc/device-tree/reserved-memory` once? Without it, the WPSS node, the reserved memory (MSA at 0xa6400000) and the supplies rest on downstream and mainline only.
2. **Firmware source.** Recommended: (a) read in place from the modem partition, read-only, the asteroids way. The alternative is (b) embedding from `~/unixnu/wifi-fw` (outside git) in local images only. (a) adds a UFS read path (no writes, proof required).
3. **Code base.** Recommended: asteroids' BSD-2-Clause-Patent Qcom stack for W0-W2. HakiOS is the design reference for W2-W5, unless its author gives an SPDX statement (APSL-2.0 or MIT) for `drivers/board` and `kernel/lx`.
4. **WLFW code.** ath11k's own qmi.c on the shim (less code, as HakiOS ended up), or a small own WLFW first (easier to bound in W2)?
5. **Interrupts.** Start W3 with 1 ms polling (no GIC changes; HakiOS's `wifi_irq=0`) and route MSIs later, or route SPI 768-795 from the start?
6. **Power rails.** If W0 shows S1B/S2B/S3B/S1J off at handoff, may W1/W2 add PMIC writes (a new hardware write, its own approval)? HakiOS relies on the bootloader and never writes them.
7. **Stop policy.** W1 leaves the DSP running until reboot and never stops it on failure (recommended, because of the reset hazard). A cooperative stop comes later as W1s.
8. **Security scope.** WPA2-PSK only for W4 (WPA3/SAE later or never). And the MAC: from `wlan_mac.bin`, or derived like Ath12k (chip ID), or a boot arg like HakiOS?

## 7. Owner-run commands for W0 preparation (Android, root; review before running)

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
