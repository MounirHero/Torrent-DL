# PS Play Native GL — handoff b97

PSPLAY_BUILD 96 → 97 (`tools/bump_build.sh`). La build parte solo su richiesta. Base: b96 consegnata (Social C).
Server Supabase: le 7 parti di `supabase_social_c` sono già eseguite dall'utente (tutte OK); la b97 non cambia il server.

## 1. Android Link "B · Specchio" (scelto dall'utente) + la pillola comandi di A
Mockup approvati: `AndroidLink_B_*` (tre fasi) con la pillola di `AndroidLink_A3`. Nuovo file
`src/concepts/psplay_alink_b.inc` (incluso nella classe dopo il Social C): solo disegno e focus, la logica resta quella
di abbinamento (`ap_*`), libreria (`ab_*`) e sessione (`alink_*`).
- **Collega** (`ap_draw_b`, pagina kind 4 e sopra la scheda Telefono): titolo e 3 passi a sinistra; al centro il
  telefono disegnato con la schermata Debug wireless e la riga da toccare (passo 1: "Abbina dispositivo con codice",
  con la finestra del codice e IP:porta di abbinamento trovati; passo 2: "Indirizzo IP e porta"), con IP e porte
  VERI letti via mDNS; a destra la TV collegata ("stessa rete Wi-Fi"), lo stato, IP e porta, le 6 caselle del codice,
  "Abbina e collega" / "Salta" (passo 2: "Collega" / "Abbina di nuovo"), Quadrato = guida. Zone e tasti invariati.
  Corretto un bug vecchio: i passi usavano `›` (U+203A), che nessun font dell'app ha: sulla console appariva "?".
- **Scegli** (`ab_draw_b` + `ab_update_b`): a sinistra la Home del telefono (ora e data vere, griglia 4 colonne con
  le icone del Play Store dalla cache o le iniziali, nome sotto); a destra schede Giochi/App/Telefono, tipo, nome,
  descrizione (con l'ultima partita di quell'app), "Gioca sulla TV" / "Tasti mappati" / "Altro", tre numeri
  (spazio sul telefono, mappatura, batteria) e le **ultime partite sulla TV**. Focus: griglia (D-pad nelle 4
  direzioni; oltre la colonna destra si va ai pulsanti), pulsanti, lista delle partite (Croce la avvia).
  L2/R2 = due righe. Quadrato = cerca, Options = menu, L1/R1 = schede (come prima). La scheda "installa dalla PS5"
  resta una lista, nello stile B.
- **Cronologia delle sessioni**: `alink_end` aggiunge a `/data/ps_play/config/alink_history.txt` (una riga per app,
  la più recente in cima, max 10; non conta un avvio sotto i 20 s); `ab_load` la legge (`ab_hist_`).
