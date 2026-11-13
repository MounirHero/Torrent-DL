# v8.05 (c): sottotitoli - una sola fonte per traduzione e lingua
# Problema: con "Traduzione automatica" spenta si vedeva l'italiano, accesa l'inglese.
#  1) la pagina Stremio ricaricava dal SUO file (stremio/subs.cfg) attivi/lingua/traduzione e
#     sovrascriveva le impostazioni: ora da quel file prende solo la dimensione;
#  2) la traduzione aveva una lingua di arrivo separata ("Traduci in", sx_trans_lang_) dalla
#     lingua dei sottotitoli: ora l'arrivo e' SEMPRE la lingua dei sottotitoli scelta
#     (impostazioni, menu Options del player o menu sottotitoli dello stream).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# helper: indice del traduttore (1 it .. 16 hu) dalla lingua dei sottotitoli
s = rep(s, '    void sx_load_subs()\n', r'''    // v8.05: la lingua di arrivo della traduzione e' la lingua dei sottotitoli
    int sub_trans_target() const
    {
        static const char *const kTr[17] = {"", "it", "en", "es", "fr", "de", "pt", "nl", "pl",
                                            "ru", "uk", "el", "sv", "cs", "tr", "ro", "hu"};
        const char *code = kSubLangCodes[std::clamp(sub_lang_, 0, kSubLangN - 1)];
        for (int i = 1; i < 17; ++i)
            if (std::strcmp(kTr[i], code) == 0)
                return i;
        return 2; // lingua non supportata dal traduttore: inglese
    }
    void sx_load_subs()
''')
s = rep(s, '''                subtitles_ = std::clamp(a, 0, 1);
                sub_lang_ = std::clamp(b, 0, kSubLangN - 1);
                sub_size_ = std::clamp(c, 0, 3);
                sub_translate_ = std::clamp(d, 0, 1);
                sx_trans_lang_ = std::clamp(e, 1, 16);''', '''                // v8.05: da questo file solo la dimensione; attivi/lingua/traduzione vengono dalle
                // impostazioni (subtitles.cfg), prima venivano sovrascritti con valori vecchi
                (void)a; (void)b; (void)d; (void)e;
                sub_size_ = std::clamp(c, 0, 3);''')
n = s.count('sub_translate_ ? sx_trans_lang_ : 0')
s = s.replace('sub_translate_ ? sx_trans_lang_ : 0', 'sub_translate_ ? sub_trans_target() : 0')
assert n >= 3, n
# menu sottotitoli dello stream: "Traduci in" segue la lingua dei sottotitoli
s = rep(s, '''        case 4:
            sx_trans_lang_ = (sx_trans_lang_ - 1 + dir + 16) % 16 + 1;
            break;''', '''        case 4: // v8.05: l'arrivo della traduzione e' la lingua dei sottotitoli
            sub_lang_ = (sub_lang_ + dir + kSubLangN) % kSubLangN;
            break;''')
s = rep(s, 'v.push_back(row("Traduci in", kSxTransNames[std::clamp(sx_trans_lang_, 1, 16)],',
           'v.push_back(row(T("Translate to", "Traduci in"), kSxTransNames[sub_trans_target()],')
# menu sottotitoli dello stream: etichette in inglese di default
s = rep(s, 'v.push_back(row("Sottotitoli", subtitles_ ? "Accesi" : "Spenti", "Nei video e negli stream"));',
           'v.push_back(row(T("Subtitles", "Sottotitoli"), subtitles_ ? T("On", "Accesi") : T("Off", "Spenti"), T("In videos and streams", "Nei video e negli stream")));')
s = rep(s, 'v.push_back(row("Lingua dei sottotitoli", kSubLangNames',
           'v.push_back(row(T("Subtitle language", "Lingua dei sottotitoli"), kSubLangNames')
s = rep(s, 'v.push_back(row("Dimensione", kSxSizes[std::clamp(sub_size_, 0, 3)], "Anteprima a destra"));',
           'v.push_back(row(T("Size", "Dimensione"), kSxSizes[std::clamp(sub_size_, 0, 3)], T("Preview on the right", "Anteprima a destra")));')
s = rep(s, 'v.push_back(row("Traduzione automatica", sub_translate_ ? "Attiva" : "Spenta",',
           'v.push_back(row(T("Auto-translate", "Traduzione automatica"), sub_translate_ ? T("On", "Attiva") : T("Off", "Spenta"),')
s = rep(s, 'stream_note_ = "Cache traduzioni svuotata";', 'stream_note_ = T("Translation cache cleared", "Cache traduzioni svuotata");')
save('src/concepts/psplay.cpp', s)
print('patch_v805_c_subs: ok (%d punti di traduzione unificati)' % n)
