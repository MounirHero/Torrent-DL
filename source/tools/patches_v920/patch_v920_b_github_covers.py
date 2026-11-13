# v9.20 (b): better covers - an entry with no picture at all (the evoX catalogs have none in their data) shows the
#  GitHub picture of the project's owner: from "source"/"repo"/"repository"/"homepage", else from a github.com or
#  raw.githubusercontent.com download link. *.github.io mirrors are skipped on purpose: that is the catalog
#  maintainer's mirror (same face on every app), not the author.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
c = load('src/psplay/catalog_parse.hpp')
c = rep(c, '''inline std::string image(const cJSON *o)
{''', '''// v9.20: GitHub picture of a project's owner from one of its URLs ("" when not a github.com project URL)
inline std::string github_avatar(const std::string &u)
{
    for (const char *h : {"://github.com/", "://www.github.com/", "://raw.githubusercontent.com/"})
    {
        const std::size_t p = u.find(h);
        if (p == std::string::npos)
            continue;
        const std::size_t s = p + std::strlen(h), e = u.find('/', s);
        const std::string owner = u.substr(s, e == std::string::npos ? std::string::npos : e - s);
        if (owner.empty() || owner.find_first_of("?#.") != std::string::npos)
            return "";
        return "https://github.com/" + owner + ".png?size=256";
    }
    return "";
}
inline std::string image(const cJSON *o)
{''')
c = rep(c, '''        it.poster = image(e);''', '''        it.poster = image(e);
        if (it.poster.empty()) // v9.20: nothing in the catalog - the project owner's GitHub picture
        {
            it.poster = github_avatar(field(e, {"source", "repo", "repository", "homepage"}));
            for (std::size_t li = 0; it.poster.empty() && li < it.links.size(); ++li)
                it.poster = github_avatar(it.links[li].second);
        }''')
save('src/psplay/catalog_parse.hpp', c)
print('patch_v920_b_github_covers: ok')
