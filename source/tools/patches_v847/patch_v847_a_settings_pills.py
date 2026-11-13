# v8.47 (a): Network section + submenus + on/off pills
#  - On/off settings now show a green ON / grey OFF pill instead of "Yes/No" text. A row is a toggle
#    when its value is exactly the Yes/No word; the pill is drawn in place of the "< value >" text.
#  - New top section "NETWORK", and the sections are reorganised into submenus. Up/Down moves within
#    a section; L1/R1 switches section. The System section was a long flat list (29 rows); the
#    network- and service-related rows move to Network, the rest stays under System.
#  - Sections now: Video & subs, Audio, Customization, General, Network, System.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# six sections, with Network; System trimmed, service rows moved to Network
s = rep(s, '''    static constexpr int kSetGroups = 5;''', '''    static constexpr int kSetGroups = 6; // v8.47: + Network''')
s = rep(s, '''        static const int k[kSetGroups][30] = { // v8.23: system group has 27 rows
            {7, 12, 14, 46, 53, 47, 48, 15, 13, 9, 10, 11, -1}, // video e sub (v8.02: 53 intensità)
            {3, 4, 5, 32, 43, 44, 56, 6, 34, 35, -1},       // audio (v8.11: + 56 night mode)
            {73, 74, 76, 31, 52, 36, 37, 38, 39, 40, 41, 42, 51, -1},   // personalizzazione (v8.40: + text size)
            {2, 0, 1, 17, 18, 19, 8, 45, 50, 26, -1},       // generale (v7.88: +50 ritorno)
            {20, 49, 62, 68, 70, 71, 75, 57, 58, 59, 60, 61, 63, 21, 64, 65, 66, 67, 69, 72, 54, 55, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.39: + 75)''',
        '''        static const int k[kSetGroups][30] = { // v8.47: + Network section
            {7, 12, 14, 46, 53, 47, 48, 15, 13, 9, 10, 11, -1}, // video & subs
            {3, 4, 5, 32, 43, 44, 56, 6, 34, 35, -1},       // audio
            {73, 74, 76, 31, 52, 36, 37, 38, 39, 40, 41, 42, 51, -1},   // customization
            {2, 0, 1, 17, 18, 19, 8, 45, 50, 26, -1},       // general
            {62, 24, 58, 59, 60, 61, 66, 55, 30, 22, -1},   // v8.47 NETWORK: phone, FTP, debrid, hours, speed, rest, net test, scene news, WebUI, DLNA
            {20, 49, 68, 70, 71, 75, 57, 63, 21, 64, 65, 67, 69, 72, 54, 25, 27, 28, 29, -1}};  // system (network rows moved out)''')
s = rep(s, '''        const char *const kSecNames[kSetGroups] = {T("VIDEO & SUBS", "VIDEO E SUB"), "AUDIO",
                                                   T("CUSTOMIZATION", "PERSONALIZZAZIONE"),
                                                   T("GENERAL", "GENERALE"), T("SYSTEM", "SISTEMA")};''',
        '''        const char *const kSecNames[kSetGroups] = {T("VIDEO & SUBS", "VIDEO E SUB"), "AUDIO",
                                                   T("CUSTOMIZATION", "PERSONALIZZAZIONE"),
                                                   T("GENERAL", "GENERALE"), "NETWORK", T("SYSTEM", "SISTEMA")};''')
# on/off pill: Row carries a toggle flag; set it where the value is Yes/No
s = rep(s, '''        struct Row
        {
            const char *label;
            char value[32];
        };''', '''        struct Row
        {
            const char *label;
            char value[32];
            int toggle = -1; // v8.47: 0/1 for an on-off pill, -1 for a normal value
        };''')
# after all rows are filled, mark toggles: any row whose value equals Yes or No
s = rep(s, '''        // sezioni orizzontali stile ELF: L1/R1 scorre tra le sezioni''', '''        for (Row &rr : rows) // v8.47: a Yes/No row becomes an on-off pill
            if (std::strcmp(rr.value, kOnOff[1]) == 0) rr.toggle = 1;
            else if (std::strcmp(rr.value, kOnOff[0]) == 0) rr.toggle = 0;
        // sezioni orizzontali stile ELF: L1/R1 scorre tra le sezioni''')
# draw: pill instead of "< value >" when toggle >= 0
s = rep(s, '''            char buf[48];
            std::snprintf(buf, sizeof(buf), "< %s >", rows[i].value);
            ui::text(list, fonts.semibold, buf, kMargin + 1680, y + 36, 26,
                     sel ? page_accent_ : kWhite.with_alpha(0.55f), gfx::Align::right);''', '''            if (rows[i].toggle >= 0) // v8.47: on-off pill
            {
                const bool on = rows[i].toggle == 1;
                const Rect pill{kMargin + 1680 - 92, y + 16, 92, 40};
                list.rounded_rect(pill, 20, on ? Color::rgb(0x2ecc71, sel ? 0.95f : 0.8f) : kWhite.with_alpha(sel ? 0.22f : 0.14f));
                list.circle(on ? pill.x + pill.w - 20 : pill.x + 20, pill.cy(), 15, kWhite);
                ui::text(list, fonts.semibold, on ? "ON" : "OFF", on ? pill.x + 16 : pill.x + 40, pill.cy() + 7, 18,
                         on ? Color::rgb(0x06240f) : kWhite.with_alpha(0.7f));
            }
            else
            {
                char buf[48];
                std::snprintf(buf, sizeof(buf), "< %s >", rows[i].value);
                ui::text(list, fonts.semibold, buf, kMargin + 1680, y + 36, 26,
                         sel ? page_accent_ : kWhite.with_alpha(0.55f), gfx::Align::right);
            }''')
save('src/concepts/psplay.cpp', s)
print('patch_v847_a_settings_pills: ok')
