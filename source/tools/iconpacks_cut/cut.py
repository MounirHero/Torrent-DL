import json, os
from PIL import Image
from overlay2 import boxes
U='/mnt/user-data/uploads/'
g=json.load(open('grid.json'))
g['9']['x']=[39,183,165]; g['9']['y']=[36,183,164]
json.dump(g,open('grid.json','w'),indent=1)
NAMES=['shop','cloud','emulators','library','pkg','payloads','news',
       'vr2','vnc','mediahub','youtube','gallery','music','dlna',
       'recents','files','download','torrent','iptv','social','android',
       'books','browser','settings']
EXTRA=['theme','console','favorites','search']   # glitch only (row 4, cols 4-7)
PACKS={'1':'synthwave','2':'glass','3':'metro','4':'glossy','5':'glitch','6':'ps_blue','7':'xbox_dark',
       '8':'hud','9':'steampunk','10':'neon','11':'xbox_green'}
OUT='/home/claude/icons_new/out'
for k,d in PACKS.items():
    r=g[k]; im=Image.open(U+r['file']+'.jpg').convert('RGB')
    B=boxes(r); names=NAMES+(EXTRA if k=='5' else [])
    assert len(B)==len(names),(k,len(B),len(names))
    os.makedirs(f'{OUT}/{d}',exist_ok=True)
    ins=0 if 'cx' in r else 2
    for b,n in zip(B,names):
        x0,y0,x1,y1=b
        c=im.crop((x0+ins,y0+ins,x1-ins+1,y1-ins+1)).resize((256,256),Image.LANCZOS).convert('RGBA')
        c.save(f'{OUT}/{d}/{n}.png',optimize=True)
    print(d,len(names),'icone, da',r['file'])
