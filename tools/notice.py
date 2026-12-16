# Makes src/notice.inc: the picture shown when the program was started with too little memory, where neither the game nor the console's own dialog can run.
import io, os, sys
from PIL import Image, ImageDraw, ImageFont
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if len(sys.argv) < 2: sys.exit('usage: python notice.py <font file with Chinese characters> [picture.png]')
def font(n, bold=False):
    f = ImageFont.truetype(sys.argv[1], n)
    try: f.set_variation_by_axes([700 if bold else 400])
    except OSError: pass                                        # not a variable font
    return f
im = Image.new('RGB', (1280, 720), (8, 20, 32))
d = ImageDraw.Draw(im)
d.rectangle((140, 110, 1140, 610), fill=(14, 36, 56), outline=(47, 168, 255), width=3)
d.text((640, 185), '内存不足，无法启动 OpenTavern', font=font(46, True), fill=(255, 255, 255), anchor='mm')
for i, t in enumerate(['从相册进入自制程序菜单时，系统只给很少的内存。', '', '请这样启动：', '1. 回到主屏幕，按住 R 键不放，同时打开任意一个游戏', '2. 出现自制程序菜单后，选择“OpenTavern”']):
    d.text((220, 275 + i * 46), t, font=font(30), fill=(200, 225, 245), anchor='lm')
d.text((640, 560), '按任意键返回', font=font(28), fill=(98, 200, 255), anchor='mm')
b = io.BytesIO()
im.quantize(16).save(b, 'PNG', optimize=True)
b = b.getvalue()
with open(os.path.join(root, 'src', 'notice.inc'), 'w', newline='\n') as f:
    f.write('// made by tools/notice.py\nstatic const unsigned char NOTICE[] = {\n')
    for i in range(0, len(b), 32): f.write(','.join(map(str, b[i:i + 32])) + ',\n')
    f.write('};\n')
if len(sys.argv) > 2: im.save(sys.argv[2])
print(len(b), 'bytes')
