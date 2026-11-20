# Plan: GMU_Pool reservation in the amethyst UEFI, 2026-11-19, PLAN ONLY (no UEFI change built)

Source: a read-only Sonnet survey of `~/unixnu/uefi-amethyst`, UniXNU's firmware/bootimg tooling and the GPU code.

## Facts
- **The range:** GPU mode ≥4 writes 32 MiB at 0xE6440000 (`GpuPowerBoard.h:95-98`, test `:329`). In the stock map that is the start of `DXE_Heap1`: `{"DXE_Heap1", 0xE6440000, 0x024C0000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv, WRITE_BACK_XN}` (`Platforms/Xiaomi/amethystPkg/Library/MemoryMapLib/MemoryMapLib.c:44`).
- **Who could be hit:** XNU's own window is a single ~8 GiB conventional run (`board.toml` `dram_size 0x1FFE00000`; `DarwinBoot.c` `AllocateWindow` 495-530), so **XNU itself does not use DXE_Heap1**. What can live there is UEFI and DarwinBoot buffers (file reads, kernel/ramdisk staging, pools). Where the bootloader places the payload is not established. The hazard is real but narrower than "XNU RAM".
- **0xE6440000 is a choice, not a hardware need:** it is just the start of DXE_Heap1, the same choice asteroids made. The GMU runs behind its own SMMU context with fixed IOVAs. The driver needs only a page-aligned, physically contiguous pool below the SMMU output size (≤40 bits); the default payloads are ~16.1 MiB (`NativeAdrenoGmuMemory.cpp:5-8, 42-82`). The base is compiled in (`compile-gpu.py:39`, `GpuPowerBoard.h:97`).
- **Zap region** (`gpu_microcode_region@9ea9a000`, 0x2000) is already inside `PIL_Reserved`: no map change.
- **V33's patched FD and its patcher are gone** (`.scratch` absent). No other UEFI tree is on this host. **Asteroids' exact entry is not on disk**; the docs say only "GMU_Pool 0xE6440000 + 0x02000000 from the stock DXE_Heap1".
- **Current FD:** `uefi-amethyst/Build/amethystPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd`, 3,145,728 B, sha256 `7faaa9526740ca22f111ace27b40c16c7224b7ec3a27ce332dd4ee61f005f9d9` (built here 2026-11-15). display6 embeds exactly this FD (verified by hash; 0 × `GMU_Pool`, 1 × `DXE_Heap1`).

## Proposed edit (one line becomes two, address-ordered; nothing else moves)
```
{"GMU_Pool",  0xE6440000, 0x02000000, AddMem, MEM_RES, UNCACHEABLE, Reserv, UNCACHED_UNBUFFERED_XN},
{"DXE_Heap1", 0xE8440000, 0x004C0000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK_XN},
```
- **Sums:** 0xE6440000 + 0x02000000 = 0xE8440000, and 0xE8440000 + 0x004C0000 = 0xE8900000 = the old end. `Display_Reserved` (ends exactly at 0xE6440000) and `TZApps_Reserved` (0xE9500000) are untouched.
- **What MEM_RES/Reserv does:** it builds a resource HOB but no allocation HOB, so the range is never conventional memory: not in DarwinBoot's window and not in the DXE allocator (`MemoryInitPei.c:87-100`). The table must stay sorted and overlap-free (`ValidateMemoryMap` dead-loops otherwise); 43 of 128 entries (44 with the pool; checked in the FD).
- **Attribute column:** my choice (uncached). It avoids a cached alias against XNU's write-combined pool mapping. Asteroids' exact attributes are not on disk.
- **DT/ADT:** no change; the pool is adopted by physical address.

## Build (host only; nothing flashed)
- `./unixnu build firmware --uefi ../uefi-amethyst -D ../UniXNU-amethyst` (UniXNU `firmware.py`; `build -p …amethyst.dsc -a AARCH64 -b DEBUG -t CLANGPDB -D FD_BASE=0xa7100000 -D FD_SIZE=0x300000`).
- The FD must stay exactly 0x300000 bytes (`bootimg.py:84-88`).
- `./unixnu bootimg` does **not** rebuild the FD: it packs the existing one (or `--fd FILE`).
- **Toolchain:** clang, lld and iasl are present, and the FD was built here before. `Mu_Basecore/BaseTools/.../bin` is currently absent, so `GenFw` would be rebuilt (uncertain until tried). `uefi-amethyst` has local submodule modifications (`Mu_Basecore`) to review first.
- **RAM-only:** the FD enters only through the boot image's kernel field, and the owner uses `fastboot boot` only (`bootimg.py:4`, `porting.toml:76-90`, `PORTING.md:3`). A map change affects only the booted RAM copy.

## Verification before any GPU code
1. **Source:** `git -C uefi-amethyst diff` shows only that split.
2. **Rebuilt FD:** parse the 72-byte memory-map records and check names, bases and lengths, sorted with no overlap. The FD hash is recorded.
3. **Image:** display6 + new FD only. The embedded FD equals the built FD by hash; kernel, seed and trust cache are identical to display6.
4. **Boot that image with no GPU code:**
   - same lock and home screen as display6;
   - GOP picture fine;
   - DarwinBoot window found (no `NO WINDOW` screen).
5. **Later, with GPU approval:** mode 4's pool round trip expects 4,194,304 words and 0 errors (V33 passed this on its patched FD).
- **Note:** pack-log's old "GMU_Pool" check (`pack-log.py:224-225`) is only a string search in the first 0xE000 bytes. It proves nothing about range or size; step 2 replaces it.

## Risks
- **DXE_Heap1 shrinks** from ~38 MiB to ~4.8 MiB. The primary DXE_Heap (~442 MiB) is unchanged, and V33 booted with the same reservation. Low risk.
- **Vendor/secure firmware** claiming 0xE6440000-0xE8440000 is not checkable here (the XBL device tree is not on disk). V33's clean 32 MiB round trip says it was plain RAM.
- **Attribute aliasing:** avoided by the uncached reservation.
- **If the base ever moves,** change `GpuPowerBoard.h:97`, `compile-gpu.py:39` and the check together.

**Approval needed:** building the changed FD (a UEFI change) and booting it.

## Place in the staged GPU plan (2026-11-20)
This is stage **G3a** of `PLAN-gpu.md`. It has no boot arg (the FD is the switch), so it uses the two-boot pattern with **no GPU code at all**:
- G3a-1: touch4/5 image + new FD only, `sheng-log=0`. The owner checks the lock and home screens and the picture (same as the base).
- G3a-2: the same image with `sheng-log=1`; the pulled log must show the DarwinBoot window found and the same memory map as the base apart from the split.
Only after G3a-2 may G3 (`sheng-gpu-power=4`) run on that FD. Rollback = boot any earlier image (RAM-only `fastboot boot`, nothing flashed).
The 4.75 GiB XNU window (HANDOFF-touch4.md side finding) is separate (amethyst-dram-map) and is not changed here.
