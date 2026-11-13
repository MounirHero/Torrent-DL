#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <thread>
#include <atomic>
#include <unistd.h>
#include "fetchcurl.inc"
extern "C" {
int ppjs_init(const char*, const void*); void ppjs_load(const char*,const char*); void ppjs_tick(void); char *ppjs_snapshot(void); void ppjs_eval(const char*);
void ppjs_deliver(int,int,const char*,int,const char*,const char*);
typedef int (*ff)(const char*,char**,int*); void ppweb_set_fetch(ff); void ppweb_container_init(const char*); void ppweb_render(const char*,const char*,unsigned char*,int,int,const char*); void ppweb_relayout(unsigned char*,int,int,int);
int ppmedia_pump(void); int ppmedia_audio_take(float*,int); void ppcv_set_font_dir(const char*);
}
struct R { int id; std::string url; }; static std::vector<R> reqs;
static void lg(const char*l){ printf("%s\n",l); }
static void rq(int id,const char*,const char*u,const char*,const char*){ reqs.push_back({id,u}); }
static int ld(const char*u,char**b,int*n){ return curl_fetch(u,b,n); }
static std::atomic<bool> run{true}; static std::atomic<long> taken{0};
int main(){
  ppweb_container_init("/home/claude/src46/assets/browser_fonts"); ppweb_set_fetch(curl_fetch);
  void *h[24] = {0}; h[1] = (void*)rq; h[2] = (void*)ld; h[9] = (void*)lg; ppjs_init("/home/claude/src46/assets/ppweb/runtime.js", h);
  std::thread mixer([]{ float buf[480*2]; while (run) { taken += ppmedia_audio_take(buf, 480); usleep(10000); } });   // 48 kHz in 10 ms steps
  FILE*f=fopen("/tmp/vid.html","rb"); std::string s; char b[65536]; size_t n; while((n=fread(b,1,sizeof b,f))>0) s.append(b,n); fclose(f);
  ppjs_load(s.c_str(),"http://127.0.0.1:8099/vid.html");
  static unsigned char buf[1280*500*4];
  for (int i = 0; i < 220; i++) {
    std::vector<R> q; q.swap(reqs);
    for (auto &r : q) { char *body = 0; int bl = 0; const int ok = curl_fetch(r.url.c_str(), &body, &bl); ppjs_deliver(r.id, ok ? 200 : 0, body, bl, "", r.url.c_str()); free(body); }
    ppjs_tick(); usleep(10000);
  }
  char *snap = ppjs_snapshot(); ppweb_render(snap, "http://127.0.0.1:8099/vid.html", buf, 1280, 500, 0); free(snap);
  ppmedia_pump(); for (int i = 0; i < 1280*500; i++) { buf[i*4]=0x20; buf[i*4+1]=0x21; buf[i*4+2]=0x24; buf[i*4+3]=255; } ppweb_relayout(buf, 1280, 500, 0);
  FILE*o=fopen("/tmp/lhtest/vid.ppm","wb"); fprintf(o,"P6\n1280 500\n255\n"); for(int i=0;i<1280*500;i++) fwrite(buf+i*4,1,3,o); fclose(o);
  ppjs_eval("console.log(document.getElementById('o').textContent)");
  printf("audio frames the mixer took: %ld\n", taken.load());
  run = false; mixer.join(); fflush(stdout); _exit(0); }
