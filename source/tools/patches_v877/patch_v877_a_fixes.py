# v8.77 (a): fixes from the v8.76 test, before the planned list.
#  Video:
#   - black screen on a film: the v8.76 log shows the film opened (h264 1920x1080, 2496 s) and 3.6 s later "seek 70092 s"
#     -> "end of stream": the resume read from resume.txt was applied blindly (an earlier session had saved a position past
#     the end). Resume now waits until the length is known and is used only inside the film; a bad one is dropped. A position
#     is saved only when it lies inside the film.
#   - stutter: "427 frames dropped late" of 2400 on a 1080p h264 film. The video decoder was opened with thread_count 0
#     (FFmpeg's automatic count, which on the PS5 may be 1). Now 6 threads, frame + slice threading; logged.
#  Home: the game's pic0/pic1 was drawn a second time inside the hero and the hero's scrim darkened the full-screen game art.
#   The hero shows no game picture any more and its scrim is lighter on game tiles: the beautiful background is back.
#  Notifications: the "now playing" entry can be removed (Square) and removing it stops playback.
#  Control center at the top of the notification panel: Volume and Brightness (Up from the first notification, Left/Right).
#   Brightness dims the whole app, films included, 30-100% (the TV's own brightness is not available to apps).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
v = load('src/psplay/video_engine_ps5.hpp')
v = rep(v, '''        if (threads > 0)
            d->thread_count = threads;
        if (avcodec_open2(d, c, nullptr) < 0)''', '''        if (threads > 0)
            d->thread_count = threads;
        if (threads > 1)
            d->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE; // v8.77: films decoded on several cores
        if (avcodec_open2(d, c, nullptr) < 0)''')
v = rep(v, '''            vdec_ = open_decoder(fmt_->streams[vs_], 0); // 0 = thread automatici di ffmpeg''', '''            vdec_ = open_decoder(fmt_->streams[vs_], 6); // v8.77: 6 threads (0 = FFmpeg's automatic count, 1 on the PS5?)
            if (vdec_) PPL_I("video", "video decoder %s: %d threads, type %d", vdec_->codec ? vdec_->codec->name : "?", vdec_->thread_count, vdec_->thread_type);''')
save('src/psplay/video_engine_ps5.hpp', v)
s = load('src/concepts/psplay.cpp')
# resume: wait for the length, use it only inside the film
s = rep(s, '''                            const int sec = std::atoi(s.substr(media_path_.size() + 1).c_str());
                            if (sec > 10)
                            {
                                video_.seek_rel(sec);
                                store_note_ = T("Resumed from ", "Ripreso da ") +
                                              std::to_string(sec / 60) + " min";
                            }
                            break;''', '''                            const int sec = std::atoi(s.substr(media_path_.size() + 1).c_str());
                            if (sec > 10)
                                resume_pending_ = sec; // v8.77: applied once the length is known, only inside the film
                            break;''')
s = rep(s, '''        // v7.1: resume automatico da resume.txt
        if (page_ == Page::video && playing_ && !resume_checked_)''', '''        if (resume_pending_ > 0 && page_ == Page::video && video_.duration() > 0) // v8.77
        {
            const double dur = video_.duration();
            if (resume_pending_ < dur - 15.0)
            {
                video_.seek_rel(resume_pending_ - video_.position());
                store_note_ = T("Resumed from ", "Ripreso da ") + std::to_string(resume_pending_ / 60) + " min";
            }
            else
            {
                PPL_W("video", "saved position %d s is past the end (%.0f s): starting from the beginning", resume_pending_, dur);
                store_note_ = T("The saved position was not valid: starting from the beginning", "La posizione salvata non era valida: si parte dall'inizio");
            }
            resume_pending_ = 0;
        }
        else if (resume_pending_ > 0 && page_ != Page::video)
            resume_pending_ = 0;
        // v7.1: resume automatico da resume.txt
        if (page_ == Page::video && playing_ && !resume_checked_)''')
s = rep(s, '''                if (!media_path_.empty() && video_.position() > 10)
                {
                    std::vector<std::string> lines;''', '''                if (!media_path_.empty() && video_.position() > 10 && video_.duration() > 0 &&
                    video_.position() < video_.duration() - 15.0) // v8.77: only a position inside the film
                {
                    std::vector<std::string> lines;''')
