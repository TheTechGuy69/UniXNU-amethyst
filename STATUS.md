# Amethyst (Redmi Note 14 Pro+, SM7635) bring-up status

Boots are `fastboot boot` images (nothing is flashed to a boot partition). Partitioning and the root image write were done by the owner on 2026-11-18 (see Milestones); the root is mounted read-only and no kernel in use can write the medium. Updated 2026-11-18.
Device results are as reported from the phone; build results are from this tree. Branch `ramroot-userspace-ok`.
**To resume in a fresh session read `HANDOFF.md` first** (rules, layout, hashes, next-step plan). This file is the short status.

## Milestones

| Milestone | Tag / commit | Result |
|---|---|---|
| E/P cluster tags boot (AMP patch from OddlyLabs/unixnu-fuxi) | `0f1774a` | Kernel passes `ml_parse_cpu_topology` and reaches the root device wait |
| Static stub as PID 1 from a RAM root (`rd=md0`, N4KROOT mockfs) | `ramroot-userspace-ok` | Stub printed "UNIXNU USERSPACE OK" on screen |
| Unchanged iPadOS 17.7.11 launchd and dyld from `md0` | `realinit-dyld-ok` | libignition ran in launchd, then dyld stopped: no `libSystem`, no dyld cache |
| Hardware report stub (diag5) | `15643d1` | Report printed; stub realigns SP at entry (kernel only 8-aligns it) |
| SMP (diag6, diag7) | `cc99d05` | See below |
| Own owner key and Linux policy signer | UniXNU `e0e2ee3` | RSA-3072 key outside git (`~/unixnu-keys/`); OS (1,483,785 blocks, 54 s) and SystemOS (806,400 blocks, 13 s) signed and C-verified on the host; fixture tests pass |
| diag8: VerifiedRoot anchor proof | `42906b6`, tag `diag8-vroot-verified` | **VERIFIED on hardware** (banner, all ten PASS lines, rebooted itself): the kernel's own RSA/SHA path accepted a volume signed by our key and refused every tamper. RAM only; this is not a mount or a UFS read |
| T0 (diag9): read-only UFS readiness | tag `t0-readonly-ok` | **READ OK on hardware**: 236.5 GiB, GPT primary + backup OK and identical, 33 of 64 entries, userdata 2,539,520..61,997,050, 8 of 8 blocks read, 0 errors, rebooted itself |
| Wipe-split partitioning (owner ran it) | partitioner tag `wipe-mode-review` | `unixnu` = LBA 53,608,192..61,996,799 (32 GiB, sda34), `userdata` = 2,539,520..53,608,191; Format Data; Android booted to setup; both GPT copies verified |
| Route A root image written | `WRITE-PROCEDURE-unixnu.md`, `scripts/write-unixnu.sh` | 8,948 MiB image (`fd43ee70…`) written to `unixnu` and verified by the owner |
| Route A with a 256 MiB payload | boot image `6f44de42…` | **did not boot**: Booting OKAY then back in fastboot (259 MiB decompressed > the 256 MiB Kernel region) |
| **Route A, 160 MiB payload: root from `unixnu` + launchd** | tag `routea-launchd-ok`, boot image `5fb494bc…` | **PASS on hardware**: VerifiedRoot accepted the read-only root and SystemOS; launchd ran boot tasks with the shared cache (UMD_INIT, mount-phase-1/2, data-protection, keybag, init_featureflags, ...); errno 30 read-only errors; stopped at `tzinit: Unable to locate data: resetting to system partition`, pid 17 exited (exit 30), panic `(tzinit[17]) exited` = the predicted "no Data" boundary |

## SMP: 8 of 8 CPUs working, RAM-only

Kernel arguments: `sheng-smp=1 armcpu-spi-ipi=1 armcpu-self-ipi=1`, in addition to the safety arguments
(`sheng-log=0 sheng-data-persist=0 native-ufs-root=0`).

diag7 result: `hw.ncpu=8`, `hw.activecpu=8`, perflevel0 (Performance) physical 4/4 and logical 4/4, perflevel1 (Efficiency)
4/4 and 4/4. cpu0 is the boot CPU (no `CPU_ON`); cpu1 to cpu7 returned PSCI `SUCCESS` and reached step 7.

- diag6 saw `hw.activecpu=7`; with diag7's data that was most likely one core coming up late, not a failed core.
- `CPU_ON` is PSCI over `smc` (DT `/psci`), entry is the kernel's physical reset vector; `armcpu-spi-ipi=1` routes IPIs through
  software-pended SPIs and `armcpu-self-ipi=1` clears `SIGPdisabled` so XNU can send IPIs (without it, earlier amethyst builds hung).
