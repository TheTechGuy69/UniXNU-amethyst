# SPEC: test engine upgrade (host-only)

Owner task 2026-12-03. Host-only: no driver or kernel code changes, no images, no phone commands (no adb/fastboot/partitioner,
never run pull-log.py). Never print, copy or commit the API key or anything under ~/unixnu-keys. Do not commit: the reviewer
(Opus) reviews your diff, verifies and commits. Work only in this worktree: ~/unixnu/wt-engine (branch engine-upgrade).

Read first: scripts/log/check-gpu-chain.py (runner, FAULTS/MODES/MUTANTS, headers(), main()), scripts/log/chaincache.py,
scripts/log/check-gpu-chain.cpp (host model; G7f-1 stand-ins near line 1040), scripts/unixnu_build.py, scripts/stages.toml,
PLAN-gpu-G7f.md sections 15-17. Driver tree (read-only): ~/unixnu/.scratch/gpu-src/NativeAdreno-26c1da7 (NativeAdrenoSubmit.cpp
hangCheck/madeProgress/recover ~l.470-546, NativeAdrenoPublish.cpp mount() ~l.285 and clientClose() ~l.382, hangcheck thread ~l.170,
NativeAdrenoUserClient.cpp releaseAll ~l.168, tests/test_submit.cpp, tests/hostsim/host_gpu_service.cpp).

## Host load rules (hard)
- Every heavy process: nice 19 + ionice -c3 (as the runner does). -j at most 4 while you develop.
- Before ANY chain run: run the busy check (below). If busy, wait; never start a --no-cache run when busy.
- Never use --no-cache yourself (the reviewer runs the cold proofs). Never --clear-cache.

## Part A: busy check + lock (scripts/log/chainlock.py, new)
- `busy()` -> list of other heavy processes (not our own process tree): check-gpu-chain.py, chain_engine.py, check-gpu-replay.py,
  build-gpu-*.py, build-routea.sh, compile-gpu.py, clang/clang++/ld running under another session. Return their pid + args.
- `lock()`: flock on ~/.cache/unixnu-chain/run.lock (blocking with a message every 30 s).
- The runner(s): acquire lock always; with --no-cache refuse when busy() is non-empty (exit 3, print the processes) unless
  --wait-idle (poll every 30 s).

