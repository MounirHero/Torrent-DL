# v7.74 (a): Impostazioni in 5 gruppi
# Le righe restano quelle di prima (stessi indici: valori e azioni non cambiano); cambiano
# solo i gruppi, ora elenchi di righe invece di intervalli contigui.
#   Video e sub      risoluzione, proporzioni, HDR, riprendi, salta intro, sottotitoli,
#                    lingua dei sottotitoli, traduzione automatica
#   Audio            volumi, equalizzatore, lingue audio, uscita BT, dispositivi Bluetooth, timer
#   Personalizzazione sfondo, tema icone, colore/angoli/sfondo dei tile, font, dimensione icone
#   Generale         lingua, profilo, avatar, mostra FPS, vibrazione, conferma uscita,
#                    movimento ridotto, download simultanei, precarica copertine
#   Sistema          aggiornamenti, svuota cache, ripeti quick setup, jailbreak, FTP, catalogo
#                    payload, overlay debug, info, sviluppatore
# Tolti: Scambia X/O (riportato a "no": chi l'aveva attivo non potrebbe piu' toglierlo),
# colore accento, il doppione del font.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# tabella dei gruppi (membro statico)
s = rep(s, '''    void update_settings(const InputFrame &input, app::Feedback &feedback)
    {
        hui::Settings &s = context_.settings;''', '''    // v7.74: gruppi delle impostazioni (indici di rows[], -1 chiude l'elenco)
    static constexpr int kSetGroups = 5;
    static const int *set_group(int g)
    {
        static const int k[kSetGroups][11] = {
            {7, 12, 14, 15, 13, 9, 10, 11, -1},             // video e sub
            {3, 4, 5, 32, 43, 44, 6, 34, 35, -1},           // audio
            {31, 36, 37, 39, 40, 41, 42, -1},               // personalizzazione
            {2, 0, 1, 17, 18, 19, 8, 45, 26, -1},           // generale
            {20, 21, 30, 22, 24, 25, 27, 28, 29, -1}};      // sistema
        return k[std::clamp(g, 0, kSetGroups - 1)];
    }
    static int set_group_len(int g)
    {
        const int *r = set_group(g);
        int n = 0;
        while (r[n] >= 0)
            ++n;
        return n;
    }
    static int set_group_pos(int g, int row)
    {
        const int *r = set_group(g);
        for (int i = 0; r[i] >= 0; ++i)
            if (r[i] == row)
                return i;
        return -1;
    }

    void update_settings(const InputFrame &input, app::Feedback &feedback)
    {
        hui::Settings &s = context_.settings;
        s.swap_confirm = false; // v7.74: opzione tolta, sempre X = conferma''')
s = rep(s, '''        // L1/R1: cambio sezione orizzontale come sull'ELF
        static const int kFirst[8] = {0, 3, 7, 16, 22, 28, 36, 43};
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            settings_section_ =
                (settings_section_ + (input.is_pressed(Action::page_next) ? 1 : 7)) % 8;
            settings_sel_ = kFirst[settings_section_];
            feedback.play(audio::Cue::tab, 0.9f);
        }
        static const int kLast[8] = {2, 6, 15, 21, 27, 35, 42, 45};
        const int first = kFirst[settings_section_], last = kLast[settings_section_];
        if (settings_sel_ < first || settings_sel_ > last)
            settings_sel_ = first;
        switch (input.nav)
        {
        case Direction::up:
            settings_sel_ = settings_sel_ <= first ? last : settings_sel_ - 1;
            feedback.play(audio::Cue::focus, 0.9f);
            break;
        case Direction::down:
            settings_sel_ = settings_sel_ >= last ? first : settings_sel_ + 1;
            feedback.play(audio::Cue::focus, 0.9f);
            break;''', '''        // L1/R1: cambio gruppo (v7.74: 5 gruppi, elenchi di righe)
        if (settings_section_ < 0 || settings_section_ >= kSetGroups)
            settings_section_ = 0;
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            settings_section_ = (settings_section_ + (input.is_pressed(Action::page_next) ? 1 : kSetGroups - 1)) %
                                kSetGroups;
            settings_sel_ = set_group(settings_section_)[0];
            feedback.play(audio::Cue::tab, 0.9f);
        }
        const int glen = set_group_len(settings_section_);
        int gpos = set_group_pos(settings_section_, settings_sel_);
        if (gpos < 0)
        {
            gpos = 0;
            settings_sel_ = set_group(settings_section_)[0];
        }
        switch (input.nav)
        {
        case Direction::up:
            settings_sel_ = set_group(settings_section_)[gpos <= 0 ? glen - 1 : gpos - 1];
            feedback.play(audio::Cue::focus, 0.9f);
            break;
        case Direction::down:
            settings_sel_ = set_group(settings_section_)[gpos >= glen - 1 ? 0 : gpos + 1];
            feedback.play(audio::Cue::focus, 0.9f);
            break;''')
# disegno
s = rep(s, '''        const char *const kSecNames[8] = {T("PROFILE", "PROFILO"), "AUDIO",
                                          T("VIDEO & SUBS", "VIDEO E SUB"),
                                          T("GENERAL", "GENERALE"),
                                          T("SYSTEM", "SISTEMA"), "APP",
                                          T("CUSTOMIZATION", "PERSONALIZZAZIONE"), "STREAMING"};
        static const int kFirst[8] = {0, 3, 7, 16, 22, 28, 36, 43};
        static const int kLast[8] = {2, 6, 15, 21, 27, 35, 42, 45};
        float tx = kMargin - 10;
        for (int i = 0; i < 8; ++i)''', '''        const char *const kSecNames[kSetGroups] = {T("VIDEO & SUBS", "VIDEO E SUB"), "AUDIO",
                                                   T("CUSTOMIZATION", "PERSONALIZZAZIONE"),
                                                   T("GENERAL", "GENERALE"), T("SYSTEM", "SISTEMA")};
        const int sec = std::clamp(settings_section_, 0, kSetGroups - 1); // v7.74
        float tx = kMargin - 10;
        for (int i = 0; i < kSetGroups; ++i)''')
s = rep(s, '''            const bool active = i == settings_section_;
            const float w = fonts.semibold.measure(kSecNames[i], 24) + 52;''', '''            const bool active = i == sec;
            const float w = fonts.semibold.measure(kSecNames[i], 24) + 52;''')
s = rep(s, '''        const int first = kFirst[settings_section_], last = kLast[settings_section_];
        const int count = last - first + 1;
        const float row_h = count > 8 ? 70.0f : 82.0f; // v7.3: mai overlap coi tab
        float y = 356.0f;
        for (int i = first; i <= last; ++i)
        {''', '''        const int *grp = set_group(sec); // v7.74: righe del gruppo, nell'ordine del gruppo
        const int count = set_group_len(sec);
        const float row_h = count > 8 ? 70.0f : 82.0f; // v7.3: mai overlap coi tab
        float y = 356.0f;
        for (int gi = 0; gi < count; ++gi)
        {
            const int i = grp[gi];''')
save('src/concepts/psplay.cpp', s)
print('patch_v774_a_settings: ok')
