# ours | reference side by side, labelled, scaled for viewing
import sys
from PIL import Image, ImageDraw, ImageFont
ours, ref, out, title = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
a = Image.open(ours).convert('RGB'); b = Image.open(ref).convert('RGB')
h = max(a.height, b.height); gap = 24; head = 56
img = Image.new('RGB', (a.width + b.width + gap, h + head), (40, 40, 48))
img.paste(a, (0, head)); img.paste(b, (a.width + gap, head))
d = ImageDraw.Draw(img)
f = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf', 26)
d.text((16, 14), 'ppengine (il nostro motore) - ' + title, fill=(255, 220, 120), font=f)
d.text((a.width + gap + 16, 14), 'Riferimento (WebKit)', fill=(150, 220, 255), font=f)
maxw = 1800
if img.width > maxw: img = img.resize((maxw, int(img.height * maxw / img.width)), Image.LANCZOS)
img.save(out, optimize=True)
print(out, img.size)
