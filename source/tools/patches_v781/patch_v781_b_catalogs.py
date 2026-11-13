# v7.81 (b): i cataloghi dell'utente con QUALSIASI nome vengono trovati
# Prima lo scanner cercava solo sei nomi fissi (PS5.json ... EVOX.json): un catalogo con
# un altro nome (es. "Catalogo_Giochi_Unificato.json") non veniva mai aperto, e alcuni nomi
# finivano nella lista "vecchi integrati da cancellare". Ora: ogni file .json nelle cartelle
# dei cataloghi diventa una sezione, con etichetta ricavata dal nome del file. I sei nomi
# storici mantengono la loro etichetta (PS5, PS4...); gli altri usano il nome del file.
# Niente piu' cancellazioni automatiche di file dell'utente.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
old = '''        const std::string udir = psplay::data_root() + "/catalogs";
        ::mkdir(udir.c_str(), 0777);
        // copie locali dei vecchi cataloghi integrati: si cancellano (solo questi nomi)
        for (const char *old : {"PS1-Vimm.json", "PS2-Vimm.json", "PS3-SuperPSX.json", "PS4-Pegasus.json",
                                "PS4-SuperPSX.json", "PS5-DLPS.json", "PS5-Pippo-exFAT.json",
                                "Utilities-Evox-CoreOS.json", "ps5_art.json", "index.txt"})
            if (::unlink((udir + "/" + old).c_str()) == 0)
                psplay::plog("shop", std::string("vecchio catalogo integrato eliminato: ") + old);
        static const char *const kNames[] = {"PS5", "PS4", "PS3", "PS2", "PS1", "EVOX"};
        const std::string dirs[] = {udir, "/mnt/usb0/ps_play/catalogs", "/mnt/usb1/ps_play/catalogs",
                                    "/mnt/usb0/catalogs", "/mnt/usb1/catalogs"};
        for (const char *nm : kNames)
        {
            const std::string want = psplay::catalog::lower(std::string(nm) + ".json");
            bool found = false;
            for (const std::string &dir : dirs)
            {
                DIR *d = ::opendir(dir.c_str());
                if (!d)
                    continue;
                while (dirent *de = ::readdir(d))
                    if (psplay::catalog::lower(de->d_name) == want)
                    {
                        ShopCatalog c;
                        c.section = nm;
                        c.name = nm;
                        c.url = "file://" + dir + "/" + de->d_name;
                        psplay::plog("shop", "catalogo dell'utente: " + c.url.substr(7));
                        catalogs_.push_back(std::move(c));
                        found = true;
                        break;
                    }
                ::closedir(d);
                if (found)
                    break;
            }
        }'''
new = '''        const std::string udir = psplay::data_root() + "/catalogs";
        ::mkdir(udir.c_str(), 0777);
        // v7.81: il file ps5_art.json (tabella immagini, non un catalogo) non e' una sezione
        // v7.81: etichetta di sezione dal nome del file. I sei nomi storici tengono la loro;
        // qualsiasi altro file .json diventa una sezione col nome del file (senza estensione).
        auto section_for = [](const std::string &fname) -> std::string {
            const std::string low = psplay::catalog::lower(fname);
            struct { const char *file; const char *label; } k[] = {
                {"ps5.json", "PS5"}, {"ps4.json", "PS4"}, {"ps3.json", "PS3"},
                {"ps2.json", "PS2"}, {"ps1.json", "PS1"}, {"evox.json", "EVOX"}};
            for (auto &e : k)
                if (low == e.file)
                    return e.label;
            // altrimenti il nome del file senza estensione, ripulito
            std::string base = fname;
            const std::size_t dot = base.rfind('.');
            if (dot != std::string::npos)
                base = base.substr(0, dot);
            for (char &c : base)
                if (c == '_' || c == '-')
                    c = ' ';
            if (base.size() > 24)
                base = base.substr(0, 24);
            return base.empty() ? std::string("Catalogo") : base;
        };
        const std::string dirs[] = {udir, "/mnt/usb0/ps_play/catalogs", "/mnt/usb1/ps_play/catalogs",
                                    "/mnt/usb0/catalogs", "/mnt/usb1/catalogs"};
        std::set<std::string> seen_names; // evita doppioni se lo stesso file e' in piu' cartelle
        for (const std::string &dir : dirs)
        {
            DIR *d = ::opendir(dir.c_str());
            if (!d)
                continue;
            std::vector<std::string> files; // ordine stabile: alfabetico
            while (dirent *de = ::readdir(d))
            {
                const std::string low = psplay::catalog::lower(de->d_name);
                if (low.size() < 6 || low.rfind(".json") != low.size() - 5)
                    continue;
                if (low == "ps5_art.json" || low == "index.txt") // non cataloghi
                    continue;
                files.push_back(de->d_name);
            }
            ::closedir(d);
            std::sort(files.begin(), files.end());
            for (const std::string &fn : files)
            {
                const std::string key = psplay::catalog::lower(fn);
                if (seen_names.count(key))
                    continue; // gia' preso da una cartella precedente
                seen_names.insert(key);
                ShopCatalog c;
                c.section = section_for(fn);
                c.name = c.section;
                c.url = "file://" + dir + "/" + fn;
                psplay::plog("shop", "catalogo dell'utente: " + c.url.substr(7) + " -> sezione " + c.section);
                catalogs_.push_back(std::move(c));
            }
        }'''
s = rep(s, old, new)
save('src/concepts/psplay.cpp', s)
print('patch_v781_b_catalogs: ok')
