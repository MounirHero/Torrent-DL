# v8.99 (b): the controller after a game, the on-screen keyboard and the microphone in a relaunched PS Play; the avatar.
#  - In the user's log the relaunch after a game reported success but no PS Play session ever started logging, and an
#    earlier log had the pad opened for "user 0xffffffff": PS Play started by the relaunch service has no initial user,
#    so every retry of v8.91 asked for the same missing user. src/ppcore/pp_user.c: pp_user_id() = initial user, else the
#    foreground user, else the first logged-in user (sceUserServiceGetLoginUserIdList is already imported; the
#    foreground call is in the SDK's libSceUserService). Used by the pad (with the source in the input log), the
#    on-screen keyboard and the microphone.
#  - Avatar (v8.96): the profile folder is 0x<ID> in upper case (0x15F895EF in the log, found by scan_sys_avatars);
#    avatar_path() looked for lower case.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
shutil.copy(os.path.join(HERE, 'files', 'pp_user.c'), os.path.join(ROOT, 'src/ppcore/pp_user.c'))
pc = load('src/platform/ps5/pad.cpp')
pc = rep(pc, '''    void pp_log_write(const char *cat, const char *fn, const char *fmt, ...); // v8.91: the app's own logs''',
            '''    void pp_log_write(const char *cat, const char *fn, const char *fmt, ...); // v8.91: the app's own logs
    int pp_user_id(const char **source); // v8.99: initial, foreground or logged-in user''')
pc = rep(pc, '''    if (sceUserServiceGetInitialUser(&user_) != 0)
    {
        sys::log("[HUI] pad no initial user");
        return false;
    }''', '''    const char *src = "none";
    user_ = pp_user_id(&src); // v8.99: a relaunched PS Play has no initial user
    pp_log_write("input", "Pad::open", "pad user 0x%08x (%s)", static_cast<unsigned>(user_), src);
    if (user_ == -1)
    {
        sys::log("[HUI] pad no user yet");
        return try_open_once(); // read() keeps retrying
    }''')
pc = rep(pc, '''    int user = -1;
    if (sceUserServiceGetInitialUser(&user) != 0)
    {
        if (++open_tries_ <= 3 || open_tries_ % 30 == 0) pp_log_write("input", "Pad::try_open_once", "no initial user yet (try %d)", open_tries_);
        return false;
    }
    user_ = user;''', '''    const char *src = "none";
    const int user = pp_user_id(&src); // v8.99: initial, foreground or logged-in user
    if (user == -1)
    {
        if (++open_tries_ <= 3 || open_tries_ % 30 == 0) pp_log_write("input", "Pad::try_open_once", "no user yet (try %d)", open_tries_);
        return false;
    }
    if (user != user_) pp_log_write("input", "Pad::try_open_once", "pad user 0x%08x (%s)", static_cast<unsigned>(user), src);
    user_ = user;''')
save('src/platform/ps5/pad.cpp', pc)
im = load('src/ppcore/pp_ime.c')
im = rep(im, '''    int32_t uid = -1;
    if (sceUserServiceGetInitialUser(&uid) != 0)
        uid = 0xFE; /* utente di sistema */''', '''    extern int pp_user_id(const char **source); /* v8.99: also in a relaunched PS Play */
    int32_t uid = pp_user_id(NULL);
    if (uid == -1)
        uid = 0xFE; /* utente di sistema */''')
save('src/ppcore/pp_ime.c', im)
vo = load('src/psplay/voice.hpp')
vo = rep(vo, '''        int user = -1;
        sceUserServiceGetInitialUser(&user);
        static int good_user = -2, good_type = -1;''', '''        int user = pp_user_id(nullptr); // v8.99
        static int good_user = -2, good_type = -1;''')
vo = vo.replace('#include "psplay/whisper_mem.hpp" // v8.99\n', '#include "psplay/whisper_mem.hpp" // v8.99\nextern "C" int pp_user_id(const char **source); // v8.99: initial, foreground or logged-in user\n', 1)
assert 'extern "C" int pp_user_id' in vo
save('src/psplay/voice.hpp', vo)
s = load('src/concepts/psplay.cpp')
for a, b in (('"/system_data/priv/cache/profile/0x%08x/avatar.png"', '"/system_data/priv/cache/profile/0x%08X/avatar.png"'),
             ('"/system_data/priv/cache/profile/0x%08x/avatar260.png"', '"/system_data/priv/cache/profile/0x%08X/avatar260.png"'),
             ('"/system_data/priv/cache/profile/0x%08x/avatar440.png"', '"/system_data/priv/cache/profile/0x%08X/avatar440.png"'),
             ('"/system_data/priv/cache/profile/0x%08x/avatar128.png"', '"/system_data/priv/cache/profile/0x%08X/avatar128.png"'),
             ('"/system_data/priv/cache/profile/0x%08x/avatar64.png"', '"/system_data/priv/cache/profile/0x%08X/avatar64.png"')):
    s = rep(s, a, b)
s = rep(s, '''        int uid = -1;
        if (sceUserServiceGetInitialUser(&uid) != 0 || uid == -1) return avatar_path_;''', '''        const int uid = pp_user_id(nullptr); // v8.99
        if (uid == -1) return avatar_path_;''')
s = rep(s, 'extern "C" int sceUserServiceGetInitialUser(int *user); // v7.34', 'extern "C" int sceUserServiceGetInitialUser(int *user); // v7.34\nextern "C" int pp_user_id(const char **source);         // v8.99')
save('src/concepts/psplay.cpp', s)
print('patch_v899_b_user: ok')
