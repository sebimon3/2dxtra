"""Run with cover_tests.exe followed by optional local bm2dx.dll paths."""
import subprocess, sys, tempfile
from pathlib import Path
import pefile
from PIL import Image
from gameplay_offsets import load_image, validate

for path in sys.argv[2:] or ['.survey/bm2dx.dll']:
    pe, text, values = load_image(path)
    guards = validate(pe, text, 'ARTWORK', 30)
    assert guards['POOL_DRAW'][0] == values['SPRITE_DRAW_FN']
    lookup = values['NOTE_BATCHES']
    assert pe.get_data(lookup, 3) == b'\x48\x8d\x05'
    delta = int.from_bytes(pe.get_data(lookup + 3, 4), 'little', signed=True)
    assert lookup + 7 + delta == values['NOTE_BATCH_DATA']
    print(path, len(guards), 'artwork guards and batch address verified', flush=True)
afp = pefile.PE('.survey/afp-core.dll')
exports = {s.name for s in getattr(afp, 'DIRECTORY_ENTRY_EXPORT').symbols}
assert {b'XCd229cc000088', b'XCd229cc000073'} <= exports

with tempfile.TemporaryDirectory(dir='.survey') as tmp:
    root = Path(tmp)
    for name in ['shared','mixed','invalid']:
        folder = root/name/'cover'
        folder.mkdir(parents=True)
        image = Image.new('RGBA',(432,724),(1,2,3,127))
        image.putpixel((431,723),(8,9,17,201))
        image.save(folder/'cover.png')
    mixed = root/'mixed/cover'
    image.save(root/'custom.PNG')
    image.save(root/'ignored.bmp')
    for name, value in [('sudden',11), ('hidden',12), ('lift',13)]:
        Image.new('RGBA',(432,724),(1,2,value,255)).save(mixed/(name+'.png'))
    image.resize((434,726)).save(folder/'sudden.png')
    image.save(folder/'hidden.png',format='BMP')
    (folder/'lift.png').write_bytes(b'corrupt')
    # Generate neutral fixtures so no artwork is required in the checkout.
    for group,sizes in {'J':[(750,100),(250,100),(204,100),(160,100),(204,100),(740,400)],
                        'F':[(47,47)],'N':[(52,15),(40,15),(90,15),(90,15)],
                        'B':[(52,723),(40,723),(90,723)],'L':[(432,724)]}.items():
        for index,size in enumerate(sizes,1):
            Image.new('RGBA',size,(64,index,192,200)).save(root/f'{group}{index:02}.png')
    for name,size,delays in [('E01',(170,154),[20]*3+[30]*5+[20]),('L01',(432,724),[80]*16)]:
        frames=[Image.new('RGB',size,(10*n,48,128)) for n in range(len(delays))]
        frames[0].save(root/f'{name}.gif',save_all=True,append_images=frames[1:],duration=delays)
    for i, width in enumerate((52,40,90,90),11):
        Image.new('RGBA',(width,width),(32,160,224,255)).save(root/f'arrow{i}.png')
    frames=[]
    for index in range(4):
        im=Image.new('RGBA',(170,154))
        im.paste((50*index,255,1,255),(3+index*15,10,20+index*15,30))
        frames.append(im)
    frames[0].save(root/'dispose.gif',save_all=True,append_images=frames[1:],disposal=[1,3,2,1],duration=[10,20,30,40])
    for p in root.glob('*.gif'):
        with Image.open(p) as gif, p.with_suffix('.bgra').open('wb') as out:
            for i in range(getattr(gif,'n_frames',1)):
                gif.seek(i)
                im=gif.convert('RGBA')
                im.paste((0,0,0,0),mask=im.getchannel('A').point(lambda a: 255 if not a else 0))
                out.write(im.tobytes('raw','BGRA'))
    subprocess.run([sys.argv[1], str(root)],check=True)
