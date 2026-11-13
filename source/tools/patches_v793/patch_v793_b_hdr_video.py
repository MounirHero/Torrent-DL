# v7.93 (b): video HDR schermo nero su stream/IPTV/torrent
# Gli stream HEVC 10-bit HDR10 (PQ, BT.2020) uscivano neri: il tone map HDR->SDR era SEMPRE
# attivo (ignorava l'opzione "Mappatura toni HDR") e, se la conversione non riusciva bene,
# il risultato era tutto nero senza possibilita' di disattivarlo.
# Correzione:
#  - il tone map HDR rispetta l'opzione "Mappatura toni HDR": se spenta, il frame si mostra
#    cosi' com'e' (meglio un HDR un po' slavato che lo schermo nero);
#  - predefinito: acceso, ma ora disattivabile e con un tone map piu' robusto (ACES su scala
#    riferita a 100 nit invece di 203, cosi' le scene scure non collassano a nero).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# 1) l'app passa hdr_src solo se il tone map e' attivo
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            // v7.31: colore (HDR10/HLG -> SDR automatico, look, luminosita'/contrasto/saturazione)
            const int hdr_src = video_.hdr_transfer();''',
        '''            // v7.31/v7.93: tone map HDR->SDR solo se l'opzione e' attiva (altrimenti frame grezzo,
            // meglio che lo schermo nero quando la conversione non riesce)
            const int hdr_src = hdr_tone_ ? video_.hdr_transfer() : 0;''')
save('src/concepts/psplay.cpp', s)

# 2) shader: scala riferita a 100 nit (le scene scure non collassano)
v = load('src/psplay/video_fx.hpp')
v = rep(v, '''    c = pow(aces(L / 203.0 * 0.9), vec3(1.0 / 2.2));''',
        '''    c = pow(aces(L / 100.0), vec3(1.0 / 2.2));  // v7.93: 100 nit di riferimento''')
save('src/psplay/video_fx.hpp', v)
print('patch_v793_b_hdr_video: ok')
