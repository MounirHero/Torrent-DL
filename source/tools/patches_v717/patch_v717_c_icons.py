# v7.17: set di icone fornito dall'utente per i tile (originali in icons_src/).
# Ritaglio quadrato centrato (toglie anche la stellina del generatore negli angoli),
# 256x256 JPEG su fondo nero -> assets/icons/<nome>.jpg, letti da draw_tile_icon.
# Servizi (Jellyfin, Emby, Kodi, Stremio): assets/icons/svc_<tipo>.jpg al posto dell'iniziale.
# Logo dell'app: assets/psplay-logo.jpg.
import io, os
from PIL import Image
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
SRC = os.path.join(ROOT, 'tools/patches_v717/icons_src')
OUT = os.path.join(ROOT, 'assets/icons')
MAP = {
    'shop': '1000681849.png',        # borsa
    'streaming': '1000688139.jpg',   # play sfumato
    'iptv': '1000681879.jpg',        # play rosso
    'dlna': '1000681877.jpg',        # cast
    'filemanager': '1000681873.jpg', # cartella
    'downloads': '1000681870.png',   # freccia dorata
    'browser': '1000678553.png',     # globo
    'payload': '1000681881.jpg',     # chip
    'torrent': '1000679144.jpg',     # T verde
    'pkg': '1000681875.jpg',         # cubo PKG
    'pkgfile': '1000679625.jpg',     # documento PKG (icona dei file .pkg)
    'payloadfile': '1000688147.jpg', # parentesi di codice (icona dei file .elf/.bin)
    'svc_jellyfin': '1000688141.jpg',
    'svc_emby': '1000688143.jpg',
    'svc_kodi': '1000688145.jpg',
    'svc_stremio': '1000688139.jpg',
}
def square(im):
    im = im.convert('RGBA')
    bg = Image.new('RGBA', im.size, (0, 0, 0, 255))
    bg.alpha_composite(im)
    im = bg.convert('RGB')
    w, h = im.size
    side = min(w, h)
    if w / h > 1.4:  # immagini larghe 16:9: il simbolo e' al centro
        side = int(h * 0.92)
    l, t = (w - side) // 2, (h - side) // 2
    return im.crop((l, t, l + side, t + side)).resize((256, 256), Image.LANCZOS)
for name, src in MAP.items():
    square(Image.open(os.path.join(SRC, src))).save(os.path.join(OUT, name + '.jpg'), quality=90)
logo = Image.open(os.path.join(SRC, '1000676632.png')).convert('RGB')
logo.thumbnail((1024, 400), Image.LANCZOS)
logo.save(os.path.join(ROOT, 'assets/psplay-logo.jpg'), quality=92)
print('patch_v717_c_icons: %d icone + logo' % len(MAP))
