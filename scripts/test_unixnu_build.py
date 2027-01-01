#!/usr/bin/env python3
"""Tests for unixnu_build.py. Run: python3 -I scripts/test_unixnu_build.py

Uses subprocess on the CLI. Every stamp and scratch file goes under the scratch folder (env UNIXNU_TEST_SCRATCH);
the real ~/unixnu is only read (images are hashed, logs read), except that the g7d2 image and log are never touched.
Milestone, push and build run only against a fake world (fake image, stages file, milestones folder, git repo)."""
import hashlib, json, os, shutil, stat, subprocess, sys, tempfile, unittest, warnings

warnings.simplefilter("ignore", ResourceWarning)   # the tests read small files with open().read()

HERE = os.path.dirname(os.path.abspath(__file__))
CLI = os.path.join(HERE, "unixnu_build.py")
HOME = os.path.expanduser("~")
SCRATCH = os.environ.get("UNIXNU_TEST_SCRATCH", "/tmp/claude-1000/-home-TheTechGuy69/7c8ea624-60b0-4fc9-85cb-73af9c9091f6/scratchpad/ub")
REAL_LOGS = os.path.join(HOME, "unixnu", "logs")
REAL_MS = os.path.join(HOME, "unixnu", "milestones")
REAL_REPO = os.path.join(HOME, "unixnu", "UniXNU-amethyst")


def cli(*args, env=None):
    e = dict(os.environ)
    e["UNIXNU_NO_INGEST"] = "1"   # `check` would feed the replay corpus of the real tree
    e.update(env or {})
    return subprocess.run([sys.executable, "-I", CLI, *args], capture_output=True, text=True, env=e)


def real_ok(*paths):
    return all(os.path.exists(p) for p in paths)


def git_tags():
    return subprocess.run(["git", "-C", REAL_REPO, "tag", "-l"], capture_output=True, text=True).stdout


class RealStages(unittest.TestCase):
    """Real logs, real images (read only), stamps in the scratch folder. Never g7d2."""

    @classmethod
    def setUpClass(cls):
        os.makedirs(SCRATCH, exist_ok=True)
        cls.checks = tempfile.mkdtemp(dir=SCRATCH, prefix="checks-")
        cls.env = {"UNIXNU_CHECKS": cls.checks}

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.checks, ignore_errors=True)

    def check(self, stage):
        log = os.path.join(REAL_LOGS, f"m5-gpu-{stage}")
        img = os.path.join(HOME, "unixnu", f"boot-m5-{stage}-2.img")
        if not real_ok(log, img):
            self.skipTest(f"{stage}: image or log not present")
        return cli("check", stage, log, env=self.env)

    def test_g6c_fails(self):
        r = self.check("g6c")
        self.assertEqual(r.returncode, 1, r.stdout)
        self.assertIn("MISSING", r.stdout)
        self.assertIn("FAIL", r.stdout)
        stamp = open(os.path.join(self.checks, "boot-m5-g6c-2.img.check")).read()
        self.assertIn(" FAIL g6c ", stamp)

    def _passes(self, stage):
        r = self.check(stage)
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("PASS", r.stdout)
        self.assertNotIn("MISSING", r.stdout)
        stamp = open(os.path.join(self.checks, f"boot-m5-{stage}-2.img.check")).read()
        self.assertRegex(stamp, rf"^[0-9a-f]{{64}} PASS {stage} \S+ \d{{4}}-\d\d-\d\dT\d\d:\d\d:\d\dZ\n$")

    def test_g6d_passes(self): self._passes("g6d")
    def test_g7a_passes(self): self._passes("g7a")
    def test_g7b_passes(self): self._passes("g7b")
    def test_g7c_passes(self): self._passes("g7c")
    def test_g7d1_passes(self): self._passes("g7d1")

    def test_cmdline_sizes_and_build_logs(self):
        for stage, size, script in (("g7d1", 987, False), ("g7d2", 998, False), ("g7d3", 842, True), ("g7f2k", 995, True), ("g8d2", 992, True)):
            r = cli("cmdline", stage)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn(f"{stage}: {size} bytes", r.stdout)
            (self.assertIn if size >= 980 else self.assertNotIn)("WARNING", r.stdout)
            if script:   # put together from the script, not taken from a milestone (the folders verify-g7d1 and -g7d2 are gone)
                self.assertNotIn("is gone", r.stdout)
                self.assertIn("matches", r.stdout)
                self.assertNotIn("DIFFERS", r.stdout)
            if os.path.exists(os.path.join(HOME, "unixnu", f"log-m5-{stage}-2-build.log")):
                self.assertIn("matches", r.stdout)
                self.assertNotIn("DIFFERS", r.stdout)

    def test_boot_cmd(self):
        r = cli("boot-cmd", "g7d2", "--offset", "--skip-chain-gate", "test")
        self.assertEqual(r.stdout.splitlines(), [
            "python3 ~/unixnu/UniXNU-amethyst/scripts/log/boot-stamped.py ~/unixnu/boot-m5-g7d2-2.img --offset",
            "cd ~/unixnu/UniXNU-amethyst && python3 scripts/unixnu_build.py pull g7d2"])
        r = cli("boot-cmd", "g7d2", "--skip-chain-gate", "test")
        self.assertEqual(r.stdout.splitlines()[0], "python3 ~/unixnu/UniXNU-amethyst/scripts/log/boot-stamped.py ~/unixnu/boot-m5-g7d2-2.img")
        r = cli("boot-cmd", "g7b", "--skip-chain-gate", "test")
        self.assertEqual(r.stdout.splitlines()[0], "fastboot boot ~/unixnu/boot-m5-g7b-2.img")
        r = cli("boot-cmd", "g7b", "--stamped", "--skip-chain-gate", "test")
        self.assertTrue(r.stdout.startswith("python3 ~/unixnu/UniXNU-amethyst/scripts/log/boot-stamped.py ~/unixnu/boot-m5-g7b-2.img\n"))

    def test_real_milestone_dry_run_changes_nothing(self):
        """g7d1 is already a milestone: the gate passes (valid stamp) and the folder check refuses. Nothing changes."""
        r = self.check("g7d1")
        if r.returncode != 0:
            self.skipTest("g7d1 did not pass")
        mt, tags = os.stat(REAL_MS).st_mtime_ns, git_tags()
        listing = sorted(os.listdir(REAL_MS))
        r = cli("milestone", "g7d1", "test description", "--skip-chain-gate", "test", env=self.env)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("already exists", r.stdout + r.stderr)
        self.assertEqual(os.stat(REAL_MS).st_mtime_ns, mt)
        self.assertEqual(sorted(os.listdir(REAL_MS)), listing)
        self.assertEqual(git_tags(), tags)

    def test_real_gate_without_stamp(self):
        empty = tempfile.mkdtemp(dir=SCRATCH, prefix="nostamp-")
        try:
            tags, mt = git_tags(), os.stat(REAL_MS).st_mtime_ns
            for args in (("milestone", "g7d1", "x"), ("push", "--stage", "g7d1")):
                r = cli(*args, env={"UNIXNU_CHECKS": empty})
                self.assertEqual(r.returncode, 1)
                self.assertIn("REFUSED", r.stdout + r.stderr)
            self.assertEqual(git_tags(), tags)
            self.assertEqual(os.stat(REAL_MS).st_mtime_ns, mt)
        finally:
            shutil.rmtree(empty, ignore_errors=True)

    def test_real_build_and_push_dry_run_only_print(self):
        r = cli("build", "g7d1")
        self.assertEqual(r.returncode, 0)
        self.assertIn("Dry run", r.stdout)
        self.assertIn("build-gpu-g7d1.py", r.stdout)
        self.assertIn("verify-g7d1/archive-build.log 2>&1", r.stdout)
        self.assertIn("build-g7d1.sh", r.stdout)
        r = cli("check", "g7d1", "/nonexistent-log-for-test", env=self.env)
        self.assertNotEqual(r.returncode, 0)


