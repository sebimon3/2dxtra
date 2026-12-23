"""Offline September 012 quad replay. py -3.13; unicorn 2.1.4, pefile 2024.8.26."""
import sys, struct, hashlib
from pathlib import Path
sys.path.insert(0, '.survey/scroll-emulator')
import pefile
from importlib import import_module
emu=import_module('unicorn')
x=import_module('unicorn.x86_const')

path=Path('.survey/bm2dx.dll')
assert hashlib.sha256(path.read_bytes()).hexdigest()=='2167a64a2028e494c8ef8e61d0d2a19dde7a8826664db5c537f44b91c0b536ad'
p=pefile.PE(str(path),fast_load=True)
base=getattr(p.OPTIONAL_HEADER,'ImageBase')
u=emu.Uc(emu.UC_ARCH_X86,emu.UC_MODE_64)
for page in (0x341000,0x342000,0x82f000,0xd65000,0xf40000,0xc9f000,0xbf7000,0xf56000,0x335000,0xbb1000):
    u.mem_map(base+page,4096)
    u.mem_write(base+page,p.get_data(page,4096))
u.mem_map(base+0xc28f000,0x2c000)
u.mem_map(0x100000,0x20000)
stack=0x110008
renderer=0x101000
def store(a,fmt,*args): u.mem_write(a,struct.pack('<'+fmt,*args))
def reg(name): return u.reg_read(name)
store(stack,'Q',0x111000)
store(renderer+0x24,'ff',1.,1.)

def tap(cpu,address,size,data):
    assert reg(x.UC_X86_REG_R9)==y
    sp=reg(x.UC_X86_REG_RSP)
    assert u.mem_read(sp+0x30,4)==b'\2\0\0\0'
    if rising:
        u.reg_write(x.UC_X86_REG_R9,723-y)
        store(sp+0x30,'I',1)

def lookup(cpu,address,size,data):
    # Only AFP lookup is synthetic. Replay geometry through the real epilogue.
    name=reg(x.UC_X86_REG_RDX)
    assert bytes(u.mem_read(name,24)).split(b'\0')[0]==names[kind]
    store(reg(x.UC_X86_REG_RCX)+0x14,'2i4f',width,height,.25,.75,.125,.875)
    u.reg_write(x.UC_X86_REG_RIP,base+0x342002)

for a,fn in ((0x82f9db,tap),(0x341ffc,lookup)):
    u.hook_add(emu.UC_HOOK_CODE,fn,begin=base+a,end=base+a)
names=(b'notes_white',b'notes_black',b'notes_turn',b'notes_auto_turn')
pairs=0
for side in (0,1):
    batch=base+0xc28f720+side*0x15050
    for kind,width in enumerate((52,40,90,90)):
        for height in (12,15,16):
            for y in range(724):
                store(stack+0x28,'i',y)
                original=[]
                for rising in (False,True):
                    store(batch,'I',0)
                    for r,v in [(x.UC_X86_REG_RSP,stack),(x.UC_X86_REG_RCX,renderer),(x.UC_X86_REG_RDX,side),
                                (x.UC_X86_REG_R8,kind),(x.UC_X86_REG_R9,167)]: u.reg_write(r,v)
                    u.emu_start(base+0x82f980,0x111000,count=500)
                    assert reg(x.UC_X86_REG_RIP)==0x111000 and u.mem_read(batch,4)==b'\1\0\0\0'
                    vertices=list(struct.iter_unpack('<4fI2f',u.mem_read(batch+80,168)))
                    top=(723-y if rising else y-height)-.5
                    assert vertices[0][1]==top and vertices[2][1]==top+height
                    assert all(v[1]==top+(v[6]-.125)*height/.75 for v in vertices)
                    if not rising: original=vertices
                    else:
                        assert all(a[0]==b[0] and a[2:]==b[2:] for a,b in zip(original,vertices))
                        pairs+=1
print(pairs,'native normal/rising pairs passed: both sides, 4 note types, all anchors, X/UV/color preserved')

