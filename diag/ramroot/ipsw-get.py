import urllib.request, struct, sys, zlib
url,name,out=sys.argv[1:4]
def rng(a,b):
    r=urllib.request.Request(url,headers={'Range':f'bytes={a}-{b}'})
    with urllib.request.urlopen(r,timeout=120) as f: return f.read()
total=6835124840
tail=rng(total-(1<<20),total-1)
i=tail.rfind(b'PK\x05\x06'); _,_,_,_,cnt,size,off,_=struct.unpack('<4s4H2LH',tail[i:i+22])
if off==0xffffffff or cnt==0xffff:
    j=tail.rfind(b'PK\x06\x07'); _,_,loc,_=struct.unpack('<4sLQL',tail[j:j+20])
    z=rng(loc,loc+55); rec=struct.unpack('<LQHHLLQQQQ',z[:56]); size=rec[8]; off=rec[9]
cd=rng(off,off+size-1); p=0
while cd[p:p+4]==b'PK\x01\x02':
    h=struct.unpack('<4s6H3L5H2L',cd[p:p+46]); csz,usz,nl,el,cl,lho=h[8],h[9],h[10],h[11],h[12],h[16]
    n=cd[p+46:p+46+nl].decode()
    if lho==0xffffffff or csz==0xffffffff or usz==0xffffffff:
        ex=cd[p+46+nl:p+46+nl+el]; q=0
        while q<len(ex):
            hid,hl=struct.unpack('<HH',ex[q:q+4])
            if hid==1:
                v=list(struct.unpack('<%dQ'%(hl//8),ex[q+4:q+4+hl])); k=0
                if usz==0xffffffff: usz=v[k]; k+=1
                if csz==0xffffffff: csz=v[k]; k+=1
                if lho==0xffffffff: lho=v[k]
            q+=4+hl
    if n==name: break
    p+=46+nl+el+cl
lh=rng(lho,lho+29); nl2,el2=struct.unpack('<2H',lh[26:30]); start=lho+30+nl2+el2
print('method',h[4],'csz',csz,'usz',usz,'start',start); raw=rng(start,start+csz-1); print(raw[:8])
open(out,'wb').write(zlib.decompress(raw,-15)); print(csz,usz)
