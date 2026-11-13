#include <cstdio>
#include <cstdlib>
#include <cstring>
extern "C" {
struct ppjs_host { void (*nav)(const char*,int,const char*); void (*req)(int,const char*,const char*,const char*,const char*); int (*load)(const char*,char**,int*);
  int (*cookie_get)(const char*,char*,int); void (*cookie_set)(const char*,const char*); int (*store_get)(const char*,char**); void (*store_set)(const char*,const char*);
  void (*url_changed)(const char*); void (*media)(const char*); void (*log)(const char*); void (*scroll_to)(int); };
int ppjs_init(const char*, const ppjs_host*); void ppjs_load(const char*,const char*); char *ppjs_snapshot(void); void ppjs_tick(void); void ppjs_shutdown(void); int ppjs_dirty(void);
void ppjs_set_geometry(const char*,int); void ppjs_set_scroll(int,int,int); void ppjs_eval(const char*);
void ppweb_container_init(const char*); void ppweb_render(const char*,const char*,unsigned char*,int,int,const char*); int ppweb_doc_height(void); char *ppweb_geometry(void);
}
static void n0(const char*,int,const char*){} static void r0(int,const char*,const char*,const char*,const char*){} static int l0(const char*,char**,int*){return 0;}
static int c0(const char*,char*o,int){o[0]=0;return 0;} static void cs(const char*,const char*){} static int sg(const char*,char**j){*j=strdup("{}");return 1;} static void ss(const char*,const char*){}
static void u0(const char*){} static void m0(const char*){} static void lg(const char*l){ printf("  [js] %s\n",l); } static int want=-1; static void st(int y){ want=y; }
static unsigned char buf[1280*900*4];
static void layout(){ char*s=ppjs_snapshot(); ppweb_render(s,"https://t/",buf,1280,900,0); free(s); char*g=ppweb_geometry(); ppjs_set_geometry(g,ppweb_doc_height()); free(g); }
int main(){ ppweb_container_init("/home/claude/src46/assets/browser_fonts"); ppjs_host h{n0,r0,l0,c0,cs,sg,ss,u0,m0,lg,st}; ppjs_init("/home/claude/src46/assets/ppweb/runtime.js",&h);
 const char*html=R"(<html><body style="margin:0;font-family:sans-serif"><div id="hdr" style="height:120px;background:#333">header</div><ul id="list"></ul><div id="sentinel" style="height:10px"></div>
 <script>
  let n = 0; const list = document.getElementById('list');
  function more(){ for (let i=0;i<20;i++){ const li=document.createElement('li'); li.style.height='40px'; li.textContent='item '+(++n); list.appendChild(li);} console.log('loaded up to '+n); }
  more();
  new IntersectionObserver((es)=>{ for (const e of es) if (e.isIntersecting) more(); }).observe(document.getElementById('sentinel'));
  window.addEventListener('scroll', ()=>{ document.title = 'scrollY '+window.scrollY; });
 </script></body></html>)";
 ppjs_load(html,"https://t/"); ppjs_tick(); layout(); ppjs_tick(); if(ppjs_dirty()) layout();
 ppjs_eval("console.log('hdr rect '+JSON.stringify(document.getElementById('hdr').getBoundingClientRect())+' list h '+document.getElementById('list').offsetHeight+' page '+document.documentElement.scrollHeight)");
 for (int y=0; y<=3000; y+=600){ ppjs_set_scroll(y,1280,900); ppjs_tick(); if(ppjs_dirty()) layout(); ppjs_tick(); printf("scrolled to %d: page height %d\n", y, ppweb_doc_height()); }
 ppjs_eval("document.getElementById('sentinel').scrollIntoView()"); printf("scrollIntoView asked for y=%d\n", want);
 ppjs_shutdown(); return 0; }
