# v8.35 (a): themes (idea 70)
# A theme bundles the look: accent colour, animated background, wallpaper mode and wallpaper image.
#  - Settings > Customization > Theme (setting 73): a list of ready themes (Default, Ocean, Midnight,
#    Synthwave, Forest, Sunset, Gamer, Colour-blind) plus the user's themes. Cross applies it at once.
#  - Settings > Customization > Save current as theme (setting 74): writes the current look to
#    /data/ps_play/themes/my_theme_N.theme. Theme files can be copied to/from USB or other consoles.
#    Format: one "key=value" per line - accent, anim, wallmode, wallpaper, name.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# settings rows 73-74 (end of table), group, labels, actions
s = rep(s, '''            {T("Show hidden tiles", "Mostra riquadri nascosti"), &tool_row_, 0, 0, kJbNames},          // v8.26''',
        '''            {T("Show hidden tiles", "Mostra riquadri nascosti"), &tool_row_, 0, 0, kJbNames},          // v8.26
            {T("Theme", "Tema"), &tool_row_, 0, 0, kJbNames},                                         // v8.35
            {T("Save current as theme", "Salva l'aspetto come tema"), &tool_row_, 0, 0, kJbNames},     // v8.35''')
s = rep(s, '''            {31, 52, 36, 37, 38, 39, 40, 41, 42, 51, -1},   // personalizzazione (v8.02: voci nuove in coda)''',
        '''            {73, 74, 31, 52, 36, 37, 38, 39, 40, 41, 42, 51, -1},   // personalizzazione (v8.35: + themes)''')
s = rep(s, '''        Row rows[73]; // v8.10..v8.23 + v8.26: show hidden tiles''', '''        Row rows[75]; // v8.10..v8.26 + v8.35: themes''')
s = rep(s, '''        rows[72] = {T("Show hidden tiles", "Mostra riquadri nascosti"), ""}; // v8.26''', '''        rows[73] = {T("Theme", "Tema"), ""}; // v8.35
        std::snprintf(rows[73].value, 32, "%s", theme_name_.empty() ? T("Choose", "Scegli") : theme_name_.c_str());
        rows[74] = {T("Save current as theme", "Salva l'aspetto come tema"), ""};
        std::snprintf(rows[74].value, 32, "%s", T("Save", "Salva"));
        rows[72] = {T("Show hidden tiles", "Mostra riquadri nascosti"), ""}; // v8.26''')
s = rep(s, '''            else if (settings_sel_ == 72)                              // v8.26: show hidden tiles''', '''            else if (settings_sel_ == 73) themes_open(feedback);      // v8.35: themes
            else if (settings_sel_ == 74) theme_save_current(feedback);
            else if (settings_sel_ == 72)                              // v8.26: show hidden tiles''')
# the tool panel: kind 4 = themes, Cross applies
s = rep(s, '''    void tool_update(const InputFrame &input, app::Feedback &feedback)
    {
        PP_TRACE("PsPlay::tool_update"); // v8.30: flight recorder
        page_ate_back_ = true;
        if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm))''', '''    void tool_update(const InputFrame &input, app::Feedback &feedback)
    {
        PP_TRACE("PsPlay::tool_update"); // v8.30: flight recorder
        page_ate_back_ = true;
        if (tool_kind_ == 4 && input.is_pressed(Action::confirm)) // v8.35: apply the selected theme
        {
            std::string path;
            {
                std::lock_guard<std::mutex> lk(tool_mx_);
                if (tool_sel_ >= 0 && tool_sel_ < static_cast<int>(tool_items_.size()))
                    path = tool_items_[static_cast<std::size_t>(tool_sel_)].path;
            }
            theme_apply(path, feedback);
            return;
        }
        if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm))''')
s = rep(s, '''                                       : tool_kind_ == 3 ? T("Your stats", "Le tue statistiche")''',
        '''                                       : tool_kind_ == 3 ? T("Your stats", "Le tue statistiche")
                                       : tool_kind_ == 4 ? T("Themes", "Temi")''')
