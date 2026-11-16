# Plan: dedicated `unixnu` partition, reinstall Android, reproduce V60

Status: **plan only, nothing executed.** Written 2026-11-16 for review. I (the assistant) never run `adb`, `fastboot` or
`partition.py`; every device command below is for you to run after reading it. Only `userdata` (`/dev/block/sda33`) and the new
`unixnu` are ever written. `xbl`, `uefi`, `abl` and every other partition are never written (see the GPT note in section 2).

## 0. Read this first: two blockers and four decisions

**Blocker A: V60 cannot be rebuilt from the repository.** The partition and root-image work is reproducible here. The V60 *boot
image* is not. `README.md` and `scripts/log/WORKING-BOOT.md` say the V60 images come from `scripts/log/pack-log.py` run on inputs
that are not in git and that no clean-checkout reproduction exists. I checked this tree: there is no `staging/`, no `.scratch/`, and
and no V60 kernel, GPU add-on, owner trust bundle or packed Data seed anywhere under `/home/TheTechGuy69` (I searched by name). `pack-log.py` also asserts a
baseline image hash (`BASE_SHA256`), so it refuses any other baseline. Details in section 3. Without the V60 inputs, writing
`unixnu` gives you a root partition that nothing we can build today will boot.

**Blocker B: `board.toml [userdata]` describes a different phone.** `first_lba = 0x26c000`, `last_lba = 0x76b5ffa` is a 465 GiB
userdata (a 512 GB model). Yours is 243,538,046,976 bytes (226.8 GiB, from `fastboot getvar all`). The builder uses these LBAs only
for a capacity check, so this does not break the image, but every number in upstream's notes ("~122 GiB free tail") is for the
bigger unit. All geometry below is computed from *your* GPT in the read-only `inspect` step.

**Decisions I need from you (section 7 lists them again):**
1. Can you get the V60 inputs from upstream (artifacts, or the exact baseline image)? If not, stop before the partition work.
2. `unixnu` size: I recommend **32 GiB**.
3. OK for me to write a *no-shrink* mode for `partition.py` (about 60 lines, reviewed by you before use)?
4. Format `userdata` with OrangeFox's *Format Data* (my recommendation) or by hand?

## 1. OrangeFox support in `partition.py` and `twrp.sh`

Both scripts gate on `ro.twrp.version`, which is empty on OrangeFox. The change below accepts OrangeFox only when
`init.svc.recovery=running` **and** `orangefox.postinit.status=1`; every other check is untouched (root, `sys.boot_completed != 1`,
serial, kernel, by-name path, sizes, GPT comparison, command list). The scripts are run as `sh <path>/twrp.sh ...`, so the
`#!/system/bin/sh` shebang is not used; you reported `sh` at `/sbin/sh`, which is enough. Your command list is complete
(`sha256sum cmp dd blockdev readlink sync umount`). I tested the change on a scratch copy: `sh -n twrp.sh` passes and
`test_dual_sys.py` passes (12 tests). The tests only fake TWRP, so an OrangeFox case should be added when the change is committed.

