#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <chrono>
#include "fetchcurl.inc"
extern "C" void ppcv_set_font_dir(const char*);
extern "C" { typedef int (*ff)(const char*,char**,int*); void ppweb_set_fetch(ff); int ppweb_next_image(char*,int); void ppweb_feed_image(const char*,const unsigned char*,int); void ppweb_relayout(unsigned char*,int,int,int); }
extern "C" {
struct ppjs_host { void (*nav)(const char*,int,const char*); void (*req)(int,const char*,const char*,const char*,const char*); int (*load)(const char*,char**,int*);
  int (*cookie_get)(const char*,char*,int); void (*cookie_set)(const char*,const char*); int (*store_get)(const char*,char**); void (*store_set)(const char*,const char*);
  void (*url_changed)(const char*); void (*media)(const char*); void (*log)(const char*); };
int ppjs_init(const char*, const ppjs_host*); void ppjs_load(const char*,const char*); char *ppjs_snapshot(void); void ppjs_tick(void); void ppjs_shutdown(void);
void ppweb_container_init(const char*); void ppweb_render(const char*,const char*,unsigned char*,int,int,const char*); int ppweb_doc_height(void);
}
static int nlog=0;
static void h_nav(const char*u,int,const char*){ printf("NAV %s\n",u); } static void h_req(int,const char*,const char*u,const char*,const char*){ }
static int h_load(const char*u,char**b,int*n){ return curl_fetch(u,b,n); } static int h_ck(const char*,char*o,int c){ o[0]=0; return 0; } static void h_cks(const char*,const char*){}
static int h_sg(const char*,char**j){ *j=strdup("{}"); return 1; } static void h_ss(const char*,const char*){} static void h_url(const char*){} static void h_media(const char*){}
static void h_log(const char*l){ if(nlog++<12) printf("  [js] %.220s\n",l); }
static double ms(){ return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc,char**argv){
  ppweb_container_init("/home/claude/src46/assets/browser_fonts"); ppweb_set_fetch(curl_fetch); ppcv_set_font_dir("/home/claude/src46/assets/browser_fonts"); 
  ppjs_host h{h_nav,h_req,h_load,h_ck,h_cks,h_sg,h_ss,h_url,h_media,h_log};
  double t0=ms(); ppjs_init("/home/claude/src46/assets/ppweb/runtime.js",&h); double t1=ms();
  FILE*f=fopen(argv[1],"rb"); std::string html; char b[65536]; size_t n; while((n=fread(b,1,sizeof b,f))>0) html.append(b,n); fclose(f);
  ppjs_load(html.c_str(), argv[2]); double t2=ms(); ppjs_tick();
  char*s=ppjs_snapshot(); double t3=ms();
  static unsigned char buf[1280*1024*4]; for(int i=0;i<1280*1024;i++){buf[i*4]=0x20;buf[i*4+1]=0x21;buf[i*4+2]=0x24;buf[i*4+3]=255;}
  ppweb_render(s,argv[2],buf,1280,1024,0); double t4=ms();
  { char iu[2048]; int k=0; while(k<40 && ppweb_next_image(iu,sizeof iu)){ char*ib=0; int il=0; if(curl_fetch(iu,&ib,&il)) ppweb_feed_image(iu,(unsigned char*)ib,il); else ppweb_feed_image(iu,0,0); free(ib); k++; }
    for(int i=0;i<1280*1024;i++){buf[i*4]=0x20;buf[i*4+1]=0x21;buf[i*4+2]=0x24;buf[i*4+3]=255;} ppweb_relayout(buf,1280,1024,0); printf("images fetched %d\n",k); }
  printf("runtime init %.0f ms | load+scripts %.0f ms | snapshot %.0f ms (%zu chars) | layout+paint %.0f ms | page %d px\n",t1-t0,t2-t1,t3-t2,strlen(s),t4-t3,ppweb_doc_height());
  FILE*o=fopen("/tmp/lhtest/real.ppm","wb"); fprintf(o,"P6\n1280 1024\n255\n"); for(int i=0;i<1280*1024;i++) fwrite(buf+i*4,1,3,o); fclose(o); free(s); ppjs_shutdown(); return 0; }
