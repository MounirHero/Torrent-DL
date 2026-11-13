# v7.9: cataloghi dello shop
#  1. PS5-Pippo-exFAT.json e Utilities-Evox-CoreOS.json senza "{" iniziale -> JSON valido
#  2. ogni catalogo compariva due volte (copia in <root>/catalogs + /app0/assets/catalogs):
#     ora la copia locale vince e quella integrata con lo stesso nome viene saltata
#  3. la copia locale non veniva mai aggiornata: ora <root>/catalogs/.bundled.txt ricorda
#     la dimensione copiata; se il catalogo integrato cambia e la copia e' ancora quella
#     installata dall'app (non modificata dall'utente) viene sostituita
# + confronto stringhe C con == sul tipo di servizio (Jellyfin/Emby/Kodi) -> strcmp
import io, os, json
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')

# ---- 1. JSON dei due cataloghi (Evox ha anche una "}" di troppo in fondo: "}}")
#      prima si validano entrambi, poi si scrivono: niente stato a meta'
fixed = {}
for name in ('PS5-Pippo-exFAT.json', 'Utilities-Evox-CoreOS.json'):
    p = os.path.join(ROOT, 'assets/catalogs', name)
    b = io.open(p, 'rb').read()
    assert not b.lstrip().startswith(b'{'), name
    assert b.lstrip().startswith(b'"name"'), name
    b = b'{' + b
    try:
        json.loads(b.decode('utf-8'))
    except ValueError:
        t = b.rstrip()
        assert t.endswith(b'}}'), name
        b = t[:-1] + b'\n'
        json.loads(b.decode('utf-8'))  # deve essere valido adesso
    fixed[p] = b
for p, b in fixed.items():
    io.open(p, 'wb').write(b)

# ---- 2/3. psplay.cpp
p = os.path.join(ROOT, 'src/concepts/psplay.cpp')
s = io.open(p, encoding='utf-8').read()
def rep(old, new, n=1):
    global s
    assert s.count(old) == n, (old[:70], s.count(old))
    s = s.replace(old, new)

rep('''        // v7.4b: bootstrap — i cataloghi integrati (/app0/assets/catalogs) vengono
        // copiati in /data/ps_play/catalogs se mancano, come faceva l'ELF
        if (DIR *ad = ::opendir("/app0/assets/catalogs"))
        {
            const std::string dst_dir = psplay::data_root() + "/catalogs";
            ::mkdir(dst_dir.c_str(), 0755);
            while (dirent *de = ::readdir(ad))
            {
                const std::string fn = de->d_name;
                if (!has_ext(fn, {"json"}))
                    continue;
                const std::string dst = dst_dir + "/" + fn;
                if (::access(dst.c_str(), F_OK) == 0)
                    continue;
                FILE *in = std::fopen((std::string("/app0/assets/catalogs/") + fn).c_str(), "rb");''',
'''        // v7.4b: bootstrap — i cataloghi integrati (/app0/assets/catalogs) vengono
        // copiati in /data/ps_play/catalogs se mancano, come faceva l'ELF
        // v7.9: e aggiornati quando l'app ne porta una versione nuova, purche' la
        // copia sul disco sia ancora quella installata dall'app (.bundled.txt)
        if (DIR *ad = ::opendir("/app0/assets/catalogs"))
        {
            const std::string dst_dir = psplay::data_root() + "/catalogs";
            ::mkdir(dst_dir.c_str(), 0755);
            const std::string manifest = dst_dir + "/.bundled.txt";
            auto fsize = [](const std::string &path) -> long long {
                struct stat st {};
                return ::stat(path.c_str(), &st) == 0 ? static_cast<long long>(st.st_size) : -1;
            };
            std::map<std::string, long long> bundled;
            if (FILE *mf = std::fopen(manifest.c_str(), "rb"))
            {
                char line[512];
                while (std::fgets(line, sizeof(line), mf))
                {
                    std::string l = line;
                    const std::size_t bar = l.rfind('|');
                    if (bar != std::string::npos && bar > 0)
                        bundled[l.substr(0, bar)] = std::atoll(l.c_str() + bar + 1);
                }
                std::fclose(mf);
            }
            bool manifest_dirty = false;
            while (dirent *de = ::readdir(ad))
            {
                const std::string fn = de->d_name;
                if (!has_ext(fn, {"json"}))
                    continue;
                const std::string dst = dst_dir + "/" + fn;
                const std::string srcp = std::string("/app0/assets/catalogs/") + fn;
                const long long src_sz = fsize(srcp);
                const long long dst_sz = fsize(dst);
                const auto rec = bundled.find(fn);
                bool copy = dst_sz < 0;
                if (!copy && rec != bundled.end() && rec->second != src_sz)
                {
                    if (dst_sz == rec->second)
                        copy = true; // aggiornato nell'app, copia locale intatta
                    else
                        PPL_I("shop", "catalogo %s modificato dall'utente: non lo sovrascrivo",
                              fn.c_str());
                }
                if (!copy && rec == bundled.end() && dst_sz == src_sz)
                {
                    bundled[fn] = src_sz; // copia v7.4-v7.8: adottata nel registro
                    manifest_dirty = true;
                }
                if (!copy)
                    continue;
                FILE *in = std::fopen(srcp.c_str(), "rb");''')

rep('''                    std::fclose(outf);
                    psplay::plog("shop", "bootstrap catalogo: " + fn);
                }
                std::fclose(in);
            }
            ::closedir(ad);
        }''', '''                    std::fclose(outf);
                    psplay::plog("shop", std::string(dst_sz < 0 ? "bootstrap" : "aggiornato") +
                                             " catalogo: " + fn);
                    bundled[fn] = src_sz;
                    manifest_dirty = true;
                }
                std::fclose(in);
            }
            ::closedir(ad);
            if (manifest_dirty)
                if (FILE *mf = std::fopen(manifest.c_str(), "wb"))
                {
                    for (const auto &b : bundled)
                        std::fprintf(mf, "%s|%lld\\n", b.first.c_str(), b.second);
                    std::fclose(mf);
                }
        }''')

rep('''        for (const std::string &cdir :
             {psplay::data_root() + "/catalogs", std::string("/app0/assets/catalogs")})
        if (DIR *d = ::opendir(cdir.c_str()))
        {
            while (dirent *de = ::readdir(d))
            {
                const std::string fn = de->d_name;
                if (fn.size() < 5 || fn[0] == '.')
                    continue;''', '''        // v7.9: la copia in <root>/catalogs vince; la stessa voce integrata viene
        // saltata (prima ogni catalogo compariva due volte)
        std::set<std::string> local_catalogs;
        for (const std::string &cdir :
             {psplay::data_root() + "/catalogs", std::string("/app0/assets/catalogs")})
        if (DIR *d = ::opendir(cdir.c_str()))
        {
            const bool from_app = cdir.rfind("/app0/", 0) == 0;
            while (dirent *de = ::readdir(d))
            {
                const std::string fn = de->d_name;
                if (fn.size() < 5 || fn[0] == '.')
                    continue;
                if (!from_app)
                    local_catalogs.insert(fn);
                else if (local_catalogs.count(fn))
                    continue;''')

# ---- strcmp sul tipo di servizio
rep('''        if (s.kind == "jellyfin" || s.kind == "emby")''',
    '''        if (std::strcmp(s.kind, "jellyfin") == 0 || std::strcmp(s.kind, "emby") == 0)''')
rep('''        if (s.kind == "kodi")''', '''        if (std::strcmp(s.kind, "kodi") == 0)''')

io.open(p, 'w', encoding='utf-8').write(s)
print('patch_v79_b_catalogs: ok')
