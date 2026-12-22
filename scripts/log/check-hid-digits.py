#!/usr/bin/env python3
"""W5c A5 host test (owner 2026-12-23): ShengHidInput patch 0005 compiled from the patched driver text against mocks.
- digit keys (amethyst-webkit-lc bit 512): with Volume Up held a new contact is not sent and becomes report 1 digit key down+up; its
  column 0..9 maps to 1..9,0; it is never resent while held; normal contacts (and contacts already down) pass unchanged; no key without
  the bit or without Volume Up.
- volume-down Home (bit 1024): held >= 600 ms and let go, with no power / volume up during the hold = one Home press; short holds,
  holds with power or volume up, and holds over 5 s = none.
Usage: check-hid-digits.py <patched NativeHidInput.cpp>"""
import re, subprocess, sys, tempfile
from pathlib import Path

src = Path(sys.argv[1]).read_text()
def body(start, end):
    i = src.index(start); j = src.index(end, i); return src[i:j]
touch = body('    void touchSend() {', '    // The button driver').replace('__asm__ volatile("dmb ish":::"memory");', '__atomic_thread_fence(__ATOMIC_SEQ_CST);')
buttons = body('    static IOReturn buttonsAction(', '    bool hasEventDriverCached() {')
digit = body('    static unsigned digitUsage(', '    static IOReturn typeAction(')
transform = body('    static unsigned transformCoordinate(', '    // One finger set')
assert 'IOLog' not in touch, 'touchSend must not log'

prog = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <utility>
typedef int IOReturn; typedef unsigned IOOptionBits;
enum {kIOReturnSuccess=0,kIOReturnNoMemory=1,kIODirectionNone=0};
static std::vector<std::vector<unsigned char>> sent;   // every report the device submitted
static std::vector<unsigned> typed;                    // digit usages asked of the keyboard device
static unsigned logs, homeRows;
#define IOLog(...) (++logs, strstr(#__VA_ARGS__,"Home press")?++homeRows:0, 0)
struct OSObject {virtual ~OSObject(){}};
struct IOBufferMemoryDescriptor : OSObject {std::vector<unsigned char> b;
  static IOBufferMemoryDescriptor *withBytes(const void *p,size_t n,int){auto *d=new IOBufferMemoryDescriptor;d->b.assign((const unsigned char*)p,(const unsigned char*)p+n);return d;}};
#define OSSafeReleaseNULL(x) do{delete (x);(x)=nullptr;}while(0)
template<class T> T *castTo(OSObject *o){return dynamic_cast<T*>(o);}
#define OSDynamicCast(T,o) castTo<T>(o)
struct IOTimerEventSource {unsigned last=0; void setTimeoutMS(unsigned m){last=m;}};
struct NativeHidInput;
typedef IOReturn (*Action)(OSObject*,void*,void*,void*,void*);
struct IOWorkLoop {OSObject *owner=nullptr; IOReturn runAction(Action a,OSObject *o,void *x=nullptr,void* =nullptr,void* =nullptr,void* =nullptr){return a(o,x,nullptr,nullptr,nullptr);}};
#define TOUCH_FINGERS 10
static volatile uint32_t native_touch_seq,native_touch_count,native_touch_hid_reports;
static volatile int native_touch_xs[12],native_touch_ys[12],native_touch_ids[12];
static void native_hid_input_observed(unsigned,IOReturn){}
static volatile uint32_t native_hid_buttons_last;
static int toPtX(int v){return (int)((long long)v*1366/32767);} static int toPtY(int v){return (int)((long long)v*1024/32767);}
static bool tapRowFor(int x,int y){bool on=false; TAPRULE return on;}
static uint64_t gNow;
namespace edge {static bool digitsOn; static volatile bool volumeUpHeld; static volatile uint32_t native_touch_hid_multi[4];
  static volatile uint32_t native_hid_digit_guide;}   // 0006 (A6): declared inside namespace edge, as in the driver; unused by A5's source
