#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
extern "C" { int ppjs_init(const char*, const void*); void ppjs_load(const char*,const char*); void ppjs_tick(void); void ppjs_shutdown(void); }
static void lg(const char*l){ printf("%s\n",l); }
int main(){ void *h[24] = {0}; h[9] = (void*)lg; ppjs_init("/home/claude/src46/assets/ppweb/runtime.js", h);
 FILE*f=fopen("/tmp/wasm.html","rb"); std::string s; char b[65536]; size_t n; while((n=fread(b,1,sizeof b,f))>0) s.append(b,n); fclose(f);
 ppjs_load(s.c_str(),"https://t/"); for(int i=0;i<50;i++) ppjs_tick(); ppjs_shutdown(); return 0; }
