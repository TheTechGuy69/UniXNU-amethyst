#!/bin/bash
# Route A first root test (T1) image: root from `unixnu` through VerifiedRoot, read-only. BUILD ONLY: never flashes, never touches the phone.
# Needs, built beforehand: ~/unixnu/UniXNU/build/owner-root/libOwnerRoot.a (make-owner-root-archive.py), the original trust bundle
# (scripts/linux/build-original-trust-bundle.py) and the unixnu root image (`unixnu build userdata`).
# What it does, each step reversible: backs up out/.../.config and board.toml to ~/unixnu/backups/pre-routea/, applies configs/ownerroot.overlay to the
# .config, edits board.toml in memory of this run (boot args, payload size, ADT root match), builds the kernel, payload and boot image, then restores
# board.toml and (unless KEEP_CONFIG=1) the T0 .config. Writes ~/unixnu/boot-ownerroot.img.
# PAYLOAD_MIB (default 160) is the FAT payload volume size. The decompressed boot image is shim + firmware + payload = 3,145,920 B + PAYLOAD_MIB MiB and
# must stay well under the 256 MiB Kernel region of the memory map (0xA8000000, 0x10000000; the vendor loader unpacks the kernel image there): 160 MiB is
# the size of upstream's hardware-proven payload; 256 MiB (259 MiB decompressed) did NOT boot on this phone (fastboot stayed in fastboot).
# SKIP_KERNEL=1 reuses the kernel already in out/.../kernel/ (no .config change, no kernel build) and only rebuilds payload and boot image.
# FD=<file> packs that firmware volume instead of the one under --uefi (G3a: the GMU_Pool FD). DATA_RAMDISK=<packed seed> adds --data-ramdisk (board.toml packed_data_ramdisk selects the packed ADT entry); OUT_IMG=<path> names the output (never overwritten).
# Usage: UNIXNU_UNIQUE_CHIP_ID=<hex> UEFI=../uefi-amethyst scripts/build-routea.sh
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); DEV=$(cd "$HERE/.." && pwd); UNIXNU=${UNIXNU:-$DEV/../UniXNU}
A=$UNIXNU/out/amethyst/ipados-17.7.11-21H461/amethyst
B=$HOME/unixnu/backups/pre-routea
for f in "$UNIXNU/build/owner-root/libOwnerRoot.a" "$UNIXNU/build/original-static-system-trust/original-static-system.bundle" "$A/userdata/userdata-root.img"; do
  [ -f "$f" ] || { echo "missing $f" >&2; exit 1; }
done
mkdir -p "$B"; [ -f "$B/.config" ] || cp "$A/.config" "$B/.config"; [ -f "$B/board.toml" ] || cp "$DEV/board.toml" "$B/board.toml"
cp "$DEV/board.toml" "$B/board.toml.run"
PAYLOAD_MIB=${PAYLOAD_MIB:-160}
restore() { cp "$B/board.toml.run" "$DEV/board.toml"; [ "${KEEP_CONFIG:-0}" = 1 ] || [ "${SKIP_KERNEL:-0}" = 1 ] || cp "$B/.config" "$A/.config"; }
trap restore EXIT
# Disk guard (2026-12-11): refuse under 1 GiB free, warn under 5 GiB; a watchdog stops this build's process tree (SIGTERM first, so the
# restore above still runs) if free space falls under 1 GiB. Logs written so far are kept.
python3 -I "$HERE/log/diskguard.py" --preflight "build-routea ${OUT_IMG:-}" || exit $?
python3 -I "$HERE/log/diskguard.py" --watch $$ --name "build-routea ${OUT_IMG:-}" &
[ "${SKIP_KERNEL:-0}" = 1 ] || python3 - "$A/.config" "$HOME" "$DEV/configs/ownerroot.overlay" ${EXTRA_OVERLAYS:-} <<'PY'
import re, sys
cfg, home = sys.argv[1:3]
lines = open(cfg).read().splitlines()
for want in ''.join(open(o).read() + '\n' for o in sys.argv[3:]).replace('@HOME@', home).splitlines():
    if not want.strip() or want.startswith('#'): continue
    key = want.split('=', 1)[0]
    lines = [l for l in lines if not re.match(rf'^(# )?{key}( is not set|=)', l)]
    lines.append(want)
