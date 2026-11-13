# PS Play Native GL — handoff b98 (modifiche applicate, BUILD NON ANCORA FATTA)

PSPLAY_BUILD 97 → 98. La build parte solo su richiesta. Base: b97 (Android Link B, Miracast, Social C).
Diagnosi fatta sui log della console dell'11/11 letti con il nuovo payload `pplogd` (sotto).

## Build 98: FATTA (non ancora provata sulla console)
- `make app` (BUILD_JOBS=1, 259 s): BUILD_EXIT=0. Nell'eboot le stringhe di ogni modifica (build 98, PKG TOOLS,
  Accedi con QR e codice, Brani salvati in libreria, vthumb:, Moderazione: banna, i.ytimg.com/vi/).
- eboot.bin 112881405 B, MD5 d13b08743246d3dbf72a1c093322d607
- PSPL47000_v1005RC_build98.zip 115872299 B, MD5 c7288bf611124e76186ed683afbf1992
- LAPY47000_b98.ffpkg 227344384 B, MD5 48460b9f2a8f0657b078085069dd80e8 (3469 blocchi, 21 file): ufs2_verify
  diverso solo sce_sys/param.json, come atteso (titleId/contentId LAPY47000 invece di PSPL47000; contentVersion
  01.032.000 uguale); eboot.bin estratto identico.
- Lato server Social: eseguire docs/social/supabase_social_b98.sql (group_delete, unban_user, ruolo admin).

## 1. Crash aprendo la pagina DLNA (b97, SIGABRT in open_page) — CORRETTO
Log 11/11: 09:11:22.513 `cast_boot` chiama ap_start (attende il ponte); 09:11:22.519 il thread principale chiama
ap_stop (pagina non DLNA) quando il thread di stato non esiste ancora (niente da attendere); 09:11:22.521 cast_boot crea
comunque `airplay_s` (orfano, mai atteso). 09:12:47.949 apertura DLNA: ap_start assegna un nuovo std::thread sopra
quello ancora joinable -> std::terminate ("terminate called directly"), crash_last 09:12:48. Bug del b49, non di Miracast
(ppcast.log: "bridge up (AirPlay + Miracast + Chromecast)").
- `cast_life_mx_` (std::recursive_mutex): tutti gli start/stop dei ricevitori (ap, pc, fc, ytc, mc) lo tengono, quindi
  uno stop aspetta uno start in corso. mc_stop tiene il lucchetto solo per i flag e attende il thread fuori (quel thread
  chiama ap_start, che prende il lucchetto: niente stallo). Verificato: nessun altro thread dei ricevitori chiama start/stop.
