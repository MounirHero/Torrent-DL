# v8.06 (b): foto nera a tutto schermo + scorrimento con Sinistra/Destra
#  1) la texture della foto usava il formato interno GL_RGBA e immagini fino a 3840 px
#     (33 MB): su console il risultato era un riquadro nero. Ora formato GL_RGBA8 (come
#     copertine e icone, che funzionano), riduzione alla dimensione dello schermo (1920x1080)
#     e controllo dell'esito con glGetError: se l'upload fallisce lo dice a schermo e nel log.
#  2) Sinistra/Destra passano alla foto precedente/successiva, nell'album della Gallery o tra
#     le immagini della cartella nel file manager (nel video restano -10s/+10s).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# 1) riduzione alla dimensione dello schermo
s = rep(s, '''        // riduzione a media d'area fino a stare in 3840x3840
        const int f = std::max(1, (std::max(w, h) + 3839) / 3840);''',
        '''        // v8.06: riduzione fino alla dimensione dello schermo (1920x1080): il pannello non
        // mostra di piu' e le texture enormi non si caricavano (riquadro nero)
        const int fw = (w + 1919) / 1920, fh = (h + 1079) / 1080;
        const int f = std::max(1, std::max(fw, fh));''')
# 2) upload con formato sized e controllo errore
s = rep(s, '''        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        photo_tex_cache_[key] = t;
        photo_dims_ = {w, h};
        return t;''', '''        while (glGetError() != GL_NO_ERROR) {} // v8.06: svuota gli errori precedenti
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        const GLenum gerr = glGetError();
        if (gerr != GL_NO_ERROR)
        {
            PPL_W("photo", "upload fallito (GL 0x%x) per %dx%d", static_cast<unsigned>(gerr), w, h);
            glDeleteTextures(1, &t);
            std::lock_guard<std::mutex> lk(ph_mx_);
            ph_failed_.insert(key);
            return 0;
        }
        photo_tex_cache_[key] = t;
        photo_dims_ = {w, h};
        return t;''')
# 3) Sinistra/Destra tra le foto
s = rep(s, '''            if (input.nav == Direction::left)
                play_time_ = std::max(0.0f, play_time_ - 10.0f);
            if (input.nav == Direction::right)
                play_time_ += 10.0f;
            break;''', '''            if (has_ext(media_path_.c_str(), {"jpg", "jpeg", "png", "webp", "gif", "bmp"}))
            {
                // v8.06: foto precedente/successiva
                if (input.nav == Direction::left || input.nav == Direction::right)
                    photo_step(input.nav == Direction::right ? 1 : -1, feedback);
                break;
            }
            if (input.nav == Direction::left)
                play_time_ = std::max(0.0f, play_time_ - 10.0f);
            if (input.nav == Direction::right)
                play_time_ += 10.0f;
            break;''')
# helper
s = rep(s, '    bool photo_failed() const', '''    // v8.06: passa alla foto precedente/successiva (album della Gallery o cartella del file manager)
    void photo_step(int delta, app::Feedback &feedback)
    {
        std::vector<std::string> list;
        if (photo_from_gallery_ && !albums_.empty() &&
            gallery_album_ < static_cast<int>(albums_.size()))
            list = albums_[static_cast<std::size_t>(gallery_album_)].second;
        else
            for (const auto &e : entries_)
                if (!e.is_dir && has_ext(e.name.c_str(), {"jpg", "jpeg", "png", "webp", "gif", "bmp"}))
                    list.push_back(files_cwd_ + "/" + e.name);
        if (list.size() < 2)
            return;
        int cur = -1;
        for (int i = 0; i < static_cast<int>(list.size()); ++i)
            if (list[static_cast<std::size_t>(i)] == media_path_) { cur = i; break; }
        if (cur < 0)
            return;
        const int n = static_cast<int>(list.size());
        const int nx = ((cur + delta) % n + n) % n;
        media_path_ = list[static_cast<std::size_t>(nx)];
        media_name_ = media_path_.substr(media_path_.rfind('/') + 1);
        photo_rot_ = 0;
        if (photo_from_gallery_)
            grid_sel_ = nx; // tornando all'album resta sulla foto giusta
        feedback.play(audio::Cue::focus, 0.85f);
    }
    bool photo_failed() const''')
# hint
s = rep(s, '''                     T("L2/R2: rotate  \\xC2\\xB7  O: back", "L2/R2: ruota  \\xC2\\xB7  O: indietro"),''',
        '''                     T("Left/Right: photo  \\xC2\\xB7  L2/R2: rotate  \\xC2\\xB7  O: back",
                       "Sx/Dx: foto  \\xC2\\xB7  L2/R2: ruota  \\xC2\\xB7  O: indietro"),''')
save('src/concepts/psplay.cpp', s)
print('patch_v806_b_photo: ok')