```diff
--- a/scripts/dual_sys/partition.py	2026-11-16 14:33:38.254061698 +0800
+++ b/scripts/dual_sys/partition.py	2026-11-16 14:33:38.269584816 +0800
@@ -1,5 +1,5 @@
 #!/usr/bin/env python3
-"""Plan or apply a userdata/F2FS split through a rooted TWRP ADB connection."""
+"""Plan or apply a userdata/F2FS split through a rooted TWRP or OrangeFox ADB connection."""
 import argparse
 import hashlib
 import json
@@ -58,7 +58,12 @@
 def identity(adb):
     require(adb.shell('id -u') == '0', 'ADB must already run as root in recovery')
     twrp = adb.shell('getprop ro.twrp.version')
-    require(twrp and adb.shell('getprop sys.boot_completed') != '1', 'boot a compatible TWRP recovery first')
+    # OrangeFox leaves ro.twrp.version empty: accept it only while its recovery service and post-init are up.
+    orangefox = (adb.shell('getprop init.svc.recovery') == 'running' and
+                 adb.shell('getprop orangefox.postinit.status') == '1')
+    require((twrp or orangefox) and adb.shell('getprop sys.boot_completed') != '1',
+            'boot a compatible TWRP or OrangeFox recovery first')
+    twrp = twrp or 'OrangeFox'
     serial = adb.shell('getprop ro.serialno') or adb.shell('getprop ro.boot.serialno')
     require(serial, 'recovery did not report a hardware serial')
     raw = block_path(adb.shell('readlink -f /dev/block/by-name/userdata'))
@@ -93,7 +98,7 @@
 
 def show(info, gpt):
     print(f"Device: {info['model']} ({info['device']}), ADB {info['adb_serial']}")
-    print(f"TWRP: {info['twrp']}; kernel: {info['kernel']}; architecture: {info['machine']}")
+    print(f"Recovery: {info['twrp']}; kernel: {info['kernel']}; architecture: {info['machine']}")
     print(f"Disk: {info['disk']}; logical sector: {info['sector']} bytes")
     print('Index  Name                        First LBA       Last LBA        GiB')
     for e in gpt.entries:
--- a/scripts/dual_sys/twrp.sh	2026-11-16 14:33:38.254107458 +0800
+++ b/scripts/dual_sys/twrp.sh	2026-11-16 14:33:38.269650716 +0800
@@ -6,7 +6,11 @@
 
 stop() { echo "STOP: $*" >&2; exit 1; }
 [ "$(id -u)" = 0 ] || stop 'root recovery required'
-[ -n "$(getprop ro.twrp.version)" ] || stop 'TWRP required'
+if [ -z "$(getprop ro.twrp.version)" ]; then
+    # OrangeFox: ro.twrp.version is empty; require its recovery service and post-init to be up.
+    [ "$(getprop init.svc.recovery)" = running ] && [ "$(getprop orangefox.postinit.status)" = 1 ] ||
+        stop 'TWRP or OrangeFox required'
+fi
 [ "$(getprop sys.boot_completed)" != 1 ] || stop 'Android is running'
 for command in sha256sum cmp dd blockdev readlink sync umount; do
     command -v "$command" >/dev/null || stop "missing command: $command"
```

## 2. Skip `f2fs-shrink` and format after the GPT split?

**Recommendation: yes, skip it.** You accept a wipe, so moving data is pure risk.

- `f2fs-shrink` resizes online through `F2FS_IOC_RESIZE_FS`: the kernel relocates every allocated section out of the tail before
  `partition.py` may touch the GPT. On a 227 GiB filesystem that is a long, write-heavy operation that depends on the recovery
  kernel supporting the ioctl and on `/data` being decrypted and mounted. You said your last attempt stuck and reset the phone; I
  can't tell the cause from here, but this long operation is the most plausible one, and skipping it removes it.
- Without the shrink, the only writes are two small GPT regions and a format. For a 4096-byte-sector disk with the usual 128-entry table, the primary region is 6
  sectors (24 KiB: protective MBR, header, 4 table sectors) and the backup region is 5 sectors (20 KiB); `inspect` prints the real values.
- The recovery docs in `docs/porting/dual-system-partition.md` require `/data` unmounted before the GPT write. In the wipe flow
  you never decrypt or mount it (press cancel at the password prompt), so there is nothing to unmount.

**What has to change in the scripts (not written yet):** `partition.py plan/apply` currently needs `--helper` and calls
`f2fs-shrink probe/shrink/offline`, and `twrp.sh apply` runs them. A `--wipe` mode would (a) skip the helper, the F2FS probe and
`expected_blocks`, (b) refuse to run if `/proc/mounts` mentions `sda33`, `by-name/userdata` or any `dm-*` over it, (c) require the
typed confirmation to include the word `WIPE`, (d) in `twrp.sh` skip the shrink and `umount` lines and keep both `compare_gpt` calls,
the backup-first order and every readback. `gpt.py split()` is reused unchanged. It stays a separate subcommand so the
normal path is untouched. I'd show you the diff before you run anything.

**GPT changes (from `gpt.py split()`):**
- `userdata` keeps its start, type, GUID and attributes. Only its *end LBA* changes, to `unixnu_start - 1`.
- A new entry takes the first unused slot: type `0fc63daf-8483-4772-8e79-3d69d8477de4` (Linux data), a fresh random partition
  GUID, name `unixnu`, attributes 0, 1 MiB aligned, ending at the last 1 MiB boundary inside userdata's old end.