# hero: no game picture, lighter scrim on game tiles
s = rep(s, '''            for (const char *p : {"/pic1.png", "/pic0.png"})
                if (h.bg.empty() && ::access(("/user/appmeta/" + tid + p).c_str(), R_OK) == 0) h.bg = "/user/appmeta/" + tid + p;
''', '''            // v8.77: no picture here - the game's art is the full-screen home background (draw_home_backdrop)
''')
s = rep(s, '''        list.gradient_rect_h({0, 372, 1240, 452}, 0, Color::rgb(0x000000, 0.42f), Color::rgb(0x000000, 0.0f));''',
        '''        list.gradient_rect_h({0, 372, 1240, 452}, 0, Color::rgb(0x000000, hero_is_tid(tile.data) ? 0.24f : 0.42f), Color::rgb(0x000000, 0.0f)); // v8.77: lighter on game art''')
# media notification: removable, removing stops playback
s = rep(s, '''            e.kind = 1;
            v.push_back(std::move(e));''', '''            e.kind = 1;
            e.removable = true; // v8.77: removing it stops playback
            v.push_back(std::move(e));''')
s = rep(s, '''        else if (e.kind == 5)
            notif_hidden_updates_.insert(e.title);
        else
            return false;''', '''        else if (e.kind == 5)
            notif_hidden_updates_.insert(e.title);
        else if (e.kind == 1) // v8.77: stop what is playing
        {
            if (bgm_on_) bgm_stop();
            else { video_.close(); playing_ = false; }
            if (context_.mixer && !user_music_.current().empty()) user_music_.stop_file(*context_.mixer);
            media_name_.clear();
            media_path_.clear();
            if (page_ == Page::video || page_ == Page::player) page_ = Page::home;
        }
        else
            return false;''')
# control center: input
s = rep(s, '''        const auto v = notif_entries();
        const int n = static_cast<int>(v.size());
        if (n == 0)
            return;
        notif_focus_ = std::clamp(notif_focus_, 0, n - 1);''', '''        const auto v = notif_entries();
        const int n = static_cast<int>(v.size());
        const bool up = input.is_pressed(Action::up) || (input.nav == Direction::up && input.nav_from_stick);
        const bool down = input.is_pressed(Action::down) || (input.nav == Direction::down && input.nav_from_stick);
        if (n == 0 && notif_focus_ >= 0) notif_focus_ = -2; // v8.77: the controls work with no notifications
        if (notif_focus_ >= 0 && up && notif_focus_ == 0) { notif_focus_ = -1; feedback.play(audio::Cue::focus, 0.8f); return; }
        if (notif_focus_ < 0) // v8.77: control center - -2 volume, -1 brightness
        {
            notif_focus_ = std::clamp(notif_focus_, -2, -1);
            if (up && notif_focus_ == -1) { notif_focus_ = -2; feedback.play(audio::Cue::focus, 0.8f); }
            else if (down) { if (notif_focus_ == -2) notif_focus_ = -1; else if (n > 0) notif_focus_ = 0; feedback.play(audio::Cue::focus, 0.8f); }
            const int d = input.nav == Direction::right ? 1 : input.nav == Direction::left ? -1 : 0;
            if (d != 0)
            {
                if (notif_focus_ == -2)
                {
                    int &mv = context_.settings.music_volume;
                    mv = std::clamp(mv + d, 0, 10);
                    if (context_.mixer) { const float g = mv / 10.0f; context_.mixer->set_stream_gain(0, g, 0.05f); context_.mixer->set_stream_gain(1, g, 0.05f); }
                    context_.settings_changed = true;
                }
                else
                {
                    ui_brightness_ = std::clamp(ui_brightness_ + d * 5, 30, 100);
                    if (FILE *bf = std::fopen(psplay::dp("/data/ps_play/config/brightness.txt"), "wb")) { std::fprintf(bf, "%d\\n", ui_brightness_); std::fclose(bf); }
                }
                feedback.play(audio::Cue::focus, 0.7f);
            }
            return;
        }
        notif_focus_ = std::clamp(notif_focus_, 0, n - 1);''')