## Part B: mutant schemata (scripts/log/mutant_schema.py + scripts/log/chain_engine.py, new)
Today each mutant = one more compile of check-gpu-chain.cpp (the probe + headers are #included into that one TU), then all 215 cases.
1. chain_engine.py loads a runner's data WITHOUT running it: read check-gpu-chain.py text from `--src DIR` (default: own dir), drop
   the final top-level `main()` call, exec it as a module -> MODES, FAULTS, MUTANTS, headers, must_replace, cg, chaincache, SAN, POOL.
   It must work on the runner of commits db9221b (G7e-1b), a496eb9 (G7f-0) and 10a66a7 (G7f-1b) unchanged (git worktrees of those).
2. Schema generation (mutant_schema.py): from the copied sources of the build dir and the mutant list:
   - find each mutant's site (the unique `old` in its file) and its enclosing function definition using clang's AST
     (`clang++ -Xclang -ast-dump=json -fsyntax-only` with the chain.o flags; FunctionDecl with a body; byte offsets + file).
   - Schematizable when: the whole `old` lies inside one function BODY (CompoundStmt), the function is a non-member, non-template,
     non-constexpr, non-variadic function whose parameters are all named. Otherwise -> fallback (separate compile, today's way).
   - For each schematized mutant N: emit a clone `<name>__m<N>` (same signature/storage/linkage specifiers, the mutation applied)
     directly after the original; prepend to the original body
     `if (__builtin_expect(chain_mutant == N, 0)) return <name>__m<N>(<params>);` (void: call then `return;`).
     A forward declaration of the clone goes before the original (recursion / order).
   - `chain_mutant`: one global int read from env CHAIN_MUTANT in a constructor with __attribute__((constructor(101))), injected
     with -include of a generated header + one tiny definition (so it is set before any static initializer).
   - Compile the schema TU once. If it fails, map the error lines to clones, move those mutants to fallback, retry (max 5 rounds).
3. Engine run: one schema binary (CHAIN_MUTANT=0 = the real program) + one binary per fallback mutant.
   - The real program (CHAIN_MUTANT unset) runs every case and every post-check exactly as today (the post-checks of main(): log
     levels, GPU levels, G7d-2 hashes). Refactor them in check-gpu-chain.py into `post_checks(out)` (same text, same messages);
     for old commits the engine reuses the old runner's main() unchanged for the real-program part, i.e. the engine only replaces
     the mutant phase there.
   - Equivalence guard: CHAIN_MUTANT=0 on the schema binary must give byte-identical stdout for every case to the plain binary
     (normalised as the runner already does); a difference = FAIL.
   - Mutant phase: for each mutant, run cases until the FIRST failure (that is "caught"), in this order: the case that killed it
     last time (history ~/.cache/unixnu-chain/killers.json, keyed by mutant name + sha256 of its old/new), then all MODES, then
     FAULTS in list order. Results go through chaincache.result (the env includes CHAIN_MUTANT so keys differ).
   - Output per mutant: `mutant caught (<name>): case <case>; <why>` (why as today) or `mutant NOT caught (<name>)`; a summary
     line with counts schematized/fallback; TIMING lines as today (only TIMING lines may differ cold/warm/--no-cache).
4. Tiers (flags of chain_engine.py and of check-gpu-chain.py, which delegates its mutant phase to the engine):
   - `--tier full`: everything above, all mutants. Required before boot-cmd / milestone (Part D).
   - `--tier fast`: auto-selection (Part C): real program runs all 25 MODES + the FAULT cases selected; mutants = those whose file is
     changed + a deterministic sample of 15% of the others (seed = sha256 of the selected file set). Prints what it selected and why.
   - `--engine old`: run today's mutant loop (per-mutant compile, all cases) for timing comparisons.

## Part C: auto-detection (scripts/log/testselect.py, new)
- Changed files = `git diff --name-only <last milestone tag>` (git describe --tags --match 'milestone/*' --abbrev=0) + uncommitted
  + untracked under scripts/log, plus changes in the driver tree vs the hashes recorded in the last build-report.json.
- Dependencies: compile chain.o and every object with `-MMD -MF <name>.d` (keep the .d files, cache key unchanged: the .d are
  outputs, store them beside the cached object). Map each changed file -> which objects/test binaries depend on it.
- Selection: a changed file no test depends on -> "nothing to test for <file>". Replay suite (Part E) always runs. FAULT cases
  selected: those whose mode's stage header/function is in the changed set (map: mode -> headers listed in the .d of chain.o is too
  coarse, so use a small explicit table MODE_FILES in testselect.py built from FAULTS/AGC_MODE names; document it) + 20% sample.
- `unixnu_build.py test [--fast|--full] [--no-cache]` runs chain + replay with that tier.

## Part D: gate in unixnu_build.py
- The full tier writes a stamp ~/unixnu/.checks/chain-full-<treehash>.json: treehash = sha256 over the exact contents of every
  chain/replay input (repo kit files the runner copies, the driver tree files compiled, the runners, the corpus + scenarios).
  Content: status, counts, killer cases, timing, cache on/off.
- `boot-cmd` and `milestone` refuse unless the stamp for the current treehash exists with PASS and cache off (--no-cache), unless
  `--skip-chain-gate "<reason>"` (printed and recorded in the milestone README row). Add tests to scripts/test_unixnu_build.py.

## Part E: replay of real submissions (scripts/log/replay/, new)
Inputs: ~/unixnu/logs/m5-gpu-g7f1 and m5-gpu-g7f1b (read-only). Useful records (in untagged-*/latest.txt and slots.txt, slots have
`#slot N t=Ns`): `[ring] fence=91 ring 1239..12af words=118` + `R000 ...` rows (full ring words, driver framing included: IB
packets 70bf8003 addr_lo addr_hi dwords, fence 48082c01 <fence>), `[ib] fence=.. iova=.. bytes=..`, `[fence wait] ... last timed-out
fence=91 gpu wrote=90 submitted=91 completed=90`, `[gpu unstick]`, `[gpu pending]`, `[gpu windows] ... mount fail stage 2 st e00002c2`,
`[gpu clients]`, `[gpu ibs]`; msgbuf.txt has `g7f1b ring fence N start S end E words W` + ring rows, `g7f1b client ...`, `open N: ...`,
backboardd exit (`amethyst-exit-reason: pid 26 (runningboardd)` near the respawn, 159.77 s in G7f-1b), t=... counters.
G7f-1 stuck fence = 145 (gpu wrote 144); G7f-1b = 91.
1. extract-replay.py LOGDIR -> corpus/<logname>.json: every distinct submission seen (fence, first slot time, ring words, IB list
   decoded from the ring words, words count), fence timeline (completed/submitted per slot time), the stuck fence, mount-fail record,
   respawn time, client rows, hang count (whatever the log shows; null if not logged). Deterministic output (sorted keys).
   Unit-test it against both logs (expected values above).
2. check-gpu-replay.cpp + check-gpu-replay.py: a host binary built like the chain (ASan/UBSan, same fixture approach, the REAL
   driver files NativeAdrenoSubmit/Ring/UserClient/Vm/GpuContext/... from the driver tree, compiled as the chain compiles them)
   with a software CP that retires fences per the corpus timeline and never retires the stuck fence. Simulated clock (no sleeping).
   - Replay check (must PASS): each recorded submission's IB list is submitted through the real submit path; the ring words the
     driver writes must equal the recorded ones (IB addresses may be relocated: then compare with the relocation applied, and report
     how many words matched exactly). Fence numbers, word counts and IB counts must match.
   - The Publish.cpp layer (AGXDeviceUserClient::mount / clientClose, the hangcheck thread) is IOKit-heavy: write a host stand-in
     that follows those functions line by line (same calls into the real cores: releaseAll(clock, 2000000), forgetVm, destroyVm,
     createVm, core->open, setScope, row bookkeeping, hangCheck every 500 ms under the lock). Pin it: the runner hashes the exact
     text of mount(), clientClose() and nativeAdrenoHangcheck() in NativeAdrenoPublish.cpp and FAILs "stand-in out of date" when
     the hash differs from the one recorded in scenarios.toml.
3. Scenarios (scenarios.toml, each: name, corpus, steps, `expect = "pass" | "known-fail"`, issue, `observed` = what the phone did):
   - S1 process killed with a job pending (G7f-1b fence 91 pending, client dies -> clientClose).
   - S2 close waiting on a stuck fence: close must return within its bound (2 s simulated), never block forever; report whether the
     objects/VM stay live and how long the global lock was held (the hangcheck cannot run meanwhile).
   - S3 respawn while the old connection is held: a new backboardd mount -> the host must reproduce the phone's refusal exactly
     (`mount fail stage 2 st e00002c2`, open answered kIOReturnBusy); desired behaviour (served) is a separate known-fail check.
   - S4 hang check with a fence pending: hangcheck every 500 ms over 220 s simulated with fence 91 pending must count >= 1 hang.
   - Phone-match assertions are always required (pass). Desired-behaviour assertions that today's driver fails (expected: S4 hang
     count, S3 served, S1/S2 objects freed) are `known-fail`, issue "G7f-1c". Runner: a known-fail that fails exactly as recorded =
     OK, reported as KNOWN-FAIL; a known-fail that now passes = FAIL ("fixed? the owner approves flipping it"); any divergence from
     the phone observation = FAIL. Print, for S4, the inputs hangCheck saw each tick (last submitted, observed fence, hang_fence_,
     progress_retries_, progressState words) so the cause of "0 hangs" is visible.