open(cfg, 'w').write('\n'.join(lines) + '\n')
PY
python3 - "$DEV/board.toml" "$PAYLOAD_MIB" "${SHENG_LOG:-0}" "${SHENG_AKS:-0}" "${EXTRA_KERNEL_ARGS:-}" <<'PY'
import sys
p = sys.argv[1]; mib = sys.argv[2]; log, aks = sys.argv[3:5]; extra = sys.argv[5].split(); t = open(p).read()
args_old = ('  "native-ufs-root=0",\n  "native-ufs-allow-unverified=1",\n  "sheng-data-persist=0",\n  "sheng-log=0",\n  "rd=md0",\n')
assert args_old in t
args_new = ('  "native-ufs-root=1",\n  "sheng-data-persist=0",\n  "sheng-log=0",\n  "offline-apfs-load=1",\n  "offline-owner-root-audit=1",\n')
if aks == '1':  # M4: AppleKeyStore stand-in answers libaks/MobileKeyBag queries (HANDOFF M4); inserted after sheng-pmgr
    assert t.count('  "sheng-pmgr=2",\n') == 1
    t = t.replace('  "sheng-pmgr=2",\n', '  "sheng-pmgr=2",\n  "sheng-aks=1",\n')
args_new = args_new.replace('sheng-log=0', f'sheng-log={log}')  # SHENG_LOG=1 turns the bounded UFS boot log on (needs the log objects and UFS_READ_ONLY=n)
for arg in extra:  # EXTRA_KERNEL_ARGS="a=1 b=2" (log3: msgbuf=1048576 sheng-crash-export=10)
    assert all(c.isalnum() or c in '=-_.' for c in arg) and f'"{arg.split("=")[0]}=' not in t, f'bad or duplicate boot arg {arg}'
extra_lines = ''.join(f'  "{arg}",\n' for arg in extra)  # placed right after sheng-log, in the order given
args_new = args_new.replace(f'  "sheng-log={log}",\n', f'  "sheng-log={log}",\n' + extra_lines)
t = t.replace(args_old, args_new)
assert 'size_mib = 80\n' in t
t = t.replace('size_mib = 80\n', f'size_mib = {mib}\n')
import re  # D1a: the owned memory size is a board choice (4.75 GiB through D0, 8 GiB from D1a), so anchor on the line, not its value
anchors = re.findall(r'^owned_memory_size = "0x[0-9a-fA-F]+"\n', t, re.M)
assert len(anchors) == 1
t = t.replace(anchors[0], anchors[0] + 'root_match_volume_uuid = "04769D26-2CA0-4825-B443-E2E5F88300F2"\n')
open(p, 'w').write(t)
PY
cd "$UNIXNU"
if [ "${SKIP_KERNEL:-0}" = 1 ]; then echo "reusing $A/kernel/kernel.macho $(sha256sum "$A/kernel/kernel.macho" | cut -c1-16)"; else ./unixnu build kernel -D "$DEV" -j "${JOBS:-8}"; fi
DATA_ARGS=(); [ -z "${DATA_RAMDISK:-}" ] || DATA_ARGS=(--data-ramdisk "$DATA_RAMDISK")
# G7f-0: OWNER_TRUST=<bundle> replaces the original trust bundle (only after scripts/log/check-owner-trust.py passed for it); GPU_ADDON=<NGPUADD2 file>
# adds the add-on (Payloads/kernel.macho.gpuaddon + the ADT GpuAddon node; the kernel installs it only with sheng-gpu-addon=1). Both unset = as before.
ADDON_ARGS=(); [ -z "${GPU_ADDON:-}" ] || ADDON_ARGS=(--gpu-addon "$GPU_ADDON")
./unixnu payload -D "$DEV" "${DATA_ARGS[@]}" "${ADDON_ARGS[@]}" --unique-chip-id "${UNIXNU_UNIQUE_CHIP_ID:?}" --owner-trust-cache "${OWNER_TRUST:-$UNIXNU/build/original-static-system-trust/original-static-system.bundle}"
./unixnu bootimg -D "$DEV" --uefi "${UEFI:-$DEV/../uefi-amethyst}" ${FD:+--fd "$FD"} --dtb "$DEV/live.dtb"
OUT_IMG=${OUT_IMG:-$HOME/unixnu/boot-ownerroot.img}; [ ! -e "$OUT_IMG" ] || { echo "refusing to overwrite $OUT_IMG" >&2; exit 1; }
[ "${SKIP_KERNEL:-0}" = 1 ] || cp "$A/.config" "${OUT_IMG%.img}.config"
cp "$A/boot/boot.img" "$OUT_IMG"; sha256sum "$OUT_IMG"
