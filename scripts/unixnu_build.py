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
  boot-cmd <stage> [--stamped|--offset]   print the boot command and the pull command
  check <stage> <log>            the log folder (or msgbuf.txt) against the stage's expect/forbid lines;
                                 PASS or FAIL (exit 0 / 1), recorded as a stamp next to the image's sha256
  milestone <stage> "<desc>" [--apply]    only after a PASS stamp for this exact image
  push [--stage S] [--apply]     push-progress.sh --dry-run, then the real push (same PASS gate)
  rtc-learn <log> [--apply]      rtc-learn.py (--save only with --apply)
  cmdline <stage>                kernel command line size (warn at 980, error over 1000)
"""
import argparse, datetime, glob, hashlib, os, re, shlex, shutil, subprocess, sys
import tomllib

HOME = os.path.expanduser("~")
HERE = os.path.dirname(os.path.abspath(__file__))


# ----------------------------------------------------------------- helpers
def tilde(s):
    """Show paths with ~ for $HOME (display only)."""
    return str(s).replace(HOME, "~") if HOME and HOME != "/" else str(s)


def run(cmd, check=True):
    print("+", tilde(cmd if isinstance(cmd, str) else " ".join(cmd)))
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


def stamp_path(image):
    return os.path.join(checks_dir(), os.path.basename(image) + ".check")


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


def read_stamp(image):
    """(sha, status, stage, log, time) of the last stamp line, or None."""
    try:
        with open(stamp_path(image), encoding="utf-8") as f:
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


def gate(name, st):
    """Refuse (exit 1) unless the image's stamp says PASS for exactly this image. Returns (sha, stamp)."""
    image = xp(st["image"])
    if not os.path.isfile(image):
        sys.exit(f"REFUSED: the image of {name} is missing: {tilde(image)}")
    stamp = read_stamp(image)
    if stamp is None:
        sys.exit(f"REFUSED: no check stamp for {name} ({tilde(stamp_path(image))}). Run: check {name} <log> first.")
    sha = sha256_file(image)
    if stamp[1] != "PASS":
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
    for c in [c for c in (c1, c2) if c]:
        rc = run(c, check=False).returncode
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
    _, st = stage_of(a.stage)
    image = tilde(xp(st["image"]))
    tool = f"python3 ~/unixnu/UniXNU-amethyst/scripts/log/boot-stamped.py {image}"
    mode = "stamped" if a.stamped else "offset" if a.offset else st.get("boot", "stamped")
    if mode == "plain":
        print(f"fastboot boot {image}")
    elif mode == "offset":
        print(tool + " --offset")
    else:
        print(tool)
    print(f"cd ~/unixnu/UniXNU-amethyst && python3 scripts/log/pull-log.py --out {tilde(xp(st['logdir']))}")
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


def cmd_check(a):
    _, st = stage_of(a.stage)
    image = xp(st["image"])
    if not os.path.isfile(image):
        print(f"The image of {a.stage} is missing ({tilde(image)}); check needs its sha256. Nothing checked.")
        return 2
    msgbuf = find_msgbuf(a.log)
    with open(msgbuf, encoding="utf-8", errors="ignore") as f:
        text = f.read()
    ok = True
    rows = []
    for line in st.get("expect", []):
        hit = line in text
        ok &= hit
        rows.append((line, "found" if hit else "MISSING"))
    for line in st.get("forbid", []):
        hit = line in text
        ok &= not hit
        rows.append((line, "present-forbidden" if hit else "absent (good)"))
    # G7f-1d: slot_expect / slot_forbid are matched against slots.txt next to the msgbuf (the 2 s slot rounds keep them when the msgbuf wraps)
    if st.get("slot_expect") or st.get("slot_forbid"):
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
    print(f"stage {a.stage}, log {tilde(msgbuf)}")
    w = min(max(len(r[0]) for r in rows) if rows else 10, 90)
    for line, res in rows:
        print(f"  {line[:90]:<{w}}  {res}")
    verdict = "PASS" if ok else "FAIL"
    print(verdict)
    sha = sha256_file(image)
    os.makedirs(checks_dir(), exist_ok=True)
    sp = stamp_path(image)
    with open(sp, "w", encoding="utf-8") as f:
        f.write(f"{sha} {verdict} {a.stage} {os.path.abspath(msgbuf)} {utcnow()}\n")
    print(f"stamp: {tilde(sp)}")
    return 0 if ok else 1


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


def cmd_milestone(a):
    cfg, st = stage_of(a.stage)
    name = st.get("milestone_name")
    if not name:
        sys.exit(f"REFUSED: stage {a.stage} has no milestone_name (it gets no milestone).")
    sha, stamp = gate(a.stage, st)
    image = xp(st["image"])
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
        i_msg = pw.index("msgbuf=1048576")
        i_off = next(i for i, w in enumerate(pw) if w.startswith(("offline-apfs-load", "offline-owner-root-audit")))
    except (ValueError, StopIteration):
        sys.exit(f"REFUSED: {tilde(prev)} has no msgbuf=1048576 or offline-apfs-load / offline-owner-root-audit word")
    bootargs = " ".join(pw[:i_msg] + base_words(xp(st["script"])) + pw[i_off:]) + "\n"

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
          f"- log: log/ (decoded text from {os.path.basename(xp(st['logdir']))})\n"
          f"- boot-args.txt: the kernel arguments of {os.path.basename(xp(st['script']))}\n\n"
          f"## Owner's description\n\n\"{desc}\"\n")
    msg = f"UniXNU amethyst milestone {name}. NEVER DELETE (record: ~/unixnu/milestones/{folder})."
    row = f"| {folder} | {short} | yes | yes |"

    print(f"{'Applying' if a.apply else 'Dry run (use --apply to do it)'}: milestone {name}, folder {folder}, commit {short}")
    print(f"gate: PASS stamp for sha256 {sha[:16]}.. matches the image")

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
    args = c["prefix"].split() + base_words(xp(st["script"])) + c["suffix"].split()
    line = " ".join(args)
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
        print(f"build log {tilde(blog)}: " + ("matches" if ours[-1] == line else f"DIFFERS ({len(ours[-1].encode())} bytes there)"))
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
    p.set_defaults(fn=cmd_boot)

    p = sub.add_parser("check", help="check a pulled log against the stage's expect/forbid lines; record a stamp")
    p.add_argument("stage"); p.add_argument("log", help="pulled log folder (one untagged-*/msgbuf.txt) or a msgbuf.txt")
    p.set_defaults(fn=cmd_check)

    p = sub.add_parser("milestone", help="make the milestone folder, README row and tag (needs a PASS stamp)")
    p.add_argument("stage"); p.add_argument("desc", help="the owner's description")
    p.add_argument("--apply", action="store_true", help="really write the folder and the tag (default: print the plan)")
    p.set_defaults(fn=cmd_milestone)

    p = sub.add_parser("push", help="push-progress.sh (needs a PASS stamp); never forces")
    p.add_argument("--stage", help="default: stages.toml current"); p.add_argument("--apply", action="store_true")
    p.set_defaults(fn=cmd_push)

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
