# DRAFT: writing the unixnu root image (owner runs every command; nothing here has been run)

Status: **draft for review, 2026-11-18.** No partitioning has happened. This applies only after the wipe-split (`Amethyst-UniXNU-Partitioner`, branch
`wipe-mode-review`, `docs/WIPE-MODE.md`) has been reviewed, run by you, verified, Data formatted and Android booted once (the gate in HANDOFF 7.2).

## Facts this procedure relies on

| | |
|---|---|
| Image | `~/unixnu/artifacts/unixnu-root/userdata-root.img` (hard link of `UniXNU/out/.../userdata/userdata-root.img`) |
| Size | 9,382,658,048 B = 8,948 MiB = 34 x 256 MiB + 244 MiB |
| SHA-256 | `fd43ee7035ce185ce4215ac93fdc006fd784a54b3b7442e21457c226cbe03093` |
| Layout | 1 MiB `SHNGROOT` manifest (sha256 of its 4096 bytes `bc908a6c…`), `OS` window at 0x100000 (6,077,580,800 B), `SystemOS` window at 0x16a600000 (3,303,014,400 B) |
| Chunks | 35 files of 256 MiB (the last 244 MiB), hashes in `chunks.sha256` (`chunk.000` … `chunk.034`) |
| Target | partition `unixnu`, expected node `sda34`, LBA 53,608,192..61,996,799 (4096-byte sectors), 34,359,738,368 B; `/sys/class/block/sda34/start` = 428,865,536 (512-byte units) |
| Log window | the last 32 MiB of the partition (LBA 61,988,608..61,996,799), byte offset 34,326,183,936 inside `unixnu`; zeroing 33 MiB covers it plus a 1 MiB guard |

All sizes are whole MiB, so every `dd` below uses `bs=1M` and the offsets are `chunk_number x 256` MiB.

## 0. Preconditions (stop if any is false)

On the PC: `cd ~/unixnu/artifacts/unixnu-root && sha256sum -c image.sha256 && split -b 268435456 -d -a 3 userdata-root.img chunk. && sha256sum -c chunks.sha256`
(the split files go next to the image; delete them afterwards). 9.4 GB of free disk is needed.

On the phone (OrangeFox, `adb shell`): `/data` never mounted or decrypted; `grep -E 'sda3[34]|dm-' /proc/mounts` prints nothing; exactly one adb device;
`ls -l /dev/block/by-name/unixnu` exists. Then:

```sh
adb shell 'readlink -f /dev/block/by-name/unixnu'                 # must be /dev/block/sda34 (a real partition node, not a dm- node)
adb shell 'blockdev --getsize64 /dev/block/by-name/unixnu'        # must print 34359738368
adb shell 'cat /sys/class/block/sda34/start'                      # must print 428865536
adb shell 'sha256sum /dev/null && df -m /tmp'                     # tool exists; /tmp must have more than 300 MiB free (else use 128 MiB chunks, see 5)
```

Any other answer: stop and report it; do not write.

## 1. Per-chunk push, check and write (repeat for N = 0 … 34; stop on the first problem)

```sh
N=000                                        # chunk.000 ... chunk.034 ; SEEK = N x 256 (decimal, e.g. 007 -> 1792)
SEEK=0
adb push chunk.$N /tmp/chunk.$N
adb shell "sha256sum /tmp/chunk.$N"         # must equal the line for chunk.$N in chunks.sha256 -- if not: delete /tmp/chunk.$N, repush, do NOT write
adb shell "dd if=/tmp/chunk.$N of=/dev/block/by-name/unixnu bs=1M seek=$SEEK conv=notrunc,fsync && sync && rm /tmp/chunk.$N"
```

`conv=notrunc` is mandatory (the target is a block device; it also keeps `dd` from ever shortening anything). Never run two `dd` writers at once.
Never target `/dev/block/by-name/userdata`, `/dev/block/sda`, `sda33` or a `dm-` node. Before the first write, re-read the target line of every `dd` command you are about to paste.

## 2. Zero the log window and guard (the last 33 MiB of the partition)

```sh
adb shell 'dd if=/dev/zero of=/dev/block/by-name/unixnu bs=1M seek=32735 count=33 conv=notrunc,fsync && sync'
```
(`32735 = 32768 - 33`.) The last 32 MiB of `unixnu` is the log window (kept at zero; `sheng-log=0` never writes it in the read-only kernel); the extra MiB below is a guard.
The region beyond the 8,948 MiB image and below the tail still holds whatever the partition contained before; ShengUfs reads only the manifest and its two windows.

## 3. Read back without any transfer (device-side hashes, compared on the PC)

```sh
for N in 000 ... 034; do   # SEEK = N x 256; the last chunk reads only 244 MiB
  adb shell "dd if=/dev/block/by-name/unixnu bs=1M skip=$SEEK count=256 2>/dev/null | sha256sum"   # chunk.034: count=244
done
```
Each hash must equal `chunks.sha256` for that chunk. Then the manifest block and the tail:

```sh
adb shell 'dd if=/dev/block/by-name/unixnu bs=4096 count=1 2>/dev/null | sha256sum'          # must be bc908a6cf66491055077798550660f40128bfe6dce2fdc0db56e6af96511208d
adb shell 'dd if=/dev/block/by-name/unixnu bs=1M skip=32735 count=33 2>/dev/null | sha256sum'   # must equal sha256 of 33 MiB of zeros:
head -c 34603008 /dev/zero | sha256sum                                                          # (on the PC)
```
Also `adb shell 'dd if=/dev/block/by-name/unixnu bs=1M skip=8948 count=1 2>/dev/null | od -An -tx1 | head -2'` is allowed for a look at the first byte after the image (no requirement).

Result: all 35 chunk hashes, the manifest hash and the zeroed tail match -> the partition holds exactly the reviewed image. Reboot recovery once and repeat step 3's first and last chunk as a sanity check.

## 4. If something fails (what each case means)

| Symptom | Action |
|---|---|
| `sha256sum` of a pushed chunk differs | transfer problem; nothing was written for that chunk; repush; if it repeats, switch cable/port, then 128 MiB chunks |
| `dd` error mid-chunk | stop; the chunk is partly written but the image is incomplete anyway; read the error (ENOSPC means the node is wrong: STOP and tell me), rewrite the same chunk |
| read-back hash differs for chunk K | rewrite chunk K (steps 1 for K only), read back again; if it differs twice the flash is suspect: do not boot, tell me |
| any preflight value differs | stop; do not write; send me the exact output |
| phone reboots during writing | the partition is a partial image (never booted from); restart at step 0 (the writes are idempotent) |

Nothing in this procedure touches `userdata`, the GPT, `metadata` or any Android partition. The undo path for the partition layout itself is the wipe-split `wipe-restore` from the PC copy of the plan bundle (`docs/WIPE-MODE.md`).

## 5. 128 MiB chunks (only if `/tmp` is too small)

`split -b 134217728 -d -a 3 …`, `SEEK = N x 128`, the hashes must be recomputed on the PC for the new chunking (`sha256sum chunk.* > chunks128.sha256`; the image hash is unchanged) and
step 3 reads 128 MiB per hash. The last chunk is 116 MiB (9,382,658,048 - 69 x 134,217,728 = 121,634,816 B).
