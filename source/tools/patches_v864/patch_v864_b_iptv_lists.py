# v8.64 (b): IPTV - choose the active list. Options opens a panel with "All lists", every .m3u/.m3u8 found in the
# PS Play folders and on USB (full path shown, so the source folder is visible) and every saved link. The choice is
# kept in config/iptv_active.txt; the loader then reads only that list (or downloads only that link).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        if (!links.empty())
            ::mkdir((root + "/iptv").c_str(), 0755);''', '''        const std::string active = iptv_active_list(); // v8.64: only the chosen list
        if (!active.empty() && active.find("://") != std::string::npos) links = {active};
        else if (!active.empty()) links.clear();
        if (!links.empty())
            ::mkdir((root + "/iptv").c_str(), 0755);''')
s = rep(s, '''            int n = pp_iptv_load(arr, kMaxLocal);
            if (root != "/data/ps_play") // root nel sandbox: anche <root>/iptv''', '''            int n = 0;
            if (active.empty())
                n = pp_iptv_load(arr, kMaxLocal);
            else // v8.64: the chosen list only
            {
                const std::string f = active.find("://") != std::string::npos ? root + "/iptv/web_0.m3u" : active;
                n = std::max(0, pp_iptv_parse_file(f.c_str(), f.substr(f.rfind('/') + 1).c_str(), arr, kMaxLocal, 0));
                PPL_I("iptv", "active list %s: %d entries", f.c_str(), n);
            }
            if (active.empty() && root != "/data/ps_play") // root nel sandbox: anche <root>/iptv''')
impl = r'''    // ================= v8.64: IPTV - choose the active list =================
    static std::string iptv_active_list()
    {
        std::string a;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/iptv_active.txt"), "rb"))
        {
            char ln[1024] = "";
            if (std::fgets(ln, sizeof(ln), f)) { ln[std::strcspn(ln, "\r\n")] = 0; a = ln; }
            std::fclose(f);
        }
        return a;
    }
    void iptv_sources_open(app::Feedback &feedback)
    {
        std::vector<ToolItem> v;
        const std::string active = iptv_active_list();
        v.push_back({std::string(active.empty() ? "\xE2\x97\x8F " : "   ") + T("All lists", "Tutte le liste"), "*", true});
        std::set<std::string> seen;
        const std::string root = psplay::data_root();
        std::vector<std::string> dirs = {root + "/iptv", "/data/ps_play/iptv", "/data/ps_play"};
        for (int u = 0; u < 4; ++u) { dirs.push_back("/mnt/usb" + std::to_string(u)); dirs.push_back("/mnt/usb" + std::to_string(u) + "/iptv"); }
        for (const auto &d : dirs)
            if (DIR *dd = ::opendir(d.c_str()))
            {
                while (dirent *e = ::readdir(dd))
                    if (has_ext(e->d_name, {"m3u", "m3u8"}) && std::strncmp(e->d_name, "web_", 4) != 0)
                    {
                        const std::string p = d + "/" + e->d_name;
                        if (seen.insert(p).second) v.push_back({std::string(p == active ? "\xE2\x97\x8F " : "   ") + p, p, true});
                    }
                ::closedir(dd);
            }
        if (FILE *lf = std::fopen((root + "/iptv_links.txt").c_str(), "rb"))
        {
            char line[1024];
            while (std::fgets(line, sizeof(line), lf))
            {
                std::string u = line;
                while (!u.empty() && (u.back() == '\n' || u.back() == '\r' || u.back() == ' ')) u.pop_back();
                if (u.size() >= 8 && seen.insert(u).second)
                    v.push_back({std::string(u == active ? "\xE2\x97\x8F " : "   ") + T("Link: ", "Link: ") + psplay::redact_url(u), u, true});
            }
            std::fclose(lf);
        }
        if (v.size() == 1) v.push_back({T("No .m3u lists found in /data/ps_play or on USB", "Nessuna lista .m3u in /data/ps_play o su USB"), "", false});
        tool_open_ = true;
        tool_kind_ = 9;
        tool_sel_ = 0;
        tool_gen_++;
        { std::lock_guard<std::mutex> lk(tool_mx_); tool_items_ = v; }
        tool_state_.store(2);
        feedback.play(audio::Cue::modal_open, 0.85f);
    }
    bool iptv_sources_input(const InputFrame &input, app::Feedback &feedback)
    {
        if (tool_kind_ != 9) return false;
        if (input.is_pressed(Action::back)) { tool_open_ = false; feedback.play(audio::Cue::back, 0.8f); return true; }
        if (!input.is_pressed(Action::confirm)) return false;
        std::string p;
        {
            std::lock_guard<std::mutex> lk(tool_mx_);
            if (tool_sel_ >= 0 && tool_sel_ < static_cast<int>(tool_items_.size())) p = tool_items_[static_cast<std::size_t>(tool_sel_)].path;
        }
        if (p.empty()) return true;
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/iptv_active.txt"), "wb")) { std::fprintf(f, "%s\n", p == "*" ? "" : p.c_str()); std::fclose(f); }
        tool_open_ = false;
        store_note_ = p == "*" ? T("IPTV: all lists", "IPTV: tutte le liste") : std::string(T("IPTV list: ", "Lista IPTV: ")) + p;
        load_iptv();
        feedback.play(audio::Cue::open, 0.9f);
        return true;
    }
'''
s = rep(s, '    // ================= v8.64: every played video goes to Recent =================', impl + '    // ================= v8.64: every played video goes to Recent =================')
s = rep(s, '''        if (ml_input(input, feedback)) return;     // v8.59: Moonlight panels''', '''        if (iptv_sources_input(input, feedback)) return; // v8.64: IPTV lists
        if (ml_input(input, feedback)) return;     // v8.59: Moonlight panels''')
s = rep(s, '''                                       : tool_kind_ == 7 ? T("Moonlight - your PCs", "Moonlight - i tuoi PC")''', '''                                       : tool_kind_ == 9 ? T("IPTV lists - choose the active one", "Liste IPTV - scegli quella attiva")
                                       : tool_kind_ == 7 ? T("Moonlight - your PCs", "Moonlight - i tuoi PC")''')
s = rep(s, '''        case Page::iptv:
        {
            // v6.2: un canale alla volta, scroll calmato''', '''        case Page::iptv:
        {
            if (input.is_pressed(Action::menu)) { iptv_sources_open(feedback); break; } // v8.64: choose the list
            // v6.2: un canale alla volta, scroll calmato''')
s = rep(s, '''            add(B::triangle, T("Refresh guide", "Aggiorna guida"));''', '''            add(B::triangle, T("Refresh guide", "Aggiorna guida"));
            add(B::options, T("Lists", "Liste")); // v8.64''')
save('src/concepts/psplay.cpp', s)
print('patch_v864_b_iptv_lists: ok')
