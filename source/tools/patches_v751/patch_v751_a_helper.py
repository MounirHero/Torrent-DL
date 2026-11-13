# v7.51: il pacchetto non conteneva piu' PSPlay-Helper.elf -> niente jailbreak
# Dalla v7.48 i pacchetti erano senza helper/PSPlay-Helper.elf: l'app non riusciva piu' a
# ottenere il jailbreak da sola (helper_selflaunch cerca /app0/helper/PSPlay-Helper.elf e lo
# invia a elfldr; senza quel file la fase 5 fallisce).
# Causa: il file veniva copiato a mano DOPO la build, ma la build cancella e ricrea la cartella
# del pacchetto. Ora lo copia la build stessa, cosi' non puo' piu' mancare.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('tools/build.sh')
s = rep(s, '''[[ ! -d $root/assets ]] || cp -a "$root/assets" "$app/assets"''',
        '''[[ ! -d $root/assets ]] || cp -a "$root/assets" "$app/assets"
# v7.51 (PS Play): l'helper del jailbreak deve stare NEL pacchetto. L'app lo cerca in
# /app0/helper/PSPlay-Helper.elf e lo invia a elfldr quando etaHEN non e' disponibile.
# Prima veniva copiato a mano dopo la build, che pero' ricrea questa cartella da zero:
# dalla v7.48 alla v7.50 il file e' sparito e le console senza etaHEN restavano in sandbox.
if [[ -f $root/helper/PSPlay-Helper.elf ]]; then
    mkdir -p "$app/helper"
    cp "$root/helper/PSPlay-Helper.elf" "$app/helper/PSPlay-Helper.elf"
else
    echo "ATTENZIONE: helper/PSPlay-Helper.elf mancante: il jailbreak autonomo non funzionera'" >&2
fi''')
save('tools/build.sh', s)
print('patch_v751_a_helper: ok')
