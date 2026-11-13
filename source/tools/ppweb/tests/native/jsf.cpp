#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <unistd.h>
extern "C" {
struct ppjs_host { void *f[24]; };
int ppjs_init(const char*, const void*); void ppjs_load(const char*,const char*); void ppjs_tick(void); void ppjs_shutdown(void); char *ppjs_snapshot(void);
void ppjs_deliver(int,int,const char*,int,const char*,const char*); int ppjs_frame_open(const char*,const char*); int ppjs_frame_dirty(int); char *ppjs_frame_snapshot(int);
}
struct R { int id; std::string url; }; static std::vector<R> reqs;
static void lg(const char*l){ printf("  [js] %s\n",l); }
static void rq(int id,const char*,const char*u,const char*,const char*){ reqs.push_back({id,u}); }
int main(){ void *h[24] = {0}; h[1] = (void*)rq; h[9] = (void*)lg; ppjs_init("/home/claude/src46/assets/ppweb/runtime.js", h);
 ppjs_load("<html><body><p id='m'>main</p><script>fetch('/main.json').then(r=>r.text()).then(t=>document.getElementById('m').textContent='main got '+t)</script></body></html>", "https://site.test/");
 int fid = ppjs_frame_open("<html><body><div id='w'>loading...</div><script>let n=0; const w=document.getElementById('w');"
   "fetch('/widget.json').then(r=>r.json()).then(j=>{ w.textContent='widget: '+j.title; });"
   "setTimeout(()=>{ n++; const b=document.createElement('b'); b.textContent=' timer ran '+n; document.body.appendChild(b); }, 10);"
   "window.top_is_separate = (typeof document.getElementById('m') === 'object' && document.getElementById('m') === null);</script></body></html>", "https://widget.test/embed");
 printf("frame id %d, requests %zu\n", fid, reqs.size());
 for (auto &r : reqs) { std::string b = r.url.find("widget") != std::string::npos ? "{\"title\":\"Weather 21C\"}" : "\"hello\""; ppjs_deliver(r.id, 200, b.c_str(), (int)b.size(), "content-type: application/json\r\n", r.url.c_str()); }
 for (int i = 0; i < 20; i++) { ppjs_tick(); usleep(5000); }
 char *fs = ppjs_frame_snapshot(fid); char *ms = ppjs_snapshot();
 std::string F = fs, M = ms;
 printf("frame DOM: %s\n", F.substr(F.find("<body"), 200).c_str());
 printf("main  DOM: %s\n", M.substr(M.find("<body"), 120).c_str());
 printf("isolated: %s\n", F.find("main got") == std::string::npos && M.find("widget:") == std::string::npos ? "yes" : "NO");
 ppjs_shutdown(); return 0; }
