#!/bin/bash
# Touch host tests (touch stage 0): compile and run every check-goodix-*/check-touch-*/check-input-map C test and the two Python
# checks on the host. No MMIO, no device: each test uses a synthetic transport/MMIO model.
# Extra settings three tests need (recorded 2026-11-19):
#  - every C test: -I UniXNU/drivers/QcomGeniSpi (AmethystTouchLoopback.h and check-goodix-geni.c include GeniSpi.h);
#  - check-goodix-geni: link GoodixBerlinGeni.c only (the test defines its own geni_spi_transfer; GeniSpi.c would duplicate it);
#  - check-touch-integration: link GeniSpi.c and AmethystTouchLoopback.c;
#  - check-touch-loopback: link AmethystTouchLoopback.c.
# Usage: scripts/log/check-touch-host.sh [out-dir]   (default: a fresh directory under ${TMPDIR:-/tmp})
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
GENI=$(cd "$HERE/../../../UniXNU/drivers/QcomGeniSpi" && pwd)
OUT=${1:-$(mktemp -d "${TMPDIR:-/tmp}/touch-host.XXXXXX")}
mkdir -p "$OUT"
CC=${CC:-cc}
CFLAGS=(-std=c11 -O1 -Wall -I "$HERE" -I "$GENI")
declare -A EXTRA=(
  [check-goodix-geni]="$HERE/GoodixBerlinGeni.c"
  [check-touch-integration]="$GENI/GeniSpi.c $HERE/AmethystTouchLoopback.c"
  [check-touch-loopback]="$HERE/AmethystTouchLoopback.c"
)
pass=0; fail=0
cd "$HERE"
for src in check-goodix-*.c check-touch-*.c check-input-map.c; do
  n=${src%.c}
  # shellcheck disable=SC2086
  if ! "$CC" "${CFLAGS[@]}" -o "$OUT/$n" "$src" ${EXTRA[$n]:-} >"$OUT/$n.cc.log" 2>&1; then
    echo "FAIL compile $n (see $OUT/$n.cc.log)"; fail=$((fail+1)); continue
  fi
  if (cd "$OUT" && timeout 60 "./$n" >"$n.out" 2>&1); then echo "PASS $n"; pass=$((pass+1))
  else echo "FAIL $n rc=$? (see $OUT/$n.out)"; fail=$((fail+1)); fi
done
for py in check-touch-goodix.py check-touch-snapshot.py; do
  if timeout 120 python3 -I "$py" >"$OUT/$py.out" 2>&1; then echo "PASS $py"; pass=$((pass+1))
  else echo "FAIL $py (see $OUT/$py.out)"; fail=$((fail+1)); fi
done
echo "touch host tests: $pass pass, $fail fail ($OUT)"
[ "$fail" -eq 0 ]