- `hw.armcpu_smp` (patches/xnu/amethyst-armcpu-smp-sysctl.patch) exposes ArmCpu's per-core bring-up counters to userspace.
- Not yet recorded: how the 120 s run ended and how warm the phone got. Earlier builds on the userdata-based track hung when
  8 cores ran at boot clocks without a governor; the working theory there was heat.
- `hw.cpufamily` reads `0x0` (the cores are not Apple cores).

## Other milestones in the same table's order of events

- AMP fix (E/P cluster tags, `0f1774a`): kernel passes `ml_parse_cpu_topology`.
- `rd=md0` RAM root and static stub as PID 1; real iPadOS `launchd` + `dyld` ignition (libignition ran; dyld then lacked
  libSystem and the shared cache). 4416 MiB RAM visible; `reboot(0)` works from the stub.
- Partitioner Inspect (IOS4Amethyst/Amethyst-UniXNU-Partitioner 0.5.1, OrangeFox): run 1 UNSUPPORTED (`/metadata` mounted),
  run 2 **SUPPORTED WITH WARNINGS** after unmounting `/metadata`; warnings: F2FS encrypt feature set (decrypt /data in
  recovery before planning), read-only F2FS resize probe inconclusive. No OTG yet. Nothing has been partitioned.
- Upstream request: https://github.com/andr0d1v/UniXNU-amethyst/issues/2 (V60 inputs or a reproducible path). Unanswered.

## Images and hashes (SHA-256, first 16 hex; all RAM-only `fastboot boot` images in `~/unixnu/`)

| Image | Hash | What |
|---|---|---|
| `boot-diag4.img` | 79596c23a5f2a45d | static stub root |
| `boot-diag5.img` | a37a3a9977ca1a3f | hardware-report stub |
| `boot-diag6.img` | 2d882b366ed8d4a9 | + SMP |
| `boot-diag7.img` | b42d327c77b4a37f | + SMP self-IPI, `hw.armcpu_smp` report: 8/8 CPUs |
| `boot-diag8.img` | 024b9e9bee38c3890df063262c411ab821f7de6283f9b20cf930e5b1680a344a | VerifiedRoot anchor proof, **VERIFIED** |
| diag8 kernel | 804c35a5e02e0f0373eeaaeea2cdb344441bede8a6fa35e168b75c69ec614a75 | `~/unixnu/artifacts/diag8/kernel-diag8.macho` |
| pre-diag8 kernel | 747aec8f6fefccc9277d074c5156b909c33c9308cddb84f9cecaae6807d46b2f | `~/unixnu/backups/pre-diag8/kernel/` |

Owner public key SHA-256 (DER) `f1ae0d6c0ccf9fb8…`; anchor (395 bytes) SHA-256 `baea12fe50f180e1…`. Policies (host only, untracked):
`UniXNU/build/owner-policy/{OS,SystemOS}/manifest.bin` (`24b54b93…`, `a7ae67cd…`). The private key is never in git.

## Next (details in HANDOFF.md)

1. A writable Data volume (RAM seed): section 14 of HANDOFF.md is the plan; nothing built yet.
2. Watchdog-unavailable override, AppleKeyStore stand-in, then the CPU display presentation path toward SpringBoard (plan in HANDOFF.md 15).
3. GPU add-on later (GitHub fork, own `ARTIFACT_PASSPHRASE`).

## Storage options (historical, 2026-11-16: superseded for the root by the `unixnu` partition; kept for the Data question)

Fastboot facts from `fastboot getvar all` (run by the owner): no staging or append capability (only
`parallel-download-flash`); `max-download-size` is 805306368 (768 MiB); `userdata` is `0x38B3FFB000` (about 243 GB);
slot a is active and successful.

The root and the dyld shared cache do not fit in a fastboot image: the cache is about 3.07 GiB uncompressed (arm64, without
`.symbols`) and about 1.2 GiB estimated compressed. Options considered for supplying it:

| Option | State |
|---|---|
| Full cache in one fastboot image | Does not fit (768 MiB limit) |
| Trimmed or rebuilt cache | Not viable: no original dylibs in the IPSW, no cache builder on Linux |
| Extracted dylibs on disk (option C) | Dead: the official `dsc_extractor` zeroes rebase and bind info, so extracted dylibs cannot load |
| USB RAM receiver in UEFI (option D) | Open; vendor USB stack is disabled on amethyst (PMIC/SPMI abort under Gunyah) |
| Staged chunks through ABL fastboot | Not possible: no staging or append in this ABL |
| Read-only UFS partition (option F) | Parked: needs at least one flash |
| USB mass storage, network root | Not practical (no USB host stack, no netboot stack) |

If option D is pursued, the cache carrier also needs a real APFS root volume or a kernel patch for the mockfs root, and the
staged region has to sit inside DarwinBoot's single memory window.
