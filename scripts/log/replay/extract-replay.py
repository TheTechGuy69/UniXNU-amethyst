#!/usr/bin/env python3
"""Extract the replayable facts of a pulled GPU log (one boot) into a corpus file: every distinct submission the log shows, the fence timeline, the stuck fence,
the refused mount, the respawn, the client rows and the hang counters. Data only; check-gpu-replay.py replays it against the real driver code.

Usage: extract-replay.py LOGDIR [--out FILE]   (LOGDIR holds untagged-*/{msgbuf,slots,latest}.txt, or those files themselves; default FILE: corpus/<LOGDIR name>.json)
The output is deterministic (sorted keys, no times of the run): the same log always gives the same bytes.

Where the facts are (see PLAN-gpu-G7f.md sections 11, 15):
  slots.txt   "#slot N t=Ns" every 2 s of boot time; each slot repeats the last four submissions:
              "[ring] fence=91 ring 1239..12af words=118" + rows "R000 w w w w w w w w" (the ring words, the driver's framing included),
              "[ib] fence=91 iova=106da5000 bytes=7296" (the first IB), "[fence wait] ... last timed-out fence=91 gpu wrote=90 submitted=91 completed=90",
              "[gpu clients] ...", "[gpu windows] ... mount fail stage 2 st e00002c2 slot 0 n 1".
  msgbuf.txt  "g7f1b ring fence N start S end E words W" + "g7f1b ring[i]: w ..." (G7f-1b on), "g7f1b open N: ...", the exit reasons of a respawn,
              "g7e hangcheck ticks=.. hangs=.." and "g7f1 t=.. s: ... hangs N ..." counters.
An IB is a CP_INDIRECT_BUFFER packet in the ring words (type-7 header opcode 0x3f: iova lo, iova hi, dwords); the words are walked packet by packet, and a
stream that does not walk cleanly is flagged "resync" (the IBs are then found by their header word)."""
import argparse, hashlib, json, re, sys
from pathlib import Path

IB_HEADER = 0x70bf8003


def read(path):
    return Path(path).read_text(errors='replace') if Path(path).is_file() else ''


def find_files(logdir):
    d = Path(logdir)
    if d.is_file():
        return d.parent, d
    found = sorted(d.glob('untagged-*'))
    base = found[0] if len(found) == 1 else d
    if len(found) > 1:
        raise SystemExit(f'extract-replay: {len(found)} untagged-* folders in {d}; give one')
    return base, base / 'msgbuf.txt'


def walk_ibs(words, complete):
    """([(iova, dwords)], decode, ibs_exact) for a ring stream. decode: "ok" (every packet walks), "truncated" (an incomplete record whose last packet runs past
    the words), "resync" (the stream does not walk: the IBs are found by their header word). ibs_exact: the fence-write packet (type 4, register 0x082c) that
    follows the IBs was seen, so no IB is missing from a truncated record."""
    ibs, i, clean, fence_write = [], 0, True, False
    while i < len(words):
        h = words[i]
        t = h >> 28
        if t == 7:
            n = h & 0x3fff
            if (h >> 16) & 0x7f == 0x3f and n == 3 and i + 3 < len(words):
                ibs.append(((words[i + 2] << 32) | words[i + 1], words[i + 3]))
            i += 1 + n
        elif t == 4:
            fence_write = fence_write or (h >> 8) & 0x7ffff == 0x082c
            i += 1 + (h & 0x7f)
        else:
            clean = False
            i += 1
    if not clean:   # fall back to the header word itself
        ibs = [((words[k + 2] << 32) | words[k + 1], words[k + 3]) for k in range(len(words) - 3) if words[k] == IB_HEADER]
        return ibs, 'resync', fence_write or complete
    return ibs, 'ok' if i == len(words) else 'truncated' if not complete else 'resync', fence_write or complete


def parse_slots(text):
    """[(n, t, [lines])] in file order."""
    slots, cur = [], None
    for line in text.splitlines():
        m = re.match(r'#slot (\d+) t=(\d+)s', line)
        if m:
            cur = (int(m.group(1)), int(m.group(2)), [])
            slots.append(cur)
        elif cur is not None:
            cur[2].append(line)
    return slots


