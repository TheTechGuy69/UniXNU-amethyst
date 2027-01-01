#!/usr/bin/env python3
"""
unixnu_build.py - helper CLI for the UniXNU amethyst GPU stages (g6c .. g7d2).

Every command that writes, tags, pushes or builds is a DRY RUN that prints the
commands it would run. It acts only with --apply. Nothing here ever runs adb,
fastboot, or git push; boot-cmd only PRINTS the boot command for you to run.

Stages and paths live in scripts/stages.toml next to this file ("~" = $HOME).
Environment (for tests): UNIXNU_STAGES (other stages file), UNIXNU_CHECKS
(stamp folder, default ~/unixnu/.checks), UNIXNU_MILESTONES (default
~/unixnu/milestones), UNIXNU_REPO (default ~/unixnu/UniXNU-amethyst).

  python3 unixnu_build.py -h
  python3 unixnu_build.py <command> -h

  build <stage> [--apply]        archive builder, then the image script (refuses an existing image)
  boot-cmd <stage> [--stamped|--offset]   print the boot command and the pull command (never runs them)
  pull <stage> [--out DIR] [--serial S] [--no-rtc-save]
                                 the owner's step after a boot: pull-log.py (read only on the phone, bounded window) into DIR
                                 (default the stage's logdir), then check on this pull's msgbuf and a one-screen summary
                                 (verdict, resprings/crash reports, BB/SW, map waits, temps, clock); after a STAMPED boot,
                                 rtc-learn --save (unless --no-rtc-save). Exit code = check's.
  summary <log>                  the same summary for a log already pulled (read only)
  check <stage> <log>            the log folder (or msgbuf.txt) against the stage's expect/forbid lines;
                                 PASS, FAIL or WRAPPED (exit 0 / 1 / 3; WRAPPED = only rows lost to a wrapped msgbuf missing), stamped next to the image sha256
  milestone <stage> "<desc>" [--apply]    only after a PASS stamp for this exact image and a full --no-cache chain PASS for this tree
                                 (or --skip-chain-gate "<reason>", recorded in MILESTONE.md and the README row; boot-cmd takes it too)
  test [--fast|--full] [--no-cache]   host tests: check-gpu-chain.py (that tier) then check-gpu-replay.py; --full --no-cache writes the gate stamp
  ingest <logdir>                extract a pulled log into scripts/log/replay/corpus; propose scenarios for failure shapes not covered (never run as gates)
  replay-approve <file>          move a proposed scenario (scripts/log/replay/proposed/<file>) into scenarios.toml: the owner's approval step
  chain-hash [--stage S]         the tree hash the chain gate stamps (~/unixnu/.checks/chain-full-<hash>.json)
  push [--stage S] [--apply]     push-progress.sh --dry-run, then the real push (same PASS gate)
  rtc-learn <log> [--apply]      rtc-learn.py (--save only with --apply)
  cmdline <stage>                kernel command line size (warn at 980, error over 1000)
"""
import argparse, datetime, glob, hashlib, os, re, shlex, shutil, subprocess, sys
import tomllib

HOME = os.path.expanduser("~")
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "log"))
import diskguard   # build and test: refuse under 1 GiB free, warn under 5 GiB, stop the job tree if free space falls under 1 GiB


# ----------------------------------------------------------------- helpers
def tilde(s):
    """Show paths with ~ for $HOME (display only)."""
    return str(s).replace(HOME, "~") if HOME and HOME != "/" else str(s)


def run(cmd, check=True):
    print("+", tilde(cmd if isinstance(cmd, str) else " ".join(cmd)), flush=True)
    return subprocess.run(cmd, shell=isinstance(cmd, str), check=check)


def need(*tools):
    miss = [t for t in tools if shutil.which(t) is None]
    if miss:
        sys.exit("missing tools: " + ", ".join(miss))


def xp(p):
    return os.path.expanduser(str(p))


def q(p):
    return shlex.quote(str(p))


def repo():
    return xp(os.environ.get("UNIXNU_REPO", "~/unixnu/UniXNU-amethyst"))


def checks_dir():
    return xp(os.environ.get("UNIXNU_CHECKS", "~/unixnu/.checks"))


def milestones_dir():
    return xp(os.environ.get("UNIXNU_MILESTONES", "~/unixnu/milestones"))


def chain_module(name):
    """scripts/log/<name>.py by path (the CLI runs with -I: no script directory on sys.path)."""
    import importlib.util
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, "log", name + ".py"))
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


def chain_tree_hash(cfg, st):
    """The hash of every chain/replay input of this tree (chaingate.py); the driver tree is the stage's adreno_src (else the file's default)."""
    src = xp(os.environ.get("UNIXNU_GPU_SRC", "~/unixnu/.scratch/gpu-src"))
    name = st.get("adreno_src") or cfg.get("adreno_src")
    if not name:
        sys.exit("REFUSED: stages.toml names no adreno_src, so the chain gate cannot hash the driver tree")
    return chain_module("chaingate").treehash(os.path.join(src, name))


def chain_gate(a, cfg, st):
    """boot-cmd and milestone: a full-tier, cache-off chain PASS stamp for this exact tree, or --skip-chain-gate with a reason.
    Returns the skip reason ("" when the stamp is there)."""
    reason = (a.skip_chain_gate or "").strip()
    if a.skip_chain_gate is not None and not reason:
        sys.exit("REFUSED: --skip-chain-gate needs a reason")
    if reason:
        print(f"CHAIN GATE SKIPPED: {reason}", file=sys.stderr)
        return reason
    h = chain_tree_hash(cfg, st)
    ok, why = chain_module("chaingate").check_stamp(h)
    if not ok:
        sys.exit(f"REFUSED: {why}. Run: python3 scripts/unixnu_build.py test --full --no-cache (tree {h[:16]}..), or pass --skip-chain-gate \"<reason>\".")
    return ""


def load_stages():
    path = xp(os.environ.get("UNIXNU_STAGES", os.path.join(HERE, "stages.toml")))
    try:
        with open(path, "rb") as f:
            return tomllib.load(f)
    except (OSError, tomllib.TOMLDecodeError) as e:
        sys.exit(f"cannot read the stages file {path}: {e}")


def stage_of(name):
    cfg = load_stages()
    st = cfg.get(name)
    if not isinstance(st, dict) or "image" not in st:
        known = [k for k, v in cfg.items() if isinstance(v, dict) and "image" in v]
        sys.exit(f"unknown stage '{name}'. Known: {', '.join(known)}")
    return cfg, st


