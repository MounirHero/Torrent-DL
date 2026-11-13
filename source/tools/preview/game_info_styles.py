# Three styles for the game info page (installed game + cheats), with the game's pic1 as the background.
# The "game art" here is a generated stand-in for pic1/pic0 (a real game's DDS is used on the console).
import math, random, sys
exec(open('/tmp/hud.py').read())
_of = font
def font(kind, size):
    if kind == 'light':
        k=('light',size)
        if k not in _fc:
            f=ImageFont.truetype('/tmp/Montserrat.ttf', int(size*S)); f.set_variation_by_name('Light'); _fc[k]=f
        return _fc[k]
    return _of(kind, size)
from PIL import Image, ImageDraw, ImageFilter
WH=0xffffff; CY=0x5ce1ff; GRN=0x3ddc84; AMB=0xffb547; RED=0xff4d5e; PINK=0xff8ccf
def make_art():
    a=Image.new('RGB',(1920,1080)); d=ImageDraw.Draw(a)
    for y in range(1080):
        f=y/1080; d.line([(0,y),(1920,y)],fill=(int(30+120*(1-f)**2),int(20+60*(1-f)),int(70+90*(1-f))))
    d.ellipse([1180,170,1520,510],fill=(255,190,120))
    a=a.filter(ImageFilter.GaussianBlur(3)); d=ImageDraw.Draw(a)
    random.seed(3)
    for layer,(col,base,amp) in enumerate([((70,40,90),620,160),((45,25,70),720,130),((22,14,40),830,100)]):
        pts=[(0,1080)]; x=0
        while x<=1920:
            pts.append((x, base-amp*abs(math.sin(x/(260+layer*90)+layer))-random.randint(0,40))); x+=40
        pts.append((1920,1080)); d.polygon(pts,fill=col)
    for i in range(60):
        x=random.randint(0,1920); y=random.randint(0,420); d.ellipse([x,y,x+2,y+2],fill=(255,240,220))
    d.rectangle([1600,560,1640,860],fill=(18,10,30)); d.polygon([(1580,560),(1620,470),(1660,560)],fill=(18,10,30))
    return a
ART=make_art()
def bg(alpha=1.0, blur=0):
    a=ART.resize((W*S,H*S))
    if blur: a=a.filter(ImageFilter.GaussianBlur(blur*S))
    img.paste(a.convert('RGBA'),(0,0))
def pill(x,y,label,prim=False,foc=False):
    w=measure('semibold',label,24)+64
    if foc: shape((x-5,y-5,x+w+5,y+67),lambda d,t:d.rounded_rectangle([t(x-5,y-5),t(x+w+5,y+67)],radius=36*S,outline=hexc(WH),width=3*S))
    rrect(x,y,w,62,31,hexc(WH) if prim else hexc(0x000000,0.45))
    if not prim: shape((x,y,x+w,y+62),lambda d,t:d.rounded_rectangle([t(x,y),t(x+w,y+62)],radius=31*S,outline=hexc(WH,0.3),width=2*S))
    text('semibold',label,x+w/2,y+40,24,hexc(0x111318) if prim else hexc(WH,0.92),'c'); return w
def toggle(x,y,on):
    rrect(x,y,64,34,17,hexc(GRN) if on else hexc(WH,0.15)); circle(x+(47 if on else 17),y+17,13,hexc(WH))
cheats=[('Infinite health',True,'Player'),('Max money',True,'Economy'),('Unlock all cars',False,'Garage'),('No damage',True,'Player'),('Time freeze',False,'Race'),('Max XP gain',False,'Progress')]
saves=[('Today 21:14','Career - 64%'),('Yesterday 23:02','Career - 61%'),('3 Nov 18:40','Arcade')]
def hints(items, y=1049):
    ib='/home/claude/src46/assets/sysicons/buttons/'
    ws=[]
    for ic,lb in items:
        im=Image.open(ib+ic+'.png').convert('RGBA'); h_=28*S; w_=int(im.width*h_/im.height)
        ws.append((im.resize((w_,h_),Image.LANCZOS),lb,w_/S+10+measure('regular',lb,20)))
    x=1864-sum(w for _,_,w in ws)-34*(len(ws)-1)
    for im,lb,w in ws:
        img.alpha_composite(im,(int(x*S),int((y-14)*S))); text('regular',lb,x+im.width/S+10,y+7,20,hexc(WH,0.8)); x+=w+34
