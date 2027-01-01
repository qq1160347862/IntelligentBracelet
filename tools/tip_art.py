"""Bake the fixed alert vocabulary with the rest of the wrist art."""
from pathlib import Path
import os
from PIL import Image, ImageDraw, ImageFont


# One pair per Tip in src/tip_types.h. The HUD checks order, width and
# the maximum number of glyphs per animated card at compile time.
messages = (
    ('Rescue', '生命垂危，需要救援', 'Need help now'),
    ('Tongue', '被舌头缠住了', 'Caught by a Smoker'),
    ('Bile', '被胆汁溅中了', 'Covered in bile'),
    ('Fire', '身上着火了', 'You are on fire'),
    ('Witch', '你惊动了witch', 'Witch startled'),
    ('Acid', '踩到酸液了', 'Get out of the acid'),
    ('Adrenaline', '已注射肾上腺素', 'Adrenaline used'),
    ('Pills', '已服用止痛药', 'Pills taken'),
    ('Kit', '已使用医疗包', 'First aid applied'),
    ('Explosive', '已部署高爆弹药包', 'Explosive ammo set'),
    ('Incendiary', '已部署燃烧弹药包', 'Incendiaries set'),
    ('Defib', '已用电击器救活队友', 'Teammate revived'),
    ('KillSmoker', '你击杀了smoker', 'Killed a Smoker'),
    ('KillBoomer', '你击杀了boomer', 'Killed a Boomer'),
    ('KillHunter', '你击杀了hunter', 'Killed a Hunter'),
    ('KillSpitter', '你击杀了spitter', 'Killed a Spitter'),
    ('KillJockey', '你击杀了jockey', 'Killed a Jockey'),
    ('KillCharger', '你击杀了charger', 'Killed a Charger'),
    ('KillTank', '你击杀了tank', 'Killed a Tank'),
    ('KillWitch', '你击杀了witch', 'Killed a Witch'),
    ('StayClose', '和队友一起行动', 'Stay with your team'),
    ('Light', '靠近witch时关掉手电', 'Witch - lights off'),
    ('Shove', '推开感染者再换弹', 'Shove then reload'),
    ('Crouch', '蹲下射击更精准', 'Crouch to aim'),
    ('BileJar', '胆汁罐能引开感染者', 'Bile lures hordes'),
    ('Alarm', '别射击装有警报的车', 'Avoid car alarms'),
    ('UpdateFound', '手环有新版本', 'Update available'),
    ('Restart', '重启游戏生效', 'Restart to apply'),
    ('UpdateError', '手环更新异常', 'Update failed'),
)


def sprites(typeface):
    # Preserve the original Chinese masks. English reuses Bender glyphs.
    root = Path(os.environ['WINDIR']) / 'Fonts'
    face = next(root / name for name in ('msyhbd.ttc', 'msyh.ttc', 'simhei.ttf')
                if (root / name).is_file())
    font = ImageFont.truetype(str(face), 144)
    sources = []
    for name, text, _ in messages:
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
