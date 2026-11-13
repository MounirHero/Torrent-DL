# v8.96 (c): Ladybird's JavaScript engine (LibJS) inside PS Play - a "JavaScript" page in the web panel.
#  js.elf is Kimi's LibJS interpreter payload (tools/ladybird/ladybird-ps5-js-elf.zip, with its NOTES and patches): it runs
#  /data/ps_play/ladybird/test.js and writes /data/ps_play/logs/ladybird_js.log.
#  - assets/ladybird/js.elf ships with the app; /data/ps_play/ladybird/js.elf, when present, is used instead (newer builds).
#  - POST /api/v2/js (body = the code): one run at a time (409 when busy); writes test.js, clears the log, sends js.elf to
#    the ELF loader (127.0.0.1:9021, pp_payload_send), then reads the log until it stops growing for 1.5 s (20 s at most)
#    and answers {"ok","timeout","ms","out"} (256 KB of output at most).
#  - Panel page "JavaScript": editor (kept in the browser), examples, Run on PS5, output.
import io, os, zipfile
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
zp = os.path.join(ROOT, 'tools/ladybird/ladybird-ps5-js-elf.zip')
os.makedirs(os.path.join(ROOT, 'assets/ladybird'), exist_ok=True)
with zipfile.ZipFile(zp) as z:
    for name, out in (('js.elf', 'js.elf'), ('NOTES.md', 'NOTES.md')):
        open(os.path.join(ROOT, 'assets/ladybird', out), 'wb').write(z.read(name))