- Header CRCs and the entry-table CRC are recomputed; both copies are rebuilt and re-parsed by the same validator before use.
- Every other entry is byte-identical. Because the GPT is stored in sectors, those same bytes are rewritten for all partitions
  on that disk. If `xbl`, `abl` or `uefi` entries live on this disk, their *table entries* are re-written with identical bytes;
  their contents are never read or written. Step 2.2 below checks that only two entries differ before anything is written. Say if
  that still conflicts with your rule.

**Off-device copies and restore.** Before any write, `inspect`/`plan` saves `gpt-primary.before` and `gpt-backup.before`. I also
want you to pull them yourself (step 1.3) and hash them twice, so a second copy exists on another disk. Restore is in section 4.

**Which size.** The root image is about 8,948 MiB (8.74 GiB: 1 MiB manifest, the OS window of 6,077,580,800 bytes rounded up to 5,797 MiB,
and the 3,150 MiB SystemOS window; `--dry-run` prints the exact numbers), plus a 32 MiB log window at the tail and a 4 MiB
guard, so the hard minimum is about 8,984 MiB (8.77 GiB). Upstream's V60 notes imply ~131 GiB
(8.74 GiB image + ~122 GiB free tail), but that was on the larger phone and I could not find the number stated. I recommend
**32 GiB**: room for a later persistent Data store and another root pin, and Android keeps about 194 GiB. A different size only
changes `--size-gib`.

## 3. What goes into `unixnu`, and the V60 inputs

### 3.1 The root image (reproducible here)

`./unixnu build userdata` writes `userdata-root.img`: a 4096-byte `SHNGROOT` manifest zero-padded to 1 MiB, then the unchanged
`OS` window (IPSW `044-76040-038.dmg`, APFS volume UUID `04769D26-2CA0-4825-B443-E2E5F88300F2`) at 0x100000, then the unchanged
`SystemOS` window (`044-76034-038.dmg`, cryptex volume UUID `8846FE78-2910-4297-AF97-D59BB6F8FC16`). The UUIDs belong to the
images; the repo pins them in its checks. On Linux the UDIF image is decoded by `scripts/unixnu/udif.py` with
`/opt/unixnu-linux/bin/lzfse` (present on this machine). Local copies of both images are in `ipsw-dl/`; the builder can also
fetch them from the IPSW URL it already uses.

Things to fix before using it:
- The report's `flash_command` is `fastboot flash userdata <image>`. **Do not use it**: it would overwrite userdata. The image
  is written to `unixnu` by the method in step 4.
- Set `[userdata] first_lba/last_lba` to `unixnu`'s real range (printed by `plan`) so the capacity check means something.
- NativeUfs finds the partition by GPT *name* (`userdata` for the anchor, `unixnu` for the root), so no LBA is baked into the
  boot image. I confirmed `userdata.py` only uses the LBAs for the capacity check.

### 3.2 The V60 boot image (not reproducible from the repo)

`pack-log.py` builds V60 as: baseline image + prelinked kernel + UEFI firmware body + Data seed + GPU add-on + owner trust bundle +
the options listed in `WORKING-BOOT.md`. Status of each input, as far as I can tell from the repository:

| Input | Where it comes from | Here? |
|---|---|---|
| Baseline `staging/amethyst-owner-union/Mu-amethyst-owner-union.img` | Earlier local build; its SHA-256 is asserted by `pack-log.py` | **Missing, and required** |
| V60 prelinked kernel `kernel-tap-v60` (572f3dcc…) | "Recorded XNU recipes", original `pe_init.o` (79f82aa9…), recovered Legacy ABI audit. README says no clean-checkout reproduction | **Missing**; our `./unixnu build kernel` is not the same kernel |
| Signed owner root policies and the owner anchor in the kernel | `build-owner-os-policy.py` needs macOS `hdiutil`/`diskutil`; the signing key is private to upstream ("local and must not be committed") | **Missing**; the kernel only accepts policies signed with that key |
| Data seed `skip-setup-seed-v4` (branch 952ad29, CI run 41995224691) | `skip-setup-seed.yml`, a macOS runner, built from the IPSW Data volume | Missing; could be rebuilt on a macOS runner |
| GPU add-on `asteroids-metal.addon` (c8d14d93…) and `owner-trust.bundle` (9be77135…) | `gpu-addon.yml` (NativeAdreno, AdrenoMetal), macOS runner | Missing; rebuildable on a macOS runner |
| Original static and System trust caches | IPSW (`Firmware/*.trustcache`) | Static one extracted (`da88460e…`); System one is a 2 KB fetch |
| UEFI firmware body (3 MiB) | `uefi-amethyst` build | Have a DEBUG build; V60's exact firmware is not recorded |

