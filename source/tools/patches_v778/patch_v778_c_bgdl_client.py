# v7.78 (c): PS Play come "telecomando" del servizio di download in background (ppdl)
#  - i download con link DIRETTO (il percorso finisce con un'estensione di file) vanno al
#    servizio, che continua anche ad app chiusa; le pagine di hosting restano all'app, che
#    le risolve con il suo risolutore
#  - al primo download il servizio viene cercato (127.0.0.1:2126) e, se manca, avviato
#    inviando /app0/assets/payloads/ppdl.elf a elfldr (:9021)
#  - rete di sicurezza: se il servizio non risponde entro 20 s, il download torna al motore
#    interno dell'app (nessun download perso)
#  - all'avvio i download del servizio ancora in corso compaiono da soli nella pagina Download
#  - tutta la rete passa da un thread dedicato: il thread dell'interfaccia legge solo la cache
#  - interruttore "Download in background" (Impostazioni > Sistema), salvato in
#    /data/ps_play/config/bgdl.txt; predefinito: attivo
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

d = load('src/psplay/download.hpp')
d = rep(d, '''// v7.13: stessa interfaccia di prima, motore = pp_dl_engine dell'ELF PS Play 3.0
class Downloader
{''', r'''// ---------------------------------------------------------------------------------------
// v7.78: telecomando del servizio di download in background (payload ppdl, 127.0.0.1:2126)
class BgDl
{
  public:
    static BgDl &get()
    {
        static BgDl b;
        return b;
    }
    static constexpr int kPort = 2126;

    bool enabled()
    {
        load_setting();
        return enabled_;
    }
    void set_enabled(bool on)
    {
        load_setting();
        enabled_ = on;
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/bgdl.txt"), "wb"))
        {
            std::fprintf(f, "%d\n", on ? 1 : 0);
            std::fclose(f);
        }
    }
    // link diretto: il percorso (senza ?query) finisce con un'estensione di file nota
    static bool is_direct(const std::string &url)
    {
        if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0)
            return false;
        std::string path = url.substr(0, url.find_first_of("?#"));
        const std::size_t slash = path.rfind('/'), dot = path.rfind('.');
        if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
            return false;
        std::string ext = path.substr(dot + 1);
        for (char &c : ext)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        static const char *const k[] = {"pkg", "ffpkg", "exfat", "ffpfs", "ffpfsc", "zip", "rar", "7z", "iso",
                                        "bin", "img", "chd", "cue", "lz4", "tar", "gz", "xz", "mp4", "mkv",
                                        "avi", "mov", "mp3", "flac", "elf", "apk", "cso", "pbp", "nsp", "xci"};
        for (const char *e : k)
            if (ext == e)
                return true;
        return false;
    }
    // accoda verso il servizio (non blocca): ritorna l'id provvisorio
    int add(const std::string &name, const std::string &url, const std::string &dir)
    {
        start();
        ::pthread_mutex_lock(&mx_);
        Pending p;
        p.name = name;
        p.url = url;
        p.dir = dir;
        p.since = ::time(nullptr);
        p.tmp_id = PP_DL_REMOTE_BASE + 50000 + (++seq_);
        pending_.push_back(p);
        const int id = p.tmp_id;
        ::pthread_mutex_unlock(&mx_);
        return id;
    }
    // avvia il thread (anche solo per scoprire un servizio gia' attivo)
    void start()
    {
        if (started_)
            return;
        started_ = true;
        pp_dl_set_remote(&BgDl::c_list, &BgDl::c_cmd, &BgDl::c_active);
        pthread_attr_t a;
        ::pthread_attr_init(&a);
        ::pthread_attr_setstacksize(&a, 256 << 10);
        pthread_t t;
        if (::pthread_create(&t, &a, &BgDl::thread_main, this) == 0)
            ::pthread_detach(t);
        ::pthread_attr_destroy(&a);
    }

  private:
    struct Pending
    {
        std::string name, url, dir;
        time_t since = 0;
        int tmp_id = 0;
    };
    pthread_mutex_t mx_ = PTHREAD_MUTEX_INITIALIZER;
    std::vector<pp_dl_info> cache_;
    std::vector<Pending> pending_;
    std::vector<std::pair<std::string, int>> cmds_;
    bool started_ = false, loaded_ = false, enabled_ = true, alive_ = false;
    time_t launched_ = 0;
    int seq_ = 0;

    void load_setting()
    {
        if (loaded_)
            return;
        loaded_ = true;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/bgdl.txt"), "rb"))
        {
            int v = 1;
            if (std::fscanf(f, "%d", &v) == 1)
                enabled_ = v != 0;
            std::fclose(f);
        }
    }

    // ---- agganci del motore (thread dell'interfaccia: solo cache)
    static int c_list(pp_dl_info *out, int max)
    {
        BgDl &b = get();
        ::pthread_mutex_lock(&b.mx_);
        int n = 0;
        for (const pp_dl_info &i : b.cache_)
            if (n < max)
                out[n++] = i;
        for (const Pending &p : b.pending_)
            if (n < max)
            {
                pp_dl_info &o = out[n++];
                std::memset(&o, 0, sizeof(o));
                o.id = p.tmp_id;
                o.state = PP_DL_QUEUED;
                std::snprintf(o.url, sizeof(o.url), "%s", p.url.c_str());
                std::snprintf(o.label, sizeof(o.label), "%s", p.name.c_str());
                std::snprintf(o.err, sizeof(o.err), "in attesa del servizio in background");
                std::snprintf(o.source, sizeof(o.source), "BG");
                o.total = -1;
            }
        ::pthread_mutex_unlock(&b.mx_);
        return n;
    }
    static void c_cmd(const char *verb, int id)
    {
        BgDl &b = get();
        ::pthread_mutex_lock(&b.mx_);
        b.cmds_.push_back({verb, id});
        ::pthread_mutex_unlock(&b.mx_);
    }
    static int c_active(void)
    {
        BgDl &b = get();
        ::pthread_mutex_lock(&b.mx_);
        int n = static_cast<int>(b.pending_.size());
        for (const pp_dl_info &i : b.cache_)
            if (i.state == PP_DL_QUEUED || i.state == PP_DL_ACTIVE)
                ++n;
        ::pthread_mutex_unlock(&b.mx_);
        return n;
    }

    // ---- rete (solo nel thread del telecomando)
    static int dial(int port)
    {
        const int s = ::socket(AF_INET, SOCK_STREAM, 0);
        if (s < 0)
            return -1;
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(static_cast<std::uint16_t>(port));
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        const int fl = ::fcntl(s, F_GETFL, 0);
        ::fcntl(s, F_SETFL, fl | O_NONBLOCK);
        int rc = ::connect(s, reinterpret_cast<sockaddr *>(&a), sizeof(a));
        if (rc != 0 && errno == EINPROGRESS)
        {
            pollfd p{s, POLLOUT, 0};
            int err = 0;
            socklen_t el = sizeof(err);
            rc = (::poll(&p, 1, 700) == 1 && ::getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0) ? 0 : -1;
        }
        if (rc != 0)
        {
            ::close(s);
            return -1;
        }
        ::fcntl(s, F_SETFL, fl);
        timeval tv{3, 0};
        ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        ::setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        return s;
    }
    static bool ask(const std::string &cmd, std::string &out)
    {
        out.clear();
        const int s = dial(kPort);
        if (s < 0)
            return false;
        const std::string line = cmd + "\n";
        if (::send(s, line.data(), line.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(line.size()))
        {
            ::close(s);
            return false;
        }
        char buf[4096];
        for (;;)
        {
            const ssize_t r = ::recv(s, buf, sizeof(buf), 0);
            if (r <= 0)
                break;
            out.append(buf, static_cast<std::size_t>(r));
            if (cmd == "LIST" ? (out.size() >= 2 && out.compare(out.size() - 2, 2, ".\n") == 0)
                              : out.find('\n') != std::string::npos)
                break;
        }
        ::close(s);
        return !out.empty();
    }
    // avvia il servizio: il payload va a elfldr come gli altri
    void launch()
    {
        launched_ = ::time(nullptr);
        FILE *f = std::fopen("/app0/assets/payloads/ppdl.elf", "rb");
        if (!f)
        {
            PPL_W("bgdl", "ppdl.elf non trovato nel pacchetto");
            return;
        }
        std::vector<char> elf;
        char b[65536];
        std::size_t r;
        while ((r = std::fread(b, 1, sizeof(b), f)) > 0)
            elf.insert(elf.end(), b, b + r);
        std::fclose(f);
        const int s = dial(9021);
        if (s < 0)
        {
            PPL_W("bgdl", "elfldr (:9021) non raggiungibile: servizio non avviato");
            return;
        }
        std::size_t off = 0;
        while (off < elf.size())
        {
            const ssize_t w = ::send(s, elf.data() + off, elf.size() - off, MSG_NOSIGNAL);
            if (w <= 0)
                break;
            off += static_cast<std::size_t>(w);
        }
        ::close(s);
        PPL_I("bgdl", "servizio in background inviato a elfldr (%zu/%zu byte)", off, elf.size());
    }
    void parse_list(const std::string &txt)
    {
        std::vector<pp_dl_info> v;
        std::size_t p = 0;
        while (p < txt.size())
        {
            const std::size_t e = txt.find('\n', p);
            const std::string line = txt.substr(p, e == std::string::npos ? std::string::npos : e - p);
            p = e == std::string::npos ? txt.size() : e + 1;
            if (line.empty() || line == ".")
                continue;
            std::vector<std::string> f;
            std::size_t q = 0;
            for (;;)
            {
                const std::size_t t = line.find('\t', q);
                f.push_back(line.substr(q, t == std::string::npos ? std::string::npos : t - q));
                if (t == std::string::npos)
                    break;
                q = t + 1;
            }
            if (f.size() < 7)
                continue;
            pp_dl_info o;
            std::memset(&o, 0, sizeof(o));
            o.id = PP_DL_REMOTE_BASE + std::atoi(f[0].c_str());
            o.state = std::atoi(f[1].c_str());
            o.have = std::atol(f[2].c_str());
            o.total = std::atol(f[3].c_str());
            o.kbps = static_cast<float>(std::atof(f[4].c_str()));
            std::snprintf(o.dest, sizeof(o.dest), "%s", f[5].c_str());
            std::snprintf(o.label, sizeof(o.label), "%s", f[6].c_str());
            if (f.size() > 7)
                std::snprintf(o.err, sizeof(o.err), "%s", f[7].c_str());
            std::snprintf(o.source, sizeof(o.source), "BG");
            v.push_back(o);
        }
        ::pthread_mutex_lock(&mx_);
        cache_.swap(v);
        ::pthread_mutex_unlock(&mx_);
    }
    static void *thread_main(void *self)
    {
        static_cast<BgDl *>(self)->run();
        return nullptr;
    }
    void run()
    {
        int idle = 0;
        for (;;)
        {
            ::usleep(1000 * 1000);
            ::pthread_mutex_lock(&mx_);
            std::vector<Pending> pend = pending_;
            std::vector<std::pair<std::string, int>> cmds;
            cmds.swap(cmds_);
            ::pthread_mutex_unlock(&mx_);
            // il servizio e' vivo? (ogni secondo se c'e' lavoro, altrimenti ogni 5 s)
            std::string out;
            if (!pend.empty() || !cmds.empty() || alive_ || ++idle >= 5)
            {
                idle = 0;
                alive_ = ask("PING", out) && out.rfind("PONG ppdl", 0) == 0;
            }
            if (!alive_ && !pend.empty() && ::time(nullptr) - launched_ > 15)
                launch();
            for (const auto &c : cmds)
                if (alive_)
                    ask(c.first + (c.first == "CLEAR" ? std::string() : " " + std::to_string(c.second)), out);
            for (const Pending &p : pend)
            {
                bool done = false;
                if (alive_)
                {
                    const std::string cmd = "ADD\t" + p.url + "\t" + p.dir + "\t\t" + p.name;
                    done = ask(cmd, out) && out.rfind("OK", 0) == 0;
                    PPL_I("bgdl", "%s -> servizio: %s", p.name.c_str(), done ? "accodato" : out.c_str());
                }
                else if (::time(nullptr) - p.since > 20)
                {
                    // rete di sicurezza: il servizio non risponde, il download resta all'app
                    pp_dl_add_ex(p.url.c_str(), p.dir.c_str(), nullptr, p.name.c_str(), "APP", 1);
                    PPL_W("bgdl", "servizio assente da 20 s: %s scaricato dall'app", p.name.c_str());
                    done = true;
                }
                if (done)
                {
                    ::pthread_mutex_lock(&mx_);
                    for (std::size_t i = 0; i < pending_.size(); ++i)
                        if (pending_[i].tmp_id == p.tmp_id)
                        {
                            pending_.erase(pending_.begin() + static_cast<long>(i));
                            break;
                        }
                    ::pthread_mutex_unlock(&mx_);
                }
            }
            if (alive_ && ask("LIST", out))
                parse_list(out);
            else if (!alive_)
            {
                ::pthread_mutex_lock(&mx_);
                cache_.clear();
                ::pthread_mutex_unlock(&mx_);
            }
        }
    }
};

// v7.13: stessa interfaccia di prima, motore = pp_dl_engine dell'ELF PS Play 3.0
class Downloader
{''')
d = rep(d, '''    void ensure()
    {
        if (!on_)
        {
            pp_dl_engine_init();
            on_ = true;
        }
    }

    int add(const std::string &name, const std::string &url)
    {
        ensure();''', '''    void ensure()
    {
        if (!on_)
        {
            pp_dl_engine_init();
            on_ = true;
            BgDl::get().start(); // v7.78: mostra anche i download del servizio gia' attivo
        }
    }

    int add(const std::string &name, const std::string &url)
    {
        ensure();
        if (BgDl::get().enabled() && BgDl::is_direct(url)) // v7.78: continua ad app chiusa
            return BgDl::get().add(name, url, kDir());''')
for inc in ('#include <fcntl.h>', '#include <poll.h>', '#include <netinet/in.h>', '#include <sys/socket.h>',
            '#include <ctime>', '#include <cctype>', '#include <cstdlib>'):
    if inc not in d:
        d = d.replace('#include <cstring>\n', '#include <cstring>\n' + inc + '\n', 1)
save('src/psplay/download.hpp', d)
print('patch_v778_c_bgdl_client: ok')
