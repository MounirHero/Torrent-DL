# v8.94 (a): a PIN for the web panel. Until now anyone on the network could open it and manage every file of the console.
#  - Settings > Network > Sharing & remote > "Web panel PIN" (4-8 digits, typed on the keyboard; empty = no PIN, as before).
#    Stored in config/webui_pin.txt; the server re-reads it when the file changes; a new PIN ends every session.
#  - With a PIN, a browser gets a login page; the right PIN gives a random session cookie (pp_auth, HttpOnly,
#    SameSite=Lax, 30 days) kept in config/webui_tokens.txt (8 newest) so it survives PS Play restarting after a game.
#    Random from /dev/urandom (fallback: clock + SplitMix64, logged).
#  - Always allowed: requests from the console itself (127.0.0.1 - the file manager's copies use them), DLNA (handled
#    before), icons/manifest/service worker, the login page. Other apps can send the PIN in "X-PSPlay-PIN".
#  - 5 wrong PINs from one address lock it for 30 s. API calls without a session get 401 JSON; the panel then goes to
#    the login page.
import io, os, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
c = load('src/ppcore/pp_webui.c')
auth = r'''/* ================= v8.94: web panel PIN ================= */
static pthread_mutex_t g_auth_mx = PTHREAD_MUTEX_INITIALIZER;
static char g_pin[16];
static long g_pin_mtime = -1;
static char g_tok[8][33];
static int g_tok_n = 0, g_tok_loaded = 0;
static struct { unsigned ip; int fails; time_t until; } g_pin_fail[16];
static void auth_tokens_save(void)
{
    FILE *f = fopen(PS_PLAY_CFG "/webui_tokens.txt", "wb");
    if (!f) return;
    for (int i = 0; i < g_tok_n; ++i) fprintf(f, "%s\n", g_tok[i]);
    fclose(f);
}
static void auth_reload(void) /* under g_auth_mx */
{
    struct stat st;
    const long mt = stat(PS_PLAY_CFG "/webui_pin.txt", &st) == 0 ? (long)st.st_mtime + (long)st.st_size * 7 : 0;
    if (!g_tok_loaded)
    {
        g_tok_loaded = 1;
        FILE *f = fopen(PS_PLAY_CFG "/webui_tokens.txt", "rb");
        char ln[64];
        while (f && g_tok_n < 8 && fgets(ln, sizeof ln, f))
        {
            ln[strcspn(ln, "\r\n")] = 0;
            if (strlen(ln) == 32) { memcpy(g_tok[g_tok_n], ln, 33); ++g_tok_n; }
        }
        if (f) fclose(f);
    }
    if (mt == g_pin_mtime) return;
    const int first = g_pin_mtime == -1;
    g_pin_mtime = mt;
    char old[16];
    memcpy(old, g_pin, sizeof old);
    g_pin[0] = 0;
    FILE *f = fopen(PS_PLAY_CFG "/webui_pin.txt", "rb");
    if (f)
    {
        if (fgets(g_pin, sizeof g_pin, f)) g_pin[strcspn(g_pin, "\r\n ")] = 0;
        fclose(f);
    }
    if (!first && strcmp(old, g_pin) != 0) /* a new PIN ends every session */
    {
        g_tok_n = 0;
        remove(PS_PLAY_CFG "/webui_tokens.txt");
        pp_log_write("webui", "auth", "PIN changed: sessions closed");
    }
}
static void auth_rand_hex(char out[33])
{
    unsigned char b[16];
    int ok = 0;
    const int rfd = open("/dev/urandom", O_RDONLY);
    if (rfd >= 0) { ok = read(rfd, b, 16) == 16; close(rfd); }
    if (!ok)
    {
        static uint64_t ctr;
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        uint64_t x = (uint64_t)ts.tv_nsec ^ ((uint64_t)time(NULL) << 20) ^ (uint64_t)(uintptr_t)&ts;
        for (int i = 0; i < 16; ++i)
        {
            uint64_t z = (x += 0x9E3779B97F4A7C15ULL + (++ctr));
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
            b[i] = (unsigned char)(z ^ (z >> 31));
        }
        pp_log_write("webui", "auth", "/dev/urandom not readable: clock-based session key");
    }
    for (int i = 0; i < 16; ++i) snprintf(out + i * 2, 3, "%02x", b[i]);
}
static unsigned auth_peer(int fd)
{
    struct sockaddr_in a;
    socklen_t al = sizeof a;
    if (getpeername(fd, (struct sockaddr *)&a, &al) != 0) return 0;
    return ntohl(a.sin_addr.s_addr);
}
/* 1 when the request may pass: no PIN set, the console itself, the PIN header, or a valid session cookie */
static int auth_ok(const char *req, unsigned ip)
{
    pthread_mutex_lock(&g_auth_mx);
    auth_reload();
    int ok = g_pin[0] == 0 || ip == 0x7F000001u;
    if (!ok)
    {
        const char *h = strcasestr(req, "\nX-PSPlay-PIN:");
        if (h)
        {
            h += 14;
            while (*h == ' ') ++h;
            const size_t pl = strlen(g_pin);
            ok = strncmp(h, g_pin, pl) == 0 && (h[pl] == '\r' || h[pl] == '\n' || h[pl] == 0);
        }
    }
    if (!ok)
    {
        const char *ck = strcasestr(req, "\nCookie:");
        const char *t = ck ? strstr(ck, "pp_auth=") : NULL;
        const char *eol = ck ? strchr(ck + 1, '\n') : NULL;
        if (t && (!eol || t < eol))
            for (int i = 0; i < g_tok_n && !ok; ++i) ok = strncmp(t + 8, g_tok[i], 32) == 0;
    }
    pthread_mutex_unlock(&g_auth_mx);
    return ok;
}
static void auth_login_page(int fd, const char *msg)
{
    char page[2600];
    snprintf(page, sizeof page,
             "<!doctype html><html><head><meta charset=utf-8><meta name=viewport content=\"width=device-width,initial-scale=1\">"
             "<title>PS Play</title><style>body{margin:0;min-height:100vh;display:grid;place-items:center;background:#0b0e14;color:#e8ecf4;"
             "font:16px system-ui,sans-serif}form{background:#141a26;padding:32px;border-radius:18px;width:min(320px,86vw);box-shadow:0 10px 40px #0008}"
             "h1{margin:0 0 6px;font-size:22px}p{margin:0 0 18px;color:#9aa4b8;font-size:14px}input{width:100%%;box-sizing:border-box;padding:14px;"
             "border-radius:12px;border:1px solid #2a3346;background:#0b0e14;color:#fff;font-size:22px;letter-spacing:6px;text-align:center}"
             "button{margin-top:14px;width:100%%;padding:13px;border:0;border-radius:12px;background:#4b8fe8;color:#fff;font-size:16px;font-weight:600}"
             ".e{color:#f87171;min-height:18px;margin:10px 0 0;font-size:14px}</style></head><body><form method=post action=/login>"
             "<h1>PS Play</h1><p>Enter the web panel PIN set on the PS5.</p><input name=pin type=password inputmode=numeric autocomplete=current-password "
             "maxlength=8 autofocus><button>Unlock</button><div class=e>%s</div></form></body></html>", msg ? msg : "");
    reply(fd, "401 Unauthorized", "text/html; charset=utf-8", page);
}
/* POST /login: a session cookie for the right PIN */
static void auth_login(int fd, const char *body, unsigned ip)
{
    char pin[16] = {0};
    if (body) query_param(body, "pin", pin, sizeof pin);
    const time_t now = time(NULL);
    pthread_mutex_lock(&g_auth_mx);
    auth_reload();
    int slot = -1, freei = -1;
    for (int i = 0; i < 16; ++i)
    {
        if (g_pin_fail[i].ip == ip && ip) slot = i;
        if (freei < 0 && (g_pin_fail[i].ip == 0 || g_pin_fail[i].until < now - 600)) freei = i;
    }
    if (slot >= 0 && g_pin_fail[slot].until > now)
    {
        pthread_mutex_unlock(&g_auth_mx);
        auth_login_page(fd, "Too many wrong PINs: wait 30 seconds.");
        return;
    }
    if (g_pin[0] && strcmp(pin, g_pin) == 0)
    {
        if (slot >= 0) g_pin_fail[slot].fails = 0;
        char tok[33];
        auth_rand_hex(tok);
        if (g_tok_n == 8) { memmove(g_tok[0], g_tok[1], sizeof(g_tok[0]) * 7); g_tok_n = 7; }
        memcpy(g_tok[g_tok_n++], tok, 33);
        auth_tokens_save();
        pthread_mutex_unlock(&g_auth_mx);
        char head[512];
        snprintf(head, sizeof head, "HTTP/1.1 303 See Other\r\nLocation: /\r\nSet-Cookie: pp_auth=%s; Path=/; HttpOnly; SameSite=Lax; Max-Age=2592000\r\n"
                 "Content-Length: 0\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", tok);
        send_all(fd, head, strlen(head));
        pp_log_write("webui", "auth", "login ok from %u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
        return;
    }
    if (slot < 0 && freei >= 0) { slot = freei; g_pin_fail[slot].ip = ip; g_pin_fail[slot].fails = 0; g_pin_fail[slot].until = 0; }
    if (slot >= 0 && ++g_pin_fail[slot].fails >= 5) { g_pin_fail[slot].until = now + 30; g_pin_fail[slot].fails = 0; }
    pthread_mutex_unlock(&g_auth_mx);
    pp_log_write("webui", "auth", "wrong PIN from %u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
    auth_login_page(fd, g_pin[0] ? "Wrong PIN." : "No PIN is set on the PS5.");
}

static void handle(int fd)
{'''
c = rep(c, '''static void handle(int fd)
{''', auth)
c = rep(c, '''    char *body = g_body_start;

    if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) { /* v8.78: the new panel */''', '''    char *body = g_body_start;

    { /* v8.94: web panel PIN */
        const unsigned peer = auth_peer(fd);
        if (strcmp(path, "/login") == 0)
        {
            if (is_post) auth_login(fd, body, peer);
            else auth_login_page(fd, NULL);
            goto cleanup;
        }
        const int open_path = strcmp(path, "/manifest.webmanifest") == 0 || strcmp(path, "/sw.js") == 0 ||
                              strcmp(path, "/icon-192.png") == 0 || strcmp(path, "/icon-512.png") == 0 || strcmp(path, "/favicon.ico") == 0;
        if (!open_path && !auth_ok(req, peer))
        {
            if (strncmp(path, "/api/", 5) == 0 || strcmp(path, "/status") == 0 || strcmp(path, "/cmd") == 0 || strcmp(path, "/play") == 0)
                reply(fd, "401 Unauthorized", "application/json", "{\\"login\\":true}");
            else
                auth_login_page(fd, NULL);
            goto cleanup;
        }
    }

    if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) { /* v8.78: the new panel */''')
