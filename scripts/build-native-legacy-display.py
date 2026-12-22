#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# M5 display archive: build/native-legacy-display/libNativeLegacyDisplay.late.a + build-report.json, as build-xnu-4k-baseline.sh
# (CONFIG_XNU_NATIVE_LEGACY_DISPLAY=y) checks them. Restored from this repository's 2aebbd7 scripts/build-native-legacy-display.py
# (itself from Allenwdk/UniXNU-uke) and adapted to the current tree:
#  - paths: kits/XnuPrelink, build/xnu-prelink, kits/amethyst (= package/); llvm-objcopy from PATH, not Homebrew;
#  - the device fork drivers/NativeMobileDisplay (11-02 checkpoint 140c844) is linked into the tree as drivers/NativeMobileDisplay;
#  - the generated ABI header also declares slot 301 getRefreshAttributes(uint64_t *, bool), which the fork overrides;
#  - the owned slot set is the fork's: 0,1,7,14,84,86,87,141,155,184,188,288,290,296,301 plus the nine abstract slots (242 is no
#    longer overridden);
#  - qualified base calls of owned slots (IOMobileFramebufferLegacy::start and so on) are bound to the original vtable entry of that
#    slot, read from the audit;
#  - the probe is package/AmethystDisplayOnlyProbe.cpp (no peripheral probes, no GOP presenter), and it defines the vsync and refresh
#    hooks as panicking stubs, so no unqualified original address is bound for them;
#  - no HID, keystore, touch, presenter or uke stub objects; BootScanoutOwnership.c supplies the boot_progress_* scanout hooks.
#  - touch stage 1a: NativeHidInput is compiled from a build-directory copy of the pinned checkout with patches/ShengHidInput/0001
#    (In Range) and 0002 (non-PAC edge copy of exactly 220 slots, class checked) applied, checked by hash; the checkout stays clean.
#    package/AmethystTouchHooks.cpp supplies the real touch sink and Built-In checkpoint (software only, audited like the HID objects).
"""Build the display-only Legacy archive bound to the unchanged original IOMobileFramebufferLegacy."""
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'build/native-legacy-display'
OUT.mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(ROOT / 'kits/XnuPrelink'))
from native_prelink import macho, backed_offset, exports  # noqa: E402

DEVICE = Path(os.environ.get('UNIXNU_DEVICE') or (ROOT / 'kits/amethyst').resolve().parent)
if os.environ.get('XNU_NATIVE_LEGACY_DISPLAY', '1') == '0':
    # Linked only with CONFIG_XNU_NATIVE_LEGACY_DISPLAY=y; every other build of this board skips it (as build-arm-driver.py does).
    print('build-native-legacy-display: skipped (XNU_NATIVE_LEGACY_DISPLAY is off)')
    sys.exit(0)


def run(cmd, **kw):
    return subprocess.check_output([str(x) for x in cmd], timeout=300, **kw)


def require(value, why):
    if not value:
        raise SystemExit('build-native-legacy-display: ' + why)


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


# The fork, under the name build-arm-driver.py looks for. A symlink in the generated tree only; recreated on every run.
fork = ROOT / 'drivers/NativeMobileDisplay'
target = DEVICE / 'drivers/NativeMobileDisplay'
require((target / 'NativeLegacyDisplay.cpp').is_file(), f'device fork missing: {target}')
if fork.is_symlink() and fork.resolve() != target.resolve():
    fork.unlink()
if not fork.exists():
    fork.symlink_to(target)
require(fork.resolve() == target.resolve(), 'drivers/NativeMobileDisplay must be the device fork')

