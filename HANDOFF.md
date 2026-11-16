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
| Build output | `~/unixnu/UniXNU/out/amethyst/ipados-17.7.11-21H461/amethyst/` (tree, kernel, payload, boot, logs). `kernel/kernel.macho` there is the **diag8 kernel** |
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

## 10. Open decisions for the owner

1. Route A (policies linked into the kernel, about 72 MB) for T1, or invest in route C (read hash tables from `unixnu`, smaller boot image, driver work)?
2. Run T0 (read-only UFS readiness) before partitioning?
3. Approve writing the partitioner's no-shrink/wipe mode (about 60 lines, reviewed by you before any use).
4. Fork trial timing (independent of the kernel work).
