# v8.14 (a): the phone page (/phone) and the API behind it
# One mobile page, installable on the home screen (/phone.webmanifest + icon), with:
#  - Remote: D-pad, Cross/Circle/Square/Triangle, L1/R1/L2/R2, Options (same masks as /api/pad)
#  - Keyboard: text typed on the phone goes into PS Play's keyboard (or is kept for the next one)
#  - Now playing: title and position of what plays on the console; "Continue on this phone"
#    opens the same stream at the same second (local files through /api/fs/get)
#  - Alerts: download finished, install started, torrent complete (toast + vibration while the
#    page is open; system notifications need HTTPS, which the console's web server doesn't have)
# New API (also for PS5Tool): POST /api/kbd, GET /api/now, GET /api/events?since=N
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
w = load('src/ppcore/pp_webui.c')

api_c = r'''
/* ---- v8.14: phone companion state (written by the app, read by /phone) ---- */
static pthread_mutex_t g_phone_mx = PTHREAD_MUTEX_INITIALIZER;
static char g_phone_text[1024];
static int g_phone_text_new = 0;
static char g_now_title[256], g_now_url[1024];
static int g_now_pos = 0, g_now_dur = 0, g_now_playing = 0;
#define PHONE_EV 16
static char g_ev[PHONE_EV][200];
static int g_ev_seq = 0;
void pp_webui_set_now(const char *title, const char *url, int pos, int dur, int playing)
{
    pthread_mutex_lock(&g_phone_mx);
    snprintf(g_now_title, sizeof(g_now_title), "%s", title ? title : "");
    snprintf(g_now_url, sizeof(g_now_url), "%s", url ? url : "");
    g_now_pos = pos; g_now_dur = dur; g_now_playing = playing;
    pthread_mutex_unlock(&g_phone_mx);
}
void pp_webui_push_event(const char *text)
{
    pthread_mutex_lock(&g_phone_mx);
    snprintf(g_ev[g_ev_seq % PHONE_EV], sizeof(g_ev[0]), "%s", text ? text : "");
    ++g_ev_seq;
    pthread_mutex_unlock(&g_phone_mx);
}
int pp_webui_take_text(char *out, int cap)
{
    int got = 0;
    pthread_mutex_lock(&g_phone_mx);
    if (g_phone_text_new && out && cap > 0) { snprintf(out, (size_t)cap, "%s", g_phone_text); g_phone_text_new = 0; got = 1; }
    pthread_mutex_unlock(&g_phone_mx);
    return got;
}
static void json_esc(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (const char *p = in; *p && o + 7 < cap; ++p) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c < 0x20) o += (size_t)snprintf(out + o, cap - o, "\\u%04x", c);
        else out[o++] = (char)c;
    }
    out[o] = 0;
}
'''
w = rep(w, 'static void reply(int fd, const char *status, const char *ctype,',
        api_c + '\nstatic void reply(int fd, const char *status, const char *ctype,')