def sha256_file(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for blk in iter(lambda: f.read(1 << 20), b""):
            h.update(blk)
    return h.hexdigest()


def stamp_path(image, scope=""):
    """One stamp per image; a scoped stage (scoped = true: it judges only a part of the boot) has its own, so it never replaces the
    full stage's result."""
    return os.path.join(checks_dir(), os.path.basename(image) + (f".{scope}" if scope else "") + ".check")


def scope_of(name, st):
    return name if st.get("scoped") else ""


def archived_sha(image):
    """The sha256 of an image deleted on purpose (scripts/archived-images.txt: "<sha256>  <file name>"; its commit, stage and result are in
    BE4-images.md), or None. Only asked when the file is gone: an image on disk is always judged by its own bytes."""
    p = os.environ.get("UNIXNU_ARCHIVED") or os.path.join(HERE, "archived-images.txt")
    try:
        with open(p, encoding="utf-8") as f:
            for ln in f:
                w = ln.split()
                if len(w) == 2 and not ln.startswith("#") and re.fullmatch(r"[0-9a-f]{64}", w[0]) and w[1] == os.path.basename(image):
                    return w[0]
    except OSError:
        pass
    return None


def refuse_archived(name, image):
    """Booting, milestones and pushes need the file itself: say it was archived, not that something broke."""
    sha = archived_sha(image)
    if sha and not os.path.isfile(image):
        sys.exit(f"ARCHIVED: the image of {name} was deleted on purpose: {tilde(image)} (sha256 {sha[:16]}..). Its history is in BE4-images.md; "
                 "rebuild it from its commit to use it again.")


def utcnow():
    return datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def build_log_of(name, st):
    return xp(st.get("build_log", f"~/unixnu/log-m5-{name}-2-build.log"))


def tail(p, n=10):
    try:
        with open(p, encoding="utf-8", errors="ignore") as f:
            lines = f.read().splitlines()[-n:]
    except OSError as e:
        print(f"  (cannot read {tilde(p)}: {e})")
        return
    print(f"--- last lines of {tilde(p)}")
    for ln in lines:
        print("  " + ln)


def read_stamp(image, scope=""):
    """(sha, status, stage, log, time) of the last stamp line, or None."""
    try:
        with open(stamp_path(image, scope), encoding="utf-8") as f:
            lines = [ln for ln in f.read().splitlines() if ln.strip()]
    except OSError:
        return None
    if not lines:
        return None
    parts = lines[-1].split(" ", 3)
    if len(parts) < 4 or " " not in parts[3]:
        return None
    log, when = parts[3].rsplit(" ", 1)
    return parts[0], parts[1], parts[2], log, when


def gate(name, st, accept_fail=""):
    """Refuse (exit 1) unless the image's stamp says PASS for exactly this image. Returns (sha, stamp).
    accept_fail (milestone only): the owner takes a boot whose check says FAIL; the stamp stays FAIL and the reason is recorded."""
    image = xp(st["image"])
    refuse_archived(name, image)
    if not os.path.isfile(image):
        sys.exit(f"REFUSED: the image of {name} is missing: {tilde(image)}")
    stamp = read_stamp(image, scope_of(name, st))
    if stamp is None:
        sys.exit(f"REFUSED: no check stamp for {name} ({tilde(stamp_path(image, scope_of(name, st)))}). Run: check {name} <log> first.")
    sha = sha256_file(image)
    if stamp[1] != "PASS" and not (accept_fail and stamp[1] == "FAIL"):
        sys.exit(f"REFUSED: the stamp for {name} says {stamp[1]}, not PASS.")
    if stamp[2] != name:
        sys.exit(f"REFUSED: the stamp is for stage {stamp[2]}, not {name}.")
    if stamp[0] != sha:
        sys.exit(f"REFUSED: the image changed since the check (stamp {stamp[0][:12]}.., image now {sha[:12]}..). Check it again.")
    return sha, stamp


# ------------------------------------------------------------------- build
def cmd_build(a):
    need("python3")
    _, st = stage_of(a.stage)
    script = xp(st["script"])
    image = xp(st["image"])
    blog = build_log_of(a.stage, st)
    # builder = "" : the stage reuses another stage's GPU archive (its overlay names it); only the image script runs
    builder = os.path.join(repo(), st["builder"]) if st.get("builder") else None
    archive_log = xp(st["archive_log"]) if builder else blog
    c1 = f"python3 {q(builder)} > {q(archive_log)} 2>&1" if builder else None
    if builder and st.get("loud_archive"):   # run-archive.py: a red banner when a check stops the builder; the .ok file the image script asks for exists only after a success
        c1 = f"python3 {q(os.path.join(HERE, 'log/run-archive.py'))} {q(builder)} {q(archive_log)}"
    c2 = q(script) if os.access(script, os.X_OK) else f"bash {q(script)}"
    if not a.apply:
        print(f"Dry run (use --apply to build). Would run, in order, stopping at the first failure:")
        if c1: print("+", tilde(c1))
        else: print("  (no archive builder: this stage reuses an existing GPU archive)")
        print("+", tilde(c2))
        print(f"The image would be {tilde(image)}; the script writes {tilde(blog)}.")
        if os.path.exists(image):
            print("Note: the image already exists, so --apply would refuse.")
        return 0
    if os.path.exists(image):
        sys.exit(f"REFUSED: the image already exists: {tilde(image)}. Move or rename it yourself first.")
    codes = os.path.join(HERE, "errorcodes.py")
    if subprocess.run([sys.executable, "-I", codes, "check"]).returncode:
        sys.exit("REFUSED: the error codes and ERROR-CODES.md disagree (above). Register a new code first.")
    diskguard.preflight(f"build {a.stage}")
    for c in [c for c in (c1, c2) if c]:
        print("+", tilde(c), flush=True)
        rc = diskguard.run(c, f"build {a.stage}")
        if rc == diskguard.STOPPED_RC:
            print(f"STOPPED by the disk guard (free space under {diskguard.gib(diskguard.STOP)}); logs kept. A partial image, if any: {tilde(image)} (remove it before the next build).")
            tail(archive_log)
            tail(blog)
            return rc
        if rc != 0:
            print(f"STOPPED: exit code {rc}.")
            tail(archive_log)
            tail(blog)
            return 1
    print("Both steps finished.")
    tail(archive_log)
    tail(blog)
    return 0


# ---------------------------------------------------------------- boot-cmd
def cmd_boot(a):
    cfg, st = stage_of(a.stage)
    refuse_archived(a.stage, xp(st["image"]))
    chain_gate(a, cfg, st)
    image = tilde(xp(st["image"]))
    tool = f"python3 ~/unixnu/UniXNU-amethyst/scripts/log/boot-stamped.py {image}"
    mode = "stamped" if a.stamped else "offset" if a.offset else st.get("boot", "stamped")
    if mode == "plain":
        print(f"fastboot boot {image}")
    elif mode == "offset":
        print(tool + " --offset")
    else:
        print(tool)
    print(f"cd ~/unixnu/UniXNU-amethyst && python3 scripts/unixnu_build.py pull {a.stage}")
    return 0


# ------------------------------------------------------------------- check
def find_msgbuf(log):
    log = xp(log)
    if os.path.isfile(log):
        return log
    if not os.path.isdir(log):
        sys.exit(f"error: {log} is not a file or folder")
    found = sorted(glob.glob(os.path.join(log, "untagged-*", "msgbuf.txt")))
    if os.path.isfile(os.path.join(log, "msgbuf.txt")):
        found.append(os.path.join(log, "msgbuf.txt"))
    if len(found) != 1:
        sys.exit(f"error: expected exactly one untagged-*/msgbuf.txt in {tilde(log)}, found {len(found)}")
    return found[0]


def msg_fill(run_dir):
    """(msg_bytes, area bytes) from header.txt next to the msgbuf, or None. BootLog.c copy_msgbuf keeps the newest text, at most msg_blocks
    4096-byte blocks: the area full means the kernel buffer wrapped and the early boot is lost."""
    hdr = os.path.join(run_dir, "header.txt")
    if not os.path.isfile(hdr):
        return None
    htext = open(hdr, encoding="utf-8", errors="ignore").read()
    mb, mk = last(r"(?m)^msg_bytes=(\d+)$", htext), last(r"(?m)^msg_blocks=(\d+)$", htext)
    return (int(mb), int(mk) * 4096) if mb is not None and mk is not None else None


def frames_shown(text):
    """Per minute row: (t, frames shown by the GPU, by the CPU, Safari's GPU jobs) since the row before. The [g8e] rows count them; a log from before gr2e
    has only the presenter's totals ([g8] done, cpu): the same numbers, used when there is no [g8e] row."""
    rows = [tuple(map(int, m)) for m in re.findall(r"\[g8e\] t=(\d+) s frames shown in \d+ ms: GPU \+(\d+) CPU \+(\d+);", text)]
    if not rows:
        last = (0, 0)
        for t, g, c in re.findall(r"\[g8\] t=(\d+) s presenter=\w+ .*?\bdone=(\d+) .*?\bcpu=(\d+)", text):
            rows.append((int(t), int(g) - last[0], int(c) - last[1]))
            last = (int(g), int(c))
    jobs = {}
    for t, pid, n in re.findall(r"\[gr2\] t=(\d+) s jobs of com\.apple\.WebKit\.GP \(pid (\d+)\): (\d+)", text):
        jobs.setdefault(int(t), {})[pid] = int(n)
    seen, out = {}, []
    for t, g, c in rows:
        n = 0
        for pid, total in jobs.get(t, {}).items():
            n += total - seen.get(pid, 0)
            seen[pid] = total
        out.append((t, g, c, n))
    return out


def frames_judge(rows, conf):
    """Judged by counted frames, never by "presenter on". Returns (faults, frames share of the GPU in percent, Safari jobs in GPU minutes, all of them)."""
    g, c = sum(r[1] for r in rows), sum(r[2] for r in rows)
    share = 100.0 * g / (g + c) if g + c else 0.0
    faults = []
    if len(rows) < conf["min_rows"]:
        faults.append(f"only {len(rows)} minute rows, {conf['min_rows']} needed")
    begun = [r for i, r in enumerate(rows) if any(x[1] for x in rows[:i + 1])]   # before its first frame the GPU cannot be blocked
    if not begun:
        faults.append("the GPU showed no frame")
    by_cpu = [r[2] >= conf["busy"] and r[1] * 10 < r[2] for r in begun]
    for i in range(len(begun) - 1):
        if by_cpu[i] and by_cpu[i + 1]:
            faults.append(f"the CPU showed the frames at t={begun[i][0]} and t={begun[i + 1][0]} s: the GPU did not come back")
            break
    busy = [i for i, r in enumerate(begun) if r[1] + r[2] >= conf["busy"]]
    if busy and by_cpu[busy[-1]]:
        faults.append(f"the last busy minute (t={begun[busy[-1]][0]} s) came from the CPU")
    if begun and share < conf["gpu_share"]:
        faults.append(f"the GPU showed only {share:.1f} % of all frames, {conf['gpu_share']} % needed")
    good = gi = ci = 0   # the job rows come every few minutes: such a stretch counts only as a whole
    for r in rows:
        gi, ci = gi + r[1], ci + r[2]
        if r[3]:
            good += r[3] if gi and gi >= 9 * ci else 0
            gi = ci = 0
    return faults, share, good, sum(r[3] for r in rows)


def cmd_check(a):
    _, st = stage_of(a.stage)
    image = xp(st["image"])
    archived = None if os.path.isfile(image) else archived_sha(image)
    if archived:
        print(f"ARCHIVED: the image of {a.stage} was deleted on purpose (sha256 {archived[:16]}..); the log is judged, the image's stamp stays as it is.")
    elif not os.path.isfile(image):
        print(f"The image of {a.stage} is missing ({tilde(image)}); check needs its sha256. Nothing checked.")
        return 2
    msgbuf = find_msgbuf(a.log)
    with open(msgbuf, encoding="utf-8", errors="ignore") as f:
        text = f.read()
    ok = True
    rows = []
    # A wrapped msgbuf (the area full) lost its oldest lines: an expect row missing then is reported apart (LOST, not judged) instead of
    # failing the stage; the verdict is WRAPPED (no PASS, so no milestone). Forbidden rows and slot rows are judged as always.
    fill = msg_fill(os.path.dirname(msgbuf))
    wrapped = bool(fill and fill[0] >= fill[1])
    lost = 0
    for line in st.get("expect", []):
        hit = line in text
        if not hit and wrapped:
            lost += 1
            rows.append((line, "LOST (msgbuf wrapped)"))
            continue
        ok &= hit
        rows.append((line, "found" if hit else "MISSING"))
    for rx in st.get("expect_re", []):   # a value with a limit (a join under 5 s)
        hit = re.search(rx, text) is not None
        if not hit and wrapped:
            lost += 1
            rows.append(("pattern: " + rx, "LOST (msgbuf wrapped)"))
            continue
        ok &= hit
        rows.append(("pattern: " + rx, "found" if hit else "MISSING"))
    for line in st.get("forbid", []):
        hit = line in text
        ok &= not hit
        rows.append((line, "present-forbidden" if hit else "absent (good)"))
    # G7f-1d: slot_expect / slot_forbid are matched against slots.txt next to the msgbuf (the 2 s slot rounds keep them when the msgbuf wraps)
    if st.get("slot_expect") or st.get("slot_forbid") or st.get("slot_last_re"):
        slots = os.path.join(os.path.dirname(msgbuf), "slots.txt")
        stext = open(slots, encoding="utf-8", errors="ignore").read() if os.path.isfile(slots) else ""
        if not stext:
            ok = False
            rows.append(("slots.txt", "MISSING"))
        for line in st.get("slot_expect", []):
            hit = line in stext
            ok &= hit
            rows.append(("slots: " + line, "found" if hit else "MISSING"))
        for line in st.get("slot_forbid", []):
            hit = line in stext
            ok &= not hit
            rows.append(("slots: " + line, "present-forbidden" if hit else "absent (good)"))
        # G7f-1i: slot_last_re are regular expressions (multiline) that must match inside the LAST slot block (from its "#slot" line): a
        # counter's end state, which a plain slot_forbid cannot express (G7f-1h: "FW n 0 " is in every slot before the first swap).
        last = stext[stext.rfind("#slot "):] if "#slot " in stext else stext
        for rx in st.get("slot_last_re", []):
            hit = re.search(rx, last, re.M) is not None
            ok &= hit
            rows.append(("last slot: " + rx, "found" if hit else "MISSING"))
    if st.get("frames_shown"):
        shown = frames_shown(text)
        faults, share, good, webkit = frames_judge(shown, st["frames_shown"])
        ok &= not faults
        rows += [("frames shown: " + f, "FAULT") for f in faults] or [("frames shown: the GPU did it, and came back after every gap", "found")]
        print("frames shown by GPU / CPU, Safari's GPU jobs, per minute:")
        for t, g, c, n in shown:
            print(f"  t={t:<5} GPU {g:>5}  CPU {c:>5}  Safari jobs {n:>5}")
        print(f"  all: GPU {share:.1f} %; Safari jobs in stretches shown by the GPU (90 % or more): {good} of {webkit}")
    print(f"stage {a.stage}, log {tilde(msgbuf)}")
    for what in st.get("not_tested", []):
        print(f"  NOT TESTED in this boot: {what}")
    for row, why in st.get("known_issues", []):   # reported, never judged and never silent
        print(f"  KNOWN ISSUE ({'in the log, ' + str(text.count(row)) + 'x' if row in text else 'not in this log'}): {row} = {why}")
    w = min(max(len(r[0]) for r in rows) if rows else 10, 90)
    for line, res in rows:
        print(f"  {line[:90]:<{w}}  {res}")
    verdict = "FAIL" if not ok else "WRAPPED" if lost else "PASS"
    print(verdict)
    if verdict == "WRAPPED":
        print(f"  {lost} expected rows not judged: the msgbuf wrapped ({fill[0]} of {fill[1]} bytes), the early boot is lost; not a FAIL, "
              "not a PASS (no milestone)")
    if not archived:
        sha = sha256_file(image)
        os.makedirs(checks_dir(), exist_ok=True)
        sp = stamp_path(image, scope_of(a.stage, st))
        with open(sp, "w", encoding="utf-8") as f:
            f.write(f"{sha} {verdict} {a.stage} {os.path.abspath(msgbuf)} {utcnow()}\n")
        print(f"stamp: {tilde(sp)}")
    sys.stdout.flush()
    if os.path.isfile(os.path.join(REPLAY, "ingest.py")) and not os.environ.get("UNIXNU_NO_INGEST"):   # a pulled log feeds the replay corpus; never fatal
        try:
            subprocess.run([sys.executable, os.path.join(REPLAY, "ingest.py"), os.path.dirname(os.path.abspath(msgbuf))], check=False, timeout=300)
        except Exception as e:
            print(f"ingest: skipped ({e})")
    return 0 if verdict == "PASS" else 3 if verdict == "WRAPPED" else 1


# --------------------------------------------------------------- milestone
def git(*args):
    r = subprocess.run(["git", "-C", repo(), *args], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit(f"git {' '.join(args)} failed: {r.stderr.strip()}")
    return r.stdout.strip()


def words(p):
    with open(p, encoding="utf-8") as f:
        return f.read().split()


def base_words(script):
    with open(script, encoding="utf-8") as f:
        m = re.search(r'^BASE="([^"]*)"', f.read(), re.M)
    if not m:
        sys.exit(f"no BASE=\"...\" line in {tilde(script)}")
    return m.group(1).split()


def kept_args(cfg, st, c):
    """The stage's script is gone: its arguments as its milestone keeps them, only when the milestone's own checksum and the fixed start and end still fit."""
    name = "-" + cfg.get("folder_prefix", "") + st["milestone_name"] if st.get("milestone_name") else None
    mdir = milestones_dir()
    hits = [d for d in os.listdir(mdir) if re.fullmatch(r"\d+" + re.escape(name), d)] if name and os.path.isdir(mdir) else []
    if len(hits) != 1:
        sys.exit(f"REFUSED: {tilde(xp(st['script']))} is gone and no milestone keeps its arguments")
    p = os.path.join(mdir, hits[0], "boot-args.txt")
    try:
        with open(os.path.join(mdir, hits[0], "SHA256SUMS"), encoding="utf-8") as f:
            good = [ln.split()[0] for ln in f if ln.split()[1:] == ["boot-args.txt"]] == [sha256_file(p)]
        args = words(p)
    except OSError as e:
        sys.exit(f"REFUSED: {tilde(p)}: {e.strerror}")
    pre, suf = c["prefix"].split(), c["suffix"].split()
    if not good or args[:len(pre)] != pre or args[len(args) - len(suf):] != suf:
        sys.exit(f"REFUSED: {tilde(p)} does not fit its SHA256SUMS or the [cmdline] of stages.toml")
    print(f"note: {tilde(xp(st['script']))} is gone; the arguments are those of milestone {hits[0]}")
    return args


def cmd_milestone(a):
    cfg, st = stage_of(a.stage)
    name = st.get("milestone_name")
    if not name:
        sys.exit(f"REFUSED: stage {a.stage} has no milestone_name (it gets no milestone).")
    accepted = (a.accept_fail or "").strip()
    if a.accept_fail is not None and not accepted:
        sys.exit("REFUSED: --accept-fail needs a reason")
    sha, stamp = gate(a.stage, st, accepted)
    if stamp[1] == "PASS":
        accepted = ""   # nothing to accept
    skipped = chain_gate(a, cfg, st)
    image = xp(st["image"])
    full = read_stamp(image) if st.get("scoped") else None
    if st.get("scoped") and (full is None or full[0] != sha):
        sys.exit(f"REFUSED: {a.stage} judges a part of the boot; the full stage has no stamp for this image yet ({tilde(stamp_path(image))}). Check it first.")
    report = xp(st["report"])
    if not os.path.isfile(report):
        sys.exit(f"REFUSED: the report is missing: {tilde(report)}")
    logsrc = stamp[3]
    if not os.path.isfile(logsrc):
        sys.exit(f"REFUSED: the stamped log is missing: {tilde(logsrc)}")
    logsrc_dir = os.path.dirname(logsrc)
    for need_f in ("header.txt", "latest.txt", "msgbuf.txt", "slots.txt"):
        if not os.path.isfile(os.path.join(logsrc_dir, need_f)):
            sys.exit(f"REFUSED: {need_f} is missing next to the stamped log ({tilde(logsrc_dir)})")
    mdir = milestones_dir()
    readme = os.path.join(mdir, "README.md")
    if not os.path.isfile(readme):
        sys.exit(f"REFUSED: {tilde(readme)} not found")
    nums = [int(m.group(1)) for d in os.listdir(mdir) if os.path.isdir(os.path.join(mdir, d)) and (m := re.match(r"(\d+)-", d))]
    if not nums:
        sys.exit("REFUSED: no existing milestone to take boot-args.txt from")
    prefix = cfg.get("folder_prefix", "")
    suffix_name = prefix + name
    for d in os.listdir(mdir):
        if d == suffix_name or d.endswith("-" + suffix_name):
            sys.exit(f"REFUSED: the milestone folder already exists: {d}")
    folder = f"{max(nums) + 1:02d}-{suffix_name}"
    dest = os.path.join(mdir, folder)
    tag = f"milestone/{name}"
    if git("tag", "-l", tag):
        sys.exit(f"REFUSED: the tag {tag} already exists")
    commit = git("rev-parse", "HEAD")
    short = git("rev-parse", "--short=7", "HEAD")
    subject = git("log", "-1", "--format=%s", "HEAD")
    prev = os.path.join(mdir, sorted(d for d in os.listdir(mdir) if re.match(r"\d+-", d) and os.path.isdir(os.path.join(mdir, d)))[-1], "boot-args.txt")
    if not os.path.isfile(prev):
        sys.exit(f"REFUSED: the previous milestone has no boot-args.txt ({tilde(prev)})")
    pw = words(prev)
    try:
        # the image's own words start at msgbuf=1048576 (before amethyst-msgbuf-4m) or at sheng-crash-export= (after it)
        i_msg = next(i for i, w in enumerate(pw) if w == "msgbuf=1048576" or w.startswith("sheng-crash-export="))
        i_off = next(i for i, w in enumerate(pw) if w.startswith(("offline-apfs-load", "offline-owner-root-audit")))
    except (ValueError, StopIteration):
        sys.exit(f"REFUSED: {tilde(prev)} has no msgbuf=1048576 / sheng-crash-export= or offline-apfs-load / offline-owner-root-audit word")
    bootargs = " ".join(pw[:i_msg] + base_words(xp(st["script"])) + pw[i_off:]) + "\n"
    # A script word that still holds a shell variable (W4: amethyst-wifi-lc=$WIFI_LC) takes its value from the build log's own
    # "kernel args:" line, where it was expanded; refused if the log has no such key.
    if "$" in bootargs:
        blog = build_log_of(a.stage, st)
        built = []
        if os.path.isfile(blog):
            with open(blog, encoding="utf-8", errors="ignore") as f:
                built = [ln.split("kernel args: ", 1)[1].split() for ln in f if "kernel args: " in ln]
        vals = {w.split("=", 1)[0]: w for w in (built[-1] if built else []) if "=" in w}
        out = []
        for w in bootargs.split():
            if "$" in w:
                k = w.split("=", 1)[0]
                if k not in vals or "$" in vals[k]:
                    sys.exit(f"REFUSED: {w} is a shell variable and the build log {tilde(blog)} has no expanded {k}=")
                w = vals[k]
            out.append(w)
        bootargs = " ".join(out) + "\n"

    img_name = os.path.basename(image)
    rep_name = os.path.basename(report)
    untag = os.path.basename(logsrc_dir)
    logdst = os.path.join(dest, "log", untag)
    desc = a.desc.strip()
    md = (f"# {name}\n\n"
          f"NEVER DELETE. Part of ~/unixnu/milestones (see ../README.md).\n\n"
          f"- commit: {commit} ({subject})\n"
          f"- git tag: {tag}\n"
          f"- image: {img_name} (sha256 {sha})\n"
          f"- **The image contains the Apple trust bundle (and the packed data ramdisk) inside it: local keeping only, never share or upload it.**\n"
          f"- report: {rep_name}\n"
          + (f"- **the boot's check says FAIL, accepted by the owner: {accepted}**\n" if accepted else "")
          + (f"- **chain gate skipped: {skipped}**\n" if skipped else "") +
          f"- log: log/ (decoded text from {os.path.basename(xp(st['logdir']))})\n"
          f"- boot-args.txt: the kernel arguments of {os.path.basename(xp(st['script']))}\n\n"
          f"## Owner's description\n\n\"{desc}\"\n")
    if full:
        md += f"\n## Scope\n\nThis milestone is stage {a.stage} only. The full stage {full[2]} says **{full[1]}** for the same image ({full[4]}).\n"
    if st.get("not_tested"):
        md += "\n## NOT tested in this boot\n\n" + "".join(f"- {x}\n" for x in st["not_tested"])
    if st.get("known_issues"):
        md += "\n## Known issues\n\n" + "".join(f"- `{x}`: {why}\n" for x, why in st["known_issues"])
    msg = f"UniXNU amethyst milestone {name}. NEVER DELETE (record: ~/unixnu/milestones/{folder})."
    notes = [x for x in (f"check FAIL, accepted: {accepted}" if accepted else "", f"chain gate skipped: {skipped}" if skipped else "") if x]
    row = f"| {folder} | {short} | yes | yes |" + (f" {'; '.join(notes)} |" if notes else "")

    print(f"{'Applying' if a.apply else 'Dry run (use --apply to do it)'}: milestone {name}, folder {folder}, commit {short}")
    print(f"gate: {stamp[1]} stamp for sha256 {sha[:16]}.. matches the image" + (f"; FAIL ACCEPTED: {accepted}" if accepted else ""))

    def step(display, fn=None):
        print("+", tilde(display))
        if a.apply and fn:
            fn()

    def file_step(path, text):
        step(f"write {path}", lambda: _write(path, text))

    def _write(path, text):
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)

    def sh(cmd):
        # shell commands go through run() when applying (it prints the "+" line itself)
        if a.apply:
            run(cmd)
        else:
            print("+", tilde(cmd))

    def readme_row():
        with open(readme, encoding="utf-8") as f:
            lines = f.read().split("\n")
        last = max(i for i, ln in enumerate(lines) if ln.startswith("|"))
        lines.insert(last + 1, row)
        _write(readme, "\n".join(lines))

    def sums():
        out = []
        for root, _, files in os.walk(dest):
            for fn in files:
                p = os.path.join(root, fn)
                rel = os.path.relpath(p, dest)
                if rel != "SHA256SUMS":
                    out.append((rel, sha256_file(p)))
        _write(os.path.join(dest, "SHA256SUMS"), "".join(f"{h}  {r}\n" for r, h in sorted(out)))

    sh(f"chmod u+w {q(mdir)} {q(readme)}")
    try:
        sh(f"mkdir -p {q(logdst)}")
        sh(f"ln {q(image)} {q(os.path.join(dest, img_name))}")
        sh(f"cp {q(report)} {q(os.path.join(dest, rep_name))}")
        for fn in ("header.txt", "latest.txt"):
            sh(f"cp {q(os.path.join(logsrc_dir, fn))} {q(os.path.join(logdst, fn))}")
        for fn in ("msgbuf.txt", "slots.txt"):
            sh(f"gzip -9 -n < {q(os.path.join(logsrc_dir, fn))} > {q(os.path.join(logdst, fn + '.gz'))}")
        file_step(os.path.join(dest, "boot-args.txt"), bootargs)
        file_step(os.path.join(dest, "MILESTONE.md"), md)
        step(f"write {os.path.join(dest, 'SHA256SUMS')}   (sha256 of every file except itself, sorted)", sums)
        if a.apply:
            run(f"cd {q(dest)} && sha256sum -c SHA256SUMS")
        else:
            print("+", tilde(f"cd {q(dest)} && sha256sum -c SHA256SUMS"))
        step(f"append to {readme} after the table's last row: {row}", readme_row)
        sh(f"git -C {q(repo())} tag -a {q(tag)} -m {q(msg)}")
    finally:
        # always put the folder back to read-only, also after a failure
        if a.apply:
            if os.path.isdir(dest):
                run(f"find {q(dest)} -type f -exec chmod 444 {{}} + && find {q(dest)} -type d -exec chmod 555 {{}} +", check=False)
            run(f"chmod 444 {q(readme)} && chmod 555 {q(mdir)}", check=False)
        else:
            print("+", tilde(f"find {q(dest)} -type f -exec chmod 444 {{}} + && find {q(dest)} -type d -exec chmod 555 {{}} +"))
            print("+", tilde(f"chmod 444 {q(readme)} && chmod 555 {q(mdir)}"))
    print("--- MILESTONE.md would be:" if not a.apply else "--- MILESTONE.md:")
    print(md)
    print(f"--- boot-args.txt ({len(bootargs.strip())} bytes)")
    return 0


# ------------------------------------------------- test / ingest / replay-approve
LOGDIR = os.path.join(HERE, "log")
REPLAY = os.path.join(LOGDIR, "replay")


def cmd_test(a):
    """The host tests of the tier: the chain (check-gpu-chain.py --tier), then the replay suite. Both under nice 19 and ionice (the runners do that themselves)."""
    tier = "fast" if a.fast else "full"
    chain = [sys.executable, os.path.join(LOGDIR, "check-gpu-chain.py"), "--tier", tier] + (["--no-cache"] if a.no_cache else [])
    replay = [sys.executable, os.path.join(REPLAY, "check-gpu-replay.py")] + (["--no-cache"] if a.no_cache else [])
    if tier == "full" and not a.no_cache:
        print("note: a cached full run proves the cases, but only --full --no-cache writes a stamp the gate accepts", file=sys.stderr)
    cfg = load_stages()
    stage = a.stage or cfg.get("current") or ""
    env = dict(os.environ, AMETHYST_ADRENO_SRC=cfg.get(stage, {}).get("adreno_src") or cfg["adreno_src"],   # the tree the gate hashes
               UNIXNU_STAGE=stage)   # chaincache.py keeps this stage's latest run when it prunes
    diskguard.preflight("test")
    for c in (chain, replay):
        print("+", tilde(" ".join(shlex.quote(w) for w in c)), flush=True)
        rc = diskguard.run(c, "test", env=env)
        if rc:
            return rc
    return 0


def cmd_ingest(a):
    c = [sys.executable, os.path.join(REPLAY, "ingest.py"), a.logdir]
    print("+", tilde(" ".join(shlex.quote(w) for w in c)), flush=True)
    return subprocess.run(c).returncode


def cmd_replay_approve(a):
    """Only the owner runs this: a proposed scenario joins scenarios.toml (and from then on gates)."""
    src = a.file if os.path.isabs(a.file) or os.path.exists(a.file) else os.path.join(REPLAY, "proposed", a.file)
    if not os.path.isfile(src):
        sys.exit(f"REFUSED: no proposed scenario {a.file}")
    dest = os.path.join(REPLAY, "scenarios.toml")
    with open(src, encoding="utf-8") as f:
        text = f.read()
    tomllib.loads(text)   # a malformed proposal must not break scenarios.toml
    with open(dest, "a", encoding="utf-8") as f:
        f.write("\n" + text.rstrip("\n") + "\n")
    os.remove(src)
    print(f"approved: {tilde(src)} appended to {tilde(dest)} (it gates from now on; the tree hash changed, so the chain gate needs a new full run)")
    return 0


def cmd_chain_hash(a):
    cfg = load_stages()
    st = cfg.get(a.stage or cfg.get("current"), {})
    print(chain_tree_hash(cfg, st))
    return 0


# -------------------------------------------------------------------- push
def cmd_push(a):
    name = a.stage or cfg_current()
    _, st = stage_of(name)
    gate(name, st)
    script = os.path.join(repo(), "scripts", "push-progress.sh")
    print(f"gate: PASS stamp for {name} matches the image")
    if not a.apply:
        print("Dry run (use --apply to push). Would run:")
        print("+", tilde(f"{script} --dry-run"))
        print("+", tilde(script))
        return 0
    if run([script, "--dry-run"], check=False).returncode != 0:
        print("STOPPED: the push-progress.sh dry run did not exit 0; nothing was pushed.")
        return 1
    return run([script], check=False).returncode


def cfg_current():
    cur = load_stages().get("current")
    if not cur:
        sys.exit("stages.toml has no top-level current = \"...\"")
    return cur


# --------------------------------------------------------- pull / summary
def last(pattern, text):
    m = re.findall(pattern, text)
    return m[-1] if m else None


def crash_counts(names):
    """{process: count} from CrashReporter file names (Proc-2026-12-04-072605.ips)."""
    out = {}
    for n in names:
        b = os.path.basename(n)
        if not b.endswith(".ips"):
            continue
        m = re.match(r"(.+?)-\d{4}-\d\d-\d\d-", b)
        k = m.group(1) if m else b
        out[k] = out.get(k, 0) + 1
    return out


def fmt_counts(d):
    return ", ".join(f"{k} {v}" for k, v in sorted(d.items(), key=lambda kv: (-kv[1], kv[0]))) or "none"


def summarize(msgbuf, verdict=None, crashes=None):
    """The one-screen summary of one boot's msgbuf.txt (read only). crashes = the .ips paths of this pull (None: look in <log>/crashes)."""
    with open(msgbuf, encoding="utf-8", errors="ignore") as f:
        text = f.read()
    run_dir = os.path.dirname(os.path.abspath(msgbuf))
    rows = []
    # verdict (the check's, then the kernel's own line)
    kv = last(r"g7f1 verdict=(-?\d+) at (\d+) s \(served (\d+), switches (\d+), max ([\d.]+) C ([\d.]+) C\)", text)
    kern = f"g7f1 verdict={kv[0]} at {kv[1]} s" if kv else None
    if not kern:
        v = last(r"g7f0 verdict=(-?\d+)", text)
        kern = f"g7f1 verdict line absent (g7f0 verdict={v})" if v is not None else "no g7f0/g7f1 verdict line"
    rows.append(("verdict", (f"check {verdict}; " if verdict else "") + kern))
    # uptime and whether the msgbuf wrapped
    up = None
    hdr = os.path.join(run_dir, "header.txt")
    if os.path.isfile(hdr):
        up = last(r"(?m)^uptime_s=(\d+)$", open(hdr, encoding="utf-8", errors="ignore").read())
    full = msg_fill(run_dir)
    first = re.search(r"^\[\s*([\d.]+)\]", text, re.M)
    lastts = re.findall(r"^\[\s*([\d.]+)\]", text, re.M)
    span = f"msgbuf {float(first.group(1)):.0f}..{float(lastts[-1]):.0f} s" if first else "msgbuf has no timestamps"
    # Wrapped only when the copied text fills the message area (the kernel's 4 MiB default equals it since amethyst-msgbuf-4m): a kernel buffer that wrapped is
    # all text. A late first timestamp alone is not loss: the kernel's timestamps run ~95 s ahead of uptime on this board (G7f-1g boot 1:
    # first line at 95 s, 671456 of 1048576 bytes).
    if full and full[0] >= full[1]:
        span += " (WRAPPED: buffer full, the early boot is lost)"
    elif full:
        span += f" (not wrapped: {full[0]} of {full[1]} bytes)"
    elif first and float(first.group(1)) > 60:
        span += " (maybe wrapped: no header.txt sizes)"
    rows.append(("uptime", (f"{up} s, " if up else "") + span))
    # resprings = backboardd / SpringBoard exceptions (amethyst-exc), other exceptions, crash reports
    exc = re.findall(r"amethyst-exc: pid (\d+) \(([^)]+)\) exc \d+ codes \S+ \S+ sig (\d+)", text)
    def by_name(names):
        d = {}
        for n in names:
            d[n] = d.get(n, 0) + 1
        return d
    if crashes is None:
        root = os.path.dirname(run_dir)
        crashes = glob.glob(os.path.join(root, "crashes", "**", "*.ips"), recursive=True)
        where = "in crashes/ (all pulls into this folder)"
    else:
        where = "this pull"
    cc = crash_counts(crashes)
    # resprings: per process, the larger of its exception lines and its crash reports. An abort (SIGABRT, e.g. RenderBox's precondition)
    # leaves a crash report but no amethyst-exc line; a fault leaves both (counted once).
    resp = [(n, sg) for _, n, sg in exc if n in ("backboardd", "SpringBoard")]
    other = by_name(n for _, n, _ in exc if n not in ("backboardd", "SpringBoard"))
    per = {}
    for n in ("backboardd", "SpringBoard"):
        e = sum(1 for m, _ in resp if m == n)
        k = max(e, cc.get(n, 0) if where == "this pull" else 0)   # a shared crashes/ folder holds other pulls' reports too
        if k:
            per[n] = k
    rtext = str(sum(per.values()))
    if per:
        sigs = sorted({sg for _, sg in resp})
        extra = sum(per.values()) - len(resp)
        rtext += f" ({fmt_counts(per)}" + (f"; sig {','.join(sigs)}" if sigs else "") + (f"; {extra} from crash reports only" if extra else "") + ")"
    if other:
        rtext += f"; other exceptions: {fmt_counts(other)}"
    rows.append(("resprings", rtext))
    rows.append(("crash reports", f"{sum(cc.values())} {where}: {fmt_counts(cc)}"))
    # BB / SW (the end screen's line 2)
    rows.append(("BB/SW", f"BB {kv[2]} SW {kv[3]}" if kv else "n/a (no g7f1 verdict line)"))
    # map waits
    mw = last(r"g7f1f map waits (\d+) timed out (\d+) longest (\d+) ms; 1 ms slices timed out (\d+)", text)
    rows.append(("map waits", f"{mw[0]} waits, {mw[1]} timed out, longest {mw[2]} ms, {mw[3]} timed-out 1 ms slices" if mw else "n/a (no g7f1f map waits line)"))
    # temperatures
    t = []
    ts = last(r"g7d temp start sensor(\d+)=([\d.]+) C sensor(\d+)=([\d.]+) C", text)
    if ts:
        t.append(f"start {ts[1]}/{ts[3]} C")
    if kv:
        t.append(f"max {kv[4]}/{kv[5]} C")
    sc = last(r"g7f1 service (.+?) at (\d+) s \(.*?temps ([\d.]+) C ([\d.]+) C\)", text)
    if sc:
        t.append(f"service {sc[0]} at {sc[1]} s, {sc[2]}/{sc[3]} C")
    if "g7d NO TEMPERATURE" in text:
        t.append("NO TEMPERATURE (no hold)")
    rows.append(("temps", ", ".join(t) or "n/a (no g7d temp lines)"))
    # clock
    rc = last(r"AMETHYST RTC: epoch=(\d+) wall=(\d+) clock=(-?\d+) \((clock (?:not )?set)\) counter=(\d+) uptime_ms=(\d+)", text)
    if rc:
        epoch, wall, status = int(rc[0]), int(rc[1]), int(rc[2])
        how = {1: "stamped", 2: "offset"}.get(status, f"clock={status}")
        when = datetime.datetime.fromtimestamp(wall, datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC") if wall else "-"
        clk = f"{how}, {rc[3]}, wall {when} at {int(rc[5]) / 1000:.0f} s, counter {rc[4]}"
    else:
        clk = "n/a (no AMETHYST RTC epoch line)"
    if "below the learned floor" in text:
        clk += "; counter BELOW the learned floor (RTC restarted: boot stamped next)"
    rows.append(("clock", clk))
    print(f"--- summary: {tilde(msgbuf)}")
    for k, v in rows:
        print(f"  {k + ':':<15}{v}")
    return stamped(text)


def stamped(text):
    """True when the boot was stamped from the PC (rtc-learn.py can learn an offset from it)."""
    if re.search(r"AMETHYST RTC: learn amethyst-rtc-offset=\d{10}-\d{10}\n", text):
        return True
    rc = last(r"AMETHYST RTC: epoch=(\d+) wall=\d+ clock=(-?\d+) \(clock set\)", text)
    return bool(rc and int(rc[0]) and rc[1] == "1")


def pull_log_script():
    return xp(os.environ.get("UNIXNU_PULL_LOG", os.path.join(repo(), "scripts", "log", "pull-log.py")))


def new_run_dir(out):
    """The decoded folder of the log.bin this pull fetched: the <tag>-<boot_id> folder whose log.bin equals <out>/log.bin."""
    top = os.path.join(out, "log.bin")
    if not os.path.isfile(top):
        return None
    want = sha256_file(top)
    hits = [d for d in sorted(glob.glob(os.path.join(out, "*", "log.bin"))) if sha256_file(d) == want]
    return os.path.dirname(hits[-1]) if hits else None


def cmd_pull(a):
    _, st = stage_of(a.stage)
    out = xp(a.out) if a.out else xp(st.get("logdir", f"~/unixnu/logs/m5-gpu-{a.stage}"))
    script = pull_log_script()
    if not os.path.isfile(script):
        sys.exit(f"pull-log.py not found: {tilde(script)}")
    if os.path.isfile(os.path.join(out, "log.bin")):
        print(f"note: {tilde(out)} already holds a pull; pull-log.py replaces its log.bin/diag.bin, the earlier decoded folders stay")
    cmd = [sys.executable, script, "--out", out] + (["--serial", a.serial] if a.serial else [])
    print("+", tilde(" ".join(shlex.quote(w) for w in cmd)), flush=True)
    # pull-log.py runs unchanged (its own read-only, bounded-window checks); its output is shown and kept for the crash list
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    lines = []
    for ln in p.stdout:
        sys.stdout.write(ln)
        lines.append(ln.rstrip("\n"))
    rc = p.wait()
    if rc:
        print(f"STOPPED: pull-log.py exit code {rc}; nothing checked.")
        return rc
    crashes, in_diag = [], False
    for ln in lines:
        if ln.startswith("diag export:"):
            in_diag = True
            continue
        m = re.match(r"^  (\S+\.ips) \d+ bytes$", ln) if in_diag else None
        if m:
            crashes.append(m.group(1))
        elif in_diag and not ln.startswith("  "):
            in_diag = False
    run_dir = new_run_dir(out)
    if not run_dir:
        print(f"STOPPED: cannot tell which decoded folder in {tilde(out)} is this pull's; run: check {a.stage} <its msgbuf.txt>")
        return 1
    msgbuf = os.path.join(run_dir, "msgbuf.txt")
    if not os.path.isfile(msgbuf):
        extra = " (panic.txt is there: the boot panicked)" if os.path.isfile(os.path.join(run_dir, "panic.txt")) else ""
        print(f"STOPPED: no msgbuf.txt in {tilde(run_dir)}{extra}; nothing checked.")
        return 1
    print()
    crc = cmd_check(argparse.Namespace(stage=a.stage, log=msgbuf))
    verdict = {0: "PASS", 1: "FAIL", 3: "WRAPPED"}.get(crc, f"not run ({crc})")
    print()
    was_stamped = summarize(msgbuf, verdict, crashes)
    if was_stamped:
        print("\nstamped boot: learning the RTC offset" + (" (--no-rtc-save: shown only)" if a.no_rtc_save else ""))
        cmd = [sys.executable, os.path.join(repo(), "scripts", "log", "rtc-learn.py"), msgbuf] + ([] if a.no_rtc_save else ["--save"])
        if run(cmd, check=False).returncode:
            print("rtc-learn: nothing saved (see above)")
    return crc


def cmd_summary(a):
    summarize(find_msgbuf(a.log))
    return 0


# ---------------------------------------------------------------- rtc-learn
def cmd_rtc(a):
    need("python3")
    cmd = ["python3", os.path.join(repo(), "scripts", "log", "rtc-learn.py"), xp(a.log)]
    if a.apply:
        cmd.append("--save")
    else:
        print("(without --apply rtc-learn.py is itself a dry run: it shows the offset, saves nothing)")
    return run(cmd, check=False).returncode


# ----------------------------------------------------------------- cmdline
def cmd_cmdline(a):
    cfg, st = stage_of(a.stage)
    c = cfg.get("cmdline", {})
    warn, limit = c.get("warn", 980), c.get("limit", 1000)
    args = c["prefix"].split() + base_words(xp(st["script"])) + c["suffix"].split() if os.path.isfile(xp(st["script"])) else kept_args(cfg, st, c)
    # $WIFI_LC is the supplicant's 40-character code directory hash, filled in by the image script: count it at its real length
    line = " ".join(args).replace("$WIFI_LC", "0" * 40)
    n = len(line.encode())
    print(f"{a.stage}: {n} bytes ({len(args)} arguments, limit {limit})")
    print("longest arguments:")
    for w in sorted(args, key=len, reverse=True)[:3]:
        print(f"  {len(w):4}  {w}")
    blog = build_log_of(a.stage, st)
    try:
        with open(blog, encoding="utf-8", errors="ignore") as f:
            ours = [ln.split("kernel args: ", 1)[1].rstrip("\n") for ln in f if "kernel args: " in ln]
    except OSError:
        ours = []
    if ours:
        print(f"build log {tilde(blog)}: " + ("matches" if re.sub(r"(amethyst-wifi-lc=)[0-9a-f]{40}", r"\g<1>" + "0" * 40, ours[-1]) == line else f"DIFFERS ({len(ours[-1].encode())} bytes there)"))
    else:
        print(f"build log {tilde(blog)}: no 'kernel args: ' line to compare")
    if n > limit:
        print(f"ERROR: over {limit} bytes, DarwinBoot refuses it")
        return 1
    if n >= warn:
        print(f"WARNING: {limit - n} bytes left, at or above {warn}")
    return 0


# -------------------------------------------------------------------- main
def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("build", help="run the archive builder, then the image script")
    p.add_argument("stage"); p.add_argument("--apply", action="store_true", help="really build (default: print the commands)")
    p.set_defaults(fn=cmd_build)

    p = sub.add_parser("boot-cmd", help="print the boot command and the pull command (never runs them)")
    p.add_argument("stage")
    g = p.add_mutually_exclusive_group()
    g.add_argument("--stamped", action="store_true", help="boot-stamped.py (clock stamped from the PC)")
    g.add_argument("--offset", action="store_true", help="boot-stamped.py --offset (learned RTC offset)")
    skip = dict(metavar="REASON", default=None, help="go without the full --no-cache chain PASS stamp for this tree; the reason is printed and recorded")
    p.add_argument("--skip-chain-gate", **skip)
    p.set_defaults(fn=cmd_boot)

    p = sub.add_parser("check", help="check a pulled log against the stage's expect/forbid lines; record a stamp")
    p.add_argument("stage"); p.add_argument("log", help="pulled log folder (one untagged-*/msgbuf.txt) or a msgbuf.txt")
    p.set_defaults(fn=cmd_check)

    p = sub.add_parser("milestone", help="make the milestone folder, README row and tag (needs a PASS stamp)")
    p.add_argument("stage"); p.add_argument("desc", help="the owner's description")
    p.add_argument("--apply", action="store_true", help="really write the folder and the tag (default: print the plan)")
    p.add_argument("--accept-fail", metavar="REASON", default=None, help="the owner takes a boot whose check says FAIL; the reason is printed and recorded, the stamp stays FAIL")
    p.add_argument("--skip-chain-gate", **skip)
    p.set_defaults(fn=cmd_milestone)

    p = sub.add_parser("test", help="the host tests: check-gpu-chain.py at a tier, then check-gpu-replay.py")
    g = p.add_mutually_exclusive_group()
    g.add_argument("--fast", action="store_true", help="only what the changed files call for (testselect.py)")
    g.add_argument("--full", action="store_true", help="everything (the default)")
    p.add_argument("--no-cache", action="store_true", help="really run everything (the gate stamp needs this; refuses a busy host)")
    p.add_argument("--stage", help="whose adreno_src to test (default: stages.toml current)")
    p.set_defaults(fn=cmd_test)

    p = sub.add_parser("ingest", help="add a pulled log to the replay corpus and propose scenarios for new failure shapes")
    p.add_argument("logdir"); p.set_defaults(fn=cmd_ingest)

    p = sub.add_parser("replay-approve", help="move a proposed scenario into scenarios.toml (the owner approves)")
    p.add_argument("file"); p.set_defaults(fn=cmd_replay_approve)

    p = sub.add_parser("chain-hash", help="print the tree hash of the chain gate")
    p.add_argument("--stage"); p.set_defaults(fn=cmd_chain_hash)

    p = sub.add_parser("push", help="push-progress.sh (needs a PASS stamp); never forces")
    p.add_argument("--stage", help="default: stages.toml current"); p.add_argument("--apply", action="store_true")
    p.set_defaults(fn=cmd_push)

    p = sub.add_parser("pull", help="pull-log.py (owner runs it: adb, read only), then check and the one-screen summary; rtc-learn --save after a stamped boot")
    p.add_argument("stage"); p.add_argument("--out", help="default: the stage's logdir (~/unixnu/logs/m5-gpu-<stage>)")
    p.add_argument("--serial", help="adb serial, passed to pull-log.py")
    p.add_argument("--no-rtc-save", action="store_true", help="after a stamped boot, show the learned offset without saving it")
    p.set_defaults(fn=cmd_pull)

    p = sub.add_parser("summary", help="the one-screen summary of a pulled log (read only, no stamp)")
    p.add_argument("log", help="pulled log folder (one untagged-*/msgbuf.txt) or a msgbuf.txt")
    p.set_defaults(fn=cmd_summary)

    p = sub.add_parser("rtc-learn", help="run rtc-learn.py on a log (--save only with --apply)")
    p.add_argument("log"); p.add_argument("--apply", action="store_true", help="add --save")
    p.set_defaults(fn=cmd_rtc)

    p = sub.add_parser("cmdline", help="size of the kernel command line the image gets")
    p.add_argument("stage")
    p.set_defaults(fn=cmd_cmdline)

    a = ap.parse_args()
    sys.exit(a.fn(a))


if __name__ == "__main__":
    main()
