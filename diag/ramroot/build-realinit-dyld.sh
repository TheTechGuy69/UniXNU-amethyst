#!/bin/bash
# RAM-only diagnostic: the unchanged iPadOS 17.7.11 (21H461) /sbin/launchd and /usr/lib/dyld on an N4KROOT mockfs root (rd=md0),
# with the IPSW's original static trust cache. Build only; never flashes.
# Result on amethyst (2026-11-16): libignition ran in launchd, then dyld "Library not loaded: /usr/lib/libSystem.B.dylib
# (no such file, no dyld cache)", pid 1 exited, namespace 6 subcode 0x1. Needs the dyld shared cache next.
# Inputs: OS_DMG  = 044-76040-038.dmg (sha256 3f99b859...); TRUSTCACHE_IM4P = Firmware/044-76040-038.dmg.trustcache from the IPSW
#   (fetch single IPSW entries with diag/ramroot/ipsw-get.py URL ENTRY OUT; the OS dmg is a stored entry).
# Needs 7z (7zip) and UNIXNU_UNIQUE_CHIP_ID. Run from the device repo with board.toml as committed on this branch.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); DEV=$(cd "$HERE/../.." && pwd); UNIXNU=${UNIXNU:-$DEV/../UniXNU}
A=$UNIXNU/out/amethyst/ipados-17.7.11-21H461/amethyst
W=$(mktemp -d); V=$UNIXNU/.cache/firmware/target-volumes
[ "$(sha256sum "${OS_DMG:?}" | cut -d' ' -f1)" = 3f99b859c9728379110b66657c7b15285bcb1925ad8b5726542e2cdcf8b1028d ] || { echo "unexpected OS dmg"; exit 1; }
mkdir -p "$V/os-mount" && (cd "$V/os-mount" && 7z x -y "$OS_DMG" sbin/launchd usr/lib/dyld >/dev/null)
: "${TRUSTCACHE_IM4P:?}"
python3 - "$TRUSTCACHE_IM4P" "$V/static-trustcache.bin" "$UNIXNU/scripts/bundle-ipsw-trust.py" <<'PY'
import sys
im4p, out, script = sys.argv[1:4]
sys.argv = ['x']
exec(open(script).read().split('out, inputs = sys.argv')[0])
data, count = module(im4p)
open(out, 'wb').write(data); print('trust module', count, 'entries')
PY
export XNU_TOOLCHAIN_BIN=/opt/unixnu-linux/CommandLineTools/usr/bin UNIXNU_SDKROOT=$A/tree/.cache/fakeroot
(cd "$UNIXNU" && python3 scripts/build-target-dyld-fixture.py --output "$W/fixture")
cd "$UNIXNU"
./unixnu payload -D "$DEV" --unique-chip-id "${UNIXNU_UNIQUE_CHIP_ID:?}" --data-ramdisk "$W/fixture/root.img" --trust-cache "$W/fixture/original-static-trust.bundle"
./unixnu bootimg -D "$DEV" --uefi "${UEFI:-$DEV/../uefi-amethyst}" --dtb "$DEV/live.dtb"
cp "$A/boot/boot.img" "$DEV/../boot-realinit-dyld.img"; sha256sum "$DEV/../boot-realinit-dyld.img"
