# Three variants of style A (cinematic) for the game info page. Stand-in art for pic1.
import sys
exec(open('/tmp/gd_prev.py').read().split("style=sys.argv[1]")[0])
v=sys.argv[1]
icon=ART.crop((1100,150,1700,750)).resize((300,300)).convert('RGBA')
def header():
    w1=text('semibold','PS PLAY',96,86,30,hexc(WH),'l',2); text('regular','GAMES',96+w1+12,86,30,hexc(WH,0.9),'l',2)
def glass(x,y,w,h):
    rrect(x,y,w,h,28,hexc(0x14161f,0.66)); shape((x,y,x+w,y+h),lambda d,t:d.rounded_rectangle([t(x,y),t(x+w,y+h)],radius=28*S,outline=hexc(WH,0.12),width=2*S))
def hero(y0=228, small_icon=False):
    if small_icon:
        img.alpha_composite(icon.resize((88*S,88*S)),(96*S,(y0-70)*S))
        text('semibold','PS5 GAME  \u00b7  INSTALLED',200,y0-30,22,hexc(PINK),'l',3)
    else: text('semibold','PS5 GAME  \u00b7  INSTALLED',98,y0,22,hexc(PINK),'l',3)
    text('light','Velocity Drift',90,y0+112,96,hexc(WH))
    text('regular','PPSA01316  \u00b7  v1.42  \u00b7  98.4 GB',98,y0+172,24,hexc(WH,0.78))
    rrect(98,y0+198,330,40,20,hexc(AMB,0.18)); circle(120,y0+218,6,hexc(AMB)); text('semibold','Update 1.45 in the catalog',136,y0+225,18,hexc(AMB))
bg()
grad_h(0,0,1300,1080,hexc(0x05060b,0.92),hexc(0x05060b,0.0)); grad_v(0,620,1920,460,hexc(0x05060b,0.0),hexc(0x05060b,0.95))
header()
if v=='1':
    # A1 - refined A: small icon by the kicker, the cheat panel with its count and a scroll bar, saves row with the newest big
    hero(260, True)
    x=96
    for i,(l,p) in enumerate([('Play',True),('Cheats  \u00b7  3 on',False),('Save data',False),('\u00b7\u00b7\u00b7',False)]): x+=pill(x,530,l,p,i==0)+16
    text('regular','The 3 cheats on are applied when the game starts',98,630,19,hexc(WH,0.55))
    gx,gy,gw,gh=1100,150,724,560; glass(gx,gy,gw,gh)
    text('semibold','CHEATS',gx+36,gy+52,18,hexc(WH,0.55),'l',2); text('regular','3 on  \u00b7  6 in this game',gx+150,gy+52,18,hexc(WH,0.45))
    rrect(gx+gw-210,gy+30,174,34,17,hexc(GRN,0.16)); circle(gx+gw-190,gy+47,6,hexc(GRN)); text('semibold','ENGINE ON',gx+gw-176,gy+53,14,hexc(GRN),'l',2)
    for i,(n,on,cat) in enumerate(cheats):
        y=gy+96+i*72
        text('semibold',n,gx+40,y+20,24,hexc(WH)); text('regular',cat,gx+40,y+46,16,hexc(WH,0.5)); toggle(gx+gw-110,y+4,on)
        if i<5: rrect(gx+40,y+60,gw-80,1,0,hexc(WH,0.06))
    rrect(gx+gw-14,gy+96,3,420,1.5,hexc(WH,0.08)); rrect(gx+gw-14,gy+96,3,300,1.5,hexc(WH,0.6))
    text('semibold','Save data',96,798,26,hexc(WH,0.9)); text('regular','3 saves  \u00b7  newest first',262,798,20,hexc(WH,0.45))
    for i,(d_,s_) in enumerate(saves):
        big=i==0; w=420 if big else 306; xx=96 if big else 96+444+(i-1)*330
        r=(xx,830,w,150); c=[0x6a3fd6,0x2f6fd6,0x1f9e8a][i]
        rrect(r[0],r[1],r[2],r[3],22,hexc(c,0.85)); rrect(r[0],r[1]+75,r[2],75,22,hexc(0,0.28))
        text('semibold',d_,r[0]+22,r[1]+44,22,hexc(WH)); text('regular',s_,r[0]+22,r[1]+120,18,hexc(WH,0.85))
        if big: rrect(r[0]+w-110,r[1]+16,94,28,14,hexc(0,0.4)); text('semibold','latest',r[0]+w-63,r[1]+35,14,hexc(WH),'c')
    hints([('dpad','Move'),('cross','Select'),('triangle','Play'),('options','More'),('circle','Back')])
