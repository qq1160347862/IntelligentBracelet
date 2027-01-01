"""Prepare the bracelet art, type and motion for Win32 RC."""
from pathlib import Path
from string import ascii_lowercase
import os
from PIL import Image, ImageFont, ImageDraw, ImageChops
import animation
import inventory
import sdf
import tip_art
import portraits

root = Path(__file__).resolve().parents[1]
os.chdir(root)
art = next((root / '素材').glob('*/materials/vgui/wrist'), None)
if art is None:
    raise SystemExit('Missing wrist artwork. See README.md for the required workshop files.')
source = art.parents[2]
out = root / 'build'
out.mkdir(exist_ok=True)
animation.bake(source, out/'sequence.inc')

atlas = Image.new('L', (1024, 1024))
quality = sdf.Atlas()
sprites = ['// Legacy UV, 64 px/em size and baseline metrics, then quality SDF UV.']
x, y, height = 8, 8, 0
occupied = []
quality_occupied = []


def gap(boxes, size, w, h, pad=8):
    # Reuse shelf space without moving the original sprites or changing GPU
    # allocations. Leave a gutter for legacy mips or the full SDF stencil.
    for row in sorted({pad, *(b+2*pad for _,_,_,b in boxes)}):
        if row+h > size-pad:
            break
        col = pad
        for l,t,r,b in sorted(boxes):
            if row+h+2*pad <= t or b+2*pad <= row:
                continue
            if col+w+2*pad <= l:
                break
            col = max(col,r+2*pad)
        if col+w <= size-pad:
            return col,row
    raise ValueError(f'No room for {w}x{h} sprite in {size}px atlas')


def add(name, mask, left=0, top=0, advance=0, *, detail=None, fill_gaps=False, metric_scale=1):
    global x, y, height
    w, h = mask.size
    if fill_gaps:
        x,y = gap(occupied, atlas.width, w, h)
    elif x + w > 1016:
        x, y, height = 8, y + height + 16, 0
    assert y + h <= 1016
    occupied.append((x,y,x+w,y+h))
    atlas.paste(mask, (x,y))
    values = (x/1024, y/1024, (x+w)/1024, (y+h)/1024,
              w*metric_scale, h*metric_scale, left, top, advance)
    if detail is None:
        # The shader draws rectangular fills and circular bands analytically.
        assert name in ('solid', 'band')
        values += (0, 0, 0, 0)
    else:
        if metric_scale == 1:
            uv = quality.add(detail)
        else:
            # Small caption glyphs go last, below the finished skyline.
            u,v = gap(quality_occupied, sdf.SIZE, *detail.size, sdf.PADDING)
            quality.sheet.paste(detail, (u,v))
            uv = (u/sdf.SIZE, v/sdf.SIZE, (u+detail.width)/sdf.SIZE, (v+detail.height)/sdf.SIZE)
        quality_occupied.append(tuple(round(p*sdf.SIZE) for p in uv))
        values += uv
    sprites.append('static constexpr Sprite '+name+' = {' +
                   ','.join(f'{i:.8f}f' for i in values)+'};')
    height = max(height,h)
    x += w+16


typeface = str(next(source.rglob('*bender.ttf')))
font = ImageFont.truetype(typeface,128)
detail_font = ImageFont.truetype(typeface,384)


def compass_mask(mask):
    # Retain the original ticks and chevrons. Replace the lone N in the
    # margin so all four headings have the same cap height and weight.
    w, h = mask.size
    mask.paste(0, (0, 0, w, round(.08*h)))
    for index, letter in enumerate('NESW'):
        glyph = Image.new('L',(192,192))
        ImageDraw.Draw(glyph).text((96,96),letter,font=font,anchor='mm',fill=255,stroke_width=2)
        glyph = glyph.crop(glyph.getbbox())
        height = round(h*.043)
        glyph = glyph.resize((round(glyph.width*height/glyph.height),height),Image.Resampling.LANCZOS)
        if index:
            glyph = glyph.transpose([Image.Transpose.ROTATE_270,Image.Transpose.ROTATE_180,
                                     Image.Transpose.ROTATE_90][index-1])
        x,y = [(.5,.053),(.947,.5),(.5,.947),(.053,.5)][index]
        mask.paste(glyph,(round(x*w-glyph.width/2),round(y*h-glyph.height/2)))
    return mask


