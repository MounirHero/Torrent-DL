# v7.88 (a): avvio giochi con ritorno automatico
# Prima di avviare un gioco, PS Play scrive il suo Title ID in /data/ps_play/relaunch.txt e
# avvia il servizio pprelaunch (payload separato via elfldr). Il servizio aspetta che il
# gioco compaia e poi che sparisca tra i processi, e allora rilancia PS Play. Senza un
# processo esterno sarebbe impossibile: mentre il gioco gira, PS Play e' sospeso dal sistema.
# Interruttore in Impostazioni > Generale > "Torna a PS Play dopo un gioco" (predefinito: attivo).
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# payload nel pacchetto + sorgenti
os.makedirs(os.path.join(ROOT, 'assets/payloads'), exist_ok=True)
shutil.copyfile(os.path.join(HERE, 'files', 'pprelaunch.elf'), os.path.join(ROOT, 'assets/payloads/pprelaunch.elf'))
os.makedirs(os.path.join(ROOT, 'tools/pprelaunch'), exist_ok=True)
shutil.copyfile(os.path.join(HERE, 'files', 'pprelaunch_main.c'), os.path.join(ROOT, 'tools/pprelaunch/pprelaunch_main.c'))

s = load('src/concepts/psplay.cpp')
# gd_launch: prima di avviare, se l'opzione e' attiva, arma il ritorno automatico
s = rep(s, '''    bool gd_launch(const std::string &tid)
    {
        using psplay::pkg_detail::sceKernelDlsym;''', '''    int relaunch_on_ = 1; // v7.88: torna a PS Play dopo un gioco (predefinito: attivo)
    void relaunch_arm(const std::string &tid)
    {
        if (!relaunch_on_)
            return;
        ::mkdir(psplay::dp("/data/ps_play"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/relaunch.txt"), "wb"))
        {
            std::fprintf(f, "%s\\n", tid.c_str());
            std::fclose(f);
        }
        // avvia il servizio pprelaunch (come ppdl: payload a elfldr :9021)
        FILE *e = std::fopen("/app0/assets/payloads/pprelaunch.elf", "rb");
        if (!e)
            return;
        std::vector<char> elf;
        char b[65536]; std::size_t r;
        while ((r = std::fread(b, 1, sizeof(b), e)) > 0)
            elf.insert(elf.end(), b, b + r);
        std::fclose(e);
        const int s = ::socket(AF_INET, SOCK_STREAM, 0);
        if (s < 0) return;
        sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(9021);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::connect(s, reinterpret_cast<sockaddr *>(&a), sizeof(a)) == 0)
        {
            std::size_t off = 0;
            while (off < elf.size())
            {
                const ssize_t w = ::send(s, elf.data() + off, elf.size() - off, MSG_NOSIGNAL);
                if (w <= 0) break;
                off += static_cast<std::size_t>(w);
            }
        }
        ::close(s);
        PPL_I("gametools", "ritorno automatico armato per %s", tid.c_str());
    }
    bool gd_launch(const std::string &tid)
    {
        relaunch_arm(tid); // v7.88: arma il ritorno prima di avviare
        using psplay::pkg_detail::sceKernelDlsym;''')
# carica l'impostazione
s = rep(s, '''        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/plauto.txt"), "rb"))''', '''        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/relaunch.txt.cfg"), "rb"))
        {
            int v = 1;
            if (std::fscanf(f, "%d", &v) == 1) relaunch_on_ = v;
            std::fclose(f);
        }
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/plauto.txt"), "rb"))''')
# riga nelle impostazioni (gruppo Generale) e salvataggio
s = rep(s, '''            {T("Simultaneous downloads", "Download simultanei"), &dl_parallel_, 1, 6, nullptr}, // v7.40''',
        '''            {T("Simultaneous downloads", "Download simultanei"), &dl_parallel_, 1, 6, nullptr}, // v7.40
            {T("Return to PS Play after a game", "Torna a PS Play dopo un gioco"), &relaunch_on_, 0, 1, kOnOff}, // v7.88''')
save('src/concepts/psplay.cpp', s)
print('patch_v788_a_relaunch: ok')
