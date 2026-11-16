#!/bin/bash
# RAM-only diagnostic image diag7: static "hardware report" stub (init-report.c) as /sbin/launchd on an N4KROOT mockfs root (rd=md0).
# diag7 = diag5 plus sheng-smp=1 armcpu-spi-ipi=1 armcpu-self-ipi=1 (added to board.toml for the build only; restored on exit).
# Needs the amethyst-armcpu-smp-sysctl.patch kernel (hw.armcpu_smp). Prints hw cpu counts, perflevel0/1 active/max and per-CPU CPU_ON rows every 5 s for 120 s, then reboot(0). Build only; never flashes.
# Usage: UNIXNU_UNIQUE_CHIP_ID=<hex> UEFI=../uefi-amethyst diag/ramroot/build-diag7.sh   (run from the device repo)
# Needs ./board.toml as committed here: packed_data_ramdisk=false, no root_match_volume_uuid, no APFS args, rd=md0.
# Build only. Never flashes anything. Writes boot-diag7.img next to the repo.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); DEV=$(cd "$HERE/../.." && pwd); UNIXNU=${UNIXNU:-$DEV/../UniXNU}
A=$UNIXNU/out/amethyst/ipados-17.7.11-21H461/amethyst
export PATH=$HERE/bin:$PATH XNU_TOOLCHAIN_BIN=/opt/unixnu-linux/CommandLineTools/usr/bin UNIXNU_SDKROOT=$A/tree/.cache/fakeroot
W=$(mktemp -d); T=$XNU_TOOLCHAIN_BIN
cp "$DEV/board.toml" "$W/board.toml.orig"; trap 'cp "$W/board.toml.orig" "$DEV/board.toml"' EXIT
python3 - "$DEV/board.toml" <<'PY'
import sys
p = sys.argv[1]; t = open(p).read()
assert '  "sheng-log=0",\n' in t and 'sheng-smp' not in t
open(p, 'w').write(t.replace('  "sheng-log=0",\n', '  "sheng-log=0",\n  "sheng-smp=1",\n  "armcpu-spi-ipi=1",\n  "armcpu-self-ipi=1",\n', 1))
PY
xcrun clang -target arm64-apple-ios17.0 -isysroot "$UNIXNU_SDKROOT" -O2 -mgeneral-regs-only -ffreestanding -fno-builtin -fno-stack-protector -nostdlib -Wall -Wextra -Werror -c "$HERE/init-report.c" -o "$W/stub.o"
xcrun ld -arch arm64 -static -e _start -platform_version ios 17.0 17.0 "$W/stub.o" -o "$W/static.macho" 2>/dev/null
xcrun vtool -set-build-version ios 17.0 17.0 -replace -output "$W/launchd.macho" "$W/static.macho"
codesign --force --sign - --pagesize 4096 --identifier org.unixnu.init-report5 "$W/launchd.macho"
codesign --verify --strict "$W/launchd.macho"
python3 - "$W" <<'PY'
import struct, sys, uuid, subprocess
w = sys.argv[1]
own = open(f'{w}/launchd.macho', 'rb').read()
out = subprocess.run(['codesign', '--display', '--verbose=4', f'{w}/launchd.macho'], capture_output=True, text=True).stderr
cd = bytes.fromhex([l.split('=')[1] for l in out.splitlines() if l.startswith('CDHash=')][0])
ident = uuid.uuid5(uuid.NAMESPACE_URL, 'org.unixnu.init-report5:' + cd.hex())
open(f'{w}/trustcache.bundle', 'wb').write(struct.pack('<2I', 1, 8) + struct.pack('<I16sI', 2, ident.bytes, 1) + cd + bytes([2, 0, 0, 0]))
probe = b''.join(bytes([0x50 + i]) * 4096 for i in range(4))
toff = (4096 + len(own) + 4095) & ~4095
img = bytearray((toff + len(probe) + 4095) & ~4095)
struct.pack_into('<8sII4Q', img, 0, b'N4KROOT\0', 1, 2, 4096, len(own), toff, len(probe))
img[4096:4096 + len(own)] = own; img[toff:toff + len(probe)] = probe
open(f'{w}/root.img', 'wb').write(img)
PY
cd "$UNIXNU"
./unixnu payload -D "$DEV" --unique-chip-id "${UNIXNU_UNIQUE_CHIP_ID:?}" --data-ramdisk "$W/root.img" --owner-trust-cache "$W/trustcache.bundle"
./unixnu bootimg -D "$DEV" --uefi "${UEFI:-$DEV/../uefi-amethyst}" --dtb "$DEV/live.dtb"
cp "$A/boot/boot.img" "$DEV/../boot-diag7.img"; sha256sum "$DEV/../boot-diag7.img"