class RespringCount(unittest.TestCase):
    """W4b: a SpringBoard abort (SIGABRT: a crash report, no amethyst-exc line) is a respring; a fault with both counts once."""
    def run_summary(self, msg, crashes):
        import contextlib, importlib.util, io
        spec = importlib.util.spec_from_file_location("ub", os.path.join(os.path.dirname(os.path.abspath(__file__)), "unixnu_build.py"))
        ub = importlib.util.module_from_spec(spec); spec.loader.exec_module(ub)
        d = tempfile.mkdtemp(); m = os.path.join(d, "msgbuf.txt")
        with open(m, "w") as f: f.write(msg)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            ub.summarize(m, "FAIL", crashes)
        shutil.rmtree(d)
        return out.getvalue()

    def test_abort_counts(self):
        o = self.run_summary("[ 1.0]: hello\n", ["/x/mobile/SpringBoard-2026-12-11-041816.ips", "/x/mobile/SiriSearchFeedback-2026-12-11-041846.ips"])
        self.assertIn("resprings:     1 (SpringBoard 1; 1 from crash reports only)", o)

    def test_fault_counted_once(self):
        msg = "[ 2.0]: amethyst-exc: pid 27 (SpringBoard) exc 1 codes 0x1 0x0 sig 11\n"
        o = self.run_summary(msg, ["/x/mobile/SpringBoard-2026-12-11-041816.ips"])
        self.assertIn("resprings:     1 (SpringBoard 1; sig 11)", o)

    def test_two_aborts_and_backboardd_fault(self):
        msg = "[ 2.0]: amethyst-exc: pid 30 (backboardd) exc 1 codes 0x1 0x0 sig 11\n"
        o = self.run_summary(msg, ["/x/SpringBoard-2026-12-11-041816.ips", "/x/SpringBoard-2026-12-11-041916.ips", "/x/backboardd-2026-12-11-041816.ips"])
        self.assertIn("resprings:     3 (SpringBoard 2, backboardd 1; sig 11; 2 from crash reports only)", o)

    def test_no_crashes(self):
        self.assertIn("resprings:     0\n", self.run_summary("[ 1.0]: hello\n", []))


