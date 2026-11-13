# v8.56 (a): RetroAchievements (idea 11), rcheevos built for the PS5
#  - third_party/prebuilt/librcheevos.a from tools/libbuild/build_rcheevos.sh (34 objects, with
#    RC_CLIENT_SUPPORTS_HASH and rc_libretro); headers in src/psplay/rcheevos (libretro.h path fixed).
#  - src/psplay/achievements.hpp: rc_client glue. Memory through rc_libretro for the libretro cores
#    (NES, Master System, Game Gear, PS1, Atari 7800); Game Boy and Mega Drive use custom cores and are
#    not supported yet. Server calls in worker threads, answers handed to rc_client on the main thread.
#    Softcore: save states and fast forward stay allowed.
#  - Settings > Network > RetroAchievements (setting 79): sign in (user, then password, keyboard) or
#    sign out. The password is never stored: only the token the server returns (/data/ps_play/config/ra.txt).
#  - Starting a game: identified by its hash; a note says how many achievements it has / you unlocked.
#    Unlocked achievements pop up as notes (and on the phone page).
import io, os, shutil, glob
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
os.makedirs(os.path.join(ROOT, 'third_party/prebuilt'), exist_ok=True)
shutil.copyfile(os.path.join(HERE, 'files', 'librcheevos.a'), os.path.join(ROOT, 'third_party/prebuilt/librcheevos.a'))
os.makedirs(os.path.join(ROOT, 'src/psplay/rcheevos'), exist_ok=True)
for h in glob.glob(os.path.join(HERE, 'files', 'rcheevos', '*.h')):
    shutil.copyfile(h, os.path.join(ROOT, 'src/psplay/rcheevos', os.path.basename(h)))
shutil.copyfile(os.path.join(HERE, 'files', 'achievements.hpp'), os.path.join(ROOT, 'src/psplay/achievements.hpp'))
m = load('Makefile')
m = rep(m, '''\tthird_party/prebuilt/libchromaprint.a \\''', '''\tthird_party/prebuilt/libchromaprint.a third_party/prebuilt/librcheevos.a \\''')
save('Makefile', m)
s = load('src/concepts/psplay.cpp')
s = rep(s, '#include "psplay/song_id.hpp"       // v8.55: song recognition', '#include "psplay/song_id.hpp"       // v8.55: song recognition\n#include "psplay/achievements.hpp"  // v8.56: RetroAchievements')
# setting 79
s = rep(s, '''            {T("AcoustID key", "Chiave AcoustID"), &tool_row_, 0, 0, kJbNames},                       // v8.55''',
        '''            {T("AcoustID key", "Chiave AcoustID"), &tool_row_, 0, 0, kJbNames},                       // v8.55
            {T("RetroAchievements", "RetroAchievements"), &tool_row_, 0, 0, kJbNames},                // v8.56''')
s = rep(s, '''            {62, 24, 58, 59, 60, 61, 66, 55, 30, 22, 78, -1},   // v8.47 NETWORK (v8.55: + AcoustID key)''',
        '''            {62, 24, 58, 59, 60, 61, 66, 55, 30, 22, 78, 79, -1},   // v8.47 NETWORK (v8.55 AcoustID, v8.56 RetroAchievements)''')
s = rep(s, '''        Row rows[79]; // v8.10..v8.54 + v8.55: AcoustID key''', '''        Row rows[80]; // v8.10..v8.55 + v8.56: RetroAchievements''')
s = rep(s, '''        rows[78] = {T("AcoustID key", "Chiave AcoustID"), ""}; // v8.55''', '''        rows[79] = {T("RetroAchievements", "RetroAchievements"), ""}; // v8.56
        std::snprintf(rows[79].value, 32, "%s", ra_user_.empty() ? T("Sign in", "Accedi") : ra_user_.c_str());
        rows[78] = {T("AcoustID key", "Chiave AcoustID"), ""}; // v8.55''')
