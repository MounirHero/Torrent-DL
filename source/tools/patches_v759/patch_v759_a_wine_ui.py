# v7.59: pagina Wine - l'app non si blocca piu', nuova icona, nomi delle pagine nei log
#
# 1) Blocco di 5 minuti: il log mostra "MAIN THREAD BLOCCATO ... connect:127.0.0.1" e poi
#    "frame lento: 301112 ms ... wine_send: FALLITO". L'invio del payload a elfldr avveniva sul
#    thread dell'interfaccia; il timeout era per singola scrittura, non per l'intero invio, e
#    con elfldr occupato (probabilmente da un Wine precedente rimasto bloccato) l'app restava
#    ferma 5 minuti. Ora:
#     - l'invio gira su un thread di sfondo con una SCADENZA TOTALE di 15 s (connessione 3 s);
#     - durante l'invio la pagina mostra "invio in corso" e ignora nuovi Croce/Quadrato;
#     - se il "battito" del payload ha scritto negli ultimi 8 s, un Wine e' ancora vivo: l'app
#       non invia e dice di riavviare la console;
#     - se elfldr non risponde entro la scadenza, lo stesso consiglio.
#    Anche Croce nella pagina Sviluppatore usa ora questo invio.
#
# 2) Icona del tile: quella fornita dall'utente (quattro finestre ondulate), ridotta a 256x256
#    con gli stessi margini delle altre icone, piu' la variante monocromatica bianca per i
#    temi colorati (assets/icons/wine.jpg, assets/icons/mono/wine.jpg).
#
# 3) Nomi e descrizioni delle pagine nei log sfalsati di uno dalla v7.51: la pagina Wine era
#    stata aggiunta all'elenco delle pagine ma non alle tabelle di nomi e descrizioni, quindi nei
#    log compariva come "stub" (lo mostra il log della v7.58). La tabella dei nomi risulta gia'
#    corretta nel sorgente; quella delle descrizioni no. Aggiunta la voce e un controllo che le
#    due tabelle abbiano la stessa lunghezza.
#
# 4) Cataloghi ritirati: venivano ancora ricopiati all'avvio (e subito cancellati). Ora la
#    copia iniziale li salta.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

shutil.copyfile(os.path.join(HERE, 'wine.jpg'), os.path.join(ROOT, 'assets/icons/wine.jpg'))
shutil.copyfile(os.path.join(HERE, 'wine_mono.jpg'), os.path.join(ROOT, 'assets/icons/mono/wine.jpg'))

s = load('src/concepts/psplay.cpp')

# ---- 3) nomi e descrizioni delle pagine
# La tabella dei nomi puo' gia' contenere "winepc" (modificata fuori da queste patch): in quel
# caso si lascia com'e'. La tabella delle descrizioni (kPageElf) invece ne era priva, e restava
# sfalsata di uno dalla pagina Wine in poi: si aggiunge la voce e un controllo automatico.
if '"devtools", "winepc"' not in s:
    s = rep(s, '''"devtools", "stub",''', '''"devtools", "winepc", "stub",''')
    s = s.replace('''== 36, "kPageNames fuori sync con Page");''', '''== 37, "kPageNames fuori sync con Page");''')
s = rep(s, '''        "SCREEN_DEVELOPER_TOOLS",
        "(pagina segnaposto)",''', '''        "SCREEN_DEVELOPER_TOOLS",
        "(Wine: programmi Windows)", // v7.59: mancava, descrizioni sfalsate dalla v7.51
        "(pagina segnaposto)",''')
s = rep(s, '''inline const char *page_name(Page pg)''', '''static_assert(sizeof(kPageElf) / sizeof(kPageElf[0]) == sizeof(kPageNames) / sizeof(kPageNames[0]),
              "kPageElf e kPageNames devono avere lo stesso numero di voci"); // v7.59
inline const char *page_name(Page pg)''')

# ---- 2) icona
s = rep(s, '''            "pkg", "settings", "payload"};''', '''            "pkg", "settings", "wine"};''')

