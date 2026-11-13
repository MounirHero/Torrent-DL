# v8.13 (a): download engine - download hours, speed limit, AllDebrid and Premiumize
# The engine is shared by the app and the background service, so everything here also works
# with the app closed.
#  - /data/ps_play/config/dl_schedule.txt = "start end kbps" (hours 0-23; start == end means
#    always; kbps 0 = no limit). Re-read every 30 s. Outside the hours no new download starts and
#    a running one pauses ("waiting for download hours"); it resumes on its own when the hours
#    open again, from where it stopped (Range).
#  - The speed limit uses the cap that already existed in the engine but that nothing set.
#  - AllDebrid (alldebrid.key) and Premiumize (premiumize.key) unlock host links like
#    Real-Debrid does, after it: the first service with a key that works wins.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
e = load('src/ppcore/pp_dl_engine.c')
# slot flag
e = rep(e, '''    int   resolve_page;    /* 1 = risolvere pagina hosting -> link diretto */
} pp_dl_slot;''', '''    int   resolve_page;    /* 1 = risolvere pagina hosting -> link diretto */
    volatile int sched_paused; /* v8.13: paused by the download hours, resumes on its own */
} pp_dl_slot;''')
# schedule state + reader
e = rep(e, 'void pp_dl_set_speed_cap(int kbps) { g_dl_speed_cap_kbps = kbps > 0 ? kbps : 0; }',
        '''void pp_dl_set_speed_cap(int kbps) { g_dl_speed_cap_kbps = kbps > 0 ? kbps : 0; }

/* ---- v8.13: download hours + speed limit from /data/ps_play/config/dl_schedule.txt ---- */
static volatile int g_sched_open = 1;
static time_t g_sched_read = 0;
static void dl_sched_tick(void)
{
    const time_t now = time(NULL);
    if (now - g_sched_read < 30 && g_sched_read) return;
    g_sched_read = now;
    int a = 0, b = 0, kbps = 0;
    FILE *f = fopen(PP_DIR_CONFIG "/dl_schedule.txt", "r");
    if (f) { if (fscanf(f, "%d %d %d", &a, &b, &kbps) < 2) { a = b = 0; } fclose(f); }
    g_dl_speed_cap_kbps = kbps > 0 ? kbps : 0;
    if (a == b) { g_sched_open = 1; return; }
    struct tm tmv; localtime_r(&now, &tmv);
    const int h = tmv.tm_hour;
    g_sched_open = a < b ? (h >= a && h < b) : (h >= a || h < b);
}''')
# worker: no new start outside the hours; reopen scheduled pauses inside
e = rep(e, '''    while (g_thread_run) {
        pp_dl_slot *job = NULL;
        pthread_mutex_lock(&g_lock);
        { int act = 0;''', '''    while (g_thread_run) {
        pp_dl_slot *job = NULL;
        dl_sched_tick(); /* v8.13 */
        pthread_mutex_lock(&g_lock);
        if (g_sched_open) /* v8.13: the hours opened again: resume what they paused */
            for (int i = 0; i < PP_DL_MAX_ITEMS; i++)
                if (g_slots[i].used && g_slots[i].sched_paused && g_slots[i].state == PP_DL_PAUSED)
                { g_slots[i].sched_paused = 0; g_slots[i].state = PP_DL_QUEUED; g_slots[i].err[0] = 0; }
        if (!g_sched_open) { pthread_mutex_unlock(&g_lock); usleep(500 * 1000); continue; }
        { int act = 0;''')
# transfer loop: pause when the hours close
e = rep(e, '''        if (s->pause_req)  { result = 1; break; }''', '''        if (s->pause_req)  { result = 1; break; }
        if (!g_sched_open) { /* v8.13: outside the download hours */
            s->sched_paused = 1;
            snprintf(s->err, sizeof(s->err), "waiting for download hours");
            result = 1; break;
        }''')
# AllDebrid / Premiumize after Real-Debrid
e = rep(e, '''/* AkiraBox: pagina -> href download-button -> redirect finale. */''', '''/* ---- v8.13: AllDebrid and Premiumize (keys in /data/ps_play/config) ---- */
static int dl_key_file(const char *name, char *out, size_t osz) {
    char path[256];
    snprintf(path, sizeof(path), PP_DIR_CONFIG "/%s", name);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(out, (int)osz, f)) { fclose(f); return -1; }
    fclose(f);
    out[strcspn(out, "\\r\\n")] = 0;
    while (out[0] == ' ') memmove(out, out + 1, strlen(out));
    return out[0] ? 0 : -1;
}
/* GET /v4/link/unlock -> {"status":"success","data":{"link":"https://..."}} */
static int dl_resolve_alldebrid(const char *link, char *out, size_t osz) {
    char key[160];
    if (dl_key_file("alldebrid.key", key, sizeof(key)) != 0) return -1;
    char enc[1100], url[1500];
    dl_url_encode(link, enc, sizeof(enc));
    snprintf(url, sizeof(url), "https://api.alldebrid.com/v4/link/unlock?agent=psplay&apikey=%s&link=%s", key, enc);
    char *js = NULL;
    long jl = dl_fetch_page(url, "application/json,*/*", NULL, &js);
    if (jl <= 0 || !js) { free(js); return -1; }
    int rc = strstr(js, "\\"success\\"") ? dl_json_pick_url(js, "link", out, osz) : -1;
    free(js);
    return rc;
}
/* POST /api/transfer/directdl -> {"status":"success","content":[{"link":"https://..."}]} */
static int dl_resolve_premiumize(const char *link, char *out, size_t osz) {
    char key[160];
    if (dl_key_file("premiumize.key", key, sizeof(key)) != 0) return -1;
    char enc[1100], body[1400];
    dl_url_encode(link, enc, sizeof(enc));
    snprintf(body, sizeof(body), "apikey=%s&src=%s", key, enc);
    char *js = NULL;
    if (dl_post_read("https://www.premiumize.me/api/transfer/directdl", body, NULL, &js) != 0 || !js)
        return -1;
    int rc = strstr(js, "\\"success\\"") ? dl_json_pick_url(js, "link", out, osz) : -1;
    free(js);
    return rc;
}

/* AkiraBox: pagina -> href download-button -> redirect finale. */''')
e = rep(e, '''            pp_dl_elog("RESOLVE realdebrid failed url=%s", page_url);
        }
    }''', '''            pp_dl_elog("RESOLVE realdebrid failed url=%s", page_url);
        }
    }
    /* v8.13: AllDebrid and Premiumize, same role as Real-Debrid */
    if (dl_resolve_alldebrid(page_url, out, osz) == 0) {
        pp_dl_elog("RESOLVE engine=alldebrid url=%s", page_url);
        return 0;
    }
    if (dl_resolve_premiumize(page_url, out, osz) == 0) {
        pp_dl_elog("RESOLVE engine=premiumize url=%s", page_url);
        return 0;
    }''')
save('src/ppcore/pp_dl_engine.c', e)
print('patch_v813_a_engine: ok')
