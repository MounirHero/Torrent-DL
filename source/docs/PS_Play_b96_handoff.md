# PS Play Native GL — handoff b96 (BUILD OK, consegnata)

PSPLAY_BUILD 95 → 96 (`tools/bump_build.sh`: version.hpp + pp_version.h "1.005 RC build 96").

## Build 96 — risultati
- `make app` OK (MAKE_EXIT=0, 341 s; 87 passi: `fonts.hpp` cambiato → ricompilati i file dell'interfaccia).
  Import check della build: 512 import, nessuno solo-browser o mancante, moduli invariati.
  Nessun warning dal codice nuovo (`psplay_social_c.inc`, `social.hpp`, `fonts.hpp`, `main.cpp`); restano i warning
  vecchi (es. missing field initializer in payload_hub.hpp / media_servers.hpp).
- eboot.bin 112817469 B, MD5 85e940f7e269022d5a4bf2dce4d5f0dc; contiene "1.005 RC build 96"; `assets/fonts/bebas.huifont` nel pacchetto.
- Zip app `PSPL47000_v1005RC_build96.zip` 115819775 B, MD5 e512814ff07a2c1f2823d26027b5462d (unzip -t: nessun errore).
- `LAPY47000_b96.ffpkg` 227278848 B, MD5 59fd851f7c0d626575f70396ebe6168b, 3468 blocchi; `ufs2_verify` OK (0 errori) con
  override `param.json` (titleId/contentId LAPY47000, voluto); estratto: eboot identico, 0 differenze oltre a param.json.
  Nota: `/tmp/ufs/xtr` vuole una cartella di destinazione che NON esiste (la crea lui).
- ffpkg sul telefono: `~/ppstage/LAPY47000_b96.ffpkg`, MD5 identico dopo ricomposizione da 3 parti (90M; la seconda
  ha dato un 502 al primo tentativo, ripetuta). Parti rimosse da telefono e PC.
- Server: l'utente ha eseguito le 7 parti di `supabase_social_c` sul progetto Supabase: tutte OK.

## Cosa contiene: il nuovo Social "C · Lobby"
Scelto dall'utente fra tre proposte (mockup in `/mnt/user-data/outputs/Social_C*`). Sostituisce la pagina Social in
stile B (bp kind 1). Il vecchio codice `sb_*` resta compilato ma non è più chiamato per disegno e input; restano in uso
i flussi già esistenti: foto profilo (`ph_*`), backup cloud, regole, uscita, eliminazione account, richieste d'amicizia
annunciate (`sb_req_tick`).

### Sezioni (L1/R1)
- **Lobby**: "CHI C'È ADESSO", amici come grandi gettoni (online prima) con **cosa stanno facendo** in PS Play;
  sotto, **Stanze e chat**: chat globale, le mie stanze, le chat private, con non letti, volti online e contatori.
- **Stanze**: le mie stanze + "Crea una stanza" + "Entra con un codice"; **Scopri** con categorie (L2/R2:
  Aiuto, Retro, Homebrew, Film e serie, Musica, Altro) e ricerca (Triangolo).
- **Novità**: notifiche (Croce = azione principale: accetta l'amicizia, entra nella stanza, apri la chat...)
  e bacheca (Croce = mi piace, Triangolo = nuovo post per tutti o solo amici).
- **Amici**: richieste, amici con attività, inviate; ricerca per nome; **Potresti conoscere** (chi è nelle tue stanze);
  utenti bloccati; chi può chiederti l'amicizia.
- **Profilo**: scheda giocatore (Bebas Neue), statistiche, traguardi (fondatore, condivisore, chiacchierone, amico di
  tutti), stato, biografia, foto, mostra/nascondi attività, privacy amicizie, utenti bloccati, backup cloud, regole,
  esci, elimina account.

### La stanza (si apre sopra le sezioni; L1/R1 = schede, Cerchio = indietro)
- **Chat**: messaggi su più righe (prima erano tagliati a una riga), risposte con citazione, reazioni (cuore, stella,
  pollice, risata), @menzioni, file nella chat (scheda con "Scarica"), messaggio fissato, modalità lenta, avviso se
  silenziato. Croce = rispondi (o scarica se il messaggio ha un file), Triangolo = scrivi.
- **File**: filtro per tipo (L2/R2), scadenza visibile, fissati, download; a destra spazio della stanza, invii di oggi
  e il pulsante con **conto alla rovescia del cooldown**. Croce = scarica e importa, Triangolo = condividi.
- **Membri**: ruoli colorati (Fondatore, Admin, Moderatore, Membro, Silenziato), attività; codice invito (solo admin)
  e regole della stanza. Croce = profilo, Triangolo = invita un amico.
- **Info**: nome, descrizione, visibilità, categoria, chi condivide, modalità lenta, codice, invita, esci, elimina.

### Comandi ridotti al minimo (richiesta dell'utente)
D-pad muove, **Croce** fa la cosa ovvia, **Options** apre il menu con tutto il resto per ciò che è selezionato
(pannello laterale a destra), **Triangolo** scrive/crea, **L1/R1** sezioni (in una stanza: schede), **L2/R2** filtro
(categorie in Stanze, tipo in File), **Cerchio** indietro. La barra dei comandi in basso cambia con il contesto.

### Condividi un file (finestra con quote)
Tipi: Salvataggi (gli slot esportati dal save editor in `saves/decrypted/<TITLE>/<slot>`), Trucchi (`cheats`,
`cheats/user`), Temi (`themes`), Screenshot (`/user/av_contents`), Impostazioni (solo `emu_controls.txt`, `emuview.txt`,
`theme_opts.txt` e i file messi in `/data/ps_play/share`; mai `config/`, che contiene i token).
PS Play impacchetta e comprime (formato "PPS1": zlib, anche cartelle intere), calcola lo SHA-256, chiede al server
`share_create` (stesso file già nella stanza = riusato, niente upload), carica in `shared/<id>/file`, conferma con
`share_confirm` (il server controlla la dimensione reale) e mette la scheda del file nella chat.
Download: `share_download` (contato una volta, max 50 al giorno) → estratto dove serve: salvataggi accanto alle
esportazioni del save editor (lo slot esistente viene rinominato `.old-<ora>`; poi "Importa salvataggi decrittati" li
ricifra per la console), trucchi in `cheats/user`, temi in `themes`, il resto in `/data/ps_play/social/downloads`.

### Presenza con attività
Ogni 60 s nella pagina, ogni 90 s fuori (solo con Social attivo per l'account): "nel Social", "in <stanza>",
"guarda Stremio", "guarda un video", "ascolta musica", "gioca ai classici", "sfoglia i giochi", "guarda la TV",
"nella Galleria", "nello Shop", "gestisce i salvataggi", "in PS Play". Il server la nasconde se l'utente la spegne.

## Server: `docs/social/supabase_social_c.sql` (anche in 7 parti da ~9 KB per il telefono)
Guida aggiornata: `docs/social/GUIDA_SUPABASE.md` (sezione "Aggiornamento Social C").
- Limiti in `app_limits` (modificabili): cooldown 120 s, 10 file e 20 MB al giorno, 30 MB attivi per utente,
  50 MB per stanza, 5 fissati per stanza, soglia globale 800 MB, scadenza 30 giorni, 50 download al giorno;
  cloud personale 10 → 3 MB. Tutto imposto da trigger/funzioni lato server; errori come codici brevi
  (`cooldown:102`, `day_files:10`, `room_full:...`, `slow:10`, `muted`, `policy_new`...) tradotti da `sc_err()`.
- **Correzioni**: dal marzo 2026 Supabase blocca `DELETE FROM storage.objects` via SQL → `delete_my_account`
  andava in errore e il cron `psplay-clean-shares` falliva. Ora: cestino `share_trash` svuotato dal PS Play del
  proprietario (o di un moderatore) via Storage API (`trash_clean`), account eliminato dopo aver cancellato i file
  (`delete_account_all`, collegato in `social_ms.hpp`), cron unico `psplay-social-cleanup` ogni ora (se pg_cron c'è;
  altrimenti `social_housekeep` chiamato dai client ogni 6 ore).
- Nuovi oggetti: colonne profilo (activity, status_text, show_activity, friend_req_from); stanze (category,
  share_policy, slow_seconds, pinned_message, ruolo `mod`, muted_until, group_bans, room_invites); shares (sha256,
  file_name, pinned, expires_at, verified, kind `screenshot`); messages (reply_to, share_id); message_reactions;
  share_trash; share_downloads. Funzioni: touch_presence(text), set_social_prefs, my_prefs, lobby_friends,
  profile_card, group_rank, is_group_mod, join_group (bans + inviti), room_invite, group_member_action,
  group_settings, my_rooms, rooms_discover, room_members, share_create/confirm/allowance/download/pin/delete,
  room_files, my_trash, trash_done, react, room_messages, message_send/delete, pin_message, room_info,
  friend_request (privacy), friend_suggestions, my_blocks, unblock, my_storage_objects, social_cleanup.
  Policy storage: un solo oggetto per condivisione, scritto una volta prima della conferma; lettura solo per chi vede
  la condivisione; bucket `shared` e `userdata` con `file_size_limit` 4 MB.

### Verifica fatta (PostgreSQL 16 locale con stand-in di Supabase: auth.uid, storage, cron)
Tutti gli script nell'ordine reale (schema → b → b47 → b50 1-4 → C), C rieseguito (idempotente), le 7 parti
eseguite due volte su un database pulito. Test con tre utenti: ruoli (un mod non nomina admin né rimuove il
fondatore), mute, modalità lenta (`slow:10`), risposta + notifica `reply` + `mention`, reazioni aggregate,
cooldown `cooldown:120`, conferma con dimensione reale (bugia → rifiutata e nel cestino), riuso dello stesso file,
download contato una volta, fissati solo per i mod, `too_big`, stanza piena che libera il file vecchio non fissato,
privacy amicizia `not_accepting`, attività nella Lobby, scheda profilo, pulizia → cestino, **eliminazione account
funzionante**, Scopri per categoria e testo, `room_info` (il mod non vede il codice).
Formato PPS1: andata e ritorno identico (anche file binari e vuoti), rifiuta `../` e file troncati.

## File toccati
- `src/concepts/psplay_social_c.inc` (nuovo, ~2.700 righe): stato, dati, azioni, menu, tastiera (target 280-289),
  condivisione, download, disegno, input, suggerimenti, presenza. Incluso nella classe prima di `bp_draw`.
- `src/concepts/psplay.cpp`: `bp_draw`/`bp_update`/`bp_hints` per kind 1 → `sc_*`; `kbd_commit` 280-289;
  `sb_req_tick` → `sc_global_tick()`; `sb_notif_text` con i nuovi tipi (reply, room_invite, room_*, share_expiring).
- `src/psplay/social.hpp`: API C (sezione "b96"), PPS1, SHA-256 (mbedtls), Storage delete/list, trash, account.
- `src/psplay/social_ms.hpp`: eliminazione account → `delete_account_all`.
- `src/ui/fonts.hpp` + `src/main.cpp`: font `title` = Bebas Neue (facoltativo: senza, si usa Montserrat).
- `docs/social/supabase_social_c.sql` + `_parte1..7.sql`, `docs/social/GUIDA_SUPABASE.md`.

Controllo di sintassi con il compilatore PS5 (stesso comando del build.ninja): `psplay.cpp` e `main.cpp` EXIT=0,
nessun warning dal codice nuovo. L'interfaccia NON è stata vista sulla console né in anteprima (lo strumento di
anteprima non c'è in questo repo): i mockup approvati sono il riferimento.

## Da provare sulla console (SQL già eseguito dall'utente)
1. Lobby: amici e attività (serve un secondo account o un amico); Stanze e chat; Triangolo = stato.
2. Stanze: crea (privata/pubblica), entra con codice, Scopri + categorie L2/R2 + ricerca.
3. Chat: scrivi, rispondi (Croce), Options → reazioni, menziona, fissa (admin), elimina.
4. File: Triangolo → condividi un salvataggio esportato; riprova subito → conto alla rovescia; scarica da un altro
   account → importa dal menu Salvataggi del gioco.
5. Membri: Options → rendi moderatore, silenzia, rimuovi, blocca nella stanza; Info: categoria, modalità lenta, codice.
6. Novità e Amici; Profilo: mostra attività Sì/No, privacy amicizie, utenti bloccati, foto.
7. Elimina account (con un account di prova).
Mandare il log PS Play (tag `social` / thread `social_c`) se qualcosa non va.

## Build (quando richiesta)
`make app PS5_OPENGL_PREFIX=$PWD/.deps/ps5-opengl/current HOST_CXX=clang++ BUILD_JOBS=1 USE_CCACHE=0`
(in background con setsid/nohup), poi `/tmp/ufs/mkffpkg dist/PSPL47000 LAPY47000_b96.ffpkg --title-id LAPY47000`
e `/tmp/ufs/ufs2_verify`. Consegna: zip app + .ffpkg grezzo + handoff + sorgenti.
