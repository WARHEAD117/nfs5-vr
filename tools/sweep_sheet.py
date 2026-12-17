# sweep_sheet.py dir [dir...] out.png [w]: per run dir one row of the 4 views (ahead, left, right, ahead-down), labelled
import sys, os
from PIL import Image, ImageDraw, ImageFont
dirs, out = sys.argv[1:-1], sys.argv[-1]
w = 480; h = 270; F = ImageFont.truetype(r'C:\Windows\Fonts\msyhbd.ttc', 20)
o = Image.new('RGB', (4 * w, len(dirs) * h)); d = ImageDraw.Draw(o)
for r, dd in enumerate(dirs):
    for c, n in enumerate(('04_end', 'drag_00', 'drag_01', 'drag_03')):
        f = os.path.join(dd, n + '.png')
        if os.path.exists(f): o.paste(Image.open(f).convert('RGB').resize((w, h)), (c * w, r * h))
    lab = os.path.basename(dd)
    lf = os.path.join(os.path.dirname(dd), 'labels.txt')
    if os.path.exists(lf):
        for line in open(lf, encoding='utf-8'):
            if line.startswith(lab + ' '): lab = line.strip()
    d.rectangle((0, r * h, 8 + 11 * len(lab), r * h + 28), fill=(0, 0, 0)); d.text((4, r * h + 2), lab, font=F, fill=(255, 230, 120))
o.save(out); print(o.size)
