from PIL import Image, ImageDraw
import math
W,H=1920,1080; cx,cy=W/2,H/2
def hsh(x):
    x&=0xffffffff; x^=x>>16; x=(x*0x7feb352d)&0xffffffff; x^=x>>15; x=(x*0x846ca68b)&0xffffffff; x^=x>>16; return x
def rnd(i,k): return (hsh((i*2654435761+k*97+13)&0xffffffff)&0xffffff)/16777216.0
acc=(75,143,232); top=(20,40,90)
lv=[max(0,min(1, 0.95-0.03*b + 0.25*math.exp(-((b-14)/3)**2) - 0.012*max(0,b-20)*b/10)) for b in range(32)]
beat=0.8; t=12.0; phase=30.0
img=Image.new('RGBA',(W,H)); d=ImageDraw.Draw(img)
for y in range(H): d.line([(0,y),(W,y)],fill=tuple(int(top[i]+(2-top[i])*y/H) for i in range(3)))
def lay(): return Image.new('RGBA',(W,H),(0,0,0,0))
o=lay(); od=ImageDraw.Draw(o)
for i in range(90):
    sp=12+rnd(i,2)*28; y=H+30-((rnd(i,3)*1200+phase*sp)%(H+60)); x=rnd(i,1)*W+math.sin(t*.3+i)*20; r=1.5+rnd(i,4)*3
    a=0.2+0.4*(0.5+0.5*math.sin(t*1.3+i*1.7)); c=acc if i%3==0 else (255,255,255); od.ellipse([x-r,y-r,x+r,y+r],fill=c+(int(255*a),))
for b in range(32):
    bw=W/32; hg=6+lv[b]*220
    for k in range(int(hg)):
        od.line([(b*bw+3,H-k),(b*bw+bw-3,H-k)],fill=acc+(int(255*0.28*(k/hg)),))
img.alpha_composite(o)
r0=190+beat*28
o=lay(); od=ImageDraw.Draw(o)
R=r0+70; od.ellipse([cx-R,cy-R,cx+R,cy+R],fill=acc+(int(255*(0.05+0.10*beat)),))
R=r0-24; od.ellipse([cx-R,cy-R,cx+R,cy+R],fill=(0,0,0,int(255*.35)))
R=r0-10; od.ellipse([cx-R,cy-R,cx+R,cy+R],outline=(255,255,255,int(255*(0.35+0.3*beat))),width=3)
for i in range(64):
    b=i if i<32 else 63-i; l=lv[b]; a=(i/64)*2*math.pi+math.pi/2+t*0.05; ln=16+l*300; ca,sa=math.cos(a),math.sin(a)
    m=min(1,l*1.2); c=tuple(int(acc[j]+(255-acc[j])*m) for j in range(3))
    od.line([(cx+ca*r0,cy+sa*r0),(cx+ca*(r0+ln),cy+sa*(r0+ln))],fill=c+(int(255*.85),),width=9)
img.alpha_composite(o)
img.convert('RGB').resize((960,540)).save('/tmp/music_bg.png'); print('ok')
