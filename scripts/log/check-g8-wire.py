#!/usr/bin/env python3
"""G8a wire check: the plugin's hand-off calls (gpuscanout::Client in NativeAdrenoMetal) against NativeGOPWire.h.
Reads the unstripped plugin of the pinned add-on (2d9c3790), disassembles Client::open/serveOne with llvm-objdump and checks
each transport call's selector, input size and output size, and serveOne's field offsets in the swap record. Read-only."""
import re, subprocess, sys, pathlib
# G8a boot 1 (2026-12-11): the image carries the W4 add-on = M1's plugin (make-w4-addon.py takes ~/unixnu/gpu-addon), so the default is M1's
# unstripped plugin; an argument checks another (the first run checked 2d9c3790's).
PLUGIN = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path.home() / "unixnu/gpu-addon/NativeAdrenoMetal.unstripped"
WIRE = pathlib.Path(__file__).resolve().parents[2] / "drivers/NativeMobileDisplay/NativeGOPWire.h"
def main():
    w = WIRE.read_text()
    need = ["struct NGPWait {uint64_t timeout_ms;};",
            "struct NGPSwap {uint64_t sequence,address,bytes,stride;uint32_t width,height,format,reserved;};",
            "struct NGPComplete {uint64_t sequence;uint32_t status,reserved;};",
            "struct NGPMode {uint32_t version,format;uint64_t width,height,stride,bytes;};",
            "NGP_METHOD_MODE=0,NGP_METHOD_PRESENT=1,NGP_METHOD_WAIT_SWAP=2,NGP_METHOD_COMPLETE_SWAP=3"]
    bad = [n for n in need if n not in w]
    if bad: sys.exit("FAIL wire header changed: " + "; ".join(bad))
    nm = subprocess.run(["llvm-nm", "-C", str(PLUGIN)], capture_output=True, text=True, check=True).stdout
    sym = {m.group(2): int(m.group(1), 16) for m in re.finditer(r"^([0-9a-f]+) t (gpuscanout::Client::\w+|gpupresent::Presenter::Presenter)\(", nm, re.M)}
    lo, hi = sym["gpuscanout::Client::open"], sym["gpupresent::Presenter::Presenter"]
    dis = subprocess.run(["llvm-objdump", "-d", "--no-show-raw-insn", f"--start-address={lo:#x}", f"--stop-address={hi:#x}", str(PLUGIN)],
                         capture_output=True, text=True, check=True).stdout.splitlines()
    calls = []   # (selector, x3 input size, x5 output size) for each indirect call through the transport with w1 < 0x10
    for i, line in enumerate(dis):
        if not re.search(r"\tblr\tx[89]$", line): continue
        regs = {}
        for prev in dis[max(0, i - 8):i]:
            m = re.search(r"\tmov\t[wx]([1-5]), #(0x[0-9a-f]+|\d+)", prev)
            if m: regs[int(m.group(1))] = int(m.group(2), 0)
        if 1 in regs and regs[1] < 0x10: calls.append((regs[1], regs.get(3, 0), regs.get(5, 0)))
    want = {(0, 0, 40), (2, 8, 48), (3, 16, 0)}
    got = set(calls)
    text = "\n".join(dis)
    # serveOne's reads of the 48-byte swap record at sp+0x30: sequence +0 (into complete), address/bytes +8/+0x10, stride +0x18,
    # width/height/format +0x20/+0x24/+0x28
    # G8b-2 (2026-12-16): any register, but the load width must be the field's (x = 64-bit, w = 32-bit); the CI build of the G8b-2 plugin
    # (run 49524787721) reads the same offsets into other registers. The wait's output buffer must be that sp+0x30 record.
    offs = [r"add\tx4, sp, #0x30\b", r"ldp\tx\d+, x\d+, \[sp, #0x38\]", r"ldr\tx\d+, \[sp, #0x48\]", r"ldr\tw\d+, \[sp, #0x50\]",
            r"ldr\tw\d+, \[sp, #0x54\]", r"ldr\tw\d+, \[sp, #0x58\]", r"ldr\tx\d+, \[sp, #0x30\]", r"mov\tw1, #0x3\b", r"mov\tw3, #0x10\b"]
    serve = re.search(r"^[0-9a-f]+ <__ZN10gpuscanout6Client8serveOneEy>:\n(.*?)(?=^[0-9a-f]+ <|\Z)", text, re.M | re.S)
    if not serve: sys.exit("FAIL serveOne not found in the disassembly")
    miss = [o for o in offs if not re.search(o, serve.group(1))]   # serveOne's body only (open reads its own record at sp+0x50)
    if got != want or miss:
        sys.exit(f"FAIL plugin calls {sorted(got)} (want {sorted(want)}), missing reads {miss}")
    print("PASS G8a wire: mode out 40 = NGPMode, wait in 8/out 48 = NGPWait/NGPSwap, complete in 16 = NGPComplete; "
          "swap fields +0 seq +8 address +0x10 bytes +0x18 stride +0x20 width +0x24 height +0x28 format")
if __name__ == "__main__": main()