c = load('src/ppcore/pp_webui.c')
# webui_jesc drops control characters (fine for names); console output needs its newlines and tabs
c = rep(c, """static int webui_jesc(const char *in, char *out, int cap)
{""", """/* v8.96: JSON escape for text that keeps its lines (console output): \\\\n \\\\r \\\\t and \\\\u00XX */
static int webui_jesc_text(const char *in, char *out, int cap)
{
    static const char hx[] = "0123456789abcdef";
    int o = 0;
    for (const unsigned char *p = (const unsigned char *)(in ? in : ""); *p && o < cap - 7; ++p) {
        const unsigned char ch = *p;
        if (ch == '"' || ch == '\\\\') { out[o++] = '\\\\'; out[o++] = (char)ch; }
        else if (ch == '\\n') { out[o++] = '\\\\'; out[o++] = 'n'; }
        else if (ch == '\\r') { out[o++] = '\\\\'; out[o++] = 'r'; }
        else if (ch == '\\t') { out[o++] = '\\\\'; out[o++] = 't'; }
        else if (ch < 32) { out[o++] = '\\\\'; out[o++] = 'u'; out[o++] = '0'; out[o++] = '0'; out[o++] = hx[ch >> 4]; out[o++] = hx[ch & 15]; }
        else out[o++] = (char)ch;
    }
    out[o] = 0;
    return o;
}
static int webui_jesc(const char *in, char *out, int cap)
{""")
c = rep(c, '''    if (strcmp(path, "/api/v2/get") == 0) { /* v8.79: snapshots published by the app (settings, games, music) */''', '''    if (strcmp(path, "/api/v2/js") == 0) { /* v8.96: run JavaScript on the PS5 with Ladybird's LibJS (js.elf) */
        static pthread_mutex_t js_mx = PTHREAD_MUTEX_INITIALIZER;
        if (!is_post) { reply(fd, "405 Method Not Allowed", "application/json", "{\\"ok\\":false,\\"err\\":\\"POST the code\\"}"); goto cleanup; }
        if (pthread_mutex_trylock(&js_mx) != 0) { reply(fd, "409 Conflict", "application/json", "{\\"ok\\":false,\\"err\\":\\"A script is already running\\"}"); goto cleanup; }
        const size_t clen = (g_body_start && n > (ssize_t)(g_body_start - req)) ? (size_t)(n - (g_body_start - req)) : 0;
        mkdir(PS_PLAY_DATA "/ladybird", 0777);
        FILE *jf = fopen(PS_PLAY_DATA "/ladybird/test.js", "wb");
        if (jf) { if (clen) fwrite(g_body_start, 1, clen, jf); fclose(jf); }
        remove(PS_PLAY_DATA "/logs/ladybird_js.log");
        const char *elf = access(PS_PLAY_DATA "/ladybird/js.elf", R_OK) == 0 ? PS_PLAY_DATA "/ladybird/js.elf" : "/app0/assets/ladybird/js.elf";
        if (!jf || access(elf, R_OK) != 0)
        {
            pthread_mutex_unlock(&js_mx);
            reply(fd, "500 Error", "application/json", jf ? "{\\"ok\\":false,\\"err\\":\\"js.elf is missing\\"}" : "{\\"ok\\":false,\\"err\\":\\"cannot write test.js\\"}");
            goto cleanup;
        }
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        if (pp_payload_send("127.0.0.1", 9021, elf) != 0)
        {
            pthread_mutex_unlock(&js_mx);
            reply(fd, "503 Service Unavailable", "application/json", "{\\"ok\\":false,\\"err\\":\\"The ELF loader is not listening on port 9021\\"}");
            goto cleanup;
        }
        pp_log_write("webui", "js", "js.elf sent (%s), %zu bytes of code", elf, clen);
        long last = -1;
        int stable = 0, waited = 0;
        for (; waited < 200 && stable < 15; ++waited) /* 100 ms steps: done when the log stops growing for 1.5 s, 20 s at most */
        {
            usleep(100 * 1000);
            struct stat ls;
            const long sz = stat(PS_PLAY_DATA "/logs/ladybird_js.log", &ls) == 0 ? (long)ls.st_size : -1;
            stable = (sz > 0 && sz == last) ? stable + 1 : 0;
            last = sz;
        }
        clock_gettime(CLOCK_MONOTONIC, &t1);
        const long ms = (long)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000);
        char *out = (char *)calloc(1, 262145);
        char *esc = (char *)malloc(262144 * 6 + 64);
        size_t on = 0;
        FILE *lf = fopen(PS_PLAY_DATA "/logs/ladybird_js.log", "rb");
        if (lf && out) { on = fread(out, 1, 262144, lf); out[on] = 0; }
        if (lf) fclose(lf);
        if (!out || !esc) { free(out); free(esc); pthread_mutex_unlock(&js_mx); reply(fd, "500 Error", "application/json", "{\\"ok\\":false,\\"err\\":\\"oom\\"}"); goto cleanup; }
        int eo = snprintf(esc, 64, "{\\"ok\\":true,\\"timeout\\":%s,\\"ms\\":%ld,\\"out\\":\\"", stable < 15 ? "true" : "false", ms);
        eo += webui_jesc_text(out, esc + eo, 262144 * 6);
        snprintf(esc + eo, 8, "\\"}");
        pp_log_write("webui", "js", "done in %ld ms, %zu bytes of output%s", ms, on, stable < 15 ? " (timeout)" : "");
        pthread_mutex_unlock(&js_mx);
        reply(fd, "200 OK", "application/json", esc);
        free(out);
        free(esc);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/get") == 0) { /* v8.79: snapshots published by the app (settings, games, music) */''')
