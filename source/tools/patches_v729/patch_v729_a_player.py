# v7.29: player video stile Netflix, conferma di uscita, zapping IPTV, volume
#  - interfaccia a scomparsa (3,5 s senza tasti; sempre visibile in pausa)
#  - titolo grande in alto a sinistra (IPTV: LIVE + numero canale)
#  - barra di avanzamento ROSSA con trascorso e rimanente; IPTV: badge LIVE
#  - controlli: -10 s, play/pausa, +10 s, barra volume
#  - tasti: video  Sx/Dx = -/+10 s, Su/Giu' = volume
#           IPTV   Su/Giu' = canale precedente/successivo (zapping), Sx/Dx = volume
#  - Cerchio: "Uscire dalla riproduzione?" (Croce esce, Cerchio continua); dall'IPTV si torna
#    alla lista dei canali
#  - corretto: chiudere il menu Opzioni con Cerchio faceva uscire anche dal video
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')

# ---------------------------------------------------------------- input
s = rep(s, '''        case Page::video:
            // v7.0: menu Options del player
            if (input.is_pressed(Action::menu))''', '''        case Page::video:
            // v7.29: tempi dell'interfaccia, volume, conferma di uscita
            osd_t_ += 1.0f / 60.0f;
            zap_t_ += 1.0f / 60.0f;
            vol_t_ += 1.0f / 60.0f;
            if (input.nav != Direction::none || input.is_pressed(Action::confirm) ||
                input.is_pressed(Action::back) || input.is_pressed(Action::page_prev) ||
                input.is_pressed(Action::page_next) || input.is_pressed(Action::north) ||
                input.is_pressed(Action::menu))
                osd_t_ = 0.0f;
            vol_apply_t_ += 1.0f / 60.0f;
            if (vol_apply_t_ > 0.5f && context_.mixer)
            {
                vol_apply_t_ = 0.0f; // altri punti riportano lo slot 1 a 1.0: si riapplica
                context_.mixer->set_stream_gain(1, vol_, 0.05f);
            }
            if (vexit_open_)
            {
                page_ate_back_ = true;
                if (input.is_pressed(Action::confirm))
                {
                    vexit_open_ = false;
                    video_exit(feedback);
                }
                else if (input.is_pressed(Action::back))
                {
                    vexit_open_ = false;
                    feedback.play(audio::Cue::modal_close, 0.8f);
                }
                break;
            }
            if (input.is_pressed(Action::back) && !vopt_open_)
            {
                vexit_open_ = true;
                page_ate_back_ = true;
                feedback.play(audio::Cue::modal_open, 0.85f);
                break;
            }
            if (!vopt_open_ && input.nav != Direction::none)
            {
                const bool vert = input.nav == Direction::up || input.nav == Direction::down;
                const int d = input.nav == Direction::up || input.nav == Direction::right ? 1 : -1;
                if (from_iptv_ && vert)
                    iptv_zap(input.nav == Direction::up ? -1 : 1, feedback);
                else if (vert || from_iptv_)
                {
                    vol_ = std::clamp(vol_ + d * 0.1f, 0.0f, 1.0f);
                    vol_t_ = 0.0f;
                    if (context_.mixer)
                        context_.mixer->set_stream_gain(1, vol_, 0.05f);
                    feedback.play(audio::Cue::slider, 0.6f);
                }
                else
                {
                    video_.seek_rel(d * 10);
                    feedback.play(audio::Cue::focus, 0.8f);
                }
            }
            // v7.0: menu Options del player
            if (input.is_pressed(Action::menu))''')
s = rep(s, '''                if (input.is_pressed(Action::back))
                {
                    vopt_open_ = false;
                    feedback.play(audio::Cue::modal_close, 0.8f);
                }
                break;
            }
            if (input.is_pressed(Action::confirm))
            {
                video_.set_paused(playing_);''', '''                if (input.is_pressed(Action::back))
                {
                    vopt_open_ = false;
                    page_ate_back_ = true; // v7.29: non uscire anche dal video
                    feedback.play(audio::Cue::modal_close, 0.8f);
                }
                break;
            }
            if (input.is_pressed(Action::confirm))
            {
                video_.set_paused(playing_);''')

