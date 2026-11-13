# v8.75 (a): fixes from the v8.74 console test (logs + review).
#  Games: sceSystemServiceLaunchApp answered 0x80940005 every time - it was called with a NULL parameter block. Now tried
#   with the real LncParam (size, user) and argv {NULL}, then argv NULL, then argv {title}; every attempt logged.
#  Emulators:
#   - crash guard: core start, ROM load and every frame run under sigsetjmp; plog's on_crash jumps back on that thread
#     instead of ending the app. The screen says which console crashed, how and when; that system stays off until restart.
#   - the v8.74 log showed "launch: PS2 -> ...Animorphs (USA).gbc": a ROM is now checked against the console's file types.
#   - 3D models were never found: the app runs from /data/homebrew, /app0 paths work only through the wrapped fopen/stat,
#     and the loader used ::open. It uses fopen now (redirected to <root>/appassets like every other asset).
#   - layout: the shop strip (v8.74) sat in the middle of the page; it is a tab now (R1 from the consoles, Circle back),
#     the 3D row is full height again.
#  DLNA: BubbleUPnP said "renderer does not support SetAVTransportURI" and no SOAP call reached the PS5: it kept the old
#   v6.2 description of the same device id. New device id; every DLNA request is logged.
#  Panels (Moonlight PCs, IPTV lists...) got buttons only on the Settings page: opened from the PC page they could not be
#   used or closed. They take the buttons on every page now.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
# ---------------- crash guard hook in plog.cpp
p = load('src/psplay/plog.cpp')
p = rep(p, '#include "psplay/plog.hpp"', '#include "psplay/plog.hpp"\n#include <pthread.h>\n#include <setjmp.h>')
p = rep(p, '''void on_crash(int sig, siginfo_t *si, void *ucv)
{
    if (g_in_crash)''', '''// v8.75: crash guard - a code region (an emulator core) can catch its own crash on its own thread
extern "C" {
sigjmp_buf *volatile pp_guard_jmp = nullptr;
volatile int pp_guard_sig = 0;
void *volatile pp_guard_addr = nullptr;
pthread_t pp_guard_thread;
}
void on_crash(int sig, siginfo_t *si, void *ucv)
{
    if (pp_guard_jmp && sig != SIGABRT && pthread_equal(pthread_self(), pp_guard_thread))
    {
        sigjmp_buf *j = pp_guard_jmp;
        pp_guard_jmp = nullptr;
        pp_guard_sig = sig;
        pp_guard_addr = si ? si->si_addr : nullptr;
        siglongjmp(*j, 1);
    }
    if (g_in_crash)''')
save('src/psplay/plog.cpp', p)
# ---------------- 3D models through the wrapped fopen
c3 = load('src/psplay/console3d.hpp')
c3 = rep(c3, '''        const int fd = ::open(path.c_str(), O_RDONLY);
        if (fd < 0) return false;
        struct stat st {};
        if (::fstat(fd, &st) != 0 || st.st_size <= 0) { ::close(fd); return false; }
        out.resize(static_cast<std::size_t>(st.st_size));
        std::size_t got = 0;
        while (got < out.size()) { const ssize_t r = ::read(fd, out.data() + got, out.size() - got); if (r <= 0) break; got += static_cast<std::size_t>(r); }
        ::close(fd);
        return got == out.size();''', '''        // v8.75: fopen, not ::open - /app0/assets paths are redirected to <root>/appassets only through the wrapped fopen
        FILE *f = std::fopen(path.c_str(), "rb");
        if (!f) return false;
        std::fseek(f, 0, SEEK_END);
        const long sz = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (sz <= 0) { std::fclose(f); return false; }
        out.resize(static_cast<std::size_t>(sz));
        const std::size_t got = std::fread(out.data(), 1, out.size(), f);
        std::fclose(f);
        return got == out.size();''')
c3 = rep(c3, '#include <cmath>', '#include <cmath>\n#include <cstdio>')
save('src/psplay/console3d.hpp', c3)
# ---------------- DLNA: new device id, requests logged
d = load('src/psplay/dmr.hpp')
d = rep(d, 'static const char *kUuid = "uuid:7073696c-6c70-7073-6c61-79706c617930";',
        'static const char *kUuid = "uuid:50535050-4c41-5944-4d52-000000000875"; // v8.75: new id (controllers kept the v6.2 description)')
d = rep(d, '''    if (path.rfind("/dlna/", 0) != 0) return 0;''', '''    if (path.rfind("/dlna/", 0) != 0) return 0;
    if (method != "POST") PPL_I("dlna", "renderer: %s %s", method.c_str(), path.c_str()); // v8.75: who asks for what''')
