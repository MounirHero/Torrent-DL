# v8.60 (a): Moonlight, step 2 of 2 - play PC games (idea 75)
#  - pp_gamestream.c: launch / resume (https, with the 16-byte remote-input key); server info also reads
#    GfeVersion and ServerCodecModeSupport.
#  - src/psplay/moonlight_stream.hpp: the streaming session - H.264 1080p60 20 Mbit/s decoded by FFmpeg (slice
#    threads, low delay) to RGBA; Opus audio to mixer stream 1 while streaming; pad sent when it changes.
#  - Cross on a game: starts it on the PC (or resumes it if it is the one already running) and streams it
#    full screen. Every button goes to the game; hold L1 + R1 + Options for a second to leave (the game
#    keeps running on the PC; choosing it again resumes it).
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
F = os.path.join(HERE, 'files')
for f in ('pp_gamestream.c', 'pp_gamestream.h'):
    shutil.copyfile(os.path.join(F, f), os.path.join(ROOT, 'src/ppcore', f))
shutil.copyfile(os.path.join(F, 'moonlight_stream.hpp'), os.path.join(ROOT, 'src/psplay/moonlight_stream.hpp'))
s = load('src/concepts/psplay.cpp')
s = rep(s, '''extern "C" const char *LiGetLaunchUrlQueryParameters(void); // v8.59: moonlight-common-c (streaming in v8.60)''',
        '''#include "psplay/moonlight_stream.hpp" // v8.60: Moonlight streaming''')
s = rep(s, '''        PPL_I("moonlight", "streaming library linked (%s)", LiGetLaunchUrlQueryParameters());''', '')
s = rep(s, '''        if (p.rfind("app:", 0) == 0)
        {
            store_note_ = T("Playing PC games arrives in the next version (v8.60): pairing and the game list are ready",
                            "Giocare ai giochi del PC arriva nella prossima versione (v8.60): abbinamento ed elenco giochi sono pronti");
            return true;
        }''', '''        if (p.rfind("app:", 0) == 0) // v8.60: play it
        {
            tool_open_ = false;
            tool_gen_++;
            ml_start(ml_host_, std::atoi(p.c_str() + 4));
            feedback.play(audio::Cue::open, 0.9f);
            return true;
        }''')
