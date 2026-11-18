# HANDOFF: amethyst UniXNU, resume without the chat

Written 2026-11-16 after diag8 was VERIFIED on hardware. Read this first, then `STATUS.md`. `PLAN-unixnu.md` is an earlier plan:
its facts about the partitioner and the root image still hold, its "Blocker A/B" text is superseded by sections 6 and 7 below.

## 1. Rules (the owner set these; they do not expire)

- **Assistant builds; the owner runs every device command.** Never run `adb`, `fastboot` or the partitioner. Show exact commands
  for review; the owner executes them.
- **No partitioning until a unixnu-root image is built and reviewed.** diag8 booting is not enough on its own.
- Safety arguments stay `native-ufs-root=0 sheng-log=0 sheng-data-persist=0` unless a reviewed test says otherwise. Only the
  tests named in section 7 change them, and only as stated there.
- Keys and secrets never in git, chat or logs. Owner key lives in `~/unixnu-keys/` (mode 600/700, backed up by the owner).
- Public name: **TheTechGuy69** only. Commits use `TheTechGuy69 <327936100+TheTechGuy69@users.noreply.github.com>`. No push unless asked.
- Report faithfully: say what is verified on hardware, what is host-only, what is untested.
- Ask before using unusual env vars or anything outward-facing. A "dry run" must really be one (see section 5, lesson 1).

## 2. Where things are

| What | Where |
|---|---|
| Workspace | `~/unixnu/` (not a git repo itself) |
| Build system | `~/unixnu/UniXNU` (fork `IOS4Amethyst/UniXNU`), branch `amethyst-embedded-payload`, **diag8 signer commit `e0e2ee3`, tag `diag8-vroot-verified`** |
| Device repo | `~/unixnu/UniXNU-amethyst` (fork `IOS4Amethyst/UniXNU-amethyst`, parent `andr0d1v/UniXNU-amethyst`), branch `ramroot-userspace-ok`, **diag8 commit `42906b6`, tag `diag8-vroot-verified`**; 6 commits ahead of `origin/main`; nothing pushed |
| Partitioner (read-only inspect run) | `~/unixnu/Amethyst-UniXNU-Partitioner`; results `~/unixnu/inspect/` |
| Build output | `~/unixnu/UniXNU/out/amethyst/ipados-17.7.11-21H461/amethyst/` (tree, kernel, payload, boot, logs). `kernel/kernel.macho` there is **no longer** the diag8 kernel (rebuilt 2026-11-16 17:12 and again 2026-11-18 for T0, section 11); the verified diag8 kernel is `~/unixnu/artifacts/diag8/kernel-diag8.macho` (`804c35a5…`) |
| Backups | `~/unixnu/backups/pre-diag8/` (previous kernel, `.config`, `board.toml`, `SHA256SUMS`) |
| Artifacts | `~/unixnu/artifacts/diag8/` (image, kernel, config, `ram-proof.json`, `SHA256SUMS`) |
| Owner key | `~/unixnu-keys/owner.pem`, `owner-public.pem` |
| IPSW pieces | `~/unixnu/ipsw-dl/044-76040-038.dmg` (OS, UDIF, 5,157,406,069 B), `044-76034-038.dmg` (SystemOS, raw 3,303,014,400 B); `~/unixnu/tools/ipsw/ipsw` |
| Host policies (untracked) | `~/unixnu/UniXNU/build/owner-policy/{OS,SystemOS}/` (signed with our key) |
| RAM-proof inputs (untracked) | `~/unixnu/UniXNU/build/ram-proof/` |
| Chip id | `~/unixnu/unique-chip-id.txt` (passed as `UNIXNU_UNIQUE_CHIP_ID`) |
| UEFI | `~/unixnu/uefi-amethyst` (a DEBUG build; the V60 firmware body is not recorded) |

Toolchain: `/opt/unixnu-linux` (`scripts/linux/setup-toolchain.py`). Use the CommandLineTools `nm`/`ar`/`ld`
(`/opt/unixnu-linux/CommandLineTools/usr/bin`); the host GNU ones silently give wrong answers on Mach-O (section 5).

## 3. Milestones (hardware unless marked)

1. AMP/E-P cluster fix: kernel passes `ml_parse_cpu_topology` (`0f1774a`, patch from OddlyLabs/unixnu-fuxi).
2. `rd=md0` RAM root; static stub as PID 1 prints on screen.
3. Real iPadOS 17.7.11 `launchd` + `dyld` ignition from `md0` (stops: no libSystem, no shared cache).
4. 4416 MiB RAM visible; `reboot(0)` works.
5. SMP 8/8 (`sheng-smp=1 armcpu-spi-ipi=1 armcpu-self-ipi=1`, diag7).
6. Own 3072-bit owner key and Linux policy signer (host; OS 54 s, SystemOS 13 s; 7 fixture tests).
7. **diag8 VERIFIED**: in-kernel VerifiedRoot probe accepted a volume signed by our key and refused 5 tampers; stub banner
   VERIFIED, 10 PASS lines, self-reboot. Proves: our anchor + kernel RSA/SHA path. Does **not** prove: UFS reads, window
   publication, APFS mount, owner trust, shared cache.

Earlier V60 work (display, touch, GPU, Metal add-on) is documented in `scripts/log/WORKING-BOOT.md`; V60's inputs are not
reproducible here (section 8).

## 4. Images and hashes

