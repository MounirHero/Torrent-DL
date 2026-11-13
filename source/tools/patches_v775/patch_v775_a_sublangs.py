# v7.75 (a): sottotitoli in 19 lingue (prima 5)
# La traduzione in tempo reale passa da Google Translate, che le supporta tutte; il limite
# vero e' il disegno: i font dell'app sono generati con il set "european" (latino accentato,
# greco, cirillico). Quindi: lingue europee, russo e ucraino si'; cinese, giapponese, coreano,
# arabo e hindi no (uscirebbero a quadratini).
# Una sola tabella (nome, codice) al posto delle quattro copie da 5 lingue.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
table = '''    // v7.75: lingue dei sottotitoli (solo alfabeti presenti nei font: latino, greco, cirillico)
    static constexpr int kSubLangN = 19;
    static constexpr const char *kSubLangNames[kSubLangN] = {
        "Italiano", "English", "Español", "Français", "Deutsch", "Português", "Nederlands",
        "Polski", "Русский", "Українська", "Ελληνικά", "Türkçe", "Română", "Čeština", "Magyar",
        "Svenska", "Dansk", "Norsk", "Suomi"};
    static constexpr const char *kSubLangCodes[kSubLangN] = {
        "it", "en", "es", "fr", "de", "pt", "nl", "pl", "ru", "uk", "el", "tr", "ro", "cs", "hu",
        "sv", "da", "no", "fi"};

    void update_settings(const InputFrame &input, app::Feedback &feedback)
    {'''
s = rep(s, '''    void update_settings(const InputFrame &input, app::Feedback &feedback)
    {''', table)
s = rep(s, '''        static const char *const kSubLangs[] = {"Italiano", "English", "Espanol",
                                                "Francais", "Deutsch"};
''', '', 2)
s = rep(s, '''            {T("Subtitle language", "Lingua sottotitoli"), &sub_lang_, 0, 4, kSubLangs},''',
        '''            {T("Subtitle language", "Lingua sottotitoli"), &sub_lang_, 0, kSubLangN - 1, kSubLangNames},''')
s = rep(s, '''        static const char *const kSubCodes[] = {"it", "en", "es", "fr", "de"};
''', '')
s = s.replace('kSubCodes[std::clamp(sub_lang_, 0, 4)]', 'kSubLangCodes[std::clamp(sub_lang_, 0, kSubLangN - 1)]')
s = rep(s, '''        std::snprintf(rows[10].value, 32, "%s", kSubLangs[std::clamp(sub_lang_, 0, 4)]);''',
        '''        std::snprintf(rows[10].value, 32, "%s", kSubLangNames[std::clamp(sub_lang_, 0, kSubLangN - 1)]);''')
s = rep(s, '''        static const char *const kLangs[5] = {"IT", "EN", "ES", "FR", "DE"};
''', '')
s = rep(s, '''        std::snprintf(val[5], 48, "%s", kLangs[std::clamp(sub_lang_, 0, 4)]);''',
        '''        std::snprintf(val[5], 48, "%s", kSubLangNames[std::clamp(sub_lang_, 0, kSubLangN - 1)]);''')
s = rep(s, '''                        sub_lang_ = (sub_lang_ + delta + 5) % 5;''',
        '''                        sub_lang_ = (sub_lang_ + delta + kSubLangN) % kSubLangN; // v7.75''')
n = s.count('sub_lang_ = std::clamp(b, 0, 4);')
assert n == 2, n
s = s.replace('sub_lang_ = std::clamp(b, 0, 4);', 'sub_lang_ = std::clamp(b, 0, kSubLangN - 1);')
s = rep(s, '''    static constexpr const char *kSxLang3[5][2] = {{"ita", "it"}, {"eng", "en"}, {"spa", "es"},
                                                   {"fre", "fr"}, {"ger", "de"}};''', '''    // v7.75: stesse 19 lingue dei sottotitoli (ISO 639-2 e 639-1)
    static constexpr const char *kSxLang3[19][2] = {
        {"ita", "it"}, {"eng", "en"}, {"spa", "es"}, {"fre", "fr"}, {"ger", "de"}, {"por", "pt"},
        {"dut", "nl"}, {"pol", "pl"}, {"rus", "ru"}, {"ukr", "uk"}, {"gre", "el"}, {"tur", "tr"},
        {"rum", "ro"}, {"cze", "cs"}, {"hun", "hu"}, {"swe", "sv"}, {"dan", "da"}, {"nor", "no"},
        {"fin", "fi"}};''')
s = rep(s, '''            sub_lang_ = (sub_lang_ + dir + 5) % 5;''', '''            sub_lang_ = (sub_lang_ + dir + kSubLangN) % kSubLangN; // v7.75''')
assert s.count('const int l = std::clamp(sub_lang_, 0, 4);') == 2
s = s.replace('const int l = std::clamp(sub_lang_, 0, 4);', 'const int l = std::clamp(sub_lang_, 0, kSubLangN - 1);')
s = s.replace('kSxLangNames[std::clamp(sub_lang_, 0, 4)]', 'kSubLangNames[std::clamp(sub_lang_, 0, kSubLangN - 1)]')
assert 'kSubCodes' not in s and 'kSubLangs' not in s and 'clamp(sub_lang_, 0, 4)' not in s
save('src/concepts/psplay.cpp', s)
print('patch_v775_a_sublangs: ok')
