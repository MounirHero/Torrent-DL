# v7.99 (a): Payload Hub in inglese + categorie colorate
#  - i tab "Libreria/Coda/Store/Strumenti" ora in inglese (bilingui: default EN)
#  - gli header del Payload Store (categorie) hanno ciascuno un colore distinto
#  - stringhe residue del payload in T("en","it")
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# tab del Payload Hub bilingui
s = rep(s, '''        static const std::vector<std::string> kTabs = {"Libreria", "Coda", "Store", "Strumenti"};''',
        '''        static const std::vector<std::string> kTabs = {T("Library", "Libreria"), T("Queue", "Coda"),
                                                       "Store", T("Tools", "Strumenti")};''')
# hint payloads con categoria tradotto
s = rep(s, '''                   "L1/R1: categoria \\xC2\\xB7 X: scarica \\xC2\\xB7 Quadrato: aggiorna \\xC2\\xB7 Triangolo: invia"),''',
        '''                   "L1/R1: category \\xC2\\xB7 X: download \\xC2\\xB7 Square: update \\xC2\\xB7 Triangle: send"),''')
# occorre anche la variante EN della stessa riga (prima di questa c'e' il T("...en...","...it..."))
# sender hint
# categorie colorate: assegna un colore per indice
s = rep(s, '''            const bool active = i == store_cat_sel_;
            const float w = fonts.semibold.measure(store_cats_[static_cast<std::size_t>(i)].c_str(), 24) + 46;
            const Rect pill{tx, 284, w, 54};''',
        '''            const bool active = i == store_cat_sel_;
            // v7.99: colore distinto per categoria
            static const std::uint32_t kCatCol[] = {0xe74c3c, 0x3498db, 0x2ecc71, 0xf39c12, 0x9b59b6,
                                                    0x1abc9c, 0xe67e22, 0xe84393, 0x00cec9, 0xa29bfe};
            const Color catc = Color::rgb(kCatCol[i % 10]);
            const float w = fonts.semibold.measure(store_cats_[static_cast<std::size_t>(i)].c_str(), 24) + 46;
            const Rect pill{tx, 284, w, 54};''')
s = rep(s, '''                list.glow(pill.inset(4), 27, 18, page_accent_.with_alpha(0.3f));
                list.rounded_rect(pill, 27, page_accent_);''',
        '''                list.glow(pill.inset(4), 27, 18, catc.with_alpha(0.35f));
                list.rounded_rect(pill, 27, catc);''')
s = rep(s, '''                list.rounded_rect(pill, 27, kWhite.with_alpha(0.07f));
            ui::text(list, fonts.semibold, store_cats_[static_cast<std::size_t>(i)].c_str(),
                     pill.cx(), pill.cy() + 8, 24,
                     active ? Color::rgb(0x0b0d16) : kWhite.with_alpha(0.55f),''',
        '''            {
                list.rounded_rect(pill, 27, catc.with_alpha(0.12f));
                list.bordered_rect(pill, 27, Color::rgb(0x000000, 0.0f), 1.5f, catc.with_alpha(0.5f));
            }
            ui::text(list, fonts.semibold, store_cats_[static_cast<std::size_t>(i)].c_str(),
                     pill.cx(), pill.cy() + 8, 24,
                     active ? Color::rgb(0x0b0d16) : catc.with_alpha(0.9f),''')
save('src/concepts/psplay.cpp', s)
print('patch_v799_a_payload_en: ok')
