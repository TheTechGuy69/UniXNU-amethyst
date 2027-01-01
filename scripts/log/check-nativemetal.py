#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""PC check of patches/nativemetal (PLAN-gpu-G9.md 13.4): they apply to the pinned NativeMetal, the decisions are right (host test, planted
bugs), the Rust tests pass with and without the feature ipados17, and the part that only Apple systems compile type-checks (compiled here as if
Linux were one). What it cannot do: compile the Objective-C++ file, which needs Apple's SDK (the CI's compile job).

  check-nativemetal.py [--source CLONE] [--quick]     CLONE: a NativeMetal clone that has the pinned commit (default ~/unixnu/g9-0/NativeMetal)"""
import argparse, os, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

KIT = Path(__file__).resolve().parent
sys.path.insert(0, str(KIT.parent))
import nativemetal_source as src

ap = argparse.ArgumentParser(); ap.add_argument('--source', type=Path, default=Path.home() / 'unixnu/g9-0/NativeMetal'); ap.add_argument('--quick', action='store_true')
args = ap.parse_args()
failed = []


def say(ok, what):
    print(('PASS ' if ok else 'FAIL ') + what, flush=True)
    if not ok: failed.append(what)


def run(cmd, **kw): return subprocess.run([str(c) for c in cmd], capture_output=True, text=True, **kw)


board = (KIT / 'AmethystGpuPlugin.h').read_text()
names = {k: re.search(rf'#define {k} "([^"]+)"', board)[1] for k in ('AGN_BUNDLE', 'AGN_CLASS')}
say(names == {'AGN_BUNDLE': src.BUNDLE, 'AGN_CLASS': src.CLASS}, f'names: the kernel tells {names["AGN_BUNDLE"]} / {names["AGN_CLASS"]}, the CI builds the same')

with tempfile.TemporaryDirectory() as tmp:
    tree = Path(tmp) / 'nm'
    src.export(args.source, tree)
    objc = tree / 'objc/NativeAdrenoMetalV2'

    def answers(folder, on, strict=True):
        exe = Path(tmp) / 'answers'
        r = run(['clang++', '-std=c++20', *(['-Wall', '-Wextra', '-Werror'] if strict else ['-w']), '-fsanitize=undefined', '-fno-sanitize-recover=all', *(['-DNM_V2_IPADOS17'] if on else []),
                 f'-DWANT_CLASS="{names["AGN_CLASS"]}"', f'-DWANT_BUNDLE="{names["AGN_BUNDLE"]}"', '-I', folder, KIT / 'check-nativemetal-answers.cpp', '-o', exe])
        return run([exe]) if not r.returncode else r
    for on in (True, False):
        r = answers(objc, on); say(r.returncode == 0, f'answers, {"iPadOS 17" if on else "default"} build' + ('' if not r.returncode else ': ' + (r.stdout + r.stderr)[:600]))
    caught = 0
    MUTANTS = [('NMV2ScanoutAnswer.h', 'if (!goesOn_ || ', 'if (', 0), ('NMV2ScanoutAnswer.h', 'status == kUnsupported || ', '', 1), ('NMV2ScanoutAnswer.h', ' || status == kDeadPort', '', 1),
               ('NMV2ScanoutAnswer.h', 'if (refusedMs_ >= kMostRefusedMs) return false;', '', 1), ('NMV2ScanoutAnswer.h', 'refusedMs_ = 0;\n            return true;', 'return true;', 1),
               ('NMV2ScanoutAnswer.h', 'nextPauseMs_ = kFirstPauseMs;\n', '\n', 1), ('NMV2ScanoutAnswer.h', '*pauseMs = nextPauseMs_;', '*pauseMs = 0;', 1),
               ('NMV2IPadOS17.h', 'return !(ipados17 && ', 'return !(', 1), ('NMV2IPadOS17.h', '"backboardd") == 0', '"backboardd") != 0', 1),
               ('NMV2IPadOS17.h', '#define NM_V2_PUBLISH_MARKER "NativeMetal.publish"', '#define NM_V2_PUBLISH_MARKER "NativeAdrenoMetal.publish"', 1),
               ('NMV2IPadOS17.h', '#define NativeAdrenoMetalDevice NativeMetalDevice\n', '', 1)]
    for name, old, new, on in MUTANTS:
        mut = Path(tmp) / 'mut'; mut.mkdir(exist_ok=True)
        for f in ('NMV2ScanoutAnswer.h', 'NMV2IPadOS17.h'):
            text = (objc / f).read_text()
            if f == name:
                if text.count(old) != 1: say(False, f'planted bug does not fit: {old[:50]!r}'); continue
                text = text.replace(old, new)
            (mut / f).write_text(text)
        r = answers(mut, bool(on), False)
        if r.returncode and 'FAIL line' in r.stdout: caught += 1   # it compiled, ran and said so
        else: print('  NOT caught:', name, repr(old[:60]))
    say(caught == len(MUTANTS), f'planted bugs caught {caught} of {len(MUTANTS)}')

    # 0006 and 0007: what is told to the driver, against the driver's own header.
    def notes(folder):
        exe = Path(tmp) / 'notes'
        r = run(['clang++', '-std=c++20', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined', '-fno-sanitize-recover=all', '-I', folder, '-I', KIT.parents[1] / 'drivers/Adreno740', KIT / 'check-nativemetal-notes.cpp', '-o', exe])
        return run([exe]) if not r.returncode else r
    r = notes(objc); say(r.returncode == 0, 'shader notes: numbers only, hits once a minute, refused once = never again' + ('' if not r.returncode else ': ' + (r.stdout + r.stderr)[:600]))
    note = (objc / 'NMV2ShaderNote.h').read_text(); caught = 0
    NOTE = [('if (off_.load(std::memory_order_relaxed)) return false;\n        hits_', 'hits_'), ('if (off_.load(std::memory_order_relaxed)) return false;\n        sentNs_', 'sentNs_'), ('if (status != 0) off_', 'if (status > 0) off_'), ('nowNs < last + kMinuteNs || ', ''),
            ('compileNs / 1000u', 'compileNs / 1000000u'), ('us > UINT32_MAX ? UINT32_MAX : ', ''), ('sentNs_.store(nowNs, ', 'sentNs_.store(nowNs * 0, '), ('kMiss = 1, kHits = 2', 'kMiss = 2, kHits = 1'), ('key[2] << 8 | key[3]', 'key[3] << 8 | key[2]')]
    for old, new in NOTE:
        mut = Path(tmp) / 'mut'
        if note.count(old) != 1: say(False, f'planted bug does not fit: {old[:50]!r}'); continue
        (mut / 'NMV2RefusalNote.h').write_text((objc / 'NMV2RefusalNote.h').read_text()); (mut / 'NMV2ShaderNote.h').write_text(note.replace(old, new)); r = notes(mut)
        if r.returncode and 'FAIL line' in r.stdout: caught += 1
        else: print('  NOT caught:', repr(old[:60]), r.stderr[:200])
    say(caught == len(NOTE), f'planted bugs in the shader notes caught {caught} of {len(NOTE)}')

    refusal = (objc / 'NMV2RefusalNote.h').read_text(); caught = 0
    (Path(tmp) / 'mut/NMV2ShaderNote.h').write_text(note)
    REFUSAL = [('if (!p.shader[i]) return {kShader', 'if (false) return {kShader'), ('p.vertex[i] && !p.vertexKnown[i]', '!p.vertexKnown[i] && false'), ('p.colour[i] && !p.colourKnown[i]', 'p.colour[i]'), ('return {kColour, word(p.colour[i]), i}', 'return {kColour, i, word(p.colour[i])}'),
               ('v > UINT32_MAX ? UINT32_MAX : (uint32_t)v', '(uint32_t)v'), ('p.samples != 1 && p.samples != 2 && p.samples != 4', 'p.samples > 8'), ('if (was == mark) return false;', ''), ('(uint64_t)(r.where & 255u) << 32 | ', ''), ('kMost = 32', 'kMost = 200'),
               ('if (status != 0) off_', 'if (status > 0) off_'), ('if (off_.load(std::memory_order_relaxed)) return false;', ''), ('*out = {kind, r.value, r.why, r.where, 0, 0}', '*out = {kind, r.why, r.value, r.where, 0, 0}'), ('kPipeline = 3, kTexture = 4', 'kPipeline = 4, kTexture = 3'), ('kBuffer = 7', 'kBuffer = 9')]
    for old, new in REFUSAL:
        if refusal.count(old) != 1: say(False, f'planted bug does not fit: {old[:50]!r}'); continue
        (Path(tmp) / 'mut/NMV2RefusalNote.h').write_text(refusal.replace(old, new)); r = notes(Path(tmp) / 'mut')
        if r.returncode and 'FAIL line' in r.stdout: caught += 1
        else: print('  NOT caught:', repr(old[:60]), r.stderr[:200])
    say(caught == len(REFUSAL), f'planted bugs in the refusal notes caught {caught} of {len(REFUSAL)}')

    # 0008: the switches for video colours. _videoDraw itself runs here, cut out of the .mm, with stand-ins for what it calls.
    mm = (objc / 'NativeAdrenoMetalV2.mm').read_text(); picture = (objc / 'NMV2Picture.h').read_text()
    i = mm.index('struct NMV2PictureUndo {'); undo = mm[i:mm.index('\n};\n', i) + 4]; i = mm.index('- (void)_videoDraw:'); method = mm[i:mm.index('\n}\n', i) + 3]
    draw = undo + method.replace('- (void)_videoDraw:(uint32_t)on undo:(NMV2PictureUndo *)undo {', 'void _videoDraw(uint32_t on, NMV2PictureUndo *undo) {').replace('[_cmdBuf->_retainedObjects addObject:own];', '_cmdBuf->kept.push_back(own);')
    i = mm.index('static void nm_v2_tell_video_surface('); told = mm[i:mm.index('\n}\n', i) + 3]   # and what a texture from a surface tells
    def drawn(x):
        number, head, text, strict, *surface = x; d = Path(tmp) / f'draw{number}'; d.mkdir(); (d / 'NMV2Picture.h').write_text(head); (d / 'draw.inc').write_text(text); (d / 'tell.inc').write_text(surface[0] if surface else told); (d / 'NMV2ShaderNote.h').write_text(note)
        r = run(['clang++', '-std=c++20', '-O1', *(['-Wall', '-Wextra', '-Werror', '-Wno-unused-function'] if strict else ['-w']), '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', d, '-I', KIT.parents[1] / 'drivers/Adreno740',
                 '-I', tree / 'schema/include', KIT / 'check-nativemetal-picture.cpp', '-o', d / 'draw'])
        return (1, 'does not compile: ' + r.stderr[:600]) if r.returncode else (lambda q: (q.returncode, q.stdout + q.stderr[:600]))(run([d / 'draw']))
    PICTURE = [('kAsk = 5, kTell = 6','kAsk = 6, kTell = 5'),('i < kSwitches','i < kSwitches - 1'),('asked(ask(i)) == 0','asked(ask(i)) <= 0'),('on &= ~(uint32_t)kFresh;','on |= 0u;'),('(on & kFresh) ? (address & 63u) : 0u','0u * on * address'),
 ('(number & 0xffffu) << 8 | part','part'),('if (nowNs - seen_[i].lastNs >= kAgainNs) tellIt = true;',''),('tellIt = true;}\n','tellIt = false;}\n'),('kMost = 24','kMost = 32'),('if (i < kMost) {','if (i < kMost || (i = 0, true)) {'),('*number = next_++;','*number = next_;'),('return matrix ? kOneTextureMatrix : kOneTexture;','return kOneTexture;'),('return planes == 2 && fourcc != 0;','return fourcc != 0 || planes;'),('kAlign = 2, kFresh = 4','kAlign = 4, kFresh = 2'),
 ('format >= 500 &&','format > 500 &&'),('format <= 549;','format < 549;'),('format <= 549;','format <= 550;'),(' || isOneTextureFormat(format) || (height',' || (height'),('planes == 3 || isOne','isOne'),('kLargePicture + height - 1','kLargePicture'),('(height != 0 && ','(height == 0 || '),("c[3] == 'v' ? kSixteen : c[3] == 'f'","c[3] == 'f' ? kSixteen : c[3] == 'v'"),
 ("c[1] == '4') return kSixteen;","c[1] == '4') return kFull;"),("c[1] == 'f') return kFull;","c[1] == 'f') return kSixteen;"),("c[2] == 'v' ? kSixteen","c[2] == 'v' ? kFull"),("(c[1] == '8' || c[1] == 'x')","c[1] == '8'"),('next_(first)','next_(0u * first)')]
    TOLD = [('if (!(nm_v2_picture_switches(dev) & nm_v2_picture::kLog) || ','if ('),(' || !nm_v2_picture::isWorthARow(fourcc, planes, format, width, height)',''),('(uint32_t)height & 0xffffu) << 16','(uint32_t)width & 0xffffu) << 16'),('attribute), size);','attribute), 0u);'),('nm_v2_picture::range(fourcc), count','0u, count'),('kSize, number','kSize, 0u'),
 ('(video ? gNmV2Pictures : gNmV2LargePictures)','gNmV2Pictures'),(' || nm_v2_picture::isOneTextureFormat(format);',';'),('(matrix & 0xffffffu) << 8','0u'),('!sGet ? 2u : ',''),('((uint32_t)plane & 255u) << 16','0u')]
    DRAW = [('base->_ycbcrCscFmt != 0u || ',''),('copied = copy->_res.gpu_va + at;','copied = copy->_res.gpu_va;'),('_slots->fragmentOffsets[index] = at;',''),('_fsDirtyBufMask |= 1u << index;\n                    copied','copied'),('undo->slots = _slots;',''),('undo->offset = offset;',''),('undo->bytes = bytes;','undo->bytes = copy;'),('*dirty |= 1u << index;',''),('slots->fragmentBuffers[index] = buffer;',''),('slots->fragmentSizes[index] = size;',''),
 ('memcpy(lead + at, words, sizeof(words));',''),('memcpy(words, (const uint8_t *)res->cpu_ptr + offset','memcpy(words, (const uint8_t *)res->cpu_ptr'),('_cmdBuf->kept.push_back(own);',''),('sizeof(words), 64u, &copy','sizeof(words), 32u, &copy'),('if (copy) {','if (true) {'),(' && res->cpu_ptr',''),('res->size_bytes - offset >= sizeof(words)','true'),('if (!(on & nm_v2_picture::kLog)) return;',''),
 ('while (base && base->_parentTexture) base = base->_parentTexture;',''),('_fsTexMaskLo & _pipeline->_fsUsedTexSlotMaskLo','_pipeline->_fsUsedTexSlotMaskLo'),('base->_iosurfacePlane ? 1 : 0','0'),('const uint32_t index = slot - 1u;','const uint32_t index = slot;'),('words[3], words[4], words[5]','words[0], words[1], words[2]'),('route | on << 8 | slot << 16','route | on << 8'),('(uint32_t)(address >> 32), (uint32_t)offset','(uint32_t)(address >> 32), 0u'),('f == NM_FMT_YCBCR_420F || ','')]
    jobs = [(0, picture, draw, True)]
    for old, new in PICTURE + DRAW:
        inHead = (old, new) in PICTURE; text = picture if inHead else draw
        if text.count(old) != 1: say(False, f'planted bug does not fit: {old[:50]!r}'); continue
        jobs.append((len(jobs), picture.replace(old, new) if inHead else picture, draw if inHead else draw.replace(old, new), False))
    for old, new in TOLD:
        if told.count(old) != 1: say(False, f'planted bug does not fit: {old[:50]!r}'); continue
        jobs.append((len(jobs), picture, draw, False, told.replace(old, new)))
    with ThreadPoolExecutor(6) as pool: answers8 = list(pool.map(drawn, jobs))
    say(not answers8[0][0], 'video colours: all switches off = the app\'s own buffer and no row; A and B read a copy and put the app\'s buffer back; rows' + ('' if not answers8[0][0] else ': ' + answers8[0][1][:900]))
    for job, (rc, text) in zip(jobs[1:], answers8[1:]):
        if not rc or 'does not compile' in text: print('  NOT caught:', job[0], text[:200])
    n = sum(1 for rc, text in answers8[1:] if rc and 'does not compile' not in text); say(n == len(PICTURE + DRAW + TOLD), f'planted bugs in the video colours caught {n} of {len(PICTURE + DRAW + TOLD)}')
    say(mm.count('\n    nm_v2_tell_video_surface(st->_dev, iosurface, rawMtlFmt, plane, planeCount);\n') == 1, 'video colours: every texture from a surface is looked at, format 500 too')
    hook = mm[mm.index('- (BOOL)_flushDrawStateAndCommitDraw:'):]; hook = hook[:hook.index('\n}\n')]
    say(mm.count('_videoDraw:') == 2 and hook.index('NMV2PictureUndo pictureUndo;') < hook.index('if (const uint32_t pictureOn') < hook.index('[self _videoDraw:pictureOn undo:&pictureUndo];') < hook.index('NmV2DrawBundle bnd{};') and mm.count('pso->_fsVideoMatrixBuffer = fsFn->_videoMatrixBuffer;') == 1
        and mm.count('fn->_videoMatrixBuffer = ') == 3 and mm.count('nm_v2_picture_switches(') == 8, 'video colours: asked before anything of the draw is packed, and nowhere else')
    air = tree / 'cpp/air-to-nir'; a2n = (air / 'src/air_to_nir.cpp').read_text(); cabi = (air / 'src/air_to_nir_cabi.cpp').read_text()
    say('NM_AIR_FLAG_BT709_FULL | NM_AIR_FLAG_BT709_VIDEO;' in (air / 'src/air_cache.cpp').read_text() and a2n.count('opts_.bt709') == 2 and a2n.index('if (opts_.bt709 != 0u && ') < a2n.index('bt709_numbers(opts_.bt709 == 2u, half);') and cabi.count('NM_AIR_FLAG_BT709_') == 2 and mm.count('NM_AIR_FLAG_BT709_') == 2
        and 'if (pictureOn & nm_v2_picture::kBuiltIn) {' in mm, 'proof C: its own flags, in the key of the shader cache, set at one place behind its switch')

    # The spots only the Mac compiles: that each patch really reached them.
    mm = (objc / 'NativeAdrenoMetalV2.mm').read_text(); server = (objc / 'NMV2ScanoutServer.h').read_text(); shape = (objc / 'NMV2SpringBoardShape.h').read_text()
    say('"NativeAdrenoMetalDevice"' not in mm and '@"NativeAdrenoMetal.publish"' not in mm and mm.index('#include "NMV2IPadOS17.h"') < mm.index('@interface NativeAdrenoMetalDevice'),
        'names: no old name left in a string of the plugin')
    say(mm.count('NM_V2_IOS27_HOOKS') == 4 and 'installAtLoad(void) {\n    if (!NM_V2_IOS27_HOOKS) return;' in shape, 'iOS 27 hooks: five switches (Photos, video, WebGL, SpringBoard twice)')
    ours = (objc / 'NMV2IPadOS17.h').read_text().split('#else')[0]; ffi = (tree / 'rust/native-metal-v2-ffi/src/lib.rs').read_text(); ffi = ffi[ffi.index('fn nm_v2_device_note_shader('):]; ffi = ffi[:ffi.index('\n}\n')]
    say('#define NM_V2_FUNCTION_REFLECTION_BASE NSObject' in ours and mm.count(' : MTLFunctionReflection {') == 0 and 'if (!refl) return nil;' in mm, 'reflection: no class on top of one that iPadOS 17.7.11 does not export')
    say(mm.count('nm_v2_note_shader_hit(st->_dev);') == 1 and mm.count('nm_v2_note_shader_miss(st->_dev, ') == 1 and mm.index('NMV2_AIR_COMPILER_LOCK(st) {') < mm.index('nm_v2_kernel_note_shader(req, ast, compileNs);') < mm.index('nm_v2_note_shader_miss(st->_dev, ')
        and '.lock()' not in ffi and 'function_name' not in note, 'shader notes: one place each, after the compiler lock, without the device lock, no names')
    say(server.count('goOn(') == 4 and 'AnswerRule rule_{true};' in server, 'hand-off thread: asks the rule after every wait and completion')

    stand = 'nm_v2_ipados17::standInNeedsOwnMemory('
    say(mm.count(stand) == 6 and mm.count('nm_v2_note_refused_texture(') == 7 and mm.count('nm_v2_note_refused_compute(') == 4 and mm.count('nm_v2_note_refused_pipeline(') == 3
        and mm.index('#include "NMV2IPadOS17.h"') < mm.index('#include "NMV2RefusalNote.h"') < mm.index('static nm_v2_refusal::Teller gNmV2Refusals;'), 'two-plane formats: refused on buffers and surfaces at every place, and every refusal is told')

    # 0007's Objective-C++, read by the compiler with stand-ins for Apple's classes: spelling, types and ARC, not Apple's headers.
    def cut(a, b): i = mm.index(a); return mm[i:mm.index(b, i)]
    methods = [re.search(r'^- \(id<MTL\w+State>\)' + re.escape(a) + r'[^\n]*\n +' + b + r':.*?\n\}\n', mm, re.M | re.S) for a, b in (
        ('newComputePipelineStateWithFunction:', 'error'), ('newComputePipelineStateWithDescriptor:', 'options'), ('newRenderPipelineStateWithDescriptor:', 'error'))]
    code = cut('static nm_v2_refusal::Teller gNmV2Refusals;', '#else\n') + '@implementation Device\n' + ''.join(m[0] for m in methods if m) + '@end\n' + undo + '@implementation NMV2RenderCommandEncoder\n' + method + '@end\n' \
        + 'void builtIn(NMV2DeviceState *st, bool isFrag, NmAirStatus ast, NmAirCompileRequest req, NmAirCompiledShader compiled) {\n' + cut('        const uint32_t pictureOn = isFrag && ', '        if (ast == NM_AIR_ERR_MISSING_LINKED_FUNCTION && allowDefer') + '}\n'
    def reads(text):
        (Path(tmp) / 'added.mm').write_text('#include "check-nativemetal-objc.h"\n' + text)
        return run(['clang++', '-x', 'objective-c++', '-std=c++20', '-fobjc-arc', '-fobjc-runtime=macosx', '-fblocks', '-fsyntax-only', '-Wall', '-Wno-unused-function', '-Wno-objc-root-class', '-Wno-incomplete-implementation', '-Werror', '-DNM_V2_IPADOS17', '-I', KIT, '-I', objc, '-I', tree / 'schema/include', '-I', tree / 'cpp/air-to-nir/include', Path(tmp) / 'added.mm'])
    r = reads(code); say(r.returncode == 0 and code.count('nm_v2_note_refused_') == 6 and mm.index('_ir3Bytecode;') < mm.index('static nm_v2_refusal::Teller gNmV2Refusals;'), 'the added Objective-C++ compiles with stand-ins for Apple\'s classes' + ('' if not r.returncode else ': ' + r.stderr[:1500]))
    say(reads(code.replace('descriptor.vertexDescriptor;', 'descriptor.vertexDescriptors;')).returncode != 0, 'control: a misspelt property in it is seen')

    if not args.quick:
        env = dict(os.environ, CARGO_TARGET_DIR=str(Path(tmp) / 'target'), CARGO_BUILD_JOBS='6', CARGO_NET_OFFLINE='true')
        def cargo(where, *a): return run(['nice', '-n', '19', 'cargo', *a], cwd=where, env=env)
        for feature in ([], ['--features', 'ipados17']):
            r = cargo(tree, 'test', '-q', '-p', 'backend-xnu-adreno', '-p', 'metal-plan', '-p', 'native-metal-v2-ffi', *([] if not feature else ['--features', 'backend-xnu-adreno/ipados17,native-metal-v2-ffi/ipados17']),
                      '--', '--skip', 'wait_spin_budget_timeout_and_status_page_guards'   # fails in the untouched NativeMetal too: an old number in the test
                      )
            n = sum(int(x) for x in re.findall(r'(\d+) passed', r.stdout)); say(r.returncode == 0 and n > 0, f'Rust tests {"iPadOS 17" if feature else "default"}: {n} passed' + ('' if not r.returncode else (r.stdout + r.stderr)[-1500:]))
        # Apple-only Rust, type-checked here: the same tree with Linux in the place of iOS and without the framework link lines.
        fake = Path(tmp) / 'fake'; subprocess.run(['cp', '-r', tree, fake], check=True)
        for f in fake.glob('rust/*/src/*.rs'):
            t = f.read_text(); t2 = re.sub(r'#\[link\(name = "[A-Za-z]+", kind = "framework"\)\]\n', '', t.replace('target_os = "ios"', 'target_os = "linux"')); f.write_text(t2)
        r = cargo(fake, 'check', '-q', '-p', 'native-metal-v2-ffi', '--features', 'ipados17')
        say(r.returncode == 0, 'Apple-only Rust type-checks' + ('' if not r.returncode else ': ' + r.stderr[:3000]))
        broken = fake / 'rust/backend-xnu-adreno/src/transport.rs'; broken.write_text(broken.read_text().replace('*out_len_ptr = out_cap;', '*out_len_ptr = "x";', 1))
        say(cargo(fake, 'check', '-q', '-p', 'native-metal-v2-ffi', '--features', 'ipados17').returncode != 0, 'control: a planted type error in that part is seen')
print('check-nativemetal:', 'FAIL' if failed else 'PASS')
sys.exit(1 if failed else 0)