style=sys.argv[1]
icon=Image.new('RGBA',(300,300)); idr=ImageDraw.Draw(icon); idr.rounded_rectangle([0,0,300,300],radius=40,fill=(120,60,160)); 
icon=Image.alpha_composite(icon, ART.resize((300,300)).convert('RGBA')) if False else ART.crop((1100,150,1700,750)).resize((300,300)).convert('RGBA')
if style=='A':
    # A - CINEMATIC: the art full screen, the game big on the left, pills, glass cheat panel on the right, cards at the bottom
    bg()
    grad_h(0,0,1300,1080,hexc(0x05060b,0.92),hexc(0x05060b,0.0)); grad_v(0,620,1920,460,hexc(0x05060b,0.0),hexc(0x05060b,0.95))
    w1=text('semibold','PS PLAY',96,86,30,hexc(WH),'l',2); text('regular','GAMES',96+w1+12,86,30,hexc(WH,0.9),'l',2)
    text('semibold','PS5 GAME  \u00b7  INSTALLED',98,228,22,hexc(PINK),'l',3)
    text('light','Velocity Drift',90,340,96,hexc(WH))
    text('regular','PPSA01316  \u00b7  v1.42  \u00b7  98.4 GB  \u00b7  /user/app/PPSA01316',98,400,24,hexc(WH,0.78))
    chamfer(98,430,250,40,0,hexc(AMB,0.0)); rrect(98,428,330,40,20,hexc(AMB,0.18)); circle(120,448,6,hexc(AMB)); text('semibold','Update 1.45 in the catalog',136,455,18,hexc(AMB))
    x=96
    for i,(l,p) in enumerate([('Play',True),('Cheats  \u00b7  3 on',False),('Save data',False),('\u00b7\u00b7\u00b7',False)]): x+=pill(x,500,l,p,i==1)+16
    gx,gy,gw,gh=1100,150,724,560
    rrect(gx,gy,gw,gh,28,hexc(0x14161f,0.66)); shape((gx,gy,gx+gw,gy+gh),lambda d,t:d.rounded_rectangle([t(gx,gy),t(gx+gw,gy+gh)],radius=28*S,outline=hexc(WH,0.12),width=2*S))
    text('semibold','CHEATS  \u00b7  ENGINE RUNNING',gx+36,gy+52,18,hexc(WH,0.55),'l',2); circle(gx+gw-44,gy+46,7,hexc(GRN))
    for i,(n,on,cat) in enumerate(cheats):
        y=gy+92+i*72
        if i==0: rrect(gx+20,y-8,gw-40,64,16,hexc(WH,0.08))
        text('semibold',n,gx+40,y+20,24,hexc(WH)); text('regular',cat,gx+40,y+46,16,hexc(WH,0.5)); toggle(gx+gw-110,y+4,on)
    text('semibold','Your saves',96,798,26,hexc(WH,0.9))
    for i,(d_,s_) in enumerate(saves+[('Trophies','12 / 54')]):
        r=(96+i*330,830,306,150); c=[0x6a3fd6,0x2f6fd6,0x1f9e8a,0xd6803f][i]
        rrect(r[0],r[1],r[2],r[3],22,hexc(c,0.85)); rrect(r[0],r[1]+75,r[2],75,22,hexc(0,0.28))
        text('semibold',d_,r[0]+22,r[1]+44,22,hexc(WH)); text('regular',s_,r[0]+22,r[1]+120,18,hexc(WH,0.85))
    hints([('l1','Tabs'),('cross','Toggle'),('triangle','Launch'),('options','More'),('circle','Back')])
elif style=='B':
    # B - SHOWCASE WITH TABS: the art clear on the right, a dark column on the left with tabs Overview / Cheats / Save data / Details
    bg()
    grad_h(0,0,1920,1080,hexc(0x07080e,0.97),hexc(0x07080e,0.10)); rrect(0,0,880,1080,0,hexc(0x07080e,0.55))
    grad_v(0,820,1920,260,hexc(0,0),hexc(0x07080e,0.9))
    img.alpha_composite(icon.resize((180*S,180*S)),(96*S,120*S))
    text('display','Velocity Drift',300,186,52,hexc(WH)); text('regular','PPSA01316  \u00b7  v1.42  \u00b7  98.4 GB',302,226,22,hexc(WH,0.7))
    rrect(300,250,150,36,18,hexc(GRN,0.18)); text('semibold','CHEATS ON',375,274,15,hexc(GRN),'c',2)
    tabs=['Overview','Cheats','Save data','Details']; tx=96
    for i,t_ in enumerate(tabs):
        on=i==1; w_=text('semibold' if on else 'regular',t_,tx,366,28,hexc(WH,1 if on else 0.55))
        if on: rrect(tx,380,w_,4,2,hexc(WH))
        tx+=w_+44
    cats=['All','Player','Economy','Garage','Race']; cx_=96
    for i,c_ in enumerate(cats):
        w_=measure('semibold',c_,18)+36; rrect(cx_,412,w_,38,19,hexc(WH) if i==0 else hexc(WH,0.10)); text('semibold',c_,cx_+w_/2,437,18,hexc(0x111318) if i==0 else hexc(WH,0.8),'c'); cx_+=w_+12
    for i,(n,on,cat) in enumerate(cheats):
        y=476+i*82
        if i==0: rrect(84,y,760,72,18,hexc(WH,0.10)); shape((84,y,844,y+72),lambda d,t,y=y:d.rounded_rectangle([t(84,y),t(844,y+72)],radius=18*S,outline=hexc(WH,0.6),width=2*S))
        text('semibold',n,112,y+32,25,hexc(WH)); text('regular',cat+('  \u00b7  applied to the running game' if on else ''),112,y+58,16,hexc(GRN if on else WH,0.7 if on else 0.45))
        toggle(760,y+19,on)
    rrect(1240,860,600,120,24,hexc(0x0b0c14,0.7)); text('semibold','Play',1300,915,30,hexc(WH)); text('regular','Cheats are applied at start (engine running)',1300,950,18,hexc(WH,0.6))
    circle(1790,920,30,hexc(WH)); shape((1775,900,1810,940),lambda d,t:d.polygon([t(1782,905),t(1782,935),t(1806,920)],fill=hexc(0x111318)))
    hints([('l1','Tabs'),('dpad','Move'),('cross','Toggle'),('square','Category'),('triangle','Play'),('circle','Back')])
