# PS Play Native GL — handoff b95 (BUILD OK, consegnata)

## Build 95 — risultati
- `make app` OK (MAKE_EXIT=0). Check import: **512 import, nessuno solo-browser o mancante, moduli invariati**.
- eboot.bin 112.417.309 B (MD5 f660a661c19f683235696548a8f3815e); zip app `PSPL47000_v1005RC_build95.zip`
  115.644.511 B (MD5 5b02ebc648745151aac7cdb25f59d5b0).
- `LAPY47000_b95.ffpkg` 226.754.560 B (MD5 722107b676e05a7ec977e8ec55e696b4), 3460 blocchi: `ufs2_verify` **OK (0 errori)**
  con il param.json dell'immagine come override (differiscono solo titleId / contentId LAPY47000, voluto);
  eboot.bin estratto dall'immagine identico.
- Sorgenti: `PS_Play_b95_source.zip` (src, tools senza le cartelle dismesse, third_party/src/lz4gc, tooling, sce_sys,
  webui, documenti .md).
- Versione: PSPLAY_BUILD 95 (version.hpp era rimasto a 93 nella b94) e pp_version.h rigenerato.
- Editor esadecimale: `tools/host-snapshots.sh` non esiste in questo repo, quindi l'interfaccia NON è stata vista in
  anteprima: da controllare sulla console (impaginazione colonne, pannello a destra, barra comandi).

Progetto: `/home/claude/ps5-homebrew-ui` (PS Play 3.0, LAPY47000). Base: build 94.
Nota: PSPlayHEN (`/home/claude/psplay-hen`) è un progetto diverso; i file messi lì per sbaglio in una sessione
precedente (compress-helper, game-compress*) sono stati tolti e `save-worker.c` è tornato com'era.

## 1. PS1 / PS2 / PSP → vero PKG PS4 (al posto del .ffpkg)
- Processo dell'originale (PS-Classics-fPKG-Builder, SvenGDK): cartella app → progetto GP4 → `orbis-pub-cmd img_create`.
  In PS Play: staging della cartella **senza** il disco (`pp_classic_opts.skip_disc`), poi `pp_pkg_build` aggiunge il
  disco da dov'è (come `orig_path` del GP4) con compressione zlib dei suoi blocchi (`pfs_compression="enable"`).
- `src/ppcore/pp_pkg_build.c/.h` + `pp_pkg_keys.h`: port C di LibOrbisPkg (PkgBuilder, PfsBuilder interno/esterno
  firmato+XTS, entry keys, image key, licenza fake RIF, PlayGo, PUBTOOLINFO, keystone, digest, firma header).
  Le chiavi sono generate da `Util/Keys.cs` (nessuna trascrizione a mano).