s = rep(s, '''            else if (settings_sel_ == 78) kbd_open(69, feedback, acoustid_key()); // v8.55: AcoustID key''',
        '''            else if (settings_sel_ == 78) kbd_open(69, feedback, acoustid_key()); // v8.55: AcoustID key
            else if (settings_sel_ == 79) ra_account(feedback);       // v8.56: RetroAchievements''')
s = rep(s, '''        if (kbd_target_ == 69) // v8.55: AcoustID key''', '''        if (kbd_target_ == 70) // v8.56: RetroAchievements user, then the password
        {
            ra_pending_user_ = q;
            while (!ra_pending_user_.empty() && ra_pending_user_.back() == ' ') ra_pending_user_.pop_back();
            if (!ra_pending_user_.empty()) kbd_open(71, feedback);
            return;
        }
        if (kbd_target_ == 71) // v8.56: password - used once, never stored
        {
            if (!q.empty() && !ra_pending_user_.empty())
            {
                store_note_ = T("Signing in to RetroAchievements...", "Accesso a RetroAchievements...");
                rc_client_begin_login_with_password(psplay::ra::client(), ra_pending_user_.c_str(), q.c_str(), ra_login_cb, this);
            }
            return;
        }
        if (kbd_target_ == 69) // v8.55: AcoustID key''')
