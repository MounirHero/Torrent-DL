# v7.9: importa INVARIATI in src/ppcore i moduli C dell'ELF PS Play 3.0 usati da IPTV/EPG/Xtream.
# Nessuna riga dei moduli viene modificata: ogni file e' verificato con SHA256 fissato.
# Uso: ELF_ROOT=<sorgenti ELF estratti> PSPLAY_ROOT=<progetto nativo> python3 patch_v79_0_import_ppcore.py
import hashlib, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
ELF = os.environ.get('ELF_ROOT', '/mnt/agents/work/bbr/psplay-elf')
FILES = [
    ('cjson/cJSON.c', 'cJSON.c', '05634a29c8fa4dc68f32561db706a00e15a929594f1e1db746d5208c1e940de2'),
    ('cjson/cJSON.h', 'cJSON.h', '0578cc29132912edbc88f83207a8fc76e5db3db0605497e909a9384ef3cc474b'),
    ('services/src/psport_common.c', 'psport_common.c', '7e63c47b39c42c96e8092de86365f53c6e3961e3b645f7fe21f47579345a61cc'),
    ('services/include/psport_common.h', 'psport_common.h', '709bcbaa740f2716474d1beb9191f57c0a46a1e1098d4c0266964ce434cc574b'),
    ('services/src/pp_xtream.c', 'pp_xtream.c', 'c9056f908b1ff7b4aa9746ca82c0c7a874160ba612fb0281aad04cb8c09ac6b9'),
    ('services/include/pp_xtream.h', 'pp_xtream.h', 'a4e172c5c049b38c8b0b565cf1b221c07e4382dfc9bfb4bdf9c54cc8c7f66671'),
    ('net/pp_iptv.c', 'pp_iptv.c', '7bd5f50b351c03f3387340181f247e39e566e93c07c6afa7fdbdaa418c59b13e'),
    ('net/pp_iptv.h', 'pp_iptv.h', 'ef862d6aab412d03602e78f0e4aa698feb890078f1c529c704250c4bdd17e3f2'),
    ('net/pp_epg.c', 'pp_epg.c', '2ca8719c2ba833d50669f4967643fb18b2b670d66dd50da9a642dfed6da1340d'),
    ('net/pp_epg.h', 'pp_epg.h', '6ce4555bd937cb3120f14dd05effe1091c6d23a7ab14d7f251dc4e1d9f7d3df4'),
    ('include/ctype_fix.h', 'include/ctype_fix.h', 'a745012f2d0884dbfd1605c65d46b7e8c8b3ceaad9f16f3f2655a9744e4ca721'),
]
dst_dir = os.path.join(ROOT, 'src/ppcore')
os.makedirs(os.path.join(dst_dir, 'include'), exist_ok=True)
for src, dst, sha in FILES:
    data = open(os.path.join(ELF, src), 'rb').read()
    got = hashlib.sha256(data).hexdigest()
    assert got == sha, (src, got)
    out = os.path.join(dst_dir, dst)
    if os.path.exists(out):
        assert hashlib.sha256(open(out, 'rb').read()).hexdigest() == sha, ('diverso', out)
    open(out, 'wb').write(data)
print('patch_v79_0_import_ppcore: %d file' % len(FILES))
