import json,sys
from PIL import Image, ImageDraw
U='/mnt/user-data/uploads/'
g=json.load(open('grid.json'))
def boxes(r):
    B=[]
    if 'cx' in r:
        h=r['cs']//2
        for y in r['cy']:
            for x in r['cx']: B.append((x-h,y-h,x+h,y+h))
        return B
    x0,px,sx=r['x']; y0,py,sy=r['y']
    for row in range(4):
        for c in range(7 if row<3 else 3):
            X=x0+c*px; Y=y0+row*py; B.append((X,Y,X+sx,Y+sy))
    return B
if __name__=='__main__':
    out=[]
    for k in sys.argv[1].split(','):
        r=g[k]; im=Image.open(U+r['file']+'.jpg').convert('RGB'); d=ImageDraw.Draw(im)
        for b in boxes(r): d.rectangle(b,outline=(255,255,0),width=3)
        out.append(im.resize((im.width*2//3, im.height*2//3)))
    W=max(o.width for o in out); S=Image.new('RGB',(W,sum(o.height for o in out))); y=0
    for o in out: S.paste(o,(0,y)); y+=o.height
    S.save(sys.argv[2])
