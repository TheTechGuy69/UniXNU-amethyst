# Plan: GPU (Adreno, Metal add-on, presenter), 2026-11-19, updated 2026-11-20, PLAN ONLY

Order (owner): touch → governor → GPU. Survey: `~/unixnu/REPORT-v60-port-survey-2026-11-19.md`. **Not approved:** any GPU power-up (GMU, GX, zap / TrustZone), any UEFI change built. Firmware pulled 2026-11-20 (section 2).

## 1. Add-on inventory (built on the owner's fork, decrypted by the owner)
Source: GitHub Actions "GPU addon" run 44474640048, job 135392105134, `unixnu_ref bd4766ae`, macos-26.
Location: `~/unixnu/gpu-addon/`. It is **outside both git repos** (`~/unixnu` is not a repository; only `UniXNU/` and `UniXNU-amethyst/` are), so it cannot be committed by accident. **Never commit, copy into a repo, or upload** `owner-trust.bundle` or the add-on. Images carry them only inside the local boot payload.

| File | Bytes | sha256 |
|---|---|---|
| asteroids-metal.addon | 12,099,328 | `2d9c37906b52bc5c7f4b00636d20242ac20c71681f1723c550ca131c270fa84c` |
| owner-trust.bundle | 61,432 | `9f3e6ef7a3408f888055de2e4f91013634bb25379caa6b770861282067690087` |
| libvulkan_freedreno.unstripped | 17,937,840 | `c61eb4b8aa7c9c8822d6c91844b684f6dc98e9f314fa5b0a720e2d6aac1b1ecc` |
| NativeAdrenoMetal.unstripped | 22,689,408 | `d6be1645aa206a0220b8f5ba348eaedc119805e1009780b1a819ac957edf6150` |
| inputs.txt | 412 | `375a5debd5d0acd72b9eeff5d46352bc0e31caf9919a12a809464f5cff03a670` |
| amethyst-gpu-addon-encrypted/gpu-addon.tar.gz.enc | 24,791,072 | `c4a7d9f380d2e17f8a0b316ec622621bd9a495b649b132aa80c966fe48604ee9` (still encrypted; not opened) |

### inputs.txt check
- `unixnu bd4766ae2cc27035a4c0f96360a5dd74a2e5b858` matches the expected ref. It is the rootstockos asteroids-dev ref the workflow builds against, and is not present in the local UniXNU clone, so it cannot be checked further here.
- `device f6cf2a50e043f00c8ca563902440b3d6f930388a`: present in the local device repo ("seed workflow: hdiutil has no 'version' verb on current macOS").
- **`adreno740 26c1da780d602c7bfe2fcd62bff41f9009ead6a3`, not 38227e7.**
  - 26c1da7 is 38227e7's direct child ("defer a freed BO's unmap until the client's jobs pass it") and equals the local `drivers/Adreno740` checkout.
  - Its diff (+74 lines in `NativeAdrenoUserClient.{cpp,h}`) adds only internal state (zombie entries, free fence) and private helpers: **no new selectors, no argument or structure changes**. The user-client ABI the add-on uses is 38227e7's, consistent with WORKING-BOOT.md ("26c1da7's user client on 38227e7, ABI declarations only").
  - Pin the kernel driver at **26c1da7** (the V56 SMMU-fault fix), not 38227e7.
- **Hashes:** the two hashes recorded in inputs.txt equal the decrypted files (addon `2d9c3790…`, trust `9f3e6ef7…`).
- **Trust bundle:** `owner-trust.bundle` (9f3e6ef7…) differs from the original static trust bundle the current images use (7416ca4f…), as expected: it adds the add-on's CDHashes. Using it replaces the image's trust cache, so it is an intended trust-cache change and must be reported as one.