class FakeWorld(unittest.TestCase):
    """Fake image, stages file, milestones folder and git repo, all in the scratch folder."""

    def setUp(self):
        os.makedirs(SCRATCH, exist_ok=True)
        self.w = tempfile.mkdtemp(dir=SCRATCH, prefix="world-")
        w = self.w
        self.image = os.path.join(w, "boot-fk.img")
        with open(self.image, "wb") as f:
            f.write(b"fake image\n" * 100)
        os.chmod(self.image, 0o444)
        self.report = os.path.join(w, "REPORT-fk.md")
        open(self.report, "w").write("# report\n")
        self.script = os.path.join(w, "build-fk.sh")
        open(self.script, "w").write('#!/bin/bash\nBASE="msgbuf=1048576 a=1 b=2"\n'
                                     f'echo script ran > {w}/script-ran\n'
                                     f'echo "== kernel args: -v pre msgbuf=1048576 a=1 b=2 suf=1" > {w}/fk-build.log\n')
        os.chmod(self.script, 0o755)
        open(os.path.join(w, "fk-build.log"), "w").write("== kernel args: -v pre msgbuf=1048576 a=1 b=2 suf=1\n")
        self.logdir = os.path.join(w, "logs", "fk")
        self.untag = os.path.join(self.logdir, "untagged-abc123")
        os.makedirs(self.untag)
        for n in ("header.txt", "latest.txt", "slots.txt"):
            open(os.path.join(self.untag, n), "w").write(f"{n}\n")
        open(os.path.join(self.untag, "msgbuf.txt"), "w").write("line one\nall good\nthe end\n")
        # git repo with the fake push script and builder
        self.repo = os.path.join(w, "repo")
        os.makedirs(os.path.join(self.repo, "scripts", "log"))
        subprocess.run(["git", "init", "-q", self.repo], check=True)
        subprocess.run(["git", "-C", self.repo, "-c", "user.name=t", "-c", "user.email=t@example.invalid",
                        "commit", "-q", "--allow-empty", "-m", "fake first commit"], check=True)
        self.mark = os.path.join(w, "push-mark")
        push = os.path.join(self.repo, "scripts", "push-progress.sh")
        open(push, "w").write(f'#!/bin/bash\necho "$@" >> {self.mark}\nexit ${{FAKE_PUSH_RC:-0}}\n')
        os.chmod(push, 0o755)
        open(os.path.join(self.repo, "scripts", "log", "build-gpu-fk.py"), "w").write(
            f'open("{w}/builder-ran", "w").write("x")\nprint("builder out")\n')
        # milestones
        self.ms = os.path.join(w, "milestones")
        os.makedirs(os.path.join(self.ms, "36-gpu-prev"))
        open(os.path.join(self.ms, "36-gpu-prev", "boot-args.txt"), "w").write(
            "-v pre msgbuf=1048576 old=1 offline-apfs-load=1 offline-owner-root-audit=1\n")
        open(os.path.join(self.ms, "README.md"), "w").write(
            "# milestones\n\n| folder | commit | image | log |\n|---|---|---|---|\n| 36-gpu-prev | abc1234 | yes | yes |\n\nfooter text\n")
        self.gpu_src = os.path.join(w, "gpusrc")   # the chain gate's driver tree
        os.makedirs(os.path.join(self.gpu_src, "fake-tree"))
        open(os.path.join(self.gpu_src, "fake-tree", "a.cpp"), "w").write("int a;\n")
        self.stages = os.path.join(w, "stages.toml")
        long_script = os.path.join(w, "build-long.sh")
        open(long_script, "w").write('BASE="' + " ".join(f"arg{i:03d}=1" for i in range(120)) + '"\n')
        open(self.stages, "w").write(f'''current = "fk"
folder_prefix = "gpu-"
adreno_src = "fake-tree"
[cmdline]
prefix = "-v pre"
suffix = "suf=1"
warn = 980
limit = 1000
[fk]
builder = "scripts/log/build-gpu-fk.py"
script = "{self.script}"
archive_log = "{w}/archive.log"
build_log = "{w}/fk-build.log"
image = "{self.image}"
logdir = "{self.logdir}"
report = "{self.report}"
milestone_name = "fk-test"
boot = "offset"
expect = ["line one", "all good"]
forbid = ["panic(", " STOP"]
[nomile]
builder = "x"
script = "{self.script}"
archive_log = "{w}/a2.log"
image = "{self.image}"
logdir = "{self.logdir}"
report = "{self.report}"
boot = "plain"
expect = []
forbid = []
[noimg]
builder = "x"
script = "{self.script}"
archive_log = "{w}/a3.log"
image = "{w}/missing.img"
logdir = "{self.logdir}"
report = "{self.report}"
boot = "plain"
expect = []
forbid = []
[long]
builder = "x"
script = "{long_script}"
archive_log = "{w}/a4.log"
image = "{self.image}"
logdir = "{self.logdir}"
report = "{self.report}"
boot = "plain"
expect = []
forbid = []
''')
        self.env = {"UNIXNU_STAGES": self.stages, "UNIXNU_CHECKS": os.path.join(w, "checks"),
                    "UNIXNU_MILESTONES": self.ms, "UNIXNU_REPO": self.repo, "UNIXNU_GPU_SRC": self.gpu_src}
        os.chmod(self.ms, 0o555)
        os.chmod(os.path.join(self.ms, "README.md"), 0o444)

    def tearDown(self):
        subprocess.run(["chmod", "-R", "u+w", self.w])
        shutil.rmtree(self.w, ignore_errors=True)

    def c(self, *a, env=None):
        e = dict(self.env)
        e.update(env or {})
        return cli(*a, env=e)

    def tree(self):
        return sorted(os.path.join(r, n) for r, ds, fs in os.walk(self.ms) for n in ds + fs)

    def repo_tags(self):
        return subprocess.run(["git", "-C", self.repo, "tag", "-l"], capture_output=True, text=True).stdout

    def chain_stamp(self, status="PASS", cache="off", tier="full", h=None):
        """The chain gate's stamp for the fake world's tree, as check-gpu-chain.py writes it."""
        h = h or self.c("chain-hash").stdout.strip()
        os.makedirs(os.path.join(self.w, "checks"), exist_ok=True)
        with open(os.path.join(self.w, "checks", f"chain-full-{h}.json"), "w") as f:
            json.dump({"treehash": h, "status": status, "cache": cache, "tier": tier}, f)
        return h

    def stamp_file(self):
        return os.path.join(self.w, "checks", "boot-fk.img.check")

    # ---- check
    def test_check_pass_fail_and_missing_image(self):
        r = self.c("check", "fk", self.logdir)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("PASS", r.stdout)
        self.assertIn(" PASS fk ", open(self.stamp_file()).read())
        # a log with a forbidden line fails and records FAIL
        open(os.path.join(self.untag, "msgbuf.txt"), "a").write("x panic( y\n")
        r = self.c("check", "fk", os.path.join(self.untag, "msgbuf.txt"))
        self.assertEqual(r.returncode, 1)
        self.assertIn("present-forbidden", r.stdout)
        self.assertIn(" FAIL fk ", open(self.stamp_file()).read())
        r = self.c("check", "noimg", self.logdir)
        self.assertEqual(r.returncode, 2)
        self.assertIn("missing", r.stdout)

    def test_archived_image(self):
        # an image deleted on purpose (archived-images.txt): check judges the log, says ARCHIVED and leaves the old stamp alone;
        # boot-cmd, milestone and push refuse with ARCHIVED; an unlisted missing image is still "missing"
        sha = "ab" * 32
        lst = os.path.join(self.w, "archived-images.txt")
        open(lst, "w").write(f"# comment\n{sha}  boot-fk.img\n")
        self.env["UNIXNU_ARCHIVED"] = lst
        r = self.c("check", "fk", self.logdir)          # still on disk: judged by its own bytes, not archived
        self.assertNotIn("ARCHIVED", r.stdout)
        before = open(self.stamp_file()).read()
        self.assertNotIn(sha, before)
        os.chmod(self.image, 0o644)
        os.remove(self.image)
        r = self.c("check", "fk", self.logdir)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("ARCHIVED", r.stdout)
        self.assertIn("PASS", r.stdout)
        self.assertEqual(open(self.stamp_file()).read(), before)
        for cmd in (("boot-cmd", "fk"), ("milestone", "fk", "x"), ("push", "--stage", "fk")):
            r = self.c(*cmd)
            self.assertEqual(r.returncode, 1, cmd)
            self.assertIn("ARCHIVED", r.stdout + r.stderr, cmd)
            self.assertNotIn("Traceback", r.stderr)
        r = self.c("check", "noimg", self.logdir)
        self.assertEqual(r.returncode, 2)
        self.assertIn("missing", r.stdout)

    def test_check_wrapped_msgbuf(self):
        # W2c: an expect row missing while the msgbuf wrapped (msg_bytes fills msg_blocks) is LOST, not judged: verdict WRAPPED, exit 3
        mb = os.path.join(self.untag, "msgbuf.txt")
        hdr = os.path.join(self.untag, "header.txt")
        open(mb, "w").write("all good\nthe end\n")   # "line one" (the early boot) is gone
        r = self.c("check", "fk", self.logdir)
        self.assertEqual(r.returncode, 1, r.stdout)   # no header: a plain FAIL
        self.assertIn("MISSING", r.stdout)
        open(hdr, "w").write("uptime_s=500\nmsg_blocks=1024\nmsg_bytes=1000000\n")
        self.assertEqual(self.c("check", "fk", self.logdir).returncode, 1)   # not full: still a FAIL
        open(hdr, "w").write("uptime_s=500\nmsg_blocks=1024\nmsg_bytes=4194304\n")
        r = self.c("check", "fk", self.logdir)
        self.assertEqual(r.returncode, 3, r.stdout)
        self.assertIn("LOST (msgbuf wrapped)", r.stdout)
        self.assertIn("1 expected rows not judged", r.stdout)
        self.assertIn(" WRAPPED fk ", open(self.stamp_file()).read())
        open(mb, "a").write("x panic( y\n")   # a forbidden row still fails
        r = self.c("check", "fk", self.logdir)
        self.assertEqual(r.returncode, 1)
        self.assertIn(" FAIL fk ", open(self.stamp_file()).read())
        open(mb, "w").write("line one\nall good\n")   # nothing lost: PASS though full
        self.assertEqual(self.c("check", "fk", self.logdir).returncode, 0)

    def test_check_slot_last_re(self):
        # G7f-1i: slot_last_re matches only the last slot block (an early "FW n 0 " no longer fails a stage)
        st = open(self.stages).read().replace('[fk]\n', '[fk]\nslot_last_re = ["^FW n [1-9][0-9]* .* refused 0$"]\n', 1)
        open(self.stages, "w").write(st)
        slots = os.path.join(self.untag, "slots.txt")
        open(slots, "w").write("#slot 0 t=0s tag=\nFW n 0 waited 0 refused 0\n#slot 1 t=2s tag=\nFW n 7 waited 3 queued 1 refused 0\n")
        r = self.c("check", "fk", self.logdir)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("last slot: ", r.stdout)
        open(slots, "a").write("#slot 2 t=4s tag=\nFW n 9 waited 3 queued 1 refused 1\n")
        r = self.c("check", "fk", self.logdir)
        self.assertEqual(r.returncode, 1)
        self.assertIn("MISSING", r.stdout)
        open(slots, "w").write("#slot 0 t=0s tag=\nFW n 0 waited 0 refused 0\n")
        self.assertEqual(self.c("check", "fk", self.logdir).returncode, 1)

    def test_check_expect_re(self):
        t = open(self.stages).read().replace('expect = ["line one", "all good"]', """expect = ["line one"]\nexpect_re = ['joined at \\+([0-9]{1,3}|[1-4][0-9]{3}) ms']""", 1)
        open(self.stages, "w").write(t)
        for ms, rc in ((400, 0), (4999, 0), (5000, 1), (20512, 1)):
            open(os.path.join(self.untag, "msgbuf.txt"), "w").write(f"line one\njoined at +{ms} ms\n")
            self.assertEqual(self.c("check", "fk", self.logdir).returncode, rc, ms)

    def test_check_frames_shown(self):
        """gr2e: counted frames decide, "presenter on" does not"""
        t = open(self.stages).read().replace('expect = ["line one", "all good"]', 'expect = ["line one"]\nframes_shown = {min_rows = 5, busy = 60, gpu_share = 90}', 1)
        open(self.stages, "w").write(t)
        ok = [(0, 5), (900, 20), (800, 9), (0, 0), (700, 3), (600, 1)]
        def log(rows, form):
            out, g, c = "line one\n", 0, 0
            for i, (dg, dc) in enumerate(rows):
                g += dg; c += dc; t = 60 * (i + 1)
                out += f"[g8o] t={t} s presenter on: switched off 0 times\n"
                out += (f"[g8e] t={t} s frames shown in 60000 ms: GPU +{dg} CPU +{dc}; since boot GPU {g} CPU {c}\n" if form else
                        f"[g8] t={t} s presenter=on offers={g} done={g} failed=0 refused=1 cpu={c} waits=1\n")
                out += f"[gr2] t={t} s jobs of com.apple.WebKit.GP (pid 7): {100 * (i + 1)}\n"
            return out
        cases = ((ok, 0, "5"), (ok[:4], 1, "minute rows"), ([(0, 700)] * 6, 1, "no frame"), (ok[:3] + [(0, 700)] * 3, 1, "did not come back"),
                 (ok + [(0, 700)], 1, "last busy minute"), (ok[:3] + [(0, 700)] + ok[4:], 1, "of all frames"), ([(9000, 9)] * 3 + [(0, 300)] + ok[4:], 0, "GPU"))
        for form in (0, 1):
            for rows, rc, word in cases:
                open(os.path.join(self.untag, "msgbuf.txt"), "w").write(log(rows, form))
                r = self.c("check", "fk", self.logdir)
                self.assertEqual(r.returncode, rc, (form, rows, r.stdout))
                self.assertIn(word, r.stdout)
        self.assertIn("(90 % or more): 500 of 600", r.stdout)
        open(os.path.join(self.untag, "msgbuf.txt"), "w").write("line one\n")
        self.assertEqual(self.c("check", "fk", self.logdir).returncode, 1)

    def test_check_two_untagged_is_an_error(self):
        os.makedirs(os.path.join(self.logdir, "untagged-second"))
        open(os.path.join(self.logdir, "untagged-second", "msgbuf.txt"), "w").write("x")
        r = self.c("check", "fk", self.logdir)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("exactly one", r.stdout + r.stderr)
        shutil.rmtree(self.logdir)
        os.makedirs(self.logdir)
        r = self.c("check", "fk", self.logdir)
        self.assertNotEqual(r.returncode, 0)

    # ---- cmdline
    def test_cmdline(self):
        r = self.c("cmdline", "fk")
        self.assertEqual(r.returncode, 0)
        self.assertIn("fk: 35 bytes", r.stdout)       # "-v pre msgbuf=1048576 a=1 b=2 suf=1"
        self.assertIn("matches", r.stdout)
        r = self.c("cmdline", "long")
        self.assertEqual(r.returncode, 1)
        self.assertIn("ERROR", r.stdout)

    # ---- gates
    def test_cmdline_when_the_script_is_gone(self):
        """Only a milestone whose checksum and fixed words fit may stand in; the script always comes first."""
        d = os.path.join(self.ms, "37-gpu-fk-test"); args = os.path.join(d, "boot-args.txt"); sums = os.path.join(d, "SHA256SUMS")
        os.chmod(self.ms, 0o755)   # the fake world keeps it read-only, as the real one
        os.makedirs(d)

        def keep(text, add=""):
            open(args, "w").write(text)
            open(sums, "w").write(hashlib.sha256((text + add).encode()).hexdigest() + "  boot-args.txt\n")
        good = "-v pre msgbuf=1048576 a=1 b=2 suf=1\n"
        keep("-v pre msgbuf=1048576 other=1 suf=1\n")
        r = cli("cmdline", "fk", env=self.env)   # the script is there: the milestone is not asked
        self.assertIn(f"fk: {len(good) - 1} bytes", r.stdout)
        self.assertNotIn("is gone", r.stdout)
        self.assertIn("matches", r.stdout)
        os.remove(self.script)
        r = cli("cmdline", "fk", env=self.env)   # other arguments than the build's: said
        self.assertIn("DIFFERS", r.stdout)
        keep(good)
        r = cli("cmdline", "fk", env=self.env)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("is gone; the arguments are those of milestone 37-gpu-fk-test", r.stdout)
        self.assertIn("matches", r.stdout)
        for text, add in ((good, "x"), (good.replace("-v pre", "-v other"), ""), (good.replace("suf=1", "suf=2"), "")):
            keep(text, add)
            r = cli("cmdline", "fk", env=self.env)
            self.assertNotEqual(r.returncode, 0, r.stdout)
            self.assertIn("REFUSED", r.stderr)
        os.remove(args)
        self.assertIn("REFUSED", cli("cmdline", "fk", env=self.env).stderr)
        r = cli("cmdline", "nomile", env=self.env)   # never a milestone
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("no milestone keeps its arguments", r.stderr)

    def test_gates_refuse_without_stamp_and_with_wrong_sha(self):
        before, tags = self.tree(), self.repo_tags()
        for args in (("milestone", "fk", "desc"), ("milestone", "fk", "desc", "--apply"), ("push", "--stage", "fk", "--apply")):
            r = self.c(*args)
            self.assertEqual(r.returncode, 1, args)
            self.assertIn("no check stamp", r.stdout + r.stderr)
        # a PASS stamp, then the image changes
        self.assertEqual(self.c("check", "fk", self.logdir).returncode, 0)
        os.chmod(self.image, 0o644)
        open(self.image, "ab").write(b"changed")
        for args in (("milestone", "fk", "desc", "--apply"), ("push", "--stage", "fk", "--apply")):
            r = self.c(*args)
            self.assertEqual(r.returncode, 1, args)
            self.assertIn("image changed", r.stdout + r.stderr)
        # a FAIL stamp
        os.chmod(self.image, 0o444)
        open(os.path.join(self.untag, "msgbuf.txt"), "w").write("nothing\n")
        self.assertEqual(self.c("check", "fk", self.logdir).returncode, 1)
        r = self.c("push", "--stage", "fk", "--apply")
        self.assertEqual(r.returncode, 1)
        self.assertIn("FAIL", r.stdout + r.stderr)
        self.assertEqual(self.tree(), before)
        self.assertEqual(self.repo_tags(), tags)
        self.assertFalse(os.path.exists(self.mark))
        # a stage without a milestone name
        r = self.c("milestone", "nomile", "d")
        self.assertEqual(r.returncode, 1)
        self.assertIn("no milestone_name", r.stdout + r.stderr)

    # ---- milestone
    def test_milestone_dry_run_changes_nothing_then_apply(self):
        self.assertEqual(self.c("check", "fk", self.logdir).returncode, 0)
        self.chain_stamp()
        before, tags, mt = self.tree(), self.repo_tags(), os.stat(self.ms).st_mtime_ns
        r = self.c("milestone", "fk", 'It "worked".')
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        out = r.stdout
        for needle in ("Dry run", "37-gpu-fk-test", "gzip -9 -n <", "msgbuf.txt.gz", "slots.txt.gz", "sha256sum -c SHA256SUMS",
                       "| 37-gpu-fk-test |", "tag -a milestone/fk-test", "NEVER DELETE. Part of ~/unixnu/milestones (see ../README.md).",
                       "chmod 555", "--- boot-args.txt"):
            self.assertIn(needle, out)
        self.assertEqual(self.tree(), before)
        self.assertEqual(self.repo_tags(), tags)
        self.assertEqual(os.stat(self.ms).st_mtime_ns, mt)
        # now for real, in the fake world
        r = self.c("milestone", "fk", 'It "worked".', "--apply")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        d = os.path.join(self.ms, "37-gpu-fk-test")
        self.assertEqual(open(os.path.join(d, "boot-args.txt")).read(),
                         "-v pre msgbuf=1048576 a=1 b=2 offline-apfs-load=1 offline-owner-root-audit=1\n")
        self.assertEqual(os.stat(os.path.join(d, "boot-fk.img")).st_ino, os.stat(self.image).st_ino)
        md = open(os.path.join(d, "MILESTONE.md")).read()
        for needle in ("NEVER DELETE", "git tag: milestone/fk-test", "Apple trust bundle", "REPORT-fk.md", '"It "worked"."'):
            self.assertIn(needle, md)
        self.assertTrue(os.path.exists(os.path.join(d, "log", "untagged-abc123", "msgbuf.txt.gz")))
        self.assertTrue(os.path.exists(os.path.join(d, "log", "untagged-abc123", "header.txt")))
        self.assertEqual(subprocess.run(["sha256sum", "-c", "SHA256SUMS"], cwd=d, capture_output=True).returncode, 0)
        self.assertNotIn("SHA256SUMS", open(os.path.join(d, "SHA256SUMS")).read())
        readme = open(os.path.join(self.ms, "README.md")).read()
        self.assertIn("| 36-gpu-prev | abc1234 | yes | yes |\n| 37-gpu-fk-test | ", readme)
        self.assertIn("| yes | yes |\n\nfooter text", readme)
        self.assertIn("milestone/fk-test", self.repo_tags())
        self.assertEqual(stat.S_IMODE(os.stat(self.ms).st_mode), 0o555)
        self.assertEqual(stat.S_IMODE(os.stat(os.path.join(self.ms, "README.md")).st_mode), 0o444)
        self.assertEqual(stat.S_IMODE(os.stat(d).st_mode), 0o555)
        self.assertEqual(stat.S_IMODE(os.stat(os.path.join(d, "MILESTONE.md")).st_mode), 0o444)
        # a second run refuses: folder and tag exist
        r = self.c("milestone", "fk", "again", "--apply")
        self.assertEqual(r.returncode, 1)
        self.assertIn("already exists", r.stdout + r.stderr)

    def test_scoped_stage_keeps_the_full_fail(self):
        with open(self.stages, "a") as f:
            f.write(f'''[fk-part]
scoped = true
builder = "x"
script = "{self.script}"
archive_log = "{self.w}/a5.log"
build_log = "{self.w}/fk-build.log"
image = "{self.image}"
logdir = "{self.logdir}"
report = "{self.report}"
milestone_name = "fk-part"
boot = "plain"
not_tested = ["the lock screen"]
known_issues = [["fail -816", "froze once"], ["never there", "x"]]
expect = ["line one"]
forbid = ["panic("]
''')
        open(os.path.join(self.untag, "msgbuf.txt"), "w").write("line one\nfail -816\n")
        self.chain_stamp()
        r = self.c("check", "fk-part", self.logdir)
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("NOT TESTED in this boot: the lock screen", r.stdout)
        self.assertIn("KNOWN ISSUE (in the log, 1x): fail -816 = froze once", r.stdout)
        self.assertIn("KNOWN ISSUE (not in this log): never there", r.stdout)
        r = self.c("milestone", "fk-part", "part")   # the full stage was never judged
        self.assertEqual(r.returncode, 1)
        self.assertIn("full stage has no stamp", r.stderr)
        self.assertEqual(self.c("check", "fk", self.logdir).returncode, 1)
        self.assertEqual(self.c("check", "fk-part", self.logdir).returncode, 0)
        self.assertIn(" FAIL fk ", open(self.stamp_file()).read())   # still there after the part passed
        self.assertEqual(self.c("milestone", "fk", "full").returncode, 1)
        r = self.c("milestone", "fk-part", "part", "--apply")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        md = open(os.path.join(self.ms, "37-gpu-fk-part", "MILESTONE.md")).read()
        for needle in ("The full stage fk says **FAIL**", "- the lock screen", "- `fail -816`: froze once"):
            self.assertIn(needle, md)
        open(os.path.join(self.untag, "msgbuf.txt"), "w").write("line one\npanic(\n")
        self.assertEqual(self.c("check", "fk-part", self.logdir).returncode, 1)

    def test_milestone_without_msgbuf_word(self):
        # amethyst-msgbuf-4m: the 4 MiB msgbuf is the kernel default, the image's words start at sheng-crash-export= (previous and new)
        open(os.path.join(self.ms, "36-gpu-prev", "boot-args.txt"), "w").write(
            "-v pre sheng-crash-export=10 old=1 offline-apfs-load=1 offline-owner-root-audit=1\n")
        open(self.script, "w").write('#!/bin/bash\nBASE="sheng-crash-export=10 a=1 b=2"\n')
        open(os.path.join(self.w, "fk-build.log"), "w").write("== kernel args: -v pre sheng-crash-export=10 a=1 b=2 suf=1\n")
        self.assertEqual(self.c("check", "fk", self.logdir).returncode, 0)
        self.chain_stamp()
        r = self.c("milestone", "fk", "no msgbuf word", "--apply")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(open(os.path.join(self.ms, "37-gpu-fk-test", "boot-args.txt")).read(),
                         "-v pre sheng-crash-export=10 a=1 b=2 offline-apfs-load=1 offline-owner-root-audit=1\n")

    def test_milestone_refuses_existing_tag(self):
        self.assertEqual(self.c("check", "fk", self.logdir).returncode, 0)
        self.chain_stamp()
        subprocess.run(["git", "-C", self.repo, "-c", "user.name=t", "-c", "user.email=t@example.invalid",
                        "tag", "-a", "milestone/fk-test", "-m", "x"], check=True)
        before = self.tree()
        r = self.c("milestone", "fk", "d", "--apply")
        self.assertEqual(r.returncode, 1)
        self.assertIn("tag", r.stdout + r.stderr)
        self.assertEqual(self.tree(), before)

    # ---- chain gate (boot-cmd and milestone)
    def test_chain_gate_refuses_then_accepts(self):
        self.assertEqual(self.c("check", "fk", self.logdir).returncode, 0)
        before, tags = self.tree(), self.repo_tags()
        for args in (("boot-cmd", "fk"), ("milestone", "fk", "d", "--apply")):
            r = self.c(*args)
            self.assertEqual(r.returncode, 1, args)
            self.assertIn("no chain stamp", r.stdout + r.stderr)
        h = self.chain_stamp(cache="on")           # a cached run does not count
        r = self.c("boot-cmd", "fk")
        self.assertEqual(r.returncode, 1)
        self.assertIn("cached run", r.stdout + r.stderr)
        self.chain_stamp(status="FAIL")
        self.assertIn("FAIL", self.c("boot-cmd", "fk").stderr)
        self.chain_stamp(tier="fast")
        self.assertIn("not a full PASS", self.c("boot-cmd", "fk").stderr)
        self.assertEqual(self.tree(), before)
        self.assertEqual(self.repo_tags(), tags)
        self.chain_stamp()
        r = self.c("boot-cmd", "fk")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("boot-stamped.py", r.stdout)
        # the tree changes (a driver file): the stamp no longer matches
        open(os.path.join(self.gpu_src, "fake-tree", "a.cpp"), "w").write("int b;\n")
        self.assertNotEqual(self.c("chain-hash").stdout.strip(), h)
        r = self.c("boot-cmd", "fk")
        self.assertEqual(r.returncode, 1)
        self.assertIn("no chain stamp", r.stdout + r.stderr)

    def test_chain_gate_skip_is_printed_and_recorded(self):
        self.assertEqual(self.c("check", "fk", self.logdir).returncode, 0)
        r = self.c("boot-cmd", "fk", "--skip-chain-gate", "host busy, owner decided")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("CHAIN GATE SKIPPED: host busy, owner decided", r.stderr)
        self.assertEqual(self.c("boot-cmd", "fk", "--skip-chain-gate", " ").returncode, 1)   # a reason is required
        r = self.c("milestone", "fk", "d", "--skip-chain-gate", "host busy", "--apply")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        d = os.path.join(self.ms, "37-gpu-fk-test")
        self.assertIn("chain gate skipped: host busy", open(os.path.join(d, "MILESTONE.md")).read())
        readme = open(os.path.join(self.ms, "README.md")).read()
        self.assertRegex(readme, r"\| 37-gpu-fk-test \| \S+ \| yes \| yes \| chain gate skipped: host busy \|\n")

    def test_milestone_accept_fail_is_open_and_only_for_a_fail(self):
        """gr2b (owner 2026-12-25): stopped early on purpose. The stamp stays FAIL, the reason stands in the milestone and the README."""
        open(os.path.join(self.untag, "msgbuf.txt"), "w").write("nothing\n")
        r = self.c("milestone", "fk", "d", "--accept-fail", "stopped early", "--skip-chain-gate", "t", "--apply")
        self.assertIn("no check stamp", r.stdout + r.stderr)   # never without a check
        self.assertEqual(self.c("check", "fk", self.logdir).returncode, 1)
        for extra in ((), ("--accept-fail", " ")):
            r = self.c("milestone", "fk", "d", *extra, "--skip-chain-gate", "t", "--apply")
            self.assertEqual(r.returncode, 1, r.stdout)
        r = self.c("milestone", "fk", "d", "--accept-fail", "stopped early", "--skip-chain-gate", "t", "--apply")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("FAIL ACCEPTED: stopped early", r.stdout)
        md = open(os.path.join(self.ms, "37-gpu-fk-test", "MILESTONE.md")).read()
        self.assertIn("the boot's check says FAIL, accepted by the owner: stopped early", md)
        self.assertIn("| check FAIL, accepted: stopped early; chain gate skipped: t |", open(os.path.join(self.ms, "README.md")).read())
        self.assertEqual(self.c("push", "--stage", "fk", "--apply").returncode, 1)   # the stamp is still FAIL

    def test_stamp_hash_covers_inputs(self):
        h = self.c("chain-hash").stdout.strip()
        self.assertRegex(h, r"^[0-9a-f]{64}$")
        self.assertEqual(self.c("chain-hash").stdout.strip(), h)        # stable
        open(os.path.join(self.gpu_src, "fake-tree", "new.h"), "w").write("// new\n")   # a new driver file counts
        self.assertNotEqual(self.c("chain-hash").stdout.strip(), h)

    # ---- push
    def test_push_dry_run_and_apply(self):
        self.assertEqual(self.c("check", "fk", self.logdir).returncode, 0)
        r = self.c("push")                   # stage defaults to current = fk
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("push-progress.sh --dry-run", r.stdout)
        self.assertFalse(os.path.exists(self.mark))
        r = self.c("push", "--apply")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(open(self.mark).read().splitlines(), ["--dry-run", ""])
        os.remove(self.mark)
        r = self.c("push", "--apply", env={"FAKE_PUSH_RC": "3"})   # the dry run fails: no real push
        self.assertEqual(r.returncode, 1)
        self.assertEqual(open(self.mark).read().splitlines(), ["--dry-run"])

    # ---- pull / summary
    MSG = ("[   34.1]: AMETHYST RTC: control=80 raw=289652 (00046b74) lsb=74 uptime_ms=34263 stores=3 refused=0 read=1\n"
           "[   34.2]: AMETHYST RTC: epoch={epoch} wall=1796379504 clock={clock} (clock set) counter=289652 uptime_ms=34263\n"
           "[   44.3]: AMETHYST GPU-CX: g7d temp start sensor4=44.6 C sensor5=44.7 C raw 0 0 mapped=1\n"
           "[  175.2]: amethyst-exc: pid 51 (backboardd) exc 1 codes 0x1 0x0 sig 11 esr 0x92000045\n"
           "[  175.3]: amethyst-exc: pid 51 pc in /x/libvulkan_freedreno.dylib +0x59d48\n"
           "[  200.1]: amethyst-exc: pid 77 (sharingd) exc 1 codes 0x1 0x0 sig 6 esr 0\n"
           "[  380.6]: AMETHYST GPU-CX: g7f1f map waits 5 timed out 3 longest 19 ms; 1 ms slices timed out 2352 (each ran the stall handling)\n"
           "[  394.8]: AMETHYST GPU-CX: g7f1 verdict=1 at 300 s (served 12, switches 9, max 57.2 C 57.3 C); the watch goes on until reboot\n"
           "line one\nall good\n")

    def fake_pull(self, msg, rc=0):
        """A stand-in for pull-log.py: writes log.bin, one decoded folder and two crash reports, as the real one does."""
        script = os.path.join(self.w, "fake-pull-log.py")
        open(os.path.join(self.w, "fake-msg.txt"), "w").write(msg)
        open(script, "w").write(f"""import os, sys
out = sys.argv[sys.argv.index('--out') + 1]
open({os.path.join(self.w, 'pull-args')!r}, 'w').write(' '.join(sys.argv[1:]))
if {rc}: print('adb shell is not root'); sys.exit({rc})
os.makedirs(os.path.join(out, 'untagged-9f', ), exist_ok=True)
os.makedirs(os.path.join(out, 'crashes', 'mobile'), exist_ok=True)
blob = b'SHLOG001' + b'x' * 100
for d in (out, os.path.join(out, 'untagged-9f')):
    open(os.path.join(d, 'log.bin'), 'wb').write(blob)
r = os.path.join(out, 'untagged-9f')
open(os.path.join(r, 'msgbuf.txt'), 'w').write(open({os.path.join(self.w, 'fake-msg.txt')!r}).read())
open(os.path.join(r, 'header.txt'), 'w').write('uptime_s=362\\n')
print('diag export: 4096 bytes at block 0, mobile: 2 files -> ' + out + '/crashes')
print('  mobile/backboardd-2026-12-04-072255.ips 100 bytes')
print('  mobile/AegirPoster-2026-12-04-072605.ips 100 bytes')
print('decoded')
""")
        return script

    def test_pull_checks_and_summarizes(self):
        out = os.path.join(self.w, "pulled")
        os.makedirs(os.path.join(out, "untagged-old"))          # an earlier boot in the same folder: not the one checked
        open(os.path.join(out, "untagged-old", "log.bin"), "wb").write(b"older")
        open(os.path.join(out, "untagged-old", "msgbuf.txt"), "w").write("panic( old\n")
        home = os.path.join(self.w, "home")
        os.makedirs(home)
        script = self.fake_pull(self.MSG.format(epoch=0, clock=2))
        r = self.c("pull", "fk", "--out", out, "--serial", "ABC", env={"UNIXNU_PULL_LOG": script, "HOME": home})
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(open(os.path.join(self.w, "pull-args")).read(), f"--out {out} --serial ABC")
        self.assertIn(" PASS fk " + os.path.join(out, "untagged-9f", "msgbuf.txt"), open(self.stamp_file()).read())
        for want in ("check PASS; g7f1 verdict=1 at 300 s", "resprings:     1 (backboardd 1; sig 11); other exceptions: sharingd 1",
                     "crash reports: 2 this pull: AegirPoster 1, backboardd 1", "BB 12 SW 9",
                     "5 waits, 3 timed out, longest 19 ms, 2352 timed-out 1 ms slices", "start 44.6/44.7 C, max 57.2/57.3 C",
                     "offset, clock set, wall 2026-12-04 10:18:24 UTC at 34 s", "uptime:        362 s"):
            self.assertIn(want, r.stdout)
        self.assertNotIn("rtc-learn", r.stdout)                  # an offset boot learns nothing
        self.assertFalse(os.path.exists(os.path.join(home, "unixnu")))

    def test_pull_stamped_runs_rtc_learn(self):
        home = os.path.join(self.w, "home")
        os.makedirs(os.path.join(home, "unixnu"))
        shutil.copy(os.path.join(HERE, "log", "rtc-learn.py"), os.path.join(self.repo, "scripts", "log", "rtc-learn.py"))
        script = self.fake_pull(self.MSG.format(epoch=1796379504, clock=1))
        env = {"UNIXNU_PULL_LOG": script, "HOME": home}
        saved = os.path.join(home, "unixnu", "rtc-offset.txt")
        r = self.c("pull", "fk", "--no-rtc-save", env=env)       # default out = the stage's logdir
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("stamped boot: learning the RTC offset (--no-rtc-save", r.stdout)
        self.assertIn("dry run", r.stdout)
        self.assertFalse(os.path.exists(saved))
        r = self.c("pull", "fk", env=env)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("already holds a pull", r.stdout)
        self.assertTrue(open(saved).read().startswith(f"amethyst-rtc-offset={1796379504 - 289652:010d}-0000289652\n"))

    def test_pull_failure_and_check_fail(self):
        script = self.fake_pull(self.MSG.format(epoch=0, clock=2), rc=3)
        r = self.c("pull", "fk", env={"UNIXNU_PULL_LOG": script})
        self.assertEqual(r.returncode, 3)
        self.assertIn("nothing checked", r.stdout)
        self.assertFalse(os.path.exists(self.stamp_file()))
        script = self.fake_pull("panic( here\n")                  # no expect lines, a forbidden one: FAIL, the summary still prints
        r = self.c("pull", "fk", env={"UNIXNU_PULL_LOG": script})
        self.assertEqual(r.returncode, 1)
        self.assertIn("check FAIL; no g7f0/g7f1 verdict line", r.stdout)
        self.assertIn("map waits:     n/a", r.stdout)
        self.assertIn(" FAIL fk ", open(self.stamp_file()).read())

    def test_summary_is_read_only(self):
        open(os.path.join(self.untag, "msgbuf.txt"), "w").write(self.MSG.format(epoch=0, clock=2))
        r = self.c("summary", self.logdir)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("BB 12 SW 9", r.stdout)
        self.assertIn("crash reports: 0 in crashes/", r.stdout)
        self.assertFalse(os.path.exists(self.stamp_file()))

    def test_summary_wrapped_only_when_full(self):
        """G7f-1g boot 1: the first line at 95 s with the buffer 64% full is not a wrap; a full message area is."""
        open(os.path.join(self.untag, "msgbuf.txt"), "w").write("[   95.0]: first\n" + self.MSG.format(epoch=0, clock=2))
        hdr = os.path.join(self.untag, "header.txt")
        for header, want, absent in (
                ("uptime_s=342\nmsg_blocks=256\nmsg_bytes=671456\n", "(not wrapped: 671456 of 1048576 bytes)", "WRAPPED"),
                ("uptime_s=342\nmsg_blocks=256\nmsg_bytes=1048576\n", "(WRAPPED: buffer full, the early boot is lost)", "not wrapped"),
                (None, "(maybe wrapped: no header.txt sizes)", "WRAPPED")):
            if header is None:
                os.remove(hdr)
            else:
                open(hdr, "w").write(header)
            r = self.c("summary", self.logdir)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn(want, r.stdout)
            self.assertNotIn(absent, r.stdout)

    # ---- build
    def test_build_dry_run_and_apply(self):
        r = self.c("build", "fk")
        self.assertEqual(r.returncode, 0)
        self.assertIn("build-gpu-fk.py", r.stdout)
        self.assertIn("2>&1", r.stdout)
        self.assertFalse(os.path.exists(os.path.join(self.w, "builder-ran")))
        r = self.c("build", "fk", "--apply")           # the fake image exists: refused
        self.assertEqual(r.returncode, 1)
        self.assertIn("already exists", r.stdout + r.stderr)
        self.assertFalse(os.path.exists(os.path.join(self.w, "builder-ran")))
        os.chmod(self.image, 0o644)
        os.remove(self.image)
        r = self.c("build", "fk", "--apply")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertTrue(os.path.exists(os.path.join(self.w, "builder-ran")))
        self.assertTrue(os.path.exists(os.path.join(self.w, "script-ran")))
        self.assertIn("builder out", open(os.path.join(self.w, "archive.log")).read())
        self.assertIn("kernel args", r.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2, warnings="ignore")