else:
    # C - HUD: the art blurred and dark under the console-panel frames (like Settings > System > Console)
    bg(blur=6); rrect(0,0,1920,1080,0,hexc(0x02050b,0.72))
    for x in range(60,1920,60): rrect(x,0,1,1080,0,hexc(CY,0.025))
    chamfer(40,40,1840,940,30,(0,0,0,0),1.5,hexc(CY,0.22))
    hw=text('semibold','PS PLAY',84,104,22,hexc(CY),'l',4); text('display','VELOCITY DRIFT',84+hw+22,106,36,hexc(WH),'l',2)
    text('regular','Games  >  Library  >  PPSA01316',86,134,17,hexc(WH,0.45))
    rrect(80,150,1760,1,0,hexc(CY,0.22))
    def panel(x,y,w,h,t_,tag=''):
        chamfer(x,y,w,h,22,hexc(0x07101f,0.9),1.5,hexc(CY,0.28)); line(x+w-22,y+1,x+w-1,y+22,3,hexc(CY,0.8))
        text('semibold',t_,x+28,y+44,17,hexc(CY,0.9),'l',3); rrect(x+28,y+56,46,3,1.5,hexc(CY))
        if tag: text('mono',tag,x+w-30,y+44,15,hexc(WH,0.45),'r')
    panel(80,172,560,460,'GAME','GME-01')
    a2=ART.resize((496*S,279*S)).convert('RGBA'); img.alpha_composite(a2,(112*S,240*S))
    for i,(k,v) in enumerate([('TITLE ID','PPSA01316'),('VERSION','1.42  \u2192  1.45 available'),('SIZE','98.4 GB')]):
        text('semibold',k,112,560+i*0,14,hexc(WH,0)) 
    text('mono','PPSA01316  \u00b7  v1.42  \u00b7  98.4 GB',112,560,18,hexc(WH,0.85)); text('semibold','UPDATE 1.45 IN THE CATALOG',112,596,14,hexc(AMB),'l',2)
    panel(80,652,560,298,'SAVE DATA','SAV-02')
    for i,(d_,s_) in enumerate(saves):
        y=736+i*64; circle(118,y-6,6,hexc(CY)); text('semibold',d_,140,y,20,hexc(WH)); text('regular',s_,140,y+24,15,hexc(WH,0.5))
    panel(660,172,1180,620,'CHEATS ENGINE','')
    chamfer(1560,196,250,36,10,hexc(GRN,0.10),1.5,hexc(GRN,0.7)); circle(1580,214,5,hexc(GRN)); text('semibold','ENGINE RUNNING',1594,220,14,hexc(GRN),'l',2)
    for i,(n,on,cat) in enumerate(cheats):
        y=262+i*84; r=(684,y,1132,72)
        if i==0: glow(684,y,1132,72,18,hexc(CY,0.18)); chamfer(684,y,1132,72,14,hexc(CY,0.12),2,hexc(CY))
        else: chamfer(684,y,1132,72,14,hexc(WH,0.035),1,hexc(WH,0.08))
        circle(716,y+36,16,hexc(GRN if on else WH,0.2 if on else 0.05)); circle(716,y+36,8,hexc(GRN) if on else hexc(WH,0.2))
        text('semibold',n,748,y+32,25,hexc(WH)); text('mono',cat.upper()+('  \u00b7  APPLIED' if on else ''),748,y+58,15,hexc(GRN if on else WH,0.7 if on else 0.4))
        tag='ON' if on else 'OFF'; c=GRN if on else WH
        chamfer(1700,y+20,96,32,8,hexc(c,0.10),1,hexc(c,0.6)); text('semibold',tag,1748,y+42,14,hexc(c),'c',2)
    panel(660,812,1180,138,'LAUNCH','RUN-04')
    text('regular','Triangle starts the game with the 3 cheats on  \u00b7  the engine follows the game\u2019s process',688,900,20,hexc(WH,0.75))
    hints([('dpad','Move'),('cross','On / off'),('triangle','Play'),('options','Save data'),('circle','Back')])
img.resize((W,H),Image.LANCZOS).convert('RGB').save('/mnt/user-data/outputs/game_info_style_%s.png'%style)
print('ok',style)
