# PS Play 1.005 RC build 106 - handoff

## Build 106 (12/11/2026)
- eboot.bin 115125501 B, MD5 1cfadd858dbb22bf590acbad28383049 ("1.005 RC build 106"); contentVersion 01.106.000
- PSPL47000_v1005RC_build106.zip (= PSPL47000.zip della release) 116996105 B, SHA-256
  c84244204ff98eada063148d3cfa160bfee15a0cf495fafcfe24638eb7672a49
- PSPL47000.ffpkg 229834752 B, MD5 376334c6dfec9d09ac6a4d6c3e71d05d, SHA-256
  bf919f7f030bd26bfa9cc09423d59b953aebac60a427163227dcfe55883d5775; ufs2_verify 0 errori.
- Novita': la vecchia PS Play (LAPY47000, codice delle build di prova fino alla 101) viene rimossa da sola.
  legacy_cleanup(), una volta, 20 s dopo l'avvio (dopo le condizioni), solo se l'app gira come PSPL47000: se
  /user/app/LAPY47000 esiste e game_title("LAPY47000") e' un titolo PS Play (sulla console di prova: "PS Play 3.0")
  -> cancella /data/homebrew/LAPY47000*.ffpkg* (anche .bak/.part), smonta /user/app/LAPY47000 (MNT_FORCE) e
  disinstalla con sceAppInstUtilAppUnInstall (come "Disinstalla" di un gioco); se LAPY47000 non e' registrata cancella
  solo i file LAPY47000_b*; se e' registrata con un altro titolo (un gioco convertito da PKG Matrix: LAPY + cifre del
  codice originale) non tocca niente. Aggiornamento dall'app e dal pannello: le immagini LAPY47000* vengono CANCELLATE
  (prima .bak); la PSPL47000 precedente resta .bak per "Torna alla versione precedente".
  Nota: /user/appmeta/LAPY47000/param.json non esiste sulla console di prova (per questo il controllo usa il titolo).
- Pubblicazione (pub106.sh): repository commit 64e78f2, pre-release v1.005-beta-build106 (digest = SHA-256 attese),
  la 105 ha "Superseded by build 106"; catalogo: PR #1275 unita dal bot -> record 106.
- Console di prova: ha ancora la build 104 (PSPL47000.ffpkg) e la build 100 (LAPY47000_b100.ffpkg, registrata come
  LAPY47000 "PS Play 3.0"). Prova: Info app -> aggiorna alla 106 -> esci e riapri -> dopo ~20 s la vecchia sparisce.


## Build 105 (12/11/2026)
- eboot.bin 115123069 B, MD5 d8fa7e59788c3b7b474a960f5a688de1 ("1.005 RC build 105"); contentVersion 01.105.000
- PSPL47000_v1005RC_build105.zip (= PSPL47000.zip della release) 116995264 B, SHA-256
  1937ce67434f53110f5cadc36151ca8e791241a02a243019b63f91532c8dfa85
- PSPL47000.ffpkg 229834752 B, MD5 ac6d63da5d662211881abf7649c2a6a8, SHA-256
  ac3b83cc52d7c56592df0bc6690b3d0e28fd453d583b182a23e580ff5d0d45ca; ufs2_verify 0 errori.
- Novita': (1) icone delle sezioni delle impostazioni nell'ordine delle sezioni (draw_set_glyph: kSetIc[10] =
  appinfo, general, custom, video, audio, network, accounts, content, system, storage; kDrawn per i disegni di riserva,
  nuovi casi 7 persona e 9 cartella); nuova icona assets/sysicons/settings/content.png (incorporata nell'eboot,
  estratta in appassets all'avvio). (2) Le impostazioni seguono l'accento: kTeal = accent_or(0x12c2a3) (Auto = il
  teal di prima), kTealL = mix con il bianco 0.45, fondo dell'icona attiva = mix con il nero 0.72, testo sulla
  pastiglia scuro o bianco per luminanza (> 0.5 scuro). (3) Inferno: inf_color 5 = "Accento" (nuovo predefinito,
  th_default); inf_color_idx(): il piu' vicino dei 5 fuochi per tinta (rosso <15 o >=320, arancio <65, verde <176,
  blu <232, viola il resto; saturazione < 0.25, Auto, argento, nero = arancio); inf_pal e inf_tex lo usano.
- Pubblicazione (pub105.sh, eseguito): repository PS-PLAY-3.0 commit 500b0fb (il primo push era fallito per un DNS
  del telefono: rilanciato), pre-release v1.005-beta-build105 (ffpkg + zip, digest = SHA-256 attese), la 104 ha
  "Superseded by build 105"; catalogo: PR #1274 (ramo update-PSPL47000-b105) unita dal bot alle 17:59 -> record 105.
- Console: ha la build 104 (PSPL47000.ffpkg) + LAPY47000_b100.ffpkg. Prova dell'aggiornamento dall'app: Impostazioni >
  Info app -> versione 105 disponibile -> X -> download -> installazione (la 104 diventa PSPL47000.ffpkg.bak e anche
  LAPY47000_b100.ffpkg va in .bak) -> uscire da PS Play e riaprirlo.


## Build 104 (12/11/2026)
- eboot.bin 115121789 B, MD5 f1f9c9ad969277b48a21b0b1fc6f5455 ("1.005 RC build 104")
- PSPL47000_v1005RC_build104.zip (= PSPL47000.zip della release) 116991480 B, SHA-256
  5d5b355f7f3cc69e58d64172492b6cf2cef0c60a76b24262e1b12a668568201f