save('src/psplay/dmr.hpp', d)
s = load('src/concepts/psplay.cpp')
# ---------------- games: the real parameter block
s = rep(s, '''            if (ssl) { rc = ssl(tid.c_str(), argv, nullptr); via = "SystemService"; }''', '''            if (ssl) // v8.75: with the real parameter block (NULL gave 0x80940005 every time); each try logged
            {
                const char *argv_empty[1] = {nullptr};
                rc = ssl(tid.c_str(), argv_empty, &p);
                PPL_I("gametools", "sceSystemServiceLaunchApp(%s, {}, param user %d) -> 0x%08x", tid.c_str(), p.user_id, static_cast<unsigned>(rc));
                if (rc < 0) { rc = ssl(tid.c_str(), nullptr, &p); PPL_I("gametools", "  argv NULL -> 0x%08x", static_cast<unsigned>(rc)); }
                if (rc < 0) { rc = ssl(tid.c_str(), argv, &p); PPL_I("gametools", "  argv {title} -> 0x%08x", static_cast<unsigned>(rc)); }
                via = "SystemService";
            }''')
# ---------------- panels take the buttons on every page
s = rep(s, '''        page_ate_back_ = false; // v7.10: una pagina puo' consumare Cerchio (scheda, filtro)''', '''        page_ate_back_ = false; // v7.10: una pagina puo' consumare Cerchio (scheda, filtro)
        if (tool_open_ && !kbd_open_ && page_ != Page::settings) // v8.75: panels opened from other pages (Moonlight on PC)
        {
            tool_update(input, feedback);
            page_ate_back_ = true;
            return;
        }''')
# ---------------- emulators: guard, file types, shop as a tab
s = rep(s, '''        const int sys = emu_sys_for(em.name);
        psplay::plog("emu", "launch: " + em.name + " -> " + rom);
        if (sys >= 0 && emu_core_init(static_cast<EmuSystem>(sys)) == 0 &&
            emu_load_rom(rom.c_str()) == 0)
        {''', '''        const int sys = emu_sys_for(em.name);
        psplay::plog("emu", "launch: " + em.name + " -> " + rom);
        if (sys >= 0 && emu_broken_.count(sys)) // v8.75: this core crashed earlier in this session
        {
            store_note_ = em.name + T(": its emulator crashed earlier - restart PS Play to try again", ": il suo emulatore e' andato in crash - riavvia PS Play per riprovare");
            feedback.play(audio::Cue::error, 0.8f);
            return;
        }
        if (!emu_ext_ok(em.name, rom)) // v8.75: a .gbc listed under PS2 was started as PS2
        {
            store_note_ = std::string(T("Not a ", "Non e' un gioco ")) + em.name + T(" game: ", ": ") + rom.substr(rom.find_last_of('/') + 1);
            PPL_W("emu", "%s is not a %s file: not started", rom.c_str(), em.name.c_str());
            feedback.play(audio::Cue::error, 0.8f);
            return;
        }
        emu_cur_sys_ = sys;
        emu_cur_name_ = em.name;
        bool core_ok = false;
        if (sys >= 0)
            emu_guarded([&] { core_ok = emu_core_init(static_cast<EmuSystem>(sys)) == 0 && emu_load_rom(rom.c_str()) == 0; }, "starting the game");
        if (core_ok)
        {''')
s = rep(s, '''        emu_run_frame();
        if (emu_ff_ && !emu_menu_) { emu_run_frame(); emu_run_frame(); } // v8.23: fast forward x3''', '''        if (!emu_guarded([&] { // v8.75: a crash inside the core ends the game, not PS Play
                emu_run_frame();
                if (emu_ff_ && !emu_menu_) { emu_run_frame(); emu_run_frame(); } // v8.23: fast forward x3
            }, "playing"))
            return;''')
a = s.index('            if (emu_level_ == 0 && !hh_open_ && !emus_.empty()) // v8.74: the Homebrew Shop strip under the consoles')
b = s.index('            if (input.is_pressed(Action::menu) && !emus_.empty() && !hh_open_)', a)
s = s[:a] + '''            if (emu_level_ == 0 && !hh_open_ && !emus_.empty() && input.is_pressed(Action::page_next)) // v8.75: R1 = Homebrew Shop tab
            {
                hh_open(hh_plat_for_console());
                hh_open_ = true;
                feedback.play(audio::Cue::tab, 0.9f);
                break;
            }
''' + s[b:]
s = rep(s, '''            draw_emu_row(list);
            draw_hh_strip(list); // v8.74: the Homebrew Shop on the page itself''', '''            draw_emu_row(list);
            draw_emu_tabs(list, false); // v8.75: the shop is a tab (R1)''')
a = s.index('    void draw_emu_row(gfx::DrawList &list) const // v7.41')
b = s.index('\n    }\n', a)
fn = s[a:b]
fn = fn.replace('const Rect area{0, 280, gfx::kVirtualWidth, 440}; // v8.74: room for the shop strip', 'const Rect area{0, 280, gfx::kVirtualWidth, 560}; // v8.75: full height again (the shop is a tab)')
for y_old, y_new in (('742', '924'), ('768', '956'), ('796', '992')):
    assert (', ' + y_old + ',') in fn, y_old
    fn = fn.replace(', ' + y_old + ',', ', ' + y_new + ',')