# Every object is compiled with the kernel's own IOPlatformExpert C++ recipe (as build-arm-driver.py does), plus
# -Wno-missing-designated-field-initializers: this host clang flags the kernel's own KALLOC_TYPE_DEFINE headers under -Wextra.
record = json.loads((ROOT / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json').read_text().strip().rstrip(','))


# G8a (PLAN-gpu-G8.md 3.1-3.3): XNU_G8_PRESENTER=1 builds the G8 display archive: the probe with AMETHYST_G8_PRESENTER=1 (the hand-off
# presenter created at phase 4 with sheng-fb-gpu=1) plus NativeGOPPresenter.o, late-staged like the display object. Unset: the display-only
# archive as before: the probe's code is the same except __LINE__ constants (the G8 blocks shift line numbers); the presenter is
# neither compiled nor referenced.
G8 = os.environ.get('XNU_G8_PRESENTER', '0') == '1'
# G8c (PLAN-gpu-G8.md §13.19; AMETHYST_G8C=1, G8 archive only): the vsync sender and setDisplayRefreshProperties are bound to their original
# addresses after the proofs below (-820 and no archive on any mismatch); the probe's panicking stubs are compiled out; the display, the
# presenter and the probe get AMETHYST_G8C=1 (the vsync judge, [g8v]/[g8s], refresh at 60 Hz).
G8C = os.environ.get('AMETHYST_G8C', '0') == '1'
# G8d (PLAN-gpu-G8.md §13.27; AMETHYST_G8D=1, needs G8C): the changed area of each frame (NativeGOPDamage.h) in the display driver and the
# presenter, the larger hand-off records, the [g8y] row.
G8D = os.environ.get('AMETHYST_G8D', '0') == '1'
if G8D and not G8C: raise SystemExit('AMETHYST_G8D needs AMETHYST_G8C')
# G8d boot 2 (PLAN-gpu-G8.md section 13.29 B1; AMETHYST_G8D2=1, needs G8D): the display power request (original slot 229, which the
# power controller's request_power_change calls with the state) is owned: it records the state and asks the panel (AmethystPanel.cpp,
# weak) to turn off or on, then calls the original slot 229.
G8D2 = os.environ.get('AMETHYST_G8D2', '0') == '1'
if G8D2 and not G8D: raise SystemExit('AMETHYST_G8D2 needs AMETHYST_G8D')
G8_DEFINES = (('AMETHYST_G8C=1',) if G8C else ()) + (('AMETHYST_G8D=1',) if G8D else ()) + (('AMETHYST_G8D2=1',) if G8D2 else ())
if G8C and not G8:
    raise SystemExit('G8c needs the G8 display archive (XNU_G8_PRESENTER=1)')


def compile_cpp(source, output, language=None, include=None, defines=()):
    cmd = []
    args = record['arguments']
    i = 0
    while i < len(args):
        value = args[i]
        if value == record['file']:
            cmd += (['-x', language] if language else []) + [str(source)]
        elif value == '-o':
            cmd += ['-o', str(output)]
            i += 1
        elif value == '-Xclang' and args[i + 1].startswith('-W'):
            i += 1
        elif not value.startswith('-W'):
            cmd.append(value)
        i += 1
    cmd += ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-unnecessary-virtual-specifier', '-Wno-c99-designator',
            '-Wno-reorder-init-list', '-Wno-deprecated-enum-enum-conversion', '-Wno-missing-designated-field-initializers',
            '-I', str(ROOT / '.cache/xnu-work/osfmk')] + (['-I', str(include)] if include else []) + [f'-D{d}' for d in defines]
    (OUT / (Path(output).stem + '-compile-command.json')).write_text(json.dumps(cmd, indent=2) + '\n')
    result = subprocess.run(cmd, cwd=record['directory'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=300)
    (OUT / (Path(output).stem + '-compile.log')).write_text(result.stdout)
    require(result.returncode == 0, f'compile {Path(source).name}:\n' + '\n'.join(l for l in result.stdout.splitlines() if 'error:' in l)[:3000])


print(run(['python3', ROOT / 'scripts/audit-mobile-graphics-legacy.py'], text=True), end='')
audit_path = ROOT / 'build/display-analysis/mobile-graphics-legacy-abi.json'
audit = json.loads(audit_path.read_text())
pure = audit['abstract_slots']
methods = audit['methods']
require(audit['legacy_virtual_entries'] == 358 and len(methods) == 358 and pure == [211, 213, 245, 246, 306, 307, 337, 338, 345],
        'audit: 358 slots with the nine abstract leaves')
OWNED = sorted([0, 1, 7, 14, 84, 86, 87, 141, 155, 184, 188, 288, 290, 296, 301] + ([229] if G8D2 else []) + pure)

header = '''// SPDX-License-Identifier: BSD-2-Clause-Patent
// Generated by scripts/build-native-legacy-display.py. Opaque ABI storage for the exact original class, not source-level access
// to its private fields. The actual original metadata supplies its full Framebuffer/Service/IOService ancestry. Only qualified
// base prototypes may be called from source; opaque entries are original dispatch targets only.
#pragma once
#include <IOKit/IOService.h>
#include <libkern/libkern.h>
struct OriginalLegacySwapRequest;
class IOMobileFramebufferLegacy : public IOService {
 OSDeclareAbstractStructors(IOMobileFramebufferLegacy)
 unsigned char originalPrivate[0x18a0-sizeof(IOService)];
public:
 // Both fields are qualified by the complete original slot-249 getter.
 // This modifies this object's own mode state, never a vtable or executable.
 void installBootDimensions(uint32_t width,uint32_t height) {
  *reinterpret_cast<uint32_t *>(reinterpret_cast<unsigned char *>(this)+5808)=width;
  *reinterpret_cast<uint32_t *>(reinterpret_cast<unsigned char *>(this)+5812)=height;
 }
 const OriginalLegacySwapRequest *pendingSwapRequest() const {
  const OriginalLegacySwapRequest *request=nullptr;
  memcpy(&request,reinterpret_cast<const unsigned char *>(this)+5480,sizeof(request));return request;
 }
 // The real normal scanout backend removes its pending head before calling
 // slot 295. Slot 312 is a discard path (terminal state 8), not presentation.
 // Limit this offline adapter to the observed single-entry queue and retain
 // exactly the original queue's reference for the original completion body.
 bool activateOnlyPendingSwap(const OriginalLegacySwapRequest *request) {
  auto self=reinterpret_cast<unsigned char *>(this);
  auto bytes=reinterpret_cast<const unsigned char *>(request);
  const void *current=nullptr,*head=nullptr,*tail=nullptr,*next=nullptr,*previous=nullptr;
  memcpy(&current,self+5472,8);memcpy(&head,self+5480,8);memcpy(&tail,self+5488,8);
  if(!request || current || head!=request)return false;
  memcpy(&next,bytes+2960,8);memcpy(&previous,bytes+2968,8);
  if(next || previous!=self+5480 || tail!=bytes+2960)return false;
  memcpy(self+5472,&request,8);
  const void *empty=nullptr,*emptyTail=self+5480;
  memcpy(self+5480,&empty,8);memcpy(self+5488,&emptyTail,8);return true;
 }
 void free() override;
 bool init(OSDictionary *properties=nullptr) override;
 IOReturn setProperties(OSObject *) override;
 void systemWillShutdown(IOOptionBits) override;
 IOService *probe(IOService *,SInt32 *) override;
 bool start(IOService *) override;
 void stop(IOService *) override;
 IOWorkLoop *getWorkLoop() const override;
 IOReturn newUserClient(task_t,void *,UInt32,IOUserClient **) override;
 IOReturn setPowerState(unsigned long,IOService *) override;
'''
named = {
    184: ' virtual bool isMainDisplay();\n',
    188: ' virtual IOReturn getDotPitch(uint32_t *);\n',
    213: ' virtual IOReturn supportedFrameInfo(uint32_t,uint32_t *,char *,uint32_t *)=0;\n',
    242: ' virtual IOReturn copyDefaultSurfacePortName(task_t,uint32_t *);\n',
    249: ' virtual void getDisplayDimensions(uint32_t *,uint32_t *);\n',
    288: ' virtual bool startHardware();\n',
    290: ' virtual void kickSwapQueue();\n',
    295: ' virtual void completeCurrentSwap();\n',
    296: ' virtual bool validateSwap(const OriginalLegacySwapRequest *);\n',
    301: ' virtual bool getRefreshAttributes(uint64_t *,bool);\n',
    337: ' virtual IOReturn collectCompletionReports(uint32_t,void *,uint32_t *,uint32_t)=0;\n',
}
if G8D2:
    named[229] = ' virtual IOReturn requestPowerChange(uint64_t,void *);\n'
for i in range(168, 358):
    if i in named:
        header += named[i]
    elif i in pure:
        header += f' virtual __attribute__((noreturn)) void opaque{i}()=0;\n'
    else:
        header += f' virtual __attribute__((deprecated("Unclassified ABI: never call from source"))) void opaque{i}();\n'
header += '};\nstatic_assert(sizeof(IOMobileFramebufferLegacy)==0x18a0,"Actual original instance extent");\n'
(OUT / 'OriginalLegacyFramebufferABI.h').write_text(header)

obj = OUT / 'NativeLegacyDisplay.o'
compile_cpp(fork / 'NativeLegacyDisplay.cpp', obj, include=OUT, defines=G8_DEFINES)
raw = obj.read_bytes()
image = macho(raw)


def symbol_table(data, info):
    st = next(p for c, p, _ in info['commands'] if c == 2)
    sy, count, strings, _ = struct.unpack_from('<4I', data, st + 8)
    out = []
    for i in range(count):
        ix, kind, section, _, va = struct.unpack_from('<IBBHQ', data, sy + i * 16)
        out.append((data[strings + ix:data.index(b'\0', strings + ix)].decode(), va, kind))
    return out


symbols = symbol_table(raw, image)
vtable = next(va for name, va, _ in symbols if name == '__ZTV19NativeLegacyDisplay')
relocations = {}
for segment in image['segments']:
    for sec in segment['sections']:
        if sec['va'] <= vtable < sec['va'] + sec['size']:
            ro, rc = struct.unpack_from('<2I', raw, sec['command_offset'] + 56)
            for i in range(rc):
                offset, bits = struct.unpack_from('<2I', raw, ro + i * 8)
                if bits >> 27 & 1 and bits >> 28 == 0 and bits >> 25 & 3 == 3:
                    relocations[sec['va'] + offset] = symbols[bits & 0xffffff][0]
compiled = [relocations.get(vtable + 16 + i * 8) for i in range(358)]
require(all(compiled) and vtable + 16 + 358 * 8 not in relocations, 'exact 358-entry vtable')

candidate = ROOT / 'build/xnu-prelink/native-owner-mobile-graphics-candidate.macho'
require(candidate.exists(), 'reference candidate missing')
old = candidate.read_bytes()
old_image = macho(old)
names = {n: v for v, group in exports(old, old_image).items() for n in group}


def read(va, n):
    at = backed_offset(old_image['segments'], va, n, len(old))
    return old[at:at + n]


bindings = {'__ZN25IOMobileFramebufferLegacyC2EPK11OSMetaClass': 0xfffffff0057865cc,
            '__ZN25IOMobileFramebufferLegacyD2Ev': 0xfffffff005786618,
            '__ZN25IOMobileFramebufferLegacy10gMetaClassE': 0xfffffff006b35940,
            '__ZTV25IOMobileFramebufferLegacy': int(audit['legacy_vptr'], 16) - 16}
owned = []
native = []
for i, name in enumerate(compiled):
    expected = int(methods[i]['address'], 16)
    if name.startswith(('__ZN19NativeLegacyDisplay', '__ZNK19NativeLegacyDisplay')):
        owned.append(i)
    elif '25IOMobileFramebufferLegacy' in name:
        require(i not in pure, 'no unresolved original abstract backend target')
        bindings[name] = expected
    else:
        require(i < 168 and names.get(name) == expected, f'actual inherited native base symbol {i} {name}')
        native.append(i)
require(owned == OWNED, f'exact owned method set: got {owned}')
undefined = {n for n, _, k in symbols if k == 1 and 'IOMobileFramebufferLegacy' in n}
require(undefined == set(bindings), f'all and only actual original-class imports qualified: missing {sorted(undefined - set(bindings))}')
# Qualified base calls (IOMobileFramebufferLegacy::start and so on) compile, under the kernel's -fapple-kext ABI, to an indirect call
# through the original class's own vtable (__ZTV25IOMobileFramebufferLegacy, bound above to the audited original vtable). Every such
# load must address a real original slot, and the slot-301 override must call exactly original slot 301.
listing = run(['llvm-objdump', '-d', '-r', '--no-show-raw-insn', obj], text=True)
base_calls = {}
function = None
pending = False
for line in listing.splitlines():
    m = re.match(r'^[0-9a-f]+ <(.+)>:$', line)
    if m:
        function, pending = m.group(1), False
        continue
    if 'ARM64_RELOC_GOT_LOAD_PAGEOFF12' in line and line.rstrip().endswith('__ZTV25IOMobileFramebufferLegacy'):
        pending = True
        continue
    m = re.search(r'\tldr\tx\d+, \[x\d+, #0x([0-9a-f]+)\]', line)
    if pending and m:
        offset = int(m.group(1), 16)
        require(offset >= 16 and (offset - 16) % 8 == 0 and (offset - 16) // 8 < 358, f'base vtable load in range: {function} {offset:#x}')
        slot = (offset - 16) // 8
        require(slot not in pure, f'no base call into abstract slot {slot} ({function})')
        base_calls.setdefault(function, []).append(slot)
        pending = False
refresh = base_calls.get('__ZN19NativeLegacyDisplay20getRefreshAttributesEPyb')
require(refresh == [301], f'slot-301 override calls original slot 301 only: {refresh}')
if G8D2:
    power = base_calls.get('__ZN19NativeLegacyDisplay18requestPowerChangeEyPv')
    require(power == [229], f'G8d2: the slot-229 override calls original slot 229 only: {power}')
    # The original slot 229 (disassembled 2026-12-20): saves (self, state, arg), loads the command gate at self+5640 and the action at
    # vtable +2752 (slot 344), runs it through the gate's vtable +232 with (state, arg, 0, 0) and returns its IOReturn.
    p229 = int(methods[229]['address'], 16)
    require(read(p229, 12) == bytes.fromhex('ff8301d1fd7b05a9fd430191') and read(p229 + 0x28, 4) == bytes.fromhex('09054bf9')
            and read(p229 + 0x34, 4) == bytes.fromhex('086145f9') and read(p229 + 0x94, 4) == bytes.fromhex('087540f9'),
            'G8d2: original slot 229 is the gated (state, arg) power request')
for name, address, field, wide in [
        ('descriptor', 0xfffffff004b9ead0, 48, True), ('width', 0xfffffff004b9ebbc, 88, True),
        ('height', 0xfffffff004b9ebc4, 96, True), ('stride', 0xfffffff004b9ebd4, 104, True),
        ('allocation', 0xfffffff004b9ebfc, 144, True), ('format', 0xfffffff004b9ebac, 128, False),
        ('planes', 0xfffffff004b9ebf4, 152, False)]:
    expected = (0xf9400000 if wide else 0xb9400000) | ((field // (8 if wide else 4)) << 10)
    require(read(address, 8) == struct.pack('<2I', expected, 0xd65f03c0), 'exact original surface getter ' + name)
    bindings['_native_legacy_surface_' + name] = address


def branch(pc):
    word = struct.unpack('<I', read(pc, 4))[0]
    require(word & 0xfc000000 == 0x94000000, 'actual protected base call')
    value = word & 0x3ffffff
    return pc + 4 * (value - (1 << 26) if value & (1 << 25) else value)


require(branch(0xfffffff0057865fc) == 0xfffffff00577b510 and branch(0xfffffff005786630) == 0xfffffff00577b55c,
        'original protected Legacy C2/D2 call their original Service bases')
require(read(0xfffffff005787ef8, 16) == bytes.fromhex('080040f9088144f900013fd6e0000037'), 'original bool start_hardware() call and result check')
getter = int(methods[249]['address'], 16)
for offset, field in [(0x30, 5808), (0x58, 5812)]:
    require(struct.unpack('<I', read(getter + offset, 4))[0] == 0xb9400000 | ((field // 4) << 10) | (8 << 5) | 8,
            'actual original width/height getter fields')
require(int(methods[295]['address'], 16) == 0xfffffff005795b88 and
        read(0xfffffff005795b98, 16) == bytes.fromhex('e00740f9280080520101001272d3ff97'),
        'original slot-295 passes true to the normal current completion body')
require(read(0xfffffff00578aa7c, 24) == bytes.fromhex('080040f9084545f9030080d2e20303aa0400805200013fd6'),
        'original completion calls optional report slot 337 with null outputs and zero limit')
require(read(0xfffffff005777e9c, 16) == bytes.fromhex('080040f908e142f900013fd6c0000036'),
        'original isMainDisplay dispatch uses only self and tests boolean bit zero')
# The refresh and vsync hooks are panicking stubs in the probe, never original addresses (G8c: bound after these proofs).
require(not ({'_native_legacy_vsync_notify', '_native_legacy_set_refresh_properties'} & set(bindings)), 'refresh/vsync hooks are not bound')
G8C_SENDER, G8C_REFRESH = 0xfffffff005796720, 0xfffffff00579ebb8
if G8C:
    def g8c_need(ok, what):
        if not ok:
            raise SystemExit(f'G8c verdict=-820: vsync binding refused: {what} (no archive, no image)')
    def word(va):
        return struct.unpack('<I', read(va, 4))[0]
    def bl_target(pc):
        x = word(pc)
        g8c_need(x & 0xfc000000 == 0x94000000, f'a BL at {pc:#x}')
        v = x & 0x3ffffff
        return pc + 4 * (v - (1 << 26) if v & (1 << 25) else v)
    g8c_need(hashlib.sha256(read(G8C_SENDER, 404)).hexdigest() == '59f1a7b1dfc47530395b0827e306ffdf5fb2fc27587084f9a4d133dd9b09565f',
             'the vsync sender is the original 404 bytes (sha256 59f1a7b1)')
    g8c_need(hashlib.sha256(read(G8C_REFRESH, 484)).hexdigest() == '00a13a4c8f2e6922046e179e60e95e669702c35618e1da9efdc0134d5407a2a2',
             'setDisplayRefreshProperties is the original 484 bytes (sha256 00a13a4c)')
    g8c_need(word(G8C_SENDER - 4) == 0xd65f03c0 and word(G8C_REFRESH - 4) == 0xd65f03c0 and word(G8C_SENDER) == 0xd10203ff and word(G8C_REFRESH) == 0xd10203ff,
             'both start right after a ret with their own prologue')
    g8c_need([word(0xfffffff00578a8b8 + 4 * i) for i in range(3)] == [0xf9408001, 0xf9408402, 0xf9408803],
             'the original caller passes this+256 (count), this+264 (time), this+272 (interval)')
    g8c_need(bl_target(0xfffffff00578a8c4) == 0xfffffff00578b06c and bl_target(0xfffffff00578b098) == G8C_SENDER,
             'slot 346 calls the forwarder, the forwarder calls the sender')
    g8c_need(struct.unpack('<Q', read(0xfffffff005f39040, 8))[0] == 0xfffffff00578a428, 'vtable slot 346 is the swap-retire pump 0x578a428')
    for base, n in [(G8C_SENDER, 404), (G8C_REFRESH, 484), (0xfffffff00578b06c, 0x40)]:
        for i in range(0, n, 4):
            x = word(base + i)
            g8c_need(not (x in (0xd503233f, 0xd50323bf, 0xd503237f, 0xd50323ff) or (x & 0xffffff3f) == 0xd503241f or (x & 0xfffff000) == 0xdac10000),
                     f'no PAC or BTI instruction ({base + i:#x})')
    bindings['_native_legacy_vsync_notify'] = G8C_SENDER
    bindings['_native_legacy_set_refresh_properties'] = G8C_REFRESH
    print('PASS G8c binding proofs: sender 59f1a7b1 + refresh 00a13a4c, caller loads, forwarder, slot 346, no PAC/BTI: bound', flush=True)

def code(data):
    info = macho(data)
    sec = next(s for g in info['segments'] for s in g['sections'] if s['name'] == '__text')
    return data[sec['fileoff']:sec['fileoff'] + sec['size']]


# display3: UniXNU ShengHidInput NativeHidInput (pinned 71a40e76) for synthetic Home presses (package/AmethystHomeOnce.cpp, only with
# amethyst-home-once=N). Every check of UniXNU scripts/build-sheng-hid-input.py is repeated here against the HID reference candidate
# (same original kernelcache as the display audit); the linked kernel is checked again after the build.
HID_REVISION = '71a40e76daeae1bb4127546f96ffa7339c7a06ff'
hid_tree = ROOT / 'drivers/ShengHidInput'
hid_source_dir = (ROOT / 'components.toml').resolve().parent / 'drivers/ShengHidInput'
require((hid_source_dir / 'NativeHidInput.cpp').is_file(), f'ShengHidInput checkout missing: {hid_source_dir}')
require(run(['git', '-C', hid_source_dir, 'rev-parse', 'HEAD'], text=True).strip() == HID_REVISION and
        not run(['git', '-C', hid_source_dir, 'status', '--porcelain'], text=True).strip(), 'ShengHidInput at the pinned revision, unmodified')
if hid_tree.is_symlink() and hid_tree.resolve() != hid_source_dir.resolve():
    hid_tree.unlink()
if not hid_tree.exists():
    hid_tree.symlink_to(hid_source_dir)
# The build copy: pinned source + the device's ShengHidInput patches, in order. Its hash is fixed here, so a changed patch or source stops
# the build instead of linking something unreviewed.
HID_PATCHED_SHA256 = '801da9768af75d0d2689401301153cfdf524c7e0b5bb4e4aecf20f1e9be734d6'
# H1c (PLAN-h1.md; AMETHYST_H1C=1): + 0003, the separate built-in Consumer Control button device (amethyst-buttons=2) and the keyboard
# event rows. Other stages keep 0001 + 0002 and their hash.
HID_H1C = os.environ.get('AMETHYST_H1C') == '1'
if HID_H1C:
    HID_PATCHED_SHA256 = 'd8c842a36c1573fbce6d8a412afedc98bb4cf37fa9bf34a7cbf2eb45bf7b6cec'
# W5c A4 (owner 2026-12-23; AMETHYST_W5D=1, H1c builds only): + 0004, the narrow bottom edge band and the bottom-row tap rows (both only with
# amethyst-webkit-lc bit 64 at run time). Other stages keep their patches and hashes.
HID_W5D = os.environ.get('AMETHYST_W5D') == '1'
if HID_W5D:
    require(HID_H1C, 'AMETHYST_W5D needs AMETHYST_H1C (0004 applies on top of 0003)')
    HID_PATCHED_SHA256 = '40cf307cc93e2f91a1e1e1a7e2336b6c9cb44ab4c7595451506e06e7e391656c'
# W5c A5 (owner 2026-12-23; AMETHYST_W5E=1, W5d builds only): + 0005, digit keys on Volume Up (amethyst-webkit-lc bit 512), Home on a long
# Volume Down (bit 1024), and A4's narrow bottom band only with bit 2048 (48 px again otherwise; bit 64 = the [w5t] rows alone).
HID_W5E = os.environ.get('AMETHYST_W5E') == '1'
if HID_W5E:
    require(HID_W5D, 'AMETHYST_W5E needs AMETHYST_W5D (0005 applies on top of 0004)')
    HID_PATCHED_SHA256 = '24b2d5dc7bb45555d1c1ca39690cb77e5e6423d80255c3d860892b1ac49f2e1e'
# W5c A6 (owner overnight 2026-12-23; AMETHYST_W5F=1, W5e builds only): + 0006, the digit guide flag (drawn by the GPU probe on bit 4096), no
# Volume Up keyboard row while digit keys are on, [w5t] rows only on the 123 row outside the space bar.
HID_W5F = os.environ.get('AMETHYST_W5F') == '1'
if HID_W5F:
    require(HID_W5E, 'AMETHYST_W5F needs AMETHYST_W5E (0006 applies on top of 0005)')
    HID_PATCHED_SHA256 = 'c45024649da596f1a6dcbb90267c0793fd1628265334f9dcdc64ac76cdf85f37'
hid_patches = sorted(p for p in (DEVICE / 'patches/ShengHidInput').glob('*.patch') if HID_H1C or not p.name.startswith('0003')
                     if HID_W5D or not p.name.startswith('0004')
                     if HID_W5E or not p.name.startswith('0005')
                     if HID_W5F or not p.name.startswith('0006'))
require([p.name[:4] for p in hid_patches] == (['0001', '0002', '0003', '0004', '0005', '0006'] if HID_W5F else ['0001', '0002', '0003', '0004', '0005'] if HID_W5E else ['0001', '0002', '0003', '0004'] if HID_W5D else ['0001', '0002', '0003'] if HID_H1C else ['0001', '0002']),
        f'ShengHidInput patches 0001 and 0002 (H1c: and 0003; W5d: and 0004; W5e: and 0005; W5f: and 0006) only: {[p.name for p in hid_patches]}')
hid_build = OUT / 'ShengHidInput-patched'
hid_build.mkdir(exist_ok=True)
(hid_build / 'NativeHidInput.cpp').write_bytes((hid_source_dir / 'NativeHidInput.cpp').read_bytes())
for patch in hid_patches:
    # patch(1), not git apply: inside the UniXNU checkout's out/ tree git apply resolves paths from that repository's root and skips them.
    run(['patch', '-p1', '--forward', '--no-backup-if-mismatch', '-d', hid_build, '-i', patch])
require(sha(hid_build / 'NativeHidInput.cpp') == HID_PATCHED_SHA256, f'patched NativeHidInput copy: {sha(hid_build / "NativeHidInput.cpp")}')
require(run(['git', '-C', hid_source_dir, 'rev-parse', 'HEAD'], text=True).strip() == HID_REVISION and
        not run(['git', '-C', hid_source_dir, 'status', '--porcelain'], text=True).strip(), 'ShengHidInput checkout still pinned and clean')
hid_candidate = ROOT / 'build/xnu-prelink/native-owner-ufs-cpu-desktop-v9-hid-init-candidate.macho'
hb = hid_candidate.read_bytes()
hplan = json.loads(hid_candidate.with_suffix('.json').read_text())
hm = macho(hb)
require(hashlib.sha256(hb).hexdigest() == hplan['candidate_sha256'], 'HID reference candidate matches its plan')
require(hplan['original_executable_sha256']['com.apple.iokit.IOHIDFamily'] == '7e4c5104814f2e773d5be13d092dec53ee44ba5a61a81264b229780406e86b72',
        'exact original IOHIDFamily')
require(hplan['original_sha256'] == json.loads(candidate.with_suffix('.json').read_text())['original_sha256'], 'HID and display candidates share the original kernelcache')


def hread(va, n):
    at = backed_offset(hm['segments'], va, n, len(hb))
    return hb[at:at + n]


hnames = {n: a for a, ns in exports(hb, hm).items() for n in ns}
he = next(e for e in hplan['extents'] if e['module'] == 'com.apple.iokit.IOHIDFamily' and e['segment'] == '__TEXT_EXEC')
require(hashlib.sha256(hread(he['va'], he['size'])).hexdigest() == hplan['original_executable_sha256']['com.apple.iokit.IOHIDFamily'],
        'complete original HID instructions unchanged')
HID_VPTR = 0xfffffff005d045c0
hmethods = struct.unpack('<207Q', hread(HID_VPTR, 207 * 8))
hbase = struct.unpack('<168Q', hread(hnames['__ZTV9IOService'] + 16, 168 * 8))
require([i for i in range(168) if hmethods[i] != hbase[i]] == [0, 1, 7, 12, 14, 21, 23, 76, 81, 82, 86, 87, 91, 92, 93, 101, 132, 140],
        'exact original HID native-base overrides')
require([i for i, a in enumerate(hmethods) if a == hnames['___cxa_pure_virtual']] == [180] and all(hmethods) and hread(HID_VPTR + 207 * 8, 24) == bytes(24),
        'exact original 207-slot abstract device')
require(hread(0xfffffff004ad94f8, 0x20) == bytes.fromhex('fd7bbfa9fd0300912bd90094489100f008011791080000f9fd7bc1a8c0035fd6'), 'original protected HID constructor')
require(struct.unpack('<Q', hread(0xfffffff005d00f10, 8))[0] == hnames['__ZN9IOServiceC2EPK11OSMetaClass'], 'native protected constructor binding')
require(struct.unpack('<Q', hread(0xfffffff005d00f18, 8))[0] == hnames['__ZN9IOServiceD2Ev'], 'native protected destructor binding')
require(hread(0xfffffff004ad9aec, 0x34) == bytes.fromhex('680240f908a142f9e00313aae10314aa00013fd6680240f9603d003608d142f9e1630091e00313aa00013fd6a02d0035e00f40f9'),
        'original handleStart and report-descriptor ABI')
require(hmethods[181] == 0xfffffff004add0c4 and hread(0xfffffff004add110, 28) == bytes.fromhex('680240f9081543f9e00313aae20316aae30315aae40314aa00013fd6'),
        'original handleReport forwards timestamp, report, type and options')
# 0002's premise (touch stage 0 audit): IOHIDEventDriver and AppleUserHIDEventService have exactly 220 vtable slots, each found from its
# getMetaClass (slot 7), and slot 198 is IOHIDEventService::dispatchEvent, which both override.
def vt_slots(vt):
    n = 0
    while struct.unpack('<Q', hread(vt + 8 * n, 8))[0]:
        n += 1
    return n
for cls, vt, getmeta in (('IOHIDEventDriver', 0xfffffff005d06a68, 0xfffffff004af0a3c),
                         ('AppleUserHIDEventService', 0xfffffff005d012c0, 0xfffffff004acb110)):
    require(vt_slots(vt) == 220 and struct.unpack('<Q', hread(vt + 7 * 8, 8))[0] == getmeta, f'{cls}: 220 slots, getMetaClass at slot 7')
SVC_VT = 0xfffffff005d05e10
require(vt_slots(SVC_VT) == 219, 'IOHIDEventService: 219 slots')
dispatch_base = struct.unpack('<Q', hread(SVC_VT + 198 * 8, 8))[0]
require(dispatch_base == 0xfffffff004aee85c and
        len({dispatch_base, struct.unpack('<Q', hread(0xfffffff005d06a68 + 198 * 8, 8))[0],
             struct.unpack('<Q', hread(0xfffffff005d012c0 + 198 * 8, 8))[0]}) == 3, 'slot 198 dispatchEvent overridden by both classes')
hheader = """// Generated by scripts/build-native-legacy-display.py from the qualified original image; opaque private storage only.
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
class IOHIDDevice : public IOService {
 OSDeclareAbstractStructors(IOHIDDevice)
 unsigned char originalPrivate[0xd0-sizeof(IOService)];
public:
 using IOService::setProperty;
 IOReturn Dispatch(IORPC) override;
 void free() override;
 bool init(OSDictionary *properties=nullptr) override;
 bool setProperty(const OSSymbol *,OSObject *) override;
 bool willTerminate(IOService *,IOOptionBits) override;
 IOReturn configureReport(IOReportChannelList *,IOReportConfigureAction,void *,void *) override;
 IOReturn updateReport(IOReportChannelList *,IOReportUpdateAction,void *,void *) override;
 bool start(IOService *) override;
 void stop(IOService *) override;
 bool handleOpen(IOService *,IOOptionBits,void *) override;
 void handleClose(IOService *,IOOptionBits) override;
 bool handleIsOpen(const IOService *) const override;
 bool matchPropertyTable(OSDictionary *,SInt32 *) override;
 IOReturn message(UInt32,IOService *,void *) override;
 IOReturn newUserClient(task_t,void *,UInt32,OSDictionary *,IOUserClient **) override;
"""
for i in range(168, 207):
    if i == 171: hheader += ' virtual OSString *newTransportString() const;\n'
    elif i == 173: hheader += ' virtual OSString *newProductString() const;\n'
    elif i == 180: hheader += ' virtual IOReturn newReportDescriptor(IOMemoryDescriptor **) const=0;\n'
    elif i == 181: hheader += ' virtual IOReturn handleReport(IOMemoryDescriptor *,unsigned,IOOptionBits);\n'
    else: hheader += f' virtual __attribute__((deprecated("Unqualified prototype: never call from source"))) void opaque{i}();\n'
hheader += '};\nstatic_assert(sizeof(IOHIDDevice)==0xd0,"Original device instance size");\n'
(OUT / 'OriginalHidDeviceABI.h').write_text(hheader)
hid_obj = OUT / 'NativeHidInput.o'
compile_cpp(hid_build / 'NativeHidInput.cpp', hid_obj, include=OUT)
hraw = hid_obj.read_bytes()
him = macho(hraw)
hsymbols = symbol_table(hraw, him)
hvt = next(va for name, va, _ in hsymbols if name == '__ZTV14NativeHidInput')
hrel = {}
for segment in him['segments']:
    for sec in segment['sections']:
        if sec['va'] <= hvt < sec['va'] + sec['size']:
            ro, rc = struct.unpack_from('<2I', hraw, sec['command_offset'] + 56)
            for i in range(rc):
                offset, bits = struct.unpack_from('<2I', hraw, ro + i * 8)
                if bits >> 27 & 1 and bits >> 28 == 0 and bits >> 25 & 3 == 3:
                    hrel[sec['va'] + offset] = hsymbols[bits & 0xffffff][0]
hcompiled = [hrel.get(hvt + 16 + i * 8) for i in range(207)]
require(all(hcompiled) and hvt + 16 + 207 * 8 not in hrel, 'compiled exact 207-slot HID vtable')
hbindings = {'__ZN11IOHIDDeviceC2EPK11OSMetaClass': 0xfffffff004ad94f8, '__ZN11IOHIDDeviceD2Ev': 0xfffffff004ad9518,
             '__ZN11IOHIDDevice10gMetaClassE': 0xfffffff006ae6fa0, '__ZTV11IOHIDDevice': HID_VPTR - 16}
howned = []
for i, name in enumerate(hcompiled):
    if name.startswith(('__ZN14NativeHidInput', '__ZNK14NativeHidInput')):
        howned.append(i)
    elif '11IOHIDDevice' in name:
        hbindings[name] = hmethods[i]
    else:
        require(i < 168 and hnames.get(name) == hmethods[i], f'actual inherited native HID method {i}')
require(howned == [0, 1, 7, 14, 86, 87, 111, 171, 173, 180], f'only qualified HID methods overridden: {howned}')
hundefined = {n for n, _, k in hsymbols if k == 1 and '11IOHIDDevice' in n}
require(hundefined == set(hbindings), 'all and only actual original HID imports bound')
require(not (set(hbindings) & set(bindings)), 'HID and display bindings are disjoint')
bindings.update(hbindings)
hid_late = OUT / 'NativeHidInput.late.o'
run(['llvm-objcopy', '--remove-section=__DATA,__mod_init_func', '--globalize-symbol=__GLOBAL__sub_I_NativeHidInput.cpp', hid_obj, hid_late])
require(code(hraw) == code(hid_late.read_bytes()), 'HID instructions unchanged by late staging')
home_source = ROOT / 'kits/amethyst/AmethystHomeOnce.cpp'
compile_cpp(home_source, OUT / 'AmethystHomeOnce.o')
hooks_source = ROOT / 'kits/amethyst/AmethystTouchHooks.cpp'
compile_cpp(hooks_source, OUT / 'AmethystTouchHooks.o')
# The HID objects are pure software: no device memory, physical memory, IO mapping, SPMI or register access.
io = re.compile(r'(?i)map|phys|ml_io|pmap|DeviceMemory|withRange|spmi|_ml_|IOMapper|IODMA|InterruptEventSource|registerInterrupt')
for o in (hid_late, OUT / 'AmethystHomeOnce.o', OUT / 'AmethystTouchHooks.o'):
    imports = run(['llvm-nm', '-u', o], text=True).split()
    # Every symbol the code references (calls, GOT and page loads in __text); the class vtable's inherited IOService entries (for
    # example mapDeviceMemoryWithIndex) are data relocations and are not code references.
    listing = run(['llvm-objdump', '-d', '-r', '--no-show-raw-insn', o], text=True).splitlines()
    referenced = sorted({l.split()[-1] for l in listing if 'ARM64_RELOC_' in l})
    require(not [n for n in referenced if io.search(n)], f'{o.name} code references no IO or memory-mapping function: {[n for n in referenced if io.search(n)]}')
asm = OUT / 'original-bindings.S'
asm.write_text(''.join(f'.globl {name}\n.set {name}, {va:#x}\n' for name, va in sorted(bindings.items())))
sdk = run(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
run(['xcrun', 'clang', '-target', 'arm64-apple-ios17.0', '-isysroot', sdk, '-c', asm, '-o', OUT / 'original-bindings.o'])
late = OUT / 'NativeLegacyDisplay.late.o'
run(['llvm-objcopy', '--remove-section=__DATA,__mod_init_func', '--globalize-symbol=__GLOBAL__sub_I_NativeLegacyDisplay.cpp', obj, late])


require(code(raw) == code(late.read_bytes()), 'only the owned initializer section registration changes')

probe = ROOT / 'kits/amethyst/AmethystDisplayOnlyProbe.cpp'
ownership = ROOT / 'kits/amethyst/BootScanoutOwnership.c'
# display2: the AppleKeyStore stand-in (UniXNU AppleKeyStoreState) compiled here, late, with its amethyst publisher. Compiled from
# source rather than taken from build/apple-key-store-state: that component step runs after this script in board.toml.
keystore = ROOT / 'drivers/AppleKeyStoreState/NativeKeyStoreEvents.cpp'
keystore_state = ROOT / 'kits/amethyst/AmethystKeyStoreState.cpp'
compile_cpp(probe, OUT / 'AmethystDisplayOnlyProbe.o', defines=(('AMETHYST_G8_PRESENTER=1',) if G8 else ()) + G8_DEFINES)
presenter = ROOT / 'drivers/NativeMobileDisplay/NativeGOPPresenter.cpp'
presenter_late = OUT / 'NativeGOPPresenter.late.o'
if G8:
    compile_cpp(presenter, OUT / 'NativeGOPPresenter.o', defines=G8_DEFINES)
    run(['llvm-objcopy', '--remove-section=__DATA,__mod_init_func', '--globalize-symbol=__GLOBAL__sub_I_NativeGOPPresenter.cpp',
         OUT / 'NativeGOPPresenter.o', presenter_late])
    require(code((OUT / 'NativeGOPPresenter.o').read_bytes()) == code(presenter_late.read_bytes()), 'presenter instructions unchanged by late staging')
compile_cpp(ownership, OUT / 'BootScanoutOwnership.o', 'c++')
compile_cpp(keystore, OUT / 'NativeKeyStoreEvents.o')
compile_cpp(keystore_state, OUT / 'AmethystKeyStoreState.o')
keystore_late = OUT / 'NativeKeyStoreEvents.late.o'
run(['llvm-objcopy', '--remove-section=__DATA,__mod_init_func', '--globalize-symbol=__GLOBAL__sub_I_NativeKeyStoreEvents.cpp',
     OUT / 'NativeKeyStoreEvents.o', keystore_late])
require(code((OUT / 'NativeKeyStoreEvents.o').read_bytes()) == code(keystore_late.read_bytes()), 'keystore instructions unchanged by late staging')
# The stand-in and its publisher reach no hardware, storage or kext loading: only these kernel imports are allowed.
allowed = re.compile(r'^(__ZN(K)?(9IOService|12IOUserClient|8OSObject|11OSMetaClass|15OSMetaClassBase|15IORegistryEntry|8OSSymbol|18IOMemoryDescriptor)'
                     r'|__ZTV|_OSObject_typed_operator_(new|delete)$|___stack_chk_(fail|guard)$|_PE_parse_boot_argn$|_printf$'
                     r'|_native_aks_|_native_keyevents_|__GLOBAL__sub_I_NativeKeyStoreEvents)')
for o in ('NativeKeyStoreEvents.late.o', 'AmethystKeyStoreState.o'):
    imports = run(['llvm-nm', '-u', OUT / o], text=True).split()
    require(not [n for n in imports if not allowed.match(n)], f'{o} imports only IOKit object/registry calls: {[n for n in imports if not allowed.match(n)]}')
# The display-only probe must not reference any peripheral probe or the presenter.
forbidden = re.compile(r'sheng_[a-z_]+_probe|native_(touch|hid_input|keystore)_probe' + ('' if G8 else r'|native_gop_|NativeGOPPresenter'))
probe_symbols = [n for n, _, _ in symbol_table((OUT / 'AmethystDisplayOnlyProbe.o').read_bytes(), macho((OUT / 'AmethystDisplayOnlyProbe.o').read_bytes()))]
require(not [n for n in probe_symbols if forbidden.search(n)], 'display-only probe references no peripheral probe' + ('' if G8 else ' or presenter'))
if G8:
    want = {'_native_gop_presenter_create', '_native_gop_gpu_offer', '_native_gop_presenter_set_source', '__GLOBAL__sub_I_NativeGOPPresenter.cpp'}
    require(want <= set(probe_symbols), f'G8 probe references the presenter: missing {sorted(want - set(probe_symbols))}')
    pres = [n for n, _, _ in symbol_table((OUT / 'NativeGOPPresenter.o').read_bytes(), macho((OUT / 'NativeGOPPresenter.o').read_bytes()))]
    require('_amethyst_gpu_g8_row' in pres, 'G8 presenter defines amethyst_gpu_g8_row (the [g8] row the GPU watcher calls every 60 s)')

# G8d-0 (PLAN-gpu-G8.md §13.27): the read-only survey, G8d archive only. Its imports are exactly these (no store, no other hardware call),
# and every device pointer in its source is const volatile.
survey = ROOT / 'kits/amethyst/AmethystG8dSurvey.cpp'
if G8D:
    compile_cpp(survey, OUT / 'AmethystG8dSurvey.o')
    simports = set(run(['llvm-nm', '-u', OUT / 'AmethystG8dSurvey.o'], text=True).split())
    sallowed = {'_IODelay', '_IOLog', '_IOSleep', '_PE_current_console', '__ZN14IODeviceMemory9withRangeEyy', '___stack_chk_fail', '___stack_chk_guard',
                '_native_adreno_maint', '_native_adreno_wait_outer'}
    require(simports <= sallowed, f'G8d survey imports only reads and logs: {sorted(simports - sallowed)}')
    stext = survey.read_text()
    require(stext.count('volatile uint32_t') == stext.count('const volatile uint32_t'), 'G8d survey: every device pointer is const volatile')
    require('_amethyst_g8d_survey' in run(['llvm-nm', OUT / 'AmethystG8dSurvey.o'], text=True), 'G8d survey defines amethyst_g8d_survey')
archive = OUT / 'libNativeLegacyDisplay.late.a'
archive.unlink(missing_ok=True)
run(['xcrun', 'ar', 'rcs', archive, late, OUT / 'original-bindings.o', OUT / 'AmethystDisplayOnlyProbe.o', OUT / 'BootScanoutOwnership.o',
     keystore_late, OUT / 'AmethystKeyStoreState.o', hid_late, OUT / 'AmethystHomeOnce.o', OUT / 'AmethystTouchHooks.o']
    + ([presenter_late] if G8 else []) + ([OUT / 'AmethystG8dSurvey.o'] if G8D else []))
sources = [ROOT / 'drivers/NativeMobileDisplay/NativeLegacyDisplay.cpp', ROOT / 'drivers/NativeMobileDisplay/NativeLegacyRequest.h',
           ROOT / 'drivers/NativeMobileDisplay/NativeGOPPresent.h',   # G8b-3: the present policy (the display includes it)
           probe, ownership, keystore, keystore_state, hid_tree / 'NativeHidInput.cpp', home_source, hooks_source, *hid_patches,
           ROOT / 'scripts/build-native-legacy-display.py'] + ([presenter, ROOT / 'drivers/NativeMobileDisplay/NativeGOPSwap.h',
                                                                ROOT / 'drivers/NativeMobileDisplay/NativeGOPGate.h',
                                                                ROOT / 'drivers/NativeMobileDisplay/NativeGOPRow.h',     # [g8] row + G8a judge
                                                                ROOT / 'drivers/NativeMobileDisplay/NativeGOPTiming.h',  # G8b-2 [g8t]
                                                                ROOT / 'drivers/NativeMobileDisplay/NativeGOPWire.h'] if G8 else []) + ([ROOT / 'drivers/NativeMobileDisplay/NativeGOPVsync.h'] if G8C else []) + ([ROOT / 'drivers/NativeMobileDisplay/NativeGOPDamage.h', survey] if G8D else [])
(OUT / 'build-report.json').write_text(json.dumps(dict(
    source_sha256={(str(p.relative_to(ROOT)) if p.is_relative_to(ROOT) else str(p)): sha(p) for p in sources}, generated_abi_sha256=sha(OUT / 'OriginalLegacyFramebufferABI.h'),
    original_candidate_sha256=sha(candidate), original_audit_sha256=sha(audit_path),
    compiled_object_sha256=sha(obj), late_object_sha256=sha(late), archive_sha256=sha(archive),
    bindings={n: hex(v) for n, v in sorted(bindings.items())}, base_vtable_calls={n: s for n, s in sorted(base_calls.items())},
    virtual_entries=358, owned_entries=owned, inherited_native_entries=native,
    guarded_backend_leaves=[i for i in pure if i not in (213, 337)], refresh_vsync_hooks=('bound to the originals 0xfffffff005796720 / 0xfffffff00579ebb8 (G8c proofs)' if G8C else 'panic stubs (AmethystDisplayOnlyProbe.cpp)'),
    peripheral_probes=False, gop_presenter=G8, g8d=G8D, g8d2=G8D2, keystore_stand_in='sheng-aks-nopasscode=1 only', home_presses='amethyst-home-once=N only', hid_owned_entries=howned, hid_patched_source_sha256=HID_PATCHED_SHA256, hid_patches=[p.name for p in hid_patches], touch_hooks='AmethystTouchHooks.cpp (software only)', hid_reference_candidate_sha256=hplan['candidate_sha256'], original_instructions_modified=False, display_presented=False), indent=2) + '\n')
print(f'PASS build-native-legacy-display: {archive.relative_to(ROOT)} {sha(archive)[:16]}, owned {owned}, {len(bindings)} bindings')
