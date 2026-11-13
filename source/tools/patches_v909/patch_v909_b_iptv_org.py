# v9.09 (b): IPTV - the iptv-org catalog (github.com/iptv-org/iptv: links to publicly available streams, no video files).
#  Built-in entries in the IPTV list chooser, the same mechanism as the user's links (choosing one makes it the active
#  list: guide, favourites, recording all work): countries, languages, categories and the whole index. URL formats
#  checked in the project's PLAYLISTS.md (countries/<cc>.m3u, languages/<iso639-3>.m3u, categories/<name>.m3u).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''                    v.push_back({std::string(u == active ? "\\xE2\\x97\\x8F " : "   ") + T("Link: ", "Link: ") + psplay::redact_url(u), u, true});
            }
            std::fclose(lf);
        }
''', '''                    v.push_back({std::string(u == active ? "\\xE2\\x97\\x8F " : "   ") + T("Link: ", "Link: ") + psplay::redact_url(u), u, true});
            }
            std::fclose(lf);
        }
        { // v9.09: iptv-org - public channels by country, language and category (github.com/iptv-org/iptv)
            static const struct { const char *label; const char *path; } kOrg[] = {
                {"Italy", "countries/it.m3u"}, {"Italian language", "languages/ita.m3u"}, {"News", "categories/news.m3u"},
                {"Sports", "categories/sports.m3u"}, {"Movies", "categories/movies.m3u"}, {"Series", "categories/series.m3u"},
                {"Kids", "categories/kids.m3u"}, {"Music", "categories/music.m3u"}, {"Documentary", "categories/documentary.m3u"},
                {"International", "countries/int.m3u"}, {"English language", "languages/eng.m3u"}, {"United Kingdom", "countries/uk.m3u"},
                {"United States", "countries/us.m3u"}, {"Spain", "countries/es.m3u"}, {"France", "countries/fr.m3u"},
                {"Germany", "countries/de.m3u"}, {"All channels (very large)", "index.m3u"}};
            for (const auto &o : kOrg)
            {
                const std::string u = std::string("https://iptv-org.github.io/iptv/") + o.path;
                if (seen.insert(u).second)
                    v.push_back({std::string(u == active ? "\\xE2\\x97\\x8F " : "   ") + "iptv-org: " + o.label, u, true});
            }
        }
''')
save('src/concepts/psplay.cpp', s)
print('patch_v909_b_iptv_org: ok')
