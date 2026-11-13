# v8.80 (a): web panel - TV guide API on the existing EPG module.
#  GET /api/v2/epg?i=N&h=H : programmes of channel N (g_iptv[N], by tvg-id or name) from 3 h ago to H hours ahead (1..48).
#  GET /api/v2/epgnow?from=F&n=C : what is on now and next for C channels (max 800) with progress and minutes left.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
c = load('src/ppcore/pp_webui.c')
if '#include "ppcore/pp_epg.h"' not in c and '#include "pp_epg.h"' not in c:
    c = c.replace('#include "webui_v2.h"', '#include "webui_v2.h"\n#include "pp_epg.h" /* v8.80: TV guide for the web panel */', 1)
c = rep(c, '''    if (strcmp(path, "/api/v2/cmd") == 0 && is_post && body) { /* v8.79: a command for the app */''', r'''    if (strcmp(path, "/api/v2/epg") == 0) { /* v8.80: one channel's programmes */
        extern pp_iptv_channel g_iptv[];
        extern int g_iptv_count;
        char qi[16] = {0}, qh[8] = {0};
        if (query) { query_param(query, "i", qi, sizeof(qi)); query_param(query, "h", qh, sizeof(qh)); }
        const int ci = atoi(qi);
        int hh = atoi(qh);
        if (hh < 1 || hh > 48) hh = 8;
        if (!qi[0] || ci < 0 || ci >= g_iptv_count) { reply(fd, "404 Not Found", "application/json", "{\"items\":[]}"); goto cleanup; }
        static pp_epg_slot sl[96];
        const long now = (long)time(NULL);
        const int ns = pp_epg_schedule(g_iptv[ci].tvg_id, g_iptv[ci].name, now - 3 * 3600, now + (long)hh * 3600, sl, 96);
        char *json = (char *)malloc(65536);
        if (!json) { reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        char e1[400], e2[220];
        webui_jesc(g_iptv[ci].name, e1, sizeof(e1));
        int o = snprintf(json, 65536, "{\"now\":%ld,\"name\":\"%s\",\"items\":[", now, e1);
        for (int k = 0; k < ns && o < 64000; ++k) {
            webui_jesc(sl[k].title, e2, sizeof(e2));
            o += snprintf(json + o, 65536 - (size_t)o, "%s{\"s\":%ld,\"e\":%ld,\"t\":\"%s\"}", k ? "," : "", sl[k].start, sl[k].stop, e2);
        }
        snprintf(json + o, 65536 - (size_t)o, "]}");
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/epgnow") == 0) { /* v8.80: on now / next for many channels at once */
        extern pp_iptv_channel g_iptv[];
        extern int g_iptv_count;
        char qf[16] = {0}, qn[16] = {0};
        if (query) { query_param(query, "from", qf, sizeof(qf)); query_param(query, "n", qn, sizeof(qn)); }
        int from = atoi(qf), cnt = qn[0] ? atoi(qn) : 300;
        if (from < 0) from = 0;
        if (cnt < 1 || cnt > 800) cnt = 300;
        char *json = (char *)malloc(1 << 18);
        if (!json) { reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        int o = snprintf(json, 1 << 18, "[");
        int first = 1;
        for (int k = from; k < g_iptv_count && k < from + cnt && o < (1 << 18) - 1024; ++k) {
            char nowt[96] = {0}, nxt[96] = {0}, e1[220], e2[220];
            int pct = -1, left = -1;
            if (!pp_epg_now_next(g_iptv[k].tvg_id, g_iptv[k].name, nowt, sizeof(nowt), nxt, sizeof(nxt), &pct, &left)) continue;
            webui_jesc(nowt, e1, sizeof(e1));
            webui_jesc(nxt, e2, sizeof(e2));
            o += snprintf(json + o, (1 << 18) - (size_t)o, "%s{\"i\":%d,\"now\":\"%s\",\"next\":\"%s\",\"p\":%d,\"m\":%d}", first ? "" : ",", k, e1, e2, pct, left);
            first = 0;
        }
        snprintf(json + o, (1 << 18) - (size_t)o, "]");
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/cmd") == 0 && is_post && body) { /* v8.79: a command for the app */''')
save('src/ppcore/pp_webui.c', c)
print('patch_v880_a_epg_api: ok')