impl = r'''    // ================= v8.56: RetroAchievements =================
    std::string ra_user_, ra_pending_user_;
    bool ra_autologin_done_ = false;
    void ra_save(const std::string &user, const std::string &token)
    {
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        const std::string p = psplay::dp("/data/ps_play/config/ra.txt");
        if (user.empty()) { ::remove(p.c_str()); return; }
        if (FILE *f = std::fopen(p.c_str(), "wb")) { std::fprintf(f, "%s\n%s\n", user.c_str(), token.c_str()); std::fclose(f); }
    }
    static void RC_CCONV ra_login_cb(int result, const char *err, rc_client_t *c, void *ud)
    {
        auto *self = static_cast<PsPlay *>(ud);
        if (result == RC_OK)
        {
            const rc_client_user_t *u = rc_client_get_user_info(c);
            self->ra_user_ = u && u->display_name ? u->display_name : self->ra_pending_user_;
            if (u && u->username && u->token) self->ra_save(u->username, u->token);
            self->store_note_ = std::string(self->T("RetroAchievements: signed in as ", "RetroAchievements: accesso come ")) + self->ra_user_ +
                                (u ? "  (" + std::to_string(u->score) + " points)" : "");
        }
        else
        {
            self->ra_user_.clear();
            self->store_note_ = std::string(self->T("RetroAchievements: sign-in failed: ", "RetroAchievements: accesso fallito: ")) + (err ? err : "?");
            PPL_W("ra", "login failed: %s", err ? err : "?");
        }
    }
    void ra_account(app::Feedback &feedback)
    {
        if (!ra_user_.empty())
        {
            rc_client_logout(psplay::ra::client());
            ra_user_.clear();
            ra_save("", "");
            store_note_ = T("Signed out of RetroAchievements", "Uscito da RetroAchievements");
            feedback.play(audio::Cue::toggle, 0.85f);
            return;
        }
        kbd_open(70, feedback);
    }
    static void RC_CCONV ra_game_cb(int result, const char *err, rc_client_t *c, void *ud)
    {
        auto *self = static_cast<PsPlay *>(ud);
        if (result == RC_OK)
        {
            psplay::ra::st().game_loaded = true;
            const rc_client_game_t *g = rc_client_get_game_info(c);
            rc_client_user_game_summary_t sum{};
            rc_client_get_user_game_summary(c, &sum);
            self->store_note_ = std::string("RetroAchievements: ") + (g && g->title ? g->title : "?") + "  -  " +
                                std::to_string(sum.num_unlocked_achievements) + "/" + std::to_string(sum.num_core_achievements) +
                                self->T(" achievements", " obiettivi");
        }
        else
        {
            self->store_note_ = std::string(self->T("RetroAchievements: ", "RetroAchievements: ")) +
                                (result == RC_NO_GAME_LOADED ? self->T("this game is not in RetroAchievements", "questo gioco non e' su RetroAchievements")
                                                             : (err ? err : "error"));
            PPL_I("ra", "game not loaded (%d): %s", result, err ? err : "");
        }
    }
    void ra_game_start(int sys, const std::string &rom)
    {
        auto &st = psplay::ra::st();
        st.game_loaded = false;
        if (ra_user_.empty()) return; // not signed in: nothing to do
        const uint32_t console = psplay::ra::console_for(sys);
        if (!console)
        {
            store_note_ = T("RetroAchievements is not available for this system yet", "RetroAchievements non e' ancora disponibile per questo sistema");
            return;
        }
        st.sys = sys;
        st.regions_ok = rc_libretro_memory_init(&st.regions, nullptr, psplay::ra::core_mem_info, console) != 0;
        if (!st.regions_ok) PPL_W("ra", "no memory regions for console %u", console);
        rc_client_begin_identify_and_load_game(psplay::ra::client(), console, rom.c_str(), nullptr, 0, ra_game_cb, this);
    }
    void ra_game_stop()
    {
        auto &st = psplay::ra::st();
        if (st.client) rc_client_unload_game(st.client);
        if (st.regions_ok) rc_libretro_memory_destroy(&st.regions);
        st.regions_ok = false;
        st.game_loaded = false;
    }
    void ra_frame(bool paused)
    {
        auto &st = psplay::ra::st();
        if (!st.client || !st.game_loaded) return;
        if (paused) rc_client_idle(st.client); else rc_client_do_frame(st.client);
    }
    void ra_tick()
    {
        if (!ra_autologin_done_) // sign in again with the saved token
        {
            ra_autologin_done_ = true;
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/ra.txt"), "rb"))
            {
                char u[128] = {0}, t[256] = {0};
                if (std::fgets(u, sizeof(u), f) && std::fgets(t, sizeof(t), f))
                {
                    u[std::strcspn(u, "\r\n")] = 0;
                    t[std::strcspn(t, "\r\n")] = 0;
                    if (u[0] && t[0]) { ra_pending_user_ = u; rc_client_begin_login_with_token(psplay::ra::client(), u, t, ra_login_cb, this); }
                }
                std::fclose(f);
            }
        }
        psplay::ra::tick([this](const std::string &n) {
            store_note_ = n;
            pp_webui_push_event(n.c_str());
        });
    }
'''
s = rep(s, '    // ================= v8.55: song recognition =================', impl + '    // ================= v8.55: song recognition =================')
s = rep(s, '''        songid_tick();       // v8.55: song recognition result''', '''        songid_tick();       // v8.55: song recognition result
        ra_tick();           // v8.56: RetroAchievements (server answers, unlock notes)''')
s = rep(s, '''            page_ = Page::emuplay;
            emu_diag_frames_ = 0; // v7.39''', '''            ra_game_start(sys, rom); // v8.56: RetroAchievements
            page_ = Page::emuplay;
            emu_diag_frames_ = 0; // v7.39''')
s = rep(s, '''        emu_playing_ = false;
        emu_core_deinit();''', '''        emu_playing_ = false;
        ra_game_stop(); // v8.56
        emu_core_deinit();''')
s = rep(s, '''        emu_run_frame();
        if (emu_ff_ && !emu_menu_) { emu_run_frame(); emu_run_frame(); } // v8.23: fast forward x3''', '''        emu_run_frame();
        if (emu_ff_ && !emu_menu_) { emu_run_frame(); emu_run_frame(); } // v8.23: fast forward x3
        ra_frame(emu_menu_); // v8.56: achievements checked after the frame''')
save('src/concepts/psplay.cpp', s)
print('patch_v856_a_retroachievements: ok')