# control center: drawing
s = rep(s, '''        const Rect panel{300, -660.0f + 660.0f * notif_slide_, 1320, 640};''', '''        const Rect panel{300, -800.0f + 800.0f * notif_slide_, 1320, 780}; // v8.77: + control center''')
s = rep(s, '''        ui::text(list, fonts.display, T("Notifications", "Notifiche"), panel.x + 40, panel.y + 66, 46, kWhite);
        const auto v = notif_entries();''', '''        ui::text(list, fonts.display, T("Notifications", "Notifiche"), panel.x + 40, panel.y + 66, 46, kWhite);
        { // v8.77: control center - volume and brightness
            const float cw = (panel.w - 64 - 16) / 2.0f;
            for (int k = 0; k < 2; ++k)
            {
                const Rect c{panel.x + 32 + k * (cw + 16), panel.y + 92, cw, 84};
                const bool sel = notif_focus_ == (k == 0 ? -2 : -1);
                const float frac = k == 0 ? context_.settings.music_volume / 10.0f : (ui_brightness_ - 30) / 70.0f;
                const int pct = k == 0 ? context_.settings.music_volume * 10 : ui_brightness_;
                list.rounded_rect(c, 22, sel ? page_accent_.with_alpha(0.22f) : kWhite.with_alpha(0.07f));
                if (sel) list.bordered_rect(c, 22, Color::rgb(0x000000, 0.0f), 2, page_accent_);
                ui::text(list, fonts.semibold, k == 0 ? T("Volume", "Volume") : T("Brightness", "Luminosita'"), c.x + 24, c.y + 34, 21, kWhite);
                ui::text(list, fonts.regular, (std::to_string(pct) + "%").c_str(), c.x + c.w - 24, c.y + 34, 20, kWhite.with_alpha(0.7f), gfx::Align::right);
                const Rect tr{c.x + 24, c.y + 54, c.w - 48, 12};
                list.rounded_rect(tr, 6, kWhite.with_alpha(0.14f));
                list.rounded_rect({tr.x, tr.y, std::max(12.0f, tr.w * frac), tr.h}, 6, sel ? page_accent_ : kWhite.with_alpha(0.8f));
            }
        }
        const auto v = notif_entries();''')
s = rep(s, '''            list.rounded_rect({panel.x + 32, panel.y + 150, panel.w - 64, 120}, 18, kWhite.with_alpha(0.06f));
            ui::text(list, fonts.semibold, T("NO ACTIVITY", "NESSUNA ATTIVITÀ IN CORSO"), panel.cx(),
                     panel.y + 202, 22, kWhite.with_alpha(0.75f), gfx::Align::center, 2.0f);''', '''            list.rounded_rect({panel.x + 32, panel.y + 238, panel.w - 64, 120}, 18, kWhite.with_alpha(0.06f));
            ui::text(list, fonts.semibold, T("NO ACTIVITY", "NESSUNA ATTIVITÀ IN CORSO"), panel.cx(),
                     panel.y + 290, 22, kWhite.with_alpha(0.75f), gfx::Align::center, 2.0f);''')
s = rep(s, '''                     panel.cx(), panel.y + 240, 18, kWhite.with_alpha(0.45f), gfx::Align::center);
        }
        // finestra scorrevole di 5 voci attorno al focus''', '''                     panel.cx(), panel.y + 328, 18, kWhite.with_alpha(0.45f), gfx::Align::center);
        }
        // finestra scorrevole di 5 voci attorno al focus''')
s = rep(s, '''        float y = panel.y + 112.0f;
        std::string last_section;''', '''        float y = panel.y + 200.0f; // v8.77: under the control center
        std::string last_section;''')
s = rep(s, '''            const bool sel = i == focus;
            list.rounded_rect(row, 14, sel ? page_accent_.with_alpha(0.22f) : kWhite.with_alpha(0.06f));''', '''            const bool sel = notif_focus_ >= 0 && i == focus; // v8.77: not while a control is selected
            list.rounded_rect(row, 14, sel ? page_accent_.with_alpha(0.22f) : kWhite.with_alpha(0.06f));''')
# brightness overlay + persistence
s = rep(s, '''        draw_voice(frame.overlay); // v8.72: "Listening..." while L3 is held''', '''        draw_voice(frame.overlay); // v8.72: "Listening..." while L3 is held
        if (ui_brightness_ < 100) // v8.77: brightness from the control center (whole app, films too)
            frame.overlay.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x000000, (100 - ui_brightness_) / 100.0f));''')
s = rep(s, '''            if (FILE *vf = std::fopen(psplay::dp("/data/ps_play/config/voice.txt"), "rb")) // v8.72''', '''            if (FILE *bf = std::fopen(psplay::dp("/data/ps_play/config/brightness.txt"), "rb")) // v8.77
            { int b = 100; if (std::fscanf(bf, "%d", &b) == 1) ui_brightness_ = std::clamp(b, 30, 100); std::fclose(bf); }
            if (FILE *vf = std::fopen(psplay::dp("/data/ps_play/config/voice.txt"), "rb")) // v8.72''')
s = rep(s, '''    int voice_on_ = 0;''', '''    int voice_on_ = 0;
    int ui_brightness_ = 100; // v8.77: control center brightness, 30..100
    int resume_pending_ = 0;  // v8.77: resume position waiting for the film's length''')
save('src/concepts/psplay.cpp', s)
print('patch_v877_a_fixes: ok')
