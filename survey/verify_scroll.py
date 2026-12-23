"""Verify reverse hook coverage and relocation windows without executing game code."""
import sys, capstone, pefile
from gameplay_offsets import load_image, validate

p, text, values = load_image(sys.argv[1] if len(sys.argv) > 1 else '.survey/bm2dx.dll')
p.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_EXCEPTION']])
d=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_64)
guards = validate(p, text, 'UPSCROLL', 29)
art = validate(p, text, 'ARTWORK', 30)
names = ('TAP CLIP MEASURE RED_LINE BPM_POSITION BPM_BASE BPM_PULSE SUDDEN HIDDEN LIFT '
         'UPPER_LABEL HIDDEN_LABEL LIFT_LABEL HOLD_CLIPS HOLD_POSITION HOLD_SCALE').split()
sites = {guards[k][0]: guards[k][1] for k in names}
assert len(sites)==16
def function(a):
    e=next(e.struct for e in getattr(p,'DIRECTORY_ENTRY_EXCEPTION') if e.struct.BeginAddress<=a<e.struct.EndAddress)
    b=e.BeginAddress
    return list(d.disasm(p.get_data(b,e.EndAddress-b),b))
for a,s in sites.items():
    assert len(s)==12 and p.get_data(a,len(s))==s,hex(a)
    instructions=function(a)
    edges={i.address for i in instructions}
    assert a in edges,hex(a)
    end=min(i for i in edges if i>=a+5)
    assert end<=a+len(s)
    for i in instructions:
        if i.mnemonic.startswith('j') and i.op_str.startswith('0x'):
            assert not a<int(i.op_str,16)<end,(hex(a),hex(i.address))
    assert not any(a<b<end for b in sites)
    for b in [values['NOTE_SPRITE_CREATED'], art['BEAM_DRAW'][0], art['BOMB_DRAW'][0],
              values['BPM_BAR_PATCH'], values['MEASURE_PATCH']]:
        assert end<=b or b+12<=a, (hex(a),hex(b))
    print(f'{a:06x} {end-a} bytes',', '.join(i.mnemonic+' '+i.op_str for i in instructions if a<=i.address<end))
# MSVC splits this routine into three unwind ranges at the register saves.
start = guards['HOLD_FRAME'][0] - 12
target = hex(guards['HOLD_WRAPPER'][0])
returns = {i.address + i.size for i in d.disasm(p.get_data(start, 0x5f4), start)
           if i.mnemonic == 'call' and i.op_str == target}
assert returns == {guards[k][0] + 5 for k in ('HEAD_A','HEAD_B','HEAD_C','TAIL_A','TAIL_B','BODY')}
print(len(guards),'guards,',len(sites),'sites and',len(returns),'hold returns verified')
