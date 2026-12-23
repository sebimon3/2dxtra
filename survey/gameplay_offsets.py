"""Read a local game image and its matching September offset table for offline checks."""
import codecs
import hashlib
from pathlib import Path
import re

import pefile


VERSIONS = {
    '3755587f44785effe5008f74cfe7dccbdf423ad09feead48e00a90f78a42fe83': '2026091600-010',
    '2167a64a2028e494c8ef8e61d0d2a19dde7a8826664db5c537f44b91c0b536ad': '2026091600-012',
}


def load_image(path):
    version = VERSIONS[hashlib.sha256(Path(path).read_bytes()).hexdigest()]
    pe = pefile.PE(str(path), fast_load=True)
    text = Path(f'src/2dxtra/offsets/{version}.cc').read_text()
    values = {name: int(rva, 16) for name, rva in re.findall(
        r'\.(\w+)\s*=\s*(?:base \+ )?(0x[\da-f]+)', text)}
    header = pe.OPTIONAL_HEADER
    assert getattr(header, 'SizeOfCode') == values['DLL_CODE_SIZE']
    assert getattr(header, 'AddressOfEntryPoint') == values['DLL_ENTRYPOINT']
    assert getattr(header, 'SizeOfImage') == values['DLL_IMAGE_SIZE']
    return pe, text, values


def validate(pe, text, group, count):
    section = text.split(f'.{group} = {{', 1)[1].split('\n    },', 1)[0]
    rows = re.findall(r'\.(\w+)\s*=\s*\{base \+ (0x[\da-f]+),\s*"([^"]+)"(?:, (\d+))?\}',
                      section)
    guards = {}
    for name, rva, encoded, delta in rows:
        address = int(rva, 16)
        signature = codecs.escape_decode(encoded.encode())[0]
        assert pe.get_data(address, len(signature)) == signature, name
        offset = int(delta or 0)
        assert offset < len(signature)
        guards[name] = (address, signature, offset)
    assert len(guards) == count, len(guards)
    return guards