s = s[:a] + fn + s[b:]
s = rep(s, '''                     1824, 258, 20, ra_user_.empty() ? kWhite.with_alpha(0.5f) : Color::rgb(0xf1c40f), gfx::Align::right);''', '''                     1824, 214, 20, ra_user_.empty() ? kWhite.with_alpha(0.5f) : Color::rgb(0xf1c40f), gfx::Align::right); // v8.75: above the tabs''')
s = rep(s, '''        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x05070f, 0.94f));
        ui::text(list, fonts.display, T("Homebrew Shop", "Shop homebrew"), kMargin, 150, 46, kWhite);''', '''        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x05070f, 0.94f));
        draw_emu_tabs(list, true); // v8.75
        ui::text(list, fonts.display, T("Homebrew Shop", "Shop homebrew"), kMargin, 150, 46, kWhite);''')
impl = r'''    // ================= v8.75: emulator crash guard, file types, tabs =================
    std::set<int> emu_broken_;
    int emu_cur_sys_ = -1;
    std::string emu_cur_name_;
    static bool emu_ext_ok(const std::string &sys, const std::string &rom)
    {
        const std::size_t d = rom.find_last_of('.');
        if (d == std::string::npos) return false;
        std::string e = rom.substr(d + 1);
        for (char &ch : e) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (e == "zip" || e == "7z") return true;
        auto in = [&](std::initializer_list<const char *> l) { for (const char *x : l) if (e == x) return true; return false; };
        if (sys == "Game Boy") return in({"gb", "gbc", "sgb", "cgb", "dmg"});
        if (sys == "NES") return in({"nes", "fds", "unf", "unif"});
        if (sys == "Mega Drive") return in({"md", "gen", "smd", "bin", "68k", "sgd"});
        if (sys == "Master System") return in({"sms", "sg", "bin"});
        if (sys == "Game Gear") return in({"gg"});
        if (sys == "PS1") return in({"cue", "bin", "chd", "pbp", "iso", "img", "m3u", "ccd", "mdf", "exe"});
        if (sys == "Atari 7800") return in({"a78", "bin"});
        if (sys == "PS2") return in({"iso", "bin", "chd", "cso", "zso", "elf", "gz"});
        return true;
    }
    bool emu_guarded(const std::function<void()> &fn, const char *what)
    {
        sigjmp_buf jb;
        if (sigsetjmp(jb, 1) != 0)
        {
            pp_guard_jmp = nullptr;
            const int sg = pp_guard_sig;
            void *ad = pp_guard_addr;
            if (emu_cur_sys_ >= 0) emu_broken_.insert(emu_cur_sys_);
            emu_playing_ = false;
            page_ = Page::emulators;
            const char *sn = sg == SIGSEGV ? "memory access error (SIGSEGV)" : sg == SIGBUS ? "bus error (SIGBUS)" : sg == SIGILL ? "illegal instruction (SIGILL)"
                           : sg == SIGFPE ? "arithmetic error (SIGFPE)" : "signal";
            char b[320];
            std::snprintf(b, sizeof(b), "%s: %s %s %s (%s, address %p). %s", emu_cur_name_.c_str(), T("the emulator crashed while", "l'emulatore e' andato in crash durante"),
                          what, "", sn, ad, T("It stays off until PS Play restarts.", "Resta spento fino al riavvio di PS Play."));
            store_note_ = b;
            PPL_W("emu", "GUARD: %s core crashed while %s: signal %d at %p - PS Play keeps running, core off", emu_cur_name_.c_str(), what, sg, ad);
            return false;
        }
        pp_guard_thread = pthread_self();
        pp_guard_jmp = &jb;
        fn();
        pp_guard_jmp = nullptr;
        return true;
    }
    void draw_emu_tabs(gfx::DrawList &list, bool shop) const
    {
        const ui::Fonts &fonts = context_.fonts;
        const char *names[2] = {T("CONSOLES", "CONSOLE"), T("HOMEBREW SHOP", "SHOP HOMEBREW")};
        float x = 1824;
        for (int i = 1; i >= 0; --i)
        {
            const bool on = (i == 1) == shop;
            const std::string lbl = std::string(names[i]) + (i == 1 && !shop ? "  R1" : i == 0 && shop ? "  O" : "");
            const float w = fonts.semibold.measure(lbl.c_str(), 20) + 40;
            x -= w;
            list.rounded_rect({x, 238, w, 42}, 21, on ? page_accent_ : kWhite.with_alpha(0.08f));
            ui::text(list, fonts.semibold, lbl.c_str(), x + w / 2, 266, 20, on ? on_accent() : kWhite.with_alpha(0.7f), gfx::Align::center);
            x -= 12;
        }
    }
'''
s = rep(s, '    // ================= v8.74: Homebrew Shop strip on the Emulators page =================', impl + '    // ================= v8.74: Homebrew Shop strip on the Emulators page =================')
s = rep(s, '#include "psplay/dmr.hpp"            // v8.73: DLNA renderer (cast to the PS5)', '''#include "psplay/dmr.hpp"            // v8.73: DLNA renderer (cast to the PS5)
#include <functional>
#include <setjmp.h>
extern "C" { extern sigjmp_buf *volatile pp_guard_jmp; extern volatile int pp_guard_sig; extern void *volatile pp_guard_addr; extern pthread_t pp_guard_thread; } // v8.75''')
save('src/concepts/psplay.cpp', s)
print('patch_v875_a_core: ok')
