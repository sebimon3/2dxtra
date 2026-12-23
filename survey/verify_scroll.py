"""Verify reverse hook coverage and relocation windows without executing game code."""
from pathlib import Path
import hashlib, re, capstone, pefile

binary=Path('.survey/bm2dx.dll')
assert hashlib.sha256(binary.read_bytes()).hexdigest()=='2167a64a2028e494c8ef8e61d0d2a19dde7a8826664db5c537f44b91c0b536ad'
p=pefile.PE(str(binary),fast_load=True)
p.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_EXCEPTION']])
d=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_64)
source=Path('src/2dxtra/features/reverse_scroll.cc').read_text()
guards={int(a,16):bytes.fromhex(s) for a,s in re.findall(r'\{(0x[0-9a-f]+),"([a-f0-9]+)"',source)}
assert len(guards)==29
for a,s in guards.items(): assert p.get_data(a,12)==s,hex(a)
sites={a:s for a,s in guards.items() if f'"{s.hex()}",nullptr' not in source}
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
    for b in [0x3359a0,0x823a03,0x81cdda,0x81f44a,0x7431a9]:
        assert end<=b or b+12<=a, (hex(a),hex(b))
    print(f'{a:06x} {end-a} bytes',', '.join(i.mnemonic+' '+i.op_str for i in instructions if a<=i.address<end))
# MSVC splits this routine into three unwind ranges at the register saves.
returns={i.address+i.size for i in d.disasm(p.get_data(0x82f300,0x5f4),0x82f300) if i.mnemonic=='call' and i.op_str=='0x335960'}
header=Path('src/2dxtra/features/reverse_scroll.h').read_text()
assert returns=={int(a,16) for a in re.findall('case (0x[0-9a-f]+):',header)}
print(len(guards),'guards,',len(sites),'sites and',len(returns),'hold returns verified')
