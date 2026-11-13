# v7.25: pannello notifiche navigabile col controller
# Prima: col pannello aperto l'input andava alla pagina sotto, e la sezione Download leggeva il
# vecchio downloader nativo (i download dello shop/torrent passano dal motore dell'ELF, quindi
# "Nessun download" anche mentre si scaricava). Si apriva solo dalla home.
#  - elenco unico: in riproduzione, download veri (motore ELF), torrent, copie/estrazioni,
#    aggiornamenti; su/giu' scelgono, Croce apre la pagina dedicata, Cerchio/touchpad chiude
#  - touchpad apre il pannello da qualsiasi pagina (tranne video ed emulatore)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')

# dispatcher: input al pannello quando aperto; touchpad da ogni pagina
s = rep(s, '''        if (page_ == Page::home)
            update_home(input, feedback);
        else
            update_page(input, feedback);
''', '''        if (notif_open_) // v7.25: il pannello notifiche prende il controller
            notif_update(input, feedback);
        else if (page_ == Page::home)
            update_home(input, feedback);
        else
        {
            if (input.is_pressed(Action::touch) && page_ != Page::video && page_ != Page::emuplay && !kbd_open_)
                notif_toggle(feedback); // v7.25: anche fuori dalla home
            else
                update_page(input, feedback);
        }
''')

# home: usa lo stesso toggle
s = rep(s, '''            const auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - notif_last_)
                    .count() >= 400)
            {
                notif_last_ = now;
                notif_open_ = !notif_open_;
                feedback.play(notif_open_ ? audio::Cue::open : audio::Cue::modal_close, 0.8f);
            }''', '''            notif_toggle(feedback); // v7.25''')

