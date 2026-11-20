# Plan: GPU stage G1 (`sheng-gpu-power=1`, read-only MMIO), 2026-11-20, PLAN ONLY (nothing built)

Part of `PLAN-gpu.md` (G0 done, 1968a20). G1 only reads. It adds no new register writes, no storage writes and no UEFI change.

## 1. What G1 reads (GpuPowerBoard.h `gpb_run`, mode 1)
Reads happen in strict order. Each block is read only when the previous one shows its prerequisite is on.

| # | Block (phys) | Register | Prerequisite / why it is safe | V31 on amethyst (mode 1, no votes) |
|---|---|---|---|---|
| 1 | GCC GPU page 0x171000 | +0x004 gcc_gpu_cfg_ahb_clk | GCC is always clocked: ShengUfs and touch 1b/1c read GCC on every boot | 0x00000001 (enable, running) |
| 2 | 〃 | +0x010 gcc_gpu_memnoc_gfx_clk | 〃 (a CBCR reads fine with the branch off) | 0x80000003 (CLK_OFF) |
| 3 | 〃 | +0x018 gcc_gpu_snoc_dvm_gfx_clk | 〃 | 0x82000001 (CLK_OFF) |
| 4 | 〃 | +0x15c gcc_ddrss_gpu_axi_clk | 〃 | 0x82300003 (CLK_OFF) |
| 5 | GCC vote page 0x152000 | +0x000 GPLL0 vote | the same page touch1c read and voted (0x152008) | 0x0060257f |
| 6-11 | GPUCC 0x3d90000 | CX GDSCR 0x9080, CX hw-ctrl 0x9094, GX GDSCR 0x905c, gpu_cc_ahb 0x90bc, SMMU vote clk 0x7000, cx_gmu 0x90d4 | **only if #1 reads enabled/running**: the GPUCC register interface is clocked by gcc_gpu_cfg_ahb_clk (the GDSC node's clock) | cx 0x0022f801 (collapsed), hw 0x2800010a, gx 0, ahb 0, smmu 0x80000000 (off), gmu 0x80002001 |
| - | GPU SMMU 0x3da0000 (GR0) | sCR0/ID0-2/GFSR | **skipped**: needs CX on and the SMMU vote clock on (both off at mode 1) | skipped (prerequisite: CX) |
| - | GPU 0x3d00000 | RBBM_STATUS | **skipped**: needs CX (and GX) | skipped |

All 11 reads are either always-clocked GCC, or GPUCC behind a clock that reads on. The two blocks that could hang the bus (GPU SMMU, GPU core) are not read at mode 1, and the gate is in code, not only in the arg. If #1 reads off, GPUCC is skipped as well (`cc=skipped`), with no retry and no vote.

**Route A difference vs V31:** V31 ran on the old route. Route A uses the same stock UEFI and the same GCC/GPUCC state at kernel start. That is an inference: no Route A boot has read these registers yet, so G1-2's values are the check.

## 2. Build design (G1 only, smallest code)
- **Do not link the full GpuPowerProbe.cpp** for G1. It carries modes 2-19 (writes, GMU, zap), the NativeAdreno objects and a second AKS stand-in (KeyStoreProbe + NativeKeyStoreEvents), which would duplicate the display archive's AmethystKeyStoreState.
- **New small file `scripts/log/AmethystGpuReadProbe.cpp`** (with the pure sequence in `AmethystGpuRead.h`, host test `check-gpu-read.c`), kernel code written by Opus. It maps only GCC GPU, GCC vote and GPUCC, never calls gpb_run, so the SMMU/GPU core are unreachable by construction:
  - It parses `sheng-gpu-power` through GpuPowerMode.h and accepts **only 1**. Any other nonzero value is refused and logged; absent or 0 does nothing.
  - It maps the five windows Inhibit-cache (as GpuPowerProbe does) and calls `gpb_run(&io, 1, have, &r)` with the constant 1, so the compiler folds the mode ≥ 2/3 branches away.
  - Its `write32` callback returns an error and never stores.
  - It IOLogs the same 4 rows GpuPowerProbe prints (`ASTEROIDS GPU: m1 ...`, `gcc ...`, `cc ...`, `smmu ...`).
  - It sets a verdict word for the Home gate.
  - **Start point:** the Route A touch archive compiles the old GPU hook out (`build-touch.py` requires that the snapshot reference no `gpu_power_probe`). G1 therefore adds one weak call, `amethyst_gpu_read_start()`, in the display-only probe's late window (`package/AmethystDisplayOnlyProbe.cpp`), the place the display probe already starts its threads. The display archive itself still does no GPU IO, and with the GPU archive not linked the weak symbol is null and nothing runs. The new probe then sleeps 10 s, as GpuPowerProbe does.
- **Archive:** `scripts/log/build-gpu-read.py` builds `libAmethystGpuRead.a` from that file, GpuPowerBoard.h and GpuPowerMode.h only. No NativeAdreno, no firmware headers. `configs/gpu-read.overlay` force-loads it.
- **Proofs before any boot (Opus):**
  - Disassembly: no store instruction targets a mapped window. The only stores are to the result struct, the stage and verdict words and IOLog.
  - Every load address falls on one of the 11 offsets in section 1.
  - Absent arg → return before mapping.
  - Kernel diff vs the base = the archive, the weak start call and the gate change.
  - UFS writes unchanged (LBA 61,923,072..61,996,799).
  - 0 unresolved symbols; payload ~163 MiB.

## 3. Two-boot pattern and on-screen verdict
- **Verdict:** PASS = `gcc=done`, `cc=done`, `io=0`, `writes=0`, smmu and gpu skipped for prerequisite. A new Home-gate value `amethyst-home-touch-gate=3` makes the widget Home press require touch verdict=1 **and** GPU-read PASS. FAIL or no result leaves the lock screen.
- **G1-1:** `sheng-log=0` (no log-window writes) + `sheng-gpu-power=1` + gate 3. The owner reports the screen: home screen = PASS, lock screen = FAIL or not run, frozen = hang. **No log pull after G1-1.**
- **G1-2:** the same kernel, `sheng-log=1`. The owner pulls to `~/unixnu/logs/m5-gpu-g1-2`, and I compare the rows against the V31 column above.
- Both images keep the base's args otherwise: touch5/6 seed, rt-normal=1, every touch stage arg.

## 4. What a hang looks like, and recovery
- The reads run on a kernel thread about 10 s after the touch snapshot, before the lock screen. A bus hang on an unclocked block stalls that CPU's access and usually the interconnect. Expect the screen frozen on the boot or spinner frame, no lock screen, and no input. The SoC watchdog may reset into the bootloader, or the phone may stay frozen.
- Recovery: hold Power + Volume Down to force a reboot into Android. Nothing is written to flash at G1-1, and G1-2 only writes the bounded log window.
- A hang at G1 would contradict V31 and stop the GPU path for a re-survey. No retry is built in.

## 5. Not in G1 (next stages, each its own approval)
- G2 (=2): the one gcc_gpu_cfg_ahb_clk enable write, only if #1 reads disabled. V31 read it enabled, so G2 is expected to be a no-op write-skip.
- Then =3 (CX GDSC power-up + SMMU vote clock), G3a (GMU_Pool UEFI, no GPU code), and so on.
