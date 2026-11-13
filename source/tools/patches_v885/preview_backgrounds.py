from PIL import Image, ImageDraw, ImageFont
import math
W,H=1920,1080
def hsh(x):
    x&=0xffffffff; x^=x>>16; x=(x*0x7feb352d)&0xffffffff; x^=x>>15; x=(x*0x846ca68b)&0xffffffff; x^=x>>16; return x
def rnd(i,k): return (hsh((i*2654435761+k*97+13)&0xffffffff)&0xffffff)/16777216.0
def mix(a,b,t):
    t=max(0,min(1,t)); return tuple(int(((a>>s)&255)*(1-t)+((b>>s)&255)*t+.5) for s in (16,8,0))
def grad(d,top,bot):
    for y in range(H): d.line([(0,y),(W,y)],fill=tuple(int(top[i]+(bot[i]-top[i])*y/H) for i in range(3)))
def circ(img,x,y,r,col,a):
    o=Image.new('RGBA',img.size,(0,0,0,0)); ImageDraw.Draw(o).ellipse([x-r,y-r,x+r,y+r],fill=col+(int(255*a),)); img.alpha_composite(o)
def sky(h,t=40.0):
    img=Image.new('RGBA',(W,H)); d=ImageDraw.Draw(img)
    kH=[0,5,6.5,8,16,18.5,20,22,24]; kT=[0x050814,0x0a1030,0x3a4a8c,0x3d7cc9,0x3a78c4,0x40306e,0x1a1640,0x070b1d,0x050814]; kB=[0x0d1430,0x2a2350,0xf2a65a,0xa9d4f5,0xb4dcf7,0xf08a5d,0x4a2c5e,0x101a3a,0x0d1430]
    k=0
    while k<7 and h>=kH[k+1]: k+=1
    f=(h-kH[k])/(kH[k+1]-kH[k]); grad(d,mix(kT[k],kT[k+1],f),mix(kB[k],kB[k+1],f))
    night=max(0,min(1,(6-h)/1.5 if h<12 else (h-19.5)/1.5))
    for i in range(140):
        if night<=.01: break
        a=night*(0.35+0.45*(0.5+0.5*math.sin(t*(0.8+rnd(i,5))+i))); circ(img,rnd(i,1)*W,rnd(i,2)*H*.75,1+rnd(i,3)*1.4,(255,255,255),a)
    if 6<h<19:
        p=(h-6)/13; x=200+p*1520; y=900-math.sin(math.pi*p)*700
        circ(img,x,y,150,(255,242,192),.08); circ(img,x,y,95,(255,242,192),.14); circ(img,x,y,58,(255,233,168),.92)
    else:
        hn=h+24 if h<12 else h; p=(hn-19)/11; x=200+p*1520; y=900-math.sin(math.pi*p)*640
        circ(img,x,y,80,(223,230,245),.08); circ(img,x,y,40,(232,236,245),.85)
    for i in range(6):
        cw=260+rnd(i,7)*260; x=((rnd(i,8)*(W+700)+t*(6+rnd(i,9)*8))%(W+700))-350; y=90+rnd(i,10)*380; a=0.05+0.07*(1-night)
        o=Image.new('RGBA',img.size,(0,0,0,0)); od=ImageDraw.Draw(o); od.rounded_rectangle([x,y,x+cw,y+54],27,fill=(255,255,255,int(255*a))); od.rounded_rectangle([x+cw*.18,y-26,x+cw*.64,y+34],30,fill=(255,255,255,int(255*a))); img.alpha_composite(o)
    return img
def particles(t=30.0,top=(20,40,90),acc=(75,143,232)):
    img=Image.new('RGBA',(W,H)); grad(ImageDraw.Draw(img),top,(2,3,10))
    for i in range(110):
        sp=12+rnd(i,2)*28; y=H+30-((rnd(i,3)*1200+t*sp)%(H+60)); x=rnd(i,1)*W+math.sin(t*.3+i)*20; r=1.5+rnd(i,4)*3.5
        a=0.25+0.5*(0.5+0.5*math.sin(t*1.3+i*1.7)); col=acc if i%3==0 else (255,255,255)
        circ(img,x,y,r*3,col,a*.12); circ(img,x,y,r,col,a)
    return img
def matrix(t=20.0):
    img=Image.new('RGBA',(W,H),(0,10,2,255)); d=ImageDraw.Draw(img); G="0123456789ABCDEF<>=+*:#$%&"
    try: font=ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf',26)
    except Exception: font=ImageFont.load_default()
    for c in range(48):
        sp=5+rnd(c,1)*9; ln=8+rnd(c,2)*8; head=(rnd(c,3)*40+t*sp)%(27+ln)
        for k in range(int(ln)):
            row=int(head)-k
            if row<0 or row>=27: continue
            a=(1-k/ln)**1.5; g=G[hsh((c*131+row*7+int(t*6+c))&0xffffffff)%len(G)]
            col=(216,255,224,int(255*.95)) if k==0 else (34,255,102,int(255*a*.8))
            d.text((c*40+20,row*40+30),g,fill=col,font=font,anchor='ms')
    return img
tiles=[sky(7.0),sky(13.0),sky(21.5),particles(),matrix()]
names=['Cielo 07:00','Cielo 13:00','Cielo 21:30','Particelle','Matrix']
out=Image.new('RGB',(3*640+40,2*360+80),(18,18,22)); dd=ImageDraw.Draw(out)
for i,(im,n) in enumerate(zip(tiles,names)):
    x=(i%3)*(640+20); y=(i//3)*(360+40)+30; out.paste(im.convert('RGB').resize((640,360)),(x,y)); dd.text((x+8,y-24),n,fill=(230,230,230))
out.save('/tmp/bg_preview.png'); print('ok')
