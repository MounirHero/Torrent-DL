# v7.92 (b): hint e note degli hint in T("en","it")
# Avvolge in T(...) le stringhe italiane degli hint (add(B::x,"..."), push_back({B::x,"..."}))
# con l'inglese come base. Mappa italiano -> inglese per i termini ricorrenti.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)

EN = {
 "Apri":"Open","Scegli":"Choose","Conferma":"Confirm","Annulla":"Cancel","Sfoglia":"Browse",
 "Copia":"Copy","Elimina":"Delete","Marca":"Mark","Azioni":"Actions","Canali":"Channels",
 "Schermo intero":"Fullscreen","Aggiorna guida":"Refresh guide","Chiudi":"Close",
 "Aggiungi catalogo":"Add catalog","Indietro":"Back","Connetti":"Connect",
 "Verifica aggiornamenti":"Check updates","Apri catalogo":"Open catalog",
 "Verifica connessione":"Check connection","Pulisci terminati":"Clear finished",
 "Scansione":"Scan","Scegli e cambia":"Choose and switch","Ascolta":"Listen","Brano":"Track",
 "Ferma":"Stop","Playlist":"Playlist","Equalizzatore":"Equaliser","Installa":"Install",
 "Riscansiona":"Rescan","Guarda":"Watch","Pausa / riprendi":"Pause / resume",
 "Annulla / togli":"Cancel / remove","Scarica da link":"Download from link",
 "Togli completati e falliti":"Clear completed and failed","Scarica":"Download",
 "Incolla magnet":"Paste magnet","Cerca":"Search","Scheda":"Tab","Invia":"Send","Coda":"Queue",
 "Sposta su":"Move up","Togli":"Remove","Scarica / aggiorna":"Download / update",
 "Aggiorna tutti":"Update all","Aggiorna catalogo":"Update catalog","Esegui":"Run",
 "Episodio e stagione":"Episode and season","Fonti":"Sources","Fonte":"Source",
 "Riproduci":"Play","Sezione":"Section","Catalogo":"Catalog","Usa per i cataloghi":"Use for catalogs",
 "Rimuovi":"Remove","Aggiungi":"Add","Cambia":"Change",
}
s = load('src/concepts/psplay.cpp')
done = 0
for it, en in EN.items():
    # add(B::x, "it") e push_back({B::x, "it"  (solo se non gia' T()
    for pat in (r'(add\(B::\w+, )"%s"' % re.escape(it),
                r'(push_back\(\{B::\w+, )"%s"' % re.escape(it)):
        def sub(m):
            return '%sT("%s", "%s")' % (m.group(1), en, it)
        s2, n = re.subn(pat, sub, s)
        if n:
            s = s2; done += n
save('src/concepts/psplay.cpp', s)
print('patch_v792_b_hints: ok (%d sostituzioni)' % done)
