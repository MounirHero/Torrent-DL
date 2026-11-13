#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "fetchcurl.inc"
extern "C" { typedef int (*ff)(const char*,char**,int*); void ppweb_set_fetch(ff); void ppweb_container_init(const char*); void ppweb_render(const char*,const char*,unsigned char*,int,int,const char*);
 char *ppweb_frames(void); void ppweb_render_frame(int,const char*,const char*,int,int); void ppweb_relayout(unsigned char*,int,int,int); }
static unsigned char buf[1280*400*4];
int main(){ ppweb_container_init("/home/claude/src46/assets/browser_fonts"); ppweb_set_fetch(curl_fetch);
 FILE*f=fopen("/tmp/fr.html","rb"); std::string h; char b[65536]; size_t n; while((n=fread(b,1,sizeof b,f))>0) h.append(b,n); fclose(f);
 // the snapshot carries data-ppid; here add one by hand
 size_t p=h.find("<iframe"); h.insert(p+7," data-ppid=\"7\"");
 ppweb_render(h.c_str(),"http://127.0.0.1:8099/fr.html",buf,1280,400,0);
 char*l=ppweb_frames(); printf("frames: %s", l?l:"(none)\n");
 char*body=0; int bl=0; curl_fetch("http://127.0.0.1:8099/inner.html",&body,&bl); ppweb_render_frame(7,body,"http://127.0.0.1:8099/inner.html",500,140);
 for(int i=0;i<1280*400;i++){buf[i*4]=0x20;buf[i*4+1]=0x21;buf[i*4+2]=0x24;buf[i*4+3]=255;} ppweb_relayout(buf,1280,400,0);
 FILE*o=fopen("/tmp/lhtest/fr.ppm","wb"); fprintf(o,"P6\n1280 400\n255\n"); for(int i=0;i<1280*400;i++) fwrite(buf+i*4,1,3,o); fclose(o); return 0; }
