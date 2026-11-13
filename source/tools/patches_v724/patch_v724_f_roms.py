# v7.24: Emulatori - una sola cartella ROM
# La ricerca per estensione in roms/ c'era gia' (v7.19), ma tile, aiuti e gestore file
# parlavano ancora di roms/<sistema> e le tile PS1/PS2/PS3 aprivano roms/ps1 ecc.
#  - ricerca unificata anche su /mnt/usb1..3/roms
#  - tile PS1/PS2/PS3 -> aprono <root>/roms (creata se manca); testi aggiornati (inglese
#    predefinito, italiano se scelto)
#  - formati condivisi PS1/PS2 (.chd .iso): se il percorso indica il sistema (ps1/psx vs
#    ps2) la ROM compare solo in quello giusto
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
for sysn in ('PS3', 'PS2', 'PS1'):
    s = rep(s, '"Libreria ROM %s in /data/ps_play/roms/%s"' % (sysn, sysn.lower()),
            '"%s ROMs: roms/ on /data/ps_play or USB"' % sysn)
s = rep(s, '''            if (tn == "PS1" || tn == "PS2" || tn == "PS3")
            {
                std::string low = tn;
                for (char &c : low)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                files_cwd_ = psplay::data_root() + "/roms/" + low;
            }''', '''            if (tn == "PS1" || tn == "PS2" || tn == "PS3")
            {
                // v7.24: una sola cartella ROM (le sottocartelle sono libere)
                files_cwd_ = psplay::data_root() + "/roms";
                ::mkdir(files_cwd_.c_str(), 0777);
            }''')
s = rep(s, '''                 "ROM da /mnt/usb0/roms/<sistema> o /data/ps_play/roms/<sistema>", kMargin,''',
        '''                 T("ROMs from /data/ps_play/roms or <USB>/roms (any subfolder)",
                   "ROM da /data/ps_play/roms o <USB>/roms (qualsiasi sottocartella)"), kMargin,''')
s = rep(s, '''                         T("No ROMs. Copy them in roms/<system> on USB or /data",
                           "Nessuna ROM. Copiale in roms/<sistema> su USB o /data"),''',
        '''                         T("No ROMs. Copy them anywhere inside roms/ on USB or /data/ps_play",
                           "Nessuna ROM. Copiale ovunque dentro roms/ su USB o /data/ps_play"),''')
s = rep(s, '''        for (const std::string &root : {psplay::data_root() + "/roms", std::string("/mnt/usb0/roms")})''',
        '''        for (const std::string &root : {psplay::data_root() + "/roms", std::string("/mnt/usb0/roms"),
                                        std::string("/mnt/usb1/roms"), std::string("/mnt/usb2/roms"),
                                        std::string("/mnt/usb3/roms")}) // v7.24: tutte le USB''')
s = rep(s, '''        std::sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.second < b.second; });
        found.erase(std::unique(found.begin(), found.end(),''', '''        // v7.24: .chd/.iso valgono per PS1 e PS2: se la cartella indica l'altro sistema, si salta
        if (sysdir == "psx" || sysdir == "ps2")
        {
            auto other = [&](const std::string &p) {
                std::string l = p;
                for (char &c : l)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (sysdir == "psx")
                    return l.find("/ps2/") != std::string::npos;
                return l.find("/ps1/") != std::string::npos || l.find("/psx/") != std::string::npos;
            };
            found.erase(std::remove_if(found.begin(), found.end(), [&](const auto &f) { return other(f.second); }),
                        found.end());
        }
        std::sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.second < b.second; });
        found.erase(std::unique(found.begin(), found.end(),''')
save('src/concepts/psplay.cpp', s)
print('patch_v724_f_roms: ok')
