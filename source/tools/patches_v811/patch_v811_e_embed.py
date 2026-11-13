# v8.11 (e): incorpora nell app il servizio ppdl v3 (con il motore torrent)
# Dai log: sulla console girava l'app v8.03 ma /app0/assets/payloads/ppdl.elf era ancora il v1
# (655776 byte, la copia del pacchetto non aveva aggiornato quel file). Il client chiudeva il v1
# e rilanciava lo stesso file, ogni secondo, all'infinito.
#  - ppdl.elf v2 e' ora un array dentro l'app (src/ppcore/ppdl_blob.c): versione sempre allineata
#  - si prova a sostituire un servizio vecchio al massimo 2 volte per sessione; poi i download
#    restano all'app (con un avviso nel log) invece di andare in loop
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

elf = open(os.path.join(HERE, 'files', 'ppdl.elf'), 'rb').read()
lines = []
for i in range(0, len(elf), 64):
    lines.append(','.join(str(b) for b in elf[i:i + 64]))
blob = ('/* GENERATO da tools/patches_v804/patch_v811_e_embed.py: ppdl.elf v2 incorporato */\n'
        'const unsigned char g_ppdl_elf[] = {\n' + ',\n'.join(lines) + '\n};\n'
        'const unsigned long g_ppdl_elf_len = %dUL;\n' % len(elf))
io.open(os.path.join(ROOT, 'src/ppcore/ppdl_blob.c'), 'w', encoding='utf-8').write(blob)

print('patch_v811_e_embed: ok (%d byte incorporati)' % len(elf))
