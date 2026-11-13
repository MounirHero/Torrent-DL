# v7.15: correzioni e collegamenti per il WebUI dell'ELF
#  1. pp_webui.c (bug presente anche nell'ELF): la pagina "IPTV Manager" usava "%%s" nelle
#     snprintf dirette, che stampa "%s" letterale: l'elenco mostrava "%s" al posto dei nomi
#     delle playlist e i link carica/elimina puntavano a name=%s
#  2. pkginstall.hpp: lo stato dell'installazione diventa un oggetto unico con linkage C
#     (definito in ppcore_webui_glue.cpp), letto anche dal WebUI
#  3. webpanel.cpp: il server sulla porta 2124 e' ora il WebUI completo dell'ELF
#     (pp_webui_start); resta il risponditore SSDP del cast; il vecchio server resta come
#     start_legacy() inutilizzato
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def rep_file(rel, pairs):
    p = os.path.join(ROOT, rel)
    s = io.open(p, encoding='utf-8').read()
    for old, new in pairs:
        assert s.count(old) == 1, (rel, old[:70], s.count(old))
        s = s.replace(old, new)
    io.open(p, 'w', encoding='utf-8').write(s)

rep_file('src/ppcore/pp_webui.c', [
('''                char fn[256]; snprintf(fn, sizeof(fn), "%%s", ie->d_name);''',
 '''                char fn[256]; snprintf(fn, sizeof(fn), "%s", ie->d_name); /* v7.15: era "%%s" */'''),
('''                    "<div class=f><a href='/cmd?c=iptv_load&name=%%s'>%%s</a>"
                    "<button class=del onclick=\\"if(confirm('Delete %%s?'))fetch('/cmd?c=iptv_del&name=%%s').then(()=>location.reload())\\">&#10005;</button></div>",''',
 '''                    "<div class=f><a href='/cmd?c=iptv_load&name=%s'>%s</a>"
                    "<button class=del onclick=\\"if(confirm('Delete %s?'))fetch('/cmd?c=iptv_del&name=%s').then(()=>location.reload())\\">&#10005;</button></div>",'''),
])

rep_file('src/psplay/pkginstall.hpp', [
('''inline int g_pkg_installing = 0;
inline int g_pkg_install_progress = 0;
inline char g_pkg_install_status[96] = "";''',
 '''// v7.15: oggetti unici con linkage C (definiti in ppcore_webui_glue.cpp), letti dal WebUI
extern "C" int g_pkg_installing;
extern "C" int g_pkg_install_progress;
extern "C" char g_pkg_install_status[96];'''),
])

rep_file('src/psplay/webpanel.hpp', [
('''    bool start(); // true se il server e' in ascolto''',
 '''    bool start(); // true se il server e' in ascolto (v7.15: WebUI completo dell'ELF)
    bool start_legacy(); // server v5-v7.14, non piu' avviato'''),
])
rep_file('src/psplay/webpanel.cpp', [
('''bool WebPanel::start()
{
    if (running_)
        return true;
''', '''// v7.15: sulla porta 2124 gira il WebUI completo dell'ELF PS Play 3.0 (pp_webui.c)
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
'''),
])
print('patch_v715_b_webui_fixes: ok')
