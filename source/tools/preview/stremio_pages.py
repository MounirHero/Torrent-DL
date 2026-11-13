# Stremio / Nuvio: how it works natively (every addon at once) - 3 pages in the Social/A2 style.
import sys
exec(open('/tmp/gd_prev.py').read().split("style=sys.argv[1]")[0])
v=sys.argv[1]
def header(tabs, on):
    w1=text('semibold','PS PLAY',96,86,30,hexc(WH),'l',2); text('regular','STREMIO',96+w1+12,86,30,hexc(WH,0.9),'l',2)
    x=560
    for i,t_ in enumerate(tabs):
        o=i==on; w_=measure('semibold' if o else 'regular',t_,24)
        if o: rrect(x-20,58,w_+40,46,23,hexc(WH))
        text('semibold' if o else 'regular',t_,x,90,24,hexc(0x111318) if o else hexc(WH,0.78)); x+=w_+46
def glass(x,y,w,h,a=0.66):
    rrect(x,y,w,h,28,hexc(0x14161f,a)); shape((x,y,x+w,y+h),lambda d,t:d.rounded_rectangle([t(x,y),t(x+w,y+h)],radius=28*S,outline=hexc(WH,0.12),width=2*S))
def poster(x,y,w,h,c,title,sel=False,prog=None,badge=None):
    if sel: glow(x,y,w,h,18,hexc(WH,0.16))
    rrect(x,y,w,h,16,hexc(c,0.9)); grad_v(x,y+h*0.5,w,h*0.5,hexc(0,0),hexc(0,0.6))
    text('semibold',title,x+14,y+h-18,18,hexc(WH))
    if prog is not None: rrect(x+14,y+h-10,w-28,4,2,hexc(WH,0.25)); rrect(x+14,y+h-10,(w-28)*prog,4,2,hexc(PINK))
    if badge: bw=measure('semibold',badge,13)+18; rrect(x+w-bw-10,y+10,bw,24,12,hexc(0,0.55)); text('semibold',badge,x+w-bw/2-10,y+27,13,hexc(WH),'c')
    if sel: shape((x-4,y-4,x+w+4,y+h+4),lambda d,t:d.rounded_rectangle([t(x-4,y-4),t(x+w+4,y+h+4)],radius=20*S,outline=hexc(WH),width=4*S))
tabs=['Continue watching','Home','Movies','Series','Anime','Addons','Subtitles']
bg(blur=0)
grad_h(0,0,1300,1080,hexc(0x05060b,0.94),hexc(0x05060b,0.25)); grad_v(0,520,1920,560,hexc(0x05060b,0.2),hexc(0x05060b,0.97))
if v=='1':
    header(tabs,0)
    text('semibold','CONTINUE WATCHING',98,200,22,hexc(PINK),'l',3)
    text('light','Frieren',90,300,90,hexc(WH))
    text('regular','Series  \u00b7  S1 E07  \u00b7  14 min left  \u00b7  last played yesterday 22:40',98,352,24,hexc(WH,0.78))
    rrect(98,382,640,6,3,hexc(WH,0.2)); rrect(98,382,450,6,3,hexc(PINK))
    x=96
    for i,(l,p) in enumerate([('Resume S1 E07',True),('Next episode',False),('Episodes',False),('\u00b7\u00b7\u00b7',False)]): x+=pill(x,420,l,p,i==0)+16
    gx,gy,gw,gh=1150,150,674,330; glass(gx,gy,gw,gh)
    text('semibold','PLAYS FROM',gx+36,gy+52,16,hexc(WH,0.55),'l',2)
    text('semibold','Torrentio  \u00b7  1080p  \u00b7  3.1 GB',gx+36,gy+92,24,hexc(WH))
    text('regular','the same source as last time, whatever addon is open',gx+36,gy+124,18,hexc(WH,0.6))
    text('semibold','DETAILS FROM',gx+36,gy+184,16,hexc(WH,0.55),'l',2)
    text('semibold','Anime Kitsu  (kitsu: IDs)',gx+36,gy+224,24,hexc(WH))
    text('regular','subtitles: OpenSubtitles  \u00b7  Italian, auto-translated off',gx+36,gy+256,18,hexc(WH,0.6))
    text('semibold','Recently watched',96,640,26,hexc(WH,0.9)); text('regular','8 titles  \u00b7  newest first  \u00b7  Options: remove from the list',330,640,19,hexc(WH,0.45))
    items=[(0x6a3fd6,'Frieren',0.7,'S1 E07'),(0x2f6fd6,'Dune: Part Two',0.35,'MOVIE'),(0xd6803f,'Shogun',0.9,'S1 E10'),(0x1f9e8a,'One Piece',0.2,'E1089'),(0xb83f6a,'Oppenheimer',0.6,'MOVIE'),(0x3f8ad6,'The Bear',0.5,'S3 E02')]
    for i,(c,t_,pr,b) in enumerate(items):
        sel=i==0; w,h=(230,330) if sel else (210,300); x=96+i*236+(0 if i==0 else 24); y=680 if sel else 695
        poster(x,y,w,h,c,t_,sel,pr,b)
    hints([('l1','Tabs'),('cross','Resume'),('options','Remove'),('circle','Back')])