4. Ingest (replay/ingest.py, and `unixnu_build.py ingest <logdir>`; also called non-fatally at the end of `unixnu_build.py check`):
   runs extract-replay.py on a pulled log, adds its submissions + timings to corpus/ (data only: replayed by every build), and when
   the log shows a failure shape no scenario covers (stuck fence, refused mount, respawn, hang/fault counters non-zero, timeouts in
   the hold), writes replay/proposed/<log>-<n>.toml with a drafted scenario and prints "PROPOSED (needs owner approval)".
   Proposed scenarios are never run as gates. `unixnu_build.py replay-approve <file>` (owner command) moves one into scenarios.toml.

## Deliverables / acceptance (what the reviewer will run)
- `python3 -m pytest` style or plain asserts for: mutant_schema (a tiny C++ sample: in-body, macro, global, member, variadic cases ->
  right schematize/fallback decision; clone compiles; CHAIN_MUTANT dispatch), testselect, extract-replay, the gate.
- chain_engine.py --tier full on the current tree catches all 216 mutants; on worktrees of db9221b / a496eb9 / 10a66a7 catches
  175 / 184 / 216 (all of each list). You may run these WITH the cache at -j4 when the busy check is clear.
- check-gpu-replay.py: replay check PASS on both corpora; S1-S4 phone-match PASS; known-fails reported as such.
- Report back: files changed, schematized vs fallback counts (and why each fallback), timings you measured (cached), anything you
  could not do, and every place you were unsure. Keep the code style of the runner (short, comments say why).
