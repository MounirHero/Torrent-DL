# v9.01 (d): web panel > Library > Photos - the console's captures as two albums, like the app (v8.98).
#  - /api/gallery/albums: the per-game folders of /user/av_contents/photo and /video are replaced by "Screenshots"
#    (path av:photo) and "Screen recordings" (av:video), with count and the newest picture as cover.
#  - GET /api/gallery/av?k=photo|video: every picture / video under /user/av_contents (depth 6, thumbnail folders and
#    .nomedia folders skipped), newest first, 5000 at most: {"items":[{"path","name","size","mt"}]}.
#  - Photos page: av:photo opens in the picture grid; av:video opens as a list with Play on PS5.
import io, os, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
c = load('src/ppcore/pp_webui.c')
helper = r'''/* v9.01: the console's captures for the panel - pictures (kind 1) or videos (kind 2) under /user/av_contents */
typedef struct { char path[480]; long mt; long long sz; } wui_av_item;
static void wui_av_scan(const char *dir, int kind, wui_av_item *out, int *n, int cap, int depth)
{
    if (depth < 0 || *n >= cap) return;
    char nm[600];
    snprintf(nm, sizeof nm, "%s/.nomedia", dir);
    if (access(nm, F_OK) == 0) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && *n < cap) {
        if (e->d_name[0] == '.') continue;
        char full[600];
        snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (strcasestr(e->d_name, "thumbnail") || !strcasecmp(e->d_name, "thumbs")) continue;
            wui_av_scan(full, kind, out, n, cap, depth - 1);
        } else if (webui_is_media(e->d_name, 1) == kind && strlen(full) < sizeof out[0].path) {
            snprintf(out[*n].path, sizeof out[0].path, "%s", full);
            out[*n].mt = (long)st.st_mtime;
            out[*n].sz = (long long)st.st_size;
            (*n)++;
        }
    }
    closedir(d);
}
static int wui_av_newest_first(const void *a, const void *b)
{
    const wui_av_item *x = (const wui_av_item *)a, *y = (const wui_av_item *)b;
    return x->mt != y->mt ? (y->mt > x->mt ? 1 : -1) : strcmp(x->path, y->path);
}
/* malloc'd, sorted newest first; *n items */
static wui_av_item *wui_av_list(int kind, int *n)
{
    const int cap = 5000;
    wui_av_item *v = (wui_av_item *)malloc(sizeof(wui_av_item) * (size_t)cap);
    *n = 0;
    if (!v) return NULL;
    wui_av_scan("/user/av_contents", kind, v, n, cap, 6);
    qsort(v, (size_t)*n, sizeof *v, wui_av_newest_first);
    return v;
}

static void handle(int fd)
{'''
c = rep(c, '''static void handle(int fd)
{''', helper)
c = rep(c, '''        o += snprintf(json+o, 131072-(size_t)o, "[");
        for (ri = 0; roots[ri] && o < 131072 - 3000; ri++) {''', '''        o += snprintf(json+o, 131072-(size_t)o, "[");
        { /* v9.01: the console's captures as two albums (newest first), instead of one per game */
            static const struct { int kind; const char *name, *path; } av[] = {{1, "Screenshots", "av:photo"}, {2, "Screen recordings", "av:video"}};
            for (int k = 0; k < 2; k++) {
                int an = 0;
                wui_av_item *v = wui_av_list(av[k].kind, &an);
                if (v && an > 0) {
                    char ce[1100];
                    webui_jesc(av[k].kind == 1 ? v[0].path : "", ce, sizeof ce);
                    o += snprintf(json+o, 131072-(size_t)o, "%s{\\"name\\":\\"%s\\",\\"path\\":\\"%s\\",\\"count\\":%d,\\"cover\\":\\"%s\\"}",
                                  first ? "" : ",", av[k].name, av[k].path, an, ce);
                    first = 0;
                }
                free(v);
            }
        }
        for (ri = 0; roots[ri] && o < 131072 - 3000; ri++) {
            if (ri >= 3) continue; /* v9.01: av_contents is in the two albums above */''')