# IPTV -> tutto schermo: ricorda l'origine
s = rep(s, '''                page_accent_ = accent_or(Color::rgb(0x5dade2));
                page_ = Page::video;
                apply_palette(false);
                feedback.play(audio::Cue::open, 0.9f);
            }
            break;
        case Page::pkg:''', '''                page_accent_ = accent_or(Color::rgb(0x5dade2));
                page_ = Page::video;
                from_iptv_ = true; // v7.29: zapping e ritorno alla lista canali
                osd_t_ = 0.0f;
                zap_t_ = 0.0f;
                apply_palette(false);
                feedback.play(audio::Cue::open, 0.9f);
            }
            break;
        case Page::pkg:''')

# uscita dal video in una funzione (anche dalla conferma)
a = s.index('''            else if (page_ == Page::video)
            {
                // v7.1: resume per-titolo''')
body_start = s.index('{', a) + 1
e = s.index('''            else if (page_ == Page::catalog)''', a)
body = s[body_start:e]
body = body[:body.rstrip().rfind('}')]  # senza la graffa di chiusura del ramo
s = s[:a] + '''            else if (page_ == Page::video)
            {
                video_exit(feedback); // v7.29
            }
''' + s[e:]
# funzione
fn = '''    // v7.29: uscita dal player (Cerchio confermato o ramo generico)
    void video_exit(app::Feedback &feedback)
    {''' + body.replace('''                else
                    close_page(feedback);''', '''                else if (from_iptv_)
                {
                    page_ = Page::iptv; // v7.29: si torna alla lista canali
                    apply_palette(false);
                    feedback.play(audio::Cue::back, 0.8f);
                }
                else
                    close_page(feedback);''') + '''        from_iptv_ = false;
        vexit_open_ = false;
    }
    // v7.29: zapping IPTV (Su/Giu' durante la visione a tutto schermo)
    void iptv_zap(int d, app::Feedback &feedback)
    {
        if (channels_.empty())
            return;
        const int n = static_cast<int>(channels_.size());
        iptv_sel_ = ((iptv_sel_ + d) % n + n) % n;
        const auto &ch = channels_[static_cast<std::size_t>(iptv_sel_)];
        psplay::plog("iptv", "zapping: " + ch.name);
        media_name_ = ch.name;
        zap_t_ = 0.0f;
        if (video_.open(ch.url))
        {
            playing_ = true;
            play_time_ = 0.0f;
            if (context_.mixer)
            {
                if (!context_.mixer->swap_stream(1, &video_.ring_))
                    context_.mixer->attach_stream(1, &video_.ring_);
                context_.mixer->set_stream_gain(1, vol_, 0.05f);
            }
            feedback.play(audio::Cue::focus, 0.9f);
        }
        else
        {
            store_note_ = video_.error().empty() ? T("Stream not playable", "Stream non riproducibile") : video_.error();
            feedback.play(audio::Cue::error, 0.9f, 0.0f, 0.7f);
        }
    }

'''
s = rep(s, '''    void close_page(app::Feedback &feedback)
    {''', fn + '''    void close_page(app::Feedback &feedback)
    {''')

# ---------------------------------------------------------------- disegno
a = s.index('''        const Rect bar{0, 1000, gfx::kVirtualWidth, 80};
        list.rounded_rect(bar, 0, Color::rgb(0x05060c, 0.72f));''')