def rings_of_slot(lines):
    """{fence: (words, declared count, ring start, end)} of one slot's [ring] records."""
    out, i = {}, 0
    while i < len(lines):
        m = re.match(r'\[ring\] fence=(\d+) ring ([0-9a-f]+)\.\.([0-9a-f]+) words=(\d+)', lines[i])
        i += 1
        if not m:
            continue
        words = []
        while i < len(lines) and re.match(r'R[0-9a-f]{3} ', lines[i]):
            words += [int(w, 16) for w in lines[i].split()[1:]]
            i += 1
        out[int(m.group(1))] = (words, int(m.group(4)), int(m.group(2), 16), int(m.group(3), 16))
    return out


def rings_of_msgbuf(text):
    """{fence: (words, declared count, start, end, boot time)} of the G7f-1b "ring fence" dumps in msgbuf.txt."""
    out, cur = {}, None
    for line in text.splitlines():
        m = re.search(r'^\[\s*([\d.]+)\]: AMETHYST GPU-CX: g7f1b ring fence (\d+) start (\d+) end (\d+) words (\d+)', line)
        if m:
            cur = [int(m.group(2)), [], int(m.group(5)), int(m.group(3)), int(m.group(4)), float(m.group(1))]
            out[cur[0]] = cur
            continue
        m = re.search(r'g7f1b ring\[(\d+)\]: ([0-9a-f ]+)$', line)
        if m and cur:
            cur[1] += [int(w, 16) for w in m.group(2).split()]
        elif cur and 'g7f1b ring' not in line:
            cur = None
    return {f: (c[1], c[2], c[3], c[4], c[5]) for f, c in out.items()}


def log_name(base):
    """The log's own folder name: the untagged-* folder's parent (m5-gpu-g7f1b), or the folder itself."""
    base = Path(base).resolve()
    return base.parent.name if base.name.startswith('untagged-') else base.name


