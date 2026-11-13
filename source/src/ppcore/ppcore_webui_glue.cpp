// PS Play Native GL v7.15 - raccordo fra il WebUI dell'ELF (pp_webui.c, porta 2124) e l'app.
//
// pp_webui.c risponde dai SUOI thread. Payload Hub, shop, cronologia e IPTV dell'app vivono
// sul thread dell'interfaccia e non sono protetti: il server non li tocca mai direttamente.
//  - l'app PUBBLICA istantanee immutabili (ppw_publish_*); le ultime 8 restano vive, cosi'
//    i const char* gia' restituiti al server restano validi mentre scrive la risposta
//  - le richieste dal telefono che toccano l'app (scarica dal Payload Store, aggiorna tutti)
//    vanno in coda e le esegue il thread dell'app (ppw_take_requests)
// Moduli dell'ELF non portati (proxy Cloudflare, cattura, SponsorBlock, browser di sistema,
// registro servizi): risposte "non disponibile", mai finti successi.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ppcore/ppcore_webui_glue.hpp"

#include "ppcore/ppcore_glue.hpp"
#include "psplay/log.hpp"
#include "psplay/net.hpp"
#include "psplay/paths.hpp"
#include "psplay/pkginstall.hpp"
#include "psplay/plog.hpp"

#include <atomic>
#include <cctype>
#include <sys/socket.h>
#include <sys/time.h>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <unistd.h>

extern "C"
{
#include "ppcore/pp_cfproxy.h"
#include "ppcore/pp_iptv.h"
#include "ppcore/ppsvc.h"
}

extern "C"
{
extern pp_iptv_channel g_iptv[];
extern int g_iptv_count;
}

namespace
{
std::mutex g_mx;

template <typename T>
struct Published
{
    std::deque<std::shared_ptr<const T>> keep; // le ultime 8 restano vive
    std::shared_ptr<const T> cur;
    void set(std::shared_ptr<const T> v)
    {
        std::lock_guard<std::mutex> lk(g_mx);
        cur = v;
        keep.push_back(std::move(v));
        while (keep.size() > 8)
            keep.pop_front();
    }
    std::shared_ptr<const T> get()
    {
        std::lock_guard<std::mutex> lk(g_mx);
        return cur;
    }
};

Published<std::vector<ppw::StoreRow>> g_store;
Published<std::vector<std::vector<ppw::ShopRow>>> g_shop; // per sezione 0..4 (PS5..PS1)
Published<std::vector<std::string>> g_recent;
std::vector<ppw::ResItem> g_blocked;                  // v7.22 (sotto g_mx)
std::vector<std::pair<int, std::string>> g_resolved; // v7.22 (sotto g_mx)
std::vector<int> g_requests; // indici del Payload Store da scaricare, -1 = aggiorna tutti
std::atomic<std::uint32_t> g_accent{0xff2d9cdbu};
int g_store_updates = 0;

const ppw::StoreRow *store_row(int i)
{
    auto s = g_store.get();
    return s && i >= 0 && i < static_cast<int>(s->size()) ? &(*s)[static_cast<std::size_t>(i)] : nullptr;
}
const ppw::ShopRow *shop_row(int c, int i)
{
    auto s = g_shop.get();
    if (!s || c < 0 || c >= static_cast<int>(s->size()))
        return nullptr;
    const auto &v = (*s)[static_cast<std::size_t>(c)];
    return i >= 0 && i < static_cast<int>(v.size()) ? &v[static_cast<std::size_t>(i)] : nullptr;
}

std::string store_path()
{
    return psplay::data_root() + "/config/ppsvc_store.txt";
}
} // namespace