page = r'''    /* v8.14: phone companion page + API */
    if (strcmp(path, "/phone") == 0) {
        static const char PHONE_PAGE[] =
            "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1,user-scalable=no'>"
            "<meta name='theme-color' content='#0b0e14'><link rel='manifest' href='/phone.webmanifest'>"
            "<link rel='apple-touch-icon' href='/phone-icon.png'><meta name='apple-mobile-web-app-capable' content='yes'>"
            "<title>PS Play</title><style>"
            "*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}body{margin:0;background:#0b0e14;color:#e8eaf0;"
            "font-family:sans-serif;user-select:none}header{display:flex;gap:6px;padding:12px;position:sticky;top:0;background:#0b0e14}"
            "header button{flex:1;padding:12px;border:0;border-radius:12px;background:#151a26;color:#9aa3b8;font-size:15px}"
            "header button.on{background:#2e86c1;color:#fff}section{display:none;padding:14px}section.on{display:block}"
            ".pad{display:grid;grid-template-columns:repeat(3,1fr);gap:10px;max-width:330px;margin:10px auto}"
            ".k{height:74px;border:0;border-radius:18px;background:#151a26;color:#e8eaf0;font-size:26px}"
            ".k:active,.k.press{background:#2e86c1}.row{display:flex;gap:10px;max-width:330px;margin:10px auto}.row .k{flex:1;height:56px;font-size:17px}"
            "textarea{width:100%;height:120px;padding:12px;font-size:17px;border-radius:12px;border:1px solid #2a3040;background:#141926;color:#e8eaf0}"
            ".big{width:100%;margin-top:12px;padding:16px;border:0;border-radius:12px;background:#2e86c1;color:#fff;font-size:17px;font-weight:600}"
            ".dim{color:#8a93a8}#toast{position:fixed;left:12px;right:12px;bottom:16px;padding:14px;border-radius:12px;"
            "background:#1f8f5a;color:#fff;display:none;font-size:15px}progress{width:100%;height:10px}"
            "</style></head><body><header><button data-t='r' class='on'>Remote</button><button data-t='k'>Keyboard</button>"
            "<button data-t='n'>Now playing</button></header>"
            "<section id='r' class='on'><div class='row'><button class='k' data-m='400'>L1</button><button class='k' data-m='100'>L2</button>"
            "<button class='k' data-m='200'>R2</button><button class='k' data-m='800'>R1</button></div>"
            "<div class='pad'><span></span><button class='k' data-m='10'>&#9650;</button><span></span>"
            "<button class='k' data-m='80'>&#9664;</button><button class='k' data-m='4000'>&#10005;</button>"
            "<button class='k' data-m='20'>&#9654;</button><span></span><button class='k' data-m='40'>&#9660;</button><span></span></div>"
            "<div class='row'><button class='k' data-m='8000'>&#9633;</button><button class='k' data-m='1000'>&#9651;</button>"
            "<button class='k' data-m='2000'>&#9675;</button><button class='k' data-m='8'>Options</button></div></section>"
            "<section id='k'><p class='dim'>Type here: the text goes into PS Play's keyboard, or is kept for the next "
            "time it opens (links, passwords, searches).</p><textarea id='tx' autocapitalize='off'></textarea>"
            "<button class='big' onclick='sendTx()'>Send to PS Play</button></section>"
            "<section id='n'><h2 id='nt'>Nothing playing</h2><p class='dim' id='np'></p><progress id='pb' max='1' value='0'></progress>"
            "<button class='big' id='cont' onclick='cont()' style='display:none'>Continue on this phone</button></section>"
            "<div id='toast'></div><script>"
            "var $=function(s){return document.querySelector(s)};"
            "document.querySelectorAll('header button').forEach(function(b){b.onclick=function(){"
            "document.querySelectorAll('header button,section').forEach(function(x){x.classList.remove('on')});"
            "b.classList.add('on');$('#'+b.dataset.t).classList.add('on');}});"
            "function pad(m){fetch('/api/pad?mask='+m).catch(function(){})}"
            "document.querySelectorAll('.k').forEach(function(b){var m=b.dataset.m;"
            "b.addEventListener('touchstart',function(e){e.preventDefault();b.classList.add('press');pad(m);if(navigator.vibrate)navigator.vibrate(12)});"
            "b.addEventListener('touchend',function(){b.classList.remove('press');pad('0')});"
            "b.addEventListener('mousedown',function(){pad(m)});b.addEventListener('mouseup',function(){pad('0')});});"
            "function toast(t){var e=$('#toast');e.textContent=t;e.style.display='block';if(navigator.vibrate)navigator.vibrate([60,40,60]);"
            "clearTimeout(window.tt);window.tt=setTimeout(function(){e.style.display='none'},4000)}"
            "function sendTx(){var v=$('#tx').value;if(!v)return;fetch('/api/kbd',{method:'POST',headers:{'Content-Type':"
            "'application/x-www-form-urlencoded'},body:'t='+encodeURIComponent(v)}).then(function(){toast('Sent');$('#tx').value='';})}"
            "var now=null;function fmt(s){s=Math.max(0,s|0);return Math.floor(s/60)+':'+('0'+s%60).slice(-2)}"
            "function poll(){fetch('/api/now').then(function(r){return r.json()}).then(function(j){now=j;"
            "$('#nt').textContent=j.playing?j.title:'Nothing playing';$('#np').textContent=j.playing?fmt(j.pos)+' / '+fmt(j.dur):'';"
            "$('#pb').value=j.dur?j.pos/j.dur:0;$('#cont').style.display=j.playing&&j.url?'block':'none';}).catch(function(){})}"
            "function cont(){if(!now)return;var u=now.url.indexOf('http')==0?now.url:'/api/fs/get?path='+encodeURIComponent(now.url);"
            "location.href=u+'#t='+(now.pos|0);}"
            "var seq=-1;function ev(){fetch('/api/events?since='+seq).then(function(r){return r.json()}).then(function(j){"
            "if(seq>=0)j.events.forEach(function(t){toast(t)});seq=j.seq;}).catch(function(){})}"
            "poll();ev();setInterval(poll,2000);setInterval(ev,4000);"
            "</script></body></html>";
        reply(fd, "200 OK", "text/html; charset=utf-8", PHONE_PAGE);
        goto cleanup;
    }
    if (strcmp(path, "/phone.webmanifest") == 0) {
        reply(fd, "200 OK", "application/manifest+json",
              "{\"name\":\"PS Play\",\"short_name\":\"PS Play\",\"start_url\":\"/phone\",\"display\":\"standalone\","
              "\"background_color\":\"#0b0e14\",\"theme_color\":\"#0b0e14\","
              "\"icons\":[{\"src\":\"/phone-icon.png\",\"sizes\":\"512x512\",\"type\":\"image/png\"}]}");
        goto cleanup;
    }
    if (strcmp(path, "/phone-icon.png") == 0) {
        FILE *f = fopen("/app0/sce_sys/icon0.png", "rb");
        if (!f) { reply(fd, "404 Not Found", "text/plain", "no icon\n"); goto cleanup; }
        static char ibuf[512 * 1024];
        size_t n = fread(ibuf, 1, sizeof(ibuf), f);
        fclose(f);
        char hd[256];
        int hl = snprintf(hd, sizeof(hd), "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: %zu\r\n"
                          "Cache-Control: max-age=86400\r\nConnection: close\r\n\r\n", n);
        send(fd, hd, (size_t)hl, MSG_NOSIGNAL);
        send(fd, ibuf, n, MSG_NOSIGNAL);
        goto cleanup;
    }
    if (strcmp(path, "/api/kbd") == 0 && is_post && body) {
        char t[1024] = {0};
        query_param(body, "t", t, sizeof(t));
        pthread_mutex_lock(&g_phone_mx);
        snprintf(g_phone_text, sizeof(g_phone_text), "%s", t);
        g_phone_text_new = t[0] != 0;
        pthread_mutex_unlock(&g_phone_mx);
        reply(fd, "200 OK", "text/plain", "ok\n");
        goto cleanup;
    }
    if (strcmp(path, "/api/now") == 0) {
        char js[2048], t1[520], t2[2100];
        pthread_mutex_lock(&g_phone_mx);
        json_esc(g_now_title, t1, sizeof(t1));
        json_esc(g_now_url, t2, sizeof(t2));
        snprintf(js, sizeof(js), "{\"playing\":%s,\"title\":\"%s\",\"url\":\"%s\",\"pos\":%d,\"dur\":%d}",
                 g_now_playing ? "true" : "false", t1, t2, g_now_pos, g_now_dur);
        pthread_mutex_unlock(&g_phone_mx);
        reply(fd, "200 OK", "application/json", js);
        goto cleanup;
    }
    if (strcmp(path, "/api/events") == 0) {
        char since_s[16] = {0};
        if (query) query_param(query, "since", since_s, sizeof(since_s));
        int since = since_s[0] ? atoi(since_s) : -1;
        char js[4096];
        size_t o = 0;
        pthread_mutex_lock(&g_phone_mx);
        o += (size_t)snprintf(js + o, sizeof(js) - o, "{\"seq\":%d,\"events\":[", g_ev_seq);
        if (since >= 0) {
            int from = since < g_ev_seq - PHONE_EV ? g_ev_seq - PHONE_EV : since;
            for (int i = from; i < g_ev_seq && o + 420 < sizeof(js); ++i) {
                char e[420];
                json_esc(g_ev[i % PHONE_EV], e, sizeof(e));
                o += (size_t)snprintf(js + o, sizeof(js) - o, "%s\"%s\"", i > from ? "," : "", e);
            }
        }
        pthread_mutex_unlock(&g_phone_mx);
        snprintf(js + o, sizeof(js) - o, "]}");
        reply(fd, "200 OK", "application/json", js);
        goto cleanup;
    }
'''
w = rep(w, '    /* v8.03: login dei servizi dal telefono (QR nella pagina Streaming) */\n',
        page + '    /* v8.03: login dei servizi dal telefono (QR nella pagina Streaming) */\n')
save('src/ppcore/pp_webui.c', w)
h = load('src/ppcore/pp_webui.h')
h = rep(h, '#ifdef __cplusplus\n}\n#endif\n#endif /* PP_WEBUI_H */',
        '/* v8.14: phone companion */\nvoid pp_webui_set_now(const char *title, const char *url, int pos, int dur, int playing);\n'
        'void pp_webui_push_event(const char *text);\nint pp_webui_take_text(char *out, int cap);\n\n'
        '#ifdef __cplusplus\n}\n#endif\n#endif /* PP_WEBUI_H */')
save('src/ppcore/pp_webui.h', h)
print('patch_v814_a_phone_webui: ok')
