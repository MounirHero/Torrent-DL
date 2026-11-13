# v7.26: testi predefiniti in inglese (l'italiano solo se scelto in Impostazioni o nel wizard)
# 82 testi mostrati a schermo erano scritti solo in italiano, fuori dall'helper T(en, it).
# Ora passano da T(): inglese predefinito, italiano con lingua = Italiano. Due testi con il
# punto centrale salvato in codifica errata ("Â·") corretti.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)

M = {
 'MAC non valido': 'Invalid MAC',
 'Nome non valido': 'Invalid name',
 'Rinomina non riuscita': 'Rename failed',
 "In coda: il link viene risolto se e' una pagina di hosting": 'Queued: the link is resolved if it is a hosting page',
 "Ricerca gia' in corso...": 'Search already running...',
 'Impossibile avviare la ricerca': 'Could not start the search',
 'X: digita/conferma \\xc2\\xb7 Triangolo: cancella \\xc2\\xb7 Quadrato: chiudi': 'X: type/confirm \\xc2\\xb7 Triangle: delete \\xc2\\xb7 Square: close',
 'Stream non riproducibile': 'Stream not playable',
 "Il dispositivo non e' un renderer (no AVTransport)": 'The device is not a renderer (no AVTransport)',
 'Avvia il server FTP': 'Start the FTP server',
 'Cartella': 'Folder',
 'Premi per aprire la sezione': 'Press to open the section',
 'Cartella vuota': 'Empty folder',
 'Aggiornamento disponibile nel catalogo nexgen': 'Update available in the nexgen catalog',
 'Options: chiudi': 'Options: close',
 'Ricerca: tastiera su schermo in arrivo': 'Search: on-screen keyboard coming soon',
 'SCANSIONA CON LO SMARTPHONE': 'SCAN WITH YOUR SMARTPHONE',
 'In attesa di rete...': 'Waiting for network...',
 "FUNZIONALITA' IN PORTING": 'FEATURE BEING PORTED',
 'CODA E FILE .TORRENT': 'QUEUE AND .TORRENT FILES',
 "Metti l'URL XMLTV in iptv/epg_url.txt": 'Put the XMLTV URL in iptv/epg_url.txt',
 'Cronologia da /data/ps_play/history.txt \\xC2\\xB7 X: riapri': 'History from /data/ps_play/history.txt \\xC2\\xB7 X: reopen',
 'In riproduzione sul renderer': 'Playing on the renderer',
 'Renderer: errore HTTP ': 'Renderer: HTTP error ',
 'Discovery SSDP su 239.255.255.250:1900 \\xC2\\xB7 Quadrato: ripeti': 'SSDP discovery on 239.255.255.250:1900 \\xC2\\xB7 Square: retry',
 'Nessun dispositivo: Quadrato per riprovare': 'No devices: Square to retry',
 'Nessun file audio trovato.': 'No audio files found.',
 'Addon non raggiungibile': 'Addon unreachable',
 "Nessun catalogo nell'addon": 'No catalogs in the addon',
 'Caricamento ': 'Loading ',
 "Cataloghi dell'addon Â· O: indietro": "Addon catalogs \\xC2\\xB7 O: back",
 'Contenuti del catalogo Â· O: indietro': 'Catalog contents \\xC2\\xB7 O: back',
 'Descrizione dispositivo non raggiungibile': 'Device description unreachable',
 'Nessun ContentDirectory': 'No ContentDirectory',
 'Catalogo: ': 'Catalog: ',
 'Nessun mirror raggiungibile per ': 'No reachable mirror for ',
 'Liste aggiornate: si ricaricano riaprendo la pagina': 'Lists updated: they reload when the page is reopened',
 'Formato non riproducibile: ': 'Format not playable: ',
 'Nessun file audio in data/ps_play o sulle USB': 'No audio files in data/ps_play or on USB',
 "Modalita': ": 'Mode: ',
 'Musica fermata': 'Music stopped',
 'Eliminazione non riuscita': 'Delete failed',
 'Nessun .pkg in data/ps_play, downloads o USB (Quadrato riscansiona)': 'No .pkg in data/ps_play, downloads or USB (Square rescans)',
 "Un'altra installazione e' gia' in corso": 'Another installation is already running',
 'Lettura dei metadati...': 'Reading metadata...',
 'Cattura non avviata (err ': 'Capture not started (err ',
 'Il pannello si chiude da solo quando arriva il link  \\xC2\\xB7  ': 'The panel closes by itself when the link arrives  \\xC2\\xB7  ',
 'Nessun provider di ricerca raggiungibile (rete o DNS)': 'No search provider reachable (network or DNS)',
 'Nessun torrent attivo (fino a 3 insieme)': 'No active torrents (up to 3 at once)',
 'File  (': 'Files  (',
 'Nessun download. Quadrato: scarica da un link': 'No downloads. Square: download from a link',
 'File .torrent nella cartella downloads': '.torrent files in the downloads folder',
 "Avvio di un torrent gia' in corso, attendi...": 'A torrent is already starting, please wait...',
 'Avvio del torrent in corso...': 'Starting the torrent...',
 "Torrent avviato: prima i metadati, poi il download in ordine (si puo' guardare presto)": 'Torrent started: metadata first, then an in-order download (you can watch soon)',
 "Non ancora pronto: serve l'inizio del file (sequenziale)": 'Not ready yet: the start of the file is needed (sequential)',
 'Non riproducibile: ': 'Not playable: ',
 "Completati e falliti tolti dall'elenco": 'Completed and failed removed from the list',
 'Rete non disponibile: collega la console per usare il QR.': 'Network unavailable: connect the console to use the QR.',
 'Dal file manager: ': 'From the file manager: ',
 "Ritardo fra un invio e l'altro": 'Delay between sends',
 'Sinistra/destra per cambiarlo': 'Left/right to change it',
 'Invio di ': 'Sending ',
 'Aggiorno ': 'Updating ',
 ' aggiornamenti in download': ' updates downloading',
 'Nessun aggiornamento disponibile': 'No updates available',
 'Aggiorno il catalogo...': 'Updating the catalog...',
 'Nessuna PS5 trovata in LAN: usa Cerca o Scrivi un IP': 'No PS5 found on the LAN: use Search or type an IP',
 'Impossibile avviare il caricamento': 'Could not start loading',
 'AGGIUNGI CATALOGO': 'ADD CATALOG',
 'Impossibile avviare la richiesta': 'Could not start the request',
 'Carico gli addon...': 'Loading addons...',
 'Nessun addon: sezione Addon, Options per aggiungerne': 'No addons: Addon section, Options to add one',
 'Cerco le fonti...': 'Looking for sources...',
 'Nessun addon con i dettagli delle serie (Cinemeta)': 'No addon with series details (Cinemeta)',
 'Nessun episodio nei metadati': 'No episodes in the metadata',
 "Addon gia' installato": 'Addon already installed',
 'Addon aggiunto, carico il manifest...': 'Addon added, loading the manifest...',
 "Inserisci l'URL di un manifest...": 'Enter a manifest URL...',
 " e' ora la fonte dei cataloghi": ' is now the catalog source',
 'Questo addon non ha cataloghi': 'This addon has no catalogs',
 'Nessuna trama nei metadati.': 'No plot in the metadata.',
}
s = load('src/concepts/psplay.cpp')
# letterali adiacenti (concatenati dal compilatore): prima un testo unico
_two = '''"Il pannello si chiude da solo quando arriva il link  \\xC2\\xB7  "
                 "Cerchio per chiudere"'''