elif v=='2':
    # A2 - cheats first: the cheat panel takes the whole right half, top to bottom (like the Social chat); saves in a row on the left
    hero(228)
    x=96
    for i,(l,p) in enumerate([('Play',True),('Save data',False),('\u00b7\u00b7\u00b7',False)]): x+=pill(x,500,l,p,i==0)+16
    rrect(96,592,640,60,30,hexc(GRN,0.12)); circle(126,622,7,hexc(GRN)); text('semibold','3 cheats will be applied at start',146,630,20,hexc(WH,0.9))
    gx,gy,gw,gh=1048,150,822,822; glass(gx,gy,gw,gh)
    text('semibold','CHEATS  \u00b7  ENGINE RUNNING',gx+36,gy+52,18,hexc(WH,0.55),'l',2); circle(gx+gw-44,gy+46,7,hexc(GRN))
    cats=['All','Player','Economy','Garage','Race']; cx_=gx+36
    for i,c_ in enumerate(cats):
        w_=measure('semibold',c_,17)+34; rrect(cx_,gy+76,w_,36,18,hexc(WH) if i==0 else hexc(WH,0.10)); text('semibold',c_,cx_+w_/2,gy+100,17,hexc(0x111318) if i==0 else hexc(WH,0.8),'c'); cx_+=w_+10
    for i,(n,on,cat) in enumerate(cheats+[('Super speed',False,'Race'),('Rain off',True,'Race')][:2]):
        y=gy+140+i*80
        if i==0: rrect(gx+20,y-10,gw-40,70,16,hexc(WH,0.09)); shape((gx+20,y-10,gx+gw-20,y+60),lambda d,t,y=y:d.rounded_rectangle([t(gx+20,y-10),t(gx+gw-20,y+60)],radius=16*S,outline=hexc(WH,0.55),width=2*S))
        text('semibold',n,gx+44,y+20,25,hexc(WH)); text('regular',cat+('  \u00b7  applied' if on else ''),gx+44,y+46,16,hexc(GRN if on else WH,0.75 if on else 0.45)); toggle(gx+gw-112,y+6,on)
    text('semibold','Save data',96,798,26,hexc(WH,0.9))
    for i,(d_,s_) in enumerate(saves):
        r=(96+i*312,830,290,150); c=[0x6a3fd6,0x2f6fd6,0x1f9e8a][i]
        rrect(r[0],r[1],r[2],r[3],22,hexc(c,0.85)); rrect(r[0],r[1]+75,r[2],75,22,hexc(0,0.28))
        text('semibold',d_,r[0]+22,r[1]+44,22,hexc(WH)); text('regular',s_,r[0]+22,r[1]+120,18,hexc(WH,0.85))
    hints([('dpad','Move'),('cross','Toggle'),('square','Category'),('triangle','Play'),('circle','Back')])
else:
    # A3 - one row that switches (like Android Link): L1/R1 = Cheats / Save data in the bottom row; the glass panel tells about the chosen card
    hero(228)
    x=96
    for i,(l,p) in enumerate([('Play',True),('\u00b7\u00b7\u00b7',False)]): x+=pill(x,500,l,p,i==0)+16
    gx,gy,gw,gh=1100,150,724,500; glass(gx,gy,gw,gh)
    text('semibold','CHEAT',gx+36,gy+52,18,hexc(WH,0.55),'l',2)
    text('light','Infinite health',gx+32,gy+140,56,hexc(WH))
    text('regular','Player  \u00b7  by GoldHEN cheats  \u00b7  v1.42',gx+36,gy+182,20,hexc(WH,0.6))
    paragraph=lambda *a: None
    for k,l in enumerate(['The health bar never goes down.','Applied to the running game by the cheat engine;','it stays on for the next start.']):
        text('regular',l,gx+36,gy+240+k*32,21,hexc(WH,0.8))
    rrect(gx+36,gy+360,190,48,24,hexc(GRN,0.18)); circle(gx+62,gy+384,7,hexc(GRN)); text('semibold','ON',gx+82,gy+391,20,hexc(GRN))
    text('regular','Cross: on / off',gx+250,gy+391,19,hexc(WH,0.55))
    tabs=['Cheats  3 / 6','Save data  3']; tx=96
    for i,t_ in enumerate(tabs):
        on=i==0; w_=text('semibold' if on else 'regular',t_,tx,790,26,hexc(WH,1 if on else 0.55))
        if on: rrect(tx,802,w_,4,2,hexc(WH))
        tx+=w_+40
    text('regular','L1 / R1',tx+10,790,18,hexc(WH,0.4))
    for i,(n,on,cat) in enumerate(cheats[:5]):
        sel=i==0; sc=1.08 if sel else 1.0; w,h=300*sc,150*sc; x=96+i*326+(0 if i==0 else 24); y=838-(h-150)/2
        if sel: glow(x,y,w,h,22,hexc(WH,0.14))
        rrect(x,y,w,h,22,hexc(GRN if on else 0x3a3f55,0.75 if on else 0.85)); rrect(x,y+h*0.55,w,h*0.45,22,hexc(0,0.3))
        text('semibold',n,x+22,y+52,24*sc,hexc(WH)); text('regular',cat,x+22,y+h-22,17,hexc(WH,0.8))
        toggle(x+w-86,y+16,on)
        if sel: shape((x-4,y-4,x+w+4,y+h+4),lambda d,t,x=x,y=y,w=w,h=h:d.rounded_rectangle([t(x-4,y-4),t(x+w+4,y+h+4)],radius=26*S,outline=hexc(WH),width=4*S))
    hints([('l1','Cheats / Saves'),('cross','On / off'),('triangle','Play'),('options','More'),('circle','Back')])
img.resize((W,H),Image.LANCZOS).convert('RGB').save('/mnt/user-data/outputs/game_info_A%s.png'%v); print('ok',v)
