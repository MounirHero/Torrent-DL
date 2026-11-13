# v7.25: piu' colori d'accento (Impostazioni e wizard)
# Prima 5 colori + Auto, e il wizard mostrava una tabella DIVERSA da quella applicata dall'app
# (es. "Rosso"/"Teal" nel wizard, "Spotify"/"Ambra" applicati). Ora una tabella unica:
# Auto + 15 colori, stessi nomi e colori in Impostazioni, wizard e tema.
#  - wizard: due file di 8 campioni con i colori reali
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

TABLE = [
    (0x000000, 'Auto', 'Auto'),
    (0x7ee2a8, 'Prospero green', 'Verde Prospero'),
    (0x3b82f6, 'Blue', 'Blu'),
    (0x1ed760, 'Spotify green', 'Verde Spotify'),
    (0xe2c07b, 'Amber', 'Ambra'),
    (0x9b59b6, 'Purple', 'Viola'),
    (0xe74c3c, 'Red', 'Rosso'),
    (0xff7a1a, 'Orange', 'Arancione'),
    (0xff5fa2, 'Pink', 'Rosa'),
    (0x1abc9c, 'Teal', 'Verde acqua'),
    (0x22d3ee, 'Cyan', 'Ciano'),
    (0xf5c518, 'Gold', 'Oro'),
    (0xa3e635, 'Lime', 'Lime'),
    (0x6366f1, 'Indigo', 'Indaco'),
    (0xff7f6e, 'Coral', 'Corallo'),
    (0xe5e7eb, 'Silver', 'Argento'),
]
N = len(TABLE)
cols = ', '.join('0x%06x' % c for c, _, _ in TABLE)
en = ', '.join('"%s"' % e for _, e, _ in TABLE)
it = ', '.join('"%s"' % i for _, _, i in TABLE)
decl = '''// v7.25: tabella unica dei colori d'accento (Impostazioni, wizard, tema)
static constexpr int kAccN = %d;
static constexpr std::uint32_t kAccRgb[kAccN] = {%s};
static const char *const kAccEn[kAccN] = {%s};
static const char *const kAccIt[kAccN] = {%s};
''' % (N, cols, en, it)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''extern "C" std::size_t pp_thread_default_stack(void); // v7.25 (src/runtime/thread_stack.c)''',
        '''extern "C" std::size_t pp_thread_default_stack(void); // v7.25 (src/runtime/thread_stack.c)
''' + decl)
s = rep(s, '''                accent_idx_ = std::clamp(v, 0, 5);''', '''                accent_idx_ = std::clamp(v, 0, kAccN - 1);''')
s = rep(s, '''        static const Color kUserAcc[] = {
            Color::rgb(0x7ee2a8), // Verde Prospero
            Color::rgb(0x3b82f6), // Blu
            Color::rgb(0x1ed760), // Spotify
            Color::rgb(0xe2c07b), // Ambra
            Color::rgb(0x9b59b6), // Viola
        };
        if (accent_idx_ <= 0)
            return fallback;
        return kUserAcc[std::clamp(accent_idx_ - 1, 0, 4)];''', '''        if (accent_idx_ <= 0)
            return fallback;
        return Color::rgb(kAccRgb[std::clamp(accent_idx_, 1, kAccN - 1)]);''')
old_names = '''        static const char *const kAccNames[] = {"Auto",           "Verde Prospero",
                                                "Blu",            "Spotify",
                                                "Ambra",          "Viola"};'''
s = rep(s, old_names, '''        const char *const *kAccNames = lang_ == 1 ? kAccIt : kAccEn; // v7.25''', 2)
s = rep(s, '''            {T("Accent color", "Colore accento"), &accent_idx_, 0, 5, kAccNames},''',
        '''            {T("Accent color", "Colore accento"), &accent_idx_, 0, kAccN - 1, kAccNames},''')
s = rep(s, '''kAccNames[std::clamp(accent_idx_, 0, 5)]);''', '''kAccNames[std::clamp(accent_idx_, 0, kAccN - 1)]);''')
s = rep(s, '''            accent_idx_ = (accent_idx_ + delta + 6) % 6;''',
        '''            accent_idx_ = (accent_idx_ + delta + kAccN) % kAccN;''')
s = rep(s, '''            static const std::uint32_t kAccCol[6] = {0x4b8fe8, 0x27ae60, 0xe74c3c,
                                                     0xf39c12, 0x9b59b6, 0x1abc9c};
            for (int i = 0; i < 6; ++i)
            {
                const float dx = card.cx() - 200.0f + i * 80.0f, dy = card.y + 200;
                list.circle(dx, dy, 28, Color::rgb(kAccCol[i]));
                if (i == accent_idx_)
                    list.ring(dx, dy, 37, 4, kWhite);
                else
                    list.ring(dx, dy, 37, 2, kWhite.with_alpha(0.15f));
            }
            static const char *const kAN[6] = {"Auto",  "Verde", "Rosso",
                                               "Ambra", "Viola", "Teal"};
            ui::text(list, fonts.semibold, kAN[std::clamp(accent_idx_, 0, 5)], card.cx(),
                     card.y + 268, 26, kWhite, gfx::Align::center);''',
        '''            // v7.25: i colori reali della tabella unica, due file da 8
            for (int i = 0; i < kAccN; ++i)
            {
                const float dx = card.cx() - 280.0f + (i % 8) * 80.0f;
                const float dy = card.y + 150 + (i / 8) * 74.0f;
                const Color c = i == 0 ? Color::rgb(0x4b8fe8) : Color::rgb(kAccRgb[i]);
                list.circle(dx, dy, 26, c);
                if (i == 0)
                    ui::text(list, fonts.semibold, "A", dx, dy - 12, 22, kWhite, gfx::Align::center);
                if (i == accent_idx_)
                    list.ring(dx, dy, 34, 4, kWhite);
                else
                    list.ring(dx, dy, 34, 2, kWhite.with_alpha(0.15f));
            }
            ui::text(list, fonts.semibold, T(kAccEn[std::clamp(accent_idx_, 0, kAccN - 1)],
                                             kAccIt[std::clamp(accent_idx_, 0, kAccN - 1)]),
                     card.cx(), card.y + 276, 26, kWhite, gfx::Align::center);''')
s = rep(s, '''    int accent_idx_ = 0; // 0=Auto, 1..5 colore utente (persistito in accent.txt)''',
        '''    int accent_idx_ = 0; // 0=Auto, 1..kAccN-1 colore utente (persistito in accent.txt)''')
save('src/concepts/psplay.cpp', s)
print('patch_v725_e_accent: ok (%d voci)' % N)

# testo del passo 3 sotto i campioni (prima si sarebbe sovrapposto alla seconda fila)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''                      card.x + 80, card.y + (wizard_step_ <= 3 ? 290 : 150),
                      24, card.w - 160, 34, kWhite.with_alpha(0.85f), 6);''',
        '''                      card.x + 80, card.y + (wizard_step_ == 3 ? 312 : wizard_step_ <= 3 ? 290 : 150),
                      24, card.w - 160, 34, kWhite.with_alpha(0.85f), wizard_step_ == 3 ? 4 : 6);''')
save('src/concepts/psplay.cpp', s)
print('wizard step 3 layout: ok')
