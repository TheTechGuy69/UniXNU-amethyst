#!/usr/bin/env bash
# write-unixnu.sh -- Stage 4: write the reviewed unixnu root image into the `unixnu` partition (/dev/block/sda34) from OrangeFox.
# RUN BY THE OWNER. Never run by the assistant.
#
# The ONLY device node this script ever passes to `of=` is /dev/block/sda34. It never names sda, sda33, userdata, dm-* or any other node
# as a target. Every write is one device-side shell command that FIRST re-checks, atomically with the write, that
#   uid 0; /dev/block/by-name/unixnu resolves to /dev/block/sda34; its size is 34359738368 B; /sys/class/block/sda34/start is 428865536;
#   sda34 is not mounted; /dev/block/sda33 is not the same node; the chunk lies entirely inside the partition.
# and refuses otherwise. After each chunk: device-side sha256 of the pushed file, write, then a cache-dropped read-back hash of exactly that range.
# Stops on the first problem (exit 1) and says what state the partition is in. Progress: ~/unixnu/stage4-progress.txt (chunks verified).
#
#   write-unixnu.sh plan                      print the batches, no adb
#   write-unixnu.sh preflight                 read-only checks (plus a dd syntax test on a /tmp file in RAM)
#   write-unixnu.sh write FIRST LAST --yes    chunks FIRST..LAST inclusive (0..34 for 256 MiB chunks); stops itself on any mismatch
#   write-unixnu.sh zero-tail --yes           zero the last 33 MiB (32 MiB log window + 1 MiB guard) and verify
#   write-unixnu.sh readback                  per-chunk hashes, manifest block, zero tail and the whole-image hash, all from the partition
#   write-unixnu.sh status                    which chunks are verified
set -uo pipefail

IMG=${IMG:-$HOME/unixnu/artifacts/unixnu-root/userdata-root.img}
SUMS=${SUMS:-$HOME/unixnu/artifacts/unixnu-root/chunks.sha256}
IMG_SHA=${IMG_SHA:-fd43ee7035ce185ce4215ac93fdc006fd784a54b3b7442e21457c226cbe03093}
IMG_BYTES=${IMG_BYTES:-9382658048}
MANIFEST_SHA=${MANIFEST_SHA:-bc908a6cf66491055077798550660f40128bfe6dce2fdc0db56e6af96511208d}
PART_BYTES=${PART_BYTES:-34359738368}
PART_START512=${PART_START512:-428865536}
NODE=/dev/block/sda34
BYNAME=/dev/block/by-name/unixnu
CHUNK_MIB=${CHUNK_MIB:-256}
TAIL_MIB=${TAIL_MIB:-33}
ADB=${ADB:-adb}
TMPDIR_LOCAL=${TMPDIR_LOCAL:-$HOME/unixnu/tmp-chunks}
PROGRESS=${PROGRESS:-$HOME/unixnu/stage4-progress.txt}
MIB=1048576
CHUNK_BYTES=$((CHUNK_MIB * MIB))
NCHUNKS=$(((IMG_BYTES + CHUNK_BYTES - 1) / CHUNK_BYTES))
PART_MIB=$((PART_BYTES / MIB))
TAIL_SEEK=$((PART_MIB - TAIL_MIB))
ZERO_SHA=${ZERO_SHA:-c28a8f34a7efbd4cffe424a21e4a6e4d5bfa8b5daccc381f9eb3c1dc5bac689c}   # sha256 of 33 MiB of zeros
[ "$TAIL_MIB" = 33 ] || ZERO_SHA=$(head -c $((TAIL_MIB * MIB)) /dev/zero | sha256sum | cut -d' ' -f1)

die() { echo "STOP: $*" >&2; exit 1; }
say() { printf '%s\n' "$*"; }
sh_dev() { "$ADB" shell "$1" 2>&1 | tr -d '\r'; }                 # one device-side command line; output on stdout

# The guard, run on the device in the same command line as every write and every read-back of the partition.
GUARD='[ "$(id -u)" = 0 ] && [ "$(readlink -f '$BYNAME')" = '$NODE' ] && [ "$(blockdev --getsize64 '$NODE')" = '$PART_BYTES' ] && [ "$(cat /sys/class/block/sda34/start)" = '$PART_START512' ] && ! grep -q "^'$NODE' " /proc/mounts && [ "$(readlink -f '$BYNAME')" != /dev/block/sda33 ]'

