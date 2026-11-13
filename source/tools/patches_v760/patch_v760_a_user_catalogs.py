# v7.60: Shop solo con i cataloghi dell'utente, letti in modo tollerante
#
# Tolti TUTTI i cataloghi integrati e le liste predefinite:
#  - assets/catalogs/* (PS1-Vimm, PS2-Vimm, PS3-SuperPSX, PS4-Pegasus, Utilities-Evox-CoreOS):
#    eliminati dal pacchetto, niente piu' copia iniziale in <dati>/catalogs;
#  - le copie locali lasciate dalle versioni precedenti vengono cancellate all'avvio (solo i
#    nomi noti dei vecchi cataloghi integrati: i file dell'utente non si toccano);
#  - non si leggono piu' catalogs.txt ne' i .txt con liste di indirizzi;
#  - ps5_art.json (solo immagini dei giochi installati, nessun link) non e' un catalogo: esce
#    dalla cartella dei cataloghi (lo Shop lo mostrava come "PS5 art") e va in assets/.
#
# Lo Shop mostra solo i file che l'utente mette in <dati>/catalogs (o su chiavetta, in
# ps_play/catalogs o catalogs), con questi nomi (maiuscole indifferenti):
#     PS5.json  PS4.json  PS3.json  PS2.json  PS1.json  EVOX.json
#
# Lettore tollerante (src/psplay/catalog_parse.hpp, cJSON): trova da solo la lista degli
# elementi e in ogni voce titolo, immagine, dimensione, Title ID, regione, versione e i link a
# qualunque profondita' (url, link, mirrors, files[], releases[], downloads[], pageUrl,
# magnet...), scartando immagini e pagine informative. Se il file non e' JSON valido si usa il
# lettore precedente come ripiego.
# Provato sul PC con 8 strutture reali diverse e 3 sintetiche: tutti gli elementi riconosciuti,
# AddressSanitizer e UBSan puliti.
import io, os, shutil, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# ---- asset: via i cataloghi integrati, ps5_art.json fuori dalla cartella dei cataloghi
cat = os.path.join(ROOT, 'assets/catalogs')
art = os.path.join(cat, 'ps5_art.json')
if os.path.exists(art):
    shutil.move(art, os.path.join(ROOT, 'assets/ps5_art.json'))
if os.path.isdir(cat):
    shutil.rmtree(cat)
subprocess.check_call([sys.executable, os.path.join(ROOT, 'tools/gen_embedded_assets.py'), ROOT])
shutil.copyfile(os.path.join(HERE, 'catalog_parse.hpp'), os.path.join(ROOT, 'src/psplay/catalog_parse.hpp'))

s = load('src/concepts/psplay.cpp')
s = rep(s, '''#include "psplay/console3d.hpp"      // v7.41
''', '''#include "psplay/console3d.hpp"      // v7.41
#include "psplay/catalog_parse.hpp"  // v7.60
''')

# ---- immagini dei giochi installati: nuovo percorso
s = rep(s, '''            for (const char *p : {"/app0/assets/catalogs/ps5_art.json", "/data/ps_play/ps5_art.json"})''',
        '''            for (const char *p : {"/app0/assets/ps5_art.json", "/data/ps_play/ps5_art.json"})''')

# ---- lettore: tollerante prima, quello vecchio come ripiego
s = rep(s, '''    static void shop_parse(const std::string &body, std::vector<StoreItem> &out)
    {
        psplay::crumb("shop:parse");''', '''    // v7.60: lettore tollerante (catalog_parse.hpp); quello precedente resta come ripiego
    static void shop_parse(const std::string &body, std::vector<StoreItem> &out)
    {
        psplay::crumb("shop:parse");
        int seen = 0;
        const auto items = psplay::catalog::parse(body, &seen);
        if (!items.empty())
        {
            for (const auto &c : items)
            {
                StoreItem it;
                it.name = c.name;
                it.desc = c.desc;
                it.poster = c.poster;
                it.url = c.links.empty() ? std::string() : c.links[0].second;
                it.mirrors = c.links;
                out.push_back(std::move(it));
            }
            psplay::plog("shop", "catalogo letto: " + std::to_string(items.size()) + " giochi su " +
                                     std::to_string(seen) + " voci");
            return;
        }
        psplay::plog("shop", "lettore tollerante: nessun gioco (" + std::to_string(seen) +
                                 " voci): provo il formato precedente");
        shop_parse_legacy(body, out);
    }

    static void shop_parse_legacy(const std::string &body, std::vector<StoreItem> &out)
    {''')

# ---- elenco dei cataloghi: solo i sei file dell'utente
a = s.index('''        FILE *f = std::fopen(psplay::dp("/data/ps_play/catalogs.txt"), "rb");''')
b = s.index('''        shop_section_ = 0;
        shop_cat_ = 0;
        shop_build_order();''')
s = s[:a] + '''        // v7.60: nessun catalogo integrato ne' lista predefinita. Solo i file dell'utente, con
        // questi nomi (maiuscole indifferenti), nella cartella dati o su chiavetta.
        const std::string udir = psplay::data_root() + "/catalogs";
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
        }
''' + s[b:]

# ---- messaggio quando non ci sono cataloghi
msg_old = '''"Nessun catalogo. Options: aggiungine uno dal telefono."'''
msg_new = '''T("No catalogs. Put your own in /data/ps_play/catalogs (or catalogs on a USB drive) named "
                                  "PS5.json, PS4.json, PS3.json, PS2.json, PS1.json or EVOX.json.",
                                  "Nessun catalogo. Metti i tuoi in /data/ps_play/catalogs (o in catalogs sulla chiavetta) "
                                  "con questi nomi: PS5.json, PS4.json, PS3.json, PS2.json, PS1.json o EVOX.json.")'''
assert s.count(msg_old) >= 1
s = s.replace(msg_old, msg_new)
save('src/concepts/psplay.cpp', s)
print('patch_v760_a_user_catalogs: ok')
