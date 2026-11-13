# v8.69 (a): Games - cheats installed the way etaHEN looks for them, and a trophy probe.
#  Cheats (the v8.59 log showed CUSA08519_01.29_34c44a55.mc4 copied "ok" but etaHEN did not use it):
#   - saved as <TITLEID>_<VERSION>.<json|shn|mc4> in /data/etaHEN/cheats/<format>/ (the collection's name had a source
#     hash suffix; stock etaHEN matches <TITLE_ID>_<VERSION>); an older copy with the long name is removed;
#   - the list puts files for the installed game version first, and JSON before SHN before MC4 (JSON is etaHEN's tested
#     path; MC4 is encrypted and the least tested); every row says whether it matches the installed version
#     (APP_VER from param.sfo for PS4 games, contentVersion from param.json for PS5 games, in /user/app or /user/appmeta);
#   - after installing, a reminder: in etaHEN use "Cache and reload Cheats list" (new files are not seen before that);
#     a version mismatch is stated (etaHEN will not load it).
#  Trophies: when a game shows none, the folders where trophy data can live are logged (tag trophyprobe, names and sizes,
#  3 levels): /user/home/<user>/trophy*, /user/trophy, /user/trophy2, /user/appmeta/<id>, /user/app/<id>/sce_sys - to
#  read them correctly from the next console log instead of guessing.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        return "/data/etaHEN/cheats/" + c.format + "/" + c.entry;''', '''        return "/data/etaHEN/cheats/" + c.format + "/" + detail_tid_ + "_" + c.version + "." + c.format; // v8.69: the name etaHEN matches''')
s = rep(s, '''        gd_cheats_ = gt::cheat_files(gd_cheat_db(), detail_tid_);
        detail_cheats_.clear();
        for (const auto &c : gd_cheats_)
            detail_cheats_.push_back("v" + c.version + "  " + c.format);''', '''        gd_cheats_ = gt::cheat_files(gd_cheat_db(), detail_tid_);
        gd_ver_ = gd_installed_ver(detail_tid_); // v8.69: installed version first, JSON before SHN before MC4
        auto rank = [this](const gt::CheatFile &c) {
            const int fmt = c.format == "json" ? 0 : c.format == "shn" ? 1 : 2;
            return (c.version == gd_ver_ ? 0 : 10) + fmt;
        };
        std::stable_sort(gd_cheats_.begin(), gd_cheats_.end(), [&](const gt::CheatFile &a, const gt::CheatFile &b) { return rank(a) < rank(b); });
        detail_cheats_.clear();
        for (const auto &c : gd_cheats_)
            detail_cheats_.push_back("v" + c.version + "  " + c.format +
                                     (gd_ver_.empty() ? std::string() : c.version == gd_ver_ ? std::string(T("  \\xE2\\x9C\\x93 your version", "  \\xE2\\x9C\\x93 la tua versione"))
                                                                                             : std::string(T("  (your game is v", "  (il tuo gioco e' v")) + gd_ver_ + ")"));
        if (gd_trophies_.empty()) trophy_probe(detail_tid_); // v8.69''')
s = rep(s, '''            const bool ok = psplay::gt::cheat_extract(gd_cheat_db(), c.entry, gd_cheat_dest(c));''', '''            const bool ok = psplay::gt::cheat_extract(gd_cheat_db(), c.entry, gd_cheat_dest(c));
            if (ok && c.entry != gd_cheat_dest(c).substr(gd_cheat_dest(c).rfind('/') + 1)) // v8.69: drop the old long-named copy
                ::unlink(("/data/etaHEN/cheats/" + c.format + "/" + c.entry).c_str());''')
