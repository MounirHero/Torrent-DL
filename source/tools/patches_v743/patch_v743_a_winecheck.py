# v7.43: diagnosi "Wine su PS5" (primo passo del porting di Wine/Proton nell'app)
# src/ppcore/pp_winecheck.c: prove sulla console delle condizioni da cui dipende il porting
#  - memoria eseguibile con l'API JIT (sceKernelJitCreateSharedMemory + alias RW/RX): scrive
#    una funzione x86-64 e la ESEGUE; e' il meccanismo del caricatore di eseguibili Windows
#  - mmap(PROT_EXEC) e mprotect(+X); riserve da 1 e 4 GB; memoria sotto i 4 GB (programmi a
#    32 bit); memoria di sistema disponibile
#  - ogni prova e' protetta da un marcatore: se fa chiudere l'app, al riavvio viene saltata
#  - si avvia dalla pagina Sviluppatore con R3 (log con tag [winecheck])
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

shutil.copyfile(os.path.join(HERE, 'pp_winecheck.c'), os.path.join(ROOT, 'src/ppcore/pp_winecheck.c'))
s = load('src/concepts/psplay.cpp')
s = rep(s, '''extern "C" int pp_sysbrowser_open(const char *url);      // v7.42''', '''extern "C" int pp_sysbrowser_open(const char *url);      // v7.42
extern "C" void pp_winecheck_run(void);                  // v7.43''')
s = rep(s, '''    void update_devtools(const InputFrame &input, app::Feedback &feedback)
    {
        using psplay::log::Level;''', '''    void update_devtools(const InputFrame &input, app::Feedback &feedback)
    {
        using psplay::log::Level;
        if (input.is_pressed(Action::r3)) // v7.43: diagnosi "Wine su PS5"
        {
            psplay::spawn_worker("winecheck", &PsPlay::winecheck_worker, nullptr);
            diag_banner_ = T("Wine probe running: see the log ([winecheck])",
                             "Diagnosi Wine in corso: vedi il log ([winecheck])");
            diag_banner_t_ = 4.0f;
            feedback.play(audio::Cue::open, 0.9f);
        }''')
s = rep(s, '''    // ---------------- v7.42: browser ----------------''', '''    static void *winecheck_worker(void *) // v7.43
    {
        pp_winecheck_run();
        return nullptr;
    }

    // ---------------- v7.42: browser ----------------''')
save('src/concepts/psplay.cpp', s)

# suggerimento nella pagina Sviluppatore
d = load('src/concepts/psplay.cpp')
d = rep(d, '''        if (page_ == Page::emulators && !hh_open_ && !ec_open_) // v7.41
            add(B::options, T("Controls", "Comandi"));''', '''        if (page_ == Page::emulators && !hh_open_ && !ec_open_) // v7.41
            add(B::options, T("Controls", "Comandi"));
        if (page_ == Page::devtools) // v7.43
            add(B::right_stick, T("Wine probe", "Diagnosi Wine"));''')
save('src/concepts/psplay.cpp', d)
print('patch_v743_a_winecheck: ok')
