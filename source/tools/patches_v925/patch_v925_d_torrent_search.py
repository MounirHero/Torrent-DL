# v9.25 (d): torrent search "always mostly films" (user). pp_torrent_search appended results in this order:
#  torrents-csv (general), YTS (films only), EZTV (TV only), The Pirate Bay (general), Nyaa (anime) - with a total cap,
#  so films and series filled the list and the general results came last or were cut. Now the two general indexes go
#  first (torrents-csv, TPB), then TV, films and anime; finally every result is sorted by seeders (best-alive first).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
c = load('src/ppcore/pp_torrent_search.c')
a = c.index('    for (i = 0; g_bases[i] && n < max_out; i++) {')            # YTS block
b = c.index('    for (i = 0; g_tpb_bases[i] && n < max_out; i++) {')         # TPB block
e = c.index('    for (i = 0; g_nyaa_bases[i] && n < max_out; i++) {')        # Nyaa block
yts_eztv = c[a:b]
tpb = c[b:e]
c = c[:a] + '    /* v9.25: general indexes first (TPB right after torrents-csv), then TV, films, anime */\n' + tpb + yts_eztv + c[e:]
c = rep(c, '''    free(buf);
    /* v101.99: logcat torrent''', '''    free(buf);
    /* v9.25: best-alive first, whatever the kind (stable insertion sort on seeders) */
    for (i = 1; i < n; i++) {
        pp_ts_result key = out[i]; int j = i - 1;
        while (j >= 0 && out[j].seeds < key.seeds) { out[j + 1] = out[j]; j--; }
        out[j + 1] = key;
    }
    /* v101.99: logcat torrent''')
save('src/ppcore/pp_torrent_search.c', c)
print('patch_v925_d_torrent_search: ok')