assert s.count(_two) == 1, s.count(_two)
s = s.replace(_two, '''T("The panel closes by itself when the link arrives  \\xC2\\xB7  Circle to close",
                   "Il pannello si chiude da solo quando arriva il link  \\xC2\\xB7  Cerchio per chiudere")''')
lines = s.split('\n')
done = 0
pat = re.compile(r'ui::(text|paragraph)|store_note_ =|dl_note_ =|tr_note_ =|\.label =|title =|note_ =')
for i, l in enumerate(lines):
    st = l.strip()
    if 'PPL_' in l or 'crumb' in l or st.startswith('//') or not pat.search(l):
        continue
    for it, en in M.items():
        lit = '"' + it + '"'
        p = l.find(lit)
        while p >= 0:
            if 'T(' in l[max(0, p - 60):p]:
                p = l.find(lit, p + len(lit))
                continue
            it_fixed = it.replace('Â·', '\\xC2\\xB7')
            rep_ = 'T("%s", "%s")' % (en, it_fixed)
            l = l[:p] + rep_ + l[p + len(lit):]
            done += 1
            p = l.find(lit, p + len(rep_))
    lines[i] = l
s = '\n'.join(lines)
assert done >= 81, done
save('src/concepts/psplay.cpp', s)
print('patch_v726_j_english: ok (%d testi)' % done)

