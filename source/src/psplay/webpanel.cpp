// PS Play 3.0 - WebPanel: pannello di controllo via HTTP sulla porta 2124.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "psplay/netname.hpp"
#include <mutex>
#include "psplay/webpanel.hpp"
#include "psplay/dmr.hpp" // v8.73: DLNA renderer
#include "psplay/paths.hpp"
#include "psplay/net.hpp"
#include "psplay/pkginstall.hpp"
#include "psplay/plog.hpp"

#include <arpa/inet.h>
#include <cstdio>
#include <cctype>
#include <cstring>
#include <cstdlib>
#include <vector>
#include <dirent.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace psplay
{

namespace
{

void send_all(int fd, const char *data, std::size_t len)
{
    while (len > 0)
    {
        const ssize_t n = ::send(fd, data, len, MSG_NOSIGNAL);
        if (n <= 0)
            return;
        data += n;
        len -= static_cast<std::size_t>(n);
    }
}

void send_response(int fd, const char *content_type, const std::string &body)
{
    char header[256];
    const int n = std::snprintf(header, sizeof(header),
                                "HTTP/1.1 200 OK\r\nContent-Type: %s\r\n"
                                "Content-Length: %u\r\nConnection: close\r\n\r\n",
                                content_type, static_cast<unsigned>(body.size()));
    send_all(fd, header, static_cast<std::size_t>(n));
    send_all(fd, body.data(), body.size());
}

std::string html_escape(const std::string &s)
{
    std::string out;
    for (char c : s)
    {
        switch (c)
        {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        default: out += c; break;
        }
    }
    return out;
}

std::string list_dir_json(const char *path)
{
    std::string out = "{\"path\":\"";
    out += path;
    out += "\",\"entries\":[";
    DIR *dir = ::opendir(path);
    bool first = true;
    if (dir)
    {
        while (dirent *de = ::readdir(dir))
        {
            if (de->d_name[0] == '.')
                continue;
            std::string full = std::string(path) + "/" + de->d_name;
            struct stat st {};
            const bool is_dir = ::stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
            if (!first)
                out += ',';
            first = false;
            char item[600];
            std::snprintf(item, sizeof(item), "{\"name\":\"%s\",\"dir\":%s,\"size\":%llu}",
                          de->d_name, is_dir ? "true" : "false",
                          static_cast<unsigned long long>(is_dir ? 0 : st.st_size));
            out += item;
        }
        ::closedir(dir);
    }
    out += "]}";
    return out;
}

std::string json_escape(const std::string &v)
{
    std::string out;
    for (char c : v)
    {
        if (c == '"' || c == '\\')
        {
            out += '\\';
            out += c;
        }
        else if (c == '\n')
            out += "\\n"; // v7.8: prima gli a-capo venivano scartati
        else if (c == '\t')
            out += "\\t";
        else if (c >= 32 || c < 0) // c < 0: byte UTF-8 (char signed)
            out += c;
    }
    return out;
}

std::string read_text(const char *path)
{
    FILE *f = std::fopen(path, "rb");
    if (!f)
        return "";
    std::string out;
    char buf[8192];
    std::size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
        out.append(buf, n);
    std::fclose(f);
    return out;
}

std::vector<std::string> split_lines(const std::string &text)
{
    std::vector<std::string> lines;
    std::string cur;
    for (char c : text)
    {
        if (c == '\n')
        {
            while (!cur.empty() && (cur.back() == '\r' || cur.back() == ' '))
                cur.pop_back();
            if (!cur.empty() && cur[0] != '#')
                lines.push_back(cur);
            cur.clear();
        }
        else
            cur += c;
    }
    while (!cur.empty() && (cur.back() == '\r' || cur.back() == ' '))
        cur.pop_back();
    if (!cur.empty() && cur[0] != '#')
        lines.push_back(cur);
    return lines;
}

std::string pipe_field(const std::string &line, int index)
{
    std::size_t at = 0;
    for (int i = 0; i < index; ++i)
    {
        at = line.find('|', at);
        if (at == std::string::npos)
            return "";
        ++at;
    }
    const std::size_t end = line.find('|', at);
    return line.substr(at, end - at);
}

bool has_ext(const std::string &name, const char *const *exts)
{
    const std::size_t dot = name.rfind('.');
    if (dot == std::string::npos)
        return false;
    std::string e = name.substr(dot + 1);
    for (char &c : e)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (int i = 0; exts[i]; ++i)
        if (e == exts[i])
            return true;
    return false;
}

void find_files(const std::string &dir, int depth, const char *const *exts,
                std::string &json, int &count, int max_count)
{
    if (depth < 0 || count >= max_count)
        return;
    DIR *d = ::opendir(dir.c_str());
    if (!d)
        return;
    while (dirent *de = ::readdir(d))
    {
        if (de->d_name[0] == '.' || count >= max_count)
            continue;
        const std::string full = dir + "/" + de->d_name;
        struct stat st {};
        if (::stat(full.c_str(), &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode))
            find_files(full, depth - 1, exts, json, count, max_count);
        else if (has_ext(de->d_name, exts))
        {
            char item[1200];
            std::snprintf(item, sizeof(item),
                          "%s{\"name\":\"%s\",\"path\":\"%s\",\"size\":%llu}",
                          count ? "," : "", json_escape(de->d_name).c_str(),
                          json_escape(full).c_str(),
                          static_cast<unsigned long long>(st.st_size));
            json += item;
            ++count;
        }
    }
    ::closedir(d);
}

int count_ext(const std::string &dir, int depth, const char *const *exts)
{
    if (depth < 0)
        return 0;
    int total = 0;
    DIR *d = ::opendir(dir.c_str());
    if (!d)
        return 0;
    while (dirent *de = ::readdir(d))
    {
        if (de->d_name[0] == '.')
            continue;
        const std::string full = dir + "/" + de->d_name;
        struct stat st {};
        if (::stat(full.c_str(), &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode))
            total += count_ext(full, depth - 1, exts);
        else if (has_ext(de->d_name, exts))
            ++total;
    }
    ::closedir(d);
    return total;
}

std::string api_sysinfo()
{
    char buf[700];
    std::snprintf(buf, sizeof(buf),
                  "{\"ok\":true,\"app\":\"PS Play\",\"titleid\":\"PSPL47000\","
                  "\"version\":\"0.9\",\"platform\":\"PS5\",\"model\":\"PS5\","
                  "\"ip\":\"%s\",\"port\":2124,\"data\":\"%s\"}",
                  WebPanel::local_ip().c_str(), data_root().c_str());
    return buf;
}

void append_line(const char *path, const std::string &line)
{
    ::mkdir(psplay::dp("/data/ps_play"), 0755);
    FILE *f = std::fopen(path, "ab");
    if (!f)
        return;
    std::fprintf(f, "%s\n", line.c_str());
    std::fclose(f);
}

std::string query_value(const std::string &path, const char *key)
{
    const std::string pattern = std::string(key) + "=";
    const std::size_t at = path.find(pattern);
    if (at == std::string::npos)
        return "";
    const std::size_t begin = at + pattern.size();
    const std::size_t end = path.find('&', begin);
    std::string v = path.substr(begin, end - begin);
    // url-decode minimo (%XX e '+')
    std::string out;
    for (std::size_t i = 0; i < v.size(); ++i)
    {
        if (v[i] == '%' && i + 2 < v.size())
        {
            const int hv = static_cast<int>(std::strtol(v.substr(i + 1, 2).c_str(), nullptr, 16));
            out += static_cast<char>(hv);
            i += 2;
        }
        else if (v[i] == '+')
            out += ' ';
        else
            out += v[i];
    }
    return out;
}

bool path_allowed(const std::string &p)
{
    return p.rfind(psplay::dp("/data/ps_play"), 0) == 0 || p.rfind("/mnt/usb", 0) == 0 ||
           p.rfind("/download0", 0) == 0;
}

std::string page_index(const std::string &ip)
{
    (void)ip;
    // v7.2: WebUI mobile completa stile ELF — SPA a tab con fetch sulle API
    std::string body = R"HTML(<!doctype html><html><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1,maximum-scale=1">
<title>PS Play 3.0</title><style>
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
body{background:#07090f;color:#e8ecf4;font-family:system-ui,sans-serif;margin:0;
padding:0 0 76px;font-size:15px}
header{position:sticky;top:0;background:#0b0e17ee;backdrop-filter:blur(8px);
padding:12px 16px;border-bottom:1px solid #ffffff14;z-index:9}
h1{font-size:19px;margin:0}h1 b{color:#58d68d}
.sub{color:#67748c;font-size:11px}
main{padding:14px}
.card{background:#10151f;border:1px solid #ffffff14;border-radius:14px;
padding:14px;margin:0 0 12px}
.card h3{margin:0 0 8px;font-size:14px;color:#58d68d;letter-spacing:1px}
input,select{width:100%;background:#0b0e17;border:1px solid #ffffff22;color:#e8ecf4;
border-radius:10px;padding:11px;font-size:15px;margin:5px 0}
button{background:#4b8fe8;border:0;color:#fff;font-weight:700;border-radius:10px;
padding:11px 15px;font-size:14px;cursor:pointer;margin:4px 4px 0 0}
button:active{transform:scale(.96)}
.g{background:#27ae60}.r{background:#c0392b}.p{background:#8e44ad}.gr{background:#2c3e50}
.row{display:flex;gap:8px;flex-wrap:wrap}
.it{display:flex;align-items:center;gap:10px;padding:11px 10px;border-radius:10px;
background:#ffffff08;margin:5px 0;word-break:break-all}
.it .nm{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis}
.it small{color:#67748c}
.mini{padding:6px 10px;font-size:12px;margin:0;border-radius:8px}
nav{position:fixed;bottom:0;left:0;right:0;background:#0b0e17f5;display:flex;
border-top:1px solid #ffffff14;z-index:10}
nav button{flex:1;background:none;color:#67748c;font-size:10px;font-weight:600;
padding:9px 0 7px;margin:0;border-radius:0;line-height:1.5}
nav button.on{color:#58d68d}
nav button span{display:block;font-size:19px}
.muted{color:#67748c;font-size:12px}
.pill{display:inline-block;background:#58d68d22;color:#58d68d;border-radius:20px;
padding:3px 10px;font-size:11px;margin:2px}
.dpad{display:grid;grid-template-columns:repeat(3,64px);gap:8px;justify-content:center}
.dpad button{height:56px;font-size:20px;margin:0}
a{color:#7db4ff}
</style></head><body>
<header><h1>PS <b>PLAY</b> 3.0</h1><div class=sub id=hdr>Web Control Panel · :2124</div></header>
<main id=app></main>
<nav id=nav></nav>
<script>
const $=id=>document.getElementById(id);
const api=(u,o)=>fetch(u,o).then(r=>r.json().catch(()=>r.text()));
const esc=s=>String(s).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
const MB=b=>b>1e9?(b/1e9).toFixed(2)+' GB':b>1e6?(b/1e6).toFixed(1)+' MB':(b/1e3|0)+' KB';
const MEDIA=/\.(mp4|mkv|webm|avi|mov|mp3|flac|ogg|wav|m3u8)$/i;
const TABS=[['now','▶','Player'],['files','📁','File'],['dl','⬇','DL'],['iptv','📺','IPTV'],
['torr','🧲','Torr'],['media','🕘','Media'],['pay','💾','Payload'],['pad','🎮','Pad']];
let tab='now',cwd='/data/ps_play';
function nav(){ $('nav').innerHTML=TABS.map(t=>
`<button class="${tab==t[0]?'on':''}" onclick="go('${t[0]}')"><span>${t[1]}</span>${t[2]}</button>`).join('');}
function go(t){tab=t;nav();render();}
function render(){ ({now:rNow,files:rFiles,dl:rDl,iptv:rIptv,torr:rTorr,media:rMedia,pay:rPay,pad:rPad}[tab])(); }
function cmd(c){fetch('/cmd?c='+c);}
function play(u,n){fetch('/api/player',{method:'POST',body:'stream|'+u+'|'+n}).then(()=>toast('Inviato alla PS5'));}
function toast(t){let d=document.createElement('div');d.textContent=t;
d.style.cssText='position:fixed;bottom:84px;left:50%;transform:translateX(-50%);background:#27ae60;color:#fff;padding:10px 18px;border-radius:20px;z-index:99;font-size:14px';
document.body.appendChild(d);setTimeout(()=>d.remove(),1800);}

// ---------- PLAYER ----------
function rNow(){
$('app').innerHTML=`
<div class=card><h3>RIPRODUCI URL / STREAM</h3>
<input id=vurl placeholder="https://.../video.mp4 · .m3u8 · audio">
<button class=g onclick="play(vurl.value,vurl.value.split('/').pop())">▶ Riproduci su PS5</button>
<button class=gr onclick="cmd('play')">⏯ Pausa/Play</button>
<button class=r onclick="cmd('stop')">⏹ Stop</button></div>
<div class=card><h3>STATO CONSOLE</h3><div id=sys class=muted>caricamento...</div></div>
<div class=card><h3>RICERCA GOOGLE SULLA CONSOLE</h3>
<input id=bq placeholder="cerca sul browser della PS5...">
<button onclick="fetch('/api/browse?url=https://www.google.com/search?q='+encodeURIComponent(bq.value)).then(()=>toast('Aperto sulla PS5'))">Apri nel browser PS5</button></div>
<div class=card><h3>ULTIMI RIPRODOTTI</h3><div id=rec class=muted>...</div></div>`;
fetch('/api/sysinfo').then(r=>r.text()).then(t=>{const e=$('sys');if(e)e.textContent=t;}).catch(()=>{});
api('/api/recent').then(j=>{const e=$('rec');if(!e)return;
e.innerHTML=(j.items||[]).slice(-12).reverse().map(i=>
`<div class=it><div class=nm>${esc(i.name||i.path)}<br><small>${esc(i.type||'')}</small></div>
${MEDIA.test(i.path||'')?`<button class='mini g' onclick="play('${esc(i.path)}','${esc(i.name)}')">▶</button>`:''}</div>`).join('')||'—';});
}

// ---------- FILE ----------
function rFiles(){
api('/api/fs/op?path='+encodeURIComponent(cwd)).then(j=>{
const up=cwd.lastIndexOf('/')>0?cwd.slice(0,cwd.lastIndexOf('/')):'/data/ps_play';
$('app').innerHTML=`<div class=card><h3>LIBRERIA FILE</h3>
<div class=muted>${esc(cwd)}</div>
<div class=it onclick="cwd='${esc(up)}';rFiles()">📂 .. <small>(su)</small></div>
${(j.entries||[]).sort((a,b)=>(b.dir-a.dir)||a.name.localeCompare(b.name)).map(e=>{
const full=cwd+'/'+e.name;
return `<div class=it>${e.dir?`<div class=nm onclick="cwd='${esc(full)}';rFiles()">📂 ${esc(e.name)}</div>`:
`<div class=nm>${esc(e.name)}<br><small>${MB(e.size)}</small></div>
${MEDIA.test(e.name)?`<button class='mini g' onclick="play('${esc(full)}','${esc(e.name)}')">▶</button>`:''}
<a class='mini' style="background:#2c3e50;color:#fff;border-radius:8px;padding:6px 10px;text-decoration:none" href="/api/fs/get?path=${encodeURIComponent(full)}">⬇</a>
<button class='mini r' onclick="if(confirm('Eliminare ${esc(e.name)}?'))api('/api/fs/delete?path=${encodeURIComponent(full)}').then(rFiles)">✕</button>`}</div>`;}).join('')}
<div class=row style="margin-top:10px"><input id=nf placeholder="nuova cartella..." style="flex:1">
<button class=mini onclick="api('/api/fs/mkdir?path=${encodeURIComponent(cwd)}/'+nf.value).then(rFiles)">Crea</button></div>
<div class=row><input type=file id=uf style="flex:1">
<button class="mini g" onclick="if(uf.files[0])fetch('/api/upload?dir=${encodeURIComponent(cwd)}&name='+encodeURIComponent(uf.files[0].name),{method:'POST',body:uf.files[0]}).then(()=>{toast('OK');rFiles();})">Upload</button></div>
</div>`;});
}

// ---------- DOWNLOAD ----------
function rDl(){
$('app').innerHTML=`<div class=card><h3>NUOVO DOWNLOAD</h3>
<input id=du placeholder="https://... (pkg, video, zip, torrent...)">
<button class=g onclick="fetch('/api/add?url='+encodeURIComponent(du.value)).then(()=>{toast('In coda');rDl();})">Scarica</button>
<button class=p onclick="fetch('/magnet?url='+encodeURIComponent(du.value)).then(()=>toast('Magnet aggiunto'))">Magnet</button></div>
<div class=card><h3>CODA / STATO</h3><div id=dq class=muted>...</div>
<button class=gr onclick="rDl()">↻ Aggiorna</button></div>`;
api('/api/downloads').then(j=>{const e=$('dq');if(!e)return;
const it=j.items||j.downloads||[];
e.innerHTML=it.length?it.map(d=>`<div class=it><div class=nm>${esc(d.name||d.url||d)}<br>
<small>${d.progress!=null?d.progress+'%':''} ${esc(d.status||'')}</small></div></div>`).join(''):
'Coda vuota. I download aggiunti partono sulla console (pagina Downloads).';});
}

// ---------- IPTV ----------
function rIptv(){
$('app').innerHTML=`<div class=card><h3>AGGIUNGI LISTA M3U / XTREAM</h3>
<input id=iu placeholder="https://.../lista.m3u o player_api.php?...">
<button class=g onclick="fetch('/api/iptv?url='+encodeURIComponent(iu.value)).then(()=>{toast('Aggiunta — apri IPTV sulla console');rIptv();})">Aggiungi</button></div>
<div class=card><h3>LISTE SALVATE</h3><div id=il class=muted>...</div></div>
<div class=card><h3>CANALE DIRETTO</h3>
<input id=ic placeholder="URL stream canale (http://...:8080/...)">
<button class=g onclick="fetch('/api/iptv_play?url='+encodeURIComponent(ic.value)).then(()=>toast('Sulla PS5'))">▶ Guarda</button></div>`;
api('/api/iptv_playlists').then(j=>{const e=$('il');if(!e)return;
e.innerHTML=(j.items||[]).map(i=>`<div class=it><div class=nm>${esc(i.name||i.url)}</div></div>`).join('')||'Nessuna lista.';});
}

// ---------- TORRENT ----------
function rTorr(){
$('app').innerHTML=`<div class=card><h3>CERCA TORRENT</h3>
<input id=tq placeholder="titolo...">
<button class=r onclick="api('/api/torrent/search?q='+encodeURIComponent(tq.value)).then(j=>toast((j.found||0)+' risultati sulla console'))">Cerca (risultati sulla PS5)</button></div>
<div class=card><h3>MAGNET / .TORRENT URL</h3>
<input id=tm placeholder="magnet:?xt=urn:btih:...">
<button class=p onclick="fetch('/magnet?url='+encodeURIComponent(tm.value)).then(()=>toast('Aggiunto'))">Aggiungi alla coda</button>
<div class=muted>Il motore torrent gira sulla console: stato e streaming nella pagina Torrent dell'app.</div></div>`;
}

// ---------- MEDIA ----------
function rMedia(){
$('app').innerHTML=`<div class=card><h3>GALLERIA — ALBUM</h3><div id=ga class=muted>...</div></div>
<div class=card><h3>ROM EMULATORI</h3><div id=ro class=muted>...</div></div>
<div class=card><h3>CATALOGHI SHOP</h3><div id=sh class=muted>...</div></div>`;
api('/api/gallery/albums').then(j=>{const e=$('ga');if(!e)return;
e.innerHTML=(j.items||j.albums||[]).map(a=>`<span class=pill>${esc(a.name||a)}</span>`).join('')||'—';}).catch(()=>{});
api('/api/roms').then(j=>{const e=$('ro');if(!e)return;
e.innerHTML=(j.systems||[]).filter(x=>x.roms>0).map(x=>`<span class=pill>${x.system}: ${x.roms}</span>`).join('')||'Nessuna rom trovata in roms/<sistema>';});
api('/api/catalogs').then(j=>{const e=$('sh');if(!e)return;
e.innerHTML=(j.items||[]).map(c=>`<span class=pill>${esc(c.name||c)}</span>`).join('')||'—';}).catch(()=>{});
}

// ---------- PAYLOAD ----------
function rPay(){
api('/api/payload_store').then(j=>{
$('app').innerHTML=`<div class=card><h3>PAYLOAD SU DISCO (.bin/.elf)</h3>
<div class=muted>Invio: pagina Payloads sulla console (elfldr :9021). Upload da qui:</div>
<div class=row><input type=file id=pf style="flex:1">
<button class="mini g" onclick="if(pf.files[0])fetch('/api/upload?dir=/data/ps_play/payloads&name='+encodeURIComponent(pf.files[0].name),{method:'POST',body:pf.files[0]}).then(()=>{toast('OK');rPay();})">Upload in payloads/</button></div>
${(j.items||[]).map(i=>`<div class=it><div class=nm>${esc(i.name||i.path||i)}<br><small>${esc(i.path||'')}</small></div></div>`).join('')||'<div class=muted>Nessun payload su disco.</div>'}
</div>`;});
}

// ---------- REMOTE ----------
function rPad(){
const B={L3:2,R3:4,OPT:8,UP:16,RIGHT:32,DOWN:64,LEFT:128,L2:256,R2:512,L1:1024,R1:2048,TRI:4096,CIR:8192,CRO:16384,SQ:32768,TOUCH:65536};
$('app').innerHTML=`<div class=card><h3>TELECOMANDO</h3>
<div class=dpad><span></span><button class=gr onclick="p(${B.UP})">▲</button><span></span>
<button class=gr onclick="p(${B.LEFT})">◀</button><button class=gr onclick="p(${B.TOUCH})">◉</button>
<button class=gr onclick="p(${B.RIGHT})">▶</button>
<span></span><button class=gr onclick="p(${B.DOWN})">▼</button><span></span></div>
<div class=row style="justify-content:center;margin-top:12px">
<button class=p onclick="p(${B.SQ})">□</button><button class=p onclick="p(${B.TRI})">△</button>
<button class=r onclick="p(${B.CIR})">◯</button><button class=g onclick="p(${B.CRO})">✕</button></div>
<div class=row style="justify-content:center">
<button class=gr onclick="p(${B.L1})">L1</button><button class=gr onclick="p(${B.OPT})">OPTIONS</button>
<button class=gr onclick="p(${B.R1})">R1</button></div>
<div class=row style="justify-content:center">
<button class=gr onclick="p(${B.L2})">L2</button><button class=gr onclick="p(${B.R2})">R2</button></div></div>
<div class=card><h3>COMANDI PLAYER</h3>
<button class=gr onclick="cmd('play')">⏯</button><button class=r onclick="cmd('stop')">⏹</button></div>`;
window.p=b=>fetch('/api/pad?bits='+b);
}
nav();render();
</script></body></html>)HTML";
    return body;
}

void *thread_main(void *arg)
{
    static_cast<WebPanel *>(arg)->serve();
    return nullptr;
}

static std::mutex g_ssdp_ip_mx; // v8.33
static std::string g_ssdp_ip;
void *ssdp_thread_main(void *arg)
{
    psplay::log::thread_enter("ssdp"); // v8.33: a name in crash reports (was "?")
    static_cast<WebPanel *>(arg)->ssdp_responder();
    return nullptr;
}

// v6.2: MediaRenderer minimale — descrizione dispositivo per i cast
static std::string dlna_device_xml(const std::string &ip)
{
    return "<?xml version=\"1.0\"?>\n"
           "<root xmlns=\"urn:schemas-upnp-org:device-1-0\">"
           "<specVersion><major>1</major><minor>0</minor></specVersion>"
           "<device>"
           "<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>"
           "<friendlyName>" + psplay::net_name() + "</friendlyName>"
           "<manufacturer>PS Play</manufacturer><modelName>PS Play 3.0</modelName>"
           "<UDN>uuid:7073696c-6c70-7073-6c61-79706c617930</UDN>"
           "<serviceList>"
           "<service><serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>"
           "<serviceId>urn:upnp-org:serviceId:AVTransport</serviceId>"
           "<controlURL>/dlna/control</controlURL><eventSubURL></eventSubURL>"
           "<SCPDURL>/dlna/avtransport.xml</SCPDURL></service>"
           "<service><serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType>"
           "<serviceId>urn:upnp-org:serviceId:RenderingControl</serviceId>"
           "<controlURL>/dlna/control</controlURL><eventSubURL></eventSubURL>"
           "<SCPDURL>/dlna/avtransport.xml</SCPDURL></service>"
           "</serviceList></device></root>";
}

static const char *kScpdXml =
    "<?xml version=\"1.0\"?>\n"
    "<scpd xmlns=\"urn:schemas-upnp-org:service-1-0\">"
    "<specVersion><major>1</major><minor>0</minor></specVersion>"
    "<actionList><action><name>SetAVTransportURI</name><argumentList>"
    "<argument><name>InstanceID</name><direction>in</direction></argument>"
    "<argument><name>CurrentURI</name><direction>in</direction></argument>"
    "<argument><name>CurrentURIMetaData</name><direction>in</direction></argument>"
    "</argumentList></action><action><name>Play</name></action></actionList>"
    "</scpd>";



} // namespace

std::string WebPanel::local_ip()
{
    ifaddrs *list = nullptr;
    if (::getifaddrs(&list) != 0)
        return "";
    std::string result;
    for (ifaddrs *ifa = list; ifa; ifa = ifa->ifa_next)
    {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET)
            continue;
        char buf[INET_ADDRSTRLEN];
        auto *sin = reinterpret_cast<sockaddr_in *>(ifa->ifa_addr);
        if (::inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf)) &&
            std::strncmp(buf, "127.", 4) != 0)
        {
            result = buf;
            break;
        }
    }
    ::freeifaddrs(list);
    return result;
}

std::string WebPanel::url() const
{
    const std::string ip = local_ip();
    { // v8.33: shared with the SSDP responder
        std::lock_guard<std::mutex> lk(g_ssdp_ip_mx);
        g_ssdp_ip = ip;
    }
    if (ip.empty())
        return "";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "http://%s:%d", ip.c_str(), kPort);
    return buf;
}

// v7.15: sulla porta 2124 gira il WebUI completo dell'ELF PS Play 3.0 (pp_webui.c)
extern "C" int pp_webui_start(int port);
bool WebPanel::start()
{
    if (running_)
        return true;
    if (pp_webui_start(kPort) != 0)
        return false;
    running_ = true;
    // risponditore SSDP per il cast (stessa rete, porta 1900 UDP), come prima
    pthread_t t2;
    if (::pthread_create(&t2, nullptr, &ssdp_thread_main, this) == 0)
        ::pthread_detach(t2);
    return true;
}

bool WebPanel::start_legacy()
{
    if (running_)
        return true;
    listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd_ < 0)
        return false;
    int one = 1;
    ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(kPort);
    if (::bind(listen_fd_, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 ||
        ::listen(listen_fd_, 8) != 0)
    {
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }
    running_ = true;
    pthread_t tid;
    {
        // v6.2: risponditore SSDP per il cast (stessa rete, porta 1900 UDP)
        pthread_t t2;
        if (::pthread_create(&t2, nullptr, &ssdp_thread_main, this) == 0)
            ::pthread_detach(t2);
    }
    if (::pthread_create(&tid, nullptr, &thread_main, this) != 0)
    {
        running_ = false;
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }
    thread_ = reinterpret_cast<void *>(tid);
    return true;
}

void WebPanel::stop()
{
    if (!running_)
        return;
    running_ = false;
    if (listen_fd_ >= 0)
        ::close(listen_fd_);
    listen_fd_ = -1;
    if (thread_)
        ::pthread_join(reinterpret_cast<pthread_t>(thread_), nullptr);
    thread_ = nullptr;
}

WebPanel::~WebPanel()
{
    stop();
}

void WebPanel::ssdp_responder()
{
    // v8.73: the complete renderer's SSDP (answers every search for us, announces itself every 30 s)
    static std::atomic<bool> run{true};
    psplay::dmr::ssdp_loop(run, []() -> std::string {
        std::lock_guard<std::mutex> lk(g_ssdp_ip_mx);
        return g_ssdp_ip;
    });
}

void WebPanel::serve()
{
    psplay::log::thread_enter("webpanel"); // v7.8: nome thread nei log/crash
    PPL_I("webpanel", "in ascolto su :%d", kPort);
    while (running_)
    {
        sockaddr_in peer {};
        socklen_t len = sizeof(peer);
        const int fd = ::accept(listen_fd_, reinterpret_cast<sockaddr *>(&peer), &len);
        if (fd < 0)
        {
            if (running_)
                ::usleep(50000);
            continue;
        }
        ++requests_;
        timeval tv {};
        tv.tv_sec = 4;
        ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

        char req[2048];
        const ssize_t n = ::recv(fd, req, sizeof(req) - 1, 0);
        if (n > 0)
        {
            req[n] = 0;
            char method[8] = {0}, path[1600] = {0};
            std::sscanf(req, "%7s %1599s", method, path);
            const std::string p = path;
            const bool is_post = std::strncmp(method, "POST", 4) == 0;
            (void)is_post;
            // ---- v6.6: telecomando completo (/remote + /api/pad) ----
            if (p.rfind("/remote", 0) == 0)
            {
                static const char *kRemote =
                    "<!doctype html><meta charset=utf-8>"
                    "<meta name=viewport content=width=device-width,initial-scale=1>"
                    "<title>PS Play Remote</title><style>"
                    "body{background:#07090f;color:#e8ecf4;font-family:system-ui;"
                    "text-align:center;padding:20px;user-select:none}"
                    "h2{color:#58d68d;letter-spacing:3px;font-size:15px}"
                    ".row{display:flex;justify-content:center;gap:14px;margin:14px 0}"
                    ".b{width:72px;height:72px;border-radius:50%;border:0;font-size:26px;"
                    "font-weight:700;color:#0b0d16;cursor:pointer}"
                    ".b:active{transform:scale(.92)}"
                    ".n{background:#4b8fe8}.x{background:#27ae60}.o{background:#c0392b}"
                    ".t{background:#9b59b6}.s{background:#e91e63}.m{background:#7f8c8d}"
                    ".dp{width:64px;height:64px;border-radius:12px;background:#2c3e50;color:#fff}"
                    ".wide{width:110px;border-radius:12px;height:48px;font-size:15px}"
                    "</style>"
                    "<h2>PS PLAY REMOTE</h2>"
                    "<div class=row><button class='b dp' onclick=\"p(16)\">&#9650;</button></div>"
                    "<div class=row><button class='b dp' onclick=\"p(128)\">&#9664;</button>"
                    "<button class='b m' onclick=\"p(65536)\">TOUCH</button>"
                    "<button class='b dp' onclick=\"p(32)\">&#9654;</button></div>"
                    "<div class=row><button class='b dp' onclick=\"p(64)\">&#9660;</button></div>"
                    "<div class=row>"
                    "<button class='b s' onclick=\"p(32768)\">&#9634;</button>"
                    "<button class='b t' onclick=\"p(4096)\">&#9651;</button>"
                    "<button class='b o' onclick=\"p(8192)\">&#9711;</button>"
                    "<button class='b x' onclick=\"p(16384)\">&#10005;</button></div>"
                    "<div class=row>"
                    "<button class='b m wide' onclick=\"p(1024)\">L1</button>"
                    "<button class='b m wide' onclick=\"p(8)\">OPTIONS</button>"
                    "<button class='b m wide' onclick=\"p(2048)\">R1</button></div>"
                    "<div class=row>"
                    "<button class='b m wide' onclick=\"p(256)\">L2</button>"
                    "<button class='b m wide' onclick=\"p(512)\">R2</button></div>"
                    "<div class=row>"
                    "<button class='b m wide' onclick=\"p(2)\">L3</button>"
                    "<button class='b m wide' onclick=\"p(4)\">R3</button></div>"
                    "<p id=st style=color:#67748c;font-size:13px></p>"
                    "<script>function p(b){fetch('/api/pad?bits='+b).then(()=>{"
                    "document.getElementById('st').textContent='OK '+b;})}</script>";
                send_response(fd, "text/html; charset=utf-8", kRemote);
                ::close(fd);
                continue;
            }
            // ---- v7.8: viewer log live (http://<ip>:2124/logs) ----
            if (p == "/logs" || p.rfind("/logs?", 0) == 0 || p == "/log")
            {
                static const char *const kLogsPage = R"HTML(<!doctype html><html><head><meta charset=utf-8>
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
</script></body></html>)HTML";
                send_response(fd, "text/html; charset=utf-8", kLogsPage);
                ::close(fd);
                continue;
            }
            if (p.rfind("/api/pad", 0) == 0)
            {
                append_line(psplay::dp("/data/ps_play/pad_cmd.txt"),
                            query_value(p, "bits"));
                send_response(fd, "application/json", "{\"ok\":true}");
                ::close(fd);
                continue;
            }
            // ---- v6.2: DMR DLNA (cast verso la PS5) ----
            if (p.rfind("/dlna/device.xml", 0) == 0)
            {
                send_response(fd, "text/xml; charset=utf-8",
                              dlna_device_xml(local_ip()));
                ::close(fd);
                continue;
            }
            if (p.rfind("/dlna/avtransport.xml", 0) == 0)
            {
                send_response(fd, "text/xml; charset=utf-8", kScpdXml);
                ::close(fd);
                continue;
            }
            if (p.rfind("/dlna/control", 0) == 0 && is_post)
            {
                std::string body(req, static_cast<std::size_t>(n));
                char more[8192];
                while (body.size() < 32768)
                {
                    const ssize_t m = ::recv(fd, more, sizeof(more), 0);
                    if (m <= 0)
                        break;
                    body.append(more, static_cast<std::size_t>(m));
                }
                const std::size_t u0 = body.find("<CurrentURI>");
                const std::size_t u1 = body.find("</CurrentURI>");
                if (u0 != std::string::npos && u1 > u0 + 12)
                {
                    const std::string url = body.substr(u0 + 12, u1 - u0 - 12);
                    append_line(psplay::dp("/data/ps_play/player_cmd.txt"),
                                "stream|" + url + "|Cast DLNA");
                }
                send_response(fd, "text/xml; charset=utf-8",
                              "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/"
                              "envelope/\"><s:Body/></s:Envelope>");
                ::close(fd);
                continue;
            }
            // ------- API compatibili con l'ELF originale di PS Play -------
            if (p.rfind("/api/sysinfo", 0) == 0 || p.rfind("/api/sys", 0) == 0)
                send_response(fd, "application/json", api_sysinfo());
            else if (p.rfind("/api/fs/op", 0) == 0)
            {
                std::string dir = psplay::dp(query_value(p, "path"));
                if (dir.empty() || dir[0] != '/')
                    dir = psplay::data_root();
                send_response(fd, "application/json", list_dir_json(dir.c_str()));
            }
            else if (p.rfind("/api/fs/get", 0) == 0 || p.rfind("/api/fs/", 0) == 0)
            {
                const std::string target = psplay::dp(query_value(p, "path"));
                FILE *in = (!target.empty() && target[0] == '/')
                               ? std::fopen(target.c_str(), "rb")
                               : nullptr;
                if (!in)
                    send_response(fd, "application/json", "{\"ok\":false,\"err\":\"not found\"}");
                else
                {
                    std::fseek(in, 0, SEEK_END);
                    const long sz = std::ftell(in);
                    std::fseek(in, 0, SEEK_SET);
                    char header[192];
                    const int hn = std::snprintf(
                        header, sizeof(header),
                        "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\n"
                        "Content-Length: %ld\r\nConnection: close\r\n\r\n", sz);
                    send_all(fd, header, static_cast<std::size_t>(hn));
                    char chunk[16384];
                    std::size_t rn;
                    while ((rn = std::fread(chunk, 1, sizeof(chunk), in)) > 0)
                        send_all(fd, chunk, rn);
                    std::fclose(in);
                }
            }
            else if (p.rfind("/api/fs/delete", 0) == 0)
            {
                const std::string t = psplay::dp(query_value(p, "path"));
                const bool ok = path_allowed(t) && ::remove(t.c_str()) == 0;
                send_response(fd, "application/json",
                              ok ? "{\"ok\":true}" : "{\"ok\":false,\"err\":\"delete\"}");
            }
            else if (p.rfind("/api/fs/mkdir", 0) == 0)
            {
                const std::string t = psplay::dp(query_value(p, "path"));
                const bool ok = path_allowed(t) && ::mkdir(t.c_str(), 0755) == 0;
                send_response(fd, "application/json",
                              ok ? "{\"ok\":true}" : "{\"ok\":false,\"err\":\"mkdir\"}");
            }
            else if (p.rfind("/api/downloads", 0) == 0 || p.rfind("/api/queue", 0) == 0)
            {
                std::string j = read_text(psplay::dp("/data/ps_play/downloads_state.json"));
                if (j.empty())
                    j = "{\"ok\":true,\"items\":[]}";
                send_response(fd, "application/json", j);
            }
            else if (p.rfind("/cmd", 0) == 0)
            {
                const std::string c = query_value(p, "c");
                if (c == "download_url")
                {
                    append_line(psplay::dp("/data/ps_play/download_queue.txt"), query_value(p, "url"));
                    send_response(fd, "application/json", "{\"ok\":true}");
                }
                else if (c == "pause" || c == "stop" || c == "play")
                {
                    append_line(psplay::dp("/data/ps_play/player_cmd.txt"), c);
                    send_response(fd, "application/json", "{\"ok\":true}");
                }
                else
                    send_response(fd, "application/json",
                                  std::string("{\"ok\":") + (c == "home" ? "true" : "false") +
                                      ",\"cmd\":\"" + json_escape(c) + "\"}");
            }
            else if (p.rfind("/magnet", 0) == 0)
            {
                append_line(psplay::dp("/data/ps_play/torrent_links.txt"), query_value(p, "url"));
                send_response(fd, "application/json", "{\"ok\":true}");
            }
            else if (p.rfind("/api/torrent/search", 0) == 0)
            {
                // Ricerca reale via API HTTPS (apibay), risultati in torrent_results.txt
                std::string q = query_value(p, "q");
                std::string enc;
                for (char c : q)
                    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')
                        enc += c;
                    else
                    {
                        char hex[4];
                        std::snprintf(hex, sizeof(hex), "%%%02X",
                                      static_cast<unsigned char>(c));
                        enc += hex;
                    }
                std::string body;
                int found = 0;
                std::string out;
                if (!enc.empty() &&
                    http_get("https://apibay.org/q.php?q=" + enc, body, 2 << 20) == 200)
                {
                    // oggetti: "name":"...","info_hash":"...","size":"...","seeders":"..."
                    std::size_t at = 0;
                    while (found < 40)
                    {
                        auto field = [&](const char *key) -> std::string {
                            const std::string pat = std::string("\"") + key + "\":\"";
                            const std::size_t a = body.find(pat, at);
                            if (a == std::string::npos)
                                return "";
                            const std::size_t b = body.find('"', a + pat.size());
                            return body.substr(a + pat.size(), b - a - pat.size());
                        };
                        const std::size_t obj = body.find("\"info_hash\"", at);
                        if (obj == std::string::npos)
                            break;
                        const std::string hash = field("info_hash");
                        const std::string name = field("name");
                        const std::string size = field("size");
                        const std::string seed = field("seeders");
                        at = obj + 12;
                        if (hash.empty() || name.empty() || hash == "0")
                            continue;
                        out += name + "|" + size + "|" + seed + "|" + hash + "\n";
                        ++found;
                    }
                }
                if (found > 0)
                {
                    FILE *f = std::fopen(psplay::dp("/data/ps_play/torrent_results.txt"),
                                         "wb");
                    if (f)
                    {
                        std::fwrite(out.data(), 1, out.size(), f);
                        std::fclose(f);
                    }
                }
                char msg[160];
                std::snprintf(msg, sizeof(msg),
                              "{\"ok\":%s,\"found\":%d}", found > 0 ? "true" : "false",
                              found);
                send_response(fd, "application/json", msg);
            }
            else if (p.rfind("/api/torrent", 0) == 0)
            {
                if (p.find("/list") != std::string::npos)
                    send_response(fd, "application/json",
                                  "{\"ok\":true,\"items\":[],"
                                  "\"err\":\"motore libtorrent in integrazione\"}");
                else
                    send_response(fd, "application/json",
                                  "{\"ok\":false,\"err\":\"motore libtorrent in integrazione\"}");
            }
            else if (p.rfind("/api/recent", 0) == 0)
            {
                std::string j = "{\"ok\":true,\"items\":[";
                int n2 = 0;
                for (const std::string &l : split_lines(read_text(psplay::dp("/data/ps_play/history.txt"))))
                {
                    char item[1400];
                    std::snprintf(item, sizeof(item),
                                  "%s{\"type\":\"%s\",\"name\":\"%s\",\"path\":\"%s\"}",
                                  n2 ? "," : "", json_escape(pipe_field(l, 0)).c_str(),
                                  json_escape(pipe_field(l, 1)).c_str(),
                                  json_escape(pipe_field(l, 2)).c_str());
                    j += item;
                    ++n2;
                }
                j += "]}";
                send_response(fd, "application/json", j);
            }
            else if (p.rfind("/api/browse", 0) == 0)
            {
                const std::string url = query_value(p, "url");
                if (!url.empty())
                {
                    append_line(psplay::dp("/data/ps_play/browser_history.txt"), url);
                    send_response(fd, "text/plain", "aggiunto");
                }
                else
                    send_response(fd, "text/plain", "url mancante");
            }
            else if (p.rfind("/api/iptv_", 0) == 0)
            {
                if (p.find("playlists") != std::string::npos)
                {
                    static const char *const exts[] = {"m3u", "m3u8", nullptr};
                    std::string j = "{\"ok\":true,\"items\":[";
                    int n2 = 0;
                    find_files(psplay::dp("/data/ps_play"), 2, exts, j, n2, 200);
                    j += "]}";
                    send_response(fd, "application/json", j);
                }
                else if (p.find("reload") != std::string::npos ||
                         p.find("config") != std::string::npos)
                {
                    const std::string u = query_value(p, "url");
                    if (!u.empty())
                        append_line(psplay::dp("/data/ps_play/iptv_links.txt"), u);
                    send_response(fd, "application/json", "{\"ok\":true}");
                }
                else if (p.find("play") != std::string::npos)
                {
                    append_line(psplay::dp("/data/ps_play/player_cmd.txt"),
                                "iptv|" + query_value(p, "url"));
                    send_response(fd, "application/json", "{\"ok\":true}");
                }
                else
                {
                    std::string j = "{\"ok\":true,\"items\":[";
                    int n2 = 0;
                    for (const std::string &l :
                         split_lines(read_text(psplay::dp("/data/ps_play/iptv_links.txt"))))
                    {
                        char item[1100];
                        std::snprintf(item, sizeof(item), "%s{\"name\":\"%s\",\"url\":\"%s\"}",
                                      n2 ? "," : "", json_escape(l).c_str(),
                                      json_escape(l).c_str());
                        j += item;
                        ++n2;
                    }
                    j += "]}";
                    send_response(fd, "application/json", j);
                }
            }
            else if (p.rfind("/api/gallery/albums", 0) == 0)
            {
                static const char *const exts[] = {"jpg", "jpeg", "png", "webp", nullptr};
                static const char *const roots[] = {psplay::dp("/data/ps_play"), "/mnt/usb0", "/mnt/usb1",
                                                    "/mnt/usb2", "/mnt/usb3",
                                                    "/user/av_contents", nullptr};
                std::string j = "{\"ok\":true,\"albums\":[";
                int n2 = 0;
                for (int r = 0; roots[r]; ++r)
                {
                    DIR *d = ::opendir(roots[r]);
                    if (!d)
                        continue;
                    while (dirent *de = ::readdir(d))
                    {
                        if (de->d_name[0] == '.')
                            continue;
                        const std::string sub = std::string(roots[r]) + "/" + de->d_name;
                        struct stat st {};
                        if (::stat(sub.c_str(), &st) != 0 || !S_ISDIR(st.st_mode))
                            continue;
                        const int cnt = count_ext(sub, 1, exts);
                        if (cnt == 0)
                            continue;
                        char item[900];
                        std::snprintf(item, sizeof(item),
                                      "%s{\"name\":\"%s\",\"path\":\"%s\",\"count\":%d}",
                                      n2 ? "," : "", json_escape(de->d_name).c_str(),
                                      json_escape(sub).c_str(), cnt);
                        j += item;
                        ++n2;
                    }
                    ::closedir(d);
                }
                j += "]}";
                send_response(fd, "application/json", j);
            }
            else if (p.rfind("/api/catalogs", 0) == 0 || p.rfind("/api/catalog", 0) == 0)
            {
                std::string j = "{\"ok\":true,\"items\":[";
                int n2 = 0;
                for (const std::string &l :
                     split_lines(read_text(psplay::dp("/data/ps_play/catalogs.txt"))))
                {
                    char item[1200];
                    std::snprintf(item, sizeof(item),
                                  "%s{\"section\":\"%s\",\"name\":\"%s\",\"url\":\"%s\"}",
                                  n2 ? "," : "", json_escape(pipe_field(l, 0)).c_str(),
                                  json_escape(pipe_field(l, 1)).c_str(),
                                  json_escape(pipe_field(l, 2)).c_str());
                    j += item;
                    ++n2;
                }
                j += "]}";
                send_response(fd, "application/json", j);
            }
            else if (p.rfind("/api/stremio_addons", 0) == 0 ||
                     p.rfind("/api/addons", 0) == 0)
            {
                std::string j = "{\"ok\":true,\"items\":[";
                int n2 = 0;
                for (const std::string &l :
                     split_lines(read_text(psplay::dp("/data/ps_play/stremio.cfg"))))
                {
                    char item[900];
                    std::snprintf(item, sizeof(item), "%s{\"url\":\"%s\"}", n2 ? "," : "",
                                  json_escape(l).c_str());
                    j += item;
                    ++n2;
                }
                j += "]}";
                send_response(fd, "application/json", j);
            }
            else if (p.rfind("/api/shop", 0) == 0)
            {
                const std::string nx = read_text(psplay::dp("/data/ps_play/nexgen.url"));
                send_response(fd, "application/json",
                              std::string("{\"ok\":true,\"nexgen\":\"") +
                                  json_escape(nx) + "\"}");
            }
            else if (p.rfind("/api/payload_store", 0) == 0 ||
                     p.rfind("/api/payloads", 0) == 0)
            {
                static const char *const exts[] = {"bin", "elf", nullptr};
                std::string j = "{\"ok\":true,\"items\":[";
                int n2 = 0;
                find_files(psplay::dp("/data/ps_play"), 3, exts, j, n2, 300);
                find_files("/mnt/usb0", 3, exts, j, n2, 300);
                find_files("/mnt/usb1", 3, exts, j, n2, 300);
                j += "]}";
                send_response(fd, "application/json", j);
            }
            else if (p.rfind("/api/roms", 0) == 0 || p.rfind("/api/emu", 0) == 0)
            {
                static const char *const sys[] = {"ps1", "ps2", "psp", "nes", "snes",
                                                  "megadrive", "gba", "n64", "dreamcast",
                                                  nullptr};
                static const char *const exts[] = {"rom", "iso", "bin", "cue", "chd", "nes",
                                                   "smc", "sfc", "md",  "gba", "z64", "gdi",
                                                   "pbp", nullptr};
                static const char *const bases[] = {"/mnt/usb0", "/mnt/usb1",
                                                    psplay::dp("/data/ps_play"), nullptr};
                std::string j = "{\"ok\":true,\"systems\":[";
                for (int i = 0; sys[i]; ++i)
                {
                    int cnt = 0;
                    std::string dir;
                    for (int b = 0; bases[b]; ++b)
                    {
                        const std::string d = std::string(bases[b]) + "/roms/" + sys[i];
                        const int c = count_ext(d, 1, exts);
                        if (c > 0 && dir.empty())
                            dir = d;
                        cnt += c;
                    }
                    char item[300];
                    std::snprintf(item, sizeof(item),
                                  "%s{\"system\":\"%s\",\"dir\":\"%s\",\"roms\":%d}",
                                  i ? "," : "", sys[i], json_escape(dir).c_str(), cnt);
                    j += item;
                }
                j += "]}";
                send_response(fd, "application/json", j);
            }
            else if (p.rfind("/api/pkg/", 0) == 0)
            {
                if (p.find("installed") != std::string::npos)
                {
                    std::string j = "{\"ok\":true,\"items\":[";
                    int n2 = 0;
                    DIR *d = ::opendir("/user/app");
                    if (d)
                    {
                        while (dirent *de = ::readdir(d))
                        {
                            if (de->d_name[0] != 'P')
                                continue;
                            const std::string pj = std::string("/user/app/") + de->d_name +
                                                   "/sce_sys/param.json";
                            const std::string raw = read_text(pj.c_str());
                            std::string title;
                            const std::size_t ta = raw.find("\"title\"");
                            if (ta != std::string::npos)
                            {
                                const std::size_t q1 = raw.find('"', ta + 7);
                                const std::size_t q2 = raw.find('"', q1 + 1);
                                const std::size_t q3 = raw.find('"', q2 + 1);
                                const std::size_t q4 = raw.find('"', q3 + 1);
                                if (q4 != std::string::npos)
                                    title = raw.substr(q3 + 1, q4 - q3 - 1);
                            }
                            char item[700];
                            std::snprintf(item, sizeof(item),
                                          "%s{\"titleId\":\"%s\",\"title\":\"%s\"}",
                                          n2 ? "," : "", de->d_name,
                                          json_escape(title).c_str());
                            j += item;
                            ++n2;
                        }
                        ::closedir(d);
                    }
                    j += "]}";
                    send_response(fd, "application/json", j);
                }
                else if (p.find("install") != std::string::npos)
                {
                    const std::string t = psplay::dp(query_value(p, "path"));
                    char msg[256];
                    if (!t.empty() && psplay::pkg_install_start(t) == 0)
                        std::snprintf(msg, sizeof(msg), "{\"ok\":true}");
                    else
                        std::snprintf(msg, sizeof(msg),
                                      "{\"ok\":false,\"installing\":%d,\"progress\":%d,"
                                      "\"status\":\"%s\"}",
                                      psplay::g_pkg_installing,
                                      psplay::g_pkg_install_progress,
                                      psplay::g_pkg_install_status);
                    send_response(fd, "application/json", msg);
                }
                else
                {
                    static const char *const exts[] = {"pkg", nullptr};
                    std::string j = "{\"ok\":true,\"items\":[";
                    int n2 = 0;
                    find_files(psplay::dp("/data/ps_play"), 3, exts, j, n2, 300);
                    find_files("/mnt/usb0", 3, exts, j, n2, 300);
                    find_files("/mnt/usb1", 3, exts, j, n2, 300);
                    find_files("/download0", 2, exts, j, n2, 300);
                    j += "]}";
                    send_response(fd, "application/json", j);
                }
            }
            else if (p.rfind("/api/config", 0) == 0)
            {
                const std::string key = query_value(p, "key");
                if (!key.empty())
                    append_line(psplay::dp("/data/ps_play/config.txt"),
                                key + "=" + query_value(p, "value"));
                std::string j = "{\"ok\":true,\"config\":{";
                int n2 = 0;
                for (const std::string &l : split_lines(read_text(psplay::dp("/data/ps_play/config.txt"))))
                {
                    const std::size_t eq = l.find('=');
                    if (eq == std::string::npos)
                        continue;
                    char item[600];
                    std::snprintf(item, sizeof(item), "%s\"%s\":\"%s\"", n2 ? "," : "",
                                  json_escape(l.substr(0, eq)).c_str(),
                                  json_escape(l.substr(eq + 1)).c_str());
                    j += item;
                    ++n2;
                }
                j += "}}";
                send_response(fd, "application/json", j);
            }
            else if (p.rfind("/api/logs", 0) == 0 || p.rfind("/api/klog", 0) == 0)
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
                                  body.empty() ? std::string("file not found or invalid name")
                                               : body);
                }
                else if (p.rfind("/api/logs/level", 0) == 0)
                {
                    const std::string v = query_value(p, "set");
                    if (!v.empty())
                        L::set_file_level(L::parse_level(v.c_str()));
                    send_response(fd, "application/json",
                                  std::string("{\"ok\":true,\"level\":\"") +
                                      L::level_name(L::file_level()) + "\"}");
                }
                else if (p.rfind("/api/logs/marker", 0) == 0)
                {
                    const std::string why = "web: " + query_value(p, "why");
                    const int n = L::marker(why.c_str());
                    send_response(fd, "application/json",
                                  "{\"ok\":true,\"marker\":" + std::to_string(n) + "}");
                }
                else if (p.rfind("/api/logs/clear", 0) == 0)
                {
                    L::clear_all();
                    send_response(fd, "application/json", "{\"ok\":true}");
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
                            txt += std::string(" [") + e.tag + "] " + e.text + "\n";
                        }
                        j = "{\"log\":\"" + json_escape(txt) + "\"," + j.substr(1);
                    }
                    send_response(fd, "application/json", j);
                }
            }
            else if (p.rfind("/api/dlna_scan", 0) == 0)
                send_response(fd, "application/json",
                              "{\"ok\":false,\"err\":\"use the DLNA page in the app\"}");
            else if (p.rfind("/api/svc/login", 0) == 0)
            {
                // Login reale: Xtream player_api, gli altri servizi salvati e basta
                const std::string type = query_value(p, "type");
                const std::string host = query_value(p, "host");
                const std::string user = query_value(p, "user");
                const std::string pass = query_value(p, "pass");
                bool ok = !type.empty() && !host.empty() && !user.empty();
                std::string status = "saved";
                if (ok && type == "jellyfin")
                {
                    std::string body;
                    ok = http_get(host + "/System/Info/Public", body, 1 << 20) == 200 &&
                         body.find("ellyfin") != std::string::npos;
                    status = ok ? "on" : "not reachable";
                }
                else if (ok && type == "emby")
                {
                    std::string body;
                    ok = http_get(host + "/System/Info/Public", body, 1 << 20) == 200 &&
                         body.find("Emby") != std::string::npos;
                    status = ok ? "on" : "not reachable";
                }
                else if (ok && type == "kodi")
                {
                    std::string resp;
                    ok = http_post(host + "/jsonrpc", "application/json",
                                   "{\"jsonrpc\":\"2.0\",\"method\":\"JSONRPC.Ping\",\"id\":1}",
                                   resp, "", 1 << 20) == 200 &&
                         resp.find("\"pong\"") != std::string::npos;
                    status = ok ? "on" : "not reachable";
                }
                if (ok && type == "xtream")
                {
                    std::string body;
                    const std::string u = host + "/player_api.php?username=" + user +
                                          "&password=" + pass;
                    if (http_get(u, body, 1 << 20) == 200 &&
                        (body.find("\"auth\":1") != std::string::npos ||
                         body.find("\"status\":\"Active\"") != std::string::npos))
                        status = "on";
                    else
                        ok = false;
                }
                if (ok)
                {
                    // una riga per tipo: tipo=host|utente|stato
                    std::string lines = read_text(psplay::dp(
                        "/data/ps_play/svc_accounts.txt"));
                    std::string out;
                    std::size_t at = 0;
                    while (at < lines.size())
                    {
                        const std::size_t eol = lines.find('\n', at);
                        const std::string l =
                            lines.substr(at, eol == std::string::npos
                                                 ? std::string::npos
                                                 : eol - at);
                        if (l.rfind(type + "=", 0) != 0 && !l.empty())
                            out += l + "\n";
                        if (eol == std::string::npos)
                            break;
                        at = eol + 1;
                    }
                    out += type + "=" + host + "|" + user + "|" + pass + "|" + status +
                           "\n";
                    FILE *f = std::fopen(
                        psplay::dp("/data/ps_play/svc_accounts.txt"), "wb");
                    if (f)
                    {
                        std::fwrite(out.data(), 1, out.size(), f);
                        std::fclose(f);
                    }
                }
                send_response(fd, "application/json",
                              std::string("{\"ok\":") + (ok ? "true" : "false") +
                                  ",\"status\":\"" + status + "\"}");
            }
            else if (p.rfind("/api/svc/list", 0) == 0)
            {
                std::string j = "{\"ok\":true,\"accounts\":[";
                int n2 = 0;
                for (const std::string &l :
                     split_lines(read_text(psplay::dp("/data/ps_play/svc_accounts.txt"))))
                {
                    const std::size_t eq = l.find('=');
                    if (eq == std::string::npos)
                        continue;
                    std::string val = l.substr(eq + 1);
                    const std::size_t v1 = val.find('|');
                    const std::size_t v2 = val.find('|', v1 + 1);
                    const std::size_t v3 = val.rfind('|');
                    if (v2 != std::string::npos && v3 > v2)
                        val = val.substr(0, v2) + "|***" + val.substr(v3);
                    char item[700];
                    std::snprintf(item, sizeof(item),
                                  "%s{\"type\":\"%s\",\"account\":\"%s\"}", n2 ? "," : "",
                                  json_escape(l.substr(0, eq)).c_str(),
                                  json_escape(val).c_str());
                    j += item;
                    ++n2;
                }
                j += "]}";
                send_response(fd, "application/json", j);
            }
            else if (p.rfind("/api/svc/play", 0) == 0)
            {
                append_line(psplay::dp("/data/ps_play/player_cmd.txt"),
                            "iptv|" + query_value(p, "url"));
                send_response(fd, "application/json", "{\"ok\":true}");
            }
            else if (p.rfind("/api/svc", 0) == 0 || p.rfind("/api/resolve", 0) == 0 ||
                     p.rfind("/api/yt", 0) == 0 || p.rfind("/api/browser", 0) == 0 ||
                     p.rfind("/api/capture", 0) == 0 || p.rfind("/api/proxy", 0) == 0 ||
                     p.rfind("/api/playapp", 0) == 0 || p.rfind("/api/gamedl", 0) == 0 ||
                     p.rfind("/api/stream", 0) == 0 || p.rfind("/api/fetch", 0) == 0 ||
                     p.rfind("/api/addon/", 0) == 0 || p.rfind("/api/dl", 0) == 0 ||
                     p.rfind("/api/sysbrowser", 0) == 0)
                send_response(fd, "application/json",
                              "{\"ok\":false,\"err\":\"endpoint in integrazione\"}");
            else if (p.rfind("/upload/fs", 0) == 0)
            {
                // alias di /api/upload con dir in query
                const std::string dir = query_value(p, "dir");
                const char *cl = std::strstr(req, "Content-Length:");
                long total = cl ? std::atol(cl + 15) : 0;
                const char *body_at = std::strstr(req, "\r\n\r\n");
                long have = body_at ? static_cast<long>(n - (body_at + 4 - req)) : 0;
                std::string name = query_value(p, "name");
                if (name.empty())
                    name = "upload.bin";
                std::string dest = (path_allowed(dir) ? dir : psplay::dp("/data/ps_play")) + "/" + name;
                FILE *out = std::fopen(dest.c_str(), "wb");
                if (out && body_at)
                {
                    if (have > 0)
                        std::fwrite(body_at + 4, 1, static_cast<std::size_t>(have), out);
                    long got = have;
                    char chunk[16384];
                    while (got < total)
                    {
                        const ssize_t rn = ::recv(fd, chunk, sizeof(chunk), 0);
                        if (rn <= 0)
                            break;
                        std::fwrite(chunk, 1, static_cast<std::size_t>(rn), out);
                        got += rn;
                    }
                }
                if (out)
                    std::fclose(out);
                send_response(fd, "application/json", "{\"ok\":true}");
            }
            else if (p.rfind("/api/add", 0) == 0)
            {
                append_line(psplay::dp("/data/ps_play/download_queue.txt"), query_value(p, "url"));
                send_response(fd, "text/plain", "aggiunto");
            }
            else if (p.rfind("/api/iptv", 0) == 0)
            {
                append_line(psplay::dp("/data/ps_play/iptv_links.txt"), query_value(p, "url"));
                send_response(fd, "text/plain", "aggiunto");
            }
            else if (p.rfind("/api/anilist", 0) == 0) // v10.02: ?token=<AniList access token> (empty = remove)
            {
                const std::string tok = query_value(p, "token");
                ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
                bool ok = false;
                if (tok.empty()) ok = ::unlink(psplay::dp("/data/ps_play/config/anilist.token")) == 0;
                else if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/anilist.token"), "wb")) { std::fputs(tok.c_str(), f); std::fclose(f); ok = true; }
                send_response(fd, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
            }
            else if (p.rfind("/api/debrid", 0) == 0) // v10.02: ?service=rd|ad|pm&key=API_KEY (key empty = remove)
            {
                const std::string svc = query_value(p, "service"), key = query_value(p, "key");
                ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
                bool ok = false;
                if (key.empty())
                    ok = ::unlink(psplay::dp("/data/ps_play/config/debrid.cfg")) == 0;
                else if (svc == "rd" || svc == "ad" || svc == "pm")
                    if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/debrid.cfg"), "wb"))
                    {
                        std::fprintf(f, "service=%s\nkey=%s\n", svc.c_str(), key.c_str());
                        std::fclose(f);
                        ok = true;
                    }
                send_response(fd, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
            }
            else if (p.rfind("/api/stremio", 0) == 0)
            {
                append_line(psplay::dp("/data/ps_play/stremio.cfg"), query_value(p, "url"));
                send_response(fd, "text/plain", "aggiunto");
            }
            else if (p.rfind("/api/cat", 0) == 0)
            {
                append_line(psplay::dp("/data/ps_play/catalogs.txt"), query_value(p, "url"));
                send_response(fd, "text/plain", "aggiunto");
            }
            else if (p.rfind("/api/download", 0) == 0)
            {
                const std::string target = psplay::dp(query_value(p, "path"));
                FILE *in = path_allowed(target) ? std::fopen(target.c_str(), "rb") : nullptr;
                if (!in)
                {
                    send_response(fd, "text/plain", "not found or not allowed");
                }
                else
                {
                    std::fseek(in, 0, SEEK_END);
                    const long sz = std::ftell(in);
                    std::fseek(in, 0, SEEK_SET);
                    char header[192];
                    const int hn = std::snprintf(
                        header, sizeof(header),
                        "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\n"
                        "Content-Length: %ld\r\nConnection: close\r\n\r\n",
                        sz);
                    send_all(fd, header, static_cast<std::size_t>(hn));
                    char chunk[16384];
                    std::size_t rn;
                    while ((rn = std::fread(chunk, 1, sizeof(chunk), in)) > 0)
                        send_all(fd, chunk, rn);
                    std::fclose(in);
                }
            }
            else if (p.rfind("/api/upload", 0) == 0)
            {
                const std::string dir = query_value(p, "dir");
                // Content-Length dall'header
                const char *cl = std::strstr(req, "Content-Length:");
                long total = cl ? std::atol(cl + 15) : 0;
                const char *body_at = std::strstr(req, "\r\n\r\n");
                long have = body_at ? static_cast<long>(n - (body_at + 4 - req)) : 0;
                std::string name = query_value(p, "name");
                if (name.empty())
                    name = "upload.bin";
                std::string dest = (path_allowed(dir) ? dir : psplay::dp("/data/ps_play")) + "/" + name;
                FILE *out = std::fopen(dest.c_str(), "wb");
                if (out && body_at)
                {
                    if (have > 0)
                        std::fwrite(body_at + 4, 1, static_cast<std::size_t>(have), out);
                    long got = have;
                    char chunk[16384];
                    while (got < total)
                    {
                        const ssize_t rn =
                            ::recv(fd, chunk, sizeof(chunk), 0);
                        if (rn <= 0)
                            break;
                        std::fwrite(chunk, 1, static_cast<std::size_t>(rn), out);
                        got += rn;
                    }
                }
                if (out)
                    std::fclose(out);
                send_response(fd, "text/html", "<meta http-equiv=refresh content=\"0;/\">ok");
            }
            else if (p == "/healthz")
            {
                send_response(fd, "text/plain", "ok");
            }
            else if (p.rfind("/api/files", 0) == 0)
            {
                std::string dir = psplay::dp("/data/ps_play");
                const std::size_t q = p.find("path=");
                if (q != std::string::npos)
                {
                    dir = p.substr(q + 5);
                    if (dir.empty() || dir[0] != '/')
                        dir = psplay::dp("/data/ps_play");
                }
                send_response(fd, "application/json", list_dir_json(dir.c_str()));
            }
            else
            {
                send_response(fd, "text/html; charset=utf-8", page_index(local_ip()));
            }
        }
        ::close(fd);
    }
}

// v7.20: richieste /dlna/ consegnate dal WebUI dell'ELF (porta 2124) tramite pp_proxy_conn.
// La richiesta e' ancora nel socket (il WebUI la legge con MSG_PEEK).
void dlna_conn(int fd)
{
    timeval tv {};
    tv.tv_sec = 4;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    std::string req;
    char buf[8192];
    std::size_t need = std::string::npos;
    while (req.size() < 65536)
    {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0)
            break;
        req.append(buf, static_cast<std::size_t>(n));
        const std::size_t he = req.find("\r\n\r\n");
        if (he == std::string::npos)
            continue;
        if (need == std::string::npos)
        {
            std::size_t cl = 0;
            const std::size_t k = req.find("Content-Length:");
            const std::size_t k2 = req.find("content-length:");
            const std::size_t at = k != std::string::npos ? k : k2;
            if (at != std::string::npos && at < he)
                cl = static_cast<std::size_t>(std::strtoul(req.c_str() + at + 15, nullptr, 10));
            need = he + 4 + cl;
        }
        if (req.size() >= need)
            break;
    }
    char method[8] = "", path[512] = "";
    std::sscanf(req.c_str(), "%7s %511s", method, path);
    const std::string p = path;
    if (p.rfind("/dlna/device.xml", 0) == 0)
        send_response(fd, "text/xml; charset=utf-8", dlna_device_xml(WebPanel::local_ip()));
    else if (p.rfind("/dlna/avtransport.xml", 0) == 0)
        send_response(fd, "text/xml; charset=utf-8", kScpdXml);
    else if (p.rfind("/dlna/control", 0) == 0 && std::strcmp(method, "POST") == 0)
    {
        const std::size_t u0 = req.find("<CurrentURI>");
        const std::size_t u1 = req.find("</CurrentURI>");
        if (u0 != std::string::npos && u1 != std::string::npos && u1 > u0 + 12)
            append_line(psplay::dp("/data/ps_play/player_cmd.txt"),
                        "stream|" + req.substr(u0 + 12, u1 - u0 - 12) + "|Cast DLNA");
        send_response(fd, "text/xml; charset=utf-8",
                      "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body/></s:Envelope>");
    }
    else
        send_response(fd, "text/plain", "not found");
    ::close(fd);
}

} // namespace psplay

extern "C" void psplay_dlna_conn(int fd)
{
    psplay::dlna_conn(fd);
}

// v8.73: pp_webui.c hands /dlna/... and SUBSCRIBE / UNSUBSCRIBE here; returns 1 when answered
extern "C" int pp_dmr_http(int fd, const char *hdr, const char *body, size_t blen)
{
    std::string ip;
    {
        std::lock_guard<std::mutex> lk(psplay::g_ssdp_ip_mx);
        ip = psplay::g_ssdp_ip;
    }
    return psplay::dmr::http(fd, hdr, body, blen, ip.empty() ? std::string("0.0.0.0") : ip);
}
