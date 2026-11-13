# v7.8: WebPanel - /logs (viewer live da telefono/PC) + API log complete
import io
p='/mnt/agents/work/bbr/ps5-homebrew-ui/src/psplay/webpanel.cpp'
s=io.open(p,encoding='utf-8').read()
def rep(old,new):
    global s
    assert s.count(old)==1,(old[:60],s.count(old)); s=s.replace(old,new)

rep('#include "psplay/pkginstall.hpp"\n','#include "psplay/pkginstall.hpp"\n#include "psplay/plog.hpp"\n')

page = r'''R"HTML(<!doctype html><html><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1">
<title>PS Play - Log</title><style>
body{margin:0;background:#0b0f18;color:#d6dbe6;font:13px/1.45 ui-monospace,Menlo,Consolas,monospace}
header{position:sticky;top:0;background:#111827;padding:8px 10px;display:flex;flex-wrap:wrap;gap:6px;align-items:center;border-bottom:1px solid #222b3d}
header b{color:#7ee2a8;margin-right:6px}button,select,input{background:#1c2536;color:#e6e9ef;border:1px solid #2d3a52;border-radius:6px;padding:5px 8px;font:inherit}
button.on{background:#7ee2a8;color:#0b0f18}#st{color:#8a96ad;margin-left:auto}
#log{padding:6px 10px;white-space:pre-wrap;word-break:break-all}
.T{color:#6b7488}.D{color:#9aa4b8}.I{color:#e6e9ef}.W{color:#f5b041}.E,.F{color:#ec7063;font-weight:bold}
.g{color:#5dade2}.h{color:#a569bd}#files{padding:6px 10px;display:none}#files a{color:#7ee2a8;display:block;padding:2px 0}
</style></head><body><header><b>PS Play &middot; LOG</b>
<select id=lv><option value=T>trace</option><option value=D selected>debug</option><option value=I>info</option><option value=W>warn</option><option value=E>error</option></select>
<input id=tag placeholder="tag (iptv, net, ui...)" size=14>
<button id=pa>Pausa</button><button id=mk>Marker</button><button id=fl>File</button>
<span>livello file:</span><button data-l=T>T</button><button data-l=D>D</button><button data-l=I>I</button>
<button id=cl>Svuota</button><span id=st></span></header>
<div id=files></div><div id=log></div><script>
var since=0,paused=false,box=document.getElementById('log'),st=document.getElementById('st');
function esc(t){return t.replace(/[&<>]/g,function(c){return{'&':'&amp;','<':'&lt;','>':'&gt;'}[c]})}
function poll(){if(paused){setTimeout(poll,1500);return}
var q='/api/logs?since='+since+'&max=400&lvl='+document.getElementById('lv').value+'&tag='+encodeURIComponent(document.getElementById('tag').value);
fetch(q).then(function(r){return r.json()}).then(function(j){
var atBottom=(window.innerHeight+window.scrollY)>=document.body.scrollHeight-40,h='';
j.lines.forEach(function(e){h+='<div class='+e.l+'>'+e.t+' '+e.l+' <span class=h>['+esc(e.h)+']</span> <span class=g>['+esc(e.g)+']</span> '+esc(e.m)+'</div>'});
if(h){box.insertAdjacentHTML('beforeend',h);while(box.childNodes.length>3000)box.removeChild(box.firstChild)}
since=j.seq;st.textContent='E '+j.errors+' · W '+j.warnings+' · worker '+j.workers+' · stalli '+j.stalls+' · file: '+j.level;
document.querySelectorAll('[data-l]').forEach(function(b){b.className=(j.level[0].toUpperCase()==b.dataset.l)?'on':''});
if(atBottom&&h)window.scrollTo(0,document.body.scrollHeight)}).catch(function(){st.textContent='PS5 non raggiungibile...'})
.then(function(){setTimeout(poll,1500)})}
function reset(){since=0;box.innerHTML=''}
document.getElementById('lv').onchange=reset;document.getElementById('tag').onchange=reset;
document.getElementById('pa').onclick=function(){paused=!paused;this.className=paused?'on':''};
document.getElementById('mk').onclick=function(){var w=prompt('Cosa hai visto? (finisce nel log)','');if(w!==null)fetch('/api/logs/marker?why='+encodeURIComponent(w))};
document.getElementById('cl').onclick=function(){if(confirm('Svuotare tutti i file di log sulla PS5?'))fetch('/api/logs/clear').then(reset)};
document.querySelectorAll('[data-l]').forEach(function(b){b.onclick=function(){fetch('/api/logs/level?set='+b.dataset.l)}});
document.getElementById('fl').onclick=function(){var f=document.getElementById('files');
if(f.style.display=='block'){f.style.display='none';return}
fetch('/api/logs/files').then(function(r){return r.json()}).then(function(j){var h='<div>'+esc(j.dir)+'</div>';
j.files.sort(function(a,b){return a.n<b.n?1:-1}).forEach(function(x){h+='<a href="/api/logs/file?name='+encodeURIComponent(x.n)+'" target=_blank>'+esc(x.n)+' ('+Math.round(x.b/1024)+' KB)</a>'});
f.innerHTML=h;f.style.display='block'})};
poll();
</script></body></html>)HTML"'''

