# v7.25: avatar veri - quelli dei profili della PS5
# Il kit non contiene immagini di avatar (solo iniziali o un'immagine fornita dall'app).
# La console tiene in cache l'immagine di ogni profilo utente: con il jailbreak l'app la legge.
#  - ricerca in /system_data/priv/cache/profile/<utente>/avatar*.png (piu' grande disponibile),
#    risultato scritto nei log; fino a 8 avatar della console
#  - indici: 0..7 = avatar con iniziali (scelte gia' salvate valide), 8.. = avatar della console
#  - wizard: prima gli avatar della console (immagine a cerchio, caricata in background), poi
#    quelli con iniziali; Impostazioni: la riga Avatar li comprende
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')

# ricerca + clamp al caricamento
s = rep(s, '''        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/avatar.txt"), "rb"))
        {
            int v = 0;
            if (std::fscanf(f, "%d", &v) == 1)
                avatar_idx_ = std::clamp(v, 0, 7);
            std::fclose(f);
        }''', '''        scan_sys_avatars(); // v7.25: avatar dei profili della console
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/avatar.txt"), "rb"))
        {
            int v = 0;
            if (std::fscanf(f, "%d", &v) == 1)
                avatar_idx_ = std::clamp(v, 0, av_max());
            std::fclose(f);
        }''')

# impostazioni (due elenchi di nomi + range + valore)
old_av = '''        static const char *const kAvNames[] = {"Aurora", "Blaze", "Comet", "Delta",
                                               "Echo",   "Flux",  "Nova",  "Pixel"};'''
s = rep(s, old_av, '''        const char *const *kAvNames = av_names(); // v7.25: + avatar della console''', 2)
s = rep(s, '''            {T("Avatar", "Avatar"), &avatar_idx_, 0, 7, kAvNames},''',
        '''            {T("Avatar", "Avatar"), &avatar_idx_, 0, av_max(), kAvNames},''')
s = rep(s, '''kAvNames[std::clamp(avatar_idx_, 0, 7)]);''', '''kAvNames[std::clamp(avatar_idx_, 0, av_max())]);''')

# wizard: navigazione nell'ordine mostrato (console prima)
s = rep(s, '''            avatar_idx_ = (avatar_idx_ + delta + 8) & 7;''', '''            const std::vector<int> ord = av_order(); // v7.25
            int pos = 0;
            for (int k = 0; k < static_cast<int>(ord.size()); ++k)
                if (ord[static_cast<std::size_t>(k)] == avatar_idx_)
                    pos = k;
            const int n = static_cast<int>(ord.size());
            avatar_idx_ = ord[static_cast<std::size_t>((pos + delta + n) % n)];''')

# wizard: disegno
s = rep(s, '''            const float ccx = card.cx(), ccy = card.y + 200;
            list.circle(ccx, ccy, 78, Color::rgb(kAvCol[avatar_idx_]));
            list.ring(ccx, ccy, 88, 4, kWhite.with_alpha(0.5f));
            const char init[2] = {kAvNm[avatar_idx_][0], '\\0'};
            ui::text(list, fonts.display, init, ccx, ccy - 34, 68, kWhite,
                     gfx::Align::center);
            ui::text(list, fonts.semibold, kAvNm[avatar_idx_], ccx, ccy + 116, 30, kWhite,
                     gfx::Align::center);
            // v5.4: riga di swatch stile profile picker del kit
            for (int i = 0; i < 8; ++i)
            {
                const float sx = ccx - 252.0f + i * 72.0f, sy = ccy + 176;
                list.circle(sx, sy, 24, Color::rgb(kAvCol[i]));
                if (i == avatar_idx_)
                    list.ring(sx, sy, 31, 4, kWhite);
                else
                    list.ring(sx, sy, 31, 2, kWhite.with_alpha(0.15f));
                const char gi[2] = {kAvNm[i][0], '\\0'};
                ui::text(list, fonts.semibold, gi, sx, sy - 11, 22, kWhite,
                         gfx::Align::center);
            }''', '''            const float ccx = card.cx(), ccy = card.y + 200;
            // v7.25: un avatar (console o iniziali) in un cerchio di raggio r
            auto draw_av = [&](int idx, float x, float y, float r, float font) {
                if (idx >= 8)
                {
                    const std::string &p = sys_avatars_[static_cast<std::size_t>(idx - 8)];
                    if (const std::uint32_t tex = psplay::CoverCache::get().texture(p))
                        list.image(tex, {x - r, y - r, 2 * r, 2 * r}, gfx::kFullUv, kWhite, r);
                    else
                        list.circle(x, y, r, kWhite.with_alpha(0.08f));
                    return;
                }
                list.circle(x, y, r, Color::rgb(kAvCol[idx]));
                const char gi[2] = {kAvNm[idx][0], '\\0'};
                ui::text(list, font > 40 ? fonts.display : fonts.semibold, gi, x, y - font * 0.5f, font,
                         kWhite, gfx::Align::center);
            };
            draw_av(avatar_idx_, ccx, ccy, 78, 68);
            list.ring(ccx, ccy, 88, 4, kWhite.with_alpha(0.5f));
            ui::text(list, fonts.semibold, av_names()[avatar_idx_], ccx, ccy + 116, 30, kWhite,
                     gfx::Align::center);
            // v5.4: riga di swatch stile profile picker del kit (v7.25: prima la console)
            const std::vector<int> ord = av_order();
            const int n = static_cast<int>(ord.size());
            const float step = n > 10 ? 52.0f : 72.0f;
            for (int k = 0; k < n; ++k)
            {
                const int i = ord[static_cast<std::size_t>(k)];
                const float sx = ccx - step * (n - 1) * 0.5f + k * step, sy = ccy + 176;
                draw_av(i, sx, sy, n > 10 ? 20.0f : 24.0f, 22);
                if (i == avatar_idx_)
                    list.ring(sx, sy, n > 10 ? 26.0f : 31.0f, 4, kWhite);
                else
                    list.ring(sx, sy, n > 10 ? 26.0f : 31.0f, 2, kWhite.with_alpha(0.15f));
            }''')

