# v7.92 (c): note/messaggi di stato in T("en","it")
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
s = load('src/concepts/psplay.cpp')
pairs = [
 ('= "Scrivi un link http:// o https://"', '= T("Enter an http:// or https:// link", "Scrivi un link http:// o https://")'),
 ('= "Nome non valido"', '= T("Invalid name", "Nome non valido")'),
 ('"Esiste già: "', 'T("Already exists: ", "Esiste già: ")'),
 ('"Eliminazione in background: "', 'T("Deleting in the background: ", "Eliminazione in background: ")'),
 ('"Configura url_"', 'T("Set url_", "Configura url_")'),
 ('"Premi X per verificare"', 'T("Press X to check", "Premi X per verificare")'),
 ('"Account: "', 'T("Account: ", "Account: ")'),
 ('"Non raggiungibile"', 'T("Unreachable", "Non raggiungibile")'),
 ('"Impossibile leggere "', 'T("Cannot read ", "Impossibile leggere ")'),
 ('= "Lista IPTV aggiunta dal telefono: si carica aprendo IPTV"', '= T("IPTV list added from phone: it loads when you open IPTV", "Lista IPTV aggiunta dal telefono: si carica aprendo IPTV")'),
 ('= "URL EPG impostato dal telefono"', '= T("EPG URL set from phone", "URL EPG impostato dal telefono")'),
 ('= "Sfondo impostato"', '= T("Wallpaper set", "Sfondo impostato")'),
 ('dl_note_ = "Catturato dalla console: " + label;', 'dl_note_ = T("Captured from the console: ", "Catturato dalla console: ") + label;'),
 ('"Sbloccato dal telefono: "', 'T("Unlocked from phone: ", "Sbloccato dal telefono: ")'),
 ('= "Incolla un link magnet:"', '= T("Paste a magnet link:", "Incolla un link magnet:")'),
]
done = 0
for old, new in pairs:
    c = s.count(old)
    if c == 1:
        s = s.replace(old, new); done += 1
    else:
        print("  %d occorrenze: %s" % (c, old[:55]))
save('src/concepts/psplay.cpp', s)
print('patch_v792_c_notes: ok (%d/%d)' % (done, len(pairs)))
