# v7.99 (c): gallery e wallpaper picker non mostrano piu' icone/asset/cache
# La scansione di /data/ps_play includeva cache, thumbs, covers, assets, icons: comparivano
# miniature e icone interne dell'app tra le foto. Ora quelle sottocartelle sono saltate.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            if (S_ISDIR(st.st_mode))
            {
                if (depth > 0)
                    scan_media_into(full.c_str(), exts, out, depth - 1);
            }''',
        '''            if (S_ISDIR(st.st_mode))
            {
                // v7.99: salta le cartelle interne dell'app (cache, miniature, copertine, asset)
                static const char *const kSkip[] = {"cache", "thumbs", "covers", "assets",
                                                    "icons", "logs", "config", "ppdl", "download", "downloads"};
                bool skip = false;
                for (const char *sdir : kSkip)
                    if (std::strcmp(de->d_name, sdir) == 0) { skip = true; break; }
                if (!skip && depth > 0)
                    scan_media_into(full.c_str(), exts, out, depth - 1);
            }''')
save('src/concepts/psplay.cpp', s)
print('patch_v799_c_gallery_filter: ok')