elif v=='2':
    header(tabs,5)
    text('semibold','ADDONS',98,200,22,hexc(PINK),'l',3)
    text('light','All together',90,290,80,hexc(WH))
    for k,l in enumerate(['As in Stremio: every addon that is on adds what it has.','Catalogs on Home and in their tab, details from the addon','that knows the ID, sources and subtitles from ALL of them.']):
        text('regular',l,98,336+k*28,20,hexc(WH,0.75))
    rows=[('Cinemeta',['CATALOGS','DETAILS'],'movie  series  \u00b7  tt IDs',True,0x7b5bf5),
          ('Anime Kitsu',['CATALOGS','DETAILS'],'anime  \u00b7  kitsu IDs',True,0xd6803f),
          ('Torrentio',['SOURCES'],'movie  series  anime',True,0x2f9e6a),
          ('Anime Catalogs',['CATALOGS'],'needs setup: choose its catalogs',True,0x3f8ad6),
          ('Animeo',['SOURCES'],'anime  \u00b7  kitsu IDs',True,0xb83f6a),
          ('OpenSubtitles',['SUBTITLES'],'every type',True,0x5d6d7e)]
    for i,(n,caps,info,on,c) in enumerate(rows):
        y=440+i*86; sel=i==3
        if sel: rrect(84,y-6,940,78,18,hexc(WH,0.10)); shape((84,y-6,1024,y+72),lambda d,t,y=y:d.rounded_rectangle([t(84,y-6),t(1024,y+72)],radius=18*S,outline=hexc(WH,0.6),width=2*S))
        rrect(104,y+6,54,54,14,hexc(c)); text('semibold',n[0],131,y+44,26,hexc(WH),'c')
        text('semibold',n,180,y+30,24,hexc(WH)); text('regular',info,180,y+56,16,hexc(AMB if 'setup' in info else WH,0.85 if 'setup' in info else 0.5))
        bx=560
        for cp in caps:
            bw=measure('semibold',cp,13)+22; col={'CATALOGS':CY,'DETAILS':0xa98bff,'SOURCES':GRN,'SUBTITLES':AMB}[cp]
            rrect(bx,y+18,bw,28,14,hexc(col,0.16)); text('semibold',cp,bx+bw/2,y+37,13,hexc(col),'c',1); bx+=bw+8
        toggle(940,y+16,on)
    gx,gy,gw,gh=1100,150,724,620; glass(gx,gy,gw,gh)
    text('semibold','ANIME CATALOGS',gx+36,gy+52,16,hexc(WH,0.55),'l',2)
    text('light','Anime Catalogs',gx+32,gy+124,48,hexc(WH))
    text('regular','v1.4  \u00b7  catalogs only (no details, no sources)',gx+36,gy+162,19,hexc(WH,0.6))
    rrect(gx+36,gy+190,gw-72,70,16,hexc(AMB,0.12)); circle(gx+62,gy+225,7,hexc(AMB))
    text('semibold','Empty until it is set up',gx+84,gy+220,20,hexc(AMB)); text('regular','its catalogs are chosen on its web page: scan the QR with the phone',gx+84,gy+246,16,hexc(WH,0.7))
    text('semibold','WHAT IT ADDS',gx+36,gy+306,16,hexc(WH,0.55),'l',2)
    for k,l in enumerate(['Home: nothing yet (0 catalogs)','Anime tab: its catalogs, next to Kitsu\u2019s','Details: from Anime Kitsu (same kitsu IDs)','Sources: from Torrentio, Animeo']):
        circle(gx+50,gy+344+k*40-6,5,hexc(CY)); text('regular',l,gx+68,gy+344+k*40,19,hexc(WH,0.85))
    x=gx+36
    for i,(l,p) in enumerate([('Set up (QR)',True),('Move up',False),('Remove',False)]): x+=pill(x,gy+gh-96,l,p,False)+14
    hints([('l1','Tabs'),('cross','On / off'),('square','Order'),('triangle','Add addon'),('options','Set up / remove'),('circle','Back')])
