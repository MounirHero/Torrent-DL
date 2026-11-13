# v8.91 (a): the controller after a game. The user: PS Play reopens after a game, the background moves, but no button works.
#  Pad::open() tried scePadOpen 20 times in one second and then kept handle -1 forever: read() returned an empty pad every
#  frame and never tried again - right when the pad service may still be busy with the game that just closed.
#  - Not open: one scePadOpen every second (never blocking a frame); if it fails, scePadGetHandle (the pad may already be
#    open for this user). Both are in libScePad (scePadGetHandle checked in the SDK stub).
#  - Open but scePadRead failing for 2 s: close and reopen.
#  - Every pad state change is logged in the "input" log (not open / disconnected / taken by the system / ok); the old
#    "[HUI] pad" lines only went to the system console, so they never reached the logs.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
h = load('src/platform/ps5/pad.hpp')
h = rep(h, '''    std::uint32_t light_bar_ = 0xffffffffu;''', '''    std::uint32_t light_bar_ = 0xffffffffu;
    int retry_wait_ = 0;  // v8.91: frames until the next reopen attempt
    int read_errors_ = 0; // v8.91: consecutive scePadRead errors
    int open_tries_ = 0;  // v8.91
    int last_state_ = -1; // v8.91: 0 not open, 1 disconnected, 2 taken by the system, 3 ok
    bool try_open_once(); // v8.91''')
save('src/platform/ps5/pad.hpp', h)
c = load('src/platform/ps5/pad.cpp')
c = rep(c, '''    int scePadClose(int handle);''', '''    int scePadClose(int handle);
    int scePadGetHandle(int user, int type, int index);                // v8.91
    void pp_log_write(const char *cat, const char *fn, const char *fmt, ...); // v8.91: the app's own logs''')
c = rep(c, '''    sys::log("[HUI] pad scePadOpen failed=0x%08x", static_cast<unsigned>(handle_));
    handle_ = -1;
    return false;
}''', '''    sys::log("[HUI] pad scePadOpen failed=0x%08x", static_cast<unsigned>(handle_));
    pp_log_write("input", "Pad::open", "scePadOpen failed 0x%08x after 20 tries: retrying every second", static_cast<unsigned>(handle_));
    handle_ = -1;
    return try_open_once(); // v8.91: one more way in (scePadGetHandle); read() keeps retrying
}

// v8.91: one non-blocking attempt - the user again, scePadOpen, then scePadGetHandle
bool Pad::try_open_once()
{
    int user = -1;
    if (sceUserServiceGetInitialUser(&user) != 0)
    {
        if (++open_tries_ <= 3 || open_tries_ % 30 == 0) pp_log_write("input", "Pad::try_open_once", "no initial user yet (try %d)", open_tries_);
        return false;
    }
    user_ = user;
    int h = scePadOpen(user_, 0, 0, nullptr);
    const int open_rc = h;
    if (h < 0)
    {
        const int g = scePadGetHandle(user_, 0, 0);
        if (g >= 0) h = g;
    }
    ++open_tries_;
    if (h < 0)
    {
        if (open_tries_ <= 5 || open_tries_ % 30 == 0)
            pp_log_write("input", "Pad::try_open_once", "pad not available: open 0x%08x, user 0x%08x (try %d)", static_cast<unsigned>(open_rc), static_cast<unsigned>(user_), open_tries_);
        return false;
    }
    handle_ = h;
    light_bar_ = 0xffffffffu; // set the colour again
    read_errors_ = 0;
    scePadSetVibrationMode(handle_, kVibrationModeCompatible);
    pp_log_write("input", "Pad::try_open_once", "pad ready: handle %d (%s), user 0x%08x, after %d tries", handle_, open_rc >= 0 ? "opened" : "existing handle", static_cast<unsigned>(user_), open_tries_);
    return true;
}''')
c = rep(c, '''    if (handle_ < 0)
    {
        out[0] = PadSample{};
        return 1;
    }
    RawPadSample raw[64];
    const int limit = static_cast<int>(out.size() < 64 ? out.size() : 64);
    const int count = scePadRead(handle_, raw, limit);
    if (count <= 0)
        return 0;''', '''    if (handle_ < 0)
    {
        if (last_state_ != 0) { last_state_ = 0; pp_log_write("input", "Pad::read", "pad state: not open"); }
        if (++retry_wait_ >= 60) { retry_wait_ = 0; try_open_once(); } // v8.91: about once a second
        out[0] = PadSample{};
        return 1;
    }
    RawPadSample raw[64];
    const int limit = static_cast<int>(out.size() < 64 ? out.size() : 64);
    const int count = scePadRead(handle_, raw, limit);
    if (count < 0) // v8.91: a handle that stopped working is reopened
    {
        ++read_errors_;
        if (read_errors_ == 1 || read_errors_ % 60 == 0) pp_log_write("input", "Pad::read", "scePadRead error 0x%08x (x%d)", static_cast<unsigned>(count), read_errors_);
        if (read_errors_ >= 120)
        {
            pp_log_write("input", "Pad::read", "reopening the pad after 2 s of read errors");
            scePadClose(handle_);
            handle_ = -1;
            retry_wait_ = 59;
            read_errors_ = 0;
        }
        return 0;
    }
    read_errors_ = 0;
    if (count == 0)
        return 0;
    { // v8.91: log every change of the pad state
        const RawPadSample &l = raw[count - 1];
        const int st = l.connected == 0 ? 1 : (l.buttons & 0x80000000u) ? 2 : 3;
        if (st != last_state_)
        {
            last_state_ = st;
            pp_log_write("input", "Pad::read", "pad state: %s", st == 1 ? "disconnected" : st == 2 ? "taken by the system (overlay or shell)" : "ok");
        }
    }''')
save('src/platform/ps5/pad.cpp', c)
print('patch_v891_a_pad: ok')
