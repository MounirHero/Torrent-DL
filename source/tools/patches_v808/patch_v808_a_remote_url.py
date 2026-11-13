# v8.08 (a): il browser non si apriva per i download del servizio (manca l'URL)
# I download che passano dal servizio in background arrivano all'app tramite LIST, che NON
# mandava l'URL: pp_dl_info.url restava vuoto, quindi quando il risolutore chiedeva il browser
# l'app non aveva l'indirizzo da aprire e restava il messaggio "serve il telefono".
# Ora LIST manda anche l'URL (campo in fondo, compatibile) e il client lo legge.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
m = load('tools/ppdl/ppdl_main.c')
m = rep(m, '''            snprintf(row, sizeof(row), "%d\\t%d\\t%ld\\t%ld\\t%.0f\\t%s\\t%s\\t%s\\n", items[i].id, items[i].state,
                     items[i].have, items[i].total, (double)items[i].kbps, items[i].dest, items[i].label,
                     items[i].err);''',
        '''            /* v8.08: l'URL in fondo (serve all'app per aprire il browser sul captcha) */
            snprintf(row, sizeof(row), "%d\\t%d\\t%ld\\t%ld\\t%.0f\\t%s\\t%s\\t%s\\t%s\\n", items[i].id, items[i].state,
                     items[i].have, items[i].total, (double)items[i].kbps, items[i].dest, items[i].label,
                     items[i].err, items[i].url);''')
save('tools/ppdl/ppdl_main.c', m)
d = load('src/psplay/download.hpp')
d = rep(d, '''            if (f.size() > 7)
                std::snprintf(o.err, sizeof(o.err), "%s", f[7].c_str());
            std::snprintf(o.source, sizeof(o.source), "BG");''',
        '''            if (f.size() > 7)
                std::snprintf(o.err, sizeof(o.err), "%s", f[7].c_str());
            if (f.size() > 8) // v8.08: URL (serve all'app per aprire il browser sul captcha)
                std::snprintf(o.url, sizeof(o.url), "%s", f[8].c_str());
            std::snprintf(o.source, sizeof(o.source), "BG");''')
save('src/psplay/download.hpp', d)
print('patch_v808_a_remote_url: ok')
