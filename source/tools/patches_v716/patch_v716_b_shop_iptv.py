# v7.16: shop vuoto e blocco all'apertura dell'IPTV (dai log della console v7.15)
#  1. SHOP VUOTO ("shop: cataloghi: 0" a ogni avvio): i cataloghi integrati si copiavano
#     elencando /app0/assets/catalogs con readdir, ma sulla console l'elenco delle cartelle
#     in /app0 non restituisce nulla (lo dice gia' tools/build.sh per l'audio). La build
#     ora scrive assets/catalogs/index.txt e l'app lo usa quando l'elenco e' vuoto.
#  2. BLOCCO IPTV: al caricamento il thread dell'interfaccia scaricava IN SEQUENZA i loghi
#     dei primi 40 canali (prefetch_cover = http_get sincrono, fino a 8 s ciascuno; crash.log:
#     due crash su "main" con GET https://i.imgur.com/...). Ora li accoda la CoverCache
#     (2 thread, stessa cache su disco letta da load_cover).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def rep_file(rel, pairs):
    p = os.path.join(ROOT, rel)
    s = io.open(p, encoding='utf-8').read()
    for old, new in pairs:
        assert s.count(old) == 1, (rel, old[:70], s.count(old))
        s = s.replace(old, new)
    io.open(p, 'w', encoding='utf-8').write(s)

rep_file('tools/build.sh', [
('''    (cd "$dir" && find . -maxdepth 1 -type f ! -name index.txt -printf '%f\\n' | LC_ALL=C sort > index.txt)
done
''', '''    (cd "$dir" && find . -maxdepth 1 -type f ! -name index.txt -printf '%f\\n' | LC_ALL=C sort > index.txt)
done
# v7.16: stesso indice per i cataloghi dello shop (letti da load_shop_catalogs)
if [[ -d $app/assets/catalogs ]]; then
    (cd "$app/assets/catalogs" && find . -maxdepth 1 -type f -name '*.json' -printf '%f\\n' | LC_ALL=C sort > index.txt)
fi
'''),
])

rep_file('src/concepts/psplay.cpp', [
('''            while (dirent *de = ::readdir(ad))
            {
                const std::string fn = de->d_name;
                if (!has_ext(fn, {"json"}))''',
 '''            // v7.16: sulla console readdir su /app0 non elenca nulla -> index.txt della build
            std::vector<std::string> names;
            while (dirent *de = ::readdir(ad))
                names.push_back(de->d_name);
            if (names.empty())
                if (FILE *ix = std::fopen("/app0/assets/catalogs/index.txt", "rb"))
                {
                    char ln[256];
                    while (std::fgets(ln, sizeof(ln), ix))
                    {
                        std::string n = ln;
                        while (!n.empty() && (n.back() == '\\n' || n.back() == '\\r'))
                            n.pop_back();
                        if (!n.empty())
                            names.push_back(n);
                    }
                    std::fclose(ix);
                }
            PPL_I("shop", "cataloghi integrati: %zu", names.size());
            for (const std::string &fn : names)
            {
                if (!has_ext(fn, {"json"}))'''),
('''            for (std::size_t i = 0; i < channels_.size() && i < 40; ++i)
                if (!channels_[i].logo.empty())
                    psplay::prefetch_cover(channels_[i].logo);''',
 '''            // v7.16: loghi in coda alla CoverCache (prima http_get sincrono sul thread UI)
            for (std::size_t i = 0; i < channels_.size() && i < 40; ++i)
                if (!channels_[i].logo.empty())
                    psplay::CoverCache::get().texture(channels_[i].logo);'''),
])
print('patch_v716_b_shop_iptv: ok')
