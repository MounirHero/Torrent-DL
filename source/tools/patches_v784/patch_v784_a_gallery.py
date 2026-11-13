# v7.84 (a): Gallery - ritorno all'album e scroll della griglia album
#  1) chiudendo una foto si torna all'album (gallery_level_ = 1), non alla home
#  2) la griglia degli album scorre: segue l'album selezionato, oltre le 3 righe visibili
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# 1) ritorno dalla foto all'album: Cerchio sul player torna alla Gallery se la foto veniva da li'
s = rep(s, '''        case Page::player:
            if (input.is_pressed(Action::jump_prev))
            {
                photo_rot_ = (photo_rot_ + 3) & 3;
                feedback.play(audio::Cue::focus, 0.8f);
            }''', '''        case Page::player:
            if (input.is_pressed(Action::back) && photo_from_gallery_) // v7.84: torna all'album
            {
                photo_from_gallery_ = false;
                page_ = Page::gallery;
                gallery_level_ = 1;
                page_accent_ = accent_or(Color::rgb(0x1abc9c));
                apply_palette(false);
                page_ate_back_ = true;
                feedback.play(audio::Cue::back, 0.8f);
                break;
            }
            if (input.is_pressed(Action::jump_prev))
            {
                photo_rot_ = (photo_rot_ + 3) & 3;
                feedback.play(audio::Cue::focus, 0.8f);
            }''')
# segna che la foto viene dalla gallery quando la si apre
s = rep(s, '''                        media_path_ = path;
                        media_name_ = path.substr(path.rfind('/') + 1);
                        media_size_ = 0;
                        record_history("foto", media_name_, path);
                        page_accent_ = accent_or(Color::rgb(0x1abc9c));
                        page_ = Page::player;
                        feedback.play(audio::Cue::open, 0.9f);''', '''                        media_path_ = path;
                        media_name_ = path.substr(path.rfind('/') + 1);
                        media_size_ = 0;
                        record_history("foto", media_name_, path);
                        page_accent_ = accent_or(Color::rgb(0x1abc9c));
                        photo_from_gallery_ = true; // v7.84: il back torna all'album
                        page_ = Page::player;
                        feedback.play(audio::Cue::open, 0.9f);''')
# stato
s = rep(s, '''    int gallery_level_ = 0;''', '''    int gallery_level_ = 0;
    bool photo_from_gallery_ = false; // v7.84''')
# 2) scroll della griglia album: calcola la prima riga visibile dall'album selezionato
s = rep(s, '''            constexpr float cw = 410.0f, chh = 210.0f, gap = 26.0f;
            const float top = 300.0f;
            for (int i = 0; i < static_cast<int>(albums_.size()); ++i)
            {
                const auto &album = albums_[static_cast<std::size_t>(i)];
                const int col = i % 4, row = i / 4;
                const Rect r{kMargin + col * (cw + gap), top + row * (chh + gap), cw, chh};
                if (r.y > 1000)
                    break;''', '''            constexpr float cw = 410.0f, chh = 210.0f, gap = 26.0f;
            const float top = 300.0f;
            const int cols = 4, rows_vis = 3; // v7.84: 3 righe visibili, poi scorre
            const int sel_row = std::clamp(gallery_album_, 0, std::max(0, (int)albums_.size() - 1)) / cols;
            const int first_row = std::max(0, sel_row - (rows_vis - 1)); // tiene la selezione in vista
            for (int i = 0; i < static_cast<int>(albums_.size()); ++i)
            {
                const auto &album = albums_[static_cast<std::size_t>(i)];
                const int col = i % cols, row = i / cols;
                if (row < first_row) // v7.84: righe sopra la finestra: saltate
                    continue;
                const Rect r{kMargin + col * (cw + gap), top + (row - first_row) * (chh + gap), cw, chh};
                if (r.y > 1000)
                    break;''')
save('src/concepts/psplay.cpp', s)
print('patch_v784_a_gallery: ok')
