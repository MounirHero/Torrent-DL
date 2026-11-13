# v7.33: accenti veri
#  - italiano: "Velocita'" -> "Velocità", "e'" -> "è", "perche'" -> "perché", "Si'" -> "Sì"...
#    (solo nelle stringhe, solo vocale finale + apostrofo: le elisioni come "dell'addon" restano)
#  - pulsanti di aiuto: spagnolo, francese e tedesco con gli accenti (prima solo ASCII)
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)

GRAVE = {'a': 'à', 'e': 'è', 'i': 'ì', 'o': 'ò', 'u': 'ù', 'A': 'À', 'E': 'È', 'I': 'Ì', 'O': 'Ò', 'U': 'Ù'}
ACUTE_WORDS = {'perche', 'poiche', 'affinche', 'benche', 'finche', 'giacche', 'purche', 'ne', 'se'}
word_re = re.compile(r"(?<![A-Za-z])([A-Za-z]*)([aeiouAEIOU])'(?=[\s.,;:!?)\]/]|$|\\)")

def fix(m):
    root, v = m.group(1), m.group(2)
    if (root + v).lower() in ACUTE_WORDS:
        return root + ('é' if v == 'e' else 'É')
    return root + GRAVE[v]

s = load('src/concepts/psplay.cpp')
count = 0
def lit(m):
    global count
    body = m.group(1)
    new, n = word_re.subn(fix, body)
    count += n
    return '"' + new + '"'
s = re.sub(r'"((?:[^"\\\n]|\\.)*)"', lit, s)
assert count >= 35, count

HINTS = [
 ("Aggiorna guida", "Refresh guide", "Actualizar guía", "Actualiser le guide", "Programm aktualisieren"),
 ("Aggiungi catalogo", "Add catalog", "Añadir catálogo", "Ajouter un catalogue", "Katalog hinzufügen"),
 ("Annulla", "Cancel", "Cancelar", "Annuler", "Abbrechen"),
 ("Annulla / togli", "Cancel / remove", "Cancelar / quitar", "Annuler / retirer", "Abbrechen / entfernen"),
 ("Anteprima", "Preview", "Vista previa", "Aperçu", "Vorschau"),
 ("Apri", "Open", "Abrir", "Ouvrir", "Öffnen"),
 ("Apri catalogo", "Open catalog", "Abrir catálogo", "Ouvrir le catalogue", "Katalog öffnen"),
 ("Ascolta", "Listen", "Escuchar", "Écouter", "Anhören"),
 ("Azioni", "Actions", "Acciones", "Actions", "Aktionen"),
 ("Brano", "Track", "Pista", "Piste", "Titel"),
 ("Cambia canale", "Change channel", "Cambiar canal", "Changer de chaîne", "Sender wechseln"),
 ("Canali", "Channels", "Canales", "Chaînes", "Sender"),
 ("Catalogo", "Catalog", "Catálogo", "Catalogue", "Katalog"),
 ("Cerca", "Search", "Buscar", "Rechercher", "Suchen"),
 ("Chiudi", "Close", "Cerrar", "Fermer", "Schließen"),
 ("Conferma", "Confirm", "Confirmar", "Confirmer", "Bestätigen"),
 ("Connetti", "Connect", "Conectar", "Connecter", "Verbinden"),
 ("Copia", "Copy", "Copiar", "Copier", "Kopieren"),
 ("Dettagli", "Details", "Detalles", "Détails", "Details"),
 ("Elimina", "Delete", "Eliminar", "Supprimer", "Löschen"),
 ("Ferma", "Stop", "Detener", "Arrêter", "Stopp"),
 ("Ferma anteprima", "Stop preview", "Detener vista previa", "Arrêter l'aperçu", "Vorschau stoppen"),
 ("Guarda", "Watch", "Ver", "Regarder", "Ansehen"),
 ("Incolla magnet", "Paste magnet", "Pegar magnet", "Coller un magnet", "Magnet einfügen"),
 ("Indietro", "Back", "Atrás", "Retour", "Zurück"),
 ("Installa", "Install", "Instalar", "Installer", "Installieren"),
 ("Marca", "Mark", "Marcar", "Marquer", "Markieren"),
 ("Notifiche", "Notifications", "Notificaciones", "Notifications", "Mitteilungen"),
 ("Pausa", "Pause", "Pausa", "Pause", "Pause"),
 ("Pausa / riprendi", "Pause / resume", "Pausa / reanudar", "Pause / reprendre", "Pause / fortsetzen"),
 ("Playlist", "Playlist", "Lista", "Playlist", "Playlist"),
 ("Pulisci terminati", "Clear finished", "Limpiar terminados", "Effacer terminés", "Fertige entfernen"),
 ("Riprendi", "Resume", "Reanudar", "Reprendre", "Fortsetzen"),
 ("Riscansiona", "Rescan", "Volver a buscar", "Réanalyser", "Neu scannen"),
 ("Scansione", "Scan", "Escanear", "Analyser", "Scannen"),
 ("Scarica", "Download", "Descargar", "Télécharger", "Herunterladen"),
 ("Scarica da link", "Download from link", "Descargar de enlace", "Télécharger un lien", "Von Link laden"),
 ("Scegli", "Choose", "Elegir", "Choisir", "Wählen"),
 ("Scegli e cambia", "Choose & change", "Elegir y cambiar", "Choisir et modifier", "Wählen & ändern"),
 ("Schermo intero", "Full screen", "Pantalla completa", "Plein écran", "Vollbild"),
 ("Sfoglia", "Browse", "Explorar", "Parcourir", "Durchsuchen"),
 ("Su", "Up", "Subir", "Remonter", "Nach oben"),
 ("Tab e riquadri", "Tabs & tiles", "Pestañas y mosaicos", "Onglets et tuiles", "Tabs & Kacheln"),
 ("Togli completati", "Remove completed", "Quitar completados", "Retirer terminés", "Fertige entfernen"),
 ("Tutti i titoli", "All titles", "Todos los títulos", "Tous les titres", "Alle Titel"),
 ("Verifica aggiornamenti", "Check for updates", "Buscar actualizaciones", "Vérifier les mises à jour", "Nach Updates suchen"),
 ("Verifica connessione", "Test connection", "Probar conexión", "Tester la connexion", "Verbindung testen"),
]
def cstr(x): return '"' + x.replace('\\', '\\\\').replace('"', '\\"') + '"'
table = ',\n'.join('            {%s}' % ', '.join(cstr(v) for v in row) for row in HINTS)
a = s.index('        static const char *const kHints[][5] = {\n')
e = s.index('\n        };', a)
s = s[:a] + '        static const char *const kHints[][5] = { // v7.33: con gli accenti\n' + table + s[e:]
save('src/concepts/psplay.cpp', s)
print('patch_v733_c_accents: ok (%d parole italiane accentate)' % count)

# Si/No delle Impostazioni: prima fisso in italiano anche con l'app in inglese
s = load('src/concepts/psplay.cpp')
old = '''        static const char *const kOnOff[] = {"No", "Sì"};'''
assert s.count(old) == 2, s.count(old)
s = s.replace(old, '''        const char *const kOnOff[] = {T("No", "No"), T("Yes", "Sì")}; // v7.33: nella lingua scelta''')
save('src/concepts/psplay.cpp', s)
print('Si/No tradotto: ok')