# membri e helper
s = rep(s, '''    int avatar_idx_ = 0;''', '''    int avatar_idx_ = 0;
    // ---- v7.25: avatar dei profili della console (indici 8..)
    std::vector<std::string> sys_avatars_;
    mutable std::vector<std::string> av_label_store_;
    mutable std::vector<const char *> av_label_ptrs_;
    mutable int av_label_lang_ = -1;
    int av_max() const { return 7 + static_cast<int>(sys_avatars_.size()); }
    std::vector<int> av_order() const
    {
        std::vector<int> o;
        for (int k = 0; k < static_cast<int>(sys_avatars_.size()); ++k)
            o.push_back(8 + k);
        for (int k = 0; k < 8; ++k)
            o.push_back(k);
        return o;
    }
    const char *const *av_names() const
    {
        static const char *const kBase[8] = {"Aurora", "Blaze", "Comet", "Delta",
                                             "Echo",   "Flux",  "Nova",  "Pixel"};
        if (av_label_ptrs_.size() != static_cast<std::size_t>(av_max() + 1) || av_label_lang_ != lang_)
        {
            av_label_lang_ = lang_;
            av_label_store_.clear();
            for (int k = 0; k < static_cast<int>(sys_avatars_.size()); ++k)
                av_label_store_.push_back(std::string(T("PS5 profile ", "Profilo PS5 ")) + std::to_string(k + 1));
            av_label_ptrs_.assign(kBase, kBase + 8);
            for (const auto &l : av_label_store_)
                av_label_ptrs_.push_back(l.c_str());
        }
        return av_label_ptrs_.data();
    }
    void scan_sys_avatars()
    {
        static const char *kRoots[] = {"/system_data/priv/cache/profile", "/user/system_data/priv/cache/profile"};
        static const char *kNames[] = {"avatar440.png", "avatar260.png", "avatar.png", "avatar128.png",
                                       "avatar64.png"};
        sys_avatars_.clear();
        for (const char *root : kRoots)
        {
            DIR *d = ::opendir(root);
            if (!d)
            {
                PPL_I("avatar", "%s non leggibile (errno %d)", root, errno);
                continue;
            }
            while (dirent *de = ::readdir(d))
            {
                if (de->d_name[0] == '.' || sys_avatars_.size() >= 8)
                    continue;
                for (const char *nm : kNames)
                {
                    const std::string p = std::string(root) + "/" + de->d_name + "/" + nm;
                    struct stat st {};
                    if (::stat(p.c_str(), &st) == 0 && st.st_size > 0)
                    {
                        sys_avatars_.push_back(p);
                        PPL_I("avatar", "avatar della console: %s (%lld B)", p.c_str(),
                              static_cast<long long>(st.st_size));
                        break;
                    }
                }
            }
            ::closedir(d);
            if (!sys_avatars_.empty())
                break;
        }
        PPL_I("avatar", "avatar dei profili PS5 trovati: %zu", sys_avatars_.size());
        av_label_ptrs_.clear();
    }''')
save('src/concepts/psplay.cpp', s)
print('patch_v725_f_avatars: ok')
