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
static int h_load(const char*u,char**b,int*n){ std::string s = strstr(u,"app.js") ? "document.getElementById('status').textContent='external script ran';" : ""; if(s.empty()) return 0; *b=(char*)malloc(s.size()+1); memcpy(*b,s.c_str(),s.size()+1); *n=(int)s.size(); return 1; }
static int h_ck(const char*,char*o,int c){ snprintf(o,c,"sid=1"); return 1; } static void h_cks(const char*,const char*){}
static int h_sg(const char*,char**j){ *j=strdup("{}"); return 1; } static void h_ss(const char*,const char*){}
static void h_url(const char*u){ printf("  URL -> %s\n",u); } static void h_media(const char*u){ printf("  MEDIA %s\n",u); }
static void h_log(const char*l){ printf("  [js] %s\n",l); }
static unsigned char buf[1280*900*4];
static void lay(const char*tag){ char*s=ppjs_snapshot(); for(int i=0;i<1280*900;i++){buf[i*4]=0x20;buf[i*4+1]=0x21;buf[i*4+2]=0x24;buf[i*4+3]=255;}
  ppweb_render(s,"https://shop.test/",buf,1280,900,0); free(s); char t[256]; ppjs_title(t,256); printf("[%s] title='%s' height=%d\n",tag,t,ppweb_doc_height());
  FILE*f=fopen((std::string("/tmp/lhtest/e2e_")+tag+".ppm").c_str(),"wb"); fprintf(f,"P6\n1280 900\n255\n"); for(int i=0;i<1280*900;i++) fwrite(buf+i*4,1,3,f); fclose(f); }
static int find(int x0,int y0,int y1,int want){ for(int y=y0;y<y1;y+=3){ int id=ppweb_hit(x0,y); if(id==want) return y; } return -1; }
int main(){
  ppweb_container_init("/home/claude/src46/assets/browser_fonts");
  ppjs_host h{h_nav,h_req,h_load,h_ck,h_cks,h_sg,h_ss,h_url,h_media,h_log};
  if(!ppjs_init("/home/claude/src46/assets/ppweb/runtime.js",&h)){ printf("init failed\n"); return 1; }
  const char*html=R"(<!doctype html><html><head><title>Shop</title><style>
  body{background:#202124;color:#e8eaed;font-family:sans-serif;margin:24px} .bar{display:flex;gap:10px;align-items:center}
  input{width:420px} .card{display:inline-block;width:240px;margin:8px;padding:12px;border-radius:12px;background:#303134} .hidden{display:none} button{cursor:pointer}
  </style><script src="/app.js" defer></script></head><body>
  <div class="bar"><input id="q" placeholder="Search products"><button id="go">Search</button><span id="status">...</span></div>
  <div id="list"></div><p><a id="about" href="/about">About (SPA link)</a></p><div id="more" class="hidden">More details shown by a click</div>
  <script>
   const list = document.getElementById('list');
   function show(items){ list.replaceChildren(...items.map(t => { const d = document.createElement('div'); d.className='card'; d.textContent=t; return d; })); }
   show(['Loading...']);
   fetch('/api/products').then(r=>r.json()).then(j=>show(j.items));
   document.getElementById('go').addEventListener('click', () => { const v = document.getElementById('q').value; show(['Results for "'+v+'"']); document.getElementById('more').classList.remove('hidden'); document.title='Search: '+v; });
   document.getElementById('about').onclick = (e) => { e.preventDefault(); history.pushState({}, '', '/about'); show(['About page (rendered by JS)']); };
  </script></body></html>)";
  ppjs_load(html,"https://shop.test/");
  lay("1_loaded");
  for(auto&r:reqs){ const char*b="{\"items\":[\"Controller\",\"Headset\",\"SSD 2TB\",\"Cover\"]}"; ppjs_deliver(r.id,200,b,(int)strlen(b),"content-type: application/json\r\n",r.url.c_str()); } reqs.clear();
  ppjs_tick(); lay("2_fetched");
  // click the input (the first point whose click focuses a text field), type, then the button next to it
  int yq=-1; char fi[512]="";
  for(int y=20;y<120&&yq<0;y+=2){ int id=ppweb_hit(200,y); if(!id) continue; ppjs_click(id); ppjs_focus_info(fi,512); if(strstr(fi,"\"editable\":true")) yq=y; }
  printf("focus after click on (200,%d): %s\n",yq,fi);
  ppjs_type("ssd",0);
  { int id=ppweb_hit(500,yq); printf("button id %d\n",id); ppjs_click(id); }
  ppjs_tick(); lay("3_searched");
  { int done=0; for(int y=100;y<400&&!done;y+=2){ int id=ppweb_hit(60,y); if(!id) continue; char t[64]; ppjs_click(id); ppjs_tick(); char*sn=ppjs_snapshot(); if(strstr(sn,"class=\"card\">About page")) { printf("SPA link clicked at y=%d\n",y); done=1; } free(sn); } }
  ppjs_tick(); lay("4_after_clicks");
  printf("back handled in page: %d\n", ppjs_back()); ppjs_tick(); lay("5_back");
  ppjs_shutdown(); return 0; }