s = rep(s, '''                       tool_kind_ == 1 ? T("Up/Down: choose  \\xC2\\xB7  Square: delete file  \\xC2\\xB7  Circle: close",''',
        '''                       tool_kind_ == 4 ? T("Up/Down: choose  \\xC2\\xB7  X: apply  \\xC2\\xB7  Circle: close",
                                           "Su/Giu: scegli  \\xC2\\xB7  X: applica  \\xC2\\xB7  Cerchio: chiudi") :
                       tool_kind_ == 1 ? T("Up/Down: choose  \\xC2\\xB7  Square: delete file  \\xC2\\xB7  Circle: close",''')
impl = r'''    // ================= v8.35: themes =================
    std::string theme_name_;
    struct ThemePreset { const char *name; int accent, anim, wallmode; };
    static const ThemePreset *theme_presets(int &n)
    {
        // accents: 0 Auto, 3 Spotify green, 7 Orange, 8 Pink, 10 Cyan, 13 Indigo, 16 Black, 17 Okabe blue
        // backgrounds: 0 Aurora, 1 Waves, 2 Stars, 3 Bokeh, 4 Synthwave, 5 Dots, 6 Vista, 7 Last game
        static const ThemePreset k[] = {{"Default", 0, 0, 1},   {"Ocean", 10, 1, 1},  {"Midnight", 16, 2, 0},
                                        {"Synthwave", 8, 4, 0}, {"Forest", 3, 3, 1},  {"Sunset", 7, 6, 1},
                                        {"Gamer", 13, 7, 0},    {"Colour-blind", 17, 5, 1}};
        n = static_cast<int>(sizeof(k) / sizeof(k[0]));
        return k;
    }
    void themes_open(app::Feedback &feedback)
    {
        tool_open_ = true;
        tool_kind_ = 4;
        tool_sel_ = 0;
        tool_state_.store(2);
        std::vector<ToolItem> v;
        int n = 0;
        const ThemePreset *pr = theme_presets(n);
        for (int i = 0; i < n; ++i)
            v.push_back({std::string(pr[i].name) + (theme_name_ == pr[i].name ? "   \xE2\x9C\x93" : ""), std::string("preset:") + pr[i].name, false});
        const std::string dir = psplay::dp("/data/ps_play/themes");
        std::vector<std::string> files;
        if (DIR *d = ::opendir(dir.c_str()))
        {
            while (dirent *e = ::readdir(d))
                if (has_ext(e->d_name, {"theme"})) files.push_back(dir + "/" + e->d_name);
            ::closedir(d);
        }
        std::sort(files.begin(), files.end());
        for (const auto &f : files)
        {
            std::string nm = f.substr(f.rfind('/') + 1);
            nm.erase(nm.rfind('.'));
            v.push_back({std::string(T("Yours: ", "Tuo: ")) + nm + (theme_name_ == nm ? "   \xE2\x9C\x93" : ""), f, true});
        }
        {
            std::lock_guard<std::mutex> lk(tool_mx_);
            tool_items_ = v;
        }
        feedback.play(audio::Cue::modal_open, 0.85f);
    }
    void theme_persist()
    {
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/accent.txt"), "wb")) { std::fprintf(f, "%d\n", accent_idx_); std::fclose(f); }
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/extras2.cfg"), "wb")) { std::fprintf(f, "%d\n", anim_bg_); std::fclose(f); }
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/wallmode.txt"), "wb")) { std::fprintf(f, "%d\n", wall_mode_); std::fclose(f); }
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/wallpaper.txt"), "wb")) { std::fprintf(f, "%s\n", wallpaper_path_.c_str()); std::fclose(f); }
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/theme_name.txt"), "wb")) { std::fprintf(f, "%s\n", theme_name_.c_str()); std::fclose(f); }
    }
    void theme_apply(const std::string &id, app::Feedback &feedback)
    {
        if (id.rfind("preset:", 0) == 0)
        {
            int n = 0;
            const ThemePreset *pr = theme_presets(n);
            for (int i = 0; i < n; ++i)
                if (id.compare(7, std::string::npos, pr[i].name) == 0)
                {
                    accent_idx_ = pr[i].accent;
                    anim_bg_ = pr[i].anim;
                    wall_mode_ = pr[i].wallmode;
                    theme_name_ = pr[i].name;
                }
        }
        else if (FILE *f = std::fopen(id.c_str(), "rb"))
        {
            char ln[600];
            while (std::fgets(ln, sizeof(ln), f))
            {
                ln[std::strcspn(ln, "\r\n")] = 0;
                const char *eq = std::strchr(ln, '=');
                if (!eq) continue;
                const std::string k(ln, static_cast<std::size_t>(eq - ln)), val = eq + 1;
                if (k == "accent") accent_idx_ = std::clamp(std::atoi(val.c_str()), 0, kAccN - 1);
                else if (k == "anim") anim_bg_ = std::clamp(std::atoi(val.c_str()), 0, 7);
                else if (k == "wallmode") wall_mode_ = std::clamp(std::atoi(val.c_str()), 0, 2);
                else if (k == "wallpaper") { struct stat st {}; if (val.empty() || ::stat(val.c_str(), &st) == 0) wallpaper_path_ = val; }
            }
            std::fclose(f);
            theme_name_ = id.substr(id.rfind('/') + 1);
            theme_name_.erase(theme_name_.rfind('.'));
        }
        else
            return;
        theme_persist();
        page_accent_ = tile_color(focused_tile());
        apply_palette(false);
        store_note_ = std::string(T("Theme: ", "Tema: ")) + theme_name_;
        feedback.play(audio::Cue::open, 0.9f);
        themes_open(feedback); // refresh the check mark
    }
    void theme_save_current(app::Feedback &feedback)
    {
        const std::string dir = psplay::dp("/data/ps_play/themes");
        ::mkdir(dir.c_str(), 0777);
        std::string path;
        int n = 1;
        for (; n < 1000; ++n)
        {
            path = dir + "/my_theme_" + std::to_string(n) + ".theme";
            struct stat st {};
            if (::stat(path.c_str(), &st) != 0) break;
        }
        if (FILE *f = std::fopen(path.c_str(), "wb"))
        {
            std::fprintf(f, "name=my_theme_%d\naccent=%d\nanim=%d\nwallmode=%d\nwallpaper=%s\n", n, accent_idx_, anim_bg_,
                         wall_mode_, wallpaper_path_.c_str());
            std::fclose(f);
            theme_name_ = "my_theme_" + std::to_string(n);
            theme_persist();
            store_note_ = std::string(T("Theme saved: ", "Tema salvato: ")) + theme_name_ + "  (" + path + ")";
            feedback.play(audio::Cue::open, 0.9f);
        }
        else
            store_note_ = T("Could not save the theme", "Impossibile salvare il tema");
    }
'''
s = rep(s, '    // ================= v8.27: Mix of the day =================', impl + '    // ================= v8.27: Mix of the day =================')
# remember the theme name across starts
s = rep(s, '''            if (FILE *sf = std::fopen(psplay::dp("/data/ps_play/config/screensaver.txt"), "rb")) // v8.21''',
        '''            if (FILE *tf = std::fopen(psplay::dp("/data/ps_play/config/theme_name.txt"), "rb")) // v8.35
            { char tb[64] = {0}; if (std::fgets(tb, sizeof(tb), tf)) { tb[std::strcspn(tb, "\\r\\n")] = 0; theme_name_ = tb; } std::fclose(tf); }
            if (FILE *sf = std::fopen(psplay::dp("/data/ps_play/config/screensaver.txt"), "rb")) // v8.21''')
save('src/concepts/psplay.cpp', s)
print('patch_v835_a_themes: ok')