## 2. Vendor firmware (pulled by the owner 2026-11-20; inventory, host-only)
Location `~/unixnu/gpu-fw/` (outside both repos, like gpu-addon). **Never commit, copy into a repo or upload.** Phone paths:
`/vendor/firmware/gen80300_gmu.bin`, `/vendor/firmware/gen80300_sqe.fw`, `/odm/firmware/gen80300_zap.mbn`.

| File | Bytes | sha256 | Check |
|---|---|---|---|
| gen80300_gmu.bin | 88,708 | `6adcbf43b162fb4bdc00154824f44c5f96d82a223cfbe7012d5904098f5bf2fc` | block-list format (type/addr/len records); asteroids' pin not on disk to compare |
| gen80300_sqe.fw | 85,844 | `046f5aea37fd8ec09af247edb07b9266bfecdbf6220ed5b2b56ed988fc6f5d5f` | size equals the 85,844 bytes in NativeAdrenoGpuContext.h:10 |
| gen80300_zap.mbn (owner's xiaomi.eu OS3.0.306, own TZ) | 12,088 | `eb60fa4b8c4ccf75cd62e33b3815a0d3712b23dffa8ded180f8cbd126656c51f` | ELF32 QDSP6, 3 phdrs: NULL (ELF hdr), hash/signature segment 0xf38 @0x2000, one LOAD 0x378 @0x1000 (fits the 8 KiB gpu_microcode_region) |

porting.toml:363 says gmu/sqe "match UniXNU-asteroids" and the zap is the OEM-signed amethyst copy; the equality is confirmed by WORKING-BOOT.md:273 (asteroids pins 046f5aea…/6adcbf43…). The zap differs from V42's amethyst zap 9a0a7c63…: open question for G5.

## 3. Still missing (blocks stage 0 completion)
- `.scratch/gpu-src/NativeAdreno` (asteroids pin 5e2b23e), `.scratch/gpu-src/ArmSmmu4K` (83969cd) and `.scratch/gmu-gen` (prepare-asteroids-gmu.py output `build/sheng-gmu/Sheng{Gmu,Sqe,Zap}Firmware.h`): all absent. compile-gpu.py needs them. `kits/AdrenoFirmware` and `drivers/Adreno740` are present.
- The GMU_Pool UEFI reservation (`PLAN-gmu-pool-uefi.md`), needed from stage G3.

## 4. Staged plan (like touch: every hardware stage behind its own arg value, default off, two boots each)
**Two-boot pattern for every hardware stage Gn:** Gn-1 with `sheng-log=0` (no log-window writes; the owner reports the screen, and the verdict-gated Home press shows PASS = home screen, FAIL = stays on the lock screen); then Gn-2, the same kernel with `sheng-log=1`, and its log is pulled. No stage starts before the previous one's Gn-2 log is read. Every image = touch4/5 base + the GPU archive; boot args are byte-identical to the base apart from the stage's args.

**Fix before G1:** GpuPowerProbe.cpp defaults to mode 19 when `sheng-gpu-power` is absent (line ~1874). It must default to 0 (GPU untouched), and an unknown value must stay refused (it already refuses values above GPB_MAX_MODE). Proof per image: with the arg absent, no GPU/GMU/GCC store is reachable.

| Stage | Arg | Hardware writes (new) | Verdict / expected |
|---|---|---|---|
| **G0 host-only** | none | none | Restore the three .scratch inputs at their pins; generate Sheng{Gmu,Sqe,Zap}Firmware.h from `~/unixnu/gpu-fw` (build dir only, never committed, hash-checked against section 2); GPU archive separate from the display archive; default-0 fix; host tests (check-gpu-power.c); disassembly proof that every device store is inside the mode table below. Image built but **not** booted; it must equal touch4/5 behaviour with the arg absent. |
| G1 | `sheng-gpu-power=1` | none (read-only MMIO: GPU CC, GDSC status, RBBM id) | ids/status rows match asteroids' mode-1 rows |
| G2 | `=2` / `=3` (two separate boot pairs) | gcc_gpu_cfg_ahb_clk; then CX GDSCR + gpu_cc_ahb_clk + hlos1 SMMU vote | CX GDSC on, clocks read back on, no hang |
| G3 | GMU_Pool FD first (see PLAN-gmu-pool-uefi.md, its own two boots with **no** GPU code), then `=4`, `=5` | 32 MiB pool round trip at 0xE6440000 (RAM only); GMU SMMU context | 4,194,304 words, 0 errors; context gate passes, GMU still in reset |
| G4 | `=6`..`=11` (one pair each) | GMU clocks (mode 7 allow-list), GMU firmware load, HFI, GX request | HFI ready; GX on; RBBM reads sane |
| G5 | `=12`..`=16` | GPU SMMU context, SQE copy, hw_init, CP start, **zap via SCM PAS 13 (TrustZone call)**, first IBs | zap auth OK (secure-mode exit), CP_MEM_WRITE seen, bar drawn in the FB |
| G6 | `=17`, `=19` | BO pool, fences, user client; accelerator for the Metal plugin | user client opens; no SMMU faults |
| G7 | add-on + `owner-trust.bundle` | none new (trust-cache change, reported as such) | Metal on the GPU, CPU-copy display |
| G8 | `sheng-fb-gpu`, `sheng-vsync=120` | display presenter | 120 Hz presenter |

**Interactions:** `amethyst-rt-normal=2` (proposed WRITEBACK for RT surfaces, `~/unixnu/REPORT-touch4-artifacts-2026-11-20.md`) is CPU-only and must be off (=1 or 0) from G5 on, when the GPU can read/write IOSurfaces. The seed's CA_FRAMEBUFFER keys stay (no compressed framebuffers on the GOP path).

**STOP and ask** before: any stage's first boot, the FD change, the zap/SCM call (G5), and the trust-cache change (G7).

## 5. G0 status (2026-11-20): DONE, host-only, no GPU image
- **Default:** a missing `sheng-gpu-power` = 0 (GpuPowerMode.h; check-gpu-mode.c PASS). Disassembly of the compiled GpuPowerProbe.o: the value starts at 0 and the function returns before any store when the arg is absent or 0; values >= 20 are refused.
- **Sources restored (pins in `~/unixnu/.scratch/gpu-src/PINS.txt`):** NativeAdreno 5e2b23e and ArmSmmu4K 83969cd from local git; sm7635-common c9e36f6 from the local feed clone (V39's pin not recorded); UniXNU-asteroids bbf26b0 fetched read-only; linux 734bef5 (4 files sha256-checked by the generator).
- **Generated headers** (`.scratch/gmu-gen/build/sheng-gmu`, never committed): the six headers; generator lines equal V38/V39's.
- **Zap pin:** the generator's proprietary-files.txt pin is the owner's zap `eb60fa4b…` (xiaomi.eu OS3.0.306, flashed 2026-11-18, whose TZ firmware signs it). **V42 used a different firmware build** (zap `9a0a7c63…`, EvolutionX-era vendor tree), and asteroids pins `c236c61c…`; only the zap from the TZ actually on the phone is valid. Checked: ELF32 QDSP6 MBN, hash segment v7 with SHA-384 digests matching the ELF header and the one LOAD segment, 0x68-byte signature + 0xd20-byte cert chain, relocatable; the probe's gpb_mdt_parse returns 0 with the span 0x1000-0x2000 inside the 8 KiB gpu_microcode_region@9ea9a000 (inside PIL_Reserved). TZ acceptance can only be shown at G5.
- **Host tests:** check-gpu-power.c PASS (modes 1-3 + pool round trip), check-gpu-mode.c PASS, the zap parse PASS; compile-gpu.py compiles all 38 objects (no link, no archive, no image).
- **Next:** G1 (`sheng-gpu-power=1`, read-only MMIO) needs a plan of its own and approval; the GPU archive and image are built only then.