for inc in ('#include <sys/stat.h>', '#include <fcntl.h>', '#include <arpa/inet.h>', '#include <time.h>'):
    if inc not in c: c = c.replace('#include <stdint.h>', '#include <stdint.h>\n' + inc, 1)
save('src/ppcore/pp_webui.c', c)
# the panel: a 401 goes to the login page
j = load('webui/app.js')
j = rep(j, '''const api = p => fetch(p).then(r => { if (!r.ok) throw new Error('HTTP ' + r.status); return r.text(); });
const japi = p => fetch(p).then(r => { if (!r.ok) throw new Error('HTTP ' + r.status); return r.json(); });''', '''const need_login = r => { if (r.status === 401) { location.href = '/login'; throw new Error('login'); } return r; }; // v8.94: web panel PIN
const api = p => fetch(p).then(need_login).then(r => { if (!r.ok) throw new Error('HTTP ' + r.status); return r.text(); });
const japi = p => fetch(p).then(need_login).then(r => { if (!r.ok) throw new Error('HTTP ' + r.status); return r.json(); });''')
j = rep(j, '''  body: typeof data === 'string' ? data : Object.keys(data || {}).map(k => enc(k) + '=' + enc(data[k])).join('&')}).then(r => r.text());''',
        '''  body: typeof data === 'string' ? data : Object.keys(data || {}).map(k => enc(k) + '=' + enc(data[k])).join('&')}).then(need_login).then(r => r.text());''')