rep('''            if (p.rfind("/api/pad", 0) == 0)
''', '''            // ---- v7.8: viewer log live (http://<ip>:2124/logs) ----
            if (p == "/logs" || p.rfind("/logs?", 0) == 0 || p == "/log")
            {
                static const char *const kLogsPage = ''' + page + ''';
                send_response(fd, "text/html; charset=utf-8", kLogsPage);
                ::close(fd);
                continue;
            }
            if (p.rfind("/api/pad", 0) == 0)
''')

rep('''            else if (p.rfind("/api/logs", 0) == 0 || p.rfind("/api/klog", 0) == 0)
            {
                const std::string log = read_text(psplay::dp("/data/ps_play/psplay.log"));
                send_response(fd, "application/json",
                              std::string("{\\"ok\\":true,\\"log\\":\\"") + json_escape(log) +
                                  "\\"}");
            }''', '''            else if (p.rfind("/api/logs", 0) == 0 || p.rfind("/api/klog", 0) == 0)
            {
                // v7.8: prima leggeva /data/ps_play/psplay.log, file che nessuno
                // scriveva (il log era in logs/): la WebUI mostrava sempre vuoto.
                namespace L = psplay::log;
                if (p.rfind("/api/logs/files", 0) == 0)
                    send_response(fd, "application/json", L::files_json());
                else if (p.rfind("/api/logs/file", 0) == 0)
                {
                    const std::string name = query_value(p, "name");
                    const std::string body = L::read_file(name.c_str());
                    send_response(fd, "text/plain; charset=utf-8",
                                  body.empty() ? std::string("file non trovato o nome non valido")
                                               : body);
                }
                else if (p.rfind("/api/logs/level", 0) == 0)
                {
                    const std::string v = query_value(p, "set");
                    if (!v.empty())
                        L::set_file_level(L::parse_level(v.c_str()));
                    send_response(fd, "application/json",
                                  std::string("{\\"ok\\":true,\\"level\\":\\"") +
                                      L::level_name(L::file_level()) + "\\"}");
                }
                else if (p.rfind("/api/logs/marker", 0) == 0)
                {
                    const std::string why = "web: " + query_value(p, "why");
                    const int n = L::marker(why.c_str());
                    send_response(fd, "application/json",
                                  "{\\"ok\\":true,\\"marker\\":" + std::to_string(n) + "}");
                }
                else if (p.rfind("/api/logs/clear", 0) == 0)
                {
                    L::clear_all();
                    send_response(fd, "application/json", "{\\"ok\\":true}");
                }
                else
                {
                    const std::string sv = query_value(p, "since");
                    const std::string mv = query_value(p, "max");
                    const std::string lv = query_value(p, "lvl");
                    const std::string tg = query_value(p, "tag");
                    const unsigned long long since = sv.empty() ? 0 : std::strtoull(sv.c_str(), nullptr, 10);
                    std::size_t max = mv.empty() ? 400 : std::strtoul(mv.c_str(), nullptr, 10);
                    if (max == 0 || max > 2000)
                        max = 400;
                    std::string j = L::json_since(since, max,
                                                  lv.empty() ? L::Level::trace
                                                             : L::parse_level(lv.c_str()),
                                                  tg.c_str());
                    if (sv.empty())
                    {
                        // compatibilita' con la vecchia WebUI: campo "log" con il testo
                        std::string txt;
                        std::vector<L::Entry> v;
                        L::recent(v, 300, L::Level::debug);
                        for (const L::Entry &e : v)
                        {
                            txt += L::level_char(e.level);
                            txt += std::string(" [") + e.tag + "] " + e.text + "\\n";
                        }
                        j = "{\\"log\\":\\"" + json_escape(txt) + "\\"," + j.substr(1);
                    }
                    send_response(fd, "application/json", j);
                }
            }''')
io.open(p,'w',encoding='utf-8').write(s); print('ok webpanel.cpp')
