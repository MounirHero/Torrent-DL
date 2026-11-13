# v7.22: risolutore assistito per Cloudflare/captcha (pagina sul telefono).
# Un download bloccato (needs_browser/captcha) si risolve con un browser vero, quello del
# telefono: la console serve /psres sulla 2124 (aggancio pp_proxy del WebUI, come /dlna/),
# l'utente apre la pagina d'origine, supera la verifica, avvia il download, copia il link del
# file e lo invia alla PS5, che riparte dal link diretto.
#  - GET /psres            pagina per il telefono (tutte le voci in attesa; ?id=N evidenzia una)
#  - GET /psres/list       JSON delle voci in attesa
#  - GET /psres/done?id=&url=   consegna del link diretto (coda letta dal thread dell'app)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel):
    return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s):
    io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new):
    assert s.count(old) == 1, (old[:70], s.count(old))
    return s.replace(old, new)

h = load('src/ppcore/ppcore_webui_glue.hpp')
h = rep(h, '''std::vector<int> take_requests(); // indici Payload Store, -1 = aggiorna tutti''',
        '''std::vector<int> take_requests(); // indici Payload Store, -1 = aggiorna tutti

// v7.22: risolutore assistito (download bloccati da Cloudflare/captcha)
struct ResItem
{
    int id = 0;
    std::string label, url;
};
void publish_blocked(std::vector<ResItem> items);
std::vector<std::pair<int, std::string>> take_resolved(); // id, link diretto''')
save('src/ppcore/ppcore_webui_glue.hpp', h)

g = load('src/ppcore/ppcore_webui_glue.cpp')
g = rep(g, '''Published<std::vector<std::string>> g_recent;''', '''Published<std::vector<std::string>> g_recent;
std::vector<ppw::ResItem> g_blocked;                  // v7.22 (sotto g_mx)
std::vector<std::pair<int, std::string>> g_resolved; // v7.22 (sotto g_mx)''')
g = rep(g, '''std::vector<int> take_requests()
{''', '''void publish_blocked(std::vector<ResItem> items)
{
    std::lock_guard<std::mutex> lk(g_mx);
    g_blocked = std::move(items);
}
std::vector<std::pair<int, std::string>> take_resolved()
{
    std::lock_guard<std::mutex> lk(g_mx);
    std::vector<std::pair<int, std::string>> r;
    r.swap(g_resolved);
    return r;
}
std::vector<int> take_requests()
{''')