- Prima di ogni `*_th_ = std::thread(...)` dei ricevitori: un thread rimasto viene staccato (mai piu' std::terminate).
- `cast_boot` non accende piu' i ricevitori all'avvio (venivano spenti al fotogramma dopo: la corsa e 2 scatti da 1 s).
  Restano accesi solo con la pagina DLNA (o il foglio Miracast) aperta, come gia' accadeva in pratica.
- Gli spegnimenti (`cast_stop_async`) avvengono in background: niente piu' fotogrammi da 1 s lasciando DLNA; se si
  rientra nel frattempo (`cast_keep_`) lo spegnimento viene annullato.

## 2. Android Link: niente piu' vecchio elenco a righe — CORRETTO
Log 11/11 09:11:01: riaperta mentre l'abbinamento (PAIR, fino a 40 s) era ancora in corso, il menu non era caricato
-> bp_kind() = 0 -> l'elenco generico a righe.
- `bp_kind()`: per Android Link non ricade mai sull'elenco; mostra l'ultima pagina nuova (al_last_kind_: 2 libreria,
  4 abbinamento) finche' il menu non e' pronto o se resta un livello vecchio.
- Le azioni `ms:and:*` (guida, apri sul telefono, copia OBB, disinstalla, installa APK, cartelle OBB) non aprono piu'
  un sottomenu: `al_node_run` esegue lo stesso `psplay::ms::android_list` fuori dal thread UI e `al_node_tick` mostra
  il risultato nel menu B (`bp_menu_open`) o come nota; "and:tv:" apre la sessione; le pagine di login -> "pair"
  (la pagina d'abbinamento B). Errori come nota. Dopo ogni azione la libreria si ricarica.

## 3. Nuovo strumento: tools/pplogd (payload, porta 2130)
Server HTTP di sola lettura per /data/ps_play/logs quando PS Play non parte o la console si e' bloccata (zftpd e websrv
non partono con il jailbreak attuale). `GET /` elenco con dimensioni e date; `GET /<nome>?tail=N` gli ultimi N byte
(solo nomi semplici); `GET /quit`; si chiude da solo dopo 30 min senza richieste. Build: `tools/pplogd/build.sh`
(SDK dei payload), invio: elfldr :9021 (MCP payload_inject). Non incluso nel pacchetto dell'app.

## 4. Trucchi: piu' database e solo la versione installata
Prima: l'elenco usava un solo database (`cheats_db.zip`), che pero' NON e' piu' nel pacchetto (assente dal repository e
dalle risorse incorporate): si vedevano solo i file importati, e di tutte le versioni (con l'etichetta "TUA VERSIONE",
per di piu' con un confronto a prefisso: 01.1 risultava uguale a 01.10).
- Download (Options della pagina gioco -> "Scarica i database dei trucchi", `cdb_start`, in background, note a fine):
  etaHEN/PS5_Cheats (PS5; prova main poi master) -> /data/ps_play/cheats_db_ps5.zip; aminefugi-lab/etahen-cheats-collection
  (PS4+PS5, aggiornata nel 2026, master poi main) -> cheats_db_aminefugi.zip; GoldHEN/GoldHEN_Cheat_Repository (PS4,
  main) -> cheats_db.zip (il percorso che PS Play gia' leggeva). Zip di GitHub (archive/refs/heads/...), max 192 MB l'uno.
- `gd_cheats_load`: i file dell'utente per primi, poi ogni database (`gd_cheat_dbs`); un nome gia' visto non si ripete;
  restano SOLO i file della versione installata (`gt::ver_same`: confronto numero per numero, zeri finali ignorati:
  01.05 = 1.05, 01.000.000 = 01.000, 01.1 != 01.10; provato su 11 casi). Versione sconosciuta: nessun file, con nota.
  Nota "Nessun trucco per la versione X (N per altre versioni)" quando ce ne sono solo per altre versioni. Log: tag cheats.
- `cheat_files`: legge per nome del file (gli zip di GitHub hanno cartelle), solo json/shn/mc4, e la versione anche
  senza la parte del processo (BUG vecchio: per `CUSA..._01.01.json`, la forma piu' comune, la versione restava vuota).
- `CheatFile.zip` + `base()`: il file si legge dal suo database e si salva col suo nome (prima il percorso locale usava il
  nome completo nello zip).
- Patch XML: invariate (gia' filtrate per versione da gpatch_entries).
Non integrati (da valutare): trucchi per i core retro (libretro-database .cht) e PS2 (pnach per PS5SX2).

## 5. Spotify, YouTube Music, pannello notifiche
- Spotify (Spot5): il servizio "spotify" (psplay/spotify.hpp, motore Spot5 collegato: libspot5core/svc) c'era, ma
  mancava dall'elenco dei servizi `kWms` (tile e scelta servizi): si raggiungeva solo come scheda della pagina Musica.
  Aggiunto nella categoria Musica.
- YouTube Music (psplay/more_media.hpp):
  - non collegato: "Accedi con QR: la tua libreria e i brani salvati" e' la PRIMA riga (sezione Account); prima era la
    5a, sotto le tre ricerche. La nota in alto mandava ad accedere "dall'app telefono (Impostazioni > Account)":
    ora indica la riga del QR.
  - collegato: nella libreria anche "Brani salvati in libreria" (FEmusic_liked_videos: i brani salvati, che NON sono i
    "Brani che ti piacciono"; se YouTube Music non risponde, i video che ti piacciono dalla Data API), "Album in
    libreria" (FEmusic_liked_albums), "Artisti in libreria" (FEmusic_library_corpus_artists), poi le playlist.
  - ytm_call manda l'accesso anche per FEmusic_library* (gli artisti della libreria).
  - Frasi italiane in i18n_it.hpp.
- Pannello notifiche: la riga dei tasti diceva Quadrato per eliminare una notifica; dalla v9.76 lo fa Triangolo
  (Action::north). Corretta l'indicazione.

## 6. Debrid: accesso con QR e codice (Impostazioni e Streaming)
- psplay/debrid.hpp: `login_start` / `login_poll` / `rd_refresh` (+ Config: rd_cid, rd_secret, rd_refresh, rd_expires,
  salvati in debrid.cfg).
  - Real-Debrid: OAuth device flow con il client id delle app open source (X245A4XAIBGVM): device/code ->
    device/credentials (403 finche' non confermi) -> token (grant_type http://oauth.net/grant_type/device/1.0). Il token
    scade: rd_resolve lo rinnova prima della scadenza e su un 401, e lo salva.
  - AllDebrid: PIN (GET v4.1/pin/get, POST v4/pin/check) -> chiave API permanente.
  - TorBox: device authorization (/v1/api/user/auth/device/start, GET poi POST se 404/405; POST .../device/token con
    {"device_code"}) -> token API (Bearer). Campi della risposta letti in piu' forme (non verificati dal vivo).
  - Premiumize: resta la chiave API (il suo device flow richiede un client registrato).
- PS Play (`dlg_*`): finestra sopra qualsiasi pagina. Passo 0 scegli: Real-Debrid / AllDebrid / TorBox (QR e codice),
  Premiumize (chiave API), "Chiavi dal telefono" (il QR del pannello web di prima). Passo 1: QR (pagina con il codice
  dentro dove il servizio lo permette), indirizzo, codice grande, scadenza; un thread interroga ogni `interval` s.
  Fatto: salva, nota "<servizio>: accesso fatto", e se un torrent aspettava il debrid parte.
- Ingressi: Impostazioni > Account debrid (prima solo il QR del pannello); Streaming > Options > Debrid e Streaming >
  SERVIZI > Debrid (tag 300: nuova voce "Accedi con QR e codice", le chiavi API come prima); un torrent senza debrid
  (prima chiedeva solo la chiave di Real-Debrid).
- BUG corretto: dal b39 "Rimuovi la chiave debrid" aveva il tag 313, lo stesso di TorBox: apriva l'inserimento della
  chiave TorBox e la rimozione non avveniva mai. Ora tag 319.
- Da provare con account veri (non verificato dal vivo).

## 7. YouTube: griglia 3 x 2 con anteprime piu' grandi (era 4 x 3)
- `kYtCols` 4 -> 3 (le righe della griglia si formano da li': navigazione invariata).
- `draw_yt_tv`: anteprime 500 x 281 (16:9; erano 352 x 198, +42%), distanza 30, da x=215 a 1775; 2 righe a schermo:
  la selezionata in alto e la successiva sotto, sull'ultima riga quella prima (`first_row = min(srow, righe-2)`); ogni
  riga 281 + 84 px (titolo e canale); con due titoli di sezione il fondo e' a y=978 (avviso a 1045).
- `draw_yt_card` (un solo chiamante, la griglia): la scheda compatta ora vale fino a 560 px e, da 450 px, titolo 26 px
  (34 caratteri) e canale 21 px (erano 22 e 18).

## 8. Pagina DLNA: i ricevitori in colonna nella scheda RICEVITORE, "PS Play"
- La scheda di sinistra si chiama "PS Play" (era "PS5") e sotto il nome ha la colonna DLNA, AirPlay, Chromecast,
  YouTube Cast, FCast, Miracast: pallino (spento/avvio grigio, attivo col colore del servizio, in uso con alone,
  richiesta come il PIN in ambra), nome, stato breve (bp_fit nella larghezza della scheda). "Ultimo comando" nella riga
  DLNA, "cercato da <ip>" in quella Miracast. Tolte le righe in alto a destra (y 222-372) e il paragrafo; resta il
  riquadro del PIN AirPlay al centro e, in fondo alla scheda, una riga sul QR del Web Panel.

## 9. PlayGo: conversione PS2 grandi (CORRETTO)
`pp_pkg_build.c`: la tabella ChunkSha (PlayGo, 4 byte ogni 64 KB) era stimata contando i metadati solo fino a se'
e aggiungendo la tabella DOPO l'arrotondamento a 512 KB: con un'ISO da 4 GB (tabella 256 KB) il corpo reale superava
un confine in piu' e la tabella non ci stava ("PlayGo hash table too small", log 11/11 08:59:22, San Andreas). Ora
l'impaginazione si rifa' con piu' spazio finche' la tabella ci sta (1-2 passaggi, al massimo 7); le immagini piccole
escono al primo passaggio come prima. Controllo di sintassi del file col suo comando di build: EXIT=0.

## 10. PKG Matrix: un solo pulsante PKG TOOLS, niente layout classico
- Scheda Archivio, colonna destra: i pulsanti erano le prime due azioni + "..." da x=1100 e uscivano dallo schermo
  ("Create the PS4 game as .pkg (fake package)" + il secondo tagliato, foto 11/11). Ora un solo pulsante "PKG TOOLS"
  (solo se l'elemento ha azioni) che apre il foglio con TUTTE le azioni (titolo "PKG TOOLS"); anche Croce su un
  elemento della lista apre il foglio. Cartelle: restano "Apri" / "Su di una cartella". Options = PKG Tools.
- Layout classico eliminato: `pkgb_on_`, la voce "Layout classico" del foglio, Options senza elemento -> classico, il
  ramo dell'input classico come pagina, i suggerimenti classici e le 324 righe di disegno di `draw_pkg_page` (ora chiama
  solo `pkgb_draw`). Resta `pkg_classic_input`: esegue le azioni (pkgb_run con un Croce simulato) e le copertine dei dischi.

## 11. Recenti: ogni elemento con un fotogramma o una copertina
Prima: foto/video locali dalla cache, musica locale solo se la pagina Musica ne aveva gia' la copertina, tutto il resto
solo con una copertina gia' in cache -> stream, YouTube, Stremio, IPTV quasi sempre con l'iniziale.
- `draw_recenti`, se non c'e' una copertina: YouTube (`youtube:<ID>` o cache/yt/<ID>...) -> i.ytimg.com/vi/<ID>/mqdefault.jpg
  (16:9 come il riquadro); stream video -> "vthumb:<url>", chiesto solo se nessun video e' in riproduzione (molte linee
  IPTV accettano una sola connessione); musica locale -> la copertina incorporata nel file. Iniziale solo come ultima risorsa.
- `CoverCache::vthumb_remote` (cover_cache.hpp): il fotogramma di un video di rete, salvato in thumbs/v_<hash URL>.ppt; un
  fallimento lascia <file>.fail e non si riprova per 6 ore (link scaduti). I file audio passano da video_thumb_ffmpeg.
- `video_thumb_ffmpeg` (image_ff.cpp): per gli indirizzi di rete timeout di lettura 8 s, scadenza totale 15 s
  (interrupt_callback: tiene corto anche il lucchetto FfLock), nessuna seconda apertura; la copertina incorporata di un
  file audio (AV_DISPOSITION_ATTACHED_PIC) si legge direttamente (il salto al 10% la saltava).
- `is_audio_path` (image.hpp). Controllo di sintassi di image_ff.cpp col suo comando di build: EXIT=0.

## 12. Pagina del gioco: Indietro torna da dove e' stata aperta
Prima solo la griglia Giochi impostava `gd_return_page_`: dalla cartella app della Home (che per di piu' veniva chiusa
prima di aprire il gioco), dalla Libreria (lib:game:) o dalla ricerca, Indietro - anche dopo la sezione Trucchi -
portava alla Home. Ora `gd_set_return(pagina, cartella)` in tutti e 7 gli ingressi: cartella della Home -> Home con la
cartella riaperta (stessa selezione); Libreria e ricerca globale -> la pagina di partenza; tile, menu della tile,
griglia Giochi come prima ma espliciti. Riaperta da se stessa: il ritorno precedente resta (nessun giro a vuoto).

## 13. Social: gruppi, foto nella chat globale, moderazione
Verificato sul server (chiamate RPC senza accesso, sola lettura): group_create, join_group, group_set_role,
set_avatar_v, group_people, ban_user, message_delete, group_member_action, room_messages, is_mod esistono.
- Gruppi: la funzione e il percorso dell'app funzionano. Log 11/11: dalle 10:21 alle 10:32 TUTTE le richieste Social
  con HTTP -1 (server non raggiungibile). I fallimenti delle azioni non erano nel log e un esito uguale al precedente
  non ricompariva (bp_note confronta il testo). Ora: `sb_call` scrive "action failed: <motivo>" nel log, HTTP -1 ->
  "server non raggiungibile (rete), riprova", ogni esito riparte (bp_note_last_ azzerato), gli errori restano 7 s
  (4 s gli altri). `group_create` legge la risposta come tabella, oggetto o id semplice; senza id dice perche'.
- Foto nella chat globale: la chat cercava la foto solo tra i membri del gruppo (`mem`, vuota nella globale).
  `sb_fetch` ora chiede `profiles?select=id,avatar_v&id=in.(...)` per gli autori non ancora noti (max 40 per volta) e
  li tiene in `sb_avv_`; il disegno li usa se l'autore non e' tra i membri.
- Moderazione: `sb_mod_` = rpc is_mod (una volta per sessione, con i messaggi). Menu di un messaggio altrui, per i
  moderatori: elimina (message_delete), banna 1/7/30 giorni o per sempre (ban_user, 36500 giorni), togli il ban
  (unban_user). Opzioni del gruppo: "Elimina il gruppo" per il proprietario o un moderatore, con conferma
  (group_delete). I propri messaggi: "Elimina il messaggio" (prima il menu non si apriva sui propri).
  Nuove funzioni client: avatar_versions, am_mod, ban_user, unban_user, group_delete (message_delete gia' c'era).
- SERVER, da eseguire una volta: docs/social/supabase_social_b98.sql (group_delete, unban_user e la riga che mette il
  proprio profilo a role 'admin', col nome utente). Senza, "Elimina il gruppo" e "Togli il ban" dicono che la funzione
  manca sul server; le voci di moderazione compaiono solo se is_mod() e' vero.
- Nota: il contatore "attivi" nelle righe "avvio social_*" sale sempre (343 avvii, 0 "fine" oggi): e' il difetto di
  conteggio gia' documentato nel modulo di log (b38/b51, i distruttori dei thread non sempre partono su questa
  console); non dimostra una perdita di thread ne' la esclude.

## 14. Dopo la b98 sulla console (per la prossima build): YouTube Music e Spotify nella pagina Musica
Log 11/11 15:23-15:24 (b98): la scheda YouTube Music carica 13 voci; "Brani che ti piacciono" e "Brani salvati in
libreria" -> "YouTube sign-in expired", album/artisti -> nessun risultato. Un accesso YouTube salvato c'e' (yt_bearer
non vuoto, nessun "token refresh failed" nel log) quindi la riga d'accesso era nascosta, ma Google rifiuta (401/403).
- more_media.hpp: riga Account SEMPRE (non collegato: "Accedi con QR: la tua libreria e i brani salvati"; collegato:
  "Account Google: accedi di nuovo (QR)"). Errori della Data API: motivo di Google (error.errors[0].reason, es.
  quotaExceeded) nel log (PPL_W "youtube data api ... HTTP n reason | corpo") e a schermo; 401 -> "accesso scaduto,
  accedi di nuovo (riga Account)", 403 -> "YouTube ha rifiutato la richiesta: <motivo>".
- psplay.cpp: l'accesso dalla pagina Musica ora si vede e si usa: QR/codice e scelta del profilo disegnati sopra la
  pagina (prima `draw_yt_login` solo in draw_ms), Cerchio annulla, profilo con su/giu'/Croce; ad accesso fatto la
  scheda YouTube Music si riapre (libreria). `mu_ytl_prev_`.
- Spotify: "this build has no Spot5 engine (third_party/spot5 missing from the sources)". Gia' annotato nelle
  sessioni precedenti: third_party/spot5 (cspot, bell, servizio PS Play) NON e' negli zip dei sorgenti dalla b46 e
  third_party/prebuilt/spot5/*.a sono archivi vuoti da 8 B. Origine: abhi245y/spot5 (su feelfreelinux/philippe44
  cspot). Da ricostruire: sorgenti + generated protobuf + mbedtls_ps5_config.h + lo strato psplay_spotify (servizio
  Spotify Connect -> audio PS Play), poi tools/spot5/build_spot5_core.sh e build_spot5_svc.sh.
- Supabase: connettore collegato ma i suoi strumenti non sono arrivati in questa chat; script SQL da eseguire con
  username INSIDEMATRIXDEV.

## 15. Verso la b99: YouTube Music con account separato, motore Spotify (in corso)
YouTube Music (compila, EXIT=0, 87 warning):
- Il login di PS Play e' quello dei televisori (client "YouTube on TV", youtube.com/o/oauth2/device/code): il token
  vale per le richieste TVHTML5, Google lo rifiuta per WEB_REMIX (YouTube Music web) e per la Data API.
- media_servers.hpp: `yt_bearer_from(file, cache, scadenza)` unica; `yt_bearer` (yt_auth.json) e `ytm_bearer`
  (ytm_auth.json, MAI l'account di YouTube), `ytm_sign_out`; `yt_device_login(..., music)` salva nell'account giusto;
  `yt_browse_tv(..., bearer)` con un altro token, senza il profilo brand.
- more_media.hpp: tutto YouTube Music usa ytm_bearer (10 punti). Riga Account (QR) + "Esci da YouTube Music".
  "Brani che ti piacciono": web (VLLM) -> client TV (VLLM con il token di YouTube Music) -> Data API, coi motivi nel log.
- psplay.cpp: `yt_login_start(true)` per YouTube Music (niente scelta del canale), `ytm:logout`.
Spotify (motore Spot5): IN CORSO, non ancora nella build.
- Causa della sparizione: il comando dello zip dei sorgenti includeva solo third_party/src/lz4gc, non
  third_party/spot5: ogni zip dalla b46 lo perdeva. Da ora lo zip include third_party/spot5.
- Copiato da abhi245y/spot5 2dc0c6c (14/10/2026, GPL-3.0-or-later) in third_party/spot5: cspot (con bell),
  generated (protobuf .pb.c), mbedtls_ps5_config.h, service/ (browser, cover, home, library, pairing, session),
  helper/mdns_helper.c (l'annuncio mDNS: il "riconoscimento" della console nell'app Spotify del telefono),
  upstream/ (LICENSE, THIRD_PARTY_NOTICES, VERSION).
- Da fare: mbedTLS 3.6.4 (Spot5 lo scarica in .deps/src; lo script di PS Play cerca 3.6.6 in
  third_party/prospero-win-host/...); compat/ per compilare service/ fuori da Spot5 (core/settings, save_file,
  platform); lo strato psplay_spotify.cpp con l'interfaccia di psplay/spotify.hpp (list(node): guida
  all'abbinamento, Home, Libreria, playlist, brani; sp:open:<uri> riproduce con l'audio di cspot); il payload
  dell'abbinamento (mdns_helper) inviato alla 9021; build_spot5_core.sh e build_spot5_svc.sh; collegamento all'eboot.

## Da sapere (dai log, non ancora corretto)
- Controller "taken by the system" e mai restituito 4 s dopo l'avvio di bckscan (08:58:21) e 20 s dopo l'invio di
  ShadowMountPlus (08:42:52): correlazione con i payload elevati, da riprodurre con i log.
- Crash della console dopo le 08:59 (nessun rapporto di PS Play: a livello di sistema).
- cheat_engine.log 15 MB e in crescita (psplay-cheats scrive di continuo).
- La notifica "PS Play filehost scanner - Service started" compare a ogni avvio di bckscan (una volta per sessione).

## Verifica fatta
Controllo di sintassi (compilatore PS5): EXIT=0, 87 warning (tutti vecchi), anche dopo i trucchi. pplogd compilato e provato sulla console
(elenco e lettura dei log).