# nuovo disegno + logica
a = s.index('    void draw_notifications(gfx::DrawList &list) const')
e = s.index('    void draw_about(gfx::DrawList &list) const')
s = s[:a] + r'''    // v7.25: voci del pannello notifiche (anche la navigazione usa questo elenco)
    struct NotifEntry
    {
        std::string section, title, sub;
        float progress = -1.0f; // <0 = niente barra
        Color col;
        Page target = Page::home;
    };
    std::vector<NotifEntry> notif_entries() const
    {
        std::vector<NotifEntry> v;
        if (!media_name_.empty())
        {
            char t[48];
            const int s0 = static_cast<int>(play_time_);
            std::snprintf(t, sizeof(t), "%s %d:%02d", playing_ ? T("Playing", "In riproduzione") : T("Paused", "In pausa"),
                          s0 / 60, s0 % 60);
            v.push_back({T("NOW PLAYING", "IN RIPRODUZIONE"), media_name_, t, -1.0f, page_accent_,
                         bgm_name_.empty() ? Page::video : Page::music});
        }
        {
            pp_dl_info info[PP_DL_MAX_ITEMS];
            const int n = pp_dl_list(info, PP_DL_MAX_ITEMS);
            for (int i = 0; i < n && v.size() < 40; ++i)
            {
                const pp_dl_info &d = info[i];
                char sub[160];
                const float frac = d.total > 0 ? static_cast<float>(d.have) / static_cast<float>(d.total) : -1.0f;
                const char *st = d.state == PP_DL_ACTIVE   ? T("downloading", "in download")
                                 : d.state == PP_DL_QUEUED ? T("queued", "in coda")
                                 : d.state == PP_DL_PAUSED ? T("paused", "in pausa")
                                 : d.state == PP_DL_DONE   ? T("completed", "completato")
                                 : d.state == PP_DL_ERROR  ? T("error", "errore")
                                                           : "";
                if (d.state == PP_DL_ACTIVE && d.kbps > 0)
                    std::snprintf(sub, sizeof(sub), "%s  %.0f%%  %.1f MB/s", st, frac > 0 ? frac * 100 : 0.0f, d.kbps / 1024.0f);
                else if (d.state == PP_DL_ERROR && d.err[0])
                    std::snprintf(sub, sizeof(sub), "%s: %s", st, d.err);
                else
                    std::snprintf(sub, sizeof(sub), "%s%s", st, frac > 0 ? "" : "");
                const Color col = d.state == PP_DL_DONE ? Color::rgb(0x58d68d)
                                  : d.state == PP_DL_ERROR ? Color::rgb(0xe74c3c)
                                                           : page_accent_;
                v.push_back({"DOWNLOAD", d.label[0] ? d.label : d.url, sub,
                             d.state == PP_DL_DONE ? 1.0f : frac, col, Page::downloads});
            }
        }
        for (int sl = 0; sl < 3; ++sl)
        {
            pp_bt_dl_status st {};
            if (pp_bt_dl_slot_status(sl, &st) != 0)
                continue;
            char sub[96];
            std::snprintf(sub, sizeof(sub), "%d%%  %d peer  %.1f MB/s%s", st.progress, st.peers_connected,
                          st.down_speed_kbps / 1024.0f, st.paused ? T("  (paused)", "  (in pausa)") : "");
            v.push_back({"TORRENT", st.name[0] ? st.name : "torrent", sub, st.progress / 100.0f,
                         st.status == 5 ? Color::rgb(0xe74c3c) : page_accent_, Page::downloads});
        }
        for (const auto &j : jobs_.snapshot())
            v.push_back({T("COPY / EXTRACT", "COPIA / ESTRAZIONE"), j.label,
                         j.state == 2 ? T("completed", "completato") : j.state == -1 ? T("error", "errore") : T("in progress", "in corso"),
                         -1.0f,
                         j.state == 2 ? Color::rgb(0x58d68d) : j.state == -1 ? Color::rgb(0xe74c3c) : Color::rgb(0xf5b041),
                         Page::files});
        for (const std::string &n : update_names_)
            v.push_back({T("UPDATES AVAILABLE", "AGGIORNAMENTI DISPONIBILI"), n, T("payload update", "aggiornamento payload"),
                         -1.0f, Color::rgb(0xf5b041), Page::payloads});
        return v;
    }
    void notif_toggle(app::Feedback &feedback)
    {
        // v101.129: debounce 400ms (doppio evento dallo stesso input fisico)
        const auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - notif_last_).count() < 400)
            return;
        notif_last_ = now;
        notif_open_ = !notif_open_;
        notif_focus_ = 0;
        feedback.play(notif_open_ ? audio::Cue::open : audio::Cue::modal_close, 0.8f);
    }
    void notif_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (input.is_pressed(Action::touch) || input.is_pressed(Action::back))
        {
            notif_last_ = std::chrono::steady_clock::time_point{};
            notif_toggle(feedback);
            return;
        }
        const auto v = notif_entries();
        const int n = static_cast<int>(v.size());
        if (n == 0)
            return;
        notif_focus_ = std::clamp(notif_focus_, 0, n - 1);
        if (input.is_pressed(Action::down) && notif_focus_ < n - 1)
        {
            ++notif_focus_;
            feedback.play(audio::Cue::focus, 0.8f);
        }
        if (input.is_pressed(Action::up) && notif_focus_ > 0)
        {
            --notif_focus_;
            feedback.play(audio::Cue::focus, 0.8f);
        }
        if (input.is_pressed(Action::confirm))
        {
            const Page target = v[static_cast<std::size_t>(notif_focus_)].target;
            notif_open_ = false;
            notif_last_ = std::chrono::steady_clock::now();
            if (target != page_)
                open_page(target, feedback);
            else
                feedback.play(audio::Cue::modal_close, 0.8f);
        }
    }

    void draw_notifications(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0,
                          Color::rgb(0x05070f, 0.55f));
        // v5.7: pannello dall'alto verso il basso
        const Rect panel{300, -660.0f + 660.0f * notif_slide_, 1320, 640};
        list.shadow({panel.x, panel.y, panel.w, panel.h}, 30, 60, Color::rgb(0x000000, 0.6f));
        list.rounded_rect(panel, 0, Color::rgb(0x0b0e17, 0.98f));
        list.bordered_rect(panel, 0, Color::rgb(0x000000, 0.0f), 2, kWhite.with_alpha(0.12f));
        ui::text(list, fonts.display, T("Notifications", "Notifiche"), panel.x + 40, panel.y + 66, 46, kWhite);
        const auto v = notif_entries();
        if (v.empty())
        {
            list.rounded_rect({panel.x + 32, panel.y + 150, panel.w - 64, 120}, 18, kWhite.with_alpha(0.06f));
            ui::text(list, fonts.semibold, T("NO ACTIVITY", "NESSUNA ATTIVITA' IN CORSO"), panel.cx(),
                     panel.y + 202, 22, kWhite.with_alpha(0.75f), gfx::Align::center, 2.0f);
            ui::text(list, fonts.regular,
                     T("Downloads, playback and updates will appear here",
                       "Download, riproduzioni e aggiornamenti appariranno qui"),
                     panel.cx(), panel.y + 240, 18, kWhite.with_alpha(0.45f), gfx::Align::center);
        }
        // finestra scorrevole di 5 voci attorno al focus
        const int n = static_cast<int>(v.size());
        const int focus = std::clamp(notif_focus_, 0, std::max(0, n - 1));
        constexpr int kRows = 5;
        const int first = std::clamp(focus - kRows / 2, 0, std::max(0, n - kRows));
        float y = panel.y + 112.0f;
        std::string last_section;
        for (int i = first; i < n && i < first + kRows; ++i)
        {
            const NotifEntry &e = v[static_cast<std::size_t>(i)];
            const Rect row{panel.x + 32, y, panel.w - 64, 88};
            const bool sel = i == focus;
            list.rounded_rect(row, 14, sel ? page_accent_.with_alpha(0.22f) : kWhite.with_alpha(0.06f));
            if (sel)
                list.bordered_rect(row, 14, Color::rgb(0x000000, 0.0f), 2, page_accent_);
            ui::text(list, fonts.semibold, e.section.c_str(), row.x + 20, row.y + 24, 14, e.col, gfx::Align::left, 2.5f);
            ui::text(list, fonts.semibold, e.title.c_str(), row.x + 20, row.y + 50, 21, kWhite);
            ui::text(list, fonts.regular, e.sub.c_str(), row.x + row.w - 20, row.y + 50, 17,
                     kWhite.with_alpha(0.6f), gfx::Align::right);
            if (e.progress >= 0.0f)
            {
                const Rect bar{row.x + 20, row.y + 68, row.w - 40, 6};
                list.rounded_rect(bar, 3, kWhite.with_alpha(0.12f));
                list.rounded_rect({bar.x, bar.y, bar.w * tween::clamp01(e.progress), bar.h}, 3, e.col);
            }
            y += 98.0f;
        }
        if (n > kRows)
        {
            char cnt[32];
            std::snprintf(cnt, sizeof(cnt), "%d / %d", focus + 1, n);
            ui::text(list, fonts.regular, cnt, panel.x + panel.w - 40, panel.y + 66, 20,
                     kWhite.with_alpha(0.5f), gfx::Align::right);
        }
        ui::text(list, fonts.regular,
                 n ? T("Up/Down: choose  \xC2\xB7  Cross: open  \xC2\xB7  Circle/Touchpad: close",
                       "Su/Giu': scegli  \xC2\xB7  Croce: apri  \xC2\xB7  Cerchio/Touchpad: chiudi")
                   : T("Circle/Touchpad: close", "Cerchio/Touchpad: chiudi"),
                 panel.cx(), panel.y + panel.h - 30, 19, kWhite.with_alpha(0.45f), gfx::Align::center);
    }

''' + s[e:]
s = rep(s, '''    bool notif_open_ = false;''', '''    bool notif_open_ = false;
    int notif_focus_ = 0; // v7.25''')
save('src/concepts/psplay.cpp', s)
print('patch_v725_g_notif: ok')
