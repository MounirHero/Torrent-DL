# v8.65 (a): Settings reorganised. Sections in the order General, Network, Video & subs, Audio, Customization, System.
# Groups of 2+ related settings become subpages (row ids 100+; Cross opens, Circle returns, the path is shown next to
# the tabs); single settings stay at the top level. Video & subs shows exactly Video quality, Subtitles, Skip intro and
# Resume playback. General has Profile, Accessibility, Accounts & keys (debrid, AcoustID, RetroAchievements) and Parental
# controls. All 81 visible settings are kept, none twice; tools/check_settings.py now understands subpages.
# Renamed: "Equaliser preset" -> "Equalizer", "Default aspect" -> "Aspect ratio",
# "Dedicated BT audio output" -> "Bluetooth audio output".
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
a = s.index('        static const int k[kSetGroups][30] = {')
b = s.index('        return k[std::clamp(g, 0, kSetGroups - 1)];', a)
s = s[:a] + '''        // v8.65: General, Network, Video & subs, Audio, Customization, System; ids >= 100 are subpages (kSettingSubs)
        static const int k[kSetGroups][30] = {
            {2, 100, 101, 102, 103, 50, 19, 30, -1},                  // general
            {104, 105, 106, 66, 55, -1},                              // network
            {107, 108, 13, 15, -1},                                   // video & subs
            {109, 110, 111, 112, 35, -1},                             // audio
            {113, 114, 115, 39, -1},                                  // customization
            {116, 117, 118, 119, 120, 22, 68, 77, 28, -1}};           // system
        if (set_sub_ >= 0) return kSettingSubs[std::clamp(set_sub_, 0, kSettingSubCount - 1)];
''' + s[b:]
s = rep(s, '''    static constexpr int kSetGroups = 6; // v8.47: + Network''', '''    static constexpr int kSetGroups = 6; // v8.47: + Network
    // v8.65: subpages - row id 100 + n opens kSettingSubs[n]
    static constexpr int kSettingSubCount = 21;
    static constexpr int kSettingSubs[kSettingSubCount][12] = {
        {0, 1, -1},                         // 100 Profile
        {81, 76, 8, 18, -1},                // 101 Accessibility (16 Swap X/O stays hidden: removed in v7.74)
        {58, 78, 79, -1},                   // 102 Accounts & keys
        {70, 71, -1},                       // 103 Parental controls
        {45, 49, 57, 59, 60, 61, -1},       // 104 Downloads
        {24, 62, 54, -1},                   // 105 Sharing & remote
        {82, 80, -1},                       // 106 PC
        {7, 12, 14, 46, 53, 47, 48, -1},    // 107 Video quality
        {9, 10, 11, 83, -1},                // 108 Subtitles
        {3, 4, 5, -1},                      // 109 Volume
        {32, 56, -1},                       // 110 Sound
        {43, 44, -1},                       // 111 Audio languages
        {6, 34, -1},                        // 112 Bluetooth
        {73, 74, 38, -1},                   // 113 Theme
        {31, 52, 51, -1},                   // 114 Background
        {36, 37, 40, 41, 42, 72, -1},       // 115 Tiles & icons
        {63, 21, 26, -1},                   // 116 Storage & data
        {64, 65, 75, -1},                   // 117 Backup
        {20, 25, -1},                       // 118 Updates
        {67, 69, -1},                       // 119 Power
        {17, 27, 29, -1}};                  // 120 Developer
    static inline int set_sub_ = -1; // open subpage (-1 = section list)
    const char *set_sub_name(int n) const
    {
        static const char *const en[kSettingSubCount] = {"Profile", "Accessibility", "Accounts & keys", "Parental controls", "Downloads",
            "Sharing & remote", "PC", "Video quality", "Subtitles", "Volume", "Sound", "Audio languages", "Bluetooth", "Theme",
            "Background", "Tiles & icons", "Storage & data", "Backup", "Updates", "Power", "Developer"};
        static const char *const it[kSettingSubCount] = {"Profilo", "Accessibilita'", "Account e chiavi", "Controllo genitori", "Download",
            "Condivisione e remoto", "PC", "Qualita' video", "Sottotitoli", "Volume", "Suono", "Lingue audio", "Bluetooth", "Tema",
            "Sfondo", "Riquadri e icone", "Memoria e dati", "Backup", "Aggiornamenti", "Energia", "Sviluppatore"};
        n = std::clamp(n, 0, kSettingSubCount - 1);
        return lang_ == 1 ? it[n] : en[n];
    }''')
# input: open / close subpages
s = rep(s, '''        // L1/R1: cambio gruppo (v7.74: 5 gruppi, elenchi di righe)
        if (settings_section_ < 0 || settings_section_ >= kSetGroups)
            settings_section_ = 0;
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {''', '''        // v8.65: subpages - Cross on a ">" row opens it, Circle goes back to the section
        if (set_sub_ >= 0 && input.is_pressed(Action::back))
        {
            settings_sel_ = 100 + set_sub_;
            set_sub_ = -1;
            page_ate_back_ = true;
            feedback.play(audio::Cue::back, 0.8f);
            return;
        }
        if (settings_sel_ >= 100 && input.is_pressed(Action::confirm))
        {
            set_sub_ = std::clamp(settings_sel_ - 100, 0, kSettingSubCount - 1);
            settings_sel_ = set_group(settings_section_)[0];
            feedback.play(audio::Cue::open, 0.85f);
            return;
        }
        // L1/R1: cambio gruppo (v7.74: 5 gruppi, elenchi di righe)
        if (settings_section_ < 0 || settings_section_ >= kSetGroups)
            settings_section_ = 0;
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            set_sub_ = -1; // v8.65''')
s = rep(s, '''            const int delta = input.nav == Direction::right ? 1 : -1;
            SettingRow &r = rows[settings_sel_];''', '''            if (settings_sel_ >= 100) break; // v8.65: a subpage row has no value
            const int delta = input.nav == Direction::right ? 1 : -1;
            SettingRow &r = rows[settings_sel_];''')
