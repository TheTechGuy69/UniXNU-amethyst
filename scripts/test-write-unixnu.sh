#!/usr/bin/env bash
# Host test of write-unixnu.sh against a MOCK adb and a sparse-file "phone". No real device, no real adb is ever invoked.
# The mock runs the device-side command lines in bash after rewriting /dev/block, /sys, /proc and /tmp paths into a fixture directory.
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
F=$(mktemp -d "${TMPDIR:-$HOME/unixnu}/wtest.XXXXXX"); trap 'rm -rf "$F"' EXIT
mkdir -p "$F/dev/block/by-name" "$F/sys/class/block/sda34" "$F/proc" "$F/tmp" "$F/bin"
PASS=0; FAIL=0
ok() { PASS=$((PASS + 1)); echo "ok $PASS - $1"; }
bad() { FAIL=$((FAIL + 1)); echo "not ok - $1"; }
MIB=1048576
head -c $((40 * MIB)) /dev/urandom > "$F/img"                       # 40 MiB "image": chunks of 16 MiB -> 16,16,8
PART=$((128 * MIB))
export IMG="$F/img" IMG_BYTES=$((40 * MIB)) IMG_SHA=$(sha256sum "$F/img" | cut -d' ' -f1) CHUNK_MIB=16 PART_BYTES=$PART PART_START512=12345
export MANIFEST_SHA=$(head -c 4096 "$F/img" | sha256sum | cut -d' ' -f1) SUMS=/nonexistent PROGRESS="$F/progress" TMPDIR_LOCAL="$F/chunks"
truncate -s $PART "$F/dev/block/sda34"; ln -s "$F/dev/block/sda34" "$F/dev/block/by-name/unixnu"
head -c $((8 * MIB)) /dev/urandom > "$F/dev/block/sda33"; S33=$(sha256sum "$F/dev/block/sda33" | cut -d' ' -f1)
head -c 1 /dev/zero | tr '\0' 'x' > /dev/null; printf '12345\n' > "$F/sys/class/block/sda34/start"; : > "$F/proc/mounts"
# --- mock adb
cat > "$F/bin/adb" <<'MOCK'
#!/usr/bin/env bash
F=__F__
case "$1" in
  get-state) echo "${MOCK_STATE:-recovery}";;
  devices) printf 'List of devices attached\nMOCK\trecovery\n';;
  push) cp "$2" "$F/tmp/$(basename "$3")"; [ -n "${MOCK_CORRUPT_PUSH:-}" ] && printf '\xff' | dd of="$F/tmp/$(basename "$3")" bs=1 seek=7 conv=notrunc status=none; echo pushed;;
  shell) cmd=$2
    cmd=${cmd//\/dev\/block\//$F/dev/block/}; cmd=${cmd//\/sys\/class\/block\//$F/sys/class/block/}
    cmd=${cmd//\/proc\/mounts/$F/proc/mounts}; cmd=${cmd//\/proc\/sys\/vm\/drop_caches/$F/dropcaches}; cmd=${cmd//\/tmp\//$F/tmp/}
    out=$(bash -c 'id() { echo 0; }; blockdev() { [ "$1" = --getsize64 ] && stat -L -c %s "$2"; return 0; }; '"$cmd" 2>&1); rc=$?
    if [ -n "${MOCK_CORRUPT_WRITE:-}" ] && echo "$cmd" | grep -q WRITE_OK; then printf '\xee' | dd of="$F/dev/block/sda34" bs=1 seek=$((MOCK_CORRUPT_WRITE)) conv=notrunc status=none; fi
    printf '%s\n' "$out"; exit $rc;;
  *) echo "mock adb: unsupported $*" >&2; exit 1;;
esac
MOCK
sed -i "s|__F__|$F|" "$F/bin/adb"; chmod +x "$F/bin/adb"; export ADB="$F/bin/adb"
W="$HERE/write-unixnu.sh"
node_range_sha() { dd if="$F/dev/block/sda34" bs=$MIB skip=$1 count=$2 status=none | sha256sum | cut -d' ' -f1; }
img_range_sha() { dd if="$F/img" bs=$MIB skip=$1 count=$2 status=none | sha256sum | cut -d' ' -f1; }

"$W" plan >/dev/null && ok "plan prints without adb"
"$W" preflight >"$F/o" 2>&1 && ok "preflight passes on the fixture" || { bad "preflight"; tail -5 "$F/o"; }
"$W" write 0 1 >"$F/o" 2>&1 && bad "write without --yes must refuse" || ok "write without --yes refuses"
"$W" write 0 1 --yes >"$F/o" 2>&1 && ok "write 0..1 succeeds" || { bad "write 0..1"; tail -8 "$F/o"; }
[ "$(node_range_sha 0 32)" = "$(img_range_sha 0 32)" ] && ok "partition holds chunks 0 and 1 exactly" || bad "partition content chunks 0-1"
[ "$(node_range_sha 40 1)" = "$(head -c $MIB /dev/zero | sha256sum | cut -d' ' -f1)" ] && ok "nothing written beyond the image yet" || bad "stray write beyond chunk 1"
"$W" write 0 2 --yes >"$F/o" 2>&1 && grep -q "skipping" "$F/o" && ok "verified chunks are skipped, chunk 2 (short, 8 MiB) written" || { bad "resume/skip"; tail -8 "$F/o"; }
[ "$(node_range_sha 0 40)" = "$(img_range_sha 0 40)" ] && ok "partition holds the whole 40 MiB image" || bad "whole image on partition"
"$W" zero-tail --yes >"$F/o" 2>&1 && ok "zero-tail succeeds" || { bad "zero-tail"; tail -5 "$F/o"; }
"$W" readback >"$F/o" 2>&1 && grep -q "READBACK ALL OK" "$F/o" && ok "readback: all chunks, manifest, tail and whole image verified" || { bad "readback"; tail -8 "$F/o"; }
[ "$(sha256sum "$F/dev/block/sda33" | cut -d' ' -f1)" = "$S33" ] && ok "sda33 fixture untouched" || bad "sda33 CHANGED"
# --- refusal cases: nothing may be written
BEFORE=$(sha256sum "$F/dev/block/sda34" | cut -d' ' -f1); rm -f "$F/progress"
echo "$F/dev/block/sda34 /mnt x rw 0 0" > "$F/proc/mounts"; truncate -s 0 "$F/dev/block/sda34"; truncate -s $PART "$F/dev/block/sda34"; BEFORE=$(sha256sum "$F/dev/block/sda34" | cut -d" " -f1)
"$W" write 0 0 --yes >"$F/o" 2>&1 && bad "mounted target must refuse" || { grep -q "guard failed" "$F/o" && ok "refuses when sda34 is mounted"; }
: > "$F/proc/mounts"; printf '999\n' > "$F/sys/class/block/sda34/start"
"$W" write 0 0 --yes >"$F/o" 2>&1 && bad "wrong start must refuse" || ok "refuses when the partition start differs"
printf '12345\n' > "$F/sys/class/block/sda34/start"; rm "$F/dev/block/by-name/unixnu"; ln -s "$F/dev/block/sda33" "$F/dev/block/by-name/unixnu"
"$W" write 0 0 --yes >"$F/o" 2>&1 && bad "by-name -> sda33 must refuse" || ok "refuses when by-name/unixnu points at sda33"
rm "$F/dev/block/by-name/unixnu"; ln -s "$F/dev/block/sda34" "$F/dev/block/by-name/unixnu"
export MOCK_STATE=device; "$W" write 0 0 --yes >"$F/o" 2>&1 && bad "Android state must refuse" || ok "refuses when adb is not in recovery"; unset MOCK_STATE
[ "$(sha256sum "$F/dev/block/sda34" | cut -d' ' -f1)" = "$BEFORE" ] && [ "$(sha256sum "$F/dev/block/sda33" | cut -d' ' -f1)" = "$S33" ] && ok "refusals wrote nothing (sda34 and sda33 unchanged)" || bad "refusal wrote something"
# --- corrupt push: stops before writing
truncate -s 0 "$F/dev/block/sda34"; truncate -s $PART "$F/dev/block/sda34"; rm -f "$F/progress"
export MOCK_CORRUPT_PUSH=1; "$W" write 0 0 --yes >"$F/o" 2>&1 && bad "corrupt push must stop" || { grep -q "NOTHING was written" "$F/o" && ok "a corrupted push is caught on the phone side before any write"; }; unset MOCK_CORRUPT_PUSH
[ "$(node_range_sha 0 16)" = "$(head -c $((16 * MIB)) /dev/zero | sha256sum | cut -d' ' -f1)" ] && ok "partition still blank after the corrupted push" || bad "write happened after a corrupt push"
# --- corrupt write: the read-back catches it
export MOCK_CORRUPT_WRITE=3000; "$W" write 0 0 --yes >"$F/o" 2>&1 && bad "silent write corruption must be caught" || { grep -q "READ-BACK MISMATCH" "$F/o" && ok "a corrupted write is caught by the cache-dropped read-back"; }; unset MOCK_CORRUPT_WRITE
grep -q "READBACK-MISMATCH" "$F/progress" && ok "the mismatch is logged, chunk not marked verified" || bad "progress log"
echo; echo "TESTS: $PASS passed, $FAIL failed"; [ "$FAIL" = 0 ]