c = rep(c, '''    if (strcmp(path, "/api/gallery/albums") == 0 && !is_post && !is_put) {''', '''    if (strcmp(path, "/api/gallery/av") == 0 && !is_post && !is_put) { /* v9.01: Screenshots / Screen recordings */
        char k[16] = {0};
        if (query) query_param(query, "k", k, sizeof k);
        int an = 0;
        wui_av_item *v = wui_av_list(strcmp(k, "video") == 0 ? 2 : 1, &an);
        char *json = (char *)malloc((size_t)an * 1300 + 64);
        if (!json) { free(v); reply(fd, "500 Error", "text/plain", "oom"); goto cleanup; }
        int o = snprintf(json, 64, "{\\"items\\":[");
        for (int i = 0; i < an; i++) {
            char pe[1100], ne[600];
            const char *slash = strrchr(v[i].path, '/');
            webui_jesc(v[i].path, pe, sizeof pe);
            webui_jesc(slash ? slash + 1 : v[i].path, ne, sizeof ne);
            o += snprintf(json + o, 1300, "%s{\\"path\\":\\"%s\\",\\"name\\":\\"%s\\",\\"size\\":%lld,\\"mt\\":%ld}", i ? "," : "", pe, ne, v[i].sz, v[i].mt);
        }
        snprintf(json + o, 8, "]}");
        free(v);
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }
    if (strcmp(path, "/api/gallery/albums") == 0 && !is_post && !is_put) {''')
save('src/ppcore/pp_webui.c', c)
j = load('webui/app.js')
j = rep(j, '''      if (e.target.closest('#lb-back')) { this.photos = null; this.draw(); }''', '''      if (e.target.closest('#lb-back')) { this.photos = null; this.avVideos = null; this.draw(); }''')
j = rep(j, '''      const th = p => `/api/fs/get?inline=1&path=${enc(p)}`;
      if (this.photos) {''', '''      const th = p => `/api/fs/get?inline=1&path=${enc(p)}`;
      if (this.avVideos) { // v9.01: the console's screen recordings
        el.innerHTML = `<div class="row" style="margin-bottom:12px"><button class="btn sm" id="lb-back">${icon('up')}Albums</button><b style="flex:1">${esc(this.albumName)}</b><span class="dim">${this.avVideos.length}</span></div>` +
          (this.avVideos.length ? `<div class="list">${this.avVideos.map(x => `<div class="item"><div class="ic">${icon('film')}</div><div class="m"><div class="tt">${esc(x.name)}</div><div class="st">${new Date(x.mt * 1000).toLocaleString()} &middot; ${fmtB(x.size)}</div></div>
          <button class="btn icon acc" data-play="${esc(x.path)}" title="Play on PS5">${icon('play')}</button></div>`).join('')}</div>` : '<div class="empty">No screen recordings</div>');
        return;
      }
      if (this.photos) {''')
j = rep(j, '''P.library.album = function (path, name) {
  this.albumName = name; $('#lb-list').innerHTML = '<div class="skel"></div>';''', '''P.library.album = function (path, name) {
  this.albumName = name; $('#lb-list').innerHTML = '<div class="skel"></div>';
  if (path.startsWith('av:')) { // v9.01: Screenshots / Screen recordings, newest first
    const vid = path === 'av:video';
    japi('/api/gallery/av?k=' + (vid ? 'video' : 'photo')).then(r => {
      const items = r.items || [];
      if (vid) { this.avVideos = items; this.photos = null; } else { this.photos = items.filter(f => isImg(f.name)); this.avVideos = null; }
      this.draw();
    }).catch(() => { $('#lb-list').innerHTML = '<div class="empty">Could not open this album</div>'; });
    return;
  }''')
save('webui/app.js', j)
subprocess.run([sys.executable, os.path.join(ROOT, 'tools/gen_webui_v2.py'), ROOT], check=True, stdout=subprocess.DEVNULL)
print('patch_v901_d_panel_av: ok')
