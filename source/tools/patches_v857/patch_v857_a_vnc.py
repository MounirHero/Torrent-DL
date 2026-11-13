# v8.57 (a): remote desktop - VNC client (idea 71)
#  - third_party/prebuilt/libvncclient.a (tools/libbuild/build_libvncclient.sh; 13 objects; zlib/jpeg from
#    PacBrew; no TLS/SASL) + its headers in src/rfb/. src/psplay/vnc_client.hpp: threaded session.
#  - Settings > Network > Remote desktop (VNC) (setting 80): Address, Port (empty = 5900), Password,
#    Connect. Saved in /data/ps_play/config/vnc.txt.
#  - The PC's screen fills the TV (aspect kept). Controls: left stick = mouse (faster when pushed
#    further), Cross = left button (hold to drag), Square = right button, R2/L2 or right stick = scroll,
#    D-pad = arrow keys, R1 = Enter, L1 = Backspace, Circle = Esc, Triangle = type text, Options twice
#    = disconnect.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
os.makedirs(os.path.join(ROOT, 'third_party/prebuilt'), exist_ok=True)
shutil.copyfile(os.path.join(HERE, 'files', 'libvncclient.a'), os.path.join(ROOT, 'third_party/prebuilt/libvncclient.a'))
os.makedirs(os.path.join(ROOT, 'src/rfb'), exist_ok=True)
for f in os.listdir(os.path.join(HERE, 'files', 'rfb')):
    shutil.copyfile(os.path.join(HERE, 'files', 'rfb', f), os.path.join(ROOT, 'src/rfb', f))
shutil.copyfile(os.path.join(HERE, 'files', 'vnc_client.hpp'), os.path.join(ROOT, 'src/psplay/vnc_client.hpp'))
m = load('Makefile')
m = rep(m, '''third_party/prebuilt/libchromaprint.a third_party/prebuilt/librcheevos.a \\''',
        '''third_party/prebuilt/libchromaprint.a third_party/prebuilt/librcheevos.a third_party/prebuilt/libvncclient.a \\''')
save('Makefile', m)
s = load('src/concepts/psplay.cpp')
s = rep(s, '#include "psplay/lua_plugins.hpp"   // v8.54: Lua catalog plugins', '#include "psplay/lua_plugins.hpp"   // v8.54: Lua catalog plugins\n#include "psplay/vnc_client.hpp"    // v8.57: remote desktop')
# setting 80 (Network)
s = rep(s, '''            {T("RetroAchievements", "RetroAchievements"), &tool_row_, 0, 0, kJbNames},                // v8.56''',
        '''            {T("RetroAchievements", "RetroAchievements"), &tool_row_, 0, 0, kJbNames},                // v8.56
            {T("Remote desktop (VNC)", "Desktop remoto (VNC)"), &tool_row_, 0, 0, kJbNames},           // v8.57''')
s = rep(s, '''            {62, 24, 58, 59, 60, 61, 66, 55, 30, 22, 78, 79, -1},   // v8.47 NETWORK (v8.55 AcoustID, v8.56 RetroAchievements)''',
        '''            {62, 24, 58, 59, 60, 61, 66, 55, 30, 22, 78, 79, 80, -1},   // v8.47 NETWORK (v8.55 AcoustID, v8.56 RetroAchievements, v8.57 VNC)''')
s = rep(s, '''        Row rows[80]; // v8.10..v8.55 + v8.56: RetroAchievements''', '''        Row rows[81]; // v8.10..v8.56 + v8.57: remote desktop''')
s = rep(s, '''        rows[79] = {T("RetroAchievements", "RetroAchievements"), ""}; // v8.56''', '''        rows[80] = {T("Remote desktop (VNC)", "Desktop remoto (VNC)"), ""}; // v8.57
        std::snprintf(rows[80].value, 32, "%s", T("Open", "Apri"));
        rows[79] = {T("RetroAchievements", "RetroAchievements"), ""}; // v8.56''')