save('webui/app.js', j)
subprocess.run([sys.executable, os.path.join(ROOT, 'tools/gen_webui_v2.py'), ROOT], check=True, stdout=subprocess.DEVNULL)
# the app: Settings > Network > Sharing & remote > Web panel PIN (row 94, keyboard target 92)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            {T("Clock at the top", "Orologio in alto"), &show_clock_, 0, 1, kOnOff},                               // v8.85''', '''            {T("Clock at the top", "Orologio in alto"), &show_clock_, 0, 1, kOnOff},                               // v8.85
            {T("Web panel PIN", "PIN del pannello web"), &tool_row_, 0, 0, kJbNames},                            // v8.94''')
s = rep(s, '''        {24, 62, 54, -1},                   // 105 Sharing & remote''', '''        {24, 62, 54, 94, -1},               // 105 Sharing & remote (v8.94: + web panel PIN)''')
s = rep(s, '''        Row rows[94]; // v8.10..v8.72 + v8.82: high contrast + v8.84: emulator cores + v8.85: 4 switches''', '''        Row rows[95]; // v8.10..v8.72 + v8.82: high contrast + v8.84: emulator cores + v8.85: 4 switches + v8.94: web PIN''')
s = rep(s, '''        rows[90] = {T("Start on the last page", "Avvia sull'ultima pagina"), ""}; // v8.85''', '''        rows[94] = {T("Web panel PIN", "PIN del pannello web"), ""}; // v8.94
        std::snprintf(rows[94].value, 32, "%s", ::access(psplay::dp("/data/ps_play/config/webui_pin.txt"), F_OK) == 0 ? "ON" : "OFF");
        rows[90] = {T("Start on the last page", "Avvia sull'ultima pagina"), ""}; // v8.85''')