| File | SHA-256 |
|---|---|
| `~/unixnu/boot-diag8.img` | `024b9e9bee38c3890df063262c411ab821f7de6283f9b20cf930e5b1680a344a` |
| diag8 kernel | `804c35a5e02e0f0373eeaaeea2cdb344441bede8a6fa35e168b75c69ec614a75` |
| pre-diag8 kernel (also `747aec8f…` = diag7 era) | `747aec8f6fefccc9277d074c5156b909c33c9308cddb84f9cecaae6807d46b2f` |
| `boot-diag4/5/6/7.img` | prefixes `79596c23`, `a37a3a99`, `2d882b36`, `b42d327c` (recompute with `sha256sum`) |
| Owner public key (DER) | prefix `f1ae0d6c0ccf9fb8`; anchor (395 B) prefix `baea12fe50f180e1` |
| OS / SystemOS `manifest.bin` | prefixes `24b54b93`, `a7ae67cd` |
| OS image digest (signed) | `e5634d04a8ac35f024845f583394e0a35deb26a04cb0c00286a8674e25a9a4f2`, 1,483,785 blocks, UUID `04769D26-2CA0-4825-B443-E2E5F88300F2` |
| SystemOS image digest (signed) | `b4908cde41d23e6bc05e6af51a2c9eeb00cf0f863a6a18b1600c96a3fd70414f`, 806,400 blocks, UUID `8846FE78-2910-4297-AF97-D59BB6F8FC16` |
| OS `.dmg` as supplied | `3f99b859c9728379110b66657c7b15285bcb1925ad8b5726542e2cdcf8b1028d` (matches upstream's pin) |
| Original static trust module / System module | `da88460e…` / `d121ba89…`; bundle of both `7416ca4f8377…` |

## 5. How to build, and lessons learned

Commands (from `~/unixnu/UniXNU` unless noted):

- Signer tests: `python3 -I scripts/linux/owner-policy/test_ownerpolicy.py` (7 tests).
- Sign an image: see `scripts/linux/owner-policy/README.md`.
- RAM-proof inputs: `python3 -I scripts/linux/owner-policy/make-ram-proof.py --private-key ~/unixnu-keys/owner.pem --public-key ~/unixnu-keys/owner-public.pem`.
- Kernel: `./unixnu build kernel` (reads `out/.../amethyst/.config`; incremental ~1 min after a full build; full build is long).
- diag image: `cd ~/unixnu/UniXNU-amethyst && UNIXNU_UNIQUE_CHIP_ID=$(tr -d ' \n' < ~/unixnu/unique-chip-id.txt) UEFI=$HOME/unixnu/uefi-amethyst diag/ramroot/build-diag8.sh`.
- Root image size check: `./unixnu build userdata --dry-run` (a real dry run: "nothing extracted or written").

Lessons:
1. `./unixnu build kernel --dry-run` is **not** a dry run: it ran a full rebuild. Never use it as a check.
2. Archives for the kernel must be made with the toolchain `ar` (Darwin `__.SYMDEF`). A GNU `ar` archive is silently ignored by `ld`
   ("ignoring file ..., building for iOS-arm64 but attempting to link with file built for iOS-arm64"). `make-ram-proof.py` now refuses it.
3. Host `nm` prints "file format not recognized" for Mach-O; use the CommandLineTools one. An earlier statement that "no archive has
   `vr_open`" was based on that and was wrong in method (the conclusion about ShengUfs happens to hold, see 6.1).
4. Changing the patch series re-patches the XNU tree and triggers a full rebuild once.
5. Kernel link is not fully deterministic (`OBJECT-BUILD.md`); relink from the original object paths.
6. Do not edit committed defconfigs for experiments: back up `out/.../.config`, flip options in place, restore afterwards.

## 6. Plan A: kernel that mounts root from `unixnu` through VerifiedRoot

Status: **plan, nothing built.** Host-side work only until the image is reviewed.

### 6.1 What the code does today (verified by reading, this session)

- Amethyst's `UniXNU-amethyst/scripts/build-arm-driver.py` builds `NativeUfs` (the `ShengUfs` submodule, branch `amethyst`)
  **without** `NATIVE_VERIFIED_BLOCK` on purpose: root publication then needs `native-ufs-allow-unverified=1`, and
  `native_verified_block_root_authorized()` is `gAllowUnverifiedRoot ? 1 : 0` (`drivers/ShengUfs/NativeUfs.cpp` ~1675).
  `board.toml` currently sets `native-ufs-allow-unverified=1` and `native-ufs-root=0`.
- ShengUfs is the driver that carries the unixnu layout (`RootLayout.h`: GPT-name lookup, `unixnu` wins, `userdata` is the
  unsplit fallback, `SHNGROOT` manifest, two windows). `drivers/NativeUfs` (tracked in the device repo) is an older copy.
- With `NATIVE_VERIFIED_BLOCK` ShengUfs needs: `verified_root_policies[]` + `verified_root_policy_count` (full manifests: header,
  signature and hash table, 16 B records), `verified_root_key[395]`, `vr_xnu_crypto`, `vr_open`/`vr_verify_block`
  (`kits/VerifiedRoot`), header `drivers/VirtioMmioBlock/VerifiedBlockPolicy.h`. It publishes each window only after its signed
  volume UUID is read; reads verify every 4096-byte block.
- ShengUfs does **not** define `native_verified_block_manifest_sha384`, and its two root helpers are the unverified stubs. The
  verified implementations live in `drivers/VirtioMmioBlock/NativeVirtioBlock.cpp` (`verifiedVolumeQuery`, which calls
  `native_ufs_block_authenticates` that ShengUfs already provides). The fork was designed to be linked with the verified VirtIO driver.
- `build-xnu-4k-baseline.sh` dependency rules (from reading): `XNU_OWNER_ROOT_AUDIT` needs the probe archive (or source storage);
  `XNU_OWNER_ROOT_TRUST` needs AUDIT and (`XNU_NATIVE_VIRTIO_BLOCK` or `XNU_SOURCE_STORAGE`); `XNU_OWNER_CACHE_MOUNT` needs TRUST;
  `XNU_OWNER_CACHE_STARTUP` needs CACHE_MOUNT; `XNU_OWNER_CACHE_CARRIER` and `XNU_OWNER_BOOT_MANIFEST` need CACHE_STARTUP;
  `XNU_OWNER_DATA_MOUNT` needs BOOT_MANIFEST (and a Data seed UUID); `XNU_NATIVE_AIR_INIT` needs CACHE_MOUNT, DATA_MOUNT, TRUST.
  All six `offline-owner-*` patches and `zzyc-owner-skip-launch-constraints.patch` are already in the arm64 patch series.
- `XNU_SOURCE_STORAGE` is the iPadOS 26 / arm64e runtime (policy handoff via `kernel.macho.vroot`); it does not apply to 17.7.11 here.

Hardware evidence from upstream's own device (`ROOT-BRINGUP.md`, not reproduced on this phone): `native-ufs-root=1` publishes OS and
SystemOS and reaches APFS root mounting; the unverified kernel stops at root authentication (`bsd_init.c:1100`); the owner-root
kernel passes it; the original static/System trust bundle lets launchd/dyld execute; SystemOS mounts; the shared-cache carrier
instrument and boot-manifest metadata were the next steps (the last recorded boundary: "tzinit cannot locate Data").
Evidence on this phone: V60 logging used ShengUfs writes to userdata, so UFS takeover has run here before.

### 6.2 Design (recommended: policies linked into the kernel, "route A")

- **One archive, one anchor.** Extend `make-ram-proof.py` into `make-owner-root-archive.py`: `verified_root.o`, `xnu_crypto.o`, the
  diag8 probe object and test volume (so `native_verified_root_probe` still links), plus `inputs.S` with `verified_root_key` (our
  anchor, as in diag8), the full OS and SystemOS manifests, `verified_root_policies[2]` and `verified_root_policy_count`.
  Link it through the existing `XNU_VERIFIED_ROOT_PROBE=y` + `XNU_VERIFIED_ROOT_ARCHIVE` hook. **No `RootAnchor.c`** (that file is
  for the arm64e source-storage build; adding it here would duplicate `verified_root_key`).
  Size: about 72 MB of hash tables in the kernel (OS 47,481,664 B, SystemOS 25,805,344 B) plus a copy in kernel memory at runtime
  (4 GiB RAM is ample). The payload FAT image (`size_mib = 80`) must grow (about 200 MiB) and the BootShim must be rebuilt
  with matching lengths: upstream recorded `no boot entry found` when only the header was changed.
- **ShengUfs/verified VirtIO pairing.** Build ShengUfs with `-DNATIVE_VERIFIED_BLOCK=1 -DNATIVE_VERIFIED_BLOCK_MULTI_POLICY=1`
  (edit the NativeUfs block of `UniXNU-amethyst/scripts/build-arm-driver.py`; keep the unverified build selectable). Guard ShengUfs's two
  stub helpers with `#if !NATIVE_VERIFIED_BLOCK` and link the VirtIO archive built verified (`XNU_NATIVE_VIRTIO_BLOCK=y`,
  `build-arm-driver.py NativeVirtioBlock --verified-root --verified-root-bundle`), which supplies the authoritative
  `native_verified_block_root_authorized`, `_volume_device` and `_manifest_sha384` and satisfies the script's TRUST gate. The phone has
  no virtio-mmio node, so the driver stays idle. Alternative if this proves awkward: relax the gate to accept `XNU_NATIVE_UFS`
  with verified blocks and port `verifiedVolumeQuery` into ShengUfs. Decide when building; both are small.
- **Config** (new `configs/ownerroot_defconfig`, not an edit of `amethyst_defconfig`): keep `SOURCE_CORECRYPTO14=y`,
  `CRYPTO_BOOTSTRAP="prelinked"`, `NATIVE_UFS=y`; add `VERIFIED_ROOT_PROBE=y`, `VERIFIED_ROOT_ARCHIVE=<archive>`, `OWNER_ROOT_AUDIT=y`,
  `OWNER_ROOT_TRUST=y`, `NATIVE_VIRTIO_BLOCK=y`, `OWNER_CACHE_MOUNT=y`, `OWNER_CACHE_STARTUP=y`, `OWNER_CACHE_CARRIER=y`,
  `OWNER_BOOT_MANIFEST=y`, `OWNER_ROOT_VOLUME_UUID="04769D26-2CA0-4825-B443-E2E5F88300F2"`,
  `OWNER_CACHE_VOLUME_UUID="8846FE78-2910-4297-AF97-D59BB6F8FC16"`. Leave `OWNER_DATA_MOUNT` and `NATIVE_AIR_INIT` off for the first
  test (no Data seed yet). A new defconfig name means a new `out/` tree and a full XNU build; reusing the tree via `.config` edit
  is faster (lesson 6).
- **Payload / ADT / args** (board variant, restored after build like `build-diag*.sh` do): remove `rd=md0`; set
  `native-ufs-root=1`; remove `native-ufs-allow-unverified=1` (verification must be enforced); keep `-v`, `sheng-log=0`,
  `sheng-data-persist=0`; add `offline-apfs-load=1` and `offline-owner-root-audit=1` (documented in `docs/xnu/boot-arguments.md`),
  optionally `offline-owner-root-check=1` to rerun the diag8 probe; `[payload.adt] root_match_volume_uuid = "04769D26-..."`.
  Trust: `--owner-trust-cache` = the original static+System bundle (`7416ca4f…`).
  The System module (`d121ba89…`) comes from the IPSW's `Cryptex1,SystemTrustCache` (about 2 KB; fetch with `tools/ipsw` or
  `scripts/build-original-system-trust.py` given the IPSW); the static module is extracted already
  (`ramroot/dyld-fixture/original-static-trust.bundle` holds at least that). A small sanity script should compare both hashes.
- **No Data seed** in this test: `sheng-data-persist=0`, `OWNER_DATA_MOUNT` off.

### 6.3 Everything still missing for "root from unixnu to launchd with the shared cache"

