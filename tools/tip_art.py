"""Bake the fixed alert vocabulary with the rest of the wrist art."""
from pathlib import Path
import os
from PIL import Image, ImageDraw, ImageFont


messages = (
    ('Rescue', '生命垂危，需要救援'),
    ('Tongue', '被舌头缠住了'),
    ('Bile', '被胆汁溅中了'),
    ('Witch', '你惊动了witch'),
    ('Fire', '身上着火了'),
    ('Acid', '踩到酸液了'),
    ('Adrenaline', '已注射肾上腺素'),
    ('Pills', '已服用止痛药'),
    ('Kit', '已使用医疗包'),
    ('Explosive', '已部署高爆弹药包'),
    ('Incendiary', '已部署燃烧弹药包'),
    ('Defib', '已用电击器救活队友'),
    ('KillSmoker', '你击杀了smoker'),
    ('KillBoomer', '你击杀了boomer'),
    ('KillHunter', '你击杀了hunter'),
    ('KillSpitter', '你击杀了spitter'),
    ('KillJockey', '你击杀了jockey'),
    ('KillCharger', '你击杀了charger'),
    ('KillTank', '你击杀了tank'),
    ('KillWitch', '你击杀了witch'),
    ('StayClose', '和队友一起行动'),
    ('Light', '靠近witch时关掉手电'),
    ('Shove', '推开感染者再换弹'),
    ('Crouch', '蹲下射击更精准'),
    ('BileJar', '胆汁罐能引开感染者'),
    ('Alarm', '别射击装有警报的车'),
    ('UpdateFound', '手环有新版本'),
    ('Restart', '重启游戏生效'),
    ('UpdateError', '手环更新异常'),
)


def sprites(typeface):
    # Fixed, rasterised phrases only. No run-time font loading or layout.
    root = Path(os.environ['WINDIR']) / 'Fonts'
    face = next(root / name for name in ('msyhbd.ttc', 'msyh.ttc', 'simhei.ttf')
                if (root / name).is_file())
    font = ImageFont.truetype(str(face), 144)
    sources = []
    for name, text in messages:
        # Fit proportional names and leave room for descenders in "jockey",
        # "charger" and "spitter" without moving the original CJK phrases.
        width, origin = len(text)*18, (0, 86)
        if any(c.isascii() and c.isalpha() for c in text):
            left, top, right, bottom = font.getbbox(text, anchor='lm')
            width = (right-left+23)//8
            origin = (8-left, 88-(top+bottom)//2)
        mask = Image.new('L', (8*width, 176))
        ImageDraw.Draw(mask).text(origin, text, font=font, fill=255, anchor='lm')
        sources.append((name, mask, width, 22))
    title = ImageFont.truetype(typeface, 166)
    for name in ('Error', 'Warning', 'Success', 'Info', 'Kill'):
        label = name.upper()
        mask = Image.new('L', (int(title.getlength(label))+26, 176))
        ImageDraw.Draw(mask).text((12, 88), label, font=title, fill=255, anchor='lm', stroke_width=2)
        sources.append((name, mask, round(mask.width/8), 22))
        icon = Image.new('L', (192, 192))
        pen = ImageDraw.Draw(icon)
        if name == 'Error':
            pen.polygon([(96,6), (188,176), (4,176)], fill=255)
            pen.line((96,64,96,120), 0, 18)
            pen.ellipse((86,135,106,155), 0)
        elif name == 'Warning':
            pen.ellipse((32,6,160,133), fill=255)
            pen.rectangle((66,104,126,144), fill=255)
            pen.line([(65,72),(96,101),(127,72)], 0, 13)
            pen.line((96,99,96,144), 0, 13)
            pen.rectangle((66,154,126,167), fill=255)
            pen.rectangle((78,175,114,186), fill=255)
        elif name == 'Kill':
            pen.ellipse((25,25,167,167), outline=255, width=15)
            for a,b in ((96,0),(96,192),(0,96),(192,96)):
                pen.line((a,b,(a+96)//2,(b+96)//2),255,15)
            pen.ellipse((80,80,112,112),fill=255)
        elif name == 'Info':
            pen.ellipse((10,10,182,182), fill=255)
            pen.ellipse((83,40,109,66), fill=0)
            pen.rectangle((85,82,107,145), fill=0)
        else:
            pen.ellipse((10,10,182,182), fill=255)
            pen.line([(46,96),(81,130),(148,60)], 0, 21)
        sources.append((name+'Icon', icon, 24, 24))
    # Pack taller icons first so the longer mixed-language phrases still fit
    # in the 2048px distance-field atlas at full resolution.
    sources.sort(key=lambda item: (-item[3], -item[2]))
    for name, mask, w, h in sources:
        yield 'tip'+name, mask.resize((w,h), Image.Resampling.LANCZOS), \
            mask.resize((round(1.6*w),round(1.6*h)), Image.Resampling.LANCZOS)