static NativeHidInput *gKeyboardDevice;
struct NativeHidInput : OSObject {
  IOWorkLoop loop; IOWorkLoop *inputLoop=&loop; IOTimerEventSource tm; IOTimerEventSource *timer=&tm;
  bool down=false; uint8_t buttons=0; bool buttonsOnly=false; bool homeByVolume=false;
  uint32_t lastSeq=0; int prevIds[TOUCH_FINGERS]={-1,-1,-1,-1,-1,-1,-1,-1,-1,-1}; int prevX[TOUCH_FINGERS]={},prevY[TOUCH_FINGERS]={};
  bool swallowed[256]={}; uint64_t volumeDownSince=0; bool volumeDownSpoiled=false,pendingHome=false;
  bool hasEventDriverCached(){return true;}
  IOReturn submitReport(IOBufferMemoryDescriptor *b){sent.push_back(b->b);return 0;}
  void tapSeen(int,int,int,bool){} void tapLifted(int){}
  static uint64_t nowMs(){return gNow;}
  static IOReturn typeAction(OSObject*,void *u,void*,void*,void*){typed.push_back((unsigned)(uintptr_t)u);return 0;}
''' + digit + transform + touch + buttons + r'''
};
static NativeHidInput touchDev, keyDev;
static uint32_t seq;
static void frame(std::vector<std::pair<int,int>> fingers){   // (id, x in 0..30479); y fixed mid-screen
  native_touch_count=fingers.size();
  for(size_t i=0;i<fingers.size();++i){native_touch_ids[i]=fingers[i].first;native_touch_xs[i]=fingers[i].second;native_touch_ys[i]=10000;}
  seq+=2;native_touch_seq=seq;touchDev.touchSend();
}
static unsigned fingersDown(){if(sent.empty())return 0;auto &r=sent.back();unsigned n=0;for(unsigned s=0;s<r[1+TOUCH_FINGERS*6];++s)if(r[1+s*6]==7)++n;return n;}
static void press(uint32_t mask,uint64_t at){gNow=at;NativeHidInput::buttonsAction(&keyDev,(void*)(uintptr_t)mask,nullptr,nullptr,nullptr);}
int main(){
  gKeyboardDevice=&keyDev;
  // CASE
  return 0;
}
'''
cases = {
 'digit mapping: columns 0..9 -> usages 1..9,0':
   'for(unsigned c=0;c<10;++c){unsigned x=c*32768/10+100; assert(NativeHidInput::digitUsage(x)==(c==9?0x27u:0x1eu+c));} assert(NativeHidInput::digitUsage(32767)==0x27u);',
 'bit off: a tap with volume up held passes to iOS, no key':
   'edge::digitsOn=false; edge::volumeUpHeld=true; frame({{5,1000}}); assert(fingersDown()==1); frame({}); assert(typed.empty());',
 'bit on, no volume up: taps pass, no key':
   'edge::digitsOn=true; edge::volumeUpHeld=false; frame({{5,1000}}); assert(fingersDown()==1); frame({}); assert(typed.empty());',
 'bit on + volume up: one key per tap, never sent, not repeated while held':
   'edge::digitsOn=true; edge::volumeUpHeld=true; size_t before=sent.size(); frame({{7,29000}}); frame({{7,29010}}); frame({{7,29020}}); frame({}); '
   'assert(typed.size()==1 && typed[0]==0x27u); assert(sent.size()==before); frame({{8,100}}); frame({}); assert(typed.size()==2 && typed[1]==0x1eu);',
 'finger already down before volume up stays a normal touch, and lifts normally':
   'edge::digitsOn=true; edge::volumeUpHeld=false; frame({{3,5000}}); edge::volumeUpHeld=true; frame({{3,5100}}); assert(fingersDown()==1); '
   'frame({}); assert(typed.empty()); assert(sent.back()[1]==2 && sent.back()[2]==3);',
 'mixed: normal finger kept while a digit tap comes and goes (no wrong lift)':
   'edge::digitsOn=true; edge::volumeUpHeld=false; frame({{3,5000}}); edge::volumeUpHeld=true; frame({{9,15000},{3,5000}}); '
   'assert(typed.size()==1 && typed[0]==0x22u); assert(fingersDown()==1); size_t n=sent.size(); frame({{3,5000}}); '
   'for(size_t k=n;k<sent.size();++k) for(unsigned s=0;s<sent[k][1+TOUCH_FINGERS*6];++s) assert(!(sent[k][1+s*6]==2 && sent[k][2+s*6]==3));',
 'identifier reused after lift is a fresh decision (volume up released -> normal touch)':
   'edge::digitsOn=true; edge::volumeUpHeld=true; frame({{4,100}}); frame({}); edge::volumeUpHeld=false; frame({{4,100}}); assert(fingersDown()==1); assert(typed.size()==1);',
 'volume down 700 ms alone = one Home press':
   'keyDev.homeByVolume=true; press(8,1000); press(0,1700); assert(keyDev.pendingHome && homeRows==1);',
 'volume down 300 ms = nothing':
   'keyDev.homeByVolume=true; press(8,1000); press(0,1300); assert(!keyDev.pendingHome && homeRows==0);',
 'volume down + power during the hold = nothing (restart/shut-down combos)':
   'keyDev.homeByVolume=true; press(8,1000); press(8|2,1200); press(8,1400); press(0,1900); assert(!keyDev.pendingHome);',
 'power first, then volume down = nothing':
   'keyDev.homeByVolume=true; press(2,900); press(2|8,1000); press(8,1300); press(0,1800); assert(!keyDev.pendingHome);',
 'volume down + volume up = nothing':
   'keyDev.homeByVolume=true; press(8,1000); press(8|4,1200); press(8,1300); press(0,1900); assert(!keyDev.pendingHome);',
 'volume down held 6 s = nothing':
   'keyDev.homeByVolume=true; press(8,1000); press(0,7000); assert(!keyDev.pendingHome);',
 'bit 1024 off: long volume down = nothing; volume up state still tracked':
   'keyDev.homeByVolume=false; press(8,1000); press(0,1800); assert(!keyDev.pendingHome); press(4,2000); assert(edge::volumeUpHeld); press(0,2100); assert(!edge::volumeUpHeld);',
}
# 0006 (W5c A6): the guide flag follows volume up only while digit keys are on, and [w5t] rows only start on the 123 row outside the space bar.
import re
if 'native_hid_digit_guide=' in src:
    cases.update({
     'A6 guide flag: volume up held with digit keys on = 1, release = 0':
       'edge::digitsOn=true; press(4,100); assert(edge::native_hid_digit_guide==1); press(0,200); assert(edge::native_hid_digit_guide==0);',
     'A6 guide flag: digit keys off = never 1':
       'edge::digitsOn=false; press(4,100); assert(edge::native_hid_digit_guide==0); press(0,200);',
     'A6 guide flag: the buttons-only device never writes it':
       'edge::digitsOn=true; keyDev.buttonsOnly=true; press(4,100); assert(edge::native_hid_digit_guide==0); keyDev.buttonsOnly=false;',
     'A6 tap rows: letter rows and space bar never, 123 row corners yes':
       'auto px=[](int pt){return (int)((long long)pt*32767/1366)+1;}; auto py=[](int pt){return (int)((long long)pt*32767/1024)+1;}; '
       'assert(!tapRowFor(px(100),py(979))); assert(!tapRowFor(px(700),py(990))); assert(!tapRowFor(px(480),py(1000))); assert(!tapRowFor(px(990),py(1010))); '
       'assert(tapRowFor(px(60),py(990))); assert(tapRowFor(px(1300),py(995))); assert(!tapRowFor(px(60),py(900))); assert(!tapRowFor(px(60),py(500)));',
    })
    m = re.search(r'\n\s*t\.on=(toPtY\(y\)>=982[^;]*);', src)
    if not m: sys.exit('FAIL check-hid-digits: 0006 tap rule not found')
    prog = prog.replace('TAPRULE', 'on=' + m.group(1) + ';')
else:
    prog = prog.replace('TAPRULE', '')
scratch = Path(tempfile.mkdtemp(prefix='hid-digits-'))
fails = 0
for name, case in cases.items():
    c = scratch / 'c.cpp'; c.write_text(prog.replace('  // CASE\n', '  ' + case + '\n'))
    r = subprocess.run(['c++', '-std=c++17', '-Wall', '-Werror', '-Wno-unused-function', '-Wno-unused-variable', '-Wno-unused-value', '-Wno-misleading-indentation', str(c), '-o', str(scratch / 'c')], capture_output=True, text=True)
    if r.returncode: print('COMPILE FAIL', name); print(r.stderr[-2500:]); sys.exit(1)
    ok = subprocess.run([str(scratch / 'c')]).returncode == 0
    print(('PASS: ' if ok else 'FAIL: ') + name); fails += not ok
if fails: sys.exit(f'FAIL check-hid-digits ({fails} of {len(cases)})')
print(f'PASS check-hid-digits ({len(cases)} cases)')