Host work (the assistant can do all of it):
1. `make-owner-root-archive.py` (route A) and its tests (round-trip: parse the archive's policy table, compare to `manifest.bin`).
2. `build-arm-driver.py` edit; ShengUfs guard; verified VirtIO build; check no duplicate symbols (`nm` of the final kernel).
3. `ownerroot_defconfig`; a `board` variant script `build-diag9.sh`-style that backs up and restores `board.toml`.
4. Original static+System trust bundle, hash-checked.
5. Payload size and BootShim rebuild; `./unixnu payload` / `bootimg` flags.
6. Offline checks: `scripts/check-owner-root-checkpoints.py`, `check-owner-policy-bundle-checkpoints.py` (symbols, policy count,
   anchor equals ours), and a string audit of the final payload (args, anchor once, policies once).
7. The `userdata-root.img` build (6.4) and its hashes.

Needs the owner / the phone:
8. Partition `unixnu` (section 7). Boot test T1.

Not needed for T1, needed later: Data seed (CI, macOS), GPU add-on and owner-trust module with its CDHash (CI, macOS), Data RamBlock
mount configuration (`OWNER_DATA_MOUNT`, seed APFS UUID), V60-level display/touch/GPU layers (rebuild from sources: no reproducible
recipe exists; see section 8).

Unknowns that can only be settled on the phone: whether UFS takeover reads the new partition correctly; whether the shared-cache
carrier instrument is enough on this phone; whether the 200 MiB payload boots (`no boot entry found` risk).

### 6.4 Success criteria and expected result of the first root test (T1)

On-screen (`-v`): ShengUfs reports the layout (`unixnu first=... last=...`, `manifest status=0 windows=2`), OS and SystemOS windows
publish with their signed UUIDs, APFS root mounts read-only, root authorization passes, `launchd` and dyld run with the shared
cache from SystemOS, boot tasks start. Expected boundary: failure to find Data (no seed). That boundary is a pass for T1. A panic with
the UFS diagnostic text names the stage; photograph it. T1 writes nothing (`sheng-log=0`).

## 7. Plan B: `unixnu` contents and write plan for this phone

Status: **plan, nothing written, no partitioning approved.** Order: build and review the root image and kernel image first (6, 7.1),
then optional test T0, then partition, write, T1.

Geometry (from Inspect run 2: sector 4096, disk 61,997,056 sectors, `userdata` = `/dev/block/sda33`, LBA 2,539,520 to 61,997,050,
243,538,046,976 B, 33 of 64 GPT entries used, first/last usable 6 / 61,997,050). Computed here (1 MiB = 256 sectors aligned; the
partitioner's `plan` prints the authoritative values and they must match these):

| | start LBA | last LBA | sectors | bytes |
|---|---|---|---|---|
| new `unixnu` (32 GiB) | 53,608,192 | 61,996,799 | 8,388,608 | 34,359,738,368 |
| `userdata` after the split | 2,539,520 | 53,608,191 | 51,068,672 | 209,177,280,512 (194.8 GiB) |
| unused tail before the backup GPT | 61,996,800 | 61,997,050 | 251 | about 1 MiB |

`unixnu` byte offset on the disk 219,579,154,432; `/sys/class/block/<node>/start` (512 B units) 428,865,536; expected node `sda34` (first free entry).
Log window = last 32 MiB: LBA 61,988,608 to 61,996,799, offset 34,326,183,936 inside `unixnu`.

### 7.1 Contents (host, reproducible here)

`./unixnu build userdata` writes `userdata-root.img`: 1 MiB manifest (`SHNGROOT`, window table) then the `OS` window (5,797 MiB:
decoded `044-76040-038.dmg`) then the `SystemOS` window (3,150 MiB), 8,948 MiB total (`--dry-run` confirms the two windows).
Pre-steps: set `board.toml [userdata] first_lba/last_lba` to the range above (capacity check only; NativeUfs finds the
partition by GPT name); **never use the report's `fastboot flash userdata` line**; record per-window and image SHA-256; verify the
OS window blocks against our signed policy with `ownerpolicy.py check` on the extracted window, so image and kernel agree.

### 7.2 Write plan (all commands are drafts for the owner to review and run; the assistant never runs them)

0. Preconditions: OrangeFox booted, `/data` never mounted or decrypted (cancel the password prompt), `/metadata` unmounted, one `adb`
   device. Pull both GPT regions twice and compare hashes (`adb exec-out dd if=/dev/block/sda bs=4096 skip=0 count=6` and the
   5 sectors ending at 61,997,056); keep the copies on another disk. Check `/proc/mounts` has no `sda33`/`dm-*` over it.
1. Partition: use the partitioner's `plan` for a split with a **wipe/no-shrink** mode (to be written and reviewed first: PLAN section 2),
   inspect `.before/.after`, confirm exactly two entries differ, then `apply`, reboot recovery, `verify`.
   Format Data with OrangeFox *Format Data* and **boot Android once before writing `unixnu`** (gate: if Android fails, restore the GPT).
2. Chunks (host): `split -b 268435456 -d -a 3 userdata-root.img chunk.` and `sha256sum chunk.* > chunks.sha256`. The image is
   34.96 chunks: 35 files, the last short. Measure `df /tmp` in OrangeFox first; if too small use 128 MiB chunks.
3. For each chunk N (stop on the first mismatch): `adb push chunk.NNN /tmp/`; compare `sha256sum` on the phone with the host
   hash; then `dd if=/tmp/chunk.NNN of=/dev/block/by-name/unixnu bs=1048576 seek=$((N*256)) conv=notrunc,fsync`; `sync`; delete the chunk.
   Preflight before the first write: `readlink -f /dev/block/by-name/unixnu` is a real `sdaNN`, `blockdev --getsize64` equals 34,359,738,368,
   `/sys/class/block/<node>/start` equals 428,865,536.
4. Zero the last 33 MiB of `unixnu` (the 32 MiB log window plus 1 MiB guard): the region held old F2FS data.
5. Read back with no transfer: for each 256 MiB range `dd ... | sha256sum` on the phone equals `chunks.sha256`; compare the first 4096 bytes
   against the manifest and its embedded SHA-256.
6. Undo path: restore `gpt-backup.before` then `gpt-primary.before` (backup first, read back and `cmp`), reboot recovery, `inspect`,
   Format Data. Detailed in `PLAN-unixnu.md` section 4.

### 7.3 Optional T0: UFS readiness test before partitioning (read-only)

The final kernel with `native-ufs-root=1`, `sheng-log=0`, `sheng-data-persist=0` and **no** `unixnu` partition makes ShengUfs read the
LUN 0 GPT and fall back to `userdata`; it should stop with "no valid root manifest in userdata (status ..., magic ...)" and the geometry
(`userdata first=... last=...`). That confirms UFS takeover and GPT parsing on this phone with zero writes. Review before running:
takeover is the part never booted on this exact build; the diagnostic panic is expected.

## 8. Plan C: GPU add-on (and Data seed) through a fork on GitHub

Findings: upstream artifacts are gone or encrypted (section 9). The add-on needs **no owner-key signing**: `build-asteroids-metal-plugin.py`
makes the add-on and an owner trust bundle of CDHashes (our baseline's original modules + the add-on's hashes); the original static/System
modules come from the IPSW. So a fork build is independent of our key, and its owner-trust bundle matches any kernel that uses the original
modules. Successful upstream runs took 16 to 23 minutes (add-on) and 1 to 4 minutes (seeds); the first run in a fork has cold caches
and may take much longer (job timeout 180 min). Workflow files are on `main` (`gpu-addon.yml` at `d468023`, V52's recipe, is contained in `origin/main`);
the local unpushed commits are not needed.

Steps for the owner (GitHub account TheTechGuy69):
1. Fork `https://github.com/IOS4Amethyst/UniXNU-amethyst` (issues are disabled upstream; the fork is public and cannot be made private).
2. In the fork: Actions tab, click "I understand my workflows, go ahead and enable them".
3. Settings, Environments, New environment named exactly `ARTIFACT_PASSPHRASE`; add an **environment secret** (not a repository secret) also named
   `ARTIFACT_PASSPHRASE`. Generate the value locally (`openssl rand -base64 48`), store it in your password manager, and do not paste it
   into any chat, file or commit. The workflow decrypts with: `openssl enc -d -aes-256-cbc -pbkdf2 -iter 200000 -in gpu-addon.tar.gz.enc -pass file:KEYFILE | tar xz`.
4. Retention: Settings, Actions, General, Artifact and log retention: set 30 days (public repos: 1 to 90). The workflows pin
   `retention-days: 1` (`gpu-addon.yml`) and 7 (seeds); edit those lines on the fork's `main` to 14 before running (a one-line commit in your fork).
5. Run: Actions, "GPU addon", Run workflow, branch `main`; inputs: `unixnu_ref` default `bd4766ae2cc27035a4c0f96360a5dd74a2e5b858`, runner `macos-26`
   (use `macos-26-intel` if the arm64 pool is starved), Xcode `26.6`. It needs no other secrets; it downloads the IPSW from Apple's CDN,
   `rootstockos/UniXNU@bd4766ae` and its GPU submodules (all public), Homebrew `llvm` and Rust 1.98.0 with the iOS target.
6. Download the artifact `amethyst-gpu-addon-encrypted` (a browser sign-in is enough; no token needed), decrypt locally, and send the file list and
   SHA-256 of `asteroids-metal.addon`, `owner-trust.bundle`, `inputs.txt`. Expect the same recipe as V52 (add-on `c8d14d93…` is not reproducible byte for byte
   if inputs differ; compare `inputs.txt` revisions).
7. Seeds later: run `data-seed.yml` first (macOS 14, ~3 min), copy its run ID into `skip-setup-seed.yml` and `watchdog-seed.yml` (`run-id: 41169591242`
   is hard-coded upstream and will not exist in the fork), then run `skip-setup-seed.yml`. The Data seed is needed only after T1.

## 9. External facts

- Upstream (`IOS4Amethyst/UniXNU-amethyst`): 440 workflow runs, 49 live artifacts, **all `ios27`/`d94`/`iphone15` (other devices)**; amethyst seeds/add-ons
  expired (retention 1 to 7 days) and were encrypted with `ARTIFACT_PASSPHRASE`. The V60 kernel, baseline image (`73c478d5…`) and upstream's owner
  key are not available; the upstream anchor is compiled into upstream's kernels.
- Issues are enabled only on `andr0d1v/UniXNU-amethyst` and `rootstockos/UniXNU-asteroids`. Our request: `andr0d1v/UniXNU-amethyst#2`.
- Partitioner Inspect: run 1 UNSUPPORTED (`/metadata` mounted, fixable in recovery), run 2 **SUPPORTED WITH WARNINGS** (F2FS encrypt feature set,
  decrypt /data in recovery before planning; read-only F2FS resize probe inconclusive; `/metadata` must be unmounted first). OrangeFox recovery;
  no OTG yet. fastboot: `max-download-size` 805,306,368, slot a active.

## 10. Decisions (owner, recorded 2026-11-18)

1. **Route A** for the first root test (T1): our anchor is the only `verified_root_key`; both signed OS/SystemOS manifests linked into the
   kernel; payload and BootShim resized. (Route C stays a later optimisation.)
2. **T0 read-only UFS readiness test** before any partitioning:
   a. No-write proof first (section 11.1), reviewed by the owner before booting anything. If any write path were reachable: stop and tell the owner.
   b. Built RAM-only: `rd=md0` stub root (self-reboot like diag7/diag8), `sheng-log=0`, `sheng-data-persist=0`, no persistence. Reads only SCSI
      capacity, the GPT (primary + backup) and the first blocks of userdata (sda33).
   c. Result as a big repeated banner (disk size, sector size, GPT ok/bad, partition count, userdata start/size, last used LBA, free space after
      userdata, read errors), then reboot. Stop for the owner's review before it is booted.
3. **Partitioner no-shrink wipe mode**: written for review only, never run (section 12). Flow without OTG: tmpfs `/usb_otg` for `request.conf`,
   `plan_dir` in `/tmp`, plan bundle (with the original GPT) adb-pulled to the PC right after Plan. OrangeFox supported
   (`init.svc.recovery=running` and `orangefox.postinit.status=1`).
4. **gpu-addon fork trial**: later.

Standing rules unchanged: the assistant builds, the owner runs every device command; no partitioning until a unixnu-root image is built and
reviewed; keys never in git; public name TheTechGuy69; commit, no push.


## 11. T0 (read-only UFS readiness, "diag9"): status 2026-11-18

Built, host-tested, **not booted** (waiting for the owner's review).

| T0 artifact | SHA-256 |
|---|---|
| `~/unixnu/boot-diag9.img` (copy in `~/unixnu/artifacts/diag9/`) | `c83e1e7c386ea1d135f8ae0c909a2b1c70147b11698bb522cad4b31a693d4807` |
| T0 kernel (`kernel-diag9.macho`) | `3a220edb05b836af028e86452303ade908a8acf8906a9867f7613a798a7b97be` |
| `libShengUfs.a` it was linked from | `a3fc8de24a3be904e8f9dfa39ba471388bb1f51cf3a8ff04a9e13711553f72c1` |
| build `.config` (has `CONFIG_XNU_UFS_READ_ONLY=y`) | `15266e1fbbe5bf866939cb545ee9bbb360d4390ace08e1906fd3b365e744b2c6` |

Boot args in the image (checked with `strings`): `-v serial=3 debug=0x14e -enable_kprintf_spam -textconsole sheng-pmgr=2 native-ufs-root=0 native-ufs-allow-unverified=1 sheng-data-persist=0 sheng-log=0 native-ufs-probe=20 rd=md0`.
Build: `UNIXNU_UNIQUE_CHIP_ID=$(tr -d ' \n' < ~/unixnu/unique-chip-id.txt) UEFI=$HOME/unixnu/uefi-amethyst diag/ramroot/build-diag9.sh`. Backup of the pre-T0 state: `~/unixnu/backups/pre-t0/`.
Proof run on this kernel: `scripts/check-ufs-readonly.py` printed `RESULT ALL PASS` (9 checks).

### 11.1 No-write proof (what the owner reviews before booting)

- **Code**: `drivers/ShengUfs/RootReadiness.h` (`native-ufs-probe=20`). It calls only `hostBringUp`, READ CAPACITY(10) (`0x25`) and `hostRead4k`
  (READ(10) `0x28`) on LUN 0; reads LBA 1, the entry array, LBA last, its entry array and 8 blocks at the userdata start. It never calls
  `hostWrite4k`, `hostSyncCache`, `hostStoreOpen`, `hostLogOpen`. It keeps only counts and the first 16 bytes of one block. It does not panic and
  returns false from `start()`.
- **Write paths in the driver** (inventory, then verified by hand): `hostWrite4k` (WRITE(10) `0x2a`, DMA direction 1) called by
  `native_ufs_store_write`, `native_ufs_log_write`, `native_ufs_export_write`; `hostSyncCache` (SYNCHRONIZE CACHE `0x35`) called by
  `native_ufs_store_sync`, `native_ufs_log_sync`; windows opened by `hostStoreOpen`/`hostLogOpen` only when `sheng-data-persist=2` /
  `sheng-log=1`; the older adopt-path `command` lambda (probes 3,4,5,9 only) which could in principle send data-out. Not present anywhere:
  WRITE(6)/(16), UNMAP, SYNC CACHE(16), WRITE BUFFER, FORMAT UNIT, UFS query write/set/clear-flag (the query helper accepts opcodes 3 and 5 only).
  Block-device side: `NativeUfsBlock::doAsyncReadWrite` refuses anything but a read; write-protect is reported true.
- **Compile-time switch**: `CONFIG_XNU_UFS_READ_ONLY=y` (in the build `.config`) becomes `-DNATIVE_UFS_READ_ONLY=1` in `build-arm-driver.py`. In that build
  `hostWrite4k`/`hostSyncCache` return BadArgument, the windows cannot open, `hostScsiDir` refuses direction 1 and never sets the UCD write flag, and
  (added for T0) the adopt-path `command` lambda refuses data-out. So the boot-args `sheng-data-persist` and `sheng-log` cannot cause a write in this kernel
  whatever their value; `native-ufs-root=0` and the absence of `native-ufs-probe` values 3-5,9 keep the older paths unreachable as well.
- **Boot-args** in the T0 image: `-v native-ufs-root=0 native-ufs-allow-unverified=1 sheng-data-persist=0 sheng-log=0 rd=md0 native-ufs-probe=20`
  (`allow-unverified=1` is the committed board value; it only matters when a root is published, which `native-ufs-root=0` prevents).
- **Verification on the final kernel** (not only source): `python3 -I scripts/check-ufs-readonly.py <out/.../amethyst>` rebuilds the object twice
  (read-only and control), proves the control contains the opcode `0x2a` and the read-only object and the kernel's ShengUfs span do not, that the
  read-only rebuild is byte-identical to the archive object, and that the kernel's `log_write`/`export_write`/`log_sync` are `mov w0,#0; ret` and
  `store_write`/`store_sync` only read the boot-arg. Host tests: `tests/ReadOnlyBuild.cpp` (both modes) and `tests/T0Readiness.cpp` (fixture of the
  phone's 61,997,056-sector geometry; asserts only `0x25` and `0x28` are rung and none host-to-device).
- **What is NOT a medium write but does touch hardware** (said plainly): the takeover writes UFS host-controller registers (stops the firmware's
  request list, installs ours, masks interrupts), configures an SMMU context bank for stream `0x60`, issues NOP OUT, TEST UNIT READY, a query
  READ of bPowerMode and, if the device is not active, START STOP UNIT (power condition ACTIVE) to the well-known LU. None of these writes user data.
  The takeover has not been booted on this exact build; a hang there means the stub never runs (power-cycle). V60's logging ran through this
  takeover on this phone before.

- **Per-opcode scan (added at the owner's request)**: `python3 -I scripts/check-ufs-opcodes.py <out/.../amethyst>` scans the kernel's ShengUfs code for the CDB
  opcodes 0x04 FORMAT UNIT, 0x35 / 0x91 SYNC CACHE(10/16), 0x41 / 0x93 WRITE SAME(10/16), 0x42 UNMAP, 0x8a WRITE(16), 0xaa WRITE(12), 0x2e / 0x8e WRITE AND
  VERIFY(10/16), plus 0x2a WRITE(10), 0x0a WRITE(6), 0x3b WRITE BUFFER. Two encodings are scanned (constant-pool templates such as the `{0x35}` array, and
  computed CDBs stored to the stack frame). Not vacuous: a synthetic control compiled in both encodings is detected for every opcode (26 checks), and the
  real control build (`NATIVE_UFS_READ_ONLY=0`) shows 0x2a and 0x35. Result on kernel `3a220edb…`: **13 of 13 opcodes absent, RESULT ALL PASS (43 checks)**.
  Scanner history, for honesty: the first version also matched low bytes of larger immediates and any stored register; it reported five false positives
  (stores of the constant 4 into diagnostic fields, and a compare against 65). They were inspected by hand and the scanner was tightened (exact value,
  stack-frame store, register not redefined). Limits: it finds opcodes the compiler materialises as immediates or templates; a CDB assembled from
  data at run time would not be seen, and the source has no such path (every CDB is a literal array passed to `hostScsi`/`hostScsiDir`/`command`).
- **Every command T0 can issue** (read from `hostBringUp`, `hostStopQueue/StartQueue`, `hostNop`, `hostQueryRead`, `t0Run`): UPIU NOP OUT; UPIU QUERY
  READ ATTRIBUTE (query opcode 0x03, idn 0x02 bCurrentPowerMode; the helper refuses any opcode but 0x03/0x05); SCSI TEST UNIT READY 0x00 (LUN 0, up to 20
  times); SCSI START STOP UNIT 0x1b to LU 0xD0 only if the device is not already in active power mode; READ CAPACITY(10) 0x25; READ(10) 0x28 (GPT header,
  entry arrays, backup header, 8 userdata blocks). INQUIRY 0x12 exists in the object but only on the probe 3-5,9 path, which T0 does not select.
  The host test records only {0x25, 0x28} for `t0Run`; bring-up is stubbed there, so its commands come from reading the source (above), not from the test.

### 11.2 What the owner should see (expectation corrected after the hardware run: 64 slots, not 128)

A large banner repeated every 5 s for 120 s, then a reboot. `READ OK` with: DISK 61997056 sectors x 4096 B = 236.5 GiB; GPT primary OK, backup OK, copies identical;
PARTITIONS 33 used of 64 slots (usable 6..61997050); USERDATA start LBA 2539520, end LBA 61997050, 61,997,051 - 2,539,520 = 59,457,531 sectors = 226.8 GiB;
LAST USED LBA 61997050, FREE AFTER USERDATA 0, READ ERRORS 0, USERDATA READ 8 of 8 (the first 16 bytes are encrypted-F2FS or random data).
`READ FAIL` names the first problem. `NOT RUN` means the probe did not run; `NO PROBE` means the kernel lacks `hw.ufs_t0`.

### 11.3 T0 hardware result (owner, 2026-11-18): READ OK

`diag9` booted and rebooted by itself. Banner `READ OK`: disk 236.5 GiB (61,997,056 sectors x 4096 B), GPT primary OK, backup OK, copies identical, userdata
start LBA 2,539,520, end 61,997,050, 0 read errors, 8 of 8 userdata blocks read. This proves on hardware: UFS takeover on this build, READ CAPACITY, GPT parsing
(primary and backup) and reads inside userdata. It does not prove anything about writes (none exist in this kernel) or about the root image. Tag `t0-readonly-ok`.

**Slot count**: the banner showed `33 used of 64`, not 128. The T0 code prints `entryCount` straight from the GPT header (`NumberOfPartitionEntries`, offset 80),
so 64 is what the phone's GPT says; my earlier "128" was a wrong expectation (my host fixture used 128), not a code assumption. The phone's layout is: 64 entries x 128 B =
8,192 B of entries inside a 16,384 B reserved array (LBA 2..5, first usable LBA 6; backup entries at LBA total-5..total-2, backup header at total-1). The header CRC
covers exactly 64 x 128 = 8,192 bytes.
Audit of the code that parses or writes a GPT:
- `drivers/ShengUfs` (`RootLayout.h`, `RootReadiness.h`): count from the header, CRC over `count*128`, entry-array blocks `ceil(count*128/4096)`. It refuses any header whose
  entry size is not 128 and any count above 128 (a refusal, not a guess). No change made: those limits cover the phone.
- Partitioner upstream (`gpt.c`, `apply.c`): count and entry size were read from the header but the stride was the constant 128 and a header entry size other than 128 was refused.
  Fixed: every stride, the table length compared and CRC'd (`count*entry_size`), the primary/backup disagreement check and `gpt_verify_after` now use the header's entry size
  (accepted: 128 x 2^n up to 4096, as UEFI allows; the 16 KiB minimum reserved array is unchanged and the entries LBA must equal 2 / total-1-blocks, otherwise refuse).
  The phone's 64 x 128 case already worked before the change; the new stride code is what the 64 x 256 / 16 x 512 fixtures exercise (they fail on the old code).
- Wipe mode (`wipe.c`): uses `gpt_t.count`, `.entry_size`, `.blocks`; no constant of its own.
- Tests: `selftest.c` gained `test_phone_gpt_64_entries` (4096-byte sectors, 61,997,056 sectors, 64 x 128, 33 entries, userdata 33 = 2,539,520..61,997,050; 32 GiB wipe-split gives
  unixnu 53,608,192..61,996,799 as in section 7; entries 33 and 34 only differ; CRC over 8,192 bytes; a CRC over 16,384 bytes is refused; 128x128, 32x128, 64x256, 16x512 parse;
  entry sizes 64/192/8192 and a primary/backup count mismatch are refused). `tests/run_tests.sh` gained an end-to-end wipe-split block on a 64-entry fixture
  (plan, apply, no-op re-apply, restore byte-identical, resume from "backup new / primary old", torn primary completed by apply and repaired by restore, refusals). Result of the whole offline suite: 243 passed, 18 failed; the 18 are the ZIP/installer checks (`unzip` is not installed on this host, and `dist/` was not rebuilt); every other test passes, including upstream's differential check, so the stride change leaves the GPT bytes unchanged.
- The first run of the new end-to-end test found two defects in my wipe code and both are fixed: (1) after the first write the kernel's partition view is stale, so re-apply / restore / resume were refused by the strict state check; (2) the strict GPT reader cannot parse a half-written disk (primary and backup differ). Apply/restore now classify the raw copies against the plan instead (details in the partitioner's `docs/WIPE-MODE.md`).

## 12. Partitioner wipe mode (review only, never run)

In `~/unixnu/Amethyst-UniXNU-Partitioner` (branch `wipe-mode-review`, not pushed): `src/wipe.c` (`wipe-plan`, `wipe-apply`, `wipe-restore`), `installer/wipe-run.sh`,
`docs/WIPE-MODE.md` (flow, checks and the crash-recovery table). Built with `-Wall -Wextra -Werror` and exercised only by offline fixture tests (section 11.3); never run on a device. GPT-only; no F2FS probe or shrink; plan bundle in RAM and pulled to the PC right after Plan.

## 13. Route A / T1 (root from `unixnu`, VerifiedRoot, read-only): built and host-checked 2026-11-18, NOT booted

Needs the phone: the partition split (section 12, not done) and the image written (`WRITE-PROCEDURE-unixnu.md`, draft). Boot with `fastboot boot`, never flash it (upstream's own note).

| Artifact | SHA-256 |
|---|---|
| `~/unixnu/boot-ownerroot.img` (copy in `~/unixnu/artifacts/routea/`), 79,933,440 B = 76.2 MiB | `6f44de423b0ce768d967a56594a9b6f3f8f8957efd123e68ad1997b3967d55b8` |
| kernel (`kernel-routea.macho`), 124,575,744 B | `8678d73d5f00cb1b5d6f68a8feb1e7644550a8dd089feb6a88f5c8a1df6dabcb` |
| `payload.img` (FAT, 256 MiB, `size_mib` was 80) | `5eb63d24839b3795f9bc4f3c888c9a9dafc41a46a1be800f0e3b77f3b61bd4a9` |
| `libOwnerRoot.a` (policies + anchor + probe) | `47f43dd84a9a2b1635c8a4fe330d0b2fc8be5bf778e71068e456a5275b91fce9` |
| `libShengUfs.a` (verified + read-only build) | `02fa59aee9bd0571367547a1729805c22b12b5e07de21c04a7ad6c883e8e355f` |
| build `.config` (`config-routea`; the working `.config` is restored to the T0 one afterwards) | `01e26c03f5eb0193a5e36a9a3007e5c8f8572aa2c8c75e4c1036599050d62bc1` |
| original static+System trust bundle | `7416ca4f8377146626bb284e2133c76bee6cb4e3ee0af5d648b186235a7323a7` |
| `userdata-root.img` 9,382,658,048 B = 8,948 MiB | `fd43ee7035ce185ce4215ac93fdc006fd784a54b3b7442e21457c226cbe03093` (manifest block `bc908a6c…`; 35 chunk hashes in `~/unixnu/artifacts/unixnu-root/chunks.sha256`) |

**Design** (decision 1, route A): `CONFIG_XNU_UFS_VERIFIED_BLOCK=y` builds ShengUfs with `-DNATIVE_VERIFIED_BLOCK=1 -DNATIVE_VERIFIED_BLOCK_MULTI_POLICY=1` (and keeps `-DNATIVE_UFS_READ_ONLY=1`).
HANDOFF 6.2's "pair with the verified VirtIO driver" was NOT used: the verified root queries (`native_verified_block_root_authorized`, `_manifest_sha384`, `_volume_device`) are now in
ShengUfs itself (`verifiedVolumeQuery`, the UFS branch of the VirtIO driver's query); the unverified stubs and the `native-ufs-allow-unverified` bypass are compiled out of that build. The
UniXNU build gate for `XNU_OWNER_ROOT_TRUST` accepts `XNU_UFS_VERIFIED_BLOCK` as verified block storage (an edit to `scripts/build-xnu-4k-baseline.sh`, committed in the UniXNU repo).
`scripts/linux/owner-policy/make-owner-root-archive.py` builds `libOwnerRoot.a`: `verified_root_key` = our anchor (the only anchor), `verified_root_policies[2]` = OS and SystemOS manifests
(47,481,664 + 25,805,344 B), the diag8 probe object (never run: no `offline-owner-root-check`), four real OS sample blocks. No `RootAnchor.c`.
Config: `configs/ownerroot.overlay`; build: `UNIXNU_UNIQUE_CHIP_ID=$(tr -d ' \n' < ~/unixnu/unique-chip-id.txt) UEFI=$HOME/unixnu/uefi-amethyst scripts/build-routea.sh` (backs up and restores `board.toml` and, unless `KEEP_CONFIG=1`, `.config`).
Boot args: `-v serial=3 debug=0x14e -enable_kprintf_spam -textconsole sheng-pmgr=2 native-ufs-root=1 sheng-data-persist=0 sheng-log=0 offline-apfs-load=1 offline-owner-root-audit=1`
(no `rd=md0`, no `native-ufs-allow-unverified`, no probe argument). ADT `/chosen root-matching` = `04769D26-2CA0-4825-B443-E2E5F88300F2` (OS); the SystemOS UUID `8846FE78-2910-4297-AF97-D59BB6F8FC16` is compiled into the kernel
(`owner-data-volume.h`) and signed in the second policy. `board.toml` `[userdata]` now holds the unixnu range 53,608,192..61,996,799 (capacity check only; the old values were stale) and `size_mib = 256` is applied only inside the build script.

**Offline checks** (`python3 -I scripts/check-routea.py <out/.../amethyst>`: ALL PASS, 41 checks; plus `check-ufs-readonly.py` ALL PASS (9) and `check-ufs-opcodes.py` ALL PASS (43) on this kernel):
each of the 13 symbols present once; the anchor bytes occur once in the kernel and equal `anchor.bin`; policy count 2 and both policies byte-equal to the signed manifests; both manifests open with the kernel-resident anchor (kernel's
`verified_root.c`, host build) and are refused by a flipped anchor; signed UUIDs/sizes/digests as expected; payload kernel = built kernel; trust bundle `7416ca4f…`; boot args as above; ADT root match; the boot image's gzip'd field
decompresses to 271,581,376 B = arm64 `image_size` field = 192 B shim + 3 MiB firmware + the payload as exact tail (the lengths match the real bytes); boot.img 76.2 MiB, payload 256 MiB, decompressed 259 MiB, all < 768 MiB.
Host verification of the *image*: both windows of `userdata-root.img` verified block by block against the signed policies (`ownerpolicy.py check`: OS 1,483,785 blocks, SystemOS 806,400 blocks) and hash to the signed image digests;
the real APFS volume UUIDs read out of the windows equal the signed ones (OS `04769D26…` "…J207J208OS", SystemOS `8846FE78…` "…SystemCryptex"), so the publisher's wait for the signed UUID can be satisfied.

**What the first boot should show (expected, not yet seen on hardware)**: the same UEFI/XNU start as T0; ShengUfs takes over UFS (T0 proved this); log line `NativeUfs: split device: Data persistence disabled; diagnostic log window is in unixnu`;
OS and SystemOS windows prepared and published after their signed UUIDs are seen; APFS root mounts read-only and root authentication is accepted through the owner policy (no `rootvp not authenticated after mounting` panic);
`launchd` and dyld run with the original trust cache; SystemOS mounts and the shared cache maps; boot tasks start; the run then stops with tzinit unable to locate Data / read-only `/private/var` errors and a PID termination
(upstream's own boundary on their device, `ROOT-BRINGUP.md`): **that is a PASS for T1**. Nothing is written (`sheng-log=0`, read-only kernel).
**Failure indicators**: panic `rootvp not authenticated after mounting` (authorization refused: UUID/policy/window mismatch); a `UFS ROOT FAILURE` panic or `NativeUfs: root bring-up failed: <stage>` (takeover regression, not seen in T0);
`no valid root manifest in unixnu (status N, magic ...)` (image not written, wrong partition, or the `unixnu` entry is missing); a stall at `Waiting for signed UUID` (media never published: the window did not authenticate); `read block integrity`
stage / integrity-failure count (bytes on the partition differ from the signed image: rewrite and read back); firmware message `no boot entry found` (payload/BootShim length problem: checked above, should not occur); a black screen right after the
firmware (kernel hang before console; compare with T0, which printed). Photograph any panic text: it names the stage.

**Not proven** (said plainly): the verified read path, the owner policy acceptance, SystemOS mounting and the shared cache on THIS phone; boot time with 72 MB of policy tables hashed per block; the `Cryptex` role lookup. `OWNER_DATA_MOUNT`/`NATIVE_AIR_INIT` are off (no Data seed).

**Partitioner task (owner's task 1), done 2026-11-18**: `zip`, `unzip` and `zig` installed by the owner; `scripts/build.sh` gained `TARGET_CC` and the helper is built with
`TARGET_CC="zig cc -target aarch64-linux-musl" sh scripts/build.sh` (checked: ELF64, AArch64, statically linked, no INTERP, 200,048 B, sha256 `9658a8ba248f107635fd05e69c3a110bc387cf4e52f640b5e6afa706256e539a`, contains `wipe-plan`/`wipe-apply`/`wipe-restore`;
it was not executed: the host is x86-64). The three dist ZIPs were rebuilt (modes inspect/plan/apply; wipe mode lives in the helper and is driven by `installer/wipe-run.sh`, not by a ZIP). Full offline suite: **258 passed, 0 failed**.
Tag `wipe-mode-review` in `Amethyst-UniXNU-Partitioner` (branch `wipe-mode-review`, not pushed).

### 13.1 Correction 2026-11-18: the 256 MiB payload image did NOT boot; rebuilt with a 160 MiB payload

Hardware observation (owner): `fastboot boot boot-ownerroot.img` printed Sending OKAY / Booting OKAY, the screen stayed black and `fastboot devices` still listed the phone: the vendor loader never handed off.
That image (`6f44de42…`, kept as `~/unixnu/artifacts/routea/boot-ownerroot-256mib-DID-NOT-BOOT.img`) had a decompressed kernel field of 271,581,376 B = 259 MiB.
**Evidence for the size limit (decompressed, not compressed):** (1) MemoryMapLib reserves the `Kernel` region at 0xA8000000, size 0x10000000 = 256 MiB (`uefi-amethyst/Platforms/Xiaomi/amethystPkg/Library/MemoryMapLib/MemoryMapLib.c:41`);
271,581,376 exceeds 268,435,456 by 3,145,920 B (= shim 192 B + firmware 3 MiB + the 256 MiB payload minus the region). (2) Upstream's own device notes (`ROOT-BRINGUP.md` "Clean seed / smaller Data candidate"): a candidate with a 400 MiB FAT payload
(boot image 303,636,480 B) was received (Booting OKAY) and the device reappeared in fastboot; the same work restored "the known-working 160 MiB payload" (boot image 80,248,832 B) and that booted to userspace. (3) Our compressed size
(79.9 MB) equals the proven one (80.2 MB), so compression is not the difference. **What is NOT established:** the vendor loader's exact limit (no source for it was found; the notes say the exact constraint is unconfirmed); the 256 MiB Kernel region is the best-supported explanation.
**Fix:** `PAYLOAD_MIB=160` (new default in `scripts/build-routea.sh`; `SKIP_KERNEL=1` reuses the kernel byte for byte): decompressed image 170,918,080 B = 163.0 MiB (93 MiB below the region), payload files 118.9 MiB = 74.3 % of the volume
(the tool's own limit is 95 %, so 126 MiB is the smallest it accepts). Same kernel `8678d73d…`, same libOwnerRoot, same ADT, trust bundle and boot args; only the FAT size and the BootShim lengths (image_size 170,918,080; embedded payload 167,772,160) changed.

| Artifact (160 MiB payload) | Value |
|---|---|
| `~/unixnu/boot-ownerroot.img` (copy `artifacts/routea/boot-ownerroot-160mib.img`), 79,831,040 B | sha256 `5fb494bcd902875723b72ff30ed81d747035985acd1684da10e436950b5d8b97` |
| `payload.img`, 167,772,160 B | `8c19e9a405c24c3a946e35915f6f2a5b7e0e857f3fa3798a045195442503df80` |
| kernel (unchanged) | `8678d73d5f00cb1b5d6f68a8feb1e7644550a8dd089feb6a88f5c8a1df6dabcb` |

Re-run results: `check-routea.py` ALL PASS (42 checks, one new: the decompressed image must leave at least 64 MiB below the 256 MiB region), `check-ufs-readonly.py` ALL PASS (9), `check-ufs-opcodes.py` ALL PASS (43; same kernel).
If this image also stays in fastboot: the next bisect steps are (a) the proven T0 kernel in the same 160 MiB payload (separates payload size from kernel content), (b) 126-128 MiB payload; do not enlarge anything.

## 14. Route A result (owner, 2026-11-18): PASS

Boot image `5fb494bc…` (160 MiB payload) booted from `fastboot boot` and reached the predicted boundary: UMD_INIT "Created Universal Persona Successfully" (the persona manifest save fails: read-only), many launchd boot tasks (exclaves-boot, fsck,
mount-phase-1, data-protection, finish-obliteration, commit-boot-mode, detect-installed-roots, restore-datapartition optional/not present, mount-phase-2, init-with-data-volume, dirs_cleaner, keybag, init_featureflags ...), errno 30 (read-only) errors, then
`tzinit: Unable to locate data: resetting to system partition: No such file or directory`, pid 17 exited (exit 30), panic `(tzinit[17]) exited`. **This is the T1 pass**: root from `unixnu` authenticated by our own anchor through VerifiedRoot, read-only,
launchd and dyld with the shared cache from SystemOS, nothing written to the phone. Transcription is from the owner's report, not a captured log. Tag `routea-launchd-ok` (device repo, ShengUfs, UniXNU).
Hardware-proven now: UFS takeover, GPT/unixnu read, verified block reads of both windows, owner-root acceptance, SystemOS mount and cache carrier, boot manifest, original trust caches. Not yet: any writable Data volume, SpringBoard, display of UI, touch, GPU.

## 15. Plan to SpringBoard (2026-11-18; PLAN ONLY, nothing built). Rules kept: read-only root, `sheng-log=0 sheng-data-persist=0`, RAM-only `fastboot boot`, no UFS write path in any kernel.

Sources of the facts below: the owner's Route A result (section 14); the repository's own records (`ROOT-BRINGUP.md`, `scripts/log/WORKING-BOOT.md`, `.github/workflows/*`, `board.toml`); the UniXNU build scripts; two read-only Haiku searches
(checked by hand where it mattered: the commits named exist in this repo; `CONFIG_XNU_WATCHDOG_POLICY=y` IS in our defconfig, the searcher missed it).

### 15.1 Data volume (the next boundary: `tzinit: Unable to locate data`)
- **What is needed:** a writable APFS Data volume whose APFS volume UUID the kernel is told (`CONFIG_XNU_OWNER_DATA_MOUNT=y`, `CONFIG_XNU_OWNER_DATA_VOLUME_UUID="<seed UUID>"`; `OWNER_BOOT_MANIFEST` is already on). Upstream's design is a RAM seed: a 2 GiB logical APFS image,
  zero-page packed (`DBRDISK1`), loaded by DarwinBoot, served by `NativeRamBlock` (volatile, "fresh seed every boot"), `ephemeral-storage=1` in the ADT.
- **Build it where:** on a macOS GitHub runner in OUR fork, not locally. Creating and editing APFS needs macOS (`hdiutil`, `diskutil`; the repo itself says "this Linux environment has no hdiutil or mkfs.apfs", and no Linux APFS writer exists in the tree: apfsprogs/linux-apfs-rw were not evaluated and are not recommended for this).
  The packer (`DarwinBoot/Test/packed_ramdisk.py`, pure Python, in our tree) runs anywhere.
- **Inputs from our IPSW:** only the OS disk image `044-76040-038.dmg` (sha256 `3f99b859…`, identical to ours; the workflow downloads it from Apple's CDN and checks `/sbin/launchd` `8cec9a3c…`). Nothing of ours is secret in that job.
- **Do not reuse upstream's three workflows as they are:** `skip-setup-seed.yml` and `watchdog-seed.yml` hard-code `run-id: 41169591242` (a run that does not exist in a fork) and pin the first seed's hash `0ce5f13c…`, which changes with every APFS creation (random volume UUID).
  Plan: ONE new workflow `amethyst-ram-seed.yml` in our fork that chains: data-seed -> pack -> watchdog override -> skip-setup -> pack, writes `seed.json` (volume UUID, hashes), and encrypts the result with `openssl enc -aes-256-cbc -pbkdf2 -iter 200000` under our own
  `ARTIFACT_PASSPHRASE` environment secret (the seed is an Apple-derived `/private/var`; fork artifacts of a public repo are not private), `retention-days` raised from 1/7 (up to the repository maximum, 90). I write the file; the owner commits it to the fork (I never push).
- **How it attaches (board.toml / payload):** `unixnu payload --data-ramdisk <seed.packed>` (staged as `Payloads/scratch-data.img`, `initrd =` in `unixnu.toml`); `[payload.adt] packed_data_ramdisk = true` (CURRENT value `false` would make DarwinBoot expand a dense 2 GiB into the owned window);
  `persistent_data = false` (keeps `ephemeral-storage=1`); `sheng-data-persist=0` stays. The kernel rewrites the placeholder UUID from `seed.json`.
- **Fit:** a clean packed seed is about 1 MB (upstream: 1,011,840 B; the dirty one was 247,140,928 B, 235.7 MiB, near the loader's 256 MiB packed-input cap), so the payload stays about 120 MiB inside the 160 MiB FAT (95 % gate = 152 MiB) and the decompressed image stays about 163 MiB, far under the 256 MiB Kernel region.
  The workflow must exclude `staged_system_apps` before copying (it does) and the plan adds a gate: refuse a packed seed above 8 MiB. RAM: logical size 2 GiB is the sparse path (4 MiB pointer table plus the nonzero pages); writes live in RAM only.
- **"Load the seed from the unixnu tail instead":** no such loader exists; the store-window path writes UFS (`sheng-data-persist=2`) and contradicts the read-only rule; the root manifest v2 "data object" idea would need a new kernel-side reader. Not recommended.
- **Host verification before any boot:** decrypt, check `DBRDISK1` header and sizes, expand and read the APFS volume UUID out of the image (the APSB scan used for the OS window works), compare with `seed.json`.

### 15.2 Watchdog override and the AppleKeyStore stand-in
- **AppleKeyStore stand-in:** `AppleKeyStoreState` is already in `board.toml` and linked into our kernel. `NativeKeyStoreEvents.cpp` registers a user client that answers `libaks`/`MobileKeyBag` state queries (no passcode, nothing locked) only when `sheng-aks=1`.
  So this is one boot argument, no new code, no storage access. (`KeyStoreProbe.cpp` in `scripts/log` is the older V47 variant.) Commit `8bd7b0d` (2026-11-07, V45-V52: lock screen skip).
- **Watchdog-unavailable override:** `watchdogd` traps (SIGTRAP, namespace 22) because `IOWatchdog` is absent on this hardware (evidence `b864c14`; reproduced offline by `check-watchdogd-branches.py`, which needs the Apple binary). Upstream's fix is NOT a kernel change: it edits the Data seed so launchd treats `com.apple.watchdogd` and
  `com.apple.watchdog` as disabled (`disabled.plist` override plus the `disabled.migrated` marker), `scripts/log/disable-watchdog-seed.py` (commits `06daab8`, `d27b409`, `dffd26b` 2026-10-31 .. 2026-11-14), macOS only. It is a temporary, reversible override: the script says to remove it once a real watchdog backend exists, and the records say never to
  claim watchdog protection. A kernel-side provider (`sheng_boot_watchdog_policy`, asteroids' `BootWatchdogPolicy.c`) is referenced by `patches/xnu/zzz-boot-progress.patch` but its source is not in any of our trees; our defconfig sets `CONFIG_XNU_WATCHDOG_POLICY=y` without a consumer I could find (to be checked before relying on it).
- **Skip Setup / first-boot jobs:** `scripts/log/skip-setup-seed.py` (`3b45c20`, `eb2bbde`, 2026-11-04; macOS only) marks Setup done (`BKNoWatchdogs`) and disables first-boot blocking jobs inside the seed; same workflow job as the watchdog edit.
- **Buildable here:** the keystore argument yes (already linked); both seed edits only on the macOS runner (the seed contents are the only thing they change; our kernel and root stay as they are).

### 15.3 Display: the "CPU presentation" path of 2026-11-02 (commit `140c844`, images `amethyst-cpu-present` / `-scale2`)
- **What upstream ran:** boot args `offline-mobile-graphics-load=1 offline-legacy-register=1 offline-legacy-phase=4 offline-legacy-gop=1 offline-legacy-pm=1 offline-legacy-unit-scale=2 offline-legacy-validate=1 offline-legacy-transfer=1 offline-legacy-cpu-present=1 sheng-log=1` on top of the
  authenticated root/userland baseline, with the RAM seed, original trust bundle and the watchdog/skip-setup seed edits. Result recorded: a white Apple UI "Press home to upgrade" (text larger with scale 2), touch and Home input absent, GPU not used, ~150 swaps, early swaps 1.7-2.5 s each. "UI presentation, not a working desktop".
- **Code:** `drivers/NativeMobileDisplay/{NativeMobileDisplay,NativeLegacyDisplay,NativeGOPPresenter}.cpp` are in this repo (fork of GopFramebuffer); the arguments are parsed in `NativeLegacyDisplay.cpp` (`offline-legacy-cpu-present`); kernel patches `offline-component-load-probes.patch` / `offline-legacy-start.patch` are in UniXNU; the build switches are
  `CONFIG_XNU_NATIVE_MOBILE_DISPLAY` and `CONFIG_XNU_NATIVE_LEGACY_DISPLAY` (both `n` in our defconfig now). Boot args do not touch storage.
- **The one real gap:** `build-xnu-4k-baseline.sh` links `build/gop-framebuffer/libGopFramebuffer.late.a` and `build/native-legacy-display/libNativeLegacyDisplay.late.a` only after checking a `build-report.json` (archive hash and the source hashes). The component catalog entry is `build_stage = "embedded"` with an empty `build`, and I have NOT found the script that
  produces those two `.late.a` archives and reports (the amethyst `build-arm-driver.py` can compile the objects: `NativeLegacyDisplay`, `NativeGOPPresenter` are its auxiliary components). First display task: find or write that archive step; it is a host-only toolchain job (the toolchain in `/opt/unixnu-linux` builds everything else), but until it exists the display kernel cannot be linked.
- **Not reproducible:** the 11-02 images, the kernels (`ffd9eb12…`), `pack-log.py` inputs (owner-union baseline, firmware donors under another user's home), the photos. We rebuild through our own `unixnu` pipeline instead, not through `pack-log.py`.
- **Differences we impose:** `sheng-log=0` (the recipe's `sheng-log=1` wrote UFS; if it turns out the display needs it, that is a separate reviewed decision, default NO); verified root instead of `native-ufs-allow-unverified`. Without the log, evidence is the screen plus sysctl counters.
- **Input:** the real touch is a Goodix (device-local `scripts/log/*Goodix*`, V60 results: taps/scroll/swipes, single touch). Needed only after the UI shows; buttons also work in V60. Not part of the first milestones.

### 15.4 Ordered milestones, expected screen, risks
| # | Milestone | Built how | Expected screen / evidence | Main risks |
|---|---|---|---|---|
| M1 | RAM Data seed (clean, packed) | macOS job in our fork, then host checks | no phone step; host: packed size about 1 MB, `DBRDISK1`, APFS volume UUID read from the image = `seed.json` | runner image changes; APFS UUID differs per run (we read it, never assume) |
| M2 | Route A kernel + Data mount | `OWNER_DATA_MOUNT=y`, seed UUID, `packed_data_ramdisk=true`, same read-only flags; payload about 120 MiB | text console, boot tasks go PAST `tzinit` and `init-with-data-volume`; then services start; the known next failure is `watchdogd` exiting (namespace 22, subcode 0x55) and "Too many corpses" (upstream's data-small result) | Data mount hook never run on this phone; UUID typo; payload/region sizes (checked by script) |
| M3 | + watchdog override | seed edit (same workflow), no kernel change | no `watchdogd` panic; console keeps scrolling or idles; service crashes may remain (SpringBoard/bluetoothd...) | override is a launchd-level workaround only; other services may also trap |
| M4 | + `sheng-aks=1`, skip-setup in the seed | boot arg + seed | still text; fewer first-boot blockers; no passcode state | `skip-setup` only proven on upstream's seed layout |
| M5 | + display, CPU presentation | `NATIVE_MOBILE_DISPLAY` + `NATIVE_LEGACY_DISPLAY`, the 8 `offline-legacy-*` args, `sheng-log=0` | white Apple UI ("Press home to upgrade" / Hello pages), larger text with unit-scale 2, slow swaps (seconds at first), no touch | missing `.late.a` build step; panel/backlight state; the unknown timing query slot guarded upstream; last-client cleanup may panic |
| M6 | SpringBoard home screen | M5 + M3/M4 seed (Setup done) | icons on a plain background, no GPU effects, no input | upgrade screen needs the Home button (input absent); crashes without the GPU; needs touch/buttons work next |
Later: touch/buttons (device-local Goodix path), then the GPU add-on (fork `gpu-addon.yml`, encrypted artifact), each as its own reviewed step. Every boot is `fastboot boot`; nothing is written to the phone.

### 15.5 What the owner needs to do on GitHub (nothing is pushed by me)
1. Fork `IOS4Amethyst/UniXNU-amethyst` (HANDOFF section 8, steps 1-4), enable Actions, create the environment and environment secret `ARTIFACT_PASSPHRASE` (generated locally, never pasted anywhere), raise artifact retention.
2. After I prepare `amethyst-ram-seed.yml` (a file in our repo, reviewed by you): commit it to the fork's default branch, run it once on `macos-15` (or `macos-14` as upstream's data-seed job), download the encrypted artifact, decrypt locally with the same passphrase, and send me only the file list and sha256 values (`seed.json` is not secret).
3. Do not run the upstream skip-setup/watchdog workflows in the fork unchanged (their run id does not exist there).

### 15.6 Work log after plan approval (2026-11-18)
- **Seed workflow (written, awaiting owner review, NOT committed):** `.github/workflows/amethyst-ram-seed.yml`, `scripts/seed/verify-seed-macos.py`, `scripts/seed/decrypt-verify-seed.py`, and `--volume-uuid` added to `scripts/log/disable-watchdog-seed.py`
  and `scripts/log/skip-setup-seed.py` (both hard-coded upstream's UUID `A173DCC8-...`, which cannot hold in a fork: every `hdiutil create` makes a new one). Local checks: every shell block of the workflow passes `bash -n`, its Python blocks compile, both edit scripts' `--check` pass,
  and `decrypt-verify-seed.py` passes on a synthetic encrypted artifact (3 seeds, wrong-passphrase and tamper cases refused). NOT tested: anything that needs macOS (the whole CI job).
- **`CONFIG_XNU_WATCHDOG_POLICY` has no consumer.** It appears only in `configs/amethyst_defconfig`; no script, patch or source reads `XNU_WATCHDOG_POLICY`. The related kernel code is `sheng_boot_watchdog_policy()` in `load_init_program` (kern_exec.c, from `zzz-boot-progress.patch`), which is
  compiled only with `XNU_BOOT_PROGRESS` AND `XNU_OWNER_DATA_MOUNT`; its provider (asteroids `BootWatchdogPolicy.c`) and `scripts/build-boot-progress.py` are not in our trees, and our kernel has neither symbol. So today the only watchdog override path is the seed edit.
  A kernel-side alternative would be our own small patch that writes `disabled.plist` into the RAM Data volume after the Data mount (the coachz patch in `drivers/QcomBaseband` does this for another device); not needed unless the seed edit fails.
- **Display `.late.a` producer (M5 blocker):** found in history, deleted, not drop-in. `scripts/build-native-legacy-display.py` last existed at `2aebbd7` (added `193977b`, removed `c2a046d` "follow UniXNU build structure"; wired as a `[kernel] archives` entry; writes `build-report.json` with `source_sha256`,
  `compiled/late_object_sha256`, `archive_sha256`, `virtual_entries=358`). Its inputs no longer exist here: `kits/NativePrelink`, `kits/amethyst/*` probe sources, `build/native-prelink/*-candidate.macho` reference kernels, `build/display-analysis/*.json` (output of `audit-mobile-graphics-legacy.py`, which IS in UniXNU and needs the original kernelcache).
  The "late" step is `llvm-objcopy --remove-section=__DATA,__mod_init_func --globalize-symbol=__GLOBAL__sub_I_<X>.cpp` (host `/usr/bin/llvm-objcopy` is available) then `ar rcs`. `libGopFramebuffer.late.a` (mobile display) has NO producer in any ref; its recipe is simple (compile with `build-arm-driver.py GopFramebuffer`,
  objcopy, `ar`, write `build-report.json` with `kit_revision`, `source_sha256`, object hashes). Estimated work: GOP archive small; legacy archive = reconstruct the builder against current infrastructure (a day-class job, with the audit step run on our `kernelcache.decompressed`). Decision for the owner: do M2-M4 first; M5 needs this as its own task.