s = rep(s, '''            else
                store_note_ = T("Cheats installed for etaHEN: enable them in game from the etaHEN menu",
                                "Cheat installati per etaHEN: attivali in gioco dal menu di etaHEN");''', '''            else
                store_note_ = T("Cheats installed for etaHEN: enable them in game from the etaHEN menu",
                                "Cheat installati per etaHEN: attivali in gioco dal menu di etaHEN");
            if (ok) // v8.69: etaHEN only sees new files after reloading its list; a wrong version is never loaded
            {
                store_note_ += T("  \\xC2\\xB7  in etaHEN choose \\"Cache and reload Cheats list\\"", "  \\xC2\\xB7  in etaHEN scegli \\"Cache and reload Cheats list\\"");
                if (!gd_ver_.empty() && c.version != gd_ver_)
                    store_note_ = std::string(T("Installed, but this file is for v", "Installato, ma questo file e' per la v")) + c.version +
                                  T(" and your game is v", " e il tuo gioco e' v") + gd_ver_ + T(": etaHEN will not load it", ": etaHEN non lo carichera'");
            }''')
impl = r'''    // ================= v8.69: installed game version and trophy probe =================
    std::string gd_ver_;
    std::string gd_installed_ver(const std::string &tid) const
    {
        for (const std::string &p : {"/user/app/" + tid + "/sce_sys/param.sfo", "/user/appmeta/" + tid + "/param.sfo"})
            if (::access(p.c_str(), R_OK) == 0)
            {
                const std::string v = sfo_value(read_head(p, 64 * 1024), "APP_VER");
                if (!v.empty()) return v;
            }
        for (const std::string &p : {"/user/app/" + tid + "/sce_sys/param.json", "/user/appmeta/" + tid + "/param.json"})
            if (::access(p.c_str(), R_OK) == 0)
            {
                const std::string j = read_head(p, 256 * 1024);
                const std::size_t k = j.find("\"contentVersion\"");
                if (k == std::string::npos) continue;
                const std::size_t q1 = j.find('"', j.find(':', k) + 1), q2 = q1 == std::string::npos ? q1 : j.find('"', q1 + 1);
                if (q2 != std::string::npos) return j.substr(q1 + 1, q2 - q1 - 1);
            }
        return "";
    }
    static void trophy_probe_dir(const std::string &dir, int depth, int &budget)
    {
        DIR *d = ::opendir(dir.c_str());
        if (!d) { PPL_I("trophyprobe", "%s: not readable (errno %d)", dir.c_str(), errno); return; }
        while (dirent *e = ::readdir(d))
        {
            if (e->d_name[0] == '.' || budget <= 0) continue;
            const std::string p = dir + "/" + e->d_name;
            struct stat st {};
            const bool ok = ::stat(p.c_str(), &st) == 0;
            const bool isdir = ok && S_ISDIR(st.st_mode);
            --budget;
            PPL_I("trophyprobe", "%*s%s%s %lld", (3 - depth) * 2, "", e->d_name, isdir ? "/" : "", ok ? static_cast<long long>(st.st_size) : -1LL);
            if (isdir && depth > 1) trophy_probe_dir(p, depth - 1, budget);
        }
        ::closedir(d);
    }
    void trophy_probe(const std::string &tid)
    {
        static std::set<std::string> done;
        if (!done.insert(tid).second) return; // once per game per run
        PPL_I("trophyprobe", "---- no trophies shown for %s: where can they be? ----", tid.c_str());
        std::vector<std::string> dirs = {"/user/trophy", "/user/trophy2", "/user/appmeta/" + tid, "/user/app/" + tid + "/sce_sys"};
        if (DIR *h = ::opendir("/user/home"))
        {
            while (dirent *e = ::readdir(h))
                if (e->d_name[0] != '.')
                    for (const char *sub : {"/trophy", "/trophy2", "/trophy_local", "/np"})
                        dirs.push_back(std::string("/user/home/") + e->d_name + sub);
            ::closedir(h);
        }
        for (const auto &d : dirs)
        {
            int budget = 60;
            PPL_I("trophyprobe", "[%s]", d.c_str());
            trophy_probe_dir(d, 3, budget);
        }
    }
'''
s = rep(s, '    // ================= v8.68: PC page (Wine, Moonlight, Remote desktop) =================', impl + '    // ================= v8.68: PC page (Wine, Moonlight, Remote desktop) =================')
save('src/concepts/psplay.cpp', s)
print('patch_v869_a_cheats_trophies: ok')