// ---------------------------------------------------------------- pubblicazione dall'app
namespace ppw
{
void publish_store(std::vector<StoreRow> rows, int updates)
{
    g_store.set(std::make_shared<const std::vector<StoreRow>>(std::move(rows)));
    std::lock_guard<std::mutex> lk(g_mx);
    g_store_updates = updates;
}
void publish_shop(std::vector<std::vector<ShopRow>> sections)
{
    g_shop.set(std::make_shared<const std::vector<std::vector<ShopRow>>>(std::move(sections)));
}
void publish_recent(std::vector<std::string> paths)
{
    g_recent.set(std::make_shared<const std::vector<std::string>>(std::move(paths)));
}
void publish_iptv(const pp_iptv_channel *ch, int n)
{
    // il server legge g_iptv_count prima dei canali: a 0 durante la copia
    __atomic_store_n(&g_iptv_count, 0, __ATOMIC_SEQ_CST);
    n = n < 0 ? 0 : (n > kIptvMax ? kIptvMax : n);
    if (n > 0)
        std::memcpy(g_iptv, ch, sizeof(pp_iptv_channel) * static_cast<std::size_t>(n));
    __atomic_store_n(&g_iptv_count, n, __ATOMIC_SEQ_CST);
}
void set_accent(std::uint32_t argb)
{
    g_accent.store(argb);
}
void publish_blocked(std::vector<ResItem> items)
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
{
    std::lock_guard<std::mutex> lk(g_mx);
    std::vector<int> r;
    r.swap(g_requests);
    return r;
}
} // namespace ppw

