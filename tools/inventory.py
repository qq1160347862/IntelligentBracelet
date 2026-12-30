"""Rebake the small HUD mask cache from the local stock L4D2 install.

Only this optional step needs the Python vpk package. Regular plugin builds
consume the processed masks so the game and Workshop are never read at runtime.
"""
import argparse
from pathlib import Path
import re
from struct import unpack_from

from PIL import Image, ImageFilter, ImageOps


# Name in the bracelet atlas, script name, inset, optical stroke compensation.
# Thin objects need extra coverage to survive the HUD's mip chain, especially
# the syringe needle, bottle wick and the pipe bomb's fuse.
ITEMS = (
    ('pipe',          'pipe_bomb',              3, 0.85),
    ('molotov',       'molotov',                3, 0.75),
    ('medkit',        'first_aid_kit',          5, 0.00),
    ('defib',         'defibrillator',          3, 0.15),
    ('explosivepack', 'upgradepack_explosive',  3, 0.00),
    ('firepack',      'upgradepack_incendiary', 3, 0.00),
    ('pills',         'pain_pills',             5, 0.00),
    ('adrenaline',    'adrenaline',             2, 1.00),
)
SIZE = 80
CACHE = Path(__file__).with_suffix('.png')


def masks():
    with Image.open(CACHE) as atlas:
        if atlas.mode != 'L' or atlas.size != (SIZE*len(ITEMS), SIZE):
            raise ValueError('Invalid inventory mask cache')
        for i, (name, *_) in enumerate(ITEMS):
            yield name, atlas.crop((i*SIZE, 0, (i+1)*SIZE, SIZE))


def stock_sheet(archive, path):
    # Both stock iconsheets are single-frame, 512px DXT5 textures, with the
    # full-resolution mip at the end of the VTF. Reject a changed format.
    data = archive.get_file('materials/'+path+'.vtf').read()
    if (data[:4] != b'VTF\0' or unpack_from('<2H', data, 16) != (512, 512)
            or unpack_from('<I', data, 52)[0] != 15 or len(data) != 349784):
        raise ValueError('Unexpected stock HUD texture: '+path)
    return Image.frombytes('RGBA', (512, 512), data[-512*512:], 'bcn', 3).getchannel('A')


def bake(game_dir):
    import vpk
    archive = vpk.open(str(game_dir/'left4dead2'/'pak01_dir.vpk'))
    sheets = {}
    atlas = Image.new('L', (SIZE*len(ITEMS), SIZE))
    for i, (name, script, inset, weight) in enumerate(ITEMS):
        data = archive.get_file('scripts/weapon_'+script+'.txt').read().decode('latin1')
        section = re.search(r'"weapon"\s*\{([^}]+)\}', data.split('TextureData', 1)[1])
        fields = dict(re.findall(r'"(\w+)"\s*"([^"]+)"', section[1]))
        sheet = fields['file']
        if sheet not in sheets:
            sheets[sheet] = stock_sheet(archive, sheet)
        x, y, w, h = (int(fields[key]) for key in ('x','y','width','height'))
        mask = sheets[sheet].crop((x,y,x+w,y+h))
        mask = mask.point(lambda a: (a-20)*255/215)
        if not mask.getbbox():
            raise ValueError('Empty stock HUD icon: '+name)
        mask = mask.crop(mask.getbbox())
        size = 2*(SIZE-2*inset)
        mask = ImageOps.contain(mask, (size, size), Image.Resampling.LANCZOS)
        mask = ImageOps.expand(mask, 2*inset)
        if weight:
            mask = Image.blend(mask, mask.filter(ImageFilter.MaxFilter(3)), weight)
        mask = mask.resize((mask.width//2, mask.height//2), Image.Resampling.LANCZOS)
        atlas.paste(mask, (i*SIZE+(SIZE-mask.width)//2, (SIZE-mask.height)//2))
    atlas.save(CACHE)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game-dir', type=Path, default=Path('build/game'))
    bake(parser.parse_args().game_dir)