g = rep(g, '''// v7.20: le pagine DLNA (device.xml, avtransport, control) le serve il codice nativo
void psplay_dlna_conn(int fd);
int pp_proxy_should_take(const char *path, const char *ua)
{
    (void)ua;
    return path && std::strncmp(path, "/dlna/", 6) == 0;
}
void pp_proxy_conn(int fd)
{
    if (fd >= 0)
        psplay_dlna_conn(fd);
}''', r'''// v7.20: le pagine DLNA (device.xml, avtransport, control) le serve il codice nativo
// v7.22: /psres = risolutore assistito per Cloudflare/captcha (pagina per il telefono)
void psplay_dlna_conn(int fd);
static void psres_conn(int fd);
int pp_proxy_should_take(const char *path, const char *ua)
{
    (void)ua;
    return path && (std::strncmp(path, "/dlna/", 6) == 0 || std::strncmp(path, "/psres", 6) == 0);
}
void pp_proxy_conn(int fd)
{
    if (fd < 0)
        return;
    char pk[64] = {0};
    const ssize_t n = ::recv(fd, pk, sizeof(pk) - 1, MSG_PEEK);
    if (n > 0 && std::strstr(pk, " /psres"))
        psres_conn(fd);
    else
        psplay_dlna_conn(fd);
}
} // extern "C"

// ---------------------------------------------------------------- v7.22: /psres
namespace
{
std::string url_decode(const std::string &s)
{
    std::string o;
    for (std::size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '+')
            o += ' ';
        else if (s[i] == '%' && i + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
                 std::isxdigit(static_cast<unsigned char>(s[i + 2])))
        {
            o += static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        }
        else
            o += s[i];
    }
    return o;
}
std::string query_value(const std::string &path, const char *key)
{
    const std::size_t q = path.find('?');
    if (q == std::string::npos)
        return "";
    const std::string k = std::string(key) + "=";
    std::size_t p = q + 1;
    while (p < path.size())
    {
        const std::size_t e = path.find('&', p);
        const std::string part = path.substr(p, e == std::string::npos ? std::string::npos : e - p);
        if (part.rfind(k, 0) == 0)
            return url_decode(part.substr(k.size()));
        if (e == std::string::npos)
            break;
        p = e + 1;
    }
    return "";
}
std::string html_esc(const std::string &s)
{
    std::string o;
    for (char c : s)
        o += c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '&' ? "&amp;" : c == '"' ? "&quot;" : std::string(1, c);
    return o;
}
std::string json_esc(const std::string &s)
{
    std::string o;
    for (char c : s)
    {
        if (c == '"' || c == '\\')
            o += '\\';
        if (static_cast<unsigned char>(c) >= 0x20)
            o += c;
    }
    return o;
}
void send_all(int fd, const std::string &data)
{
    std::size_t off = 0;
    while (off < data.size())
    {
        const ssize_t n = ::send(fd, data.data() + off, data.size() - off, MSG_NOSIGNAL);
        if (n <= 0)
            break;
        off += static_cast<std::size_t>(n);
    }
}
void reply(int fd, const char *status, const char *type, const std::string &body)
{
    char h[256];
    std::snprintf(h, sizeof(h),
                  "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\n"
                  "Connection: close\r\n\r\n",
                  status, type, body.size());
    send_all(fd, h + body);
}

const char *kPsresPage = R"HTML(<!doctype html><html lang=it><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1"><title>PS Play - sblocca download</title>
<style>body{font-family:system-ui,sans-serif;background:#0b0d16;color:#e8ecf4;margin:0;padding:16px}
h1{font-size:20px;margin:0 0 4px}p{color:#9aa3b5;font-size:14px;line-height:1.45}
.c{background:#151a2b;border-radius:14px;padding:14px;margin:14px 0;border:1px solid #232a40}
.c.sel{border-color:#7ee2a8}.t{font-weight:600;font-size:16px;margin-bottom:8px;word-break:break-word}
ol{padding-left:20px;margin:8px 0;font-size:14px;line-height:1.5;color:#c9d1e0}
a.b,button{display:block;width:100%;box-sizing:border-box;text-align:center;background:#2e86de;color:#fff;
border:0;border-radius:10px;padding:12px;font-size:15px;text-decoration:none;margin:8px 0}
button{background:#27ae60}input{width:100%;box-sizing:border-box;padding:12px;border-radius:10px;
border:1px solid #2c3550;background:#0e1220;color:#fff;font-size:14px}
.ok{color:#7ee2a8}.err{color:#ff7b7b}.e{color:#9aa3b5;font-size:13px}</style></head><body>
<h1>Sblocca un download</h1>
<p>Questi download della PS5 sono fermi su una verifica (Cloudflare/captcha). Si sbloccano qui, col
browser del telefono.</p><div id=list><p class=e>Caricamento...</p></div>
<script>
var sel=(location.search.match(/id=(\d+)/)||[])[1];
function card(it){var d=document.createElement('div');d.className='c'+(String(it.id)==sel?' sel':'');
d.innerHTML='<div class=t></div><a class=b target=_blank rel=noreferrer>1. Apri la pagina</a>'+
'<ol><li>Supera la verifica e premi il pulsante di download della pagina.</li>'+
'<li>Quando il download parte sul telefono, tieni premuto sul download (o sul pulsante) e '+
'scegli <b>Copia link</b>, oppure copia l\'indirizzo dalla lista download del browser.</li>'+
'<li>Incolla qui sotto e invia: la PS5 scarica il file al posto tuo.</li></ol>'+
'<input placeholder="Incolla il link del file"><button>2. Invia alla PS5</button><div class=e></div>';
d.querySelector('.t').textContent=it.label;d.querySelector('a').href=it.url;
var inp=d.querySelector('input'),msg=d.querySelector('.e:last-child');
d.querySelector('button').onclick=function(){var v=inp.value.trim();
if(!/^https?:\/\//i.test(v)){msg.className='err';msg.textContent='Serve un link che inizi con http:// o https://';return}
if(v==it.url){msg.className='err';msg.textContent='Questo e\' il link della pagina: serve quello del file.';return}
fetch('/psres/done?id='+it.id+'&url='+encodeURIComponent(v)).then(function(r){return r.json()}).then(function(j){
msg.className=j.ok?'ok':'err';msg.textContent=j.ok?'Inviato! La PS5 avvia il download.':(j.error||'Errore')})
.catch(function(){msg.className='err';msg.textContent='PS5 non raggiungibile'})};return d}
function load(){fetch('/psres/list').then(function(r){return r.json()}).then(function(j){var l=document.getElementById('list');
if(!j.items.length){l.innerHTML='<p class=ok>Nessun download in attesa.</p>';return}
l.innerHTML='';j.items.forEach(function(it){l.appendChild(card(it))})})
.catch(function(){document.getElementById('list').innerHTML='<p class=err>PS5 non raggiungibile</p>'})}
load();
</script></body></html>)HTML";
} // namespace

static void psres_conn(int fd)
{
    timeval tv {};
    tv.tv_sec = 4;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    std::string req;
    char buf[4096];
    while (req.size() < 16384 && req.find("\r\n\r\n") == std::string::npos)
    {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0)
            break;
        req.append(buf, static_cast<std::size_t>(n));
    }
    char method[8] = "", path_c[4096] = "";
    std::sscanf(req.c_str(), "%7s %4095s", method, path_c);
    const std::string path = path_c;
    if (path.rfind("/psres/list", 0) == 0)
    {
        std::string j = "{\"items\":[";
        {
            std::lock_guard<std::mutex> lk(g_mx);
            for (std::size_t i = 0; i < g_blocked.size(); ++i)
                j += std::string(i ? "," : "") + "{\"id\":" + std::to_string(g_blocked[i].id) + ",\"label\":\"" +
                     json_esc(g_blocked[i].label) + "\",\"url\":\"" + json_esc(g_blocked[i].url) + "\"}";
        }
        reply(fd, "200 OK", "application/json", j + "]}");
    }
    else if (path.rfind("/psres/done", 0) == 0)
    {
        const int id = std::atoi(query_value(path, "id").c_str());
        std::string url;
        for (char c : query_value(path, "url")) // spazi nel link incollato -> %20
            url += c == ' ' ? std::string("%20") : std::string(1, c);
        while (!url.empty() && (url.back() == '\r' || url.back() == '\n'))
            url.pop_back();
        bool known = false;
        {
            std::lock_guard<std::mutex> lk(g_mx);
            for (const auto &b : g_blocked)
                known |= b.id == id;
            if (known && (url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0))
                g_resolved.push_back({id, url});
        }
        if (!known)
            reply(fd, "200 OK", "application/json", "{\"ok\":false,\"error\":\"download non piu' in attesa\"}");
        else if (url.rfind("http", 0) != 0)
            reply(fd, "200 OK", "application/json", "{\"ok\":false,\"error\":\"link non valido\"}");
        else
        {
            PPL_I("resolver", "link diretto ricevuto dal telefono per id=%d", id);
            reply(fd, "200 OK", "application/json", "{\"ok\":true}");
        }
    }
    else
        reply(fd, "200 OK", "text/html; charset=utf-8", kPsresPage);
    ::close(fd);
    (void)html_esc;
}

extern "C"
{''')
g = rep(g, '''#include <atomic>''', '''#include <atomic>
#include <cctype>
#include <sys/socket.h>
#include <sys/time.h>''')
save('src/ppcore/ppcore_webui_glue.cpp', g)
print('patch_v722_a_resolver_web: ok')
