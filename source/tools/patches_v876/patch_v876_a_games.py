# v8.76 (a): Games - every installed game, with its real name.
#  - scan_games read only /user/app and stopped at 48: games on extended storage were missing. It now joins /user/app,
#    /mnt/ext0/user/app, /mnt/ext1/user/app and /user/appmeta (one folder per installed title, wherever it is), keeps only
#    real title ids (4 letters + 5 digits), skips system apps (NPXS) and PS Play itself; up to 400.
#  - PS4 games showed the title id: on the PS5 their /user/appmeta/<id> has no param.sfo (v8.74 trophy probe: pronunciation
#    .xml, shareparam.json, icon0, pic0/pic1). The name is read from pronunciation.xml (the text the console uses for voice),
#    after param.json, both param.sfo places and /system_data/priv/appmeta/<id>/param.sfo.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        for (const std::string &p : {"/user/appmeta/" + tid + "/param.sfo",
                                     "/user/app/" + tid + "/sce_sys/param.sfo"})
            if (t.empty())
                t = sfo_title(read_head(p, 64 * 1024));''', '''        for (const std::string &p : {"/user/appmeta/" + tid + "/param.sfo",
                                     "/user/app/" + tid + "/sce_sys/param.sfo",
                                     "/system_data/priv/appmeta/" + tid + "/param.sfo"}) // v8.76
            if (t.empty())
                t = sfo_title(read_head(p, 64 * 1024));
        if (t.empty()) // v8.76: PS4 games on the PS5 keep their name in pronunciation.xml (no param.sfo in appmeta)
        {
            const std::string x = read_head("/user/appmeta/" + tid + "/pronunciation.xml", 64 * 1024);
            std::size_t a = x.find("<text");
            while (a != std::string::npos && t.empty())
            {
                const std::size_t gt = x.find('>', a), e = gt == std::string::npos ? gt : x.find("</text>", gt);
                if (e == std::string::npos) break;
                t = x.substr(gt + 1, e - gt - 1);
                for (const char *ent : {"&amp;", "&apos;", "&quot;", "&lt;", "&gt;"})
                    for (std::size_t p; (p = t.find(ent)) != std::string::npos;)
                        t.replace(p, std::strlen(ent), ent[1] == 'a' && ent[2] == 'm' ? "&" : ent[1] == 'a' ? "'" : ent[1] == 'q' ? "\\"" : ent[1] == 'l' ? "<" : ">");
                while (!t.empty() && (t.back() == ' ' || t.back() == '\\n' || t.back() == '\\r')) t.pop_back();
                while (!t.empty() && (t.front() == ' ' || t.front() == '\\n' || t.front() == '\\r')) t.erase(0, 1);
                a = x.find("<text", e);
            }
        }''')
s = rep(s, '''        games_.clear();
        DIR *dir = ::opendir("/user/app");
        if (dir)
        {
            while (dirent *de = ::readdir(dir))
            {
                if (de->d_name[0] == '.')
                    continue;
                const std::string tid = de->d_name;
                games_.push_back({game_title(tid), tid});
                if (games_.size() >= 48)
                    break;
            }
            ::closedir(dir);
        }''', '''        games_.clear();
        // v8.76: every place a title can be installed (internal, extended storage) plus appmeta, one folder per title
        std::set<std::string> seen;
        for (const char *root : {"/user/app", "/mnt/ext0/user/app", "/mnt/ext1/user/app", "/user/appmeta"})
        {
            DIR *dir = ::opendir(root);
            if (!dir) continue;
            while (dirent *de = ::readdir(dir))
            {
                const std::string tid = de->d_name;
                bool ok = tid.size() == 9;
                for (int i = 0; ok && i < 9; ++i)
                    ok = i < 4 ? (tid[static_cast<std::size_t>(i)] >= 'A' && tid[static_cast<std::size_t>(i)] <= 'Z')
                               : (tid[static_cast<std::size_t>(i)] >= '0' && tid[static_cast<std::size_t>(i)] <= '9');
                if (!ok || tid.rfind("NPXS", 0) == 0 || tid == "PSPL47000" || !seen.insert(tid).second) continue;
                games_.push_back({game_title(tid), tid});
                if (games_.size() >= 400) break;
            }
            ::closedir(dir);
        }''')
save('src/concepts/psplay.cpp', s)
print('patch_v876_a_games: ok')
