# v8.10 (c): installation check + "What's new"
# Installation check: an install that replaced only some files left an old ppdl.elf behind
# (the v8.03 service loop). Now:
#  - the build writes assets/app_version.txt (the app's own version string)
#  - at start, a background check compares it with the running app and verifies that every
#    file listed in assets/manifest.txt exists with the expected size
#  - if something is off, a panel explains it and asks to copy the whole PSPL47000 folder
# What's new: the build ships assets/whatsnew.txt (this version's changelog); the first start
# after an update shows it once (last seen version in /data/ps_play/config/last_version.txt).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# logger: expose the version string (single source of truth, bumped by the version patch)
h = load('src/psplay/plog.hpp')
h = rep(h, 'void init(const char *app_version);          // primissima riga del costruttore',
        'void init(const char *app_version);          // primissima riga del costruttore\n'
        'const char *app_version();                   // v8.10: the string given to init()')
save('src/psplay/plog.hpp', h)
p = load('src/psplay/plog.cpp')
p = rep(p, 'void init(const char *app_version)\n', 'const char *app_version() { return g_version; } // v8.10\n\nvoid init(const char *app_version)\n')
save('src/psplay/plog.cpp', p)

b = load('tools/build.sh')
b = rep(b, '''# v8.10: function names for crash logs''', '''# v8.10: the app's version string (installation check) and this version's changelog
grep -o 'log::init("PS Play Native GL v[0-9.]*")' "$root/src/concepts/psplay.cpp" |
    sed 's/.*init("//; s/")$//' > "$app/assets/app_version.txt"
# v8.10: function names for crash logs''')
save('tools/build.sh', b)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''    bool logqr_open_ = false; int logqr_row_ = 0; // v8.10''', r'''    bool logqr_open_ = false; int logqr_row_ = 0; // v8.10
    // v8.10: info panel (installation warning, What's new)
    bool info_open_ = false;
    std::string info_title_, info_body_;
    std::mutex info_mx_;
    std::string info_pending_title_, info_pending_body_;
    bool startup_checked_ = false;
    void startup_checks()
    {
        if (startup_checked_ || clock_ < 3.0) return;
        startup_checked_ = true;
        std::thread([this] {
            std::string problems;
            int bad = 0;
            // 1) the package's assets come from this same version?
            std::string pkg_ver;
            if (FILE *f = std::fopen("/app0/assets/app_version.txt", "rb"))
            {
                char b[128] = {0};
                if (std::fgets(b, sizeof(b), f)) pkg_ver = b;
                std::fclose(f);
                while (!pkg_ver.empty() && (pkg_ver.back() == '\n' || pkg_ver.back() == '\r')) pkg_ver.pop_back();
            }
            const std::string me = psplay::log::app_version();
            if (pkg_ver != me)
            {
                problems += std::string(T("App files: ", "File dell'app: ")) +
                            (pkg_ver.empty() ? std::string(T("missing version file", "file di versione assente")) : pkg_ver) +
                            T(", app: ", ", app: ") + me + "\n";
                ++bad;
            }
            // 2) every listed asset present with the expected size?
            int missing = 0, wrong = 0;
            std::string first;
            if (FILE *f = std::fopen("/app0/assets/manifest.txt", "rb"))
            {
                char line[600];
                while (std::fgets(line, sizeof(line), f))
                {
                    char *bar = std::strrchr(line, '|');
                    if (!bar) continue;
                    *bar = 0;
                    const long long want = std::atoll(bar + 1);
                    const std::string fp = std::string("/app0/assets/") + line;
                    struct stat st {};
                    if (::stat(fp.c_str(), &st) != 0) { ++missing; if (first.empty()) first = line; }
                    else if (static_cast<long long>(st.st_size) != want) { ++wrong; if (first.empty()) first = line; }
                }
                std::fclose(f);
            }
            if (missing || wrong)
            {
                char row[300];
                std::snprintf(row, sizeof(row), "%s%d, %s%d (%s %s)\n", T("Missing files: ", "File mancanti: "), missing,
                              T("different size: ", "dimensione diversa: "), wrong, T("e.g.", "es."), first.c_str());
                problems += row;
                ++bad;
            }
            PPL_I("install", "check: %s", bad ? problems.c_str() : "ok");
            std::lock_guard<std::mutex> lk(info_mx_);
            if (bad)
            {
                info_pending_title_ = T("Installation incomplete", "Installazione incompleta");
                info_pending_body_ = problems + T("\nSome files come from an older version. Delete the PSPL47000 folder on the "
                                                  "console and copy the new one in full: copying only some files leaves "
                                                  "old parts behind (for example the background download service).",
                                                  "\nAlcuni file vengono da una versione precedente. Cancella la cartella "
                                                  "PSPL47000 sulla console e copia quella nuova per intero: copiando solo "
                                                  "alcuni file restano parti vecchie (per esempio il servizio dei download).");
                return;
            }
            // 3) first start after an update: What's new
            const char *lv = psplay::dp("/data/ps_play/config/last_version.txt");
            std::string last;
            if (FILE *f = std::fopen(lv, "rb"))
            {
                char b[128] = {0};
                if (std::fgets(b, sizeof(b), f)) last = b;
                std::fclose(f);
                while (!last.empty() && (last.back() == '\n' || last.back() == '\r')) last.pop_back();
            }
            if (last != me)
            {
                std::string notes;
                if (FILE *f = std::fopen("/app0/assets/whatsnew.txt", "rb"))
                {
                    char b[4096];
                    std::size_t r;
                    while ((r = std::fread(b, 1, sizeof(b), f)) > 0 && notes.size() < 6000) notes.append(b, r);
                    std::fclose(f);
                }
                ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
                if (FILE *f = std::fopen(lv, "wb")) { std::fprintf(f, "%s\n", me.c_str()); std::fclose(f); }
                if (!notes.empty())
                {
                    info_pending_title_ = std::string(T("What's new in ", "Novita' di ")) + me;
                    info_pending_body_ = notes;
                }
            }
        }).detach();
    }
    void info_poll()
    {
        std::lock_guard<std::mutex> lk(info_mx_);
        if (info_pending_title_.empty() || info_open_) return;
        info_title_.swap(info_pending_title_);
        info_body_.swap(info_pending_body_);
        info_pending_title_.clear();
        info_pending_body_.clear();
        info_open_ = true;
        info_scroll_ = 0;
    }
    int info_scroll_ = 0;
    void draw_info_panel(gfx::DrawList &list) const
    {
        if (!info_open_) return;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x02040a, 0.82f));
        const Rect card{300, 120, 1320, 840};
        list.shadow({card.x, card.y + 14, card.w, card.h}, 30, 40, Color::rgb(0x000000, 0.6f));
        list.rounded_rect(card, 30, Color::rgb(0x0f1218, 0.98f));
        list.bordered_rect(card, 30, Color::rgb(0x000000, 0.0f), 2, page_accent_.with_alpha(0.6f));
        ui::text(list, fonts.display, info_title_.c_str(), card.x + 60, card.y + 84, 40, kWhite);
        // body: one paragraph per line, markdown markers removed, scrollable by line
        std::vector<std::string> lines;
        std::size_t at = 0;
        while (at < info_body_.size())
        {
            const std::size_t nl = info_body_.find('\n', at);
            std::string l = info_body_.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
            at = nl == std::string::npos ? info_body_.size() : nl + 1;
            while (!l.empty() && (l[0] == '#' || l[0] == ' ')) l.erase(l.begin());
            std::string clean;
            for (char c : l) if (c != '`' && c != '*') clean.push_back(c);
            lines.push_back(clean);
        }
        float y = card.y + 150;
        for (int i = std::clamp(info_scroll_, 0, std::max(0, static_cast<int>(lines.size()) - 1));
             i < static_cast<int>(lines.size()) && y < card.y + card.h - 90; ++i)
        {
            if (lines[static_cast<std::size_t>(i)].empty()) { y += 14; continue; }
            // paragraph() returns the baseline after the last line drawn
            y = ui::paragraph(list, fonts.regular, lines[static_cast<std::size_t>(i)],
                              card.x + 60, y, 22, card.w - 120, 31, kWhite.with_alpha(0.82f), 6) + 6;
        }
        draw_hint_line(list, fonts.regular,
                       T("Up/Down: scroll  \xC2\xB7  Cross: close", "Su/Giu': scorri  \xC2\xB7  Croce: chiudi"),
                       card.cx(), card.y + card.h - 34, 20, kWhite.with_alpha(0.55f), gfx::Align::center);
    }''')
# input: the info panel takes priority
s = rep(s, '''        if (msg_show_) // v7.42: avviso in primo piano''', '''        if (info_open_) // v8.10: installation warning / What's new
        {
            if (input.nav == Direction::down) ++info_scroll_;
            if (input.nav == Direction::up && info_scroll_ > 0) --info_scroll_;
            if (input.is_pressed(Action::confirm) || input.is_pressed(Action::back))
            {
                info_open_ = false;
                page_ate_back_ = input.is_pressed(Action::back);
                feedback.play(audio::Cue::modal_close, 0.8f);
            }
            return;
        }
        if (msg_show_) // v7.42: avviso in primo piano''')
# tick + draw
s = rep(s, '''        probe_tick();      // v8.04: esiti del controllo dei link''',
        '''        probe_tick();      // v8.04: esiti del controllo dei link
        startup_checks();  // v8.10: installation check and What's new
        info_poll();''')
s = rep(s, '''        draw_message(frame.overlay); // v7.42''', '''        draw_message(frame.overlay); // v7.42
        draw_info_panel(frame.overlay); // v8.10''')
save('src/concepts/psplay.cpp', s)
print('patch_v810_c_install_whatsnew: ok')
