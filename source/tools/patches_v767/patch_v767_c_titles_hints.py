# v7.67 (c): titoli delle pagine e hint della home
#  - via la piccola scritta "psplay://sezione" disegnata subito sotto il titolo grande
#  - titoli sempre a due colori: anche una parola sola si divide a meta' (sul confine di un
#    carattere UTF-8)
#  - home: via "Quadrato Notifiche" e "Triangolo Tab e riquadri"; "R3 Torna al video" solo
#    quando il video e' in PiP
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        const Color acc = accent_or(Color::rgb(0x7ee2a8));
        std::string crumb = "psplay://";
        for (const char *q = section; *q; ++q)
        {
            char c = *q;
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c + 32);
            if (c != ' ')
                crumb += c;
        }
        ui::text(list, fonts.regular, crumb.c_str(), 48, 116, 16, Color::rgb(0x67748c));
        // due toni: spezza sull'ultimo spazio se c'e', altrimenti a meta'
        std::string tt = title;
        std::size_t cut = tt.rfind(' ');
        if (cut == std::string::npos || cut == 0)
            cut = tt.size(); // parola singola: niente doppio tono (evita artefatti)
        else
            ++cut; // lo spazio resta attaccato alla prima meta\'''', '''        const Color acc = accent_or(Color::rgb(0x7ee2a8));
        (void)section; // v7.67: niente piu' "psplay://sezione" sotto il titolo
        // due toni: spezza sull'ultimo spazio se c'e', altrimenti a meta' della parola
        std::string tt = title;
        std::size_t cut = tt.rfind(' ');
        if (cut == std::string::npos || cut == 0)
        {
            cut = (tt.size() + 1) / 2; // v7.67: anche una parola sola ha due colori
            while (cut < tt.size() && (static_cast<unsigned char>(tt[cut]) & 0xC0) == 0x80)
                ++cut; // mai a meta' di un carattere UTF-8
        }
        else
            ++cut; // lo spazio resta attaccato alla prima meta\'''')
s = rep(s, '''        case Page::home:
            add(B::cross, "Apri");
            add(B::square, "Notifiche");
            add(B::triangle, "Tab e riquadri");
            return;''', '''        case Page::home:
            add(B::cross, "Apri");
            if (pip_ && video_.active()) // v7.67: solo con il video in PiP
                add(B::right_stick, T("Back to video", "Torna al video"));
            return;''')
save('src/concepts/psplay.cpp', s)
print('patch_v767_c_titles_hints: ok')
