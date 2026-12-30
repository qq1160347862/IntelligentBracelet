"""Only the anonymous fallback and panel shapes ship with the plugin."""
from PIL import Image, ImageDraw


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
    # Fixed-function equivalents of the two analytic plates and rescue mark.
    pen=ImageDraw.Draw(sheet)
    pen.rounded_rectangle((512,128,871,223),33,fill='white')
    pen.rounded_rectangle((512,392,703,429),18,fill='white')
    pen.rectangle((788,277,806,334),fill='white')
    pen.rectangle((769,297,826,315),fill='white')
    pen.line([(769,343),(797,359),(825,343)],fill='white',width=12)
    # Empty lower left area is reserved for four dynamic UTF-8 name labels.
    with path.open('wb') as out:
        for _ in range(3):
            out.write(sheet.tobytes('raw','BGRA'))
            sheet=sheet.resize((sheet.width//2,sheet.height//2),Image.Resampling.BOX)