# Replay the complete hold geometry routine and the real 335960 wrapper up
# to submission. Stub resource lookup, clock, validation, AFP and clip setters.
def load(a,fmt): return struct.unpack('<'+fmt,u.mem_read(a,struct.calcsize('<'+fmt)))
sprite=0x105000
store(sprite,'Q',sprite+32)
store(renderer+32,'i',15)
box=0x102000
note=0x103000
def skip(n,value=1):
    u.reg_write(x.UC_X86_REG_RAX,value)
    u.reg_write(x.UC_X86_REG_RIP,reg(x.UC_X86_REG_RIP)+n)

def visit(cpu,address,size,data):
    pc=address-base
    sp=reg(x.UC_X86_REG_RSP)
    if pc==0x82f360: skip(size,1)
    elif pc==0x82f4da:
        if rising:
            for off in (0x60,0x70,0x80):
                _,t,_,h=load(sp+off,'4i')
                store(sp+off+4,'i',723-t-h)
    elif pc==0x335991:
        if rising: u.reg_write(x.UC_X86_REG_RAX,(723-reg(x.UC_X86_REG_RAX))&0xffffffff)
    elif pc==0x33599b:
        caller=load(sp+0x58,'Q')[0]-base
        draws.append([caller,load(sp+0x20,'i')[0],-1. if rising else 1.])
        skip(size,sprite)
    elif pc==0x82f887:
        if rising: u.reg_write(x.UC_X86_REG_XMM10,reg(x.UC_X86_REG_XMM10)^(1<<31))
    elif pc==0x82f897:
        draws[-1][2]=struct.unpack('<f',struct.pack('<I',reg(x.UC_X86_REG_XMM2)&0xffffffff))[0]
        skip(size)
    elif pc in (0x82f550,0x82f63a,0x82f6b1,0x82f79c,0x82f8a7):
        draws[-1].append(load(reg(x.UC_X86_REG_RDX),'4i'))
        skip(size)
    else: skip(size,sprite)

for site in (0x82f360,0x82f4da,0x82f4e5,0x82f504,0x82f550,0x82f554,0x82f56f,0x82f5ce,
             0x82f5f0,0x82f63a,0x82f648,0x82f667,0x82f6b1,0x82f6cb,0x82f6d6,0x82f6e4,0x82f6f9,
             0x82f72f,0x82f74a,0x82f79c,0x82f7be,0x82f7e1,0x82f7f4,0x82f7ff,0x82f818,0x82f845,
             0x82f887,0x82f897,0x82f8a7,0x335991,0x33599b,0x3359cf,0x335a09):
    u.hook_add(emu.UC_HOOK_CODE,visit,begin=base+site,end=base+site)
parts=set()
cases=0
for btm,top in [(15,-15),(200,184),(150,-1000),(1000,-1000),(720,640),(722,700),(900,550),(360,100),(400,399)]:
    for start,h in [(0,723),(270,453),(270,22),(0,292)]:
        store(box,'4i',75,start,432,h)
        for flag,last in [(0,0),(1,0),(1,2)]:
            store(note+0x40,'ii',flag,last)
            for variant in (0,1):
                store(stack+0x28,'i4xi4xi4xQQ',167,btm,top,box,note)
                original=[]
                for rising in (False,True):
                    draws=[]
                    for r,v in [(x.UC_X86_REG_RSP,stack),(x.UC_X86_REG_RCX,renderer),(x.UC_X86_REG_RDX,0),
                                (x.UC_X86_REG_R8,1),(x.UC_X86_REG_R9,variant)]: u.reg_write(r,v)
                    try: u.emu_start(base+0x82f300,base+0x82f8ab,count=1500)
                    except emu.UcError:
                        print('hold replay failed at',hex(reg(x.UC_X86_REG_RIP)-base),draws)
                        raise
                    assert reg(x.UC_X86_REG_RIP)==base+0x82f8ab and draws
                    if not rising: original=draws; continue
                    assert len(original)==len(draws)
                    for (ret,y0,sy,(left,t,w,height)),(r,y1,scale,clip) in zip(original,draws):
                        assert ret==r and y1==723-y0 and scale==-sy
                        assert clip==(left,723-t-height,w,height)
                        parts.add(ret)
                    cases+=1
assert len(parts)==6,parts
print(cases,'paired hold layouts, all 6 submission sites, mirrored scales and clips passed')