for name, width in [('compass',512),('circle',352),('arrow',352),('millennium',192),
                    ('health',80),('armor',80),('frag',80),('warning',80)]:
    image = Image.open(source/'materials/vgui/wrist'/f'{name}.png').convert('RGBA')
    mask = image.getchannel('A')
    if name in ('health','armor'):
        # The dark foreground in both icons is opaque in the source PNG.
        alpha = mask
        mask = ImageChops.multiply(mask, image.convert('L'))
        assert ImageChops.subtract(alpha, mask).getextrema()[1] > 200 and mask.getextrema()[1] > 200, name
    if name == 'compass':
        mask = compass_mask(mask)
    # Use the supplied source masks before any of the legacy downsampling.
    size = {'compass':1080, 'circle':864}.get(name, 2*width)
    detail = mask.resize((size,size),Image.Resampling.LANCZOS)
    mask = mask.resize((width,width),Image.Resampling.LANCZOS)
    if name == 'arrow':
        # The two arrows occupy only the vertical centre strip.
        left,_,right,_ = mask.getbbox()
        assert left >= 144 and right <= 208
        mask = mask.crop((144,0,208,width))
        detail = detail.crop((288,0,416,size))
    add('tex_'+name, mask, detail=detail)
    if name == 'millennium':
        # Align the hard boundaries to all four mip levels. No glow falloff.
        band_x, band_y = x, y
        assert x % 8 == y % 8 == 0
        strip = Image.new('L',(32,128))
        strip.paste(255,(0,16,32,112))
        add('band',strip)


