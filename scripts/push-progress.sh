#!/bin/bash
# "push progress": scan what the fork does not have yet, then push log-routea and any new milestone/* tags to it.
# Stops on ANY hit and pushes nothing. Never pushes main (the README is updated by hand), never forces anything, never pushes submodules.
#
# Usage: scripts/push-progress.sh [--dry-run]       (--dry-run: scan and show what would be pushed)
#
# Scanned (new commits, their file versions and messages, new tags): API keys and tokens, private key blocks, passphrase values, long random-looking
# strings, this phone's chip ID, IMEI / ECID / serial / MAC, personal e-mail addresses, any author, committer or tagger address that is not a GitHub
# noreply one, Apple and vendor files (by hash of the local copies, by firmware bytes, by extension, any binary file), and files over 5 MB.
# Not scanned: your real name (not written down anywhere), and anything inside submodules.
# This file holds no private value: the chip ID and the vendor files are read from ~/unixnu at run time, and if they are missing it stops.
# PUSH_REPO / PUSH_EXPECT_URL exist for testing against a throwaway copy. PUSH_BRANCH names another branch to push (default log-routea).
set -euo pipefail
dry=0
case "${1:-}" in
  "") ;;
  --dry-run) dry=1 ;;
  *) echo "usage: $0 [--dry-run]" >&2; exit 2 ;;
esac
repo=${PUSH_REPO:-$(cd "$(dirname "$0")/.." && pwd)}
expect=${PUSH_EXPECT_URL:-https://github.com/TheTechGuy69/UniXNU-amethyst.git}
branch=${PUSH_BRANCH:-log-routea}   # another branch only by name (W5c, owner 2026-12-22: w5c); scan and rules are the same
case "$branch" in main|master|*[!A-Za-z0-9._-]*) echo "STOP: branch $branch is never pushed by this script" >&2; exit 1;; esac
cd "$repo"
url=$(git remote get-url --push fork)
[ "$url" = "$expect" ] || { echo "STOP: the fork remote pushes to $url, expected $expect" >&2; exit 1; }
git fetch --quiet --no-tags --no-recurse-submodules fork
tip=$(git rev-parse --verify "refs/heads/$branch")
if remote_tip=$(git rev-parse --verify --quiet "refs/remotes/fork/$branch"); then
  git merge-base --is-ancestor "$remote_tip" "$tip" || { echo "STOP: the fork's $branch is not an ancestor of the local one; a push would need force" >&2; exit 1; }
fi

# milestone tags the fork lacks; a tag that exists there with another value is never moved
remote_tags=$(git ls-remote --tags fork 'refs/tags/milestone/*')
newtags=()
while read -r name sha; do
  [ -n "$name" ] || continue
  there=$(awk -v r="$name" '$2 == r {print $1}' <<<"$remote_tags")
  if [ -z "$there" ]; then newtags+=("$name")
  elif [ "$there" != "$sha" ]; then echo "STOP: $name differs on the fork; tags are never moved" >&2; exit 1
  fi
done < <(git for-each-ref --format='%(refname) %(objectname)' 'refs/tags/milestone/')

# the scan: exit 0 clean, 1 hits, anything else is a failure (and also stops, through set -e)
python3 -I - "$repo" "$tip" ${newtags[@]+"${newtags[@]}"} <<'PY'
import hashlib, re, subprocess, sys
from pathlib import Path
repo, tip, tags = sys.argv[1], sys.argv[2], sys.argv[3:]
home = Path.home()


def git(*args, data=None):
    return subprocess.run(['git', '-C', repo, *args], input=data, capture_output=True, check=True).stdout


def stop(why):
    print(f'STOP: {why}', file=sys.stderr)
    sys.exit(1)


# what must not be published, read from the local copies; no copy means no check, which means no push
cid_file, fw_dir, addon_dir = home / 'unixnu/unique-chip-id.txt', home / 'unixnu/gpu-fw', home / 'unixnu/gpu-addon'
bundle = home / 'unixnu/UniXNU/build/original-static-system-trust/original-static-system.bundle'
for need in (cid_file, fw_dir, addon_dir, bundle):
    if not need.exists():
        stop(f'{need} is missing, so it cannot be checked for')