- Uscita: `<CONTENT_ID>-A0100-V0100.pkg` accanto al disco; Content ID PS2 = serial senza separatori + `0000001`
  (come l'originale). Voce di menu: "Crea il gioco PS4 come .pkg (PKG fake)". Progresso in 2 fasi + annullamento.
- Verifiche sul PC: identico byte per byte a LibOrbisPkg (2 test: collisione hash del flat path table, file 130 MB con
  blocchi doppiamente indiretti, body > 0x7E000); build compressa: 30/30 controlli del PkgValidator di LibOrbisPkg,
  estrazione identica; il lettore `pp_fpkg` di PS Play legge la stessa immagine interna. Comandi: `tools/fpkg/README.md`,
  harness .NET in `tools/fpkg/liborbispkg_ref/`.

## 2. CHD
- `src/ppcore/pp_chd.c/.h` sopra la libchdr già nell'eboot (core PS1); logica tracce come PCSX `cdriso.c`.
- PS1: BIN raw 2352 della traccia dati; PS2 (DVD o CD): ISO 2048. Letto dentro il PKG senza estrarre (extra con
  callback `read` in `pp_pkg_extra`); l'opzione "cartella app" esporta dal CHD.
- PKG Matrix elenca i `.chd`; `it.bytes` = dimensione del disco contenuto.
- Provato con CHD creati da `chdman`: PS1 MODE2_RAW, PS2 DVD, PS2 CD MODE1/2048, PS1 dati+audio con pregap → tutti
  identici agli originali (tracce audio contate, non esportate).

## 3. Compressore LZ4 (AMPR) — ora payload separato come l'originale
- Causa della chiusura: il backend (C++17 con eccezioni, std::filesystem, std::regex, iostream, molti thread) girava
  DENTRO l'eboot e la misura del gioco girava sul thread principale. L'originale (LZ4 Game Compressor) è un payload.
- `tools/ampr/ppampr.cpp` + `build.sh` → `assets/payloads/ppampr.elf` (3,3 MB, già compilato), incorporato da
  `tools/gen_payload_blobs.py` (eseguito dal build). Protocollo in `/data/ps_play/ampr`: request.json / status.json
  (heartbeat) / cancel / ampr.log. `ff_ampr_job` in psplay.cpp riscritto (nessuna scansione sul main thread).
- Corretto un errore di parentesi in `profile_packer.h` (wrapper dei thread, sessione precedente) che avrebbe rotto la
  build; thread della pipeline con stack da 4 MB.
- Prova sul PC: 15 MB → 1,9 MB, unpacker ufficiale di drakmor: tutti i file identici. `.dat`, eboot, sprx, json e media
  restano loose come nell'originale.

## 4. Save editor (nuovo)
- Flusso: scheda gioco > Salvataggi > "Modifica i salvataggi" → se manca, esporta i salvataggi decrittati
  (payload `pp-savedata`, metodo ps5-sd-tool) → apre la cartella `/data/ps_play/saves/decrypted/<TITLE>` nel file
  manager → ogni file apre l'**editor esadecimale** → poi "Importa salvataggi decrittati" li ricifra nello slot e li
  rifirma per l'utente della console (backup automatico prima).
- Editor = modalità della pagina textview (`tv_hex_`, nessun nuovo valore di Page). Comandi: croce = modifica il valore
  al cursore come u8/u16/u32/u64/s32/float/double/hex/testo (tastiera, target 51), triangolo = tipo, quadrato = cerca
  (52), R2 = vai a offset (53), L2 = annulla, Options = salva, cerchio = esci (conferma se non salvato).
  Pannello a destra con il valore al cursore in tutti i tipi; byte modificati evidenziati.
- Logica (codifica/lettura valori, intervalli, complemento a due, float) provata sul PC: 0 errori.
- Limiti: solo salvataggi PS5; l'import scrive solo in uno slot già esistente con lo stesso nome.

## 5. Crediti
THIRD_PARTY_NOTICES.md (LibOrbisPkg esteso, PS-Classics-fPKG-Builder, libchdr, ppampr), Info app (Strumenti di gioco e
Payload di supporto), README_GITHUB.md (Highlights + Credits).

## Da provare sulla console (mandare i log PS Play + `/data/ps_play/ampr/ampr.log`)
1. Disco PS2 ISO e PS1 BIN → .pkg → installazione (serve un HEN con supporto fPKG; il pulsante Installa di PS Play usa
   la DPI di etaHEN) → avvio.
2. Gli stessi dischi in CHD.
3. Compressione AMPR di una cartella gioco: progresso, annullamento, risultato, avvio del gioco compresso.
4. Save editor: esporta, modifica, salva, importa, il gioco legge il salvataggio.

## Build
```bash
make app PS5_OPENGL_PREFIX=$PWD/.deps/ps5-opengl/current HOST_CXX=clang++ BUILD_JOBS=1 USE_CCACHE=0
/tmp/ufs/mkffpkg dist/PSPL47000 LAPY47000_b95.ffpkg --title-id LAPY47000
```
Controlli già fatti senza build: `psplay.cpp` e i nuovi C compilano senza errori con `tooling/prospero-clang18` e gli
stessi include del build (`-fsyntax-only`).