s = rep(s, '''            else if (settings_sel_ == 88)                               // v8.82: high contrast''', '''            else if (settings_sel_ == 94)                               // v8.94: web panel PIN
                kbd_open(92, feedback, "");
            else if (settings_sel_ == 88)                               // v8.82: high contrast''')
s = rep(s, '''        if (kbd_target_ == 91) // v8.81: Homebrew Shop search''', '''        if (kbd_target_ == 92) // v8.94: web panel PIN - 4 to 8 digits, empty removes it
        {
            std::string p;
            for (char ch : q) if (ch >= '0' && ch <= '9') p += ch;
            ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
            if (q.empty() || q.find_first_not_of(' ') == std::string::npos)
            {
                std::remove(psplay::dp("/data/ps_play/config/webui_pin.txt"));
                store_note_ = T("Web panel PIN removed: anyone on your network can open the panel", "PIN del pannello rimosso: chiunque nella tua rete puo' aprire il pannello");
            }
            else if (p.size() < 4 || p.size() > 8 || p.size() != q.size())
                store_note_ = T("The PIN must be 4 to 8 digits", "Il PIN deve avere da 4 a 8 cifre");
            else if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/webui_pin.txt"), "wb"))
            {
                std::fprintf(f, "%s\\n", p.c_str());
                std::fclose(f);
                store_note_ = T("Web panel PIN set: browsers will ask for it", "PIN del pannello impostato: i browser lo chiederanno");
            }
            return;
        }
        if (kbd_target_ == 91) // v8.81: Homebrew Shop search''')
save('src/concepts/psplay.cpp', s)
print('patch_v894_a_pin: ok')
