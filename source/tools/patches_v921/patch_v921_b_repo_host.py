# v9.21 (b): nexgen999 is not shown as the AUTHOR of things he only hosts (user): the Payload Hub mirror and the PKG
#  repository. Where he only hosts, the row says "repo nexgen999" (credit as repository owner) and shows no picture;
#  where "source" says the project is his (e.g. Evox-sender) he stays the author. Same rule in the Shop catalog reader:
#  no owner picture from a host-only repository, "repo nexgen999" added to the details line.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
h = load('src/psplay/payload_hub.hpp')
h = rep(h, '''    std::string avatar; // v9.13: GitHub picture of the source owner, or empty''', '''    std::string avatar; // v9.13: GitHub picture of the source owner, or empty
    std::string repo;   // v9.21: who hosts the file when that is not the author (credited as "repo")''')
h = rep(h, '''inline std::string pm_dev_from_url(const std::string &u)''', '''// v9.21: accounts that host other people's files (mirrors / repacks): credited as repository, never as author
inline bool pm_is_repo_host(const std::string &owner)
{
    std::string o = owner;
    for (char &c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o == "nexgen999";
}
// v9.21: URLs inside nexgen999's HOSTING repositories (mirror site, evoX-CoreOS, the PKG repo): other people's files
inline bool pm_is_host_url(const std::string &url)
{
    std::string u = url;
    for (char &c : u) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char *h : {"nexgen999.github.io", "github.com/nexgen999/evox-coreos", "githubusercontent.com/nexgen999/evox-coreos",
                          "github.com/nexgen999/evox_ps5pkg_private"})
        if (u.find(h) != std::string::npos)
            return true;
    return false;
}
inline std::string pm_dev_from_url(const std::string &u)''')
h = rep(h, '''            if (p.dev.empty()) p.dev = pm_dev_from_url(js(it, "source")); // v9.10: the author's release page
            if (p.dev.empty()) p.dev = pm_dev_from_url(p.url);''', '''            { // v9.10 the author's release page, then the download URL; v9.21 never a hosting repository
                const std::string src = js(it, "source");
                if (p.dev.empty() && !pm_is_host_url(src)) p.dev = pm_dev_from_url(src);
                if (p.dev.empty() && !pm_is_host_url(p.url)) p.dev = pm_dev_from_url(p.url);
                if (pm_is_host_url(src) || pm_is_host_url(p.url)) p.repo = "nexgen999";
                if (p.repo == p.dev) p.repo.clear();
            }''')
h = rep(h, '''                if (!own.empty() && (u.find("github.com/") != std::string::npos''', '''                if (!own.empty() && !pm_is_host_url(u) && // v9.21: no host picture
                    (u.find("github.com/") != std::string::npos''')
save('src/psplay/payload_hub.hpp', h)
p = load('src/concepts/psplay.cpp')
p = rep(p, '''it.subtitle = items[i].desc.substr(0, 140); // v9.13: the developer is under the picture''',
           '''it.subtitle = (items[i].repo.empty() ? std::string() : "repo " + items[i].repo + "  \\xC2\\xB7  ") +
                              items[i].desc.substr(0, 140); // v9.13: the developer is under the picture; v9.21: repo credit''')
save('src/concepts/psplay.cpp', p)
c = load('src/psplay/catalog_parse.hpp')
c = rep(c, '''        const std::string owner = u.substr(s, e == std::string::npos ? std::string::npos : e - s);
        if (owner.empty() || owner.find_first_of("?#.") != std::string::npos)
            return "";''', '''        const std::string owner = u.substr(s, e == std::string::npos ? std::string::npos : e - s);
        if (owner.empty() || owner.find_first_of("?#.") != std::string::npos || lower(owner) == "nexgen999") // v9.21: host only
            return "";''')
c = rep(c, '''        it.desc = meta.empty() ? d : (d.empty() ? meta : meta + "\\n" + d);''', '''        for (const auto &lk : it.links) // v9.21: files hosted in nexgen999's repository - credited as repo, not author
            if (lower(lk.second).find("github.com/nexgen999/") != std::string::npos)
            {
                add("repo nexgen999");
                break;
            }
        it.desc = meta.empty() ? d : (d.empty() ? meta : meta + "\\n" + d);''')
save('src/psplay/catalog_parse.hpp', c)
print('patch_v921_b_repo_host: ok')
