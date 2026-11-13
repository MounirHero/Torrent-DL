# v7.34: icone play corrette, L1/R1 nelle notifiche, picture-in-picture con R3
#  - i triangoli "play" puntavano in alto (angolo 0 = vertice in alto nel kit): helper tri_dir()
#    che orienta (destra/sinistra) e dimensiona; player video, miniplayer delle notifiche;
#    il player audio mostrava il testo "|>"/"||" (e una vecchia scritta segnaposto): ora icone
#  - pannello notifiche, voce in riproduzione: L1/R1 = brano precedente/successivo (musica)
#  - picture-in-picture: R3 dal video lo riduce in un riquadro e torna alla pagina da cui era
#    stato aperto; R3 di nuovo riapre il video; levetta destra = posizione del riquadro.
#    Prima il riquadro mostrava un fotogramma fermo (i fotogrammi si caricavano solo nella
#    pagina video): ora il video scorre anche nel riquadro
#  - tolta la scritta "web control panel" disegnata in basso a destra sopra ogni pagina
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# ---- triangoli orientati
s = rep(s, '''                list.triangle({x - 16, cy - 9, 12, 18}, kWhite, 0.0f, 3.14159f);
                x += 74;''', '''                tri_dir(list, x - 10, cy, 12, 18, -1, kWhite); // v7.34: verso sinistra
                x += 74;''')
s = rep(s, '''            else
                list.triangle({x, cy - 22, 36, 44}, kWhite);
            x += 74;''', '''            else
                tri_dir(list, x + 18, cy, 36, 44, 1, kWhite); // v7.34: play verso destra
            x += 74;''')
s = rep(s, '''                list.triangle({x + 40, cy - 9, 12, 18}, kWhite);''',
        '''                tri_dir(list, x + 46, cy, 12, 18, 1, kWhite); // v7.34''')
s = rep(s, '''            list.triangle({x + 4, cy - 15, 16, 30}, kWhite, 0.0f, 3.14159f);''',
        '''            tri_dir(list, x + 12, cy, 16, 30, -1, kWhite); // v7.34: cono dell'altoparlante''')
s = rep(s, '''                else
                    list.triangle({ix, iy, 18, 20}, kWhite);''', '''                else
                    tri_dir(list, ix + 9, iy + 10, 18, 20, 1, kWhite); // v7.34''')
s = rep(s, '''        ui::text(list, fonts.display, playing_ ? "|>" : "||", screen.cx(), screen.cy() - 60,
                 120, kWhite.with_alpha(0.25f), gfx::Align::center);
        ui::text(list, fonts.regular, "Decoder ffmpeg in integrazione \\xC2\\xB7 controlli attivi",
                 screen.cx(), screen.cy() + 60, 24, kWhite.with_alpha(0.45f),''', '''        // v7.34: icona vera (prima il testo "|>"/"||")
        if (playing_)
        {
            list.rounded_rect({screen.cx() - 40, screen.cy() - 120, 28, 120}, 6, kWhite.with_alpha(0.3f));
            list.rounded_rect({screen.cx() + 12, screen.cy() - 120, 28, 120}, 6, kWhite.with_alpha(0.3f));
        }
        else
            tri_dir(list, screen.cx() + 6, screen.cy() - 60, 100, 120, 1, kWhite.with_alpha(0.3f));
        ui::text(list, fonts.regular, media_name_.c_str(),
                 screen.cx(), screen.cy() + 60, 24, kWhite.with_alpha(0.45f),''')

# ---- notifiche: L1/R1 brano precedente/successivo
s = rep(s, '''        if (cur.kind == 1 && input.is_pressed(Action::confirm)) // v7.29: miniplayer: pausa''',
        '''        if (cur.kind == 1 && bgm_on_ && (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next)))
        {
            bgm_skip(input.is_pressed(Action::page_next) ? 1 : -1, &feedback); // v7.34
            return;
        }
        if (cur.kind == 1 && input.is_pressed(Action::confirm)) // v7.29: miniplayer: pausa''')
s = rep(s, '''                         T("Cross: pause/play  \\xC2\\xB7  Triangle: open", "Croce: pausa/play  \\xC2\\xB7  Triangolo: apri"),''',
        '''                         bgm_on_ ? T("Cross: pause/play  \\xC2\\xB7  L1/R1: previous/next  \\xC2\\xB7  Triangle: open",
                                     "Croce: pausa/play  \\xC2\\xB7  L1/R1: brano prec./succ.  \\xC2\\xB7  Triangolo: apri")
                                 : T("Cross: pause/play  \\xC2\\xB7  Triangle: open", "Croce: pausa/play  \\xC2\\xB7  Triangolo: apri"),''')