# pannello di sblocco (v7.22/v7.23): testi in un array e su righe di continuazione
s = load('src/concepts/psplay.cpp')
pairs = [
 ('"Sblocca dal telefono"', 'T("Unlock from your phone", "Sblocca dal telefono")'),
 ('"Cattura attiva: supera la verifica nel browser, poi avvia il download."',
  'T("Capture active: pass the check in the browser, then start the download.", "Cattura attiva: supera la verifica nel browser, poi avvia il download.")'),
 ('"Triangolo: risolvi QUI sulla console (apre il browser di sistema)."',
  'T("Triangle: solve it HERE on the console (opens the system browser).", "Triangolo: risolvi QUI sulla console (apre il browser di sistema).")'),
 ('"Per la cattura: Impostazioni PS5 > Rete > DNS manuale > primario = IP di questa console."',
  'T("For capture: PS5 Settings > Network > manual DNS > primary = this console\'s IP.", "Per la cattura: Impostazioni PS5 > Rete > DNS manuale > primario = IP di questa console.")'),
]
for a, b in pairs:
    assert s.count(a) == 1, a
    s = s.replace(a, b)
old_steps = '''        static const char *kSteps[] = {
            "1. Inquadra il QR con il telefono (stessa rete Wi-Fi).",
            "2. Tocca \\"Apri la pagina\\" e supera la verifica (Cloudflare/captcha).",
            "3. Avvia il download sul telefono, poi tieni premuto sul download e scegli \\"Copia link\\".",
            "4. Incolla il link nella pagina e tocca \\"Invia alla PS5\\": il download riparte qui.",
        };'''
assert s.count(old_steps) == 1
s = s.replace(old_steps, '''        static const char *kStepsIt[] = {
            "1. Inquadra il QR con il telefono (stessa rete Wi-Fi).",
            "2. Tocca \\"Apri la pagina\\" e supera la verifica (Cloudflare/captcha).",
            "3. Avvia il download sul telefono, poi tieni premuto sul download e scegli \\"Copia link\\".",
            "4. Incolla il link nella pagina e tocca \\"Invia alla PS5\\": il download riparte qui.",
        };
        static const char *kStepsEn[] = {
            "1. Scan the QR with your phone (same Wi-Fi network).",
            "2. Tap \\"Open the page\\" and pass the check (Cloudflare/captcha).",
            "3. Start the download on the phone, then long-press it and choose \\"Copy link\\".",
            "4. Paste the link in the page and tap \\"Send to PS5\\": the download restarts here.",
        };
        const char *const *kSteps = lang_ == 1 ? kStepsIt : kStepsEn; // v7.25''')
assert s.count('for (const char *st : kSteps)') == 1
s = s.replace('for (const char *st : kSteps)', 'for (int k = 0; k < 4; ++k)')
s = s.replace('''            ui::paragraph(list, context_.fonts.regular, st, r.x + 50, y, 22, 640, 31, kWhite.with_alpha(0.9f), 3);''',
              '''            ui::paragraph(list, context_.fonts.regular, kSteps[k], r.x + 50, y, 22, 640, 31, kWhite.with_alpha(0.9f), 3);''')
save('src/concepts/psplay.cpp', s)
print('pannello di sblocco: ok')
