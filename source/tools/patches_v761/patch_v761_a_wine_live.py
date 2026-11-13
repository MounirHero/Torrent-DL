# v7.61: pagina Wine - i passi di Wine a schermo, aggiornati dal vivo
# Dalla foto della console: la pagina mostrava winerun.log e wine_out.log, ma wine_out.log
# ripete le righe del payload; NON mostrava wine_trace.log, cioe' i passi dentro Wine, che sono
# l'informazione che serve. E si aggiornava solo premendo Triangolo, quindi le righe del
# "battito" (ogni 3 s) potevano non esserci ancora.
#  - riquadro "PASSI DENTRO WINE": ultime 12 righe di wine_trace.log
#  - riquadro "PAYLOAD": ultime 8 righe di winerun.log (battito, crash, uscita)
#  - aggiornamento automatico ogni 2 s finche' si resta sulla pagina (Triangolo lo forza);
#    si attiva da solo dopo un invio riuscito
#  - ogni riquadro indica da quanti secondi il file non cambia: se il battito si ferma lo si vede
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# lettura dei log: funzione dedicata
a = s.index('''        if (input.is_pressed(Action::north)) // ultime righe dei log''')
b = s.index('''            feedback.play(audio::Cue::open, 0.8f);
        }''', a) + len('''            feedback.play(audio::Cue::open, 0.8f);
        }''')
s = s[:a] + '''        if (input.is_pressed(Action::north)) // v7.61: aggiorna subito e attiva la vista dal vivo
        {
            wine_live_ = true;
            wine_reload_logs();
            feedback.play(audio::Cue::open, 0.8f);
        }
        if (wine_live_ && (wine_live_t_ += 1.0f / 60.0f) >= 2.0f) // v7.61: ogni 2 s
        {
            wine_live_t_ = 0.0f;
            wine_reload_logs();
        }''' + s[b:]
s = rep(s, '''    void update_winepc(const InputFrame &input, app::Feedback &feedback)
    {''', '''    // v7.61: ultime n righe di un file, e da quanti secondi non cambia
    static std::string wine_tail_lines(const char *path, int n, long *age_s)
    {
        *age_s = -1;
        struct stat st{};
        if (::stat(psplay::dp(path), &st) == 0)
            *age_s = static_cast<long>(std::time(nullptr) - st.st_mtime);
        std::string body;
        if (FILE *f = std::fopen(psplay::dp(path), "rb"))
        {
            std::fseek(f, 0, SEEK_END);
            const long sz = std::ftell(f);
            const long want = std::min(sz, 6000L);
            std::fseek(f, sz - want, SEEK_SET);
            body.resize(static_cast<std::size_t>(want));
            body.resize(std::fread(&body[0], 1, body.size(), f));
            std::fclose(f);
        }
        std::vector<std::string> lines;
        std::size_t p = 0;
        while (p < body.size())
        {
            const std::size_t e = body.find('\\n', p);
            std::string l = body.substr(p, e == std::string::npos ? std::string::npos : e - p);
            if (!l.empty() && l.back() == '\\r')
                l.pop_back();
            if (!l.empty())
                lines.push_back(l);
            if (e == std::string::npos)
                break;
            p = e + 1;
        }
        std::string out;
        for (std::size_t i = lines.size() > static_cast<std::size_t>(n) ? lines.size() - n : 0; i < lines.size(); ++i)
            out += lines[i] + "\\n";
        return out;
    }
    void wine_reload_logs()
    {
        wine_trace_ = wine_tail_lines("/data/ps_play/logs/wine_trace.log", 12, &wine_trace_age_);
        wine_tail_ = wine_tail_lines("/data/ps_play/logs/winerun.log", 8, &wine_run_age_);
        if (wine_trace_.empty())
            wine_trace_ = T("(no steps yet)", "(nessun passo ancora)");
        if (wine_tail_.empty())
            wine_tail_ = T("(no log yet)", "(nessun log ancora)");
    }

    void update_winepc(const InputFrame &input, app::Feedback &feedback)
    {''')
# dopo un invio riuscito la vista dal vivo si accende da sola
s = rep(s, '''        if (r == "ok")
            wine_note_ = T("Started: Triangle shows the logs", "Avviato: Triangolo mostra i log");''',
        '''        if (r == "ok")
        {
            wine_note_ = T("Started: the logs below update every 2 s", "Avviato: i log qui sotto si aggiornano ogni 2 s");
            wine_live_ = true;
            wine_live_t_ = 2.0f;
        }''')
# disegno: due riquadri
s = rep(s, '''        if (!wine_tail_.empty())
        {
            const Rect box{kMargin, 530, 1824 - kMargin, 400};
            list.rounded_rect(box, 14, Color::rgb(0x0b0e17, 0.9f));
            ui::paragraph(list, fonts.mono, wine_tail_.c_str(), box.x + 18, box.y + 32, 16, box.w - 36, 22,
                          kWhite.with_alpha(0.8f), 16);
        }''', '''        if (wine_live_) // v7.61: passi dentro Wine + payload, aggiornati ogni 2 s
        {
            auto box = [&](float y, float h, const char *title, long age, const std::string &txt, int maxl) {
                const Rect r{kMargin, y, 1824 - kMargin, h};
                list.rounded_rect(r, 14, Color::rgb(0x0b0e17, 0.9f));
                char t[160];
                if (age >= 0)
                    std::snprintf(t, sizeof(t), "%s  \\xC2\\xB7  %s %lds", title, T("unchanged for", "fermo da"), age);
                else
                    std::snprintf(t, sizeof(t), "%s", title);
                ui::text(list, fonts.semibold, t, r.x + 18, r.y + 30, 17, page_accent_, gfx::Align::left, 1.5f);
                ui::paragraph(list, fonts.mono, txt.c_str(), r.x + 18, r.y + 58, 15, r.w - 36, 20,
                              kWhite.with_alpha(0.85f), maxl);
            };
            box(520, 285, T("STEPS INSIDE WINE (wine_trace.log)", "PASSI DENTRO WINE (wine_trace.log)"), wine_trace_age_,
                wine_trace_, 12);
            box(815, 175, T("PAYLOAD (winerun.log)", "PAYLOAD (winerun.log)"), wine_run_age_, wine_tail_, 6);
        }''')
s = rep(s, '''    std::string wine_result_;            // v7.59: esito dell'invio (thread di sfondo)''',
        '''    std::string wine_result_;            // v7.59: esito dell'invio (thread di sfondo)
    std::string wine_trace_;             // v7.61: passi dentro Wine
    long wine_trace_age_ = -1, wine_run_age_ = -1;
    bool wine_live_ = false;
    float wine_live_t_ = 0.0f;''')
# la nota in fondo: Triangolo
s = rep(s, '''T("Cross: start Wine (creates the prefix)  \\xC2\\xB7  Square: command prompt  \\xC2\\xB7  Triangle: show logs",
                                         "Croce: avvia Wine (crea il prefisso)  \\xC2\\xB7  Quadrato: prompt dei comandi  \\xC2\\xB7  Triangolo: mostra i log")''',
        '''T("Cross: start Wine (creates the prefix)  \\xC2\\xB7  Square: command prompt  \\xC2\\xB7  Triangle: live logs",
                                         "Croce: avvia Wine (crea il prefisso)  \\xC2\\xB7  Quadrato: prompt dei comandi  \\xC2\\xB7  Triangolo: log dal vivo")''')
save('src/concepts/psplay.cpp', s)
print('patch_v761_a_wine_live: ok')