cid = cid_file.read_text().strip()
value = int(cid, 0) if cid.lower().startswith('0x') else int(cid, 16)
digits = f'{value:x}'
raw = value.to_bytes((len(digits) + 1) // 2, 'big')
forms = {cid, digits, digits.zfill(16), str(value), raw[::-1].hex(), ', '.join(f'0x{b:02x}' for b in raw), ', '.join(f'0x{b:02x}' for b in raw[::-1])}
forms = [f.lower().encode() for f in forms if len(f) >= 8]
private, needles = {}, []


def varied(chunk):
    # A sample of zeros, one repeated byte or nearly so (padding, alignment, empty tables) also matches unrelated text such as the
    # zero tail of a byte table, a false stop seen 2026-12-22. Every form taken from it must be varied: the 8-byte hex lists use
    # chunk[:8], the 32-bit words chunk[:12]. At least 4 distinct byte values in the first 8 bytes and 6 in all 16.
    return len(chunk) == 16 and len(set(chunk[:8])) >= 4 and len(set(chunk)) >= 6


def varied_sample(body, at):
    # The varied 16-byte sample nearest to the planned offset, searched outward in 16-byte steps over the whole file (same file, so
    # the number of samples per file stays two). None only if the file has no such sample at all.
    for step in range(0, len(body) // 16 + 1):
        for cand in (at + 16 * step, at - 16 * step):
            if 0 <= cand <= len(body) - 16 and varied(body[cand:cand + 16]):
                return cand
    return None


for folder, label in ((fw_dir, 'GPU firmware'), (addon_dir, 'GPU add-on')):
    for p in folder.rglob('*'):
        if p.is_file():
            body = p.read_bytes()
            private[hashlib.sha256(body).hexdigest()] = f'{label}: {p.name}'
            if label == 'GPU firmware' and len(body) > 4096:
                for at in (len(body) // 3, len(body) // 2):
                    at = varied_sample(body, at)
                    if at is None:
                        stop(f'{p.name}: no varied 16-byte sample anywhere, so it cannot be checked for')
                    chunk = body[at:at + 16]
                    needles += [chunk, ', '.join(f'0x{b:02x}' for b in chunk[:8]).encode(), ','.join(f'0x{b:02x}' for b in chunk[:8]).encode(),
                                ' '.join(f'0x{int.from_bytes(chunk[i:i + 4], "little"):08x},' for i in (0, 4, 8)).encode()]
private[hashlib.sha256(bundle.read_bytes()).hexdigest()] = 'Apple trust bundle'

NOREPLY = re.compile(r'@users\.noreply\.github\.com$|^noreply@github\.com$')
PATTERNS = [
    ('API key or token', rb'sk-ant-[A-Za-z0-9_-]{8,}|\bgh[pousr]_[A-Za-z0-9]{20,}|github_pat_[A-Za-z0-9_]{20,}|\bAKIA[0-9A-Z]{16}\b|\bAIza[0-9A-Za-z_-]{35}\b|\bxox[bpas]-[A-Za-z0-9-]{10,}'),
    ('private key', rb'BEGIN [A-Z0-9 ]*PRIVATE KEY'),
    ('passphrase value', rb'(?i)passphrase[A-Z_]*["\']?[ \t]*[:=][ \t]*["\']?(?!os\.|getpass|input\(|env[.:\[]|secrets\.|sys\.|args\.|opt\.|passphrase)[^\s"\'$<{(`][^\s"\'`]{7,}'),
    ('long random-looking string', rb'(?<![A-Za-z0-9+/=])(?=[A-Za-z0-9/]*\+)(?=[A-Za-z0-9+/]*[0-9])(?=[A-Za-z0-9+/]*[a-z])(?=[A-Za-z0-9+/]*[A-Z])[A-Za-z0-9+/]{64,}={0,2}'),
    ('personal e-mail', rb'(?i)(?<![A-Za-z0-9._%+-])[A-Za-z0-9._%+-]{1,64}@(gmail|googlemail|outlook|hotmail|live|yahoo|proton|protonmail|icloud|me|qq|163)\.(com|me|cn|net)\b'),
    ('MAC address', rb'(?<![0-9A-Fa-f:])(?:[0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}(?![0-9A-Fa-f:])'),
    ('ECID or serial value', rb'(?i)\bECID\b["\' ]*[:=][ \t]*["\']?(0x)?[0-9a-f]{10,}|androidboot\.serialno=\w+|\bserialno["\' ]*[:=][ \t]*["\']?[0-9a-z]{6,}|IOPlatformSerialNumber["\' ]*[:=][ \t]*["\']?[0-9A-Z]{8,}'),
    ('adb or fastboot device line', rb'(?m)^[0-9a-f]{8,16}[ \t]+(device|fastboot|recovery)[ \t]*$'),
]
PATTERNS = [(name, re.compile(rx)) for name, rx in PATTERNS]
FORBIDDEN = re.compile(r'\.(img|packed|mbn|fw|dmg|ipsw|im4p|trustcache|bundle|bin|macho|kext|dylib|a|o|pem|key|p12)$|(^|/)\.env|(^|/)log\.bin$', re.I)
hits = []
# The one exemption (owner 2026-12-11): the four synthetic MAC test vectors of the W3 redaction test, exactly these strings (case kept),
# and only in host-test sources scripts/log/check-*.c. Any other MAC-shaped text, anywhere, still stops the push.
MAC_TEST_VECTORS = {v.replace(b'~', b':') for v in (b'00~11~22~AA~bb~cc', b'00~11~22~aa~bb~cc', b'11~22~33~44~55~66', b'aa~bb~cc~dd~ee~ff')}   # ~ = ':' (no MAC-shaped text here)
MAC_TEST_PATH = re.compile(r'^scripts/log/check-[^/]*\.c$')


def mask(found):
    text = found.decode(errors='replace')
    return text[:4] + '...' if len(text) > 4 else '...'


def luhn(number):
    total = 0
    for i, c in enumerate(reversed(number)):
        d = int(c) * (2 if i % 2 else 1)
        total += d - 9 if d > 9 else d
    return total % 10 == 0


def scan(data, where, path=None):
    for name, rx in PATTERNS:
        if name == 'MAC address' and path is not None and MAC_TEST_PATH.match(path):
            found = next((m for m in rx.finditer(data) if m.group(0) not in MAC_TEST_VECTORS), None)
        else:
            found = rx.search(data)
        if found:
            hits.append((name, where, mask(found.group(0))))
    for found in re.finditer(rb'(?<![0-9A-Fa-f])(35|86|01)\d{13}(?![0-9A-Fa-f])', data):
        if luhn(found.group(0).decode()):
            hits.append(('possible IMEI', where, mask(found.group(0))))
            break
    low = data.lower()
    if any(f in low for f in forms):
        hits.append(('CHIP ID', where, '(not shown)'))
    if any(n in data for n in needles):
        hits.append(('GPU firmware bytes', where, ''))
    if len(re.findall(rb'0x[0-9a-fA-F]{2,8}u?,', data)) > 4000:
        hits.append(('very large hex table', where, ''))


refs = [tip, *tags]
exclude = ['--not', '--remotes=fork']
commits = git('rev-list', *refs, *exclude).decode().split()
for c in commits:
    head, _, message = git('cat-file', 'commit', c).partition(b'\n\n')
    for line in head.split(b'\n'):
        if line.startswith((b'author ', b'committer ')):
            address = line[line.find(b'<') + 1:line.find(b'>')].decode(errors='replace')
            if not NOREPLY.search(address):
                hits.append(('identity is not a noreply address', f'commit {c[:8]}', line.split()[0].decode()))
    scan(message, f'message of commit {c[:8]}')
for t in tags:
    if git('cat-file', '-t', t).strip() == b'tag':
        body = git('cat-file', 'tag', t)
        tagger = re.search(rb'^tagger .*<([^>]*)>', body, re.M)
        if tagger and not NOREPLY.search(tagger.group(1).decode(errors='replace')):
            hits.append(('identity is not a noreply address', t, 'tagger'))
        scan(body, t)

# every file version the new commits bring, under every path it appears at
listing = git('rev-list', '--objects', *refs, *exclude).decode(errors='replace').splitlines()
paths = {}
for line in listing:
    sha, _, path = line.partition(' ')
    paths.setdefault(sha, path)
for line in git('log', '--format=', '--raw', '--no-abbrev', '-m', '--no-renames', *refs, *exclude).decode(errors='replace').splitlines():
    if line.startswith(':'):
        meta, _, path = line.partition('\t')
        mode = meta.split()[1]
        if mode not in ('000000', '160000') and FORBIDDEN.search(path):
            hits.append(('file type that is never pushed', path, ''))
blobs = 0
reader = subprocess.Popen(['git', '-C', repo, 'cat-file', '--batch'], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
for sha, path in paths.items():
    reader.stdin.write((sha + '\n').encode())
    reader.stdin.flush()
    header = reader.stdout.readline().split()
    if len(header) != 3:
        stop(f'object {sha[:8]} cannot be read')
    body = reader.stdout.read(int(header[2]))
    reader.stdout.read(1)
    if header[1] != b'blob':
        continue
    blobs += 1
    where = f'{path or "?"} ({sha[:8]})'
    if len(body) > 5_000_000:      # already a stop; its content is not searched
        hits.append(('file over 5 MB', where, f'{len(body)} bytes'))
        if hashlib.sha256(body).hexdigest() in private:
            hits.append(('Apple or vendor file', where, private[hashlib.sha256(body).hexdigest()]))
        continue
    if b'\0' in body[:8000]:
        hits.append(('binary file', where, f'{len(body)} bytes'))
    digest = hashlib.sha256(body).hexdigest()
    if digest in private:
        hits.append(('Apple or vendor file', where, private[digest]))
    scan(body, where, path)
reader.stdin.close()
reader.wait()

print(f'scanned {len(commits)} new commits, {blobs} new file versions, {len(tags)} new milestone tags')
if hits:
    print(f'STOP: {len(hits)} hits, nothing pushed:', file=sys.stderr)
    for name, where, what in sorted(set(hits)):
        print(f'  {name}: {where} {what}', file=sys.stderr)
    sys.exit(1)
print('scan clean')
PY

new=$(git rev-list --count "$tip" --not --remotes=fork)
if [ -n "$(git status --porcelain)" ]; then echo "note: uncommitted changes in the working tree are not pushed"; fi
while read -r _ sha _ path; do
  [ -e "$path/.git" ] && [ -z "$(git -C "$path" branch -r --contains "$sha" 2>/dev/null)" ] && echo "note: $path is pinned to ${sha:0:7}, which no remote of that submodule has"
done < <(git ls-tree -r "$tip" | awk '$2 == "commit" {print $1, $3, $2, $4}')
if [ "$new" = 0 ] && [ ${#newtags[@]} = 0 ] && [ "${remote_tip:-}" = "$tip" ]; then echo "nothing new to push"; exit 0; fi
refspecs=("$tip:refs/heads/$branch")
for t in ${newtags[@]+"${newtags[@]}"}; do refspecs+=("$t:$t"); done
echo "to push: $branch at ${tip:0:7} ($new new commits)${newtags[*]+, tags: ${newtags[*]#refs/tags/}}"
if [ "$dry" = 1 ]; then echo "dry run: nothing pushed"; exit 0; fi
# exactly the scanned commit; no force, all or nothing
git push --atomic --no-recurse-submodules fork "${refspecs[@]}"
echo "pushed"