need_recovery() {
  local st; st=$("$ADB" get-state 2>&1 | tr -d '\r')
  [ "$st" = recovery ] || die "adb state is '$st'; this must run from OrangeFox (state 'recovery'), one device"
  [ "$("$ADB" devices | grep -c -E '\s(recovery|device)$')" = 1 ] || die "need exactly one adb device"
}

chunk_geometry() {   # N -> sets C_SEEK C_COUNT C_BYTES
  local n=$1 start=$(($1 * CHUNK_BYTES))
  [ "$n" -ge 0 ] && [ "$n" -lt "$NCHUNKS" ] || die "chunk $n out of range 0..$((NCHUNKS - 1))"
  C_BYTES=$((IMG_BYTES - start)); [ "$C_BYTES" -gt "$CHUNK_BYTES" ] && C_BYTES=$CHUNK_BYTES
  [ $((C_BYTES % MIB)) = 0 ] || die "chunk $n is not a whole number of MiB"
  C_SEEK=$((n * CHUNK_MIB)); C_COUNT=$((C_BYTES / MIB))
  [ $((C_SEEK + C_COUNT)) -le "$PART_MIB" ] || die "chunk $n would end outside the partition"
  [ $((C_SEEK + C_COUNT)) -le $((PART_MIB - TAIL_MIB)) ] || die "chunk $n would reach into the log window"
}
nn() { printf '%03d' "$1"; }

local_image_ok() {
  [ -f "$IMG" ] || die "image not found: $IMG"
  [ "$(stat -c %s "$IMG")" = "$IMG_BYTES" ] || die "image size differs from $IMG_BYTES"
  local marker="$IMG.verified-$IMG_SHA"
  if [ ! -f "$marker" ]; then
    say "checking the image hash once (about 30 s) ..."
    [ "$(sha256sum "$IMG" | cut -d' ' -f1)" = "$IMG_SHA" ] || die "image sha256 differs from the reviewed $IMG_SHA"
    : > "$marker"
  fi
}

expected_chunk_sha() {  # N -> sha256 of that range of the (verified) image; cross-checked against chunks.sha256 for 256 MiB chunks
  local n=$1 sha
  sha=$(dd if="$IMG" bs=$MIB skip=$((n * CHUNK_MIB)) count=$C_COUNT status=none | sha256sum | cut -d' ' -f1)
  if [ "$CHUNK_MIB" = 256 ] && [ -f "$SUMS" ]; then
    [ "$(sed -n "s/^\([0-9a-f]*\)  chunk\.$(nn "$n")\$/\1/p" "$SUMS")" = "$sha" ] || die "chunk $n hash differs from $SUMS"
  fi
  printf '%s' "$sha"
}

cmd_plan() {
  say "image $IMG ($IMG_BYTES B = $((IMG_BYTES / MIB)) MiB), sha256 $IMG_SHA"
  say "partition $NODE = $BYNAME, $PART_BYTES B ($PART_MIB MiB), start $PART_START512 (512 B units)"
  say "$NCHUNKS chunks of $CHUNK_MIB MiB (last one smaller); log window + guard: last $TAIL_MIB MiB = MiB $TAIL_SEEK..$((PART_MIB - 1))"
  local n; for n in $(seq 0 $((NCHUNKS - 1))); do chunk_geometry "$n"; say "  chunk $(nn "$n"): dd seek=${C_SEEK}M count=${C_COUNT}M   ($C_BYTES B)"; done
  say "suggested batches: write 0 6 --yes ; write 7 13 --yes ; write 14 20 --yes ; write 21 27 --yes ; write 28 $((NCHUNKS - 1)) --yes ; zero-tail --yes ; reboot recovery ; readback"
}

