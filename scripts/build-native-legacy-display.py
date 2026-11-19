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


def compile_cpp(source, output, language=None, include=None):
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
            '-I', str(ROOT / '.cache/xnu-work/osfmk')] + (['-I', str(include)] if include else [])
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
OWNED = sorted([0, 1, 7, 14, 84, 86, 87, 141, 155, 184, 188, 288, 290, 296, 301] + pure)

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
compile_cpp(fork / 'NativeLegacyDisplay.cpp', obj, include=OUT)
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
# The refresh and vsync hooks are panicking stubs in the probe, never original addresses.
require(not ({'_native_legacy_vsync_notify', '_native_legacy_set_refresh_properties'} & set(bindings)), 'refresh/vsync hooks are not bound')

asm = OUT / 'original-bindings.S'
asm.write_text(''.join(f'.globl {name}\n.set {name}, {va:#x}\n' for name, va in sorted(bindings.items())))
sdk = run(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
run(['xcrun', 'clang', '-target', 'arm64-apple-ios17.0', '-isysroot', sdk, '-c', asm, '-o', OUT / 'original-bindings.o'])
late = OUT / 'NativeLegacyDisplay.late.o'
run(['llvm-objcopy', '--remove-section=__DATA,__mod_init_func', '--globalize-symbol=__GLOBAL__sub_I_NativeLegacyDisplay.cpp', obj, late])


def code(data):
    info = macho(data)
    sec = next(s for g in info['segments'] for s in g['sections'] if s['name'] == '__text')
    return data[sec['fileoff']:sec['fileoff'] + sec['size']]


require(code(raw) == code(late.read_bytes()), 'only the owned initializer section registration changes')

probe = ROOT / 'kits/amethyst/AmethystDisplayOnlyProbe.cpp'
ownership = ROOT / 'kits/amethyst/BootScanoutOwnership.c'
# display2: the AppleKeyStore stand-in (UniXNU AppleKeyStoreState) compiled here, late, with its amethyst publisher. Compiled from
# source rather than taken from build/apple-key-store-state: that component step runs after this script in board.toml.
keystore = ROOT / 'drivers/AppleKeyStoreState/NativeKeyStoreEvents.cpp'
keystore_state = ROOT / 'kits/amethyst/AmethystKeyStoreState.cpp'
compile_cpp(probe, OUT / 'AmethystDisplayOnlyProbe.o')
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
forbidden = re.compile(r'sheng_[a-z_]+_probe|native_(touch|hid_input|keystore)_probe|native_gop_|NativeGOPPresenter')
probe_symbols = [n for n, _, _ in symbol_table((OUT / 'AmethystDisplayOnlyProbe.o').read_bytes(), macho((OUT / 'AmethystDisplayOnlyProbe.o').read_bytes()))]
require(not [n for n in probe_symbols if forbidden.search(n)], 'display-only probe references no peripheral probe or presenter')

archive = OUT / 'libNativeLegacyDisplay.late.a'
archive.unlink(missing_ok=True)
run(['xcrun', 'ar', 'rcs', archive, late, OUT / 'original-bindings.o', OUT / 'AmethystDisplayOnlyProbe.o', OUT / 'BootScanoutOwnership.o',
     keystore_late, OUT / 'AmethystKeyStoreState.o'])
sources = [ROOT / 'drivers/NativeMobileDisplay/NativeLegacyDisplay.cpp', ROOT / 'drivers/NativeMobileDisplay/NativeLegacyRequest.h',
           probe, ownership, keystore, keystore_state, ROOT / 'scripts/build-native-legacy-display.py']
(OUT / 'build-report.json').write_text(json.dumps(dict(
    source_sha256={str(p.relative_to(ROOT)): sha(p) for p in sources}, generated_abi_sha256=sha(OUT / 'OriginalLegacyFramebufferABI.h'),
    original_candidate_sha256=sha(candidate), original_audit_sha256=sha(audit_path),
    compiled_object_sha256=sha(obj), late_object_sha256=sha(late), archive_sha256=sha(archive),
    bindings={n: hex(v) for n, v in sorted(bindings.items())}, base_vtable_calls={n: s for n, s in sorted(base_calls.items())},
    virtual_entries=358, owned_entries=owned, inherited_native_entries=native,
    guarded_backend_leaves=[i for i in pure if i not in (213, 337)], refresh_vsync_hooks='panic stubs (AmethystDisplayOnlyProbe.cpp)',
    peripheral_probes=False, gop_presenter=False, keystore_stand_in='sheng-aks-nopasscode=1 only', original_instructions_modified=False, display_presented=False), indent=2) + '\n')
print(f'PASS build-native-legacy-display: {archive.relative_to(ROOT)} {sha(archive)[:16]}, owned {owned}, {len(bindings)} bindings')
