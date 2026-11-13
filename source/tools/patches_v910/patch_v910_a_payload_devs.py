# v9.10 (a): Payload Hub - the real developers instead of "nexgen999".
#  The catalog the hub downloads (nexgen999 ... /json/payloads.json, the same file as evoX json/payloads.json) has a
#  "source" field (the author's release page) in 115 of 122 entries; the hub read author/developer/dev (absent) and
#  then the download URL, which is nexgen999's mirror. Now: author fields, then the owner in "source", then the URL.
#  pm_dev_from_url also knows git.* forges (git.etawen.dev/earthonion), GitLab and Codeberg.
#  The "freeshop" entries (Pegasus-Dl, ps5shopappkg, PS5Library Agent, Orbit Store, PHStore, Spectrum-Library: stores
#  for downloading commercial games) are left out, as in the evoX import (tools/evox/README.md).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
h = load('src/psplay/payload_hub.hpp')
h = rep(h, '''        const std::string host = seg(s + 3);
        const std::size_t g = host.find(".github.io");
        if (g != std::string::npos && g > 0) return host.substr(0, g);
    }
    return "";''', '''        const std::string host = seg(s + 3);
        const std::size_t g = host.find(".github.io");
        if (g != std::string::npos && g > 0) return host.substr(0, g);
        // v9.10: other forges - git.<domain> (e.g. git.etawen.dev/earthonion), GitLab, Codeberg: the first path segment
        if (host.rfind("git.", 0) == 0 || host == "gitlab.com" || host == "www.gitlab.com" || host == "codeberg.org")
        {
            const std::size_t o = s + 3 + host.size() + 1;
            if (o < u.size()) return seg(o);
        }
    }
    return "";''')
h = rep(h, '''            if (p.dev.empty()) p.dev = pm_dev_from_url(p.url);''', '''            if (p.dev.empty()) p.dev = pm_dev_from_url(js(it, "source")); // v9.10: the author's release page
            if (p.dev.empty()) p.dev = pm_dev_from_url(p.url);''')
h = rep(h, '''            p.desc = js(it, "description");
            p.cat = js(it, "category");''', '''            p.desc = js(it, "description");
            p.cat = js(it, "category");
            { // v9.10: no game stores (category "freeshop", or a file under payloads/ps5_freeshop/)
                std::string lc = p.cat + " " + js(it, "local_path");
                for (char &ch : lc) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (lc.find("freeshop") != std::string::npos) continue;
            }''')
save('src/psplay/payload_hub.hpp', h)
print('patch_v910_a_payload_devs: ok')