s = rep(s, '''            else if (settings_sel_ == 79) ra_account(feedback);       // v8.56: RetroAchievements''',
        '''            else if (settings_sel_ == 80) vncform_open(feedback);    // v8.57: remote desktop
            else if (settings_sel_ == 79) ra_account(feedback);       // v8.56: RetroAchievements''')
# keyboard targets 72..75
s = rep(s, '''        if (kbd_target_ >= 64 && kbd_target_ <= 68) // v8.51: a field of the network-folder form''', '''        if (kbd_target_ >= 72 && kbd_target_ <= 74) // v8.57: VNC form fields
        {
            std::string v = q;
            while (!v.empty() && v.back() == ' ') v.pop_back();
            std::string *f[] = {&vnc_addr_, &vnc_port_, &vnc_pass_};
            *f[kbd_target_ - 72] = v;
            vncform_open_ = true;
            return;
        }
        if (kbd_target_ == 75) { vnc_.type_text(q); return; } // v8.57: text to the PC
        if (kbd_target_ >= 64 && kbd_target_ <= 68) // v8.51: a field of the network-folder form''')
impl = r'''    // ================= v8.57: remote desktop (VNC) =================
    psplay::VncSession vnc_;
    bool vnc_on_ = false, vncform_open_ = false;
    int vncform_sel_ = 0;
    std::string vnc_addr_, vnc_port_, vnc_pass_;
    float vnc_cx_ = 0, vnc_cy_ = 0, vnc_scroll_t_ = 0;
    int vnc_mask_ = -1, vnc_last_x_ = -1, vnc_last_y_ = -1;
    double vnc_opt_t_ = -10, vnc_hint_t_ = 0;
    mutable unsigned vnc_tex_ = 0;
    mutable int vnc_tw_ = 0, vnc_th_ = 0;
    void vncform_open(app::Feedback &feedback)
    {
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/vnc.txt"), "rb"))
        {
            char ln[512];
            std::string *dst[] = {&vnc_addr_, &vnc_port_, &vnc_pass_};
            for (int i = 0; i < 3 && std::fgets(ln, sizeof(ln), f); ++i) { ln[std::strcspn(ln, "\r\n")] = 0; *dst[i] = ln; }
            std::fclose(f);
        }
        vncform_open_ = true;
        vncform_sel_ = vnc_addr_.empty() ? 0 : 3;
        feedback.play(audio::Cue::modal_open, 0.85f);
    }
    void vncform_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (kbd_open_) return;
        page_ate_back_ = true;
        if (input.is_pressed(Action::back)) { vncform_open_ = false; feedback.play(audio::Cue::modal_close, 0.8f); return; }
        if (input.nav == Direction::down && vncform_sel_ < 3) { ++vncform_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.nav == Direction::up && vncform_sel_ > 0) { --vncform_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (!input.is_pressed(Action::confirm)) return;
        if (vncform_sel_ < 3)
        {
            const std::string *f[] = {&vnc_addr_, &vnc_port_, &vnc_pass_};
            kbd_open(72 + vncform_sel_, feedback, *f[vncform_sel_]);
            return;
        }
        if (vnc_addr_.empty()) { store_note_ = T("Write the PC's address first", "Scrivi prima l'indirizzo del PC"); return; }
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/vnc.txt"), "wb"))
        { std::fprintf(f, "%s\n%s\n%s\n", vnc_addr_.c_str(), vnc_port_.c_str(), vnc_pass_.c_str()); std::fclose(f); }
        psplay::vnc_log_sink() = [](const char *t) { PPL_I("vnc", "%s", t); };
        vnc_.start(vnc_addr_, vnc_port_.empty() ? 5900 : std::atoi(vnc_port_.c_str()), vnc_pass_);
        vncform_open_ = false;
        vnc_on_ = true;
        vnc_cx_ = vnc_cy_ = -1;
        vnc_mask_ = -1;
        vnc_hint_t_ = clock_;
        feedback.play(audio::Cue::open, 0.9f);
    }
    void vnc_update(const InputFrame &input, float dt, app::Feedback &feedback)
    {
        const int st = vnc_.state();
        if (st == psplay::VncSession::failed || st == psplay::VncSession::idle)
        {
            if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm))
            { vnc_.stop(); vnc_on_ = false; page_ate_back_ = true; feedback.play(audio::Cue::modal_close, 0.8f); }
            return;
        }
        if (input.is_pressed(Action::menu)) // Options twice = disconnect
        {
            if (clock_ - vnc_opt_t_ < 2.0) { vnc_.stop(); vnc_on_ = false; feedback.play(audio::Cue::modal_close, 0.8f); return; }
            vnc_opt_t_ = clock_;
            vnc_hint_t_ = clock_;
        }
        if (st != psplay::VncSession::connected) return;
        const int W = vnc_.width(), H = vnc_.height();
        if (W <= 0 || H <= 0) return;
        if (vnc_cx_ < 0) { vnc_cx_ = W * 0.5f; vnc_cy_ = H * 0.5f; }
        // mouse: speed grows with the push, scaled to the PC's screen size
        const float sx = input.stick_x, sy = input.stick_y;
        const float mag = std::sqrt(sx * sx + sy * sy);
        if (mag > 0.0f)
        {
            const float speed = (0.15f + 1.35f * mag * mag) * static_cast<float>(W) * 0.6f; // px per second
            vnc_cx_ = std::clamp(vnc_cx_ + sx / mag * speed * mag * dt, 0.0f, static_cast<float>(W - 1));
            vnc_cy_ = std::clamp(vnc_cy_ + sy / mag * speed * mag * dt, 0.0f, static_cast<float>(H - 1));
        }
        int mask = 0;
        if (input.is_held(Action::confirm)) mask |= 1;  // left
        if (input.is_held(Action::west)) mask |= 4;     // right
        const int x = static_cast<int>(vnc_cx_), y = static_cast<int>(vnc_cy_);
        if (x != vnc_last_x_ || y != vnc_last_y_ || mask != vnc_mask_)
        {
            vnc_.pointer(x, y, mask);
            vnc_last_x_ = x; vnc_last_y_ = y; vnc_mask_ = mask;
        }
        // scroll: triggers or right stick, repeated while held
        const float up = std::max(input.trigger_l, -input.stick2_y), dn = std::max(input.trigger_r, input.stick2_y);
        vnc_scroll_t_ -= dt;
        if ((up > 0.3f || dn > 0.3f) && vnc_scroll_t_ <= 0)
        {
            const int b = up > dn ? 8 : 16; // button 4 = up, 5 = down
            vnc_.pointer(x, y, mask | b);
            vnc_.pointer(x, y, mask);
            vnc_scroll_t_ = 0.09f / std::max(up, dn);
        }
        auto tap = [this](std::uint32_t ks) { vnc_.key(ks, true); vnc_.key(ks, false); };
        if (input.nav == Direction::left && !input.nav_from_stick) tap(0xff51);
        if (input.nav == Direction::up && !input.nav_from_stick) tap(0xff52);
        if (input.nav == Direction::right && !input.nav_from_stick) tap(0xff53);
        if (input.nav == Direction::down && !input.nav_from_stick) tap(0xff54);
        if (input.is_pressed(Action::page_next)) tap(0xff0d);  // Enter
        if (input.is_pressed(Action::page_prev)) tap(0xff08);  // Backspace
        if (input.is_pressed(Action::back)) { tap(0xff1b); page_ate_back_ = true; } // Esc
        if (input.is_pressed(Action::north)) kbd_open(75, feedback, "");
    }
    void draw_vnc(gfx::DrawList &list) const
    {
        if (!vnc_on_) return;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x000000, 1.0f));
        const int st = vnc_.state();
        if (st == psplay::VncSession::connecting)
        {
            const int dots = static_cast<int>(clock_ * 3.0) % 4;
            ui::text(list, fonts.display, (std::string(T("Connecting to ", "Connessione a ")) + vnc_addr_ + std::string(static_cast<std::size_t>(dots), '.')).c_str(),
                     960, 540, 34, kWhite, gfx::Align::center);
            return;
        }
        if (st == psplay::VncSession::failed || st == psplay::VncSession::idle)
        {
            const std::string e = vnc_.error().empty() ? std::string(T("Disconnected", "Disconnesso")) : vnc_.error();
            ui::paragraph(list, fonts.semibold, e.c_str(), 260, 470, 30, 1400, 40, Color::rgb(0xff8a80), 4);
            ui::text(list, fonts.regular, T("X or O: close", "X o O: chiudi"), 960, 650, 22, kWhite.with_alpha(0.6f), gfx::Align::center);
            return;
        }
        std::vector<std::uint8_t> rgba;
        int w = 0, h = 0;
        if (const_cast<psplay::VncSession &>(vnc_).take_frame(rgba, w, h))
        {
            if (!vnc_tex_ || vnc_tw_ != w || vnc_th_ != h)
            {
                if (!vnc_tex_) glGenTextures(1, &vnc_tex_);
                glBindTexture(GL_TEXTURE_2D, vnc_tex_);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                vnc_tw_ = w; vnc_th_ = h;
            }
            else
            {
                glBindTexture(GL_TEXTURE_2D, vnc_tex_);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
            }
        }
        if (!vnc_tex_ || vnc_tw_ <= 0) return;
        const float k = std::min(1920.0f / vnc_tw_, 1080.0f / vnc_th_);
        const Rect r{(1920 - vnc_tw_ * k) * 0.5f, (1080 - vnc_th_ * k) * 0.5f, vnc_tw_ * k, vnc_th_ * k};
        list.image(vnc_tex_, r, gfx::kFullUv, kWhite, 0.0f);
        // our own cursor (servers often do not draw one into the picture)
        const float px = r.x + vnc_cx_ * k, py = r.y + vnc_cy_ * k;
        const float tri[6] = {px, py, px, py + 26, px + 18, py + 19};
        const float out[6] = {px - 2, py - 3, px - 2, py + 30, px + 23, py + 21};
        list.polygon(out, 3, Color::rgb(0x000000));
        list.polygon(tri, 3, kWhite);
        if (clock_ - vnc_hint_t_ < 6.0)
        {
            list.rounded_rect({160, 1000, 1600, 50}, 25, Color::rgb(0x000000, 0.7f));
            draw_hint_line(list, fonts.regular,
                           T("L-stick: mouse  \xC2\xB7  X: click  \xC2\xB7  Square: right click  \xC2\xB7  R2/L2: scroll  \xC2\xB7  R1: Enter  \xC2\xB7  L1: Backspace  \xC2\xB7  O: Esc  \xC2\xB7  Triangle: type  \xC2\xB7  Options x2: disconnect",
                             "Lev. sx: mouse  \xC2\xB7  X: clic  \xC2\xB7  Quadrato: clic destro  \xC2\xB7  R2/L2: scorri  \xC2\xB7  R1: Invio  \xC2\xB7  L1: Backspace  \xC2\xB7  O: Esc  \xC2\xB7  Triangolo: scrivi  \xC2\xB7  Options x2: disconnetti"),
                           960, 1032, 18, kWhite.with_alpha(0.85f), gfx::Align::center);
        }
    }
    void draw_vncform(gfx::DrawList &list) const
    {
        if (!vncform_open_ || kbd_open_) return;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x05070f, 0.6f));
        const Rect c{610, 240, 700, 560};
        list.shadow({c.x, c.y + 10, c.w, c.h}, 28, 30, Color::rgb(0x000000, 0.55f));
        list.rounded_rect(c, 26, Color::rgb(0x111522, 0.98f));
        ui::text(list, fonts.display, T("Remote desktop", "Desktop remoto"), c.x + 40, c.y + 70, 34, kWhite);
        const char *labels[] = {T("PC address", "Indirizzo del PC"), T("Port", "Porta"), T("Password", "Password")};
        const std::string vals[] = {vnc_addr_, vnc_port_.empty() ? std::string("5900") + T("  (default)", "  (predefinita)") : vnc_port_,
                                    std::string(vnc_pass_.size(), '*')};
        float y = c.y + 110;
        for (int i = 0; i < 3; ++i)
        {
            const bool sel = i == vncform_sel_;
            if (sel) list.rounded_rect({c.x + 20, y - 4, c.w - 40, 74}, 14, page_accent_.with_alpha(0.28f));
            ui::text(list, fonts.regular, labels[i], c.x + 44, y + 26, 19, kWhite.with_alpha(0.55f));
            ui::text(list, fonts.semibold, vals[i].empty() ? T("(empty)", "(vuoto)") : vals[i].c_str(), c.x + 44, y + 56, 24,
                     vals[i].empty() ? kWhite.with_alpha(0.35f) : kWhite);
            y += 84;
        }
        const bool go = vncform_sel_ == 3;
        const Rect b{c.x + 40, c.y + c.h - 110, c.w - 80, 64};
        list.rounded_rect(b, 32, go ? page_accent_ : kWhite.with_alpha(0.12f));
        ui::text(list, fonts.semibold, T("Connect", "Connetti"), b.cx(), b.cy() + 9, 26, go ? on_accent() : kWhite, gfx::Align::center);
        draw_hint_line(list, fonts.regular, T("The PC needs a VNC server (TightVNC, RealVNC, UltraVNC...)  \xC2\xB7  O: cancel",
                                              "Il PC deve avere un server VNC (TightVNC, RealVNC, UltraVNC...)  \xC2\xB7  O: annulla"),
                       c.cx(), c.y + c.h - 18, 17, kWhite.with_alpha(0.5f), gfx::Align::center);
    }
'''
s = rep(s, '    // ================= v8.54: Lua catalog plugins =================', impl + '    // ================= v8.54: Lua catalog plugins =================')
# input: the VNC view takes everything (the keyboard keeps working)
s = rep(s, '''        diag_frame(input, dt, feedback); // v7.8: log, watchdog, root dati, marker''', '''        diag_frame(input, dt, feedback); // v7.8: log, watchdog, root dati, marker
        if (vnc_on_ && !kbd_open_) { vnc_update(input, dt, feedback); return; }       // v8.57: remote desktop
        if (vncform_open_ && !kbd_open_) { vncform_update(input, feedback); return; } // v8.57''')
