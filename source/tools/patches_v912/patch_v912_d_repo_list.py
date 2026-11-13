# v9.12 (d): Shop - "Homebrew Repository": nexgen999's PS5-Repository-List database (repos-database.json, exported
#  automatically from GitHub), loaded online with the Shop's 12 h cache. The catalog parser recognises the format
#  (root with "repos" + "categories"): one Shop item per PS5 file of each repo's latest release (.elf .bin .pkg .zip
#  .plugin), poster = owner avatar, details = owner, release tag, category, size. Category ps5_freeshop is left out.
#  ZIPs from it go to /data/homebrew (homebrew launcher packages, e.g. CheatRunner.zip), the rest to the downloads.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
URL = 'https://raw.githubusercontent.com/nexgen999/PS5-Repository-List/refs/heads/main/json/repos-database.json'
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

c = load('src/psplay/catalog_parse.hpp')
c = rep(c, '''inline std::vector<Item> parse(const std::string &body, int *total_seen = nullptr)
{''', '''// v9.12: nexgen999 PS5-Repository-List (repos-database.json): one item per PS5 file of each repo's latest release
inline bool parse_repo_db(const cJSON *root, std::vector<Item> &out, int *total_seen)
{
    const cJSON *repos = cJSON_GetObjectItemCaseSensitive(root, "repos");
    const cJSON *cats = cJSON_GetObjectItemCaseSensitive(root, "categories");
    if (!cJSON_IsArray(repos) || !cJSON_IsArray(cats))
        return false;
    std::vector<std::pair<std::string, std::string>> cat_names; // id, readable name
    for (const cJSON *k = cats->child; k; k = k->next)
    {
        std::string n = field(k, {"name"});
        if (lower(n).rfind("ps5_", 0) == 0)
            n = n.substr(4);
        for (char &ch : n)
            if (ch == '_' || ch == '-')
                ch = ' ';
        cat_names.emplace_back(field(k, {"id"}), n);
    }
    int seen_n = 0;
    for (const cJSON *r = repos->child; r; r = r->next)
    {
        if (!cJSON_IsObject(r))
            continue;
        ++seen_n;
        const std::string cat_id = field(r, {"categoryId"});
        if (lower(cat_id).find("freeshop") != std::string::npos)
            continue; // game stores: never listed
        const cJSON *rel = cJSON_GetObjectItemCaseSensitive(r, "latestRelease");
        const cJSON *assets = cJSON_IsObject(rel) ? cJSON_GetObjectItemCaseSensitive(rel, "assets") : nullptr;
        if (!cJSON_IsArray(assets))
            continue;
        std::string cat;
        for (const auto &cn : cat_names)
            if (cn.first == cat_id)
                cat = cn.second;
        std::vector<const cJSON *> files;
        for (const cJSON *a = assets->child; a; a = a->next)
        {
            const std::string nm = lower(field(a, {"name"}));
            const std::size_t dot = nm.rfind('.');
            const std::string ext = dot == std::string::npos ? "" : nm.substr(dot + 1);
            if ((ext == "elf" || ext == "bin" || ext == "pkg" || ext == "zip" || ext == "plugin") &&
                !field(a, {"downloadUrl"}).empty())
                files.push_back(a);
        }
        const std::string repo = field(r, {"name"});
        for (const cJSON *a : files)
        {
            Item it;
            const std::string fname = field(a, {"name"});
            it.name = files.size() == 1 ? repo : repo + " (" + fname + ")";
            it.poster = field(r, {"ownerAvatar"});
            it.links.emplace_back(fname, field(a, {"downloadUrl"}));
            std::string meta;
            auto add = [&](const std::string &v) {
                if (!v.empty())
                    meta += (meta.empty() ? "" : "  \\xC2\\xB7  ") + v;
            };
            add(field(r, {"owner"}));
            add(field(rel, {"tagName"}));
            add(cat);
            add(human_size(number(a, {"size"})));
            const std::string d = field(r, {"description"});
            it.desc = d.empty() ? meta : meta + "\\n" + d;
            out.push_back(std::move(it));
        }
    }
    if (total_seen)
        *total_seen = seen_n;
    return true;
}

inline std::vector<Item> parse(const std::string &body, int *total_seen = nullptr)
{''')
c = rep(c, '''    cJSON *root = cJSON_Parse(body.c_str());
    if (!root)
        return out;
    const cJSON *items = find_items(root);''', '''    cJSON *root = cJSON_Parse(body.c_str());
    if (!root)
        return out;
    if (parse_repo_db(root, out, total_seen)) // v9.12
    {
        cJSON_Delete(root);
        return out;
    }
    const cJSON *items = find_items(root);''')
save('src/psplay/catalog_parse.hpp', c)

p = load('src/concepts/psplay.cpp')
p = rep(p, '''                c.name = "evoX PKG";
                c.url = std::string("file://") + ep;
                catalogs_.push_back(std::move(c));
            }''', '''                c.name = "evoX PKG";
                c.url = std::string("file://") + ep;
                catalogs_.push_back(std::move(c));
            }
            ShopCatalog rc; // v9.12: PS5-Repository-List - latest releases, refreshed online (12 h cache)
            rc.section = "Homebrew";
            rc.name = "Repository";
            rc.url = "''' + URL + '''";
            catalogs_.push_back(std::move(rc));''')
p = rep(p, '''    std::string shop_dl_dir() const
    {
        if (!shop_is_evox())
            return psplay::Downloader::kDir();''', '''    bool shop_is_repo() const { return shop_cur_url_.find("/PS5-Repository-List/") != std::string::npos; } // v9.12
    std::string shop_dl_dir(const std::string &url = std::string()) const
    {
        const bool zip = url.size() > 4 && psplay::catalog::lower(url.substr(url.size() - 4)) == ".zip";
        if (!shop_is_evox() && !(shop_is_repo() && zip))
            return psplay::Downloader::kDir();''')
p = rep(p, '''start_download(item.name, pick, shop_dl_dir());''', '''start_download(item.name, pick, shop_dl_dir(pick));''')
p = rep(p, '''mirror_probe_start(item.name, shop_dl_dir(), urls);''', '''mirror_probe_start(item.name, shop_dl_dir(urls.front()), urls);''')
p = rep(p, '''start_download(item.name, url, shop_dl_dir()); // v7.80, v9.11''', '''start_download(item.name, url, shop_dl_dir(url)); // v7.80, v9.11''')
p = rep(p, '''                    if (shop_is_evox() && sr >= 0 && sr != 1 && sr != 2) // v9.11''',
           '''                    if (shop_dl_dir(url) == "/data/homebrew" && sr >= 0 && sr != 1 && sr != 2) // v9.11, v9.12''')
save('src/concepts/psplay.cpp', p)
print('patch_v912_d_repo_list: ok')
