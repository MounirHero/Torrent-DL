# v8.03 (a): WebUI - pagina /svc per il login dei servizi dal telefono (QR)
#  - GET  /svc            pagina mobile: servizio (Jellyfin/Emby/Xtream/Kodi), indirizzo, utente, password
#  - GET  /api/services   stato: per ogni servizio se l'indirizzo e' impostato (password mai restituite)
#  - POST /api/services   k=<url_|user_|pass_><servizio>&v=<valore> -> /data/ps_play/services.cfg
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
w = load('src/ppcore/pp_webui.c')
helper = r'''
/* v8.03: scrive/sostituisce k=v in un file chiave=valore (services.cfg) */
static int svc_cfg_set(const char *path, const char *k, const char *v)
{
    FILE *in = fopen(path, "r");
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *out = fopen(tmp, "w");
    if (!out) { if (in) fclose(in); return -1; }
    const size_t kl = strlen(k);
    int done = 0;
    char line[1024];
    if (in) {
        while (fgets(line, sizeof(line), in)) {
            if (strncmp(line, k, kl) == 0 && line[kl] == '=') {
                if (v[0]) fprintf(out, "%s=%s\n", k, v);
                done = 1;
            } else
                fputs(line, out);
        }
        fclose(in);
    }
    if (!done && v[0]) fprintf(out, "%s=%s\n", k, v);
    fclose(out);
    return rename(tmp, path);
}
'''
w = rep(w, 'static void reply(int fd, const char *status, const char *ctype,',
        helper + '\nstatic void reply(int fd, const char *status, const char *ctype,')
route = r'''    /* v8.03: login dei servizi dal telefono (QR nella pagina Streaming) */
    if (strcmp(path, "/svc") == 0) {
        static const char SVC_PAGE[] =
            "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<title>PS Play - Services</title><style>"
            "body{background:#0b0e14;color:#e8eaf0;font-family:sans-serif;margin:0;padding:24px;}"
            "h1{font-size:22px;margin:0 0 6px;}p{color:#8a93a8;margin:0 0 18px;font-size:14px;}"
            "label{display:block;margin:14px 0 6px;font-size:14px;color:#b8c0d0;}"
            "input,select{width:100%;box-sizing:border-box;padding:14px;font-size:16px;border-radius:10px;"
            "border:1px solid #2a3040;background:#141926;color:#e8eaf0;}"
            "button{margin-top:22px;width:100%;padding:16px;font-size:17px;border:0;border-radius:12px;"
            "background:#2e86c1;color:#fff;font-weight:600;}#st{margin-top:16px;text-align:center;}"
            "</style></head><body><h1>PS Play &middot; Services</h1>"
            "<p>Sign in to a media server. The console picks it up right away.</p>"
            "<label>Service</label><select id='k'><option value='jellyfin'>Jellyfin</option>"
            "<option value='emby'>Emby</option><option value='xtream'>Xtream Codes</option>"
            "<option value='kodi'>Kodi</option></select>"
            "<label>Server address</label><input id='u' placeholder='http://192.168.1.10:8096' autocapitalize='off'>"
            "<label>Username</label><input id='n' autocapitalize='off'>"
            "<label>Password</label><input id='p' type='password'>"
            "<button onclick='go()'>Save on the console</button><div id='st'></div>"
            "<script>"
            "var h=location.hash.replace('#','');if(h)document.getElementById('k').value=h;"
            "function put(k,v){return fetch('/api/services',{method:'POST',headers:{'Content-Type':"
            "'application/x-www-form-urlencoded'},body:'k='+encodeURIComponent(k)+'&v='+encodeURIComponent(v)});}"
            "function go(){var k=document.getElementById('k').value,u=document.getElementById('u').value.trim();"
            "var st=document.getElementById('st');if(!/^https?:\\/\\//.test(u)){st.textContent='Enter an http(s):// address';return;}"
            "put('url_'+k,u).then(function(){return put('user_'+k,document.getElementById('n').value);})"
            ".then(function(){return put('pass_'+k,document.getElementById('p').value);})"
            ".then(function(){st.textContent='Saved. You can close this page.';})"
            ".catch(function(){st.textContent='Error: console not reachable';});}"
            "</script></body></html>";
        reply(fd, "200 OK", "text/html; charset=utf-8", SVC_PAGE);
        goto cleanup;
    }
    if (strcmp(path, "/api/services") == 0) {
        const char *svp = PS_PLAY_ROOT "/services.cfg";
        if (is_post && body) {
            char k[64] = {0}, v[512] = {0};
            query_param(body, "k", k, sizeof(k));
            query_param(body, "v", v, sizeof(v));
            int ok = (strncmp(k, "url_", 4) == 0 || strncmp(k, "user_", 5) == 0 || strncmp(k, "pass_", 5) == 0);
            for (const char *p = k; ok && *p; p++)
                if (!isalnum((unsigned char)*p) && *p != '_') ok = 0;
            for (const char *p = v; ok && *p; p++)
                if (*p == '\n' || *p == '\r') ok = 0;
            if (!ok) { reply(fd, "400 Bad Request", "text/plain", "bad key\n"); goto cleanup; }
            mkdir(PS_PLAY_ROOT, 0777);
            if (svc_cfg_set(svp, k, v) != 0) { reply(fd, "500 Error", "text/plain", "write fail\n"); goto cleanup; }
            reply(fd, "200 OK", "text/plain", "ok\n");
            goto cleanup;
        }
        char js[512] = "{";
        static const char *const kS[] = {"jellyfin", "emby", "xtream", "kodi"};
        for (int i = 0; i < 4; i++) {
            char key[32], line[1024];
            snprintf(key, sizeof(key), "url_%s=", kS[i]);
            int set = 0;
            FILE *f = fopen(svp, "r");
            if (f) { while (fgets(line, sizeof(line), f)) if (strncmp(line, key, strlen(key)) == 0 && line[strlen(key)] > ' ') set = 1; fclose(f); }
            char part[64];
            snprintf(part, sizeof(part), "%s\"%s\":%s", i ? "," : "", kS[i], set ? "true" : "false");
            strncat(js, part, sizeof(js) - strlen(js) - 1);
        }
        strncat(js, "}", sizeof(js) - strlen(js) - 1);
        reply(fd, "200 OK", "application/json", js);
        goto cleanup;
    }
'''
w = rep(w, '    if (strcmp(path, "/send") == 0) {', route + '    if (strcmp(path, "/send") == 0) {')
save('src/ppcore/pp_webui.c', w)
print('patch_v803_a_webui_svc: ok')