# ---- picture-in-picture
s = rep(s, '''        if (ime_active_)
            ; // la tastiera di sistema ha il controller
        else if (notif_open_) // v7.25: il pannello notifiche prende il controller''', '''        if (ime_active_)
            ; // la tastiera di sistema ha il controller
        else if (!kbd_open_ && pip_update(input, feedback)) // v7.34: R3 / levetta destra
            ;
        else if (notif_open_) // v7.25: il pannello notifiche prende il controller''')
s = rep(s, '''        if (pip_ && playing_ && page_ != Page::video && video_tex_ != 0)
        {
            const Rect pr{1424, 800, 460, 258};''', '''        if (pip_ && page_ != Page::video && video_tex_ != 0)
        {
            // v7.34: il video scorre anche nel riquadro (prima fotogramma fermo)
            {
                std::vector<unsigned char> rgba;
                int vw = 0, vh = 0;
                if (video_.grab_video(rgba, vw, vh) && vw == fg_w_ && vh == fg_h_)
                {
                    glBindTexture(GL_TEXTURE_2D, video_tex_);
                    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, vw, vh, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
                }
            }
            const Rect pr{pip_x_, pip_y_, 460, 258};''')
s = rep(s, '''            frame.overlay.bordered_rect(pr, 12, Color::rgb(0x000000, 0.0f), 2,
                                        page_accent_.with_alpha(0.7f));
        }''', '''            frame.overlay.bordered_rect(pr, 12, Color::rgb(0x000000, 0.0f), 2,
                                        page_accent_.with_alpha(0.7f));
            if (!playing_)
                tri_dir(frame.overlay, pr.cx(), pr.cy(), 40, 48, 1, kWhite.with_alpha(0.85f));
            ui::text(frame.overlay, context_.fonts.regular, T("R3: full screen  \\xC2\\xB7  right stick: move", "R3: schermo intero  \\xC2\\xB7  levetta destra: sposta"),
                     pr.cx(), pr.y + pr.h + 22, 15, kWhite.with_alpha(0.6f), gfx::Align::center);
        }''')
s = rep(s, '''        // QR persistente del Web Panel in basso a destra
        if (webpanel_.running() && !kbd_open_)
        {
            // v6.2: QR solo nell'hero home (era doppio)
            ui::text(frame.overlay, context_.fonts.regular, "web control panel",
                     1920 - 36 - 92 - 16, 1080 - 26 - 44, 17, kWhite.with_alpha(0.55f),
                     gfx::Align::right);
        }''', '''        // v7.34: tolta la scritta "web control panel" in basso a destra (sopra ogni pagina)''')

# ---- helper + stato
s = rep(s, '''    void close_page(app::Feedback &feedback)
    {''', '''    // v7.34: triangolo orientato (dir 1 = destra, -1 = sinistra) centrato in cx,cy, largo w e alto h
    static void tri_dir(gfx::DrawList &list, float cx, float cy, float w, float h, int dir, Color c)
    {
        // nel kit l'angolo 0 ha il vertice in alto; ruotando di 90 gradi il riquadro si scambia
        list.triangle({cx - h * 0.5f, cy - w * 0.5f, h, w}, c, 0.0f, dir > 0 ? 1.5707963f : -1.5707963f);
    }
    // v7.34: picture-in-picture (R3) e posizione con la levetta destra; true = input consumato
    bool pip_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (page_ == Page::emuplay)
            return false;
        if (input.is_pressed(Action::r3))
        {
            if (page_ == Page::video && video_.active())
            {
                pip_ = true;
                vopt_open_ = false;
                vexit_open_ = false;
                page_ = sx_return_ ? sx_return_page_ : from_iptv_ ? Page::iptv : Page::home;
                apply_palette(false);
                feedback.play(audio::Cue::modal_close, 0.8f);
                return true;
            }
            if (pip_ && page_ != Page::video)
            {
                pip_ = false;
                page_ = Page::video;
                osd_t_ = 0.0f;
                apply_palette(false);
                feedback.play(audio::Cue::modal_open, 0.8f);
                return true;
            }
        }
        if (pip_ && page_ != Page::video && (input.stick2_x != 0.0f || input.stick2_y != 0.0f))
        {
            pip_x_ = std::clamp(pip_x_ + input.stick2_x * 14.0f, 0.0f, gfx::kVirtualWidth - 460.0f);
            pip_y_ = std::clamp(pip_y_ + input.stick2_y * 14.0f, 0.0f, gfx::kVirtualHeight - 290.0f);
        }
        return false;
    }

    void close_page(app::Feedback &feedback)
    {''')
s = rep(s, '''    bool vopt_open_ = false, pip_ = false;''', '''    bool vopt_open_ = false, pip_ = false;
    float pip_x_ = 1424.0f, pip_y_ = 620.0f; // v7.34: sopra il logo in basso a destra''')
save('src/concepts/psplay.cpp', s)
print('patch_v734_a_player_ui: ok')