save('src/ppcore/pp_webui.c', c)
h = load('webui/index.html')
h = rep(h, '<symbol id="i-log" viewBox="0 0 24 24">', '<symbol id="i-code" viewBox="0 0 24 24"><path d="M9.4 16.6 4.8 12l4.6-4.6L8 6l-6 6 6 6 1.4-1.4zm5.2 0 4.6-4.6-4.6-4.6L16 6l6 6-6 6-1.4-1.4z"/></symbol><symbol id="i-log" viewBox="0 0 24 24">')
save('webui/index.html', h)
j = load('webui/app.js')
j = rep(j, '''/* ---------- navigation ---------- */
const NAV = ['dash', 'remote', 'files', 'downloads', 'iptv', 'cast', 'library', 'shop', 'settings', 'logs'];''', r'''/* ---------- v8.96: JavaScript on the PS5 (Ladybird LibJS, js.elf) ---------- */
const JS_EX = {
  'Hello': "console.log('Hello from Ladybird on the PS5!');\nconsole.log('2 + 2 =', 2 + 2);",
  'Speed test': "const t = Date.now();\nconst fib = n => n < 2 ? n : fib(n - 1) + fib(n - 2);\nconsole.log('fib(25) =', fib(25), 'in', Date.now() - t, 'ms');",
  'Objects and JSON': "const games = [{t: 'Astro', y: 2024}, {t: 'Returnal', y: 2021}];\nconst m = new Map(games.map(g => [g.t, g.y]));\nconsole.log(JSON.stringify([...m]), [...new Set([3, 1, 3, 2])].sort());",
  'Async': "const wait = ms => new Promise(r => setTimeout(r, ms));\n(async () => { console.log('start'); await wait(300); console.log('after 300 ms'); })();",
  'Dates and text': "const d = new Date();\nconsole.log(d.toISOString());\nconsole.log('Città'.normalize('NFD').length, 'ÄÖÜ'.toLowerCase(), [...'héllo'].reverse().join(''));"
};
P.js = {
  title: 'JavaScript', icon: 'code',
  render(v) {
    let saved = '';
    try { saved = localStorage.getItem('pp_js') || ''; } catch (e) {}
    v.innerHTML = `<div class="card"><p class="dim" style="margin:0 0 12px">Runs on the PS5 with Ladybird's JavaScript engine (LibJS, interpreter). <code>console.log()</code> appears below.</p>
      <textarea class="input" id="js-code" rows="12" spellcheck="false" autocapitalize="off" style="width:100%;box-sizing:border-box;font:13px/1.5 ui-monospace,Menlo,Consolas,monospace;resize:vertical"></textarea>
      <div class="row" style="margin-top:10px;flex-wrap:wrap"><button class="btn acc" id="js-run">${icon('play')}Run on PS5</button>
      <select class="input" id="js-ex" style="flex:1;min-width:160px"><option value="">Examples...</option>${Object.keys(JS_EX).map(k => `<option>${esc(k)}</option>`).join('')}</select></div>
      <pre class="log" id="js-out">Output appears here.</pre></div>`;
    const ta = $('#js-code');
    ta.value = saved || JS_EX['Hello'];
    ta.oninput = () => { try { localStorage.setItem('pp_js', ta.value); } catch (e) {} };
    $('#js-ex').onchange = e => { if (JS_EX[e.target.value]) { ta.value = JS_EX[e.target.value]; ta.oninput(); } e.target.value = ''; };
    $('#js-run').onclick = () => {
      const b = $('#js-run'), o = $('#js-out');
      b.disabled = true; o.textContent = 'Running on the PS5...';
      fetch('/api/v2/js', {method: 'POST', headers: {'Content-Type': 'text/plain'}, body: ta.value}).then(need_login).then(r => r.json())
        .then(r => { o.textContent = r.ok ? ((r.out || '(no output)') + `\n-- ${r.ms} ms${r.timeout ? ' (still running after 20 s: the output may be partial)' : ''}`) : ('Error: ' + (r.err || '?')); })
        .catch(e => { o.textContent = 'Error: ' + e.message; })
        .finally(() => { b.disabled = false; });
    };
  }
};
/* ---------- navigation ---------- */
const NAV = ['dash', 'remote', 'files', 'downloads', 'iptv', 'cast', 'library', 'shop', 'settings', 'js', 'logs'];''')
save('webui/app.js', j)
import subprocess, sys
subprocess.run([sys.executable, os.path.join(ROOT, 'tools/gen_webui_v2.py'), ROOT], check=True, stdout=subprocess.DEVNULL)
print('patch_v896_c_ladybird: ok')
