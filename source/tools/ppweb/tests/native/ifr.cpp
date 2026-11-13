#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include "fetchcurl.inc"
extern "C" {
typedef int (*ff)(const char*,char**,int*); void ppweb_set_fetch(ff); void ppweb_container_init(const char*); void ppweb_render(const char*,const char*,unsigned char*,int,int,const char*); void ppweb_relayout(unsigned char*,int,int,int);
int ppjs_init(const char*, const void*); void ppjs_load(const char*,const char*); void ppjs_tick(void); void ppjs_shutdown(void); char *ppjs_snapshot(void);
int ppjs_frame_open(const char*,const char*); char *ppjs_frame_snapshot(int); void ppjs_frame_click(int,int); int ppjs_frame_focus_info(int,char*,int); void ppjs_frame_type(int,const char*,int);
int ppjs_frame_take_nav(int*,char*,int,char*,int); void ppjs_frame_reload(int,const char*,const char*);
void ppweb_render_frame(int,const char*,const char*,int,int); int ppweb_frame_box(int,int*,int*,int*,int*); int ppweb_frame_hit(int,int,int); int ppweb_hit(int,int);
}
static unsigned char buf[1280*400*4];
static void lg(const char*l){ printf("  [js] %s\n",l); }
static int fid=0, ppid=0; static std::string furl = "http://127.0.0.1:8099/widget.html";
static void draw_frame(){ char*s=ppjs_frame_snapshot(fid); ppweb_render_frame(ppid,s,furl.c_str(),420,180); free(s); for(int i=0;i<1280*400;i++){buf[i*4]=0x20;buf[i*4+1]=0x21;buf[i*4+2]=0x24;buf[i*4+3]=255;} ppweb_relayout(buf,1280,400,0); }
static std::string frame_text(){ char*s=ppjs_frame_snapshot(fid); std::string S=s; free(s); size_t a=S.find("id=\"r\""); if(a==std::string::npos){ a=S.find("id=\"d\""); } size_t g=S.find('>',a); size_t e=S.find('<',g); return S.substr(g+1,e-g-1); }
// click the frame's element whose text / id is near (lx, ly): scan a few points
static bool click_at(int lx, int ly){ int fx,fy,fw,fh; if(!ppweb_frame_box(ppid,&fx,&fy,&fw,&fh)) return false; int page = ppweb_hit(fx+lx, fy+ly); if(page!=ppid) { printf("  page hit %d, not the frame %d\n",page,ppid); return false; } int el=ppweb_frame_hit(ppid,lx,ly); if(el<=0) return false; ppjs_frame_click(fid,el); for(int i=0;i<5;i++) ppjs_tick(); draw_frame(); return true; }
int main(){ ppweb_container_init("/home/claude/src46/assets/browser_fonts"); ppweb_set_fetch(curl_fetch);
 void *h[24]={0}; h[9]=(void*)lg; ppjs_init("/home/claude/src46/assets/ppweb/runtime.js",h);
 ppjs_load("<html><body style='background:#202124;color:#e8eaed;font-family:sans-serif;margin:20px'><p>Page with a widget</p><iframe src='http://127.0.0.1:8099/widget.html' width='420' height='180'></iframe></body></html>","http://127.0.0.1:8099/page.html");
 char*s=ppjs_snapshot(); std::string S=s; ppweb_render(s,"http://127.0.0.1:8099/page.html",buf,1280,400,0); free(s);
 size_t p=S.find("<iframe"); size_t q=S.find("data-ppid=\"",p); ppid=atoi(S.c_str()+q+11);
 char*body=0; int bl=0; curl_fetch(furl.c_str(),&body,&bl); fid=ppjs_frame_open(body,furl.c_str()); free(body); for(int i=0;i<5;i++) ppjs_tick(); draw_frame();
 printf("frame %d in <iframe> ppid %d: '%s'\n", fid, ppid, frame_text().c_str());
 // the checkbox (top-left of the frame), then the field, type, then the button
 bool c1=false; for(int y=8;y<40&&!c1;y+=3) c1 = click_at(16,y) && frame_text().find("checked: true")!=std::string::npos;
 printf("checkbox click: %s -> '%s'\n", c1?"ok":"NO", frame_text().c_str());
 bool f=false; char fi[512]; for(int y=40;y<90&&!f;y+=3){ if(click_at(60,y) && ppjs_frame_focus_info(fid,fi,sizeof fi)) f=true; }
 printf("field focus: %s\n", f?fi:"NO");
 ppjs_frame_type(fid,"X7K2",0); for(int i=0;i<3;i++) ppjs_tick();
 bool b=false; for(int x=175;x<260&&!b;x+=5) for(int y=40;y<90&&!b;y+=3){ if(click_at(x,y) && frame_text().find("sent: X7K2")!=std::string::npos) b=true; }
 printf("button: %s -> '%s'\n", b?"ok":"NO", frame_text().c_str());
 bool n=false; for(int y=100;y<170&&!n;y+=3){ if(click_at(30,y)){ int nf; char u[2048], post[256]; if(ppjs_frame_take_nav(&nf,u,sizeof u,post,sizeof post)){ char*b2=0; int l2=0; curl_fetch(u,&b2,&l2); furl=u; ppjs_frame_reload(nf,b2,u); free(b2); for(int i=0;i<5;i++) ppjs_tick(); draw_frame(); n=true; } } }
 printf("link inside the frame: %s -> '%s'\n", n?"ok":"NO", frame_text().c_str());
 FILE*o=fopen("/tmp/lhtest/ifr.ppm","wb"); fprintf(o,"P6\n1280 400\n255\n"); for(int i=0;i<1280*400;i++) fwrite(buf+i*4,1,3,o); fclose(o); ppjs_shutdown(); return 0; }