e = s.index('''    void draw_pkg(gfx::DrawList &list) const''', a)
s = s[:a] + r'''        draw_video_osd(list); // v7.29: interfaccia stile Netflix
    }

    // v7.29: interfaccia del player a scomparsa
    void draw_video_osd(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        const Color kRed = Color::rgb(0xe50914);
        const float W = gfx::kVirtualWidth, H = gfx::kVirtualHeight;
        float alpha = 1.0f;
        if (playing_ && !vopt_open_ && !vexit_open_)
            alpha = tween::clamp01((3.5f - osd_t_) / 0.35f);
        const double pos = video_.position(), dur = video_.duration();
        if (alpha > 0.01f)
        {
            list.push_opacity(alpha);
            // in alto: titolo
            list.gradient_rect({0, 0, W, 240}, 0, Color::rgb(0x000000, 0.78f), Color::rgb(0x000000, 0.0f));
            ui::text(list, fonts.display, media_name_.c_str(), kMargin, 96, 46, kWhite);
            if (from_iptv_)
            {
                char sub[64];
                std::snprintf(sub, sizeof(sub), T("Channel %d of %d", "Canale %d di %d"), iptv_sel_ + 1,
                              static_cast<int>(channels_.size()));
                list.rounded_rect({kMargin, 120, 74, 30}, 6, kRed);
                ui::text(list, fonts.semibold, "LIVE", kMargin + 37, 142, 18, kWhite, gfx::Align::center, 1.5f);
                ui::text(list, fonts.regular, sub, kMargin + 92, 143, 22, kWhite.with_alpha(0.75f));
            }
            // in basso: barra e controlli
            list.gradient_rect({0, H - 330, W, 330}, 0, Color::rgb(0x000000, 0.0f), Color::rgb(0x000000, 0.88f));
            const float ty = H - 128;
            if (!from_iptv_ && dur > 0)
            {
                const Rect track{kMargin, ty, W - 2 * kMargin - 190, 6};
                const float fr = tween::clamp01(static_cast<float>(pos / dur));
                list.rounded_rect(track, 3, kWhite.with_alpha(0.25f));
                list.rounded_rect({track.x, track.y, track.w * fr, track.h}, 3, kRed);
                list.circle(track.x + track.w * fr, track.cy(), 11, kRed);
                const double rem = dur - pos;
                char tb[48];
                std::snprintf(tb, sizeof(tb), "-%d:%02d:%02d", int(rem) / 3600, (int(rem) / 60) % 60, int(rem) % 60);
                ui::text(list, fonts.semibold, tb, W - kMargin, ty + 10, 24, kWhite, gfx::Align::right);
                std::snprintf(tb, sizeof(tb), "%d:%02d:%02d", int(pos) / 3600, (int(pos) / 60) % 60, int(pos) % 60);
                ui::text(list, fonts.regular, tb, kMargin, ty - 16, 20, kWhite.with_alpha(0.7f));
            }
            else if (from_iptv_)
            {
                list.circle(kMargin + 10, ty + 3, 8, kRed);
                ui::text(list, fonts.semibold, T("LIVE TV", "TV IN DIRETTA"), kMargin + 30, ty + 11, 22, kWhite, gfx::Align::left, 1.5f);
            }
            // controlli: -10 | play/pausa | +10 | volume
            const float cy = H - 62;
            float x = kMargin + 20;
            if (!from_iptv_)
            {
                list.ring(x + 18, cy, 22, 2.5f, kWhite);
                ui::text(list, fonts.semibold, "10", x + 18, cy + 7, 17, kWhite, gfx::Align::center);
                list.triangle({x - 16, cy - 9, 12, 18}, kWhite, 0.0f, 3.14159f);
                x += 74;
            }
            if (playing_)
            {
                list.rounded_rect({x, cy - 20, 11, 40}, 3, kWhite);
                list.rounded_rect({x + 20, cy - 20, 11, 40}, 3, kWhite);
            }
            else
                list.triangle({x, cy - 22, 36, 44}, kWhite);
            x += 74;
            if (!from_iptv_)
            {
                list.ring(x + 18, cy, 22, 2.5f, kWhite);
                ui::text(list, fonts.semibold, "10", x + 18, cy + 7, 17, kWhite, gfx::Align::center);
                list.triangle({x + 40, cy - 9, 12, 18}, kWhite);
                x += 86;
            }
            // volume: altoparlante + barra
            list.rounded_rect({x, cy - 8, 10, 16}, 2, kWhite);
            list.triangle({x + 4, cy - 15, 16, 30}, kWhite, 0.0f, 3.14159f);
            const Rect vb{x + 34, cy - 3, 150, 6};
            list.rounded_rect(vb, 3, kWhite.with_alpha(0.25f));
            list.rounded_rect({vb.x, vb.y, vb.w * vol_, vb.h}, 3, kWhite);
            char vt[16];
            std::snprintf(vt, sizeof(vt), "%d%%", static_cast<int>(vol_ * 100 + 0.5f));
            ui::text(list, fonts.regular, vt, vb.x + vb.w + 14, cy + 7, 18, kWhite.with_alpha(0.7f));
            ui::text(list, fonts.regular,
                     from_iptv_ ? T("Up/Down: channel  \xC2\xB7  Left/Right: volume  \xC2\xB7  Options: menu  \xC2\xB7  Circle: exit",
                                    "Su/Giu': canale  \xC2\xB7  Sx/Dx: volume  \xC2\xB7  Options: menu  \xC2\xB7  Cerchio: esci")
                                : T("Left/Right: -/+10s  \xC2\xB7  Up/Down: volume  \xC2\xB7  Triangle: FX  \xC2\xB7  Options: menu  \xC2\xB7  Circle: exit",
                                    "Sx/Dx: -/+10s  \xC2\xB7  Su/Giu': volume  \xC2\xB7  Triangolo: FX  \xC2\xB7  Options: menu  \xC2\xB7  Cerchio: esci"),
                     W - kMargin, cy + 7, 19, kWhite.with_alpha(0.6f), gfx::Align::right);
            list.pop_opacity();
        }
        // volume con interfaccia nascosta
        if (alpha <= 0.01f && vol_t_ < 1.5f)
        {
            const Rect pill{W - kMargin - 260, 60, 260, 56};
            list.rounded_rect(pill, 28, Color::rgb(0x000000, 0.7f));
            const Rect vb{pill.x + 30, pill.cy() - 3, 150, 6};
            list.rounded_rect(vb, 3, kWhite.with_alpha(0.25f));
            list.rounded_rect({vb.x, vb.y, vb.w * vol_, vb.h}, 3, kWhite);
            char vt[16];
            std::snprintf(vt, sizeof(vt), "%d%%", static_cast<int>(vol_ * 100 + 0.5f));
            ui::text(list, fonts.semibold, vt, pill.x + pill.w - 26, pill.cy() + 7, 20, kWhite, gfx::Align::right);
        }
        // banner del canale durante lo zapping
        if (from_iptv_ && zap_t_ < 3.0f)
        {
            const float za = tween::clamp01((3.0f - zap_t_) / 0.4f);
            list.push_opacity(za);
            const Rect zb{W - kMargin - 620, 150, 620, 120};
            list.rounded_rect(zb, 18, Color::rgb(0x0b0e17, 0.92f));
            list.bordered_rect(zb, 18, Color::rgb(0x000000, 0.0f), 2, kRed.with_alpha(0.8f));
            char num[16];
            std::snprintf(num, sizeof(num), "%d", iptv_sel_ + 1);
            ui::text(list, fonts.display, num, zb.x + 40, zb.y + 80, 52, kRed);
            ui::text(list, fonts.semibold, media_name_.c_str(), zb.x + 150, zb.y + 70, 30, kWhite);
            list.pop_opacity();
        }
        // conferma di uscita
        if (vexit_open_)
        {
            list.rounded_rect({0, 0, W, H}, 0, Color::rgb(0x000000, 0.6f));
            const Rect d{W / 2 - 380, H / 2 - 150, 760, 300};
            list.shadow({d.x, d.y + 14, d.w, d.h}, 24, 40, Color::rgb(0x000000, 0.6f));
            list.rounded_rect(d, 22, Color::rgb(0x141414, 0.98f));
            ui::text(list, fonts.display, T("Stop playback?", "Uscire dalla riproduzione?"), d.cx(), d.y + 92, 38, kWhite,
                     gfx::Align::center);
            ui::text(list, fonts.regular, media_name_.c_str(), d.cx(), d.y + 142, 22, kWhite.with_alpha(0.6f),
                     gfx::Align::center);
            const Rect yes{d.x + 60, d.y + 196, 300, 64}, no{d.x + d.w - 360, d.y + 196, 300, 64};
            list.rounded_rect(yes, 10, kRed);
            ui::draw_button(list, fonts, ui::GlyphStyle::dark(), ui::Button::cross, yes.x + 40, yes.cy(), 26);
            ui::text(list, fonts.semibold, T("Exit", "Esci"), yes.x + 80, yes.cy() + 10, 26, kWhite);
            list.rounded_rect(no, 10, kWhite.with_alpha(0.14f));
            ui::draw_button(list, fonts, ui::GlyphStyle::dark(), ui::Button::circle, no.x + 40, no.cy(), 26);
            ui::text(list, fonts.semibold, T("Keep watching", "Continua"), no.x + 80, no.cy() + 10, 26, kWhite);
        }
    }

''' + s[e:]

# membri
s = rep(s, '''    bool notif_open_ = false;''', '''    bool notif_open_ = false;
    // v7.29: player
    float osd_t_ = 0.0f, zap_t_ = 9.0f, vol_t_ = 9.0f, vol_apply_t_ = 0.0f, vol_ = 1.0f;
    bool vexit_open_ = false, from_iptv_ = false;''')
save('src/concepts/psplay.cpp', s)
print('patch_v729_a_player: ok')