def extract(logdir):
    base, msgbuf_path = find_files(logdir)
    slots_text, msgbuf = read(base / 'slots.txt'), read(msgbuf_path)
    slots = parse_slots(slots_text)
    subs = {}
    for n, t, lines in slots:
        for fence, (words, declared, start, end) in rings_of_slot(lines).items():
            s = subs.setdefault(fence, {'fence': fence, 'first_t': t, 'msgbuf_t': None, 'words': words, 'declared': declared, 'ring_start': start, 'ring_end': end,
                                        'ib_record': None})
            if s['words'] != words:
                raise SystemExit(f'extract-replay: fence {fence} has different ring words in two slots (slot {n})')
        for line in lines:
            m = re.match(r'\[ib\] fence=(\d+) iova=([0-9a-f]+) bytes=(\d+)', line)
            if m and int(m.group(1)) in subs and subs[int(m.group(1))]['ib_record'] is None:
                subs[int(m.group(1))]['ib_record'] = {'iova': int(m.group(2), 16), 'bytes': int(m.group(3))}
    for fence, (words, declared, start, end, when) in rings_of_msgbuf(msgbuf).items():   # the msgbuf dumps only the first 36 words of a submission
        s = subs.get(fence)
        if s is None:
            subs[fence] = {'fence': fence, 'first_t': None, 'msgbuf_t': when, 'words': words, 'declared': declared, 'ring_start': None, 'ring_end': None, 'ib_record': None}
            continue
        if s['msgbuf_t'] is None or when < s['msgbuf_t']:
            s['msgbuf_t'] = when
        if s['words'][:len(words)] != words:
            raise SystemExit(f'extract-replay: fence {fence}: the msgbuf and the slots disagree on the ring words')
    submissions = []
    for fence in sorted(subs):
        s = subs[fence]
        words = s['words']
        ibs, decode, exact = walk_ibs(words, len(words) == s['declared'])
        submissions.append({'fence': fence, 'first_t': s['first_t'], 'msgbuf_t': s['msgbuf_t'], 'word_count': s['declared'], 'words_recorded': len(words),
                            'complete': len(words) == s['declared'], 'ibs_exact': exact, 'decode': decode,
                            'ibs': [{'iova': a, 'dwords': d, 'bytes': d * 4} for a, d in ibs], 'ib_record': s['ib_record'], 'words': ' '.join(f'{w:08x}' for w in words)})
    timeline, last = [], None
    stuck, stuck_t, mount_fail, clients = None, None, None, None
    for n, t, lines in slots:
        for line in lines:
            m = re.match(r'\[fence wait\] calls=(\d+) timeouts=(\d+) last timed-out fence=(\d+) gpu wrote=(\d+) submitted=(\d+) completed=(\d+)', line)
            if m:
                calls, timeouts, lastfence, wrote, submitted, completed = map(int, m.groups())
                row = (submitted, completed, wrote)
                if row != last:
                    timeline.append({'t': t, 'submitted': submitted, 'completed': completed, 'wrote': wrote, 'timeouts': timeouts})
                    last = row
                now_stuck = lastfence if completed < submitted and timeouts else None
                if now_stuck != stuck:
                    stuck_t = t if now_stuck else None   # the slot time the stuck fence was first seen stuck (slot time, not boot time)
                stuck = now_stuck
            m = re.match(r'\[gpu windows\].*mount fail stage (\d+) st ([0-9a-f]+) slot (\d+) n (\d+)', line)
            if m:
                mount_fail = {'stage': int(m.group(1)), 'status': m.group(2), 'slot': int(m.group(3)), 'n': int(m.group(4))}
            m = re.match(r'\[gpu clients\] (.*)', line)
            if m:
                clients = m.group(1)
    rows = []
    for m in re.finditer(r'(\w+) (\d+)/(\d+)/(\d+) s(\S+) (\d+)M r(\S+)', clients or ''):
        rows.append({'name': m.group(1), 'opens': int(m.group(2)), 'refused': int(m.group(3)), 'closes': int(m.group(4)), 'slot': m.group(5), 'peak_mib': int(m.group(6)),
                     'last_refusal': m.group(7)})
    respawn = None
    for line in msgbuf.splitlines():
        m = re.match(r'\[\s*([\d.]+)\]: amethyst-exit-reason: pid 26 \(runningboardd\).*backboardd respawn', line)
        if m:
            respawn = float(m.group(1))
            break
    hangs = None
    for line in msgbuf.splitlines():
        m = re.search(r'g7e hangcheck ticks=(\d+) hangs=(\d+) restarts=(\d+) faults=(\d+) submit_hangs=(\d+) poisoned=(\d+)', line)
        if m:
            hangs = dict(zip(('ticks', 'hangs', 'restarts', 'faults', 'submit_hangs', 'poisoned'), map(int, m.groups())))
    opens = []
    for line in msgbuf.splitlines():
        m = re.search(r'g7f1b open (\d+): (\S+) type (\d+) macf (\d+) res ([0-9a-f]+)', line)
        if m:
            opens.append({'n': int(m.group(1)), 'name': m.group(2), 'type': int(m.group(3)), 'result': m.group(5)})
    boot = re.search(r'boot_id=(\d+)', read(base / 'header.txt'))
    return {'log': log_name(base), 'boot_id': int(boot.group(1)) if boot else None,
            'sources': {n: hashlib.sha256(read(base / n).encode()).hexdigest() for n in ('slots.txt', 'latest.txt') if (base / n).is_file()} |
                       ({'msgbuf.txt': hashlib.sha256(msgbuf.encode()).hexdigest()} if msgbuf else {}),
            'slots': len(slots), 'last_t': slots[-1][1] if slots else None, 'submissions': submissions, 'fence_timeline': timeline, 'stuck_fence': stuck, 'stuck_first_t': stuck_t,
            'mount_fail': mount_fail, 'respawn_t': respawn, 'clients': rows, 'hangcheck': hangs, 'opens': opens}


def dump(corpus):
    return json.dumps(corpus, sort_keys=True, indent=1, ensure_ascii=True) + '\n'


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('logdir'); ap.add_argument('--out')
    a = ap.parse_args()
    corpus = extract(a.logdir)
    out = Path(a.out) if a.out else Path(__file__).resolve().parent / 'corpus' / f'{corpus["log"]}.json'
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(dump(corpus))
    s = corpus['submissions']
    print(f'extract-replay: {corpus["log"]}: {len(s)} submissions (fences {s[0]["fence"] if s else "-"}..{s[-1]["fence"] if s else "-"}), stuck fence {corpus["stuck_fence"]}, '
          f'mount fail {corpus["mount_fail"]}, respawn {corpus["respawn_t"]}, hangcheck {corpus["hangcheck"]} -> {out}')


if __name__ == '__main__':
    main()
