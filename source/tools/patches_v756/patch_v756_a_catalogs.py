# v7.56: Shop - cataloghi rimossi su richiesta
# Tolti: PS5-DLPS, PS5-Pippo-exFAT (tutti i cataloghi PS5 integrati) e PS4-SuperPSX, con le
# loro varianti (qualsiasi nome che contenga "dlps" o "pippo").
# Restano: Utilities-Evox-CoreOS, PS4-Pegasus, PS3-SuperPSX, PS2-Vimm, PS1-Vimm.
#
# Non basta toglierli dal pacchetto: al primo avvio l'app COPIA i cataloghi integrati in
# <dati>/catalogs e lo Shop legge anche da li'. Quindi:
#  - eliminati da assets/catalogs (e dagli asset incorporati);
#  - all'avvio le copie locali con quei nomi vengono cancellate (log [shop]);
#  - lo Shop li salta comunque, se ricomparissero (es. copiati a mano).
# ps5_art.json (solo immagini, nessun link) non e' un catalogo dello Shop e resta.
import io, os, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

for f in ('PS5-DLPS.json', 'PS5-Pippo-exFAT.json', 'PS4-SuperPSX.json'):
    p = os.path.join(ROOT, 'assets/catalogs', f)
    if os.path.exists(p):
        os.remove(p)
subprocess.check_call([sys.executable, os.path.join(ROOT, 'tools/gen_embedded_assets.py'), ROOT])

s = load('src/concepts/psplay.cpp')
# funzione di riconoscimento dei cataloghi ritirati
s = rep(s, '''        std::set<std::string> local_catalogs;
        for (const std::string &cdir :''', '''        std::set<std::string> local_catalogs;
        // v7.56: cataloghi ritirati (PS5-DLPS, PS5-Pippo e varianti, PS4-SuperPSX): eliminati
        // dalle copie locali e mai mostrati, anche se ricomparissero
        auto retired = [](std::string n) {
            for (char &ch : n)
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return n.find("dlps") != std::string::npos || n.find("pippo") != std::string::npos ||
                   n == "ps4-superpsx.json";
        };
        if (DIR *rd = ::opendir((psplay::data_root() + "/catalogs").c_str()))
        {
            std::vector<std::string> gone;
            while (dirent *de = ::readdir(rd))
                if (de->d_name[0] != '.' && retired(de->d_name))
                    gone.push_back(de->d_name);
            ::closedir(rd);
            for (const std::string &g : gone)
                if (::unlink((psplay::data_root() + "/catalogs/" + g).c_str()) == 0)
                    psplay::plog("shop", "catalogo ritirato, copia locale eliminata: " + g);
        }
        for (const std::string &cdir :''')
s = rep(s, '''                const std::string fn = de->d_name;
                if (fn.size() < 5 || fn[0] == '.')
                    continue;
                if (!from_app)
                    local_catalogs.insert(fn);''', '''                const std::string fn = de->d_name;
                if (fn.size() < 5 || fn[0] == '.')
                    continue;
                if (retired(fn)) // v7.56
                    continue;
                if (!from_app)
                    local_catalogs.insert(fn);''')
save('src/concepts/psplay.cpp', s)
print('patch_v756_a_catalogs: ok')
