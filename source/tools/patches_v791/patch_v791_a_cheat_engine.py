# v7.91 (a): motore cheat interno - applica i cheat come etaHEN, senza helper
# Prima PS Play scriveva comandi poke in un file che un helper esterno (PSPlay-Helper.elf)
# doveva applicare, e serviva il pid del gioco scritto a mano. Ora il motore interno
# (pp_cheats) trova da solo il pid del gioco dal Title ID, legge la base dell'eseguibile e
# scrive i cheat direttamente in memoria con mdbg_memop (syscall 573), la stessa via del
# lettore di cookie. Niente helper, niente pid manuale.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

import shutil
HERE = os.path.dirname(os.path.abspath(__file__))
for f in ('pp_cheats.h', 'pp_cheats.c'):
    shutil.copyfile(os.path.join(HERE, 'files', f), os.path.join(ROOT, 'src/ppcore', f))
s = load('src/concepts/psplay.cpp')
# include
s = rep(s, '#include "ppcore/pp_arch.h" // v7.87: elenco archivi\n',
        '#include "ppcore/pp_arch.h" // v7.87: elenco archivi\n#include "ppcore/pp_cheats.h" // v7.91: motore cheat interno\n')

# helper: applica un file cheat GoldHEN al gioco col Title ID dato. Ritorna n poke applicati.
s = rep(s, '''    static std::vector<std::string> json_values(const std::string &body, const char *key)
    {''', '''    // v7.91: applica un file cheat GoldHEN direttamente alla memoria del gioco.
    // Ritorna -1 se il gioco non e' in esecuzione, altrimenti il numero di poke applicati.
    int cheat_apply_to_game(const std::string &title_id, const std::string &cheat_json)
    {
        const int pid = pp_cheats_find_game(title_id.c_str());
        if (pid <= 1)
            return -1;
        const unsigned long base = pp_cheats_game_base(pid);
        auto addrs = json_values(cheat_json, "\\"address\\":\\"");
        auto vals = json_values(cheat_json, "\\"value\\":\\"");
        const std::size_t cnt = std::min(addrs.size(), vals.size());
        std::vector<pp_cheat_poke> pokes;
        for (std::size_t i = 0; i < cnt; ++i)
        {
            pp_cheat_poke pk{};
            pk.offset = std::strtoul(addrs[i].c_str(), nullptr, 16);
            // value: stringa esadecimale, 1..16 byte (big-endian come nei cheat GoldHEN)
            std::string hv = vals[i];
            if (hv.rfind("0x", 0) == 0) hv = hv.substr(2);
            int nb = static_cast<int>(hv.size() + 1) / 2;
            if (nb < 1) nb = 1; if (nb > 16) nb = 16;
            for (int b = 0; b < nb; ++b)
            {
                const std::string byte = hv.substr(static_cast<std::size_t>(b) * 2, 2);
                pk.bytes[b] = static_cast<unsigned char>(std::strtoul(byte.c_str(), nullptr, 16));
            }
            pk.len = nb;
            if (pk.offset)
                pokes.push_back(pk);
        }
        const int done = pp_cheats_apply(pid, base, pokes.data(), static_cast<int>(pokes.size()), 0);
        cheats_active_[title_id] = done; // v7.91: ricorda quanti cheat attivi (per la hero)
        psplay::plog("cheats", "applicati " + std::to_string(done) + "/" + std::to_string(pokes.size()) +
                     " poke a " + title_id + " (pid " + std::to_string(pid) + ", base " +
                     std::to_string(base) + ")");
        return done;
    }
    std::map<std::string, int> cheats_active_; // v7.91: Title ID -> cheat attivi

    static std::vector<std::string> json_values(const std::string &body, const char *key)
    {''')

# pagina Cheats: Croce applica direttamente col motore interno
s = rep(s, '''            if (input.is_pressed(Action::confirm) && !cheats_.empty())
            {
                // v7.1: applica cheat in memoria via helper (kernel poke)
                const std::string &cf = cheats_[static_cast<std::size_t>(grid_sel_)];''', '''            if (input.is_pressed(Action::confirm) && !cheats_.empty())
            {
                // v7.91: motore interno. Il nome file dei cheat e' <TitleID>_...; ne ricavo
                // il Title ID e applico direttamente alla memoria del gioco in esecuzione.
                const std::string &cfn = cheats_[static_cast<std::size_t>(grid_sel_)];
                const std::string tid = cfn.substr(0, cfn.find('_'));
                const std::string cpath = std::string(psplay::dp("/data/ps_play/cheats")) + "/" + cfn;
                std::string cj;
                if (FILE *cf2 = std::fopen(cpath.c_str(), "rb"))
                {
                    char b[4096]; std::size_t rn;
                    while ((rn = std::fread(b, 1, sizeof(b), cf2)) > 0) cj.append(b, rn);
                    std::fclose(cf2);
                }
                const int done = tid.size() >= 9 ? cheat_apply_to_game(tid, cj) : -1;
                if (done >= 0)
                {
                    store_note_ = done > 0
                        ? std::string(T("Cheats applied: ", "Cheat applicati: ")) + std::to_string(done)
                        : T("No cheat applied (addresses?)", "Nessun cheat applicato (indirizzi?)");
                    feedback.play(done > 0 ? audio::Cue::open : audio::Cue::error, 0.9f);
                    break;
                }
                // il gioco non e' in esecuzione: ripiego sul vecchio percorso via helper
                store_note_ = T("Game not running: start it first, then apply",
                                "Gioco non in esecuzione: avvialo, poi applica");
                feedback.play(audio::Cue::error, 0.8f);
                break;
                // ---- (vecchio percorso helper, lasciato come riferimento, non raggiunto) ----
                const std::string &cf = cheats_[static_cast<std::size_t>(grid_sel_)];''')
save('src/concepts/psplay.cpp', s)
print('patch_v791_a_cheat_engine: ok')
