# v7.11: importa INVARIATI in src/ppcore i moduli dell'ELF usati dal player:
#   pp_clock (ritmo dei fotogrammi senza audio), pp_subtrans (traduzione sottotitoli),
#   pp_http.h (solo l'interfaccia: l'implementazione e' in ppcore_glue.cpp sull'HTTP nativo)
import hashlib, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
ELF = os.environ.get('ELF_ROOT', '/mnt/agents/work/bbr/psplay-elf')
FILES = [
    ('pp/src/pp_clock.c', 'pp_clock.c', '4de8b4fea6ac403b42916962124d626a1900352549a3231e6dfb898c74ce5296'),
    ('pp/include/pp_clock.h', 'pp_clock.h', 'd4819e7f63437df2a996024cb78593b7d1d638c24271568320cbd4cce6a98bf4'),
    ('net/pp_subtrans.c', 'pp_subtrans.c', '2ac2511cc7a9e75244acd7912c001885251e1ea888edc87fca32c7319353572a'),
    ('net/pp_subtrans.h', 'pp_subtrans.h', 'ba8c9f467d26b908862e35229d2e292e869724e9c0e48a39a4de4146f985584b'),
    ('net/pp_http.h', 'pp_http.h', '42ab051022c0868f5a89ab0c5f0edeb7a53beeea29124e75ca15c73a0face20a'),
]
for src, dst, sha in FILES:
    data = open(os.path.join(ELF, src), 'rb').read()
    assert hashlib.sha256(data).hexdigest() == sha, src
    open(os.path.join(ROOT, 'src/ppcore', dst), 'wb').write(data)
print('patch_v711_0_import: %d file' % len(FILES))
