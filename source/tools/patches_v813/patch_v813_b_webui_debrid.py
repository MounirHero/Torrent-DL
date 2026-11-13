# v8.13 (b): WebUI - debrid keys from the phone
# The /svc page gets a "Debrid services" section: Real-Debrid, AllDebrid and Premiumize API keys.
# POST /api/debrid k=<realdebrid|alldebrid|premiumize>&v=<key> writes
# /data/ps_play/config/<k>.key (an empty value removes it). GET /api/debrid says which are set
# (the keys themselves are never sent back). Before this, the Real-Debrid key had to be written
# into that file by hand.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
w = load('src/ppcore/pp_webui.c')
w = rep(w, '''            "<button onclick='go()'>Save on the console</button><div id='st'></div>"''',
        '''            "<button onclick='go()'>Save on the console</button><div id='st'></div>"
            "<h1 style='margin-top:36px'>Debrid services</h1>"
            "<p>Paste an API key: PS Play uses it to unlock host links (Real-Debrid first, then "
            "AllDebrid, then Premiumize). Leave empty and save to remove a key.</p>"
            "<label>Service</label><select id='dk'><option value='realdebrid'>Real-Debrid</option>"
            "<option value='alldebrid'>AllDebrid</option><option value='premiumize'>Premiumize</option></select>"
            "<label>API key</label><input id='dv' autocapitalize='off' autocomplete='off'>"
            "<button onclick='dgo()'>Save key</button><div id='dst'></div>"''')
w = rep(w, '''            ".catch(function(){st.textContent='Error: console not reachable';});}"''',
        '''            ".catch(function(){st.textContent='Error: console not reachable';});}"
            "function dgo(){var k=document.getElementById('dk').value,v=document.getElementById('dv').value.trim();"
            "var d=document.getElementById('dst');fetch('/api/debrid',{method:'POST',headers:{'Content-Type':"
            "'application/x-www-form-urlencoded'},body:'k='+k+'&v='+encodeURIComponent(v)})"
            ".then(function(r){d.textContent=r.ok?(v?'Key saved.':'Key removed.'):'Error';})"
            ".catch(function(){d.textContent='Error: console not reachable';});}"
            "if(location.hash=='#debrid')setTimeout(function(){document.getElementById('dk').scrollIntoView();},50);"''')
w = rep(w, '''    if (strcmp(path, "/api/services") == 0) {''', '''    if (strcmp(path, "/api/debrid") == 0) { /* v8.13 */
        static const char *const kD[] = {"realdebrid", "alldebrid", "premiumize"};
        if (is_post && body) {
            char k[32] = {0}, v[256] = {0};
            query_param(body, "k", k, sizeof(k));
            query_param(body, "v", v, sizeof(v));
            int ok = 0;
            for (int i = 0; i < 3; i++) if (strcmp(k, kD[i]) == 0) ok = 1;
            for (const char *p = v; ok && *p; p++) if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_') ok = 0;
            if (!ok) { reply(fd, "400 Bad Request", "text/plain", "bad key\\n"); goto cleanup; }
            char path_k[256];
            mkdir(PS_PLAY_CFG, 0777);
            snprintf(path_k, sizeof(path_k), PS_PLAY_CFG "/%s.key", k);
            if (!v[0]) unlink(path_k);
            else {
                FILE *f = fopen(path_k, "w");
                if (!f) { reply(fd, "500 Error", "text/plain", "write fail\\n"); goto cleanup; }
                fprintf(f, "%s\\n", v);
                fclose(f);
            }
            reply(fd, "200 OK", "text/plain", "ok\\n");
            goto cleanup;
        }
        char js[160] = "{";
        for (int i = 0; i < 3; i++) {
            char path_k[256], part[48];
            snprintf(path_k, sizeof(path_k), PS_PLAY_CFG "/%s.key", kD[i]);
            snprintf(part, sizeof(part), "%s\\"%s\\":%s", i ? "," : "", kD[i], access(path_k, R_OK) == 0 ? "true" : "false");
            strncat(js, part, sizeof(js) - strlen(js) - 1);
        }
        strncat(js, "}", sizeof(js) - strlen(js) - 1);
        reply(fd, "200 OK", "application/json", js);
        goto cleanup;
    }
    if (strcmp(path, "/api/services") == 0) {''')
save('src/ppcore/pp_webui.c', w)
print('patch_v813_b_webui_debrid: ok')
