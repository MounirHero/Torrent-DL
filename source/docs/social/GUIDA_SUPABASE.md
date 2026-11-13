# PS Play Social — backend gratuito su Supabase (passo passo, dal browser)

Tempo: circa 15 minuti. Costo: zero (piano Free). Ti servono solo un browser e il file `supabase_schema.sql`.

## 1. Crea l'account e il progetto
1. Vai su **supabase.com** → **Start your project** → registrati (va bene anche con l'account GitHub).
2. **New project**:
   - **Name**: `psplay-social`
   - **Database password**: generane una robusta e **salvala** (non serve a PS Play, ma serve a te).
   - **Region**: **Central EU (Frankfurt)** — i dati restano in Europa (GDPR).
   - **Plan**: **Free**.
   - Se compare l'opzione **Data API**, lasciala **attiva** (PS Play parla con il database proprio tramite la Data API).
3. Premi **Create new project** e attendi 1-2 minuti finché il progetto è pronto.

## 2. Crea le tabelle e le regole di sicurezza
1. Menu a sinistra → **SQL Editor** → **New query**.
2. Apri `supabase_schema.sql`, copia **tutto** il contenuto e incollalo.
3. Premi **Run**. Deve finire con "Success. No rows returned".
   - Lo schema si può rieseguire senza errori (per esempio dopo un aggiornamento): aggiorna quello che c'è già.
   - Il risultato dell'ultima riga è un numero sotto "schedule": è la pulizia notturna registrata, vuol dire che è
     andato tutto fino in fondo.
   - Se compare un altro errore, **copia il messaggio e mandamelo**: lo correggo.

## 3. Accesso degli utenti (costo zero)
1. Menu → **Authentication** → **Sign In / Providers** → **Email**.
2. Lascia **Email** attivo e **disattiva "Confirm email"**.
   Il servizio email gratuito di Supabase invia pochissime mail all'ora: PS Play registra con **nome utente e password**
   (l'email è facoltativa e serve solo per recuperare la password).

## 4. Niente costi a sorpresa
- Menu → **Organization** (in alto a sinistra) → **Billing**: con il piano **Free** non ti viene mai addebitato nulla.
  Se un giorno passi a Pro, lascia attivo lo **Spend cap**: oltre i limiti le funzioni si fermano invece di farti pagare.

## 5. Le due informazioni da mandarmi
Menu → **Project Settings** (ingranaggio) →
- **Data API** (o **API**): copia il **Project URL** (tipo `https://abcdefgh.supabase.co`)
- **API Keys**: copia la **Publishable key** (inizia con `sb_publishable_...`).
  Se vedi il pulsante **Create new API keys**, premilo: crea la publishable key accanto alle vecchie.

Mandami **solo** queste due. La publishable key è pubblica per natura: è fatta per stare dentro l'app, e la sicurezza
la fanno le regole dello schema.

> **Non mandare e non mettere mai da nessuna parte la Secret key** (`sb_secret_...`) né la vecchia `service_role`:
> aggirano tutte le regole di sicurezza. Supabase le revoca da solo se finiscono in un repository GitHub pubblico.

## 6. Diventare amministratore (dopo la prima registrazione da PS Play)
Menu → **Table Editor** → tabella **profiles** → sulla tua riga imposta `role` = `admin`
(per un moderatore: `mod`). Gli admin e i moderatori possono rimuovere messaggi e condivisioni, gestire le
segnalazioni e sospendere utenti.

## Cosa include lo schema
- **Account**: nome utente unico, età dichiarata (chat e gruppi dai 16 anni), accettazione delle regole, ruoli, sospensioni.
- **Sincronizzazione privata**: impostazioni, temi, trucchi e backup (10 MB per account, file fino a 4 MB).
- **Condivisione**: salvataggi, trucchi, temi e impostazioni, pubblici o solo per un gruppo.
- **Gruppi**: pubblici o privati con codice d'invito, proprietario e amministratori.
- **Chat**: stanza globale e chat dei gruppi, in tempo reale, con limite anti-spam (5 messaggi ogni 10 secondi).
  Niente messaggi privati tra sconosciuti (protezione dei minori).
- **Sicurezza**: regole a livello di riga su ogni tabella, segnalazioni, blocchi, strumenti per i moderatori,
  cancellazione completa dell'account (GDPR).
- **Pulizia notturna automatica** per restare gratis: messaggi più vecchi di 30 giorni, condivisioni mai scaricate
  dopo 90 giorni, segnalazioni chiuse dopo 60 giorni.

## Limiti del piano Free (2026)
500 MB di database, 1 GB di file, 5 GB di traffico al mese, 50.000 utenti attivi al mese, 200 connessioni in tempo reale.
Il progetto va in pausa dopo una settimana **senza nessuna attività** (con utenti attivi non succede).
Quando servirà di più, il piano Pro costa 25 $ al mese.

## Aggiornamento "Social C" (build 96): stanze, file con limiti, risposte, reazioni, presenza
Serve per la nuova pagina Social (Lobby, Stanze, Novità, Amici, Profilo). Va eseguito **una volta**, dopo gli script
precedenti (schema, update_social_b, b47, b50 parti 1-4). Ogni parte si può rieseguire senza danni.

1. Supabase → **SQL Editor** → **New query**.
2. Apri `supabase_social_c_parte1.sql`, copia tutto, incolla, **Run**.
   In fondo deve comparire una riga con `parte 1 di 7 ok`.
3. Ripeti con le parti **2, 3, 4, 5, 6, 7, in quest'ordine** (una query nuova per ognuna, oppure svuota e incolla la successiva).
   - In alternativa, dal computer, puoi eseguire in un colpo solo `supabase_social_c.sql` (sono le stesse 7 parti unite).
4. Se una parte dà errore, **fermati**: copia il messaggio e mandamelo.

Cosa cambia sul server:
- **Limiti dei file, imposti dal server** (un'app modificata non li aggira): 4 MB per file, un invio ogni 2 minuti,
  10 file e 20 MB al giorno per utente, 30 MB di file attivi per utente, 50 MB per stanza, al massimo 5 file fissati
  per stanza, nuovi invii fermi sopra 800 MB totali (su 1 GB del piano gratuito), 50 download al giorno per utente.
  I file non fissati scadono dopo 30 giorni. Lo stesso file nella stessa stanza non si ricarica: si riusa.
- **Cloud personale da 10 a 3 MB per utente**: con 10 MB bastavano circa 100 utenti per riempire 1 GB.
- **Due correzioni importanti.** Da marzo 2026 Supabase rifiuta le cancellazioni dei file fatte via SQL, e anche prima
  non liberavano lo spazio vero. Per questo:
  - l'eliminazione dell'account andava in errore: ora funziona (PS Play cancella prima i file tramite l'API, poi l'account);
  - il vecchio job notturno `psplay-clean-shares` falliva: è sostituito da `psplay-social-cleanup` (ogni ora).
  I file scaduti finiscono in un cestino (`share_trash`) e li cancella il PS Play del proprietario, tramite l'API.
- Stanze con **moderatori**, **silenzia** (1 ora / 1 giorno), **rimuovi**, **blocca nella stanza**, **inviti** a un amico,
  **categorie**, **modalità lenta**, **chi può condividere file**, **messaggio fissato**.
- Chat con **risposte**, **reazioni** (cuore, stella, pollice, risata) e **file nella chat**.
- **Presenza con attività** ("guarda Stremio", "in Homebrew Lab"), che si può nascondere dal Profilo.
- Limite anti-spam anche su post (uno al minuto, 20 al giorno) e commenti.

Facoltativo, consigliato: rendi **admin** il tuo account, così il tuo PS Play svuota il cestino di tutti e puoi
moderare file e stanze. Sostituisci TUONOME con il tuo nome utente:
```sql
update public.profiles set role = 'admin' where username = 'TUONOME';
```

Cambiare un limite (esempio: cooldown di 1 minuto invece di 2):
```sql
update public.app_limits set share_cooldown_s = 60 where id = 1;
```
Le altre colonne: `share_day_files`, `share_day_bytes`, `share_user_bytes`, `share_room_bytes`, `share_room_pins`,
`share_global_bytes`, `share_ttl_days`, `dl_day_files`, `max_file`, `user_quota` (byte o numeri). PS Play mostra sempre
i valori del server.
