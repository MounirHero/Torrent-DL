import sys
from PIL import Image, ImageDraw, ImageFont
d, title, y0, y1 = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
a = Image.open(f'{d}/ours.png').convert('RGB'); b = Image.open(f'{d}/ref.png').convert('RGB')
ca = a.crop((0, y0, a.width, min(y1, a.height))); cb = b.crop((0, y0, b.width, min(y1, b.height)))
h = max(ca.height, cb.height); gap = 20; head = 70
img = Image.new('RGB', (ca.width + cb.width + gap, h + head), (40, 40, 48))
img.paste(ca, (0, head)); img.paste(cb, (ca.width + gap, head))
dr = ImageDraw.Draw(img); f = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf', 17); f2 = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf', 14)
dr.text((10, 10), 'ppengine', fill=(255, 220, 120), font=f); dr.text((10, 36), title, fill=(220, 220, 220), font=f2)
dr.text((ca.width + gap + 10, 10), 'Riferimento (WebKit)', fill=(150, 220, 255), font=f); dr.text((ca.width + gap + 10, 36), title, fill=(220, 220, 220), font=f2)
img.save(sys.argv[5], optimize=True); print(sys.argv[5], img.size)
