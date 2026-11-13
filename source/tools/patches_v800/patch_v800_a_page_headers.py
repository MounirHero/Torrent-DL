# v8.00 (a): descrizioni pagine in inglese + header torrent e altre stringhe italiane
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# page_header: sezioni e sottotitoli italiani
s = rep(s, 'page_header(list, "Archivio", av_name_.c_str());',
           'page_header(list, T("Archive","Archivio"), av_name_.c_str());')
s = rep(s, 'page_header(list, tv_readonly_ ? "Lettura" : "Editor", tv_name_.c_str());',
           'page_header(list, tv_readonly_ ? T("Read-only","Lettura") : T("Editor","Editor"), tv_name_.c_str());')
s = rep(s, 'page_header(list, "Games", "Libreria giochi");',
           'page_header(list, "Games", T("Game library","Libreria giochi"));')
s = rep(s, 'page_header(list, "Sistema", "Bluetooth");',
           'page_header(list, T("System","Sistema"), "Bluetooth");')
s = rep(s, 'page_header(list, "Streaming", "Cataloghi e servizi");',
           'page_header(list, "Streaming", T("Catalogues and services","Cataloghi e servizi"));')
s = rep(s, 'page_header(list, "Tools", "Invia Payload");',
           'page_header(list, "Tools", T("Send Payload","Invia Payload"));')
s = rep(s, 'page_header(list, "Tools", "Info e crediti");',
           'page_header(list, "Tools", T("Info and credits","Info e crediti"));')
s = rep(s, 'page_header(list, "Tools", "Sviluppatore");',
           'page_header(list, "Tools", T("Developer","Sviluppatore"));')
s = rep(s, 'page_header(list, "DLNA", "Contenuto server");',
           'page_header(list, "DLNA", T("Server content","Contenuto server"));')
# hint torrent italiano rimasto
s = rep(s, '"Quadrato: cerca \\xC2\\xB7 Triangolo: magnet \\xC2\\xB7 R2: stream \\xC2\\xB7 X: scarica"',
           'T("Square: search \\xC2\\xB7 Triangle: magnet \\xC2\\xB7 R2: stream \\xC2\\xB7 X: download",'
           '"Quadrato: cerca \\xC2\\xB7 Triangolo: magnet \\xC2\\xB7 R2: stream \\xC2\\xB7 X: scarica")')
# options pausa/riprendi musica
s = s.replace('video_.paused() ? "Riprendi" : "Pausa"',
              'video_.paused() ? T("Resume","Riprendi") : T("Pause","Pausa")')
save('src/concepts/psplay.cpp', s)
print('patch_v800_a_page_headers: ok')