# draw: the remote screen under the keyboard; the form on top
s = rep(s, '''        if (kbd_open_)
            draw_kbd(frame.overlay);
        draw_shop_overlay(frame);   // v7.10''', '''        draw_vnc(frame.overlay);     // v8.57: remote desktop (under the keyboard)
        draw_vncform(frame.overlay); // v8.57
        if (kbd_open_)
            draw_kbd(frame.overlay);
        draw_shop_overlay(frame);   // v7.10''')
save('src/concepts/psplay.cpp', s)
# libvncclient's listen mode (never used) calls wait4, which only libkernel_sys provides: linking it made
# the app require libkernel_sys.sprx at start - a module apps do not normally load. A shim removes it.
sh = load('src/ppcore/ppcore_shims.c')
sh += '''

/* v8.57: wait4 is referenced by libvncclient's listen mode (not used by PS Play). Only libkernel_sys
 * provides it, and resolving it there added libkernel_sys.sprx to the modules the app needs at start.
 * This shim keeps the module list unchanged. */
#include <sys/types.h>
#include <errno.h>
struct rusage;
pid_t wait4(pid_t pid, int *status, int options, struct rusage *ru)
{ (void)pid; (void)status; (void)options; (void)ru; errno = ECHILD; return -1; }
'''
save('src/ppcore/ppcore_shims.c', sh)
print('patch_v857_a_vnc: ok')