impl = r'''    // ================= v8.60: Moonlight streaming =================
    bool ml_play_ = false;
    std::atomic<int> ml_phase_{0}; // 0 starting the game on the PC, 1 stream started, 2 could not start
    std::string ml_err_;
    std::mutex ml_mx_;
    double ml_hint_t_ = 0, ml_combo_t_ = -1, ml_send_t_ = 0;
    int ml_last_btn_ = -1;
    unsigned char ml_last_lt_ = 0, ml_last_rt_ = 0;
    short ml_last_s_[4] = {0, 0, 0, 0};
    mutable unsigned ml_tex_ = 0;
    mutable int ml_tw_ = 0, ml_th_ = 0;
    std::thread ml_launch_th_;
    void ml_start(const std::string &host, int appid)
    {
        ml_play_ = true;
        ml_phase_.store(0);
        { std::lock_guard<std::mutex> lk(ml_mx_); ml_err_.clear(); }
        ml_hint_t_ = clock_;
        ml_combo_t_ = -1;
        ml_last_btn_ = -1;
        if (context_.mixer) { context_.mixer->swap_stream(1, &psplay::MoonlightStream::get().ring()); context_.mixer->set_stream_gain(1, 1.0f, 0.0f); }
        psplay::MoonlightStream::get().log_sink = [](const char *t) { PPL_I("moonlight", "%s", t); };
        if (ml_launch_th_.joinable()) ml_launch_th_.join();
        const std::string dir = ml_dir();
        ml_launch_th_ = std::thread([this, host, appid, dir] {
            psplay::log::thread_enter("ml_launch");
            pp_gs_init(dir.c_str());
            pp_gs_info in{};
            char err[300] = "", url[512] = "";
            if (pp_gs_serverinfo(host.c_str(), 1, &in, err, sizeof(err)) != 0)
            { std::lock_guard<std::mutex> lk(ml_mx_); ml_err_ = std::string("PC not reachable: ") + err; ml_phase_.store(2); return; }
            unsigned char key[16];
            std::random_device rd;
            for (auto &k : key) k = static_cast<unsigned char>(rd() & 0xff);
            const int keyid = static_cast<int>(rd() & 0x7fffffff);
            const bool resume = in.current_game != 0 && in.current_game == appid;
            PPL_I("moonlight", "%s app %d on %s (%s, gfe %s, codecs %d, running %d)", resume ? "resume" : "launch", appid, host.c_str(),
                  in.appversion, in.gfeversion, in.codec_support, in.current_game);
            if (pp_gs_launch(host.c_str(), appid, resume, 1920, 1080, 60, key, keyid, url, sizeof(url), err, sizeof(err)) != 0)
            {
                std::lock_guard<std::mutex> lk(ml_mx_);
                ml_err_ = std::string(in.current_game && !resume ? "another game is running on the PC: close it there first. " : "") + err;
                ml_phase_.store(2);
                return;
            }
            psplay::MoonlightStream::get().start(host, in.appversion, in.gfeversion, url, in.codec_support, 1920, 1080, 60, 20000, key, keyid);
            ml_phase_.store(1);
        });
    }
    void ml_close()
    {
        if (ml_launch_th_.joinable()) ml_launch_th_.join();
        psplay::MoonlightStream::get().stop();
        if (context_.mixer) { context_.mixer->swap_stream(1, &video_.ring_); context_.mixer->set_stream_gain(1, 1.0f, 0.0f); }
        ml_play_ = false;
    }
    void ml_update(const InputFrame &input, float dt, app::Feedback &feedback)
    {
        (void)dt;
        auto &ms = psplay::MoonlightStream::get();
        const int st = ms.state();
        const bool over = ml_phase_.load() == 2 || (ml_phase_.load() == 1 && (st == psplay::MoonlightStream::failed || st == psplay::MoonlightStream::ended));
        if (over)
        {
            if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm)) { ml_close(); page_ate_back_ = true; feedback.play(audio::Cue::modal_close, 0.8f); }
            return;
        }
        // leave: hold L1 + R1 + Options for a second
        if (input.is_held(Action::page_prev) && input.is_held(Action::page_next) && input.is_held(Action::menu))
        {
            if (ml_combo_t_ < 0) ml_combo_t_ = clock_;
            else if (clock_ - ml_combo_t_ > 1.0) { ml_close(); page_ate_back_ = true; feedback.play(audio::Cue::modal_close, 0.8f); return; }
        }
        else ml_combo_t_ = -1;
        if (st != psplay::MoonlightStream::streaming) { if (input.is_pressed(Action::back) && ml_phase_.load() == 0) page_ate_back_ = true; return; }
        int b = 0;
        if (input.is_held(Action::confirm)) b |= A_FLAG;
        if (input.is_held(Action::back)) b |= B_FLAG;
        if (input.is_held(Action::west)) b |= X_FLAG;
        if (input.is_held(Action::north)) b |= Y_FLAG;
        if (input.is_held(Action::up)) b |= UP_FLAG;
        if (input.is_held(Action::down)) b |= DOWN_FLAG;
        if (input.is_held(Action::left)) b |= LEFT_FLAG;
        if (input.is_held(Action::right)) b |= RIGHT_FLAG;
        if (input.is_held(Action::page_prev)) b |= LB_FLAG;
        if (input.is_held(Action::page_next)) b |= RB_FLAG;
        if (input.is_held(Action::menu)) b |= PLAY_FLAG;
        if (input.is_held(Action::touch)) b |= BACK_FLAG;
        if (input.is_held(Action::l3)) b |= LS_CLK_FLAG;
        if (input.is_held(Action::r3)) b |= RS_CLK_FLAG;
        const unsigned char lt = static_cast<unsigned char>(std::clamp(input.trigger_l, 0.0f, 1.0f) * 255.0f);
        const unsigned char rt = static_cast<unsigned char>(std::clamp(input.trigger_r, 0.0f, 1.0f) * 255.0f);
        auto ax = [](float v) { return static_cast<short>(std::clamp(v, -1.0f, 1.0f) * 32767.0f); };
        const short sx[4] = {ax(input.stick_x), ax(-input.stick_y), ax(input.stick2_x), ax(-input.stick2_y)}; // up = positive
        const bool changed = b != ml_last_btn_ || lt != ml_last_lt_ || rt != ml_last_rt_ || std::memcmp(sx, ml_last_s_, sizeof(sx)) != 0;
        if (changed || clock_ - ml_send_t_ > 0.25)
        {
            ms.pad(b, lt, rt, sx[0], sx[1], sx[2], sx[3]);
            ml_last_btn_ = b; ml_last_lt_ = lt; ml_last_rt_ = rt; std::memcpy(ml_last_s_, sx, sizeof(sx));
            ml_send_t_ = clock_;
        }
        page_ate_back_ = true; // Circle belongs to the game
    }
    void draw_ml(gfx::DrawList &list) const
    {
        if (!ml_play_) return;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x000000, 1.0f));
        auto &ms = psplay::MoonlightStream::get();
        const int st = ms.state(), ph = ml_phase_.load();
        std::string err;
        { std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(ml_mx_)); err = ml_err_; }
        if (ph == 2 || (ph == 1 && (st == psplay::MoonlightStream::failed || st == psplay::MoonlightStream::ended)))
        {
            const std::string m = ph == 2 ? err : (ms.message().empty() ? std::string(T("The session ended", "La sessione e' terminata")) : ms.message());
            ui::paragraph(list, fonts.semibold, m.c_str(), 260, 470, 30, 1400, 40, Color::rgb(0xff8a80), 4);
            ui::text(list, fonts.regular, T("X or O: close", "X o O: chiudi"), 960, 650, 22, kWhite.with_alpha(0.6f), gfx::Align::center);
            return;
        }
        if (st != psplay::MoonlightStream::streaming)
        {
            const int dots = static_cast<int>(clock_ * 3.0) % 4;
            const char *what = ph == 0 ? T("Starting the game on the PC", "Avvio del gioco sul PC") : T("Connecting", "Connessione");
            ui::text(list, fonts.display, (std::string(what) + std::string(static_cast<std::size_t>(dots), '.')).c_str(), 960, 540, 34, kWhite, gfx::Align::center);
            return;
        }
        std::vector<std::uint8_t> rgba;
        int w = 0, h = 0;
        if (ms.take_frame(rgba, w, h))
        {
            if (!ml_tex_ || ml_tw_ != w || ml_th_ != h)
            {
                if (!ml_tex_) glGenTextures(1, &ml_tex_);
                glBindTexture(GL_TEXTURE_2D, ml_tex_);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                ml_tw_ = w; ml_th_ = h;
            }
            else
            {
                glBindTexture(GL_TEXTURE_2D, ml_tex_);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
            }
        }
        if (ml_tex_ && ml_tw_ > 0)
        {
            const float k = std::min(1920.0f / ml_tw_, 1080.0f / ml_th_);
            list.image(ml_tex_, {(1920 - ml_tw_ * k) * 0.5f, (1080 - ml_th_ * k) * 0.5f, ml_tw_ * k, ml_th_ * k}, gfx::kFullUv, kWhite, 0.0f);
        }
        else
            ui::text(list, fonts.regular, T("Waiting for the picture...", "In attesa dell'immagine..."), 960, 540, 26, kWhite.with_alpha(0.6f), gfx::Align::center);
        if (clock_ - ml_hint_t_ < 8.0)
        {
            list.rounded_rect({560, 1000, 800, 50}, 25, Color::rgb(0x000000, 0.7f));
            ui::text(list, fonts.regular, T("Hold L1 + R1 + Options to leave", "Tieni premuti L1 + R1 + Options per uscire"), 960, 1033, 20,
                     kWhite.with_alpha(0.85f), gfx::Align::center);
        }
    }
'''
s = rep(s, '    // ================= v8.59: Moonlight - pairing and game list (streaming in v8.60) =================', impl + '    // ================= v8.59: Moonlight - pairing and game list (streaming in v8.60) =================')
s = rep(s, '''        if (vnc_on_ && !kbd_open_) { vnc_update(input, dt, feedback); return; }       // v8.57: remote desktop''',
        '''        if (vnc_on_ && !kbd_open_) { vnc_update(input, dt, feedback); return; }       // v8.57: remote desktop
        if (ml_play_) { ml_update(input, dt, feedback); return; }                     // v8.60: Moonlight''')
s = rep(s, '''        draw_vnc(frame.overlay);     // v8.57: remote desktop (under the keyboard)''', '''        draw_vnc(frame.overlay);     // v8.57: remote desktop (under the keyboard)
        draw_ml(frame.overlay);      // v8.60: Moonlight''')
save('src/concepts/psplay.cpp', s)
print('patch_v860_a_moonlight_stream: ok')
