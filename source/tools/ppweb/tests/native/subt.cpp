#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
extern "C" {
struct ppjs_host { void *f[14]; };
int ppjs_init(const char*, const void*); void ppjs_load(const char*,const char*); void ppjs_tick(void); void ppjs_shutdown(void); void ppjs_eval(const char*);
}
static void lg(const char*l){ printf("%s\n",l); }
int main(){ void *h[14] = {0}; h[9] = (void*)lg; ppjs_init("/home/claude/src46/assets/ppweb/runtime.js", h);
 FILE*f=fopen("/tmp/sub.html","rb"); std::string s; char b[65536]; size_t n; while((n=fread(b,1,sizeof b,f))>0) s.append(b,n); fclose(f);
 ppjs_load(s.c_str(),"https://t/"); for(int i=0;i<20;i++) ppjs_tick();
 ppjs_eval("console.log(document.getElementById('o').textContent)"); ppjs_shutdown(); return 0; }