cmd_preflight() {
  need_recovery
  say "== device guard"
  out=$(sh_dev "$GUARD && echo GUARD_OK"); say "$out"; echo "$out" | grep -q GUARD_OK || die "device guard failed; do not write"
  say "== partition facts"
  sh_dev "readlink -f $BYNAME; blockdev --getsize64 $NODE; cat /sys/class/block/sda34/start; grep -E 'sda3[34]|dm-' /proc/mounts; echo mounts-listed"
  say "== tools and /tmp space (tmpfs = RAM)"
  sh_dev "for c in sha256sum dd blockdev readlink stat; do command -v \$c >/dev/null || echo MISSING \$c; done; df -m /tmp | tail -1"
  say "== dd syntax test on a /tmp file (RAM only)"
  out=$(sh_dev "dd if=/dev/zero of=/tmp/ddtest bs=1M count=2 conv=notrunc,fsync 2>&1 && dd if=/dev/zero of=/tmp/ddtest bs=1M count=1 seek=2 conv=notrunc,fsync 2>&1 && [ \$(stat -c %s /tmp/ddtest) = 3145728 ] && echo DD_SYNTAX_OK; rm -f /tmp/ddtest"); say "$out"
  echo "$out" | grep -q DD_SYNTAX_OK || die "dd on the phone does not accept bs=1M seek= conv=notrunc,fsync as expected"
  say "== local image"; local_image_ok; say "image hash OK"
  say "PREFLIGHT OK. Free /tmp must exceed $((CHUNK_MIB + 64)) MiB; if the df line above shows less, rerun with CHUNK_MIB=128."
}

record() { printf '%s chunk %s %s\n' "$(date -u +%FT%TZ)" "$1" "$2" >> "$PROGRESS"; }
done_chunk() { grep -q " chunk $1 verified" "$PROGRESS" 2>/dev/null; }

write_chunk() {
  local n=$1 name; name=$(nn "$n")
  chunk_geometry "$n"
  local want; want=$(expected_chunk_sha "$n")
  mkdir -p "$TMPDIR_LOCAL"; local f="$TMPDIR_LOCAL/chunk.$name"
  dd if="$IMG" of="$f" bs=$MIB skip=$((n * CHUNK_MIB)) count=$C_COUNT status=none || die "cannot extract chunk $name"
  [ "$(sha256sum "$f" | cut -d' ' -f1)" = "$want" ] || { rm -f "$f"; die "local chunk $name hash differs from the image range"; }
  say "[$name] push ($C_BYTES B) ..."
  "$ADB" push "$f" /tmp/chunk.$name >/dev/null 2>&1 || { rm -f "$f"; die "adb push failed for chunk $name (nothing written)"; }
  rm -f "$f"
  local got; got=$(sh_dev "sha256sum /tmp/chunk.$name | cut -d' ' -f1; stat -c %s /tmp/chunk.$name" | tr '\n' ' ')
  if [ "$got" != "$want $C_BYTES " ]; then
    sh_dev "rm -f /tmp/chunk.$name" >/dev/null
    die "phone-side hash/size of chunk $name differs ('$got' vs '$want $C_BYTES'); NOTHING was written; push it again"
  fi
  say "[$name] phone hash OK; writing ..."
  local out
  out=$(sh_dev "$GUARD && dd if=/tmp/chunk.$name of=$NODE bs=1M seek=$C_SEEK conv=notrunc,fsync 2>&1 && sync && echo WRITE_OK")
  if ! echo "$out" | grep -q WRITE_OK; then
    sh_dev "rm -f /tmp/chunk.$name" >/dev/null
    record "$(nn "$n")" "WRITE-FAILED"
    echo "$out" >&2
    die "write of chunk $name did not complete (guard refused or dd failed). The partition is a PARTIAL image (never booted from). Paste the output above. If the guard refused, nothing was written."
  fi
  sh_dev "rm -f /tmp/chunk.$name" >/dev/null
  say "[$name] written; reading back (caches dropped) ..."
  got=$(sh_dev "$GUARD && sync && echo 3 > /proc/sys/vm/drop_caches; blockdev --flushbufs $NODE; dd if=$NODE bs=1M skip=$C_SEEK count=$C_COUNT 2>/dev/null | sha256sum | cut -d' ' -f1" | tail -1)
  if [ "$got" != "$want" ]; then
    record "$(nn "$n")" "READBACK-MISMATCH"
    die "READ-BACK MISMATCH for chunk $name (got $got, want $want). Do not boot. Rewrite this chunk (write $n $n --yes); if it differs twice, stop and tell me."
  fi
  record "$(nn "$n")" "verified $want"
  say "[$name] VERIFIED"
}