The honest reading: the *root partition* is ours to build, but V60 itself needs upstream's private pieces (baseline image, kernel,
signing key). Paths forward, from least to most work: (1) get the V60 image, or its inputs, from upstream; (2) rebuild the two CI
artifacts on a macOS runner and still need upstream's kernel and key; (3) build our own owner-root kernel, key and policies. That
last one is the frontier in `ROOT-BRINGUP.md` and a large piece of work, not part of this plan.

## 4. Undo, and Android afterwards

**Undo (back to the stock layout).** The user data is already gone, so undo is just the GPT:
1. Boot OrangeFox, do not decrypt or mount anything.
2. `check`: `sha256sum` your off-device `gpt-*.before` against the copies in the bundle.
3. Push `gpt-backup.before` and write it to the backup GPT LBA, read back and `cmp`; then push `gpt-primary.before` and write it
   to LBA 0, read back and `cmp`. (`twrp.sh` already does this ordering for the forward direction; a small `restore` subcommand
   would reuse it. Until it exists I'd hand you the exact `dd` lines for review.)
4. Reboot recovery, run `inspect`, confirm `userdata` has its original size and there is no `unixnu`.
5. Format Data, then `reboot system`.

**Android boot with a smaller userdata.** I haven't seen your ROM's fstab. In general, Android takes `/data` from the partition
by name and sizes F2FS from the device, so a smaller partition is fine. The real risk is the encryption state: with metadata
encryption, key material lives in `/metadata/vold` and a plain reformat that leaves stale keys can fail to mount. OrangeFox's
*Format Data* is meant to clear both. Step 1.6 (read the fstab line) and the gate at step 3.4 (boot Android *before* writing
`unixnu`) are there to catch this early while nothing else has changed. Fallback if Android won't boot: restore the GPT (above) and
Format Data again.

## 5. Step list (every write is preceded by a no-write check)

Notation: **[H]** host only, **[R]** read-only on the phone, **[W]** writes, with the exact target named.

### Phase 0: host preparation, no phone
0.1 **[H]** Apply the OrangeFox diff on a local branch of the UniXNU checkout. Run `python3 scripts/dual_sys/test_dual_sys.py` and `sh -n scripts/dual_sys/twrp.sh`.
0.2 **[H]** Decide the V60 route (section 3.2). **Gate: stop here if no V60 inputs are reachable.**
0.3 **[H]** Write and review the `--wipe` mode (section 2), with offline tests. No phone.
0.4 **[H]** `./unixnu build userdata --dry-run`, check the layout (OS at 1 MiB, SystemOS next, total about 8,948 MiB). Then build the image and record its SHA-256 and per-window hashes.

### Phase 1: read-only recon in OrangeFox
1.1 **[R]** Boot OrangeFox. At any password prompt choose cancel. Do not mount `/data`.
1.2 **[R]** `adb devices -l` (one device), then `python3 scripts/dual_sys/partition.py inspect`. Save the output. Check: userdata is `sda33`, 4096-byte sectors, and it is the last occupied partition; there is a free GPT entry; `unixnu` does not exist.
1.3 **[R]** Pull both GPT regions yourself with `adb exec-out dd if=/dev/block/sda bs=4096 skip=0 count=6` and the 5 sectors at `total-5`; do it twice and compare `sha256sum`. Store them on another disk.
1.4 **[R]** `adb shell cat /proc/mounts`: no `sda33`, `by-name/userdata`, or `dm-*` backed by it. `adb shell ls /dev/block | grep dm-` to see mappings.
1.5 **[R]** `adb shell blockdev --getsize64 /dev/block/by-name/userdata` must equal 243538046976 and match the GPT.
1.6 **[R]** If `/vendor/etc/fstab*` is readable in recovery, look at the `userdata` line (encryption flags, `reservedsize`).

### Phase 2: split the GPT (wipe mode)
2.1 **[H+R]** `partition.py plan --wipe --size-gib 32 --output <new dir>`. Writes only host files and recovery `/tmp`. It runs `twrp.sh check`.
2.2 **[H]** Review the printed layout and the `.before`/`.after` GPTs. Check: exactly two table entries differ (`userdata` end LBA, new `unixnu`); MBR, other entries and disk GUID unchanged; `unixnu` and `userdata` do not overlap and are 1 MiB aligned. I will give you a small host-only script to print this diff.
2.3 **[R]** Run `sh <recovery bundle>/twrp.sh check` yourself and read `CHECK OK; no GPT writes`.
2.4 **[W: GPT of sda only]** `partition.py apply --wipe ...`, type the confirmation. It writes backup GPT, reads it back, writes primary GPT, reads it back.
2.5 **[R]** Read-back check is built in. Then reboot recovery and run `partition.py verify --plan <plan.json>`: kernel ranges and GPT must match the plan.

### Phase 3: format userdata, and prove Android still boots
3.1 **[R]** `blockdev --getsize64` of `by-name/userdata` and `by-name/unixnu` match the plan; they do not overlap.
3.2 **[W: userdata only]** OrangeFox *Format Data*. Check afterwards: `/data` mounts, `df` shows about 194 GiB.
3.3 **[R]** `adb shell cat /proc/mounts`: `unixnu` is not mounted anywhere.
3.4 **Gate.** `adb reboot system`. Android must boot to the setup wizard before you continue. If not, undo (section 4) and stop.

### Phase 4: write the root image into `unixnu`
Chunked writes, so the phone verifies each chunk in RAM before it touches flash. Back in OrangeFox with `/data` unmounted:
4.1 **[R]** `readlink -f /dev/block/by-name/unixnu` is a real `sdaNN`; `blockdev --getsize64` equals the plan; `cat /sys/class/block/<node>/start` equals the plan's LBA times 8.
4.2 **[H]** Split `userdata-root.img` into 256 MiB chunks on the host and write a `chunks.sha256`. I'll give you the exact commands.
4.3 For each chunk: **[R]** `adb push` to recovery `/tmp`; **[R]** `sha256sum` on the phone equals the host hash; only then **[W: unixnu only]** `dd if=/tmp/chunk of=/dev/block/by-name/unixnu bs=1048576 seek=<N*256> conv=notrunc,fsync`; delete the chunk. Stop on any mismatch.
4.4 **[W: unixnu only]** Zero the last 33 MiB (log window plus guard), since the old userdata bytes may still be there and would confuse the log reader.
4.5 **[R]** Verify on the phone with no transfer: for each 256 MiB range, `dd ... | sha256sum` equals `chunks.sha256`. Then compare the first 4096 bytes with the manifest and its embedded SHA-256.

### Phase 5: boot V60 (blocked on Phase 0.2)
5.1 **[R]** You run `fastboot boot <V60 image>` (RAM only). Nothing flashed. The V60 image enables `native-ufs-root=1`, so it reads `unixnu`.
5.2 If the image enables the log (`sheng-log=1`), it writes only the last 32 MiB of `unixnu`, which is allowed. Pull it with `scripts/log/pull-log.py`; that script expects LineageOS Recovery and needs the same OrangeFox allowance as `partition.py`.

### Phase 6: back to Android
6.1 `adb reboot system` (or the undo steps in section 4 at any time).

## 6. Risks I could not rule out
- I don't know why your last attempt reset the phone. Skipping the shrink removes the most likely cause, not a proven one.
- The GPT change has been done by upstream on their unit, but never on yours.
- An unusual ABL could object to a changed partition table; `xbl/uefi/abl` are untouched.
- Android's encryption state after Format Data (section 4). The gate at 3.4 exists for this.
- `adb push` throughput and `/tmp` size in OrangeFox: 256 MiB chunks should fit; I haven't measured your `/tmp`.

## 7. Open questions for you
1. V60 inputs: can you get them from upstream, and which route (section 3.2)?
2. `unixnu` size: 32 GiB, or another value?
3. May I write the `--wipe` mode and the host-only layout-diff script for your review?
4. OrangeFox *Format Data* (recommended) or a manual `mkfs.f2fs`?
5. Does re-writing the identical bytes of other partitions' GPT entries break your "never touch" rule?
