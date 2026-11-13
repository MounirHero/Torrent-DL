# v8.69 (c): IPTV - several TV guides (EPG). The lists panel (Options on the IPTV page) also lists TV guides: the
# addresses in config/epg_urls.txt (one per line), the active one, and the guides the M3U lists declare themselves
# (url-tvg / x-tvg-url in their #EXTM3U line). Cross on a guide makes it active (pp_epg_set_url) and reloads it.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        if (v.size() == 1) v.push_back({T("No .m3u lists found in /data/ps_play or on USB", "Nessuna lista .m3u in /data/ps_play o su USB"), "", false});''', '''        if (v.size() == 1) v.push_back({T("No .m3u lists found in /data/ps_play or on USB", "Nessuna lista .m3u in /data/ps_play o su USB"), "", false});
        { // v8.69: TV guides - config/epg_urls.txt, the active one, and those the lists declare (url-tvg / x-tvg-url)
            std::vector<std::string> epg;
            auto add_epg = [&](std::string u) {
                while (!u.empty() && (u.back() == ' ' || u.back() == '\\r' || u.back() == '\\n')) u.pop_back();
                if (u.rfind("http", 0) == 0 && std::find(epg.begin(), epg.end(), u) == epg.end()) epg.push_back(u);
            };
            if (pp_epg_get_url()[0]) add_epg(pp_epg_get_url());
            if (FILE *ef = std::fopen(psplay::dp("/data/ps_play/config/epg_urls.txt"), "rb"))
            {
                char ln[1024];
                while (std::fgets(ln, sizeof(ln), ef)) add_epg(ln);
                std::fclose(ef);
            }
            for (const auto &it : v)
                if (!it.path.empty() && it.path != "*" && it.path.find("://") == std::string::npos)
                {
                    const std::string head = read_head(it.path, 4096);
                    const std::string first = head.substr(0, head.find('\\n'));
                    for (const char *attr : {"url-tvg=\\"", "x-tvg-url=\\""})
                    {
                        const std::size_t k = first.find(attr);
                        if (k == std::string::npos) continue;
                        const std::size_t s0 = k + std::strlen(attr), s1 = first.find('"', s0);
                        if (s1 != std::string::npos)
                        {
                            const std::string list = first.substr(s0, s1 - s0); // may hold several, comma separated
                            std::size_t a = 0;
                            while (a <= list.size()) { const std::size_t c = list.find(',', a); add_epg(list.substr(a, c == std::string::npos ? std::string::npos : c - a)); if (c == std::string::npos) break; a = c + 1; }
                        }
                    }
                }
            v.push_back({T("TV guides (EPG)", "Guide TV (EPG)"), "", false});
            if (epg.empty())
                v.push_back({T("   none: put XMLTV addresses in /data/ps_play/config/epg_urls.txt", "   nessuna: metti gli indirizzi XMLTV in /data/ps_play/config/epg_urls.txt"), "", false});
            const std::string cur = pp_epg_get_url();
            for (const auto &u : epg)
                v.push_back({std::string(u == cur ? "\\xE2\\x97\\x8F " : "   ") + T("Guide: ", "Guida: ") + psplay::redact_url(u), "epg:" + u, true});
        }''')
s = rep(s, '''        if (p.empty()) return true;
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/iptv_active.txt"), "wb"))''', '''        if (p.empty()) return true;
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (p.rfind("epg:", 0) == 0) // v8.69: make this TV guide the active one
        {
            const std::string u = p.substr(4);
            pp_epg_set_url(u.c_str());
            bool known = false;
            if (FILE *ef = std::fopen(psplay::dp("/data/ps_play/config/epg_urls.txt"), "rb"))
            {
                char ln[1024];
                while (std::fgets(ln, sizeof(ln), ef)) { ln[std::strcspn(ln, "\\r\\n")] = 0; if (u == ln) known = true; }
                std::fclose(ef);
            }
            if (!known) if (FILE *ef = std::fopen(psplay::dp("/data/ps_play/config/epg_urls.txt"), "ab")) { std::fprintf(ef, "%s\\n", u.c_str()); std::fclose(ef); }
            tool_open_ = false;
            store_note_ = std::string(T("TV guide: ", "Guida TV: ")) + psplay::redact_url(u);
            load_epg(feedback);
            return true;
        }
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/iptv_active.txt"), "wb"))''')
s = rep(s, '''                                       : tool_kind_ == 9 ? T("IPTV lists - choose the active one", "Liste IPTV - scegli quella attiva")''',
        '''                                       : tool_kind_ == 9 ? T("IPTV lists and TV guides", "Liste IPTV e guide TV")''')
save('src/concepts/psplay.cpp', s)
print('patch_v869_c_epg: ok')