cmd_write() {
  local first=$1 last=$2 yes=${3:-}
  [ "$yes" = --yes ] || die "refusing without --yes"
  case "$first$last" in *[!0-9]*) die "FIRST and LAST must be numbers";; esac
  [ "$first" -le "$last" ] || die "FIRST must be <= LAST"
  need_recovery
  local out; out=$(sh_dev "$GUARD && echo GUARD_OK"); echo "$out" | grep -q GUARD_OK || { echo "$out" >&2; die "device guard failed; nothing written"; }
  local_image_ok
  local n
  for n in $(seq "$first" "$last"); do
    if done_chunk "$(nn "$n")" || done_chunk "$n"; then say "[$(nn "$n")] already verified (see $PROGRESS); skipping (delete its line to force)"; continue; fi
    write_chunk "$n"
  done
  say "BATCH $first..$last DONE. Verified chunks so far: $(grep -c ' verified ' "$PROGRESS") of $NCHUNKS"
}

cmd_zero_tail() {
  [ "${1:-}" = --yes ] || die "refusing without --yes"
  need_recovery
  local out; out=$(sh_dev "$GUARD && dd if=/dev/zero of=$NODE bs=1M seek=$TAIL_SEEK count=$TAIL_MIB conv=notrunc,fsync 2>&1 && sync && echo WRITE_OK")
  echo "$out" | grep -q WRITE_OK || { echo "$out" >&2; die "zeroing did not complete"; }
  local got; got=$(sh_dev "$GUARD && sync && echo 3 > /proc/sys/vm/drop_caches; blockdev --flushbufs $NODE; dd if=$NODE bs=1M skip=$TAIL_SEEK count=$TAIL_MIB 2>/dev/null | sha256sum | cut -d' ' -f1" | tail -1)
  [ "$got" = "$ZERO_SHA" ] || die "tail read-back is not all zeros (got $got)"
  record tail "verified $ZERO_SHA"; say "last $TAIL_MIB MiB zeroed and verified"
}

cmd_readback() {
  need_recovery; local bad=0 n
  out=$(sh_dev "$GUARD && echo GUARD_OK"); echo "$out" | grep -q GUARD_OK || die "device guard failed"
  local_image_ok
  for n in $(seq 0 $((NCHUNKS - 1))); do
    chunk_geometry "$n"; want=$(expected_chunk_sha "$n")
    got=$(sh_dev "echo 3 > /proc/sys/vm/drop_caches; dd if=$NODE bs=1M skip=$C_SEEK count=$C_COUNT 2>/dev/null | sha256sum | cut -d' ' -f1" | tail -1)
    if [ "$got" = "$want" ]; then say "chunk $(nn "$n") OK"; else say "chunk $(nn "$n") MISMATCH (got $got want $want)"; bad=1; fi
  done
  got=$(sh_dev "dd if=$NODE bs=4096 count=1 2>/dev/null | sha256sum | cut -d' ' -f1" | tail -1)
  [ "$got" = "$MANIFEST_SHA" ] && say "manifest block OK" || { say "manifest block MISMATCH ($got)"; bad=1; }
  got=$(sh_dev "dd if=$NODE bs=1M skip=$TAIL_SEEK count=$TAIL_MIB 2>/dev/null | sha256sum | cut -d' ' -f1" | tail -1)
  [ "$got" = "$ZERO_SHA" ] && say "last $TAIL_MIB MiB all zeros OK" || { say "tail MISMATCH ($got)"; bad=1; }
  got=$(sh_dev "dd if=$NODE bs=1M count=$((IMG_BYTES / MIB)) 2>/dev/null | sha256sum | cut -d' ' -f1" | tail -1)
  [ "$got" = "$IMG_SHA" ] && say "WHOLE IMAGE ($((IMG_BYTES / MIB)) MiB) sha256 OK: $got" || { say "whole-image MISMATCH ($got)"; bad=1; }
  [ "$bad" = 0 ] && say "READBACK ALL OK" || die "read-back found mismatches"
}

cmd_status() { say "verified chunks:"; grep ' verified ' "$PROGRESS" 2>/dev/null | awk '{print $3}' | sort -u | tr '\n' ' '; echo; grep -vc ' verified ' "$PROGRESS" 2>/dev/null | sed 's/^/non-verified log lines: /'; }

case "${1:-}" in
  plan) cmd_plan ;;
  preflight) cmd_preflight ;;
  write) [ $# -ge 3 ] || die "usage: write FIRST LAST --yes"; cmd_write "$2" "$3" "${4:-}" ;;
  zero-tail) cmd_zero_tail "${2:-}" ;;
  readback) cmd_readback ;;
  status) cmd_status ;;
  *) sed -n 2,22p "$0"; exit 2 ;;
esac