- PSPL47000.ffpkg 229834752 B, MD5 0c9f3ef43eb102cdd8a441533c916e92, SHA-256
  cbe61503983ed79197ac9fa183b8e302ecd812c17242abb1360351ce3ea88043; ufs2_verify 0 errori.
- contentVersion 01.104.000: tools/bump_build.sh ora lo porta a 01.<build>.000 a ogni build (gli store lo vogliono
  crescente).
- Contiene: build 103 + aggiornamento automatico riscritto (vedi sotto "DOPO LA BUILD 103").
- Pubblicazione: preparata sul telefono (~/ppstage/incoming: b104app_*, b104ff_*, relnotes_b104.md,
  PSPL47000_b104.json, pub104.sh). pub104.sh verifica le SHA-256, aggiorna PSPL47000/ in PS-PLAY-3.0, crea la
  pre-release v1.005-beta-build104 (ffpkg + zip), mette "Superseded by build 104" nella 103, aggiorna apps/PSPL47000.json
  nella PR #1262 (versione, artifact_url, sha256). ESEGUITO (12/11): repository PS-PLAY-3.0 commit e2d0e8b (PSPL47000/
  della build 104, eboot.bin LFS 115121789 B), pre-release v1.005-beta-build104 con PSPL47000.ffpkg e PSPL47000.zip
  (digest GitHub = SHA-256 attese), la 103 ha "Superseded by build 104".
- Catalogo Prospero Store / homebrew.page: la PR #1262 (build 103) era gia' stata unita da darkxex il 12/11 alle 00:43,
  quindi PS Play E' NEL CATALOGO; l'aggiornamento alla 104 e' la PR #1272 (ramo update-PSPL47000-b104 creato dal main
  del catalogo), unita dal bot ps5-catalog-bot in un minuto: record con version 1.005-beta-build104, sha256 5d5b...201f,
  icon_url fissato al tag v1.005-beta-build104. Per le prossime release il catalogo propone da solo l'aggiornamento ogni
  giorno (pre-release comprese) se: lo zip si chiama sempre PSPL47000.zip, contentVersion sale (bump_build.sh lo fa).
  Il vecchio ramo add-PSPL47000 del fork ha un commit in piu' (a6d45cb) mai usato: si puo' cancellare.
