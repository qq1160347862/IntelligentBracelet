"""Bake the anonymous portrait, panel shapes and vital-sign overlays."""
from PIL import Image, ImageDraw


def vital_mark(down):
    # Author in dial units. Both renderers share these two mipmapped masks.
    size = 1024
    alpha = Image.new('L', (size, size))
    pen = ImageDraw.Draw(alpha)

    def path(points, value=255):
        pen.polygon([(round(size * (.5 + x/32.5)), round(size * (.5 + y/32.5)))
                     for x, y in points], fill=value)

    if down:
        path([(-12.3,-1.1), (-6.8,-1.1), (-3.4,-10), (-1.6,-10),
              (2,5.3), (4.9,-3.3), (6.4,-3.3), (8.1,-1.1), (13.2,-1.1),
              (12.3,1.1), (7,1.1), (6.1,-.3), (2.8,9.9), (.9,9.9),
              (-2.7,-5.2), (-5.3,1.1), (-13.1,1.1)])
    else:
        # Flatline with a broken lead and a hollow, chamfered endpoint.
        path([(-12.36,-1.16), (-9.61,-1.16), (-10.59,1.16), (-13.34,1.16)])
        path([(-7.16,-1.16), (6.5,-1.16), (6.5,1.16), (-8.14,1.16)])
        for r, ink in ((3.9,255), (1.7,0)):
            b = r * (2**.5 - 1)
            path([(8.9+x,y) for x,y in ((-b,-r),(b,-r),(r,-b),(r,b),
                                        (b,r),(-b,r),(-r,b),(-r,-b))], ink)
    mark = Image.new('RGBA', (128,128), 'white')
    mark.putalpha(alpha.resize(mark.size, Image.Resampling.BOX))
    return mark


def bake(path):
    # The first row is patched from the active GAME search path at runtime.
    sheet=Image.new('RGBA',(1024,512))
    mask=Image.new('L',(512,512))
    ImageDraw.Draw(mask).ellipse((8,8,503,503),fill=255)
    mask=mask.resize((128,128),Image.Resampling.LANCZOS)
    face=Image.new('RGB',(128,128),'#284050')
    pen=ImageDraw.Draw(face)
    pen.ellipse((41,22,87,72),fill='#d4e6ef')
    pen.ellipse((12,76,116,162),fill='#d4e6ef')
    face.putalpha(mask)
    sheet.paste(face,(512,256))
    # Fixed-function equivalents of the two analytic plates.
    pen=ImageDraw.Draw(sheet)
    pen.rounded_rectangle((512,128,871,223),33,fill='white')
    pen.rounded_rectangle((512,392,703,429),18,fill='white')
    # Outside all runtime portrait, name and health-ring upload regions.
    sheet.paste(vital_mark(True), (736,256))
    sheet.paste(vital_mark(False), (736,384))
    # Empty lower left area is reserved for four dynamic UTF-8 name labels.
    with path.open('wb') as out:
        for _ in range(3):
            out.write(sheet.tobytes('raw','BGRA'))
            sheet=sheet.resize((sheet.width//2,sheet.height//2),Image.Resampling.BOX)
