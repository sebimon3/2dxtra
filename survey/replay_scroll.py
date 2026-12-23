"""Offline September quad replay. py -3.13; unicorn 2.1.4, pefile 2024.8.26."""
import sys, struct
sys.path.insert(0, '.survey/scroll-emulator')
from gameplay_offsets import load_image, validate
from importlib import import_module
emu=import_module('unicorn')
x=import_module('unicorn.x86_const')

p, text, values = load_image(sys.argv[1] if len(sys.argv) > 1 else '.survey/bm2dx.dll')
sites = {k: v[0] for k, v in validate(p, text, 'UPSCROLL', 29).items()}
assign = validate(p, text, 'ARTWORK', 30)['NOTE_ASSIGN'][0]
hold = sites['HOLD_FRAME'] - 12
wrapper = sites['HOLD_WRAPPER']
base=getattr(p.OPTIONAL_HEADER,'ImageBase')
u=emu.Uc(emu.UC_ARCH_X86,emu.UC_MODE_64)
for section in p.sections:
    if section.Name.rstrip(b'\0') in (b'.text', b'.rdata', b'.data'):
        start = base + section.VirtualAddress
        raw = section.get_data()
        u.mem_map(start, (len(raw) + 4095) & ~4095)
        u.mem_write(start, raw)
u.mem_map(base + (values['NOTE_BATCH_DATA'] & ~4095), 0x2c000)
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
    u.reg_write(x.UC_X86_REG_RIP, base + assign)

for a,fn in ((sites['TAP'],tap),(assign - 6,lookup)):
    u.hook_add(emu.UC_HOOK_CODE,fn,begin=base+a,end=base+a)
names=(b'notes_white',b'notes_black',b'notes_turn',b'notes_auto_turn')
pairs=0
for side in (0,1):
    batch=base+values['NOTE_BATCH_DATA']+side*values['NOTE_BATCH_STRIDE']
    for kind,width in enumerate((52,40,90,90)):
        for height in (12,15,16):
            for y in range(724):
                store(stack+0x28,'i',y)
                original=[]
                for rising in (False,True):
                    store(batch,'I',0)
                    for r,v in [(x.UC_X86_REG_RSP,stack),(x.UC_X86_REG_RCX,renderer),(x.UC_X86_REG_RDX,side),
                                (x.UC_X86_REG_R8,kind),(x.UC_X86_REG_R9,167)]: u.reg_write(r,v)
                    u.emu_start(base + sites['TAP'] - 0x5b,0x111000,count=500)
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

# Replay the complete hold geometry routine and the real sprite wrapper up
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
    if pc == hold + 0x60: skip(size,1)
    elif pc == sites['HOLD_CLIPS']:
        if rising:
            for off in (0x60,0x70,0x80):
                _,t,_,h=load(sp+off,'4i')
                store(sp+off+4,'i',723-t-h)
    elif pc == sites['HOLD_POSITION']:
        if rising: u.reg_write(x.UC_X86_REG_RAX,(723-reg(x.UC_X86_REG_RAX))&0xffffffff)
    elif pc == wrapper + 0x3b:
        caller=load(sp+0x58,'Q')[0]-base
        draws.append([caller,load(sp+0x20,'i')[0],-1. if rising else 1.])
        skip(size,sprite)
    elif pc == sites['HOLD_SCALE']:
        if rising: u.reg_write(x.UC_X86_REG_XMM10,reg(x.UC_X86_REG_XMM10)^(1<<31))
    elif pc == hold + 0x597:
        draws[-1][2]=struct.unpack('<f',struct.pack('<I',reg(x.UC_X86_REG_XMM2)&0xffffffff))[0]
        skip(size)
    elif pc - hold in (0x250,0x33a,0x3b1,0x49c,0x5a7):
        draws[-1].append(load(reg(x.UC_X86_REG_RDX),'4i'))
        skip(size)
    else: skip(size,sprite)

# Relative call sites inside the two verified September function layouts.
calls = [hold + delta for delta in (
    0x60,0x1da,0x1e5,0x204,0x250,0x254,0x26f,0x2ce,0x2f0,0x33a,0x348,0x367,0x3b1,0x3cb,
    0x3d6,0x3e4,0x3f9,0x42f,0x44a,0x49c,0x4be,0x4e1,0x4f4,0x4ff,0x518,0x545,0x587,0x597,0x5a7)]
calls.extend(wrapper + delta for delta in (0x31,0x3b,0x6f,0xa9))
for site in calls:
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
                    try: u.emu_start(base+hold,base+hold+0x5ab,count=1500)
                    except emu.UcError:
                        print('hold replay failed at',hex(reg(x.UC_X86_REG_RIP)-base),draws)
                        raise
                    assert reg(x.UC_X86_REG_RIP)==base+hold+0x5ab and draws
                    if not rising: original=draws; continue
                    assert len(original)==len(draws)
                    for (ret,y0,sy,(left,t,w,height)),(r,y1,scale,clip) in zip(original,draws):
                        assert ret==r and y1==723-y0 and scale==-sy
                        assert clip==(left,723-t-height,w,height)
                        parts.add(ret)
                    cases+=1
assert len(parts)==6,parts
print(cases,'paired hold layouts, all 6 submission sites, mirrored scales and clips passed')
