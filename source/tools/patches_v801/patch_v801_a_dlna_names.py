# v8.01 (a): DLNA - friendly name per tutti i dispositivi (Samsung, Huawei, Sony ecc.)
# Prima la lista mostrava le URL grezze (es. "http://192.168.1.10:9197/...") invece dei nomi.
# Ora il worker scarica il descriptor XML di ogni dispositivo e ne legge <friendlyName>:
# Samsung TV, Huawei MatePad, Sonos, Kodi ecc. appaiono col nome giusto.
# Formato mostrato: "Nome dispositivo (192.168.x.x)" per aiutare il debug.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# nel worker, risolvi il friendlyName dopo la discovery
s = rep(s, '''        dlna_loading_.store(false);
        dlna_ready_.store(true);
        return nullptr;
    }''',
        '''        // v8.01: risolvi friendlyName per ogni dispositivo trovato
        for (std::size_t di = 0; di < dlna_pending_.size(); ++di)
        {
            const std::string &loc = dlna_pending_[di];
            if (loc.rfind("http", 0) != 0)
                continue;
            std::string desc;
            if (psplay::http_get(loc, desc, 64 << 10) != 200)
                continue;
            // estrai <friendlyName>
            std::string fn;
            for (const char *tag : {"<friendlyName>", "<FriendlyName>"})
            {
                const std::size_t a = desc.find(tag);
                if (a == std::string::npos) continue;
                const std::size_t b = desc.find('<', a + 1);
                if (b == std::string::npos) continue;
                fn = desc.substr(a + std::strlen(tag), b - a - std::strlen(tag));
                break;
            }
            if (fn.empty()) continue;
            // estrai IP dal loc per mostrarlo
            std::string ip;
            const std::size_t ps = loc.find("://");
            if (ps != std::string::npos)
            {
                const std::size_t pe = loc.find(':', ps + 3);
                const std::size_t ps2 = loc.find('/', ps + 3);
                const std::size_t end = pe != std::string::npos && pe < (ps2 != std::string::npos ? ps2 : loc.size()) ? pe : (ps2 != std::string::npos ? ps2 : loc.size());
                ip = loc.substr(ps + 3, end - ps - 3);
            }
            dlna_pending_[di] = fn + (ip.empty() ? "" : "  (" + ip + ")");
        }
        dlna_loading_.store(false);
        dlna_ready_.store(true);
        return nullptr;
    }''')
# il testo "dispositivo sconosciuto" va in inglese
s = s.replace('where = "dispositivo sconosciuto"',
              'where = T("unknown device", "dispositivo sconosciuto")')
# "nessuna risposta SSDP" corretto
s = s.replace('"Nessuna risposta SSDP (Quadrato: riprova)"',
              '"No SSDP response (Square: retry)"')
# "Nessun renderer connesso" e "Renderer connesso" in inglese
s = s.replace('"Nessun renderer connesso"',
              'T("No renderer connected", "Nessun renderer connesso")')
s = s.replace('"Renderer connesso"',
              'T("Renderer connected", "Renderer connesso")')
# il testo del riquadro RECEIVER in italiano
s = rep(s, '''                          "Questa console è pronta a ricevere un cast: dal telefono apri "
                          "il Web Panel e invia un media, oppure collega un renderer dalla "
                          "lista a destra.",''',
        '''                          T("This console is ready to receive a cast: open the Web Panel "
                            "on your phone and send a media, or connect a renderer from "
                            "the list on the right.",
                            "Questa console è pronta a ricevere un cast: dal telefono apri "
                            "il Web Panel e invia un media, oppure collega un renderer dalla "
                            "lista a destra."),''')
save('src/concepts/psplay.cpp', s)
print('patch_v801_a_dlna_names: ok')
