# v8.02 (c): download in background anche per i link degli host (non solo i diretti)
# Prima il servizio ppdl riceveva solo i link diretti (.pkg/.zip...): i download della Shop
# (host come mediafire, 1fichier, ecc.) restavano al motore dell'app e si fermavano a app chiusa.
#  - servizio ppdl v2: ADD accetta un 5o campo "resolve" (la pagina dell'host viene risolta dal
#    servizio, che include pp_resolver) e il parser non comprime piu' i campi vuoti (prima il
#    nome finiva usato come nome file, senza estensione).
#  - client: con "Download in background" attivo, TUTTI i download passano dal servizio,
#    col flag resolve per i link non diretti; il ripiego nell'app mantiene il flag.
#  - se gira ancora un servizio v1 (senza resolve), il client lo chiude (QUIT) e avvia il v2:
#    la coda e' su disco (queue.db) e riparte da sola.
#  - start_download (Shop) e la cattura captcha passano dal servizio quando e' attivo.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# servizio ricompilato (sorgente + binario dal pacchetto della patch)
for f in ('ppdl_main.c', 'ppdl_support.c'):
    shutil.copyfile(os.path.join(HERE, 'files', f), os.path.join(ROOT, 'tools/ppdl', f))
shutil.copyfile(os.path.join(HERE, 'files', 'ppdl.elf'), os.path.join(ROOT, 'tools/ppdl/ppdl.elf'))
shutil.copyfile(os.path.join(HERE, 'files', 'ppdl.elf'), os.path.join(ROOT, 'assets/payloads/ppdl.elf'))

d = load('src/psplay/download.hpp')
d = rep(d, '''    int add(const std::string &name, const std::string &url, const std::string &dir)
    {
        start();
        ::pthread_mutex_lock(&mx_);
        Pending p;
        p.name = name;
        p.url = url;
        p.dir = dir;''', '''    int add(const std::string &name, const std::string &url, const std::string &dir, int resolve = 0)
    {
        start();
        ::pthread_mutex_lock(&mx_);
        Pending p;
        p.name = name;
        p.url = url;
        p.dir = dir;
        p.resolve = resolve; // v8.02: la pagina dell'host la risolve il servizio''')
d = rep(d, '''        std::string name, url, dir;
        time_t since = 0;
        int tmp_id = 0;''', '''        std::string name, url, dir;
        time_t since = 0;
        int tmp_id = 0;
        int resolve = 0; // v8.02''')
d = rep(d, '''                alive_ = ask("PING", out) && out.rfind("PONG ppdl", 0) == 0;
            }''', '''                alive_ = ask("PING", out) && out.rfind("PONG ppdl", 0) == 0;
                // v8.02: un servizio v1 non sa risolvere gli host: chiudilo, riparte il v2
                if (alive_ && out.rfind("PONG ppdl 2", 0) != 0)
                {
                    std::string q;
                    ask("QUIT", q);
                    PPL_I("bgdl", "servizio vecchio (%s): chiuso, avvio la versione nuova", out.c_str());
                    alive_ = false;
                    launched_ = 0;
                }
            }''')
d = rep(d, '''                    const std::string cmd = "ADD\\t" + p.url + "\\t" + p.dir + "\\t\\t" + p.name;''',
        '''                    // v8.02: url, cartella, nome file (vuoto), etichetta, resolve
                    const std::string cmd = "ADD\\t" + p.url + "\\t" + p.dir + "\\t\\t" + p.name + "\\t" +
                                            (p.resolve ? "1" : "0");''')
d = rep(d, '''                    pp_dl_add_ex(p.url.c_str(), p.dir.c_str(), nullptr, p.name.c_str(), "APP", 1);''',
        '''                    pp_dl_add_ex(p.url.c_str(), p.dir.c_str(), nullptr, p.name.c_str(), "APP", p.resolve ? 1 : 0);''')
d = rep(d, '''        if (BgDl::get().enabled() && BgDl::is_direct(url)) // v7.78: continua ad app chiusa
            return BgDl::get().add(name, url, kDir());''',
        '''        if (BgDl::get().enabled()) // v7.78/v8.02: continua ad app chiusa, anche per gli host
            return BgDl::get().add(name, url, kDir(), BgDl::is_direct(url) ? 0 : 1);''')
save('src/psplay/download.hpp', d)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        if (host_resolvable(url) && !host_needs_captcha(url))
        {
            pp_dl_add_ex(url.c_str(), dir.c_str(), nullptr, name.c_str(), "CONSOLE", 1);''',
        '''        if (host_resolvable(url) && !host_needs_captcha(url))
        {
            if (psplay::BgDl::get().enabled()) // v8.02: anche gli host continuano ad app chiusa
            {
                psplay::BgDl::get().add(name, url, dir, 1);
                PPL_I("dl", "host -> servizio in background: %s", name.c_str());
                return 0;
            }
            pp_dl_add_ex(url.c_str(), dir.c_str(), nullptr, name.c_str(), "CONSOLE", 1);''')
s = rep(s, '''                    pp_dl_add_ex(resolved, dlcap_dir_.c_str(), nullptr, dlcap_label_.c_str(), "CONSOLE", 0);
                    PPL_I("capture", "link risolto via cookie: '%s'", dlcap_label_.c_str());''',
        '''                    if (psplay::BgDl::get().enabled()) // v8.02
                        psplay::BgDl::get().add(dlcap_label_, resolved, dlcap_dir_, 0);
                    else
                        pp_dl_add_ex(resolved, dlcap_dir_.c_str(), nullptr, dlcap_label_.c_str(), "CONSOLE", 0);
                    PPL_I("capture", "link risolto via cookie: '%s'", dlcap_label_.c_str());''')
save('src/concepts/psplay.cpp', s)
print('patch_v802_c_bgdl_all: ok')