else:
    header(tabs,6)
    text('semibold','SUBTITLES',98,200,22,hexc(PINK),'l',3)
    text('light','Subtitles',90,290,80,hexc(WH))
    rowsd=[('Subtitles','On',True),('Language','Italiano',False),('Auto-translate','On  \u00b7  when there is no track in your language',False),('Size','Medium',False),('Delay','0.0 s',False),('From addons','OpenSubtitles',False)]
    for i,(k,val,sel) in enumerate(rowsd):
        y=340+i*84
        if i==1: rrect(84,y-6,940,74,18,hexc(WH,0.10)); shape((84,y-6,1024,y+68),lambda d,t,y=y:d.rounded_rectangle([t(84,y-6),t(1024,y+68)],radius=18*S,outline=hexc(WH,0.6),width=2*S))
        text('semibold',k,112,y+38,25,hexc(WH))
        if k=='Subtitles': toggle(940,y+14,True)
        else:
            text('regular',val,1000,y+38,22,hexc(WH,0.75),'r')
            if i==1: text('semibold','<',1000-measure('regular',val,22)-30,y+38,22,hexc(WH,0.5)); text('semibold','>',1012,y+38,22,hexc(WH,0.5))
    gx,gy,gw,gh=1100,150,724,620; glass(gx,gy,gw,gh,0.5)
    a2=ART.resize((652*S,367*S)).convert('RGBA'); img.alpha_composite(a2,((gx+36)*S,(gy+80)*S))
    text('semibold','PREVIEW',gx+36,gy+52,16,hexc(WH,0.55),'l',2); text('semibold','it  \u00b7  auto-translated',gx+gw-36,gy+52,16,hexc(PINK),'r')
    s_='Ciao, come stai? Andiamo.'; w_=measure('semibold',s_,32)+36
    rrect(gx+gw/2-w_/2,gy+380,w_,46,10,hexc(0,0.65)); text('semibold',s_,gx+gw/2,gy+413,32,hexc(WH),'c')
    text('semibold','HOW IT IS CHOSEN',gx+36,gy+490,16,hexc(WH,0.55),'l',2)
    for k,l in enumerate(['1  a track in Italian (inside the file or from an addon)','2  else the first track, translated into Italian','3  else none']):
        text('regular',l,gx+36,gy+528+k*30,18,hexc(WH,0.8))
    hints([('l1','Tabs'),('dpad','Move / change'),('cross','Change'),('circle','Back')])
img.resize((W,H),Image.LANCZOS).convert('RGB').save('/mnt/user-data/outputs/stremio_%s.png'%({'1':'continue_watching','2':'addons','3':'subtitles'}[v])); print('ok',v)
