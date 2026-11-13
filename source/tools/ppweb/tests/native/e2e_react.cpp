// host end to end: runtime.js + linkedom in QuickJS, litehtml layout, clicks by hit test, typing, pushState
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
extern "C" {
struct ppjs_host { void (*nav)(const char*,int,const char*); void (*req)(int,const char*,const char*,const char*,const char*); int (*load)(const char*,char**,int*);
  int (*cookie_get)(const char*,char*,int); void (*cookie_set)(const char*,const char*); int (*store_get)(const char*,char**); void (*store_set)(const char*,const char*);
  void (*url_changed)(const char*); void (*media)(const char*); void (*log)(const char*); };
int ppjs_init(const char*, const ppjs_host*); void ppjs_load(const char*,const char*); char *ppjs_snapshot(void); int ppjs_dirty(void); void ppjs_tick(void); void ppjs_shutdown(void);
void ppjs_deliver(int,int,const char*,int,const char*,const char*); void ppjs_click(int); int ppjs_focus_info(char*,int); void ppjs_type(const char*,int); int ppjs_back(void); void ppjs_title(char*,int);
void ppweb_container_init(const char*); void ppweb_render(const char*,const char*,unsigned char*,int,int,const char*); int ppweb_hit(int,int); int ppweb_doc_height(void);
}
struct Req { int id; std::string url, method, body; };
static std::vector<Req> reqs; static std::string navto;
static void h_nav(const char*u,int how,const char*b){ navto=u; printf("  NAV(%d) %s %s\n",how,u,b?b:""); }
static void h_req(int id,const char*m,const char*u,const char*b,const char*){ reqs.push_back({id,u,m,b?b:""}); }
static int h_load(const char*u,char**b,int*n){ if(!strstr(u,"app.js")) return 0; FILE*f=fopen("/tmp/reacttest/app.js","rb"); std::string s; char t[65536]; size_t k; while((k=fread(t,1,sizeof t,f))>0) s.append(t,k); fclose(f); *b=(char*)malloc(s.size()+1); memcpy(*b,s.data(),s.size()); (*b)[s.size()]=0; *n=(int)s.size(); return 1; }
static int h_ck(const char*,char*o,int c){ snprintf(o,c,"sid=1"); return 1; } static void h_cks(const char*,const char*){}
static int h_sg(const char*,char**j){ *j=strdup("{}"); return 1; } static void h_ss(const char*,const char*){}
static void h_url(const char*u){ printf("  URL -> %s\n",u); } static void h_media(const char*u){ printf("  MEDIA %s\n",u); }
static void h_log(const char*l){ printf("  [js] %s\n",l); }
static unsigned char buf[1280*900*4];
static void lay(const char*tag){ char*s=ppjs_snapshot(); for(int i=0;i<1280*900;i++){buf[i*4]=0x20;buf[i*4+1]=0x21;buf[i*4+2]=0x24;buf[i*4+3]=255;}
  ppweb_render(s,"https://react.test/",buf,1280,900,0); free(s); char t[256]; ppjs_title(t,256); printf("[%s] title='%s' height=%d\n",tag,t,ppweb_doc_height());
  FILE*f=fopen((std::string("/tmp/lhtest/e2e_")+tag+".ppm").c_str(),"wb"); fprintf(f,"P6\n1280 900\n255\n"); for(int i=0;i<1280*900;i++) fwrite(buf+i*4,1,3,f); fclose(f); }
static int find(int x0,int y0,int y1,int want){ for(int y=y0;y<y1;y+=3){ int id=ppweb_hit(x0,y); if(id==want) return y; } return -1; }
int main(){
  ppweb_container_init("/home/claude/src46/assets/browser_fonts");
  ppjs_host h{h_nav,h_req,h_load,h_ck,h_cks,h_sg,h_ss,h_url,h_media,h_log};
  if(!ppjs_init("/home/claude/src46/assets/ppweb/runtime.js",&h)){ printf("init failed\n"); return 1; }
  const char*html=R"(<!doctype html><html><head><title>React</title><style>body{background:#202124;color:#e8eaed;font-family:sans-serif;margin:24px} nav a{margin-right:16px;color:#8ab4f8} .row{padding:4px 0} input{width:300px} button{margin-top:12px;padding:8px 16px}</style></head>
  <body><div id="root"></div><script src="/app.js"></script></body></html>)";
  ppjs_load(html,"https://react.test/");
  for(int i=0;i<5;i++) ppjs_tick();
  for(auto&r:reqs){ const char*b="{\"items\":[\"Apple\",\"Banana\",\"Cherry\",\"Grape\",\"Melon\"]}"; ppjs_deliver(r.id,200,b,(int)strlen(b),"content-type: application/json\r\n",r.url.c_str()); } reqs.clear();
  for(int i=0;i<5;i++) ppjs_tick();
  lay("r1_loaded");
  auto click_text=[&](const char*needle)->bool{ for(int y=20;y<500;y+=3) for(int x=30;x<700;x+=20){ int id=ppweb_hit(x,y); if(!id) continue; char*sn=ppjs_snapshot(); std::string S=sn; free(sn); std::string key=std::string("data-ppid=\"")+std::to_string(id)+"\""; size_t p=S.find(key); if(p==std::string::npos) continue; size_t gt=S.find('>',p); if(S.compare(gt+1,strlen(needle),needle)==0){ ppjs_click(id); for(int i=0;i<4;i++) ppjs_tick(); return true; } } return false; };
  bool b1=click_text("Clicked 0"); bool b2=click_text("Clicked 1"); printf("counter clicks: %d %d\n",b1,b2); lay("r2_counter");
  // the filter field: click it, type "an"
  { bool ok=false; for(int y=60;y<200&&!ok;y+=3){ int id=ppweb_hit(100,y); if(!id) continue; ppjs_click(id); char fi[256]; ppjs_focus_info(fi,256); if(strstr(fi,"\"editable\":true")) { ppjs_type("an",0); ok=true; } } for(int i=0;i<4;i++) ppjs_tick(); printf("filter typed: %d\n",ok); }
  lay("r3_filter");
  printf("about link: %d\n", click_text("About")); lay("r4_about");
  printf("back: %d\n", ppjs_back()); for(int i=0;i<4;i++) ppjs_tick(); lay("r5_back");
  ppjs_shutdown(); return 0; }
