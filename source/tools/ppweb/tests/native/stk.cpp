#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
extern "C" { void ppweb_container_init(const char*); void ppweb_render(const char*,const char*,unsigned char*,int,int,const char*); void ppweb_paint_scrolled(unsigned char*,int,int,int); }
static unsigned char buf[1280*600*4];
static void save(const char*n){ FILE*o=fopen(n,"wb"); fprintf(o,"P6\n1280 600\n255\n"); for(int i=0;i<1280*600;i++) fwrite(buf+i*4,1,3,o); fclose(o); }
int main(){ ppweb_container_init("/home/claude/src46/assets/browser_fonts");
 FILE*f=fopen("/tmp/sticky.html","rb"); std::string h; char b[65536]; size_t n; while((n=fread(b,1,sizeof b,f))>0) h.append(b,n); fclose(f);
 ppweb_render(h.c_str(),"http://t/",buf,1280,600,0); save("/tmp/lhtest/stk0.ppm");
 ppweb_paint_scrolled(buf,1280,600,900); save("/tmp/lhtest/stk1.ppm"); return 0; }