def inventory_icon(name, scale=1):
    # Single-channel silhouettes take the same in-game tint as the frag icon.
    mask = Image.new('L', (160*scale, 160*scale))
    pen = ImageDraw.Draw(mask)

    def points(coords):
        # Map pixel centres into the supersampled mask.
        return [(x*scale+scale//2, y*scale+scale//2) for x,y in coords]

    def circle(x, y, radius):
        return ((x-radius)*scale, (y-radius)*scale,
                (x+radius+1)*scale-1, (y+radius+1)*scale-1)

    if name == 'bile':
        # Three open crescents and a segmented inner ring, with enough
        # clearance between strokes to keep the biohazard legible at HUD size.
        ring = Image.new('L', mask.size)
        ImageDraw.Draw(ring).ellipse(circle(80,86,42),outline=255,width=10*scale)
        windows = Image.new('L', mask.size)
        for x,y in ((80,51),(50,103),(110,103)):
            pen.ellipse(circle(x,y,43),255)
        for x,y in ((80,41),(41,108),(119,108)):
            pen.ellipse(circle(x,y,29),0)
            pen.line(points([(80,86),(x,y)]),0,7*scale)
            pen.line(points([(x,y),(2*x-80,2*y-86)]),0,15*scale)
            ImageDraw.Draw(windows).ellipse(circle(x,y,23),255)
        pen.ellipse(circle(80,86,10),0)
        mask = ImageChops.lighter(mask,ImageChops.multiply(ring,windows))
    elif name == 'fireammo':
        pen.polygon(points([(61,4),(86,17),(104,39),(113,69),(122,59),(127,43),
                     (140,75),(141,103),(134,123),(118,141),(97,152),
                     (65,154),(43,146),(27,132),(18,110),(19,87),(30,64),
                     (36,42),(45,57),(49,78),(64,60),(72,36),(69,20)]),255)
        pen.polygon(points([(81,67),(101,94),(110,119),(107,137),(93,155),(69,155),
                     (52,140),(49,123),(58,99),(69,112),(80,89)]),0)
    elif name == 'explosiveammo':
        pen.polygon(points([(83,3),(98,47),(142,19),(120,62),(157,77),(118,94),
                     (147,137),(98,116),(77,157),(63,116),(12,143),(40,96),
                     (2,78),(41,62),(19,19),(65,46)]),255)
        pen.polygon(points([(80,43),(90,69),(112,58),(99,82),(115,101),(89,95),
                     (77,119),(68,94),(43,101),(61,80),(48,57),(71,68)]),0)
    return mask


for name, mask in inventory.masks():
    add('tex_'+name, mask, detail=mask.resize((160,160),Image.Resampling.BICUBIC))
for name in ('bile','fireammo','explosiveammo'):
    detail = inventory_icon(name,5).resize((160,160),Image.Resampling.LANCZOS)
    add('tex_'+name, inventory_icon(name).resize((80,80),Image.Resampling.LANCZOS), detail=detail)
add('solid',Image.new('L',(32,32),255))

chars = '0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ+-'
for i,c in enumerate(chars):
    l,t,r,b = font.getbbox(c,anchor='ls')
    w,h = (r-l+7)//2, (b-t+7)//2
    mask = Image.new('L',(2*w,2*h))
    ImageDraw.Draw(mask).text((3-l,3-t), c, font=font, fill=255,anchor='ls',stroke_width=1)
    # Re-rasterise the same font outline at 6x, keeping the existing baseline,
    # stroke and advance. Supersample the contour before measuring distances.
    detail = Image.new('L',(6*w,6*h))
    ImageDraw.Draw(detail).text((3*(3-l),3*(3-t)),c,font=detail_font,fill=255,anchor='ls',stroke_width=3)
    add('glyph'+str(i),mask.resize((w,h),Image.Resampling.LANCZOS),(l-3)/2,(t-3)/2,font.getlength(c)/2,
        detail=detail.resize((3*w,3*h),Image.Resampling.LANCZOS))

for name, mask, detail in tip_art.sprites(typeface):
    add(name, mask, detail=detail, fill_gaps=True)

# Only the small English captions need lowercase. Keep 64 px/em metrics
# identical to the uppercase set while storing just one small glyph per letter.
lower = []
for c in ascii_lowercase:
    l,t,r,b = font.getbbox(c,anchor='ls')
    w,h = (r-l+9)//4, (b-t+9)//4
    mask = Image.new('L',(12*w,12*h))
    ImageDraw.Draw(mask).text((3*(3-l),3*(3-t)),c,font=detail_font,fill=255,anchor='ls',stroke_width=3)
    lower.append((h,w,c,l,t,mask))
for h,w,c,l,t,mask in sorted(lower, reverse=True):
    add('tipLower'+c,mask.resize((w,h),Image.Resampling.LANCZOS),(l-3)/2,(t-3)/2,font.getlength(c)/2,
        detail=mask.resize((2*w,2*h),Image.Resampling.LANCZOS), fill_gaps=True, metric_scale=2)

sprites += ['static constexpr char charset[] = "'+chars+'";',
            'static constexpr Sprite glyphs[] = {' +
            ','.join('glyph'+str(i) for i in range(len(chars))) + '};',
            'static constexpr Sprite tipLower[] = {' + ','.join('tipLower'+c for c in ascii_lowercase) + '};',
            f'static constexpr float tipSpace = {font.getlength(" ")/2:.8f}f;',
            'struct TipMessage { Tip type; const Sprite& zh; const char* en; };',
            'static constexpr TipMessage tipMessages[] = {']
for name, zh, en in tip_art.messages:
    if not zh.strip() or not en.strip() or any(c not in chars+ascii_lowercase+' ' for c in en):
        raise ValueError(f'Incomplete or unsupported tip translation: {name}')
    sprites.append(f'    {{Tip::{name},tip{name},"{en}"}},')
sprites.append('};')
(out/'atlas.inc').write_text('\n'.join(sprites)+'\n',encoding='ascii')
with (out/'atlas.bin').open('wb') as f:
    for level in range(4):
        # Lanczos is useful on the glyphs but leaves a faint secondary line
        # beside the white band. Preserve its exact step in every mip.
        atlas.paste(strip.resize((32 >> level,128 >> level),Image.Resampling.NEAREST),
                    (band_x >> level,band_y >> level))
        f.write(atlas.tobytes())
        atlas = atlas.resize((atlas.width//2,atlas.height//2),Image.Resampling.LANCZOS)

quality.write(out/'quality.bin')
resources = ['101 RCDATA "build\\\\atlas.bin"', '102 RCDATA "build\\\\quality.bin"']
resources.append(r'''
1 VERSIONINFO
FILEVERSION 1,5,2,2
PRODUCTVERSION 1,5,2,2
FILEFLAGS 0
FILETYPE 2
BEGIN
 BLOCK "StringFileInfo"
 BEGIN
  BLOCK "040904b0"
  BEGIN
   VALUE "FileDescription", "Intelligent Bracelet for L4N\0"
   VALUE "FileVersion", "1.5.2\0"
   VALUE "ProductVersion", "1.5.2\0"
   VALUE "OriginalFilename", "IntelligentBracelet.dll\0"
   VALUE "ProductName", "IntelligentBracelet\0"
  END
 END
 BLOCK "VarFileInfo"
 BEGIN
  VALUE "Translation", 0x0409, 1200
 END
END
''')
portraits.bake(out/'portraits.bin')
for build in (1502002, 1502003):
    (out/f'identity-{build}.bin').write_bytes(f'IBUP/1\n{build}\n1.5.2\n'.encode('ascii'))
resources.extend(['#ifdef IB_LAB_NEXT', '104 RCDATA "build\\\\identity-1502003.bin"',
                  '#else', '104 RCDATA "build\\\\identity-1502002.bin"', '#endif'])
# Preserve the notices when a local installation contains only the DLL.
licenses = ('LICENSE', 'vendor/RmlUi/LICENSE.txt',
            'vendor/RmlUi/Include/RmlUi/Core/Containers/LICENSE.txt')
(out/'licenses.txt').write_bytes(b'\n\n'.join(path.encode('ascii')+b'\n'+(root/path).read_bytes()
                                              for path in licenses))
resources.append('105 RCDATA "build\\\\licenses.txt"')
resources.append('103 RCDATA "build\\\\portraits.bin"')
(out/'assets.rc').write_text('\n'.join(resources),encoding='ascii')
print('Baked original animation (39 frames), legacy sprites and 2048px SDF atlas.')