- CONSOLE (12/11): build 104 INSTALLATA. /data/homebrew/PSPL47000.ffpkg (229834752 B, SHA-256 verificata riscaricandolo),
  copiato via FTP: zftpd.elf (~/ppstage sul telefono) mandato al loader 9021 apre l'FTP sulla porta 2120 (senza
  password, fino al riavvio). ShadowMountPlus (log /data/shadowmount/debug.log, scansione ogni ~16 s, modalita'
  "optimized": monta l'immagine all'avvio dell'app, poi la smonta) ha registrato "PS Play 3.0 (PSPL47000)".
  La vecchia LAPY47000_b100.ffpkg resta come riserva (codice diverso, nessun conflitto): da togliere dopo la prova.
  /system_ex/app/PSPL47000 era una cartella vuota rimasta da prima (nessuna app vecchia).
  PROBLEMA della build 100: /upload/fs del pannello non rispondeva (nemmeno con un file di pochi byte; l'elenco /api/fs
  si'): da verificare sulla 104. Lo stato /api/update/status della 100 dava image -1 perche' cercava LAPY47000.ffpkg
  e il file si chiamava LAPY47000_b100.ffpkg.


## Build 103 (12/11/2026)
- eboot.bin 115115165 B, MD5 0ed62e069f1e332527af81363eab786b ("v1.005 RC build 103")
- PSPL47000_v1005RC_build103.zip 116985318 B, MD5 33c4ddef78e2f444ce04ed3f840ea869
- PSPL47000.ffpkg 229834752 B, MD5 37ea6b035ea16b75bc7458482b70f74c, SHA-256
  381d09b44d4789a881bdc4c6e594fa6730d7206d8bc58d6b0809aa3a425174bc; titolo PSPL47000; ufs2_verify 0 errori.
- Contiene: build 102 + la schermata delle condizioni all'avvio (kTermsVersion 1; vedi sotto "DOPO LA BUILD 102").
- GitHub MounirHero/PS-PLAY-3.0: commit 804c8b1 (cartella PSPL47000/ della build 103); pre-release v1.005-beta-build103
  "PS Play 1.005 beta (build 103)" con PSPL47000.ffpkg (verificata: 229834752 B, scaricabile). La pre-release
  v1.005-beta-build102 e il suo tag sono stati ELIMINATI (decisione dell'utente): l'unica release pubblica e' la build 103.
- Non ancora provata sulla console (l'utente e' fuori casa).
- DOPO LA BUILD 103 (sorgenti, per la build 104): aggiornamento automatico da GitHub riscritto (check_github_update,
  download_github_update, install_update_image; upd_pending_). Era rotto in 4 punti: (1) repository PS-PLAY-App ->
  ora MounirHero/PS-PLAY-3.0 (config/update_repo.txt lo cambia ancora); (2) /releases/latest esclude le pre-release
  (le beta lo sono) -> ora /releases?per_page=5, la prima non bozza; (3) confronto senza la build (PSPLAY_VERSION e'
  "1.005 RC") -> ora PSPLAY_VERSION + " build " + PSPLAY_BUILD; (4) il tag "v1.005-..." iniziava con una lettera,
  letta come 0 da ver_newer: nessun tag risultava mai piu' nuovo -> ora il confronto parte dalla prima cifra del tag.
  File: .ffpkg se esiste /data/homebrew/PSPL47000.ffpkg o LAPY47000.ffpkg (installazione a immagine), altrimenti lo .zip
  della cartella (solo scaricato, con la nota di sostituire la cartella o aggiornare dallo store). A download finito
  l'.ffpkg va in /data/homebrew/PSPL47000.ffpkg.part (rinomina, o copia se la cartella dei download e' su un altro disco),
  poi PSPL47000*.ffpkg e LAPY47000*.ffpkg -> .bak, poi .part -> PSPL47000.ffpkg; nota "esci e riapri". Provato su una
  risposta GitHub ricostruita: build 102 -> aggiornamento trovato; 103 e 104 -> nessuno; bozze saltate.
  Chi ha la build 103: il controllo automatico non trova la 104 (era rotto): aggiornare dal pannello web (Aggiorna).
- Sito di Social (repo MounirHero/psplay-social, commit a173226, online e verificato): interfaccia tutta in inglese
  (app.js, index.html, manifest; date en-GB a 24 ore; lang="en"; regole con le stesse frasi inglesi della console;
  "Keep web panel alive" come nella console; service worker cache pss-v2). Il database Supabase non aveva testi
  italiani (funzioni senza messaggi italiani, notifiche con codici, stanza di sistema "private chat").
- Prospero Store / homebrew.page (catalogo darkxex/ps5-homebrew-catalog): PR #1262 "Add PS Play 3.0 (PSPL47000)" dal
  fork MounirHero/ps5-homebrew-catalog, ramo add-PSPL47000, file apps/PSPL47000.json (categoria utilities, licenza
  Unlicensed, versione 1.005-beta-build103). Il catalogo accetta SOLO uno .zip con la cartella <TITLEID>/ al primo
  livello (niente .ffpkg): la release v1.005-beta-build103 ha anche PSPL47000.zip (= PSPL47000_v1005RC_build103.zip,
  116985318 B, SHA-256 8c53a2d9d341d88c815721c4290bc30f5835dbf3ff50ef6baa46947fe2f18e18), con sce_module/libc.prx
  dentro (decisione dell'utente). Controlli automatici tutti passati; in attesa della revisione di darkxex. Per ogni
  nuova release: alzare contentVersion in PSPL47000/sce_sys/param.json (oggi 01.032.000) e allegare di nuovo lo zip.
  Da fare (proposto): PS Play installato come cartella dallo store non deve creare un secondo PSPL47000.ffpkg con
  l'aggiornamento dal pannello (due app con lo stesso codice).


## Build 102 (12/11/2026)
- eboot.bin 115104253 B, MD5 1b506ea684a427f010e02662a7035e98 ("v1.005 RC build 102"; pannello: pp_version.h "1.005 RC build 102")
- PSPL47000_v1005RC_build102.zip 116981770 B, MD5 7a86c4e1c6fd65aa3a206f00d2723d95
- PSPL47000.ffpkg 229834752 B, MD5 550867f43dffebcca98fd2980d20d3f3 - titolo PSPL47000 (UN SOLO ID: cartella, immagine e
  titolo); mkffpkg dist/PSPL47000 PSPL47000.ffpkg --title-id PSPL47000; ufs2_verify: 21 file, 0 errori (param.json
  identico alla cartella).
- Contiene: build 101 + cataloghi dello Shop dal pannello web (Altro > Cataloghi dello Shop, /api/catalogs*), comandi
  vocali corretti e ampliati, allineamento a PSPL47000 (aggiornamento dal pannello, versione precedente, ppremount).
- GitHub MounirHero/PS-PLAY-3.0: commit a72cb0d - cartella PSPL47000/ della build 102 (eboot.bin con Git LFS, oggetto
  dda853dfaf; sce_module/libc.prx escluso da .gitignore) e il nuovo README (approvato dall'utente).
- Passaggio sulla console (una volta, da LAPY47000): vedi sotto "UN SOLO ID, PSPL47000".


## Build 101 (11/11/2026)
- eboot.bin 115089693 B, MD5 3ad1932236cd5f636e4d0a539a8f75f1 ("v1.005 RC build 101"; pannello web: pp_version.h "1.005 RC build 101")
- PSPL47000_v1005RC_build101.zip 116973047 B, MD5 c40f282b0b996579a002870ef8d4de7f
- LAPY47000_b101.ffpkg 229834752 B, MD5 f0f9cc8d5bef05ab12ac47e6a76f76e0 (ufs2_verify: 21 file, diverso solo sce_sys/param.json, atteso)
- Contiene: Spotify con il motore (libspot5svc.a + libspot5core.a), impostazioni in 9 sezioni con lo stile D, Account con ogni
  servizio, sezione Contenuti, 3 opzioni dei temi, pannello web con la barra corretta, YouTube Music (yt:v: e Data API),
  miniature NASA leggere, spazio libero, Social (sessione revocata e logout locale), "La tua PS5", ultimo gioco, spunte,
  silenzia / elimina per me, moderazione senza traccia, impostazioni 140-143 (tabella a 160).
- Problemi risolti durante la build: (1) tools/check_settings.py - la sottopagina 1002 "Account e chiavi" e' ritirata
  ({-1}: le sue righe sono nella sezione Account) e il verificatore accetta una sottopagina VUOTA non raggiungibile;
  (2) collegamento: civetweb (libspot5core.a, set_uid_option) chiama setgid, assente in libkernel della PS5 ->
  sostituto in psplay_spotify.cpp (risponde -1). Controllo completo dei simboli delle librerie Spotify: 0 mancanti.
- DOPO LA BUILD 101 (sorgenti, per la build 102): UN SOLO ID, PSPL47000 (decisione dell'utente). L'immagine si chiama
  PSPL47000.ffpkg e mantiene il param.json della cartella: mkffpkg dist/PSPL47000 PSPL47000.ffpkg --title-id PSPL47000
  (ufs2_verify deve dare 0 differenze). Aggiornamento dal pannello (pp_webui.c): riceve PSPL47000.ffpkg.part, mette da
  parte come .bak ogni PSPL47000*.ffpkg E ogni LAPY47000*.ffpkg (il nome vecchio: una sola immagine resta montabile),
  poi PSPL47000.ffpkg; /api/update/status legge PSPL47000 (o LAPY47000 finche' non c'e' il nuovo). "Torna alla versione
  precedente" (riga 131): scambia PSPL47000.ffpkg con il .bak, oppure (primo aggiornamento al nome nuovo) rimette
  LAPY47000.ffpkg al suo posto e sposta PSPL47000.ffpkg in .bak. is_ps_play_id e la protezione dalla disinstallazione
  accettano ancora entrambi gli ID; la conversione "LAPY + cifre" per gli ALTRI giochi non c'entra ed e' invariata.
  tools/ppremount: TID PSPL47000. Repository PS-PLAY-3.0: cartella PSPL47000/ (commit ad855b6), README senza LAPY.
  Passaggio sulla console (una volta): togliere l'eventuale vecchia installazione a cartella PSPL47000, mettere
  PSPL47000.ffpkg in /data/homebrew, spostare LAPY47000.ffpkg in LAPY47000.ffpkg.bak, riaprire PS Play.
- Comandi vocali (sorgenti, per la build 102), in voice_more: (1) "apri Spotify" usava il tipo "spot" (nessun servizio):
  ora "spotify"; (2) il controllo di "youtube" intercettava "youtube music": ora lo esclude, e YouTube Music si
  raggiunge; (3) ricerche nei servizi prima della ricerca generica dell'app: YouTube Music (ytms), Plex, radio, podcast
  (pod), manga (mg) aprono il servizio su <prefisso>:q:<testo> (lo stesso nodo della loro ricerca); Spotify si apre e
  dice che la ricerca si fa dal telefono (il motore Spot5 non ha ricerca); (4) aperture nuove: PS Play Social (social,
  amici, chat), Android Link, videocamere, account; "matrix" apre PKG (PKG Matrix). Jellyfin e Audiobookshelf solo
  apertura (la tabella vocale usa tipi generici diversi da quelli dei loro prefissi).
- README per PS-PLAY-3.0 (proposta, non ancora pubblicata): README_PS-PLAY-3.0_proposta_v2.md - limiti di Social dal
  server (app_limits: 4 MB a file; 10 condivisioni e 20 MB al giorno; 30 MB per utente; 1 ogni 120 s; 50 MB e 5 fissati
  per stanza; 50 download al giorno; 30 giorni), tipi condivisibili: save, cheats, theme, settings, screenshot.
- Cataloghi dello Shop dal pannello web (sorgenti, per la build 102): pp_webui.c GET /api/catalogs (elenco dei .json in
  /data/ps_play/catalogs), PUT /api/catalogs/upload?name= (in .incoming/<name>.part: handle_upload risponde da solo),
  POST /api/catalogs/commit?name= (controlli: nome [A-Za-z0-9._-] che finisce in .json, al massimo 64 MB, contenuto che
  inizia con { o [; poi nella cartella e risponde con l'esito), POST /api/catalogs/delete?name=. Dopo ogni cambio
  pp_wb_cmd("shopreload") (il comando esisteva gia': shop_mem_.clear() + load_shop_catalogs()). Pannello: Altro >
  "Cataloghi dello Shop" (pagina cataloghi: elenco, carica piu' file, elimina). webui_panel4.h rigenerato.
- DOPO LA BUILD 102 (sorgenti, per la prossima build): schermata delle condizioni all'avvio (psplay.cpp: kTermsVersion = 1,
  terms_open_, terms_update, terms_build, draw_terms). Compare dopo la preparazione delle risorse e PRIMA di tutto il resto,
  quick setup compreso, finche' /data/ps_play/config/terms_accepted.txt non contiene una versione >= kTermsVersion
  (alzare kTermsVersion quando il testo cambia: tutti la rivedono una volta). Sezioni: PS Play (nessuna affiliazione con
  Sony, nessuna garanzia, beta), cataloghi/download/contenuti (disclaimer), PS Play Social (le 9 regole con psplay::L,
  le stesse di Social > Regole, piu' i limiti di condivisione), servizi online e account, privacy, accettazione. Croce
  accetta solo dopo aver letto fino in fondo (terms_read_); Cerchio due volte entro 4 s chiude PS Play
  (hui::sys::quit_request). Scorrimento: frecce (anche tenute), L1/R1, L2/R2, levette (positivo = giu').
  Anteprime: anteprima_condizioni_inizio.png e anteprima_condizioni_fine.png.
- Ricorda: tools/gen_webui_panel.py vuole la cartella del progetto come argomento (python3 tools/gen_webui_panel.py .).
- Installazione: /api/update/relaunch NON rimonta l'immagine (LoadExec); serve un'uscita vera da PS Play e una nuova
  apertura, o il rimontaggio di ShadowMount (vedi sotto, build 100).
- DA PROVARE sulla console: Spotify (abbinamento dal telefono, Premium), le impostazioni (stile D, 9 sezioni), Account,
  i temi, YouTube Music, la barra del pannello web.


## Build 100 (11/11/2026)
- eboot.bin 113115309 B, MD5 23eddbd3c302d63a0d70ede9445a3f48 (stringa "1.005 RC build 100"; pannello web: pp_version.h "1.005 RC build 100")
- PSPL47000_v1005RC_build100.zip 115987406 B, MD5 e068ea0c0fe822f3d06686ef03f5205f
- LAPY47000_b100.ffpkg 227606528 B, MD5 bbe625e871b654946d77fff93000e1d8 (ufs2_verify: 21 file, diverso solo sce_sys/param.json, atteso)
- Installazione (11/11 sera): immagine caricata con /api/update/ffpkg (OK, 227606528 B), ma /api/update/relaunch NON la
  applica: usa sceSystemServiceLoadExec("/app0/eboot.bin"), che ricarica l'eseguibile nello stesso contenitore dell'app
  (stesso /app0, immagine vecchia montata). Anche un'uscita vera (Home: Cerchio + Croce via /api/pad) seguita da avvio
  con pplaunch2 ha riportato la build 99: ShadowMountPlus tiene l'immagine gia' montata. tools/ppremount (payload:
  smonta, aspetta la scansione, avvia) non ha trovato montaggi con "LAPY47000" nel nome (getfsstat): ShadowMount usa
  altri punti di montaggio. Poi la console e' risultata in build 100 (sessione delle 20:01), con /api/update/status
  image -1 e backup -1 (nessun file in /data/homebrew: immagine spostata?). DA FARE: un aggiornamento che funzioni da
  solo (capire dove monta ShadowMountPlus e come forzare il rimontaggio, oppure installare in una cartella diversa).
- Social: la sessione della console era stata REVOCATA dal logout del sito (POST /auth/v1/logout senza scope = tutte le
  sessioni). Sito corretto (scope=local, commit 3dffbfa). Console (sorgenti, per la build 101): sign_out con
  scope=local; refresh() che, se il server dice token inesistente/non valido (400/401/403 + refresh_token_not_found,
  Invalid Refresh Token, invalid_grant, session_not_found), cancella la sessione locale e mostra l'accesso (prima
  restava "collegata" e ogni richiesta falliva). La build 100 sulla console richiede: Social > Profilo > Esci, poi accesso.
- Dopo la build 100 (sorgenti, per la build 101):
  * Pannello web: la barra in basso non funzionava nella build 100 (link #/giochi non riconosciuti dal router); la
    correzione e' in webui/panel4/index.html e src/ppcore/webui_panel4.h e' rigenerato (tools/gen_webui_panel.py):
    rigenerarlo SEMPRE prima della build.
  * YouTube Music: le voci della libreria prese dal client TV (yt:v:<id> senza "ytm:") aprivano una pagina
    sconosciuta ("unknown node", log 11/11 20:17) e non suonavano: ytm_list ora passa yt:v: a yt_player.
  * Spotify (in corso): recuperati dal repository originale Spot5 (src/, commit 2dc0c6c) model.hpp, style.hpp,
    config.hpp/.cpp, player.hpp/.cpp, resampler.hpp, controller.cpp (logica: accesso salvato o accoppiamento, sessione
    con 3 tentativi, pump ogni 200 ms, musica in arrivo in pausa dopo l'accoppiamento) e assets/x509_bundle.bin (copie in
    /tmp/spot5_up, da spostare in third_party/spot5/app_src); platform/ps5/system.hpp e' quello di PS Play (stesso
    framework hui). mdns-helper.elf compilato (payload SDK, mdnssvc di bell, -lpthread). Da fare: psplay_spotify.cpp
    (motore + list(node) + azioni), config con /data/ps_play/spotify, libspot5svc.a con la stessa ridenominazione
    mbedtls -> s5_ del motore, collegamento nella build, prova sulla console (Spotify Premium richiesto da cspot).
  * Pannello: contenuti dell'app (catalogo Xbox Cloud, shop, musica, YouTube Music, registrazioni) - da fare con un
    ponte generico /api/ms/list?kind=&node= sulle stesse funzioni list() della console.
- Lavoro per la build 101 (sorgenti, compilano: EXIT=0, 87 warning, nessuno nuovo):
  * Spotify: MOTORE INCLUSO. third_party/spot5/psplay_spotify.cpp (un thread motore che possiede Session e Pairing di
    Spot5; la tile legge istantanee e mette comandi in coda) + psplay_spotify.hpp (stessa interfaccia + act()).
    tools/spot5/build_spot5_svc.sh -> third_party/prebuilt/spot5/libspot5svc.a (9 oggetti: config, player, session,
    pairing, browser, home, library, psplay_spotify, blobs con mdns-helper.elf e x509_bundle.bin, scritti all'avvio in
    /data/ps_play/spotify). Il Makefile collegava gia' libspot5svc.a (prima vuota) e libspot5core.a. Controllo dei
    simboli: i non risolti sono solo libc/libc++ e hui::sys::log/sleep_us (in system.cpp.o); 0 doppioni forti con i
    1059 oggetti dell'app. Pagine: "" (in riproduzione, Pausa/Riproduci, Avanti, Indietro, Home, La tua libreria, Esci),
    sp:home, sp:lib, sp:page:<uri> (Riproduci tutto, Casuale, brani). Comandi sp:act:* eseguiti da un aggancio in
    psplay.cpp (thread + ricarica della pagina, senza pagina nuova). Primo uso: Spotify sul telefono -> dispositivi ->
    "PS Play" (helper alla 9021); poi l'accesso salvato. Serve Spotify Premium. DA PROVARE sulla console.
  * Impostazioni riorganizzate (9 sezioni, kSetGroups 9, kSecStorage 8): 0 Generale (+ Notifiche), 1 Aspetto,
    2 Riproduzione, 3 Audio, 4 Dispositivi, 5 Account (118 YouTube, 119 YouTube Music, 120 Spotify, 121 Social, 58 debrid,
    78 AcoustID, 79 RetroAchievements, 1027 "Impostazioni Social", 112 "Tutti gli altri servizi" = acc_list: ogni servizio
    del registro con accesso / uscita), 6 Contenuti (Download, Sottocartella Shop, Trucchi, Notizie della scena),
    7 Sistema, 8 Memoria (draw_storage_overview e il controllo dello spazio usano kSecStorage). La sottopagina 1002
    (Account e chiavi) non e' piu' in una sezione: le sue righe sono in Account. Le scorciatoie a Personalizzazione aprono
    Aspetto (1). Riga 108 in Accessibilita'. Verificato: nessuna voce persa. Anteprima: anteprima_impostazioni_b101_v2.png.
  * Pagina Impostazioni ridisegnata, "stile D" (scelto dall'utente: stile_D_account.png, stile_D_generale.png): i
    componenti e la palette di Social C / del boilerplate PacBrew. Solo il disegno (draw_settings), comandi e geometria
    della navigazione invariati: fondo verde petrolio sfumato (trasparente sotto la barra in alto, sopra lo sfondo),
    colonna delle sezioni in un pannello con la sezione attiva come pillola #12c2a3 (piu' tenue con il fuoco sulle
    righe) e le icone in riquadri; titolo Bebas 70 + descrizione della sezione (kDesc) o il percorso nelle sottopagine;
    ogni riga una scheda (#111f26), la selezionata #0c4038 con contorno bianco; valori in #7fe6d3 che diventano il
    selettore < > solo sulla riga selezionata; interruttori #12c2a3 / #28394a, "Si/No" solo sulla riga selezionata.
    I controlli della pagina usano il verde acqua fisso (non piu' il colore d'accento del tema). Righe da y 290.
  * Temi della home: 3 opzioni per ogni tema (Impostazioni tema): Oscuramento dello sfondo, Tinta dello sfondo
    (colore d'accento), Bordi scuri - in draw_wallpaper (ora involucro di draw_wallpaper_base).
  * Foto/sfondi online lenti: le miniature APOD erano la foto intera (1-4 MB): ora wsrv.nl 480 px (~30 KB).
  * YouTube Music: Data API saltata per la sessione dopo "accessNotConfigured" (prima: rinnovo + secondo tentativo a ogni
    pagina della libreria, poi il client TV).
  * Spazio libero: statvfs con f_frsize 0 dava 0 MB (boot_prepare); ora f_bsize (sysdetect.hpp e pp_pkg_build.c).
- Contenuto: build 99 + tutto il lavoro delle sezioni 16 e 17 (impostazioni nuove, nome della console in rete, Social come sul
  sito: silenzia, elimina per me, spunte, ultimo gioco degli amici, moderazione senza traccia, "La tua PS5", tabella delle
  impostazioni corretta a 160 righe).
- Da verificare sulla console: le impostazioni 117-143 (in particolare 140-143, prima scritte oltre la fine della tabella),
  Social (spunte, silenzia, elimina per me, moderazione), "La tua PS5" sul sito dopo l'accesso a Social, il gioco mostrato
  agli amici all'avvio. bckscan.elf non rigenerato: notify_scanner.txt (Impostazioni > Notifiche > scanner) da verificare.

# PS Play Native GL — handoff b98 (modifiche applicate, BUILD NON ANCORA FATTA)

PSPLAY_BUILD 97 → 98. La build parte solo su richiesta. Base: b97 (Android Link B, Miracast, Social C).
Diagnosi fatta sui log della console dell'11/11 letti con il nuovo payload `pplogd` (sotto).

## Build 99: FATTA (in installazione sulla console)
- `bump_build.sh 99`; `make app` (217 s) BUILD_EXIT=0. Contiene tutto il b98 + YouTube Music con account separato
  (sezione 15: ytm_auth.json, riga Account con QR proprio, "Esci da YouTube Music", libreria via client TV).
- eboot.bin 112890061 B, MD5 4b6d0dc18f9a720ef01cf911b21ca412
- PSPL47000_v1005RC_build99.zip 115885461 B, MD5 7812bec71ed2132d0cba4b62a369d5f9
- LAPY47000_b99.ffpkg 227344384 B, MD5 dcc9270f9ceb8f6a3ffc5576547f6927; ufs2_verify: diverso solo param.json (atteso).
- Spotify: libspot5core.a COMPILATO (tools/spot5/build_spot5_core.sh con mbedTLS 3.6.4 in .deps/src: 164 oggetti,
  1234 simboli mbedTLS rinominati s5_*, fail=0, 4835188 B) ma non ancora usato: lo strato di servizio e il
  collegamento mancano (sezione 15), quindi la tile Spotify mostra ancora l'avviso. Il linker prende da un archivio
  solo gli oggetti usati (--start-group senza --whole-archive): l'eboot non cambia.
- Dipendenze dello strato di servizio di Spot5 da ricreare in third_party/spot5/compat: platform/ps5/system.hpp,
  app/config.hpp, screens/model.hpp (+ style.hpp ridotto: model -> style -> gfx/ui di Spot5), audio/player.*
  (+ resampler, stream_ring; uscita audio della console); cover.cpp non serve (copertine di PS Play).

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

## 16. Impostazioni (b100, nei sorgenti, NON ancora buildato) - compila: EXIT=0, 87 warning
Un turno si era interrotto a meta': verificato riga per riga, compila, ogni impostazione ha chi la legge.
- File unico /data/ps_play/config/settings_b100.txt (b100_load/save/apply/changed). Righe nuove 117-141:
  117 Cerca nelle impostazioni (tastiera 271, sottopagina dei risultati) | 118-121 Account: YouTube, YouTube Music
  (QR del proprio account), Spotify, Social | 122-127 Ricevitori on/off (spegnerne uno lo ferma subito; DLNA via
  dmr::enabled) | 128-130 + 139 Notifiche: Social, download, scanner (bckscan legge config/notify_scanner.txt;
  bckscan.elf e bckscan_blob.c rigenerati), richieste d'amicizia | 131 Torna alla versione precedente (scambia
  LAPY47000.ffpkg con .bak, Croce due volte, poi riavvio) | 132-134 Recenti: fotogrammi degli stream, elementi
  conservati 50/100/200/500, svuota | 135-136 Trucchi: database ogni settimana, solo la mia versione | 137 Log
  dettagliati (log::set_verbose) | 138 Mostra quando sono online | 140 Nome della console in rete | 141 Messaggi
  privati da (Amici / Nessuno).
- Sottopagine nuove: Ricevitori (1023), Notifiche (1024), Recenti (1025), Trucchi (1026), Social (1027),
  risultati di ricerca (1028); Account e chiavi con YouTube, YouTube Music, Spotify, Social.
- Doppioni: gia' risolti nei gruppi (le righe ripetute restano solo nella tabella per non spostare gli indici; la
  ricerca le esclude).
- Server dei log: /api/logs?p=<nome>&kb=N (fino a 4 MB): pplogd non serve piu'.
- Nome in rete: psplay/netname.hpp (net_name(), da config/net_name.txt, max 40, sicuro per XML, default
  "PS5 (PS Play)") in dmr.hpp, webpanel.cpp (descrizione UPnP), plex.hpp, DIAL di YouTube Cast, colonna DLNA;
  bridge: miracast.c e airplay.c leggono lo stesso file all'avvio (pp_load_net_name). ppcast.elf ricompilato
  (29416296 B) in assets/payloads. Cambiarlo ferma i ricevitori (ripartono col nome nuovo sulla pagina DLNA).
- Social: SERVER da eseguire: docs/social/supabase_social_b100.sql (profiles.dm_from, set_dm_from, dm_open che
  rispetta "nessuno"). Client: social::set_dm_from, riga 141.
- Ancora da fare: coda di moderazione (tabella reports: i moderatori leggono e chiudono; serve la schermata),
  motore Spotify (sezione 15), poi build 100.

## 17. PS Play Social sul web + server (applicato con il connettore Supabase, progetto pqqzrlanoasnpivmniiz)
Sito: https://social.insidematrixdev.com - repository privato MounirHero/psplay-social (Cloudflare Pages collegato al
repository: ogni push va online da solo, niente GitHub Actions). Statico, senza librerie: Supabase Auth + REST + RPC.
- Accesso e registrazione con le regole della console (nome 3-20 [A-Za-z0-9_], password >= 8, eta' >= 13, 16+ per
  chat/gruppi; email interna nome@users.psplay.app). Chat su room_messages / message_send (Social C): nomi, foto,
  risposte, reazioni (heart, star, up, laugh), utenti bloccati esclusi. Ricerca nei messaggi (ilike). Spunte di lettura.
  Dock: Chat (globale + private), Gruppi, Amici, Notifiche, Profilo, Moderazione. Silenzia chat, elimina per me,
  notifiche lette all'apertura, silenzia notifiche. Moderatori: tutte le stanze in sola lettura senza traccia
  (mod_rooms; nessun mark_read, nessuna spunta, nessuna iscrizione); le regole lo dichiarano.
- Migrazioni applicate: social_read_receipts (room_seen, set_read_receipts, profiles.read_receipts),
  social_dm_from (set_dm_from, profiles.dm_from, dm_open + "nessuno"), social_chat_prefs_mod_rooms (chat_prefs con RLS
  sulle proprie righe, set_notifs_muted, profiles.notifs_muted, mod_rooms), social_last_played (show_last_played,
  last_game_title/tid/at, set_show_last_played, set_last_played, friends_last_played). Tutte solo per authenticated.
- Ruolo di INSIDEMATRIXDEV: admin (verificato).
- PS Play (questi sorgenti): Impostazioni > Social riga 142 "Mostra agli amici a cosa sto giocando" (lp_on_, salvata
  in settings_b100.txt, set_show_last_played); gd_launch: se attiva e collegato, set_last_played(game_title(tid), tid)
  in background. La console va aggiornata anche nelle regole (riga sulla moderazione) e nella vecchia chat_since
  (aggancio profiles(username) rifiutato: due collegamenti messages-profiles) - da fare con la b100.
- "La tua PS5" sul sito (#console, icona PS5 in alto): user_consoles (RLS sulle proprie righe; nome 1-40, IPv4, porta)
  + console_register(nome, ip, porta) (migrazione social_user_consoles). "Apri il pannello" = http://IP:porta/ in una
  nuova scheda (un sito HTTPS non puo' incorporare ne' interrogare un indirizzo HTTP di casa: solo aprirlo). PS Play:
  console_reg_tick() (Home e altre pagine, ogni 5 s se collegato a Social) registra net_name() e WebPanel::local_ip()
  porta 2124 quando l'IP cambia e ogni 6 ore. Per provare subito: aggiunta a mano "PS5" 192.168.100.117:2124 per
  INSIDEMATRIXDEV (rimovibile dal sito).
- Lato console (psplay_social_c.inc, social.hpp, psplay.cpp), stesse funzioni del sito:
  * Silenzia / Elimina la chat per me: menu del messaggio (anche chat globale e private), Opzioni delle schede in
    Lobby e Stanze, azioni cmute:<chiave>:<0|1> e cclear:<chiave> (chiave "global" o id). Server: my_chat_prefs,
    chat_pref_set (stessa tabella chat_prefs del sito). Le chat eliminate per me spariscono finche' non arriva un
    messaggio nuovo; i loro messaggi fino a cleared restano nascosti. Le chat silenziate non fanno avvisi (psplay.cpp,
    avvisi dei messaggi privati: my_chat_prefs letto solo quando c'e' un messaggio nuovo).
  * Spunte: room_seen (ora restituisce anche username) nel caricamento della stanza; una spunta = inviato, due = visto
    (verde acqua: visto da tutti); nel menu del mio messaggio "Visto da: ...". Impostazioni > Social riga 143
    "Conferme di lettura" (rr_on_, set_read_receipts).
  * Ultimo gioco degli amici: friends_last_played in sc_load_base; riga dell'amico "Sta giocando a X, dalle 17:43"
    (3 ore) poi "Ultimo gioco: X, ieri alle 17:43" (sc_iso_epoch senza timegm + localtime_r).
  * Moderazione: Profilo > "Moderazione: tutte le stanze" (solo admin/mod) -> menu con mod_rooms -> la stanza si
    apre con ScChat.mod: niente mark_read, niente spunte, sc_activity_now non dice la stanza, Triangolo / risposta /
    condivisione bloccati, menu del messaggio solo con le azioni di moderazione; intestazione "Vista di moderazione".
  * Regole (social_ms.hpp + i18n_it.hpp): riga sulla lettura da parte dei moderatori.
  * CORRETTO: la tabella di disegno delle impostazioni era Row rows[140] e le righe 140-142 ci scrivevano oltre la
    fine (warning -Warray-bounds): ora rows[160], con le etichette e i valori di 140-143.
- Note di sicurezza (preesistenti): 85 funzioni SECURITY DEFINER eseguibili da anon (tutte controllano chi chiama);
  protezione password trapelate spenta (impostazione Auth).

## 18. Build 100: pannello web nuovo e Social della console
- Pannello web (concept C, "come la console"): webui/panel4/index.html (143 KB, logo ritagliato nel CSS, nessun dato
  dimostrativo), incorporato come WEBUI4_PANEL (tools/gen_webui_panel.py genera anche src/ppcore/webui_panel4.h).
  pp_webui.c: / /index.html /panel -> panel4; /panel3 -> il pannello b38-b42; /classic resta.
  Formati usati (verificati su pp_webui.c e sull'adattatore b38-b42): /api/status; /api/v2/get?k=games (pending finche'
  l'app non pubblica); icone /api/fs/get?path=/user/appmeta/<ID>/icon0.png, sfondo pic1.png poi pic0.png;
  /api/v2/cmd c=launch|ID, open|sezione, next, prev, vol|N, restart, reboot; /cmd c=pause, stop, seek&v=<delta>,
  send_payload&name=<path>, dl_pause/dl_resume&id; /api/now; /api/pad?mask; /api/kbd t=; /play?u=; /api/fs?path=;
  /api/fs/op op=mkdir|rename|delete|install|extract src dst; /upload/fs?dir=, /upload/payload, /upload/rom,
  /upload/file?dest=auto (corpo grezzo + X-Filename); /api/downloads (GET elenco, POST url&path),
  /api/downloads/remove id, /api/downloads/clear_finished; /magnet url=; /api/torrent/list e /search (letti al meglio);
  /api/update/status, PUT /api/update/ffpkg, /api/update/relaunch; /api/logs, ?p=&kb=, /logs.tar; /api/recent,
  /api/gallery/albums, /api/feeds (sezioni: dati se ci sono + "Apri sulla PS5").
- psplay.cpp, comando web open|: + alink (catalogo android), cloud (cloudgaming), pkg, torrent, dlna, recents (recenti),
  news, saves.
- Social della console: chat_since senza l'aggancio profiles(username) (il server lo rifiuta: due collegamenti
  messages-profiles; la chat di sb_fetch non si caricava) - i nomi con una richiesta profiles?id=in.(...).
  my_friends + friends_last_played: nella riga dell'amico "gioca a X, 40 min" (3 ore) poi "ultimo: X, 5 h fa"
  (tempo relativo, il server registra UTC). Regole: + la riga sulla moderazione (anche in italiano).
- Da fare sulla console (il sito le ha gia'): spunte di lettura, silenzia chat, elimina per me, stanze in sola lettura
  per i moderatori (mod_rooms), notifiche lette all'apertura.
- tools/bump_build.sh ignora l'argomento e aggiunge sempre 1 (per tornare indietro: modificare version.hpp e rilanciarlo).

## Da sapere (dai log, non ancora corretto)
- Controller "taken by the system" e mai restituito 4 s dopo l'avvio di bckscan (08:58:21) e 20 s dopo l'invio di
  ShadowMountPlus (08:42:52): correlazione con i payload elevati, da riprodurre con i log.
- Crash della console dopo le 08:59 (nessun rapporto di PS Play: a livello di sistema).
- cheat_engine.log 15 MB e in crescita (psplay-cheats scrive di continuo).
- La notifica "PS Play filehost scanner - Service started" compare a ogni avvio di bckscan (una volta per sessione).

## Verifica fatta
Controllo di sintassi (compilatore PS5): EXIT=0, 87 warning (tutti vecchi), anche dopo i trucchi. pplogd compilato e provato sulla console
(elenco e lettura dei log).