# ---- 4) copia iniziale dei cataloghi: salta quelli ritirati
s = rep(s, '''                if (!has_ext(fn, {"json"}))
                    continue;
                const std::string dst = dst_dir + "/" + fn;''', '''                if (!has_ext(fn, {"json"}))
                    continue;
                {   // v7.59: i cataloghi ritirati non si ricopiano piu'
                    std::string lfn = fn;
                    for (char &ch : lfn)
                        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    if (lfn.find("dlps") != std::string::npos || lfn.find("pippo") != std::string::npos ||
                        lfn == "ps4-superpsx.json")
                        continue;
                }
                const std::string dst = dst_dir + "/" + fn;''')

# ---- 1) invio in background con scadenza totale
a = s.index('''    void wine_send(const char *exe, app::Feedback &feedback)''')
b = s.index('''    void update_winepc(const InputFrame &input, app::Feedback &feedback)''')
s = s[:a] + '''    // v7.59: invio del payload a elfldr con SCADENZA TOTALE (non per singola scrittura).
    // Restituisce "ok", "connect" (elfldr non accetta) o "timeout" (accetta ma non legge).
    static std::string wine_push_elf(const std::string &path, int total_sec)
    {
        std::string data;
        if (FILE *f = std::fopen(path.c_str(), "rb"))
        {
            char buf[16384];
            std::size_t n;
            while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
                data.append(buf, n);
            std::fclose(f);
        }
        if (data.empty())
            return "file";
        const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0)
            return "connect";
        ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
        sockaddr_in sa{};
#ifdef __PROSPERO__
        sa.sin_len = sizeof(sa);
#endif
        sa.sin_family = AF_INET;
        sa.sin_port = htons(9021);
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        const auto t0 = std::chrono::steady_clock::now();
        auto left_ms = [&]() {
            const long el = static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0).count());
            return std::max(0L, total_sec * 1000L - el);
        };
        if (::connect(fd, reinterpret_cast<sockaddr *>(&sa), sizeof(sa)) != 0 && errno != EINPROGRESS)
        {
            ::close(fd);
            return "connect";
        }
        pollfd pc{fd, POLLOUT, 0};
        if (::poll(&pc, 1, 3000) <= 0)
        {
            ::close(fd);
            return "connect";
        }
        int soerr = 0;
        socklen_t sl = sizeof(soerr);
        ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl);
        if (soerr != 0)
        {
            ::close(fd);
            return "connect";
        }
        std::size_t off = 0;
        while (off < data.size())
        {
            const long lm = left_ms();
            if (lm <= 0)
            {
                ::close(fd);
                return "timeout";
            }
            pollfd pw{fd, POLLOUT, 0};
            if (::poll(&pw, 1, static_cast<int>(std::min(lm, 1000L))) <= 0)
                continue;
            const ssize_t w = ::send(fd, data.data() + off, data.size() - off, 0);
            if (w > 0)
                off += static_cast<std::size_t>(w);
            else if (w < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
            {
                ::close(fd);
                return "timeout";
            }
        }
        ::shutdown(fd, SHUT_WR);
        ::close(fd);
        return "ok";
    }
    struct WineJob
    {
        PsPlay *self;
        std::string elf, label;
    };
    static void *wine_send_worker(void *arg)
    {
        WineJob *j = static_cast<WineJob *>(arg);
        const std::string r = wine_push_elf(j->elf, 15);
        PPL_I("wine", "avvio %s -> elfldr :9021: %s", j->label.c_str(), r.c_str());
        ::pthread_mutex_lock(&j->self->gd_mx_);
        j->self->wine_result_ = r;
        ::pthread_mutex_unlock(&j->self->gd_mx_);
        j->self->wine_busy_ = false;
        delete j;
        return nullptr;
    }
    // un Wine precedente e' ancora vivo se il suo "battito" ha scritto da poco
    static bool wine_still_running()
    {
        struct stat st{};
        if (::stat(psplay::dp("/data/ps_play/logs/winerun.log"), &st) != 0)
            return false;
        return std::time(nullptr) - st.st_mtime < 8;
    }
    void wine_send(const char *exe, app::Feedback &feedback)
    {
        if (wine_busy_)
        {
            wine_note_ = T("Already sending, please wait", "Invio gia' in corso, attendi");
            return;
        }
        if (!wine_installed())
        {
            wine_note_ = T("Copy the wine folder to /data/ps_play/wine first",
                           "Copia prima la cartella wine in /data/ps_play/wine");
            feedback.play(audio::Cue::error, 0.8f);
            return;
        }
        if (wine_still_running())
        {
            wine_note_ = T("Wine from a previous start is still running: restart the console, then try again",
                           "Un Wine avviato prima e' ancora in esecuzione: riavvia la console e riprova");
            feedback.play(audio::Cue::error, 0.8f);
            return;
        }
        if (exe && *exe)
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/wine/run.txt"), "wb"))
            {
                std::fprintf(f, "%s\\n", exe);
                std::fclose(f);
            }
        std::string elf;
        for (const char *p : {"/app0/assets/payloads/winerun.elf", "/data/ps_play/winerun.elf",
                              "/mnt/usb0/winerun.elf"})
            if (::access(p, R_OK) == 0)
            {
                elf = p;
                break;
            }
        if (elf.empty())
        {
            wine_note_ = T("winerun.elf not found", "winerun.elf non trovato");
            feedback.play(audio::Cue::error, 0.8f);
            return;
        }
        wine_busy_ = true;
        wine_note_ = T("Sending Wine to elfldr...", "Invio di Wine a elfldr...");
        if (!psplay::spawn_worker("wine_send", &PsPlay::wine_send_worker,
                                  new WineJob{this, elf, (exe && *exe) ? exe : "wineboot"}))
        {
            wine_busy_ = false;
            wine_note_ = T("Could not start the send", "Impossibile avviare l'invio");
        }
        feedback.play(audio::Cue::open, 0.9f);
    }
    // risultato dell'invio, raccolto dal thread dell'interfaccia
    void wine_poll_result()
    {
        std::string r;
        ::pthread_mutex_lock(&gd_mx_);
        r.swap(wine_result_);
        ::pthread_mutex_unlock(&gd_mx_);
        if (r.empty())
            return;
        if (r == "ok")
            wine_note_ = T("Started: Triangle shows the logs", "Avviato: Triangolo mostra i log");
        else if (r == "connect")
            wine_note_ = T("elfldr is not listening on :9021", "elfldr non e' in ascolto su :9021");
        else if (r == "timeout")
            wine_note_ = T("elfldr did not respond in 15 s: a previous Wine may be stuck, restart the console",
                           "elfldr non ha risposto in 15 s: un Wine precedente potrebbe essere bloccato, riavvia la console");
        else
            wine_note_ = T("Send failed", "Invio non riuscito");
    }
''' + s[b:]
s = rep(s, '''    void update_winepc(const InputFrame &input, app::Feedback &feedback)
    {''', '''    void update_winepc(const InputFrame &input, app::Feedback &feedback)
    {
        wine_poll_result(); // v7.59''')
s = rep(s, '''    std::string wine_note_, wine_tail_; // v7.51''', '''    std::string wine_note_, wine_tail_; // v7.51
    std::string wine_result_;            // v7.59: esito dell'invio (thread di sfondo)
    std::atomic<bool> wine_busy_{false}; // v7.59''')

# Sviluppatore: Croce usa lo stesso invio, mai piu' sul thread dell'interfaccia
a = s.index('''        if (input.is_pressed(Action::confirm)) // v7.49: avvio di Wine''')
b = s.index('''        if (input.is_pressed(Action::menu)) // v7.47: diagnosi dell'architettura di Wine (tappa 3)''')
s = s[:a] + '''        wine_poll_result(); // v7.59
        if (input.is_pressed(Action::confirm)) // v7.49 / v7.59: avvio di Wine, invio in sfondo
        {
            wine_send("", feedback);
            diag_banner_ = wine_note_;
            diag_banner_t_ = 6.0f;
        }
''' + s[b:]
save('src/concepts/psplay.cpp', s)
print('patch_v759_a_wine_ui: ok')
