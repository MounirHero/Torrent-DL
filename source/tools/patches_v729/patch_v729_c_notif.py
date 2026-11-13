# v7.29: pannello notifiche - miniplayer e scorciatoie verso le pagine dedicate
#  - in riproduzione: miniplayer (icona play/pausa, avanzamento); Croce = pausa/riprendi,
#    Triangolo = apre la pagina Musica o il player
#  - download: barra di avanzamento; Croce = pagina info del gioco nello shop se il download
#    viene dal catalogo aperto, altrimenti pagina Download
#  - torrent: Croce = pagina Torrent
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        float progress = -1.0f; // <0 = niente barra
        Color col;
        Page target = Page::home;
    };''', '''        float progress = -1.0f; // <0 = niente barra
        Color col;
        Page target = Page::home;
        int kind = 0;    // v7.29: 1 riproduzione, 2 download, 3 torrent, 4 copia, 5 aggiornamento
        std::string key; // v7.29: etichetta del download (per trovare il gioco nello shop)
    };''')
s = rep(s, '''            v.push_back({T("NOW PLAYING", "IN RIPRODUZIONE"), media_name_, t, -1.0f, page_accent_,
                         bgm_name_.empty() ? Page::video : Page::music});''', '''            const double dur = video_.duration();
            NotifEntry e{T("NOW PLAYING", "IN RIPRODUZIONE"), media_name_, t,
                         dur > 0 ? static_cast<float>(video_.position() / dur) : -1.0f, page_accent_,
                         bgm_on_ ? Page::music : page_ == Page::player ? Page::player : Page::video};
            e.kind = 1;
            v.push_back(std::move(e));''')
s = rep(s, '''                v.push_back({"DOWNLOAD", d.label[0] ? d.label : d.url, sub,
                             d.state == PP_DL_DONE ? 1.0f : frac, col, Page::downloads});''', '''                NotifEntry e{"DOWNLOAD", d.label[0] ? d.label : d.url, sub,
                             d.state == PP_DL_DONE ? 1.0f : frac, col, Page::downloads};
                e.kind = 2;
                e.key = d.label;
                v.push_back(std::move(e));''')
s = rep(s, '''            v.push_back({"TORRENT", st.name[0] ? st.name : "torrent", sub, st.progress / 100.0f,
                         st.status == 5 ? Color::rgb(0xe74c3c) : page_accent_, Page::downloads});''', '''            NotifEntry e{"TORRENT", st.name[0] ? st.name : "torrent", sub, st.progress / 100.0f,
                         st.status == 5 ? Color::rgb(0xe74c3c) : page_accent_, Page::torrent};
            e.kind = 3;
            v.push_back(std::move(e));''')
# azioni
s = rep(s, '''        if (input.is_pressed(Action::confirm))
        {
            const Page target = v[static_cast<std::size_t>(notif_focus_)].target;
            notif_open_ = false;''', '''        const NotifEntry &cur = v[static_cast<std::size_t>(notif_focus_)];
        if (cur.kind == 1 && input.is_pressed(Action::confirm)) // v7.29: miniplayer: pausa
        {
            if (bgm_on_ || video_.active())
            {
                video_.set_paused(!video_.paused());
                playing_ = !video_.paused();
            }
            else
            {
                playing_ = !playing_;
                user_music_.set_paused(!playing_);
            }
            feedback.play(audio::Cue::toggle, 0.8f);
            return;
        }
        if (cur.kind == 2 && input.is_pressed(Action::confirm)) // v7.29: pagina del gioco
        {
            for (std::size_t i = 0; i < shop_items_.size(); ++i)
                if (!cur.key.empty() && (shop_items_[i].name == cur.key || shop_items_[i].name + ".pkg" == cur.key))
                {
                    notif_open_ = false;
                    notif_last_ = std::chrono::steady_clock::now();
                    shop_item_idx_ = static_cast<int>(i);
                    shop_mirror_ = 0;
                    page_ = Page::shopitem;
                    apply_palette(false);
                    feedback.play(audio::Cue::open, 0.9f);
                    return;
                }
        }
        if (input.is_pressed(Action::confirm) || (cur.kind == 1 && input.is_pressed(Action::north)))
        {
            const Page target = cur.target;
            notif_open_ = false;''')
# disegno: icona play/pausa sulla riga del miniplayer + aiuto
s = rep(s, '''            ui::text(list, fonts.semibold, e.section.c_str(), row.x + 20, row.y + 24, 14, e.col, gfx::Align::left, 2.5f);''',
        '''            ui::text(list, fonts.semibold, e.section.c_str(), row.x + 20, row.y + 24, 14, e.col, gfx::Align::left, 2.5f);
            if (e.kind == 1) // v7.29: miniplayer
            {
                const float ix = row.x + row.w - 420, iy = row.y + 22;
                if (playing_)
                {
                    list.rounded_rect({ix, iy, 6, 20}, 2, kWhite);
                    list.rounded_rect({ix + 11, iy, 6, 20}, 2, kWhite);
                }
                else
                    list.triangle({ix, iy, 18, 20}, kWhite);
                ui::text(list, fonts.regular,
                         T("Cross: pause/play  \\xC2\\xB7  Triangle: open", "Croce: pausa/play  \\xC2\\xB7  Triangolo: apri"),
                         ix + 30, iy + 16, 15, kWhite.with_alpha(0.55f));
            }''')
save('src/concepts/psplay.cpp', s)
print('patch_v729_c_notif: ok')
