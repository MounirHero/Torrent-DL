# v7.28: Emulatori - la griglia dei sistemi contava le ROM solo in roms/<sistema>
# L'elenco ROM di un sistema era gia' unificato (v7.19/v7.24), ma la griglia dei sistemi
# contava i file solo nelle vecchie cartelle (roms/psx, roms/ps1, ...): con le ROM direttamente
# in roms/ ogni sistema risultava vuoto.
#  - find_roms(sistema): un'unica ricerca (cartelle storiche + roms/ su /data/ps_play e su
#    tutte le USB, anche <usb>/ps_play/roms, sottocartelle comprese)
#  - griglia dei sistemi ed elenco ROM usano la stessa funzione
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''    void scan_emu_roms(const Emu &em)
    {
        emu_roms_.clear();
        std::string low = em.dir; // roms/<sys>''', '''    // v7.28: ricerca ROM unica (griglia dei sistemi ed elenco)
    std::vector<std::pair<std::string, std::string>> find_roms(const std::string &emdir)
    {
        std::string low = emdir; // roms/<sys>''')
s = rep(s, '''        for (const std::string &root : {psplay::data_root() + "/roms", std::string("/mnt/usb0/roms"),
                                        std::string("/mnt/usb1/roms"), std::string("/mnt/usb2/roms"),
                                        std::string("/mnt/usb3/roms")}) // v7.24: tutte le USB''',
        '''        for (const std::string &root : {psplay::data_root() + "/roms", std::string("/mnt/usb0/roms"),
                                        std::string("/mnt/usb1/roms"), std::string("/mnt/usb2/roms"),
                                        std::string("/mnt/usb3/roms"), std::string("/mnt/usb0/ps_play/roms"),
                                        std::string("/mnt/usb1/ps_play/roms")}) // v7.24/v7.28''')
s = rep(s, '''        found.erase(std::unique(found.begin(), found.end(),
                                [](const auto &a, const auto &b) { return a.second == b.second; }),
                    found.end());
        for (const auto &it : found)
            emu_roms_.push_back''', '''        found.erase(std::unique(found.begin(), found.end(),
                                [](const auto &a, const auto &b) { return a.second == b.second; }),
                    found.end());
        return found;
    }
    void scan_emu_roms(const Emu &em)
    {
        emu_roms_.clear();
        const auto found = find_roms(em.dir); // v7.28
        for (const auto &it : found)
            emu_roms_.push_back''')
# griglia dei sistemi: conteggio con la stessa ricerca
a = s.index('''            e.dir = std::string("roms/") + sys.dir;
            // v5.6: usb0-3 + alias ps1/psx''')
e = s.index('''            emus_.push_back(std::move(e));''', a)
s = s[:a] + '''            e.dir = std::string("roms/") + sys.dir;
            e.roms = static_cast<int>(find_roms(e.dir).size()); // v7.28: stessa ricerca dell'elenco
''' + s[e:]
save('src/concepts/psplay.cpp', s)
print('patch_v728_f_emuroms: ok')
