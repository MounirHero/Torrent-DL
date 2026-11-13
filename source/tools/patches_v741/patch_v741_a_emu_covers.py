# v7.41: emulatori - copertine
#  - si scaricavano solo le copertine delle prime 12 ROM: ora tutte (in background, in ordine)
#  - .gbc cercate in "Nintendo - Game Boy Color" (prima nell'archivio del Game Boy: mai trovate)
#  - nomi libretro: & * / : ` < > ? \ | -> "_" (prima solo &)
#  - ripieghi: scatola, poi schermata del titolo, poi immagine di gioco; e il nome con la sola
#    prima parentesi ("Gioco (USA) (Rev 1)" -> "Gioco (USA)")
#  - ".fail" solo se il server risponde (404 ecc.): un errore di rete non blocca per sempre
#  - log [covers] a fine lavoro: trovate / mancanti / errori di rete
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        else if (cover_pf_)
        {
            // v6.4: cover da Libretro Thumbnails in background (prime 12)
            const std::string sysdir = em.dir.substr(em.dir.rfind('/') + 1);
            auto *job = new std::pair<std::string, std::vector<std::string>>();
            job->first = sysdir;
            for (int i = 0; i < 12 && i < static_cast<int>(emu_roms_.size()); ++i)
                job->second.push_back(emu_roms_[static_cast<std::size_t>(i)].first);''', '''        else
        {
            // v7.41: copertine di TUTTE le ROM (prima solo le prime 12), in background
            const std::string sysdir = em.dir.substr(em.dir.rfind('/') + 1);
            auto *job = new std::pair<std::string, std::vector<std::string>>();
            job->first = sysdir;
            for (std::size_t i = 0; i < emu_roms_.size(); ++i)
                job->second.push_back(emu_roms_[i].first);''')
a = s.index('''            for (const std::string &rom : job->second)
            {
                std::string name = rom;''')
e = s.index('''        }
''', s.index('''                    if (FILE *f = std::fopen((out + ".fail").c_str(), "wb"))''', a))
s = s[:a] + '''            int got = 0, missing = 0, neterr = 0;
            for (const std::string &rom : job->second)
            {
                std::string name = rom;
                const std::size_t dot = name.rfind('.');
                std::string ext = dot != std::string::npos ? name.substr(dot + 1) : "";
                for (char &c : ext)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (dot != std::string::npos)
                    name = name.substr(0, dot);
                const std::string out = dir + "/" + name + ".png";
                if (::access(out.c_str(), R_OK) == 0 || ::access((out + ".fail").c_str(), F_OK) == 0)
                    continue;
                // v7.41: archivio giusto per le ROM a colori
                const char *system = (job->first == "gb" && (ext == "gbc" || ext == "cgb")) ? "Nintendo - Game Boy Color" : sys;
                std::string syse;
                for (const char *p = system; *p; ++p)
                    syse += (*p == ' ') ? "%20" : std::string(1, *p);
                // nomi libretro: & * / : ` < > ? \\ | -> "_", poi codifica URL
                auto lr = [](const std::string &n) {
                    std::string enc;
                    for (char c : n)
                    {
                        const char ch = std::strchr("&*/:`<>?\\\\|", c) && c ? '_' : c;
                        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                            ch == '(' || ch == ')' || ch == '_' || ch == '-' || ch == '.' || ch == '!' || ch == '\\'')
                            enc += ch;
                        else
                        {
                            char hx[4];
                            std::snprintf(hx, sizeof(hx), "%%%02X", static_cast<unsigned char>(ch));
                            enc += hx;
                        }
                    }
                    return enc;
                };
                std::vector<std::string> names{name};
                const std::size_t p1 = name.find(')');
                if (p1 != std::string::npos && p1 + 1 < name.size())
                    names.push_back(name.substr(0, p1 + 1)); // "Gioco (USA) (Rev 1)" -> "Gioco (USA)"
                bool ok = false, net = false;
                for (const char *kind : {"Named_Boxarts", "Named_Titles", "Named_Snaps"})
                {
                    for (const std::string &n : names)
                    {
                        std::string body;
                        const std::string url = "https://thumbnails.libretro.com/" + syse + "/" + kind + "/" + lr(n) + ".png";
                        const int st = psplay::http_get(url, body, 2 << 20);
                        if (st == 200 && body.size() > 500)
                        {
                            if (FILE *f = std::fopen(out.c_str(), "wb"))
                            {
                                std::fwrite(body.data(), 1, body.size(), f);
                                std::fclose(f);
                            }
                            ok = true;
                            break;
                        }
                        if (st <= 0)
                            net = true;
                    }
                    if (ok || net)
                        break;
                }
                if (ok)
                    ++got;
                else if (net)
                    ++neterr; // errore di rete: si riprova la prossima volta
                else
                {
                    ++missing;
                    if (FILE *f = std::fopen((out + ".fail").c_str(), "wb"))
                        std::fclose(f);
                }
            }
            PPL_I("covers", "copertine %s: %d scaricate, %d non presenti nell'archivio, %d errori di rete",
                  job->first.c_str(), got, missing, neterr);
''' + s[e:]
save('src/concepts/psplay.cpp', s)
print('patch_v741_a_emu_covers: ok')

# il taglio sopra lascia due graffe del vecchio ciclo: si tolgono
s = load('src/concepts/psplay.cpp')
s = rep(s, '''                  job->first.c_str(), got, missing, neterr);
        }
            }
        }
        delete job;''', '''                  job->first.c_str(), got, missing, neterr);
        }
        delete job;''')
save('src/concepts/psplay.cpp', s)
print('graffe sistemate')