- **Gioca** (`al_session_hud`, chiamato da `draw_alink`): al posto del riquadro in alto, la pillola in basso al centro
  (colori B): "Controllo" + Puntatore / Controller / Tasti mappati / Modifica (quella attiva in viola), gli fps
  (calcolati dal contatore dei fotogrammi della sonda), touchpad "tieni premuto: esci"; sopra, l'aiuto della
  modalità; in alto a destra il mini-telefono di B (modello, batteria con barra, rossa sotto il 15%). Stessi tempi di
  prima (7 s all'avvio, 4 s dopo un cambio di modalità). La riga tecnica dei fotogrammi ora compare solo quando il
  telefono non manda video.

## 2. Social C: correzioni trovate con l'anteprima sul PC + avvisi dei messaggi privati
- Il Bebas dell'app (107 glifi) non ha lettere accentate né `…`: titoli e nomi delle stanze passano da `sc_title()`
  (maiuscole anche Latin-1, accento disegnato sulla lettera base, kerning conservato, Montserrat per il resto,
  troncamento con "..."). Prima: "CHI C'E ADESSO", "NOVITA", nomi come "Città" senza accento e "HOMEBREW LA?".
- La freccia "altri amici" della Lobby: disegnata (U+203A non esiste nei font).
- Volti "in stanza" disegnati da sinistra a destra; filtri dei tipi al plurale; dimensioni tonde senza ",0".
- **"Nuovo messaggio da X"** per le chat private, in qualunque schermata (non mentre il Social è aperto, dove ci sono
  i contatori; le stanze non vengono annunciate): `sb_req_tick` confronta i non letti con il giro prima e chiede
  `my_dms` solo quando un conteggio sale.

## 3. Strumento nuovo: `tools/ui_preview` (anteprima su PC)
`./tools/ui_preview/run.sh` compila il VERO codice di disegno di Social C e Android Link B con una lista di disegno
che registra le primitive e le ridisegna con le metriche e i set di glifi dei `.huifont` dell'app: un carattere che la
console non ha è marcato in rosso. 18 scene (13 Social, 5 Android Link). Vedi `tools/ui_preview/README.md`.

## 4. Miracast sulla rete (senza Wi-Fi Direct): pagina DLNA + Android Link
Ricevitore in `tools/ppcastbridge/src/miracast.c` (lo stesso ponte `ppcast.elf` di AirPlay e Chromecast, RICOMPILATO in
questa build e copiato in `assets/payloads/ppcast.elf`; il vecchio, 29365992 B, non e' piu' nel pacchetto).
- Annuncio mDNS "PS5 (PS Play)._display._tcp.local" -> :7250 (Wi-Fi Display R2 / Microsoft MS-MICE), TXT container_id;
  risponde solo mentre PS Play dice `MIRACAST ON` (porta di controllo 2153; `OFF`, `END`). Registra chi cerca un ricevitore
  ("SEEN <ip>"): dice se un telefono cerca anche sulla rete.
- Sessione: MS-MICE SOURCE_READY (o RTSP diretto sulla 7250), poi RTSP Wi-Fi Display lato ricevitore M1..M7, keep-alive M16,
  TEARDOWN; capacita' H.264 fino a 1080p60 (CHP e CBP), LPCM 48 kHz; RTP (MPEG-TS) su UDP 19000.
- Verso PS Play: H.264 Annex B su 127.0.0.1:2158 (da un fotogramma chiave, con SPS/PPS; al collegamento del player chiede un
  IDR), PCM s16le 48 kHz stereo su :2160, righe di stato su :2159 (READY, OFF, SEEN, CONNECTING, CONNECTED, CODEC, BYE, ERROR).
- Non ancora: UIBC (il DualSense come mouse del telefono), HDCP (i video protetti restano neri), audio AAC.
- Test sul PC: `tools/ppcastbridge/tests/miracast/run_test.sh` (ricevitore compilato per l'host + sorgente finta con H.264 vero
  e LPCM + PS Play finto): **22 controlli su 22**, video identico byte per byte dal primo fotogramma chiave, audio esatto.
PS Play (`mc_*` in psplay.cpp, dopo AirPlay):
- `mc_start` (pagina DLNA e foglio di Android Link): avvia il ponte se serve, aspetta che risponda, ascolta lo stato su
  :2159, poi `MIRACAST ON`. `mc_tick` (ogni fotogramma): apre il player su `tcp://127.0.0.1:2158` (vsrc_ 5) con l'audio da
  :2160 (mixer slot 3, lo stesso lettore di AirPlay con la porta come parametro); quando il player si chiude per qualunque
  motivo manda `MIRACAST END` (il telefono smette di proiettare).
- Il motore video tratta anche :2158 come flusso dal vivo (come :2141 di Android Link: niente buffer, tempi d'arrivo).
- Il ponte non viene fermato (ap_stop) mentre Miracast e' in uso; Miracast si spegne uscendo da DLNA se non proietta.
- Pagina DLNA: riga di stato viola (attivo / collegamento / proiezione / "cercato da <ip>").
- Android Link, scheda Telefono: "Proietta dal telefono (Miracast)" apre un foglio (stato, chi ha cercato il ricevitore,
  dove si trova la proiezione su Samsung / Honor / Xiaomi e come avere il desktop: DeX su Samsung, Modalita' desktop su Honor).
Limite noto: Android cerca i ricevitori Miracast via Wi-Fi Direct; se un telefono non cerca anche sulla rete, la PS5 non
compare (la riga "cercato da" lo dice). Telefono e PS5 sulla stessa rete (mDNS non passa tra sottoreti).

## 5. Desktop del telefono (Samsung DeX con One UI 8)
Android Link, scheda Telefono: "Desktop del telefono sulla TV" apre la sessione SENZA app (`MIRROR 1920 1080 240` senza
pacchetto): il display virtuale mostra cio' che il telefono ci mette. Con One UI 8 (Android 16) e' il desktop DeX; su altri
telefoni puo' restare vuoto. Il desktop non scrive ultima sessione ne' cronologia; la mappatura dei tasti ha un file suo.

## 6. THIRD_PARTY_NOTICES.md rifatto (dopo la build 97; e' solo documentazione, non entra nell'app)
Verificato contro il codice, le librerie collegate nell'eboot (comando di link in build/app.ninja + firme nel binario) e i
payload in assets/payloads; licenze lette da GitHub (GraphQL) o dai file di licenza nel sorgente.
- Aggiunti ~40 componenti usati ma non citati: UxPlay/RPiPlay/shairplay/llhttp/libplist (ppcast), scrcpy server 5.0.1,
  adb AOSP, Mbed TLS 3.6.6, BoringSSL (ppadb), libtransmission 3.00 + dht + libevent (ppdl), moonlight-common-c,
  LibVNCClient, eSpeak NG, Lua, x264, LAME, libiconv, cairo, pixman, fontconfig, FreeType, HarfBuzz, libpng,
  libjpeg-turbo, giflib, libwebp, Xiph (Ogg/Vorbis/Opus/Opusfile/Theora), Chromaprint, libsmb2, libnfs, libssh2, libpsl,
  Expat, cJSON, zstd, XZ, bzip2, LLVM libc++/libunwind, rcheevos, libdatachannel/libjuice/usrsctp/libsrtp/plog,
  FGG-PlayPods, fixGB, Blargg NTSC filter, Nuvio Portable spostato tra il codice; font Bebas Neue, DejaVu Sans Mono,
  Patrick Hand, Press Start 2P.
- Corretti: SharpProspero GPL-3.0 (non "permissive"); OpenNOW MIT (GPL-3.0 e' OpenNOW-PS5); ProsperoPlayer GPL-3.0
  (confermato); whisper.cpp spostato tra i permissivi (MIT); mdnsd BSD-3-Clause; nomi attuali (northstar-web-browser,
  clownmdemu-core); ps5-homebrew-ui tra i GPL; l'account BlackBearReloaded non esiste piu' (indicato).
- Tolti (non piu' nel binario o nel codice): lexbor, Duktape, NetSurf, GhosttoothAPI -> sezione "No longer included".
  Non citati perche' collegati ma non presenti nell'eboot: SQLite, FriBidi, libvpx.
- Versione precedente del file: nei sorgenti b97 consegnati prima di questa modifica.
- OpenNOW-PS5: il repository attivo e' OpenCloudGaming/OpenNOW-PS5 (GPL-3.0); quello di Portablelle e' l'originale,
  archiviato. Citati entrambi.
- GitHub, repository pubblico MounirHero/PS-PLAY-3.0: pull request #1 (ramo docs/licence-notices-credits) con LICENSE
  (solo il testo GPL-3.0 ufficiale: GitHub ora riconosce la licenza; l'intestazione di PS Play e' passata nel README),
  THIRD_PARTY_NOTICES.md (questa versione) e README.md (crediti allineati alle note, sezione Licences scritta, link
  morti a BlackBearReloaded tolti). Nel README resta un commento TODO invisibile nella sezione Installation.

## Verifica fatta
Controllo di sintassi con il compilatore PS5 (stesso comando del build.ninja): EXIT=0; nessun warning da
`psplay_social_c.inc` / `psplay_alink_b.inc`; 87 warning in totale, tutti vecchi. Anteprima: tutte le schermate
viste, nessun carattere mancante.

## Da provare sulla console
1. Android Link: abbinamento (codice, poi collega), libreria (griglia, pulsanti, ultime partite dopo una sessione),
   sessione (pillola all'avvio e a ogni tocco del touchpad, fps, tieni premuto per uscire, mini-telefono).
2. Social: titoli con accenti, avviso "Nuovo messaggio da" fuori dal Social (serve un secondo account).

## Build 97: FATTA (non ancora provata sulla console)
- `ppcast.elf` ricompilato con l'SDK dei payload (`PS5_PAYLOAD_SDK=$PWD/.deps/native/ps5-payload-sdk bash
  tools/ppcastbridge/build.sh /tmp/ppcast_build`, 18 s) e copiato in `assets/payloads/ppcast.elf`: 29416192 B,
  MD5 0d6b482ee2627f8c352185e6bb29f3af (il vecchio, 29365992 B, salvato fuori dal pacchetto). Sta nel pacchetto risorse
  (`payloads/ppcast.elf`, CRC 1429485998): la console lo riestrae perche' dimensione e CRC sono cambiati.
- `make app ...`: MAKE_EXIT=0, 214 s (incrementale, 6 passi). Nessun warning dal codice nuovo (87 nel controllo di sintassi,
  tutti vecchi).
- eboot.bin 112848205 B, MD5 16a85215c20a963e7ba65d7cbf217eb8; contiene "1.005 RC build 97", le stringhe di Miracast e di
  Android Link B.
- PSPL47000_v1005RC_build97.zip 115862976 B, MD5 57ee8d2103d43580d749e19136f7aabc (unzip -t OK).
- LAPY47000_b97.ffpkg 227278848 B, MD5 a02b5ae287301b2c5b82a5a88ff3e98a, 3468 blocchi; ufs2_verify OK (0 errori) con
  l'override param.json (titleId/contentId LAPY47000, voluto). Estratto: 21 file, eboot identico, unica differenza param.json.
- Sul telefono: ~/ppstage/LAPY47000_b97.ffpkg (caricato in 3 parti da 90 MB, riassemblato, MD5 controllato).

## Da provare sulla console (b97)
1. Miracast: pagina DLNA -> riga viola "Miracast attivo"; dal telefono Smart View (Fold 4) / Proiezione wireless (Honor) /
   Trasmetti (Xiaomi): compare "PS5 (PS Play)"? Se no: la riga dice "cercato da <ip>"? (no = quel telefono cerca solo via
   Wi-Fi Direct). Log: tag "miracast" nel log di PS Play e ppcast.log del ponte.
2. Android Link: Telefono -> "Proietta dal telefono (Miracast)" (foglio); "Desktop del telefono sulla TV" (DeX: Fold 4
   dopo l'aggiornamento a One UI 8).
3. Android Link B (abbinamento, libreria, ultime partite, pillola in partita) e i ritocchi del Social (sezione 2).

## Build (quando richiesta)
`make app PS5_OPENGL_PREFIX=$PWD/.deps/ps5-opengl/current HOST_CXX=clang++ BUILD_JOBS=1 USE_CCACHE=0` (in background),
poi `/tmp/ufs/mkffpkg dist/PSPL47000 /tmp/LAPY47000_b97.ffpkg --title-id LAPY47000`, verifica con `ufs2_verify`
(override = il `param.json` estratto con `/tmp/ufs/xtr` in una cartella che NON esiste ancora).