// ---------------------------------------------------------------- simboli per pp_webui.c
extern "C"
{
pp_iptv_channel g_iptv[ppw::kIptvMax];

// stato dell'installazione PKG: oggetto unico con linkage C, condiviso con pkginstall.hpp
int g_pkg_installing = 0;
int g_pkg_install_progress = 0;
char g_pkg_install_status[96] = "";
int g_iptv_count = 0;

int g_sb_enabled = 0; // SponsorBlock non portato
void pp_sb_prime(const char *url)
{
    (void)url;
}

char g_str_add_msg[256] = "";
char g_str_import_msg[256] = "";
volatile int g_str_add_status = 0;
volatile int g_str_import_status = 0;

char g_web_history[15][512];
int g_web_history_count = 0; // il browser dell'ELF non e' portato: cronologia vuota

int pkg_install_start(const char *pkg_path)
{
    return pkg_path ? psplay::pkg_install_start(pkg_path) : -1;
}

int pp_payload_send(const char *ip, int port, const char *elf_path)
{
    if (!ip || !elf_path)
        return -1;
    return psplay::tcp_send_file(ip, port, elf_path) ? 0 : -2;
}

std::uint32_t pp_theme_accent_color(void)
{
    return g_accent.load();
}

// ---- Payload Store (v7.12): istantanea + coda richieste
int pm_store_count(void)
{
    auto s = g_store.get();
    return s ? static_cast<int>(s->size()) : 0;
}
const char *pm_store_name(int i)
{
    const auto *r = store_row(i);
    return r ? r->name.c_str() : "";
}
const char *pm_store_url(int i)
{
    const auto *r = store_row(i);
    return r ? r->url.c_str() : "";
}
const char *pm_store_ver(int i)
{
    const auto *r = store_row(i);
    return r ? r->ver.c_str() : "";
}
const char *pm_store_cat_pub(int i)
{
    const auto *r = store_row(i);
    return r ? r->cat.c_str() : "";
}
const char *pm_store_file_pub(int i)
{
    const auto *r = store_row(i);
    return r ? r->file.c_str() : "";
}
int pm_store_installed(int i)
{
    const auto *r = store_row(i);
    return r && r->installed;
}
int pm_store_update_avail(int i)
{
    const auto *r = store_row(i);
    return r && r->update;
}
int pm_store_updates_count(void)
{
    std::lock_guard<std::mutex> lk(g_mx);
    return g_store_updates;
}
int pm_store_download(int idx)
{
    if (idx < 0 || idx >= pm_store_count())
        return -1;
    std::lock_guard<std::mutex> lk(g_mx);
    g_requests.push_back(idx);
    return 0;
}
int pm_store_update_all(void)
{
    const int n = pm_store_updates_count();
    std::lock_guard<std::mutex> lk(g_mx);
    g_requests.push_back(-1);
    return n;
}

// ---- file recenti (cronologia dell'app)
int pp_recent_count(void)
{
    auto s = g_recent.get();
    return s ? static_cast<int>(s->size()) : 0;
}
const char *pp_recent_path(int i)
{
    auto s = g_recent.get();
    return s && i >= 0 && i < static_cast<int>(s->size()) ? (*s)[static_cast<std::size_t>(i)].c_str() : "";
}

// ---- shop (cataloghi gia' caricati nell'app), sezioni 0 PS5 .. 4 PS1 come nell'ELF
int shop_cat_total_g(int c)
{
    auto s = g_shop.get();
    return s && c >= 0 && c < static_cast<int>(s->size()) ? static_cast<int>((*s)[static_cast<std::size_t>(c)].size()) : 0;
}
const char *shop_cat_title_g(int c, int i)
{
    const auto *r = shop_row(c, i);
    return r ? r->title.c_str() : "";
}
const char *shop_cat_poster_g(int c, int i)
{
    const auto *r = shop_row(c, i);
    return r ? r->poster.c_str() : "";
}
const char *shop_cat_id_g(int c, int i)
{
    (void)c;
    (void)i;
    return ""; // come nell'ELF
}
long shop_cat_size_g(int c, int i)
{
    const auto *r = shop_row(c, i);
    return r ? r->size : 0;
}
int shop_cat_nlinks_g(int c, int i)
{
    const auto *r = shop_row(c, i);
    return r ? static_cast<int>(r->links.size()) : 0;
}
const char *shop_cat_link_g(int c, int i, int k)
{
    const auto *r = shop_row(c, i);
    return r && k >= 0 && k < static_cast<int>(r->links.size()) ? r->links[static_cast<std::size_t>(k)].second.c_str() : "";
}
const char *shop_cat_lname_g(int c, int i, int k)
{
    const auto *r = shop_row(c, i);
    return r && k >= 0 && k < static_cast<int>(r->links.size()) ? r->links[static_cast<std::size_t>(k)].first.c_str()
                                                                 : "Mirror";
}
int shop_cat_ps5_count(void)
{
    return shop_cat_total_g(0);
}
const char *shop_cat_ps5_title(int i)
{
    return shop_cat_title_g(0, i);
}
const char *shop_cat_ps5_poster(int i)
{
    return shop_cat_poster_g(0, i);
}
const char *shop_cat_ps5_link(int i, int k)
{
    return shop_cat_link_g(0, i, k);
}

// ---- HTTP per i servizi (backend psport del raccordo v7.9)
int psport_http_psplay_init(psport_http *h)
{
    if (!h)
        return -1;
    *h = *ppcore::http();
    return 0;
}

// risoluzione di un link relativo rispetto alla pagina (come pp_http.c dell'ELF)
void pp_http_resolve_url(const char *base, const char *rel, char *out, size_t cap)
{
    if (!out || cap == 0)
        return;
    out[0] = 0;
    if (!rel)
        return;
    std::string b = base ? base : "", r = rel;
    std::string res;
    if (r.find("://") != std::string::npos)
        res = r;
    else
    {
        const std::size_t se = b.find("://");
        const std::string scheme = se == std::string::npos ? "http" : b.substr(0, se);
        const std::size_t hs = se == std::string::npos ? 0 : se + 3;
        const std::size_t pe = b.find('/', hs);
        const std::string origin = b.substr(0, pe == std::string::npos ? b.size() : pe);
        if (r.rfind("//", 0) == 0)
            res = scheme + ":" + r;
        else if (!r.empty() && r[0] == '/')
            res = origin + r;
        else
        {
            std::string dir = pe == std::string::npos ? origin + "/" : b.substr(0, b.rfind('/') + 1);
            const std::size_t q = dir.find('?');
            if (q != std::string::npos)
                dir = dir.substr(0, dir.rfind('/', q) + 1);
            res = dir + r;
        }
    }
    std::snprintf(out, cap, "%s", res.c_str());
}

// ---- registro servizi dell'ELF (services/src) non portato: nessun servizio; il
// salvataggio chiave/valore e' su file per non perdere cio' che il WebUI scrive
int ppsvc_registry(ppsvc_service ***out, int *count)
{
    if (out)
        *out = nullptr;
    if (count)
        *count = 0;
    return PSPORT_OK;
}
static std::map<std::string, std::string> kv_load()
{
    std::map<std::string, std::string> m;
    if (FILE *f = std::fopen(store_path().c_str(), "rb"))
    {
        char line[4096];
        while (std::fgets(line, sizeof(line), f))
        {
            std::string l = line;
            while (!l.empty() && (l.back() == '\n' || l.back() == '\r'))
                l.pop_back();
            const std::size_t eq = l.find('=');
            if (eq != std::string::npos)
                m[l.substr(0, eq)] = l.substr(eq + 1);
        }
        std::fclose(f);
    }
    return m;
}
static int kv_save(const std::map<std::string, std::string> &m)
{
    psplay::plog("webui", "ppsvc_store aggiornato");
    const std::string p = store_path(), tmp = p + ".tmp";
    FILE *f = std::fopen(tmp.c_str(), "wb");
    if (!f)
        return -1;
    for (const auto &kv : m)
        std::fprintf(f, "%s=%s\n", kv.first.c_str(), kv.second.c_str());
    std::fclose(f);
    return std::rename(tmp.c_str(), p.c_str()) == 0 ? PSPORT_OK : -1;
}
int ppsvc_store_set(const char *key, const char *value)
{
    if (!key || !*key || std::strchr(key, '=') || std::strchr(key, '\n') || (value && std::strchr(value, '\n')))
        return -1;
    std::lock_guard<std::mutex> lk(g_mx);
    auto m = kv_load();
    m[key] = value ? value : "";
    return kv_save(m);
}
int ppsvc_store_get(const char *key, char *out, size_t cap)
{
    if (!out || cap == 0)
        return -1;
    out[0] = 0;
    if (!key)
        return -1;
    std::lock_guard<std::mutex> lk(g_mx);
    auto m = kv_load();
    auto it = m.find(key);
    if (it != m.end())
        std::snprintf(out, cap, "%s", it->second.c_str());
    return PSPORT_OK;
}
int ppsvc_store_del(const char *key)
{
    if (!key)
        return -1;
    std::lock_guard<std::mutex> lk(g_mx);
    auto m = kv_load();
    m.erase(key);
    return kv_save(m);
}

// ---- moduli dell'ELF non portati: dichiarano "non disponibile"
// v7.24: pp_sysbrowser_open / pp_capture_poll / pp_capture_stop sono in pp_capture.c
int pp_cfproxy_start(const char *page_url)
{
    (void)page_url;
    return -1;
}
pp_cfp_state_t pp_cfproxy_state(void)
{
    return PP_CFP_IDLE;
}
const char *pp_cfproxy_state_name(void)
{
    return "non disponibile";
}
const char *pp_cfproxy_open_url(void)
{
    return "";
}
const char *pp_cfproxy_captured_url(void)
{
    return "";
}
void pp_cfproxy_stop(void)
{
}
int pp_cfproxy_running(void)
{
    return 0;
}
void pp_cfproxy_set_title(const char *title)
{
    (void)title;
}
const char *pp_cfproxy_title(void)
{
    return "";
}
// v7.20: le pagine DLNA (device.xml, avtransport, control) le serve il codice nativo
// v7.22: /psres = risolutore assistito per Cloudflare/captcha (pagina per il telefono)
void psplay_dlna_conn(int fd);
static void psres_conn(int fd);
// v9.56: short links for QR codes (/q/<n> -> 302 to the long URL): the gallery QR of console recordings carried
// paths of ~200 characters, too dense to be read from the TV
#include <mutex>
#include <string>
static std::mutex g_short_mx;
static std::string g_short[64];
static int g_short_next = 0;
extern "C" int pp_short_register(const char *target)
{
    std::lock_guard<std::mutex> lk(g_short_mx);
    for (int i = 0; i < 64; ++i)
        if (g_short[i] == target) return i;
    const int id = g_short_next;
    g_short[id] = target;
    g_short_next = (g_short_next + 1) % 64;
    return id;
}
static void short_conn(int fd)
{
    char req[256] = {0};
    const ssize_t n = ::recv(fd, req, sizeof(req) - 1, 0);
    int id = -1;
    if (n > 0)
    {
        const char *p = std::strstr(req, " /q/");
        if (p) id = std::atoi(p + 4);
    }
    std::string target;
    {
        std::lock_guard<std::mutex> lk(g_short_mx);
        if (id >= 0 && id < 64) target = g_short[id];
    }
    const std::string resp = target.empty()
        ? std::string("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
        : "HTTP/1.1 302 Found\r\nLocation: " + target + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    ::send(fd, resp.data(), resp.size(), 0);
    ::close(fd);
}
int pp_proxy_should_take(const char *path, const char *ua)
{
    (void)ua;
    /* v9.72: "/dlna/" is NOT taken here any more. This hook sent every /dlna/ request to the old minimal receiver
     * (psplay::dlna_conn: its own device.xml, "not found" for /dlna/avt.xml, /dlna/avt/control...), so the real renderer
     * (dmr.hpp, called by pp_webui.c) never saw a request since v8.73 and phones answered "Renderer does not support
     * action SetAVTransportURI". */
    return path && (std::strncmp(path, "/psres", 6) == 0 || std::strncmp(path, "/q/", 3) == 0);
}
void pp_proxy_conn(int fd)
{
    if (fd < 0)
        return;
    char pk[64] = {0};
    const ssize_t n = ::recv(fd, pk, sizeof(pk) - 1, MSG_PEEK);
    if (n > 0 && std::strstr(pk, " /psres"))
        psres_conn(fd);
    else if (n > 0 && std::strstr(pk, " /q/")) // v9.56
        short_conn(fd);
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
{
} // extern "C"

// ================= v8.79: web panel bridge =================
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
namespace
{
std::mutex g_wb_mx;
std::map<std::string, std::string> g_wb_json;
std::map<std::string, std::chrono::steady_clock::time_point> g_wb_asked;
std::deque<std::string> g_wb_cmds;
} // namespace
namespace ppw
{
void publish_json(const std::string &key, std::string json)
{
    std::lock_guard<std::mutex> lk(g_wb_mx);
    g_wb_json[key] = std::move(json);
}
bool wanted(const char *key)
{
    std::lock_guard<std::mutex> lk(g_wb_mx);
    auto it = g_wb_asked.find(key);
    return it != g_wb_asked.end() && std::chrono::steady_clock::now() - it->second < std::chrono::seconds(6);
}
bool take_cmd(std::string &out)
{
    std::lock_guard<std::mutex> lk(g_wb_mx);
    if (g_wb_cmds.empty()) return false;
    out = std::move(g_wb_cmds.front());
    g_wb_cmds.pop_front();
    return true;
}
} // namespace ppw
extern "C" char *pp_wb_get(const char *key) // malloc'd copy for the server, or NULL while the app has not published yet
{
    std::lock_guard<std::mutex> lk(g_wb_mx);
    g_wb_asked[key] = std::chrono::steady_clock::now();
    auto it = g_wb_json.find(key);
    if (it == g_wb_json.end()) return nullptr;
    char *p = static_cast<char *>(std::malloc(it->second.size() + 1));
    if (p) std::memcpy(p, it->second.c_str(), it->second.size() + 1);
    return p;
}
extern "C" void pp_wb_cmd(const char *cmd)
{
    std::lock_guard<std::mutex> lk(g_wb_mx);
    if (g_wb_cmds.size() < 64) g_wb_cmds.emplace_back(cmd);
}
