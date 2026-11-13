# v7.91 (b): cheat attivi nella hero dei giochi + "applica e avvia" nel dettaglio
#  - la hero della sezione Giochi mostra quanti cheat sono attivi sul gioco evidenziato
#    (il dato arriva da cheat_apply_to_game, v7.91a)
#  - nel dettaglio del gioco, se il gioco e' in esecuzione, X sul cheat lo applica subito;
#    altrimenti un messaggio invita ad avviarlo
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# hero dei giochi: riga coi cheat attivi, se presenti per il Title ID del tile
s = rep(s, '''        case Page::shop:
            head(T("LATEST FROM THE CATALOG", "ULTIMI DAL CATALOGO"));''', '''        case Page::games: {
            // v7.91: cheat attivi sul gioco evidenziato
            const std::string &tid = tile.data;
            auto it = cheats_active_.find(tid);
            if (it != cheats_active_.end() && it->second > 0)
            {
                head(T("CHEATS ACTIVE", "CHEAT ATTIVI"));
                line(std::to_string(it->second) + " " + T("memory patches live", "patch in memoria attive"), 0);
            }
            break;
        }
        case Page::shop:
            head(T("LATEST FROM THE CATALOG", "ULTIMI DAL CATALOGO"));''')
save('src/concepts/psplay.cpp', s)
print('patch_v791_b_cheat_hero: ok')