# draw: section order, path, subpage rows
s = rep(s, '''        const char *const kSecNames[kSetGroups] = {T("VIDEO & SUBS", "VIDEO E SUB"), "AUDIO",
                                                   T("CUSTOMIZATION", "PERSONALIZZAZIONE"),
                                                   T("GENERAL", "GENERALE"), "NETWORK", T("SYSTEM", "SISTEMA")};''',
        '''        const char *const kSecNames[kSetGroups] = {T("GENERAL", "GENERALE"), T("NETWORK", "RETE"), T("VIDEO & SUBS", "VIDEO E SUB"),
                                                   "AUDIO", T("CUSTOMIZATION", "PERSONALIZZAZIONE"), T("SYSTEM", "SISTEMA")}; // v8.65 order''')
s = rep(s, '''        // v7.32: tolto "L1 / R1: cambia sezione" (gia' nel sottotitolo; spazio per la 7a sezione)''', '''        if (set_sub_ >= 0) // v8.65: where you are
            ui::text(list, fonts.semibold, (std::string("\\xE2\\x80\\xBA  ") + set_sub_name(set_sub_)).c_str(), tx + 6, 324, 26, page_accent_);
        // v7.32: tolto "L1 / R1: cambia sezione" (gia' nel sottotitolo; spazio per la 7a sezione)''')
s = rep(s, '''            const int i = grp[gi];
            const bool sel = i == settings_sel_;
            if (sel) // v8.58: label and value (ON / OFF for switches)''', '''            const int i = grp[gi];
            const bool sel = i == settings_sel_;
            if (i >= 100) // v8.65: a subpage
            {
                const int sn = std::clamp(i - 100, 0, kSettingSubCount - 1);
                if (sel)
                {
                    sr_say(1, std::string(set_sub_name(sn)) + T(", page", ", pagina"));
                    list.rounded_rect({kMargin - 20, y - 8, 1770, row_h - 10}, 14, gfx::mix(Color::rgb(0x0d1220), page_accent_, 0.35f));
                    list.bordered_rect({kMargin - 20, y - 8, 1770, row_h - 10}, 14, Color::rgb(0x000000, 0.0f), 2, kWhite.with_alpha(0.3f));
                }
                ui::text(list, sel ? fonts.semibold : fonts.regular, set_sub_name(sn), kMargin + 16, y + 36, 28, kWhite.with_alpha(sel ? 1.0f : 0.8f));
                int cnt = 0;
                while (kSettingSubs[sn][cnt] >= 0) ++cnt;
                ui::text(list, fonts.regular, (std::to_string(cnt) + T(" settings", " impostazioni")).c_str(), 1660, y + 36, 22,
                         kWhite.with_alpha(0.45f), gfx::Align::right);
                ui::text(list, fonts.semibold, "\\xE2\\x80\\xBA", 1840, y + 40, 36, sel ? page_accent_ : kWhite.with_alpha(0.5f), gfx::Align::right);
                y += row_h;
                continue;
            }
            if (sel) // v8.58: label and value (ON / OFF for switches)''')
# renames (settings table and rows[] labels)
for old, new_en in (('Equaliser preset', 'Equalizer'), ('Default aspect', 'Aspect ratio'), ('Dedicated BT audio output', 'Bluetooth audio output')):
    n = s.count('T("%s",' % old)
    assert n >= 1, old
    s = s.replace('T("%s",' % old, 'T("%s",' % new_en)
save('src/concepts/psplay.cpp', s)
# settings checker: understand subpages
c = load('tools/check_settings.py')
c = rep(c, '''        if v >= len(controls):
            errors.append('group %d: index %d does not exist (%d controls)' % (gi, v, len(controls)))''', '''        if v >= 100:  # v8.65: a subpage, checked below
            continue
        if v >= len(controls):
            errors.append('group %d: index %d does not exist (%d controls)' % (gi, v, len(controls)))''')
c = rep(c, "print('settings check ok: %d settings, %d in groups' % (len(controls), len(seen)))", """# v8.65: subpages (ids >= 100 in a group open kSettingSubs[id - 100])
ss = src.find('kSettingSubs[kSettingSubCount][12] = {')
subs = re.findall(r'\\{([-\\d,\\s]+)\\}', src[ss:src.find('};', ss)]) if ss >= 0 else []
used_subs = set()
for gi, grp in enumerate(re.findall(r'\\{([-\\d,\\s]+)\\}', src[g0:g1])):
    for v in [int(x) for x in grp.replace(' ', '').split(',') if x and int(x) >= 100]:
        used_subs.add(v - 100)
        if v - 100 >= len(subs): errors.append('group %d: subpage %d does not exist' % (gi, v))
for si, sub in enumerate(subs):
    for v in [int(x) for x in sub.replace(' ', '').split(',') if x and int(x) >= 0]:
        if v >= len(controls): errors.append('subpage %d: index %d does not exist' % (100 + si, v))
        elif v in seen: errors.append('index %d is in subpage %d and elsewhere' % (v, 100 + si))
        else: seen[v] = 100 + si
    if si not in used_subs: errors.append('subpage %d is not reachable from any section' % (100 + si))
if errors:
    print('settings check FAILED:'); [print('  ' + e) for e in errors]; sys.exit(1)
print('settings check ok: %d settings, %d in sections and %d subpages' % (len(controls), len(seen), len(subs)))""")
save('tools/check_settings.py', c)
print('patch_v865_a_settings: ok')
